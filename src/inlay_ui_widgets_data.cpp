#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include "inlay_ui_builtins.h"
#include <algorithm>

namespace {

ModelSelectionEntry* find_or_add_model_selection(InlaySurface* s, uint32_t element_id) noexcept {
    if (!s) return nullptr;
    for (uint32_t i = 0u; i < s->model_selection_count; ++i) {
        if (s->model_selections[i].element_id == element_id) {
            s->model_selections[i].last_used_frame = s->frame_counter;
            return &s->model_selections[i];
        }
    }
    const uint32_t hard_cap = s->desc.max_nodes > 4096u ? s->desc.max_nodes : 4096u;
    ModelSelectionEntry* entry = nullptr;
    if (s->model_selection_count < hard_cap &&
        inlay_grow_pod(s->model_selections, s->model_selection_cap,
                       s->model_selection_count + 1u, 16u, hard_cap)) {
        entry = &s->model_selections[s->model_selection_count++];
    } else if (s->model_selection_count > 0u) {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->model_selection_count; ++i) {
            if (s->model_selections[i].last_used_frame < s->model_selections[victim].last_used_frame) {
                victim = i;
            }
        }
        entry = &s->model_selections[victim];
        SDL_free(entry->rows);
    } else {
        return nullptr;
    }
    *entry = {};
    entry->element_id = element_id;
    entry->last_used_frame = s->frame_counter;
    return entry;
}


// Distinct 64-bit keys can still produce the same 32-bit Etch ID. Keep a
// reverse index for the live slice, including the previous frame's hitboxes.
uint32_t row_slot(ModelRowIdentity* rows, uint32_t cap, uint32_t id) noexcept {
    uint32_t slot = id & (cap - 1u);
    while (rows[slot].id && rows[slot].id != id) slot = (slot + 1u) & (cap - 1u);
    return slot;
}

bool reserve_row_ids(ModelSelectionEntry* sel, uint32_t visible, uint64_t frame) noexcept {
    if (!sel) return false;
    if (uint64_t(sel->row_count) + visible <= sel->row_cap / 2u) return true;
    // Leave room for scrolling without rebuilding on every newly visible row.
    uint64_t live = 2ull * visible;
    for (uint32_t i = 0; i < sel->row_cap; ++i) {
        const auto& row = sel->rows[i];
        if (row.id && row.seen + 1 >= frame) ++live;
    }
    uint32_t cap = 16;
    while (cap / 2u < live) {
        if (cap >= (1u << 31)) return false;
        cap *= 2u;
    }
    auto* rows = static_cast<ModelRowIdentity*>(SDL_calloc(cap, sizeof(ModelRowIdentity)));
    if (!rows) return false;
    sel->row_count = 0;
    for (uint32_t i = 0; i < sel->row_cap; ++i) {
        const auto& row = sel->rows[i];
        if (!row.id || row.seen + 1 < frame) continue;
        rows[row_slot(rows, cap, row.id)] = row;
        ++sel->row_count;
    }
    SDL_free(sel->rows);
    sel->rows = rows;
    sel->row_cap = cap;
    return true;
}

uint32_t model_row_id(ModelSelectionEntry& sel, uint64_t key, uint32_t index, uint64_t frame) noexcept {
    const uint32_t fallback = key ? 0u : index + 1u;
    uint32_t seed = sel.element_id;
    if (key >> 32) seed = etch_id_index(seed, uint32_t(key >> 32));
    else if (!key) seed = etch_id_index(seed, 0u);
    uint32_t id = etch_id_index(seed, key ? uint32_t(key) : fallback);
    uint32_t free_id = 0, distance = 0;
    for (uint32_t probe = 0;; ++probe) {
        auto& row = sel.rows[row_slot(sel.rows, sel.row_cap, id)];
        if (row.id && row.key == key && row.fallback == fallback) {
            row.seen = frame;
            return id;
        }
        if (!row.id && !free_id) { free_id = id; distance = probe; }
        // A colliding predecessor may have scrolled away since the last rehash.
        if (free_id && probe >= sel.max_displacement) break;
        if (++id == 0) id = 1;
    }
    sel.max_displacement = std::max(sel.max_displacement, distance);
    sel.rows[row_slot(sel.rows, sel.row_cap, free_id)] = {key, fallback, free_id, frame};
    ++sel.row_count;
    return free_id;
}

void model_event_key(FrameJsonBuf& json, uint64_t key) noexcept {
    // Preserve existing numeric callbacks within the JS safe integer range.
    const bool as_string = key > 9007199254740991ull;
    if (as_string) frame_json_lit(json, "\"");
    frame_json_u64(json, key);
    if (as_string) frame_json_lit(json, "\"");
}

uint32_t find_vlist_cache_slot(const InlaySurface* s, uint32_t id) noexcept {
    for (uint32_t i = 0u; i < s->vlist_cache_count; ++i) {
        if (s->vlist_cache[i].element_id == id) return i;
    }
    return INLAY_UI_NONE;
}

VirtualListWinEntry* find_or_add_vlist_cache(InlaySurface* s, VirtualListSpec& spec,
                                           uint32_t child_count) noexcept {
    if (spec.cache_slot >= s->vlist_cache_count ||
        s->vlist_cache[spec.cache_slot].element_id != spec.path_id) {
        spec.cache_slot = find_vlist_cache_slot(s, spec.path_id);
    }
    if (spec.cache_slot != INLAY_UI_NONE) {
        auto& existing = s->vlist_cache[spec.cache_slot];
        existing.last_used_frame = s->frame_counter;
        return &existing;
    }
    if (s->vlist_cache_count < s->vlist_cache_cap) {
        spec.cache_slot = s->vlist_cache_count++;
    } else {
        uint64_t oldest = s->frame_counter;
        for (uint32_t i = 0u; i < s->vlist_cache_count; ++i) {
            if (s->vlist_cache[i].last_used_frame < oldest) {
                oldest = s->vlist_cache[i].last_used_frame;
                spec.cache_slot = i;
            }
        }
        if (spec.cache_slot == INLAY_UI_NONE) return nullptr;
    }
    auto& entry = s->vlist_cache[spec.cache_slot];
    entry = {};
    entry.element_id = spec.path_id;
    entry.requested = {spec.window.first, spec.window.first + child_count};
    entry.last_used_frame = s->frame_counter;
    return &entry;
}

TableSortCache* find_or_add_table_sort_cache(InlaySurface* s, uint32_t id) noexcept {
    for (uint32_t i = 0u; i < s->table_sort_cache_count; ++i) {
        if (s->table_sort_cache[i].element_id == id) {
            s->table_sort_cache[i].last_used_frame = s->frame_counter;
            return &s->table_sort_cache[i];
        }
    }
    TableSortCache* entry = nullptr;
    if (s->table_sort_cache_count < kTableSortCacheCap) {
        if (!inlay_grow_pod(s->table_sort_cache, s->table_sort_cache_cap,
                            s->table_sort_cache_count + 1u, 4u, kTableSortCacheCap))
            return nullptr;
        entry = &s->table_sort_cache[s->table_sort_cache_count++];
        *entry = {};
    } else {
        uint32_t victim = 0u;
        for (uint32_t i = 1u; i < s->table_sort_cache_count; ++i) {
            if (s->table_sort_cache[i].last_used_frame < s->table_sort_cache[victim].last_used_frame)
                victim = i;
        }
        entry = &s->table_sort_cache[victim];
        SDL_free(entry->row_order);
        *entry = {};
    }
    entry->element_id = id;
    entry->sort_col = UINT32_MAX;
    entry->controlled_applied = false;
    entry->last_controlled_col = -1;
    entry->last_controlled_desc = false;
    entry->last_used_frame = s->frame_counter;
    return entry;
}

// ============================================================================
// Native Table Sorting (Zero-JS-Tick Index Indirection, Stable O(N log N))
// ============================================================================

inline uint8_t to_lower_ascii(uint8_t c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<uint8_t>(c + 32u) : c;
}

bool parse_numeric_cell(EtchStr s, double* out) noexcept {
    if (!s.chars || s.length == 0u) return false;
    uint32_t i = 0u;
    while (i < s.length && (s.chars[i] == ' ' || s.chars[i] == '\t')) ++i;
    char buf[64] = {};
    uint32_t out_n = 0u;
    if (i < s.length && (s.chars[i] == '+' || s.chars[i] == '-')) {
        buf[out_n++] = s.chars[i++];
    }
    while (i < s.length && (s.chars[i] == ' ' || s.chars[i] == '$')) ++i;
    // Skip UTF-8 currency prefixes (EUR, GBP, JPY) if present.
    if (i + 2u < s.length && static_cast<uint8_t>(s.chars[i]) == 0xE2u &&
        static_cast<uint8_t>(s.chars[i + 1u]) == 0x82u &&
        static_cast<uint8_t>(s.chars[i + 2u]) == 0xACu) {
        i += 3u;
    } else if (i + 1u < s.length && static_cast<uint8_t>(s.chars[i]) == 0xC2u &&
               (static_cast<uint8_t>(s.chars[i + 1u]) == 0xA3u ||
                static_cast<uint8_t>(s.chars[i + 1u]) == 0xA5u)) {
        i += 2u;
    }
    while (i < s.length && s.chars[i] == ' ') ++i;
    if (out_n == 0u && i < s.length && (s.chars[i] == '+' || s.chars[i] == '-')) {
        buf[out_n++] = s.chars[i++];
    }
    bool saw_digit = false;
    while (i < s.length && out_n + 1u < sizeof(buf)) {
        const char ch = s.chars[i];
        if (ch >= '0' && ch <= '9') {
            buf[out_n++] = ch;
            saw_digit = true;
            ++i;
        } else if (ch == ',') {
            ++i;
        } else if (ch == '.' || ch == 'e' || ch == 'E' ||
                   ((ch == '+' || ch == '-') && out_n > 0u &&
                    (buf[out_n - 1u] == 'e' || buf[out_n - 1u] == 'E'))) {
            buf[out_n++] = ch;
            ++i;
        } else {
            break;
        }
    }
    if (!saw_digit) return false;
    buf[out_n] = '\0';
    char* end = nullptr;
    const double v = std::strtod(buf, &end);
    if (end == buf || !std::isfinite(v)) return false;
    *out = v;
    return true;
}

int compare_table_rows(const InlaySurface* s, const TableSpec& spec,
                       uint32_t sort_col, bool numeric_col, bool sort_desc,
                       uint32_t row_a, uint32_t row_b) noexcept {
    const EtchStr a = inlay_ui_slice(s, s->tree.table_cells[spec.cell_offset + row_a * spec.col_count + sort_col]);
    const EtchStr b = inlay_ui_slice(s, s->tree.table_cells[spec.cell_offset + row_b * spec.col_count + sort_col]);
    int cmp = 0;
    if (numeric_col) {
        double da = 0.0, db = 0.0;
        const bool ok_a = parse_numeric_cell(a, &da);
        const bool ok_b = parse_numeric_cell(b, &db);
        if (ok_a && ok_b) {
            if (da != db) {
                cmp = (da < db) ? -1 : 1;
                return sort_desc ? -cmp : cmp;
            }
            return (row_a < row_b) ? -1 : ((row_a > row_b) ? 1 : 0);
        }
        if (ok_a != ok_b) {
            // Keep blank / non-numeric cells anchored at the bottom in both ascending and descending orders.
            return ok_a ? -1 : 1;
        }
        return (row_a < row_b) ? -1 : ((row_a > row_b) ? 1 : 0);
    }
    if (cmp == 0) {
        const uint32_t n = a.length < b.length ? a.length : b.length;
        for (uint32_t i = 0u; i < n; ++i) {
            const uint8_t ca = to_lower_ascii(static_cast<uint8_t>(a.chars[i]));
            const uint8_t cb = to_lower_ascii(static_cast<uint8_t>(b.chars[i]));
            if (ca != cb) {
                cmp = (ca < cb) ? -1 : 1;
                break;
            }
        }
        if (cmp == 0 && a.length != b.length) {
            cmp = (a.length < b.length) ? -1 : 1;
        }
    }
    if (sort_desc) cmp = -cmp;
    if (cmp == 0) cmp = (row_a < row_b) ? -1 : ((row_a > row_b) ? 1 : 0);
    return cmp;
}

uint64_t compute_table_data_hash(const InlaySurface* s, const TableSpec& spec) noexcept {
    uint64_t h = 14695981039346656037ull;
    const uint32_t hdr[] = {spec.row_count, spec.col_count};
    h = inlay_fnv1a_64(hdr, sizeof(hdr), h);
    for (uint32_t c = 0; c < spec.col_count; ++c) {
        const bool numeric = s->tree.table_cols[spec.col_offset + c].numeric;
        h = inlay_fnv1a_64(&numeric, sizeof(numeric), h);
    }
    const uint32_t total = spec.row_count * spec.col_count;
    for (uint32_t i = 0u; i < total; ++i) {
        const TextSlice sl = s->tree.table_cells[spec.cell_offset + i];
        h = inlay_fnv1a_64(&sl.len, sizeof(sl.len), h);
        if (sl.len > 0u) {
            h = inlay_fnv1a_64(s->tree.text + sl.off, sl.len, h);
        }
    }
    return h;
}

bool rebuild_table_sort_order(const InlaySurface* s, TableSortCache* cache, const TableSpec& spec,
                              uint32_t sort_col, bool numeric_col, bool sort_desc,
                              bool do_sort, uint64_t data_hash) noexcept {
    const uint32_t n = spec.row_count;
    if (n > 0u && !inlay_grow_pod(cache->row_order, cache->row_cap, n, 32u, kTableRowHardCap)) return false;
    for (uint32_t i = 0u; i < n; ++i) cache->row_order[i] = i;

    if (do_sort && n > 1u && sort_col < spec.col_count) {
        auto* scratch = static_cast<uint32_t*>(etch_frame_arena_alloc(s->etch, size_t(n) * sizeof(uint32_t), alignof(uint32_t)));
        if (!scratch) return false;
        uint32_t* src = cache->row_order;
        uint32_t* dst = scratch;
        for (uint32_t width = 1u; width < n; width <<= 1u) {
            for (uint32_t left = 0u; left < n; left += (width << 1u)) {
                const uint32_t mid = (left + width < n) ? (left + width) : n;
                const uint32_t right = (mid + width < n) ? (mid + width) : n;
                uint32_t i = left;
                uint32_t j = mid;
                uint32_t k = left;
                while (i < mid && j < right) {
                    if (compare_table_rows(s, spec, sort_col, numeric_col, sort_desc, src[i], src[j]) <= 0)
                        dst[k++] = src[i++];
                    else
                        dst[k++] = src[j++];
                }
                while (i < mid) dst[k++] = src[i++];
                while (j < right) dst[k++] = src[j++];
            }
            uint32_t* tmp = src;
            src = dst;
            dst = tmp;
        }
        if (src != cache->row_order) {
            std::memcpy(cache->row_order, src, size_t(n) * sizeof(uint32_t));
        }
    }

    cache->row_count = n;
    cache->sort_col = do_sort ? sort_col : UINT32_MAX;
    cache->sort_desc = sort_desc;
    cache->data_hash = data_hash;
    cache->tree_revision = s->tree_revision;
    return true;
}

// Etch already includes overscan in the slice. Only the extra scroll runway is
// capped: a tall viewport must always be able to materialize its full slice.
VirtualListRange prefetch_range(uint32_t first, uint32_t end, uint32_t total, uint32_t overscan) noexcept {
    constexpr uint32_t kPrefetchWindow = 256u;
    const uint32_t rows = end - first;
    const uint32_t room = rows < kPrefetchWindow ? (kPrefetchWindow - rows) / 2u : 0u;
    const uint32_t margin = std::min(room, overscan ? overscan * 2u : 16u);
    return {first > margin ? first - margin : 0u, std::min(total, end + margin)};
}

