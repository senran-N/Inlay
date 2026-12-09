#include <inlay/inlay_c.h>
#if defined(INLAY_ENABLE_NET)
#include <inlay/inlay_net_c.h>
#endif
#include "inlay_cli_renderer.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <cstring>

namespace {
struct Capture {
    const char* png;
    Uint64 start;
    double first_frame_ms;
};

bool capture_frame(const uint8_t* pixels, uint32_t w, uint32_t h, uint32_t pitch, void* data) {
    auto* capture = static_cast<Capture*>(data);
    capture->first_frame_ms = double(SDL_GetTicksNS() - capture->start) / 1.0e6;
    SDL_Surface* image = SDL_CreateSurfaceFrom(int(w), int(h), SDL_PIXELFORMAT_RGBA32,
                                                const_cast<uint8_t*>(pixels), int(pitch));
    const bool ok = image && SDL_SavePNG(image, capture->png);
    SDL_DestroySurface(image);
    return ok;
}

bool run(EtchContext* ctx, InlaySurface* surface, SDL_Window* window, Capture& capture) {
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("app");
    view.width_px = 0;
    view.height_px = 0;
    auto theme = etch_get_theme(ctx);
    if (capture.png) {
        etch_set_trace_enabled(ctx, true);
        auto frame = etch_frame_desc_default();
        frame.viewport_w = 1280;
        frame.viewport_h = 800;
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surface, &view);
        etch_end_frame(ctx);
        auto pixels = etch_read_pixels_desc_default();
        pixels.frame_width = frame.viewport_w;
        pixels.frame_height = frame.viewport_h;
        pixels.receive = capture_frame;
        pixels.user_data = &capture;
        pixels.clear_color = theme.bg_canvas;
        if (!etch_render_headless_pixels(ctx, &pixels) || inlay_surface_stats(surface).has_error) return false;
        EtchFrameTraceSample sample{};
        etch_trace_get_sample(ctx, 0u, &sample);
        std::printf("{\"cold_start_ms\":%.3f,\"working_set_bytes\":%llu,\"node_count\":%u,\"renderer\":\"%s\"}\n",
                    capture.first_frame_ms, static_cast<unsigned long long>(sample.working_set_bytes),
                    inlay_surface_stats(surface).node_count, SDL_GetGPUDeviceDriver(etch_gpu_device(ctx)));
        return true;
    }

    Uint64 last = SDL_GetTicksNS();
    bool first = true;
    for (;;) {
        const Uint64 now = SDL_GetTicksNS();
        if (first || etch_needs_redraw(ctx) || inlay_surface_next_timer_ms(surface) == 0) {
            auto frame = etch_window_frame_desc_default();
            frame.dt = SDL_min(0.1f, float(double(now - last) / 1.0e9));
            last = now;
            etch_begin_window_frame(ctx, window, &frame);
            inlay_surface_view(surface, &view);
            etch_end_window_frame(ctx);
            if (inlay_surface_stats(surface).has_error || !etch_render_window(ctx, theme.bg_canvas, window)) return false;
            if (first) {
                SDL_ShowWindow(window);
                etch_request_redraw(ctx);
                first = false;
            }
        }
        SDL_Event event{};
        if (etch_wait_events(ctx, &event, inlay_surface_next_timer_ms(surface))) {
            do {
                if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return true;
                etch_process_event(ctx, &event);
#if defined(INLAY_ENABLE_NET)
                if (event.type >= SDL_EVENT_USER && inlay_net_pending(surface)) etch_request_redraw(ctx);
#endif
            } while (SDL_PollEvent(&event));
        }
    }
}
}

int main(int argc, char** argv) {
    Capture capture{nullptr, SDL_GetTicksNS(), 0.0};
    const char* driver = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--headless") && i + 1 < argc) capture.png = argv[++i];
        else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc) driver = argv[++i];
        else {
            std::fprintf(stderr, "usage: %s [--headless <out.png>] [--renderer <name>]\n", argv[0]);
            return 1;
        }
    }
    if (!inlay_select_cli_renderer(driver)) return 1;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "Cannot initialize SDL: %s\n", SDL_GetError());
        return 1;
    }

    const char* base = SDL_GetBasePath();
    char *bundle = nullptr, *name_file = nullptr;
    const bool paths = base && SDL_asprintf(&bundle, "%sapp.inlaybundle", base) >= 0 &&
                       SDL_asprintf(&name_file, "%sapp.name", base) >= 0;
    char* title = paths ? static_cast<char*>(SDL_LoadFile(name_file, nullptr)) : nullptr;
    SDL_Window* window = nullptr;
    if (title && !capture.png)
        window = SDL_CreateWindow(title, 1280, 800, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    auto desc = etch_context_desc_default();
    desc.window = window;
    desc.headless = capture.png != nullptr;
    desc.gpu_driver = driver;
    EtchContext* ctx = title && (window || capture.png) ? etch_create_context(&desc) : nullptr;
    InlaySurface* surface = ctx ? inlay_surface_create(ctx, nullptr) : nullptr;
    bool ready = surface != nullptr;
#if defined(INLAY_ENABLE_NET)
    char* permissions = nullptr;
    ready = ready && SDL_asprintf(&permissions, "%sapp.permissions", base) >= 0;
    if (ready && SDL_GetPathInfo(permissions, nullptr)) {
        size_t bytes = 0;
        auto* json = static_cast<char*>(SDL_LoadFile(permissions, &bytes));
        ready = json && bytes <= UINT32_MAX && inlay_net_attach_manifest(surface, {json, uint32_t(bytes), false});
        if (!ready) SDL_SetError("Invalid packaged network policy in %s", permissions);
        SDL_free(json);
    }
    SDL_free(permissions);
#endif
    const bool loaded = ready && inlay_surface_load_bundle_file(surface, bundle);
    const bool ok = loaded && run(ctx, surface, window, capture);
    if (!ok) {
        const EtchStr detail = surface ? inlay_surface_error(surface) : EtchStr{};
        char* message = nullptr;
        SDL_asprintf(&message, "%s %s\n%.*s%s", loaded ? "Cannot render" : "Cannot open",
                     bundle ? bundle : "app.inlaybundle", int(detail.length), detail.chars ? detail.chars : "",
                     detail.length ? "" : SDL_GetError());
        std::fprintf(stderr, "%s\n", message ? message : "Application failed to start");
        if (!capture.png) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title ? title : "Inlay", message, window);
        SDL_free(message);
    }
    if (surface) inlay_surface_destroy(surface);
    if (ctx) etch_destroy_context(ctx);
    SDL_DestroyWindow(window);
    SDL_free(title);
    SDL_free(name_file);
    SDL_free(bundle);
    SDL_Quit();
    return ok ? 0 : 1;
}
