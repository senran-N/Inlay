#include "inlay_ui_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include "inlay_ui_builtins.h"
#include <SDL3/SDL_keycode.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }

inline bool rect_contains(EtchRect r, EtchVec2 p) noexcept {
    return r.w > 0.f && r.h > 0.f && p.x >= r.x && p.x <= (r.x + r.w) &&
           p.y >= r.y && p.y <= (r.y + r.h);
}

inline float clampf(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

const char* node_tag_name(InlayUiKind kind, const NodeStyle& st) noexcept {
    switch (kind) {
        case INLAY_UI_BOX:          return (st.flags & NfColumn) ? "Col" : "Row";
        case INLAY_UI_TEXT:         return "Text";
        case INLAY_UI_BUTTON:       return "Button";
        case INLAY_UI_INPUT:        return "Input";
        case INLAY_UI_TOGGLE:       return "Toggle";
        case INLAY_UI_SCROLL:       return "Scroll";
        case INLAY_UI_PROGRESS:     return "Progress";
        case INLAY_UI_SLIDER:       return "Slider";
        case INLAY_UI_BADGE:        return "Badge";
        case INLAY_UI_DIVIDER:      return "Divider";
        case INLAY_UI_IMAGE:        return "Image";
        case INLAY_UI_VIDEO:        return "Video";
        case INLAY_UI_CARD:         return "Card";
        case INLAY_UI_SPACER:       return "Spacer";
        case INLAY_UI_CHECKBOX:     return "Checkbox";
        case INLAY_UI_TABS:         return "Tabs";
        case INLAY_UI_COMBOBOX:     return "Combobox";
        case INLAY_UI_MODAL:        return "Modal";
        case INLAY_UI_POPOVER:      return "Popover";
        case INLAY_UI_TOOLTIP:      return "Tooltip";
        case INLAY_UI_SPLIT:        return "Split";
        case INLAY_UI_MATH:         return "Math";
        case INLAY_UI_DIAGRAM:      return "Diagram";
        case INLAY_UI_SLOT:         return "Slot";
        case INLAY_UI_DOC:          return "Doc";
        case INLAY_UI_TERMINAL:     return "Terminal";
        case INLAY_UI_VIRTUAL_LIST: return "VirtualList";
        case INLAY_UI_TABLE:        return "Table";
        case INLAY_UI_TREE:         return "Tree";
        case INLAY_UI_TREE_ITEM:    return "TreeItem";
        case INLAY_UI_MENU:         return "Menu";
        case INLAY_UI_CONTEXT_MENU: return "ContextMenu";
        case INLAY_UI_AVATAR:       return "Avatar";
        case INLAY_UI_TOAST:        return "Toast";
        case INLAY_UI_ACCORDION:    return "Accordion";
        case INLAY_UI_SKELETON:     return "Skeleton";
        case INLAY_UI_CODE_EDITOR:  return "CodeEditor";
        case INLAY_UI_FORM:         return "Form";
        case INLAY_UI_PORTAL:       return "Portal";
        case INLAY_UI_DOCK_SPACE:   return "DockSpace";
        case INLAY_UI_DOCK_PANE:    return "DockPane";
        case INLAY_UI_SHEET:        return "Sheet";
        case INLAY_UI_HOVER_CARD:   return "HoverCard";
#define INLAY_CHOICE(name, wire, kind, handler) case INLAY_UI_##kind: return #name;
        INLAY_CHOICE_COMPONENTS(INLAY_CHOICE)
#undef INLAY_CHOICE
        case INLAY_UI_CALENDAR:        return "Calendar";
        case INLAY_UI_DATE_PICKER:     return "DatePicker";
        case INLAY_UI_TIME_FIELD:      return "TimeField";
        case INLAY_UI_VIEW_ZONE:       return "ViewZone";
        case INLAY_UI_DIFF_VIEW:       return "DiffView";
        case INLAY_UI_ICON:            return "Icon";
        case INLAY_UI_SVG:             return "Svg";
        case INLAY_UI_KBD:             return "Kbd";
        case INLAY_UI_PRESENCE:        return "Presence";
        case INLAY_UI_TAB:             return "Tab";
        case INLAY_UI_SELECT:          return "Select";
        case INLAY_UI_SELECT_TRIGGER:  return "SelectTrigger";
        case INLAY_UI_OPTION:          return "Option";
        case INLAY_UI_MENU_ITEM:       return "MenuItem";
        case INLAY_UI_MENU_SEPARATOR:  return "MenuSeparator";
        case INLAY_UI_TABLE_HEADER:    return "TableHeader";
        case INLAY_UI_TABLE_ROW:       return "TableRow";
        case INLAY_UI_TABLE_CELL:      return "TableCell";
        case INLAY_UI_INPUT_GROUP:     return "InputGroup";
        case INLAY_UI_SPAN:            return "Span";
        case INLAY_UI_LINK:            return "Link";
        case INLAY_UI_CANVAS:          return "Canvas";
        case INLAY_UI_CANVAS_LINE:     return "CanvasLine";
        case INLAY_UI_CANVAS_POLYLINE: return "CanvasPolyline";
        case INLAY_UI_CANVAS_AREA:     return "CanvasArea";
        case INLAY_UI_CANVAS_BEZIER:   return "CanvasBezier";
        case INLAY_UI_CANVAS_PATH:     return "CanvasPath";
        case INLAY_UI_CANVAS_POLYGON:  return "CanvasPolygon";
        case INLAY_UI_CANVAS_RING:     return "CanvasRing";
        case INLAY_UI_CANVAS_RECT:     return "CanvasRect";
        case INLAY_UI_CANVAS_CIRCLE:   return "CanvasCircle";
        case INLAY_UI_CANVAS_TEXT:     return "CanvasText";
        case INLAY_UI_CANVAS_ICON:     return "CanvasIcon";
        case INLAY_UI_SWIPEABLE:       return "Swipeable";
        case INLAY_UI_SORTABLE:        return "Sortable";
        case INLAY_UI_SORTABLE_ITEM:   return "SortableItem";
        case INLAY_UI_SAFE_AREA: return "SafeArea";
        case INLAY_UI_PULL_TO_REFRESH: return "PullToRefresh";
        case INLAY_UI_BOTTOM_TAB_BAR: return "BottomTabBar";
        case INLAY_UI_NAVIGATION_STACK: return "NavigationStack";
        case INLAY_UI_SELECTION_GROUP: return "SelectionGroup";
        default:                       return "Node";
    }
}

const char* node_kind_enum_name(InlayUiKind kind) noexcept {
    switch (kind) {
        case INLAY_UI_BOX:          return "BOX";
        case INLAY_UI_TEXT:         return "TEXT";
        case INLAY_UI_BUTTON:       return "BUTTON";
        case INLAY_UI_INPUT:        return "INPUT";
        case INLAY_UI_TOGGLE:       return "TOGGLE";
        case INLAY_UI_SCROLL:       return "SCROLL";
        case INLAY_UI_PROGRESS:     return "PROGRESS";
        case INLAY_UI_SLIDER:       return "SLIDER";
        case INLAY_UI_BADGE:        return "BADGE";
        case INLAY_UI_DIVIDER:      return "DIVIDER";
        case INLAY_UI_IMAGE:        return "IMAGE";
        case INLAY_UI_VIDEO:        return "VIDEO";
        case INLAY_UI_CARD:         return "CARD";
        case INLAY_UI_SPACER:       return "SPACER";
        case INLAY_UI_CHECKBOX:     return "CHECKBOX";
        case INLAY_UI_TABS:         return "TABS";
        case INLAY_UI_COMBOBOX:     return "COMBOBOX";
        case INLAY_UI_MODAL:        return "MODAL";
        case INLAY_UI_POPOVER:      return "POPOVER";
        case INLAY_UI_TOOLTIP:      return "TOOLTIP";
        case INLAY_UI_SPLIT:        return "SPLIT";
        case INLAY_UI_MATH:         return "MATH";
        case INLAY_UI_DIAGRAM:      return "DIAGRAM";
        case INLAY_UI_SLOT:         return "SLOT";
        case INLAY_UI_DOC:          return "DOC";
        case INLAY_UI_TERMINAL:     return "TERMINAL";
        case INLAY_UI_VIRTUAL_LIST: return "VIRTUAL_LIST";
        case INLAY_UI_TABLE:        return "TABLE";
        case INLAY_UI_TREE:         return "TREE";
        case INLAY_UI_TREE_ITEM:    return "TREE_ITEM";
        case INLAY_UI_MENU:         return "MENU";
        case INLAY_UI_CONTEXT_MENU: return "CONTEXT_MENU";
        case INLAY_UI_AVATAR:       return "AVATAR";
        case INLAY_UI_TOAST:        return "TOAST";
        case INLAY_UI_ACCORDION:    return "ACCORDION";
        case INLAY_UI_SKELETON:     return "SKELETON";
        case INLAY_UI_CODE_EDITOR:  return "CODE_EDITOR";
        case INLAY_UI_FORM:         return "FORM";
        case INLAY_UI_PORTAL:       return "PORTAL";
        case INLAY_UI_DOCK_SPACE:   return "DOCK_SPACE";
        case INLAY_UI_DOCK_PANE:    return "DOCK_PANE";
        case INLAY_UI_SHEET:        return "SHEET";
        case INLAY_UI_HOVER_CARD:   return "HOVER_CARD";
#define INLAY_CHOICE(name, wire, kind, handler) case INLAY_UI_##kind: return #kind;
        INLAY_CHOICE_COMPONENTS(INLAY_CHOICE)
#undef INLAY_CHOICE
        case INLAY_UI_CALENDAR:        return "CALENDAR";
        case INLAY_UI_DATE_PICKER:     return "DATE_PICKER";
        case INLAY_UI_TIME_FIELD:      return "TIME_FIELD";
        case INLAY_UI_VIEW_ZONE:       return "VIEW_ZONE";
        case INLAY_UI_DIFF_VIEW:       return "DIFF_VIEW";
        case INLAY_UI_ICON:            return "ICON";
        case INLAY_UI_SVG:             return "SVG";
        case INLAY_UI_KBD:             return "KBD";
        case INLAY_UI_PRESENCE:        return "PRESENCE";
        case INLAY_UI_TAB:             return "TAB";
        case INLAY_UI_SELECT:          return "SELECT";
        case INLAY_UI_SELECT_TRIGGER:  return "SELECT_TRIGGER";
        case INLAY_UI_OPTION:          return "OPTION";
        case INLAY_UI_MENU_ITEM:       return "MENU_ITEM";
        case INLAY_UI_MENU_SEPARATOR:  return "MENU_SEPARATOR";
        case INLAY_UI_TABLE_HEADER:    return "TABLE_HEADER";
        case INLAY_UI_TABLE_ROW:       return "TABLE_ROW";
        case INLAY_UI_TABLE_CELL:      return "TABLE_CELL";
        case INLAY_UI_INPUT_GROUP:     return "INPUT_GROUP";
        case INLAY_UI_SPAN:            return "SPAN";
        case INLAY_UI_LINK:            return "LINK";
        case INLAY_UI_CANVAS:          return "CANVAS";
        case INLAY_UI_CANVAS_LINE:     return "CANVAS_LINE";
        case INLAY_UI_CANVAS_POLYLINE: return "CANVAS_POLYLINE";
        case INLAY_UI_CANVAS_AREA:     return "CANVAS_AREA";
        case INLAY_UI_CANVAS_BEZIER:   return "CANVAS_BEZIER";
        case INLAY_UI_CANVAS_PATH:     return "CANVAS_PATH";
        case INLAY_UI_CANVAS_POLYGON:  return "CANVAS_POLYGON";
        case INLAY_UI_CANVAS_RING:     return "CANVAS_RING";
        case INLAY_UI_CANVAS_RECT:     return "CANVAS_RECT";
        case INLAY_UI_CANVAS_CIRCLE:   return "CANVAS_CIRCLE";
        case INLAY_UI_CANVAS_TEXT:     return "CANVAS_TEXT";
        case INLAY_UI_CANVAS_ICON:     return "CANVAS_ICON";
        case INLAY_UI_SWIPEABLE:       return "SWIPEABLE";
        case INLAY_UI_SORTABLE:        return "SORTABLE";
        case INLAY_UI_SORTABLE_ITEM:   return "SORTABLE_ITEM";
        case INLAY_UI_SAFE_AREA: return "SAFE_AREA";
        case INLAY_UI_PULL_TO_REFRESH: return "PULL_TO_REFRESH";
        case INLAY_UI_BOTTOM_TAB_BAR: return "BOTTOM_TAB_BAR";
        case INLAY_UI_NAVIGATION_STACK: return "NAVIGATION_STACK";
        case INLAY_UI_SELECTION_GROUP: return "SELECTION_GROUP";
        default:                       return "UNKNOWN";
    }
}

const char* theme_token_name(uint8_t tok) noexcept {
    switch (ThemeToken(tok)) {
        case TokTransparent:        return "TokTransparent";
        case TokBgCanvas:           return "TokBgCanvas";
        case TokBgSurface:          return "TokBgSurface";
        case TokBgElevated:         return "TokBgElevated";
        case TokBgChrome:           return "TokBgChrome";
        case TokBgPopup:            return "TokBgPopup";
        case TokBgTooltip:          return "TokBgTooltip";
        case TokBgInput:            return "TokBgInput";
        case TokBgTable:            return "TokBgTable";
        case TokBgNodeCanvas:       return "TokBgNodeCanvas";
        case TokSurfaceControl:     return "TokSurfaceControl";
        case TokSurfaceHover:       return "TokSurfaceHover";
        case TokSurfaceActive:      return "TokSurfaceActive";
        case TokSurfaceDisabled:    return "TokSurfaceDisabled";
        case TokSurfaceSubtle:      return "TokSurfaceSubtle";
        case TokSurfaceSubtleHover: return "TokSurfaceSubtleHover";
        case TokSurfaceSubtleBody:  return "TokSurfaceSubtleBody";
        case TokSurfaceSelected:    return "TokSurfaceSelected";
        case TokTextPrimary:        return "TokTextPrimary";
        case TokTextSecondary:      return "TokTextSecondary";
        case TokTextBody:           return "TokTextBody";
        case TokTextCode:           return "TokTextCode";
        case TokTextMuted:          return "TokTextMuted";
        case TokTextDisabled:       return "TokTextDisabled";
        case TokAccent:             return "TokAccent";
        case TokAccentSecondary:    return "TokAccentSecondary";
        case TokAccentPrimary:      return "TokAccentPrimary";
        case TokAccentHover:        return "TokAccentHover";
        case TokFocusRing:          return "TokFocusRing";
        case TokDanger:             return "TokDanger";
        case TokWarning:            return "TokWarning";
        case TokSuccess:            return "TokSuccess";
        case TokInfo:               return "TokInfo";
        case TokWashNeutral: return "TokWashNeutral";
        case TokInkNeutral: return "TokInkNeutral";
        case TokWashAccent: return "TokWashAccent";
        case TokInkAccent: return "TokInkAccent";
        case TokWashSuccess: return "TokWashSuccess";
        case TokInkSuccess: return "TokInkSuccess";
        case TokWashWarning: return "TokWashWarning";
        case TokInkWarning: return "TokInkWarning";
        case TokWashDanger: return "TokWashDanger";
        case TokInkDanger: return "TokInkDanger";
        case TokBorderSubtle:       return "TokBorderSubtle";
        case TokBorderLine:         return "TokBorderLine";
        case TokBorderInput:        return "TokBorderInput";
        case TokBorderNode:         return "TokBorderNode";
        case TokBorderControl:      return "TokBorderControl";
        case TokBorderTooltip:      return "TokBorderTooltip";
        case TokSelection:          return "TokSelection";
        case TokSelectionHover:     return "TokSelectionHover";
        case TokZebraRow:           return "TokZebraRow";
        case TokActiveLine:         return "TokActiveLine";
        case TokBackdrop:           return "TokBackdrop";
        case TokShadow:             return "TokShadow";
        case TokOnPrimary:          return "TokOnPrimary";
        case TokOnAccent:           return "TokOnAccent";
        case TokOnError:            return "TokOnError";
        case TokSyntaxComment:      return "TokSyntaxComment";
        case TokSyntaxString:       return "TokSyntaxString";
        case TokSyntaxNumber:       return "TokSyntaxNumber";
        case TokSyntaxKeyword:      return "TokSyntaxKeyword";
        default:                    return nullptr;
    }
}

const char* font_slot_name(uint16_t fid) noexcept {
    switch (fid) {
        case ETCH_FONT_SANS:     return "Sans";
        case ETCH_FONT_BOLD:     return "Bold";
        case ETCH_FONT_MONO:     return "Mono";
        case ETCH_FONT_MEDIUM:   return "Medium";
        case ETCH_FONT_SEMIBOLD: return "Semibold";
        case ETCH_FONT_ITALIC:   return "Italic";
        default:                 return "Custom";
    }
}

bool bare_input(const InlaySurface* s, uint32_t index) noexcept {
    if (s->tree.nodes[index].kind != INLAY_UI_INPUT) return false;
    const auto* extra = inlay_ui_get_core_extra(s, index);
    return extra && (extra->flags2 & Cef2InputBare);
}

EtchPadding effective_padding(const InlaySurface* s, uint32_t index) noexcept {
    const auto& st = s->tree.styles[index];
    const auto kind = s->tree.nodes[index].kind;
    if (st.flags & NfHasPadding) return st.padding;
    if (bare_input(s, index)) return etch_padding_xy(2.f, 4.f);
    if (kind == INLAY_UI_CARD) return etch_padding_all(14.f);
    if (kind == INLAY_UI_POPOVER) return etch_padding_all(10.f);
    if (kind == INLAY_UI_BADGE) return etch_padding_xy(7.f, 2.5f);
    if (kind == INLAY_UI_BUTTON || kind == INLAY_UI_INPUT || kind == INLAY_UI_SELECT || kind == INLAY_UI_COMBOBOX) {
        const auto m = inlay_ui_control_metrics(s, st);
        return etch_padding_xy(m.inset_x, kind == INLAY_UI_INPUT ? m.inset_y : 0.f);
    }
    return {};
}

EtchPadding effective_margin(const ColdVisualStyle* cold) noexcept {
    return (cold && (cold->cflags & CfHasMargin)) ? cold->margin : EtchPadding{};
}

EtchPadding effective_border_sides(InlayUiKind kind, const NodeStyle& st, const ColdVisualStyle* cold) noexcept {
    if (kind == INLAY_UI_BUTTON && (st.flags & NfDisabled)) return {};
    if (cold && (cold->cflags & CfHasBorderSides)) {
        const EtchPadding& bs = cold->border_sides;
        if (bs.left > 0.f || bs.right > 0.f || bs.top > 0.f || bs.bottom > 0.f) return bs;
    }
    if (st.flags & NfHasBorderWidth) {
        const float w = std::fmax(0.f, st.border_width);
        return {w, w, w, w};
    }
    if (kind == INLAY_UI_CARD || kind == INLAY_UI_POPOVER || kind == INLAY_UI_INPUT ||
        kind == INLAY_UI_SELECT || kind == INLAY_UI_COMBOBOX || kind == INLAY_UI_TOGGLE_GROUP ||
        kind == INLAY_UI_BADGE || kind == INLAY_UI_CODE_EDITOR) {
        return {1.f, 1.f, 1.f, 1.f};
    }
    if (kind == INLAY_UI_BUTTON && !(st.flags & NfDisabled) && st.button_variant != uint8_t(ETCH_BUTTON_GHOST)) {
        return {1.f, 1.f, 1.f, 1.f};
    }
    return {};
}

EtchStr fmt_arena(EtchContext* ctx, const char* buf, int n) noexcept {
    if (n <= 0) return {};
    return etch_frame_arena_push_str(ctx, buf, static_cast<size_t>(n));
}

EtchStr format_px_compact(EtchContext* ctx, float v) noexcept {
    if (std::fabs(v) < 0.05f) return ETCH_STR_LIT("-");
    char buf[24] = {};
    const float rounded = std::round(v);
    int n = 0;
    if (std::fabs(v - rounded) < 0.05f) {
        n = std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(rounded));
    } else {
        n = std::snprintf(buf, sizeof(buf), "%.1f", double(v));
    }
    return fmt_arena(ctx, buf, n);
}

