#include "inlay_ui_widgets_internal.h"
#include "inlay_ui_url.h"
#include <algorithm>

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

namespace {

void rgb_to_hsv(EtchColor c, float* out_h, float* out_s, float* out_v) noexcept {
    const float r = float(c.r) / 255.f;
    const float g = float(c.g) / 255.f;
    const float b = float(c.b) / 255.f;
    const float mx = std::fmax(r, std::fmax(g, b));
    const float mn = std::fmin(r, std::fmin(g, b));
    const float d = mx - mn;
    float h = 0.f;
    if (d > 1e-5f) {
        if (mx == r) h = 60.f * std::fmod(((g - b) / d) + 6.f, 6.f);
        else if (mx == g) h = 60.f * (((b - r) / d) + 2.f);
        else h = 60.f * (((r - g) / d) + 4.f);
    }
    *out_h = h;
    *out_s = (mx > 1e-5f) ? (d / mx) : 0.f;
    *out_v = mx;
}

EtchColor hsv_to_rgb(float h, float s, float v) noexcept {
    const float hh = std::fmod(h < 0.f ? (h + 360.f) : h, 360.f);
    const float ss = std::fmin(1.f, std::fmax(0.f, s));
    const float vv = std::fmin(1.f, std::fmax(0.f, v));
    const float c = vv * ss;
    const float x = c * (1.f - std::fabs(std::fmod(hh / 60.f, 2.f) - 1.f));
    const float m = vv - c;
    float r = 0.f, g = 0.f, b = 0.f;
    if (hh < 60.f) { r = c; g = x; }
    else if (hh < 120.f) { r = x; g = c; }
    else if (hh < 180.f) { g = c; b = x; }
    else if (hh < 240.f) { g = x; b = c; }
    else if (hh < 300.f) { r = x; b = c; }
    else { r = c; b = x; }
    auto to_u8 = [](float f) noexcept -> uint8_t {
        const float cl = std::fmin(1.f, std::fmax(0.f, f));
        return static_cast<uint8_t>(std::lround(cl * 255.f));
    };
    return etch_rgba8(to_u8(r + m), to_u8(g + m), to_u8(b + m), 255u);
}

// Values own keyboard focus across a reorder. Verify
// the actual 32-bit identity used by Etch as well as the string contract.
bool index_choices(InlaySurface* s, const char* component, uint32_t off, uint32_t count) {
    uint32_t capacity = 8u;
    while (capacity < count * 2u) capacity *= 2u;
    uint32_t local[32] = {};
    auto* slots = capacity <= 32u ? local : static_cast<uint32_t*>(js_mallocz(s->js, capacity * sizeof(uint32_t)));
    if (!slots) return false;
    bool ok = true;
    for (uint32_t i = 0; i < count; ++i) {
        auto& item = s->tree.choice_items[off + i];
        const auto value = inlay_ui_slice(s, item.value);
        item.key = inlay_fnv1a_32(value.chars, value.length);
        uint32_t slot = item.key & (capacity - 1u);
        while (slots[slot]) {
            const uint32_t earlier = slots[slot] - 1u;
            const auto& prev = s->tree.choice_items[off + earlier];
            if (prev.key == item.key) {
                const auto other = inlay_ui_slice(s, prev.value);
                const bool equal = value.length == other.length &&
                    (!value.length || !std::memcmp(value.chars, other.chars, value.length));
                JS_ThrowTypeError(s->js, "%s items[%u] and items[%u] have %s; assign distinct values",
                                  component, earlier, i, equal ? "duplicate values" : "colliding identities");
                ok = false;
                break;
            }
            slot = (slot + 1u) & (capacity - 1u);
        }
        if (!ok) break;
        slots[slot] = i + 1u;
    }
    if (slots != local) js_free(s->js, slots);
    return ok;
}

bool parse_choice_items(InlaySurface* s, JSValueConst arr, const char* component,
                        uint32_t* out_off, uint32_t* out_cnt) {
    *out_off = 0u;
    *out_cnt = 0u;
    if (!JS_IsArray(arr)) return true;
    uint32_t raw_len = 0u;
    if (!read_array_length(s, arr, &raw_len) || raw_len == 0u) return true;
    const uint32_t count = raw_len;
    if (count > kMaxChoiceItems - s->tree.choice_item_count) {
        JS_ThrowRangeError(s->js, "%s has %u items; %u group items remain in this surface. Use a VirtualList for large sets",
                           component, count, kMaxChoiceItems - s->tree.choice_item_count);
        return false;
    }
    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.choice_items, s->tree.choice_item_count,
                                             s->tree.choice_item_cap, count, kMaxChoiceItems);
    if (off == INLAY_UI_NONE) return false;
    for (uint32_t i = 0u; i < count; ++i) {
        ChoiceItemSpec item = {};
        item.icon_id = uint16_t(ETCH_INVALID_ICON);
        const JSValue iv = JS_GetPropertyUint32(s->js, arr, i);
        if (JS_IsException(iv)) return false;
        if (JS_IsObject(iv) && !JS_IsNull(iv)) {
            item.label = inlay_ui_string_slice_prop(s, iv, "label");
            if (!item.label.len && !JS_HasException(s->js)) item.label = inlay_ui_string_slice_prop(s, iv, "text");
            if (!JS_HasException(s->js)) {
                const JSValue value = JS_GetPropertyStr(s->js, iv, "value");
                if (!JS_IsException(value)) {
                    item.value = JS_IsUndefined(value) ? item.label : inlay_ui_copy_text_slice(s, value);
                }
                JS_FreeValue(s->js, value);
            }
            if (!item.label.len) item.label = item.value;
            if (!JS_HasException(s->js)) item.description = inlay_ui_string_slice_prop(s, iv, "description");
            if (!JS_HasException(s->js)) item.disabled = inlay_ui_bool_prop(s, iv, "disabled");
            uint32_t ic = 0u;
            if (!JS_HasException(s->js) && inlay_ui_opt_uint_prop(s, iv, "iconId", ETCH_MAX_VECTOR_ICONS - 1u, &ic)) {
                item.icon_id = static_cast<uint16_t>(ic);
                item.has_icon = true;
            }
        } else if (!JS_IsUndefined(iv) && !JS_IsNull(iv)) {
            const TextSlice sl = inlay_ui_copy_text_slice(s, iv);
            item.label = sl;
            item.value = sl;
        }
        JS_FreeValue(s->js, iv);
        if (JS_HasException(s->js)) return false;
        s->tree.choice_items[off + i] = item;
    }
    if (!index_choices(s, component, off, count)) return false;
    *out_off = off;
    *out_cnt = count;
    return true;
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
    uint32_t end = host_off;
    for (; end < len && val[end] != '/' && val[end] != '?' && val[end] != '#'; ++end) {
        if (val[end] == '@') host_off = end + 1u;
        if (val[end] == '\\') return false;
    }
    if (host_off >= end || val[host_off] == '.' || val[host_off] == ':') return false;
    uint32_t port = host_off;
    if (val[host_off] == '[') {
        while (port < end && val[port] != ']') ++port;
        if (port == end || port == host_off + 1u) return false;
        ++port;
    } else {
        while (port < end && val[port] != ':') ++port;
    }
    if (!inlay_url::valid_host(val + host_off, port - host_off)) return false;
    if (port == end) return true;
    if (val[port++] != ':' || port == end) return false;
    uint32_t number = 0;
    for (; port < end; ++port) {
        if (val[port] < '0' || val[port] > '9') return false;
        number = number * 10u + uint32_t(val[port] - '0');
        if (number > 65535u) return false;
    }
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
    for (size_t pos = 0; pos < byte_len;) {
        const uint32_t cp = inlay_utf8_next(val, byte_len, &pos);
        if ((cp >= 9u && cp <= 13u) || cp == 0x20u || cp == 0x85u || cp == 0xa0u || cp == 0x1680u ||
            (cp >= 0x2000u && cp <= 0x200au) || cp == 0x2028u || cp == 0x2029u || cp == 0x202fu ||
            cp == 0x205fu || cp == 0x3000u) continue;
        non_ws = true;
        break;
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

} // namespace

MobileInputProps inlay_ui_parse_mobile_input(InlaySurface* s, JSValueConst props) {
    MobileInputProps input{};
    constexpr const char* kind_names[] = {"text", "email", "number", "phone", "url", "search", "password"};
    constexpr const char* cap_names[] = {"none", "sentences", "words", "letters"};
    const auto parse_choice = [&](const char* prop, const char* const* names, size_t count) {
        const JSValue value = JS_GetPropertyStr(s->js, props, prop);
        int choice = -1;
        if (JS_IsString(value)) {
            size_t length = 0u;
            const char* chars = JS_ToCStringLen(s->js, &length, value);
            if (chars) {
                for (size_t i = 0u; i < count; ++i) {
                    if (inlay_ui_str_eq(chars, length, names[i])) {
                        choice = static_cast<int>(i);
                        break;
                    }
                }
                if (names == kind_names && inlay_ui_str_eq(chars, length, "tel")) choice = ETCH_TEXT_INPUT_KIND_PHONE;
                JS_FreeCString(s->js, chars);
            }
        }
        JS_FreeValue(s->js, value);
        return choice;
    };
    int kind = parse_choice("inputKind", kind_names, SDL_arraysize(kind_names));
    if (kind < 0) kind = parse_choice("type", kind_names, SDL_arraysize(kind_names));
    if (kind >= 0) input.kind = static_cast<EtchTextInputKind>(kind);
    if (inlay_ui_bool_prop(s, props, "password")) input.kind = ETCH_TEXT_INPUT_KIND_PASSWORD;
    const int capitalization = parse_choice("capitalization", cap_names, SDL_arraysize(cap_names));
    if (capitalization >= 0) input.capitalization = static_cast<EtchTextCapitalization>(capitalization);
    bool autocorrect = true;
    inlay_ui_opt_bool_prop(s, props, "autocorrect", &autocorrect);
    input.disable_autocorrect = !autocorrect;
    input.hide_touch_handles = inlay_ui_bool_prop(s, props, "hideTouchHandles");
    return input;
}

bool inlay_ui_parse_radio_group_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.radio_group_specs, s->tree.radio_group_spec_count,
                                             s->tree.radio_group_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    RadioGroupSpec spec = {};
    spec.on_change_handler = INLAY_UI_NONE;
    if (has_props) {
        {
            const JSValue vv = JS_GetPropertyStr(s->js, props, "value");
            if (!JS_IsUndefined(vv) && !JS_IsNull(vv)) {
                spec.has_value = true;
                spec.value = inlay_ui_copy_text_slice(s, vv);
            }
            JS_FreeValue(s->js, vv);
        }
        if (JS_HasException(s->js)) return false;
        {
            const JSValue dv = JS_GetPropertyStr(s->js, props, "defaultValue");
            if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
                spec.has_default_value = true;
                spec.default_value = inlay_ui_copy_text_slice(s, dv);
            }
            JS_FreeValue(s->js, dv);
        }
        if (JS_HasException(s->js)) return false;
        spec.field_name = inlay_ui_string_slice_prop(s, props, "name");
        if (JS_HasException(s->js)) return false;
        spec.required = inlay_ui_bool_prop(s, props, "required");
        auto dir_cb = [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "row") || inlay_ui_str_eq(ch, n, "horizontal")) {
                spec.horizontal = true; return true;
            }
            return false;
        };
        if (!peek_str_prop(s, props, "direction", dir_cb)) {
            peek_str_prop(s, props, "orientation", dir_cb);
        }
        const JSValue items_v = JS_GetPropertyStr(s->js, props, "items");
        const bool ok_items = parse_choice_items(s, items_v, "RadioGroup", &spec.item_off, &spec.item_cnt);
        JS_FreeValue(s->js, items_v);
        if (!ok_items || JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onChange", &spec.on_change_action, &spec.on_change_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.radio_group_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_toggle_group_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.toggle_group_specs, s->tree.toggle_group_spec_count,
                                             s->tree.toggle_group_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    ToggleGroupSpec spec = {};
    spec.on_change_handler = INLAY_UI_NONE;
    if (has_props) {
        spec.multiple = inlay_ui_bool_prop(s, props, "multiple");
        peek_str_prop(s, props, "variant", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "outline")) { spec.outline = true; return true; }
            return false;
        });
        const JSValue items_v = JS_GetPropertyStr(s->js, props, "items");
        const bool ok_items = parse_choice_items(s, items_v, "ToggleGroup", &spec.item_off, &spec.item_cnt);
        JS_FreeValue(s->js, items_v);
        if (!ok_items || JS_HasException(s->js)) return false;

        if (spec.multiple) {
            const JSValue vals_v = JS_GetPropertyStr(s->js, props, "values");
            if (JS_IsArray(vals_v)) {
                uint32_t vlen = 0u;
                if (read_array_length(s, vals_v, &vlen)) {
                    for (uint32_t vi = 0u; vi < vlen; ++vi) {
                        const JSValue vv = JS_GetPropertyUint32(s->js, vals_v, vi);
                        const EtchStr vs = inlay_ui_copy_text(s, vv);
                        JS_FreeValue(s->js, vv);
                        for (uint32_t ii = 0u; ii < spec.item_cnt; ++ii) {
                            const EtchStr iv = inlay_ui_slice(s, s->tree.choice_items[spec.item_off + ii].value);
                            if (iv.length == vs.length && (!iv.length || std::memcmp(iv.chars, vs.chars, iv.length) == 0)) {
                                s->tree.choice_items[spec.item_off + ii].selected = true;
                            }
                        }
                    }
                }
            }
            JS_FreeValue(s->js, vals_v);
        } else {
            const JSValue value = JS_GetPropertyStr(s->js, props, "value");
            spec.has_value = JS_IsString(value);
            if (spec.has_value) spec.value = inlay_ui_copy_text_slice(s, value);
            JS_FreeValue(s->js, value);
        }
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onChange", &spec.on_change_action, &spec.on_change_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.toggle_group_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_color_picker_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.color_picker_specs, s->tree.color_picker_spec_count,
                                             s->tree.color_picker_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    ColorPickerSpec spec = {};
    spec.value = etch_rgba8(59, 130, 246, 255);
    spec.on_change_handler = INLAY_UI_NONE;
    if (has_props) {
        ColorRef cr = {};
        if (parse_color_prop(s, props, "value", &cr) && cr.set && cr.token == TokNone) {
            spec.value = cr.rgba;
            spec.has_value = true;
        }
        ColorRef dcr = {};
        if (!spec.has_value && parse_color_prop(s, props, "defaultValue", &dcr) && dcr.set && dcr.token == TokNone) {
            spec.default_value = dcr.rgba;
            spec.has_default_value = true;
        }
        JSValue pre_v = JS_GetPropertyStr(s->js, props, "presets");
        if (JS_IsUndefined(pre_v) && !JS_HasException(s->js)) {
            JS_FreeValue(s->js, pre_v);
            pre_v = JS_GetPropertyStr(s->js, props, "swatches");
        }
        if (JS_IsArray(pre_v)) {
            uint32_t plen = 0u;
            if (read_array_length(s, pre_v, &plen)) {
                for (uint32_t i = 0u; i < plen && spec.preset_count < 16u; ++i) {
                    const JSValue pv = JS_GetPropertyUint32(s->js, pre_v, i);
                    const char* ps = JS_ToCString(s->js, pv);
                    if (ps) {
                        const ColorRef pcr = inlay_ui_parse_color(ps, std::strlen(ps));
                        if (pcr.set && pcr.token == TokNone) spec.presets[spec.preset_count++] = pcr.rgba;
                        JS_FreeCString(s->js, ps);
                    }
                    JS_FreeValue(s->js, pv);
                }
            }
        }
        JS_FreeValue(s->js, pre_v);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onChange", &spec.on_change_action, &spec.on_change_handler);
        if (JS_HasException(s->js)) return false;
    }
    if (spec.preset_count == 0u) {
        const EtchColor defs[6] = {
            etch_rgba8(239, 68, 68, 255), etch_rgba8(245, 158, 11, 255),
            etch_rgba8(34, 197, 94, 255), etch_rgba8(59, 130, 246, 255),
            etch_rgba8(168, 85, 247, 255), etch_rgba8(236, 72, 153, 255)
        };
        for (uint32_t i = 0u; i < 6u; ++i) spec.presets[i] = defs[i];
        spec.preset_count = 6u;
    }
    s->tree.color_picker_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_view_zone_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    uint32_t zid = 0u;
    if (has_props) {
        inlay_ui_opt_uint_prop(s, props, "zoneId", UINT32_MAX, &zid);
        if (JS_HasException(s->js)) return false;
    }
    st.int_value = static_cast<int32_t>(zid);
    return true;
}

