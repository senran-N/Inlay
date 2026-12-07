#include "inlay_ui_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_keycode.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }
bool allows_hover(const InlaySurface* s) noexcept {
    return etch_pointer_state(s->etch).kind != ETCH_POINTER_TOUCH;
}

EtchSizing min_touch_size(EtchSizing size, float minimum) noexcept {
    if (size.kind == ETCH_SIZING_FIXED) return etch_sizing_fixed(std::fmax(size.value, minimum));
    size.min = std::fmax(size.min, minimum);
    if (size.max > 0.f) size.max = std::fmax(size.max, size.min);
    return size;
}

bool use_default_touch_height(const InlaySurface* s, const NodeStyle& st) noexcept {
    return etch_is_touch_density(s->etch) &&
        ((st.flags2 & Nf2HExplicit) == 0u || st.h_kind != uint8_t(ETCH_SIZING_FIXED));
}

inline bool has_event(TextSlice action, uint32_t handler) noexcept {
    return action.len > 0u || handler != INLAY_UI_NONE;
}
inline const CoreNodeExtra* get_core_extra(const InlaySurface* s, uint32_t node_index) noexcept {
    return inlay_ui_get_core_extra(s, node_index);
}

float resolve_corner_val(float px, uint8_t tok, const EtchTheme& theme) noexcept {
    switch (tok) {
        case RadPanel:   return theme.radius_panel_px;
        case RadControl: return theme.radius_control_px;
        case RadInput:   return theme.radius_input_px;
        case RadSmall:   return theme.radius_small_px;
        case RadPill:    return theme.radius_pill_px;
        default:         return px;
    }
}

inline bool has_border_sides(EtchPadding sides) noexcept {
    return sides.left > 0.f || sides.right > 0.f || sides.top > 0.f || sides.bottom > 0.f;
}

inline bool has_sizing_override(const InlaySurface* s, const NodeStyle& st,
                                const ColdVisualStyle* cold, bool vertical) noexcept {
    if (s && (st.flags & NfHasFlexGrow) != 0u && st.flex_grow > 0.f &&
        (vertical == s->draw_parent_col)) {
        return true;
    }
    if (vertical) {
        return (st.flags2 & Nf2HExplicit) != 0u || (cold && (cold->h_min > 0.f || cold->h_max > 0.f));
    }
    return (st.flags2 & Nf2WExplicit) != 0u || (cold && (cold->w_min > 0.f || cold->w_max > 0.f));
}

EtchStr input_json(EtchContext* ctx, const char* text, uint32_t length) {
    size_t exact_len = 2u;
    for (uint32_t i = 0u; i < length; ++i) {
        const auto c = static_cast<uint8_t>(text[i]);
        if (c == '"' || c == '\\') exact_len += 2u;
        else if (c < 32u) exact_len += 6u;
        else exact_len += 1u;
    }
    auto* json = static_cast<char*>(etch_frame_arena_alloc(ctx, exact_len, 1u));
    if (!json) return {};
    constexpr char hex[] = "0123456789abcdef";
    uint32_t out = 0u;
    json[out++] = '"';
    for (uint32_t i = 0u; i < length; ++i) {
        const auto c = static_cast<uint8_t>(text[i]);
        if (c == '"' || c == '\\') {
            json[out++] = '\\';
            json[out++] = static_cast<char>(c);
        } else if (c < 32u) {
            std::memcpy(json + out, "\\u00", 4u);
            out += 4u;
            json[out++] = hex[c >> 4];
            json[out++] = hex[c & 15u];
        } else {
            json[out++] = static_cast<char>(c);
        }
    }
    json[out++] = '"';
    return {json, out, false};
}

struct UiMathDraw {
    InlayMathPrepared prep;
    EtchColor color;
    EtchPadding pad;
    EtchAlignX align_x;
    EtchAlignY align_y;
    bool has_align_x;
    bool has_align_y;
};

void draw_ui_math(EtchRect bounds, void* user) {
    const auto& d = *static_cast<const UiMathDraw*>(user);
    const float inner_w = std::fmax(0.f, bounds.w - d.pad.left - d.pad.right);
    const float inner_h = std::fmax(0.f, bounds.h - d.pad.top - d.pad.bottom);
    float ox = d.pad.left;
    float oy = d.pad.top;
    if (d.has_align_x && inner_w > d.prep.metrics.width) {
        if (d.align_x == ETCH_ALIGN_X_CENTER) ox += (inner_w - d.prep.metrics.width) * 0.5f;
        else if (d.align_x == ETCH_ALIGN_X_RIGHT) ox += (inner_w - d.prep.metrics.width);
    }
    if (d.has_align_y && inner_h > d.prep.metrics.height) {
        if (d.align_y == ETCH_ALIGN_Y_CENTER) oy += (inner_h - d.prep.metrics.height) * 0.5f;
        else if (d.align_y == ETCH_ALIGN_Y_BOTTOM) oy += (inner_h - d.prep.metrics.height);
    }
    inlay_math_draw_prepared(d.prep, {ox, oy}, d.color);
}

struct UiDiagramDraw {
    InlayDiagramResult result;
    InlayDiagramMeta meta;
    InlayDiagramDesc desc;
};

void draw_ui_diagram(EtchRect, void* user) {
    const auto& d = *static_cast<const UiDiagramDraw*>(user);
    inlay_diagram_draw(d.result, d.desc, d.meta);
}

struct UiIndetBarDraw {
    float phase;
    EtchColor fill;
    EtchCorners radius;
    bool reduced;
};

void draw_ui_indet_bar(EtchRect local, void* user) {
    const auto& d = *static_cast<const UiIndetBarDraw*>(user);
    if (local.w <= 1.f || local.h <= 0.f) return;
    const float pill_w = d.reduced ? (local.w * 0.40f) : std::fmax(16.f, local.w * 0.34f);
    const float x = d.reduced
        ? (local.w - pill_w) * 0.5f
        : ((local.w + pill_w) * d.phase - pill_w);
    auto r = etch_rect_draw_desc_default();
    r.rect = {x, 0.f, pill_w, local.h};
    r.fill = d.fill;
    r.radius = d.radius;
    etch_draw_rect(&r);
}

float eval_indet_phase(InlaySurface* s, uint32_t element_id, bool* out_reduced) noexcept {
    auto* e = ext(s);
    IndetPhaseSlot* slot = nullptr;
    for (uint32_t i = 0u; i < e->indet_slot_count; ++i) {
        if (e->indet_slots[i].element_id == element_id) {
            slot = &e->indet_slots[i];
            break;
        }
    }
    if (!slot) {
        if (e->indet_slot_count < 16u) {
            slot = &e->indet_slots[e->indet_slot_count++];
        } else {
            uint32_t victim = 0u;
            for (uint32_t i = 1u; i < 16u; ++i) {
                if (e->indet_slots[i].last_used_frame < e->indet_slots[victim].last_used_frame) {
                    victim = i;
                }
            }
            slot = &e->indet_slots[victim];
        }
        *slot = {};
        slot->element_id = element_id;
    }
    slot->last_used_frame = s->frame_counter;
    const uint32_t tween_id = etch_id_index(element_id, 0x9B01u);
    const EtchEasingSpec ease = etch_easing_in_out();
    constexpr float kHalfPeriodSec = 1.15f;

    if (!slot->initialized) {
        slot->initialized = true;
        (void)etch_tween(tween_id, 0.0f, kHalfPeriodSec, ease, 0.0f);
        const float probe = etch_tween(tween_id, 1.0f, kHalfPeriodSec, ease, 0.0f);
        slot->reduced = (probe > 0.5f);
        slot->target = slot->reduced ? 0.5f : 1.0f;
        *out_reduced = slot->reduced;
        return slot->reduced ? 0.5f : probe;
    }
    *out_reduced = slot->reduced;
    if (slot->reduced) return 0.5f;

    float val = etch_tween(tween_id, slot->target, kHalfPeriodSec, ease, 0.0f);
    if (slot->target > 0.5f && val >= 0.995f) {
        slot->target = 0.0f;
        val = etch_tween(tween_id, 0.0f, kHalfPeriodSec, ease, 0.0f);
    } else if (slot->target < 0.5f && val <= 0.005f) {
        slot->target = 1.0f;
        val = etch_tween(tween_id, 1.0f, kHalfPeriodSec, ease, 0.0f);
    }
    return std::fmin(1.f, std::fmax(0.f, val));
}

EditorScrollSlot* find_or_add_editor_slot(InlaySurface* s, uint32_t element_id) noexcept {
    constexpr uint32_t kMaxEditorSlots = 256u;
    for (uint32_t i = 0u; i < s->editor_scroll_state_count; ++i) {
        if (s->editor_scroll_states[i].element_id == element_id) {
            s->editor_scroll_states[i].last_used_frame = s->frame_counter;
            return &s->editor_scroll_states[i];
        }
    }
    EditorScrollSlot* slot = nullptr;
    if (s->editor_scroll_state_count < kMaxEditorSlots &&
        inlay_grow_pod(s->editor_scroll_states, s->editor_scroll_state_cap,
                       s->editor_scroll_state_count + 1u, 8u, kMaxEditorSlots)) {
        slot = &s->editor_scroll_states[s->editor_scroll_state_count++];
        *slot = {};
    } else if (s->editor_scroll_state_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->editor_scroll_state_count; ++i) {
            if (s->editor_scroll_states[i].last_used_frame < s->editor_scroll_states[victim].last_used_frame) {
                victim = i;
            }
        }
        slot = &s->editor_scroll_states[victim];
        SDL_free(slot->applied_folds);
        *slot = {};
    } else {
        return nullptr;
    }
    slot->element_id = element_id;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

inline uint64_t hash_u64_mix(uint64_t h, uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

SplitSyncEntry* find_or_add_split_sync(InlaySurface* s, uint32_t element_id, float init_ratio) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->split_sync_count; ++i) {
        if (e->split_sync[i].element_id == element_id) {
            e->split_sync[i].last_used_frame = s->frame_counter;
            return &e->split_sync[i];
        }
    }
    SplitSyncEntry* slot = nullptr;
    if (e->split_sync_count < 16u) {
        slot = &e->split_sync[e->split_sync_count++];
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < 16u; ++i) {
            if (e->split_sync[i].last_used_frame < e->split_sync[victim].last_used_frame) victim = i;
        }
        slot = &e->split_sync[victim];
    }
    *slot = {element_id, init_ratio, init_ratio, s->frame_counter};
    return slot;
}

HoverTrackEntry* find_or_add_hover_track(InlaySurface* s, uint32_t element_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->hover_track_count; ++i) {
        if (e->hover_track[i].element_id == element_id) {
            e->hover_track[i].last_used_frame = s->frame_counter;
            return &e->hover_track[i];
        }
    }
    HoverTrackEntry* slot = nullptr;
    if (e->hover_track_count < 32u) {
        slot = &e->hover_track[e->hover_track_count++];
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < 32u; ++i) {
            if (e->hover_track[i].last_used_frame < e->hover_track[victim].last_used_frame) victim = i;
        }
        slot = &e->hover_track[victim];
    }
    *slot = {element_id, false, false, s->frame_counter};
    return slot;
}

bool is_activated(uint32_t id) noexcept {
    return etch_clicked(id) ||
           (etch_focused(id) && (etch_key_pressed(SDLK_RETURN, false) ||
                                 etch_key_pressed(SDLK_KP_ENTER, false) ||
                                 etch_key_pressed(SDLK_SPACE, false)));
}

void dispatch_hover_focus(InlaySurface* s, const ColdVisualStyle* cold,
                          uint32_t id, WidgetEvents* events) {
    if (!cold) return;
    const bool want_hover = has_event(cold->on_hover_action, cold->on_hover_handler);
    const bool want_focus = has_event(cold->on_focus_action, cold->on_focus_handler);
    if (!want_hover && !want_focus) return;
    auto* tr = find_or_add_hover_track(s, id);
    if (want_hover) {
        const bool hovered = etch_hovered(id);
        if (tr->hovered != hovered) {
            tr->hovered = hovered;
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_hover_action),
                                 cold->on_hover_handler,
                                 hovered ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
        }
    }
    if (want_focus) {
        const bool focused = etch_focused(id);
        if (tr->focused != focused) {
            tr->focused = focused;
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_focus_action),
                                 cold->on_focus_handler,
                                 focused ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
        }
    }
}

FormStateEntry* find_or_add_form_state(InlaySurface* s, uint32_t element_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->form_state_count; ++i) {
        if (e->form_states[i].element_id == element_id) {
            e->form_states[i].last_used_frame = s->frame_counter;
            return &e->form_states[i];
        }
    }
    FormStateEntry* slot = nullptr;
    if (e->form_state_count < kFormStateHardCap &&
        inlay_grow_pod(e->form_states, e->form_state_cap, e->form_state_count + 1u,
                       kFormStateInitCap, kFormStateHardCap)) {
        slot = &e->form_states[e->form_state_count++];
    } else if (e->form_state_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < e->form_state_count; ++i) {
            if (e->form_states[i].last_used_frame < e->form_states[victim].last_used_frame) victim = i;
        }
        slot = &e->form_states[victim];
    } else {
        return nullptr;
    }
    *slot = {element_id, 0u, false, s->frame_counter};
    return slot;
}

uint32_t utf8_codepoint_count(const char* chars, uint32_t byte_len) noexcept {
    if (!chars || byte_len == 0u) return 0u;
    uint32_t count = 0u;
    size_t pos = 0u;
    while (pos < byte_len) {
        (void)inlay_utf8_next(chars, byte_len, &pos);
        ++count;
    }
    return count;
}

bool validate_email_str(const char* val, uint32_t len) noexcept {
    uint32_t at_pos = UINT32_MAX;
    for (uint32_t i = 0u; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(val[i]);
        if (c <= 32u || c == 127u) return false;
        if (c == '@') {
            if (at_pos != UINT32_MAX) return false;
            at_pos = i;
        }
    }
    if (at_pos == UINT32_MAX || at_pos == 0u || at_pos + 3u >= len) return false;
    const uint32_t dom_start = at_pos + 1u;
    if (val[dom_start] == '.' || val[len - 1u] == '.') return false;
    bool has_dot = false;
    for (uint32_t i = dom_start; i < len; ++i) {
        if (val[i] == '.') {
            if (i > dom_start && val[i - 1u] == '.') return false;
            has_dot = true;
        }
    }
    return has_dot;
}

bool validate_number_str(const char* val, uint32_t len) noexcept {
    uint32_t lo = 0u;
    while (lo < len && (val[lo] == ' ' || val[lo] == '\t' || val[lo] == '\r' || val[lo] == '\n')) ++lo;
    uint32_t hi = len;
    while (hi > lo && (val[hi - 1u] == ' ' || val[hi - 1u] == '\t' || val[hi - 1u] == '\r' || val[hi - 1u] == '\n')) --hi;
    if (lo >= hi || hi - lo >= 128u) return false;
    char tmp[128] = {};
    std::memcpy(tmp, val + lo, hi - lo);
    char* end = nullptr;
    const double d = std::strtod(tmp, &end);
    return end == tmp + (hi - lo) && std::isfinite(d);
}

bool validate_url_str(const char* val, uint32_t len) noexcept {
    for (uint32_t i = 0u; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(val[i]);
        if (c <= 32u || c == 127u) return false;
    }
    auto ci_eq = [](char a, char b) noexcept {
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a' - 'A'));
        return a == b;
    };
    uint32_t host_off = 0u;
    if (len > 7u && ci_eq(val[0], 'h') && ci_eq(val[1], 't') && ci_eq(val[2], 't') &&
        ci_eq(val[3], 'p') && val[4] == ':' && val[5] == '/' && val[6] == '/') {
        host_off = 7u;
    } else if (len > 8u && ci_eq(val[0], 'h') && ci_eq(val[1], 't') && ci_eq(val[2], 't') &&
               ci_eq(val[3], 'p') && ci_eq(val[4], 's') && val[5] == ':' && val[6] == '/' && val[7] == '/') {
        host_off = 8u;
    } else {
        return false;
    }
    if (host_off >= len || val[host_off] == '/' || val[host_off] == '.') return false;
    return true;
}

bool validate_input_field(const InlaySurface* s, const CoreNodeExtra* extra,
                          const char* val, uint32_t byte_len,
                          char out_err[96], EtchStr* out_err_str) noexcept {
    if (extra && extra->field_error.len > 0u) {
        *out_err_str = inlay_ui_slice(s, extra->field_error);
        return false;
    }
    if (!extra) return true;
    const bool req = (extra->flags & CefInputRequired) != 0u;
    const bool has_min = (extra->flags & CefInputHasMinLen) != 0u;
    const bool has_max = (extra->flags & CefInputHasMaxLen) != 0u;
    const bool has_pat = extra->field_pattern.len > 0u;
    const EtchTextInputKind kind = extra->mobile_input.kind;
    const bool has_kind_check = (kind == ETCH_TEXT_INPUT_KIND_EMAIL ||
                                 kind == ETCH_TEXT_INPUT_KIND_NUMBER ||
                                 kind == ETCH_TEXT_INPUT_KIND_URL);
    if (!req && !has_min && !has_max && !has_pat && !has_kind_check) return true;

    bool non_ws = false;
    for (uint32_t i = 0u; i < byte_len; ++i) {
        const char c = val[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            non_ws = true;
            break;
        }
    }
    if (req && !non_ws) {
        *out_err_str = inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
        return false;
    }
    const auto format_len_msg = [](EtchStr custom, const char* def_fmt, const char* fallback_lit,
                                   uint32_t limit, char out[96]) noexcept -> EtchStr {
        if (custom.length > 0u) {
            char num[24] = {};
            const int nl = std::snprintf(num, sizeof(num), "%u", limit);
            const uint32_t nlen = nl > 0 ? static_cast<uint32_t>(nl) : 0u;
            InlayTextBuf tb{out, 96u, 0u};
            uint32_t i = 0u;
            while (i < custom.length) {
                if (custom.chars[i] == '{') {
                    uint32_t end = i + 1u;
                    while (end < custom.length && custom.chars[end] != '}') ++end;
                    if (end < custom.length) {
                        const char* tok = custom.chars + i + 1u;
                        const uint32_t tlen = end - (i + 1u);
                        if (inlay_ui_str_eq(tok, tlen, "min") || inlay_ui_str_eq(tok, tlen, "max") ||
                            inlay_ui_str_eq(tok, tlen, "n") || inlay_ui_str_eq(tok, tlen, "count")) {
                            tb.write(num, nlen);
                            i = end + 1u;
                            continue;
                        }
                    }
                }
                tb.write_char(custom.chars[i++]);
            }
            const uint32_t written = tb.finish();
            return EtchStr{out, written < 95u ? written : 95u, false};
        }
        const int n = std::snprintf(out, 96u, def_fmt, limit);
        return n > 0 ? EtchStr{out, static_cast<uint32_t>(n < 96 ? n : 95), false}
                     : EtchStr{fallback_lit, static_cast<uint32_t>(std::strlen(fallback_lit)), false};
    };
    const uint32_t cp_len = utf8_codepoint_count(val, byte_len);
    if (has_min && cp_len < extra->min_length) {
        *out_err_str = format_len_msg(inlay_ui_surface_str(s, InlayUiStrFieldTooShort, EtchStr{}),
                                      "Minimum %u characters", "Too short", extra->min_length, out_err);
        return false;
    }
    if (has_max && cp_len > extra->max_length) {
        *out_err_str = format_len_msg(inlay_ui_surface_str(s, InlayUiStrFieldTooLong, EtchStr{}),
                                      "Maximum %u characters", "Too long", extra->max_length, out_err);
        return false;
    }
    if (non_ws) {
        if (kind == ETCH_TEXT_INPUT_KIND_EMAIL && !validate_email_str(val, byte_len)) {
            *out_err_str = ETCH_STR_LIT("Please enter a valid email address");
            return false;
        }
        if (kind == ETCH_TEXT_INPUT_KIND_NUMBER && !validate_number_str(val, byte_len)) {
            *out_err_str = ETCH_STR_LIT("Please enter a valid number");
            return false;
        }
        if (kind == ETCH_TEXT_INPUT_KIND_URL && !validate_url_str(val, byte_len)) {
            *out_err_str = ETCH_STR_LIT("Please enter a valid URL");
            return false;
        }
        if (has_pat && !inlay_ui_pattern_match(inlay_ui_slice(s, extra->field_pattern), {val, byte_len, false})) {
            *out_err_str = ETCH_STR_LIT("Value does not match the required pattern");
            return false;
        }
    }
    return true;
}

struct ArenaJsonWriter {
    char* data;
    uint32_t len;
    uint32_t cap;
    bool overflow;
};

ArenaJsonWriter arena_json_begin(EtchContext* ctx, uint32_t cap) noexcept {
    if (cap > 262144u) cap = 262144u;
    char* mem = static_cast<char*>(etch_frame_arena_alloc(ctx, cap, 1u));
    return {mem, 0u, mem ? cap : 0u, mem == nullptr};
}

void arena_json_raw(ArenaJsonWriter& w, const char* s, uint32_t n) noexcept {
    if (n == 0u) return;
    if (!w.data || n > w.cap - w.len) {
        w.overflow = true;
        return;
    }
    std::memcpy(w.data + w.len, s, n);
    w.len += n;
}

void arena_json_quoted(ArenaJsonWriter& w, EtchStr str) noexcept {
    constexpr char hex[] = "0123456789abcdef";
    arena_json_raw(w, "\"", 1u);
    for (uint32_t i = 0u; i < str.length; ++i) {
        const uint8_t c = static_cast<uint8_t>(str.chars[i]);
        switch (c) {
            case '"':  arena_json_raw(w, "\\\"", 2u); break;
            case '\\': arena_json_raw(w, "\\\\", 2u); break;
            case '\b': arena_json_raw(w, "\\b", 2u); break;
            case '\f': arena_json_raw(w, "\\f", 2u); break;
            case '\n': arena_json_raw(w, "\\n", 2u); break;
            case '\r': arena_json_raw(w, "\\r", 2u); break;
            case '\t': arena_json_raw(w, "\\t", 2u); break;
            default:
                if (c < 0x20u) {
                    const char esc[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15u]};
                    arena_json_raw(w, esc, 6u);
                } else {
                    const char ch = static_cast<char>(c);
                    arena_json_raw(w, &ch, 1u);
                }
                break;
        }
    }
    arena_json_raw(w, "\"", 1u);
}

EtchStr arena_json_finish(const ArenaJsonWriter& w) noexcept {
    return (w.data && !w.overflow) ? EtchStr{w.data, w.len, false} : EtchStr{};
}

uint32_t hash_str_bytes(EtchStr s) noexcept {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < s.length; ++i) {
        h ^= static_cast<uint8_t>(s.chars[i]);
        h *= 16777619u;
    }
    return h ? h : 1u;
}

void dispatch_dnd_and_keys(InlaySurface* s, const ColdVisualStyle* cold, uint32_t id, WidgetEvents* events) {
    if (!cold || !events) return;
    if (cold->dnd_idx != INLAY_UI_NONE && cold->dnd_idx < s->tree.dnd_spec_count) {
        const NodeDndSpec& dnd = s->tree.dnd_specs[cold->dnd_idx];
        if (dnd.draggable) {
            const EtchStr kind_s = inlay_ui_slice(s, dnd.drag_kind);
            const uint32_t kind_h = kind_s.length > 0u ? hash_str_bytes(kind_s) : etch_id("item");
            const EtchStr lbl = dnd.drag_label.len ? inlay_ui_frame_text(s, inlay_ui_slice(s, dnd.drag_label))
                                                   : ETCH_STR_LIT("item");
            const EtchStr dat = inlay_ui_slice(s, dnd.drag_data);
            (void)etch_begin_drag_payload(id, kind_h, lbl, dat.chars, dat.length, 0u, 0u);
        }
        if (has_event(dnd.on_drop_action, dnd.on_drop_handler)) {
            const EtchStr acc_s = inlay_ui_slice(s, dnd.drop_accept);
            const uint32_t acc_h = acc_s.length > 0u ? hash_str_bytes(acc_s) : 0u;
            EtchDragPayloadView pv = {};
            if (etch_accept_drag_payload(id, acc_h, &pv)) {
                const uint32_t cap = pv.label.length * 6u + pv.size * 6u + 96u;
                ArenaJsonWriter w = arena_json_begin(s->etch, cap);
                arena_json_raw(w, "{\"kindHash\":", 12u);
                char kh[24];
                const int kn = std::snprintf(kh, sizeof(kh), "%u", pv.kind_hash);
                if (kn > 0) arena_json_raw(w, kh, uint32_t(kn));
                arena_json_raw(w, ",\"label\":", 9u);
                arena_json_quoted(w, pv.label);
                arena_json_raw(w, ",\"data\":", 8u);
                arena_json_quoted(w, {static_cast<const char*>(pv.data), pv.size, false});
                arena_json_raw(w, "}", 1u);
                const EtchStr payload = arena_json_finish(w);
                if (payload.length > 0u) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, dnd.on_drop_action),
                                         dnd.on_drop_handler, payload, true);
                }
            }
        }
        if (has_event(dnd.on_file_drop_action, dnd.on_file_drop_handler)) {
            const uint32_t fc = etch_dropped_file_on_count(id);
            const uint32_t tc = etch_dropped_text_on_count(id);
            if (fc > 0u || tc > 0u) {
                uint32_t cap = 64u;
                for (uint32_t i = 0u; i < fc; ++i) cap += etch_dropped_file_on_at(id, i).length * 6u + 8u;
                for (uint32_t i = 0u; i < tc; ++i) cap += etch_dropped_text_on_at(id, i).length * 6u + 8u;
                ArenaJsonWriter w = arena_json_begin(s->etch, cap);
                arena_json_raw(w, "{\"files\":[", 10u);
                for (uint32_t i = 0u; i < fc; ++i) {
                    if (i > 0u) arena_json_raw(w, ",", 1u);
                    arena_json_quoted(w, etch_dropped_file_on_at(id, i));
                }
                arena_json_raw(w, "],\"texts\":[", 11u);
                for (uint32_t i = 0u; i < tc; ++i) {
                    if (i > 0u) arena_json_raw(w, ",", 1u);
                    arena_json_quoted(w, etch_dropped_text_on_at(id, i));
                }
                arena_json_raw(w, "]}", 2u);
                const EtchStr payload = arena_json_finish(w);
                if (payload.length > 0u) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, dnd.on_file_drop_action),
                                         dnd.on_file_drop_handler, payload, true);
                }
            }
        }
        if (has_event(dnd.on_drag_hover_action, dnd.on_drag_hover_handler)) {
            const bool hov = etch_os_drag_hovering(id);
            const uint32_t dh_idx = inlay_ui_lru_acquire_slot(
                s->drag_hover_states, s->drag_hover_state_count, s->drag_hover_state_cap,
                8u, 64u, s->desc.max_nodes, id, s->frame_counter);
            if (dh_idx != INLAY_UI_NONE) {
                DragHoverSlot* dh = &s->drag_hover_states[dh_idx];
                if (dh->hovering != hov) {
                    dh->hovering = hov;
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, dnd.on_drag_hover_action),
                                         dnd.on_drag_hover_handler, hov ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
                }
            }
        }
    }

    if (has_event(cold->on_key_action, cold->on_key_handler) && (cold->global_keys || etch_focused(id))) {
        auto key_name = [](uint32_t code, char tmp[16]) noexcept -> const char* {
            switch (code) {
                case SDLK_ESCAPE: return "Escape";
                case SDLK_RETURN: case SDLK_KP_ENTER: return "Enter";
                case SDLK_TAB: return "Tab";
                case SDLK_BACKSPACE: return "Backspace";
                case SDLK_DELETE: return "Delete";
                case SDLK_SPACE: return "Space";
                case SDLK_UP: return "ArrowUp";
                case SDLK_DOWN: return "ArrowDown";
                case SDLK_LEFT: return "ArrowLeft";
                case SDLK_RIGHT: return "ArrowRight";
                case SDLK_HOME: return "Home";
                case SDLK_END: return "End";
                case SDLK_PAGEUP: return "PageUp";
                case SDLK_PAGEDOWN: return "PageDown";
                case SDLK_INSERT: return "Insert";
                case SDLK_F1: return "F1"; case SDLK_F2: return "F2"; case SDLK_F3: return "F3"; case SDLK_F4: return "F4";
                case SDLK_F5: return "F5"; case SDLK_F6: return "F6"; case SDLK_F7: return "F7"; case SDLK_F8: return "F8";
                case SDLK_F9: return "F9"; case SDLK_F10: return "F10"; case SDLK_F11: return "F11"; case SDLK_F12: return "F12";
                default: break;
            }
            if (code >= 0x21u && code <= 0x7Eu) {
                if (code == '"') return "\\\"";
                if (code == '\\') return "\\\\";
                tmp[0] = static_cast<char>(code);
                tmp[1] = '\0';
                return tmp;
            }
            std::snprintf(tmp, 16u, "Key%u", code);
            return tmp;
        };
        const uint32_t kc = etch_frame_key_count();
        for (uint32_t ki = 0u; ki < kc; ++ki) {
            EtchFrameKeyEvent fk = {};
            if (!etch_frame_key_at(ki, &fk) || fk.consumed || fk.keycode == 0u) continue;
            char tmp[16] = {};
            const char* name = key_name(fk.keycode, tmp);
            char payload[160];
            const int n = std::snprintf(payload, sizeof(payload),
                "{\"key\":\"%s\",\"keyCode\":%u,\"ctrl\":%s,\"shift\":%s,\"alt\":%s,\"meta\":%s,\"repeat\":%s}",
                name, fk.keycode,
                (fk.mods & ETCH_MOD_CTRL) ? "true" : "false",
                (fk.mods & ETCH_MOD_SHIFT) ? "true" : "false",
                (fk.mods & ETCH_MOD_ALT) ? "true" : "false",
                (fk.mods & ETCH_MOD_SUPER) ? "true" : "false",
                fk.repeat ? "true" : "false");
            if (n > 0) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_key_action),
                                     cold->on_key_handler, inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
                if (cold->consume_keys) (void)etch_consume_frame_key_at(ki);
            }
        }
    }
    if (has_event(cold->on_text_action, cold->on_text_handler) && (cold->global_keys || etch_focused(id))) {
        if (etch_focused(id)) {
            etch_request_text_input(id, etch_element_bounds(id));
        }
        const uint32_t tid = etch_focused(id) ? id : 0u;
        const EtchStr typed = etch_typed_text(tid);
        if (typed.length > 0u && typed.chars) {
            const EtchStr payload = input_json(s->etch, typed.chars, typed.length);
            if (payload.length > 0u) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_text_action),
                                     cold->on_text_handler, payload);
            }
        }
    }
}

void dispatch_box_interaction(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                              const CoreNodeExtra* extra, uint32_t id, WidgetEvents* events,
                              uint8_t descendants_consumed = 0u, uint8_t descendants_bubbled = 0u) {
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool hovered = etch_hovered(id);
    const bool stop_prop = extra && (extra->flags & CefStopPropagation) != 0u;
    if (!disabled) {
        if (hovered) {
            if (cold && (cold->cflags & CfHasCursor)) {
                etch_set_cursor(cold->cursor);
            } else if ((st.flags & NfClickable) != 0u) {
                etch_set_cursor(ETCH_CURSOR_HAND);
            }
        }
        const bool self_activated = is_activated(id);
        const bool activated = self_activated || ((descendants_bubbled & ConsumeClick) != 0u);
        if ((descendants_consumed & ConsumeClick) == 0u && has_event(st.action, st.handler) && activated) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                 ETCH_STR_LIT("null"), true);
        }
        const bool self_dbl = etch_double_clicked(id);
        const bool dbl = self_dbl || ((descendants_bubbled & ConsumeDblClick) != 0u);
        if ((descendants_consumed & ConsumeDblClick) == 0u && extra &&
            has_event(extra->dbl_action, extra->dbl_handler) && dbl) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->dbl_action), extra->dbl_handler,
                                 ETCH_STR_LIT("null"), true);
        }
        const bool self_rclick = etch_right_clicked(id);
        const bool rclick = self_rclick || ((descendants_bubbled & ConsumeRClick) != 0u);
        if ((descendants_consumed & ConsumeRClick) == 0u && extra &&
            has_event(extra->rclick_action, extra->rclick_handler) && rclick) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->rclick_action), extra->rclick_handler,
                                 ETCH_STR_LIT("null"), true);
        }
        const bool any_click = activated || etch_clicked(id);
        if (stop_prop) {
            if (any_click) {
                ext(s)->child_consumed_mask |= ConsumeClick;
                ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeClick);
            }
            if (dbl) {
                ext(s)->child_consumed_mask |= ConsumeDblClick;
                ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeDblClick);
            }
            if (rclick) {
                ext(s)->child_consumed_mask |= ConsumeRClick;
                ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeRClick);
            }
            if ((hovered || etch_focused(id)) && etch_key_pressed(SDLK_ESCAPE, false)) {
                ext(s)->child_consumed_mask |= ConsumeEscape;
            }
        } else {
            if (any_click && (descendants_consumed & ConsumeClick) == 0u) {
                ext(s)->child_bubbled_mask |= ConsumeClick;
            }
            if (dbl && (descendants_consumed & ConsumeDblClick) == 0u) {
                ext(s)->child_bubbled_mask |= ConsumeDblClick;
            }
            if (rclick && (descendants_consumed & ConsumeRClick) == 0u) {
                ext(s)->child_bubbled_mask |= ConsumeRClick;
            }
        }
        dispatch_hover_focus(s, cold, id, events);
        dispatch_dnd_and_keys(s, cold, id, events);
    } else if (stop_prop) {
        if ((descendants_bubbled & ConsumeClick) != 0u) {
            ext(s)->child_consumed_mask |= ConsumeClick;
            ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeClick);
        }
        if ((descendants_bubbled & ConsumeDblClick) != 0u) {
            ext(s)->child_consumed_mask |= ConsumeDblClick;
            ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeDblClick);
        }
        if ((descendants_bubbled & ConsumeRClick) != 0u) {
            ext(s)->child_consumed_mask |= ConsumeRClick;
            ext(s)->child_bubbled_mask &= static_cast<uint8_t>(~ConsumeRClick);
        }
    }
}

EtchColor resolve_live_text_color(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                                  uint32_t id, const EtchTheme& theme, EtchColor fallback) noexcept {
    const ColorRef eff_text = inlay_ui_eff_text(st, cold, inlay_is_dark_theme(theme));
    const InheritedTextStyle* inh = inlay_ui_current_text_inherit(s);
    const EtchColor base_fallback = (inh && inh->has_color) ? inh->color : fallback;
    EtchColor target = eff_text.set ? inlay_ui_resolve_color(eff_text, theme, base_fallback) : base_fallback;
    const bool disabled = (st.flags & NfDisabled) != 0u;
    if (!disabled && cold) {
        bool g_hov = false;
        bool g_prs = false;
        if (cold->cflags2 & (Cf2HasGroupHover | Cf2HasGroupActive)) {
            inlay_ui_current_group_state(s, cold->target_group_hash, &g_hov, &g_prs);
        }
        const bool fw = (cold->cflags2 & Cf2HasFocusWithin) != 0u && ext(s)->cur_node_focus_within;
        if (fw && cold->fw_text.set) {
            target = inlay_ui_resolve_color(cold->fw_text, theme, target);
        }
        if (g_hov && cold->gh_text.set) {
            target = inlay_ui_resolve_color(cold->gh_text, theme, target);
        }
        if (g_prs && cold->ga_text.set) {
            target = inlay_ui_resolve_color(cold->ga_text, theme, target);
        }
        if (cold->hover_text_color.set && allows_hover(s) && etch_hovered(id)) {
            target = inlay_ui_resolve_color(cold->hover_text_color, theme, target);
        }
    }
    if (cold && (cold->cflags & CfHasTransition) && (cold->transition.prop_mask & TransColor)) {
        return inlay_ui_tween_color(s, etch_id_index(id, 0x7202u), TransColor, target, cold->transition);
    }
    return target;
}

bool subtree_matches_eid(const InlaySurface* s, uint32_t node_index, uint32_t node_eid,
                         uint32_t target_eid, uint32_t depth = 0u) noexcept {
    if (!s || target_eid == 0u || node_index >= s->tree.node_count || depth > 32u) return false;
    if (node_eid == target_eid) return true;
    const auto* e = ext(s);
    if (e->node_drawn_ids && node_index < e->node_drawn_cap && e->node_drawn_ids[node_index] == target_eid) {
        return true;
    }
    for (uint32_t c = s->tree.nodes[node_index].first_child; c != INLAY_UI_NONE; c = s->tree.nodes[c].next_sibling) {
        const uint32_t cid = etch_id_index(node_eid, s->tree.nodes[c].id);
        if (subtree_matches_eid(s, c, cid, target_eid, depth + 1u)) return true;
    }
    return false;
}

FocusWithinSlot* find_or_add_focus_within_slot(InlaySurface* s, uint32_t element_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->focus_within_slot_count; ++i) {
        if (e->focus_within_slots[i].element_id == element_id) {
            e->focus_within_slots[i].last_used_frame = s->frame_counter;
            return &e->focus_within_slots[i];
        }
    }
    FocusWithinSlot* slot = nullptr;
    if (e->focus_within_slot_count < kMaxFocusWithinSlot) {
        slot = &e->focus_within_slots[e->focus_within_slot_count++];
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < kMaxFocusWithinSlot; ++i) {
            if (e->focus_within_slots[i].last_used_frame < e->focus_within_slots[victim].last_used_frame) {
                victim = i;
            }
        }
        slot = &e->focus_within_slots[victim];
    }
    *slot = {element_id, false, s->frame_counter};
    return slot;
}

