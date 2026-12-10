#include "inlay_net_internal.h"
#include <curl/curl.h>
#include <cstdio>
#include <cstring>

namespace {
struct Http {
    NetRequest* request;
    char* headers;
    size_t size;
    long status;
};
bool redirect(long c) { return c == 301 || c == 302 || c == 303 || c == 307 || c == 308; }
size_t header(char* src, size_t unit, size_t count, void* context) {
    auto& h = *static_cast<Http*>(context);
    size_t len = unit * count;
    if (len >= 5 && !std::memcmp(src, "HTTP/", 5)) {
        auto* space = static_cast<const char*>(std::memchr(src, ' ', len));
        if (!space || src + len - space < 4)
            return 0;
        h.status = (space[1] - '0') * 100 + (space[2] - '0') * 10 + (space[3] - '0');
        h.size = 0;
        char b[16];
        int n = std::snprintf(b, sizeof(b), "%ld\n", h.status);
        SDL_free(h.headers);
        h.headers = SDL_strdup(b);
        if (!h.headers)
            return 0;
        h.size = size_t(n);
    } else if (len == 2 && src[0] == '\r' && src[1] == '\n') {
        if (h.status >= 200 && !redirect(h.status) &&
            !inlay_net_emit(h.request, NetHeaders, h.headers, h.size))
            return 0;
    } else {
        if (h.size + len > 256 * 1024)
            return 0;
        auto* grown = static_cast<char*>(SDL_realloc(h.headers, h.size + len));
        if (!grown)
            return 0;
        h.headers = grown;
        std::memcpy(h.headers + h.size, src, len);
        h.size += len;
    }
    return len;
}
size_t body(char* src, size_t unit, size_t count, void* context) {
    auto& h = *static_cast<Http*>(context);
    const size_t size = unit * count;
    return redirect(h.status) || inlay_net_emit(h.request, NetBody, src, size) ? size : 0;
}
int progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return SDL_GetAtomicInt(&static_cast<NetRequest*>(user)->cancelled);
}
bool socket_loop(NetRequest* r, CURL* easy) {
    if (!inlay_net_emit(r, NetOpen, nullptr, 0))
        return false;
    uint8_t block[16384];
    uint8_t* buffer = nullptr;
    size_t used = 0, cap = 0;
    NetSend* send = nullptr;
    size_t sent = 0;
    bool ok = true, text = false;
    while (!SDL_GetAtomicInt(&r->cancelled)) {
        if (!send) {
            send = inlay_net_pop_send(r);
            sent = 0;
        }
        if (send) {
            size_t n = 0;
            int flags = send->kind == 1 ? CURLWS_TEXT : send->kind == 2 ? CURLWS_BINARY : CURLWS_CLOSE;
            auto status =
                curl_ws_send(easy, send->data() + sent, send->bytes - sent, &n,
                             sent ? 0 : static_cast<curl_off_t>(send->bytes), flags | CURLWS_OFFSET);
            if (status != CURLE_OK && status != CURLE_AGAIN) {
                ok = false;
                break;
            }
            sent += n;
            if (sent == send->bytes && status == CURLE_OK) {
                SDL_free(send);
                send = nullptr;
            }
        }
        decltype(curl_ws_meta(easy)) meta = nullptr;
        size_t n = 0;
        auto status = curl_ws_recv(easy, block, sizeof(block), &n, &meta);
        if (status == CURLE_AGAIN) {
            SDL_Delay(2);
            continue;
        }
        if (status != CURLE_OK) {
            ok = false;
            break;
        }
        if (meta->flags & CURLWS_CLOSE) {
            unsigned code = n >= 2 ? unsigned(block[0]) * 256 + block[1] : 1000;
            char s[16];
            auto len = std::snprintf(s, sizeof(s), "%u", code);
            inlay_net_emit(r, NetClose, s, size_t(len));
            break;
        }
        if (meta->flags & (CURLWS_PONG | CURLWS_PING))
            continue;
        if (!used)
            text = (meta->flags & CURLWS_TEXT) != 0;
        if (n > 256u * 1024u - used) {
            ok = false;
            break;
        }
        if (n + used > cap) {
            cap = SDL_max(n + used, cap * 2);
            auto* p = static_cast<uint8_t*>(SDL_realloc(buffer, cap));
            if (!p) {
                ok = false;
                break;
            }
            buffer = p;
        }
        if (n)
            std::memcpy(buffer + used, block, n);
        used += n;
        if (!meta->bytesleft && !(meta->flags & CURLWS_CONT)) {
            ok = inlay_net_emit(r, text ? NetText : NetBinary, buffer, used);
            used = 0;
            if (!ok)
                break;
        }
    }
    SDL_free(buffer);
    SDL_free(send);
    return ok;
}
} // namespace
void inlay_net_transfer(NetRequest* r) {
    static const CURLcode initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL* easy = initialized == CURLE_OK ? curl_easy_init() : nullptr;
    bool ok = easy != nullptr;
    curl_slist* list = nullptr;
    for (const char* p = r->headers; *p;) {
        const char* end = std::strstr(p, "\r\n");
        auto* str = SDL_strndup(p, size_t(end - p));
        auto* next = str ? curl_slist_append(list, str) : nullptr;
        SDL_free(str);
        if (!next) {
            ok = false;
            break;
        }
        list = next;
        p = end + 2;
    }
    Http h{r, nullptr, 0, 0};
    if (ok) {
        curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, r->websocket ? "ws,wss" : "http,https");
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, long(r->net->policy.timeout_ms));
        curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, long(r->net->policy.timeout_ms));
        curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, progress);
        curl_easy_setopt(easy, CURLOPT_XFERINFODATA, r);
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, list);
        curl_easy_setopt(easy, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
        if (r->websocket)
            curl_easy_setopt(easy, CURLOPT_CONNECT_ONLY, 2L);
        else {
            curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, header);
            curl_easy_setopt(easy, CURLOPT_HEADERDATA, &h);
            curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, body);
            curl_easy_setopt(easy, CURLOPT_WRITEDATA, &h);
        }
    }
    for (unsigned hop = 0; ok; ++hop) {
        curl_easy_setopt(easy, CURLOPT_URL, r->url);
        if (!r->websocket) {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, r->bytes ? r->body : nullptr);
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, long(r->bytes));
            curl_easy_setopt(easy, CURLOPT_NOBODY, !std::strcmp(r->method, "HEAD") ? 1L : 0L);
            curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, r->method);
        }
        ok = curl_easy_perform(easy) == CURLE_OK;
        if (!ok)
            break;
        if (r->websocket) {
            ok = socket_loop(r, easy);
            break;
        }
        if (redirect(h.status)) {
            char* next = nullptr;
            curl_easy_getinfo(easy, CURLINFO_REDIRECT_URL, &next);
            ok = next && hop < 19 && inlay_net_redirect(r, next, uint32_t(h.status));
            continue;
        }
        ok = inlay_net_emit(r, NetEnd, nullptr, 0);
        break;
    }
    if (!ok && !SDL_GetAtomicInt(&r->cancelled)) {
        const char reason[] = "HTTP transport or redirect failed";
        inlay_net_emit(r, NetError, reason, sizeof(reason) - 1);
    }
    SDL_free(h.headers);
    curl_slist_free_all(list);
    if (easy)
        curl_easy_cleanup(easy);
}
