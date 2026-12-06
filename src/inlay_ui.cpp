#include "inlay_ui_internal.h"
#include <cstring>

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_keycode.h>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }

inline bool has_event(TextSlice action, uint32_t handler) noexcept {
    return action.len > 0u || handler != INLAY_UI_NONE;
}

inline const CoreNodeExtra* get_core_extra(const InlaySurface* s, uint32_t node_index) noexcept {
    return inlay_ui_get_core_extra(s, node_index);
}

CoreNodeExtra* ensure_core_extra(InlaySurface* s, uint32_t node_index) {
    const uint32_t existing = s->tree.node_extra_idx[node_index];
    if (existing != INLAY_UI_NONE && existing < s->tree.core_extra_count) {
        return &s->tree.core_extras[existing];
    }
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.core_extras, s->tree.core_extra_count,
                                             s->tree.core_extra_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return nullptr;
    auto& cx = s->tree.core_extras[idx];
    cx = {};
    cx.dbl_handler = INLAY_UI_NONE;
    cx.rclick_handler = INLAY_UI_NONE;
    cx.long_press_handler = INLAY_UI_NONE;
    cx.navigation_actions = INLAY_UI_NONE;
    cx.submit_handler = INLAY_UI_NONE;
    cx.invalid_handler = INLAY_UI_NONE;
    s->tree.node_extra_idx[node_index] = idx;
    return &cx;
}

bool is_container_kind(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_BOX:
        case INLAY_UI_SCROLL:
        case INLAY_UI_CARD:
        case INLAY_UI_FORM:
        case INLAY_UI_SPACER:
        case INLAY_UI_MODAL:
        case INLAY_UI_POPOVER:
        case INLAY_UI_TOOLTIP:
        case INLAY_UI_SPLIT:
        case INLAY_UI_SLOT:
        case INLAY_UI_PORTAL:
        case INLAY_UI_TABS:
        case INLAY_UI_COMBOBOX:
        case INLAY_UI_DIVIDER:
        case INLAY_UI_INPUT:
        case INLAY_UI_BUTTON:
        case INLAY_UI_BADGE:
        case INLAY_UI_TREE:
        case INLAY_UI_TREE_ITEM:
        case INLAY_UI_MENU:
        case INLAY_UI_CONTEXT_MENU:
        case INLAY_UI_ACCORDION:
        case INLAY_UI_TOAST:
        case INLAY_UI_VIRTUAL_LIST:
        case INLAY_UI_TABLE:
        case INLAY_UI_AVATAR:
        case INLAY_UI_SKELETON:
        case INLAY_UI_CODE_EDITOR:
        case INLAY_UI_DOCK_SPACE:
        case INLAY_UI_DOCK_PANE:
        case INLAY_UI_SHEET:
        case INLAY_UI_HOVER_CARD:
        case INLAY_UI_RADIO_GROUP:
        case INLAY_UI_TOGGLE_GROUP:
        case INLAY_UI_COLOR_PICKER:
        case INLAY_UI_VIEW_ZONE:
        case INLAY_UI_DIFF_VIEW:
        case INLAY_UI_PRESENCE:
        case INLAY_UI_TAB:
        case INLAY_UI_SELECT:
        case INLAY_UI_SELECT_TRIGGER:
        case INLAY_UI_OPTION:
        case INLAY_UI_MENU_ITEM:
        case INLAY_UI_TABLE_HEADER:
        case INLAY_UI_TABLE_ROW:
        case INLAY_UI_TABLE_CELL:
        case INLAY_UI_INPUT_GROUP:
        case INLAY_UI_CANVAS:
        case INLAY_UI_SWIPEABLE:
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

bool ensure_json_scratch(InlaySurface* s, uint32_t need) noexcept {
    if (need <= s->json_scratch_cap) return true;
    uint32_t new_cap = s->json_scratch_cap ? s->json_scratch_cap : 4096u;
    const uint32_t hard = static_cast<uint32_t>(kAsyncPayloadLimit) + 1u;
    if (need > hard) return false;
    while (new_cap < need) {
        if (new_cap >= hard / 2u) {
            new_cap = hard;
            break;
        }
        new_cap *= 2u;
    }
    if (new_cap < need) new_cap = need;
    auto* nb = static_cast<char*>(SDL_realloc(s->json_scratch, new_cap));
    if (!nb) return false;
    s->json_scratch = nb;
    s->json_scratch_cap = new_cap;
    return true;
}

JSValue parse_json(InlaySurface* s, EtchStr json, uint32_t max_bytes = 0u) {
    const uint32_t limit = max_bytes > 0u
        ? max_bytes
        : (s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes);
    if (json.length > limit) {
        return JS_ThrowRangeError(s->js, "JSON payload exceeds limit");
    }
    if (!ensure_json_scratch(s, json.length + 1u)) {
        return JS_ThrowOutOfMemory(s->js);
    }
    if (json.length > 0u) {
        std::memcpy(s->json_scratch, json.chars, json.length);
    }
    s->json_scratch[json.length] = '\0';
    return JS_ParseJSON(s->js, s->json_scratch, json.length, "<json>");
}

void record_error(InlaySurface* s, const char* message) {
    if (s->stats.has_error && !std::strcmp(s->error, message)) return;
    inlay_ui_retire_async_actions(s);
    std::snprintf(s->error, sizeof(s->error), "%s", message);
    s->stats.has_error = true;
    if (!ext(s)->host_surface) etch_request_redraw(s->etch);
}

void record_reload_error(InlaySurface* s, const char* message) {
    if (!s->loaded || s->stats.has_error) {
        record_error(s, message);
        return;
    }
    auto* storage = ext(s);
    if (storage->reload_error && std::strcmp(s->error, message) == 0) return;
    std::snprintf(s->error, sizeof(s->error), "%s", message);
    storage->reload_error = true;
    etch_request_redraw(s->etch);
}

int interrupt(JSContext*, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    if (s->deadline && SDL_GetPerformanceCounter() >= s->deadline) {
        s->timed_out = true;
        return 1;
    }
    return 0;
}

void begin_tick(InlaySurface* s, double budget_scale = 1.0) {
    s->running = true;
    s->timed_out = false;
    double ms = double(s->desc.max_tick_ms);
    if (budget_scale > 1.0) {
        const double scaled = ms * budget_scale;
        const double load_cap = (ms > 100.0) ? ms : 100.0;
        ms = (scaled < load_cap) ? scaled : load_cap;
    } else if (budget_scale > 0.0 && budget_scale < 1.0) {
        ms *= budget_scale;
    }
    if (ms > double(kMaxTickMsHardCap)) ms = double(kMaxTickMsHardCap);
    s->deadline =
        SDL_GetPerformanceCounter() + uint64_t(ms * s->frequency / 1000.0);
    ++s->stats.js_ticks;
}

void clear_handlers(InlaySurface* s) {
    if (s->js) {
        for (uint32_t i = 0u; i < s->tree.handler_count; ++i) {
            JS_FreeValue(s->js, s->tree.handlers[i]);
        }
    }
    s->tree.handler_count = 0u;
}

bool ensure_node_capacity_for(InlaySurface* s, uint32_t extra) {
    if (extra > s->desc.max_nodes || s->tree.node_count > s->desc.max_nodes - extra) return false;
    const uint32_t need = s->tree.node_count + extra;
    if (need <= s->tree.node_capacity) return true;
    uint32_t cap = s->tree.node_capacity ? s->tree.node_capacity : 256u;
    while (cap < need) {
        if (cap > s->desc.max_nodes / 2u) {
            cap = s->desc.max_nodes;
            break;
        }
        cap *= 2u;
    }
    if (cap > s->desc.max_nodes) cap = s->desc.max_nodes;
    auto* nn = static_cast<InlayUiNode*>(SDL_realloc(s->tree.nodes, size_t(cap) * sizeof(InlayUiNode)));
    if (!nn) return false;
    s->tree.nodes = nn;
    auto* ns = static_cast<NodeStyle*>(SDL_realloc(s->tree.styles, size_t(cap) * sizeof(NodeStyle)));
    if (!ns) return false;
    s->tree.styles = ns;
    auto* e = ext(s);
    auto* nx = static_cast<uint32_t*>(SDL_realloc(s->tree.node_extra_idx, size_t(cap) * sizeof(uint32_t)));
    if (!nx) return false;
    s->tree.node_extra_idx = nx;
    if (!e->host_surface && e->node_drawn_ids && cap > e->node_drawn_cap) {
        auto* nd = static_cast<uint32_t*>(SDL_realloc(e->node_drawn_ids, size_t(cap) * sizeof(uint32_t)));
        if (!nd) return false;
        std::memset(nd + e->node_drawn_cap, 0, size_t(cap - e->node_drawn_cap) * sizeof(uint32_t));
        e->node_drawn_ids = nd;
        e->node_drawn_cap = cap;
    }
    s->tree.node_capacity = cap;
    return true;
}

bool ensure_node_capacity(InlaySurface* s) {
    return ensure_node_capacity_for(s, 1u);
}

// Rebase all raw EtchStr pointers into s->tree.text after s->tree.text grows/moves.
bool ensure_text_space(InlaySurface* s, size_t extra) {
    if (extra == 0u) return true;
    if (extra > size_t(s->desc.max_text_bytes - s->tree.text_used)) {
        JS_ThrowInternalError(s->js, "UI text capacity exceeded");
        return false;
    }
    const uint32_t needed = s->tree.text_used + static_cast<uint32_t>(extra);
    if (needed <= s->tree.text_capacity) return true;
    const char* old_base = s->tree.text;
    const uint32_t old_used = s->tree.text_used;
    const uint32_t init_cap = s->desc.max_text_bytes < kInitTextBytes ? s->desc.max_text_bytes : kInitTextBytes;
    if (!inlay_grow_pod(s->tree.text, s->tree.text_capacity, needed, init_cap, s->desc.max_text_bytes)) {
        JS_ThrowInternalError(s->js, "UI text allocation failed");
        return false;
    }
    if (old_base && s->tree.text != old_base && old_used > 0u) {
        const char* old_end = old_base + old_used;
        for (uint32_t i = 0u; i < s->tree.node_count; ++i) {
            const char* p = s->tree.nodes[i].text.chars;
            if (p >= old_base && p < old_end) {
                s->tree.nodes[i].text.chars = s->tree.text + (p - old_base);
            }
        }
        for (uint32_t i = 0u; i < s->tree.item_pool_count; ++i) {
            const char* p = s->tree.item_pool[i].chars;
            if (p >= old_base && p < old_end) {
                s->tree.item_pool[i].chars = s->tree.text + (p - old_base);
            }
        }
    }
    return true;
}

TextSlice append_text_raw(InlaySurface* s, const char* chars, size_t len) {
    if (len == 0u || !chars) return {};
    if (!ensure_text_space(s, len)) return {};
    const uint32_t off = s->tree.text_used;
    std::memcpy(s->tree.text + off, chars, len);
    s->tree.text_used += static_cast<uint32_t>(len);
    return {off, static_cast<uint32_t>(len)};
}

uint32_t hash_slot_id(uint32_t slot, InlayUiKind kind) noexcept {
    const uint32_t pair[2] = {uint32_t(kind) + 1u, slot};
    const uint32_t h = inlay_fnv1a_32(pair, sizeof(pair));
    return h ? h : 1u;
}

bool hash_js_val_id(InlaySurface* s, JSValueConst v, uint32_t seed, uint32_t* out) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return false;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_INT) {
        const int32_t iv = JS_VALUE_GET_INT(v);
        char buf[16];
        char* p = buf + sizeof(buf);
        uint32_t u = iv < 0 ? (0u - static_cast<uint32_t>(iv)) : static_cast<uint32_t>(iv);
        do {
            *--p = static_cast<char>('0' + (u % 10u));
            u /= 10u;
        } while (u != 0u);
        if (iv < 0) *--p = '-';
        const size_t n = static_cast<size_t>((buf + sizeof(buf)) - p);
        const uint32_t h = inlay_fnv1a_32(p, n, seed);
        *out = h ? h : 1u;
        return true;
    }
    size_t n = 0u;
    const char* chars = JS_ToCStringLen(s->js, &n, v);
    const bool ok = chars && n > 0u;
    if (ok) {
        const uint32_t h = inlay_fnv1a_32(chars, n, seed);
        *out = h ? h : 1u;
    }
    if (chars) JS_FreeCString(s->js, chars);
    return ok;
}

bool hash_string_prop_atom(InlaySurface* s, JSValueConst props, JSAtom atom, uint32_t seed, uint32_t* out) {
    const JSValue v = JS_GetProperty(s->js, props, atom);
    const bool ok = hash_js_val_id(s, v, seed, out);
    JS_FreeValue(s->js, v);
    return ok;
}

// Helper moved to inlay_ui_hmr.cpp: inlay_ui_clear_timers, inlay_ui_finish_tick_ex, inlay_ui_rejection_tracker.

static void parse_value_str_or_int(InlaySurface* s, JSValueConst props, NodeStyle& st) noexcept {
    const JSValue vv = JS_GetPropertyStr(s->js, props, "value");
    if (JS_IsString(vv)) {
        const TextSlice sl = inlay_ui_copy_text_slice(s, vv);
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->value_str = sl;
            c->cflags2 |= Cf2HasValueStr;
        }
    } else if (JS_IsNumber(vv)) {
        int32_t iv = 0;
        if (JS_ToInt32(s->js, &iv, vv) == 0) {
            st.int_value = iv;
            st.flags2 |= Nf2HasValue;
        }
    }
    JS_FreeValue(s->js, vv);
}

static void parse_keyed_str_or_int_value(InlaySurface* s, JSValueConst props, NodeStyle& st,
                                         const char* const str_keys[3],
                                         const char* const int_keys[3], int32_t max_idx) noexcept {
    bool got_str_val = false;
    for (int vi = 0; vi < 3; ++vi) {
        const JSValue vv = JS_GetPropertyStr(s->js, props, str_keys[vi]);
        if (JS_IsString(vv)) {
            const TextSlice sl = inlay_ui_copy_text_slice(s, vv);
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->value_str = sl;
                c->cflags2 |= Cf2HasValueStr;
            }
            got_str_val = true;
            JS_FreeValue(s->js, vv);
            break;
        }
        JS_FreeValue(s->js, vv);
    }
    if (!got_str_val) {
        int32_t idx = 0;
        if (inlay_ui_opt_int_prop(s, props, int_keys[0], -1, max_idx, &idx) ||
            inlay_ui_opt_int_prop(s, props, int_keys[1], -1, max_idx, &idx) ||
            inlay_ui_opt_int_prop(s, props, int_keys[2], -1, max_idx, &idx)) {
            st.int_value = idx;
            st.flags2 |= Nf2HasValue;
        }
    }
}

bool save_state(InlaySurface* s, const char* bytes, size_t length) {
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (length > limit) {
        record_error(s, "State JSON exceeds max_state_bytes");
        return false;
    }
    if (length + 1u > s->state_capacity) {
        uint32_t cap = s->state_capacity ? s->state_capacity : 128u;
        while (cap < length + 1u) cap *= 2u;
        auto* data = static_cast<char*>(SDL_realloc(s->state, cap));
        if (!data) {
            record_error(s, "State storage allocation failed");
            return false;
        }
        s->state = data;
        s->state_capacity = cap;
    }
    std::memmove(s->state, bytes, length);
    s->state[length] = '\0';
    s->state_size = static_cast<uint32_t>(length);
    return true;
}

template <typename Fn>
bool peek_str_prop(InlaySurface* s, JSValueConst object, const char* name, Fn&& fn) {
    const JSValue v = JS_GetPropertyStr(s->js, object, name);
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

bool parse_color_prop(InlaySurface* s, JSValueConst obj, const char* name, ColorRef* out) {
    return peek_str_prop(s, obj, name, [&](const char* chars, size_t len) noexcept {
        const ColorRef c = inlay_ui_parse_color(chars, len);
        if (!c.set) return false;
        *out = c;
        return true;
    });
}

bool read_float_val(InlaySurface* s, JSValueConst v, const char* name, float* out,
                    double min_v, double max_v, bool unbounded = false) {
    double value = 0.0;
    if (JS_ToFloat64(s->js, &value, v) < 0) return false;
    const float narrowed = static_cast<float>(value);
    if (!std::isfinite(value) || !std::isfinite(narrowed) ||
        (!unbounded && (value < min_v || value > max_v))) {
        JS_ThrowTypeError(s->js, "Invalid UI numeric property: %s", name);
        return false;
    }
    *out = narrowed;
    return true;
}

bool read_vec2_array(InlaySurface* s, JSValueConst arr, const char* name, float* ox, float* oy,
                     double min_v, double max_v) {
    const JSValue v0 = JS_GetPropertyUint32(s->js, arr, 0u);
    const JSValue v1 = JS_GetPropertyUint32(s->js, arr, 1u);
    float x = *ox;
    float y = *oy;
    bool ok = false;
    if (!JS_IsUndefined(v0) && !JS_IsUndefined(v1)) {
        ok = read_float_val(s, v0, name, &x, min_v, max_v) &&
             read_float_val(s, v1, name, &y, min_v, max_v);
    }
    JS_FreeValue(s->js, v0);
    JS_FreeValue(s->js, v1);
    if (ok) {
        *ox = x;
        *oy = y;
    }
    return ok;
}

bool parse_align_x(const char* chars, size_t len, EtchAlignX* out) noexcept {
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

bool parse_align_y(const char* chars, size_t len, EtchAlignY* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "top") || inlay_ui_str_eq(chars, len, "start")) {
        *out = ETCH_ALIGN_Y_TOP;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "center")) {
        *out = ETCH_ALIGN_Y_CENTER;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "bottom") || inlay_ui_str_eq(chars, len, "end")) {
        *out = ETCH_ALIGN_Y_BOTTOM;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "baseline")) {
        *out = ETCH_ALIGN_Y_BASELINE;
        return true;
    }
    return false;
}

bool parse_justify_token(const char* chars, size_t len, EtchJustify* out, bool space_only = false) noexcept {
    if (inlay_ui_str_eq(chars, len, "between") || inlay_ui_str_eq(chars, len, "space-between")) {
        *out = ETCH_JUSTIFY_SPACE_BETWEEN;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "around") || inlay_ui_str_eq(chars, len, "space-around")) {
        *out = ETCH_JUSTIFY_SPACE_AROUND;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "evenly") || inlay_ui_str_eq(chars, len, "space-evenly")) {
        *out = ETCH_JUSTIFY_SPACE_EVENLY;
        return true;
    }
    if (space_only) return false;
    if (inlay_ui_str_eq(chars, len, "start") || inlay_ui_str_eq(chars, len, "left") ||
        inlay_ui_str_eq(chars, len, "flex-start")) {
        *out = ETCH_JUSTIFY_START;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "center")) {
        *out = ETCH_JUSTIFY_CENTER;
        return true;
    }
    if (inlay_ui_str_eq(chars, len, "end") || inlay_ui_str_eq(chars, len, "right") ||
        inlay_ui_str_eq(chars, len, "flex-end")) {
        *out = ETCH_JUSTIFY_END;
        return true;
    }
    return false;
}

bool parse_align_self_token(const char* chars, size_t len, EtchAlignSelf* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "auto")) { *out = ETCH_ALIGN_SELF_AUTO; return true; }
    if (inlay_ui_str_eq(chars, len, "start") || inlay_ui_str_eq(chars, len, "flex-start")) {
        *out = ETCH_ALIGN_SELF_START; return true;
    }
    if (inlay_ui_str_eq(chars, len, "center")) { *out = ETCH_ALIGN_SELF_CENTER; return true; }
    if (inlay_ui_str_eq(chars, len, "end") || inlay_ui_str_eq(chars, len, "flex-end")) {
        *out = ETCH_ALIGN_SELF_END; return true;
    }
    if (inlay_ui_str_eq(chars, len, "stretch")) { *out = ETCH_ALIGN_SELF_STRETCH; return true; }
    if (inlay_ui_str_eq(chars, len, "baseline")) { *out = ETCH_ALIGN_SELF_BASELINE; return true; }
    return false;
}

bool parse_elevation_token(const char* chars, size_t len, EtchElevation* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "none")) { *out = ETCH_ELEVATION_NONE; return true; }
    if (inlay_ui_str_eq(chars, len, "sm")) { *out = ETCH_ELEVATION_SM; return true; }
    if (inlay_ui_str_eq(chars, len, "md")) { *out = ETCH_ELEVATION_MD; return true; }
    if (inlay_ui_str_eq(chars, len, "lg")) { *out = ETCH_ELEVATION_LG; return true; }
    if (inlay_ui_str_eq(chars, len, "xl")) { *out = ETCH_ELEVATION_XL; return true; }
    return false;
}

bool parse_attach_token(const char* chars, size_t len, EtchAttachTo* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "none")) { *out = ETCH_ATTACH_NONE; return true; }
    if (inlay_ui_str_eq(chars, len, "parent")) { *out = ETCH_ATTACH_PARENT; return true; }
    if (inlay_ui_str_eq(chars, len, "root")) { *out = ETCH_ATTACH_ROOT; return true; }
    if (inlay_ui_str_eq(chars, len, "element")) { *out = ETCH_ATTACH_ELEMENT; return true; }
    return false;
}

bool parse_anchor_token(const char* chars, size_t len, EtchAnchor* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "top-left") || inlay_ui_str_eq(chars, len, "topLeft")) {
        *out = ETCH_ANCHOR_TOP_LEFT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "top-center") || inlay_ui_str_eq(chars, len, "topCenter")) {
        *out = ETCH_ANCHOR_TOP_CENTER; return true;
    }
    if (inlay_ui_str_eq(chars, len, "top-right") || inlay_ui_str_eq(chars, len, "topRight")) {
        *out = ETCH_ANCHOR_TOP_RIGHT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "center-left") || inlay_ui_str_eq(chars, len, "centerLeft")) {
        *out = ETCH_ANCHOR_CENTER_LEFT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "center")) { *out = ETCH_ANCHOR_CENTER; return true; }
    if (inlay_ui_str_eq(chars, len, "center-right") || inlay_ui_str_eq(chars, len, "centerRight")) {
        *out = ETCH_ANCHOR_CENTER_RIGHT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "bottom-left") || inlay_ui_str_eq(chars, len, "bottomLeft")) {
        *out = ETCH_ANCHOR_BOTTOM_LEFT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "bottom-center") || inlay_ui_str_eq(chars, len, "bottomCenter")) {
        *out = ETCH_ANCHOR_BOTTOM_CENTER; return true;
    }
    if (inlay_ui_str_eq(chars, len, "bottom-right") || inlay_ui_str_eq(chars, len, "bottomRight")) {
        *out = ETCH_ANCHOR_BOTTOM_RIGHT; return true;
    }
    return false;
}

bool parse_cursor_token(const char* chars, size_t len, EtchCursor* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "arrow") || inlay_ui_str_eq(chars, len, "default")) {
        *out = ETCH_CURSOR_ARROW; return true;
    }
    if (inlay_ui_str_eq(chars, len, "hand") || inlay_ui_str_eq(chars, len, "pointer")) {
        *out = ETCH_CURSOR_HAND; return true;
    }
    if (inlay_ui_str_eq(chars, len, "ibeam") || inlay_ui_str_eq(chars, len, "text")) {
        *out = ETCH_CURSOR_IBEAM; return true;
    }
    if (inlay_ui_str_eq(chars, len, "ew-resize") || inlay_ui_str_eq(chars, len, "col-resize") ||
        inlay_ui_str_eq(chars, len, "resize-ew")) {
        *out = ETCH_CURSOR_RESIZE_EW; return true;
    }
    if (inlay_ui_str_eq(chars, len, "ns-resize") || inlay_ui_str_eq(chars, len, "row-resize") ||
        inlay_ui_str_eq(chars, len, "resize-ns")) {
        *out = ETCH_CURSOR_RESIZE_NS; return true;
    }
    if (inlay_ui_str_eq(chars, len, "nwse-resize") || inlay_ui_str_eq(chars, len, "resize-nwse")) {
        *out = ETCH_CURSOR_RESIZE_NWSE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "nesw-resize") || inlay_ui_str_eq(chars, len, "resize-nesw")) {
        *out = ETCH_CURSOR_RESIZE_NESW; return true;
    }
    if (inlay_ui_str_eq(chars, len, "move") || inlay_ui_str_eq(chars, len, "grab") ||
        inlay_ui_str_eq(chars, len, "grabbing")) {
        *out = ETCH_CURSOR_MOVE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "not-allowed")) {
        *out = ETCH_CURSOR_NOT_ALLOWED; return true;
    }
    if (inlay_ui_str_eq(chars, len, "crosshair")) {
        *out = ETCH_CURSOR_CROSSHAIR; return true;
    }
    return false;
}

bool parse_font_weight_token(const char* chars, size_t len, uint16_t* out) noexcept {
    if (inlay_ui_str_eq(chars, len, "bold") || inlay_ui_str_eq(chars, len, "700")) {
        *out = ETCH_FONT_BOLD; return true;
    }
    if (inlay_ui_str_eq(chars, len, "semibold") || inlay_ui_str_eq(chars, len, "semi-bold") ||
        inlay_ui_str_eq(chars, len, "600")) {
        *out = ETCH_FONT_SEMIBOLD; return true;
    }
    if (inlay_ui_str_eq(chars, len, "medium") || inlay_ui_str_eq(chars, len, "500")) {
        *out = ETCH_FONT_MEDIUM; return true;
    }
    if (inlay_ui_str_eq(chars, len, "italic")) { *out = ETCH_FONT_ITALIC; return true; }
    if (inlay_ui_str_eq(chars, len, "mono")) { *out = ETCH_FONT_MONO; return true; }
    if (inlay_ui_str_eq(chars, len, "regular") || inlay_ui_str_eq(chars, len, "normal") ||
        inlay_ui_str_eq(chars, len, "400")) {
        *out = ETCH_FONT_SANS; return true;
    }
    return false;
}

bool parse_sizing_prop(InlaySurface* s, JSValueConst props, const char* name,
                       uint8_t* out_kind, float* out_val, uint16_t* io_flags2, uint16_t explicit_bit) {
    const JSValue v = JS_GetPropertyStr(s->js, props, name);
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    if (JS_IsString(v)) {
        size_t n = 0u;
        const char* chars = JS_ToCStringLen(s->js, &n, v);
        bool ok = false;
        if (chars) {
            if (inlay_ui_str_eq(chars, n, "grow") || inlay_ui_str_eq(chars, n, "fill")) {
                *out_kind = uint8_t(ETCH_SIZING_GROW);
                *out_val = 0.f;
                *io_flags2 |= explicit_bit;
                ok = true;
            } else if (inlay_ui_str_eq(chars, n, "fit") || inlay_ui_str_eq(chars, n, "auto")) {
                *out_kind = uint8_t(ETCH_SIZING_FIT);
                *out_val = 0.f;
                *io_flags2 |= explicit_bit;
                ok = true;
            } else if (n > 1u && chars[n - 1u] == '%' && n < 32u) {
                char buf[32] = {};
                std::memcpy(buf, chars, n - 1u);
                char* end = nullptr;
                const float pct = std::strtof(buf, &end);
                if (end != buf && *end == '\0' && std::isfinite(pct) && pct >= 0.f && pct <= 100.f) {
                    *out_kind = uint8_t(ETCH_SIZING_PERCENT);
                    *out_val = pct * 0.01f;
                    *io_flags2 |= explicit_bit;
                    ok = true;
                }
            } else if (n > 0u && n < 32u) {
                char buf[32] = {};
                std::memcpy(buf, chars, n);
                char* end = nullptr;
                const float px = std::strtof(buf, &end);
                if (end != buf && *end == '\0' && std::isfinite(px) && px >= -1.f && px <= 16384.f) {
                    if (px < 0.f) {
                        *out_kind = uint8_t(ETCH_SIZING_GROW);
                        *out_val = 0.f;
                        *io_flags2 |= explicit_bit;
                    } else if (px > 0.f) {
                        *out_kind = uint8_t(ETCH_SIZING_FIXED);
                        *out_val = px;
                        *io_flags2 |= explicit_bit;
                    }
                    ok = true;
                }
            }
            JS_FreeCString(s->js, chars);
        }
        JS_FreeValue(s->js, v);
        if (!ok) JS_ThrowTypeError(s->js, "Invalid UI sizing property: %s", name);
        return ok;
    }
    float num = 0.f;
    const bool ok = read_float_val(s, v, name, &num, -1.0, 16384.0);
    JS_FreeValue(s->js, v);
    if (!ok) return false;
    if (num < 0.f) {
        *out_kind = uint8_t(ETCH_SIZING_GROW);
        *out_val = 0.f;
        *io_flags2 |= explicit_bit;
    } else if (num > 0.f) {
        *out_kind = uint8_t(ETCH_SIZING_FIXED);
        *out_val = num;
        *io_flags2 |= explicit_bit;
    }
    return true;
}

void parse_sizing_limits(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    float v = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "minWidth", &v, false, 0.0) ||
        inlay_ui_opt_number_prop(s, props, "minW", &v, false, 0.0)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) c->w_min = v;
    }
    v = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "maxWidth", &v, false, 0.0) ||
        inlay_ui_opt_number_prop(s, props, "maxW", &v, false, 0.0)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) c->w_max = v;
    }
    v = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "minHeight", &v, false, 0.0) ||
        inlay_ui_opt_number_prop(s, props, "minH", &v, false, 0.0)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) c->h_min = v;
    }
    v = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "maxHeight", &v, false, 0.0) ||
        inlay_ui_opt_number_prop(s, props, "maxH", &v, false, 0.0)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) c->h_max = v;
    }
}

bool parse_single_radius_val(InlaySurface* s, JSValueConst v, float* out_px, uint8_t* out_tok) {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return false;
    if (JS_IsString(v)) {
        size_t n = 0u;
        const char* chars = JS_ToCStringLen(s->js, &n, v);
        bool ok = false;
        if (chars) {
            if (inlay_ui_str_eq(chars, n, "panel")) { *out_tok = RadPanel; ok = true; }
            else if (inlay_ui_str_eq(chars, n, "control")) { *out_tok = RadControl; ok = true; }
            else if (inlay_ui_str_eq(chars, n, "input")) { *out_tok = RadInput; ok = true; }
            else if (inlay_ui_str_eq(chars, n, "small")) { *out_tok = RadSmall; ok = true; }
            else if (inlay_ui_str_eq(chars, n, "pill") || inlay_ui_str_eq(chars, n, "full")) {
                *out_tok = RadPill; ok = true;
            } else if (n > 0u && n < 32u) {
                char buf[32] = {};
                std::memcpy(buf, chars, n);
                char* end = nullptr;
                const float r = std::strtof(buf, &end);
                if (end != buf && *end == '\0' && std::isfinite(r) && r >= 0.f && r <= 16384.f) {
                    *out_tok = RadPx;
                    *out_px = r;
                    ok = true;
                }
            }
            JS_FreeCString(s->js, chars);
        }
        return ok;
    }
    double val = 0.0;
    if (JS_ToFloat64(s->js, &val, v) == 0 && std::isfinite(val) && val >= 0.0 && val <= 16384.0) {
        *out_tok = RadPx;
        *out_px = static_cast<float>(val);
        return true;
    }
    return false;
}

void parse_radius_prop(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    const JSValue v = JS_GetPropertyStr(s->js, props, "radius");
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(s->js, v);
        return;
    }
    if (JS_IsArray(v)) {
        EtchCorners vals = {};
        uint8_t toks[4] = {};
        float* dst[4] = {&vals.tl, &vals.tr, &vals.br, &vals.bl};
        bool any = false;
        for (uint32_t i = 0u; i < 4u; ++i) {
            const JSValue el = JS_GetPropertyUint32(s->js, v, i);
            any |= parse_single_radius_val(s, el, dst[i], &toks[i]);
            JS_FreeValue(s->js, el);
        }
        if (any) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->radius_vals = vals;
                for (uint32_t i = 0u; i < 4u; ++i) c->radius_tok[i] = toks[i];
                c->cflags |= CfPerCornerRadius;
                st.flags |= NfRadiusSet;
            }
        }
        JS_FreeValue(s->js, v);
        return;
    }
    if (JS_IsObject(v)) {
        static const char* const keys[4] = {"tl", "tr", "br", "bl"};
        EtchCorners vals = {};
        uint8_t toks[4] = {};
        float* dst[4] = {&vals.tl, &vals.tr, &vals.br, &vals.bl};
        bool any = false;
        for (uint32_t i = 0u; i < 4u; ++i) {
            const JSValue el = JS_GetPropertyStr(s->js, v, keys[i]);
            any |= parse_single_radius_val(s, el, dst[i], &toks[i]);
            JS_FreeValue(s->js, el);
        }
        if (any) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->radius_vals = vals;
                for (uint32_t i = 0u; i < 4u; ++i) c->radius_tok[i] = toks[i];
                c->cflags |= CfPerCornerRadius;
                st.flags |= NfRadiusSet;
            }
        }
        JS_FreeValue(s->js, v);
        return;
    }
    float px = 0.f;
    uint8_t tok = RadPx;
    if (parse_single_radius_val(s, v, &px, &tok)) {
        st.radius_px = px;
        st.radius_tok = tok;
        st.flags |= NfRadiusSet;
        if (st.cold_idx != INLAY_UI_NONE && st.cold_idx < s->tree.cold_visual_count) {
            s->tree.cold_visuals[st.cold_idx].cflags &= ~CfPerCornerRadius;
        }
    }
    JS_FreeValue(s->js, v);
}

bool parse_edges_prop(InlaySurface* s, JSValueConst props, const char* base,
                      const char* kx, const char* ky, const char* kt, const char* kr,
                      const char* kb, const char* kl, EtchPadding* out, bool allow_neg) {
    bool set = false;
    const double lo = allow_neg ? -16384.0 : -1.0;
    const auto clamp_e = [&](float x) noexcept { return allow_neg ? x : std::fmax(0.f, x); };
    const JSValue v = JS_GetPropertyStr(s->js, props, base);
    if (!JS_IsUndefined(v) && !JS_IsNull(v)) {
        if (JS_IsArray(v)) {
            const JSValue lv = JS_GetPropertyStr(s->js, v, "length");
            uint32_t len = 0u;
            JS_ToUint32(s->js, &len, lv);
            JS_FreeValue(s->js, lv);
            float a[4] = {};
            const uint32_t take = len < 4u ? len : 4u;
            bool ok = take > 0u;
            for (uint32_t i = 0u; i < take && ok; ++i) {
                const JSValue el = JS_GetPropertyUint32(s->js, v, i);
                ok = read_float_val(s, el, base, &a[i], lo, 16384.0);
                JS_FreeValue(s->js, el);
            }
            if (ok) {
                if (take == 1u) {
                    const float p = clamp_e(a[0]);
                    *out = {p, p, p, p};
                    set = true;
                } else if (take == 2u) {
                    const float pv = clamp_e(a[0]);
                    const float ph = clamp_e(a[1]);
                    *out = {ph, ph, pv, pv};
                    set = true;
                } else if (take == 3u) {
                    const float pt = clamp_e(a[0]);
                    const float ph = clamp_e(a[1]);
                    const float pb = clamp_e(a[2]);
                    *out = {ph, ph, pt, pb};
                    set = true;
                } else if (take == 4u) {
                    *out = {clamp_e(a[3]), clamp_e(a[1]), clamp_e(a[0]), clamp_e(a[2])};
                    set = true;
                }
            }
        } else if (JS_IsObject(v)) {
            float tmp = 0.f;
            if (inlay_ui_opt_number_prop(s, v, "x", &tmp, false, lo)) { out->left = out->right = clamp_e(tmp); set = true; }
            if (inlay_ui_opt_number_prop(s, v, "y", &tmp, false, lo)) { out->top = out->bottom = clamp_e(tmp); set = true; }
            if (inlay_ui_opt_number_prop(s, v, "left", &tmp, false, lo)) { out->left = clamp_e(tmp); set = true; }
            if (inlay_ui_opt_number_prop(s, v, "right", &tmp, false, lo)) { out->right = clamp_e(tmp); set = true; }
            if (inlay_ui_opt_number_prop(s, v, "top", &tmp, false, lo)) { out->top = clamp_e(tmp); set = true; }
            if (inlay_ui_opt_number_prop(s, v, "bottom", &tmp, false, lo)) { out->bottom = clamp_e(tmp); set = true; }
        } else {
            float tmp = 0.f;
            if (read_float_val(s, v, base, &tmp, lo, 16384.0)) {
                const float p = clamp_e(tmp);
                *out = {p, p, p, p};
                set = true;
            }
        }
    }
    JS_FreeValue(s->js, v);
    float tmp = 0.f;
    if (inlay_ui_opt_number_prop(s, props, kx, &tmp, false, lo)) { out->left = out->right = clamp_e(tmp); set = true; }
    if (inlay_ui_opt_number_prop(s, props, ky, &tmp, false, lo)) { out->top = out->bottom = clamp_e(tmp); set = true; }
    if (inlay_ui_opt_number_prop(s, props, kt, &tmp, false, lo)) { out->top = clamp_e(tmp); set = true; }
    if (inlay_ui_opt_number_prop(s, props, kr, &tmp, false, lo)) { out->right = clamp_e(tmp); set = true; }
    if (inlay_ui_opt_number_prop(s, props, kb, &tmp, false, lo)) { out->bottom = clamp_e(tmp); set = true; }
    if (inlay_ui_opt_number_prop(s, props, kl, &tmp, false, lo)) { out->left = clamp_e(tmp); set = true; }
    return set;
}