void resolve_badge_palette(uint8_t variant, bool dark, const EtchTheme& theme,
                           EtchColor* out_bg, EtchColor* out_fg, EtchColor* out_bd) noexcept {
    EtchColor bg = theme.surface_subtle;
    EtchColor fg = theme.text_secondary;
    EtchColor bd = theme.border_subtle;
    switch (variant) {
        case BadgeSecondary:
            bg = theme.surface_control;
            fg = theme.text_secondary;
            bd = theme.border_subtle;
            break;
        case BadgeAccent:
        case BadgePrimary:
            bg = {theme.accent.r, theme.accent.g, theme.accent.b, uint8_t(dark ? 44u : 28u)};
            fg = theme.accent;
            bd = {theme.accent.r, theme.accent.g, theme.accent.b, uint8_t(dark ? 96u : 72u)};
            break;
        case BadgeSuccess: {
            const EtchColor sc = dark ? etch_rgb_hex(0x34C77Bu, 255u) : etch_rgb_hex(0x1E7E4Cu, 255u);
            bg = {sc.r, sc.g, sc.b, uint8_t(dark ? 40u : 26u)};
            fg = dark ? etch_rgb_hex(0x66D99Au, 255u) : etch_rgb_hex(0x176B40u, 255u);
            bd = {sc.r, sc.g, sc.b, uint8_t(dark ? 92u : 72u)};
            break;
        }
        case BadgeWarning:
            bg = {theme.warning.r, theme.warning.g, theme.warning.b, uint8_t(dark ? 40u : 26u)};
            fg = theme.warning;
            bd = {theme.warning.r, theme.warning.g, theme.warning.b, uint8_t(dark ? 92u : 72u)};
            break;
        case BadgeDanger:
            bg = {theme.danger.r, theme.danger.g, theme.danger.b, uint8_t(dark ? 40u : 26u)};
            fg = theme.danger;
            bd = {theme.danger.r, theme.danger.g, theme.danger.b, uint8_t(dark ? 92u : 72u)};
            break;
        case BadgeInfo:
            bg = {theme.accent.r, theme.accent.g, theme.accent.b, uint8_t(dark ? 40u : 26u)};
            fg = theme.accent;
            bd = {theme.accent.r, theme.accent.g, theme.accent.b, uint8_t(dark ? 92u : 72u)};
            break;
        case BadgeOutline:
            bg = etch_color_transparent();
            fg = theme.text_secondary;
            bd = theme.border_control.a ? theme.border_control : theme.border_subtle;
            break;
        default:
            break;
    }
    *out_bg = bg;
    *out_fg = fg;
    *out_bd = bd;
}

struct ClickableSpanRef {
    uint32_t span_id;
    uint32_t node_idx;
    uint32_t click_node_idx;
    bool hoverable;
};

struct RichSpanCollectCtx {
    InlaySurface* s;
    const EtchTheme& theme;
    bool dark;
    EtchTextSpan* spans;
    uint32_t span_count;
    uint32_t span_cap;
    ClickableSpanRef* clickables;
    uint32_t clickable_count;
    uint32_t clickable_cap;
};

struct InlineStyleState {
    EtchColor color;
    EtchColor bg;
    EtchColor border;
    EtchColor hover_bg;
    float font_size;
    uint16_t font_id;
    float letter_spacing;
    float pad_x;
    float pad_y;
    float bg_radius;
    bool underline;
    bool strikethrough;
    bool disabled;
    uint32_t click_id;
    uint32_t click_node_idx;
};

void collect_rich_spans_rec(RichSpanCollectCtx& ctx, uint32_t node_idx, uint32_t parent_eid,
                            const InlineStyleState& inherited, uint32_t depth) {
    if (depth > 16u || ctx.span_count >= ctx.span_cap) return;
    const auto& nd = ctx.s->tree.nodes[node_idx];
    const auto& st = ctx.s->tree.styles[node_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(ctx.s, st);
    const uint32_t cid = etch_id_index(parent_eid, nd.id);

    InlineStyleState cur = inherited;
    cur.disabled = cur.disabled || ((st.flags & NfDisabled) != 0u);
    if (cur.disabled) {
        cur.click_id = 0u;
        cur.click_node_idx = INLAY_UI_NONE;
        cur.hover_bg = {};
    }
    if ((st.flags & NfHasSize) && st.font_size > 0.f) cur.font_size = st.font_size;
    if (st.flags & NfHasFontId) cur.font_id = st.font_id;
    if (cold && (cold->cflags & CfHasLetterSpacing)) cur.letter_spacing = cold->letter_spacing;

    const ColorRef eff_fg = inlay_ui_eff_text(st, cold, ctx.dark);
    if (eff_fg.set) cur.color = inlay_ui_resolve_color(eff_fg, ctx.theme, cur.color);
    const ColorRef eff_bg = inlay_ui_eff_bg(st, cold, ctx.dark);
    if (eff_bg.set) cur.bg = inlay_ui_resolve_color(eff_bg, ctx.theme, cur.bg);
    const ColorRef eff_bd = inlay_ui_eff_border(st, cold, ctx.dark);
    if (eff_bd.set) cur.border = inlay_ui_resolve_color(eff_bd, ctx.theme, cur.border);
    if (st.flags & NfRadiusSet) {
        cur.bg_radius = inlay_ui_resolve_corners(st, cold, ctx.theme, 4.f).tl;
    }
    if (st.flags & NfHasPadding) {
        cur.pad_x = st.padding.left > 0.f ? st.padding.left : st.padding.right;
        cur.pad_y = st.padding.top > 0.f ? st.padding.top : st.padding.bottom;
    }

    if (cold) {
        if (cold->cflags2 & Cf2InlineBold) {
            cur.font_id = uint16_t(ETCH_FONT_BOLD);
        }
        if (cold->cflags2 & Cf2InlineItalic) {
            cur.font_id = uint16_t(ETCH_FONT_ITALIC);
        }
        if (cold->cflags2 & Cf2InlineUnderline) cur.underline = true;
        if (cold->cflags2 & Cf2InlineStrike) cur.strikethrough = true;
        if (cold->cflags2 & Cf2InlineCode) {
            cur.font_id = uint16_t(ETCH_FONT_MONO);
            if (!(st.flags & NfHasSize)) cur.font_size = std::fmax(10.f, cur.font_size * 0.90f);
            if (!eff_bg.set) cur.bg = ctx.theme.surface_subtle;
            if (!eff_bd.set) cur.border = ctx.theme.border_subtle;
            if (!(st.flags & NfHasPadding)) { cur.pad_x = 5.f; cur.pad_y = 1.f; }
            if (!(st.flags & NfRadiusSet)) cur.bg_radius = 4.f;
        }
    }

    const bool is_link = (nd.kind == INLAY_UI_LINK);
    const bool is_clickable = is_link || has_event(st.action, st.handler);
    const bool is_hoverable = cold && has_event(cold->on_hover_action, cold->on_hover_handler);
    if (is_link) {
        if (!eff_fg.set) cur.color = ctx.theme.accent;
        cur.underline = true;
        if (!cur.disabled) {
            cur.hover_bg = {ctx.theme.accent.r, ctx.theme.accent.g, ctx.theme.accent.b, 26u};
        }
    }
    if (!cur.disabled && (is_clickable || is_hoverable)) {
        cur.click_id = cid;
        if (is_clickable) cur.click_node_idx = node_idx;
        if (!is_link && cold && cold->hover_bg.set) {
            cur.hover_bg = inlay_ui_resolve_color(cold->hover_bg, ctx.theme, {});
        }
        inlay_ui_stamp_drawn(ctx.s, node_idx, cid);
        if (ctx.clickable_count < ctx.clickable_cap) {
            ctx.clickables[ctx.clickable_count++] = {cid, node_idx, cur.click_node_idx, is_hoverable};
        }
    }

    if (nd.kind == INLAY_UI_ICON || nd.kind == INLAY_UI_SVG) {
        const uint16_t icon_id = inlay_ui_resolve_icon_id(ctx.s, st, cold);
        if (icon_id != ETCH_INVALID_ICON && ctx.span_count < ctx.span_cap) {
            EtchTextSpan sp = etch_text_span_default();
            sp.text = ETCH_STR_LIT("");
            sp.icon_id = icon_id;
            sp.icon_size_px = ((st.flags & NfHasSize) && st.font_size > 0.f) ? st.font_size : cur.font_size;
            sp.icon_color = cur.color;
            sp.icon_gap_px = 4.f;
            sp.font_size_px = cur.font_size;
            sp.font_id = cur.font_id;
            sp.color = cur.color;
            sp.background = cur.bg;
            sp.border_color = cur.border;
            sp.padding_x = cur.pad_x;
            sp.padding_y = cur.pad_y;
            sp.bg_radius = cur.bg_radius;
            sp.id = cur.click_id;
            ctx.spans[ctx.span_count++] = sp;
        }
        return;
    }

    if (nd.kind == INLAY_UI_KBD) {
        if (ctx.span_count < ctx.span_cap) {
            EtchTextSpan sp = etch_text_span_default();
            sp.text = inlay_ui_frame_text(ctx.s, nd.text);
            sp.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MONO);
            sp.font_size_px = (st.flags & NfHasSize) ? st.font_size : std::fmax(10.f, cur.font_size * 0.85f);
            sp.color = eff_fg.set ? cur.color : ctx.theme.text_secondary;
            sp.background = eff_bg.set ? cur.bg : (ctx.dark ? ctx.theme.surface_control : ctx.theme.bg_elevated);
            sp.border_color = eff_bd.set ? cur.border
                                         : (ctx.theme.border_control.a ? ctx.theme.border_control : ctx.theme.border_subtle);
            sp.padding_x = (st.flags & NfHasPadding) ? cur.pad_x : 5.f;
            sp.padding_y = (st.flags & NfHasPadding) ? cur.pad_y : 1.f;
            sp.bg_radius = (st.flags & NfRadiusSet) ? cur.bg_radius : 4.f;
            sp.id = cur.click_id;
            ctx.spans[ctx.span_count++] = sp;
        }
        return;
    }

    if (nd.kind == INLAY_UI_BADGE) {
        if (ctx.span_count < ctx.span_cap) {
            const CoreNodeExtra* bx = get_core_extra(ctx.s, node_idx);
            EtchColor bbg = {}, bfg = {}, bbd = {};
            resolve_badge_palette(bx ? bx->badge_variant : uint8_t(BadgeDefault), ctx.dark, ctx.theme,
                                  &bbg, &bfg, &bbd);
            const EtchStr btext = nd.text.length > 0u ? nd.text
                : (nd.first_child != INLAY_UI_NONE ? ctx.s->tree.nodes[nd.first_child].text : EtchStr{});
            EtchTextSpan sp = etch_text_span_default();
            sp.text = inlay_ui_frame_text(ctx.s, btext);
            sp.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SEMIBOLD);
            sp.font_size_px = (st.flags & NfHasSize) ? st.font_size : std::fmax(10.f, cur.font_size * 0.82f);
            sp.color = eff_fg.set ? cur.color : bfg;
            sp.background = eff_bg.set ? cur.bg : bbg;
            sp.border_color = eff_bd.set ? cur.border : bbd;
            sp.padding_x = (st.flags & NfHasPadding) ? cur.pad_x : 6.f;
            sp.padding_y = (st.flags & NfHasPadding) ? cur.pad_y : 1.5f;
            sp.bg_radius = (st.flags & NfRadiusSet) ? cur.bg_radius : 999.f;
            sp.id = cur.click_id;
            ctx.spans[ctx.span_count++] = sp;
        }
        return;
    }

    if (nd.first_child != INLAY_UI_NONE) {
        for (uint32_t at = nd.first_child; at != INLAY_UI_NONE; at = ctx.s->tree.nodes[at].next_sibling) {
            collect_rich_spans_rec(ctx, at, cid, cur, depth + 1u);
        }
    } else if (nd.text.length > 0u && ctx.span_count < ctx.span_cap) {
        EtchTextSpan sp = etch_text_span_default();
        sp.text = inlay_ui_frame_text(ctx.s, nd.text);
        sp.color = cur.color;
        sp.background = cur.bg;
        sp.border_color = cur.border;
        sp.hover_background = cur.hover_bg;
        sp.font_size_px = cur.font_size;
        sp.font_id = cur.font_id;
        sp.underline = cur.underline;
        sp.strikethrough = cur.strikethrough;
        sp.letter_spacing = cur.letter_spacing;
        sp.padding_x = cur.pad_x;
        sp.padding_y = cur.pad_y;
        sp.bg_radius = cur.bg_radius;
        sp.id = cur.click_id;
        ctx.spans[ctx.span_count++] = sp;
    }
}

void emit_selection_value_event(InlaySurface* s, WidgetEvents* events, const NodeStyle& host_st,
                                const NodeStyle* item_st, int32_t fallback_index) {
    if (!has_event(host_st.action, host_st.handler)) return;
    const ColdVisualStyle* icold = item_st ? inlay_ui_get_cold(s, *item_st) : nullptr;
    if (icold && (icold->cflags2 & Cf2HasValueStr)) {
        const EtchStr val = inlay_ui_slice(s, icold->value_str);
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, host_st.action), host_st.handler,
                             input_json(s->etch, val.chars, val.length), true);
        return;
    }
    const int32_t out_v = (item_st && (item_st->flags2 & Nf2HasValue)) ? item_st->int_value : fallback_index;
    char buf[16] = {};
    const int len = std::snprintf(buf, sizeof(buf), "%d", out_v);
    if (len > 0) {
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, host_st.action), host_st.handler,
                             inlay_ui_frame_text(s, {buf, uint32_t(len), false}), true);
    }
}

bool box_handles_opacity(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_BOX:
        case INLAY_UI_CARD:
        case INLAY_UI_FORM:
        case INLAY_UI_SCROLL:
        case INLAY_UI_POPOVER:
        case INLAY_UI_BADGE:
        case INLAY_UI_INPUT_GROUP:
        case INLAY_UI_TAB:
        case INLAY_UI_OPTION:
        case INLAY_UI_MENU_ITEM:
        case INLAY_UI_TABLE_HEADER:
        case INLAY_UI_TABLE_ROW:
        case INLAY_UI_TABLE_CELL:
        case INLAY_UI_KBD:
        case INLAY_UI_DIVIDER:
        case INLAY_UI_SLOT:
        case INLAY_UI_PORTAL:
        case INLAY_UI_TABS:
        case INLAY_UI_SAFE_AREA:
        case INLAY_UI_PULL_TO_REFRESH:
        case INLAY_UI_BOTTOM_TAB_BAR:
        case INLAY_UI_NAVIGATION_STACK:
        case INLAY_UI_SELECTION_GROUP:
            return true;
        default:
            return false;
    }
}

bool is_plain_text_child(const InlaySurface* s, uint32_t idx) noexcept {
    const auto& nd = s->tree.nodes[idx];
    const auto& st = s->tree.styles[idx];
    return nd.kind == INLAY_UI_TEXT && nd.first_child == INLAY_UI_NONE &&
           st.cold_idx == INLAY_UI_NONE && !st.color.set &&
           (st.flags & (NfHasSize | NfHasFontId | NfHasOpacity)) == 0u &&
           get_core_extra(s, idx) == nullptr;
}

EtchStr find_subtree_label(const InlaySurface* s, uint32_t first_child) noexcept {
    for (uint32_t at = first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (s->tree.nodes[at].text.length > 0u) return s->tree.nodes[at].text;
    }
    return {};
}

struct BadgeColors {
    EtchColor bg;
    EtchColor border;
    EtchColor fg;
    EtchColor dot;
    float border_w;
};

BadgeColors resolve_badge_variant(uint8_t variant, const EtchTheme& theme, bool dark) noexcept {
    switch (variant) {
        case BadgeSecondary:
            return {theme.surface_subtle, theme.border_subtle, theme.text_secondary, theme.text_muted, 1.f};
        case BadgeAccent:
        case BadgePrimary:
        case BadgeInfo: {
            const EtchColor ac = theme.accent;
            const EtchColor fg = dark
                ? etch_color_blend_over(ac, etch_color_white(96u))
                : (theme.accent_primary.a ? theme.accent_primary : ac);
            return {
                etch_rgba8(ac.r, ac.g, ac.b, dark ? 28u : 18u),
                etch_rgba8(ac.r, ac.g, ac.b, dark ? 68u : 52u),
                fg, ac, 1.f
            };
        }
        case BadgeSuccess: {
            const EtchColor sc = dark ? etch_rgb_hex(0x34C77Bu, 255u) : etch_rgb_hex(0x1E7E4Cu, 255u);
            const EtchColor fg = dark ? etch_rgb_hex(0x66D99Au, 255u) : etch_rgb_hex(0x176B40u, 255u);
            return {
                etch_rgba8(sc.r, sc.g, sc.b, dark ? 26u : 16u),
                etch_rgba8(sc.r, sc.g, sc.b, dark ? 64u : 48u),
                fg, sc, 1.f
            };
        }
        case BadgeWarning: {
            const EtchColor wc = theme.warning;
            const EtchColor fg = dark ? etch_color_blend_over(wc, etch_color_white(72u)) : wc;
            return {
                etch_rgba8(wc.r, wc.g, wc.b, dark ? 28u : 18u),
                etch_rgba8(wc.r, wc.g, wc.b, dark ? 68u : 52u),
                fg, wc, 1.f
            };
        }
        case BadgeDanger: {
            const EtchColor dc = theme.danger;
            const EtchColor fg = dark ? etch_color_blend_over(dc, etch_color_white(72u)) : dc;
            return {
                etch_rgba8(dc.r, dc.g, dc.b, dark ? 28u : 18u),
                etch_rgba8(dc.r, dc.g, dc.b, dark ? 68u : 52u),
                fg, dc, 1.f
            };
        }
        case BadgeOutline:
            return {
                etch_color_transparent(),
                theme.border_control.a ? theme.border_control : theme.border_line,
                theme.text_primary,
                theme.accent,
                1.f
            };
        case BadgeDefault:
        default:
            return {theme.surface_subtle, theme.border_subtle, theme.text_primary, theme.accent, 1.f};
    }
}


// ============================================================================
// <Presence> Dynamic Unmount Subtree Snapshot (Capture & Exit Replay)
// ============================================================================

inline size_t pres_align8(size_t n) noexcept { return (n + 7u) & ~size_t(7u); }

struct PresBlobOffsets {
    size_t nodes;
    size_t styles;
    size_t xidx;
    size_t colds;
    size_t extras;
    size_t shadows;
    size_t grads;
    size_t items;
    size_t tracks;
    size_t text;
    size_t total;
};

PresBlobOffsets compute_pres_blob_offsets(uint32_t node_cnt, uint32_t cold_cnt, uint32_t extra_cnt,
                                          uint32_t sh_cnt, uint32_t gr_cnt, uint32_t item_cnt,
                                          uint32_t tr_cnt, uint32_t text_len) noexcept {
    PresBlobOffsets o = {};
    o.nodes   = 0u;
    o.styles  = pres_align8(o.nodes   + size_t(node_cnt)  * sizeof(InlayUiNode));
    o.xidx    = pres_align8(o.styles  + size_t(node_cnt)  * sizeof(NodeStyle));
    o.colds   = pres_align8(o.xidx    + size_t(node_cnt)  * sizeof(uint32_t));
    o.extras  = pres_align8(o.colds   + size_t(cold_cnt)  * sizeof(ColdVisualStyle));
    o.shadows = pres_align8(o.extras  + size_t(extra_cnt) * sizeof(CoreNodeExtra));
    o.grads   = pres_align8(o.shadows + size_t(sh_cnt)    * sizeof(ShadowSpec));
    o.items   = pres_align8(o.grads   + size_t(gr_cnt)    * sizeof(GradientSpec));
    o.tracks  = pres_align8(o.items   + size_t(item_cnt)  * sizeof(InlayItemEntry));
    o.text    = pres_align8(o.tracks  + size_t(tr_cnt)    * sizeof(EtchGridTrack));
    o.total   = o.text + size_t(text_len) + 1u;
    return o;
}

PresenceSnapshotSlot* find_presence_snapshot(InlaySurface* s, uint32_t element_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->presence_snapshot_count; ++i) {
        if (e->presence_snapshots[i].element_id == element_id) {
            return &e->presence_snapshots[i];
        }
    }
    return nullptr;
}

void release_presence_snapshot(InlaySurface* s, uint32_t element_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->presence_snapshot_count; ++i) {
        if (e->presence_snapshots[i].element_id == element_id) {
            if (e->presence_snapshots[i].blob) {
                e->presence_snapshot_bytes -= e->presence_snapshots[i].blob_bytes;
                SDL_free(e->presence_snapshots[i].blob);
            }
            e->presence_snapshots[i] = e->presence_snapshots[--e->presence_snapshot_count];
            return;
        }
    }
}

struct PresPlan {
    InlaySurface* s;
    uint32_t* orig_node;
    uint32_t* first_child_out;
    uint32_t* next_sib_out;
    uint32_t max_nodes;
    uint32_t node_count;
    uint32_t cold_count;
    uint32_t extra_count;
    uint32_t shadow_count;
    uint32_t grad_count;
    uint32_t item_count;
    uint32_t track_count;
    uint32_t text_bytes;
    bool overflow;
};

uint32_t collect_presence_plan(PresPlan& pl, uint32_t first_orig, uint32_t depth) noexcept {
    if (first_orig == INLAY_UI_NONE || depth > 64u || pl.overflow) return INLAY_UI_NONE;
    uint32_t head = INLAY_UI_NONE;
    uint32_t prev = INLAY_UI_NONE;
    for (uint32_t orig = first_orig; orig != INLAY_UI_NONE && orig < pl.s->tree.node_count;
         orig = pl.s->tree.nodes[orig].next_sibling) {
        if (pl.node_count >= pl.max_nodes) {
            pl.overflow = true;
            return head;
        }
        const uint32_t ni = pl.node_count++;
        if (head == INLAY_UI_NONE) head = ni;
        if (prev != INLAY_UI_NONE) pl.next_sib_out[prev] = ni;
        prev = ni;
        pl.orig_node[ni] = orig;
        pl.first_child_out[ni] = INLAY_UI_NONE;
        pl.next_sib_out[ni] = INLAY_UI_NONE;

        const auto& nd = pl.s->tree.nodes[orig];
        const auto& st = pl.s->tree.styles[orig];
        pl.text_bytes += nd.text.length;
        if (const ColdVisualStyle* c = inlay_ui_get_cold(pl.s, st)) {
            ++pl.cold_count;
            if (c->shadow_count > 0u && c->shadow_offset + c->shadow_count <= pl.s->tree.shadow_pool_count) {
                pl.shadow_count += c->shadow_count;
            }
            if (c->gradient_idx != INLAY_UI_NONE && c->gradient_idx < pl.s->tree.gradient_pool_count) {
                ++pl.grad_count;
            }
            const uint32_t ic = (c->cflags3 & Cf3HasItemCount) ? c->item_count : 0u;
            if (ic > 0u && c->item_offset + ic <= pl.s->tree.item_pool_count) {
                pl.item_count += ic;
                for (uint32_t k = 0u; k < ic; ++k) pl.text_bytes += pl.s->tree.item_pool[c->item_offset + k].label.length;
            }
            if ((c->cflags2 & Cf2HasGridColTracks) && c->grid_col_track_cnt > 0u &&
                c->grid_col_track_off + c->grid_col_track_cnt <= pl.s->tree.grid_track_count) {
                pl.track_count += c->grid_col_track_cnt;
            }
            if ((c->cflags2 & Cf2HasGridRowTracks) && c->grid_row_track_cnt > 0u &&
                c->grid_row_track_off + c->grid_row_track_cnt <= pl.s->tree.grid_track_count) {
                pl.track_count += c->grid_row_track_cnt;
            }
            pl.text_bytes += c->placeholder.len + c->src.len + c->icon_name.len +
                             c->trailing_icon_name.len + c->svg_path.len + c->value_str.len + c->label_str.len;
        }
        if (const CoreNodeExtra* cx = get_core_extra(pl.s, orig)) {
            ++pl.extra_count;
            pl.text_bytes += cx->field_name.len + cx->field_error.len +
                             cx->slot_props_json.len + cx->tab_badge.len;
        }
        if (nd.first_child != INLAY_UI_NONE) {
            pl.first_child_out[ni] = collect_presence_plan(pl, nd.first_child, depth + 1u);
        }
    }
    return head;
}

void capture_presence_snapshot(InlaySurface* s, uint32_t element_id, uint32_t first_child) noexcept {
    if (!s || first_child == INLAY_UI_NONE || ext(s)->in_presence_replay) return;
    if (PresenceSnapshotSlot* existing = find_presence_snapshot(s, element_id)) {
        existing->last_used_frame = s->frame_counter;
        if (existing->captured_rev == s->tree_revision && existing->blob) return;
    }

    constexpr uint32_t kMaxSnapNodes = 2048u;
    auto* orig_arr = static_cast<uint32_t*>(
        etch_frame_arena_alloc(s->etch, size_t(kMaxSnapNodes) * 3u * sizeof(uint32_t), alignof(uint32_t)));
    if (!orig_arr) return;
    PresPlan pl = {};
    pl.s = s;
    pl.orig_node = orig_arr;
    pl.first_child_out = orig_arr + kMaxSnapNodes;
    pl.next_sib_out = orig_arr + kMaxSnapNodes * 2u;
    pl.max_nodes = kMaxSnapNodes;

    (void)collect_presence_plan(pl, first_child, 0u);
    if (pl.overflow || pl.node_count == 0u || pl.text_bytes > 256u * 1024u) return;

    const PresBlobOffsets o = compute_pres_blob_offsets(
        pl.node_count, pl.cold_count, pl.extra_count,
        pl.shadow_count, pl.grad_count, pl.item_count, pl.track_count, pl.text_bytes);
    if (o.total > kMaxPresenceSnapTotalBytes) return;

    auto* blob = static_cast<uint8_t*>(SDL_malloc(o.total));
    if (!blob) return;

    auto* dst_nodes   = reinterpret_cast<InlayUiNode*>(blob + o.nodes);
    auto* dst_styles  = reinterpret_cast<NodeStyle*>(blob + o.styles);
    auto* dst_xidx    = reinterpret_cast<uint32_t*>(blob + o.xidx);
    auto* dst_colds   = reinterpret_cast<ColdVisualStyle*>(blob + o.colds);
    auto* dst_extras  = reinterpret_cast<CoreNodeExtra*>(blob + o.extras);
    auto* dst_shadows = reinterpret_cast<ShadowSpec*>(blob + o.shadows);
    auto* dst_grads   = reinterpret_cast<GradientSpec*>(blob + o.grads);
    auto* dst_items   = reinterpret_cast<InlayItemEntry*>(blob + o.items);
    auto* dst_tracks  = reinterpret_cast<EtchGridTrack*>(blob + o.tracks);
    char* dst_text    = reinterpret_cast<char*>(blob + o.text);
    uint32_t text_cur = 0u;
    uint32_t cold_cur = 0u;
    uint32_t extra_cur = 0u;
    uint32_t sh_cur = 0u;
    uint32_t gr_cur = 0u;
    uint32_t item_cur = 0u;
    uint32_t tr_cur = 0u;

    auto copy_str = [&](EtchStr src_s) noexcept -> EtchStr {
        if (!src_s.chars || src_s.length == 0u || text_cur + src_s.length > pl.text_bytes) return {};
        const uint32_t off = text_cur;
        std::memcpy(dst_text + off, src_s.chars, src_s.length);
        text_cur += src_s.length;
        return EtchStr{dst_text + off, src_s.length, false};
    };
    auto copy_slice = [&](TextSlice sl) noexcept -> TextSlice {
        if (sl.len == 0u) return {};
        const EtchStr raw = inlay_ui_slice(s, sl);
        if (!raw.chars || raw.length == 0u || text_cur + raw.length > pl.text_bytes) return {};
        const uint32_t off = text_cur;
        std::memcpy(dst_text + off, raw.chars, raw.length);
        text_cur += raw.length;
        return TextSlice{off, raw.length};
    };

    for (uint32_t i = 0u; i < pl.node_count; ++i) {
        const uint32_t orig = pl.orig_node[i];
        InlayUiNode nd = s->tree.nodes[orig];
        if (inlay_ui_is_ext_widget(nd.kind)) nd.kind = INLAY_UI_BOX;
        nd.first_child = pl.first_child_out[i];
        nd.next_sibling = pl.next_sib_out[i];
        nd.text = copy_str(nd.text);
        dst_nodes[i] = nd;

        NodeStyle st = s->tree.styles[orig];
        st.ext_idx = INLAY_UI_NONE;
        st.handler = INLAY_UI_NONE;
        st.action = {};
        st.boundary_slot = 0u;
        if (const ColdVisualStyle* src_c = inlay_ui_get_cold(s, s->tree.styles[orig])) {
            ColdVisualStyle c = *src_c;
            c.dnd_idx = INLAY_UI_NONE;
            c.on_hover_handler = INLAY_UI_NONE;
            c.on_focus_handler = INLAY_UI_NONE;
            c.on_key_handler = INLAY_UI_NONE;
            c.on_text_handler = INLAY_UI_NONE;
            c.on_hover_action = {};
            c.on_focus_action = {};
            c.on_key_action = {};
            c.on_text_action = {};
            c.placeholder = copy_slice(c.placeholder);
            c.src = copy_slice(c.src);
            c.icon_name = copy_slice(c.icon_name);
            c.trailing_icon_name = copy_slice(c.trailing_icon_name);
            c.svg_path = copy_slice(c.svg_path);
            c.value_str = copy_slice(c.value_str);
            c.label_str = copy_slice(c.label_str);
            if (c.shadow_count > 0u && c.shadow_offset + c.shadow_count <= s->tree.shadow_pool_count) {
                std::memcpy(dst_shadows + sh_cur, s->tree.shadow_pool + c.shadow_offset,
                            size_t(c.shadow_count) * sizeof(ShadowSpec));
                c.shadow_offset = sh_cur;
                sh_cur += c.shadow_count;
            } else {
                c.shadow_count = 0u;
                c.shadow_offset = 0u;
            }
            if (c.gradient_idx != INLAY_UI_NONE && c.gradient_idx < s->tree.gradient_pool_count) {
                dst_grads[gr_cur] = s->tree.gradient_pool[c.gradient_idx];
                c.gradient_idx = gr_cur++;
            } else {
                c.gradient_idx = INLAY_UI_NONE;
            }
            const uint32_t ic = (c.cflags3 & Cf3HasItemCount) ? c.item_count : 0u;
            if (ic > 0u && c.item_offset + ic <= s->tree.item_pool_count) {
                const uint32_t new_off = item_cur;
                for (uint32_t k = 0u; k < ic; ++k) {
                    const InlayItemEntry& src_it = s->tree.item_pool[c.item_offset + k];
                    dst_items[item_cur++] = {copy_str(src_it.label), src_it.disabled};
                }
                c.item_offset = new_off;
            } else {
                c.item_offset = 0u;
                c.item_count = 0u;
                c.cflags3 &= ~Cf3HasItemCount;
            }
            if ((c.cflags2 & Cf2HasGridColTracks) && c.grid_col_track_cnt > 0u &&
                c.grid_col_track_off + c.grid_col_track_cnt <= s->tree.grid_track_count) {
                std::memcpy(dst_tracks + tr_cur, s->tree.grid_tracks + c.grid_col_track_off,
                            size_t(c.grid_col_track_cnt) * sizeof(EtchGridTrack));
                c.grid_col_track_off = tr_cur;
                tr_cur += c.grid_col_track_cnt;
            } else {
                c.cflags2 &= ~Cf2HasGridColTracks;
                c.grid_col_track_cnt = 0u;
            }
            if ((c.cflags2 & Cf2HasGridRowTracks) && c.grid_row_track_cnt > 0u &&
                c.grid_row_track_off + c.grid_row_track_cnt <= s->tree.grid_track_count) {
                std::memcpy(dst_tracks + tr_cur, s->tree.grid_tracks + c.grid_row_track_off,
                            size_t(c.grid_row_track_cnt) * sizeof(EtchGridTrack));
                c.grid_row_track_off = tr_cur;
                tr_cur += c.grid_row_track_cnt;
            } else {
                c.cflags2 &= ~Cf2HasGridRowTracks;
                c.grid_row_track_cnt = 0u;
            }
            st.cold_idx = cold_cur;
            dst_colds[cold_cur++] = c;
        } else {
            st.cold_idx = INLAY_UI_NONE;
        }
        dst_styles[i] = st;

        if (const CoreNodeExtra* src_cx = get_core_extra(s, orig)) {
            CoreNodeExtra cx = *src_cx;
            cx.dbl_handler = INLAY_UI_NONE;
            cx.rclick_handler = INLAY_UI_NONE;
            cx.submit_handler = INLAY_UI_NONE;
            cx.invalid_handler = INLAY_UI_NONE;
            cx.long_press_handler = INLAY_UI_NONE;
            cx.dbl_action = {};
            cx.rclick_action = {};
            cx.submit_action = {};
            cx.long_press_action = {};
            cx.password_text = {};
            cx.field_name = copy_slice(cx.field_name);
            cx.field_error = copy_slice(cx.field_error);
            cx.field_pattern = {};
            cx.default_val_str = {};
            cx.tab_badge = copy_slice(cx.tab_badge);
            cx.a11y_label = {};
            cx.a11y_description = {};
            cx.slot_props_json = copy_slice(cx.slot_props_json);
            if (cx.navigation_actions != INLAY_UI_NONE) {
                uint32_t mapped = INLAY_UI_NONE;
                for (uint32_t ni = 0u; ni < pl.node_count; ++ni) {
                    if (pl.orig_node[ni] == cx.navigation_actions) {
                        mapped = ni;
                        break;
                    }
                }
                cx.navigation_actions = mapped;
            }
            dst_xidx[i] = extra_cur;
            dst_extras[extra_cur++] = cx;
        } else {
            dst_xidx[i] = INLAY_UI_NONE;
        }
    }
    dst_text[text_cur] = '\0';

    auto* e = ext(s);
    PresenceSnapshotSlot* slot = find_presence_snapshot(s, element_id);
    if (slot) {
        if (slot->blob) {
            e->presence_snapshot_bytes -= slot->blob_bytes;
            SDL_free(slot->blob);
            slot->blob = nullptr;
            slot->blob_bytes = 0u;
        }
    }
    while (e->presence_snapshot_bytes + o.total > kMaxPresenceSnapTotalBytes && e->presence_snapshot_count > 0u) {
        uint32_t victim = e->presence_snapshot_count;
        for (uint32_t i = 0u; i < e->presence_snapshot_count; ++i) {
            if (!e->presence_snapshots[i].blob || &e->presence_snapshots[i] == slot) continue;
            if (victim == e->presence_snapshot_count ||
                e->presence_snapshots[i].last_used_frame < e->presence_snapshots[victim].last_used_frame) {
                victim = i;
            }
        }
        if (victim == e->presence_snapshot_count) break;
        e->presence_snapshot_bytes -= e->presence_snapshots[victim].blob_bytes;
        SDL_free(e->presence_snapshots[victim].blob);
        e->presence_snapshots[victim].blob = nullptr;
        e->presence_snapshots[victim].blob_bytes = 0u;
    }
    if (!slot) {
        if (e->presence_snapshot_count < kPresenceSnapHardCap &&
            inlay_grow_pod(e->presence_snapshots, e->presence_snapshot_cap, e->presence_snapshot_count + 1u,
                           kPresenceSnapInitCap, kPresenceSnapHardCap)) {
            slot = &e->presence_snapshots[e->presence_snapshot_count++];
        } else if (e->presence_snapshot_count > 0u) {
            uint32_t victim = 0u;
            for (uint32_t i = 1u; i < e->presence_snapshot_count; ++i) {
                if (e->presence_snapshots[i].last_used_frame < e->presence_snapshots[victim].last_used_frame) {
                    victim = i;
                }
            }
            slot = &e->presence_snapshots[victim];
            if (slot->blob) {
                e->presence_snapshot_bytes -= slot->blob_bytes;
                SDL_free(slot->blob);
            }
        } else {
            SDL_free(blob);
            return;
        }
    }
    *slot = {
        element_id, s->tree_revision, s->frame_counter,
        pl.node_count, cold_cur, extra_cur, sh_cur, gr_cur, item_cur, tr_cur, text_cur,
        blob, o.total
    };
    e->presence_snapshot_bytes += o.total;
}

