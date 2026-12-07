#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

void inlay_ui_parse_widget_icon(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    const TextSlice icon = inlay_ui_string_slice_prop(s, props, "icon");
    if (icon.len) {
        if (auto* c = inlay_ui_ensure_cold(s, st)) {
            c->icon_name = icon;
            c->cflags2 |= Cf2HasIconName;
        }
    }
    uint32_t icon_id = 0u;
    if (inlay_ui_opt_uint_prop(s, props, "iconId", uint32_t(ETCH_INVALID_ICON - 1u), &icon_id)) {
        st.icon_id = static_cast<uint16_t>(icon_id);
        st.flags2 |= Nf2HasIcon;
    }
}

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

#include <algorithm>

namespace {

bool copy_terminal_lines(InlaySurface* s, JSValueConst lines_v, EtchStr* out_text) {
    uint32_t line_count = 0u;
    if (!read_array_length(s, lines_v, &line_count)) {
        return !JS_HasException(s->js);
    }
    if (line_count == 0u) return true;

    const uint32_t max_avail = s->desc.max_text_bytes - s->tree.text_used;
    if (line_count > max_avail + 1u) {
        JS_ThrowInternalError(s->js, "UI text capacity exceeded");
        return false;
    }
    char* scratch = nullptr;
    uint32_t scratch_len = 0u;
    uint32_t scratch_cap = 0u;
    bool ok = true;

    const auto push_bytes = [&](const char* data, size_t len) -> bool {
        if (len == 0u) return true;
        if (len > size_t(max_avail - scratch_len)) {
            JS_ThrowInternalError(s->js, "UI text capacity exceeded");
            return false;
        }
        const uint32_t need = scratch_len + static_cast<uint32_t>(len);
        if (!inlay_grow_pod(scratch, scratch_cap, need, 256u, max_avail)) {
            JS_ThrowInternalError(s->js, "UI text allocation failed");
            return false;
        }
        std::memcpy(scratch + scratch_len, data, len);
        scratch_len = need;
        return true;
    };

    for (uint32_t i = 0u; i < line_count && ok; ++i) {
        if ((i & 63u) == 0u && inlay_ui_check_watchdog(s)) {
            JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
            ok = false;
            break;
        }
        if (i > 0u) ok = push_bytes("\n", 1u);
        if (!ok) break;
        const JSValue lv = JS_GetPropertyUint32(s->js, lines_v, i);
        if (!JS_IsUndefined(lv) && !JS_IsNull(lv)) {
            size_t n = 0u;
            const char* cs = JS_ToCStringLen(s->js, &n, lv);
            if (cs) {
                ok = push_bytes(cs, n);
                JS_FreeCString(s->js, cs);
            } else {
                ok = false;
            }
        }
        JS_FreeValue(s->js, lv);
    }

    if (ok && scratch_len > 0u) {
        const JSValue joined = JS_NewStringLen(s->js, scratch, scratch_len);
        if (JS_IsException(joined)) {
            ok = false;
        } else {
            const TextSlice sl = inlay_ui_copy_text_slice(s, joined);
            JS_FreeValue(s->js, joined);
            if (JS_HasException(s->js)) {
                ok = false;
            } else {
                *out_text = inlay_ui_slice(s, sl);
            }
        }
    }

    SDL_free(scratch);
    return ok;
}

DocCacheEntry* find_or_add_doc_cache(InlaySurface* s, DocWidgetSpec& spec) noexcept {
    const uint32_t id = spec.path_id;
    if (spec.cache_index < s->doc_cache_count && s->doc_cache[spec.cache_index].element_id == id) {
        auto& entry = s->doc_cache[spec.cache_index];
        entry.last_used_frame = s->frame_counter;
        return &entry;
    }
    for (uint32_t i = 0u; i < s->doc_cache_count; ++i) {
        if (s->doc_cache[i].element_id == id) {
            spec.cache_index = i;
            s->doc_cache[i].last_used_frame = s->frame_counter;
            return &s->doc_cache[i];
        }
    }
    DocCacheEntry* entry = nullptr;
    const uint32_t limit = s->tree.doc_spec_count > kRetainedDocs ? s->tree.doc_spec_count : kRetainedDocs;
    if (s->doc_cache_count < limit) {
        if (!inlay_grow_pod(s->doc_cache, s->doc_cache_cap, s->doc_cache_count + 1u, 4u, limit))
            return nullptr;
        entry = &s->doc_cache[s->doc_cache_count++];
        *entry = {};
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->doc_cache_count; ++i) {
            if (s->doc_cache[i].last_used_frame < s->doc_cache[victim].last_used_frame)
                victim = i;
        }
        entry = &s->doc_cache[victim];
        if (entry->doc) {
            inlay_doc_destroy(entry->doc);
            entry->doc = nullptr;
        }
        *entry = {};
    }
    InlayDocConfig cfg = inlay_doc_config_default();
    cfg.initial_source_bytes = 256u;
    cfg.initial_blocks = 8u;
    ++s->stats.document_cache_misses;
    entry->doc = inlay_doc_create(s->etch, &cfg);
    if (!entry->doc) {
        *entry = s->doc_cache[--s->doc_cache_count];
        return nullptr;
    }
    inlay_ui_strings_copy(entry->doc->ui_strings, inlay_ui_ext(s)->ui_strings);
    entry->element_id = id;
    entry->spec_index = INLAY_UI_NONE;
    spec.cache_index = static_cast<uint32_t>(entry - s->doc_cache);
    entry->last_used_frame = s->frame_counter;
    return entry;
}

TermCacheEntry* find_or_add_term_cache(InlaySurface* s, uint32_t id) noexcept {
    for (uint32_t i = 0u; i < s->term_cache_count; ++i) {
        if (s->term_cache[i].element_id == id) {
            s->term_cache[i].last_used_frame = s->frame_counter;
            return &s->term_cache[i];
        }
    }
    TermCacheEntry* entry = nullptr;
    if (s->term_cache_count < kTermCacheCap) {
        if (!inlay_grow_pod(s->term_cache, s->term_cache_cap, s->term_cache_count + 1u, 4u, kTermCacheCap))
            return nullptr;
        entry = &s->term_cache[s->term_cache_count++];
        *entry = {};
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->term_cache_count; ++i) {
            if (s->term_cache[i].last_used_frame < s->term_cache[victim].last_used_frame)
                victim = i;
        }
        entry = &s->term_cache[victim];
        SDL_free(entry->cells);
        SDL_free(entry->source);
        *entry = {};
    }
    entry->element_id = id;
    entry->last_used_frame = s->frame_counter;
    return entry;
}

SkeletonPulseSlot* find_or_add_skeleton_cache(InlaySurface* s, uint32_t id) noexcept {
    for (uint32_t i = 0u; i < s->skeleton_cache_count; ++i) {
        if (s->skeleton_cache[i].element_id == id) {
            s->skeleton_cache[i].last_used_frame = s->frame_counter;
            return &s->skeleton_cache[i];
        }
    }
    SkeletonPulseSlot* entry = nullptr;
    if (s->skeleton_cache_count < kSkeletonCacheCap) {
        if (!inlay_grow_pod(s->skeleton_cache, s->skeleton_cache_cap,
                            s->skeleton_cache_count + 1u, 8u, kSkeletonCacheCap))
            return nullptr;
        entry = &s->skeleton_cache[s->skeleton_cache_count++];
        *entry = {};
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->skeleton_cache_count; ++i) {
            if (s->skeleton_cache[i].last_used_frame < s->skeleton_cache[victim].last_used_frame)
                victim = i;
        }
        entry = &s->skeleton_cache[victim];
        *entry = {};
    }
    entry->element_id = id;
    entry->last_used_frame = s->frame_counter;
    return entry;
}

float eval_skeleton_pulse(InlaySurface* s, uint32_t element_id) noexcept {
    SkeletonPulseSlot* slot = find_or_add_skeleton_cache(s, element_id);
    if (!slot) return 0.35f;
    const uint32_t tween_id = etch_id_index(element_id, 0x5CE1u);
    const EtchEasingSpec ease = etch_easing_in_out();
    constexpr float kHalfPeriodSec = 0.92f;

    if (!slot->initialized) {
        slot->initialized = true;
        (void)etch_tween(tween_id, 0.0f, kHalfPeriodSec, ease, 0.0f);
        const float probe = etch_tween(tween_id, 1.0f, kHalfPeriodSec, ease, 0.0f);
        slot->reduced = (probe > 0.5f);
        slot->target = slot->reduced ? 0.35f : 1.0f;
        return slot->reduced ? 0.35f : probe;
    }
    if (slot->reduced) {
        return 0.35f;
    }
    float val = etch_tween(tween_id, slot->target, kHalfPeriodSec, ease, 0.0f);
    if (slot->target > 0.5f && val >= 0.995f) {
        slot->target = 0.0f;
        val = etch_tween(tween_id, 0.0f, kHalfPeriodSec, ease, 0.0f);
    } else if (slot->target < 0.5f && val <= 0.005f) {
        slot->target = 1.0f;
        val = etch_tween(tween_id, 1.0f, kHalfPeriodSec, ease, 0.0f);
    }
    return std::fmin(1.0f, std::fmax(0.0f, val));
}

// ============================================================================
// ANSI SGR + UTF-8 Terminal Parser
// ============================================================================

