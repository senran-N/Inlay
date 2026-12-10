#pragma once
#include <inlay/inlay_net_c.h>
#include <SDL3/SDL.h>
struct InlayNet;
enum NetEvent : uint32_t {
    NetHeaders = 1,
    NetBody,
    NetEnd,
    NetError,
    NetOpen,
    NetText,
    NetBinary,
    NetClose,
    NetDenied
};
struct NetSend {
    NetSend* next;
    uint32_t bytes;
    int kind;
    unsigned char* data() { return reinterpret_cast<unsigned char*>(this + 1); }
};
struct NetOrigin {
    char* name;
    uint32_t len;
};
struct NetRequest {
    NetRequest* next;
    InlayNet* net;
    uint32_t id;
    bool websocket;
    char* url;
    char* method;
    char* headers;
    void* body;
    uint32_t bytes;
    SDL_Thread* worker;
    SDL_AtomicInt cancelled, finished;
    SDL_Mutex* mutex;
    NetSend* first;
    NetSend* last;
    size_t queued_bytes;
};
struct InlayNet {
    InlayNetPolicy policy;
    NetOrigin* origins;
    InlayInbox* inbox;
    NetRequest* active;
    uint32_t next_id, count;
    bool needs_activation;
};
bool inlay_net_emit(NetRequest* r, NetEvent event, const void* data, size_t bytes);
NetSend* inlay_net_pop_send(NetRequest* r);
bool inlay_net_redirect(NetRequest* r, const char* next, uint32_t code);
void inlay_net_transfer(NetRequest* r);
void inlay_net_pump(InlaySurface*);
void inlay_net_shutdown(InlaySurface*);
