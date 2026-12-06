// Shared Android & Apple iOS SDL3 callback host for Etch + Inlay mobile apps.
// Uses pure C99 public ABIs (<etch/etch_c.h> and <inlay/inlay_c.h>) with zero STL containers.
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <etch/etch_c.h>
#include <inlay/inlay_c.h>
#include "inlay_mobile_demo.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__ANDROID__)
#include <jni.h>
#endif

namespace {

struct MobileHostApp {
    SDL_Window* window = nullptr;
    EtchContext* ctx = nullptr;
    InlaySurface* surface = nullptr;
    InlayImageLoader* image_loader = nullptr;
    uint64_t last_tick_ns = 0u;
    bool dark_theme = true;
};

static bool json_has_token(EtchStr s, const char* needle) noexcept {
    if (!s.chars || s.length == 0u || !needle) return false;
    const size_t nlen = std::strlen(needle);
    if (nlen == 0u || nlen > s.length) return false;
    for (size_t i = 0u; i + nlen <= s.length; ++i) {
        if (std::memcmp(s.chars + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void sync_platform_system_bars(bool dark_theme) noexcept {
#if defined(__ANDROID__)
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    if (env->PushLocalFrame(8) < 0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = cls ? env->GetMethodID(cls, "setSystemBarsDarkTheme", "(Z)V") : nullptr;
    if (method) {
        env->CallVoidMethod(activity, method, dark_theme ? JNI_TRUE : JNI_FALSE);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
#else
    (void)dark_theme;
#endif
}

static void on_action_toggle_theme(InlaySurface*, EtchStr payload, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app || !app->ctx) return;
    if (json_has_token(payload, "false")) app->dark_theme = false;
    else if (json_has_token(payload, "true")) app->dark_theme = true;
    else app->dark_theme = !app->dark_theme;
    etch_apply_system_preferences(app->ctx, false, true, true);
    const EtchTheme theme = app->dark_theme ? etch_theme_dark() : etch_theme_light();
    etch_set_theme(&theme, app->ctx);
    sync_platform_system_bars(app->dark_theme);
    etch_request_redraw(app->ctx);
}

static void on_action_open_url(InlaySurface*, EtchStr payload, void*) noexcept {
    if (!payload.chars || payload.length == 0u) return;
    const char* key = "\"url\"";
    const char* p = nullptr;
    for (uint32_t i = 0u; i + 5u <= payload.length; ++i) {
        if (std::memcmp(payload.chars + i, key, 5u) == 0) {
            p = payload.chars + i + 5u;
            break;
        }
    }
    if (!p) return;
    const char* end = payload.chars + payload.length;
    while (p < end && *p != '"') ++p;
    if (p >= end) return;
    ++p;
    const char* url_start = p;
    while (p < end && *p != '"') ++p;
    const size_t len = static_cast<size_t>(p - url_start);
    if (len > 0u && len < 1024u) {
        char url[1024];
        std::memcpy(url, url_start, len);
        url[len] = '\0';
        SDL_OpenURL(url);
    }
}

static bool on_resolve_image(EtchStr, EtchStr src, InlayImageResult* out, void* ud) noexcept {
    return inlay_image_loader_resolve(src, out, ud);
}

static void on_surface_console(InlaySurface*, InlayConsoleLevel level, EtchStr message, void*) noexcept {
    if (!message.chars || message.length == 0u) return;
    const SDL_LogPriority prio = (level == INLAY_CONSOLE_ERROR) ? SDL_LOG_PRIORITY_ERROR
        : (level == INLAY_CONSOLE_WARN) ? SDL_LOG_PRIORITY_WARN : SDL_LOG_PRIORITY_INFO;
    SDL_LogMessage(SDL_LOG_CATEGORY_APPLICATION, prio, "[Inlay] %.*s", static_cast<int>(message.length), message.chars);
}

static void on_lifecycle_change(EtchContext*, EtchAppLifecycleState state, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app) return;
    if (state == ETCH_APP_LIFECYCLE_BACKGROUND) {
        if (app->surface) inlay_surface_trim_memory(app->surface, true);
        if (app->image_loader) inlay_image_loader_trim_memory(app->image_loader, 4u * 1024u * 1024u);
    }
}

static void on_low_memory(EtchContext*, void* ud) noexcept {
    auto* app = static_cast<MobileHostApp*>(ud);
    if (!app) return;
    if (app->surface) inlay_surface_trim_memory(app->surface, true);
    if (app->image_loader) inlay_image_loader_trim_memory(app->image_loader, 0u);
}

static bool load_packaged_bundle_or_fallback(MobileHostApp* app) noexcept {
    if (!app || !app->surface) return false;
    if (inlay_surface_load_bundle_file(app->surface, "app.inlaybundle")) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loaded packaged app.inlaybundle");
        return true;
    }
#if defined(__APPLE__)
    const char* base = SDL_GetBasePath();
    if (base && base[0] != '\0') {
        char path[1024];
        const int n = std::snprintf(path, sizeof(path), "%sapp.inlaybundle", base);
        if (n > 0 && static_cast<size_t>(n) < sizeof(path)) {
            if (inlay_surface_load_bundle_file(app->surface, path)) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loaded iOS bundle %s", path);
                return true;
            }
        }
    }
#endif
    const EtchStr script = {
        kEmbeddedFallbackTsx,
        static_cast<uint32_t>(sizeof(kEmbeddedFallbackTsx) - 1u),
        true
    };
    const bool ok = inlay_surface_set_script(app->surface, script);
    if (!ok) {
        const EtchStr err = inlay_surface_error(app->surface);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Fallback TSX load failed: %.*s",
                     static_cast<int>(err.length), err.chars ? err.chars : "");
    }
    return ok;
}

} // namespace

extern "C" SDL_AppResult SDL_AppInit(void** appstate, int, char**) {
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    auto* app = static_cast<MobileHostApp*>(std::calloc(1u, sizeof(MobileHostApp)));
    if (!app) return SDL_APP_FAILURE;
    *appstate = app;

    app->window = etch_create_mobile_window("Inlay Mobile", 0u);
    if (!app->window) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "etch_create_mobile_window failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    EtchContextDesc cdesc = etch_context_desc_default();
    cdesc.window = app->window;
    cdesc.enable_os_a11y = true;
    cdesc.respect_reduced_motion = true;
    cdesc.prefer_high_performance_gpu = false;
    cdesc.lcd_subpixel_text = false;
    app->ctx = etch_create_context(&cdesc);
    if (!app->ctx) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "etch_create_context failed");
        return SDL_APP_FAILURE;
    }

    etch_apply_system_preferences(app->ctx, true, true, true);
    app->dark_theme = etch_system_dark_mode(true);
    sync_platform_system_bars(app->dark_theme);
    etch_set_app_lifecycle_callback(app->ctx, on_lifecycle_change, app);
    etch_set_low_memory_callback(app->ctx, on_low_memory, app);

    InlayImageLoaderDesc idesc = inlay_image_loader_desc_default();
    idesc.max_entries = 64u;
    idesc.max_vram_bytes = 24u * 1024u * 1024u;
    app->image_loader = inlay_image_loader_create(app->ctx, &idesc);

    InlaySurfaceDesc sdesc = inlay_surface_desc_default();
    sdesc.memory_limit_bytes = 16u * 1024u * 1024u;
    sdesc.max_stack_bytes = 512u * 1024u;
    app->surface = inlay_surface_create(app->ctx, &sdesc);
    if (!app->surface) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "inlay_surface_create failed");
        return SDL_APP_FAILURE;
    }

    inlay_surface_set_console_callback(app->surface, on_surface_console, app);
    if (app->image_loader) {
        inlay_surface_set_image_resolver(app->surface, on_resolve_image, app->image_loader);
    }
    inlay_surface_bind_action(app->surface, ETCH_STR_LIT("toggleTheme"), on_action_toggle_theme, app);
    inlay_surface_bind_action(app->surface, ETCH_STR_LIT("openUrl"), on_action_open_url, app);

    load_packaged_bundle_or_fallback(app);
    app->last_tick_ns = SDL_GetTicksNS();
    etch_request_window_redraw(app->ctx, app->window);
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app || !event) return SDL_APP_CONTINUE;
    if (app->ctx) {
        etch_process_event(app->ctx, event);
    }
    if (event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_TERMINATING ||
        event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    {
        return SDL_APP_SUCCESS;
    }
    return SDL_APP_CONTINUE;
}

