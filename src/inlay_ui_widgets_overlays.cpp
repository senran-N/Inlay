#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

namespace {

struct JsonCheckCursor {
    const char* p;
    const char* end;
};

void json_chk_ws(JsonCheckCursor& c) noexcept {
    while (c.p < c.end && (*c.p == ' ' || *c.p == '\t' || *c.p == '\r' || *c.p == '\n')) ++c.p;
}

bool json_chk_hex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

bool json_chk_str(JsonCheckCursor& c) noexcept {
    if (c.p >= c.end || *c.p != '"') return false;
    ++c.p;
    while (c.p < c.end) {
        const unsigned char ch = static_cast<unsigned char>(*c.p++);
        if (ch == '"') return true;
        if (ch < 0x20u) return false;
        if (ch == '\\') {
            if (c.p >= c.end) return false;
            const char esc = *c.p++;
            if (esc == '"' || esc == '\\' || esc == '/' || esc == 'b' || esc == 'f' || esc == 'n' || esc == 'r' || esc == 't') continue;
            if (esc == 'u') {
                if (c.end - c.p < 4) return false;
                for (int i = 0; i < 4; ++i) if (!json_chk_hex(*c.p++)) return false;
                continue;
            }
            return false;
        }
    }
    return false;
}

bool json_chk_val(JsonCheckCursor& c, uint32_t depth) noexcept {
    if (depth > 64u) return false;
    json_chk_ws(c);
    if (c.p >= c.end) return false;
    const char ch = *c.p;
    if (ch == '"') return json_chk_str(c);
    if (ch == '{') {
        ++c.p;
        json_chk_ws(c);
        if (c.p < c.end && *c.p == '}') { ++c.p; return true; }
        for (;;) {
            json_chk_ws(c);
            if (!json_chk_str(c)) return false;
            json_chk_ws(c);
            if (c.p >= c.end || *c.p != ':') return false;
            ++c.p;
            if (!json_chk_val(c, depth + 1u)) return false;
            json_chk_ws(c);
            if (c.p >= c.end) return false;
            if (*c.p == '}') { ++c.p; return true; }
            if (*c.p != ',') return false;
            ++c.p;
        }
    }
    if (ch == '[') {
        ++c.p;
        json_chk_ws(c);
        if (c.p < c.end && *c.p == ']') { ++c.p; return true; }
        for (;;) {
            if (!json_chk_val(c, depth + 1u)) return false;
            json_chk_ws(c);
            if (c.p >= c.end) return false;
            if (*c.p == ']') { ++c.p; return true; }
            if (*c.p != ',') return false;
            ++c.p;
        }
    }
    if (ch == 't') {
        if (c.end - c.p >= 4 && std::memcmp(c.p, "true", 4u) == 0) { c.p += 4; return true; }
        return false;
    }
    if (ch == 'f') {
        if (c.end - c.p >= 5 && std::memcmp(c.p, "false", 5u) == 0) { c.p += 5; return true; }
        return false;
    }
    if (ch == 'n') {
        if (c.end - c.p >= 4 && std::memcmp(c.p, "null", 4u) == 0) { c.p += 4; return true; }
        return false;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        if (*c.p == '-') ++c.p;
        if (c.p >= c.end) return false;
        if (*c.p == '0') { ++c.p; }
        else if (*c.p >= '1' && *c.p <= '9') { while (c.p < c.end && *c.p >= '0' && *c.p <= '9') ++c.p; }
        else return false;
        if (c.p < c.end && *c.p == '.') {
            ++c.p;
            if (c.p >= c.end || *c.p < '0' || *c.p > '9') return false;
            while (c.p < c.end && *c.p >= '0' && *c.p <= '9') ++c.p;
        }
        if (c.p < c.end && (*c.p == 'e' || *c.p == 'E')) {
            ++c.p;
            if (c.p < c.end && (*c.p == '+' || *c.p == '-')) ++c.p;
            if (c.p >= c.end || *c.p < '0' || *c.p > '9') return false;
            while (c.p < c.end && *c.p >= '0' && *c.p <= '9') ++c.p;
        }
        return true;
    }
    return false;
}

bool is_valid_json_str(EtchStr s) noexcept {
    if (!s.chars || s.length == 0u) return false;
    JsonCheckCursor c = {s.chars, s.chars + s.length};
    if (!json_chk_val(c, 0u)) return false;
    json_chk_ws(c);
    return c.p == c.end;
}

EtchStr build_menu_select_json(EtchContext* ctx, int32_t index, EtchStr val, EtchStr lbl) noexcept {
    auto jb = frame_json_begin(ctx, frame_json_cap(val.length + lbl.length, 64u));
    frame_json_lit(jb, "{\"index\":");
    frame_json_i32(jb, index);
    frame_json_lit(jb, ",\"value\":");
    frame_json_quoted(jb, val);
    frame_json_lit(jb, ",\"label\":");
    frame_json_quoted(jb, lbl);
    frame_json_lit(jb, "}");
    return frame_json_finish(jb);
}

void collect_plain_text_rec(const InlaySurface* s, uint32_t idx, char* dst, uint32_t& len, bool& sep, uint32_t depth) noexcept {
    if (depth > 16u || idx == INLAY_UI_NONE || idx >= s->tree.node_count) return;
    const auto& n = s->tree.nodes[idx];
    const auto& st = s->tree.styles[idx];
    if ((st.flags3 & (Nf3Hidden | Nf3ClassHidden)) || n.kind == INLAY_UI_KBD) return;
    if (n.text.length > 0u &&
        (n.kind == INLAY_UI_TEXT || n.kind == INLAY_UI_SPAN || n.kind == INLAY_UI_LINK ||
         n.kind == INLAY_UI_MENU_ITEM || n.kind == INLAY_UI_BADGE || n.kind == INLAY_UI_BUTTON))
    {
        if (len > 0u && sep) {
            if (dst) dst[len] = ' ';
            ++len;
        }
        if (dst) std::memcpy(dst + len, n.text.chars, n.text.length);
        len += n.text.length;
        sep = false;
    }
    for (uint32_t ch = n.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
        if (!(st.flags2 & Nf2RichInline)) sep = true;
        collect_plain_text_rec(s, ch, dst, len, sep, depth + 1u);
    }
}

EtchStr extract_menu_item_label(InlaySurface* s, uint32_t ni) noexcept {
    const auto& mnode = s->tree.nodes[ni];
    if (mnode.text.length > 0u) return mnode.text;
    uint32_t len = 0u;
    bool sep = false;
    for (uint32_t ch = mnode.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
        collect_plain_text_rec(s, ch, nullptr, len, sep, 0u);
        sep = true;
    }
    if (len == 0u) return {};
    auto* buf = static_cast<char*>(etch_frame_arena_alloc(s->etch, len, 1u));
    if (!buf) return {};
    uint32_t out_len = 0u;
    sep = false;
    for (uint32_t ch = mnode.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
        collect_plain_text_rec(s, ch, buf, out_len, sep, 0u);
        sep = true;
    }
    return {buf, out_len, false};
}

EtchPopupDesc init_menu_popup_desc(const InlaySurface* s, uint32_t popup_id, uint32_t trigger_id, bool attach_to_trigger,
                                   const NodeStyle& st, const ColdVisualStyle* cold,
                                   const EtchTheme& theme) noexcept {
    auto pd = etch_popup_desc_default();
    pd.id = popup_id;
    pd.trigger_id = trigger_id;
    pd.width = etch_sizing_fit(168.f, 360.f);
    pd.height = etch_sizing_fit(0.f, 420.f);
    pd.padding = etch_padding_all(4.f);
    pd.gap = 2.f;
    pd.attach_to_trigger = attach_to_trigger;
    pd.flip_on_overflow = true;
    pd.z_index = inlay_ui_floating_z(s, 145, 35, cold);
    pd.backdrop_blur = (cold && cold->backdrop_blur > 0.f) ? cold->backdrop_blur : 12.f;
    pd.radius = etch_corners_all(theme.radius_panel_px);
    if (st.bg.set) pd.background = inlay_ui_resolve_color(st.bg, theme, theme.bg_popup);
    if (st.border_color.set) pd.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_control);
    return pd;
}

void draw_menu_items(InlaySurface* s, uint32_t popup_id, const MenuSpec& spec,
                     const NodeStyle& st, const EtchTheme& theme, WidgetEvents* events) {
    for (uint32_t i = 0u; i < spec.item_count; ++i) {
        const MenuItemSpec& mi = s->tree.menu_items[spec.item_offset + i];
        if (mi.separator) {
            etch_menu_separator();
            continue;
        }

        const bool disabled = mi.disabled || (st.flags & NfDisabled);
        const bool tint_danger = mi.danger && !disabled;
        if (tint_danger) {
            EtchTheme danger_thm = theme;
            danger_thm.text_primary = theme.danger;
            etch_push_theme(&danger_thm);
        }

        auto mid = etch_menu_item_desc_default();
        mid.id = etch_id_index(popup_id, 0xA000u + i);
        mid.label = inlay_ui_frame_text(s, inlay_ui_slice(s, mi.label));
        mid.shortcut_hint = inlay_ui_frame_text(s, inlay_ui_slice(s, mi.shortcut));
        mid.icon_id = mi.has_icon ? mi.icon_id : uint16_t(ETCH_INVALID_ICON);
        mid.checked = mi.checked;
        mid.disabled = disabled;
        if (disabled && etch_focused(mid.id)) etch_request_focus(0u);
        const bool activated = etch_menu_item(&mid);

        if (tint_danger) etch_pop_theme();

        if (activated) {
            const EtchStr val = mi.value.len ? inlay_ui_slice(s, mi.value) : inlay_ui_slice(s, mi.label);
            const EtchStr lbl = inlay_ui_slice(s, mi.label);
            const EtchStr payload = build_menu_select_json(s->etch, static_cast<int32_t>(i), val, lbl);
            if (payload.length > 0u) {
                if (has_event(mi.action, mi.handler)) {
                    queue_slice_event(s, events, mi.action, mi.handler, payload, true);
                }
                if (has_event(st.action, st.handler)) {
                    queue_slice_event(s, events, st.action, st.handler, payload, false);
                }
            }
        }
    }
}

SheetStateSlot* find_or_add_sheet_state(InlaySurface* s, uint32_t element_id) noexcept {
    if (!s) return nullptr;
    for (uint32_t i = 0u; i < s->sheet_state_count; ++i) {
        if (s->sheet_states[i].element_id == element_id) {
            s->sheet_states[i].last_used_frame = s->frame_counter;
            return &s->sheet_states[i];
        }
    }
    SheetStateSlot* slot = nullptr;
    if (s->sheet_state_count < 64u &&
        inlay_grow_pod(s->sheet_states, s->sheet_state_cap, s->sheet_state_count + 1u, 8u, 64u)) {
        slot = &s->sheet_states[s->sheet_state_count++];
    } else if (s->sheet_state_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->sheet_state_count; ++i) {
            if (s->sheet_states[i].last_used_frame < s->sheet_states[victim].last_used_frame) victim = i;
        }
        slot = &s->sheet_states[victim];
    } else {
        return nullptr;
    }
    *slot = {};
    slot->element_id = element_id;
    slot->last_used_frame = s->frame_counter;
    return slot;
}

} // namespace