bool parse_shadow_obj(InlaySurface* s, JSValueConst obj, bool force_inset, ShadowSpec* out) {
    if (!JS_IsObject(obj) || JS_IsNull(obj) || JS_IsArray(obj)) return false;
    *out = {};
    inlay_ui_opt_number_prop(s, obj, "x", &out->x, false, -16384.0, 16384.0);
    out->has_y = inlay_ui_opt_number_prop(s, obj, "y", &out->y, false, -16384.0, 16384.0);
    out->has_blur = inlay_ui_opt_number_prop(s, obj, "blur", &out->blur, false, 0.0, 16384.0);
    inlay_ui_opt_number_prop(s, obj, "spread", &out->spread, false, -16384.0, 16384.0);
    parse_color_prop(s, obj, "color", &out->color);
    out->inset = force_inset ? true : inlay_ui_bool_prop(s, obj, "inset");
    return true;
}

void parse_shadow_props(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    ShadowSpec local[4] = {};
    uint8_t count = 0u;

    const JSValue sh_arr = JS_GetPropertyStr(s->js, props, "shadows");
    if (JS_IsArray(sh_arr)) {
        const JSValue lv = JS_GetPropertyStr(s->js, sh_arr, "length");
        uint32_t len = 0u;
        JS_ToUint32(s->js, &len, lv);
        JS_FreeValue(s->js, lv);
        if (len > 4u) len = 4u;
        for (uint32_t i = 0u; i < len && count < 4u && !JS_HasException(s->js); ++i) {
            const JSValue el = JS_GetPropertyUint32(s->js, sh_arr, i);
            if (parse_shadow_obj(s, el, false, &local[count])) ++count;
            JS_FreeValue(s->js, el);
        }
    }
    JS_FreeValue(s->js, sh_arr);

    if (count == 0u) {
        const JSValue sh = JS_GetPropertyStr(s->js, props, "shadow");
        if (JS_IsString(sh)) {
            size_t n = 0u;
            const char* ch = JS_ToCStringLen(s->js, &n, sh);
            EtchElevation elev = ETCH_ELEVATION_NONE;
            if (ch && parse_elevation_token(ch, n, &elev)) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    c->elevation = elev;
                    c->cflags |= CfHasElevation;
                }
            }
            if (ch) JS_FreeCString(s->js, ch);
        } else if (parse_shadow_obj(s, sh, false, &local[0])) {
            count = 1u;
        }
        JS_FreeValue(s->js, sh);
    }

    const JSValue inset_sh = JS_GetPropertyStr(s->js, props, "insetShadow");
    if (!JS_IsUndefined(inset_sh) && !JS_IsNull(inset_sh)) {
        if (JS_IsBool(inset_sh)) {
            if (JS_ToBool(s->js, inset_sh) > 0) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags |= CfInsetShadowBool;
            }
        } else if (JS_IsObject(inset_sh) && !JS_IsArray(inset_sh)) {
            ShadowSpec ispec = {};
            if (parse_shadow_obj(s, inset_sh, true, &ispec)) {
                if (!ispec.has_blur) ispec.blur = 8.f;
                if (!ispec.has_y) ispec.y = 1.f;
                if (count < 4u) local[count++] = ispec;
                else local[3] = ispec;
            }
        }
    }
    JS_FreeValue(s->js, inset_sh);

    if (count > 0u) {
        const uint32_t off = inlay_ui_alloc_pool(s, s->tree.shadow_pool, s->tree.shadow_pool_count,
                                                 s->tree.shadow_pool_cap, count, s->desc.max_nodes * 4u);
        if (off != INLAY_UI_NONE) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                for (uint8_t i = 0u; i < count; ++i) s->tree.shadow_pool[off + i] = local[i];
                c->shadow_offset = off;
                c->shadow_count = count;
            }
        }
    }
}

void parse_gradient_prop(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    const JSValue gval = JS_GetPropertyStr(s->js, props, "gradient");
    if (!JS_IsObject(gval) || JS_IsNull(gval) || JS_IsArray(gval)) {
        JS_FreeValue(s->js, gval);
        return;
    }
    GradientSpec g = {};
    g.kind = ETCH_GRADIENT_LINEAR;
    g.oklab = true;
    g.dir_x = 0.f;
    g.dir_y = 1.f;
    g.center_x = 0.5f;
    g.center_y = 0.5f;
    peek_str_prop(s, gval, "kind", [&](const char* c, size_t n) noexcept {
        if (inlay_ui_str_eq(c, n, "linear")) g.kind = ETCH_GRADIENT_LINEAR;
        else if (inlay_ui_str_eq(c, n, "radial")) g.kind = ETCH_GRADIENT_RADIAL;
        else if (inlay_ui_str_eq(c, n, "conic")) g.kind = ETCH_GRADIENT_CONIC;
        else if (inlay_ui_str_eq(c, n, "none")) g.kind = ETCH_GRADIENT_NONE;
        return true;
    });
    inlay_ui_opt_bool_prop(s, gval, "oklab", &g.oklab);

    bool has_dir = false;
    const JSValue dir_v = JS_GetPropertyStr(s->js, gval, "dir");
    if (JS_IsArray(dir_v)) {
        has_dir = read_vec2_array(s, dir_v, "gradient.dir", &g.dir_x, &g.dir_y, -16384.0, 16384.0);
    }
    JS_FreeValue(s->js, dir_v);

    float angle_deg = 0.f;
    if (inlay_ui_opt_number_prop(s, gval, "angleDeg", &angle_deg, false, -36000.0, 36000.0)) {
        g.angle_rad = angle_deg * INLAY_UI_DEG_TO_RAD;
        if (!has_dir) {
            g.dir_x = std::cos(g.angle_rad);
            g.dir_y = std::sin(g.angle_rad);
        }
    } else if (inlay_ui_opt_number_prop(s, gval, "angleRad", &g.angle_rad, false, -1000.0, 1000.0)) {
        if (!has_dir) {
            g.dir_x = std::cos(g.angle_rad);
            g.dir_y = std::sin(g.angle_rad);
        }
    }

    const JSValue ctr_v = JS_GetPropertyStr(s->js, gval, "center");
    if (JS_IsArray(ctr_v)) {
        read_vec2_array(s, ctr_v, "gradient.center", &g.center_x, &g.center_y, -16.0, 16.0);
    }
    JS_FreeValue(s->js, ctr_v);

    const JSValue stops_v = JS_GetPropertyStr(s->js, gval, "stops");
    if (JS_IsArray(stops_v)) {
        const JSValue lv = JS_GetPropertyStr(s->js, stops_v, "length");
        uint32_t len = 0u;
        JS_ToUint32(s->js, &len, lv);
        JS_FreeValue(s->js, lv);
        if (len > 8u) len = 8u;
        bool has_pos[8] = {};
        for (uint32_t i = 0u; i < len && !JS_HasException(s->js); ++i) {
            const JSValue sv = JS_GetPropertyUint32(s->js, stops_v, i);
            if (JS_IsString(sv)) {
                size_t n = 0u;
                const char* ch = JS_ToCStringLen(s->js, &n, sv);
                if (ch) {
                    g.stop_colors[g.stop_count] = inlay_ui_parse_color(ch, n);
                    JS_FreeCString(s->js, ch);
                }
                ++g.stop_count;
            } else if (JS_IsObject(sv) && !JS_IsNull(sv)) {
                parse_color_prop(s, sv, "color", &g.stop_colors[g.stop_count]);
                float p = 0.f;
                if (inlay_ui_opt_number_prop(s, sv, "pos", &p, false, 0.0, 1.0) ||
                    inlay_ui_opt_number_prop(s, sv, "position", &p, false, 0.0, 1.0)) {
                    g.stop_pos[g.stop_count] = std::fmin(1.f, std::fmax(0.f, p));
                    has_pos[g.stop_count] = true;
                }
                ++g.stop_count;
            }
            JS_FreeValue(s->js, sv);
        }
        for (uint8_t i = 0u; i < g.stop_count; ++i) {
            if (!has_pos[i]) {
                g.stop_pos[i] = g.stop_count > 1u ? float(i) / float(g.stop_count - 1u) : 0.f;
            }
        }
    }
    JS_FreeValue(s->js, stops_v);
    JS_FreeValue(s->js, gval);

    if (g.kind != ETCH_GRADIENT_NONE && g.stop_count >= 2u) {
        const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.gradient_pool, s->tree.gradient_pool_count,
                                                 s->tree.gradient_pool_cap, 1u, s->desc.max_nodes);
        if (idx != INLAY_UI_NONE) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                s->tree.gradient_pool[idx] = g;
                c->gradient_idx = idx;
            }
        }
    }
}

void parse_transform_props(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    const ColdVisualStyle* existing = inlay_ui_get_cold(s, st);
    TransformSpec tf = (existing && (existing->cflags & CfHasTransform))
                           ? existing->transform
                           : TransformSpec{0.f, 0.f, 1.f, 1.f, 0.f};
    bool any = false;

    float rot = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "rotate", &rot, false, -36000.0, 36000.0)) {
        tf.rotation_rad = rot * INLAY_UI_DEG_TO_RAD;
        any = true;
    } else if (inlay_ui_opt_number_prop(s, props, "rotateRad", &rot, false, -1000.0, 1000.0)) {
        tf.rotation_rad = rot;
        any = true;
    }

    const JSValue sc_v = JS_GetPropertyStr(s->js, props, "scale");
    if (!JS_IsUndefined(sc_v) && !JS_IsNull(sc_v)) {
        if (JS_IsArray(sc_v)) {
            if (read_vec2_array(s, sc_v, "scale", &tf.sx, &tf.sy, -100.0, 100.0)) any = true;
        } else {
            float sc = 1.f;
            if (read_float_val(s, sc_v, "scale", &sc, -100.0, 100.0)) {
                tf.sx = tf.sy = sc;
                any = true;
            }
        }
    }
    JS_FreeValue(s->js, sc_v);

    if (inlay_ui_opt_number_prop(s, props, "scaleX", &tf.sx, false, -100.0, 100.0)) any = true;
    if (inlay_ui_opt_number_prop(s, props, "scaleY", &tf.sy, false, -100.0, 100.0)) any = true;

    const JSValue tr_v = JS_GetPropertyStr(s->js, props, "translate");
    if (JS_IsArray(tr_v)) {
        if (read_vec2_array(s, tr_v, "translate", &tf.tx, &tf.ty, -16384.0, 16384.0)) any = true;
    }
    JS_FreeValue(s->js, tr_v);

    if (inlay_ui_opt_number_prop(s, props, "translateX", &tf.tx, false, -16384.0, 16384.0)) any = true;
    if (inlay_ui_opt_number_prop(s, props, "translateY", &tf.ty, false, -16384.0, 16384.0)) any = true;

    if (!any) return;

    // Clamp scale above zero so degenerate transforms never drop the layer.
    tf.sx = std::fmin(100.f, std::fmax(0.001f, tf.sx));
    tf.sy = std::fmin(100.f, std::fmax(0.001f, tf.sy));

    const bool non_identity =
        std::fabs(tf.tx) > 1e-4f || std::fabs(tf.ty) > 1e-4f ||
        std::fabs(tf.sx - 1.f) > 1e-4f || std::fabs(tf.sy - 1.f) > 1e-4f ||
        std::fabs(tf.rotation_rad) > 1e-5f;
    if (non_identity || (existing && (existing->cflags & CfHasTransform))) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->transform = tf;
            if (non_identity) c->cflags |= CfHasTransform;
            else c->cflags &= ~CfHasTransform;
        }
    }
}

void parse_compositing_and_transition_props(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    // transition: string ("all 200ms ease-out"), boolean (true), or object
    const JSValue tr_v = JS_GetPropertyStr(s->js, props, "transition");
    if (!JS_IsUndefined(tr_v) && !JS_IsNull(tr_v)) {
        TransitionSpec ts = {};
        bool ok = false;
        if (JS_IsString(tr_v)) {
            size_t n = 0u;
            const char* ch = JS_ToCStringLen(s->js, &n, tr_v);
            if (ch) {
                ok = inlay_ui_parse_transition(ch, n, &ts);
                JS_FreeCString(s->js, ch);
            }
        } else if (JS_IsBool(tr_v)) {
            if (JS_ToBool(s->js, tr_v) > 0) {
                ok = inlay_ui_parse_transition("all", 3u, &ts);
            } else {
                ts = {};
                ts.prop_mask = TransNone;
                ok = true;
            }
        } else if (JS_IsObject(tr_v) && !JS_IsArray(tr_v)) {
            ok = inlay_ui_parse_transition("all", 3u, &ts);
            peek_str_prop(s, tr_v, "property", [&](const char* c, size_t n) noexcept {
                TransitionSpec tmp = ts;
                if (inlay_ui_parse_transition(c, n, &tmp)) {
                    ts.prop_mask = tmp.prop_mask;
                    return true;
                }
                return false;
            });
            float dur_ms = 0.f;
            if (inlay_ui_opt_number_prop(s, tr_v, "duration", &dur_ms, false, 0.0, 60000.0)) {
                ts.duration_sec = dur_ms > 20.f ? (dur_ms * 0.001f) : dur_ms;
            }
            float del_ms = 0.f;
            if (inlay_ui_opt_number_prop(s, tr_v, "delay", &del_ms, false, 0.0, 60000.0)) {
                ts.delay_sec = del_ms > 20.f ? (del_ms * 0.001f) : del_ms;
            }
            peek_str_prop(s, tr_v, "easing", [&](const char* c, size_t n) noexcept {
                TransitionSpec tmp = {};
                if (inlay_ui_parse_transition(c, n, &tmp)) {
                    ts.easing = tmp.easing;
                    for (int k = 0; k < 4; ++k) ts.bezier[k] = tmp.bezier[k];
                    return true;
                }
                return false;
            });
        }
        if (ok) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->transition = ts;
                c->cflags |= CfHasTransition;
            }
        }
    }
    JS_FreeValue(s->js, tr_v);

    peek_str_prop(s, props, "blendMode", [&](const char* c, size_t n) {
        EtchBlendMode bm = ETCH_BLEND_NORMAL;
        if (!inlay_ui_parse_blend_mode(c, n, &bm)) return false;
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->blend_mode = bm;
            if (bm != ETCH_BLEND_NORMAL) cold->cflags |= CfHasBlendMode;
            else cold->cflags &= ~CfHasBlendMode;
        }
        return true;
    });

    const JSValue am_v = JS_GetPropertyStr(s->js, props, "alphaMask");
    if (!JS_IsUndefined(am_v) && !JS_IsNull(am_v)) {
        EtchAlphaMaskDesc mask = etch_alpha_mask_desc_default();
        if (inlay_ui_parse_alpha_mask(s, am_v, &mask)) {
            if (auto* cold = inlay_ui_ensure_cold(s, st)) {
                cold->alpha_mask = mask;
                if (mask.kind != ETCH_ALPHA_MASK_NONE) cold->cflags |= CfHasAlphaMask;
                else cold->cflags &= ~CfHasAlphaMask;
            }
        }
    }
    JS_FreeValue(s->js, am_v);

    // cursor
    peek_str_prop(s, props, "cursor", [&](const char* c, size_t n) {
        EtchCursor cur = ETCH_CURSOR_ARROW;
        if (!parse_cursor_token(c, n, &cur)) return false;
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->cursor = cur;
            cold->cflags |= CfHasCursor;
        }
        return true;
    });
}

void parse_opentype_props(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    const ColdVisualStyle* existing = inlay_ui_get_cold(s, st);
    uint32_t ot = (existing && (existing->cflags & CfHasOpenType)) ? existing->opentype_flags : 0u;
    bool touched = false;

    peek_str_prop(s, props, "opentype", [&](const char* c, size_t n) noexcept {
        if (inlay_ui_parse_opentype_flags(c, n, &ot)) {
            touched = true;
            return true;
        }
        return false;
    });
    peek_str_prop(s, props, "fontFeatures", [&](const char* c, size_t n) noexcept {
        if (inlay_ui_parse_opentype_flags(c, n, &ot)) {
            touched = true;
            return true;
        }
        return false;
    });
    bool flag = false;
    if (inlay_ui_opt_bool_prop(s, props, "tabularNums", &flag)) {
        if (flag) ot |= ETCH_OT_TABULAR_NUMS;
        else ot &= ~uint32_t(ETCH_OT_TABULAR_NUMS);
        touched = true;
    }
    if (inlay_ui_opt_bool_prop(s, props, "noLiga", &flag)) {
        if (flag) ot |= ETCH_OT_NO_LIGA;
        else ot &= ~uint32_t(ETCH_OT_NO_LIGA);
        touched = true;
    }
    if (inlay_ui_opt_bool_prop(s, props, "slashedZero", &flag)) {
        if (flag) ot |= ETCH_OT_SLASHED_ZERO;
        else ot &= ~uint32_t(ETCH_OT_SLASHED_ZERO);
        touched = true;
    }
    if (inlay_ui_opt_bool_prop(s, props, "smallCaps", &flag)) {
        if (flag) ot |= ETCH_OT_SMALL_CAPS;
        else ot &= ~uint32_t(ETCH_OT_SMALL_CAPS);
        touched = true;
    }
    if (touched) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->opentype_flags = ot;
            cold->cflags |= CfHasOpenType;
        }
    }
}

void parse_items_prop(InlaySurface* s, JSValueConst props, uint32_t max_items,
                      NodeStyle& st, uint32_t node_index, bool support_disabled_objs) {
    const JSValue arr = JS_GetPropertyStr(s->js, props, "items");
    if (JS_IsArray(arr)) {
        const JSValue lv = JS_GetPropertyStr(s->js, arr, "length");
        uint32_t count = 0u;
        JS_ToUint32(s->js, &count, lv);
        JS_FreeValue(s->js, lv);
        if (count > max_items) count = max_items;
        if (count > 0u) {
            const uint32_t max_nodes_eff = s->desc.max_nodes > 0u ? s->desc.max_nodes : kDefaultMaxNodes;
            const uint32_t hard_cap = max_nodes_eff <= 65536u ? max_nodes_eff * 16u : 1048576u;
            const uint32_t off = inlay_ui_alloc_pool(s, s->tree.item_pool, s->tree.item_pool_count,
                                                     s->tree.item_pool_cap, count, hard_cap);
            if (off != INLAY_UI_NONE) {
                std::memset(s->tree.item_pool + off, 0, size_t(count) * sizeof(EtchStr));
                uint32_t written = 0u;
                uint16_t disabled_mask = 0u;
                for (uint32_t i = 0u; i < count && !JS_HasException(s->js); ++i) {
                    const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                    EtchStr label = {};
                    if (support_disabled_objs && JS_IsObject(el) && !JS_IsNull(el)) {
                        label = inlay_ui_string_prop(s, el, "label");
                        if (!label.length && !JS_HasException(s->js)) {
                            label = inlay_ui_string_prop(s, el, "text");
                        }
                        if (!JS_HasException(s->js) && inlay_ui_bool_prop(s, el, "disabled") && i < 16u) {
                            disabled_mask |= uint16_t(1u << i);
                        }
                    } else {
                        label = inlay_ui_copy_text(s, el);
                    }
                    s->tree.item_pool[off + written++] = label;
                    JS_FreeValue(s->js, el);
                }
                if (auto* cold = inlay_ui_ensure_cold(s, st)) {
                    cold->item_offset = off;
                    cold->item_count = written;
                    cold->cflags3 |= Cf3HasItemCount;
                }
                if (disabled_mask != 0u) {
                    if (auto* cx = ensure_core_extra(s, node_index)) {
                        cx->tabs_disabled = disabled_mask;
                    }
                }
            }
        }
    }
    JS_FreeValue(s->js, arr);
}

void parse_font_props(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    uint16_t fid = ETCH_FONT_SANS;
    if (peek_str_prop(s, props, "fontFamily", [&](const char* c, size_t n) noexcept {
            const uint16_t r = inlay_ui_resolve_font_family(s, c, n);
            if (r != uint16_t(ETCH_INVALID_FONT)) { fid = r; return true; }
            return false;
        })) {
        st.font_id = fid;
        st.flags |= NfHasFontId;
    }
    if (peek_str_prop(s, props, "fontWeight", [&](const char* c, size_t n) noexcept {
            return parse_font_weight_token(c, n, &fid);
        })) {
        st.font_id = fid;
        st.flags |= NfHasFontId;
    }
    if (inlay_ui_bool_prop(s, props, "bold")) {
        st.font_id = ETCH_FONT_BOLD;
        st.flags |= NfHasFontId;
    }
    if (inlay_ui_bool_prop(s, props, "italic")) {
        st.font_id = ETCH_FONT_ITALIC;
        st.flags |= NfHasFontId;
    }
    if (inlay_ui_bool_prop(s, props, "mono")) {
        st.font_id = ETCH_FONT_MONO;
        st.flags |= NfHasFontId;
    }
}

void parse_clickable_events(InlaySurface* s, JSValueConst props, NodeStyle& st, uint32_t node_index) {
    bool clickable = has_event(st.action, st.handler);
    if (!clickable) {
        if (inlay_ui_parse_event_prop(s, props, "onClick", &st.action, &st.handler) ||
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler)) {
            clickable = true;
        }
    }
    TextSlice dbl_act = {};
    uint32_t dbl_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onDoubleClick", &dbl_act, &dbl_h)) {
        if (auto* cx = ensure_core_extra(s, node_index)) {
            cx->dbl_action = dbl_act;
            cx->dbl_handler = dbl_h;
            clickable = true;
        }
    }
    TextSlice rc_act = {};
    uint32_t rc_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) &&
        (inlay_ui_parse_event_prop(s, props, "onRightClick", &rc_act, &rc_h) ||
         (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onContextMenu", &rc_act, &rc_h)))) {
        if (auto* cx = ensure_core_extra(s, node_index)) {
            cx->rclick_action = rc_act;
            cx->rclick_handler = rc_h;
            clickable = true;
        }
    }
    TextSlice hov_act = {};
    uint32_t hov_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onHover", &hov_act, &hov_h)) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->on_hover_action = hov_act;
            cold->on_hover_handler = hov_h;
        }
    }
    TextSlice foc_act = {};
    uint32_t foc_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onFocus", &foc_act, &foc_h)) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->on_focus_action = foc_act;
            cold->on_focus_handler = foc_h;
        }
    }
    if (clickable) st.flags |= NfClickable;
}

void parse_dnd_and_keys(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    if (JS_HasException(s->js)) return;
    TextSlice key_act = {};
    uint32_t key_h = INLAY_UI_NONE;
    if (inlay_ui_parse_event_prop(s, props, "onKeyDown", &key_act, &key_h)) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->on_key_action = key_act;
            cold->on_key_handler = key_h;
            cold->global_keys = inlay_ui_bool_prop(s, props, "globalKeys");
            cold->consume_keys = inlay_ui_bool_prop(s, props, "consumeKeys");
        }
        st.flags |= NfClickable;
    }
    TextSlice txt_act = {};
    uint32_t txt_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onTextInput", &txt_act, &txt_h)) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->on_text_action = txt_act;
            cold->on_text_handler = txt_h;
            if (!cold->global_keys) cold->global_keys = inlay_ui_bool_prop(s, props, "globalKeys");
        }
        st.flags |= NfClickable;
    }
    if (JS_HasException(s->js)) return;
    const bool draggable = inlay_ui_bool_prop(s, props, "draggable");
    const TextSlice drag_kind = draggable ? inlay_ui_string_slice_prop(s, props, "dragKind") : TextSlice{};
    const TextSlice drag_label = draggable ? inlay_ui_string_slice_prop(s, props, "dragLabel") : TextSlice{};
    TextSlice drag_data = {};
    if (draggable && !JS_HasException(s->js)) {
        const JSValue dv = JS_GetPropertyStr(s->js, props, "dragData");
        if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
            if (JS_IsString(dv)) {
                drag_data = inlay_ui_copy_text_slice(s, dv);
            } else {
                const JSValue js_str = JS_JSONStringify(s->js, dv, JS_UNDEFINED, JS_UNDEFINED);
                if (!JS_IsException(js_str) && !JS_IsUndefined(js_str)) {
                    drag_data = inlay_ui_copy_text_slice(s, js_str);
                }
                JS_FreeValue(s->js, js_str);
            }
        }
        JS_FreeValue(s->js, dv);
    }
    const TextSlice drop_accept = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "dropAccept") : TextSlice{};
    TextSlice drop_act = {}, fdrop_act = {}, dhover_act = {};
    uint32_t drop_h = INLAY_UI_NONE, fdrop_h = INLAY_UI_NONE, dhover_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js)) inlay_ui_parse_event_prop(s, props, "onDrop", &drop_act, &drop_h);
    if (!JS_HasException(s->js)) inlay_ui_parse_event_prop(s, props, "onFileDrop", &fdrop_act, &fdrop_h);
    if (!JS_HasException(s->js)) inlay_ui_parse_event_prop(s, props, "onDragHover", &dhover_act, &dhover_h);
    if (JS_HasException(s->js)) return;

    if (draggable || drop_accept.len > 0u || has_event(drop_act, drop_h) ||
        has_event(fdrop_act, fdrop_h) || has_event(dhover_act, dhover_h)) {
        const uint32_t dnd_idx = inlay_ui_alloc_pool(s, s->tree.dnd_specs, s->tree.dnd_spec_count,
                                                     s->tree.dnd_spec_cap, 1u, s->desc.max_nodes);
        if (dnd_idx != INLAY_UI_NONE) {
            s->tree.dnd_specs[dnd_idx] = {
                draggable, drag_kind, drag_label, drag_data, drop_accept,
                drop_act, drop_h, fdrop_act, fdrop_h, dhover_act, dhover_h
            };
            if (auto* cold = inlay_ui_ensure_cold(s, st)) cold->dnd_idx = dnd_idx;
        }
    }
}

enum StylePropMask : uint32_t {
    PmNone        = 0u,
    PmAxis        = 1u << 0,
    PmCls         = 1u << 1,
    PmOpacity     = 1u << 2,
    PmTransform   = 1u << 3,
    PmComposite   = 1u << 4,
    PmColor       = 1u << 5,
    PmTextExtras  = 1u << 6,
    PmSizing      = 1u << 7,
    PmBorderPad   = 1u << 8,
    PmVisualCraft = 1u << 9,
    PmFont        = 1u << 10,
    PmDisabled    = 1u << 11,
    PmClick       = 1u << 12,
    PmDndKeys     = 1u << 13,
    PmA11y        = 1u << 14,
    PmAll         = 0x7FFFu
};

struct PropsSummary {
    uint32_t pm;
    bool has_id;
    bool has_key;
    bool has_text;
};

PropsSummary scan_props_summary(InlaySurface* s, JSValueConst props) {
    JSContext* js = s->js;
    const HotJsAtoms& a = ext(s)->atoms;
    JSPropertyEnum* names = nullptr;
    uint32_t count = 0u;
    if (JS_GetOwnPropertyNames(js, &names, &count, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
        return {PmAll, true, true, true};
    }
    PropsSummary res = {PmNone, false, false, false};
    auto sw = [](const char* str, const char* pre) noexcept -> bool {
        return std::strncmp(str, pre, std::strlen(pre)) == 0;
    };
    for (uint32_t i = 0u; i < count; ++i) {
        const JSAtom atom = names[i].atom;
        if (atom == a.key) { res.has_key = true; continue; }
        if (atom == a.id) { res.has_id = true; continue; }
        if (atom == a.text) { res.has_text = true; continue; }
        if (atom == a.cls || atom == a.className) { res.pm |= PmCls; continue; }
        if (atom == a.width || atom == a.height || atom == a.bg || atom == a.background) { res.pm |= PmSizing; continue; }
        if (atom == a.color) { res.pm |= PmColor; continue; }
        if (atom == a.fontSize) { res.pm |= PmSizing | PmTextExtras; continue; }
        if (atom == a.gap || atom == a.padding || atom == a.radius) { res.pm |= PmBorderPad; continue; }
        if (atom == a.axis) { res.pm |= PmAxis | PmBorderPad; continue; }
        if (atom == a.onClick) { res.pm |= PmClick; continue; }
        if (atom == a.opacity) { res.pm |= PmOpacity; continue; }
        if (atom == a.disabled) { res.pm |= PmDisabled; continue; }
        if (atom == a.wrap) { res.pm |= PmVisualCraft | PmTextExtras; continue; }
        const char* k = JS_AtomToCString(js, atom);
        if (!k) continue;
        uint32_t& mask = res.pm;
        switch (k[0]) {
            case 'a':
                if (std::strcmp(k, "axis") == 0) mask |= PmAxis | PmBorderPad;
                else if (std::strcmp(k, "action") == 0) mask |= PmClick;
                else if (std::strcmp(k, "alphaMask") == 0) mask |= PmComposite;
                else if (sw(k, "align")) mask |= PmBorderPad | PmTextExtras;
                else if (sw(k, "active") || sw(k, "aspect") || sw(k, "attach") ||
                         sw(k, "anchor") || std::strcmp(k, "animateLayout") == 0 ||
                         std::strcmp(k, "animateChildren") == 0) mask |= PmVisualCraft;
                else if (sw(k, "aria")) mask |= PmA11y;
                break;
            case 'b':
                if (std::strcmp(k, "bg") == 0 || std::strcmp(k, "background") == 0) mask |= PmSizing;
                else if (sw(k, "border")) mask |= PmBorderPad;
                else if (sw(k, "backdrop") || std::strcmp(k, "bottom") == 0) mask |= PmVisualCraft;
                else if (std::strcmp(k, "blendMode") == 0) mask |= PmComposite;
                else if (std::strcmp(k, "bold") == 0) mask |= PmFont | PmTextExtras;
                break;
            case 'c':
                if (std::strcmp(k, "cls") == 0 || std::strcmp(k, "className") == 0) mask |= PmCls;
                else if (std::strcmp(k, "color") == 0) mask |= PmColor;
                else if (std::strcmp(k, "cursor") == 0) mask |= PmComposite;
                else if (std::strcmp(k, "continuousCorners") == 0) mask |= PmBorderPad;
                else if (std::strcmp(k, "consumeKeys") == 0) mask |= PmDndKeys;
                else if (std::strcmp(k, "colSpan") == 0 || std::strcmp(k, "clipChildren") == 0 ||
                         std::strcmp(k, "clip") == 0 || std::strcmp(k, "clampToViewport") == 0) mask |= PmVisualCraft;
                break;
            case 'd':
                if (std::strcmp(k, "disabled") == 0) mask |= PmDisabled;
                else if (std::strcmp(k, "dir") == 0) mask |= PmAxis;
                else if (sw(k, "drag") || sw(k, "drop")) mask |= PmDndKeys;
                break;
            case 'e':
                if (std::strcmp(k, "ellipsis") == 0) mask |= PmTextExtras;
                else if (std::strcmp(k, "elevation") == 0) mask |= PmVisualCraft;
                break;
            case 'f':
                if (std::strcmp(k, "fontSize") == 0) mask |= PmSizing | PmTextExtras;
                else if (std::strcmp(k, "fontWeight") == 0 || std::strcmp(k, "fontFeatures") == 0 ||
                         std::strcmp(k, "fontFamily") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "flexGrow") == 0) mask |= PmSizing | PmVisualCraft | PmTextExtras;
                else if (std::strcmp(k, "flexShrink") == 0) mask |= PmSizing | PmVisualCraft;
                else if (sw(k, "focus") || std::strcmp(k, "flipOnOverflow") == 0) mask |= PmVisualCraft;
                break;
            case 'g':
                if (std::strcmp(k, "gap") == 0) mask |= PmBorderPad;
                else if (std::strcmp(k, "globalKeys") == 0) mask |= PmDndKeys;
                else if (std::strcmp(k, "gradient") == 0 || sw(k, "grid") || std::strcmp(k, "group") == 0) mask |= PmVisualCraft;
                break;
            case 'h':
                if (std::strcmp(k, "height") == 0) mask |= PmSizing;
                else if (sw(k, "hover") || std::strcmp(k, "heroId") == 0) mask |= PmVisualCraft | PmTextExtras;
                break;
            case 'i':
                if (std::strcmp(k, "italic") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "insetShadow") == 0 || std::strcmp(k, "inset") == 0) mask |= PmVisualCraft;
                break;
            case 'j':
                if (sw(k, "justify")) mask |= PmBorderPad;
                break;
            case 'l':
                if (std::strcmp(k, "lineHeight") == 0 || std::strcmp(k, "letterSpacing") == 0) mask |= PmTextExtras;
                else if (std::strcmp(k, "left") == 0) mask |= PmVisualCraft;
                break;
            case 'm':
                if (sw(k, "margin")) mask |= PmSizing | PmTextExtras;
                else if (std::strcmp(k, "mono") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "maxLines") == 0) mask |= PmTextExtras;
                else if (sw(k, "min") || sw(k, "max")) mask |= PmSizing;
                break;
            case 'n':
                if (std::strcmp(k, "noLiga") == 0) mask |= PmFont | PmTextExtras;
                break;
            case 'o':
                if (std::strcmp(k, "opacity") == 0) mask |= PmOpacity;
                else if (std::strcmp(k, "opentype") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "offsetX") == 0 || std::strcmp(k, "offsetY") == 0) mask |= PmVisualCraft;
                else if (std::strcmp(k, "onKeyDown") == 0 || std::strcmp(k, "onTextInput") == 0 ||
                         std::strcmp(k, "onDrop") == 0 || std::strcmp(k, "onFileDrop") == 0 ||
                         std::strcmp(k, "onDragHover") == 0) mask |= PmDndKeys;
                else if (std::strcmp(k, "onClick") == 0 || std::strcmp(k, "onDoubleClick") == 0 ||
                         std::strcmp(k, "onRightClick") == 0 || std::strcmp(k, "onContextMenu") == 0 ||
                         std::strcmp(k, "onHover") == 0 || std::strcmp(k, "onFocus") == 0) mask |= PmClick;
                break;
            case 'p':
                if (sw(k, "padding")) mask |= PmBorderPad;
                else if (sw(k, "press") || std::strcmp(k, "pointerPassthrough") == 0 ||
                         std::strcmp(k, "position") == 0) mask |= PmVisualCraft;
                break;
            case 'r':
                if (std::strcmp(k, "radius") == 0 || std::strcmp(k, "rowGap") == 0) mask |= PmBorderPad;
                else if (sw(k, "rotate")) mask |= PmTransform;
                else if (std::strcmp(k, "rowSpan") == 0 || std::strcmp(k, "right") == 0) mask |= PmVisualCraft;
                else if (std::strcmp(k, "role") == 0) mask |= PmA11y;
                break;
            case 's':
                if (std::strcmp(k, "stopPropagation") == 0) mask |= PmOpacity;
                else if (std::strcmp(k, "size") == 0) mask |= PmSizing;
                else if (sw(k, "scale")) mask |= PmTransform;
                else if (std::strcmp(k, "smallCaps") == 0 || std::strcmp(k, "slashedZero") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "selectable") == 0 || std::strcmp(k, "selectionColor") == 0) mask |= PmTextExtras;
                else if (std::strcmp(k, "selectionGroup") == 0 ||
                         sw(k, "shadow") || sw(k, "shrink") || sw(k, "scroll")) mask |= PmVisualCraft;
                break;
            case 't':
                if (sw(k, "translate")) mask |= PmTransform;
                else if (std::strcmp(k, "transition") == 0) mask |= PmComposite;
                else if (std::strcmp(k, "tabularNums") == 0) mask |= PmFont | PmTextExtras;
                else if (std::strcmp(k, "topRimAlpha") == 0 || std::strcmp(k, "top") == 0) mask |= PmVisualCraft;
                break;
            case 'w':
                if (std::strcmp(k, "width") == 0) mask |= PmSizing;
                else if (std::strcmp(k, "wrap") == 0) mask |= PmVisualCraft | PmTextExtras;
                else if (std::strcmp(k, "windowDragPassthrough") == 0) mask |= PmVisualCraft;
                break;
            case 'z':
                if (std::strcmp(k, "zIndex") == 0) mask |= PmVisualCraft;
                break;
            default:
                break;
        }
        JS_FreeCString(js, k);
    }
    JS_FreePropertyEnum(js, names, count);
    return res;
}