VirtualListRange render_item_range(const InlaySurface* s, const NodeStyle& st, const VirtualListSpec& spec) noexcept {
    const uint32_t total = spec.total_count;
    if (!total) return {};
    if (spec.cache_slot != INLAY_UI_NONE) {
        const auto& cache = s->vlist_cache[spec.cache_slot];
        const auto range = cache.requested;
        if (range.end > range.first) {
            const uint32_t count = std::min(total, range.end - range.first);
            const bool follow = spec.stick_to_bottom && cache.at_bottom;
            const uint32_t first = follow ? total - count : std::min(range.first, total - count);
            return {first, first + count};
        }
    }

    // Before layout only an explicit fixed height is authoritative. For flex or
    // percentage heights, bootstrap once and learn the actual slice at draw time.
    constexpr uint32_t kBootstrapRows = 48u;
    const auto height = inlay_ui_resolve_sizing(s, st, inlay_ui_get_cold(s, st), true, etch_sizing_grow(0.f, 0.f));
    const bool known = height.kind == ETCH_SIZING_FIXED && height.value > 0.f;
    uint32_t rows = std::min(total, kBootstrapRows);
    if (known) {
        const double stride = double(spec.item_height_px) + std::round(double(spec.row_gap_px));
        const double needed = std::floor(double(height.value) / stride) + 1.0 + spec.overscan_rows;
        rows = static_cast<uint32_t>(std::min(double(total), needed));
    }
    const uint32_t first = spec.stick_to_bottom ? total - rows : std::min(spec.window.first, total - rows);
    if (!known) return {first, first + rows};
    return prefetch_range(first, first + rows, total, spec.overscan_rows);
}

bool parse_virtual_list_widget(InlaySurface* s, JSValueConst props, bool has_props,
                               NodeStyle& st, uint32_t path_id) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.vlist_specs, s->tree.vlist_spec_count,
                                             s->tree.vlist_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    VirtualListSpec spec = {};
    spec.path_id = path_id;
    spec.cache_slot = INLAY_UI_NONE;
    spec.item_height_px = 36.f;
    spec.row_gap_px = (st.flags & NfHasGap) ? std::fmax(0.f, st.gap) : 0.f;
    spec.overscan_rows = 8u;
    spec.scroll_fade_px = 16.f;
    spec.stick_to_bottom = false;
    spec.show_scrollbar = true;
    spec.on_range_handler = INLAY_UI_NONE;

    if (has_props) {
        bool has_count = inlay_ui_opt_uint_prop(s, props, "count", 10000000u, &spec.total_count);
        if (JS_HasException(s->js)) return false;
        if (!has_count) {
            has_count = inlay_ui_opt_uint_prop(s, props, "itemCount", 10000000u, &spec.total_count);
            if (JS_HasException(s->js)) return false;
        }

        const bool has_win_start = inlay_ui_opt_uint_prop(s, props, "windowStart", 10000000u, &spec.window.first);
        if (JS_HasException(s->js)) return false;
        if (!has_win_start) {
            inlay_ui_opt_uint_prop(s, props, "firstIndex", 10000000u, &spec.window.first);
            if (JS_HasException(s->js)) return false;
        }

        const bool has_item_h = inlay_ui_opt_number_prop(s, props, "itemHeight", &spec.item_height_px, false, 8.0, 2048.0);
        if (JS_HasException(s->js)) return false;
        float est_h = 0.f;
        const bool has_est_h = inlay_ui_opt_number_prop(s, props, "estimatedItemHeight", &est_h, false, 8.0, 2048.0);
        if (JS_HasException(s->js)) return false;
        if (has_est_h && !has_item_h) spec.item_height_px = est_h;
        bool var_h = false;
        const bool has_var_h = inlay_ui_opt_bool_prop(s, props, "variableHeight", &var_h);
        if (has_var_h) {
            spec.variable_height = var_h;
        } else if (has_est_h) {
            spec.variable_height = true;
        }
        inlay_ui_opt_number_prop(s, props, "rowGap", &spec.row_gap_px, false, 0.0, 256.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_uint_prop(s, props, "overscan", 256u, &spec.overscan_rows);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "scrollFade", &spec.scroll_fade_px, false, 0.0, 128.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_bool_prop(s, props, "stickToBottom", &spec.stick_to_bottom);
        inlay_ui_opt_bool_prop(s, props, "showScrollbar", &spec.show_scrollbar);

        if (!inlay_ui_parse_event_prop(s, props, "onRange", &spec.on_range_action, &spec.on_range_handler)) {
            if (!inlay_ui_parse_event_prop(s, props, "onRangeChange", &spec.on_range_action, &spec.on_range_handler)) {
                inlay_ui_parse_event_prop(s, props, "onVisibleRange", &spec.on_range_action, &spec.on_range_handler);
            }
        }
        if (JS_HasException(s->js)) return false;

        if (!has_event(st.action, st.handler)) {
            if (!inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler)) {
                inlay_ui_parse_event_prop(s, props, "onItemClick", &st.action, &st.handler);
            }
            if (JS_HasException(s->js)) return false;
        }

        const TextSlice model_name = inlay_ui_string_slice_prop(s, props, "model");
        if (JS_HasException(s->js)) return false;
        if (model_name.len > 0u) {
            spec.mode = VListModel;
            spec.model_name = model_name;
            int32_t sel_idx = -1;
            if (inlay_ui_opt_int_prop(s, props, "selectedRow", -1, 100000000, &sel_idx) ||
                inlay_ui_opt_int_prop(s, props, "selectedIndex", -1, 100000000, &sel_idx)) {
                spec.controlled_selection = true;
                spec.selected_index = sel_idx;
            }
            if (JS_HasException(s->js)) return false;
        } else {
            const JSValue render_fn = JS_GetPropertyStr(s->js, props, "renderItem");
            if (JS_IsFunction(s->js, render_fn)) {
                spec.mode = VListRenderItem;
                spec.cache_slot = find_vlist_cache_slot(s, path_id);
            }
            JS_FreeValue(s->js, render_fn);

            const JSValue items_v = JS_GetPropertyStr(s->js, props, "items");
            if (!JS_IsArray(items_v) && !has_var_h && !has_item_h && !has_est_h) {
                spec.variable_height = true;
            }
            if (JS_IsArray(items_v)) {
                uint32_t arr_len = 0u;
                if (read_array_length(s, items_v, &arr_len)) {
                    constexpr uint32_t kMaxDataItems = kTableCellHardCap / 4u;
                    const uint32_t data_count = arr_len > kMaxDataItems ? kMaxDataItems : arr_len;
                    spec.mode = VListDataItems;
                    spec.data_count = data_count;
                    if (data_count > 0u) {
                        const uint32_t cell_off = inlay_ui_alloc_pool(
                            s, s->tree.table_cells, s->tree.table_cell_count, s->tree.table_cell_cap,
                            data_count * 4u, kTableCellHardCap);
                        if (cell_off == INLAY_UI_NONE) {
                            JS_FreeValue(s->js, items_v);
                            return false;
                        }
                        spec.data_offset = cell_off;

                        for (uint32_t i = 0u; i < data_count; ++i) {
                            if ((i & 63u) == 0u && inlay_ui_check_watchdog(s)) {
                                JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
                                JS_FreeValue(s->js, items_v);
                                return false;
                            }
                            const JSValue iv = JS_GetPropertyUint32(s->js, items_v, i);
                            TextSlice title = {};
                            TextSlice subtitle = {};
                            TextSlice badge = {};
                            TextSlice meta = {};
                            if (JS_IsObject(iv) && !JS_IsNull(iv)) {
                                title = inlay_ui_string_slice_prop(s, iv, "title");
                                if (!title.len && !JS_HasException(s->js))
                                    title = inlay_ui_string_slice_prop(s, iv, "label");
                                if (!JS_HasException(s->js)) {
                                    subtitle = inlay_ui_string_slice_prop(s, iv, "subtitle");
                                    if (!subtitle.len && !JS_HasException(s->js))
                                        subtitle = inlay_ui_string_slice_prop(s, iv, "desc");
                                }
                                if (!JS_HasException(s->js))
                                    badge = inlay_ui_string_slice_prop(s, iv, "badge");
                                if (!JS_HasException(s->js))
                                    meta = inlay_ui_string_slice_prop(s, iv, "meta");
                            } else if (!JS_IsUndefined(iv) && !JS_IsNull(iv)) {
                                title = inlay_ui_copy_text_slice(s, iv);
                            }
                            JS_FreeValue(s->js, iv);
                            if (JS_HasException(s->js)) {
                                JS_FreeValue(s->js, items_v);
                                return false;
                            }
                            s->tree.table_cells[cell_off + i * 4u + 0u] = title;
                            s->tree.table_cells[cell_off + i * 4u + 1u] = subtitle;
                            s->tree.table_cells[cell_off + i * 4u + 2u] = badge;
                            s->tree.table_cells[cell_off + i * 4u + 3u] = meta;
                        }
                    }
                    if (!has_count) spec.total_count = data_count;
                }
            }
            JS_FreeValue(s->js, items_v);
        }
    }

    if (spec.mode == VListRenderItem) spec.window = render_item_range(s, st, spec);
    s->tree.vlist_specs[idx] = spec;
    return true;
}

