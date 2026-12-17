#include "inlay_ui_widgets_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
namespace {
SortableSpec& spec_for(InlaySurface* s, uint32_t node) {
    return s->tree.sortable_specs[s->tree.styles[node].ext_idx];
}

bool contains(EtchRect r, EtchVec2 p) {
    return r.w > 0.f && r.h > 0.f && p.x >= r.x && p.y >= r.y && p.x < r.x + r.w && p.y < r.y + r.h;
}

bool contains_node(const InlayUiNode* nodes, uint32_t root, uint32_t needle) {
    if (root == needle) return true;
    for (auto i = nodes[root].first_child; i != INLAY_UI_NONE; i = nodes[i].next_sibling) {
        if (contains_node(nodes, i, needle)) return true;
    }
    return false;
}

bool permits_transfer(InlaySurface* s, uint32_t source, uint32_t dst) {
    if (source == dst) return true;
    const auto a = inlay_ui_slice(s, spec_for(s, source).group);
    const auto b = inlay_ui_slice(s, spec_for(s, dst).group);
    return a.length && a.length == b.length && !std::memcmp(a.chars, b.chars, a.length);
}

// Slot rectangles are frozen at pick-up. Measuring animated neighbours would cause
// the insertion point to oscillate every time two cards exchange places.
uint32_t insertion_at(InlaySurface* s, uint32_t dst, uint32_t moving, EtchVec2 p) {
    const auto axis = spec_for(s, dst).axis;
    const auto& drag = s->sort_drag;
    uint32_t n = 0, target = dst == drag.source ? drag.from : 0u;
    for (auto i = s->tree.nodes[dst].first_child; i != INLAY_UI_NONE; i = s->tree.nodes[i].next_sibling) {
        if (s->tree.nodes[i].kind != INLAY_UI_SORTABLE_ITEM) continue;
        const uint32_t rank = n++;
        if (i == moving || hidden_child(s, i)) continue;
        const auto b = spec_for(s, i).frozen;
        const bool before = axis == SortAxis::Y ? p.y < b.y + b.h * .5f :
            axis == SortAxis::X ? p.x < b.x + b.w * .5f :
            (p.y < b.y || (p.y < b.y + b.h && p.x < b.x + b.w * .5f));
        if (before) {
            if (dst != drag.source || rank < drag.from) return rank;
            break;
        }
        if (dst != drag.source) target = rank + 1;
        else if (rank > drag.from) target = rank;
    }
    return target;
}

// Grid arrow navigation follows the nearest cell on the same row/column,
// including ragged final rows, rather than silently degenerating to list order.
uint32_t keyboard_target(InlaySurface* s, uint32_t list, uint32_t item, uint32_t from, int dx, int dy) {
    const auto& lane = spec_for(s, list);
    const auto bounds = etch_element_bounds(spec_for(s, item).element);
    const float cx = bounds.x + bounds.w * .5f, cy = bounds.y + bounds.h * .5f;
    uint32_t best = from, rank = 0;
    float best_distance = INFINITY;
    for (auto at=s->tree.nodes[list].first_child; at!=INLAY_UI_NONE; at=s->tree.nodes[at].next_sibling) {
        if (s->tree.nodes[at].kind != INLAY_UI_SORTABLE_ITEM) continue;
        const uint32_t n = rank++;
        if (at == item || hidden_child(s, at) || (s->tree.styles[at].flags & NfDisabled)) continue;
        if (lane.axis != SortAxis::Grid) {
            if ((dx+dy < 0 && n < from) || (dx+dy > 0 && n > from)) {
                if (dx+dy > 0) return n;
                best=n;
            }
            continue;
        }
        const auto b = etch_element_bounds(spec_for(s, at).element);
        const float across = dx ? std::fabs(cy - (b.y+b.h*.5f)) : std::fabs(cx - (b.x+b.w*.5f));
        const float band = dx ? (bounds.h + b.h)*.5f : (bounds.w + b.w)*.5f;
        const float along = dx ? dx*(b.x+b.w*.5f-cx) : dy*(b.y+b.h*.5f-cy);
        if (along <= 0.f || across >= band) continue;
        const float distance = along*along + across*across;
        if (distance < best_distance) { best=n; best_distance=distance; }
    }
    return best;
}

// Controlled TSX state owns the committed order. Only the preview is native.
void request_reorder(InlaySurface* s, uint32_t item, uint32_t src, uint32_t dst,
                     uint32_t from, uint32_t to, WidgetEvents* events) {
    if (src == dst && from == to) return;
    const auto& src_spec = spec_for(s, src);
    if (!has_event(src_spec.action, src_spec.handler)) return;
    const auto a = inlay_ui_slice(s, src_spec.name);
    const auto b = inlay_ui_slice(s, spec_for(s, dst).name);
    const auto key = inlay_ui_slice(s, spec_for(s, item).name);
    auto j = frame_json_begin(s->etch, frame_json_cap(a.length + b.length + key.length, 120));
    frame_json_lit(j, "{\"from\":"); frame_json_u32(j, from);
    frame_json_lit(j, ",\"to\":"); frame_json_u32(j, to);
    frame_json_lit(j, ",\"fromList\":"); frame_json_quoted(j, a);
    frame_json_lit(j, ",\"toList\":"); frame_json_quoted(j, b);
    frame_json_lit(j, ",\"item\":"); frame_json_quoted(j, key); frame_json_lit(j, "}");
    queue_slice_event(s, events, src_spec.action, src_spec.handler, frame_json_finish(j));
}

// An unrelated model update can rebuild the TSX pools while the pointer is held.
bool rebind_capture(InlaySurface* s, const SortableDrag& d) {
    const auto& t = s->tree;
    if (t.sortable_spec_count != d.frozen_count || d.item >= t.node_count || d.source >= t.node_count ||
        t.nodes[d.item].kind != INLAY_UI_SORTABLE_ITEM || t.nodes[d.source].kind != INLAY_UI_SORTABLE ||
        hidden_child(s, d.item) || hidden_child(s, d.source) ||
        ((t.styles[d.item].flags | t.styles[d.source].flags) & NfDisabled)) return false;
    const auto& source = spec_for(s, d.source);
    if (!has_event(source.action, source.handler)) return false;

    uint32_t rank = 0, child = t.nodes[d.source].first_child;
    while (child != INLAY_UI_NONE && child != d.item) {
        if (t.nodes[child].kind == INLAY_UI_SORTABLE_ITEM) ++rank;
        child = t.nodes[child].next_sibling;
    }
    if (child != d.item || rank != d.from) return false;

    // Validate every observed slot before restoring any geometry to the new pools.
    for (uint32_t i = 0; i < t.sortable_spec_count; ++i) {
        const auto& slot = s->sort_slots[i];
        if (!slot.present) continue;
        if (slot.index >= t.node_count) return false;
        const auto& node = t.nodes[slot.index];
        const auto& sp = t.sortable_specs[i];
        if (node.id != slot.local || t.styles[slot.index].ext_idx != i ||
            node.kind != (slot.container ? INLAY_UI_SORTABLE : INLAY_UI_SORTABLE_ITEM) ||
            sp.axis != slot.axis || node.first_child != slot.first || node.next_sibling != slot.next) return false;
    }
    for (uint32_t i = 0; i < t.sortable_spec_count; ++i) {
        const auto& slot = s->sort_slots[i];
        if (!slot.present) continue;
        auto& sp = t.sortable_specs[i];
        sp.element = slot.element; sp.node = slot.index; sp.frozen = slot.frozen;
    }
    return true;
}

void advance_gesture(InlaySurface* s, WidgetEvents* events) {
    auto& d = s->sort_drag;
    if (d.updated == s->frame_counter) return;
    d.updated = s->frame_counter;
    // Query platform accessibility preferences once per view frame, not once per card.
    s->sort_reduced_motion = etch_system_preferences(s->etch).reduced_motion;
    // The release frame retains its preview until the controlled callback has run.
    if (!d.armed) { d.moving = false; return; }
    if (d.revision != s->tree_revision && rebind_capture(s, d)) d.revision = s->tree_revision;
    const auto pointer = etch_pointer_state(s->etch);
    if (d.revision != s->tree_revision || pointer.active_touches > 1u || etch_pointer_gesture_phase(s->etch) == ETCH_GESTURE_CANCEL ||
        etch_consume_key_pressed(SDLK_ESCAPE, false)) {
        if (etch_active(d.captured)) etch_set_active(0u);
        d.armed = d.moving = false;
        return;
    }
    const auto pos = etch_pointer_pos();
    const auto dx = pos.x - d.origin.x, dy = pos.y - d.origin.y;
    // The native recognizer clears the ordinary pressed ID on both scroll takeover
    // and long-press. Only a real native long-press grants ownership to the card.
    const bool touch_down = pointer.kind == ETCH_POINTER_TOUCH && pointer.active_touches == 1u;
    if (touch_down && etch_long_press_triggered(d.captured)) d.touch_owned = true;
    const bool held = etch_active(d.captured) || etch_pressed(d.captured) || (d.touch_owned && touch_down);
    if (touch_down && !held) { d.armed = d.moving = false; return; }
    if (!d.moving && held && dx*dx + dy*dy >= 36.f) d.moving = true;
    if (d.moving) {
        const auto& picked = spec_for(s, d.item);
        d.visual = {picked.frozen.x+dx, picked.frozen.y+dy};
        d.target = INLAY_UI_NONE;
        for (uint32_t i = 0; i < s->tree.sortable_spec_count; ++i) {
            const auto& sp = s->tree.sortable_specs[i];
            if (!sp.container || !s->sort_slots[i].present || !contains(sp.frozen, pos) ||
                hidden_child(s, sp.node) || (s->tree.styles[sp.node].flags & NfDisabled) ||
                !permits_transfer(s, d.source, sp.node) || contains_node(s->tree.nodes, d.item, sp.node)) continue;
            // Prefer the innermost compatible lane where two nested lists overlap.
            if (d.target != INLAY_UI_NONE && !contains_node(s->tree.nodes, d.target, sp.node)) continue;
            d.target = sp.node;
            d.to = insertion_at(s, sp.node, d.item, pos);
        }
    }
    if (held) { if (d.moving) etch_request_redraw(s->etch); return; }
    if (d.moving) {
        const bool valid = d.target != INLAY_UI_NONE;
        const uint32_t owner = valid ? d.target : d.source;
        const auto& item = spec_for(s, d.item);
        const auto slot = etch_element_bounds(etch_id_index(item.element, 0x534c4f54u));
        s->sort_handoff = {s->frame_counter, s->tree.nodes[d.item].id,
                           spec_for(s,d.source).element, spec_for(s,owner).element, d.from, valid ? d.to : d.from,
                           item.frozen, valid && slot.w > 0.f ? slot : item.frozen, d.visual, etch_pointer_velocity()};
        if (valid) request_reorder(s, d.item, d.source, owner, d.from, d.to, events);
        etch_request_redraw(s->etch);
    }
    d.armed = false;
}

// Resolve the actually committed TSX position (including a declined drop), then
// start FLIP from the last painted overlay exactly once, never against the old tree.
void handoff_if_committed(InlaySurface* s, uint32_t lane, uint32_t child, uint32_t ordinal) {
    const auto& h = s->sort_handoff;
    if (child != h.item || s->sort_reduced_motion) return;
    const EtchRect* to = nullptr;
    if (lane == h.target && ordinal == h.to) to = &h.slot;
    else if (lane == h.source && ordinal == h.from) to = &h.origin;
    if (to) etch_layout_handoff_offset(etch_id_index(lane,child),{h.visual.x-to->x,h.visual.y-to->y},h.velocity);
}
} // namespace