void replay_presence_snapshot(InlaySurface* s, const PresenceSnapshotSlot& snap,
                              uint32_t parent_id, const EtchTheme& theme) {
    if (!s || !snap.blob || snap.node_count == 0u || ext(s)->in_presence_replay) return;
    auto* e = ext(s);
    const PresBlobOffsets o = compute_pres_blob_offsets(
        snap.node_count, snap.cold_count, snap.extra_count,
        snap.shadow_count, snap.grad_count, snap.item_count, snap.grid_track_count, snap.text_len);

    const RebuildTreePools saved_tree = s->tree;
    uint32_t* saved_drawn = e->node_drawn_ids;
    const uint32_t saved_dcap = e->node_drawn_cap;

    s->tree = {};
    s->tree.nodes = reinterpret_cast<InlayUiNode*>(snap.blob + o.nodes);
    s->tree.styles = reinterpret_cast<NodeStyle*>(snap.blob + o.styles);
    s->tree.node_count = snap.node_count;
    s->tree.node_capacity = snap.node_count;
    s->tree.text = reinterpret_cast<char*>(snap.blob + o.text);
    s->tree.text_used = snap.text_len;
    s->tree.cold_visuals = reinterpret_cast<ColdVisualStyle*>(snap.blob + o.colds);
    s->tree.cold_visual_count = snap.cold_count;
    s->tree.shadow_pool = reinterpret_cast<ShadowSpec*>(snap.blob + o.shadows);
    s->tree.shadow_pool_count = snap.shadow_count;
    s->tree.gradient_pool = reinterpret_cast<GradientSpec*>(snap.blob + o.grads);
    s->tree.gradient_pool_count = snap.grad_count;
    s->tree.item_pool = reinterpret_cast<InlayItemEntry*>(snap.blob + o.items);
    s->tree.item_pool_count = snap.item_count;
    s->tree.grid_tracks = reinterpret_cast<EtchGridTrack*>(snap.blob + o.tracks);
    s->tree.grid_track_count = snap.grid_track_count;
    s->tree.node_extra_idx = reinterpret_cast<uint32_t*>(snap.blob + o.xidx);
    s->tree.core_extras = reinterpret_cast<CoreNodeExtra*>(snap.blob + o.extras);
    s->tree.core_extra_count = snap.extra_count;
    e->node_drawn_ids = nullptr;
    e->node_drawn_cap = 0u;
    e->in_presence_replay = true;

    WidgetEvents dummy_events = {};
    for (uint32_t at = 0u; at != INLAY_UI_NONE && at < snap.node_count; at = s->tree.nodes[at].next_sibling) {
        inlay_ui_draw_node(s, at, parent_id, theme, &dummy_events);
    }

    e->in_presence_replay = false;
    s->tree = saved_tree;
    e->node_drawn_ids = saved_drawn;
    e->node_drawn_cap = saved_dcap;
}

} // namespace

void inlay_ui_free_svg_icon_cache(InlaySurface* s) noexcept {
    if (!s) return;
    auto* e = ext(s);
    if (s->etch) {
        for (uint32_t i = 0u; i < e->svg_icon_cache_count; ++i) {
            if (e->svg_icon_cache[i].icon_id != ETCH_INVALID_ICON) {
                etch_unregister_icon(s->etch, e->svg_icon_cache[i].icon_id);
                e->svg_icon_cache[i].icon_id = uint16_t(ETCH_INVALID_ICON);
            }
        }
    }
    e->svg_icon_cache_count = 0u;
}

void inlay_ui_free_presence_snapshots(InlaySurface* s) noexcept {
    if (!s) return;
    auto* e = ext(s);
    if (e->presence_snapshots) {
        for (uint32_t i = 0u; i < e->presence_snapshot_count; ++i) {
            SDL_free(e->presence_snapshots[i].blob);
        }
        SDL_free(e->presence_snapshots);
        e->presence_snapshots = nullptr;
    }
    e->presence_snapshot_count = 0u;
    e->presence_snapshot_cap = 0u;
    e->presence_snapshot_bytes = 0u;
}

void inlay_ui_draw_error_card(InlaySurface* s, const EtchTheme& theme, const char* error, bool reload) {
    const bool dark = inlay_is_dark_theme(theme);
    auto wrap = etch_box_desc_default();
    wrap.axis = ETCH_AXIS_COL;
    wrap.width = etch_sizing_grow(0.f, 0.f);
    wrap.height = etch_sizing_fit(0.f, 0.f);
    wrap.padding = etch_padding_all(14.f);
    etch_begin_box(&wrap);

    auto card = etch_box_desc_default();
    card.axis = ETCH_AXIS_COL;
    card.width = etch_sizing_grow(0.f, 0.f);
    card.height = etch_sizing_fit(0.f, 0.f);
    card.background = theme.bg_elevated;
    card.border_color = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 165u : 140u);
    card.border_width = 1.f;
    card.radius = etch_corners_all(theme.radius_panel_px);
    card.continuous_corners = true;
    card.clip_children = true;
    card.elevation = ETCH_ELEVATION_MD;
    etch_begin_box(&card);

    auto hdr = etch_box_desc_default();
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_grow(0.f, 0.f);
    hdr.height = etch_sizing_fit(0.f, 0.f);
    hdr.padding = etch_padding_xy(14.f, 10.f);
    hdr.gap = 8.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.background = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 28u : 18u);
    hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
    hdr.border_color = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 76u : 56u);
    etch_begin_box(&hdr);

    auto dot = etch_box_desc_default();
    dot.width = etch_sizing_fixed(8.f);
    dot.height = etch_sizing_fixed(8.f);
    dot.radius = etch_corners_all(4.f);
    dot.background = theme.danger;
    etch_box(&dot);

    auto title = etch_text_desc_default();
    title.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
    title.font_size_px = 13.f;
    title.color = dark ? etch_color_blend_over(theme.danger, etch_color_white(88u)) : theme.danger;
    title.wrap = false;
    etch_text(reload ? ETCH_STR_LIT("Reload Error") : ETCH_STR_LIT("Surface Error"), &title);

    if (s->path[0]) {
        const char* base = s->path;
        for (const char* p = s->path; *p; ++p) {
            if (*p == '/' || *p == '\\') base = p + 1;
        }
        auto sp = etch_box_desc_default();
        sp.width = etch_sizing_grow(0.f, 0.f);
        sp.height = etch_sizing_fixed(1.f);
        etch_box(&sp);

        auto fn = etch_text_desc_default();
        fn.font_id = uint16_t(ETCH_FONT_MONO);
        fn.font_size_px = 11.5f;
        fn.color = theme.text_muted;
        fn.wrap = false;
        fn.ellipsis = true;
        etch_text(inlay_ui_frame_text(s, {base, uint32_t(std::strlen(base)), false}), &fn);
    }
    etch_end_box();

    auto body = etch_box_desc_default();
    body.axis = ETCH_AXIS_COL;
    body.width = etch_sizing_grow(0.f, 0.f);
    body.height = etch_sizing_fit(0.f, 0.f);
    body.padding = etch_padding_xy(14.f, 12.f);
    etch_begin_box(&body);

    auto msg = etch_text_desc_default();
    msg.font_id = uint16_t(ETCH_FONT_MONO);
    msg.font_size_px = 12.5f;
    msg.line_height_px = 18.5f;
    msg.color = theme.text_primary;
    msg.wrap = true;
    msg.selectable = true;
    etch_text(inlay_ui_frame_text(s, {error, uint32_t(std::strlen(error)), false}), &msg);

    etch_end_box();
    etch_end_box();
    etch_end_box();
}



bool inlay_ui_node_captures_pointer(const InlaySurface* s, const NodeStyle& st,
                                    const ColdVisualStyle* cold, const CoreNodeExtra* extra) noexcept {
    if ((st.flags & (NfClickable | NfScrollX | NfScrollY)) != 0u) return true;
    if (has_event(st.action, st.handler)) return true;
    if (extra) {
        if ((extra->flags & CefStopPropagation) != 0u) return true;
        if (has_event(extra->long_press_action, extra->long_press_handler)) return true;
        if (has_event(extra->dbl_action, extra->dbl_handler)) return true;
        if (has_event(extra->rclick_action, extra->rclick_handler)) return true;
    }
    if (cold) {
        if (has_event(cold->on_focus_action, cold->on_focus_handler)) return true;
        if (has_event(cold->on_key_action, cold->on_key_handler) && !cold->global_keys) return true;
        if (has_event(cold->on_text_action, cold->on_text_handler) && !cold->global_keys) return true;
        if (s && cold->dnd_idx != INLAY_UI_NONE && cold->dnd_idx < s->tree.dnd_spec_count) {
            const NodeDndSpec& dnd = s->tree.dnd_specs[cold->dnd_idx];
            if (dnd.draggable ||
                has_event(dnd.on_drop_action, dnd.on_drop_handler) ||
                has_event(dnd.on_file_drop_action, dnd.on_file_drop_handler) ||
                has_event(dnd.on_drag_hover_action, dnd.on_drag_hover_handler)) {
                return true;
            }
        }
    }
    return false;
}

void inlay_ui_dispatch_box_interaction(InlaySurface* s, uint32_t index, uint32_t id, WidgetEvents* events) {
    const auto& st = s->tree.styles[index];
    dispatch_box_interaction(s, st, inlay_ui_get_cold(s, st), get_core_extra(s, index), id, events);
}

uint16_t inlay_ui_resolve_named_icon(InlaySurface* s, EtchStr name) noexcept {
    if (!s || !s->etch || !name.chars || name.length == 0u) return uint16_t(ETCH_INVALID_ICON);
    return etch_builtin_icon(s->etch, name);
}

uint16_t inlay_ui_resolve_svg_icon(InlaySurface* s, EtchStr path, EtchVec4 view_box,
                                   float stroke_width, bool filled) noexcept {
    if (!s || !s->etch || !path.chars || path.length == 0u) return uint16_t(ETCH_INVALID_ICON);
    uint64_t h = inlay_fnv1a_64(path.chars, path.length);
    const uint32_t vb_bits[6] = {
        static_cast<uint32_t>(view_box.x * 16.f),
        static_cast<uint32_t>(view_box.y * 16.f),
        static_cast<uint32_t>(view_box.z * 16.f),
        static_cast<uint32_t>(view_box.w * 16.f),
        static_cast<uint32_t>(stroke_width * 64.f),
        filled ? 1u : 0u
    };
    h ^= inlay_fnv1a_64(reinterpret_cast<const char*>(vb_bits), sizeof(vb_bits));
    if (h == 0u) h = 1u;

    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->svg_icon_cache_count; ++i) {
        if (e->svg_icon_cache[i].key_hash == h && e->svg_icon_cache[i].icon_id != ETCH_INVALID_ICON) {
            e->svg_icon_cache[i].last_used_frame = s->frame_counter;
            return e->svg_icon_cache[i].icon_id;
        }
    }

    uint16_t slot_hint = uint16_t(ETCH_INVALID_ICON);
    SvgIconCacheSlot* slot = nullptr;
    if (e->svg_icon_cache_count < kMaxCachedSvgIcons) {
        slot = &e->svg_icon_cache[e->svg_icon_cache_count++];
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < kMaxCachedSvgIcons; ++i) {
            if (e->svg_icon_cache[i].last_used_frame < e->svg_icon_cache[victim].last_used_frame) {
                victim = i;
            }
        }
        slot = &e->svg_icon_cache[victim];
        if (slot->icon_id != ETCH_INVALID_ICON) {
            slot_hint = slot->icon_id;
            etch_unregister_icon(s->etch, slot->icon_id);
            slot->icon_id = uint16_t(ETCH_INVALID_ICON);
            slot->key_hash = 0u;
        }
    }

    uint16_t icon_id = uint16_t(ETCH_INVALID_ICON);
    if (filled) {
        icon_id = etch_register_svg_icon(s->etch, path, view_box, slot_hint);
    } else {
        auto sd = etch_svg_stroke_desc_default();
        sd.view_box = view_box;
        sd.stroke_width = stroke_width > 0.f ? stroke_width : 2.f;
        sd.slot_hint = slot_hint;
        icon_id = etch_register_svg_stroke_icon(s->etch, path, &sd);
    }
    if (icon_id != ETCH_INVALID_ICON) {
        *slot = {h, icon_id, s->frame_counter};
    } else if (slot == &e->svg_icon_cache[e->svg_icon_cache_count - 1u] && slot_hint == ETCH_INVALID_ICON) {
        --e->svg_icon_cache_count;
    }
    return icon_id;
}

uint16_t inlay_ui_resolve_icon_id(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold) noexcept {
    if (!s) return uint16_t(ETCH_INVALID_ICON);
    if ((st.flags2 & Nf2HasIcon) && st.icon_id != ETCH_INVALID_ICON) {
        return st.icon_id;
    }
    if (cold) {
        if ((cold->cflags2 & Cf2HasIconName) && cold->icon_name.len > 0u) {
            return inlay_ui_resolve_named_icon(s, inlay_ui_slice(s, cold->icon_name));
        }
        if ((cold->cflags2 & Cf2HasSvgPath) && cold->svg_path.len > 0u) {
            return inlay_ui_resolve_svg_icon(s, inlay_ui_slice(s, cold->svg_path),
                                             EtchVec4{cold->svg_vb[0], cold->svg_vb[1], cold->svg_vb[2], cold->svg_vb[3]}, cold->svg_stroke_width,
                                             (cold->cflags2 & Cf2SvgFilled) != 0u);
        }
    }
    return uint16_t(ETCH_INVALID_ICON);
}

bool inlay_ui_current_group_state(const InlaySurface* s, uint32_t target_hash,
                                  bool* out_hovered, bool* out_pressed) noexcept {
    if (out_hovered) *out_hovered = false;
    if (out_pressed) *out_pressed = false;
    if (!s) return false;
    const auto* e = ext(s);
    for (uint32_t i = e->group_depth; i > 0u; --i) {
        const auto& g = e->group_stack[i - 1u];
        if (target_hash == 0u || g.name_hash == target_hash) {
            if (out_hovered) *out_hovered = allows_hover(s) && g.hovered;
            if (out_pressed) *out_pressed = g.pressed;
            return true;
        }
    }
    return false;
}

const InheritedTextStyle* inlay_ui_current_text_inherit(const InlaySurface* s) noexcept {
    if (!s) return nullptr;
    const auto* e = ext(s);
    return e->text_inherit_depth > 0u ? &e->text_inherit_stack[e->text_inherit_depth - 1u] : nullptr;
}

SelectStateSlot* inlay_ui_find_or_add_select_state(InlaySurface* s, uint32_t element_id) noexcept {
    if (!s) return nullptr;
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->select_state_count; ++i) {
        if (e->select_states[i].element_id == element_id) {
            e->select_states[i].last_used_frame = s->frame_counter;
            return &e->select_states[i];
        }
    }
    SelectStateSlot* slot = nullptr;
    if (e->select_state_count < kSelectStateHardCap &&
        inlay_grow_pod(e->select_states, e->select_state_cap, e->select_state_count + 1u,
                       kSelectStateInitCap, kSelectStateHardCap)) {
        slot = &e->select_states[e->select_state_count++];
    } else if (e->select_state_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < e->select_state_count; ++i) {
            if (e->select_states[i].last_used_frame < e->select_states[victim].last_used_frame) {
                victim = i;
            }
        }
        slot = &e->select_states[victim];
    } else {
        return nullptr;
    }
    *slot = {};
    slot->element_id = element_id;
    slot->highlight_idx = -1;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

void inlay_ui_emit_selection_value(InlaySurface* s, WidgetEvents* events, const NodeStyle& host,
                                   const NodeStyle* item, int32_t fallback) {
    emit_selection_value_event(s, events, host, item, fallback);
}

EtchSizing inlay_ui_resolve_sizing(const InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                                   bool vertical, EtchSizing fallback) noexcept {
    const bool explicit_set = vertical ? ((st.flags2 & Nf2HExplicit) != 0u) : ((st.flags2 & Nf2WExplicit) != 0u);
    const auto kind = static_cast<EtchSizingKind>(vertical ? st.h_kind : st.w_kind);
    const float val = vertical ? st.h_val : st.w_val;
    const float min_px = cold ? (vertical ? cold->h_min : cold->w_min) : 0.f;
    const float max_px = cold ? (vertical ? cold->h_max : cold->w_max) : 0.f;

    EtchSizing r = fallback;
    if (explicit_set) {
        if (kind == ETCH_SIZING_GROW) {
            r = etch_sizing_grow(min_px, max_px);
        } else if (kind == ETCH_SIZING_FIXED) {
            float v = val;
            if (min_px > 0.f && v < min_px) v = min_px;
            if (max_px > 0.f && v > max_px) v = max_px;
            r = etch_sizing_fixed(v);
        } else if (kind == ETCH_SIZING_PERCENT) {
            r = etch_sizing_percent(val);
            r.min = min_px;
            r.max = max_px;
        } else {
            r = etch_sizing_fit(min_px, max_px);
        }
    } else if (s && (st.flags & NfHasFlexGrow) != 0u && st.flex_grow > 0.f &&
               (vertical == s->draw_parent_col)) {
        r = etch_sizing_grow(min_px, max_px);
    } else {
        if (min_px > 0.f) r.min = min_px;
        if (max_px > 0.f) r.max = max_px;
    }
    if (cold && (cold->cflags3 & Cf3TouchMinTarget) && etch_is_touch_density(s->etch)) {
        r = min_touch_size(r, 44.f);
    }
    return r;
}

void inlay_ui_apply_mobile_insets(const InlaySurface* s, uint32_t flags,
                                  EtchPadding& padding, EtchPadding& margin) noexcept {
    if (flags & Cf3SafePadding) {
        const auto safe = etch_window_safe_area_insets(s->etch, nullptr);
        if (flags & Cf3SafePadTop) padding.top += safe.top;
        if (flags & Cf3SafePadRight) padding.right += safe.right;
        if (flags & Cf3SafePadBottom) padding.bottom += safe.bottom;
        if (flags & Cf3SafePadLeft) padding.left += safe.left;
    }
    if (flags & (Cf3KeyboardPadBottom | Cf3KeyboardMarginBottom)) {
        const float bottom = etch_window_keyboard_insets(s->etch, nullptr).bottom;
        if (flags & Cf3KeyboardPadBottom) padding.bottom += bottom;
        if (flags & Cf3KeyboardMarginBottom) margin.bottom += bottom;
    }
}

EtchCorners inlay_ui_resolve_corners(const NodeStyle& st, const ColdVisualStyle* cold,
                                     const EtchTheme& theme, float fallback) noexcept {
    if ((st.flags & NfRadiusSet) == 0u) return etch_corners_all(fallback);
    if (cold && (cold->cflags & CfPerCornerRadius)) {
        return {
            resolve_corner_val(cold->radius_vals.tl, cold->radius_tok[0], theme),
            resolve_corner_val(cold->radius_vals.tr, cold->radius_tok[1], theme),
            resolve_corner_val(cold->radius_vals.br, cold->radius_tok[2], theme),
            resolve_corner_val(cold->radius_vals.bl, cold->radius_tok[3], theme),
        };
    }
    return etch_corners_all(resolve_corner_val(st.radius_px, st.radius_tok, theme));
}

void inlay_ui_populate_box_desc(InlaySurface* s, const NodeStyle& st, const EtchTheme& theme,
                                uint32_t id, EtchBoxDesc& box, bool use_layer) noexcept {
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = (&st >= s->tree.styles && &st < s->tree.styles + s->tree.node_count)
        ? get_core_extra(s, static_cast<uint32_t>(&st - s->tree.styles))
        : nullptr;
    if (extra && (extra->flags & CefWindowDragPassthrough)) {
        box.window_drag_passthrough = true;
    }
    const bool dark = inlay_is_dark_theme(theme);
    const EtchColor default_inset = dark
        ? etch_rgba8(0u, 0u, 0u, 110u)
        : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 28u);

    box.id = id;
    box.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
    box.width = inlay_ui_resolve_sizing(s, st, cold, false, box.width);
    box.height = inlay_ui_resolve_sizing(s, st, cold, true, box.height);
    if (st.flags & NfHasPadding) box.padding = st.padding;
    if (cold) {
        if (cold->cflags & CfHasMargin) box.margin = cold->margin;
        inlay_ui_apply_mobile_insets(s, cold->cflags3, box.padding, box.margin);
    }
    if (st.flags & NfHasGap) box.gap = st.gap;
    if (cold && (cold->cflags & CfHasRowGap)) box.row_gap = cold->row_gap;
    if (st.flags & NfHasAlignX) box.align_x = static_cast<EtchAlignX>(st.align_x);
    if (st.flags & NfHasAlignY) box.align_y = static_cast<EtchAlignY>(st.align_y);
    if (st.flags & NfHasJustify) box.justify = static_cast<EtchJustify>(st.justify);
    if (st.flags & NfHasAlignSelf) box.align_self = static_cast<EtchAlignSelf>(st.align_self);
    if (st.flags & NfHasFlexGrow) box.flex_grow = st.flex_grow;
    if (st.flags & NfHasFlexShrink) box.flex_shrink = st.flex_shrink;
    if (st.flags & NfHasWrap) box.wrap = (st.flags & NfWrapFlag) != 0u;
    if (cold && (cold->cflags & CfHasAspectRatio)) box.aspect_ratio = cold->aspect_ratio;
    if (st.flags & NfShrinkWidth) box.shrink_width = true;
    if (st.flags & NfShrinkHeight) box.shrink_height = true;
    if (cold) {
        if (cold->grid_cols > 0u) box.grid_columns = cold->grid_cols;
        if (cold->grid_auto_mode != GridAutoNone) {
            const EtchRect mb = etch_element_bounds(id);
            float avail_w = mb.w;
            if (avail_w <= 0.5f) {
                if (box.width.kind == ETCH_SIZING_FIXED && box.width.value > 0.f) {
                    avail_w = box.width.value;
                } else {
                    avail_w = s->current_container_width_px > 0.f ? s->current_container_width_px : s->last_view_width_px;
                    if (!ext(s)->in_presence_replay) etch_request_redraw(s->etch);
                }
            }
            const float pad_x = box.padding.left + box.padding.right;
            const float bw_x = (cold->cflags & CfHasBorderSides)
                ? (cold->border_sides.left + cold->border_sides.right)
                : ((st.flags & NfHasBorderWidth) ? std::fmax(0.f, st.border_width) * 2.f : 0.f);
            const float content_w = std::fmax(0.f, avail_w - pad_x - bw_x);
            const EtchGridTrack& at = cold->grid_auto_track;
            const float min_col = (at.kind == ETCH_SIZING_FIXED && at.value > 0.f)
                ? at.value
                : (at.min_px > 0.f ? at.min_px : 100.f);
            const float gap_x = box.gap > 0.f ? box.gap : 0.f;
            uint32_t cols = 1u;
            if (content_w > 0.f && (min_col + gap_x) > 0.f) {
                const float raw_cols = std::floor((content_w + gap_x + 0.01f) / (min_col + gap_x));
                cols = raw_cols >= 1.f ? static_cast<uint32_t>(raw_cols) : 1u;
            }
            if (cols > 64u) cols = 64u;
            if (cold->grid_auto_mode == GridAutoFit && &st >= s->tree.styles && &st < s->tree.styles + s->tree.node_count) {
                const uint32_t ni = static_cast<uint32_t>(&st - s->tree.styles);
                uint32_t child_cnt = 0u;
                for (uint32_t ch = s->tree.nodes[ni].first_child; ch != INLAY_UI_NONE && child_cnt < cols;
                     ch = s->tree.nodes[ch].next_sibling) {
                    ++child_cnt;
                }
                if (child_cnt > 0u && child_cnt < cols) cols = child_cnt;
            }
            if (auto* ftr = static_cast<EtchGridTrack*>(
                    etch_frame_arena_alloc(s->etch, size_t(cols) * sizeof(EtchGridTrack), alignof(EtchGridTrack)))) {
                for (uint32_t ci = 0u; ci < cols; ++ci) ftr[ci] = at;
                box.grid_tracks = ftr;
                box.grid_track_count = cols;
                box.grid_columns = static_cast<uint16_t>(cols);
            } else {
                box.grid_columns = static_cast<uint16_t>(cols);
            }
        } else if ((cold->cflags2 & Cf2HasGridColTracks) && cold->grid_col_track_cnt > 0u &&
                   cold->grid_col_track_off + cold->grid_col_track_cnt <= s->tree.grid_track_count) {
            const EtchGridTrack* tr_ptr = s->tree.grid_tracks + cold->grid_col_track_off;
            if (ext(s)->in_presence_replay) {
                if (auto* ftr = static_cast<EtchGridTrack*>(etch_frame_arena_alloc(
                        s->etch, size_t(cold->grid_col_track_cnt) * sizeof(EtchGridTrack), alignof(EtchGridTrack)))) {
                    std::memcpy(ftr, tr_ptr, size_t(cold->grid_col_track_cnt) * sizeof(EtchGridTrack));
                    tr_ptr = ftr;
                }
            }
            box.grid_tracks = tr_ptr;
            box.grid_track_count = cold->grid_col_track_cnt;
            box.grid_columns = cold->grid_col_track_cnt;
        }
        if ((cold->cflags2 & Cf2HasGridRowTracks) && cold->grid_row_track_cnt > 0u &&
            cold->grid_row_track_off + cold->grid_row_track_cnt <= s->tree.grid_track_count) {
            const EtchGridTrack* tr_ptr = s->tree.grid_tracks + cold->grid_row_track_off;
            if (ext(s)->in_presence_replay) {
                if (auto* ftr = static_cast<EtchGridTrack*>(etch_frame_arena_alloc(
                        s->etch, size_t(cold->grid_row_track_cnt) * sizeof(EtchGridTrack), alignof(EtchGridTrack)))) {
                    std::memcpy(ftr, tr_ptr, size_t(cold->grid_row_track_cnt) * sizeof(EtchGridTrack));
                    tr_ptr = ftr;
                }
            }
            box.grid_row_tracks = tr_ptr;
            box.grid_row_track_count = cold->grid_row_track_cnt;
        }
        if (cold->col_span > 1u) box.grid_col_span = cold->col_span;
        if (cold->row_span > 1u) box.grid_row_span = cold->row_span;
        if ((cold->cflags3 & Cf3HasPositionMode) != 0u) {
            box.position_mode = static_cast<EtchPositionMode>(cold->position_mode);
            if (box.position_mode != ETCH_POSITION_FLOW && !(cold->cflags & CfHasZIndex)) {
                box.z_index = 0;
            }
        }
        if (cold->cflags3 & Cf3ScrollWithParent) {
            box.absolute_scrolls_with_parent = true;
        }
        if (cold->cflags2 & Cf2HasInsets) {
            box.insets = cold->insets;
        }
        if (cold->cflags2 & Cf2HasHeroId) {
            box.hero_id = cold->hero_id;
        }
    }

    const ColorRef eff_bg = inlay_ui_eff_bg(st, cold, dark);
    const ColorRef eff_border = inlay_ui_eff_border(st, cold, dark);
    if (eff_bg.set) box.background = inlay_ui_resolve_color(eff_bg, theme, box.background);
    if (st.flags & NfHasBorderWidth) box.border_width = std::fmax(0.f, st.border_width);
    if (cold && (cold->cflags & CfHasBorderSides) && has_border_sides(cold->border_sides)) {
        box.border_sides = cold->border_sides;
    }
    if (eff_border.set) {
        box.border_color = inlay_ui_resolve_color(eff_border, theme, theme.border_subtle);
    } else if ((box.border_width > 0.f || has_border_sides(box.border_sides)) && box.border_color.a == 0u) {
        box.border_color = theme.border_subtle;
    }
    if (st.flags & NfRadiusSet) box.radius = inlay_ui_resolve_corners(st, cold, theme, 0.f);
    if (cold && (cold->cflags & CfHasContinuousCorners)) {
        box.continuous_corners = (cold->cflags & CfContinuousCorners) != 0u;
    }

    if (cold) {
        if (cold->cflags & CfHasElevation) box.elevation = cold->elevation;
        if (cold->shadow_count > 0u) {
            const uint8_t sc = cold->shadow_count > 4u ? 4u : cold->shadow_count;
            box.shadow_count = sc;
            for (uint8_t i = 0u; i < sc; ++i) {
                const auto& sh = s->tree.shadow_pool[cold->shadow_offset + i];
                auto sl = etch_shadow_layer_default();
                sl.offset = {sh.x, sh.y};
                sl.blur_px = std::fmax(0.f, sh.blur);
                sl.spread_px = sh.spread;
                sl.inset = sh.inset;
                const EtchColor fallback_sh = sh.inset ? default_inset : theme.shadow;
                sl.color = sh.color.set ? inlay_ui_resolve_color(sh.color, theme, fallback_sh) : fallback_sh;
                box.shadows[i] = sl;
            }
        }
        if ((cold->cflags & CfInsetShadowBool) && box.shadow_count < 4u) {
            auto sl = etch_shadow_layer_default();
            sl.inset = true;
            sl.color = default_inset;
            sl.blur_px = 8.f;
            sl.offset = {0.f, 1.f};
            box.shadows[box.shadow_count++] = sl;
        }
        if (cold->gradient_idx != INLAY_UI_NONE && cold->gradient_idx < s->tree.gradient_pool_count) {
            const auto& gs = s->tree.gradient_pool[cold->gradient_idx];
            auto gd = etch_gradient_desc_default();
            gd.kind = gs.kind;
            gd.oklab = gs.oklab;
            gd.dir = {gs.dir_x, gs.dir_y};
            gd.center = {gs.center_x, gs.center_y};
            gd.angle_rad = gs.angle_rad;
            gd.stop_count = gs.stop_count;
            for (uint8_t i = 0u; i < gs.stop_count; ++i) {
                gd.stops[i].color = gs.stop_colors[i].set
                    ? inlay_ui_resolve_color(gs.stop_colors[i], theme, theme.accent)
                    : theme.accent;
                gd.stops[i].position = gs.stop_pos[i];
            }
            box.gradient = gd;
        }
        if (cold->backdrop_blur > 0.f) box.backdrop_blur = cold->backdrop_blur;
        if (cold->cflags & CfHasBackdropSat) box.backdrop_saturation = cold->backdrop_saturation;
        if (cold->cflags & CfHasBackdropBright) box.backdrop_brightness = cold->backdrop_brightness;
        if (cold->backdrop_noise > 0.f) box.backdrop_noise = cold->backdrop_noise;
        if (cold->cflags & CfHasTopRimAlpha) box.top_rim_alpha = cold->top_rim_alpha;
        if (cold->cflags & CfHasBlendMode) box.blend_mode = cold->blend_mode;

        if (cold->cflags & CfHasAttachTo) box.attach_to = cold->attach_to;
        if (cold->cflags & CfHasAnchorElement) box.anchor_element = cold->anchor_element;
        if (cold->cflags & CfHasAnchorParent) box.anchor_parent = cold->anchor_parent;
        if (cold->cflags & CfHasFloatingOffset) box.floating_offset = cold->floating_offset;
        if (cold->cflags & CfHasZIndex) box.z_index = cold->z_index;
        if (cold->cflags & CfPointerPassthrough) box.pointer_passthrough = true;
        if (cold->cflags & CfHasClampToViewport) {
            box.clamp_to_viewport = (cold->cflags & CfClampToViewport) != 0u;
        }
        if (cold->cflags & CfFlipOnOverflow) box.flip_on_overflow = true;
    }

    // State overrides (hover / press / focus / group-hover / group-active / focus-within) & transitions.
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool hov = !disabled && allows_hover(s) && etch_hovered(id);
    const bool prs = !disabled && etch_pressed(id);
    const bool foc = !disabled && etch_focused(id);
    bool g_hov = false;
    bool g_prs = false;
    if (!disabled && cold && (cold->cflags2 & (Cf2HasGroupHover | Cf2HasGroupActive))) {
        inlay_ui_current_group_state(s, cold->target_group_hash, &g_hov, &g_prs);
    }
    const bool fw = !disabled && cold && (cold->cflags2 & Cf2HasFocusWithin) && ext(s)->cur_node_focus_within;
    const bool explicit_trans = cold && (cold->cflags & CfHasTransition);
    const bool has_trans = explicit_trans && cold->transition.prop_mask != TransNone;
    const uint16_t tmask = has_trans ? cold->transition.prop_mask : 0u;

    // Background (TransBg)
    if (tmask & TransBg) {
        EtchColor target_bg = box.background;
        if (fw && cold->fw_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->fw_bg, theme, target_bg);
        }
        if (g_hov && cold->gh_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->gh_bg, theme, target_bg);
        }
        if (g_prs && cold->ga_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->ga_bg, theme, target_bg);
        }
        if (prs && cold->press_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->press_bg, theme, target_bg);
        } else if (hov && cold->hover_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->hover_bg, theme, target_bg);
        } else if (hov && box.hover_background.a != 0u) {
            target_bg = box.hover_background;
        }
        box.background = inlay_ui_tween_color(s, etch_id_index(id, 0x7201u), TransBg,
                                              target_bg, cold->transition);
        box.hover_background = {}; // Double-animation guard
    } else if (cold) {
        if (fw && cold->fw_bg.set) {
            box.background = inlay_ui_resolve_color(cold->fw_bg, theme, box.background);
        }
        if (g_hov && cold->gh_bg.set) {
            box.background = inlay_ui_resolve_color(cold->gh_bg, theme, box.background);
        }
        if (g_prs && cold->ga_bg.set) {
            box.background = inlay_ui_resolve_color(cold->ga_bg, theme, box.background);
        }
        if (prs && cold->press_bg.set) {
            box.background = inlay_ui_resolve_color(cold->press_bg, theme, box.background);
            box.hover_background = {};
        } else if (cold->hover_bg.set) {
            box.hover_background = inlay_ui_resolve_color(cold->hover_bg, theme, box.hover_background);
        }
    }

    // Border color & focus-within border/ring (TransBorder)
    if (fw && cold && (cold->cflags2 & Cf2FwBorderWidth)) {
        box.border_width = cold->fw_border_width;
    }
    if (tmask & TransBorder) {
        EtchColor target_bc = box.border_color;
        if (g_hov && cold->gh_border.set) {
            target_bc = inlay_ui_resolve_color(cold->gh_border, theme, target_bc);
        }
        if (g_prs && cold->ga_border.set) {
            target_bc = inlay_ui_resolve_color(cold->ga_border, theme, target_bc);
        }
        if (foc && cold->focus_border_color.set) {
            target_bc = inlay_ui_resolve_color(cold->focus_border_color, theme, target_bc);
        } else if (fw && cold->fw_border.set) {
            target_bc = inlay_ui_resolve_color(cold->fw_border, theme, target_bc);
        } else if (prs && cold->press_border_color.set) {
            target_bc = inlay_ui_resolve_color(cold->press_border_color, theme, target_bc);
        } else if (hov && cold->hover_border_color.set) {
            target_bc = inlay_ui_resolve_color(cold->hover_border_color, theme, target_bc);
        } else if (hov && box.hover_border_color.a != 0u) {
            target_bc = box.hover_border_color;
        }
        box.border_color = inlay_ui_tween_color(s, etch_id_index(id, 0x7203u), TransBorder,
                                                target_bc, cold->transition);
        box.hover_border_color = {}; // Double-animation guard
    } else if (cold) {
        if (g_hov && cold->gh_border.set) {
            box.border_color = inlay_ui_resolve_color(cold->gh_border, theme, box.border_color);
        }
        if (g_prs && cold->ga_border.set) {
            box.border_color = inlay_ui_resolve_color(cold->ga_border, theme, box.border_color);
        }
        if (foc && cold->focus_border_color.set) {
            box.border_color = inlay_ui_resolve_color(cold->focus_border_color, theme, box.border_color);
            box.hover_border_color = {};
        } else if (fw && cold->fw_border.set) {
            box.border_color = inlay_ui_resolve_color(cold->fw_border, theme, box.border_color);
            box.hover_border_color = {};
        } else if (prs && cold->press_border_color.set) {
            box.border_color = inlay_ui_resolve_color(cold->press_border_color, theme, box.border_color);
            box.hover_border_color = {};
        } else if (cold->hover_border_color.set) {
            box.hover_border_color = inlay_ui_resolve_color(cold->hover_border_color, theme, box.hover_border_color);
        }
    }
    if (cold && box.shadow_count < 4u) {
        const bool show_focus_ring = foc && cold->focus_ring_color.set;
        const bool show_fw_ring = fw && (cold->cflags2 & Cf2FwRing) != 0u;
        const bool show_static_ring = (cold->cflags2 & Cf2StaticRing) != 0u && cold->static_ring_color.set;
        if (show_focus_ring || show_fw_ring || show_static_ring) {
            auto ring_sh = etch_shadow_layer_default();
            ring_sh.offset = {0.f, 0.f};
            ring_sh.blur_px = 0.f;
            if (show_focus_ring) {
                ring_sh.spread_px = cold->focus_ring_width >= 0.f ? cold->focus_ring_width : 2.f;
                ring_sh.color = inlay_ui_resolve_color(cold->focus_ring_color, theme, theme.focus_ring);
            } else if (show_fw_ring) {
                ring_sh.spread_px = cold->fw_ring_width >= 0.f ? cold->fw_ring_width : 2.f;
                ring_sh.color = cold->fw_ring.set
                    ? inlay_ui_resolve_color(cold->fw_ring, theme, theme.focus_ring)
                    : theme.focus_ring;
            } else {
                ring_sh.spread_px = cold->static_ring_width >= 0.f ? cold->static_ring_width : 2.f;
                ring_sh.color = inlay_ui_resolve_color(cold->static_ring_color, theme, theme.focus_ring);
            }
            if (ring_sh.spread_px > 0.f) {
                box.shadows[box.shadow_count++] = ring_sh;
            }
        }
    }

    // Hover / press scale (TransTransform)
    if (tmask & TransTransform) {
        // Double-animation guard: layer transform already interpolated hover/press scale.
        box.hover_scale = 1.0f;
        box.press_scale = 1.0f;
    } else if (cold) {
        if (cold->cflags & CfHasHoverScale) box.hover_scale = cold->hover_scale;
        if (cold->cflags & CfHasPressScale) box.press_scale = cold->press_scale;
    }

    // Corner radius (TransLayout)
    if (tmask & TransLayout) {
        const bool uniform = (box.radius.tl == box.radius.tr &&
                              box.radius.tl == box.radius.br &&
                              box.radius.tl == box.radius.bl);
        if (uniform) {
            const float r = std::fmax(0.f, inlay_ui_tween_scalar(
                s, etch_id_index(id, 0x720Au), TransLayout, box.radius.tl, cold->transition));
            box.radius = etch_corners_all(r);
        } else {
            box.radius.tl = std::fmax(0.f, inlay_ui_tween_scalar(
                s, etch_id_index(id, 0x720Au), TransLayout, box.radius.tl, cold->transition));
            box.radius.tr = std::fmax(0.f, inlay_ui_tween_scalar(
                s, etch_id_index(id, 0x720Bu), TransLayout, box.radius.tr, cold->transition));
            box.radius.br = std::fmax(0.f, inlay_ui_tween_scalar(
                s, etch_id_index(id, 0x720Cu), TransLayout, box.radius.br, cold->transition));
            box.radius.bl = std::fmax(0.f, inlay_ui_tween_scalar(
                s, etch_id_index(id, 0x720Du), TransLayout, box.radius.bl, cold->transition));
        }
    }

    // When no explicit transition is set, default to snappy spring so hover/press smoothly spring.
    if (!explicit_trans) {
        box.transition = etch_spring_spec_snappy();
    }

    if (!allows_hover(s)) {
        box.hover_background = {};
        box.hover_border_color = {};
        box.hover_scale = 1.f;
    }
    if (st.flags & NfHasClipChildren) box.clip_children = (st.flags & NfClipChildren) != 0u;
    box.animate_layout = (st.flags & NfAnimateLayout) != 0u;
    box.animate_children = (st.flags3 & Nf3AnimateChildren) != 0u;
    if (!use_layer) {
        if (hov && cold && (cold->cflags & CfHasHoverOpacity)) {
            box.opacity = cold->hover_opacity;
        } else if (g_prs && cold && (cold->cflags2 & Cf2GaOpacity)) {
            box.opacity = cold->ga_opacity;
        } else if (g_hov && cold && (cold->cflags2 & Cf2GhOpacity)) {
            box.opacity = cold->gh_opacity;
        } else if (st.flags & NfHasOpacity) {
            box.opacity = st.opacity;
        }
    }
    if (st.flags & NfHasScrollX) box.scroll_x = (st.flags & NfScrollX) != 0u;
    if (st.flags & NfHasScrollY) box.scroll_y = (st.flags & NfScrollY) != 0u;
    if ((box.scroll_x || box.scroll_y) && (st.flags & NfHasClipChildren) == 0u) {
        box.clip_children = true;
    }
}

