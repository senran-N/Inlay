#include "inlay_ui_widgets_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_keycode.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }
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

// Only active edges need history. Keeping a slot for every cold subscriber
// used to evict a still-hovered row and synthesize a new enter every frame.
void dispatch_hover_focus(InlaySurface* s, const ColdVisualStyle* cold,
                          uint32_t id, WidgetEvents* events) {
    if (!cold) return;
    const bool want_hover = has_event(cold->on_hover_action, cold->on_hover_handler);
    const bool want_focus = has_event(cold->on_focus_action, cold->on_focus_handler);
    if (!want_hover && !want_focus) return;
    const bool hovered = want_hover && etch_hovered(id);
    const bool focused = want_focus && etch_focused(id);
    auto* e = ext(s);
    uint32_t i = 0;
    while (i < e->hover_track_count && e->hover_track[i].element_id != id) ++i;
    const bool tracked = i < e->hover_track_count;
    const auto old = tracked ? e->hover_track[i] : HoverTrackEntry{};
    if (hovered || focused) {
        if (!tracked) {
            if (!inlay_grow_pod(e->hover_track, e->hover_track_cap, i + 1u, 8u, kHardMaxNodes)) {
                inlay_ui_record_error(s, "Cannot track active hover/focus handlers");
                return;
            }
            ++e->hover_track_count;
        }
        e->hover_track[i] = {id, hovered, focused, s->frame_counter};
    } else if (tracked) {
        e->hover_track[i] = e->hover_track[--e->hover_track_count];
    }
    if (want_hover && old.hovered != hovered) {
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_hover_action), cold->on_hover_handler,
                             hovered ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
    }
    if (want_focus && old.focused != focused) {
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_focus_action), cold->on_focus_handler,
                             focused ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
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
        if (slot->last_used_frame + 1u >= s->frame_counter) slot = nullptr;
    }
    if (!slot) {
        inlay_ui_record_error(s, "Form: cannot retain validation state; reduce the number of active forms");
        return nullptr;
    }
    *slot = {element_id, 0u, false, s->frame_counter};
    return slot;
}


struct ArenaJsonWriter {
    char* data;
    uint32_t len;
    uint32_t cap;
    bool overflow;
};

ArenaJsonWriter arena_json_begin(EtchContext* ctx, uint32_t cap) noexcept {
    if (cap > kDefaultMaxStateBytes) cap = kDefaultMaxStateBytes;
    char* mem = static_cast<char*>(etch_frame_arena_alloc(ctx, cap, 1u));
    return {mem, 0u, mem ? cap : 0u, mem == nullptr};
}

void arena_json_raw(ArenaJsonWriter& w, const char* s, uint32_t n) noexcept {
    if (n == 0u || w.overflow) return;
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
    for (uint32_t i = 0u; i < str.length && !w.overflow; ++i) {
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

// Form.onSubmit is a single-valued record. Check the live fields only when
// submitting: conditionally hidden fields and nested forms are separate scopes.
bool unique_field_names(InlaySurface* s, const ActiveFormField* fields, uint32_t count) {
    if (count < 2u) return true;
    uint32_t capacity = 8u;
    while (capacity < count * 2u) capacity *= 2u;
    const size_t bytes = size_t(capacity) * sizeof(uint32_t);
    auto* slots = static_cast<uint32_t*>(etch_frame_arena_alloc(s->etch, bytes, alignof(uint32_t)));
    if (!slots) {
        inlay_ui_record_error(s, "Form: cannot allocate field index; submission cancelled");
        return false;
    }
    std::memset(slots, 0, bytes);
    for (uint32_t i = 0; i < count; ++i) {
        const auto name = fields[i].name;
        uint32_t slot = inlay_fnv1a_32(name.chars, name.length) & (capacity - 1u);
        while (slots[slot]) {
            const uint32_t prev = slots[slot] - 1u;
            const auto other = fields[prev].name;
            if (other.length == name.length && !std::memcmp(other.chars, name.chars, name.length)) {
                char error[192];
                std::snprintf(error, sizeof(error), "Form: duplicate field name at indices %u and %u; assign unique names", prev, i);
                inlay_ui_record_error(s, error);
                return false;
            }
            slot = (slot + 1u) & (capacity - 1u);
        }
        slots[slot] = i + 1u;
    }
    return true;
}

constexpr int kSliderMaxPlaces = 45;
constexpr int kSliderNumberBytes = 39 + kSliderMaxPlaces + sizeof("-e-45");
struct SliderDecimal { double units, scale; int places; };

template <typename T>
SliderDecimal slider_decimal(T value) noexcept {
    double scale = 1.0;
    for (int places = 0; ; ++places, scale *= 10.0) {
        const double units = std::round(value * scale);
        if (T(units / scale) == value || places == kSliderMaxPlaces) return {units, scale, places};
    }
}

SliderDecimal slider_number(const EtchSliderDesc& sl, const ColdVisualStyle* cold, bool snapped) noexcept {
    const float value = *sl.value;
    if (sl.step > 0.f && value > sl.min_value && value < sl.max_value) {
        const float tick = std::round((value - sl.min_value) / sl.step);
        if (tick < 0x1p24f) { // binary32 still distinguishes adjacent tick indices
            const auto origin = slider_decimal(cold->min_val);
            const auto step = slider_decimal(cold->step);
            auto grid = origin.places > step.places ? origin : step;
            const double start = origin.units * (grid.scale / origin.scale);
            const double offset = tick * step.units * (grid.scale / step.scale);
            grid.units = start + offset;
            // A double represents powers of ten through 10^22 and all integers through 2^53.
            // Outside those bounds, keep the scalar rather than multiply an approximate grid.
            if (grid.places > 22 || std::fabs(start) >= 0x1p53 || offset >= 0x1p53 || std::fabs(grid.units) >= 0x1p53) {
                if (cold->min_val + tick * cold->step == value) return {value, 1.0, 0};
                return slider_decimal(value);
            }
            // A controlled value round-trips the decimal. Only edits can carry Etch's
            // intermediate float rounding (13 * 0.05f and 0.65f are different floats).
            if (snapped && value == sl.min_value + tick * sl.step) return grid;
            const double number = grid.units / grid.scale;
            if (number > sl.min_value && number < sl.max_value && float(number) == value) return grid;
        }
    }
    return slider_decimal(value);
}

int slider_json(char (&buf)[kSliderNumberBytes], SliderDecimal value) noexcept {
    // QuickJS parses JSON with strtod. An integer coefficient (65e-2) avoids locale-specific separators.
    if (value.places) return std::snprintf(buf, sizeof(buf), "%.0fe-%d", value.units, value.places);
    if (value.units == std::trunc(value.units)) return std::snprintf(buf, sizeof(buf), "%.0f", value.units);
    // An unscaled fraction needs all 17 significant digits to round-trip as a JS number.
    char digits[kSliderNumberBytes];
    std::snprintf(digits, sizeof(digits), "%.16e", std::fabs(value.units));
    const char* exponent = std::strchr(digits, 'e');
    return std::snprintf(buf, sizeof(buf), "%s%c%.16se%d", value.units < 0 ? "-" : "", digits[0],
                         exponent - 16, std::atoi(exponent + 1) - 16);
}

uint32_t hash_str_bytes(EtchStr s) noexcept {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < s.length; ++i) {
        h ^= static_cast<uint8_t>(s.chars[i]);
        h *= 16777619u;
    }
    return h ? h : 1u;
}

bool description_visible(const InlayUiNode& n, const NodeStyle& st) noexcept {
    if (st.flags3 & (Nf3Hidden | Nf3ClassHidden)) return false;
    if (n.kind == INLAY_UI_MODAL || n.kind == INLAY_UI_POPOVER ||
        (n.kind == INLAY_UI_PRESENCE && (st.flags2 & Nf2HasOpen))) return (st.flags & NfOpen) != 0u;
    return true;
}

uint32_t find_description_target(const RebuildTreePools& tree, uint32_t index, uint32_t id) noexcept {
    const auto& n = tree.nodes[index];
    if (!description_visible(n, tree.styles[index])) return INLAY_UI_NONE;
    if (n.id == id) return index;
    for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = tree.nodes[at].next_sibling) {
        const uint32_t found = find_description_target(tree, at, id);
        if (found != INLAY_UI_NONE) return found;
    }
    return INLAY_UI_NONE;
}

struct DescriptionText {
    char* data;
    uint32_t length;
    bool separate;
};

void append_description_text(const RebuildTreePools& tree, uint32_t index, DescriptionText& out) noexcept {
    const auto& n = tree.nodes[index];
    const auto& st = tree.styles[index];
    if (!description_visible(n, st)) return;
    if (n.text.length && (n.kind == INLAY_UI_TEXT || n.kind == INLAY_UI_SPAN || n.kind == INLAY_UI_LINK ||
                          n.kind == INLAY_UI_KBD || n.kind == INLAY_UI_BADGE || n.kind == INLAY_UI_BUTTON)) {
        if (out.length && out.separate) {
            if (out.data) out.data[out.length] = ' ';
            ++out.length;
        }
        if (out.data) std::memcpy(out.data + out.length, n.text.chars, n.text.length);
        out.length += n.text.length;
        out.separate = false;
    }
    for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = tree.nodes[at].next_sibling) {
        if (!(st.flags2 & Nf2RichInline)) out.separate = true;
        append_description_text(tree, at, out);
    }
}