EtchStr truncate_snippet(EtchContext* ctx, EtchStr raw, uint32_t max_cps) noexcept {
    if (!raw.chars || raw.length == 0u) return {};
    char buf[96] = {};
    uint32_t out = 0u;
    uint32_t cps = 0u;
    size_t pos = 0u;
    bool truncated = false;
    while (pos < raw.length) {
        const size_t prev = pos;
        const uint32_t cp = inlay_utf8_next(raw.chars, raw.length, &pos);
        if (cps >= max_cps) {
            truncated = true;
            break;
        }
        if (cp == '\n' || cp == '\r' || cp == '\t') {
            if (out + 1u < sizeof(buf) - 4u) buf[out++] = ' ';
        } else {
            const size_t n = pos - prev;
            if (out + n < sizeof(buf) - 4u) {
                std::memcpy(buf + out, raw.chars + prev, n);
                out += static_cast<uint32_t>(n);
            } else {
                truncated = true;
                break;
            }
        }
        ++cps;
    }
    if (truncated && out + 3u < sizeof(buf)) {
        // UTF-8 horizontal ellipsis U+2026
        buf[out++] = char(0xE2u);
        buf[out++] = char(0x80u);
        buf[out++] = char(0xA6u);
    }
    return etch_frame_arena_push_str(ctx, buf, out);
}

bool is_path_collapsed(const SurfaceStorage* stg, uint32_t path_id) noexcept {
    for (uint32_t i = 0u; i < stg->inspector_collapsed_count; ++i) {
        if (stg->inspector_collapsed_paths[i] == path_id) return true;
    }
    return false;
}

void toggle_path_collapsed(SurfaceStorage* stg, uint32_t path_id) noexcept {
    for (uint32_t i = 0u; i < stg->inspector_collapsed_count; ++i) {
        if (stg->inspector_collapsed_paths[i] == path_id) {
            stg->inspector_collapsed_paths[i] = stg->inspector_collapsed_paths[--stg->inspector_collapsed_count];
            return;
        }
    }
    if (stg->inspector_collapsed_count < kInspectorCollapsedCap) {
        stg->inspector_collapsed_paths[stg->inspector_collapsed_count++] = path_id;
    } else {
        // Evict oldest entry to keep bounded
        std::memmove(stg->inspector_collapsed_paths, stg->inspector_collapsed_paths + 1u,
                     size_t(kInspectorCollapsedCap - 1u) * sizeof(uint32_t));
        stg->inspector_collapsed_paths[kInspectorCollapsedCap - 1u] = path_id;
    }
}

void remove_path_collapsed(SurfaceStorage* stg, uint32_t path_id) noexcept {
    for (uint32_t i = 0u; i < stg->inspector_collapsed_count; ++i) {
        if (stg->inspector_collapsed_paths[i] == path_id) {
            stg->inspector_collapsed_paths[i] = stg->inspector_collapsed_paths[--stg->inspector_collapsed_count];
            return;
        }
    }
}

// Compute depth & parent indices in a single O(N) iterative pass using frame arena.
struct NodeTreeMeta {
    uint16_t* depths;
    uint32_t* parents;
    uint32_t* paths;
};

NodeTreeMeta build_tree_meta(const InlaySurface* s) noexcept {
    NodeTreeMeta m = {};
    if (s->tree.node_count == 0u) return m;
    const uint32_t n = s->tree.node_count;
    m.depths = static_cast<uint16_t*>(etch_frame_arena_alloc(s->etch, size_t(n) * sizeof(uint16_t), alignof(uint16_t)));
    m.parents = static_cast<uint32_t*>(etch_frame_arena_alloc(s->etch, size_t(n) * sizeof(uint32_t), alignof(uint32_t)));
    m.paths = static_cast<uint32_t*>(etch_frame_arena_alloc(s->etch, size_t(n) * sizeof(uint32_t), alignof(uint32_t)));
    if (!m.depths || !m.parents || !m.paths) return {};
    for (uint32_t i = 0u; i < n; ++i) {
        m.depths[i] = 0u;
        m.parents[i] = INLAY_UI_NONE;
        m.paths[i] = 0u;
    }
    struct Frame { uint32_t idx; uint32_t parent; uint32_t path; uint16_t depth; };
    Frame stack[128];
    uint32_t sp = 0u;
    stack[sp++] = {0u, INLAY_UI_NONE, etch_id_index(0x51A7u, s->tree.nodes[0].id), 0u};
    while (sp > 0u) {
        const Frame cur = stack[--sp];
        if (cur.idx >= n) continue;
        m.depths[cur.idx] = cur.depth;
        m.parents[cur.idx] = cur.parent;
        m.paths[cur.idx] = cur.path;
        // Push siblings/children
        const uint32_t next_sib = s->tree.nodes[cur.idx].next_sibling;
        if (next_sib != INLAY_UI_NONE && next_sib < n && sp < 128u) {
            const uint32_t parent_path = cur.parent != INLAY_UI_NONE ? m.paths[cur.parent] : 0x51A7u;
            stack[sp++] = {next_sib, cur.parent, etch_id_index(parent_path, s->tree.nodes[next_sib].id), cur.depth};
        }
        const uint32_t first_ch = s->tree.nodes[cur.idx].first_child;
        if (first_ch != INLAY_UI_NONE && first_ch < n && sp < 128u && cur.depth < 64u) {
            stack[sp++] = {first_ch, cur.idx, etch_id_index(cur.path, s->tree.nodes[first_ch].id), uint16_t(cur.depth + 1u)};
        }
    }
    return m;
}

void expand_ancestors(SurfaceStorage* stg, const NodeTreeMeta& meta, uint32_t idx, uint32_t node_count) noexcept {
    if (!meta.parents || !meta.paths || idx >= node_count) return;
    uint32_t cur = meta.parents[idx];
    uint32_t guard = 0u;
    while (cur != INLAY_UI_NONE && cur < node_count && guard++ < 64u) {
        remove_path_collapsed(stg, meta.paths[cur]);
        cur = meta.parents[cur];
    }
}

uint32_t get_drawn_id(const SurfaceStorage* stg, uint32_t idx) noexcept {
    return (stg->node_drawn_ids && idx < stg->node_drawn_cap) ? stg->node_drawn_ids[idx] : 0u;
}

bool resolve_node_rect(uint32_t eid, EtchRect* out_bounds, EtchRect* out_visible) noexcept {
    if (eid == 0u) return false;
    EtchElementGeometry geom = {};
    if (etch_element_geometry(eid, &geom)) {
        if (out_bounds) *out_bounds = geom.bounds;
        if (out_visible) *out_visible = geom.visible_bounds;
        return geom.visible_bounds.w > 0.f && geom.visible_bounds.h > 0.f;
    }
    const EtchRect b = etch_element_bounds(eid);
    if (out_bounds) *out_bounds = b;
    if (out_visible) *out_visible = b;
    return b.w > 0.f && b.h > 0.f;
}

// ============================================================================
// Canvas Box-Model Overlay & Floating HUD Tag Draw Callback
// ============================================================================

struct CanvasOverlayPayload {
    uint32_t eid;
    EtchRect cached_bounds;
    EtchPadding margin;
    EtchPadding padding;
    EtchStr tag_name;
    float panel_w;
    bool inspector_open;
};

