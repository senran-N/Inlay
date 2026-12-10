#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <shlwapi.h>
#include "inlay_net_internal.h"
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace {
struct Completion {
    HANDLE signal, closed;
    DWORD bytes, error;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
    HANDLE sent;
    HANDLE handshake = nullptr;
};
void CALLBACK completed(HINTERNET, DWORD_PTR ctx, DWORD notification, void* data, DWORD size) {
    if (!ctx)
        return;
    auto& c = *reinterpret_cast<Completion*>(ctx);

    switch (notification) {
    case WINHTTP_CALLBACK_STATUS_CLOSE_COMPLETE:
        SetEvent(c.handshake);
        break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        SetEvent(c.closed);
        break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        c.error = static_cast<WINHTTP_ASYNC_RESULT*>(data)->dwError;
        SetEvent(c.signal);
        break;
    case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
        c.bytes = *static_cast<const DWORD*>(data);
        SetEvent(c.signal);
        break;
    case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
        SetEvent(c.sent);
        break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        if (c.sent) {
            const auto* s = static_cast<const WINHTTP_WEB_SOCKET_STATUS*>(data);
            c.bytes = s->dwBytesTransferred;
            c.type = s->eBufferType;
        } else
            c.bytes = size;
        SetEvent(c.signal);
        break;
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        SetEvent(c.signal);
        break;
    default:
        break;
    }
}
bool wait_event(NetRequest* r, Completion& c) {
    const auto limit = GetTickCount64() + r->net->policy.timeout_ms;
    while (!SDL_GetAtomicInt(&r->cancelled) && GetTickCount64() < limit) {
        if (WaitForSingleObject(c.signal, 20) == WAIT_OBJECT_0)
            return !c.error;
    }
    return false;
}
wchar_t* wide(const char* src) {
    return reinterpret_cast<wchar_t*>(SDL_iconv_string("WCHAR_T", "UTF-8", src, std::strlen(src) + 1));
}
char* utf8(const wchar_t* src) { return SDL_iconv_wchar_utf8(src); }
wchar_t* get_header(HINTERNET req, DWORD what) {
    DWORD bytes = 0;
    WinHttpQueryHeaders(req, what, nullptr, nullptr, &bytes, nullptr);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        return nullptr;
    auto* buf = static_cast<wchar_t*>(SDL_malloc(bytes));
    if (buf && !WinHttpQueryHeaders(req, what, nullptr, buf, &bytes, nullptr)) {
        SDL_free(buf);
        return nullptr;
    }
    return buf;
}
bool socket_loop(NetRequest* r, HINTERNET ws, Completion& c) {
    char buf[8192];
    char* fragments = nullptr;
    size_t used = 0, cap = 0;
    NetSend* sending = nullptr;
    bool reading = false, ok = inlay_net_emit(r, NetOpen, nullptr, 0);
    while (ok && !SDL_GetAtomicInt(&r->cancelled)) {
        if (!reading) {
            DWORD result = WinHttpWebSocketReceive(ws, buf, sizeof(buf), nullptr, nullptr);
            if (result != NO_ERROR && result != ERROR_IO_PENDING) {
                c.error = result;
                ok = false;
                break;
            }
            reading = true;
        }
        if (!sending && (sending = inlay_net_pop_send(r))) {

            if (sending->kind == 3) {
                if (sending->bytes < 2) {
                    ok = false;
                    break;
                }
                const USHORT code = USHORT(unsigned(sending->data()[0]) * 256u + sending->data()[1]);
                const auto result = WinHttpWebSocketClose(
                    ws, code, sending->bytes > 2 ? sending->data() + 2 : nullptr, sending->bytes - 2);

                if (result != NO_ERROR && result != ERROR_IO_PENDING) {
                    ok = false;
                    break;
                }
                const auto until = GetTickCount64() + r->net->policy.timeout_ms;
                bool acknowledged = false;
                while (!SDL_GetAtomicInt(&r->cancelled) && GetTickCount64() < until) {
                    if (WaitForSingleObject(c.handshake, 20) == WAIT_OBJECT_0) {
                        acknowledged = true;
                        break;
                    }
                }
                USHORT peer = 0;
                DWORD length = 0;
                char reason[124];
                const DWORD query =
                    WinHttpWebSocketQueryCloseStatus(ws, &peer, reason, sizeof(reason), &length);

                ok = acknowledged && query == NO_ERROR;
                if (ok) {
                    char value[12];
                    int n = std::snprintf(value, sizeof(value), "%u", unsigned(peer));
                    inlay_net_emit(r, NetClose, value, size_t(n));
                }
                break;
            } else {
                const auto result =
                    WinHttpWebSocketSend(ws,
                                         sending->kind == 1 ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE
                                                            : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                                         sending->data(), sending->bytes);
                if (result != NO_ERROR && result != ERROR_IO_PENDING) {
                    ok = false;
                    break;
                }
            }
        }
        HANDLE events[] = {c.signal, c.sent};
        const DWORD event = WaitForMultipleObjects(2, events, FALSE, 15);
        if (event == WAIT_OBJECT_0 + 1) {
            SDL_free(sending);
            sending = nullptr;
            continue;
        }
        if (event != WAIT_OBJECT_0)
            continue;
        if (c.error) {
            ok = false;
            break;
        }
        reading = false;

        if (c.type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            USHORT code = 0;
            DWORD size = 0;
            char reason[124];
            WinHttpWebSocketQueryCloseStatus(ws, &code, reason, sizeof(reason), &size);
            char status[12];
            int n = std::snprintf(status, sizeof(status), "%u", unsigned(code));
            inlay_net_emit(r, NetClose, status, size_t(n));
            break;
        }
        if (c.bytes > 256u * 1024u - used) {
            ok = false;
            break;
        }
        if (used + c.bytes > cap) {
            cap = SDL_max(used + c.bytes, cap * 2);
            auto* grown = static_cast<char*>(SDL_realloc(fragments, cap));
            if (!grown) {
                ok = false;
                break;
            }
            fragments = grown;
        }
        if (c.bytes)
            std::memcpy(fragments + used, buf, c.bytes);
        used += c.bytes;
        if (c.type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ||
            c.type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
            ok =
                inlay_net_emit(r, c.type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE ? NetText : NetBinary,
                               fragments, used);
            used = 0;
        }
    }
    // The system retains the send/receive buffers until HANDLE_CLOSING.
    WinHttpCloseHandle(ws);
    WaitForSingleObject(c.closed, INFINITE);
    SDL_free(sending);
    SDL_free(fragments);

    return ok;
}
} // namespace
void inlay_net_transfer(NetRequest* r) {
    HINTERNET session =
        WinHttpOpen(L"Inlay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC);
    const int timeout = int(r->net->policy.timeout_ms);
    bool ok = session && WinHttpSetTimeouts(session, timeout, timeout, timeout, timeout);
    if (ok)
        ok = WinHttpSetStatusCallback(session, completed,
                                      WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES |
                                          WINHTTP_CALLBACK_STATUS_CLOSE_COMPLETE,
                                      0) != WINHTTP_INVALID_STATUS_CALLBACK;
    for (unsigned hop = 0; ok; ++hop) {
        char* transport = nullptr;
        if (r->websocket) {
            if (SDL_asprintf(&transport, "http%s", r->url + 2) < 0) {
                ok = false;
                break;
            }
        }
        wchar_t* url = wide(transport ? transport : r->url);
        SDL_free(transport);
        wchar_t* headers = wide(r->headers);
        wchar_t* method = wide(r->method);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
        ok = url && headers && method && WinHttpCrackUrl(url, 0, 0, &parts);
        wchar_t* host = nullptr;
        wchar_t* path = nullptr;
        HINTERNET conn = nullptr, req = nullptr;
        if (ok) {
            const size_t pathlen = size_t(parts.dwUrlPathLength) + parts.dwExtraInfoLength;
            host = static_cast<wchar_t*>(SDL_calloc(parts.dwHostNameLength + 1, sizeof(wchar_t)));
            path = static_cast<wchar_t*>(SDL_calloc(pathlen + 2, sizeof(wchar_t)));
            ok = host && path;
            if (ok) {
                std::wmemcpy(host, parts.lpszHostName, parts.dwHostNameLength);
                size_t off = 0;
                if (!parts.dwUrlPathLength)
                    path[off++] = L'/';
                else {
                    std::wmemcpy(path, parts.lpszUrlPath, parts.dwUrlPathLength);
                    off = parts.dwUrlPathLength;
                }
                if (parts.dwExtraInfoLength)
                    std::wmemcpy(path + off, parts.lpszExtraInfo, parts.dwExtraInfoLength);
                if (auto* hash = std::wcschr(path, L'#'))
                    *hash = 0;
                conn = WinHttpConnect(session, host, parts.nPort, 0);
                req = conn ? WinHttpOpenRequest(conn, method, path, nullptr, nullptr, nullptr,
                                                parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE
                                                                                       : 0)
                           : nullptr;
                ok = req != nullptr;
            }
        }
        Completion c = {CreateEventW(nullptr, FALSE, FALSE, nullptr),
                        CreateEventW(nullptr, FALSE, FALSE, nullptr),
                        0,
                        0,
                        {},
                        nullptr};
        bool callback_bound = false;
        if (ok) {
            DWORD_PTR ctx = reinterpret_cast<DWORD_PTR>(&c);
            DWORD flags =
                WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
            callback_bound = c.signal && c.closed &&
                             WinHttpSetOption(req, WINHTTP_OPTION_CONTEXT_VALUE, &ctx, sizeof(ctx));
            ok = callback_bound &&
                 WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof(flags)) &&
                 (!r->websocket || WinHttpSetOption(req, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)) &&
                 WinHttpSendRequest(req, headers, DWORD(-1), r->body, r->bytes, r->bytes, ctx) &&
                 wait_event(r, c) && WinHttpReceiveResponse(req, nullptr) && wait_event(r, c);
        }
        DWORD code = 0, size = sizeof(code);
        bool again = false;
        if (ok)
            ok = WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                     &code, &size, nullptr) != 0;
        if (ok && (code == 301 || code == 302 || code == 303 || code == 307 || code == 308)) {
            auto* location = get_header(req, WINHTTP_QUERY_LOCATION);
            DWORD len = 0;
            if (location)
                UrlCombineW(url, location, nullptr, &len, 0);
            auto* next = static_cast<wchar_t*>(SDL_calloc(size_t(len) + 1, sizeof(wchar_t)));
            if (next && location && len && SUCCEEDED(UrlCombineW(url, location, next, &len, 0))) {
                auto* to = utf8(next);
                again = to && hop < 19 && !r->websocket && inlay_net_redirect(r, to, code);
                SDL_free(to);
            }
            SDL_free(next);
            SDL_free(location);
            ok = again;
        } else if (ok && r->websocket) {
            Completion sc = {CreateEventW(nullptr, FALSE, FALSE, nullptr),
                             CreateEventW(nullptr, FALSE, FALSE, nullptr),
                             0,
                             0,
                             {},
                             CreateEventW(nullptr, FALSE, FALSE, nullptr)};
            sc.handshake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            HINTERNET ws = code == 101 && sc.signal && sc.closed && sc.sent && sc.handshake
                               ? WinHttpWebSocketCompleteUpgrade(req, reinterpret_cast<DWORD_PTR>(&sc))
                               : nullptr;
            if (ws) {
                WinHttpCloseHandle(req);
                req = nullptr;
                WaitForSingleObject(c.closed, INFINITE);
            }
            ok = ws && socket_loop(r, ws, sc);
            if (sc.handshake)
                CloseHandle(sc.handshake);
            if (sc.signal)
                CloseHandle(sc.signal);
            if (sc.closed)
                CloseHandle(sc.closed);
            if (sc.sent)
                CloseHandle(sc.sent);
        } else if (ok) {
            auto* raw = get_header(req, WINHTTP_QUERY_RAW_HEADERS_CRLF);
            char* lines = raw ? utf8(raw) : nullptr;
            char* payload = nullptr;
            const char* rest = lines ? std::strchr(lines, '\n') : nullptr;
            const int n = SDL_asprintf(&payload, "%u\n%s", unsigned(code), rest ? rest + 1 : "");
            ok = n >= 0 && inlay_net_emit(r, NetHeaders, payload, size_t(n));
            SDL_free(payload);
            SDL_free(lines);
            SDL_free(raw);
            char buf[8192];
            while (ok) {
                ok = WinHttpQueryDataAvailable(req, nullptr) && wait_event(r, c);
                if (!ok || !c.bytes)
                    break;
                ok = WinHttpReadData(req, buf, SDL_min(c.bytes, DWORD(sizeof(buf))), nullptr) &&
                     wait_event(r, c);
                if (!ok || !c.bytes)
                    break;
                ok = inlay_net_emit(r, NetBody, buf, c.bytes);
            }
            if (ok)
                ok = inlay_net_emit(r, NetEnd, nullptr, 0);
            // Close below before the async read buffer goes out of scope.
            if (req) {
                WinHttpCloseHandle(req);
                req = nullptr;
                if (callback_bound)
                    WaitForSingleObject(c.closed, INFINITE);
            }
        }
        if (req) {
            WinHttpCloseHandle(req);
            if (callback_bound)
                WaitForSingleObject(c.closed, INFINITE);
        }
        if (conn)
            WinHttpCloseHandle(conn);
        if (c.signal)
            CloseHandle(c.signal);
        if (c.closed)
            CloseHandle(c.closed);
        SDL_free(host);
        SDL_free(path);
        SDL_free(url);
        SDL_free(headers);
        SDL_free(method);
        if (!again)
            break;
    }
    if (!ok && !SDL_GetAtomicInt(&r->cancelled)) {
        const char reason[] = "HTTP transport or redirect failed";
        inlay_net_emit(r, NetError, reason, sizeof(reason) - 1);
    }
    if (session)
        WinHttpCloseHandle(session);
}
