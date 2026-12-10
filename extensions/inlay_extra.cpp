#include "inlay_extra_c.h"
#include <inlay/inlay_c.h>
#include <SDL3/SDL.h>
#include <mutex>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

struct InlayExtraTicket {
    std::atomic_uint refs{2}; // Owner list and backend completion.
    std::atomic_bool cancelled{false}, ready{false};
    InlayExtraTicket* next = nullptr;
    uint32_t id = 0, wake_event_type = 0;
    int ingress = -1;
    const char* share_json = nullptr;
    InlayExtraCapability cap{};
    InlayExtraRelease cleanup=nullptr;
    void* resource=nullptr;
    InlayExtraStatus status = INLAY_EXTRA_OK;
    char* json = nullptr;
    size_t length = 0;
};
struct InlayExtra {
    InlaySurface* surface;
    InlayExtraHost host;
    InlayExtraTicket *pending, *leases;
    InlayExtra* next;
    SDL_ThreadID owner;
    uint32_t lease_count;
};

namespace {
std::mutex owners_lock;
InlayExtra* owners=nullptr;
bool on_owner(InlayExtra* x) {return x && x->owner==SDL_GetCurrentThreadID();}
constexpr const char* names[] = {"extra.share","extra.pickPhoto","extra.pickFile","extra.deepLink",
                                  "extra.notify","extra.pushToken","extra.biometric"};
static_assert(sizeof(names)/sizeof(names[0]) == INLAY_EXTRA_CAPABILITY_COUNT);
constexpr char module[] = R"JS(
export const share = (v=null) => request('extra.share',v);
export const pickPhotos = () => request('extra.pickPhoto',null);
export const pickFile = () => request('extra.pickFile',null);
export const releasePick = (result) => request('extra.releasePick',result.lease);
export const nextDeepLink = () => request('extra.deepLink',null);
export const notify = (v=null) => request('extra.notify',v);
export const pushToken = () => request('extra.pushToken',null);
export const authenticateBiometric = () => request('extra.biometric',null);
)JS";
EtchStr str(const char* p) { return {p,static_cast<uint32_t>(std::strlen(p)),false}; }
const char* error_json(InlayExtraStatus s) {
    switch (s) {
    case INLAY_EXTRA_DENIED: return "{\"code\":\"permission_denied\"}";
    case INLAY_EXTRA_UNSUPPORTED: return "{\"code\":\"unsupported\"}";
    case INLAY_EXTRA_CANCELLED: return "{\"code\":\"cancelled\"}";
    case INLAY_EXTRA_INVALID: return "{\"code\":\"invalid_argument\"}";
    case INLAY_EXTRA_BUSY: return "{\"code\":\"busy\"}";
    default: return "{\"code\":\"backend_failed\"}";
    }
}
void drop(InlayExtraTicket* t) {
    if (t->refs.fetch_sub(1,std::memory_order_acq_rel)==1) {
        if(t->cleanup)t->cleanup(t->resource);
        std::free(t->json);
        delete t;
    }
}
void cancel(InlayExtra* x,InlayExtraTicket* t) {
    t->cancelled.store(true,std::memory_order_release);
    if (!t->ready.load(std::memory_order_acquire)) {
        if(t->ingress >= 0) drop(t); // Owner also holds the event-producer reference.
        else if(x->host.cancel) x->host.cancel(x->host.user,t);
    }
    drop(t);
}
} // namespace

uint32_t inlay_extra_compiled_capabilities(void) {
    return
        (INLAY_EXTRA_ENABLE_SHARE?INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE):0u) |
        (INLAY_EXTRA_ENABLE_PICKER?(INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_PHOTO)|INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_FILE)):0u) |
        (INLAY_EXTRA_ENABLE_DEEP_LINK?INLAY_EXTRA_BIT(INLAY_EXTRA_DEEP_LINK):0u) |
        (INLAY_EXTRA_ENABLE_NOTIFICATIONS?(INLAY_EXTRA_BIT(INLAY_EXTRA_LOCAL_NOTIFICATION)|INLAY_EXTRA_BIT(INLAY_EXTRA_PUSH_TOKEN)):0u) |
        (INLAY_EXTRA_ENABLE_BIOMETRIC?INLAY_EXTRA_BIT(INLAY_EXTRA_BIOMETRIC):0u);
}