void draw_canvas_highlight_cb(EtchRect vp, void* user) {
    const auto& d = *static_cast<const CanvasOverlayPayload*>(user);
    EtchRect b = {};
    if (d.eid != 0u) {
        EtchElementGeometry geom = {};
        if (etch_element_geometry(d.eid, &geom) && geom.bounds.w > 0.f && geom.bounds.h > 0.f) {
            b = geom.bounds;
        } else {
            b = etch_element_bounds(d.eid);
        }
    }
    if (b.w <= 0.f || b.h <= 0.f) b = d.cached_bounds;
    if (b.w <= 0.f || b.h <= 0.f) return;

    const EtchColor margin_col  = etch_rgba8(245u, 158u, 11u, 40u);
    const EtchColor padding_col = etch_rgba8(52u, 199u, 123u, 42u);
    const EtchColor content_col = etch_rgba8(59u, 106u, 232u, 36u);
    const EtchColor outline_col = etch_rgb_hex(0x3B6AE8u, 255u);

    auto draw_fill = [](EtchRect r, EtchColor col) noexcept {
        if (r.w <= 0.f || r.h <= 0.f || col.a == 0u) return;
        auto rd = etch_rect_draw_desc_default();
        rd.rect = r;
        rd.fill = col;
        etch_draw_rect(&rd);
    };

    // 1. Margin bands (4 non-overlapping edge rects around bounds)
    const EtchPadding& m = d.margin;
    const float ml = std::fmax(0.f, m.left);
    const float mr = std::fmax(0.f, m.right);
    const float mt = std::fmax(0.f, m.top);
    const float mb = std::fmax(0.f, m.bottom);
    if (mt > 0.f) draw_fill({b.x - ml, b.y - mt, b.w + ml + mr, mt}, margin_col);
    if (mb > 0.f) draw_fill({b.x - ml, b.y + b.h, b.w + ml + mr, mb}, margin_col);
    if (ml > 0.f) draw_fill({b.x - ml, b.y, ml, b.h}, margin_col);
    if (mr > 0.f) draw_fill({b.x + b.w, b.y, mr, b.h}, margin_col);

    // 2. Padding inner bands (4 non-overlapping edge rects inside bounds)
    const float pl = clampf(d.padding.left, 0.f, b.w);
    const float pr = clampf(d.padding.right, 0.f, std::fmax(0.f, b.w - pl));
    const float pt = clampf(d.padding.top, 0.f, b.h);
    const float pb = clampf(d.padding.bottom, 0.f, std::fmax(0.f, b.h - pt));
    const float mid_h = std::fmax(0.f, b.h - pt - pb);
    if (pt > 0.f) draw_fill({b.x, b.y, b.w, pt}, padding_col);
    if (pb > 0.f) draw_fill({b.x, b.y + b.h - pb, b.w, pb}, padding_col);
    if (pl > 0.f && mid_h > 0.f) draw_fill({b.x, b.y + pt, pl, mid_h}, padding_col);
    if (pr > 0.f && mid_h > 0.f) draw_fill({b.x + b.w - pr, b.y + pt, pr, mid_h}, padding_col);

    // 3. Content core rect
    const float cw = std::fmax(0.f, b.w - pl - pr);
    if (cw > 0.f && mid_h > 0.f) {
        draw_fill({b.x + pl, b.y + pt, cw, mid_h}, content_col);
    }

    // 4. Crisp 1px #3B6AE8 outline around bounds
    {
        auto rd = etch_rect_draw_desc_default();
        rd.rect = b;
        rd.fill = etch_color_transparent();
        rd.border_color = outline_col;
        rd.border_width = 1.f;
        rd.border_align = ETCH_BORDER_INSIDE;
        etch_draw_rect(&rd);
    }

    // 5. Floating HUD tag: `<Tag>  W × H` clamped neatly inside viewport & left of drawer
    char tag_buf[96] = {};
    char dim_buf[48] = {};
    const int tn = std::snprintf(tag_buf, sizeof(tag_buf), "<%.*s>",
                                 int(d.tag_name.length), d.tag_name.chars ? d.tag_name.chars : "Node");
    const int dn = std::snprintf(dim_buf, sizeof(dim_buf), "  %.0f \xC3\x97 %.0f",
                                 double(std::round(b.w)), double(std::round(b.h)));
    if (tn > 0 && dn > 0) {
        EtchContext* ctx = etch_current_context();
        const EtchStr tag_s = fmt_arena(ctx, tag_buf, tn);
        const EtchStr dim_s = fmt_arena(ctx, dim_buf, dn);
        const EtchVec2 tag_m = etch_measure_text(tag_s, uint16_t(ETCH_FONT_MONO), 11.f, 0.f);
        const EtchVec2 dim_m = etch_measure_text(dim_s, uint16_t(ETCH_FONT_MONO), 11.f, 0.f);
        const float pad_x = 7.f;
        const float hud_w = tag_m.x + dim_m.x + pad_x * 2.f;
        const float hud_h = 20.f;

        const float avail_w = (d.inspector_open && vp.w > d.panel_w + hud_w + 16.f)
            ? (vp.w - d.panel_w)
            : vp.w;
        float hx = b.x;
        if (hx + hud_w > avail_w - 4.f) hx = avail_w - hud_w - 4.f;
        if (hx < 4.f) hx = 4.f;

        float hy = b.y - hud_h - 4.f;
        if (hy < 4.f) {
            hy = b.y + b.h + 4.f;
            if (hy + hud_h > vp.h - 4.f) {
                hy = clampf(b.y + 4.f, 4.f, std::fmax(4.f, vp.h - hud_h - 4.f));
            }
        }

        auto pill = etch_rect_draw_desc_default();
        pill.rect = {hx, hy, hud_w, hud_h};
        pill.fill = etch_rgba8(20u, 23u, 30u, 242u);
        pill.border_color = etch_rgba8(59u, 106u, 232u, 210u);
        pill.border_width = 1.f;
        pill.radius = etch_corners_all(4.f);
        pill.foreground = true;
        etch_draw_rect(&pill);

        auto t1 = etch_text_draw_desc_default();
        t1.text = tag_s;
        t1.pos = {hx + pad_x, hy + hud_h * 0.5f};
        t1.font_id = uint16_t(ETCH_FONT_MONO);
        t1.size = 11.f;
        t1.color = etch_rgb_hex(0x93C5FDu, 255u);
        t1.align_x = ETCH_ALIGN_X_LEFT;
        t1.align_y = ETCH_ALIGN_Y_CENTER;
        t1.foreground = true;
        etch_draw_text(&t1);

        auto t2 = etch_text_draw_desc_default();
        t2.text = dim_s;
        t2.pos = {hx + pad_x + tag_m.x, hy + hud_h * 0.5f};
        t2.font_id = uint16_t(ETCH_FONT_MONO);
        t2.size = 11.f;
        t2.color = etch_rgb_hex(0xE5E7EBu, 255u);
        t2.align_x = ETCH_ALIGN_X_LEFT;
        t2.align_y = ETCH_ALIGN_Y_CENTER;
        t2.foreground = true;
        etch_draw_text(&t2);
    }
}

// ============================================================================
// Concentric Visual Box-Model Diagram Draw Callback
// ============================================================================

struct BoxModelDiagramPayload {
    EtchPadding margin;
    EtchPadding border;
    EtchPadding padding;
    float content_w;
    float content_h;
    bool has_bounds;
    bool dark;
    EtchColor text_primary;
    EtchColor text_muted;
};

void draw_dashed_rect(EtchRect r, EtchColor col) noexcept {
    constexpr float kDash = 4.f;
    constexpr float kGap = 3.f;
    constexpr float kStep = kDash + kGap;
    auto seg = [&](float x0, float y0, float x1, float y1) noexcept {
        auto ld = etch_line_draw_desc_default();
        ld.from = {x0, y0};
        ld.to = {x1, y1};
        ld.color = col;
        ld.thickness = 1.f;
        etch_draw_line(&ld);
    };
    const float x2 = r.x + r.w;
    const float y2 = r.y + r.h;
    for (float x = r.x; x < x2; x += kStep) {
        const float xe = std::fmin(x + kDash, x2);
        seg(x, r.y + 0.5f, xe, r.y + 0.5f);
        seg(x, y2 - 0.5f, xe, y2 - 0.5f);
    }
    for (float y = r.y; y < y2; y += kStep) {
        const float ye = std::fmin(y + kDash, y2);
        seg(r.x + 0.5f, y, r.x + 0.5f, ye);
        seg(x2 - 0.5f, y, x2 - 0.5f, ye);
    }
}

void draw_box_model_diagram_cb(EtchRect local, void* user) {
    const auto& d = *static_cast<const BoxModelDiagramPayload*>(user);
    EtchContext* ctx = etch_current_context();
    if (!ctx || local.w < 140.f || local.h < 100.f) return;

    const float w0 = clampf(local.w - 4.f, 200.f, 286.f);
    const float h0 = 118.f;
    const float x0 = std::floor((local.w - w0) * 0.5f);
    const float y0 = std::floor((local.h - h0) * 0.5f);

    const float dx1 = (w0 >= 268.f) ? 32.f : 26.f;
    const float dy1 = 17.f;
    const float dx2 = (w0 >= 268.f) ? 26.f : 22.f;
    const float dy2 = 16.f;
    const float dx3 = (w0 >= 268.f) ? 26.f : 22.f;
    const float dy3 = 16.f;

    const EtchRect r0 = {x0, y0, w0, h0};
    const EtchRect r1 = {r0.x + dx1, r0.y + dy1, r0.w - dx1 * 2.f, r0.h - dy1 * 2.f};
    const EtchRect r2 = {r1.x + dx2, r1.y + dy2, r1.w - dx2 * 2.f, r1.h - dy2 * 2.f};
    const EtchRect r3 = {r2.x + dx3, r2.y + dy3, r2.w - dx3 * 2.f, r2.h - dy3 * 2.f};

    const EtchColor m_fill = d.dark ? etch_rgba8(245u, 158u, 11u, 22u) : etch_rgba8(217u, 119u, 6u, 18u);
    const EtchColor m_line = d.dark ? etch_rgba8(245u, 158u, 11u, 130u) : etch_rgba8(180u, 83u, 9u, 135u);
    const EtchColor b_fill = d.dark ? etch_rgba8(234u, 179u, 8u, 22u) : etch_rgba8(202u, 138u, 4u, 18u);
    const EtchColor b_line = d.dark ? etch_rgba8(234u, 179u, 8u, 118u) : etch_rgba8(161u, 98u, 7u, 125u);
    const EtchColor p_fill = d.dark ? etch_rgba8(52u, 199u, 123u, 26u) : etch_rgba8(22u, 163u, 74u, 20u);
    const EtchColor p_line = d.dark ? etch_rgba8(52u, 199u, 123u, 125u) : etch_rgba8(21u, 128u, 61u, 125u);
    const EtchColor c_fill = d.dark ? etch_rgba8(59u, 106u, 232u, 38u) : etch_rgba8(59u, 106u, 232u, 26u);
    const EtchColor c_line = d.dark ? etch_rgba8(96u, 148u, 250u, 175u) : etch_rgba8(37u, 99u, 235u, 165u);

    auto fill_box = [](EtchRect r, EtchColor fill, EtchColor border, float bw) noexcept {
        auto rd = etch_rect_draw_desc_default();
        rd.rect = r;
        rd.fill = fill;
        rd.border_color = border;
        rd.border_width = bw;
        rd.border_align = ETCH_BORDER_INSIDE;
        rd.radius = etch_corners_all(2.f);
        etch_draw_rect(&rd);
    };

    fill_box(r0, m_fill, etch_color_transparent(), 0.f);
    draw_dashed_rect(r0, m_line);
    fill_box(r1, b_fill, b_line, 1.f);
    fill_box(r2, p_fill, p_line, 1.f);
    fill_box(r3, c_fill, c_line, 1.f);

    auto draw_lbl = [&](EtchStr txt, float x, float y, float sz, EtchColor col,
                        EtchAlignX ax, EtchAlignY ay) noexcept {
        if (!txt.length) return;
        auto td = etch_text_draw_desc_default();
        td.text = txt;
        td.pos = {x, y};
        td.font_id = uint16_t(ETCH_FONT_MONO);
        td.size = sz;
        td.color = col;
        td.align_x = ax;
        td.align_y = ay;
        etch_draw_text(&td);
    };

    const EtchColor micro_col = etch_rgba8(d.text_muted.r, d.text_muted.g, d.text_muted.b, d.dark ? 215u : 235u);
    const EtchColor num_col = d.text_primary;
    const EtchColor zero_col = etch_rgba8(d.text_muted.r, d.text_muted.g, d.text_muted.b, d.dark ? 160u : 185u);

    auto draw_edges = [&](EtchRect outer, EtchRect inner, EtchPadding val, EtchStr name) noexcept {
        const float cx = outer.x + outer.w * 0.5f;
        const float cy = outer.y + outer.h * 0.5f;
        draw_lbl(name, outer.x + 5.f, outer.y + (inner.y - outer.y) * 0.5f, 8.5f, micro_col,
                 ETCH_ALIGN_X_LEFT, ETCH_ALIGN_Y_CENTER);
        auto side_col = [&](float v) noexcept { return std::fabs(v) < 0.05f ? zero_col : num_col; };
        draw_lbl(format_px_compact(ctx, val.top), cx, outer.y + (inner.y - outer.y) * 0.5f, 9.5f,
                 side_col(val.top), ETCH_ALIGN_X_CENTER, ETCH_ALIGN_Y_CENTER);
        draw_lbl(format_px_compact(ctx, val.bottom), cx, inner.y + inner.h + (outer.y + outer.h - (inner.y + inner.h)) * 0.5f,
                 9.5f, side_col(val.bottom), ETCH_ALIGN_X_CENTER, ETCH_ALIGN_Y_CENTER);
        draw_lbl(format_px_compact(ctx, val.left), outer.x + (inner.x - outer.x) * 0.5f, cy, 9.5f,
                 side_col(val.left), ETCH_ALIGN_X_CENTER, ETCH_ALIGN_Y_CENTER);
        draw_lbl(format_px_compact(ctx, val.right), inner.x + inner.w + (outer.x + outer.w - (inner.x + inner.w)) * 0.5f,
                 cy, 9.5f, side_col(val.right), ETCH_ALIGN_X_CENTER, ETCH_ALIGN_Y_CENTER);
    };

    draw_edges(r0, r1, d.margin, ETCH_STR_LIT("margin"));
    draw_edges(r1, r2, d.border, ETCH_STR_LIT("border"));
    draw_edges(r2, r3, d.padding, ETCH_STR_LIT("pad"));

    char core_buf[48] = {};
    int cn = 0;
    if (d.has_bounds) {
        cn = std::snprintf(core_buf, sizeof(core_buf), "%.0f \xC3\x97 %.0f",
                           double(std::round(std::fmax(0.f, d.content_w))),
                           double(std::round(std::fmax(0.f, d.content_h))));
    } else {
        cn = std::snprintf(core_buf, sizeof(core_buf), "auto");
    }
    draw_lbl(fmt_arena(ctx, core_buf, cn), r3.x + r3.w * 0.5f, r3.y + r3.h * 0.5f, 10.f,
             d.dark ? etch_rgb_hex(0xDBEAFEu, 255u) : etch_rgb_hex(0x1D4ED8u, 255u),
             ETCH_ALIGN_X_CENTER, ETCH_ALIGN_Y_CENTER);
}

// ============================================================================
// Pretty JSON Formatter (Frame-Arena Allocated, Zero Heap Churn)
// ============================================================================