bool inlay_ui_parse_menu_widget(InlaySurface* s, JSValueConst props, bool has_props,
                       NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.menu_specs, s->tree.menu_spec_count,
                                             s->tree.menu_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    MenuSpec spec = {};
    spec.on_close_handler = INLAY_UI_NONE;
    spec.on_open_change_handler = INLAY_UI_NONE;

    if (has_props) {
        spec.label = inlay_ui_string_slice_prop(s, props, "label");
        if (JS_HasException(s->js)) return false;
        if (!spec.label.len) {
            spec.label = inlay_ui_string_slice_prop(s, props, "text");
            if (JS_HasException(s->js)) return false;
        }

        if (inlay_ui_opt_bool_prop(s, props, "open", &spec.open)) {
            spec.has_open = true;
        }

        float bblur = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "backdropBlur", &bblur, false, 0.0, 128.0)) {
            auto* cold = inlay_ui_ensure_cold(s, st);
            if (!cold) return false;
            cold->backdrop_blur = bblur;
        }
        if (JS_HasException(s->js)) return false;

        if (!has_event(st.action, st.handler)) {
            inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler);
            if (JS_HasException(s->js)) return false;
        }
        inlay_ui_parse_event_prop(s, props, "onClose", &spec.on_close_action, &spec.on_close_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onOpenChange", &spec.on_open_change_action, &spec.on_open_change_handler);
        if (JS_HasException(s->js)) return false;

        const JSValue items_v = JS_GetPropertyStr(s->js, props, "items");
        if (JS_IsArray(items_v)) {
            uint32_t raw_items = 0u;
            if (read_array_length(s, items_v, &raw_items) && raw_items > 0u) {
                const uint32_t item_count = raw_items > 256u ? 256u : raw_items;
                const uint32_t item_off = inlay_ui_alloc_pool(
                    s, s->tree.menu_items, s->tree.menu_item_count, s->tree.menu_item_cap, item_count, kMenuItemHardCap);
                if (item_off == INLAY_UI_NONE) {
                    JS_FreeValue(s->js, items_v);
                    return false;
                }
                spec.item_offset = item_off;
                spec.item_count = item_count;

                for (uint32_t i = 0u; i < item_count; ++i) {
                    MenuItemSpec mi = {};
                    mi.handler = INLAY_UI_NONE;
                    mi.icon_id = uint16_t(ETCH_INVALID_ICON);

                    const JSValue iv = JS_GetPropertyUint32(s->js, items_v, i);
                    if (JS_IsObject(iv) && !JS_IsNull(iv)) {
                        mi.separator = inlay_ui_bool_prop(s, iv, "separator") ||
                                       inlay_ui_bool_prop(s, iv, "divider");
                        if (!mi.separator) {
                            peek_str_prop(s, iv, "type", [&](const char* ch, size_t n) noexcept {
                                if (inlay_ui_str_eq(ch, n, "separator") || inlay_ui_str_eq(ch, n, "divider")) {
                                    mi.separator = true;
                                    return true;
                                }
                                return false;
                            });
                        }
                        mi.label = inlay_ui_string_slice_prop(s, iv, "label");
                        if (!mi.label.len && !JS_HasException(s->js))
                            mi.label = inlay_ui_string_slice_prop(s, iv, "text");
                        if (!JS_HasException(s->js))
                            mi.shortcut = inlay_ui_string_slice_prop(s, iv, "shortcut");
                        if (!JS_HasException(s->js))
                            mi.value = inlay_ui_string_slice_prop(s, iv, "value");

                        uint32_t ic = 0u;
                        if (!JS_HasException(s->js) &&
                            inlay_ui_opt_uint_prop(s, iv, "iconId", ETCH_MAX_VECTOR_ICONS - 1u, &ic)) {
                            mi.icon_id = static_cast<uint16_t>(ic);
                            mi.has_icon = true;
                        }
                        mi.checked = inlay_ui_bool_prop(s, iv, "checked");
                        mi.disabled = inlay_ui_bool_prop(s, iv, "disabled");
                        mi.danger = inlay_ui_bool_prop(s, iv, "danger");

                        if (!JS_HasException(s->js)) {
                            if (!inlay_ui_parse_event_prop(s, iv, "onClick", &mi.action, &mi.handler)) {
                                inlay_ui_parse_event_prop(s, iv, "action", &mi.action, &mi.handler);
                            }
                        }
                    } else if (!JS_IsUndefined(iv) && !JS_IsNull(iv)) {
                        const TextSlice sl = inlay_ui_copy_text_slice(s, iv);
                        const EtchStr sv = inlay_ui_slice(s, sl);
                        if (inlay_ui_equal(sv, "---") || inlay_ui_equal(sv, "-")) {
                            mi.separator = true;
                        } else {
                            mi.label = sl;
                            mi.value = sl;
                        }
                    }
                    JS_FreeValue(s->js, iv);
                    if (JS_HasException(s->js)) {
                        JS_FreeValue(s->js, items_v);
                        return false;
                    }
                    s->tree.menu_items[item_off + i] = mi;
                }
            }
        }
        JS_FreeValue(s->js, items_v);
    }

    s->tree.menu_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_toast_widget(InlaySurface* s, JSValueConst props, bool has_props,
                        NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.toast_specs, s->tree.toast_spec_count,
                                             s->tree.toast_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    ToastSpec spec = {};
    spec.variant = ToastInfo;
    spec.position = ToastBottomRight;
    spec.open = true;
    spec.dismissible = true;
    spec.action_handler = INLAY_UI_NONE;
    spec.dismiss_handler = INLAY_UI_NONE;
    st.int_value = 1; // 1 = "default" accent styling, 0 = explicit "info" blue

    if (has_props) {
        inlay_ui_opt_bool_prop(s, props, "open", &spec.open);
        inlay_ui_opt_bool_prop(s, props, "dismissible", &spec.dismissible);
        inlay_ui_opt_uint_prop(s, props, "stackIndex", 32u, &spec.stack_index);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_uint_prop(s, props, "durationMs", 600000u, &spec.duration_ms);
        if (JS_HasException(s->js)) return false;

        spec.title = inlay_ui_string_slice_prop(s, props, "title");
        if (JS_HasException(s->js)) return false;
        spec.description = inlay_ui_string_slice_prop(s, props, "description");
        if (JS_HasException(s->js)) return false;
        if (!spec.description.len) {
            spec.description = inlay_ui_string_slice_prop(s, props, "text");
            if (JS_HasException(s->js)) return false;
        }
        spec.action_label = inlay_ui_string_slice_prop(s, props, "actionLabel");
        if (JS_HasException(s->js)) return false;

        peek_str_prop(s, props, "variant", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "default")) { spec.variant = ToastInfo; st.int_value = 1; return true; }
            if (inlay_ui_str_eq(ch, n, "info")) { spec.variant = ToastInfo; st.int_value = 0; return true; }
            if (inlay_ui_str_eq(ch, n, "success")) { spec.variant = ToastSuccess; st.int_value = 0; return true; }
            if (inlay_ui_str_eq(ch, n, "warning") || inlay_ui_str_eq(ch, n, "warn")) {
                spec.variant = ToastWarning; st.int_value = 0; return true;
            }
            if (inlay_ui_str_eq(ch, n, "danger") || inlay_ui_str_eq(ch, n, "error")) {
                spec.variant = ToastDanger; st.int_value = 0; return true;
            }
            return false;
        });

        peek_str_prop(s, props, "position", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "bottom-right") || inlay_ui_str_eq(ch, n, "bottomRight")) {
                spec.position = ToastBottomRight; return true;
            }
            if (inlay_ui_str_eq(ch, n, "bottom-left") || inlay_ui_str_eq(ch, n, "bottomLeft")) {
                spec.position = ToastBottomLeft; return true;
            }
            if (inlay_ui_str_eq(ch, n, "bottom-center") || inlay_ui_str_eq(ch, n, "bottomCenter")) {
                spec.position = ToastBottomCenter; return true;
            }
            if (inlay_ui_str_eq(ch, n, "top-right") || inlay_ui_str_eq(ch, n, "topRight")) {
                spec.position = ToastTopRight; return true;
            }
            if (inlay_ui_str_eq(ch, n, "top-left") || inlay_ui_str_eq(ch, n, "topLeft")) {
                spec.position = ToastTopLeft; return true;
            }
            if (inlay_ui_str_eq(ch, n, "top-center") || inlay_ui_str_eq(ch, n, "topCenter")) {
                spec.position = ToastTopCenter; return true;
            }
            return false;
        });

        float bblur = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "backdropBlur", &bblur, false, 0.0, 128.0)) {
            auto* cold = inlay_ui_ensure_cold(s, st);
            if (!cold) return false;
            cold->backdrop_blur = bblur;
        }
        if (JS_HasException(s->js)) return false;

        inlay_ui_parse_event_prop(s, props, "onAction", &spec.action_name, &spec.action_handler);
        if (JS_HasException(s->js)) return false;
        if (!inlay_ui_parse_event_prop(s, props, "onClose", &spec.dismiss_action, &spec.dismiss_handler)) {
            inlay_ui_parse_event_prop(s, props, "onDismiss", &spec.dismiss_action, &spec.dismiss_handler);
        }
        if (JS_HasException(s->js)) return false;
    }

    s->tree.toast_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_menu_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                      uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.menu_spec_count) return;
    const MenuSpec& spec = s->tree.menu_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    bool has_composable_items = false;
    uint32_t total_menu_items = 0u;
    uint32_t total_triggers = 0u;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        const InlayUiKind ck = s->tree.nodes[at].kind;
        if (ck == INLAY_UI_MENU_ITEM || ck == INLAY_UI_MENU_SEPARATOR) {
            has_composable_items = true;
            ++total_menu_items;
        } else {
            ++total_triggers;
        }
    }
    uint32_t stack_menu_items[64] = {};
    uint32_t* menu_item_nodes = stack_menu_items;
    uint32_t menu_item_cap = 64u;
    if (total_menu_items > 64u) {
        if (auto* dyn = static_cast<uint32_t*>(
                etch_frame_arena_alloc(s->etch, size_t(total_menu_items) * sizeof(uint32_t), alignof(uint32_t)))) {
            menu_item_nodes = dyn;
            menu_item_cap = total_menu_items;
        }
    }
    uint32_t stack_triggers[16] = {};
    uint32_t* trigger_nodes = stack_triggers;
    uint32_t trigger_cap = 16u;
    if (total_triggers > 16u) {
        if (auto* dyn = static_cast<uint32_t*>(
                etch_frame_arena_alloc(s->etch, size_t(total_triggers) * sizeof(uint32_t), alignof(uint32_t)))) {
            trigger_nodes = dyn;
            trigger_cap = total_triggers;
        }
    }
    uint32_t menu_item_cnt = 0u;
    uint32_t trigger_cnt = 0u;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        const InlayUiKind ck = s->tree.nodes[at].kind;
        if (ck == INLAY_UI_MENU_ITEM || ck == INLAY_UI_MENU_SEPARATOR) {
            if (menu_item_cnt < menu_item_cap) menu_item_nodes[menu_item_cnt++] = at;
        } else if (trigger_cnt < trigger_cap) {
            trigger_nodes[trigger_cnt++] = at;
        }
    }

    if (has_composable_items) {
        const uint32_t trigger_id = etch_id_index(id, 0xE101u);
        const uint32_t popup_id = etch_id_index(id, 0xE102u);
        SelectStateSlot* init_mslot = inlay_ui_find_or_add_select_state(s, id);
        uint32_t mslot_idx = init_mslot
            ? static_cast<uint32_t>(init_mslot - inlay_ui_ext(s)->select_states)
            : INLAY_UI_NONE;
        const auto get_mslot = [&]() noexcept -> SelectStateSlot* {
            auto* e = inlay_ui_ext(s);
            if (mslot_idx < e->select_state_count && e->select_states[mslot_idx].element_id == id) {
                return &e->select_states[mslot_idx];
            }
            for (uint32_t i = 0u; i < e->select_state_count; ++i) {
                if (e->select_states[i].element_id == id) {
                    mslot_idx = i;
                    return &e->select_states[i];
                }
            }
            return nullptr;
        };
        const bool has_ctrl_open = spec.has_open || ((st.flags2 & Nf2HasOpen) != 0u);
        const bool ctrl_open_val = (st.flags2 & Nf2HasOpen) ? ((st.flags & NfOpen) != 0u) : spec.open;
        bool is_open = has_ctrl_open ? ctrl_open_val : (init_mslot && init_mslot->open);
        const bool was_open = is_open;
        if ((!is_open || (st.flags & NfDisabled)) && init_mslot) init_mslot->highlight_idx = -1;
        const auto set_menu_open = [&](bool next_open) {
            if (!has_ctrl_open) {
                if (SelectStateSlot* ms = get_mslot()) {
                    ms->open = next_open;
                    if (next_open) ms->highlight_idx = -1;
                    etch_request_redraw(s->etch);
                }
            }
            if (has_event(spec.on_open_change_action, spec.on_open_change_handler)) {
                queue_slice_event(s, events, spec.on_open_change_action, spec.on_open_change_handler,
                                  next_open ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
            }
            if (!next_open && has_event(spec.on_close_action, spec.on_close_handler)) {
                queue_slice_event(s, events, spec.on_close_action, spec.on_close_handler, ETCH_STR_LIT("false"));
            }
            if (!has_ctrl_open) is_open = next_open;
        };

        if (trigger_cnt > 0u) {
            auto trig = etch_box_desc_default();
            trig.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
            trig.width = etch_sizing_fit(0.f, 0.f);
            trig.height = etch_sizing_fit(0.f, 0.f);
            trig.focusable = (st.flags & NfDisabled) == 0u;
            inlay_ui_populate_box_desc(s, st, theme, trigger_id, trig, use_layer);
            etch_begin_box(&trig);
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = (trig.axis == ETCH_AXIS_COL);
            for (uint32_t ti = 0u; ti < trigger_cnt; ++ti) {
                inlay_ui_draw_node(s, trigger_nodes[ti], id, theme, events);
            }
            s->draw_parent_col = prev_col;
            etch_end_box();

            if ((st.flags & NfDisabled) == 0u) {
                if (etch_hovered(trigger_id)) etch_set_cursor(ETCH_CURSOR_HAND);
                bool trig_act = is_activated(trigger_id);
                for (uint32_t ti = 0u; !trig_act && ti < trigger_cnt; ++ti) {
                    const uint32_t cid = etch_id_index(id, s->tree.nodes[trigger_nodes[ti]].id);
                    if (is_activated(cid) || subtree_clicked(s, s->tree.nodes[trigger_nodes[ti]].first_child, cid)) {
                        trig_act = true;
                    }
                }
                if (trig_act) set_menu_open(!is_open);
            }
        } else {
            auto btn = etch_button_desc_default();
            btn.id = trigger_id;
            const EtchStr lbl = spec.label.len ? inlay_ui_slice(s, spec.label)
                              : node.text.length ? node.text
                              : inlay_ui_surface_str(s, InlayUiStrMenuLabel, ETCH_STR_LIT("Menu"));
            btn.label = inlay_ui_frame_text(s, lbl);
            btn.variant = static_cast<EtchButtonVariant>(st.button_variant);
            btn.disabled = (st.flags & NfDisabled) != 0u;
            if (etch_button(&btn)) set_menu_open(!is_open);
        }

        // Navigate by logical item, then activate only the focused row. A stale
        // focus ID must never overwrite a separate highlight-based commit.
        int32_t commit_mi = -1;
        const bool parent_disabled = (st.flags & NfDisabled) != 0u;
        const bool keyboard_owner = is_open && !parent_disabled && etch_overlay_accepts_keyboard(popup_id);
        bool reveal = false;
        if (auto* ms = get_mslot(); ms && was_open && keyboard_owner && menu_item_cnt) {
            const bool down = etch_consume_key_pressed(SDLK_DOWN, true);
            const bool up = !down && etch_consume_key_pressed(SDLK_UP, true);
            const bool tab = etch_key_pressed(SDLK_TAB, true);
            const auto delta = etch_pointer_delta();
            const bool moved = allows_hover(s) && (delta.x != 0.f || delta.y != 0.f);
            const int32_t count = int32_t(menu_item_cnt);
            // Keep the first arrow's edge semantics, then follow the stable focused ID
            // across reordering rather than interpreting the previous ordinal again.
            const int32_t old = ms->highlight_idx;
            ms->highlight_idx = -1;
            const auto available = [&](uint32_t ni) {
                return s->tree.nodes[ni].kind == INLAY_UI_MENU_ITEM && !hidden_child(s, ni) &&
                       (s->tree.styles[ni].flags & NfDisabled) == 0u;
            };
            if (old >= 0 || tab || moved) {
                for (int32_t i = 0; i < count; ++i) {
                    const uint32_t ni = menu_item_nodes[i];
                    const auto& item = s->tree.nodes[ni];
                    if (!available(ni)) continue;
                    const uint32_t mid = etch_id_index(id, item.id);
                    if (moved && !tab && !up && !down && etch_hovered(mid)) {
                        ms->highlight_idx = i;
                        if (!etch_focused(mid)) etch_request_focus(mid);
                        break;
                    }
                    if (etch_focused(mid)) ms->highlight_idx = i;
                }
            }
            // Keep an unavailable item's position for the next arrow without
            // arming its replacement on Enter.
            if (ms->highlight_idx < 0 && old >= 0 && old < count && !available(menu_item_nodes[old]))
                ms->highlight_idx = old;
            if (down || up) {
                const int32_t start = ms->highlight_idx < 0 ? (up ? 0 : -1) : ms->highlight_idx;
                for (int32_t i = 0; i < count; ++i) {
                    const int32_t next = down ? (start + i + 1) % count : (start + count - i - 1) % count;
                    const uint32_t ni = menu_item_nodes[next];
                    if (!available(ni)) continue;
                    ms->highlight_idx = next;
                    etch_request_focus(etch_id_index(id, s->tree.nodes[ni].id));
                    break;
                }
            }
            reveal = down || up || tab || (!moved && old != ms->highlight_idx);
        }

        const auto motion = inlay_ui_motion(cold, ETCH_MOTION_OVERLAY);
        const EtchPresenceResult mpres = etch_presence(etch_id_index(id, 0xE103u), is_open, motion.spring);
        if (mpres.visible) {
            const bool anim = mpres.opacity < 0.999f || mpres.exiting;
            if (anim) {
                inlay_ui_push_motion(motion, mpres.opacity);
            }
            auto pop = etch_box_desc_default();
            pop.id = popup_id;
            pop.axis = ETCH_AXIS_COL;
            pop.width = etch_sizing_fit(184.f, 360.f);
            const float vh = etch_element_bounds(inlay_ui_ext(s)->last_view_id).h;
            const float max_height = vh > 12.f ? std::fmin(420.f, vh - 12.f) : 420.f;
            pop.height = etch_sizing_fit(0.f, max_height);
            pop.scroll_y = pop.clip_children = pop.show_scrollbar = true;
            pop.padding = etch_padding_all(4.f);
            pop.gap = 2.f;
            inlay_ui_apply_surface(pop, theme, ETCH_MATERIAL_FLOATING);
            pop.background = inlay_ui_resolve_color(st.bg, theme, pop.background);
            pop.border_color = inlay_ui_resolve_color(st.border_color, theme, pop.border_color);
            pop.backdrop_blur = (cold && cold->backdrop_blur > 0.f) ? cold->backdrop_blur : 14.f;
            pop.attach_to = ETCH_ATTACH_ELEMENT;
            pop.attach_element_id = trigger_id;
            pop.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
            pop.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            pop.floating_offset = {0.f, 4.f};
            pop.flip_on_overflow = true;
            pop.clamp_to_viewport = true;
            pop.z_index = inlay_ui_floating_z(s, 145, 35, cold);
            pop.pointer_passthrough = mpres.exiting;
            etch_begin_box(&pop);
            const bool trap_keys = !mpres.exiting && keyboard_owner;
            if (trap_keys) etch_begin_focus_scope(etch_id_index(popup_id, 0xF0C4u), true);

            const uint16_t chk_ic = etch_builtin_icon(s->etch, ETCH_STR_LIT("check"));
            for (uint32_t mi = 0u; mi < menu_item_cnt; ++mi) {
                const uint32_t ni = menu_item_nodes[mi];
                const auto& mnode = s->tree.nodes[ni];
                const auto& mst = s->tree.styles[ni];
                const ColdVisualStyle* mcold = inlay_ui_get_cold(s, mst);
                const uint32_t mid = etch_id_index(id, mnode.id);
                if (hidden_child(s, ni)) {
                    if (etch_focused(mid)) etch_request_focus(0u);
                    continue;
                }
                inlay_ui_stamp_drawn(s, ni, mid);

                if (mnode.kind == INLAY_UI_MENU_SEPARATOR) {
                    auto sep = etch_box_desc_default();
                    sep.width = etch_sizing_grow(0.f, 0.f);
                    sep.height = etch_sizing_fixed(1.f);
                    sep.margin = etch_padding_xy(4.f, 3.f);
                    sep.background = theme.border_line;
                    etch_box(&sep);
                    continue;
                }

                const bool mdis = parent_disabled || (mst.flags & NfDisabled) != 0u;
                if (mdis && etch_focused(mid)) etch_request_focus(0u);
                const bool mchk = (mst.flags & NfChecked) != 0u;
                const CoreNodeExtra* mextra = inlay_ui_get_core_extra(s, ni);
                const bool mdanger = mextra && (mextra->flags2 & Cef2MenuItemDanger) != 0u;
                SelectStateSlot* cur_mslot = get_mslot();
                const bool mhl = !mdis && cur_mslot && int32_t(mi) == cur_mslot->highlight_idx && etch_focused(mid);
                const EtchColor fg = mdis ? theme.text_disabled
                                   : (mdanger ? theme.danger : resolve_ref(mst.color, theme, theme.text_primary));

                auto row = etch_box_desc_default();
                row.axis = ETCH_AXIS_ROW;
                row.width = etch_sizing_grow(0.f, 0.f);
                row.height = etch_sizing_fit(28.f, 0.f);
                row.align_y = ETCH_ALIGN_Y_CENTER;
                row.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
                row.padding = etch_padding_xy(8.f, 5.f);
                row.gap = 8.f;
                row.radius = etch_corners_all(theme.radius_small_px);
                row.continuous_corners = true;
                row.background = mhl ? theme.surface_hover : etch_color_transparent();
                if (!mdis && !mpres.exiting) {
                    row.hover_background = mdanger
                        ? etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, 24u)
                        : theme.surface_hover;
                }
                inlay_ui_populate_box_desc(s, mst, theme, mid, row, false);
                row.focusable = !mdis && trap_keys;
                if (mhl && reveal) etch_scroll_into_view(popup_id, mid, 4.f);
                etch_begin_box(&row);
                const EtchStr mlabel = extract_menu_item_label(s, ni);
                const EtchStr mshortcut = (mcold && (mcold->cflags2 & Cf2HasLabelStr) && mcold->label_str.len > 0u)
                    ? inlay_ui_slice(s, mcold->label_str)
                    : EtchStr{};
                uint32_t mstates = ETCH_A11Y_STATE_NONE;
                if (mdis) mstates |= ETCH_A11Y_STATE_DISABLED;
                if (mchk) mstates |= ETCH_A11Y_STATE_CHECKED;
                if (mhl) mstates |= ETCH_A11Y_STATE_SELECTED;
                const uint32_t macts = (mdis || mpres.exiting)
                    ? 0u
                    : (etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS));
                etch_emit_a11y_node(mid, ETCH_A11Y_MENU_ITEM, inlay_ui_frame_text(s, mlabel),
                                    inlay_ui_frame_text(s, mshortcut), mstates, macts, 0.f, {});

                auto left = etch_box_desc_default();
                left.axis = ETCH_AXIS_ROW;
                left.align_y = ETCH_ALIGN_Y_CENTER;
                left.gap = 8.f;
                left.width = etch_sizing_grow(0.f, 0.f);
                left.height = etch_sizing_fit(0.f, 0.f);
                etch_begin_box(&left);

                const uint16_t item_ic = inlay_ui_resolve_icon_id(s, mst, mcold);
                if (item_ic != ETCH_INVALID_ICON) {
                    auto ic = etch_icon_desc_default();
                    ic.icon_id = item_ic;
                    ic.size_px = 14.f;
                    ic.color = mdanger ? theme.danger : (mdis ? theme.text_disabled : theme.text_secondary);
                    etch_icon(&ic);
                } else if (mchk && chk_ic != ETCH_INVALID_ICON) {
                    auto ic = etch_icon_desc_default();
                    ic.icon_id = chk_ic;
                    ic.size_px = 14.f;
                    ic.color = theme.accent;
                    etch_icon(&ic);
                }

                auto* e = inlay_ui_ext(s);
                bool pushed_minh = false;
                if (e->text_inherit_depth < kMaxTextInherit) {
                    InheritedTextStyle minh = e->text_inherit_depth > 0u
                        ? e->text_inherit_stack[e->text_inherit_depth - 1u]
                        : InheritedTextStyle{};
                    minh.has_color = true;
                    minh.color = fg;
                    minh.has_font_size = true;
                    minh.font_size = 13.f;
                    e->text_inherit_stack[e->text_inherit_depth++] = minh;
                    pushed_minh = true;
                }
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = false;
                if (mnode.first_child != INLAY_UI_NONE) {
                    for (uint32_t ch = mnode.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                        inlay_ui_draw_node(s, ch, mid, theme, events);
                    }
                } else if (mnode.text.length > 0u) {
                    auto td = etch_text_desc_default();
                    td.font_size_px = 13.f;
                    td.color = fg;
                    td.wrap = false;
                    etch_text(inlay_ui_frame_text(s, mnode.text), &td);
                }
                s->draw_parent_col = prev_col;
                if (pushed_minh) --e->text_inherit_depth;
                etch_end_box();

                if (mcold && (mcold->cflags2 & Cf2HasLabelStr) && mcold->label_str.len > 0u) {
                    auto td = etch_text_desc_default();
                    td.font_id = uint16_t(ETCH_FONT_MONO);
                    td.font_size_px = 11.f;
                    td.color = theme.text_muted;
                    td.wrap = false;
                    etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, mcold->label_str)), &td);
                }
                etch_end_box();

                if (!mdis && !mpres.exiting) {
                    if (etch_hovered(mid)) etch_set_cursor(ETCH_CURSOR_HAND);
                    if (was_open && commit_mi < 0 && (etch_clicked(mid) ||
                        (keyboard_owner && etch_focused(mid) && (etch_consume_key_pressed(SDLK_RETURN, false) ||
                         etch_consume_key_pressed(SDLK_KP_ENTER, false) || etch_consume_key_pressed(SDLK_SPACE, false)))))
                        commit_mi = int32_t(mi);
                }
            }
            if (trap_keys) etch_end_focus_scope();
            etch_end_box();
            if (anim) etch_pop_layer();

            if (commit_mi >= 0 && commit_mi < int32_t(menu_item_cnt)) {
                const uint32_t ni = menu_item_nodes[commit_mi];
                const auto& mst = s->tree.styles[ni];
                const ColdVisualStyle* mcold = inlay_ui_get_cold(s, mst);
                const EtchStr mlabel = extract_menu_item_label(s, ni);
                const EtchStr val = (mcold && (mcold->cflags2 & Cf2HasValueStr))
                    ? inlay_ui_slice(s, mcold->value_str)
                    : mlabel;
                const EtchStr payload = build_menu_select_json(s->etch, commit_mi, val, mlabel);
                if (payload.length > 0u) {
                    if (has_event(mst.action, mst.handler)) {
                        queue_slice_event(s, events, mst.action, mst.handler, payload, false);
                    }
                    if (has_event(st.action, st.handler)) {
                        queue_slice_event(s, events, st.action, st.handler, payload, false);
                    }
                }
                set_menu_open(false);
            } else if (!mpres.exiting && is_open && etch_should_close_popover(popup_id, trigger_id)) {
                set_menu_open(false);
                inlay_ui_ext(s)->child_consumed_mask |= (ConsumeEscape | ConsumeClick);
            } else if (!mpres.exiting && is_open) {
                etch_register_overlay(popup_id, pop.z_index, true);
            }
        }
        return;
    }

    const uint32_t trigger_id = etch_id_index(id, 0xE101u);
    const uint32_t popup_id = etch_id_index(id, 0xE102u);
    const bool was_open = etch_is_popup_open(popup_id);
    const bool has_ctrl_open = spec.has_open || ((st.flags2 & Nf2HasOpen) != 0u);
    const bool ctrl_open_val = (st.flags2 & Nf2HasOpen) ? ((st.flags & NfOpen) != 0u) : spec.open;

    if (has_ctrl_open) {
        if (ctrl_open_val && !was_open) {
            const EtchRect tb = etch_element_bounds(trigger_id);
            etch_open_popup(popup_id, {tb.x, tb.y + tb.h});
        } else if (!ctrl_open_val && was_open) {
            etch_close_popup(popup_id);
        }
    }

    bool emitted_open_change = false;
    auto handle_trigger = [&]() {
        if (was_open) {
            etch_close_popup(popup_id);
            if (has_event(spec.on_open_change_action, spec.on_open_change_handler)) {
                queue_slice_event(s, events, spec.on_open_change_action, spec.on_open_change_handler, ETCH_STR_LIT("false"));
                emitted_open_change = true;
            }
        } else {
            if (!has_ctrl_open || ctrl_open_val) {
                const EtchRect tb = etch_element_bounds(trigger_id);
                etch_open_popup(popup_id, {tb.x, tb.y + tb.h});
            }
            if (has_event(spec.on_open_change_action, spec.on_open_change_handler)) {
                queue_slice_event(s, events, spec.on_open_change_action, spec.on_open_change_handler, ETCH_STR_LIT("true"));
                emitted_open_change = true;
            }
        }
    };

    if (node.first_child != INLAY_UI_NONE) {
        auto trig = etch_box_desc_default();
        trig.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        trig.width = etch_sizing_fit(0.f, 0.f);
        trig.height = etch_sizing_fit(0.f, 0.f);
        trig.focusable = (st.flags & NfDisabled) == 0u;
        inlay_ui_populate_box_desc(s, st, theme, trigger_id, trig, use_layer);
        etch_begin_box(&trig);
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = (trig.axis == ETCH_AXIS_COL);
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        etch_end_box();

        if ((st.flags & NfDisabled) == 0u) {
            if (etch_hovered(trigger_id)) etch_set_cursor(ETCH_CURSOR_HAND);
            if (is_activated(trigger_id) || subtree_clicked(s, node.first_child, id)) {
                handle_trigger();
            }
        }
    } else {
        auto btn = etch_button_desc_default();
        btn.id = trigger_id;
        const EtchStr lbl = spec.label.len ? inlay_ui_slice(s, spec.label)
                          : node.text.length ? node.text
                                             : inlay_ui_surface_str(s, InlayUiStrMenuLabel, ETCH_STR_LIT("Menu"));
        btn.label = inlay_ui_frame_text(s, lbl);
        btn.variant = static_cast<EtchButtonVariant>(st.button_variant);
        btn.disabled = (st.flags & NfDisabled) != 0u;
        if (has_explicit_w(s, st, cold)) btn.width = inlay_ui_resolve_sizing(s, st, cold, false, btn.width);
        if (has_explicit_h(s, st, cold)) btn.height = inlay_ui_resolve_sizing(s, st, cold, true, btn.height);
        if (st.flags & NfHasPadding) btn.padding = st.padding;
        if ((st.flags & NfHasSize) && st.font_size > 0.f) btn.font_size_px = st.font_size;
        if (st.flags & NfHasFontId) btn.font_id = st.font_id;
        if (st.flags & NfRadiusSet) btn.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_control_px);
        if (etch_button(&btn)) {
            handle_trigger();
        }
    }

    auto pd = init_menu_popup_desc(s, popup_id, trigger_id, true, st, cold, theme);

    if (etch_begin_popup(&pd)) {
        etch_begin_focus_scope(etch_id_index(popup_id, 0xF0C4u), true);
        draw_menu_items(s, popup_id, spec, st, theme, events);
        etch_end_focus_scope();
        etch_end_popup();
    }

    if (was_open && !etch_is_popup_open(popup_id)) {
        inlay_ui_ext(s)->child_consumed_mask |= (ConsumeEscape | ConsumeClick);
        if (has_event(spec.on_close_action, spec.on_close_handler)) {
            queue_slice_event(s, events, spec.on_close_action, spec.on_close_handler, ETCH_STR_LIT("false"));
        }
        if (!emitted_open_change && has_event(spec.on_open_change_action, spec.on_open_change_handler)) {
            queue_slice_event(s, events, spec.on_open_change_action, spec.on_open_change_handler, ETCH_STR_LIT("false"));
        }
    }
}

