#include "inlay_net_internal.h"
#include "inlay_ui_internal.h"
#include <cstdio>

namespace {
constexpr uint32_t max_payload = 256u * 1024u;
constexpr size_t max_body = 16u * 1024u * 1024u;

bool origin(const char* url, size_t len, bool only, NetOrigin* out) {
    const char* end = url + len;
    const char* sep = static_cast<const char*>(std::memchr(url, ':', len));
    if (!sep || end - sep < 3 || sep[1] != '/' || sep[2] != '/')
        return false;
    const size_t scheme = size_t(sep - url);
    const bool secure = (scheme == 5 && !SDL_strncasecmp(url, "https", 5)) ||
                        (scheme == 3 && !SDL_strncasecmp(url, "wss", 3));
    if (!secure && !((scheme == 4 && !SDL_strncasecmp(url, "http", 4)) ||
                     (scheme == 2 && !SDL_strncasecmp(url, "ws", 2))))
        return false;
    const char* host = sep + 3;
    const char* p = host;
    if (p != end && *p == '[') {
        ++p;
        while (p != end && (SDL_isxdigit(*p) || *p == ':' || *p == '.'))
            ++p;
        if (p == end || *p++ != ']')
            return false;
    } else {
        while (p != end && (SDL_isalnum(static_cast<unsigned char>(*p)) || *p == '-' || *p == '.'))
            ++p;
    }
    if (p == host)
        return false;
    const char* host_end = p;
    unsigned port = secure ? 443u : 80u;
    if (p != end && *p == ':') {
        ++p;
        if (p == end || !SDL_isdigit(*p))
            return false;
        port = 0;
        do {
            port = port * 10u + unsigned(*p++ - '0');
            if (port > 65535u)
                return false;
        } while (p != end && SDL_isdigit(*p));
        if (!port)
            return false;
    }
    if (p != end && ((only && !(p + 1 == end && *p == '/')) || (*p != '/' && *p != '?' && *p != '#')))
        return false;
    for (const char* q = p; q != end; ++q)
        if (static_cast<unsigned char>(*q) <= 32 || *q == '\\' || *q == 127)
            return false;
    const int n = SDL_asprintf(&out->name, "%.*s:%u", int(host_end - url), url, port);
    if (n < 0)
        return false;
    out->len = uint32_t(n);
    for (char* q = out->name; *q; ++q)
        *q = char(SDL_tolower(static_cast<unsigned char>(*q)));
    return true;
}
bool permitted(InlayNet* net, const char* url, size_t len, bool ws) {
    NetOrigin normalized{};
    if (!origin(url, len, false, &normalized)) {
        if (net->policy.denied)
            net->policy.denied({url, uint32_t(len), false}, net->policy.user_data);
        return false;
    }
    bool ok = false;
    for (uint32_t i = 0; i < net->policy.origin_count; ++i)
        if (!std::strcmp(net->origins[i].name, normalized.name)) {
            ok = true;
            break;
        }
    ok = ok && (normalized.name[0] == 'w') == ws;
    SDL_free(normalized.name);
    if (!ok && net->policy.denied)
        net->policy.denied({url, uint32_t(len), false}, net->policy.user_data);
    return ok;
}
int SDLCALL transfer(void* opaque) {
    auto* r = static_cast<NetRequest*>(opaque);
    inlay_net_transfer(r);
    SDL_SetAtomicInt(&r->finished, 1);
    return 0;
}
void release(NetRequest* r) {
    if (r->worker)
        SDL_WaitThread(r->worker, nullptr);
    while (r->first) {
        auto* cmd = r->first;
        r->first = cmd->next;
        SDL_free(cmd);
    }
    if (r->mutex)
        SDL_DestroyMutex(r->mutex);
    SDL_free(r->url);
    SDL_free(r->method);
    SDL_free(r->headers);
    SDL_free(r->body);
    SDL_free(r);
}
char* copy_string(JSContext* js, JSValueConst val) {
    size_t len = 0;
    const char* data = JS_ToCStringLen(js, &len, val);
    if (!data)
        return nullptr;
    char* copy = std::strlen(data) == len && len <= max_body ? SDL_strdup(data) : nullptr;
    JS_FreeCString(js, data);
    return copy;
}
bool headers_valid(const char* headers) {
    const char* p = headers;
    while (*p) {
        const char* colon = std::strchr(p, ':');
        if (!colon || colon == p)
            return false;
        for (auto* q = p; q < colon; ++q)
            if (!SDL_isalnum(*q) && !std::strchr("!#$%&'*+-.^_\x60|~", *q))
                return false;
        const char* blocked[] = {"host",    "content-length",      "transfer-encoding", "connection",
                                 "upgrade", "proxy-authorization", "proxy-connection"};
        for (const char* name : blocked)
            if (std::strlen(name) == size_t(colon - p) && !SDL_strncasecmp(name, p, size_t(colon - p)))
                return false;
        p = colon + 1;
        while (*p && *p != '\r') {
            if (static_cast<unsigned char>(*p) < 32 && *p != '\t')
                return false;
            ++p;
        }
        if (*p != '\r' || p[1] != '\n')
            return false;
        p += 2;
    }
    return true;
}
JSValue start(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    auto* net = inlay_ui_ext(s)->net;
    if (!net || inlay_ui_ext(s)->host_surface || argc != 5)
        return JS_ThrowTypeError(js, "network is unavailable during staged render");
    if (net->count >= net->policy.max_connections)
        return JS_ThrowRangeError(js, "network connection budget reached");
    NetRequest* r = static_cast<NetRequest*>(SDL_calloc(1, sizeof(NetRequest)));
    if (!r)
        return JS_ThrowOutOfMemory(js);
    r->net = net;
    r->websocket = JS_ToBool(js, argv[0]) == 1;
    r->url = copy_string(js, argv[1]);
    r->method = copy_string(js, argv[2]);
    r->headers = copy_string(js, argv[3]);
    size_t bytes = 0;
    const uint8_t* data = JS_GetUint8Array(js, &bytes, argv[4]);
    if (!data && JS_HasException(js)) {
        release(r);
        return JS_EXCEPTION;
    }
    if (!r->url || !r->method || !r->headers || bytes > max_body ||
        !permitted(net, r->url, std::strlen(r->url), r->websocket) || !headers_valid(r->headers) ||
        !r->method[0] || std::strspn(r->method, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::strlen(r->method) ||
        !std::strcmp(r->method, "CONNECT") || !std::strcmp(r->method, "TRACE") ||
        !std::strcmp(r->method, "TRACK")) {
        release(r);
        return JS_ThrowTypeError(js, "network URL, origin or request options denied");
    }
    if (bytes) {
        r->body = SDL_malloc(bytes);
        if (!r->body) {
            release(r);
            return JS_ThrowOutOfMemory(js);
        }
        std::memcpy(r->body, data, bytes);
        r->bytes = uint32_t(bytes);
    }
    r->id = ++net->next_id;
    if (!r->id)
        r->id = ++net->next_id;
    r->mutex = SDL_CreateMutex();
    if (r->mutex)
        r->worker = SDL_CreateThread(transfer, "inlay-net", r);
    if (!r->worker) {
        release(r);
        return JS_ThrowInternalError(js, "network worker unavailable");
    }
    r->next = net->active;
    net->active = r;
    ++net->count;
    return JS_NewUint32(js, r->id);
}
JSValue command(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    uint32_t id = 0;
    int32_t kind = 0;
    if (argc != 3 || JS_ToUint32(js, &id, argv[0]) || JS_ToInt32(js, &kind, argv[1]) ||
        !inlay_ui_ext(s)->net || kind < 0 || kind > 3)
        return JS_ThrowTypeError(js, "invalid network command");
    auto* r = inlay_ui_ext(s)->net->active;
    while (r && r->id != id)
        r = r->next;
    if (!r)
        return JS_UNDEFINED;
    if (!kind) {
        SDL_SetAtomicInt(&r->cancelled, 1);
        return JS_UNDEFINED;
    }
    size_t len = 0;
    auto* data = JS_GetUint8Array(js, &len, argv[2]);
    if (!data && JS_HasException(js))
        return JS_EXCEPTION;
    if (!r->websocket || len > max_body)
        return JS_ThrowRangeError(js, "invalid WebSocket frame");
    SDL_LockMutex(r->mutex);
    if (len + sizeof(NetSend) > max_body - r->queued_bytes) {
        SDL_UnlockMutex(r->mutex);
        return JS_ThrowRangeError(js, "WebSocket send budget reached");
    }
    auto* item = static_cast<NetSend*>(SDL_malloc(sizeof(NetSend) + len));
    if (!item) {
        SDL_UnlockMutex(r->mutex);
        return JS_ThrowOutOfMemory(js);
    }
    item->next = nullptr;
    item->kind = kind;
    item->bytes = uint32_t(len);
    if (len)
        std::memcpy(item->data(), data, len);
    if (r->last)
        r->last->next = item;
    else
        r->first = item;
    r->last = item;
    r->queued_bytes += sizeof(NetSend) + len;
    SDL_UnlockMutex(r->mutex);
    return JS_UNDEFINED;
}
JSValue codec(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc != 1)
        return JS_ThrowTypeError(js, "expected UTF-8 string or bytes");
    if (JS_IsString(argv[0])) {
        size_t n;
        const char* p = JS_ToCStringLen(js, &n, argv[0]);
        if (!p)
            return JS_EXCEPTION;
        auto result = JS_NewUint8ArrayCopy(js, reinterpret_cast<const uint8_t*>(p), n);
        JS_FreeCString(js, p);
        return result;
    }
    size_t n;
    const auto* p = JS_GetUint8Array(js, &n, argv[0]);
    return p ? JS_NewStringLen(js, reinterpret_cast<const char*>(p), n) : JS_EXCEPTION;
}
#include "inlay_net_script.inc"
} // namespace