InlayExtra* inlay_extra_attach(InlaySurface* surface,const InlayExtraHost* h) {
    if (!surface || !h || h->struct_size<sizeof(InlayExtraHost) ||
        (h->wake_event_type && (h->wake_event_type<SDL_EVENT_USER || h->wake_event_type>=SDL_EVENT_LAST))) return nullptr;
    std::lock_guard<std::mutex> lock(owners_lock);
    for(auto* owner=owners;owner;owner=owner->next)if(owner->surface==surface)return nullptr;
    auto* x=new(std::nothrow) InlayExtra{surface,*h,nullptr,nullptr,nullptr,SDL_GetCurrentThreadID(),0};
    if (!x) return nullptr;
    x->host.capabilities &= inlay_extra_compiled_capabilities();
    for (const char* name:names) {
        if (!inlay_surface_allow_async_action(surface,str(name))) {delete x;return nullptr;}
    }
    if (!inlay_surface_allow_async_action(surface,str("extra.releasePick"))) {delete x;return nullptr;}
    if (!inlay_surface_register_module(surface,str("inlay:extra"),str(module))) {delete x;return nullptr;}
    x->next=owners;owners=x;
    return x;
}

bool inlay_extra_handle(InlayExtra* x,const InlayAsyncActionEvent* e) {
    if (!on_owner(x) || !e || e->struct_size<sizeof(*e) || !e->request_id) return false;
    if (e->kind==INLAY_ASYNC_ACTION_CANCEL) {
        for (auto** link=&x->pending;*link;link=&(*link)->next) {
            auto* t=*link;
            if (t->id==e->request_id) {*link=t->next;cancel(x,t);return true;}
        }
        return false;
    }
    if (e->kind!=INLAY_ASYNC_ACTION_START || !e->name.chars) return false;
    if(e->name.length==sizeof("extra.releasePick")-1 && !std::memcmp(e->name.chars,"extra.releasePick",sizeof("extra.releasePick")-1)) {
        uint32_t id=0;
        bool valid=e->payload_json.chars && e->payload_json.length && e->payload_json.length<=10;
        for(size_t j=0;valid && j<e->payload_json.length;++j) {
            const unsigned digit=unsigned(e->payload_json.chars[j]-'0');
            valid=digit<10 && id<=(UINT32_MAX-digit)/10;
            if(valid)id=id*10+digit;
        }
        bool released=false;
        if(valid && id)for(auto** link=&x->leases;*link;link=&(*link)->next) {
            auto* t=*link;
            if(t->id==id){*link=t->next;drop(t);--x->lease_count;released=true;break;}
        }
        inlay_surface_complete_async_action(x->surface,e->request_id,valid,
            str(valid?(released?"true":"false"):error_json(INLAY_EXTRA_INVALID)));
        return true;
    }
    unsigned i=0;
    for (;i<INLAY_EXTRA_CAPABILITY_COUNT;++i) {
        if (std::strlen(names[i])==e->name.length && !std::memcmp(names[i],e->name.chars,e->name.length)) break;
    }
    if (i==INLAY_EXTRA_CAPABILITY_COUNT) return false;
    for(auto* t=x->pending;t;t=t->next) if(t->id==e->request_id) return true;
    const auto cap=static_cast<InlayExtraCapability>(i);
    const bool ingress=(cap==INLAY_EXTRA_DEEP_LINK || cap==INLAY_EXTRA_PUSH_TOKEN) && x->host.accept_incoming;
    InlayExtraStatus s=INLAY_EXTRA_OK;
    if (!(x->host.capabilities & INLAY_EXTRA_BIT(i)) || (!ingress && !x->host.start)) s=INLAY_EXTRA_UNSUPPORTED;
    else if (!x->host.authorize || !x->host.authorize(x->host.user,cap,e->payload_json.chars,e->payload_json.length))
        s=INLAY_EXTRA_DENIED;
    auto* t=s==INLAY_EXTRA_OK?new(std::nothrow) InlayExtraTicket:nullptr;
    if (!t) {
        inlay_surface_complete_async_action(x->surface,e->request_id,false,str(error_json(s)));
        return true;
    }
    t->cap=cap;t->id=e->request_id;t->wake_event_type=x->host.wake_event_type;t->next=x->pending;x->pending=t;
    if(ingress)t->ingress=static_cast<int>(cap);
    else x->host.start(x->host.user,cap,t,e->payload_json.chars,e->payload_json.length);
    return true;
}