void inlay_ui_draw_context_menu_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                              uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.menu_spec_count) return;
    const MenuSpec& spec = s->tree.menu_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    const uint32_t target_id = etch_id_index(id, 0xC701u);
    const uint32_t popup_id = etch_id_index(id, 0xC702u);

    uint32_t eff_target = 0u;
    if (node.first_child != INLAY_UI_NONE) {
        eff_target = target_id;
        auto wrap = etch_box_desc_default();
        wrap.axis = (st.flags & NfColumn) ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        wrap.width = etch_sizing_fit(0.f, 0.f);
        wrap.height = etch_sizing_fit(0.f, 0.f);
        inlay_ui_populate_box_desc(s, st, theme, target_id, wrap, use_layer);
        etch_begin_box(&wrap);
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = (wrap.axis == ETCH_AXIS_COL);
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, target_id, theme, events);
        }
        s->draw_parent_col = prev_col;
        etch_end_box();
    }

    const bool was_open = etch_is_popup_open(popup_id);
    const bool child_rclick = (node.first_child != INLAY_UI_NONE) &&
                              subtree_right_clicked(s, node.first_child, target_id);
    const bool rclicked = eff_target
        ? (etch_right_clicked(eff_target) || child_rclick)
        : etch_right_clicked_anywhere();
    const bool custom_popup = (cold && cold->backdrop_blur > 0.f) || st.bg.set || st.border_color.set;

    if (custom_popup) {
        if (rclicked) {
            etch_open_popup(popup_id, etch_pointer_pos());
        }
        auto pd = init_menu_popup_desc(s, popup_id, eff_target, false, st, cold, theme);
        if (etch_begin_popup(&pd)) {
            etch_begin_focus_scope(etch_id_index(popup_id, 0xF0C4u), true);
            draw_menu_items(s, popup_id, spec, st, theme, events);
            etch_end_focus_scope();
            etch_end_popup();
        }
    } else {
        if (child_rclick) {
            etch_open_popup(popup_id, etch_pointer_pos());
        }
        if (etch_begin_context_menu(popup_id, eff_target)) {
            draw_menu_items(s, popup_id, spec, st, theme, events);
            etch_end_context_menu();
        }
    }

    if (was_open && !etch_is_popup_open(popup_id)) {
        inlay_ui_ext(s)->child_consumed_mask |= (ConsumeEscape | ConsumeClick);
        if (has_event(spec.on_close_action, spec.on_close_handler)) {
            queue_slice_event(s, events, spec.on_close_action, spec.on_close_handler, ETCH_STR_LIT("false"));
        }
    }
}