namespace {
// Tabs, segmented controls, radio buttons and listboxes skip unavailable choices
// identically. Home/End and arrow keys wrap in visual order for horizontal rows.
struct ChoiceNav { int direction; bool edge; };
ChoiceNav choice_navigation(bool vertical, bool rtl, bool text_edit = false) noexcept {
    if (!text_edit) {
        if (etch_consume_key_pressed(SDLK_HOME, false)) return {1, true};
        if (etch_consume_key_pressed(SDLK_END, false)) return {-1, true};
    }
    if (etch_consume_key_pressed(vertical ? SDLK_DOWN : SDLK_RIGHT, true)) return {!vertical && rtl ? -1 : 1, false};
    if (etch_consume_key_pressed(vertical ? SDLK_UP : SDLK_LEFT, true)) return {!vertical && rtl ? 1 : -1, false};
    return {};
}

// Each caller supplies the index mapping (direct, declarative or filtered).
template<class Disabled>
int32_t enabled_choice(ChoiceNav nav, uint32_t count, uint32_t current, Disabled disabled) noexcept {
    if (!nav.direction || !count) return -1;
    uint32_t at = nav.edge ? (nav.direction > 0 ? count - 1 : 0) : current;
    for (uint32_t step = 0; step < count; ++step) {
        at = (at + (nav.direction > 0 ? 1u : count - 1)) % count;
        if (!disabled(at)) return int32_t(at);
    }
    return -1;
}

struct GroupFocus {
    int32_t activate = -1;
    uint32_t stop = INLAY_UI_NONE;
};

// Only one group can own the keyboard. Keep the prior visual index so a
// reactive removal can hand focus to a neighbour without changing the model.
void remember_choice(InlaySurface* s, uint32_t group, uint32_t member, uint32_t index) noexcept {
    auto* ex = inlay_ui_ext(s);
    ex->choice_group = group;
    ex->choice_member = member;
    ex->choice_index = index;
    ex->choice_frame = s->frame_counter;
}

template<class Enabled, class Member>
int32_t recover_choice(InlaySurface* s, uint32_t group, uint32_t count, Enabled enabled, Member member) noexcept {
    auto* ex = inlay_ui_ext(s);
    if (ex->choice_group != group || !ex->choice_member || !etch_focused(ex->choice_member) ||
        ex->choice_frame + 1u < s->frame_counter) return -1;
    const uint32_t pivot = std::min(count, ex->choice_index);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t at = i < count - pivot ? pivot + i : count - i - 1u;
        if (!enabled(at)) continue;
        etch_request_focus(member(at));
        remember_choice(s, group, member(at), at);
        return int32_t(at);
    }
    etch_request_focus(0);
    ex->choice_member = 0;
    return -1;
}

GroupFocus group_navigation(InlaySurface* s, uint32_t id, uint32_t offset,
                            uint32_t count, bool vertical, bool disabled, bool multiple,
                            bool has_value, EtchStr value) noexcept {
    GroupFocus result{};
    if (disabled) return result;
    const uint32_t focus = etch_focused_id();
    const auto* items = s->tree.choice_items;
    bool selected_stop = false;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& item = items[offset + i];
        if (item.disabled) continue;
        if (focus && focus == etch_id_index(id, item.key)) {
            const auto nav = choice_navigation(vertical, inlay_ui_ext(s)->draw_is_rtl);
            result.activate = enabled_choice(nav, count, i, [&](uint32_t at) { return items[offset + at].disabled; });
            result.stop = result.activate >= 0 ? uint32_t(result.activate) : i;
            const uint32_t target = etch_id_index(id, items[offset + result.stop].key);
            if (result.activate >= 0) etch_request_focus(target);
            remember_choice(s, id, target, result.stop);
            return result;
        }
        if (result.stop == INLAY_UI_NONE) result.stop = i;
        if (!selected_stop) {
            const auto iv = inlay_ui_slice(s, item.value);
            selected_stop = multiple ? item.selected : has_value && iv.length == value.length &&
                (!iv.length || !std::memcmp(iv.chars, value.chars, iv.length));
            if (selected_stop) result.stop = i;
        }
    }
    const auto recovered = recover_choice(s, id, count,
        [&](uint32_t i) { return !items[offset + i].disabled; },
        [&](uint32_t i) { return etch_id_index(id, items[offset + i].key); });
    if (recovered >= 0) result.stop = uint32_t(recovered);
    return result;
}

void mark_field_invalid(uint32_t id) noexcept {
    EtchA11yOverrideDesc ov{};
    ov.element_id = id;
    ov.add_states = ETCH_A11Y_STATE_INVALID;
    etch_set_a11y_override(&ov);
}
void choice_semantics(uint32_t id, EtchA11yRole role, EtchStr label, bool selected, bool disabled) noexcept {
    if (disabled && etch_focused(id)) etch_request_focus(0u);
    EtchA11yOverrideDesc ov{};
    ov.element_id = id;
    ov.role = role;
    ov.label = label;
    ov.add_states = (selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u) |
                    (disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u);
    if (selected && role == ETCH_A11Y_RADIO) ov.add_states |= ETCH_A11Y_STATE_CHECKED;
    ov.actions_mask = disabled ? 0u : etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS);
    ov.has_role = ov.has_label = ov.has_actions_mask = true;
    etch_set_a11y_override(&ov);
}

float segment_height(const EtchControlMetrics& m, EtchPadding pad) noexcept {
    return std::fmax(m.min_target, m.height - pad.top - pad.bottom);
}
} // namespace

void inlay_ui_draw_radio_group_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                             const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.radio_group_spec_count) return;
    const RadioGroupSpec& spec = s->tree.radio_group_specs[st.ext_idx];
    UncontrolledControlSlot* rg_us = spec.has_value ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
    if (rg_us && !rg_us->initialized) {
        rg_us->initialized = true;
        if (spec.has_default_value) {
            inlay_ui_uncontrolled_set_str(s, rg_us, inlay_ui_slice(s, spec.default_value));
        }
    }
    EtchStr cur_val = spec.has_value
        ? inlay_ui_slice(s, spec.value)
        : (rg_us && rg_us->str_val ? EtchStr{rg_us->str_val, rg_us->str_len, false} : EtchStr{});
    bool has_selection = spec.has_value || (rg_us && rg_us->has_str_val);
    if (has_selection) {
        bool in_items = false;
        for (uint32_t i = 0u; i < spec.item_cnt; ++i) {
            const EtchStr iv = inlay_ui_slice(s, s->tree.choice_items[spec.item_off + i].value);
            if (cur_val.length == iv.length && (!iv.length || !std::memcmp(cur_val.chars, iv.chars, iv.length))) {
                in_items = true;
                break;
            }
        }
        if (!in_items) {
            if (rg_us) {
                rg_us->has_str_val = false;
                rg_us->str_len = 0u;
                if (rg_us->str_val) rg_us->str_val[0] = '\0';
            }
            cur_val = {};
            has_selection = false;
        }
    }
    const auto m = inlay_ui_control_metrics(s, st);
    const float font_px = inlay_ui_control_font(st, m);
    const auto nav = group_navigation(s, id, spec.item_off, spec.item_cnt,
                                      !spec.horizontal, (st.flags & NfDisabled) != 0u, false, has_selection, cur_val);
    const auto* form = inlay_ui_ext(s)->active_form;
    const bool show_invalid = form && form->show_errors && spec.field_name.len && spec.required &&
                              !cur_val.length && !(st.flags & NfDisabled);

    auto wrap = etch_box_desc_default();
    wrap.axis = spec.horizontal ? ETCH_AXIS_ROW : ETCH_AXIS_COL;
    wrap.width = etch_sizing_fit(0.f, 0.f);
    wrap.height = etch_sizing_fit(0.f, 0.f);
    wrap.gap = (st.flags & NfHasGap) ? st.gap : (spec.horizontal ? m.inset_x : 0.f);
    inlay_ui_populate_box_desc(s, st, theme, id, wrap, use_layer);
    wrap.axis = spec.horizontal ? ETCH_AXIS_ROW : ETCH_AXIS_COL;
    etch_begin_box(&wrap);
    EtchA11yOverrideDesc group{};
    group.element_id = id;
    group.role = ETCH_A11Y_RADIO_GROUP;
    group.has_role = true;
    if (show_invalid) group.add_states = ETCH_A11Y_STATE_INVALID;
    etch_set_a11y_override(&group);

    uint32_t first_rid = 0;
    for (uint32_t i = 0u; i < spec.item_cnt; ++i) {
        const ChoiceItemSpec& item = s->tree.choice_items[spec.item_off + i];
        const EtchStr iv = inlay_ui_slice(s, item.value);
        const EtchStr il = inlay_ui_slice(s, item.label);
        const bool selected = has_selection && (cur_val.length == iv.length) &&
                              (!cur_val.length || std::memcmp(cur_val.chars, iv.chars, cur_val.length) == 0);
        const bool dis = item.disabled || ((st.flags & NfDisabled) != 0u);
        const uint32_t rid = etch_id_index(id, item.key);
        if (!dis && !first_rid) first_rid = rid;

        auto row = etch_box_desc_default();
        row.id = rid;
        row.axis = ETCH_AXIS_ROW;
        row.width = etch_sizing_fit(m.min_target, 0.f);
        row.height = etch_sizing_fit(m.height, 0.f);
        row.gap = m.gap;
        row.align_y = ETCH_ALIGN_Y_CENTER;
        row.focusable = nav.stop == i;
        etch_begin_box(&row);

        choice_semantics(rid, ETCH_A11Y_RADIO, inlay_ui_frame_text(s, il), selected, dis);
        if (show_invalid && !dis) mark_field_invalid(rid);

        auto dot_outer = etch_box_desc_default();
        dot_outer.width = dot_outer.height = etch_sizing_fixed(m.indicator);
        dot_outer.radius = etch_corners_all(m.indicator * .5f);
        const float weight = etch_choice_progress(rid, selected);
        dot_outer.border_width = 1.5f + .5f * weight;
        const float hot = dis ? 0.f : etch_interaction_feedback(rid, etch_spring_spec_snappy()).hover;
        const auto edge = etch_color_lerp_oklab(theme.text_muted, theme.accent, hot);
        dot_outer.border_color = dis ? theme.border_subtle : show_invalid ? theme.danger : etch_color_lerp_oklab(edge, theme.accent, weight);
        dot_outer.align_x = ETCH_ALIGN_X_CENTER;
        dot_outer.align_y = ETCH_ALIGN_Y_CENTER;
        etch_begin_box(&dot_outer);
        if (weight > 0.f) {
            auto dot_inner = etch_box_desc_default();
            dot_inner.width = dot_inner.height = etch_sizing_fixed(m.indicator * .5f * weight);
            dot_inner.radius = etch_corners_all(m.indicator * .25f);
            dot_inner.background = dis ? theme.text_disabled : theme.accent;
            etch_box(&dot_inner);
        }
        etch_end_box();

        auto col = etch_box_desc_default();
        col.axis = ETCH_AXIS_COL;
        col.width = etch_sizing_fit(0.f, 0.f);
        col.height = etch_sizing_fit(0.f, 0.f);
        col.gap = 1.f;
        etch_begin_box(&col);
        auto td = etch_text_desc_default();
        td.font_size_px = font_px;
        td.color = dis ? theme.text_disabled : resolve_ref(st.color, theme, theme.text_primary);
        td.wrap = false;
        etch_text(inlay_ui_frame_text(s, il), &td);
        if (item.description.len > 0u) {
            auto dd = etch_text_desc_default();
            dd.font_size_px = std::fmax(10.5f, font_px - 2.f);
            dd.color = theme.text_muted;
            dd.wrap = false;
            etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, item.description)), &dd);
        }
        etch_end_box();
        etch_end_box();

        if (!dis) {
            if (etch_hovered(rid)) etch_set_cursor(ETCH_CURSOR_HAND);
            const bool activated = is_activated(rid);
            if (activated) {
                if (!etch_focused(rid)) etch_request_focus(rid);
                remember_choice(s, id, rid, i);
            }
            if ((activated || nav.activate == int32_t(i)) && !selected) {
                if (rg_us) {
                    inlay_ui_uncontrolled_set_str(s, rg_us, iv);
                    has_selection = true;
                    cur_val = rg_us->str_val ? EtchStr{rg_us->str_val, rg_us->str_len, false} : EtchStr{};
                    etch_request_redraw(s->etch);
                }
                if (has_event(spec.on_change_action, spec.on_change_handler)) {
                    auto jb = frame_json_begin(s->etch, frame_json_cap(iv.length, 8u));
                    frame_json_quoted(jb, iv);
                    queue_slice_event(s, events, spec.on_change_action, spec.on_change_handler, frame_json_finish(jb), true);
                }
            }
        }
    }
    etch_end_box();

    if ((st.flags & NfDisabled) == 0u && inlay_ui_ext(s)->active_form && spec.field_name.len > 0u) {
        const bool valid = !spec.required || cur_val.length > 0u;
        const EtchStr err = valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
        (void)inlay_ui_form_push_field(s, inlay_ui_ext(s)->active_form, {
            first_rid, inlay_ui_frame_text(s, inlay_ui_slice(s, spec.field_name)),
            inlay_ui_frame_text(s, cur_val), err, valid, false
        });
    }
}

