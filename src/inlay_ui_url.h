#pragma once

#include <cstddef>
#include <cstring>

// Shared by the native form validator and the lazy URL implementation. Operate
// on the host only: the caller has already separated credentials and port.
namespace inlay_url {
inline bool ipv4(const char* p, const char* end) noexcept {
    for (unsigned part = 0; part < 4; ++part) {
        if (part && (p == end || *p++ != '.')) return false;
        const auto* start = p;
        unsigned n = 0;
        while (p != end && *p >= '0' && *p <= '9') {
            n = n * 10 + unsigned(*p++ - '0');
            if (n > 255 || p - start > 3) return false;
        }
        if (p == start || (p - start > 1 && *start == '0')) return false;
    }
    return p == end;
}

inline bool ipv6(const char* p, const char* end) noexcept {
    bool compressed = false;
    unsigned groups = 0;
    if (p != end && *p == ':') {
        if (end - p < 2 || p[1] != ':') return false;
        compressed = true;
        p += 2;
    }
    while (p != end) {
        const auto* start = p;
        while (p != end && *p != ':') {
            const char c = *p;
            if (c == '.') {
                if (!ipv4(start, end)) return false;
                groups += 2;
                return compressed ? groups < 8 : groups == 8;
            }
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
            ++p;
        }
        if (p == start || p - start > 4 || ++groups > 8) return false;
        if (p == end) break;
        if (++p == end) return false;
        if (*p == ':') {
            if (compressed) return false;
            compressed = true;
            ++p;
        }
    }
    return compressed ? groups < 8 : groups == 8;
}

inline bool valid_host(const char* host, size_t len) noexcept {
    if (!len || host[0] == '.') return false;
    if (host[0] == '[') return len >= 4 && host[len - 1] == ']' && ipv6(host + 1, host + len - 1);
    bool numeric = true, dotted = false;
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(host[i]);
        if (c <= 32 || c == 127 || std::strchr("#%/:<>?@[\\]^|", c)) return false;
        if (c == '.') dotted = true;
        else if (c < '0' || c > '9') numeric = false;
    }
    if (!numeric || !dotted) return true;
    return ipv4(host, host + len - (host[len - 1] == '.'));
}
} // namespace inlay_url
