#pragma once
#include "inlay_ui_internal.h"

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT

// Internal component declarations, not a dynamic plugin API. JSX global order is observable.
// CHOICE links the same declarative name to its native props parser and leaf renderer.
#define INLAY_CHOICE_COMPONENTS(X) \
    X(RadioGroup, radioGroup, RADIO_GROUP, radio_group) \
    X(ToggleGroup, toggleGroup, TOGGLE_GROUP, toggle_group) \
    X(ColorPicker, colorPicker, COLOR_PICKER, color_picker)

// TAG(JSX name, wire tag, kind, defaults, plain factory policy), RAW(wire alias, target descriptor),
// EXTRA(alternate JSX name, target JSX name). Canvas itself is a lazy JS object, not a string.
#define INLAY_BUILTIN_TAGS(TAG, CHOICE, RAW, EXTRA) \
    TAG(Swipeable, "swipeable", SWIPEABLE, Plain, Factory) \
    TAG(SelectionGroup, "selectionGroup", SELECTION_GROUP, Column, Factory) \
    TAG(SafeArea, "safeArea", SAFE_AREA, Plain, Factory) \
    TAG(PullToRefresh, "pullToRefresh", PULL_TO_REFRESH, Plain, Factory) \
    TAG(BottomTabBar, "bottomTabBar", BOTTOM_TAB_BAR, Plain, Factory) \
    TAG(NavigationStack, "navigationStack", NAVIGATION_STACK, Plain, Factory) \
    TAG(CanvasLine, "canvas-line", CANVAS_LINE, Plain, Other) \
    TAG(CanvasPolyline, "canvas-polyline", CANVAS_POLYLINE, Plain, Other) \
    TAG(CanvasArea, "canvas-area", CANVAS_AREA, Plain, Other) \
    TAG(CanvasBezier, "canvas-bezier", CANVAS_BEZIER, Plain, Other) \
    TAG(CanvasPath, "canvas-path", CANVAS_PATH, Plain, Other) \
    TAG(CanvasPolygon, "canvas-polygon", CANVAS_POLYGON, Plain, Other) \
    TAG(CanvasRing, "canvas-ring", CANVAS_RING, Plain, Other) \
    TAG(CanvasRect, "canvas-rect", CANVAS_RECT, Plain, Other) \
    TAG(CanvasCircle, "canvas-circle", CANVAS_CIRCLE, Plain, Other) \
    TAG(CanvasText, "canvas-text", CANVAS_TEXT, Plain, Other) \
    TAG(CanvasIcon, "canvas-icon", CANVAS_ICON, Plain, Other) \
    TAG(Box, "box", BOX, Plain, Factory) \
    TAG(Row, "row", BOX, Plain, Factory) \
    TAG(Col, "col", BOX, Column, Factory) \
    TAG(Card, "card", CARD, Plain, Factory) \
    TAG(Form, "form", FORM, Column, Factory) \
    TAG(Text, "text", TEXT, Plain, Other) \
    TAG(Button, "button", BUTTON, Plain, Other) \
    TAG(Input, "input", INPUT, Plain, Factory) \
    TAG(Toggle, "toggle", TOGGLE, Plain, Factory) \
    TAG(Switch, "switch", TOGGLE, Plain, Other) \
    TAG(Checkbox, "checkbox", CHECKBOX, Plain, Factory) \
    TAG(Tabs, "tabs", TABS, Plain, Factory) \
    TAG(Combobox, "combobox", COMBOBOX, Plain, Factory) \
    TAG(Scroll, "scroll", SCROLL, Plain, Factory) \
    TAG(Progress, "progress", PROGRESS, Plain, Factory) \
    TAG(Slider, "slider", SLIDER, Plain, Factory) \
    TAG(Badge, "badge", BADGE, Plain, Other) \
    TAG(Divider, "divider", DIVIDER, Plain, Factory) \
    TAG(Image, "image", IMAGE, Plain, Factory) \
    TAG(Video, "video", VIDEO, Plain, Factory) \
    TAG(Modal, "modal", MODAL, Plain, Factory) \
    EXTRA(Dialog, Modal) \
    TAG(Popover, "popover", POPOVER, Plain, Factory) \
    TAG(Tooltip, "tooltip", TOOLTIP, Plain, Factory) \
    TAG(Split, "split", SPLIT, Plain, Factory) \
    TAG(Spacer, "spacer", SPACER, Plain, Factory) \
    TAG(Diagram, "diagram", DIAGRAM, Plain, Other) \
    TAG(Slot, "slot", SLOT, Plain, Other) \
    TAG(Portal, "portal", PORTAL, Plain, Other) \
    TAG(Doc, "doc", DOC, Plain, Other) \
    TAG(CodeEditor, "codeEditor", CODE_EDITOR, Plain, Other) \
    TAG(Terminal, "terminal", TERMINAL, Plain, Other) \
    TAG(VirtualList, "virtualList", VIRTUAL_LIST, Plain, Factory) \
    TAG(Table, "table", TABLE, Plain, Factory) \
    TAG(Tree, "tree", TREE, Plain, Factory) \
    TAG(TreeItem, "treeItem", TREE_ITEM, Plain, Other) \
    TAG(Menu, "menu", MENU, Plain, Factory) \
    EXTRA(DropdownMenu, Menu) \
    TAG(ContextMenu, "contextMenu", CONTEXT_MENU, Plain, Factory) \
    TAG(Avatar, "avatar", AVATAR, Plain, Other) \
    TAG(Toast, "toast", TOAST, Plain, Other) \
    TAG(Accordion, "accordion", ACCORDION, Plain, Other) \
    TAG(Skeleton, "skeleton", SKELETON, Plain, Factory) \
    TAG(DockSpace, "dockSpace", DOCK_SPACE, Plain, Factory) \
    TAG(DockPane, "dockPane", DOCK_PANE, Plain, Factory) \
    TAG(Sheet, "sheet", SHEET, Plain, Factory) \
    TAG(HoverCard, "hoverCard", HOVER_CARD, Plain, Factory) \
    INLAY_CHOICE_COMPONENTS(CHOICE) \
    TAG(Calendar, "calendar", CALENDAR, Plain, Factory) \
    TAG(DatePicker, "datePicker", DATE_PICKER, Plain, Factory) \
    TAG(TimeField, "timeField", TIME_FIELD, Plain, Factory) \
    TAG(Sortable, "sortable", SORTABLE, Plain, Factory) \
    TAG(SortableItem, "sortableItem", SORTABLE_ITEM, Plain, Factory) \
    TAG(ViewZone, "viewZone", VIEW_ZONE, Plain, Factory) \
    TAG(DiffView, "diffView", DIFF_VIEW, Plain, Factory) \
    TAG(Icon, "icon", ICON, Plain, Other) \
    TAG(Svg, "svg", SVG, Plain, Other) \
    TAG(Kbd, "kbd", KBD, Plain, Other) \
    TAG(Presence, "presence", PRESENCE, Plain, Factory) \
    TAG(Tab, "tab", TAB, Plain, Factory) \
    TAG(Select, "select", SELECT, Plain, Factory) \
    TAG(SelectTrigger, "selectTrigger", SELECT_TRIGGER, Plain, Factory) \
    TAG(Option, "option", OPTION, Plain, Factory) \
    TAG(MenuItem, "menuItem", MENU_ITEM, Plain, Factory) \
    TAG(MenuSeparator, "menuSeparator", MENU_SEPARATOR, Plain, Factory) \
    TAG(TableHeader, "tableHeader", TABLE_HEADER, Plain, Factory) \
    TAG(TableRow, "tableRow", TABLE_ROW, Plain, Factory) \
    TAG(TableCell, "tableCell", TABLE_CELL, Plain, Factory) \
    TAG(InputGroup, "inputGroup", INPUT_GROUP, Plain, Factory) \
    TAG(Span, "span", SPAN, Plain, Other) \
    TAG(Link, "link", LINK, Plain, Other) \
    RAW("column", Col) \
    RAW("b", InlineBold) \
    RAW("strong", InlineBold) \
    RAW("i", InlineItalic) \
    RAW("em", InlineItalic) \
    RAW("u", InlineUnderline) \
    RAW("s", InlineStrike) \
    RAW("del", InlineStrike) \
    RAW("code", InlineCode) \
    RAW("a", Link) \
    RAW("input-group", InputGroup) \
    RAW("select-trigger", SelectTrigger) \
    RAW("dialog", Modal) \
    RAW("math", MathNode) \
    RAW("markdown", Doc) \
    RAW("virtual-list", VirtualList) \
    RAW("virtuallist", VirtualList) \
    RAW("table-header", TableHeader) \
    RAW("table-row", TableRow) \
    RAW("table-cell", TableCell) \
    RAW("tree-item", TreeItem) \
    RAW("treeitem", TreeItem) \
    RAW("dropdownMenu", Menu) \
    RAW("dropdown-menu", Menu) \
    RAW("menu-item", MenuItem) \
    RAW("menu-separator", MenuSeparator) \
    RAW("context-menu", ContextMenu) \
    RAW("contextmenu", ContextMenu) \
    RAW("dock-space", DockSpace) \
    RAW("dockspace", DockSpace) \
    RAW("dock-pane", DockPane) \
    RAW("dockpane", DockPane) \
    RAW("hover-card", HoverCard) \
    RAW("hovercard", HoverCard) \
    RAW("radio-group", RadioGroup) \
    RAW("radiogroup", RadioGroup) \
    RAW("toggle-group", ToggleGroup) \
    RAW("togglegroup", ToggleGroup) \
    RAW("color-picker", ColorPicker) \
    RAW("colorpicker", ColorPicker) \
    RAW("view-zone", ViewZone) \
    RAW("viewzone", ViewZone) \
    RAW("diff-view", DiffView) \
    RAW("diffview", DiffView) \
    RAW("canvas", CanvasNode) \
    RAW("canvasLine", CanvasLine) \
    RAW("canvasPolyline", CanvasPolyline) \
    RAW("canvasArea", CanvasArea) \
    RAW("canvasBezier", CanvasBezier) \
    RAW("canvasPath", CanvasPath) \
    RAW("canvasPolygon", CanvasPolygon) \
    RAW("canvasRing", CanvasRing) \
    RAW("canvasRect", CanvasRect) \
    RAW("canvasCircle", CanvasCircle) \
    RAW("canvasText", CanvasText) \
    RAW("canvasIcon", CanvasIcon) \
    RAW("selection-group", SelectionGroup) \
    RAW("selection_group", SelectionGroup) \
    RAW("SelectionGroup", SelectionGroup) \
    RAW("selectiongroup", SelectionGroup)