void inlay_ui_draw_toggle_group_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                              const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.toggle_group_spec_count) return;
    const ToggleGroupSpec& spec = s->tree.toggle_group_specs[st.ext_idx];
    const EtchStr cur_val = inlay_ui_slice(s, spec.value);
    const auto m = inlay_ui_control_metrics(s, st);
    const float font_px = inlay_ui_control_font(st, m);
    const auto nav = group_navigation(s, id, spec.item_off, spec.item_cnt, false,
                                      (st.flags & NfDisabled) != 0u, spec.multiple, spec.has_value, cur_val);

    auto wrap = etch_box_desc_default();
    wrap.axis = ETCH_AXIS_ROW;
    wrap.width = etch_sizing_fit(0.f, 0.f);
    wrap.height = etch_sizing_fit(0.f, 0.f);
    wrap.padding = etch_padding_all(2.f);
    wrap.gap = 2.f;
    wrap.background = spec.outline ? EtchColor{} : theme.surface_subtle;
    wrap.border_width = 1.f;
    wrap.border_color = theme.border_subtle;
    wrap.radius = etch_corners_all(theme.radius_control_px);
    inlay_ui_populate_box_desc(s, st, theme, id, wrap, use_layer);
    wrap.axis = ETCH_AXIS_ROW;
    etch_begin_box(&wrap);

    for (uint32_t i = 0u; i < spec.item_cnt; ++i) {
        const ChoiceItemSpec& item = s->tree.choice_items[spec.item_off + i];
        const EtchStr iv = inlay_ui_slice(s, item.value);
        const EtchStr il = inlay_ui_slice(s, item.label);
        const bool active = spec.multiple
            ? item.selected
            : (spec.has_value && (cur_val.length == iv.length) && (!cur_val.length || std::memcmp(cur_val.chars, iv.chars, cur_val.length) == 0));
        const bool dis = item.disabled || ((st.flags & NfDisabled) != 0u);
        const uint32_t tid = etch_id_index(id, item.key);

        auto seg = etch_box_desc_default();
        seg.id = tid;
        seg.axis = ETCH_AXIS_ROW;
        seg.width = wrap.width.kind == ETCH_SIZING_FIT ? etch_sizing_fit(m.min_target, 0.f) : etch_sizing_grow(m.min_target, 0.f);
        seg.height = etch_sizing_fit(segment_height(m, wrap.padding), 0.f);
        seg.padding = etch_padding_xy(m.inset_x, 0.f);
        seg.gap = m.gap;
        seg.align_x = ETCH_ALIGN_X_CENTER;
        seg.align_y = ETCH_ALIGN_Y_CENTER;
        seg.radius = etch_corners_all(std::fmax(2.f, theme.radius_control_px - 2.f));
        const float weight = etch_choice_progress(tid, active);
        seg.background = etch_color_lerp_oklab(etch_color_transparent(), theme.surface_selected, weight);
        seg.border_width = 1.f;
        seg.border_color = etch_color_lerp_oklab(etch_color_transparent(), dis ? theme.text_disabled : theme.accent, weight * .52f);
        if (!dis && allows_hover(s)) {
            seg.hover_background = etch_color_lerp_oklab(theme.surface_hover, theme.surface_selected, weight);
        }
        if (!dis) seg.press_background = theme.surface_active;
        seg.focusable = nav.stop == i;
        etch_begin_box(&seg);
        choice_semantics(tid, ETCH_A11Y_BUTTON, inlay_ui_frame_text(s, il), active, dis);

        if (item.has_icon && item.icon_id != ETCH_INVALID_ICON) {
            auto ic = etch_icon_desc_default();
            ic.icon_id = item.icon_id;
            ic.size_px = font_px;
            ic.color = active ? theme.accent : theme.text_secondary;
            etch_icon(&ic);
        }
        auto td = etch_text_desc_default();
        td.font_size_px = font_px;
        td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MEDIUM);
        td.color = dis ? theme.text_disabled : etch_color_lerp_oklab(theme.text_secondary, theme.accent, weight);
        td.ellipsis = true;
        td.wrap = false;
        etch_text(inlay_ui_frame_text(s, il), &td);
        etch_end_box();

        if (!dis) {
            if (etch_hovered(tid)) etch_set_cursor(ETCH_CURSOR_HAND);
            const bool activated = is_activated(tid);
            if (activated) {
                if (!etch_focused(tid)) etch_request_focus(tid);
                remember_choice(s, id, tid, i);
            }
            if ((activated || (!spec.multiple && nav.activate == int32_t(i) && !active)) &&
                has_event(spec.on_change_action, spec.on_change_handler)) {
                if (spec.multiple) {
                    uint32_t raw_bytes = 0u, sel_cnt = 0u;
                    for (uint32_t j = 0u; j < spec.item_cnt; ++j) {
                        const ChoiceItemSpec& cj = s->tree.choice_items[spec.item_off + j];
                        const bool next_sel = (j == i) ? !cj.selected : cj.selected;
                        if (!next_sel) continue;
                        raw_bytes += cj.value.len;
                        ++sel_cnt;
                    }
                    auto jb = frame_json_begin(s->etch, frame_json_cap(raw_bytes, sel_cnt * 3u + 8u));
                    frame_json_lit(jb, "[");
                    bool first = true;
                    for (uint32_t j = 0u; j < spec.item_cnt; ++j) {
                        const ChoiceItemSpec& cj = s->tree.choice_items[spec.item_off + j];
                        const bool next_sel = (j == i) ? !cj.selected : cj.selected;
                        if (!next_sel) continue;
                        if (!first) frame_json_lit(jb, ",");
                        first = false;
                        frame_json_quoted(jb, inlay_ui_slice(s, cj.value));
                    }
                    frame_json_lit(jb, "]");
                    queue_slice_event(s, events, spec.on_change_action, spec.on_change_handler, frame_json_finish(jb), true);
                } else if (!active) {
                    auto jb = frame_json_begin(s->etch, frame_json_cap(iv.length, 8u));
                    frame_json_quoted(jb, iv);
                    queue_slice_event(s, events, spec.on_change_action, spec.on_change_handler, frame_json_finish(jb), true);
                }
            }
        }
    }
    etch_end_box();
}