EtchStr link_label(InlaySurface* s, uint32_t index) noexcept {
    const auto* extra = get_core_extra(s, index);
    if (extra && extra->a11y_label.len) return inlay_ui_slice(s, extra->a11y_label);
    const auto& node = s->tree.nodes[index];
    if (node.first_child == INLAY_UI_NONE) return node.text;
    DescriptionText measure = {};
    append_description_text(s->tree, index, measure);
    if (!measure.length) return node.text;
    auto* buf = static_cast<char*>(etch_frame_arena_alloc(s->etch, measure.length, 1u));
    if (!buf) return node.text;
    DescriptionText out = {buf, 0u, false};
    append_description_text(s->tree, index, out);
    return {buf, out.length, false};
}

EtchStr resolve_description(InlaySurface* s, EtchStr ids) noexcept {
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    const auto collect = [&](char* data) {
        DescriptionText out = {data, 0u, false};
        for (uint32_t i = 0u; i < ids.length;) {
            while (i < ids.length && space(ids.chars[i])) ++i;
            const uint32_t start = i;
            while (i < ids.length && !space(ids.chars[i])) ++i;
            if (i == start) break;
            const uint32_t hash = hash_str_bytes({ids.chars + start, i - start, false});
            const uint32_t target = find_description_target(s->tree, 0u, hash);
            if (target == INLAY_UI_NONE) continue;
            out.separate = true;
            append_description_text(s->tree, target, out);
            if (out.length > s->desc.max_text_bytes) return 0u;
        }
        return out.length;
    };
    const uint32_t len = collect(nullptr);
    if (!len) return {};
    auto* data = static_cast<char*>(etch_frame_arena_alloc(s->etch, len, 1u));
    return data ? EtchStr{data, collect(data), false} : EtchStr{};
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
        inlay_ui_dispatch_dnd_and_keys(s, cold, id, events);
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

struct BadgeColors { EtchColor bg, border, fg, dot; float border_w; };

// Inline spans and standalone badges must have the same ink on every surface.
BadgeColors resolve_badge_variant(uint8_t variant, const EtchTheme& theme) noexcept {
    EtchTone tone = ETCH_TONE_NEUTRAL;
    switch (variant) {
        case BadgeSuccess: tone = ETCH_TONE_SUCCESS; break;
        case BadgeWarning: tone = ETCH_TONE_WARNING; break;
        case BadgeDanger:  tone = ETCH_TONE_DANGER; break;
        case BadgeAccent: case BadgePrimary: case BadgeInfo: tone = ETCH_TONE_ACCENT; break;
        case BadgeOutline:
            return {etch_color_transparent(), theme.border_control, theme.text_primary, theme.accent, 1.f};
        default: break;
    }
    const auto pair = etch_tone_colors(&theme, tone);
    const auto edge = etch_color_lerp_oklab(etch_color_transparent(), pair.ink, .18f);
    return {pair.surface, edge, pair.ink, pair.ink, 1.f};
}

struct ClickableSpanRef {
    uint32_t span_id;
    uint32_t node_idx;
    uint32_t click_node_idx;
    bool hoverable;
    uint32_t focus_id;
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
    uint32_t link_ref;
};

// Each visible inline node contributes at most one run and one interaction.
// Size both arrays from this paragraph, not the whole surface or a fixed limit.
uint32_t rich_node_count(const InlaySurface* s, uint32_t first) noexcept {
    uint32_t count = 0;
    for (uint32_t at = first; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (!hidden_child(s, at)) count += 1u + rich_node_count(s, s->tree.nodes[at].first_child);
    }
    return count;
}

void collect_rich_spans_rec(RichSpanCollectCtx& ctx, uint32_t node_idx, uint32_t parent_eid,
                            const InlineStyleState& inherited) {
    const auto& nd = ctx.s->tree.nodes[node_idx];
    const auto& st = ctx.s->tree.styles[node_idx];
    if (st.flags3 & (Nf3Hidden | Nf3ClassHidden)) return;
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
        if (!cur.disabled && etch_keyboard_focus_visible(cid)) cur.bg = ctx.theme.selection;
        cur.underline = true;
        if (!cur.disabled) {
            cur.hover_bg = {ctx.theme.accent.r, ctx.theme.accent.g, ctx.theme.accent.b, 26u};
        }
    }
    if (!cur.disabled && (is_clickable || is_hoverable)) {
        if (is_clickable) cur.link_ref = is_link ? ctx.clickable_count : INLAY_UI_NONE;
        cur.click_id = cid;
        if (is_clickable) cur.click_node_idx = node_idx;
        if (!is_link && cold && cold->hover_bg.set) {
            cur.hover_bg = inlay_ui_resolve_color(cold->hover_bg, ctx.theme, {});
        }
        inlay_ui_stamp_drawn(ctx.s, node_idx, cid);
        if (ctx.clickable_count < ctx.clickable_cap) {
            ctx.clickables[ctx.clickable_count++] = {cid, node_idx, cur.click_node_idx, is_hoverable, 0u};
        }
    }

    // A hover handler can own every painted run of a link. Assign its single
    // focus stop to a real run, preferring the link's own ID when available.
    const auto append = [&](EtchTextSpan sp) {
        if (!cur.disabled && cur.link_ref != INLAY_UI_NONE) {
            auto& owner = ctx.clickables[cur.link_ref];
            if (!owner.focus_id || cur.click_id == owner.span_id) owner.focus_id = cur.click_id;
            if (etch_keyboard_focus_visible(cur.click_id)) sp.background = ctx.theme.selection;
        }
        sp.id = cur.click_id;
        ctx.spans[ctx.span_count++] = sp;
    };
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
            append(sp);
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
            append(sp);
        }
        return;
    }

    if (nd.kind == INLAY_UI_BADGE) {
        if (ctx.span_count < ctx.span_cap) {
            const CoreNodeExtra* bx = get_core_extra(ctx.s, node_idx);
            const auto palette = resolve_badge_variant(bx ? bx->badge_variant : uint8_t(BadgeDefault), ctx.theme);
            const EtchStr btext = nd.text.length > 0u ? nd.text
                : (nd.first_child != INLAY_UI_NONE ? ctx.s->tree.nodes[nd.first_child].text : EtchStr{});
            EtchTextSpan sp = etch_text_span_default();
            sp.text = inlay_ui_frame_text(ctx.s, btext);
            sp.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SEMIBOLD);
            sp.font_size_px = (st.flags & NfHasSize) ? st.font_size : std::fmax(10.f, cur.font_size * 0.82f);
            sp.color = eff_fg.set ? cur.color : palette.fg;
            sp.background = eff_bg.set ? cur.bg : palette.bg;
            sp.border_color = eff_bd.set ? cur.border : palette.border;
            sp.padding_x = (st.flags & NfHasPadding) ? cur.pad_x : 6.f;
            sp.padding_y = (st.flags & NfHasPadding) ? cur.pad_y : 1.5f;
            sp.bg_radius = (st.flags & NfRadiusSet) ? cur.bg_radius : 999.f;
            append(sp);
        }
        return;
    }

    if (nd.first_child != INLAY_UI_NONE) {
        for (uint32_t at = nd.first_child; at != INLAY_UI_NONE; at = ctx.s->tree.nodes[at].next_sibling) {
            collect_rich_spans_rec(ctx, at, cid, cur);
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
        append(sp);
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
            pl.text_bytes += cx->field_name.len + cx->form_reset_key.len + cx->editor_ghost_text.len +
                             cx->field_error.len +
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
            cx.form_reset_key = copy_slice(cx.form_reset_key);
            cx.editor_ghost_text = copy_slice(cx.editor_ghost_text);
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

EtchStr inlay_ui_input_json(EtchContext* ctx, const char* text, uint32_t length) {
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

void inlay_ui_dispatch_dnd_and_keys(InlaySurface* s, const ColdVisualStyle* cold, uint32_t id, WidgetEvents* events) {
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
            const EtchStr payload = inlay_ui_input_json(s->etch, typed.chars, typed.length);
            if (payload.length > 0u) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, cold->on_text_action),
                                     cold->on_text_handler, payload);
            }
        }
    }
}

EtchColor inlay_ui_resolve_live_text_color(InlaySurface* s, const NodeStyle& st, const ColdVisualStyle* cold,
                                  uint32_t id, const EtchTheme& theme, EtchColor fallback, bool inherit) noexcept {
    const ColorRef eff_text = inlay_ui_eff_text(st, cold, inlay_is_dark_theme(theme));
    const InheritedTextStyle* inh = inlay_ui_current_text_inherit(s);
    const EtchColor base_fallback = (inherit && inh && inh->has_color) ? inh->color : fallback;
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
        if (cold->hover_text_color.set && allows_hover(s)) {
            const auto color = inlay_ui_resolve_color(cold->hover_text_color, theme, target);
            if (!(cold->cflags & CfHasTransition)) {
                const auto t = etch_interaction_feedback(id, etch_spring_spec_snappy());
                target = etch_color_lerp_oklab(target, color, t.hover);
            } else if (etch_hovered(id)) target = color;
        }
    }
    if (cold && (cold->cflags & CfHasTransition) && (cold->transition.prop_mask & TransColor)) {
        return inlay_ui_tween_color(s, etch_id_index(id, 0x7202u), TransColor, target, cold->transition);
    }
    return target;
}

