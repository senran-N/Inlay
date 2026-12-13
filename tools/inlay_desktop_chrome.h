#pragma once
#include <etch/etch_c.h>
#include <SDL3/SDL.h>

// Same desktop frame for the preview and the packaged app. Offscreen renders
// capture content only unless a frame was explicitly requested.
namespace inlay_chrome {
enum class Mode { Auto, System, Borderless };
inline bool enabled(Mode mode, bool headless) noexcept {
    return mode == Mode::Borderless || (mode == Mode::Auto && !headless);
}
inline SDL_WindowFlags flags(bool custom) noexcept {
    SDL_WindowFlags result = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
#if defined(__APPLE__)
    // Etch extends the content view under the native traffic lights.
    (void)custom;
#else
    if (custom) result |= SDL_WINDOW_BORDERLESS;
#endif
    return result;
}
// The first frame has no prior layout. Resolve the logical viewport now so
// responsive classes don't build a phone layout before switching to desktop.
inline float viewport_width(EtchContext* ctx, SDL_Window* window, uint32_t offscreen_width) noexcept {
    int pixels = int(offscreen_width);
    if (window) SDL_GetWindowSizeInPixels(window, &pixels, nullptr);
    return float(pixels) / etch_dpi_scale(ctx);
}
inline void install(SDL_Window* window) noexcept {
    auto desc = etch_window_chrome_desc_default();
    desc.enabled = true;
    etch_set_window_chrome(&desc, window);
    if (window) etch_set_desktop_window_min_size(window, 300, 200);
}
inline bool begin(SDL_Window* window, const char* title) noexcept {
    auto bar = etch_title_bar_desc_default();
    bar.window = window;
    bar.background = etch_get_theme(etch_current_context()).bg_surface;
    bar.show_bottom_border = false;
    bar.padding.left = 16.f;
    if (!etch_begin_title_bar(&bar)) return false;
    auto label = etch_box_desc_default();
    label.width = etch_sizing_grow(0, 0);
    label.shrink_width = true;
    label.window_drag_passthrough = true;
    etch_begin_box(&label);
    auto text = etch_text_desc_default();
    text.font_size_px = 12.f;
    text.font_id = ETCH_FONT_MEDIUM;
    text.ellipsis = true;
    text.max_lines = 1;
    text.wrap = false;
    etch_text(etch_str_cstr(title), &text);
    etch_end_box();
    return true;
}
inline void end(SDL_Window* window) noexcept {
#if !defined(__APPLE__)
    auto buttons = etch_window_caption_buttons_desc_default();
    buttons.window = window;
    etch_window_caption_buttons(&buttons);
#else
    (void)window;
#endif
    etch_end_title_bar();
}
} // namespace inlay_chrome