void inlay_ui_draw_color_picker_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                              const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.color_picker_spec_count) return;
    const ColorPickerSpec& spec = s->tree.color_picker_specs[st.ext_idx];
    const bool disabled = (st.flags & NfDisabled) != 0u;
    auto rgb_eq = [](EtchColor a, EtchColor b) noexcept { return a.r == b.r && a.g == b.g && a.b == b.b; };

    bool cslot_created = false;
    const uint32_t cslot_idx = inlay_ui_lru_acquire_slot(
        s->color_picker_states, s->color_picker_state_count, s->color_picker_state_cap,
        4u, 32u, s->desc.max_nodes, id, s->frame_counter, &cslot_created);
    ColorPickerSlot* cslot = (cslot_idx != INLAY_UI_NONE) ? &s->color_picker_states[cslot_idx] : nullptr;
    if (cslot && cslot_created) {
        cslot->h = 217.f;
        cslot->s = 0.76f;
        cslot->v = 0.96f;
    }
    if (cslot) {
        const bool need_init = !cslot->initialized;
        const bool prop_changed = spec.has_value && (!cslot->has_last_prop || !rgb_eq(spec.value, cslot->last_prop_rgb));
        if (need_init || prop_changed) {
            const EtchColor src_col = spec.has_value ? spec.value
                                    : (spec.has_default_value ? spec.default_value : spec.value);
            float nh = cslot->h, ns = cslot->s, nv = cslot->v;
            rgb_to_hsv(src_col, &nh, &ns, &nv);
            if (need_init || (ns > 0.001f && nv > 0.001f)) cslot->h = nh;
            cslot->s = ns;
            cslot->v = nv;
            cslot->initialized = true;
            cslot->last_prop_rgb = src_col;
            cslot->has_last_prop = true;
            cslot->hex_dirty = false;
        }
    }
    float cur_h = cslot ? cslot->h : 217.f;
    float cur_s = cslot ? cslot->s : 0.76f;
    float cur_v = cslot ? cslot->v : 0.96f;
    bool changed = false;

    const float pad_w = 200.f;
    const float pad_h = 120.f;
    auto card = etch_box_desc_default();
    card.axis = ETCH_AXIS_COL;
    card.width = etch_sizing_fixed(pad_w + 20.f);
    card.height = etch_sizing_fit(0.f, 0.f);
    card.padding = etch_padding_all(10.f);
    card.gap = 8.f;
    card.background = theme.bg_surface;
    card.border_color = theme.border_subtle;
    card.border_width = 1.f;
    card.radius = etch_corners_all(theme.radius_panel_px);
    inlay_ui_populate_box_desc(s, st, theme, id, card, use_layer);
    card.axis = ETCH_AXIS_COL;
    etch_begin_box(&card);
    if (disabled) {
        etch_emit_a11y_node(id, ETCH_A11Y_GROUP, EtchStr{}, EtchStr{}, uint32_t(ETCH_A11Y_STATE_DISABLED), 0u, 0.f, {});
    }

    // 1. SV 2D Pad
    const uint32_t sv_id = etch_id_index(id, 0xC001u);
    if (disabled && etch_focused(sv_id)) etch_request_focus(0u);
    auto sv_box = etch_box_desc_default();
    sv_box.id = sv_id;
    sv_box.width = etch_sizing_fixed(pad_w);
    sv_box.height = etch_sizing_fixed(pad_h);
    sv_box.radius = etch_corners_all(6.f);
    sv_box.clip_children = true;
    sv_box.focusable = !disabled;
    etch_begin_box(&sv_box);
    {
        const EtchColor hue_col = hsv_to_rgb(cur_h, 1.f, 1.f);
        auto r1 = etch_rect_draw_desc_default();
        r1.rect = {0.f, 0.f, pad_w, pad_h};
        set_rect_linear_gradient(r1, etch_rgba8(255, 255, 255, 255), hue_col, 1.f, 0.f);
        etch_draw_rect(&r1);
        auto r2 = etch_rect_draw_desc_default();
        r2.rect = {0.f, 0.f, pad_w, pad_h};
        set_rect_linear_gradient(r2, etch_rgba8(0, 0, 0, 0), etch_rgba8(0, 0, 0, 255), 0.f, 1.f);
        etch_draw_rect(&r2);
        const float cx = cur_s * pad_w;
        const float cy = (1.f - cur_v) * pad_h;
        auto dot = etch_rect_draw_desc_default();
        dot.rect = {cx - 5.f, cy - 5.f, 10.f, 10.f};
        dot.radius = etch_corners_all(5.f);
        dot.fill = hsv_to_rgb(cur_h, cur_s, cur_v);
        dot.border_color = etch_rgba8(255, 255, 255, 255);
        dot.border_width = 2.f;
        etch_draw_rect(&dot);
    }
    etch_end_box();
    if (!disabled && etch_pressed(sv_id)) {
        const EtchRect b = etch_element_bounds(sv_id);
        const EtchVec2 p = etch_pointer_pos();
        if (b.w > 1.f && b.h > 1.f) {
            cur_s = std::fmin(1.f, std::fmax(0.f, (p.x - b.x) / b.w));
            cur_v = std::fmin(1.f, std::fmax(0.f, 1.f - (p.y - b.y) / b.h));
            changed = true;
        }
    } else if (!disabled && etch_focused(sv_id)) {
        if (etch_key_pressed(SDLK_LEFT, true))  { cur_s = std::fmax(0.f, cur_s - 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_RIGHT, true)) { cur_s = std::fmin(1.f, cur_s + 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_UP, true))    { cur_v = std::fmin(1.f, cur_v + 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_DOWN, true))  { cur_v = std::fmax(0.f, cur_v - 0.05f); changed = true; }
    }

    // 2. Hue Slider Bar
    const uint32_t hue_id = etch_id_index(id, 0xC002u);
    if (disabled && etch_focused(hue_id)) etch_request_focus(0u);
    auto hue_box = etch_box_desc_default();
    hue_box.id = hue_id;
    hue_box.width = etch_sizing_fixed(pad_w);
    hue_box.height = etch_sizing_fixed(14.f);
    hue_box.radius = etch_corners_all(7.f);
    hue_box.clip_children = true;
    hue_box.focusable = !disabled;
    etch_begin_box(&hue_box);
    {
        const EtchColor stops[7] = {
            etch_rgba8(255, 0, 0, 255), etch_rgba8(255, 255, 0, 255),
            etch_rgba8(0, 255, 0, 255), etch_rgba8(0, 255, 255, 255),
            etch_rgba8(0, 0, 255, 255), etch_rgba8(255, 0, 255, 255),
            etch_rgba8(255, 0, 0, 255)
        };
        const float seg_w = pad_w / 6.f;
        for (int seg = 0; seg < 6; ++seg) {
            auto sr = etch_rect_draw_desc_default();
            sr.rect = {float(seg) * seg_w, 0.f, seg_w + 1.f, 14.f};
            set_rect_linear_gradient(sr, stops[seg], stops[seg + 1], 1.f, 0.f);
            etch_draw_rect(&sr);
        }
        const float hx = (cur_h / 360.f) * pad_w;
        auto thumb = etch_rect_draw_desc_default();
        thumb.rect = {std::fmin(pad_w - 10.f, std::fmax(0.f, hx - 5.f)), 1.f, 10.f, 12.f};
        thumb.radius = etch_corners_all(5.f);
        thumb.fill = hsv_to_rgb(cur_h, 1.f, 1.f);
        thumb.border_color = etch_rgba8(255, 255, 255, 255);
        thumb.border_width = 2.f;
        etch_draw_rect(&thumb);
    }
    etch_end_box();
    if (!disabled && etch_pressed(hue_id)) {
        const EtchRect b = etch_element_bounds(hue_id);
        const EtchVec2 p = etch_pointer_pos();
        if (b.w > 1.f) {
            cur_h = std::fmin(359.9f, std::fmax(0.f, ((p.x - b.x) / b.w) * 360.f));
            changed = true;
        }
    } else if (!disabled && etch_focused(hue_id)) {
        if (etch_key_pressed(SDLK_LEFT, true))  { cur_h = std::fmod(cur_h + 355.f, 360.f); changed = true; }
        if (etch_key_pressed(SDLK_RIGHT, true)) { cur_h = std::fmod(cur_h + 5.f, 360.f); changed = true; }
    }

    // 3. Preset Swatches
    auto sw_row = etch_box_desc_default();
    sw_row.axis = ETCH_AXIS_ROW;
    sw_row.width = etch_sizing_fixed(pad_w);
    sw_row.height = etch_sizing_fit(0.f, 0.f);
    sw_row.gap = 6.f;
    sw_row.wrap = true;
    etch_begin_box(&sw_row);
    for (uint8_t pi = 0u; pi < spec.preset_count; ++pi) {
        const uint32_t sw_id = etch_id_index(id, 0xC100u + pi);
        if (disabled && etch_focused(sw_id)) etch_request_focus(0u);
        auto sw = etch_box_desc_default();
        sw.id = sw_id;
        sw.width = etch_sizing_fixed(20.f);
        sw.height = etch_sizing_fixed(20.f);
        sw.radius = etch_corners_all(5.f);
        sw.background = spec.presets[pi];
        sw.border_width = 1.f;
        sw.border_color = theme.border_subtle;
        sw.focusable = !disabled;
        etch_box(&sw);
        if (!disabled && etch_hovered(sw_id)) etch_set_cursor(ETCH_CURSOR_HAND);
        if (!disabled && is_activated(sw_id)) {
            float nh = cur_h, ns = cur_s, nv = cur_v;
            rgb_to_hsv(spec.presets[pi], &nh, &ns, &nv);
            if (ns > 0.001f && nv > 0.001f) cur_h = nh;
            cur_s = ns;
            cur_v = nv;
            changed = true;
        }
    }
    etch_end_box();

    const EtchColor pre_col = hsv_to_rgb(cur_h, cur_s, cur_v);
    const uint32_t hex_id = etch_id_index(id, 0xC003u);
    char fallback_hex[16] = {};
    char* hex_buf = cslot ? cslot->hex_edit : fallback_hex;
    if (!cslot || changed || !etch_focused(hex_id) || !cslot->hex_dirty) {
        std::snprintf(hex_buf, 16u, "#%02X%02X%02X", pre_col.r, pre_col.g, pre_col.b);
        if (cslot) cslot->hex_dirty = false;
    }
    auto foot = etch_box_desc_default();
    foot.axis = ETCH_AXIS_ROW;
    foot.width = etch_sizing_fixed(pad_w);
    foot.height = etch_sizing_fit(0.f, 0.f);
    foot.gap = 8.f;
    foot.align_y = ETCH_ALIGN_Y_CENTER;
    etch_begin_box(&foot);
    auto prev = etch_box_desc_default();
    prev.width = etch_sizing_fixed(22.f);
    prev.height = etch_sizing_fixed(22.f);
    prev.radius = etch_corners_all(5.f);
    prev.background = pre_col;
    prev.border_width = 1.f;
    prev.border_color = theme.border_subtle;
    etch_box(&prev);
    auto hi = etch_text_input_desc_default();
    hi.id = hex_id;
    hi.buffer = hex_buf;
    hi.capacity = 16u;
    hi.font_id = uint16_t(ETCH_FONT_MONO);
    hi.font_size_px = 12.f;
    hi.width = etch_sizing_grow(0.f, 0.f);
    hi.height = etch_sizing_fixed(26.f);
    hi.disabled = disabled;
    hi.submit_on_enter = true;
    const auto hedit = etch_text_input(&hi);
    if (!disabled && (hedit.changed || hedit.submitted)) {
        if (cslot) cslot->hex_dirty = true;
        const char* hp = hex_buf;
        uint32_t hl = hedit.byte_length;
        if (hl == 7u && hp[0] == '#') { ++hp; hl = 6u; }
        if (hl == 6u) {
            int d[6] = {};
            bool all_hex = true;
            for (int k = 0; k < 6; ++k) {
                d[k] = inlay_hex_digit(hp[k]);
                if (d[k] < 0) { all_hex = false; break; }
            }
            if (all_hex) {
                const EtchColor parsed = etch_rgba8(
                    static_cast<uint8_t>((d[0] << 4) | d[1]),
                    static_cast<uint8_t>((d[2] << 4) | d[3]),
                    static_cast<uint8_t>((d[4] << 4) | d[5]), 255u);
                float nh = cur_h, ns = cur_s, nv = cur_v;
                rgb_to_hsv(parsed, &nh, &ns, &nv);
                if (ns > 0.001f && nv > 0.001f) cur_h = nh;
                cur_s = ns;
                cur_v = nv;
                changed = true;
            }
        }
    }
    etch_end_box();

    etch_end_box();

    if (changed) {
        const EtchColor final_col = hsv_to_rgb(cur_h, cur_s, cur_v);
        if (cslot) {
            cslot->h = cur_h;
            cslot->s = cur_s;
            cslot->v = cur_v;
            cslot->last_prop_rgb = final_col;
            cslot->has_last_prop = true;
            if (!etch_focused(hex_id)) {
                std::snprintf(cslot->hex_edit, sizeof(cslot->hex_edit), "#%02X%02X%02X",
                              final_col.r, final_col.g, final_col.b);
                cslot->hex_dirty = false;
            }
        }
        etch_request_redraw(s->etch);
        if (has_event(spec.on_change_action, spec.on_change_handler)) {
            char payload[16];
            std::snprintf(payload, sizeof(payload), "\"#%02X%02X%02X\"", final_col.r, final_col.g, final_col.b);
            queue_slice_event(s, events, spec.on_change_action, spec.on_change_handler,
                              inlay_ui_frame_text(s, {payload, 9u, false}), true);
        }
    }
}

void inlay_ui_draw_code_editor_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                      const EtchTheme& theme, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = inlay_ui_get_core_extra(s, index);
    const bool dark = inlay_is_dark_theme(theme);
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
            ? inlay_ui_slice(s, extra->editor_ghost_text) : EtchStr{};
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

        if (es) {
            const uint32_t line = espec ? espec->reveal_line : 0u;
            if (line && line != es->revealed_line && line <= etch_text_buffer_line_count(editor.buffer)) {
                etch_code_editor_scroll_to_line(id, line - 1u, ETCH_ALIGN_Y_CENTER);
                es->revealed_line = line;
            } else if (!line || line != es->revealed_line) es->revealed_line = 0u;
            if (!espec || !has_event(espec->on_visible_action, espec->on_visible_handler)) es->range_reported = false;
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
        if (edit.changed || etch_clicked(id)) inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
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
                    ? inlay_ui_input_json(s->etch, ghost_str.chars, ghost_str.length)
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
            if (es && has_event(espec->on_visible_action, espec->on_visible_handler)) {
                const uint32_t first = edit.first_visible_line < edit.end_visible_line ? edit.first_visible_line + 1u : 0u;
                const uint32_t last = first ? edit.end_visible_line : 0u;
                if (!es->range_reported || first != es->range_start || last != es->range_end) {
                    es->range_start = first;
                    es->range_end = last;
                    es->range_reported = true;
                    char payload[80];
                    const int len = std::snprintf(payload, sizeof(payload), "{\"startLine\":%u,\"endLine\":%u}", first, last);
                    if (len > 0) inlay_ui_queue_event(s, events, inlay_ui_slice(s, espec->on_visible_action),
                        espec->on_visible_handler, inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
                }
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
        inlay_ui_dispatch_dnd_and_keys(s, cold, id, events);
    }
}

void inlay_ui_draw_choice_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                 const EtchTheme& theme, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const auto* cold = inlay_ui_get_cold(s, st);
    const auto* extra = inlay_ui_get_core_extra(s, index);
    const bool controlled = extra && (extra->flags2 & Cef2ControlledVal);
    auto* local = controlled ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
    if (local && !local->initialized) {
        local->initialized = true;
        local->checked_val = extra && (extra->flags2 & Cef2DefaultChecked);
    }
    bool checked = controlled ? (st.flags & NfChecked) != 0u : local && local->checked_val;
    const auto m = inlay_ui_control_metrics(s, st);
    const auto label = inlay_ui_frame_text(s, n.text);
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool fixed_w = (st.flags2 & Nf2WExplicit) && st.w_kind == ETCH_SIZING_FIXED && st.w_val > 0.f;
    const bool fixed_h = (st.flags2 & Nf2HExplicit) && st.h_kind == ETCH_SIZING_FIXED && st.h_val > 0.f;
    const bool enforce_target = cold && (cold->cflags3 & Cf3TouchMinTarget);
    const float min_w = fixed_w && !enforce_target ? 0.f : m.min_target;
    const float min_h = fixed_h ? std::fmax(st.h_val, enforce_target ? m.min_target : 0.f) : m.height;
    const EtchControlRow row{min_w, min_h, (st.flags & NfHasGap) ? st.gap : m.gap};
    const float font = inlay_ui_control_font(st, m);
    const uint16_t face = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
    const ColorRef label_fg = inlay_ui_eff_text(st, cold, inlay_is_dark_theme(theme));
    const bool scoped_label = !disabled && label_fg.set;
    if (scoped_label) {
        EtchTheme scoped = theme;
        scoped.text_primary = inlay_ui_resolve_color(label_fg, theme, theme.text_primary);
        etch_push_theme(&scoped);
    }
    bool changed;
    if (n.kind == INLAY_UI_TOGGLE) {
        auto toggle = etch_toggle_switch_desc_default();
        toggle.id = id;
        toggle.label = label;
        toggle.value = &checked;
        toggle.disabled = disabled;
        toggle.font_size_px = font;
        toggle.font_id = face;
        // A single height sets the target. An explicit pair also describes a
        // compact track; trackWidth/trackHeight always override its paint.
        toggle.track_width_px = fixed_w ? st.w_val : m.switch_width;
        toggle.track_height_px = fixed_h && fixed_w ? st.h_val : std::fmin(min_h, m.switch_height);
        const auto edge = inlay_ui_eff_border(st, cold, inlay_is_dark_theme(theme));
        if (edge.set) toggle.border_color = inlay_ui_resolve_color(edge, theme, toggle.border_color);
        if (st.flags & NfHasBorderWidth) toggle.border_width = std::fmax(0.f, st.border_width);
        if (extra) {
            if (extra->flags & CefSwitchHasTrackW) toggle.track_width_px = extra->aux_f0;
            if (extra->flags & CefSwitchHasTrackH) toggle.track_height_px = extra->aux_f1;
            if (extra->flags & CefSwitchHasTrackR) toggle.track_radius = etch_corners_all(extra->aux_f2);
            if (extra->flags & CefSwitchHasThumbR) toggle.thumb_radius = etch_corners_all(extra->aux_f3);
            if (extra->flags & CefSwitchHasThumbPad) toggle.thumb_padding_px = extra->aux_f4;
            if (extra->color_a.set) toggle.off_color = inlay_ui_resolve_color(extra->color_a, theme, toggle.off_color);
            if (extra->color_b.set) toggle.thumb_color = inlay_ui_resolve_color(extra->color_b, theme, toggle.thumb_color);
            if (extra->color_c.set) toggle.on_color = inlay_ui_resolve_color(extra->color_c, theme, theme.accent);
        }
        toggle.track_height_px = std::fmin(toggle.track_height_px, toggle.track_width_px);
        changed = etch_toggle_switch_in_row(&toggle, row);
    } else {
        auto cb = etch_checkbox_desc_default();
        cb.id = id;
        cb.label = label;
        cb.checked = &checked;
        cb.indeterminate = (st.flags & NfIndeterminate) != 0u;
        cb.disabled = disabled;
        cb.font_size_px = font;
        cb.font_id = face;
        cb.box_size_px = fixed_h ? std::fmin(st.h_val, m.indicator) : m.indicator;
        changed = etch_checkbox_in_row(&cb, row);
    }
    if (scoped_label) etch_pop_theme();
    auto* storage = inlay_ui_ext(s);
    const auto payload = checked ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false");
    if (changed) {
        if (local) local->checked_val = checked;
        storage->child_consumed_mask |= ConsumeClick;
        inlay_ui_queue_event(s, events, inlay_ui_slice(s, st.action), st.handler, payload);
    }
    if (!disabled && storage->active_form && extra && extra->field_name.len > 0u) {
        const bool valid = !(extra->flags & CefInputRequired) || checked;
        if (!valid && storage->active_form->show_errors) mark_field_invalid(id);
        const auto err = valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
        (void)inlay_ui_form_push_field(s, storage->active_form, {
            id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)), payload, err, valid, true
        });
    }
}