uint8_t term_codepoint_width(uint32_t cp) noexcept {
    // Zero-width combining marks and format characters.
    if ((cp >= 0x0300u && cp <= 0x036Fu) ||
        (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
        (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
        (cp >= 0x200Bu && cp <= 0x200Fu) ||
        (cp >= 0x20D0u && cp <= 0x20FFu) ||
        (cp >= 0xFE00u && cp <= 0xFE0Fu) ||
        (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
        cp == 0xFEFFu) {
        return 0u;
    }
    // East Asian Wide / Fullwidth + Emoji blocks.
    if ((cp >= 0x1100u && cp <= 0x115Fu) ||
        cp == 0x2329u || cp == 0x232Au ||
        (cp >= 0x2E80u && cp <= 0xA4CFu && cp != 0x303Fu) ||
        (cp >= 0xAC00u && cp <= 0xD7A3u) ||
        (cp >= 0xF900u && cp <= 0xFAFFu) ||
        (cp >= 0xFE10u && cp <= 0xFE19u) ||
        (cp >= 0xFE30u && cp <= 0xFE6Fu) ||
        (cp >= 0xFF00u && cp <= 0xFF60u) ||
        (cp >= 0xFFE0u && cp <= 0xFFE6u) ||
        (cp >= 0x1F300u && cp <= 0x1FAFFu) ||
        (cp >= 0x20000u && cp <= 0x3FFFDu)) {
        return 2u;
    }
    return 1u;
}

void parse_terminal_ansi(TermCacheEntry* entry, EtchStr text, uint32_t start) noexcept {
    const uint32_t cols = entry->cols, rows = entry->rows;
    const uint32_t total = cols * rows;
    const EtchTerminalCell blank = etch_terminal_cell_default();
    auto* const cells = entry->cells;
    if (!start) std::fill_n(cells, total, blank);
    uint32_t top = 0u;
    uint32_t col = start ? entry->cursor_col : 0u;
    uint32_t row = start ? entry->cursor_row : 0u;
    auto* line = cells + row * cols;
    const auto next_line = [&]() noexcept {
        col = 0u;
        if (row + 1u < rows) {
            ++row;
            line += cols;
        } else {
            line = cells + top;
            std::fill_n(line, cols, blank);
            top += cols;
            if (top == total) top = 0u;
        }
    };
    const EtchTerminalColor default_color = {ETCH_TERMINAL_DEFAULT, 0u};
    EtchTerminalColor fg = start ? entry->foreground : default_color;
    EtchTerminalColor bg = start ? entry->background : default_color;
    bool bold = start && entry->bold;
    bool underline = start && entry->underline;
    bool inverse = start && entry->inverse;
    const char* src = text.chars ? text.chars : "";
    const size_t len = text.length;
    size_t pos = start;
    size_t resume = len;

    while (pos < len) {
        const uint8_t b = static_cast<uint8_t>(src[pos]);
        if (b == 0x1Bu && pos + 1u < len && src[pos + 1u] == ']') {
            // Skip OSC sequence (ESC ] ... BEL or ESC \) cleanly without leaking bytes.
            const size_t escape = pos;
            pos += 2u;
            resume = escape;
            while (pos < len) {
                const uint8_t c = static_cast<uint8_t>(src[pos++]);
                if (c == 0x07u) {
                    resume = len;
                    break;
                }
                if (c == 0x1Bu && pos < len && src[pos] == '\\') {
                    ++pos;
                    resume = len;
                    break;
                }
            }
            continue;
        }
        if (b == 0x1Bu && pos + 1u < len && src[pos + 1u] == '[') {
            const size_t escape = pos;
            pos += 2u;
            uint32_t params[16] = {};
            uint32_t param_count = 0u;
            uint32_t cur = 0u;
            bool in_num = false;
            char final_ch = '\0';

            while (pos < len) {
                const uint8_t c = static_cast<uint8_t>(src[pos++]);
                if (c >= '0' && c <= '9') {
                    cur = cur * 10u + uint32_t(c - '0');
                    if (cur > 65535u) cur = 65535u;
                    in_num = true;
                } else if (c == ';' || c == ':') {
                    if (param_count < 16u) params[param_count++] = in_num ? cur : 0u;
                    cur = 0u;
                    in_num = false;
                } else if (c >= 0x40u && c <= 0x7Eu) {
                    if (in_num || param_count > 0u) {
                        if (param_count < 16u) params[param_count++] = in_num ? cur : 0u;
                    }
                    final_ch = static_cast<char>(c);
                    break;
                }
            }

            if (!final_ch) {
                resume = escape;
            } else if (final_ch == 'm') {
                if (param_count == 0u) {
                    params[0] = 0u;
                    param_count = 1u;
                }
                for (uint32_t pi = 0u; pi < param_count; ++pi) {
                    const uint32_t p = params[pi];
                    if (p == 0u) {
                        fg = {ETCH_TERMINAL_DEFAULT, 0u};
                        bg = {ETCH_TERMINAL_DEFAULT, 0u};
                        bold = false;
                        underline = false;
                        inverse = false;
                    } else if (p == 1u) {
                        bold = true;
                    } else if (p == 4u) {
                        underline = true;
                    } else if (p == 7u) {
                        inverse = true;
                    } else if (p == 22u) {
                        bold = false;
                    } else if (p == 24u) {
                        underline = false;
                    } else if (p == 27u) {
                        inverse = false;
                    } else if (p >= 30u && p <= 37u) {
                        fg = {ETCH_TERMINAL_ANSI16, p - 30u};
                    } else if (p == 39u) {
                        fg = {ETCH_TERMINAL_DEFAULT, 0u};
                    } else if (p >= 40u && p <= 47u) {
                        bg = {ETCH_TERMINAL_ANSI16, p - 40u};
                    } else if (p == 49u) {
                        bg = {ETCH_TERMINAL_DEFAULT, 0u};
                    } else if (p >= 90u && p <= 97u) {
                        fg = {ETCH_TERMINAL_ANSI16, 8u + (p - 90u)};
                    } else if (p >= 100u && p <= 107u) {
                        bg = {ETCH_TERMINAL_ANSI16, 8u + (p - 100u)};
                    } else if ((p == 38u || p == 48u) && pi + 1u < param_count) {
                        EtchTerminalColor* target = (p == 38u) ? &fg : &bg;
                        const uint32_t mode = params[pi + 1u];
                        if (mode == 5u && pi + 2u < param_count) {
                            *target = {ETCH_TERMINAL_ANSI256, params[pi + 2u] & 255u};
                            pi += 2u;
                        } else if (mode == 2u && pi + 4u < param_count) {
                            const uint32_t r = params[pi + 2u] & 255u;
                            const uint32_t g = params[pi + 3u] & 255u;
                            const uint32_t bl = params[pi + 4u] & 255u;
                            *target = {ETCH_TERMINAL_TRUE_COLOR, (r << 16) | (g << 8) | bl};
                            pi += 4u;
                        }
                    }
                }
            } else if (final_ch == 'K') {
                // Erase from cursor to end of line.
                std::fill_n(line + col, cols - col, blank);
            } else if (final_ch == 'J' && param_count > 0u && params[0] == 2u) {
                std::fill_n(cells, total, blank);
                top = 0u;
                line = cells;
                col = 0u;
                row = 0u;
            }
            continue;
        }
        if (b == '\r') {
            col = 0u;
            ++pos;
            continue;
        }
        if (b == '\n') {
            next_line();
            ++pos;
            continue;
        }
        if (b == '\t') {
            uint32_t next_tab = (col + 8u) & ~7u;
            if (next_tab > cols) next_tab = cols;
            while (col < next_tab) {
                line[col] = {' ', fg, bg, 1u, bold, underline, inverse,
                    false, false, false, {}, {}, 0u, nullptr, 0u};
                ++col;
            }
            ++pos;
            continue;
        }
        if (b < 0x20u || b == 0x7Fu) {
            if (b == 0x1Bu && pos + 1u == len) resume = pos;
            ++pos;
            continue;
        }

        const uint32_t cp = inlay_utf8_next(src, len, &pos);
        uint8_t w = term_codepoint_width(cp);
        if (w == 0u) continue;
        if (w == 2u && cols == 1u) w = 1u;

        if (col + w > cols) next_line();
        line[col] = {cp, fg, bg, w, bold, underline, inverse,
            false, false, false, {}, {}, 0u, nullptr, 0u};
        if (w == 2u) {
            line[col + 1u] = line[col];
            line[col + 1u].codepoint = ' ';
            line[col + 1u].width = 0u;
        }
        col += w;
    }

    if (resume == len) {
        size_t tail = len;
        while (tail > start && len - tail < 3u && (static_cast<uint8_t>(src[tail - 1u]) & 0xC0u) == 0x80u) --tail;
        if (tail > start) {
            const uint8_t lead = static_cast<uint8_t>(src[tail - 1u]);
            if (lead >= 0xC2u && lead <= 0xF4u) {
                const uint32_t width = lead < 0xE0u ? 2u : lead < 0xF0u ? 3u : 4u;
                // A truncated character can already have painted replacement cells.
                if (len - tail + 1u < width) resume = 0u;
            }
        }
    }
    // Etch consumes a contiguous grid in logical row order.
    if (top) std::rotate(cells, cells + top, cells + total);
    entry->cursor_col = col;
    entry->cursor_row = row;
    entry->foreground = fg;
    entry->background = bg;
    entry->bold = bold;
    entry->underline = underline;
    entry->inverse = inverse;
    entry->resume_offset = static_cast<uint32_t>(resume);
}

bool update_terminal_ansi(InlaySurface* s, TermCacheEntry* entry, EtchStr text,
                          uint32_t cols, uint32_t rows, uint32_t spec_index) noexcept {
    const bool same_grid = entry->cols == cols && entry->rows == rows;
    if (same_grid && entry->revision == s->tree_revision && entry->spec_index == spec_index) return true;
    const bool same_prefix = entry->source_len && entry->source_len <= text.length &&
        std::memcmp(entry->source, text.chars, entry->source_len) == 0;
    const uint32_t prefix = same_prefix ? entry->source_len : 0u;
    if (!same_grid || !same_prefix || prefix != text.length) {
        const uint32_t total = cols * rows;
        if (!inlay_grow_pod(entry->cells, entry->cell_cap, total, total, 512u * 512u)) return false;
        entry->cols = cols;
        entry->rows = rows;
        parse_terminal_ansi(entry, text, same_grid && same_prefix ? entry->resume_offset : 0u);
    }
    if (text.length > entry->source_cap) {
        uint32_t budget = s->desc.max_text_bytes;
        for (uint32_t i = 0u; i < s->term_cache_count; ++i) {
            const auto& other = s->term_cache[i];
            if (&other != entry) budget -= other.source_cap;
        }
        constexpr uint32_t init_source_bytes = 1024u;
        inlay_grow_pod(entry->source, entry->source_cap, text.length, init_source_bytes, budget);
    }
    entry->source_len = text.length <= entry->source_cap ? text.length : 0u;
    if (entry->source_len > prefix) std::memcpy(entry->source + prefix, text.chars + prefix, entry->source_len - prefix);
    entry->revision = s->tree_revision;
    entry->spec_index = spec_index;
    return true;
}

// ============================================================================
// UTF-8 Helper for Avatar Initials
// ============================================================================

uint32_t encode_utf8_cp(uint32_t cp, char* out) noexcept {
    if (cp >= 'a' && cp <= 'z') cp -= 32u;
    if (cp < 0x80u) {
        out[0] = static_cast<char>(cp);
        return 1u;
    }
    if (cp < 0x800u) {
        out[0] = static_cast<char>(0xC0u | (cp >> 6));
        out[1] = static_cast<char>(0x80u | (cp & 0x3Fu));
        return 2u;
    }
    if (cp < 0x10000u) {
        out[0] = static_cast<char>(0xE0u | (cp >> 12));
        out[1] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = static_cast<char>(0x80u | (cp & 0x3Fu));
        return 3u;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = static_cast<char>(0xF0u | (cp >> 18));
        out[1] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = static_cast<char>(0x80u | (cp & 0x3Fu));
        return 4u;
    }
    return 0u;
}

uint32_t extract_avatar_initials(EtchStr explicit_init, EtchStr name, char out_buf[12], uint32_t* out_cp_count) noexcept {
    uint32_t cps[2] = {};
    uint32_t count = 0u;
    if (explicit_init.chars && explicit_init.length > 0u) {
        size_t pos = 0u;
        while (pos < explicit_init.length && count < 2u) {
            const uint32_t cp = inlay_utf8_next(explicit_init.chars, explicit_init.length, &pos);
            if (cp > 0x20u && cp != 0xFFFDu) cps[count++] = cp;
        }
    } else if (name.chars && name.length > 0u) {
        size_t pos = 0u;
        bool in_word = false;
        uint32_t first_cp = 0u;
        uint32_t last_word_cp = 0u;
        uint32_t word_count = 0u;
        while (pos < name.length) {
            const uint32_t cp = inlay_utf8_next(name.chars, name.length, &pos);
            const bool is_sep = (cp <= 0x20u || cp == '-' || cp == '_' || cp == '.');
            if (is_sep) {
                in_word = false;
            } else if (!in_word) {
                in_word = true;
                if (word_count == 0u) first_cp = cp;
                else last_word_cp = cp;
                ++word_count;
            }
        }
        if (word_count >= 1u) cps[count++] = first_cp;
        if (word_count >= 2u) cps[count++] = last_word_cp;
    }
    if (count == 0u) {
        out_buf[0] = '?';
        *out_cp_count = 1u;
        return 1u;
    }
    uint32_t bytes = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        bytes += encode_utf8_cp(cps[i], out_buf + bytes);
    }
    *out_cp_count = count;
    return bytes;
}

static void rgb_to_hsv(EtchColor c, float* out_h, float* out_s, float* out_v) noexcept {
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

static EtchColor hsv_to_rgb(float h, float s, float v) noexcept {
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

bool parse_choice_items(InlaySurface* s, JSValueConst arr, uint32_t* out_off, uint32_t* out_cnt) {
    *out_off = 0u;
    *out_cnt = 0u;
    if (!JS_IsArray(arr)) return true;
    uint32_t raw_len = 0u;
    if (!read_array_length(s, arr, &raw_len) || raw_len == 0u) return true;
    const uint32_t count = raw_len > 4096u ? 4096u : raw_len;
    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.choice_items, s->tree.choice_item_count,
                                             s->tree.choice_item_cap, count, 4096u);
    if (off == INLAY_UI_NONE) return false;
    for (uint32_t i = 0u; i < count; ++i) {
        ChoiceItemSpec item = {};
        item.icon_id = uint16_t(ETCH_INVALID_ICON);
        const JSValue iv = JS_GetPropertyUint32(s->js, arr, i);
        if (JS_IsObject(iv) && !JS_IsNull(iv)) {
            item.label = inlay_ui_string_slice_prop(s, iv, "label");
            if (!item.label.len && !JS_HasException(s->js)) item.label = inlay_ui_string_slice_prop(s, iv, "text");
            if (!JS_HasException(s->js)) item.value = inlay_ui_string_slice_prop(s, iv, "value");
            if (!item.value.len) item.value = item.label;
            if (!item.label.len) item.label = item.value;
            if (!JS_HasException(s->js)) item.description = inlay_ui_string_slice_prop(s, iv, "description");
            item.disabled = inlay_ui_bool_prop(s, iv, "disabled");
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
    *out_off = off;
    *out_cnt = count;
    return true;
}

void free_diff_cache_entry(DiffViewCacheEntry& e) noexcept {
    if (e.left_buf) { etch_destroy_text_buffer(e.left_buf); e.left_buf = nullptr; }
    if (e.right_buf) { etch_destroy_text_buffer(e.right_buf); e.right_buf = nullptr; }
    if (e.unified_buf) { etch_destroy_text_buffer(e.unified_buf); e.unified_buf = nullptr; }
    SDL_free(e.left_meta);    e.left_meta = nullptr;
    SDL_free(e.right_meta);   e.right_meta = nullptr;
    SDL_free(e.unified_meta); e.unified_meta = nullptr;
    SDL_free(e.left_hls);     e.left_hls = nullptr;     e.left_hl_count = 0u;
    SDL_free(e.right_hls);    e.right_hls = nullptr;    e.right_hl_count = 0u;
    SDL_free(e.unified_hls);  e.unified_hls = nullptr;  e.unified_hl_count = 0u;
    SDL_free(e.markers);      e.markers = nullptr;      e.marker_count = 0u;
    SDL_free(e.folds);        e.folds = nullptr;        e.fold_count = 0u;
    SDL_free(e.hunks);        e.hunks = nullptr;        e.hunk_count = 0u;
    e.active_hunk = 0u;
    e.split_line_count = 0u;
    e.unified_line_count = 0u;
    e.added_lines = 0u;
    e.removed_lines = 0u;
}

void build_diff_cache(DiffViewCacheEntry& ce, EtchStr old_text, EtchStr new_text,
                      const DiffViewSpec& spec, bool dark) {
    free_diff_cache_entry(ce);
    struct LineView { const char* ptr; uint32_t len; uint64_t hash; };
    auto split_lines = [](EtchStr txt, LineView*& out_arr, uint32_t& out_cnt) {
        out_arr = nullptr; out_cnt = 0u;
        if (!txt.chars || txt.length == 0u) return;
        uint32_t lines = 1u;
        for (uint32_t i = 0u; i < txt.length; ++i) {
            if (txt.chars[i] == '\n') ++lines;
        }
        out_arr = static_cast<LineView*>(SDL_malloc(size_t(lines) * sizeof(LineView)));
        if (!out_arr) return;
        uint32_t s = 0u, idx = 0u;
        for (uint32_t i = 0u; i <= txt.length; ++i) {
            if (i == txt.length || txt.chars[i] == '\n') {
                uint32_t e = i;
                if (e > s && txt.chars[e - 1u] == '\r') --e;
                const uint32_t ln = e - s;
                out_arr[idx++] = {txt.chars + s, ln, inlay_fnv1a_64(txt.chars + s, ln)};
                s = i + 1u;
            }
        }
        out_cnt = idx;
    };
    LineView* old_l = nullptr; uint32_t n_old = 0u;
    LineView* new_l = nullptr; uint32_t n_new = 0u;
    split_lines(old_text, old_l, n_old);
    split_lines(new_text, new_l, n_new);

    auto line_eq = [](const LineView& a, const LineView& b) noexcept -> bool {
        return a.hash == b.hash && a.len == b.len && (a.len == 0u || std::memcmp(a.ptr, b.ptr, a.len) == 0);
    };

    struct DiffOp { int8_t op; uint32_t oi; uint32_t ni; };
    const uint32_t max_ops = n_old + n_new + 4u;
    auto* ops = static_cast<DiffOp*>(SDL_malloc(size_t(max_ops) * sizeof(DiffOp)));
    uint32_t op_cnt = 0u;
    if (ops) {
        uint32_t pref = 0u;
        while (pref < n_old && pref < n_new && line_eq(old_l[pref], new_l[pref])) ++pref;
        uint32_t suff = 0u;
        while (suff < (n_old - pref) && suff < (n_new - pref) &&
               line_eq(old_l[n_old - 1u - suff], new_l[n_new - 1u - suff])) ++suff;

        for (uint32_t i = 0u; i < pref; ++i) ops[op_cnt++] = {0, i, i};

        const uint32_t mo = n_old - pref - suff;
        const uint32_t mn = n_new - pref - suff;
        if (mo == 0u) {
            for (uint32_t j = 0u; j < mn; ++j) ops[op_cnt++] = {1, 0u, pref + j};
        } else if (mn == 0u) {
            for (uint32_t i = 0u; i < mo; ++i) ops[op_cnt++] = {-1, pref + i, 0u};
        } else if (uint64_t(mo) * uint64_t(mn) <= 262144ull) {
            const uint32_t stride = mn + 1u;
            auto* dp = static_cast<uint16_t*>(SDL_calloc(size_t(mo + 1u) * size_t(stride), sizeof(uint16_t)));
            if (dp) {
                for (uint32_t i = mo; i-- > 0u;) {
                    for (uint32_t j = mn; j-- > 0u;) {
                        if (line_eq(old_l[pref + i], new_l[pref + j])) {
                            dp[i * stride + j] = uint16_t(dp[(i + 1u) * stride + (j + 1u)] + 1u);
                        } else {
                            const uint16_t d1 = dp[(i + 1u) * stride + j];
                            const uint16_t d2 = dp[i * stride + (j + 1u)];
                            dp[i * stride + j] = d1 >= d2 ? d1 : d2;
                        }
                    }
                }
                uint32_t i = 0u, j = 0u;
                while (i < mo || j < mn) {
                    if (i < mo && j < mn && line_eq(old_l[pref + i], new_l[pref + j])) {
                        ops[op_cnt++] = {0, pref + i, pref + j}; ++i; ++j;
                    } else if (j < mn && (i == mo || dp[i * stride + (j + 1u)] > dp[(i + 1u) * stride + j])) {
                        ops[op_cnt++] = {1, 0u, pref + j}; ++j;
                    } else {
                        ops[op_cnt++] = {-1, pref + i, 0u}; ++i;
                    }
                }
                SDL_free(dp);
            }
        } else {
            uint32_t i = 0u, j = 0u;
            while (i < mo || j < mn) {
                if (i < mo && j < mn && line_eq(old_l[pref + i], new_l[pref + j])) {
                    ops[op_cnt++] = {0, pref + i, pref + j}; ++i; ++j;
                } else {
                    bool matched = false;
                    for (uint32_t k = 1u; k <= 32u && !matched; ++k) {
                        if (i + k < mo && j < mn && line_eq(old_l[pref + i + k], new_l[pref + j])) {
                            for (uint32_t t = 0u; t < k; ++t) ops[op_cnt++] = {-1, pref + i + t, 0u};
                            i += k; matched = true;
                        } else if (j + k < mn && i < mo && line_eq(old_l[pref + i], new_l[pref + j + k])) {
                            for (uint32_t t = 0u; t < k; ++t) ops[op_cnt++] = {1, 0u, pref + j + t};
                            j += k; matched = true;
                        }
                    }
                    if (!matched) {
                        if (i < mo) ops[op_cnt++] = {-1, pref + i++, 0u};
                        if (j < mn) ops[op_cnt++] = {1, 0u, pref + j++};
                    }
                }
            }
        }
        for (uint32_t i = 0u; i < suff; ++i) {
            ops[op_cnt++] = {0, n_old - suff + i, n_new - suff + i};
        }
    }

    struct StrBuf {
        char* data = nullptr; uint32_t len = 0u; uint32_t cap = 0u;
        void push(const char* p, uint32_t n) {
            if (n == 0u) return;
            if (!inlay_grow_pod(data, cap, len + n + 1u, 256u, 8u * 1024u * 1024u)) return;
            std::memcpy(data + len, p, n);
            len += n;
            data[len] = '\0';
        }
        void push_line(const char* p, uint32_t n, bool has_prev) {
            if (has_prev) push("\n", 1u);
            if (n > 0u) push(p, n);
        }
    };

    const EtchColor word_del_bg = dark ? etch_rgba8(239, 68, 68, 95) : etch_rgba8(220, 38, 38, 62);
    const EtchColor word_add_bg = dark ? etch_rgba8(34, 197, 94, 92) : etch_rgba8(22, 163, 74, 58);
    const EtchColor ov_del_col = dark ? etch_rgba8(248, 113, 113, 210) : etch_rgba8(220, 38, 38, 195);
    const EtchColor ov_add_col = dark ? etch_rgba8(74, 222, 128, 210) : etch_rgba8(22, 163, 74, 195);

    auto push_hl = [](EtchCodeInlineHighlight*& arr, uint32_t& cnt, uint32_t& cap,
                      uint32_t line, uint32_t sc, uint32_t ec, EtchColor bg) {
        if (ec <= sc) return;
        if (!inlay_grow_pod(arr, cap, cnt + 1u, 16u, 16384u)) return;
        EtchCodeInlineHighlight h = etch_code_inline_highlight_default();
        h.line_index = line;
        h.start_col_byte = sc;
        h.end_col_byte = ec;
        h.background = bg;
        h.radius_px = 2.f;
        arr[cnt++] = h;
    };
    auto push_marker = [](EtchCodeOverviewMarker*& arr, uint32_t& cnt, uint32_t& cap,
                          uint32_t line, EtchColor col, uint8_t lane) {
        if (!inlay_grow_pod(arr, cap, cnt + 1u, 16u, 16384u)) return;
        EtchCodeOverviewMarker m = etch_code_overview_marker_default();
        m.line_index = line;
        m.color = col;
        m.lane = lane;
        arr[cnt++] = m;
    };

    uint32_t left_hl_cap = 0u, right_hl_cap = 0u, uni_hl_cap = 0u, mk_cap = 0u, hunk_cap = 0u;
    uint32_t split_cap = 0u, uni_cap = 0u;
    auto grow_split_meta = [&](uint32_t need) noexcept -> bool {
        if (need <= split_cap && ce.left_meta && ce.right_meta) return true;
        uint32_t next_cap = split_cap;
        if (!inlay_grow_pod(ce.left_meta, next_cap, need, 32u, 262144u)) return false;
        auto* rm = static_cast<DiffLineMeta*>(SDL_realloc(ce.right_meta, size_t(next_cap) * sizeof(DiffLineMeta)));
        if (!rm) return false;
        ce.right_meta = rm;
        split_cap = next_cap;
        return true;
    };
    auto utf8_word_diff_bounds = [](const LineView& dl, const LineView& al, uint32_t* out_cp, uint32_t* out_cs) noexcept {
        uint32_t cp = 0u;
        while (cp < dl.len && cp < al.len && dl.ptr[cp] == al.ptr[cp]) ++cp;
        while (cp > 0u &&
               ((cp < dl.len && (static_cast<unsigned char>(dl.ptr[cp]) & 0xC0u) == 0x80u) ||
                (cp < al.len && (static_cast<unsigned char>(al.ptr[cp]) & 0xC0u) == 0x80u))) {
            --cp;
        }
        uint32_t cs = 0u;
        while (cs < (dl.len - cp) && cs < (al.len - cp) &&
               dl.ptr[dl.len - 1u - cs] == al.ptr[al.len - 1u - cs]) {
            ++cs;
        }
        while (cs > 0u &&
               (((static_cast<unsigned char>(dl.ptr[dl.len - cs]) & 0xC0u) == 0x80u) ||
                ((static_cast<unsigned char>(al.ptr[al.len - cs]) & 0xC0u) == 0x80u))) {
            --cs;
        }
        *out_cp = cp;
        *out_cs = cs;
    };

    StrBuf lb, rb, ub;
    uint32_t p = 0u;
    while (p < op_cnt) {
        if (ops[p].op == 0) {
            const auto& lv = old_l[ops[p].oi];
            const uint32_t si = ce.split_line_count;
            if (grow_split_meta(si + 1u)) {
                ce.left_meta[si] = {0, ops[p].oi + 1u};
                ce.right_meta[si] = {0, ops[p].ni + 1u};
                lb.push_line(lv.ptr, lv.len, si > 0u);
                rb.push_line(lv.ptr, lv.len, si > 0u);
                ++ce.split_line_count;
            }
            const uint32_t ui = ce.unified_line_count;
            if (inlay_grow_pod(ce.unified_meta, uni_cap, ui + 1u, 32u, 262144u)) {
                ce.unified_meta[ui] = {0, ops[p].ni + 1u};
                ub.push_line(lv.ptr, lv.len, ui > 0u);
                ++ce.unified_line_count;
            }
            ++p;
            continue;
        }
        uint32_t del_start = p;
        while (p < op_cnt && ops[p].op == -1) ++p;
        uint32_t del_end = p;
        uint32_t add_start = p;
        while (p < op_cnt && ops[p].op == 1) ++p;
        uint32_t add_end = p;
        const uint32_t dc = del_end - del_start;
        const uint32_t ac = add_end - add_start;
        ce.removed_lines += dc;
        ce.added_lines += ac;
        const uint32_t rows = dc > ac ? dc : ac;
        const uint32_t hunk_split_start = ce.split_line_count;
        const uint32_t hunk_uni_start = ce.unified_line_count;
        const uint32_t hunk_old_start = (dc > 0u) ? (ops[del_start].oi + 1u)
            : ((del_start > 0u && ops[del_start - 1u].op == 0) ? (ops[del_start - 1u].oi + 2u) : 1u);
        const uint32_t hunk_new_start = (ac > 0u) ? (ops[add_start].ni + 1u)
            : ((del_start > 0u && ops[del_start - 1u].op == 0) ? (ops[del_start - 1u].ni + 2u) : 1u);

        for (uint32_t r = 0u; r < rows; ++r) {
            const uint32_t si = ce.split_line_count;
            if (!grow_split_meta(si + 1u)) break;
            if (r < dc) {
                const auto& dl = old_l[ops[del_start + r].oi];
                ce.left_meta[si] = {-1, ops[del_start + r].oi + 1u};
                lb.push_line(dl.ptr, dl.len, si > 0u);
                if (spec.mode == 0u) push_marker(ce.markers, ce.marker_count, mk_cap, si, ov_del_col, 0u);
            } else {
                ce.left_meta[si] = {2, 0u};
                lb.push_line("", 0u, si > 0u);
            }
            if (r < ac) {
                const auto& al = new_l[ops[add_start + r].ni];
                ce.right_meta[si] = {1, ops[add_start + r].ni + 1u};
                rb.push_line(al.ptr, al.len, si > 0u);
                if (spec.mode == 0u) push_marker(ce.markers, ce.marker_count, mk_cap, si, ov_add_col, 1u);
            } else {
                ce.right_meta[si] = {2, 0u};
                rb.push_line("", 0u, si > 0u);
            }
            if (spec.word_diff && r < dc && r < ac) {
                const auto& dl = old_l[ops[del_start + r].oi];
                const auto& al = new_l[ops[add_start + r].ni];
                uint32_t cp = 0u, cs = 0u;
                utf8_word_diff_bounds(dl, al, &cp, &cs);
                if (dl.len > cp + cs) push_hl(ce.left_hls, ce.left_hl_count, left_hl_cap, si, cp, dl.len - cs, word_del_bg);
                if (al.len > cp + cs) push_hl(ce.right_hls, ce.right_hl_count, right_hl_cap, si, cp, al.len - cs, word_add_bg);
            }
            ++ce.split_line_count;
        }

        const uint32_t uni_del_base = ce.unified_line_count;
        for (uint32_t r = 0u; r < dc; ++r) {
            const uint32_t ui = ce.unified_line_count;
            if (!inlay_grow_pod(ce.unified_meta, uni_cap, ui + 1u, 32u, 262144u)) break;
            const auto& dl = old_l[ops[del_start + r].oi];
            ce.unified_meta[ui] = {-1, ops[del_start + r].oi + 1u};
            ub.push_line(dl.ptr, dl.len, ui > 0u);
            if (spec.mode == 1u) push_marker(ce.markers, ce.marker_count, mk_cap, ui, ov_del_col, 0u);
            ++ce.unified_line_count;
        }
        const uint32_t uni_add_base = ce.unified_line_count;
        for (uint32_t r = 0u; r < ac; ++r) {
            const uint32_t ui = ce.unified_line_count;
            if (!inlay_grow_pod(ce.unified_meta, uni_cap, ui + 1u, 32u, 262144u)) break;
            const auto& al = new_l[ops[add_start + r].ni];
            ce.unified_meta[ui] = {1, ops[add_start + r].ni + 1u};
            ub.push_line(al.ptr, al.len, ui > 0u);
            if (spec.mode == 1u) push_marker(ce.markers, ce.marker_count, mk_cap, ui, ov_add_col, 1u);
            ++ce.unified_line_count;
        }
        if (spec.word_diff && dc > 0u && ac > 0u) {
            const uint32_t pairs = dc < ac ? dc : ac;
            for (uint32_t r = 0u; r < pairs; ++r) {
                const auto& dl = old_l[ops[del_start + r].oi];
                const auto& al = new_l[ops[add_start + r].ni];
                uint32_t cp = 0u, cs = 0u;
                utf8_word_diff_bounds(dl, al, &cp, &cs);
                if (dl.len > cp + cs) push_hl(ce.unified_hls, ce.unified_hl_count, uni_hl_cap, uni_del_base + r, cp, dl.len - cs, word_del_bg);
                if (al.len > cp + cs) push_hl(ce.unified_hls, ce.unified_hl_count, uni_hl_cap, uni_add_base + r, cp, al.len - cs, word_add_bg);
            }
        }
        if (inlay_grow_pod(ce.hunks, hunk_cap, ce.hunk_count + 1u, 16u, 4096u)) {
            ce.hunks[ce.hunk_count++] = {
                hunk_split_start, ce.split_line_count,
                hunk_uni_start, ce.unified_line_count,
                hunk_old_start, dc, hunk_new_start, ac
            };
        }
    }

    if (spec.collapse_unchanged) {
        const DiffLineMeta* meta = (spec.mode == 1u) ? ce.unified_meta : ce.left_meta;
        const uint32_t total = (spec.mode == 1u) ? ce.unified_line_count : ce.split_line_count;
        uint32_t fcap = 0u;
        uint32_t i = 0u;
        while (i < total) {
            if (meta && meta[i].kind == 0) {
                uint32_t j = i;
                while (j < total && meta[j].kind == 0) ++j;
                const uint32_t fs = (i == 0u) ? 0u : (i + spec.context_lines);
                const uint32_t fe = (j == total) ? (j > 0u ? j - 1u : 0u) : (j > spec.context_lines + 1u ? j - spec.context_lines - 1u : 0u);
                if (fe > fs + 1u && inlay_grow_pod(ce.folds, fcap, ce.fold_count + 1u, 8u, 512u)) {
                    ce.folds[ce.fold_count++] = {fs, fe, true};
                }
                i = j;
            } else {
                ++i;
            }
        }
    }

    ce.left_buf = etch_create_text_buffer({lb.data ? lb.data : "", lb.len, false}, lb.len + 64u);
    ce.right_buf = etch_create_text_buffer({rb.data ? rb.data : "", rb.len, false}, rb.len + 64u);
    ce.unified_buf = etch_create_text_buffer({ub.data ? ub.data : "", ub.len, false}, ub.len + 64u);
    ce.dark = dark;
    SDL_free(lb.data);
    SDL_free(rb.data);
    SDL_free(ub.data);
    SDL_free(ops);
    SDL_free(old_l);
    SDL_free(new_l);
}

void retheme_diff_cache_colors(DiffViewCacheEntry& ce, bool dark) noexcept {
    const EtchColor word_del_bg = dark ? etch_rgba8(239, 68, 68, 95) : etch_rgba8(220, 38, 38, 62);
    const EtchColor word_add_bg = dark ? etch_rgba8(34, 197, 94, 92) : etch_rgba8(22, 163, 74, 58);
    const EtchColor ov_del_col = dark ? etch_rgba8(248, 113, 113, 210) : etch_rgba8(220, 38, 38, 195);
    const EtchColor ov_add_col = dark ? etch_rgba8(74, 222, 128, 210) : etch_rgba8(22, 163, 74, 195);
    for (uint32_t i = 0u; i < ce.left_hl_count; ++i) ce.left_hls[i].background = word_del_bg;
    for (uint32_t i = 0u; i < ce.right_hl_count; ++i) ce.right_hls[i].background = word_add_bg;
    for (uint32_t i = 0u; i < ce.unified_hl_count; ++i) {
        const uint32_t li = ce.unified_hls[i].line_index;
        const bool is_del = ce.unified_meta && li < ce.unified_line_count && ce.unified_meta[li].kind == -1;
        ce.unified_hls[i].background = is_del ? word_del_bg : word_add_bg;
    }
    for (uint32_t i = 0u; i < ce.marker_count; ++i) {
        ce.markers[i].color = (ce.markers[i].lane == 0u) ? ov_del_col : ov_add_col;
    }
    ce.dark = dark;
}

} // namespace

bool inlay_ui_parse_doc_widget(InlaySurface* s, JSValueConst props, bool has_props,
                      InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.doc_specs, s->tree.doc_spec_count,
                                             s->tree.doc_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    const InlayDocViewDesc def_vd = inlay_doc_view_desc_default();
    DocWidgetSpec spec = {};
    spec.auto_height = (st.flags2 & Nf2HExplicit) == 0u;
    spec.block_padding_px = def_vd.block_padding_px;
    spec.block_gap_px = def_vd.block_gap_px;
    spec.on_link_handler = INLAY_UI_NONE;
    spec.on_sel_handler = INLAY_UI_NONE;
    spec.on_find_handler = INLAY_UI_NONE;
    spec.on_task_toggle_handler = INLAY_UI_NONE;

    if (has_props) {
        spec.document_name = inlay_ui_string_slice_prop(s, props, "document");
        if (JS_HasException(s->js)) return false;
        const EtchStr md = spec.document_name.len ? EtchStr{} : inlay_ui_string_prop(s, props, "markdown");
        if (JS_HasException(s->js)) return false;
        if (md.length > 0u) {
            node.text = md;
        } else if (!spec.document_name.len && node.text.length == 0u) {
            const EtchStr tx = inlay_ui_string_prop(s, props, "text");
            if (JS_HasException(s->js)) return false;
            if (tx.length > 0u) {
                node.text = tx;
            } else {
                const EtchStr val = inlay_ui_string_prop(s, props, "value");
                if (JS_HasException(s->js)) return false;
                if (val.length > 0u) node.text = val;
            }
        }

        float fs = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "fontSize", &fs, false, 6.0, 128.0)) {
            st.font_size = fs;
            st.flags |= NfHasSize;
        }
        if (JS_HasException(s->js)) return false;

        inlay_ui_opt_bool_prop(s, props, "stickToBottom", &spec.stick_to_bottom);
        if (!inlay_ui_opt_bool_prop(s, props, "showLineNumbers", &spec.show_line_numbers)) {
            inlay_ui_opt_bool_prop(s, props, "lineNumbers", &spec.show_line_numbers);
        }
        inlay_ui_opt_bool_prop(s, props, "hideCopyButton", &spec.hide_copy_button);
        inlay_ui_opt_bool_prop(s, props, "autoHeight", &spec.auto_height);
        inlay_ui_opt_bool_prop(s, props, "streamingRepair", &spec.streaming_repair);

        inlay_ui_opt_number_prop(s, props, "blockPadding", &spec.block_padding_px, false, 0.0, 256.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "blockGap", &spec.block_gap_px, false, 0.0, 256.0);
        if (JS_HasException(s->js)) return false;

        if (!inlay_ui_parse_event_prop(s, props, "onLinkClick", &spec.on_link_action, &spec.on_link_handler)) {
            inlay_ui_parse_event_prop(s, props, "onLink", &spec.on_link_action, &spec.on_link_handler);
        }
        if (JS_HasException(s->js)) return false;
        spec.find_query = inlay_ui_string_slice_prop(s, props, "findQuery");
        if (JS_HasException(s->js)) return false;
        if (spec.find_query.len) {
            const EtchStr query = inlay_ui_slice(s, spec.find_query);
            spec.find_hash = inlay_fnv1a_64(query.chars, query.length);
        }
        inlay_ui_parse_event_prop(s, props, "onSelectionChange", &spec.on_sel_action, &spec.on_sel_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onFindResult", &spec.on_find_action, &spec.on_find_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onTaskToggle", &spec.on_task_toggle_action, &spec.on_task_toggle_handler);
        if (JS_HasException(s->js)) return false;
        spec.on_diagram_node_handler = INLAY_UI_NONE;
        inlay_ui_parse_event_prop(s, props, "onDiagramNodeClick", &spec.on_diagram_node_action, &spec.on_diagram_node_handler);
        if (JS_HasException(s->js)) return false;
    } else {
        spec.on_diagram_node_handler = INLAY_UI_NONE;
    }

    s->tree.doc_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_terminal_widget(InlaySurface* s, JSValueConst props, bool has_props,
                           InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.term_specs, s->tree.term_spec_count,
                                             s->tree.term_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    TermWidgetSpec spec = {};
    spec.cols = 80u;
    spec.rows = 24u;
    spec.cursor_col = -1;
    spec.cursor_row = -1;
    spec.has_cursor = false;
    spec.cursor_visible = true;
    spec.line_height_px = 0.f;
    spec.on_cell_click_handler = INLAY_UI_NONE;
    spec.on_link_click_handler = INLAY_UI_NONE;
    spec.on_resize_handler = INLAY_UI_NONE;
    spec.on_sel_handler = INLAY_UI_NONE;
    spec.on_wheel_handler = INLAY_UI_NONE;
    spec.on_input_handler = INLAY_UI_NONE;
    spec.on_paste_handler = INLAY_UI_NONE;
    spec.on_mouse_handler = INLAY_UI_NONE;

    if (has_props) {
        spec.buffer_name = inlay_ui_string_slice_prop(s, props, "buffer");
        if (JS_HasException(s->js)) return false;
        spec.focusable = (spec.buffer_name.len > 0u);

        const EtchStr ansi = spec.buffer_name.len ? EtchStr{} : inlay_ui_string_prop(s, props, "ansi");
        if (JS_HasException(s->js)) return false;
        if (ansi.length > 0u) {
            node.text = ansi;
        } else if (spec.buffer_name.len == 0u) {
            const JSValue lines_v = JS_GetPropertyStr(s->js, props, "lines");
            if (JS_IsArray(lines_v)) {
                if (!copy_terminal_lines(s, lines_v, &node.text)) {
                    JS_FreeValue(s->js, lines_v);
                    return false;
                }
            } else if (node.text.length == 0u) {
                const EtchStr tx = inlay_ui_string_prop(s, props, "text");
                if (JS_HasException(s->js)) {
                    JS_FreeValue(s->js, lines_v);
                    return false;
                }
                if (tx.length > 0u) node.text = tx;
            }
            JS_FreeValue(s->js, lines_v);
        }

        spec.title = inlay_ui_string_slice_prop(s, props, "title");
        if (JS_HasException(s->js)) return false;

        bool show_chrome = false;
        if (inlay_ui_opt_bool_prop(s, props, "showChrome", &show_chrome)) {
            spec.show_chrome_mode = show_chrome ? 1 : -1;
        } else {
            spec.show_chrome_mode = 0;
        }

        inlay_ui_opt_uint_prop(s, props, "cols", 512u, &spec.cols);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_uint_prop(s, props, "rows", 512u, &spec.rows);
        if (JS_HasException(s->js)) return false;
        if (spec.cols == 0u) spec.cols = 1u;
        if (spec.rows == 0u) spec.rows = 1u;

        float fs = 0.f;
        if (inlay_ui_opt_number_prop(s, props, "fontSize", &fs, false, 6.0, 96.0)) {
            st.font_size = fs;
            st.flags |= NfHasSize;
        }
        if (JS_HasException(s->js)) return false;

        inlay_ui_opt_number_prop(s, props, "cellWidth", &spec.cell_width_px, false, 2.0, 256.0);
        if (JS_HasException(s->js)) return false;

        inlay_ui_opt_number_prop(s, props, "lineHeight", &spec.line_height_px, false, 6.0, 256.0);
        if (JS_HasException(s->js)) return false;

        bool set_cc = inlay_ui_opt_int_prop(s, props, "cursorCol", -1, 4096, &spec.cursor_col);
        if (JS_HasException(s->js)) return false;
        bool set_cr = inlay_ui_opt_int_prop(s, props, "cursorRow", -1, 4096, &spec.cursor_row);
        if (JS_HasException(s->js)) return false;
        if (set_cc || set_cr) {
            if (set_cc && !set_cr && spec.cursor_col >= 0) spec.cursor_row = 0;
            if (set_cr && !set_cc && spec.cursor_row >= 0) spec.cursor_col = 0;
            spec.has_cursor = (spec.cursor_col >= 0 && spec.cursor_row >= 0);
        }

        parse_color_prop(s, props, "cursorColor", &spec.cursor_color);
        if (!st.bg.set) parse_color_prop(s, props, "bg", &st.bg);
        if (!st.color.set) parse_color_prop(s, props, "color", &st.color);
        inlay_ui_opt_bool_prop(s, props, "autoFit", &spec.auto_fit);
        inlay_ui_opt_bool_prop(s, props, "focusable", &spec.focusable);
        inlay_ui_opt_bool_prop(s, props, "interactiveSelection", &spec.interactive_selection);
        parse_color_prop(s, props, "searchColor", &spec.search_color);
        parse_color_prop(s, props, "searchActiveColor", &spec.search_active_color);
        if (inlay_ui_opt_bool_prop(s, props, "cursorVisible", &spec.cursor_visible)) {
            spec.has_cursor_visible = true;
        }
        const EtchStr cs = inlay_ui_string_prop(s, props, "cursorShape");
        if (JS_HasException(s->js)) return false;
        if (cs.length > 0u) {
            spec.has_cursor_shape = true;
            if (inlay_ui_equal(cs, "block")) spec.cursor_shape = uint8_t(ETCH_TERMINAL_CURSOR_BLOCK);
            else if (inlay_ui_equal(cs, "bar") || inlay_ui_equal(cs, "beam")) spec.cursor_shape = uint8_t(ETCH_TERMINAL_CURSOR_BAR);
            else if (inlay_ui_equal(cs, "hollow")) spec.cursor_shape = uint8_t(ETCH_TERMINAL_CURSOR_HOLLOW);
            else spec.cursor_shape = uint8_t(ETCH_TERMINAL_CURSOR_UNDERLINE);
        }
        {
            const JSValue sm_v = JS_GetPropertyStr(s->js, props, "searchMatches");
            if (JS_IsArray(sm_v)) {
                uint32_t sm_len = 0u;
                if (read_array_length(s, sm_v, &sm_len) && sm_len > 0u) {
                    const uint32_t take = sm_len > 256u ? 256u : sm_len;
                    const uint32_t off = inlay_ui_alloc_pool(s, s->tree.term_search_matches, s->tree.term_search_match_count,
                                                             s->tree.term_search_match_cap, take, 8192u);
                    if (off == INLAY_UI_NONE) { JS_FreeValue(s->js, sm_v); return false; }
                    spec.search_off = off;
                    spec.search_cnt = take;
                    for (uint32_t mi = 0u; mi < take; ++mi) {
                        TermSearchMatchItem item = {};
                        const JSValue mv = JS_GetPropertyUint32(s->js, sm_v, mi);
                        if (JS_IsObject(mv) && !JS_IsNull(mv)) {
                            inlay_ui_opt_uint_prop(s, mv, "row", 1000000u, &item.row);
                            inlay_ui_opt_uint_prop(s, mv, "startCol", 4096u, &item.start_col);
                            inlay_ui_opt_uint_prop(s, mv, "endCol", 4096u, &item.end_col);
                            item.active = inlay_ui_bool_prop(s, mv, "active");
                        }
                        JS_FreeValue(s->js, mv);
                        s->tree.term_search_matches[off + mi] = item;
                    }
                }
            }
            JS_FreeValue(s->js, sm_v);
        }
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onCellClick", &spec.on_cell_click_action, &spec.on_cell_click_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onLinkClick", &spec.on_link_click_action, &spec.on_link_click_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onResize", &spec.on_resize_action, &spec.on_resize_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onSelectionChange", &spec.on_sel_action, &spec.on_sel_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onWheel", &spec.on_wheel_action, &spec.on_wheel_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_bool_prop(s, props, "captureInput", &spec.capture_input);
        inlay_ui_opt_bool_prop(s, props, "bracketedPaste", &spec.bracketed_paste);
        inlay_ui_opt_bool_prop(s, props, "mouseReporting", &spec.mouse_reporting);
        inlay_ui_opt_bool_prop(s, props, "appCursor", &spec.app_cursor);
        {
            const JSValue pal_v = JS_GetPropertyStr(s->js, props, "palette");
            if (JS_IsArray(pal_v)) {
                uint32_t plen = 0u;
                if (read_array_length(s, pal_v, &plen) && plen >= 16u) {
                    bool ok_pal = true;
                    for (uint32_t pi = 0u; pi < 16u; ++pi) {
                        const JSValue cv = JS_GetPropertyUint32(s->js, pal_v, pi);
                        size_t clen = 0u;
                        const char* pcs = JS_ToCStringLen(s->js, &clen, cv);
                        if (pcs) {
                            const ColorRef cr = inlay_ui_parse_color(pcs, clen);
                            if (cr.set && cr.token == TokNone) spec.palette[pi] = cr.rgba;
                            else ok_pal = false;
                            JS_FreeCString(s->js, pcs);
                        } else {
                            ok_pal = false;
                        }
                        JS_FreeValue(s->js, cv);
                    }
                    spec.has_palette = ok_pal;
                }
            }
            JS_FreeValue(s->js, pal_v);
        }
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onInput", &spec.on_input_action, &spec.on_input_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onPaste", &spec.on_paste_action, &spec.on_paste_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onMouse", &spec.on_mouse_action, &spec.on_mouse_handler);
        if (JS_HasException(s->js)) return false;
        if (has_event(spec.on_input_action, spec.on_input_handler) ||
            has_event(spec.on_paste_action, spec.on_paste_handler)) {
            spec.capture_input = true;
            spec.focusable = true;
        }
        if (has_event(spec.on_mouse_action, spec.on_mouse_handler)) {
            spec.mouse_reporting = true;
        }
    }

    s->tree.term_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_avatar_widget(InlaySurface* s, JSValueConst props, bool has_props,
                         InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.avatar_specs, s->tree.avatar_spec_count,
                                             s->tree.avatar_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    AvatarSpec spec = {};
    spec.sprite_id = ETCH_INVALID_SPRITE;
    spec.size_px = 32.f;
    spec.status = AvatarStatusNone;

    if (has_props) {
        const EtchStr name = inlay_ui_string_prop(s, props, "name");
        if (JS_HasException(s->js)) return false;
        if (name.length > 0u) node.text = name;

        spec.initials = inlay_ui_string_slice_prop(s, props, "initials");
        if (JS_HasException(s->js)) return false;

        uint32_t sp = 0u;
        if (inlay_ui_opt_uint_prop(s, props, "spriteId", UINT32_MAX, &sp) && sp != ETCH_INVALID_SPRITE) {
            spec.sprite_id = sp;
            spec.has_sprite = true;
        }
        if (JS_HasException(s->js)) return false;

        const JSValue img_v = JS_GetPropertyStr(s->js, props, "image");
        if (JS_IsNumber(img_v)) {
            double dv = 0.0;
            if (JS_ToFloat64(s->js, &dv, img_v) == 0 && std::isfinite(dv) && dv > 0.0 && dv <= double(UINT32_MAX)) {
                spec.sprite_id = static_cast<uint32_t>(dv);
                spec.has_sprite = true;
            }
        } else if (JS_IsString(img_v)) {
            spec.src = inlay_ui_copy_text_slice(s, img_v);
        }
        JS_FreeValue(s->js, img_v);
        if (JS_HasException(s->js)) return false;

        if (!spec.src.len) {
            spec.src = inlay_ui_string_slice_prop(s, props, "src");
            if (JS_HasException(s->js)) return false;
        }

        // size: "xs"|"sm"|"md"|"lg"|"xl"|"2xl" or numeric px
        const JSValue sz_v = JS_GetPropertyStr(s->js, props, "size");
        if (JS_IsString(sz_v)) {
            size_t n = 0u;
            const char* ch = JS_ToCStringLen(s->js, &n, sz_v);
            if (ch) {
                if (inlay_ui_str_eq(ch, n, "xs")) spec.size_px = 20.f;
                else if (inlay_ui_str_eq(ch, n, "sm")) spec.size_px = 24.f;
                else if (inlay_ui_str_eq(ch, n, "md")) spec.size_px = 32.f;
                else if (inlay_ui_str_eq(ch, n, "lg")) spec.size_px = 40.f;
                else if (inlay_ui_str_eq(ch, n, "xl")) spec.size_px = 56.f;
                else if (inlay_ui_str_eq(ch, n, "2xl")) spec.size_px = 72.f;
                else if (n > 0u && n < 32u) {
                    char buf[32] = {};
                    std::memcpy(buf, ch, n);
                    char* end = nullptr;
                    const float px = std::strtof(buf, &end);
                    if (end != buf && *end == '\0' && std::isfinite(px) && px >= 12.f && px <= 256.f) {
                        spec.size_px = px;
                    }
                }
                JS_FreeCString(s->js, ch);
            }
        } else if (!JS_IsUndefined(sz_v) && !JS_IsNull(sz_v)) {
            float px = spec.size_px;
            if (inlay_ui_opt_number_prop(s, props, "size", &px, false, 12.0, 256.0)) {
                spec.size_px = px;
            }
        }
        JS_FreeValue(s->js, sz_v);
        if (JS_HasException(s->js)) return false;

        peek_str_prop(s, props, "status", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "online")) { spec.status = AvatarStatusOnline; return true; }
            if (inlay_ui_str_eq(ch, n, "busy") || inlay_ui_str_eq(ch, n, "dnd")) {
                spec.status = AvatarStatusBusy; return true;
            }
            if (inlay_ui_str_eq(ch, n, "away") || inlay_ui_str_eq(ch, n, "idle")) {
                spec.status = AvatarStatusAway; return true;
            }
            if (inlay_ui_str_eq(ch, n, "offline")) { spec.status = AvatarStatusOffline; return true; }
            if (inlay_ui_str_eq(ch, n, "none")) { spec.status = AvatarStatusNone; return true; }
            return false;
        });

        parse_color_prop(s, props, "statusColor", &spec.status_color);
        if (parse_color_prop(s, props, "ringColor", &spec.ring_color)) spec.has_ring = true;
        if (inlay_ui_bool_prop(s, props, "ring")) spec.has_ring = true;
        peek_str_prop(s, props, "shape", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "squircle") || inlay_ui_str_eq(ch, n, "rounded") || inlay_ui_str_eq(ch, n, "square")) {
                spec.squircle = true;
                return true;
            }
            return false;
        });
        if (!st.bg.set) parse_color_prop(s, props, "bg", &st.bg);
        if (!st.color.set) parse_color_prop(s, props, "color", &st.color);
    }

    s->tree.avatar_specs[idx] = spec;
    return true;
}