void inlay_ui_draw_toast_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                       uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.toast_spec_count) return;
    const ToastSpec& spec = s->tree.toast_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    const bool toast_open = (st.flags2 & Nf2HasOpen) ? ((st.flags & NfOpen) != 0u) : spec.open;
    if (!toast_open) {
        for (uint32_t ti = 0u; ti < s->toast_timer_count; ++ti) {
            if (s->toast_timers[ti].element_id == id) {
                s->toast_timers[ti].opened_ms = 0.0;
                s->toast_timers[ti].fired = false;
                s->toast_timers[ti].last_used_frame = 0u;
                break;
            }
        }
    }
    const auto motion = inlay_ui_motion(cold, ETCH_MOTION_NOTICE);
    const EtchPresenceResult pres = etch_presence(etch_id_index(id, 0x70A5u), toast_open, motion.spring);
    if (!pres.visible) return;
    inlay_ui_stamp_drawn(s, index, id);

    if (toast_open && spec.duration_ms > 0u) {
        const uint32_t tslot_idx = inlay_ui_lru_acquire_slot(
            s->toast_timers, s->toast_timer_count, s->toast_timer_cap,
            8u, 64u, s->desc.max_nodes, id, s->frame_counter);
        ToastTimerSlot* tslot = (tslot_idx != INLAY_UI_NONE) ? &s->toast_timers[tslot_idx] : nullptr;
        if (tslot) {
            const double now = inlay_ui_now_ms(s);
            if (tslot->opened_ms <= 0.0) {
                tslot->opened_ms = now;
                tslot->fired = false;
            }
            if (!tslot->fired && (now - tslot->opened_ms) >= double(spec.duration_ms)) {
                tslot->fired = true;
                if (has_event(spec.dismiss_action, spec.dismiss_handler)) {
                    queue_slice_event(s, events, spec.dismiss_action, spec.dismiss_handler, ETCH_STR_LIT("false"), true);
                } else if (has_event(st.action, st.handler)) {
                    queue_slice_event(s, events, st.action, st.handler, ETCH_STR_LIT("false"), true);
                }
            } else if (!tslot->fired) {
                inlay_ui_wake_at(s, tslot->opened_ms + double(spec.duration_ms));
            }
        }
    }

    constexpr float kInset = 20.f;
    EtchAnchor anchor_parent = ETCH_ANCHOR_BOTTOM_RIGHT;
    EtchAnchor anchor_elem = ETCH_ANCHOR_BOTTOM_RIGHT;
    EtchVec2 base_off = {-kInset, -kInset};
    float slide_dir = 1.f;

    switch (spec.position) {
        case ToastBottomRight:
            anchor_parent = ETCH_ANCHOR_BOTTOM_RIGHT;
            anchor_elem = ETCH_ANCHOR_BOTTOM_RIGHT;
            base_off = {-kInset, -kInset};
            slide_dir = 1.f;
            break;
        case ToastBottomLeft:
            anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
            anchor_elem = ETCH_ANCHOR_BOTTOM_LEFT;
            base_off = {kInset, -kInset};
            slide_dir = 1.f;
            break;
        case ToastBottomCenter:
            anchor_parent = ETCH_ANCHOR_BOTTOM_CENTER;
            anchor_elem = ETCH_ANCHOR_BOTTOM_CENTER;
            base_off = {0.f, -kInset};
            slide_dir = 1.f;
            break;
        case ToastTopRight:
            anchor_parent = ETCH_ANCHOR_TOP_RIGHT;
            anchor_elem = ETCH_ANCHOR_TOP_RIGHT;
            base_off = {-kInset, kInset};
            slide_dir = -1.f;
            break;
        case ToastTopLeft:
            anchor_parent = ETCH_ANCHOR_TOP_LEFT;
            anchor_elem = ETCH_ANCHOR_TOP_LEFT;
            base_off = {kInset, kInset};
            slide_dir = -1.f;
            break;
        case ToastTopCenter:
            anchor_parent = ETCH_ANCHOR_TOP_CENTER;
            anchor_elem = ETCH_ANCHOR_TOP_CENTER;
            base_off = {0.f, kInset};
            slide_dir = -1.f;
            break;
        default:
            break;
    }
    if (spec.stack_index > 0u) {
        base_off.y += float(spec.stack_index) * 74.f * (-slide_dir);
    }

    const bool dark = inlay_is_dark_theme(theme);
    EtchColor accent_col = theme.accent;
    switch (spec.variant) {
        case ToastSuccess:
            accent_col = etch_tone_colors(&theme, ETCH_TONE_SUCCESS).ink;
            break;
        case ToastWarning: accent_col = theme.warning; break;
        case ToastDanger:  accent_col = theme.danger; break;
        case ToastInfo:
        default:
            accent_col = theme.accent;
            break;
    }

    const bool anim = pres.opacity < 0.999f || pres.exiting;
    if (anim) {
        inlay_ui_push_motion(motion, pres.opacity, slide_dir);
    }

    const EtchStr title_str = inlay_ui_slice(s, spec.title);
    const EtchStr desc_str = spec.description.len ? inlay_ui_slice(s, spec.description)
                           : (title_str.length == 0u ? node.text : EtchStr{});

    auto card = etch_box_desc_default();
    card.axis = ETCH_AXIS_ROW;
    const float available = s->last_view_width_px > 0.f ? std::fmax(1.f, s->last_view_width_px - 2.f * kInset) : 420.f;
    card.width = etch_sizing_fit(std::fmin(280.f, available), std::fmin(420.f, available));
    card.height = etch_sizing_fit(0.f, 0.f);
    card.padding = etch_padding_xy(14.f, 12.f);
    card.gap = 12.f;
    card.align_y = ETCH_ALIGN_Y_CENTER;
    inlay_ui_apply_surface(card, theme, ETCH_MATERIAL_FLOATING);
    card.backdrop_blur = cold ? cold->backdrop_blur : 0.f;
    card.attach_to = ETCH_ATTACH_ROOT;
    card.anchor_parent = anchor_parent;
    card.anchor_element = anchor_elem;
    card.floating_offset = base_off;
    const int32_t lifted_toast_z = int32_t(inlay_ui_ext(s)->overlay_z_base) + 120;
    const int32_t toast_z = lifted_toast_z > 360 ? lifted_toast_z : 360;
    card.z_index = static_cast<int16_t>(toast_z > 30000 ? 30000 : toast_z);
    card.clamp_to_viewport = true;
    inlay_ui_populate_box_desc(s, st, theme, id, card, anim || use_layer);
    card.axis = ETCH_AXIS_ROW;
    if (pres.exiting) card.pointer_passthrough = true;
    else etch_register_overlay(id, card.z_index, false);

    etch_begin_box(&card);

    // Semantic vertical accent pill.
    auto bar = etch_box_desc_default();
    bar.width = etch_sizing_fixed(3.5f);
    bar.height = etch_sizing_fixed((title_str.length > 0u && desc_str.length > 0u) ? 32.f : 18.f);
    bar.radius = etch_corners_all(2.f);
    bar.background = accent_col;
    etch_box(&bar);

    // Message body stack.
    auto body = etch_box_desc_default();
    body.axis = ETCH_AXIS_COL;
    body.width = etch_sizing_grow(0.f, 0.f);
    body.height = etch_sizing_fit(0.f, 0.f);
    body.gap = 2.f;
    body.shrink_width = true;
    etch_begin_box(&body);

    if (title_str.length > 0u) {
        auto td = etch_text_desc_default();
        const auto label = etch_type_metrics(ETCH_TYPE_LABEL);
        td.font_id = label.face;
        td.font_size_px = label.size;
        td.line_height_px = label.line_height;
        td.color = resolve_ref(st.color, theme, theme.text_primary);
        td.wrap = true;
        etch_text(inlay_ui_frame_text(s, title_str), &td);
    }
    if (desc_str.length > 0u) {
        auto dd = etch_text_desc_default();
        const auto caption = etch_type_metrics(ETCH_TYPE_CAPTION);
        dd.font_id = caption.face;
        dd.font_size_px = caption.size;
        dd.line_height_px = caption.line_height;
        dd.color = title_str.length > 0u ? theme.text_secondary : resolve_ref(st.color, theme, theme.text_primary);
        dd.wrap = true;
        etch_text(inlay_ui_frame_text(s, desc_str), &dd);
    }
    {
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = true;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
    }
    etch_end_box();

    if (spec.action_label.len > 0u) {
        auto act_btn = etch_button_desc_default();
        act_btn.id = etch_id_index(id, 0x70A1u);
        act_btn.label = inlay_ui_frame_text(s, inlay_ui_slice(s, spec.action_label));
        act_btn.variant = ETCH_BUTTON_DEFAULT;
        const auto m = etch_control_metrics(ETCH_CONTROL_SMALL, etch_is_touch_density(s->etch));
        act_btn.height = etch_sizing_fixed(m.height);
        act_btn.padding = etch_padding_xy(m.inset_x, 0.f);
        act_btn.font_size_px = m.font;
        act_btn.disabled = pres.exiting;
        if (etch_button(&act_btn) && !pres.exiting) {
            queue_slice_event(s, events, spec.action_name, spec.action_handler, ETCH_STR_LIT("true"), true);
        }
    }

    const bool has_dismiss = has_event(spec.dismiss_action, spec.dismiss_handler);
    if (spec.dismissible || has_dismiss) {
        const uint32_t close_id = etch_id_index(id, 0x70A2u);
        auto cb = etch_box_desc_default();
        cb.id = close_id;
        const auto m = etch_control_metrics(ETCH_CONTROL_SMALL, etch_is_touch_density(s->etch));
        cb.width = cb.height = etch_sizing_fixed(m.height);
        cb.radius = etch_corners_all(theme.radius_small_px);
        cb.hover_background = dark
            ? etch_rgba8(255u, 255u, 255u, 16u)
            : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 12u);
        cb.focusable = !pres.exiting;
        cb.pointer_passthrough = pres.exiting;
        etch_begin_box(&cb);

        EtchA11yOverrideDesc ov = {};
        ov.element_id = close_id;
        ov.role = ETCH_A11Y_BUTTON;
        ov.label = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrCloseLabel, ETCH_STR_LIT("Dismiss")));
        ov.actions_mask = pres.exiting ? 0u : 3u;
        ov.has_role = true;
        ov.has_label = true;
        ov.has_actions_mask = true;
        etch_set_a11y_override(&ov);

        const EtchColor x_col = etch_color_lerp_oklab(theme.text_muted, theme.text_primary,
            etch_interaction_feedback(close_id, etch_spring_spec_snappy()).hover);
        const float mid = m.height * .5f;
        auto l1 = etch_line_draw_desc_default();
        l1.from = {mid - 4.f, mid - 4.f};
        l1.to = {mid + 4.f, mid + 4.f};
        l1.color = x_col;
        l1.thickness = 1.5f;
        etch_draw_line(&l1);

        auto l2 = etch_line_draw_desc_default();
        l2.from = {mid + 4.f, mid - 4.f};
        l2.to = {mid - 4.f, mid + 4.f};
        l2.color = x_col;
        l2.thickness = 1.5f;
        etch_draw_line(&l2);

        etch_end_box();

        if (!pres.exiting && etch_hovered(close_id)) etch_set_cursor(ETCH_CURSOR_HAND);
        if (!pres.exiting && is_activated(close_id)) {
            if (has_dismiss) {
                queue_slice_event(s, events, spec.dismiss_action, spec.dismiss_handler, ETCH_STR_LIT("false"), true);
            } else if (has_event(st.action, st.handler)) {
                queue_slice_event(s, events, st.action, st.handler, ETCH_STR_LIT("false"), true);
            }
        }
    }

    etch_end_box();

    if (anim) etch_pop_layer();
}