namespace inlay_builtin {
// These vocabularies are consumed both by the native parser and by the SDK writer.
struct Choice { const char* name; uint8_t value; };
inline constexpr Choice text_roles[] = {
    {"display", ETCH_TYPE_DISPLAY}, {"title", ETCH_TYPE_TITLE}, {"heading", ETCH_TYPE_HEADING},
    {"body", ETCH_TYPE_BODY}, {"label", ETCH_TYPE_LABEL}, {"caption", ETCH_TYPE_CAPTION},
    {"detail", ETCH_TYPE_DETAIL}, {"code", ETCH_TYPE_CODE}, {"metric", ETCH_TYPE_METRIC}
};
inline constexpr Choice materials[] = {
    {"inset", ETCH_MATERIAL_INSET}, {"panel", ETCH_MATERIAL_PANEL}, {"raised", ETCH_MATERIAL_RAISED},
    {"floating", ETCH_MATERIAL_FLOATING}, {"dialog", ETCH_MATERIAL_DIALOG}
};
inline constexpr Choice motion_roles[] = {
    {"feedback", ETCH_MOTION_FEEDBACK}, {"layout", ETCH_MOTION_LAYOUT}, {"view", ETCH_MOTION_VIEW},
    {"overlay", ETCH_MOTION_OVERLAY}, {"notice", ETCH_MOTION_NOTICE}
};
inline constexpr Choice control_sizes[] = {
    {"sm", ETCH_CONTROL_SMALL}, {"md", ETCH_CONTROL_REGULAR}, {"lg", ETCH_CONTROL_LARGE}
};
inline constexpr Choice button_variants[] = {
    {"default", ETCH_BUTTON_DEFAULT}, {"secondary", ETCH_BUTTON_DEFAULT},
    {"primary", ETCH_BUTTON_PRIMARY}, {"ghost", ETCH_BUTTON_GHOST}, {"danger", ETCH_BUTTON_DANGER}
};

struct Defaults { bool column; uint32_t inline_flags; };
inline constexpr Defaults Plain{}, Column{true, 0}, Bold{false, Cf2InlineBold},
    Italic{false, Cf2InlineItalic}, Underline{false, Cf2InlineUnderline},
    Strike{false, Cf2InlineStrike}, Code{false, Cf2InlineCode};
struct Spec { InlayUiKind kind; Defaults defaults; };
// Wire-only descriptors: Math and Canvas are non-string globals; inline aliases carry their style at parse time.
inline constexpr Spec MathNode{INLAY_UI_MATH, Plain};
inline constexpr Spec CanvasNode{INLAY_UI_CANVAS, Plain};
inline constexpr Spec InlineBold{INLAY_UI_SPAN, Bold};
inline constexpr Spec InlineItalic{INLAY_UI_SPAN, Italic};
inline constexpr Spec InlineUnderline{INLAY_UI_SPAN, Underline};
inline constexpr Spec InlineStrike{INLAY_UI_SPAN, Strike};
inline constexpr Spec InlineCode{INLAY_UI_SPAN, Code};
#define INLAY_TAG(name, wire, kind, defaults, factory) inline constexpr Spec name{INLAY_UI_##kind, defaults};
#define INLAY_CHOICE(name, wire, kind, handler) INLAY_TAG(name, #wire, kind, Plain, Factory)
#define INLAY_RAW(wire, target)
#define INLAY_EXTRA(name, target) inline constexpr Spec name = target;
INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)
#undef INLAY_TAG
#undef INLAY_CHOICE
#undef INLAY_RAW
#undef INLAY_EXTRA
}
#endif
