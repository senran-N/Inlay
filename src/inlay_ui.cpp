#include "inlay_ui_internal.h"
#include <cstring>

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include "inlay_ui_builtins.h"
#include <algorithm>
#include <array>
#include <span>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }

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
#define INLAY_CHOICE(name, wire, kind, handler) case INLAY_UI_##kind:
        INLAY_CHOICE_COMPONENTS(INLAY_CHOICE)
#undef INLAY_CHOICE
        case INLAY_UI_CALENDAR:
        case INLAY_UI_DATE_PICKER:
        case INLAY_UI_TIME_FIELD:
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
        case INLAY_UI_SORTABLE:
        case INLAY_UI_SORTABLE_ITEM:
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
            const char* p = s->tree.item_pool[i].label.chars;
            if (p >= old_base && p < old_end) {
                s->tree.item_pool[i].label.chars = s->tree.text + (p - old_base);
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

static bool read_choice_number(InlaySurface* s, JSValueConst v, const char* name, double* out) noexcept {
    constexpr double kMaxSafeChoiceNum = 9007199254740991.0;
    if (!JS_IsNumber(v)) {
        JS_ThrowTypeError(s->js, "Invalid UI numeric property: %s", name);
        return false;
    }
    double d = 0.0;
    if (JS_ToFloat64(s->js, &d, v) < 0 || !std::isfinite(d) || std::fabs(d) > kMaxSafeChoiceNum) {
        JS_ThrowTypeError(s->js, "Invalid UI numeric property: %s", name);
        return false;
    }
    if (d == 0.0) d = 0.0;
    *out = d;
    return true;
}

static void store_choice_number(InlaySurface* s, NodeStyle& st, double d) noexcept {
    bool stored = false;
    if (auto* c = inlay_ui_ensure_cold(s, st)) {
        c->value_num = d;
        c->cflags2 |= Cf2HasValueNum;
        stored = true;
    }
    if (std::trunc(d) == d && d >= double(INT32_MIN) && d <= double(INT32_MAX)) {
        st.int_value = static_cast<int32_t>(d);
        stored = true;
    }
    if (stored) st.flags2 |= Nf2HasValue;
}

static void parse_value_str_or_num(InlaySurface* s, JSValueConst props, NodeStyle& st) noexcept {
    const JSValue vv = JS_GetPropertyStr(s->js, props, "value");
    if (JS_IsString(vv)) {
        const TextSlice sl = inlay_ui_copy_text_slice(s, vv);
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->value_str = sl;
            c->cflags2 |= Cf2HasValueStr;
        }
    } else if (!JS_IsUndefined(vv) && !JS_IsNull(vv)) {
        double num = 0.0;
        if (read_choice_number(s, vv, "value", &num)) {
            store_choice_number(s, st, num);
        }
    }
    JS_FreeValue(s->js, vv);
}

// An omitted Option value is its source ordinal. A numeric sibling claiming
// that ordinal would make a controlled update select a different option.
static void check_option_ordinals(InlaySurface* s, uint32_t parent) {
    const uint32_t first = s->tree.nodes[parent].first_child;
    uint32_t count = 0;
    bool numeric = false, implicit = false;
    for (auto i = first; i != INLAY_UI_NONE; i = s->tree.nodes[i].next_sibling) {
        if (s->tree.nodes[i].kind != INLAY_UI_OPTION) continue;
        ++count;
        const auto& st = s->tree.styles[i];
        const auto* cold = inlay_ui_get_cold(s, st);
        if (cold && (cold->cflags2 & Cf2HasValueStr)) continue;
        if (inlay_ui_choice_number(s, st, nullptr)) numeric = true;
        else implicit = true;
    }
    if (!numeric || !implicit) return;
    auto* slots = static_cast<uint8_t*>(js_mallocz(s->js, count));
    if (!slots) return;
    uint32_t ordinal = 0;
    for (auto i = first; i != INLAY_UI_NONE; i = s->tree.nodes[i].next_sibling) {
        if (s->tree.nodes[i].kind != INLAY_UI_OPTION) continue;
        const auto& st = s->tree.styles[i];
        const auto* cold = inlay_ui_get_cold(s, st);
        const uint32_t index = ordinal++;
        if (cold && (cold->cflags2 & Cf2HasValueStr)) continue;
        double value = 0;
        const bool explicit_value = inlay_ui_choice_number(s, st, &value);
        if (explicit_value && (value < 0 || value >= count || value != std::trunc(value))) continue;
        const uint32_t slot = explicit_value ? uint32_t(value) : index;
        slots[slot] |= explicit_value ? 1u : 2u;
        if (slots[slot] == 3) {
            JS_ThrowTypeError(s->js, "Option value %u conflicts with an implicit index; assign unique values", slot);
            break;
        }
    }
    js_free(s->js, slots);
}

static void parse_keyed_str_or_num_value(InlaySurface* s, JSValueConst props, NodeStyle& st,
                                         const char* const str_keys[3],
                                         const char* const num_keys[3]) noexcept {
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
        for (int vi = 0; vi < 3; ++vi) {
            const JSValue vv = JS_GetPropertyStr(s->js, props, num_keys[vi]);
            if (JS_IsUndefined(vv) || JS_IsNull(vv)) {
                JS_FreeValue(s->js, vv);
                continue;
            }
            double num = 0.0;
            const bool ok = read_choice_number(s, vv, num_keys[vi], &num);
            JS_FreeValue(s->js, vv);
            if (ok) store_choice_number(s, st, num);
            break;
        }
    }
}