void inlay_extra_ticket_retain(InlayExtraTicket* t) {if(t)t->refs.fetch_add(1,std::memory_order_relaxed);}
void inlay_extra_ticket_release(InlayExtraTicket* t) {if(t)drop(t);}
void inlay_extra_finish_share(InlayExtraTicket* t,InlayExtraShareOutcome outcome) {
    if(!t)return;
    if(t->cap==INLAY_EXTRA_SHARE)switch(outcome){
    case INLAY_EXTRA_SHARE_PRESENTATION_REQUESTED:t->share_json="{\"outcome\":\"presentation_requested\"}";break;
    case INLAY_EXTRA_SHARE_TARGET_SELECTED:t->share_json="{\"outcome\":\"target_selected\"}";break;
    case INLAY_EXTRA_SHARE_COMPLETED:t->share_json="{\"outcome\":\"completed\"}";break;
    }
    inlay_extra_finish(t,t->share_json?INLAY_EXTRA_OK:INLAY_EXTRA_INVALID,nullptr,0);
}
void inlay_extra_finish_pick(InlayExtraTicket* t,const char* path,size_t n,InlayExtraRelease cleanup,void* resource) {
    if(!t){if(cleanup)cleanup(resource);return;}
    t->cleanup=cleanup;t->resource=resource;
    const bool pick=t->cap==INLAY_EXTRA_PICK_PHOTO || t->cap==INLAY_EXTRA_PICK_FILE;
    inlay_extra_finish(t,pick && path && n?INLAY_EXTRA_OK:INLAY_EXTRA_INVALID,path,n);
}

void inlay_extra_finish(InlayExtraTicket* t,InlayExtraStatus status,const char* value,size_t n) {
    if (!t) return;
    if(t->cap==INLAY_EXTRA_SHARE && status==INLAY_EXTRA_OK && !t->share_json)status=INLAY_EXTRA_INVALID;
    if((t->cap==INLAY_EXTRA_PICK_PHOTO || t->cap==INLAY_EXTRA_PICK_FILE) && status==INLAY_EXTRA_OK && (!value || !n))
        status=INLAY_EXTRA_INVALID;
    // Use a small upper bound for user-selected path/text results, never file contents.
    if ((!value && n) || n>1024u*1024u) status=INLAY_EXTRA_INVALID;
    if (!t->cancelled.load(std::memory_order_acquire) && status==INLAY_EXTRA_OK && value) {
        size_t bytes=2;
        for(size_t i=0;i<n;++i) {
            auto c=static_cast<unsigned char>(value[i]);
            bytes+=c<0x20?6u:(c=='"' || c=='\\'?2u:1u);
        }
        t->json=static_cast<char*>(std::malloc(bytes+1));
        if (!t->json) status=INLAY_EXTRA_FAILED;
        else {
            char* p=t->json;*p++='"';
            constexpr char hex[]="0123456789abcdef";
            for(size_t i=0;i<n;++i) {
                auto c=static_cast<unsigned char>(value[i]);
                if(c<0x20){*p++='\\';*p++='u';*p++='0';*p++='0';*p++=hex[c>>4];*p++=hex[c&15];}
                else {if(c=='"' || c=='\\')*p++='\\';*p++=value[i];}
            }
            *p++='"';*p=0;t->length=bytes;
        }
    }
    t->status=status;t->ready.store(true,std::memory_order_release);
    if(t->wake_event_type && !t->cancelled.load(std::memory_order_acquire)) {
        SDL_Event event{};event.type=t->wake_event_type;SDL_PushEvent(&event);
    }
    drop(t);
}

