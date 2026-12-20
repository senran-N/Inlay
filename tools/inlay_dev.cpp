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
#include "../src/inlay_internal.h"
#include "../src/inlay_dts.h"
#include "../src/inlay_utility.h"
#include "inlay_check_program.h"
#include "inlay_test_declarations.h"
#include "inlay_starter.h"
#include "inlay_release_graph.h"
#if defined(INLAY_ENABLE_NET)
#include <inlay/inlay_net_c.h>
#endif
#include <inlay/inlay.h>
#include "inlay_cli_renderer.h"
#include "inlay_desktop_chrome.h"
#include <SDL3/SDL.h>
// Use the same UTF-8 process arguments as the release runner. On Windows the
// CRT's narrow argv is in the local code page, while SDL paths are UTF-8.
#include <SDL3/SDL_main.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace inlay_private_io {
bool replace(const char*, const char*, const void*, size_t);
bool missing(const char*);
} // namespace inlay_private_io

struct DevBundler;
int dev_bundler_manifest(const char* config, bool package, const char* release_permissions);
DevBundler* dev_bundler_open(const char* root, const char* entry, bool test, bool watch);
void dev_bundler_close(DevBundler*);
bool dev_bundler_force(DevBundler*);
int dev_bundler_poll(DevBundler*, InlaySurface*, bool wait);
int dev_bundler_output(DevBundler*, bool wait, EtchStr& code, EtchStr& map);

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
// imports from the entry script ('./ResultList') resolve directly
// to project-relative registered module names ('ResultList.tsx').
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

enum class StorageMode { Memory, Disk, ReadOnly };

struct DiskStorage {
    StorageEntry* entries;
    uint32_t count;
    uint32_t cap;
    SDL_PathInfo source;
    StorageMode mode;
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

bool disk_storage_unchanged(const DiskStorage* ds) noexcept {
    if (ds->source.type == SDL_PATHTYPE_NONE) return inlay_private_io::missing(ds->file_path);
    SDL_PathInfo current = {};
    return SDL_GetPathInfo(ds->file_path, &current) && current.type == SDL_PATHTYPE_FILE &&
           current.size == ds->source.size && current.modify_time == ds->source.modify_time;
}

// Serialize the proposed slot and count before changing the live entries.
bool disk_storage_save(DiskStorage* ds, uint32_t slot, const StorageEntry& replacement, uint32_t count) noexcept {
    if (ds->mode == StorageMode::Memory) return true;
    ByteBuf out = {};
    bool ok = byte_buf_lit(&out, "{\n");
    for (uint32_t i = 0u; i < count && ok; ++i) {
        const auto& entry = i == slot ? replacement : ds->entries[i];
        ok = byte_buf_lit(&out, "  ") && json_append_escaped(&out, entry.key, entry.key_len) &&
             byte_buf_lit(&out, ": ") && json_append_escaped(&out, entry.val, entry.val_len) &&
             byte_buf_lit(&out, (i + 1u < count) ? ",\n" : "\n");
    }
    ok = ok && byte_buf_lit(&out, "}\n");
    ok = ok && disk_storage_unchanged(ds) &&
         inlay_private_io::replace(ds->dir_path, ds->file_path, out.data, out.len);
    if (ok && (!SDL_GetPathInfo(ds->file_path, &ds->source) || ds->source.size != out.len)) {
        ds->mode = StorageMode::ReadOnly;
    }
    byte_buf_free(&out);
    return ok;
}

bool disk_storage_upsert(DiskStorage* ds, EtchStr key, EtchStr value) noexcept {
    if (!key.chars || !key.length || key.length > kMaxStorageKeyBytes || value.length > kMaxStorageValBytes ||
        (!value.chars && value.length) || std::memchr(key.chars, 0, key.length) ||
        (value.length && std::memchr(value.chars, 0, value.length)) || !inlay_is_valid_utf8(key.chars, key.length) ||
        !inlay_is_valid_utf8(value.chars, value.length)) return false;

    uint32_t i = 0u;
    while (i < ds->count && (ds->entries[i].key_len != key.length ||
           std::memcmp(ds->entries[i].key, key.chars, key.length) != 0)) ++i;
    const bool insert = i == ds->count;
    const uint32_t count = ds->count + (insert ? 1u : 0u);
    if (!inlay_grow_pod(ds->entries, ds->cap, count, 16u, kMaxStorageEntries)) return false;

    char* nk = insert ? static_cast<char*>(SDL_malloc(size_t(key.length) + 1u)) : ds->entries[i].key;
    auto* nv = static_cast<char*>(SDL_malloc(size_t(value.length) + 1u));
    if (insert && nk) {
        std::memcpy(nk, key.chars, key.length);
        nk[key.length] = '\0';
    }
    if (nv) {
        if (value.length) std::memcpy(nv, value.chars, value.length);
        nv[value.length] = '\0';
    }
    const StorageEntry next{nk, key.length, nv, value.length};
    if (!nk || !nv || !disk_storage_save(ds, i, next, count)) {
        if (insert) SDL_free(nk);
        SDL_free(nv);
        return false;
    }
    if (!insert) SDL_free(ds->entries[i].val);
    ds->entries[i] = next;
    ds->count = count;
    return true;
}

bool disk_storage_parse(DiskStorage* pending, InlayJsonScanner json) noexcept {
    if (!json.consume('{')) return false;
    if (!json.consume('}')) {
        char key[kMaxStorageKeyBytes + 1u];
        auto* value = static_cast<char*>(SDL_malloc(kMaxStorageValBytes + 1u));
        if (!value) return false;
        bool ok = true;
        do {
            uint32_t klen = 0u, vlen = 0u;
            bool truncated = false;
            const uint32_t before = pending->count;
            ok = json.parse_string_buf(key, sizeof(key), &klen, &truncated) && !truncated && json.consume(':') &&
                 json.parse_string_buf(value, kMaxStorageValBytes + 1u, &vlen, &truncated) && !truncated &&
                 disk_storage_upsert(pending, {key, klen, true}, {value, vlen, true}) && pending->count > before;
        } while (ok && json.consume(','));
        SDL_free(value);
        if (!ok || !json.consume('}')) return false;
    }
    json.skip_ws();
    return json.pos == json.len;
}

bool disk_storage_load(DiskStorage* ds, const char* root) noexcept {
    ds->mode = StorageMode::ReadOnly;
    if (!join_path(root, ".inlay", ds->dir_path, sizeof(ds->dir_path)) ||
        !join_path(ds->dir_path, "storage.json", ds->file_path, sizeof(ds->file_path)) ||
        !SDL_CreateDirectory(ds->dir_path)) return false;

    DiskStorage pending = {};
    SDL_PathInfo info = {};
    if (!inlay_private_io::missing(ds->file_path)) {
        if (!SDL_GetPathInfo(ds->file_path, &info) || info.type != SDL_PATHTYPE_FILE ||
            !info.size || info.size > UINT32_MAX) return false;
        size_t len = 0u;
        auto* raw = static_cast<char*>(SDL_LoadFile(ds->file_path, &len));
        const bool ok = raw && len == info.size && disk_storage_parse(&pending, {raw, uint32_t(len)});
        SDL_free(raw);
        if (!ok) {
            disk_storage_free(&pending);
            return false;
        }
    }
    disk_storage_free(ds);
    ds->entries = pending.entries;
    ds->count = pending.count;
    ds->cap = pending.cap;
    ds->source = info;
    ds->mode = StorageMode::Disk;
    return true;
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
    return ds && ds->mode != StorageMode::ReadOnly && disk_storage_upsert(ds, key, value);
}

bool storage_hook_remove(EtchStr key, void* user) {
    auto* ds = static_cast<DiskStorage*>(user);
    if (!ds || ds->mode == StorageMode::ReadOnly || !key.chars || !key.length) return false;
    for (uint32_t i = 0u; i < ds->count; ++i) {
        if (ds->entries[i].key_len == key.length &&
            std::memcmp(ds->entries[i].key, key.chars, key.length) == 0) {
            const uint32_t last = ds->count - 1u;
            if (!disk_storage_save(ds, i, ds->entries[last], last)) return false;
            SDL_free(ds->entries[i].key);
            SDL_free(ds->entries[i].val);
            if (i != last) ds->entries[i] = ds->entries[last];
            ds->count = last;
            return true;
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
    "lib": ["ES2022"],
    "types": [],
    "allowImportingTsExtensions": true,
    "module": "ESNext",
    "moduleResolution": "bundler",
    "resolveJsonModule": true,
    "jsx": "react",
    "jsxFactory": "__jsx",
    "jsxFragmentFactory": "__frag",
    "strict": true,
    "noEmit": true
  },
  "include": ["**/*.ts", "**/*.tsx", ".inlay/inlay-env.d.ts"]
}
)JSON";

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
- Local relative imports (`./components/QueueGuide`) hot-reload automatically.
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

#if defined(INLAY_ENABLE_NET)
bool load_net_permissions(InlaySurface* s, const char* root) {
    char path[kPathCap] = {};
    if (!join_path(root,"inlay.json",path,sizeof(path))) return false;
    if (!path_exists_file(path)) return true;
    size_t size = 0;
    char* json = static_cast<char*>(SDL_LoadFile(path,&size));
    const bool ok = json && size <= UINT32_MAX && inlay_net_attach_manifest(s,{json,uint32_t(size),false});
    SDL_free(json);
    if (!ok) std::fprintf(stderr,"inlay-dev: invalid network permissions in %s\n",path);
    return ok;
}
#endif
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
    DevBundler* bundler;

