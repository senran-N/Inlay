// inlay-dev: Zero-Node Native TSX Development CLI & Transactional HMR Host
// Strict Orthodox C++20 public API consumer of Inlay + Etch + SDL3.

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../src/inlay_bundle_format.h"
#include <inlay/inlay.h>
#include <SDL3/SDL.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr size_t kPathCap = 1024u;
constexpr size_t kRelPathCap = inlay_bundle::max_name_bytes + 1u;
constexpr uint32_t kMaxWatchedModules = inlay_bundle::max_modules;
constexpr uint32_t kMaxScanDepth = 16u;
constexpr uint32_t kMaxStorageEntries = 4096u;
constexpr uint32_t kMaxStorageKeyBytes = 256u;
constexpr uint32_t kMaxStorageValBytes = 65536u;
constexpr uint64_t kWatchIntervalMs = 100u;

// ============================================================================
// String, Hash & Path Utilities (Zero STL Heap Containers)
// ============================================================================

inline char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool str_ieq(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        if (ascii_lower(*a) != ascii_lower(*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool str_ends_with_ci(const char* s, const char* suffix) noexcept {
    if (!s || !suffix) return false;
    const size_t slen = std::strlen(s);
    const size_t xlen = std::strlen(suffix);
    if (slen < xlen) return false;
    const char* tail = s + (slen - xlen);
    for (size_t i = 0u; i < xlen; ++i) {
        if (ascii_lower(tail[i]) != ascii_lower(suffix[i])) return false;
    }
    return true;
}

uint64_t fnv1a_64(const void* data, size_t len) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0u; i < len; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
    return h;
}

bool copy_cstr(char* dst, size_t cap, const char* src) noexcept {
    if (!dst || cap == 0u) return false;
    if (!src) {
        dst[0] = '\0';
        return true;
    }
    const size_t len = std::strlen(src);
    if (len >= cap) {
        std::memcpy(dst, src, cap - 1u);
        dst[cap - 1u] = '\0';
        return false;
    }
    std::memcpy(dst, src, len + 1u);
    return true;
}

void normalize_slashes_forward(char* p) noexcept {
    if (!p) return;
    for (; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
}

void trim_trailing_slashes(char* p) noexcept {
    if (!p) return;
    size_t n = std::strlen(p);
    while (n > 1u && (p[n - 1u] == '/' || p[n - 1u] == '\\')) {
        if (n == 3u && p[1] == ':') break; // Preserve "C:/"
        p[--n] = '\0';
    }
}

bool normalize_dir_path(const char* in, char* out, size_t cap) noexcept {
    if (!in || !in[0]) {
        return copy_cstr(out, cap, ".");
    }
    if (!copy_cstr(out, cap, in)) return false;
    normalize_slashes_forward(out);
    trim_trailing_slashes(out);
    return true;
}

bool join_path(const char* base, const char* rel, char* out, size_t cap) noexcept {
    if (!out || cap == 0u) return false;
    if (!rel || !rel[0]) return copy_cstr(out, cap, base ? base : ".");
    if (!base || !base[0] || (base[0] == '.' && base[1] == '\0')) {
        if (!copy_cstr(out, cap, rel)) return false;
        normalize_slashes_forward(out);
        return true;
    }
    const size_t blen = std::strlen(base);
    const bool has_sep = blen > 0u && (base[blen - 1u] == '/' || base[blen - 1u] == '\\');
    const int n = std::snprintf(out, cap, has_sep ? "%s%s" : "%s/%s", base, rel);
    if (n < 0 || static_cast<size_t>(n) >= cap) return false;
    normalize_slashes_forward(out);
    return true;
}

void path_parent_dir(const char* path, char* out, size_t cap) noexcept {
    if (!path || !path[0]) {
        copy_cstr(out, cap, ".");
        return;
    }
    char tmp[kPathCap] = {};
    copy_cstr(tmp, sizeof(tmp), path);
    normalize_slashes_forward(tmp);
    trim_trailing_slashes(tmp);
    char* slash = std::strrchr(tmp, '/');
    if (!slash) {
        copy_cstr(out, cap, ".");
        return;
    }
    if (slash == tmp) {
        copy_cstr(out, cap, "/");
        return;
    }
    if (slash == tmp + 2 && tmp[1] == ':') {
        slash[1] = '\0';
        copy_cstr(out, cap, tmp);
        return;
    }
    *slash = '\0';
    copy_cstr(out, cap, tmp);
}

const char* path_basename(const char* path) noexcept {
    if (!path) return "";
    const char* last = path;
    for (const char* p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') last = p + 1;
    }
    return last;
}

// Formats path for inlay_surface_enable_hmr():
// On Windows, backslash paths keep QuickJS base_name free of '/' so relative
// imports from the entry script ('./components/MetricCard') resolve directly
// to project-relative registered module names ('components/MetricCard.tsx').
bool format_hmr_path(const char* src, char* out, size_t cap) noexcept {
    if (!copy_cstr(out, cap, src)) return false;
#if defined(_WIN32)
    for (char* p = out; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
#else
    normalize_slashes_forward(out);
#endif
    return true;
}

#if !defined(_WIN32)
// Mirrors inlay_ui_module_normalize_cb directory segment extraction for POSIX paths.
void compute_posix_hmr_dir_prefix(const char* hmr_path, char* out, size_t cap) noexcept {
    out[0] = '\0';
    if (!hmr_path || !hmr_path[0] || hmr_path[0] == '<') return;
    const char* last_slash = std::strrchr(hmr_path, '/');
    if (!last_slash) return;
    size_t w = 0u;
    const char* p = hmr_path;
    while (p < last_slash) {
        const char* sl = p;
        while (sl < last_slash && *sl != '/') ++sl;
        const size_t slen = static_cast<size_t>(sl - p);
        if (slen > 0u && !(slen == 1u && p[0] == '.')) {
            if (w > 0u && w + 1u < cap) out[w++] = '/';
            if (w + slen < cap) {
                std::memcpy(out + w, p, slen);
                w += slen;
            }
        }
        p = (sl < last_slash) ? (sl + 1) : last_slash;
    }
    out[w < cap ? w : (cap - 1u)] = '\0';
}
#endif

bool path_exists_file(const char* path) noexcept {
    SDL_PathInfo info = {};
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}

bool path_exists_dir(const char* path) noexcept {
    SDL_PathInfo info = {};
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

bool is_ignored_json_config_name(const char* name) noexcept {
    if (!name || !name[0]) return true;
    const char* base = path_basename(name);
    return str_ieq(base, "tsconfig.json") || str_ieq(base, "package.json") ||
           str_ieq(base, "package-lock.json") || str_ieq(base, "jsconfig.json");
}

bool is_json_module_name(const char* name) noexcept {
    if (!name || !name[0] || !str_ends_with_ci(name, ".json")) return false;
    if (std::strstr(name, "/.inlay/") != nullptr || std::strstr(name, "\\.inlay\\") != nullptr) return false;
    if (std::strlen(name) >= 7u && (std::strncmp(name, ".inlay/", 7u) == 0 || std::strncmp(name, ".inlay\\", 7u) == 0)) {
        return false;
    }
    return !is_ignored_json_config_name(name);
}

bool is_script_module_name(const char* name) noexcept {
    if (!name || !name[0]) return false;
    if (str_ends_with_ci(name, ".d.ts")) return false;
    return str_ends_with_ci(name, ".tsx") || str_ends_with_ci(name, ".ts") ||
           str_ends_with_ci(name, ".jsx") || str_ends_with_ci(name, ".js") ||
           is_json_module_name(name);
}

bool is_ignored_dir_name(const char* name) noexcept {
    if (!name || !name[0]) return true;
    return std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0 ||
           str_ieq(name, ".inlay") || str_ieq(name, ".git") ||
           str_ieq(name, "node_modules") || str_ieq(name, "build") ||
           str_ieq(name, ".ci");
}

bool file_content_equals(const char* path, const char* data, size_t len) noexcept {
    size_t existing_len = 0u;
    void* existing = SDL_LoadFile(path, &existing_len);
    if (!existing) return false;
    const bool same = (existing_len == len) && (len == 0u || std::memcmp(existing, data, len) == 0);
    SDL_free(existing);
    return same;
}

bool save_file_if_changed(const char* path, const char* data, size_t len, bool* out_written = nullptr) noexcept {
    if (file_content_equals(path, data, len)) {
        if (out_written) *out_written = false;
        return true;
    }
    const bool ok = SDL_SaveFile(path, data, len);
    if (out_written) *out_written = ok;
    return ok;
}

// ============================================================================
// Growable POD Byte Buffer (Zero STL Containers)
// ============================================================================

struct ByteBuf {
    char* data;
    size_t len;
    size_t cap;
};

void byte_buf_free(ByteBuf* b) noexcept {
    if (!b) return;
    SDL_free(b->data);
    b->data = nullptr;
    b->len = 0u;
    b->cap = 0u;
}

bool byte_buf_reserve(ByteBuf* b, size_t extra) noexcept {
    if (!b) return false;
    const size_t need = b->len + extra + 1u;
    if (need <= b->cap) return true;
    size_t ncap = b->cap ? b->cap : 256u;
    while (ncap < need) {
        if (ncap > (SIZE_MAX / 2u)) {
            ncap = need;
            break;
        }
        ncap *= 2u;
    }
    auto* mem = static_cast<char*>(SDL_realloc(b->data, ncap));
    if (!mem) return false;
    b->data = mem;
    b->cap = ncap;
    return true;
}

bool byte_buf_append(ByteBuf* b, const char* s, size_t n) noexcept {
    if (n == 0u) return true;
    if (!byte_buf_reserve(b, n)) return false;
    std::memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return true;
}

bool byte_buf_putc(ByteBuf* b, char c) noexcept {
    return byte_buf_append(b, &c, 1u);
}

bool byte_buf_lit(ByteBuf* b, const char* lit) noexcept {
    return byte_buf_append(b, lit, std::strlen(lit));
}

// ============================================================================
// Disk-Backed Key-Value Storage for JS `localStorage` (.inlay/storage.json)
// ============================================================================

struct StorageEntry {
    char* key;
    uint32_t key_len;
    char* val;
    uint32_t val_len;
};

struct DiskStorage {
    StorageEntry* entries;
    uint32_t count;
    uint32_t cap;
    bool persist_to_disk;
    char dir_path[kPathCap];
    char file_path[kPathCap];
};

void disk_storage_free(DiskStorage* ds) noexcept {
    if (!ds) return;
    for (uint32_t i = 0u; i < ds->count; ++i) {
        SDL_free(ds->entries[i].key);
        SDL_free(ds->entries[i].val);
    }
    SDL_free(ds->entries);
    ds->entries = nullptr;
    ds->count = 0u;
    ds->cap = 0u;
}

bool disk_storage_upsert_mem(DiskStorage* ds, const char* key, uint32_t klen,
                             const char* val, uint32_t vlen) noexcept {
    if (!ds || !key || klen == 0u || klen > kMaxStorageKeyBytes || vlen > kMaxStorageValBytes) {
        return false;
    }
    for (uint32_t i = 0u; i < ds->count; ++i) {
        if (ds->entries[i].key_len == klen && std::memcmp(ds->entries[i].key, key, klen) == 0) {
            auto* nv = static_cast<char*>(SDL_malloc(size_t(vlen) + 1u));
            if (!nv) return false;
            if (vlen > 0u) std::memcpy(nv, val, vlen);
            nv[vlen] = '\0';
            SDL_free(ds->entries[i].val);
            ds->entries[i].val = nv;
            ds->entries[i].val_len = vlen;
            return true;
        }
    }
    if (ds->count >= kMaxStorageEntries) return false;
    if (ds->count == ds->cap) {
        uint32_t ncap = ds->cap ? ds->cap * 2u : 16u;
        if (ncap > kMaxStorageEntries) ncap = kMaxStorageEntries;
        auto* mem = static_cast<StorageEntry*>(SDL_realloc(ds->entries, size_t(ncap) * sizeof(StorageEntry)));
        if (!mem) return false;
        ds->entries = mem;
        ds->cap = ncap;
    }
    auto* nk = static_cast<char*>(SDL_malloc(size_t(klen) + 1u));
    auto* nv = static_cast<char*>(SDL_malloc(size_t(vlen) + 1u));
    if (!nk || !nv) {
        SDL_free(nk);
        SDL_free(nv);
        return false;
    }
    std::memcpy(nk, key, klen);
    nk[klen] = '\0';
    if (vlen > 0u) std::memcpy(nv, val, vlen);
    nv[vlen] = '\0';
    ds->entries[ds->count++] = {nk, klen, nv, vlen};
    return true;
}

bool json_append_escaped(ByteBuf* out, const char* s, uint32_t len) noexcept {
    if (!byte_buf_putc(out, '"')) return false;
    for (uint32_t i = 0u; i < len; ++i) {
        const uint8_t ch = static_cast<uint8_t>(s[i]);
        switch (ch) {
            case '"':  if (!byte_buf_lit(out, "\\\"")) return false; break;
            case '\\': if (!byte_buf_lit(out, "\\\\")) return false; break;
            case '\b': if (!byte_buf_lit(out, "\\b"))  return false; break;
            case '\f': if (!byte_buf_lit(out, "\\f"))  return false; break;
            case '\n': if (!byte_buf_lit(out, "\\n"))  return false; break;
            case '\r': if (!byte_buf_lit(out, "\\r"))  return false; break;
            case '\t': if (!byte_buf_lit(out, "\\t"))  return false; break;
            default:
                if (ch < 0x20u) {
                    char esc[8] = {};
                    std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(ch));
                    if (!byte_buf_lit(out, esc)) return false;
                } else {
                    if (!byte_buf_putc(out, static_cast<char>(ch))) return false;
                }
                break;
        }
    }
    return byte_buf_putc(out, '"');
}

bool disk_storage_save(const DiskStorage* ds) noexcept {
    if (!ds || !ds->persist_to_disk || !ds->file_path[0]) return true;
    if (ds->dir_path[0]) SDL_CreateDirectory(ds->dir_path);

    ByteBuf out = {};
    bool ok = byte_buf_lit(&out, "{\n");
    for (uint32_t i = 0u; i < ds->count && ok; ++i) {
        ok &= byte_buf_lit(&out, "  ");
        ok &= json_append_escaped(&out, ds->entries[i].key, ds->entries[i].key_len);
        ok &= byte_buf_lit(&out, ": ");
        ok &= json_append_escaped(&out, ds->entries[i].val, ds->entries[i].val_len);
        ok &= byte_buf_lit(&out, (i + 1u < ds->count) ? ",\n" : "\n");
    }
    ok &= byte_buf_lit(&out, "}\n");
    if (ok && out.data) {
        char tmp_path[kPathCap] = {};
        const int n = std::snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", ds->file_path);
        if (n > 0 && static_cast<size_t>(n) < sizeof(tmp_path) &&
            SDL_SaveFile(tmp_path, out.data, out.len)) {
            if (!SDL_RenamePath(tmp_path, ds->file_path)) {
                SDL_RemovePath(tmp_path);
                ok = SDL_SaveFile(ds->file_path, out.data, out.len);
            }
        } else {
            ok = SDL_SaveFile(ds->file_path, out.data, out.len);
        }
    }
    byte_buf_free(&out);
    return ok;
}

int hex_digit_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool json_append_utf8(ByteBuf* out, uint32_t cp) noexcept {
    if (cp < 0x80u) {
        return byte_buf_putc(out, static_cast<char>(cp));
    }
    if (cp < 0x800u) {
        const char b[2] = {
            static_cast<char>(0xC0u | (cp >> 6)),
            static_cast<char>(0x80u | (cp & 0x3Fu))
        };
        return byte_buf_append(out, b, 2u);
    }
    if (cp < 0x10000u) {
        const char b[3] = {
            static_cast<char>(0xE0u | (cp >> 12)),
            static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)),
            static_cast<char>(0x80u | (cp & 0x3Fu))
        };
        return byte_buf_append(out, b, 3u);
    }
    if (cp <= 0x10FFFFu) {
        const char b[4] = {
            static_cast<char>(0xF0u | (cp >> 18)),
            static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)),
            static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)),
            static_cast<char>(0x80u | (cp & 0x3Fu))
        };
        return byte_buf_append(out, b, 4u);
    }
    return false;
}

bool json_parse_string(const char* s, size_t len, size_t* io_pos, ByteBuf* out) noexcept {
    size_t p = *io_pos;
    if (p >= len || s[p] != '"') return false;
    ++p;
    out->len = 0u;
    if (out->data) out->data[0] = '\0';
    while (p < len) {
        const char c = s[p++];
        if (c == '"') {
            *io_pos = p;
            return true;
        }
        if (c == '\\') {
            if (p >= len) return false;
            const char e = s[p++];
            switch (e) {
                case '"':  if (!byte_buf_putc(out, '"'))  return false; break;
                case '\\': if (!byte_buf_putc(out, '\\')) return false; break;
                case '/':  if (!byte_buf_putc(out, '/'))  return false; break;
                case 'b':  if (!byte_buf_putc(out, '\b')) return false; break;
                case 'f':  if (!byte_buf_putc(out, '\f')) return false; break;
                case 'n':  if (!byte_buf_putc(out, '\n')) return false; break;
                case 'r':  if (!byte_buf_putc(out, '\r')) return false; break;
                case 't':  if (!byte_buf_putc(out, '\t')) return false; break;
                case 'u': {
                    if (p + 4u > len) return false;
                    uint32_t cp = 0u;
                    for (int k = 0; k < 4; ++k) {
                        const int d = hex_digit_val(s[p++]);
                        if (d < 0) return false;
                        cp = (cp << 4) | static_cast<uint32_t>(d);
                    }
                    if (cp >= 0xD800u && cp <= 0xDBFFu && p + 6u <= len &&
                        s[p] == '\\' && s[p + 1u] == 'u') {
                        uint32_t lo = 0u;
                        bool lo_ok = true;
                        for (int k = 0; k < 4; ++k) {
                            const int d = hex_digit_val(s[p + 2u + size_t(k)]);
                            if (d < 0) { lo_ok = false; break; }
                            lo = (lo << 4) | static_cast<uint32_t>(d);
                        }
                        if (lo_ok && lo >= 0xDC00u && lo <= 0xDFFFu) {
                            p += 6u;
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                        }
                    }
                    if (!json_append_utf8(out, cp)) return false;
                    break;
                }
                default: return false;
            }
        } else {
            if (!byte_buf_putc(out, c)) return false;
        }
    }
    return false;
}

void disk_storage_load(DiskStorage* ds) noexcept {
    if (!ds || !ds->persist_to_disk || !ds->file_path[0]) return;
    size_t len = 0u;
    auto* raw = static_cast<char*>(SDL_LoadFile(ds->file_path, &len));
    if (!raw || len == 0u) {
        SDL_free(raw);
        return;
    }
    size_t p = 0u;
    auto skip_ws = [&]() noexcept {
        while (p < len && (raw[p] == ' ' || raw[p] == '\t' || raw[p] == '\r' || raw[p] == '\n')) ++p;
    };
    ByteBuf kbuf = {};
    ByteBuf vbuf = {};
    skip_ws();
    if (p < len && raw[p] == '{') {
        ++p;
        while (p < len) {
            skip_ws();
            if (p >= len || raw[p] == '}') break;
            if (!json_parse_string(raw, len, &p, &kbuf)) break;
            skip_ws();
            if (p >= len || raw[p] != ':') break;
            ++p;
            skip_ws();
            if (!json_parse_string(raw, len, &p, &vbuf)) break;
            if (kbuf.len > 0u && kbuf.len <= kMaxStorageKeyBytes && vbuf.len <= kMaxStorageValBytes) {
                disk_storage_upsert_mem(ds, kbuf.data ? kbuf.data : "",
                                        static_cast<uint32_t>(kbuf.len),
                                        vbuf.data ? vbuf.data : "",
                                        static_cast<uint32_t>(vbuf.len));
            }
            skip_ws();
            if (p < len && raw[p] == ',') {
                ++p;
                continue;
            }
            break;
        }
    }
    byte_buf_free(&kbuf);
    byte_buf_free(&vbuf);
    SDL_free(raw);
}

bool storage_hook_get(EtchStr key, char* out_buf, uint32_t cap, uint32_t* out_len, void* user) {
    const auto* ds = static_cast<const DiskStorage*>(user);
    if (!ds || !key.chars || key.length == 0u) return false;
    for (uint32_t i = 0u; i < ds->count; ++i) {
        if (ds->entries[i].key_len == key.length &&
            std::memcmp(ds->entries[i].key, key.chars, key.length) == 0) {
            const uint32_t n = ds->entries[i].val_len;
            if (out_len) *out_len = n;
            if (out_buf && cap > 0u) {
                const uint32_t copy_n = n < cap ? n : cap;
                if (copy_n > 0u) std::memcpy(out_buf, ds->entries[i].val, copy_n);
                if (copy_n < cap) out_buf[copy_n] = '\0';
            }
            return true;
        }
    }
    return false;
}

bool storage_hook_set(EtchStr key, EtchStr value, void* user) {
    auto* ds = static_cast<DiskStorage*>(user);
    if (!ds || !key.chars || key.length == 0u) return false;
    if (!disk_storage_upsert_mem(ds, key.chars, key.length,
                                 value.chars ? value.chars : "", value.length)) {
        return false;
    }
    return disk_storage_save(ds);
}

bool storage_hook_remove(EtchStr key, void* user) {
    auto* ds = static_cast<DiskStorage*>(user);
    if (!ds || !key.chars || key.length == 0u) return false;
    for (uint32_t i = 0u; i < ds->count; ++i) {
        if (ds->entries[i].key_len == key.length &&
            std::memcmp(ds->entries[i].key, key.chars, key.length) == 0) {
            SDL_free(ds->entries[i].key);
            SDL_free(ds->entries[i].val);
            ds->entries[i] = ds->entries[--ds->count];
            return disk_storage_save(ds);
        }
    }
    return true;
}

uint32_t storage_hook_keys(EtchStr* out_keys, uint32_t max_keys, void* user) {
    const auto* ds = static_cast<const DiskStorage*>(user);
    if (!ds) return 0u;
    if (out_keys && max_keys > 0u) {
        const uint32_t n = ds->count < max_keys ? ds->count : max_keys;
        for (uint32_t i = 0u; i < n; ++i) {
            out_keys[i] = {ds->entries[i].key, ds->entries[i].key_len, true};
        }
    }
    return ds->count;
}

// ============================================================================
// Scaffolded Project Templates & Built-in Playground
// ============================================================================

static constexpr char kTsConfigJson[] =
R"JSON({
  "compilerOptions": {
    "target": "ES2022",
    "module": "ESNext",
    "moduleResolution": "bundler",
    "resolveJsonModule": true,
    "jsx": "react",
    "jsxFactory": "__jsx",
    "jsxFragmentFactory": "__frag",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": true
  },
  "include": ["**/*.ts", "**/*.tsx", ".inlay/inlay-env.d.ts", ".inlay/inlay-json.d.ts"]
}
)JSON";

static constexpr char kMetricCardTsx[] =
R"TSX(export interface MetricCardProps {
  label: string;
  value: string;
  hint?: string;
  accent?: boolean;
}

export const MetricCard = memo((props: MetricCardProps) => (
  <Col cls="flex-1 min-w-0 bg-elevated border border-subtle rounded-md p-3 gap-1">
    <Text cls="text-2xs font-mono text-muted tracking-wide">{props.label}</Text>
    <Text cls={props.accent ? 'text-xl font-semibold tabular-nums text-accent' : 'text-xl font-semibold tabular-nums text-primary'}>
      {props.value}
    </Text>
    {props.hint ? <Text cls="text-xs text-muted truncate">{props.hint}</Text> : null}
  </Col>
));
)TSX";

