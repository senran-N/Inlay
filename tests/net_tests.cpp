#include <inlay/inlay_net_c.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
struct Audit {
    SDL_ThreadID owner;
    unsigned count;
    bool wrong_thread;
};
void deny(EtchStr, void* user) {
    auto& audit = *static_cast<Audit*>(user);
    audit.wrong_thread |= SDL_GetCurrentThreadID() != audit.owner;
    ++audit.count;
}
EtchStr text(const char* s) { return {s, static_cast<uint32_t>(std::strlen(s)), false}; }
} // namespace
int main(int argc, char** argv) {
    if (argc < 2)
        return 2;
    auto cd = etch_context_desc_default();
    cd.headless = true;
    cd.enable_os_a11y = false;
    if (argc > 2)
        cd.gpu_driver = argv[2];
    auto* context = etch_create_context(&cd);
    if (!context)
        return 1;
    auto* s = inlay_surface_create(context, nullptr);
    auto p = inlay_net_policy_default();
    const EtchStr bad = text("https://example.org/path");
    p.origins = &bad;
    p.origin_count = 1;
    const char empty_manifest[2] = {'{', '}'};
    bool ok = s && inlay_net_attach_manifest(s, {empty_manifest, 2, false}) && !inlay_net_attach(s, &p);
    const EtchStr allowed = text(argv[1]);
    Audit audit{SDL_GetCurrentThreadID(), 0, false};
    p.origins = &allowed;
    p.denied = deny;
    p.user_data = &audit;
    p.timeout_ms = 600;
    ok = ok && inlay_net_attach(s, &p);
    char script[4096];
    SDL_snprintf(script, sizeof(script), R"JS(
let result='pending';
function render(){return h('box',{},h('text',{text:result}),h('doc',{markdown:result,height:150}));}
function onEvent(n){if(n!=='go')return;
 (async()=>{try{await fetch('http://invalid.example/');result='policy failed';return;}catch{}
 try{await fetch('%s/redirect-out');result='redirect leaked';return;}catch{}
 try{await fetch('%s/stall');result='timeout failed';return;}catch{}
 try{const r=await fetch('%s/stream');const reader=r.body.getReader();let data='';
 for(;;){const x=await reader.read();if(x.done)break;data+=String.fromCharCode(...x.value);result=data;}
 result=data.includes('data: 59')?'done':'incomplete';}catch(e){result='error '+e;}})();}
)JS",
                 argv[1], argv[1], argv[1]);
    ok = ok && inlay_surface_set_script(s, text(script));
    auto* device = etch_gpu_device(context);
    SDL_GPUTextureCreateInfo config = {};
    config.type = SDL_GPU_TEXTURETYPE_2D;
    config.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    config.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    config.width = 480;
    config.height = 320;
    config.layer_count_or_depth = 1;
    config.num_levels = 1;
    config.sample_count = SDL_GPU_SAMPLECOUNT_1;
    auto target = etch_render_target_desc_default();
    target.texture = device ? SDL_CreateGPUTexture(device, &config) : nullptr;
    target.width = config.width;
    target.height = config.height;
    target.sdl_texture_format = config.format;
    auto fd = etch_frame_desc_default();
    fd.viewport_w = config.width;
    fd.viewport_h = config.height;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("stream");
    view.width_px = 480;
    view.height_px = 320;
    const auto frame = [&] {
        etch_begin_frame(context, &fd);
        inlay_surface_view(s, &view);
        etch_end_frame(context);
        return etch_render_to_texture(context, &target);
    };
    for (int i = 0; ok && i < 20; ++i)
        ok = frame();
    ok = ok && inlay_surface_dispatch(s, ETCH_STR_LIT("go"), ETCH_STR_LIT("null"));
    double times[8000] = {};
    int count = 0;
    bool done = false, streaming = false;
    int visible_updates = 0;
    uint32_t last_visible_bytes = 0;
    const auto until = SDL_GetTicks() + 6000;
    while (ok && !done && SDL_GetTicks() < until && count < 8000) {
        const auto start = SDL_GetTicksNS();
        ok = frame();
        const double elapsed = double(SDL_GetTicksNS() - start) / 1e6;
        if (streaming)
            times[count++] = elapsed;
        uint32_t nodes = 0;
        auto* list = inlay_surface_nodes(s, &nodes);
        for (uint32_t i = 0; i < nodes; ++i) {
            const auto t = list[i].text;
            if (list[i].kind == INLAY_UI_TEXT && t.length >= 6 && !std::memcmp(t.chars, "data: ", 6)) {
                streaming = true;
                if (t.length != last_visible_bytes) {
                    ++visible_updates;
                    last_visible_bytes = t.length;
                }
            }
            if (list[i].text.length == 4 && !std::memcmp(list[i].text.chars, "done", 4))
                done = true;
        }
        SDL_Delay(1);
    }
    if (count)
        std::sort(times, times + count);
    const double p95 = count ? times[(count * 95 + 99) / 100 - 1] : 0.;
    auto prev = inlay_surface_stats(s);
    for (int i = 0; ok && i < 10; ++i)
        ok = frame();
    auto last = inlay_surface_stats(s);
    std::printf(
        "{\"completed\":%s,\"denied\":%u,\"samples\":%d,\"frame_p95_ms\":%.4f,\"idle_js_ticks\":%llu}\n",
        done ? "true" : "false", audit.count, count, p95,
        static_cast<unsigned long long>(last.js_ticks - prev.js_ticks));
    ok = ok && done && count > 0 && visible_updates >= 2 && audit.count == 2 && !audit.wrong_thread &&
         last.js_ticks == prev.js_ticks;
    // Replace a script while its next response is still outstanding and check the new VM.
    char in_flight[512];
    SDL_snprintf(
        in_flight, sizeof(in_flight),
        "function render(){return ui.text('old');}function onEvent(){fetch('%s/stall').catch(()=>{});}",
        argv[1]);
    ok = ok && inlay_surface_set_script(s, text(in_flight)) && frame() &&
         inlay_surface_dispatch(s, ETCH_STR_LIT("load"), ETCH_STR_LIT("null")) && inlay_net_pending(s);
    ok = ok && !inlay_surface_set_script(s, ETCH_STR_LIT("function invalid(")) && inlay_net_pending(s);
    ok = ok && inlay_surface_set_script(s, ETCH_STR_LIT("function render(){return ui.text('retained');}"));
    const auto end = SDL_GetTicks() + 3000;
    do {
        ok = ok && frame();
        SDL_Delay(1);
    } while (ok && inlay_net_pending(s) && SDL_GetTicks() < end);
    uint32_t remaining = 0;
    auto* nodes = inlay_surface_nodes(s, &remaining);
    ok = ok && !inlay_net_pending(s) && remaining == 1 && nodes[0].text.length == 8 &&
         !std::memcmp(nodes[0].text.chars, "retained", 8);
    if (target.texture)
        SDL_ReleaseGPUTexture(device, target.texture);
    inlay_surface_destroy(s);
    etch_destroy_context(context);
    return ok ? 0 : 1;
}