bool inlay_ui_parse_sortable(InlaySurface* s, InlayUiKind kind, JSValueConst props, bool has_props, NodeStyle& st) {
    auto& t = s->tree;
    const auto ix = inlay_ui_alloc_pool(s, t.sortable_specs, t.sortable_spec_count, t.sortable_spec_cap, 1, s->desc.max_nodes);
    if (ix == INLAY_UI_NONE) return false;
    st.ext_idx = ix;
    auto& sp = t.sortable_specs[ix];
    sp = {};
    sp.handler = INLAY_UI_NONE;
    sp.container = kind == INLAY_UI_SORTABLE;
    if (has_props) {
        if (inlay_ui_bool_prop(s, props, "disabled")) st.flags |= NfDisabled;
        sp.name = inlay_ui_string_slice_prop(s, props, sp.container ? "listId" : "itemId");
        if (sp.container) {
            sp.group = inlay_ui_string_slice_prop(s, props, "group");
            peek_str_prop(s, props, "axis", [&](const char* axis, size_t len) {
                if (inlay_ui_str_eq(axis, len, "x")) sp.axis = SortAxis::X;
                else if (inlay_ui_str_eq(axis, len, "grid")) sp.axis = SortAxis::Grid;
                return true;
            });
            inlay_ui_parse_event_prop(s, props, "onReorder", &sp.action, &sp.handler);
        }
    }
    return !JS_HasException(s->js);
}

