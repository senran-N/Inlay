#pragma once

#include "inlay_ui_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

#include <SDL3/SDL_keycode.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct InlayMediaSlot {
    uint32_t id;
    bool video, playing, desired, ended, had_seek, audio_seek, clock_primed, audio_buffering;
    float rate, last_seek;
    double position, anchor, last_event;
    uint64_t seen, duration;
    size_t animated_vram;
    bool budget_retry, recognized_animation, error_reported;
    uint64_t blocked_epoch;
    char* key;
    char* snapshot;
    EtchAnimatedImage* animation;
    EtchVideoSurface* movie;
};

constexpr uint32_t kRetainedDocs = 16u;
constexpr uint32_t kTermCacheCap = 8u;
constexpr uint32_t kTableSortCacheCap = 8u;
constexpr uint32_t kSkeletonCacheCap = 64u;
constexpr uint32_t kTableCellHardCap = 262144u;
constexpr uint32_t kTableRowHardCap = 65536u;
constexpr uint32_t kTableColHardCap = 16384u;
constexpr uint32_t kMenuItemHardCap = 16384u;
constexpr uint32_t kMaxEventJsonBytes = 65536u;

inline void inlay_ui_apply_surface(EtchBoxDesc& box, const EtchTheme& theme, EtchMaterial material) noexcept {
    const auto surface = etch_surface_style(&theme, material);
    box.background = surface.fill;
    box.border_color = surface.border;
    box.border_width = 1.f;
    box.radius = etch_corners_all(surface.radius);
    box.elevation = surface.elevation;
    box.top_rim_alpha = surface.rim;
    box.continuous_corners = true;
}

inline EtchMotionRole inlay_ui_motion_role(const ColdVisualStyle* cold, EtchMotionRole fallback) noexcept {
    return cold && cold->motion ? static_cast<EtchMotionRole>(cold->motion - 1u) : fallback;
}

inline EtchMotionRecipe inlay_ui_motion(const ColdVisualStyle* cold, EtchMotionRole fallback) noexcept {
    return etch_motion_recipe(inlay_ui_motion_role(cold, fallback));
}

inline void inlay_ui_push_motion(EtchMotionRecipe motion, float opacity, float direction = 1.f) noexcept {
    auto layer = etch_layer_desc_default();
    layer.opacity = opacity;
    const float scale = motion.scale + (1.f - motion.scale) * opacity;
    layer.scale = {scale, scale};
    layer.translate = {0.f, (1.f - opacity) * motion.offset_y * direction};
    layer.animating = true;
    etch_push_layer(&layer);
}

inline bool allows_hover(const InlaySurface* s) noexcept {
    return etch_pointer_state(s->etch).kind != ETCH_POINTER_TOUCH;
}

inline EtchSizing min_touch_size(EtchSizing size, float minimum) noexcept {
    if (size.kind == ETCH_SIZING_FIXED) return etch_sizing_fixed(std::fmax(size.value, minimum));
    size.min = std::fmax(size.min, minimum);
    if (size.max > 0.f) size.max = std::fmax(size.max, size.min);
    return size;
}

inline bool use_default_touch_height(const InlaySurface* s, const NodeStyle& st) noexcept {
    return etch_is_touch_density(s->etch) &&
        ((st.flags2 & Nf2HExplicit) == 0u || st.h_kind != uint8_t(ETCH_SIZING_FIXED));
}