static bool validate_span_coverage(InlaySurface* s, const TableSpec& spec) {
    const size_t count = size_t(spec.row_count) * spec.col_count;
    if (count > 4u * 1024u * 1024u) {
        JS_ThrowRangeError(s->js, "Table: span grid is too large. Page the table.");
        return false;
    }
    const size_t bytes = (count + 7u) / 8u;
    const bool frame = etch_frame_in_progress(s->etch);
    auto* bits = static_cast<uint8_t*>(frame ? etch_frame_arena_alloc(s->etch, bytes, 1u) : js_malloc(s->js, bytes));
    if (!bits) {
        if (frame) JS_ThrowInternalError(s->js, "Table: no space for span grid. Page the table.");
        return false;
    }
    std::memset(bits, 0, bytes);
    for (uint32_t i = 0; i < spec.span_count; ++i) {
        const auto& cell = s->tree.table_span_cells[spec.span_offset + i];
        for (uint32_t y = cell.row; y < uint32_t(cell.row) + cell.row_span; ++y) {
            for (uint32_t x = cell.column; x < uint32_t(cell.column) + cell.col_span; ++x) {
                const size_t at = size_t(y) * spec.col_count + x;
                const auto mask = uint8_t(1u << (at % 8u));
                if (bits[at / 8u] & mask) {
                    if (!frame) js_free(s->js, bits);
                    JS_ThrowRangeError(s->js, "Table: spanCells overlap at row %u, column %u. Omit covered cells.", y, x);
                    return false;
                }
                bits[at / 8u] |= mask;
            }
        }
    }
    if (!frame) js_free(s->js, bits);
    return true;
}
bool parse_table_widget(InlaySurface* s, JSValueConst props, bool has_props,
                        NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.table_specs, s->tree.table_spec_count,
                                             s->tree.table_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    TableSpec spec = {};
    spec.active_row = spec.active_col = INLAY_UI_NONE;
    spec.header_height_px = 36.f;
    spec.row_height_px = 34.f;
    spec.cell_padding_x = 12.f;
    spec.selected_row = -1;
    spec.sort_col = -1;
    spec.zebra = true;
    spec.on_sort_handler = INLAY_UI_NONE;
    spec.on_cell_handler = spec.on_drag_handler = INLAY_UI_NONE;

    if (has_props) {
        inlay_ui_opt_number_prop(s, props, "headerHeight", &spec.header_height_px, false, 18.0, 256.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "rowHeight", &spec.row_height_px, false, 18.0, 256.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "cellPaddingX", &spec.cell_padding_x, false, 0.0, 128.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_int_prop(s, props, "selectedRow", -1, 1000000, &spec.selected_row);
        if (JS_HasException(s->js)) return false;

        if (inlay_ui_opt_int_prop(s, props, "sortColumn", 0, int32_t(ETCH_MAX_TABLE_COLUMNS) - 1, &spec.sort_col) ||
            inlay_ui_opt_int_prop(s, props, "sortCol", 0, int32_t(ETCH_MAX_TABLE_COLUMNS) - 1, &spec.sort_col)) {
            spec.has_sort = true;
        }
        if (JS_HasException(s->js)) return false;
        if (!inlay_ui_opt_bool_prop(s, props, "sortDesc", &spec.sort_desc)) {
            inlay_ui_opt_bool_prop(s, props, "sortDescending", &spec.sort_desc);
        }
        if (!inlay_ui_opt_bool_prop(s, props, "striped", &spec.zebra)) {
            inlay_ui_opt_bool_prop(s, props, "zebra", &spec.zebra);
        }
        if (!inlay_ui_opt_bool_prop(s, props, "showColumnLines", &spec.show_column_lines)) {
            inlay_ui_opt_bool_prop(s, props, "columnLines", &spec.show_column_lines);
        }
        inlay_ui_opt_bool_prop(s, props, "horizontalScroll", &spec.horizontal_scroll);
        spec.sticky_header = inlay_ui_bool_prop(s, props, "stickyHeader");

        parse_color_prop(s, props, "headerBg", &spec.header_bg);
        parse_color_prop(s, props, "zebraBg", &spec.zebra_bg);
        parse_color_prop(s, props, "hoverRowBg", &spec.hover_row_bg);
        parse_color_prop(s, props, "selectedRowBg", &spec.selected_row_bg);

        inlay_ui_parse_event_prop(s, props, "onCellClick", &spec.on_cell_action, &spec.on_cell_handler);
        inlay_ui_parse_event_prop(s, props, "onCellDrag", &spec.on_drag_action, &spec.on_drag_handler);
        if (JS_HasException(s->js)) return false;
        inlay_ui_parse_event_prop(s, props, "onSort", &spec.on_sort_action, &spec.on_sort_handler);
        if (JS_HasException(s->js)) return false;
        if (!has_event(st.action, st.handler)) {
            if (!inlay_ui_parse_event_prop(s, props, "onRowClick", &st.action, &st.handler)) {
                inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler);
            }
            if (JS_HasException(s->js)) return false;
        }

        // Parse columns up to the native table limit.
        const JSValue cols_v = JS_GetPropertyStr(s->js, props, "columns");
        if (JS_IsArray(cols_v)) {
            uint32_t raw_cols = 0u;
            if (read_array_length(s, cols_v, &raw_cols) && raw_cols > 0u) {
                if (raw_cols > uint32_t(ETCH_MAX_TABLE_COLUMNS)) {
                    JS_FreeValue(s->js, cols_v);
                    JS_ThrowRangeError(s->js, "Table: %u columns exceed the native limit %u; split the view", raw_cols, uint32_t(ETCH_MAX_TABLE_COLUMNS));
                    return false;
                }
                const uint32_t col_count = raw_cols;
                const uint32_t col_off = inlay_ui_alloc_pool(
                    s, s->tree.table_cols, s->tree.table_col_count, s->tree.table_col_cap, col_count, kTableColHardCap);
                if (col_off == INLAY_UI_NONE) {
                    JS_FreeValue(s->js, cols_v);
                    return false;
                }
                spec.col_offset = col_off;
                spec.col_count = col_count;

                for (uint32_t c = 0u; c < col_count; ++c) {
                    TableColSpec cs = {};
                    cs.width_px = 1.f;
                    cs.min_width_px = 48.f;
                    cs.max_width_px = 4096.f;
                    cs.align_x = uint8_t(ETCH_ALIGN_X_LEFT);
                    cs.sizing = uint8_t(ETCH_TABLE_COL_STRETCH);
                    cs.resizable = true;
                    cs.sortable = true;

                    const JSValue cv = JS_GetPropertyUint32(s->js, cols_v, c);
                    if (JS_IsObject(cv) && !JS_IsNull(cv)) {
                        cs.title = inlay_ui_string_slice_prop(s, cv, "title");
                        if (!cs.title.len && !JS_HasException(s->js))
                            cs.title = inlay_ui_string_slice_prop(s, cv, "label");
                        if (!JS_HasException(s->js))
                            cs.key = inlay_ui_string_slice_prop(s, cv, "key");
                        if (!cs.title.len) cs.title = cs.key;
                        if (!cs.key.len) cs.key = cs.title;

                        const JSValue pin = JS_GetPropertyStr(s->js, cv, "fixed");
                        if (JS_IsBool(pin)) cs.pin = JS_ToBool(s->js, pin) ? -1 : 0;
                        else if (!JS_IsUndefined(pin)) {
                            size_t len = 0;
                            const char* v = JS_IsString(pin) ? JS_ToCStringLen(s->js, &len, pin) : nullptr;
                            if (v && len == 4 && !std::memcmp(v,"left",4)) cs.pin = -1;
                            if (v && len == 5 && !std::memcmp(v,"right",5)) cs.pin = 1;
                            if (v) JS_FreeCString(s->js, v);
                            if (!cs.pin) {
                                JS_FreeValue(s->js, pin); JS_FreeValue(s->js, cv); JS_FreeValue(s->js, cols_v);
                                JS_ThrowTypeError(s->js, "Table: columns[%u].fixed must be boolean, left or right", c);
                                return false;
                            }
                        }
                        JS_FreeValue(s->js, pin);
                        if (cs.pin) ++spec.frozen_columns;
                        cs.numeric = inlay_ui_bool_prop(s, cv, "numeric");

                        float w = 0.f;
                        if (inlay_ui_opt_number_prop(s, cv, "width", &w, false, 1.0, 4096.0)) {
                            cs.sizing = uint8_t(ETCH_TABLE_COL_FIXED);
                            cs.width_px = w;
                            if (w < cs.min_width_px) cs.min_width_px = w;
                        }
                        if (!JS_HasException(s->js)) {
                            inlay_ui_opt_number_prop(s, cv, "minWidth", &cs.min_width_px, false, 0.0, 4096.0);
                        }
                        if (!JS_HasException(s->js)) {
                            inlay_ui_opt_number_prop(s, cv, "maxWidth", &cs.max_width_px, false, 0.0, 8192.0);
                        }
                        if (cs.max_width_px < cs.min_width_px) cs.max_width_px = cs.min_width_px;
                        if (cs.sizing == uint8_t(ETCH_TABLE_COL_FIXED) && cs.width_px > cs.max_width_px) {
                            cs.max_width_px = cs.width_px;
                        }

                        EtchAlignX ax = cs.numeric ? ETCH_ALIGN_X_RIGHT : ETCH_ALIGN_X_LEFT;
                        peek_str_prop(s, cv, "align", [&](const char* ch, size_t n) noexcept {
                            return parse_align_x_token(ch, n, &ax);
                        });
                        cs.align_x = static_cast<uint8_t>(ax);

                        inlay_ui_opt_bool_prop(s, cv, "sortable", &cs.sortable);
                        inlay_ui_opt_bool_prop(s, cv, "resizable", &cs.resizable);
                    } else if (!JS_IsUndefined(cv) && !JS_IsNull(cv)) {
                        cs.title = inlay_ui_copy_text_slice(s, cv);
                        cs.key = cs.title;
                    }
                    JS_FreeValue(s->js, cv);
                    if (JS_HasException(s->js)) {
                        JS_FreeValue(s->js, cols_v);
                        return false;
                    }
                    s->tree.table_cols[col_off + c] = cs;
                }
            }
        }
        JS_FreeValue(s->js, cols_v);

        if (spec.frozen_columns) {
            bool scroll = true;
            if (inlay_ui_opt_bool_prop(s, props, "horizontalScroll", &scroll) && !scroll) {
                JS_ThrowTypeError(s->js, "Table: fixed columns require horizontal scrolling; remove horizontalScroll={false}");
                return false;
            }
            spec.horizontal_scroll = true;
        }
        spec.cell_id_prefix = inlay_ui_string_slice_prop(s, props, "cellIdPrefix");
        const JSValue span_v = JS_GetPropertyStr(s->js, props, "spanCells");
        if (!JS_IsUndefined(span_v) && !JS_IsNull(span_v) && (!JS_IsArray(span_v) || !spec.col_count)) {
            JS_FreeValue(s->js, span_v);
            if (!JS_HasException(s->js)) JS_ThrowTypeError(s->js, "Table: spanCells needs columns and an array of anchors");
            return false;
        }
        if (JS_IsArray(span_v)) {
            uint32_t raw_spans = 0u;
            if (!read_array_length(s, span_v, &raw_spans) || !raw_spans) {
                JS_FreeValue(s->js, span_v);
                if (!JS_HasException(s->js)) JS_ThrowRangeError(s->js, "Table: omit spanCells or supply at least one anchor");
                return false;
            }
            if (raw_spans > kTableCellHardCap) {
                JS_FreeValue(s->js, span_v);
                JS_ThrowRangeError(s->js, "Table: too many spanCells. Page the table.");
                return false;
            }
            const uint32_t span_off = inlay_ui_alloc_pool(
                s, s->tree.table_span_cells, s->tree.table_span_cell_count, s->tree.table_span_cell_cap,
                raw_spans, kTableCellHardCap);
            if (span_off == INLAY_UI_NONE) {
                JS_FreeValue(s->js, span_v);
                return false;
            }
            bool ok = true;
            uint32_t max_row = 0u;
            for (uint32_t i = 0u; i < raw_spans && ok; ++i) {
                const JSValue cv = JS_GetPropertyUint32(s->js, span_v, i);
                TableSpanCellSpec cell = {};
                uint32_t row = 0u, column = 0u, row_span = 1u, col_span = 1u;
                if (!JS_IsObject(cv) || JS_IsNull(cv)) { ok = false; }
                else {
                    const bool got_row = inlay_ui_opt_uint_prop(s, cv, "row", INT16_MAX - 1u, &row);
                    const bool got_col = !JS_HasException(s->js) && inlay_ui_opt_uint_prop(s, cv, "column", uint32_t(ETCH_MAX_TABLE_COLUMNS) - 1u, &column);
                    if (!got_row || !got_col || JS_HasException(s->js)) { ok = false; }
                    if (ok) {
                        inlay_ui_opt_uint_prop(s, cv, "rowSpan", UINT16_MAX, &row_span);
                        if (!JS_HasException(s->js)) inlay_ui_opt_uint_prop(s, cv, "colSpan", UINT16_MAX, &col_span);
                        if (JS_HasException(s->js)) ok = false;
                    }
                    if (ok && (!row_span || !col_span || column >= spec.col_count || column + col_span > spec.col_count)) ok = false;
                    if (ok) {
                        const JSValue tv = JS_GetPropertyStr(s->js, cv, "text");
                        if (JS_IsUndefined(tv) || JS_IsNull(tv)) cell.text = {};
                        else cell.text = inlay_ui_copy_text_slice(s, tv);
                        JS_FreeValue(s->js, tv);
                        if (JS_HasException(s->js)) ok = false;
                        cell.header = inlay_ui_bool_prop(s, cv, "header");
                        cell.row = uint16_t(row);
                        cell.column = uint16_t(column);
                        cell.row_span = uint16_t(row_span);
                        cell.col_span = uint16_t(col_span);
                        if (uint32_t(row) + row_span > max_row) max_row = uint32_t(row) + row_span;
                    }
                }
                JS_FreeValue(s->js, cv);
                if (ok) s->tree.table_span_cells[span_off + i] = cell;
            }
            if (ok && max_row > 0u && max_row <= 65535u) {
                spec.span_offset = span_off;
                spec.span_count = raw_spans;
                spec.row_count = max_row;
                spec.zebra = false;
                spec.show_column_lines = false;
                ok = !JS_HasException(s->js);
            } else ok = false;
            if (!ok) {
                JS_FreeValue(s->js, span_v);
                if (!JS_HasException(s->js)) JS_ThrowRangeError(s->js, "Table: supply in-bounds anchors with positive rowSpan and colSpan");
                return false;
            }
        }
        JS_FreeValue(s->js, span_v);
        if (JS_HasException(s->js) || (spec.span_count && !validate_span_coverage(s, spec))) return false;

        // Parse rows (array of arrays or array of objects keyed by col.key).
        if (spec.col_count > 0u) {
            const JSValue rows_v = JS_GetPropertyStr(s->js, props, "rows");
            if (spec.span_count && !JS_IsUndefined(rows_v) && !JS_IsNull(rows_v)) {
                JS_FreeValue(s->js, rows_v);
                if (!JS_HasException(s->js)) JS_ThrowTypeError(s->js, "Table: choose either rows or spanCells");
                return false;
            }
            if (JS_IsArray(rows_v)) {
                uint32_t raw_rows = 0u;
                if (read_array_length(s, rows_v, &raw_rows) && raw_rows > 0u) {
                    const uint32_t max_rows_cells = kTableCellHardCap / spec.col_count;
                    const uint32_t max_rows = max_rows_cells > kTableRowHardCap ? kTableRowHardCap : max_rows_cells;
                    if (raw_rows > max_rows) {
                        JS_FreeValue(s->js, rows_v);
                        JS_ThrowRangeError(s->js, "Table: %u rows exceed the limit %u for this schema; page the data or use VirtualList", raw_rows, max_rows);
                        return false;
                    }
                    const uint32_t row_count = raw_rows;
                    const uint32_t cell_off = inlay_ui_alloc_pool(
                        s, s->tree.table_cells, s->tree.table_cell_count, s->tree.table_cell_cap,
                        row_count * spec.col_count, kTableCellHardCap);
                    if (cell_off == INLAY_UI_NONE) {
                        JS_FreeValue(s->js, rows_v);
                        return false;
                    }
                    spec.cell_offset = cell_off;
                    spec.row_count = row_count;

                    JSAtom col_atoms[ETCH_MAX_TABLE_COLUMNS] = {};
                    for (uint32_t c = 0u; c < spec.col_count; ++c) {
                        const EtchStr key = inlay_ui_slice(s, s->tree.table_cols[spec.col_offset + c].key);
                        col_atoms[c] = key.length > 0u
                            ? JS_NewAtomLen(s->js, key.chars, key.length)
                            : JS_ATOM_NULL;
                    }

                    bool ok = true;
                    for (uint32_t r = 0u; r < row_count && ok; ++r) {
                        if ((r & 63u) == 0u && inlay_ui_check_watchdog(s)) {
                            JS_ThrowInternalError(s->js, "UI conversion deadline exceeded");
                            ok = false;
                            break;
                        }
                        const JSValue rv = JS_GetPropertyUint32(s->js, rows_v, r);
                        const bool is_arr = JS_IsArray(rv);
                        const bool is_obj = !is_arr && JS_IsObject(rv) && !JS_IsNull(rv);
                        for (uint32_t c = 0u; c < spec.col_count && ok; ++c) {
                            TextSlice cell = {};
                            if (is_arr) {
                                const JSValue cv = JS_GetPropertyUint32(s->js, rv, c);
                                if (!JS_IsUndefined(cv) && !JS_IsNull(cv)) {
                                    cell = inlay_ui_copy_text_slice(s, cv);
                                    if (JS_HasException(s->js)) ok = false;
                                }
                                JS_FreeValue(s->js, cv);
                            } else if (is_obj && col_atoms[c] != JS_ATOM_NULL) {
                                const JSValue cv = JS_GetProperty(s->js, rv, col_atoms[c]);
                                if (!JS_IsUndefined(cv) && !JS_IsNull(cv)) {
                                    cell = inlay_ui_copy_text_slice(s, cv);
                                    if (JS_HasException(s->js)) ok = false;
                                }
                                JS_FreeValue(s->js, cv);
                            } else if (c == 0u && !JS_IsUndefined(rv) && !JS_IsNull(rv)) {
                                cell = inlay_ui_copy_text_slice(s, rv);
                                if (JS_HasException(s->js)) ok = false;
                            }
                            s->tree.table_cells[cell_off + r * spec.col_count + c] = cell;
                        }
                        JS_FreeValue(s->js, rv);
                    }

                    for (uint32_t c = 0u; c < spec.col_count; ++c) {
                        if (col_atoms[c] != JS_ATOM_NULL) JS_FreeAtom(s->js, col_atoms[c]);
                    }
                    if (!ok) {
                        JS_FreeValue(s->js, rows_v);
                        return false;
                    }
                }
            }
            JS_FreeValue(s->js, rows_v);
        }
        const JSValue ranges = JS_GetPropertyStr(s->js, props, "cellRanges");
        if (!JS_IsUndefined(ranges)) {
            uint32_t count = 0;
            bool ok = JS_IsArray(ranges) && read_array_length(s, ranges, &count);
            if (ok && count) {
                spec.range_offset = inlay_ui_alloc_pool(s, s->tree.cell_ranges, s->tree.cell_range_count,
                    s->tree.cell_range_cap, count, kTableCellHardCap);
                ok = spec.range_offset != INLAY_UI_NONE;
            }
            for (uint32_t j = 0; ok && j < count; ++j) {
                const JSValue r = JS_GetPropertyUint32(s->js, ranges, j);
                auto& dest = s->tree.cell_ranges[spec.range_offset + j];
                ok = JS_IsObject(r) && spec.row_count && spec.col_count &&
                    inlay_ui_opt_uint_prop(s,r,"top",spec.row_count-1u,&dest.top) &&
                    inlay_ui_opt_uint_prop(s,r,"bottom",spec.row_count-1u,&dest.bottom) &&
                    inlay_ui_opt_uint_prop(s,r,"left",spec.col_count-1u,&dest.left) &&
                    inlay_ui_opt_uint_prop(s,r,"right",spec.col_count-1u,&dest.right) &&
                    dest.top <= dest.bottom && dest.left <= dest.right;
                JS_FreeValue(s->js, r);
            }
            if (!ok) {
                JS_FreeValue(s->js, ranges);
                if (!JS_HasException(s->js)) JS_ThrowRangeError(s->js, "Table: cellRanges requires ordered, in-bounds rectangles");
                return false;
            }
            spec.range_count = count;
        }
        JS_FreeValue(s->js, ranges);
        if (inlay_ui_opt_uint_prop(s,props,"activeRow",UINT32_MAX,&spec.active_row)) {
            if (!inlay_ui_opt_uint_prop(s,props,"activeColumn",UINT32_MAX,&spec.active_col) ||
                spec.active_row >= spec.row_count || spec.active_col >= spec.col_count) {
                if (!JS_HasException(s->js)) JS_ThrowRangeError(s->js, "Table: activeRow and activeColumn must identify an existing cell");
                return false;
            }
        }
    }

    s->tree.table_specs[idx] = spec;
    return true;
}

bool parse_tree_widget(InlaySurface* s, JSValueConst props, bool has_props, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.tree_specs, s->tree.tree_spec_count,
                                             s->tree.tree_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    TreeSpec spec = {};
    if (has_props) {
        bool guide = true;
        if (inlay_ui_opt_bool_prop(s, props, "showIndentGuide", &guide)) {
            spec.show_indent_guide = guide ? 1 : -1;
        }
        spec.model_name = inlay_ui_string_slice_prop(s, props, "model");
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "rowHeight", &spec.row_height_px, false, 16.0, 128.0);
        if (JS_HasException(s->js)) return false;
        inlay_ui_opt_number_prop(s, props, "indent", &spec.indent_px, false, 4.0, 64.0);
        if (JS_HasException(s->js)) return false;
        if (!has_event(st.action, st.handler)) {
            if (!inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler)) {
                inlay_ui_parse_event_prop(s, props, "onClick", &st.action, &st.handler);
            }
            if (JS_HasException(s->js)) return false;
        }
    }
    s->tree.tree_specs[idx] = spec;
    return true;
}

bool parse_tree_item_widget(InlaySurface* s, JSValueConst props, bool has_props,
                            InlayUiNode& node, NodeStyle& st) {
    const uint32_t idx = inlay_ui_alloc_pool(s, s->tree.tree_item_specs, s->tree.tree_item_spec_count,
                                             s->tree.tree_item_spec_cap, 1u, s->desc.max_nodes);
    if (idx == INLAY_UI_NONE) return false;
    st.ext_idx = idx;

    TreeItemSpec spec = {};
    spec.on_toggle_handler = INLAY_UI_NONE;
    if (!has_props) {
        s->tree.tree_item_specs[idx] = spec;
        return true;
    }

    if (node.text.length == 0u) {
        const EtchStr lbl = inlay_ui_string_prop(s, props, "label");
        if (JS_HasException(s->js)) return false;
        if (lbl.length > 0u) {
            node.text = lbl;
        } else {
            const EtchStr tx = inlay_ui_string_prop(s, props, "text");
            if (JS_HasException(s->js)) return false;
            if (tx.length > 0u) node.text = tx;
        }
    }

    inlay_ui_opt_bool_prop(s, props, "defaultOpen", &spec.default_open);
    if (inlay_ui_opt_bool_prop(s, props, "open", &spec.open) ||
        (!JS_HasException(s->js) && inlay_ui_opt_bool_prop(s, props, "expanded", &spec.open))) {
        spec.controlled_open = true;
    }
    inlay_ui_opt_bool_prop(s, props, "selected", &spec.selected);
    if (inlay_ui_opt_bool_prop(s, props, "leaf", &spec.leaf)) {
        spec.leaf_explicit = true;
    }

    uint32_t icon_u = 0u;
    if (inlay_ui_opt_uint_prop(s, props, "iconId", ETCH_MAX_VECTOR_ICONS - 1u, &icon_u)) {
        st.icon_id = static_cast<uint16_t>(icon_u);
        st.flags2 |= Nf2HasIcon;
    }
    if (JS_HasException(s->js)) return false;

    if (inlay_ui_opt_bool_prop(s, props, "showIndentGuide", &spec.show_indent_guide)) {
        spec.guide_explicit = true;
    }
    inlay_ui_opt_number_prop(s, props, "rowHeight", &spec.row_height_px, false, 16.0, 128.0);
    if (JS_HasException(s->js)) return false;
    inlay_ui_opt_number_prop(s, props, "indent", &spec.indent_px, false, 4.0, 64.0);
    if (JS_HasException(s->js)) return false;

    if (!has_event(st.action, st.handler)) {
        if (!inlay_ui_parse_event_prop(s, props, "onSelect", &st.action, &st.handler)) {
            inlay_ui_parse_event_prop(s, props, "onClick", &st.action, &st.handler);
        }
        if (JS_HasException(s->js)) return false;
    }

    inlay_ui_parse_event_prop(s, props, "onToggle", &spec.on_toggle_action, &spec.on_toggle_handler);
    if (JS_HasException(s->js)) return false;

    s->tree.tree_item_specs[idx] = spec;
    return true;
}