void parse_style(InlaySurface* s, JSValueConst props, InlayUiKind kind,
                 NodeStyle& st, uint32_t node_index, bool default_col_hint, uint32_t pm) {
    inlay_ui_init_node_style(st);
    const bool default_col = default_col_hint ||
        kind == INLAY_UI_SCROLL || kind == INLAY_UI_CARD || kind == INLAY_UI_FORM ||
        kind == INLAY_UI_POPOVER || kind == INLAY_UI_TREE || kind == INLAY_UI_ACCORDION ||
        kind == INLAY_UI_DOC || kind == INLAY_UI_TERMINAL ||
        kind == INLAY_UI_SAFE_AREA || kind == INLAY_UI_PULL_TO_REFRESH || kind == INLAY_UI_NAVIGATION_STACK;
    if (default_col) st.flags |= NfColumn;
    if (pm == PmNone && (kind == INLAY_UI_TEXT || kind == INLAY_UI_BOX || kind == INLAY_UI_SCROLL)) return;

    // Pre-apply explicit `axis` and `dir` before `cls` so axis/direction utilities resolve accurately.
    if (pm & PmAxis) {
        peek_str_prop(s, props, "axis", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "row") || inlay_ui_str_eq(c, n, "horizontal")) st.flags &= ~NfColumn;
            else if (inlay_ui_str_eq(c, n, "column") || inlay_ui_str_eq(c, n, "col") || inlay_ui_str_eq(c, n, "vertical")) st.flags |= NfColumn;
            return true;
        });
        inlay_ui_parse_dir_prop(s, props, st);
    }

    // 1. Utility classes (`cls` / `className`) run FIRST so explicit props override them.
    if (pm & PmCls) {
        const bool applied_cls = peek_str_prop(s, props, "cls", [&](const char* c, size_t n) {
            if (n > 0u) inlay_ui_apply_cls(s, c, n, kind, st);
            return n > 0u;
        });
        if (!applied_cls && !JS_HasException(s->js)) {
            peek_str_prop(s, props, "className", [&](const char* c, size_t n) {
                if (n > 0u) inlay_ui_apply_cls(s, c, n, kind, st);
                return n > 0u;
            });
        }
    }
    if (JS_HasException(s->js)) return;
    if (pm & PmA11y) {
        inlay_ui_parse_a11y_props(s, props, node_index);
        if (JS_HasException(s->js)) return;
    }
    if ((kind == INLAY_UI_TEXT || kind == INLAY_UI_BOX) && (pm & ~(PmAxis | PmCls | PmA11y)) == 0u) return;

    // 2. Shared opacity, transforms, compositing, transitions & event scoping
    if (pm & PmOpacity) {
        float op = st.opacity;
        if (inlay_ui_opt_number_prop(s, props, "opacity", &op)) {
            st.opacity = std::fmin(1.f, std::fmax(0.f, op));
            st.flags |= NfHasOpacity;
        }
        if (inlay_ui_bool_prop(s, props, "stopPropagation")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags |= CefStopPropagation;
        }
    }
    if (pm & PmTransform) parse_transform_props(s, props, st);
    if (pm & PmComposite) parse_compositing_and_transition_props(s, props, st);
    if (pm & PmColor) parse_color_prop(s, props, "color", &st.color);
    if (JS_HasException(s->js)) return;

    if (kind == INLAY_UI_TEXT) {
        if (pm & PmClick) {
            parse_clickable_events(s, props, st, node_index);
        }
        if ((pm & PmTextExtras) == 0u) return;
        float fs = st.font_size;
        if (inlay_ui_opt_number_prop(s, props, "fontSize", &fs)) {
            st.font_size = fs;
            st.flags |= NfHasSize;
        }
        parse_font_props(s, props, st);
        parse_opentype_props(s, props, st);

        bool wrap_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "wrap", &wrap_v)) {
            st.flags |= NfHasWrap;
            if (wrap_v) st.flags |= NfWrapFlag;
            else st.flags &= ~NfWrapFlag;
        }
        float lh = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "lineHeight", &lh, false, 0.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->line_height = lh;
                c->cflags |= CfHasLineHeight;
            }
        }
        float ls = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "letterSpacing", &ls, false, -64.0, 256.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->letter_spacing = ls;
                c->cflags |= CfHasLetterSpacing;
            }
        }
        EtchAlignX ax = ETCH_ALIGN_X_LEFT;
        if (peek_str_prop(s, props, "alignX", [&](const char* c, size_t n) noexcept {
                return parse_align_x(c, n, &ax);
            })) {
            st.align_x = static_cast<uint8_t>(ax);
            st.flags |= NfHasAlignX;
        }
        if (inlay_ui_bool_prop(s, props, "ellipsis")) st.flags |= NfEllipsis;
        uint32_t ml = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "maxLines", 1024u, &ml)) {
            st.max_lines = static_cast<uint16_t>(ml);
        }

        // Hover text color for text transitions
        ColorRef htc = {};
        if (parse_color_prop(s, props, "hoverColor", &htc) ||
            parse_color_prop(s, props, "hoverTextColor", &htc)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->hover_text_color = htc;
        }

        // Selectable text & selectionColor
        if (inlay_ui_bool_prop(s, props, "selectable")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags |= CefTextSelectable;
        }
        ColorRef sel_col = {};
        if (parse_color_prop(s, props, "selectionColor", &sel_col)) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->color_a = sel_col;
        }

        // Optional wrapper layout props on ui.text (margin / flexGrow / alignSelf)
        const ColdVisualStyle* existing_c = inlay_ui_get_cold(s, st);
        EtchPadding marg = (existing_c && (existing_c->cflags & CfHasMargin)) ? existing_c->margin : EtchPadding{};
        if (parse_edges_prop(s, props, "margin", "marginX", "marginY",
                             "marginTop", "marginRight", "marginBottom", "marginLeft", &marg, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->margin = marg;
                c->cflags |= CfHasMargin;
            }
        }
        float fg_val = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "flexGrow", &fg_val, false, 0.0)) {
            st.flex_grow = fg_val;
            st.flags |= NfHasFlexGrow;
        }
        EtchAlignSelf as = ETCH_ALIGN_SELF_AUTO;
        if (peek_str_prop(s, props, "alignSelf", [&](const char* c, size_t n) noexcept {
                return parse_align_self_token(c, n, &as);
            })) {
            st.align_self = static_cast<uint8_t>(as);
            st.flags |= NfHasAlignSelf;
        }
        return;
    }

    if (pm & PmSizing) {
        parse_sizing_prop(s, props, "width", &st.w_kind, &st.w_val, &st.flags2, Nf2WExplicit);
        parse_sizing_prop(s, props, "height", &st.h_kind, &st.h_val, &st.flags2, Nf2HExplicit);
        parse_sizing_limits(s, props, st);

        if (!parse_color_prop(s, props, "bg", &st.bg)) {
            parse_color_prop(s, props, "background", &st.bg);
        }
        float fs = st.font_size;
        if (inlay_ui_opt_number_prop(s, props, "fontSize", &fs)) {
            st.font_size = fs;
            st.flags |= NfHasSize;
        }

        const ColdVisualStyle* existing_m = inlay_ui_get_cold(s, st);
        EtchPadding marg = (existing_m && (existing_m->cflags & CfHasMargin)) ? existing_m->margin : EtchPadding{};
        if (parse_edges_prop(s, props, "margin", "marginX", "marginY",
                             "marginTop", "marginRight", "marginBottom", "marginLeft", &marg, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->margin = marg;
                c->cflags |= CfHasMargin;
            }
        }
    }

    if (kind == INLAY_UI_SPACER) {
        if (pm & PmSizing) {
            float sp_sz = 0.f;
            if (inlay_ui_opt_number_prop(s, props, "size", &sp_sz, false, 0.0)) {
                st.value = sp_sz;
                st.flags2 |= Nf2HasSpacerSize;
            }
            if (inlay_ui_opt_number_prop(s, props, "flexGrow", &st.flex_grow, false, 0.0)) {
                st.flags |= NfHasFlexGrow;
            }
            if (inlay_ui_opt_number_prop(s, props, "flexShrink", &st.flex_shrink, false, 0.0)) {
                st.flags |= NfHasFlexShrink;
            }
        }
        return;
    }

    if (kind == INLAY_UI_DIVIDER) {
        if (pm & PmAxis) {
            peek_str_prop(s, props, "axis", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "column") || inlay_ui_str_eq(c, n, "col") || inlay_ui_str_eq(c, n, "vertical")) st.flags |= NfColumn;
                else if (inlay_ui_str_eq(c, n, "row") || inlay_ui_str_eq(c, n, "horizontal")) st.flags &= ~NfColumn;
                return true;
            });
        }
        return;
    }

    // Shared visual & container styling props
    if (pm & PmBorderPad) {
    parse_color_prop(s, props, "borderColor", &st.border_color);
    if (inlay_ui_opt_number_prop(s, props, "borderWidth", &st.border_width)) {
        st.flags |= NfHasBorderWidth;
    }
    {
        const ColdVisualStyle* ec = inlay_ui_get_cold(s, st);
        EtchPadding bs = (ec && (ec->cflags & CfHasBorderSides)) ? ec->border_sides : EtchPadding{};
        bool bs_set = false;
        float side_v = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "borderTop", &side_v)) { bs.top = std::fmax(0.f, side_v); bs_set = true; }
        if (inlay_ui_opt_number_prop(s, props, "borderRight", &side_v)) { bs.right = std::fmax(0.f, side_v); bs_set = true; }
        if (inlay_ui_opt_number_prop(s, props, "borderBottom", &side_v)) { bs.bottom = std::fmax(0.f, side_v); bs_set = true; }
        if (inlay_ui_opt_number_prop(s, props, "borderLeft", &side_v)) { bs.left = std::fmax(0.f, side_v); bs_set = true; }
        if (bs_set) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->border_sides = bs;
                c->cflags |= CfHasBorderSides;
            }
        }
    }
    parse_radius_prop(s, props, st);
    bool cont_c = false;
    if (inlay_ui_opt_bool_prop(s, props, "continuousCorners", &cont_c)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->cflags |= CfHasContinuousCorners;
            if (cont_c) c->cflags |= CfContinuousCorners;
            else c->cflags &= ~CfContinuousCorners;
        }
    }

    if (parse_edges_prop(s, props, "padding", "paddingX", "paddingY",
                         "paddingTop", "paddingRight", "paddingBottom", "paddingLeft", &st.padding, false)) {
        st.flags |= NfHasPadding;
    }
    if (inlay_ui_opt_number_prop(s, props, "gap", &st.gap, false, 0.0)) st.flags |= NfHasGap;
    float rg = 0.f;
    if (inlay_ui_opt_number_prop(s, props, "rowGap", &rg, false, 0.0)) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->row_gap = rg;
            c->cflags |= CfHasRowGap;
        }
    }

    EtchAlignX ax = ETCH_ALIGN_X_LEFT;
    if (peek_str_prop(s, props, "alignX", [&](const char* c, size_t n) noexcept {
            return parse_align_x(c, n, &ax);
        })) {
        st.align_x = static_cast<uint8_t>(ax);
        st.flags |= NfHasAlignX;
    }
    EtchJustify jv = ETCH_JUSTIFY_START;
    if (peek_str_prop(s, props, "justify", [&](const char* c, size_t n) noexcept {
            return parse_justify_token(c, n, &jv, false);
        })) {
        st.justify = static_cast<uint8_t>(jv);
        st.flags |= NfHasJustify;
    }
    peek_str_prop(s, props, "justifyContent", [&](const char* c, size_t n) noexcept {
        EtchJustify j2 = ETCH_JUSTIFY_START;
        if (parse_justify_token(c, n, &j2, true)) {
            if ((st.flags & NfHasJustify) == 0u) {
                st.justify = static_cast<uint8_t>(j2);
                st.flags |= NfHasJustify;
            }
            return true;
        }
        EtchAlignX ax2 = ETCH_ALIGN_X_LEFT;
        if ((st.flags & NfHasAlignX) == 0u && parse_align_x(c, n, &ax2)) {
            st.align_x = static_cast<uint8_t>(ax2);
            st.flags |= NfHasAlignX;
            return true;
        }
        return false;
    });
    EtchAlignY ay = ETCH_ALIGN_Y_TOP;
    if (peek_str_prop(s, props, "alignY", [&](const char* c, size_t n) noexcept {
            return parse_align_y(c, n, &ay);
        }) || peek_str_prop(s, props, "alignItems", [&](const char* c, size_t n) noexcept {
            return parse_align_y(c, n, &ay);
        })) {
        st.align_y = static_cast<uint8_t>(ay);
        st.flags |= NfHasAlignY;
    }
    EtchAlignSelf as = ETCH_ALIGN_SELF_AUTO;
    if (peek_str_prop(s, props, "alignSelf", [&](const char* c, size_t n) noexcept {
            return parse_align_self_token(c, n, &as);
        })) {
        st.align_self = static_cast<uint8_t>(as);
        st.flags |= NfHasAlignSelf;
    }

    peek_str_prop(s, props, "axis", [&](const char* c, size_t n) noexcept {
        if (inlay_ui_str_eq(c, n, "row") || inlay_ui_str_eq(c, n, "horizontal")) st.flags &= ~NfColumn;
        else if (inlay_ui_str_eq(c, n, "column") || inlay_ui_str_eq(c, n, "col") || inlay_ui_str_eq(c, n, "vertical")) st.flags |= NfColumn;
        return true;
    });
    } // end PmBorderPad

    // Visual craft, state overrides & layout props for containers, buttons, widgets, and extended widgets
    if ((pm & PmVisualCraft) &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_FORM || kind == INLAY_UI_SCROLL ||
         kind == INLAY_UI_POPOVER || kind == INLAY_UI_BADGE || kind == INLAY_UI_BUTTON ||
         kind == INLAY_UI_SLOT || kind == INLAY_UI_TABS || kind == INLAY_UI_MATH ||
         kind == INLAY_UI_DIAGRAM || kind == INLAY_UI_IMAGE || kind == INLAY_UI_MODAL ||
         kind == INLAY_UI_INPUT || kind == INLAY_UI_COMBOBOX ||
         kind == INLAY_UI_ICON || kind == INLAY_UI_SVG || kind == INLAY_UI_KBD ||
         kind == INLAY_UI_PRESENCE || kind == INLAY_UI_TAB || kind == INLAY_UI_SELECT ||
         kind == INLAY_UI_SELECT_TRIGGER || kind == INLAY_UI_OPTION ||
         kind == INLAY_UI_MENU_ITEM || kind == INLAY_UI_TABLE_HEADER ||
         kind == INLAY_UI_TABLE_ROW || kind == INLAY_UI_TABLE_CELL ||
         kind == INLAY_UI_INPUT_GROUP || kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK ||
         kind == INLAY_UI_SELECTION_GROUP ||
         inlay_ui_is_ext_widget(kind))) {
        EtchElevation elev = ETCH_ELEVATION_NONE;
        if (peek_str_prop(s, props, "elevation", [&](const char* c, size_t n) noexcept {
                return parse_elevation_token(c, n, &elev);
            })) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->elevation = elev;
                c->cflags |= CfHasElevation;
            }
        }
        parse_shadow_props(s, props, st);
        parse_gradient_prop(s, props, st);

        float ftmp = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "backdropBlur", &ftmp, false, 0.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->backdrop_blur = ftmp;
        }
        if (inlay_ui_opt_number_prop(s, props, "backdropSaturation", &ftmp, false, 0.0, 16.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->backdrop_saturation = ftmp;
                c->cflags |= CfHasBackdropSat;
            }
        }
        if (inlay_ui_opt_number_prop(s, props, "backdropBrightness", &ftmp, false, 0.0, 16.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->backdrop_brightness = ftmp;
                c->cflags |= CfHasBackdropBright;
            }
        }
        if (inlay_ui_opt_number_prop(s, props, "backdropNoise", &ftmp, false, 0.0, 1.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->backdrop_noise = ftmp;
        }
        if (inlay_ui_opt_number_prop(s, props, "topRimAlpha", &ftmp, false, 0.0, 1.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->top_rim_alpha = ftmp;
                c->cflags |= CfHasTopRimAlpha;
            }
        }

        ColorRef cr = {};
        if (parse_color_prop(s, props, "hoverBg", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->hover_bg = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "hoverBorderColor", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->hover_border_color = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "hoverColor", &cr) ||
            parse_color_prop(s, props, "hoverTextColor", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->hover_text_color = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "pressBg", &cr) ||
            parse_color_prop(s, props, "activeBg", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->press_bg = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "pressBorderColor", &cr) ||
            parse_color_prop(s, props, "activeBorderColor", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->press_border_color = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "focusBorderColor", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->focus_border_color = cr;
        }
        cr = {};
        if (parse_color_prop(s, props, "focusRingColor", &cr)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->focus_ring_color = cr;
        }

        if (inlay_ui_opt_number_prop(s, props, "hoverScale", &ftmp, false, 0.05, 8.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->hover_scale = ftmp;
                c->cflags |= CfHasHoverScale;
            }
        }
        if (inlay_ui_opt_number_prop(s, props, "pressScale", &ftmp, false, 0.05, 8.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->press_scale = ftmp;
                c->cflags |= CfHasPressScale;
            }
        }
        if (inlay_ui_opt_number_prop(s, props, "hoverOpacity", &ftmp, false, 0.0, 1.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->hover_opacity = ftmp;
                c->cflags |= CfHasHoverOpacity;
            }
        }

        if (inlay_ui_opt_number_prop(s, props, "flexGrow", &st.flex_grow, false, 0.0)) st.flags |= NfHasFlexGrow;
        if (inlay_ui_opt_number_prop(s, props, "flexShrink", &st.flex_shrink, false, 0.0)) st.flags |= NfHasFlexShrink;
        bool btmp = false;
        if (inlay_ui_opt_bool_prop(s, props, "wrap", &btmp)) {
            st.flags |= NfHasWrap;
            if (btmp) st.flags |= NfWrapFlag;
            else st.flags &= ~NfWrapFlag;
        }
        if (inlay_ui_opt_number_prop(s, props, "aspectRatio", &ftmp, false, 0.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->aspect_ratio = ftmp;
                c->cflags |= CfHasAspectRatio;
            }
        }
        if (inlay_ui_bool_prop(s, props, "shrinkWidth")) st.flags |= NfShrinkWidth;
        if (inlay_ui_bool_prop(s, props, "shrinkHeight")) st.flags |= NfShrinkHeight;

        // Grid column / row tracks (supports either integer count OR CSS track template string like "220px 1fr auto")
        {
            const JSValue gc_v = JS_GetPropertyStr(s->js, props, "gridCols");
            if (JS_IsString(gc_v)) {
                size_t gcl = 0u;
                const char* gcs = JS_ToCStringLen(s->js, &gcl, gc_v);
                if (gcs && gcl > 0u) {
                    uint8_t auto_mode = GridAutoNone;
                    EtchGridTrack auto_track = {};
                    uint32_t off = 0u;
                    uint16_t cnt = 0u;
                    if (inlay_ui_parse_grid_auto_repeat(gcs, gcl, &auto_mode, &auto_track)) {
                        if (auto* c = inlay_ui_ensure_cold(s, st)) {
                            c->grid_auto_mode = auto_mode;
                            c->grid_auto_track = auto_track;
                            c->cflags2 &= ~Cf2HasGridColTracks;
                        }
                    } else if (inlay_ui_parse_grid_tracks(s, gcs, gcl, &off, &cnt)) {
                        if (auto* c = inlay_ui_ensure_cold(s, st)) {
                            c->grid_col_track_off = off;
                            c->grid_col_track_cnt = cnt;
                            c->grid_cols = cnt;
                            c->grid_auto_mode = GridAutoNone;
                            c->cflags2 |= Cf2HasGridColTracks;
                        }
                    }
                }
                if (gcs) JS_FreeCString(s->js, gcs);
            } else if (!JS_IsUndefined(gc_v) && !JS_IsNull(gc_v)) {
                uint32_t u = 0u;
                if (inlay_ui_opt_uint_prop(s, props, "gridCols", 128u, &u) && u > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->grid_cols = static_cast<uint16_t>(u);
                        c->grid_auto_mode = GridAutoNone;
                        c->cflags2 &= ~Cf2HasGridColTracks;
                    }
                }
            }
            JS_FreeValue(s->js, gc_v);
        }
        {
            const JSValue gr_v = JS_GetPropertyStr(s->js, props, "gridRows");
            if (JS_IsString(gr_v)) {
                size_t grl = 0u;
                const char* grs = JS_ToCStringLen(s->js, &grl, gr_v);
                if (grs && grl > 0u) {
                    uint32_t off = 0u;
                    uint16_t cnt = 0u;
                    if (inlay_ui_parse_grid_tracks(s, grs, grl, &off, &cnt)) {
                        if (auto* c = inlay_ui_ensure_cold(s, st)) {
                            c->grid_row_track_off = off;
                            c->grid_row_track_cnt = cnt;
                            c->grid_rows = cnt;
                            c->cflags2 |= Cf2HasGridRowTracks;
                        }
                    }
                }
                if (grs) JS_FreeCString(s->js, grs);
            } else if (!JS_IsUndefined(gr_v) && !JS_IsNull(gr_v)) {
                uint32_t u = 0u;
                if (inlay_ui_opt_uint_prop(s, props, "gridRows", 128u, &u) && u > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->grid_rows = static_cast<uint16_t>(u);
                        c->cflags2 &= ~Cf2HasGridRowTracks;
                    }
                }
            }
            JS_FreeValue(s->js, gr_v);
        }
        uint32_t u = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "colSpan", 128u, &u) && u >= 1u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->col_span = static_cast<uint16_t>(u);
        }
        if (inlay_ui_opt_uint_prop(s, props, "rowSpan", 128u, &u) && u >= 1u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->row_span = static_cast<uint16_t>(u);
        }

        peek_str_prop(s, props, "position", [&](const char* ch, size_t n) {
            if (inlay_ui_str_eq(ch, n, "absolute")) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    c->position_mode = uint8_t(ETCH_POSITION_ABSOLUTE);
                    c->cflags3 |= Cf3HasPositionMode;
                }
                return true;
            }
            if (inlay_ui_str_eq(ch, n, "fixed")) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    c->position_mode = uint8_t(ETCH_POSITION_FIXED);
                    c->cflags3 |= Cf3HasPositionMode;
                }
                return true;
            }
            if (inlay_ui_str_eq(ch, n, "sticky")) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    c->position_mode = uint8_t(ETCH_POSITION_STICKY);
                    c->cflags3 |= Cf3HasPositionMode;
                }
                return true;
            }
            if (inlay_ui_str_eq(ch, n, "relative") || inlay_ui_str_eq(ch, n, "flow") || inlay_ui_str_eq(ch, n, "static")) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    c->position_mode = uint8_t(ETCH_POSITION_FLOW);
                    c->cflags3 |= Cf3HasPositionMode;
                }
                return true;
            }
            return false;
        });
        {
            bool swp = false;
            if (inlay_ui_opt_bool_prop(s, props, "scrollWithParent", &swp)) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    if (swp) c->cflags3 |= Cf3ScrollWithParent;
                    else c->cflags3 &= ~Cf3ScrollWithParent;
                }
            }
        }
        {
            const JSValue sgv = JS_GetPropertyStr(s->js, props, "selectionGroup");
            if (JS_IsBool(sgv)) {
                if (JS_ToBool(s->js, sgv) > 0) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->cflags3 |= Cf3SelectionGroup;
                        c->selection_group_id = 0u;
                    }
                }
            } else if (JS_IsString(sgv)) {
                size_t sgl = 0u;
                const char* sgs = JS_ToCStringLen(s->js, &sgl, sgv);
                if (sgs && sgl > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        uint32_t sgh = inlay_fnv1a_32(sgs, sgl);
                        if (sgh == 0u) sgh = 1u;
                        c->cflags3 |= Cf3SelectionGroup;
                        c->selection_group_id = sgh;
                    }
                }
                if (sgs) JS_FreeCString(s->js, sgs);
            } else if (JS_IsNumber(sgv)) {
                uint32_t sgu = 0u;
                if (JS_ToUint32(s->js, &sgu, sgv) == 0 && sgu != 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->cflags3 |= Cf3SelectionGroup;
                        c->selection_group_id = sgu;
                    }
                }
            }
            JS_FreeValue(s->js, sgv);
        }
        {
            float iv = 0.f;
            const bool has_ins = inlay_ui_opt_number_prop(s, props, "inset", &iv, false, -16384.0, 16384.0);
            float tv = 0.f, rv = 0.f, bv = 0.f, lv = 0.f;
            const bool has_t = inlay_ui_opt_number_prop(s, props, "top", &tv, false, -16384.0, 16384.0);
            const bool has_r = inlay_ui_opt_number_prop(s, props, "right", &rv, false, -16384.0, 16384.0);
            const bool has_b = inlay_ui_opt_number_prop(s, props, "bottom", &bv, false, -16384.0, 16384.0);
            const bool has_l = inlay_ui_opt_number_prop(s, props, "left", &lv, false, -16384.0, 16384.0);
            if (has_ins || has_t || has_r || has_b || has_l) {
                if (auto* c = inlay_ui_ensure_cold(s, st)) {
                    if (has_ins) {
                        c->insets.left = c->insets.top = c->insets.right = c->insets.bottom = iv;
                        c->insets.mask |= uint8_t(ETCH_INSET_ALL);
                    }
                    if (has_t) { c->insets.top = tv; c->insets.mask |= uint8_t(ETCH_INSET_TOP); }
                    if (has_r) { c->insets.right = rv; c->insets.mask |= uint8_t(ETCH_INSET_RIGHT); }
                    if (has_b) { c->insets.bottom = bv; c->insets.mask |= uint8_t(ETCH_INSET_BOTTOM); }
                    if (has_l) { c->insets.left = lv; c->insets.mask |= uint8_t(ETCH_INSET_LEFT); }
                    c->cflags2 |= Cf2HasInsets;
                }
            }
        }
        {
            const JSValue hv = JS_GetPropertyStr(s->js, props, "heroId");
            if (JS_IsString(hv)) {
                size_t hl = 0u;
                const char* hs = JS_ToCStringLen(s->js, &hl, hv);
                if (hs && hl > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        uint32_t hh = inlay_fnv1a_32(hs, hl);
                        if (hh == 0u) hh = 1u;
                        c->hero_id = hh;
                        c->cflags2 |= Cf2HasHeroId;
                    }
                }
                if (hs) JS_FreeCString(s->js, hs);
            } else if (JS_IsNumber(hv)) {
                uint32_t hu = 0u;
                if (JS_ToUint32(s->js, &hu, hv) == 0 && hu != 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->hero_id = hu;
                        c->cflags2 |= Cf2HasHeroId;
                    }
                }
            }
            JS_FreeValue(s->js, hv);
        }
        {
            const JSValue gv = JS_GetPropertyStr(s->js, props, "group");
            if (JS_IsBool(gv)) {
                if (JS_ToBool(s->js, gv) > 0) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->cflags2 |= Cf2Group;
                        c->group_name_hash = 0u;
                    }
                }
            } else if (JS_IsString(gv)) {
                size_t gl = 0u;
                const char* gs = JS_ToCStringLen(s->js, &gl, gv);
                if (gs && gl > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->cflags2 |= Cf2Group;
                        c->group_name_hash = inlay_fnv1a_32(gs, gl);
                    }
                }
                if (gs) JS_FreeCString(s->js, gs);
            }
            JS_FreeValue(s->js, gv);
        }

        EtchAttachTo at_to = ETCH_ATTACH_NONE;
        if (peek_str_prop(s, props, "attachTo", [&](const char* c, size_t n) noexcept {
                return parse_attach_token(c, n, &at_to);
            })) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->attach_to = at_to;
                c->cflags |= CfHasAttachTo;
            }
        }
        EtchAnchor anc = ETCH_ANCHOR_TOP_LEFT;
        if (peek_str_prop(s, props, "anchor", [&](const char* c, size_t n) noexcept {
                return parse_anchor_token(c, n, &anc);
            })) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->anchor_element = anc;
                c->cflags |= CfHasAnchorElement;
            }
        }
        if (peek_str_prop(s, props, "anchorParent", [&](const char* c, size_t n) noexcept {
                return parse_anchor_token(c, n, &anc);
            })) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->anchor_parent = anc;
                c->cflags |= CfHasAnchorParent;
            }
        }
        float ox = 0.f;
        float oy = 0.f;
        const bool has_ox = inlay_ui_opt_number_prop(s, props, "offsetX", &ox, false, -16384.0, 16384.0);
        const bool has_oy = inlay_ui_opt_number_prop(s, props, "offsetY", &oy, false, -16384.0, 16384.0);
        if (has_ox || has_oy) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                if (has_ox) c->floating_offset.x = ox;
                if (has_oy) c->floating_offset.y = oy;
                c->cflags |= CfHasFloatingOffset;
            }
        }
        int32_t zi = 0;
        if (inlay_ui_opt_int_prop(s, props, "zIndex", -32768, 32767, &zi)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->z_index = static_cast<int16_t>(zi);
                c->cflags |= CfHasZIndex;
            }
        }
        if (inlay_ui_opt_bool_prop(s, props, "clipChildren", &btmp) ||
            (!JS_HasException(s->js) && inlay_ui_opt_bool_prop(s, props, "clip", &btmp))) {
            st.flags |= NfHasClipChildren;
            if (btmp) st.flags |= NfClipChildren;
            else st.flags &= ~NfClipChildren;
        }
        if (inlay_ui_bool_prop(s, props, "pointerPassthrough")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags |= CfPointerPassthrough;
        }
        if (inlay_ui_bool_prop(s, props, "windowDragPassthrough")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags |= CefWindowDragPassthrough;
        }
        if (inlay_ui_opt_bool_prop(s, props, "clampToViewport", &btmp)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->cflags |= CfHasClampToViewport;
                if (btmp) c->cflags |= CfClampToViewport;
                else c->cflags &= ~CfClampToViewport;
            }
        }
        if (inlay_ui_bool_prop(s, props, "flipOnOverflow")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags |= CfFlipOnOverflow;
        }
        if (inlay_ui_opt_bool_prop(s, props, "scrollX", &btmp) ||
            inlay_ui_opt_bool_prop(s, props, "scroll_x", &btmp)) {
            st.flags |= NfHasScrollX;
            if (btmp) st.flags |= NfScrollX;
            else st.flags &= ~NfScrollX;
        }
        if (inlay_ui_opt_bool_prop(s, props, "scrollY", &btmp) ||
            inlay_ui_opt_bool_prop(s, props, "scroll_y", &btmp)) {
            st.flags |= NfHasScrollY;
            if (btmp) st.flags |= NfScrollY;
            else st.flags &= ~NfScrollY;
        }
        if (inlay_ui_bool_prop(s, props, "animateLayout")) st.flags |= NfAnimateLayout;
        if (inlay_ui_bool_prop(s, props, "animateChildren")) st.flags3 |= Nf3AnimateChildren;
    }

    // Widget-specific properties
    if ((pm & PmFont) &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_SCROLL ||
         kind == INLAY_UI_BUTTON || kind == INLAY_UI_BADGE || kind == INLAY_UI_INPUT ||
         kind == INLAY_UI_CHECKBOX || kind == INLAY_UI_TOGGLE || kind == INLAY_UI_TABS ||
         kind == INLAY_UI_TAB || kind == INLAY_UI_SELECT || kind == INLAY_UI_OPTION ||
         kind == INLAY_UI_MENU_ITEM || kind == INLAY_UI_TABLE_HEADER ||
         kind == INLAY_UI_TABLE_ROW || kind == INLAY_UI_TABLE_CELL ||
         kind == INLAY_UI_INPUT_GROUP || kind == INLAY_UI_KBD ||
         kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK ||
         inlay_ui_is_ext_widget(kind))) {
        parse_font_props(s, props, st);
        parse_opentype_props(s, props, st);
    }

    if ((pm & PmDisabled) &&
        (kind == INLAY_UI_BUTTON || kind == INLAY_UI_INPUT || kind == INLAY_UI_CHECKBOX ||
         kind == INLAY_UI_TOGGLE || kind == INLAY_UI_SLIDER || kind == INLAY_UI_COMBOBOX ||
         kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_MENU ||
         kind == INLAY_UI_TAB || kind == INLAY_UI_SELECT || kind == INLAY_UI_OPTION ||
         kind == INLAY_UI_MENU_ITEM)) {
        if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
    }

    if ((pm & PmClick) &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_SCROLL ||
         kind == INLAY_UI_BADGE || kind == INLAY_UI_IMAGE || kind == INLAY_UI_AVATAR ||
         kind == INLAY_UI_ICON || kind == INLAY_UI_SVG || kind == INLAY_UI_KBD ||
         kind == INLAY_UI_TABLE_ROW || kind == INLAY_UI_TABLE_CELL ||
         kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK || kind == INLAY_UI_INPUT_GROUP)) {
        parse_clickable_events(s, props, st, node_index);
    }
    if ((pm & PmDndKeys) &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_BUTTON ||
         kind == INLAY_UI_SCROLL || kind == INLAY_UI_INPUT || kind == INLAY_UI_CODE_EDITOR ||
         kind == INLAY_UI_TERMINAL || kind == INLAY_UI_TREE_ITEM || kind == INLAY_UI_DOCK_PANE ||
         kind == INLAY_UI_INPUT_GROUP || kind == INLAY_UI_MODAL)) {
        parse_dnd_and_keys(s, props, st);
    }

    if (kind == INLAY_UI_BUTTON) {
        peek_str_prop(s, props, "variant", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "primary")) st.button_variant = uint8_t(ETCH_BUTTON_PRIMARY);
            else if (inlay_ui_str_eq(c, n, "ghost")) st.button_variant = uint8_t(ETCH_BUTTON_GHOST);
            else if (inlay_ui_str_eq(c, n, "danger")) st.button_variant = uint8_t(ETCH_BUTTON_DANGER);
            else st.button_variant = uint8_t(ETCH_BUTTON_DEFAULT);
            return true;
        });
        peek_str_prop(s, props, "type", [&](const char* c, size_t n) {
            if (inlay_ui_str_eq(c, n, "submit")) {
                if (auto* cx = ensure_core_extra(s, node_index)) cx->flags |= CefButtonSubmit;
                return true;
            }
            return false;
        });
        inlay_ui_parse_widget_icon(s, props, st);
        if (pm & PmClick) parse_clickable_events(s, props, st, node_index);
        else if (has_event(st.action, st.handler)) st.flags |= NfClickable;
    } else if (kind == INLAY_UI_FORM) {
        if (!inlay_ui_parse_event_prop(s, props, "onSubmit", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
        const TextSlice reset_key = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "resetKey") : TextSlice{};
        TextSlice inv_action = {};
        uint32_t inv_handler = INLAY_UI_NONE;
        if (!JS_HasException(s->js)) {
            inlay_ui_parse_event_prop(s, props, "onInvalid", &inv_action, &inv_handler);
        }
        if (reset_key.len > 0u || has_event(inv_action, inv_handler)) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->field_name = reset_key;
                cx->field_error = inv_action;
                cx->invalid_handler = inv_handler;
            }
        }
    } else if (kind == INLAY_UI_CODE_EDITOR) {
        inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler);
        uint32_t flags = CefNone;
        if (inlay_ui_bool_prop(s, props, "readOnly")) flags |= CefInputReadOnly;
        if (inlay_ui_bool_prop(s, props, "wordWrap")) flags |= CefInputWordWrap;
        TextSlice ghost_sl = {};
        if (!JS_HasException(s->js)) {
            JSValue gv = JS_GetPropertyStr(s->js, props, "inlineCompletion");
            if (JS_IsUndefined(gv) || JS_IsNull(gv)) {
                JS_FreeValue(s->js, gv);
                gv = JS_GetPropertyStr(s->js, props, "ghostText");
            }
            if (!JS_IsUndefined(gv) && !JS_IsNull(gv)) {
                flags |= CefEditorHasGhost;
                ghost_sl = inlay_ui_copy_text_slice(s, gv);
            }
            JS_FreeValue(s->js, gv);
        }
        TextSlice search_sl = {};
        if (!JS_HasException(s->js)) {
            const JSValue sv = JS_GetPropertyStr(s->js, props, "searchQuery");
            if (!JS_IsUndefined(sv) && !JS_IsNull(sv)) {
                flags |= CefEditorHasSearch;
                search_sl = inlay_ui_copy_text_slice(s, sv);
            }
            JS_FreeValue(s->js, sv);
        }
        if (flags) {
            if (auto* options = ensure_core_extra(s, node_index)) {
                options->flags |= flags;
                options->field_name = ghost_sl;
                options->field_error = search_sl;
            }
        }
        if (!JS_HasException(s->js)) {
            CodeEditorRichSpec espec = {};
            espec.on_scroll_handler = INLAY_UI_NONE;
            espec.on_gutter_click_handler = INLAY_UI_NONE;
            espec.on_gutter_range_handler = INLAY_UI_NONE;
            espec.on_cursor_handler = INLAY_UI_NONE;
            espec.on_completion_accept_handler = INLAY_UI_NONE;
            espec.on_completion_dismiss_handler = INLAY_UI_NONE;
            bool any_rich = false;
            espec.language = inlay_ui_string_slice_prop(s, props, "language");
            if (espec.language.len > 0u) any_rich = true;
            if (inlay_ui_opt_bool_prop(s, props, "highlightBrackets", &espec.highlight_brackets)) {
                espec.has_highlight_brackets = true; any_rich = true;
            }
            if (inlay_ui_opt_bool_prop(s, props, "showIndentGuides", &espec.indent_guides)) {
                espec.has_indent_guides = true; any_rich = true;
            }
            if (inlay_ui_opt_bool_prop(s, props, "showDiagnosticTooltips", &espec.diag_tooltips)) {
                espec.has_diag_tooltips = true; any_rich = true;
            }
            if (inlay_ui_parse_event_prop(s, props, "onCursorChange", &espec.on_cursor_action, &espec.on_cursor_handler)) {
                any_rich = true;
            }
            if (inlay_ui_parse_event_prop(s, props, "onCompletionAccept", &espec.on_completion_accept_action, &espec.on_completion_accept_handler)) {
                any_rich = true;
            }
            if (inlay_ui_parse_event_prop(s, props, "onCompletionDismiss", &espec.on_completion_dismiss_action, &espec.on_completion_dismiss_handler)) {
                any_rich = true;
            }
            if (inlay_ui_bool_prop(s, props, "autoHeight")) { espec.auto_height = true; any_rich = true; }
            if (inlay_ui_bool_prop(s, props, "showOverviewRuler")) { espec.show_overview_ruler = true; any_rich = true; }
            if (inlay_ui_bool_prop(s, props, "showMinimap") || inlay_ui_bool_prop(s, props, "minimap")) {
                espec.show_minimap = true; any_rich = true;
            }
            if (inlay_ui_bool_prop(s, props, "searchCaseSensitive")) {
                espec.search_case_sensitive = true; any_rich = true;
            }
            if (inlay_ui_opt_bool_prop(s, props, "showLineNumbers", &espec.show_line_numbers) ||
                inlay_ui_opt_bool_prop(s, props, "lineNumbers", &espec.show_line_numbers)) {
                espec.has_show_line_numbers = true; any_rich = true;
            }
            if (inlay_ui_opt_number_prop(s, props, "gutterTagWidth", &espec.gutter_tag_width, false, 0.0, 256.0)) any_rich = true;
            if (inlay_ui_opt_number_prop(s, props, "scrollX", &espec.scroll_x, false, 0.0, 1e7)) { espec.has_scroll_x = true; any_rich = true; }
            if (inlay_ui_opt_number_prop(s, props, "scrollY", &espec.scroll_y, false, 0.0, 1e7)) { espec.has_scroll_y = true; any_rich = true; }
            espec.sticky_header = inlay_ui_string_slice_prop(s, props, "stickyHeader");
            if (espec.sticky_header.len > 0u) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onScroll", &espec.on_scroll_action, &espec.on_scroll_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onGutterClick", &espec.on_gutter_click_action, &espec.on_gutter_click_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onGutterRange", &espec.on_gutter_range_action, &espec.on_gutter_range_handler)) any_rich = true;

            auto read_len = [&](JSValueConst arr, uint32_t cap) -> uint32_t {
                if (!JS_IsArray(arr)) return 0u;
                const JSValue lv = JS_GetPropertyStr(s->js, arr, "length");
                uint32_t n = 0u;
                (void)JS_ToUint32(s->js, &n, lv);
                JS_FreeValue(s->js, lv);
                return n > cap ? cap : n;
            };
            // inlayHints
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "inlayHints");
                const uint32_t n = read_len(arr, 256u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_hints, s->tree.editor_hint_count, s->tree.editor_hint_cap, n, 4096u);
                    if (off != INLAY_UI_NONE) {
                        espec.hint_off = off; espec.hint_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorInlayHintItem it = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "line", 10000000u, &it.line);
                                if (!inlay_ui_opt_uint_prop(s, el, "colByte", 1000000u, &it.col)) {
                                    inlay_ui_opt_uint_prop(s, el, "col", 1000000u, &it.col);
                                }
                                it.text = inlay_ui_string_slice_prop(s, el, "text");
                                parse_color_prop(s, el, "color", &it.color);
                                parse_color_prop(s, el, "bg", &it.bg);
                                parse_color_prop(s, el, "borderColor", &it.border_color);
                                inlay_ui_opt_number_prop(s, el, "radius", &it.radius, false, 0.0, 32.0);
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_hints[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            // inlineHighlights
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "inlineHighlights");
                const uint32_t n = read_len(arr, 512u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_inline_hls, s->tree.editor_inline_hl_count, s->tree.editor_inline_hl_cap, n, 8192u);
                    if (off != INLAY_UI_NONE) {
                        espec.hl_off = off; espec.hl_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorInlineHlItem it = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "line", 10000000u, &it.line);
                                inlay_ui_opt_uint_prop(s, el, "startCol", 1000000u, &it.start_col);
                                inlay_ui_opt_uint_prop(s, el, "endCol", 1000000u, &it.end_col);
                                parse_color_prop(s, el, "bg", &it.bg);
                                parse_color_prop(s, el, "borderColor", &it.border_color);
                                inlay_ui_opt_number_prop(s, el, "radius", &it.radius, false, 0.0, 32.0);
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_inline_hls[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            // overviewMarkers
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "overviewMarkers");
                const uint32_t n = read_len(arr, 512u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_markers, s->tree.editor_marker_count, s->tree.editor_marker_cap, n, 8192u);
                    if (off != INLAY_UI_NONE) {
                        espec.marker_off = off; espec.marker_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorOverviewItem it = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "line", 10000000u, &it.line);
                                parse_color_prop(s, el, "color", &it.color);
                                uint32_t lane = 0u;
                                if (inlay_ui_opt_uint_prop(s, el, "lane", 2u, &lane)) it.lane = uint8_t(lane);
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_markers[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            // lineDecorations
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "lineDecorations");
                const uint32_t n = read_len(arr, 512u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_line_decos, s->tree.editor_line_deco_count, s->tree.editor_line_deco_cap, n, 8192u);
                    if (off != INLAY_UI_NONE) {
                        espec.deco_off = off; espec.deco_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorLineDecoItem it = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "line", 10000000u, &it.line);
                                parse_color_prop(s, el, "rowBg", &it.row_bg);
                                parse_color_prop(s, el, "gutterBar", &it.gutter_bar);
                                parse_color_prop(s, el, "gutterTagColor", &it.gutter_tag_color);
                                it.gutter_tag = inlay_ui_string_slice_prop(s, el, "gutterTag");
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_line_decos[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            // folds
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "folds");
                const uint32_t n = read_len(arr, 256u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_folds, s->tree.editor_fold_count, s->tree.editor_fold_cap, n, 4096u);
                    if (off != INLAY_UI_NONE) {
                        espec.fold_off = off; espec.fold_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorFoldItem it = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                if (!inlay_ui_opt_uint_prop(s, el, "startLine", 10000000u, &it.start)) {
                                    inlay_ui_opt_uint_prop(s, el, "start", 10000000u, &it.start);
                                }
                                if (!inlay_ui_opt_uint_prop(s, el, "endLine", 10000000u, &it.end)) {
                                    inlay_ui_opt_uint_prop(s, el, "end", 10000000u, &it.end);
                                }
                                it.collapsed = true;
                                inlay_ui_opt_bool_prop(s, el, "collapsed", &it.collapsed);
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_folds[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            // viewZones
            {
                const JSValue arr = JS_GetPropertyStr(s->js, props, "viewZones");
                const uint32_t n = read_len(arr, 64u);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.editor_view_zones, s->tree.editor_view_zone_count, s->tree.editor_view_zone_cap, n, 1024u);
                    if (off != INLAY_UI_NONE) {
                        espec.vz_off = off; espec.vz_cnt = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            EditorViewZoneItem it = {};
                            it.height = 60.f;
                            const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "id", UINT32_MAX, &it.id);
                                inlay_ui_opt_uint_prop(s, el, "afterLine", 10000000u, &it.after_line);
                                inlay_ui_opt_number_prop(s, el, "height", &it.height, false, 4.0, 2048.0);
                                it.above_line = inlay_ui_bool_prop(s, el, "aboveLine");
                                parse_color_prop(s, el, "fillColor", &it.fill_color);
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.editor_view_zones[off + i] = it;
                        }
                    }
                }
                JS_FreeValue(s->js, arr);
            }
            if (any_rich && !JS_HasException(s->js)) {
                const uint32_t eidx = inlay_ui_alloc_pool(s, s->tree.editor_rich_specs, s->tree.editor_rich_spec_count,
                                                          s->tree.editor_rich_spec_cap, 1u, s->desc.max_nodes);
                if (eidx != INLAY_UI_NONE) {
                    s->tree.editor_rich_specs[eidx] = espec;
                    st.ext_idx = eidx;
                }
            }
        }
    } else if (kind == INLAY_UI_INPUT) {
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
        bool input_bare = inlay_ui_bool_prop(s, props, "bare");
        peek_str_prop(s, props, "variant", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "bare") || inlay_ui_str_eq(c, n, "unstyled") || inlay_ui_str_eq(c, n, "ghost")) {
                input_bare = true;
                return true;
            }
            return false;
        });
        if (input_bare) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags2 |= Cef2InputBare;
        }
        {
            const JSValue li = JS_GetPropertyStr(s->js, props, "leadingIcon");
            if (JS_IsString(li)) {
                const TextSlice sl = inlay_ui_copy_text_slice(s, li);
                if (sl.len > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->icon_name = sl;
                        c->cflags2 |= Cf2HasLeadingIcon;
                    }
                }
            } else if (JS_IsNumber(li)) {
                uint32_t u = 0u;
                if (JS_ToUint32(s->js, &u, li) == 0 && u < uint32_t(ETCH_INVALID_ICON)) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->leading_icon_id = static_cast<uint16_t>(u);
                        c->cflags2 |= Cf2HasLeadingIcon;
                    }
                }
            }
            JS_FreeValue(s->js, li);
            const JSValue ti = JS_GetPropertyStr(s->js, props, "trailingIcon");
            if (JS_IsString(ti)) {
                const TextSlice sl = inlay_ui_copy_text_slice(s, ti);
                if (sl.len > 0u) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->trailing_icon_name = sl;
                        c->cflags2 |= Cf2HasTrailingIcon;
                    }
                }
            } else if (JS_IsNumber(ti)) {
                uint32_t u = 0u;
                if (JS_ToUint32(s->js, &u, ti) == 0 && u < uint32_t(ETCH_INVALID_ICON)) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) {
                        c->trailing_icon_id = static_cast<uint16_t>(u);
                        c->cflags2 |= Cf2HasTrailingIcon;
                    }
                }
            }
            JS_FreeValue(s->js, ti);
        }
        const MobileInputProps mobile_input = inlay_ui_parse_mobile_input(s, props);
        const bool password = mobile_input.kind == ETCH_TEXT_INPUT_KIND_PASSWORD;
        uint32_t flags = password ? CefInputPassword : CefNone;
        if (inlay_ui_bool_prop(s, props, "multiline") && !password) flags |= CefInputMultiline;
        if (inlay_ui_bool_prop(s, props, "readOnly")) flags |= CefInputReadOnly;
        if (inlay_ui_bool_prop(s, props, "wordWrap")) flags |= CefInputWordWrap;
        if (inlay_ui_bool_prop(s, props, "required")) flags |= CefInputRequired;
        if (inlay_ui_bool_prop(s, props, "autoGrow") && !password) flags |= CefInputAutoGrow;
        float min_h = 0.f;
        float max_h = 0.f;
        const bool has_min_h = !JS_HasException(s->js) && inlay_ui_opt_number_prop(s, props, "minHeight", &min_h, false, 16.0, 2048.0);
        const bool has_max_h = !JS_HasException(s->js) && inlay_ui_opt_number_prop(s, props, "maxHeight", &max_h, false, 16.0, 4096.0);
        if (has_min_h || has_max_h) flags |= CefInputHasAutoGrowRange;
        bool submit_enter = false;
        if (inlay_ui_opt_bool_prop(s, props, "submitOnEnter", &submit_enter)) {
            flags |= CefInputHasSubmitEnter;
            if (submit_enter) flags |= CefInputSubmitEnterVal;
        }
        TextSlice submit_action = {};
        uint32_t submit_handler = INLAY_UI_NONE;
        if (!JS_HasException(s->js)) {
            inlay_ui_parse_event_prop(s, props, "onSubmit", &submit_action, &submit_handler);
        }
        const TextSlice fname = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "name") : TextSlice{};
        const TextSlice ferr = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "error") : TextSlice{};
        const TextSlice fpat = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "pattern") : TextSlice{};
        uint16_t flags2 = Cef2None;
        {
            const JSValue vv = JS_GetPropertyStr(s->js, props, "value");
            if (!JS_IsUndefined(vv) && !JS_IsNull(vv)) flags2 |= Cef2ControlledVal;
            JS_FreeValue(s->js, vv);
        }
        TextSlice fdef = {};
        if (!JS_HasException(s->js)) {
            const JSValue dv = JS_GetPropertyStr(s->js, props, "defaultValue");
            if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
                flags2 |= Cef2HasDefaultVal;
                fdef = inlay_ui_copy_text_slice(s, dv);
            }
            JS_FreeValue(s->js, dv);
        }
        uint32_t min_len = 0u;
        uint32_t max_len = 0u;
        if (!JS_HasException(s->js) && inlay_ui_opt_uint_prop(s, props, "minLength", kInputBufHardCap, &min_len)) {
            flags |= CefInputHasMinLen;
        }
        if (!JS_HasException(s->js) && inlay_ui_opt_uint_prop(s, props, "maxLength", kInputBufHardCap, &max_len)) {
            flags |= CefInputHasMaxLen;
        }
        if (flags || flags2 || has_event(submit_action, submit_handler) || fname.len > 0u || ferr.len > 0u ||
            fpat.len > 0u || fdef.len > 0u ||
            mobile_input.kind != ETCH_TEXT_INPUT_KIND_TEXT ||
            mobile_input.capitalization != ETCH_TEXT_CAPITALIZATION_NONE ||
            mobile_input.disable_autocorrect || mobile_input.hide_touch_handles) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->mobile_input = mobile_input;
                cx->flags |= flags;
                cx->flags2 |= flags2;
                cx->submit_action = submit_action;
                cx->submit_handler = submit_handler;
                cx->field_name = fname;
                cx->field_error = ferr;
                cx->field_pattern = fpat;
                cx->default_val_str = fdef;
                cx->min_length = min_len;
                cx->max_length = max_len;
                if (has_min_h) cx->aux_f0 = min_h;
                if (has_max_h) cx->aux_f1 = max_h;
            }
        }
        if (!JS_HasException(s->js)) {
            InputRichSpec ispec = {};
            ispec.on_accept_ghost_handler = INLAY_UI_NONE;
            ispec.on_paste_image_handler = INLAY_UI_NONE;
            ispec.on_caret_handler = INLAY_UI_NONE;
            bool any_rich = false;
            ispec.ghost_text = inlay_ui_string_slice_prop(s, props, "ghostText");
            if (ispec.ghost_text.len > 0u) any_rich = true;
            if (parse_color_prop(s, props, "ghostColor", &ispec.ghost_color)) any_rich = true;
            if (inlay_ui_bool_prop(s, props, "acceptGhostOnTab")) { ispec.accept_ghost_on_tab = true; any_rich = true; }
            if (inlay_ui_parse_event_prop(s, props, "onAcceptGhost", &ispec.on_accept_ghost_action, &ispec.on_accept_ghost_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onPasteImage", &ispec.on_paste_image_action, &ispec.on_paste_image_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onCaret", &ispec.on_caret_action, &ispec.on_caret_handler)) any_rich = true;
            const JSValue hl_arr = JS_GetPropertyStr(s->js, props, "highlights");
            if (JS_IsArray(hl_arr)) {
                const JSValue lv = JS_GetPropertyStr(s->js, hl_arr, "length");
                uint32_t n = 0u;
                (void)JS_ToUint32(s->js, &n, lv);
                JS_FreeValue(s->js, lv);
                if (n > 128u) n = 128u;
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.input_highlights, s->tree.input_highlight_count, s->tree.input_highlight_cap, n, 4096u);
                    if (off != INLAY_UI_NONE) {
                        ispec.hl_offset = off; ispec.hl_count = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            InputHighlightItem item = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, hl_arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "offset", 65536u, &item.offset);
                                inlay_ui_opt_uint_prop(s, el, "length", 65536u, &item.length);
                                parse_color_prop(s, el, "color", &item.color);
                                parse_color_prop(s, el, "bg", &item.bg);
                                parse_color_prop(s, el, "borderColor", &item.border_color);
                                inlay_ui_opt_number_prop(s, el, "radius", &item.radius, false, 0.0, 32.0);
                                item.atomic = inlay_ui_bool_prop(s, el, "atomic");
                            }
                            JS_FreeValue(s->js, el);
                            s->tree.input_highlights[off + i] = item;
                        }
                    }
                }
            }
            JS_FreeValue(s->js, hl_arr);
            if (any_rich && !JS_HasException(s->js)) {
                const uint32_t ridx = inlay_ui_alloc_pool(s, s->tree.input_rich_specs, s->tree.input_rich_spec_count,
                                                          s->tree.input_rich_spec_cap, 1u, s->desc.max_nodes);
                if (ridx != INLAY_UI_NONE) {
                    s->tree.input_rich_specs[ridx] = ispec;
                    st.ext_idx = ridx;
                }
            }
        }
    } else if (kind == INLAY_UI_TOGGLE || kind == INLAY_UI_CHECKBOX) {
        uint16_t ctrl_f2 = Cef2None;
        bool chk_val = false;
        if (inlay_ui_opt_bool_prop(s, props, "checked", &chk_val)) {
            ctrl_f2 |= Cef2ControlledVal;
            if (chk_val) st.flags |= NfChecked;
        }
        bool dchk_val = false;
        if (inlay_ui_opt_bool_prop(s, props, "defaultChecked", &dchk_val)) {
            ctrl_f2 |= Cef2HasDefaultVal | (dchk_val ? Cef2DefaultChecked : Cef2None);
        }
        const TextSlice fname = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "name") : TextSlice{};
        const bool req = inlay_ui_bool_prop(s, props, "required");
        if (ctrl_f2 || fname.len > 0u || req) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->flags2 |= ctrl_f2;
                if (fname.len > 0u) cx->field_name = fname;
                if (req) cx->flags |= CefInputRequired;
            }
        }
        if (kind == INLAY_UI_CHECKBOX && inlay_ui_bool_prop(s, props, "indeterminate")) {
            st.flags |= NfIndeterminate;
        }
        if (kind == INLAY_UI_TOGGLE) {
            // Switch / Toggle extra styling: size ('sm'|'md'|'lg'), onColor, offColor, thumbColor, trackWidth, trackHeight
            parse_color_prop(s, props, "onColor", &st.color);
            float tw = 0.f;
            float th = 0.f;
            bool has_tw = false;
            bool has_th = false;
            peek_str_prop(s, props, "size", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "sm")) { tw = 30.f; th = 16.f; has_tw = has_th = true; return true; }
                if (inlay_ui_str_eq(c, n, "md")) { tw = 38.f; th = 20.f; has_tw = has_th = true; return true; }
                if (inlay_ui_str_eq(c, n, "lg")) { tw = 46.f; th = 24.f; has_tw = has_th = true; return true; }
                return false;
            });
            if (inlay_ui_opt_number_prop(s, props, "trackWidth", &tw, false, 16.0, 256.0)) has_tw = true;
            if (inlay_ui_opt_number_prop(s, props, "trackHeight", &th, false, 10.0, 128.0)) has_th = true;
            float tr = 0.f, thr = 0.f, tpad = 0.f;
            const bool has_tr = inlay_ui_opt_number_prop(s, props, "trackRadius", &tr, false, 0.0, 128.0);
            const bool has_thr = inlay_ui_opt_number_prop(s, props, "thumbRadius", &thr, false, 0.0, 128.0);
            const bool has_tpad = inlay_ui_opt_number_prop(s, props, "thumbPadding", &tpad, false, 0.0, 32.0);
            ColorRef off_col = {};
            const bool has_off = parse_color_prop(s, props, "offColor", &off_col);
            ColorRef thumb_col = {};
            const bool has_thumb = parse_color_prop(s, props, "thumbColor", &thumb_col);
            if (has_tw || has_th || has_tr || has_thr || has_tpad || has_off || has_thumb) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    if (has_tw) { cx->aux_f0 = tw; cx->flags |= CefSwitchHasTrackW; }
                    if (has_th) { cx->aux_f1 = th; cx->flags |= CefSwitchHasTrackH; }
                    if (has_tr) { cx->aux_f2 = tr; cx->flags |= CefSwitchHasTrackR; }
                    if (has_thr) { cx->aux_f3 = thr; cx->flags |= CefSwitchHasThumbR; }
                    if (has_tpad) { cx->aux_f4 = tpad; cx->flags |= CefSwitchHasThumbPad; }
                    if (has_off) cx->color_a = off_col;
                    if (has_thumb) cx->color_b = thumb_col;
                }
            }
        }
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
    } else if (kind == INLAY_UI_PROGRESS || kind == INLAY_UI_SLIDER) {
        ColorRef tc = {};
        if (parse_color_prop(s, props, "trackColor", &tc)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->track_color = tc;
        }
        if (inlay_ui_opt_number_prop(s, props, "value", &st.value, true)) st.flags2 |= Nf2HasValue;
        float mv = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "min", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->min_val = mv; st.flags2 |= Nf2HasMin; }
        }
        if (inlay_ui_opt_number_prop(s, props, "max", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->max_val = mv; st.flags2 |= Nf2HasMax; }
        }
        if (inlay_ui_opt_number_prop(s, props, "step", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->step = mv; st.flags2 |= Nf2HasStep; }
        }
        if (kind == INLAY_UI_PROGRESS) {
            const bool anim = inlay_ui_bool_prop(s, props, "animated");
            const bool indet = inlay_ui_bool_prop(s, props, "indeterminate");
            const bool show_pct = inlay_ui_bool_prop(s, props, "showPercent");
            bool is_ring = false;
            peek_str_prop(s, props, "variant", [&](const char* c, size_t n) noexcept {
                if (inlay_ui_str_eq(c, n, "ring") || inlay_ui_str_eq(c, n, "circular")) {
                    is_ring = true;
                    return true;
                }
                return false;
            });
            float thick = 0.f;
            const bool has_thick = inlay_ui_opt_number_prop(s, props, "thickness", &thick, false, 1.0, 64.0);
            if (anim || indet || show_pct || is_ring || has_thick) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    if (anim) cx->flags |= CefProgressAnimated;
                    if (indet) cx->flags |= CefProgressIndeterm;
                    if (is_ring) cx->flags |= CefProgressRing;
                    if (show_pct) cx->flags |= CefProgressShowPercent;
                    if (has_thick) { cx->aux_f0 = thick; cx->flags |= CefProgressHasThick; }
                }
            }
        } else {
            float def_v = 0.f;
            const bool has_def = !(st.flags2 & Nf2HasValue) &&
                                 inlay_ui_opt_number_prop(s, props, "defaultValue", &def_v, true);
            const TextSlice fname = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "name") : TextSlice{};
            const bool req = inlay_ui_bool_prop(s, props, "required");
            if (has_def || fname.len > 0u || req) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    if (has_def) { cx->aux_f0 = def_v; cx->flags2 |= Cef2HasDefaultVal; }
                    if (fname.len > 0u) cx->field_name = fname;
                    if (req) cx->flags |= CefInputRequired;
                }
            }
            if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
                inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
            }
        }
    } else if (kind == INLAY_UI_BADGE) {
        uint8_t bv = BadgeDefault;
        bool has_bv = false;
        peek_str_prop(s, props, "variant", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "secondary")) { bv = BadgeSecondary; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "accent")) { bv = BadgeAccent; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "primary")) { bv = BadgePrimary; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "success")) { bv = BadgeSuccess; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "warning") || inlay_ui_str_eq(c, n, "warn")) {
                bv = BadgeWarning; has_bv = true; return true;
            }
            if (inlay_ui_str_eq(c, n, "danger") || inlay_ui_str_eq(c, n, "error")) {
                bv = BadgeDanger; has_bv = true; return true;
            }
            if (inlay_ui_str_eq(c, n, "info")) { bv = BadgeInfo; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "outline")) { bv = BadgeOutline; has_bv = true; return true; }
            if (inlay_ui_str_eq(c, n, "default")) { bv = BadgeDefault; has_bv = true; return true; }
            return false;
        });
        const bool dot = inlay_ui_bool_prop(s, props, "dot");
        if (has_bv || dot) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                if (has_bv) cx->badge_variant = bv;
                if (dot) cx->flags |= CefBadgeDot;
            }
        }
    } else if (kind == INLAY_UI_IMAGE) {
        const TextSlice src_sl = inlay_ui_string_slice_prop(s, props, "src");
        if (src_sl.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->src = src_sl;
        }
        uint32_t sp = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "spriteId", UINT32_MAX, &sp)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->sprite_id = sp;
                st.flags2 |= Nf2HasSprite;
            }
        }
        uint32_t icon = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "iconId", uint32_t(ETCH_INVALID_ICON - 1u), &icon)) {
            st.flags2 |= Nf2HasIcon;
            st.icon_id = static_cast<uint16_t>(icon);
        }
        ColorRef sec_col = {};
        if (parse_color_prop(s, props, "secondaryColor", &sec_col)) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->color_a = sec_col;
                cx->flags |= CefIconHasSecondaryCol;
            }
        }
        peek_str_prop(s, props, "fit", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "contain")) st.image_fit = uint8_t(ETCH_IMAGE_FIT_CONTAIN);
            else if (inlay_ui_str_eq(c, n, "cover")) st.image_fit = uint8_t(ETCH_IMAGE_FIT_COVER);
            else st.image_fit = uint8_t(ETCH_IMAGE_FIT_FILL);
            return true;
        });
    } else if (kind == INLAY_UI_TABS) {
        parse_items_prop(s, props, 16u, st, node_index, true);
        bool tabs_underline = false;
        peek_str_prop(s, props, "variant", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "underline") || inlay_ui_str_eq(c, n, "line")) {
                tabs_underline = true;
                return true;
            }
            return false;
        });
        if (tabs_underline) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags2 |= Cef2TabsUnderline;
        }
        static constexpr const char* kTabStrKeys[3] = {"value", "active", "selected"};
        static constexpr const char* kTabIntKeys[3] = {"active", "selected", "value"};
        parse_keyed_str_or_int_value(s, props, st, kTabStrKeys, kTabIntKeys, 15);
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
    } else if (kind == INLAY_UI_PULL_TO_REFRESH) {
        float threshold = 64.f;
        inlay_ui_opt_number_prop(s, props, "threshold", &threshold, false, 1.0, 4096.0);
        st.value = threshold;
        if (inlay_ui_bool_prop(s, props, "refreshing")) st.flags |= NfChecked;
        inlay_ui_parse_event_prop(s, props, "onRefresh", &st.action, &st.handler);
    } else if (kind == INLAY_UI_NAVIGATION_STACK) {
        uint32_t active = 0u;
        inlay_ui_opt_uint_prop(s, props, "activeIndex", s->desc.max_nodes, &active);
        st.int_value = static_cast<int32_t>(active);
        bool show_back = true;
        if (inlay_ui_opt_bool_prop(s, props, "showBack", &show_back)) {
            st.flags2 |= Nf2HasOpen;
            if (show_back) st.flags |= NfOpen;
        }
        inlay_ui_parse_event_prop(s, props, "onBack", &st.action, &st.handler);
    } else if (kind == INLAY_UI_TAB || kind == INLAY_UI_BOTTOM_TAB_BAR) {
        parse_value_str_or_int(s, props, st);
        if (kind == INLAY_UI_BOTTOM_TAB_BAR) {
            inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler);
        } else {
            inlay_ui_parse_widget_icon(s, props, st);
            const JSValue badge = JS_GetPropertyStr(s->js, props, "badge");
            if (JS_IsString(badge) || JS_IsNumber(badge)) {
                const TextSlice label = inlay_ui_copy_text_slice(s, badge);
                if (auto* cx = ensure_core_extra(s, node_index)) cx->tab_badge = label;
            }
            JS_FreeValue(s->js, badge);
            if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
            if (pm & PmClick) parse_clickable_events(s, props, st, node_index);
        }
    } else if (kind == INLAY_UI_COMBOBOX || kind == INLAY_UI_SELECT) {
        parse_items_prop(s, props, 65536u, st, node_index, false);
        bool open_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "open", &open_v)) {
            st.flags2 |= Nf2HasOpen;
            if (open_v) st.flags |= NfOpen;
        }
        static constexpr const char* kSelStrKeys[3] = {"value", "selected", "active"};
        static constexpr const char* kSelIntKeys[3] = {"selected", "active", "value"};
        parse_keyed_str_or_int_value(s, props, st, kSelStrKeys, kSelIntKeys, 65535);
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler) &&
            !inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
        TextSlice oc_act = {};
        uint32_t oc_h = INLAY_UI_NONE;
        if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onOpenChange", &oc_act, &oc_h)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->on_text_action = oc_act;
                c->on_text_handler = oc_h;
            }
        }
        uint16_t sel_f2 = Cef2None;
        bool srch_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "searchable", &srch_v)) {
            sel_f2 |= srch_v ? Cef2Searchable : Cef2NotSearchable;
        }
        const TextSlice fname = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "name") : TextSlice{};
        const bool req = inlay_ui_bool_prop(s, props, "required");
        TextSlice def_sl = {};
        const ColdVisualStyle* sel_cold = inlay_ui_get_cold(s, st);
        const bool sel_controlled = (st.flags2 & Nf2HasValue) != 0u || (sel_cold && (sel_cold->cflags2 & Cf2HasValueStr) != 0u);
        if (!sel_controlled && !JS_HasException(s->js)) {
            const JSValue dv = JS_GetPropertyStr(s->js, props, "defaultValue");
            if (JS_IsString(dv)) {
                def_sl = inlay_ui_copy_text_slice(s, dv);
                sel_f2 |= Cef2HasDefaultVal | Cef2DefaultChecked;
            } else if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
                int32_t di = 0;
                if (JS_ToInt32(s->js, &di, dv) == 0 && di >= 0 && di <= 65535) {
                    st.int_value = di;
                    sel_f2 |= Cef2HasDefaultVal;
                }
            }
            JS_FreeValue(s->js, dv);
        }
        if (sel_f2 || fname.len > 0u || req) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->flags2 |= sel_f2;
                if (def_sl.len > 0u) cx->default_val_str = def_sl;
                if (fname.len > 0u) cx->field_name = fname;
                if (req) cx->flags |= CefInputRequired;
            }
        }
    } else if (kind == INLAY_UI_OPTION) {
        parse_value_str_or_int(s, props, st);
        const TextSlice lbl = inlay_ui_string_slice_prop(s, props, "label");
        if (lbl.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->label_str = lbl;
                c->cflags2 |= Cf2HasLabelStr;
            }
        }
        if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
    } else if (kind == INLAY_UI_MENU_ITEM) {
        const TextSlice val = inlay_ui_string_slice_prop(s, props, "value");
        if (val.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->value_str = val;
                c->cflags2 |= Cf2HasValueStr;
            }
        }
        const TextSlice sc = inlay_ui_string_slice_prop(s, props, "shortcut");
        if (sc.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->label_str = sc;
                c->cflags2 |= Cf2HasLabelStr;
            }
        }
        const TextSlice ic = inlay_ui_string_slice_prop(s, props, "icon");
        if (ic.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->icon_name = ic;
                c->cflags2 |= Cf2HasIconName;
            }
        }
        uint32_t ic_u = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "iconId", uint32_t(ETCH_INVALID_ICON - 1u), &ic_u)) {
            st.icon_id = static_cast<uint16_t>(ic_u);
            st.flags2 |= Nf2HasIcon;
        }
        if (inlay_ui_bool_prop(s, props, "checked")) st.flags |= NfChecked;
        if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
        if (inlay_ui_bool_prop(s, props, "danger") || inlay_ui_bool_prop(s, props, "destructive")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags2 |= Cef2MenuItemDanger;
        }
        if (!inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler) &&
            !inlay_ui_parse_event_prop(s, props, "onClick", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
    } else if (kind == INLAY_UI_TABLE_ROW) {
        if (inlay_ui_bool_prop(s, props, "selected")) st.flags2 |= Nf2Selected;
    } else if (kind == INLAY_UI_TABLE_CELL) {
        if (inlay_ui_bool_prop(s, props, "numeric")) {
            st.font_id = uint16_t(ETCH_FONT_MONO);
            st.flags |= NfHasFontId;
            if ((st.flags & NfHasAlignX) == 0u) {
                st.align_x = uint8_t(ETCH_ALIGN_X_RIGHT);
                st.flags |= NfHasAlignX;
            }
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->opentype_flags |= ETCH_OT_TABULAR_NUMS;
                c->cflags |= CfHasOpenType;
            }
        }
        EtchAlignX ax = ETCH_ALIGN_X_LEFT;
        if (peek_str_prop(s, props, "align", [&](const char* c, size_t n) noexcept {
                return parse_align_x(c, n, &ax);
            })) {
            st.align_x = static_cast<uint8_t>(ax);
            st.flags |= NfHasAlignX;
        }
    } else if (kind == INLAY_UI_PRESENCE) {
        bool open_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "open", &open_v) ||
            inlay_ui_opt_bool_prop(s, props, "show", &open_v) ||
            inlay_ui_opt_bool_prop(s, props, "mounted", &open_v)) {
            st.flags2 |= Nf2HasOpen;
            if (open_v) st.flags |= NfOpen;
        }
        float es = 0.96f;
        float ey = 4.f;
        const bool has_es = inlay_ui_opt_number_prop(s, props, "exitScale", &es, false, 0.2, 2.0);
        const bool has_ey = inlay_ui_opt_number_prop(s, props, "exitY", &ey, false, -256.0, 256.0);
        if (has_es || has_ey) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                if (has_es) c->exit_scale = es;
                if (has_ey) c->exit_y = ey;
                c->cflags2 |= Cf2PresenceHasExit;
            }
        }
    } else if (kind == INLAY_UI_ICON || kind == INLAY_UI_SVG) {
        float sz = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "size", &sz, false, 4.0, 512.0)) {
            st.font_size = sz;
            st.flags |= NfHasSize;
        }
        const TextSlice nm = inlay_ui_string_slice_prop(s, props, "name");
        if (nm.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->icon_name = nm;
                c->cflags2 |= Cf2HasIconName;
            }
        }
        uint32_t ic_u = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "iconId", uint32_t(ETCH_INVALID_ICON - 1u), &ic_u)) {
            st.icon_id = static_cast<uint16_t>(ic_u);
            st.flags2 |= Nf2HasIcon;
        }
        TextSlice path_sl = inlay_ui_string_slice_prop(s, props, "path");
        if (path_sl.len == 0u && !JS_HasException(s->js)) {
            path_sl = inlay_ui_string_slice_prop(s, props, "d");
        }
        if (path_sl.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->svg_path = path_sl;
                c->cflags2 |= Cf2HasSvgPath;
            }
        }
        float sw = 2.0f;
        if (inlay_ui_opt_number_prop(s, props, "strokeWidth", &sw, false, 0.25, 16.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->svg_stroke_width = sw;
        }
        if (inlay_ui_bool_prop(s, props, "filled") || inlay_ui_bool_prop(s, props, "fill")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2SvgFilled;
        }
        // viewBox: "0 0 24 24" or [x, y, w, h]
        {
            const JSValue vb = JS_GetPropertyStr(s->js, props, "viewBox");
            if (JS_IsString(vb)) {
                size_t vl = 0u;
                const char* vs = JS_ToCStringLen(s->js, &vl, vb);
                if (vs && vl > 0u) {
                    float f[4] = {0.f, 0.f, 24.f, 24.f};
                    int fi = 0;
                    const char* p = vs;
                    const char* end = vs + vl;
                    while (p < end && fi < 4) {
                        while (p < end && (*p == ' ' || *p == ',' || *p == '\t')) ++p;
                        if (p >= end) break;
                        char* next = nullptr;
                        const float v = std::strtof(p, &next);
                        if (next == p || !std::isfinite(v)) break;
                        f[fi++] = v;
                        p = next;
                    }
                    if (fi == 4 && f[2] > 0.f && f[3] > 0.f) {
                        if (auto* c = inlay_ui_ensure_cold(s, st)) { c->svg_vb[0] = f[0]; c->svg_vb[1] = f[1]; c->svg_vb[2] = f[2]; c->svg_vb[3] = f[3]; }
                    }
                }
                if (vs) JS_FreeCString(s->js, vs);
            } else if (JS_IsArray(vb)) {
                float f[4] = {0.f, 0.f, 24.f, 24.f};
                bool all_ok = true;
                for (uint32_t i = 0u; i < 4u; ++i) {
                    const JSValue el = JS_GetPropertyUint32(s->js, vb, i);
                    double dv = 0.0;
                    if (!JS_IsNumber(el) || JS_ToFloat64(s->js, &dv, el) != 0 || !std::isfinite(dv)) all_ok = false;
                    else f[i] = static_cast<float>(dv);
                    JS_FreeValue(s->js, el);
                }
                if (all_ok && f[2] > 0.f && f[3] > 0.f) {
                    if (auto* c = inlay_ui_ensure_cold(s, st)) { c->svg_vb[0] = f[0]; c->svg_vb[1] = f[1]; c->svg_vb[2] = f[2]; c->svg_vb[3] = f[3]; }
                }
            }
            JS_FreeValue(s->js, vb);
        }
        ColorRef sec_col = {};
        if (parse_color_prop(s, props, "secondaryColor", &sec_col)) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->color_a = sec_col;
                cx->flags |= CefIconHasSecondaryCol;
            }
        }
    } else if (kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK) {
        if (inlay_ui_bool_prop(s, props, "bold")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2InlineBold;
        }
        if (inlay_ui_bool_prop(s, props, "italic")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2InlineItalic;
        }
        if (inlay_ui_bool_prop(s, props, "underline")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2InlineUnderline;
        }
        if (inlay_ui_bool_prop(s, props, "strikethrough") || inlay_ui_bool_prop(s, props, "strike")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2InlineStrike;
        }
        if (inlay_ui_bool_prop(s, props, "code")) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->cflags2 |= Cf2InlineCode;
        }
        const TextSlice href = inlay_ui_string_slice_prop(s, props, "href");
        if (href.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->label_str = href;
                c->cflags2 |= Cf2HasLabelStr;
            }
        }
    } else if (kind == INLAY_UI_MODAL) {
        if (inlay_ui_bool_prop(s, props, "open")) st.flags |= NfOpen;
        if (inlay_ui_bool_prop(s, props, "headless") || inlay_ui_bool_prop(s, props, "bare")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags2 |= Cef2ModalHeadless;
        }
        if (!inlay_ui_parse_event_prop(s, props, "onClose", &st.action, &st.handler) &&
            !inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
    } else if (kind == INLAY_UI_POPOVER) {
        bool open_v = true;
        inlay_ui_opt_bool_prop(s, props, "open", &open_v);
        if (open_v) st.flags |= NfOpen;
        if (!inlay_ui_parse_event_prop(s, props, "onClose", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
        }
    } else if (kind == INLAY_UI_SPLIT) {
        if (inlay_ui_opt_number_prop(s, props, "ratio", &st.value, false, 0.0, 1.0)) st.flags2 |= Nf2HasValue;
        float mv = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "minRatio", &mv, false, 0.0, 1.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->min_val = mv; st.flags2 |= Nf2HasMin; }
        }
        if (inlay_ui_opt_number_prop(s, props, "maxRatio", &mv, false, 0.0, 1.0)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->max_val = mv; st.flags2 |= Nf2HasMax; }
        }
        float div_sz = 0.f, div_hit = 0.f;
        const bool has_div_sz = inlay_ui_opt_number_prop(s, props, "dividerSize", &div_sz, false, 0.0, 64.0);
        const bool has_div_hit = inlay_ui_opt_number_prop(s, props, "dividerHit", &div_hit, false, 1.0, 64.0);
        bool show_grip = true;
        const bool has_grip = inlay_ui_opt_bool_prop(s, props, "showGrip", &show_grip);
        if (has_div_sz || has_div_hit || (has_grip && !show_grip)) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                if (has_div_sz) { cx->aux_f0 = div_sz; cx->flags |= CefSplitHasDividerSz; }
                if (has_div_hit) { cx->aux_f1 = div_hit; cx->flags |= CefSplitHasDividerHit; }
                if (has_grip && !show_grip) cx->flags |= CefSplitHideGrip;
            }
        }
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler) && !JS_HasException(s->js)) {
            if (!inlay_ui_parse_event_prop(s, props, "onRatioChange", &st.action, &st.handler) && !JS_HasException(s->js)) {
                inlay_ui_parse_event_prop(s, props, "action", &st.action, &st.handler);
            }
        }
    } else if (kind == INLAY_UI_MATH) {
        bool dm = true;
        inlay_ui_opt_bool_prop(s, props, "display", &dm);
        if (dm) st.flags |= NfDisplayMath;
    }
}