bool inlay_ui_parse_accordion_widget(InlaySurface* s, JSValueConst props, bool has_props,
                            InlayUiNode& node, NodeStyle& st) {
    if (!has_props) return true;

    const EtchStr title = inlay_ui_string_prop(s, props, "title");
    if (JS_HasException(s->js)) return false;
    if (title.length > 0u) {
        node.text = title;
    } else if (node.text.length == 0u) {
        const EtchStr lbl = inlay_ui_string_prop(s, props, "label");
        if (JS_HasException(s->js)) return false;
        if (lbl.length > 0u) node.text = lbl;
    }

    bool def_open = false;
    if (inlay_ui_opt_bool_prop(s, props, "defaultOpen", &def_open)) {
        if (def_open) st.flags2 |= Nf2DefaultOpen;
        else st.flags2 &= uint16_t(~Nf2DefaultOpen);
    }

    bool is_open = false;
    if (inlay_ui_opt_bool_prop(s, props, "open", &is_open)) {
        st.flags2 |= Nf2HasOpen;
        if (is_open) st.flags |= NfOpen;
        else st.flags &= ~NfOpen;
    }

    bool disabled = false;
    if (inlay_ui_opt_bool_prop(s, props, "disabled", &disabled)) {
        if (disabled) st.flags |= NfDisabled;
        else st.flags &= ~NfDisabled;
    }

    uint32_t ic = 0u;
    if (inlay_ui_opt_uint_prop(s, props, "iconId", ETCH_MAX_VECTOR_ICONS - 1u, &ic)) {
        st.icon_id = static_cast<uint16_t>(ic);
        st.flags2 |= Nf2HasIcon;
    }
    if (JS_HasException(s->js)) return false;

    if (!has_event(st.action, st.handler)) {
        if (!inlay_ui_parse_event_prop(s, props, "onChange", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "onToggle", &st.action, &st.handler);
        }
        if (JS_HasException(s->js)) return false;
    }
    return true;
}