bool inlay_ui_parse_dock_space_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.dock_space_specs, s->tree.dock_space_spec_count,
                                             s->tree.dock_space_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    DockSpaceSpec spec = {};
    spec.tab_bar_height = 30.f;
    spec.divider_size = 4.f;
    spec.default_split_ratio = 0.5f;
    spec.on_active_handler = INLAY_UI_NONE;
    spec.on_layout_handler = INLAY_UI_NONE;
    spec.on_tear_off_handler = INLAY_UI_NONE;
    if (has_props) {
        inlay_ui_opt_number_prop(s, props, "tabBarHeight", &spec.tab_bar_height, false, 18.0, 72.0);
        inlay_ui_opt_number_prop(s, props, "dividerSize", &spec.divider_size, false, 1.0, 24.0);
        inlay_ui_opt_number_prop(s, props, "defaultSplitRatio", &spec.default_split_ratio, false, 0.1, 0.9);
        peek_str_prop(s, props, "defaultSplit", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "horizontal") || inlay_ui_str_eq(ch, n, "row")) {
                spec.has_default_split = true; spec.default_split_vertical = false; return true;
            }
            if (inlay_ui_str_eq(ch, n, "vertical") || inlay_ui_str_eq(ch, n, "col")) {
                spec.has_default_split = true; spec.default_split_vertical = true; return true;
            }
            return false;
        });
        spec.layout_json = inlay_ui_string_slice_prop(s, props, "layoutJson");
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onActiveChange", &spec.on_active_action, &spec.on_active_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onLayoutChange", &spec.on_layout_action, &spec.on_layout_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onTearOff", &spec.on_tear_off_action, &spec.on_tear_off_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.dock_space_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_dock_pane_widget(InlaySurface* s, JSValueConst props, bool has_props, InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.dock_pane_specs, s->tree.dock_pane_spec_count,
                                             s->tree.dock_pane_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    DockPaneSpec spec = {};
    spec.closable = true;
    spec.icon_id = uint16_t(ETCH_INVALID_ICON);
    spec.on_close_handler = INLAY_UI_NONE;
    spec.on_rclick_handler = INLAY_UI_NONE;
    if (has_props) {
        const JSValue pv = JS_GetPropertyStr(s->js, props, "paneId");
        if (JS_IsNumber(pv)) {
            uint32_t pid_u = 0u;
            if (JS_ToUint32(s->js, &pid_u, pv) == 0 && pid_u != 0u) spec.pane_id = pid_u;
        } else if (JS_IsString(pv)) {
            size_t plen = 0u;
            const char* pstr = JS_ToCStringLen(s->js, &plen, pv);
            if (pstr && plen > 0u) {
                uint32_t h = 2166136261u;
                for (size_t bi = 0u; bi < plen; ++bi) {
                    h ^= static_cast<uint8_t>(pstr[bi]);
                    h *= 16777619u;
                }
                spec.pane_id = h ? h : 1u;
            }
            if (pstr) JS_FreeCString(s->js, pstr);
        }
        JS_FreeValue(s->js, pv);
        if (JS_HasException(s->js)) return false;
        spec.title = inlay_ui_string_slice_prop(s, props, "title");
        if (!spec.title.len && !JS_HasException(s->js)) spec.title = inlay_ui_string_slice_prop(s, props, "label");
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_bool_prop(s, props, "closable", &spec.closable);
        spec.pinned = inlay_ui_bool_prop(s, props, "pinned");
        spec.dirty = inlay_ui_bool_prop(s, props, "dirty");
        spec.split_second = inlay_ui_bool_prop(s, props, "splitSecond");
        parse_color_prop(s, props, "badgeColor", &spec.badge_color);
        uint32_t ic = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "iconId", ETCH_MAX_VECTOR_ICONS - 1u, &ic)) {
            spec.icon_id = static_cast<uint16_t>(ic);
            spec.has_icon = true;
        }
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onClose", &spec.on_close_action, &spec.on_close_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onRightClick", &spec.on_rclick_action, &spec.on_rclick_handler);
        if (JS_HasException(s->js)) return false;
    }
    if (spec.pane_id == 0u) spec.pane_id = node.id ? node.id : (idx + 1u);
    s->tree.dock_pane_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_sheet_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.sheet_specs, s->tree.sheet_spec_count,
                                             s->tree.sheet_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    SheetSpec spec = {};
    spec.open = false;
    spec.dismiss_on_backdrop = true;
    spec.dismiss_on_escape = true;
    spec.show_handle = true;
    spec.edge = uint8_t(ETCH_SHEET_RIGHT);
    spec.extent_px = 360.f;
    spec.on_close_handler = INLAY_UI_NONE;
    spec.on_snap_handler = INLAY_UI_NONE;
    if (has_props) {
        inlay_ui_opt_bool_prop(s, props, "open", &spec.open);
        inlay_ui_opt_bool_prop(s, props, "dismissOnBackdrop", &spec.dismiss_on_backdrop);
        inlay_ui_opt_bool_prop(s, props, "dismissOnEscape", &spec.dismiss_on_escape);
        inlay_ui_opt_bool_prop(s, props, "showHandle", &spec.show_handle);
        if (!inlay_ui_opt_number_prop(s, props, "extent", &spec.extent_px, false, 80.0, 2048.0)) {
            if ((st.flags2 & Nf2WExplicit) != 0u && st.w_kind == uint8_t(ETCH_SIZING_FIXED) && st.w_val >= 80.f) {
                spec.extent_px = st.w_val;
            }
        }
        peek_str_prop(s, props, "edge", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "bottom")) { spec.edge = uint8_t(ETCH_SHEET_BOTTOM); return true; }
            if (inlay_ui_str_eq(ch, n, "left")) { spec.edge = uint8_t(ETCH_SHEET_LEFT); return true; }
            if (inlay_ui_str_eq(ch, n, "right")) { spec.edge = uint8_t(ETCH_SHEET_RIGHT); return true; }
            return false;
        });
        if (spec.edge == uint8_t(ETCH_SHEET_BOTTOM) &&
            (st.flags2 & Nf2HExplicit) != 0u && st.h_kind == uint8_t(ETCH_SIZING_FIXED) && st.h_val >= 80.f) {
            float dummy = 0.f;
            if (!inlay_ui_opt_number_prop(s, props, "extent", &dummy, false, 80.0, 2048.0)) {
                spec.extent_px = st.h_val;
            }
        }
        const JSValue sp_v = JS_GetPropertyStr(s->js, props, "snapPoints");
        if (JS_IsArray(sp_v)) {
            uint32_t slen = 0u;
            if (read_array_length(s, sp_v, &slen)) {
                if (slen > 8u) slen = 8u;
                float raw[8] = {};
                uint32_t raw_cnt = 0u;
                bool has_px = false;
                float max_px = spec.extent_px;
                for (uint32_t i = 0u; i < slen; ++i) {
                    const JSValue iv = JS_GetPropertyUint32(s->js, sp_v, i);
                    double fv = 0.0;
                    if (JS_ToFloat64(s->js, &fv, iv) == 0 && std::isfinite(fv) && fv >= 0.0 && fv <= 8192.0) {
                        const float v = static_cast<float>(fv);
                        raw[raw_cnt++] = v;
                        if (v > 1.0f) {
                            has_px = true;
                            if (v > max_px) max_px = v;
                        }
                    }
                    JS_FreeValue(s->js, iv);
                }
                if (raw_cnt > 0u) {
                    if (has_px && max_px > 1.0f) {
                        spec.extent_px = max_px;
                        for (uint32_t i = 0u; i < raw_cnt; ++i) {
                            raw[i] = std::fmin(1.0f, std::fmax(0.0f, raw[i] / max_px));
                        }
                    } else {
                        for (uint32_t i = 0u; i < raw_cnt; ++i) {
                            raw[i] = std::fmin(1.0f, std::fmax(0.0f, raw[i]));
                        }
                    }
                    for (uint32_t i = 1u; i < raw_cnt; ++i) {
                        const float key = raw[i];
                        uint32_t j = i;
                        while (j > 0u && raw[j - 1u] > key) {
                            raw[j] = raw[j - 1u];
                            --j;
                        }
                        raw[j] = key;
                    }
                    for (uint32_t i = 0u; i < raw_cnt; ++i) {
                        if (spec.snap_count == 0u || raw[i] > spec.snap_points[spec.snap_count - 1u] + 1e-4f) {
                            spec.snap_points[spec.snap_count++] = raw[i];
                        }
                    }
                }
            }
        }
        JS_FreeValue(s->js, sp_v);
        float si_f = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "snapIndex", &si_f, false, 0.0, 7.0)) {
            spec.snap_index = static_cast<uint32_t>(si_f);
            spec.has_snap_index = true;
        }
        if (inlay_ui_opt_number_prop(s, props, "cornerRadius", &spec.corner_radius_px, false, 0.0, 64.0)) {
            spec.has_corner_radius = true;
        }
        inlay_ui_opt_number_prop(s, props, "inset", &spec.inset_px, false, 0.0, 128.0);
        inlay_ui_opt_number_prop(s, props, "topInset", &spec.top_inset_px, false, 0.0, 256.0);
        if (inlay_ui_opt_number_prop(s, props, "backdropBlur", &spec.backdrop_blur, false, 0.0, 64.0)) {
            spec.has_backdrop_blur = true;
        }
        float zf = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "zIndex", &zf, true, -1000.0, 32000.0)) {
            spec.z_index = static_cast<int16_t>(zf);
            spec.has_z_index = true;
        }
        parse_color_prop(s, props, "backdropColor", &spec.backdrop_color);
        inlay_ui_parse_event_prop(s, props, "onClose", &spec.on_close_action, &spec.on_close_handler);
        inlay_ui_parse_event_prop(s, props, "onSnapChange", &spec.on_snap_action, &spec.on_snap_handler);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.sheet_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_hover_card_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.hover_card_specs, s->tree.hover_card_spec_count,
                                             s->tree.hover_card_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;
    HoverCardSpec spec = {};
    spec.open_delay_ms = 260.f;
    spec.close_delay_ms = 180.f;
    spec.width_px = 280.f;
    if (has_props) {
        inlay_ui_opt_number_prop(s, props, "openDelayMs", &spec.open_delay_ms, false, 0.0, 5000.0);
        inlay_ui_opt_number_prop(s, props, "closeDelayMs", &spec.close_delay_ms, false, 0.0, 5000.0);
        inlay_ui_opt_number_prop(s, props, "cardWidth", &spec.width_px, false, 80.0, 1024.0);
        if (JS_HasException(s->js)) return false;
    }
    s->tree.hover_card_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_dock_space_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                            uint32_t id, const EtchTheme& theme, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.dock_space_spec_count) return;
    const DockSpaceSpec& spec = s->tree.dock_space_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    uint32_t total_panes = 0u;
    bool any_split_second = false;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        if (s->tree.nodes[at].kind != INLAY_UI_DOCK_PANE) continue;
        const uint32_t px = s->tree.styles[at].ext_idx;
        if (px == INLAY_UI_NONE || px >= s->tree.dock_pane_spec_count) continue;
        ++total_panes;
        if (s->tree.dock_pane_specs[px].split_second) any_split_second = true;
    }
    uint32_t stack_panes[32] = {};
    uint32_t* pane_nodes = stack_panes;
    uint32_t pane_cap = 32u;
    if (total_panes > 32u) {
        if (auto* dyn = static_cast<uint32_t*>(
                etch_frame_arena_alloc(s->etch, size_t(total_panes) * sizeof(uint32_t), alignof(uint32_t)))) {
            pane_nodes = dyn;
            pane_cap = total_panes;
        }
    }
    uint32_t pane_count = 0u;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE && pane_count < pane_cap; at = s->tree.nodes[at].next_sibling) {
        if (s->tree.nodes[at].kind != INLAY_UI_DOCK_PANE) continue;
        const uint32_t px = s->tree.styles[at].ext_idx;
        if (px == INLAY_UI_NONE || px >= s->tree.dock_pane_spec_count) continue;
        pane_nodes[pane_count++] = at;
    }

    uint32_t sync_idx = INLAY_UI_NONE;
    for (uint32_t i = 0u; i < s->dock_sync_cache_count; ++i) {
        if (s->dock_sync_cache[i].element_id == id) {
            s->dock_sync_cache[i].last_used_frame = s->frame_counter;
            sync_idx = i;
            break;
        }
    }
    if (sync_idx == INLAY_UI_NONE) {
        if (s->dock_sync_cache_count < 32u &&
            inlay_grow_pod(s->dock_sync_cache, s->dock_sync_cache_cap, s->dock_sync_cache_count + 1u, 8u, 32u)) {
            sync_idx = s->dock_sync_cache_count++;
            s->dock_sync_cache[sync_idx] = {};
            s->dock_sync_cache[sync_idx].element_id = id;
            s->dock_sync_cache[sync_idx].last_used_frame = s->frame_counter;
        } else if (s->dock_sync_cache && s->dock_sync_cache_count > 0u) {
            uint32_t victim = 0u;
            for (uint32_t i = 1u; i < s->dock_sync_cache_count; ++i) {
                if (s->dock_sync_cache[i].last_used_frame < s->dock_sync_cache[victim].last_used_frame) {
                    victim = i;
                }
            }
            SDL_free(s->dock_sync_cache[victim].known_panes);
            s->dock_sync_cache[victim] = {};
            s->dock_sync_cache[victim].element_id = id;
            s->dock_sync_cache[victim].last_used_frame = s->frame_counter;
            sync_idx = victim;
        }
    }
    auto set_sync_known_panes = [&](DockSyncEntry* target) noexcept {
        if (!target) return;
        if (pane_count == 0u) {
            target->known_pane_count = 0u;
            return;
        }
        if (!inlay_grow_pod(target->known_panes, target->known_pane_cap, pane_count, 8u, 4096u)) {
            target->known_pane_count = 0u;
            return;
        }
        for (uint32_t i = 0u; i < pane_count; ++i) {
            target->known_panes[i] = s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx].pane_id;
        }
        target->known_pane_count = pane_count;
    };
    const auto get_sync = [&]() noexcept -> DockSyncEntry* {
        if (sync_idx < s->dock_sync_cache_count && s->dock_sync_cache[sync_idx].element_id == id) {
            return &s->dock_sync_cache[sync_idx];
        }
        for (uint32_t i = 0u; i < s->dock_sync_cache_count; ++i) {
            if (s->dock_sync_cache[i].element_id == id) {
                sync_idx = i;
                return &s->dock_sync_cache[i];
            }
        }
        return nullptr;
    };
    DockSyncEntry* sync = get_sync();
    if (sync) sync->last_used_frame = s->frame_counter;

    auto make_pane_desc = [&](const DockPaneSpec& ps) -> EtchDockPaneDesc {
        auto pd = etch_dock_pane_desc_default();
        pd.id = ps.pane_id;
        pd.title = inlay_ui_frame_text(s, inlay_ui_slice(s, ps.title));
        if (ps.has_icon) pd.icon_id = ps.icon_id;
        pd.closable = ps.closable;
        pd.pinned = ps.pinned;
        pd.dirty = ps.dirty;
        if (ps.badge_color.set) pd.badge_color = inlay_ui_resolve_color(ps.badge_color, theme, EtchColor{});
        return pd;
    };

    const EtchStr lay_json = inlay_ui_slice(s, spec.layout_json);
    const uint64_t lay_hash = lay_json.length > 0u ? inlay_fnv1a_64(lay_json.chars, lay_json.length) : 0u;

    if (!etch_dock_space_initialized(id) || (sync && !sync->initialized)) {
        const uint32_t root = etch_dock_reset_root(id);
        uint32_t leaf1 = root, leaf2 = root;
        if (spec.has_default_split && any_split_second) {
            etch_dock_split_node(id, root, spec.default_split_vertical ? ETCH_AXIS_COL : ETCH_AXIS_ROW,
                                 spec.default_split_ratio, &leaf1, &leaf2, etch_id_index(id, 0xD0C1u), 120.f, 120.f);
        }
        for (uint32_t i = 0u; i < pane_count; ++i) {
            const auto& ps = s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx];
            const EtchDockPaneDesc pd = make_pane_desc(ps);
            etch_dock_add_pane(id, (ps.split_second ? leaf2 : leaf1), &pd);
        }
        if (lay_json.length > 0u) {
            (void)etch_dock_load_layout_json(id, lay_json);
            if (sync) sync->applied_layout_hash = lay_hash;
        }
        if (sync) {
            sync->initialized = true;
            set_sync_known_panes(sync);
        }
    } else if (sync) {
        // Apply explicit layoutJson prop only when it changes.
        if (lay_hash != 0u && lay_hash != sync->applied_layout_hash) {
            (void)etch_dock_load_layout_json(id, lay_json);
            sync->applied_layout_hash = lay_hash;
        }
        // Incremental reconciliation: preserve user split trees when panes are added or removed.
        for (uint32_t k = 0u; k < sync->known_pane_count; ++k) {
            const uint32_t old_pid = sync->known_panes[k];
            bool still_present = false;
            for (uint32_t i = 0u; i < pane_count; ++i) {
                if (s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx].pane_id == old_pid) {
                    still_present = true;
                    break;
                }
            }
            if (!still_present) {
                etch_dock_set_pane_open(id, old_pid, false);
            }
        }
        uint32_t target_leaf = etch_dock_focused_leaf(id);
        if (target_leaf == 0u) {
            for (uint32_t k = 0u; k < sync->known_pane_count; ++k) {
                const uint32_t lf = etch_dock_find_pane_leaf(id, sync->known_panes[k]);
                if (lf != 0u) { target_leaf = lf; break; }
            }
        }
        for (uint32_t i = 0u; i < pane_count; ++i) {
            const auto& ps = s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx];
            bool was_known = false;
            for (uint32_t k = 0u; k < sync->known_pane_count; ++k) {
                if (sync->known_panes[k] == ps.pane_id) { was_known = true; break; }
            }
            if (!was_known) {
                const uint32_t existing_leaf = etch_dock_find_pane_leaf(id, ps.pane_id);
                if (existing_leaf != 0u) {
                    etch_dock_set_pane_open(id, ps.pane_id, true);
                } else {
                    if (target_leaf == 0u) target_leaf = etch_dock_reset_root(id);
                    const EtchDockPaneDesc pd = make_pane_desc(ps);
                    etch_dock_add_pane(id, target_leaf, &pd);
                }
            }
        }
        set_sync_known_panes(sync);
    }

    for (uint32_t i = 0u; i < pane_count; ++i) {
        const auto& ps = s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx];
        etch_dock_set_pane_pinned(id, ps.pane_id, ps.pinned);
        etch_dock_set_pane_dirty(id, ps.pane_id, ps.dirty);
        if (ps.badge_color.set) {
            etch_dock_set_pane_badge(id, ps.pane_id, inlay_ui_resolve_color(ps.badge_color, theme, EtchColor{}));
        }
    }

    auto dd = etch_dock_space_desc_default();
    dd.id = id;
    dd.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
    dd.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(0.f, 0.f));
    dd.tab_bar_height_px = spec.tab_bar_height;
    dd.divider_size_px = spec.divider_size;
    if (st.bg.set) dd.background = inlay_ui_resolve_color(st.bg, theme, dd.background);
    etch_begin_dock_space(&dd);
    while (const uint32_t active_pid = etch_next_dock_pane()) {
        for (uint32_t i = 0u; i < pane_count; ++i) {
            const uint32_t pni = pane_nodes[i];
            const auto& ps = s->tree.dock_pane_specs[s->tree.styles[pni].ext_idx];
            if (ps.pane_id != active_pid) continue;
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = true;
            for (uint32_t ch = s->tree.nodes[pni].first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                inlay_ui_draw_node(s, ch, id, theme, events);
            }
            s->draw_parent_col = prev_col;
            break;
        }
    }
    etch_end_dock_space();
    sync = get_sync();

    if (events) {
        for (uint32_t i = 0u; i < pane_count; ++i) {
            const auto& ps = s->tree.dock_pane_specs[s->tree.styles[pane_nodes[i]].ext_idx];
            if (ps.closable && !etch_dock_is_pane_open(id, ps.pane_id) &&
                has_event(ps.on_close_action, ps.on_close_handler)) {
                char buf[48];
                const int n = std::snprintf(buf, sizeof(buf), "{\"paneId\":%u}", ps.pane_id);
                if (n > 0) queue_slice_event(s, events, ps.on_close_action, ps.on_close_handler,
                                             inlay_ui_frame_text(s, {buf, uint32_t(n), false}), true);
                etch_dock_set_pane_open(id, ps.pane_id, true);
            }
            if (etch_dock_pane_right_clicked(id, ps.pane_id) &&
                has_event(ps.on_rclick_action, ps.on_rclick_handler)) {
                char buf[48];
                const int n = std::snprintf(buf, sizeof(buf), "{\"paneId\":%u}", ps.pane_id);
                if (n > 0) queue_slice_event(s, events, ps.on_rclick_action, ps.on_rclick_handler,
                                             inlay_ui_frame_text(s, {buf, uint32_t(n), false}), true);
            }
        }
        const uint32_t focused_leaf = etch_dock_focused_leaf(id);
        const uint32_t active_pid = etch_dock_active_pane(id, focused_leaf);
        if (sync && active_pid != 0u && active_pid != sync->last_active_pane) {
            const bool had_prev = sync->last_active_pane != 0u;
            sync->last_active_pane = active_pid;
            if (had_prev && has_event(spec.on_active_action, spec.on_active_handler)) {
                char buf[64];
                const int n = std::snprintf(buf, sizeof(buf), "{\"paneId\":%u,\"leaf\":%u}", active_pid, focused_leaf);
                if (n > 0) queue_slice_event(s, events, spec.on_active_action, spec.on_active_handler,
                                             inlay_ui_frame_text(s, {buf, uint32_t(n), false}));
            }
        }
        if (has_event(spec.on_tear_off_action, spec.on_tear_off_handler)) {
            EtchDockTearOffEvent tear = {};
            while (etch_dock_poll_tear_off(&tear)) {
                if (tear.dock_id != id) continue;
                const uint32_t cap = frame_json_cap(tear.title.length, 112u);
                auto jb = frame_json_begin(s->etch, cap);
                char head[96];
                const int hn = std::snprintf(head, sizeof(head),
                    "{\"paneId\":%u,\"x\":%.2f,\"y\":%.2f,\"title\":",
                    tear.pane_id, double(tear.screen_pos.x), double(tear.screen_pos.y));
                if (hn > 0) frame_json_raw(jb, head, uint32_t(hn));
                frame_json_quoted(jb, tear.title);
                frame_json_lit(jb, "}");
                const EtchStr payload = frame_json_finish(jb);
                if (payload.length > 0u) {
                    queue_slice_event(s, events, spec.on_tear_off_action, spec.on_tear_off_handler, payload);
                }
            }
        }
        if (sync && has_event(spec.on_layout_action, spec.on_layout_handler)) {
            char stack_lbuf[4096];
            const char* lptr = stack_lbuf;
            uint32_t llen = etch_dock_save_layout_json(id, stack_lbuf, sizeof(stack_lbuf));
            char* heap_lbuf = nullptr;
            if (llen >= sizeof(stack_lbuf)) {
                char* dyn = static_cast<char*>(etch_frame_arena_alloc(s->etch, size_t(llen) + 1u, 1u));
                if (!dyn) {
                    heap_lbuf = static_cast<char*>(SDL_malloc(size_t(llen) + 1u));
                    dyn = heap_lbuf;
                }
                if (dyn) {
                    const uint32_t got = etch_dock_save_layout_json(id, dyn, llen + 1u);
                    if (got > 0u && got <= llen) {
                        lptr = dyn;
                        llen = got;
                    } else {
                        llen = 0u;
                    }
                } else {
                    llen = 0u;
                }
            }
            if (llen > 0u) {
                const uint64_t lh = inlay_fnv1a_64(lptr, llen);
                if (lh != sync->last_layout_hash) {
                    const bool had_prev = sync->last_layout_hash != 0u;
                    sync->last_layout_hash = lh;
                    if (had_prev) {
                        const uint32_t cap = frame_json_cap(llen, 16u);
                        auto jb = frame_json_begin(s->etch, cap);
                        frame_json_quoted(jb, {lptr, llen, false});
                        const EtchStr payload = frame_json_finish(jb);
                        if (payload.length > 0u) {
                            queue_slice_event(s, events, spec.on_layout_action, spec.on_layout_handler, payload);
                        }
                    }
                }
            }
            SDL_free(heap_lbuf);
        }
    }
}