static constexpr char kStarterAppTsx[] =
R"TSX(import { MetricCard } from './components/MetricCard';

interface TaskItem {
  id: string;
  title: string;
  owner: string;
  latency: string;
  status: string;
}

const INITIAL_TASKS: TaskItem[] = [
  { id: 'INL-104', title: 'Transactional HMR staging for multi-file TSX', owner: 'core-ui',   latency: '0.42 ms', status: 'Ready' },
  { id: 'INL-108', title: 'Single-pass stem-darkened R8 glyph atlas',    owner: 'etch-gpu',  latency: '0.68 ms', status: 'Ready' },
  { id: 'INL-112', title: 'Zero-Node TypeScript erasure + ESM loader',   owner: 'runtime',   latency: '0.31 ms', status: 'Ready' },
  { id: 'INL-119', title: 'Declarative F12 node inspector overlay',      owner: 'devtools',  latency: '0.19 ms', status: 'In Review' },
  { id: 'INL-124', title: 'Disk-backed localStorage JSON persistence',   owner: 'host-cli',  latency: '0.12 ms', status: 'Ready' },
  { id: 'INL-129', title: 'Native GFM Markdown & code editor bridges',   owner: 'documents', latency: '0.54 ms', status: 'Queued' },
  { id: 'INL-133', title: 'Keyed memo() native POD subtree splicing',    owner: 'reconcile', latency: '0.16 ms', status: 'Ready' },
  { id: 'INL-137', title: 'Unfocused editor file-watcher wakeups',       owner: 'host-cli',  latency: '0.09 ms', status: 'Ready' },
  { id: 'INL-141', title: 'Auto-synced .inlay/inlay-env.d.ts export',    owner: 'tooling',   latency: '0.22 ms', status: 'Ready' },
  { id: 'INL-146', title: 'Dual-backend D3D12 & Vulkan visual parity',   owner: 'etch-gpu',  latency: '0.74 ms', status: 'In Review' }
];

const COLUMNS = [
  { key: 'id',      title: 'ID',      width: 82 },
  { key: 'title',   title: 'Work Item', minWidth: 200 },
  { key: 'owner',   title: 'Area',    width: 96 },
  { key: 'latency', title: 'Budget',  width: 84, numeric: true },
  { key: 'status',  title: 'Status',  width: 88, align: 'right' }
];

const OVERVIEW_DOC = [
  '## Quick Workflow',
  '',
  'Edit `app.tsx` or `components/MetricCard.tsx` and save. **`inlay-dev`** reloads changed modules transactionally while preserving live state.',
  '',
  '> [!NOTE]',
  '> Press **F12** to toggle the Declarative Node Inspector, **Ctrl+Shift+C** to pick nodes, and **Ctrl+Shift+L** to switch themes.',
  '',
  '| Shortcut | Action |',
  '| --- | --- |',
  '| `F12` | Toggle Inspector overlay |',
  '| `Ctrl+Shift+C` | Pick hovered node |',
  '| `Ctrl+Shift+L` | Switch Dark / Light |',
  '| `Ctrl+R` / `F5` | Force reload project |',
  '| `F11` | Toggle 32 px dev bar |'
].join('\n');

const STATUS_ORDER = ['Queued', 'In Review', 'Ready'];

function readStoredTab(): number {
  const raw = localStorage.getItem('inlay.starter.tab');
  const n = raw ? Number(raw) : 0;
  return n >= 0 && n <= 2 ? n : 0;
}

export function render() {
  const [tab, setTab] = useState<number>(readStoredTab);
  const [query, setQuery] = useState<string>(() => localStorage.getItem('inlay.starter.filter') || '');
  const [tasks, setTasks] = useState<TaskItem[]>(INITIAL_TASKS);
  const [selectedRow, setSelectedRow] = useState<number>(0);
  const [note, setNote] = useState<string>(() => localStorage.getItem('inlay.starter.note') || 'Verify Light & Dark parity before release.');

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (!q) return tasks;
    return tasks.filter(
      (t: TaskItem) =>
        t.id.toLowerCase().includes(q) ||
        t.title.toLowerCase().includes(q) ||
        t.owner.toLowerCase().includes(q) ||
        t.status.toLowerCase().includes(q)
    );
  }, [tasks, query]);

  const readyCount = useMemo(
    () => tasks.filter((t: TaskItem) => t.status === 'Ready').length,
    [tasks]
  );

  const onTabChange = (next: number) => {
    setTab(next);
    localStorage.setItem('inlay.starter.tab', String(next));
  };

  const onFilterChange = (val: string) => {
    setQuery(val);
    setSelectedRow(0);
    localStorage.setItem('inlay.starter.filter', val);
  };

  const onNoteChange = (val: string) => {
    setNote(val);
    localStorage.setItem('inlay.starter.note', val);
  };

  const addTask = () => {
    const nextNum = 130 + tasks.length;
    const item: TaskItem = {
      id: 'INL-' + String(nextNum),
      title: 'Prototype view #' + String(tasks.length + 1),
      owner: 'app',
      latency: '0.25 ms',
      status: 'Queued'
    };
    setTasks((prev: TaskItem[]) => [item, ...prev]);
    setSelectedRow(0);
  };

  const cycleStatus = () => {
    const target = filtered[selectedRow];
    if (!target) return;
    const idx = STATUS_ORDER.indexOf(target.status);
    const nextStatus = STATUS_ORDER[(idx + 1) % STATUS_ORDER.length];
    setTasks((prev: TaskItem[]) =>
      prev.map((t: TaskItem) => (t.id === target.id ? { ...t, status: nextStatus } : t))
    );
  };

  const selected = filtered[selectedRow] || null;

  return (
    <Col cls="w-full h-full bg-canvas">
      <Row cls="w-full h-12 px-5 items-center justify-between bg-surface border-b border-line">
        <Row cls="items-center gap-3">
          <Text cls="text-sm font-semibold text-primary">Inlay Workspace</Text>
          <Text cls="text-xs font-mono text-muted">app.tsx · native tsx</Text>
        </Row>
        <Tabs
          id="workspace-tabs"
          items={['Overview', 'Host Doc', 'Editor']}
          active={tab}
          fontSize={12}
          onChange={onTabChange}
        />
      </Row>

      {tab === 0 ? (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-4 overflow-hidden">
          <Row cls="w-full gap-3">
            <MetricCard label="RENDER ENGINE" value="Etch GPU" hint="Single-pass SDF + R8 atlas" />
            <MetricCard label="HMR LATENCY" value="< 2 ms" hint="Transactional QuickJS-NG" accent />
            <MetricCard label="IDLE JS TICKS" value="0 / s" hint="Cached native POD node tree" />
            <MetricCard
              label="WORK ITEMS"
              value={String(filtered.length) + ' / ' + String(tasks.length)}
              hint={String(readyCount) + ' verified ready'}
            />
          </Row>

          <Row cls="w-full flex-1 min-h-0 gap-4">
            <Col cls="flex-1 min-w-0 h-full bg-surface border border-subtle rounded-lg overflow-hidden">
              <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
                <Row cls="items-center gap-2">
                  <Text cls="text-xs font-semibold text-primary">Work Queue</Text>
                  <Text cls="text-2xs font-mono tabular-nums text-muted">
                    {String(filtered.length) + ' rows'}
                  </Text>
                </Row>
                <Row cls="items-center gap-2">
                  <Input
                    id="task-filter"
                    value={query}
                    placeholder="Filter tasks..."
                    width={210}
                    height={28}
                    fontSize={12}
                    onChange={onFilterChange}
                  />
                  <Button
                    id="add-task-btn"
                    variant="primary"
                    cls="h-7 px-3 rounded-md text-xs"
                    onClick={addTask}
                  >
                    + New Item
                  </Button>
                </Row>
              </Row>

              <Col cls="w-full flex-1 min-h-0 p-3">
                <Table
                  id="tasks-table"
                  cls="w-full h-full"
                  columns={COLUMNS}
                  rows={filtered}
                  headerHeight={32}
                  rowHeight={32}
                  cellPaddingX={12}
                  fontSize={12.5}
                  selectedRow={selectedRow}
                  onRowClick={(e: { row: number }) => setSelectedRow(e.row)}
                />
              </Col>

              <Row cls="w-full px-4 py-2 items-center justify-between border-t border-line bg-elevated">
                <Text cls="text-xs font-mono text-muted truncate">
                  {selected
                    ? selected.id + ' · ' + selected.title + ' [' + selected.status + ']'
                    : 'No matching items'}
                </Text>
                <Button
                  id="cycle-status-btn"
                  variant="default"
                  cls="h-6 px-2.5 rounded-sm text-xs"
                  onClick={cycleStatus}
                >
                  Advance Status
                </Button>
              </Row>
            </Col>

            <Col cls="w-[388px] shrink-0 h-full bg-surface border border-subtle rounded-lg overflow-hidden">
              <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
                <Text cls="text-xs font-semibold text-primary">Developer Guide</Text>
                <Text cls="text-2xs font-mono text-muted">inlay_doc · GFM</Text>
              </Row>
              <Col cls="w-full flex-1 min-h-0 px-4 py-3 scroll-y">
                <Doc id="starter-doc" autoHeight fontSize={13} markdown={OVERVIEW_DOC} />
              </Col>
              <Row cls="w-full px-4 py-2.5 gap-2 items-center border-t border-line bg-elevated">
                <Text cls="text-2xs font-mono text-muted shrink-0">NOTE</Text>
                <Input
                  id="persisted-note"
                  value={note}
                  placeholder="Saved in .inlay/storage.json"
                  cls="flex-1"
                  height={26}
                  fontSize={12}
                  onChange={onNoteChange}
                />
              </Row>
            </Col>
          </Row>
        </Col>
      ) : tab === 1 ? (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-3">
          <Col cls="w-full flex-1 min-h-0 bg-surface border border-subtle rounded-lg overflow-hidden">
            <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
              <Text cls="text-xs font-semibold text-primary">Host-Bound Document</Text>
              <Text cls="text-2xs font-mono text-muted">{'<Doc document="doc" />'}</Text>
            </Row>
            <Col cls="w-full flex-1 min-h-0 p-4">
              <Doc id="host-doc-view" document="doc" cls="w-full h-full" fontSize={14} />
            </Col>
          </Col>
        </Col>
      ) : (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-3">
          <Col cls="w-full flex-1 min-h-0 bg-surface border border-subtle rounded-lg overflow-hidden">
            <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
              <Text cls="text-xs font-semibold text-primary">Native Code Editor</Text>
              <Text cls="text-2xs font-mono text-muted">{'<CodeEditor buffer="editor" />'}</Text>
            </Row>
            <Col cls="w-full flex-1 min-h-0 p-3">
              <CodeEditor
                id="host-code-editor"
                buffer="editor"
                language="typescript"
                cls="w-full h-full"
                fontSize={13}
                lineNumbers
              />
            </Col>
          </Col>
        </Col>
      )}
    </Col>
  );
}
)TSX";

static constexpr char kBuiltinPlaygroundTsx[] =
R"TSX(interface IssueRow {
  id: string;
  title: string;
  area: string;
  assignee: string;
  status: 'Active' | 'Review' | 'Shipped';
  priority: 'High' | 'Normal' | 'Low';
  latency: string;
  online: boolean;
}

const ISSUES: IssueRow[] = [
  { id: 'INL-301', title: 'CSS absolute & inset positioning with negative corner badges', area: 'etch-layout', assignee: 'Elena Lin',  status: 'Shipped', priority: 'High',   latency: '0.18 ms', online: true },
  { id: 'INL-302', title: 'Zero-JS group-hover & focus-within cascade in C++ draw stack', area: 'inlay-ui',    assignee: 'Marcus Wu',  status: 'Shipped', priority: 'High',   latency: '0.00 ms', online: true },
  { id: 'INL-303', title: 'Inline rich text spans with clickable links, code pills & Kbd', area: 'etch-text',   assignee: 'Sora Sato',  status: 'Active',  priority: 'Normal', latency: '0.24 ms', online: true },
  { id: 'INL-304', title: 'Headless compound Tabs, Select, DropdownMenu & Table',         area: 'inlay-ui',    assignee: 'Elena Lin',  status: 'Active',  priority: 'High',   latency: '0.31 ms', online: true },
  { id: 'INL-305', title: '70 built-in Lucide vector icons with lazy GPU registration',    area: 'etch-slug',   assignee: 'Devon Park', status: 'Review',  priority: 'Normal', latency: '0.12 ms', online: false },
  { id: 'INL-306', title: 'Spring-driven Presence exit motion & heroId active pill',      area: 'etch-motion', assignee: 'Sora Sato',  status: 'Shipped', priority: 'Low',    latency: '0.09 ms', online: true }
];

const DEMO_MD = [
  '# Inlay )TSX" INLAY_VERSION_STRING R"TSX( Consumer UI Showcase',
  '',
  'Built natively with **QuickJS-NG TSX** and **Etch )TSX" ETCH_VERSION_STRING R"TSX( GPU drawing**. Zero Node.js, zero Electron, and **0 idle JS ticks**.',
  '',
  '> [!TIP]',
  '> Hover any issue row to reveal trailing actions via `group-hover:opacity-100`, click tabs for `heroId` spring gliding, or press **New Issue** to inspect `<Presence>` exit motion.',
  '',
  '```tsx',
  '<InputGroup cls="focus-within:border-accent focus-within:ring-accent/25">',
  '  <Icon name="search" size={14} cls="text-muted" />',
  '  <Input variant="bare" placeholder="Jump to issue or command..." />',
  '  <Kbd>⌘K</Kbd>',
  '</InputGroup>',
  '```'
].join('\n');