bool inlay_ui_parse_skeleton_widget(InlaySurface* s, JSValueConst props, bool has_props,
                           NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.skeleton_specs, s->tree.skeleton_spec_count,
                                             s->tree.skeleton_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    SkeletonSpec spec = {};
    spec.shape = SkeletonRect;
    spec.lines = 3u;
    spec.line_gap_px = 8.f;
    spec.animated = true;

    if (has_props) {
        auto read_shape = [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "rect") || inlay_ui_str_eq(ch, n, "box")) {
                spec.shape = SkeletonRect; return true;
            }
            if (inlay_ui_str_eq(ch, n, "circle") || inlay_ui_str_eq(ch, n, "round") ||
                inlay_ui_str_eq(ch, n, "avatar")) {
                spec.shape = SkeletonCircle; return true;
            }
            if (inlay_ui_str_eq(ch, n, "text") || inlay_ui_str_eq(ch, n, "lines")) {
                spec.shape = SkeletonText; return true;
            }
            return false;
        };
        if (!peek_str_prop(s, props, "variant", read_shape)) {
            peek_str_prop(s, props, "shape", read_shape);
        }

        uint32_t lines = 3u;
        if (inlay_ui_opt_uint_prop(s, props, "lines", 32u, &lines)) {
            spec.lines = static_cast<uint8_t>(lines > 0u ? lines : 1u);
        }
        if (JS_HasException(s->js)) return false;

        inlay_ui_opt_number_prop(s, props, "lineGap", &spec.line_gap_px, false, 0.0, 64.0);
        if (JS_HasException(s->js)) return false;

        if (!inlay_ui_opt_bool_prop(s, props, "animate", &spec.animated)) {
            inlay_ui_opt_bool_prop(s, props, "animated", &spec.animated);
        }

        parse_color_prop(s, props, "shimmerColor", &spec.shimmer_color);
    }

    s->tree.skeleton_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_doc_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                     uint32_t id, uint32_t parent_id, const EtchTheme& theme,
                     bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.doc_spec_count) return;
    DocWidgetSpec& spec = s->tree.doc_specs[st.ext_idx];
    InlayDoc* document = nullptr;
    DocCacheEntry* entry = nullptr;
    if (spec.document_name.len) {
        const EtchStr name = inlay_ui_slice(s, spec.document_name);
        const uint32_t i = inlay_ui_content_index(s, INLAY_UI_DOC, name);
        if (i < s->content_count) document = static_cast<InlayDoc*>(s->content[i].resource);
    } else {
        entry = find_or_add_doc_cache(s, spec);
        if (entry) document = entry->doc;
    }
    if (!document) return;

    if (entry && (entry->revision != s->tree_revision || entry->spec_index != st.ext_idx)) {
        const EtchStr existing = inlay_doc_source(document);
        bool updated = true;
        if (node.text.length == 0u) {
            if (existing.length) inlay_doc_clear(document);
        } else if (existing.length && existing.length <= node.text.length &&
                   existing.chars && node.text.chars &&
                   std::memcmp(existing.chars, node.text.chars, existing.length) == 0) {
            if (node.text.length != existing.length) {
                updated = inlay_doc_append_utf8(document, {
                    node.text.chars + existing.length, node.text.length - existing.length, false
                });
            }
        } else {
            updated = inlay_doc_set_utf8(document, node.text);
        }
        if (updated) {
            entry->revision = s->tree_revision;
            entry->spec_index = st.ext_idx;
        }
    }

    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0.f, 0.f);
    box.height = spec.auto_height ? etch_sizing_fit(0.f, 0.f) : etch_sizing_grow(0.f, 0.f);
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    box.axis = ETCH_AXIS_COL;

    const float pad_x = box.padding.left + box.padding.right;
    const float pad_y = box.padding.top + box.padding.bottom;
    const EtchRect prev_b = etch_element_bounds(id);

    float eff_w = 0.f;
    if (box.width.kind == ETCH_SIZING_FIXED && box.width.value > 0.f) {
        eff_w = box.width.value - pad_x;
    } else if (prev_b.w > pad_x + 32.f) {
        eff_w = prev_b.w - pad_x;
    } else {
        const EtchRect par_b = parent_id ? etch_element_bounds(parent_id) : EtchRect{};
        eff_w = (par_b.w > pad_x + 32.f) ? (par_b.w - pad_x) : 640.f;
        if (prev_b.w < 1.f) etch_request_redraw(s->etch);
    }
    eff_w = std::fmax(32.f, eff_w);

    float eff_h = 0.f;
    if (!spec.auto_height) {
        if (box.height.kind == ETCH_SIZING_FIXED && box.height.value > 0.f) {
            eff_h = std::fmax(1.f, box.height.value - pad_y);
        } else if (box.height.kind == ETCH_SIZING_GROW || box.height.kind == ETCH_SIZING_PERCENT) {
            if (prev_b.h > pad_y + 1.f) {
                eff_h = prev_b.h - pad_y;
            } else {
                eff_h = 320.f;
                if (prev_b.h < 1.f) etch_request_redraw(s->etch);
            }
        }
    }

    InlayDocViewDesc vd = inlay_doc_view_desc_default();
    vd.id = etch_id_index(id, 0xD0C0u);
    vd.width_px = eff_w;
    vd.height_px = eff_h;
    vd.font_size_px = std::fmin(128.f, std::fmax(6.f, (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 15.f));
    vd.block_padding_px = spec.block_padding_px;
    vd.block_gap_px = spec.block_gap_px;
    vd.stick_to_bottom = spec.stick_to_bottom;
    vd.show_code_line_numbers = spec.show_line_numbers;
    vd.hide_code_copy_button = spec.hide_copy_button;
    vd.streaming_repair = spec.streaming_repair;
    if (s->image_resolver_fn || inlay_ui_ext(s)->bundle_assets.count > 0u) {
        vd.image_resolver_fn = [](EtchStr alt, EtchStr src, InlayImageResult* out, void* user) -> bool {
            return inlay_ui_resolve_image(static_cast<InlaySurface*>(user), alt, src, out);
        };
        vd.image_resolver_user_data = s;
    }
    vd.code_highlight_fn = s->doc_hl_fn;
    vd.code_highlight_user_data = s->doc_hl_user_data;
    vd.custom_fence_estimate_fn = s->doc_fence_est;
    vd.custom_fence_render_fn = s->doc_fence_ren;
    vd.custom_fence_user_data = s->doc_fence_user_data;

    struct DocTaskCtx {
        InlaySurface* s;
        const DocWidgetSpec* spec;
        WidgetEvents* events;
    };
    DocTaskCtx task_ctx = {s, &spec, events};
    if (events && has_event(spec.on_task_toggle_action, spec.on_task_toggle_handler)) {
        vd.task_toggle_fn = [](uint32_t block_index, uint32_t item_index, bool checked, void* user) {
            auto* tc = static_cast<DocTaskCtx*>(user);
            char buf[96];
            const int n = std::snprintf(buf, sizeof(buf),
                "{\"blockIndex\":%u,\"itemIndex\":%u,\"checked\":%s}",
                block_index, item_index, checked ? "true" : "false");
            if (n > 0) {
                queue_slice_event(tc->s, tc->events, tc->spec->on_task_toggle_action,
                                  tc->spec->on_task_toggle_handler,
                                  inlay_ui_frame_text(tc->s, {buf, uint32_t(n), false}), true);
            }
        };
        vd.task_toggle_user_data = &task_ctx;
    }

    InlayDocStyle custom_style = inlay_doc_style_default();
    if (st.color.set || (st.flags & NfHasFontId)) {
        if (st.color.set) {
            custom_style.text_color = inlay_ui_resolve_color(st.color, theme, theme.text_body);
        }
        if (st.flags & NfHasFontId) {
            custom_style.font_id = st.font_id;
        }
        vd.style = &custom_style;
    }

    etch_begin_box(&box);
    InlayDocViewInteraction interaction = {};
    interaction.find_query = inlay_ui_slice(s, spec.find_query);
    interaction.find_hash = spec.find_hash;
    interaction.track_selection = events && has_event(spec.on_sel_action, spec.on_sel_handler);
    const InlayDocResult res = inlay_doc_view_interactive(document, &vd, &interaction);
    etch_end_box();

    if (res.clicked_link.length > 0u && has_event(spec.on_link_action, spec.on_link_handler)) {
        const char* kind_str = (res.clicked_kind == INLAY_INLINE_LINK) ? "link"
                             : (res.clicked_kind == INLAY_INLINE_CODE) ? "code"
                             : (res.clicked_kind == INLAY_INLINE_IMAGE) ? "image"
                                                                        : "text";
        const EtchStr link_text = interaction.clicked_text.length > 0u ? interaction.clicked_text : res.clicked_link;
        const uint32_t cap = frame_json_cap(res.clicked_link.length + link_text.length, 96u);
        auto jb = frame_json_begin(s->etch, cap);
        frame_json_lit(jb, "{\"url\":");
        frame_json_quoted(jb, res.clicked_link);
        frame_json_lit(jb, ",\"text\":");
        frame_json_quoted(jb, link_text);
        frame_json_lit(jb, ",\"kind\":\"");
        frame_json_lit(jb, kind_str);
        frame_json_lit(jb, "\"}");
        const EtchStr payload = frame_json_finish(jb);
        if (payload.length > 0u) {
            queue_slice_event(s, events, spec.on_link_action, spec.on_link_handler, payload);
        }
    }
    if (res.clicked_diagram_node.length > 0u && has_event(spec.on_diagram_node_action, spec.on_diagram_node_handler)) {
        const uint32_t cap = frame_json_cap(res.clicked_diagram_node.length, 80u);
        auto jb = frame_json_begin(s->etch, cap);
        frame_json_lit(jb, "{\"nodeId\":");
        frame_json_quoted(jb, res.clicked_diagram_node);
        char bbuf[40];
        const int bn = std::snprintf(bbuf, sizeof(bbuf), ",\"blockIndex\":%u}", res.clicked_block_index);
        if (bn > 0) frame_json_lit(jb, bbuf);
        const EtchStr payload = frame_json_finish(jb);
        if (payload.length > 0u) {
            queue_slice_event(s, events, spec.on_diagram_node_action, spec.on_diagram_node_handler, payload, true);
        }
    }

    if (interaction.selection_changed) {
        const InlayDocSelection sel = interaction.selection;
        EtchRect srect = {};
        if (sel.active) (void)inlay_doc_view_selection_rect(document, vd.id, &srect);
        char plain_buf[4096] = {};
        char md_buf[4096] = {};
        uint32_t plen = 0u, mlen = 0u;
        if (sel.active) {
            plen = inlay_doc_view_copy_plain_text(document, vd.id, plain_buf, sizeof(plain_buf));
            if (plen >= sizeof(plain_buf)) {
                plain_buf[sizeof(plain_buf) - 1u] = '\0';
                plen = static_cast<uint32_t>(std::strlen(plain_buf));
            }
            mlen = inlay_doc_view_copy_markdown(document, vd.id, md_buf, sizeof(md_buf));
            if (mlen >= sizeof(md_buf)) {
                md_buf[sizeof(md_buf) - 1u] = '\0';
                mlen = static_cast<uint32_t>(std::strlen(md_buf));
            }
        }
        const uint32_t cap = frame_json_cap(plen + mlen, 160u);
        auto jb = frame_json_begin(s->etch, cap);
        frame_json_lit(jb, "{\"active\":");
        frame_json_lit(jb, sel.active ? "true" : "false");
        frame_json_lit(jb, ",\"text\":");
        frame_json_quoted(jb, {plain_buf, plen, false});
        frame_json_lit(jb, ",\"markdown\":");
        frame_json_quoted(jb, {md_buf, mlen, false});
        char rbuf[128];
        const int rn = std::snprintf(rbuf, sizeof(rbuf),
            ",\"rect\":{\"x\":%.2f,\"y\":%.2f,\"w\":%.2f,\"h\":%.2f}}",
            double(srect.x), double(srect.y), double(srect.w), double(srect.h));
        if (rn > 0) frame_json_raw(jb, rbuf, uint32_t(rn));
        const EtchStr payload = frame_json_finish(jb);
        if (payload.length > 0u) {
            queue_slice_event(s, events, spec.on_sel_action, spec.on_sel_handler, payload);
        }
    }
    if (interaction.find_changed && events && has_event(spec.on_find_action, spec.on_find_handler)) {
        char buf[64];
        const int n = std::snprintf(buf, sizeof(buf), "{\"count\":%u,\"activeIndex\":%d}",
                                    interaction.find_count, interaction.find_count ? 0 : -1);
        if (n > 0) {
            queue_slice_event(s, events, spec.on_find_action, spec.on_find_handler,
                              inlay_ui_frame_text(s, {buf, uint32_t(n), false}));
        }
    }
}