static bool try_draw_plain_static_text(InlaySurface* s, uint32_t index, uint32_t id,
                                       const InlayUiNode& n, const NodeStyle& st,
                                       const EtchTheme& theme) noexcept {
    if (n.kind != INLAY_UI_TEXT || n.first_child != INLAY_UI_NONE || st.cold_idx != INLAY_UI_NONE ||
        (st.flags & (NfHasOpacity | NfClickable | NfHasFlexGrow | NfHasAlignSelf)) != 0u ||
        (st.flags2 & (Nf2WExplicit | Nf2HExplicit | kNf2Container | Nf2RichInline)) != 0u ||
        st.boundary_slot != 0u || get_core_extra(s, index) != nullptr ||
        ext(s)->focus_within_depth != 0u || ext(s)->selection_group_depth != 0u ||
        has_event(st.action, st.handler)) {
        return false;
    }
    inlay_ui_stamp_drawn(s, index, id);
    const InheritedTextStyle* inh = inlay_ui_current_text_inherit(s);
    auto td = etch_text_desc_default();
    td.id = id;
    td.font_size_px = (st.flags & NfHasSize) ? st.font_size
                    : ((inh && inh->has_font_size) ? inh->font_size : st.font_size);
    td.font_id = (st.flags & NfHasFontId) ? st.font_id
               : ((inh && inh->has_font_id) ? inh->font_id : uint16_t(ETCH_FONT_SANS));
    const EtchColor fallback_col = (inh && inh->has_color) ? inh->color : theme.text_primary;
    td.color = st.color.set ? inlay_ui_resolve_color(st.color, theme, fallback_col) : fallback_col;
    if (st.flags & NfHasWrap) td.wrap = (st.flags & NfWrapFlag) != 0u;
    if (inh && inh->has_line_height) td.line_height_px = inh->line_height;
    if (inh && inh->has_letter_spacing) td.letter_spacing = inh->letter_spacing;
    if (st.flags & NfHasAlignX) td.align_x = static_cast<EtchAlignX>(st.align_x);
    if (st.flags & NfEllipsis) td.ellipsis = true;
    if (st.max_lines > 0u) td.max_lines = st.max_lines;
    EtchStr ft = inlay_ui_frame_text(s, n.text);
    ft.is_static = true;
    etch_text(ft, &td);
    return true;
}