void draw_vlist_standard_row(uint32_t row_id, float row_h, float font_px, uint16_t font_id,
                             EtchColor primary_fg, EtchColor hover_bg, const EtchTheme& theme,
                             bool is_selected, bool focusable, bool emit_a11y, bool has_content,
                             EtchStr label_ft, EtchStr detail_ft, EtchStr badge_ft, EtchStr meta_ft) {
    auto row = etch_box_desc_default();
    row.id = row_id;
    row.axis = ETCH_AXIS_ROW;
    row.width = etch_sizing_grow(0.f, 0.f);
    row.height = etch_sizing_fixed(row_h);
    row.padding = etch_padding_xy(12.f, 0.f);
    row.gap = 10.f;
    row.align_y = ETCH_ALIGN_Y_CENTER;
    row.background = is_selected ? theme.surface_selected : EtchColor{};
    if (focusable) row.hover_background = is_selected ? theme.surface_selected : hover_bg;
    else if (etch_focused(row_id)) etch_request_focus(0u);
    row.border_sides = {0.f, 0.f, 0.f, 1.f};
    row.border_color = theme.border_subtle;
    row.focusable = focusable;
    etch_begin_box(&row);

    // label_ft/detail_ft/badge_ft/meta_ft are already backed by frame_arena; avoid duplicate copies in non-selectable etch_text/a11y.
    label_ft.is_static = true;
    detail_ft.is_static = true;
    badge_ft.is_static = true;
    meta_ft.is_static = true;
    if (emit_a11y) {
        etch_emit_a11y_node(row_id, ETCH_A11Y_LIST_ITEM, label_ft, detail_ft,
                            (is_selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u) |
                            (focusable ? 0u : uint32_t(ETCH_A11Y_STATE_DISABLED)), focusable ? 3u : 0u, 0.f, {});
    }
    if (has_content) {
        auto left = etch_box_desc_default();
        left.axis = ETCH_AXIS_COL;
        left.width = etch_sizing_grow(0.f, 0.f);
        left.height = etch_sizing_fit(0.f, 0.f);
        left.gap = 1.f;
        left.shrink_width = true;
        etch_begin_box(&left);

        if (label_ft.length > 0u) {
            auto td = etch_text_desc_default();
            td.font_size_px = font_px;
            td.font_id = font_id;
            td.color = primary_fg;
            td.wrap = false;
            td.ellipsis = true;
            etch_text(label_ft, &td);
        }
        if (detail_ft.length > 0u) {
            auto sd = etch_text_desc_default();
            sd.font_size_px = std::fmax(10.f, font_px - 2.f);
            sd.color = theme.text_muted;
            sd.wrap = false;
            sd.ellipsis = true;
            etch_text(detail_ft, &sd);
        }
        etch_end_box();

        if (badge_ft.length > 0u) {
            auto b = etch_box_desc_default();
            b.padding = etch_padding_xy(7.f, 2.f);
            b.background = theme.surface_subtle;
            b.border_width = 1.f;
            b.border_color = theme.border_subtle;
            b.radius = etch_corners_all(theme.radius_small_px);
            b.align_y = ETCH_ALIGN_Y_CENTER;
            etch_begin_box(&b);
            auto bt = etch_text_desc_default();
            bt.font_size_px = 11.f;
            bt.font_id = uint16_t(ETCH_FONT_MEDIUM);
            bt.color = theme.text_secondary;
            bt.wrap = false;
            etch_text(badge_ft, &bt);
            etch_end_box();
        }
        if (meta_ft.length > 0u) {
            auto mt = etch_text_desc_default();
            mt.font_size_px = 11.5f;
            mt.font_id = uint16_t(ETCH_FONT_MONO);
            mt.opentype_flags = ETCH_OT_TABULAR_NUMS;
            mt.color = theme.text_muted;
            mt.wrap = false;
            etch_text(meta_ft, &mt);
        }
    }
    etch_end_box();
}

void draw_virtual_list_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                              uint32_t id, const EtchTheme& theme, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.vlist_spec_count) return;
    VirtualListSpec& spec = s->tree.vlist_specs[st.ext_idx];
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    const bool model_mode = (spec.mode == VListModel) && spec.model_name.len > 0u;
    const bool data_mode = (spec.mode == VListDataItems);
    const bool has_render_item = (spec.mode == VListRenderItem);

    const InlayModel* model = nullptr;
    if (model_mode) {
        const uint32_t ci = inlay_ui_content_index(s, INLAY_UI_VIRTUAL_LIST, inlay_ui_slice(s, spec.model_name));
        if (ci < s->content_count) model = static_cast<const InlayModel*>(s->content[ci].resource);
    }

    uint32_t child_count = 0u;
    if (!model_mode && !data_mode) {
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            ++child_count;
        }
    }

    const uint32_t total_count = model_mode
        ? (model ? inlay_model_count(model) : 0u)
        : (spec.total_count > 0u ? spec.total_count : (data_mode ? spec.data_count : child_count));

    auto vd = etch_virtual_list_desc_default();
    vd.id = id;
    vd.item_count = total_count;
    vd.item_height_px = spec.item_height_px > 0.f ? spec.item_height_px : 36.f;
    vd.row_gap_px = spec.row_gap_px;
    vd.overscan_rows = spec.overscan_rows;
    vd.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
    vd.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(320.f));
    if (st.flags & NfHasPadding) vd.padding = st.padding;
    if (st.bg.set) vd.background = inlay_ui_resolve_color(st.bg, theme, theme.bg_surface);
    if (st.border_color.set) vd.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_subtle);
    if (st.flags & NfHasBorderWidth) vd.border_width = std::fmax(0.f, st.border_width);
    if (st.flags & NfRadiusSet) vd.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_panel_px);
    vd.show_scrollbar = spec.show_scrollbar;
    vd.scroll_fade_px = spec.scroll_fade_px;
    vd.stick_to_bottom = spec.stick_to_bottom;
    // Etch measures laid-out children and maintains the scroll anchor, including
    // width changes and scrollbar drags. Model and data rows are fixed-height.
    vd.variable_height = spec.variable_height && !model_mode && !data_mode;

    const double stride = double(vd.item_height_px) +
                          double(vd.row_gap_px > 0.f ? std::round(vd.row_gap_px) : 0.f);
    ModelSelectionEntry* sel = model_mode ? find_or_add_model_selection(s, id) : nullptr;
    bool has_post_scroll_target = false;
    double post_scroll_target_y = 0.0;
    if (model_mode && model && sel) {
        const uint64_t cur_rev = inlay_model_revision(model);
        if (sel->last_model == model && sel->last_model_rev != cur_rev) {
            if (!(vd.stick_to_bottom && etch_virtual_list_is_at_bottom(id))) {
                const double cur_y = etch_virtual_list_scroll_offset(id);
                const double adj_y = cur_y > double(vd.padding.top) ? (cur_y - double(vd.padding.top)) : 0.0;
                const uint32_t first_visible =
                    stride > 0.0 ? static_cast<uint32_t>(std::floor(adj_y / stride)) : 0u;
                int64_t row_delta = 0;
                if (inlay_ui_model_replay_scroll_delta(model, sel->last_model_rev,
                                                       first_visible, &row_delta)) {
                    const double target_y = std::fmax(0.0, cur_y + double(row_delta) * stride);
                    etch_set_virtual_list_scroll_offset(id, target_y, true);
                    has_post_scroll_target = true;
                    post_scroll_target_y = target_y;
                }
            }
            sel->last_model_rev = cur_rev;
        } else if (sel->last_model != model) {
            sel->last_model = model;
            sel->last_model_rev = cur_rev;
        }
    }

    const EtchVirtualListSlice slice = etch_begin_virtual_list(&vd);
    if (has_post_scroll_target && post_scroll_target_y > slice.scroll_y + 0.5 &&
        post_scroll_target_y <= slice.max_scroll_y + 0.5) {
        etch_set_virtual_list_scroll_offset(id, post_scroll_target_y, true);
        etch_request_redraw(s->etch);
    }

    const bool disabled = (st.flags & NfDisabled) != 0u;
    if (model_mode && !reserve_row_ids(sel, slice.end_index - slice.first_index, s->frame_counter)) {
        etch_end_virtual_list();
        return;
    }
    if (model_mode || data_mode) {
        const bool dark = inlay_is_dark_theme(theme);
        const EtchColor hover_bg = (cold && cold->hover_bg.set)
            ? inlay_ui_resolve_color(cold->hover_bg, theme, theme.surface_hover)
            : (dark ? etch_rgba8(255, 255, 255, 10)
                    : etch_rgba8(theme.text_primary.r, theme.text_primary.g, theme.text_primary.b, 8u));
        const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.5f;
        const uint16_t font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
        const EtchColor primary_fg = resolve_ref(st.color, theme, theme.text_primary);
        const bool has_select_ev = has_event(st.action, st.handler);

        for (uint32_t i = slice.first_index; i < slice.end_index; ++i) {
            if (model_mode) {
                InlayModelRow mrow = {};
                const bool has_row = model && inlay_ui_model_read(model, i, &mrow);
                const bool is_selected = spec.controlled_selection
                    ? (spec.selected_index >= 0 && static_cast<uint32_t>(spec.selected_index) == i)
                    : (sel && sel->has_selection &&
                       (has_row && mrow.row_id != 0u ? (sel->selected_row_id == mrow.row_id) : (!sel->selected_row_id && sel->selected_index == i)));
                const uint32_t row_id = model_row_id(*sel, has_row ? mrow.row_id : 0u, i, s->frame_counter);
                const EtchStr label_ft = (has_row && mrow.label.length > 0u) ? inlay_ui_frame_text(s, mrow.label) : EtchStr{};
                const EtchStr detail_ft = (has_row && mrow.detail.length > 0u) ? inlay_ui_frame_text(s, mrow.detail) : EtchStr{};
                const EtchStr badge_ft = (has_row && mrow.badge.length > 0u) ? inlay_ui_frame_text(s, mrow.badge) : EtchStr{};
                draw_vlist_standard_row(row_id, vd.item_height_px, font_px, font_id, primary_fg, hover_bg,
                                        theme, is_selected, !disabled, true, has_row, label_ft, detail_ft, badge_ft, {});
                if (disabled) continue;
                if (etch_hovered(row_id)) etch_set_cursor(ETCH_CURSOR_HAND);
                if (is_activated(row_id)) {
                    if (!spec.controlled_selection && sel) {
                        sel->has_selection = true;
                        sel->selected_row_id = has_row ? mrow.row_id : 0u;
                        sel->selected_index = i;
                        etch_request_redraw(s->etch);
                    }
                    if (has_select_ev) {
                        auto jb = frame_json_begin(s->etch, frame_json_cap(label_ft.length, 64u));
                        frame_json_lit(jb, "{\"index\":");
                        frame_json_u32(jb, i);
                        frame_json_lit(jb, ",\"rowId\":");
                        model_event_key(jb, has_row ? mrow.row_id : 0u);
                        frame_json_lit(jb, ",\"label\":");
                        frame_json_quoted(jb, label_ft);
                        frame_json_lit(jb, "}");
                        queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
                    }
                }
            } else {
                const uint32_t row_id = etch_id_index(id, 0x710000u + i);
                const bool has_item = i < spec.data_count;
                EtchStr label_ft = {}, detail_ft = {}, badge_ft = {}, meta_ft = {};
                if (has_item) {
                    label_ft = inlay_ui_frame_text(s, inlay_ui_slice(s, s->tree.table_cells[spec.data_offset + i * 4u + 0u]));
                    detail_ft = inlay_ui_frame_text(s, inlay_ui_slice(s, s->tree.table_cells[spec.data_offset + i * 4u + 1u]));
                    badge_ft = inlay_ui_frame_text(s, inlay_ui_slice(s, s->tree.table_cells[spec.data_offset + i * 4u + 2u]));
                    meta_ft = inlay_ui_frame_text(s, inlay_ui_slice(s, s->tree.table_cells[spec.data_offset + i * 4u + 3u]));
                }
                draw_vlist_standard_row(row_id, vd.item_height_px, font_px, font_id, primary_fg, hover_bg,
                                        theme, false, !disabled && has_select_ev, false, has_item, label_ft, detail_ft, badge_ft, meta_ft);
                if (disabled) continue;
                if (has_select_ev) {
                    if (etch_hovered(row_id)) etch_set_cursor(ETCH_CURSOR_HAND);
                    if (is_activated(row_id)) {
                        auto jb = frame_json_begin(s->etch, 32u);
                        frame_json_lit(jb, "{\"index\":");
                        frame_json_u32(jb, i);
                        frame_json_lit(jb, "}");
                        queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
                    }
                }
            }
        }
        etch_end_virtual_list();
        return;
    }

    // Windowed child / renderItem mode (keyed by root-relative spec.path_id so separate panes never collide).
    const bool has_on_range = has_event(spec.on_range_action, spec.on_range_handler);
    VirtualListWinEntry* win = (has_render_item || has_on_range)
        ? find_or_add_vlist_cache(s, spec, child_count)
        : nullptr;
    if (win) win->at_bottom = slice.at_bottom;

    // Source rows and sibling links are both ordered. Skip the leading buffer
    // once, then walk the drawn slice directly, including null-row spacers.
    const uint32_t win_end = spec.window.first + child_count;
    uint32_t child = node.first_child;
    for (uint32_t i = spec.window.first; i < slice.first_index && child != INLAY_UI_NONE; ++i) {
        child = s->tree.nodes[child].next_sibling;
    }
    const bool prev_col = s->draw_parent_col;
    s->draw_parent_col = true;
    for (uint32_t row = slice.first_index; row < slice.end_index; ++row) {
        if (row >= spec.window.first && child != INLAY_UI_NONE) {
            inlay_ui_draw_node(s, child, id, theme, events);
            child = s->tree.nodes[child].next_sibling;
        } else {
            auto ph = etch_box_desc_default();
            ph.width = etch_sizing_grow(0.f, 0.f);
            ph.height = etch_sizing_fixed(vd.item_height_px);
            etch_box(&ph);
        }
    }
    s->draw_parent_col = prev_col;
    etch_end_virtual_list();

    // Record the next build's demand even when the current tree covers it. A
    // resize can then shrink a large tree without scheduling JS just to trim it.
    if (win && (has_render_item || has_on_range)) {
        const auto range = prefetch_range(slice.first_index, slice.end_index, total_count, spec.overscan_rows);
        const bool changed = win->requested.first != range.first || win->requested.end != range.end;
        const bool escaped = slice.end_index > slice.first_index &&
                             (slice.first_index < spec.window.first || slice.end_index > win_end);
        if (has_render_item || escaped) win->requested = range;
        if (escaped && (has_render_item || changed)) {
            events->vlist_refill |= has_render_item;
            if (has_on_range && changed) {
                auto jb = frame_json_begin(s->etch, 128u);
                frame_json_lit(jb, "{\"first\":");
                frame_json_u32(jb, range.first);
                frame_json_lit(jb, ",\"end\":");
                frame_json_u32(jb, range.end);
                frame_json_lit(jb, ",\"visibleFirst\":");
                frame_json_u32(jb, slice.first_index);
                frame_json_lit(jb, ",\"visibleEnd\":");
                frame_json_u32(jb, slice.end_index);
                frame_json_lit(jb, ",\"total\":");
                frame_json_u32(jb, total_count);
                frame_json_lit(jb, "}");
                const EtchStr payload = frame_json_finish(jb);
                if (payload.length > 0u) {
                    queue_slice_event(s, events, spec.on_range_action, spec.on_range_handler, payload);
                }
            } else if (has_render_item) {
                etch_request_redraw(s->etch);
            }
        }
    }
}