void inlay_ui_draw_terminal_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                          uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.term_spec_count) return;
    const TermWidgetSpec& spec = s->tree.term_specs[st.ext_idx];

    TermCacheEntry* entry = find_or_add_term_cache(s, id);
    if (!entry) return;

    bool live_mode = false;
    InlayTerminalSnapshot snap = inlay_terminal_snapshot_default();
    if (spec.buffer_name.len > 0u) {
        const EtchStr bname = inlay_ui_slice(s, spec.buffer_name);
        for (uint32_t bi = 0u; bi < s->terminal_count; ++bi) {
            if (inlay_ui_equal(bname, s->terminals[bi].name) && s->terminals[bi].read_fn) {
                if (s->terminals[bi].read_fn(&snap, s->terminals[bi].user) &&
                    snap.cells && snap.columns > 0u && snap.rows > 0u) {
                    live_mode = true;
                }
                break;
            }
        }
    }

    if (!live_mode) {
        const uint32_t cols = spec.cols > 0u ? spec.cols : 80u;
        const uint32_t rows = spec.rows > 0u ? spec.rows : 24u;
        if (!update_terminal_ansi(s, entry, node.text, cols, rows, st.ext_idx)) return;
    }

    const bool dark = inlay_is_dark_theme(theme);
    const EtchColor default_bg = dark ? theme.bg_canvas : etch_rgb_hex(0x141416u, 255u);
    const EtchColor default_fg = dark ? theme.text_primary : etch_rgb_hex(0xECECEFu, 255u);
    const EtchColor term_bg = resolve_ref(st.bg, theme, default_bg);
    const EtchColor term_fg = resolve_ref(st.color, theme, default_fg);

    const float font_px = std::fmin(96.f, std::fmax(6.f, (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f));
    const uint16_t font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_MONO);
    const float measured_m = etch_measure_text(ETCH_STR_LIT("M"), font_id, font_px, 0.f).x;
    const float cell_w = spec.cell_width_px > 0.f
        ? spec.cell_width_px
        : (measured_m > 2.f ? std::round(measured_m * 2.f) * 0.5f : font_px * 0.6f);
    const float line_h = spec.line_height_px > 0.f ? spec.line_height_px : std::round(font_px * 1.42f);

    const TextSlice title_sl = spec.title;
    const bool show_chrome = (spec.show_chrome_mode > 0) || (spec.show_chrome_mode == 0 && title_sl.len > 0u);
    const EtchPadding body_pad = (st.flags & NfHasPadding) ? st.padding : etch_padding_xy(12.f, 10.f);

    auto frame = etch_box_desc_default();
    frame.width = etch_sizing_fit(0.f, 0.f);
    frame.height = etch_sizing_fit(0.f, 0.f);
    frame.background = term_bg;
    frame.border_color = theme.border_subtle;
    frame.border_width = 1.f;
    frame.radius = etch_corners_all(theme.radius_panel_px);
    frame.continuous_corners = true;
    frame.clip_children = true;
    frame.elevation = ETCH_ELEVATION_SM;
    frame.top_rim_alpha = dark ? 0.06f : 0.0f;
    inlay_ui_populate_box_desc(s, st, theme, id, frame, use_layer);
    frame.axis = ETCH_AXIS_COL;
    frame.padding = etch_padding_all(0.f);

    etch_begin_box(&frame);

    if (show_chrome) {
        auto bar = etch_box_desc_default();
        bar.id = etch_id_index(id, 0x7E40u);
        bar.axis = ETCH_AXIS_ROW;
        bar.width = etch_sizing_grow(0.f, 0.f);
        bar.height = etch_sizing_fixed(30.f);
        bar.padding = etch_padding_xy(12.f, 0.f);
        bar.gap = 7.f;
        bar.align_y = ETCH_ALIGN_Y_CENTER;
        bar.background = etch_rgba8(255, 255, 255, 7);
        bar.border_sides = {0.f, 0.f, 0.f, 1.f};
        bar.border_color = etch_rgba8(255, 255, 255, 16);
        etch_begin_box(&bar);

        const EtchColor dots[3] = {
            etch_rgba8(255, 95, 86, 210),
            etch_rgba8(255, 189, 46, 210),
            etch_rgba8(39, 201, 63, 210)
        };
        for (uint32_t d = 0u; d < 3u; ++d) {
            auto dot = etch_box_desc_default();
            dot.width = etch_sizing_fixed(10.f);
            dot.height = etch_sizing_fixed(10.f);
            dot.radius = etch_corners_all(5.f);
            dot.background = dots[d];
            etch_box(&dot);
        }

        if (title_sl.len > 0u) {
            auto sp = etch_box_desc_default();
            sp.width = etch_sizing_fixed(6.f);
            sp.height = etch_sizing_fixed(1.f);
            etch_box(&sp);

            auto td = etch_text_desc_default();
            td.font_id = uint16_t(ETCH_FONT_MONO);
            td.font_size_px = 11.5f;
            td.color = dark ? theme.text_muted : etch_rgba8(168u, 168u, 176u, 225u);
            td.wrap = false;
            td.ellipsis = true;
            etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, title_sl)), &td);
        }
        etch_end_box();
    }

    auto body = etch_box_desc_default();
    body.id = etch_id_index(id, 0x7E41u);
    body.axis = ETCH_AXIS_COL;
    body.width = (frame.width.kind == ETCH_SIZING_FIT) ? etch_sizing_fit(0.f, 0.f) : etch_sizing_grow(0.f, 0.f);
    body.height = (frame.height.kind == ETCH_SIZING_FIT) ? etch_sizing_fit(0.f, 0.f) : etch_sizing_grow(0.f, 0.f);
    body.padding = body_pad;
    body.clip_children = true;
    body.scroll_x = !spec.auto_fit && (frame.width.kind != ETCH_SIZING_FIT);
    body.scroll_y = !spec.auto_fit && (frame.height.kind != ETCH_SIZING_FIT);
    etch_begin_box(&body);

    auto tg = etch_terminal_grid_desc_default();
    tg.id = etch_id_index(id, 0x7E4Au);
    if (live_mode) {
        tg.cells = snap.cells;
        tg.cell_count = snap.cell_count;
        tg.columns = snap.columns;
        tg.rows = snap.rows;
        tg.first_row = snap.first_row;
        tg.cursor_column = snap.cursor_column;
        tg.cursor_row = snap.cursor_row;
        tg.cursor_shape = spec.has_cursor_shape ? static_cast<EtchTerminalCursorShape>(spec.cursor_shape) : snap.cursor_shape;
        tg.cursor_visible = spec.has_cursor_visible ? spec.cursor_visible : snap.cursor_visible;
        tg.selection_start_col = snap.selection_start_col;
        tg.selection_start_row = snap.selection_start_row;
        tg.selection_end_col = snap.selection_end_col;
        tg.selection_end_row = snap.selection_end_row;
        tg.selection_block = snap.selection_block;
        tg.selection_color = snap.selection_color;
        tg.hovered_hyperlink_id = snap.hovered_hyperlink_id;
        tg.inline_images = snap.inline_images;
        tg.inline_image_count = snap.inline_image_count;
    } else {
        tg.cells = entry->cells;
        tg.cell_count = size_t(entry->cols) * size_t(entry->rows);
        tg.columns = entry->cols;
        tg.rows = entry->rows;
        tg.first_row = 0u;
        tg.cursor_column = spec.has_cursor ? spec.cursor_col : -1;
        tg.cursor_row = spec.has_cursor ? spec.cursor_row : -1;
        if (spec.has_cursor_shape) tg.cursor_shape = static_cast<EtchTerminalCursorShape>(spec.cursor_shape);
        if (spec.has_cursor_visible) tg.cursor_visible = spec.cursor_visible;
    }
    tg.cell_width_px = cell_w;
    tg.line_height_px = line_h;
    tg.font_size_px = font_px;
    tg.font_id = font_id;
    tg.foreground = term_fg;
    tg.background = term_bg;
    tg.cursor_color = resolve_ref(spec.cursor_color, theme, theme.accent_primary);
    tg.cursor_motion = etch_spring_spec_snappy();
    tg.auto_fit_container = spec.auto_fit;
    tg.focusable = spec.focusable;
    tg.interactive_selection = spec.interactive_selection;
    if (spec.has_palette) {
        tg.ansi_palette = spec.palette;
        tg.ansi_palette_count = 16u;
    }
    tg.capture_keyboard_input = spec.capture_input;
    tg.bracketed_paste = spec.bracketed_paste;
    tg.mouse_reporting = spec.mouse_reporting;
    if (spec.search_color.set) tg.search_match_color = inlay_ui_resolve_color(spec.search_color, theme, tg.search_match_color);
    if (spec.search_active_color.set) tg.search_active_color = inlay_ui_resolve_color(spec.search_active_color, theme, tg.search_active_color);
    if (spec.search_cnt > 0u && spec.search_off + spec.search_cnt <= s->tree.term_search_match_count) {
        auto* matches = static_cast<EtchTerminalSearchMatch*>(etch_frame_arena_alloc(
            s->etch, size_t(spec.search_cnt) * sizeof(EtchTerminalSearchMatch), alignof(EtchTerminalSearchMatch)));
        if (matches) {
            for (uint32_t mi = 0u; mi < spec.search_cnt; ++mi) {
                const auto& m = s->tree.term_search_matches[spec.search_off + mi];
                matches[mi] = {m.row, m.start_col, m.end_col, m.active};
            }
            tg.search_matches = matches;
            tg.search_match_count = spec.search_cnt;
        }
    }
    const EtchTerminalGridResult res = etch_terminal_grid(&tg);

    if (events) {
        if ((res.clicked || res.right_clicked) && has_event(spec.on_cell_click_action, spec.on_cell_click_handler)) {
            char payload[96];
            const int n = std::snprintf(payload, sizeof(payload),
                "{\"col\":%d,\"row\":%d,\"right\":%s}",
                res.clicked_col, res.clicked_row, res.right_clicked ? "true" : "false");
            if (n > 0) {
                queue_slice_event(s, events, spec.on_cell_click_action, spec.on_cell_click_handler,
                                  inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
            }
        }
        if (res.clicked_hyperlink_id != 0u && has_event(spec.on_link_click_action, spec.on_link_click_handler)) {
            char payload[96];
            const int n = std::snprintf(payload, sizeof(payload),
                "{\"hyperlinkId\":%u,\"col\":%d,\"row\":%d}",
                res.clicked_hyperlink_id, res.clicked_col, res.clicked_row);
            if (n > 0) {
                queue_slice_event(s, events, spec.on_link_click_action, spec.on_link_click_handler,
                                  inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
            }
        }
        if (res.selection_changed && has_event(spec.on_sel_action, spec.on_sel_handler)) {
            char payload[128];
            const int n = std::snprintf(payload, sizeof(payload),
                "{\"hasSelection\":%s,\"startCol\":%d,\"startRow\":%d,\"endCol\":%d,\"endRow\":%d}",
                res.has_selection ? "true" : "false",
                res.sel_start_col, res.sel_start_row, res.sel_end_col, res.sel_end_row);
            if (n > 0) {
                queue_slice_event(s, events, spec.on_sel_action, spec.on_sel_handler,
                                  inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
            }
        }
        if (std::fabs(res.wheel_delta_y) > 1e-4f && has_event(spec.on_wheel_action, spec.on_wheel_handler)) {
            char payload[48];
            const int n = std::snprintf(payload, sizeof(payload), "{\"deltaY\":%.3f}", double(res.wheel_delta_y));
            if (n > 0) {
                queue_slice_event(s, events, spec.on_wheel_action, spec.on_wheel_handler,
                                  inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
            }
        }
        if (res.visible_columns > 0u && res.visible_rows > 0u &&
            (res.visible_columns != entry->last_vis_cols || res.visible_rows != entry->last_vis_rows)) {
            entry->last_vis_cols = res.visible_columns;
            entry->last_vis_rows = res.visible_rows;
            if (has_event(spec.on_resize_action, spec.on_resize_handler)) {
                char payload[64];
                const int n = std::snprintf(payload, sizeof(payload),
                    "{\"cols\":%u,\"rows\":%u}", res.visible_columns, res.visible_rows);
                if (n > 0) {
                    queue_slice_event(s, events, spec.on_resize_action, spec.on_resize_handler,
                                      inlay_ui_frame_text(s, {payload, uint32_t(n), false}));
                }
            }
        }
        if ((res.typed_text.length > 0u || res.key_pressed != 0u) &&
            has_event(spec.on_input_action, spec.on_input_handler)) {
            char vt_buf[64] = {};
            uint32_t vt_len = 0u;
            if (res.key_pressed != 0u) {
                vt_len = etch_terminal_encode_key(res.key_pressed, res.key_mods, spec.app_cursor, vt_buf, sizeof(vt_buf));
                if (vt_len >= sizeof(vt_buf)) vt_len = sizeof(vt_buf) - 1u;
            }
            const EtchStr vt_str = vt_len > 0u ? EtchStr{vt_buf, vt_len, false} : res.typed_text;
            const uint32_t cap = frame_json_cap(res.typed_text.length + vt_str.length, 128u);
            auto jb = frame_json_begin(s->etch, cap);
            frame_json_lit(jb, "{\"text\":");
            frame_json_quoted(jb, res.typed_text);
            char mid[96];
            const int mn = std::snprintf(mid, sizeof(mid),
                ",\"keyCode\":%u,\"mods\":%u,\"repeat\":%s,\"vt\":",
                res.key_pressed, uint32_t(res.key_mods), res.key_repeat ? "true" : "false");
            if (mn > 0) frame_json_raw(jb, mid, uint32_t(mn));
            frame_json_quoted(jb, vt_str);
            frame_json_lit(jb, "}");
            const EtchStr payload = frame_json_finish(jb);
            if (payload.length > 0u) {
                queue_slice_event(s, events, spec.on_input_action, spec.on_input_handler, payload);
            }
        }
        if (res.pasted_text.length > 0u && has_event(spec.on_paste_action, spec.on_paste_handler)) {
            const uint32_t cap = frame_json_cap(res.pasted_text.length, 32u);
            auto jb = frame_json_begin(s->etch, cap);
            frame_json_lit(jb, "{\"text\":");
            frame_json_quoted(jb, res.pasted_text);
            frame_json_lit(jb, "}");
            const EtchStr payload = frame_json_finish(jb);
            if (payload.length > 0u) {
                queue_slice_event(s, events, spec.on_paste_action, spec.on_paste_handler, payload);
            }
        }
        if ((res.mouse_down || res.mouse_released || res.mouse_moved) &&
            has_event(spec.on_mouse_action, spec.on_mouse_handler)) {
            char sgr[48] = {};
            const bool pressed = res.mouse_down || (res.mouse_moved && res.mouse_button != 0u);
            const uint32_t slen = etch_terminal_encode_mouse_sgr(res.mouse_button, res.hovered_col, res.hovered_row,
                                                                 etch_key_mods(), pressed, res.mouse_moved,
                                                                 sgr, sizeof(sgr));
            const uint32_t cap = frame_json_cap(slen, 140u);
            auto jb = frame_json_begin(s->etch, cap);
            char head[128];
            const int hn = std::snprintf(head, sizeof(head),
                "{\"button\":%u,\"col\":%d,\"row\":%d,\"down\":%s,\"released\":%s,\"moved\":%s,\"sgr\":",
                uint32_t(res.mouse_button), res.hovered_col, res.hovered_row,
                res.mouse_down ? "true" : "false",
                res.mouse_released ? "true" : "false",
                res.mouse_moved ? "true" : "false");
            if (hn > 0) frame_json_raw(jb, head, uint32_t(hn));
            frame_json_quoted(jb, {sgr, slen < sizeof(sgr) ? slen : uint32_t(sizeof(sgr) - 1u), false});
            frame_json_lit(jb, "}");
            const EtchStr payload = frame_json_finish(jb);
            if (payload.length > 0u) {
                queue_slice_event(s, events, spec.on_mouse_action, spec.on_mouse_handler, payload);
            }
        }
    }

    etch_end_box();
    etch_end_box();
}

void inlay_ui_draw_avatar_widget(InlaySurface* s, uint32_t index, const InlayUiNode& node, const NodeStyle& st,
                        uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.avatar_spec_count) return;
    const AvatarSpec& spec = s->tree.avatar_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    float sz = std::fmin(256.f, std::fmax(12.f, spec.size_px));
    if ((st.flags2 & Nf2WExplicit) && st.w_kind == ETCH_SIZING_FIXED && st.w_val >= 12.f) {
        sz = std::fmin(256.f, st.w_val);
    }
    const bool is_squircle = spec.squircle;
    const float rad = is_squircle ? std::round(sz * 0.28f) : (sz * 0.5f);
    const bool focusable = (st.flags & NfDisabled) == 0u &&
        ((st.flags & NfClickable) != 0u ||
         (cold && has_event(cold->on_focus_action, cold->on_focus_handler)));

    const CoreNodeExtra* extra = inlay_ui_get_core_extra(s, index);
    auto root = etch_box_desc_default();
    root.id = id;
    root.width = etch_sizing_fixed(sz);
    root.height = etch_sizing_fixed(sz);
    root.align_x = ETCH_ALIGN_X_CENTER;
    root.align_y = ETCH_ALIGN_Y_CENTER;
    root.focusable = focusable;
    if (cold && (cold->cflags & CfPointerPassthrough) != 0u) {
        root.pointer_passthrough = true;
    } else if (!focusable && !inlay_ui_node_captures_pointer(s, st, cold, extra)) {
        root.hitbox_behavior = ETCH_HITBOX_PASSIVE;
    }
    if (cold && (cold->cflags & CfHasMargin)) root.margin = cold->margin;
    if (cold && (cold->cflags3 & Cf3HasPositionMode)) {
        root.position_mode = static_cast<EtchPositionMode>(cold->position_mode);
    }
    if (cold && (cold->cflags3 & Cf3ScrollWithParent)) root.absolute_scrolls_with_parent = true;
    if (cold && (cold->cflags2 & Cf2HasInsets)) root.insets = cold->insets;
    if (st.flags & NfHasAlignSelf) root.align_self = static_cast<EtchAlignSelf>(st.align_self);
    if ((st.flags & NfHasOpacity) && !use_layer) root.opacity = st.opacity;
    etch_begin_box(&root);

    const EtchColor ring_col = spec.has_ring
        ? resolve_ref(spec.ring_color, theme, theme.accent)
        : (st.border_color.set ? inlay_ui_resolve_color(st.border_color, theme, theme.border_subtle)
                               : etch_rgba8(255, 255, 255, inlay_is_dark_theme(theme) ? 30 : 40));
    const float ring_w = spec.has_ring ? 2.f
                       : (st.flags & NfHasBorderWidth) ? std::fmax(0.f, st.border_width)
                                                       : 1.f;

    InlayImageResult resolved_img = {};
    const bool has_resolved_src = !spec.has_sprite && spec.src.len > 0u &&
        inlay_ui_resolve_image(s, node.text, inlay_ui_slice(s, spec.src), &resolved_img);

    if ((spec.has_sprite && spec.sprite_id != ETCH_INVALID_SPRITE) || has_resolved_src) {
        auto img = etch_image_desc_default();
        img.id = etch_id_index(id, 0xA701u);
        if (has_resolved_src) img.texture = resolved_img.texture;
        else img.sprite_id = spec.sprite_id;
        img.width = etch_sizing_fixed(sz);
        img.height = etch_sizing_fixed(sz);
        img.radius = etch_corners_all(rad);
        img.continuous_corners = is_squircle;
        img.border_color = ring_col;
        img.border_width = ring_w;
        img.fit = ETCH_IMAGE_FIT_COVER;
        etch_image(&img);
    } else {
        const EtchStr init_in = inlay_ui_slice(s, spec.initials);
        const EtchStr seed = node.text.length > 0u ? node.text : init_in;
        const uint32_t h = inlay_fnv1a_32(seed.chars, seed.length);
        const float hue = float(h % 360u);
        const EtchColor auto_bg = etch_color_oklch(inlay_is_dark_theme(theme) ? 0.54f : 0.56f, 0.145f, hue, 1.0f);
        const EtchColor disc_bg = resolve_ref(st.bg, theme, auto_bg);
        const EtchColor fg = resolve_ref(st.color, theme, etch_color_white(255u));

        char init_buf[12] = {};
        uint32_t cp_count = 1u;
        const uint32_t init_bytes = extract_avatar_initials(init_in, node.text, init_buf, &cp_count);

        auto disc = etch_box_desc_default();
        disc.id = etch_id_index(id, 0xA702u);
        disc.width = etch_sizing_fixed(sz);
        disc.height = etch_sizing_fixed(sz);
        disc.align_x = ETCH_ALIGN_X_CENTER;
        disc.align_y = ETCH_ALIGN_Y_CENTER;
        disc.background = disc_bg;
        disc.border_color = ring_col;
        disc.border_width = ring_w;
        disc.radius = etch_corners_all(rad);
        disc.continuous_corners = is_squircle;
        disc.clip_children = true;
        disc.pointer_passthrough = true;
        etch_begin_box(&disc);

        auto td = etch_text_desc_default();
        td.font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SEMIBOLD);
        td.font_size_px = std::fmax(9.f, std::round(sz * (cp_count > 1u ? 0.37f : 0.43f)));
        td.color = fg;
        td.wrap = false;
        etch_text(inlay_ui_frame_text(s, {init_buf, init_bytes, false}), &td);

        etch_end_box();
    }

    if (spec.status != AvatarStatusNone) {
        const float dot_sz = std::fmax(8.f, std::round(sz * 0.27f));
        const float halo_w = std::fmax(1.5f, std::round(sz * 0.06f));
        EtchColor dot_col = theme.text_muted;
        switch (spec.status) {
            case AvatarStatusOnline:
                dot_col = inlay_is_dark_theme(theme) ? etch_rgb_hex(0x34C77Bu, 255u) : etch_rgb_hex(0x1E7E4Cu, 255u);
                break;
            case AvatarStatusBusy:    dot_col = theme.danger; break;
            case AvatarStatusAway:    dot_col = theme.warning; break;
            case AvatarStatusOffline: dot_col = theme.text_muted; break;
            default: break;
        }
        dot_col = resolve_ref(spec.status_color, theme, dot_col);

        auto dot = etch_box_desc_default();
        dot.id = etch_id_index(id, 0xA703u);
        dot.width = etch_sizing_fixed(dot_sz);
        dot.height = etch_sizing_fixed(dot_sz);
        dot.radius = etch_corners_all(dot_sz * 0.5f);
        dot.background = dot_col;
        dot.border_color = theme.bg_surface;
        dot.border_width = halo_w;
        dot.border_align = ETCH_BORDER_OUTSIDE;
        dot.attach_to = ETCH_ATTACH_PARENT;
        dot.anchor_parent = ETCH_ANCHOR_BOTTOM_RIGHT;
        dot.anchor_element = ETCH_ANCHOR_BOTTOM_RIGHT;
        dot.floating_offset = {0.5f, 0.5f};
        dot.z_index = 2;
        dot.pointer_passthrough = true;
        etch_box(&dot);
    }

    etch_end_box();

    inlay_ui_dispatch_box_interaction(s, index, id, events);
}

void inlay_ui_draw_accordion_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                           uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const bool controlled = (st.flags2 & Nf2HasOpen) != 0u;
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 14.f;
    const uint16_t font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SEMIBOLD);

    if (!controlled && !disabled) {
        auto cd = etch_collapsible_desc_default();
        cd.id = id;
        cd.title = inlay_ui_frame_text(s, node.text);
        cd.icon_id = (st.flags2 & Nf2HasIcon) ? st.icon_id : uint16_t(ETCH_INVALID_ICON);
        cd.default_open = (st.flags2 & Nf2DefaultOpen) != 0u;
        cd.header_height_px = 38.f;
        cd.font_size_px = font_px;
        cd.font_id = font_id;
        cd.header_padding = etch_padding_xy(12.f, 0.f);
        cd.body_padding = (st.flags & NfHasPadding) ? st.padding : etch_padding_xy(14.f, 12.f);
        cd.body_gap = (st.flags & NfHasGap) ? st.gap : 8.f;
        if (st.flags & NfRadiusSet) cd.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_control_px);
        if (st.bg.set) {
            cd.header_bg = inlay_ui_resolve_color(st.bg, theme, theme.surface_subtle);
            cd.body_bg = cd.header_bg;
        }
        if (cold && cold->hover_bg.set) {
            cd.header_hover_bg = inlay_ui_resolve_color(cold->hover_bg, theme, theme.surface_subtle_hover);
        }
        if (st.border_color.set) cd.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_subtle);
        if (st.flags & NfHasBorderWidth) cd.border_width = std::fmax(0.f, st.border_width);
        cd.text_color = resolve_ref(st.color, theme, theme.text_primary);
        cd.spring_spec = etch_spring_spec_snappy();

        const EtchCollapsibleResult cr = etch_begin_collapsible(&cd);
        if (cr.visible) {
            const bool prev_col = s->draw_parent_col;
            s->draw_parent_col = true;
            for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
                inlay_ui_draw_node(s, at, id, theme, events);
            }
            s->draw_parent_col = prev_col;
            etch_end_collapsible();
        }
        if (cr.toggled && has_event(st.action, st.handler)) {
            auto jb = frame_json_begin(s->etch, 24u);
            frame_json_lit(jb, "{\"open\":");
            frame_json_bool(jb, cr.open);
            frame_json_lit(jb, "}");
            queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb));
        }
        return;
    }

    // Controlled (or disabled) Accordion with animated chevron + etch_begin_collapse.
    const bool is_open = controlled ? ((st.flags & NfOpen) != 0u) : ((st.flags2 & Nf2DefaultOpen) != 0u);
    const uint32_t hdr_id = etch_id_index(id, 0xACC1u);
    const uint32_t body_id = etch_id_index(id, 0xACC2u);
    const float chev_t = std::fmin(1.f, std::fmax(0.f, etch_spring(
        etch_id_index(id, 0xACC3u), is_open ? 1.f : 0.f, etch_spring_spec_snappy())));

    const EtchColor hdr_bg = resolve_ref(st.bg, theme, theme.surface_subtle);
    const EtchColor hdr_hover = (cold && cold->hover_bg.set)
        ? inlay_ui_resolve_color(cold->hover_bg, theme, theme.surface_subtle_hover)
        : theme.surface_subtle_hover;
    const EtchColor text_col = disabled ? theme.text_disabled : resolve_ref(st.color, theme, theme.text_primary);
    const EtchColor icon_col = disabled ? theme.text_disabled : theme.accent;

    auto outer = etch_box_desc_default();
    outer.axis = ETCH_AXIS_COL;
    outer.width = etch_sizing_grow(0.f, 0.f);
    outer.height = etch_sizing_fit(0.f, 0.f);
    outer.background = is_open ? theme.surface_subtle_body : EtchColor{};
    outer.border_color = theme.border_subtle;
    outer.border_width = 1.f;
    outer.radius = etch_corners_all(theme.radius_control_px);
    outer.continuous_corners = true;
    outer.clip_children = true;
    inlay_ui_populate_box_desc(s, st, theme, id, outer, use_layer);
    outer.axis = ETCH_AXIS_COL;
    outer.padding = etch_padding_all(0.f);
    outer.gap = 0.f;

    etch_begin_box(&outer);

    const bool hov = !disabled && etch_hovered(hdr_id);
    auto hdr = etch_box_desc_default();
    hdr.id = hdr_id;
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_grow(0.f, 0.f);
    hdr.height = etch_sizing_fixed(38.f);
    hdr.padding = etch_padding_xy(12.f, 0.f);
    hdr.gap = 8.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.background = hov ? hdr_hover : hdr_bg;
    hdr.focusable = !disabled;
    etch_begin_box(&hdr);

    // Animated chevron rotating 0 -> 90 deg smoothly.
    auto chev = etch_box_desc_default();
    chev.width = etch_sizing_fixed(14.f);
    chev.height = etch_sizing_fixed(38.f);
    etch_begin_box(&chev);
    const float angle = chev_t * 1.57079633f;
    const float cs = std::cos(angle);
    const float sn = std::sin(angle);
    const EtchVec2 base_pts[3] = {{-2.f, -4.f}, {2.f, 0.f}, {-2.f, 4.f}};
    EtchVec2 pts[3] = {};
    for (uint32_t i = 0u; i < 3u; ++i) {
        pts[i] = {7.f + base_pts[i].x * cs - base_pts[i].y * sn,
                  19.f + base_pts[i].x * sn + base_pts[i].y * cs};
    }
    auto pl = etch_polyline_desc_default();
    pl.points = pts;
    pl.point_count = 3u;
    pl.color = icon_col;
    pl.thickness = 1.5f;
    etch_draw_polyline(&pl);
    etch_end_box();

    if ((st.flags2 & Nf2HasIcon) && st.icon_id != ETCH_INVALID_ICON) {
        auto ic = etch_icon_desc_default();
        ic.icon_id = st.icon_id;
        ic.size_px = 14.f;
        ic.color = icon_col;
        etch_icon(&ic);
    }

    auto td = etch_text_desc_default();
    td.font_size_px = font_px;
    td.font_id = font_id;
    td.color = text_col;
    td.wrap = false;
    etch_text(inlay_ui_frame_text(s, node.text), &td);

    etch_end_box();

    if (!disabled) {
        if (hov) etch_set_cursor(ETCH_CURSOR_HAND);
        if (is_activated(hdr_id) && has_event(st.action, st.handler)) {
            auto jb = frame_json_begin(s->etch, 24u);
            frame_json_lit(jb, "{\"open\":");
            frame_json_bool(jb, !is_open);
            frame_json_lit(jb, "}");
            queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
        }
    }

    auto col = etch_collapse_desc_default();
    col.id = body_id;
    col.open = is_open;
    col.spring = etch_spring_spec_snappy();
    col.fade_content = true;
    col.width = etch_sizing_grow(0.f, 0.f);
    if (etch_begin_collapse(&col)) {
        auto body = etch_box_desc_default();
        body.axis = ETCH_AXIS_COL;
        body.width = etch_sizing_grow(0.f, 0.f);
        body.height = etch_sizing_fit(0.f, 0.f);
        body.padding = (st.flags & NfHasPadding) ? st.padding : etch_padding_xy(14.f, 12.f);
        body.gap = (st.flags & NfHasGap) ? st.gap : 8.f;
        etch_begin_box(&body);
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = true;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        etch_end_box();
        etch_end_collapse();
    }

    etch_end_box();
}