void inlay_ui_draw_sheet_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                       uint32_t id, const EtchTheme& theme, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.sheet_spec_count) return;
    const SheetSpec& spec = s->tree.sheet_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    SheetStateSlot* slot = find_or_add_sheet_state(s, id);
    uint32_t slot_idx = slot ? static_cast<uint32_t>(slot - s->sheet_states) : INLAY_UI_NONE;
    const auto get_sheet_slot = [&]() noexcept -> SheetStateSlot* {
        if (slot_idx < s->sheet_state_count && s->sheet_states[slot_idx].element_id == id) {
            return &s->sheet_states[slot_idx];
        }
        for (uint32_t i = 0u; i < s->sheet_state_count; ++i) {
            if (s->sheet_states[i].element_id == id) {
                slot_idx = i;
                return &s->sheet_states[i];
            }
        }
        return nullptr;
    };
    uint32_t prev_snap = 0u;
    uint32_t snap_idx = 0u;
    if (slot) {
        if (!slot->initialized) {
            slot->snap_index = spec.has_snap_index
                ? spec.snap_index
                : (spec.snap_count > 0u ? (spec.snap_count - 1u) : 0u);
            slot->last_prop_snap = slot->snap_index;
            slot->has_prop_snap = spec.has_snap_index;
            slot->initialized = true;
        } else if (spec.has_snap_index && (!slot->has_prop_snap || slot->last_prop_snap != spec.snap_index)) {
            slot->snap_index = spec.snap_index;
            slot->last_prop_snap = spec.snap_index;
            slot->has_prop_snap = true;
        }
        if (spec.snap_count > 0u && slot->snap_index >= spec.snap_count) {
            slot->snap_index = spec.snap_count - 1u;
        }
        prev_snap = slot->snap_index;
        snap_idx = slot->snap_index;
    }
    const bool sheet_open = (st.flags2 & Nf2HasOpen) ? ((st.flags & NfOpen) != 0u) : spec.open;
    bool open_val = sheet_open;
    auto sd = etch_sheet_desc_default();
    sd.id = id;
    sd.open = &open_val;
    sd.edge = static_cast<EtchSheetEdge>(spec.edge);
    sd.extent_px = spec.extent_px;
    if (spec.snap_count > 0u) {
        sd.snap_count = spec.snap_count;
        for (uint32_t i = 0u; i < spec.snap_count; ++i) sd.snap_points[i] = spec.snap_points[i];
        if (slot) sd.snap_index = &snap_idx;
    }
    sd.dismiss_on_backdrop = spec.dismiss_on_backdrop;
    // The host arbitrates Escape after drawing all sheet children and siblings.
    sd.dismiss_on_escape = false;
    sd.show_handle = spec.show_handle;
    if (st.bg.set) sd.background = inlay_ui_resolve_color(st.bg, theme, sd.background);
    if (st.border_color.set) sd.border_color = inlay_ui_resolve_color(st.border_color, theme, sd.border_color);
    if (st.flags & NfHasBorderWidth) sd.border_width = st.border_width;
    if (spec.has_corner_radius) sd.corner_radius_px = spec.corner_radius_px;
    else if (st.flags & NfRadiusSet) sd.corner_radius_px = inlay_ui_resolve_corners(st, cold, theme, theme.radius_panel_px).tl;
    if (spec.inset_px > 0.f) sd.inset_px = spec.inset_px;
    if (spec.top_inset_px > 0.f) sd.top_inset_px = spec.top_inset_px;
    if (spec.has_backdrop_blur) sd.backdrop_blur = spec.backdrop_blur;
    else if (cold && cold->backdrop_blur > 0.f) sd.backdrop_blur = cold->backdrop_blur;
    if (spec.has_z_index) sd.z_index = spec.z_index;
    else sd.z_index = inlay_ui_floating_z(s, sd.z_index, 10, cold);
    if (spec.backdrop_color.set) sd.backdrop_color = inlay_ui_resolve_color(spec.backdrop_color, theme, sd.backdrop_color);
    if (open_val && spec.dismiss_on_escape && etch_back_button_pressed(s->etch)) {
        inlay_ui_set_overlay_back(events, inlay_ui_slice(s, spec.on_close_action),
                                  spec.on_close_handler, sd.z_index);
    }
    if (etch_begin_sheet(&sd)) {
        inlay_ui_stamp_drawn(s, index, id);
        auto body = etch_box_desc_default();
        body.id = etch_id_index(id, 0x54C0u);
        body.axis = ETCH_AXIS_COL;
        body.width = etch_sizing_grow(0.f, 0.f);
        body.height = etch_sizing_grow(0.f, 0.f);
        body.shrink_width = true;
        body.shrink_height = true;
        const float active_frac = (spec.snap_count > 0u && snap_idx < spec.snap_count)
            ? spec.snap_points[snap_idx]
            : 1.0f;
        const float handle_w = spec.show_handle ? 24.f : 0.f;
        if (sd.edge == ETCH_SHEET_RIGHT && active_frac < 0.999f) {
            body.width = etch_sizing_fixed(std::fmax(64.f, spec.extent_px * active_frac - handle_w));
        } else if (sd.edge == ETCH_SHEET_LEFT && active_frac < 0.999f) {
            body.width = etch_sizing_fixed(std::fmax(64.f, spec.extent_px * active_frac - handle_w));
            body.margin.left = std::fmax(0.f, spec.extent_px * (1.f - active_frac));
        }
        if (st.flags & NfHasPadding) body.padding = st.padding;
        if (cold) inlay_ui_apply_mobile_insets(s, cold->cflags3, body.padding, body.margin);
        if (st.flags & NfHasGap) body.gap = st.gap;
        const uint8_t sheet_parent_consumed = inlay_ui_ext(s)->child_consumed_mask;
        inlay_ui_ext(s)->child_consumed_mask = 0u;
        etch_begin_box(&body);
        if (sheet_open) etch_begin_focus_scope(etch_id_index(id, 0xF0C3u), true);
        const int16_t prev_overlay_z = inlay_ui_ext(s)->overlay_z_base;
        inlay_ui_ext(s)->overlay_z_base = inlay_ui_next_overlay_base(prev_overlay_z, sd.z_index);
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = true;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        inlay_ui_ext(s)->overlay_z_base = prev_overlay_z;
        if (sheet_open) etch_end_focus_scope();
        etch_end_box();
        const uint8_t sheet_desc_consumed = inlay_ui_ext(s)->child_consumed_mask;
        inlay_ui_ext(s)->child_consumed_mask = static_cast<uint8_t>(sheet_parent_consumed | sheet_desc_consumed);
        if (open_val && sheet_open && !(sheet_desc_consumed & ConsumeEscape) && etch_key_pressed(SDLK_ESCAPE, false) &&
            etch_overlay_accepts_keyboard(id)) {
            if (!events->escape_sheet || sd.z_index >= events->escape_sheet_z) {
                events->escape_sheet = &spec;
                events->escape_sheet_z = sd.z_index;
            }
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeEscape;
        }
        etch_end_sheet();
    }
    slot = get_sheet_slot();
    if (slot && spec.snap_count > 0u) {
        slot->snap_index = snap_idx;
        if (snap_idx != prev_snap) {
            slot->last_prop_snap = snap_idx;
            if (has_event(spec.on_snap_action, spec.on_snap_handler)) {
                auto jb = frame_json_begin(s->etch, 16u);
                frame_json_u32(jb, snap_idx);
                queue_slice_event(s, events, spec.on_snap_action, spec.on_snap_handler, frame_json_finish(jb), false);
            }
        }
    }
    if (sheet_open && !open_val) {
        inlay_ui_ext(s)->child_consumed_mask |= (ConsumeEscape | ConsumeClick);
        if (has_event(spec.on_close_action, spec.on_close_handler)) {
            queue_slice_event(s, events, spec.on_close_action, spec.on_close_handler, ETCH_STR_LIT("false"), true);
        }
    } else if (sheet_open && open_val) {
        etch_register_overlay(id, sd.z_index, true);
    }
}

void inlay_ui_draw_hover_card_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                            uint32_t id, const EtchTheme& theme, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.hover_card_spec_count) return;
    const HoverCardSpec& spec = s->tree.hover_card_specs[st.ext_idx];
    const uint32_t trigger_node = node.first_child;
    if (trigger_node == INLAY_UI_NONE) return;

    const uint32_t trig_id = etch_id_index(id, 0x4C01u);
    const uint32_t card_id = etch_id_index(id, 0x4C02u);

    auto trig = etch_box_desc_default();
    trig.id = trig_id;
    trig.width = etch_sizing_fit(0.f, 0.f);
    trig.height = etch_sizing_fit(0.f, 0.f);
    etch_begin_box(&trig);
    inlay_ui_draw_node(s, trigger_node, id, theme, events);
    etch_end_box();

    const uint32_t hslot_idx = inlay_ui_lru_acquire_slot(
        s->hover_card_states, s->hover_card_state_count, s->hover_card_state_cap,
        8u, 64u, s->desc.max_nodes, id, s->frame_counter);
    HoverCardStateSlot* hslot = (hslot_idx != INLAY_UI_NONE) ? &s->hover_card_states[hslot_idx] : nullptr;
    bool open = false;
    if (hslot) {
        const bool hov = etch_hovered(trig_id) || (hslot->open && etch_hovered(card_id));
        const double now = inlay_ui_now_ms(s);
        if (hov) {
            hslot->hover_leave_ms = 0.0;
            if (!hslot->open) {
                if (hslot->hover_enter_ms <= 0.0) hslot->hover_enter_ms = now;
                if ((now - hslot->hover_enter_ms) >= double(spec.open_delay_ms)) {
                    hslot->open = true;
                } else {
                    inlay_ui_wake_at(s, hslot->hover_enter_ms + spec.open_delay_ms);
                }
            }
        } else {
            hslot->hover_enter_ms = 0.0;
            if (hslot->open) {
                if (hslot->hover_leave_ms <= 0.0) hslot->hover_leave_ms = now;
                if ((now - hslot->hover_leave_ms) >= double(spec.close_delay_ms)) {
                    hslot->open = false;
                } else {
                    inlay_ui_wake_at(s, hslot->hover_leave_ms + spec.close_delay_ms);
                }
            }
        }
        open = hslot->open;
    }

    const uint32_t content_first = s->tree.nodes[trigger_node].next_sibling;
    if (content_first == INLAY_UI_NONE) return;
    const auto motion = inlay_ui_motion(inlay_ui_get_cold(s, st), ETCH_MOTION_OVERLAY);
    const EtchPresenceResult pres = etch_presence(etch_id_index(id, 0x4C03u), open, motion.spring);
    if (!pres.visible) return;

    const bool anim = pres.opacity < 0.999f || pres.exiting;
    if (anim) inlay_ui_push_motion(motion, pres.opacity);
    auto card = etch_box_desc_default();
    card.id = card_id;
    card.axis = ETCH_AXIS_COL;
    card.width = etch_sizing_fixed(spec.width_px);
    card.height = etch_sizing_fit(0.f, 0.f);
    card.padding = etch_padding_all(12.f);
    card.gap = 6.f;
    inlay_ui_apply_surface(card, theme, ETCH_MATERIAL_FLOATING);
    card.background = resolve_ref(st.bg, theme, card.background);
    card.border_color = resolve_ref(st.border_color, theme, card.border_color);
    card.attach_to = ETCH_ATTACH_ELEMENT;
    card.attach_element_id = trig_id;
    card.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
    card.anchor_element = ETCH_ANCHOR_TOP_LEFT;
    card.floating_offset = {0.f, 6.f};
    card.z_index = inlay_ui_floating_z(s, 110, 20, inlay_ui_get_cold(s, st));
    card.clamp_to_viewport = true;
    card.flip_on_overflow = true;
    etch_begin_box(&card);
    const bool prev_col = s->draw_parent_col;
    s->draw_parent_col = true;
    for (uint32_t at = content_first; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        inlay_ui_draw_node(s, at, id, theme, events);
    }
    s->draw_parent_col = prev_col;
    etch_end_box();
    if (anim) etch_pop_layer();
}