void draw_table_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st, uint32_t id,
                       const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    if (st.ext_idx == INLAY_UI_NONE || st.ext_idx >= s->tree.table_spec_count) return;
    const TableSpec& spec = s->tree.table_specs[st.ext_idx];
    const bool disabled = (st.flags & NfDisabled) != 0u;
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    // Composable <Table><TableHeader>...</TableHeader><TableRow><TableCell>...</TableCell></TableRow></Table>
    if (node.first_child != INLAY_UI_NONE) {
        const EtchGridTrack* tracks = nullptr;
        uint32_t track_count = 0u;
        if (cold && (cold->cflags2 & Cf2HasGridColTracks) && cold->grid_col_track_cnt > 0u &&
            cold->grid_col_track_off + cold->grid_col_track_cnt <= s->tree.grid_track_count) {
            tracks = s->tree.grid_tracks + cold->grid_col_track_off;
            track_count = cold->grid_col_track_cnt;
        } else if (spec.col_count > 0u) {
            auto* tr = static_cast<EtchGridTrack*>(
                etch_frame_arena_alloc(s->etch, size_t(spec.col_count) * sizeof(EtchGridTrack), alignof(EtchGridTrack)));
            if (tr) {
                for (uint32_t c = 0u; c < spec.col_count; ++c) {
                    const TableColSpec& cs = s->tree.table_cols[spec.col_offset + c];
                    tr[c] = (cs.sizing == uint8_t(ETCH_TABLE_COL_FIXED))
                        ? etch_grid_px(cs.width_px)
                        : etch_grid_fr(cs.width_px > 0.f ? cs.width_px : 1.f, cs.min_width_px, 0.f);
                }
                tracks = tr;
                track_count = spec.col_count;
            }
        } else {
            uint32_t inferred = 0u;
            for (uint32_t r = node.first_child; r != INLAY_UI_NONE && inferred == 0u; r = s->tree.nodes[r].next_sibling) {
                if (hidden_child(s, r)) continue;
                if (s->tree.nodes[r].kind == INLAY_UI_TABLE_HEADER || s->tree.nodes[r].kind == INLAY_UI_TABLE_ROW) {
                    for (uint32_t c = s->tree.nodes[r].first_child; c != INLAY_UI_NONE; c = s->tree.nodes[c].next_sibling) {
                        if (!hidden_child(s, c)) ++inferred;
                    }
                }
            }
            if (inferred > 0u) {
                if (inferred > 4096u) inferred = 4096u;
                auto* tr = static_cast<EtchGridTrack*>(
                    etch_frame_arena_alloc(s->etch, size_t(inferred) * sizeof(EtchGridTrack), alignof(EtchGridTrack)));
                if (tr) {
                    for (uint32_t c = 0u; c < inferred; ++c) tr[c] = etch_grid_fr(1.f, 0.f, 0.f);
                    tracks = tr;
                    track_count = inferred;
                }
            }
        }

        const bool sticky_hdr = spec.sticky_header;
        const float cell_pad_x = spec.cell_padding_x;
    const float cell_font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;
        const bool dark = inlay_is_dark_theme(theme);

        auto outer = etch_box_desc_default();
        outer.axis = ETCH_AXIS_COL;
        outer.width = etch_sizing_grow(0.f, 0.f);
        outer.height = etch_sizing_fit(0.f, 0.f);
        outer.background = theme.bg_table;
        outer.border_color = theme.border_subtle;
        outer.border_width = 1.f;
        outer.radius = etch_corners_all(theme.radius_table_px);
        outer.continuous_corners = true;
        outer.clip_children = true;
        inlay_ui_populate_box_desc(s, st, theme, id, outer, use_layer);
        outer.axis = ETCH_AXIS_COL;
        outer.grid_tracks = nullptr;
        outer.grid_track_count = 0u;
        outer.grid_columns = 0u;
        etch_begin_box(&outer);

        const auto draw_table_cells = [&](uint32_t row_node_idx, uint32_t row_eid, bool is_header) {
            const auto& rnode = s->tree.nodes[row_node_idx];
            uint32_t ci = 0u;
            for (uint32_t at = rnode.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling, ++ci) {
                if (inlay_ui_skip_hidden(s, at, row_eid)) continue;
                const auto& cnode = s->tree.nodes[at];
                const auto& cst = s->tree.styles[at];
                const uint32_t cid = etch_id_index(row_eid, cnode.id);
                if (cnode.kind != INLAY_UI_TABLE_CELL) {
                    inlay_ui_draw_node(s, at, row_eid, theme, events);
                    continue;
                }
                inlay_ui_stamp_drawn(s, at, cid);
                auto cell = etch_box_desc_default();
                cell.axis = ETCH_AXIS_ROW;
                cell.width = etch_sizing_grow(0.f, 0.f);
                cell.height = etch_sizing_fit(0.f, 0.f);
                cell.align_y = ETCH_ALIGN_Y_CENTER;
                cell.padding = etch_padding_xy(cell_pad_x, is_header ? 7.f : 8.f);
                cell.gap = 6.f;
                if (ci < spec.col_count && (cst.flags & NfHasAlignX) == 0u) {
                    cell.align_x = static_cast<EtchAlignX>(s->tree.table_cols[spec.col_offset + ci].align_x);
                }
                inlay_ui_populate_box_desc(s, cst, theme, cid, cell, false);
                etch_begin_box(&cell);

                bool pushed_cinh = false;
                auto* e = inlay_ui_ext(s);
                if (e->text_inherit_depth < kMaxTextInherit) {
                    InheritedTextStyle cinh = e->text_inherit_depth > 0u
                        ? e->text_inherit_stack[e->text_inherit_depth - 1u]
                        : InheritedTextStyle{};
                    cinh.has_color = true;
                    cinh.color = is_header ? theme.text_muted : resolve_ref(cst.color, theme, theme.text_primary);
                    cinh.has_font_size = true;
                    cinh.font_size = is_header ? std::fmax(10.5f, cell_font_px - 1.5f) : cell_font_px;
                    cinh.has_font_id = true;
                    cinh.font_id = (cst.flags & NfHasFontId) ? cst.font_id
                                 : static_cast<uint16_t>(is_header ? ETCH_FONT_SEMIBOLD : ETCH_FONT_SANS);
                    e->text_inherit_stack[e->text_inherit_depth++] = cinh;
                    pushed_cinh = true;
                }
                const bool prev_col = s->draw_parent_col;
                s->draw_parent_col = (cell.axis == ETCH_AXIS_COL);
                if (cnode.first_child != INLAY_UI_NONE) {
                    for (uint32_t ch = cnode.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
                        inlay_ui_draw_node(s, ch, cid, theme, events);
                    }
                } else if (cnode.text.length > 0u) {
                    auto td = etch_text_desc_default();
                    td.font_size_px = is_header ? std::fmax(10.5f, cell_font_px - 1.5f) : cell_font_px;
                    td.font_id = (cst.flags & NfHasFontId) ? cst.font_id
                               : static_cast<uint16_t>(is_header ? ETCH_FONT_SEMIBOLD : ETCH_FONT_SANS);
                    td.color = is_header ? theme.text_muted : resolve_ref(cst.color, theme, theme.text_primary);
                    td.wrap = false;
                    td.ellipsis = true;
                    etch_text(inlay_ui_frame_text(s, cnode.text), &td);
                }
                s->draw_parent_col = prev_col;
                if (pushed_cinh) --e->text_inherit_depth;
                etch_end_box();
            }
        };

        const auto init_header_row = [&](EtchBoxDesc& hrow, EtchSizing height_sizing) noexcept {
            hrow.axis = ETCH_AXIS_ROW;
            hrow.width = etch_sizing_grow(0.f, 0.f);
            hrow.height = height_sizing;
            hrow.align_y = ETCH_ALIGN_Y_CENTER;
            hrow.background = spec.header_bg.set ? inlay_ui_resolve_color(spec.header_bg, theme, theme.bg_elevated)
                                                 : (dark ? etch_rgba8(255u, 255u, 255u, 6u) : theme.surface_subtle);
            hrow.border_sides = {0.f, 0.f, 0.f, 1.f};
            hrow.border_color = theme.border_line;
            if (tracks && track_count > 0u) {
                hrow.grid_tracks = tracks;
                hrow.grid_track_count = track_count;
                hrow.grid_columns = static_cast<uint16_t>(track_count);
            }
        };

        bool has_explicit_header = false;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            if (s->tree.nodes[at].kind != INLAY_UI_TABLE_HEADER) continue;
            has_explicit_header = true;
            if (inlay_ui_skip_hidden(s, at, id)) continue;
            const uint32_t hid = etch_id_index(id, s->tree.nodes[at].id);
            inlay_ui_stamp_drawn(s, at, hid);
            auto hrow = etch_box_desc_default();
            init_header_row(hrow, etch_sizing_fit(spec.header_height_px, 0.f));
            inlay_ui_populate_box_desc(s, s->tree.styles[at], theme, hid, hrow, false);
            etch_begin_box(&hrow);
            draw_table_cells(at, hid, true);
            etch_end_box();
        }
        if (!has_explicit_header && spec.col_count > 0u) {
            auto hrow = etch_box_desc_default();
            hrow.id = etch_id_index(id, 0x7AB9u);
            init_header_row(hrow, etch_sizing_fixed(spec.header_height_px));
            etch_begin_box(&hrow);
            for (uint32_t c = 0u; c < spec.col_count; ++c) {
                const TableColSpec& cs = s->tree.table_cols[spec.col_offset + c];
                auto hcell = etch_box_desc_default();
                hcell.axis = ETCH_AXIS_ROW;
                hcell.width = etch_sizing_grow(0.f, 0.f);
                hcell.height = etch_sizing_grow(0.f, 0.f);
                hcell.align_x = static_cast<EtchAlignX>(cs.align_x);
                hcell.align_y = ETCH_ALIGN_Y_CENTER;
                hcell.padding = etch_padding_xy(cell_pad_x, 0.f);
                etch_begin_box(&hcell);
                auto td = etch_text_desc_default();
                td.font_size_px = std::fmax(10.5f, cell_font_px - 1.5f);
                td.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
                td.color = theme.text_muted;
                td.wrap = false;
                td.ellipsis = true;
                etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, cs.title)), &td);
                etch_end_box();
            }
            etch_end_box();
        }

        // Pass 2: Body rows (optionally inside a sticky-header scroll box)
        if (sticky_hdr) {
            auto sc = etch_box_desc_default();
            sc.id = etch_id_index(id, 0x7ABAu);
            sc.axis = ETCH_AXIS_COL;
            sc.width = etch_sizing_grow(0.f, 0.f);
            sc.height = etch_sizing_grow(0.f, 0.f);
            sc.scroll_y = true;
            sc.clip_children = true;
            sc.show_scrollbar = true;
            sc.animate_children = (st.flags3 & Nf3AnimateChildren) != 0u;
            etch_begin_box(&sc);
        }
        uint32_t row_idx = 0u, visible_row = 0u;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            if (s->tree.nodes[at].kind == INLAY_UI_TABLE_HEADER) continue;
            if (s->tree.nodes[at].kind != INLAY_UI_TABLE_ROW) {
                inlay_ui_draw_node(s, at, id, theme, events);
                continue;
            }
            if (inlay_ui_skip_hidden(s, at, id)) {
                ++row_idx;
                continue;
            }
            const auto& rst = s->tree.styles[at];
            const ColdVisualStyle* rcold = inlay_ui_get_cold(s, rst);
            const bool row_disabled = disabled || (rst.flags & NfDisabled);
            const uint32_t rid = etch_id_index(id, s->tree.nodes[at].id);
            const bool is_sel = ((rst.flags2 & Nf2Selected) != 0u) ||
                                (spec.selected_row >= 0 && int32_t(row_idx) == spec.selected_row);
            inlay_ui_stamp_drawn(s, at, rid);

            auto rbox = etch_box_desc_default();
            rbox.axis = ETCH_AXIS_ROW;
            rbox.width = etch_sizing_grow(0.f, 0.f);
            rbox.height = etch_sizing_fit(spec.row_height_px, 0.f);
            rbox.align_y = ETCH_ALIGN_Y_CENTER;
            rbox.background = is_sel
                ? resolve_ref(spec.selected_row_bg, theme, theme.surface_selected)
                : ((spec.zebra && (visible_row & 1u) != 0u) ? resolve_ref(spec.zebra_bg, theme, theme.zebra_row) : etch_color_transparent());
            if (!row_disabled) rbox.hover_background = resolve_ref(spec.hover_row_bg, theme, theme.surface_hover);
            auto next = s->tree.nodes[at].next_sibling;
            while (next != INLAY_UI_NONE && (hidden_child(s, next) || s->tree.nodes[next].kind == INLAY_UI_TABLE_HEADER))
                next = s->tree.nodes[next].next_sibling;
            if (next != INLAY_UI_NONE) {
                rbox.border_sides = {0.f, 0.f, 0.f, 1.f};
                rbox.border_color = theme.border_line;
            }
            if (tracks && track_count > 0u) {
                rbox.grid_tracks = tracks;
                rbox.grid_track_count = track_count;
                rbox.grid_columns = static_cast<uint16_t>(track_count);
            }
            if (has_event(rst.action, rst.handler) || has_event(st.action, st.handler)) {
                rbox.focusable = true;
            }
            inlay_ui_populate_box_desc(s, rst, theme, rid, rbox, false);
            if (row_disabled) {
                rbox.focusable = false;
                if (etch_focused(rid)) etch_request_focus(0u);
            }

            // Push group hover state if <TableRow cls="group"> is used!
            auto* e = inlay_ui_ext(s);
            bool pushed_rg = false;
            if (rcold && (rcold->cflags2 & Cf2Group) && e->group_depth < kMaxGroupStack) {
                e->group_stack[e->group_depth++] = {rcold->group_name_hash, etch_hovered(rid), etch_pressed(rid)};
                pushed_rg = true;
            }
            etch_begin_box(&rbox);
            draw_table_cells(at, rid, false);
            etch_end_box();
            if (pushed_rg) --e->group_depth;

            if (!row_disabled && etch_hovered(rid) && (has_event(rst.action, rst.handler) || has_event(st.action, st.handler))) {
                etch_set_cursor(ETCH_CURSOR_HAND);
            }
            if (!row_disabled && is_activated(rid)) {
                if (has_event(rst.action, rst.handler)) {
                    queue_slice_event(s, events, rst.action, rst.handler, ETCH_STR_LIT("null"), true);
                }
                if (has_event(st.action, st.handler)) {
                    auto jb = frame_json_begin(s->etch, 32u);
                    frame_json_lit(jb, "{\"row\":");
                    frame_json_u32(jb, row_idx);
                    frame_json_lit(jb, "}");
                    queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
                }
            }
            ++row_idx;
            ++visible_row;
        }
        if (sticky_hdr) etch_end_box();
        etch_end_box();
        return;
    }

    if (spec.col_count == 0u) {
        auto empty = etch_box_desc_default();
        empty.id = id;
        empty.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
        empty.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(spec.header_height_px + spec.row_height_px));
        empty.background = resolve_ref(st.bg, theme, theme.bg_table);
        empty.border_color = resolve_ref(st.border_color, theme, theme.border_line);
        empty.border_width = 1.f;
        empty.radius = etch_corners_all(theme.radius_table_px);
        etch_box(&empty);
        return;
    }

    auto* cols = static_cast<EtchTableColumnDesc*>(etch_frame_arena_alloc(s->etch,
        size_t(spec.col_count) * sizeof(EtchTableColumnDesc), alignof(EtchTableColumnDesc)));
    if (!cols) {
        inlay_ui_record_error(s, "Table: column storage exhausted; reduce the column count");
        return;
    }
    for (uint32_t c = 0u; c < spec.col_count; ++c) {
        const TableColSpec& cs = s->tree.table_cols[spec.col_offset + c];
        cols[c] = etch_table_column_desc_default();
        cols[c].id = etch_id_index(id, 0x7AB0u + c);
        cols[c].title = inlay_ui_frame_text(s, inlay_ui_slice(s, cs.title));
        cols[c].sizing = static_cast<EtchTableColumnSizing>(cs.sizing);
        cols[c].width = cs.width_px;
        cols[c].min_width = cs.min_width_px;
        cols[c].max_width = cs.max_width_px;
        cols[c].align_x = static_cast<EtchAlignX>(cs.align_x);
        cols[c].pin = cs.pin;
        cols[c].resizable = !disabled && cs.resizable;
        cols[c].sortable = !disabled && cs.sortable;
    }

    const EtchStr prefix = inlay_ui_slice(s, spec.cell_id_prefix);
    auto* storage = inlay_ui_ext(s);
    const uint32_t prefix_hash = inlay_fnv1a_32(prefix.chars, prefix.length);
    if (prefix.length && !inlay_grow_pod(storage->element_aliases, storage->element_alias_cap,
            storage->element_alias_count + spec.span_count + 2u * spec.col_count, 128u, 3u * kTableCellHardCap)) {
        inlay_ui_record_error(s, "Table: too many element IDs. Page the table or omit cellIdPrefix.");
        return;
    }
    auto register_headers = [&]() {
        if (!prefix.length) return;
        for (uint32_t c = 0; c < spec.col_count; ++c) {
            char suffix[32];
            const int n = std::snprintf(suffix, sizeof suffix, "-resizer-%u", c);
            if (cols[c].resizable) {
                const uint32_t hash = inlay_fnv1a_32(suffix, size_t(n), prefix_hash);
                storage->element_aliases[storage->element_alias_count++] = {hash ? hash : 1u, etch_id_index(cols[c].id, 0x7600u)};
            }
            if (!spec.span_count) {
                const int len = std::snprintf(suffix, sizeof suffix, "-header-%u", c);
                const uint32_t hash = inlay_fnv1a_32(suffix, size_t(len), prefix_hash);
                storage->element_aliases[storage->element_alias_count++] = {hash ? hash : 1u, etch_id_index(cols[c].id, 0x7601u)};
            }
        }
    };
    if (spec.span_count > 0u) {
        auto* spans = static_cast<EtchTableSpan*>(etch_frame_arena_alloc(s->etch,
            size_t(spec.span_count) * sizeof(EtchTableSpan), alignof(EtchTableSpan)));
        if (!spans) {
            inlay_ui_record_error(s, "Table: span storage exhausted; reduce the cell count");
            return;
        }
        const uint32_t alias_start = storage->element_alias_count;
        for (uint32_t i = 0u; i < spec.span_count; ++i) {
            const auto& sc = s->tree.table_span_cells[spec.span_offset + i];
            char suffix[32];
            const int n = std::snprintf(suffix, sizeof suffix, "-c%u-%u", unsigned(sc.row), unsigned(sc.column));
            const uint32_t hash = inlay_fnv1a_32(suffix, size_t(n), prefix_hash);
            const uint32_t local = hash ? hash : 1u;
            spans[i] = {etch_id_index(id, local), sc.row, sc.column, sc.row_span, sc.col_span};
            if (prefix.length) storage->element_aliases[storage->element_alias_count++] = {local, spans[i].id};
        }
        const EtchColor clear{};
        auto td = etch_table_desc_default();
        td.id = id;
        td.columns = cols;
        td.column_count = spec.col_count;
        td.item_count = spec.row_count;
        td.span_row_count = spec.row_count;
        td.header_height_px = spec.header_height_px;
        td.row_height_px = spec.row_height_px;
        td.cell_padding_x = 0.f;
        td.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
        td.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fit(0.f, 0.f));
        td.padding = etch_padding_all(0.f);
        td.background = clear;
        td.header_background = clear;
        td.zebra_color = clear;
        td.hover_row_color = clear;
        td.selected_row_color = clear;
        td.border_color = clear;
        td.border_width = 0.f;
        td.radius = etch_corners_all(0.f);
        td.show_scrollbar = false;
        td.show_column_lines = false;
        td.horizontal_scroll = false;
        td.keyboard_navigation = false;
        td.spans = spans;
        td.span_count = spec.span_count;
        if (!etch_begin_table(&td).opened) {
            storage->element_alias_count = alias_start;
            inlay_ui_record_error(s, "Table: cannot lay out spanCells. Remove overlapping spans or page the table.");
            return;
        }
        register_headers();
        const bool clickable = !disabled && has_event(spec.on_cell_action, spec.on_cell_handler);
        for (uint32_t i = 0u; i < spec.span_count; ++i) {
            const auto& sc = s->tree.table_span_cells[spec.span_offset + i];
            auto cd = etch_table_span_cell_desc_default();
            cd.index = i;
            cd.padding = etch_padding_all(8.f);
            cd.min_height = spec.header_height_px;
            cd.background = clear;
            cd.border_color = theme.border_subtle;
            cd.border_width = 1.f;
            cd.hover_background = clear;
            cd.clickable = clickable;
            const EtchTableSpanCellInfo info = etch_table_begin_span_cell(&cd);
            if (!info.id) continue;
            const EtchTypeMetrics role = etch_type_metrics(sc.header ? ETCH_TYPE_CAPTION : ETCH_TYPE_BODY);
            auto tx = etch_text_desc_default();
            tx.font_size_px = role.size;
            tx.font_id = role.face;
            tx.color = theme.text_primary;
            tx.wrap = true;
            tx.ellipsis = false;
            EtchStr text = inlay_ui_frame_text(s, inlay_ui_slice(s, sc.text));
            if (text.length == 0u) text = ETCH_STR_LIT(" ");
            etch_text(text, &tx);
            etch_table_end_span_cell();
            if (clickable && info.clicked) {
                const EtchStr key = inlay_ui_slice(s, s->tree.table_cols[spec.col_offset + info.column].key);
                auto jb = frame_json_begin(s->etch, frame_json_cap(key.length, 256u));
                frame_json_lit(jb, "{\"row\":"); frame_json_u32(jb, info.row);
                frame_json_lit(jb, ",\"column\":"); frame_json_u32(jb, info.column);
                frame_json_lit(jb, ",\"key\":"); frame_json_quoted(jb, key);
                frame_json_lit(jb, ",\"shift\":"); frame_json_bool(jb, (etch_key_mods() & ETCH_MOD_SHIFT) != 0);
                frame_json_lit(jb, ",\"additive\":"); frame_json_bool(jb, (etch_key_mods() & ETCH_MOD_PRIMARY) != 0);
                frame_json_lit(jb, ",\"doubleClick\":"); frame_json_bool(jb, info.double_clicked);
                frame_json_lit(jb, "}");
                queue_slice_event(s, events, spec.on_cell_action, spec.on_cell_handler, frame_json_finish(jb));
            }
        }
        etch_end_table();
        if (!disabled && cold) inlay_ui_dispatch_dnd_and_keys(s, cold, id, events);
        return;
    }

    const float cell_font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;
    const float auto_h = std::fmin(
        420.f,
        spec.header_height_px + float(spec.row_count > 0u ? spec.row_count : 1u) * spec.row_height_px + 4.f);

    auto td = etch_table_desc_default();
    td.id = id;
    td.columns = cols;
    td.column_count = spec.col_count;
    td.item_count = spec.row_count;
    td.header_height_px = spec.header_height_px;
    td.row_height_px = spec.row_height_px;
    td.cell_padding_x = spec.cell_padding_x;
    td.header_font_size_px = std::fmax(10.f, cell_font_px - 1.f);
    td.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
    td.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_fixed(auto_h));
    if (st.flags & NfHasPadding) td.padding = st.padding;
    if (st.bg.set) td.background = inlay_ui_resolve_color(st.bg, theme, theme.bg_table);
    if (spec.header_bg.set) td.header_background = inlay_ui_resolve_color(spec.header_bg, theme, theme.bg_elevated);
    if (!spec.zebra) td.zebra_color = etch_color_transparent();
    else if (spec.zebra_bg.set) td.zebra_color = inlay_ui_resolve_color(spec.zebra_bg, theme, theme.zebra_row);
    if (spec.hover_row_bg.set) td.hover_row_color = inlay_ui_resolve_color(spec.hover_row_bg, theme, theme.selection_hover);
    if (spec.selected_row_bg.set) td.selected_row_color = inlay_ui_resolve_color(spec.selected_row_bg, theme, theme.surface_selected);
    if (st.border_color.set) td.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_line);
    if (st.flags & NfHasBorderWidth) td.border_width = std::fmax(0.f, st.border_width);
    if (st.flags & NfRadiusSet) td.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_table_px);
    td.show_scrollbar = true;
    td.show_column_lines = spec.show_column_lines;
    td.horizontal_scroll = spec.horizontal_scroll;
    td.keyboard_navigation = !disabled;
    if (disabled) {
        if (etch_focused(id)) etch_request_focus(0u);
        td.hover_row_color = etch_color_transparent();
    }
    td.scroll_fade_px = 12.f;
    TableSortCache* cache = find_or_add_table_sort_cache(s, id);
    if (!cache) {
        inlay_ui_record_error(s, "Table: cannot allocate sort cache; reduce simultaneous tables");
        return;
    }
    bool synced_controlled_sort = false;
    const bool controlled = spec.has_sort && spec.sort_col >= 0 && uint32_t(spec.sort_col) < spec.col_count;
    if (controlled) {
        const uint32_t want_col = static_cast<uint32_t>(spec.sort_col);
        td.default_sort_column = want_col;
        td.default_sort_descending = spec.sort_desc;
        if (cache && (!cache->controlled_applied ||
                      cache->last_controlled_col != spec.sort_col ||
                      cache->last_controlled_desc != spec.sort_desc)) {
            etch_set_table_sort(id, want_col, spec.sort_desc);
            cache->controlled_applied = true;
            cache->last_controlled_col = spec.sort_col;
            cache->last_controlled_desc = spec.sort_desc;
            synced_controlled_sort = true;
        }
    } else if (cache) {
        cache->controlled_applied = false;
        cache->last_controlled_col = -1;
        cache->last_controlled_desc = false;
    }

    const EtchTableResult request = etch_begin_table(&td);
    if (!request.opened) {
        inlay_ui_record_error(s, "Table: unable to open table. Check the column constraints and nesting depth.");
        return;
    }
    register_headers();
    EtchTableResult res = request;
    if (controlled && (res.sort_column != td.default_sort_column || res.sort_descending != td.default_sort_descending)) {
        // A header click is a request. Keep displayed rows bound to the props even
        // if the host declines it, and reconcile native header state next frame.
        res.sort_column = td.default_sort_column;
        res.sort_descending = td.default_sort_descending;
        if (cache) cache->controlled_applied = false;
        etch_request_redraw(s->etch);
    }
    if (disabled) {
        EtchA11yOverrideDesc aov = {};
        aov.element_id = id;
        aov.add_states = ETCH_A11Y_STATE_DISABLED;
        aov.has_actions_mask = true;
        etch_set_a11y_override(&aov);
    }

    // Maintain cached index-indirection sort order (0 JS ticks when sorting natively).
    const bool sort_col_valid = res.sort_column < spec.col_count &&
                                s->tree.table_cols[spec.col_offset + res.sort_column].sortable;
    const uint32_t target_sort_col = sort_col_valid ? res.sort_column : UINT32_MAX;
    if (cache) {
        const bool same_tree = (cache->tree_revision == s->tree_revision &&
                                cache->row_count == spec.row_count &&
                                (spec.row_count == 0u || cache->row_order != nullptr));
        const bool sort_changed = (cache->sort_col != target_sort_col || cache->sort_desc != res.sort_descending);
        if (!same_tree || sort_changed) {
            const uint64_t data_hash = same_tree
                ? cache->data_hash
                : compute_table_data_hash(s, spec);
            if (cache->data_hash != data_hash || cache->row_count != spec.row_count || sort_changed ||
                (spec.row_count > 0u && !cache->row_order)) {
                const bool is_num = sort_col_valid && s->tree.table_cols[spec.col_offset + res.sort_column].numeric;
                if (!rebuild_table_sort_order(s, cache, spec, res.sort_column, is_num, res.sort_descending,
                                              sort_col_valid, data_hash)) {
                    cache->row_count = 0u;
                    etch_end_table();
                    inlay_ui_record_error(s, "Table: cannot allocate sort order; page the data or reduce rows");
                    return;
                }
            } else {
                cache->tree_revision = s->tree_revision;
            }
        }
    }

    const EtchColor cell_fg = resolve_ref(st.color, theme, theme.text_primary);
    const EtchColor sel_bg = resolve_ref(spec.selected_row_bg, theme, theme.surface_selected);
    const uint16_t base_font = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);

    if (cache && spec.active_row == INLAY_UI_NONE) cache->revealed = false;
    if (cache && spec.active_row != INLAY_UI_NONE && (!cache->revealed || cache->reveal_row != spec.active_row || cache->reveal_col != spec.active_col || request.sort_changed)) {
        uint32_t row = spec.active_row;
        if (cache->row_order) for (uint32_t i=0; i<cache->row_count; ++i) if (cache->row_order[i] == row) { row=i; break; }
        etch_table_reveal_cell(row,spec.active_col);
        cache->reveal_row = spec.active_row; cache->reveal_col = spec.active_col; cache->revealed = true;
    }
    uint32_t peek_disp = res.slice.first_index;
    uint32_t disp_row = 0u;
    int32_t clicked_orig_row = -1;
    const bool track_cells = !disabled && has_event(spec.on_drag_action,spec.on_drag_handler);
    if (!track_cells || !etch_active(cache->drag_owner)) cache->drag_owner = 0;

    while (peek_disp < res.slice.end_index) {
        const uint32_t orig_row =
            (cache && cache->row_order && peek_disp < cache->row_count) ? cache->row_order[peek_disp] : peek_disp;
        const EtchColor row_bg = (spec.selected_row >= 0 && int32_t(orig_row) == spec.selected_row)
            ? sel_bg
            : EtchColor{};
        if (!etch_table_next_row(&disp_row, row_bg, {})) break;

        for (uint32_t c = 0u; etch_table_next_visible_column(&c); ) {
            bool selected = false;
            for (uint32_t j = 0; j < spec.range_count; ++j) {
                const auto& range = s->tree.cell_ranges[spec.range_offset + j];
                if (orig_row >= range.top && orig_row <= range.bottom && c >= range.left && c <= range.right) {
                    selected = true; break;
                }
            }
            const bool active = orig_row == spec.active_row && c == spec.active_col;
            if (selected || active) {
                auto* paint = static_cast<EtchRectDrawDesc*>(etch_frame_arena_alloc(s->etch,sizeof(EtchRectDrawDesc),alignof(EtchRectDrawDesc)));
                if (!paint) { inlay_ui_record_error(s,"Table: no frame memory for selected cells"); break; }
                *paint = etch_rect_draw_desc_default();
                paint->fill = theme.surface_selected;
                if (active) { paint->border_width = 2.f; paint->border_color = theme.focus_ring; }
                etch_draw_after_layout([](EtchRect rect,void* data) {
                    auto& d = *static_cast<EtchRectDrawDesc*>(data);
                    d.rect = rect;
                    etch_draw_rect(&d);
                },paint,false);
            }
            const TextSlice cell_sl = s->tree.table_cells[spec.cell_offset + orig_row * spec.col_count + c];
            const bool is_num = s->tree.table_cols[spec.col_offset + c].numeric;
            auto tx = etch_text_desc_default();
            tx.font_size_px = cell_font_px;
            tx.font_id = is_num ? uint16_t(ETCH_FONT_MONO) : base_font;
            if (is_num) tx.opentype_flags = ETCH_OT_TABULAR_NUMS;
            tx.color = cell_fg;
            tx.align_x = static_cast<EtchAlignX>(s->tree.table_cols[spec.col_offset + c].align_x);
            tx.wrap = false;
            tx.ellipsis = true;
            etch_text(inlay_ui_frame_text(s, inlay_ui_slice(s, cell_sl)), &tx);
        }

        const EtchTableRowResult rr = etch_table_row_result(id, disp_row);
        if (rr.pressed && etch_active(rr.id) && rr.double_clicked) cache->double_press = rr.id;
        if (!disabled && rr.clicked) clicked_orig_row = static_cast<int32_t>(orig_row);
        const bool down = track_cells && rr.pressed && etch_active(rr.id) && !cache->drag_owner;
        const bool drag = track_cells && cache->drag_owner && etch_dragging(cache->drag_owner,3.f);
        if (!disabled && (down || drag || (rr.clicked && has_event(spec.on_cell_action, spec.on_cell_handler)))) {
            // Match the previous rendered frame. Frozen cells paint above scrolling neighbours.
            const auto point = etch_pointer_pos();
            for (uint32_t pass = 0; pass < 2; ++pass) {
                bool matched = false;
                for (uint32_t c = 0; c < spec.col_count; ++c) {
                    if ((cols[c].pin != 0) != (pass == 0)) continue;
                    EtchElementGeometry geom{};
                    if (!etch_element_geometry(etch_id_index(rr.id, c), &geom)) continue;
                    const auto& box = geom.visible_bounds;
                    if (point.x < box.x || point.y < box.y || point.x >= box.x + box.w || point.y >= box.y + box.h) continue;
                    if (down) {
                        cache->drag_owner = rr.id;
                        cache->drag_started = false;
                        cache->drag_origin_row = cache->drag_row = orig_row;
                        cache->drag_origin_col = cache->drag_col = c;
                        matched = true; break;
                    }
                    if (drag && cache->drag_row == orig_row && cache->drag_col == c) { matched = true; break; }
                    const auto key = inlay_ui_slice(s, s->tree.table_cols[spec.col_offset + c].key);
                    auto jb = frame_json_begin(s->etch, frame_json_cap(key.length, 256u));
                    frame_json_lit(jb, "{\"row\":"); frame_json_u32(jb, orig_row);
                    frame_json_lit(jb, ",\"column\":"); frame_json_u32(jb, c);
                    frame_json_lit(jb, ",\"key\":"); frame_json_quoted(jb, key);
                    frame_json_lit(jb, ",\"shift\":"); frame_json_bool(jb, (etch_key_mods() & ETCH_MOD_SHIFT) != 0);
                    frame_json_lit(jb, ",\"additive\":"); frame_json_bool(jb, (etch_key_mods() & ETCH_MOD_PRIMARY) != 0);
                    frame_json_lit(jb, ",\"doubleClick\":"); frame_json_bool(jb, rr.double_clicked || (rr.clicked && cache->double_press==rr.id));
                    if (drag) {
                        frame_json_lit(jb, ",\"fromRow\":"); frame_json_u32(jb, cache->drag_origin_row);
                        frame_json_lit(jb, ",\"fromColumn\":"); frame_json_u32(jb, cache->drag_origin_col);
                        frame_json_lit(jb, ",\"first\":"); frame_json_bool(jb, !cache->drag_started);
                        cache->drag_started = true;
                        cache->drag_row = orig_row; cache->drag_col = c;
                        etch_request_focus(id);
                    }
                    frame_json_lit(jb, "}");
                    queue_slice_event(s, events, drag ? spec.on_drag_action : spec.on_cell_action,
                                      drag ? spec.on_drag_handler : spec.on_cell_handler, frame_json_finish(jb));
                    matched = true;
                    break;
                }
                if (matched) break;
            }
        }
        ++peek_disp;
    }
    if (!etch_active(cache->double_press)) cache->double_press = 0;

    etch_end_table();
    if (!disabled && cold) inlay_ui_dispatch_dnd_and_keys(s, cold, id, events);

    if (!disabled && request.sort_changed && !synced_controlled_sort && has_event(spec.on_sort_action, spec.on_sort_handler)) {
        const EtchStr key = (request.sort_column < spec.col_count)
            ? inlay_ui_slice(s, s->tree.table_cols[spec.col_offset + request.sort_column].key)
            : EtchStr{};
        auto jb = frame_json_begin(s->etch, frame_json_cap(key.length, 80u));
        frame_json_lit(jb, "{\"column\":");
        frame_json_u32(jb, request.sort_column);
        frame_json_lit(jb, ",\"key\":");
        frame_json_quoted(jb, key);
        frame_json_lit(jb, ",\"descending\":");
        frame_json_bool(jb, request.sort_descending);
        frame_json_lit(jb, "}");
        const EtchStr payload = frame_json_finish(jb);
        if (payload.length > 0u) {
            queue_slice_event(s, events, spec.on_sort_action, spec.on_sort_handler, payload);
        }
    }

    if (clicked_orig_row >= 0 && has_event(st.action, st.handler)) {
        auto jb = frame_json_begin(s->etch, 32u);
        frame_json_lit(jb, "{\"row\":");
        frame_json_i32(jb, clicked_orig_row);
        frame_json_lit(jb, "}");
        queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
    }
}