EtchStr pretty_format_json(EtchContext* ctx, EtchStr raw) noexcept {
    if (!raw.chars || raw.length == 0u) return ETCH_STR_LIT("{}");
    constexpr uint32_t kMaxOut = 32768u;
    uint32_t est = raw.length * 3u + 128u;
    if (est > kMaxOut) est = kMaxOut;
    auto* out = static_cast<char*>(etch_frame_arena_alloc(ctx, est, 1u));
    if (!out) return raw;

    uint32_t w = 0u;
    uint32_t indent = 0u;
    bool in_str = false;
    bool escaped = false;
    bool truncated = false;

    auto push = [&](char c) noexcept -> bool {
        if (w + 24u >= est) {
            truncated = true;
            return false;
        }
        out[w++] = c;
        return true;
    };
    auto push_indent = [&](uint32_t level) noexcept -> bool {
        const uint32_t capped = level > 12u ? 12u : level;
        for (uint32_t k = 0u; k < capped * 2u; ++k) {
            if (!push(' ')) return false;
        }
        return true;
    };

    for (uint32_t i = 0u; i < raw.length && !truncated; ++i) {
        const char c = raw.chars[i];
        if (in_str) {
            if (!push(c)) break;
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        if (c == '"') {
            in_str = true;
            push(c);
        } else if (c == '{' || c == '[') {
            // Peek next non-whitespace to keep empty {} / [] compact
            uint32_t j = i + 1u;
            while (j < raw.length && (raw.chars[j] == ' ' || raw.chars[j] == '\t' ||
                                      raw.chars[j] == '\n' || raw.chars[j] == '\r')) ++j;
            const char close = (c == '{') ? '}' : ']';
            if (j < raw.length && raw.chars[j] == close) {
                push(c);
                push(close);
                i = j;
            } else {
                push(c);
                ++indent;
                if (push('\n')) push_indent(indent);
            }
        } else if (c == '}' || c == ']') {
            if (indent > 0u) --indent;
            if (push('\n') && push_indent(indent)) push(c);
        } else if (c == ',') {
            if (push(',') && push('\n')) push_indent(indent);
        } else if (c == ':') {
            if (push(':')) push(' ');
        } else {
            push(c);
        }
    }
    if (truncated && w + 18u < est) {
        constexpr char kTail[] = "\n... (truncated)";
        std::memcpy(out + w, kTail, sizeof(kTail) - 1u);
        w += uint32_t(sizeof(kTail) - 1u);
    }
    return {out, w, false};
}

// ============================================================================
// Inspector Panel UI Helpers
// ============================================================================

void draw_section_label(EtchStr title, const EtchTheme& theme, EtchStr right_meta = {}) {
    auto row = etch_box_desc_default();
    row.axis = ETCH_AXIS_ROW;
    row.width = etch_sizing_grow(0.f, 0.f);
    row.height = etch_sizing_fit(0.f, 0.f);
    row.align_y = ETCH_ALIGN_Y_CENTER;
    row.padding = {0.f, 0.f, 2.f, 2.f};
    etch_begin_box(&row);

    auto td = etch_text_desc_default();
    td.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
    td.font_size_px = 10.f;
    td.letter_spacing = 0.6f;
    td.color = theme.text_muted;
    td.wrap = false;
    etch_text(title, &td);

    if (right_meta.length > 0u) {
        auto sp = etch_box_desc_default();
        sp.width = etch_sizing_grow(0.f, 0.f);
        sp.height = etch_sizing_fixed(1.f);
        etch_box(&sp);

        auto rt = etch_text_desc_default();
        rt.font_id = uint16_t(ETCH_FONT_MONO);
        rt.font_size_px = 10.f;
        rt.opentype_flags = ETCH_OT_TABULAR_NUMS;
        rt.color = theme.text_muted;
        rt.wrap = false;
        etch_text(right_meta, &rt);
    }
    etch_end_box();
}

void draw_kv_row(EtchStr key, EtchStr val, const EtchTheme& theme,
                 bool has_swatch = false, EtchColor swatch = {}) {
    auto row = etch_box_desc_default();
    row.axis = ETCH_AXIS_ROW;
    row.width = etch_sizing_grow(0.f, 0.f);
    row.height = etch_sizing_fit(0.f, 0.f);
    row.align_y = ETCH_ALIGN_Y_CENTER;
    row.gap = 6.f;
    row.padding = {0.f, 0.f, 1.f, 1.f};
    etch_begin_box(&row);

    auto kbox = etch_box_desc_default();
    kbox.width = etch_sizing_fixed(82.f);
    kbox.height = etch_sizing_fit(0.f, 0.f);
    kbox.flex_shrink = 0.f;
    etch_begin_box(&kbox);
    auto kt = etch_text_desc_default();
    kt.font_id = uint16_t(ETCH_FONT_SANS);
    kt.font_size_px = 11.f;
    kt.color = theme.text_muted;
    kt.wrap = false;
    etch_text(key, &kt);
    etch_end_box();

    if (has_swatch) {
        auto sw = etch_box_desc_default();
        sw.width = etch_sizing_fixed(10.f);
        sw.height = etch_sizing_fixed(10.f);
        sw.flex_shrink = 0.f;
        sw.background = swatch;
        sw.border_width = 1.f;
        sw.border_color = theme.border_line;
        sw.radius = etch_corners_all(2.f);
        etch_box(&sw);
    }

    auto vbox = etch_box_desc_default();
    vbox.width = etch_sizing_grow(0.f, 0.f);
    vbox.height = etch_sizing_fit(0.f, 0.f);
    vbox.shrink_width = true;
    vbox.clip_children = true;
    etch_begin_box(&vbox);
    auto vt = etch_text_desc_default();
    vt.font_id = uint16_t(ETCH_FONT_MONO);
    vt.font_size_px = 11.f;
    vt.opentype_flags = ETCH_OT_TABULAR_NUMS;
    vt.color = theme.text_primary;
    vt.wrap = false;
    vt.ellipsis = true;
    etch_text(val, &vt);
    etch_end_box();

    etch_end_box();
}

void draw_perf_row(EtchStr label, EtchStr value, const EtchTheme& theme, EtchColor val_col = {}) {
    auto row = etch_box_desc_default();
    row.axis = ETCH_AXIS_ROW;
    row.width = etch_sizing_grow(0.f, 0.f);
    row.height = etch_sizing_fit(0.f, 0.f);
    row.align_y = ETCH_ALIGN_Y_CENTER;
    row.gap = 8.f;
    etch_begin_box(&row);

    auto lt = etch_text_desc_default();
    lt.font_id = uint16_t(ETCH_FONT_SANS);
    lt.font_size_px = 11.5f;
    lt.color = theme.text_secondary;
    lt.wrap = false;
    etch_text(label, &lt);

    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0.f, 0.f);
    sp.height = etch_sizing_fixed(1.f);
    etch_box(&sp);

    auto vt = etch_text_desc_default();
    vt.font_id = uint16_t(ETCH_FONT_MONO);
    vt.font_size_px = 11.5f;
    vt.opentype_flags = ETCH_OT_TABULAR_NUMS;
    vt.color = val_col.a ? val_col : theme.text_primary;
    vt.wrap = false;
    etch_text(value, &vt);

    etch_end_box();
}

void format_sizing_axis(const NodeStyle& st, const ColdVisualStyle* cold, bool vertical,
                        char* out, size_t out_cap) noexcept {
    const bool explicit_set = vertical ? ((st.flags2 & Nf2HExplicit) != 0u) : ((st.flags2 & Nf2WExplicit) != 0u);
    const auto kind = static_cast<EtchSizingKind>(vertical ? st.h_kind : st.w_kind);
    const float val = vertical ? st.h_val : st.w_val;
    const float min_px = cold ? (vertical ? cold->h_min : cold->w_min) : 0.f;
    const float max_px = cold ? (vertical ? cold->h_max : cold->w_max) : 0.f;
    if (!explicit_set) {
        if ((st.flags & NfHasFlexGrow) && st.flex_grow > 0.f) {
            std::snprintf(out, out_cap, "Grow");
        } else {
            std::snprintf(out, out_cap, "Fit");
        }
    } else if (kind == ETCH_SIZING_GROW) {
        std::snprintf(out, out_cap, "Grow");
    } else if (kind == ETCH_SIZING_FIXED) {
        std::snprintf(out, out_cap, "Fixed(%.0f)", double(std::round(val)));
    } else if (kind == ETCH_SIZING_PERCENT) {
        std::snprintf(out, out_cap, "%.0f%%", double(val * 100.f));
    } else {
        std::snprintf(out, out_cap, "Fit");
    }
    if (min_px > 0.f || max_px > 0.f) {
        const size_t cur = std::strlen(out);
        if (cur + 16u < out_cap) {
            if (min_px > 0.f && max_px > 0.f) {
                std::snprintf(out + cur, out_cap - cur, "[%.0f..%.0f]", double(min_px), double(max_px));
            } else if (min_px > 0.f) {
                std::snprintf(out + cur, out_cap - cur, "[>=%.0f]", double(min_px));
            } else {
                std::snprintf(out + cur, out_cap - cur, "[<=%.0f]", double(max_px));
            }
        }
    }
}

void format_color_label(ColorRef ref, EtchColor resolved, bool has_color, char* out, size_t cap) noexcept {
    if (!has_color || resolved.a == 0u) {
        std::snprintf(out, cap, "transparent");
        return;
    }
    const char* tok = ref.set ? theme_token_name(ref.token) : nullptr;
    if (tok) {
        if (resolved.a < 255u) {
            std::snprintf(out, cap, "%s #%02X%02X%02X/%u%%", tok,
                          resolved.r, resolved.g, resolved.b,
                          unsigned(std::round(double(resolved.a) * 100.0 / 255.0)));
        } else {
            std::snprintf(out, cap, "%s #%02X%02X%02X", tok, resolved.r, resolved.g, resolved.b);
        }
    } else if (resolved.a < 255u) {
        std::snprintf(out, cap, "rgba(%u,%u,%u,%.2f)",
                      resolved.r, resolved.g, resolved.b, double(resolved.a) / 255.0);
    } else {
        std::snprintf(out, cap, "#%02X%02X%02X", resolved.r, resolved.g, resolved.b);
    }
}

// ============================================================================
// Tab Content Builders
// ============================================================================

bool inspector_action(uint32_t id, EtchStr label, EtchButtonVariant variant = ETCH_BUTTON_DEFAULT,
                      uint16_t icon = ETCH_INVALID_ICON, EtchStr tip = {}) noexcept {
    auto b = etch_button_desc_default();
    b.id = id;
    b.label = label;
    b.icon_id = icon;
    b.variant = variant;
    b.height = etch_sizing_fixed(22.f);
    b.padding = etch_padding_xy(7.f, 0.f);
    b.font_id = uint16_t(ETCH_FONT_MEDIUM);
    b.font_size_px = 11.f;
    b.radius = etch_corners_all(4.f);
    if (!label.length) {
        b.width = etch_sizing_fixed(22.f);
        b.padding = {};
        b.font_size_px = 13.f;
    }
    const bool clicked = etch_button(&b);
    if (tip.length) {
        etch_set_tooltip_text(id, tip);
        if (!label.length) {
            EtchA11yOverrideDesc a11y{};
            a11y.element_id = id;
            a11y.label = tip;
            a11y.has_label = true;
            etch_set_a11y_override(&a11y);
        }
    }
    return clicked;
}

