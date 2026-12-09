#include <inlay/inlay_c.h>
#include <SDL3/SDL.h>
#include <emscripten.h>
#include <cstdio>

namespace {
struct App {
    EtchContext* context;
    SDL_Window* window;
    InlaySurface* surface;
    bool light;
};

EM_ASYNC_JS(void, next_frame, (), { await new Promise(requestAnimationFrame); });
EM_JS(bool, prefers_light, (), { return window.matchMedia('(prefers-color-scheme: light)').matches; });
EM_JS(void, did_present, (), {
    document.querySelector('#status').hidden = true;
    if (window === window.top || (document.hasFocus() && document.activeElement === document.body))
        document.querySelector('canvas').focus({preventScroll:true});
});

void apply_theme(App& app) {
    const EtchTheme theme = app.light ? etch_theme_light() : etch_theme_dark();
    etch_set_theme(&theme, app.context);
    etch_request_window_redraw(app.context, app.window);
}

void toggle_theme(InlaySurface*, EtchStr, void* data) {
    App& app = *static_cast<App*>(data);
    app.light = !app.light;
    apply_theme(app);
}

bool run(App& app) {
    if (!inlay_surface_bind_action(app.surface, ETCH_STR_LIT("toggleTheme"), toggle_theme, &app) ||
        !inlay_surface_load_bundle_file(app.surface, "/app.inlaybundle")) {
        const EtchStr error = inlay_surface_error(app.surface);
        std::fprintf(stderr, "Load bundle: %.*s\n", int(error.length), error.chars ? error.chars : "");
        return false;
    }
    SDL_RemovePath("/app.inlaybundle");
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("app");
    view.width_px = 0.0f;
    view.height_px = 0.0f;
    auto frame = etch_window_frame_desc_default();
    bool first = true;
    Uint64 previous = SDL_GetTicksNS();

    while (true) {
        next_frame();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return true;
            etch_process_event(app.context, &event);
        }
        if (!first && !etch_needs_window_redraw(app.context, app.window) && inlay_surface_next_timer_ms(app.surface) != 0) continue;
        const Uint64 now = SDL_GetTicksNS();
        frame.dt = SDL_min(float(double(now - previous) / 1.e9), 0.1f);
        previous = now;
        etch_begin_window_frame(app.context, app.window, &frame);
        inlay_surface_view(app.surface, &view);
        etch_end_window_frame(app.context);
        const auto theme = etch_get_theme(app.context);
        if (!etch_render_window(app.context, theme.bg_canvas, app.window)) return false;
        if (first) {
            did_present();
            first = false;
        }
    }
}
}

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) return 1;
    App app = {};
    app.window = SDL_CreateWindow("Inlay", 960, 680, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_FILL_DOCUMENT);
    auto desc = etch_context_desc_default();
    desc.window = app.window;
    desc.gpu_driver = "webgpu";
    desc.font_path = "/inlay-sans.ttf";
    app.context = app.window ? etch_create_context(&desc) : nullptr;
    app.surface = app.context ? inlay_surface_create(app.context, nullptr) : nullptr;
    bool ok = false;
    if (app.surface) {
        app.light = prefers_light();
        apply_theme(app);
        ok = run(app);
        inlay_surface_destroy(app.surface);
    }
    if (!ok) std::fprintf(stderr, "Inlay Web: %s\n", SDL_GetError());
    if (app.context) etch_destroy_context(app.context);
    if (app.window) SDL_DestroyWindow(app.window);
    SDL_Quit();
    return ok ? 0 : 1;
}