void inlay_ui_draw_node(InlaySurface* s, uint32_t index, uint32_t parent,
                        const EtchTheme& theme, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const uint32_t id = etch_id_index(parent, n.id);

    if (try_draw_plain_static_text(s, index, id, n, st, theme)) return;

    // Exit-motion presence gating for <Presence>, <Modal>, and <Popover> (no single-frame hard cutoffs!).
    EtchPresenceResult pres = {true, 1.0f, false};
    bool has_presence_layer = false;
    float pres_exit_scale = 0.96f;
    float pres_exit_y = 4.0f;
    if (n.kind == INLAY_UI_PRESENCE || n.kind == INLAY_UI_MODAL || n.kind == INLAY_UI_POPOVER) {
        const bool want_open = (n.kind == INLAY_UI_PRESENCE && (st.flags2 & Nf2HasOpen) == 0u)
            ? (n.first_child != INLAY_UI_NONE)
            : ((st.flags & NfOpen) != 0u);
        const uint32_t pres_tag = (n.kind == INLAY_UI_PRESENCE) ? 0x9E50u
                                : (n.kind == INLAY_UI_POPOVER)  ? 0x9E51u
                                                                : 0x9E52u;
        pres = etch_presence(etch_id_index(id, pres_tag), want_open, etch_spring_spec_snappy());
        if (!pres.visible) {
            if (n.kind == INLAY_UI_PRESENCE && !ext(s)->in_presence_replay) {
                release_presence_snapshot(s, id);
            }
            return;
        }
        const ColdVisualStyle* pcold = inlay_ui_get_cold(s, st);
        if (pcold && (pcold->cflags2 & Cf2PresenceHasExit)) {
            pres_exit_scale = pcold->exit_scale;
            pres_exit_y = pcold->exit_y;
        } else if (n.kind == INLAY_UI_MODAL) {
            pres_exit_scale = 0.96f;
            pres_exit_y = 8.0f;
        }
        has_presence_layer = (pres.opacity < 0.999f || pres.exiting) && (n.kind != INLAY_UI_MODAL);
    }

    const uint32_t prev_draw_path = ext(s)->draw_path_id;
    const uint32_t cur_draw_path = etch_id_index(prev_draw_path, n.id);
    ext(s)->draw_path_id = cur_draw_path;
    if ((st.flags2 & kNf2Container) != 0u) {
        inlay_ui_record_container_width(s, cur_draw_path, etch_element_bounds(id).w);
    }
    const TextSlice prev_draw_eb = ext(s)->draw_eb_key;
    if (st.boundary_slot) {
        ext(s)->draw_eb_key = s->tree.boundary_keys[st.boundary_slot - 1u];
    }
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = get_core_extra(s, index);
    const bool prev_draw_rtl = ext(s)->draw_is_rtl;
    if (cold && cold->dir_override != 0u) {
        ext(s)->draw_is_rtl = (cold->dir_override == 2u);
    }
    const bool dark = inlay_is_dark_theme(theme);
    const bool disabled = (st.flags & NfDisabled) != 0u;
    if (!disabled && extra && has_event(extra->long_press_action, extra->long_press_handler) &&
        etch_long_press_triggered(id)) {
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->long_press_action),
                             extra->long_press_handler, ETCH_STR_LIT("null"));
    }
    const bool explicit_trans = cold && (cold->cflags & CfHasTransition);
    const bool has_trans = explicit_trans && cold->transition.prop_mask != TransNone;
    const uint16_t tmask = has_trans ? cold->transition.prop_mask : 0u;

    // Track `focus-within:` natively with 0 JS ticks.
    const uint32_t focused_eid = etch_focused_id();
    if (focused_eid != 0u && focused_eid == id && ext(s)->focus_within_depth > 0u) {
        for (uint32_t fi = 0u; fi < ext(s)->focus_within_depth; ++fi) {
            ext(s)->focus_within_stack[fi].any_descendant_focused = true;
        }
    }
    const bool prev_focus_within = ext(s)->cur_node_focus_within;
    const bool track_fw = (cold && (cold->cflags2 & Cf2HasFocusWithin) != 0u) || (n.kind == INLAY_UI_INPUT_GROUP);
    FocusWithinSlot* fw_slot = nullptr;
    bool pushed_fw = false;
    if (track_fw) {
        fw_slot = find_or_add_focus_within_slot(s, id);
        const bool direct_fw = (focused_eid != 0u) && subtree_matches_eid(s, index, id, focused_eid, 0u);
        ext(s)->cur_node_focus_within = direct_fw || (focused_eid != 0u && fw_slot && fw_slot->focused_within);
        if (ext(s)->focus_within_depth < kMaxFocusWithinStk) {
            ext(s)->focus_within_stack[ext(s)->focus_within_depth++] = {id, direct_fw};
            pushed_fw = true;
        }
    } else {
        ext(s)->cur_node_focus_within = false;
    }

    // Query ancestor group hover/active state for this node BEFORE layer transform/opacity.
    bool cur_g_hov = false;
    bool cur_g_prs = false;
    if (!disabled && cold && (cold->cflags2 & (Cf2HasGroupHover | Cf2HasGroupActive))) {
        inlay_ui_current_group_state(s, cold->target_group_hash, &cur_g_hov, &cur_g_prs);
    }

    // Step transform & opacity transitions unconditionally (identity-return guard).
    float tx = 0.f;
    float ty = 0.f;
    float sx = 1.f;
    float sy = 1.f;
    float rot = 0.f;
    if (cold && (cold->cflags & CfHasTransform)) {
        tx = cold->transform.tx;
        ty = cold->transform.ty;
        sx = cold->transform.sx;
        sy = cold->transform.sy;
        rot = cold->transform.rotation_rad;
    }
    if (!disabled && cold) {
        if (cur_g_hov && (cold->cflags2 & Cf2GhTranslate)) { tx += cold->gh_tx; ty += cold->gh_ty; }
        if (cur_g_prs && (cold->cflags2 & Cf2GaTranslate)) { tx += cold->ga_tx; ty += cold->ga_ty; }
        if (cur_g_hov && (cold->cflags2 & Cf2GhScale)) { sx *= cold->gh_scale; sy *= cold->gh_scale; }
        if (cur_g_prs && (cold->cflags2 & Cf2GaScale)) { sx *= cold->ga_scale; sy *= cold->ga_scale; }
    }
    if (tmask & TransTransform) {
        const bool hov = !disabled && allows_hover(s) && etch_hovered(id);
        const bool prs = !disabled && etch_pressed(id);
        float state_sc = 1.f;
        if (prs && (cold->cflags & CfHasPressScale)) state_sc = cold->press_scale;
        else if (hov && (cold->cflags & CfHasHoverScale)) state_sc = cold->hover_scale;
        sx *= state_sc;
        sy *= state_sc;
        sx  = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7205u), TransTransform, sx, cold->transition);
        sy  = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7206u), TransTransform, sy, cold->transition);
        rot = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7207u), TransTransform, rot, cold->transition);
        tx  = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7208u), TransTransform, tx, cold->transition);
        ty  = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7209u), TransTransform, ty, cold->transition);
        sx  = std::fmin(100.f, std::fmax(0.001f, sx));
        sy  = std::fmin(100.f, std::fmax(0.001f, sy));
    }

    float eff_opacity = (st.flags & NfHasOpacity) ? st.opacity : 1.f;
    if (!disabled && cold) {
        if (cur_g_hov && (cold->cflags2 & Cf2GhOpacity)) eff_opacity = cold->gh_opacity;
        if (cur_g_prs && (cold->cflags2 & Cf2GaOpacity)) eff_opacity = cold->ga_opacity;
        if ((cold->cflags & CfHasHoverOpacity) && allows_hover(s) && etch_hovered(id)) eff_opacity = cold->hover_opacity;
    }
    if (tmask & TransOpacity) {
        eff_opacity = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7204u), TransOpacity,
                                            eff_opacity, cold->transition);
        eff_opacity = std::fmin(1.f, std::fmax(0.f, eff_opacity));
    }

    if (has_presence_layer) {
        const float psc = pres_exit_scale + (1.0f - pres_exit_scale) * pres.opacity;
        eff_opacity *= pres.opacity;
        sx *= psc;
        sy *= psc;
        ty += (1.0f - pres.opacity) * pres_exit_y;
    }

    const bool tf_non_identity =
        std::fabs(tx) > 1e-4f || std::fabs(ty) > 1e-4f ||
        std::fabs(sx - 1.f) > 1e-4f || std::fabs(sy - 1.f) > 1e-4f ||
        std::fabs(rot) > 1e-5f;
    const bool has_blend = cold && (cold->cflags & CfHasBlendMode) && cold->blend_mode != ETCH_BLEND_NORMAL;
    const bool has_alpha_mask =
        cold && (cold->cflags & CfHasAlphaMask) && cold->alpha_mask.kind != ETCH_ALPHA_MASK_NONE;
    const bool opacity_needs_layer =
        has_presence_layer ||
        (eff_opacity < 0.9999f && ((tmask & TransOpacity) != 0u || !box_handles_opacity(n.kind)));
    const bool use_layer = tf_non_identity || has_blend || has_alpha_mask || opacity_needs_layer;

    if (use_layer) {
        auto layer = etch_layer_desc_default();
        layer.opacity = eff_opacity;
        if (tf_non_identity) {
            layer.translate = {tx, ty};
            layer.scale = {sx, sy};
            layer.rotation_rad = rot;
        }
        if (has_blend) layer.blend_mode = cold->blend_mode;
        if (has_alpha_mask) layer.alpha_mask = cold->alpha_mask;
        if (has_presence_layer) layer.animating = true;
        etch_push_layer(&layer);
    }

    // Push `group` / `group/<name>` live Etch interaction state onto fixed-depth stack for descendants.
    bool pushed_group = false;
    if (cold && (cold->cflags2 & Cf2Group) && ext(s)->group_depth < kMaxGroupStack) {
        const uint32_t act_eid = etch_active_id();
        const bool child_active = (act_eid != 0u) && subtree_matches_eid(s, index, id, act_eid, 0u);
        const bool g_h = !disabled && allows_hover(s) && (etch_hovered(id) || child_active);
        const bool g_p = !disabled && (etch_pressed(id) || child_active);
        ext(s)->group_stack[ext(s)->group_depth++] = {cold->group_name_hash, g_h, g_p};
        pushed_group = true;
    }

    // Push container text style inheritance onto fixed-depth stack for descendant <Text> & <Icon>.
    bool pushed_text_inherit = false;
    const bool can_inherit_out =
        n.first_child != INLAY_UI_NONE && n.kind != INLAY_UI_TEXT &&
        n.kind != INLAY_UI_ICON && n.kind != INLAY_UI_SVG;
    if (can_inherit_out && ext(s)->text_inherit_depth < kMaxTextInherit) {
        const ColorRef eff_tc = inlay_ui_eff_text(st, cold, dark);
        const bool has_state_tc = cold && (cold->hover_text_color.set || cold->gh_text.set ||
                                           cold->ga_text.set || cold->fw_text.set);
        const bool has_t_override =
            eff_tc.set || has_state_tc ||
            (st.flags & (NfHasSize | NfHasFontId)) != 0u ||
            (cold && (cold->cflags & (CfHasLineHeight | CfHasLetterSpacing)) != 0u);
        if (has_t_override) {
            InheritedTextStyle next_inh = ext(s)->text_inherit_depth > 0u
                ? ext(s)->text_inherit_stack[ext(s)->text_inherit_depth - 1u]
                : InheritedTextStyle{};
            if (eff_tc.set || has_state_tc) {
                next_inh.has_color = true;
                next_inh.color = resolve_live_text_color(s, st, cold, id, theme,
                                                         next_inh.has_color ? next_inh.color : theme.text_primary);
            }
            if ((st.flags & NfHasSize) && st.font_size > 0.f) {
                next_inh.has_font_size = true;
                next_inh.font_size = st.font_size;
            }
            if (st.flags & NfHasFontId) {
                next_inh.has_font_id = true;
                next_inh.font_id = st.font_id;
            }
            if (cold && (cold->cflags & CfHasLineHeight)) {
                next_inh.has_line_height = true;
                next_inh.line_height = cold->line_height;
            }
            if (cold && (cold->cflags & CfHasLetterSpacing)) {
                next_inh.has_letter_spacing = true;
                next_inh.letter_spacing = cold->letter_spacing;
            }
            ext(s)->text_inherit_stack[ext(s)->text_inherit_depth++] = next_inh;
            pushed_text_inherit = true;
        }
    }

    if (inlay_ui_is_ext_widget(n.kind)) {
        inlay_ui_draw_ext_widget(s, index, id, parent, theme, use_layer, events);
    } else {
        inlay_ui_stamp_drawn(s, index, id);
    if (n.kind == INLAY_UI_PULL_TO_REFRESH || n.kind == INLAY_UI_BOTTOM_TAB_BAR ||
        n.kind == INLAY_UI_NAVIGATION_STACK) {
        inlay_ui_draw_mobile_widget(s, index, id, theme, use_layer, events);
    } else if (n.kind == INLAY_UI_PRESENCE) {
        const bool has_live_children = (n.first_child != INLAY_UI_NONE);
        if (has_live_children && !pres.exiting && !ext(s)->in_presence_replay) {
            capture_presence_snapshot(s, id, n.first_child);
        }
        const PresenceSnapshotSlot* snap = (!has_live_children && !ext(s)->in_presence_replay)
            ? find_presence_snapshot(s, id)
            : nullptr;
        const bool has_box_style = st.bg.set || st.border_color.set || (st.flags & (NfHasPadding | NfHasGap | NfHasBorderWidth | NfRadiusSet)) != 0u ||
                                   (st.flags2 & (Nf2WExplicit | Nf2HExplicit)) != 0u;
        if (has_box_style || pres.exiting) {
            auto box = etch_box_desc_default();
            box.width = etch_sizing_fit(0.f, 0.f);
            box.height = etch_sizing_fit(0.f, 0.f);
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (pres.exiting) {
                box.pointer_passthrough = true;
            } else if (!box.pointer_passthrough && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
            if (has_live_children) {
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    inlay_ui_draw_node(s, at, id, theme, events);
                }
            } else if (snap && snap->blob && snap->node_count > 0u) {
                replay_presence_snapshot(s, *snap, id, theme);
            }
            s->draw_parent_col = prev_col;
            etch_end_box();
        } else if (has_live_children) {
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                inlay_ui_draw_node(s, at, id, theme, events);
            }
        } else if (snap && snap->blob && snap->node_count > 0u) {
            replay_presence_snapshot(s, *snap, id, theme);
        }
    } else if (n.kind == INLAY_UI_BOX || n.kind == INLAY_UI_SCROLL ||
               n.kind == INLAY_UI_CARD || n.kind == INLAY_UI_POPOVER ||
               n.kind == INLAY_UI_FORM || n.kind == INLAY_UI_INPUT_GROUP ||
               n.kind == INLAY_UI_SELECTION_GROUP || n.kind == INLAY_UI_SAFE_AREA) {
        auto box = etch_box_desc_default();
        if (n.kind == INLAY_UI_SCROLL) {
            box.scroll_x = false;
            box.scroll_y = true;
            box.clip_children = true;
            box.show_scrollbar = true;
        } else if (n.kind == INLAY_UI_CARD) {
            box.padding = etch_padding_all(14.f);
            box.gap = 10.f;
            box.background = theme.bg_elevated;
            box.border_color = theme.border_subtle;
            box.border_width = 1.f;
            box.radius = etch_corners_all(theme.radius_panel_px);
            box.continuous_corners = true;
            box.elevation = ETCH_ELEVATION_SM;
            box.top_rim_alpha = dark ? 0.06f : 0.0f;
        } else if (n.kind == INLAY_UI_FORM) {
            box.gap = 10.f;
        } else if (n.kind == INLAY_UI_INPUT_GROUP) {
            box.axis = ETCH_AXIS_ROW;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.padding = etch_padding_xy(10.f, 5.f);
            box.gap = 6.f;
            box.background = theme.bg_input;
            box.border_color = theme.border_control.a ? theme.border_control : theme.border_subtle;
            box.border_width = 1.f;
            box.radius = etch_corners_all(theme.radius_input_px);
            box.continuous_corners = true;
            if (ext(s)->cur_node_focus_within && !(cold && cold->fw_border.set)) {
                box.border_color = theme.accent;
            }
        } else if (n.kind == INLAY_UI_POPOVER) {
            box.attach_to = ETCH_ATTACH_PARENT;
            box.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
            box.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            box.z_index = 60;
            box.elevation = ETCH_ELEVATION_MD;
            box.clamp_to_viewport = true;
            box.flip_on_overflow = true;
            box.continuous_corners = true;
            box.background = theme.bg_popup;
            box.border_color = theme.border_control.a ? theme.border_control : theme.border_subtle;
            box.border_width = 1.f;
            box.radius = etch_corners_all(theme.radius_panel_px);
            box.padding = etch_padding_all(10.f);
            box.gap = 6.f;
        }
        if (((st.flags & NfClickable) != 0u ||
             (cold && has_event(cold->on_focus_action, cold->on_focus_handler))) && !disabled) {
            box.focusable = true;
        }
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (n.kind == INLAY_UI_POPOVER && pres.exiting) {
            box.pointer_passthrough = true;
        } else if (n.kind != INLAY_UI_SCROLL && n.kind != INLAY_UI_POPOVER &&
                   !box.pointer_passthrough && !box.scroll_x && !box.scroll_y && !box.focusable &&
                   !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        }

        uint32_t form_state_idx = INLAY_UI_NONE;
        ActiveFormCtx form_ctx = {};
        ActiveFormCtx* prev_form = ext(s)->active_form;
        if (n.kind == INLAY_UI_FORM) {
            FormStateEntry* form_state = find_or_add_form_state(s, id);
            if (form_state) {
                form_state_idx = static_cast<uint32_t>(form_state - ext(s)->form_states);
            }
            const uint64_t rhash = (extra && extra->field_name.len > 0u)
                ? inlay_fnv1a_64(s->tree.text + extra->field_name.off, extra->field_name.len)
                : 0u;
            if (form_state && form_state->reset_key_hash != rhash) {
                form_state->reset_key_hash = rhash;
                form_state->show_errors = false;
            }
            form_ctx = {id, form_state ? form_state->show_errors : false, false, ext(s)->form_field_pool_used, 0u};
            ext(s)->active_form = &form_ctx;
        }

        const bool open_sel_group = (n.kind == INLAY_UI_SELECTION_GROUP) ||
                                    (cold && (cold->cflags3 & Cf3SelectionGroup) != 0u);
        const uint32_t sg_id = (cold && cold->selection_group_id != 0u) ? cold->selection_group_id : id;
        const bool trap_popover = (n.kind == INLAY_UI_POPOVER && !pres.exiting);
        const bool track_safe_top = (n.kind == INLAY_UI_SAFE_AREA && cold && (cold->cflags3 & Cf3SafePadTop) != 0u);

        const uint8_t parent_consumed_before = ext(s)->child_consumed_mask;
        const uint8_t parent_bubbled_before = ext(s)->child_bubbled_mask;
        ext(s)->child_consumed_mask = 0u;
        ext(s)->child_bubbled_mask = 0u;
        etch_begin_box(&box);
        if (trap_popover) etch_begin_focus_scope(etch_id_index(id, 0xF0C1u), true);
        if (track_safe_top) ++ext(s)->safe_area_top_depth;
        if (open_sel_group) {
            etch_begin_selection_group(sg_id);
            ++ext(s)->selection_group_depth;
        }
        {
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
            const bool can_cache_children =
                (st.flags3 & Nf3StaticCacheHost) != 0u && !open_sel_group &&
                !ext(s)->in_cached_layout && !ext(s)->inspector_open &&
                !ext(s)->inspector_pick_mode && !ext(s)->in_presence_replay &&
                ext(s)->selection_group_depth == 0u && ext(s)->group_depth == 0u &&
                ext(s)->focus_within_depth == 0u && !ext(s)->active_form &&
                box.axis == ETCH_AXIS_COL && box.gap == 0.f &&
                box.align_x == ETCH_ALIGN_X_LEFT && box.align_y == ETCH_ALIGN_Y_TOP &&
                box.justify == ETCH_JUSTIFY_START && !box.wrap &&
                box.grid_columns == 0u &&
                box.grid_track_count == 0u && box.grid_row_track_count == 0u;
            if (can_cache_children) {
                uint64_t rev = 14695981039346656037ULL;
                rev = hash_u64_mix(rev, s->tree_revision);
                rev = hash_u64_mix(rev, (uint64_t(index) << 32) | uint64_t(id));
                rev = hash_u64_mix(rev, dark ? 1ULL : 0ULL);
                rev = hash_u64_mix(rev, ext(s)->draw_is_rtl ? 1ULL : 0ULL);
                auto pack_col = [](EtchColor c) noexcept -> uint64_t {
                    return uint64_t(c.r) | (uint64_t(c.g) << 8) | (uint64_t(c.b) << 16) | (uint64_t(c.a) << 24);
                };
                rev = hash_u64_mix(rev, pack_col(theme.text_primary) | (pack_col(theme.text_secondary) << 32));
                rev = hash_u64_mix(rev, pack_col(theme.bg_canvas) | (pack_col(theme.bg_elevated) << 32));
                rev = hash_u64_mix(rev, pack_col(theme.accent) | (pack_col(theme.border_subtle) << 32));
                uint32_t wbits = 0u, vwbits = 0u;
                std::memcpy(&wbits, &box.width.value, sizeof(wbits));
                std::memcpy(&vwbits, &s->last_view_width_px, sizeof(vwbits));
                rev = hash_u64_mix(rev, (uint64_t(box.width.kind) << 32) | uint64_t(wbits));
                rev = hash_u64_mix(rev, vwbits);
                if (const InheritedTextStyle* inh = inlay_ui_current_text_inherit(s)) {
                    uint32_t fsb = 0u, lhb = 0u, lsb = 0u;
                    std::memcpy(&fsb, &inh->font_size, sizeof(fsb));
                    std::memcpy(&lhb, &inh->line_height, sizeof(lhb));
                    std::memcpy(&lsb, &inh->letter_spacing, sizeof(lsb));
                    rev = hash_u64_mix(rev, pack_col(inh->color) | (uint64_t(inh->font_id) << 32));
                    rev = hash_u64_mix(rev, (uint64_t(fsb) << 32) | uint64_t(lhb));
                    rev = hash_u64_mix(rev, uint64_t(lsb) |
                        (uint64_t(inh->has_color) << 32) | (uint64_t(inh->has_font_size) << 33) |
                        (uint64_t(inh->has_font_id) << 34) | (uint64_t(inh->has_line_height) << 35) |
                        (uint64_t(inh->has_letter_spacing) << 36));
                }
                const uint32_t cache_id = etch_id_index(id, 0xC4C3u);
                if (etch_begin_cached_layout(cache_id, rev)) {
                    ext(s)->in_cached_layout = true;
                    for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                        inlay_ui_draw_node(s, at, id, theme, events);
                    }
                    ext(s)->in_cached_layout = false;
                    etch_end_cached_subtree();
                }
            } else {
                const bool global_rtl = (etch_active_layout_direction(s->etch) == ETCH_LAYOUT_RTL);
                const bool local_row_reverse = (box.axis == ETCH_AXIS_ROW) && (ext(s)->draw_is_rtl != global_rtl);
                if (local_row_reverse && n.first_child != INLAY_UI_NONE) {
                    uint32_t stack_ch[64];
                    uint32_t cnt = 0u;
                    for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) ++cnt;
                    uint32_t* ch_list = stack_ch;
                    if (cnt > 64u) {
                        ch_list = static_cast<uint32_t*>(
                            etch_frame_arena_alloc(s->etch, size_t(cnt) * sizeof(uint32_t), alignof(uint32_t)));
                    }
                    if (ch_list) {
                        uint32_t ci = 0u;
                        for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                            ch_list[ci++] = at;
                        }
                        for (uint32_t ri = ci; ri > 0u; --ri) {
                            inlay_ui_draw_node(s, ch_list[ri - 1u], id, theme, events);
                        }
                    } else {
                        for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                            inlay_ui_draw_node(s, at, id, theme, events);
                        }
                    }
                } else {
                    for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                        inlay_ui_draw_node(s, at, id, theme, events);
                    }
                }
            }
            s->draw_parent_col = prev_col;
        }
        if (open_sel_group) {
            if (ext(s)->selection_group_depth > 0u) --ext(s)->selection_group_depth;
            etch_end_selection_group();
        }
        if (track_safe_top && ext(s)->safe_area_top_depth > 0u) --ext(s)->safe_area_top_depth;
        if (trap_popover) etch_end_focus_scope();
        etch_end_box();
        const uint8_t descendants_consumed = ext(s)->child_consumed_mask;
        const uint8_t descendants_bubbled = ext(s)->child_bubbled_mask;
        ext(s)->child_consumed_mask = static_cast<uint8_t>(parent_consumed_before | descendants_consumed);
        ext(s)->child_bubbled_mask = (n.kind == INLAY_UI_POPOVER)
            ? parent_bubbled_before
            : static_cast<uint8_t>(parent_bubbled_before | descendants_bubbled);

        if (n.kind == INLAY_UI_FORM) {
            ext(s)->active_form = prev_form;
            FormStateEntry* form_state = nullptr;
            if (form_state_idx < ext(s)->form_state_count && ext(s)->form_states[form_state_idx].element_id == id) {
                form_state = &ext(s)->form_states[form_state_idx];
            } else {
                for (uint32_t fi = 0u; fi < ext(s)->form_state_count; ++fi) {
                    if (ext(s)->form_states[fi].element_id == id) { form_state = &ext(s)->form_states[fi]; break; }
                }
            }
            if (form_ctx.submit_requested) {
                const ActiveFormField* fields = (form_ctx.field_count > 0u && ext(s)->form_field_pool)
                    ? (ext(s)->form_field_pool + form_ctx.field_offset)
                    : nullptr;
                const uint32_t fcnt = fields ? form_ctx.field_count : 0u;
                bool all_valid = true;
                uint32_t est_bytes = 16u;
                uint32_t invalid_bytes = 16u;
                for (uint32_t fi = 0u; fi < fcnt; ++fi) {
                    est_bytes += (fields[fi].name.length + fields[fi].value.length) * 6u + 8u;
                    if (!fields[fi].valid) {
                        all_valid = false;
                        invalid_bytes += fields[fi].name.length * 6u + 4u;
                    }
                }
                if (all_valid) {
                    if (form_state) form_state->show_errors = false;
                    if (has_event(st.action, st.handler)) {
                        auto jw = arena_json_begin(s->etch, est_bytes);
                        arena_json_raw(jw, "{", 1u);
                        for (uint32_t fi = 0u; fi < fcnt; ++fi) {
                            if (fi > 0u) arena_json_raw(jw, ",", 1u);
                            arena_json_quoted(jw, fields[fi].name);
                            arena_json_raw(jw, ":", 1u);
                            if (fields[fi].is_raw_json) {
                                arena_json_raw(jw, fields[fi].value.chars, fields[fi].value.length);
                            } else {
                                arena_json_quoted(jw, fields[fi].value);
                            }
                        }
                        arena_json_raw(jw, "}", 1u);
                        const EtchStr payload = arena_json_finish(jw);
                        if (payload.length > 0u) {
                            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, payload, true);
                        }
                    }
                } else {
                    if (form_state) form_state->show_errors = true;
                    etch_request_redraw(s->etch);
                    uint32_t first_invalid_id = 0u;
                    EtchStr first_invalid_name = {};
                    EtchStr first_invalid_err = {};
                    uint32_t invalid_count = 0u;
                    for (uint32_t fi = 0u; fi < fcnt; ++fi) {
                        if (!fields[fi].valid) {
                            if (first_invalid_id == 0u) {
                                first_invalid_id = fields[fi].element_id;
                                first_invalid_name = fields[fi].name;
                                first_invalid_err = fields[fi].error;
                            }
                            ++invalid_count;
                            EtchA11yOverrideDesc inv_ov = {};
                            inv_ov.element_id = fields[fi].element_id;
                            inv_ov.add_states = uint32_t(ETCH_A11Y_STATE_INVALID);
                            etch_set_a11y_override(&inv_ov);
                        }
                    }
                    if (first_invalid_id != 0u) {
                        etch_request_focus(first_invalid_id);
                        char ann_buf[256] = {};
                        int ann_len = 0;
                        const EtchStr vfail = inlay_ui_surface_str(s, InlayUiStrFormValidationFailed,
                                                                   ETCH_STR_LIT("Form validation failed"));
                        if (first_invalid_err.length > 0u) {
                            ann_len = std::snprintf(
                                ann_buf, sizeof(ann_buf), "%.*s (%u): %.*s: %.*s",
                                int(vfail.length), vfail.chars ? vfail.chars : "",
                                invalid_count,
                                int(first_invalid_name.length),
                                first_invalid_name.chars ? first_invalid_name.chars : "",
                                int(first_invalid_err.length),
                                first_invalid_err.chars ? first_invalid_err.chars : "");
                        } else {
                            ann_len = std::snprintf(
                                ann_buf, sizeof(ann_buf), "%.*s (%u): %.*s",
                                int(vfail.length), vfail.chars ? vfail.chars : "",
                                invalid_count,
                                int(first_invalid_name.length),
                                first_invalid_name.chars ? first_invalid_name.chars : "");
                        }
                        if (ann_len > 0) {
                            const uint32_t clamped = ann_len < int(sizeof(ann_buf))
                                ? static_cast<uint32_t>(ann_len)
                                : static_cast<uint32_t>(sizeof(ann_buf) - 1u);
                            etch_a11y_announce({ann_buf, clamped, false}, ETCH_A11Y_LIVE_ASSERTIVE, s->etch, nullptr);
                        }
                    }
                    if (extra && has_event(extra->field_error, extra->invalid_handler)) {
                        auto jw = arena_json_begin(s->etch, invalid_bytes);
                        arena_json_raw(jw, "[", 1u);
                        bool first_inv = true;
                        for (uint32_t fi = 0u; fi < fcnt; ++fi) {
                            if (fields[fi].valid) continue;
                            if (!first_inv) arena_json_raw(jw, ",", 1u);
                            arena_json_quoted(jw, fields[fi].name);
                            first_inv = false;
                        }
                        arena_json_raw(jw, "]", 1u);
                        const EtchStr payload = arena_json_finish(jw);
                        if (payload.length > 0u) {
                            inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->field_error),
                                                 extra->invalid_handler, payload, false);
                        }
                    }
                }
            }
            ext(s)->form_field_pool_used = form_ctx.field_offset;
        } else if (n.kind == INLAY_UI_POPOVER) {
            if (!pres.exiting && etch_back_button_pressed(s->etch) && has_event(st.action, st.handler)) {
                inlay_ui_set_overlay_back(events, inlay_ui_slice(s, st.action), st.handler, box.z_index);
            }
            if (!pres.exiting && (descendants_consumed & ConsumeEscape) == 0u && has_event(st.action, st.handler) &&
                !etch_back_button_pressed(s->etch) && etch_should_close_popover(id, box.attach_to == ETCH_ATTACH_ROOT ? 0u : parent)) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, ETCH_STR_LIT("false"));
                ext(s)->child_consumed_mask |= ConsumeEscape;
            }
        } else {
            dispatch_box_interaction(s, st, cold, extra, id, events, descendants_consumed, descendants_bubbled);
        }
    } else if (n.kind == INLAY_UI_SPACER) {
        auto box = etch_box_desc_default();
        box.id = id;
        box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        if (st.flags2 & Nf2HasSpacerSize) {
            box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fixed(st.value));
            box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(st.value));
        } else if ((st.flags2 & (Nf2WExplicit | Nf2HExplicit)) != 0u) {
            box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fit(0.f, 0.f));
            box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fit(0.f, 0.f));
        } else {
            box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
            box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(0.f, 0.f));
        }
        if (st.flags & NfHasFlexGrow) box.flex_grow = st.flex_grow;
        if (st.flags & NfHasFlexShrink) box.flex_shrink = st.flex_shrink;
        if (cold) {
            if (cold->cflags & CfHasMargin) box.margin = cold->margin;
            inlay_ui_apply_mobile_insets(s, cold->cflags3, box.padding, box.margin);
        }
        etch_box(&box);
    } else if (n.kind == INLAY_UI_BUTTON) {
        const bool single_plain_child =
            n.text.length == 0u && n.first_child != INLAY_UI_NONE &&
            s->tree.nodes[n.first_child].next_sibling == INLAY_UI_NONE &&
            is_plain_text_child(s, n.first_child);
        const bool has_custom_children = n.first_child != INLAY_UI_NONE && !single_plain_child;
        const EtchStr raw_label = n.text.length > 0u ? n.text
                                : single_plain_child ? s->tree.nodes[n.first_child].text
                                                     : find_subtree_label(s, n.first_child);
        const EtchStr label = inlay_ui_frame_text(s, raw_label);

        const float border_w = (st.flags & NfHasBorderWidth) ? std::fmax(0.f, st.border_width) : 0.f;
        const bool sides = cold && (cold->cflags & CfHasBorderSides) && has_border_sides(cold->border_sides);
        const uint16_t btn_icon_id = inlay_ui_resolve_icon_id(s, st, cold);
        const bool cold_rich = cold && (
            (cold->cflags & (CfHasElevation | CfInsetShadowBool | CfHasContinuousCorners |
                             CfHasTopRimAlpha | CfHasHoverScale | CfHasPressScale |
                             CfHasHoverOpacity | CfHasTransition | CfHasBlendMode |
                             CfHasMargin | CfHasCursor)) != 0u ||
            (cold->cflags2 & (Cf2HasInsets | Cf2HasHeroId |
                              Cf2HasGroupHover | Cf2HasGroupActive | Cf2HasFocusWithin)) != 0u ||
            (cold->cflags3 & Cf3MobileLayout) != 0u ||
            ((cold->cflags3 & Cf3HasPositionMode) != 0u && cold->position_mode != uint8_t(ETCH_POSITION_FLOW)) ||
            cold->shadow_count > 0u || cold->gradient_idx != INLAY_UI_NONE ||
            cold->backdrop_blur > 0.f || cold->hover_bg.set || cold->hover_border_color.set ||
            cold->hover_text_color.set || cold->press_bg.set || cold->press_border_color.set ||
            cold->focus_border_color.set || (cold->cflags & CfHasOpenType) != 0u);
        const bool extra_rich = extra && (has_event(extra->dbl_action, extra->dbl_handler) ||
                                          has_event(extra->rclick_action, extra->rclick_handler) ||
                                          has_event(extra->long_press_action, extra->long_press_handler));
        const bool rich_box_btn =
            has_custom_children || border_w > 0.f || sides || cold_rich || extra_rich ||
            st.border_color.set || (st.flags & (NfHasFlexGrow | NfHasAlignSelf)) != 0u;

        if (rich_box_btn) {
            const auto variant = static_cast<EtchButtonVariant>(st.button_variant);
            EtchColor var_bg = theme.surface_control;
            EtchColor var_fg = theme.text_primary;
            EtchColor var_border = theme.border_control.a != 0u ? theme.border_control : theme.border_subtle;
            if (variant == ETCH_BUTTON_PRIMARY) {
                var_bg = theme.accent_primary.a != 0u ? theme.accent_primary : theme.accent;
                var_fg = theme.on_primary;
                var_border = etch_rgba8(255u, 255u, 255u, 28u);
            } else if (variant == ETCH_BUTTON_DANGER) {
                var_bg = theme.danger;
                var_fg = theme.on_error.a != 0u ? theme.on_error : theme.on_primary;
                var_border = etch_rgba8(255u, 255u, 255u, 28u);
            } else if (variant == ETCH_BUTTON_GHOST) {
                var_bg = etch_rgba8(0u, 0u, 0u, 0u);
                var_fg = theme.text_primary;
                var_border = etch_rgba8(0u, 0u, 0u, 0u);
            }
            const bool surface_btn = !disabled && variant != ETCH_BUTTON_GHOST;
            auto box = etch_box_desc_default();
            box.height = etch_sizing_fixed(32.f);
            box.padding = etch_padding_xy(14.f, 0.f);
            box.gap = 8.f;
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.background = disabled ? theme.surface_disabled : var_bg;
            box.border_color = disabled ? etch_rgba8(0u, 0u, 0u, 0u) : var_border;
            if (surface_btn && !sides && (st.flags & NfHasBorderWidth) == 0u) box.border_width = 1.f;
            box.radius = etch_corners_all(theme.radius_control_px);
            box.focusable = !disabled;
            if (!disabled && !(cold && cold->hover_bg.set)) {
                const ColorRef eff_bg = inlay_ui_eff_bg(st, cold, inlay_is_dark_theme(theme));
                const EtchColor base_bg = eff_bg.set ? inlay_ui_resolve_color(eff_bg, theme, var_bg) : var_bg;
                const EtchColor tint = (variant == ETCH_BUTTON_PRIMARY || variant == ETCH_BUTTON_DANGER)
                                           ? var_fg
                                           : theme.text_primary;
                box.hover_background = etch_color_blend_over(base_bg, {tint.r, tint.g, tint.b, 26u});
            }
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (use_default_touch_height(s, st)) box.height = min_touch_size(box.height, 44.f);
            if (disabled) {
                box.background = theme.surface_disabled;
                box.border_color = etch_rgba8(0u, 0u, 0u, 0u);
                box.hover_background = {};
                box.hover_border_color = {};
                box.hover_scale = 1.0f;
                box.press_scale = 1.0f;
                box.gradient.kind = ETCH_GRADIENT_NONE;
                box.focusable = false;
            }
            etch_begin_box(&box);
            EtchA11yOverrideDesc ov = {};
            ov.element_id = id;
            ov.role = ETCH_A11Y_BUTTON;
            ov.label = label;
            ov.add_states = disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u;
            ov.actions_mask = disabled ? 0u : 3u;
            ov.has_role = true;
            ov.has_label = true;
            ov.has_actions_mask = true;
            etch_set_a11y_override(&ov);

            const EtchColor btn_fg = disabled
                ? theme.text_disabled
                : resolve_live_text_color(s, st, cold, id, theme, var_fg);
            const float btn_font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;
            const uint16_t btn_font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
            const uint32_t btn_ot = (cold && (cold->cflags & CfHasOpenType)) ? cold->opentype_flags : 0u;

            const uint8_t btn_parent_consumed = ext(s)->child_consumed_mask;
            const uint8_t btn_parent_bubbled = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = 0u;
            ext(s)->child_bubbled_mask = 0u;
            if (btn_icon_id != ETCH_INVALID_ICON) {
                auto ic = etch_icon_desc_default();
                ic.icon_id = btn_icon_id;
                ic.size_px = std::fmax(12.f, std::fmin(20.f, btn_font_px + 1.f));
                ic.color = btn_fg;
                etch_icon(&ic);
            }
            if (has_custom_children) {
                bool pushed_btn_inh = false;
                if (ext(s)->text_inherit_depth < kMaxTextInherit) {
                    InheritedTextStyle binh = ext(s)->text_inherit_depth > 0u
                        ? ext(s)->text_inherit_stack[ext(s)->text_inherit_depth - 1u]
                        : InheritedTextStyle{};
                    binh.has_color = true;
                    binh.color = btn_fg;
                    binh.has_font_size = true;
                    binh.font_size = btn_font_px;
                    binh.has_font_id = true;
                    binh.font_id = btn_font_id;
                    ext(s)->text_inherit_stack[ext(s)->text_inherit_depth++] = binh;
                    pushed_btn_inh = true;
                }
                if (n.text.length > 0u) {
                    auto td = etch_text_desc_default();
                    td.font_size_px = btn_font_px;
                    td.font_id = btn_font_id;
                    td.color = btn_fg;
                    td.wrap = false;
                    td.opentype_flags = btn_ot;
                    etch_text(inlay_ui_frame_text(s, n.text), &td);
                }
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    if (is_plain_text_child(s, at)) {
                        auto td = etch_text_desc_default();
                        td.font_size_px = btn_font_px;
                        td.font_id = btn_font_id;
                        td.color = btn_fg;
                        td.wrap = false;
                        td.opentype_flags = btn_ot;
                        etch_text(inlay_ui_frame_text(s, s->tree.nodes[at].text), &td);
                    } else {
                        inlay_ui_draw_node(s, at, id, theme, events);
                    }
                }
                s->draw_parent_col = prev_col;
                if (pushed_btn_inh) --ext(s)->text_inherit_depth;
            } else if (label.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = btn_font_px;
                td.font_id = btn_font_id;
                td.color = btn_fg;
                td.wrap = false;
                td.opentype_flags = btn_ot;
                etch_text(label, &td);
            }
            etch_end_box();
            const uint8_t btn_desc_consumed = ext(s)->child_consumed_mask;
            const uint8_t btn_desc_bubbled = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = static_cast<uint8_t>(btn_parent_consumed | btn_desc_consumed);
            ext(s)->child_bubbled_mask = btn_parent_bubbled;
            if (!disabled) {
                if (etch_hovered(id)) {
                    etch_set_cursor((cold && (cold->cflags & CfHasCursor)) ? cold->cursor : ETCH_CURSOR_HAND);
                }
                const bool activated = (btn_desc_consumed & ConsumeClick) == 0u &&
                                       (is_activated(id) || (btn_desc_bubbled & ConsumeClick) != 0u);
                if (activated) {
                    ext(s)->child_consumed_mask |= ConsumeClick;
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                         ETCH_STR_LIT("null"), true);
                    if (extra && (extra->flags & CefButtonSubmit) != 0u && ext(s)->active_form) {
                        ext(s)->active_form->submit_requested = true;
                    }
                }
                if ((btn_desc_consumed & ConsumeDblClick) == 0u && extra &&
                    has_event(extra->dbl_action, extra->dbl_handler) &&
                    (etch_double_clicked(id) || (btn_desc_bubbled & ConsumeDblClick) != 0u)) {
                    ext(s)->child_consumed_mask |= ConsumeDblClick;
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->dbl_action),
                                         extra->dbl_handler, ETCH_STR_LIT("null"), true);
                }
                if ((btn_desc_consumed & ConsumeRClick) == 0u && extra &&
                    has_event(extra->rclick_action, extra->rclick_handler) &&
                    (etch_right_clicked(id) || (btn_desc_bubbled & ConsumeRClick) != 0u)) {
                    ext(s)->child_consumed_mask |= ConsumeRClick;
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->rclick_action),
                                         extra->rclick_handler, ETCH_STR_LIT("null"), true);
                }
                dispatch_hover_focus(s, cold, id, events);
            }
        } else {
            auto button = etch_button_desc_default();
            button.id = id;
            button.label = label;
            if (btn_icon_id != ETCH_INVALID_ICON) button.icon_id = btn_icon_id;
            button.variant = static_cast<EtchButtonVariant>(st.button_variant);
            button.disabled = disabled;
            if (has_sizing_override(s, st, cold, false)) {
                button.width = inlay_ui_resolve_sizing(s, st, cold, false, button.width);
            }
            if (has_sizing_override(s, st, cold, true)) {
                button.height = inlay_ui_resolve_sizing(s, st, cold, true, button.height);
            }
            if (use_default_touch_height(s, st)) button.height = min_touch_size(button.height, 44.f);
            if (st.flags & NfHasPadding) button.padding = st.padding;
            if ((st.flags & NfHasSize) && st.font_size > 0.f) button.font_size_px = st.font_size;
            if (st.flags & NfHasFontId) button.font_id = st.font_id;
            if (st.flags & NfRadiusSet) {
                button.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_control_px);
            }
            if (st.flags & NfHasAlignX) button.align_x = static_cast<EtchAlignX>(st.align_x);
            const bool btn_dark = inlay_is_dark_theme(theme);
            const ColorRef btn_bg = inlay_ui_eff_bg(st, cold, btn_dark);
            const ColorRef btn_fg = inlay_ui_eff_text(st, cold, btn_dark);
            const bool custom_theme = btn_bg.set || btn_fg.set;
            if (custom_theme) {
                EtchTheme btn_theme = theme;
                if (btn_bg.set) {
                    if (button.variant == ETCH_BUTTON_PRIMARY) {
                        const EtchColor c = inlay_ui_resolve_color(btn_bg, theme, theme.accent_primary);
                        btn_theme.accent_primary = c;
                        btn_theme.accent = c;
                    } else if (button.variant == ETCH_BUTTON_DANGER) {
                        btn_theme.danger = inlay_ui_resolve_color(btn_bg, theme, theme.danger);
                    } else {
                        btn_theme.surface_control = inlay_ui_resolve_color(btn_bg, theme, theme.surface_control);
                    }
                }
                if (btn_fg.set) {
                    if (button.variant == ETCH_BUTTON_PRIMARY) {
                        btn_theme.on_primary = inlay_ui_resolve_color(btn_fg, theme, theme.on_primary);
                    } else if (button.variant == ETCH_BUTTON_DANGER) {
                        const EtchColor c = inlay_ui_resolve_color(btn_fg, theme, theme.on_error);
                        btn_theme.on_error = c;
                        btn_theme.on_primary = c;
                    } else {
                        btn_theme.text_primary = inlay_ui_resolve_color(btn_fg, theme, theme.text_primary);
                    }
                }
                etch_push_theme(&btn_theme);
            }
            const bool pressed = etch_button(&button);
            if (custom_theme) etch_pop_theme();
            if (pressed) {
                ext(s)->child_consumed_mask |= ConsumeClick;
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                     ETCH_STR_LIT("null"), true);
                if (extra && (extra->flags & CefButtonSubmit) != 0u && ext(s)->active_form) {
                    ext(s)->active_form->submit_requested = true;
                }
            } else if (!disabled && extra && (extra->flags & CefStopPropagation) != 0u && etch_clicked(id)) {
                ext(s)->child_consumed_mask |= ConsumeClick;
            }
            if (!disabled) {
                dispatch_hover_focus(s, cold, id, events);
            }
        }
    } else if (n.kind == INLAY_UI_CODE_EDITOR) {
        const uint32_t i = inlay_ui_content_index(s, n.kind, n.text);
        if (i < s->content_count) {
            auto editor = etch_code_editor_desc_default();
            editor.id = id;
            editor.buffer = static_cast<EtchTextBuffer*>(s->content[i].resource);
            editor.width = inlay_ui_resolve_sizing(s, st, cold, false, editor.width);
            editor.height = inlay_ui_resolve_sizing(s, st, cold, true, editor.height);
            if ((st.flags & NfHasSize) && st.font_size > 0.f) {
                editor.font_size_px = std::fmin(96.f, std::fmax(6.f, st.font_size));
            }
            if (st.flags & NfHasFontId) editor.font_id = st.font_id;
            if (st.flags & NfHasPadding) editor.padding = st.padding;
            const ColorRef eff_bg = inlay_ui_eff_bg(st, cold, dark);
            const ColorRef eff_fg = inlay_ui_eff_text(st, cold, dark);
            const ColorRef eff_bd = inlay_ui_eff_border(st, cold, dark);
            if (eff_bg.set) editor.background = inlay_ui_resolve_color(eff_bg, theme, editor.background);
            if (eff_fg.set) editor.text_color = inlay_ui_resolve_color(eff_fg, theme, editor.text_color);
            if (eff_bd.set) editor.border_color = inlay_ui_resolve_color(eff_bd, theme, editor.border_color);
            if (cold && cold->focus_border_color.set) {
                editor.focus_border_color = inlay_ui_resolve_color(cold->focus_border_color, theme, editor.focus_border_color);
            }
            if (st.flags & NfHasBorderWidth) editor.border_width = std::fmax(0.f, st.border_width);
            if (st.flags & NfRadiusSet) editor.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_input_px);
            editor.read_only = extra && (extra->flags & CefInputReadOnly);
            editor.word_wrap = extra && (extra->flags & CefInputWordWrap);

            const CodeEditorRichSpec* espec = (st.ext_idx != INLAY_UI_NONE && st.ext_idx < s->tree.editor_rich_spec_count)
                ? &s->tree.editor_rich_specs[st.ext_idx] : nullptr;
            EditorScrollSlot* es = find_or_add_editor_slot(s, id);
            const uint32_t es_idx = es ? static_cast<uint32_t>(es - s->editor_scroll_states) : INLAY_UI_NONE;

            // Change-tracked inline completion sync (avoids clobbering accept/dismiss & zero idle redraws).
            const EtchStr ghost_str = (extra && (extra->flags & CefEditorHasGhost) != 0u)
                ? inlay_ui_slice(s, extra->field_name) : EtchStr{};
            const uint64_t ghost_hash = ghost_str.length > 0u
                ? inlay_fnv1a_64(ghost_str.chars, ghost_str.length) : 0u;
            if (es) {
                if (ghost_str.length > 0u) {
                    if (!es->had_ghost || es->last_ghost_hash != ghost_hash || es->last_ghost_len != ghost_str.length) {
                        etch_code_editor_set_inline_completion(id, inlay_ui_frame_text(s, ghost_str));
                        es->had_ghost = true;
                        es->last_ghost_hash = ghost_hash;
                        es->last_ghost_len = ghost_str.length;
                    }
                } else if (es->had_ghost) {
                    etch_code_editor_set_inline_completion(id, {});
                    es->had_ghost = false;
                    es->last_ghost_hash = 0u;
                    es->last_ghost_len = 0u;
                }
            } else if (ghost_str.length > 0u) {
                etch_code_editor_set_inline_completion(id, inlay_ui_frame_text(s, ghost_str));
            }

            // Change-tracked search highlights sync (with searchCaseSensitive support).
            const EtchStr search_str = (extra && (extra->flags & CefEditorHasSearch) != 0u)
                ? inlay_ui_slice(s, extra->field_error) : EtchStr{};
            const bool search_cs = espec && espec->search_case_sensitive;
            const uint64_t search_hash = search_str.length > 0u
                ? inlay_fnv1a_64(search_str.chars, search_str.length) : 0u;
            if (es) {
                if (search_str.length > 0u) {
                    if (!es->had_search || es->last_search_hash != search_hash ||
                        es->last_search_len != search_str.length || es->last_search_case != search_cs) {
                        etch_code_editor_set_search_highlights(id, inlay_ui_frame_text(s, search_str), search_cs);
                        es->had_search = true;
                        es->last_search_hash = search_hash;
                        es->last_search_len = search_str.length;
                        es->last_search_case = search_cs;
                    }
                } else if (es->had_search) {
                    etch_code_editor_set_search_highlights(id, {}, false);
                    es->had_search = false;
                    es->last_search_hash = 0u;
                    es->last_search_len = 0u;
                    es->last_search_case = false;
                }
            } else if (search_str.length > 0u) {
                etch_code_editor_set_search_highlights(id, inlay_ui_frame_text(s, search_str), search_cs);
            }

            struct DecoCtx { InlaySurface* s; const CodeEditorRichSpec* spec; EtchTheme theme; };
            if (s->code_tok_fn) {
                editor.tokenizer = s->code_tok_fn;
                editor.tokenizer_user_data = s->code_tok_user_data;
            }
            if (espec) {
                editor.auto_height = espec->auto_height;
                editor.show_overview_ruler = espec->show_overview_ruler;
                editor.show_minimap = espec->show_minimap;
                if (espec->has_show_line_numbers) editor.show_line_numbers = espec->show_line_numbers;
                if (espec->language.len > 0u) editor.language = inlay_ui_frame_text(s, inlay_ui_slice(s, espec->language));
                if (espec->has_highlight_brackets) editor.highlight_matching_brackets = espec->highlight_brackets;
                if (espec->has_indent_guides) editor.show_indent_guides = espec->indent_guides;
                if (espec->has_diag_tooltips) editor.show_diagnostic_tooltips = espec->diag_tooltips;
                if (espec->gutter_tag_width > 0.f) editor.gutter_tag_width_px = espec->gutter_tag_width;
                if (espec->sticky_header.len > 0u) {
                    editor.show_sticky_header = true;
                    editor.sticky_header_text = inlay_ui_frame_text(s, inlay_ui_slice(s, espec->sticky_header));
                }
                if (espec->deco_cnt > 0u) {
                    auto* dctx = static_cast<DecoCtx*>(etch_frame_arena_alloc(s->etch, sizeof(DecoCtx), alignof(DecoCtx)));
                    if (dctx) {
                        *dctx = {s, espec, theme};
                        editor.line_decorator = [](uint32_t line_idx, EtchCodeLineDecoration* out_dec, void* user) -> bool {
                            const auto* dc = static_cast<const DecoCtx*>(user);
                            const auto* sp = dc->spec;
                            for (uint32_t k = 0u; k < sp->deco_cnt; ++k) {
                                const auto& d = dc->s->tree.editor_line_decos[sp->deco_off + k];
                                if (d.line != line_idx) continue;
                                if (d.row_bg.set) out_dec->row_bg = inlay_ui_resolve_color(d.row_bg, dc->theme, EtchColor{});
                                if (d.gutter_bar.set) out_dec->gutter_bar_color = inlay_ui_resolve_color(d.gutter_bar, dc->theme, EtchColor{});
                                if (d.gutter_tag.len > 0u) out_dec->gutter_tag = inlay_ui_frame_text(dc->s, inlay_ui_slice(dc->s, d.gutter_tag));
                                if (d.gutter_tag_color.set) out_dec->gutter_tag_color = inlay_ui_resolve_color(d.gutter_tag_color, dc->theme, dc->theme.text_muted);
                                return true;
                            }
                            return false;
                        };
                        editor.line_decorator_user_data = dctx;
                    }
                }
                if (espec->hl_cnt > 0u && espec->hl_off + espec->hl_cnt <= s->tree.editor_inline_hl_count) {
                    auto* arr = static_cast<EtchCodeInlineHighlight*>(etch_frame_arena_alloc(
                        s->etch, size_t(espec->hl_cnt) * sizeof(EtchCodeInlineHighlight), alignof(EtchCodeInlineHighlight)));
                    if (arr) {
                        for (uint32_t k = 0u; k < espec->hl_cnt; ++k) {
                            const auto& h = s->tree.editor_inline_hls[espec->hl_off + k];
                            arr[k] = {
                                h.line, h.start_col, h.end_col,
                                h.bg.set ? inlay_ui_resolve_color(h.bg, theme, EtchColor{}) : EtchColor{},
                                h.border_color.set ? inlay_ui_resolve_color(h.border_color, theme, EtchColor{}) : EtchColor{},
                                h.radius
                            };
                        }
                        etch_code_editor_set_inline_highlights(id, arr, espec->hl_cnt);
                    }
                }
                if (espec->marker_cnt > 0u && espec->marker_off + espec->marker_cnt <= s->tree.editor_marker_count) {
                    auto* arr = static_cast<EtchCodeOverviewMarker*>(etch_frame_arena_alloc(
                        s->etch, size_t(espec->marker_cnt) * sizeof(EtchCodeOverviewMarker), alignof(EtchCodeOverviewMarker)));
                    if (arr) {
                        for (uint32_t k = 0u; k < espec->marker_cnt; ++k) {
                            const auto& m = s->tree.editor_markers[espec->marker_off + k];
                            arr[k] = {
                                m.line,
                                m.color.set ? inlay_ui_resolve_color(m.color, theme, theme.accent) : theme.accent,
                                m.lane
                            };
                        }
                        etch_code_editor_set_overview_markers(id, arr, espec->marker_cnt);
                    }
                }
                if (espec->vz_cnt > 0u && espec->vz_off + espec->vz_cnt <= s->tree.editor_view_zone_count) {
                    auto* arr = static_cast<EtchCodeViewZone*>(etch_frame_arena_alloc(
                        s->etch, size_t(espec->vz_cnt) * sizeof(EtchCodeViewZone), alignof(EtchCodeViewZone)));
                    if (arr) {
                        for (uint32_t k = 0u; k < espec->vz_cnt; ++k) {
                            const auto& z = s->tree.editor_view_zones[espec->vz_off + k];
                            arr[k] = {
                                z.id, z.after_line, z.height, z.above_line,
                                z.fill_color.set ? inlay_ui_resolve_color(z.fill_color, theme, EtchColor{}) : EtchColor{}
                            };
                        }
                        etch_code_editor_set_view_zones(id, arr, espec->vz_cnt);
                    }
                }
                if (es && (espec->has_scroll_x || espec->has_scroll_y)) {
                    const bool px_chg = espec->has_scroll_x && (!es->had_prop_x || std::fabs(es->applied_prop_x - espec->scroll_x) > 0.5f);
                    const bool py_chg = espec->has_scroll_y && (!es->had_prop_y || std::fabs(es->applied_prop_y - espec->scroll_y) > 0.5f);
                    if (px_chg || py_chg) {
                        EtchVec2 cur_off = etch_scroll_offset(id);
                        if (px_chg) { cur_off.x = espec->scroll_x; es->applied_prop_x = espec->scroll_x; es->had_prop_x = true; }
                        if (py_chg) { cur_off.y = espec->scroll_y; es->applied_prop_y = espec->scroll_y; es->had_prop_y = true; }
                        etch_code_editor_set_scroll_offset(id, cur_off, true);
                    }
                }
            }

            // Change-tracked inlayHints sync (and clean clear when removed/emptied).
            const uint32_t hint_cnt = (espec && espec->hint_cnt > 0u && espec->hint_off + espec->hint_cnt <= s->tree.editor_hint_count)
                ? espec->hint_cnt : 0u;
            if (hint_cnt > 0u) {
                uint64_t hh = hash_u64_mix(14695981039346656037ULL, hint_cnt);
                for (uint32_t k = 0u; k < hint_cnt; ++k) {
                    const auto& h = s->tree.editor_hints[espec->hint_off + k];
                    const EtchStr ht = inlay_ui_slice(s, h.text);
                    const EtchColor c = h.color.set ? inlay_ui_resolve_color(h.color, theme, theme.text_muted) : EtchColor{};
                    const EtchColor bg = h.bg.set ? inlay_ui_resolve_color(h.bg, theme, EtchColor{}) : EtchColor{};
                    const EtchColor bd = h.border_color.set ? inlay_ui_resolve_color(h.border_color, theme, EtchColor{}) : EtchColor{};
                    hh = hash_u64_mix(hh, (uint64_t(h.line) << 32) | uint64_t(h.col));
                    hh = hash_u64_mix(hh, ht.length ? inlay_fnv1a_64(ht.chars, ht.length) : 0u);
                    hh = hash_u64_mix(hh, (uint64_t(etch_color_pack_rgba8(c)) << 32) | uint64_t(etch_color_pack_rgba8(bg)));
                    hh = hash_u64_mix(hh, uint64_t(etch_color_pack_rgba8(bd)));
                }
                if (!es || !es->had_hints || es->last_hints_hash != hh) {
                    auto* arr = static_cast<EtchCodeInlayHint*>(etch_frame_arena_alloc(
                        s->etch, size_t(hint_cnt) * sizeof(EtchCodeInlayHint), alignof(EtchCodeInlayHint)));
                    if (arr) {
                        for (uint32_t k = 0u; k < hint_cnt; ++k) {
                            const auto& h = s->tree.editor_hints[espec->hint_off + k];
                            arr[k] = {
                                h.line, h.col, inlay_ui_frame_text(s, inlay_ui_slice(s, h.text)),
                                h.color.set ? inlay_ui_resolve_color(h.color, theme, theme.text_muted) : EtchColor{},
                                h.bg.set ? inlay_ui_resolve_color(h.bg, theme, EtchColor{}) : EtchColor{},
                                h.border_color.set ? inlay_ui_resolve_color(h.border_color, theme, EtchColor{}) : EtchColor{},
                                h.radius
                            };
                        }
                        etch_code_editor_set_inlay_hints(id, arr, hint_cnt);
                        if (es) { es->had_hints = true; es->last_hints_hash = hh; }
                    }
                }
            } else if (es && es->had_hints) {
                etch_code_editor_clear_inlay_hints(id);
                es->had_hints = false;
                es->last_hints_hash = 0u;
            }

            // Change-tracked folds sync (unfolds removed ranges cleanly without redundant idle work).
            const uint32_t fold_cnt = (espec && espec->fold_cnt > 0u && espec->fold_off + espec->fold_cnt <= s->tree.editor_fold_count)
                ? espec->fold_cnt : 0u;
            if (fold_cnt > 0u) {
                uint64_t fh = hash_u64_mix(14695981039346656037ULL, fold_cnt);
                for (uint32_t k = 0u; k < fold_cnt; ++k) {
                    const auto& f = s->tree.editor_folds[espec->fold_off + k];
                    fh = hash_u64_mix(fh, (uint64_t(f.start) << 32) | uint64_t(f.end));
                    fh = hash_u64_mix(fh, f.collapsed ? 1u : 0u);
                }
                if (!es || !es->had_folds || es->last_folds_hash != fh) {
                    if (es) {
                        for (uint32_t oi = 0u; oi < es->applied_fold_count; ++oi) {
                            const auto& old_f = es->applied_folds[oi];
                            bool still_folded = false;
                            for (uint32_t k = 0u; k < fold_cnt; ++k) {
                                const auto& nf = s->tree.editor_folds[espec->fold_off + k];
                                if (nf.collapsed && nf.start == old_f.start && nf.end == old_f.end) {
                                    still_folded = true;
                                    break;
                                }
                            }
                            if (!still_folded) etch_code_editor_set_fold(id, old_f.start, old_f.end, false);
                        }
                        es->applied_fold_count = 0u;
                    }
                    for (uint32_t k = 0u; k < fold_cnt; ++k) {
                        const auto& f = s->tree.editor_folds[espec->fold_off + k];
                        etch_code_editor_set_fold(id, f.start, f.end, f.collapsed);
                        if (es && f.collapsed && f.end > f.start &&
                            inlay_grow_pod(es->applied_folds, es->applied_fold_cap,
                                           es->applied_fold_count + 1u, 8u, 256u)) {
                            es->applied_folds[es->applied_fold_count++] = {f.start, f.end};
                        }
                    }
                    if (es) { es->had_folds = true; es->last_folds_hash = fh; }
                }
            } else if (es && es->had_folds) {
                for (uint32_t oi = 0u; oi < es->applied_fold_count; ++oi) {
                    etch_code_editor_set_fold(id, es->applied_folds[oi].start, es->applied_folds[oi].end, false);
                }
                es->applied_fold_count = 0u;
                es->had_folds = false;
                es->last_folds_hash = 0u;
            }

            const auto edit = etch_code_editor(&editor);
            // Render declarative <ViewZone zoneId={...}> children inside editor view zones
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (s->tree.nodes[at].kind != INLAY_UI_VIEW_ZONE) continue;
                const uint32_t zid = static_cast<uint32_t>(s->tree.styles[at].int_value);
                if (zid != 0u && etch_code_editor_begin_view_zone(id, zid)) {
                    const bool prev_col = s->draw_parent_col;
                    s->draw_parent_col = true;
                    for (uint32_t ch = s->tree.nodes[at].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                        inlay_ui_draw_node(s, ch, id, theme, events);
                    }
                    s->draw_parent_col = prev_col;
                    etch_code_editor_end_view_zone();
                }
            }
            es = nullptr;
            if (es_idx < s->editor_scroll_state_count && s->editor_scroll_states[es_idx].element_id == id) {
                es = &s->editor_scroll_states[es_idx];
            } else {
                for (uint32_t ei = 0u; ei < s->editor_scroll_state_count; ++ei) {
                    if (s->editor_scroll_states[ei].element_id == id) { es = &s->editor_scroll_states[ei]; break; }
                }
            }
            if (edit.changed || etch_clicked(id)) ext(s)->child_consumed_mask |= ConsumeClick;
            if (edit.changed && has_event(st.action, st.handler)) {
                char payload[128];
                const int len = std::snprintf(payload, sizeof(payload),
                    "{\"cursorByte\":%u,\"anchorByte\":%u,\"byteLength\":%u,\"lineCount\":%u}",
                    edit.cursor_byte, edit.selection_anchor_byte, etch_text_buffer_byte_length(editor.buffer), edit.total_lines);
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                     inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
            }
            if (espec && events) {
                if (etch_code_editor_completion_accepted(id) &&
                    has_event(espec->on_completion_accept_action, espec->on_completion_accept_handler)) {
                    const EtchStr payload = ghost_str.length > 0u
                        ? input_json(s->etch, ghost_str.chars, ghost_str.length)
                        : ETCH_STR_LIT("\"\"");
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_completion_accept_action),
                                         espec->on_completion_accept_handler, payload, true);
                }
                if (etch_code_editor_completion_dismissed(id) &&
                    has_event(espec->on_completion_dismiss_action, espec->on_completion_dismiss_handler)) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_completion_dismiss_action),
                                         espec->on_completion_dismiss_handler, ETCH_STR_LIT("true"), true);
                }
                if (edit.clicked_gutter_line >= 0 && has_event(espec->on_gutter_click_action, espec->on_gutter_click_handler)) {
                    char payload[48];
                    const int len = std::snprintf(payload, sizeof(payload), "{\"line\":%d}", edit.clicked_gutter_line);
                    if (len > 0) inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_gutter_click_action),
                                                      espec->on_gutter_click_handler,
                                                      inlay_ui_frame_text(s, {payload, uint32_t(len), false}), true);
                }
                if (edit.gutter_drag_start_line >= 0 && edit.gutter_drag_end_line >= 0 &&
                    has_event(espec->on_gutter_range_action, espec->on_gutter_range_handler)) {
                    char payload[96];
                    const int len = std::snprintf(payload, sizeof(payload),
                        "{\"startLine\":%d,\"endLine\":%d,\"dragging\":%s}",
                        edit.gutter_drag_start_line, edit.gutter_drag_end_line,
                        edit.gutter_dragging ? "true" : "false");
                    if (len > 0) inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_gutter_range_action),
                                                      espec->on_gutter_range_handler,
                                                      inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
                }
                if (es && has_event(espec->on_scroll_action, espec->on_scroll_handler)) {
                    const EtchVec2 so = etch_scroll_offset(id);
                    if (std::fabs(so.x - es->last_x) > 0.5f || std::fabs(so.y - es->last_y) > 0.5f) {
                        es->last_x = so.x; es->last_y = so.y;
                        char payload[64];
                        const int len = std::snprintf(payload, sizeof(payload), "{\"x\":%.2f,\"y\":%.2f}", double(so.x), double(so.y));
                        if (len > 0) inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_scroll_action),
                                                          espec->on_scroll_handler,
                                                          inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
                    }
                }
                if (es && has_event(espec->on_cursor_action, espec->on_cursor_handler)) {
                    if (!es->has_cursor_state || es->last_cursor_byte != edit.cursor_byte || es->last_anchor_byte != edit.selection_anchor_byte) {
                        const bool had_prev = es->has_cursor_state;
                        es->has_cursor_state = true;
                        es->last_cursor_byte = edit.cursor_byte;
                        es->last_anchor_byte = edit.selection_anchor_byte;
                        if (had_prev) {
                            char payload[160];
                            const int len = std::snprintf(payload, sizeof(payload),
                                "{\"cursorByte\":%u,\"anchorByte\":%u,\"line\":%u,\"col\":%u,\"cursorCount\":%u}",
                                edit.cursor_byte, edit.selection_anchor_byte,
                                edit.cursor_line, edit.cursor_col_byte, etch_code_editor_cursor_count(id));
                            if (len > 0) inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_cursor_action),
                                                              espec->on_cursor_handler,
                                                              inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
                        }
                    }
                }
            }
            dispatch_dnd_and_keys(s, cold, id, events);
        }
    } else if (n.kind == INLAY_UI_INPUT) {
        auto input = etch_text_input_desc_default();
        input.id = id;
        if (cold && cold->placeholder.len > 0u) {
            input.placeholder = inlay_ui_frame_text(s, inlay_ui_slice(s, cold->placeholder));
        }
        const bool explicit_touch = cold && (cold->cflags3 & Cf3TouchMinTarget);
        if (explicit_touch || has_sizing_override(s, st, cold, false)) {
            input.width = inlay_ui_resolve_sizing(s, st, cold, false, input.width);
        }
        if (explicit_touch || has_sizing_override(s, st, cold, true)) {
            input.height = inlay_ui_resolve_sizing(s, st, cold, true, input.height);
        }
        if (st.flags & NfHasPadding) input.padding = st.padding;
        input.font_size_px = st.font_size > 0.f ? st.font_size : 15.f;
        if (st.flags & NfHasFontId) input.font_id = st.font_id;
        const bool inp_bare = extra && (extra->flags2 & Cef2InputBare) != 0u;
        const bool inp_dark = inlay_is_dark_theme(theme);
        const ColorRef inp_bg = inlay_ui_eff_bg(st, cold, inp_dark);
        const ColorRef inp_fg = inlay_ui_eff_text(st, cold, inp_dark);
        const ColorRef inp_bd = inlay_ui_eff_border(st, cold, inp_dark);
        if (inp_bare) {
            input.background = etch_color_transparent();
            input.border_color = etch_color_transparent();
            input.hover_border_color = etch_color_transparent();
            input.focus_border_color = etch_color_transparent();
            input.border_width = 0.f;
            input.focus_border_width = 0.f;
            input.focus_glow_blur = 0.f;
            if ((st.flags & NfHasPadding) == 0u) input.padding = etch_padding_xy(2.f, 4.f);
        }
        if (inp_bg.set) input.background = inlay_ui_resolve_color(inp_bg, theme, input.background);
        if (inp_fg.set) input.text_color = inlay_ui_resolve_color(inp_fg, theme, input.text_color);
        if (inp_bd.set) input.border_color = inlay_ui_resolve_color(inp_bd, theme, input.border_color);
        if (cold && cold->hover_border_color.set) {
            input.hover_border_color = inlay_ui_resolve_color(cold->hover_border_color, theme, input.hover_border_color);
        }
        if (cold && cold->focus_border_color.set) {
            input.focus_border_color = inlay_ui_resolve_color(cold->focus_border_color, theme, input.focus_border_color);
        }
        if (st.flags & NfHasBorderWidth) {
            input.border_width = std::fmax(0.f, st.border_width);
            if (input.border_width == 0.f && !(cold && cold->focus_border_color.set)) {
                input.focus_border_width = 0.f;
            }
        }
        if (cold && (cold->focus_ring_width == 0.f ||
                     (cold->focus_ring_width < 0.f && cold->static_ring_width == 0.f))) {
            input.focus_glow_blur = 0.f;
        }
        if (st.flags & NfRadiusSet) input.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_input_px);
        if (cold && (cold->cflags & CfHasContinuousCorners)) {
            input.continuous_corners = (cold->cflags & CfContinuousCorners) != 0u;
        }
        uint16_t trail_icon_id = uint16_t(ETCH_INVALID_ICON);
        if (cold) {
            if (cold->cflags2 & Cf2HasLeadingIcon) {
                const uint16_t lid = (cold->icon_name.len > 0u)
                    ? inlay_ui_resolve_named_icon(s, inlay_ui_slice(s, cold->icon_name))
                    : cold->leading_icon_id;
                if (lid != ETCH_INVALID_ICON) {
                    input.leading_icon_id = lid;
                    input.leading_icon_color = theme.text_muted;
                }
            }
            if (cold->cflags2 & Cf2HasTrailingIcon) {
                trail_icon_id = (cold->trailing_icon_name.len > 0u)
                    ? inlay_ui_resolve_named_icon(s, inlay_ui_slice(s, cold->trailing_icon_name))
                    : cold->trailing_icon_id;
            }
        }
        EtchPadding input_margin{};
        if (cold) inlay_ui_apply_mobile_insets(s, cold->cflags3, input.padding, input_margin);
        if (use_default_touch_height(s, st)) input.height = min_touch_size(input.height, 44.f);
        if (extra) {
            input.input_kind = extra->mobile_input.kind;
            input.capitalization = extra->mobile_input.capitalization;
            input.disable_autocorrect = extra->mobile_input.disable_autocorrect;
            input.hide_touch_handles = extra->mobile_input.hide_touch_handles;
        }
        input.disabled = disabled;
        input.password = extra && (extra->flags & CefInputPassword);
        input.multiline = extra && (extra->flags & CefInputMultiline);
        input.read_only = extra && (extra->flags & CefInputReadOnly);
        input.word_wrap = extra && (extra->flags & CefInputWordWrap);
        input.auto_grow = extra && (extra->flags & CefInputAutoGrow);
        if (extra && (extra->flags & CefInputHasAutoGrowRange)) {
            if (extra->aux_f0 > 0.f) input.min_height_px = extra->aux_f0;
            if (extra->aux_f1 > 0.f) input.max_height_px = extra->aux_f1;
        }
        if (input.auto_grow && etch_is_touch_density(s->etch) && (explicit_touch || use_default_touch_height(s, st))) {
            input.min_height_px = std::fmax(44.f, input.min_height_px);
            if (input.max_height_px > 0.f) input.max_height_px = std::fmax(input.min_height_px, input.max_height_px);
        }
        ActiveFormCtx* active_form = ext(s)->active_form;
        const bool has_own_submit = extra && has_event(extra->submit_action, extra->submit_handler);
        input.submit_on_enter = (extra && (extra->flags & CefInputHasSubmitEnter))
            ? ((extra->flags & CefInputSubmitEnterVal) != 0u)
            : (has_own_submit || (active_form != nullptr && !input.multiline));
        const bool inp_controlled = extra && (extra->flags2 & Cef2ControlledVal) != 0u;
        UncontrolledControlSlot* inp_us = nullptr;
        EtchStr edit_text = {};
        if (inp_controlled) {
            edit_text = input.password ? inlay_ui_slice(s, extra->password_text) : n.text;
        } else {
            inp_us = inlay_ui_find_or_add_uncontrolled(s, id);
            if (inp_us) {
                if (!inp_us->initialized) {
                    inp_us->initialized = true;
                    const EtchStr def_s = (extra && (extra->flags2 & Cef2HasDefaultVal))
                        ? inlay_ui_slice(s, extra->default_val_str) : EtchStr{};
                    inlay_ui_uncontrolled_set_str(inp_us, def_s);
                }
                if (inp_us->str_val && inp_us->str_len > 0u) {
                    edit_text = {inp_us->str_val, inp_us->str_len, false};
                }
            }
        }
        uint32_t length = edit_text.length;
        uint32_t want_cap = length + 1u;
        if (etch_focused(id)) {
            const uint32_t headroom = input.multiline ? 262144u : 65536u;
            const uint32_t grown = length < kInputBufHardCap - 65536u ? (length + 65536u) : kInputBufHardCap;
            want_cap = grown > headroom ? grown : headroom;
        } else if (want_cap < kInputBufInitCap) {
            want_cap = kInputBufInitCap;
        }
        if (want_cap > kInputBufHardCap) want_cap = kInputBufHardCap;
        if (!inlay_ui_ensure_edit_buffer(s, want_cap)) {
            input.buffer = nullptr;
            input.capacity = 0u;
        }
        if (s->edit_buffer && s->edit_buffer_cap > 0u) {
        if (length >= s->edit_buffer_cap) {
            length = s->edit_buffer_cap - 1u;
            while (length > 0u && (static_cast<uint8_t>(edit_text.chars[length]) & 0xC0u) == 0x80u) {
                --length;
            }
        }
        if (length > 0u) std::memcpy(s->edit_buffer, edit_text.chars, length);
        s->edit_buffer[length] = '\0';
        input.buffer = s->edit_buffer;
        input.capacity = s->edit_buffer_cap;

        char pre_err_buf[96] = {};
        EtchStr pre_err_str = {};
        const bool pre_valid = validate_input_field(s, extra, s->edit_buffer, length, pre_err_buf, &pre_err_str);
        const bool explicit_err = extra && extra->field_error.len > 0u;
        const bool show_field_err = explicit_err || (!pre_valid && active_form && active_form->show_errors);
        if (show_field_err) {
            input.border_color = theme.danger;
            input.hover_border_color = theme.danger;
            input.focus_border_color = theme.danger;
            auto wrap = etch_box_desc_default();
            wrap.axis = ETCH_AXIS_COL;
            wrap.width = input.width;
            wrap.height = etch_sizing_fit(0.f, 0.f);
            wrap.gap = 4.f;
            etch_begin_box(&wrap);
            if (wrap.width.kind != ETCH_SIZING_FIT) {
                input.width = etch_sizing_grow(0.f, 0.f);
            }
        }

        const InputRichSpec* ispec = (st.ext_idx != INLAY_UI_NONE && st.ext_idx < s->tree.input_rich_spec_count)
            ? &s->tree.input_rich_specs[st.ext_idx] : nullptr;
        if (ispec) {
            if (ispec->ghost_text.len > 0u) {
                input.ghost_text = inlay_ui_frame_text(s, inlay_ui_slice(s, ispec->ghost_text));
            }
            if (ispec->ghost_color.set) {
                input.ghost_color = inlay_ui_resolve_color(ispec->ghost_color, theme, theme.text_muted);
            }
            input.accept_ghost_on_tab = ispec->accept_ghost_on_tab;
            if (ispec->hl_count > 0u && ispec->hl_offset + ispec->hl_count <= s->tree.input_highlight_count) {
                auto* hls = static_cast<EtchTextInputHighlight*>(etch_frame_arena_alloc(
                    s->etch, size_t(ispec->hl_count) * sizeof(EtchTextInputHighlight), alignof(EtchTextInputHighlight)));
                if (hls) {
                    for (uint32_t hi = 0u; hi < ispec->hl_count; ++hi) {
                        const auto& h = s->tree.input_highlights[ispec->hl_offset + hi];
                        hls[hi] = {
                            h.offset, h.length,
                            h.color.set ? inlay_ui_resolve_color(h.color, theme, theme.accent) : EtchColor{},
                            h.bg.set ? inlay_ui_resolve_color(h.bg, theme, EtchColor{}) : EtchColor{},
                            h.border_color.set ? inlay_ui_resolve_color(h.border_color, theme, EtchColor{}) : EtchColor{},
                            h.radius, h.atomic
                        };
                    }
                    input.highlights = hls;
                    input.highlight_count = ispec->hl_count;
                }
            }
        }

        const bool has_trail = (trail_icon_id != ETCH_INVALID_ICON);
        const bool wrap_input = has_trail || input_margin.bottom > 0.f;
        if (wrap_input) {
            auto twrap = etch_box_desc_default();
            twrap.id = etch_id_index(id, 0x1E01u);
            twrap.width = input.width;
            twrap.height = input.height;
            twrap.margin = input_margin;
            etch_begin_box(&twrap);
            input.width = etch_sizing_grow(0.f, 0.f);
            if (has_trail) input.padding.right = std::fmax(input.padding.right, 28.f);
        }
        if (!allows_hover(s)) input.hover_border_color = input.border_color;
        const auto edit = etch_text_input(&input);
        if (has_trail) {
            auto tbox = etch_box_desc_default();
            tbox.attach_to = ETCH_ATTACH_PARENT;
            tbox.anchor_parent = ETCH_ANCHOR_CENTER_RIGHT;
            tbox.anchor_element = ETCH_ANCHOR_CENTER_RIGHT;
            tbox.floating_offset = {-8.f, 0.f};
            tbox.pointer_passthrough = true;
            tbox.width = etch_sizing_fit(0.f, 0.f);
            tbox.height = etch_sizing_fit(0.f, 0.f);
            etch_begin_box(&tbox);
            auto tic = etch_icon_desc_default();
            tic.icon_id = trail_icon_id;
            tic.size_px = std::fmax(12.f, std::fmin(18.f, input.font_size_px));
            tic.color = theme.text_muted;
            etch_icon(&tic);
            etch_end_box();
        }
        if (wrap_input) etch_end_box();
        if (show_field_err) {
            EtchA11yOverrideDesc inv_ov = {};
            inv_ov.element_id = id;
            inv_ov.add_states = uint32_t(ETCH_A11Y_STATE_INVALID);
            etch_set_a11y_override(&inv_ov);
            if (pre_err_str.length > 0u) {
                auto etd = etch_text_desc_default();
                etd.font_size_px = 11.5f;
                etd.color = theme.danger;
                etd.wrap = true;
                etch_text(inlay_ui_frame_text(s, pre_err_str), &etd);
            }
            etch_end_box();
        }
        if (edit.changed && inp_us) {
            inlay_ui_uncontrolled_set_str(inp_us, {s->edit_buffer, edit.byte_length, false});
        }
        if (edit.changed || edit.submitted || etch_clicked(id)) {
            ext(s)->child_consumed_mask |= ConsumeClick;
        }
        if (active_form) {
            char post_err_buf[96] = {};
            EtchStr post_err_str = {};
            const bool post_valid = validate_input_field(s, extra, s->edit_buffer, edit.byte_length, post_err_buf, &post_err_str);
            EtchStr field_key = {};
            if (extra && extra->field_name.len > 0u) {
                field_key = inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name));
            } else {
                char fb[24] = {};
                const int fn = std::snprintf(fb, sizeof(fb), "field_%u", active_form->field_count);
                field_key = fn > 0 ? inlay_ui_frame_text(s, {fb, static_cast<uint32_t>(fn), false}) : ETCH_STR_LIT("field");
            }
            const EtchStr field_val = inlay_ui_frame_text(s, {s->edit_buffer, edit.byte_length, false});
            const EtchStr field_err = (!post_valid && post_err_str.length > 0u)
                ? inlay_ui_frame_text(s, post_err_str)
                : EtchStr{};
            (void)inlay_ui_form_push_field(s, active_form, {id, field_key, field_val, field_err, post_valid, false});
        }
        if (edit.changed && has_event(st.action, st.handler)) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                 input_json(s->etch, s->edit_buffer, edit.byte_length));
        }
        if (edit.submitted) {
            if (has_own_submit) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->submit_action), extra->submit_handler,
                                     input_json(s->etch, s->edit_buffer, edit.byte_length), true);
            } else if (active_form) {
                active_form->submit_requested = true;
            }
        }
        if (ispec && events) {
            if (edit.ghost_accepted && has_event(ispec->on_accept_ghost_action, ispec->on_accept_ghost_handler)) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_accept_ghost_action),
                                     ispec->on_accept_ghost_handler,
                                     input_json(s->etch, s->edit_buffer, edit.byte_length), true);
            }
            if (edit.pasted_image && has_event(ispec->on_paste_image_action, ispec->on_paste_image_handler)) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_paste_image_action),
                                     ispec->on_paste_image_handler, ETCH_STR_LIT("true"), true);
            }
            if (has_event(ispec->on_caret_action, ispec->on_caret_handler) &&
                (edit.changed || etch_clicked(id) ||
                 (edit.focused && (etch_key_pressed(SDLK_LEFT, true) || etch_key_pressed(SDLK_RIGHT, true) ||
                                   etch_key_pressed(SDLK_UP, true) || etch_key_pressed(SDLK_DOWN, true))))) {
                char payload[128];
                const int len = std::snprintf(payload, sizeof(payload),
                    "{\"cursor\":%u,\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f}",
                    edit.cursor_byte, double(edit.caret_rect.x), double(edit.caret_rect.y),
                    double(edit.caret_rect.w), double(edit.caret_rect.h));
                if (len > 0) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_caret_action),
                                         ispec->on_caret_handler,
                                         inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
                }
            }
        }
        if (!disabled) dispatch_dnd_and_keys(s, cold, id, events);
        }
    } else if (n.kind == INLAY_UI_TOGGLE) {
        auto toggle = etch_toggle_switch_desc_default();
        const bool tog_ctrl = extra && (extra->flags2 & Cef2ControlledVal) != 0u;
        UncontrolledControlSlot* tog_us = tog_ctrl ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
        if (tog_us && !tog_us->initialized) {
            tog_us->initialized = true;
            tog_us->checked_val = extra && (extra->flags2 & Cef2DefaultChecked) != 0u;
        }
        bool checked = tog_ctrl ? ((st.flags & NfChecked) != 0u) : (tog_us ? tog_us->checked_val : false);
        toggle.id = id;
        toggle.label = inlay_ui_frame_text(s, n.text);
        toggle.value = &checked;
        toggle.disabled = disabled;
        toggle.font_size_px = st.font_size;
        if (st.flags & NfHasFontId) toggle.font_id = st.font_id;
        if (st.color.set) toggle.on_color = inlay_ui_resolve_color(st.color, theme, theme.accent);
        if (st.border_color.set) {
            toggle.border_color = inlay_ui_resolve_color(st.border_color, theme, toggle.border_color);
        }
        if (st.flags & NfHasBorderWidth) toggle.border_width = std::fmax(0.f, st.border_width);
        if ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f) {
            toggle.track_width_px = st.w_val;
        }
        if ((st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val > 0.f) {
            toggle.track_height_px = st.h_val;
        }
        if (extra) {
            if (extra->flags & CefSwitchHasTrackW) toggle.track_width_px = extra->aux_f0;
            if (extra->flags & CefSwitchHasTrackH) toggle.track_height_px = extra->aux_f1;
            if (extra->flags & CefSwitchHasTrackR) toggle.track_radius = etch_corners_all(extra->aux_f2);
            if (extra->flags & CefSwitchHasThumbR) toggle.thumb_radius = etch_corners_all(extra->aux_f3);
            if (extra->flags & CefSwitchHasThumbPad) toggle.thumb_padding_px = extra->aux_f4;
            if (extra->color_a.set) toggle.off_color = inlay_ui_resolve_color(extra->color_a, theme, toggle.off_color);
            if (extra->color_b.set) toggle.thumb_color = inlay_ui_resolve_color(extra->color_b, theme, toggle.thumb_color);
        }
        if (use_default_touch_height(s, st) ||
            (cold && (cold->cflags3 & Cf3TouchMinTarget) && etch_is_touch_density(s->etch))) {
            toggle.track_height_px = std::fmax(toggle.track_height_px, toggle.label.length ? 36.f : 44.f);
            toggle.track_width_px = std::fmax(toggle.track_width_px, toggle.track_height_px * 1.5f);
        }
        if (etch_toggle_switch(&toggle)) {
            if (tog_us) tog_us->checked_val = checked;
            ext(s)->child_consumed_mask |= ConsumeClick;
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                 checked ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
        }
        if (ext(s)->active_form && extra && extra->field_name.len > 0u) {
            const bool valid = !(extra->flags & CefInputRequired) || checked;
            const EtchStr err = valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
            (void)inlay_ui_form_push_field(s, ext(s)->active_form, {
                id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)),
                checked ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"), err, valid, true
            });
        }
    } else if (n.kind == INLAY_UI_CHECKBOX) {
        auto cb = etch_checkbox_desc_default();
        const bool cb_ctrl = extra && (extra->flags2 & Cef2ControlledVal) != 0u;
        UncontrolledControlSlot* cb_us = cb_ctrl ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
        if (cb_us && !cb_us->initialized) {
            cb_us->initialized = true;
            cb_us->checked_val = extra && (extra->flags2 & Cef2DefaultChecked) != 0u;
        }
        bool checked = cb_ctrl ? ((st.flags & NfChecked) != 0u) : (cb_us ? cb_us->checked_val : false);
        cb.id = id;
        cb.label = inlay_ui_frame_text(s, n.text);
        cb.checked = &checked;
        cb.indeterminate = (st.flags & NfIndeterminate) != 0u;
        cb.disabled = disabled;
        if ((st.flags & NfHasSize) && st.font_size > 0.f) cb.font_size_px = st.font_size;
        if (st.flags & NfHasFontId) cb.font_id = st.font_id;
        if (st.color.set) cb.accent = inlay_ui_resolve_color(st.color, theme, theme.accent);
        if (etch_is_touch_density(s->etch)) {
            const bool explicit_height = (st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED);
            const bool explicit_target = cold && (cold->cflags3 & Cf3TouchMinTarget);
            cb.box_size_px = explicit_height && !explicit_target ? std::fmax(1.f, st.h_val - 8.f)
                : std::fmax(cb.box_size_px, explicit_target ? 44.f : 36.f);
        }
        if (etch_checkbox(&cb)) {
            if (cb_us) cb_us->checked_val = checked;
            ext(s)->child_consumed_mask |= ConsumeClick;
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                 checked ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
        }
        if (ext(s)->active_form && extra && extra->field_name.len > 0u) {
            const bool valid = !(extra->flags & CefInputRequired) || checked;
            const EtchStr err = valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
            (void)inlay_ui_form_push_field(s, ext(s)->active_form, {
                id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)),
                checked ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"), err, valid, true
            });
        }
    } else if (n.kind == INLAY_UI_TABS) {
        const bool is_underline = extra && (extra->flags2 & Cef2TabsUnderline) != 0u;
        const bool composable = (n.first_child != INLAY_UI_NONE);
        const uint32_t tab_hero_id = (cold && (cold->cflags2 & Cf2HasHeroId))
            ? cold->hero_id
            : etch_id_index(id, 0x7AB5u);

        auto track = etch_box_desc_default();
        track.axis = ETCH_AXIS_ROW;
        if (is_underline) {
            track.padding = etch_padding_xy(0.f, 0.f);
            track.gap = 4.f;
            track.background = etch_color_transparent();
            track.border_sides = {0.f, 0.f, 0.f, 1.f};
            track.border_color = theme.border_line;
        } else {
            track.padding = etch_padding_all(3.f);
            track.gap = 2.f;
            track.background = theme.surface_subtle;
            track.border_width = 1.f;
            track.border_color = theme.border_subtle;
            track.radius = etch_corners_all(theme.radius_panel_px);
            track.continuous_corners = true;
        }
        track.align_y = ETCH_ALIGN_Y_CENTER;
        inlay_ui_populate_box_desc(s, st, theme, id, track, use_layer);
        track.axis = ETCH_AXIS_ROW;
        etch_begin_box(&track);
        EtchA11yOverrideDesc list_ov = {};
        list_ov.element_id = id;
        list_ov.role = ETCH_A11Y_TAB_LIST;
        list_ov.has_role = true;
        etch_set_a11y_override(&list_ov);

        const bool stretch_tabs = (st.flags2 & Nf2WExplicit) != 0u && st.w_kind != uint8_t(ETCH_SIZING_FIT);
        const float font_px = ((st.flags & NfHasSize) && st.font_size > 0.f) ? st.font_size : 13.f;
        const EtchCorners pill_r = (st.flags & NfRadiusSet)
            ? inlay_ui_resolve_corners(st, cold, theme, theme.radius_control_px)
            : etch_corners_all(theme.radius_control_px);
        const bool cont_c = (cold && (cold->cflags & CfHasContinuousCorners))
            ? ((cold->cflags & CfContinuousCorners) != 0u)
            : true;

        struct TabItemEntry {
            uint32_t node_idx;
            uint32_t tab_id;
            EtchStr label;
            bool disabled;
            bool active;
        };
        TabItemEntry stack_tabs[64] = {};
        TabItemEntry* tabs = stack_tabs;
        uint32_t tab_cap = 64u;
        uint32_t tab_count = 0u;
        int32_t focused_tab_idx = -1;
        int32_t active_tab_idx = -1;

        if (composable) {
            uint32_t total_tabs = 0u;
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (s->tree.nodes[at].kind == INLAY_UI_TAB) ++total_tabs;
            }
            if (total_tabs > 64u) {
                if (auto* dyn = static_cast<TabItemEntry*>(
                        etch_frame_arena_alloc(s->etch, size_t(total_tabs) * sizeof(TabItemEntry), alignof(TabItemEntry)))) {
                    tabs = dyn;
                    tab_cap = total_tabs;
                }
            }
            const bool parent_has_str_val = cold && (cold->cflags2 & Cf2HasValueStr) != 0u;
            const EtchStr parent_str_val = parent_has_str_val ? inlay_ui_slice(s, cold->value_str) : EtchStr{};
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE && tab_count < tab_cap; at = s->tree.nodes[at].next_sibling) {
                if (s->tree.nodes[at].kind != INLAY_UI_TAB) continue;
                const uint32_t tid = etch_id_index(id, s->tree.nodes[at].id);
                const auto& tst = s->tree.styles[at];
                const ColdVisualStyle* tcold = inlay_ui_get_cold(s, tst);
                const bool tdis = disabled || ((tst.flags & NfDisabled) != 0u);
                bool active = false;
                if (parent_has_str_val && tcold && (tcold->cflags2 & Cf2HasValueStr)) {
                    const EtchStr tv = inlay_ui_slice(s, tcold->value_str);
                    active = (tv.length == parent_str_val.length) &&
                             (tv.length == 0u || std::memcmp(tv.chars, parent_str_val.chars, tv.length) == 0);
                } else if (tst.flags2 & Nf2HasValue) {
                    active = (tst.int_value == st.int_value);
                } else {
                    active = (int32_t(tab_count) == st.int_value);
                }
                if (active && active_tab_idx < 0) active_tab_idx = int32_t(tab_count);
                if (etch_focused(tid)) focused_tab_idx = int32_t(tab_count);
                const auto& tnode = s->tree.nodes[at];
                tabs[tab_count++] = {
                    at, tid,
                    inlay_ui_frame_text(s, tnode.text.length > 0u ? tnode.text : find_subtree_label(s, tnode.first_child)),
                    tdis, active
                };
            }
        } else {
            const uint32_t item_off = cold ? cold->item_offset : 0u;
            const uint32_t raw_cnt = (cold && (cold->cflags3 & Cf3HasItemCount)) ? cold->item_count : 0u;
            const uint32_t avail_cnt = (item_off <= s->tree.item_pool_count)
                ? (s->tree.item_pool_count - item_off)
                : 0u;
            uint32_t safe_cnt = raw_cnt < avail_cnt ? raw_cnt : avail_cnt;
            if (safe_cnt > 64u) {
                if (auto* dyn = static_cast<TabItemEntry*>(
                        etch_frame_arena_alloc(s->etch, size_t(safe_cnt) * sizeof(TabItemEntry), alignof(TabItemEntry)))) {
                    tabs = dyn;
                    tab_cap = safe_cnt;
                } else {
                    safe_cnt = 64u;
                }
            }
            for (uint32_t i = 0u; i < safe_cnt; ++i) {
                const uint32_t tid = etch_id_index(id, 0x7AB0u + i);
                const InlayItemEntry& item = s->tree.item_pool[item_off + i];
                const bool tdis = disabled || item.disabled;
                const bool active = (int32_t(i) == st.int_value);
                if (active && active_tab_idx < 0) active_tab_idx = int32_t(i);
                if (etch_focused(tid)) focused_tab_idx = int32_t(i);
                tabs[tab_count++] = {
                    INLAY_UI_NONE, tid,
                    inlay_ui_frame_text(s, item.label),
                    tdis, active
                };
            }
        }

        int32_t kbd_select_idx = -1;
        if (focused_tab_idx >= 0 && tab_count > 1u) {
            const bool k_left = etch_key_pressed(SDLK_LEFT, true);
            const bool k_right = etch_key_pressed(SDLK_RIGHT, true);
            const bool k_home = etch_key_pressed(SDLK_HOME, false);
            const bool k_end = etch_key_pressed(SDLK_END, false);
            if (k_left || k_right) {
                const int32_t dir = k_right ? 1 : -1;
                const int32_t tc = static_cast<int32_t>(tab_count);
                for (uint32_t step = 1u; step <= tab_count; ++step) {
                    const int32_t cand = ((focused_tab_idx + dir * int32_t(step)) % tc + tc) % tc;
                    if (!tabs[cand].disabled) { kbd_select_idx = cand; break; }
                }
            } else if (k_home) {
                for (uint32_t ci = 0u; ci < tab_count; ++ci) {
                    if (!tabs[ci].disabled) { kbd_select_idx = int32_t(ci); break; }
                }
            } else if (k_end) {
                for (uint32_t ci = tab_count; ci > 0u; --ci) {
                    if (!tabs[ci - 1u].disabled) { kbd_select_idx = int32_t(ci - 1u); break; }
                }
            }
            if (kbd_select_idx >= 0) {
                etch_request_focus(tabs[kbd_select_idx].tab_id);
            }
        }

        for (uint32_t ti = 0u; ti < tab_count; ++ti) {
            const auto& te = tabs[ti];
            const uint32_t at = te.node_idx;
            const uint32_t tab_id = te.tab_id;
            const bool tdis = te.disabled;
            const bool active = (int32_t(ti) == active_tab_idx);
            if (at != INLAY_UI_NONE) inlay_ui_stamp_drawn(s, at, tab_id);

            auto tab = etch_box_desc_default();
            tab.id = tab_id;
            tab.axis = ETCH_AXIS_ROW;
            tab.width = stretch_tabs ? etch_sizing_grow(0.f, 0.f) : etch_sizing_fit(0.f, 0.f);
            tab.height = etch_sizing_fit(0.f, 0.f);
            tab.padding = is_underline ? etch_padding_xy(12.f, 7.f) : etch_padding_xy(11.f, 5.f);
            tab.gap = 6.f;
            tab.align_x = ETCH_ALIGN_X_CENTER;
            tab.align_y = ETCH_ALIGN_Y_CENTER;
            tab.radius = is_underline ? etch_corners_all(0.f) : pill_r;
            tab.continuous_corners = cont_c;
            tab.background = etch_color_transparent();
            tab.focusable = !tdis;
            if (!active && !tdis && allows_hover(s)) {
                tab.hover_background = dark
                    ? etch_rgba8(255u, 255u, 255u, 12u)
                    : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 12u);
            }
            if (at != INLAY_UI_NONE) {
                const auto& item_st = s->tree.styles[at];
                inlay_ui_populate_box_desc(s, item_st, theme, tab_id, tab, false);
                if (use_default_touch_height(s, item_st)) tab.height = min_touch_size(tab.height, 44.f);
            } else if (etch_is_touch_density(s->etch)) {
                tab.height = min_touch_size(tab.height, 44.f);
            }
            etch_begin_box(&tab);

            if (active) {
                auto ind = etch_box_desc_default();
                ind.id = etch_id_index(tab_id, 0x7AB1u);
                ind.hero_id = tab_hero_id;
                ind.position_mode = ETCH_POSITION_ABSOLUTE;
                ind.z_index = -1;
                ind.pointer_passthrough = true;
                ind.transition = etch_spring_spec_snappy();
                if (is_underline) {
                    ind.insets = etch_insets_trbl(0.f, 4.f, 0.f, 4.f,
                                                  uint8_t(ETCH_INSET_LEFT | ETCH_INSET_RIGHT | ETCH_INSET_BOTTOM));
                    ind.height = etch_sizing_fixed(2.f);
                    ind.background = st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.accent) : theme.accent;
                    ind.radius = etch_corners_all(1.f);
                } else {
                    ind.insets = etch_insets_all(0.f);
                    ind.background = dark ? theme.surface_active : theme.bg_elevated;
                    ind.border_width = 1.f;
                    ind.border_color = dark ? theme.border_control : theme.border_subtle;
                    ind.radius = pill_r;
                    ind.continuous_corners = cont_c;
                    if (!dark) ind.elevation = ETCH_ELEVATION_SM;
                    else ind.top_rim_alpha = 0.06f;
                }
                etch_box(&ind);
            }

            EtchA11yOverrideDesc tab_ov = {};
            tab_ov.element_id = tab_id;
            tab_ov.role = ETCH_A11Y_TAB;
            tab_ov.label = te.label;
            tab_ov.add_states = (active ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u) |
                                (tdis ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u);
            tab_ov.actions_mask = tdis ? 0u : 3u;
            tab_ov.has_role = true;
            tab_ov.has_label = true;
            tab_ov.has_actions_mask = true;
            etch_set_a11y_override(&tab_ov);

            const EtchColor tab_fg = tdis
                ? theme.text_disabled
                : (active ? (st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.text_primary)
                                          : theme.text_primary)
                          : (allows_hover(s) && etch_hovered(tab_id) ? theme.text_primary : theme.text_secondary));
            const uint16_t tab_fid = (st.flags & NfHasFontId)
                ? st.font_id
                : static_cast<uint16_t>(active ? ETCH_FONT_SEMIBOLD : ETCH_FONT_SANS);

            const uint8_t tab_p_cons = ext(s)->child_consumed_mask;
            const uint8_t tab_p_bub = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = 0u;
            ext(s)->child_bubbled_mask = 0u;
            if (at != INLAY_UI_NONE && s->tree.nodes[at].first_child != INLAY_UI_NONE) {
                bool pushed_tab_inh = false;
                if (ext(s)->text_inherit_depth < kMaxTextInherit) {
                    InheritedTextStyle tinh = ext(s)->text_inherit_depth > 0u
                        ? ext(s)->text_inherit_stack[ext(s)->text_inherit_depth - 1u]
                        : InheritedTextStyle{};
                    tinh.has_color = true;
                    tinh.color = tab_fg;
                    tinh.has_font_size = true;
                    tinh.font_size = font_px;
                    tinh.has_font_id = true;
                    tinh.font_id = tab_fid;
                    ext(s)->text_inherit_stack[ext(s)->text_inherit_depth++] = tinh;
                    pushed_tab_inh = true;
                }
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = (tab.axis == ETCH_AXIS_COL);
                for (uint32_t ch = s->tree.nodes[at].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                    inlay_ui_draw_node(s, ch, tab_id, theme, events);
                }
                s->draw_parent_col = prev_col;
                if (pushed_tab_inh) --ext(s)->text_inherit_depth;
            } else if (te.label.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = font_px;
                td.font_id = tab_fid;
                td.color = tab_fg;
                td.wrap = false;
                etch_text(te.label, &td);
            }
            etch_end_box();

            const uint8_t tab_c_cons = ext(s)->child_consumed_mask;
            const uint8_t tab_c_bub = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = static_cast<uint8_t>(tab_p_cons | tab_c_cons);
            ext(s)->child_bubbled_mask = tab_p_bub;

            if (!tdis) {
                if (etch_hovered(tab_id)) etch_set_cursor(ETCH_CURSOR_HAND);
                const bool clicked_tab = ((tab_c_cons & ConsumeClick) == 0u &&
                                          (is_activated(tab_id) || (tab_c_bub & ConsumeClick) != 0u)) ||
                                         (kbd_select_idx == int32_t(ti));
                if (clicked_tab) {
                    ext(s)->child_consumed_mask |= ConsumeClick;
                    if (at != INLAY_UI_NONE) {
                        const auto& tst = s->tree.styles[at];
                        if (has_event(tst.action, tst.handler)) {
                            inlay_ui_queue_event(s, events, inlay_ui_slice(s, tst.action), tst.handler,
                                                 ETCH_STR_LIT("null"), true);
                        }
                    }
                    if (!active) {
                        emit_selection_value_event(s, events, st, at != INLAY_UI_NONE ? &s->tree.styles[at] : nullptr,
                                                   int32_t(ti));
                    }
                }
            }
        }
        etch_end_box();
    } else if (n.kind == INLAY_UI_COMBOBOX || n.kind == INLAY_UI_SELECT) {
        // Unified composable <Select> / searchable <Combobox> supporting JSX <Option> children and items={[...]}.
        const bool is_searchable = (extra && (extra->flags2 & Cef2Searchable)) ? true
                                 : (extra && (extra->flags2 & Cef2NotSearchable)) ? false
                                 : (n.kind == INLAY_UI_COMBOBOX);
        uint32_t custom_trigger = INLAY_UI_NONE;
        uint32_t opt_total = 0u;
        for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            if (s->tree.nodes[at].kind == INLAY_UI_SELECT_TRIGGER) custom_trigger = at;
            else if (s->tree.nodes[at].kind == INLAY_UI_OPTION) ++opt_total;
        }
        const bool use_items_pool = (opt_total == 0u);
        const uint32_t pool_item_cnt = (use_items_pool && cold && (cold->cflags3 & Cf3HasItemCount) &&
                                        cold->item_offset + cold->item_count <= s->tree.item_pool_count)
            ? cold->item_count : 0u;
        const uint32_t total_opts = use_items_pool ? pool_item_cnt : opt_total;

        uint32_t stack_opts[64] = {};
        uint32_t* opt_nodes = stack_opts;
        uint32_t opt_cap = 64u;
        if (!use_items_pool && opt_total > 64u) {
            if (auto* arena_opts = static_cast<uint32_t*>(
                    etch_frame_arena_alloc(s->etch, size_t(opt_total) * sizeof(uint32_t), alignof(uint32_t)))) {
                opt_nodes = arena_opts;
                opt_cap = opt_total;
            }
        }
        uint32_t opt_count = 0u;
        if (!use_items_pool) {
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (s->tree.nodes[at].kind == INLAY_UI_OPTION && opt_count < opt_cap) opt_nodes[opt_count++] = at;
            }
        } else {
            opt_count = total_opts;
        }

        const bool sel_ctrl = (st.flags2 & Nf2HasValue) != 0u || (cold && (cold->cflags2 & Cf2HasValueStr) != 0u);
        bool cur_has_str = false;
        EtchStr cur_str = {};
        bool cur_has_int = false;
        int32_t cur_int = -1;
        if (sel_ctrl) {
            cur_has_str = (cold && (cold->cflags2 & Cf2HasValueStr) != 0u);
            cur_str = cur_has_str ? inlay_ui_slice(s, cold->value_str) : EtchStr{};
            cur_has_int = ((st.flags2 & Nf2HasValue) != 0u);
            cur_int = st.int_value;
        } else if (UncontrolledControlSlot* init_us = inlay_ui_find_or_add_uncontrolled(s, id)) {
            if (!init_us->initialized) {
                init_us->initialized = true;
                init_us->int_val = -1;
                if (extra && (extra->flags2 & Cef2HasDefaultVal)) {
                    if (extra->flags2 & Cef2DefaultChecked) {
                        inlay_ui_uncontrolled_set_str(init_us, inlay_ui_slice(s, extra->default_val_str));
                    } else {
                        init_us->int_val = st.int_value;
                    }
                }
            }
            cur_has_str = init_us->has_str_val;
            cur_str = cur_has_str ? EtchStr{init_us->str_val, init_us->str_len, false} : EtchStr{};
            cur_has_int = !init_us->has_str_val && init_us->int_val >= 0;
            cur_int = init_us->int_val;
        }

        auto option_label = [&](uint32_t oi) noexcept -> EtchStr {
            if (use_items_pool) return s->tree.item_pool[cold->item_offset + oi].label;
            const uint32_t ni = opt_nodes[oi];
            const ColdVisualStyle* oc = inlay_ui_get_cold(s, s->tree.styles[ni]);
            if (oc && (oc->cflags2 & Cf2HasLabelStr) && oc->label_str.len > 0u) return inlay_ui_slice(s, oc->label_str);
            if (s->tree.nodes[ni].text.length > 0u) return s->tree.nodes[ni].text;
            return find_subtree_label(s, s->tree.nodes[ni].first_child);
        };
        auto option_value_str = [&](uint32_t oi) noexcept -> EtchStr {
            if (use_items_pool) return s->tree.item_pool[cold->item_offset + oi].label;
            const uint32_t ni = opt_nodes[oi];
            const ColdVisualStyle* oc = inlay_ui_get_cold(s, s->tree.styles[ni]);
            if (oc && (oc->cflags2 & Cf2HasValueStr)) return inlay_ui_slice(s, oc->value_str);
            return option_label(oi);
        };

        int32_t active_opt_idx = -1;
        for (uint32_t oi = 0u; oi < opt_count; ++oi) {
            bool match = false;
            if (use_items_pool) {
                if (cur_has_str) {
                    const EtchStr ov = s->tree.item_pool[cold->item_offset + oi].label;
                    match = (ov.length == cur_str.length) && (ov.length == 0u || std::memcmp(ov.chars, cur_str.chars, ov.length) == 0);
                } else if (cur_has_int) {
                    match = (int32_t(oi) == cur_int);
                }
            } else {
                const uint32_t ni = opt_nodes[oi];
                const auto& ost = s->tree.styles[ni];
                const ColdVisualStyle* ocold = inlay_ui_get_cold(s, ost);
                if (cur_has_str && ocold && (ocold->cflags2 & Cf2HasValueStr)) {
                    const EtchStr ov = inlay_ui_slice(s, ocold->value_str);
                    match = (ov.length == cur_str.length) && (ov.length == 0u || std::memcmp(ov.chars, cur_str.chars, ov.length) == 0);
                } else if (cur_has_int && (ost.flags2 & Nf2HasValue)) {
                    match = (ost.int_value == cur_int);
                } else if (cur_has_int) {
                    match = (int32_t(oi) == cur_int);
                }
            }
            if (match) { active_opt_idx = int32_t(oi); break; }
        }

        SelectStateSlot* sslot = inlay_ui_find_or_add_select_state(s, id);
        const bool controlled_open = (st.flags2 & Nf2HasOpen) != 0u;
        bool is_open = controlled_open ? ((st.flags & NfOpen) != 0u) : (sslot && sslot->open);
        if (!is_open && sslot && sslot->filter_len > 0u) {
            sslot->filter[0] = '\0';
            sslot->filter_len = 0u;
        }

        const uint32_t trigger_id = etch_id_index(id, 0x5E01u);
        const uint32_t popup_id = etch_id_index(id, 0x5E02u);
        const uint32_t filter_id = etch_id_index(popup_id, 0x5E04u);
        const auto emit_open_change = [&](bool next_open) {
            SelectStateSlot* cur_ss = inlay_ui_find_or_add_select_state(s, id);
            if (cur_ss) {
                cur_ss->filter[0] = '\0';
                cur_ss->filter_len = 0u;
            }
            if (!controlled_open && cur_ss) {
                cur_ss->open = next_open;
                if (next_open) cur_ss->highlight_idx = active_opt_idx >= 0 ? active_opt_idx : 0;
                etch_request_redraw(s->etch);
            }
            if (cold && has_event(cold->on_text_action, cold->on_text_handler)) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_text_action),
                                     cold->on_text_handler,
                                     next_open ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
            }
            is_open = controlled_open ? is_open : next_open;
        };

        const EtchStr ph = (cold && cold->placeholder.len > 0u) ? inlay_ui_slice(s, cold->placeholder)
                         : (n.text.length > 0u ? n.text
                            : inlay_ui_surface_str(s, InlayUiStrSelectPlaceholder, ETCH_STR_LIT("Select...")));
        const EtchStr active_label = (active_opt_idx >= 0) ? option_label(uint32_t(active_opt_idx)) : EtchStr{};
        const EtchStr active_val = (active_opt_idx >= 0) ? option_value_str(uint32_t(active_opt_idx)) : EtchStr{};

        ActiveFormCtx* sel_form = ext(s)->active_form;
        const bool sel_valid = !(extra && (extra->flags & CefInputRequired)) || (active_opt_idx >= 0 && active_val.length > 0u);
        const bool sel_show_err = !sel_valid && sel_form && sel_form->show_errors;

        // Outer wrapper retains `id` so etch_element_bounds(id) matches trigger bounds.
        auto wrap = etch_box_desc_default();
        wrap.id = id;
        wrap.axis = ETCH_AXIS_ROW;
        wrap.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        if (custom_trigger == INLAY_UI_NONE) {
            wrap.width = has_sizing_override(s, st, cold, false)
                ? inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fit(140.f, 0.f))
                : etch_sizing_fit(140.f, 0.f);
            wrap.height = has_sizing_override(s, st, cold, true)
                ? inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(32.f))
                : etch_sizing_fixed(32.f);
        } else {
            wrap.width = etch_sizing_fit(0.f, 0.f);
            wrap.height = etch_sizing_fit(0.f, 0.f);
        }
        if (st.flags & NfHasFlexGrow) wrap.flex_grow = st.flex_grow;
        if (st.flags & NfHasAlignSelf) wrap.align_self = static_cast<EtchAlignSelf>(st.align_self);
        if (cold && (cold->cflags & CfHasMargin)) wrap.margin = cold->margin;
        etch_begin_box(&wrap);

        // Trigger control
        auto trig = etch_box_desc_default();
        trig.axis = ETCH_AXIS_ROW;
        trig.align_y = ETCH_ALIGN_Y_CENTER;
        trig.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
        trig.gap = 8.f;
        if (custom_trigger == INLAY_UI_NONE) {
            trig.width = etch_sizing_fit(140.f, 0.f);
            trig.height = etch_sizing_fixed(32.f);
            trig.padding = etch_padding_xy(10.f, 0.f);
            trig.background = disabled ? theme.surface_disabled : theme.surface_control;
            trig.border_width = 1.f;
            trig.border_color = sel_show_err ? theme.danger
                              : (is_open ? theme.accent : (theme.border_control.a ? theme.border_control : theme.border_subtle));
            trig.radius = etch_corners_all(theme.radius_control_px);
            trig.continuous_corners = true;
            if (!disabled) trig.hover_background = theme.surface_hover;
        }
        trig.focusable = !disabled;
        inlay_ui_populate_box_desc(s, st, theme, trigger_id, trig, use_layer);
        trig.margin = {};
        if (custom_trigger == INLAY_UI_NONE) {
            if (wrap.width.kind != ETCH_SIZING_FIT) trig.width = etch_sizing_grow(0.f, 0.f);
            if (wrap.height.kind != ETCH_SIZING_FIT) trig.height = etch_sizing_grow(0.f, 0.f);
            if (sel_show_err) trig.border_color = theme.danger;
        }
        etch_begin_box(&trig);
        if (custom_trigger != INLAY_UI_NONE) {
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (trig.axis == ETCH_AXIS_COL);
            for (uint32_t ch = s->tree.nodes[custom_trigger].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                inlay_ui_draw_node(s, ch, trigger_id, theme, events);
            }
            s->draw_parent_col = prev_col;
            sslot = inlay_ui_find_or_add_select_state(s, id);
        } else {
            auto td = etch_text_desc_default();
            td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;
            td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
            td.color = disabled ? theme.text_disabled
                                : (active_label.length > 0u ? resolve_live_text_color(s, st, cold, trigger_id, theme, theme.text_primary)
                                                            : theme.text_muted);
            td.wrap = false;
            td.ellipsis = true;
            etch_text(inlay_ui_frame_text(s, active_label.length > 0u ? active_label : ph), &td);

            const uint16_t chev = etch_builtin_icon(s->etch, ETCH_STR_LIT("chevrons-up-down"));
            if (chev != ETCH_INVALID_ICON) {
                auto ic = etch_icon_desc_default();
                ic.icon_id = chev;
                ic.size_px = 14.f;
                ic.color = theme.text_muted;
                etch_icon(&ic);
            }
        }
        etch_end_box();
        etch_end_box();

        if (!disabled) {
            if (etch_hovered(trigger_id)) etch_set_cursor(ETCH_CURSOR_HAND);
            if (is_activated(trigger_id)) {
                ext(s)->child_consumed_mask |= ConsumeClick;
                emit_open_change(!is_open);
            } else if (!is_open && etch_focused(trigger_id) &&
                       (etch_key_pressed(SDLK_DOWN, false) || etch_key_pressed(SDLK_UP, false))) {
                emit_open_change(true);
            }
        }

        if (disabled && !controlled_open && sslot && sslot->open) {
            sslot->open = false;
            is_open = false;
        }
        int32_t commit_opt_idx = -1;
        const EtchPresenceResult spres = etch_presence(etch_id_index(id, 0x5E03u), is_open, etch_spring_spec_snappy());
        if (spres.visible) {
            const bool pop_inactive = spres.exiting || disabled;
            auto ci_contains = [](EtchStr hay, const char* needle, uint32_t nlen) noexcept -> bool {
                if (nlen == 0u) return true;
                if (!hay.chars || hay.length < nlen) return false;
                auto lo = [](char c) noexcept -> char { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; };
                for (uint32_t i = 0u; i + nlen <= hay.length; ++i) {
                    bool ok = true;
                    for (uint32_t j = 0u; j < nlen; ++j) {
                        if (lo(hay.chars[i + j]) != lo(needle[j])) { ok = false; break; }
                    }
                    if (ok) return true;
                }
                return false;
            };

            const bool anim = spres.opacity < 0.999f || spres.exiting;
            if (anim) {
                auto pl = etch_layer_desc_default();
                pl.opacity = spres.opacity;
                const float psc = 0.96f + 0.04f * spres.opacity;
                pl.scale = {psc, psc};
                pl.translate = {0.f, (1.f - spres.opacity) * 4.f};
                pl.animating = true;
                etch_push_layer(&pl);
            }
            const EtchRect tb = etch_element_bounds(trigger_id);
            const float pop_min_w = std::fmax(180.f, tb.w);
            auto pop = etch_box_desc_default();
            pop.id = popup_id;
            pop.axis = ETCH_AXIS_COL;
            pop.width = etch_sizing_fit(pop_min_w, 380.f);
            pop.height = etch_sizing_fit(0.f, 340.f);
            pop.scroll_y = true;
            pop.clip_children = true;
            pop.padding = etch_padding_all(4.f);
            pop.gap = 2.f;
            pop.background = theme.bg_popup;
            pop.border_width = 1.f;
            pop.border_color = theme.border_control.a ? theme.border_control : theme.border_subtle;
            pop.radius = etch_corners_all(theme.radius_panel_px);
            pop.continuous_corners = true;
            pop.elevation = ETCH_ELEVATION_LG;
            pop.backdrop_blur = (cold && cold->backdrop_blur > 0.f) ? cold->backdrop_blur : 14.f;
            pop.attach_to = ETCH_ATTACH_ELEMENT;
            pop.attach_element_id = trigger_id;
            pop.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
            pop.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            pop.floating_offset = {0.f, 4.f};
            pop.flip_on_overflow = true;
            pop.clamp_to_viewport = true;
            pop.z_index = 140;
            pop.pointer_passthrough = pop_inactive;
            etch_begin_box(&pop);
            if (!pop_inactive) etch_begin_focus_scope(etch_id_index(popup_id, 0xF0C2u), true);

            bool filter_changed = false;
            bool filter_submitted = false;
            if (is_searchable && sslot && !pop_inactive) {
                auto finput = etch_text_input_desc_default();
                finput.id = filter_id;
                finput.buffer = sslot->filter;
                finput.capacity = sizeof(sslot->filter);
                finput.placeholder = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrSearchPlaceholder, ETCH_STR_LIT("Search...")));
                finput.width = etch_sizing_grow(0.f, 0.f);
                finput.height = etch_sizing_fixed(28.f);
                finput.font_size_px = 12.5f;
                finput.submit_on_enter = true;
                const auto fedit = etch_text_input(&finput);
                if (fedit.changed) {
                    sslot->filter_len = fedit.byte_length;
                    sslot->highlight_idx = 0;
                    filter_changed = true;
                    etch_request_redraw(s->etch);
                }
                filter_submitted = fedit.submitted;
            }

            uint32_t stack_vis[64] = {};
            uint32_t* vis_opts = stack_vis;
            uint32_t vis_cap = 64u;
            if (opt_count > 64u) {
                if (auto* av = static_cast<uint32_t*>(
                        etch_frame_arena_alloc(s->etch, size_t(opt_count) * sizeof(uint32_t), alignof(uint32_t)))) {
                    vis_opts = av;
                    vis_cap = opt_count;
                }
            }
            const uint32_t flen = (is_searchable && sslot) ? sslot->filter_len : 0u;
            const char* fstr = (is_searchable && sslot) ? sslot->filter : nullptr;
            uint32_t vis_count = 0u;
            for (uint32_t oi = 0u; oi < opt_count && vis_count < vis_cap; ++oi) {
                if (flen == 0u || ci_contains(option_label(oi), fstr, flen) || ci_contains(option_value_str(oi), fstr, flen)) {
                    vis_opts[vis_count++] = oi;
                }
            }

            auto opt_disabled = [&](uint32_t oi) noexcept -> bool {
                return !use_items_pool && (s->tree.styles[opt_nodes[oi]].flags & NfDisabled) != 0u;
            };

            // Keyboard navigation & same-frame Enter commit over freshly filtered options (0 JS ticks)
            if (is_open && !pop_inactive && vis_count > 0u && sslot) {
                if (filter_changed || sslot->highlight_idx < 0 || sslot->highlight_idx >= int32_t(vis_count)) {
                    int32_t def_hl = 0;
                    if (!filter_changed) {
                        for (uint32_t vi = 0u; vi < vis_count; ++vi) {
                            if (int32_t(vis_opts[vi]) == active_opt_idx) { def_hl = int32_t(vi); break; }
                        }
                    } else {
                        for (uint32_t vi = 0u; vi < vis_count; ++vi) {
                            if (!opt_disabled(vis_opts[vi])) { def_hl = int32_t(vi); break; }
                        }
                    }
                    sslot->highlight_idx = def_hl;
                }
                if (etch_key_pressed(SDLK_DOWN, true)) {
                    for (uint32_t step = 1u; step <= vis_count; ++step) {
                        const int32_t cand = (sslot->highlight_idx + int32_t(step)) % int32_t(vis_count);
                        if (!opt_disabled(vis_opts[cand])) {
                            sslot->highlight_idx = cand;
                            etch_request_redraw(s->etch);
                            break;
                        }
                    }
                } else if (etch_key_pressed(SDLK_UP, true)) {
                    for (uint32_t step = 1u; step <= vis_count; ++step) {
                        const int32_t cand = (sslot->highlight_idx - int32_t(step) + int32_t(vis_count) * 4) % int32_t(vis_count);
                        if (!opt_disabled(vis_opts[cand])) {
                            sslot->highlight_idx = cand;
                            etch_request_redraw(s->etch);
                            break;
                        }
                    }
                } else if (filter_submitted ||
                           ((!is_searchable || !etch_focused(filter_id)) &&
                            (etch_key_pressed(SDLK_RETURN, false) || etch_key_pressed(SDLK_KP_ENTER, false)))) {
                    if (sslot->highlight_idx >= 0 && sslot->highlight_idx < int32_t(vis_count) &&
                        !opt_disabled(vis_opts[sslot->highlight_idx])) {
                        commit_opt_idx = int32_t(vis_opts[sslot->highlight_idx]);
                    }
                }
            }

            if (vis_count == 0u) {
                auto empty_row = etch_box_desc_default();
                empty_row.width = etch_sizing_grow(0.f, 0.f);
                empty_row.height = etch_sizing_fit(28.f, 0.f);
                empty_row.align_x = ETCH_ALIGN_X_CENTER;
                empty_row.align_y = ETCH_ALIGN_Y_CENTER;
                empty_row.padding = etch_padding_xy(8.f, 6.f);
                etch_begin_box(&empty_row);
                auto etd = etch_text_desc_default();
                etd.font_size_px = 12.5f;
                etd.color = theme.text_muted;
                etd.wrap = false;
                etch_text(inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrNoResults, ETCH_STR_LIT("No results"))), &etd);
                etch_end_box();
            }

            const uint16_t chk_icon = etch_builtin_icon(s->etch, ETCH_STR_LIT("check"));
            for (uint32_t vi = 0u; vi < vis_count; ++vi) {
                const uint32_t oi = vis_opts[vi];
                const bool odis = disabled || opt_disabled(oi);
                const bool oactive = (int32_t(oi) == active_opt_idx);
                const bool ohl = !disabled && sslot && (int32_t(vi) == sslot->highlight_idx);
                const uint32_t oid = use_items_pool ? etch_id_index(popup_id, 0x5E10u + oi)
                                                    : etch_id_index(popup_id, s->tree.nodes[opt_nodes[oi]].id);
                if (!use_items_pool) inlay_ui_stamp_drawn(s, opt_nodes[oi], oid);

                auto row = etch_box_desc_default();
                row.id = oid;
                row.axis = ETCH_AXIS_ROW;
                row.width = etch_sizing_grow(0.f, 0.f);
                row.height = etch_sizing_fit(0.f, 0.f);
                row.align_y = ETCH_ALIGN_Y_CENTER;
                row.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
                row.padding = etch_padding_xy(8.f, 6.f);
                row.gap = 8.f;
                row.radius = etch_corners_all(theme.radius_small_px);
                row.continuous_corners = true;
                row.background = ohl ? theme.surface_hover
                               : (oactive ? theme.surface_selected : etch_color_transparent());
                if (!odis && !pop_inactive) row.hover_background = theme.surface_hover;
                row.focusable = !odis && !pop_inactive;
                row.pointer_passthrough = pop_inactive;
                if (!use_items_pool) inlay_ui_populate_box_desc(s, s->tree.styles[opt_nodes[oi]], theme, oid, row, false);
                if (pop_inactive) row.pointer_passthrough = true;
                etch_begin_box(&row);

                auto content = etch_box_desc_default();
                content.axis = ETCH_AXIS_ROW;
                content.align_y = ETCH_ALIGN_Y_CENTER;
                content.gap = 8.f;
                content.width = etch_sizing_grow(0.f, 0.f);
                content.height = etch_sizing_fit(0.f, 0.f);
                content.pointer_passthrough = pop_inactive;
                etch_begin_box(&content);
                if (!use_items_pool && s->tree.nodes[opt_nodes[oi]].first_child != INLAY_UI_NONE) {
                    const bool prev_col = s->draw_parent_col;
                    s->draw_parent_col = false;
                    for (uint32_t ch = s->tree.nodes[opt_nodes[oi]].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                        inlay_ui_draw_node(s, ch, oid, theme, events);
                    }
                    s->draw_parent_col = prev_col;
                    sslot = inlay_ui_find_or_add_select_state(s, id);
                } else {
                    const EtchStr olbl = option_label(oi);
                    if (olbl.length > 0u) {
                        auto td = etch_text_desc_default();
                        td.font_size_px = 13.f;
                        td.color = odis ? theme.text_disabled : theme.text_primary;
                        td.wrap = false;
                        etch_text(inlay_ui_frame_text(s, olbl), &td);
                    }
                }
                etch_end_box();

                if (oactive && chk_icon != ETCH_INVALID_ICON) {
                    auto cic = etch_icon_desc_default();
                    cic.icon_id = chk_icon;
                    cic.size_px = 14.f;
                    cic.color = theme.accent;
                    etch_icon(&cic);
                }
                etch_end_box();

                if (!odis && !pop_inactive) {
                    if (etch_hovered(oid)) {
                        etch_set_cursor(ETCH_CURSOR_HAND);
                        if (sslot) sslot->highlight_idx = int32_t(vi);
                    }
                    if (commit_opt_idx < 0 && is_activated(oid)) commit_opt_idx = int32_t(oi);
                }
            }
            if (!pop_inactive) etch_end_focus_scope();
            etch_end_box();
            if (anim) etch_pop_layer();

            if (!pop_inactive && is_open && etch_back_button_pressed(s->etch)) {
                inlay_ui_set_overlay_back(events, cold ? inlay_ui_slice(s, cold->on_text_action) : EtchStr{},
                    cold ? cold->on_text_handler : INLAY_UI_NONE, pop.z_index,
                    !controlled_open && sslot ? id : 0u);
            }
            if (!disabled && commit_opt_idx >= 0 && commit_opt_idx < int32_t(opt_count)) {
                ext(s)->child_consumed_mask |= ConsumeClick;
                const NodeStyle* chosen_st = use_items_pool ? nullptr : &s->tree.styles[opt_nodes[commit_opt_idx]];
                if (!sel_ctrl) {
                    if (UncontrolledControlSlot* commit_us = inlay_ui_find_or_add_uncontrolled(s, id)) {
                        const ColdVisualStyle* icold = chosen_st ? inlay_ui_get_cold(s, *chosen_st) : nullptr;
                        if (icold && (icold->cflags2 & Cf2HasValueStr)) {
                            inlay_ui_uncontrolled_set_str(commit_us, inlay_ui_slice(s, icold->value_str));
                        } else if (chosen_st && (chosen_st->flags2 & Nf2HasValue)) {
                            commit_us->has_str_val = false;
                            commit_us->int_val = chosen_st->int_value;
                        } else {
                            commit_us->has_str_val = false;
                            commit_us->int_val = commit_opt_idx;
                        }
                    }
                }
                emit_selection_value_event(s, events, st, chosen_st, commit_opt_idx);
                emit_open_change(false);
            } else if (!spres.exiting && is_open && !etch_back_button_pressed(s->etch) &&
                       etch_should_close_popover(popup_id, trigger_id)) {
                emit_open_change(false);
                ext(s)->child_consumed_mask |= ConsumeEscape;
            }
        }
        if (sel_form && extra && extra->field_name.len > 0u) {
            const EtchStr err = sel_valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
            (void)inlay_ui_form_push_field(s, sel_form, {
                trigger_id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)),
                inlay_ui_frame_text(s, active_val), err, sel_valid, false
            });
        }
    } else if (n.kind == INLAY_UI_MODAL) {
        const bool headless_modal = (extra && (extra->flags2 & Cef2ModalHeadless) != 0u) || n.text.length == 0u;
        const bool modal_anim = pres.opacity < 0.999f || pres.exiting;
        const float mscale = pres_exit_scale + (1.0f - pres_exit_scale) * pres.opacity;
        const float max_modal_w = (s->last_view_width_px > 0.f)
            ? std::fmax(std::fmin(200.f, s->last_view_width_px - 16.f), s->last_view_width_px - 32.f)
            : 0.f;
        if (headless_modal) {
            const uint32_t backdrop_id = etch_id_index(id, 0xDA01u);
            const uint32_t card_id = id;
            auto backdrop = etch_box_desc_default();
            backdrop.id = backdrop_id;
            backdrop.attach_to = ETCH_ATTACH_ROOT;
            backdrop.anchor_parent = ETCH_ANCHOR_TOP_LEFT;
            backdrop.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            backdrop.width = etch_sizing_percent(1.0f);
            backdrop.height = etch_sizing_percent(1.0f);
            backdrop.align_x = ETCH_ALIGN_X_CENTER;
            backdrop.align_y = ETCH_ALIGN_Y_CENTER;
            backdrop.background = etch_rgba8(0u, 0u, 0u, static_cast<uint8_t>(std::round(pres.opacity * 120.f)));
            backdrop.z_index = (cold && (cold->cflags & CfHasZIndex)) ? cold->z_index : int16_t(200);
            backdrop.pointer_passthrough = pres.exiting;
            etch_begin_box(&backdrop);

            if (modal_anim) {
                auto ml = etch_layer_desc_default();
                ml.opacity = pres.opacity;
                ml.scale = {mscale, mscale};
                ml.translate = {0.f, (1.f - pres.opacity) * pres_exit_y};
                ml.animating = true;
                etch_push_layer(&ml);
            }
            auto card = etch_box_desc_default();
            card.axis = ETCH_AXIS_COL;
            card.width = etch_sizing_fixed(460.f);
            card.height = etch_sizing_fit(0.f, 0.f);
            card.background = theme.bg_elevated;
            card.border_color = theme.border_control.a ? theme.border_control : theme.border_subtle;
            card.border_width = 1.f;
            card.radius = etch_corners_all(theme.radius_panel_px);
            card.continuous_corners = true;
            card.elevation = ETCH_ELEVATION_XL;
            card.top_rim_alpha = dark ? 0.08f : 0.0f;
            inlay_ui_populate_box_desc(s, st, theme, card_id, card, use_layer);
            if (max_modal_w > 0.f && card.width.kind == ETCH_SIZING_FIXED && card.width.value > max_modal_w) {
                card.width.value = max_modal_w;
            }
            card.attach_to = ETCH_ATTACH_NONE;
            if (pres.exiting) card.pointer_passthrough = true;
            etch_begin_box(&card);
            if (!pres.exiting) etch_begin_focus_scope(card_id, true);
            {
                const uint8_t modal_parent_consumed = ext(s)->child_consumed_mask;
                const uint8_t modal_parent_bubbled = ext(s)->child_bubbled_mask;
                ext(s)->child_consumed_mask = 0u;
                ext(s)->child_bubbled_mask = 0u;
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = (card.axis == ETCH_AXIS_COL);
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    inlay_ui_draw_node(s, at, card_id, theme, events);
                }
                s->draw_parent_col = prev_col;
                ext(s)->child_consumed_mask = static_cast<uint8_t>(modal_parent_consumed | ext(s)->child_consumed_mask);
                ext(s)->child_bubbled_mask = modal_parent_bubbled;
            }
            if (!pres.exiting) etch_end_focus_scope();
            etch_end_box();
            if (modal_anim) etch_pop_layer();
            etch_end_box();

            if (!pres.exiting && has_event(st.action, st.handler)) {
                if (etch_back_button_pressed(s->etch)) {
                    inlay_ui_set_overlay_back(events, inlay_ui_slice(s, st.action), st.handler, backdrop.z_index);
                }
                const bool esc = etch_key_pressed(SDLK_ESCAPE, false);
                const bool outside_click = etch_clicked(backdrop_id) && !etch_hovered(card_id);
                if (esc || outside_click) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, ETCH_STR_LIT("false"));
                    if (esc) ext(s)->child_consumed_mask |= ConsumeEscape;
                }
            }
        } else {
            if (modal_anim) {
                auto ml = etch_layer_desc_default();
                ml.opacity = pres.opacity;
                ml.scale = {mscale, mscale};
                ml.translate = {0.f, (1.f - pres.opacity) * pres_exit_y};
                ml.animating = true;
                etch_push_layer(&ml);
            }
            auto m = etch_modal_desc_default();
            bool open = true;
            m.id = id;
            m.open = &open;
            m.title = inlay_ui_frame_text(s, n.text);
            if ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f) {
                m.width_px = st.w_val;
            }
            if (max_modal_w > 0.f && m.width_px > max_modal_w) {
                m.width_px = max_modal_w;
            }
            if (has_sizing_override(s, st, cold, true)) {
                m.height = inlay_ui_resolve_sizing(s, st, cold, true, m.height);
            }
            if (st.bg.set) m.background = inlay_ui_resolve_color(st.bg, theme, m.background);
            if (st.border_color.set) m.border_color = inlay_ui_resolve_color(st.border_color, theme, m.border_color);
            if (st.flags & NfRadiusSet) m.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_panel_px);
            if (cold && (cold->cflags & CfHasZIndex)) m.z_index = cold->z_index;
            if (etch_begin_modal(&m)) {
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = true;
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    inlay_ui_draw_node(s, at, id, theme, events);
                }
                s->draw_parent_col = prev_col;
                etch_end_modal();
            } else if (!open && !pres.exiting) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, ETCH_STR_LIT("false"));
            }
            if (modal_anim) etch_pop_layer();
        }
    } else if (n.kind == INLAY_UI_TOOLTIP) {
        auto box = etch_box_desc_default();
        box.id = id;
        box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        box.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fit(0.f, 0.f));
        box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fit(0.f, 0.f));
        if (st.flags & NfHasGap) box.gap = st.gap;
        if (cold && (cold->cflags & CfHasMargin)) box.margin = cold->margin;
        if (st.flags & NfHasAlignSelf) box.align_self = static_cast<EtchAlignSelf>(st.align_self);
        etch_begin_box(&box);
        {
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                inlay_ui_draw_node(s, at, id, theme, events);
            }
            s->draw_parent_col = prev_col;
        }
        etch_end_box();
        if (n.text.length > 0u) etch_set_tooltip_text(id, inlay_ui_frame_text(s, n.text));
    } else if (n.kind == INLAY_UI_SPLIT) {
        auto sp = etch_split_desc_default();
        sp.id = id;
        sp.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        sp.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
        sp.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(0.f, 0.f));
        const bool has_min = (st.flags2 & Nf2HasMin) != 0u && cold != nullptr;
        const bool has_max = (st.flags2 & Nf2HasMax) != 0u && cold != nullptr;
        float ratio = (st.flags2 & Nf2HasValue) ? st.value : 0.5f;
        const float min_r = has_min ? std::fmin(0.95f, std::fmax(0.02f, cold->min_val)) : 0.0f;
        const float max_r = has_max ? std::fmin(0.98f, std::fmax(0.05f, cold->max_val)) : 1.0f;
        if (has_min && ratio < min_r) ratio = min_r;
        if (has_max && ratio > max_r) ratio = max_r;
        ratio = std::fmin(0.98f, std::fmax(0.02f, ratio));
        sp.default_ratio = ratio;
        if (extra) {
            if (extra->flags & CefSplitHasDividerSz) sp.divider_size_px = extra->aux_f0;
            if (extra->flags & CefSplitHasDividerHit) sp.divider_hit_px = extra->aux_f1;
            if (extra->flags & CefSplitHideGrip) sp.show_grip = false;
        }

        // Programmatic ratio sync without clobbering user drags or triggering idle redraws.
        SplitSyncEntry* sync = find_or_add_split_sync(s, id, ratio);
        if ((st.flags2 & Nf2HasValue) && std::fabs(ratio - sync->last_prop_ratio) > 1e-4f) {
            sync->last_prop_ratio = ratio;
            if (std::fabs(etch_split_ratio(id) - ratio) > 1e-4f) {
                etch_set_split_ratio(id, ratio);
                sync->last_live_ratio = ratio;
            }
        }

        if (has_min || has_max) {
            const auto prev_b = etch_element_bounds(id);
            const float span = (sp.axis == ETCH_AXIS_ROW)
                ? (prev_b.w > 1.f ? prev_b.w : (st.w_kind == uint8_t(ETCH_SIZING_FIXED) ? st.w_val : 0.f))
                : (prev_b.h > 1.f ? prev_b.h : (st.h_kind == uint8_t(ETCH_SIZING_FIXED) ? st.h_val : 0.f));
            const float avail = span - sp.divider_size_px;
            if (avail > 1.f) {
                if (has_min) sp.min_first_px = std::fmax(0.f, min_r * avail);
                if (has_max) sp.min_second_px = std::fmax(0.f, (1.f - max_r) * avail);
            } else {
                if (has_min) sp.min_first_px = 0.f;
                if (has_max) sp.min_second_px = 0.f;
            }
        }
        const EtchSplitResult res = etch_begin_split(&sp);
        {
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = true;
            const uint32_t first = n.first_child;
            if (first != INLAY_UI_NONE) inlay_ui_draw_node(s, first, id, theme, events);
            etch_split_second();
            const uint32_t second = first != INLAY_UI_NONE ? s->tree.nodes[first].next_sibling : INLAY_UI_NONE;
            if (second != INLAY_UI_NONE) inlay_ui_draw_node(s, second, id, theme, events);
            s->draw_parent_col = prev_col;
        }
        etch_end_split();

        if (std::fabs(res.ratio - sync->last_live_ratio) > 1e-4f) {
            sync->last_live_ratio = res.ratio;
            if (has_event(st.action, st.handler)) {
                char buf[32] = {};
                const int len = std::snprintf(buf, sizeof(buf), "%.6g", double(res.ratio));
                if (len > 0) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                         inlay_ui_frame_text(s, {buf, uint32_t(len), false}));
                }
            }
        }
    } else if (n.kind == INLAY_UI_MATH) {
        const EtchStr copied = inlay_ui_frame_text(s, n.text);
        const float font_px =
            std::fmin(256.f, std::fmax(6.f, (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 18.f));
        const EtchColor fg = st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.text_primary)
                                          : theme.text_primary;
        InlayMathPrepared prep = {};
        const bool ok = copied.length > 0u &&
                        inlay_math_prepare(copied, font_px, (st.flags & NfDisplayMath) != 0u, &prep);
        auto box = etch_box_desc_default();
        if (ok) {
            const float pad_w = (st.flags & NfHasPadding) ? (st.padding.left + st.padding.right) : 0.f;
            const float pad_h = (st.flags & NfHasPadding) ? (st.padding.top + st.padding.bottom) : 0.f;
            box.width = etch_sizing_fixed(std::fmax(1.f, prep.metrics.width + pad_w));
            box.height = etch_sizing_fixed(std::fmax(1.f, prep.metrics.height + pad_h));
        }
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (!box.pointer_passthrough && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        }
        etch_begin_box(&box);
        if (ok) {
            auto* payload = static_cast<UiMathDraw*>(
                etch_frame_arena_alloc(s->etch, sizeof(UiMathDraw), alignof(UiMathDraw)));
            if (payload) {
                *payload = {
                    prep, fg, box.padding,
                    static_cast<EtchAlignX>(st.align_x),
                    static_cast<EtchAlignY>(st.align_y),
                    (st.flags & NfHasAlignX) != 0u,
                    (st.flags & NfHasAlignY) != 0u
                };
                etch_draw_after_layout(draw_ui_math, payload, false);
            }
        } else if (copied.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_size_px = font_px;
            td.color = fg;
            etch_text(copied, &td);
        }
        etch_end_box();
    } else if (n.kind == INLAY_UI_DIAGRAM) {
        const EtchStr copied = inlay_ui_frame_text(s, n.text);
        auto ddesc = inlay_diagram_desc_default();
        ddesc.font_size_px =
            std::fmin(64.f, std::fmax(8.f, (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 14.f));
        const float pad_w = (st.flags & NfHasPadding) ? (st.padding.left + st.padding.right) : 0.f;
        const float pad_h = (st.flags & NfHasPadding) ? (st.padding.top + st.padding.bottom) : 0.f;
        const bool fixed_w = (st.flags2 & Nf2WExplicit) != 0u && st.w_kind == uint8_t(ETCH_SIZING_FIXED);
        const bool flex_w = (st.flags2 & Nf2WExplicit) != 0u &&
                            (st.w_kind == uint8_t(ETCH_SIZING_GROW) || st.w_kind == uint8_t(ETCH_SIZING_PERCENT));
        if (fixed_w && st.w_val > pad_w) {
            ddesc.max_width_px = st.w_val - pad_w;
        } else if (cold && cold->w_max > pad_w) {
            ddesc.max_width_px = cold->w_max - pad_w;
        } else if (flex_w) {
            const auto prev_b = etch_element_bounds(id);
            if (prev_b.w > pad_w + 16.f) {
                ddesc.max_width_px = prev_b.w - pad_w;
            } else if (prev_b.w <= 0.f) {
                etch_request_redraw(s->etch);
            }
        }
        InlayDiagramMeta meta = {};
        const auto res = copied.length > 0u ? inlay_diagram_layout_ex(copied, &ddesc, &meta)
                                            : InlayDiagramResult{};
        auto box = etch_box_desc_default();
        if (res.valid) {
            box.width = etch_sizing_fixed(std::fmax(1.f, res.width + pad_w));
            box.height = etch_sizing_fixed(std::fmax(1.f, res.height + pad_h));
        }
        if (flex_w) box.clip_children = true;
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (!box.pointer_passthrough && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        }
        etch_begin_box(&box);
        if (res.valid) {
            auto dbox = etch_box_desc_default();
            dbox.width = etch_sizing_fixed(std::fmax(1.f, res.width));
            dbox.height = etch_sizing_fixed(std::fmax(1.f, res.height));
            etch_begin_box(&dbox);
            auto* payload = static_cast<UiDiagramDraw*>(
                etch_frame_arena_alloc(s->etch, sizeof(UiDiagramDraw), alignof(UiDiagramDraw)));
            if (payload) {
                *payload = {res, meta, ddesc};
                etch_draw_after_layout(draw_ui_diagram, payload, false);
            }
            etch_end_box();
        } else if (copied.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_size_px = ddesc.font_size_px;
            td.color = theme.text_muted;
            etch_text(copied, &td);
        }
        etch_end_box();
    } else if (n.kind == INLAY_UI_SLOT) {
        SlotBinding* binding = nullptr;
        for (uint32_t i = 0u; i < s->slot_count; ++i) {
            if (inlay_ui_equal(n.text, s->slots[i].name)) {
                binding = &s->slots[i];
                break;
            }
        }
        const EtchStr pjson = (extra && extra->slot_props_json.len > 0u)
            ? inlay_ui_frame_text(s, inlay_ui_slice(s, extra->slot_props_json))
            : EtchStr{};

        auto box = etch_box_desc_default();
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        const auto prev_b = etch_element_bounds(id);

        const bool explicit_w = has_sizing_override(s, st, cold, false);
        const bool explicit_h = has_sizing_override(s, st, cold, true);
        if (binding && binding->measure_callback && (!explicit_w || !explicit_h)) {
            const float pad_x = box.padding.left + box.padding.right;
            const float pad_y = box.padding.top + box.padding.bottom;
            const EtchRect par_b = parent ? etch_element_bounds(parent) : EtchRect{};
            float avail_w = 0.f;
            if (box.width.kind == ETCH_SIZING_FIXED && box.width.value > 0.f) avail_w = std::fmax(0.f, box.width.value - pad_x);
            else if (prev_b.w > 0.f) avail_w = std::fmax(0.f, prev_b.w - pad_x);
            else if (par_b.w > 0.f) avail_w = std::fmax(0.f, par_b.w - pad_x);
            else if (s->last_view_width_px > 0.f) avail_w = std::fmax(0.f, s->last_view_width_px - pad_x);

            float avail_h = 0.f;
            if (box.height.kind == ETCH_SIZING_FIXED && box.height.value > 0.f) avail_h = std::fmax(0.f, box.height.value - pad_y);
            else if (prev_b.h > 0.f) avail_h = std::fmax(0.f, prev_b.h - pad_y);
            else if (par_b.h > 0.f) avail_h = std::fmax(0.f, par_b.h - pad_y);

            EtchVec2 measured = {0.f, 0.f};
            if (binding->measure_callback(s, id, avail_w, avail_h, pjson, &measured, binding->user)) {
                if (!explicit_w && std::isfinite(measured.x) && measured.x > 0.f) {
                    box.width = etch_sizing_fixed(measured.x + pad_x);
                }
                if (!explicit_h && std::isfinite(measured.y) && measured.y > 0.f) {
                    box.height = etch_sizing_fixed(measured.y + pad_y);
                }
            }
        }

        const bool fixed_w = (box.width.kind == ETCH_SIZING_FIXED && box.width.value > 0.f);
        const bool fixed_h = (box.height.kind == ETCH_SIZING_FIXED && box.height.value > 0.f);
        if ((!fixed_w && prev_b.w <= 0.f) || (!fixed_h && prev_b.h <= 0.f)) {
            etch_request_redraw(s->etch);
        }
        float eff_w = fixed_w ? box.width.value : prev_b.w;
        float eff_h = fixed_h ? box.height.value : prev_b.h;
        if (eff_w > 0.f) eff_w = std::fmax(0.f, eff_w - box.padding.left - box.padding.right);
        if (eff_h > 0.f) eff_h = std::fmax(0.f, eff_h - box.padding.top - box.padding.bottom);

        etch_begin_box(&box);
        if (binding) {
            if (binding->a11y_role != ETCH_A11Y_NONE) {
                const EtchStr a11y_lbl = binding->a11y_label[0]
                    ? inlay_ui_frame_text(s, {binding->a11y_label, static_cast<uint32_t>(std::strlen(binding->a11y_label)), false})
                    : inlay_ui_frame_text(s, n.text);
                etch_emit_a11y_node(id, binding->a11y_role, a11y_lbl, {}, 0u, 0u, 0.f, {});
                EtchA11yOverrideDesc ov = {};
                ov.element_id = id;
                ov.role = binding->a11y_role;
                ov.label = a11y_lbl;
                ov.has_role = true;
                ov.has_label = a11y_lbl.length > 0u;
                etch_set_a11y_override(&ov);
            }
            binding->callback(s, id, eff_w, eff_h, pjson, binding->user);
        } else {
            const uint32_t cap = n.text.length + 12u;
            auto* buf = static_cast<char*>(etch_frame_arena_alloc(s->etch, cap, 1u));
            if (buf) {
                const int len = std::snprintf(buf, cap, "[slot: %.*s]", int(n.text.length),
                                              n.text.chars ? n.text.chars : "");
                if (len > 0) {
                    auto td = etch_text_desc_default();
                    td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 12.f;
                    td.color = theme.text_muted;
                    td.wrap = false;
                    etch_text({buf, uint32_t(len), false}, &td);
                }
            }
        }
        etch_end_box();
    } else if (n.kind == INLAY_UI_PROGRESS) {
        const float min_v = ((st.flags2 & Nf2HasMin) && cold) ? cold->min_val : 0.f;
        const float max_v = ((st.flags2 & Nf2HasMax) && cold) ? cold->max_val : 1.f;
        const float denom = max_v - min_v;
        const float raw = (st.flags2 & Nf2HasValue) ? st.value : 0.f;
        float frac = denom > 0.f ? std::fmin(1.f, std::fmax(0.f, (raw - min_v) / denom)) : 0.f;
        const bool animated = extra && (extra->flags & CefProgressAnimated) != 0u;
        const bool indet = extra && (extra->flags & CefProgressIndeterm) != 0u;
        const bool is_ring = extra && (extra->flags & CefProgressRing) != 0u;
        const bool show_pct = extra && (extra->flags & CefProgressShowPercent) != 0u;

        if (animated && !indet) {
            frac = std::fmin(1.f, std::fmax(0.f, etch_spring(
                etch_id_index(id, 0x9B02u), frac, etch_spring_spec_fluid())));
        }

        EtchStr overlay = inlay_ui_frame_text(s, n.text);
        if (!overlay.length && show_pct && !indet) {
            char pbuf[16] = {};
            const int pct = static_cast<int>(std::round(frac * 100.f));
            const int len = std::snprintf(pbuf, sizeof(pbuf), "%d%%", pct);
            if (len > 0) overlay = inlay_ui_frame_text(s, {pbuf, uint32_t(len), false});
        }

        const EtchColor track_col = (cold && cold->track_color.set)
            ? inlay_ui_resolve_color(cold->track_color, theme, theme.surface_subtle)
            : (st.bg.set ? inlay_ui_resolve_color(st.bg, theme, theme.surface_subtle)
                         : theme.surface_subtle);
        const EtchColor fill_col = st.color.set
            ? inlay_ui_resolve_color(st.color, theme, theme.accent)
            : theme.accent;

        if (is_ring) {
            float d = 48.f;
            if ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f) {
                d = st.w_val;
            } else if ((st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val > 0.f) {
                d = st.h_val;
            }
            const float thick = (extra && (extra->flags & CefProgressHasThick))
                ? extra->aux_f0
                : ((st.flags & NfHasBorderWidth) && st.border_width > 0.f
                       ? st.border_width
                       : std::fmax(3.f, std::round(d * 0.11f)));
            constexpr float kTwoPi = 6.28318530718f;
            constexpr float kTopRad = -1.57079632679f;
            float start_a = kTopRad;
            float sweep_a = frac * kTwoPi;
            if (indet) {
                bool reduced = false;
                const float ph = eval_indet_phase(s, id, &reduced);
                start_a = kTopRad + (reduced ? 0.f : ph * kTwoPi);
                sweep_a = 1.85f;
            }

            auto box = etch_box_desc_default();
            box.id = id;
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            box.width = etch_sizing_fixed(d);
            box.height = etch_sizing_fixed(d);
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            if (cold && (cold->cflags & CfHasMargin)) box.margin = cold->margin;
            if (st.flags & NfHasAlignSelf) box.align_self = static_cast<EtchAlignSelf>(st.align_self);
            etch_begin_box(&box);

            auto ring = etch_ring_desc_default();
            ring.center = {d * 0.5f, d * 0.5f};
            ring.radius = std::fmax(2.f, (d - thick) * 0.5f);
            ring.thickness = thick;
            ring.start_angle_rad = start_a;
            ring.sweep_angle_rad = sweep_a;
            ring.color = fill_col;
            ring.track_color = track_col;
            ring.round_caps = true;
            etch_draw_ring(&ring);

            if (overlay.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f
                    ? st.font_size
                    : std::fmax(10.f, std::round(d * 0.24f));
                td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SEMIBOLD);
                td.opentype_flags = ETCH_OT_TABULAR_NUMS;
                td.color = theme.text_primary;
                td.wrap = false;
                etch_text(overlay, &td);
            }
            etch_end_box();
        } else if (indet) {
            bool reduced = false;
            const float ph = eval_indet_phase(s, id, &reduced);
            auto def_pb = etch_progress_bar_desc_default();
            auto track = etch_box_desc_default();
            track.id = id;
            track.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            track.width = has_sizing_override(s, st, cold, false)
                ? inlay_ui_resolve_sizing(s, st, cold, false, def_pb.width)
                : def_pb.width;
            track.height = has_sizing_override(s, st, cold, true)
                ? inlay_ui_resolve_sizing(s, st, cold, true, def_pb.height)
                : def_pb.height;
            track.background = track_col;
            track.radius = (st.flags & NfRadiusSet)
                ? inlay_ui_resolve_corners(st, cold, theme, theme.radius_pill_px)
                : etch_corners_all(theme.radius_pill_px);
            track.clip_children = true;
            track.align_x = ETCH_ALIGN_X_CENTER;
            track.align_y = ETCH_ALIGN_Y_CENTER;
            if (cold && (cold->cflags & CfHasMargin)) track.margin = cold->margin;
            if (st.flags & NfHasFlexGrow) track.flex_grow = st.flex_grow;
            if (st.flags & NfHasAlignSelf) track.align_self = static_cast<EtchAlignSelf>(st.align_self);
            etch_begin_box(&track);
            auto* payload = static_cast<UiIndetBarDraw*>(
                etch_frame_arena_alloc(s->etch, sizeof(UiIndetBarDraw), alignof(UiIndetBarDraw)));
            if (payload) {
                *payload = {ph, fill_col, track.radius, reduced};
                etch_draw_after_layout(draw_ui_indet_bar, payload, false);
            }
            if (overlay.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 11.f;
                td.color = theme.text_primary;
                td.wrap = false;
                etch_text(overlay, &td);
            }
            etch_end_box();
        } else {
            auto pb = etch_progress_bar_desc_default();
            pb.id = id;
            pb.fraction = frac;
            pb.overlay_text = overlay;
            if (has_sizing_override(s, st, cold, false)) {
                pb.width = inlay_ui_resolve_sizing(s, st, cold, false, pb.width);
            }
            if (has_sizing_override(s, st, cold, true)) {
                pb.height = inlay_ui_resolve_sizing(s, st, cold, true, pb.height);
            }
            if (st.flags & NfRadiusSet) {
                pb.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_pill_px);
            }
            if ((cold && cold->track_color.set) || st.bg.set) pb.track_color = track_col;
            if (st.color.set) pb.fill_color = fill_col;
            if ((st.flags & NfHasSize) && st.font_size > 0.f) pb.font_size_px = st.font_size;
            etch_progress_bar(&pb);
        }
    } else if (n.kind == INLAY_UI_SLIDER) {
        auto sl = etch_slider_desc_default();
        sl.min_value = ((st.flags2 & Nf2HasMin) && cold) ? cold->min_val : 0.f;
        sl.max_value = ((st.flags2 & Nf2HasMax) && cold) ? cold->max_val : 1.f;
        if (sl.max_value <= sl.min_value) sl.max_value = sl.min_value + 1.f;
        const bool sl_ctrl = (st.flags2 & Nf2HasValue) != 0u;
        UncontrolledControlSlot* sl_us = sl_ctrl ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
        if (sl_us && !sl_us->initialized) {
            sl_us->initialized = true;
            sl_us->num_val = (extra && (extra->flags2 & Cef2HasDefaultVal)) ? extra->aux_f0 : sl.min_value;
        }
        float val = sl_ctrl ? st.value : (sl_us ? sl_us->num_val : sl.min_value);
        sl.id = id;
        sl.label = inlay_ui_frame_text(s, n.text);
        sl.value = &val;
        sl.step = ((st.flags2 & Nf2HasStep) && cold && cold->step >= 0.f) ? cold->step : 0.f;
        sl.disabled = disabled;
        if (has_sizing_override(s, st, cold, false)) {
            sl.width = inlay_ui_resolve_sizing(s, st, cold, false, sl.width);
        }
        if ((st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val > 0.f) {
            sl.height_px = st.h_val;
        }
        if (st.bg.set) sl.background = inlay_ui_resolve_color(st.bg, theme, sl.background);
        if (cold && cold->track_color.set) {
            sl.track_color = inlay_ui_resolve_color(cold->track_color, theme, sl.track_color);
        }
        if (st.color.set) sl.fill_color = inlay_ui_resolve_color(st.color, theme, sl.fill_color);
        if (etch_slider(&sl)) {
            if (sl_us) sl_us->num_val = val;
            ext(s)->child_consumed_mask |= ConsumeClick;
            if (has_event(st.action, st.handler)) {
                char buf[32] = {};
                const int len = std::snprintf(buf, sizeof(buf), "%.9g", double(val));
                if (len > 0) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler,
                                         inlay_ui_frame_text(s, {buf, uint32_t(len), false}));
                }
            }
        }
        if (ext(s)->active_form && extra && extra->field_name.len > 0u) {
            char buf[32] = {};
            const int len = std::snprintf(buf, sizeof(buf), "%.9g", double(val));
            if (len > 0) {
                (void)inlay_ui_form_push_field(s, ext(s)->active_form, {
                    id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)),
                    inlay_ui_frame_text(s, {buf, uint32_t(len), false}), EtchStr{}, true, true
                });
            }
        }
    } else if (n.kind == INLAY_UI_BADGE) {
        const uint8_t variant = extra ? extra->badge_variant : uint8_t(BadgeDefault);
        const bool has_dot = extra && (extra->flags & CefBadgeDot) != 0u;
        const bool has_content = n.text.length > 0u || n.first_child != INLAY_UI_NONE;
        const BadgeColors bc = resolve_badge_variant(variant, theme, dark);

        if (has_dot && !has_content) {
            auto dot = etch_box_desc_default();
            dot.width = etch_sizing_fixed(8.f);
            dot.height = etch_sizing_fixed(8.f);
            dot.radius = etch_corners_all(4.f);
            dot.background = st.bg.set ? inlay_ui_resolve_color(st.bg, theme, bc.dot)
                           : st.color.set ? inlay_ui_resolve_color(st.color, theme, bc.dot)
                                          : bc.dot;
            inlay_ui_populate_box_desc(s, st, theme, id, dot, use_layer);
            if (!dot.pointer_passthrough && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
                dot.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_box(&dot);
            dispatch_box_interaction(s, st, cold, extra, id, events);
        } else {
            auto box = etch_box_desc_default();
            box.padding = etch_padding_xy(7.f, 2.5f);
            box.gap = 5.f;
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.background = bc.bg;
            box.border_color = bc.border;
            box.border_width = st.border_color.set ? 1.f : bc.border_w;
            box.radius = etch_corners_all(theme.radius_small_px);
            if ((st.flags & NfClickable) != 0u && !disabled) box.focusable = true;
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (!box.pointer_passthrough && !box.focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);

            const EtchColor fg = resolve_live_text_color(s, st, cold, id, theme, bc.fg);
            const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 12.f;
            const uint16_t font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MEDIUM);
            const uint32_t ot = (cold && (cold->cflags & CfHasOpenType)) ? cold->opentype_flags : 0u;

            if (has_dot) {
                auto dot = etch_box_desc_default();
                dot.width = etch_sizing_fixed(6.f);
                dot.height = etch_sizing_fixed(6.f);
                dot.radius = etch_corners_all(3.f);
                dot.background = st.color.set ? fg : bc.dot;
                etch_box(&dot);
            }
            if (n.text.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = font_px;
                td.font_id = font_id;
                td.color = fg;
                td.wrap = false;
                td.opentype_flags = ot;
                etch_text(inlay_ui_frame_text(s, n.text), &td);
            }
            const uint8_t bdg_parent_consumed = ext(s)->child_consumed_mask;
            const uint8_t bdg_parent_bubbled = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = 0u;
            ext(s)->child_bubbled_mask = 0u;
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (is_plain_text_child(s, at)) {
                    auto td = etch_text_desc_default();
                    td.font_size_px = font_px;
                    td.font_id = font_id;
                    td.color = fg;
                    td.wrap = false;
                    td.opentype_flags = ot;
                    etch_text(inlay_ui_frame_text(s, s->tree.nodes[at].text), &td);
                } else {
                    inlay_ui_draw_node(s, at, id, theme, events);
                }
            }
            s->draw_parent_col = prev_col;
            etch_end_box();
            const uint8_t bdg_desc_consumed = ext(s)->child_consumed_mask;
            const uint8_t bdg_desc_bubbled = ext(s)->child_bubbled_mask;
            ext(s)->child_consumed_mask = static_cast<uint8_t>(bdg_parent_consumed | bdg_desc_consumed);
            ext(s)->child_bubbled_mask = static_cast<uint8_t>(bdg_parent_bubbled | bdg_desc_bubbled);
            dispatch_box_interaction(s, st, cold, extra, id, events, bdg_desc_consumed, bdg_desc_bubbled);
        }
    } else if (n.kind == INLAY_UI_DIVIDER) {
        auto box = etch_box_desc_default();
        box.id = id;
        box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        if ((st.flags & NfColumn) == 0u) {
            box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
            box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(1.f));
        } else {
            box.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fixed(1.f));
            box.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(0.f, 0.f));
        }
        if (cold && (cold->cflags & CfHasMargin)) box.margin = cold->margin;
        box.background = st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.border_line)
                       : st.bg.set    ? inlay_ui_resolve_color(st.bg, theme, theme.border_line)
                                      : theme.border_line;
        if ((st.flags & NfHasOpacity) && !use_layer) box.opacity = st.opacity;
        if (cold && (cold->cflags & CfHasBlendMode)) box.blend_mode = cold->blend_mode;
        etch_box(&box);
    } else if (n.kind == INLAY_UI_IMAGE) {
        InlayImageResult resolved = {};
        const bool has_resolved = !(st.flags2 & Nf2HasSprite) && cold && cold->src.len > 0u &&
            inlay_ui_resolve_image(s, n.text, inlay_ui_slice(s, cold->src), &resolved) &&
            std::isfinite(resolved.width_px) && std::isfinite(resolved.height_px) &&
            resolved.width_px > 0.f && resolved.height_px > 0.f;
        if (((st.flags2 & Nf2HasSprite) && cold && cold->sprite_id != ETCH_INVALID_SPRITE) || has_resolved) {
            auto img = etch_image_desc_default();
            img.id = id;
            if (has_resolved) {
                img.texture = resolved.texture;
                img.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fixed(resolved.width_px));
                img.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(resolved.height_px));
                if (resolved.radius_px > 0.f && !(st.flags & NfRadiusSet)) {
                    img.radius = etch_corners_all(resolved.radius_px);
                }
            } else {
                img.sprite_id = cold->sprite_id;
                img.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fit(0.f, 0.f));
                img.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fit(0.f, 0.f));
            }
            if (st.flags & NfRadiusSet) img.radius = inlay_ui_resolve_corners(st, cold, theme, 0.f);
            if (st.color.set) img.tint = inlay_ui_resolve_color(st.color, theme, etch_color_white(255u));
            if (st.border_color.set) img.border_color = inlay_ui_resolve_color(st.border_color, theme, {});
            if (st.flags & NfHasBorderWidth) img.border_width = std::fmax(0.f, st.border_width);
            if (cold->cflags & CfHasAspectRatio) img.aspect_ratio = cold->aspect_ratio;
            if (cold->col_span > 1u) img.grid_col_span = cold->col_span;
            if (cold->cflags & CfHasContinuousCorners) {
                img.continuous_corners = (cold->cflags & CfContinuousCorners) != 0u;
            } else if (has_resolved) {
                img.continuous_corners = true;
            }
            if (cold->cflags & CfHasBlendMode) img.blend_mode = cold->blend_mode;
            img.fit = static_cast<EtchImageFit>(st.image_fit);
            etch_image(&img);
            dispatch_box_interaction(s, st, cold, extra, id, events);
        } else if ((st.flags2 & Nf2HasIcon) && st.icon_id != ETCH_INVALID_ICON) {
            const bool img_ic_passthrough = cold && (cold->cflags & CfPointerPassthrough) != 0u;
            const bool img_ic_interactive = !img_ic_passthrough && inlay_ui_node_captures_pointer(s, st, cold, extra);
            const float sz = ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f)
                ? st.w_val
                : ((st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 24.f);
            auto box = etch_box_desc_default();
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.width = etch_sizing_fit(0.f, 0.f);
            box.height = etch_sizing_fit(0.f, 0.f);
            if ((st.flags & NfClickable) != 0u && !disabled && !img_ic_passthrough) box.focusable = true;
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (!box.pointer_passthrough && !box.focusable && !img_ic_interactive) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);
            auto ic = etch_icon_desc_default();
            ic.icon_id = st.icon_id;
            ic.size_px = sz;
            ic.color = resolve_live_text_color(s, st, cold, id, theme, theme.text_primary);
            if (extra && (extra->flags & CefIconHasSecondaryCol) && extra->color_a.set) {
                ic.secondary_color = inlay_ui_resolve_color(extra->color_a, theme, ic.color);
            }
            etch_icon(&ic);
            etch_end_box();
            dispatch_box_interaction(s, st, cold, extra, id, events);
        } else {
            auto box = etch_box_desc_default();
            box.width = etch_sizing_fixed(64.f);
            box.height = etch_sizing_fixed(64.f);
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.background = theme.surface_subtle;
            box.border_width = 1.f;
            box.border_color = theme.border_subtle;
            box.radius = etch_corners_all(theme.radius_small_px);
            if ((st.flags & NfClickable) != 0u && !disabled) box.focusable = true;
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (!box.pointer_passthrough && !box.focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);
            const EtchStr label = n.text.length > 0u ? n.text
                                : (cold && cold->src.len > 0u ? inlay_ui_slice(s, cold->src) : EtchStr{});
            if (label.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 12.f;
                td.color = st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.text_muted)
                                        : theme.text_muted;
                td.wrap = false;
                etch_text(inlay_ui_frame_text(s, label), &td);
            }
            etch_end_box();
            dispatch_box_interaction(s, st, cold, extra, id, events);
        }
    } else if (n.kind == INLAY_UI_ICON || n.kind == INLAY_UI_SVG) {
        const uint16_t icon_id = inlay_ui_resolve_icon_id(s, st, cold);
        const float sz = ((st.flags2 & Nf2WExplicit) && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val > 0.f)
            ? st.w_val
            : ((st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 16.f);
        const EtchColor fg = resolve_live_text_color(s, st, cold, id, theme, theme.text_primary);
        const bool icon_passthrough = cold && (cold->cflags & CfPointerPassthrough) != 0u;
        const bool icon_interactive = !icon_passthrough && inlay_ui_node_captures_pointer(s, st, cold, extra);
        if (icon_id != ETCH_INVALID_ICON || st.bg.set || st.border_color.set ||
            (st.flags & (NfHasPadding | NfHasBorderWidth | NfRadiusSet | NfHasAlignSelf)) != 0u) {
            auto box = etch_box_desc_default();
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.width = etch_sizing_fit(0.f, 0.f);
            box.height = etch_sizing_fit(0.f, 0.f);
            if ((st.flags & NfClickable) != 0u && !disabled && !icon_passthrough) box.focusable = true;
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (!box.pointer_passthrough && !box.focusable && !icon_interactive) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);
            if (icon_id != ETCH_INVALID_ICON) {
                auto ic = etch_icon_desc_default();
                ic.icon_id = icon_id;
                ic.size_px = sz;
                ic.color = fg;
                if (extra && (extra->flags & CefIconHasSecondaryCol) && extra->color_a.set) {
                    ic.secondary_color = inlay_ui_resolve_color(extra->color_a, theme, fg);
                }
                etch_icon(&ic);
            }
            etch_end_box();
            dispatch_box_interaction(s, st, cold, extra, id, events);
        }
    } else if (n.kind == INLAY_UI_KBD) {
        auto box = etch_box_desc_default();
        box.axis = ETCH_AXIS_ROW;
        box.align_x = ETCH_ALIGN_X_CENTER;
        box.align_y = ETCH_ALIGN_Y_CENTER;
        box.width = etch_sizing_fit(0.f, 0.f);
        box.height = etch_sizing_fit(0.f, 0.f);
        box.padding = {5.f, 5.f, 1.5f, 2.f};
        box.background = dark ? theme.surface_control : theme.bg_elevated;
        box.border_color = theme.border_control.a ? theme.border_control : theme.border_subtle;
        box.border_sides = {1.f, 1.f, 1.f, 2.f};
        box.radius = etch_corners_all(5.f);
        box.continuous_corners = true;
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (!box.pointer_passthrough && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        }
        etch_begin_box(&box);
        if (n.text.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MONO);
            td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 11.f;
            td.color = resolve_live_text_color(s, st, cold, id, theme, theme.text_secondary);
            td.wrap = false;
            etch_text(inlay_ui_frame_text(s, n.text), &td);
        }
        etch_end_box();
        dispatch_box_interaction(s, st, cold, extra, id, events);
    } else {
        // INLAY_UI_TEXT (plus standalone INLAY_UI_SPAN / INLAY_UI_LINK)
        const InheritedTextStyle* inh = inlay_ui_current_text_inherit(s);
        const bool text_captures_pointer = n.kind == INLAY_UI_LINK ||
            inlay_ui_node_captures_pointer(s, st, cold, extra);
        const bool text_has_hover = cold && has_event(cold->on_hover_action, cold->on_hover_handler);
        const bool text_interactive = text_captures_pointer || text_has_hover;
        const bool need_wrapper = text_interactive ||
            (cold && ((cold->cflags3 & Cf3MobileLayout) != 0u || (cold->cflags & CfHasMargin) != 0u ||
                      (cold->cflags2 & (Cf2HasInsets | Cf2HasHeroId)) != 0u ||
                      ((cold->cflags3 & Cf3HasPositionMode) != 0u && cold->position_mode != uint8_t(ETCH_POSITION_FLOW)))) ||
            (st.flags & (NfHasFlexGrow | NfHasAlignSelf)) != 0u ||
            (st.flags2 & (Nf2WExplicit | Nf2HExplicit)) != 0u;
        const uint32_t text_elem_id = (need_wrapper && text_interactive) ? etch_id_index(id, 0x7E02u) : id;
        if (need_wrapper) {
            auto wbox = etch_box_desc_default();
            wbox.id = text_interactive ? id : etch_id_index(id, 0x7E01u);
            if (!disabled && cold && has_event(cold->on_focus_action, cold->on_focus_handler)) wbox.focusable = true;
            if (cold && (cold->cflags & CfPointerPassthrough) != 0u) {
                wbox.hitbox_behavior = ETCH_HITBOX_PASSTHROUGH;
            } else if (!text_captures_pointer) {
                wbox.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            const bool fg = (st.flags & NfHasFlexGrow) != 0u && st.flex_grow > 0.f;
            const EtchSizing def_w = (fg && !s->draw_parent_col) ? etch_sizing_grow(0.f, 0.f) : etch_sizing_fit(0.f, 0.f);
            const EtchSizing def_h = (fg && s->draw_parent_col) ? etch_sizing_grow(0.f, 0.f) : etch_sizing_fit(0.f, 0.f);
            wbox.width = inlay_ui_resolve_sizing(s, st, cold, false, def_w);
            wbox.height = inlay_ui_resolve_sizing(s, st, cold, true, def_h);
            if (cold) {
                if (cold->cflags & CfHasMargin) wbox.margin = cold->margin;
                if (cold->cflags3 & (Cf3SafePadding | Cf3KeyboardPadBottom)) wbox.padding = st.padding;
                inlay_ui_apply_mobile_insets(s, cold->cflags3, wbox.padding, wbox.margin);
            }
            if (cold && (cold->cflags3 & Cf3HasPositionMode)) {
                wbox.position_mode = static_cast<EtchPositionMode>(cold->position_mode);
                if (wbox.position_mode != ETCH_POSITION_FLOW) {
                    wbox.z_index = (cold->cflags & CfHasZIndex) ? cold->z_index : 0;
                }
            }
            if (cold && (cold->cflags3 & Cf3ScrollWithParent)) wbox.absolute_scrolls_with_parent = true;
            if (cold && (cold->cflags2 & Cf2HasInsets)) wbox.insets = cold->insets;
            if (cold && (cold->cflags2 & Cf2HasHeroId)) wbox.hero_id = cold->hero_id;
            if (st.flags & NfHasFlexGrow) wbox.flex_grow = st.flex_grow;
            if (st.flags & NfHasAlignSelf) wbox.align_self = static_cast<EtchAlignSelf>(st.align_self);
            etch_begin_box(&wbox);
        }

        const float eff_fs = (st.flags & NfHasSize) ? st.font_size
                           : ((inh && inh->has_font_size) ? inh->font_size : st.font_size);
        const uint16_t eff_fid = (st.flags & NfHasFontId) ? st.font_id
                               : ((inh && inh->has_font_id) ? inh->font_id : uint16_t(ETCH_FONT_SANS));
        const EtchColor base_col = resolve_live_text_color(
            s, st, cold, id, theme, (n.kind == INLAY_UI_LINK) ? theme.accent : theme.text_primary);
        const float eff_lh = (cold && (cold->cflags & CfHasLineHeight)) ? cold->line_height
                           : ((inh && inh->has_line_height) ? inh->line_height : 0.f);
        const float eff_ls = (cold && (cold->cflags & CfHasLetterSpacing)) ? cold->letter_spacing
                           : ((inh && inh->has_letter_spacing) ? inh->letter_spacing : 0.f);

        bool span_clicked = false;
        uint8_t span_bubbled = 0u;
        if ((st.flags2 & Nf2RichInline) != 0u && n.first_child != INLAY_UI_NONE) {
            constexpr uint32_t kMaxRichSpans = 128u;
            constexpr uint32_t kMaxClickableSpans = 64u;
            auto* spans = static_cast<EtchTextSpan*>(
                etch_frame_arena_alloc(s->etch, size_t(kMaxRichSpans) * sizeof(EtchTextSpan), alignof(EtchTextSpan)));
            ClickableSpanRef clickables[kMaxClickableSpans] = {};
            if (spans) {
                RichSpanCollectCtx rctx = {
                    s, theme, dark, spans, 0u, kMaxRichSpans, clickables, 0u, kMaxClickableSpans
                };
                InlineStyleState root_ist = {};
                root_ist.color = base_col;
                root_ist.font_size = eff_fs;
                root_ist.font_id = eff_fid;
                root_ist.letter_spacing = eff_ls;
                root_ist.underline = (n.kind == INLAY_UI_LINK);
                root_ist.disabled = disabled;
                root_ist.click_node_idx = INLAY_UI_NONE;
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    collect_rich_spans_rec(rctx, at, id, root_ist, 0u);
                }
                if (rctx.span_count > 0u) {
                    auto rtd = etch_rich_text_desc_default();
                    rtd.id = text_elem_id;
                    rtd.color = base_col;
                    rtd.font_size_px = eff_fs;
                    rtd.font_id = eff_fid;
                    if (eff_lh > 0.f) rtd.line_height_px = eff_lh;
                    rtd.letter_spacing = eff_ls;
                    if (st.flags & NfHasAlignX) rtd.align_x = static_cast<EtchAlignX>(st.align_x);
                    rtd.wrap = (st.flags & NfHasWrap) ? ((st.flags & NfWrapFlag) != 0u) : true;
                    if (st.flags & NfEllipsis) rtd.ellipsis = true;
                    if (st.max_lines > 0u) rtd.max_lines = st.max_lines;
                    if ((extra && (extra->flags & CefTextSelectable)) || ext(s)->selection_group_depth > 0u) {
                        rtd.selectable = true;
                    }
                    if (extra && extra->color_a.set) {
                        rtd.selection_color = inlay_ui_resolve_color(extra->color_a, theme, theme.selection);
                    }
                    etch_text_spans(rctx.spans, rctx.span_count, &rtd);
                    for (uint32_t ci = 0u; ci < rctx.clickable_count; ++ci) {
                        const uint32_t sp_id = rctx.clickables[ci].span_id;
                        const uint32_t sp_ni = rctx.clickables[ci].node_idx;
                        const uint32_t click_ni = rctx.clickables[ci].click_node_idx;
                        const bool sp_hoverable = rctx.clickables[ci].hoverable;
                        const auto& sp_st = s->tree.styles[sp_ni];
                        if ((st.flags & NfDisabled) != 0u || (sp_st.flags & NfDisabled) != 0u) continue;
                        const ColdVisualStyle* sp_c = inlay_ui_get_cold(s, sp_st);
                        if (sp_hoverable) {
                            dispatch_hover_focus(s, sp_c, sp_id, events);
                        }
                        const bool sp_clickable = (click_ni != INLAY_UI_NONE) &&
                                                  (s->tree.styles[click_ni].flags & NfDisabled) == 0u;
                        if (etch_hovered(sp_id)) {
                            if (sp_c && (sp_c->cflags & CfHasCursor)) {
                                etch_set_cursor(sp_c->cursor);
                            } else if (sp_clickable) {
                                etch_set_cursor(ETCH_CURSOR_HAND);
                            }
                        }
                        if (sp_clickable) {
                            if (etch_clicked(sp_id)) {
                                const auto& cl_st = s->tree.styles[click_ni];
                                const ColdVisualStyle* cl_c = inlay_ui_get_cold(s, cl_st);
                                if (has_event(cl_st.action, cl_st.handler)) {
                                    EtchStr payload = ETCH_STR_LIT("null");
                                    if (cl_c && (cl_c->cflags2 & Cf2HasLabelStr) && cl_c->label_str.len > 0u) {
                                        const EtchStr href = inlay_ui_slice(s, cl_c->label_str);
                                        payload = input_json(s->etch, href.chars, href.length);
                                    }
                                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, cl_st.action),
                                                         cl_st.handler, payload, true);
                                    ext(s)->child_consumed_mask |= ConsumeClick;
                                    span_clicked = true;
                                }
                            }
                        } else {
                            if (etch_clicked(sp_id)) span_bubbled |= ConsumeClick;
                            if (etch_double_clicked(sp_id)) span_bubbled |= ConsumeDblClick;
                            if (etch_right_clicked(sp_id)) span_bubbled |= ConsumeRClick;
                        }
                    }
                }
            }
        } else {
            auto td = etch_text_desc_default();
            td.id = text_elem_id;
            td.font_size_px = eff_fs;
            td.color = base_col;
            td.font_id = eff_fid;
            if (st.flags & NfHasWrap) td.wrap = (st.flags & NfWrapFlag) != 0u;
            if (eff_lh > 0.f) td.line_height_px = eff_lh;
            if (eff_ls != 0.f) td.letter_spacing = eff_ls;
            if (cold && (cold->cflags & CfHasOpenType)) td.opentype_flags = cold->opentype_flags;
            if (st.flags & NfHasAlignX) td.align_x = static_cast<EtchAlignX>(st.align_x);
            if (st.flags & NfEllipsis) td.ellipsis = true;
            if (st.max_lines > 0u) td.max_lines = st.max_lines;
            if ((extra && (extra->flags & CefTextSelectable)) || ext(s)->selection_group_depth > 0u) {
                td.selectable = true;
            }
            if (extra && extra->color_a.set) {
                td.selection_color = inlay_ui_resolve_color(extra->color_a, theme, theme.selection);
            }
            etch_text(inlay_ui_frame_text(s, n.text), &td);
        }

        if (need_wrapper) etch_end_box();
        if (!span_clicked && text_interactive) {
            dispatch_box_interaction(s, st, cold, extra, id, events, 0u, span_bubbled);
        } else if (!span_clicked && span_bubbled != 0u) {
            ext(s)->child_bubbled_mask |= span_bubbled;
        }
        if (cold && (cold->cflags & CfHasCursor) && etch_hovered(id)) {
            etch_set_cursor(cold->cursor);
        }
    }
    } // !inlay_ui_is_ext_widget

    if (pushed_text_inherit && ext(s)->text_inherit_depth > 0u) {
        --ext(s)->text_inherit_depth;
    }
    if (pushed_group && ext(s)->group_depth > 0u) {
        --ext(s)->group_depth;
    }
    if (pushed_fw && ext(s)->focus_within_depth > 0u) {
        const auto fw_top = ext(s)->focus_within_stack[--ext(s)->focus_within_depth];
        if (fw_slot && fw_slot->focused_within != fw_top.any_descendant_focused) {
            fw_slot->focused_within = fw_top.any_descendant_focused;
            etch_request_redraw(s->etch);
        }
    }
    ext(s)->cur_node_focus_within = prev_focus_within;

    if (extra && (extra->flags2 & Cef2HasA11y) != 0u) {
        EtchA11yOverrideDesc aov = {};
        aov.element_id = id;
        if (extra->has_a11y_role) {
            aov.role = static_cast<EtchA11yRole>(extra->a11y_role);
            aov.has_role = true;
        }
        const EtchStr albl = inlay_ui_slice(s, extra->a11y_label);
        const EtchStr adesc = inlay_ui_slice(s, extra->a11y_description);
        if (albl.length > 0u) {
            aov.label = inlay_ui_frame_text(s, albl);
            aov.has_label = true;
        }
        if (adesc.length > 0u) {
            const bool has_live_value =
                n.kind == INLAY_UI_INPUT || n.kind == INLAY_UI_SLIDER || n.kind == INLAY_UI_PROGRESS ||
                n.kind == INLAY_UI_CODE_EDITOR || n.kind == INLAY_UI_COMBOBOX || n.kind == INLAY_UI_SELECT ||
                n.kind == INLAY_UI_TOGGLE || n.kind == INLAY_UI_CHECKBOX;
            if (!has_live_value) {
                aov.value_text = inlay_ui_frame_text(s, adesc);
                aov.has_value_text = true;
            } else {
                EtchStr base_lbl = albl;
                if (base_lbl.length == 0u) {
                    if (n.text.length > 0u && n.kind != INLAY_UI_INPUT && n.kind != INLAY_UI_CODE_EDITOR) {
                        base_lbl = n.text;
                    } else if (cold && cold->label_str.len > 0u) {
                        base_lbl = inlay_ui_slice(s, cold->label_str);
                    } else if (cold && cold->placeholder.len > 0u) {
                        base_lbl = inlay_ui_slice(s, cold->placeholder);
                    } else if (extra->field_name.len > 0u) {
                        base_lbl = inlay_ui_slice(s, extra->field_name);
                    }
                }
                if (base_lbl.length > 0u) {
                    const uint32_t comb_len = base_lbl.length + 3u + adesc.length;
                    if (auto* buf = static_cast<char*>(etch_frame_arena_alloc(s->etch, comb_len, 1u))) {
                        std::memcpy(buf, base_lbl.chars, base_lbl.length);
                        std::memcpy(buf + base_lbl.length, " - ", 3u);
                        std::memcpy(buf + base_lbl.length + 3u, adesc.chars, adesc.length);
                        aov.label = {buf, comb_len, false};
                        aov.has_label = true;
                    }
                } else {
                    aov.label = inlay_ui_frame_text(s, adesc);
                    aov.has_label = true;
                }
            }
        }
        if (aov.has_role || aov.has_label || aov.has_value_text) {
            etch_set_a11y_override(&aov);
        }
    }

    if (use_layer) etch_pop_layer();
    ext(s)->draw_is_rtl = prev_draw_rtl;
    ext(s)->draw_eb_key = prev_draw_eb;
    ext(s)->draw_path_id = prev_draw_path;
}



#endif // INLAY_ENABLE_SCRIPT