void inlay_ui_draw_skeleton_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                          const EtchTheme& theme, bool use_layer) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.skeleton_spec_count) return;
    const SkeletonSpec& spec = s->tree.skeleton_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    const EtchColor c0 = resolve_ref(st.bg, theme, theme.surface_subtle);
    const EtchColor c1 = resolve_ref(spec.shimmer_color, theme, theme.surface_subtle_hover);
    const float pulse = spec.animated ? eval_skeleton_pulse(s, id) : 0.f;
    const EtchColor fill = spec.animated ? etch_color_lerp_oklab(c0, c1, pulse) : c0;

    if (spec.shape == SkeletonCircle) {
        float d = 40.f;
        if ((st.flags2 & Nf2WExplicit) && st.w_kind == ETCH_SIZING_FIXED && st.w_val > 0.f) d = st.w_val;
        else if ((st.flags2 & Nf2HExplicit) && st.h_kind == ETCH_SIZING_FIXED && st.h_val > 0.f) d = st.h_val;

        auto box = etch_box_desc_default();
        box.width = etch_sizing_fixed(d);
        box.height = etch_sizing_fixed(d);
        box.radius = etch_corners_all(d * 0.5f);
        inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
        if (!box.pointer_passthrough) box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        if ((st.flags & NfRadiusSet) == 0u) box.radius = etch_corners_all(d * 0.5f);
        box.background = fill;
        etch_box(&box);
        return;
    }

    if (spec.shape == SkeletonText) {
        auto outer = etch_box_desc_default();
        outer.axis = ETCH_AXIS_COL;
        outer.width = etch_sizing_grow(0.f, 0.f);
        outer.height = etch_sizing_fit(0.f, 0.f);
        outer.gap = (st.flags & NfHasGap) ? st.gap : spec.line_gap_px;
        inlay_ui_populate_box_desc(s, st, theme, id, outer, use_layer);
        if (!outer.pointer_passthrough) outer.hitbox_behavior = ETCH_HITBOX_PASSIVE;
        outer.axis = ETCH_AXIS_COL;
        outer.background = etch_color_transparent();
        outer.border_width = 0.f;
        outer.height = etch_sizing_fit(0.f, 0.f);

        etch_begin_box(&outer);
        const float line_h = ((st.flags2 & Nf2HExplicit) && st.h_kind == ETCH_SIZING_FIXED && st.h_val > 0.f)
            ? st.h_val
            : 13.f;
        const EtchCorners bar_r = (st.flags & NfRadiusSet)
            ? inlay_ui_resolve_corners(st, cold, theme, 4.f)
            : etch_corners_all(4.f);
        const uint32_t count = spec.lines > 0u ? uint32_t(spec.lines) : 1u;

        for (uint32_t i = 0u; i < count; ++i) {
            auto bar = etch_box_desc_default();
            bar.id = etch_id_index(id, 0x5CE0u + i);
            bar.hitbox_behavior = ETCH_HITBOX_PASSIVE;
            bar.width = (count > 1u && i + 1u == count) ? etch_sizing_percent(0.65f) : etch_sizing_grow(0.f, 0.f);
            bar.height = etch_sizing_fixed(line_h);
            bar.radius = bar_r;
            bar.background = fill;
            etch_box(&bar);
        }
        etch_end_box();
        return;
    }

    // Default: SkeletonRect
    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0.f, 0.f);
    box.height = etch_sizing_fixed(20.f);
    box.radius = etch_corners_all(theme.radius_small_px);
    box.continuous_corners = true;
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    if (!box.pointer_passthrough) box.hitbox_behavior = ETCH_HITBOX_PASSIVE;
    box.background = fill;
    etch_box(&box);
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
        const bool ok_items = parse_choice_items(s, items_v, &spec.item_off, &spec.item_cnt);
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
        const bool ok_items = parse_choice_items(s, items_v, &spec.item_off, &spec.item_cnt);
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
            spec.value = inlay_ui_string_slice_prop(s, props, "value");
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