void draw_tree_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                      uint32_t id, const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const TreeSpec empty_tree = {};
    const TreeSpec& spec = (st.ext_idx != INLAY_UI_NONE && st.ext_idx < s->tree.tree_spec_count)
        ? s->tree.tree_specs[st.ext_idx]
        : empty_tree;
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
    const bool model_mode = spec.model_name.len > 0u;
    const bool disabled = (st.flags & NfDisabled) != 0u;

    if (model_mode) {
        const InlayModel* model = nullptr;
        const uint32_t ci = inlay_ui_content_index(s, INLAY_UI_VIRTUAL_LIST, inlay_ui_slice(s, spec.model_name));
        if (ci < s->content_count) model = static_cast<const InlayModel*>(s->content[ci].resource);

        const uint32_t total = model ? inlay_model_count(model) : 0u;
        const float row_h = spec.row_height_px > 0.f ? spec.row_height_px : 28.f;
        const float indent_px = spec.indent_px > 0.f ? spec.indent_px : 16.f;
        const float font_px = (st.flags & NfHasSize) && st.font_size > 0.f ? st.font_size : 13.f;
        const uint16_t font_id = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
        const EtchColor fg_col = resolve_ref(st.color, theme, theme.text_primary);
        const EtchColor hov_col = (cold && cold->hover_bg.set)
            ? inlay_ui_resolve_color(cold->hover_bg, theme, theme.surface_hover)
            : theme.surface_hover;
        const bool has_select_ev = has_event(st.action, st.handler);
        ModelSelectionEntry* sel = find_or_add_model_selection(s, id);

        const auto draw_row = [&](uint32_t i) {
            InlayModelRow mrow = {};
            const bool has_row = model && inlay_ui_model_read(model, i, &mrow);
            const bool is_selected = sel && sel->has_selection &&
                (has_row && mrow.row_id != 0u ? (sel->selected_row_id == mrow.row_id) : (!sel->selected_row_id && sel->selected_index == i));
            const uint32_t depth = has_row ? (mrow.depth > 32u ? 32u : mrow.depth) : 0u;
            const uint32_t row_id = model_row_id(*sel, has_row ? mrow.row_id : 0u, i, s->frame_counter);

            auto row = etch_box_desc_default();
            row.id = row_id;
            row.axis = ETCH_AXIS_ROW;
            row.width = etch_sizing_grow(0.f, 0.f);
            row.height = etch_sizing_fixed(row_h);
            row.padding = {8.f + float(depth) * indent_px, 8.f, 0.f, 0.f};
            row.gap = 6.f;
            row.align_y = ETCH_ALIGN_Y_CENTER;
            row.radius = etch_corners_all(theme.radius_small_px);
            row.background = is_selected ? theme.surface_selected : EtchColor{};
            if (!disabled) row.hover_background = is_selected ? theme.surface_selected : hov_col;
            else if (etch_focused(row_id)) etch_request_focus(0u);
            row.focusable = !disabled;
            etch_begin_box(&row);

            const EtchStr label_ft = (has_row && mrow.label.length > 0u) ? inlay_ui_frame_text(s, mrow.label) : EtchStr{};
            const EtchStr detail_ft = (has_row && mrow.detail.length > 0u) ? inlay_ui_frame_text(s, mrow.detail) : EtchStr{};
            const EtchStr badge_ft = (has_row && mrow.badge.length > 0u) ? inlay_ui_frame_text(s, mrow.badge) : EtchStr{};
            const uint32_t a11y_states = (disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u) |
                                         (is_selected ? uint32_t(ETCH_A11Y_STATE_SELECTED) : 0u) |
                                         (has_row && mrow.has_children && mrow.expanded ? uint32_t(ETCH_A11Y_STATE_EXPANDED) : 0u);
            etch_emit_a11y_node(row_id, ETCH_A11Y_TREE_ITEM, label_ft, detail_ft, a11y_states, disabled ? 0u : 3u, 0.f, {});

            auto chev = etch_box_desc_default();
            chev.width = etch_sizing_fixed(12.f);
            chev.height = etch_sizing_fixed(row_h);
            etch_begin_box(&chev);
            if (has_row && mrow.has_children) {
                const float cy = row_h * 0.5f;
                const EtchVec2 pts_col[3] = {{4.f, cy - 3.5f}, {8.f, cy}, {4.f, cy + 3.5f}};
                const EtchVec2 pts_exp[3] = {{2.5f, cy - 2.f}, {6.f, cy + 2.f}, {9.5f, cy - 2.f}};
                auto pl = etch_polyline_desc_default();
                pl.points = mrow.expanded ? pts_exp : pts_col;
                pl.point_count = 3u;
                pl.color = theme.text_muted;
                pl.thickness = 1.4f;
                etch_draw_polyline(&pl);
            }
            etch_end_box();

            if (label_ft.length > 0u) {
                auto td = etch_text_desc_default();
                td.font_size_px = font_px;
                td.font_id = font_id;
                td.color = fg_col;
                td.wrap = false;
                td.ellipsis = true;
                etch_text(label_ft, &td);
            }
            if (detail_ft.length > 0u) {
                auto sd = etch_text_desc_default();
                sd.font_size_px = std::fmax(10.f, font_px - 1.5f);
                sd.color = theme.text_muted;
                sd.wrap = false;
                sd.ellipsis = true;
                etch_text(detail_ft, &sd);
            }
            if (badge_ft.length > 0u) {
                auto b = etch_box_desc_default();
                b.padding = etch_padding_xy(6.f, 1.f);
                b.background = theme.surface_subtle;
                b.radius = etch_corners_all(theme.radius_small_px);
                etch_begin_box(&b);
                auto bt = etch_text_desc_default();
                bt.font_size_px = 10.5f;
                bt.color = theme.text_secondary;
                bt.wrap = false;
                etch_text(badge_ft, &bt);
                etch_end_box();
            }
            etch_end_box();

            if (disabled) return;
            if (etch_hovered(row_id)) etch_set_cursor(ETCH_CURSOR_HAND);
            if (is_activated(row_id)) {
                if (sel) {
                    sel->has_selection = true;
                    sel->selected_row_id = has_row ? mrow.row_id : 0u;
                    sel->selected_index = i;
                    etch_request_redraw(s->etch);
                }
                if (has_select_ev) {
                    const uint32_t cap = frame_json_cap(label_ft.length, 96u);
                    auto jb = frame_json_begin(s->etch, cap);
                    frame_json_lit(jb, "{\"index\":");
                    frame_json_u32(jb, i);
                    frame_json_lit(jb, ",\"rowId\":");
                    model_event_key(jb, has_row ? mrow.row_id : 0u);
                    frame_json_lit(jb, ",\"depth\":");
                    frame_json_u32(jb, depth);
                    frame_json_lit(jb, ",\"label\":");
                    frame_json_quoted(jb, label_ft);
                    frame_json_lit(jb, ",\"expanded\":");
                    frame_json_bool(jb, has_row && mrow.expanded);
                    frame_json_lit(jb, "}");
                    queue_slice_event(s, events, st.action, st.handler, frame_json_finish(jb), true);
                }
            }
        };

        // Fit small trees naturally. Larger models scroll even without an explicit height.
        const float gap = (st.flags & NfHasGap) ? std::fmax(0.f, st.gap) : 1.f;
        const float viewport = etch_element_bounds(inlay_ui_ext(s)->last_view_id).h;
        const float auto_height = viewport > 0.f ? viewport : 240.f;
        const uint32_t tree_state = disabled ? uint32_t(ETCH_A11Y_STATE_DISABLED) : 0u;
        if (has_explicit_h(s, st, cold) || double(total) * (row_h + gap) + 8.f - gap > auto_height) {
            auto vd = etch_virtual_list_desc_default();
            vd.id = id;
            vd.item_count = total;
            vd.item_height_px = row_h;
            vd.row_gap_px = gap;
            vd.width = inlay_ui_resolve_sizing(s, st, cold, false, etch_sizing_grow(0.f, 0.f));
            vd.height = inlay_ui_resolve_sizing(s, st, cold, true, etch_sizing_grow(std::fmin(240.f, auto_height), auto_height));
            if (st.flags & NfHasPadding) vd.padding = st.padding;
            else vd.padding = etch_padding_all(4.f);
            if (st.bg.set) vd.background = inlay_ui_resolve_color(st.bg, theme, theme.bg_surface);
            if (st.border_color.set) vd.border_color = inlay_ui_resolve_color(st.border_color, theme, theme.border_subtle);
            if (st.flags & NfHasBorderWidth) vd.border_width = std::fmax(0.f, st.border_width);
            if (st.flags & NfRadiusSet) vd.radius = inlay_ui_resolve_corners(st, cold, theme, theme.radius_panel_px);
            const EtchVirtualListSlice slice = etch_begin_virtual_list(&vd);
            etch_emit_a11y_node(id, ETCH_A11Y_TREE, {}, {}, tree_state, 0u, 0.f, {});
            if (reserve_row_ids(sel, slice.end_index - slice.first_index, s->frame_counter)) {
                for (uint32_t i = slice.first_index; i < slice.end_index; ++i) draw_row(i);
            }
            etch_end_virtual_list();
        } else {
            auto box = etch_box_desc_default();
            box.width = etch_sizing_grow(0.f, 0.f);
            box.height = etch_sizing_fit(0.f, 0.f);
            box.padding = etch_padding_all(4.f);
            box.gap = 1.f;
            inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
            box.axis = ETCH_AXIS_COL;
            etch_begin_box(&box);
            etch_emit_a11y_node(id, ETCH_A11Y_TREE, {}, {}, tree_state, 0u, 0.f, {});
            if (reserve_row_ids(sel, total, s->frame_counter)) {
                for (uint32_t i = 0u; i < total; ++i) draw_row(i);
            }
            etch_end_box();
        }
        return;
    }

    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0.f, 0.f);
    box.height = etch_sizing_fit(0.f, 0.f);
    box.padding = etch_padding_all(4.f);
    box.gap = 1.f;
    inlay_ui_populate_box_desc(s, st, theme, id, box, use_layer);
    box.axis = ETCH_AXIS_COL;

    const bool show_guide = (spec.show_indent_guide >= 0);
    const bool previous = s->hide_tree_guide;
    const bool parent_disabled = s->tree_disabled;
    const auto outer_tree = s->tree_traversal;
    s->tree_traversal = {};
    s->tree_disabled = parent_disabled || disabled;
    s->hide_tree_guide = !show_guide;

    etch_begin_box(&box);
    EtchA11yOverrideDesc ov = {};
    ov.element_id = id;
    ov.role = ETCH_A11Y_TREE;
    ov.has_role = true;
    etch_set_a11y_override(&ov);

    const bool prev_col = s->draw_parent_col;
    s->draw_parent_col = true;
    for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
        inlay_ui_draw_node(s, at, id, theme, events);
    }
    s->draw_parent_col = prev_col;
    etch_end_box();

    s->hide_tree_guide = previous;
    // Resolve once after traversal, so a key cannot be handled by the next
    // node again in the same frame. Closed descendants were never visited.
    const auto nav = s->tree_traversal;
    s->tree_traversal = outer_tree;
    if (nav.focused && !etch_key_mods()) {
        uint32_t target = 0u;
        if (etch_consume_key_pressed(SDLK_UP, true)) target = nav.before;
        else if (etch_consume_key_pressed(SDLK_DOWN, true)) target = nav.after;
        else if (etch_consume_key_pressed(SDLK_HOME, false)) target = nav.first;
        else if (etch_consume_key_pressed(SDLK_END, false)) target = nav.last;
        if (target && target != nav.focused) etch_request_focus(target);
    }
    s->tree_disabled = parent_disabled;
}