bool parse_tag_kind(const char* chars, size_t len, InlayUiKind* out,
                    bool* out_default_col, uint32_t* out_inline_cf2 = nullptr) noexcept {
    *out_default_col = false;
    if (out_inline_cf2) *out_inline_cf2 = 0u;
    if (!chars || len == 0u) return false;
    switch (chars[0]) {
        case 't':
            if (len == 4u && std::memcmp(chars, "text", 4u) == 0) { *out = INLAY_UI_TEXT; return true; }
            break;
        case 'b':
            if (len == 3u && std::memcmp(chars, "box", 3u) == 0) { *out = INLAY_UI_BOX; return true; }
            if (len == 6u && std::memcmp(chars, "button", 6u) == 0) { *out = INLAY_UI_BUTTON; return true; }
            break;
        case 'r':
            if (len == 3u && std::memcmp(chars, "row", 3u) == 0) { *out = INLAY_UI_BOX; return true; }
            break;
        case 'c':
            if (len == 3u && std::memcmp(chars, "col", 3u) == 0) { *out = INLAY_UI_BOX; *out_default_col = true; return true; }
            if (len == 4u && std::memcmp(chars, "card", 4u) == 0) { *out = INLAY_UI_CARD; return true; }
            break;
        case 's':
            if (len == 6u && std::memcmp(chars, "scroll", 6u) == 0) { *out = INLAY_UI_SCROLL; return true; }
            if (len == 4u && std::memcmp(chars, "span", 4u) == 0) { *out = INLAY_UI_SPAN; return true; }
            if (len == 6u && std::memcmp(chars, "spacer", 6u) == 0) { *out = INLAY_UI_SPACER; return true; }
            break;
        default:
            break;
    }
    if (inlay_ui_str_eq(chars, len, "box") || inlay_ui_str_eq(chars, len, "row")) {
        *out = INLAY_UI_BOX; return true;
    }
    if (inlay_ui_str_eq(chars, len, "col") || inlay_ui_str_eq(chars, len, "column")) {
        *out = INLAY_UI_BOX; *out_default_col = true; return true;
    }
    if (inlay_ui_str_eq(chars, len, "text")) { *out = INLAY_UI_TEXT; return true; }
    if (inlay_ui_str_eq(chars, len, "span")) { *out = INLAY_UI_SPAN; return true; }
    if (inlay_ui_str_eq(chars, len, "b") || inlay_ui_str_eq(chars, len, "strong")) {
        *out = INLAY_UI_SPAN; if (out_inline_cf2) *out_inline_cf2 = Cf2InlineBold; return true;
    }
    if (inlay_ui_str_eq(chars, len, "i") || inlay_ui_str_eq(chars, len, "em")) {
        *out = INLAY_UI_SPAN; if (out_inline_cf2) *out_inline_cf2 = Cf2InlineItalic; return true;
    }
    if (inlay_ui_str_eq(chars, len, "u")) {
        *out = INLAY_UI_SPAN; if (out_inline_cf2) *out_inline_cf2 = Cf2InlineUnderline; return true;
    }
    if (inlay_ui_str_eq(chars, len, "s") || inlay_ui_str_eq(chars, len, "del")) {
        *out = INLAY_UI_SPAN; if (out_inline_cf2) *out_inline_cf2 = Cf2InlineStrike; return true;
    }
    if (inlay_ui_str_eq(chars, len, "code")) {
        *out = INLAY_UI_SPAN; if (out_inline_cf2) *out_inline_cf2 = Cf2InlineCode; return true;
    }
    if (inlay_ui_str_eq(chars, len, "link") || inlay_ui_str_eq(chars, len, "a")) {
        *out = INLAY_UI_LINK; return true;
    }
    if (inlay_ui_str_eq(chars, len, "kbd")) { *out = INLAY_UI_KBD; return true; }
    if (inlay_ui_str_eq(chars, len, "icon")) { *out = INLAY_UI_ICON; return true; }
    if (inlay_ui_str_eq(chars, len, "svg")) { *out = INLAY_UI_SVG; return true; }
    if (inlay_ui_str_eq(chars, len, "presence")) { *out = INLAY_UI_PRESENCE; return true; }
    if (inlay_ui_str_eq(chars, len, "button")) { *out = INLAY_UI_BUTTON; return true; }
    if (inlay_ui_str_eq(chars, len, "input")) { *out = INLAY_UI_INPUT; return true; }
    if (inlay_ui_str_eq(chars, len, "inputGroup") || inlay_ui_str_eq(chars, len, "input-group")) {
        *out = INLAY_UI_INPUT_GROUP; return true;
    }
    if (inlay_ui_str_eq(chars, len, "codeEditor")) { *out = INLAY_UI_CODE_EDITOR; return true; }
    if (inlay_ui_str_eq(chars, len, "toggle") || inlay_ui_str_eq(chars, len, "switch")) {
        *out = INLAY_UI_TOGGLE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "scroll")) { *out = INLAY_UI_SCROLL; return true; }
    if (inlay_ui_str_eq(chars, len, "progress")) { *out = INLAY_UI_PROGRESS; return true; }
    if (inlay_ui_str_eq(chars, len, "slider")) { *out = INLAY_UI_SLIDER; return true; }
    if (inlay_ui_str_eq(chars, len, "badge")) { *out = INLAY_UI_BADGE; return true; }
    if (inlay_ui_str_eq(chars, len, "divider")) { *out = INLAY_UI_DIVIDER; return true; }
    if (inlay_ui_str_eq(chars, len, "image")) { *out = INLAY_UI_IMAGE; return true; }
    if (inlay_ui_str_eq(chars, len, "card")) { *out = INLAY_UI_CARD; return true; }
    if (inlay_ui_str_eq(chars, len, "form")) { *out = INLAY_UI_FORM; *out_default_col = true; return true; }
    if (inlay_ui_str_eq(chars, len, "spacer")) { *out = INLAY_UI_SPACER; return true; }
    if (inlay_ui_str_eq(chars, len, "checkbox")) { *out = INLAY_UI_CHECKBOX; return true; }
    if (inlay_ui_str_eq(chars, len, "tabs")) { *out = INLAY_UI_TABS; return true; }
    if (inlay_ui_str_eq(chars, len, "tab")) { *out = INLAY_UI_TAB; return true; }
    if (inlay_ui_str_eq(chars, len, "combobox")) { *out = INLAY_UI_COMBOBOX; return true; }
    if (inlay_ui_str_eq(chars, len, "select")) { *out = INLAY_UI_SELECT; return true; }
    if (inlay_ui_str_eq(chars, len, "selectTrigger") || inlay_ui_str_eq(chars, len, "select-trigger")) {
        *out = INLAY_UI_SELECT_TRIGGER; return true;
    }
    if (inlay_ui_str_eq(chars, len, "option")) { *out = INLAY_UI_OPTION; return true; }
    if (inlay_ui_str_eq(chars, len, "modal") || inlay_ui_str_eq(chars, len, "dialog")) {
        *out = INLAY_UI_MODAL; return true;
    }
    if (inlay_ui_str_eq(chars, len, "popover")) { *out = INLAY_UI_POPOVER; return true; }
    if (inlay_ui_str_eq(chars, len, "tooltip")) { *out = INLAY_UI_TOOLTIP; return true; }
    if (inlay_ui_str_eq(chars, len, "split")) { *out = INLAY_UI_SPLIT; return true; }
    if (inlay_ui_str_eq(chars, len, "math")) { *out = INLAY_UI_MATH; return true; }
    if (inlay_ui_str_eq(chars, len, "diagram")) { *out = INLAY_UI_DIAGRAM; return true; }
    if (inlay_ui_str_eq(chars, len, "slot")) { *out = INLAY_UI_SLOT; return true; }
    if (inlay_ui_str_eq(chars, len, "portal")) { *out = INLAY_UI_PORTAL; return true; }
    if (inlay_ui_str_eq(chars, len, "doc") || inlay_ui_str_eq(chars, len, "markdown")) {
        *out = INLAY_UI_DOC; return true;
    }
    if (inlay_ui_str_eq(chars, len, "terminal")) { *out = INLAY_UI_TERMINAL; return true; }
    if (inlay_ui_str_eq(chars, len, "virtualList") || inlay_ui_str_eq(chars, len, "virtual-list") ||
        inlay_ui_str_eq(chars, len, "virtuallist")) {
        *out = INLAY_UI_VIRTUAL_LIST; return true;
    }
    if (inlay_ui_str_eq(chars, len, "table")) { *out = INLAY_UI_TABLE; return true; }
    if (inlay_ui_str_eq(chars, len, "tableHeader") || inlay_ui_str_eq(chars, len, "table-header")) {
        *out = INLAY_UI_TABLE_HEADER; return true;
    }
    if (inlay_ui_str_eq(chars, len, "tableRow") || inlay_ui_str_eq(chars, len, "table-row")) {
        *out = INLAY_UI_TABLE_ROW; return true;
    }
    if (inlay_ui_str_eq(chars, len, "tableCell") || inlay_ui_str_eq(chars, len, "table-cell")) {
        *out = INLAY_UI_TABLE_CELL; return true;
    }
    if (inlay_ui_str_eq(chars, len, "tree")) { *out = INLAY_UI_TREE; return true; }
    if (inlay_ui_str_eq(chars, len, "treeItem") || inlay_ui_str_eq(chars, len, "tree-item") ||
        inlay_ui_str_eq(chars, len, "treeitem")) {
        *out = INLAY_UI_TREE_ITEM; return true;
    }
    if (inlay_ui_str_eq(chars, len, "menu") || inlay_ui_str_eq(chars, len, "dropdownMenu") ||
        inlay_ui_str_eq(chars, len, "dropdown-menu")) {
        *out = INLAY_UI_MENU; return true;
    }
    if (inlay_ui_str_eq(chars, len, "menuItem") || inlay_ui_str_eq(chars, len, "menu-item")) {
        *out = INLAY_UI_MENU_ITEM; return true;
    }
    if (inlay_ui_str_eq(chars, len, "menuSeparator") || inlay_ui_str_eq(chars, len, "menu-separator")) {
        *out = INLAY_UI_MENU_SEPARATOR; return true;
    }
    if (inlay_ui_str_eq(chars, len, "contextMenu") || inlay_ui_str_eq(chars, len, "context-menu") ||
        inlay_ui_str_eq(chars, len, "contextmenu")) {
        *out = INLAY_UI_CONTEXT_MENU; return true;
    }
    if (inlay_ui_str_eq(chars, len, "avatar")) { *out = INLAY_UI_AVATAR; return true; }
    if (inlay_ui_str_eq(chars, len, "toast")) { *out = INLAY_UI_TOAST; return true; }
    if (inlay_ui_str_eq(chars, len, "accordion")) { *out = INLAY_UI_ACCORDION; return true; }
    if (inlay_ui_str_eq(chars, len, "skeleton")) { *out = INLAY_UI_SKELETON; return true; }
    if (inlay_ui_str_eq(chars, len, "dockSpace") || inlay_ui_str_eq(chars, len, "dock-space") ||
        inlay_ui_str_eq(chars, len, "dockspace")) { *out = INLAY_UI_DOCK_SPACE; return true; }
    if (inlay_ui_str_eq(chars, len, "dockPane") || inlay_ui_str_eq(chars, len, "dock-pane") ||
        inlay_ui_str_eq(chars, len, "dockpane")) { *out = INLAY_UI_DOCK_PANE; return true; }
    if (inlay_ui_str_eq(chars, len, "sheet")) { *out = INLAY_UI_SHEET; return true; }
    if (inlay_ui_str_eq(chars, len, "hoverCard") || inlay_ui_str_eq(chars, len, "hover-card") ||
        inlay_ui_str_eq(chars, len, "hovercard")) { *out = INLAY_UI_HOVER_CARD; return true; }
    if (inlay_ui_str_eq(chars, len, "radioGroup") || inlay_ui_str_eq(chars, len, "radio-group") ||
        inlay_ui_str_eq(chars, len, "radiogroup")) { *out = INLAY_UI_RADIO_GROUP; return true; }
    if (inlay_ui_str_eq(chars, len, "toggleGroup") || inlay_ui_str_eq(chars, len, "toggle-group") ||
        inlay_ui_str_eq(chars, len, "togglegroup")) { *out = INLAY_UI_TOGGLE_GROUP; return true; }
    if (inlay_ui_str_eq(chars, len, "colorPicker") || inlay_ui_str_eq(chars, len, "color-picker") ||
        inlay_ui_str_eq(chars, len, "colorpicker")) { *out = INLAY_UI_COLOR_PICKER; return true; }
    if (inlay_ui_str_eq(chars, len, "viewZone") || inlay_ui_str_eq(chars, len, "view-zone") ||
        inlay_ui_str_eq(chars, len, "viewzone")) { *out = INLAY_UI_VIEW_ZONE; return true; }
    if (inlay_ui_str_eq(chars, len, "diffView") || inlay_ui_str_eq(chars, len, "diff-view") ||
        inlay_ui_str_eq(chars, len, "diffview")) { *out = INLAY_UI_DIFF_VIEW; return true; }
    if (inlay_ui_str_eq(chars, len, "canvas")) { *out = INLAY_UI_CANVAS; return true; }
    if (inlay_ui_str_eq(chars, len, "canvas-line") || inlay_ui_str_eq(chars, len, "canvasLine")) {
        *out = INLAY_UI_CANVAS_LINE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-polyline") || inlay_ui_str_eq(chars, len, "canvasPolyline")) {
        *out = INLAY_UI_CANVAS_POLYLINE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-area") || inlay_ui_str_eq(chars, len, "canvasArea")) {
        *out = INLAY_UI_CANVAS_AREA; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-bezier") || inlay_ui_str_eq(chars, len, "canvasBezier")) {
        *out = INLAY_UI_CANVAS_BEZIER; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-path") || inlay_ui_str_eq(chars, len, "canvasPath")) {
        *out = INLAY_UI_CANVAS_PATH; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-polygon") || inlay_ui_str_eq(chars, len, "canvasPolygon")) {
        *out = INLAY_UI_CANVAS_POLYGON; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-ring") || inlay_ui_str_eq(chars, len, "canvasRing")) {
        *out = INLAY_UI_CANVAS_RING; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-rect") || inlay_ui_str_eq(chars, len, "canvasRect")) {
        *out = INLAY_UI_CANVAS_RECT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-circle") || inlay_ui_str_eq(chars, len, "canvasCircle")) {
        *out = INLAY_UI_CANVAS_CIRCLE; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-text") || inlay_ui_str_eq(chars, len, "canvasText")) {
        *out = INLAY_UI_CANVAS_TEXT; return true;
    }
    if (inlay_ui_str_eq(chars, len, "canvas-icon") || inlay_ui_str_eq(chars, len, "canvasIcon")) {
        *out = INLAY_UI_CANVAS_ICON; return true;
    }
    if (inlay_ui_str_eq(chars, len, "safeArea")) { *out = INLAY_UI_SAFE_AREA; return true; }
    if (inlay_ui_str_eq(chars, len, "pullToRefresh")) { *out = INLAY_UI_PULL_TO_REFRESH; return true; }
    if (inlay_ui_str_eq(chars, len, "bottomTabBar")) { *out = INLAY_UI_BOTTOM_TAB_BAR; return true; }
    if (inlay_ui_str_eq(chars, len, "navigationStack")) { *out = INLAY_UI_NAVIGATION_STACK; return true; }
    if (inlay_ui_str_eq(chars, len, "swipeable")) { *out = INLAY_UI_SWIPEABLE; return true; }
    if (inlay_ui_str_eq(chars, len, "selection-group") || inlay_ui_str_eq(chars, len, "selection_group") ||
        inlay_ui_str_eq(chars, len, "selectionGroup") || inlay_ui_str_eq(chars, len, "SelectionGroup") ||
        inlay_ui_str_eq(chars, len, "selectiongroup")) {
        *out = INLAY_UI_SELECTION_GROUP;
        *out_default_col = true;
        return true;
    }
    return false;
}