void inlay_ui_draw_input_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                const EtchTheme& theme, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = inlay_ui_get_core_extra(s, index);
    const bool disabled = (st.flags & NfDisabled) != 0u;
    auto input = etch_text_input_desc_default();
    const auto metrics = inlay_ui_control_metrics(s, st);
    input.height = etch_sizing_fixed(metrics.height);
    input.padding = etch_padding_xy(metrics.inset_x, metrics.inset_y);
    input.id = id;
    if (cold && cold->placeholder.len > 0u) {
        input.placeholder = inlay_ui_frame_text(s, inlay_ui_slice(s, cold->placeholder));
    }
    const bool explicit_touch = cold && (cold->cflags3 & Cf3TouchMinTarget);
    if (explicit_touch || has_explicit_w(s, st, cold)) {
        input.width = inlay_ui_resolve_sizing(s, st, cold, false, input.width);
    }
    if (explicit_touch || has_explicit_h(s, st, cold)) {
        input.height = inlay_ui_resolve_sizing(s, st, cold, true, input.height);
    }
    if (st.flags & NfHasPadding) input.padding = st.padding;
    input.font_size_px = inlay_ui_control_font(st, metrics);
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
    // Inputs paint their ring as the native crisp stroke. No extra shadow,
    // wrapper or layout inset. Validation color still wins below.
    if (cold) {
        const auto resting = inlay_ui_ring(*cold, theme, false, false);
        const auto focused = inlay_ui_ring(*cold, theme, true, true);
        if (resting.width > 0.f) {
            input.border_color = input.hover_border_color = resting.color;
            input.border_width = resting.width;
        }
        if (focused.width > 0.f) {
            input.focus_border_color = focused.color;
            input.focus_border_width = focused.width;
        }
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
    if (use_default_touch_height(s, st)) input.height = min_touch_size(input.height, metrics.min_target);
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
        input.min_height_px = std::fmax(metrics.min_target, input.min_height_px);
        if (input.max_height_px > 0.f) input.max_height_px = std::fmax(input.min_height_px, input.max_height_px);
    }
    ActiveFormCtx* active_form = inlay_ui_ext(s)->active_form;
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
                inlay_ui_uncontrolled_set_str(s, inp_us, def_s);
            }
            if (inp_us->str_val && inp_us->str_len > 0u) {
                edit_text = {inp_us->str_val, inp_us->str_len, false};
            }
        }
    }
    const uint32_t length = edit_text.length;
    if (length >= kInputBufHardCap) {
        inlay_ui_record_error(s,"Input: value exceeds the edit buffer limit; split the field or use CodeEditor");
        return;
    }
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
        inlay_ui_record_error(s,"Input: unable to allocate edit storage; reduce the field length");
        return;
    }
    if (s->edit_buffer && s->edit_buffer_cap > 0u) {
    if (length > 0u) std::memcpy(s->edit_buffer, edit_text.chars, length);
    s->edit_buffer[length] = '\0';
    input.buffer = s->edit_buffer;
    input.capacity = s->edit_buffer_cap;

    char pre_err_buf[96] = {};
    EtchStr pre_err_str = {};
    const bool pre_valid = validate_input_field(s, extra, s->edit_buffer, length, pre_err_buf, &pre_err_str);
    const bool explicit_err = extra && extra->field_error.len > 0u;
    const bool show_field_err = explicit_err || (!disabled && !pre_valid && active_form && active_form->show_errors);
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
        if (ispec->keep_focus_on_escape) input.escape_blurs = false;
        input.delegate_edits=has_event(ispec->edit_action,ispec->edit_handler);
        input.can_undo=ispec->can_undo;
        input.can_redo=ispec->can_redo;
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
                        h.radius, h.atomic, h.style, h.marker
                    };
                }
                input.highlights = hls;
                input.highlight_count = ispec->hl_count;
            } else inlay_ui_record_error(s,"Input: no frame space for styles; split the document");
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
    if (edit.input_rejected)inlay_ui_record_error(s,"Input: edit or layout exceeded available storage; split the edit or document");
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
        inlay_ui_uncontrolled_set_str(s, inp_us, {s->edit_buffer, edit.byte_length, false});
    }
    if (edit.changed || edit.submitted || etch_clicked(id)) {
        inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
    }
    if (!disabled && active_form) {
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
                             inlay_ui_input_json(s->etch, s->edit_buffer, edit.byte_length));
    }
    if (edit.submitted) {
        if (has_own_submit) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->submit_action), extra->submit_handler,
                                 inlay_ui_input_json(s->etch, s->edit_buffer, edit.byte_length), true);
        } else if (active_form) {
            active_form->submit_requested = true;
        }
    }
    if (ispec && events) {
        if (edit.ghost_accepted && has_event(ispec->on_accept_ghost_action, ispec->on_accept_ghost_handler)) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_accept_ghost_action),
                                 ispec->on_accept_ghost_handler,
                                 inlay_ui_input_json(s->etch, s->edit_buffer, edit.byte_length), true);
        }
        if (edit.pasted_image && has_event(ispec->on_paste_image_action, ispec->on_paste_image_handler)) {
            inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_paste_image_action),
                                 ispec->on_paste_image_handler, ETCH_STR_LIT("true"), true);
        }
        if (edit.changed && input.delegate_edits && has_event(ispec->replace_action,ispec->replace_handler)) {
            const uint32_t nbytes=edit.insert_end-edit.edit_start;
            auto jb=frame_json_begin(s->etch,frame_json_cap(nbytes,128u));
            frame_json_lit(jb,"{\"start\":");frame_json_u32(jb,edit.edit_start);
            frame_json_lit(jb,",\"end\":");frame_json_u32(jb,edit.edit_end);
            frame_json_lit(jb,",\"text\":");frame_json_quoted(jb,{s->edit_buffer+edit.edit_start,nbytes,false});
            frame_json_lit(jb,"}");
            const auto json=frame_json_finish(jb);
            if (json.length) inlay_ui_queue_event(s,events,inlay_ui_slice(s,ispec->replace_action),ispec->replace_handler,json);
            else inlay_ui_record_error(s,"Input: cannot queue replacement; split the edit");
        }
        if (edit.command && input.delegate_edits) {
            constexpr const char* names[]={"","copy","cut","paste","pastePlain","undo","redo","toggleTask"};
            char payload[120];
            const int payload_len=std::snprintf(payload,sizeof(payload),"{\"command\":\"%s\",\"anchor\":%u,\"cursor\":%u}",
                names[edit.command],edit.selection_anchor_byte,edit.cursor_byte);
            inlay_ui_queue_event(s,events,inlay_ui_slice(s,ispec->edit_action),ispec->edit_handler,
                inlay_ui_frame_text(s,{payload,uint32_t(payload_len),false}));
        }
        if (!edit.command && has_event(ispec->on_caret_action, ispec->on_caret_handler) &&
            (edit.selection_changed || edit.changed || etch_clicked(id) ||
             (edit.focused && (etch_frame_key_count() || etch_pressed(id) || etch_key_pressed(SDLK_LEFT, true) || etch_key_pressed(SDLK_RIGHT, true) ||
                               etch_key_pressed(SDLK_UP, true) || etch_key_pressed(SDLK_DOWN, true))))) {
            char payload[128];
            const int len = std::snprintf(payload, sizeof(payload),
                "{\"cursor\":%u,\"anchor\":%u,\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f}",
                edit.cursor_byte, edit.selection_anchor_byte, double(edit.caret_rect.x), double(edit.caret_rect.y),
                double(edit.caret_rect.w), double(edit.caret_rect.h));
            if (len > 0) {
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, ispec->on_caret_action),
                                     ispec->on_caret_handler,
                                     inlay_ui_frame_text(s, {payload, uint32_t(len), false}));
            }
        }
    }
    if (!disabled) inlay_ui_dispatch_dnd_and_keys(s, cold, id, events);
    }
}