void inlay_ui_draw_sortable(InlaySurface* s, uint32_t index, uint32_t id,
                            const EtchTheme& theme, bool use_layer, WidgetEvents* events) {
    advance_gesture(s, events);
    auto& node = s->tree.nodes[index];
    auto& sp = spec_for(s, index);
    sp.node = index; sp.element = id;
    const uint32_t spec_idx = s->tree.styles[index].ext_idx;
    const uint32_t previous_cap = s->sort_slot_cap;
    if (!inlay_grow_pod(s->sort_slots,s->sort_slot_cap,s->tree.sortable_spec_count,16u,s->desc.max_nodes)) return;
    if (s->sort_slot_cap != previous_cap)
        std::memset(s->sort_slots + previous_cap,0,sizeof(SortableSlot)*(s->sort_slot_cap-previous_cap));
    auto& slot = s->sort_slots[spec_idx];
    slot.index=index; slot.local=node.id; slot.element=id; slot.drawn=s->frame_counter;
    slot.first=node.first_child; slot.next=node.next_sibling;
    auto& d = s->sort_drag;
    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0.f, 0.f); box.height = etch_sizing_fit(0.f, 0.f);
    inlay_ui_populate_box_desc(s, s->tree.styles[index], theme, id, box, use_layer);
    if (sp.container) {
        box.axis = sp.axis == SortAxis::Y ? ETCH_AXIS_COL : ETCH_AXIS_ROW;
        box.wrap = sp.axis == SortAxis::Grid;
        // Animate flow siblings, never spring-filter a finger-owned fixed layer.
        box.animate_children = !d.moving && !s->sort_reduced_motion;
        if (!d.armed && has_event(sp.action, sp.handler) && !(s->tree.styles[index].flags & NfDisabled) &&
            (etch_active_id() || (etch_key_mods() & ETCH_MOD_ALT))) {
            uint32_t ordinal = 0;
            for (auto i = node.first_child; i != INLAY_UI_NONE; i = s->tree.nodes[i].next_sibling) {
                if (s->tree.nodes[i].kind != INLAY_UI_SORTABLE_ITEM) continue;
                if (hidden_child(s, i) || (s->tree.styles[i].flags & NfDisabled)) { ++ordinal; continue; }
                const uint32_t eid = etch_id_index(id, s->tree.nodes[i].id);
                if (etch_focused(eid) && (etch_key_mods() & ETCH_MOD_ALT) != 0u) {
                    const bool left = sp.axis != SortAxis::Y && etch_consume_key_pressed(SDLK_LEFT, true);
                    const bool right = sp.axis != SortAxis::Y && etch_consume_key_pressed(SDLK_RIGHT, true);
                    const bool up = sp.axis != SortAxis::X && etch_consume_key_pressed(SDLK_UP, true);
                    const bool down = sp.axis != SortAxis::X && etch_consume_key_pressed(SDLK_DOWN, true);
                    if (left || right || up || down) {
                        const uint32_t to = keyboard_target(s,index,i,ordinal,int(right)-int(left),int(down)-int(up));
                        request_reorder(s, i, index, index, ordinal, to, events);
                        break;
                    }
                }
                const uint32_t active = etch_active_id();
                if (active && (etch_pressed(eid) || subtree_pressed(s, s->tree.nodes[i].first_child, eid))) {
                    d = {};
                    d.updated = s->frame_counter; d.revision = s->tree_revision; d.armed = true;
                    d.frozen_count = s->tree.sortable_spec_count;
                    d.item = i; d.source = d.target = index; d.from = d.to = ordinal;
                    d.captured = active; d.origin = etch_pointer_pos();
                    for (uint32_t j = 0u; j < s->tree.sortable_spec_count; ++j) {
                        auto& candidate = s->tree.sortable_specs[j];
                        auto& old = s->sort_slots[j];
                        EtchElementGeometry geom{};
                        old.present = old.element && old.drawn + 1u >= s->frame_counter &&
                                      old.index < s->tree.node_count && old.local == s->tree.nodes[old.index].id &&
                                      s->tree.styles[old.index].ext_idx == j && etch_element_geometry(old.element,&geom);
                        old.frozen = old.present ? geom.visible_bounds : EtchRect{};
                        old.axis = candidate.axis; old.container = candidate.container;
                        candidate.frozen = old.frozen;
                        if (old.present) { candidate.node = old.index; candidate.element = old.element; }
                    }
                    break;
                }
                ++ordinal;
            }
        }
    } else {
        box.focusable = !(s->tree.styles[index].flags & NfDisabled);
        if (d.moving && d.item != index && !s->sort_reduced_motion) box.animate_layout = true;
        if (d.moving && d.item == index) {
            box.position_mode = ETCH_POSITION_FIXED;
            box.insets = etch_insets_trbl(d.visual.y, 0.f, 0.f, d.visual.x, ETCH_INSET_LEFT | ETCH_INSET_TOP);
            box.width = etch_sizing_fixed(sp.frozen.w); box.height = etch_sizing_fixed(sp.frozen.h);
            box.z_index = 32; box.elevation = ETCH_ELEVATION_MD;
            etch_set_cursor(ETCH_CURSOR_MOVE);
        }
    }
    etch_begin_box(&box);
    EtchA11yOverrideDesc a11y{};
    a11y.element_id = id; a11y.has_role = true;
    a11y.role = sp.container ? ETCH_A11Y_LIST : ETCH_A11Y_LIST_ITEM;
    a11y.label = inlay_ui_slice(s, sp.name); a11y.has_label = a11y.label.length != 0u;
    etch_set_a11y_override(&a11y);
    const bool was_col = s->draw_parent_col;
    s->draw_parent_col = box.axis == ETCH_AXIS_COL;
    uint32_t ordinal = 0;
    const bool preview = sp.container && d.moving;
    const bool settling = sp.container && s->sort_handoff.release_frame && s->sort_handoff.release_frame+1u == s->frame_counter;
    const bool target = preview && (d.target == index || (d.target == INLAY_UI_NONE && d.source == index));
    const uint32_t slot_index = d.target == INLAY_UI_NONE ? d.from : d.to;
    const auto placeholder = [&]() {
        const auto& picked = spec_for(s, d.item);
        auto slot = etch_box_desc_default(); slot.id = etch_id_index(picked.element, 0x534c4f54u);
        slot.width = etch_sizing_fixed(picked.frozen.w); slot.height = etch_sizing_fixed(picked.frozen.h);
        slot.pointer_passthrough = true; etch_begin_box(&slot); etch_end_box();
    };
    bool inserted = false;
    for (auto i = node.first_child; i != INLAY_UI_NONE; i = s->tree.nodes[i].next_sibling) {
        if (preview && i == d.item) continue;
        const auto& child = s->tree.nodes[i];
        if (sp.container && child.kind == INLAY_UI_SORTABLE_ITEM) {
            if (target && ordinal == slot_index) { placeholder(); inserted = true; }
            if (settling) handoff_if_committed(s,id,child.id,ordinal);
            ++ordinal;
        }
        inlay_ui_draw_node(s, i, id, theme, events);
    }
    if (target && !inserted) placeholder();
    if (preview && index == d.source) inlay_ui_draw_node(s, d.item, id, theme, events);
    s->draw_parent_col = was_col;
    etch_end_box();

}
#endif