uint32_t build_node(InlaySurface* s, JSValueConst value, uint32_t depth, uint32_t sibling_slot, uint32_t parent_path);

// Recursively flatten nested child arrays / JSX fragments to arbitrary depth while
// preserving sibling slot IDs for top-level conditional children.
void append_children(InlaySurface* s, uint32_t parent_index, JSValueConst arr,
                     uint32_t depth, uint32_t base_slot, uint32_t parent_path, bool nested, uint32_t* io_previous) {
    if (depth > 64u) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return;
    }
    const JSValue len_v = JS_GetProperty(s->js, arr, ext(s)->atoms.length);
    uint32_t count = 0u;
    JS_ToUint32(s->js, &count, len_v);
    JS_FreeValue(s->js, len_v);
    if (count > s->desc.max_nodes) {
        JS_ThrowInternalError(s->js, "Too many UI children");
        return;
    }
    for (uint32_t i = 0u; i < count && !JS_HasException(s->js); ++i) {
        if ((i & 63u) == 0u && interrupt(s->js, s)) {
            JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
            return;
        }
        const JSValue child = JS_GetPropertyUint32(s->js, arr, i);
        const uint32_t slot = nested ? etch_id_index(base_slot ^ 0x517cc1b7u, i) : i;
        if (JS_IsNull(child) || JS_IsUndefined(child) || JS_IsBool(child)) {
            JS_FreeValue(s->js, child);
            continue;
        }
        if (JS_IsArray(child)) {
            append_children(s, parent_index, child, depth + 1u, slot, parent_path, true, io_previous);
            JS_FreeValue(s->js, child);
            continue;
        }
        const uint32_t at = build_node(s, child, depth + 1u, slot, parent_path);
        JS_FreeValue(s->js, child);
        if (at != INLAY_UI_NONE) {
            if (*io_previous == INLAY_UI_NONE) s->tree.nodes[parent_index].first_child = at;
            else s->tree.nodes[*io_previous].next_sibling = at;
            *io_previous = at;
        }
    }
}

// Detect whether a children array contains any VNode object (so <Text> / <Span> / <Link>
// switches from zero-overhead single-string fast path to rich inline child spans).
bool children_have_vnode_element(JSContext* js, JSValueConst arr, uint32_t depth) {
    if (depth > 16u || !JS_IsArray(arr)) return false;
    const JSValue len_v = JS_GetPropertyStr(js, arr, "length");
    uint32_t count = 0u;
    JS_ToUint32(js, &count, len_v);
    JS_FreeValue(js, len_v);
    if (count > 2048u) count = 2048u;
    for (uint32_t i = 0u; i < count; ++i) {
        const JSValue child = JS_GetPropertyUint32(js, arr, i);
        bool found = false;
        if (JS_IsArray(child)) {
            found = children_have_vnode_element(js, child, depth + 1u);
        } else if (JS_IsObject(child) && !JS_IsNull(child)) {
            found = true;
        }
        JS_FreeValue(js, child);
        if (found) return true;
    }
    return false;
}

// Concatenate plain text children for leaf text-carrying elements (e.g. <Text>Count: {n}</Text>)
// so interpolated JSX expressions don't truncate after the first child.
void collect_leaf_children_text(InlaySurface* s, JSValueConst arr, uint32_t depth, uint32_t* io_bytes) {
    if (depth > 64u || JS_HasException(s->js)) return;
    const JSValue len_v = JS_GetProperty(s->js, arr, ext(s)->atoms.length);
    uint32_t count = 0u;
    JS_ToUint32(s->js, &count, len_v);
    JS_FreeValue(s->js, len_v);
    if (count > s->desc.max_nodes) {
        JS_ThrowInternalError(s->js, "Too many UI children");
        return;
    }
    for (uint32_t i = 0u; i < count && !JS_HasException(s->js); ++i) {
        if ((i & 63u) == 0u && interrupt(s->js, s)) {
            JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
            return;
        }
        const JSValue child = JS_GetPropertyUint32(s->js, arr, i);
        if (JS_IsNull(child) || JS_IsUndefined(child) || JS_IsBool(child)) {
            JS_FreeValue(s->js, child);
            continue;
        }
        if (JS_IsArray(child)) {
            collect_leaf_children_text(s, child, depth + 1u, io_bytes);
            JS_FreeValue(s->js, child);
            continue;
        }
        if (!JS_IsObject(child)) {
            const TextSlice sl = inlay_ui_copy_text_slice(s, child);
            *io_bytes += sl.len;
        } else {
            const JSValue props = JS_GetPropertyStr(s->js, child, "props");
            if (JS_IsObject(props) && !JS_IsNull(props)) {
                const TextSlice sl = inlay_ui_string_slice_prop(s, props, "text");
                *io_bytes += sl.len;
            }
            JS_FreeValue(s->js, props);
        }
        JS_FreeValue(s->js, child);
    }
}

// Coalesce adjacent unstyled INLAY_UI_TEXT children on BUTTON / BADGE (e.g. <Button>Save {n}</Button>)
// so JSX interpolation renders as one clean label without artificial flex gap between fragments.
void coalesce_inline_text_children(InlaySurface* s, uint32_t parent_index) {
    uint32_t cur = s->tree.nodes[parent_index].first_child;
    while (cur != INLAY_UI_NONE && !JS_HasException(s->js)) {
        const auto is_plain_text = [&](uint32_t idx) noexcept {
            const auto& nd = s->tree.nodes[idx];
            const auto& st = s->tree.styles[idx];
            return nd.kind == INLAY_UI_TEXT && nd.first_child == INLAY_UI_NONE &&
                   st.cold_idx == INLAY_UI_NONE && !st.color.set &&
                   (st.flags & (NfHasSize | NfHasFontId | NfHasOpacity)) == 0u &&
                   get_core_extra(s, idx) == nullptr;
        };
        const uint32_t next = s->tree.nodes[cur].next_sibling;
        if (next != INLAY_UI_NONE && is_plain_text(cur) && is_plain_text(next)) {
            // Measure total run length
            uint32_t total = 0u;
            uint32_t end_node = cur;
            while (end_node != INLAY_UI_NONE && is_plain_text(end_node)) {
                total += s->tree.nodes[end_node].text.length;
                end_node = s->tree.nodes[end_node].next_sibling;
            }
            if (total > 0u && ensure_text_space(s, total)) {
                const uint32_t off = s->tree.text_used;
                uint32_t pos = off;
                for (uint32_t k = cur; k != end_node; k = s->tree.nodes[k].next_sibling) {
                    const EtchStr t = s->tree.nodes[k].text;
                    if (t.length > 0u && t.chars) {
                        std::memcpy(s->tree.text + pos, t.chars, t.length);
                        pos += t.length;
                    }
                }
                s->tree.text_used = pos;
                s->tree.nodes[cur].text = {s->tree.text + off, total, false};
                s->tree.nodes[cur].next_sibling = end_node;
            }
            cur = end_node;
        } else {
            cur = next;
        }
    }
}

uint8_t responsive_width_bucket(float w) noexcept {
    if (w >= 1280.f) return 7u;
    if (w >= 1024.f) return 6u;
    if (w >= 840.f)  return 5u;
    if (w >= 768.f)  return 4u;
    if (w >= 560.f)  return 3u;
    if (w >= 480.f)  return 2u;
    if (w >= 360.f)  return 1u;
    return 0u;
}

uint8_t current_bp_bucket(const InlaySurface* s) noexcept {
    const uint8_t vp = responsive_width_bucket(s->last_view_width_px);
    const float cw = s->current_container_width_px > 0.f ? s->current_container_width_px : s->last_view_width_px;
    const uint8_t ct = responsive_width_bucket(cw);
    return static_cast<uint8_t>((vp & 7u) | ((ct & 7u) << 3));
}

inline size_t memo_align8(size_t v) noexcept {
    return (v + 7u) & ~size_t(7u);
}

inline bool memo_slice_in_range(TextSlice sl, uint32_t text_start, uint32_t text_end) noexcept {
    return sl.len == 0u || (sl.off >= text_start && sl.off <= text_end && sl.len <= text_end - sl.off);
}

inline TextSlice memo_rel_slice(TextSlice sl, uint32_t text_start) noexcept {
    return sl.len ? TextSlice{sl.off - text_start, sl.len} : TextSlice{};
}

inline TextSlice memo_abs_slice(TextSlice sl, uint32_t base_text) noexcept {
    return sl.len ? TextSlice{sl.off + base_text, sl.len} : TextSlice{};
}

struct MemoBlobOffsets {
    size_t nodes;
    size_t node_texts;
    size_t styles;
    size_t extra_idx;
    size_t colds;
    size_t extras;
    size_t text;
    size_t total;
};

MemoBlobOffsets compute_memo_blob_offsets(uint32_t node_count, uint32_t cold_count,
                                          uint32_t extra_count, uint32_t text_len) noexcept {
    MemoBlobOffsets o = {};
    o.nodes = 0u;
    o.node_texts = memo_align8(o.nodes + size_t(node_count) * sizeof(InlayUiNode));
    o.styles = memo_align8(o.node_texts + size_t(node_count) * sizeof(TextSlice));
    o.extra_idx = memo_align8(o.styles + size_t(node_count) * sizeof(NodeStyle));
    o.colds = memo_align8(o.extra_idx + size_t(node_count) * sizeof(uint32_t));
    o.extras = memo_align8(o.colds + size_t(cold_count) * sizeof(ColdVisualStyle));
    o.text = memo_align8(o.extras + size_t(extra_count) * sizeof(CoreNodeExtra));
    o.total = o.text + size_t(text_len);
    return o;
}

uint32_t splice_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev, uint32_t sibling_slot) {
    auto* e = ext(s);
    const uint8_t bp = current_bp_bucket(s);
    MemoNativeEntry* hit = nullptr;
    if (e->memo_cache) {
        for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
            auto& ent = e->memo_cache[i];
            if (ent.blob && ent.memo_key == memo_key && ent.memo_rev == memo_rev &&
                ent.bp_bucket == bp && ent.dir_is_rtl == static_cast<uint8_t>(ext(s)->build_is_rtl)) {
                hit = &ent;
                break;
            }
        }
    }
    if (!hit || hit->node_count == 0u) return INLAY_UI_NONE;

    if (!ensure_node_capacity_for(s, hit->node_count)) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return INLAY_UI_NONE;
    }
    if (hit->text_len > 0u && !ensure_text_space(s, hit->text_len)) {
        return INLAY_UI_NONE;
    }

    uint32_t base_cold = 0u;
    if (hit->cold_count > 0u) {
        base_cold = inlay_ui_alloc_pool(s, s->tree.cold_visuals, s->tree.cold_visual_count,
                                        s->tree.cold_visual_cap, hit->cold_count, s->desc.max_nodes);
        if (base_cold == INLAY_UI_NONE) return INLAY_UI_NONE;
    }
    uint32_t base_extra = 0u;
    if (hit->extra_count > 0u) {
        base_extra = inlay_ui_alloc_pool(s, s->tree.core_extras, s->tree.core_extra_count,
                                         s->tree.core_extra_cap, hit->extra_count, s->desc.max_nodes);
        if (base_extra == INLAY_UI_NONE) {
            s->tree.cold_visual_count -= hit->cold_count;
            return INLAY_UI_NONE;
        }
    }

    const MemoBlobOffsets o = compute_memo_blob_offsets(hit->node_count, hit->cold_count,
                                                        hit->extra_count, hit->text_len);
    const uint8_t* blob = hit->blob;
    const auto* src_nodes = reinterpret_cast<const InlayUiNode*>(blob + o.nodes);
    const auto* src_ntext = reinterpret_cast<const TextSlice*>(blob + o.node_texts);
    const auto* src_styles = reinterpret_cast<const NodeStyle*>(blob + o.styles);
    const auto* src_xidx = reinterpret_cast<const uint32_t*>(blob + o.extra_idx);
    const auto* src_colds = reinterpret_cast<const ColdVisualStyle*>(blob + o.colds);
    const auto* src_extras = reinterpret_cast<const CoreNodeExtra*>(blob + o.extras);
    const char* src_text = reinterpret_cast<const char*>(blob + o.text);

    const uint32_t base_node = s->tree.node_count;
    const uint32_t base_text = s->tree.text_used;
    if (hit->text_len > 0u) {
        std::memcpy(s->tree.text + base_text, src_text, hit->text_len);
        s->tree.text_used += hit->text_len;
    }

    for (uint32_t i = 0u; i < hit->cold_count; ++i) {
        ColdVisualStyle c = src_colds[i];
        c.placeholder = memo_abs_slice(c.placeholder, base_text);
        c.src = memo_abs_slice(c.src, base_text);
        c.on_hover_action = memo_abs_slice(c.on_hover_action, base_text);
        c.on_focus_action = memo_abs_slice(c.on_focus_action, base_text);
        c.icon_name = memo_abs_slice(c.icon_name, base_text);
        c.trailing_icon_name = memo_abs_slice(c.trailing_icon_name, base_text);
        c.svg_path = memo_abs_slice(c.svg_path, base_text);
        c.value_str = memo_abs_slice(c.value_str, base_text);
        c.label_str = memo_abs_slice(c.label_str, base_text);
        s->tree.cold_visuals[base_cold + i] = c;
    }

    for (uint32_t i = 0u; i < hit->extra_count; ++i) {
        CoreNodeExtra cx = src_extras[i];
        cx.dbl_action = memo_abs_slice(cx.dbl_action, base_text);
        cx.rclick_action = memo_abs_slice(cx.rclick_action, base_text);
        cx.password_text = memo_abs_slice(cx.password_text, base_text);
        cx.submit_action = memo_abs_slice(cx.submit_action, base_text);
        cx.field_name = memo_abs_slice(cx.field_name, base_text);
        cx.field_error = memo_abs_slice(cx.field_error, base_text);
        cx.field_pattern = memo_abs_slice(cx.field_pattern, base_text);
        cx.default_val_str = memo_abs_slice(cx.default_val_str, base_text);
        cx.slot_props_json = memo_abs_slice(cx.slot_props_json, base_text);
        cx.a11y_label = memo_abs_slice(cx.a11y_label, base_text);
        cx.a11y_description = memo_abs_slice(cx.a11y_description, base_text);
        s->tree.core_extras[base_extra + i] = cx;
    }

    for (uint32_t i = 0u; i < hit->node_count; ++i) {
        InlayUiNode nd = src_nodes[i];
        if (nd.first_child != INLAY_UI_NONE) nd.first_child += base_node;
        if (nd.next_sibling != INLAY_UI_NONE) nd.next_sibling += base_node;
        const TextSlice nt = src_ntext[i];
        nd.text = nt.len ? EtchStr{s->tree.text + base_text + nt.off, nt.len, false} : EtchStr{};
        s->tree.nodes[base_node + i] = nd;

        NodeStyle st = src_styles[i];
        if (st.cold_idx != INLAY_UI_NONE) st.cold_idx += base_cold;
        st.action = memo_abs_slice(st.action, base_text);
        s->tree.styles[base_node + i] = st;

        const uint32_t xi = src_xidx[i];
        s->tree.node_extra_idx[base_node + i] = (xi != INLAY_UI_NONE) ? (xi + base_extra) : INLAY_UI_NONE;
    }

    s->tree.nodes[base_node].next_sibling = INLAY_UI_NONE;
    if (!hit->root_explicit_id) {
        s->tree.nodes[base_node].id = hash_slot_id(sibling_slot, s->tree.nodes[base_node].kind);
    }
    s->tree.node_count += hit->node_count;
    if (hit->has_responsive) inlay_ui_note_responsive_cls(s);
    if (hit->uses_dir_cls) inlay_ui_note_dir_cls(s);
    hit->last_used = ++e->memo_cache_clock;
    s->memo_reused_nodes += hit->node_count;
    return base_node;
}