template <typename Fn>
bool peek_str_prop(InlaySurface* s, JSValueConst object, const char* name, Fn&& fn) {
    const JSValue v = JS_GetPropertyStr(s->js, object, name);
    if (JS_IsUndefined(v) || JS_IsNull(v) || inlay_ui_is_reactive_value(s, v)) {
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

bool parse_control_choice(InlaySurface* s, JSValueConst props, const char* name,
                          std::span<const inlay_builtin::Choice> entries, uint8_t& out) {
    return peek_str_prop(s, props, name, [&](const char* text, size_t length) {
        for (const auto& entry : entries) {
            if (!inlay_ui_str_eq(text, length, entry.name)) continue;
            out = entry.value;
            return true;
        }
        JS_ThrowTypeError(s->js, "unsupported %s '%s'", name, text);
        return false;
    });
}

bool parse_color_prop(InlaySurface* s, JSValueConst obj, const char* name, ColorRef* out) {
    return peek_str_prop(s, obj, name, [&](const char* chars, size_t len) noexcept {
        const ColorRef c = inlay_ui_parse_color(chars, len);
        if (!c.set) return false;
        *out = c;
        return true;
    });
}

template <typename T>
bool read_float_val(InlaySurface* s, JSValueConst v, const char* name, T* out,
                    double min_v, double max_v, bool unbounded = false) {
    double value = 0.0;
    if (JS_ToFloat64(s->js, &value, v) < 0) return false;
    const float narrowed = static_cast<float>(value);
    if (!std::isfinite(value) || !std::isfinite(narrowed) ||
        (!unbounded && (value < min_v || value > max_v))) {
        JS_ThrowTypeError(s->js, "Invalid UI numeric property: %s", name);
        return false;
    }
    *out = static_cast<T>(value);
    return true;
}

template <typename T>
bool read_number_prop(InlaySurface* s, JSValueConst obj, const char* name, T* out,
                      bool unbounded, double min_v = -1.0, double max_v = 16384.0) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v) || inlay_ui_is_reactive_value(s, v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    const bool ok = read_float_val(s, v, name, out, min_v, max_v, unbounded);
    JS_FreeValue(s->js, v);
    return ok;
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
    if (JS_IsUndefined(v) || JS_IsNull(v) || inlay_ui_is_reactive_value(s, v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    const bool ok = inlay_ui_parse_sizing_value(s, v, name, out_kind, out_val, io_flags2, explicit_bit, true);
    JS_FreeValue(s->js, v);
    return ok;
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
    JSValue v = JS_GetPropertyStr(s->js, props, "radius");
    if (JS_IsUndefined(v)) v = JS_GetPropertyStr(s->js, props, "cornerRadius");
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

void parse_items_prop(InlaySurface* s, JSValueConst props, const char* component,
                      NodeStyle& st) {
    const JSValue arr = JS_GetPropertyStr(s->js, props, "items");
    if (JS_IsArray(arr)) {
        const JSValue lv = JS_GetPropertyStr(s->js, arr, "length");
        uint32_t count = 0u;
        JS_ToUint32(s->js, &count, lv);
        JS_FreeValue(s->js, lv);
        if (count > kMaxChoiceItems) {
            JS_ThrowRangeError(s->js, "%s has %u items (limit %u). Use a VirtualList for large sets",
                               component, count, kMaxChoiceItems);
        } else if (count > 0u) {
            const uint32_t max_nodes_eff = s->desc.max_nodes > 0u ? s->desc.max_nodes : kDefaultMaxNodes;
            const uint32_t hard_cap = max_nodes_eff <= 65536u ? max_nodes_eff * 16u : 1048576u;
            const uint32_t off = inlay_ui_alloc_pool(s, s->tree.item_pool, s->tree.item_pool_count,
                                                     s->tree.item_pool_cap, count, hard_cap);
            if (off != INLAY_UI_NONE) {
                std::memset(s->tree.item_pool + off, 0, size_t(count) * sizeof(InlayItemEntry));
                uint32_t written = 0u;
                for (uint32_t i = 0u; i < count && !JS_HasException(s->js); ++i) {
                    const JSValue el = JS_GetPropertyUint32(s->js, arr, i);
                    if (JS_IsException(el)) break;
                    EtchStr label = {};
                    bool is_disabled = false;
                    if (JS_IsObject(el) && !JS_IsNull(el)) {
                        label = inlay_ui_string_prop(s, el, "label");
                        if (!label.length && !JS_HasException(s->js)) {
                            label = inlay_ui_string_prop(s, el, "text");
                        }
                        if (!JS_HasException(s->js)) {
                            is_disabled = inlay_ui_bool_prop(s, el, "disabled");
                        }
                    } else {
                        label = inlay_ui_copy_text(s, el);
                    }
                    s->tree.item_pool[off + written++] = {label, is_disabled};
                    JS_FreeValue(s->js, el);
                }
                if (auto* cold = inlay_ui_ensure_cold(s, st)) {
                    cold->item_offset = off;
                    cold->item_count = written;
                    cold->cflags3 |= Cf3HasItemCount;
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
            // A global shortcut observer must not create an unnamed Tab stop.
            if (!cold->global_keys) st.flags |= NfClickable;
        }
    }
    TextSlice txt_act = {};
    uint32_t txt_h = INLAY_UI_NONE;
    if (!JS_HasException(s->js) && inlay_ui_parse_event_prop(s, props, "onTextInput", &txt_act, &txt_h)) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) {
            cold->on_text_action = txt_act;
            cold->on_text_handler = txt_h;
            if (!cold->global_keys) cold->global_keys = inlay_ui_bool_prop(s, props, "globalKeys");
            if (!cold->global_keys) st.flags |= NfClickable;
        }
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
    PmFocusable   = 1u << 15,
    PmAll         = 0xFFFFu
};

struct PropsSummary {
    uint32_t pm;
    bool has_id;
    bool has_key;
    bool has_text;
    bool has_bind_prop;
};

PropsSummary scan_props_summary(InlaySurface* s, JSValueConst props) {
    JSContext* js = s->js;
    const HotJsAtoms& a = ext(s)->atoms;
    JSPropertyEnum* names = nullptr;
    uint32_t count = 0u;
    if (JS_GetOwnPropertyNames(js, &names, &count, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
        return {PmAll, true, true, true, true};
    }
    PropsSummary res = {PmNone, false, false, false, false};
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
                if (sw(k, "bind")) res.has_bind_prop = true;
                else if (std::strcmp(k, "bg") == 0 || std::strcmp(k, "background") == 0) mask |= PmSizing;
                else if (sw(k, "border")) mask |= PmBorderPad;
                else if (sw(k, "backdrop") || std::strcmp(k, "bottom") == 0) mask |= PmVisualCraft;
                else if (std::strcmp(k, "blendMode") == 0) mask |= PmComposite;
                else if (std::strcmp(k, "bold") == 0) mask |= PmFont | PmTextExtras;
                break;
            case 'c':
                if (std::strcmp(k, "cls") == 0 || std::strcmp(k, "className") == 0) mask |= PmCls;
                else if (std::strcmp(k, "color") == 0) mask |= PmColor;
                else if (std::strcmp(k, "cursor") == 0) mask |= PmComposite;
                else if (std::strcmp(k, "continuousCorners") == 0 || std::strcmp(k, "cornerRadius") == 0) mask |= PmBorderPad;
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
                else if (std::strcmp(k, "focusable") == 0) mask |= PmFocusable;
                else if (sw(k, "focus") || std::strcmp(k, "flipOnOverflow") == 0) mask |= PmVisualCraft;
                break;
            case 'g':
                if (std::strcmp(k, "gap") == 0) mask |= PmBorderPad;
                else if (std::strcmp(k, "globalKeys") == 0) mask |= PmDndKeys;
                else if (std::strcmp(k, "gradient") == 0 || sw(k, "grid") || std::strcmp(k, "group") == 0) mask |= PmVisualCraft;
                break;
            case 'h':
                if (std::strcmp(k, "height") == 0) mask |= PmSizing;
                else if (std::strcmp(k, "hidden") == 0) mask |= PmOpacity;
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
                else if (std::strcmp(k, "motion") == 0 || std::strcmp(k, "material") == 0) mask |= PmVisualCraft;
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
                else if (std::strcmp(k, "rowSpan") == 0 || std::strcmp(k, "right") == 0 ||
                         std::strcmp(k, "revealKey") == 0) mask |= PmVisualCraft;
                else if (std::strcmp(k, "role") == 0) mask |= PmA11y;
                break;
            case 's':
                if (std::strcmp(k, "style") == 0) res.has_bind_prop = true;
                else if (std::strcmp(k, "stopPropagation") == 0 || std::strcmp(k, "show") == 0) mask |= PmOpacity;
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
            case 'v':
                if (std::strcmp(k, "visible") == 0) mask |= PmOpacity;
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
    const bool box_focus = inlay_ui_box_container(kind) || kind == INLAY_UI_BADGE || kind == INLAY_UI_KBD ||
        kind == INLAY_UI_ICON || kind == INLAY_UI_SVG || kind == INLAY_UI_TEXT ||
        kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK;
    if ((pm & PmFocusable) && box_focus) {
        bool focusable = false;
        if (inlay_ui_opt_bool_prop(s, props, "focusable", &focusable)) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->flags2 |= focusable ? Cef2Focusable : Cef2NotFocusable;
            }
        }
        if (JS_HasException(s->js)) return;
    }
    if ((kind == INLAY_UI_TEXT || kind == INLAY_UI_BOX) && (pm & ~(PmAxis | PmCls | PmA11y | PmFocusable)) == 0u) return;

    // 2. Shared opacity, visibility, transforms, compositing, transitions & event scoping
    if (pm & PmOpacity) {
        float op = st.opacity;
        if (inlay_ui_opt_number_prop(s, props, "opacity", &op)) {
            st.opacity = std::fmin(1.f, std::fmax(0.f, op));
            st.flags |= NfHasOpacity;
        }
        bool vis_v = true;
        if (inlay_ui_opt_bool_prop(s, props, "visible", &vis_v) && !vis_v) {
            st.flags3 |= Nf3Hidden;
        }
        if (kind != INLAY_UI_PRESENCE && inlay_ui_opt_bool_prop(s, props, "show", &vis_v) && !vis_v) {
            st.flags3 |= Nf3Hidden;
        }
        if (inlay_ui_bool_prop(s, props, "hidden")) {
            st.flags3 |= Nf3Hidden;
        }
        if (inlay_ui_bool_prop(s, props, "stopPropagation")) {
            if (auto* cx = ensure_core_extra(s, node_index)) cx->flags |= CefStopPropagation;
        }
    }
    if (pm & PmTransform) parse_transform_props(s, props, st);
    if (pm & PmComposite) parse_compositing_and_transition_props(s, props, st);
    if (pm & PmColor) parse_color_prop(s, props, "color", &st.color);
    if (JS_HasException(s->js)) return;

    if (pm & PmSizing) {
        if (inlay_ui_has_control_size(kind)) {
            uint8_t size = 0;
            if (parse_control_choice(s, props, "size", inlay_builtin::control_sizes, size)) st.control_size = size;
            if (JS_HasException(s->js)) return;
        }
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

        if (inlay_ui_opt_number_prop(s, props, "flexGrow", &st.flex_grow, false, 0.0)) st.flags |= NfHasFlexGrow;
        if (inlay_ui_opt_number_prop(s, props, "flexShrink", &st.flex_shrink, false, 0.0)) st.flags |= NfHasFlexShrink;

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

    if (kind == INLAY_UI_TEXT) {
        if (pm & PmDisabled) {
            if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
            if (JS_HasException(s->js)) return;
        }
        if (pm & PmClick) {
            parse_clickable_events(s, props, st, node_index);
            if (JS_HasException(s->js)) return;
        }
        if ((pm & PmTextExtras) == 0u) return;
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

        EtchAlignSelf as = ETCH_ALIGN_SELF_AUTO;
        if (peek_str_prop(s, props, "alignSelf", [&](const char* c, size_t n) noexcept {
                return parse_align_self_token(c, n, &as);
            })) {
            st.align_self = static_cast<uint8_t>(as);
            st.flags |= NfHasAlignSelf;
        }
        return;
    }

    if (kind == INLAY_UI_SPACER) {
        if (pm & PmSizing) {
            float sp_sz = 0.f;
            if (inlay_ui_opt_number_prop(s, props, "size", &sp_sz, false, 0.0)) {
                st.value = sp_sz;
                st.flags2 |= Nf2HasSpacerSize;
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
        uint8_t role = 0;
        if (parse_control_choice(s, props, "material", inlay_builtin::materials, role)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->material = uint8_t(role + 1u);
        }
        if (JS_HasException(s->js)) return;
        if (parse_control_choice(s, props, "motion", inlay_builtin::motion_roles, role)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->motion = uint8_t(role + 1u);
        }
        if (JS_HasException(s->js)) return;
        const JSValue revision = JS_GetPropertyStr(s->js, props, "revealKey");
        uint32_t revision_id = 0;
        if (hash_js_val_id(s, revision, 2166136261u, &revision_id)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) c->reveal_key = revision_id;
        }
        JS_FreeValue(s->js, revision);
        if (inlay_ui_bool_prop(s, props, "animateLayout")) st.flags |= NfAnimateLayout;
        if (inlay_ui_bool_prop(s, props, "animateChildren")) st.flags3 |= Nf3AnimateChildren;
    }

    // Widget-specific properties
    if ((pm & PmFont) &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_SCROLL ||
         kind == INLAY_UI_BUTTON || kind == INLAY_UI_BADGE || kind == INLAY_UI_INPUT ||
         kind == INLAY_UI_CHECKBOX || kind == INLAY_UI_TOGGLE || kind == INLAY_UI_TABS || kind == INLAY_UI_COMBOBOX ||
         kind == INLAY_UI_TAB || kind == INLAY_UI_SELECT || kind == INLAY_UI_OPTION ||
         kind == INLAY_UI_MENU_ITEM || kind == INLAY_UI_TABLE_HEADER ||
         kind == INLAY_UI_TABLE_ROW || kind == INLAY_UI_TABLE_CELL ||
         kind == INLAY_UI_INPUT_GROUP || kind == INLAY_UI_KBD ||
         kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK ||
         inlay_ui_is_ext_widget(kind))) {
        parse_font_props(s, props, st);
        parse_opentype_props(s, props, st);
    }

    if (pm & PmDisabled) {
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
         kind == INLAY_UI_TABLE || kind == INLAY_UI_SCROLL || kind == INLAY_UI_INPUT || kind == INLAY_UI_CODE_EDITOR ||
         kind == INLAY_UI_TERMINAL || kind == INLAY_UI_TREE_ITEM || kind == INLAY_UI_DOCK_PANE ||
         kind == INLAY_UI_INPUT_GROUP || kind == INLAY_UI_MODAL)) {
        parse_dnd_and_keys(s, props, st);
    }

    if (kind == INLAY_UI_BUTTON) {
        const TextSlice tip = inlay_ui_string_slice_prop(s, props, "tooltip");
        if (tip.len) {
            // This per-kind string slot is relocated during memo and presence replay.
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->label_str = tip;
                c->cflags2 |= Cf2HasLabelStr;
            }
        }
        parse_control_choice(s, props, "variant", inlay_builtin::button_variants, st.button_variant);
        if (JS_HasException(s->js)) return;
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
                cx->form_reset_key = reset_key;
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
                options->editor_ghost_text = ghost_sl;
                options->field_error = search_sl;
            }
        }
        if (!JS_HasException(s->js)) {
            CodeEditorRichSpec espec = {};
            espec.on_scroll_handler = INLAY_UI_NONE;
            espec.on_gutter_click_handler = INLAY_UI_NONE;
            espec.on_gutter_range_handler = INLAY_UI_NONE;
            espec.on_cursor_handler = INLAY_UI_NONE;
            espec.on_visible_handler = INLAY_UI_NONE;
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
            if (inlay_ui_opt_uint_prop(s, props, "revealLine", UINT32_MAX, &espec.reveal_line)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onVisibleRangeChange", &espec.on_visible_action, &espec.on_visible_handler)) any_rich = true;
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
            bool escape_blurs = true;
            inlay_ui_opt_bool_prop(s,props,"escapeBlurs",&escape_blurs);
            ispec.keep_focus_on_escape = !escape_blurs;
            ispec.on_accept_ghost_handler = INLAY_UI_NONE;
            ispec.on_paste_image_handler = INLAY_UI_NONE;
            ispec.on_caret_handler = INLAY_UI_NONE;
            ispec.edit_handler = INLAY_UI_NONE;
            ispec.can_undo = inlay_ui_bool_prop(s,props,"canUndo");
            ispec.can_redo = inlay_ui_bool_prop(s,props,"canRedo");
            ispec.replace_handler=INLAY_UI_NONE;
            bool any_rich = ispec.keep_focus_on_escape;
            ispec.ghost_text = inlay_ui_string_slice_prop(s, props, "ghostText");
            if (ispec.ghost_text.len > 0u) any_rich = true;
            if (parse_color_prop(s, props, "ghostColor", &ispec.ghost_color)) any_rich = true;
            if (inlay_ui_bool_prop(s, props, "acceptGhostOnTab")) { ispec.accept_ghost_on_tab = true; any_rich = true; }
            if (inlay_ui_parse_event_prop(s, props, "onAcceptGhost", &ispec.on_accept_ghost_action, &ispec.on_accept_ghost_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onPasteImage", &ispec.on_paste_image_action, &ispec.on_paste_image_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s, props, "onCaret", &ispec.on_caret_action, &ispec.on_caret_handler)) any_rich = true;
            if (inlay_ui_parse_event_prop(s,props,"onEditCommand",&ispec.edit_action,&ispec.edit_handler)) any_rich=true;
            if (inlay_ui_parse_event_prop(s,props,"onReplace",&ispec.replace_action,&ispec.replace_handler)) {
                if(ispec.edit_handler==INLAY_UI_NONE && !ispec.edit_action.len) {
                    JS_ThrowTypeError(s->js,"Input: onReplace requires onEditCommand to own clipboard and history");return;
                }
                any_rich=true;
            }
            const JSValue hl_arr = JS_GetPropertyStr(s->js, props, "highlights");
            if (JS_IsArray(hl_arr)) {
                const JSValue lv = JS_GetPropertyStr(s->js, hl_arr, "length");
                uint32_t n = 0u;
                (void)JS_ToUint32(s->js, &n, lv);
                JS_FreeValue(s->js, lv);
                if (n > 0u) {
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.input_highlights, s->tree.input_highlight_count, s->tree.input_highlight_cap, n, kInputBufHardCap);
                    if (off == INLAY_UI_NONE) {
                        JS_FreeValue(s->js, hl_arr);
                        if (!JS_HasException(s->js)) JS_ThrowRangeError(s->js, "Input: too many highlights; reduce the highlighted range");
                        return;
                    }
                    if (off != INLAY_UI_NONE) {
                        ispec.hl_offset = off; ispec.hl_count = n; any_rich = true;
                        for (uint32_t i = 0u; i < n; ++i) {
                            InputHighlightItem item = {};
                            const JSValue el = JS_GetPropertyUint32(s->js, hl_arr, i);
                            if (JS_IsObject(el) && !JS_IsNull(el)) {
                                inlay_ui_opt_uint_prop(s, el, "offset", kInputBufHardCap, &item.offset);
                                inlay_ui_opt_uint_prop(s, el, "length", kInputBufHardCap, &item.length);
                                parse_color_prop(s, el, "color", &item.color);
                                parse_color_prop(s, el, "bg", &item.bg);
                                parse_color_prop(s, el, "borderColor", &item.border_color);
                                inlay_ui_opt_number_prop(s, el, "radius", &item.radius, false, 0.0, 32.0);
                                item.atomic = inlay_ui_bool_prop(s, el, "atomic");
                                if (inlay_ui_bool_prop(s,el,"bold")) item.style|=ETCH_INPUT_BOLD;
                                if (inlay_ui_bool_prop(s,el,"italic")) item.style|=ETCH_INPUT_ITALIC;
                                if (inlay_ui_bool_prop(s,el,"underline")) item.style|=ETCH_INPUT_UNDERLINE;
                                if (inlay_ui_bool_prop(s,el,"strikethrough")) item.style|=ETCH_INPUT_STRIKE;
                                if (inlay_ui_bool_prop(s,el,"code")) item.style|=ETCH_INPUT_CODE;
                                if (inlay_ui_bool_prop(s,el,"object")) item.style|=ETCH_INPUT_OBJECT;
                                if (inlay_ui_bool_prop(s,el,"remoteCaret")) item.style|=ETCH_INPUT_REMOTE_CARET;
                                uint32_t level=0;
                                if (inlay_ui_opt_uint_prop(s,el,"heading",2u,&level) && level)
                                    item.style|=level==1?ETCH_INPUT_TITLE:ETCH_INPUT_HEADING;
                                if (!JS_HasException(s->js)) inlay_ui_opt_int_prop(s,el,"marker",-4,INT32_MAX,&item.marker);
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
            ColorRef on_col = {};
            const bool has_on = parse_color_prop(s, props, "onColor", &on_col);
            float tw = 0.f, th = 0.f;
            const bool has_tw = inlay_ui_opt_number_prop(s, props, "trackWidth", &tw, false, 16.0, 256.0);
            const bool has_th = inlay_ui_opt_number_prop(s, props, "trackHeight", &th, false, 10.0, 128.0);
            float tr = 0.f, thr = 0.f, tpad = 0.f;
            const bool has_tr = inlay_ui_opt_number_prop(s, props, "trackRadius", &tr, false, 0.0, 128.0);
            const bool has_thr = inlay_ui_opt_number_prop(s, props, "thumbRadius", &thr, false, 0.0, 128.0);
            const bool has_tpad = inlay_ui_opt_number_prop(s, props, "thumbPadding", &tpad, false, 0.0, 32.0);
            ColorRef off_col = {};
            const bool has_off = parse_color_prop(s, props, "offColor", &off_col);
            ColorRef thumb_col = {};
            const bool has_thumb = parse_color_prop(s, props, "thumbColor", &thumb_col);
            if (has_on || has_tw || has_th || has_tr || has_thr || has_tpad || has_off || has_thumb) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    if (has_tw) { cx->aux_f0 = tw; cx->flags |= CefSwitchHasTrackW; }
                    if (has_th) { cx->aux_f1 = th; cx->flags |= CefSwitchHasTrackH; }
                    if (has_tr) { cx->aux_f2 = tr; cx->flags |= CefSwitchHasTrackR; }
                    if (has_thr) { cx->aux_f3 = thr; cx->flags |= CefSwitchHasThumbR; }
                    if (has_tpad) { cx->aux_f4 = tpad; cx->flags |= CefSwitchHasThumbPad; }
                    if (has_off) cx->color_a = off_col;
                    if (has_thumb) cx->color_b = thumb_col;
                    if (has_on) cx->color_c = on_col;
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
        if (kind == INLAY_UI_SLIDER && inlay_ui_bool_prop(s, props, "range")) {
            const JSValue pair = JS_GetPropertyStr(s->js, props, "value");
            float low = 0.f, high = 0.f;
            bool valid = false;
            if (JS_IsArray(pair)) {
                const auto length = JS_GetPropertyStr(s->js, pair, "length");
                uint32_t count = 0;
                JS_ToUint32(s->js, &count, length);
                JS_FreeValue(s->js, length);
                if (count == 2u) {
                    const auto a = JS_GetPropertyUint32(s->js, pair, 0);
                    const auto b = JS_GetPropertyUint32(s->js, pair, 1);
                    valid = JS_IsNumber(a) && JS_IsNumber(b) &&
                        read_float_val(s, a, "value[0]", &low, 0., 0., true) &&
                        read_float_val(s, b, "value[1]", &high, 0., 0., true) && low <= high;
                    JS_FreeValue(s->js, a);
                    JS_FreeValue(s->js, b);
                }
            }
            JS_FreeValue(s->js, pair);
            if (!valid) {
                if (!JS_HasException(s->js)) JS_ThrowTypeError(s->js, "Slider range: supply value={[lower, upper]} with ordered finite numbers");
                return;
            }
            auto* cx = ensure_core_extra(s, node_index);
            if (!cx) return;
            cx->slider_range = true;
            cx->aux_f1 = high;
            cx->lower_label = inlay_ui_string_slice_prop(s, props, "lowerLabel");
            cx->upper_label = inlay_ui_string_slice_prop(s, props, "upperLabel");
            st.value = low;
            st.flags2 |= Nf2HasValue;
        } else if (inlay_ui_opt_number_prop(s, props, "value", &st.value, true)) st.flags2 |= Nf2HasValue;
        double mv = 0.0;
        if (read_number_prop(s, props, "min", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->min_val = mv; st.flags2 |= Nf2HasMin; }
        }
        if (read_number_prop(s, props, "max", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->max_val = float(mv); st.flags2 |= Nf2HasMax; }
        }
        if (read_number_prop(s, props, "step", &mv, true)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) { c->step = mv; st.flags2 |= Nf2HasStep; }
        }
        if (kind == INLAY_UI_SLIDER) {
            ColorRef fill_c{}, thumb_c{}, hfill_c{}, afill_c{}, hthumb_c{}, athumb_c{}, border_c{}, focus_c{};
            float th = 0.f, ts = 0.f, tr = 0.f, thr = 0.f, bw = 0.f;
            const bool has_fill = parse_color_prop(s, props, "fillColor", &fill_c);
            const bool has_thumb = parse_color_prop(s, props, "thumbColor", &thumb_c);
            const bool has_hfill = parse_color_prop(s, props, "hoverFillColor", &hfill_c);
            const bool has_afill = parse_color_prop(s, props, "activeFillColor", &afill_c);
            const bool has_hthumb = parse_color_prop(s, props, "hoverThumbColor", &hthumb_c);
            const bool has_athumb = parse_color_prop(s, props, "activeThumbColor", &athumb_c);
            const bool has_border = parse_color_prop(s, props, "thumbBorderColor", &border_c);
            const bool has_focus = parse_color_prop(s, props, "focusRingColor", &focus_c);
            const bool has_th = inlay_ui_opt_number_prop(s, props, "trackHeight", &th, false, 2.0, 64.0);
            const bool has_ts = inlay_ui_opt_number_prop(s, props, "thumbSize", &ts, false, 4.0, 64.0);
            const bool has_tr = inlay_ui_opt_number_prop(s, props, "trackRadius", &tr, false, 0.0, 64.0);
            const bool has_thr = inlay_ui_opt_number_prop(s, props, "thumbRadius", &thr, false, 0.0, 64.0);
            const bool has_bw = inlay_ui_opt_number_prop(s, props, "thumbBorderWidth", &bw, false, 0.0, 16.0);
            if (has_fill || has_thumb || has_hfill || has_afill || has_hthumb || has_athumb || has_border || has_focus ||
                has_th || has_ts || has_tr || has_thr || has_bw || s->tree.node_extra_idx[node_index] != INLAY_UI_NONE) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    cx->slider_fill = has_fill ? fill_c : ColorRef{};
                    cx->slider_thumb = has_thumb ? thumb_c : ColorRef{};
                    cx->slider_hover_fill = has_hfill ? hfill_c : ColorRef{};
                    cx->slider_active_fill = has_afill ? afill_c : ColorRef{};
                    cx->slider_hover_thumb = has_hthumb ? hthumb_c : ColorRef{};
                    cx->slider_active_thumb = has_athumb ? athumb_c : ColorRef{};
                    cx->slider_border = has_border ? border_c : ColorRef{};
                    cx->slider_focus = has_focus ? focus_c : ColorRef{};
                    cx->slider_style = 0u;
                    if (has_th) { cx->slider_style |= SliderStyleTrackHeight; cx->slider_track_h = th; }
                    if (has_ts) { cx->slider_style |= SliderStyleThumbSize; cx->slider_thumb_size = ts; }
                    if (has_tr) { cx->slider_style |= SliderStyleTrackRadius; cx->slider_track_radius = tr; }
                    if (has_thr) { cx->slider_style |= SliderStyleThumbRadius; cx->slider_thumb_radius = thr; }
                    if (has_bw) { cx->slider_style |= SliderStyleThumbBorderW; cx->slider_border_w = bw; }
                }
            }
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
            bool show_value = true;
            inlay_ui_opt_bool_prop(s, props, "showValue", &show_value);
            TextSlice end_action{};
            uint32_t end_handler = INLAY_UI_NONE;
            const bool has_end = inlay_ui_parse_event_prop(s, props, "onChangeEnd", &end_action, &end_handler);
            if (has_def || fname.len > 0u || req || !show_value || has_end) {
                if (auto* cx = ensure_core_extra(s, node_index)) {
                    if (!show_value) cx->flags2 |= Cef2SliderHideValue;
                    if (has_end) { cx->submit_action = end_action; cx->submit_handler = end_handler; }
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
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->src = src_sl;
                c->media_paused = inlay_ui_bool_prop(s, props, "paused");
            }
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
        parse_items_prop(s, props, "Tabs", st);
        if (JS_HasException(s->js)) return;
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
        parse_keyed_str_or_num_value(s, props, st, kTabStrKeys, kTabIntKeys);
        if (JS_HasException(s->js)) return;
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
        parse_value_str_or_num(s, props, st);
        if (JS_HasException(s->js)) return;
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
        parse_items_prop(s, props, kind == INLAY_UI_SELECT ? "Select" : "Combobox", st);
        if (JS_HasException(s->js)) return;
        bool open_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "open", &open_v)) {
            st.flags2 |= Nf2HasOpen;
            if (open_v) st.flags |= NfOpen;
        }
        static constexpr const char* kSelStrKeys[3] = {"value", "selected", "active"};
        static constexpr const char* kSelIntKeys[3] = {"selected", "active", "value"};
        parse_keyed_str_or_num_value(s, props, st, kSelStrKeys, kSelIntKeys);
        if (JS_HasException(s->js)) return;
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
        TextSlice query_action{};
        uint32_t query_handler = INLAY_UI_NONE;
        const bool has_query = inlay_ui_parse_event_prop(s, props, "onQueryChange", &query_action, &query_handler);
        const bool loading = inlay_ui_bool_prop(s, props, "loading");
        bool filterable = true;
        inlay_ui_opt_bool_prop(s, props, "filterable", &filterable);
        const auto error = inlay_ui_string_slice_prop(s, props, "errorText");
        const auto empty = inlay_ui_string_slice_prop(s, props, "emptyText");
        const auto pending = inlay_ui_string_slice_prop(s, props, "loadingText");
        if (JS_HasException(s->js)) return;
        uint16_t sel_f2 = Cef2None;
        bool srch_v = false;
        if (inlay_ui_opt_bool_prop(s, props, "searchable", &srch_v)) {
            sel_f2 |= srch_v ? Cef2Searchable : Cef2NotSearchable;
        }
        const TextSlice fname = !JS_HasException(s->js) ? inlay_ui_string_slice_prop(s, props, "name") : TextSlice{};
        const bool req = inlay_ui_bool_prop(s, props, "required");
        TextSlice def_sl = {};
        double def_num = 0.0;
        const ColdVisualStyle* sel_cold = inlay_ui_get_cold(s, st);
        const bool sel_controlled = (st.flags2 & Nf2HasValue) != 0u ||
                                    (sel_cold && (sel_cold->cflags2 & (Cf2HasValueStr | Cf2HasValueNum)) != 0u);
        if (!sel_controlled && !JS_HasException(s->js)) {
            const JSValue dv = JS_GetPropertyStr(s->js, props, "defaultValue");
            if (JS_IsString(dv)) {
                def_sl = inlay_ui_copy_text_slice(s, dv);
                sel_f2 |= Cef2HasDefaultVal | Cef2DefaultChecked;
            } else if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
                if (read_choice_number(s, dv, "defaultValue", &def_num)) {
                    sel_f2 |= Cef2HasDefaultVal | Cef2DefaultNum;
                }
            }
            JS_FreeValue(s->js, dv);
        }
        if (has_query && !(sel_f2 & Cef2NotSearchable)) sel_f2 |= Cef2Searchable;
        if (has_query && (sel_f2 & Cef2NotSearchable)) {
            JS_ThrowTypeError(s->js, "Select/Combobox: onQueryChange requires a searchable control; remove searchable={false}");
            return;
        }
        if (sel_f2 || fname.len > 0u || req || loading || !filterable || error.len || empty.len || pending.len) {
            if (auto* cx = ensure_core_extra(s, node_index)) {
                cx->flags2 |= sel_f2;
                cx->select_loading = loading;
                cx->select_external = !filterable;
                cx->field_error = error;
                cx->select_empty = empty;
                cx->select_pending = pending;
                if (has_query) { cx->submit_action = query_action; cx->submit_handler = query_handler; }
                if (def_sl.len > 0u) cx->default_val_str = def_sl;
                if (sel_f2 & Cef2DefaultNum) cx->default_val_num = def_num;
                if (fname.len > 0u) cx->field_name = fname;
                if (req) cx->flags |= CefInputRequired;
            }
        }
    } else if (kind == INLAY_UI_OPTION) {
        parse_value_str_or_num(s, props, st);
        if (JS_HasException(s->js)) return;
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
        const JSValue href = JS_GetPropertyStr(s->js, props, "href");
        if (!JS_IsException(href) && !JS_IsNull(href) && !JS_IsUndefined(href) && !inlay_ui_is_reactive_value(s, href)) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) {
                c->label_str = inlay_ui_copy_text_slice(s, href);
                c->cflags2 |= Cf2HasLabelStr;
            }
        }
        JS_FreeValue(s->js, href);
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

using TagBytes = std::span<const char>;
struct BuiltinTag { TagBytes wire; inlay_builtin::Spec spec; };

constexpr int compare_tag(TagBytes a, TagBytes b) noexcept {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[i]) ? -1 : 1;
    }
    return 0;
}

constexpr auto kBuiltinTags = [] {
#define INLAY_RAW(wire, target) BuiltinTag{{wire, sizeof(wire)-1u}, inlay_builtin::target},
#define INLAY_TAG(name, wire, kind, defaults, factory) BuiltinTag{{wire, sizeof(wire)-1u}, inlay_builtin::name},
#define INLAY_CHOICE(name, wire, kind, handler) BuiltinTag{{#wire, sizeof(#wire)-1u}, inlay_builtin::name},
#define INLAY_EXTRA(name, target)
    std::array tags{INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)};
#undef INLAY_RAW
#undef INLAY_TAG
#undef INLAY_CHOICE
#undef INLAY_EXTRA
    std::sort(tags.begin(), tags.end(), [](const auto& a, const auto& b) { return compare_tag(a.wire, b.wire) < 0; });
    return tags;
}();
static_assert([] {
    for (size_t i = 1; i < kBuiltinTags.size(); ++i)
        if (compare_tag(kBuiltinTags[i-1].wire, kBuiltinTags[i].wire) == 0) return false;
    return true;
}(), "Builtin wire tags must be unique");

bool unpack_tag(TagBytes wire, InlayUiKind& kind, bool& column, uint32_t& inline_flags) noexcept {
    const auto end = kBuiltinTags.end();
    const auto it = std::lower_bound(kBuiltinTags.begin(), end, wire,
        [](const BuiltinTag& entry, TagBytes key) { return compare_tag(entry.wire, key) < 0; });
    if (it == end || compare_tag(it->wire, wire) != 0) return false;
    kind = it->spec.kind;
    column = it->spec.defaults.column;
    inline_flags = it->spec.defaults.inline_flags;
    return true;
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
        if ((i & 63u) == 0u && inlay_ui_interrupt(s->js, s)) {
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
bool children_have_vnode_element(InlaySurface* s, JSValueConst arr, uint32_t depth) {
    JSContext* js = s->js;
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
            found = children_have_vnode_element(s, child, depth + 1u);
        } else if (JS_IsObject(child) && !JS_IsNull(child) && !inlay_ui_is_reactive_value(s, child)) {
            found = true;
        }
        JS_FreeValue(js, child);
        if (found) return true;
    }
    return false;
}

bool children_have_reactive_leaf(InlaySurface* s, JSValueConst arr, uint32_t depth) {
    JSContext* js = s->js;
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
            found = children_have_reactive_leaf(s, child, depth + 1u);
        } else if (inlay_ui_is_reactive_value(s, child)) {
            found = true;
        }
        JS_FreeValue(js, child);
        if (found) return true;
    }
    return false;
}