inline uint64_t hash_u64_mix(uint64_t h, uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

inline bool hidden_child(const InlaySurface* s, uint32_t index) noexcept {
    return (s->tree.styles[index].flags3 & (Nf3Hidden | Nf3ClassHidden)) != 0u;
}

inline EtchStr find_subtree_label(const InlaySurface* s, uint32_t first_child) noexcept {
    for (uint32_t at = first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (hidden_child(s, at)) continue;
        if (s->tree.nodes[at].text.length > 0u) return s->tree.nodes[at].text;
    }
    return {};
}

inline bool has_event(TextSlice action, uint32_t handler) noexcept {
    return action.len > 0u || handler != INLAY_UI_NONE;
}

inline void queue_slice_event(InlaySurface* s, WidgetEvents* events,
                              TextSlice action, uint32_t handler,
                              EtchStr payload, bool is_click = false) {
    if (!has_event(action, handler)) return;
    inlay_ui_queue_event(s, events, inlay_ui_slice(s, action), handler, payload, is_click);
}

inline EtchColor resolve_ref(ColorRef ref, const EtchTheme& theme, EtchColor fallback) noexcept {
    return ref.set ? inlay_ui_resolve_color(ref, theme, fallback) : fallback;
}

// A declared zero width cancels a less-specific ring. Keep the native
// control's own border independent of this optional visual treatment.
struct InlayRing { EtchColor color; float width; };
inline InlayRing inlay_ui_ring(const ColdVisualStyle& style, const EtchTheme& theme,
                               bool focused, bool within) noexcept {
    const auto resolve = [&](ColorRef color, float width) noexcept -> InlayRing {
        return {resolve_ref(color, theme, theme.focus_ring), width < 0.f ? 2.f : width};
    };
    if (focused && style.focus_ring_color.set) return resolve(style.focus_ring_color, style.focus_ring_width);
    if (within && (style.cflags2 & Cf2FwRing)) return resolve(style.fw_ring, style.fw_ring_width);
    if ((style.cflags2 & Cf2StaticRing) && style.static_ring_color.set)
        return resolve(style.static_ring_color, style.static_ring_width);
    return {};
}

inline bool has_explicit_w(const InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold) noexcept {
    return (st.flags2 & Nf2WExplicit) != 0u || (cold && (cold->w_min > 0.f || cold->w_max > 0.f)) ||
           (s && !s->draw_parent_col && (st.flags & NfHasFlexGrow) != 0u && st.flex_grow > 0.f);
}

inline bool has_explicit_h(const InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold) noexcept {
    return (st.flags2 & Nf2HExplicit) != 0u || (cold && (cold->h_min > 0.f || cold->h_max > 0.f)) ||
           (s && s->draw_parent_col && (st.flags & NfHasFlexGrow) != 0u && st.flex_grow > 0.f);
}

inline bool is_activated(uint32_t id) noexcept {
    return etch_clicked(id) ||
           (etch_focused(id) && (etch_key_pressed(SDLK_RETURN, false) ||
                                 etch_key_pressed(SDLK_KP_ENTER, false) ||
                                 etch_key_pressed(SDLK_SPACE, false)));
}

inline void set_rect_linear_gradient(EtchRectDrawDesc& d, EtchColor start, EtchColor end,
                                     float dx, float dy) noexcept {
    d.fill = start;
    auto g = etch_gradient_desc_default();
    g.kind = ETCH_GRADIENT_LINEAR;
    g.dir = {dx, dy};
    g.stop_count = 2u;
    g.stops[0] = {start, 0.f};
    g.stops[1] = {end, 1.f};
    d.gradient = g;
}

inline bool subtree_clicked(const InlaySurface* s, uint32_t first_child, uint32_t parent_id, uint32_t depth = 0u) noexcept {
    if (depth >= 16u) return false;
    for (uint32_t at = first_child; at != INLAY_UI_NONE && at < s->tree.node_count; at = s->tree.nodes[at].next_sibling) {
        const auto& child = s->tree.nodes[at];
        const uint32_t cid = etch_id_index(parent_id, child.id);
        if (etch_clicked(cid)) return true;
        if (child.first_child != INLAY_UI_NONE && subtree_clicked(s, child.first_child, cid, depth + 1u)) {
            return true;
        }
    }
    return false;
}

inline bool subtree_right_clicked(const InlaySurface* s, uint32_t first_child, uint32_t parent_id, uint32_t depth = 0u) noexcept {
    if (depth >= 16u) return false;
    for (uint32_t at = first_child; at != INLAY_UI_NONE && at < s->tree.node_count; at = s->tree.nodes[at].next_sibling) {
        const auto& child = s->tree.nodes[at];
        const uint32_t cid = etch_id_index(parent_id, child.id);
        if (etch_right_clicked(cid)) return true;
        if (child.first_child != INLAY_UI_NONE && subtree_right_clicked(s, child.first_child, cid, depth + 1u)) {
            return true;
        }
    }
    return false;
}

inline bool subtree_pressed(const InlaySurface* s, uint32_t first_child, uint32_t parent_id, uint32_t depth = 0u) noexcept {
    if (depth >= 16u) return false;
    for (uint32_t at = first_child; at != INLAY_UI_NONE && at < s->tree.node_count; at = s->tree.nodes[at].next_sibling) {
        const auto& child = s->tree.nodes[at];
        const uint32_t cid = etch_id_index(parent_id, child.id);
        if (etch_pressed(cid)) return true;
        if (child.first_child != INLAY_UI_NONE && subtree_pressed(s, child.first_child, cid, depth + 1u)) {
            return true;
        }
    }
    return false;
}

template <typename Fn>
inline bool peek_str_prop(InlaySurface* s, JSValueConst obj, const char* name, Fn&& fn) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    size_t n = 0u;
    const char* chars = JS_ToCStringLen(s->js, &n, v);
    bool matched = false;
    if (chars) {
        matched = fn(chars, n);
        JS_FreeCString(s->js, chars);
    }
    JS_FreeValue(s->js, v);
    return matched;
}

inline bool parse_color_prop(InlaySurface* s, JSValueConst obj, const char* name, ColorRef* out) {
    return peek_str_prop(s, obj, name, [&](const char* chars, size_t len) noexcept {
        const ColorRef c = inlay_ui_parse_color(chars, len);
        if (!c.set) return false;
        *out = c;
        return true;
    });
}