bool inlay_ui_parse_portal_widget(InlaySurface* s, JSValueConst props, bool has_props,
                         InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.portal_specs, s->tree.portal_spec_count,
                                             s->tree.portal_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    PortalWidgetSpec spec = {};
    spec.zoom = 1.f;
    spec.find_forward = true;
    spec.on_state_handler = INLAY_UI_NONE;
    spec.on_msg_handler = INLAY_UI_NONE;
    spec.on_nav_handler = INLAY_UI_NONE;

    if (has_props) {
        node.text = inlay_ui_string_prop(s, props, "name");
        if (!node.text.length && !JS_HasException(s->js)) node.text = inlay_ui_string_prop(s, props, "portal");
        if (!node.text.length && !JS_HasException(s->js)) node.text = inlay_ui_string_prop(s, props, "text");
        if (JS_HasException(s->js)) return false;

        spec.url = inlay_ui_string_slice_prop(s, props, "url");
        if (JS_HasException(s->js)) return false;
        spec.html = inlay_ui_string_slice_prop(s, props, "html");
        if (JS_HasException(s->js)) return false;
        if (inlay_ui_opt_number_prop(s, props, "zoom", &spec.zoom, false, 0.25, 5.0)) spec.has_zoom = true;
        if (JS_HasException(s->js)) return false;

        const JSValue fq_v = JS_GetPropertyStr(s->js, props, "findQuery");
        if (!JS_IsUndefined(fq_v) && !JS_IsNull(fq_v)) {
            spec.has_find = true;
            spec.find_query = inlay_ui_copy_text_slice(s, fq_v);
        }
        JS_FreeValue(s->js, fq_v);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_bool_prop(s, props, "findMatchCase", &spec.find_match_case);
        inlay_ui_opt_bool_prop(s, props, "findForward", &spec.find_forward);

        spec.nav_action = inlay_ui_string_slice_prop(s, props, "navAction");
        if (JS_HasException(s->js)) return false;
        spec.eval_script = inlay_ui_string_slice_prop(s, props, "evalScript");
        if (JS_HasException(s->js)) return false;
        spec.init_script = inlay_ui_string_slice_prop(s, props, "initScript");
        if (JS_HasException(s->js)) return false;
        spec.post_message = inlay_ui_string_slice_prop(s, props, "postMessage");
        if (JS_HasException(s->js)) return false;

        inlay_ui_parse_event_prop(s, props, "onStateChange", &spec.on_state_action, &spec.on_state_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onMessage", &spec.on_msg_action, &spec.on_msg_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onNavigate", &spec.on_nav_action, &spec.on_nav_handler);
        if (JS_HasException(s->js)) return false;
    }

    s->tree.portal_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_portal_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                        uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const uint32_t pi = inlay_ui_content_index(s, INLAY_UI_PORTAL, node.text);
    auto* portal = (pi < s->content_count) ? static_cast<InlayPortal*>(s->content[pi].resource) : nullptr;
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const PortalWidgetSpec* spec = (st.ext_idx != INLAY_UI_NONE && st.ext_idx < s->tree.portal_spec_count)
        ? &s->tree.portal_specs[st.ext_idx] : nullptr;

    if (portal && spec) {
        bool pslot_created = false;
        const uint32_t pslot_idx = inlay_ui_lru_acquire_slot(
            s->portal_sync_slots, s->portal_sync_slot_count, s->portal_sync_slot_cap,
            4u, 32u, s->desc.max_nodes, id, s->frame_counter, &pslot_created);
        PortalSyncSlot* slot = (pslot_idx != INLAY_UI_NONE) ? &s->portal_sync_slots[pslot_idx] : nullptr;
        if (slot && pslot_created) slot->applied_zoom = 1.f;
        if (slot) {
            const EtchStr init_s = inlay_ui_slice(s, spec->init_script);
            if (init_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(init_s.chars, init_s.length);
                if (h != slot->init_hash) {
                    slot->init_hash = h;
                    (void)inlay_portal_add_init_script(portal, init_s);
                }
            }
            const EtchStr url_s = inlay_ui_slice(s, spec->url);
            if (url_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(url_s.chars, url_s.length);
                if (h != slot->url_hash) {
                    slot->url_hash = h;
                    (void)inlay_portal_load_url(portal, url_s);
                    if (events && has_event(spec->on_nav_action, spec->on_nav_handler)) {
                        const uint32_t cap = frame_json_cap(url_s.length, 24u);
                        auto jb = frame_json_begin(s->etch, cap);
                        frame_json_lit(jb, "{\"url\":");
                        frame_json_quoted(jb, url_s);
                        frame_json_lit(jb, "}");
                        const EtchStr payload = frame_json_finish(jb);
                        if (payload.length > 0u) queue_slice_event(s, events, spec->on_nav_action, spec->on_nav_handler, payload);
                    }
                }
            }
            const EtchStr html_s = inlay_ui_slice(s, spec->html);
            if (html_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(html_s.chars, html_s.length);
                if (h != slot->html_hash) {
                    slot->html_hash = h;
                    (void)inlay_portal_load_html(portal, html_s);
                }
            }
            if (spec->has_zoom && (!slot->has_applied_zoom || std::fabs(slot->applied_zoom - spec->zoom) > 1e-3f)) {
                slot->has_applied_zoom = true;
                slot->applied_zoom = spec->zoom;
                (void)inlay_portal_set_zoom(portal, spec->zoom);
            }
            if (spec->has_find) {
                const EtchStr fq = inlay_ui_slice(s, spec->find_query);
                uint64_t fh = fq.length > 0u ? inlay_fnv1a_64(fq.chars, fq.length) : 1ull;
                fh = (fh ^ (spec->find_match_case ? 3u : 0u) ^ (spec->find_forward ? 5u : 0u)) * 1099511628211ull;
                if (fh != slot->find_hash) {
                    slot->find_hash = fh;
                    if (fq.length > 0u) (void)inlay_portal_find_in_page(portal, fq, spec->find_forward, spec->find_match_case);
                    else (void)inlay_portal_stop_find(portal);
                }
            }
            const EtchStr nav_s = inlay_ui_slice(s, spec->nav_action);
            if (nav_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(nav_s.chars, nav_s.length);
                if (h != slot->nav_hash) {
                    slot->nav_hash = h;
                    uint32_t base_len = nav_s.length;
                    for (uint32_t ni = 0u; ni < nav_s.length; ++ni) {
                        if (nav_s.chars[ni] == '#' || nav_s.chars[ni] == ':') { base_len = ni; break; }
                    }
                    if (inlay_ui_str_eq(nav_s.chars, base_len, "back")) (void)inlay_portal_go_back(portal);
                    else if (inlay_ui_str_eq(nav_s.chars, base_len, "forward")) (void)inlay_portal_go_forward(portal);
                    else if (inlay_ui_str_eq(nav_s.chars, base_len, "reload")) (void)inlay_portal_reload(portal);
                    else if (inlay_ui_str_eq(nav_s.chars, base_len, "devtools")) (void)inlay_portal_open_devtools(portal);
                }
            }
            const EtchStr eval_s = inlay_ui_slice(s, spec->eval_script);
            if (eval_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(eval_s.chars, eval_s.length);
                if (h != slot->eval_hash) {
                    slot->eval_hash = h;
                    (void)inlay_portal_eval_script(portal, eval_s);
                }
            }
            const EtchStr post_s = inlay_ui_slice(s, spec->post_message);
            if (post_s.length > 0u) {
                const uint64_t h = inlay_fnv1a_64(post_s.chars, post_s.length);
                if (h != slot->post_hash) {
                    slot->post_hash = h;
                    (void)inlay_portal_post_message(portal, post_s);
                }
            }
            if (events && has_event(spec->on_msg_action, spec->on_msg_handler)) {
                for (uint32_t mi = 0u; mi < 8u; ++mi) {
                    const uint32_t sz = inlay_portal_peek_message_size(portal);
                    if (sz == 0u || sz > 32768u) break;
                    auto* mbuf = static_cast<char*>(etch_frame_arena_alloc(s->etch, size_t(sz) + 1u, 1u));
                    if (!mbuf) break;
                    const uint32_t got = inlay_portal_poll_message(portal, mbuf, sz + 1u);
                    if (got == 0u) break;
                    const EtchStr raw = {mbuf, got < sz ? got : sz, false};
                    if (is_valid_json_str(raw)) {
                        queue_slice_event(s, events, spec->on_msg_action, spec->on_msg_handler, raw);
                    } else {
                        auto jb = frame_json_begin(s->etch, frame_json_cap(raw.length, 8u));
                        frame_json_quoted(jb, raw);
                        const EtchStr qm = frame_json_finish(jb);
                        if (qm.length > 0u) queue_slice_event(s, events, spec->on_msg_action, spec->on_msg_handler, qm);
                    }
                }
            }
            if (events && has_event(spec->on_state_action, spec->on_state_handler)) {
                InlayPortalState pst = inlay_portal_state_default();
                InlayPortalFindResult fres = inlay_portal_find_result_default();
                if (inlay_portal_state(portal, &pst)) {
                    (void)inlay_portal_find_status(portal, &fres);
                    uint64_t sh = 14695981039346656037ull;
                    sh = (sh ^ (pst.is_loading ? 1u : 0u) ^ (pst.can_go_back ? 2u : 0u) ^ (pst.can_go_forward ? 4u : 0u)) * 1099511628211ull;
                    sh = (sh ^ static_cast<uint32_t>(std::lround(pst.zoom_factor * 1000.f))) * 1099511628211ull;
                    sh = (sh ^ (fres.active ? 8u : 0u) ^ (fres.active_match << 4) ^ (fres.total_matches << 16)) * 1099511628211ull;
                    if (pst.title.length > 0u) sh ^= inlay_fnv1a_64(pst.title.chars, pst.title.length);
                    if (pst.url.length > 0u) sh ^= inlay_fnv1a_64(pst.url.chars, pst.url.length) * 31ull;
                    if (pst.favicon_url.length > 0u) sh ^= inlay_fnv1a_64(pst.favicon_url.chars, pst.favicon_url.length) * 131ull;
                    if (sh != slot->last_state_hash) {
                        slot->last_state_hash = sh;
                        const uint32_t cap = frame_json_cap(pst.title.length + pst.url.length + pst.favicon_url.length, 256u);
                        auto jb = frame_json_begin(s->etch, cap);
                        char head[160];
                        const int hn = std::snprintf(head, sizeof(head),
                            "{\"loading\":%s,\"canGoBack\":%s,\"canGoForward\":%s,\"zoom\":%.3f,\"title\":",
                            pst.is_loading ? "true" : "false",
                            pst.can_go_back ? "true" : "false",
                            pst.can_go_forward ? "true" : "false",
                            double(pst.zoom_factor));
                        if (hn > 0) frame_json_raw(jb, head, uint32_t(hn));
                        frame_json_quoted(jb, pst.title);
                        frame_json_lit(jb, ",\"url\":");
                        frame_json_quoted(jb, pst.url);
                        frame_json_lit(jb, ",\"faviconUrl\":");
                        frame_json_quoted(jb, pst.favicon_url);
                        char tail[128];
                        const int tn = std::snprintf(tail, sizeof(tail),
                            ",\"find\":{\"active\":%s,\"activeMatch\":%u,\"totalMatches\":%u}}",
                            fres.active ? "true" : "false", fres.active_match, fres.total_matches);
                        if (tn > 0) frame_json_raw(jb, tail, uint32_t(tn));
                        const EtchStr payload = frame_json_finish(jb);
                        if (payload.length > 0u) queue_slice_event(s, events, spec->on_state_action, spec->on_state_handler, payload);
                    }
                }
            }
        }
    }

    auto box = etch_box_desc_default();
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    const auto prev_b = etch_element_bounds(id);
    const bool fixed_w = (box.width.kind == ETCH_SIZING_FIXED && box.width.value > 0.f);
    const bool fixed_h = (box.height.kind == ETCH_SIZING_FIXED && box.height.value > 0.f);
    if ((!fixed_w && prev_b.w <= 0.f) || (!fixed_h && prev_b.h <= 0.f)) {
        etch_request_redraw(s->etch);
    }
    float eff_w = fixed_w ? box.width.value : prev_b.w;
    float eff_h = fixed_h ? box.height.value : prev_b.h;
    if (eff_w > 0.f) eff_w = std::fmax(0.f, eff_w - box.padding.left - box.padding.right);
    if (eff_h > 0.f) eff_h = std::fmax(0.f, eff_h - box.padding.top - box.padding.bottom);
    const float portal_r = (st.flags & NfRadiusSet)
        ? inlay_ui_resolve_corners(st, cold, theme, 0.f).tl
        : 0.f;
    etch_begin_box(&box);
    if (portal && eff_w > 0.f && eff_h > 0.f) {
        auto pv = inlay_portal_view_desc_default();
        pv.id = etch_id_index(id, 0x9077u);
        pv.width = eff_w;
        pv.height = eff_h;
        pv.radius = portal_r;
        inlay_portal_view(portal, &pv);
    }
    etch_end_box();
}

void inlay_ui_parse_safe_area(InlaySurface* s, JSValueConst props, bool empty, NodeStyle& st) {
    uint32_t flags = Cf3SafePadding;
    const JSValue value = empty ? JS_UNDEFINED : JS_GetPropertyStr(s->js, props, "edges");
    if (JS_IsString(value)) {
        size_t length = 0u;
        const char* chars = JS_ToCStringLen(s->js, &length, value);
        if (chars) {
            flags = 0u;
            for (size_t pos = 0u; pos < length;) {
                while (pos < length && (chars[pos] == ' ' || chars[pos] == '\t')) ++pos;
                const size_t start = pos;
                while (pos < length && chars[pos] != ' ' && chars[pos] != '\t') ++pos;
                const EtchStr edge{chars + start, static_cast<uint32_t>(pos - start), false};
                if (inlay_ui_equal(edge, "all")) flags |= Cf3SafePadding;
                if (inlay_ui_equal(edge, "top")) flags |= Cf3SafePadTop;
                if (inlay_ui_equal(edge, "right")) flags |= Cf3SafePadRight;
                if (inlay_ui_equal(edge, "bottom")) flags |= Cf3SafePadBottom;
                if (inlay_ui_equal(edge, "left")) flags |= Cf3SafePadLeft;
            }
            JS_FreeCString(s->js, chars);
        }
    }
    JS_FreeValue(s->js, value);
    if (!empty && inlay_ui_bool_prop(s, props, "keyboard")) flags |= Cf3KeyboardPadBottom;
    if (flags) {
        if (auto* cold = inlay_ui_ensure_cold(s, st)) cold->cflags3 |= flags;
    }
}

void inlay_ui_set_overlay_back(WidgetEvents* events, EtchStr action, uint32_t handler, int32_t z,
                               uint32_t select_id) noexcept {
    if (!events || (action.length == 0u && handler == INLAY_UI_NONE && !select_id)) return;
    if (events->has_overlay_back && z < events->overlay_back_z) return;
    events->overlay_back = {nullptr, action, ETCH_STR_LIT("false"), handler, false};
    events->overlay_back_z = z;
    events->has_overlay_back = true;
    events->overlay_select_id = select_id;
}

namespace {

MobileWidgetState* mobile_state(InlaySurface* s, uint32_t id) {
    MobileWidgetState* reusable = nullptr;
    for (uint32_t i = 0u; i < s->mobile_state_count; ++i) {
        auto& state = s->mobile_states[i];
        if (state.id == id) {
            if (state.frame + 1u < s->frame_counter) state = {id, s->frame_counter, INLAY_UI_NONE, {}, false, false, false};
            state.frame = s->frame_counter;
            return &state;
        }
        if (state.frame + 120u < s->frame_counter) reusable = &state;
    }
    if (!reusable) {
        if (!inlay_grow_pod(s->mobile_states, s->mobile_state_cap, s->mobile_state_count + 1u,
                            4u, s->desc.max_nodes)) return nullptr;
        reusable = &s->mobile_states[s->mobile_state_count++];
    }
    *reusable = {id, s->frame_counter, INLAY_UI_NONE, {}, false, false, false};
    return reusable;
}

void draw_mobile_text(InlaySurface* s, EtchStr label, float size, EtchColor color) {
    auto desc = etch_text_desc_default();
    desc.font_size_px = size;
    desc.color = color;
    desc.wrap = false;
    etch_text(inlay_ui_frame_text(s, label), &desc);
}

void draw_pull_to_refresh(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                          EtchBoxDesc box, const EtchTheme& theme, WidgetEvents* events) {
    const uint32_t id = box.id;
    const bool refreshing = (st.flags & NfChecked) != 0u;
    const float threshold = st.value > 0.f ? st.value : 64.f;
    const float pull = std::fmax(0.f, -etch_scroll_overscroll(id).y);
    const auto phase = etch_pointer_gesture_phase(s->etch);
    const auto pointer = etch_pointer_state(s->etch);
    if (auto* state = mobile_state(s, id)) {
        const bool down = pointer.kind == ETCH_POINTER_TOUCH && pointer.active_touches == 1u;
        const bool released = state->touch_down && pointer.kind == ETCH_POINTER_TOUCH &&
                              pointer.active_touches == 0u && phase != ETCH_GESTURE_CANCEL;
        if (!state->touch_down || phase == ETCH_GESTURE_CANCEL || refreshing) state->threshold_crossed = false;
        if (!refreshing && (down || released) && pull >= threshold && !state->threshold_crossed) {
            state->threshold_crossed = true;
            etch_trigger_haptic(ETCH_HAPTIC_MEDIUM);
        }
        if (released && !refreshing && state->threshold_crossed && pull >= threshold) {
            queue_slice_event(s, events, st.action, st.handler, ETCH_STR_LIT("null"), false);
        }
        state->touch_down = down;
    }

    box.scroll_y = true;
    box.clip_children = true;
    box.show_scrollbar = true;
    etch_begin_box(&box);
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        inlay_ui_draw_node(s, at, id, theme, events);
    }
    etch_end_box();

    if (pull > 0.2f || refreshing) {
        const EtchRect bounds = etch_element_bounds(id);
        const float progress = std::fmin(1.f, pull / threshold);
        auto indicator = etch_box_desc_default();
        indicator.attach_to = ETCH_ATTACH_ELEMENT;
        indicator.attach_element_id = id;
        indicator.anchor_parent = ETCH_ANCHOR_TOP_CENTER;
        indicator.anchor_element = ETCH_ANCHOR_TOP_CENTER;
        indicator.floating_offset = {0.f, refreshing ? 12.f : std::fmin(22.f, pull * 0.25f)};
        indicator.width = etch_sizing_fixed(32.f);
        indicator.height = etch_sizing_fixed(32.f);
        indicator.radius = etch_corners_all(16.f);
        indicator.background = theme.bg_elevated;
        indicator.elevation = ETCH_ELEVATION_SM;
        indicator.pointer_passthrough = true;
        indicator.opacity = refreshing ? 1.f : progress;
        if (bounds.w > 0.f && bounds.h >= 44.f) {
            etch_begin_box(&indicator);
            auto ring = etch_ring_desc_default();
            ring.center = {16.f, 16.f};
            ring.radius = 9.f;
            ring.thickness = 2.5f;
            ring.color = theme.accent;
            ring.round_caps = true;
            ring.start_angle_rad = refreshing ? static_cast<float>(SDL_GetTicks() % 900u) * (6.283185f / 900.f) : -1.570796f;
            ring.sweep_angle_rad = refreshing ? 4.2f : 6.283185f * progress;
            etch_draw_ring(&ring);
            etch_end_box();
        }
        if (refreshing) etch_request_redraw(s->etch);
    }
}

