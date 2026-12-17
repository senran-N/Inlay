# Inlay Consumer-Grade Composable UI & Authoring Specification

> **Status**: Implemented since Inlay `0.1.0` (`INLAY_ABI_VERSION = 1`, on Etch `0.1`) — Normative Architecture, JSX/TSX & C++ Runtime Contract  
> **Scope**: `Inlay` (`src/inlay_ui*.cpp`, `src/inlay_ui_internal.h`, `include/inlay/inlay_c.h`, `tools/inlay_dev.cpp`, `examples/`, `tests/ui_tests.cpp`)  
> **Companion Kernel Spec**: `../../Etch/docs/CONSUMER_UI_SPEC.md`

---

## 1. Design Philosophy: "Presentation Belongs to the App, Mechanics Belong to the Primitive"

### Control and page ownership

Start with a continuous canvas. Establish hierarchy with shared alignment, type, and spacing. Use one divider when adjoining groups need a boundary. Keep list rows, previews and form sections flat. Reserve cards for independently movable objects and elevation for transient layers. Avoid cards within cards, including visually equivalent stacks of rounded, bordered boxes. `check --design` reports literal nested panels as `INLAY107`.

- Desktop hosts own the title bar. Preview and package use the same integrated draggable frame by default; see [desktop options](QUICKSTART.md#desktop-windows-and-feedback). Supply the available logical width on the first draw so viewport rules start in the correct layout.
- Stable IDs keep native feedback continuous. Etch shares hover and press progress between the shell, text and opacity; explicit transitions own the properties they select. A button's `tooltip` or a `Tooltip tip` wrapper delegates contrast, timing and dismissal to Etch. A wrapper around a single button or input anchors to that child for keyboard focus.

- Etch owns the box defaults, keyboard and pointer activation, focus and button semantics. Inlay resolves the variant and custom fill through `etch_button_base_init`, applies layout and state overrides, and calls `etch_button_behavior` inside the box. A cursor, event, or richer child changes only the requested feature. Explicit text colors win while enabled; otherwise opaque custom fills use a contrast-aware foreground. The disabled shell owns its fill.
- `control_sizes` and `button_variants` in `src/inlay_ui_builtins.h` are the shared source for the runtime and generated TypeScript unions. `inlay_ui_has_control_size` gates named sizes for actions, text fields, choices, tabs and sliders. Use `inlay_ui_control_metrics` for geometry, `etch_interaction_feedback` for hover and press, and `etch_choice_progress` for a binary value. Native marks and switch tracks have independent target rows. Specify the same `size` for adjacent fields and actions. Use typography roles for hierarchy and token colors for meaning; the roles do not select a color.
- A selection trigger, its accessible ComboBox and its public TSX ID share one identity. Declarative option IDs descend from that trigger; floating layout and the filter editor remain internal. Use [Settings](../examples/settings/app.tsx) for field composition, validation, translated labels, staged edits and the save boundary.
- Keep product-specific reading widths, headers, filters and actions in editable TSX. The [Todo page](../examples/todo/ui/ListPage.tsx) demonstrates a fixed composer above a shrinking scroll region. [Workbench](../examples/workbench/app.tsx) demonstrates switching from table to list and keeping secondary content reachable at small widths. Class visibility is independent of `visible` / `hidden`; both must allow drawing.
- Use [Folio](../examples/folio) to exercise the shared type, material, tone and motion roles on a collection with a real selection and command scope. Use `--design` for [source diagnostics](API_REFERENCE.md#design-review-and-motion-contracts), and `t.expectActionable` for actual pointer targets. Capture intermediate states as well as the final layout. Verify that the primary action survives both a long translation and a transient notification.
- `inlay-dev check` locates literal utility tokens in TSX; the runtime parser validates their grammar without constructing a tree. `inlay-dev test` exercises behavior and geometry on a real GPU. Inspect the resulting light and dark PNGs for legibility and clipping. See [the quickstart](QUICKSTART.md#3-verify-the-first-screen).

## 2. Composable widgets and slots

Use prop shorthands for simple data, and JSX children for compound content.

### 2.1 `<Tabs>` + `<Tab>` (With Automatic `heroId` Sliding Indicator)
- **Composable JSX**:
  ```tsx
  <Tabs value={state.tab} onChange={setTab} variant="pill|underline">
    <Tab value="overview"><Icon name="layout-grid" size={14} /><Text>Overview</Text></Tab>
    <Tab value="issues"><Icon name="circle-dot" size={14} /><Text>Issues</Text><Badge>12</Badge></Tab>
  </Tabs>
  ```
- **Mechanics**:
  - Supports both integer index and string `value` matching (`active` resolved natively).
  - Active background pill or bottom underline bar automatically binds a scoped `EtchBoxDesc::hero_id` (`etch_id_str(tabs_id, "active_pill")`), giving smooth spring shared-element gliding across tabs at 0% idle CPU.
  - Full keyboard Left/Right/Home/End focus & ARIA `ETCH_A11Y_TAB_LIST` / `ETCH_A11Y_TAB` roles.

### 2.2 Rich `<Select>` / `<Combobox>` / `<DropdownMenu>` (`<Option>` / `<MenuItem>`)
- **Composable JSX**:
  ```tsx
  <Select value={state.model} onChange={setModel} placeholder="Choose model...">
    <Option value="neon" label="Gemini 4 Neon">
      <Row gap={8} alignItems="center" cls="w-full">
        <Icon name="sparkles" size={14} cls="text-accent" />
        <Col gap={2} cls="grow">
          <Text cls="font-medium">Gemini 4 Neon</Text>
          <Text cls="text-xs text-muted">Deep architectural reasoning</Text>
        </Col>
        <Kbd>⌘1</Kbd>
      </Row>
    </Option>
  </Select>
  ```
- **Mechanics**:
  - Trigger renders custom `<SelectTrigger>` child or clean default trigger (`label` of selected `<Option>` + `chevron-down` vector icon).
  - Floating menu uses `AttachTo::Element`, viewport clamp + `flip_on_overflow`, `BlurGlass` / `Elevation::LG` popover surface, Up/Down/Enter/Escape keyboard navigation, automatic checkmark/active highlight, and `<Presence>` mount/unmount animation.
  - Also expose `<DropdownMenu>` + `<MenuItem onSelect={...}>` + `<MenuSeparator />` for action menus and context menus.

### 2.3 Composable `<Table>` (`<TableHeader>`, `<TableRow>`, `<TableCell>`)
- When `<Table>` contains `<TableRow>` / `<TableCell>` children (instead of flat string `rows`), each cell lays out and draws **arbitrary JSX subtrees** (`<Avatar>`, `<Badge>`, `<Progress>`, `<Icon>`, `<Button variant="ghost">`, inline `<Text>`) aligned to shared column widths (`EtchGridTrack` / column flex specs), with row hover (`group` support!), selection state, and optional sticky header.

### 2.4 Composable `<InputGroup>` & Bare `<Input>`
- Wire `leadingIcon` / `trailingIcon` (accepting string icon names or numeric IDs) on `<Input>`.
- Support `variant="bare"` / `cls="border-0 bg-transparent focus:ring-0"` on `<Input>` so `<Input>` can live seamlessly inside an `<InputGroup>` (`<Row cls="focus-within:border-accent ...">`) alongside prefix chips, `<Kbd>` hints, model selectors, and send buttons (Raycast / Cursor / Zed prompt bar pattern).

### 2.5 Headless `<Dialog>` / `<Modal>` & `<Sheet>`
- When `<Modal>` (or alias `<Dialog>`) has `headless` / `bare` or omits `title`, do **not** render forced legacy industrial titlebar chrome; render a clean `Elevation::XL` superellipse surface over a animated dimming/vibrancy backdrop so JSX authors have 100% control over header, body, and footer layout.

---

## 3. CSS Positioning, Baseline Alignment & Track-Based Grid in `inlay_ui`

### 3.1 `relative` / `absolute` & Four-Edge `inset`
- **Props**: `position="relative|absolute"`, `inset={number}`, `top={number}`, `right={number}`, `bottom={number}`, `left={number}`.
- **`cls` Utilities**:
  - `relative`, `absolute`
  - `inset-0`, `inset-1`, `inset-2`, `inset-4`, `inset-[Npx]`, `inset-x-0`, `inset-y-0`, `inset-x-*`, `inset-y-*`
  - `top-*`, `right-*`, `bottom-*`, `left-*` (supporting negative offsets `-top-1`, `-right-1` for corner notification badges!)
- Maps directly to `EtchBoxDesc::position_mode = ETCH_POSITION_ABSOLUTE` and `EtchBoxDesc::insets`.

### 3.2 Typographic Baseline Alignment
- **Props**: `alignItems="baseline"`, `alignSelf="baseline"`.
- **`cls` Utilities**: `items-baseline`, `self-baseline`.
- Maps directly to `ETCH_ALIGN_Y_BASELINE` and `ETCH_ALIGN_SELF_BASELINE`.

### 3.3 Full CSS Grid Track Templates
- Support string track templates on `gridCols` / `gridRows` (e.g. `gridCols="220px 1fr auto"`, `gridCols="repeat(3, 1fr)"`, `cls="grid-cols-[240px_1fr_auto]"`) compiled into pooled `EtchGridTrack` slices (`etch_grid_px`, `etch_grid_fr`, `etch_grid_auto_fit`, `etch_grid_percent`) and passed to `EtchBoxDesc::grid_tracks` / `grid_row_tracks`!

---

## 4. Inline Rich Text (`<Text>` -> `etch_text_spans`) & Consumer Micro-Primitives

### 4.1 Mixed Inline `<Text>` Compilation
- When `<Text>` has only plain string children, keep the ultra-fast `etch_text` path.
- When `<Text>` contains inline child nodes (`<Span>`, `<b>`/`<strong>`, `<i>`/`<em>`, `<u>`, `<s>`, `<code>`, `<Kbd>`, `<Link>`/`<a>`, `<Badge>`, or `<Icon>`):
  - Flatten inline children in `inlay_ui_draw.cpp` into an `EtchTextSpan*` array allocated on `etch_frame_arena_alloc` and render via **`etch_text_spans(spans, count, &rich_desc)`**!
  - Inherit parent `<Text>` `font_size_px`, `font_id`, `color`, `line_height_px`, `wrap`, `ellipsis`, and `max_lines`, while allowing per-span overrides:
    - `<b>`/`<strong>` / `font-semibold` / `font-bold`: upgrades `font_id` (`ETCH_FONT_SEMIBOLD` / `ETCH_FONT_BOLD`).
    - `<i>`/`<em>` / `italic`: `ETCH_FONT_ITALIC`.
    - `<code>`: `ETCH_FONT_MONO`, `0.9em` size, subtle pill `background`, `padding_x = 4`, `padding_y = 1`, `bg_radius = 4`.
    - `<Kbd>`: `ETCH_FONT_MONO` / `ETCH_FONT_MEDIUM`, `0.85em` size, keycap `background`, `border_color`, `padding_x = 5`, `padding_y = 1`, `bg_radius = 4`.
    - `<Link>` / `<Span onClick={...}>`: assigns stable span `id`, hand cursor on hover, underline/hover color, and dispatches click events!
    - Inline `<Icon name="..." />`: sets `EtchTextSpan::icon_id`, `icon_size_px`, `icon_color`.

### 4.2 Standalone `<Kbd>` & `<Avatar>` Primitives
- **`<Kbd>`**: Standalone or inline crisp keycap (`<Kbd>⌘K</Kbd>`) with subtle bottom key-lip border/inset highlight.
- **`<Avatar>`**: `<Avatar src="..." name="Ada Lovelace" size={28} status="online" />` — renders circular or continuous-squircle mipmapped `Cover` image when `src` is loaded, deterministic pastel/neutral initials fallback (`AL`) when `src` is absent/loading, and optional corner status dot.

---

## 5. Native Zero-JS-Tick Cascade: `group-hover:`, `focus-within:`, & Text Style Inheritance

### 5.1 `group` / `group-hover:*` & `group-active:*`
- Any container with `group` prop or `cls="group"` (or named `cls="group/row"`) pushes its live Etch interaction state (`hovered = etch_hovered(id)`, `pressed = etch_pressed(id)`) onto a small fixed-depth stack in `InlaySurface` during `inlay_ui_draw_node`.
- Descendants support `cls` prefixes **`group-hover:`** and **`group-active:`** for:
  - `opacity-*` (e.g., `opacity-0 group-hover:opacity-100` for hover-reveal action buttons — interpolated smoothly when `transition` is set!),
  - `bg-*`, `text-*`, `border-*`,
  - `scale-*`, `translate-x-*`, `translate-y-*`.
- **Zero QuickJS execution on hover!** Everything evaluates natively in C++ at display refresh rate.

### 5.2 `focus-within:*`
- Any container using `focus-within:*` checks whether `etch_focused_id()` belongs to itself or any descendant rendered inside its subtree (tracked cleanly in C++ across frames or via subtree ID range/parentage), enabling `focus-within:border-accent`, `focus-within:bg-*`, and `focus-within:ring-*` on `<InputGroup>` and composite editors without JS focus handlers.

### 5.3 CSS-Like Cascading Text Context
- Maintain an active `InheritedTextStyle` (`color`, `font_size`, `font_id`, `line_height`, `letter_spacing`) on the C++ draw stack.
- When a `<Box>` / `<Row>` / `<Col>` / `<Card>` / `<Button>` / `<Tab>` / `<Option>` explicitly specifies `color` (`text-muted`, `hover:text-primary`, `group-hover:text-primary`), `fontSize` (`text-xs`, `text-sm`), or `fontWeight` (`font-medium`), child `<Text>` and `<Icon>` nodes without explicit overrides inherit them automatically!

---

## 6. Exit Motion (`<Presence>`) & Shared-Element Spring Glides (`heroId`)

### 6.1 `<Presence>` & Overlay Unmount Transitions
- Expose `heroId="string"` prop on all box/control elements -> hashes string via FNV-1a (`etch_id_str(0, str)`) into `EtchBoxDesc::hero_id`.
- Expose `<Presence open={bool} exitScale={0.96} exitY={4}>...</Presence>` AND wire `etch_presence(id, is_open, spring)` into `<Modal>` and `<Popover>`:
  - Remove the abrupt single-frame `if (!open) return;` cutoff in `inlay_ui_draw.cpp`!
  - While `etch_presence` reports `.visible == true` (including during `.exiting == true` after `open` turns `false` while cached children remain in the node pool, or for `<Modal>`/`<Popover>`/`<Presence>` nodes retained with `open={false}`), render inside an `EtchLayerDesc` with animated `opacity = pres.opacity` and subtle `scale = lerp(0.96f, 1.0f, pres.opacity)` + `pointer_passthrough = pres.exiting`.

---

## 7. Zero-Friction Vector Iconography (`<Icon>` & Inline `<Svg>`)

- **`<Icon name="search" size={16} />`**: Resolves `name` via `etch_builtin_icon(s->etch, name)` and draws crisp Slug Bezier strokes inheriting the current text color (`InheritedTextStyle.color`) unless `color` / `cls="text-*"` overrides it!
- **`<Icon path="M..." viewBox="0 0 24 24" />` / `<Svg ...>`**: Hashes custom SVG path data into a bounded per-surface icon cache (`<= 256` custom icons) backed by `etch_register_svg_stroke_icon` / `etch_register_svg_icon`, enabling custom brand/product icons directly from TSX with zero C++ recompilation!

---

## 8. Consumer Design Language, `.d.ts` Sync & Showcase Gate

1. **TypeScript IntelliSense (`inlay_surface_export_dts`)**:
   - Update `inlay_surface_export_dts` so `.inlay/inlay-env.d.ts` exports complete strongly-typed definitions for `<Tab>`, `<Select>`, `<Option>`, `<DropdownMenu>`, `<MenuItem>`, `<MenuSeparator>`, `<TableHeader>`, `<TableRow>`, `<TableCell>`, `<InputGroup>`, `<Dialog>`, `<Presence>`, `<Span>`, `<Kbd>`, `<Avatar>`, `<Svg>`, `IconName` union autocomplete, `heroId`, `position`/`inset`/`top`/`right`/`bottom`/`left`, and `group`/`group-hover:`/`focus-within:`.
2. **Design Craft & Headless Visual Proof**:
   - Eliminate "box-in-box 1px border spam" in `inlay-dev` toolbar/inspector and showcase templates: use borderless ghost buttons with crisp vector icons (`sun`/`moon`, `refresh-cw`, `crosshair`, `panel-left`), subtle surface luminance contrast, generous whitespace, and clear typographic weight rhythm.
   - Render and visually inspect Light & Dark consumer UI screenshots under ignored `.ci/` (`direct3d12` + `vulkan`), verifying crisp iconography, baseline alignment, rich inline text, `group-hover` row actions, rich select popovers, and smooth tab pills.

---

## 9. First-Class `<Canvas>` 2D GPU Vector Escape Hatch (Zero Idle JS Ticks)

`<Canvas>` lets TSX authors render telemetry sparklines, area charts, radial ring gauges, flamegraphs, audio waveforms, Bezier curves, and custom vector geometry directly onto Etch's GPU vector pipeline without writing a C++ `slot` and without bitmap caching:

### 9.1 Unified Dual-Mode Authoring (`CanvasCmd` Flat POD Pool)
Both authoring modes compile into the exact same per-surface flat POD `CanvasCmd` and `EtchVec2` vertex pools (`s->canvas_cmds`, `s->canvas_points`):
1. **Declarative JSX Sub-Primitives** (top-level tags `<CanvasArea>`, `<CanvasPolyline>`, `<CanvasRing>`, `<CanvasBezier>`, `<CanvasPath>`, `<CanvasPolygon>`, `<CanvasLine>`, `<CanvasRect>`, `<CanvasCircle>`, `<CanvasText>`, `<CanvasIcon>`, dotted namespace `<Canvas.Area>` / `<Canvas.Ring>` / ..., and `ui.canvas` builders):
   ```tsx
   <Canvas width={340} height={58} viewBox="0 0 340 58" clip onClick={...} onHover={...}>
     <CanvasArea points={pts} baselineY={56} topColor="#6366f155" bottomColor="#6366f100" />
     <CanvasPolyline points={pts} color="#818cf8" thickness={2} />
     <CanvasRing center={[304, 30]} radius={20} thickness={3.5} startAngle={-90} progress={0.94} color="var(--etch-accent)" roundCaps />
     <CanvasText x={304} y={24} text="94%" fontSize={10} font="semibold" align="center" />
   </Canvas>
   ```
2. **Imperative Build-Time Recorder (`onPaint={(ctx, view) => ...}`)**:
   - Receives a native C-backed recorder `ctx` (`ctx.line`, `ctx.polyline`, `ctx.area`, `ctx.bezier`, `ctx.path`, `ctx.polygon`, `ctx.ring`, `ctx.rect`, `ctx.circle`, `ctx.text`, `ctx.icon`) supporting both positional arguments and options objects, plus `view = { width, height, dark }`.
   - **Performance Invariant**: `onPaint` runs **strictly during JS rebuilds** (never on idle frames, ordinary hover frames, or compositor repaints). During frames, `inlay_ui_canvas.cpp` replays the cached `CanvasCmd` span in C++ at **0 QuickJS ticks**.

### 9.2 Zero-Lag Coordinate Mapping, Frame-Arena Replay & Pointer Payloads
- **Coordinate Mapping**: `viewBox` (string `"minX minY w h"` or tuple `[minX, minY, w, h]`; defaults to layout box dimensions) maps linearly (`sx = bounds.w / vb_w`, `sy = bounds.h / vb_h`) into the canvas's post-layout logical rectangle via **`etch_draw_after_layout`** on Frame 1 (eliminating 1-frame bounds lag), with `clip_children = true` enabled by default.
- **GPU Primitives**: Replays directly onto `<etch/etch_c.h>` (`etch_draw_line`, `etch_draw_polyline`, `etch_draw_area_series`, `etch_draw_bezier`, `etch_draw_filled_path`, `etch_draw_filled_polygon`, `etch_draw_ring`, `etch_draw_rect`, `etch_draw_text`, `etch_draw_icon`), resolving `var(--etch-*)` tokens live against the active Light/Dark theme. All deferred callback buffers are copied into `etch_frame_arena_alloc` for zero per-frame heap churn.
- **Overlay Children & Pointer Events**: Non-`Canvas*` JSX children inside `<Canvas>` render as normal overlaid UI elements. `onClick` and `onHover` dispatch `{ x, y, width, height, u, v, vx, vy, hovered }` in canvas-local logical coordinates (`u, v` normalized in `[0, 1]`), with `onHover` throttled to actual pointer enter/move/leave changes (0 idle JS ticks).

---

## 10. Container-Level FLIP & Interruptible Gesture Velocity Handoff

Built directly on Etch `0.1.0`'s motion and velocity primitives (`EtchBoxDesc::animate_children`, `etch_pointer_velocity`, `etch_spring_handoff`, `etch_spring_vec2_handoff`, `etch_layout_handoff_offset`, and velocity-inherited `etch_begin_sheet`):

### 10.1 Container-Level Auto-FLIP (`animateChildren` / `cls="animate-children"`)
- Any container (`<Box>`, `<Row>`, `<Col>`, `<Card>`, and composable `<Table stickyHeader animateChildren>`) accepts `animateChildren` or `cls="animate-children"` (stored in `NodeStyle::flags3` without growing `sizeof(NodeStyle)` beyond 128 B).
- Maps directly to `EtchBoxDesc::animate_children = true`. Reordering, sorting, filtering, inserting, or removing keyed children triggers smooth C++ spring FLIP glides and settles to idle at **0 QuickJS ticks**.

### 10.2 Physics `<Sheet>` Drawer (`snapPoints` & Flick-to-Dismiss)
- `<Sheet open={...} edge="bottom|right|left" extent={...} snapPoints={[340, 480]} snapIndex={...} onSnapChange={...} onClose={...} backdropBlur={...} cornerRadius={...} inset={...} topInset={...} backdropColor={...} zIndex={...}>` wires directly to `etch_begin_sheet` / `etch_end_sheet`.
- `snapPoints` accepts either pixel extents (`[280, 520]`, normalized automatically against `max(extent, max_snap)` into strictly ascending `(0, 1]` fractions) or native `[0..1]` fractions, preserving Etch's velocity-projected snap detents and fast-flick dismissal.
- Right- and left-edge sheets automatically size their inner column body to the active visible snap width (`extent * active_snap - handle_w`) so close buttons, charts, and controls never clip off-screen at intermediate snap detents.

### 10.3 Interruptible Momentum `<Swipeable>` Container
- `<Swipeable axis="x|y|both" threshold={60} velocityThreshold={240} snapPoints={[0, -96]} snapIndex={...} snapBack dismissOnSwipe handoffLayout leftBg leftIcon leftLabel rightBg rightIcon rightLabel onSwipeLeft onSwipeRight onSwipe onSnapChange onDragEnd>` provides native touch/pointer swipe gestures with 0 JS ticks during drag and spring settle:
  - Pressing anywhere on the foreground subtree (`etch_pressed` + recursive child press detection) smoothly interrupts any in-flight spring at its current visual offset without stealing ordinary non-drag child button clicks (`> 3 px` drag threshold activates capture via `etch_set_active`).
  - Rubber-band resistance clamps over-drag (`0.25x` beyond `[minX, maxX]` / `[minY, maxY]`) and renders optional left/right reveal action trays behind the sliding layer.
  - On release, real release velocity from `etch_pointer_velocity()` projects forward (`cur + vel * 0.14s`) to pick the nearest detent or swipe threshold, then transfers position and velocity directly into Etch's spring solver via `etch_spring_vec2_handoff()` (and optional `etch_layout_handoff_offset()`). Settled detents clear `layer.animating` so idle CPU drops to 0%.

---

## 11. Consumer UI & Vector/Gesture Implementation Contract

- **Public C99 ABI (`include/inlay/inlay_c.h`)**: Exposes distinct `InlayUiKind` enum entries for consumer micro-primitives & compound widgets (`INLAY_UI_ICON`, `INLAY_UI_SVG`, `INLAY_UI_KBD`, `INLAY_UI_PRESENCE`, `INLAY_UI_TAB`, `INLAY_UI_SELECT`, `INLAY_UI_SELECT_TRIGGER`, `INLAY_UI_OPTION`, `INLAY_UI_MENU_ITEM`, `INLAY_UI_MENU_SEPARATOR`, `INLAY_UI_TABLE_HEADER`, `INLAY_UI_TABLE_ROW`, `INLAY_UI_TABLE_CELL`, `INLAY_UI_INPUT_GROUP`, `INLAY_UI_SPAN`, `INLAY_UI_LINK`) and GPU vector/gesture primitives (`INLAY_UI_CANVAS`, `INLAY_UI_CANVAS_LINE`..`INLAY_UI_CANVAS_ICON`, `INLAY_UI_SWIPEABLE`) while maintaining strict `<stdbool.h>`/`<stddef.h>`/`<stdint.h>`/`<etch/etch_c.h>` C99 header hygiene and `static_assert(sizeof(NodeStyle) == 128)`.
- **Stacking Semantics for CSS `absolute`**: Elements with `position="absolute"` / `cls="absolute"` default to `z_index = 0` (CSS declaration order alongside flow siblings) unless an explicit `zIndex` / `z-*` / `-z-*` is supplied, so background `heroId` pills declared before content paint behind while trailing corner badges paint above.
- **Menu event payloads**: `<MenuItem onSelect>`, `<Menu onSelect>` and `<DropdownMenu onSelect>` receive `{index, value, label}`. Read `event.value` for the command string; it defaults to the label. Select and Tabs use `onChange` for a scalar value.
- **`.d.ts` Budget & IntelliSense**: `inlay_surface_export_dts` exports strongly-typed `CanvasProps`, `CanvasPaintContext`, `Canvas*Props`, `SheetProps`, `SwipeableProps`, `animateChildren`, global `Canvas` namespace, and all compound/inline/icon types within the test-enforced buffer ceiling.
- **Verification**: Covered by `tests/ui_tests.cpp`, C99/C++20 consumer checks (`tests/consumer.c`, `tests/consumer.cpp`), CTest suites, `inlay-dev --self-test`, `cmake/check_repo_guardrails.cmake`, and Light/Dark headless renders on both `direct3d12` and `vulkan`.

---

## 12. Elastic Restraint & Kernel Parity Contract

### 12.1 Elastic Restraint Runtime Architecture
Concrete pool initial sizes, geometric growth limits, and timeout defaults live in `src/inlay_ui_internal.h` and `include/inlay/inlay_c.h` and are enforced mechanically in `tests/ui_tests.cpp`:
- **Soft vs. Hard JS Tick Watchdog**: `InlaySurfaceDesc::max_tick_ms` separates the generous hard infinite-loop interrupt guard from soft frame-budget telemetry (`InlaySurfaceStats::slow_ticks`), so complex UIs never abort on minor CPU spikes while infinite loops still terminate reliably.
- **Small-Start Geometric Pools**: `InlaySurface` uses dynamically grown pools (`inlay_grow_pod`) across `nodes`, `text`, `state`, scripts, `async_actions`, `<Input>` `edit_buffer`, `slots`, `timers`, `select_states`, `form_states`, `container_widths`, `memo_cache`, and `uint32_t` `ColdVisualStyle::item_count` (preserving `sizeof(NodeStyle) == 128`).
- **GPU Icon Slot Recycling**: `svg_icon_cache` invokes `etch_unregister_icon(s->etch, evicted_icon_id)` on both LRU eviction and `inlay_surface_destroy`, eliminating icon-slot exhaustion across repeated HMR cycles.

### 12.2 Dynamic `<VirtualList>`, TSX Completeness & Unmount Snapshots
- **Variable-height lists**: for `<VirtualList variableHeight estimatedItemHeight={48} ...>` and JSX rows without a fixed `itemHeight`, use one layout root per item. Etch measures completed child layouts and owns the row-height index, width invalidation, scroll anchoring and thumb-drag restraint. Measurement does not call QuickJS. Model and plain-data rows use fixed heights.
- **Row construction**: `renderItem` should be pure. Give a known list height and a realistic row height or estimate. A fixed viewport can build just the initial range and prefetch margin. Flexible lists learn their range from layout. A scroll within the materialized window requires no script rebuild; crossing its edge can refill the window. Do not rely on an exact callback count.
- **TSX `enum` & Constructor Parameter Properties**: `src/inlay_ui_jsx.cpp` lowers `[export] [const] enum Name { ... }` into line-number-preserving IIFE objects (auto-incrementing, computed/self-referencing numeric members with reverse mapping, and string enums) and injects `this.<name> = <name>;` assignments for `constructor(public/private/protected/readonly ...)` parameters (placed after `super(...)` when present).
- **Anonymous Function Component Identity**: Anonymous arrow components (`tag.name === ""`) receive stable per-function IDs via a `WeakMap` (`'Anon' + (++id)`), preventing Hook `useState` slot collisions across conditional renders.
- **`<Presence>` Conditional Unmount Snapshots**: `<Presence>{open && <Card/>}</Presence>` captures a compact POD subtree snapshot (nodes, cold styles, text slices, and grid tracks) while children are mounted and replays that snapshot through `etch_presence`'s `exiting` phase once the child becomes `null`/`false`, then releases it when the exit spring settles.

### 12.3 `<SelectionGroup>`, `fixed`/`sticky`/`auto-fill` & `<CanvasPath>`
- **Cross-Block Text Selection (`<SelectionGroup>`)**: `<SelectionGroup>` (new `INLAY_UI_SELECTION_GROUP`), `selectionGroup` prop, and `cls="select-text-group"` wrap subtrees in `etch_begin_selection_group` / `etch_end_selection_group` and default descendant `<Text>` nodes to `selectable = true` so users can drag-select and copy across chat bubbles, logs, and multi-block layouts.
- **Layout & Responsive Auto-Grid**: `position="fixed|sticky"` and `cls="fixed"` / `cls="sticky"` map to `ETCH_POSITION_FIXED` / `ETCH_POSITION_STICKY`; `scrollWithParent` / `cls="scroll-with-parent"` maps to `EtchBoxDesc::absolute_scrolls_with_parent`; `gridCols="repeat(auto-fill, minmax(200px, 1fr))"` and `repeat(auto-fit, ...)` (and `cls="grid-cols-[...]"`) compute responsive column tracks from measured container width on Etch's frame arena.
- **`<CanvasPath>` Fill Rules & Strokes**: Both declarative `<CanvasPath>` and `onPaint` `ctx.path(...)` accept `fillRule="nonzero|evenodd"`, `strokeCap="round|butt|square"`, `strokeJoin="round|miter|bevel"`, and `strokeDash={[on, off]}` (or `dashOn`/`dashOff`), forwarding directly to `EtchFilledPathDesc`.

---

## 13. Architecture Modularization & Typed Spec Contract

- **Legacy `<Chart>` Removal**: `INLAY_UI_CHART` and `<Chart>` are removed across the C99 ABI, runtime, inspector, and `.d.ts` declarations; charts use `<Canvas>` (`<CanvasArea>`, `<CanvasPolyline>`, `<CanvasRing>`, `onPaint`).
- **Explicit Domain Specs & Zero Flag Overloading**: Deleted `NodeStyle::item_count`, `Cf2PositionAbsolute`, `Cf2PositionRelative`, `Nf2Bare`, and `Nf2Leaf` while preserving `sizeof(NodeStyle) == 128`. Widget state (`VirtualListSpec::mode`/`model_name`, `TableSpec::sticky_header`/`numeric_mask`, `TreeSpec`, `TreeItemSpec`, `TermWidgetSpec::title`/`cell_width_px`/`show_chrome_mode`, `AvatarSpec::squircle`, `CoreNodeExtra::flags2`/`slot_props_json`) lives in typed fields rather than bit-packed flags or `ColdVisualStyle::placeholder`.
- **Transactional `RebuildTreePools` & Modular Widgets**: All per-rebuild pools swap atomically through `RebuildTreePools` (`inlay_ui_reset_rebuild_pools`, `inlay_ui_destroy_rebuild_pools`, `inlay_ui_commit_staged_pools`, `inlay_ui_destroy_transient_state`), eliminating staged HMR `form_states` leaks and preserving measured `@container` widths across hot reloads. Extended widgets are split into `src/inlay_ui_widgets_data.cpp`, `src/inlay_ui_widgets_overlays.cpp`, `src/inlay_ui_widgets_content.cpp`, `src/inlay_ui_widgets_forms.cpp`, `src/inlay_ui_widgets_sortable.cpp`, and `src/inlay_ui_canvas.cpp` sharing `src/inlay_ui_widgets_internal.h`.

---

## 14. Unreleased Controls, Fine-Grained Signals, Native Media & Declarative Routing (`[Unreleased]`)

### 14.1 Explicit CSS Grid Placement & Dense Auto-Flow
- Containers and grid children expose `colStart`, `rowStart`, `colSpan`, `rowSpan`, `gridAutoFlow="dense"`, and `cls` utilities `col-start-*`, `-col-start-*`, `row-start-*`, `-row-start-*`, and `grid-flow-dense`, mapping directly onto Etch's explicit grid starts, dense placement, and `z_index`-ordered overlapping cells.

### 14.2 Native `<Calendar>`, `<DatePicker>` & `<TimeField>` (`src/inlay_ui_widgets_pickers.cpp`)
- A controlled date or range must satisfy the current constraints. An unavailable default starts empty. Changing constraints clears any invalid uncontrolled selection, including a pending range start, without emitting a user change event.
- `<Calendar>` and `<DatePicker>` support `mode="single" | "range"`, `value`, `defaultValue`, `defaultMonth`, `min`, `max`, `disabledDates`, `firstDayOfWeek`, and `headless` (on `<Calendar>`), with Gregorian leap-century validation, localized month/weekday catalogs, desktop popover / touch bottom-sheet adaptation, and `ETCH_A11Y_GRID` / `ETCH_A11Y_GRID_CELL` accessibility semantics.
- `<TimeField>` exposes `value`, `defaultValue`, `onChange`, and `onSubmit` with keyboard segment navigation and validation.

### 14.3 Native `<Sortable>` & `<SortableItem>` (`src/inlay_ui_widgets_sortable.cpp`)
- `<Sortable listId group axis="x|y|grid" onReorder={({ from, to, fromList, toList, item }) => ...}>` and `<SortableItem itemId>` run pointer dragging, grouped cross-list transfer previews, touch long-press / scroll-takeover separation, and FLIP drop handoff entirely in C++ at **0 QuickJS ticks during drags**, alongside in-list `Alt+Arrow` keyboard reordering.

### 14.4 Opt-In Fine-Grained Signals & Leaf Patching
- `createSignal`, `useSignal`, `createMemo`, `createEffect`, `useSignalEffect`, and `batchSignals` integrate with `bindText` (`<Text>`) and `bindValue` (`<Input>` / `<Slider>` / `<Progress>`) to patch native leaf text and values in place without rebuilding the JSX tree, preserving zero-JS idle frames.

### 14.5 Native `<Video>` (Synchronized Audio Timeline) & Animated GIF/WebP `<Image>` (`src/inlay_ui_widgets_media.cpp`)
- `<Video src playing loop muted volume controls playbackRate currentTime onTimeUpdate onEnded onError />` plays project-authorized local MP4 assets through Etch's `VideoSurface` / opt-in native decoders (`ETCH_ENABLE_NATIVE_VIDEO=ON`) with accessible controls (`ETCH_A11Y_SLIDER` seek range) and synchronized native PCM audio (`etch_video_surface_audio`) applying mute, linear volume, seeking, and playback rate without JS timers; `onError` reports `video-unavailable` for an unavailable source or `audio-unavailable` for failed or unsupported audio output. An uninterrupted failure dispatches one event per mounted source.
- Animated GIF and WebP `<Image>` nodes schedule frames via Etch's native frame deadlines and respect reduced motion and hidden-surface suspension without starting JS timers.

### 14.6 Surface-Owned Declarative `<Router>` & Host History Integration
- `<Router initialPath fallback>`, `<Route path layout title focus component render guard>`, `<Outlet>`, router-aware `<Link to replace>`, `useRouter()`, and `useParams()` maintain route history in `InlaySurface` so history survives transactional HMR reloads, supports nested layouts and cycle-safe guards, restores per-route focus, drives `<NavigationStack>` transitions, and integrates with native hosts and browser hash history via `inlay_surface_set_route_callback`, `inlay_surface_push_deep_link`, `inlay_surface_replace_deep_link`, and `inlay_surface_move_history`.

### 14.7 Opt-In Device Extension (`Inlay::inlay_extra` / `inlay:extra`)
- Built only when `-DINLAY_ENABLE_EXTRA=ON` (default `OFF`, zero impact on core `inlay` binary or idle footprint). Hosts attach `inlay_extra_attach(surface, &host)` with explicit per-call `authorize` callbacks, route `inlay_surface_poll_async_action` events through `inlay_extra_handle` / `inlay_extra_drain`, and scripts import `share`, `pickPhotos`, `pickFile`, `releasePick`, `nextDeepLink`, `notify`, `pushToken`, and `authenticateBiometric` from `'inlay:extra'`.
- Share resolves typed `{ outcome: "presentation_requested" | "target_selected" | "completed" }`; file/photo picking returns leased `{ locator, lease }` handles (`<= 16` retained picks per surface, automatically cleaned up on `releasePick` or shutdown); incoming deep-link and push-token deliveries require host `accept_incoming` validation and active waiters (never caching unsolicited events). Stock mobile wiring is separately gated by `-DINLAY_MOBILE_EXTRA_HOST=ON` and an explicit `INLAY_MOBILE_EXTRA_CAPABILITIES` allowlist.

### 14.8 Signed Bundles, 3-Slot Atomic Updater & Durable App Data (`<inlay/inlay_updater_c.h>`)
- `inlay-dev keygen`, `inlay-dev sign [--delta-from]`, and `inlay-dev package --key/--app-id/--version` sign release bundles with RFC 8032 Ed25519 via vendored Monocypher 4.0.3 (and optional bounded delta patches).
- `<inlay/inlay_updater_c.h>` and `inlay-release` implement a crash-recoverable 3-slot update store (`--update-store`, `--stage-update`, `--update-port`) with monotonic high-water verification, native-floor migration, Staged→Staged unavailable-file supersession, first-rendered-frame launch confirmation, and durable private JS `localStorage` (`--app-data`) without adding internet transport or JS filesystem access.

