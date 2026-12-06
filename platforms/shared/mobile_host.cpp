// Shared Android & Apple iOS SDL3 callback host for Etch + Inlay mobile apps.
// Uses pure C99 public ABIs (<etch/etch_c.h> and <inlay/inlay_c.h>) with zero STL containers.
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <etch/etch_c.h>
#include <inlay/inlay_c.h>
#include "inlay_mobile_demo.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__ANDROID__)
#include <jni.h>
#endif
#if !defined(NDEBUG)
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#endif

namespace {

constexpr uint32_t kMaxStorageEntries = 512u;
constexpr uint32_t kMaxStorageKeyBytes = 256u;
constexpr uint32_t kMaxStorageValBytes = 65536u;
constexpr size_t kMaxDevBundleBytes = 64u * 1024u * 1024u;

struct MobileStorageEntry {
    char* key;
    uint32_t key_len;
    char* val;
    uint32_t val_len;
};

struct MobileDiskStorage {
    char file_path[1024];
    MobileStorageEntry* entries;
    uint32_t count;
    uint32_t cap;
};

struct MobileHostApp {
    SDL_Window* window = nullptr;
    EtchContext* ctx = nullptr;
    InlaySurface* surface = nullptr;
    InlayImageLoader* image_loader = nullptr;
    MobileDiskStorage storage = {};
    uint64_t last_tick_ns = 0u;
    bool dark_theme = true;
};

// ============================================================================
// Disk-Backed localStorage Persistence (<SDL_GetPrefPath>/storage.json)
// ============================================================================

static void mobile_storage_free(MobileDiskStorage* st) noexcept {
    if (!st) return;
    for (uint32_t i = 0u; i < st->count; ++i) {
        SDL_free(st->entries[i].key);
        SDL_free(st->entries[i].val);
    }
    SDL_free(st->entries);
    st->entries = nullptr;
    st->count = 0u;
    st->cap = 0u;
}

static bool mobile_storage_upsert_mem(MobileDiskStorage* st, EtchStr key, EtchStr val) noexcept {
    if (!st || !key.chars || key.length == 0u || key.length > kMaxStorageKeyBytes ||
        val.length > kMaxStorageValBytes) {
        return false;
    }
    for (uint32_t i = 0u; i < st->count; ++i) {
        auto& e = st->entries[i];
        if (e.key_len == key.length && std::memcmp(e.key, key.chars, key.length) == 0) {
            char* nv = static_cast<char*>(SDL_malloc(size_t(val.length) + 1u));
            if (!nv) return false;
            if (val.length > 0u && val.chars) std::memcpy(nv, val.chars, val.length);
            nv[val.length] = '\0';
            SDL_free(e.val);
            e.val = nv;
            e.val_len = val.length;
            return true;
        }
    }
    if (st->count >= kMaxStorageEntries) return false;
    if (st->count == st->cap) {
        const uint32_t ncap = st->cap ? (st->cap * 2u) : 16u;
        auto* nb = static_cast<MobileStorageEntry*>(
            SDL_realloc(st->entries, size_t(ncap) * sizeof(MobileStorageEntry)));
        if (!nb) return false;
        st->entries = nb;
        st->cap = ncap;
    }
    char* nk = static_cast<char*>(SDL_malloc(size_t(key.length) + 1u));
    char* nv = static_cast<char*>(SDL_malloc(size_t(val.length) + 1u));
    if (!nk || !nv) {
        SDL_free(nk);
        SDL_free(nv);
        return false;
    }
    std::memcpy(nk, key.chars, key.length);
    nk[key.length] = '\0';
    if (val.length > 0u && val.chars) std::memcpy(nv, val.chars, val.length);
    nv[val.length] = '\0';
    st->entries[st->count++] = {nk, key.length, nv, val.length};
    return true;
}

static bool buf_append(char*& buf, size_t& len, size_t& cap, const char* data, size_t n) noexcept {
    if (n == 0u) return true;
    if (len + n + 1u > cap) {
        size_t ncap = cap ? cap : 512u;
        while (ncap < len + n + 1u) ncap *= 2u;
        char* nb = static_cast<char*>(SDL_realloc(buf, ncap));
        if (!nb) return false;
        buf = nb;
        cap = ncap;
    }
    std::memcpy(buf + len, data, n);
    len += n;
    buf[len] = '\0';
    return true;
}

static bool buf_append_json_str(char*& buf, size_t& len, size_t& cap, const char* s, uint32_t slen) noexcept {
    if (!buf_append(buf, len, cap, "\"", 1u)) return false;
    static constexpr char kHex[] = "0123456789abcdef";
    for (uint32_t i = 0u; i < slen; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        char esc[6] = {};
        size_t en = 0u;
        if (c == '"' || c == '\\') { esc[0] = '\\'; esc[1] = static_cast<char>(c); en = 2u; }
        else if (c == '\b') { esc[0] = '\\'; esc[1] = 'b'; en = 2u; }
        else if (c == '\f') { esc[0] = '\\'; esc[1] = 'f'; en = 2u; }
        else if (c == '\n') { esc[0] = '\\'; esc[1] = 'n'; en = 2u; }
        else if (c == '\r') { esc[0] = '\\'; esc[1] = 'r'; en = 2u; }
        else if (c == '\t') { esc[0] = '\\'; esc[1] = 't'; en = 2u; }
        else if (c < 0x20u) {
            esc[0] = '\\'; esc[1] = 'u'; esc[2] = '0'; esc[3] = '0';
            esc[4] = kHex[(c >> 4u) & 0xFu]; esc[5] = kHex[c & 0xFu];
            en = 6u;
        } else {
            esc[0] = static_cast<char>(c);
            en = 1u;
        }
        if (!buf_append(buf, len, cap, esc, en)) return false;
    }
    return buf_append(buf, len, cap, "\"", 1u);
}

static bool mobile_storage_save(const MobileDiskStorage* st) noexcept {
    if (!st || !st->file_path[0]) return false;
    char* out = nullptr;
    size_t len = 0u, cap = 0u;
    bool ok = buf_append(out, len, cap, "{", 1u);
    for (uint32_t i = 0u; ok && i < st->count; ++i) {
        if (i > 0u) ok = buf_append(out, len, cap, ",", 1u);
        ok = ok &&
             buf_append_json_str(out, len, cap, st->entries[i].key, st->entries[i].key_len) &&
             buf_append(out, len, cap, ":", 1u) &&
             buf_append_json_str(out, len, cap, st->entries[i].val, st->entries[i].val_len);
    }
    ok = ok && buf_append(out, len, cap, "}", 1u);
    if (ok) {
        char tmp[1056] = {};
        if (std::snprintf(tmp, sizeof(tmp), "%s.tmp", st->file_path) > 0 &&
            SDL_SaveFile(tmp, out, len)) {
            if (!SDL_RenamePath(tmp, st->file_path)) {
                (void)SDL_RemovePath(tmp);
                ok = SDL_SaveFile(st->file_path, out, len);
            }
        } else {
            ok = SDL_SaveFile(st->file_path, out, len);
        }
    }
    SDL_free(out);
    return ok;
}

static bool parse_json_str(const char* src, size_t slen, size_t& pos, char*& out, uint32_t& out_len) noexcept {
    out = nullptr;
    out_len = 0u;
    while (pos < slen && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
    if (pos >= slen || src[pos] != '"') return false;
    ++pos;
    char* buf = nullptr;
    size_t blen = 0u, bcap = 0u;
    while (pos < slen && src[pos] != '"') {
        char ch = src[pos++];
        if (ch == '\\') {
            if (pos >= slen) { SDL_free(buf); return false; }
            const char e = src[pos++];
            if (e == '"' || e == '\\' || e == '/') ch = e;
            else if (e == 'b') ch = '\b';
            else if (e == 'f') ch = '\f';
            else if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = '\t';
            else if (e == 'u' && pos + 4u <= slen) {
                uint32_t cp = 0u;
                for (int k = 0; k < 4; ++k) {
                    const char h = src[pos++];
                    cp <<= 4u;
                    if (h >= '0' && h <= '9') cp |= uint32_t(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= uint32_t(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= uint32_t(h - 'A' + 10);
                    else { SDL_free(buf); return false; }
                }
                char u8[4] = {};
                size_t u8n = 0u;
                if (cp < 0x80u) { u8[0] = char(cp); u8n = 1u; }
                else if (cp < 0x800u) { u8[0] = char(0xC0u | (cp >> 6u)); u8[1] = char(0x80u | (cp & 0x3Fu)); u8n = 2u; }
                else {
                    u8[0] = char(0xE0u | (cp >> 12u));
                    u8[1] = char(0x80u | ((cp >> 6u) & 0x3Fu));
                    u8[2] = char(0x80u | (cp & 0x3Fu));
                    u8n = 3u;
                }
                if (!buf_append(buf, blen, bcap, u8, u8n)) { SDL_free(buf); return false; }
                continue;
            } else {
                SDL_free(buf);
                return false;
            }
        }
        if (!buf_append(buf, blen, bcap, &ch, 1u)) { SDL_free(buf); return false; }
    }
    if (pos >= slen || src[pos] != '"') { SDL_free(buf); return false; }
    ++pos;
    if (!buf) {
        buf = static_cast<char*>(SDL_malloc(1u));
        if (!buf) return false;
        buf[0] = '\0';
    }
    out = buf;
    out_len = static_cast<uint32_t>(blen);
    return true;
}

static void mobile_storage_init(MobileDiskStorage* st) noexcept {
    if (!st) return;
    char* pref = SDL_GetPrefPath("org.inlay", "mobile");
    if (!pref) return;
    const int n = std::snprintf(st->file_path, sizeof(st->file_path), "%sstorage.json", pref);
    SDL_free(pref);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(st->file_path)) {
        st->file_path[0] = '\0';
        return;
    }
    size_t sz = 0u;
    char* raw = static_cast<char*>(SDL_LoadFile(st->file_path, &sz));
    if (!raw || sz == 0u) {
        SDL_free(raw);
        return;
    }
    size_t pos = 0u;
    while (pos < sz && (raw[pos] == ' ' || raw[pos] == '\t' || raw[pos] == '\r' || raw[pos] == '\n')) ++pos;
    if (pos < sz && raw[pos] == '{') {
        ++pos;
        while (pos < sz) {
            while (pos < sz && (raw[pos] == ' ' || raw[pos] == '\t' || raw[pos] == '\r' || raw[pos] == '\n' || raw[pos] == ',')) ++pos;
            if (pos >= sz || raw[pos] == '}') break;
            char* k = nullptr; uint32_t klen = 0u;
            if (!parse_json_str(raw, sz, pos, k, klen)) break;
            while (pos < sz && (raw[pos] == ' ' || raw[pos] == '\t' || raw[pos] == '\r' || raw[pos] == '\n')) ++pos;
            if (pos >= sz || raw[pos] != ':') { SDL_free(k); break; }
            ++pos;
            char* v = nullptr; uint32_t vlen = 0u;
            if (!parse_json_str(raw, sz, pos, v, vlen)) { SDL_free(k); break; }
            (void)mobile_storage_upsert_mem(st, {k, klen, false}, {v, vlen, false});
            SDL_free(k);
            SDL_free(v);
        }
    }
    SDL_free(raw);
}

static bool mobile_storage_get(EtchStr key, char* out, uint32_t cap, uint32_t* out_len, void* ud) noexcept {
    auto* st = static_cast<MobileDiskStorage*>(ud);
    if (!st || !key.chars || !out_len) return false;
    for (uint32_t i = 0u; i < st->count; ++i) {
        const auto& e = st->entries[i];
        if (e.key_len == key.length && std::memcmp(e.key, key.chars, key.length) == 0) {
            *out_len = e.val_len;
            if (out && cap > 0u) {
                const uint32_t take = e.val_len < (cap - 1u) ? e.val_len : (cap - 1u);
                if (take > 0u) std::memcpy(out, e.val, take);
                out[take] = '\0';
            }
            return true;
        }
    }
    return false;
}

static bool mobile_storage_set(EtchStr key, EtchStr val, void* ud) noexcept {
    auto* st = static_cast<MobileDiskStorage*>(ud);
    if (!mobile_storage_upsert_mem(st, key, val)) return false;
    return mobile_storage_save(st);
}

static bool mobile_storage_remove(EtchStr key, void* ud) noexcept {
    auto* st = static_cast<MobileDiskStorage*>(ud);
    if (!st || !key.chars) return false;
    for (uint32_t i = 0u; i < st->count; ++i) {
        if (st->entries[i].key_len == key.length &&
            std::memcmp(st->entries[i].key, key.chars, key.length) == 0) {
            SDL_free(st->entries[i].key);
            SDL_free(st->entries[i].val);
            if (i + 1u < st->count) st->entries[i] = st->entries[st->count - 1u];
            --st->count;
            return mobile_storage_save(st);
        }
    }
    return true;
}

static uint32_t mobile_storage_keys(EtchStr* out_keys, uint32_t cap, void* ud) noexcept {
    auto* st = static_cast<MobileDiskStorage*>(ud);
    if (!st) return 0u;
    if (out_keys && cap > 0u) {
        const uint32_t n = st->count < cap ? st->count : cap;
        for (uint32_t i = 0u; i < n; ++i) {
            out_keys[i] = {st->entries[i].key, st->entries[i].key_len, false};
        }
    }
    return st->count;
}

// ============================================================================
// Actions, Image Loading & Optional Debug HTTP Dev-Server Bundle Pull
// ============================================================================

static bool json_has_token(EtchStr s, const char* needle) noexcept {
    if (!s.chars || s.length == 0u || !needle) return false;
    const size_t nlen = std::strlen(needle);
    if (nlen == 0u || nlen > s.length) return false;
    for (size_t i = 0u; i + nlen <= s.length; ++i) {
        if (std::memcmp(s.chars + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void sync_platform_system_bars(bool dark_theme) noexcept {
#if defined(__ANDROID__)
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    if (env->PushLocalFrame(8) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = cls ? env->GetMethodID(cls, "setSystemBarsDarkTheme", "(Z)V") : nullptr;
    if (method) {
        env->CallVoidMethod(activity, method, dark_theme ? JNI_TRUE : JNI_FALSE);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
#else
    (void)dark_theme;
#endif
}

static void on_action_toggle_theme(InlaySurface*, EtchStr payload, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app || !app->ctx) return;
    if (json_has_token(payload, "false")) app->dark_theme = false;
    else if (json_has_token(payload, "true")) app->dark_theme = true;
    else app->dark_theme = !app->dark_theme;
    etch_apply_system_preferences(app->ctx, false, true, true);
    const EtchTheme theme = app->dark_theme ? etch_theme_dark() : etch_theme_light();
    etch_set_theme(&theme, app->ctx);
    sync_platform_system_bars(app->dark_theme);
    etch_request_redraw(app->ctx);
}

static void on_action_open_url(InlaySurface*, EtchStr payload, void*) noexcept {
    if (!payload.chars || payload.length == 0u) return;
    const char* key = "\"url\"";
    const char* p = nullptr;
    for (uint32_t i = 0u; i + 5u <= payload.length; ++i) {
        if (std::memcmp(payload.chars + i, key, 5u) == 0) {
            p = payload.chars + i + 5u;
            break;
        }
    }
    if (!p) return;
    const char* end = payload.chars + payload.length;
    while (p < end && *p != '"') ++p;
    if (p >= end) return;
    ++p;
    const char* url_start = p;
    while (p < end && *p != '"') ++p;
    const size_t len = static_cast<size_t>(p - url_start);
    if (len > 0u && len < 1024u) {
        char url[1024];
        std::memcpy(url, url_start, len);
        url[len] = '\0';
        SDL_OpenURL(url);
    }
}

static bool resolve_mobile_safe_relpath(EtchStr src, char* out, size_t cap) noexcept {
    if (!src.chars || src.length == 0u || src.length >= cap || !out) return false;
    if (std::memchr(src.chars, '\0', src.length) != nullptr) return false;
    if (src.chars[0] == '/' || src.chars[0] == '\\') return false;
    for (uint32_t i = 0u; i < src.length; ++i) {
        if (src.chars[i] == ':') return false;
    }
    size_t w = 0u;
    uint32_t i = 0u;
    while (i < src.length) {
        while (i < src.length && (src.chars[i] == '/' || src.chars[i] == '\\')) ++i;
        const uint32_t s = i;
        while (i < src.length && src.chars[i] != '/' && src.chars[i] != '\\') ++i;
        const uint32_t sl = i - s;
        if (sl == 0u || (sl == 1u && src.chars[s] == '.')) continue;
        if (sl == 2u && src.chars[s] == '.' && src.chars[s + 1u] == '.') return false;
        if (w > 0u) {
            if (w + 1u >= cap) return false;
            out[w++] = '/';
        }
        if (w + sl >= cap) return false;
        std::memcpy(out + w, src.chars + s, sl);
        w += sl;
    }
    if (w == 0u) return false;
    out[w] = '\0';
    return true;
}

static bool on_resolve_image(EtchStr, EtchStr src, InlayImageResult* out, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app || !app->image_loader) return false;
    const InlayImageLoadStatus st = inlay_image_loader_status(app->image_loader, src);
    if (st == INLAY_IMAGE_STATUS_IDLE) {
        char rel[512] = {};
        if (resolve_mobile_safe_relpath(src, rel, sizeof(rel))) {
            const char* base = SDL_GetBasePath();
            char full[1024] = {};
            const char* candidate = rel;
            if (base && base[0] != '\0') {
                const int n = std::snprintf(full, sizeof(full), "%s%s", base, rel);
                if (n > 0 && static_cast<size_t>(n) < sizeof(full)) candidate = full;
            }
            SDL_IOStream* probe = SDL_IOFromFile(candidate, "rb");
            if (probe) {
                SDL_CloseIO(probe);
                (void)inlay_image_loader_request_file(app->image_loader, src, candidate, true);
                if (app->ctx && app->window) etch_request_window_redraw(app->ctx, app->window);
            }
        }
    } else if (st == INLAY_IMAGE_STATUS_LOADING) {
        if (app->ctx && app->window) etch_request_window_redraw(app->ctx, app->window);
    }
    return inlay_image_loader_resolve(src, out, app->image_loader);
}

static void on_surface_console(InlaySurface*, InlayConsoleLevel level, EtchStr message, void*) noexcept {
    if (!message.chars || message.length == 0u) return;
    const SDL_LogPriority prio = (level == INLAY_CONSOLE_ERROR) ? SDL_LOG_PRIORITY_ERROR
        : (level == INLAY_CONSOLE_WARN) ? SDL_LOG_PRIORITY_WARN : SDL_LOG_PRIORITY_INFO;
    SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, prio, "[Inlay] %.*s", static_cast<int>(message.length), message.chars);
}

static void on_lifecycle_change(EtchContext*, EtchAppLifecycleState state, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app) return;
    if (state == ETCH_APP_LIFECYCLE_BACKGROUND) {
        if (app->surface) inlay_surface_trim_memory(app->surface, true);
        if (app->image_loader) inlay_image_loader_trim_memory(app->image_loader, 4u * 1024u * 1024u);
    }
}

static void on_low_memory(EtchContext*, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app) return;
    if (app->surface) inlay_surface_trim_memory(app->surface, true);
    if (app->image_loader) inlay_image_loader_trim_memory(app->image_loader, 0u);
}

#if !defined(NDEBUG)
static bool try_pull_dev_server_bundle(MobileHostApp* app) noexcept {
    const char* url = SDL_getenv("INLAY_DEV_SERVER_URL");
    if (!url || !url[0] || !app || !app->surface) return false;
    const char* p = url;
    if (std::strncmp(p, "http://", 7u) == 0) p += 7u;
    else if (std::strstr(p, "://") != nullptr) return false;

    char host[256] = {};
    char port[16] = "8787";
    char req_path[256] = "/app.inlaybundle";
    const char* slash = std::strchr(p, '/');
    const char* host_end = slash ? slash : (p + std::strlen(p));
    const char* colon = nullptr;
    for (const char* q = p; q < host_end; ++q) {
        if (*q == ':') { colon = q; break; }
    }
    const size_t hlen = size_t((colon ? colon : host_end) - p);
    if (hlen == 0u || hlen >= sizeof(host)) return false;
    std::memcpy(host, p, hlen);
    host[hlen] = '\0';
    if (colon && colon + 1 < host_end) {
        const size_t plen = size_t(host_end - (colon + 1));
        if (plen == 0u || plen >= sizeof(port)) return false;
        std::memcpy(port, colon + 1, plen);
        port[plen] = '\0';
    }
    if (slash && slash[1] != '\0') {
        const size_t rlen = std::strlen(slash);
        if (rlen >= sizeof(req_path)) return false;
        std::memcpy(req_path, slash, rlen + 1u);
    }

#if defined(_WIN32)
    WSADATA wsa = {};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    using DevSock = SOCKET;
    constexpr DevSock kBadSock = INVALID_SOCKET;
#else
    using DevSock = int;
    constexpr DevSock kBadSock = -1;
#endif

    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* addrs = nullptr;
    bool loaded = false;
    if (getaddrinfo(host, port, &hints, &addrs) == 0 && addrs) {
        DevSock sock = kBadSock;
        for (const addrinfo* ai = addrs; ai; ai = ai->ai_next) {
            sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (sock == kBadSock) continue;
#if defined(_WIN32)
            const DWORD timeout_ms = 2000u;
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
            setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
#else
            const timeval tv = {2, 0};
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
            if (connect(sock, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) == 0) break;
#if defined(_WIN32)
            closesocket(sock);
#else
            close(sock);
#endif
            sock = kBadSock;
        }
        freeaddrinfo(addrs);
        if (sock != kBadSock) {
            char req[640] = {};
            const int rn = std::snprintf(req, sizeof(req),
                "GET %s HTTP/1.1\r\nHost: %s:%s\r\nConnection: close\r\n\r\n",
                req_path, host, port);
            bool sent_ok = (rn > 0 && static_cast<size_t>(rn) < sizeof(req));
            size_t off = 0u;
            while (sent_ok && off < static_cast<size_t>(rn)) {
                const auto n = send(sock, req + off, static_cast<int>(static_cast<size_t>(rn) - off), 0);
                if (n <= 0) sent_ok = false;
                else off += static_cast<size_t>(n);
            }
            char* resp = nullptr;
            size_t rlen = 0u, rcap = 0u;
            char chunk[8192];
            while (sent_ok) {
                const auto n = recv(sock, chunk, sizeof(chunk), 0);
                if (n <= 0) break;
                if (rlen + static_cast<size_t>(n) > kMaxDevBundleBytes) { sent_ok = false; break; }
                if (!buf_append(resp, rlen, rcap, chunk, static_cast<size_t>(n))) { sent_ok = false; break; }
            }
#if defined(_WIN32)
            closesocket(sock);
#else
            close(sock);
#endif
            if (sent_ok && resp && rlen > 16u &&
                (std::strncmp(resp, "HTTP/1.1 200", 12u) == 0 || std::strncmp(resp, "HTTP/1.0 200", 12u) == 0)) {
                const char* sep = std::strstr(resp, "\r\n\r\n");
                if (sep) {
                    const size_t body_off = static_cast<size_t>((sep + 4) - resp);
                    const size_t body_len = rlen - body_off;
                    loaded = inlay_surface_load_bundle(app->surface, resp + body_off, body_len);
                    if (loaded) {
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loaded dev-server bundle from %s (%zu bytes)",
                                    url, body_len);
                    }
                }
            }
            SDL_free(resp);
        }
    }
#if defined(_WIN32)
    WSACleanup();
#endif
    return loaded;
}
#endif

static bool load_packaged_bundle_or_fallback(MobileHostApp* app) noexcept {
    if (!app || !app->surface) return false;
#if !defined(NDEBUG)
    if (try_pull_dev_server_bundle(app)) return true;
#endif
    if (inlay_surface_load_bundle_file(app->surface, "app.inlaybundle")) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loaded packaged app.inlaybundle");
        return true;
    }
#if defined(__APPLE__)
    const char* base = SDL_GetBasePath();
    if (base && base[0] != '\0') {
        char path[1024];
        const int n = std::snprintf(path, sizeof(path), "%sapp.inlaybundle", base);
        if (n > 0 && static_cast<size_t>(n) < sizeof(path)) {
            if (inlay_surface_load_bundle_file(app->surface, path)) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loaded iOS bundle %s", path);
                return true;
            }
        }
    }
#endif
    const EtchStr script = {
        kEmbeddedFallbackTsx,
        static_cast<uint32_t>(sizeof(kEmbeddedFallbackTsx) - 1u),
        true
    };
    const bool ok = inlay_surface_set_script(app->surface, script);
    if (!ok) {
        const EtchStr err = inlay_surface_error(app->surface);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Fallback TSX load failed: %.*s",
                     static_cast<int>(err.length), err.chars ? err.chars : "");
    }
    return ok;
}

} // namespace