bool inlay_ui_choice_number(const InlaySurface* s, const NodeStyle& st, double* out) noexcept {
    if (const ColdVisualStyle* c = inlay_ui_get_cold(s, st)) {
        if (c->cflags2 & Cf2HasValueNum) {
            if (out) *out = c->value_num;
            return true;
        }
    }
    if (st.flags2 & Nf2HasValue) {
        if (out) *out = static_cast<double>(st.int_value);
        return true;
    }
    return false;
}

EtchStr inlay_ui_format_choice_number(InlaySurface* s, double v) noexcept {
    if (!std::isfinite(v)) return {};
    if (v == 0.0) v = 0.0;
    char buf[kSliderNumberBytes] = {};
    if (std::trunc(v) == v && std::fabs(v) <= 9007199254740991.0) {
        const int len = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
        return len > 0 ? inlay_ui_frame_text(s, {buf, static_cast<uint32_t>(len), false}) : EtchStr{};
    }
    // Exact fixed-point representation for short decimals; lossless 17-digit scientific notation otherwise.
    double scale = 1.0;
    for (int places = 1; places <= 15; ++places) {
        scale *= 10.0;
        const double units = std::round(v * scale);
        if (std::fabs(units) >= 0x1p53) break;
        if (units / scale == v) {
            const bool neg = units < 0.0;
            const unsigned long long mag = static_cast<unsigned long long>(std::llround(std::fabs(units)));
            char digits[32] = {};
            const int dlen = std::snprintf(digits, sizeof(digits), "%llu", mag);
            if (dlen > 0) {
                int pos = 0;
                if (neg) buf[pos++] = '-';
                if (dlen <= places) {
                    buf[pos++] = '0';
                    buf[pos++] = '.';
                    for (int z = 0; z < places - dlen; ++z) buf[pos++] = '0';
                    std::memcpy(buf + pos, digits, size_t(dlen));
                    pos += dlen;
                } else {
                    const int int_len = dlen - places;
                    std::memcpy(buf + pos, digits, size_t(int_len));
                    pos += int_len;
                    buf[pos++] = '.';
                    std::memcpy(buf + pos, digits + int_len, size_t(places));
                    pos += places;
                }
                return inlay_ui_frame_text(s, {buf, static_cast<uint32_t>(pos), false});
            }
            break;
        }
    }
    const int len = slider_json(buf, {v, 1.0, 0});
    return len > 0 ? inlay_ui_frame_text(s, {buf, static_cast<uint32_t>(len), false}) : EtchStr{};
}