bool mobile_tab_selected(const InlaySurface* s, const NodeStyle& host, const NodeStyle& tab, int32_t index) {
    const auto* hc = inlay_ui_get_cold(s, host);
    const auto* tc = inlay_ui_get_cold(s, tab);
    if (hc && (hc->cflags2 & Cf2HasValueStr)) {
        if (!tc || (tc->cflags2 & Cf2HasValueStr) == 0u) return false;
        const auto left = inlay_ui_slice(s, hc->value_str);
        const auto right = inlay_ui_slice(s, tc->value_str);
        return left.length == right.length && (left.length == 0u || std::memcmp(left.chars, right.chars, left.length) == 0);
    }
    double host_num = 0.0;
    if (!inlay_ui_choice_number(s, host, &host_num)) return index == 0;
    if (tc && (tc->cflags2 & Cf2HasValueStr)) return false;
    double tab_num = 0.0;
    return host_num == (inlay_ui_choice_number(s, tab, &tab_num) ? tab_num : static_cast<double>(index));
}

void draw_bottom_tabs(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                      EtchBoxDesc box, const EtchTheme& theme, WidgetEvents* events) {
    box.axis = ETCH_AXIS_ROW;
    etch_begin_box(&box);
    int32_t index = 0;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        const auto& item = s->tree.nodes[at];
        if (item.kind != INLAY_UI_TAB) continue;
        if (hidden_child(s, at)) {
            if (etch_focused(etch_id_index(box.id, item.id))) etch_request_focus(0u);
            ++index;
            continue;
        }
        const auto& ts = s->tree.styles[at];
        const auto* cold = inlay_ui_get_cold(s, ts);
        const auto* extra = inlay_ui_get_core_extra(s, at);
        const bool selected = mobile_tab_selected(s, st, ts, index);
        const bool disabled = ((st.flags | ts.flags) & NfDisabled) != 0u;
        const auto color = disabled ? theme.text_disabled : selected ? theme.accent : theme.text_secondary;
        const uint32_t tab_id = etch_id_index(box.id, item.id);
        auto tab = etch_box_desc_default();
        tab.width = etch_sizing_grow(48.f, 0.f);
        tab.height = etch_sizing_fit(48.f, 0.f);
        tab.gap = 3.f;
        tab.padding = etch_padding_xy(4.f, 5.f);
        tab.radius = etch_corners_all(10.f);
        if (selected) tab.background = etch_color_blend_over(theme.bg_elevated, {color.r, color.g, color.b, 24u});
        inlay_ui_populate_box_desc(s, ts, theme, tab_id, tab, false);
        tab.axis = ETCH_AXIS_COL;
        if (tab.width.kind == ETCH_SIZING_FIXED) tab.width = etch_sizing_fixed(std::fmax(48.f, tab.width.value));
        else {
            tab.width.min = std::fmax(48.f, tab.width.min);
            if (tab.width.max > 0.f) tab.width.max = std::fmax(tab.width.min, tab.width.max);
        }
        if (tab.height.kind == ETCH_SIZING_FIXED) tab.height = etch_sizing_fixed(std::fmax(48.f, tab.height.value));
        else {
            tab.height.min = std::fmax(48.f, tab.height.min);
            if (tab.height.max > 0.f) tab.height.max = std::fmax(tab.height.min, tab.height.max);
        }
        tab.align_x = ETCH_ALIGN_X_CENTER;
        tab.align_y = ETCH_ALIGN_Y_CENTER;
        tab.focusable = !disabled;
        if (disabled && etch_focused(tab_id)) etch_request_focus(0u);
        etch_begin_box(&tab);
        inlay_ui_stamp_drawn(s, at, tab_id);
        EtchStr label = item.text;
        if (label.length == 0u && item.first_child != INLAY_UI_NONE) label = s->tree.nodes[item.first_child].text;
        const uint16_t icon = inlay_ui_resolve_icon_id(s, ts, cold);
        if (icon != ETCH_INVALID_ICON) {
            auto glyph = etch_icon_desc_default();
            glyph.icon_id = icon;
            glyph.size_px = 18.f;
            glyph.color = color;
            etch_icon(&glyph);
        }
        draw_mobile_text(s, label, 12.f, color);
        if (extra && extra->tab_badge.len) {
            auto pill = etch_box_desc_default();
            pill.attach_to = ETCH_ATTACH_PARENT;
            pill.anchor_parent = ETCH_ANCHOR_TOP_CENTER;
            pill.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            pill.floating_offset = {9.f, 2.f};
            pill.width = etch_sizing_fit(14.f, 0.f);
            pill.height = etch_sizing_fit(14.f, 0.f);
            pill.padding = etch_padding_xy(4.f, 0.f);
            pill.align_x = ETCH_ALIGN_X_CENTER;
            pill.align_y = ETCH_ALIGN_Y_CENTER;
            pill.background = theme.accent;
            pill.radius = etch_corners_all(8.f);
            pill.pointer_passthrough = true;
            etch_begin_box(&pill);
            draw_mobile_text(s, inlay_ui_slice(s, extra->tab_badge), 10.f, theme.on_primary);
            etch_end_box();
        }
        EtchA11yOverrideDesc a11y{};
        a11y.element_id = tab_id;
        a11y.has_role = true;
        a11y.role = ETCH_A11Y_TAB;
        a11y.has_actions_mask = true;
        a11y.actions_mask = disabled ? 0u : etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS);
        a11y.has_label = true;
        a11y.label = inlay_ui_frame_text(s, label);
        a11y.add_states = (selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u) |
                          (disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u);
        etch_set_a11y_override(&a11y);
        etch_end_box();
        if (!disabled && !selected && is_activated(tab_id)) {
            etch_trigger_haptic(ETCH_HAPTIC_SELECTION);
            inlay_ui_emit_selection_value(s, events, st, &ts, index);
        }
        ++index;
    }
    etch_end_box();
}

void draw_navigation_stack(InlaySurface* s, uint32_t index, EtchBoxDesc box,
                           const EtchTheme& theme, WidgetEvents* events) {
    const auto& node = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const auto* extra = inlay_ui_get_core_extra(s, index);
    const uint32_t id = box.id;
    const uint32_t actions = extra ? extra->navigation_actions : INLAY_UI_NONE;
    uint32_t screen = node.first_child;
    if (screen != INLAY_UI_NONE && screen == actions) screen = s->tree.nodes[screen].next_sibling;
    uint32_t prev_screen = INLAY_UI_NONE;
    uint32_t active = 0u;
    while (screen != INLAY_UI_NONE && active < static_cast<uint32_t>(st.int_value)) {
        const uint32_t next = s->tree.nodes[screen].next_sibling;
        if (next == INLAY_UI_NONE) break;
        prev_screen = screen;
        screen = next;
        ++active;
    }

    const bool can_go_back = has_event(st.action, st.handler) &&
        (active > 0u || ((st.flags2 & Nf2HasOpen) && (st.flags & NfOpen)));
    const bool show_back = can_go_back && ((st.flags2 & Nf2HasOpen) == 0u || (st.flags & NfOpen));
    const auto back_action = inlay_ui_slice(s, st.action);
    if (events && can_go_back && etch_back_button_pressed(s->etch)) {
        events->navigation_back = {nullptr, back_action, ETCH_STR_LIT("null"), st.handler, false};
        events->has_navigation_back = true;
    }

    box.axis = ETCH_AXIS_COL;
    etch_begin_box(&box);
    const auto safe = etch_window_safe_area_insets(s->etch, nullptr);
    const float header_safe_top = (inlay_ui_ext(s)->safe_area_top_depth > 0u) ? 0.f : safe.top;
    auto header = etch_box_desc_default();
    header.id = etch_id_index(id, etch_id("mobile-header"));
    header.width = etch_sizing_grow(0.f, 0.f);
    header.height = etch_sizing_fit(48.f + header_safe_top, 0.f);
    header.padding = {12.f, 12.f, header_safe_top, 0.f};
    header.gap = 8.f;
    header.align_y = ETCH_ALIGN_Y_CENTER;
    etch_begin_box(&header);
    bool go_back = false;
    if (show_back) {
        auto back = etch_button_desc_default();
        back.id = etch_id_index(id, etch_id("mobile-back"));
        back.width = etch_sizing_fixed(44.f);
        back.height = etch_sizing_fixed(44.f);
        back.variant = ETCH_BUTTON_GHOST;
        back.label = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrBackLabel, ETCH_STR_LIT("Back")));
        go_back = etch_button(&back);
    }
    draw_mobile_text(s, node.text, 19.f, theme.text_primary);
    if (actions != INLAY_UI_NONE) {
        auto spacer = etch_box_desc_default();
        spacer.width = etch_sizing_grow(0.f, 0.f);
        etch_box(&spacer);
        s->draw_parent_col = false;
        inlay_ui_draw_node(s, actions, id, theme, events);
        s->draw_parent_col = true;
    }
    etch_end_box();

    const bool is_rtl = inlay_ui_ext(s)->draw_is_rtl;
    const uint32_t content_id = etch_id_index(id, etch_id("mobile-screen"));
    const uint32_t anim_id = etch_id_index(id, etch_id("mobile-slide"));
    const EtchRect bounds = etch_element_bounds(content_id);
    float offset = 0.f;
    bool is_tracking = false;
    if (auto* state = mobile_state(s, id)) {
        const uint32_t depth = extra && extra->route_depth ? extra->route_depth - 1u : active;
        if (state->screen != INLAY_UI_NONE && state->screen != depth) {
            etch_spring_handoff(anim_id, state->screen < depth ? bounds.w : -bounds.w * 0.24f, 0.f);
            state->tracking = false;
        }
        state->screen = depth;
        const auto phase = etch_pointer_gesture_phase(s->etch);
        const EtchVec2 pointer = etch_pointer_pos();
        const auto pointer_state = etch_pointer_state(s->etch);
        const bool down = pointer_state.kind == ETCH_POINTER_TOUCH && pointer_state.active_touches == 1u;
        if (down && !state->touch_down) {
            state->origin = pointer;
            const bool edge_ok = is_rtl
                ? (pointer.x > bounds.x + bounds.w - 24.f && pointer.x <= bounds.x + bounds.w)
                : (pointer.x >= bounds.x && pointer.x < bounds.x + 24.f);
            state->tracking = can_go_back && edge_ok &&
                              pointer.y >= bounds.y && pointer.y < bounds.y + bounds.h;
        }
        if (state->tracking) {
            const float dx = is_rtl ? (state->origin.x - pointer.x) : (pointer.x - state->origin.x);
            const float dy = std::fabs(pointer.y - state->origin.y);
            if (!can_go_back || phase == ETCH_GESTURE_CANCEL || pointer_state.active_touches > 1u ||
                pointer_state.kind != ETCH_POINTER_TOUCH || (dy > 12.f && dy > dx)) {
                state->tracking = false;
            } else if (!down) {
                go_back |= dx >= std::fmin(90.f, bounds.w * 0.28f) && dx > dy * 1.4f;
                state->tracking = false;
            } else {
                etch_spring_handoff(anim_id, std::fmax(0.f, dx), 0.f);
            }
        }
        state->touch_down = down;
        is_tracking = state->tracking;
        const float live_dx = is_rtl ? (state->origin.x - pointer.x) : (pointer.x - state->origin.x);
        offset = state->tracking ? std::fmax(0.f, live_dx)
                                 : etch_spring(anim_id, 0.f, etch_spring_spec_snappy());
    }
    if (go_back && can_go_back) queue_slice_event(s, events, st.action, st.handler, ETCH_STR_LIT("null"), false);

    auto body = etch_box_desc_default();
    body.id = content_id;
    body.axis = ETCH_AXIS_COL;
    body.width = etch_sizing_grow(0.f, 0.f);
    body.height = etch_sizing_grow(0.f, 0.f);
    body.clip_children = true;
    etch_begin_box(&body);
    const bool show_prev = prev_screen != INLAY_UI_NONE && (offset > 0.5f || is_tracking);
    if (show_prev) {
        const float progress = std::fmin(1.f, std::fmax(0.f, offset / std::fmax(1.f, bounds.w)));
        auto prev_layer = etch_layer_desc_default();
        prev_layer.translate.x = (is_rtl ? 1.f : -1.f) * bounds.w * 0.25f * (1.f - progress);
        prev_layer.animating = true;
        etch_push_layer(&prev_layer);
        auto prev_box = etch_box_desc_default();
        prev_box.position_mode = ETCH_POSITION_ABSOLUTE;
        prev_box.insets = etch_insets_all(0.f);
        prev_box.axis = ETCH_AXIS_COL;
        prev_box.pointer_passthrough = true;
        prev_box.z_index = 0;
        etch_begin_box(&prev_box);
        inlay_ui_draw_node(s, prev_screen, id, theme, events);
        etch_end_box();
        etch_pop_layer();

        auto scrim = etch_box_desc_default();
        scrim.position_mode = ETCH_POSITION_ABSOLUTE;
        scrim.insets = etch_insets_all(0.f);
        scrim.background = etch_rgba8(0u, 0u, 0u, static_cast<uint8_t>((1.f - progress) * 48.f));
        scrim.pointer_passthrough = true;
        scrim.z_index = 1;
        etch_box(&scrim);
    }
    const bool sliding = std::fabs(offset) > 0.1f;
    if (sliding) {
        auto layer = etch_layer_desc_default();
        layer.translate.x = is_rtl ? -offset : offset;
        layer.animating = true;
        etch_push_layer(&layer);
    }
    if (screen != INLAY_UI_NONE) {
        if (show_prev) {
            auto top_box = etch_box_desc_default();
            top_box.axis = ETCH_AXIS_COL;
            top_box.width = etch_sizing_grow(0.f, 0.f);
            top_box.height = etch_sizing_grow(0.f, 0.f);
            top_box.background = theme.bg_canvas;
            top_box.z_index = 2;
            etch_begin_box(&top_box);
            inlay_ui_draw_node(s, screen, id, theme, events);
            etch_end_box();
        } else {
            inlay_ui_draw_node(s, screen, id, theme, events);
        }
    }
    if (sliding) etch_pop_layer();
    etch_end_box();
    etch_end_box();
}

} // namespace

void inlay_ui_draw_mobile_widget(InlaySurface* s, uint32_t index, uint32_t id, const EtchTheme& theme,
                                  bool use_layer, WidgetEvents* events) {
    const auto& node = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0.f, 0.f);
    if (node.kind == INLAY_UI_BOTTOM_TAB_BAR) {
        box.height = etch_sizing_fit(0.f, 0.f);
        box.padding = etch_padding_xy(10.f, 5.f);
        box.gap = 6.f;
        box.background = theme.bg_elevated;
    } else {
        box.height = etch_sizing_grow(0.f, 0.f);
        if (node.kind == INLAY_UI_NAVIGATION_STACK) box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
    }
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    const bool previous_column = s->draw_parent_col;
    s->draw_parent_col = box.axis == ETCH_AXIS_COL;
    if (node.kind == INLAY_UI_PULL_TO_REFRESH) draw_pull_to_refresh(s, node, st, box, theme, events);
    else if (node.kind == INLAY_UI_BOTTOM_TAB_BAR) draw_bottom_tabs(s, node, st, box, theme, events);
    else draw_navigation_stack(s, index, box, theme, events);
    s->draw_parent_col = previous_column;
}

void inlay_ui_free_overlay_widget_caches(InlaySurface* s) noexcept {
    SDL_free(s->mobile_states);
    s->mobile_states = nullptr;
    s->mobile_state_count = 0u;
    s->mobile_state_cap = 0u;
    SDL_free(s->portal_sync_slots); s->portal_sync_slots = nullptr; s->portal_sync_slot_count = 0u; s->portal_sync_slot_cap = 0u;
    for (uint32_t i = 0u; i < s->dock_sync_cache_count; ++i) {
        SDL_free(s->dock_sync_cache[i].known_panes);
    }
    SDL_free(s->dock_sync_cache);   s->dock_sync_cache = nullptr;   s->dock_sync_cache_count = 0u;  s->dock_sync_cache_cap = 0u;
    SDL_free(s->hover_card_states); s->hover_card_states = nullptr; s->hover_card_state_count = 0u; s->hover_card_state_cap = 0u;
    SDL_free(s->toast_timers);      s->toast_timers = nullptr;      s->toast_timer_count = 0u;      s->toast_timer_cap = 0u;
    SDL_free(s->sheet_states);      s->sheet_states = nullptr;      s->sheet_state_count = 0u;      s->sheet_state_cap = 0u;
}

#endif // INLAY_ENABLE_SCRIPT