void store_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev,
                       uint32_t node_start, uint32_t cold_start, uint32_t extra_start,
                       uint32_t text_start, uint32_t handler_start, uint32_t shadow_start,
                       uint32_t grad_start, uint32_t item_start, uint32_t grid_track_start,
                       uint32_t resp_hits_start, uint32_t dir_hits_start, bool root_explicit_id) noexcept {
    if (JS_HasException(s->js)) return;
    auto* e = ext(s);
    if (s->tree.node_count <= node_start) return;
    const uint32_t node_count = s->tree.node_count - node_start;
    const uint32_t cold_count = s->tree.cold_visual_count - cold_start;
    const uint32_t extra_count = s->tree.core_extra_count - extra_start;
    const uint32_t text_len = s->tree.text_used - text_start;
    if (node_count > kMaxMemoSubtreeNodes || text_len > kMaxMemoSubtreeText) return;
    if (s->tree.handler_count != handler_start || s->tree.shadow_pool_count != shadow_start ||
        s->tree.gradient_pool_count != grad_start || s->tree.item_pool_count != item_start ||
        s->tree.grid_track_count != grid_track_start) {
        return;
    }

    const uint32_t text_end = s->tree.text_used;
    const char* text_lo = s->tree.text ? (s->tree.text + text_start) : nullptr;
    const char* text_hi = s->tree.text ? (s->tree.text + text_end) : nullptr;
    for (uint32_t i = 0u; i < node_count; ++i) {
        const uint32_t ni = node_start + i;
        const auto& nd = s->tree.nodes[ni];
        const auto& st = s->tree.styles[ni];
        if (inlay_ui_is_ext_widget(nd.kind) || nd.kind == INLAY_UI_FORM) return;
        if (st.boundary_slot != 0u) return;
        if ((st.flags2 & kNf2Container) != 0u) return;
        if (st.ext_idx != INLAY_UI_NONE || st.handler != INLAY_UI_NONE) return;
        if (st.cold_idx != INLAY_UI_NONE && st.cold_idx < s->tree.cold_visual_count) {
            const auto& c = s->tree.cold_visuals[st.cold_idx];
            if (c.dnd_idx != INLAY_UI_NONE || c.on_key_handler != INLAY_UI_NONE || c.on_key_action.len > 0u ||
                c.on_text_handler != INLAY_UI_NONE || c.on_text_action.len > 0u) return;
        }
        if (nd.first_child != INLAY_UI_NONE && (nd.first_child < node_start || nd.first_child >= s->tree.node_count)) return;
        if (i > 0u && nd.next_sibling != INLAY_UI_NONE &&
            (nd.next_sibling < node_start || nd.next_sibling >= s->tree.node_count)) return;
        if (nd.text.length > 0u) {
            if (!text_lo || !nd.text.chars || nd.text.chars < text_lo ||
                size_t(text_hi - nd.text.chars) < nd.text.length) return;
        }
        if (!memo_slice_in_range(st.action, text_start, text_end)) return;
        if (st.cold_idx != INLAY_UI_NONE) {
            if (st.cold_idx < cold_start || st.cold_idx >= s->tree.cold_visual_count) return;
            const auto& c = s->tree.cold_visuals[st.cold_idx];
            if (c.on_hover_handler != INLAY_UI_NONE || c.on_focus_handler != INLAY_UI_NONE) return;
            if (c.shadow_count > 0u || c.gradient_idx != INLAY_UI_NONE ||
                c.grid_col_track_cnt > 0u || c.grid_row_track_cnt > 0u) return;
            if (!memo_slice_in_range(c.placeholder, text_start, text_end) ||
                !memo_slice_in_range(c.src, text_start, text_end) ||
                !memo_slice_in_range(c.on_hover_action, text_start, text_end) ||
                !memo_slice_in_range(c.on_focus_action, text_start, text_end) ||
                !memo_slice_in_range(c.icon_name, text_start, text_end) ||
                !memo_slice_in_range(c.trailing_icon_name, text_start, text_end) ||
                !memo_slice_in_range(c.svg_path, text_start, text_end) ||
                !memo_slice_in_range(c.value_str, text_start, text_end) ||
                !memo_slice_in_range(c.label_str, text_start, text_end)) {
                return;
            }
        }
        const uint32_t xi = s->tree.node_extra_idx[ni];
        if (xi != INLAY_UI_NONE) {
            if (xi < extra_start || xi >= s->tree.core_extra_count) return;
            const auto& cx = s->tree.core_extras[xi];
            if (cx.dbl_handler != INLAY_UI_NONE || cx.rclick_handler != INLAY_UI_NONE ||
                cx.submit_handler != INLAY_UI_NONE || cx.invalid_handler != INLAY_UI_NONE ||
                cx.long_press_handler != INLAY_UI_NONE || cx.long_press_action.len > 0u ||
                cx.tab_badge.len > 0u || cx.navigation_actions != INLAY_UI_NONE) {
                return;
            }
            if (!memo_slice_in_range(cx.dbl_action, text_start, text_end) ||
                !memo_slice_in_range(cx.rclick_action, text_start, text_end) ||
                !memo_slice_in_range(cx.password_text, text_start, text_end) ||
                !memo_slice_in_range(cx.submit_action, text_start, text_end) ||
                !memo_slice_in_range(cx.field_name, text_start, text_end) ||
                !memo_slice_in_range(cx.field_error, text_start, text_end) ||
                !memo_slice_in_range(cx.field_pattern, text_start, text_end) ||
                !memo_slice_in_range(cx.default_val_str, text_start, text_end) ||
                !memo_slice_in_range(cx.slot_props_json, text_start, text_end) ||
                !memo_slice_in_range(cx.a11y_label, text_start, text_end) ||
                !memo_slice_in_range(cx.a11y_description, text_start, text_end)) {
                return;
            }
        }
    }

    const MemoBlobOffsets o = compute_memo_blob_offsets(node_count, cold_count, extra_count, text_len);
    if (o.total > kMaxMemoCacheTotalBytes) return;
    auto* blob = static_cast<uint8_t*>(SDL_malloc(o.total));
    if (!blob) return;

    auto* dst_nodes = reinterpret_cast<InlayUiNode*>(blob + o.nodes);
    auto* dst_ntext = reinterpret_cast<TextSlice*>(blob + o.node_texts);
    auto* dst_styles = reinterpret_cast<NodeStyle*>(blob + o.styles);
    auto* dst_xidx = reinterpret_cast<uint32_t*>(blob + o.extra_idx);
    auto* dst_colds = reinterpret_cast<ColdVisualStyle*>(blob + o.colds);
    auto* dst_extras = reinterpret_cast<CoreNodeExtra*>(blob + o.extras);
    char* dst_text = reinterpret_cast<char*>(blob + o.text);

    if (text_len > 0u) {
        std::memcpy(dst_text, s->tree.text + text_start, text_len);
    }
    for (uint32_t i = 0u; i < cold_count; ++i) {
        ColdVisualStyle c = s->tree.cold_visuals[cold_start + i];
        c.placeholder = memo_rel_slice(c.placeholder, text_start);
        c.src = memo_rel_slice(c.src, text_start);
        c.on_hover_action = memo_rel_slice(c.on_hover_action, text_start);
        c.on_focus_action = memo_rel_slice(c.on_focus_action, text_start);
        c.icon_name = memo_rel_slice(c.icon_name, text_start);
        c.trailing_icon_name = memo_rel_slice(c.trailing_icon_name, text_start);
        c.svg_path = memo_rel_slice(c.svg_path, text_start);
        c.value_str = memo_rel_slice(c.value_str, text_start);
        c.label_str = memo_rel_slice(c.label_str, text_start);
        dst_colds[i] = c;
    }
    for (uint32_t i = 0u; i < extra_count; ++i) {
        CoreNodeExtra cx = s->tree.core_extras[extra_start + i];
        cx.dbl_action = memo_rel_slice(cx.dbl_action, text_start);
        cx.rclick_action = memo_rel_slice(cx.rclick_action, text_start);
        cx.password_text = memo_rel_slice(cx.password_text, text_start);
        cx.submit_action = memo_rel_slice(cx.submit_action, text_start);
        cx.field_name = memo_rel_slice(cx.field_name, text_start);
        cx.field_error = memo_rel_slice(cx.field_error, text_start);
        cx.field_pattern = memo_rel_slice(cx.field_pattern, text_start);
        cx.default_val_str = memo_rel_slice(cx.default_val_str, text_start);
        cx.slot_props_json = memo_rel_slice(cx.slot_props_json, text_start);
        cx.a11y_label = memo_rel_slice(cx.a11y_label, text_start);
        cx.a11y_description = memo_rel_slice(cx.a11y_description, text_start);
        dst_extras[i] = cx;
    }
    for (uint32_t i = 0u; i < node_count; ++i) {
        const uint32_t ni = node_start + i;
        InlayUiNode nd = s->tree.nodes[ni];
        if (nd.first_child != INLAY_UI_NONE) nd.first_child -= node_start;
        if (i == 0u) nd.next_sibling = INLAY_UI_NONE;
        else if (nd.next_sibling != INLAY_UI_NONE) nd.next_sibling -= node_start;
        dst_ntext[i] = nd.text.length > 0u
            ? TextSlice{static_cast<uint32_t>(nd.text.chars - text_lo), nd.text.length}
            : TextSlice{};
        nd.text = {};
        dst_nodes[i] = nd;

        NodeStyle st = s->tree.styles[ni];
        if (st.cold_idx != INLAY_UI_NONE) st.cold_idx -= cold_start;
        st.action = memo_rel_slice(st.action, text_start);
        st.boundary_slot = 0u;
        dst_styles[i] = st;

        const uint32_t xi = s->tree.node_extra_idx[ni];
        dst_xidx[i] = (xi != INLAY_UI_NONE) ? (xi - extra_start) : INLAY_UI_NONE;
    }

    // Reuse slot with matching memo_key, or empty slot, growing geometrically up to kMemoCacheHardCap
    // while enforcing kMaxMemoCacheTotalBytes (8 MiB) via LRU eviction.
    if (!e->memo_cache) {
        if (!inlay_grow_pod(e->memo_cache, e->memo_cache_cap, kMemoCacheInitCap,
                            kMemoCacheInitCap, kMemoCacheHardCap)) {
            SDL_free(blob);
            return;
        }
        std::memset(e->memo_cache, 0, size_t(e->memo_cache_cap) * sizeof(MemoNativeEntry));
    }
    MemoNativeEntry* slot = nullptr;
    for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
        if (e->memo_cache[i].blob && e->memo_cache[i].memo_key == memo_key) {
            slot = &e->memo_cache[i];
            e->memo_cache_bytes -= slot->blob_bytes;
            SDL_free(slot->blob);
            *slot = {};
            break;
        }
        if (!e->memo_cache[i].blob && !slot) {
            slot = &e->memo_cache[i];
        }
    }
    while (e->memo_cache_bytes + o.total > kMaxMemoCacheTotalBytes) {
        uint32_t lru = e->memo_cache_cap;
        for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
            if (!e->memo_cache[i].blob) continue;
            if (lru == e->memo_cache_cap || e->memo_cache[i].last_used < e->memo_cache[lru].last_used) {
                lru = i;
            }
        }
        if (lru == e->memo_cache_cap) break;
        e->memo_cache_bytes -= e->memo_cache[lru].blob_bytes;
        SDL_free(e->memo_cache[lru].blob);
        e->memo_cache[lru] = {};
        if (!slot) slot = &e->memo_cache[lru];
    }
    if (!slot) {
        if (e->memo_cache_cap < kMemoCacheHardCap) {
            const uint32_t old_cap = e->memo_cache_cap;
            if (inlay_grow_pod(e->memo_cache, e->memo_cache_cap, old_cap + 1u,
                               kMemoCacheInitCap, kMemoCacheHardCap)) {
                std::memset(e->memo_cache + old_cap, 0,
                            size_t(e->memo_cache_cap - old_cap) * sizeof(MemoNativeEntry));
                slot = &e->memo_cache[old_cap];
            }
        }
        if (!slot) {
            uint32_t victim = 0u;
            for (uint32_t i = 1u; i < e->memo_cache_cap; ++i) {
                if (e->memo_cache[i].last_used < e->memo_cache[victim].last_used) {
                    victim = i;
                }
            }
            slot = &e->memo_cache[victim];
            e->memo_cache_bytes -= slot->blob_bytes;
            SDL_free(slot->blob);
            *slot = {};
        }
    }
    *slot = {
        memo_key,
        memo_rev,
        ++e->memo_cache_clock,
        node_count,
        cold_count,
        extra_count,
        text_len,
        current_bp_bucket(s),
        root_explicit_id,
        s->tree.responsive_cls_hits > resp_hits_start,
        s->tree.dir_cls_hits > dir_hits_start,
        static_cast<uint8_t>(ext(s)->build_is_rtl),
        blob,
        o.total
    };
    e->memo_cache_bytes += o.total;
}

inline uint8_t container_width_bucket(float w) noexcept {
    if (w >= 840.0f) return 3u;
    if (w >= 560.0f) return 2u;
    if (w >= 360.0f) return 1u;
    return 0u;
}

ContainerWidthEntry* find_container_width(InlaySurface* s, uint32_t node_id) noexcept {
    auto* e = ext(s);
    for (uint32_t i = 0u; i < e->container_width_count; ++i) {
        if (e->container_widths[i].node_id == node_id) {
            return &e->container_widths[i];
        }
    }
    return nullptr;
}

ContainerWidthEntry* find_or_add_container_width(InlaySurface* s, uint32_t node_id) noexcept {
    if (auto* existing = find_container_width(s, node_id)) return existing;
    auto* e = ext(s);
    ContainerWidthEntry* slot = nullptr;
    if (e->container_width_count < kContainerWidthHardCap &&
        inlay_grow_pod(e->container_widths, e->container_width_cap, e->container_width_count + 1u,
                       kContainerWidthInitCap, kContainerWidthHardCap)) {
        slot = &e->container_widths[e->container_width_count++];
    } else if (e->container_width_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < e->container_width_count; ++i) {
            if (e->container_widths[i].last_used_frame < e->container_widths[victim].last_used_frame) {
                victim = i;
            }
        }
        slot = &e->container_widths[victim];
    } else {
        return nullptr;
    }
    *slot = {};
    slot->node_id = node_id;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

void observe_container_width(InlaySurface* s, uint32_t path_id, float width_px) noexcept {
    ContainerWidthEntry* ent = find_or_add_container_width(s, path_id);
    if (!ent) return;
    ent->last_used_frame = s->frame_counter;
    if (width_px <= 1.0f) {
        if (!ent->measured && !ent->requested_measure) {
            ent->requested_measure = true;
            etch_request_redraw(s->etch);
        }
        return;
    }
    const uint8_t new_b = container_width_bucket(width_px);
    if (new_b == ent->built_bucket) {
        ent->width_px = width_px;
        ent->bucket = new_b;
        ent->measured = true;
        return;
    }
    if (ent->measured && ent->last_rebuild_frame > 0u &&
        s->frame_counter >= ent->last_rebuild_frame &&
        (s->frame_counter - ent->last_rebuild_frame) <= 2u &&
        std::fabs(s->last_view_width_px - ent->last_rebuild_view_w) <= 0.5f &&
        new_b == ent->prev_bucket) {
        ent->width_px = width_px;
        ent->bucket = new_b;
        return;
    }
    ent->prev_bucket = ent->built_bucket;
    ent->width_px = width_px;
    ent->last_rebuild_view_w = s->last_view_width_px;
    ent->bucket = new_b;
    ent->measured = true;
    ent->last_rebuild_frame = s->frame_counter;
    ext(s)->needs_container_rebuild = true;
}

uint32_t build_node(InlaySurface* s, JSValueConst value, uint32_t depth, uint32_t sibling_slot, uint32_t parent_path) {
    if ((s->tree.node_count & 63u) == 0u && interrupt(s->js, s)) {
        JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
        return INLAY_UI_NONE;
    }
    if (JS_IsNull(value) || JS_IsUndefined(value) || JS_IsBool(value)) return INLAY_UI_NONE;
    if (depth > 64u) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return INLAY_UI_NONE;
    }
    const auto* stg = ext(s);
    const HotJsAtoms& atoms = stg->atoms;

    uint32_t vn_idx = INLAY_UI_NONE;
    if (stg->vnode_class_id != 0u) {
        const uintptr_t vh = reinterpret_cast<uintptr_t>(JS_GetOpaque(value, stg->vnode_class_id));
        if (vh != 0u) {
            auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
            if (pool && vh <= pool->count) {
                vn_idx = static_cast<uint32_t>(vh - 1u);
                const NativeVNode& vn = pool->items[vn_idx];
                if (!stg->memo_used && !stg->eb_used &&
                    (vn.flags & NvnValidKind) != 0u && vn.kind == INLAY_UI_TEXT &&
                    JS_IsUndefined(vn.props) &&
                    (JS_IsString(vn.children) || JS_IsUndefined(vn.children))) {
                    if (s->tree.node_count == s->desc.max_nodes || !ensure_node_capacity(s)) {
                        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
                        return INLAY_UI_NONE;
                    }
                    const uint32_t idx = s->tree.node_count++;
                    uint32_t nid = 0u;
                    if ((vn.flags & NvnHasKey) == 0u ||
                        !hash_js_val_id(s, vn.key, 0x811c9dc5u ^ 0x6b65793au, &nid)) {
                        nid = hash_slot_id(sibling_slot, INLAY_UI_TEXT);
                    }
                    const EtchStr txt = JS_IsString(vn.children) ? inlay_ui_copy_text(s, vn.children) : EtchStr{};
                    s->tree.nodes[idx] = {INLAY_UI_TEXT, nid, INLAY_UI_NONE, INLAY_UI_NONE, txt};
                    inlay_ui_init_node_style(s->tree.styles[idx]);
                    s->tree.node_extra_idx[idx] = INLAY_UI_NONE;
                    return idx;
                }
            }
        }
    }

    uint32_t memo_key = 0u;
    uint32_t memo_rev = 0u;
    bool has_memo = false;
    if (stg->memo_used && JS_IsObject(value) && !JS_IsArray(value)) {
        if (stg->atom_memo_key != JS_ATOM_NULL && stg->atom_memo_rev != JS_ATOM_NULL) {
            const JSValue mk = JS_GetProperty(s->js, value, stg->atom_memo_key);
            if (JS_IsNumber(mk)) {
                const JSValue mr = JS_GetProperty(s->js, value, stg->atom_memo_rev);
                if (JS_IsNumber(mr) &&
                    JS_ToUint32(s->js, &memo_key, mk) == 0 &&
                    JS_ToUint32(s->js, &memo_rev, mr) == 0 &&
                    memo_key > 0u && memo_rev > 0u) {
                    has_memo = true;
                }
                JS_FreeValue(s->js, mr);
            }
            JS_FreeValue(s->js, mk);
        }
        if (has_memo) {
            const uint32_t spliced = splice_memo_native(s, memo_key, memo_rev, sibling_slot);
            if (spliced != INLAY_UI_NONE) return spliced;
            if (JS_HasException(s->js)) return INLAY_UI_NONE;
        }
    }

    if (s->tree.node_count == s->desc.max_nodes || !ensure_node_capacity(s)) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return INLAY_UI_NONE;
    }

    const uint32_t memo_cold_start = s->tree.cold_visual_count;
    const uint32_t memo_extra_start = s->tree.core_extra_count;
    const uint32_t memo_text_start = s->tree.text_used;
    const uint32_t memo_handler_start = s->tree.handler_count;
    const uint32_t memo_shadow_start = s->tree.shadow_pool_count;
    const uint32_t memo_grad_start = s->tree.gradient_pool_count;
    const uint32_t memo_item_start = s->tree.item_pool_count;
    const uint32_t memo_grid_track_start = s->tree.grid_track_count;
    const uint32_t memo_resp_start = s->tree.responsive_cls_hits;
    const uint32_t memo_dir_start = s->tree.dir_cls_hits;

    // Handle top-level Fragment / Array transparently by wrapping in a fit/grow column box.
    if (JS_IsArray(value)) {
        const uint32_t idx = s->tree.node_count++;
        const uint32_t nid = hash_slot_id(sibling_slot, INLAY_UI_BOX);
        s->tree.nodes[idx] = {INLAY_UI_BOX, nid, INLAY_UI_NONE, INLAY_UI_NONE, {}};
        inlay_ui_init_node_style(s->tree.styles[idx]);
        s->tree.styles[idx].flags |= NfColumn;
        s->tree.node_extra_idx[idx] = INLAY_UI_NONE;
        const uint32_t path_id = etch_id_index(parent_path, nid);
        uint32_t prev = INLAY_UI_NONE;
        append_children(s, idx, value, depth, sibling_slot, path_id, false, &prev);
        return idx;
    }

    const uint32_t index = s->tree.node_count++;
    s->tree.nodes[index] = {INLAY_UI_TEXT, hash_slot_id(sibling_slot, INLAY_UI_TEXT), INLAY_UI_NONE, INLAY_UI_NONE, {}};
    inlay_ui_init_node_style(s->tree.styles[index]);
    s->tree.node_extra_idx[index] = INLAY_UI_NONE;
    if (!JS_IsObject(value)) {
        s->tree.nodes[index].text = inlay_ui_copy_text(s, value);
        return index;
    }

    InlayUiKind kind = INLAY_UI_TEXT;
    bool default_col_hint = false;
    uint32_t inline_cf2_hint = 0u;
    bool valid_tag = false;
    JSValue props = JS_UNDEFINED;
    bool props_owned = false;
    bool props_empty = false;
    bool vn_has_key = false;
    JSValue vn_key = JS_UNDEFINED;
    if (vn_idx != INLAY_UI_NONE) {
        auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
        const NativeVNode& vn = pool->items[vn_idx];
        if ((vn.flags & NvnValidKind) != 0u) {
            kind = vn.kind;
            default_col_hint = (vn.flags & NvnDefaultCol) != 0u;
            inline_cf2_hint = vn.inline_cf2;
            valid_tag = true;
        } else if (JS_IsString(vn.tag)) {
            size_t tlen = 0u;
            const char* tchars = JS_ToCStringLen(s->js, &tlen, vn.tag);
            if (tchars) {
                valid_tag = parse_tag_kind(tchars, tlen, &kind, &default_col_hint, &inline_cf2_hint);
                JS_FreeCString(s->js, tchars);
            }
        }
        props = vn.props;
        props_empty = JS_IsUndefined(props);
        vn_has_key = (vn.flags & NvnHasKey) != 0u;
        vn_key = vn.key;
    } else {
        const JSValue tag_v = JS_GetProperty(s->js, value, atoms.tag);
        if (JS_IsString(tag_v)) {
            size_t tlen = 0u;
            const char* tchars = JS_ToCStringLen(s->js, &tlen, tag_v);
            if (tchars) {
                valid_tag = parse_tag_kind(tchars, tlen, &kind, &default_col_hint, &inline_cf2_hint);
                JS_FreeCString(s->js, tchars);
            }
        }
        JS_FreeValue(s->js, tag_v);
        if (valid_tag) {
            props = JS_GetProperty(s->js, value, atoms.props);
            props_owned = true;
        }
    }
    if (!valid_tag) {
        JS_ThrowTypeError(s->js, "Unknown UI tag");
        return INLAY_UI_NONE;
    }
    s->tree.nodes[index].kind = kind;

    if (!props_empty && (!JS_IsObject(props) || JS_IsNull(props))) {
        if (props_owned) JS_FreeValue(s->js, props);
        JS_ThrowTypeError(s->js, "UI props must be an object");
        return INLAY_UI_NONE;
    }

    const PropsSummary ps = props_empty ? PropsSummary{} : scan_props_summary(s, props);

    // Assign stable node ID and root-relative path ID BEFORE parsing extended widgets.
    const bool explicit_id = props_empty
        ? (vn_has_key && hash_js_val_id(s, vn_key, 0x811c9dc5u ^ 0x6b65793au, &s->tree.nodes[index].id))
        : ((ps.has_id && hash_string_prop_atom(s, props, atoms.id, 2166136261u, &s->tree.nodes[index].id)) ||
           (ps.has_key && hash_string_prop_atom(s, props, atoms.key, 0x811c9dc5u ^ 0x6b65793au, &s->tree.nodes[index].id)));
    if (!explicit_id) {
        s->tree.nodes[index].id = hash_slot_id(sibling_slot, kind);
    }
    const uint32_t path_id = etch_id_index(parent_path, s->tree.nodes[index].id);

    const TextSlice prev_eb_key = s->tree.cur_eb_key;
    uint8_t boundary_slot = 0u;
    if (stg->eb_used && stg->atom_eb_key != JS_ATOM_NULL) {
        const JSValue eb_val = JS_GetProperty(s->js, value, stg->atom_eb_key);
        if (JS_IsString(eb_val)) {
            size_t eb_len = 0u;
            const char* eb_chars = JS_ToCStringLen(s->js, &eb_len, eb_val);
            if (eb_chars && eb_len > 0u) {
                const bool same_eb = prev_eb_key.len == eb_len && s->tree.text &&
                                     prev_eb_key.off <= s->tree.text_used &&
                                     prev_eb_key.len <= s->tree.text_used - prev_eb_key.off &&
                                     std::memcmp(s->tree.text + prev_eb_key.off, eb_chars, eb_len) == 0;
                if (!same_eb) {
                    const TextSlice eb_sl = append_text_raw(s, eb_chars, eb_len);
                    if (eb_sl.len > 0u) {
                        s->tree.cur_eb_key = eb_sl;
                        if (s->tree.boundary_root_count < kMaxBoundaryRoots) {
                            s->tree.boundary_keys[s->tree.boundary_root_count++] = eb_sl;
                            boundary_slot = static_cast<uint8_t>(s->tree.boundary_root_count);
                        }
                    }
                }
            }
            if (eb_chars) JS_FreeCString(s->js, eb_chars);
        }
        JS_FreeValue(s->js, eb_val);
    }

    const float prev_container_w = s->current_container_width_px;
    const bool prev_build_rtl = ext(s)->build_is_rtl;
    ContainerWidthEntry* cw_entry = stg->container_width_count > 0u ? find_container_width(s, path_id) : nullptr;
    if (cw_entry && cw_entry->measured && cw_entry->width_px > 1.0f) {
        s->current_container_width_px = cw_entry->width_px;
    }

    if (props_empty) {
        NodeStyle& st = s->tree.styles[index];
        inlay_ui_init_node_style(st);
        const bool default_col = default_col_hint ||
            kind == INLAY_UI_SCROLL || kind == INLAY_UI_CARD || kind == INLAY_UI_FORM ||
            kind == INLAY_UI_MODAL || kind == INLAY_UI_POPOVER || kind == INLAY_UI_TOOLTIP ||
            kind == INLAY_UI_TREE || kind == INLAY_UI_MENU || kind == INLAY_UI_CONTEXT_MENU ||
            kind == INLAY_UI_ACCORDION || kind == INLAY_UI_TOAST || kind == INLAY_UI_TABLE ||
            kind == INLAY_UI_DOCK_PANE || kind == INLAY_UI_SHEET || kind == INLAY_UI_HOVER_CARD ||
            kind == INLAY_UI_RADIO_GROUP || kind == INLAY_UI_COLOR_PICKER ||
            kind == INLAY_UI_VIEW_ZONE || kind == INLAY_UI_DIFF_VIEW ||
            kind == INLAY_UI_PRESENCE || kind == INLAY_UI_SELECT ||
            kind == INLAY_UI_SWIPEABLE || kind == INLAY_UI_SELECTION_GROUP ||
            kind == INLAY_UI_SAFE_AREA || kind == INLAY_UI_PULL_TO_REFRESH || kind == INLAY_UI_NAVIGATION_STACK;
        if (default_col) st.flags |= NfColumn;
        if (kind == INLAY_UI_MATH) st.flags |= NfDisplayMath;
        if (kind == INLAY_UI_POPOVER) st.flags |= NfOpen;
    } else {
        parse_style(s, props, kind, s->tree.styles[index], index, default_col_hint, ps.pm);
    }
    auto& mobile_st = s->tree.styles[index];
    if (kind == INLAY_UI_SAFE_AREA) inlay_ui_parse_safe_area(s, props, props_empty, mobile_st);
    if (kind == INLAY_UI_BOTTOM_TAB_BAR) {
        if (auto* c = inlay_ui_ensure_cold(s, mobile_st)) c->cflags3 |= Cf3SafePadBottom;
    }
    if (!props_empty && (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_BUTTON || kind == INLAY_UI_TEXT)) {
        TextSlice action{};
        uint32_t handler = INLAY_UI_NONE;
        if (inlay_ui_parse_event_prop(s, props, "onLongPress", &action, &handler)) {
            if (auto* cx = ensure_core_extra(s, index)) {
                cx->long_press_action = action;
                cx->long_press_handler = handler;
                mobile_st.flags |= NfClickable;
            }
        }
    }
    s->tree.styles[index].boundary_slot = boundary_slot;
    if (inline_cf2_hint != 0u && !JS_HasException(s->js)) {
        if (auto* c = inlay_ui_ensure_cold(s, s->tree.styles[index])) {
            c->cflags2 |= inline_cf2_hint;
        }
    }
    if (JS_HasException(s->js)) {
        s->current_container_width_px = prev_container_w;
        ext(s)->build_is_rtl = prev_build_rtl;
        s->tree.cur_eb_key = prev_eb_key;
        if (props_owned) JS_FreeValue(s->js, props);
        return INLAY_UI_NONE;
    }

    const bool is_at_container = (s->tree.styles[index].flags2 & kNf2Container) != 0u;
    if (!is_at_container) {
        s->current_container_width_px = prev_container_w;
    }
    if (is_container_kind(kind) && (s->tree.styles[index].flags2 & Nf2WExplicit) != 0u) {
        if (s->tree.styles[index].w_kind == uint8_t(ETCH_SIZING_FIXED) && s->tree.styles[index].w_val > 0.f) {
            s->current_container_width_px = s->tree.styles[index].w_val;
        } else if (s->tree.styles[index].w_kind == uint8_t(ETCH_SIZING_PERCENT) &&
                   s->tree.styles[index].w_val > 0.f && prev_container_w > 0.f) {
            s->current_container_width_px = prev_container_w * s->tree.styles[index].w_val;
        }
    }
    if (is_at_container) {
        const float eff_ct = s->current_container_width_px > 0.f
            ? s->current_container_width_px
            : s->last_view_width_px;
        cw_entry = find_or_add_container_width(s, path_id);
        if (cw_entry) {
            cw_entry->built_bucket = container_width_bucket(eff_ct);
            cw_entry->last_used_frame = s->frame_counter;
        }
    }

    if (inlay_ui_is_ext_widget(kind)) {
        JSValue ext_props = props;
        bool ext_props_tmp = false;
        if (props_empty) {
            ext_props = JS_NewObject(s->js);
            ext_props_tmp = true;
        }
        const bool ext_ok = inlay_ui_parse_ext_widget(s, ext_props, kind, s->tree.nodes[index], s->tree.styles[index], path_id);
        if (ext_props_tmp) JS_FreeValue(s->js, ext_props);
        if (!ext_ok) {
            s->current_container_width_px = prev_container_w;
            s->tree.cur_eb_key = prev_eb_key;
            if (props_owned) JS_FreeValue(s->js, props);
            return INLAY_UI_NONE;
        }
    } else if (kind == INLAY_UI_CODE_EDITOR) {
        if (!props_empty) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "buffer");
        if (!s->tree.nodes[index].text.length && !JS_HasException(s->js)) {
            JS_ThrowTypeError(s->js, "CodeEditor requires a buffer name");
        }
    } else if (!props_empty) {
    if (kind == INLAY_UI_INPUT) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "value");
        const TextSlice ph = inlay_ui_string_slice_prop(s, props, "placeholder");
        if (ph.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, s->tree.styles[index])) c->placeholder = ph;
        }
    } else if (kind == INLAY_UI_TOGGLE || kind == INLAY_UI_CHECKBOX || kind == INLAY_UI_SLIDER) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "label");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_IMAGE) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "alt");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_COMBOBOX || kind == INLAY_UI_SELECT) {
        const TextSlice ph = inlay_ui_string_slice_prop(s, props, "placeholder");
        if (ph.len > 0u) {
            if (auto* c = inlay_ui_ensure_cold(s, s->tree.styles[index])) c->placeholder = ph;
        }
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "label");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_TAB || kind == INLAY_UI_OPTION || kind == INLAY_UI_MENU_ITEM) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "label");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_MODAL) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "title");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_TOOLTIP) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "tip");
    } else if (kind == INLAY_UI_MATH) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "tex");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_DIAGRAM) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "source");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
    } else if (kind == INLAY_UI_SLOT) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "name");
        if (!s->tree.nodes[index].text.length) s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "text");
        const JSValue sp = JS_GetPropertyStr(s->js, props, "props");
        if (!JS_IsUndefined(sp) && !JS_IsNull(sp)) {
            TextSlice json_sl = {};
            if (JS_IsString(sp)) {
                json_sl = inlay_ui_copy_text_slice(s, sp);
            } else {
                const JSValue json = JS_JSONStringify(s->js, sp, JS_UNDEFINED, JS_UNDEFINED);
                if (!JS_IsException(json) && !JS_IsUndefined(json)) {
                    json_sl = inlay_ui_copy_text_slice(s, json);
                }
                JS_FreeValue(s->js, json);
            }
            if (json_sl.len > 0u) {
                if (auto* cx = ensure_core_extra(s, index)) cx->slot_props_json = json_sl;
            }
        }
        JS_FreeValue(s->js, sp);
    } else {
        if (ps.has_text) {
            const JSValue tv = JS_GetProperty(s->js, props, atoms.text);
            if (!JS_IsUndefined(tv) && !JS_IsNull(tv)) {
                s->tree.nodes[index].text = inlay_ui_copy_text(s, tv);
            }
            JS_FreeValue(s->js, tv);
        }
        if (kind == INLAY_UI_PROGRESS && !s->tree.nodes[index].text.length) {
            s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "label");
        }
    }
    }

    bool built_vlist_items = false;
    if (!props_empty && kind == INLAY_UI_VIRTUAL_LIST && !JS_HasException(s->js)) {
        const uint32_t ext_idx = s->tree.styles[index].ext_idx;
        if (ext_idx != INLAY_UI_NONE && ext_idx < s->tree.vlist_spec_count &&
            s->tree.vlist_specs[ext_idx].mode == VListRenderItem) {
            const JSValue render_fn = JS_GetPropertyStr(s->js, props, "renderItem");
            if (JS_IsFunction(s->js, render_fn)) {
                built_vlist_items = true;
                const uint32_t total = s->tree.vlist_specs[ext_idx].total_count;
                uint32_t first = s->tree.vlist_specs[ext_idx].window_start;
                uint32_t end = first + 48u;
                const uint32_t cache_slot = s->tree.vlist_specs[ext_idx].cache_slot;
                if (cache_slot != INLAY_UI_NONE) {
                    first = s->vlist_cache[cache_slot].first_index;
                    end = s->vlist_cache[cache_slot].end_index;
                }
                if (first > total) first = total;
                if (end > total) end = total;
                if (end <= first && total > 0u) {
                    first = (first < total) ? first : (total > 48u ? total - 48u : 0u);
                    end = (first + 48u < total) ? (first + 48u) : total;
                }
                s->tree.vlist_specs[ext_idx].window_start = first;

                uint32_t previous = INLAY_UI_NONE;
                for (uint32_t i = first; i < end && !JS_HasException(s->js); ++i) {
                    if (interrupt(s->js, s)) {
                        JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
                        break;
                    }
                    JSValue arg = JS_NewUint32(s->js, i);
                    JSValue item_v = JS_Call(s->js, render_fn, JS_UNDEFINED, 1, &arg);
                    JS_FreeValue(s->js, arg);
                    if (!JS_IsException(item_v)) item_v = inlay_ui_resolve_vnode(s, item_v);
                    uint32_t at = INLAY_UI_NONE;
                    if (!JS_IsException(item_v)) {
                        at = build_node(s, item_v, depth + 1u, i, path_id);
                        if (at == INLAY_UI_NONE && !JS_HasException(s->js) &&
                            s->tree.node_count < s->desc.max_nodes && ensure_node_capacity(s)) {
                            // Keep 1:1 row index alignment when renderItem(i) returns null/false.
                            at = s->tree.node_count++;
                            s->tree.nodes[at] = {INLAY_UI_SPACER, hash_slot_id(i, INLAY_UI_SPACER),
                                            INLAY_UI_NONE, INLAY_UI_NONE, {}};
                            inlay_ui_init_node_style(s->tree.styles[at]);
                            s->tree.node_extra_idx[at] = INLAY_UI_NONE;
                        }
                    }
                    JS_FreeValue(s->js, item_v);
                    if (at != INLAY_UI_NONE) {
                        if (previous == INLAY_UI_NONE) s->tree.nodes[index].first_child = at;
                        else s->tree.nodes[previous].next_sibling = at;
                        previous = at;
                    }
                }
            }
            JS_FreeValue(s->js, render_fn);
        }
    }
    if (kind == INLAY_UI_NAVIGATION_STACK && !props_empty && !JS_HasException(s->js)) {
        s->tree.nodes[index].text = inlay_ui_string_prop(s, props, "title");
        const JSValue actions = JS_GetPropertyStr(s->js, props, "actions");
        if (!JS_IsUndefined(actions)) {
            const uint32_t slot = build_node(s, actions, depth + 1u, s->desc.max_nodes, path_id);
            if (slot != INLAY_UI_NONE) {
                if (auto* cx = ensure_core_extra(s, index)) cx->navigation_actions = slot;
            }
        }
        JS_FreeValue(s->js, actions);
    }
    if (props_owned) JS_FreeValue(s->js, props);
    if (JS_HasException(s->js)) {
        s->current_container_width_px = prev_container_w;
        ext(s)->build_is_rtl = prev_build_rtl;
        s->tree.cur_eb_key = prev_eb_key;
        return INLAY_UI_NONE;
    }

    if (!built_vlist_items) {
        JSValue children = JS_UNDEFINED;
        bool children_owned = false;
        if (vn_idx != INLAY_UI_NONE) {
            auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
            children = (pool && vn_idx < pool->count) ? pool->items[vn_idx].children : JS_UNDEFINED;
        } else {
            children = JS_GetProperty(s->js, value, atoms.children);
            children_owned = true;
        }
        const bool is_rich_text_host = (kind == INLAY_UI_TEXT || kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK);
        if (JS_IsString(children) && !is_container_kind(kind) && !s->tree.nodes[index].text.length) {
            s->tree.nodes[index].text = inlay_ui_copy_text(s, children);
        } else if (JS_IsArray(children)) {
            bool handled_single_leaf = false;
            if (is_rich_text_host && !s->tree.nodes[index].text.length) {
                const JSValue lv = JS_GetProperty(s->js, children, atoms.length);
                uint32_t clen = 0u;
                JS_ToUint32(s->js, &clen, lv);
                JS_FreeValue(s->js, lv);
                if (clen == 0u) {
                    handled_single_leaf = true;
                } else if (clen == 1u) {
                    const JSValue c0 = JS_GetPropertyUint32(s->js, children, 0u);
                    if (!JS_IsObject(c0)) {
                        if (!JS_IsNull(c0) && !JS_IsUndefined(c0) && !JS_IsBool(c0)) {
                            s->tree.nodes[index].text = inlay_ui_copy_text(s, c0);
                        }
                        handled_single_leaf = true;
                    }
                    JS_FreeValue(s->js, c0);
                }
            }
            if (!handled_single_leaf) {
                if (is_rich_text_host && children_have_vnode_element(s->js, children, 0u)) {
                    s->tree.styles[index].flags2 |= Nf2RichInline;
                    uint32_t previous = INLAY_UI_NONE;
                    append_children(s, index, children, depth, 0u, path_id, false, &previous);
                    if (!JS_HasException(s->js)) coalesce_inline_text_children(s, index);
                } else if (!is_container_kind(kind) && !s->tree.nodes[index].text.length) {
                    const uint32_t start_off = s->tree.text_used;
                    uint32_t total_len = 0u;
                    collect_leaf_children_text(s, children, depth + 1u, &total_len);
                    if (total_len > 0u && !JS_HasException(s->js)) {
                        s->tree.nodes[index].text = {s->tree.text + start_off, total_len, false};
                    }
                } else {
                    uint32_t previous = INLAY_UI_NONE;
                    append_children(s, index, children, depth, 0u, path_id, false, &previous);
                    if ((kind == INLAY_UI_BUTTON || kind == INLAY_UI_BADGE ||
                         kind == INLAY_UI_TAB || kind == INLAY_UI_OPTION ||
                         kind == INLAY_UI_MENU_ITEM || kind == INLAY_UI_TABLE_CELL) &&
                        !JS_HasException(s->js)) {
                        coalesce_inline_text_children(s, index);
                    }
                }
            }
        } else if (!JS_IsUndefined(children) && !JS_IsNull(children) && !JS_IsBool(children)) {
            if (is_rich_text_host && JS_IsObject(children)) {
                s->tree.styles[index].flags2 |= Nf2RichInline;
                const uint32_t at = build_node(s, children, depth + 1u, 0u, path_id);
                if (at != INLAY_UI_NONE) s->tree.nodes[index].first_child = at;
            } else if (!is_container_kind(kind) && !s->tree.nodes[index].text.length && !JS_IsObject(children)) {
                s->tree.nodes[index].text = inlay_ui_copy_text(s, children);
            } else {
                const uint32_t at = build_node(s, children, depth + 1u, 0u, path_id);
                if (at != INLAY_UI_NONE) s->tree.nodes[index].first_child = at;
            }
        }
        if (children_owned) JS_FreeValue(s->js, children);
        if (kind == INLAY_UI_NAVIGATION_STACK) {
            const auto* cx = get_core_extra(s, index);
            if (cx && cx->navigation_actions != INLAY_UI_NONE) {
                s->tree.nodes[cx->navigation_actions].next_sibling = s->tree.nodes[index].first_child;
                s->tree.nodes[index].first_child = cx->navigation_actions;
            }
        }
    }
    s->current_container_width_px = prev_container_w;
    ext(s)->build_is_rtl = prev_build_rtl;
    s->tree.cur_eb_key = prev_eb_key;
    if (kind == INLAY_UI_INPUT) {
        const auto* input = get_core_extra(s, index);
        auto& text = s->tree.nodes[index].text;
        if (input && (input->flags & CefInputPassword) && text.length) {
            ensure_core_extra(s, index)->password_text = {static_cast<uint32_t>(text.chars - s->tree.text), text.length};
            text = {};
        }
    }
    if (has_memo && !JS_HasException(s->js)) {
        store_memo_native(s, memo_key, memo_rev, index, memo_cold_start, memo_extra_start,
                          memo_text_start, memo_handler_start, memo_shadow_start,
                          memo_grad_start, memo_item_start, memo_grid_track_start,
                          memo_resp_start, memo_dir_start, explicit_id);
    }
    return index;
}



