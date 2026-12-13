#include "inlay_release_services.h"
#include <inlay/inlay_c.h>
#include <inlay/inlay_updater_c.h>
#include "../src/inlay_bundle_format.h"
#if defined(INLAY_ENABLE_NET)
#include <inlay/inlay_net_c.h>
#endif
#include "inlay_cli_renderer.h"
#include "inlay_desktop_chrome.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <cstring>

bool inlay_ui_read_bundle_media(EtchStr, const char*, const void**, size_t*, void*) noexcept;

namespace {
// The packager provisions this field in the staged native executable before
// platform code signing. Volatile reads observe that installed identity.
constinit const volatile inlay_bundle::ReleaseIdentity release_identity{"InlayReleaseTrust1", {}, {}, 0, {}};

void* read_release_file(const char* path, size_t* count) {
    *count = 0;
    SDL_IOStream* file = SDL_IOFromFile(path, "rb");
    if (!file) return nullptr;
    const Sint64 n = SDL_GetIOSize(file);
    constexpr auto limit = inlay_bundle::max_bundle_bytes + inlay_bundle::signature_trailer_bytes;
    void* data = n > 0 && n <= Sint64(limit) ? SDL_malloc(size_t(n)) : nullptr;
    bool ok = data && SDL_ReadIO(file, data, size_t(n)) == size_t(n);
    ok = SDL_CloseIO(file) && ok;
    if (!ok) { SDL_free(data); return nullptr; }
    *count = size_t(n);
    return data;
}

bool load_authenticated_release(InlaySurface* surface, const char* path, const char* directory,
                                const char* candidate, uint16_t port, const char* data_dir,
                                release_services::AppState& storage, InlayUpdateStore** store) {
    constexpr char marker[sizeof release_identity.marker] = "InlayReleaseTrust1";
    for (size_t i = 0; i < sizeof marker; ++i) {
        if (release_identity.marker[i] != marker[i])
            return SDL_SetError("Invalid release host signing identity at tag byte %u", unsigned(i));
    }
    if (!release_identity.id_size || release_identity.id_size > inlay_bundle::max_name_bytes)
        return SDL_SetError("Release host has no signing identity");
    char id[inlay_bundle::max_name_bytes];
    InlayUpdateTrust trust = {};
    trust.struct_size = sizeof(trust);
    for (size_t i = 0; i < sizeof trust.public_key; ++i) trust.public_key[i] = release_identity.public_key[i];
    for (unsigned i = 0; i < 8; ++i) trust.minimum_version |= uint64_t(release_identity.version_le[i]) << (8u * i);
    for (size_t i = 0; i < release_identity.id_size; ++i) id[i] = release_identity.application_id[i];
    trust.application_id = {id, release_identity.id_size, false};
    if (data_dir) {
        if (!storage.open(data_dir, trust))
            return SDL_SetError("Cannot open private application state");
        inlay_surface_set_storage_hooks_ex(surface, storage.get, storage.set, storage.remove, storage.keys,
                                           &storage);
    }
    size_t n = 0;
    void* factory = nullptr;
    InlayVerifiedBundle value{};
    bool ok = false;
    if (directory) {
        InlayUpdateOpenStatus status{};
        *store = inlay_update_store_open_ex(directory, &trust, nullptr, 0, &status);
        if (status == INLAY_UPDATE_OPEN_NEED_FACTORY) {
            factory = read_release_file(path, &n);
            if (!factory) return SDL_SetError("Cannot read installed factory bundle");
            *store = inlay_update_store_open(directory, &trust, factory, n);
            SDL_free(factory); factory = nullptr;
        }
        if (*store && candidate) {
            size_t length = 0;
            void* bytes = read_release_file(candidate, &length);
            if (!bytes || !inlay_update_stage(*store, bytes, length))
                std::fputs("Local update not accepted; keeping previously trusted release.\n", stderr);
            SDL_free(bytes);
        }
        if (*store && port && !release_services::receive(*store, port))
            std::fputs("Loopback update unavailable or not accepted; keeping trusted release.\n", stderr);
        const auto selection = *store ? inlay_update_begin_ex(*store, &value) : INLAY_UPDATE_SELECTION_FAILED;
        if (selection == INLAY_UPDATE_SELECTION_DEFERRED)
            std::fputs("Update temporarily unavailable; running confirmed release and retrying on next launch.\n", stderr);
        if (selection == INLAY_UPDATE_SELECTION_REJECTED)
            std::fputs("Staged update rejected; restored confirmed release.\n", stderr);
        ok = selection != INLAY_UPDATE_SELECTION_FAILED;
    } else {
        factory = read_release_file(path, &n);
        ok = inlay_update_verify(&trust, factory, n, &value);
    }
    if (ok) ok = inlay_surface_load_bundle(surface, value.payload, value.payload_size);
    else SDL_SetError("Application signature, release identity or update state is invalid");
    SDL_free(factory);
    if (!ok) return false;

    InlayVideoPolicy policy = {};
    policy.struct_size = sizeof(policy);
    policy.read = inlay_ui_read_bundle_media;
    policy.release = [](const void*, void*) {};
    policy.user = surface;
    policy.transfer = ETCH_VIDEO_CPU_UPLOAD;
    return inlay_surface_set_video_policy(surface, &policy);
}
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

bool confirm_startup(InlayUpdateStore*& store, release_services::AppState* storage) {
    // Both acknowledgements occur only after a successfully rendered frame.
    // A storage failure must not confirm a trial. Application data is separate:
    // the updater never rewinds successful application-defined writes.
    if (storage && !storage->ack())
        return SDL_SetError("Failed to persist application state");
    if (!store) return true;
    const bool ok = inlay_update_confirm(store);
    inlay_update_store_close(store);
    store = nullptr;
    return ok || SDL_SetError("Could not confirm rendered release");
}

bool run(EtchContext* ctx, InlaySurface* surface, SDL_Window* window, Capture& capture, InlayUpdateStore*& store,
         release_services::AppState* storage, const char* title, bool borderless) {
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("app");
    view.height_px = 0;
    auto theme = etch_get_theme(ctx);
    const auto draw = [&](uint32_t offscreen_width) {
        view.width_px = inlay_chrome::viewport_width(ctx, window, offscreen_width);
        if (!borderless || etch_is_window_fullscreen(ctx, window)) {
            inlay_surface_view(surface, &view);
            return;
        }
        auto root = etch_box_desc_default();
        root.axis = ETCH_AXIS_COL;
        root.width = root.height = etch_sizing_grow(0, 0);
        etch_begin_box(&root);
        if (inlay_chrome::begin(window, title)) inlay_chrome::end(window);
        inlay_surface_view(surface, &view);
        etch_end_box();
    };
    if (capture.png) {
        etch_set_trace_enabled(ctx, true);
        auto frame = etch_frame_desc_default();
        frame.viewport_w = 1280;
        frame.viewport_h = 800;
        etch_begin_frame(ctx, &frame);
        draw(frame.viewport_w);
        etch_end_frame(ctx);
        auto pixels = etch_read_pixels_desc_default();
        pixels.frame_width = frame.viewport_w;
        pixels.frame_height = frame.viewport_h;
        pixels.receive = capture_frame;
        pixels.user_data = &capture;
        pixels.clear_color = theme.bg_canvas;
        if (!etch_render_headless_pixels(ctx, &pixels) || inlay_surface_stats(surface).has_error) return false;
        if (!confirm_startup(store, storage))
            return false;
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
            draw(0);
            etch_end_window_frame(ctx);
            if (inlay_surface_stats(surface).has_error || !etch_render_window(ctx, theme.bg_canvas, window)) return false;
            if (first) {
                if (!SDL_ShowWindow(window)) return false;
                if (!confirm_startup(store, storage))
                    return false;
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
    const char *driver = nullptr, *directory = nullptr, *candidate = nullptr, *data_dir = nullptr;
    inlay_chrome::Mode frame_mode{};
    uint16_t port = 0;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--headless") && i + 1 < argc) capture.png = argv[++i];
        else if (!std::strcmp(argv[i], "--borderless")) frame_mode = inlay_chrome::Mode::Borderless;
        else if (!std::strcmp(argv[i], "--system-frame")) frame_mode = inlay_chrome::Mode::System;
        else if (!std::strcmp(argv[i], "--update-store") && i + 1 < argc) directory = argv[++i];
        else if (!std::strcmp(argv[i], "--stage-update") && i + 1 < argc) candidate = argv[++i];
        else if (!std::strcmp(argv[i], "--update-port") && i + 1 < argc && !port) {
            port = release_services::port_number(argv[++i]);
            if (!port)
                return 1;
        } else if (!std::strcmp(argv[i], "--app-data") && i + 1 < argc && !data_dir)
            data_dir = argv[++i];
        else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc) driver = argv[++i];
        else {
            std::fprintf(stderr,
                         "usage: %s [--borderless | --system-frame] [--headless <out.png>] [--renderer <name>] [--update-store "
                         "<private-directory> [--stage-update <signed-bundle> | --update-port <loopback-port>]] "
                         "[--app-data <private-directory>]\n",
                         argv[0]);
            return 1;
        }
    }
    if ((port && (!directory || candidate)) || (data_dir && !*data_dir))
        return 1;
    if (candidate && !directory) { std::fputs("--stage-update requires --update-store\n", stderr); return 1; }
    if (driver && !std::strcmp(driver, "d3d12")) driver = "direct3d12";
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
    const bool borderless = inlay_chrome::enabled(frame_mode, capture.png != nullptr);
    SDL_Window* window = nullptr;
    if (title && !capture.png)
        window = etch_create_desktop_window(title, 1280, 800, inlay_chrome::flags(borderless));
    auto desc = etch_context_desc_default();
    desc.window = window;
    desc.headless = capture.png != nullptr;
    desc.gpu_driver = driver;
    EtchContext* ctx = title && (window || capture.png) ? etch_create_context(&desc) : nullptr;
    if (ctx && borderless) inlay_chrome::install(window);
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
    InlayUpdateStore* store = nullptr;
    release_services::AppState storage;
    const bool loaded = ready && load_authenticated_release(surface, bundle, directory, candidate, port, data_dir,
                                                            storage, &store);
    const bool ok = loaded && run(ctx, surface, window, capture, store, data_dir ? &storage : nullptr, title, borderless);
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
    inlay_update_store_close(store);
    if (ctx) etch_destroy_context(ctx);
    SDL_DestroyWindow(window);
    SDL_free(title);
    SDL_free(name_file);
    SDL_free(bundle);
    SDL_Quit();
    return ok ? 0 : 1;
}