void render_elements_tab(InlaySurface* s, const EtchTheme& theme, bool dark,
                         const NodeTreeMeta& meta, uint32_t ins_base) {
    auto* stg = ext(s);
    uint32_t next_hovered = INLAY_UI_NONE;

    // Upper scrollable VNode Tree
    auto tree_box = etch_box_desc_default();
    tree_box.id = etch_id_index(ins_base, 0x2001u);
    tree_box.axis = ETCH_AXIS_COL;
    tree_box.width = etch_sizing_grow(0.f, 0.f);
    tree_box.height = etch_sizing_grow(140.f, 0.f);
    tree_box.scroll_y = true;
    tree_box.clip_children = true;
    tree_box.show_scrollbar = true;
    tree_box.padding = etch_padding_xy(4.f, 4.f);
    tree_box.gap = 1.f;
    etch_begin_box(&tree_box);

    if (s->tree.node_count == 0u) {
        auto empty_box = etch_box_desc_default();
        empty_box.width = etch_sizing_grow(0.f, 0.f);
        empty_box.height = etch_sizing_fixed(48.f);
        empty_box.align_x = ETCH_ALIGN_X_CENTER;
        empty_box.align_y = ETCH_ALIGN_Y_CENTER;
        etch_begin_box(&empty_box);
        auto et = etch_text_desc_default();
        et.font_size_px = 11.5f;
        et.color = theme.text_muted;
        etch_text(ETCH_STR_LIT("No VNodes rendered"), &et);
        etch_end_box();
    } else {
        const EtchColor tag_col = dark ? etch_rgb_hex(0x7AA2F7u, 255u) : etch_rgb_hex(0x2558B8u, 255u);
        const EtchColor tag_dim = etch_rgba8(tag_col.r, tag_col.g, tag_col.b, 128u);
        const EtchColor sel_bg = etch_rgba8(theme.accent.r, theme.accent.g, theme.accent.b, dark ? 44u : 26u);

        struct WalkFrame { uint32_t idx; uint16_t depth; };
        WalkFrame stack[128];
        uint32_t sp = 0u;
        stack[sp++] = {0u, 0u};

        uint32_t emitted = 0u;
        constexpr uint32_t kMaxTreeRows = 512u;
        while (sp > 0u && emitted < kMaxTreeRows) {
            const WalkFrame cur = stack[--sp];
            if (cur.idx >= s->tree.node_count) continue;
            const auto& nd = s->tree.nodes[cur.idx];
            const auto& st = s->tree.styles[cur.idx];
            const uint32_t path_id = meta.paths ? meta.paths[cur.idx] : (cur.idx + 1u);
            const bool has_children = nd.first_child != INLAY_UI_NONE && nd.first_child < s->tree.node_count;
            const bool collapsed = has_children && is_path_collapsed(stg, path_id);

            // Queue next sibling first (LIFO) so it visits after our subtree
            if (nd.next_sibling != INLAY_UI_NONE && nd.next_sibling < s->tree.node_count && sp < 128u) {
                stack[sp++] = {nd.next_sibling, cur.depth};
            }
            if (has_children && !collapsed && sp < 128u && cur.depth < 64u) {
                stack[sp++] = {nd.first_child, uint16_t(cur.depth + 1u)};
            }

            ++emitted;
            const uint32_t eid = get_drawn_id(stg, cur.idx);
            const uint32_t parent = meta.parents ? meta.parents[cur.idx] : INLAY_UI_NONE;
            const bool inline_label = !eid && parent != INLAY_UI_NONE && get_drawn_id(stg, parent) &&
                (s->tree.nodes[parent].kind == INLAY_UI_BUTTON || s->tree.nodes[parent].kind == INLAY_UI_BADGE) &&
                inlay_ui_plain_label(s, cur.idx);
            const bool mounted = eid != 0u || inline_label;
            EtchRect nb = {};
            const bool has_rect = eid && resolve_node_rect(eid, &nb, nullptr);
            if (!has_rect && eid) nb = etch_element_bounds(eid);

            const uint32_t row_id = etch_id_index(ins_base, 0x30000u + cur.idx);
            const uint32_t tog_id = etch_id_index(ins_base, 0x50000u + cur.idx);
            const bool selected = (stg->inspector_selected_node == cur.idx);
            const bool hovered = etch_hovered(row_id);
            if (hovered) {
                next_hovered = cur.idx;
                etch_set_cursor(ETCH_CURSOR_HAND);
            }

            const float indent_px = float(cur.depth > 10u ? 10u : cur.depth) * 12.f;
            auto row = etch_box_desc_default();
            row.id = row_id;
            row.axis = ETCH_AXIS_ROW;
            row.width = etch_sizing_grow(0.f, 0.f);
            row.height = etch_sizing_fixed(22.f);
            row.align_y = ETCH_ALIGN_Y_CENTER;
            row.padding = {4.f + indent_px, 12.f, 0.f, 0.f};
            row.gap = 4.f;
            row.radius = etch_corners_all(3.f);
            if (selected) {
                row.background = sel_bg;
                row.border_sides = {2.f, 0.f, 0.f, 0.f};
                row.border_color = theme.accent;
            } else {
                row.hover_background = theme.surface_subtle_hover;
            }
            etch_begin_box(&row);

            // Left shrinking group: disclosure + <Tag> + "snippet"
            auto lgrp = etch_box_desc_default();
            lgrp.axis = ETCH_AXIS_ROW;
            lgrp.width = etch_sizing_grow(0.f, 0.f);
            lgrp.height = etch_sizing_grow(0.f, 0.f);
            lgrp.align_y = ETCH_ALIGN_Y_CENTER;
            lgrp.shrink_width = true;
            lgrp.clip_children = true;
            lgrp.gap = 4.f;
            etch_begin_box(&lgrp);

            bool tog_clicked = false;
            if (has_children) {
                auto tb = etch_box_desc_default();
                tb.id = tog_id;
                tb.width = etch_sizing_fixed(14.f);
                tb.height = etch_sizing_fixed(18.f);
                tb.flex_shrink = 0.f;
                tb.align_x = ETCH_ALIGN_X_CENTER;
                tb.align_y = ETCH_ALIGN_Y_CENTER;
                tb.radius = etch_corners_all(2.f);
                tb.hover_background = theme.surface_hover;
                if (etch_hovered(tog_id)) etch_set_cursor(ETCH_CURSOR_HAND);
                etch_begin_box(&tb);
                auto gt = etch_text_desc_default();
                gt.font_size_px = 10.f;
                gt.color = theme.text_muted;
                gt.wrap = false;
                etch_text(collapsed ? ETCH_STR_LIT("\xE2\x96\xB8") : ETCH_STR_LIT("\xE2\x96\xBE"), &gt);
                etch_end_box();
                if (etch_clicked(tog_id)) {
                    tog_clicked = true;
                    toggle_path_collapsed(stg, path_id);
                    etch_request_redraw(s->etch);
                }
            } else {
                auto leaf_sp = etch_box_desc_default();
                leaf_sp.width = etch_sizing_fixed(14.f);
                leaf_sp.height = etch_sizing_fixed(1.f);
                leaf_sp.flex_shrink = 0.f;
                etch_box(&leaf_sp);
            }

            char tag_buf[40] = {};
            const int tn = std::snprintf(tag_buf, sizeof(tag_buf), "<%s>", node_tag_name(nd.kind, st));
            auto tt = etch_text_desc_default();
            tt.font_id = uint16_t(ETCH_FONT_MONO);
            tt.font_size_px = 11.f;
            tt.color = mounted ? tag_col : tag_dim;
            tt.wrap = false;
            etch_text(fmt_arena(s->etch, tag_buf, tn), &tt);

            if (nd.text.length > 0u) {
                const EtchStr snip = truncate_snippet(s->etch, nd.text, 18u);
                if (snip.length > 0u) {
                    char qbuf[104] = {};
                    const int qn = std::snprintf(qbuf, sizeof(qbuf), "\"%.*s\"",
                                                 int(snip.length), snip.chars);
                    auto stxt = etch_text_desc_default();
                    stxt.font_id = uint16_t(ETCH_FONT_SANS);
                    stxt.font_size_px = 11.f;
                    stxt.color = mounted ? theme.text_secondary : theme.text_disabled;
                    stxt.wrap = false;
                    stxt.ellipsis = true;
                    etch_text(fmt_arena(s->etch, qbuf, qn), &stxt);
                }
            }
            etch_end_box(); // lgrp

            // Right-aligned tabular W×H
            char dim_buf[32] = {};
            int dn = 0;
            if (mounted && (nb.w > 0.f || nb.h > 0.f)) {
                dn = std::snprintf(dim_buf, sizeof(dim_buf), "%.0f\xC3\x97%.0f",
                                   double(std::round(nb.w)), double(std::round(nb.h)));
            } else if (inline_label) {
                dn = std::snprintf(dim_buf, sizeof(dim_buf), "inline");
            } else if (!mounted) {
                dn = std::snprintf(dim_buf, sizeof(dim_buf), "hidden");
            }
            if (dn > 0) {
                auto rbox = etch_box_desc_default();
                rbox.width = etch_sizing_fit(0.f, 0.f);
                rbox.height = etch_sizing_fit(0.f, 0.f);
                rbox.flex_shrink = 0.f;
                etch_begin_box(&rbox);
                auto dt = etch_text_desc_default();
                dt.font_id = uint16_t(ETCH_FONT_MONO);
                dt.font_size_px = 10.f;
                dt.opentype_flags = ETCH_OT_TABULAR_NUMS;
                dt.color = mounted ? theme.text_muted : theme.text_disabled;
                dt.wrap = false;
                etch_text(fmt_arena(s->etch, dim_buf, dn), &dt);
                etch_end_box();
            }

            etch_end_box(); // row

            if (!tog_clicked && etch_clicked(row_id)) {
                if (stg->inspector_selected_node != cur.idx) {
                    stg->inspector_selected_node = inline_label ? parent : cur.idx;
                    etch_request_redraw(s->etch);
                }
            }
        }
        if (sp > 0u) {
            auto more = etch_text_desc_default();
            more.font_size_px = 10.5f;
            more.color = theme.text_muted;
            etch_text(ETCH_STR_LIT("  ... (tree capped at 512 visible rows)"), &more);
        }
    }
    etch_end_box(); // tree_box

    if (stg->inspector_hovered_node != next_hovered) {
        stg->inspector_hovered_node = next_hovered;
        etch_request_redraw(s->etch);
    }

    // Lower inspector detail pane (grows comfortably up to 356px so Box Model + all Computed rows fit cleanly)
    auto detail = etch_box_desc_default();
    detail.id = etch_id_index(ins_base, 0x2002u);
    detail.axis = ETCH_AXIS_COL;
    detail.width = etch_sizing_grow(0.f, 0.f);
    detail.height = etch_sizing_grow(180.f, 356.f);
    detail.scroll_y = true;
    detail.clip_children = true;
    detail.show_scrollbar = true;
    detail.background = theme.bg_elevated;
    detail.border_sides = {0.f, 0.f, 1.f, 0.f};
    detail.border_color = theme.border_line;
    detail.padding = {10.f, 14.f, 8.f, 8.f};
    detail.gap = 5.f;
    etch_begin_box(&detail);

    const uint32_t sel = stg->inspector_selected_node;
    if (sel == INLAY_UI_NONE || sel >= s->tree.node_count) {
        auto empty = etch_box_desc_default();
        empty.axis = ETCH_AXIS_COL;
        empty.width = etch_sizing_grow(0.f, 0.f);
        empty.height = etch_sizing_grow(0.f, 0.f);
        empty.shrink_width = true;
        empty.align_x = ETCH_ALIGN_X_CENTER;
        empty.justify = ETCH_JUSTIFY_CENTER;
        etch_begin_box(&empty);
        auto et = etch_text_desc_default();
        et.font_size_px = 11.5f;
        et.color = theme.text_muted;
        et.wrap = true;
        etch_text(ETCH_STR_LIT("Select a node to inspect layout & styles"), &et);
        etch_end_box();
    } else {
        const auto& nd = s->tree.nodes[sel];
        const auto& st = s->tree.styles[sel];
        const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);
        const uint32_t eid = get_drawn_id(stg, sel);
        EtchRect nb = {}, visible = {};
        const bool has_bounds = eid != 0u && (resolve_node_rect(eid, &nb, &visible) || (nb.w > 0.f || nb.h > 0.f));
        const EtchPadding pad = effective_padding(s, sel);
        const EtchPadding mar = effective_margin(cold);
        const EtchPadding brd = bare_input(s, sel) && !(st.flags & NfHasBorderWidth)
            ? EtchPadding{} : effective_border_sides(nd.kind, st, cold);

        char hdr_meta[48] = {};
        const int hmn = std::snprintf(hdr_meta, sizeof(hdr_meta), "<%s> #%u",
                                      node_tag_name(nd.kind, st), sel);
        draw_section_label(ETCH_STR_LIT("BOX MODEL"), theme, fmt_arena(s->etch, hdr_meta, hmn));

        // Concentric Box-Model Diagram
        auto bm_box = etch_box_desc_default();
        bm_box.width = etch_sizing_grow(0.f, 0.f);
        bm_box.height = etch_sizing_fixed(122.f);
        bm_box.flex_shrink = 0.f;
        etch_begin_box(&bm_box);
        if (auto* payload = static_cast<BoxModelDiagramPayload*>(
                etch_frame_arena_alloc(s->etch, sizeof(BoxModelDiagramPayload), alignof(BoxModelDiagramPayload)))) {
            const float cw = std::fmax(0.f, nb.w - pad.left - pad.right - brd.left - brd.right);
            const float ch = std::fmax(0.f, nb.h - pad.top - pad.bottom - brd.top - brd.bottom);
            *payload = {mar, brd, pad, cw, ch, has_bounds, dark, theme.text_primary, theme.text_muted};
            etch_draw_after_layout(draw_box_model_diagram_cb, payload, false);
        }
        etch_end_box();

        draw_section_label(ETCH_STR_LIT("COMPUTED"), theme);

        // 1. Tag / Kind
        char buf[128] = {};
        int n = std::snprintf(buf, sizeof(buf), "%s (INLAY_UI_%s)",
                              node_tag_name(nd.kind, st), node_kind_enum_name(nd.kind));
        draw_kv_row(ETCH_STR_LIT("Tag / Kind"), fmt_arena(s->etch, buf, n), theme);

        // 2. Etch ID
        if (eid != 0u) {
            n = std::snprintf(buf, sizeof(buf), "0x%08X (node 0x%08X)", eid, nd.id);
        } else {
            n = std::snprintf(buf, sizeof(buf), "unmounted (node 0x%08X)", nd.id);
        }
        draw_kv_row(ETCH_STR_LIT("Etch ID"), fmt_arena(s->etch, buf, n), theme);

        // 3. Bounds
        if (has_bounds) {
            n = std::snprintf(buf, sizeof(buf), "%.0f, %.0f  \xC2\xB7  %.0f \xC3\x97 %.0f",
                              double(std::round(nb.x)), double(std::round(nb.y)),
                              double(std::round(nb.w)), double(std::round(nb.h)));
        } else {
            n = std::snprintf(buf, sizeof(buf), "\xE2\x80\x94");
        }
        draw_kv_row(ETCH_STR_LIT("Bounds"), fmt_arena(s->etch, buf, n), theme);

        if (has_bounds) {
            const bool clipped = visible.w + .01f < nb.w || visible.h + .01f < nb.h;
            n = std::snprintf(buf, sizeof(buf), "%.0f x %.0f%s", double(visible.w), double(visible.h),
                              clipped ? " (clipped)" : "");
            draw_kv_row(ETCH_STR_LIT("Visible area"), fmt_arena(s->etch, buf, n), theme);
            if (clipped && meta.parents) {
                // Report the nearest *declared* clipping surface crossing the
                // selection. Sibling occlusion needs a separate hit test.
                for (uint32_t p = meta.parents[sel]; p < s->tree.node_count; p = meta.parents[p]) {
                    const auto& ancestor = s->tree.styles[p];
                    if (!(ancestor.flags & (NfClipChildren | NfScrollX | NfScrollY)) &&
                        s->tree.nodes[p].kind != INLAY_UI_SCROLL) continue;
                    EtchRect r{};
                    resolve_node_rect(get_drawn_id(stg, p), &r, nullptr);
                    if (r.w <= 0 || r.h <= 0) continue;
                    const float dx = std::fmax(0.f, std::fmax(r.x - nb.x, nb.x + nb.w - r.x - r.w));
                    const float dy = std::fmax(0.f, std::fmax(r.y - nb.y, nb.y + nb.h - r.y - r.h));
                    if (dx <= .01f && dy <= .01f) continue;
                    n = std::snprintf(buf, sizeof(buf), "#%u %s  x:%.0f y:%.0f", p,
                                      node_tag_name(s->tree.nodes[p].kind, ancestor), double(dx), double(dy));
                    draw_kv_row(ETCH_STR_LIT("Clip ancestor"), fmt_arena(s->etch, buf, n), theme);
                    break;
                }
            }
            if (const auto top = etch_topmost_hovered_id()) {
                n = std::snprintf(buf, sizeof(buf), "0x%08X%s", top, top == eid ? " (this node)" : "");
                draw_kv_row(ETCH_STR_LIT("Pointer target"), fmt_arena(s->etch, buf, n), theme);
            }
        }
        const auto focus = etch_focused_id();
        if (focus) {
            n = std::snprintf(buf, sizeof(buf), "0x%08X%s", focus, focus == eid ? " (this node)" : "");
            draw_kv_row(ETCH_STR_LIT("Keyboard focus"), fmt_arena(s->etch, buf, n), theme);
        }
        if (meta.parents && meta.parents[sel] < s->tree.node_count) {
            const uint32_t parent_index = meta.parents[sel];
            const auto& parent_style = s->tree.styles[parent_index];
            n = std::snprintf(buf, sizeof(buf), "#%u %s / %s", parent_index,
                              node_tag_name(s->tree.nodes[parent_index].kind, parent_style),
                              (parent_style.flags & NfColumn) ? "column" : "row");
            draw_kv_row(ETCH_STR_LIT("Parent layout"), fmt_arena(s->etch, buf, n), theme);
        }

        // 4. Sizing
        char sw_s[48] = {}, sh_s[48] = {};
        format_sizing_axis(st, cold, false, sw_s, sizeof(sw_s));
        const bool control = inlay_ui_has_control_size(nd.kind);
        const bool selector = nd.kind == INLAY_UI_SELECT || nd.kind == INLAY_UI_COMBOBOX;
        const auto metrics = control ? inlay_ui_control_metrics(s, st) : EtchControlMetrics{};
        if (control && !(st.flags2 & Nf2HExplicit))
            std::snprintf(sh_s, sizeof(sh_s), "Auto(%.0f)",
                double(nd.kind == INLAY_UI_SLIDER && (st.flags & NfColumn) ? metrics.height * 5.f : metrics.height));
        else format_sizing_axis(st, cold, true, sh_s, sizeof(sh_s));
        n = std::snprintf(buf, sizeof(buf), "W: %s  H: %s", sw_s, sh_s);
        draw_kv_row(ETCH_STR_LIT("Sizing"), fmt_arena(s->etch, buf, n), theme);

        // 5. Flex / Gap
        const char* axis_s = (st.flags & NfColumn) ? "col" : "row";
        const float gap_v = (st.flags & NfHasGap) ? st.gap :
            (nd.kind == INLAY_UI_BUTTON || selector || nd.kind == INLAY_UI_CHECKBOX || nd.kind == INLAY_UI_TOGGLE) ? metrics.gap :
            nd.kind == INLAY_UI_CARD ? 10.f : 0.f;
        if (cold && cold->grid_cols > 0u) {
            n = std::snprintf(buf, sizeof(buf), "grid(%uc) \xC2\xB7 gap %.0f",
                              unsigned(cold->grid_cols), double(gap_v));
        } else if ((st.flags & NfHasFlexGrow) && st.flex_grow > 0.f) {
            n = std::snprintf(buf, sizeof(buf), "%s \xC2\xB7 gap %.0f \xC2\xB7 grow %.1f",
                              axis_s, double(gap_v), double(st.flex_grow));
        } else {
            n = std::snprintf(buf, sizeof(buf), "%s \xC2\xB7 gap %.0f \xC2\xB7 shrink %.0f",
                              axis_s, double(gap_v), double(st.flex_shrink));
        }
        draw_kv_row(ETCH_STR_LIT("Flex / Gap"), fmt_arena(s->etch, buf, n), theme);

        // 6. Background (with 10x10 swatch + token name or hex)
        const bool disabled_button = nd.kind == INLAY_UI_BUTTON && (st.flags & NfDisabled);
        const ColorRef eff_bg = disabled_button ? ColorRef{} : inlay_ui_eff_bg(st, cold, dark);
        EtchColor resolved_bg = etch_color_transparent();
        bool has_bg = false;
        EtchBoxDesc button_shell{};
        EtchColor ink = nd.kind == INLAY_UI_INPUT
            ? ((st.flags & NfDisabled) ? theme.text_disabled : theme.text_body) : theme.text_primary;
        if (nd.kind == INLAY_UI_BUTTON) {
            auto button = etch_button_desc_default();
            button.variant = static_cast<EtchButtonVariant>(st.button_variant);
            button.disabled = (st.flags & NfDisabled) != 0u;
            ink = etch_button_base_init(&button_shell, sizeof(button_shell), &button,
                inlay_ui_resolve_color(eff_bg, theme, etch_color_theme_auto()));
            resolved_bg = button_shell.background;
            has_bg = true;
        } else if (eff_bg.set) {
            resolved_bg = inlay_ui_resolve_color(eff_bg, theme, etch_color_transparent());
            has_bg = true;
        } else if (nd.kind == INLAY_UI_INPUT && !bare_input(s, sel)) {
            resolved_bg = (st.flags & NfDisabled) ? theme.surface_disabled : theme.bg_input;
            has_bg = true;
        } else if (selector) {
            resolved_bg = (st.flags & NfDisabled) ? theme.surface_disabled : theme.surface_control;
            has_bg = true;
        } else if (nd.kind == INLAY_UI_CARD) {
            resolved_bg = theme.bg_elevated;
            has_bg = true;
        } else if (nd.kind == INLAY_UI_POPOVER) {
            resolved_bg = theme.bg_popup;
            has_bg = true;
        }
        format_color_label(eff_bg.set ? eff_bg : (nd.kind == INLAY_UI_CARD ? inlay_color_ref_token(TokBgElevated) : ColorRef{}),
                           resolved_bg, has_bg, buf, sizeof(buf));
        draw_kv_row(ETCH_STR_LIT("Background"), fmt_arena(s->etch, buf, int(std::strlen(buf))),
                    theme, has_bg && resolved_bg.a > 0u, resolved_bg);

        // 7. Border / Radius
        const EtchCorners rad = inlay_ui_resolve_corners(st, cold, theme,
            nd.kind == INLAY_UI_CARD ? theme.radius_panel_px :
            (nd.kind == INLAY_UI_BUTTON || selector) ? theme.radius_control_px :
            nd.kind == INLAY_UI_INPUT ? theme.radius_input_px : 0.f);
        const ColorRef eff_bc = inlay_ui_eff_border(st, cold, dark);
        const bool default_subtle_border = !eff_bc.set &&
            (nd.kind == INLAY_UI_CARD || nd.kind == INLAY_UI_POPOVER || nd.kind == INLAY_UI_BADGE ||
             nd.kind == INLAY_UI_CODE_EDITOR);
        const EtchColor resolved_bc = eff_bc.set
            ? inlay_ui_resolve_color(eff_bc, theme, theme.border_subtle)
            : nd.kind == INLAY_UI_BUTTON ? button_shell.border_color
            : selector ? theme.border_control : (nd.kind == INLAY_UI_INPUT ? theme.border_input : theme.border_subtle);
        const float max_bw = std::fmax(std::fmax(brd.left, brd.right), std::fmax(brd.top, brd.bottom));
        if (max_bw > 0.f) {
            const char* btok = eff_bc.set
                ? theme_token_name(eff_bc.token)
                : (default_subtle_border ? "TokBorderSubtle" : (nd.kind == INLAY_UI_INPUT ? "TokBorderInput" : nullptr));
            if (btok) {
                n = std::snprintf(buf, sizeof(buf), "%.1fpx %s \xC2\xB7 r %.0f",
                                  double(max_bw), btok, double(rad.tl));
            } else if (resolved_bc.a < 255u) {
                n = std::snprintf(buf, sizeof(buf), "%.1fpx #%02X%02X%02X/%u%% \xC2\xB7 r %.0f",
                                  double(max_bw), resolved_bc.r, resolved_bc.g, resolved_bc.b,
                                  unsigned(std::round(double(resolved_bc.a) * 100.0 / 255.0)),
                                  double(rad.tl));
            } else {
                n = std::snprintf(buf, sizeof(buf), "%.1fpx #%02X%02X%02X \xC2\xB7 r %.0f",
                                  double(max_bw), resolved_bc.r, resolved_bc.g, resolved_bc.b, double(rad.tl));
            }
        } else if (rad.tl > 0.f || rad.tr > 0.f || rad.br > 0.f || rad.bl > 0.f) {
            n = std::snprintf(buf, sizeof(buf), "none \xC2\xB7 r %.0f", double(rad.tl));
        } else {
            n = std::snprintf(buf, sizeof(buf), "none");
        }
        draw_kv_row(ETCH_STR_LIT("Border / Rad"), fmt_arena(s->etch, buf, n),
                    theme, max_bw > 0.f && resolved_bc.a > 0u, resolved_bc);

        // 8. Typography
        const uint16_t fid = (st.flags & NfHasFontId) ? st.font_id : uint16_t(ETCH_FONT_SANS);
        const ColorRef eff_fg = inlay_ui_eff_text(st, cold, dark);
        const bool custom_ink = eff_fg.set && !disabled_button;
        const EtchColor resolved_fg = custom_ink ? inlay_ui_resolve_color(eff_fg, theme, ink) : ink;
        const float font_px = control && !(st.flags & NfHasSize) ? metrics.font : st.font_size;
        if (custom_ink || control) {
            char fg_s[64] = {};
            format_color_label(custom_ink ? eff_fg : ColorRef{}, resolved_fg, true, fg_s, sizeof(fg_s));
            n = std::snprintf(buf, sizeof(buf), "%.0fpx %s \xC2\xB7 %s",
                              double(font_px), font_slot_name(fid), fg_s);
        } else {
            n = std::snprintf(buf, sizeof(buf), "%.0fpx %s", double(font_px), font_slot_name(fid));
        }
        draw_kv_row(ETCH_STR_LIT("Typography"), fmt_arena(s->etch, buf, n), theme, custom_ink || control, resolved_fg);

        // 9. Flags
        buf[0] = '\0';
        size_t flen = 0u;
        auto add_flag = [&](const char* f) noexcept {
            const size_t nlen = std::strlen(f);
            if (flen > 0u && flen + 2u < sizeof(buf)) {
                buf[flen++] = ',';
                buf[flen++] = ' ';
            }
            if (flen + nlen < sizeof(buf)) {
                std::memcpy(buf + flen, f, nlen);
                flen += nlen;
                buf[flen] = '\0';
            }
        };
        if (st.flags3 & Nf3Hidden) add_flag("hidden");
        if (st.flags3 & Nf3ClassHidden) add_flag("hidden (cls)");
        if (st.flags & NfClickable) add_flag("clickable");
        if (st.flags & NfDisabled) add_flag("disabled");
        if (st.flags & NfChecked) add_flag("checked");
        if (st.flags & NfOpen) add_flag("open");
        if (st.flags & NfScrollY) add_flag("scrollY");
        if (st.flags & NfScrollX) add_flag("scrollX");
        if (st.flags & NfClipChildren) add_flag("clip");
        if (st.flags & NfAnimateLayout) add_flag("animLayout");
        if (st.flags3 & Nf3AnimateChildren) add_flag("animChildren");
        if (cold) {
            if (cold->backdrop_blur > 0.f) add_flag("blur");
            if (cold->cflags & CfHasTransition) add_flag("transition");
            if (cold->cflags & CfHasTransform) add_flag("transform");
            if ((cold->cflags & CfHasElevation) && cold->elevation != ETCH_ELEVATION_NONE) add_flag("elevation");
            if ((cold->cflags & CfHasAttachTo) && cold->attach_to != ETCH_ATTACH_NONE) add_flag("floating");
            if (cold->shadow_count > 0u) add_flag("shadow");
            if (cold->gradient_idx != INLAY_UI_NONE) add_flag("gradient");
        }
        if (flen == 0u) add_flag("none");
        draw_kv_row(ETCH_STR_LIT("Flags"), fmt_arena(s->etch, buf, int(flen)), theme);
    }
    etch_end_box(); // detail
}