    WatchedModule* modules;
    uint32_t module_count;
    uint32_t module_cap;
};

void watcher_free(ProjectWatcher* w) noexcept {
    if (!w) return;
    dev_bundler_close(w->bundler);
    w->bundler = nullptr;
    SDL_free(w->modules);
    w->modules = nullptr;
    w->module_count = 0u;
    w->module_cap = 0u;
}

bool select_bundler(ProjectWatcher& w, bool test, bool watch, const char* release_permissions = nullptr) {
    char dir[kPathCap] = {};
    copy_cstr(dir, sizeof dir, w.project_root);
    for (;;) {
        char manifest[kPathCap], package[kPathCap], git[kPathCap];
        if (!join_path(dir, "inlay.json", manifest, sizeof manifest) ||
            !join_path(dir, "package.json", package, sizeof package) ||
            !join_path(dir, ".git", git, sizeof git))
            return SDL_SetError("Project path is too long");
        const bool has_config = path_exists_file(manifest), has_package = path_exists_file(package);
        if (has_config || has_package) {
            const int mode = has_config ? dev_bundler_manifest(manifest, has_package, release_permissions) : 1;
            if (mode <= 0) return mode == 0;
            w.bundler = dev_bundler_open(dir, w.entry_abs_path, test, watch);
            return w.bundler != nullptr;
        }
        if (path_exists_dir(git) || path_exists_file(git)) return true;
        char parent[kPathCap];
        path_parent_dir(dir, parent, sizeof parent);
        if (!std::strcmp(dir, parent)) return true;
        copy_cstr(dir, sizeof dir, parent);
    }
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
    bool borderless;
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

struct HostAction { EtchStr name; InlayActionFn invoke; };
constexpr HostAction default_actions[] = {
    {ETCH_STR_LIT("toggleTheme"), action_toggle_theme},
    {ETCH_STR_LIT("toggleInspector"), action_toggle_inspector},
    {ETCH_STR_LIT("pickElement"), action_pick_element},
    {ETCH_STR_LIT("reload"), action_reload}
};
constexpr EtchStr default_document = ETCH_STR_LIT("doc");
constexpr EtchStr default_buffer = ETCH_STR_LIT("editor");

void bind_default_host_surface_api(InlaySurface* surface, InlayDoc* doc,
                                   EtchTextBuffer* editor_buf, DevHost* host) noexcept {
    (void)inlay_surface_bind_document(surface, default_document, doc);
    (void)inlay_surface_bind_text_buffer(surface, default_buffer, editor_buf);
    for (auto& action : default_actions)
        (void)inlay_surface_bind_action(surface, action.name, action.invoke, host);
}

bool default_declarations(ByteBuf* out) noexcept {
    const auto visit = [](const void*, inlay_dts::Kind kind, inlay_dts::Name put, void* to) {
        if (kind == inlay_dts::Action) for (auto& a : default_actions) put(to, a.name.chars);
        if (kind == inlay_dts::Document) put(to, default_document.chars);
        if (kind == inlay_dts::Buffer) put(to, default_buffer.chars);
    };
    const uint32_t size = inlay_dts::write(visit, nullptr, nullptr, 0);
    // An ambient module must live outside the external module exporting the SDK.
    constexpr char reference[] = "/// <reference path=\"./inlay-test.d.ts\" />\n";
    if (!byte_buf_reserve(out, size + sizeof(reference) - 1u)) return false;
    byte_buf_lit(out, reference);
    out->len += inlay_dts::write(visit, nullptr, out->data + out->len, size + 1u);
    return true;
}

bool generate_dts_standalone(const char* project_root, uint32_t* out_bytes,
                             char* out_path, size_t out_path_cap) noexcept {
    char dir[kPathCap], path[kPathCap], test_path[kPathCap];
    if (!join_path(project_root, ".inlay", dir, sizeof(dir)) || !SDL_CreateDirectory(dir) ||
        !join_path(dir, "inlay-test.d.ts", test_path, sizeof(test_path)) ||
        !save_file_if_changed(test_path, inlay_test_declarations, sizeof(inlay_test_declarations) - 1u) ||
        !join_path(dir, "inlay-env.d.ts", path, sizeof(path))) return false;
    ByteBuf types{};
    const bool ok = default_declarations(&types) && save_file_if_changed(path, types.data, types.len);
    if (ok && out_bytes) *out_bytes = static_cast<uint32_t>(types.len);
    if (ok && out_path) copy_cstr(out_path, out_path_cap, path);
    byte_buf_free(&types);
    return ok;
}

// Polls all tracked local modules and entry script; returns true if a reload occurred.
bool poll_project_watcher(DevHost* host, bool force_reload, bool force_content_check) noexcept {
    if (!host || !host->watch_disk || !host->surface) return false;
    ProjectWatcher* w = &host->watcher;
    if (w->bundler) {
        if (force_reload && w->hmr_initialized && !dev_bundler_force(w->bundler)) return false;
        const int state = dev_bundler_poll(w->bundler, host->surface, !w->hmr_initialized || force_reload);
        w->hmr_initialized = true;
        if (state) {
            const auto stats = inlay_surface_stats(host->surface);
            host->last_reload_count = stats.reloads;
            host->last_reload_ms = stats.last_reload_ms;
            if (state < 0) {
                const auto err = inlay_surface_error(host->surface);
                std::fprintf(stderr, "inlay-dev: %.*s\n", int(err.length), err.chars ? err.chars : "");
            }
            etch::request_redraw(host->ctx);
        }
        return state != 0;
    }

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

struct StarterTemplateSpec {
    const char* name;
    const char* summary;
    const StarterAsset* assets;
    size_t count;
    bool has_test;
};

static constexpr StarterTemplateSpec kStarterTemplates[] = {
    {"palette", "app.tsx owns the search. ResultList.tsx draws the matching colors.",
     starter_palette_sources, sizeof(starter_palette_sources) / sizeof(starter_palette_sources[0]), true},
    {"counter", "app.tsx demonstrates fine-grained Signals with zero idle JS ticks.",
     starter_counter_sources, sizeof(starter_counter_sources) / sizeof(starter_counter_sources[0]), true},
    {"todo", "app.tsx demonstrates stateful task filtering, input submission, and checkboxes.",
     starter_todo_sources, sizeof(starter_todo_sources) / sizeof(starter_todo_sources[0]), true},
    {"workbench", "app.tsx and components/QueueGuide.tsx compose a responsive queue and guide.",
     starter_workbench_sources, sizeof(starter_workbench_sources) / sizeof(starter_workbench_sources[0]), true},
    {"settings", "ui/Settings.tsx composes editable fields, a live preview and a persistent save action.",
     starter_settings_sources, sizeof(starter_settings_sources) / sizeof(starter_settings_sources[0]), true},
    {"folio", "Responsive reading library with editable product components, commands and undo.",
     starter_folio_sources, sizeof(starter_folio_sources) / sizeof(starter_folio_sources[0]), true},
};

const StarterTemplateSpec* find_starter_template(const char* name) noexcept {
    if (!name || !name[0]) return &kStarterTemplates[0];
    for (const auto& t : kStarterTemplates) {
        if (str_ieq(t.name, name)) return &t;
    }
    return nullptr;
}

int cmd_init(const char* dir_arg, bool force, const char* template_name = "palette") noexcept {
    const StarterTemplateSpec* tpl = find_starter_template(template_name);
    if (!tpl) {
        std::fprintf(stderr,
                     "inlay-dev init: unknown template '%s' (choose palette, counter, todo, workbench, settings, or folio)\n",
                     template_name ? template_name : "");
        return 1;
    }

    char root[kPathCap] = {};
    if (!normalize_dir_path(dir_arg ? dir_arg : ".", root, sizeof(root))) {
        std::fprintf(stderr, "inlay-dev init: invalid directory path\n");
        return 1;
    }

    char app_path[kPathCap], tsconfig_path[kPathCap], test_path[kPathCap];
    if (!join_path(root, "app.tsx", app_path, sizeof(app_path)) ||
        !join_path(root, "tsconfig.json", tsconfig_path, sizeof(tsconfig_path)) ||
        !join_path(root, "app.test.js", test_path, sizeof(test_path)) || !SDL_CreateDirectory(root)) {
        std::fprintf(stderr, "inlay-dev init: cannot create project in '%s'\n", root);
        return 1;
    }

    const bool skipped_app = path_exists_file(app_path) && !force;
    if (!skipped_app) {
        // Check all destinations before writing any source in an existing directory.
        for (size_t i = 0; i < tpl->count; ++i) {
            char path[kPathCap];
            if (!join_path(root, tpl->assets[i].file, path, sizeof(path))) return 1;
            if (!force && path_exists_file(path)) {
                std::fprintf(stderr, "inlay-dev init: '%s' exists. Use a new directory or --force.\n", path);
                return 1;
            }
        }
        for (size_t i = 0; i < tpl->count; ++i) {
            char path[kPathCap], parent[kPathCap];
            if (!join_path(root, tpl->assets[i].file, path, sizeof(path))) return 1;
            path_parent_dir(path, parent, sizeof(parent));
            if ((parent[0] && !SDL_CreateDirectory(parent)) ||
                !save_file_if_changed(path, tpl->assets[i].source, std::strlen(tpl->assets[i].source))) {
                std::fprintf(stderr, "inlay-dev init: could not write '%s' in '%s'\n", tpl->assets[i].file, root);
                return 1;
            }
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
        std::printf("Initialized Inlay TSX project (%s) in %s\n", tpl->name, root);
        std::printf("  %s\n", tpl->summary);
        std::printf("  Preview: inlay-dev run \"%s\"\n", root);
        if (tpl->has_test) std::printf("  Test:    inlay-dev test \"%s\"\n", test_path);
        std::printf("  Check:   inlay-dev check \"%s\" (requires Node.js and TypeScript)\n", root);
    }
    return 0;
}

bool resolve_project_entry(const char*, bool, ProjectWatcher*, char*, size_t, bool*) noexcept;

int cmd_types(const char* target_arg) noexcept {
    ProjectWatcher project{};
    bool disk = false;
    char display[kPathCap];
    if (!resolve_project_entry(target_arg, false, &project, display, sizeof(display), &disk) || !disk) return 1;
    const char* root = project.project_root;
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
        if (!SDL_SaveFile(tsconfig_path, kTsConfigJson, sizeof(kTsConfigJson) - 1u)) return 1;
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
    if (root_name[0] && std::strcmp(root_name, ".") != 0 && std::strcmp(root_name, "/") != 0 &&
        std::strlen(root_name) + 3u + std::strlen(entry_name) < out_display_cap) {
        SDL_snprintf(out_display, out_display_cap, "%s / %s", root_name, entry_name);
    } else {
        SDL_utf8strlcpy(out_display, entry_name, out_display_cap);
    }

    *out_watch_disk = true;
    return true;
}

int cmd_check(const char* target, bool design, bool fix, bool quiet = false) noexcept {
    ProjectWatcher project{};
    bool disk = false;
    char display[kPathCap];
    if (!resolve_project_entry(target, false, &project, display, sizeof(display), &disk) || !disk) return 2;

    ByteBuf types{};
    if (!default_declarations(&types) || !byte_buf_append(&types, "\0", 1u) ||
        !byte_buf_lit(&types, inlay_test_declarations)) {
        byte_buf_free(&types);
        return 2;
    }
    const char* args[] = {"node", "-e", inlay_check_program, "--", project.project_root,
                          project.entry_abs_path, kTsConfigJson, fix ? "fix" : design ? "design" : "check", nullptr};
    const auto props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<char**>(args));
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_Process* proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!proc) {
        std::fprintf(stderr, "inlay-dev check: Node.js must be on PATH: %s\n", SDL_GetError());
        byte_buf_free(&types);
        return 2;
    }
    SDL_IOStream* input = SDL_GetProcessInput(proc);
    size_t written = 0;
    while (input && written < types.len) {
        const size_t n = SDL_WriteIO(input, types.data + written, types.len - written);
        written += n;
        if (n) continue;
        if (SDL_GetIOStatus(input) != SDL_IO_STATUS_NOT_READY) break;
        SDL_Delay(1);
    }
    if (input) SDL_CloseIO(input);
    const bool supplied = written == types.len;
    byte_buf_free(&types);
    int status = 2;
    size_t bytes = 0;
    auto* result = static_cast<char*>(SDL_ReadProcess(proc, &bytes, &status));
    SDL_DestroyProcess(proc);
    if (status != 0 || !supplied || !result || !bytes || result[bytes - 1] != '\0') {
        SDL_free(result);
        return status != 0 ? status : 2;
    }
    const char* end = result + bytes;
    const char* p = result + std::strlen(result) + 1;
    while (p < end) {
        const char* location = p;
        p += std::strlen(p) + 1;
        if (p == end) { status = 2; break; }
        const size_t len = std::strlen(p);
        if (design && *p == '\x02') {
            status = 1;
        } else if (design && *p == '\x01') {
            const char* fg = std::strchr(p + 1, '\x1f');
            const char* bg = fg ? std::strchr(fg + 1, '\x1f') : nullptr;
            if (!bg) { status = 2; break; }
            for (bool dark : {false, true}) {
                const auto c = inlay_design_contrast(p + 1, size_t(fg - p - 1), fg + 1, size_t(bg - fg - 1),
                                                     bg + 1, std::strlen(bg + 1), dark);
                if (SDL_getenv("INLAY_CONTRAST_REPORT"))
                    std::fprintf(stderr, "%s: %s %.3f:1 min %.1f %.*s %.*s %s\n", location, dark ? "dark" : "light",
                        double(c.ratio), double(c.minimum), int(fg - p - 1), p + 1, int(bg - fg - 1), fg + 1, bg + 1);
                if (!(c.minimum > 0 && c.ratio > 0)) {
                    std::fprintf(stderr,"%s: unchecked contrast: unresolved native paint (%s)\n",location,dark?"dark":"light");
                    continue;
                }
                if (c.ratio >= c.minimum) continue;
                std::fprintf(stderr, "%s: error INLAY105: %s text contrast %.2f:1 below %.1f:1; use text-fg on bg-surface, "
                             "text-on-accent on bg-accent or a matching wash/ink pair\n",
                             location, dark ? "dark" : "light", c.ratio, c.minimum);
                status = 1;
            }
        } else if (!inlay_utility_supported(p, len)) {
            std::fprintf(stderr, "%s: error INLAY001: unknown or unsupported utility '%s'\n", location, p);
            status = 1;
        }
        p += len + 1;
    }
    if (status == 0 && !fix && !quiet) std::printf("inlay-dev check: OK (TypeScript %s%s)\n", result, design ? ", design" : "");
    SDL_free(result);
    return status;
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
    bool assets_only;
    bool release;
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
    ByteBuf compiled_records;
    bool compiled_dirty;
    bool compile_failed;
    bool release;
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

bool add_bundle_file(BundleFiles& files, const char* name, uint32_t kind, const SDL_PathInfo& info) noexcept {
    const bool is_mod = (kind == inlay_bundle::RecordModule);
    const uint32_t max_sz = is_mod
        ? inlay_bundle::max_source_bytes : inlay_bundle::max_asset_bytes;
    const bool size_ok = is_mod ? (info.size <= max_sz) : (info.size > 0 && info.size <= max_sz);
    if (!size_ok) {
        std::fprintf(stderr, "inlay-dev: '%s' is %llu bytes; expected %u to %u bytes\n",
                     name, static_cast<unsigned long long>(info.size), is_mod ? 0u : 1u, max_sz);
        return false;
    }
    const bool count_ok = files.count < inlay_bundle::max_records &&
                  (!is_mod || files.module_count < inlay_bundle::max_modules);
    bool ok = valid_bundle_record_name(name) && count_ok;
    if (ok && files.count == files.cap) {
        const uint32_t next = files.cap ? files.cap * 2u : 8u;
        auto* grown = static_cast<BundleSource*>(SDL_realloc(files.sources, size_t(next) * sizeof(BundleSource)));
        ok = grown != nullptr;
        if (grown) {
            files.sources = grown;
            files.cap = next;
        }
    }
    if (ok) {
        auto& record = files.sources[files.count++];
        if (is_mod) ++files.module_count;
        copy_cstr(record.name, sizeof(record.name), name);
        record.size = info.size;
        record.modified = info.modify_time;
        record.kind = kind;
    }
    return ok;
}

SDL_EnumerationResult SDLCALL scan_bundle_file(void* userdata, const char* dirname, const char* fname) {
    auto* scan = static_cast<BundleScan*>(userdata);
    if (scan->files->release && !*scan->prefix && !std::strcmp(fname, "inlay.json")) return SDL_ENUM_CONTINUE;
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
        if (kind == inlay_bundle::RecordModule && files.assets_only) return SDL_ENUM_CONTINUE;
        scan->ok = (!scan->prefix[0] ? copy_cstr(name, sizeof(name), fname) :
                    join_path(scan->prefix, fname, name, sizeof(name))) && add_bundle_file(files, name, kind, info);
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

bool append_record(ByteBuf* out, uint32_t kind, const char* name, EtchStr data) noexcept {
    const uint32_t name_len = static_cast<uint32_t>(std::strlen(name));
    return out->len + inlay_bundle::record_bytes + name_len + data.length <= inlay_bundle::max_bundle_bytes &&
           bundle_u32(out, name_len) && bundle_u32(out, data.length) && bundle_u32(out, kind) &&
           byte_buf_append(out, name, name_len) && byte_buf_append(out, data.chars, data.length);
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

    ok = ok && append_record(out, item.kind, item.name, {js ? js : raw, bytes, false});
    SDL_free(js);
    SDL_free(raw);
    SDL_PathInfo after = {};
    return ok && SDL_GetPathInfo(path, &after) && after.modify_time == item.modified && after.size == item.size;
}

bool pack_bundle_files(BundleProject* project, BundleFiles files) noexcept {
    if (files.count > 1) std::qsort(files.sources, files.count, sizeof(BundleSource), compare_bundle_source);
    if (project->revision && !project->compiled_dirty && same_bundle_files(project->files, files)) {
        SDL_free(files.sources);
        return true;
    }

    uint32_t entry = 0u;
    while (!files.assets_only && entry < files.count &&
           std::strcmp(project->entry, files.sources[entry].name) != 0)
        ++entry;
    ByteBuf packed = {};
    const char zero_digest[inlay_bundle::digest_bytes] = {};
    const uint32_t records = files.count + (files.assets_only ? 2u : 0u);
    bool ok =
        records <= inlay_bundle::max_records &&
        (files.assets_only ||
         (entry < files.count && files.sources[entry].kind == inlay_bundle::RecordModule)) &&
        byte_buf_append(&packed, inlay_bundle::magic, 4u) && bundle_u32(&packed, inlay_bundle::version) &&
        bundle_u32(&packed, (project->transpile || files.assets_only) ? inlay_bundle::pretranspiled : 0u) &&
        bundle_u32(&packed, records) && bundle_u32(&packed, entry) &&
        byte_buf_append(&packed, zero_digest, sizeof(zero_digest));
    if (ok && files.assets_only)
        ok = byte_buf_append(&packed, project->compiled_records.data, project->compiled_records.len);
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
    project->compiled_dirty = false;
    ++project->revision;
    return true;
}

bool collect_release_files(BundleProject*, BundleFiles&) noexcept;

bool update_bundle(BundleProject* project, bool release_graph = false) noexcept {
    BundleFiles files = {};
    files.assets_only = project->path.bundler != nullptr;
    files.release = project->release;
    if (files.assets_only) {
        EtchStr code = {}, map = {};
        const int status = dev_bundler_output(project->path.bundler, project->revision == 0, code, map);
        if (status != 0) project->compile_failed = status < 0;
        if (project->compile_failed) {
            if (status < 0) std::fprintf(stderr, "inlay-dev bundle: %s\n", SDL_GetError());
            return false;
        }
        if (status == 1) {
            ByteBuf records = {};
            if (!append_record(&records, inlay_bundle::RecordModule, project->entry, code) ||
                !append_record(&records, inlay_bundle::RecordSourceMap, "entry.js.map",
                               {map.chars, map.length + 1u, false})) {
                byte_buf_free(&records);
                project->compile_failed = true;
                return false;
            }
            byte_buf_free(&project->compiled_records);
            project->compiled_records = records;
            project->compiled_dirty = true;
        }
    }
    if (!(release_graph ? collect_release_files(project, files) :
                          scan_bundle_dir(&files, project->path.project_root, "", 0u)) ||
        (!files.assets_only && files.count == 0u)) {
        SDL_free(files.sources);
        return false;
    }
    return pack_bundle_files(project, files);
}

bool init_bundle_project(BundleProject* project, const char* arg, bool transpile, bool watch = false,
                         const char* release_permissions = nullptr) noexcept {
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
    project->release = release_permissions != nullptr;
    return is_script_module_name(entry) && !str_ends_with_ci(entry, ".json") &&
           copy_cstr(project->entry, sizeof(project->entry), entry) &&
           select_bundler(project->path, false, watch, release_permissions);
}

void free_bundle_project(BundleProject* project) noexcept {
    watcher_free(&project->path);
    byte_buf_free(&project->compiled_records);
    SDL_free(project->files.sources);
    byte_buf_free(&project->packed);
}

struct ReleaseCollection {
    const char* root;
    BundleFiles& files;
};

bool release_path(const ReleaseCollection& in, const char* name, char (&path)[kPathCap], SDL_PathInfo& info) noexcept {
    if (!valid_bundle_record_name(name) || !join_path(in.root, name, path, sizeof(path))) return false;
    // Never resolve a project-relative record through a symlink/junction.
    for (char* end = path + std::strlen(path) - std::strlen(name);; ++end) {
        if (*end && *end != '/') continue;
        const char ch = *end;
        *end = '\0';
        const bool link = is_link(path);
        *end = ch;
        if (link) return false;
        if (!ch) break;
    }
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}

bool collect_release_files(BundleProject* project, BundleFiles& files) noexcept {
    ReleaseCollection in{project->path.project_root, files};
    const InlayReleaseInputs hooks{
        &in,
        [](void* p, const char* name) {
            char path[kPathCap]; SDL_PathInfo info{};
            return release_path(*static_cast<ReleaseCollection*>(p), name, path, info);
        },
        [](void* p, const char* name, char** data, size_t* size) {
            char path[kPathCap]; SDL_PathInfo info{};
            if (!release_path(*static_cast<ReleaseCollection*>(p), name, path, info) || info.size > inlay_bundle::max_source_bytes) return false;
            *data = static_cast<char*>(SDL_LoadFile(path, size));
            if (!*data || *size != info.size) { SDL_free(*data); *data = nullptr; return false; }
            return true;
        },
        [](void* p, const char* name) -> uint32_t {
            auto& input = *static_cast<ReleaseCollection*>(p);
            if (!SDL_strcasecmp(name, "inlay.json") || !SDL_strcasecmp(name, "inlay.release.json")) {
                std::fprintf(stderr, "inlay-dev: project configuration is not a release resource: %s\n", name);
                return UINT32_MAX;
            }
            for (uint32_t i = 0; i < input.files.count; ++i)
                if (!std::strcmp(input.files.sources[i].name,name)) return input.files.sources[i].kind;
            // Videos are explicit release resources. Do not collect every MP4 during a dev-server scan.
            const uint32_t kind = str_ends_with_ci(name, ".mp4") ? inlay_bundle::RecordVideo
                                                                 : classify_bundle_file_kind(name);
            if (input.files.assets_only && kind == inlay_bundle::RecordModule) {
                std::fprintf(stderr, "inlay-dev: import %s from the Rolldown entry; only runtime assets belong in its release manifest\n", name);
                return UINT32_MAX;
            }
            char path[kPathCap]; SDL_PathInfo info{};
            return kind != UINT32_MAX && release_path(input,name,path,info) && add_bundle_file(input.files,name,kind,info) ? kind : UINT32_MAX;
        }
    };
    return inlay_collect_release(files.assets_only ? nullptr : project->entry, hooks);
}

bool write_bundle(const char* entry, const char* output, bool transpile,
                  const char* release_permissions = nullptr) noexcept {
    BundleProject project = {};
    const bool ok = init_bundle_project(&project, entry, transpile, false, release_permissions) && update_bundle(&project, true) &&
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
    if (!init_bundle_project(&project, entry, transpile, true)) return 1;
#if defined(_WIN32)
    WSADATA sockets = {};
    if (WSAStartup(MAKEWORD(2, 2), &sockets) != 0) {
        free_bundle_project(&project);
        return 1;
    }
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

void draw_dev_tools(DevHost* host, bool inspector, bool picking, float available) noexcept {
    using namespace etch;
    if (available < 192.f) return; // Leave room to drag; shortcuts remain active.
    const bool compact = available < 600.f;
    const auto stats = inlay_surface_stats(host->surface);
    const Theme& t = theme(host->ctx);
    const auto action = [&](const char* name, const char* icon_name, Str label, Str hint, bool active = false) {
        const uint32_t target = id(name);
        const auto icon_id = etch_builtin_icon(inlay::to_c_context(host->ctx), etch_str_cstr(icon_name));
        const bool clicked = button({.id=target, .label=compact ? Str{} : label, .icon_id=icon_id,
            .variant=active ? ButtonVariant::Primary : ButtonVariant::Ghost,
            .height=Sizing::fixed(26.f), .padding=Padding::xy(7.f, 0), .font_size_px=12.f});
        if (compact) set_a11y_override({.element_id=target, .label=label, .has_label=true});
        set_tooltip(target, hint);
        return clicked;
    };
    if (!compact || (stats.has_error && available >= 300.f)) {
        char status[80] = {};
        if (stats.has_error) copy_cstr(status, sizeof(status), "HMR error");
        else if (host->watch_disk) std::snprintf(status, sizeof(status), "%u modules  ·  HMR %.2f ms",
                host->watcher.module_count + 1u, host->last_reload_ms);
        else copy_cstr(status, sizeof(status), "Ready");
        text(str_cstr(status), {.color=stats.has_error ? t.danger : t.text_muted, .font_size_px=11.f, .wrap=false});
    }
    if (action("dev-btn-reload", "refresh-cw", "Reload", "Reload project (F5)")) host->force_reload_requested = true;
    if (action("dev-btn-theme", host->light_mode ? "moon" : "sun", host->light_mode ? "Dark" : "Light",
               "Switch theme (Ctrl+Shift+L)")) apply_host_theme(host, !host->light_mode);
    if (action("dev-btn-pick", "crosshair", "Pick", "Pick element (Ctrl+Shift+C)", picking)) {
        if (!picking && !inspector) inlay_surface_set_inspector_open(host->surface, true);
        inlay_surface_set_inspector_pick_mode(host->surface, !picking);
    }
    if (action("dev-btn-inspector", "panel-right", "Inspector", "Toggle inspector (F12)", inspector))
        inlay_surface_set_inspector_open(host->surface, !inspector);
}

void build_dev_frame(DevHost* host) noexcept {
    using namespace etch;
    const Theme& t = theme(host->ctx);
    const bool insp_open = inlay_surface_inspector_open(host->surface);
    const bool pick_active = inlay_surface_inspector_pick_mode(host->surface);
    const float width = inlay_chrome::viewport_width(inlay::to_c_context(host->ctx), host->window, host->viewport_w);
    const float panel = SDL_min(width, 352.f);
    // On small screens float the drawer over the app instead of crushing it.
    const float reserve = insp_open && width - panel >= 320.f ? panel : 0.f;
    begin_box({.axis=Axis::Col, .width=Sizing::grow(), .height=Sizing::grow(), .background=t.bg_canvas});
    const char* title = host->display_label[0] ? host->display_label : "inlay-dev";
    if (host->borderless && !is_window_fullscreen(host->ctx, host->window)) {
        const auto bg = t.bg_surface;
        if (inlay_chrome::begin(host->window, title, {bg.r, bg.g, bg.b, bg.a})) {
            if (host->show_toolbar) draw_dev_tools(host, insp_open, pick_active, width - 146.f);
            inlay_chrome::end(host->window);
        }
    } else if (host->show_toolbar) {
        begin_box({.width=Sizing::grow(), .height=Sizing::fixed(32.f), .padding=Padding::xy(10.f, 0),
                   .gap=8.f, .align_y=AlignY::Center, .background=t.bg_chrome});
        begin_box({.width=Sizing::grow(), .shrink_width=true});
        text(str_cstr(title), {.font_size_px=12.f, .font_id=kFontMedium, .wrap=false, .ellipsis=true});
        end_box();
        draw_dev_tools(host, insp_open, pick_active, width);
        end_box();
    }
    begin_box({.axis=Axis::Col, .width=Sizing::grow(), .height=Sizing::grow(),
               .padding={.right=reserve}, .shrink_height=true});

    if (host->image_loader && inlay_image_loader_poll(host->image_loader, 4u) > 0u) {
        etch::request_redraw(host->ctx);
    }
    if (host->surface) {
        InlaySurfaceViewDesc vd = inlay_surface_view_desc_default();
        vd.id = id("inlay-dev-surface");
        vd.width_px = width - reserve;
        vd.height_px = 0.0f;
        inlay_surface_view(host->surface, &vd);
    }

    inlay_surface_inspector_overlay(host->surface, panel);
    end_box();
    end_box();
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
void dev_set_local_media(InlaySurface* surface, const char* root, SDL_GPUDevice* gpu = nullptr);

struct HostOptions {
    const char* target_arg;
    const char* headless_png;
    const char* record_session;
    const char* replay_session;
    bool record_text;
    const char* gpu_driver;
    uint32_t width;
    uint32_t height;
    float dpi = 1.f;
    bool light_mode;
    bool chromeless;
    inlay_chrome::Mode frame_mode;
    bool inspect;
    bool demo;
    bool no_types;
};

bool init_host(DevHost* host, const HostOptions& opts) noexcept {
    *host = {};
    host->headless = opts.headless_png || opts.replay_session;
    host->light_mode = opts.light_mode;
    host->show_toolbar = !opts.chromeless;
    host->borderless = inlay_chrome::enabled(opts.frame_mode, host->headless);
    host->start_inspect = opts.inspect;
    host->sync_types = !opts.no_types;
    host->viewport_w = opts.width ? opts.width : 1280u;
    host->viewport_h = opts.height ? opts.height : 800u;
    if (host->headless) {
        host->viewport_w = uint32_t(float(host->viewport_w) * opts.dpi + .5f);
        host->viewport_h = uint32_t(float(host->viewport_h) * opts.dpi + .5f);
    }

    if (!resolve_project_entry(opts.target_arg, opts.demo, &host->watcher,
                               host->display_label, sizeof(host->display_label),
                               &host->watch_disk)) {
        return false;
    }

    if (!inlay_select_cli_renderer(opts.gpu_driver)) return false;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "inlay-dev: SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    // Rolldown can build while the desktop host creates its window and GPU device.
    // Apply the result only after the surface, policies and bindings are ready.
    if (host->watch_disk && !select_bundler(host->watcher, false, !host->headless)) {
        std::fprintf(stderr, "inlay-dev: %s\n", SDL_GetError());
        return false;
    }

    if (!host->headless) {
        char title[224] = {};
        std::snprintf(title, sizeof(title), "inlay-dev — %s", host->display_label);
        host->window = etch_create_desktop_window(title, float(host->viewport_w), float(host->viewport_h),
                                                  inlay_chrome::flags(host->borderless));
        if (!host->window) {
            std::fprintf(stderr, "inlay-dev: desktop window creation failed: %s\n", SDL_GetError());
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
        return false;
    }

    if (host->borderless) inlay_chrome::install(host->window);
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

#if defined(INLAY_ENABLE_NET)
    if (host->watch_disk && !load_net_permissions(host->surface,host->watcher.project_root)) return false;
#endif
    bind_default_host_surface_api(host->surface, host->doc, host->editor_buf, host);
    inlay_surface_set_console_callback(host->surface, on_surface_console, host);
    inlay_surface_set_image_resolver(host->surface, dev_image_resolver, host);
    dev_set_local_media(host->surface, host->watcher.project_root, host->ctx ? etch::gpu_device(host->ctx) : nullptr);

    // Wire localStorage: disk-backed for interactive local projects, in-memory for --demo / --headless.
    if (host->watch_disk && !host->headless && !opts.record_session) {
        if (!disk_storage_load(&host->storage, host->watcher.project_root)) {
            std::fprintf(stderr, "inlay-dev: localStorage is read-only. Check or repair %s/.inlay/storage.json and restart.\n",
                         host->watcher.project_root);
        }
        inlay_surface_set_storage_hooks_ex(host->surface, storage_hook_get, storage_hook_set,
                                           storage_hook_remove, storage_hook_keys, &host->storage);
    }

    // Automatic .d.ts sync on disk project launch (unless --no-types).
    if (host->watch_disk && host->sync_types) {
        uint32_t dts_bytes = 0u;
        (void)generate_dts_standalone(host->watcher.project_root, &dts_bytes, nullptr, 0u);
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

void dev_set_local_media(InlaySurface* surface, const char* root, SDL_GPUDevice* gpu) {
    InlayVideoPolicy policy = {};
    policy.struct_size = sizeof(policy);
    policy.asset_root = root;
    policy.read = [](EtchStr src, const char* dir, const void** bytes, size_t* size, void*) -> bool {
        uint8_t* owned = nullptr;
        const bool ok = dev_read_safe_image_bytes(dir, src, &owned, size);
        *bytes = owned;
        return ok;
    };
    policy.release = [](const void* bytes, void*) { SDL_free(const_cast<void*>(bytes)); };
#if defined(_WIN32)
    const bool has_d3d12_import =
        gpu && SDL_GetPointerProperty(SDL_GetGPUDeviceProperties(gpu), "Etch.video.d3d12.device", nullptr) != nullptr;
    policy.transfer = has_d3d12_import ? ETCH_VIDEO_GPU_IMPORT : ETCH_VIDEO_CPU_UPLOAD;
#else
    (void)gpu;
    // The standalone CLI supplies no platform texture importer. Request the explicit CPU bridge.
    policy.transfer = ETCH_VIDEO_CPU_UPLOAD;
#endif
    inlay_surface_set_video_policy(surface, &policy);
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

#include "inlay_dev_journal.h"

int run_host(const HostOptions& opts) noexcept {
    DevHost host = {};
    if (!init_host(&host, opts)) {
        shutdown_host(&host);
        return 1;
    }

    if (opts.replay_session) {
        const int code=journal_play(host,opts.replay_session,opts.headless_png);
        shutdown_host(&host);return code;
    }
    DevJournal journal{};
    if (opts.record_session) {
        SDL_PathInfo info{};
        if (SDL_GetPathInfo(opts.record_session, &info) || !(journal.file=SDL_IOFromFile(opts.record_session,"wb"))) {
            std::fprintf(stderr,"inlay-dev: recording requires a new writable path\n");shutdown_host(&host);return 2;
        }
        journal.text=opts.record_text;
        journal_write(journal,"INLAY1\n",7);
        etch::set_trace_enabled(host.ctx,true);
        etch::set_trace_cause_sink(host.ctx,journal_cause,&journal);
    }
    if (host.headless) {
        for (uint32_t frame = 0u; frame < 60u; ++frame) {
            journal_begin(journal,host,1.f/60.f,opts.dpi);
            etch::begin_frame(host.ctx, {
                .viewport_w = host.viewport_w,
                .viewport_h = host.viewport_h,
                .dpi_scale = opts.dpi,
                .dt_seconds = 1.0f / 60.0f,
            });
            build_dev_frame(&host);
            etch::end_frame(host.ctx);
            journal_end(journal,host,true);
            if (journal.file && (journal.failed || inlay_surface_stats(host.surface).has_error)) break;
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
        const bool ok = journal_close(journal) && png_ok && !sstats.has_error && fstats.draw_call_count > 0u;
        std::printf("inlay-dev headless: %s (%ux%u, nodes=%u, dc=%u) -> %s\n",
                    ok ? "PASS" : "FAIL", host.viewport_w, host.viewport_h,
                    sstats.node_count, fstats.draw_call_count, opts.headless_png);
        shutdown_host(&host);
        return ok ? 0 : 1;
    }

    // Interactive desktop HMR host loop (0% GPU/JS idle, 100ms unfocused disk watch).
    bool running = true;
    bool first_frame = true;
    uint64_t last_frame_counter = SDL_GetPerformanceCounter();
    const double perf_freq = double(SDL_GetPerformanceFrequency());

    while (running) {
        const uint64_t watch_interval = host.watcher.bundler ? 16u : kWatchIntervalMs;
        int32_t wait_ms = host.watch_disk ? static_cast<int32_t>(watch_interval) : -1;
        const int32_t next_timer = inlay_surface_next_timer_ms(host.surface);
        if (next_timer >= 0 && (wait_ms < 0 || next_timer < wait_ms)) {
            wait_ms = next_timer;
        }

        SDL_Event ev = {};
        if (!first_frame && etch::wait_events(host.ctx, &ev, wait_ms)) {
            do {
                if (!handle_host_sdl_event(&host, ev, &running)) {
                    journal_event(journal,host,ev);
                    etch::process_event(host.ctx, ev);
                }
            } while (SDL_PollEvent(&ev));
        }
        if (!running) break;

        const uint64_t now_ticks = SDL_GetTicks();
        if (host.watch_disk && (now_ticks - host.last_watch_ticks) >= watch_interval) {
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
            etch::trace_cause(host.ctx,etch::RedrawMedia);
            etch::request_redraw(host.ctx);
        }

        if (inlay_surface_next_timer_ms(host.surface) == 0) {
            etch::trace_cause(host.ctx,etch::RedrawTimer);
            etch::request_redraw(host.ctx);
        }

        if (!first_frame && !etch::needs_redraw(host.ctx)) {
            continue;
        }

        const uint64_t cur_counter = SDL_GetPerformanceCounter();
        double dt_d = double(cur_counter - last_frame_counter) / perf_freq;
        last_frame_counter = cur_counter;
        if (dt_d < (1.0 / 240.0)) dt_d = 1.0 / 240.0;
        if (dt_d > (1.0 / 15.0)) dt_d = 1.0 / 15.0;

        if (inlay_surface_inspector_open(host.surface)) etch::set_trace_enabled(host.ctx,true);
        journal_begin(journal,host,static_cast<float>(dt_d),1.f);
        etch::begin_window_frame(host.ctx, host.window, static_cast<float>(dt_d));
        build_dev_frame(&host);
        etch::end_window_frame(host.ctx);
        const auto result = first_frame && !SDL_ShowWindow(host.window)
            ? etch::WindowRenderResult::Failed
            : etch::render_window(host.ctx, etch::theme(host.ctx).bg_canvas);
        journal_end(journal,host,result != etch::WindowRenderResult::Failed);
        if (journal.file && (journal.failed || inlay_surface_stats(host.surface).has_error)) {
            const auto reason=inlay_surface_error(host.surface);
            std::fprintf(stderr,"inlay-dev: capture stopped at frame %u: %.*s\n", journal.frames,
                int(reason.length),reason.chars?reason.chars:"");
            journal_close(journal);shutdown_host(&host);return 1;
        }
        if (result == etch::WindowRenderResult::Failed) {
            journal_close(journal);
            std::fprintf(stderr, "inlay-dev: cannot present window: %s\n", SDL_GetError());
            shutdown_host(&host);
            return 1;
        }
        if (first_frame) {
            first_frame = false;
            etch::request_redraw(host.ctx);
        }
    }

    const bool saved=journal_close(journal);
    shutdown_host(&host);
    return saved ? 0 : 1;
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

bool test_disk_storage(const char* dir) noexcept {
    char root[kPathCap] = {};
    char name[64] = {};
    SDL_snprintf(name, sizeof(name), ".storage-test-%" SDL_PRIu64, SDL_GetPerformanceCounter());
    DiskStorage ds = {};
    char tmp[kPathCap] = {};
    if (!join_path(dir, name, root, sizeof(root)) || !inlay_private_io::missing(root) ||
        !disk_storage_load(&ds, root) || !join_path(ds.dir_path, "storage.json.incomplete", tmp, sizeof(tmp)) ||
        !SDL_CreateDirectory(tmp)) return false;

    constexpr char old[] = " {\"draft\":\"old\\ntext\", \"other\":\"\\u4e2d\"} \r\n";
    const EtchStr draft = ETCH_STR_LIT("draft");
    const EtchStr other = ETCH_STR_LIT("other");
    const EtchStr extra = ETCH_STR_LIT("extra");
    auto reads = [&](EtchStr key, const char* expected) {
        char value[32] = {};
        uint32_t len = 0u;
        return storage_hook_get(key, value, sizeof(value), &len, &ds) && len == std::strlen(expected) &&
               std::memcmp(value, expected, len) == 0;
    };
    auto unchanged = [&]() {
        return storage_hook_keys(nullptr, 0u, &ds) == 2u && reads(draft, "old\ntext") && reads(other, "\xe4\xb8\xad") &&
               !storage_hook_get(extra, nullptr, 0u, nullptr, &ds) && file_content_equals(ds.file_path, old, sizeof(old) - 1u);
    };
    bool ok = test_check(SDL_SaveFile(ds.file_path, old, sizeof(old) - 1u) && disk_storage_load(&ds, root) && unchanged(),
                         "load existing localStorage including escaped values");
    // A directory at the temporary path blocks file creation even with elevated privileges.
    ok &= test_check(!storage_hook_set(draft, ETCH_STR_LIT("new"), &ds) && unchanged(), "failed update keeps old draft");
    ok &= test_check(!storage_hook_set(extra, ETCH_STR_LIT("new"), &ds) && unchanged(), "failed insert leaves no key");
    ok &= test_check(!storage_hook_remove(draft, &ds) && unchanged(), "failed removal keeps both keys");
    ok &= test_check(SDL_RemovePath(tmp) && SDL_SaveFile(tmp, "partial", 7u),
                     "simulate an interrupted storage write before retry");
#if defined(_WIN32)
    // Deny replacement while still allowing a direct write to the original file.
    wchar_t path[kPathCap] = {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ds.file_path, -1, path, int(kPathCap));
    HANDLE held = n ? CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
    ok &= test_check(held != INVALID_HANDLE_VALUE && !storage_hook_set(draft, ETCH_STR_LIT("blocked"), &ds) && unchanged(),
                     "failed replacement preserves the open draft");
    if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
#endif
    ok &= test_check(storage_hook_set(draft, ETCH_STR_LIT("saved"), &ds) &&
                     storage_hook_set(extra, ETCH_STR_LIT(""), &ds) && storage_hook_remove(other, &ds),
                     "retry localStorage writes after disk recovery");
    disk_storage_free(&ds);
    ok &= test_check(disk_storage_load(&ds, root) && storage_hook_keys(nullptr, 0u, &ds) == 2u &&
                     reads(draft, "saved") && reads(extra, ""), "reopen saved localStorage after disk recovery");
    ok &= test_check(SDL_SaveFile(ds.file_path, "{", 1u) && !storage_hook_remove(draft, &ds) &&
                     reads(draft, "saved") && file_content_equals(ds.file_path, "{", 1u),
                     "refuse to overwrite a file truncated during editing");

    const char* bad_files[] = {"", "{\"draft\":\"partial\"", "{\"draft\":\"partial\",}", "{}garbage",
                               "{\"draft\":\"bad\nline\"}", "{\"draft\":\"\\ud800\"}", "{\"draft\":\"x\\u0000y\"}", "{\"draft\":\"\xff\"}",
                               "{\"draft\":\"ab\",\"draft\":\"cd\"}"};
    for (const char* bad : bad_files) {
        const size_t len = std::strlen(bad);
        ok &= test_check(SDL_SaveFile(ds.file_path, bad, len) && !disk_storage_load(&ds, root) &&
                         !storage_hook_set(draft, ETCH_STR_LIT("overwrite"), &ds) && !storage_hook_remove(draft, &ds) &&
                         reads(draft, "saved") && file_content_equals(ds.file_path, bad, len),
                         "invalid localStorage stays untouched and cannot replace a loaded draft");
    }
    ok &= test_check(SDL_RemovePath(ds.file_path) && disk_storage_load(&ds, root) &&
                     storage_hook_set(draft, ETCH_STR_LIT("first"), &ds) && storage_hook_remove(draft, &ds) &&
                     disk_storage_load(&ds, root) && storage_hook_keys(nullptr, 0u, &ds) == 0u,
                     "first save and removal of the last key leave a readable empty object");
    disk_storage_free(&ds);
    ok &= SDL_RemovePath(ds.file_path) && SDL_RemovePath(ds.dir_path) && SDL_RemovePath(root);
    return ok;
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
    char list_path[kPathCap] = {};
    char dts_path[kPathCap] = {};
    char tsconfig_path[kPathCap] = {};
    char out_png[kPathCap] = {};
    ok &= join_path(dir, "app.tsx", app_path, sizeof(app_path));
    ok &= join_path(dir, "ResultList.tsx", list_path, sizeof(list_path));
    ok &= join_path(dir, ".inlay/inlay-env.d.ts", dts_path, sizeof(dts_path));
    ok &= join_path(dir, "tsconfig.json", tsconfig_path, sizeof(tsconfig_path));
    ok &= join_path(dir, "headless_initial.png", out_png, sizeof(out_png));

    ok &= test_check(path_exists_file(app_path) && file_contains(app_path, "ResultList"),
                     "app.tsx exists and imports ResultList");
    ok &= test_check(path_exists_file(list_path) && file_contains(list_path, "ResultList"),
                     "ResultList.tsx exists with ResultList");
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

    if (!test_check(test_disk_storage(dir), "disk-backed localStorage recovery")) return 1;

    // 2. Boot headless engine on <dir>, verify multi-file ESM import & initial headless PNG.
    HostOptions opts = {};
    opts.target_arg = dir;
    opts.headless_png = out_png;
    opts.frame_mode = inlay_chrome::Mode::Borderless;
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
                     "local ESM watcher discovered ResultList.tsx");
    ok &= test_check(surface_nodes_contain_text(host.surface, "Apricot"),
                     "imported ResultList component rendered inside app.tsx");

    char bundle_path[kPathCap] = {};
    auto* bundled = inlay_surface_create(inlay::to_c_context(host.ctx), nullptr);
    ok &= test_check(join_path(dir, "app.inlaybundle", bundle_path, sizeof(bundle_path)) &&
                     write_bundle(dir, bundle_path, true) &&
                     inlay_surface_load_bundle_file(bundled, bundle_path) &&
                     surface_nodes_contain_text(bundled, "Apricot"),
                     "pack transpiled project and load it from disk");
    inlay_surface_destroy(bundled);

    etch::FrameDesc frame{.viewport_w = host.viewport_w, .viewport_h = host.viewport_h, .dt_seconds = 1.0f / 60.0f};
    auto step_frames = [&](uint32_t n) noexcept {
        for (uint32_t i = 0u; i < n; ++i) {
            etch::begin_frame(host.ctx, frame);
            build_dev_frame(&host);
            etch::end_frame(host.ctx);
        }
    };

    step_frames(12u);
    ok &= test_check(etch::evaluate_window_hit(host.ctx, {100, 18}) == etch::WindowHit::Caption &&
                     etch::evaluate_window_hit(host.ctx, {1, 100}) == etch::WindowHit::ResizeLeft,
                     "integrated title bar leaves drag and resize hit regions");
#if !defined(__APPLE__)
    ok &= test_check(etch::evaluate_window_hit(host.ctx, {float(host.viewport_w) - 69, 18}) == etch::WindowHit::Maximize &&
                     etch::evaluate_window_hit(host.ctx, {float(host.viewport_w) - 23, 18}) == etch::WindowHit::Client,
                     "caption controls remain outside the drag region");
#endif
    const bool png_ok = etch::render_headless_png(
        host.ctx, host.viewport_w, host.viewport_h,
        out_png, etch::theme(host.ctx).bg_canvas);
    const etch::FrameStats fstats = etch::frame_stats(host.ctx);
    SDL_PathInfo png_info = {};
    ok &= test_check(png_ok && fstats.draw_call_count > 0u &&
                     SDL_GetPathInfo(out_png, &png_info) && png_info.size > 0u,
                     "exported headless_initial.png with non-zero draw calls");

    // Exercise a real controlled input and change only its imported view on disk.
    auto click_control = [&](EtchA11yRole role, const char* label) noexcept {
        EtchContext* ctx = inlay::to_c_context(host.ctx);
        for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
            EtchA11yNode node{};
            if (!etch_get_a11y_node(i, &node, ctx, nullptr) || node.role != role ||
                node.label.length != std::strlen(label) || std::memcmp(node.label.chars, label, node.label.length)) continue;
            frame.pointer_pos = {node.bounds.x + node.bounds.w * 0.5f, node.bounds.y + node.bounds.h * 0.5f};
            step_frames(1u);
            frame.pointer_down = true;
            step_frames(1u);
            frame.pointer_down = false;
            step_frames(2u);
            return true;
        }
        return false;
    };
    ok &= test_check(click_control(ETCH_A11Y_TEXT_INPUT, "Filter colors"), "focus the generated filter input");
    SDL_Event typed{};
    typed.type = SDL_EVENT_TEXT_INPUT;
    typed.text.text = "mOsS";
    etch_process_event(inlay::to_c_context(host.ctx), &typed);
    step_frames(2u);
    ok &= test_check(surface_nodes_contain_text(host.surface, "Moss") && !surface_nodes_contain_text(host.surface, "Apricot"),
                     "typed query filters the live project before the edit");
    size_t list_len = 0;
    char* list = static_cast<char*>(SDL_LoadFile(list_path, &list_len));
    char* swatch = list ? std::strstr(list, "#779477") : nullptr;
    if (swatch) std::memcpy(swatch, "#738B71", 7);
    ok &= test_check(swatch && SDL_SaveFile(list_path, list, list_len), "edit Moss in the imported list");
    SDL_free(list);
    const bool reloaded_mod = poll_project_watcher(&host, false, true);
    const auto st = inlay_surface_stats(host.surface);
    ok &= test_check(reloaded_mod && !st.has_error && surface_nodes_contain_text(host.surface, "#738B71") &&
                     !surface_nodes_contain_text(host.surface, "Apricot"), "dependency HMR updates Moss, preserving the filter");

    size_t saved_app_len = 0u;
    auto* saved_app = static_cast<char*>(SDL_LoadFile(app_path, &saved_app_len));
    ok &= test_check(saved_app != nullptr && saved_app_len > 0u, "backup valid app.tsx");
    if (saved_app) {
        static constexpr char kBrokenApp[] =
            "import { ResultList } from './ResultList';\n"
            "export function render() { return <Col><ResultList query=\"moss\"></Broken>; }\n";
        ok &= test_check(SDL_SaveFile(app_path, kBrokenApp, sizeof(kBrokenApp) - 1u),
                         "write broken JSX to app.tsx");
        (void)poll_project_watcher(&host, false, true);
        const InlaySurfaceStats err_st = inlay_surface_stats(host.surface);
        ok &= test_check(err_st.has_error,
                         "broken JSX surfaces reload error flag");
        ok &= test_check(err_st.node_count > 0u && surface_nodes_contain_text(host.surface, "#738B71"),
                         "live UI tree stays intact during broken JSX reload error");
        step_frames(2u); // Verify rendering with error banner does not crash.

        // Restore valid app.tsx and verify clean recovery.
        ok &= test_check(SDL_SaveFile(app_path, saved_app, saved_app_len),
                         "restore valid app.tsx on disk");
        SDL_free(saved_app);

        (void)poll_project_watcher(&host, false, true);
        const InlaySurfaceStats rec_st = inlay_surface_stats(host.surface);
        ok &= test_check(!rec_st.has_error && rec_st.node_count > 0u &&
                         surface_nodes_contain_text(host.surface, "#738B71"),
                         "restored valid app.tsx recovers cleanly with #738B71 intact");
        step_frames(2u);
        ok &= test_check(!surface_nodes_contain_text(host.surface, "Apricot") &&
                         click_control(ETCH_A11Y_BUTTON, "Clear") && surface_nodes_contain_text(host.surface, "Apricot"),
                         "recovered view keeps the typed filter and still accepts Clear");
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

        ok &= test_check(file_contains(tsconfig_path, "\"resolveJsonModule\": true") &&
                         !file_contains(dts_path, "declare module \"*.json\""),
                         "TypeScript resolves JSON from disk without hiding missing imports");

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
            char manifest[kPathCap]{};
            if (!join_path(dir, "inlay.release.json", manifest, sizeof(manifest))) return 1;
            auto declare_asset = [&](const char* name) {
                char json[256]{};
                const int len = SDL_snprintf(json, sizeof(json), "[\"assets/%s\"]", name);
                return len > 0 && size_t(len) < sizeof(json) && SDL_SaveFile(manifest, json, size_t(len));
            };
            char empty_png[kPathCap] = {};
            char bad_bundle[kPathCap] = {};
            if (join_path(assets_dir, "empty.png", empty_png, sizeof(empty_png)) &&
                join_path(dir, "bad_empty.inlaybundle", bad_bundle, sizeof(bad_bundle))) {
                ok &= test_check(declare_asset("empty.png") && SDL_SaveFile(empty_png, "", 0u), "write 0-byte test PNG");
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
                if (declare_asset(long_name) && SDL_SaveFile(long_png, tiny, sizeof(tiny))) {
                    ok &= test_check(!write_bundle(dir, bad_bundle, true),
                                     "write_bundle rejects asset path exceeding inlay_bundle::max_name_bytes");
                    (void)SDL_RemovePath(long_png);
                }
                (void)SDL_RemovePath(bad_bundle);
            }
            (void)SDL_RemovePath(manifest);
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
        "  inlay-dev [run] [dir-or-entry.tsx] [options]  Launch live native HMR desktop host\n"
        "  inlay-dev init [dir] [--template palette|counter|todo|workbench|settings|folio] [--force]\n"
        "  inlay-dev check [dir-or-entry] [--design [--fix]]  Check types, utilities and optional design rules without running the app\n"
        "  inlay-dev package <dir> --target windows|macos|linux --out <dist> [--key <private-key>] [--app-id <id>] [--version <n>]\n"
        "  inlay-dev keygen <new-private-key-file>\n"
        "  inlay-dev sign <bundle> --key <private-key> --app-id <id> --version <number> --out <output> [--delta-from <signed-base>]\n"
        "  inlay-dev types [dir-or-entry]           Sync .inlay/inlay-env.d.ts & tsconfig.json\n"
        "  inlay-dev test <entry-or-dir> [--design [--fix]] [--matrix | --width px --height px --light|--dark] [--reduced-motion] [--trace] [--json] [--out-trace path] [--out-png path] [--renderer name]\n"
        "  inlay-dev --self-test <dir>              Run headless CLI/ESM/HMR self-test\n"
        "\n"
        "Options:\n"
        "  --demo                    Run built-in interactive playground\n"
        "  --light | --dark          Select initial color theme (default: dark)\n"
        "  --record-session <file>   Capture desktop inputs and frame checks to a new file (in-memory storage)\n"
        "  --record-text             Include non-password typing in capture; synthetic data only\n"
        "  --replay-session <file>   Check recorded inputs headlessly; optional --headless out.png\n"
        "  --inspect                 Open F12 Declarative Node Inspector at startup\n"
        "  --borderless              Use the integrated title bar (default for desktop windows)\n"
        "  --system-frame            Use the operating system's window frame\n"
        "  --chromeless              Hide dev tools at startup (toggle with F11)\n"
        "  --no-types                Skip automatic .inlay/inlay-env.d.ts sync on launch\n"
        "  --headless <out.png>      Render 12 frames headlessly and export PNG\n"
        "  --dpi <factor>            Headless display scale (e.g. 1.25); sizes stay logical\n"
        "  --width <px>              Initial window / headless width (default: 1280)\n"
        "  --height <px>             Initial window / headless height (default: 800)\n"
        "  --renderer <d3d12|vulkan> Select backend for this run, overriding driver environment variables\n"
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

int dev_check_test_design(const char* target, bool fix) noexcept {
    if (fix) {
        const int result = cmd_check(target, true, true, true);
        if (result != 0) return result;
    }
    return cmd_check(target, true, false, true);
}

int cmd_test(int argc, char** argv) noexcept;
int cmd_package(int argc, char** argv) noexcept;
int cmd_signed_bundle(int argc, char** argv) noexcept;

bool dev_write_release_bundle(const char* entry, const char* output, const char* permissions) noexcept {
    return write_bundle(entry, output, true, permissions);
}

bool dev_register_test_entry(InlaySurface* surface, const char* path) noexcept {
    ProjectWatcher watcher = {};
    char label[160] = {};
    bool disk = false;
    if (!resolve_project_entry(path, false, &watcher, label, sizeof(label), &disk) || !disk) return false;
    dev_set_local_media(surface, watcher.project_root);
#if defined(INLAY_ENABLE_NET)
    if (!load_net_permissions(surface, watcher.project_root)) { watcher_free(&watcher); return false; }
#endif
    if (!select_bundler(watcher, true, false)) return false;
    if (watcher.bundler) {
        const bool ok = dev_bundler_poll(watcher.bundler, surface, true) > 0;
        watcher_free(&watcher);
        return ok;
    }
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
    if (*pos >= json.length) return nullptr;
    InlayJsonScanner scan{json.chars, json.length, uint32_t(*pos)};
    const auto cap = json.length - scan.pos;
    char* text = static_cast<char*>(SDL_malloc(cap));
    uint32_t length = 0;
    bool truncated = false;
    if (!text || !scan.parse_string_buf(text, cap, &length, &truncated) || truncated ||
        std::memchr(text, 0, length) || !inlay_is_valid_utf8(text, length)) {
        SDL_free(text);
        return nullptr;
    }
    *pos = scan.pos;
    return text;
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
        if (std::strcmp(argv[1], "package") == 0) return cmd_package(argc, argv);
        if (std::strcmp(argv[1], "keygen") == 0 || std::strcmp(argv[1], "sign") == 0)
            return cmd_signed_bundle(argc, argv);
        if (std::strcmp(argv[1], "bundle") == 0) return cmd_mobile_bundle(argc, argv, false);
        if (std::strcmp(argv[1], "serve") == 0) return cmd_mobile_bundle(argc, argv, true);
        if (std::strcmp(argv[1], "init") == 0) {
            const char* dir = ".";
            const char* tpl = "palette";
            bool force = false;
            for (int i = 2; i < argc; ++i) {
                if (std::strcmp(argv[i], "--force") == 0 || std::strcmp(argv[i], "-f") == 0) {
                    force = true;
                } else if (std::strcmp(argv[i], "--template") == 0 || std::strcmp(argv[i], "-t") == 0) {
                    if (i + 1 >= argc) {
                        std::fprintf(stderr, "inlay-dev init: --template requires a name (palette|counter|todo|workbench|settings|folio)\n");
                        return 1;
                    }
                    tpl = argv[++i];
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
            return cmd_init(dir, force, tpl);
        }
        if (std::strcmp(argv[1], "types") == 0 || std::strcmp(argv[1], "check") == 0) {
            const bool checking = std::strcmp(argv[1], "check") == 0;
            bool design = false, fix = false;
            const char* target = nullptr;
            for (int i = 2; i < argc; ++i) {
                if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
                    print_usage();
                    return 0;
                } else if (checking && std::strcmp(argv[i], "--design") == 0) {
                    design = true;
                } else if (checking && std::strcmp(argv[i], "--fix") == 0) {
                    fix = true;
                } else if (argv[i][0] != '-' && !target) {
                    target = argv[i];
                } else {
                    std::fprintf(stderr, "inlay-dev %s: unexpected argument '%s'\n", argv[1], argv[i]);
                    return 1;
                }
            }
            if (!target) target = ".";
            if (!checking) return cmd_types(target);
            if (fix && !design) {
                std::fprintf(stderr, "inlay-dev check: --fix requires --design\n");
                return 2;
            }
            if (fix) {
                const int result = cmd_check(target, true, true);
                if (result != 0) return result;
            }
            return cmd_check(target, design, false);
        }
    }

    HostOptions opts = {};
    opts.width = 1280u;
    opts.height = 800u;
    const char* self_test_dir = nullptr;

    const int first_opt = (argc >= 2 && std::strcmp(argv[1], "run") == 0) ? 2 : 1;
    for (int i = first_opt; i < argc; ++i) {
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
        } else if (!std::strcmp(a,"--record-session") && i+1<argc) {
            opts.record_session=argv[++i];
        } else if (!std::strcmp(a,"--record-text")) {
            opts.record_text=true;
        } else if (!std::strcmp(a,"--replay-session") && i+1<argc) {
            opts.replay_session=argv[++i];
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
        } else if (std::strcmp(a, "--borderless") == 0) {
            opts.frame_mode = inlay_chrome::Mode::Borderless;
        } else if (std::strcmp(a, "--system-frame") == 0) {
            opts.frame_mode = inlay_chrome::Mode::System;
        } else if (std::strcmp(a, "--demo") == 0) {
            opts.demo = true;
        } else if (std::strcmp(a, "--no-types") == 0) {
            opts.no_types = true;
        } else if (std::strcmp(a, "--dpi") == 0) {
            char* end = nullptr;
            opts.dpi = ++i < argc ? std::strtof(argv[i], &end) : 0.f;
            if (!(opts.dpi >= 1.f && opts.dpi <= 4.f) || *end) {
                std::fprintf(stderr, "inlay-dev: --dpi requires a scale from 1 to 4\n");
                return 1;
            }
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
    if (!opts.headless_png && opts.dpi != 1.f) {
        std::fprintf(stderr, "inlay-dev: --dpi is only available with --headless\n");
        return 1;
    }
    if ((opts.record_session && opts.replay_session) || (opts.record_text && !opts.record_session)) {
        std::fprintf(stderr,"inlay-dev: select one session mode; --record-text requires --record-session\n");return 2;
    }
    if(opts.record_session || opts.replay_session){
        opts.no_types=true;opts.frame_mode=inlay_chrome::Mode::System;
    }
    return run_host(opts);
}