export function render() {
  const [nav, setNav] = useState<string>('issues');
  const [viewTab, setViewTab] = useState<string>('all');
  const [sortBy, setSortBy] = useState<string>('id');
  const [query, setQuery] = useState<string>('');
  const [workspace, setWorkspace] = useState<string>('inlay-core');
  const [priority, setPriority] = useState<string>('all');
  const [dialogOpen, setDialogOpen] = useState<boolean>(false);
  const [sheetOpen, setSheetOpen] = useState<boolean>(false);
  const [sheetSnap, setSheetSnap] = useState<number>(0);
  const [selectedId, setSelectedId] = useState<string>('INL-301');
  const [newTitle, setNewTitle] = useState<string>('');
  const [issues, setIssues] = useState<IssueRow[]>(ISSUES);
  const [notice, setNotice] = useState<string>('Ready');

  const frameTrend: [number, number][] = [
    [0, 50], [28, 44], [56, 47], [84, 34], [112, 38],
    [140, 26], [168, 29], [196, 20], [224, 22], [252, 14]
  ];

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    const list = issues.filter((it: IssueRow) => {
      if (viewTab === 'active' && it.status !== 'Active') return false;
      if (viewTab === 'shipped' && it.status !== 'Shipped') return false;
      if (priority !== 'all' && it.priority.toLowerCase() !== priority) return false;
      if (!q) return true;
      return it.id.toLowerCase().includes(q) || it.title.toLowerCase().includes(q) ||
             it.area.toLowerCase().includes(q) || it.assignee.toLowerCase().includes(q);
    });
    if (sortBy === 'budget') {
      return list.slice().sort((a: IssueRow, b: IssueRow) => parseFloat(b.latency) - parseFloat(a.latency));
    }
    return list;
  }, [issues, viewTab, priority, query, sortBy]);

  const selectedIssue = useMemo(
    () => issues.find((it: IssueRow) => it.id === selectedId) || issues[0],
    [issues, selectedId]
  );

  const shippedCount = useMemo(
    () => issues.filter((it: IssueRow) => it.status === 'Shipped').length,
    [issues]
  );

  const createIssue = () => {
    const t = newTitle.trim();
    if (!t) return;
    const next: IssueRow = {
      id: 'INL-' + String(301 + issues.length),
      title: t,
      area: 'inlay-ui',
      assignee: 'Elena Lin',
      status: 'Active',
      priority: 'Normal',
      latency: '0.15 ms',
      online: true
    };
    setIssues((prev: IssueRow[]) => [next, ...prev]);
    setNewTitle('');
    setDialogOpen(false);
    setNotice('Created ' + next.id);
  };

  const navItems = [
    { id: 'issues', label: 'Issues', icon: 'inbox', count: issues.length },
    { id: 'docs',   label: 'Docs',   icon: 'file-text', count: 0 },
    { id: 'editor', label: 'Editor', icon: 'code', count: 0 }
  ];

  return (
    <Box cls="w-full h-full bg-canvas" gridCols="228px 1fr">
      {/* Borderless Consumer Sidebar */}
      <Col cls="h-full bg-surface border-r border-line p-3 gap-3">
        <Row cls="w-full items-center justify-between px-1 py-0.5">
          <Row cls="items-center gap-2.5">
            <Box cls="relative">
              <Avatar name="Inlay Studio" shape="squircle" size={26} />
              <Box cls="absolute -top-0.5 -right-0.5 w-2.5 h-2.5 rounded-full bg-accent border border-surface" />
            </Box>
            <Col cls="gap-0">
              <Text cls="text-xs font-semibold text-primary">Inlay Studio</Text>
              <Text cls="text-2xs font-mono text-muted">v)TSX" INLAY_VERSION_STRING R"TSX( · Etch )TSX" ETCH_VERSION_STRING R"TSX(</Text>
            </Col>
          </Row>
          <DropdownMenu id="ws-menu">
            <Button variant="ghost" icon="more-horizontal" cls="w-7 h-7 p-0 rounded-md text-secondary hover:text-primary" />
            <MenuItem value="theme" icon="sun" shortcut="⇧⌘L" onSelect={() => action('toggleTheme')}>Toggle Theme</MenuItem>
            <MenuItem value="inspect" icon="crosshair" shortcut="F12" onSelect={() => action('toggleInspector')}>Node Inspector</MenuItem>
            <MenuSeparator />
            <MenuItem value="reload" icon="refresh-cw" shortcut="⌘R" onSelect={() => action('reload')}>Reload Surface</MenuItem>
          </DropdownMenu>
        </Row>

        <Select
          id="ws-select"
          value={workspace}
          cls="w-full h-8 px-2.5 rounded-md bg-elevated/70 border-subtle text-xs"
          onChange={(v: string) => { setWorkspace(v); setNotice('Switched to ' + v); }}
        >
          <Option value="inlay-core" label="Inlay Core">
            <Icon name="layers" size={14} cls="text-accent" />
            <Col cls="gap-0">
              <Text cls="text-xs font-medium text-primary">Inlay Core</Text>
              <Text cls="text-2xs text-muted">Declarative UI & Docs</Text>
            </Col>
          </Option>
          <Option value="etch-gpu" label="Etch GPU">
            <Icon name="zap" size={14} cls="text-warning" />
            <Col cls="gap-0">
              <Text cls="text-xs font-medium text-primary">Etch GPU</Text>
              <Text cls="text-2xs text-muted">D3D12 · Vulkan · Slug</Text>
            </Col>
          </Option>
        </Select>

        <Col cls="w-full gap-0.5 pt-1">
          <Text cls="px-2 pb-1 text-2xs font-semibold text-muted tracking-wide">WORKSPACE</Text>
          {navItems.map((item) => {
            const active = nav === item.id;
            return (
              <Row
                key={item.id}
                cls={active
                  ? 'relative w-full h-8 px-2.5 rounded-md items-center justify-between text-primary cursor-pointer'
                  : 'relative w-full h-8 px-2.5 rounded-md items-center justify-between text-secondary hover:bg-hover/60 hover:text-primary cursor-pointer transition-colors duration-150'}
                onClick={() => setNav(item.id)}
              >
                {active ? (
                  <Box
                    heroId="sidebar-active-pill"
                    cls="absolute inset-0 rounded-md bg-selected/85 pointer-events-none"
                  />
                ) : null}
                <Row cls="items-center gap-2.5">
                  <Icon name={item.icon} size={14} />
                  <Text cls={active ? 'text-xs font-semibold' : 'text-xs font-medium'}>{item.label}</Text>
                </Row>
                {item.count > 0 ? (
                  <Text cls="text-2xs font-mono tabular-nums text-muted">{String(item.count)}</Text>
                ) : null}
              </Row>
            );
          })}
        </Col>

        <Spacer />

        <Row cls="w-full pt-2.5 border-t border-line items-center justify-between px-1">
          <Row cls="items-center gap-2">
            <Avatar name="Elena Lin" size={26} status="online" />
            <Col cls="gap-0">
              <Text cls="text-xs font-medium text-primary">Elena Lin</Text>
              <Text cls="text-2xs text-muted truncate">{notice}</Text>
            </Col>
          </Row>
          <Button
            id="demo-theme"
            variant="ghost"
            icon="sun"
            cls="w-7 h-7 p-0 rounded-md text-muted hover:text-primary"
            onClick={() => action('toggleTheme')}
          />
        </Row>
      </Col>

      {/* Main Content Workspace */}
      <Col cls="h-full min-w-0 bg-canvas">
        {/* Top Command Bar */}
        <Row cls="w-full h-14 px-6 items-center justify-between gap-4 border-b border-line">
          <InputGroup cls="flex-1 max-w-[460px] h-9 px-3 rounded-lg bg-surface border border-subtle focus-within:border-accent focus-within:ring-accent/30 transition-colors duration-150">
            <Icon name="search" size={14} cls="text-muted" />
            <Input
              id="demo-search"
              variant="bare"
              value={query}
              placeholder="Search issues, areas, or people..."
              cls="flex-1 text-xs"
              height={26}
              fontSize={12.5}
              onChange={setQuery}
            />
            <Kbd>⌘K</Kbd>
          </InputGroup>

          <Row cls="items-center gap-2.5 shrink-0">
            <Select
              id="prio-select"
              value={priority}
              cls="h-8 px-2.5 rounded-md bg-surface border-subtle text-xs"
              onChange={setPriority}
            >
              <Option value="all" label="All Priorities"><Icon name="filter" size={13} cls="text-muted" /><Text cls="text-xs">All Priorities</Text></Option>
              <Option value="high" label="High"><Icon name="alert-circle" size={13} cls="text-danger" /><Text cls="text-xs">High</Text></Option>
              <Option value="normal" label="Normal"><Icon name="circle-dot" size={13} cls="text-accent" /><Text cls="text-xs">Normal</Text></Option>
              <Option value="low" label="Low"><Icon name="clock" size={13} cls="text-muted" /><Text cls="text-xs">Low</Text></Option>
            </Select>
            <Button
              id="demo-new-issue"
              variant="primary"
              icon="plus"
              cls="h-8 px-3 rounded-md text-xs font-medium"
              onClick={() => setDialogOpen(true)}
            >
              New Issue
            </Button>
          </Row>
        </Row>
)TSX" R"TSX(

        {nav === 'issues' ? (
          <Col cls="w-full flex-1 min-h-0 px-6 py-4 gap-4 overflow-hidden">
            {/* Baseline-Aligned Optical KPIs + GPU <Canvas> Telemetry Strip */}
            <Row cls="w-full items-center justify-between gap-4 pb-3 border-b border-line">
              <Row cls="items-baseline gap-6">
                <Col cls="gap-1">
                  <Text cls="text-2xs font-medium text-muted tracking-wide" wrap={false}>SHIPPED</Text>
                  <Row cls="items-baseline gap-1.5">
                    <Text cls="text-3xl font-semibold tabular-nums text-primary" wrap={false}>{String(shippedCount)}</Text>
                    <Text cls="text-xs font-mono text-muted" wrap={false}>{'/ ' + String(issues.length)}</Text>
                  </Row>
                </Col>
                <Col cls="gap-1">
                  <Text cls="text-2xs font-medium text-muted tracking-wide" wrap={false}>HMR RELOAD</Text>
                  <Row cls="items-baseline gap-1.5">
                    <Text cls="text-3xl font-semibold tabular-nums text-accent" wrap={false}>0.38</Text>
                    <Text cls="text-xs font-mono text-muted" wrap={false}>ms</Text>
                  </Row>
                </Col>
                <Col cls="gap-1">
                  <Text cls="text-2xs font-medium text-muted tracking-wide" wrap={false}>IDLE JS</Text>
                  <Row cls="items-baseline gap-1.5">
                    <Text cls="text-3xl font-semibold tabular-nums text-primary" wrap={false}>0</Text>
                    <Text cls="text-xs font-mono text-muted" wrap={false}>ticks</Text>
                  </Row>
                </Col>
              </Row>

              {/* Zero-JS GPU <Canvas> Sparkline + Radial Ring Gauge */}
              <Box cls="flex-1 min-w-0 max-w-[360px] h-[64px] rounded-lg bg-surface/70 border border-line px-2 py-1">
                <Canvas
                  id="gpu-telemetry-canvas"
                  width="100%"
                  height={56}
                  viewBox="0 0 340 60"
                  onClick={(ev) => setNotice('Canvas ' + Math.round(ev.u * 100) + '%')}
                >
                  <CanvasLine from={[0, 46]} to={[252, 46]} color="var(--etch-border-line)" thickness={1} />
                  <CanvasArea
                    points={frameTrend}
                    baselineY={58}
                    topColor="#6366f155"
                    bottomColor="#6366f100"
                    smooth
                  />
                  <CanvasPolyline points={frameTrend} color="#818cf8" thickness={2} />
                  <CanvasCircle cx={252} cy={14} r={3.5} fill="#818cf8" stroke="#ffffff" strokeWidth={1.5} />
                  <CanvasText x={2} y={4} text="GPU FRAME BUDGET" fontSize={8.5} font="semibold" color="var(--etch-text-muted)" />
                  <CanvasText x={2} y={16} text="0.21 ms avg" fontSize={10} font="mono" color="var(--etch-text-primary)" />
                  <CanvasRing
                    center={[304, 30]}
                    radius={20}
                    thickness={3.5}
                    startAngle={-90}
                    progress={0.94}
                    color="var(--etch-accent)"
                    trackColor="var(--etch-border-subtle)"
                    roundCaps
                  />
                  <CanvasText x={304} y={24} text="94%" fontSize={10} font="semibold" align="center" color="var(--etch-text-primary)" />
                </Canvas>
              </Box>

              <Row cls="items-center gap-2 shrink-0">
                <Tabs id="issue-tabs" variant="pill" value={viewTab} onChange={setViewTab}>
                  <Tab value="all">
                    <Icon name="layout-grid" size={13} />
                    <Text cls="text-xs">All</Text>
                  </Tab>
                  <Tab value="active">
                    <Icon name="circle-dot" size={13} />
                    <Text cls="text-xs">Active</Text>
                  </Tab>
                  <Tab value="shipped">
                    <Icon name="check-circle" size={13} />
                    <Text cls="text-xs">Shipped</Text>
                  </Tab>
                </Tabs>
                <Button
                  id="demo-sort-flip"
                  variant="ghost"
                  icon="chevrons-up-down"
                  cls="h-7 px-2 rounded-md text-xs text-secondary hover:text-primary"
                  onClick={() => {
                    const next = sortBy === 'id' ? 'budget' : 'id';
                    setSortBy(next);
                    setNotice('FLIP sorted by ' + next);
                  }}
                >
                  {sortBy === 'id' ? 'ID' : 'Budget'}
                </Button>
                <Button
                  id="demo-open-sheet"
                  variant="ghost"
                  icon="panel-right"
                  cls="h-7 px-2 rounded-md text-xs text-secondary hover:text-primary"
                  onClick={() => setSheetOpen(true)}
                >
                  Sheet
                </Button>
              </Row>
            </Row>

            {/* Composable Rich Table with animateChildren FLIP + group-hover actions */}
            <Table
              id="issues-table"
              gridCols="1fr 144px 104px 108px"
              cls="w-full flex-1 min-h-0 bg-surface/60 border border-line rounded-lg"
              stickyHeader
              animateChildren
              striped={false}
            >
              <TableHeader>
                <TableCell>Issue</TableCell>
                <TableCell>Owner</TableCell>
                <TableCell>Status</TableCell>
                <TableCell align="right">Budget</TableCell>
              </TableHeader>
              {filtered.map((it: IssueRow) => (
                <TableRow
                  key={it.id}
                  cls="group hover:bg-hover/50 transition-colors duration-150"
                  onClick={() => {
                    setSelectedId(it.id);
                    setSheetOpen(true);
                    setNotice('Inspecting ' + it.id);
                  }}
                >
                  <TableCell>
                    <Row cls="items-center gap-2.5 min-w-0">
                      <Icon
                        name={it.status === 'Shipped' ? 'check-circle' : (it.status === 'Review' ? 'eye' : 'circle-dot')}
                        size={14}
                        cls={it.status === 'Shipped' ? 'text-success' : (it.status === 'Review' ? 'text-warning' : 'text-accent')}
                      />
                      <Col cls="gap-0.5 min-w-0">
                        <Row cls="items-center gap-2">
                          <Text cls="text-xs font-mono text-muted shrink-0">{it.id}</Text>
                          <Text cls="text-xs font-medium text-primary truncate">{it.title}</Text>
                        </Row>
                        <Text cls="text-2xs text-muted">
                          Area <code>{it.area}</code> · Priority <b>{it.priority}</b>
                        </Text>
                      </Col>
                    </Row>
                  </TableCell>
                  <TableCell>
                    <Row cls="items-center gap-2">
                      <Avatar name={it.assignee} size={20} status={it.online ? 'online' : 'offline'} />
                      <Text cls="text-xs text-secondary truncate">{it.assignee}</Text>
                    </Row>
                  </TableCell>
                  <TableCell>
                    <Badge variant={it.status === 'Shipped' ? 'success' : (it.status === 'Review' ? 'warning' : 'accent')}>
                      {it.status}
                    </Badge>
                  </TableCell>
                  <TableCell align="right">
                    <Row cls="relative w-full items-center justify-end">
                      <Text cls="text-xs font-mono tabular-nums text-muted group-hover:opacity-0 transition-opacity duration-150" wrap={false}>{it.latency}</Text>
                      <Row cls="absolute right-0 items-center gap-0.5 opacity-0 group-hover:opacity-100 transition-opacity duration-150">
                        <Button
                          variant="ghost"
                          icon="copy"
                          cls="w-6 h-6 p-0 rounded-sm text-muted hover:text-primary"
                          onClick={() => setNotice('Copied ' + it.id)}
                        />
                        <Button
                          variant="ghost"
                          icon="external-link"
                          cls="w-6 h-6 p-0 rounded-sm text-muted hover:text-primary"
                          onClick={() => setNotice('Opened ' + it.id)}
                        />
                      </Row>
                    </Row>
                  </TableCell>
                </TableRow>
              ))}
            </Table>

            {/* Inline Rich Text Strip with <Icon>, <b>, <code>, <Kbd>, and clickable <Link> */}
            <Row cls="w-full items-center justify-between pt-1">
              <Text cls="text-xs text-secondary">
                <Icon name="sparkles" size={13} cls="text-accent" /> Tip: Hover any row for zero-JS <code>group-hover:</code> actions, press <Kbd>F12</Kbd> for Inspector, or open <Link href="release-)TSX" INLAY_VERSION_STRING R"TSX(" onClick={() => setNav('docs')}>Release Notes</Link>.
              </Text>
              <Button
                id="demo-inspector"
                variant="ghost"
                icon="crosshair"
                cls="h-7 px-2.5 rounded-md text-xs text-muted hover:text-primary"
                onClick={() => action('toggleInspector')}
              >
                Inspect Tree
              </Button>
            </Row>
          </Col>
        ) : nav === 'docs' ? (
          <Col cls="w-full flex-1 min-h-0 px-6 py-5 overflow-hidden">
            <Doc id="demo-overview-doc" cls="w-full h-full" fontSize={14} markdown={DEMO_MD} />
          </Col>
        ) : (
          <Col cls="w-full flex-1 min-h-0 p-5 overflow-hidden">
            <CodeEditor
              id="demo-editor"
              buffer="editor"
              language="typescript"
              cls="w-full h-full rounded-lg border border-line"
              fontSize={13}
              lineNumbers
            />
          </Col>
        )}
      </Col>

      {/* Physics <Sheet> Drawer with velocity-inherited snap points + onPaint <Canvas> + <Swipeable> */}
)TSX" R"TSX(
      <Sheet
        id="issue-sheet"
        open={sheetOpen}
        edge="right"
        extent={360}
        snapPoints={[340, 480]}
        snapIndex={sheetSnap}
        onSnapChange={setSheetSnap}
        onClose={() => setSheetOpen(false)}
        backdropBlur={16}
      >
        <Col cls="w-full h-full p-5 gap-4">
          <Row cls="w-full items-center justify-between">
            <Row cls="items-center gap-2">
              <Badge variant="accent">{selectedIssue.id}</Badge>
              <Text cls="text-xs font-mono text-muted">{selectedIssue.area}</Text>
            </Row>
            <Button variant="ghost" icon="x" cls="w-7 h-7 p-0 rounded-md" onClick={() => setSheetOpen(false)} />
          </Row>
          <Text cls="text-base font-semibold text-primary">{selectedIssue.title}</Text>
          <Row cls="items-center gap-2.5">
            <Avatar name={selectedIssue.assignee} size={24} status={selectedIssue.online ? 'online' : 'offline'} />
            <Text cls="text-xs text-secondary">{selectedIssue.assignee}</Text>
            <Spacer />
            <Badge variant={selectedIssue.status === 'Shipped' ? 'success' : 'accent'}>{selectedIssue.status}</Badge>
          </Row>
          <Col cls="w-full gap-1.5 pt-2 border-t border-line">
            <Text cls="text-2xs font-semibold text-muted tracking-wide">PASS BREAKDOWN (GPU onPaint)</Text>
            <Canvas
              id="sheet-budget-canvas"
              width="100%"
              height={76}
              viewBox="0 0 300 76"
              onPaint={(ctx) => {
                ctx.rect(0, 12, 118, 18, { radius: 4, fill: '#6366f1' });
                ctx.rect(122, 12, 92, 18, { radius: 4, fill: '#38bdf8' });
                ctx.rect(218, 12, 80, 18, { radius: 4, fill: '#34d399' });
                ctx.text(0, 38, 'Layout 0.08ms', { fontSize: 9.5, font: 'mono', color: 'var(--etch-text-muted)' });
                ctx.text(122, 38, 'Slug 0.06ms', { fontSize: 9.5, font: 'mono', color: 'var(--etch-text-muted)' });
                ctx.text(218, 38, 'GPU 0.04ms', { fontSize: 9.5, font: 'mono', color: 'var(--etch-text-muted)' });
              }}
            />
          </Col>
          <Swipeable
            id="sheet-swipe-card"
            cls="w-full rounded-lg border border-line"
            threshold={64}
            leftBg="#22c55e"
            leftIcon="check"
            leftLabel="Ship"
            rightBg="#ef4444"
            rightIcon="trash"
            rightLabel="Close"
            onSwipeLeft={() => { setNotice('Dismissed ' + selectedIssue.id); setSheetOpen(false); }}
            onSwipeRight={() => { setNotice('Verified ' + selectedIssue.id); }}
          >
            <Row cls="w-full bg-surface p-3 items-center justify-between gap-2">
              <Row cls="items-center gap-2 min-w-0">
                <Icon name="sliders-horizontal" size={14} cls="text-muted shrink-0" />
                <Text cls="text-xs text-secondary">Swipe card for momentum action</Text>
              </Row>
              <Kbd>Drag</Kbd>
            </Row>
          </Swipeable>
        </Col>
      </Sheet>

      {/* Headless <Dialog> with <Presence> smooth enter/exit spring motion */}
      <Dialog id="new-issue-dialog" headless open={dialogOpen} onClose={() => setDialogOpen(false)} cls="w-[460px] p-0 overflow-hidden">
        <Col cls="w-full p-4 gap-3">
          <Row cls="w-full items-center justify-between">
            <Row cls="items-center gap-2">
              <Icon name="sparkles" size={15} cls="text-accent" />
              <Text cls="text-sm font-semibold text-primary">Create Issue</Text>
            </Row>
            <Kbd>ESC</Kbd>
          </Row>
          <InputGroup cls="w-full h-9 px-3 rounded-md bg-surface border border-subtle focus-within:border-accent">
            <Input
              id="new-issue-title"
              variant="bare"
              value={newTitle}
              placeholder="Issue title..."
              cls="flex-1 text-xs"
              height={26}
              fontSize={13}
              onChange={setNewTitle}
              onSubmit={createIssue}
            />
          </InputGroup>
          <Row cls="w-full items-center justify-end gap-2 pt-1">
            <Button variant="ghost" cls="h-7 px-3 rounded-md text-xs" onClick={() => setDialogOpen(false)}>Cancel</Button>
            <Button variant="primary" icon="check" cls="h-7 px-3 rounded-md text-xs" onClick={createIssue}>Create</Button>
          </Row>
        </Col>
      </Dialog>
    </Box>
  );
}
)TSX";

static constexpr char kDefaultHostDocMd[] =
R"MD(# Inlay Native Host Document

This document is pre-bound as **`doc`** on every `inlay-dev` surface. Render it from any TSX component with `<Doc document="doc" />`.

> [!NOTE]
> `InlayDoc` parses CommonMark + GFM tables, alerts, task lists, native TeX math ($E = mc^2$), and Mermaid diagrams natively on the GPU without an embedded browser.

## Pre-Wired Host Bindings

| Binding | Type | Usage |
| --- | --- | --- |
| `doc` | `DocumentName` | `<Doc document="doc" />` |
| `editor` | `BufferName` | `<CodeEditor buffer="editor" />` |
| `toggleTheme` | `ActionName` | `action('toggleTheme')` |
| `toggleInspector` | `ActionName` | `action('toggleInspector')` |
| `pickElement` | `ActionName` | `action('pickElement')` |
| `reload` | `ActionName` | `action('reload')` |

## Persistence & Modules

- `localStorage.getItem` / `setItem` persist to `.inlay/storage.json`.
- Local relative imports (`./components/MetricCard`) hot-reload automatically.
- `.inlay/inlay-env.d.ts` stays synced for full TypeScript IntelliSense.
)MD";

static constexpr char kDefaultEditorCode[] =
R"TS(// Pre-bound native EtchTextBuffer ("editor")
// Render with <CodeEditor buffer="editor" language="typescript" />

export interface SurfaceMetrics {
  readonly nodes: number;
  readonly idleJsTicks: number;
  readonly reloadMs: number;
}

export function formatBudget(m: SurfaceMetrics): string {
  return `${m.nodes} nodes · ${m.reloadMs.toFixed(2)} ms HMR · ${m.idleJsTicks} idle ticks`;
}
)TS";

// ============================================================================
// Multi-File Local ESM Watcher
// ============================================================================

struct WatchedModule {
    char rel_path[kRelPathCap];
    char full_path[kPathCap];
    SDL_Time modify_time;
    uint64_t size;
    uint64_t content_hash;
    bool seen_in_scan;
};

struct ProjectWatcher {
    char project_root[kPathCap];
    char entry_dir[kPathCap];
    char entry_abs_path[kPathCap];
    char entry_hmr_path[kPathCap];
    char entry_rel_path[kRelPathCap];
#if !defined(_WIN32)
    char posix_dir_prefix[kRelPathCap];
#endif
    SDL_Time entry_mtime;
    uint64_t entry_size;
    uint64_t entry_hash;
    bool hmr_initialized;

    WatchedModule* modules;
    uint32_t module_count;
    uint32_t module_cap;
};

void watcher_free(ProjectWatcher* w) noexcept {
    if (!w) return;
    SDL_free(w->modules);
    w->modules = nullptr;
    w->module_count = 0u;
    w->module_cap = 0u;
}

bool watcher_register_module(InlaySurface* s, const ProjectWatcher* w,
                             const char* rel_path, const char* src, size_t len) noexcept {
    if (!s || !rel_path || !rel_path[0]) return false;
    const EtchStr name_str = {rel_path, static_cast<uint32_t>(std::strlen(rel_path)), false};
    const EtchStr src_str = {src ? src : "", static_cast<uint32_t>(len), false};
    bool ok = inlay_surface_register_module(s, name_str, src_str);
#if !defined(_WIN32)
    if (ok && w && w->posix_dir_prefix[0]) {
        char aliased[kRelPathCap] = {};
        const int n = std::snprintf(aliased, sizeof(aliased), "%s/%s", w->posix_dir_prefix, rel_path);
        if (n > 0 && static_cast<size_t>(n) < sizeof(aliased)) {
            const EtchStr alias_str = {aliased, static_cast<uint32_t>(n), false};
            (void)inlay_surface_register_module(s, alias_str, src_str);
        }
    }
#else
    (void)w;
#endif
    return ok;
}

void watcher_unregister_module(InlaySurface* s, const ProjectWatcher* w,
                               const char* rel_path) noexcept {
    if (!s || !rel_path || !rel_path[0]) return;
    const EtchStr name_str = {rel_path, static_cast<uint32_t>(std::strlen(rel_path)), false};
    (void)inlay_surface_unregister_module(s, name_str);
#if !defined(_WIN32)
    if (w && w->posix_dir_prefix[0]) {
        char aliased[kRelPathCap] = {};
        const int n = std::snprintf(aliased, sizeof(aliased), "%s/%s", w->posix_dir_prefix, rel_path);
        if (n > 0 && static_cast<size_t>(n) < sizeof(aliased)) {
            const EtchStr alias_str = {aliased, static_cast<uint32_t>(n), false};
            (void)inlay_surface_unregister_module(s, alias_str);
        }
    }
#else
    (void)w;
#endif
}

struct ScanCtx {
    ProjectWatcher* w;
    InlaySurface* surface;
    const char* rel_prefix;
    uint32_t depth;
    bool force_reload;
    bool force_content_check;
    bool any_module_changed;
    bool complete = true;
};

void scan_directory_recursive(ScanCtx* ctx, const char* dir_path, const char* rel_prefix, uint32_t depth) noexcept;

SDL_EnumerationResult SDLCALL scan_dir_cb(void* userdata, const char* dirname, const char* fname) {
    auto* ctx = static_cast<ScanCtx*>(userdata);
    if (!ctx || !fname || !fname[0]) return SDL_ENUM_CONTINUE;

    char full[kPathCap] = {};
    if (!join_path(dirname, fname, full, sizeof(full))) { ctx->complete = false; return SDL_ENUM_CONTINUE; }

    SDL_PathInfo info = {};
    if (!SDL_GetPathInfo(full, &info)) { ctx->complete = false; return SDL_ENUM_CONTINUE; }

    char rel[kRelPathCap] = {};
    if (ctx->rel_prefix && ctx->rel_prefix[0]) {
        const int n = std::snprintf(rel, sizeof(rel), "%s/%s", ctx->rel_prefix, fname);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(rel)) { ctx->complete = false; return SDL_ENUM_CONTINUE; }
    } else {
        if (!copy_cstr(rel, sizeof(rel), fname)) { ctx->complete = false; return SDL_ENUM_CONTINUE; }
    }
    normalize_slashes_forward(rel);

    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        if (is_ignored_dir_name(fname)) return SDL_ENUM_CONTINUE;
        if (ctx->depth < kMaxScanDepth) {
            scan_directory_recursive(ctx, full, rel, ctx->depth + 1u);
        } else ctx->complete = false;
        return SDL_ENUM_CONTINUE;
    }

    if (info.type != SDL_PATHTYPE_FILE || !is_script_module_name(fname)) {
        return SDL_ENUM_CONTINUE;
    }

    // Skip the entry script itself (loaded via HMR entry path).
#if defined(_WIN32)
    if (str_ieq(rel, ctx->w->entry_rel_path)) return SDL_ENUM_CONTINUE;
#else
    if (std::strcmp(rel, ctx->w->entry_rel_path) == 0) return SDL_ENUM_CONTINUE;
#endif

    // Check if already tracked.
    ProjectWatcher* w = ctx->w;
    for (uint32_t i = 0u; i < w->module_count; ++i) {
        auto& m = w->modules[i];
#if defined(_WIN32)
        const bool same = str_ieq(m.rel_path, rel);
#else
        const bool same = std::strcmp(m.rel_path, rel) == 0;
#endif
        if (!same) continue;

        m.seen_in_scan = true;
        if (ctx->force_reload || ctx->force_content_check ||
            m.modify_time != info.modify_time || m.size != info.size) {
            size_t flen = 0u;
            auto* fdata = static_cast<char*>(SDL_LoadFile(full, &flen));
            if (fdata) {
                const uint64_t h = fnv1a_64(fdata, flen);
                m.modify_time = info.modify_time;
                m.size = info.size;
                if (h != m.content_hash || ctx->force_reload) {
                    m.content_hash = h;
                    if (!watcher_register_module(ctx->surface, w, m.rel_path, fdata, flen)) ctx->complete = false;
                    ctx->any_module_changed = true;
                }
                SDL_free(fdata);
            } else ctx->complete = false;
        }
        return SDL_ENUM_CONTINUE;
    }

    // New module discovered on disk.
    if (w->module_count >= kMaxWatchedModules) {
        ctx->complete = false;
        std::fprintf(stderr, "inlay-dev: watched module cap (%u) reached; skipping '%s'\n",
                     kMaxWatchedModules, rel);
        return SDL_ENUM_CONTINUE;
    }
    size_t flen = 0u;
    auto* fdata = static_cast<char*>(SDL_LoadFile(full, &flen));
    if (!fdata) { ctx->complete = false; return SDL_ENUM_CONTINUE; }

    if (w->module_count == w->module_cap) {
        uint32_t ncap = w->module_cap ? w->module_cap * 2u : 16u;
        if (ncap > kMaxWatchedModules) ncap = kMaxWatchedModules;
        auto* mem = static_cast<WatchedModule*>(SDL_realloc(w->modules, size_t(ncap) * sizeof(WatchedModule)));
        if (!mem) {
            ctx->complete = false;
            SDL_free(fdata);
            return SDL_ENUM_CONTINUE;
        }
        w->modules = mem;
        w->module_cap = ncap;
    }

    auto& dst = w->modules[w->module_count++];
    dst = {};
    copy_cstr(dst.rel_path, sizeof(dst.rel_path), rel);
    copy_cstr(dst.full_path, sizeof(dst.full_path), full);
    dst.modify_time = info.modify_time;
    dst.size = info.size;
    dst.content_hash = fnv1a_64(fdata, flen);
    dst.seen_in_scan = true;

    if (!watcher_register_module(ctx->surface, w, dst.rel_path, fdata, flen)) ctx->complete = false;
    ctx->any_module_changed = true;
    SDL_free(fdata);
    return SDL_ENUM_CONTINUE;
}

void scan_directory_recursive(ScanCtx* ctx, const char* dir_path, const char* rel_prefix, uint32_t depth) noexcept {
    ScanCtx sub = *ctx;
    sub.rel_prefix = rel_prefix;
    sub.depth = depth;
    const bool enumerated = SDL_EnumerateDirectory(dir_path, scan_dir_cb, &sub);
    ctx->complete = enumerated && sub.complete;
    ctx->any_module_changed = sub.any_module_changed;
}

// ============================================================================
// Host Runtime State & Surface Bindings
// ============================================================================

struct DevHost {
    etch::Context* ctx;
    SDL_Window* window;
    InlaySurface* surface;
    InlayDoc* doc;
    InlayImageLoader* image_loader;
    EtchTextBuffer* editor_buf;