inline bool read_array_length(InlaySurface* s, JSValueConst arr, uint32_t* out_len) {
    const JSValue lv = JS_GetPropertyStr(s->js, arr, "length");
    uint32_t n = 0u;
    const bool ok = JS_ToUint32(s->js, &n, lv) == 0;
    JS_FreeValue(s->js, lv);
    if (ok) *out_len = n;
    return ok;
}

inline bool parse_align_x_token(const char* chars, size_t len, EtchAlignX* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "left") || inlay_ui_str_eq(chars, len, "start")) {
        *out = ETCH_ALIGN_X_LEFT;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "center")) {
        *out = ETCH_ALIGN_X_CENTER;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "right") || inlay_ui_str_eq(chars, len, "end")) {
        *out = ETCH_ALIGN_X_RIGHT;
        return true;
    }
    return false;
}

struct FrameJsonBuf {
    char* data;
    uint32_t len;
    uint32_t cap;
    bool overflow;
};

inline uint32_t frame_json_cap(uint32_t quoted_bytes, uint32_t overhead) noexcept {
    const uint32_t max_raw = (kMaxEventJsonBytes - overhead) / 6u;
    return quoted_bytes >= max_raw ? kMaxEventJsonBytes : (quoted_bytes * 6u + overhead);
}

inline FrameJsonBuf frame_json_begin(EtchContext* ctx, uint32_t cap) noexcept {
    if (cap > kMaxEventJsonBytes) cap = kMaxEventJsonBytes;
    char* mem = static_cast<char*>(etch_frame_arena_alloc(ctx, cap, 1u));
    return {mem, 0u, mem ? cap : 0u, mem == nullptr};
}

inline void frame_json_raw(FrameJsonBuf& b, const char* s, uint32_t n) noexcept {
    if (n == 0u) return;
    if (!b.data || n > b.cap - b.len) {
        b.overflow = true;
        return;
    }
    std::memcpy(b.data + b.len, s, n);
    b.len += n;
}

inline void frame_json_lit(FrameJsonBuf& b, const char* lit) noexcept {
    frame_json_raw(b, lit, static_cast<uint32_t>(std::strlen(lit)));
}

inline void frame_json_u32(FrameJsonBuf& b, uint32_t v) noexcept {
    char tmp[16] = {};
    const int n = std::snprintf(tmp, sizeof(tmp), "%u", v);
    if (n > 0) frame_json_raw(b, tmp, static_cast<uint32_t>(n));
}

inline void frame_json_u64(FrameJsonBuf& b, uint64_t v) noexcept {
    char tmp[24] = {};
    const int n = std::snprintf(tmp, sizeof(tmp), "%llu", static_cast<unsigned long long>(v));
    if (n > 0) frame_json_raw(b, tmp, static_cast<uint32_t>(n));
}

inline void frame_json_i32(FrameJsonBuf& b, int32_t v) noexcept {
    char tmp[16] = {};
    const int n = std::snprintf(tmp, sizeof(tmp), "%d", v);
    if (n > 0) frame_json_raw(b, tmp, static_cast<uint32_t>(n));
}

inline void frame_json_f32(FrameJsonBuf& b, float v) noexcept {
    if (!std::isfinite(v)) v = 0.f;
    char tmp[32] = {};
    const int n = std::snprintf(tmp, sizeof(tmp), "%.3f", double(v));
    if (n > 0) frame_json_raw(b, tmp, static_cast<uint32_t>(n));
}

inline void frame_json_bool(FrameJsonBuf& b, bool v) noexcept {
    frame_json_lit(b, v ? "true" : "false");
}

inline void frame_json_quoted(FrameJsonBuf& b, EtchStr str) noexcept {
    frame_json_raw(b, "\"", 1u);
    for (uint32_t i = 0u; i < str.length; ++i) {
        const uint8_t ch = static_cast<uint8_t>(str.chars[i]);
        switch (ch) {
            case '"':  frame_json_raw(b, "\\\"", 2u); break;
            case '\\': frame_json_raw(b, "\\\\", 2u); break;
            case '\b': frame_json_raw(b, "\\b", 2u); break;
            case '\f': frame_json_raw(b, "\\f", 2u); break;
            case '\n': frame_json_raw(b, "\\n", 2u); break;
            case '\r': frame_json_raw(b, "\\r", 2u); break;
            case '\t': frame_json_raw(b, "\\t", 2u); break;
            default:
                if (ch < 0x20u) {
                    char esc[7] = {};
                    std::snprintf(esc, sizeof(esc), "\\u%04x", unsigned(ch));
                    frame_json_raw(b, esc, 6u);
                } else {
                    const char c = static_cast<char>(ch);
                    frame_json_raw(b, &c, 1u);
                }
                break;
        }
    }
    frame_json_raw(b, "\"", 1u);
}

