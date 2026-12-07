#pragma once
// Pure zero-allocation HTTP/1.x response framing parser & incremental O(N) chunked scanner
// shared by platforms/shared/mobile_host.cpp and regression tests.
// Orthodox C++20: zero STL containers, zero exceptions, zero RTTI.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace inlay_mobile_http {

inline bool ascii_ieq_lit(const char* s, size_t len, const char* lit, size_t lit_len) noexcept {
    if (!s || len != lit_len) return false;
    for (size_t i = 0u; i < len; ++i) {
        char a = s[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (a != lit[i]) return false;
    }
    return true;
}

// Validates a single HTTP/1.x header or trailer line (without trailing CRLF).
// Explicitly rejects obs-fold continuations (leading SP/HTAB), colon-less lines,
// empty/whitespace/CTL header names, and bare CR/LF/NUL bytes inside values.
inline bool validate_header_line_syntax(const char* buf, size_t ls, size_t le,
                                        size_t* out_colon = nullptr) noexcept {
    if (!buf || le <= ls) return false;
    if (buf[ls] == ' ' || buf[ls] == '\t') return false;
    size_t col = ls;
    while (col < le && buf[col] != ':') {
        const unsigned char c = static_cast<unsigned char>(buf[col]);
        if (c <= 0x20u || c >= 0x7Fu) return false;
        ++col;
    }
    if (col == ls || col >= le) return false;
    for (size_t i = col + 1u; i < le; ++i) {
        if (buf[i] == '\r' || buf[i] == '\n' || buf[i] == '\0') return false;
    }
    if (out_colon) *out_colon = col;
    return true;
}

struct MobileHttpHeaderInfo {
    bool is_chunked = false;
    bool has_transfer_encoding = false;
    bool has_content_length = false;
    size_t content_length = 0u;
};

// Parses HTTP/1.0 or HTTP/1.1 200 response headers up to (and including) the last header's CRLF.
inline bool parse_mobile_http_headers(const char* hdr, size_t hlen, size_t max_body_bytes,
                                      MobileHttpHeaderInfo* out) noexcept {
    if (!hdr || !out || hlen < 12u) return false;
    *out = {};
    const bool http11 = (std::memcmp(hdr, "HTTP/1.1 200", 12u) == 0);
    const bool http10 = (std::memcmp(hdr, "HTTP/1.0 200", 12u) == 0);
    if ((!http11 && !http10) || (hlen > 12u && hdr[12] != ' ' && hdr[12] != '\r')) return false;

    size_t cur = 0u;
    while (cur + 1u < hlen && !(hdr[cur] == '\r' && hdr[cur + 1u] == '\n')) {
        if (hdr[cur] == '\r' || hdr[cur] == '\n' || hdr[cur] == '\0') return false;
        ++cur;
    }
    if (cur + 1u >= hlen) return false;
    cur += 2u;

    while (cur < hlen) {
        const size_t ls = cur;
        while (cur + 1u < hlen && !(hdr[cur] == '\r' && hdr[cur + 1u] == '\n')) ++cur;
        if (cur + 1u >= hlen) return false;
        const size_t le = cur;
        cur += 2u;
        if (le <= ls) break;

        size_t col = 0u;
        if (!validate_header_line_syntax(hdr, ls, le, &col)) return false;

        const size_t klen = col - ls;
        size_t vs = col + 1u;
        while (vs < le && (hdr[vs] == ' ' || hdr[vs] == '\t')) ++vs;
        size_t ve = le;
        while (ve > vs && (hdr[ve - 1u] == ' ' || hdr[ve - 1u] == '\t')) --ve;
        const size_t vlen = ve - vs;

        if (ascii_ieq_lit(hdr + ls, klen, "content-length", 14u)) {
            if (vlen == 0u) return false;
            size_t cl = 0u;
            for (size_t i = 0u; i < vlen; ++i) {
                const char c = hdr[vs + i];
                if (c < '0' || c > '9') return false;
                const size_t digit = static_cast<size_t>(c - '0');
                if (digit > max_body_bytes || cl > (max_body_bytes - digit) / 10u) return false;
                cl = cl * 10u + digit;
            }
            if (cl > max_body_bytes) return false;
            if (out->has_content_length && out->content_length != cl) return false;
            out->has_content_length = true;
            out->content_length = cl;
        } else if (ascii_ieq_lit(hdr + ls, klen, "transfer-encoding", 17u)) {
            out->has_transfer_encoding = true;
            if (vlen == 0u) return false;
            size_t pos = vs;
            bool saw_token = false;
            while (pos <= ve) {
                size_t comma = pos;
                while (comma < ve && hdr[comma] != ',') ++comma;
                size_t ts = pos;
                size_t te = comma;
                while (ts < te && (hdr[ts] == ' ' || hdr[ts] == '\t')) ++ts;
                while (te > ts && (hdr[te - 1u] == ' ' || hdr[te - 1u] == '\t')) --te;
                if (ts >= te) return false;
                saw_token = true;
                if (ascii_ieq_lit(hdr + ts, te - ts, "chunked", 7u)) {
                    if (out->is_chunked) return false;
                    out->is_chunked = true;
                } else {
                    return false;
                }
                if (comma >= ve) break;
                pos = comma + 1u;
            }
            if (!saw_token) return false;
        }
    }

    if (out->has_transfer_encoding && out->has_content_length) return false;
    if (out->has_transfer_encoding && !out->is_chunked) return false;
    return true;
}

enum class ChunkedScanStatus : uint8_t {
    Incomplete = 0,
    Complete = 1,
    Invalid = 2,
};

enum class ChunkedScanPhase : uint8_t {
    SizeLine = 0,
    ChunkData = 1,
    Trailers = 2,
    Done = 3,
    Invalid = 4,
};

struct ChunkedScanState {
    size_t pos = 0u;
    size_t scan_cursor = 0u;
    size_t chunk_remaining = 0u;
    size_t decoded_total = 0u;
    ChunkedScanPhase phase = ChunkedScanPhase::SizeLine;
};

inline bool parse_chunk_size_line(const char* src, size_t line_start, size_t line_end,
                                  size_t max_bytes, size_t* out_size) noexcept {
    if (!src || !out_size || line_end < line_start) return false;
    size_t chunk_sz = 0u;
    size_t q = line_start;
    bool has_digit = false;
    while (q < line_end && (src[q] == ' ' || src[q] == '\t')) ++q;
    while (q < line_end) {
        const char c = src[q];
        uint32_t d = 0u;
        if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
        else break;
        has_digit = true;
        if (chunk_sz > max_bytes / 16u) return false;
        chunk_sz = (chunk_sz << 4u) | d;
        if (chunk_sz > max_bytes) return false;
        ++q;
    }
    if (!has_digit) return false;
    while (q < line_end && (src[q] == ' ' || src[q] == '\t')) ++q;
    if (q < line_end && src[q] != ';') return false;
    for (size_t k = q; k < line_end; ++k) {
        if (src[k] == '\r' || src[k] == '\n' || src[k] == '\0') return false;
    }
    *out_size = chunk_sz;
    return true;
}

// Advances incremental chunked transfer-coding validation across recv() reads in O(N) total time.
// Safe across buffer reallocations because all state is stored as byte offsets.
inline ChunkedScanStatus advance_chunked_scan(ChunkedScanState& st, const char* src, size_t slen,
                                              size_t max_bytes) noexcept {
    if (st.phase == ChunkedScanPhase::Invalid) return ChunkedScanStatus::Invalid;
    if (st.phase == ChunkedScanPhase::Done) {
        if (st.pos < slen) {
            st.phase = ChunkedScanPhase::Invalid;
            return ChunkedScanStatus::Invalid;
        }
        return ChunkedScanStatus::Complete;
    }
    if (!src && slen > 0u) {
        st.phase = ChunkedScanPhase::Invalid;
        return ChunkedScanStatus::Invalid;
    }
    for (;;) {
        if (st.phase == ChunkedScanPhase::SizeLine) {
            if (st.scan_cursor < st.pos) st.scan_cursor = st.pos;
            size_t i = st.scan_cursor;
            while (i + 1u < slen && !(src[i] == '\r' && src[i + 1u] == '\n')) ++i;
            if (i + 1u >= slen) {
                st.scan_cursor = (slen > st.pos) ? (slen - 1u) : st.pos;
                return ChunkedScanStatus::Incomplete;
            }
            size_t chunk_sz = 0u;
            if (!parse_chunk_size_line(src, st.pos, i, max_bytes, &chunk_sz)) {
                st.phase = ChunkedScanPhase::Invalid;
                return ChunkedScanStatus::Invalid;
            }
            st.pos = i + 2u;
            st.scan_cursor = st.pos;
            if (chunk_sz == 0u) {
                st.phase = ChunkedScanPhase::Trailers;
            } else {
                if (chunk_sz > max_bytes - st.decoded_total) {
                    st.phase = ChunkedScanPhase::Invalid;
                    return ChunkedScanStatus::Invalid;
                }
                st.decoded_total += chunk_sz;
                st.chunk_remaining = chunk_sz;
                st.phase = ChunkedScanPhase::ChunkData;
            }
        } else if (st.phase == ChunkedScanPhase::ChunkData) {
            if (slen < st.pos || (slen - st.pos) < st.chunk_remaining + 2u) {
                return ChunkedScanStatus::Incomplete;
            }
            if (src[st.pos + st.chunk_remaining] != '\r' ||
                src[st.pos + st.chunk_remaining + 1u] != '\n') {
                st.phase = ChunkedScanPhase::Invalid;
                return ChunkedScanStatus::Invalid;
            }
            st.pos += st.chunk_remaining + 2u;
            st.scan_cursor = st.pos;
            st.chunk_remaining = 0u;
            st.phase = ChunkedScanPhase::SizeLine;
        } else {
            // ChunkedScanPhase::Trailers
            if (st.pos + 1u >= slen) return ChunkedScanStatus::Incomplete;
            if (st.scan_cursor < st.pos) st.scan_cursor = st.pos;
            if (st.scan_cursor == st.pos && src[st.pos] == '\r' && src[st.pos + 1u] == '\n') {
                st.pos += 2u;
                st.scan_cursor = st.pos;
                if (st.pos < slen) {
                    st.phase = ChunkedScanPhase::Invalid;
                    return ChunkedScanStatus::Invalid;
                }
                st.phase = ChunkedScanPhase::Done;
                return ChunkedScanStatus::Complete;
            }
            size_t i = st.scan_cursor;
            while (i + 1u < slen && !(src[i] == '\r' && src[i + 1u] == '\n')) ++i;
            if (i + 1u >= slen) {
                st.scan_cursor = (slen > st.pos) ? (slen - 1u) : st.pos;
                return ChunkedScanStatus::Incomplete;
            }
            if (!validate_header_line_syntax(src, st.pos, i)) {
                st.phase = ChunkedScanPhase::Invalid;
                return ChunkedScanStatus::Invalid;
            }
            st.pos = i + 2u;
            st.scan_cursor = st.pos;
        }
    }
}

} // namespace inlay_mobile_http