bool inlay_net_redirect(NetRequest* r, const char* next, uint32_t code) {
    NetOrigin before{}, after{};
    bool ok = origin(r->url, std::strlen(r->url), false, &before) &&
              origin(next, std::strlen(next), false, &after) && !std::strcmp(before.name, after.name);
    SDL_free(before.name);
    SDL_free(after.name);
    if (!ok) {
        if (r->net->policy.denied)
            inlay_net_emit(r, NetDenied, next, std::strlen(next));
        return false;
    }
    char* url = SDL_strdup(next);
    if (!url)
        return false;
    SDL_free(r->url);
    r->url = url;
    if ((code == 303 && std::strcmp(r->method, "HEAD")) ||
        ((code == 301 || code == 302) && !std::strcmp(r->method, "POST"))) {
        char* get = SDL_strdup("GET");
        if (!get)
            return false;
        SDL_free(r->method);
        r->method = get;
        r->bytes = 0;
    }
    return true;
}
bool inlay_net_emit(NetRequest* r, NetEvent event, const void* data, size_t bytes) {
    if (bytes > max_payload)
        return false;
    while (!SDL_GetAtomicInt(&r->cancelled)) {
        const auto status = inlay_inbox_post(r->net->inbox, event, r->id, data, uint32_t(bytes));
        if (status == INLAY_INBOX_OK)
            return true;
        if (status != INLAY_INBOX_FULL)
            return false;
        SDL_Delay(1);
    }
    return false;
}
NetSend* inlay_net_pop_send(NetRequest* r) {
    SDL_LockMutex(r->mutex);
    auto* item = r->first;
    if (item) {
        r->first = item->next;
        if (!r->first)
            r->last = nullptr;
        r->queued_bytes -= sizeof(NetSend) + item->bytes;
    }
    SDL_UnlockMutex(r->mutex);
    return item;
}
bool inlay_net_install(InlaySurface* s, JSValueConst global) {
    auto* owner = inlay_ui_ext(s)->host_surface ? inlay_ui_ext(s)->host_surface : s;
    if (!inlay_ui_ext(owner)->net)
        return true;
    JS_SetPropertyStr(s->js, global, "__inlayNetStart", JS_NewCFunction(s->js, start, "start", 5));
    JS_SetPropertyStr(s->js, global, "__inlayNetCommand", JS_NewCFunction(s->js, command, "command", 3));
    JS_SetPropertyStr(s->js, global, "__inlayNetCodec", JS_NewCFunction(s->js, codec, "codec", 1));
    auto result = JS_Eval(s->js, net_script, sizeof(net_script) - 1, "inlay:net", JS_EVAL_TYPE_GLOBAL);
    bool ok = !JS_IsException(result);
    JS_FreeValue(s->js, result);
    return ok;
}
void inlay_net_shutdown(InlaySurface* s) {
    auto* net = inlay_ui_ext(s)->net;
    if (!net)
        return;
    for (auto* r = net->active; r; r = r->next)
        SDL_SetAtomicInt(&r->cancelled, 1);
    if (net->inbox)
        inlay_inbox_close(net->inbox);
    while (net->active) {
        auto* r = net->active;
        net->active = r->next;
        release(r);
    }
    for (uint32_t i = 0; i < net->policy.origin_count; ++i)
        SDL_free(net->origins[i].name);
    SDL_free(net->origins);
    if (net->inbox)
        inlay_inbox_destroy(net->inbox);
    SDL_free(net);
    inlay_ui_ext(s)->net = nullptr;
}
void inlay_net_retire_vm(InlaySurface* s) {
    auto* net = inlay_ui_ext(s)->net;
    for (auto* r = net->active; r; r = r->next)
        SDL_SetAtomicInt(&r->cancelled, 1);
    net->needs_activation = true;
}
void inlay_net_pump(InlaySurface* s) {
    auto* net = inlay_ui_ext(s)->net;
    const bool activate = net->needs_activation;
    net->needs_activation = false;
    for (auto** slot = &net->active; *slot;) {
        auto* r = *slot;
        if (!SDL_GetAtomicInt(&r->finished)) {
            slot = &r->next;
            continue;
        }
        *slot = r->next;
        --net->count;
        release(r);
    }
    if (!activate && !inlay_inbox_pending(net->inbox))
        return;
    const auto begin = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(s);
    JSValue global = JS_GetGlobalObject(s->js);
    JSValue fn = JS_GetPropertyStr(s->js, global, "__inlayNetDeliver");
    JS_FreeValue(s->js, global);
    bool ok = JS_IsFunction(s->js, fn);
    if (activate && ok) {
        auto result = JS_Call(s->js, fn, JS_UNDEFINED, 0, nullptr);
        ok = !JS_IsException(result);
        JS_FreeValue(s->js, result);
    }
    uint8_t stack[4096];
    uint8_t* mem = stack;
    size_t cap = sizeof(stack);
    for (uint32_t n = 0; ok && n < 32; ++n) {
        InlayInboxMessage msg{};
        auto status = inlay_inbox_take(net->inbox, &msg, mem, uint32_t(cap));
        if (status == INLAY_INBOX_BUFFER_TOO_SMALL) {
            if (mem != stack)
                SDL_free(mem);
            cap = msg.payload_size;
            mem = static_cast<uint8_t*>(SDL_malloc(cap));
            if (!mem) {
                ok = false;
                break;
            }
            status = inlay_inbox_take(net->inbox, &msg, mem, uint32_t(cap));
        }
        if (status != INLAY_INBOX_OK)
            break;
        if (msg.kind == NetDenied) {
            net->policy.denied({reinterpret_cast<const char*>(mem), msg.payload_size, false},
                               net->policy.user_data);
            continue;
        }
        const bool binary = msg.kind == NetBody || msg.kind == NetBinary;
        JSValue args[] = {JS_NewUint32(s->js, msg.id), JS_NewUint32(s->js, msg.kind),
                          binary ? JS_NewUint8ArrayCopy(s->js, mem, msg.payload_size)
                                 : JS_NewStringLen(s->js, reinterpret_cast<char*>(mem), msg.payload_size)};
        auto result = JS_Call(s->js, fn, JS_UNDEFINED, 3, args);
        ok = !JS_IsException(result);
        JS_FreeValue(s->js, result);
        JS_FreeValue(s->js, args[2]);
    }
    if (mem != stack)
        SDL_free(mem);
    JS_FreeValue(s->js, fn);
    if (ok)
        inlay_ui_rebuild(s, false);
    inlay_ui_finish_tick_ex(s, begin, true);
}
extern "C" {
INLAY_API bool inlay_net_pending(const InlaySurface* s) {
    const auto* net = s ? inlay_ui_ext(s)->net : nullptr;
    return net && (net->count || inlay_inbox_pending(net->inbox));
}
INLAY_API InlayNetPolicy inlay_net_policy_default(void) {
    return {sizeof(InlayNetPolicy), nullptr, 0, 32, 30000, nullptr, nullptr};
}
INLAY_API bool inlay_net_attach(InlaySurface* s, const InlayNetPolicy* policy) {
    InlayNetPolicy p = inlay_net_policy_default();
    if (!s || s->desc.sandbox || s->loaded || inlay_ui_ext(s)->net || !policy || !inlay_read_abi_struct(policy, &p) ||
        !p.origins || !p.origin_count || !p.max_connections || !p.timeout_ms || p.timeout_ms > INT32_MAX)
        return false;
    auto* net = static_cast<InlayNet*>(SDL_calloc(1, sizeof(InlayNet)));
    if (!net)
        return false;
    net->origins = static_cast<NetOrigin*>(SDL_calloc(p.origin_count, sizeof(NetOrigin)));
    if (!net->origins) {
        SDL_free(net);
        return false;
    }
    net->needs_activation = true;
    net->policy = p;
    net->policy.origins = nullptr;
    inlay_ui_ext(s)->net = net;
    for (uint32_t i = 0; i < p.origin_count; ++i) {
        auto o = p.origins[i];
        if (!o.chars || !origin(o.chars, o.length, true, &net->origins[i])) {
            inlay_net_shutdown(s);
            return false;
        }
    }
    auto d = inlay_inbox_desc_default();
    static const uint32_t wake = SDL_RegisterEvents(1);
    if (!wake) {
        inlay_net_shutdown(s);
        return false;
    }
    d.wake_event_type = wake;
    d.max_bytes = max_payload * 4;
    net->inbox = inlay_inbox_create(&d);
    if (!net->inbox) {
        inlay_net_shutdown(s);
        return false;
    }
    return true;
}
INLAY_API bool inlay_net_attach_manifest(InlaySurface* s, EtchStr json) {
    if (!s || s->desc.sandbox || !json.chars || !json.length || s->loaded)
        return false;
    if (!inlay_ui_ensure_parse_vm(s))
        return false;
    JSContext* js = s->js;
    auto root = inlay_ui_parse_json(s, json, uint32_t(max_payload));
    JSValue perms = JS_UNDEFINED, list = JS_UNDEFINED;
    bool ok = JS_IsObject(root) && !JS_IsArray(root);
    if (ok) {
        perms = JS_GetPropertyStr(js, root, "permissions");
        ok = JS_IsUndefined(perms) || JS_IsObject(perms);
    }
    if (ok && !JS_IsUndefined(perms))
        list = JS_GetPropertyStr(js, perms, "net");
    if (ok && !JS_IsUndefined(list)) {
        int64_t length = 0;
        ok = JS_IsArray(list) && JS_GetLength(js, list, &length) == 0 && length >= 0 && length <= UINT32_MAX;
        uint32_t count = ok ? uint32_t(length) : 0;
        auto* origins = static_cast<EtchStr*>(SDL_calloc(count, sizeof(EtchStr)));
        if (count && !origins)
            ok = false;
        for (uint32_t i = 0; ok && i < count; ++i) {
            auto v = JS_GetPropertyUint32(js, list, i);
            size_t len = 0;
            origins[i].chars = JS_IsString(v) ? JS_ToCStringLen(js, &len, v) : nullptr;
            ok = origins[i].chars && len <= UINT32_MAX;
            origins[i].length = uint32_t(len);
            JS_FreeValue(js, v);
        }
        if (ok && count) {
            auto p = inlay_net_policy_default();
            p.origins = origins;
            p.origin_count = count;
            ok = inlay_net_attach(s, &p);
        }
        if (origins)
            for (uint32_t i = 0; i < count; ++i)
                if (origins[i].chars)
                    JS_FreeCString(js, origins[i].chars);
        SDL_free(origins);
    }
    if (JS_HasException(js))
        JS_FreeValue(js, JS_GetException(js));
    JS_FreeValue(js, list);
    JS_FreeValue(js, perms);
    JS_FreeValue(js, root);
    return ok;
}
}
