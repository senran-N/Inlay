#pragma once
// Private native-host services. Neither transport nor filesystem is exposed to TSX.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/file.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <inlay/inlay_updater_c.h>
#include <SDL3/SDL.h>
#include "../src/inlay_bundle_format.h"
#include <cstring>
#include <cstdio>
namespace inlay_private_io {
bool replace(const char*, const char*, const void*, size_t);
bool missing(const char*);
} // namespace inlay_private_io
namespace release_services {
// No URL, DNS, proxy, cookies, redirects, content coding, credentials or default
// network activity. Every transfer has one absolute deadline, including connect.
struct Loopback {
#ifdef _WIN32
    using Socket = SOCKET;
    static constexpr Socket invalid = INVALID_SOCKET;
    bool initialized = false;
#else
    using Socket = int;
    static constexpr Socket invalid = -1;
#endif
    Socket sock = invalid;
    Uint64 until = 0;
    Loopback() = default;
    Loopback(const Loopback&) = delete;
    ~Loopback() {
#ifdef _WIN32
        if (sock != invalid)
            closesocket(sock);
        if (initialized)
            WSACleanup();
#else
        if (sock != invalid)
            close(sock);
#endif
    }
    bool ready(bool writing) const {
        const Uint64 now = SDL_GetTicks();
        if (now >= until)
            return false;
        const Uint64 ms = until - now;
        timeval tv{static_cast<decltype(timeval{}.tv_sec)>(ms / 1000),
                   static_cast<decltype(timeval{}.tv_usec)>((ms % 1000) * 1000)};
        fd_set interested, errors;
        FD_ZERO(&interested);
        FD_ZERO(&errors);
#ifndef _WIN32
        if (sock < 0 || sock >= FD_SETSIZE)
            return false;
#endif
        FD_SET(sock, &interested);
        FD_SET(sock, &errors);
#ifdef _WIN32
        constexpr int nfds = 0;
#else
        const int nfds = sock + 1;
#endif
        return select(nfds, writing ? nullptr : &interested, writing ? &interested : nullptr, &errors, &tv) > 0 &&
               !FD_ISSET(sock, &errors) && FD_ISSET(sock, &interested);
    }
    bool connect_local(uint16_t port) {
        until = SDL_GetTicks() + 8000;
#ifdef _WIN32
        WSADATA state{};
        if (WSAStartup(MAKEWORD(2, 2), &state) != 0)
            return false;
        initialized = true;
#endif
        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == invalid)
            return false;
#ifdef _WIN32
        u_long nonblock = 1;
        if (ioctlsocket(sock, FIONBIO, &nonblock) != 0)
            return false;
#else
        if (fcntl(sock, F_SETFL, O_NONBLOCK) < 0 || fcntl(sock, F_SETFD, FD_CLOEXEC) < 0)
            return false;
#ifdef SO_NOSIGPIPE
        int no_sig = 1;
        if (setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &no_sig, sizeof no_sig) < 0)
            return false;
#endif
#endif
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(sock, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0)
            return true;
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK)
            return false;
        int n = sizeof(int);
#else
        if (errno != EINPROGRESS)
            return false;
        socklen_t n = sizeof(int);
#endif
        int error = 0;
        return ready(true) && getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &n) == 0 &&
               error == 0;
    }
    static size_t read(void* context, void* dst, size_t n) {
        auto* c = static_cast<Loopback*>(context);
        if (!n || !c->ready(false))
            return 0;
        const int got = int(recv(c->sock, static_cast<char*>(dst), int(n > 65536 ? 65536 : n), 0));
        return got > 0 ? size_t(got) : 0;
    }
    bool request(uint16_t port, size_t& length) {
        char query[128];
        const int q = SDL_snprintf(query, sizeof query,
                                   "GET /update.delta HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n\r\n",
                                   unsigned(port));
        if (q <= 0 || q >= int(sizeof query) || !connect_local(port))
            return false;
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        for (int i = 0; i < q;) {
            if (!ready(true))
                return false;
            const int sent = int(send(sock, query + i, q - i, flags));
            if (sent <= 0)
                return false;
            i += sent;
        }
        // Read at most 2 KiB of headers, leaving the first body byte in the socket.
        char hdr[2049]{};
        size_t used = 0;
        while (used < sizeof(hdr) - 1) {
            if (read(this, hdr + used, 1) != 1 || !hdr[used])
                return false;
            ++used;
            if (used >= 4 && !std::memcmp(hdr + used - 4, "\r\n\r\n", 4))
                break;
        }
        if (used < 4 || std::memcmp(hdr + used - 4, "\r\n\r\n", 4))
            return false;
        char* line = hdr;
        char* end = std::strstr(line, "\r\n");
        if (!end)
            return false;
        *end = 0;
        if (std::strncmp(line, "HTTP/1.0 200 ", 13) && std::strncmp(line, "HTTP/1.1 200 ", 13))
            return false;
        bool found = false;
        length = 0;
        for (line = end + 2; *line != '\r'; line = end + 2) {
            end = std::strstr(line, "\r\n");
            if (!end)
                return false;
            *end = 0;
            char* colon = std::strchr(line, ':');
            if (!colon || colon == line)
                return false;
            *colon++ = 0;
            for (char* p = line; *p; ++p)
                if (!SDL_isalnum(*p) && *p != '-')
                    return false;
            while (*colon == ' ' || *colon == '\t')
                ++colon;
            if (!SDL_strcasecmp(line, "Transfer-Encoding") || !SDL_strcasecmp(line, "Content-Encoding"))
                return false;
            if (SDL_strcasecmp(line, "Content-Length"))
                continue;
            if (found || !*colon)
                return false;
            for (; *colon; ++colon) {
                if (*colon < '0' || *colon > '9')
                    return false;
                const auto digit = size_t(*colon - '0');
                if (length > (inlay_bundle::delta_max_wire - digit) / 10)
                    return false;
                length = length * 10 + digit;
            }
            found = true;
        }
        return found && length >= inlay_bundle::delta_prefix + 1;
    }
};
inline uint16_t port_number(const char* text) {
    unsigned n = 0;
    if (!text || !*text)
        return 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9')
            return 0;
        n = n * 10 + unsigned(*text - '0');
        if (n > 65535)
            return 0;
    }
    return uint16_t(n);
}
inline bool receive(InlayUpdateStore* store, uint16_t port) {
    Loopback client;
    size_t bytes = 0;
    return client.request(port, bytes) && inlay_update_stage_delta(store, bytes, Loopback::read, &client);
}