void inlay_ui_draw_tabs_widget(InlaySurface* s, uint32_t index, uint32_t id,
                               const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = inlay_ui_get_core_extra(s, index);
    const bool dark = inlay_is_dark_theme(theme);
    const bool disabled = (st.flags & NfDisabled) != 0u;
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
    const bool vertical = (st.flags & NfColumn) != 0u;
    track.axis = vertical ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
    if (vertical && is_underline) track.border_sides = {0.f, 1.f, 0.f, 0.f};
    etch_begin_box(&track);
    EtchA11yOverrideDesc list_ov = {};
    list_ov.element_id = id;
    list_ov.role = ETCH_A11Y_TAB_LIST;
    list_ov.has_role = true;
    etch_set_a11y_override(&list_ov);

    const bool stretch_tabs = (st.flags2 & Nf2WExplicit) != 0u && st.w_kind != uint8_t(ETCH_SIZING_FIT);
    const auto m = inlay_ui_control_metrics(s, st);
    const float font_px = inlay_ui_control_font(st, m);
    const EtchCorners pill_r = (st.flags & NfRadiusSet)
        ? inlay_ui_resolve_corners(st, cold, theme, theme.radius_control_px)
        : etch_corners_all(theme.radius_control_px);
    const bool cont_c = (cold && (cold->cflags & CfHasContinuousCorners))
        ? ((cold->cflags & CfContinuousCorners) != 0u)
        : true;

    struct TabItemEntry {
        uint32_t node_idx;
        uint32_t tab_id;
        int32_t value_index;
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
            } else {
                etch_end_box();
                inlay_ui_record_error(s, "Tabs: cannot allocate tab entries; reduce the number of tabs");
                return;
            }
        }
        const bool parent_has_str_val = cold && (cold->cflags2 & Cf2HasValueStr) != 0u;
        const EtchStr parent_str_val = parent_has_str_val ? inlay_ui_slice(s, cold->value_str) : EtchStr{};
        double parent_num_val = 0.0;
        const bool parent_has_num_val = !parent_has_str_val && inlay_ui_choice_number(s, st, &parent_num_val);
        int32_t source_index = -1;
        for (uint32_t at = n.first_child; at != INLAY_UI_NONE && tab_count < tab_cap; at = s->tree.nodes[at].next_sibling) {
            if (s->tree.nodes[at].kind != INLAY_UI_TAB) continue;
            ++source_index;
            const uint32_t tid = etch_id_index(id, s->tree.nodes[at].id);
            if (hidden_child(s, at)) continue; // recover_choice retains the old position
            const auto& tst = s->tree.styles[at];
            const ColdVisualStyle* tcold = inlay_ui_get_cold(s, tst);
            const bool tdis = disabled || ((tst.flags & NfDisabled) != 0u);
            double tab_num_val = 0.0;
            const bool tab_has_str = tcold && (tcold->cflags2 & Cf2HasValueStr) != 0u;
            const bool tab_has_num = !tab_has_str && inlay_ui_choice_number(s, tst, &tab_num_val);
            bool active = false;
            if (parent_has_str_val && tab_has_str) {
                const EtchStr tv = inlay_ui_slice(s, tcold->value_str);
                active = (tv.length == parent_str_val.length) &&
                         (tv.length == 0u || std::memcmp(tv.chars, parent_str_val.chars, tv.length) == 0);
            } else if (!parent_has_str_val && !tab_has_str) {
                const double pv = parent_has_num_val ? parent_num_val : 0.0;
                active = tab_has_num ? (tab_num_val == pv) : (double(source_index) == pv);
            }
            if (active && active_tab_idx < 0) active_tab_idx = int32_t(tab_count);
            if (etch_focused(tid)) focused_tab_idx = int32_t(tab_count);
            const auto& tnode = s->tree.nodes[at];
            tabs[tab_count++] = {
                at, tid, source_index,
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
                etch_end_box();
                inlay_ui_record_error(s, "Tabs: cannot allocate tab entries; reduce the number of tabs");
                return;
            }
        }
        for (uint32_t i = 0u; i < safe_cnt; ++i) {
            const uint32_t tid = etch_id_index(id, 0x7AB0u + i);
            const InlayItemEntry& item = s->tree.item_pool[item_off + i];
            const bool tdis = disabled || item.disabled;
            double parent_num = 0.0;
            const bool parent_has_str = cold && (cold->cflags2 & Cf2HasValueStr) != 0u;
            const bool parent_has_num = !parent_has_str && inlay_ui_choice_number(s, st, &parent_num);
            const bool active = !parent_has_str && (double(i) == (parent_has_num ? parent_num : 0.0));
            if (active && active_tab_idx < 0) active_tab_idx = int32_t(i);
            if (etch_focused(tid)) focused_tab_idx = int32_t(i);
            tabs[tab_count++] = {
                INLAY_UI_NONE, tid, int32_t(i),
                inlay_ui_frame_text(s, item.label),
                tdis, active
            };
        }
    }

    int32_t kbd_select_idx = -1;
    if (focused_tab_idx >= 0 && !tabs[focused_tab_idx].disabled && tab_count > 1u) {
        const auto nav = choice_navigation(vertical, inlay_ui_ext(s)->draw_is_rtl);
        kbd_select_idx = enabled_choice(nav, tab_count, uint32_t(focused_tab_idx),
                                        [&](uint32_t at) { return tabs[at].disabled; });
        if (kbd_select_idx >= 0) {
            etch_request_focus(tabs[kbd_select_idx].tab_id);
        }
    }

    int32_t stop = kbd_select_idx >= 0 ? kbd_select_idx : focused_tab_idx;
    if (stop >= 0 && !tabs[stop].disabled) remember_choice(s, id, tabs[stop].tab_id, uint32_t(stop));
    else stop = recover_choice(s, id, tab_count,
        [&](uint32_t i) { return !tabs[i].disabled; }, [&](uint32_t i) { return tabs[i].tab_id; });
    if (stop < 0) stop = active_tab_idx;
    if (stop < 0 || tabs[stop].disabled) {
        stop = -1;
        for (uint32_t i = 0; i < tab_count; ++i) {
            if (!tabs[i].disabled) { stop = int32_t(i); break; }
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
        tab.width = stretch_tabs ? etch_sizing_grow(m.min_target, 0.f) : etch_sizing_fit(m.min_target, 0.f);
        tab.height = etch_sizing_fit(segment_height(m, track.padding), 0.f);
        tab.padding = etch_padding_xy(m.inset_x, 0.f);
        tab.gap = m.gap;
        tab.align_x = ETCH_ALIGN_X_CENTER;
        tab.align_y = ETCH_ALIGN_Y_CENTER;
        tab.radius = is_underline ? etch_corners_all(0.f) : pill_r;
        tab.continuous_corners = cont_c;
        tab.background = etch_color_transparent();
        if (!active && !tdis && allows_hover(s)) {
            tab.hover_background = dark
                ? etch_rgba8(255u, 255u, 255u, 12u)
                : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 12u);
        }
        if (at != INLAY_UI_NONE) {
            const auto& item_st = s->tree.styles[at];
            inlay_ui_populate_box_desc(s, item_st, theme, tab_id, tab, false);
            if (use_default_touch_height(s, item_st)) tab.height = min_touch_size(tab.height, m.min_target);
        }
        tab.focusable = int32_t(ti) == stop;
        etch_begin_box(&tab);

        if (active) {
            auto ind = etch_box_desc_default();
            ind.id = etch_id_index(tab_id, 0x7AB1u);
            ind.hero_id = tab_hero_id;
            ind.position_mode = ETCH_POSITION_ABSOLUTE;
            ind.z_index = -1;
            ind.pointer_passthrough = true;
            ind.transition = etch_spring_spec_snappy();
            if (is_underline && vertical) {
                ind.insets = etch_insets_trbl(4.f, 0.f, 4.f, 0.f,
                                              uint8_t(ETCH_INSET_TOP | ETCH_INSET_BOTTOM | ETCH_INSET_RIGHT));
                ind.width = etch_sizing_fixed(2.f);
                ind.background = st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.accent) : theme.accent;
                ind.radius = etch_corners_all(1.f);
            } else if (is_underline) {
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

        choice_semantics(tab_id, ETCH_A11Y_TAB, te.label, active, tdis);
        const EtchColor tab_fg = tdis
            ? theme.text_disabled
            : (active ? (st.color.set ? inlay_ui_resolve_color(st.color, theme, theme.text_primary)
                                      : theme.text_primary)
                      : etch_color_lerp_oklab(theme.text_secondary, theme.text_primary,
                            etch_interaction_feedback(tab_id, etch_spring_spec_snappy()).hover));
        const uint16_t tab_fid = (st.flags & NfHasFontId)
            ? st.font_id
            : static_cast<uint16_t>(active ? ETCH_FONT_SEMIBOLD : ETCH_FONT_SANS);

        const uint8_t tab_p_cons = inlay_ui_ext(s)->child_consumed_mask;
        const uint8_t tab_p_bub = inlay_ui_ext(s)->child_bubbled_mask;
        inlay_ui_ext(s)->child_consumed_mask = 0u;
        inlay_ui_ext(s)->child_bubbled_mask = 0u;
        if (at != INLAY_UI_NONE && s->tree.nodes[at].first_child != INLAY_UI_NONE) {
            bool pushed_tab_inh = false;
            if (inlay_ui_ext(s)->text_inherit_depth < kMaxTextInherit) {
                InheritedTextStyle tinh = inlay_ui_ext(s)->text_inherit_depth > 0u
                    ? inlay_ui_ext(s)->text_inherit_stack[inlay_ui_ext(s)->text_inherit_depth - 1u]
                    : InheritedTextStyle{};
                tinh.has_color = true;
                tinh.color = tab_fg;
                tinh.has_font_size = true;
                tinh.font_size = font_px;
                tinh.has_font_id = true;
                tinh.font_id = tab_fid;
                inlay_ui_ext(s)->text_inherit_stack[inlay_ui_ext(s)->text_inherit_depth++] = tinh;
                pushed_tab_inh = true;
            }
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (tab.axis == ETCH_AXIS_COL);
            for (uint32_t ch = s->tree.nodes[at].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                inlay_ui_draw_node(s, ch, tab_id, theme, events);
            }
            s->draw_parent_col = prev_col;
            if (pushed_tab_inh) --inlay_ui_ext(s)->text_inherit_depth;
        } else if (te.label.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_size_px = font_px;
            td.font_id = tab_fid;
            td.color = tab_fg;
            td.wrap = false;
            td.ellipsis = true;
            etch_text(te.label, &td);
        }
        etch_end_box();

        const uint8_t tab_c_cons = inlay_ui_ext(s)->child_consumed_mask;
        const uint8_t tab_c_bub = inlay_ui_ext(s)->child_bubbled_mask;
        inlay_ui_ext(s)->child_consumed_mask = static_cast<uint8_t>(tab_p_cons | tab_c_cons);
        inlay_ui_ext(s)->child_bubbled_mask = tab_p_bub;

        if (!tdis) {
            if (etch_hovered(tab_id)) etch_set_cursor(ETCH_CURSOR_HAND);
            const bool clicked_tab = ((tab_c_cons & ConsumeClick) == 0u &&
                                      (is_activated(tab_id) || (tab_c_bub & ConsumeClick) != 0u)) ||
                                     (kbd_select_idx == int32_t(ti));
            if (clicked_tab) {
                if (!etch_focused(tab_id)) etch_request_focus(tab_id);
                remember_choice(s, id, tab_id, ti);
                inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
                if (at != INLAY_UI_NONE) {
                    const auto& tst = s->tree.styles[at];
                    if (has_event(tst.action, tst.handler)) {
                        inlay_ui_queue_event(s, events, inlay_ui_slice(s, tst.action), tst.handler,
                                             ETCH_STR_LIT("null"), true);
                    }
                }
                if (!active) {
                    inlay_ui_emit_selection_value(s, events, st, at != INLAY_UI_NONE ? &s->tree.styles[at] : nullptr,
                                               te.value_index);
                }
            }
        }
    }
    etch_end_box();
}

