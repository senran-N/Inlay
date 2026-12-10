#include "inlay_extra_c.h"
#include <inlay/inlay_c.h>
#include <cstdio>
#include <cstring>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
static size_t private_bytes() {
    PROCESS_MEMORY_COUNTERS_EX p{};p.cb=sizeof(p);
    return GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&p),p.cb)?p.PrivateUsage:0;
}
static unsigned thread_count() {
    HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(h==INVALID_HANDLE_VALUE)return 0;
    THREADENTRY32 e{};e.dwSize=sizeof(e);unsigned count=0;
    if(Thread32First(h,&e)) do {count+=e.th32OwnerProcessID==GetCurrentProcessId()?1u:0u;} while(Thread32Next(h,&e));
    CloseHandle(h);return count;
}
#endif

namespace {
struct Mock {
    unsigned audits=0,starts=0,cancels=0;
    bool allow=false;
    InlayExtraTicket* jobs[16]{};
};
bool audit(void* u,InlayExtraCapability,const char*,size_t) {auto* m=static_cast<Mock*>(u);++m->audits;return m->allow;}
bool accept(void*,InlayExtraCapability,const char* value,size_t n) {
    constexpr char allowed[]="https://example.invalid/app/";
    return n>=sizeof(allowed)-1 && !std::memcmp(value,allowed,sizeof(allowed)-1);
}
void start(void* u,InlayExtraCapability,InlayExtraTicket* t,const char*,size_t) {
    auto* m=static_cast<Mock*>(u);if(m->starts<16)m->jobs[m->starts++]=t;
}
void cancel(void* u,InlayExtraTicket*) {++static_cast<Mock*>(u)->cancels;}
bool check(bool yes,const char* what) {std::printf("%s %s\n",yes?"PASS":"FAIL",what);return yes;}
}
int main() {
    auto cd=etch_context_desc_default();cd.headless=true;cd.enable_os_a11y=false;
    auto* ctx=etch_create_context(&cd);
    if(!ctx){std::fputs("Etch headless context unavailable\n",stderr);return 1;}
    auto* s=inlay_surface_create(ctx,nullptr);
    Mock m;
    auto native=inlay_extra_native_host();
    bool ok=check(native.authorize==nullptr,"native adapter has no implicit grant");
    InlayExtraHost h{sizeof(h),INLAY_EXTRA_BIT(INLAY_EXTRA_SHARE)|INLAY_EXTRA_BIT(INLAY_EXTRA_PICK_PHOTO)|INLAY_EXTRA_BIT(INLAY_EXTRA_DEEP_LINK),audit,start,cancel,&m,accept,0};
#ifdef _WIN32
    const unsigned threads_before=thread_count();const size_t bytes_before=private_bytes();
#endif
    auto* x=inlay_extra_attach(s,&h);
#ifdef _WIN32
    const size_t bytes_after=private_bytes();const unsigned threads_after=thread_count();
    const size_t growth=bytes_after>bytes_before?bytes_after-bytes_before:0;
    std::printf("attached idle: private bytes before=%zu after=%zu delta=%zu, threads before=%u after=%u\n",bytes_before,bytes_after,growth,threads_before,threads_after);
    ok&=check(bytes_before!=0 && bytes_after!=0 && growth<=512u*1024u && threads_before!=0 && threads_after<=threads_before,
              "idle attach stays within 512 KiB and adds no thread");
#endif
    ok&=check(x!=nullptr,"explicit host registration");
    ok&=check(!inlay_extra_attach(s,&h),"second registration cannot replace another surface owner");
    unsigned releases=0;
    constexpr char script[]=R"JS(
import {share,pickPhotos,releasePick,authenticateBiometric,nextDeepLink} from 'inlay:extra';
let pending,photo;
export function render(){return <Text>{state.last||'idle'}</Text>;}
globalThis.onEvent=function(n,v){
 if(n==='cancel'){pending.cancel();return;}
 pending=n==='release'?releasePick(photo):n==='photo'?pickPhotos():n==='other'?authenticateBiometric():n==='link'?nextDeepLink():share(v);
 pending.then(r=>{if(n==='photo')photo=r;state.last=r && typeof r==='object'?(r.outcome||r.locator):String(r);state.count=(state.count||0)+1;},
              e=>{state.last=e.code||e.name;});
}
)JS";
    ok&=check(inlay_surface_set_script(s,{script,sizeof(script)-1,true}),"TSX app imported inlay:extra");
    if(!ok){auto err=inlay_surface_error(s);std::fprintf(stderr,"%.*s\n",int(err.length),err.chars?err.chars:"");}
    const auto trigger=[&](const char* n) {
        return inlay_surface_dispatch(s,{n,uint32_t(std::strlen(n)),false},ETCH_STR_LIT("\"sample\""));
    };
    const auto handle=[&]{
        auto ev=inlay_surface_poll_async_action(s);
        return inlay_extra_handle(x,&ev);
    };
    const auto last=[&](const char* v){auto st=inlay_surface_state_json(s);return st.chars && std::strstr(st.chars,v)!=nullptr;};
    if(ok) {
        ok&=check(trigger("other") && handle() && last("unsupported") && m.audits==0 && !m.starts,
                  "unregistered capability rejects without native side effects");
#if !INLAY_EXTRA_ENABLE_SHARE
        ok&=check(trigger("share") && handle() && last("unsupported") && !m.starts,
                  "compile-disabled share cannot be enabled by host");
#else
        ok&=check(trigger("share") && handle() && last("permission_denied") && m.audits==1 && !m.starts,
                  "per-call denial precedes backend invocation");
        m.allow=true;
#if INLAY_EXTRA_ENABLE_DEEP_LINK
        constexpr char link[]="https://example.invalid/app/test";
        ok&=check(!inlay_extra_deliver(x,INLAY_EXTRA_DEEP_LINK,link,sizeof(link)-1) &&
                  trigger("link") && handle() && !inlay_extra_deliver(x,INLAY_EXTRA_DEEP_LINK,"file:///private",15) &&
                  inlay_extra_deliver(x,INLAY_EXTRA_DEEP_LINK,link,sizeof(link)-1) && inlay_extra_drain(x)==1 &&
                  last("example.invalid"),"deep link delivered only to waiting app after native origin validation");
#else
        ok&=check(trigger("link") && handle() && last("unsupported"),"disabled event capability denied");
#endif
        ok&=check(trigger("share") && handle() && trigger("share") && handle() && m.starts==2,
                  "two concurrent calls create distinct live operations");
        if(m.starts==2) {
            ok&=check(trigger("cancel") && handle() && last("AbortError") && m.cancels==1 &&
                      inlay_extra_cancelled(m.jobs[1]),"cancel only matching ticket");
            std::thread a([&]{inlay_extra_finish_share(m.jobs[0],INLAY_EXTRA_SHARE_PRESENTATION_REQUESTED);});
            std::thread b([&]{inlay_extra_finish(m.jobs[1],INLAY_EXTRA_OK,"stale",5);});
            a.join();b.join();
            ok&=check(inlay_extra_drain(x)==1 && last("presentation_requested") && !last("stale") && inlay_extra_drain(x)==0,
                      "share panel presentation is not reported as activity completion");
        }
        for(auto outcome:{INLAY_EXTRA_SHARE_TARGET_SELECTED,INLAY_EXTRA_SHARE_COMPLETED}) {
            ok&=check(trigger("share") && handle(),"explicit share outcome");
            inlay_extra_finish_share(m.jobs[m.starts-1],outcome);
            ok&=check(inlay_extra_drain(x)==1 && last(outcome==INLAY_EXTRA_SHARE_COMPLETED?"completed":"target_selected"),
                      "completed and target selection are not interchangeable");
        }
        ok&=check(trigger("share") && handle(),"share outcome contract");
        inlay_extra_finish(m.jobs[m.starts-1],INLAY_EXTRA_OK,nullptr,0);
        ok&=check(inlay_extra_drain(x)==1 && last("invalid_argument"),"unqualified share success rejected");
#if INLAY_EXTRA_ENABLE_PICKER
        const auto finish_photo=[&]{
            ok&=check(trigger("photo") && handle(),"picker dispatched");
            inlay_extra_finish_pick(m.jobs[m.starts-1],"fixture",7,
               [](void* ptr){++*static_cast<unsigned*>(ptr);},&releases);
            size_t worker=1;
            std::thread other([&]{worker=inlay_extra_drain(x);});other.join();
            ok&=check(worker==0 && inlay_extra_drain(x)==1 && last("fixture"),"owner receives scoped locator; other thread cannot drain");
        };
        finish_photo();
        ok&=check(!releases && trigger("release") && handle() && releases==1 && last("true"),
                  "consuming a scoped result releases its resource once");
        ok&=check(trigger("release") && handle() && releases==1 && last("false"),"release is idempotent");
        finish_photo();
#endif
        ok&=check(trigger("share") && handle(),"pending at teardown");
#endif
    }
    if(!ok) {
        const auto state=inlay_surface_state_json(s), error=inlay_surface_error(s);
        std::fprintf(stderr,"extra fixture state=%.*s error=%.*s\n",int(state.length),state.chars?state.chars:"",
                     int(error.length),error.chars?error.chars:"");
    }
    inlay_extra_destroy(x);
    if(m.starts) {
        ok&=check(inlay_extra_cancelled(m.jobs[m.starts-1]) && m.cancels==2,"teardown cancels in-flight backend");
        inlay_extra_finish(m.jobs[m.starts-1],INLAY_EXTRA_CANCELLED,nullptr,0);
    }
#if INLAY_EXTRA_ENABLE_PICKER && INLAY_EXTRA_ENABLE_SHARE
    ok&=check(releases==2,"owner shutdown releases remaining scoped pick");
#else
    (void)releases;
#endif
    inlay_surface_destroy(s);
    etch_destroy_context(ctx);
    return ok?0:1;
}
