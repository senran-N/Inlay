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

EM_JS(void, install_navigation, (), {
    const session = crypto.randomUUID();
    const app = Module.inlayNavigation = {session, index:0, href:null, pending:null,
        applying:false, waiting:false, commands:[]};
    function state() { return history.state && history.state.inlayRoute; }
    function write(kind, index, href) {
        const next = Object.assign({}, history.state, {inlayRoute:{session,index}});
        history[kind + 'State'](next, "", '#' + href);
    }
    app.flush = () => {
        while (!app.waiting && app.commands.length) {
            const change = app.commands.shift(), current = state();
            if (change.kind === 2 && current && current.session === session && current.index !== change.index) {
                app.waiting = true;
                app.expected = change;
                history.go(change.index - current.index);
            } else {
                write(change.kind === 1 ? 'push' : 'replace', change.index, change.href);
            }
        }
    };
    function browserChanged() {
        const entry = state(), href = location.hash.slice(1);
        if (app.waiting) {
            app.waiting = false;
            const expected = app.expected;
            if (entry && entry.session === session && entry.index === expected.index) {
                write('replace', expected.index, expected.href);
                app.flush();
                return;
            }
            app.commands.length = 0;
        }
        if (entry && entry.session === session && entry.index === app.index && href === app.href) return;
        app.pending = {href, index:entry && entry.session === session ? entry.index : null, initial:!!entry && entry.session !== session};
    }
    window.addEventListener('popstate', browserChanged);
    window.addEventListener('hashchange', browserChanged);
    app.cleanup = () => {
        window.removeEventListener('popstate', browserChanged);
        window.removeEventListener('hashchange', browserChanged);
    };
    app.change = (href, index, kind) => {
        app.href = href; app.index = index;
        if (app.applying) return;
        app.commands.push({href,index,kind});
        app.flush();
    };
    app.finish = accepted => {
        const req = app.request;
        app.applying = false;
        if (app.href === null) return;
        if (!accepted && req.index !== null && req.index !== app.index) {
            app.commands.push({href:app.href,index:app.index,kind:2});
            app.flush();
        } else write('replace',app.index,app.href);
    };
    if (location.hash.startsWith('#/')) app.pending = {href:location.hash.slice(1),index:null,initial:true};
});
EM_JS(void, uninstall_navigation, (), {
    Module.inlayNavigation.cleanup();
    delete Module.inlayNavigation;
});
EM_JS(int, take_browser_request, (int* delta, int* replace), {
    const app = Module.inlayNavigation, req = app.pending;
    if (!req) return 0;
    app.request = req; app.pending = null; app.applying = true;
    HEAP32[delta >> 2] = req.index === null ? 0 : req.index - app.index;
    HEAP32[replace >> 2] = req.initial || req.index !== null;
    return lengthBytesUTF8(req.href) + 1;
});
EM_JS(void, copy_browser_href, (char* dest, int size), {
    stringToUTF8(Module.inlayNavigation.request.href, dest, size);
});
EM_JS(void, finish_browser_request, (int accepted), {
    Module.inlayNavigation.finish(accepted);
});
EM_JS(void, route_to_browser, (const char* data, unsigned size, unsigned index, int kind), {
    Module.inlayNavigation.change(UTF8ToString(data,size), index, kind);
});
void browser_route_changed(InlaySurface*, EtchStr href, uint32_t index, InlayRouteChange kind, void*) {
    route_to_browser(href.chars, href.length, index, kind);
}
void apply_browser_request(InlaySurface* surface) {
    int delta = 0, replace = 0;
    const int size = take_browser_request(&delta, &replace);
    if (!size) return;
    bool accepted = false;
    if (delta) accepted = inlay_surface_move_history(surface, delta);
    else if (char* text = static_cast<char*>(SDL_malloc(size_t(size)))) {
        copy_browser_href(text, size);
        const EtchStr url = {text, uint32_t(size - 1), false};
        accepted = replace ? inlay_surface_replace_deep_link(surface, url) : inlay_surface_push_deep_link(surface, url);
        SDL_free(text);
    }
    finish_browser_request(accepted);
}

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
    install_navigation();
    inlay_surface_set_route_callback(app.surface, browser_route_changed, nullptr);
    apply_browser_request(app.surface);
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("app");
    view.width_px = 0.0f;
    view.height_px = 0.0f;
    auto frame = etch_window_frame_desc_default();
    bool first = true;
    Uint64 previous = SDL_GetTicksNS();

    while (true) {
        next_frame();
        apply_browser_request(app.surface);
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) { uninstall_navigation(); return true; }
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
        if (etch_render_window(app.context, theme.bg_canvas, app.window) == ETCH_WINDOW_RENDER_FAILED) { uninstall_navigation(); return false; }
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