void inlay_ui_draw_select_widget(InlaySurface* s, uint32_t index, uint32_t id,
                                 const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const auto& n = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const CoreNodeExtra* extra = inlay_ui_get_core_extra(s, index);
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const bool loading = extra && extra->select_loading;
    const bool external = extra && extra->select_external;
    const bool failed = extra && extra->field_error.len;
    const bool query_event = extra && has_event(extra->submit_action, extra->submit_handler);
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
    if (!use_items_pool && opt_total > 64u) {
        if (auto* arena_opts = static_cast<uint32_t*>(
                etch_frame_arena_alloc(s->etch, size_t(opt_total) * sizeof(uint32_t), alignof(uint32_t)))) {
            opt_nodes = arena_opts;
        } else {
            inlay_ui_record_error(s, "Select/Combobox: cannot allocate options; reduce the number of entries");
            return;
        }
    }
    uint32_t opt_count = 0u;
    if (!use_items_pool) {
        for (uint32_t at = n.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            if (s->tree.nodes[at].kind == INLAY_UI_OPTION) opt_nodes[opt_count++] = at;
        }
    } else {
        opt_count = total_opts;
    }

    const bool sel_ctrl = (st.flags2 & Nf2HasValue) != 0u ||
                          (cold && (cold->cflags2 & (Cf2HasValueStr | Cf2HasValueNum)) != 0u);
    bool cur_has_str = false;
    EtchStr cur_str = {};
    bool cur_has_num = false;
    double cur_num = 0.0;
    if (sel_ctrl) {
        cur_has_str = (cold && (cold->cflags2 & Cf2HasValueStr) != 0u);
        cur_str = cur_has_str ? inlay_ui_slice(s, cold->value_str) : EtchStr{};
        cur_has_num = !cur_has_str && inlay_ui_choice_number(s, st, &cur_num);
    } else if (UncontrolledControlSlot* init_us = inlay_ui_find_or_add_uncontrolled(s, id)) {
        if (!init_us->initialized) {
            init_us->initialized = true;
            init_us->has_str_val = false;
            init_us->has_num_val = false;
            init_us->sel_num_val = 0.0;
            init_us->int_val = -1;
            if (extra && (extra->flags2 & Cef2HasDefaultVal)) {
                if (extra->flags2 & Cef2DefaultChecked) {
                    inlay_ui_uncontrolled_set_str(s, init_us, inlay_ui_slice(s, extra->default_val_str));
                } else if (extra->flags2 & Cef2DefaultNum) {
                    init_us->has_num_val = true;
                    init_us->sel_num_val = extra->default_val_num;
                }
            }
        }
        cur_has_str = init_us->has_str_val;
        cur_str = cur_has_str ? EtchStr{init_us->str_val, init_us->str_len, false} : EtchStr{};
        cur_has_num = !init_us->has_str_val && init_us->has_num_val;
        cur_num = init_us->sel_num_val;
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
        const auto& ost = s->tree.styles[ni];
        const ColdVisualStyle* oc = inlay_ui_get_cold(s, ost);
        if (oc && (oc->cflags2 & Cf2HasValueStr)) return inlay_ui_slice(s, oc->value_str);
        double num = 0.0;
        if (inlay_ui_choice_number(s, ost, &num)) return inlay_ui_format_choice_number(s, num);
        return option_label(oi);
    };

    int32_t active_opt_idx = -1;
    for (uint32_t oi = 0u; oi < opt_count; ++oi) {
        if (!use_items_pool && hidden_child(s, opt_nodes[oi])) continue;
        bool match = false;
        if (use_items_pool) {
            if (cur_has_str) {
                const EtchStr ov = s->tree.item_pool[cold->item_offset + oi].label;
                match = (ov.length == cur_str.length) && (ov.length == 0u || std::memcmp(ov.chars, cur_str.chars, ov.length) == 0);
            } else if (cur_has_num) {
                match = (double(oi) == cur_num);
            }
        } else {
            const uint32_t ni = opt_nodes[oi];
            const auto& ost = s->tree.styles[ni];
            const ColdVisualStyle* ocold = inlay_ui_get_cold(s, ost);
            const bool opt_has_str = ocold && (ocold->cflags2 & Cf2HasValueStr) != 0u;
            double opt_num = 0.0;
            const bool opt_has_num = !opt_has_str && inlay_ui_choice_number(s, ost, &opt_num);
            if (cur_has_str && opt_has_str) {
                const EtchStr ov = inlay_ui_slice(s, ocold->value_str);
                match = (ov.length == cur_str.length) && (ov.length == 0u || std::memcmp(ov.chars, cur_str.chars, ov.length) == 0);
            } else if (cur_has_num && opt_has_num) {
                match = (opt_num == cur_num);
            } else if (cur_has_num && !opt_has_str) {
                match = (double(oi) == cur_num);
            }
        }
        if (match) { active_opt_idx = int32_t(oi); break; }
    }

    SelectStateSlot* sslot = inlay_ui_find_or_add_select_state(s, id);
    const bool controlled_open = (st.flags2 & Nf2HasOpen) != 0u;
    const bool was_open = sslot && sslot->open;
    bool is_open = !disabled && (controlled_open ? (st.flags & NfOpen) != 0u : was_open);
    if (sslot) sslot->open = is_open;

    const uint32_t popup_id = etch_id_index(id, 0x5E02u);
    const uint32_t filter_id = etch_id_index(popup_id, 0x5E04u);
    const auto emit_open_change = [&](bool next_open) {
        if (!controlled_open && sslot) {
            sslot->open = next_open;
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
    bool active_val_is_raw_json = false;
    EtchStr active_val = {};
    if (active_opt_idx >= 0) {
        if (!use_items_pool) {
            const auto& ost = s->tree.styles[opt_nodes[uint32_t(active_opt_idx)]];
            const ColdVisualStyle* oc = inlay_ui_get_cold(s, ost);
            double opt_num = 0.0;
            if (oc && (oc->cflags2 & Cf2HasValueStr)) {
                active_val = inlay_ui_slice(s, oc->value_str);
            } else if (inlay_ui_choice_number(s, ost, &opt_num)) {
                active_val = inlay_ui_format_choice_number(s, opt_num);
                active_val_is_raw_json = true;
            } else {
                active_val = inlay_ui_format_choice_number(s, double(active_opt_idx));
                active_val_is_raw_json = true;
            }
        } else {
            active_val = inlay_ui_format_choice_number(s, double(active_opt_idx));
            active_val_is_raw_json = true;
        }
    }

    ActiveFormCtx* sel_form = inlay_ui_ext(s)->active_form;
    const bool sel_valid = !(extra && (extra->flags & CefInputRequired)) ||
                           (active_opt_idx >= 0 && (active_val_is_raw_json || active_val.length > 0u));
    const bool sel_show_err = !disabled && !sel_valid && sel_form && sel_form->show_errors;

    // One layout, focus and accessibility identity. The popup is a separate
    // visual layer, not a second parent for declarative option IDs.
    const auto m = inlay_ui_control_metrics(s, st);
    const float font = inlay_ui_control_font(st, m);
    if (!disabled) {
        if (etch_hovered(id)) etch_set_cursor(ETCH_CURSOR_HAND);
        if (etch_take_a11y_action(id, ETCH_A11Y_ACT_EXPAND, nullptr, nullptr)) {
            if (!is_open) emit_open_change(true);
        } else if (etch_take_a11y_action(id, ETCH_A11Y_ACT_COLLAPSE, nullptr, nullptr)) {
            if (is_open) emit_open_change(false);
        } else if (is_activated(id)) {
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
            emit_open_change(!is_open);
        } else if (!is_open && etch_focused(id) &&
                   (etch_consume_key_pressed(SDLK_DOWN, false) || etch_consume_key_pressed(SDLK_UP, false))) {
            emit_open_change(true);
        }
    }

    auto trig = etch_box_desc_default();
    trig.align_y = ETCH_ALIGN_Y_CENTER;
    trig.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
    trig.gap = m.gap;
    if (custom_trigger == INLAY_UI_NONE) {
        trig.width = etch_sizing_fit(140.f, 0.f);
        trig.height = etch_sizing_fixed(m.height);
        trig.padding = etch_padding_xy(m.inset_x, 0.f);
        trig.background = disabled ? theme.surface_disabled : theme.surface_control;
        trig.border_width = 1.f;
        trig.border_color = is_open ? theme.accent : theme.border_control;
        trig.radius = etch_corners_all(theme.radius_control_px);
        trig.continuous_corners = true;
        if (!disabled && allows_hover(s)) {
            trig.hover_background = theme.surface_hover;
            trig.press_background = theme.surface_active;
        }
    }
    trig.focusable = !disabled;
    inlay_ui_populate_box_desc(s, st, theme, id, trig, use_layer);
    if (custom_trigger == INLAY_UI_NONE) {
        trig.axis = ETCH_AXIS_ROW;
        if (sel_show_err) trig.border_color = theme.danger;
        if (use_default_touch_height(s, st)) trig.height = min_touch_size(trig.height, m.min_target);
    }
    etch_begin_box(&trig);
    const uint32_t states = (disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u) |
                            (is_open ? uint32_t(ETCH_A11Y_STATE_EXPANDED) : 0u) |
                            (loading ? uint32_t(ETCH_A11Y_STATE_BUSY) : 0u) |
                            ((failed || sel_show_err) ? uint32_t(ETCH_A11Y_STATE_INVALID) : 0u);
    const uint32_t actions = etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS) |
                             etch_a11y_action_bit(ETCH_A11Y_ACT_EXPAND) | etch_a11y_action_bit(ETCH_A11Y_ACT_COLLAPSE);
    etch_emit_a11y_node(id, ETCH_A11Y_COMBO_BOX, inlay_ui_frame_text(s, n.text.length ? n.text : ph),
                        inlay_ui_frame_text(s, active_label), states, disabled ? 0u : actions, 0.f, {});
    if (custom_trigger != INLAY_UI_NONE) {
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = (trig.axis == ETCH_AXIS_COL);
        for (uint32_t ch = s->tree.nodes[custom_trigger].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
            inlay_ui_draw_node(s, ch, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        sslot = inlay_ui_find_or_add_select_state(s, id);
    } else {
        auto td = etch_text_desc_default();
        td.font_size_px = font;
        td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
        td.color = disabled ? theme.text_disabled
                            : (active_label.length > 0u ? inlay_ui_resolve_live_text_color(s, st, cold, id, theme, theme.text_primary)
                                                        : theme.text_muted);
        td.wrap = false;
        td.ellipsis = true;
        auto label = etch_box_desc_default();
        label.width = trig.width.kind == ETCH_SIZING_FIT ? etch_sizing_fit(0.f, 0.f) : etch_sizing_grow(0.f, 0.f);
        label.shrink_width = true;
        label.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        etch_begin_box(&label);
        etch_text(inlay_ui_frame_text(s, active_label.length > 0u ? active_label : ph), &td);
        etch_end_box();

        const uint16_t chev = etch_builtin_icon(s->etch, ETCH_STR_LIT("chevrons-up-down"));
        if (chev != ETCH_INVALID_ICON) {
            auto ic = etch_icon_desc_default();
            ic.icon_id = chev;
            ic.size_px = font + 1.f;
            ic.color = theme.text_muted;
            etch_icon(&ic);
        }
    }
    etch_end_box();

    int32_t commit_opt_idx = -1;
    const auto motion = inlay_ui_motion(cold, ETCH_MOTION_OVERLAY);
    const EtchPresenceResult spres = etch_presence(etch_id_index(id, 0x5E03u), is_open, motion.spring);
    if (spres.visible) {
        uint32_t stack_vis[64] = {};
        uint32_t* vis_opts = stack_vis;
        if (opt_count > SDL_arraysize(stack_vis)) {
            vis_opts = static_cast<uint32_t*>(etch_frame_arena_alloc(
                s->etch, size_t(opt_count) * sizeof(uint32_t), alignof(uint32_t)));
            if (!vis_opts) {
                inlay_ui_record_error(s, "Select/Combobox: cannot allocate visible options; reduce the number of entries");
                return;
            }
        }
        const bool pop_inactive = spres.exiting || disabled;
        // Preserve the filtered list through fade-out. Only a new opening
        // starts a fresh query, including an immediate reopen during exit.
        if (sslot && is_open && !was_open) {
            if (sslot->filter_len && query_event)
                inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->submit_action), extra->submit_handler, ETCH_STR_LIT("\"\""));
            if (sslot->filter) sslot->filter[0] = '\0';
            sslot->filter_len = 0u;
            sslot->highlight_idx = -1;
            sslot->highlight_id = 0;
            sslot->reveal_after_layout = false;
        }
        // Stage edits in the surface's reusable input buffer. Store only the
        // actual UTF-8 query per menu; a closed list needs no editing space.
        if (is_searchable && sslot) {
            const auto capacity = std::min(kInputBufHardCap, sslot->filter_len + 65536u);
            if (!inlay_ui_ensure_edit_buffer(s, capacity)) {
                inlay_ui_record_error(s, "Combobox: search buffer allocation failed; reduce query length");
                return;
            }
            if (sslot->filter_len) std::memcpy(s->edit_buffer, sslot->filter, sslot->filter_len);
            s->edit_buffer[sslot->filter_len] = '\0';
        }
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
            inlay_ui_push_motion(motion, spres.opacity);
        }
        const EtchRect tb = etch_element_bounds(id);
        const float available = s->last_view_width_px > 0.f ? std::fmax(1.f, s->last_view_width_px - 12.f) : 380.f;
        const float pop_min_w = std::fmin(available, std::fmax(180.f, tb.w));
        auto pop = etch_box_desc_default();
        pop.id = popup_id;
        pop.axis = ETCH_AXIS_COL;
        pop.width = etch_sizing_fit(pop_min_w, std::fmin(available, std::fmax(380.f, pop_min_w)));
        const float vh = etch_element_bounds(inlay_ui_ext(s)->last_view_id).h;
        const float max_height = vh > 12.f ? std::fmin(340.f, vh - 12.f) : 340.f;
        pop.height = etch_sizing_fit(0.f, max_height);
        pop.clip_children = true;
        pop.padding = etch_padding_all(4.f);
        pop.gap = 2.f;
        inlay_ui_apply_surface(pop, theme, ETCH_MATERIAL_FLOATING);
        pop.backdrop_blur = (cold && cold->backdrop_blur > 0.f) ? cold->backdrop_blur : 14.f;
        pop.attach_to = ETCH_ATTACH_ELEMENT;
        pop.attach_element_id = id;
        pop.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
        pop.anchor_element = ETCH_ANCHOR_TOP_LEFT;
        pop.floating_offset = {0.f, 4.f};
        pop.flip_on_overflow = true;
        pop.clamp_to_viewport = true;
        pop.z_index = inlay_ui_floating_z(s, 140, 30, cold);
        pop.pointer_passthrough = pop_inactive;
        etch_begin_box(&pop);
        if (!pop_inactive) {
            if (!was_open && !etch_focused(id)) etch_request_focus(id);
            // The public trigger owns the scope. Its accessibility Collapse
            // action must still be routable while the option list traps Tab.
            etch_begin_focus_scope(id, true);
        }

        bool filter_changed = false;
        bool filter_submitted = false;
        if (is_searchable && sslot) {
            auto finput = etch_text_input_desc_default();
            finput.id = filter_id;
            finput.buffer = s->edit_buffer;
            finput.capacity = s->edit_buffer_cap;
            finput.placeholder = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrSearchPlaceholder, ETCH_STR_LIT("Search...")));
            finput.width = etch_sizing_grow(0.f, 0.f);
            finput.height = etch_sizing_fixed(m.height);
            finput.padding = etch_padding_xy(m.inset_x, m.inset_y);
            finput.font_size_px = font;
            finput.disabled = pop_inactive;
            finput.submit_on_enter = true;
            const auto fedit = etch_text_input(&finput);
            if (fedit.changed && !inlay_grow_pod(sslot->filter, sslot->filter_cap, fedit.byte_length + 1u,
                                                  kInputBufInitCap, kInputBufHardCap)) {
                inlay_ui_record_error(s, "Combobox: cannot retain search text; reduce query length");
            } else if (fedit.changed) {
                std::memcpy(sslot->filter, s->edit_buffer, fedit.byte_length + 1u);
                sslot->filter_len = fedit.byte_length;
                if (query_event) inlay_ui_queue_event(s, events, inlay_ui_slice(s, extra->submit_action),
                    extra->submit_handler, inlay_ui_input_json(s->etch, sslot->filter, fedit.byte_length));
                sslot->highlight_idx = 0;
                filter_changed = true;
                etch_request_redraw(s->etch);
            }
            filter_submitted = fedit.submitted;
        }

        // Keep the search editor outside the scrolling rows. A fresh list has
        // no Etch bounds yet; resolve its initial selection on the next layout.
        auto list = etch_box_desc_default();
        list.id = etch_id_index(popup_id, 0x5E05u);
        list.axis = ETCH_AXIS_COL;
        list.width = etch_sizing_grow(0.f, 0.f);
        const float header = is_searchable ? m.height + pop.gap : 0.f;
        list.height = etch_sizing_fit(0.f, std::fmax(1.f, max_height - pop.padding.top - pop.padding.bottom - header));
        list.scroll_y = list.clip_children = true;
        list.gap = pop.gap;
        list.pointer_passthrough = pop_inactive;
        etch_begin_box(&list);
        if (filter_changed || (is_open && !was_open)) etch_set_scroll_offset(list.id, {}, true);

        const uint32_t flen = (is_searchable && sslot) ? sslot->filter_len : 0u;
        const char* fstr = (is_searchable && sslot) ? sslot->filter : nullptr;
        uint32_t vis_count = 0u;
        // Never commit an item from the previous response during a query edit.
        const bool pending = loading || (external && query_event && filter_changed);
        for (uint32_t oi = 0u; !pending && !failed && oi < opt_count; ++oi) {
            if (!use_items_pool && hidden_child(s, opt_nodes[oi])) continue;
            if (external || flen == 0u || ci_contains(option_label(oi), fstr, flen) || ci_contains(option_value_str(oi), fstr, flen)) {
                vis_opts[vis_count++] = oi;
            }
        }

        auto opt_disabled = [&](uint32_t oi) noexcept -> bool {
            return use_items_pool ? s->tree.item_pool[cold->item_offset + oi].disabled
                                  : (s->tree.styles[opt_nodes[oi]].flags & NfDisabled) != 0u;
        };

        auto option_id = [&](uint32_t oi) noexcept {
            return use_items_pool ? etch_id_index(popup_id, 0x5E10u + oi)
                                  : etch_id_index(id, s->tree.nodes[opt_nodes[oi]].id);
        };
        bool navigated = false;
        bool reordered = false;
        const bool keyboard_owner = is_open && !pop_inactive && etch_overlay_accepts_keyboard(popup_id);
        if (!vis_count && sslot) {
            if (sslot->highlight_id && etch_focused(sslot->highlight_id)) etch_request_focus(is_searchable ? filter_id : 0u);
            sslot->highlight_id = 0;
            sslot->highlight_idx = -1;
        }
        if (is_open && !pop_inactive && vis_count > 0u && sslot) {
            auto& hl = sslot->highlight_idx;
            const auto unavailable = [&](uint32_t vi) { return opt_disabled(vis_opts[vi]); };
            // Retain the highlighted option, including while the search editor owns focus.
            const uint32_t old_id = sslot->highlight_id;
            if (was_open && !filter_changed && old_id &&
                (hl < 0 || hl >= int32_t(vis_count) || option_id(vis_opts[hl]) != old_id)) {
                hl = -1;
                for (uint32_t vi = 0; vi < vis_count; ++vi) {
                    if (option_id(vis_opts[vi]) == old_id) { hl = int32_t(vi); break; }
                }
                reordered = navigated = true;
            }
            const bool lost = old_id && (hl < 0 || hl >= int32_t(vis_count) || unavailable(uint32_t(hl)));
            if (!was_open || filter_changed || hl < 0 || hl >= int32_t(vis_count) || unavailable(uint32_t(hl))) {
                hl = enabled_choice({1, true}, vis_count, 0, unavailable);
                if (!filter_changed && !flen && active_opt_idx >= 0) {
                    for (uint32_t vi = 0; vi < vis_count; ++vi) {
                        if (vis_opts[vi] == uint32_t(active_opt_idx) && !unavailable(vi)) hl = int32_t(vi);
                    }
                }
                navigated = true;
            }
            if (was_open && keyboard_owner && !filter_changed && !navigated && !etch_focused(filter_id)) {
                // Assistive Focus need not be accompanied by a Tab key.
                const uint32_t focus = etch_focused_id();
                if (focus && focus != old_id) {
                    for (uint32_t vi = 0; vi < vis_count; ++vi) {
                        if (!unavailable(vi) && option_id(vis_opts[vi]) == focus) {
                            hl = int32_t(vi);
                            navigated = true;
                            break;
                        }
                    }
                }
            }
            if (lost && !filter_changed && etch_focused(old_id) && (hl < 0 || is_searchable)) {
                etch_request_focus(is_searchable ? filter_id : 0u);
            }
            // Enter opens the trigger OR accepts the active item, never both.
            if (was_open && keyboard_owner) {
                const bool editing = is_searchable && etch_focused(filter_id);
                const auto nav = choice_navigation(true, false, editing);
                const auto delta = etch_pointer_delta();
                const bool tab = etch_key_pressed(SDLK_TAB, true);
                const bool moved = allows_hover(s) && (delta.x != 0.f || delta.y != 0.f);
                if (nav.direction && hl >= 0) {
                    hl = enabled_choice(nav, vis_count, uint32_t(hl), unavailable);
                    navigated = true;
                } else if (tab || moved) {
                    for (uint32_t vi = 0; vi < vis_count; ++vi) {
                        const auto oid = option_id(vis_opts[vi]);
                        if (!unavailable(vi) && (tab ? etch_focused(oid) : etch_hovered(oid))) {
                            hl = int32_t(vi);
                            navigated = tab || !editing;
                            break;
                        }
                    }
                }
                if (hl >= 0 && (!lost || filter_changed) && (filter_submitted || (!editing &&
                        (etch_consume_key_pressed(SDLK_RETURN, false) || etch_consume_key_pressed(SDLK_KP_ENTER, false) ||
                         etch_consume_key_pressed(SDLK_SPACE, false))))) {
                    commit_opt_idx = int32_t(vis_opts[hl]);
                }
            }
            sslot->highlight_id = hl >= 0 ? option_id(vis_opts[hl]) : 0u;
        }

        const bool reveal = sslot && sslot->reveal_after_layout;
        if (sslot) {
            sslot->reveal_after_layout = navigated && (!was_open || filter_changed || reordered);
            if (sslot->reveal_after_layout) etch_request_redraw(s->etch);
        }
        if (vis_count == 0u) {
            const EtchStr message = failed ? inlay_ui_slice(s, extra->field_error)
                : pending ? (extra && extra->select_pending.len ? inlay_ui_slice(s, extra->select_pending) : ETCH_STR_LIT("Loading..."))
                : extra && extra->select_empty.len ? inlay_ui_slice(s, extra->select_empty)
                : inlay_ui_surface_str(s, InlayUiStrNoResults, ETCH_STR_LIT("No results"));
            const EtchStr status = inlay_ui_frame_text(s, message);
            auto empty_row = etch_box_desc_default();
            empty_row.id = etch_id_index(popup_id, 0x5E06u);
            empty_row.width = etch_sizing_grow(0.f, 0.f);
            empty_row.height = etch_sizing_fit(m.height, 0.f);
            empty_row.align_x = ETCH_ALIGN_X_CENTER;
            empty_row.align_y = ETCH_ALIGN_Y_CENTER;
            empty_row.padding = etch_padding_xy(8.f, 6.f);
            etch_begin_box(&empty_row);
            auto etd = etch_text_desc_default();
            etd.font_size_px = font;
            etd.color = failed ? theme.danger : theme.text_muted;
            etd.wrap = true;
            etch_emit_a11y_node(empty_row.id, failed ? ETCH_A11Y_ALERT : ETCH_A11Y_STATUS, status, {},
                pending ? uint32_t(ETCH_A11Y_STATE_BUSY) : 0u, 0u, 0.f, {});
            etch_text(status, &etd);
            etch_end_box();
        }

        const uint16_t chk_icon = etch_builtin_icon(s->etch, ETCH_STR_LIT("check"));
        for (uint32_t vi = 0u; vi < vis_count; ++vi) {
            const uint32_t oi = vis_opts[vi];
            const bool odis = disabled || opt_disabled(oi);
            const bool oactive = (int32_t(oi) == active_opt_idx);
            const bool ohl = !odis && sslot && (int32_t(vi) == sslot->highlight_idx);
            const uint32_t oid = option_id(oi);
            if (!use_items_pool) inlay_ui_stamp_drawn(s, opt_nodes[oi], oid);

            auto row = etch_box_desc_default();
            row.id = oid;
            row.axis = ETCH_AXIS_ROW;
            row.width = etch_sizing_grow(0.f, 0.f);
            row.height = etch_sizing_fit(m.height, 0.f);
            row.align_y = ETCH_ALIGN_Y_CENTER;
            row.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
            row.padding = etch_padding_xy(m.inset_x, m.inset_y * .5f);
            row.gap = m.gap;
            row.radius = etch_corners_all(theme.radius_small_px);
            row.continuous_corners = true;
            const auto rest = oactive ? theme.surface_selected : etch_color_transparent();
            const float highlight = etch_choice_progress(oid, ohl);
            row.background = etch_color_lerp_oklab(rest, theme.surface_hover, highlight);
            if (!odis && !pop_inactive) row.press_background = theme.surface_active;
            row.focusable = !odis && !pop_inactive;
            row.pointer_passthrough = pop_inactive;
            if (!use_items_pool) inlay_ui_populate_box_desc(s, s->tree.styles[opt_nodes[oi]], theme, oid, row, false);
            if (pop_inactive) row.pointer_passthrough = true;
            etch_begin_box(&row);
            choice_semantics(oid, ETCH_A11Y_LIST_ITEM, inlay_ui_frame_text(s, option_label(oi)), oactive, odis || pop_inactive);
            if (ohl && !pop_inactive) {
                if (keyboard_owner && navigated && (!is_searchable || !etch_focused(filter_id))) etch_request_focus(oid);
                if (reveal || (navigated && was_open && !filter_changed)) etch_scroll_into_view(list.id, oid, 0.f);
            }

            auto content = etch_box_desc_default();
            content.axis = ETCH_AXIS_ROW;
            content.align_y = ETCH_ALIGN_Y_CENTER;
            content.gap = m.gap;
            content.shrink_width = true;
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
                    td.font_size_px = font;
                    td.ellipsis = true;
                    td.color = odis ? theme.text_disabled : theme.text_primary;
                    td.wrap = false;
                    etch_text(inlay_ui_frame_text(s, olbl), &td);
                }
            }
            etch_end_box();

            if (oactive && chk_icon != ETCH_INVALID_ICON) {
                auto cic = etch_icon_desc_default();
                cic.icon_id = chk_icon;
                cic.size_px = font + 1.f;
                cic.color = theme.accent;
                etch_icon(&cic);
            }
            etch_end_box();

            if (!odis && !pop_inactive) {
                if (etch_hovered(oid)) etch_set_cursor(ETCH_CURSOR_HAND);
                if (commit_opt_idx < 0 && etch_clicked(oid)) commit_opt_idx = int32_t(oi);
            }
        }
        etch_end_box(); // list
        if (!pop_inactive) etch_end_focus_scope();
        etch_end_box();
        if (anim) etch_pop_layer();

        if (!pop_inactive && is_open && etch_back_button_pressed(s->etch)) {
            inlay_ui_set_overlay_back(events, cold ? inlay_ui_slice(s, cold->on_text_action) : EtchStr{},
                cold ? cold->on_text_handler : INLAY_UI_NONE, pop.z_index,
                !controlled_open && sslot ? id : 0u);
        }
        if (!disabled && commit_opt_idx >= 0 && commit_opt_idx < int32_t(opt_count)) {
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeClick;
            const NodeStyle* chosen_st = use_items_pool ? nullptr : &s->tree.styles[opt_nodes[commit_opt_idx]];
            if (!sel_ctrl) {
                if (UncontrolledControlSlot* commit_us = inlay_ui_find_or_add_uncontrolled(s, id)) {
                    const ColdVisualStyle* icold = chosen_st ? inlay_ui_get_cold(s, *chosen_st) : nullptr;
                    double chosen_num = 0.0;
                    if (icold && (icold->cflags2 & Cf2HasValueStr)) {
                        inlay_ui_uncontrolled_set_str(s, commit_us, inlay_ui_slice(s, icold->value_str));
                    } else if (chosen_st && inlay_ui_choice_number(s, *chosen_st, &chosen_num)) {
                        commit_us->has_str_val = false;
                        commit_us->has_num_val = true;
                        commit_us->sel_num_val = chosen_num;
                    } else {
                        commit_us->has_str_val = false;
                        commit_us->has_num_val = true;
                        commit_us->sel_num_val = static_cast<double>(commit_opt_idx);
                    }
                }
            }
            inlay_ui_emit_selection_value(s, events, st, chosen_st, commit_opt_idx);
            emit_open_change(false);
        } else if (!spres.exiting && is_open && !etch_back_button_pressed(s->etch) &&
                   etch_should_close_popover(popup_id, id)) {
            emit_open_change(false);
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeEscape;
        } else if (!pop_inactive && is_open) {
            etch_register_overlay(popup_id, pop.z_index, true);
        }
    }
    if (!disabled && sel_form && extra && extra->field_name.len > 0u) {
        const EtchStr err = sel_valid ? EtchStr{} : inlay_ui_surface_str(s, InlayUiStrFieldRequired, ETCH_STR_LIT("This field is required"));
        (void)inlay_ui_form_push_field(s, sel_form, {
            id, inlay_ui_frame_text(s, inlay_ui_slice(s, extra->field_name)),
            inlay_ui_frame_text(s, active_val), err, sel_valid, active_val_is_raw_json
        });
    }
}

#endif // INLAY_ENABLE_SCRIPT