extern "C" SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app || !app->ctx || !app->window) return SDL_APP_FAILURE;

    if (etch_app_lifecycle_state(app->ctx) != ETCH_APP_LIFECYCLE_FOREGROUND) {
        SDL_Delay(32u);
        return SDL_APP_CONTINUE;
    }

    if (app->image_loader && inlay_image_loader_poll(app->image_loader, 2u) > 0u) {
        etch_request_window_redraw(app->ctx, app->window);
    }

    const int32_t next_timer_ms = app->surface ? inlay_surface_next_timer_ms(app->surface) : -1;
    const bool due_timer = (next_timer_ms == 0);
    if (!due_timer && !etch_needs_window_redraw(app->ctx, app->window)) {
        const uint32_t sleep_ms = (next_timer_ms > 0 && next_timer_ms < 16)
            ? static_cast<uint32_t>(next_timer_ms) : 16u;
        SDL_Delay(sleep_ms);
        return SDL_APP_CONTINUE;
    }

    const uint64_t now = SDL_GetTicksNS();
    float dt = static_cast<float>(static_cast<double>(now - app->last_tick_ns) / 1e9);
    if (dt < 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
    app->last_tick_ns = now;

    EtchWindowFrameDesc fdesc = etch_window_frame_desc_default();
    fdesc.dt = dt;
    etch_begin_window_frame(app->ctx, app->window, &fdesc);

    if (app->surface) {
        InlaySurfaceViewDesc vdesc = inlay_surface_view_desc_default();
        vdesc.id = etch_id("inlay_mobile_root");
        vdesc.width_px = 0.0f;
        vdesc.height_px = 0.0f;
        inlay_surface_view(app->surface, &vdesc);
    }

    etch_end_window_frame(app->ctx);
    const EtchTheme active_theme = etch_get_theme(app->ctx);
    etch_render_window(app->ctx, active_theme.bg_canvas, app->window);
    return SDL_APP_CONTINUE;
}

extern "C" void SDL_AppQuit(void* appstate, SDL_AppResult) {
    auto* app = static_cast<MobileHostApp*>(appstate);
    if (!app) return;
    if (app->surface) inlay_surface_destroy(app->surface);
    if (app->image_loader) inlay_image_loader_destroy(app->image_loader);
    if (app->ctx) etch_destroy_context(app->ctx);
    if (app->window) SDL_DestroyWindow(app->window);
    std::free(app);
}