inline EtchStr frame_json_finish(const FrameJsonBuf& b) noexcept {
    return (b.data && !b.overflow) ? EtchStr{b.data, b.len, false} : EtchStr{};
}

EtchStr inlay_ui_input_json(EtchContext* ctx, const char* text, uint32_t length);
void inlay_ui_dispatch_dnd_and_keys(InlaySurface* s, const ColdVisualStyle* cold, uint32_t id, WidgetEvents* events);
EtchColor inlay_ui_resolve_live_text_color(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                                  uint32_t id, const EtchTheme& theme, EtchColor fallback, bool inherit = true) noexcept;

// Form widgets (src/inlay_ui_widgets_forms.cpp)
void inlay_ui_draw_choice_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                 const EtchTheme& theme, WidgetEvents* events);
void inlay_ui_draw_code_editor_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                      const EtchTheme& theme, WidgetEvents* events);
void inlay_ui_draw_input_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                const EtchTheme& theme, WidgetEvents* events);
void inlay_ui_draw_tabs_widget(InlaySurface* s, uint32_t index, uint32_t id,
                               const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_draw_select_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                 const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_radio_group_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_radio_group_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                                      const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_toggle_group_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_toggle_group_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                                       const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_color_picker_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_color_picker_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                                       const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_view_zone_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);

// Overlay widgets (src/inlay_ui_widgets_overlays.cpp)
bool inlay_ui_parse_menu_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_menu_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                               uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_draw_context_menu_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                       uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_toast_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_toast_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                                uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_dock_space_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_dock_space_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                     uint32_t id, const EtchTheme& theme, WidgetEvents* events);
bool inlay_ui_parse_dock_pane_widget(InlaySurface* s, JSValueConst props, bool has_props,
                                     InlayUiNode& node, NodeStyle& st);
bool inlay_ui_parse_sheet_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_sheet_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                                uint32_t id, const EtchTheme& theme, WidgetEvents* events);
bool inlay_ui_parse_hover_card_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_hover_card_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                     uint32_t id, const EtchTheme& theme, WidgetEvents* events);
bool inlay_ui_parse_portal_widget(InlaySurface* s, JSValueConst props, bool has_props,
                                  InlayUiNode& node, NodeStyle& st);
void inlay_ui_draw_portal_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                 uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_free_overlay_widget_caches(InlaySurface* s) noexcept;

// Content & rich surface widgets (src/inlay_ui_widgets_content.cpp)
bool inlay_ui_parse_doc_widget(InlaySurface* s, JSValueConst props, bool has_props,
                               InlayUiNode& node, NodeStyle& st);
void inlay_ui_draw_doc_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                              uint32_t id, uint32_t parent_id, const EtchTheme& theme,
                              bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_terminal_widget(InlaySurface* s, JSValueConst props, bool has_props,
                                    InlayUiNode& node, NodeStyle& st);
void inlay_ui_draw_terminal_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                   uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_avatar_widget(InlaySurface* s, JSValueConst props, bool has_props,
                                  InlayUiNode& node, NodeStyle& st);
void inlay_ui_draw_avatar_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                                 uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_accordion_widget(InlaySurface* s, JSValueConst props, bool has_props,
                                     InlayUiNode& node, NodeStyle& st);
void inlay_ui_draw_accordion_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                    uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_skeleton_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_skeleton_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                                   const EtchTheme& theme, bool use_layer);
bool inlay_ui_parse_diff_view_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_diff_view_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                                    const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_free_content_widget_caches(InlaySurface* s) noexcept;

// Picker widgets (src/inlay_ui_widgets_pickers.cpp)
bool inlay_ui_parse_picker(InlaySurface* s, JSValueConst props, InlayUiKind kind, NodeStyle& st);
void inlay_ui_draw_picker(InlaySurface* s, uint32_t index, uint32_t id, const EtchTheme& theme,
                          bool use_layer, WidgetEvents* events);

// Canvas & gesture widgets (src/inlay_ui_canvas.cpp)
bool inlay_ui_parse_canvas_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
bool inlay_ui_parse_canvas_child_widget(InlaySurface* s, InlayUiKind kind, JSValueConst props,
                                        bool has_props, NodeStyle& st);
void inlay_ui_draw_canvas_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                 uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_sortable(InlaySurface* s, InlayUiKind kind, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_sortable(InlaySurface* s, uint32_t index, uint32_t id,
                            const EtchTheme& theme, bool use_layer, WidgetEvents* events);
bool inlay_ui_parse_swipeable_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st);
void inlay_ui_draw_swipeable_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                                    uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events);
void inlay_ui_free_canvas_widget_caches(InlaySurface* s) noexcept;

#endif // INLAY_ENABLE_SCRIPT