extern "C" SDL_AppResult SDL_AppInit(void** appstate, int, char**) {
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    auto* app = static_cast<MobileHostApp*>(std::calloc(1u, sizeof(MobileHostApp)));
    if (!app) return SDL_APP_FAILURE;
    *appstate = app;

    app->window = etch_create_mobile_window("Inlay Mobile", 0u);
    if (!app->window) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "etch_create_mobile_window failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    EtchContextDesc cdesc = etch_context_desc_default();
    cdesc.window = app->window;
    cdesc.enable_os_a11y = true;
    cdesc.respect_reduced_motion = true;
    cdesc.prefer_high_performance_gpu = false;
    cdesc.lcd_subpixel_text = false;
    app->ctx = etch_create_context(&cdesc);
    if (!app->ctx) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "etch_create_context failed");
        return SDL_APP_FAILURE;
    }

    etch_apply_system_preferences(app->ctx, true, true, true);
    app->dark_theme = etch_system_dark_mode(true);
    sync_platform_system_bars(app->dark_theme);
    etch_set_app_lifecycle_callback(app->ctx, on_lifecycle_change, app);
    etch_set_low_memory_callback(app->ctx, on_low_memory, app);

    mobile_storage_init(&app->storage);

    InlayImageLoaderDesc idesc = inlay_image_loader_desc_default();
    idesc.max_entries = 64u;
    idesc.max_vram_bytes = 24u * 1024u * 1024u;
    app->image_loader = inlay_image_loader_create(app->ctx, &idesc);

    InlaySurfaceDesc sdesc = inlay_surface_desc_default();
    sdesc.memory_limit_bytes = 16u * 1024u * 1024u;
    sdesc.max_stack_bytes = 512u * 1024u;
    app->surface = inlay_surface_create(app->ctx, &sdesc);
    if (!app->surface) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "inlay_surface_create failed");
        return SDL_APP_FAILURE;
    }

    inlay_surface_set_console_callback(app->surface, on_surface_console, app);
    if (app->storage.file_path[0]) {
        inlay_surface_set_storage_hooks_ex(app->surface, mobile_storage_get, mobile_storage_set,
                                           mobile_storage_remove, mobile_storage_keys, &app->storage);
    }
    if (app->image_loader) {
        inlay_surface_set_image_resolver(app->surface, on_resolve_image, app);
    }
    inlay_surface_bind_action(app->surface, ETCH_STR_LIT("toggleTheme"), on_action_toggle_theme, app);
    inlay_surface_bind_action(app->surface, ETCH_STR_LIT("openUrl"), on_action_open_url, app);

    load_packaged_bundle_or_fallback(app);
    app->last_tick_ns = SDL_GetTicksNS();
    etch_request_window_redraw(app->ctx, app->window);
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app || !event) return SDL_APP_CONTINUE;
    if (app->ctx) {
        etch_process_event(app->ctx, event);
    }
    if (event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_TERMINATING ||
        event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    {
        return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app || !app->ctx || !app->window) return SDL_APP_FAILURE;

    if (etch_app_lifecycle_state(app->ctx) != ETCH_APP_LIFECYCLE_FOREGROUND) {
        SDL_Delay(32u);
        return SDL_APP_CONTINUE;
    }

    if (app->image_loader && inlay_image_loader_poll(app->image_loader, 2u) > 0u) {
        etch_request_window_redraw(app->ctx, app->window);
    }

    const int32_t next_timer_ms = app->surface ? inlay_surface_next_timer_ms(app->surface) : -1;
    const bool due_timer = (next_timer_ms == 0);
    if (!due_timer && !etch_needs_window_redraw(app->ctx, app->window)) {
        const uint32_t sleep_ms = (next_timer_ms > 0 && next_timer_ms < 16)
            ? static_cast<uint32_t>(next_timer_ms) : 16u;
        SDL_Delay(sleep_ms);
        return SDL_APP_CONTINUE;
    }

    const uint64_t now = SDL_GetTicksNS();
    float dt = static_cast<float>(static_cast<double>(now - app->last_tick_ns) / 1e9);
    if (dt < 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
    app->last_tick_ns = now;

    EtchWindowFrameDesc fdesc = etch_window_frame_desc_default();
    fdesc.dt = dt;
    etch_begin_window_frame(app->ctx, app->window, &fdesc);

    if (app->surface) {
        InlaySurfaceViewDesc vdesc = inlay_surface_view_desc_default();
        vdesc.id = etch_id("inlay_mobile_root");
        vdesc.width_px = 0.0f;
        vdesc.height_px = 0.0f;
        inlay_surface_view(app->surface, &vdesc);
    }

    etch_end_window_frame(app->ctx);
    const EtchTheme active_theme = etch_get_theme(app->ctx);
    etch_render_window(app->ctx, active_theme.bg_canvas, app->window);
    return SDL_APP_CONTINUE;
}

extern "C" void SDL_AppQuit(void* appstate, SDL_AppResult) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app) return;
    if (app->surface) {
        inlay_surface_set_image_resolver(app->surface, nullptr, nullptr);
        inlay_surface_set_storage_hooks_ex(app->surface, nullptr, nullptr, nullptr, nullptr, nullptr);
        inlay_surface_destroy(app->surface);
    }
    if (app->image_loader) inlay_image_loader_destroy(app->image_loader);
    if (app->ctx) etch_destroy_context(app->ctx);
    if (app->window) SDL_DestroyWindow(app->window);
    mobile_storage_free(&app->storage);
    std::free(app);
}