bool install_state(InlaySurface* s, JSValueConst global) {
    const JSValue state = JS_ParseJSON(s->js, s->state, s->state_size, "<state>");
    if (JS_IsException(state)) return false;
    return JS_SetPropertyStr(s->js, global, "state", state) >= 0;
}

bool drain_jobs(InlaySurface* s) {
    while (JS_IsJobPending(s->runtime)) {
        if (interrupt(s->js, s)) {
            JS_ThrowInternalError(s->js, "Script job deadline exceeded");
            return false;
        }
        JSContext* job_context = nullptr;
        if (JS_ExecutePendingJob(s->runtime, &job_context) < 0) return false;
    }
    return true;
}

bool serialize_state(InlaySurface* s, JSValueConst global) {
    const JSValue current = JS_GetPropertyStr(s->js, global, "state");
    const JSValue json = JS_JSONStringify(s->js, current, JS_UNDEFINED, JS_UNDEFINED);
    bool ok = true;
    if (JS_IsUndefined(json)) {
        JS_ThrowTypeError(s->js, "State must be JSON serializable");
        ok = false;
    } else if (JS_IsException(json)) {
        ok = false;
    } else {
        size_t length = 0u;
        const char* chars = JS_ToCStringLen(s->js, &length, json);
        if (chars) {
            if (!save_state(s, chars, length)) {
                JS_ThrowInternalError(s->js, "State persistence failed");
                ok = false;
            }
            JS_FreeCString(s->js, chars);
        }
    }
    JS_FreeValue(s->js, json);
    JS_FreeValue(s->js, current);
    if (ok) s->state_dirty = false;
    return ok;
}

void sync_state_json(InlaySurface* s) {
    if (!s || !s->state_dirty || !s->js || !s->loaded || s->running || s->pending_state || s->stats.has_error) {
        return;
    }
    s->running = true;
    s->timed_out = false;
    s->deadline = SDL_GetPerformanceCounter() + uint64_t(double(s->desc.max_tick_ms) * s->frequency / 1000.0);
    const JSValue global = JS_GetGlobalObject(s->js);
    if (!serialize_state(s, global) || s->timed_out || JS_HasException(s->js)) {
        const JSValue exception = JS_GetException(s->js);
        const char* message = JS_ToCString(s->js, exception);
        record_error(s, s->timed_out ? "State serialization exceeded tick limit"
                        : message    ? message
                                     : "State serialization failed");
        if (message) JS_FreeCString(s->js, message);
        JS_FreeValue(s->js, exception);
        s->state_dirty = false;
    }
    JS_FreeValue(s->js, global);
    s->deadline = 0u;
    s->running = false;
}

static void tag_static_cache_subtrees(InlaySurface* s) noexcept {
    const auto is_node_self_static = [&](uint32_t idx) noexcept -> bool {
        const auto& nd = s->tree.nodes[idx];
        switch (nd.kind) {
            case INLAY_UI_BOX:
            case INLAY_UI_SCROLL:
            case INLAY_UI_CARD:
            case INLAY_UI_TEXT:
            case INLAY_UI_SPACER:
            case INLAY_UI_DIVIDER:
            case INLAY_UI_BADGE:
            case INLAY_UI_KBD:
                break;
            default:
                return false;
        }
        const auto& st = s->tree.styles[idx];
        if (st.action.len > 0u || st.handler != INLAY_UI_NONE ||
            st.ext_idx != INLAY_UI_NONE || st.boundary_slot != 0u) return false;
        if ((st.flags & (NfClickable | NfAnimateLayout)) != 0u) return false;
        if ((st.flags2 & (kNf2Container | Nf2RichInline)) != 0u) return false;
        if ((st.flags3 & Nf3AnimateChildren) != 0u) return false;
        if (inlay_ui_get_core_extra(s, idx) != nullptr) return false;
        if (st.cold_idx != INLAY_UI_NONE) {
            const ColdVisualStyle* c = inlay_ui_get_cold(s, st);
            if (!c) return false;
            if (c->hover_bg.set || c->hover_border_color.set || c->hover_text_color.set ||
                c->press_bg.set || c->press_border_color.set ||
                c->focus_border_color.set || c->focus_ring_color.set) return false;
            if (c->dnd_idx != INLAY_UI_NONE ||
                c->on_hover_handler != INLAY_UI_NONE || c->on_hover_action.len > 0u ||
                c->on_focus_handler != INLAY_UI_NONE || c->on_focus_action.len > 0u ||
                c->on_key_handler != INLAY_UI_NONE || c->on_key_action.len > 0u ||
                c->on_text_handler != INLAY_UI_NONE || c->on_text_action.len > 0u) return false;
            if ((c->cflags & (CfHasHoverScale | CfHasPressScale | CfHasHoverOpacity |
                              CfHasTransition | CfHasCursor)) != 0u) return false;
            if ((c->cflags2 & (Cf2HasHeroId | Cf2Group | Cf2HasGroupHover |
                               Cf2HasGroupActive | Cf2HasFocusWithin | Cf2HoverHighlight)) != 0u) return false;
            if ((c->cflags3 & (Cf3SelectionGroup | Cf3MobileLayout)) != 0u) return false;
            if ((c->cflags3 & Cf3HasPositionMode) != 0u &&
                c->position_mode != uint8_t(ETCH_POSITION_FLOW)) return false;
        }
        return true;
    };
    for (uint32_t i = s->tree.node_count; i-- > 0u;) {
        auto& st = s->tree.styles[i];
        st.flags3 &= static_cast<uint8_t>(~(Nf3StaticCacheable | Nf3StaticCacheHost));
        if (!is_node_self_static(i)) continue;
        bool children_static = true;
        bool children_fit_safe = true;
        uint32_t child_cnt = 0u;
        for (uint32_t at = s->tree.nodes[i].first_child; at != INLAY_UI_NONE;
             at = s->tree.nodes[at].next_sibling) {
            ++child_cnt;
            const auto& cst = s->tree.styles[at];
            if ((cst.flags3 & Nf3StaticCacheable) == 0u) {
                children_static = false;
                break;
            }
            if ((cst.flags & (NfHasFlexGrow | NfHasAlignSelf)) != 0u ||
                ((cst.flags2 & Nf2WExplicit) != 0u &&
                 (cst.w_kind == uint8_t(ETCH_SIZING_GROW) || cst.w_kind == uint8_t(ETCH_SIZING_PERCENT))) ||
                ((cst.flags2 & Nf2HExplicit) != 0u &&
                 (cst.h_kind == uint8_t(ETCH_SIZING_GROW) || cst.h_kind == uint8_t(ETCH_SIZING_PERCENT)))) {
                children_fit_safe = false;
            }
        }
        if (children_static) {
            st.flags3 |= Nf3StaticCacheable;
            const auto kind = s->tree.nodes[i].kind;
            if (children_fit_safe && child_cnt >= 16u &&
                (kind == INLAY_UI_SCROLL || kind == INLAY_UI_BOX)) {
                st.flags3 |= Nf3StaticCacheHost;
            }
        }
    }
}

bool rebuild(InlaySurface* s, bool eager_state) {
    if (!drain_jobs(s)) return false;
    bool repeat = false;
    do {
        const JSValue global = JS_GetGlobalObject(s->js);
        if (inlay_ui_effects_ready_to_flush(s)) {
            inlay_ui_flush_pending_effects(s, global);
            if (JS_IsJobPending(s->runtime) && !JS_HasException(s->js)) drain_jobs(s);
        }
        {
            const JSValue begin_fn = JS_GetPropertyStr(s->js, global, "__inlay_begin");
            if (JS_IsFunction(s->js, begin_fn)) {
                const JSValue br = JS_Call(s->js, begin_fn, global, 0, nullptr);
                JS_FreeValue(s->js, br);
            }
            JS_FreeValue(s->js, begin_fn);
        }
        const JSValue render = JS_GetPropertyStr(s->js, global, "render");
        JSValue state = JS_GetPropertyStr(s->js, global, "state");
        if (!JS_IsFunction(s->js, render)) {
            JS_ThrowTypeError(s->js, "Script must define render(state)");
        }
        if (s->back_handler_count) JS_FreeValue(s->js, s->back_handlers);
        s->back_handler_count = 0u;
        s->back_handlers = JS_UNDEFINED;
        s->reads_mobile_insets = 0u;
        ext(s)->reads_system_prefs = 0u;
        ext(s)->build_is_rtl = inlay_ui_effective_is_rtl(s);
        s->rendering_script = true;
        JSValue tree =
            JS_HasException(s->js) ? JS_EXCEPTION : JS_Call(s->js, render, global, 1, &state);
        if (!JS_IsException(tree)) tree = inlay_ui_resolve_vnode(s, tree);
        if (!JS_IsException(tree)) {
            clear_handlers(s);
            inlay_ui_reset_rebuild_pools(s->tree);
            s->current_container_width_px = s->last_view_width_px;
            build_node(s, tree, 0u, 0u, 0u);
        }
        s->rendering_script = false;
        JS_FreeValue(s->js, tree);
        JS_FreeValue(s->js, render);
        JS_FreeValue(s->js, state);
        if (!JS_HasException(s->js)) {
            const JSValue commit_fn = JS_GetPropertyStr(s->js, global, "__inlay_commit_unmount");
            if (JS_IsFunction(s->js, commit_fn)) {
                const JSValue cr = JS_Call(s->js, commit_fn, global, 0, nullptr);
                if (!JS_IsException(cr) && JS_ToBool(s->js, cr) > 0) {
                    ext(s)->pending_effects = true;
                    ext(s)->pending_effects_tree_rev = s->tree_revision + 1u;
                }
                JS_FreeValue(s->js, cr);
            }
            JS_FreeValue(s->js, commit_fn);
        }
        if (!JS_HasException(s->js) && !s->pending_state) {
            if (eager_state || s->path[0]) {
                serialize_state(s, global);
            } else {
                const JSValue current = JS_GetPropertyStr(s->js, global, "state");
                if (JS_IsUndefined(current)) {
                    JS_ThrowTypeError(s->js, "State must be JSON serializable");
                } else {
                    s->state_dirty = true;
                }
                JS_FreeValue(s->js, current);
            }
        }
        const bool jobs = JS_IsJobPending(s->runtime);
        if (jobs && !JS_HasException(s->js) && !drain_jobs(s)) {
            JS_FreeValue(s->js, global);
            return false;
        }
        const bool hook_dirty = !JS_HasException(s->js) && inlay_ui_bool_prop(s, global, "__inlay_dirty");
        JS_FreeValue(s->js, global);
        repeat = (jobs || hook_dirty) && !JS_HasException(s->js);
        if (repeat && interrupt(s->js, s)) {
            JS_ThrowInternalError(s->js, "Script update deadline exceeded");
            return false;
        }
    } while (repeat);
    if (s->rejection_count) inlay_ui_throw_first_rejection(s);
    if (s->tree.node_count > 0u && !JS_HasException(s->js)) {
        tag_static_cache_subtrees(s);
    }
    s->stats.node_count = s->tree.node_count;
    ++s->tree_revision;
    if (ext(s)->pending_effects) {
        ext(s)->pending_effects_tree_rev = s->tree_revision;
        ext(s)->effect_layout_marker_id = 0u;
        if (!ext(s)->host_surface) etch_request_redraw(s->etch);
    }
    if (!JS_HasException(s->js)) {
        const JSValue end_g = JS_GetGlobalObject(s->js);
        inlay_ui_rethrow_pending_effect_error(s, end_g);
        JS_FreeValue(s->js, end_g);
    }
    return !JS_HasException(s->js);
}

TextSlice find_event_eb_key(const InlaySurface* s, const WidgetEvent* ev) noexcept {
    const auto* e = ext(s);
    for (uint32_t i = 0u; i < e->event_eb_tag_count; ++i) {
        if (e->event_eb_tags[i].ev == ev) return e->event_eb_tags[i].eb_key;
    }
    return {};
}

bool try_trip_error_boundary(InlaySurface* s, JSValueConst global, TextSlice eb_key) {
    if (s->timed_out || eb_key.len == 0u || !s->tree.text ||
        eb_key.off > s->tree.text_used || eb_key.len > s->tree.text_used - eb_key.off) {
        return false;
    }
    const JSValue exc = JS_GetException(s->js);
    if (JS_IsUncatchableError(exc)) {
        JS_Throw(s->js, exc);
        return false;
    }
    const JSValue trip_fn = JS_GetPropertyStr(s->js, global, "__inlay_trip_eb");
    bool tripped = false;
    if (JS_IsFunction(s->js, trip_fn)) {
        JSValue args[2] = {
            JS_NewStringLen(s->js, s->tree.text + eb_key.off, eb_key.len),
            JS_DupValue(s->js, exc)
        };
        const JSValue res = JS_Call(s->js, trip_fn, global, 2, args);
        if (!JS_IsException(res)) {
            tripped = JS_ToBool(s->js, res) > 0;
        }
        JS_FreeValue(s->js, res);
        JS_FreeValue(s->js, args[0]);
        JS_FreeValue(s->js, args[1]);
    }
    JS_FreeValue(s->js, trip_fn);
    if (tripped && !JS_HasException(s->js)) {
        JS_FreeValue(s->js, exc);
        return true;
    }
    if (!JS_HasException(s->js)) {
        JS_Throw(s->js, exc);
    } else {
        JS_FreeValue(s->js, exc);
    }
    return false;
}

bool dispatch_one_event(InlaySurface* s, JSValueConst global, const WidgetEvent& ev) {
    if (ev.handler != INLAY_UI_NONE) {
        if (ev.handler >= s->tree.handler_count) return true;
        const JSValue fn = JS_DupValue(s->js, s->tree.handlers[ev.handler]);
        const JSValue state = JS_GetPropertyStr(s->js, global, "state");
        JSValue result = JS_UNDEFINED;
        const bool bare_click =
            ev.is_click && (!ev.payload.length || inlay_ui_equal(ev.payload, "null"));
        if (bare_click) {
            JSValue args[] = {state};
            result = JS_Call(s->js, fn, global, 1, args);
        } else {
            const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
            const uint32_t ev_lim = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
            const JSValue parsed = parse_json(s, ev.payload, ev_lim);
            if (!JS_IsException(parsed)) {
                JSValue args[] = {parsed, state};
                result = JS_Call(s->js, fn, global, 2, args);
            }
            JS_FreeValue(s->js, parsed);
        }
        JS_FreeValue(s->js, result);
        JS_FreeValue(s->js, state);
        JS_FreeValue(s->js, fn);
        if (JS_HasException(s->js)) {
            TextSlice eb_key = s->tree.handler_eb_keys ? s->tree.handler_eb_keys[ev.handler] : TextSlice{};
            if (eb_key.len == 0u) eb_key = find_event_eb_key(s, &ev);
            if (eb_key.len > 0u && try_trip_error_boundary(s, global, eb_key)) {
                return true;
            }
            return false;
        }
        return true;
    }
    if (!ev.name.length) return true;
    const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    const uint32_t ev_lim = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
    const JSValue parsed = parse_json(s, ev.payload, ev_lim);
    if (!JS_IsException(parsed)) {
        const JSValue handler = JS_GetPropertyStr(s->js, global, "onEvent");
        if (JS_IsFunction(s->js, handler)) {
            JSValue args[] = {
                JS_NewStringLen(s->js, ev.name.chars, ev.name.length),
                JS_DupValue(s->js, parsed),
                JS_GetPropertyStr(s->js, global, "state")
            };
            if (!JS_IsException(args[1])) {
                const JSValue result = JS_Call(s->js, handler, global, 3, args);
                JS_FreeValue(s->js, result);
            }
            for (auto arg : args) JS_FreeValue(s->js, arg);
        } else {
            for (uint32_t i = 0u; i < s->action_count; ++i) {
                if (inlay_ui_equal(ev.name, s->actions[i].name)) {
                    if (inlay_ui_check_action_authorized(s, ev.name, ev.payload)) {
                        s->actions[i].callback(s, ev.payload, s->actions[i].user);
                    }
                    break;
                }
            }
        }
        JS_FreeValue(s->js, handler);
    }
    JS_FreeValue(s->js, parsed);
    if (JS_HasException(s->js)) {
        const TextSlice eb_key = find_event_eb_key(s, &ev);
        if (eb_key.len > 0u && try_trip_error_boundary(s, global, eb_key)) {
            return true;
        }
        return false;
    }
    return true;
}

bool run_batch(InlaySurface* s, const WidgetEvent* first, bool dispatch_back = false) {
    const uint64_t start = SDL_GetPerformanceCounter();
    begin_tick(s);
    s->stats.has_error = false;
    ext(s)->runtime_error = false;
    if (!ext(s)->reload_error) s->error[0] = '\0';
    const JSValue global = JS_GetGlobalObject(s->js);
    bool ok = true;
    if (inlay_ui_effects_ready_to_flush(s) && !JS_HasException(s->js)) {
        inlay_ui_flush_pending_effects(s, global);
        if (JS_IsJobPending(s->runtime) && !JS_HasException(s->js)) drain_jobs(s);
    }
    if (s->pending_state) {
        s->pending_state = false;
        s->state_dirty = false;
        ok = install_state(s, global);
    }
    for (const auto* ev = first; ok && ev && !JS_HasException(s->js); ev = ev->next) {
        ok = dispatch_one_event(s, global, *ev) && ok;
    }
    if (dispatch_back && !JS_HasException(s->js) && etch_back_button_pressed(s->etch)) {
        for (uint32_t i = s->back_handler_count; i > 0u; --i) {
            const JSValue handler = JS_GetPropertyUint32(s->js, s->back_handlers, i - 1u);
            const JSValue result = JS_Call(s->js, handler, JS_UNDEFINED, 0, nullptr);
            JS_FreeValue(s->js, handler);
            const bool pass = JS_IsBool(result) && !JS_ToBool(s->js, result);
            JS_FreeValue(s->js, result);
            if (JS_HasException(s->js)) break;
            if (!pass) {
                (void)etch_consume_back_button(s->etch);
                break;
            }
        }
    }
    if (!JS_HasException(s->js)) ok = rebuild(s, false) && ok;
    JS_FreeValue(s->js, global);
    const bool result = inlay_ui_finish_tick_ex(s, start, true) && ok;
    etch_request_redraw(s->etch);
    return result;
}

bool run_update(InlaySurface* s, EtchStr name, EtchStr payload) {
    WidgetEvent ev = {nullptr, name, payload, INLAY_UI_NONE, false};
    return run_batch(s, name.length ? &ev : nullptr);
}

void clear_context(InlaySurface* s) {
    inlay_ui_clear_memo_cache(s);
    if (s->js) {
        inlay_ui_retire_async_actions(s);
        if (s->back_handler_count) JS_FreeValue(s->js, s->back_handlers);
        s->back_handler_count = 0u;
        s->reads_mobile_insets = 0u;
        ext(s)->reads_system_prefs = 0u;
        ext(s)->pending_effects = false;
        ext(s)->pending_effects_tree_rev = 0u;
        ext(s)->drawn_tree_rev = 0u;
        ext(s)->drawn_frame = 0u;
        ext(s)->effect_layout_marker_id = 0u;
        ext(s)->runtime_error = false;
        clear_handlers(s);
        inlay_ui_clear_rejections(s);
        inlay_ui_clear_timers(s);
        auto* storage = ext(s);
        for (auto& pd : storage->pending_dialogs) {
            if (pd.active) {
                JS_FreeValue(s->js, pd.settle[0]);
                JS_FreeValue(s->js, pd.settle[1]);
                pd = {};
            }
        }
        if (storage->atom_memo_key != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_memo_key);
            storage->atom_memo_key = JS_ATOM_NULL;
        }
        if (storage->atom_memo_rev != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_memo_rev);
            storage->atom_memo_rev = JS_ATOM_NULL;
        }
        if (storage->atom_eb_key != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_eb_key);
            storage->atom_eb_key = JS_ATOM_NULL;
        }
        auto free_atom = [&](JSAtom& atom) noexcept {
            if (atom != JS_ATOM_NULL) {
                JS_FreeAtom(s->js, atom);
                atom = JS_ATOM_NULL;
            }
        };
        free_atom(storage->atoms.tag);
        free_atom(storage->atoms.props);
        free_atom(storage->atoms.children);
        free_atom(storage->atoms.length);
        free_atom(storage->atoms.id);
        free_atom(storage->atoms.key);
        free_atom(storage->atoms.text);
        free_atom(storage->atoms.cls);
        free_atom(storage->atoms.className);
        free_atom(storage->atoms.width);
        free_atom(storage->atoms.height);
        free_atom(storage->atoms.color);
        free_atom(storage->atoms.bg);
        free_atom(storage->atoms.background);
        free_atom(storage->atoms.fontSize);
        free_atom(storage->atoms.gap);
        free_atom(storage->atoms.padding);
        free_atom(storage->atoms.axis);
        free_atom(storage->atoms.onClick);
        free_atom(storage->atoms.opacity);
        free_atom(storage->atoms.radius);
        free_atom(storage->atoms.disabled);
        free_atom(storage->atoms.wrap);
        if (storage->has_hot_js_vals) {
            JS_FreeValue(s->js, storage->vnode_proto);
            JS_FreeValue(s->js, storage->val_switch);
            JS_FreeValue(s->js, storage->val_toggle);
            JS_FreeValue(s->js, storage->val_text);
            JS_FreeValue(s->js, storage->val_box);
            JS_FreeValue(s->js, storage->val_row);
            JS_FreeValue(s->js, storage->val_col);
            JS_FreeValue(s->js, storage->val_scroll);
            JS_FreeValue(s->js, storage->val_button);
            JS_FreeValue(s->js, storage->val_span);
            JS_FreeValue(s->js, storage->val_card);
            JS_FreeValue(s->js, storage->val_h_slow);
            storage->has_hot_js_vals = false;
            storage->globals_installed = false;
            storage->memo_used = false;
            storage->eb_used = false;
            storage->active_eb_depth = 0u;
            storage->vnode_class_id = 0u;
        }
        JS_FreeContext(s->js);
        s->js = nullptr;
    }
}



} // namespace

// ============================================================================
// Core Cross-Module Bridges (Declared in src/inlay_ui_internal.h)
// ============================================================================

JSValue inlay_ui_parse_json(InlaySurface* s, EtchStr json, uint32_t max_bytes) {
    return parse_json(s, json, max_bytes);
}

bool inlay_ui_ensure_timers_cap(InlaySurface* s, uint32_t needed) noexcept {
    if (!s || needed == 0u) return true;
    if (needed <= s->timer_cap) return true;
    const uint32_t old_cap = s->timer_cap;
    if (!inlay_grow_pod(s->timers, s->timer_cap, needed, kTimerInitCap, kTimerHardCap)) {
        return false;
    }
    for (uint32_t i = old_cap; i < s->timer_cap; ++i) {
        s->timers[i] = {JS_UNDEFINED, JS_UNDEFINED, 0.0, 0.0, 0u, false};
    }
    return true;
}

bool inlay_ui_ensure_async_actions_cap(InlaySurface* s, uint32_t needed) noexcept {
    if (!s || needed == 0u) return true;
    auto* storage = ext(s);
    if (needed <= storage->async_action_cap) return true;
    const uint32_t old_cap = storage->async_action_cap;
    if (!inlay_grow_pod(storage->async_actions, storage->async_action_cap, needed,
                        kAsyncActionInitCap, kAsyncActionHardCap)) {
        return false;
    }
    std::memset(storage->async_actions + old_cap, 0,
                size_t(storage->async_action_cap - old_cap) * sizeof(AsyncActionSlot));
    return true;
}

bool inlay_ui_ensure_edit_buffer(InlaySurface* s, uint32_t needed) noexcept {
    if (!s) return false;
    if (needed < kInputBufInitCap) needed = kInputBufInitCap;
    if (needed > kInputBufHardCap) needed = kInputBufHardCap;
    if (s->edit_buffer && needed <= s->edit_buffer_cap) return true;
    return inlay_grow_pod(s->edit_buffer, s->edit_buffer_cap, needed, kInputBufInitCap, kInputBufHardCap);
}
void inlay_ui_record_error(InlaySurface* s, const char* message) { record_error(s, message); }
void inlay_ui_record_reload_error(InlaySurface* s, const char* message) { record_reload_error(s, message); }
int inlay_ui_interrupt(JSContext* js, void* opaque) { return interrupt(js, opaque); }
void inlay_ui_begin_tick(InlaySurface* s, double budget_scale) { begin_tick(s, budget_scale); }
void inlay_ui_clear_handlers(InlaySurface* s) noexcept { clear_handlers(s); }
bool inlay_ui_save_state(InlaySurface* s, const char* bytes, size_t length) { return save_state(s, bytes, length); }
bool inlay_ui_install_state(InlaySurface* s, JSValueConst global) { return install_state(s, global); }
void inlay_ui_sync_state_json(InlaySurface* s) { sync_state_json(s); }
bool inlay_ui_rebuild(InlaySurface* s, bool eager_state) { return rebuild(s, eager_state); }
void inlay_ui_clear_context(InlaySurface* s) { clear_context(s); }
void inlay_ui_record_container_width(InlaySurface* s, uint32_t path_id, float width_px) noexcept {
    observe_container_width(s, path_id, width_px);
}

// ============================================================================
// Exported Cross-Module Helpers (Declared in src/inlay_ui_internal.h)
// ============================================================================

void inlay_ui_note_responsive_cls(InlaySurface* s) noexcept {
    if (!s) return;
    s->tree.uses_responsive_cls = true;
    ++s->tree.responsive_cls_hits;
}

TextSlice inlay_ui_copy_text_slice(InlaySurface* s, JSValueConst value) {
    size_t n = 0u;
    const char* chars = JS_ToCStringLen(s->js, &n, value);
    if (!chars) return {};
    const TextSlice result = append_text_raw(s, chars, n);
    JS_FreeCString(s->js, chars);
    return result;
}

EtchStr inlay_ui_copy_text(InlaySurface* s, JSValueConst value) {
    const TextSlice sl = inlay_ui_copy_text_slice(s, value);
    return inlay_ui_slice(s, sl);
}

TextSlice inlay_ui_string_slice_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    const TextSlice result = (JS_IsUndefined(v) || JS_IsNull(v)) ? TextSlice{} : inlay_ui_copy_text_slice(s, v);
    JS_FreeValue(s->js, v);
    return result;
}

EtchStr inlay_ui_string_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const TextSlice sl = inlay_ui_string_slice_prop(s, obj, name);
    return inlay_ui_slice(s, sl);
}

bool inlay_ui_opt_number_prop(InlaySurface* s, JSValueConst obj, const char* name, float* out,
                              bool unbounded, double min_v, double max_v) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    const bool ok = read_float_val(s, v, name, out, min_v, max_v, unbounded);
    JS_FreeValue(s->js, v);
    return ok;
}

bool inlay_ui_bool_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    const bool result = JS_ToBool(s->js, v) > 0;
    JS_FreeValue(s->js, v);
    return result;
}

bool inlay_ui_opt_bool_prop(InlaySurface* s, JSValueConst obj, const char* name, bool* out) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    *out = JS_ToBool(s->js, v) > 0;
    JS_FreeValue(s->js, v);
    return true;
}

bool inlay_ui_opt_uint_prop(InlaySurface* s, JSValueConst obj, const char* name,
                            uint32_t max_value, uint32_t* out) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    double value = -1.0;
    const int rc = JS_ToFloat64(s->js, &value, v);
    JS_FreeValue(s->js, v);
    if (rc < 0 || !std::isfinite(value) || value < 0.0 || value > double(max_value) ||
        std::trunc(value) != value) {
        JS_ThrowTypeError(s->js, "Invalid UI integer property: %s", name);
        return false;
    }
    *out = static_cast<uint32_t>(value);
    return true;
}

bool inlay_ui_opt_int_prop(InlaySurface* s, JSValueConst obj, const char* name,
                           int32_t min_value, int32_t max_value, int32_t* out) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    double value = 0.0;
    const int rc = JS_ToFloat64(s->js, &value, v);
    JS_FreeValue(s->js, v);
    if (rc < 0 || !std::isfinite(value) || value < double(min_value) || value > double(max_value) ||
        std::trunc(value) != value) {
        JS_ThrowTypeError(s->js, "Invalid UI integer property: %s", name);
        return false;
    }
    *out = static_cast<int32_t>(value);
    return true;
}