// Compact application-owned snapshot. JS strings are records, never filenames.
// Namespace includes the installed app ID and public key, not the bundle version.
struct AppState {
    static constexpr size_t max_bytes = 1024 * 1024, min_bytes = 8 + 4 + 32;
    static constexpr unsigned max_items = 256, max_key = 256, max_value = 65536;
    static constexpr char tag[8] = {'I', 'N', 'L', 'K', 'V', 1, 0, 0};
    const char* dir = nullptr;
    char* path = nullptr;
    uint8_t* data = nullptr;
    size_t size = 0;
    bool provisional = true, dirty = false, fault = false;
#ifdef _WIN32
    HANDLE lock = INVALID_HANDLE_VALUE;
#else
    int lock = -1;
#endif
    AppState() = default;
    AppState(const AppState&) = delete;
    ~AppState() {
#ifdef _WIN32
        if (lock != INVALID_HANDLE_VALUE)
            CloseHandle(lock);
#else
        if (lock >= 0)
            close(lock);
#endif
        SDL_free(path);
        SDL_free(data);
    }
    static uint32_t u32(const uint8_t* p) {
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }
    static void put(uint8_t* p, uint32_t a) {
        for (unsigned i = 0; i < 4; ++i)
            p[i] = uint8_t(a >> (8 * i));
    }
    static bool validate(const uint8_t* p, size_t n) {
        if (n < min_bytes || n > max_bytes || std::memcmp(p, tag, 8) || u32(p + 8) > max_items)
            return false;
        uint8_t digest[32];
        inlay_bundle::sha256(p, n - 32, digest);
        if (!inlay_bundle::sha256_equal_ct(p + n - 32, digest))
            return false;
        size_t off = 12;
        for (uint32_t i = 0; i < u32(p + 8); ++i) {
            if (n - 32 - off < 8)
                return false;
            const uint32_t k = u32(p + off), v = u32(p + off + 4);
            if (k > max_key || v > max_value || size_t(k) + v > n - 32 - off - 8)
                return false;
            for (size_t j = 12; j < off; j += 8 + u32(p + j) + u32(p + j + 4))
                if (u32(p + j) == k && !std::memcmp(p + j + 8, p + off + 8, k))
                    return false;
            off += 8 + k + v;
        }
        return off == n - 32;
    }
    bool open(const char* directory, const InlayUpdateTrust& trust) {
        dir = directory;
        uint8_t digest[32];
        inlay_bundle::Sha256Ctx h{};
        inlay_bundle::sha256_init(&h);
        inlay_bundle::sha256_update(&h, trust.public_key, sizeof trust.public_key);
        inlay_bundle::sha256_update(&h, trust.application_id.chars, trust.application_id.length);
        inlay_bundle::sha256_final(&h, digest);
        char hex[65]{};
        constexpr char digits[] = "0123456789abcdef";
        for (size_t i = 0; i < 32; ++i) {
            hex[2 * i] = digits[digest[i] >> 4];
            hex[2 * i + 1] = digits[digest[i] & 15];
        }
        char* lock_path = nullptr;
        if (SDL_asprintf(&path, "%s/inlay-kv-%s.bin", dir, hex) < 0 ||
            SDL_asprintf(&lock_path, "%s.lock", path) < 0)
            return false;
#ifdef _WIN32
        void* wide = SDL_iconv_string("UTF-16LE", "UTF-8", lock_path, std::strlen(lock_path) + 1);
        if (wide)
            lock = CreateFileW(static_cast<const wchar_t*>(wide), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        SDL_free(wide);
        const bool held = lock != INVALID_HANDLE_VALUE;
#else
        lock = ::open(lock_path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        const bool held = lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0;
#endif
        SDL_free(lock_path);
        if (!held)
            return false;
        if (inlay_private_io::missing(path)) {
            size = min_bytes;
            data = static_cast<uint8_t*>(SDL_calloc(1, size));
            if (!data)
                return false;
            std::memcpy(data, tag, 8);
            inlay_bundle::sha256(data, size - 32, data + size - 32);
            return true;
        }
        SDL_IOStream* file = SDL_IOFromFile(path, "rb");
        if (!file)
            return false;
        const Sint64 n = SDL_GetIOSize(file);
        if (n >= Sint64(min_bytes) && n <= Sint64(max_bytes)) {
            size = size_t(n);
            data = static_cast<uint8_t*>(SDL_malloc(size));
        }
        const bool good = data && SDL_ReadIO(file, data, size) == size && validate(data, size);
        return SDL_CloseIO(file) && good;
    }
    size_t find(EtchStr key) const {
        for (size_t off = 12; off < size - 32; off += 8 + u32(data + off) + u32(data + off + 4))
            if (u32(data + off) == key.length &&
                (!key.length || !std::memcmp(data + off + 8, key.chars, key.length)))
                return off;
        return size - 32;
    }
    bool mutate(EtchStr key, const EtchStr* val) {
        if (key.length > max_key || (val && val->length > max_value))
            return false;
        const size_t off = find(key);
        const bool exists = off != size - 32;
        if (!exists && !val)
            return true;
        const size_t old = exists ? 8 + key.length + u32(data + off + 4) : 0;
        const size_t next = val ? 8 + key.length + val->length : 0;
        if (exists && val && old == next &&
            (!val->length || !std::memcmp(data + off + 8 + key.length, val->chars, val->length)))
            return true;
        const size_t n = size - old + next;
        const auto count = u32(data + 8) + (val ? 1u : 0u) - (exists ? 1u : 0u);
        if (count > max_items || n > max_bytes)
            return false;
        auto* p = static_cast<uint8_t*>(SDL_malloc(n));
        if (!p)
            return false;
        std::memcpy(p, data, off);
        put(p + 8, count);
        if (val) {
            put(p + off, key.length);
            put(p + off + 4, val->length);
            if (key.length)
                std::memcpy(p + off + 8, key.chars, key.length);
            if (val->length)
                std::memcpy(p + off + 8 + key.length, val->chars, val->length);
        }
        std::memcpy(p + off + next, data + off + old, size - 32 - off - old);
        inlay_bundle::sha256(p, n - 32, p + n - 32);
        if (!provisional && !inlay_private_io::replace(dir, path, p, n)) {
            SDL_free(p);
            return false;
        }
        SDL_free(data);
        data = p;
        size = n;
        dirty = provisional;
        return true;
    }
    bool ack() {
        if (fault || (dirty && !inlay_private_io::replace(dir, path, data, size)))
            return false;
        dirty = false;
        provisional = false;
        return true;
    }
    static bool get(EtchStr k, char* out, uint32_t cap, uint32_t* len, void* u) {
        auto& a = *static_cast<AppState*>(u);
        const auto i = a.find(k);
        if (i == a.size - 32)
            return false;
        const uint32_t n = u32(a.data + i + 4);
        if (!len || n > cap || (!out && n))
            return false;
        if (n)
            std::memcpy(out, a.data + i + 8 + k.length, n);
        *len = n;
        return true;
    }
    static bool set(EtchStr k, EtchStr v, void* u) {
        auto& a = *static_cast<AppState*>(u);
        const bool ok = a.mutate(k, &v);
        if (!ok && a.provisional)
            a.fault = true;
        return ok;
    }
    static bool remove(EtchStr k, void* u) {
        auto& a = *static_cast<AppState*>(u);
        const bool ok = a.mutate(k, nullptr);
        if (!ok && a.provisional)
            a.fault = true;
        return ok;
    }
    static uint32_t keys(EtchStr* out, uint32_t cap, void* u) {
        auto& a = *static_cast<AppState*>(u);
        const uint32_t total = u32(a.data + 8);
        if (!out)
            return total;
        size_t i = 12;
        uint32_t n = 0;
        while (n < cap && n < total) {
            const uint32_t k = u32(a.data + i);
            out[n++] = {reinterpret_cast<const char*>(a.data + i + 8), k, false};
            i += 8 + k + u32(a.data + i + 4);
        }
        return n;
    }
};

// Storage stays provisional until the host submits its first drawable frame.
// The caller owns both objects; clear pending acknowledgements exactly once.
inline bool finish_startup(EtchWindowRenderResult result, InlayUpdateStore*& store, AppState*& storage) {
    if (result != ETCH_WINDOW_RENDER_SUBMITTED) return result == ETCH_WINDOW_RENDER_SKIPPED;
    if (storage && !storage->ack()) return SDL_SetError("Failed to persist application state");
    storage = nullptr;
    if (!store) return true;
    const bool ok = inlay_update_confirm(store);
    inlay_update_store_close(store);
    store = nullptr;
    return ok || SDL_SetError("Could not confirm rendered release");
}
} // namespace release_services