void render_state_tab(InlaySurface* s, const EtchTheme& theme, uint32_t ins_base) {
    const EtchStr raw_json = inlay_surface_state_json(s);

    // Header bar
    auto hdr = etch_box_desc_default();
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_grow(0.f, 0.f);
    hdr.height = etch_sizing_fixed(30.f);
    hdr.flex_shrink = 0.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.padding = etch_padding_xy(10.f, 0.f);
    hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
    hdr.border_color = theme.border_subtle;
    etch_begin_box(&hdr);

    char sz_buf[48] = {};
    int sn = 0;
    if (raw_json.length >= 1024u) {
        sn = std::snprintf(sz_buf, sizeof(sz_buf), "%.1f KiB (%u B)",
                           double(raw_json.length) / 1024.0, raw_json.length);
    } else {
        sn = std::snprintf(sz_buf, sizeof(sz_buf), "%u bytes", raw_json.length);
    }
    auto st = etch_text_desc_default();
    st.font_id = uint16_t(ETCH_FONT_MONO);
    st.font_size_px = 11.f;
    st.opentype_flags = ETCH_OT_TABULAR_NUMS;
    st.color = theme.text_muted;
    st.wrap = false;
    etch_text(fmt_arena(s->etch, sz_buf, sn), &st);

    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0.f, 0.f);
    sp.height = etch_sizing_fixed(1.f);
    etch_box(&sp);

    const uint32_t copy_id = etch_id_index(ins_base, 0x4101u);
    if (inspector_action(copy_id, ETCH_STR_LIT("Copy JSON"))) {
        if (s->state && s->state_size > 0u) {
            etch_set_clipboard_text(s->state);
        } else {
            etch_set_clipboard_text("{}");
        }
    }
    etch_end_box(); // hdr

    // Scrollable pretty JSON view
    auto body = etch_box_desc_default();
    body.id = etch_id_index(ins_base, 0x4102u);
    body.axis = ETCH_AXIS_COL;
    body.width = etch_sizing_grow(0.f, 0.f);
    body.height = etch_sizing_grow(0.f, 0.f);
    body.scroll_y = true;
    body.clip_children = true;
    body.show_scrollbar = true;
    body.padding = etch_padding_xy(10.f, 8.f);
    etch_begin_box(&body);

    const EtchStr pretty = pretty_format_json(s->etch, raw_json);
    auto jt = etch_text_desc_default();
    jt.id = etch_id_index(ins_base, 0x4103u);
    jt.font_id = uint16_t(ETCH_FONT_MONO);
    jt.font_size_px = 11.5f;
    jt.line_height_px = 16.5f;
    jt.color = theme.text_code.a ? theme.text_code : theme.text_primary;
    jt.wrap = true;
    jt.selectable = true;
    etch_text(pretty, &jt);

    etch_end_box();
}

void render_console_tab(InlaySurface* s, const EtchTheme& theme, bool dark, uint32_t ins_base) {
    auto* stg = ext(s);
    const char* err_msg = s->stats.has_error || stg->reload_error ? s->error : nullptr;
    if (err_msg && err_msg[0] != '\0') {
        auto banner = etch_box_desc_default();
        banner.axis = ETCH_AXIS_COL;
        banner.width = etch_sizing_grow(0.f, 0.f);
        banner.height = etch_sizing_fit(0.f, 0.f);
        banner.flex_shrink = 0.f;
        banner.margin = {8.f, 8.f, 8.f, 0.f};
        banner.padding = etch_padding_xy(10.f, 7.f);
        banner.gap = 3.f;
        banner.background = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 30u : 18u);
        banner.border_width = 1.f;
        banner.border_color = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 115u : 90u);
        banner.radius = etch_corners_all(4.f);
        etch_begin_box(&banner);

        auto etitle = etch_text_desc_default();
        etitle.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
        etitle.font_size_px = 11.f;
        etitle.color = dark ? etch_color_blend_over(theme.danger, etch_color_white(75u)) : theme.danger;
        etitle.wrap = false;
        etch_text(s->stats.has_error ? ETCH_STR_LIT("Surface Error") : ETCH_STR_LIT("HMR Reload Error"), &etitle);

        auto emsg = etch_text_desc_default();
        emsg.font_id = uint16_t(ETCH_FONT_MONO);
        emsg.font_size_px = 11.f;
        emsg.line_height_px = 15.f;
        emsg.color = theme.text_primary;
        emsg.wrap = true;
        etch_text(inlay_ui_frame_text(s, {err_msg, static_cast<uint32_t>(std::strlen(err_msg)), false}), &emsg);
        etch_end_box();
    }

    // Header bar
    auto hdr = etch_box_desc_default();
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_grow(0.f, 0.f);
    hdr.height = etch_sizing_fixed(30.f);
    hdr.flex_shrink = 0.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.padding = etch_padding_xy(10.f, 0.f);
    hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
    hdr.border_color = theme.border_subtle;
    etch_begin_box(&hdr);

    char cnt_buf[32] = {};
    const int cn = std::snprintf(cnt_buf, sizeof(cnt_buf), "%u %s",
                                 stg->inspector_console_count,
                                 stg->inspector_console_count == 1u ? "entry" : "entries");
    auto ct = etch_text_desc_default();
    ct.font_id = uint16_t(ETCH_FONT_MONO);
    ct.font_size_px = 11.f;
    ct.opentype_flags = ETCH_OT_TABULAR_NUMS;
    ct.color = theme.text_muted;
    ct.wrap = false;
    etch_text(fmt_arena(s->etch, cnt_buf, cn), &ct);

    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0.f, 0.f);
    sp.height = etch_sizing_fixed(1.f);
    etch_box(&sp);

    const uint32_t clr_id = etch_id_index(ins_base, 0x4201u);
    if (inspector_action(clr_id, ETCH_STR_LIT("Clear"))) {
        inlay_ui_inspector_clear_console(s);
        etch_request_redraw(s->etch);
    }
    etch_end_box(); // hdr

    // Scrollable entries list
    auto list = etch_box_desc_default();
    list.id = etch_id_index(ins_base, 0x4202u);
    list.axis = ETCH_AXIS_COL;
    list.width = etch_sizing_grow(0.f, 0.f);
    list.height = etch_sizing_grow(0.f, 0.f);
    list.scroll_y = true;
    list.clip_children = true;
    list.show_scrollbar = true;
    list.padding = etch_padding_xy(8.f, 6.f);
    list.gap = 4.f;
    etch_begin_box(&list);

    if (stg->inspector_console_count == 0u) {
        auto empty = etch_text_desc_default();
        empty.font_size_px = 11.5f;
        empty.color = theme.text_muted;
        empty.wrap = true;
        etch_text(ETCH_STR_LIT("No console messages recorded."), &empty);
    } else {
        const uint32_t start = (stg->inspector_console_count == kInspectorConsoleCap)
            ? stg->inspector_console_head
            : 0u;
        for (uint32_t i = 0u; i < stg->inspector_console_count; ++i) {
            const uint32_t slot = (start + i) % kInspectorConsoleCap;
            const auto& entry = stg->inspector_console[slot];

            const char* badge_txt = "INF";
            EtchColor badge_col = theme.accent;
            EtchColor row_bg = etch_color_transparent();
            if (entry.level == INLAY_CONSOLE_DEBUG) {
                badge_txt = "DBG";
                badge_col = theme.text_muted;
            } else if (entry.level == INLAY_CONSOLE_WARN) {
                badge_txt = "WRN";
                badge_col = theme.warning;
                row_bg = etch_rgba8(theme.warning.r, theme.warning.g, theme.warning.b, dark ? 20u : 16u);
            } else if (entry.level == INLAY_CONSOLE_ERROR) {
                badge_txt = "ERR";
                badge_col = theme.danger;
                row_bg = etch_rgba8(theme.danger.r, theme.danger.g, theme.danger.b, dark ? 24u : 16u);
            }

            auto row = etch_box_desc_default();
            row.axis = ETCH_AXIS_ROW;
            row.width = etch_sizing_grow(0.f, 0.f);
            row.height = etch_sizing_fit(0.f, 0.f);
            row.align_y = ETCH_ALIGN_Y_TOP;
            row.padding = etch_padding_xy(6.f, 4.f);
            row.gap = 6.f;
            row.radius = etch_corners_all(3.f);
            row.background = row_bg;
            row.border_sides = {0.f, 0.f, 0.f, 1.f};
            row.border_color = etch_rgba8(theme.border_subtle.r, theme.border_subtle.g, theme.border_subtle.b,
                                          dark ? 110u : 150u);
            etch_begin_box(&row);

            auto badge = etch_box_desc_default();
            badge.width = etch_sizing_fixed(30.f);
            badge.height = etch_sizing_fixed(16.f);
            badge.flex_shrink = 0.f;
            badge.align_x = ETCH_ALIGN_X_CENTER;
            badge.align_y = ETCH_ALIGN_Y_CENTER;
            badge.background = etch_rgba8(badge_col.r, badge_col.g, badge_col.b, dark ? 34u : 22u);
            badge.border_width = 1.f;
            badge.border_color = etch_rgba8(badge_col.r, badge_col.g, badge_col.b, dark ? 86u : 72u);
            badge.radius = etch_corners_all(3.f);
            etch_begin_box(&badge);
            auto btxt = etch_text_desc_default();
            btxt.font_id = uint16_t(ETCH_FONT_MONO);
            btxt.font_size_px = 9.5f;
            btxt.color = dark ? etch_color_blend_over(badge_col, etch_color_white(60u)) : badge_col;
            btxt.wrap = false;
            etch_text(etch_str_n(badge_txt, 3u, true), &btxt);
            etch_end_box();

            auto mwrap = etch_box_desc_default();
            mwrap.width = etch_sizing_grow(0.f, 0.f);
            mwrap.height = etch_sizing_fit(0.f, 0.f);
            mwrap.shrink_width = true;
            etch_begin_box(&mwrap);
            auto mt = etch_text_desc_default();
            mt.font_id = uint16_t(ETCH_FONT_MONO);
            mt.font_size_px = 11.f;
            mt.line_height_px = 15.5f;
            mt.color = theme.text_primary;
            mt.wrap = true;
            etch_text(entry.message && entry.length > 0u
                          ? etch_frame_arena_push_str(s->etch, entry.message, entry.length)
                          : ETCH_STR_LIT("(empty)"),
                      &mt);
            etch_end_box();

            char tk_buf[24] = {};
            const int tn = std::snprintf(tk_buf, sizeof(tk_buf), "#%llu",
                                         static_cast<unsigned long long>(entry.tick));
            auto tkt = etch_text_desc_default();
            tkt.font_id = uint16_t(ETCH_FONT_MONO);
            tkt.font_size_px = 9.5f;
            tkt.opentype_flags = ETCH_OT_TABULAR_NUMS;
            tkt.color = theme.text_disabled;
            tkt.wrap = false;
            etch_text(fmt_arena(s->etch, tk_buf, tn), &tkt);

            etch_end_box(); // row
        }
    }
    etch_end_box(); // list
}