    DiskStorage storage;
    ProjectWatcher watcher;

    bool headless;
    bool watch_disk;
    bool light_mode;
    bool show_toolbar;
    bool start_inspect;
    bool sync_types;
    bool force_reload_requested;

    uint32_t viewport_w;
    uint32_t viewport_h;
    uint64_t last_watch_ticks;
    double last_reload_ms;
    uint64_t last_reload_count;

    char display_label[160];
};

void apply_host_theme(DevHost* host, bool light) noexcept {
    host->light_mode = light;
    etch::set_theme(light ? etch::Theme::light() : etch::Theme::dark(), host->ctx);
    etch::request_redraw(host->ctx);
}

void action_toggle_theme(InlaySurface*, EtchStr, void* user) {
    auto* host = static_cast<DevHost*>(user);
    if (!host || !host->ctx) return;
    apply_host_theme(host, !host->light_mode);
}

void action_toggle_inspector(InlaySurface* s, EtchStr, void* user) {
    auto* host = static_cast<DevHost*>(user);
    if (!s) return;
    inlay_surface_set_inspector_open(s, !inlay_surface_inspector_open(s));
    if (host && host->ctx) etch::request_redraw(host->ctx);
}

void action_pick_element(InlaySurface* s, EtchStr, void* user) {
    auto* host = static_cast<DevHost*>(user);
    if (!s) return;
    const bool next = !inlay_surface_inspector_pick_mode(s);
    if (next && !inlay_surface_inspector_open(s)) {
        inlay_surface_set_inspector_open(s, true);
    }
    inlay_surface_set_inspector_pick_mode(s, next);
    if (host && host->ctx) etch::request_redraw(host->ctx);
}

void action_reload(InlaySurface*, EtchStr, void* user) {
    auto* host = static_cast<DevHost*>(user);
    if (!host) return;
    host->force_reload_requested = true;
    if (host->ctx) etch::request_redraw(host->ctx);
}

void on_surface_console(InlaySurface*, InlayConsoleLevel level, EtchStr message, void*) {
    FILE* stream = (level >= INLAY_CONSOLE_WARN) ? stderr : stdout;
    const char* tag = "log";
    if (level == INLAY_CONSOLE_DEBUG) tag = "debug";
    else if (level == INLAY_CONSOLE_WARN) tag = "warn";
    else if (level == INLAY_CONSOLE_ERROR) tag = "error";
    std::fprintf(stream, "[inlay:%s] %.*s\n", tag,
                 static_cast<int>(message.length),
                 message.chars ? message.chars : "");
    std::fflush(stream);
}

void bind_default_host_surface_api(InlaySurface* surface, InlayDoc* doc,
                                   EtchTextBuffer* editor_buf, DevHost* host) noexcept {
    if (!surface) return;
    if (doc) (void)inlay_surface_bind_document(surface, ETCH_STR_LIT("doc"), doc);
    if (editor_buf) (void)inlay_surface_bind_text_buffer(surface, ETCH_STR_LIT("editor"), editor_buf);
    (void)inlay_surface_bind_action(surface, ETCH_STR_LIT("toggleTheme"), action_toggle_theme, host);
    (void)inlay_surface_bind_action(surface, ETCH_STR_LIT("toggleInspector"), action_toggle_inspector, host);
    (void)inlay_surface_bind_action(surface, ETCH_STR_LIT("pickElement"), action_pick_element, host);
    (void)inlay_surface_bind_action(surface, ETCH_STR_LIT("reload"), action_reload, host);
}

bool byte_buf_append_lit(ByteBuf* b, const char* s) noexcept {
    return s ? byte_buf_append(b, s, std::strlen(s)) : true;
}

struct JsonDtsCursor {
    const char* src;
    size_t len;
    size_t pos;
    void skip_ws() noexcept {
        while (pos < len && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
    }
    bool parse_raw_string(size_t* out_start, size_t* out_end) noexcept {
        skip_ws();
        if (pos >= len || src[pos] != '"') return false;
        const size_t st = pos++;
        while (pos < len) {
            const unsigned char ch = static_cast<unsigned char>(src[pos]);
            if (ch < 0x20u) return false;
            if (ch == '\\') {
                if (pos + 1u >= len) return false;
                pos += 2u;
                continue;
            }
            if (ch == '"') {
                ++pos;
                if (out_start) *out_start = st;
                if (out_end) *out_end = pos;
                return true;
            }
            ++pos;
        }
        return false;
    }
};

bool emit_json_ts_type(JsonDtsCursor& c, ByteBuf* out, uint32_t depth) noexcept {
    if (depth > 16u) return byte_buf_append_lit(out, "unknown");
    c.skip_ws();
    if (c.pos >= c.len) return false;
    const char ch = c.src[c.pos];
    if (ch == '"') {
        if (!c.parse_raw_string(nullptr, nullptr)) return false;
        return byte_buf_append_lit(out, "string");
    }
    if (ch == '{') {
        ++c.pos;
        c.skip_ws();
        if (c.pos < c.len && c.src[c.pos] == '}') {
            ++c.pos;
            return byte_buf_append_lit(out, "Record<string, never>");
        }
        if (!byte_buf_append_lit(out, "{\n")) return false;
        for (;;) {
            size_t ks = 0u, ke = 0u;
            if (!c.parse_raw_string(&ks, &ke)) return false;
            c.skip_ws();
            if (c.pos >= c.len || c.src[c.pos] != ':') return false;
            ++c.pos;
            for (uint32_t ind = 0u; ind <= depth + 1u; ++ind) {
                if (!byte_buf_append_lit(out, "  ")) return false;
            }
            if (!byte_buf_append(out, c.src + ks, ke - ks) || !byte_buf_append_lit(out, ": ")) return false;
            if (!emit_json_ts_type(c, out, depth + 1u)) return false;
            if (!byte_buf_append_lit(out, ";\n")) return false;
            c.skip_ws();
            if (c.pos >= c.len) return false;
            if (c.src[c.pos] == ',') { ++c.pos; continue; }
            if (c.src[c.pos] == '}') {
                ++c.pos;
                for (uint32_t ind = 0u; ind <= depth; ++ind) {
                    if (!byte_buf_append_lit(out, "  ")) return false;
                }
                return byte_buf_append_lit(out, "}");
            }
            return false;
        }
    }
    if (ch == '[') {
        ++c.pos;
        c.skip_ws();
        if (c.pos < c.len && c.src[c.pos] == ']') {
            ++c.pos;
            return byte_buf_append_lit(out, "unknown[]");
        }
        ByteBuf elem = {};
        const bool first_ok = emit_json_ts_type(c, &elem, depth + 1u);
        if (!first_ok) { byte_buf_free(&elem); return false; }
        for (;;) {
            c.skip_ws();
            if (c.pos >= c.len) { byte_buf_free(&elem); return false; }
            if (c.src[c.pos] == ',') {
                ++c.pos;
                ByteBuf discard = {};
                const bool ok_e = emit_json_ts_type(c, &discard, depth + 1u);
                byte_buf_free(&discard);
                if (!ok_e) { byte_buf_free(&elem); return false; }
                continue;
            }
            if (c.src[c.pos] == ']') {
                ++c.pos;
                const bool ok_a = byte_buf_append_lit(out, "Array<") &&
                                  byte_buf_append(out, elem.data, elem.len) &&
                                  byte_buf_append_lit(out, ">");
                byte_buf_free(&elem);
                return ok_a;
            }
            byte_buf_free(&elem);
            return false;
        }
    }
    if (c.pos + 4u <= c.len && std::memcmp(c.src + c.pos, "true", 4u) == 0) {
        c.pos += 4u;
        return byte_buf_append_lit(out, "boolean");
    }
    if (c.pos + 5u <= c.len && std::memcmp(c.src + c.pos, "false", 5u) == 0) {
        c.pos += 5u;
        return byte_buf_append_lit(out, "boolean");
    }
    if (c.pos + 4u <= c.len && std::memcmp(c.src + c.pos, "null", 4u) == 0) {
        c.pos += 4u;
        return byte_buf_append_lit(out, "null");
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        if (c.src[c.pos] == '-') ++c.pos;
        if (c.pos >= c.len || c.src[c.pos] < '0' || c.src[c.pos] > '9') return false;
        while (c.pos < c.len && c.src[c.pos] >= '0' && c.src[c.pos] <= '9') ++c.pos;
        if (c.pos < c.len && c.src[c.pos] == '.') {
            ++c.pos;
            if (c.pos >= c.len || c.src[c.pos] < '0' || c.src[c.pos] > '9') return false;
            while (c.pos < c.len && c.src[c.pos] >= '0' && c.src[c.pos] <= '9') ++c.pos;
        }
        if (c.pos < c.len && (c.src[c.pos] == 'e' || c.src[c.pos] == 'E')) {
            ++c.pos;
            if (c.pos < c.len && (c.src[c.pos] == '+' || c.src[c.pos] == '-')) ++c.pos;
            if (c.pos >= c.len || c.src[c.pos] < '0' || c.src[c.pos] > '9') return false;
            while (c.pos < c.len && c.src[c.pos] >= '0' && c.src[c.pos] <= '9') ++c.pos;
        }
        return byte_buf_append_lit(out, "number");
    }
    return false;
}

struct JsonDtsList {
    char (*rel_paths)[kRelPathCap];
    uint32_t count;
    uint32_t cap;
};

struct JsonDtsScanCtx {
    JsonDtsList* list;
    const char* rel_prefix;
    uint32_t depth;
};

void scan_json_dts_dir(JsonDtsScanCtx* ctx, const char* dir_path, const char* rel_prefix, uint32_t depth) noexcept;

SDL_EnumerationResult SDLCALL scan_json_dts_cb(void* userdata, const char* dirname, const char* fname) {
    auto* ctx = static_cast<JsonDtsScanCtx*>(userdata);
    if (!ctx || !fname || !fname[0]) return SDL_ENUM_CONTINUE;
    char full[kPathCap] = {};
    if (!join_path(dirname, fname, full, sizeof(full))) return SDL_ENUM_CONTINUE;
    SDL_PathInfo info = {};
    if (!SDL_GetPathInfo(full, &info)) return SDL_ENUM_CONTINUE;
    char rel[kRelPathCap] = {};
    if (ctx->rel_prefix && ctx->rel_prefix[0]) {
        const int n = std::snprintf(rel, sizeof(rel), "%s/%s", ctx->rel_prefix, fname);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(rel)) return SDL_ENUM_CONTINUE;
    } else {
        if (!copy_cstr(rel, sizeof(rel), fname)) return SDL_ENUM_CONTINUE;
    }
    normalize_slashes_forward(rel);
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        if (is_ignored_dir_name(fname)) return SDL_ENUM_CONTINUE;
        if (ctx->depth < kMaxScanDepth) scan_json_dts_dir(ctx, full, rel, ctx->depth + 1u);
        return SDL_ENUM_CONTINUE;
    }
    if (info.type == SDL_PATHTYPE_FILE && is_json_module_name(rel)) {
        auto* list = ctx->list;
        if (list->count < 256u) {
            if (list->count == list->cap) {
                const uint32_t next = list->cap ? list->cap * 2u : 8u;
                auto* mem = static_cast<char (*)[kRelPathCap]>(SDL_realloc(list->rel_paths, size_t(next) * kRelPathCap));
                if (!mem) return SDL_ENUM_CONTINUE;
                list->rel_paths = mem;
                list->cap = next;
            }
            copy_cstr(list->rel_paths[list->count++], kRelPathCap, rel);
        }
    }
    return SDL_ENUM_CONTINUE;
}

void scan_json_dts_dir(JsonDtsScanCtx* ctx, const char* dir_path, const char* rel_prefix, uint32_t depth) noexcept {
    JsonDtsScanCtx sub = {ctx->list, rel_prefix, depth};
    SDL_EnumerateDirectory(dir_path, scan_json_dts_cb, &sub);
}

int compare_rel_path(const void* a, const void* b) noexcept {
    return std::strcmp(static_cast<const char*>(a), static_cast<const char*>(b));
}

bool append_discovered_json_dts(ByteBuf* out, const char* project_root) noexcept {
    JsonDtsList list = {};
    JsonDtsScanCtx ctx = {&list, "", 0u};
    scan_json_dts_dir(&ctx, project_root, "", 0u);
    if (list.count > 1u) {
        std::qsort(list.rel_paths, list.count, kRelPathCap, compare_rel_path);
    }
    bool ok = true;
    for (uint32_t i = 0u; ok && i < list.count; ++i) {
        char full[kPathCap] = {};
        if (!join_path(project_root, list.rel_paths[i], full, sizeof(full))) continue;
        size_t flen = 0u;
        auto* fdata = static_cast<char*>(SDL_LoadFile(full, &flen));
        if (!fdata) continue;
        ByteBuf ty = {};
        JsonDtsCursor cur = {fdata, flen, 0u};
        bool typed = emit_json_ts_type(cur, &ty, 0u);
        if (typed) {
            cur.skip_ws();
            if (cur.pos != cur.len) typed = false;
        }
        SDL_free(fdata);
        ok = byte_buf_append_lit(out, "\ndeclare module \"./") &&
             byte_buf_append(out, list.rel_paths[i], std::strlen(list.rel_paths[i])) &&
             byte_buf_append_lit(out, "\" {\n  const value: ") &&
             (typed ? byte_buf_append(out, ty.data, ty.len) : byte_buf_append_lit(out, "Record<string, unknown>")) &&
             byte_buf_append_lit(out, ";\n  export default value;\n}\n");
        byte_buf_free(&ty);
    }
    SDL_free(list.rel_paths);
    return ok;
}

bool export_dts_from_surface(const InlaySurface* surface, const char* project_root,
                             uint32_t* out_bytes, char* out_path, size_t out_path_cap,
                             bool* out_written = nullptr) noexcept {
    if (!surface || !project_root) return false;
    char inlay_dir[kPathCap] = {};
    char dts_path[kPathCap] = {};
    char json_dts_path[kPathCap] = {};
    if (!join_path(project_root, ".inlay", inlay_dir, sizeof(inlay_dir)) ||
        !join_path(inlay_dir, "inlay-env.d.ts", dts_path, sizeof(dts_path)) ||
        !join_path(inlay_dir, "inlay-json.d.ts", json_dts_path, sizeof(json_dts_path))) {
        return false;
    }
    SDL_CreateDirectory(inlay_dir);

    const uint32_t req = inlay_surface_export_dts(surface, nullptr, 0u);
    if (req == 0u) return false;
    auto* buf = static_cast<char*>(SDL_malloc(size_t(req) + 1u));
    if (!buf) return false;
    const uint32_t len = inlay_surface_export_dts(surface, buf, req + 1u);
    bool env_written = false;
    bool ok = (len == req) && save_file_if_changed(dts_path, buf, len, &env_written);
    SDL_free(buf);

    // Emit ambient JSON module declarations in a separate script-mode .d.ts (zero top-level import/export).
    ByteBuf json_dts = {};
    bool json_written = false;
    ok = ok &&
         byte_buf_append_lit(&json_dts,
             "// Auto-generated Inlay ambient JSON module declarations\n"
             "declare module \"*.json\" {\n"
             "  const value: Record<string, unknown>;\n"
             "  export default value;\n"
             "}\n") &&
         append_discovered_json_dts(&json_dts, project_root) &&
         save_file_if_changed(json_dts_path, json_dts.data, json_dts.len, &json_written);
    if (out_written) *out_written = env_written || json_written;
    if (ok) {
        if (out_bytes) *out_bytes = static_cast<uint32_t>(len + json_dts.len);
        if (out_path && out_path_cap > 0u) copy_cstr(out_path, out_path_cap, dts_path);
    }
    byte_buf_free(&json_dts);
    return ok;
}

bool generate_dts_standalone(const char* project_root, uint32_t* out_bytes,
                             char* out_path, size_t out_path_cap) noexcept {
    auto cfg = etch_context_desc_default();
    cfg.headless = true;
    EtchContext* ctx = etch_create_context(&cfg);
    if (!ctx) return false;

    InlaySurface* surface = inlay_surface_create(ctx, nullptr);
    InlayDoc* doc = inlay_doc_create(ctx, nullptr);
    EtchTextBuffer* editor_buf = etch_create_text_buffer({}, 64u);
    bool ok = false;
    if (surface && doc && editor_buf) {
        bind_default_host_surface_api(surface, doc, editor_buf, nullptr);
        ok = export_dts_from_surface(surface, project_root, out_bytes, out_path, out_path_cap);
        inlay_surface_bind_text_buffer(surface, ETCH_STR_LIT("editor"), nullptr);
        inlay_surface_bind_document(surface, ETCH_STR_LIT("doc"), nullptr);
    }
    inlay_surface_destroy(surface);
    inlay_doc_destroy(doc);
    etch_destroy_context(ctx);
    etch_destroy_text_buffer(editor_buf);
    return ok;
}