void inlay_ui_emit_selection_value(InlaySurface* s, WidgetEvents* events, const NodeStyle& host_st,
                                const NodeStyle* item_st, int32_t fallback_index) {
    if (!has_event(host_st.action, host_st.handler)) return;
    const ColdVisualStyle* icold = item_st ? inlay_ui_get_cold(s, *item_st) : nullptr;
    if (icold && (icold->cflags2 & Cf2HasValueStr)) {
        const EtchStr val = inlay_ui_slice(s, icold->value_str);
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, host_st.action), host_st.handler,
                             inlay_ui_input_json(s->etch, val.chars, val.length), true);
        return;
    }
    double out_v = static_cast<double>(fallback_index);
    if (item_st) {
        double explicit_num = 0.0;
        if (inlay_ui_choice_number(s, *item_st, &explicit_num)) out_v = explicit_num;
    }
    const EtchStr num_json = inlay_ui_format_choice_number(s, out_v);
    if (num_json.length > 0u) {
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, host_st.action), host_st.handler, num_json, true);
    }
}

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
    if (e->select_state_count >= kSelectStateSoftCap) {
        for (uint32_t i = 0; i < e->select_state_count; ++i) {
            auto& candidate = e->select_states[i];
            if (slot_inactive_before_previous_frame(candidate.last_used_frame, s->frame_counter) &&
                (!slot || candidate.last_used_frame < slot->last_used_frame)) slot = &candidate;
        }
    }
    if (slot) SDL_free(slot->filter);
    else {
        if (!inlay_grow_pod(e->select_states, e->select_state_cap, e->select_state_count + 1u,
                            kSelectStateInitCap, s->desc.max_nodes)) {
            inlay_ui_record_error(s, "Select: cannot allocate menu state; reduce active menus or raise max_nodes");
            return nullptr;
        }
        slot = &e->select_states[e->select_state_count++];
    }
    *slot = {};
    slot->element_id = element_id;
    slot->highlight_idx = -1;
    slot->last_used_frame = s->frame_counter;
    return slot;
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
        r = min_touch_size(r, etch_control_metrics(ETCH_CONTROL_REGULAR, true).min_target);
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
                                uint32_t id, EtchBoxDesc& box, bool use_layer, bool button_shell) noexcept {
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
    if (cold && cold->material) inlay_ui_apply_surface(box, theme, static_cast<EtchMaterial>(cold->material - 1u));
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
    if (st.flags & NfHasJustify) {
        box.justify = static_cast<EtchJustify>(st.justify);
        // Explicit start overrides a centered widget shell. Etch falls back to
        // align_x / align_y when justify is Start.
        if (box.justify == ETCH_JUSTIFY_START) {
            if (box.axis == ETCH_AXIS_ROW && !(st.flags & NfHasAlignX)) box.align_x = ETCH_ALIGN_X_LEFT;
            if (box.axis == ETCH_AXIS_COL && !(st.flags & NfHasAlignY)) box.align_y = ETCH_ALIGN_Y_TOP;
        }
    }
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
        box.grid_auto_dense = cold->grid_auto_dense;
        box.grid_col_start = cold->grid_col_start;
        box.grid_row_start = cold->grid_row_start;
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
    if (!button_shell && eff_bg.set) box.background = inlay_ui_resolve_color(eff_bg, theme, box.background);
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
    // Skip C ABI state queries entirely when there is no cold visual style consuming them.
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool need_state_queries = !disabled && (cold != nullptr);
    const bool hov = need_state_queries && allows_hover(s) && etch_hovered(id);
    const bool prs = need_state_queries && etch_pressed(id);
    const bool foc = need_state_queries && etch_focused(id);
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
        } else if (prs && box.press_background.a != 0u) {
            target_bg = box.press_background;
        } else if (hov && cold->hover_bg.set) {
            target_bg = inlay_ui_resolve_color(cold->hover_bg, theme, target_bg);
        } else if (hov && box.hover_background.a != 0u) {
            target_bg = box.hover_background;
        }
        box.background = inlay_ui_tween_color(s, etch_id_index(id, 0x7201u), TransBg,
                                              target_bg, cold->transition);
        box.press_background = {};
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
        if (!disabled && cold->press_bg.set) {
            box.press_background = inlay_ui_resolve_color(cold->press_bg, theme, box.press_background);
        }
        if (!disabled && cold->hover_bg.set) {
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
        } else if (!disabled) {
            if (cold->hover_border_color.set)
                box.hover_border_color = inlay_ui_resolve_color(cold->hover_border_color, theme, box.hover_border_color);
            if (cold->press_border_color.set)
                box.press_border_color = inlay_ui_resolve_color(cold->press_border_color, theme, box.border_color);
        }
    }
    if (cold && box.shadow_count < 4u) {
        const auto ring = inlay_ui_ring(*cold, theme, foc, fw);
        if (ring.width > 0.f) {
            auto& layer = box.shadows[box.shadow_count++];
            layer = etch_shadow_layer_default();
            layer.offset = {};
            layer.blur_px = 0.f;
            layer.spread_px = ring.width;
            layer.color = ring.color;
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

    if (!explicit_trans) {
        const bool layout = (st.flags & NfAnimateLayout) || (st.flags3 & Nf3AnimateChildren) || box.hero_id;
        box.transition = inlay_ui_motion(cold, layout ? ETCH_MOTION_LAYOUT : ETCH_MOTION_FEEDBACK).spring;
    }

    if (!allows_hover(s)) {
        box.hover_background = {};
        box.hover_border_color = {};
        box.hover_scale = 1.f;
    }
    if (st.flags & NfHasClipChildren) box.clip_children = (st.flags & NfClipChildren) != 0u;
    box.animate_layout = (st.flags & NfAnimateLayout) != 0u;
    box.animate_children = (st.flags3 & Nf3AnimateChildren) != 0u;
    // A button's layer already resolved opacity (including the first and last
    // identity samples). Reapplying the raw hover value here causes a one-frame flash.
    if (!use_layer && !button_shell) {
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
        st.bg.set || st.border_color.set || (st.flags & (NfHasPadding | NfHasBorderWidth)) ||
        (st.flags & (NfHasOpacity | NfClickable | NfHasFlexGrow | NfHasFlexShrink | NfHasAlignSelf)) != 0u ||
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
    td.line_height_px = inlay_ui_line_height(st, nullptr, td.font_size_px, inh);
    if (inh && inh->has_letter_spacing) td.letter_spacing = inh->letter_spacing;
    if (st.flags & NfHasAlignX) td.align_x = static_cast<EtchAlignX>(st.align_x);
    if (st.flags & NfEllipsis) td.ellipsis = true;
    if (st.max_lines > 0u) td.max_lines = st.max_lines;
    EtchStr ft = inlay_ui_frame_text(s, n.text);
    ft.is_static = true;
    etch_text(ft, &td);
    return true;
}

static bool try_draw_plain_box(InlaySurface* s, uint32_t index, uint32_t id,
                               const InlayUiNode& n, const NodeStyle& st,
                               const EtchTheme& theme, WidgetEvents* events) {
    if (n.kind != INLAY_UI_BOX || st.cold_idx != INLAY_UI_NONE ||
        st.color.set ||
        (st.flags & (NfHasSize | NfHasFontId | NfHasOpacity | NfHasScrollX | NfHasScrollY |
                     NfDisabled | NfAnimateLayout | NfClickable)) != 0u ||
        (st.flags2 & kNf2Container) != 0u ||
        (st.flags3 & (Nf3AnimateChildren | Nf3StaticCacheHost)) != 0u ||
        st.boundary_slot != 0u || get_core_extra(s, index) != nullptr ||
        ext(s)->focus_within_depth != 0u || ext(s)->selection_group_depth != 0u ||
        ext(s)->group_depth != 0u || ext(s)->active_form != nullptr ||
        ext(s)->inspector_open || ext(s)->inspector_pick_mode ||
        ext(s)->in_presence_replay || ext(s)->draw_is_rtl ||
        has_event(st.action, st.handler)) {
        return false;
    }
    inlay_ui_stamp_drawn(s, index, id);
    auto box = etch_box_desc_default();
    box.id = id;
    box.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
    if (box.axis == ETCH_AXIS_ROW && etch_active_layout_direction(s->etch) == ETCH_LAYOUT_RTL) {
        return false;
    }
    box.width = inlay_ui_resolve_sizing(s, st, nullptr, false, box.width);
    box.height = inlay_ui_resolve_sizing(s, st, nullptr, true, box.height);
    if (st.flags & NfHasPadding) box.padding = st.padding;
    if (st.flags & NfHasGap) box.gap = st.gap;
    if (st.flags & NfHasAlignX) box.align_x = static_cast<EtchAlignX>(st.align_x);
    if (st.flags & NfHasAlignY) box.align_y = static_cast<EtchAlignY>(st.align_y);
    if (st.flags & NfHasJustify) box.justify = static_cast<EtchJustify>(st.justify);
    if (st.flags & NfHasAlignSelf) box.align_self = static_cast<EtchAlignSelf>(st.align_self);
    if (st.flags & NfHasFlexGrow) box.flex_grow = st.flex_grow;
    if (st.flags & NfHasFlexShrink) box.flex_shrink = st.flex_shrink;
    if (st.flags & NfHasWrap) box.wrap = (st.flags & NfWrapFlag) != 0u;
    if (st.flags & NfShrinkWidth) box.shrink_width = true;
    if (st.flags & NfShrinkHeight) box.shrink_height = true;
    if (st.bg.set) box.background = inlay_ui_resolve_color(st.bg, theme, box.background);
    if (st.flags & NfHasBorderWidth) box.border_width = std::fmax(0.f, st.border_width);
    if (st.border_color.set) {
        box.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_subtle);
    } else if (box.border_width > 0.f) {
        box.border_color = theme.border_subtle;
    }
    if (st.flags & NfRadiusSet) box.radius = inlay_ui_resolve_corners(st, nullptr, theme, 0.f);
    if (st.flags & NfHasClipChildren) box.clip_children = (st.flags & NfClipChildren) != 0u;
    box.hitbox_behavior = ETCH_HITBOX_PASSIVE;

    etch_begin_box(&box);
    if (n.first_child != INLAY_UI_NONE) {
        const uint32_t prev_draw_path = ext(s)->draw_path_id;
        ext(s)->draw_path_id = etch_id_index(prev_draw_path, n.id);
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
        for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        ext(s)->draw_path_id = prev_draw_path;
    }
    etch_end_box();
    return true;
}

bool inlay_ui_skip_hidden(InlaySurface* s, uint32_t index, uint32_t parent) noexcept {
    if (!hidden_child(s, index)) return false;
    const uint32_t focus = etch_focused_id();
    if (focus && subtree_matches_eid(s, index, etch_id_index(parent, s->tree.nodes[index].id), focus))
        etch_request_focus(0u);
    return true;
}

static void draw_node_contents(InlaySurface* s, uint32_t index, uint32_t parent,
                               const EtchTheme& theme, WidgetEvents* events);
void inlay_ui_draw_node(InlaySurface* s, uint32_t index, uint32_t parent,
                        const EtchTheme& theme, WidgetEvents* events) {
    if (index == INLAY_UI_NONE) return;
    const auto previous = events->source;
    events->source = etch_id_index(parent,s->tree.nodes[index].id);
    draw_node_contents(s,index,parent,theme,events);
    events->source = previous;
}
static void draw_node_contents(InlaySurface* s, uint32_t index, uint32_t parent,
                        const EtchTheme& theme, WidgetEvents* events) {
    if (index == INLAY_UI_NONE || inlay_ui_skip_hidden(s, index, parent)) return;
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const uint32_t id = etch_id_index(parent, n.id);

    if (try_draw_plain_static_text(s, index, id, n, st, theme)) return;
    if (try_draw_plain_box(s, index, id, n, st, theme, events)) return;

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
        const auto* pcold = inlay_ui_get_cold(s, st);
        const auto motion = inlay_ui_motion(pcold, n.kind == INLAY_UI_PRESENCE ? ETCH_MOTION_VIEW : ETCH_MOTION_OVERLAY);
        pres_exit_scale = motion.scale;
        pres_exit_y = motion.offset_y;
        pres = etch_presence(etch_id_index(id, pres_tag), want_open, motion.spring);
        if (!pres.visible) {
            if (n.kind == INLAY_UI_PRESENCE && !ext(s)->in_presence_replay) {
                release_presence_snapshot(s, id);
            }
            return;
        }
        if (pcold && (pcold->cflags2 & Cf2PresenceHasExit)) {
            pres_exit_scale = pcold->exit_scale;
            pres_exit_y = pcold->exit_y;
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
    if (cold && cold->dir_override != InlayDirOverride::Inherit) {
        ext(s)->draw_is_rtl = (cold->dir_override == InlayDirOverride::Rtl);
    }
    const bool dark = inlay_is_dark_theme(theme);
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool focus_opt_in = extra && (extra->flags2 & Cef2Focusable);
    const bool focus_opt_out = extra && (extra->flags2 & Cef2NotFocusable);
    if ((focus_opt_out || disabled) && etch_focused(id)) etch_request_focus(0u);
    const auto box_focusable = [=](bool inferred) noexcept {
        return !disabled && !focus_opt_out && (focus_opt_in || inferred);
    };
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
        if ((cold->cflags & CfHasHoverOpacity) && allows_hover(s)) {
            if (!explicit_trans && n.kind == INLAY_UI_BUTTON) {
                const auto t = etch_interaction_feedback(id, etch_spring_spec_snappy());
                eff_opacity += (cold->hover_opacity - eff_opacity) * t.hover;
            } else if (etch_hovered(id)) eff_opacity = cold->hover_opacity;
        }
    }
    if (tmask & TransOpacity) {
        eff_opacity = inlay_ui_tween_scalar(s, etch_id_index(id, 0x7204u), TransOpacity,
                                            eff_opacity, cold->transition);
        eff_opacity = std::fmin(1.f, std::fmax(0.f, eff_opacity));
    }

    // A revision changes the contents of a stable slot, not its identity. Do
    // not let opacity reach the box a second time or replay captured exit trees.
    if (cold && cold->reveal_key && !pres.exiting && !ext(s)->in_presence_replay) {
        const auto role = inlay_ui_motion_role(cold, ETCH_MOTION_VIEW);
        const float reveal = etch_reveal_progress(id, cold->reveal_key, role);
        if (reveal < 1.f) {
            const auto recipe = etch_motion_recipe(role);
            eff_opacity *= .35f + .65f * reveal;
            ty += (1.f - reveal) * recipe.offset_y;
            const float scale = recipe.scale + (1.f - recipe.scale) * reveal;
            sx *= scale;
            sy *= scale;
            has_presence_layer = true;
        }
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
        n.kind != INLAY_UI_ICON && n.kind != INLAY_UI_SVG && n.kind != INLAY_UI_BUTTON;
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
                next_inh.color = inlay_ui_resolve_live_text_color(s, st, cold, id, theme, theme.text_primary);
                next_inh.has_color = true;
            }
            if ((st.flags & NfHasSize) && st.font_size > 0.f) {
                next_inh.has_font_size = true;
                next_inh.font_size = st.font_size;
            }
            if (st.flags & NfHasFontId) {
                next_inh.has_font_id = true;
                next_inh.font_id = st.font_id;
            }
            if (st.type_role || (cold && (cold->cflags & CfHasLineHeight))) {
                next_inh.has_line_height = true;
                next_inh.line_height = inlay_ui_line_height(st, cold, st.font_size, nullptr);
            }
            if (cold && (cold->cflags & CfHasLetterSpacing)) {
                next_inh.has_letter_spacing = true;
                next_inh.letter_spacing = cold->letter_spacing;
            }
            ext(s)->text_inherit_stack[ext(s)->text_inherit_depth++] = next_inh;
            pushed_text_inherit = true;
        }
    }

    // Native leaf descriptors (text, image, input, etc.) have no grid placement fields.
    // Give placed leaves a layout box; containers already pass their own EtchBoxDesc.
    const bool placed_leaf = cold && (cold->grid_col_start || cold->grid_row_start) &&
        n.kind != INLAY_UI_BOX && n.kind != INLAY_UI_CARD && n.kind != INLAY_UI_FORM &&
        n.kind != INLAY_UI_SCROLL && n.kind != INLAY_UI_INPUT_GROUP && n.kind != INLAY_UI_SELECTION_GROUP &&
        n.kind != INLAY_UI_BUTTON;
    if (placed_leaf) {
        auto placement = etch_box_desc_default();
        placement.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_fit(0, 0));
        placement.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fit(0, 0));
        placement.grid_col_start = cold->grid_col_start;
        placement.grid_row_start = cold->grid_row_start;
        if (cold->col_span) placement.grid_col_span = cold->col_span;
        if (cold->row_span) placement.grid_row_span = cold->row_span;
        placement.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        etch_begin_box(&placement);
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
        const bool has_box_style = (cold && cold->material) || st.bg.set || st.border_color.set || (st.flags & (NfHasPadding | NfHasGap | NfHasBorderWidth | NfRadiusSet)) != 0u ||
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
    } else if (inlay_ui_box_container(n.kind)) {
        auto box = etch_box_desc_default();
        if (n.kind == INLAY_UI_SCROLL) {
            box.scroll_x = false;
            box.scroll_y = true;
            box.clip_children = true;
            box.show_scrollbar = true;
        } else if (n.kind == INLAY_UI_CARD) {
            box.padding = etch_padding_all(14.f);
            box.gap = 10.f;
            inlay_ui_apply_surface(box, theme, ETCH_MATERIAL_RAISED);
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
            box.z_index = inlay_ui_floating_z(s, 60, 10, cold);
            box.clamp_to_viewport = true;
            box.flip_on_overflow = true;
            inlay_ui_apply_surface(box, theme, ETCH_MATERIAL_FLOATING);
            box.padding = etch_padding_all(10.f);
            box.gap = 6.f;
        }
        box.focusable = box_focusable((st.flags & NfClickable) != 0u ||
                                      (cold && has_event(cold->on_focus_action, cold->on_focus_handler)));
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
            const uint64_t rhash = (extra && extra->form_reset_key.len > 0u)
                ? inlay_fnv1a_64(s->tree.text + extra->form_reset_key.off, extra->form_reset_key.len)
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
                if (all_valid && !s->stats.has_error && unique_field_names(s, fields, fcnt)) {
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
                        if (!payload.length) {
                            inlay_ui_record_error(s, "Form: cannot encode payload within the frame budget; split the form or shorten values");
                        } else {
                            inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, payload, true);
                        }
                    }
                } else if (!s->stats.has_error) {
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
                            if (!fields[fi].element_id) continue;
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
                        if (!payload.length) {
                            inlay_ui_record_error(s, "Form: cannot encode payload within the frame budget; split the form or shorten values");
                        } else {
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
            bool pop_closed = false;
            if (!pres.exiting && (descendants_consumed & ConsumeEscape) == 0u && has_event(st.action, st.handler) &&
                !etch_back_button_pressed(s->etch) && etch_should_close_popover(id, box.attach_to == ETCH_ATTACH_ROOT ? 0u : parent)) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, ETCH_STR_LIT("false"));
                ext(s)->child_consumed_mask |= ConsumeEscape;
                pop_closed = true;
            }
            if (trap_popover && !pop_closed) etch_register_overlay(id, box.z_index, true);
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
            inlay_ui_plain_label(s, n.first_child);
        const bool has_custom_children = n.first_child != INLAY_UI_NONE && !single_plain_child;
        const EtchStr raw_label = n.text.length > 0u ? n.text
                                : single_plain_child ? s->tree.nodes[n.first_child].text
                                                     : find_subtree_label(s, n.first_child);
        const EtchStr label = inlay_ui_frame_text(s, raw_label);

        // The shell is resolved once. Content, event handlers and cursor changes never
        // select a different button renderer or mutate the surrounding theme.
        const auto metrics = inlay_ui_control_metrics(s, st);
        auto button = etch_button_desc_default();
        button.id = id;
        button.variant = static_cast<EtchButtonVariant>(st.button_variant);
        button.disabled = disabled;
        button.height = etch_sizing_fixed(metrics.height);
        button.padding = etch_padding_xy(metrics.inset_x, 0.f);
        const ColorRef background = inlay_ui_eff_bg(st, cold, dark);
        const EtchColor fill = inlay_ui_resolve_color(background, theme, etch_color_theme_auto());
        EtchBoxDesc box;
        const EtchColor ink = etch_button_base_init(&box, sizeof(box), &button, fill);
        box.gap = metrics.gap;
        if (cold && (cold->cflags & CfHasBorderSides) && has_border_sides(cold->border_sides)) box.border_width = 0.f;
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer, true);
        if (use_default_touch_height(s, st)) box.height = min_touch_size(box.height, metrics.min_target);
        if (disabled) {
            box.border_color = {};
            box.press_background = {};
            box.press_border_color = {};
            box.hover_background = {};
            box.hover_border_color = {};
            box.hover_scale = box.press_scale = 1.f;
            box.gradient.kind = ETCH_GRADIENT_NONE;
        }
        etch_begin_box(&box);
        const bool pressed = etch_button_behavior(id, label, disabled);
        if (!disabled && cold && (cold->cflags & CfHasCursor) && etch_hovered(id)) etch_set_cursor(cold->cursor);

        const EtchColor btn_fg = disabled ? ink : inlay_ui_resolve_live_text_color(s, st, cold, id, theme, ink, false);
        const float btn_font_px = inlay_ui_control_font(st, metrics);
        const uint16_t btn_font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
        const uint16_t btn_icon_id = inlay_ui_resolve_icon_id(s, st, cold);
        const auto draw_label = [&](EtchStr text) {
            auto td = etch_text_desc_default();
            td.font_size_px = btn_font_px;
            td.font_id = btn_font_id;
            td.color = btn_fg;
            td.wrap = false;
            if (cold && (cold->cflags & CfHasOpenType)) td.opentype_flags = cold->opentype_flags;
            etch_text(text, &td);
        };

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
                if (st.type_role || (cold && (cold->cflags & CfHasLineHeight))) {
                    binh.has_line_height = true;
                    binh.line_height = inlay_ui_line_height(st, cold, btn_font_px, nullptr);
                }
                if (cold && (cold->cflags & CfHasLetterSpacing)) { binh.has_letter_spacing = true; binh.letter_spacing = cold->letter_spacing; }
                ext(s)->text_inherit_stack[ext(s)->text_inherit_depth++] = binh;
                pushed_btn_inh = true;
            }
            if (n.text.length > 0u) draw_label(inlay_ui_frame_text(s, n.text));
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (box.axis == ETCH_AXIS_COL);
            for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                if (inlay_ui_plain_label(s, at)) {
                    draw_label(inlay_ui_frame_text(s, s->tree.nodes[at].text));
                } else {
                    inlay_ui_draw_node(s, at, id, theme, events);
                }
            }
            s->draw_parent_col = prev_col;
            if (pushed_btn_inh) --ext(s)->text_inherit_depth;
        } else if (label.length > 0u) {
            draw_label(label);
        }
        etch_end_box();
        if (cold && cold->label_str.len) {
            etch_set_tooltip_text(id, inlay_ui_frame_text(s, inlay_ui_slice(s, cold->label_str)));
        }
        const uint8_t btn_desc_consumed = ext(s)->child_consumed_mask;
        const uint8_t btn_desc_bubbled = ext(s)->child_bubbled_mask;
        ext(s)->child_consumed_mask = static_cast<uint8_t>(btn_parent_consumed | btn_desc_consumed);
        ext(s)->child_bubbled_mask = btn_parent_bubbled;
        if (!disabled) {
            const bool activated = (btn_desc_consumed & ConsumeClick) == 0u &&
                                   (pressed || (btn_desc_bubbled & ConsumeClick) != 0u);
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
    } else if (n.kind == INLAY_UI_CODE_EDITOR) {
        inlay_ui_draw_code_editor_widget(s, index, id, theme, events);
    } else if (n.kind == INLAY_UI_INPUT) {
        inlay_ui_draw_input_widget(s, index, id, theme, events);
    } else if (n.kind == INLAY_UI_TOGGLE || n.kind == INLAY_UI_CHECKBOX) {
        inlay_ui_draw_choice_widget(s, index, id, theme, events);
    } else if (n.kind == INLAY_UI_TABS) {
        inlay_ui_draw_tabs_widget(s, index, id, theme, use_layer, events);
    } else if (n.kind == INLAY_UI_COMBOBOX || n.kind == INLAY_UI_SELECT) {
        inlay_ui_draw_select_widget(s, index, id, theme, use_layer, events);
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
            backdrop.z_index = inlay_ui_floating_z(s, 200, 10, cold);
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
            inlay_ui_apply_surface(card, theme, ETCH_MATERIAL_DIALOG);
            inlay_ui_populate_box_desc(s, st, theme, card_id, card, use_layer);
            if (max_modal_w > 0.f && card.width.kind == ETCH_SIZING_FIXED && card.width.value > max_modal_w) {
                card.width.value = max_modal_w;
            }
            card.attach_to = ETCH_ATTACH_NONE;
            if (pres.exiting) card.pointer_passthrough = true;
            etch_begin_box(&card);
            if (!pres.exiting) etch_begin_focus_scope(card_id, true);
            uint8_t modal_desc_consumed = 0u;
            {
                const uint8_t modal_parent_consumed = ext(s)->child_consumed_mask;
                const uint8_t modal_parent_bubbled = ext(s)->child_bubbled_mask;
                const int16_t prev_overlay_z = ext(s)->overlay_z_base;
                ext(s)->overlay_z_base = inlay_ui_next_overlay_base(prev_overlay_z, backdrop.z_index);
                ext(s)->child_consumed_mask = 0u;
                ext(s)->child_bubbled_mask = 0u;
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = (card.axis == ETCH_AXIS_COL);
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    inlay_ui_draw_node(s, at, card_id, theme, events);
                }
                s->draw_parent_col = prev_col;
                ext(s)->overlay_z_base = prev_overlay_z;
                modal_desc_consumed = ext(s)->child_consumed_mask;
                ext(s)->child_consumed_mask = static_cast<uint8_t>(modal_parent_consumed | modal_desc_consumed);
                ext(s)->child_bubbled_mask = modal_parent_bubbled;
            }
            if (!pres.exiting) etch_end_focus_scope();
            etch_end_box();
            if (modal_anim) etch_pop_layer();
            etch_end_box();

            bool headless_closed = false;
            if (!pres.exiting && has_event(st.action, st.handler)) {
                if (etch_back_button_pressed(s->etch)) {
                    inlay_ui_set_overlay_back(events, inlay_ui_slice(s, st.action), st.handler, backdrop.z_index);
                }
                const bool esc = (modal_desc_consumed & ConsumeEscape) == 0u && etch_key_pressed(SDLK_ESCAPE, false) &&
                    etch_overlay_accepts_keyboard(backdrop_id) && etch_consume_key_pressed(SDLK_ESCAPE, false);
                const bool outside_click = (modal_desc_consumed & ConsumeEscape) == 0u &&
                    (modal_desc_consumed & ConsumeClick) == 0u &&
                    etch_clicked(backdrop_id) && !etch_hovered(card_id);
                if (esc || outside_click) {
                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, ETCH_STR_LIT("false"));
                    if (esc) ext(s)->child_consumed_mask |= ConsumeEscape;
                    if (outside_click) ext(s)->child_consumed_mask |= ConsumeClick;
                    headless_closed = true;
                }
            }
            if (!pres.exiting && !headless_closed) {
                etch_register_overlay(backdrop_id, backdrop.z_index, true);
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
            if (has_explicit_h(s, st, cold)) {
                m.height = inlay_ui_resolve_sizing(s, st, cold, true, m.height);
            }
            if (st.bg.set) m.background = inlay_ui_resolve_color(st.bg, theme, m.background);
            if (st.border_color.set) m.border_color = inlay_ui_resolve_color(st.border_color, theme, m.border_color);
            if (st.flags & NfRadiusSet) m.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_panel_px);
            m.z_index = inlay_ui_floating_z(s, m.z_index, 10, cold);
            if (etch_begin_modal(&m)) {
                const int16_t prev_overlay_z = ext(s)->overlay_z_base;
                ext(s)->overlay_z_base = inlay_ui_next_overlay_base(prev_overlay_z, m.z_index);
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = true;
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    inlay_ui_draw_node(s, at, id, theme, events);
                }
                s->draw_parent_col = prev_col;
                ext(s)->overlay_z_base = prev_overlay_z;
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
        if (n.text.length > 0u) {
            // A passive wrapper never receives keyboard focus. Use its single
            // focusable child as the anchor so pointer and Tab share a target.
            uint32_t anchor = id;
            if (n.first_child != INLAY_UI_NONE) {
                const auto& child = s->tree.nodes[n.first_child];
                if (child.next_sibling == INLAY_UI_NONE &&
                    (child.kind == INLAY_UI_BUTTON || child.kind == INLAY_UI_INPUT ||
                     child.kind == INLAY_UI_CHECKBOX || child.kind == INLAY_UI_TOGGLE ||
                     child.kind == INLAY_UI_SELECT || child.kind == INLAY_UI_COMBOBOX)) {
                    anchor = etch_id_index(id, child.id);
                }
            }
            etch_set_tooltip_text(anchor, inlay_ui_frame_text(s, n.text));
        }
    } else if (n.kind == INLAY_UI_SPLIT) {
        auto sp = etch_split_desc_default();
        sp.id = id;
        sp.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        sp.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
        sp.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(0.f, 0.f));
        const bool has_min = (st.flags2 & Nf2HasMin) != 0u && cold != nullptr;
        const bool has_max = (st.flags2 & Nf2HasMax) != 0u && cold != nullptr;
        float ratio = (st.flags2 & Nf2HasValue) ? st.value : 0.5f;
        const float min_r = has_min ? std::fmin(0.95f, std::fmax(0.02f, float(cold->min_val))) : 0.0f;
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

        const bool explicit_w = has_explicit_w(s, st, cold);
        const bool explicit_h = has_explicit_h(s, st, cold);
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
        const float min_v = ((st.flags2 & Nf2HasMin) && cold) ? float(cold->min_val) : 0.f;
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
            track.width = has_explicit_w(s, st, cold)
                ? inlay_ui_resolve_sizing(s, st, cold, false, def_pb.width)
                : def_pb.width;
            track.height = has_explicit_h(s, st, cold)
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
            if (has_explicit_w(s, st, cold)) {
                pb.width = inlay_ui_resolve_sizing(s, st, cold, false, pb.width);
            }
            if (has_explicit_h(s, st, cold)) {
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
        const auto m = inlay_ui_control_metrics(s, st);
        sl.vertical = (st.flags & NfColumn) != 0u;
        sl.height_px = sl.vertical ? m.height * 5.f : m.height;
        if (sl.vertical) sl.width = etch_sizing_fixed(m.height);
        bool ended = false;
        sl.change_ended = &ended;
        sl.thumb_size_px = m.indicator - 4.f;
        sl.show_value = !(extra && (extra->flags2 & Cef2SliderHideValue));
        sl.min_value = ((st.flags2 & Nf2HasMin) && cold) ? float(cold->min_val) : 0.f;
        sl.max_value = ((st.flags2 & Nf2HasMax) && cold) ? cold->max_val : 1.f;
        if (sl.max_value <= sl.min_value) sl.max_value = sl.min_value + 1.f;
        const bool sl_ctrl = (st.flags2 & Nf2HasValue) != 0u;
        UncontrolledControlSlot* sl_us = sl_ctrl ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
        if (sl_us && !sl_us->initialized) {
            sl_us->initialized = true;
            sl_us->num_val = (extra && (extra->flags2 & Cef2HasDefaultVal)) ? extra->aux_f0 : sl.min_value;
        }
        float val = sl_ctrl ? st.value : (sl_us ? sl_us->num_val : sl.min_value);
        // A changed range also constrains retained defaults. Do this before
        // dispatch so correcting stale state cannot emit a synthetic onChange.
        val = std::clamp(val, sl.min_value, sl.max_value);
        if (sl_us && val != sl_us->num_val) {
            sl_us->num_val = val;
            sl_us->slider_snapped = false;
        }
        sl.id = id;
        sl.label = inlay_ui_frame_text(s, n.text);
        sl.value = &val;
        float upper = 0.f;
        if (extra && extra->slider_range) {
            upper = extra->aux_f1;
            sl.upper_value = &upper;
            sl.lower_label = inlay_ui_frame_text(s, inlay_ui_slice(s, extra->lower_label));
            sl.upper_label = inlay_ui_frame_text(s, inlay_ui_slice(s, extra->upper_label));
        }
        sl.step = ((st.flags2 & Nf2HasStep) && cold && cold->step >= 0.f) ? float(cold->step) : 0.f;
        if (sl.show_value && sl.step > 0.f) {
            const int places = std::max(slider_decimal(cold->step).places, slider_decimal(cold->min_val).places);
            static constexpr const char* formats[] = {"%.2f", "%.2f", "%.2f", "%.3f", "%.4f", "%.5f", "%.6f"};
            sl.format = places <= 6 ? formats[places] : "%.9g";
        }
        sl.disabled = disabled;
        if (has_explicit_w(s, st, cold)) {
            sl.width = inlay_ui_resolve_sizing(s, st, cold, false, sl.width);
        }
        if ((st.flags2 & Nf2HExplicit) && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val > 0.f) {
            sl.height_px = cold && (cold->cflags3 & Cf3TouchMinTarget) ? std::fmax(st.h_val, m.min_target) : st.h_val;
        }
        if (st.bg.set) sl.background = inlay_ui_resolve_color(st.bg, theme, sl.background);
        if (cold && cold->track_color.set) {
            sl.track_color = inlay_ui_resolve_color(cold->track_color, theme, sl.track_color);
        }
        if (extra && extra->slider_fill.set) sl.fill_color = inlay_ui_resolve_color(extra->slider_fill, theme, sl.fill_color);
        else if (st.color.set) sl.fill_color = inlay_ui_resolve_color(st.color, theme, sl.fill_color);
        if (extra) {
            if (extra->slider_hover_fill.set) sl.hover_fill_color = inlay_ui_resolve_color(extra->slider_hover_fill, theme, sl.hover_fill_color);
            if (extra->slider_active_fill.set) sl.active_fill_color = inlay_ui_resolve_color(extra->slider_active_fill, theme, sl.active_fill_color);
            if (extra->slider_thumb.set) sl.thumb_color = inlay_ui_resolve_color(extra->slider_thumb, theme, sl.thumb_color);
            if (extra->slider_hover_thumb.set) sl.hover_thumb_color = inlay_ui_resolve_color(extra->slider_hover_thumb, theme, sl.hover_thumb_color);
            if (extra->slider_active_thumb.set) sl.active_thumb_color = inlay_ui_resolve_color(extra->slider_active_thumb, theme, sl.active_thumb_color);
            if (extra->slider_border.set) sl.thumb_border_color = inlay_ui_resolve_color(extra->slider_border, theme, sl.thumb_border_color);
            if (extra->slider_focus.set) sl.focus_ring_color = inlay_ui_resolve_color(extra->slider_focus, theme, sl.focus_ring_color);
            if (extra->slider_style & SliderStyleTrackHeight) sl.track_height_px = extra->slider_track_h;
            if (extra->slider_style & SliderStyleThumbSize) sl.thumb_size_px = extra->slider_thumb_size;
            if (extra->slider_style & SliderStyleTrackRadius) sl.track_radius_px = extra->slider_track_radius;
            if (extra->slider_style & SliderStyleThumbRadius) sl.thumb_radius_px = extra->slider_thumb_radius;
            if (extra->slider_style & SliderStyleThumbBorderW) sl.thumb_border_width_px = extra->slider_border_w;
        }
        const bool changed = etch_slider(&sl);
        if (changed) {
            if (sl_us) {
                sl_us->num_val = val;
                sl_us->slider_snapped = sl.step > 0.f;
            }
            ext(s)->child_consumed_mask |= ConsumeClick;
        }
        const bool notify = changed && has_event(st.action, st.handler);
        const bool commit = ended && extra && has_event(extra->submit_action, extra->submit_handler);
        auto* form = (!disabled && extra && extra->field_name.len) ? ext(s)->active_form : nullptr;
        if ((notify || commit || form) && std::isfinite(val)) {
            const auto value = slider_number(sl, cold, changed || commit || (sl_us && sl_us->slider_snapped));
            char buf[kSliderNumberBytes];
            const int len = slider_json(buf, value);
            auto number = inlay_ui_frame_text(s, {buf, uint32_t(len), false});
            if (sl.upper_value) {
                sl.value = &upper;
                char high[kSliderNumberBytes];
                const int high_len = slider_json(high, slider_number(sl, cold, changed || commit));
                auto pair = arena_json_begin(s->etch, uint32_t(len + high_len + 4));
                arena_json_raw(pair, "[", 1u);
                arena_json_raw(pair, buf, uint32_t(len));
                arena_json_raw(pair, ",", 1u);
                arena_json_raw(pair, high, uint32_t(high_len));
                arena_json_raw(pair, "]", 1u);
                number = arena_json_finish(pair);
            }
            if (notify) inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, number);
            if (commit) inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->submit_action), extra->submit_handler, number);
            if (form) {
                (void)inlay_ui_form_push_field(s, form, {
                    id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)), number, EtchStr{}, true, true
                });
            }
        }
    } else if (n.kind == INLAY_UI_BADGE) {
        const uint8_t variant = extra ? extra->badge_variant : uint8_t(BadgeDefault);
        const bool has_dot = extra && (extra->flags & CefBadgeDot) != 0u;
        const bool has_content = n.text.length > 0u || n.first_child != INLAY_UI_NONE;
        const BadgeColors bc = resolve_badge_variant(variant, theme);

        if (has_dot && !has_content) {
            auto dot = etch_box_desc_default();
            dot.width = etch_sizing_fixed(8.f);
            dot.height = etch_sizing_fixed(8.f);
            dot.radius = etch_corners_all(4.f);
            dot.background = st.bg.set ? inlay_ui_resolve_color(st.bg, theme, bc.dot)
                           : st.color.set ? inlay_ui_resolve_color(st.color, theme, bc.dot)
                                          : bc.dot;
            dot.focusable = box_focusable(false);
            inlay_ui_populate_box_desc(s, st, theme, id, dot, use_layer);
            if (!dot.pointer_passthrough && !dot.focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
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
            box.focusable = box_focusable((st.flags & NfClickable) != 0u);
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            if (!box.pointer_passthrough && !box.focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
                box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            etch_begin_box(&box);

            const EtchColor fg = inlay_ui_resolve_live_text_color(s, st, cold, id, theme, bc.fg, false);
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
                if (inlay_ui_plain_label(s, at)) {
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
        const bool needs_asset = !(st.flags2 & Nf2HasSprite) && cold && cold->src.len > 0u;
        const auto animation = needs_asset ? inlay_ui_resolve_animated(s, id, *cold, &resolved)
                                           : InlayAnimationResult::NotAnimation;
        const bool has_resolved = needs_asset &&
            (animation == InlayAnimationResult::Frame ||
             (animation == InlayAnimationResult::NotAnimation &&
              inlay_ui_resolve_image(s, n.text, inlay_ui_slice(s, cold->src), &resolved))) &&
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
            ic.color = inlay_ui_resolve_live_text_color(s, st, cold, id, theme, theme.text_primary);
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
        const EtchColor fg = inlay_ui_resolve_live_text_color(s, st, cold, id, theme, theme.text_primary);
        const bool icon_passthrough = cold && (cold->cflags & CfPointerPassthrough) != 0u;
        const bool icon_interactive = !icon_passthrough && inlay_ui_node_captures_pointer(s, st, cold, extra);
        if (icon_id != ETCH_INVALID_ICON || st.bg.set || st.border_color.set ||
            (st.flags & (NfHasPadding | NfHasBorderWidth | NfRadiusSet | NfHasAlignSelf)) != 0u) {
            auto box = etch_box_desc_default();
            box.align_x = ETCH_ALIGN_X_CENTER;
            box.align_y = ETCH_ALIGN_Y_CENTER;
            box.width = etch_sizing_fit(0.f, 0.f);
            box.height = etch_sizing_fit(0.f, 0.f);
            box.focusable = !icon_passthrough && box_focusable((st.flags & NfClickable) != 0u);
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
        box.focusable = box_focusable(false);
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (!box.pointer_passthrough && !box.focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
            box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        }
        etch_begin_box(&box);
        if (n.text.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MONO);
            td.font_size_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 11.f;
            td.color = inlay_ui_resolve_live_text_color(s, st, cold, id, theme, theme.text_secondary);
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
        const bool text_focusable = box_focusable(
            (n.kind == INLAY_UI_LINK && !disabled) ||
            (cold && has_event(cold->on_focus_action, cold->on_focus_handler)));
        const bool text_interactive = text_captures_pointer || text_has_hover || text_focusable;
        const bool need_wrapper = text_interactive || inlay_ui_eff_bg(st, cold, dark).set || st.border_color.set ||
            (st.flags & (NfHasPadding | NfHasBorderWidth)) ||
            (cold && ((cold->cflags3 & Cf3MobileLayout) != 0u || (cold->cflags & CfHasMargin) != 0u ||
                      (cold->cflags2 & (Cf2HasInsets | Cf2HasHeroId)) != 0u ||
                      ((cold->cflags3 & Cf3HasPositionMode) != 0u && cold->position_mode != uint8_t(ETCH_POSITION_FLOW)))) ||
            (cold && (cold->w_min > 0.f || cold->w_max > 0.f || cold->h_min > 0.f || cold->h_max > 0.f)) ||
            (st.flags & (NfHasFlexGrow | NfHasFlexShrink | NfHasAlignSelf)) != 0u ||
            (st.flags2 & (Nf2WExplicit | Nf2HExplicit)) != 0u;
        const uint32_t text_elem_id = (need_wrapper && text_interactive) ? etch_id_index(id, 0x7E02u) : id;
        if (need_wrapper) {
            auto wbox = etch_box_desc_default();
            wbox.id = text_interactive ? id : etch_id_index(id, 0x7E01u);
            wbox.focusable = text_focusable;
            if (cold && (cold->cflags & CfPointerPassthrough) != 0u) {
                wbox.hitbox_behavior = ETCH_HITBOX_PASSTHROUGH;
            } else if (!text_captures_pointer && !text_focusable) {
                wbox.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            }
            // The same box resolver owns the painted background, responsive
            // width and clip. A text color pair must paint what check measures.
            inlay_ui_populate_box_desc(s, st, theme, wbox.id, wbox, use_layer);
            etch_begin_box(&wbox);
        }

        const float eff_fs = (st.flags & NfHasSize) ? st.font_size
                           : ((inh && inh->has_font_size) ? inh->font_size : st.font_size);
        const uint16_t eff_fid = (st.flags & NfHasFontId) ? st.font_id
                               : ((inh && inh->has_font_id) ? inh->font_id : uint16_t(ETCH_FONT_SANS));
        const EtchColor base_col = inlay_ui_resolve_live_text_color(
            s, st, cold, id, theme, (n.kind == INLAY_UI_LINK) ? theme.accent : theme.text_primary);
        const float eff_lh = inlay_ui_line_height(st, cold, eff_fs, inh);
        const float eff_ls = (cold && (cold->cflags & CfHasLetterSpacing)) ? cold->letter_spacing
                           : ((inh && inh->has_letter_spacing) ? inh->letter_spacing : 0.f);

        bool span_clicked = false;
        uint8_t span_bubbled = 0u;
        if ((st.flags2 & Nf2RichInline) != 0u && n.first_child != INLAY_UI_NONE) {
            const uint32_t cap = rich_node_count(s, n.first_child);
            auto* spans = static_cast<EtchTextSpan*>(
                etch_frame_arena_alloc(s->etch, size_t(cap) * sizeof(EtchTextSpan), alignof(EtchTextSpan)));
            auto* clickables = static_cast<ClickableSpanRef*>(
                etch_frame_arena_alloc(s->etch, size_t(cap) * sizeof(ClickableSpanRef), alignof(ClickableSpanRef)));
            if (cap && spans && clickables) {
                RichSpanCollectCtx rctx = {s, theme, dark, spans, 0u, cap, clickables, 0u, cap};
                InlineStyleState root_ist = {};
                root_ist.color = base_col;
                root_ist.font_size = eff_fs;
                root_ist.font_id = eff_fid;
                root_ist.letter_spacing = eff_ls;
                root_ist.underline = (n.kind == INLAY_UI_LINK);
                root_ist.disabled = disabled;
                root_ist.click_node_idx = INLAY_UI_NONE;
                root_ist.link_ref = INLAY_UI_NONE;
                for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                    collect_rich_spans_rec(rctx, at, id, root_ist);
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
                        // Hover runs keep their own pointer ID but do not duplicate the parent Tab stop.
                        const bool link_owner = click_ni == sp_ni && s->tree.nodes[sp_ni].kind == INLAY_UI_LINK;
                        if (link_owner) {
                            const auto& cl_st = s->tree.styles[click_ni];
                            const ColdVisualStyle* cl_c = inlay_ui_get_cold(s, cl_st);
                            const EtchStr href = (cl_c && (cl_c->cflags2 & Cf2HasLabelStr) && cl_c->label_str.len > 0u)
                                ? inlay_ui_slice(s, cl_c->label_str)
                                : EtchStr{};
                            const EtchStr span_lbl = link_label(s, click_ni);
                            const uint32_t link_states = sp_clickable ? ETCH_A11Y_STATE_NONE : ETCH_A11Y_STATE_DISABLED;
                            const auto* link_extra = get_core_extra(s, click_ni);
                            const bool can_focus = !link_extra || !(link_extra->flags2 & Cef2NotFocusable);
                            uint32_t link_acts = sp_clickable ? etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS) : 0u;
                            if (sp_clickable && can_focus) link_acts |= etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS);
                            const uint32_t link_id = rctx.clickables[ci].focus_id;
                            if (!link_id) continue;
                            if (link_id != sp_id) inlay_ui_stamp_drawn(s, click_ni, link_id);
                            etch_emit_a11y_node(link_id, ETCH_A11Y_LINK, inlay_ui_frame_text(s, span_lbl),
                                                inlay_ui_frame_text(s, href), link_states, link_acts, 0.f, {});
                        }
                        if (sp_clickable) {
                            const bool link_key = link_owner && etch_focused(rctx.clickables[ci].focus_id) &&
                                (etch_key_pressed(SDLK_RETURN, false) || etch_key_pressed(SDLK_KP_ENTER, false) || etch_key_pressed(SDLK_SPACE, false));
                            if (link_key || etch_clicked(sp_id)) {
                                const auto& cl_st = s->tree.styles[click_ni];
                                const ColdVisualStyle* cl_c = inlay_ui_get_cold(s, cl_st);
                                if (has_event(cl_st.action, cl_st.handler)) {
                                    EtchStr payload = ETCH_STR_LIT("null");
                                    if (cl_c && (cl_c->cflags2 & Cf2HasLabelStr)) {
                                        const EtchStr href = inlay_ui_slice(s, cl_c->label_str);
                                        payload = inlay_ui_input_json(s->etch, href.chars, href.length);
                                    }
                                    const bool is_link_node = (s->tree.nodes[click_ni].kind == INLAY_UI_LINK);
                                    inlay_ui_queue_event(s, events, inlay_ui_slice(s, cl_st.action),
                                                         cl_st.handler, payload, !is_link_node);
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

        if (n.kind == INLAY_UI_LINK) {
            const EtchStr href = (cold && (cold->cflags2 & Cf2HasLabelStr) && cold->label_str.len > 0u)
                ? inlay_ui_slice(s, cold->label_str)
                : EtchStr{};
            const EtchStr link_lbl = link_label(s, index);
            const uint32_t link_states = disabled ? ETCH_A11Y_STATE_DISABLED : ETCH_A11Y_STATE_NONE;
            const uint32_t link_acts = disabled ? 0u
                : (etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS));
            etch_emit_a11y_node(id, ETCH_A11Y_LINK, inlay_ui_frame_text(s, link_lbl),
                                inlay_ui_frame_text(s, href), link_states, link_acts, 0.f, {});
        }
        if (need_wrapper) etch_end_box();
        if (!span_clicked && n.kind == INLAY_UI_LINK) {
            uint8_t link_consumed = 0u;
            if (!disabled && has_event(st.action, st.handler) &&
                (is_activated(id) || ((span_bubbled & ConsumeClick) != 0u)))
            {
                EtchStr payload = ETCH_STR_LIT("null");
                if (cold && (cold->cflags2 & Cf2HasLabelStr)) {
                    const EtchStr href = inlay_ui_slice(s, cold->label_str);
                    payload = inlay_ui_input_json(s->etch, href.chars, href.length);
                }
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, payload, false);
                link_consumed = ConsumeClick;
                ext(s)->child_consumed_mask |= ConsumeClick;
            }
            if (!disabled && etch_hovered(id) && !(cold && (cold->cflags & CfHasCursor))) {
                etch_set_cursor(ETCH_CURSOR_HAND);
            }
            dispatch_box_interaction(s, st, cold, extra, id, events, link_consumed, span_bubbled);
        } else if (!span_clicked && text_interactive) {
            dispatch_box_interaction(s, st, cold, extra, id, events, 0u, span_bubbled);
        } else if (!span_clicked && span_bubbled != 0u) {
            ext(s)->child_bubbled_mask |= span_bubbled;
        }
        if (cold && (cold->cflags & CfHasCursor) && etch_hovered(id)) {
            etch_set_cursor(cold->cursor);
        }
    }
    } // !inlay_ui_is_ext_widget
    if (placed_leaf) etch_end_box();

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
        const EtchStr desc = inlay_ui_slice(s, extra->a11y_description);
        const EtchStr adesc = (extra->flags2 & Cef2DescribedBy) ? resolve_description(s, desc) : desc;
        if (albl.length > 0u) {
            aov.label = inlay_ui_frame_text(s, albl);
            aov.has_label = true;
        }
        if (adesc.length > 0u) {
            const bool has_live_value =
                n.kind == INLAY_UI_INPUT || n.kind == INLAY_UI_SLIDER || n.kind == INLAY_UI_PROGRESS ||
                n.kind == INLAY_UI_CODE_EDITOR || n.kind == INLAY_UI_COMBOBOX || n.kind == INLAY_UI_SELECT ||
                n.kind == INLAY_UI_TOGGLE || n.kind == INLAY_UI_CHECKBOX || n.kind == INLAY_UI_DATE_PICKER;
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
