#include <etch/etch_c.h>
#include <inlay/inlay_c.h>
#include <inlay/inlay_plugin_c.h>
#include <cstdio>
#include <cstring>

static bool check(bool v, const char* why) { if(!v) std::printf("FAIL: %s\n", why); return v; }
struct State { char report[256]; int reports; };
static bool echo(void*, const InlayPluginCall* call, InlayPluginWriter* out) {
    return inlay_plugin_write(out, "echo:", 5u) && inlay_plugin_write(out, call->input.data, call->input.length);
}
static void report_cb(InlaySurface*, EtchStr payload, void* user) {
    auto* s = static_cast<State*>(user);
    s->reports++;
    const size_t n = payload.length < sizeof(s->report) - 1u ? payload.length : sizeof(s->report) - 1u;
    std::memcpy(s->report, payload.chars, n); s->report[n] = '\0';
}
static bool run_script(InlaySurface* surface, const char* source, State& st) {
    std::memset(st.report, 0, sizeof(st.report)); st.reports = 0;
    const EtchStr script{source, static_cast<uint32_t>(std::strlen(source)), false};
    const bool ok = inlay_surface_set_script(surface, script);
    if(!ok) { const auto e = inlay_surface_error(surface); std::fprintf(stderr, "script error: %.*s\n", int(e.length), e.chars ? e.chars : ""); }
    return ok && inlay_surface_dispatch(surface, ETCH_STR_LIT("test"), ETCH_STR_LIT("null"));
}
int main() {
    bool ok = true;
    EtchContext* ctx = etch_create_context(nullptr);
    if(!ctx) { std::puts("FAIL: context"); return 1; }
    InlayPluginHost* host = inlay_plugin_host_create(2u, 64u, 64u, INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE);
    ok &= check(host != nullptr, "host create");
    InlayPluginDesc desc{};
    desc.struct_size = sizeof(desc); desc.abi_version = INLAY_PLUGIN_ABI_VERSION;
    desc.name = {"echo", 4u}; desc.required_permissions = INLAY_PLUGIN_PERM_WRITE;
    desc.invoke = echo;
    if(host) ok &= check(inlay_plugin_register(host, &desc, INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE) == INLAY_PLUGIN_OK, "register");
    State state{};
    auto* surface = inlay_surface_create(ctx, nullptr);
    ok &= check(surface != nullptr, "surface create");
    if(!surface) return 1;
    ok &= check(inlay_surface_bind_action(surface, {"report", 6u, false}, report_cb, &state), "bind report");
    const char* ok_script =
        "let shown='';"
        "function render(){return ui.text({id:'plugin-result'},shown);}function onEvent(){"
        "shown=invokeNativePlugin('echo','write','render.card','hello');"
        "action('report',shown);}";
    ok &= check(inlay_surface_set_plugin_host(surface, host), "attach host");
    ok &= check(run_script(surface, ok_script, state), "attached script eval");
    ok &= check(state.reports == 1 && std::strstr(state.report, "echo:hello") != nullptr, "end-to-end native plugin result");
    const char* empty =
        "function render(){return ui.text('empty');}"
        "function onEvent(){action('report',[invokeNativePlugin('echo','read','x'),"
        "invokeNativePlugin('echo','read','x',null),invokeNativePlugin('echo','read','x','')].join('|'));}";
    ok &= check(run_script(surface, empty, state) && std::strstr(state.report, "echo:|echo:|echo:"), "optional inputs");
    const char* non_string =
        "function render(){return ui.text('arguments');}"
        "function onEvent(){let coerced=false, rejected=0;"
        "for(let i=0;i<4;i++){const args=['echo','read','x',''];"
        "args[i]={toString(){coerced=true;return 'echo';}};"
        "try{invokeNativePlugin(...args);}catch(e){if(e instanceof TypeError)rejected++;}}"
        "action('report',String(rejected)+':'+coerced);}";
    ok &= check(run_script(surface, non_string, state) && std::strstr(state.report, "4:false"),
                "plugin arguments must be strings without implicit conversion");
    const char* denied =
        "let shown='';"
        "function render(){return ui.text({id:'plugin-result'},shown);}function onEvent(){"
        "try{shown=invokeNativePlugin('echo','admin','render.card','hello');}catch(e){shown=e.message;}"
        "action('report',shown);}";
    ok &= check(run_script(surface, denied, state), "denied script eval");
    ok &= check(std::strstr(state.report, "permission denied") != nullptr, "capability denial surfaced to JS");
    const char* bad =
        "let shown='';function render(){return ui.text({id:'plugin-result'},shown);}function onEvent(){"
        "try{shown=invokeNativePlugin('echo','nope','x');}catch(e){shown=e.message;}"
        "action('report',shown);}";
    ok &= check(run_script(surface, bad, state), "bad permission script");
    ok &= check(std::strstr(state.report, "permission must be") != nullptr, "invalid permission rejected before host");
    auto* bare = inlay_surface_create(ctx, nullptr);
    State bare_state{};
    ok &= check(bare && inlay_surface_bind_action(bare, {"report", 6u, false}, report_cb, &bare_state), "bare surface");
    const char* probe_script =
        "let shown='';function render(){return ui.text({id:'plugin-result'},shown);}function onEvent(){"
        "try{shown=invokeNativePlugin('echo','write','render.card','hello');}catch(e){shown=e.message;}"
        "action('report',shown);}";
    ok &= check(run_script(bare, probe_script, bare_state), "detached script");
    ok &= check(std::strstr(bare_state.report, "not attached") != nullptr, "missing host is explicit");
    ok &= check(inlay_surface_set_plugin_host(surface, nullptr) && run_script(surface, probe_script, state) &&
                std::strstr(state.report, "not attached"), "detached host stays absent across script replacement");
    auto* replacement = inlay_plugin_host_create(1u, 64u, 64u, INLAY_PLUGIN_PERM_WRITE);
    ok &= check(replacement && inlay_plugin_register(replacement, &desc, INLAY_PLUGIN_PERM_WRITE) == INLAY_PLUGIN_OK &&
                inlay_surface_set_plugin_host(surface, replacement), "attach replacement host to running script");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "action('report','candidate');invokeNativePlugin('echo','write','x');"
        "function render(){return ui.text('candidate');}")) && state.reports == 1 &&
        inlay_surface_error(surface).chars && std::strstr(inlay_surface_error(surface).chars, "requires committed UI execution"),
        "plugin call rejects the candidate without publishing its queued action");
    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("test"), ETCH_STR_LIT("null")) &&
                state.reports == 2 && std::strcmp(state.report, "\"echo:hello\"") == 0,
                "retained script calls the replacement host");
    ok &= check(run_script(surface, probe_script, state) && state.reports == 1 &&
                std::strcmp(state.report, "\"echo:hello\"") == 0, "replacement host survives a successful load");
    ok &= check(inlay_surface_set_plugin_host(surface, nullptr) &&
                inlay_surface_dispatch(surface, ETCH_STR_LIT("test"), ETCH_STR_LIT("null")) &&
                state.reports == 2 && std::strstr(state.report, "not attached"), "running script sees host detach");
    InlayPluginStats stats{}; stats.struct_size = sizeof(stats);
    ok &= check(inlay_plugin_stats(replacement, &stats) == INLAY_PLUGIN_OK && stats.calls == 2u && stats.succeeded == 2u,
                "only committed events reached the replacement host");
    ok &= check(inlay_plugin_stats(host, &stats) == INLAY_PLUGIN_OK, "stats");
    ok &= check(stats.calls == 4u && stats.succeeded == 4u && stats.denied == 1u, "native call audit through JS");
    if(bare) inlay_surface_destroy(bare);
    inlay_surface_destroy(surface);
    inlay_plugin_host_destroy(replacement);
    inlay_plugin_host_destroy(host);
    etch_destroy_context(ctx);
    if(ok) std::puts("PASS native C plugin boundary dispatched through QuickJS and RichEditor host context");
    return ok ? 0 : 1;
}