void render_perf_tab(InlaySurface* s, const EtchTheme& theme, bool dark, uint32_t ins_base) {
    const auto* stg = ext(s);
    const InlaySurfaceStats stats = inlay_surface_stats(s);
    const EtchFrameStats fstats = etch_frame_stats(s->etch);

    JSMemoryUsage mem = {};
    if (s->runtime) JS_ComputeMemoryUsage(s->runtime, &mem);

    uint32_t mounted_count = 0u;
    if (stg->node_drawn_ids) {
        const uint32_t lim = s->tree.node_count < stg->node_drawn_cap ? s->tree.node_count : stg->node_drawn_cap;
        for (uint32_t i = 0u; i < lim; ++i) {
            if (stg->node_drawn_ids[i] != 0u) ++mounted_count;
        }
    }

    auto body = etch_box_desc_default();
    body.id = etch_id_index(ins_base, 0x4301u);
    body.axis = ETCH_AXIS_COL;
    body.width = etch_sizing_grow(0.f, 0.f);
    body.height = etch_sizing_grow(0.f, 0.f);
    body.scroll_y = true;
    body.clip_children = true;
    body.show_scrollbar = true;
    body.padding = etch_padding_xy(10.f, 10.f);
    body.gap = 8.f;
    etch_begin_box(&body);

    auto begin_card = [&](EtchStr title) {
        auto card = etch_box_desc_default();
        card.axis = ETCH_AXIS_COL;
        card.width = etch_sizing_grow(0.f, 0.f);
        card.height = etch_sizing_fit(0.f, 0.f);
        card.background = theme.bg_elevated;
        card.border_width = 1.f;
        card.border_color = theme.border_subtle;
        card.radius = etch_corners_all(5.f);
        card.padding = etch_padding_xy(10.f, 8.f);
        card.gap = 4.f;
        etch_begin_box(&card);
        draw_section_label(title, theme);
    };

    char buf[96] = {};
    int n = 0;

    // Section 1: Script & HMR
    begin_card(ETCH_STR_LIT("SCRIPT & HMR"));
    n = std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(stats.js_ticks));
    draw_perf_row(ETCH_STR_LIT("JS Ticks"), fmt_arena(s->etch, buf, n), theme);
    const auto activity = inlay_surface_activity(s);
    n = std::snprintf(buf, sizeof(buf), "%llu / %llu", static_cast<unsigned long long>(activity.event_callbacks),
                      static_cast<unsigned long long>(activity.list_refills));
    draw_perf_row(ETCH_STR_LIT("Callbacks / Refills"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%u", fstats.active_animations);
    draw_perf_row(ETCH_STR_LIT("Active animations"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%.3f ms", stats.last_tick_ms);
    draw_perf_row(ETCH_STR_LIT("Last Tick"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(stats.reloads));
    draw_perf_row(ETCH_STR_LIT("HMR Reloads"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%.3f ms", stats.last_reload_ms);
    draw_perf_row(ETCH_STR_LIT("Engine Reload"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%.3f ms", stats.last_reload_total_ms);
    draw_perf_row(ETCH_STR_LIT("Total I/O + Reload"), fmt_arena(s->etch, buf, n), theme);
    etch_end_box();

    // Section 2: VNode Tree & Memo
    begin_card(ETCH_STR_LIT("VNODES & MEMO"));
    n = std::snprintf(buf, sizeof(buf), "%u / %u", s->tree.node_count, mounted_count);
    draw_perf_row(ETCH_STR_LIT("VNodes (Total / Mounted)"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(s->memo_reused_nodes));
    draw_perf_row(ETCH_STR_LIT("Memo Reused Nodes"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%u", stats.cached_documents);
    draw_perf_row(ETCH_STR_LIT("Cached Documents"), fmt_arena(s->etch, buf, n), theme);
    etch_end_box();

    // Section 3: QuickJS Memory
    begin_card(ETCH_STR_LIT("QUICKJS RUNTIME"));
    n = std::snprintf(buf, sizeof(buf), "%.1f / %.0f KiB",
                      double(mem.memory_used_size) / 1024.0,
                      double(s->desc.memory_limit_bytes) / 1024.0);
    draw_perf_row(ETCH_STR_LIT("Heap Used / Limit"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(mem.obj_count));
    draw_perf_row(ETCH_STR_LIT("JS Objects"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%lld / %lld",
                      static_cast<long long>(mem.str_count),
                      static_cast<long long>(mem.atom_count));
    draw_perf_row(ETCH_STR_LIT("Strings / Atoms"), fmt_arena(s->etch, buf, n), theme);
    etch_end_box();

    // Section 4: Etch Frame
    begin_card(ETCH_STR_LIT("ETCH GPU FRAME"));
    EtchFrameTraceSample last{};
    const uint32_t samples = etch_trace_sample_count(s->etch);
    if (samples && etch_trace_get_sample(s->etch, samples - 1u, &last)) {
        n = std::snprintf(buf, sizeof(buf), "#%llu  flags 0x%X", static_cast<unsigned long long>(last.frame_index),last.reasons);
        draw_perf_row(ETCH_STR_LIT("Redraw"), fmt_arena(s->etch,buf,n),theme);
        n = std::snprintf(buf, sizeof(buf), "%08X / %u",last.source,last.handler);
        draw_perf_row(ETCH_STR_LIT("Source / handler"),fmt_arena(s->etch,buf,n),theme);
        n = std::snprintf(buf, sizeof(buf), "%08X > %08X",last.focus_before,last.focus_after);
        draw_perf_row(ETCH_STR_LIT("Focus"),fmt_arena(s->etch,buf,n),theme);
        n = std::snprintf(buf,sizeof(buf),"%llu (+%u)",static_cast<unsigned long long>(last.state_revision),last.state_writes);
        draw_perf_row(ETCH_STR_LIT("State revision"),fmt_arena(s->etch,buf,n),theme);
        uint32_t shown=0;
        for(uint32_t i=samples;i && shown<4;--i){
            EtchFrameTraceSample item{};
            if(!etch_trace_get_sample(s->etch,i-1,&item) || !(item.callbacks || item.state_writes || item.binding ||
                (item.reasons & (ETCH_REDRAW_TIMER|ETCH_REDRAW_REFILL|ETCH_REDRAW_MEDIA))))continue;
            const char* reason=item.binding?"Signal":item.state_writes?"State":item.callbacks?"Callback":
                (item.reasons & ETCH_REDRAW_REFILL)?"Refill":(item.reasons & ETCH_REDRAW_TIMER)?"Timer":"Media";
            n=std::snprintf(buf,sizeof(buf),"#%llu  h%u  %08X",static_cast<unsigned long long>(item.frame_index),item.handler,
                item.binding?item.binding:item.state_slot?item.state_slot:item.source);
            draw_perf_row({reason,uint32_t(std::strlen(reason)),false},fmt_arena(s->etch,buf,n),theme);
            ++shown;
        }
    }
    n = std::snprintf(buf, sizeof(buf), "%u DCs", fstats.draw_call_count);
    draw_perf_row(ETCH_STR_LIT("Draw Calls"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%u prims", fstats.prim_count);
    draw_perf_row(ETCH_STR_LIT("Primitives"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%.3f ms", fstats.layout_ms);
    draw_perf_row(ETCH_STR_LIT("Layout Time"), fmt_arena(s->etch, buf, n), theme);
    n = std::snprintf(buf, sizeof(buf), "%.1f KiB", double(fstats.arena_used_bytes) / 1024.0);
    draw_perf_row(ETCH_STR_LIT("Frame Arena"), fmt_arena(s->etch, buf, n), theme);
    const EtchColor ok_col = dark ? etch_rgb_hex(0x66D99Au, 255u) : etch_rgb_hex(0x176B40u, 255u);
    draw_perf_row(ETCH_STR_LIT("Idle Status"),
                  fstats.idle_sleeping ? ETCH_STR_LIT("Sleeping (0% CPU)") : ETCH_STR_LIT("Active"),
                  theme, fstats.idle_sleeping ? ok_col : theme.text_secondary);
    etch_end_box();

    etch_end_box(); // body
}

} // namespace

// ============================================================================
// Internal Console Ring Helpers (Called by inlay_ui_bridge.cpp & inlay_ui.cpp)
// ============================================================================

void inlay_ui_inspector_push_console(InlaySurface* s, InlayConsoleLevel level,
                                     const char* msg, uint32_t len) noexcept {
    if (!s) return;
    auto* stg = ext(s);
    constexpr uint32_t kMaxMsgBytes = 2048u;
    uint32_t store_len = len;
    bool truncated = false;
    if (store_len > kMaxMsgBytes) {
        store_len = kMaxMsgBytes;
        // Back up to valid UTF-8 lead boundary
        while (store_len > 0u && (static_cast<uint8_t>(msg[store_len]) & 0xC0u) == 0x80u) {
            --store_len;
        }
        truncated = true;
    }
    const uint32_t alloc_len = store_len + (truncated ? 3u : 0u);
    auto* copy = static_cast<char*>(SDL_malloc(size_t(alloc_len) + 1u));
    if (!copy) return;
    if (store_len > 0u && msg) std::memcpy(copy, msg, store_len);
    if (truncated) {
        copy[store_len + 0u] = '.';
        copy[store_len + 1u] = '.';
        copy[store_len + 2u] = '.';
    }
    copy[alloc_len] = '\0';

    const uint32_t slot = stg->inspector_console_head;
    SDL_free(stg->inspector_console[slot].message);
    stg->inspector_console[slot] = {level, s->stats.js_ticks, s->frame_counter, copy, alloc_len};
    stg->inspector_console_head = (slot + 1u) % kInspectorConsoleCap;
    if (stg->inspector_console_count < kInspectorConsoleCap) {
        ++stg->inspector_console_count;
    }
    if (stg->inspector_open && stg->inspector_tab == 2u && s->etch) {
        etch_request_redraw(s->etch);
    }
}

void inlay_ui_inspector_clear_console(InlaySurface* s) noexcept {
    if (!s) return;
    auto* stg = ext(s);
    for (uint32_t i = 0u; i < kInspectorConsoleCap; ++i) {
        SDL_free(stg->inspector_console[i].message);
        stg->inspector_console[i] = {};
    }
    stg->inspector_console_head = 0u;
    stg->inspector_console_count = 0u;
}

// ============================================================================
// Public C99 Inspector API
// ============================================================================

extern "C" {

INLAY_API void inlay_surface_set_inspector_open(InlaySurface* s, bool open) {
    if (!s) return;
    auto* stg = ext(s);
    if (stg->inspector_open == open) return;
    stg->inspector_open = open;
    if (!open) {
        stg->inspector_pick_mode = false;
        stg->inspector_pick_armed = false;
        stg->inspector_pick_fallback_down = false;
        stg->inspector_pick_down_node = INLAY_UI_NONE;
        stg->inspector_hovered_node = INLAY_UI_NONE;
    } else if (stg->inspector_selected_node >= s->tree.node_count && s->tree.node_count > 0u) {
        stg->inspector_selected_node = 0u;
    }
    if (s->etch) etch_request_redraw(s->etch);
}

INLAY_API bool inlay_surface_inspector_open(const InlaySurface* s) {
    return s ? ext(s)->inspector_open : false;
}

INLAY_API void inlay_surface_set_inspector_pick_mode(InlaySurface* s, bool active) {
    if (!s) return;
    auto* stg = ext(s);
    if (stg->inspector_pick_mode == active) return;
    stg->inspector_pick_mode = active;
    stg->inspector_pick_armed = false;
    stg->inspector_pick_fallback_down = false;
    stg->inspector_pick_down_node = INLAY_UI_NONE;
    if (s->etch) etch_request_redraw(s->etch);
}

INLAY_API bool inlay_surface_inspector_pick_mode(const InlaySurface* s) {
    return s ? ext(s)->inspector_pick_mode : false;
}

INLAY_API void inlay_surface_inspector_select_node(InlaySurface* s, uint32_t node_index) {
    if (!s) return;
    auto* stg = ext(s);
    const uint32_t next = (node_index < s->tree.node_count) ? node_index : INLAY_UI_NONE;
    if (stg->inspector_selected_node == next) return;
    stg->inspector_selected_node = next;
    if (s->etch) etch_request_redraw(s->etch);
}

INLAY_API uint32_t inlay_surface_inspector_selected_node(const InlaySurface* s) {
    if (!s) return UINT32_MAX;
    const uint32_t sel = ext(s)->inspector_selected_node;
    return (sel < s->tree.node_count) ? sel : UINT32_MAX;
}

INLAY_API void inlay_surface_inspector_overlay(InlaySurface* s, float panel_width_px) {
    if (!s || !s->etch || etch_current_context() != s->etch || !etch_frame_in_progress(s->etch)) {
        return;
    }
    auto* stg = ext(s);
    if (!stg->inspector_open && !stg->inspector_pick_mode) return;

    const float panel_w = (!std::isfinite(panel_width_px) || panel_width_px <= 0.f)
        ? 352.f
        : clampf(panel_width_px, 280.f, 640.f);
    const EtchTheme theme = etch_get_theme(s->etch);
    const bool dark = inlay_is_dark_theme(theme);

    if (stg->inspector_selected_node != INLAY_UI_NONE && stg->inspector_selected_node >= s->tree.node_count) {
        stg->inspector_selected_node = s->tree.node_count > 0u ? 0u : INLAY_UI_NONE;
    }

    const uint32_t ins_base = etch_id_index(etch_id("inlay_inspector"),
                                            stg->last_view_id ? stg->last_view_id : 1u);
    const uint32_t drawer_id = etch_id_index(ins_base, 0x1001u);
    const uint32_t pick_capture_id = etch_id_index(ins_base, 0x1002u);

    const NodeTreeMeta meta = build_tree_meta(s);

    // ------------------------------------------------------------------------
    // 1. Live Element Picker & Canvas Capture Shield (z_index = 190)
    // ------------------------------------------------------------------------
    uint32_t pick_hit_idx = INLAY_UI_NONE;
    if (stg->inspector_pick_mode) {
        if (etch_consume_key_pressed(SDLK_ESCAPE, false)) {
            stg->inspector_pick_mode = false;
            stg->inspector_pick_armed = false;
            stg->inspector_pick_fallback_down = false;
            stg->inspector_pick_down_node = INLAY_UI_NONE;
            etch_request_redraw(s->etch);
        } else {
            const EtchVec2 ptr = etch_pointer_pos();
            const EtchRect drawer_r = stg->inspector_open ? etch_element_bounds(drawer_id) : EtchRect{};
            const bool in_drawer = stg->inspector_open &&
                (etch_hovered(drawer_id) || rect_contains(drawer_r, ptr));

            if (!in_drawer && stg->node_drawn_ids && s->tree.node_count > 0u) {
                const uint32_t lim = s->tree.node_count < stg->node_drawn_cap ? s->tree.node_count : stg->node_drawn_cap;
                uint16_t best_depth = 0u;
                float best_area = 1e30f;
                bool found = false;
                for (uint32_t i = 0u; i < lim; ++i) {
                    const uint32_t eid = stg->node_drawn_ids[i];
                    if (eid == 0u) continue;
                    EtchRect vis = {};
                    if (!resolve_node_rect(eid, nullptr, &vis)) continue;
                    if (!rect_contains(vis, ptr)) continue;
                    const uint16_t depth = meta.depths ? meta.depths[i] : 0u;
                    const float area = vis.w * vis.h;
                    if (!found || depth > best_depth || (depth == best_depth && area <= best_area)) {
                        found = true;
                        best_depth = depth;
                        best_area = area;
                        pick_hit_idx = i;
                    }
                }
            }

            // Full-canvas transparent capture box (occludes app buttons; below drawer z=200)
            auto cap = etch_box_desc_default();
            cap.id = pick_capture_id;
            cap.attach_to = ETCH_ATTACH_PARENT;
            cap.anchor_parent = ETCH_ANCHOR_TOP_LEFT;
            cap.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            cap.width = etch_sizing_grow(0.f, 0.f);
            cap.height = etch_sizing_grow(0.f, 0.f);
            cap.z_index = 190;
            cap.pointer_passthrough = false;
            cap.hitbox_behavior = ETCH_HITBOX_BLOCK_MOUSE;
            etch_box(&cap);

            if (!in_drawer && (etch_hovered(pick_capture_id) || pick_hit_idx != INLAY_UI_NONE)) {
                etch_set_cursor(ETCH_CURSOR_CROSSHAIR);
            }

            bool picked_click = etch_clicked(pick_capture_id);
            if (!picked_click && !stg->inspector_pick_armed && !in_drawer) {
                const uint32_t aid = etch_active_id();
                if (aid != 0u && aid != pick_capture_id && aid != drawer_id) {
                    stg->inspector_pick_fallback_down = true;
                    stg->inspector_pick_down_node = pick_hit_idx;
                }
            }
            if (!picked_click && stg->inspector_pick_fallback_down && etch_active_id() == 0u) {
                picked_click = true;
                if (pick_hit_idx == INLAY_UI_NONE) pick_hit_idx = stg->inspector_pick_down_node;
                stg->inspector_pick_fallback_down = false;
                stg->inspector_pick_down_node = INLAY_UI_NONE;
            }
            stg->inspector_pick_armed = true;

            if (picked_click && !in_drawer) {
                if (pick_hit_idx != INLAY_UI_NONE) {
                    stg->inspector_selected_node = pick_hit_idx;
                    stg->inspector_open = true;
                    stg->inspector_tab = 0u;
                    expand_ancestors(stg, meta, pick_hit_idx, s->tree.node_count);
                }
                stg->inspector_pick_mode = false;
                stg->inspector_pick_armed = false;
                stg->inspector_pick_fallback_down = false;
                stg->inspector_pick_down_node = INLAY_UI_NONE;
                etch_request_redraw(s->etch);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 2. Right-Docked Inspector Drawer (z_index = 200)
    // ------------------------------------------------------------------------
    if (stg->inspector_open) {
        auto drawer = etch_box_desc_default();
        drawer.id = drawer_id;
        drawer.attach_to = ETCH_ATTACH_PARENT;
        drawer.anchor_parent = ETCH_ANCHOR_TOP_RIGHT;
        drawer.anchor_element = ETCH_ANCHOR_TOP_RIGHT;
        drawer.z_index = 200;
        drawer.pointer_passthrough = false;
        drawer.hitbox_behavior = ETCH_HITBOX_BLOCK_MOUSE;
        drawer.axis = ETCH_AXIS_COL;
        drawer.width = etch_sizing_fixed(panel_w);
        drawer.height = etch_sizing_grow(0.f, 0.f);
        drawer.clip_children = true;
        drawer.background = etch_rgba8(theme.bg_surface.r, theme.bg_surface.g, theme.bg_surface.b,
                                       dark ? 246u : 250u);
        drawer.backdrop_blur = 12.f;
        drawer.border_sides = {1.f, 0.f, 0.f, 0.f};
        drawer.border_color = theme.border_line;
        drawer.elevation = ETCH_ELEVATION_LG;
        etch_begin_box(&drawer);

        // Header (34px)
        auto hdr = etch_box_desc_default();
        hdr.axis = ETCH_AXIS_ROW;
        hdr.width = etch_sizing_grow(0.f, 0.f);
        hdr.height = etch_sizing_fixed(34.f);
        hdr.flex_shrink = 0.f;
        hdr.align_y = ETCH_ALIGN_Y_CENTER;
        hdr.padding = etch_padding_xy(10.f, 0.f);
        hdr.gap = 8.f;
        hdr.background = theme.bg_chrome;
        hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
        hdr.border_color = theme.border_subtle;
        etch_begin_box(&hdr);

        // Pick toggle button (built-in crosshair icon + ghost styling)
        const uint32_t pick_btn_id = etch_id_index(ins_base, 0x1101u);
        if (inspector_action(pick_btn_id, ETCH_STR_LIT("Pick"),
                stg->inspector_pick_mode ? ETCH_BUTTON_PRIMARY : ETCH_BUTTON_GHOST,
                etch_builtin_icon(s->etch, ETCH_STR_LIT("crosshair")), ETCH_STR_LIT("Pick an element"))) {
            stg->inspector_pick_mode = !stg->inspector_pick_mode;
            stg->inspector_pick_armed = false;
            stg->inspector_pick_fallback_down = false;
            stg->inspector_pick_down_node = INLAY_UI_NONE;
            etch_request_redraw(s->etch);
        }

        // Title
        auto ttl = etch_text_desc_default();
        ttl.font_id = uint16_t(ETCH_FONT_SEMIBOLD);
        ttl.font_size_px = 12.f;
        ttl.color = theme.text_primary;
        ttl.wrap = false;
        etch_text(ETCH_STR_LIT("Inspector"), &ttl);

        // Spacer
        auto hsp = etch_box_desc_default();
        hsp.width = etch_sizing_grow(0.f, 0.f);
        hsp.height = etch_sizing_fixed(1.f);
        etch_box(&hsp);

        // Node count readout
        char nbuf[32] = {};
        const int nn = std::snprintf(nbuf, sizeof(nbuf), "%u %s",
                                     s->tree.node_count, s->tree.node_count == 1u ? "node" : "nodes");
        auto ncnt = etch_text_desc_default();
        ncnt.font_id = uint16_t(ETCH_FONT_MONO);
        ncnt.font_size_px = 10.5f;
        ncnt.opentype_flags = ETCH_OT_TABULAR_NUMS;
        ncnt.color = theme.text_muted;
        ncnt.wrap = false;
        etch_text(fmt_arena(s->etch, nbuf, nn), &ncnt);

        // Close button (crisp built-in vector 'x' icon)
        const uint32_t close_btn_id = etch_id_index(ins_base, 0x1102u);
        const auto close_icon = etch_builtin_icon(s->etch, ETCH_STR_LIT("x"));
        if (inspector_action(close_btn_id, close_icon == ETCH_INVALID_ICON ? ETCH_STR_LIT("×") : EtchStr{},
                             ETCH_BUTTON_GHOST, close_icon, ETCH_STR_LIT("Close inspector"))) {
            stg->inspector_open = false;
            stg->inspector_pick_mode = false;
            stg->inspector_hovered_node = INLAY_UI_NONE;
            etch_request_redraw(s->etch);
        }
        etch_end_box(); // hdr

        // 4 Crisp Tabs: Elements | State | Console | Perf
        auto tab_bar = etch_box_desc_default();
        tab_bar.axis = ETCH_AXIS_ROW;
        tab_bar.width = etch_sizing_grow(0.f, 0.f);
        tab_bar.height = etch_sizing_fixed(30.f);
        tab_bar.flex_shrink = 0.f;
        tab_bar.padding = etch_padding_xy(8.f, 0.f);
        tab_bar.gap = 2.f;
        tab_bar.background = theme.bg_surface;
        tab_bar.border_sides = {0.f, 0.f, 0.f, 1.f};
        tab_bar.border_color = theme.border_subtle;
        etch_begin_box(&tab_bar);

        static constexpr const char* kTabs[4] = {"Elements", "State", "Console", "Perf"};
        const bool has_console_err = s->stats.has_error || stg->reload_error;
        for (uint8_t t = 0u; t < 4u; ++t) {
            const uint32_t tid = etch_id_index(ins_base, 0x1200u + t);
            const bool active = (stg->inspector_tab == t);
            const bool hov = etch_hovered(tid);
            auto tb = etch_box_desc_default();
            tb.id = tid;
            tb.axis = ETCH_AXIS_ROW;
            tb.height = etch_sizing_grow(0.f, 0.f);
            tb.padding = etch_padding_xy(9.f, 0.f);
            tb.gap = 5.f;
            tb.align_x = ETCH_ALIGN_X_CENTER;
            tb.align_y = ETCH_ALIGN_Y_CENTER;
            if (active) {
                tb.border_sides = {0.f, 0.f, 0.f, 2.f};
                tb.border_color = theme.accent;
            } else {
                tb.hover_background = theme.surface_subtle_hover;
            }
            etch_begin_box(&tb);

            auto tl = etch_text_desc_default();
            tl.font_id = uint16_t(active ? ETCH_FONT_SEMIBOLD : ETCH_FONT_SANS);
            tl.font_size_px = 11.5f;
            tl.color = active ? theme.text_primary : etch_color_lerp_oklab(theme.text_muted, theme.text_secondary,
                etch_interaction_feedback(tid, etch_spring_spec_snappy()).hover);
            tl.wrap = false;
            etch_text(etch_str_cstr(kTabs[t]), &tl);

            if (t == 2u && (stg->inspector_console_count > 0u || has_console_err)) {
                auto dot = etch_box_desc_default();
                dot.width = etch_sizing_fixed(5.f);
                dot.height = etch_sizing_fixed(5.f);
                dot.radius = etch_corners_all(2.5f);
                dot.background = has_console_err ? theme.danger : theme.accent;
                etch_box(&dot);
            }
            etch_end_box();

            if (hov) etch_set_cursor(ETCH_CURSOR_HAND);
            if (etch_clicked(tid) && !active) {
                stg->inspector_tab = t;
                stg->inspector_hovered_node = INLAY_UI_NONE;
                etch_request_redraw(s->etch);
            }
        }
        etch_end_box(); // tab_bar

        // Active Tab Body
        switch (stg->inspector_tab) {
            case 0u: render_elements_tab(s, theme, dark, meta, ins_base); break;
            case 1u: render_state_tab(s, theme, ins_base); break;
            case 2u: render_console_tab(s, theme, dark, ins_base); break;
            case 3u: render_perf_tab(s, theme, dark, ins_base); break;
            default: render_elements_tab(s, theme, dark, meta, ins_base); break;
        }

        etch_end_box(); // drawer
    }

    // ------------------------------------------------------------------------
    // 3. Live Canvas Box-Model Highlight Overlay (z_index = 195, passthrough)
    // ------------------------------------------------------------------------
    uint32_t hl_idx = INLAY_UI_NONE;
    if (stg->inspector_pick_mode && pick_hit_idx != INLAY_UI_NONE) {
        hl_idx = pick_hit_idx;
    } else if (stg->inspector_open) {
        if (stg->inspector_hovered_node != INLAY_UI_NONE && stg->inspector_hovered_node < s->tree.node_count) {
            hl_idx = stg->inspector_hovered_node;
        } else if (stg->inspector_tab == 0u &&
                   stg->inspector_selected_node != INLAY_UI_NONE &&
                   stg->inspector_selected_node < s->tree.node_count) {
            hl_idx = stg->inspector_selected_node;
        }
    }

    if (hl_idx != INLAY_UI_NONE) {
        const uint32_t eid = get_drawn_id(stg, hl_idx);
        if (eid != 0u) {
            EtchRect bounds = {};
            const bool has_b = resolve_node_rect(eid, &bounds, nullptr);
            if (!has_b && bounds.w <= 0.f && bounds.h <= 0.f && !stg->inspector_bounds_primed) {
                stg->inspector_bounds_primed = true;
                etch_request_redraw(s->etch);
            } else if (has_b) {
                stg->inspector_bounds_primed = true;
            }
            const auto& nd = s->tree.nodes[hl_idx];
            const auto& st = s->tree.styles[hl_idx];
            const ColdVisualStyle* cold = inlay_ui_get_cold(s, st);

            auto ov = etch_box_desc_default();
            ov.attach_to = ETCH_ATTACH_ROOT;
            ov.anchor_parent = ETCH_ANCHOR_TOP_LEFT;
            ov.anchor_element = ETCH_ANCHOR_TOP_LEFT;
            ov.width = etch_sizing_grow(0.f, 0.f);
            ov.height = etch_sizing_grow(0.f, 0.f);
            ov.z_index = 195;
            ov.pointer_passthrough = true;
            ov.clip_children = true;
            etch_begin_box(&ov);
            if (auto* payload = static_cast<CanvasOverlayPayload*>(
                    etch_frame_arena_alloc(s->etch, sizeof(CanvasOverlayPayload), alignof(CanvasOverlayPayload)))) {
                const char* tname = node_tag_name(nd.kind, st);
                *payload = {
                    eid,
                    bounds,
                    effective_margin(cold),
                    effective_padding(s, hl_idx),
                    etch_str_n(tname, static_cast<uint32_t>(std::strlen(tname)), true),
                    panel_w,
                    stg->inspector_open
                };
                etch_draw_after_layout(draw_canvas_highlight_cb, payload, false);
            }
            etch_end_box();
        }
    }
}

} // extern "C"

#else
extern "C" {
INLAY_API void inlay_surface_set_inspector_open(InlaySurface*, bool) {}
INLAY_API bool inlay_surface_inspector_open(const InlaySurface*) { return false; }
INLAY_API void inlay_surface_set_inspector_pick_mode(InlaySurface*, bool) {}
INLAY_API bool inlay_surface_inspector_pick_mode(const InlaySurface*) { return false; }
INLAY_API void inlay_surface_inspector_select_node(InlaySurface*, uint32_t) {}
INLAY_API uint32_t inlay_surface_inspector_selected_node(const InlaySurface*) { return UINT32_MAX; }
INLAY_API void inlay_surface_inspector_overlay(InlaySurface*, float) {}
} // extern "C"
#endif