void draw_tree_item_widget(InlaySurface* s, const InlayUiNode& node, const NodeStyle& st,
                           uint32_t id, const EtchTheme& theme, WidgetEvents* events) {
    TreeItemSpec empty_item = {};
    empty_item.on_toggle_handler = INLAY_UI_NONE;
    const TreeItemSpec& spec = (st.ext_idx != INLAY_UI_NONE && st.ext_idx < s->tree.tree_item_spec_count)
        ? s->tree.tree_item_specs[st.ext_idx]
        : empty_item;
    const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

    const bool has_ctrl_open = spec.controlled_open || ((st.flags2 & Nf2HasOpen) != 0u);
    const bool ctrl_open = (st.flags2 & Nf2HasOpen) ? ((st.flags & NfOpen) != 0u) : spec.open;
    if (has_ctrl_open && etch_is_tree_open(id) != ctrl_open) {
        etch_set_tree_open(id, ctrl_open);
    }

    auto td = etch_tree_node_desc_default();
    td.id = id;
    td.label = inlay_ui_frame_text(s, node.text);
    td.icon_id = (st.flags2 & Nf2HasIcon) ? st.icon_id : uint16_t(ETCH_INVALID_ICON);
    td.default_open = has_ctrl_open ? ctrl_open : spec.default_open;
    td.selected = spec.selected;
    td.leaf = spec.leaf_explicit ? spec.leaf : (node.first_child == INLAY_UI_NONE);
    td.show_indent_guide = spec.guide_explicit ? spec.show_indent_guide : !s->hide_tree_guide;
    td.row_height_px = spec.row_height_px > 0.f ? spec.row_height_px : 28.f;
    if (spec.indent_px > 0.f) td.indent_px = spec.indent_px;
    if ((st.flags & NfHasSize) && st.font_size > 0.f) td.font_size_px = st.font_size;
    if (st.flags & NfHasFontId) td.font_id = st.font_id;
    if (st.color.set) td.text_color = inlay_ui_resolve_color(st.color, theme, theme.text_secondary);
    if (st.bg.set) td.selected_bg = inlay_ui_resolve_color(st.bg, theme, theme.surface_selected);
    if (cold && cold->hover_bg.set) td.hover_bg = inlay_ui_resolve_color(cold->hover_bg, theme, theme.surface_active);

    const bool disabled = s->tree_disabled || (st.flags & NfDisabled) != 0u;
    if (!disabled) {
        auto& nav = s->tree_traversal;
        if (!nav.first) nav.first = id;
        if (etch_focused(id)) { nav.focused = id; nav.before = nav.last; }
        else if (nav.focused && !nav.after) nav.after = id;
        nav.last = id;
    }
    const EtchTreeNodeResult tr = etch_begin_tree_node_ex(&td, disabled);
    if (!disabled && tr.hovered) etch_set_cursor(ETCH_CURSOR_HAND);

    if (tr.open) {
        const bool prev_col = s->draw_parent_col;
        s->draw_parent_col = true;
        for (uint32_t at = node.first_child; at != INLAY_UI_NONE; at = s->tree.nodes[at].next_sibling) {
            inlay_ui_draw_node(s, at, id, theme, events);
        }
        s->draw_parent_col = prev_col;
        etch_end_tree_node();
    }

    if (!disabled && (tr.clicked || is_activated(id)) && has_event(st.action, st.handler)) {
        auto jb = frame_json_begin(s->etch, frame_json_cap(node.text.length, 64u));
        frame_json_lit(jb, "{\"label\":");
        frame_json_quoted(jb, node.text);
        frame_json_lit(jb, ",\"open\":");
        frame_json_bool(jb, tr.open);
        frame_json_lit(jb, "}");
        const EtchStr payload = frame_json_finish(jb);
        if (payload.length > 0u) {
            queue_slice_event(s, events, st.action, st.handler, payload, true);
        }
    }

    if (!disabled && tr.toggled && has_event(spec.on_toggle_action, spec.on_toggle_handler)) {
        queue_slice_event(s, events, spec.on_toggle_action, spec.on_toggle_handler,
                          tr.open ? ETCH_STR_LIT("true") : ETCH_STR_LIT("false"));
    }
}