// Polls all tracked local modules and entry script; returns true if a reload occurred.
bool poll_project_watcher(DevHost* host, bool force_reload, bool force_content_check) noexcept {
    if (!host || !host->watch_disk || !host->surface) return false;
    ProjectWatcher* w = &host->watcher;

    for (uint32_t i = 0u; i < w->module_count; ++i) {
        w->modules[i].seen_in_scan = false;
    }

    ScanCtx sc = {w, host->surface, "", 0u, force_reload, force_content_check, false};
    scan_directory_recursive(&sc, w->entry_dir, "", 0u);

    // Unregister modules deleted from disk.
    for (uint32_t i = w->module_count; i > 0u; --i) {
        const uint32_t idx = i - 1u;
        if (!w->modules[idx].seen_in_scan) {
            watcher_unregister_module(host->surface, w, w->modules[idx].rel_path);
            w->modules[idx] = w->modules[--w->module_count];
            sc.any_module_changed = true;
        }
    }

    SDL_PathInfo einfo = {};
    const bool einfo_ok = SDL_GetPathInfo(w->entry_abs_path, &einfo);
    bool entry_changed = force_reload || !w->hmr_initialized || !einfo_ok ||
                         einfo.modify_time != w->entry_mtime || einfo.size != w->entry_size;
    uint64_t new_entry_hash = w->entry_hash;
    if (einfo_ok && (entry_changed || force_content_check)) {
        size_t elen = 0u;
        auto* edata = static_cast<char*>(SDL_LoadFile(w->entry_abs_path, &elen));
        if (edata) {
            new_entry_hash = fnv1a_64(edata, elen);
            if (force_content_check && new_entry_hash != w->entry_hash) {
                entry_changed = true;
            }
            SDL_free(edata);
        }
    }

    if (!sc.any_module_changed && !entry_changed) {
        // Keep last_reload_ms in sync if inlay_surface_view auto-polled entry HMR.
        const InlaySurfaceStats cur = inlay_surface_stats(host->surface);
        if (cur.reloads != host->last_reload_count) {
            host->last_reload_count = cur.reloads;
            host->last_reload_ms = cur.last_reload_ms;
        }
        return false;
    }

    const uint64_t t0 = SDL_GetPerformanceCounter();
    const bool use_enable = sc.any_module_changed || force_reload || !w->hmr_initialized || force_content_check;
    if (use_enable) {
        (void)inlay_surface_enable_hmr(host->surface, w->entry_hmr_path);
        w->hmr_initialized = true;
    } else {
        (void)inlay_surface_poll_hmr(host->surface);
    }
    const uint64_t t1 = SDL_GetPerformanceCounter();

    if (einfo_ok) {
        w->entry_mtime = einfo.modify_time;
        w->entry_size = einfo.size;
        w->entry_hash = new_entry_hash;
    }

    const InlaySurfaceStats st = inlay_surface_stats(host->surface);
    host->last_reload_count = st.reloads;
    if (st.last_reload_ms > 0.0) {
        host->last_reload_ms = st.last_reload_ms;
    } else {
        host->last_reload_ms = double(t1 - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
    }

    if (host->ctx) etch::request_redraw(host->ctx);
    return true;
}

bool load_builtin_playground(DevHost* host) noexcept {
    if (!host || !host->surface) return false;
    const uint64_t t0 = SDL_GetPerformanceCounter();
    const bool ok = inlay_surface_set_script(
        host->surface,
        {kBuiltinPlaygroundTsx, static_cast<uint32_t>(sizeof(kBuiltinPlaygroundTsx) - 1u), true});
    const uint64_t t1 = SDL_GetPerformanceCounter();
    host->last_reload_ms = double(t1 - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
    if (host->ctx) etch::request_redraw(host->ctx);
    return ok;
}

// ============================================================================
// Subcommands: `init` & `types`
// ============================================================================

int cmd_init(const char* dir_arg, bool force) noexcept {
    char root[kPathCap] = {};
    if (!normalize_dir_path(dir_arg ? dir_arg : ".", root, sizeof(root))) {
        std::fprintf(stderr, "inlay-dev init: invalid directory path\n");
        return 1;
    }

    char comp_dir[kPathCap] = {};
    char inlay_dir[kPathCap] = {};
    char app_path[kPathCap] = {};
    char card_path[kPathCap] = {};
    char tsconfig_path[kPathCap] = {};
    if (!join_path(root, "components", comp_dir, sizeof(comp_dir)) ||
        !join_path(root, ".inlay", inlay_dir, sizeof(inlay_dir)) ||
        !join_path(root, "app.tsx", app_path, sizeof(app_path)) ||
        !join_path(comp_dir, "MetricCard.tsx", card_path, sizeof(card_path)) ||
        !join_path(root, "tsconfig.json", tsconfig_path, sizeof(tsconfig_path))) {
        std::fprintf(stderr, "inlay-dev init: path exceeds buffer limit\n");
        return 1;
    }

    if (!SDL_CreateDirectory(root) || !SDL_CreateDirectory(comp_dir) || !SDL_CreateDirectory(inlay_dir)) {
        std::fprintf(stderr, "inlay-dev init: failed to create project directories under '%s': %s\n",
                     root, SDL_GetError());
        return 1;
    }

    const bool app_exists = path_exists_file(app_path);
    bool skipped_app = false;
    if (app_exists && !force) {
        skipped_app = true;
        std::printf("inlay-dev init: '%s' already exists; refusing to overwrite without --force (refreshing .inlay/inlay-env.d.ts)\n",
                    app_path);
    } else {
        if (!SDL_SaveFile(card_path, kMetricCardTsx, sizeof(kMetricCardTsx) - 1u)) {
            std::fprintf(stderr, "inlay-dev init: failed to write '%s': %s\n", card_path, SDL_GetError());
            return 1;
        }
        if (!SDL_SaveFile(app_path, kStarterAppTsx, sizeof(kStarterAppTsx) - 1u)) {
            std::fprintf(stderr, "inlay-dev init: failed to write '%s': %s\n", app_path, SDL_GetError());
            return 1;
        }
    }

    if (force || !path_exists_file(tsconfig_path)) {
        if (!SDL_SaveFile(tsconfig_path, kTsConfigJson, sizeof(kTsConfigJson) - 1u)) {
            std::fprintf(stderr, "inlay-dev init: failed to write '%s': %s\n", tsconfig_path, SDL_GetError());
            return 1;
        }
    }

    uint32_t dts_bytes = 0u;
    char dts_path[kPathCap] = {};
    if (!generate_dts_standalone(root, &dts_bytes, dts_path, sizeof(dts_path))) {
        std::fprintf(stderr, "inlay-dev init: failed to generate .inlay/inlay-env.d.ts\n");
        return 1;
    }

    if (skipped_app) {
        std::printf("  refreshed %s (%u bytes)\n", dts_path, dts_bytes);
    } else {
        std::printf("Initialized Inlay TSX project in %s\n", root);
        std::printf("  created %s\n", card_path);
        std::printf("  created %s\n", app_path);
        std::printf("  created %s\n", tsconfig_path);
        std::printf("  created %s (%u bytes)\n", dts_path, dts_bytes);
        std::printf("\nNext:\n  inlay-dev %s\n", root);
    }
    return 0;
}

int cmd_types(const char* target_arg) noexcept {
    char root[kPathCap] = {};
    if (!target_arg || !target_arg[0]) {
        copy_cstr(root, sizeof(root), ".");
    } else {
        SDL_PathInfo info = {};
        if (SDL_GetPathInfo(target_arg, &info) && info.type == SDL_PATHTYPE_FILE) {
            path_parent_dir(target_arg, root, sizeof(root));
        } else {
            normalize_dir_path(target_arg, root, sizeof(root));
        }
    }

    if (!SDL_CreateDirectory(root)) {
        std::fprintf(stderr, "inlay-dev types: unable to access directory '%s'\n", root);
        return 1;
    }

    uint32_t dts_bytes = 0u;
    char dts_path[kPathCap] = {};
    if (!generate_dts_standalone(root, &dts_bytes, dts_path, sizeof(dts_path))) {
        std::fprintf(stderr, "inlay-dev types: failed to export declarations into '%s'\n", root);
        return 1;
    }

    char tsconfig_path[kPathCap] = {};
    if (join_path(root, "tsconfig.json", tsconfig_path, sizeof(tsconfig_path)) &&
        !path_exists_file(tsconfig_path)) {
        (void)SDL_SaveFile(tsconfig_path, kTsConfigJson, sizeof(kTsConfigJson) - 1u);
    }

    std::printf("Generated %s (%u bytes)\n", dts_path, dts_bytes);
    return 0;
}

// ============================================================================
// Entry Resolution
// ============================================================================

bool resolve_project_entry(const char* arg, bool force_demo, ProjectWatcher* out_w,
                           char* out_display, size_t out_display_cap, bool* out_watch_disk) noexcept {
    *out_watch_disk = false;
    if (force_demo) {
        copy_cstr(out_display, out_display_cap, "playground");
        return true;
    }

    static constexpr const char* kDirProbes[] = {
        "app.tsx", "index.tsx", "main.tsx", "app.jsx", "app.js",
        "src/app.tsx", "src/index.tsx", "app.ts", "index.ts", "main.ts",
        "index.jsx", "main.jsx", "index.js", "main.js",
        "src/app.ts", "src/index.ts", "src/main.tsx", "src/main.ts",
        "src/app.jsx", "src/index.jsx", "src/main.jsx", "src/app.js", "src/index.js", "src/main.js"
    };

    char entry_path[kPathCap] = {};
    char project_root[kPathCap] = {};

    if (arg && arg[0]) {
        SDL_PathInfo info = {};
        if (!SDL_GetPathInfo(arg, &info)) {
            std::fprintf(stderr, "inlay-dev: path not found: %s\n", arg);
            return false;
        }
        if (info.type == SDL_PATHTYPE_DIRECTORY) {
            normalize_dir_path(arg, project_root, sizeof(project_root));
            bool found = false;
            for (const char* probe : kDirProbes) {
                char cand[kPathCap] = {};
                if (join_path(project_root, probe, cand, sizeof(cand)) && path_exists_file(cand)) {
                    copy_cstr(entry_path, sizeof(entry_path), cand);
                    found = true;
                    break;
                }
            }
            if (!found) {
                std::fprintf(stderr,
                             "inlay-dev: no entry script found in '%s' (probed app.tsx, index.tsx, main.tsx, app.jsx, app.js).\n"
                             "Run 'inlay-dev init %s' to scaffold a new project.\n",
                             project_root, project_root);
                return false;
            }
        } else if (info.type == SDL_PATHTYPE_FILE) {
            copy_cstr(entry_path, sizeof(entry_path), arg);
            normalize_slashes_forward(entry_path);
            path_parent_dir(entry_path, project_root, sizeof(project_root));
            // If entry lives in <root>/src/app.tsx and <root>/tsconfig.json or <root>/.inlay exists, keep <root> as project_root.
            const char* base = path_basename(project_root);
            if (str_ieq(base, "src")) {
                char parent_root[kPathCap] = {};
                path_parent_dir(project_root, parent_root, sizeof(parent_root));
                char ts_probe[kPathCap] = {};
                char inl_probe[kPathCap] = {};
                if ((join_path(parent_root, "tsconfig.json", ts_probe, sizeof(ts_probe)) && path_exists_file(ts_probe)) ||
                    (join_path(parent_root, ".inlay", inl_probe, sizeof(inl_probe)) && path_exists_dir(inl_probe))) {
                    copy_cstr(project_root, sizeof(project_root), parent_root);
                }
            }
        } else {
            std::fprintf(stderr, "inlay-dev: unsupported path type: %s\n", arg);
            return false;
        }
    } else {
        // Default probe in current working directory: ./app.tsx then ./src/app.tsx.
        if (path_exists_file("app.tsx")) {
            copy_cstr(project_root, sizeof(project_root), ".");
            copy_cstr(entry_path, sizeof(entry_path), "app.tsx");
        } else if (path_exists_file("src/app.tsx")) {
            copy_cstr(project_root, sizeof(project_root), ".");
            copy_cstr(entry_path, sizeof(entry_path), "src/app.tsx");
        } else {
            copy_cstr(out_display, out_display_cap, "playground");
            return true;
        }
    }

    copy_cstr(out_w->project_root, sizeof(out_w->project_root), project_root);
    copy_cstr(out_w->entry_abs_path, sizeof(out_w->entry_abs_path), entry_path);
    path_parent_dir(entry_path, out_w->entry_dir, sizeof(out_w->entry_dir));
    copy_cstr(out_w->entry_rel_path, sizeof(out_w->entry_rel_path), path_basename(entry_path));
    format_hmr_path(entry_path, out_w->entry_hmr_path, sizeof(out_w->entry_hmr_path));
#if !defined(_WIN32)
    compute_posix_hmr_dir_prefix(out_w->entry_hmr_path, out_w->posix_dir_prefix, sizeof(out_w->posix_dir_prefix));
#endif

    const char* root_name = path_basename(project_root);
    const char* entry_name = path_basename(entry_path);
    if (root_name[0] && std::strcmp(root_name, ".") != 0 && std::strcmp(root_name, "/") != 0) {
        std::snprintf(out_display, out_display_cap, "%s / %s", root_name, entry_name);
    } else {
        copy_cstr(out_display, out_display_cap, entry_name);
    }

    *out_watch_disk = true;
    return true;
}

// ============================================================================
// Restrained 32px Dev Toolbar + Full-Bleed Surface + F12 Inspector Overlay
// ============================================================================

struct BundleSource {
    char name[inlay_bundle::max_name_bytes + 1u];
    SDL_Time modified;
    uint64_t size;
    uint32_t kind;
};

uint32_t classify_bundle_file_kind(const char* fname) noexcept {
    if (!fname || !fname[0]) return UINT32_MAX;
    if (is_script_module_name(fname) || str_ends_with_ci(fname, ".mjs")) {
        return inlay_bundle::RecordModule;
    }
    if (str_ends_with_ci(fname, ".png") || str_ends_with_ci(fname, ".jpg") ||
        str_ends_with_ci(fname, ".jpeg") || str_ends_with_ci(fname, ".webp") ||
        str_ends_with_ci(fname, ".svg") || str_ends_with_ci(fname, ".gif") ||
        str_ends_with_ci(fname, ".tga")) {
        return inlay_bundle::RecordImage;
    }
    if (str_ends_with_ci(fname, ".ttf") || str_ends_with_ci(fname, ".otf") ||
        str_ends_with_ci(fname, ".ttc")) {
        return inlay_bundle::RecordFont;
    }
    return UINT32_MAX;
}

struct BundleFiles {
    BundleSource* sources;
    uint32_t count;
    uint32_t module_count;
    uint32_t cap;
};

bool valid_bundle_record_name(const char* name) noexcept {
    if (!name || !name[0]) return false;
    const size_t len = std::strlen(name);
    if (len == 0u || len > inlay_bundle::max_name_bytes) return false;
    size_t start = 0u;
    for (size_t i = 0u; i <= len; ++i) {
        if (i < len && name[i] != '/') {
            if (name[i] == '\\' || name[i] == ':' || static_cast<unsigned char>(name[i]) < 0x20u) {
                return false;
            }
            continue;
        }
        const size_t seg = i - start;
        if (seg == 0u || (seg == 1u && name[start] == '.') ||
            (seg == 2u && name[start] == '.' && name[start + 1u] == '.')) {
            return false;
        }
        start = i + 1u;
    }
    return true;
}

struct BundleProject {
    ProjectWatcher path;
    BundleFiles files;
    ByteBuf packed;
    char entry[kRelPathCap];
    uint64_t revision;
    bool transpile;
};

bool is_link(const char* path) noexcept {
#if defined(_WIN32)
    auto* wide = reinterpret_cast<wchar_t*>(SDL_iconv_string("UTF-16LE", "UTF-8", path, std::strlen(path) + 1u));
    const DWORD attributes = wide ? GetFileAttributesW(wide) : INVALID_FILE_ATTRIBUTES;
    SDL_free(wide);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat info = {};
    return lstat(path, &info) == 0 && S_ISLNK(info.st_mode);
#endif
}

struct BundleScan {
    BundleFiles* files;
    const char* prefix;
    uint32_t depth;
    bool ok;
};

bool scan_bundle_dir(BundleFiles* files, const char* dir, const char* prefix, uint32_t depth) noexcept;

SDL_EnumerationResult SDLCALL scan_bundle_file(void* userdata, const char* dirname, const char* fname) {
    auto* scan = static_cast<BundleScan*>(userdata);
    if (is_ignored_dir_name(fname)) return SDL_ENUM_CONTINUE;
    if (!fname || !fname[0] || std::strchr(fname, '/') != nullptr || std::strchr(fname, '\\') != nullptr) {
        scan->ok = false;
        return SDL_ENUM_FAILURE;
    }
    char full[kPathCap] = {};
    SDL_PathInfo info = {};
    scan->ok = join_path(dirname, fname, full, sizeof(full));
    if (scan->ok && is_link(full)) return SDL_ENUM_CONTINUE;
    scan->ok = scan->ok && SDL_GetPathInfo(full, &info);
    if (!scan->ok) return SDL_ENUM_FAILURE;
    char name[kRelPathCap] = {};
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        char prefix[kPathCap] = {};
        scan->ok = (!scan->prefix[0] ? copy_cstr(prefix, sizeof(prefix), fname) :
                    join_path(scan->prefix, fname, prefix, sizeof(prefix))) &&
                   scan_bundle_dir(scan->files, full, prefix, scan->depth + 1u);
    } else if (info.type == SDL_PATHTYPE_FILE) {
        const uint32_t kind = classify_bundle_file_kind(fname);
        if (kind == UINT32_MAX) return SDL_ENUM_CONTINUE;
        auto& files = *scan->files;
        const bool is_mod = (kind == inlay_bundle::RecordModule);
        const uint32_t max_sz = is_mod
            ? inlay_bundle::max_source_bytes : inlay_bundle::max_asset_bytes;
        const bool size_ok = is_mod ? (info.size <= max_sz) : (info.size > 0 && info.size <= max_sz);
        const bool count_ok = files.count < inlay_bundle::max_records &&
                              (!is_mod || files.module_count < inlay_bundle::max_modules);
        scan->ok = (!scan->prefix[0] ? copy_cstr(name, sizeof(name), fname) :
                    join_path(scan->prefix, fname, name, sizeof(name))) &&
                   valid_bundle_record_name(name) && size_ok && count_ok;
        if (scan->ok && files.count == files.cap) {
            const uint32_t next = files.cap ? files.cap * 2u : 8u;
            auto* grown = static_cast<BundleSource*>(SDL_realloc(files.sources, size_t(next) * sizeof(BundleSource)));
            scan->ok = grown != nullptr;
            if (grown) {
                files.sources = grown;
                files.cap = next;
            }
        }
        if (scan->ok) {
            auto& record = files.sources[files.count++];
            if (is_mod) ++files.module_count;
            copy_cstr(record.name, sizeof(record.name), name);
            record.size = info.size;
            record.modified = info.modify_time;
            record.kind = kind;
        }
    }
    return scan->ok ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}

bool scan_bundle_dir(BundleFiles* files, const char* dir, const char* prefix, uint32_t depth) noexcept {
    if (depth > 32u) return false;
    BundleScan scan = {files, prefix, depth, true};
    return SDL_EnumerateDirectory(dir, scan_bundle_file, &scan) && scan.ok;
}

int compare_bundle_source(const void* a, const void* b) noexcept {
    return std::strcmp(static_cast<const BundleSource*>(a)->name, static_cast<const BundleSource*>(b)->name);
}

bool same_bundle_files(const BundleFiles& a, const BundleFiles& b) noexcept {
    if (a.count != b.count) return false;
    for (uint32_t i = 0u; i < a.count; ++i) {
        const auto& left = a.sources[i];
        const auto& right = b.sources[i];
        if (left.modified != right.modified || left.size != right.size ||
            std::strcmp(left.name, right.name) != 0) return false;
    }
    return true;
}

bool bundle_u32(ByteBuf* out, uint32_t value) noexcept {
    const unsigned char bytes[] = {static_cast<unsigned char>(value), static_cast<unsigned char>(value >> 8u),
                                   static_cast<unsigned char>(value >> 16u), static_cast<unsigned char>(value >> 24u)};
    return byte_buf_append(out, reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

bool append_bundle_source(ByteBuf* out, const char* root, const BundleSource& item, bool transpile) noexcept {
    char path[kPathCap] = {};
    if (!join_path(root, item.name, path, sizeof(path))) return false;
    SDL_IOStream* io = SDL_IOFromFile(path, "rb");
    if (!io) return false;
    const size_t size = static_cast<size_t>(item.size);
    auto* raw = static_cast<char*>(SDL_malloc(size + 1u));
    bool ok = raw && SDL_GetIOSize(io) == static_cast<Sint64>(size) && SDL_ReadIO(io, raw, size) == size;
    SDL_CloseIO(io);
    if (!ok) {
        SDL_free(raw);
        return false;
    }
    raw[size] = '\0';

    char* js = nullptr;
    uint32_t bytes = static_cast<uint32_t>(size);
    const uint32_t name_len = static_cast<uint32_t>(std::strlen(item.name));
    if (item.kind == inlay_bundle::RecordModule && transpile && !str_ends_with_ci(item.name, ".json")) {
        const EtchStr input = {raw, bytes, true};
        const EtchStr filename = {item.name, name_len, true};
        char error[512] = {};
        bytes = inlay_transpile_tsx(input, filename, nullptr, 0u, error, sizeof(error));
        if (bytes <= inlay_bundle::max_source_bytes) {
            js = static_cast<char*>(SDL_malloc(size_t(bytes) + 1u));
            ok = js && inlay_transpile_tsx(input, filename, js, bytes + 1u, error, sizeof(error)) == bytes;
        } else {
            ok = false;
        }
        if (error[0]) std::fprintf(stderr, "%s: %s\n", item.name, error);
    }

    ok = ok && out->len + inlay_bundle::record_bytes + name_len + size_t(bytes) <= inlay_bundle::max_bundle_bytes &&
         bundle_u32(out, name_len) && bundle_u32(out, bytes) && bundle_u32(out, item.kind) &&
         byte_buf_append(out, item.name, name_len) && byte_buf_append(out, js ? js : raw, bytes);
    SDL_free(js);
    SDL_free(raw);
    SDL_PathInfo after = {};
    return ok && SDL_GetPathInfo(path, &after) && after.modify_time == item.modified && after.size == item.size;
}

bool update_bundle(BundleProject* project) noexcept {
    BundleFiles files = {};
    if (!scan_bundle_dir(&files, project->path.project_root, "", 0u) || files.count == 0u) {
        SDL_free(files.sources);
        return false;
    }
    std::qsort(files.sources, files.count, sizeof(BundleSource), compare_bundle_source);
    if (project->revision && same_bundle_files(project->files, files)) {
        SDL_free(files.sources);
        return true;
    }

    uint32_t entry = 0u;
    while (entry < files.count && std::strcmp(project->entry, files.sources[entry].name) != 0) ++entry;
    ByteBuf packed = {};
    const char zero_digest[inlay_bundle::digest_bytes] = {};
    bool ok = entry < files.count &&
              files.sources[entry].kind == inlay_bundle::RecordModule &&
              byte_buf_append(&packed, inlay_bundle::magic, 4u) &&
              bundle_u32(&packed, inlay_bundle::version) &&
              bundle_u32(&packed, project->transpile ? inlay_bundle::pretranspiled : 0u) &&
              bundle_u32(&packed, files.count) && bundle_u32(&packed, entry) &&
              byte_buf_append(&packed, zero_digest, sizeof(zero_digest));
    for (uint32_t i = 0u; ok && i < files.count; ++i) {
        ok = append_bundle_source(&packed, project->path.project_root, files.sources[i], project->transpile);
    }
    if (ok && packed.len >= inlay_bundle::header_bytes) {
        uint8_t digest[inlay_bundle::digest_bytes] = {};
        inlay_bundle::compute_bundle_digest(reinterpret_cast<const unsigned char*>(packed.data), packed.len, digest);
        std::memcpy(packed.data + inlay_bundle::digest_offset, digest, sizeof(digest));
    }
    if (!ok) {
        SDL_free(files.sources);
        byte_buf_free(&packed);
        return false;
    }
    SDL_free(project->files.sources);
    byte_buf_free(&project->packed);
    project->files = files;
    project->packed = packed;
    ++project->revision;
    return true;
}

bool init_bundle_project(BundleProject* project, const char* arg, bool transpile) noexcept {
    char display[kPathCap] = {};
    bool disk = false;
    if (!resolve_project_entry(arg, false, &project->path, display, sizeof(display), &disk) || !disk) return false;
    const char* root = project->path.project_root;
    const char* entry = project->path.entry_abs_path;
    while (root[0] == '.' && root[1] == '/') root += 2;
    while (entry[0] == '.' && entry[1] == '/') entry += 2;
    if (std::strcmp(root, ".") != 0) {
        const size_t root_len = std::strlen(root);
        if (std::strncmp(root, entry, root_len) != 0) return false;
        entry += root_len;
        if (*entry == '/') ++entry;
    }
    project->transpile = transpile;
    return is_script_module_name(entry) && !str_ends_with_ci(entry, ".json") &&
           copy_cstr(project->entry, sizeof(project->entry), entry);
}

void free_bundle_project(BundleProject* project) noexcept {
    SDL_free(project->files.sources);
    byte_buf_free(&project->packed);
}

bool write_bundle(const char* entry, const char* output, bool transpile) noexcept {
    BundleProject project = {};
    const bool ok = init_bundle_project(&project, entry, transpile) && update_bundle(&project) &&
                    SDL_SaveFile(output, project.packed.data, project.packed.len);
    free_bundle_project(&project);
    if (!ok) std::fprintf(stderr, "inlay-dev: could not pack '%s' into '%s'\n", entry, output);
    return ok;
}

#if defined(_WIN32)
using HttpSocket = SOCKET;
constexpr HttpSocket kInvalidSocket = INVALID_SOCKET;
void close_http_socket(HttpSocket s) { closesocket(s); }
#else
using HttpSocket = int;
constexpr HttpSocket kInvalidSocket = -1;
void close_http_socket(HttpSocket s) { close(s); }
#endif

bool send_http_bytes(HttpSocket socket, const char* bytes, size_t len) noexcept {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    while (len) {
        const auto n = send(socket, bytes, static_cast<int>(len), flags);
        if (n <= 0) return false;
        bytes += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

void http_reply(HttpSocket client, const char* status, const char* type, const char* bytes, size_t len) noexcept {
    char header[256] = {};
    const int n = std::snprintf(header, sizeof(header),
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        status, type, len);
    if (n > 0 && static_cast<size_t>(n) < sizeof(header) &&
        send_http_bytes(client, header, static_cast<size_t>(n))) {
        send_http_bytes(client, bytes, len);
    }
}

void http_text(HttpSocket client, const char* status, const char* text) noexcept {
    http_reply(client, status, "text/plain", text, std::strlen(text));
}

void handle_http_request(HttpSocket client, BundleProject* project) noexcept {
    char request[8192] = {};
    size_t used = 0u;
    const uint64_t deadline = SDL_GetTicks() + 3000u;
    while (!std::strstr(request, "\r\n\r\n")) {
        if (used == sizeof(request) - 1u || SDL_GetTicks() >= deadline) {
            http_text(client, "400 Bad Request", "Invalid request headers\n");
            return;
        }
        const auto n = recv(client, request + used, static_cast<int>(sizeof(request) - 1u - used), 0);
        if (n <= 0 || std::memchr(request + used, 0, static_cast<size_t>(n))) return;
        used += static_cast<size_t>(n);
    }
    char* line_end = std::strstr(request, "\r\n");
    *line_end = '\0';
    if (std::strncmp(request, "GET ", 4u) != 0) {
        http_text(client, "405 Method Not Allowed", "Use GET\n");
        return;
    }
    char* path = request + 4u;
    char* version = std::strchr(path, ' ');
    if (!version || (std::strcmp(version + 1u, "HTTP/1.1") != 0 && std::strcmp(version + 1u, "HTTP/1.0") != 0)) {
        http_text(client, "400 Bad Request", "Invalid request line\n");
        return;
    }
    *version = '\0';
    if (std::strcmp(path, "/health") == 0) {
        constexpr char json[] = "{\"ok\":true,\"version\":\"" INLAY_VERSION_STRING "\"}";
        http_reply(client, "200 OK", "application/json", json, sizeof(json) - 1u);
        return;
    }
    const bool manifest = std::strcmp(path, "/manifest.json") == 0;
    const bool is_bundle = std::strcmp(path, "/bundle.inlaybundle") == 0 ||
                           std::strcmp(path, "/app.inlaybundle") == 0;
    if (!manifest && !is_bundle) {
        http_text(client, "404 Not Found", "Not found\n");
        return;
    }
    if (!update_bundle(project)) {
        http_text(client, "503 Service Unavailable", "Bundle could not be rebuilt\n");
        return;
    }
    if (!manifest) {
        http_reply(client, "200 OK", "application/octet-stream", project->packed.data, project->packed.len);
        return;
    }

    char info[128] = {};
    std::snprintf(info, sizeof(info), ",\"modules\":%u,\"bytes\":%zu}",
                  project->files.count, project->packed.len);
    char revision[64] = {};
    std::snprintf(revision, sizeof(revision), "{\"revision\":%llu,\"entry\":",
                  static_cast<unsigned long long>(project->revision));
    ByteBuf json = {};
    const bool ok = byte_buf_lit(&json, revision) &&
        json_append_escaped(&json, project->entry, static_cast<uint32_t>(std::strlen(project->entry))) &&
        byte_buf_lit(&json, info);
    if (ok) http_reply(client, "200 OK", "application/json", json.data, json.len);
    else http_text(client, "500 Internal Server Error", "Manifest allocation failed\n");
    byte_buf_free(&json);
}

HttpSocket listen_http(const char* host, const char* port) noexcept {
    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;
    addrinfo* addresses = nullptr;
    if (getaddrinfo(host, port, &hints, &addresses) != 0) return kInvalidSocket;
    HttpSocket listener = kInvalidSocket;
    for (const addrinfo* address = addresses; address; address = address->ai_next) {
        listener = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (listener == kInvalidSocket) continue;
#if !defined(_WIN32)
        const int yes = 1;
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif
        if (bind(listener, address->ai_addr, static_cast<int>(address->ai_addrlen)) == 0 &&
            listen(listener, 8) == 0) break;
        close_http_socket(listener);
        listener = kInvalidSocket;
    }
    freeaddrinfo(addresses);
    return listener;
}

int serve_bundle(const char* entry, const char* host, const char* port, bool transpile) noexcept {
    BundleProject project = {};
    if (!init_bundle_project(&project, entry, transpile)) return 1;
#if defined(_WIN32)
    WSADATA sockets = {};
    if (WSAStartup(MAKEWORD(2, 2), &sockets) != 0) return 1;
#endif
    const HttpSocket listener = listen_http(host, port);
    if (listener != kInvalidSocket) {
        std::printf("inlay-dev serve listening on %s port %s\n", host, port);
        std::fflush(stdout);
        for (;;) {
            const HttpSocket client = accept(listener, nullptr, nullptr);
            if (client == kInvalidSocket) break;
#if defined(_WIN32)
            constexpr DWORD timeout = 3000;
            const auto* value = reinterpret_cast<const char*>(&timeout);
#else
            constexpr timeval timeout = {3, 0};
            const auto* value = &timeout;
#endif
#ifdef SO_NOSIGPIPE
            const int yes = 1;
            setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, value, sizeof(timeout));
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, value, sizeof(timeout));
            handle_http_request(client, &project);
            close_http_socket(client);
        }
        close_http_socket(listener);
    }
#if defined(_WIN32)
    WSACleanup();
#endif
    free_bundle_project(&project);
    std::fprintf(stderr, "inlay-dev: HTTP listener failed on %s port %s\n", host, port);
    return 1;
}

int cmd_mobile_bundle(int argc, char** argv, bool serve) noexcept {
    const char* entry = nullptr;
    const char* host = "0.0.0.0";
    const char* port = "8787";
    const char* output = nullptr;
    bool transpile = false;
    for (int i = 2; i < argc; ++i) {
        const char* arg = argv[i];
        if (std::strcmp(arg, "--transpile") == 0) transpile = true;
        else if (serve && std::strcmp(arg, "--host") == 0 && i + 1 < argc) host = argv[++i];
        else if (serve && std::strcmp(arg, "--port") == 0 && i + 1 < argc) port = argv[++i];
        else if (!serve && std::strcmp(arg, "-o") == 0 && i + 1 < argc) output = argv[++i];
        else if (arg[0] != '-' && !entry) entry = arg;
        else { entry = nullptr; break; }
    }
    char* end = nullptr;
    const auto port_num = std::strtoul(port, &end, 10);
    if (entry && serve && host[0] && port[0] >= '0' && port[0] <= '9' &&
        *end == '\0' && port_num >= 1u && port_num <= 65535u) {
        return serve_bundle(entry, host, port, transpile);
    }
    if (entry && !serve && output && str_ends_with_ci(output, ".inlaybundle")) {
        return write_bundle(entry, output, transpile) ? 0 : 1;
    }
    std::fprintf(stderr, "Usage: %s\n", serve
        ? "inlay-dev serve <entry_or_dir> [--host 0.0.0.0] [--port 8787] [--transpile]"
        : "inlay-dev bundle <entry_or_dir> -o <out.inlaybundle> [--transpile]");
    return 1;
}

void draw_toolbar_text(const char* str, float size_px, etch::Color color,
                       uint16_t font_id, uint32_t ot_flags = etch::OpenTypeFlag_None) noexcept {
    etch::text(etch::str_cstr(str), {
        .color = color,
        .font_size_px = size_px,
        .font_id = font_id,
        .wrap = false,
        .opentype_flags = ot_flags,
    });
}

void build_dev_frame(DevHost* host) noexcept {
    using namespace etch;
    const Theme& t = theme(host->ctx);
    const InlaySurfaceStats st = host->surface ? inlay_surface_stats(host->surface) : InlaySurfaceStats{};
    const bool insp_open = host->surface && inlay_surface_inspector_open(host->surface);
    const bool pick_active = host->surface && inlay_surface_inspector_pick_mode(host->surface);

    constexpr float kInspectorPanelWidth = 352.0f;

    begin_box({
        .axis = Axis::Col,
        .width = Sizing::grow(),
        .height = Sizing::grow(),
        .padding = {.right = insp_open ? kInspectorPanelWidth : 0.0f},
        .background = t.bg_canvas,
    });

    if (host->show_toolbar) {
        begin_box({
            .id = id("inlay-dev-toolbar"),
            .axis = Axis::Row,
            .width = Sizing::grow(),
            .height = Sizing::fixed(32.0f),
            .padding = Padding::xy(10.0f, 0.0f),
            .gap = 8.0f,
            .align_y = AlignY::Center,
            .background = t.bg_chrome,
            .border_color = t.border_line,
            .border_sides = {.bottom = 1.0f},
        });

        // Minimal geometric square mark (16x16)
        begin_box({
            .width = Sizing::fixed(16.0f),
            .height = Sizing::fixed(16.0f),
            .align_x = AlignX::Center,
            .align_y = AlignY::Center,
            .background = t.bg_elevated,
            .border_color = t.border_control,
            .border_width = 1.0f,
            .radius = Corners::all(3.5f),
        });
        box({
            .width = Sizing::fixed(6.0f),
            .height = Sizing::fixed(6.0f),
            .background = t.accent_primary,
            .radius = Corners::all(1.5f),
        });
        end_box();

        draw_toolbar_text(host->display_label[0] ? host->display_label : "inlay-dev",
                          12.0f, t.text_primary, kFontSemiBold);

        box({
            .width = Sizing::fixed(1.0f),
            .height = Sizing::fixed(12.0f),
            .background = t.border_line,
        });

        char mod_buf[40] = {};
        if (host->watch_disk) {
            const uint32_t total_files = host->watcher.module_count + 1u;
            std::snprintf(mod_buf, sizeof(mod_buf), "%u %s",
                          total_files, total_files == 1u ? "module" : "modules");
        } else {
            copy_cstr(mod_buf, sizeof(mod_buf), "in-memory");
        }
        draw_toolbar_text(mod_buf, 11.0f, t.text_muted, kFontMono, OpenTypeFlag_TabularNums);

        // Flexible spacer
        box({.width = Sizing::grow()});

        // HMR status indicator
        if (st.has_error) {
            begin_box({
                .axis = Axis::Row,
                .height = Sizing::fixed(20.0f),
                .padding = Padding::xy(7.0f, 0.0f),
                .gap = 5.0f,
                .align_y = AlignY::Center,
                .background = host->light_mode ? Color::rgba8(220, 76, 70, 24)
                                               : Color::rgba8(220, 76, 70, 36),
                .border_color = Color::rgba8(t.danger.r, t.danger.g, t.danger.b, 140),
                .border_width = 1.0f,
                .radius = Corners::all(4.0f),
            });
            box({
                .width = Sizing::fixed(5.0f),
                .height = Sizing::fixed(5.0f),
                .background = t.danger,
                .radius = Corners::all(2.5f),
            });
            draw_toolbar_text("HMR ERR", 10.5f, t.danger, kFontMono, OpenTypeFlag_TabularNums);
            end_box();
        } else {
            const Color ok_dot = host->light_mode ? Color::rgb_hex(0x1E7E4C)
                                                  : Color::rgb_hex(0x34C77B);
            char hmr_buf[40] = {};
            const char* prefix = host->watch_disk ? "HMR" : "READY";
            if (host->watch_disk) {
                if (host->last_reload_ms > 0.0 && host->last_reload_ms < 0.01) {
                    copy_cstr(hmr_buf, sizeof(hmr_buf), "HMR <0.01 ms");
                } else if (host->last_reload_ms > 0.0) {
                    std::snprintf(hmr_buf, sizeof(hmr_buf), "HMR %.2f ms", host->last_reload_ms);
                } else {
                    copy_cstr(hmr_buf, sizeof(hmr_buf), "HMR READY");
                }
            } else {
                copy_cstr(hmr_buf, sizeof(hmr_buf), prefix);
            }
            begin_box({
                .axis = Axis::Row,
                .gap = 6.0f,
                .align_y = AlignY::Center,
            });
            box({
                .width = Sizing::fixed(6.0f),
                .height = Sizing::fixed(6.0f),
                .background = ok_dot,
                .radius = Corners::all(3.0f),
            });
            draw_toolbar_text(hmr_buf, 11.0f, t.text_muted, kFontMono, OpenTypeFlag_TabularNums);
            end_box();
        }

        box({
            .width = Sizing::fixed(1.0f),
            .height = Sizing::fixed(14.0f),
            .background = t.border_line,
        });

        EtchContext* c_ctx = inlay::to_c_context(host->ctx);
        const uint16_t ic_reload = etch_builtin_icon(c_ctx, ETCH_STR_LIT("refresh-cw"));
        const uint16_t ic_theme = etch_builtin_icon(c_ctx, host->light_mode ? ETCH_STR_LIT("moon") : ETCH_STR_LIT("sun"));
        const uint16_t ic_pick = etch_builtin_icon(c_ctx, ETCH_STR_LIT("crosshair"));
        const uint16_t ic_insp = etch_builtin_icon(c_ctx, ETCH_STR_LIT("panel-right"));

        if (button({
                .id = id("dev-btn-reload"),
                .label = str_lit("Reload"),
                .icon_id = ic_reload,
                .variant = ButtonVariant::Ghost,
                .height = Sizing::fixed(22.0f),
                .padding = Padding::xy(7.0f, 0.0f),
                .font_size_px = 11.0f,
                .radius = Corners::all(5.0f),
            })) {
            host->force_reload_requested = true;
        }

        if (button({
                .id = id("dev-btn-theme"),
                .label = host->light_mode ? str_lit("Dark") : str_lit("Light"),
                .icon_id = ic_theme,
                .variant = ButtonVariant::Ghost,
                .height = Sizing::fixed(22.0f),
                .padding = Padding::xy(7.0f, 0.0f),
                .font_size_px = 11.0f,
                .radius = Corners::all(5.0f),
            })) {
            apply_host_theme(host, !host->light_mode);
        }

        if (button({
                .id = id("dev-btn-pick"),
                .label = str_lit("Pick"),
                .icon_id = ic_pick,
                .variant = pick_active ? ButtonVariant::Primary : ButtonVariant::Ghost,
                .height = Sizing::fixed(22.0f),
                .padding = Padding::xy(7.0f, 0.0f),
                .font_size_px = 11.0f,
                .radius = Corners::all(5.0f),
            })) {
            const bool next = !pick_active;
            if (next && !insp_open) inlay_surface_set_inspector_open(host->surface, true);
            inlay_surface_set_inspector_pick_mode(host->surface, next);
        }

        if (button({
                .id = id("dev-btn-inspector"),
                .label = str_lit("Inspector"),
                .icon_id = ic_insp,
                .variant = insp_open ? ButtonVariant::Primary : ButtonVariant::Ghost,
                .height = Sizing::fixed(22.0f),
                .padding = Padding::xy(8.0f, 0.0f),
                .font_size_px = 11.0f,
                .radius = Corners::all(5.0f),
            })) {
            inlay_surface_set_inspector_open(host->surface, !insp_open);
        }

        end_box();
    }

    // Full-bleed reactive surface (width_px = 0, height_px = 0 -> etch_sizing_grow)
    if (host->image_loader && inlay_image_loader_poll(host->image_loader, 4u) > 0u) {
        etch::request_redraw(host->ctx);
    }
    if (host->surface) {
        InlaySurfaceViewDesc vd = inlay_surface_view_desc_default();
        vd.id = id("inlay-dev-surface");
        vd.width_px = 0.0f;
        vd.height_px = 0.0f;
        inlay_surface_view(host->surface, &vd);
    }

    end_box();

    // F12 Declarative Node Inspector overlay inside the active Etch frame
    if (host->surface) {
        inlay_surface_inspector_overlay(host->surface, kInspectorPanelWidth);
    }
}

// Returns true if the event was consumed as a host dev shortcut.
bool handle_host_sdl_event(DevHost* host, const SDL_Event& ev, bool* out_running) noexcept {
    if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        *out_running = false;
        return false;
    }
    if (ev.type != SDL_EVENT_KEY_DOWN || ev.key.repeat) return false;

    const SDL_Keycode key = ev.key.key;
    const SDL_Keymod mod = ev.key.mod;
    const bool primary = (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0u;
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0u;
    const bool alt = (mod & SDL_KMOD_ALT) != 0u;

    if (key == SDLK_F12 && !primary && !shift && !alt) {
        if (host->surface) {
            inlay_surface_set_inspector_open(host->surface, !inlay_surface_inspector_open(host->surface));
            etch::request_redraw(host->ctx);
        }
        return true;
    }
    if (key == SDLK_F11 && !primary && !shift && !alt) {
        host->show_toolbar = !host->show_toolbar;
        etch::request_redraw(host->ctx);
        return true;
    }
    if ((key == SDLK_F5 && !alt) || (primary && !shift && !alt && key == SDLK_R)) {
        host->force_reload_requested = true;
        etch::request_redraw(host->ctx);
        return true;
    }
    if (primary && shift && !alt && key == SDLK_L) {
        apply_host_theme(host, !host->light_mode);
        return true;
    }
    if (primary && shift && !alt && key == SDLK_C) {
        if (host->surface) {
            const bool next = !inlay_surface_inspector_pick_mode(host->surface);
            if (next && !inlay_surface_inspector_open(host->surface)) {
                inlay_surface_set_inspector_open(host->surface, true);
            }
            inlay_surface_set_inspector_pick_mode(host->surface, next);
            etch::request_redraw(host->ctx);
        }
        return true;
    }
    return false;
}

// ============================================================================
// Host Lifecycle Helpers
// ============================================================================

bool dev_resolve_safe_image_path(const char* root, EtchStr src, char* out, size_t cap) noexcept;
bool dev_image_resolver(EtchStr alt, EtchStr src, InlayImageResult* out, void* user_data);

struct HostOptions {
    const char* target_arg;
    const char* headless_png;
    const char* gpu_driver;
    uint32_t width;
    uint32_t height;
    bool light_mode;
    bool chromeless;
    bool inspect;
    bool demo;
    bool no_types;
};

bool init_host(DevHost* host, const HostOptions& opts) noexcept {
    *host = {};
    host->headless = (opts.headless_png != nullptr);
    host->light_mode = opts.light_mode;
    host->show_toolbar = !opts.chromeless;
    host->start_inspect = opts.inspect;
    host->sync_types = !opts.no_types;
    host->viewport_w = opts.width ? opts.width : 1280u;
    host->viewport_h = opts.height ? opts.height : 800u;

    if (!resolve_project_entry(opts.target_arg, opts.demo, &host->watcher,
                               host->display_label, sizeof(host->display_label),
                               &host->watch_disk)) {
        return false;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "inlay-dev: SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    if (!host->headless) {
        char title[224] = {};
        std::snprintf(title, sizeof(title), "inlay-dev — %s", host->display_label);
        host->window = SDL_CreateWindow(title,
                                        static_cast<int>(host->viewport_w),
                                        static_cast<int>(host->viewport_h),
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!host->window) {
            std::fprintf(stderr, "inlay-dev: SDL_CreateWindow failed: %s\n", SDL_GetError());
            SDL_Quit();
            return false;
        }
    }

    host->ctx = etch::create_context({
        .window = host->window,
        .headless = host->headless,
        .gpu_driver = opts.gpu_driver,
    });
    if (!host->ctx) {
        std::fprintf(stderr, "inlay-dev: failed to create Etch context\n");
        if (host->window) {
            SDL_DestroyWindow(host->window);
            host->window = nullptr;
        }
        SDL_Quit();
        return false;
    }

    etch::set_theme(host->light_mode ? etch::Theme::light() : etch::Theme::dark(), host->ctx);

    EtchContext* c_ctx = inlay::to_c_context(host->ctx);
    InlaySurfaceDesc sdesc = inlay_surface_desc_default();
    host->surface = inlay_surface_create(c_ctx, &sdesc);
    host->doc = inlay_doc_create(c_ctx, nullptr);
    host->image_loader = inlay_image_loader_create(c_ctx, nullptr);
    host->editor_buf = etch_create_text_buffer(
        {kDefaultEditorCode, static_cast<uint32_t>(sizeof(kDefaultEditorCode) - 1u), true}, 4096u);

    if (!host->surface || !host->doc || !host->image_loader || !host->editor_buf) {
        std::fprintf(stderr, "inlay-dev: failed to allocate surface/doc/editor resources\n");
        return false;
    }

    (void)inlay_doc_set_utf8(
        host->doc,
        {kDefaultHostDocMd, static_cast<uint32_t>(sizeof(kDefaultHostDocMd) - 1u), true});

    bind_default_host_surface_api(host->surface, host->doc, host->editor_buf, host);
    inlay_surface_set_console_callback(host->surface, on_surface_console, host);
    inlay_surface_set_image_resolver(host->surface, dev_image_resolver, host);

    // Wire localStorage: disk-backed for interactive local projects, in-memory for --demo / --headless.
    if (host->watch_disk && !host->headless) {
        host->storage.persist_to_disk = true;
        (void)join_path(host->watcher.project_root, ".inlay", host->storage.dir_path, sizeof(host->storage.dir_path));
        (void)join_path(host->storage.dir_path, "storage.json", host->storage.file_path, sizeof(host->storage.file_path));
        disk_storage_load(&host->storage);
        inlay_surface_set_storage_hooks_ex(host->surface, storage_hook_get, storage_hook_set,
                                           storage_hook_remove, storage_hook_keys, &host->storage);
    }

    // Automatic .d.ts sync on disk project launch (unless --no-types).
    if (host->watch_disk && host->sync_types) {
        uint32_t dts_bytes = 0u;
        (void)export_dts_from_surface(host->surface, host->watcher.project_root, &dts_bytes, nullptr, 0u);
    }

    if (host->start_inspect) {
        inlay_surface_set_inspector_open(host->surface, true);
    }

    // Initial script / multi-file module load.
    if (host->watch_disk) {
        poll_project_watcher(host, true, false);
    } else {
        (void)load_builtin_playground(host);
    }

    host->last_watch_ticks = SDL_GetTicks();
    return true;
}

#if defined(_WIN32)
bool canonicalize_win32_handle(HANDLE h, char* out, size_t cap) noexcept {
    if (h == INVALID_HANDLE_VALUE || !out || cap < 4u) return false;
    wchar_t wcanon[kPathCap] = {};
    const DWORD n = GetFinalPathNameByHandleW(h, wcanon, DWORD(kPathCap - 1u), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n == 0u || n >= kPathCap) return false;
    wcanon[n] = L'\0';
    const wchar_t* src_w = wcanon;
    if (src_w[0] == L'\\' && src_w[1] == L'\\' && src_w[2] == L'?' && src_w[3] == L'\\' &&
        ((src_w[4] >= L'A' && src_w[4] <= L'Z') || (src_w[4] >= L'a' && src_w[4] <= L'z')) &&
        src_w[5] == L':') {
        src_w += 4;
    }
    const int u8n = WideCharToMultiByte(CP_UTF8, 0, src_w, -1, out, int(cap), nullptr, nullptr);
    if (u8n <= 1) return false;
    size_t len = static_cast<size_t>(u8n - 1);
    while (len > 3u && (out[len - 1u] == '\\' || out[len - 1u] == '/')) {
        out[--len] = '\0';
    }
    return true;
}
#endif

bool canonicalize_existing_path(const char* path, char* out, size_t cap) noexcept {
    if (!path || !path[0] || !out || cap < 4u) return false;
#if defined(_WIN32)
    wchar_t wpath[kPathCap] = {};
    const int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wpath, int(kPathCap));
    if (wn <= 0) return false;
    const HANDLE h = CreateFileW(
        wpath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = canonicalize_win32_handle(h, out, cap);
    CloseHandle(h);
    return ok;
#else
    char resolved[4096] = {};
    if (!realpath(path, resolved)) return false;
    size_t len = std::strlen(resolved);
    while (len > 1u && resolved[len - 1u] == '/') resolved[--len] = '\0';
    if (len + 1u > cap) return false;
    std::memcpy(out, resolved, len + 1u);
    return true;
#endif
}

bool canonical_path_is_within(const char* canon_root, const char* canon_file) noexcept {
    if (!canon_root || !canon_file) return false;
    const size_t rlen = std::strlen(canon_root);
    const size_t flen = std::strlen(canon_file);
    if (rlen == 0u || flen <= rlen) return false;
    auto norm_ch = [](char c) noexcept -> char {
#if defined(_WIN32)
        if (c == '\\') return '/';
        return ascii_lower(c);
#else
        return c;
#endif
    };
    for (size_t i = 0u; i < rlen; ++i) {
        if (norm_ch(canon_root[i]) != norm_ch(canon_file[i])) return false;
    }
    const char root_last = norm_ch(canon_root[rlen - 1u]);
    if (root_last == '/') return flen > rlen;
    return norm_ch(canon_file[rlen]) == '/' && flen > rlen + 1u;
}

bool dev_normalize_safe_rel_image(EtchStr src, char* rel, size_t cap) noexcept {
    if (!src.chars || src.length == 0u || !rel || cap < 4u) return false;
    if (src.length >= cap || std::memchr(src.chars, '\0', src.length) != nullptr) return false;
    if (src.chars[0] == '/' || src.chars[0] == '\\') return false;
    for (uint32_t i = 0u; i < src.length; ++i) {
        if (src.chars[i] == ':') return false;
    }
    size_t rw = 0u;
    uint32_t i = 0u;
    while (i < src.length) {
        while (i < src.length && (src.chars[i] == '/' || src.chars[i] == '\\')) ++i;
        const uint32_t seg_start = i;
        while (i < src.length && src.chars[i] != '/' && src.chars[i] != '\\') ++i;
        const uint32_t seg_len = i - seg_start;
        if (seg_len == 0u || (seg_len == 1u && src.chars[seg_start] == '.')) continue;
        if (seg_len == 2u && src.chars[seg_start] == '.' && src.chars[seg_start + 1u] == '.') return false;
        if (rw > 0u) {
            if (rw + 1u >= cap) return false;
            rel[rw++] = '/';
        }
        if (rw + seg_len >= cap) return false;
        std::memcpy(rel + rw, src.chars + seg_start, seg_len);
        rw += seg_len;
    }
    if (rw == 0u) return false;
    rel[rw] = '\0';
    return true;
}

bool dev_resolve_safe_image_path(const char* root, EtchStr src, char* out, size_t cap) noexcept {
    if (!root || !root[0] || !out || cap < 4u) return false;
    char rel[kPathCap] = {};
    if (!dev_normalize_safe_rel_image(src, rel, sizeof(rel))) return false;
    char candidate[kPathCap] = {};
    if (!join_path(root, rel, candidate, sizeof(candidate))) return false;
    char canon_root[kPathCap] = {};
    char canon_file[kPathCap] = {};
    if (!canonicalize_existing_path(root, canon_root, sizeof(canon_root))) return false;
    if (!canonicalize_existing_path(candidate, canon_file, sizeof(canon_file))) return false;
    if (!canonical_path_is_within(canon_root, canon_file)) return false;
    const size_t flen = std::strlen(canon_file);
    if (flen + 1u > cap) return false;
    std::memcpy(out, canon_file, flen + 1u);
    return true;
}

bool dev_read_safe_image_bytes(const char* root, EtchStr src, uint8_t** out_bytes, size_t* out_size) noexcept {
    if (!out_bytes || !out_size) return false;
    *out_bytes = nullptr;
    *out_size = 0u;
    if (!root || !root[0]) return false;
    char rel[kPathCap] = {};
    if (!dev_normalize_safe_rel_image(src, rel, sizeof(rel))) return false;
#if defined(_WIN32)
    char candidate[kPathCap] = {};
    char canon_root[kPathCap] = {};
    char canon_file[kPathCap] = {};
    if (!join_path(root, rel, candidate, sizeof(candidate))) return false;
    if (!canonicalize_existing_path(root, canon_root, sizeof(canon_root))) return false;
    wchar_t wpath[kPathCap] = {};
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, candidate, -1, wpath, int(kPathCap)) <= 0) return false;
    const HANDLE h = CreateFileW(
        wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION bhfi = {};
    LARGE_INTEGER fsz = {};
    bool ok = GetFileInformationByHandle(h, &bhfi) != FALSE &&
              (bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u &&
              canonicalize_win32_handle(h, canon_file, sizeof(canon_file)) &&
              canonical_path_is_within(canon_root, canon_file) &&
              GetFileSizeEx(h, &fsz) != FALSE &&
              fsz.QuadPart > 0 && static_cast<uint64_t>(fsz.QuadPart) <= inlay_bundle::max_asset_bytes;
    uint8_t* buf = nullptr;
    size_t total = 0u;
    if (ok) {
        total = static_cast<size_t>(fsz.QuadPart);
        buf = static_cast<uint8_t*>(SDL_malloc(total));
        ok = (buf != nullptr);
        size_t off = 0u;
        while (ok && off < total) {
            const size_t rem = total - off;
            const DWORD want = rem > 0x100000u ? 0x100000u : static_cast<DWORD>(rem);
            DWORD got = 0u;
            if (!ReadFile(h, buf + off, want, &got, nullptr) || got == 0u) {
                ok = false;
                break;
            }
            off += got;
        }
    }
    CloseHandle(h);
    if (!ok) {
        SDL_free(buf);
        return false;
    }
    *out_bytes = buf;
    *out_size = total;
    return true;
#else
    int dir_fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd < 0) return false;
    const char* p = rel;
    int file_fd = -1;
    while (*p) {
        const char* slash = std::strchr(p, '/');
        const bool is_last = (slash == nullptr);
        char seg[256] = {};
        const size_t slen = is_last ? std::strlen(p) : static_cast<size_t>(slash - p);
        if (slen == 0u || slen >= sizeof(seg)) { close(dir_fd); return false; }
        std::memcpy(seg, p, slen);
        seg[slen] = '\0';
        const int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC | (is_last ? O_NONBLOCK : O_DIRECTORY);
        const int next_fd = openat(dir_fd, seg, flags);
        close(dir_fd);
        if (next_fd < 0) return false;
        if (is_last) {
            file_fd = next_fd;
            break;
        }
        dir_fd = next_fd;
        p = slash + 1;
    }
    if (file_fd < 0) return false;
    struct stat st = {};
    bool ok = fstat(file_fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_size > 0 && static_cast<uint64_t>(st.st_size) <= inlay_bundle::max_asset_bytes;
    uint8_t* buf = nullptr;
    size_t total = 0u;
    if (ok) {
        total = static_cast<size_t>(st.st_size);
        buf = static_cast<uint8_t*>(SDL_malloc(total));
        ok = (buf != nullptr);
        size_t off = 0u;
        while (ok && off < total) {
            const ssize_t r = read(file_fd, buf + off, total - off);
            if (r > 0) off += static_cast<size_t>(r);
            else if (r < 0 && errno == EINTR) continue;
            else { ok = false; break; }
        }
    }
    close(file_fd);
    if (!ok) {
        SDL_free(buf);
        return false;
    }
    *out_bytes = buf;
    *out_size = total;
    return true;
#endif
}

bool dev_image_resolver(EtchStr, EtchStr src, InlayImageResult* out, void* user_data) {
    auto* host = static_cast<DevHost*>(user_data);
    if (!host || !host->image_loader || !host->watcher.project_root[0]) return false;
    const InlayImageLoadStatus st = inlay_image_loader_status(host->image_loader, src);
    if (st == INLAY_IMAGE_STATUS_IDLE) {
        uint8_t* bytes = nullptr;
        size_t size = 0u;
        if (!dev_read_safe_image_bytes(host->watcher.project_root, src, &bytes, &size)) {
            return false;
        }
        (void)inlay_image_loader_request_memory(host->image_loader, src, bytes, size, true);
        SDL_free(bytes);
        if (host->ctx) etch::request_redraw(host->ctx);
    } else if (st == INLAY_IMAGE_STATUS_LOADING) {
        if (host->ctx) etch::request_redraw(host->ctx);
    }
    return inlay_image_loader_resolve(src, out, host->image_loader);
}

void shutdown_host(DevHost* host) noexcept {
    if (!host) return;
    if (host->surface) {
        inlay_surface_set_image_resolver(host->surface, nullptr, nullptr);
        inlay_surface_set_storage_hooks_ex(host->surface, nullptr, nullptr, nullptr, nullptr, nullptr);
        inlay_surface_set_console_callback(host->surface, nullptr, nullptr);
        inlay_surface_bind_text_buffer(host->surface, ETCH_STR_LIT("editor"), nullptr);
        inlay_surface_bind_document(host->surface, ETCH_STR_LIT("doc"), nullptr);
        inlay_surface_destroy(host->surface);
        host->surface = nullptr;
    }
    if (host->image_loader) {
        inlay_image_loader_destroy(host->image_loader);
        host->image_loader = nullptr;
    }
    if (host->doc) {
        inlay_doc_destroy(host->doc);
        host->doc = nullptr;
    }
    if (host->ctx) {
        etch::destroy_context(host->ctx);
        host->ctx = nullptr;
    }
    if (host->editor_buf) {
        etch_destroy_text_buffer(host->editor_buf);
        host->editor_buf = nullptr;
    }
    if (host->window) {
        SDL_DestroyWindow(host->window);
        host->window = nullptr;
    }
    watcher_free(&host->watcher);
    disk_storage_free(&host->storage);
    SDL_Quit();
}

int run_host(const HostOptions& opts) noexcept {
    DevHost host = {};
    if (!init_host(&host, opts)) {
        shutdown_host(&host);
        return 1;
    }

    if (host.headless) {
        for (uint32_t frame = 0u; frame < 60u; ++frame) {
            etch::begin_frame(host.ctx, {
                .viewport_w = host.viewport_w,
                .viewport_h = host.viewport_h,
                .dt_seconds = 1.0f / 60.0f,
            });
            build_dev_frame(&host);
            etch::end_frame(host.ctx);
            if (frame >= 11u && !etch::needs_redraw(host.ctx)) break;
        }

        const bool png_ok = etch::render_headless_png(
            host.ctx, host.viewport_w, host.viewport_h,
            opts.headless_png, etch::theme(host.ctx).bg_canvas);
        const etch::FrameStats fstats = etch::frame_stats(host.ctx);
        const InlaySurfaceStats sstats = inlay_surface_stats(host.surface);

        if (sstats.has_error) {
            const EtchStr err = inlay_surface_error(host.surface);
            std::fprintf(stderr, "inlay-dev headless error: %.*s\n",
                         static_cast<int>(err.length), err.chars ? err.chars : "");
        }
        const bool ok = png_ok && !sstats.has_error && fstats.draw_call_count > 0u;
        std::printf("inlay-dev headless: %s (%ux%u, nodes=%u, dc=%u) -> %s\n",
                    ok ? "PASS" : "FAIL", host.viewport_w, host.viewport_h,
                    sstats.node_count, fstats.draw_call_count, opts.headless_png);
        shutdown_host(&host);
        return ok ? 0 : 1;
    }

    // Interactive desktop HMR host loop (0% GPU/JS idle, 100ms unfocused disk watch).
    bool running = true;
    uint64_t last_frame_counter = SDL_GetPerformanceCounter();
    const double perf_freq = double(SDL_GetPerformanceFrequency());

    while (running) {
        int32_t wait_ms = host.watch_disk ? static_cast<int32_t>(kWatchIntervalMs) : -1;
        const int32_t next_timer = inlay_surface_next_timer_ms(host.surface);
        if (next_timer >= 0 && (wait_ms < 0 || next_timer < wait_ms)) {
            wait_ms = next_timer;
        }

        SDL_Event ev = {};
        if (etch::wait_events(host.ctx, &ev, wait_ms)) {
            do {
                if (!handle_host_sdl_event(&host, ev, &running)) {
                    etch::process_event(host.ctx, ev);
                }
            } while (SDL_PollEvent(&ev));
        }
        if (!running) break;

        const uint64_t now_ticks = SDL_GetTicks();
        if (host.watch_disk && (now_ticks - host.last_watch_ticks) >= kWatchIntervalMs) {
            host.last_watch_ticks = now_ticks;
            (void)poll_project_watcher(&host, false, false);
        }

        if (host.force_reload_requested) {
            host.force_reload_requested = false;
            if (host.watch_disk) {
                (void)poll_project_watcher(&host, true, true);
            } else {
                (void)load_builtin_playground(&host);
            }
        }

        if (host.image_loader && inlay_image_loader_poll(host.image_loader, 4u) > 0u) {
            etch::request_redraw(host.ctx);
        }

        if (inlay_surface_next_timer_ms(host.surface) == 0) {
            etch::request_redraw(host.ctx);
        }

        if (!etch::needs_redraw(host.ctx)) {
            continue;
        }

        const uint64_t cur_counter = SDL_GetPerformanceCounter();
        double dt_d = double(cur_counter - last_frame_counter) / perf_freq;
        last_frame_counter = cur_counter;
        if (dt_d < (1.0 / 240.0)) dt_d = 1.0 / 240.0;
        if (dt_d > (1.0 / 15.0)) dt_d = 1.0 / 15.0;

        etch::begin_window_frame(host.ctx, host.window, static_cast<float>(dt_d));
        build_dev_frame(&host);
        etch::end_window_frame(host.ctx);
        if (!etch::render_window(host.ctx, etch::theme(host.ctx).bg_canvas)) {
            running = false;
        }
    }

    shutdown_host(&host);
    return 0;
}

// ============================================================================
// Automated End-to-End `--self-test <dir>` (CTest `inlay_dev_cli_smoke`)
// ============================================================================

bool file_contains(const char* path, const char* needle) noexcept {
    size_t len = 0u;
    auto* data = static_cast<char*>(SDL_LoadFile(path, &len));
    if (!data) return false;
    bool found = false;
    const size_t nlen = std::strlen(needle);
    if (nlen == 0u) {
        found = true;
    } else if (len >= nlen) {
        for (size_t i = 0u; i + nlen <= len; ++i) {
            if (std::memcmp(data + i, needle, nlen) == 0) {
                found = true;
                break;
            }
        }
    }
    SDL_free(data);
    return found;
}

bool surface_nodes_contain_text(const InlaySurface* s, const char* needle) noexcept {
    if (!s || !needle || !needle[0]) return false;
    uint32_t count = 0u;
    const InlayUiNode* nodes = inlay_surface_nodes(s, &count);
    const size_t nlen = std::strlen(needle);
    for (uint32_t i = 0u; i < count; ++i) {
        const EtchStr txt = nodes[i].text;
        if (!txt.chars || txt.length < nlen) continue;
        for (uint32_t k = 0u; k + nlen <= txt.length; ++k) {
            if (std::memcmp(txt.chars + k, needle, nlen) == 0) return true;
        }
    }
    return false;
}

bool test_check(bool cond, const char* label) noexcept {
    if (!cond) {
        std::fprintf(stderr, "inlay-dev self-test FAIL: %s\n", label);
    }
    return cond;
}

int cmd_self_test(const char* dir_arg, const char* gpu_driver) noexcept {
    if (!dir_arg || !dir_arg[0]) {
        std::fprintf(stderr, "inlay-dev --self-test requires a target directory\n");
        return 1;
    }

    char dir[kPathCap] = {};
    if (!normalize_dir_path(dir_arg, dir, sizeof(dir))) return 1;

    bool ok = true;

    // 1. Run `init <dir> --force` and verify scaffolded files & signatures.
    ok &= test_check(cmd_init(dir, true) == 0, "init --force succeeds");

    char app_path[kPathCap] = {};
    char card_path[kPathCap] = {};
    char dts_path[kPathCap] = {};
    char tsconfig_path[kPathCap] = {};
    char out_png[kPathCap] = {};
    ok &= join_path(dir, "app.tsx", app_path, sizeof(app_path));
    ok &= join_path(dir, "components/MetricCard.tsx", card_path, sizeof(card_path));
    ok &= join_path(dir, ".inlay/inlay-env.d.ts", dts_path, sizeof(dts_path));
    ok &= join_path(dir, "tsconfig.json", tsconfig_path, sizeof(tsconfig_path));
    ok &= join_path(dir, "headless_initial.png", out_png, sizeof(out_png));

    ok &= test_check(path_exists_file(app_path) && file_contains(app_path, "MetricCard"),
                     "app.tsx exists and imports MetricCard");
    ok &= test_check(path_exists_file(card_path) && file_contains(card_path, "MetricCardProps"),
                     "components/MetricCard.tsx exists with MetricCardProps");
    ok &= test_check(path_exists_file(dts_path) &&
                     file_contains(dts_path, "declare namespace JSX") &&
                     file_contains(dts_path, "'doc'") &&
                     file_contains(dts_path, "'editor'") &&
                     file_contains(dts_path, "'toggleTheme'"),
                     ".inlay/inlay-env.d.ts exists with JSX & host bindings");
    ok &= test_check(path_exists_file(tsconfig_path) &&
                     file_contains(tsconfig_path, "\"jsxFactory\": \"__jsx\""),
                     "tsconfig.json exists with __jsx factory");

    // Verify `init` without `--force` refuses to overwrite app.tsx.
    if (ok) {
        size_t orig_len = 0u;
        auto* orig_app = static_cast<char*>(SDL_LoadFile(app_path, &orig_len));
        ok &= test_check(orig_app != nullptr && orig_len > 0u, "read scaffolded app.tsx");
        if (orig_app) {
            ok &= test_check(cmd_init(dir, false) == 0 && file_content_equals(app_path, orig_app, orig_len),
                             "init without --force preserves existing app.tsx");
            SDL_free(orig_app);
        }
    }
    if (!ok) return 1;

    // 2. Boot headless engine on <dir>, verify multi-file ESM import & initial headless PNG.
    HostOptions opts = {};
    opts.target_arg = dir;
    opts.headless_png = out_png;
    opts.gpu_driver = gpu_driver;
    opts.width = 1280u;
    opts.height = 800u;

    DevHost host = {};
    if (!test_check(init_host(&host, opts), "boot headless inlay-dev host on scaffolded project")) {
        shutdown_host(&host);
        return 1;
    }

    const InlaySurfaceStats init_st = inlay_surface_stats(host.surface);
    if (init_st.has_error) {
        const EtchStr err = inlay_surface_error(host.surface);
        std::fprintf(stderr, "inlay-dev self-test initial script error: %.*s\n",
                     static_cast<int>(err.length), err.chars ? err.chars : "");
    }
    ok &= test_check(!init_st.has_error && init_st.node_count > 0u,
                     "multi-file ESM app compiles with > 0 nodes");
    ok &= test_check(host.watcher.module_count >= 1u,
                     "local ESM watcher discovered components/MetricCard.tsx");
    ok &= test_check(surface_nodes_contain_text(host.surface, "Etch GPU"),
                     "imported MetricCard component rendered inside app.tsx");

    char bundle_path[kPathCap] = {};
    auto* bundled = inlay_surface_create(inlay::to_c_context(host.ctx), nullptr);
    ok &= test_check(join_path(dir, "app.inlaybundle", bundle_path, sizeof(bundle_path)) &&
                     write_bundle(dir, bundle_path, true) &&
                     inlay_surface_load_bundle_file(bundled, bundle_path) &&
                     surface_nodes_contain_text(bundled, "Etch GPU"),
                     "pack transpiled project and load it from disk");
    inlay_surface_destroy(bundled);

    auto step_frames = [&](uint32_t n) noexcept {
        for (uint32_t i = 0u; i < n; ++i) {
            etch::begin_frame(host.ctx, {
                .viewport_w = host.viewport_w,
                .viewport_h = host.viewport_h,
                .dt_seconds = 1.0f / 60.0f,
            });
            build_dev_frame(&host);
            etch::end_frame(host.ctx);
        }
    };

    step_frames(12u);
    const bool png_ok = etch::render_headless_png(
        host.ctx, host.viewport_w, host.viewport_h,
        out_png, etch::theme(host.ctx).bg_canvas);
    const etch::FrameStats fstats = etch::frame_stats(host.ctx);
    SDL_PathInfo png_info = {};
    ok &= test_check(png_ok && fstats.draw_call_count > 0u &&
                     SDL_GetPathInfo(out_png, &png_info) && png_info.size > 0u,
                     "exported headless_initial.png with non-zero draw calls");

    // 3. Mutate state, rewrite components/MetricCard.tsx on disk, trigger multi-file HMR reload.
    ok &= test_check(inlay_surface_set_state_json(host.surface, ETCH_STR_LIT("{\"probe\":77}")),
                     "set persisted surface state JSON before HMR");

    static constexpr char kUpdatedMetricCard[] =
        "export interface MetricCardProps {\n"
        "  label: string;\n"
        "  value: string;\n"
        "  hint?: string;\n"
        "  accent?: boolean;\n"
        "}\n"
        "export const MetricCard = memo((props: MetricCardProps) => (\n"
        "  <Col cls=\"flex-1 min-w-0 bg-elevated border border-subtle rounded-md p-3 gap-1\">\n"
        "    <Text cls=\"text-2xs font-mono text-muted tracking-wide\">{props.label}</Text>\n"
        "    <Text cls=\"text-xl font-semibold tabular-nums text-primary\">{props.value}</Text>\n"
        "    <Text cls=\"text-xs text-accent\">HOT_RELOADED_OK</Text>\n"
        "  </Col>\n"
        "));\n";

    ok &= test_check(SDL_SaveFile(card_path, kUpdatedMetricCard, sizeof(kUpdatedMetricCard) - 1u),
                     "rewrite components/MetricCard.tsx on disk");
    const bool reloaded_mod = poll_project_watcher(&host, false, true);
    const InlaySurfaceStats mod_st = inlay_surface_stats(host.surface);
    const EtchStr state_after_mod = inlay_surface_state_json(host.surface);
    ok &= test_check(reloaded_mod && !mod_st.has_error && mod_st.node_count > 0u,
                     "dependency module edit triggered clean transactional HMR");
    ok &= test_check(surface_nodes_contain_text(host.surface, "HOT_RELOADED_OK"),
                     "updated MetricCard marker HOT_RELOADED_OK rendered after HMR");
    ok &= test_check(state_after_mod.chars && std::strstr(state_after_mod.chars, "\"probe\":77") != nullptr,
                     "surface state JSON preserved across dependency HMR");

    size_t saved_app_len = 0u;
    auto* saved_app = static_cast<char*>(SDL_LoadFile(app_path, &saved_app_len));
    ok &= test_check(saved_app != nullptr && saved_app_len > 0u, "backup valid app.tsx");
    if (saved_app) {
        static constexpr char kBrokenApp[] =
            "import { MetricCard } from './components/MetricCard';\n"
            "export function render() { return <Col><MetricCard label=\"X\" value=\"1\"></Broken>; }\n";
        ok &= test_check(SDL_SaveFile(app_path, kBrokenApp, sizeof(kBrokenApp) - 1u),
                         "write broken JSX to app.tsx");
        (void)poll_project_watcher(&host, false, true);
        const InlaySurfaceStats err_st = inlay_surface_stats(host.surface);
        ok &= test_check(err_st.has_error,
                         "broken JSX surfaces reload error flag");
        ok &= test_check(err_st.node_count > 0u && surface_nodes_contain_text(host.surface, "HOT_RELOADED_OK"),
                         "live UI tree stays intact during broken JSX reload error");
        step_frames(2u); // Verify rendering with error banner does not crash.

        // Restore valid app.tsx and verify clean recovery.
        ok &= test_check(SDL_SaveFile(app_path, saved_app, saved_app_len),
                         "restore valid app.tsx on disk");
        SDL_free(saved_app);

        (void)poll_project_watcher(&host, false, true);
        const InlaySurfaceStats rec_st = inlay_surface_stats(host.surface);
        ok &= test_check(!rec_st.has_error && rec_st.node_count > 0u &&
                         surface_nodes_contain_text(host.surface, "HOT_RELOADED_OK"),
                         "restored valid app.tsx recovers cleanly with HOT_RELOADED_OK intact");
        step_frames(2u);
    }

    {
        char locales_dir[kPathCap] = {};
        char en_json_path[kPathCap] = {};
        char zh_json_path[kPathCap] = {};
        char json_bundle_path[kPathCap] = {};
        ok &= join_path(dir, "locales", locales_dir, sizeof(locales_dir)) &&
              join_path(locales_dir, "en.json", en_json_path, sizeof(en_json_path)) &&
              join_path(locales_dir, "zh.json", zh_json_path, sizeof(zh_json_path)) &&
              join_path(dir, "app_json.inlaybundle", json_bundle_path, sizeof(json_bundle_path));
        SDL_CreateDirectory(locales_dir);
        static constexpr char kEnJson[] = "{\n  \"nav\": { \"home\": \"JSON_HOME_V1\" },\n  \"items_one\": \"{count} item\",\n  \"items_other\": \"{count} items\"\n}\n";
        static constexpr char kZhJson[] = "{\n  \"nav\": { \"home\": \"JSON_ZH_HOME\" }\n}\n";
        ok &= test_check(SDL_SaveFile(en_json_path, kEnJson, sizeof(kEnJson) - 1u) &&
                         SDL_SaveFile(zh_json_path, kZhJson, sizeof(kZhJson) - 1u),
                         "write locales/en.json and locales/zh.json");

        char json_dts_path[kPathCap] = {};
        ok &= join_path(dir, ".inlay/inlay-json.d.ts", json_dts_path, sizeof(json_dts_path));
        uint32_t json_dts_bytes = 0u;
        ok &= test_check(export_dts_from_surface(host.surface, dir, &json_dts_bytes, nullptr, 0u) &&
                         file_contains(tsconfig_path, "\"resolveJsonModule\": true") &&
                         file_contains(tsconfig_path, ".inlay/inlay-json.d.ts") &&
                         !file_contains(dts_path, "declare module \"*.json\"") &&
                         file_contains(json_dts_path, "declare module \"*.json\"") &&
                         file_contains(json_dts_path, "declare module \"./locales/en.json\"") &&
                         file_contains(json_dts_path, "\"home\": string;") &&
                         !file_contains(json_dts_path, "\nexport ") &&
                         !file_contains(json_dts_path, "\nimport "),
                         ".inlay/inlay-json.d.ts emits script-mode ambient .json declarations and tsconfig enables resolveJsonModule");

        static constexpr char kJsonApp[] =
            "import en from './locales/en.json';\n"
            "import zh from './locales/zh.json';\n"
            "registerMessages('en', en);\n"
            "registerMessages('zh', zh);\n"
            "setLocale('en');\n"
            "export function render() {\n"
            "  return <Col><Text>{en.nav.home}</Text><Text>{t('nav.home')}</Text><Text>{zh.nav.home}</Text></Col>;\n"
            "}\n";
        ok &= test_check(SDL_SaveFile(app_path, kJsonApp, sizeof(kJsonApp) - 1u),
                         "rewrite app.tsx to import locales/en.json and locales/zh.json");
        const bool reloaded_json = poll_project_watcher(&host, false, true);
        const InlaySurfaceStats jst = inlay_surface_stats(host.surface);
        ok &= test_check(reloaded_json && !jst.has_error &&
                         surface_nodes_contain_text(host.surface, "JSON_HOME_V1") &&
                         surface_nodes_contain_text(host.surface, "JSON_ZH_HOME"),
                         "imported .json modules render and register into i18n catalog");

        auto* json_bundled = inlay_surface_create(inlay::to_c_context(host.ctx), nullptr);
        ok &= test_check(write_bundle(dir, json_bundle_path, true) &&
                         inlay_surface_load_bundle_file(json_bundled, json_bundle_path) &&
                         surface_nodes_contain_text(json_bundled, "JSON_HOME_V1") &&
                         surface_nodes_contain_text(json_bundled, "JSON_ZH_HOME"),
                         "pack transpiled project with .json modules and load from disk");
        inlay_surface_destroy(json_bundled);

        static constexpr char kEnJsonV2[] = "{\n  \"nav\": { \"home\": \"JSON_HOME_V2\" }\n}\n";
        ok &= test_check(SDL_SaveFile(en_json_path, kEnJsonV2, sizeof(kEnJsonV2) - 1u),
                         "edit locales/en.json on disk");
        const bool hmr_json = poll_project_watcher(&host, false, true);
        const InlaySurfaceStats jst2 = inlay_surface_stats(host.surface);
        ok &= test_check(hmr_json && !jst2.has_error &&
                         surface_nodes_contain_text(host.surface, "JSON_HOME_V2"),
                         ".json file edit triggers HMR reload");

        static constexpr char kBadJson[] = "{ \"nav\": alert(1) }\n";
        ok &= test_check(SDL_SaveFile(en_json_path, kBadJson, sizeof(kBadJson) - 1u),
                         "write malformed locales/en.json");
        (void)poll_project_watcher(&host, false, true);
        const InlaySurfaceStats jerr = inlay_surface_stats(host.surface);
        ok &= test_check(jerr.has_error && surface_nodes_contain_text(host.surface, "JSON_HOME_V2"),
                         "malformed .json rejected safely without corrupting live tree");

        bool saw_tsconfig = false;
        for (uint32_t mi = 0u; mi < host.watcher.module_count; ++mi) {
            if (str_ieq(path_basename(host.watcher.modules[mi].rel_path), "tsconfig.json")) {
                saw_tsconfig = true;
            }
        }
        ok &= test_check(!saw_tsconfig, "root tsconfig.json excluded from script module catalog");
    }

    {
        char assets_dir[kPathCap] = {};
        char sample_png[kPathCap] = {};
        ok &= join_path(dir, "assets", assets_dir, sizeof(assets_dir)) &&
              join_path(assets_dir, "sample.png", sample_png, sizeof(sample_png));
        SDL_CreateDirectory(assets_dir);
        ok &= test_check(etch_render_headless_png(inlay::to_c_context(host.ctx), 32, 32, sample_png,
                                                  etch_rgba8(64, 128, 255, 255)),
                         "render sample PNG asset into project assets/");

        char out_p[kPathCap] = {};
        ok &= test_check(
            !dev_resolve_safe_image_path(dir, ETCH_STR_LIT("../secret.png"), out_p, sizeof(out_p)) &&
            !dev_resolve_safe_image_path(dir, ETCH_STR_LIT("assets/../../escape.png"), out_p, sizeof(out_p)) &&
            !dev_resolve_safe_image_path(dir, ETCH_STR_LIT("/abs/path.png"), out_p, sizeof(out_p)) &&
            !dev_resolve_safe_image_path(dir, ETCH_STR_LIT("C:\\windows\\win.ini"), out_p, sizeof(out_p)) &&
            dev_resolve_safe_image_path(dir, ETCH_STR_LIT("assets/sample.png"), out_p, sizeof(out_p)),
            "dev_resolve_safe_image_path rejects traversal/absolute paths and accepts project-relative paths");

        char outside_dir[kPathCap] = {};
        char outside_png[kPathCap] = {};
        char link_dir[kPathCap] = {};
        if (std::snprintf(outside_dir, sizeof(outside_dir), "%s_outside", dir) > 0 &&
            join_path(outside_dir, "secret.png", outside_png, sizeof(outside_png)) &&
            join_path(assets_dir, "escape_link", link_dir, sizeof(link_dir))) {
            SDL_CreateDirectory(outside_dir);
            (void)etch_render_headless_png(inlay::to_c_context(host.ctx), 8, 8, outside_png,
                                           etch_rgba8(255, 0, 0, 255));
            bool link_created = false;
#if defined(_WIN32)
            char cmd[kPathCap * 3u] = {};
            if (std::snprintf(cmd, sizeof(cmd), "mklink /J \"%s\" \"%s\" >nul 2>nul", link_dir, outside_dir) > 0) {
                link_created = (std::system(cmd) == 0);
            }
#else
            link_created = (symlink(outside_dir, link_dir) == 0);
#endif
            if (link_created) {
                uint8_t* esc_bytes = nullptr;
                size_t esc_size = 0u;
                ok &= test_check(
                    !dev_resolve_safe_image_path(dir, ETCH_STR_LIT("assets/escape_link/secret.png"), out_p, sizeof(out_p)) &&
                    !dev_read_safe_image_bytes(dir, ETCH_STR_LIT("assets/escape_link/secret.png"), &esc_bytes, &esc_size),
                    "dev image helpers reject symlink/junction escaping project root");
                SDL_free(esc_bytes);
#if defined(_WIN32)
                RemoveDirectoryA(link_dir);
#else
                unlink(link_dir);
#endif
            }
            (void)SDL_RemovePath(outside_png);
            (void)SDL_RemovePath(outside_dir);
        }

        {
            uint8_t* img_bytes = nullptr;
            size_t img_size = 0u;
            const bool read_valid = dev_read_safe_image_bytes(dir, ETCH_STR_LIT("assets/sample.png"), &img_bytes, &img_size);
            ok &= test_check(read_valid && img_bytes && img_size > 8u &&
                             img_bytes[0] == 0x89u && img_bytes[1] == 'P' && img_bytes[2] == 'N' && img_bytes[3] == 'G',
                             "dev_read_safe_image_bytes reads validated PNG from open handle");
            SDL_free(img_bytes);
            img_bytes = nullptr;
            img_size = 0u;
            ok &= test_check(
                !dev_read_safe_image_bytes(dir, ETCH_STR_LIT("../secret.png"), &img_bytes, &img_size) &&
                !dev_read_safe_image_bytes(dir, ETCH_STR_LIT("/abs/path.png"), &img_bytes, &img_size),
                "dev_read_safe_image_bytes rejects traversal and absolute paths");
            SDL_free(img_bytes);
        }

        {
            char empty_png[kPathCap] = {};
            char bad_bundle[kPathCap] = {};
            if (join_path(assets_dir, "empty.png", empty_png, sizeof(empty_png)) &&
                join_path(dir, "bad_empty.inlaybundle", bad_bundle, sizeof(bad_bundle))) {
                ok &= test_check(SDL_SaveFile(empty_png, "", 0u), "write 0-byte test PNG");
                ok &= test_check(!write_bundle(dir, bad_bundle, true),
                                 "write_bundle rejects 0-byte image payload for loader parity");
                (void)SDL_RemovePath(empty_png);
                (void)SDL_RemovePath(bad_bundle);
            }
            char long_name[160] = {};
            std::memset(long_name, 'a', 132u);
            std::memcpy(long_name + 132u, ".png", 5u);
            char long_png[kPathCap] = {};
            if (join_path(assets_dir, long_name, long_png, sizeof(long_png)) &&
                join_path(dir, "bad_long.inlaybundle", bad_bundle, sizeof(bad_bundle))) {
                const uint8_t tiny[4] = {1u, 2u, 3u, 4u};
                if (SDL_SaveFile(long_png, tiny, sizeof(tiny))) {
                    ok &= test_check(!write_bundle(dir, bad_bundle, true),
                                     "write_bundle rejects asset path exceeding inlay_bundle::max_name_bytes");
                    (void)SDL_RemovePath(long_png);
                }
                (void)SDL_RemovePath(bad_bundle);
            }
        }

        InlayImageResult img_res = {};
        bool resolved_img = false;
        for (int attempt = 0; attempt < 40 && !resolved_img; ++attempt) {
            (void)inlay_image_loader_poll(host.image_loader, 4u);
            if (dev_image_resolver(ETCH_STR_LIT("sample"), ETCH_STR_LIT("assets/sample.png"), &img_res, &host) &&
                img_res.texture != nullptr) {
                resolved_img = true;
                break;
            }
            SDL_Delay(5);
        }
        ok &= test_check(resolved_img && img_res.texture != nullptr &&
                         img_res.width_px == 32.f && img_res.height_px == 32.f,
                         "dev_image_resolver loads project-relative PNG via InlayImageLoader");

        ok &= test_check(storage_hook_set(ETCH_STR_LIT("host_k1"), ETCH_STR_LIT("v1"), &host.storage) &&
                         storage_hook_set(ETCH_STR_LIT("host_k2"), ETCH_STR_LIT("v2"), &host.storage),
                         "seed DiskStorage with two host keys");
        auto* ls_surf = inlay_surface_create(inlay::to_c_context(host.ctx), nullptr);
        if (ls_surf) {
            inlay_surface_set_storage_hooks_ex(ls_surf, storage_hook_get, storage_hook_set,
                                               storage_hook_remove, storage_hook_keys, &host.storage);
            static constexpr char kLsScript[] =
                "const n0 = localStorage.length;\n"
                "const keys = [];\n"
                "for (let i = 0; i < n0; i++) keys.push(localStorage.key(i));\n"
                "keys.sort();\n"
                "localStorage.clear();\n"
                "const n1 = localStorage.length;\n"
                "state.n0 = n0; state.keys = keys.join(','); state.n1 = n1;\n"
                "function render() { return h('text', { text: state.keys }); }\n";
            ok &= test_check(inlay_surface_set_script(ls_surf, {kLsScript, uint32_t(sizeof(kLsScript) - 1u), true}),
                             "localStorage enumeration script executes against DiskStorage");
            const EtchStr ls_json = inlay_surface_state_json(ls_surf);
            ok &= test_check(ls_json.chars &&
                             std::strstr(ls_json.chars, "\"n0\":2") != nullptr &&
                             std::strstr(ls_json.chars, "\"keys\":\"host_k1,host_k2\"") != nullptr &&
                             std::strstr(ls_json.chars, "\"n1\":0") != nullptr &&
                             host.storage.count == 0u,
                             "localStorage.length/.key/.clear enumerate and clear host DiskStorage");
            inlay_surface_destroy(ls_surf);
        }
    }

    {
        char en_json_p[kPathCap] = {};
        if (join_path(dir, "locales/en.json", en_json_p, sizeof(en_json_p))) {
            static constexpr char kEnOk[] = "{\"nav\":{\"home\":\"HTTP_SERVE_OK\"}}\n";
            (void)SDL_SaveFile(en_json_p, kEnOk, sizeof(kEnOk) - 1u);
        }
        BundleProject srv_proj = {};
        bool http_ok = init_bundle_project(&srv_proj, dir, true);
#if defined(_WIN32)
        WSADATA wsa = {};
        const bool wsa_ok = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
        http_ok = http_ok && wsa_ok;
#endif
        HttpSocket listener = http_ok ? listen_http("127.0.0.1", "0") : kInvalidSocket;
        uint16_t bound_port = 0u;
        if (listener != kInvalidSocket) {
            sockaddr_in sin = {};
            socklen_t slen = sizeof(sin);
            if (getsockname(listener, reinterpret_cast<sockaddr*>(&sin), &slen) == 0) {
                bound_port = ntohs(sin.sin_port);
            }
        }
        http_ok = http_ok && listener != kInvalidSocket && bound_port != 0u;
        if (http_ok) {
            struct ServeCtx { HttpSocket listener; BundleProject* proj; };
            ServeCtx sctx = {listener, &srv_proj};
            SDL_Thread* srv_thread = SDL_CreateThread([](void* ud) -> int {
                auto* sc = static_cast<ServeCtx*>(ud);
                for (int r = 0; r < 2; ++r) {
                    const HttpSocket client = accept(sc->listener, nullptr, nullptr);
                    if (client == kInvalidSocket) break;
                    handle_http_request(client, sc->proj);
                    close_http_socket(client);
                }
                return 0;
            }, "inlay_dev_serve_test", &sctx);

            auto http_get = [&](const char* req_path, ByteBuf& out) -> bool {
                sockaddr_in addr = {};
                addr.sin_family = AF_INET;
                addr.sin_port = htons(bound_port);
                inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
                const HttpSocket sock = socket(AF_INET, SOCK_STREAM, 0);
                if (sock == kInvalidSocket) return false;
                bool ok_req = (connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
                char req[256] = {};
                const int rn = std::snprintf(req, sizeof(req),
                    "GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n", req_path);
                ok_req = ok_req && rn > 0 && send_http_bytes(sock, req, static_cast<size_t>(rn));
                char chunk[4096];
                while (ok_req) {
                    const auto n = recv(sock, chunk, sizeof(chunk), 0);
                    if (n <= 0) break;
                    ok_req = byte_buf_append(&out, chunk, static_cast<size_t>(n));
                }
                close_http_socket(sock);
                return ok_req;
            };

            ByteBuf health_resp = {};
            const bool h_get = http_get("/health", health_resp);
            ok &= test_check(h_get && health_resp.data &&
                             std::strstr(health_resp.data, "200 OK") != nullptr &&
                             std::strstr(health_resp.data, "\"ok\":true") != nullptr,
                             "inlay-dev serve /health returns 200 OK JSON");
            byte_buf_free(&health_resp);

            ByteBuf bundle_resp = {};
            const bool b_get = http_get("/app.inlaybundle", bundle_resp);
            const char* hdr_end = (b_get && bundle_resp.data) ? std::strstr(bundle_resp.data, "\r\n\r\n") : nullptr;
            const size_t body_off = hdr_end ? static_cast<size_t>((hdr_end + 4) - bundle_resp.data) : bundle_resp.len;
            const size_t body_len = body_off < bundle_resp.len ? (bundle_resp.len - body_off) : 0u;
            auto* http_surf = inlay_surface_create(inlay::to_c_context(host.ctx), nullptr);
            const bool loaded_http = http_surf && body_len >= inlay_bundle::header_bytes &&
                std::memcmp(bundle_resp.data + body_off, inlay_bundle::magic, 4u) == 0 &&
                inlay_surface_load_bundle(http_surf, bundle_resp.data + body_off, body_len) &&
                surface_nodes_contain_text(http_surf, "HTTP_SERVE_OK");
            ok &= test_check(loaded_http,
                             "inlay-dev serve /app.inlaybundle delivers SHA-256-verified v2 bundle that loads cleanly");
            if (http_surf) inlay_surface_destroy(http_surf);
            byte_buf_free(&bundle_resp);

            if (srv_thread) SDL_WaitThread(srv_thread, nullptr);
            close_http_socket(listener);
        } else {
            ok &= test_check(false, "inlay-dev serve loopback listener failed to bind");
        }
#if defined(_WIN32)
        if (wsa_ok) WSACleanup();
#endif
        free_bundle_project(&srv_proj);
    }

    {
        BundleFiles bf = {};
        BundleScan bscan = {&bf, "assets", 1u, true};
        const SDL_EnumerationResult eres = scan_bundle_file(&bscan, "assets", "icons\\logo.png");
        ok &= test_check(eres == SDL_ENUM_FAILURE && !bscan.ok && bf.count == 0u,
                         "bundle scan rejects literal backslash in enumerated filename before join_path");
        SDL_free(bf.sources);
    }

    shutdown_host(&host);
    if (ok) {
        std::puts("inlay-dev self-test: PASS");
        return 0;
    }
    std::puts("inlay-dev self-test: FAIL");
    return 1;
}

// ============================================================================
// Usage & CLI Entry Point
// ============================================================================

void print_usage() noexcept {
    std::puts(
        "inlay-dev " INLAY_VERSION_STRING " (Etch " ETCH_VERSION_STRING ") — Zero-Node Native TSX HMR Host\n"
        "\n"
        "Usage:\n"
        "  inlay-dev [dir-or-entry.tsx] [options]   Launch live native HMR desktop host\n"
        "  inlay-dev init [dir] [--force]           Scaffold a typed multi-file TSX project\n"
        "  inlay-dev types [dir-or-entry]           Sync .inlay/inlay-env.d.ts & tsconfig.json\n"
        "  inlay-dev test <entry-or-dir> [--trace] [--json] [--out-trace path] [--renderer name]\n"
        "  inlay-dev --self-test <dir>              Run headless CLI/ESM/HMR self-test\n"
        "\n"
        "Options:\n"
        "  --demo                    Run built-in interactive playground\n"
        "  --light | --dark          Select initial color theme (default: dark)\n"
        "  --inspect                 Open F12 Declarative Node Inspector at startup\n"
        "  --chromeless              Hide 32 px dev toolbar at startup (toggle with F11)\n"
        "  --no-types                Skip automatic .inlay/inlay-env.d.ts sync on launch\n"
        "  --headless <out.png>      Render 12 frames headlessly and export PNG\n"
        "  --width <px>              Initial window / headless width (default: 1280)\n"
        "  --height <px>             Initial window / headless height (default: 800)\n"
        "  --renderer <d3d12|vulkan> Select SDL GPU backend\n"
        "  -v, --version             Print version information\n"
        "  -h, --help                Show this help\n"
        "\n"
        "  inlay-dev bundle <entry_or_dir> -o <out.inlaybundle> [--transpile]\n"
        "  inlay-dev serve <entry_or_dir> [--host 0.0.0.0] [--port 8787] [--transpile]\n"
        "\n"
        "Shortcuts:\n"
        "  F12                       Toggle Declarative Node Inspector\n"
        "  Ctrl+Shift+C              Toggle Inspector element pick mode\n"
        "  Ctrl+Shift+L              Toggle Light / Dark theme\n"
        "  Ctrl+R / F5               Force reload project modules\n"
        "  F11                       Toggle 32 px dev toolbar\n");
}

bool parse_u32_clamped(const char* s, uint32_t lo, uint32_t hi, uint32_t* out) noexcept {
    if (!s || !s[0]) return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s, &end, 10);
    if (!end || *end != '\0') return false;
    if (v < lo) *out = lo;
    else if (v > hi) *out = hi;
    else *out = static_cast<uint32_t>(v);
    return true;
}

const char* normalize_renderer_arg(const char* name) noexcept {
    if (!name || !name[0]) return nullptr;
    if (str_ieq(name, "d3d12")) return "direct3d12";
    return name;
}

} // namespace

int cmd_test(int argc, char** argv) noexcept;

bool dev_register_test_entry(InlaySurface* surface, const char* path) noexcept {
    ProjectWatcher watcher = {};
    char label[160] = {};
    bool disk = false;
    if (!resolve_project_entry(path, false, &watcher, label, sizeof(label), &disk) || !disk) return false;
    ScanCtx scan = {&watcher, surface, "", 0u, true, false, false};
    scan_directory_recursive(&scan, watcher.entry_dir, "", 0u);
    if (!scan.complete) {
        watcher_free(&watcher);
        return SDL_SetError("could not register all sibling modules for '%s'", path);
    }
    size_t size = 0;
    auto* src = static_cast<char*>(SDL_LoadFile(watcher.entry_abs_path, &size));
    bool ok = src && size <= UINT32_MAX && inlay_surface_register_module(surface,
        ETCH_STR_LIT("inlay:test-entry"), {src, static_cast<uint32_t>(size), false});
    SDL_free(src);
    watcher_free(&watcher);
    return ok;
}

char* dev_decode_json_string(EtchStr json, size_t* pos) noexcept {
    ByteBuf buffer = {};
    if (json_parse_string(json.chars, json.length, pos, &buffer) && buffer.len == std::strlen(buffer.data ? buffer.data : ""))
        return buffer.data ? buffer.data : SDL_strdup("");
    byte_buf_free(&buffer);
    return nullptr;
}

int main(int argc, char** argv) {
    if (argc >= 2) {
        if (std::strcmp(argv[1], "-h") == 0 || std::strcmp(argv[1], "--help") == 0 ||
            std::strcmp(argv[1], "help") == 0) {
            print_usage();
            return 0;
        }
        if (std::strcmp(argv[1], "-v") == 0 || std::strcmp(argv[1], "--version") == 0) {
            std::printf("inlay-dev %s (Etch %s)\n", INLAY_VERSION_STRING, ETCH_VERSION_STRING);
            return 0;
        }
        if (std::strcmp(argv[1], "test") == 0) return cmd_test(argc, argv);
        if (std::strcmp(argv[1], "bundle") == 0) return cmd_mobile_bundle(argc, argv, false);
        if (std::strcmp(argv[1], "serve") == 0) return cmd_mobile_bundle(argc, argv, true);
        if (std::strcmp(argv[1], "init") == 0) {
            const char* dir = ".";
            bool force = false;
            for (int i = 2; i < argc; ++i) {
                if (std::strcmp(argv[i], "--force") == 0 || std::strcmp(argv[i], "-f") == 0) {
                    force = true;
                } else if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
                    print_usage();
                    return 0;
                } else if (argv[i][0] != '-') {
                    dir = argv[i];
                } else {
                    std::fprintf(stderr, "inlay-dev init: unknown option '%s'\n", argv[i]);
                    return 1;
                }
            }
            return cmd_init(dir, force);
        }
        if (std::strcmp(argv[1], "types") == 0) {
            const char* target = ".";
            for (int i = 2; i < argc; ++i) {
                if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
                    print_usage();
                    return 0;
                } else if (argv[i][0] != '-') {
                    target = argv[i];
                } else {
                    std::fprintf(stderr, "inlay-dev types: unknown option '%s'\n", argv[i]);
                    return 1;
                }
            }
            return cmd_types(target);
        }
    }

    HostOptions opts = {};
    opts.width = 1280u;
    opts.height = 800u;
    const char* self_test_dir = nullptr;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (std::strcmp(a, "-h") == 0 || std::strcmp(a, "--help") == 0) {
            print_usage();
            return 0;
        }
        if (std::strcmp(a, "-v") == 0 || std::strcmp(a, "--version") == 0) {
            std::printf("inlay-dev %s (Etch %s)\n", INLAY_VERSION_STRING, ETCH_VERSION_STRING);
            return 0;
        }
        if (std::strcmp(a, "--self-test") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "inlay-dev: --self-test requires <dir>\n");
                return 1;
            }
            self_test_dir = argv[++i];
        } else if (std::strcmp(a, "--headless") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "inlay-dev: --headless requires <out.png>\n");
                return 1;
            }
            opts.headless_png = argv[++i];
        } else if (std::strcmp(a, "--light") == 0) {
            opts.light_mode = true;
        } else if (std::strcmp(a, "--dark") == 0) {
            opts.light_mode = false;
        } else if (std::strcmp(a, "--inspect") == 0) {
            opts.inspect = true;
        } else if (std::strcmp(a, "--chromeless") == 0) {
            opts.chromeless = true;
        } else if (std::strcmp(a, "--demo") == 0) {
            opts.demo = true;
        } else if (std::strcmp(a, "--no-types") == 0) {
            opts.no_types = true;
        } else if (std::strcmp(a, "--width") == 0) {
            if (i + 1 >= argc || !parse_u32_clamped(argv[++i], 320u, 4096u, &opts.width)) {
                std::fprintf(stderr, "inlay-dev: invalid --width value\n");
                return 1;
            }
        } else if (std::strcmp(a, "--height") == 0) {
            if (i + 1 >= argc || !parse_u32_clamped(argv[++i], 240u, 4096u, &opts.height)) {
                std::fprintf(stderr, "inlay-dev: invalid --height value\n");
                return 1;
            }
        } else if (std::strcmp(a, "--renderer") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "inlay-dev: --renderer requires a backend name\n");
                return 1;
            }
            opts.gpu_driver = normalize_renderer_arg(argv[++i]);
        } else if (a[0] != '-') {
            opts.target_arg = a;
        } else {
            std::fprintf(stderr, "inlay-dev: unknown option '%s' (run --help for usage)\n", a);
            return 1;
        }
    }

    if (self_test_dir) {
        return cmd_self_test(self_test_dir, opts.gpu_driver);
    }
    return run_host(opts);
}
