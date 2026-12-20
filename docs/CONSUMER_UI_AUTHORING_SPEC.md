# Inlay UI authoring specification

Inlay maps TSX controls to Etch through the public C99 API. [inlay_c.h](../include/inlay/inlay_c.h) defines `INLAY_ABI_VERSION` as `2`. The [Etch UI kernel](../../Etch/docs/CONSUMER_UI_SPEC.md) uses ABI 2.
See [the TypeScript declarations](../src/inlay_surface.d.ts) for props and `src/inlay_ui*.cpp` for the runtime. `tools/inlay_dev.cpp` implements the development CLI. `tests/ui_tests.cpp` covers the runtime.

---

## 1. Page layout and control behavior

### Layout and host responsibilities

Align related elements with shared margins, type, and spacing. Keep list rows, previews, and form sections flat. Use a divider between groups that need a boundary. Reserve cards for independently movable objects and elevation for temporary layers. `inlay-dev check --design` reports nested literal panels as `INLAY107`.

- Desktop hosts own the title bar. Preview and packaged apps use an integrated draggable frame by default. See [desktop options](QUICKSTART.md#desktop-windows-and-feedback). Supply the available logical width on the first draw so viewport rules select the right layout.
- Keep IDs stable during hover and press. Etch shares progress across the control, text, and opacity. Explicit transitions control the properties they select. Use a button's `tooltip` or a `Tooltip tip` wrapper for contrast, timing, and dismissal. A wrapper around one button or input anchors to that child for keyboard focus.

- Etch handles box defaults, keyboard and pointer activation, focus, and button semantics. Inlay calls `etch_button_base_init`, applies layout and state overrides, then calls `etch_button_behavior` inside the box. Preserve unrelated defaults when adding a cursor, event, or child. An explicit text color takes priority while enabled. Otherwise Inlay chooses a contrasting foreground for opaque custom fills. Disabled controls use the theme's disabled fill.
- `control_sizes` and `button_variants` in `src/inlay_ui_builtins.h` define runtime values and generated TypeScript unions. `inlay_ui_has_control_size` checks named sizes for actions, fields, choices, tabs, and sliders. Use `inlay_ui_control_metrics` for geometry, `etch_interaction_feedback` for hover and press, and `etch_choice_progress` for binary state. Marks and switches have separate target rows. Give adjacent fields and actions the same `size`. Choose typography and color independently.
- A selection trigger, its accessible ComboBox, and its public TSX ID share one identity. Derive option IDs from the trigger. Keep floating layout and the filter editor internal. See [Settings](../examples/settings/app.tsx) for validation, translated labels, staged edits, and saving.
- Keep reading widths, headers, filters, and actions in TSX. [Todo](../examples/todo/ui/ListPage.tsx) places a fixed composer above a shrinking scroll region. [Workbench](../examples/workbench/app.tsx) switches between table and list at narrow widths. Both class visibility and `visible` or `hidden` props must allow drawing.
- [Folio](../examples/folio) uses type, material, tone, and motion roles with selection and scoped commands. Use `--design` for [source diagnostics](API_REFERENCE.md#design-review-and-motion-contracts) and `t.expectActionable` for pointer targets. Check intermediate states and the final layout. Verify the primary action remains reachable with a long translation and a temporary notification.
- `inlay-dev check` finds literal utility tokens in TSX. The runtime parser checks their grammar without building a tree. `inlay-dev test` checks behavior and geometry on a GPU. Inspect light and dark PNGs for legibility and clipping. See [Verify the first screen](QUICKSTART.md#3-verify-the-first-screen).

## 2. Composable widgets and slots

Use prop shorthands for simple data, and JSX children for compound content.

### 2.1 Tabs and the active indicator

Use `variant="pill"` or `variant="underline"`:
  ```tsx
  <Tabs value={state.tab} onChange={setTab} variant="pill">
    <Tab value="overview"><Icon name="layout-grid" size={14} /><Text>Overview</Text></Tab>
    <Tab value="issues"><Icon name="circle-dot" size={14} /><Text>Issues</Text><Badge>12</Badge></Tab>
  </Tabs>
  ```
- Select a tab by index or by its numeric or string `value`.
- The active pill or underline uses `heroId` when supplied. Otherwise `src/inlay_ui_widgets_forms.cpp` derives `EtchBoxDesc::hero_id` with `etch_id_index(id, 0x7AB5u)`. The indicator keeps that ID as it moves between tabs.
- Use Left and Right for horizontal tabs or Up and Down for vertical tabs. Home and End move to the first and last enabled tabs. Etch exposes `ETCH_A11Y_TAB_LIST` and `ETCH_A11Y_TAB`.

### 2.2 Selects, comboboxes, and menus

Use `<Option>` children for custom rows:
  ```tsx
  <Select value={state.model} onChange={setModel} placeholder="Choose model...">
    <Option value="local" label="Local model">
      <Row gap={8} alignItems="center" cls="w-full">
        <Icon name="sparkles" size={14} cls="text-accent" />
        <Col gap={2} cls="grow">
          <Text cls="font-medium">Local model</Text>
          <Text cls="text-xs text-muted">Runs on this device</Text>
        </Col>
        <Kbd>⌘1</Kbd>
      </Row>
    </Option>
  </Select>
  ```
- Provide a `<SelectTrigger>` or use the selected option's label and the `chevron-down` icon.
- The menu anchors to the trigger and stays within the viewport. Use Up and Down to navigate, Enter to choose, and Escape to close. The menu marks the active option.
- For actions, compose `<DropdownMenu>` with `<MenuItem onSelect={handleSelect}>` and `<MenuSeparator />`.

### 2.3 Tables

Use `rows` for text data. For custom content, compose `<TableHeader>`, `<TableRow>`, and `<TableCell>` inside `<Table>`. Cells share column widths and can contain avatars, badges, progress bars, icons, buttons, or inline text. Use `group` for row hover and `stickyHeader` for a fixed header. Keep row selection separate from hover.

### 2.4 Input groups

- Set `leadingIcon` or `trailingIcon` on `<Input>` with an icon name or numeric ID.
- Use `<Input variant="bare" />` inside `<InputGroup>` to share a border with chips, `<Kbd>` hints, selectors, or buttons. Set `focus-within:border-accent` on the group to show focus.

### 2.5 Custom dialog headers

Use `headless`, `bare`, or an empty title on `<Modal>` or its alias `<Dialog>` to omit the default title bar. Supply the header, body, and footer as children. See section 10.2 for sheets.

---

## 3. Positioning, baselines, and Grid tracks

### 3.1 Relative and absolute positioning

- Set `position` to `relative` or `absolute`. Supply numeric `inset`, `top`, `right`, `bottom`, or `left` values.
- Use these `cls` utilities:
  - `relative`, `absolute`
  - `inset-0`, `inset-1`, `inset-2`, `inset-4`, `inset-[Npx]`, `inset-x-0`, `inset-y-0`, `inset-x-*`, `inset-y-*`
  - `top-*`, `right-*`, `bottom-*`, and `left-*`. Use negative offsets such as `-top-1` and `-right-1` for corner badges.
- Absolute positioning sets `EtchBoxDesc::position_mode` to `ETCH_POSITION_ABSOLUTE`. Edge values populate `EtchBoxDesc::insets`.

### 3.2 Baseline alignment

- Set `alignItems="baseline"` on the row or `alignSelf="baseline"` on a child.
- The corresponding classes are `items-baseline` and `self-baseline`.
- Inlay maps these settings to `ETCH_ALIGN_Y_BASELINE` and `ETCH_ALIGN_SELF_BASELINE`.

### 3.3 Grid track templates

Pass a track template to `gridCols` or `gridRows`. Examples include `gridCols="220px 1fr auto"`, `gridCols="repeat(3, 1fr)"`, and `cls="grid-cols-[240px_1fr_auto]"`. Inlay builds pooled `EtchGridTrack` arrays with `etch_grid_px`, `etch_grid_fr`, `etch_grid_auto_fit`, and `etch_grid_percent`. It passes the arrays to `EtchBoxDesc::grid_tracks` and `grid_row_tracks`.

---

## 4. Inline text, keycaps, and avatars

### 4.1 Text spans

- For plain string children, `<Text>` uses `etch_text`.
- Inline children include `<Span>`, `<b>`, `<strong>`, `<i>`, `<em>`, `<u>`, `<s>`, `<code>`, `<Kbd>`, `<Link>`, `<a>`, `<Badge>`, and `<Icon>`.
- `inlay_ui_draw.cpp` allocates `EtchTextSpan` records with `etch_frame_arena_alloc` and calls `etch_text_spans(spans, count, &rich_desc)`.
- The parent sets font size, face, color, line height, wrapping, ellipsis, and line limits. Individual spans can override text styles:
  - Use `<b>`, `<strong>`, `font-semibold`, or `font-bold` for emphasis with `ETCH_FONT_SEMIBOLD` or `ETCH_FONT_BOLD`.
  - Use `<i>`, `<em>`, or `italic` for `ETCH_FONT_ITALIC`.
  - `<code>` uses a monospaced font and a padded background.
  - `<Kbd>` draws a keycap with a background and border.
  - `<Link>` and clickable `<Span>` elements use stable span IDs for hover and click events.
  - Inline icons set `EtchTextSpan::icon_id`, `icon_size_px`, and `icon_color`.

### 4.2 Keycaps and avatars

- Use `<Kbd>⌘K</Kbd>` inline or as a separate control.
- `<Avatar name="Ada Lovelace" size={28} status="online" />` shows initials and a status dot. Set `src` for an image. Initials remain visible while the image loads. Set `shape` to `circle`, `squircle`, or `rounded`.

---

## 5. Interaction styles and text inheritance

### 5.1 Group hover and press

- Use the `group` prop, `cls="group"`, or a named group such as `cls="group/row"`. During drawing, `inlay_ui_draw_node` stores the group's hover and press state on the surface's group stack.
- Descendants can apply `group-hover:` and `group-active:` to these utilities:
  - `opacity-*`. For example, `opacity-0 group-hover:opacity-100` reveals an action on hover. Set `transition` to interpolate opacity.
  - `bg-*`, `text-*`, `border-*`,
  - `scale-*`, `translate-x-*`, `translate-y-*`.
- C++ evaluates these styles. An explicit event subscription can still invoke application code when the state changes.

### 5.2 `focus-within:*`

A container matches `focus-within:*` when `etch_focused_id()` identifies the container or a descendant. Use `focus-within:border-accent`, `focus-within:bg-*`, or `focus-within:ring-*` on an `<InputGroup>` or composite editor without a script focus handler.

### 5.3 Text inheritance

- The C++ draw stack stores `InheritedTextStyle` with color, font size, face, line height, and letter spacing.
- Set `color`, `fontSize`, or `fontWeight` on a box, row, column, card, button, tab, or option. Descendant text and icons inherit applicable styles unless they specify their own. Examples include `text-muted`, `hover:text-primary`, `group-hover:text-primary`, `text-sm`, and `font-medium`.

---

## 6. Exit motion and shared elements

### 6.1 Shared IDs and overlay visibility

- Set `heroId` to a nonempty string or a nonzero numeric ID. `src/inlay_ui.cpp` hashes strings with `inlay_fnv1a_32` and maps a zero hash to `1`. It passes the resulting value to `EtchBoxDesc::hero_id`.
- Use `<Presence open={open} exitScale={0.96} exitY={4}>...</Presence>` to animate removal. `<Modal>`, `<Popover>`, and `<Presence>` use `etch_presence` to track visibility.
- When `open` becomes false, keep drawing while `pres.visible` is true. Presence layers animate opacity, scale, and offset. During exit, pass pointer events through the layer. Modals handle their own backdrop and transitions. Section 12.2 describes snapshots for conditional children.

---

## 7. Icons and SVG paths

- `<Icon name="search" size={16} />` calls `etch_builtin_icon` and inherits the current text color. Override it with `color` or `cls="text-*"`.
- Use `<Icon path="M..." viewBox="0 0 24 24" />` or `<Svg>` for custom paths. Inlay caches paths per surface and registers them through `etch_register_svg_stroke_icon` or `etch_register_svg_icon`. See `kMaxCachedSvgIcons` for the limit.

---

## 8. Type declarations and visual checks

1. Keep `inlay_surface_export_dts` and `.inlay/inlay-env.d.ts` in sync with the runtime.
   - Check compound controls, menu and table children, input groups, dialogs, presence, text spans, keycaps, avatars, and SVG icons. Include `IconName`, `heroId`, positioning, insets, and group props. Check `group-hover:` and `focus-within:` utilities with `inlay-dev check`.
2. Review the `inlay-dev` toolbar, inspector, and examples.
   - Use ghost buttons for icon actions such as `sun`, `moon`, `refresh-cw`, `crosshair`, and `panel-left`. Separate related tools with spacing and background contrast. Avoid nested borders.
   - Capture light and dark PNGs in the ignored `.ci/` directory on `direct3d12` and `vulkan`. Inspect icons, baseline alignment, inline text, row hover actions, select menus, and active tab indicators.

---

## 9. Drawing with `<Canvas>`

Use `<Canvas>` to draw charts, gauges, waveforms, curves, and other vector graphics in TSX. Etch renders the geometry on the GPU.

### 9.1 JSX children and `onPaint`

Both forms record `CanvasCmd` commands and `EtchVec2` vertices in `s->tree.canvas_cmds` and `s->tree.canvas_points`.
1. Use JSX children such as `<CanvasArea>`, `<CanvasPolyline>`, `<CanvasRing>`, `<CanvasBezier>`, `<CanvasPath>`, `<CanvasPolygon>`, `<CanvasLine>`, `<CanvasRect>`, `<CanvasCircle>`, `<CanvasText>`, and `<CanvasIcon>`. You can also use the `Canvas` namespace or `ui.canvas` builders.
   ```tsx
   <Canvas width={340} height={58} viewBox="0 0 340 58" clip>
     <CanvasArea points={pts} baselineY={56} topColor="#6366f155" bottomColor="#6366f100" />
     <CanvasPolyline points={pts} color="#818cf8" thickness={2} />
     <CanvasRing center={[304, 30]} radius={20} thickness={3.5} startAngle={-90} progress={0.94} color="var(--etch-accent)" roundCaps />
     <CanvasText x={304} y={24} text="94%" fontSize={10} font="semibold" align="center" />
   </Canvas>
   ```
2. Use `onPaint={(ctx, view) => ...}` to record commands in JavaScript.
   - The recorder accepts positional arguments or options objects for `line`, `polyline`, `area`, `bezier`, `path`, `polygon`, `ring`, `rect`, `circle`, `text`, and `icon`. The `view` argument provides `width`, `height`, and `dark`.
   - `onPaint` runs during script rebuilds. `src/inlay_ui_canvas.cpp` replays the recorded commands in C++ during repaints. Idle frames and native hover feedback do not call `onPaint`.

### 9.2 Coordinates, drawing, and pointer events

- Pass `viewBox` as `"minX minY w h"` or `[minX, minY, w, h]`. The default uses the layout box dimensions. `etch_draw_after_layout` maps the view box into the current bounds with `sx = bounds.w / vb_w` and `sy = bounds.h / vb_h`. Clipping defaults to on.
- Inlay copies deferred draw data into the frame arena with `etch_frame_arena_alloc`. It resolves `var(--etch-*)` colors against the current theme. Etch draws through `etch_draw_line`, `etch_draw_polyline`, `etch_draw_area_series`, `etch_draw_bezier`, `etch_draw_filled_path`, `etch_draw_filled_polygon`, `etch_draw_ring`, `etch_draw_rect`, `etch_draw_text`, and `etch_draw_icon`.
- Use ordinary JSX children to overlay controls or labels. `onClick` and `onHover` receive `{ x, y, width, height, u, v, vx, vy, hovered }`. The `x` and `y` coordinates are local to the canvas. `u` and `v` are normalized to `[0, 1]`. `vx` and `vy` are view-box coordinates. `onHover` fires on entry, movement, and exit.

---

## 10. Layout animation and gesture release

Inlay uses Etch's layout transitions, pointer velocity, and spring APIs to continue motion after a drag.

### 10.1 Keyed child transitions

- Set `animateChildren` or `cls="animate-children"` on a `<Box>`, `<Row>`, `<Col>`, `<Card>`, or table with child rows. Inlay stores this flag in `NodeStyle::flags3`.
- This sets `EtchBoxDesc::animate_children`. When the list changes, Etch animates keyed children between their old and new positions in C++. Keep keys stable across sorts, filters, insertions, and removals.

### 10.2 Sheet snap points and dismissal

- `<Sheet>` uses `etch_begin_sheet` and `etch_end_sheet`. Set `open`, `edge`, `extent`, `snapPoints`, and `snapIndex` for placement. Use `onSnapChange` and `onClose` for state changes. Style the sheet with `backdropBlur`, `backdropColor`, `cornerRadius`, `inset`, `topInset`, and `zIndex`.
- Supply increasing fractions in `(0, 1]` or pixel extents such as `[280, 520]`. Inlay normalizes pixels against the larger of `extent` and the largest snap point. Etch uses release velocity to select a snap point or dismiss the sheet.
- For `edge="right"` or `edge="left"`, the inner column uses the active width minus the handle. Check the content at each snap point.

### 10.3 Swipe gestures

- Set `<Swipeable>`'s `axis` to `x`, `y`, or `both`. Configure `threshold`, `velocityThreshold`, `snapPoints`, `snapIndex`, `snapBack`, `dismissOnSwipe`, and `handoffLayout` as needed. Use `onSwipeLeft`, `onSwipeRight`, `onSwipe`, `onSnapChange`, or `onDragEnd` to observe changes.
- Pressing the foreground or a child interrupts the spring at its current offset. Child clicks remain available until the drag crosses the capture threshold and calls `etch_set_active`.
- Dragging beyond `minX`, `maxX`, `minY`, or `maxY` adds resistance. Use `leftBg`, `leftIcon`, `leftLabel`, `rightBg`, `rightIcon`, and `rightLabel` to show actions behind the sliding layer.
- On release, Inlay projects the position with `etch_pointer_velocity()` to choose a snap point or swipe action. It passes position and velocity to `etch_spring_vec2_handoff()` and optionally `etch_layout_handoff_offset()`. The layer stops requesting animation frames when the spring settles.

---

## 11. C API, stacking, and events

- `InlayUiKind` in `include/inlay/inlay_c.h` identifies controls and their children. See `INLAY_UI_TAB`, `INLAY_UI_SELECT_TRIGGER`, `INLAY_UI_OPTION`, `INLAY_UI_MENU_ITEM`, `INLAY_UI_TABLE_CELL`, `INLAY_UI_INPUT_GROUP`, `INLAY_UI_SPAN`, and `INLAY_UI_LINK`. Canvas commands use `INLAY_UI_CANVAS_LINE` through `INLAY_UI_CANVAS_ICON`. Gestures use `INLAY_UI_SWIPEABLE`. See [the header rules](../AGENTS.md) for allowed C99 includes.
- Absolutely positioned elements default to `z_index = 0` and paint in declaration order alongside siblings. Declare a background pill before its content and a corner badge after it. Use `zIndex`, `z-*`, or `-z-*` to override the order.
- `<MenuItem>`, `<Menu>`, and `<DropdownMenu>` pass `{index, value, label}` to `onSelect`. Read `event.value` for the command string. It defaults to the label. Selects and tabs pass a scalar value to `onChange`.
- Keep `CanvasProps`, `CanvasPaintContext`, `Canvas*Props`, `SheetProps`, `SwipeableProps`, `animateChildren`, and the `Canvas` namespace in the generated declarations. Respect the export buffer size checked by the tests.
- Check `tests/ui_tests.cpp`, `tests/consumer.c`, and `tests/consumer.cpp`. Run `sandbox_reactive_hmr`, `inlay_c_abi_smoke`, `inlay_downstream_consumers`, `inlay_repo_guardrails`, and `inlay_dev_cli_smoke` where enabled. Inspect light and dark renders on `direct3d12` and `vulkan`.

---

## 12. Runtime limits, lists, and selection

### 12.1 Pool growth and script limits

See `src/inlay_ui_internal.h` and `include/inlay/inlay_c.h` for initial sizes, growth limits, and watchdog defaults.
- `InlaySurfaceDesc::max_tick_ms` sets the interrupt threshold for runaway scripts. `InlaySurfaceStats::slow_ticks` counts ticks that exceed the soft frame budget. Exceeding the soft budget alone does not interrupt execution.
- Use `inlay_grow_pod` for surface pools. These include nodes, text, state, scripts, asynchronous actions, input buffers, slots, timers, selections, forms, container widths, and memoized entries. Store item counts in `uint32_t` fields outside `NodeStyle`.
- On LRU eviction or `inlay_surface_destroy`, release SVG cache entries with `etch_unregister_icon` so future loads can reuse their GPU slots.

### 12.2 Virtual lists, TSX, and unmount snapshots

- For `<VirtualList variableHeight estimatedItemHeight={48}>` and JSX rows without a fixed `itemHeight`, give each item one layout root. Etch measures completed layouts and maintains the row-height index, width invalidation, scroll anchors, and thumb drag behavior. Measurement runs without QuickJS. Model and plain-data rows have fixed heights.
- Keep `renderItem` pure. Provide the list height and a realistic row height or estimate. A fixed viewport can build the initial range and prefetch margin. Flexible lists learn their range from layout. Scrolling within the current window needs no rebuild. Crossing its edge can trigger a refill. Do not assume an exact callback count.
- `src/inlay_ui_jsx.cpp` lowers `[export] [const] enum Name { ... }` to immediately invoked functions while preserving line numbers. It supports numeric auto-increment, computed and self-referencing members, numeric reverse lookup, and string enums. For constructor parameter properties, it inserts `this.<name> = <name>` after `super(...)` when present.
- A `WeakMap` assigns stable per-function IDs to anonymous arrow components. This keeps their `useState` slots distinct during conditional rendering.
- `<Presence>{open && <Card/>}</Presence>` captures nodes, styles, text, and grid tracks while the child is mounted. When the child becomes `null` or `false`, Inlay replays the snapshot during exit. It releases the snapshot when the spring settles.

### 12.3 Selection groups, positioning, and paths

- Use `<SelectionGroup>`, `selectionGroup`, or `cls="select-text-group"` to select and copy across text blocks. Inlay wraps the subtree in `etch_begin_selection_group` and `etch_end_selection_group`. Descendant `<Text>` nodes default to selectable.
- Use `fixed` or `sticky` as a `position` value or class. These map to `ETCH_POSITION_FIXED` and `ETCH_POSITION_STICKY`. For absolute children, `scrollWithParent` or `cls="scroll-with-parent"` sets `EtchBoxDesc::absolute_scrolls_with_parent`.
- Use `gridCols="repeat(auto-fill, minmax(200px, 1fr))"`, `repeat(auto-fit, ...)`, or `grid-cols-[...]` for responsive tracks. Inlay computes columns from the measured container width in Etch's frame arena.
- `<CanvasPath>` and `ctx.path(...)` pass fill and stroke options to `EtchFilledPathDesc`. Set `fillRule` to `nonzero` or `evenodd`, `strokeCap` to `round`, `butt`, or `square`, and `strokeJoin` to `round`, `miter`, or `bevel`. Specify dashes with `strokeDash={[on, off]}` or `dashOn` and `dashOff`.

---

## 13. Widget state and staged reloads

- Build charts with `<CanvasArea>`, `<CanvasPolyline>`, `<CanvasRing>`, or `onPaint` inside `<Canvas>`.
- Keep `sizeof(NodeStyle) == 128`. Store widget data in `VirtualListSpec`, `TableSpec`, `TreeSpec`, `TreeItemSpec`, `TermWidgetSpec`, and `AvatarSpec`. Use `CoreNodeExtra` for shared flags and slot props. Avoid reusing unrelated flags or placeholder text to store widget state.
- Stage replacement trees in `RebuildTreePools`. Call `inlay_ui_commit_staged_pools` only after a successful rebuild. Keep the live tree, hook graph, and router history intact on failure. Preserve measured `@container` widths across reloads. Use `inlay_ui_reset_rebuild_pools`, `inlay_ui_destroy_rebuild_pools`, and `inlay_ui_destroy_transient_state` for cleanup.
- The host owns bound text buffers, documents and plugin hosts. Attach them to a surface and detach them before destruction. Each successful script swap starts a new set of editor and diff range subscriptions. A failed swap leaves the previous subscriptions intact.
- Keep widget logic in `src/inlay_ui_widgets_*.cpp` and `src/inlay_ui_canvas.cpp`. Share internal declarations through `src/inlay_ui_widgets_internal.h`.

---

## 14. Controls, media, routing, and host services

### 14.1 Grid placement

- Set `colStart`, `rowStart`, `colSpan`, and `rowSpan` on children. Use `gridAutoFlow="dense"` on the grid to fill gaps. Overlapping cells paint in `z_index` order. Classes include `col-start-*`, `-col-start-*`, `row-start-*`, `-row-start-*`, and `grid-flow-dense`.

### 14.2 Calendars, date pickers, and time fields

- A controlled date or range must satisfy the current constraints. An unavailable default starts empty. Changing constraints clears any invalid uncontrolled selection, including a pending range start, without emitting a user change event.
- `<Calendar>` and `<DatePicker>` support single dates and ranges. Set `mode`, `value`, `defaultValue`, `defaultMonth`, `min`, `max`, `disabledDates`, and `firstDayOfWeek`. `<Calendar>` also supports `headless`. The picker validates Gregorian leap years, localizes month and weekday names, and exposes `ETCH_A11Y_GRID` and `ETCH_A11Y_GRID_CELL`. It uses a desktop popover or a touch sheet.
- `<TimeField>` exposes `value`, `defaultValue`, `onChange`, and `onSubmit`. See `src/inlay_ui_widgets_pickers.cpp` for keyboard segment navigation and validation.

### 14.3 Sortable lists

- Give `<Sortable>` a `listId`, `group`, and `axis`. Give each `<SortableItem>` an `itemId`. `onReorder` receives `{ from, to, fromList, toList, item }`.
- `src/inlay_ui_widgets_sortable.cpp` handles dragging, cross-list previews, touch long presses, scroll takeover, and drop animation in C++. Use Alt+Arrow to reorder within a list.

### 14.4 Signals

- Use `createSignal`, `useSignal`, `createMemo`, `createEffect`, `useSignalEffect`, and `batchSignals` for reactive state. Bind `<Text>` with `bindText`. Use `bindValue` on `<Input>`, `<Slider>`, and `<Progress>`. These bindings update native text and values in place without rebuilding the JSX tree.

### 14.5 Video and animated images

- `<Video>` plays authorized local MP4 assets through Etch's `VideoSurface` with `ETCH_ENABLE_NATIVE_VIDEO=ON`. Set `src`, `playing`, `loop`, `muted`, `volume`, `controls`, `playbackRate`, and `currentTime`. Subscribe to `onTimeUpdate`, `onEnded`, and `onError` as needed. The seek control exposes `ETCH_A11Y_SLIDER`. `etch_video_surface_audio` synchronizes PCM audio with mute, gain, seeking, and playback rate.
- `onError` reports `video-unavailable` for a missing or unsupported source and `audio-unavailable` for failed or unsupported audio output. An uninterrupted failure dispatches one event per mounted source.
- `src/inlay_ui_widgets_media.cpp` schedules GIF and WebP frames through Etch's native deadlines. `<Image>` respects reduced motion and suspends hidden animations without JavaScript timers.

### 14.6 Routes and host history

- Set `initialPath` and `fallback` on `<Router>`. Use `<Route>` and `<Outlet>` for nested layouts. Set `to` on `<Link>` and add `replace` to replace the current history entry. Routes support `path`, `layout`, `title`, `focus`, `component`, `render`, and `guard`. Read navigation state with `useRouter()` and `useParams()`.
- `InlaySurface` retains history across reloads. The router supports nested layouts, detects guard cycles, restores per-route focus, and drives `<NavigationStack>` transitions. Connect native navigation or browser hash history through `inlay_surface_set_route_callback`, `inlay_surface_push_deep_link`, `inlay_surface_replace_deep_link`, and `inlay_surface_move_history`.

### 14.7 Optional device services

- Enable `Inlay::inlay_extra` with `-DINLAY_ENABLE_EXTRA=ON`. The default is `OFF`. Attach the host with `inlay_extra_attach(surface, &host)` and authorize each request. Pass events from `inlay_surface_poll_async_action` to `inlay_extra_handle`, then call `inlay_extra_drain`.
- Scripts can import `share`, `pickPhotos`, `pickFile`, `releasePick`, `nextDeepLink`, `notify`, `pushToken`, and `authenticateBiometric` from `inlay:extra`.
- `share` returns an `outcome` of `presentation_requested`, `target_selected`, or `completed`. File and photo picks return `{ locator, lease }`. A zero lease means the host or OS controls access. Each surface can retain up to 16 picks. Call `releasePick(result)` when finished with a temporary file. Shutdown releases remaining leases. Incoming deep links and push tokens require `accept_incoming` validation and an active waiter. Discard unsolicited events.
- Enabling device services in the mobile host also requires `-DINLAY_MOBILE_EXTRA_HOST=ON` and an explicit `INLAY_MOBILE_EXTRA_CAPABILITIES` allowlist.

### 14.8 Mobile startup

In debug builds, the mobile host checks `INLAY_DEV_SERVER_URL` once at startup. If configured, it requests the bundle from `inlay-dev serve`. If the URL is unset or the request fails, it loads the packaged `app.inlaybundle`. See [mobile bundles](QUICKSTART.md#mobile-portals-and-app-bundles).

### 14.9 Signing, updates, and app data

- Generate a key pair with `inlay-dev keygen`. Sign a bundle with `inlay-dev sign` or pass `--key`, `--app-id`, and `--version` to `inlay-dev package`. Signing uses Ed25519 through Monocypher. Use `--delta-from` with `sign` for a delta patch.
- `<inlay/inlay_updater_c.h>` and `inlay-release` manage a three-slot update store. Set `--update-store` to a private directory. Use `--stage-update` for a local signed bundle or `--update-port` for a loopback port. The updater tracks the highest accepted version, handles native version changes, and can replace a staged update whose file is missing. The desktop host confirms startup on `ETCH_WINDOW_RENDER_SUBMITTED`. A skipped or failed frame leaves the trial unconfirmed.
- Pass an existing private directory to `--app-data` for persistent `localStorage`. The updater provides no internet transport or general JavaScript filesystem access.