void inlay_ui_draw_radio_group_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                             const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.radio_group_spec_count) return;
    const RadioGroupSpec& spec = s->tree.radio_group_specs[st.ext_idx];
    UncontrolledControlSlot* rg_us = spec.has_value ? nullptr : inlay_ui_find_or_add_uncontrolled(s, id);
    if (rg_us && !rg_us->initialized) {
        rg_us->initialized = true;
        if (spec.has_default_value) {
            inlay_ui_uncontrolled_set_str(rg_us, inlay_ui_slice(s, spec.default_value));
        }
    }
    EtchStr cur_val = spec.has_value
        ? inlay_ui_slice(s, spec.value)
        : (rg_us && rg_us->str_val ? EtchStr{rg_us->str_val, rg_us->str_len, false} : EtchStr{});
    const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.5f;

    auto wrap = etch_box_desc_default();
    wrap.axis = spec.horizontal ? ETCH_AXIS_ROW : ETCH_AXIS_COL;
    wrap.width = etch_sizing_fit(0.f, 0.f);
    wrap.height = etch_sizing_fit(0.f, 0.f);
    wrap.gap = (st.flags & NfHasGap) ? st.gap : (spec.horizontal ? 14.f : 8.f);
    inlay_ui_populate_box_desc(s, st, theme, id, wrap, use_layer);
    wrap.axis = spec.horizontal ? ETCH_AXIS_ROW : ETCH_AXIS_COL;
    etch_begin_box(&wrap);

    uint32_t first_rid = id;
    for (uint32_t i = 0u; i < spec.item_cnt; ++i) {
        const ChoiceItemSpec& item = s->tree.choice_items[spec.item_off + i];
        const EtchStr iv = inlay_ui_slice(s, item.value);
        const EtchStr il = inlay_ui_slice(s, item.label);
        const bool selected = (cur_val.length == iv.length) &&
                              (!cur_val.length || std::memcmp(cur_val.chars, iv.chars, cur_val.length) == 0);
        const bool dis = item.disabled || ((st.flags & NfDisabled) != 0u);
        const uint32_t rid = etch_id_index(id, 0xA100u + i);
        if (i == 0u) first_rid = rid;

        auto row = etch_box_desc_default();
        row.id = rid;
        row.axis = ETCH_AXIS_ROW;
        row.width = etch_sizing_fit(0.f, 0.f);
        row.height = etch_sizing_fit(0.f, 0.f);
        row.gap = 8.f;
        row.align_y = ETCH_ALIGN_Y_CENTER;
        row.focusable = !dis;
        etch_begin_box(&row);

        etch_emit_a11y_node(rid, ETCH_A11Y_BUTTON, inlay_ui_frame_text(s, il), {},
                            selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u, dis ? 0u : 3u, 0.f, {});

        auto dot_outer = etch_box_desc_default();
        dot_outer.width = etch_sizing_fixed(16.f);
        dot_outer.height = etch_sizing_fixed(16.f);
        dot_outer.radius = etch_corners_all(8.f);
        dot_outer.border_width = selected ? 2.f : 1.5f;
        dot_outer.border_color = dis ? theme.border_subtle : (selected ? theme.accent : theme.border_control);
        dot_outer.align_x = ETCH_ALIGN_X_CENTER;
        dot_outer.align_y = ETCH_ALIGN_Y_CENTER;
        etch_begin_box(&dot_outer);
        if (selected) {
            auto dot_inner = etch_box_desc_default();
            dot_inner.width = etch_sizing_fixed(8.f);
            dot_inner.height = etch_sizing_fixed(8.f);
            dot_inner.radius = etch_corners_all(4.f);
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
            if (is_activated(rid) && !selected) {
                if (rg_us) {
                    inlay_ui_uncontrolled_set_str(rg_us, iv);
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

    if (inlay_ui_ext(s)->active_form && spec.field_name.len > 0u) {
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
    const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;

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
            : ((cur_val.length == iv.length) && (!cur_val.length || std::memcmp(cur_val.chars, iv.chars, cur_val.length) == 0));
        const bool dis = item.disabled || ((st.flags & NfDisabled) != 0u);
        const uint32_t tid = etch_id_index(id, 0xB200u + i);

        auto seg = etch_box_desc_default();
        seg.id = tid;
        seg.axis = ETCH_AXIS_ROW;
        seg.width = etch_sizing_fit(0.f, 0.f);
        seg.height = etch_sizing_fixed(28.f);
        seg.padding = etch_padding_xy(10.f, 0.f);
        seg.gap = 5.f;
        seg.align_y = ETCH_ALIGN_Y_CENTER;
        seg.radius = etch_corners_all(std::fmax(2.f, theme.radius_control_px - 2.f));
        seg.background = active ? theme.surface_selected : EtchColor{};
        seg.hover_background = active ? theme.surface_selected : theme.surface_hover;
        seg.focusable = !dis;
        etch_begin_box(&seg);

        if (item.has_icon && item.icon_id != ETCH_INVALID_ICON) {
            auto ic = etch_icon_desc_default();
            ic.icon_id = item.icon_id;
            ic.size_px = 13.f;
            ic.color = active ? theme.accent : theme.text_secondary;
            etch_icon(&ic);
        }
        auto td = etch_text_desc_default();
        td.font_size_px = font_px;
        td.font_id = active ? uint16_t(ETCH_FONT_MEDIUM) : uint16_t(ETCH_FONT_SANS);
        td.color = dis ? theme.text_disabled : (active ? theme.text_primary : theme.text_secondary);
        td.wrap = false;
        etch_text(inlay_ui_frame_text(s, il), &td);
        etch_end_box();

        if (!dis) {
            if (etch_hovered(tid)) etch_set_cursor(ETCH_CURSOR_HAND);
            if (is_activated(tid) && has_event(spec.on_change_action, spec.on_change_handler)) {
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

    // 1. SV 2D Pad
    const uint32_t sv_id = etch_id_index(id, 0xC001u);
    auto sv_box = etch_box_desc_default();
    sv_box.id = sv_id;
    sv_box.width = etch_sizing_fixed(pad_w);
    sv_box.height = etch_sizing_fixed(pad_h);
    sv_box.radius = etch_corners_all(6.f);
    sv_box.clip_children = true;
    sv_box.focusable = true;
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
    if (etch_pressed(sv_id)) {
        const EtchRect b = etch_element_bounds(sv_id);
        const EtchVec2 p = etch_pointer_pos();
        if (b.w > 1.f && b.h > 1.f) {
            cur_s = std::fmin(1.f, std::fmax(0.f, (p.x - b.x) / b.w));
            cur_v = std::fmin(1.f, std::fmax(0.f, 1.f - (p.y - b.y) / b.h));
            changed = true;
        }
    } else if (etch_focused(sv_id)) {
        if (etch_key_pressed(SDLK_LEFT, true))  { cur_s = std::fmax(0.f, cur_s - 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_RIGHT, true)) { cur_s = std::fmin(1.f, cur_s + 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_UP, true))    { cur_v = std::fmin(1.f, cur_v + 0.05f); changed = true; }
        if (etch_key_pressed(SDLK_DOWN, true))  { cur_v = std::fmax(0.f, cur_v - 0.05f); changed = true; }
    }

    // 2. Hue Slider Bar
    const uint32_t hue_id = etch_id_index(id, 0xC002u);
    auto hue_box = etch_box_desc_default();
    hue_box.id = hue_id;
    hue_box.width = etch_sizing_fixed(pad_w);
    hue_box.height = etch_sizing_fixed(14.f);
    hue_box.radius = etch_corners_all(7.f);
    hue_box.clip_children = true;
    hue_box.focusable = true;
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
    if (etch_pressed(hue_id)) {
        const EtchRect b = etch_element_bounds(hue_id);
        const EtchVec2 p = etch_pointer_pos();
        if (b.w > 1.f) {
            cur_h = std::fmin(359.9f, std::fmax(0.f, ((p.x - b.x) / b.w) * 360.f));
            changed = true;
        }
    } else if (etch_focused(hue_id)) {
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
        auto sw = etch_box_desc_default();
        sw.id = sw_id;
        sw.width = etch_sizing_fixed(20.f);
        sw.height = etch_sizing_fixed(20.f);
        sw.radius = etch_corners_all(5.f);
        sw.background = spec.presets[pi];
        sw.border_width = 1.f;
        sw.border_color = theme.border_subtle;
        sw.focusable = true;
        etch_box(&sw);
        if (etch_hovered(sw_id)) etch_set_cursor(ETCH_CURSOR_HAND);
        if (is_activated(sw_id)) {
            float nh = cur_h, ns = cur_s, nv = cur_v;
            rgb_to_hsv(spec.presets[pi], &nh, &ns, &nv);
            if (ns > 0.001f && nv > 0.001f) cur_h = nh;
            cur_s = ns;
            cur_v = nv;
            changed = true;
        }
    }
    etch_end_box();

    // 4. Preview + Editable Hex Input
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
    hi.submit_on_enter = true;
    const auto hedit = etch_text_input(&hi);
    if (hedit.changed || hedit.submitted) {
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

bool inlay_ui_parse_diff_view_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.diff_specs, s->tree.diff_spec_count,
                                             s->tree.diff_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    DiffViewSpec spec = {};
    spec.mode = 0u;
    spec.context_lines = 3u;
    spec.collapse_unchanged = false;
    spec.word_diff = true;
    spec.show_overview_ruler = true;
    spec.show_line_numbers = true;
    spec.editable = false;
    spec.font_size = 13.f;
    spec.on_gutter_click_handler = INLAY_UI_NONE;
    spec.on_gutter_range_handler = INLAY_UI_NONE;
    spec.on_change_handler = INLAY_UI_NONE;
    spec.on_hunk_handler = INLAY_UI_NONE;

    if (has_props) {
        spec.old_text = inlay_ui_string_slice_prop(s, props, "oldText");
        if (!spec.old_text.len && !JS_HasException(s->js)) spec.old_text = inlay_ui_string_slice_prop(s, props, "original");
        if (JS_HasException(s->js)) return false;
        spec.new_text = inlay_ui_string_slice_prop(s, props, "newText");
        if (!spec.new_text.len && !JS_HasException(s->js)) spec.new_text = inlay_ui_string_slice_prop(s, props, "modified");
        if (JS_HasException(s->js)) return false;
        spec.language = inlay_ui_string_slice_prop(s, props, "language");
        if (JS_HasException(s->js)) return false;
        spec.file_path = inlay_ui_string_slice_prop(s, props, "filePath");
        if (!spec.file_path.len && !JS_HasException(s->js)) spec.file_path = inlay_ui_string_slice_prop(s, props, "title");
        if (JS_HasException(s->js)) return false;

        peek_str_prop(s, props, "mode", [&](const char* ch, size_t n) noexcept {
            if (inlay_ui_str_eq(ch, n, "unified") || inlay_ui_str_eq(ch, n, "inline")) {
                spec.mode = 1u;
                return true;
            }
            spec.mode = 0u;
            return true;
        });
        inlay_ui_opt_uint_prop(s, props, "contextLines", 64u, &spec.context_lines);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_bool_prop(s, props, "collapseUnchanged", &spec.collapse_unchanged);
        inlay_ui_opt_bool_prop(s, props, "wordDiff", &spec.word_diff);
        inlay_ui_opt_bool_prop(s, props, "showOverviewRuler", &spec.show_overview_ruler);
        inlay_ui_opt_bool_prop(s, props, "showLineNumbers", &spec.show_line_numbers);
        inlay_ui_opt_bool_prop(s, props, "editable", &spec.editable);
        if (inlay_ui_opt_number_prop(s, props, "fontSize", &spec.font_size, false, 8.0, 48.0)) spec.has_font_size = true;
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onGutterClick", &spec.on_gutter_click_action, &spec.on_gutter_click_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onGutterRange", &spec.on_gutter_range_action, &spec.on_gutter_range_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onChange", &spec.on_change_action, &spec.on_change_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onHunkAction", &spec.on_hunk_action, &spec.on_hunk_handler);
        if (JS_HasException(s->js)) return false;

        const JSValue ha_v = JS_GetPropertyStr(s->js, props, "hunkActions");
        if (JS_IsArray(ha_v)) {
            uint32_t raw_len = 0u;
            if (read_array_length(s, ha_v, &raw_len) && raw_len > 0u) {
                const uint32_t take = raw_len > 8u ? 8u : raw_len;
                for (uint32_t i = 0u; i < take; ++i) {
                    const JSValue el = JS_GetPropertyUint32(s->js, ha_v, i);
                    if (JS_IsObject(el) && !JS_IsNull(el)) {
                        TextSlice aid = inlay_ui_string_slice_prop(s, el, "id");
                        TextSlice lbl = inlay_ui_string_slice_prop(s, el, "label");
                        if (!lbl.len) lbl = aid;
                        if (!aid.len) aid = lbl;
                        if (aid.len > 0u) {
                            spec.hunk_actions[spec.hunk_action_cnt++] = {aid, lbl};
                        }
                    }
                    JS_FreeValue(s->js, el);
                }
            }
        }
        JS_FreeValue(s->js, ha_v);
        if (JS_HasException(s->js)) return false;

        const JSValue ann_v = JS_GetPropertyStr(s->js, props, "annotations");
        if (JS_IsArray(ann_v)) {
            uint32_t raw_len = 0u;
            if (read_array_length(s, ann_v, &raw_len) && raw_len > 0u) {
                const uint32_t take = raw_len > 64u ? 64u : raw_len;
                const uint32_t off = inlay_ui_alloc_pool(s, s->tree.diff_annotations, s->tree.diff_annotation_count,
                                                         s->tree.diff_annotation_cap, take, 2048u);
                if (off == INLAY_UI_NONE) { JS_FreeValue(s->js, ann_v); return false; }
                spec.ann_off = off;
                spec.ann_cnt = take;
                for (uint32_t i = 0u; i < take; ++i) {
                    DiffAnnotationItem it = {};
                    it.is_new_side = true;
                    it.height = 54.f;
                    const JSValue el = JS_GetPropertyUint32(s->js, ann_v, i);
                    if (JS_IsObject(el) && !JS_IsNull(el)) {
                        inlay_ui_opt_uint_prop(s, el, "line", 10000000u, &it.line);
                        inlay_ui_opt_number_prop(s, el, "height", &it.height, false, 24.0, 1024.0);
                        peek_str_prop(s, el, "side", [&](const char* ch, size_t n) noexcept {
                            if (inlay_ui_str_eq(ch, n, "old") || inlay_ui_str_eq(ch, n, "left")) {
                                it.is_new_side = false; return true;
                            }
                            it.is_new_side = true; return true;
                        });
                        it.author = inlay_ui_string_slice_prop(s, el, "author");
                        it.body = inlay_ui_string_slice_prop(s, el, "body");
                        parse_color_prop(s, el, "color", &it.color);
                    }
                    JS_FreeValue(s->js, el);
                    s->tree.diff_annotations[off + i] = it;
                }
            }
        }
        JS_FreeValue(s->js, ann_v);
        if (JS_HasException(s->js)) return false;
    }

    s->tree.diff_specs[idx] = spec;
    return true;
}

void inlay_ui_draw_diff_view_widget(InlaySurface* s, const NodeStyle& st, uint32_t id,
                           const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.diff_spec_count) return;
    const DiffViewSpec& spec = s->tree.diff_specs[st.ext_idx];
    const EtchStr old_s = inlay_ui_slice(s, spec.old_text);
    const EtchStr new_s = inlay_ui_slice(s, spec.new_text);

    const bool dark = inlay_is_dark_theme(theme);
    uint64_t dh = inlay_fnv1a_64(old_s.chars, old_s.length);
    dh ^= inlay_fnv1a_64(new_s.chars, new_s.length) * 1099511628211ull;
    dh ^= uint64_t(spec.mode) | (uint64_t(spec.collapse_unchanged ? 1u : 0u) << 2) |
          (uint64_t(spec.word_diff ? 1u : 0u) << 3) | (uint64_t(spec.context_lines) << 4);

    DiffViewCacheEntry* ce = nullptr;
    for (uint32_t i = 0u; i < s->diff_cache_count; ++i) {
        if (s->diff_cache[i].element_id == id) { ce = &s->diff_cache[i]; break; }
    }
    if (!ce) {
        const uint32_t eff_hard = s->desc.max_nodes >= 64u ? s->desc.max_nodes : 64u;
        if (s->diff_cache_count < 64u &&
            inlay_grow_pod(s->diff_cache, s->diff_cache_cap, s->diff_cache_count + 1u, 8u, eff_hard)) {
            ce = &s->diff_cache[s->diff_cache_count++];
            *ce = {};
            ce->element_id = id;
        } else {
            const uint64_t min_protected = s->frame_counter > 1u ? (s->frame_counter - 1u) : s->frame_counter;
            uint32_t victim = INLAY_UI_NONE;
            for (uint32_t i = 0u; i < s->diff_cache_count; ++i) {
                if (s->diff_cache[i].last_used_frame < min_protected &&
                    (victim == INLAY_UI_NONE ||
                     s->diff_cache[i].last_used_frame < s->diff_cache[victim].last_used_frame)) {
                    victim = i;
                }
            }
            if (victim != INLAY_UI_NONE) {
                ce = &s->diff_cache[victim];
                free_diff_cache_entry(*ce);
                *ce = {};
                ce->element_id = id;
            } else if (inlay_grow_pod(s->diff_cache, s->diff_cache_cap, s->diff_cache_count + 1u, 8u, eff_hard)) {
                ce = &s->diff_cache[s->diff_cache_count++];
                *ce = {};
                ce->element_id = id;
            }
        }
    }
    if (!ce) return;
    ce->last_used_frame = s->frame_counter;
    if (!ce->left_buf || ce->diff_hash != dh || ce->mode != spec.mode ||
        ce->collapse_unchanged != spec.collapse_unchanged || ce->word_diff != spec.word_diff ||
        ce->context_lines != spec.context_lines) {
        build_diff_cache(*ce, old_s, new_s, spec, dark);
        ce->diff_hash = dh;
        ce->mode = spec.mode;
        ce->collapse_unchanged = spec.collapse_unchanged;
        ce->word_diff = spec.word_diff;
        ce->context_lines = spec.context_lines;
    } else if (ce->dark != dark) {
        retheme_diff_cache_colors(*ce, dark);
    }

    const uint32_t uni_ed_id = etch_id_index(id, 0xDF10u);
    const uint32_t left_id = etch_id_index(id, 0xDF01u);
    const uint32_t right_id = etch_id_index(id, 0xDF02u);

    auto outer = etch_box_desc_default();
    outer.axis = ETCH_AXIS_COL;
    outer.width = etch_sizing_grow(0.f, 0.f);
    outer.height = etch_sizing_grow(0.f, 0.f);
    outer.background = theme.bg_surface;
    outer.border_color = theme.border_subtle;
    outer.border_width = 1.f;
    outer.radius = etch_corners_all(theme.radius_panel_px);
    outer.clip_children = true;
    inlay_ui_populate_box_desc(s, st, theme, id, outer, use_layer);
    outer.axis = ETCH_AXIS_COL;
    etch_begin_box(&outer);

    const EtchStr fp = inlay_ui_slice(s, spec.file_path);
    if (ce->hunk_count > 0u && ce->active_hunk >= ce->hunk_count) ce->active_hunk = 0u;
    const bool show_header = (fp.length > 0u || ce->hunk_count > 0u || spec.hunk_action_cnt > 0u);
    if (show_header) {
        auto hdr = etch_box_desc_default();
        hdr.axis = ETCH_AXIS_ROW;
        hdr.width = etch_sizing_grow(0.f, 0.f);
        hdr.height = etch_sizing_fixed(32.f);
        hdr.padding = etch_padding_xy(12.f, 0.f);
        hdr.gap = 8.f;
        hdr.align_y = ETCH_ALIGN_Y_CENTER;
        hdr.background = theme.bg_chrome;
        hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
        hdr.border_color = theme.border_subtle;
        etch_begin_box(&hdr);

        auto ftd = etch_text_desc_default();
        ftd.font_id = uint16_t(ETCH_FONT_MONO);
        ftd.font_size_px = 12.f;
        ftd.color = theme.text_primary;
        ftd.wrap = false;
        ftd.ellipsis = true;
        etch_text(fp.length > 0u ? inlay_ui_frame_text(s, fp) : ETCH_STR_LIT("Diff"), &ftd);

        auto sp = etch_box_desc_default();
        sp.width = etch_sizing_grow(0.f, 0.f);
        sp.height = etch_sizing_fixed(1.f);
        etch_box(&sp);

        char abuf[24], rbuf[24];
        const int an = std::snprintf(abuf, sizeof(abuf), "+%u", ce->added_lines);
        const int rn = std::snprintf(rbuf, sizeof(rbuf), "-%u", ce->removed_lines);
        if (an > 0) {
            auto td = etch_text_desc_default();
            td.font_id = uint16_t(ETCH_FONT_MONO);
            td.font_size_px = 11.5f;
            td.color = dark ? etch_rgb_hex(0x4ADE80u, 255u) : etch_rgb_hex(0x15803Du, 255u);
            td.wrap = false;
            etch_text(inlay_ui_frame_text(s, {abuf, uint32_t(an), false}), &td);
        }
        if (rn > 0) {
            auto td = etch_text_desc_default();
            td.font_id = uint16_t(ETCH_FONT_MONO);
            td.font_size_px = 11.5f;
            td.color = dark ? etch_rgb_hex(0xF87171u, 255u) : etch_rgb_hex(0xB91C1Cu, 255u);
            td.wrap = false;
            etch_text(inlay_ui_frame_text(s, {rbuf, uint32_t(rn), false}), &td);
        }

        if (ce->hunk_count > 0u) {
            auto jump_to_hunk = [&](uint32_t hi) {
                if (hi >= ce->hunk_count) return;
                const auto& hk = ce->hunks[hi];
                if (spec.mode == 1u) {
                    etch_code_editor_scroll_to_line(uni_ed_id, hk.uni_start, ETCH_ALIGN_Y_TOP);
                } else {
                    etch_code_editor_scroll_to_line(left_id, hk.split_start, ETCH_ALIGN_Y_TOP);
                    etch_code_editor_scroll_to_line(right_id, hk.split_start, ETCH_ALIGN_Y_TOP);
                }
                etch_request_redraw(s->etch);
            };
            auto pbtn = etch_button_desc_default();
            pbtn.id = etch_id_index(id, 0xDF21u);
            pbtn.variant = ETCH_BUTTON_GHOST;
            pbtn.label = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrPrevLabel, ETCH_STR_LIT("Prev")));
            pbtn.font_size_px = 11.f;
            pbtn.padding = etch_padding_xy(6.f, 2.f);
            if (etch_button(&pbtn)) {
                ce->active_hunk = (ce->active_hunk == 0u) ? (ce->hunk_count - 1u) : (ce->active_hunk - 1u);
                jump_to_hunk(ce->active_hunk);
            }
            char hbuf[32];
            const int hn = std::snprintf(hbuf, sizeof(hbuf), "%u/%u", ce->active_hunk + 1u, ce->hunk_count);
            if (hn > 0) {
                auto htd = etch_text_desc_default();
                htd.font_id = uint16_t(ETCH_FONT_MONO);
                htd.font_size_px = 11.f;
                htd.color = theme.text_muted;
                htd.wrap = false;
                etch_text(inlay_ui_frame_text(s, {hbuf, uint32_t(hn), false}), &htd);
            }
            auto nbtn = etch_button_desc_default();
            nbtn.id = etch_id_index(id, 0xDF22u);
            nbtn.variant = ETCH_BUTTON_GHOST;
            nbtn.label = inlay_ui_frame_text(s, inlay_ui_surface_str(s, InlayUiStrNextLabel, ETCH_STR_LIT("Next")));
            nbtn.font_size_px = 11.f;
            nbtn.padding = etch_padding_xy(6.f, 2.f);
            if (etch_button(&nbtn)) {
                ce->active_hunk = (ce->active_hunk + 1u) % ce->hunk_count;
                jump_to_hunk(ce->active_hunk);
            }
            for (uint32_t ai = 0u; ai < spec.hunk_action_cnt; ++ai) {
                auto abtn = etch_button_desc_default();
                abtn.id = etch_id_index(id, 0xDF30u + ai);
                abtn.label = inlay_ui_frame_text(s, inlay_ui_slice(s, spec.hunk_actions[ai].label));
                abtn.font_size_px = 11.f;
                abtn.padding = etch_padding_xy(7.f, 2.f);
                if (etch_button(&abtn) && events && has_event(spec.on_hunk_action, spec.on_hunk_handler)) {
                    const auto& hk = ce->hunks[ce->active_hunk];
                    const EtchStr aid = inlay_ui_slice(s, spec.hunk_actions[ai].id);
                    auto jb = frame_json_begin(s->etch, frame_json_cap(aid.length, 160u));
                    char p1[64];
                    const int n1 = std::snprintf(p1, sizeof(p1), "{\"hunkIndex\":%u,\"actionId\":", ce->active_hunk);
                    if (n1 > 0) frame_json_lit(jb, p1);
                    frame_json_quoted(jb, aid);
                    char p2[128];
                    const int n2 = std::snprintf(p2, sizeof(p2),
                        ",\"oldStart\":%u,\"oldCount\":%u,\"newStart\":%u,\"newCount\":%u}",
                        hk.old_start, hk.old_count, hk.new_start, hk.new_count);
                    if (n2 > 0) frame_json_lit(jb, p2);
                    const EtchStr payload = frame_json_finish(jb);
                    if (payload.length > 0u) {
                        queue_slice_event(s, events, spec.on_hunk_action, spec.on_hunk_handler, payload, true);
                    }
                }
            }
        }
        etch_end_box();
    }

    const EtchColor row_add_bg = dark ? etch_rgba8(34, 197, 94, 30) : etch_rgba8(22, 163, 74, 24);
    const EtchColor row_del_bg = dark ? etch_rgba8(239, 68, 68, 32) : etch_rgba8(220, 38, 38, 24);
    const EtchColor row_pad_bg = dark
        ? etch_rgba8(255u, 255u, 255u, 8u)
        : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 8u);
    const EtchColor bar_add = dark ? etch_rgba8(74, 222, 128, 220) : etch_rgba8(22, 163, 74, 210);
    const EtchColor bar_del = dark ? etch_rgba8(248, 113, 113, 220) : etch_rgba8(220, 38, 38, 210);

    struct DiffDecoCtx {
        const DiffLineMeta* meta;
        uint32_t count;
        const EditorFoldItem* folds;
        uint32_t fold_count;
        EtchColor add_bg, del_bg, pad_bg, add_bar, del_bar, fold_col;
    };
    auto diff_deco_fn = [](uint32_t line_idx, EtchCodeLineDecoration* out, void* user) -> bool {
        const auto* dc = static_cast<const DiffDecoCtx*>(user);
        if (!dc->meta || line_idx >= dc->count) return false;
        const int8_t k = dc->meta[line_idx].kind;
        const uint32_t orig = dc->meta[line_idx].orig_line;
        if (k == 2) {
            out->row_bg = dc->pad_bg;
            out->hide_line_number = true;
            return true;
        }
        if (orig > 0u) {
            out->has_display_line_number = true;
            out->display_line_number = orig;
        }
        if (k == 1) {
            out->row_bg = dc->add_bg;
            out->gutter_bar_color = dc->add_bar;
            out->gutter_tag = ETCH_STR_LIT("+");
            out->gutter_tag_color = dc->add_bar;
            return true;
        }
        if (k == -1) {
            out->row_bg = dc->del_bg;
            out->gutter_bar_color = dc->del_bar;
            out->gutter_tag = ETCH_STR_LIT("-");
            out->gutter_tag_color = dc->del_bar;
            return true;
        }
        for (uint32_t fi = 0u; fi < dc->fold_count; ++fi) {
            if (dc->folds[fi].start == line_idx) {
                out->gutter_tag = dc->folds[fi].collapsed ? ETCH_STR_LIT(">") : ETCH_STR_LIT("v");
                out->gutter_tag_color = dc->fold_col;
                break;
            }
        }
        return orig > 0u;
    };

    auto toggle_fold_on_gutter = [&](int32_t clicked_line) -> bool {
        if (clicked_line < 0 || !ce->folds || ce->fold_count == 0u) return false;
        const uint32_t uline = static_cast<uint32_t>(clicked_line);
        for (uint32_t fi = 0u; fi < ce->fold_count; ++fi) {
            if (ce->folds[fi].start == uline) {
                ce->folds[fi].collapsed = !ce->folds[fi].collapsed;
                etch_request_redraw(s->etch);
                return true;
            }
        }
        return false;
    };

    const EtchStr lang = spec.language.len > 0u ? inlay_ui_frame_text(s, inlay_ui_slice(s, spec.language)) : EtchStr{};
    const float font_px = spec.has_font_size ? spec.font_size : ((st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f);

    auto emit_gutter_events = [&](const EtchCodeEditorResult& er, const DiffLineMeta* meta, uint32_t mcnt, const char* side) {
        const bool toggled = toggle_fold_on_gutter(er.clicked_gutter_line);
        if (!events) return;
        if (!toggled && er.clicked_gutter_line >= 0 && has_event(spec.on_gutter_click_action, spec.on_gutter_click_handler)) {
            const uint32_t li = static_cast<uint32_t>(er.clicked_gutter_line);
            const uint32_t orig = (meta && li < mcnt) ? meta[li].orig_line : (li + 1u);
            char buf[96];
            const int n = std::snprintf(buf, sizeof(buf),
                "{\"line\":%d,\"side\":\"%s\",\"origLine\":%u}", er.clicked_gutter_line, side, orig);
            if (n > 0) queue_slice_event(s, events, spec.on_gutter_click_action, spec.on_gutter_click_handler,
                                         inlay_ui_frame_text(s, {buf, uint32_t(n), false}), true);
        }
        if (er.gutter_drag_start_line >= 0 && er.gutter_drag_end_line >= 0 &&
            has_event(spec.on_gutter_range_action, spec.on_gutter_range_handler)) {
            char buf[128];
            const int n = std::snprintf(buf, sizeof(buf),
                "{\"startLine\":%d,\"endLine\":%d,\"dragging\":%s,\"side\":\"%s\"}",
                er.gutter_drag_start_line, er.gutter_drag_end_line, er.gutter_dragging ? "true" : "false", side);
            if (n > 0) queue_slice_event(s, events, spec.on_gutter_range_action, spec.on_gutter_range_handler,
                                         inlay_ui_frame_text(s, {buf, uint32_t(n), false}));
        }
    };

    auto apply_annotations = [&](uint32_t ed_id, bool want_new_side, bool any_side) {
        if (spec.ann_cnt == 0u || spec.ann_off + spec.ann_cnt > s->tree.diff_annotation_count) {
            etch_code_editor_clear_view_zones(ed_id);
            return;
        }
        EtchCodeViewZone zones[64] = {};
        uint32_t zcnt = 0u;
        for (uint32_t ai = 0u; ai < spec.ann_cnt && zcnt < 64u; ++ai) {
            const auto& an = s->tree.diff_annotations[spec.ann_off + ai];
            if (!any_side && an.is_new_side != want_new_side) continue;
            EtchCodeViewZone z = etch_code_view_zone_default();
            z.zone_id = ai + 1u;
            z.after_line = an.line;
            z.height_px = an.height;
            z.fill_color = an.color.set ? inlay_ui_resolve_color(an.color, theme, theme.bg_elevated) : theme.bg_elevated;
            zones[zcnt++] = z;
        }
        if (zcnt > 0u) etch_code_editor_set_view_zones(ed_id, zones, zcnt);
        else etch_code_editor_clear_view_zones(ed_id);
    };

    auto draw_annotation_zones = [&](uint32_t ed_id, bool want_new_side, bool any_side) {
        if (spec.ann_cnt == 0u || spec.ann_off + spec.ann_cnt > s->tree.diff_annotation_count) return;
        for (uint32_t ai = 0u; ai < spec.ann_cnt; ++ai) {
            const auto& an = s->tree.diff_annotations[spec.ann_off + ai];
            if (!any_side && an.is_new_side != want_new_side) continue;
            if (!etch_code_editor_begin_view_zone(ed_id, ai + 1u)) continue;
            auto card = etch_box_desc_default();
            card.axis = ETCH_AXIS_COL;
            card.width = etch_sizing_grow(0.f, 0.f);
            card.height = etch_sizing_grow(0.f, 0.f);
            card.padding = etch_padding_xy(10.f, 6.f);
            card.gap = 3.f;
            card.border_sides = {3.f, 0.f, 0.f, 0.f};
            card.border_color = an.color.set ? inlay_ui_resolve_color(an.color, theme, theme.accent) : theme.accent;
            card.background = theme.bg_elevated;
            etch_begin_box(&card);
            if (an.author.len > 0u) {
                auto at = etch_text_desc_default();
                at.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
                at.font_size_px = 11.5f;
                at.color = theme.accent;
                at.wrap = false;
                etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, an.author)), &at);
            }
            if (an.body.len > 0u) {
                auto bt = etch_text_desc_default();
                bt.font_size_px = 12.f;
                bt.color = theme.text_primary;
                bt.wrap = true;
                etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, an.body)), &bt);
            }
            etch_end_box();
            etch_code_editor_end_view_zone();
        }
    };

    if (spec.mode == 1u) {
        const uint32_t ed_id = uni_ed_id;
        auto ed = etch_code_editor_desc_default();
        ed.id = ed_id;
        ed.buffer = ce->unified_buf;
        ed.width = etch_sizing_grow(0.f, 0.f);
        ed.height = etch_sizing_grow(0.f, 0.f);
        ed.font_size_px = font_px;
        ed.read_only = true;
        ed.show_line_numbers = spec.show_line_numbers;
        ed.show_overview_ruler = spec.show_overview_ruler;
        ed.gutter_tag_width_px = 16.f;
        ed.border_width = 0.f;
        ed.language = lang;
        if (s->code_tok_fn) { ed.tokenizer = s->code_tok_fn; ed.tokenizer_user_data = s->code_tok_user_data; }
        auto* dc = static_cast<DiffDecoCtx*>(etch_frame_arena_alloc(s->etch, sizeof(DiffDecoCtx), alignof(DiffDecoCtx)));
        if (dc) {
            *dc = {ce->unified_meta, ce->unified_line_count, ce->folds, ce->fold_count,
                   row_add_bg, row_del_bg, row_pad_bg, bar_add, bar_del, theme.text_muted};
            ed.line_decorator = diff_deco_fn;
            ed.line_decorator_user_data = dc;
        }
        if (ce->unified_hl_count > 0u) etch_code_editor_set_inline_highlights(ed_id, ce->unified_hls, ce->unified_hl_count);
        else etch_code_editor_clear_inline_highlights(ed_id);
        if (spec.show_overview_ruler && ce->marker_count > 0u) etch_code_editor_set_overview_markers(ed_id, ce->markers, ce->marker_count);
        else etch_code_editor_clear_overview_markers(ed_id);
        for (uint32_t fi = 0u; fi < ce->fold_count; ++fi) {
            etch_code_editor_set_fold(ed_id, ce->folds[fi].start, ce->folds[fi].end, ce->folds[fi].collapsed);
        }
        apply_annotations(ed_id, true, true);
        const EtchCodeEditorResult er = etch_code_editor(&ed);
        draw_annotation_zones(ed_id, true, true);
        emit_gutter_events(er, ce->unified_meta, ce->unified_line_count, "unified");
    } else {
        const EtchVec2 lso = etch_code_editor_scroll_offset(left_id);
        const EtchVec2 rso = etch_code_editor_scroll_offset(right_id);
        const bool lx_chg = std::fabs(lso.x - ce->last_left_scroll_x) > 0.5f;
        const bool rx_chg = std::fabs(rso.x - ce->last_right_scroll_x) > 0.5f;
        const bool ly_chg = std::fabs(lso.y - ce->last_left_scroll_y) > 0.5f;
        const bool ry_chg = std::fabs(rso.y - ce->last_right_scroll_y) > 0.5f;
        if (lx_chg || ly_chg) {
            const EtchVec2 tgt = {lx_chg ? lso.x : rso.x, ly_chg ? lso.y : rso.y};
            etch_code_editor_set_scroll_offset(right_id, tgt, true);
            ce->last_left_scroll_x = tgt.x;  ce->last_right_scroll_x = tgt.x;
            ce->last_left_scroll_y = tgt.y;  ce->last_right_scroll_y = tgt.y;
        } else if (rx_chg || ry_chg) {
            const EtchVec2 tgt = {rx_chg ? rso.x : lso.x, ry_chg ? rso.y : lso.y};
            etch_code_editor_set_scroll_offset(left_id, tgt, true);
            ce->last_left_scroll_x = tgt.x;  ce->last_right_scroll_x = tgt.x;
            ce->last_left_scroll_y = tgt.y;  ce->last_right_scroll_y = tgt.y;
        }

        auto row = etch_box_desc_default();
        row.axis = ETCH_AXIS_ROW;
        row.width = etch_sizing_grow(0.f, 0.f);
        row.height = etch_sizing_grow(0.f, 0.f);
        etch_begin_box(&row);

        auto led = etch_code_editor_desc_default();
        led.id = left_id;
        led.buffer = ce->left_buf;
        led.width = etch_sizing_grow(0.f, 0.f);
        led.height = etch_sizing_grow(0.f, 0.f);
        led.font_size_px = font_px;
        led.read_only = true;
        led.show_line_numbers = spec.show_line_numbers;
        led.show_overview_ruler = false;
        led.show_scrollbar = false;
        led.gutter_tag_width_px = 14.f;
        led.border_width = 0.f;
        led.language = lang;
        if (s->code_tok_fn) { led.tokenizer = s->code_tok_fn; led.tokenizer_user_data = s->code_tok_user_data; }
        auto* ldc = static_cast<DiffDecoCtx*>(etch_frame_arena_alloc(s->etch, sizeof(DiffDecoCtx), alignof(DiffDecoCtx)));
        if (ldc) {
            *ldc = {ce->left_meta, ce->split_line_count, ce->folds, ce->fold_count,
                    row_add_bg, row_del_bg, row_pad_bg, bar_add, bar_del, theme.text_muted};
            led.line_decorator = diff_deco_fn;
            led.line_decorator_user_data = ldc;
        }
        if (ce->left_hl_count > 0u) etch_code_editor_set_inline_highlights(left_id, ce->left_hls, ce->left_hl_count);
        else etch_code_editor_clear_inline_highlights(left_id);
        for (uint32_t fi = 0u; fi < ce->fold_count; ++fi) {
            etch_code_editor_set_fold(left_id, ce->folds[fi].start, ce->folds[fi].end, ce->folds[fi].collapsed);
        }
        apply_annotations(left_id, false, false);
        const EtchCodeEditorResult ler = etch_code_editor(&led);
        draw_annotation_zones(left_id, false, false);
        emit_gutter_events(ler, ce->left_meta, ce->split_line_count, "old");

        auto div = etch_box_desc_default();
        div.width = etch_sizing_fixed(1.f);
        div.height = etch_sizing_grow(0.f, 0.f);
        div.background = theme.border_line;
        etch_box(&div);

        auto red = etch_code_editor_desc_default();
        red.id = right_id;
        red.buffer = ce->right_buf;
        red.width = etch_sizing_grow(0.f, 0.f);
        red.height = etch_sizing_grow(0.f, 0.f);
        red.font_size_px = font_px;
        red.read_only = !spec.editable;
        red.show_line_numbers = spec.show_line_numbers;
        red.show_overview_ruler = spec.show_overview_ruler;
        red.gutter_tag_width_px = 14.f;
        red.border_width = 0.f;
        red.language = lang;
        if (s->code_tok_fn) { red.tokenizer = s->code_tok_fn; red.tokenizer_user_data = s->code_tok_user_data; }
        auto* rdc = static_cast<DiffDecoCtx*>(etch_frame_arena_alloc(s->etch, sizeof(DiffDecoCtx), alignof(DiffDecoCtx)));
        if (rdc) {
            *rdc = {ce->right_meta, ce->split_line_count, ce->folds, ce->fold_count,
                    row_add_bg, row_del_bg, row_pad_bg, bar_add, bar_del, theme.text_muted};
            red.line_decorator = diff_deco_fn;
            red.line_decorator_user_data = rdc;
        }
        if (ce->right_hl_count > 0u) etch_code_editor_set_inline_highlights(right_id, ce->right_hls, ce->right_hl_count);
        else etch_code_editor_clear_inline_highlights(right_id);
        if (spec.show_overview_ruler && ce->marker_count > 0u) etch_code_editor_set_overview_markers(right_id, ce->markers, ce->marker_count);
        else etch_code_editor_clear_overview_markers(right_id);
        for (uint32_t fi = 0u; fi < ce->fold_count; ++fi) {
            etch_code_editor_set_fold(right_id, ce->folds[fi].start, ce->folds[fi].end, ce->folds[fi].collapsed);
        }
        apply_annotations(right_id, true, false);
        const EtchCodeEditorResult rer = etch_code_editor(&red);
        draw_annotation_zones(right_id, true, false);
        emit_gutter_events(rer, ce->right_meta, ce->split_line_count, "new");
        if (spec.editable && rer.changed && events && has_event(spec.on_change_action, spec.on_change_handler)) {
            const uint32_t lc = etch_text_buffer_line_count(ce->right_buf);
            char* flat = nullptr;
            uint32_t flen = 0u, fcap = 0u;
            char* lbuf = nullptr;
            uint32_t lcap = 0u;
            bool first_out = true;
            bool flat_ok = true;
            for (uint32_t li = 0u; li < lc; ++li) {
                if (ce->right_meta && li < ce->split_line_count && ce->right_meta[li].kind == 2) continue;
                const uint32_t ls = etch_text_buffer_line_start(ce->right_buf, li);
                const uint32_t le = etch_text_buffer_line_end(ce->right_buf, li);
                const uint32_t line_bytes = le > ls ? (le - ls) : 0u;
                uint32_t got = 0u;
                if (line_bytes > 0u) {
                    if (!inlay_grow_pod(lbuf, lcap, line_bytes + 1u, 4096u, 2u * 1024u * 1024u)) {
                        flat_ok = false;
                        break;
                    }
                    got = etch_text_buffer_copy_range(ce->right_buf, ls, le, lbuf, lcap);
                }
                const uint32_t need = flen + (first_out ? 0u : 1u) + got + 1u;
                if (!inlay_grow_pod(flat, fcap, need, 256u, 2u * 1024u * 1024u)) {
                    flat_ok = false;
                    break;
                }
                if (!first_out) flat[flen++] = '\n';
                if (got > 0u) { std::memcpy(flat + flen, lbuf, got); flen += got; }
                flat[flen] = '\0';
                first_out = false;
            }
            SDL_free(lbuf);
            if (flat_ok) {
                const EtchStr edited = {flat ? flat : "", flen, false};
                uint32_t exact_cap = 2u;
                for (uint32_t ei = 0u; ei < edited.length; ++ei) {
                    const unsigned char c = static_cast<unsigned char>(edited.chars[ei]);
                    if (c == '"' || c == '\\' || c == '\n' || c == '\r' || c == '\t' || c == '\b' || c == '\f') exact_cap += 2u;
                    else if (c < 0x20u) exact_cap += 6u;
                    else exact_cap += 1u;
                }
                if (exact_cap <= 4u * 1024u * 1024u) {
                    char* jmem = static_cast<char*>(etch_frame_arena_alloc(s->etch, size_t(exact_cap) + 1u, 1u));
                    if (jmem) {
                        FrameJsonBuf jb = {jmem, 0u, exact_cap, false};
                        frame_json_quoted(jb, edited);
                        const EtchStr payload = frame_json_finish(jb);
                        if (payload.length > 0u) {
                            queue_slice_event(s, events, spec.on_change_action, spec.on_change_handler, payload);
                        }
                    }
                }
            }
            SDL_free(flat);
        }

        etch_end_box();
    }

    etch_end_box();
}