uint32_t inlay_ui_register_handler(InlaySurface* s, JSValueConst fn) {
    if (s->tree.handler_count == s->tree.handler_capacity) {
        uint32_t cap = s->tree.handler_capacity ? s->tree.handler_capacity * 2u : 64u;
        if (cap > s->desc.max_nodes) cap = s->desc.max_nodes;
        if (s->tree.handler_count >= cap) {
            JS_ThrowInternalError(s->js, "UI handler capacity exceeded");
            return INLAY_UI_NONE;
        }
        auto* mem = static_cast<JSValue*>(SDL_realloc(s->tree.handlers, size_t(cap) * sizeof(JSValue)));
        if (!mem) {
            JS_ThrowInternalError(s->js, "UI handler allocation failed");
            return INLAY_UI_NONE;
        }
        s->tree.handlers = mem;
        auto* eb = static_cast<TextSlice*>(SDL_realloc(s->tree.handler_eb_keys, size_t(cap) * sizeof(TextSlice)));
        if (!eb) {
            JS_ThrowInternalError(s->js, "UI handler allocation failed");
            return INLAY_UI_NONE;
        }
        s->tree.handler_eb_keys = eb;
        s->tree.handler_capacity = cap;
    }
    const uint32_t idx = s->tree.handler_count++;
    s->tree.handlers[idx] = JS_DupValue(s->js, fn);
    s->tree.handler_eb_keys[idx] = s->tree.cur_eb_key;
    return idx;
}

bool inlay_ui_parse_event_prop(InlaySurface* s, JSValueConst props, const char* name,
                               TextSlice* out_action, uint32_t* out_handler) {
    const JSValue v = JS_GetPropertyStr(s->js, props, name);
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    if (JS_IsFunction(s->js, v)) {
        const uint32_t h = inlay_ui_register_handler(s, v);
        JS_FreeValue(s->js, v);
        if (h == INLAY_UI_NONE) return false;
        if (out_handler) *out_handler = h;
        if (out_action) *out_action = {};
        return true;
    }
    const TextSlice sl = inlay_ui_copy_text_slice(s, v);
    JS_FreeValue(s->js, v);
    if (sl.len == 0u) return false;
    if (out_action) *out_action = sl;
    if (out_handler) *out_handler = INLAY_UI_NONE;
    return true;
}

CoreNodeExtra* inlay_ui_ensure_core_extra(InlaySurface* s, uint32_t node_index) {
    return ensure_core_extra(s, node_index);
}

bool inlay_ui_check_watchdog(InlaySurface* s) noexcept {
    return interrupt(s->js, s) != 0;
}

void inlay_ui_queue_event(InlaySurface* s, WidgetEvents* events, EtchStr name, uint32_t handler,
                          EtchStr payload, bool is_click) {
    const bool has_name = name.length > 0u && name.length < 64u;
    const bool has_handler = handler != INLAY_UI_NONE;
    const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    const uint32_t max_payload = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
    if ((!has_name && !has_handler) || (!is_click && !payload.length) || payload.length > max_payload) return;
    auto* event = static_cast<WidgetEvent*>(
        etch_frame_arena_alloc(s->etch, sizeof(WidgetEvent), alignof(WidgetEvent)));
    if (!event) return;
    EtchStr copy = {};
    if (has_name) {
        copy = inlay_ui_frame_text(s, name);
        if (!copy.chars) return;
    }
    *event = {nullptr, copy, payload, handler, is_click};
    if (ext(s)->draw_eb_key.len > 0u && ext(s)->event_eb_tag_count < kMaxEventBoundaryTags) {
        ext(s)->event_eb_tags[ext(s)->event_eb_tag_count++] = {event, ext(s)->draw_eb_key};
    }
    if (events->last) events->last->next = event;
    else events->first = event;
    events->last = event;
}



void inlay_ui_destroy_transient_state(InlaySurface* s) noexcept {
    if (!s) return;
    auto* storage = ext(s);
    inlay_ui_free_svg_icon_cache(s);
    inlay_ui_free_presence_snapshots(s);
    inlay_ui_free_widget_caches(s);
    inlay_ui_destroy_rebuild_pools(s->tree);
    SDL_free(s->timers);
    s->timers = nullptr;
    s->timer_cap = 0u;
    SDL_free(storage->memo_cache);
    storage->memo_cache = nullptr;
    storage->memo_cache_cap = 0u;
    SDL_free(storage->form_states);
    storage->form_states = nullptr;
    storage->form_state_count = 0u;
    storage->form_state_cap = 0u;
    SDL_free(storage->form_field_pool);
    storage->form_field_pool = nullptr;
    storage->form_field_pool_used = 0u;
    storage->form_field_pool_cap = 0u;
    inlay_ui_free_uncontrolled_slots(s);
    SDL_free(storage->container_widths);
    storage->container_widths = nullptr;
    storage->container_width_count = 0u;
    storage->container_width_cap = 0u;
    SDL_free(storage->select_states);
    storage->select_states = nullptr;
    storage->select_state_count = 0u;
    storage->select_state_cap = 0u;
    SDL_free(storage->node_drawn_ids);
    storage->node_drawn_ids = nullptr;
    storage->node_drawn_cap = 0u;
    SDL_free(s->color_tweens);
    s->color_tweens = nullptr;
    s->color_tween_count = 0u;
    s->color_tween_cap = 0u;
    SDL_free(s->source);
    s->source = nullptr;
    s->source_capacity = 0u;
    SDL_free(s->state);
    s->state = nullptr;
    s->state_size = 0u;
    s->state_capacity = 0u;
}

// ============================================================================
// Public C ABI Surface Lifecycle & Rendering
// ============================================================================

extern "C" {
INLAY_API InlaySurface* inlay_surface_create(EtchContext* context, const InlaySurfaceDesc* desc) {
    InlaySurfaceDesc d = inlay_surface_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &d)) return nullptr;
    if (d.max_text_bytes == 0u) d.max_text_bytes = kDefaultMaxTextBytes;
    if (d.max_state_bytes == 0u) d.max_state_bytes = kDefaultMaxStateBytes;
    if (!context || d.memory_limit_bytes < 512u * 1024u ||
        d.memory_limit_bytes > 256u * 1024u * 1024u || d.max_stack_bytes < 16384u ||
        d.max_stack_bytes > 512u * 1024u || !std::isfinite(d.max_tick_ms) || d.max_tick_ms <= 0.f ||
        d.max_tick_ms > kMaxTickMsHardCap || !d.max_nodes || d.max_nodes > kHardMaxNodes ||
        d.max_text_bytes > kHardMaxTextBytes ||
        d.max_state_bytes < 1024u || d.max_state_bytes > kHardMaxStateBytes) {
        return nullptr;
    }

    auto* storage = static_cast<SurfaceStorage*>(SDL_calloc(1u, sizeof(SurfaceStorage)));
    if (!storage) return nullptr;
    InlaySurface* s = &storage->pub;
    s->etch = context;
    s->desc = d;
    s->frequency = double(SDL_GetPerformanceFrequency());
    storage->last_hmr_check_ms = -1000.0;
    storage->inspector_selected_node = INLAY_UI_NONE;
    storage->inspector_hovered_node = INLAY_UI_NONE;
    storage->inspector_pick_down_node = INLAY_UI_NONE;
    storage->i18n = inlay_i18n_create();
    inlay_ui_sync_surface_i18n_locale(s);

    const uint32_t init_nodes = d.max_nodes < 256u ? d.max_nodes : 256u;
    const uint32_t init_text = d.max_text_bytes < kInitTextBytes ? d.max_text_bytes : kInitTextBytes;
    s->tree.nodes = static_cast<InlayUiNode*>(SDL_calloc(init_nodes, sizeof(InlayUiNode)));
    s->tree.styles = static_cast<NodeStyle*>(SDL_calloc(init_nodes, sizeof(NodeStyle)));
    s->tree.node_extra_idx = static_cast<uint32_t*>(SDL_malloc(size_t(init_nodes) * sizeof(uint32_t)));
    if (s->tree.node_extra_idx) {
        for (uint32_t i = 0u; i < init_nodes; ++i) s->tree.node_extra_idx[i] = INLAY_UI_NONE;
    }
    storage->node_drawn_ids = static_cast<uint32_t*>(SDL_calloc(init_nodes, sizeof(uint32_t)));
    storage->node_drawn_cap = storage->node_drawn_ids ? init_nodes : 0u;
    s->tree.node_capacity = init_nodes;

    const bool text_ok = inlay_grow_pod(s->tree.text, s->tree.text_capacity, init_text, init_text, d.max_text_bytes);
    const bool scratch_ok = ensure_json_scratch(s, 4096u);
    s->runtime = JS_NewRuntime();
    if (!s->tree.nodes || !s->tree.styles || !s->tree.node_extra_idx || !storage->node_drawn_ids || !text_ok || !s->tree.text ||
        !scratch_ok || !s->json_scratch || !s->runtime || !save_state(s, "{}", 2u)) {
        inlay_surface_destroy(s);
        return nullptr;
    }
    JS_SetMemoryLimit(s->runtime, d.memory_limit_bytes);
    JS_SetMaxStackSize(s->runtime, d.max_stack_bytes);
    JS_SetInterruptHandler(s->runtime, interrupt, s);
    JS_SetHostPromiseRejectionTracker(s->runtime, inlay_ui_rejection_tracker, s);
    s->js = JS_NewContext(s->runtime);
    if (!s->js) {
        inlay_surface_destroy(s);
        return nullptr;
    }
    JS_SetContextOpaque(s->js, s);
    storage->atom_memo_key = JS_NewAtom(s->js, "__memoKey");
    storage->atom_memo_rev = JS_NewAtom(s->js, "__memoRev");
    storage->atom_eb_key = JS_NewAtom(s->js, "__ebKey");
    return s;
}

INLAY_API void inlay_surface_destroy(InlaySurface* s) {
    if (!s) return;
    auto* storage = ext(s);
    SDL_free(s->actions);
    SDL_free(s->slots);
    SDL_free(s->content);
    SDL_free(s->terminals);
    SDL_free(storage->command_names);
    for (uint32_t i = 0u; i < storage->ls_count; ++i) {
        SDL_free(storage->ls_entries[i].key);
        SDL_free(storage->ls_entries[i].value);
    }
    SDL_free(storage->ls_entries);
    for (uint32_t i = 0u; i < storage->module_count; ++i) {
        SDL_free(storage->modules[i].source);
    }
    SDL_free(storage->modules);
    clear_context(s);
    SDL_free(storage->action_policies);
    SDL_free(storage->async_actions);
    SDL_free(storage->async_action_names);
    SDL_free(storage->bootstrap_bc);
    SDL_free(storage->bootstrap_globals_bc);
    if (s->runtime) JS_FreeRuntime(s->runtime);
    inlay_ui_destroy_transient_state(s);
    SDL_free(s->cls_cache);
    SDL_free(s->cls_cache_strs);
    SDL_free(s->jsx_buf);
    SDL_free(s->json_scratch);
    SDL_free(s->edit_buffer);
    inlay_ui_inspector_clear_console(s);
    inlay_ui_strings_free(storage->ui_strings);
    inlay_i18n_destroy(storage->i18n);
    inlay_i18n_destroy(storage->host_i18n);
    SDL_free(storage->registered_fonts);
    SDL_free(storage->bundle_fonts);
    SDL_free(storage->active_bundle_font_slots);
    SDL_free(storage->free_bundle_font_slots);
    inlay_ui_free_bundle_assets(s->etch, storage->bundle_assets);
    SDL_free(storage);
}

INLAY_API bool inlay_surface_set_script(InlaySurface* s, EtchStr script) {
    if (!s || s->running || s->drawing || (!script.chars && script.length) ||
        script.length > kMaxScriptBytes) {
        return false;
    }
    return inlay_ui_load_script(s, script, false);
}

INLAY_API void inlay_surface_trim_memory(InlaySurface* s, bool aggressive) {
    if (!s || s->running || s->drawing) return;
    if (aggressive) {
        inlay_ui_clear_memo_cache(s);
        auto* storage = ext(s);
        SDL_free(storage->memo_cache);
        storage->memo_cache = nullptr;
        storage->memo_cache_cap = 0u;
        inlay_ui_free_content_widget_caches(s);
        inlay_ui_free_svg_icon_cache(s);
        inlay_ui_trim_bundle_textures(s);
        SDL_free(s->jsx_buf);
        s->jsx_buf = nullptr;
        s->jsx_cap = 0u;
        etch_request_redraw(s->etch);
    } else {
        inlay_ui_trim_document_cache(s);
    }
    if (s->runtime) JS_RunGC(s->runtime);
}

INLAY_API bool inlay_surface_set_state_json(InlaySurface* s, EtchStr json) {
    if (!s || !json.chars || !json.length) return false;
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (json.length > limit) return false;
    if (!s->js) return false;
    const JSValue parsed = parse_json(s, json);
    if (JS_IsException(parsed)) {
        const JSValue exception = JS_GetException(s->js);
        JS_FreeValue(s->js, exception);
        record_error(s, "Invalid state JSON");
        return false;
    }
    JS_FreeValue(s->js, parsed);
    if (!save_state(s, json.chars, json.length)) return false;
    s->pending_state = true;
    s->state_dirty = false;
    etch_request_redraw(s->etch);
    return s->running || s->drawing || !s->loaded ? true : run_update(s, {}, {});
}

INLAY_API EtchStr inlay_surface_state_json(const InlaySurface* s) {
    if (!s) return {};
    if (s->state_dirty) sync_state_json(const_cast<InlaySurface*>(s));
    return EtchStr{s->state, s->state_size, false};
}


INLAY_API uint64_t inlay_surface_memo_reused_nodes(const InlaySurface* s) {
    return s ? s->memo_reused_nodes : 0u;
}


INLAY_API bool inlay_surface_dispatch(InlaySurface* s, EtchStr name, EtchStr payload) {
    if (!s || !s->js || !s->loaded || s->running || s->drawing || !name.chars || !name.length ||
        name.length >= 64u || !payload.chars || !payload.length) {
        return false;
    }
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (payload.length > limit) return false;
    return run_update(s, name, payload);
}


INLAY_API void inlay_surface_view(InlaySurface* s, const InlaySurfaceViewDesc* input_in) {
    InlaySurfaceViewDesc input = inlay_surface_view_desc_default();
    if (!s || !inlay_read_abi_struct(input_in, &input) || !input.id ||
        !std::isfinite(input.width_px) || !std::isfinite(input.height_px) ||
        etch_current_context() != s->etch || !etch_frame_in_progress(s->etch) ||
        s->running || s->drawing) {
        return;
    }
    ++s->frame_counter;
    ext(s)->last_view_id = input.id;

    const double current = inlay_ui_now_ms(s);
    if (s->path[0] && (current - ext(s)->last_hmr_check_ms) >= kHmrViewPollIntervalMs) {
        inlay_surface_poll_hmr(s);
    }
    if (s->pending_state && s->loaded && !s->stats.has_error) run_update(s, {}, {});
    if (ext(s)->pending_effects) inlay_ui_run_post_layout_effects(s);

    // Async native file/folder/save dialog completion bridge.
    if (s->loaded && !s->stats.has_error) {
        bool any_dialog_pending = false;
        uint32_t failed_tag = 0u;
        for (const auto& pd : ext(s)->pending_dialogs) {
            if (!pd.active) continue;
            any_dialog_pending = true;
            if (pd.start_failed) {
                failed_tag = pd.tag;
                break;
            }
        }
        if (any_dialog_pending) {
            char dscratch[8192];
            EtchArena darena = etch_arena_from_buffer(dscratch, sizeof(dscratch));
            EtchFileDialogResult dres{};
            if (failed_tag) {
                dres.ready = dres.cancelled = dres.error = true;
                dres.request_tag = failed_tag;
            } else {
                dres = etch_poll_file_dialog(s->etch, &darena);
            }
            if (dres.ready) {
                for (auto& pd : ext(s)->pending_dialogs) {
                    if (!pd.active || pd.tag != dres.request_tag) continue;
                    const JSValue resolve_fn = pd.settle[0];
                    const JSValue reject_fn = pd.settle[1];
                    pd = {};
                    const uint64_t start = SDL_GetPerformanceCounter();
                    begin_tick(s);
                    JSValue obj = JS_NewObject(s->js);
                    JS_SetPropertyStr(s->js, obj, "cancelled", JS_NewBool(s->js, dres.cancelled));
                    JS_SetPropertyStr(s->js, obj, "error", JS_NewBool(s->js, dres.error));
                    if (!failed_tag) {
                        JS_SetPropertyStr(s->js, obj, "selectedFilter", JS_NewInt32(s->js, dres.selected_filter));
                    }
                    const JSValue parr = JS_NewArray(s->js);
                    for (uint32_t pi = 0u; pi < dres.path_count; ++pi) {
                        JS_SetPropertyUint32(s->js, parr, pi,
                            JS_NewStringLen(s->js, dres.paths[pi].chars ? dres.paths[pi].chars : "", dres.paths[pi].length));
                    }
                    JS_SetPropertyStr(s->js, obj, "paths", parr);
                    const JSValue call_r = JS_Call(s->js, resolve_fn, JS_UNDEFINED, 1, &obj);
                    JS_FreeValue(s->js, call_r);
                    JS_FreeValue(s->js, obj);
                    JS_FreeValue(s->js, resolve_fn);
                    JS_FreeValue(s->js, reject_fn);
                    if (!JS_HasException(s->js)) rebuild(s, false);
                    inlay_ui_finish_tick_ex(s, start, true);
                    etch_request_redraw(s->etch);
                    break;
                }
            }
        }
    }

    // Command registry triggered-command dispatch -> global onCommand(id, state).
    if (s->loaded && !s->stats.has_error) {
        auto* stg = ext(s);
        uint32_t trig[8] = {};
        uint32_t trig_n = 0u;
        for (uint32_t pi = 0u; pi < stg->pending_cmd_count && trig_n < 8u; ++pi) {
            trig[trig_n++] = stg->pending_cmds[pi];
        }
        stg->pending_cmd_count = 0u;
        while (trig_n < 8u) {
            const uint32_t cid = etch_poll_triggered_command(s->etch);
            if (!cid) break;
            trig[trig_n++] = cid;
        }
        if (trig_n > 0u) {
            const uint64_t start = SDL_GetPerformanceCounter();
            begin_tick(s);
            const JSValue global = JS_GetGlobalObject(s->js);
            const JSValue cmd_fn = JS_GetPropertyStr(s->js, global, "onCommand");
            if (JS_IsFunction(s->js, cmd_fn)) {
                for (uint32_t ti = 0u; ti < trig_n && !JS_HasException(s->js); ++ti) {
                    JSValue id_arg = JS_NewUint32(s->js, trig[ti]);
                    for (uint32_t ni = 0u; ni < stg->command_name_count; ++ni) {
                        if (stg->command_names[ni].id == trig[ti]) {
                            JS_FreeValue(s->js, id_arg);
                            id_arg = JS_NewString(s->js, stg->command_names[ni].name);
                            break;
                        }
                    }
                    JSValue args[2] = {id_arg, JS_GetPropertyStr(s->js, global, "state")};
                    const JSValue res = JS_Call(s->js, cmd_fn, global, 2, args);
                    JS_FreeValue(s->js, res);
                    JS_FreeValue(s->js, args[0]);
                    JS_FreeValue(s->js, args[1]);
                }
            }
            JS_FreeValue(s->js, cmd_fn);
            JS_FreeValue(s->js, global);
            if (!JS_HasException(s->js)) rebuild(s, false);
            inlay_ui_finish_tick_ex(s, start, true);
            etch_request_redraw(s->etch);
        }
    }

    struct DueTimer { uint32_t slot, id; };
    DueTimer stack_due[kTimerInlineDue];
    DueTimer* due = stack_due;
    uint32_t due_count = 0u;
    if (s->loaded && !s->stats.has_error) {
        const auto is_due = [current](const TimerEntry& timer) noexcept {
            return !JS_IsUndefined(timer.function) && (timer.is_raf || timer.due <= current);
        };
        for (uint32_t ti = 0u; ti < s->timer_cap; ++ti) {
            const auto& timer = s->timers[ti];
            if (!is_due(timer)) continue;
            if (due_count == kTimerInlineDue) {
                uint32_t needed = due_count + 1u;
                for (uint32_t j = ti + 1u; j < s->timer_cap; ++j) needed += is_due(s->timers[j]);
                auto* expanded = static_cast<DueTimer*>(
                    etch_frame_arena_alloc(s->etch, size_t(needed) * sizeof(DueTimer), alignof(DueTimer)));
                if (!expanded) break;
                due = expanded;
                std::memcpy(due, stack_due, sizeof(stack_due));
            }
            due[due_count++] = {ti, timer.id};
        }
    }
    if (due_count) {
        const uint64_t start = SDL_GetPerformanceCounter();
        begin_tick(s);
        for (uint32_t di = 0u; di < due_count; ++di) {
            if (s->timed_out || (s->deadline && SDL_GetPerformanceCounter() >= s->deadline)) { s->timed_out = true; break; }
            auto& timer = s->timers[due[di].slot];
            if (timer.id != due[di].id || JS_IsUndefined(timer.function)) continue;
            const bool raf = timer.is_raf;
            const double interval = timer.interval_ms;
            JSValue function = timer.function;
            JSValue targs = timer.args;
            if (interval > 0.0 && !raf) {
                function = JS_DupValue(s->js, function);
                targs = JS_DupValue(s->js, targs);
                timer.due = current + interval;
            } else {
                timer = {};
                timer.function = JS_UNDEFINED;
                timer.args = JS_UNDEFINED;
            }
            JSValue result = JS_UNDEFINED;
            if (raf) {
                JSValue ts = JS_NewFloat64(s->js, current);
                result = JS_Call(s->js, function, JS_UNDEFINED, 1, &ts);
                JS_FreeValue(s->js, ts);
            } else if (JS_IsArray(targs)) {
                const JSValue lv = JS_GetPropertyStr(s->js, targs, "length");
                uint32_t ac = 0u;
                (void)JS_ToUint32(s->js, &ac, lv);
                JS_FreeValue(s->js, lv);
                if (ac > 64u) ac = 64u;
                JSValue stack_a[16];
                JSValue* av = ac <= 16u ? stack_a : static_cast<JSValue*>(SDL_malloc(size_t(ac) * sizeof(JSValue)));
                if (av) {
                    for (uint32_t ai = 0u; ai < ac; ++ai) av[ai] = JS_GetPropertyUint32(s->js, targs, ai);
                    result = JS_Call(s->js, function, JS_UNDEFINED, static_cast<int>(ac), av);
                    for (uint32_t ai = 0u; ai < ac; ++ai) JS_FreeValue(s->js, av[ai]);
                    if (av != stack_a) SDL_free(av);
                } else {
                    result = JS_ThrowOutOfMemory(s->js);
                }
            } else {
                result = JS_Call(s->js, function, JS_UNDEFINED, 0, nullptr);
            }
            JS_FreeValue(s->js, result);
            JS_FreeValue(s->js, targs);
            JS_FreeValue(s->js, function);
            if (JS_HasException(s->js) && !inlay_ui_isolate_timer_exception(s)) break;
        }
        if (!JS_HasException(s->js) && !s->timed_out) rebuild(s, false);
        inlay_ui_finish_tick_ex(s, start, true);
        etch_request_redraw(s->etch);
    }
    if (inlay_surface_next_timer_ms(s) == 0) etch_request_redraw(s->etch);

    {
        float eff_view_w = input.width_px;
        if (eff_view_w <= 0.f) {
            const EtchRect prev_b = etch_element_bounds(input.id);
            if (prev_b.w > 0.f) eff_view_w = prev_b.w;
        }
        if (eff_view_w > 0.f) {
            const bool had_width = ext(s)->has_view_width;
            const float prev_view_w = s->last_view_width_px;
            const uint8_t prev_bp = responsive_width_bucket(prev_view_w);
            const uint8_t next_bp = responsive_width_bucket(eff_view_w);
            s->last_view_width_px = eff_view_w;
            s->current_container_width_px = eff_view_w;
            ext(s)->has_view_width = true;
            if (s->tree.uses_responsive_cls && (!had_width || prev_bp != next_bp) &&
                s->js && s->loaded && !s->stats.has_error) {
                run_update(s, {}, {});
            } else if (ext(s)->container_width_count > 0u &&
                       (!had_width || std::fabs(eff_view_w - prev_view_w) > 0.5f)) {
                etch_request_redraw(s->etch);
            }
        } else if (s->tree.uses_responsive_cls && !ext(s)->has_view_width) {
            etch_request_redraw(s->etch);
        }
    }

    const auto changed = [](EtchSafeAreaInsets a, EtchSafeAreaInsets b) noexcept {
        return a.top != b.top || a.right != b.right || a.bottom != b.bottom || a.left != b.left;
    };
    if (s->loaded && !s->stats.has_error &&
        (((s->reads_mobile_insets & kReadsSafeArea) &&
          changed(s->last_safe_area, etch_window_safe_area_insets(s->etch, nullptr))) ||
         ((s->reads_mobile_insets & kReadsKeyboardInset) &&
          changed(s->last_keyboard_inset, etch_window_keyboard_insets(s->etch, nullptr))) ||
         inlay_ui_check_system_prefs_changed(s))) {
        run_update(s, {}, {});
    }

    const EtchTheme theme = etch_get_theme(s->etch);
    auto box = etch_box_desc_default();
    box.id = input.id;
    box.axis = ETCH_AXIS_COL;
    box.width = input.width_px > 0.f ? etch_sizing_fixed(input.width_px) : etch_sizing_grow(0.f, 0.f);
    box.height = input.height_px > 0.f ? etch_sizing_fixed(input.height_px) : etch_sizing_grow(0.f, 0.f);
    box.clip_children = true;
    etch_begin_box(&box);

    WidgetEvents events = {};
    {
        auto* stg = ext(s);
        const uint32_t need = s->tree.node_capacity > s->tree.node_count ? s->tree.node_capacity : s->tree.node_count;
        if (need > stg->node_drawn_cap) {
            if (inlay_grow_pod(stg->node_drawn_ids, stg->node_drawn_cap, need, 256u, s->desc.max_nodes)) {
                std::memset(stg->node_drawn_ids, 0, size_t(stg->node_drawn_cap) * sizeof(uint32_t));
            }
        }
        if (stg->node_drawn_ids && s->tree.node_count > 0u) {
            const uint32_t clear_n = s->tree.node_count <= stg->node_drawn_cap ? s->tree.node_count : stg->node_drawn_cap;
            std::memset(stg->node_drawn_ids, 0, size_t(clear_n) * sizeof(uint32_t));
        }
    }
    if (s->stats.has_error) {
        inlay_ui_draw_error_card(s, theme, s->error, false);
    } else {
        if (ext(s)->reload_error || ext(s)->runtime_error) inlay_ui_draw_error_card(s, theme, s->error, true);
        if (s->tree.node_count > 0u) {
            inlay_ui_prepare_vlist_cache(s);
            s->drawing = true;
            s->draw_parent_col = true;
            ext(s)->child_consumed_mask = 0u;
            ext(s)->child_bubbled_mask = 0u;
            ext(s)->draw_path_id = 0u;
            ext(s)->draw_eb_key = {};
            ext(s)->event_eb_tag_count = 0u;
            ext(s)->needs_container_rebuild = false;
            ext(s)->form_field_pool_used = 0u;
            ext(s)->safe_area_top_depth = 0u;
            ext(s)->draw_is_rtl = inlay_ui_effective_is_rtl(s);
            inlay_ui_draw_node(s, 0u, input.id, theme, &events);
            s->drawing = false;
            ext(s)->drawn_tree_rev = s->tree_revision;
            ext(s)->drawn_frame = s->frame_counter;
        }
    }
    etch_end_box();
    if (ext(s)->pending_effects) {
        if (ext(s)->drawn_tree_rev >= ext(s)->pending_effects_tree_rev) {
            if (ext(s)->effect_layout_marker_id == 0u) {
                uint32_t mid = etch_id_index(etch_id("__inlay_fx_layout"), ++ext(s)->effect_layout_epoch);
                if (mid == 0u) mid = 1u;
                ext(s)->effect_layout_marker_id = mid;
            }
            auto mbox = etch_box_desc_default();
            mbox.id = ext(s)->effect_layout_marker_id;
            mbox.attach_to = ETCH_ATTACH_ROOT;
            mbox.width = etch_sizing_fixed(1.f);
            mbox.height = etch_sizing_fixed(1.f);
            mbox.pointer_passthrough = true;
            mbox.hitbox_behavior = ETCH_HITBOX_PASSTHROUGH;
            etch_box(&mbox);
        }
        etch_request_redraw(s->etch);
    }

    if (!ext(s)->inspector_pick_mode && etch_back_button_pressed(s->etch)) {
        if (events.has_overlay_back && etch_consume_back_button(s->etch)) {
            if (events.overlay_select_id) {
                auto* select = inlay_ui_find_or_add_select_state(s, events.overlay_select_id);
                if (select) select->open = false;
                etch_request_redraw(s->etch);
            }
            const auto& back = events.overlay_back;
            inlay_ui_queue_event(s, &events, back.name, back.handler, back.payload);
        } else if (events.has_navigation_back && etch_consume_back_button(s->etch)) {
            const auto& back = events.navigation_back;
            inlay_ui_queue_event(s, &events, back.name, back.handler, back.payload);
        }
    }
    const bool dispatch_back = !ext(s)->inspector_pick_mode && s->back_handler_count &&
        !s->stats.has_error && etch_back_button_pressed(s->etch);
    inlay_ui_trim_document_cache(s);
    const WidgetEvent* dispatch_first = ext(s)->inspector_pick_mode ? nullptr : events.first;
    if ((dispatch_first || dispatch_back || s->pending_state || events.vlist_refill || ext(s)->needs_container_rebuild) &&
        s->js && s->loaded && !s->running) {
        ext(s)->needs_container_rebuild = false;
        run_batch(s, dispatch_first, dispatch_back);
    }
}

INLAY_API int32_t inlay_surface_next_timer_ms(const InlaySurface* s) {
    if (!s || !s->loaded || s->stats.has_error) return -1;
    if (ext(s)->pending_effects) return 0;
    bool has = false;
    double soonest = 0.0;
    for (uint32_t ti = 0u; ti < s->timer_cap; ++ti) {
        const auto& timer = s->timers[ti];
        if (JS_IsUndefined(timer.function)) continue;
        if (timer.is_raf) return 0;
        if (!has || timer.due < soonest) {
            soonest = timer.due;
            has = true;
        }
    }
    if (!has) return -1;
    const double rem = soonest - inlay_ui_now_ms(s);
    if (rem <= 0.0) return 0;
    const double ceiled = std::ceil(rem);
    return ceiled >= double(INT32_MAX) ? INT32_MAX : static_cast<int32_t>(ceiled);
}

INLAY_API InlaySurfaceStats inlay_surface_stats(const InlaySurface* s) {
    if (!s) return {};
    InlaySurfaceStats result = s->stats;
    result.cached_documents = s->doc_cache_count;
    result.has_error |= (ext(s)->reload_error || ext(s)->runtime_error);
    return result;
}

INLAY_API EtchStr inlay_surface_error(const InlaySurface* s) {
    if (!s) return {};
    return (s->stats.has_error || ext(s)->reload_error || ext(s)->runtime_error)
        ? EtchStr{s->error, static_cast<uint32_t>(std::strlen(s->error)), true} : EtchStr{};
}

INLAY_API const InlayUiNode* inlay_surface_nodes(const InlaySurface* s, uint32_t* count) {
    if (count) *count = s ? s->tree.node_count : 0u;
    return s ? s->tree.nodes : nullptr;
}
} // extern "C"
#else
extern "C" {
INLAY_API InlaySurface* inlay_surface_create(EtchContext*, const InlaySurfaceDesc*) { return nullptr; }
INLAY_API void inlay_surface_destroy(InlaySurface*) {}
INLAY_API bool inlay_surface_set_script(InlaySurface*, EtchStr) { return false; }
INLAY_API bool inlay_surface_load_bundle(InlaySurface*, const void*, size_t) { return false; }
INLAY_API bool inlay_surface_load_bundle_file(InlaySurface*, const char*) { return false; }
INLAY_API void inlay_surface_trim_memory(InlaySurface*, bool) {}
INLAY_API uint32_t inlay_transpile_tsx(EtchStr, EtchStr, char*, uint32_t, char* err, uint32_t cap) {
    if (err && cap) {
        constexpr char msg[] = "Script support is disabled";
        const size_t n = cap < sizeof(msg) ? cap - 1u : sizeof(msg) - 1u;
        std::memcpy(err, msg, n);
        err[n] = '\0';
    }
    return UINT32_MAX;
}
INLAY_API bool inlay_surface_set_state_json(InlaySurface*, EtchStr) { return false; }
INLAY_API EtchStr inlay_surface_state_json(const InlaySurface*) { return {}; }
INLAY_API bool inlay_surface_bind_action(InlaySurface*, EtchStr, InlayActionFn, void*) { return false; }
INLAY_API bool inlay_surface_allow_async_action(InlaySurface*, EtchStr) { return false; }
INLAY_API InlayAsyncActionEvent inlay_surface_poll_async_action(InlaySurface*) {
    return {sizeof(InlayAsyncActionEvent), INLAY_ASYNC_ACTION_NONE, 0u, {}, {}};
}
INLAY_API bool inlay_surface_complete_async_action(InlaySurface*, uint32_t, bool, EtchStr) { return false; }
INLAY_API void inlay_surface_close_async_actions(InlaySurface*) {}
INLAY_API bool inlay_surface_bind_slot(InlaySurface*, EtchStr, InlaySlotRenderFn, void*) { return false; }
INLAY_API bool inlay_surface_bind_slot_ex(InlaySurface*, EtchStr, InlaySlotRenderFn, InlaySlotMeasureFn,
                                          EtchA11yRole, EtchStr, void*) { return false; }
INLAY_API bool inlay_surface_set_action_policy(InlaySurface*, EtchStr, const InlayActionPolicy*) { return false; }
INLAY_API void inlay_surface_set_action_audit_hook(InlaySurface*, InlayActionAuditFn, void*) {}
INLAY_API bool inlay_surface_bind_model(InlaySurface*, EtchStr, InlayModel*) { return false; }
INLAY_API uint64_t inlay_surface_memo_reused_nodes(const InlaySurface*) { return 0u; }
INLAY_API uint32_t inlay_surface_export_dts(const InlaySurface*, char* out_buf, uint32_t cap) {
    if (out_buf && cap > 0u) out_buf[0] = '\0';
    return 0u;
}
INLAY_API bool inlay_surface_bind_document(InlaySurface*, EtchStr, InlayDoc*) { return false; }
INLAY_API bool inlay_surface_bind_text_buffer(InlaySurface*, EtchStr, EtchTextBuffer*) { return false; }
INLAY_API bool inlay_surface_bind_terminal(InlaySurface*, EtchStr, InlayTerminalReadFn, void*) { return false; }
INLAY_API bool inlay_surface_bind_portal(InlaySurface*, EtchStr, InlayPortal*) { return false; }
INLAY_API void inlay_surface_set_console_callback(InlaySurface*, InlayConsoleFn, void*) {}
INLAY_API void inlay_surface_set_storage_hooks(InlaySurface*, InlayStorageGetFn, InlayStorageSetFn, InlayStorageRemoveFn, void*) {}
INLAY_API void inlay_surface_set_storage_hooks_ex(InlaySurface*, InlayStorageGetFn, InlayStorageSetFn, InlayStorageRemoveFn, InlayStorageKeysFn, void*) {}
INLAY_API void inlay_surface_set_code_tokenizer(InlaySurface*, EtchSyntaxTokenizeFn, void*) {}
INLAY_API void inlay_surface_set_doc_hooks(InlaySurface*, InlayCodeHighlightFn, void*,
                                           InlayCustomFenceEstimateFn, InlayCustomFenceRenderFn, void*) {}
INLAY_API bool inlay_surface_register_module(InlaySurface*, EtchStr, EtchStr) { return false; }
INLAY_API bool inlay_surface_unregister_module(InlaySurface*, EtchStr) { return false; }
INLAY_API bool inlay_surface_set_image_resolver(InlaySurface*, InlayImageResolverFn, void*) { return false; }
INLAY_API bool inlay_surface_dispatch(InlaySurface*, EtchStr, EtchStr) { return false; }
INLAY_API bool inlay_surface_enable_hmr(InlaySurface*, const char*) { return false; }
INLAY_API bool inlay_surface_poll_hmr(InlaySurface*) { return false; }
INLAY_API void inlay_surface_view(InlaySurface*, const InlaySurfaceViewDesc*) {}
INLAY_API int32_t inlay_surface_next_timer_ms(const InlaySurface*) { return -1; }
INLAY_API InlaySurfaceStats inlay_surface_stats(const InlaySurface*) { return {}; }
INLAY_API EtchStr inlay_surface_error(const InlaySurface*) { return {}; }
INLAY_API const InlayUiNode* inlay_surface_nodes(const InlaySurface*, uint32_t* count) {
    if (count) *count = 0u;
    return nullptr;
}
} // extern "C"
#endif

