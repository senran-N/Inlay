#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_time.h>
#include <algorithm>

namespace {

constexpr int kFirstDay = 10101, kLastDay = 99991231;
constexpr float kWeekdayHeight = 26.f, kDayHeight = 34.f, kTouchDayHeight = 44.f;

int month_length(int year, int month) {
    constexpr int length[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return length[month - 1] + int(month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}

int digits(const char* s, size_t n) {
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = 10 * v + s[i] - '0';
    }
    return v;
}

int parse_day(const char* s, size_t n, bool month_only = false) {
    if (n != (month_only ? 7u : 10u) || s[4] != '-' || (!month_only && s[7] != '-')) return 0;
    const int y = digits(s, 4), m = digits(s + 5, 2), d = month_only ? 1 : digits(s + 8, 2);
    if (y <= 0 || m < 1 || m > 12 || d < 1 || d > month_length(y, m)) return 0;
    return y * 10000 + m * 100 + d;
}

int js_day(InlaySurface* s, JSValueConst v, bool month_only = false) {
    size_t len = 0;
    const char* str = JS_IsString(v) ? JS_ToCStringLen(s->js, &len, v) : nullptr;
    const int date = str ? parse_day(str, len, month_only) : 0;
    if (str) JS_FreeCString(s->js, str);
    if (!date) JS_ThrowRangeError(s->js, month_only ? "expected Gregorian YYYY-MM" : "expected Gregorian YYYY-MM-DD");
    return date;
}

int move_month(int date, int delta) {
    const int m0 = std::clamp((date / 10000 - 1) * 12 + date / 100 % 100 - 1 + delta, 0, 9999 * 12 - 1);
    const int y = m0 / 12 + 1, m = m0 % 12 + 1;
    return y * 10000 + m * 100 + std::min(date % 100, month_length(y, m));
}

int move_days(int date, int delta) {
    while (delta > 0 && date < kLastDay) {
        date = date % 100 == month_length(date / 10000, date / 100 % 100) ? move_month(date / 100 * 100 + 1, 1) : date + 1;
        --delta;
    }
    while (delta < 0 && date > kFirstDay) {
        if (date % 100 == 1) {
            date = move_month(date, -1);
            date += month_length(date / 10000, date / 100 % 100) - 1;
        } else --date;
        ++delta;
    }
    return date;
}

int weekday(int day) {
    constexpr int offsets[] = {0,3,2,5,0,3,5,1,4,6,2,4};
    const int m = day / 100 % 100, y = day / 10000 - int(m < 3);
    return (y + y / 4 - y / 100 + y / 400 + offsets[m-1] + day % 100) % 7;
}

bool selectable(const InlaySurface* s, const PickerSpec& spec, int from, int to) {
    if (from < spec.min_day || to > spec.max_day) return false;
    if (!spec.disabled_count) return true;
    const int* first = s->tree.disabled_days + spec.disabled_offset;
    const int* end = first + spec.disabled_count;
    const int* found = std::lower_bound(first, end, from);
    return found == end || *found > to;
}

void iso_day(int day, char (&out)[16]) {
    std::snprintf(out, sizeof(out), "%04d-%02d-%02d", day / 10000, day / 100 % 100, day % 100);
}

void iso_time(int minutes, char (&out)[24]) {
    std::snprintf(out, sizeof(out), "%02d:%02d", minutes / 60, minutes % 60);
}

bool read_selection(InlaySurface* s, JSValueConst val, PickerSpec& spec) {
    if (!spec.range) {
        spec.value.start = js_day(s, val);
        return spec.value.start != 0;
    }
    if (!JS_IsObject(val)) {
        JS_ThrowTypeError(s->js, "range value requires {start, end}");
        return false;
    }
    JSValue start = JS_GetPropertyStr(s->js, val, "start");
    spec.value.start = js_day(s, start);
    JS_FreeValue(s->js, start);
    if (!spec.value.start) return false;
    JSValue end = JS_GetPropertyStr(s->js, val, "end");
    if (!JS_IsNull(end) && !JS_IsUndefined(end)) spec.value.end = js_day(s, end);
    JS_FreeValue(s->js, end);
    if (spec.value.end && spec.value.end < spec.value.start)
        JS_ThrowRangeError(s->js, "date range ends before its start");
    return !JS_HasException(s->js);
}

void text(EtchStr str, EtchColor color, float px) {
    auto td = etch_text_desc_default();
    td.font_size_px = px;
    td.color = color;
    td.opentype_flags = ETCH_OT_TABULAR_NUMS;
    etch_text(str, &td);
}

void semantics(uint32_t id, EtchA11yRole role, EtchStr name, EtchStr value, bool disabled,
               uint32_t states, uint32_t actions) {
    if (etch_focused(id)) states |= ETCH_A11Y_STATE_FOCUSED;
    if (disabled) states |= ETCH_A11Y_STATE_DISABLED;
    etch_emit_a11y_node(id, role, name, value, states, disabled ? 0u : actions, 0, {});
}

constexpr uint32_t kFocus = 1u << ETCH_A11Y_ACT_FOCUS;
constexpr uint32_t kPress = 1u << ETCH_A11Y_ACT_PRESS;

bool picked(uint32_t id) {
    return etch_take_a11y_action(id, ETCH_A11Y_ACT_PRESS, nullptr, nullptr) || etch_clicked(id) || (etch_focused(id) && (etch_consume_key_pressed(SDLK_RETURN, false) ||
           etch_consume_key_pressed(SDLK_KP_ENTER, false) || etch_consume_key_pressed(SDLK_SPACE, false)));
}

void picker_icon(uint16_t icon_id, EtchColor color) {
    auto icon = etch_icon_desc_default();
    icon.icon_id = icon_id;
    icon.size_px = 15.f;
    icon.color = color;
    etch_icon(&icon);
}

void cell_label(uint32_t id, EtchStr label, EtchStr accessible, EtchA11yRole role,
                const EtchTheme& theme, EtchSizing width, float height, bool tab_stop,
                bool disabled, bool endpoint, bool selected, uint16_t icon = ETCH_INVALID_ICON) {
    if (disabled && !tab_stop && etch_focused(id)) etch_request_focus(0u);
    auto cell = etch_box_desc_default();
    cell.id = id;
    cell.width = width;
    cell.height = etch_sizing_fixed(height);
    cell.align_x = ETCH_ALIGN_X_CENTER;
    cell.align_y = ETCH_ALIGN_Y_CENTER;
    cell.focusable = tab_stop;
    cell.radius = etch_corners_all(7.f);
    if (selected) cell.background = theme.surface_selected;
    if (endpoint) cell.background = theme.accent_primary;
    else if (!disabled && etch_hovered(id)) cell.background = theme.surface_hover;
    if (etch_keyboard_focus_visible(id)) {
        cell.border_width = 2.f;
        cell.border_color = theme.focus_ring;
    }
    etch_begin_box(&cell);
    semantics(id, role, accessible, {}, disabled, selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u, kPress | kFocus);
    const auto color = disabled ? theme.text_disabled : endpoint ? theme.on_primary : theme.text_primary;
    if (icon != ETCH_INVALID_ICON) picker_icon(icon, color);
    else text(label, color, 14.f);
    etch_end_box();
}

} // namespace

bool inlay_ui_parse_picker(InlaySurface* s, JSValueConst props, InlayUiKind kind, NodeStyle& st) {
    auto& tree = s->tree;
    st.ext_idx = inlay_ui_alloc_pool(s, tree.picker_specs, tree.picker_count, tree.picker_cap, 1u, s->desc.max_nodes);
    if (st.ext_idx == INLAY_UI_NONE) return false;
    PickerSpec& spec = tree.picker_specs[st.ext_idx];
    spec = {};
    spec.change_handler = spec.submit_handler = INLAY_UI_NONE;
    spec.min_day = kFirstDay;
    spec.max_day = kLastDay;
    spec.first_weekday = -1;
    spec.label = inlay_ui_string_slice_prop(s, props, "ariaLabel");
    inlay_ui_parse_event_prop(s, props, "onChange", &spec.change_action, &spec.change_handler);
    if (kind == INLAY_UI_TIME_FIELD) {
        inlay_ui_parse_event_prop(s, props, "onSubmit", &spec.submit_action, &spec.submit_handler);
    } else {
        if (kind == INLAY_UI_CALENDAR) {
            JSValue bare = JS_GetPropertyStr(s->js, props, "headless");
            spec.headless = JS_ToBool(s->js, bare) > 0;
            JS_FreeValue(s->js, bare);
        }
        JSValue mode = JS_GetPropertyStr(s->js, props, "mode");
        if (!JS_IsUndefined(mode)) {
            const char* str = JS_IsString(mode) ? JS_ToCString(s->js, mode) : nullptr;
            spec.range = str && !std::strcmp(str, "range");
            if (!spec.range && (!str || std::strcmp(str, "single"))) JS_ThrowRangeError(s->js, "calendar mode must be single or range");
            if (str) JS_FreeCString(s->js, str);
        }
        JS_FreeValue(s->js, mode);
        for (const char* prop : {"min", "max", "defaultMonth"}) {
            JSValue v = JS_GetPropertyStr(s->js, props, prop);
            if (!JS_IsUndefined(v)) {
                int parsed = js_day(s, v, prop[0] == 'd');
                if (prop[0] == 'd') spec.initial_month = parsed;
                else if (prop[1] == 'i') spec.min_day = parsed;
                else spec.max_day = parsed;
            }
            JS_FreeValue(s->js, v);
            if (JS_HasException(s->js)) return false;
        }
        if (spec.max_day < spec.min_day) {
            JS_ThrowRangeError(s->js, "calendar min exceeds max");
            return false;
        }
        JSValue first = JS_GetPropertyStr(s->js, props, "firstDayOfWeek");
        if (!JS_IsUndefined(first)) {
            double d = 0;
            if (!JS_IsNumber(first) || JS_ToFloat64(s->js, &d, first) || !(d >= 0 && d <= 6 && std::floor(d) == d))
                JS_ThrowRangeError(s->js, "firstDayOfWeek must be an integer 0..6 (Sunday..Saturday)");
            else spec.first_weekday = int(d);
        }
        JS_FreeValue(s->js, first);
        JSValue arr = JS_GetPropertyStr(s->js, props, "disabledDates");
        if (!JS_IsUndefined(arr)) {
            if (!JS_IsArray(arr)) JS_ThrowTypeError(s->js, "disabledDates requires a date array");
            else if (read_array_length(s, arr, &spec.disabled_count) && spec.disabled_count) {
                spec.disabled_offset = inlay_ui_alloc_pool(s, tree.disabled_days, tree.disabled_day_count, tree.disabled_day_cap,
                                                          spec.disabled_count, s->desc.max_text_bytes / sizeof(int));
                if (spec.disabled_offset != INLAY_UI_NONE) {
                    int* out = tree.disabled_days + spec.disabled_offset;
                    for (uint32_t i = 0; i < spec.disabled_count && !JS_HasException(s->js); ++i) {
                        JSValue v = JS_GetPropertyUint32(s->js, arr, i);
                        out[i] = js_day(s, v);
                        JS_FreeValue(s->js, v);
                    }
                    if (!JS_HasException(s->js)) std::sort(out, out + spec.disabled_count);
                }
            }
        }
        JS_FreeValue(s->js, arr);
    }
    if (JS_HasException(s->js)) return false;
    JSValue val = JS_GetPropertyStr(s->js, props, "value");
    spec.controlled = !JS_IsUndefined(val);
    if (!spec.controlled) {
        JS_FreeValue(s->js, val);
        val = JS_GetPropertyStr(s->js, props, "defaultValue");
    }
    if (!JS_IsNull(val) && !JS_IsUndefined(val)) {
        if (kind == INLAY_UI_TIME_FIELD) {
            size_t n = 0;
            const char* str = JS_IsString(val) ? JS_ToCStringLen(s->js, &n, val) : nullptr;
            int h = -1, m = -1;
            if (str && n == 5 && str[2] == ':') { h = digits(str, 2); m = digits(str + 3, 2); }
            if (str) JS_FreeCString(s->js, str);
            if (h < 0 || h > 23 || m < 0 || m > 59) JS_ThrowRangeError(s->js, "time requires HH:mm (00:00..23:59)");
            else spec.minutes = h * 60 + m;
        } else if (read_selection(s, val, spec) && !selectable(s, spec, spec.value.start, spec.value.end ? spec.value.end : spec.value.start)) {
            // A default is only an initial suggestion. Updated constraints can
            // exclude it long after the user has moved on to another date.
            if (spec.controlled) JS_ThrowRangeError(s->js, "selection contains a disabled date");
            else spec.value = {};
        }
    }
    JS_FreeValue(s->js, val);
    return !JS_HasException(s->js);
}


namespace {
void time_field(InlaySurface* s, const NodeStyle& st, const PickerSpec& spec, PickerState& state,
                const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const bool disabled = (st.flags & NfDisabled) != 0;
    const uint32_t id = state.element_id;
    auto field = etch_box_desc_default();
    field.width = etch_sizing_fit(0, 0);
    field.height = etch_sizing_fixed(40);
    field.align_y = ETCH_ALIGN_Y_CENTER;
    field.padding = {5, 5, 3, 3};
    field.border_width = 1;
    field.border_color = theme.border_input;
    field.background = theme.bg_input;
    field.radius = etch_corners_all(8);
    inlay_ui_populate_box_desc(s, st, theme, id, field, use_layer);
    etch_begin_box(&field);
    const EtchStr label = inlay_ui_slice(s, spec.label);
    semantics(id, ETCH_A11Y_GROUP, label.length ? label : etch_str_cstr("Time"), {}, disabled, 0, 0);
    for (int segment = 0; segment < 2; ++segment) {
        if (segment) text(etch_str_cstr(":"), theme.text_muted, 15.f);
        const uint32_t sid = etch_id_index(id, uint32_t(segment + 1));
        if (disabled && etch_focused(sid)) etch_request_focus(0u);
        int part = segment ? state.minutes % 60 : state.minutes / 60;
        const int limit = segment ? 60 : 24;
        if (!disabled) {
            float accessible_value = 0;
            const bool set_value = etch_take_a11y_action(sid, ETCH_A11Y_ACT_SET_VALUE, &accessible_value, nullptr);
            const bool focused = etch_focused(sid);
            if (focused && etch_consume_key_pressed(segment ? SDLK_LEFT : SDLK_RIGHT, false))
                etch_request_focus(etch_id_index(id, uint32_t(2 - segment)));
            const bool increase = etch_take_a11y_action(sid, ETCH_A11Y_ACT_INCREMENT, nullptr, nullptr) ||
                                  (focused && etch_consume_key_pressed(SDLK_UP, true));
            const bool decrease = etch_take_a11y_action(sid, ETCH_A11Y_ACT_DECREMENT, nullptr, nullptr) ||
                                  (focused && etch_consume_key_pressed(SDLK_DOWN, true));
            const int delta = int(increase) - int(decrease);
            if (delta || set_value) {
                part = set_value ? int(std::clamp(std::round(accessible_value), 0.f, float(limit - 1)))
                                 : (part + delta + limit) % limit;
                state.minutes = segment ? state.minutes / 60 * 60 + part : part * 60 + state.minutes % 60;
                etch_request_redraw(s->etch);
                char value[24];
                iso_time(state.minutes, value);
                queue_slice_event(s, events, spec.change_action, spec.change_handler, inlay_ui_input_json(s->etch, value, 5));
            }
            if (focused && (etch_consume_key_pressed(SDLK_RETURN, false) || etch_consume_key_pressed(SDLK_KP_ENTER, false))) {
                char value[24];
                iso_time(state.minutes, value);
                queue_slice_event(s, events, spec.submit_action, spec.submit_handler, inlay_ui_input_json(s->etch, value, 5));
            }
        }
        auto box = etch_box_desc_default();
        box.id = sid;
        box.focusable = !disabled;
        box.width = etch_sizing_fixed(36);
        box.height = etch_sizing_grow(0, 0);
        box.align_x = ETCH_ALIGN_X_CENTER;
        box.align_y = ETCH_ALIGN_Y_CENTER;
        box.radius = etch_corners_all(5);
        if (etch_focused(sid)) { box.background = theme.surface_selected; box.border_color = theme.focus_ring; box.border_width = 1; }
        else if (!disabled && etch_hovered(sid)) box.background = theme.surface_hover;
        etch_begin_box(&box);
        char val[16];
        std::snprintf(val, sizeof(val), "%02d", part);
        const auto vs = etch_str_cstr(val);
        const uint32_t states = (etch_focused(sid) ? uint32_t(ETCH_A11Y_STATE_FOCUSED) : 0u) |
                                (disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u);
        const uint32_t actions = kFocus | etch_a11y_action_bit(ETCH_A11Y_ACT_INCREMENT) |
                                 etch_a11y_action_bit(ETCH_A11Y_ACT_DECREMENT) | etch_a11y_action_bit(ETCH_A11Y_ACT_SET_VALUE);
        etch_emit_a11y_range_node(sid, ETCH_A11Y_SPIN_BUTTON, etch_str_cstr(segment ? "Minute" : "Hour"), vs,
                                  states, disabled ? 0u : actions, float(part), 0.f, float(limit - 1), {});
        text(vs, disabled ? theme.text_disabled : theme.text_primary, 15);
        etch_end_box();
    }
    etch_end_box();
}

bool draw_calendar(InlaySurface* s, bool disabled, const PickerSpec& spec, PickerState& state,
                   uint32_t id, uint32_t popup_id, const EtchTheme& theme, bool focus_day, WidgetEvents* events) {
    int cursor = state.cursor;
    const uint32_t prev = etch_id_index(id, 1u), next = etch_id_index(id, 2u);
    int step_month = 0;
    if (disabled) {
        if (etch_focused(prev) || etch_focused(next)) etch_request_focus(0u);
    } else {
        if (picked(prev) && cursor / 100 > spec.min_day / 100) step_month = -1;
        if (picked(next) && cursor / 100 < spec.max_day / 100) step_month = 1;
        if (etch_focused(etch_id_index(id, uint32_t(cursor)))) {
            int delta = int(etch_consume_key_pressed(SDLK_RIGHT, true)) - int(etch_consume_key_pressed(SDLK_LEFT, true));
            if (inlay_ui_effective_is_rtl(s)) delta = -delta;
            delta += 7 * (int(etch_consume_key_pressed(SDLK_DOWN, true)) - int(etch_consume_key_pressed(SDLK_UP, true)));
            step_month = int(etch_consume_key_pressed(SDLK_PAGEDOWN, true)) - int(etch_consume_key_pressed(SDLK_PAGEUP, true));
            if (delta) cursor = move_days(cursor, delta);
            focus_day |= delta != 0 || step_month != 0;
        }
        if (step_month) cursor = move_month(cursor, step_month);
    }
    cursor = std::clamp(cursor, spec.min_day, spec.max_day);
    const int first = cursor / 100 * 100 + 1;
    const int m = cursor / 100 % 100, year = cursor / 10000;
    const int days = month_length(year, m);
    if (popup_id && step_month && !focus_day) {
        if (state.selected.start / 100 == cursor / 100) cursor = state.selected.start;
        else if (state.selected.end / 100 == cursor / 100) cursor = state.selected.end;
        else {
            const int last = first + days - 1;
            for (int day = step_month > 0 ? first : last; day >= first && day <= last; day += step_month) {
                if (selectable(s, spec, day, day)) { cursor = day; break; }
            }
        }
    }
    state.cursor = cursor;
    const auto labels = inlay_ui_calendar_labels(s, m);
    const int week_start = spec.first_weekday >= 0 ? spec.first_weekday : labels.first_weekday;
    const int offset = (weekday(first) + 7 - week_start) % 7;
    const float row_height = etch_is_touch_density(s->etch) ? kTouchDayHeight : kDayHeight;
    auto head = etch_box_desc_default();
    head.width = etch_sizing_grow(0, 0);
    head.height = etch_sizing_fixed(row_height);
    head.align_y = ETCH_ALIGN_Y_CENTER;
    auto title = etch_box_desc_default();
    title.width = etch_sizing_grow(0, 0);
    title.height = head.height;
    title.align_y = ETCH_ALIGN_Y_CENTER;
    title.padding.left = 5;
    char* month_text = static_cast<char*>(etch_frame_arena_alloc(s->etch, labels.month.length + 8u, 1));
    EtchStr heading{};
    if (month_text) {
        if (labels.year_first) {
            const int prefix = std::snprintf(month_text, 8, "%04d年", year);
            std::memcpy(month_text + prefix, labels.month.chars, labels.month.length);
            heading = {month_text, uint32_t(prefix) + labels.month.length, false};
        } else {
            std::memcpy(month_text, labels.month.chars, labels.month.length);
            const int n = std::snprintf(month_text + labels.month.length, 7, " %04d", year);
            heading = {month_text, labels.month.length + uint32_t(n), false};
        }
    }
    etch_begin_box(&head);
    etch_begin_box(&title);
    text(heading, theme.text_primary, 17);
    etch_end_box();
    cell_label(prev, {}, etch_str_cstr("Previous month"), ETCH_A11Y_BUTTON, theme,
               etch_sizing_fixed(row_height), row_height, !disabled && first > spec.min_day, disabled || first <= spec.min_day, false, false,
               etch_builtin_icon(s->etch, ETCH_STR_LIT("chevron-left")));
    cell_label(next, {}, etch_str_cstr("Next month"), ETCH_A11Y_BUTTON, theme,
               etch_sizing_fixed(row_height), row_height, !disabled && first + days - 1 < spec.max_day, disabled || first + days - 1 >= spec.max_day, false, false,
               etch_builtin_icon(s->etch, ETCH_STR_LIT("chevron-right")));
    etch_end_box();

    auto grid = etch_box_desc_default();
    grid.id = id;
    grid.width = etch_sizing_grow(0, 0);
    grid.axis = ETCH_AXIS_COL;
    if (popup_id) {
        grid.height = etch_sizing_fit(row_height, 0);
        grid.scroll_y = grid.shrink_height = true;
        const float spare = std::max(0.f, etch_element_bounds(grid.id).h - row_height);
        grid.scroll_fade_px = std::min(spare * 0.5f, 12.f);

        const float grid_max = etch_scroll_max(grid.id).y;
        const bool focused = etch_focused(etch_id_index(id, uint32_t(cursor)));
        const float overflow = focused ? grid_max + etch_scroll_max(popup_id).y : 0.f;
        if (state.reveal_after_layout || (overflow > 0 && overflow != state.focused_overflow)) {
            if (grid_max > 0) {
                // A shorter month can clamp the offset after Etch recorded the old cell bounds.
                const float top = ((offset + cursor - first) / 7) * row_height;
                const float y = std::clamp(etch_scroll_offset(grid.id).y,
                                           top - (spare - grid.scroll_fade_px), top - grid.scroll_fade_px);
                etch_set_scroll_offset(grid.id, {0, y}, true);
            }
            etch_scroll_into_view(popup_id, grid.id, 0);
        }
        state.focused_overflow = overflow;
        state.reveal_after_layout = focus_day || step_month != 0;
        if (state.reveal_after_layout) etch_request_redraw(s->etch);
    }

    auto week = etch_box_desc_default();
    week.width = etch_sizing_grow(0, 0);
    week.height = etch_sizing_fixed(kWeekdayHeight);
    auto cell = etch_box_desc_default();
    cell.width = etch_sizing_grow(0, 0);
    cell.height = etch_sizing_grow(0, 0);
    cell.align_x = ETCH_ALIGN_X_CENTER;
    cell.align_y = ETCH_ALIGN_Y_CENTER;
    etch_begin_box(&week);
    for (int col = 0; col < 7; ++col) {
        etch_begin_box(&cell);
        text(labels.weekday[(week_start + col) % 7], theme.text_muted, 12);
        etch_end_box();
    }
    etch_end_box();
    etch_begin_box(&grid);
    semantics(id, ETCH_A11Y_GRID, heading, {}, disabled, 0, 0);
    int chosen = 0;
    week.height = etch_sizing_fixed(row_height);
    for (int base = 1 - offset; base <= days; base += 7) {
        week.id = etch_id_index(id, uint32_t(32 + base));
        etch_begin_box(&week);
        semantics(week.id, ETCH_A11Y_GROUP, {}, {}, disabled, 0, 0);
        for (int col = 0; col < 7; ++col) {
            const int d = base + col;
            if (d <= 0 || d > days) {
                auto blank = cell;
                blank.id = etch_id_index(week.id, uint32_t(col + 1));
                etch_begin_box(&blank);
                semantics(blank.id, ETCH_A11Y_GRID_CELL, {}, {}, true, 0, 0);
                etch_end_box();
                continue;
            }
            const int date = first + d - 1;
            const uint32_t cid = etch_id_index(id, uint32_t(date));
            const bool blocked = disabled || !selectable(s, spec, date, date);
            const bool endpoint = date == state.selected.start || date == state.selected.end;
            const bool selected = endpoint || (date > state.selected.start && date < state.selected.end);
            char n[16], iso[16];
            std::snprintf(n, sizeof(n), "%d", d);
            iso_day(date, iso);
            if (disabled && etch_focused(cid)) etch_request_focus(0u);
            cell_label(cid, etch_str_cstr(n), etch_str_cstr(iso), ETCH_A11Y_GRID_CELL, theme,
                       cell.width, row_height, !disabled && date == cursor, blocked, endpoint, selected);
            if (!disabled && focus_day && date == cursor) etch_request_focus(cid);
            else if (!focus_day && !disabled && etch_focused(cid)) state.cursor = date;
            if (!blocked && picked(cid)) { chosen = date; etch_request_focus(cid); }
        }
        etch_end_box();
    }
    etch_end_box();
    if (!chosen) return false;
    state.cursor = chosen;
    const bool finish_range = spec.range && state.selected.start && !state.selected.end;
    DateSelection selection{chosen, 0};
    if (finish_range) {
        selection = {std::min(chosen, state.selected.start), std::max(chosen, state.selected.start)};
        if (!selectable(s, spec, selection.start, selection.end)) return false;
    }
    state.selected = selection;
    char start[16];
    iso_day(selection.start, start);
    if (has_event(spec.change_action, spec.change_handler)) {
        EtchStr payload{};
        if (spec.range) {
            char json[64], end[16];
            iso_day(selection.end, end);
            if (selection.end) std::snprintf(json, sizeof(json), "{\"start\":\"%s\",\"end\":\"%s\"}", start, end);
            else std::snprintf(json, sizeof(json), "{\"start\":\"%s\",\"end\":null}", start);
            payload = inlay_ui_frame_text(s, etch_str_cstr(json));
        } else payload = inlay_ui_input_json(s->etch, start, 10u);
        queue_slice_event(s, events, spec.change_action, spec.change_handler, payload);
    }
    etch_request_redraw(s->etch);
    return !spec.range || finish_range;
}
} // namespace

void inlay_ui_draw_picker(InlaySurface* s, uint32_t index, uint32_t id, const EtchTheme& theme,
                          bool use_layer, WidgetEvents* events) {
    const auto& node = s->tree.nodes[index];
    const auto& st = s->tree.styles[index];
    const auto& spec = s->tree.picker_specs[st.ext_idx];
    bool created = false;
    const uint32_t slot = inlay_ui_lru_acquire_slot(s->picker_states, s->picker_state_count, s->picker_state_cap,
                                                   4, 32, s->desc.max_nodes, id, s->frame_counter, &created);
    if (slot == INLAY_UI_NONE) return;
    auto& state = s->picker_states[slot];
    if (!created && spec.controlled && spec.value.start && state.selected.start != spec.value.start)
        state.cursor = spec.value.start;
    if (created || spec.controlled) {
        state.selected = spec.value;
        state.minutes = spec.minutes;
    }
    if (node.kind == INLAY_UI_TIME_FIELD) {
        time_field(s, st, spec, state, theme, use_layer, events);
        return;
    }
    if (created) {
        state.cursor = spec.initial_month ? spec.initial_month : state.selected.start;
        if (!state.cursor) {
            SDL_Time now{};
            SDL_DateTime today{};
            if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &today, true))
                state.cursor = today.year * 10000 + today.month * 100 + today.day;
        }
    }
    // An uncontrolled value may have been chosen before availability changed.
    // In particular, every completion would otherwise include a blocked start.
    const auto selected = state.selected;
    const bool invalidated = !spec.controlled && selected.start &&
        !selectable(s, spec, selected.start, selected.end ? selected.end : selected.start);
    if (invalidated) state.selected = {};
    const int old_cursor = state.cursor;
    state.cursor = std::clamp(old_cursor, spec.min_day, spec.max_day);
    if (invalidated && !selectable(s, spec, state.cursor, state.cursor)) {
        // Move off a newly blocked selection once. Arrow keys can still visit
        // unavailable days to announce them during ordinary grid navigation.
        const int first = state.cursor / 100 * 100 + 1;
        const int last = first + month_length(first / 10000, first / 100 % 100) - 1;
        for (int day = first; day <= last; ++day) {
            if (selectable(s, spec, day, day)) { state.cursor = day; break; }
        }
    }
    const bool popup = node.kind == INLAY_UI_DATE_PICKER;
    const uint32_t panel_id = etch_id_index(id, 10);
    const uint32_t grid_id = etch_id_index(id, 11);
    const bool sheet = popup && (etch_is_touch_density(s->etch) || (s->last_view_width_px > 0 && s->last_view_width_px < 480));
    const bool restore_day = (state.cursor != old_cursor || (state.open && sheet != state.sheet_visible)) &&
                             etch_focused(etch_id_index(grid_id, uint32_t(old_cursor)));
    bool opened = false;
    auto panel = etch_box_desc_default();
    panel.width = etch_sizing_fixed(296);
    panel.height = etch_sizing_fit(0, 0);
    panel.padding = {10, 10, 10, 10};
    panel.axis = ETCH_AXIS_COL;
    panel.background = theme.bg_surface;
    panel.border_color = theme.border_subtle;
    panel.border_width = 1;
    panel.radius = etch_corners_all(12);
    bool sheet_was_open = false;
    if (popup) {
        const bool disabled = (st.flags & NfDisabled) != 0;
        const auto label = inlay_ui_slice(s, spec.label);
        char shown[48] = {};
        if (state.selected.start) {
            char start[16], end[16];
            iso_day(state.selected.start, start);
            if (state.selected.end) {
                iso_day(state.selected.end, end);
                std::snprintf(shown, sizeof(shown), "%s – %s", start, end);
            } else std::snprintf(shown, sizeof(shown), "%s", start);
        }
        const auto display = state.selected.start ? etch_str_cstr(shown) : label.length ? label : etch_str_cstr("Choose date");
        auto button = etch_box_desc_default();
        button.width = etch_sizing_fit(132, 0);
        button.height = etch_sizing_fixed(40);
        button.padding = {12, 12, 0, 0};
        button.align_y = ETCH_ALIGN_Y_CENTER;
        button.justify = ETCH_JUSTIFY_SPACE_BETWEEN;
        button.gap = 12;
        button.background = theme.bg_input;
        button.border_color = theme.border_input;
        button.border_width = 1;
        button.radius = etch_corners_all(8);
        if (disabled) {
            if (etch_focused(id)) etch_request_focus(0u);
            state.open = false;
        }
        button.focusable = !disabled;
        inlay_ui_populate_box_desc(s, st, theme, id, button, use_layer);
        if (!disabled && etch_keyboard_focus_visible(id)) { button.border_color = theme.focus_ring; button.border_width = 2; }
        etch_begin_box(&button);
        semantics(id, ETCH_A11Y_BUTTON, label.length ? label : display, display, disabled,
                  state.open ? uint32_t(ETCH_A11Y_STATE_EXPANDED) : 0u, kFocus | kPress);
        text(display, disabled ? theme.text_disabled : theme.text_primary, 14);
        picker_icon(etch_builtin_icon(s->etch, ETCH_STR_LIT("chevron-down")), theme.text_secondary);
        etch_end_box();
        if (disabled) {}
        else if (picked(id)) {
            state.open = !state.open;
            opened = state.open;
            if (opened && state.selected.start) state.cursor = state.selected.start;
        } else if (state.open && etch_should_close_popover(panel_id, id)) {
            state.open = false;
            inlay_ui_ext(s)->child_consumed_mask |= ConsumeEscape;
            etch_request_focus(id);
        }
        if (!state.open && !(sheet && state.sheet_visible)) return;
        const float fixed_height = panel.padding.top + panel.padding.bottom + kWeekdayHeight;
        if (sheet) {
            sheet_was_open = state.open;
            auto sd = etch_sheet_desc_default();
            sd.dismiss_on_backdrop = sd.dismiss_on_escape = true;
            sd.backdrop_color = theme.backdrop;
            sd.snap_count = 2;
            sd.snap_points[0] = 0;
            sd.snap_points[1] = 1;
            sd.id = panel_id;
            sd.edge = ETCH_SHEET_BOTTOM;
            sd.open = &state.open;
            const auto safe = etch_window_safe_area_insets(s->etch, nullptr);
            const float cell_height = etch_is_touch_density(s->etch) ? kTouchDayHeight : kDayHeight;
            // Handle, padding, weekday labels, header and at most six weeks.
            sd.extent_px = 24.f + fixed_height + 7.f * cell_height + safe.bottom;
            sd.top_inset_px = safe.top;
            sd.background = theme.bg_surface;
            sd.z_index = inlay_ui_floating_z(s, 200, 30, inlay_ui_get_cold(s, st));
            state.sheet_visible = etch_begin_sheet(&sd);
            if (sheet_was_open && !state.open) etch_request_focus(id);
            if (!state.sheet_visible) return;
            panel.height = etch_sizing_grow(0, 0);
            panel.scroll_y = true;
            panel.clip_children = true;
            panel.padding.bottom += safe.bottom;
            panel.padding.left += safe.left;
            panel.padding.right += safe.right;
            panel.width = etch_sizing_grow(0, 0);
            panel.border_width = 0;
            panel.id = etch_id_index(panel_id, 1);
        } else {
            state.sheet_visible = false;
            panel.id = panel_id;
            constexpr float viewport_insets = 12.f;
            const float vh = etch_element_bounds(inlay_ui_ext(s)->last_view_id).h;
            if (vh > viewport_insets) panel.height = etch_sizing_fit(0, vh - viewport_insets);
            panel.scroll_y = node.first_child != INLAY_UI_NONE || panel.height.max < fixed_height + 2.f * kDayHeight;
            panel.attach_to = ETCH_ATTACH_ELEMENT;
            panel.attach_element_id = id;
            panel.anchor_parent = ETCH_ANCHOR_BOTTOM_LEFT;
            panel.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            panel.floating_offset = {0, 4};
            panel.flip_on_overflow = true;
            panel.clamp_to_viewport = true;
            panel.z_index = inlay_ui_floating_z(s, 140, 30, inlay_ui_get_cold(s, st));
        }
    } else {
        if (spec.headless) { panel.background = {}; panel.border_width = 0; panel.padding = {}; }
        inlay_ui_populate_box_desc(s, st, theme, id, panel, use_layer);
        panel.axis = ETCH_AXIS_COL;
    }
    etch_begin_box(&panel);
    if (popup) semantics(panel.id, ETCH_A11Y_DIALOG, spec.label.len ? inlay_ui_slice(s, spec.label) : etch_str_cstr("Choose date"),
                         {}, false, sheet ? uint32_t(ETCH_A11Y_STATE_MODAL) : 0u, 0);
    const bool active = !popup || state.open;
    // The trigger stays actionable for immediate reopen, including the frame
    // after a day commits and when switching between popover and sheet.
    if (popup && active) etch_begin_focus_scope(id, true);
    const bool committed = draw_calendar(s, (st.flags & NfDisabled) || !active, spec, state,
                                         grid_id, popup ? panel.id : 0, theme, opened || restore_day, events);
    // Drawing nested pickers can grow the persistent state pool.
    const bool parent_col = s->draw_parent_col;
    s->draw_parent_col = true;
    for (uint32_t child = node.first_child; child != INLAY_UI_NONE; child = s->tree.nodes[child].next_sibling)
        inlay_ui_draw_node(s, child, panel.id, theme, events);
    s->draw_parent_col = parent_col;
    etch_end_box();
    if (popup) {
        if (active) etch_end_focus_scope();
        if (sheet) etch_end_sheet();
        if (committed) {
            s->picker_states[slot].open = false;
            etch_request_focus(id);
        } else if (s->picker_states[slot].open) {
            const int16_t dp_z = sheet ? inlay_ui_floating_z(s, 200, 30, inlay_ui_get_cold(s, st)) : panel.z_index;
            etch_register_overlay(panel_id, dp_z, true);
        }
    }
}
#endif