void inlay_ui_trim_document_cache(InlaySurface* s) noexcept {
    const uint32_t limit = s->tree.doc_spec_count > kRetainedDocs ? s->tree.doc_spec_count : kRetainedDocs;
    for (uint32_t i = s->doc_cache_count; i > 0 && s->doc_cache_count > limit; --i) {
        auto& entry = s->doc_cache[i - 1u];
        if (entry.last_used_frame == s->frame_counter) continue;
        inlay_doc_destroy(entry.doc);
        entry = s->doc_cache[--s->doc_cache_count];
    }
}

void inlay_ui_free_content_widget_caches(InlaySurface* s) noexcept {
    if (s->doc_cache) {
        for (uint32_t i = 0u; i < s->doc_cache_count; ++i) {
            if (s->doc_cache[i].doc) {
                inlay_doc_destroy(s->doc_cache[i].doc);
                s->doc_cache[i].doc = nullptr;
            }
        }
        SDL_free(s->doc_cache);
        s->doc_cache = nullptr;
    }
    s->doc_cache_count = 0u;
    s->doc_cache_cap = 0u;

    if (s->diff_cache) {
        for (uint32_t i = 0u; i < s->diff_cache_count; ++i) {
            free_diff_cache_entry(s->diff_cache[i]);
        }
        SDL_free(s->diff_cache);
        s->diff_cache = nullptr;
    }
    s->diff_cache_count = 0u;
    s->diff_cache_cap = 0u;

    if (s->term_cache) {
        for (uint32_t i = 0u; i < s->term_cache_count; ++i) {
            SDL_free(s->term_cache[i].cells);
            SDL_free(s->term_cache[i].source);
        }
        SDL_free(s->term_cache);
        s->term_cache = nullptr;
    }
    s->term_cache_count = 0u;
    s->term_cache_cap = 0u;

    SDL_free(s->skeleton_cache);      s->skeleton_cache = nullptr;      s->skeleton_cache_count = 0u;     s->skeleton_cache_cap = 0u;
    SDL_free(s->color_picker_states); s->color_picker_states = nullptr; s->color_picker_state_count = 0u; s->color_picker_state_cap = 0u;
}

#endif // INLAY_ENABLE_SCRIPT