bool inlay_extra_cancelled(const InlayExtraTicket* t) {
    return !t || t->cancelled.load(std::memory_order_acquire);
}

bool inlay_extra_deliver(InlayExtra* x,InlayExtraCapability cap,const char* value,size_t n) {
    if(!on_owner(x) || (cap!=INLAY_EXTRA_DEEP_LINK && cap!=INLAY_EXTRA_PUSH_TOKEN) ||
       !x->host.accept_incoming || !value || !n || n>65536 || std::memchr(value,0,n)) return false;
    InlayExtraTicket* oldest=nullptr;
    for(auto* t=x->pending;t;t=t->next)
        if(t->ingress==static_cast<int>(cap) && !t->ready.load(std::memory_order_acquire)) oldest=t;
    if(!oldest || !x->host.accept_incoming(x->host.user,cap,value,n))return false;
    inlay_extra_finish(oldest,INLAY_EXTRA_OK,value,n);return true;
}

size_t inlay_extra_drain(InlayExtra* x) {
    if(!on_owner(x))return 0;
    size_t done=0;
    for(auto** link=&x->pending;*link;) {
        auto* t=*link;
        if(!t->ready.load(std::memory_order_acquire)){link=&t->next;continue;}
        *link=t->next;
        bool ok=t->status==INLAY_EXTRA_OK;
        char* boxed=nullptr;
        if(ok && (t->cap==INLAY_EXTRA_PICK_PHOTO || t->cap==INLAY_EXTRA_PICK_FILE)) {
            if(t->cleanup && x->lease_count>=16){t->status=INLAY_EXTRA_BUSY;ok=false;}
            else if(SDL_asprintf(&boxed,"{\"locator\":%s,\"lease\":%u}",t->json,t->cleanup?t->id:0u)<0) {
                t->status=INLAY_EXTRA_FAILED;ok=false;
            }
        }
        const char* result=!ok?error_json(t->status):boxed?boxed:t->share_json?t->share_json:t->json?t->json:"null";
        const bool settled=inlay_surface_complete_async_action(x->surface,t->id,ok,str(result));
        SDL_free(boxed);
        if(!settled && ok)inlay_surface_complete_async_action(x->surface,t->id,false,str(error_json(INLAY_EXTRA_FAILED)));
        if(settled && ok && t->cleanup){t->next=x->leases;x->leases=t;++x->lease_count;}
        else drop(t);
        ++done;
    }
    return done;
}
void inlay_extra_destroy(InlayExtra* x) {
    if(!on_owner(x))return;
    while(x->pending) {
        auto* t=x->pending;x->pending=t->next;
        inlay_surface_complete_async_action(x->surface,t->id,false,str(error_json(INLAY_EXTRA_CANCELLED)));
        cancel(x,t);
    }
    inlay_surface_unregister_module(x->surface,str("inlay:extra"));
    while(x->leases){auto* t=x->leases;x->leases=t->next;drop(t);}
    {
        std::lock_guard<std::mutex> lock(owners_lock);
        for(auto** p=&owners;*p;p=&(*p)->next)if(*p==x){*p=x->next;break;}
    }
    delete x;
}