bool is_style_cacheable_kind(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_BOX:
        case INLAY_UI_SCROLL:
        case INLAY_UI_CARD:
        case INLAY_UI_TEXT:
        case INLAY_UI_BADGE:
        case INLAY_UI_KBD:
        case INLAY_UI_SPAN:
        case INLAY_UI_DIVIDER:
        case INLAY_UI_SPACER:
        case INLAY_UI_BUTTON:
            return true;
        default:
            return false;
    }
}

bool is_frozen_static_props(InlaySurface* s, JSValueConst props) noexcept {
    JSContext* js = s->js;
    if (JS_IsExtensible(js, props) != 0) return false;
    JSPropertyEnum* names = nullptr;
    uint32_t count = 0u;
    if (JS_GetOwnPropertyNames(js, &names, &count, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) return false;
    bool ok = true;
    for (uint32_t i = 0u; i < count; ++i) {
        JSPropertyDescriptor desc = {};
        if (ok && JS_GetOwnProperty(js, &desc, props, names[i].atom) > 0) {
            if ((desc.flags & (JS_PROP_WRITABLE | JS_PROP_GETSET)) != 0 ||
                inlay_ui_is_reactive_value(s, desc.value)) {
                ok = false;
            }
            JS_FreeValue(js, desc.value);
            JS_FreeValue(js, desc.getter);
            JS_FreeValue(js, desc.setter);
        } else {
            ok = false;
        }
        JS_FreeAtom(js, names[i].atom);
    }
    js_free(js, names);
    return ok;
}

bool cold_style_is_plain_cacheable(const ColdVisualStyle& c) noexcept {
    if (c.shadow_count != 0u || c.gradient_idx != INLAY_UI_NONE || c.dnd_idx != INLAY_UI_NONE ||
        c.grid_col_track_cnt != 0u || c.grid_row_track_cnt != 0u || c.item_count != 0u ||
        c.hero_id != 0u) return false;
    if (c.on_hover_handler != INLAY_UI_NONE || c.on_hover_action.len != 0u ||
        c.on_focus_handler != INLAY_UI_NONE || c.on_focus_action.len != 0u ||
        c.on_key_handler != INLAY_UI_NONE || c.on_key_action.len != 0u ||
        c.on_text_handler != INLAY_UI_NONE || c.on_text_action.len != 0u) return false;
    if (c.placeholder.len != 0u || c.src.len != 0u || c.icon_name.len != 0u ||
        c.trailing_icon_name.len != 0u || c.svg_path.len != 0u ||
        c.value_str.len != 0u || c.label_str.len != 0u ||
        (c.cflags2 & (Cf2HasValueStr | Cf2HasValueNum)) != 0u) return false;
    return true;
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
        if ((i & 63u) == 0u && inlay_ui_interrupt(s->js, s)) {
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
        const uint32_t next = s->tree.nodes[cur].next_sibling;
        if (next != INLAY_UI_NONE && inlay_ui_plain_label(s, cur) && inlay_ui_plain_label(s, next)) {
            // Measure total run length
            uint32_t total = 0u;
            uint32_t end_node = cur;
            while (end_node != INLAY_UI_NONE && inlay_ui_plain_label(s, end_node)) {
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
    const uint8_t new_b = inlay_ui_responsive_width_bucket(width_px, true);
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
    if ((s->tree.node_count & 63u) == 0u && inlay_ui_interrupt(s->js, s)) {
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
                bool plain_text;
                bool has_key = false;
                JSValue key_val = JS_UNDEFINED;
                {
                    const NativeVNode& vn = pool->items[vn_idx];
                    plain_text = !stg->memo_used && !stg->eb_used &&
                        (vn.flags & NvnValidKind) != 0u && vn.kind == INLAY_UI_TEXT &&
                        JS_IsUndefined(vn.props) &&
                        (JS_IsString(vn.children) || JS_IsUndefined(vn.children));
                    if (plain_text && (vn.flags & NvnHasKey) != 0u) {
                        has_key = true;
                        key_val = JS_DupValue(s->js, vn.key);
                    }
                }
                if (plain_text) {
                    if (s->tree.node_count == s->desc.max_nodes || !ensure_node_capacity(s)) {
                        JS_FreeValue(s->js, key_val);
                        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
                        return INLAY_UI_NONE;
                    }
                    uint32_t nid = 0u;
                    if (!has_key ||
                        !hash_js_val_id(s, key_val, 0x811c9dc5u ^ 0x6b65793au, &nid)) {
                        nid = hash_slot_id(sibling_slot, INLAY_UI_TEXT);
                    }
                    if (has_key) JS_FreeValue(s->js, key_val);
                    if (JS_HasException(s->js)) return INLAY_UI_NONE;
                    pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
                    const JSValue child_val = (pool && vn_idx < pool->count)
                        ? JS_DupValue(s->js, pool->items[vn_idx].children)
                        : JS_UNDEFINED;
                    const EtchStr txt = JS_IsString(child_val) ? inlay_ui_copy_text(s, child_val) : EtchStr{};
                    JS_FreeValue(s->js, child_val);
                    const uint32_t idx = s->tree.node_count++;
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
            const uint32_t spliced = inlay_ui_splice_memo_native(s, memo_key, memo_rev, sibling_slot);
            if (spliced != INLAY_UI_NONE) return spliced;
            if (JS_HasException(s->js)) return INLAY_UI_NONE;
        }
    }

    if (s->tree.node_count == s->desc.max_nodes || !ensure_node_capacity(s)) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return INLAY_UI_NONE;
    }

    const uint32_t memo_cold_start = s->tree.cold_visual_count;
    const uint32_t binding_start = s->tree.binding_count;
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
    if (vn_idx == INLAY_UI_NONE && inlay_ui_is_reactive_value(s, value)) {
        inlay_ui_bind_text_children_signal(s, value, index);
        return index;
    }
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
                valid_tag = unpack_tag({tchars, tlen}, kind, default_col_hint, inline_cf2_hint);
                JS_FreeCString(s->js, tchars);
            }
        }
        props_empty = JS_IsUndefined(vn.props);
        if (valid_tag && !props_empty) {
            props = JS_DupValue(s->js, vn.props);
            props_owned = true;
        }
        vn_has_key = (vn.flags & NvnHasKey) != 0u;
    } else {
        const JSValue tag_v = JS_GetProperty(s->js, value, atoms.tag);
        if (JS_IsString(tag_v)) {
            size_t tlen = 0u;
            const char* tchars = JS_ToCStringLen(s->js, &tlen, tag_v);
            if (tchars) {
                valid_tag = unpack_tag({tchars, tlen}, kind, default_col_hint, inline_cf2_hint);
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

    auto calc_static_props_meta = [&](float w_px) noexcept -> uint32_t {
        const uint32_t wb = inlay_ui_responsive_width_bucket(w_px);
        return (uint32_t(kind) & 0xFFu) | (default_col_hint ? 0x100u : 0u) |
               (wb << 16) | (ext(s)->build_is_rtl ? 0x01000000u : 0u);
    };

    const uint32_t sp_slot = (!props_empty && is_style_cacheable_kind(kind))
        ? static_cast<uint32_t>((reinterpret_cast<uintptr_t>(JS_VALUE_GET_PTR(props)) >> 4) &
                                (kStaticPropsCacheSlots - 1u))
        : kStaticPropsCacheSlots;
    bool used_static_props_cache = false;
    const StaticPropsCacheEntry* sp_hit = nullptr;
    if (sp_slot < kStaticPropsCacheSlots && stg->static_props_cache) {
        const auto& e = stg->static_props_cache[sp_slot];
        if (e.valid && JS_VALUE_GET_PTR(e.props_ref) == JS_VALUE_GET_PTR(props) &&
            e.meta == calc_static_props_meta(s->current_container_width_px > 0.f
                                             ? s->current_container_width_px : s->last_view_width_px)) {
            sp_hit = &e;
            used_static_props_cache = true;
        }
    }

    PropsSummary ps = {};
    if (!props_empty && !used_static_props_cache) {
        ps = scan_props_summary(s, props);
    }

    // Assign stable node ID and root-relative path ID BEFORE parsing extended widgets.
    bool explicit_id = false;
    if (props_empty || used_static_props_cache) {
        if (vn_has_key && vn_idx != INLAY_UI_NONE) {
            auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
            if (pool && vn_idx < pool->count && (pool->items[vn_idx].flags & NvnHasKey) != 0u) {
                const JSValue key_val = JS_DupValue(s->js, pool->items[vn_idx].key);
                explicit_id = hash_js_val_id(s, key_val, 0x811c9dc5u ^ 0x6b65793au, &s->tree.nodes[index].id);
                JS_FreeValue(s->js, key_val);
            }
        }
    } else {
        explicit_id =
            (ps.has_id && hash_string_prop_atom(s, props, atoms.id, 2166136261u, &s->tree.nodes[index].id)) ||
            (ps.has_key && hash_string_prop_atom(s, props, atoms.key, 0x811c9dc5u ^ 0x6b65793au, &s->tree.nodes[index].id));
    }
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
    const uint32_t sp_meta_now = calc_static_props_meta(
        s->current_container_width_px > 0.f ? s->current_container_width_px : s->last_view_width_px);
    if (used_static_props_cache && sp_hit && sp_hit->meta != sp_meta_now) {
        used_static_props_cache = false;
        sp_hit = nullptr;
        ps = scan_props_summary(s, props);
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
            kind == INLAY_UI_PRESENCE || kind == INLAY_UI_SWIPEABLE || kind == INLAY_UI_SELECTION_GROUP ||
            kind == INLAY_UI_SAFE_AREA || kind == INLAY_UI_PULL_TO_REFRESH || kind == INLAY_UI_NAVIGATION_STACK;
        if (default_col) st.flags |= NfColumn;
        if (kind == INLAY_UI_MATH) st.flags |= NfDisplayMath;
        if (kind == INLAY_UI_POPOVER) st.flags |= NfOpen;
    } else if (used_static_props_cache && sp_hit) {
        NodeStyle& st = s->tree.styles[index];
        st = sp_hit->style;
        st.cold_idx = INLAY_UI_NONE;
        if (sp_hit->has_cold) {
            if (auto* c = inlay_ui_ensure_cold(s, st)) *c = sp_hit->cold;
        }
    } else {
        const uint32_t pre_sh = s->tree.shadow_pool_count;
        const uint32_t pre_gr = s->tree.gradient_pool_count;
        const uint32_t pre_gt = s->tree.grid_track_count;
        const uint32_t pre_rc = s->tree.responsive_cls_hits;
        const uint32_t pre_dc = s->tree.dir_cls_hits;
        const uint32_t pre_ex = s->tree.core_extra_count;
        parse_style(s, props, kind, s->tree.styles[index], index, default_col_hint, ps.pm);
        if (sp_slot < kStaticPropsCacheSlots && !JS_HasException(s->js) &&
            !ps.has_id && !ps.has_key && !ps.has_text && !ps.has_bind_prop &&
            (ps.pm & (PmClick | PmDndKeys | PmA11y)) == 0u &&
            s->tree.shadow_pool_count == pre_sh && s->tree.gradient_pool_count == pre_gr &&
            s->tree.grid_track_count == pre_gt && s->tree.responsive_cls_hits == pre_rc &&
            s->tree.dir_cls_hits == pre_dc && s->tree.core_extra_count == pre_ex) {
            const NodeStyle& st_done = s->tree.styles[index];
            const ColdVisualStyle* cold_done = inlay_ui_get_cold(s, st_done);
            if (st_done.action.len == 0u && st_done.handler == INLAY_UI_NONE &&
                st_done.ext_idx == INLAY_UI_NONE &&
                (!cold_done || cold_style_is_plain_cacheable(*cold_done)) &&
                is_frozen_static_props(s, props)) {
                auto* stg_mut = ext(s);
                if (!stg_mut->static_props_cache) {
                    stg_mut->static_props_cache = static_cast<StaticPropsCacheEntry*>(
                        SDL_calloc(kStaticPropsCacheSlots, sizeof(StaticPropsCacheEntry)));
                }
                if (stg_mut->static_props_cache) {
                    auto& dst = stg_mut->static_props_cache[sp_slot];
                    if (dst.valid) JS_FreeValue(s->js, dst.props_ref);
                    dst.props_ref = JS_DupValue(s->js, props);
                    dst.style = st_done;
                    dst.style.cold_idx = INLAY_UI_NONE;
                    dst.has_cold = cold_done ? 1u : 0u;
                    if (cold_done) dst.cold = *cold_done;
                    dst.meta = sp_meta_now;
                    dst.valid = 1u;
                }
            }
        }
    }
    auto& mobile_st = s->tree.styles[index];
    if (kind == INLAY_UI_SAFE_AREA) inlay_ui_parse_safe_area(s, props, props_empty, mobile_st);
    if (kind == INLAY_UI_BOTTOM_TAB_BAR) {
        if (auto* c = inlay_ui_ensure_cold(s, mobile_st)) c->cflags3 |= Cf3SafePadBottom;
    }
    if (!props_empty && !used_static_props_cache &&
        (kind == INLAY_UI_BOX || kind == INLAY_UI_CARD || kind == INLAY_UI_BUTTON || kind == INLAY_UI_TEXT)) {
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
            cw_entry->built_bucket = inlay_ui_responsive_width_bucket(eff_ct, true);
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
            if (!JS_IsUndefined(tv) && !JS_IsNull(tv) && !inlay_ui_is_reactive_value(s, tv)) {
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
                // Recursive row builds can relocate the spec pool.
                const auto window = s->tree.vlist_specs[ext_idx].window;
                uint32_t previous = INLAY_UI_NONE;
                for (uint32_t i = window.first; i < window.end && !JS_HasException(s->js); ++i) {
                    if (inlay_ui_interrupt(s->js, s)) {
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
        uint32_t depth_value = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "routeDepth", UINT32_MAX - 1u, &depth_value)) {
            if (auto* cx = ensure_core_extra(s, index)) cx->route_depth = depth_value + 1u;
        }
        const JSValue actions = JS_GetPropertyStr(s->js, props, "actions");
        if (!JS_IsUndefined(actions)) {
            const uint32_t slot = build_node(s, actions, depth + 1u, s->desc.max_nodes, path_id);
            if (slot != INLAY_UI_NONE) {
                if (auto* cx = ensure_core_extra(s, index)) cx->navigation_actions = slot;
            }
        }
        JS_FreeValue(s->js, actions);
    }
    if (!props_empty && !used_static_props_cache && !JS_HasException(s->js) &&
        (s->tree.uses_signals || ps.has_bind_prop)) {
        inlay_ui_bind_node_signals(s, props, index, kind, default_col_hint);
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
            if (pool && vn_idx < pool->count) {
                children = JS_DupValue(s->js, pool->items[vn_idx].children);
                children_owned = true;
            }
        } else {
            children = JS_GetProperty(s->js, value, atoms.children);
            children_owned = true;
        }
        const bool is_rich_text_host = (kind == INLAY_UI_TEXT || kind == INLAY_UI_SPAN || kind == INLAY_UI_LINK);
        const bool is_leaf_text_host = is_rich_text_host || kind == INLAY_UI_BADGE || kind == INLAY_UI_BUTTON ||
                                       kind == INLAY_UI_KBD || kind == INLAY_UI_TOOLTIP || kind == INLAY_UI_TAB ||
                                       kind == INLAY_UI_OPTION || kind == INLAY_UI_MENU_ITEM;
        const bool has_bound_text = (s->tree.styles[index].flags3 & Nf3BoundText) != 0u;
        if (is_leaf_text_host && !has_bound_text && !s->tree.nodes[index].text.length &&
            inlay_ui_is_reactive_value(s, children)) {
            inlay_ui_bind_text_children_signal(s, children, index);
        } else if (JS_IsString(children) && !is_container_kind(kind) && !s->tree.nodes[index].text.length &&
                   !has_bound_text) {
            s->tree.nodes[index].text = inlay_ui_copy_text(s, children);
        } else if (JS_IsArray(children)) {
            bool handled_single_leaf = false;
            if (is_leaf_text_host && !has_bound_text && !s->tree.nodes[index].text.length &&
                !children_have_vnode_element(s, children, 0u) && children_have_reactive_leaf(s, children, 0u)) {
                inlay_ui_bind_text_children_signal(s, children, index);
                handled_single_leaf = true;
            }
            if (!handled_single_leaf && is_rich_text_host && !s->tree.nodes[index].text.length && !has_bound_text) {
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
                if (is_rich_text_host && children_have_vnode_element(s, children, 0u)) {
                    s->tree.styles[index].flags2 |= Nf2RichInline;
                    uint32_t previous = INLAY_UI_NONE;
                    append_children(s, index, children, depth, 0u, path_id, false, &previous);
                    if (!JS_HasException(s->js)) coalesce_inline_text_children(s, index);
                } else if (!is_container_kind(kind) && !s->tree.nodes[index].text.length && !has_bound_text) {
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
            } else if (!is_container_kind(kind) && !s->tree.nodes[index].text.length && !has_bound_text &&
                       !JS_IsObject(children)) {
                s->tree.nodes[index].text = inlay_ui_copy_text(s, children);
            } else {
                const uint32_t at = build_node(s, children, depth + 1u, 0u, path_id);
                if (at != INLAY_UI_NONE) s->tree.nodes[index].first_child = at;
            }
        }
        if (children_owned) JS_FreeValue(s->js, children);
        if ((kind == INLAY_UI_SELECT || kind == INLAY_UI_COMBOBOX) && !JS_HasException(s->js)) {
            check_option_ordinals(s, index);
        }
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
    if (has_memo && binding_start == s->tree.binding_count && !JS_HasException(s->js)) {
        inlay_ui_store_memo_native(s, memo_key, memo_rev, index, memo_cold_start, memo_extra_start,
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
            if (!inlay_ui_save_state(s, chars, length)) {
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
        inlay_ui_record_error(s, s->timed_out ? "State serialization exceeded tick limit"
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
        if ((st.flags3 & (Nf3AnimateChildren | Nf3BoundText | Nf3HasSignalBind | Nf3Hidden | Nf3ClassHidden)) != 0u) return false;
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
    if (!inlay_ui_drain_jobs(s)) return false;
    bool repeat = false;
    do {
        const JSValue global = JS_GetGlobalObject(s->js);
        if (inlay_ui_effects_ready_to_flush(s)) {
            inlay_ui_flush_pending_effects(s, global);
            if (JS_IsJobPending(s->runtime) && !JS_HasException(s->js)) inlay_ui_drain_jobs(s);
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
        if (s->tree.uses_signals) inlay_ui_signal_phase(s, global, "__inlay_signals_begin");
        JSValue tree =
            JS_HasException(s->js) ? JS_EXCEPTION : JS_Call(s->js, render, global, 1, &state);
        if (!JS_IsException(tree)) tree = inlay_ui_resolve_vnode(s, tree);
        if (!JS_IsException(tree)) {
            inlay_ui_clear_handlers(s);
            inlay_ui_reset_rebuild_pools(s->tree);
            s->current_container_width_px = s->last_view_width_px;
            build_node(s, tree, 0u, 0u, 0u);
        }
        s->rendering_script = false;
        if (s->tree.uses_signals && !JS_HasException(s->js))
            inlay_ui_signal_phase(s, global, "__inlay_signals_end");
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
        if (jobs && !JS_HasException(s->js) && !inlay_ui_drain_jobs(s)) {
            JS_FreeValue(s->js, global);
            return false;
        }
        const bool hook_dirty = !JS_HasException(s->js) && inlay_ui_bool_prop(s, global, "__inlay_dirty");
        JS_FreeValue(s->js, global);
        repeat = (jobs || hook_dirty) && !JS_HasException(s->js);
        if (repeat && inlay_ui_interrupt(s->js, s)) {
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

} // namespace

// ============================================================================
// Core Cross-Module Bridges (Declared in src/inlay_ui_internal.h)
// ============================================================================

bool inlay_ui_install_state(InlaySurface* s, JSValueConst global) { return install_state(s, global); }
void inlay_ui_sync_state_json(InlaySurface* s) { sync_state_json(s); }
bool inlay_ui_rebuild(InlaySurface* s, bool eager_state) { return rebuild(s, eager_state); }
void inlay_ui_record_container_width(InlaySurface* s, uint32_t path_id, float width_px) noexcept {
    observe_container_width(s, path_id, width_px);
}
bool inlay_ui_ensure_node_capacity_for(InlaySurface* s, uint32_t extra) {
    return ensure_node_capacity_for(s, extra);
}
bool inlay_ui_ensure_text_space(InlaySurface* s, size_t extra) {
    return ensure_text_space(s, extra);
}
uint32_t inlay_ui_hash_slot_id(uint32_t slot, InlayUiKind kind) noexcept {
    return hash_slot_id(slot, kind);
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

bool inlay_ui_parse_sizing_value(InlaySurface* s, JSValueConst v, const char* name,
                                 uint8_t* out_kind, float* out_val, uint16_t* io_flags2,
                                 uint16_t explicit_bit, bool throw_on_invalid) {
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
        if (!ok && throw_on_invalid) JS_ThrowTypeError(s->js, "Invalid UI sizing property: %s", name);
        return ok;
    }
    double dv = 0.0;
    if (JS_ToFloat64(s->js, &dv, v) < 0) return false;
    const float num = static_cast<float>(dv);
    if (!std::isfinite(dv) || !std::isfinite(num) || dv < -1.0 || dv > 16384.0) {
        if (throw_on_invalid) JS_ThrowTypeError(s->js, "Invalid UI numeric property: %s", name);
        return false;
    }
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

TextSlice inlay_ui_string_slice_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    const TextSlice result = (JS_IsUndefined(v) || JS_IsNull(v) || inlay_ui_is_reactive_value(s, v))
        ? TextSlice{}
        : inlay_ui_copy_text_slice(s, v);
    JS_FreeValue(s->js, v);
    return result;
}

EtchStr inlay_ui_string_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const TextSlice sl = inlay_ui_string_slice_prop(s, obj, name);
    return inlay_ui_slice(s, sl);
}

bool inlay_ui_opt_number_prop(InlaySurface* s, JSValueConst obj, const char* name, float* out,
                              bool unbounded, double min_v, double max_v) {
    return read_number_prop(s, obj, name, out, unbounded, min_v, max_v);
}

bool inlay_ui_bool_prop(InlaySurface* s, JSValueConst obj, const char* name) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    const bool result = !inlay_ui_is_reactive_value(s, v) && JS_ToBool(s->js, v) > 0;
    JS_FreeValue(s->js, v);
    return result;
}

bool inlay_ui_opt_bool_prop(InlaySurface* s, JSValueConst obj, const char* name, bool* out) {
    const JSValue v = JS_GetPropertyStr(s->js, obj, name);
    if (JS_IsUndefined(v) || inlay_ui_is_reactive_value(s, v)) {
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
    return inlay_ui_interrupt(s->js, s) != 0;
}
void inlay_ui_dispatch_due_timers(InlaySurface* s, double current) {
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
        inlay_ui_begin_tick(s);
        const JSValue global = JS_GetGlobalObject(s->js);
        bool local = true;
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
            inlay_ui_signal_tick_begin(s, global);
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
            local = local && inlay_ui_signal_can_stay_local(s, global, result);
            JS_FreeValue(s->js, result);
            JS_FreeValue(s->js, targs);
            JS_FreeValue(s->js, function);
            if (JS_HasException(s->js) && !inlay_ui_isolate_timer_exception(s)) break;
        }
        if (!JS_HasException(s->js) && !s->timed_out) inlay_ui_commit_event_update(s, global, local);
        JS_FreeValue(s->js, global);
        inlay_ui_finish_tick_ex(s, start, true);
        etch_request_redraw(s->etch);
    }
    if (inlay_surface_next_timer_ms(s) == 0) etch_request_redraw(s->etch);
}

#else
extern "C" {
INLAY_API InlaySurface* inlay_surface_create(EtchContext*, const InlaySurfaceDesc*) { return nullptr; }
INLAY_API void inlay_surface_destroy(InlaySurface*) {}
INLAY_API bool inlay_surface_set_plugin_host(InlaySurface*, InlayPluginHost*) { return false; }
INLAY_API uint32_t inlay_surface_resolve_element_id(const InlaySurface*, const char*) { return 0u; }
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
INLAY_API void inlay_surface_set_route_callback(InlaySurface*, InlayRouteChangedFn, void*) {}
INLAY_API bool inlay_surface_push_deep_link(InlaySurface*, EtchStr) { return false; }
INLAY_API bool inlay_surface_replace_deep_link(InlaySurface*, EtchStr) { return false; }
INLAY_API bool inlay_surface_move_history(InlaySurface*, int32_t) { return false; }
INLAY_API bool inlay_surface_dispatch(InlaySurface*, EtchStr, EtchStr) { return false; }
INLAY_API bool inlay_surface_enable_hmr(InlaySurface*, const char*) { return false; }
INLAY_API bool inlay_surface_poll_hmr(InlaySurface*) { return false; }
INLAY_API void inlay_surface_view(InlaySurface*, const InlaySurfaceViewDesc*) {}
INLAY_API bool inlay_surface_set_video_policy(InlaySurface*, const InlayVideoPolicy*) { return false; }
INLAY_API int32_t inlay_surface_next_timer_ms(const InlaySurface*) { return -1; }
INLAY_API InlaySurfaceStats inlay_surface_stats(const InlaySurface*) { return {}; }
INLAY_API InlaySurfaceActivity inlay_surface_activity(const InlaySurface*) { return {}; }
INLAY_API EtchStr inlay_surface_error(const InlaySurface*) { return {}; }
INLAY_API const InlayUiNode* inlay_surface_nodes(const InlaySurface*, uint32_t* count) {
    if (count) *count = 0u;
    return nullptr;
}
} // extern "C"
#endif