void free_data_widget_caches(InlaySurface* s) noexcept {
    for (uint32_t i = 0; i < s->model_selection_count; ++i) SDL_free(s->model_selections[i].rows);
    SDL_free(s->model_selections);
    s->model_selections = nullptr;
    s->model_selection_count = 0u;
    s->model_selection_cap = 0u;

    SDL_free(s->vlist_cache);
    s->vlist_cache = nullptr;
    s->vlist_cache_count = s->vlist_cache_cap = 0u;

    if (s->table_sort_cache) {
        for (uint32_t i = 0u; i < s->table_sort_cache_count; ++i) {
            SDL_free(s->table_sort_cache[i].row_order);
            s->table_sort_cache[i].row_order = nullptr;
        }
        SDL_free(s->table_sort_cache);
        s->table_sort_cache = nullptr;
    }
    s->table_sort_cache_count = 0u;
    s->table_sort_cache_cap = 0u;
}

} // namespace

void inlay_ui_prepare_vlist_cache(InlaySurface* s) noexcept {
    if (s->tree.vlist_spec_count == 0u) return;
    const uint32_t retained = s->desc.max_nodes < kVListCacheMinRetained
        ? s->desc.max_nodes : kVListCacheMinRetained;
    const uint32_t needed = s->tree.vlist_spec_count > retained ? s->tree.vlist_spec_count : retained;
    // Reserve before drawing so nested lists cannot invalidate an outer list's cache entry.
    inlay_grow_pod(s->vlist_cache, s->vlist_cache_cap, needed, kVListCacheMinRetained, s->desc.max_nodes);
}

bool inlay_ui_is_ext_widget(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_DOC:
        case INLAY_UI_TERMINAL:
        case INLAY_UI_VIRTUAL_LIST:
        case INLAY_UI_TABLE:
        case INLAY_UI_TREE:
        case INLAY_UI_TREE_ITEM:
        case INLAY_UI_MENU:
        case INLAY_UI_CONTEXT_MENU:
        case INLAY_UI_AVATAR:
        case INLAY_UI_TOAST:
        case INLAY_UI_ACCORDION:
        case INLAY_UI_SKELETON:
        case INLAY_UI_PORTAL:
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
        case INLAY_UI_CANVAS:
        case INLAY_UI_CANVAS_LINE:
        case INLAY_UI_CANVAS_POLYLINE:
        case INLAY_UI_CANVAS_AREA:
        case INLAY_UI_CANVAS_BEZIER:
        case INLAY_UI_CANVAS_PATH:
        case INLAY_UI_CANVAS_POLYGON:
        case INLAY_UI_CANVAS_RING:
        case INLAY_UI_CANVAS_RECT:
        case INLAY_UI_CANVAS_CIRCLE:
        case INLAY_UI_CANVAS_TEXT:
        case INLAY_UI_CANVAS_ICON:
        case INLAY_UI_SORTABLE:
        case INLAY_UI_SORTABLE_ITEM:
        case INLAY_UI_SWIPEABLE:
        case INLAY_UI_VIDEO:
            return true;
        default:
            return false;
    }
}

void inlay_ui_free_widget_caches(InlaySurface* s) noexcept {
    if (!s) return;
    SDL_free(s->picker_states);
    s->picker_states = nullptr;
    s->picker_state_count = s->picker_state_cap = 0u;
    free_data_widget_caches(s);
    inlay_ui_free_overlay_widget_caches(s);
    inlay_ui_free_content_widget_caches(s);
    inlay_ui_free_canvas_widget_caches(s);

    if (s->editor_scroll_states) {
        for (uint32_t i = 0u; i < s->editor_scroll_state_count; ++i) {
            SDL_free(s->editor_scroll_states[i].applied_folds);
            s->editor_scroll_states[i].applied_folds = nullptr;
        }
        SDL_free(s->editor_scroll_states);
        s->editor_scroll_states = nullptr;
    }
    s->editor_scroll_state_count = 0u;
    s->editor_scroll_state_cap = 0u;
    SDL_free(s->drag_hover_states);
    s->drag_hover_states = nullptr;
    s->drag_hover_state_count = 0u;
    s->drag_hover_state_cap = 0u;
}

bool inlay_ui_parse_ext_widget(InlaySurface* s, JSValueConst props,
                               InlayUiKind kind, InlayUiNode& node, NodeStyle& st,
                               uint32_t path_id) {
    const bool has_props = JS_IsObject(props) && !JS_IsNull(props);
    switch (kind) {
        case INLAY_UI_DOC:
            if (!inlay_ui_parse_doc_widget(s, props, has_props, node, st)) return false;
            s->tree.doc_specs[st.ext_idx].path_id = path_id;
            s->tree.doc_specs[st.ext_idx].cache_index = INLAY_UI_NONE;
            return true;
        case INLAY_UI_TERMINAL:     return inlay_ui_parse_terminal_widget(s, props, has_props, node, st);
        case INLAY_UI_VIRTUAL_LIST: return parse_virtual_list_widget(s, props, has_props, st, path_id);
        case INLAY_UI_TABLE:        return parse_table_widget(s, props, has_props, st);
        case INLAY_UI_TREE:         return parse_tree_widget(s, props, has_props, st);
        case INLAY_UI_TREE_ITEM:    return parse_tree_item_widget(s, props, has_props, node, st);
        case INLAY_UI_MENU:
        case INLAY_UI_CONTEXT_MENU: return inlay_ui_parse_menu_widget(s, props, has_props, st);
        case INLAY_UI_AVATAR:       return inlay_ui_parse_avatar_widget(s, props, has_props, node, st);
        case INLAY_UI_TOAST:        return inlay_ui_parse_toast_widget(s, props, has_props, st);
        case INLAY_UI_ACCORDION:    return inlay_ui_parse_accordion_widget(s, props, has_props, node, st);
        case INLAY_UI_SKELETON:     return inlay_ui_parse_skeleton_widget(s, props, has_props, st);
        case INLAY_UI_PORTAL:       return inlay_ui_parse_portal_widget(s, props, has_props, node, st);
        case INLAY_UI_DOCK_SPACE:   return inlay_ui_parse_dock_space_widget(s, props, has_props, st);
        case INLAY_UI_DOCK_PANE:    return inlay_ui_parse_dock_pane_widget(s, props, has_props, node, st);
        case INLAY_UI_SHEET:        return inlay_ui_parse_sheet_widget(s, props, has_props, st);
        case INLAY_UI_HOVER_CARD:   return inlay_ui_parse_hover_card_widget(s, props, has_props, st);
#define INLAY_CHOICE(name, wire, kind, handler) \
        case INLAY_UI_##kind: return inlay_ui_parse_##handler##_widget(s, props, has_props, st);
        INLAY_CHOICE_COMPONENTS(INLAY_CHOICE)
#undef INLAY_CHOICE
        case INLAY_UI_CALENDAR:
        case INLAY_UI_DATE_PICKER:
        case INLAY_UI_TIME_FIELD:   return inlay_ui_parse_picker(s, props, kind, st);
        case INLAY_UI_VIEW_ZONE:    return inlay_ui_parse_view_zone_widget(s, props, has_props, st);
        case INLAY_UI_DIFF_VIEW:    return inlay_ui_parse_diff_view_widget(s, props, has_props, st);
        case INLAY_UI_CANVAS:       return inlay_ui_parse_canvas_widget(s, props, has_props, st);
        case INLAY_UI_CANVAS_LINE:
        case INLAY_UI_CANVAS_POLYLINE:
        case INLAY_UI_CANVAS_AREA:
        case INLAY_UI_CANVAS_BEZIER:
        case INLAY_UI_CANVAS_PATH:
        case INLAY_UI_CANVAS_POLYGON:
        case INLAY_UI_CANVAS_RING:
        case INLAY_UI_CANVAS_RECT:
        case INLAY_UI_CANVAS_CIRCLE:
        case INLAY_UI_CANVAS_TEXT:
        case INLAY_UI_CANVAS_ICON:  return inlay_ui_parse_canvas_child_widget(s, kind, props, has_props, st);
        case INLAY_UI_SORTABLE:
        case INLAY_UI_SORTABLE_ITEM: return inlay_ui_parse_sortable(s, kind, props, has_props, st);
        case INLAY_UI_SWIPEABLE:    return inlay_ui_parse_swipeable_widget(s, props, has_props, st);
        case INLAY_UI_VIDEO:        return inlay_ui_parse_video(s, props, st);
        default:                    return true;
    }
}

void inlay_ui_draw_ext_widget(InlaySurface* s, uint32_t index, uint32_t id, uint32_t parent_id,
                              const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    const InlayUiNode& node = s->tree.nodes[index];
    const NodeStyle& st = s->tree.styles[index];
    switch (node.kind) {
        case INLAY_UI_DOC:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_doc_widget(s, node, st, id, parent_id, theme, use_layer, events);
            break;
        case INLAY_UI_TERMINAL:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_terminal_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_VIRTUAL_LIST:
            inlay_ui_stamp_drawn(s, index, id);
            draw_virtual_list_widget(s, node, st, id, theme, events);
            break;
        case INLAY_UI_TABLE:
            inlay_ui_stamp_drawn(s, index, id);
            draw_table_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_TREE:
            inlay_ui_stamp_drawn(s, index, id);
            draw_tree_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_TREE_ITEM:
            inlay_ui_stamp_drawn(s, index, id);
            draw_tree_item_widget(s, node, st, id, theme, events);
            break;
        case INLAY_UI_MENU:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_menu_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_CONTEXT_MENU:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_context_menu_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_AVATAR:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_avatar_widget(s, index, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_TOAST:
            inlay_ui_draw_toast_widget(s, index, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_ACCORDION:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_accordion_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_SKELETON:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_skeleton_widget(s, st, id, theme, use_layer);
            break;
        case INLAY_UI_PORTAL:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_portal_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_DOCK_SPACE:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_dock_space_widget(s, node, st, id, theme, events);
            break;
        case INLAY_UI_DOCK_PANE:
            break;
        case INLAY_UI_SHEET:
            inlay_ui_draw_sheet_widget(s, index, node, st, id, theme, events);
            break;
        case INLAY_UI_HOVER_CARD:
            inlay_ui_stamp_drawn(s, index, etch_id_index(id, 0x4C01u));
            inlay_ui_draw_hover_card_widget(s, node, st, id, theme, events);
            break;
#define INLAY_CHOICE(name, wire, kind, handler) \
        case INLAY_UI_##kind: \
            inlay_ui_stamp_drawn(s, index, id); \
            inlay_ui_draw_##handler##_widget(s, st, id, theme, use_layer, events); \
            break;
        INLAY_CHOICE_COMPONENTS(INLAY_CHOICE)
#undef INLAY_CHOICE
        case INLAY_UI_CALENDAR:
        case INLAY_UI_DATE_PICKER:
        case INLAY_UI_TIME_FIELD:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_picker(s, index, id, theme, use_layer, events);
            break;
        case INLAY_UI_VIEW_ZONE:
            break;
        case INLAY_UI_DIFF_VIEW:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_diff_view_widget(s, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_CANVAS:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_canvas_widget(s, node, st, id, theme, use_layer, events);
            break;
        case INLAY_UI_CANVAS_LINE:
        case INLAY_UI_CANVAS_POLYLINE:
        case INLAY_UI_CANVAS_AREA:
        case INLAY_UI_CANVAS_BEZIER:
        case INLAY_UI_CANVAS_PATH:
        case INLAY_UI_CANVAS_POLYGON:
        case INLAY_UI_CANVAS_RING:
        case INLAY_UI_CANVAS_RECT:
        case INLAY_UI_CANVAS_CIRCLE:
        case INLAY_UI_CANVAS_TEXT:
        case INLAY_UI_CANVAS_ICON:
            break;
        case INLAY_UI_SORTABLE:
        case INLAY_UI_SORTABLE_ITEM:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_sortable(s, index, id, theme, use_layer, events);
            break;
        case INLAY_UI_VIDEO:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_video(s, index, id, theme, events);
            break;
        case INLAY_UI_SWIPEABLE:
            inlay_ui_stamp_drawn(s, index, id);
            inlay_ui_draw_swipeable_widget(s, node, st, id, theme, use_layer, events);
            break;
        default:
            break;
    }
}

#endif // INLAY_ENABLE_SCRIPT
