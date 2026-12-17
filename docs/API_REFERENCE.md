# Inlay TSX API Reference

This guide summarizes the runtime surface declared in `src/inlay_surface.d.ts` (exported into any project via `inlay-dev types`). Every runtime global below is injected automatically by the QuickJS-NG host — no `import React` or npm bundler is required.

---

## 1. CLI Commands (`inlay-dev`)

| Command | Purpose |
|---|---|
| `inlay-dev init [dir] [--template palette\|counter\|todo\|workbench\|settings\|folio]` | Scaffold a runnable TSX project with `app.tsx`, `tsconfig.json`, and `.inlay/inlay-env.d.ts`. |
| `inlay-dev run [dir]` | Launch native GPU preview with live HMR. Passing a directory directly (`inlay-dev my-app`) is equivalent. `--headless out.png --dpi 1.25` scales the output in device pixels while keeping `--width` and `--height` logical. The headless scale defaults to 1 and accepts values from 1 through 4. |
| `inlay-dev test <dir\|file.test.js> [--width px] [--height px]` | Run headless GPU interaction & accessibility tests using `inlay:test`. |
| `inlay-dev check [dir] [--design [--fix]]` | Check types against the current SDK and report unsupported static utilities at their source location (Node.js + TypeScript 5.1+). |
| `inlay-dev types [dir]` | Sync `.inlay/inlay-env.d.ts` & `tsconfig.json` matching this `inlay-dev` build. |
| `inlay-dev package [dir] --target windows\|macos\|linux --out <dir>` | Build a self-contained native desktop application bundle. |
| `inlay-dev bundle [dir] -o app.inlaybundle` | Pack TSX sources and assets into a single bytecode/resource bundle. |
| `inlay-dev keygen / sign / serve` | Generate Ed25519 keys, sign `.inlaybundle` artifacts, and serve signed OTA updates locally. |

---

## 2. Reactive State & Hooks

### Fine-Grained Signals (Recommended for Hot Paths)
- `createSignal<T>(initial: T): Signal<T>` — module-level reactive signal (`get()`, `peek()`, `set(value)`, `map(fn)`).
- `useSignal<T>(initial: T): Signal<T>` — component-scoped signal persisted across renders and HMR.
- `createMemo<T>(read: () => T): ReadSignal<T>` — cached derived value recomputed only when read signals change.
- `createEffect(fn: () => void | (() => void)): () => void` — reactive effect tracking signal reads.
- `useSignalEffect(fn: () => void | (() => void), deps?: readonly unknown[]): void` — component-scoped signal effect.
- `batchSignals(fn: () => void): symbol` — coalesce multiple signal writes into a single leaf update (return from synchronous handlers to skip full-tree rerender).

Reactive leaf binding: pass a `ReadSignal` or `sig.map(v => String(v))` as `<Text>` child (`<Text>{count.map(v => String(v))}</Text>`) or reactive `bindText`/`bindCls` prop to patch leaf primitives without running a full component render.

### Familiar Hooks & Context
- `useState<T>(initial: T | (() => T))`
- `useReducer<S, A>(reducer, initial)`
- `useRef<T>(initial: T)`
- `useMemo<T>(factory, deps)`
- `useCallback<F>(fn, deps)`
- `useEffect(effect, deps)`
- `createContext<T>(defaultValue)` / `useContext<T>(ctx)`

### Control Flow, Routing & Error Isolation
- `<Show when={cond} fallback={...}>{children}</Show>`
- `<For each={itemsOrSignal} fallback={...}>{(item, idx) => ...}</For>`
- `<Router initialPath="/">`, `<Route path="/..." element={...} />`, `<Outlet />`, `useRouter()`, `useParams()`
- `<ErrorBoundary fallback={(err, reset) => ...}>{children}</ErrorBoundary>`

---

## 3. Core Layout & Styling (`cls`)

Common props include `id`, `key`, `cls`, `style`, `ariaLabel`, `role`, and layout props (`width`, `height`, `minWidth`, `maxWidth`, `flexGrow`, `gap`, `padding`, `margin`, `align`, `justify`, `radius`, `bg`, `color`, `borderWidth`, `borderColor`).

### Containers
| Tag | Role |
|---|---|
| `<Box>` | Generic block / styled container |
| `<Row>` / `<Col>` | Horizontal / vertical flex layout |
| `<Box cls="grid-cols-2 md:grid-cols-4">` | Responsive grid |
| `<Row wrap>` | Wrapping flex flow |
| `<Scroll>` | Native GPU clipped scroll region with momentum & scrollbars |
| `<Split>` | Resizable split pane |
| `<DockSpace>` | Dockable workspace layout |
| `<VirtualList>` | Windowed rows (`count`, `itemHeight`, `renderItem`, `overscan`). Scrolling within the prefetched window is native. Crossing it runs `renderItem` for new rows. For uneven JSX rows set `variableHeight` and `estimatedItemHeight`; Etch measures each row root and uses measured offsets for scroll-to-row. |
| `<Spacer>` / `<Divider>` | Flexible space / hairline separator |

### Semantic `cls` Utility Tokens
- **Surfaces & Colors**: `bg-canvas`, `bg-surface`, `bg-elevated`, `bg-subtle`, `bg-accent`, `bg-danger`, `bg-success`, `bg-warning`, `text-fg`, `text-muted`, `text-accent`, `text-on-accent`, `border-subtle`, `border-strong`, `border-accent`
- **Sizing & Spacing**: `w-full`, `h-full`, `flex-1`, `p-*`, `px-*`, `py-*`, `m-*`, `gap-*`, `rounded-sm|md|lg|xl|full`
- **Typography**: `text-2xs|xs|sm|base|lg|xl|2xl`, `font-normal|medium|semibold|bold`, `font-mono`, `truncate`; use `<Text selectable>` for selection
- **Zero-JS State Variants**: `hover:*`, `active:*`, `focus:*`, `focus-within:*`, `group`, `group-hover:*`

---

## 4. Controls, Rich Content & Overlays

### Visual contracts

- Use `type-title`, `type-heading`, `type-body`, `type-label` and `type-caption` for size and face, independently of color. Within a class string later declarations override earlier ones. Explicit props override utility defaults. `radius` takes precedence over `cornerRadius` on boxes.
- `Button`, `Input`, `Checkbox`, `Toggle` / `Switch`, `RadioGroup`, `ToggleGroup`, `Tabs`, `Select`, `Combobox` and `Slider` use Etch desktop and touch metrics for `size="sm"`, `"md"` (default) and `"lg"`. Group sizes describe each row or segment. A slider with a visible label or readout reserves additional header space. Use `showValue={false}` and an accessible name for a single track.
- A switch's `trackWidth` and `trackHeight` customize the painted track independently of the pointer target. An explicit width/height pair can also request compact geometry. Use `cls="touch-target"` to enforce a touch minimum on explicitly sized controls.
- `secondary` names the neutral default button. A ghost button accepts an enabled fill; its disabled shell stays clear.
- `hidden` removes a node from layout and paint. `flex` and `grid` clear class-level hiding, independent of the explicit visibility props. Pair `hidden md:flex` with `md:hidden`. Viewport prefixes: sm, md, lg, xl. Container prefixes: @sm, @md, @lg under `@container`.
- `check` validates literal `cls`, `className` and conditional literal branches on native tags. It does not evaluate computed strings, run application code or test visual fit.

### Desktop windows and feedback

See [desktop windows and feedback](QUICKSTART.md#desktop-windows-and-feedback). Use `--system-frame` to opt into system decoration; `--borderless` includes the integrated frame in headless previews. `--chromeless` hides the development tools. A button can take a direct `tooltip="Description"` or use a `<Tooltip tip="Description">` wrapper. Use `await t.hover(query)` or `await t.move(x, y)` and advance the delay with `await t.frame(32)`.

### Interactive Controls

- On custom `Box`, `Row`, `Col` and similar containers, `focusable` sets a Tab stop. `focusable={false}` keeps pointer clicks but skips Tab. Omit it to infer focus from click or focus handlers. Disabled containers cannot opt in.
- `aria-describedby="hint details"` (or `ariaDescribedBy`) reads the current visible text of those IDs in order. Missing or hidden targets are skipped. A nonempty `ariaDescription` or `aria-description` takes precedence. For inputs and selects, descriptions extend the accessible label and preserve the field value.
- `<Button variant="default|primary|secondary|ghost|danger" disabled={...} onClick={...}>`
- `<Input id="..." value={...} placeholder={...} multiline={...} password={...} onChange={...} onSubmit={...} />`
- `<Toggle checked={...} label="..." onChange={...} />`
- `<Checkbox checked={...} label="..." onChange={...} />`
- `<RadioGroup items={...} value={...} onChange={...} />`
- `<Slider value={...} min={0} max={100} step={1} onChange={...} />`
- `<Progress value={0..1} />`
- `<Tabs value={...} onChange={...}><Tab value="a" label="Overview">...</Tab></Tabs>`
- `<Select value={...} onChange={...}><Option value="x" label="Option X" /></Select>` (also supports compound `<SelectTrigger>` + `<Option>`)
- `<Combobox>`, `<DatePicker>`, `<ColorPicker>`, `<ToggleGroup>`, `<Accordion>`

For Select and Combobox, `items` accepts strings or `{label, disabled?}` entries and reports the zero-based index in both `onChange` and `Form.onSubmit`, even for repeated labels. Child `Option` elements can supply explicit string or finite numeric values (exact up to `Number.MAX_SAFE_INTEGER`), which round-trip with their type in `onChange` and `Form.onSubmit`. An `Option` without `value` uses its zero-based source index in both callbacks. Avoid assigning an explicit numeric value that collides with an implicit index; this is a render error. When updating an open list, give each Option a stable `key` or `id`. Disabled form fields are excluded from validation and submission. `Checkbox` and `Toggle` apply `color` to the label text; `Toggle` uses `onColor` for the active track. `Accordion` and `TreeItem` pass a `boolean` to `onToggle`. Use `ariaLabel` for the field name and `placeholder` for its empty value. The outer ID identifies the actual ComboBox trigger. Enter opens the list; Up/Down skip disabled options, Enter commits, and Escape cancels. Home/End navigate a non-editing list. In search, Home/End remain text-editing keys. Tabs and horizontal groups respect reading direction. ToggleGroup uses `value` for a single choice or `multiple values={...}` for a string array.

Hidden choices, tabs, and menu entries are excluded from presentation and interaction without renumbering the remaining source indices. Required text fields reject Unicode whitespace-only values. URL fields require an HTTP(S) authority with a host. Changing Form.resetKey clears validation errors, not the current field values.

A Table with a valid `sortColumn` is controlled: `onSort` requests a change and the host accepts it by updating the sort props. Omit the column for native sorting. A disabled table ignores header activation and row events.

### Rich Content & Media
- `<Text>`, `<Span>`, `<Link href="..." onClick={...}>`, `<Badge>`, `<Kbd>`, `<Icon name="..." size={16} />`
- `<Doc markdown={md} />` — native CommonMark/GFM + TeX math + Mermaid diagrams
- `<CodeEditor buffer="editor" language="typescript" />` with a host-registered buffer
- Model-backed `VirtualList` and `Tree` use unique nonzero 64-bit row keys for focus and selection (zero falls back to the index). Their `onSelect` events carry `{index, rowId, label}` and trees also report `depth` and `expanded`. Above `Number.MAX_SAFE_INTEGER` the ID is a decimal string; compare via `String(rowId)` to keep exact identity. Data-array lists report `{index}`, and declarative `TreeItem` reports `{label, open}`. A tall model tree without an explicit height uses a scrollable window.
- `<Table>`, `<Tree>`, `<Card>`, `<Avatar>`, `<Skeleton>`. A table column's `numeric` flag controls comparison and tabular figures independently of column position.
- `<Image src="..." fit="cover|contain" />`
- `<Video src="movie.mp4" controls onError={setPlaybackError} />` requires a host media policy and an Etch build with `ETCH_ENABLE_NATIVE_VIDEO=ON`. The Windows and macOS CLI builds enable local MP4 previews. For a [desktop package](QUICKSTART.md#include-local-media-in-a-desktop-app), list the project-relative MP4 path in `inlay.release.json`. The desktop runner reads only bundled media; embedded hosts supply their own policy. On Linux, build from source with GStreamer and the appropriate codecs. The native bar supports play and pause. It adds a seek slider when the duration is known. A fixed height includes the controls. `onError` receives `video-unavailable` if the source cannot open or `audio-unavailable` if audio output fails. A persistent failure emits once, not on every frame.
- `<Canvas width={...} height={...} onPaint={(ctx, view) => ...} />` — immediate GPU 2D vector drawing

### Overlays & Motion
- `<Portal>`, `<Dialog open={...} onClose={...}>`, `<Sheet>`, `<Popover>`, `<Tooltip tip="...">`, `<Toast>`, `<ContextMenu>`, `<Menu>` / `<MenuItem>`
- `<Presence>` and style transitions — spring/tween motion evaluated natively on C++/GPU without waking JS

---

## 5. Host Bridge & Platform Services

- `action(name: string, payload?: unknown)` — emit a typed host action handled by the embedding C/C++ app (`InlayActionCallback`).
- `request(name, payload)` — registered async host action. Use `fetch` for HTTP with a host-authorized network extension.
- `clipboardRead()` / `clipboardWrite(text)` / `clipboardReadImage()`
- `openUrl(url)` / `notifyDesktop(title, body, options?)` / `openFileDialog(opts)`
- `registerCommand(cmd)` / `setUiZoom(factor)`

---

### Design review and motion contracts

`inlay-dev check [dir] --design` uses the TypeScript AST for source positions and the real Etch theme and utility resolver for literal contrast. No app module is evaluated. Plain `check` and `check --design` are read-only. `--design --fix` edits eligible in-project sources, never package imports or generated declarations, and runs the checks again. A nonzero status after edits means more work is needed.

| Code | Review | Action |
|---|---|---|
| INLAY101 | Unnamed icon-only button, input, select or combobox | Name its purpose. Fix mode copies an existing literal icon-button tooltip. |
| INLAY102 / 103 | Multiple base type roles or tiny literal text | Choose a single role, reserve smaller text for metadata. |
| INLAY104 | Animated slot with no explicit identity | Add a stable ID or key independent of the revision. |
| INLAY105 | Insufficient contrast on a literal opaque Text background in a built-in theme | Use matching semantic foreground and background. Dynamic styles, ancestor composition, images and overlays require inspection in context. |
| INLAY106 | Flexible text column in a row can push siblings out | Fix mode adds `min-w-0` to a direct literal class; wrap or truncate according to the content. |
| INLAY107 | A card or visibly framed group inside another panel | Remove the inner frame. Use a heading, whitespace or one divider. Popups and custom component boundaries start a new scope. Manual review only. |

Use `type-display`, `type-title`, `type-heading`, `type-body`, `type-detail`, `type-label`, `type-caption`, `type-metric` or `type-code`. Explicit `lineHeight` wins. Use `bg-wash-accent text-ink-accent` for paired colors, or replace `accent` with `neutral`, `success`, `warning` or `danger`. `material` on a box resolves `inset`, `panel`, `raised`, `floating` or `dialog` from the current theme before local overrides. Shadow presets use theme shadow strength; high contrast relies on borders.

On stable containers use `revealKey={revision}` to reveal new content without a first-mount flash. Use `Presence` for animated removal, `animateLayout`/`animateChildren` for small displacements and `motion="view"` (also `layout`, `feedback`, `overlay`, `notice`) to set the recipe. Retain IDs during motion. `Toast` supports `stackIndex`, `offsetX` and `offsetY` (explicit offsets replace automatic positioning relative to the anchor). Keep notifications clear of the action row. See [Folio](../examples/folio/app.tsx) and its [interaction test](../examples/folio/app.test.js).

### Keyboard and overlay behavior

- Use `<Menu open={open} onOpenChange={setOpen}>` for a controlled menu. In a composable menu, arrow keys skip disabled items and separators; Enter confirms the focused item. Disabling a `BottomTabBar` disables all of its tabs.
- Open menus respect parent disabled state. The active menu owns arrow navigation, follows keyed entries across reordering, and scrolls to reveal the highlighted row. Registered overlays resolve keyboard ownership by stacking order across popovers, menus, sheets and dialogs.
- Inline links expose their full label (or explicit ariaLabel) and a single Tab stop even with hoverable child spans. Enter activates the link. The click payload is the original `href` (including an empty string), or `null` when absent.
- Sibling sheets resolve Escape by z-index, with the later sheet winning ties. A sheet with `dismissOnEscape={false}` keeps Escape from dismissing a lower sheet. Backdrop dismissal is controlled separately by `dismissOnBackdrop`.
- `fuzzyMatch(pattern, candidate)` returns UTF-16 offsets in `positions` for all matched Unicode scalars.

## 6. Headless Testing (`inlay:test`)

Use `inlay-dev test . --matrix --json` for six independent viewports and themes. JSON has an `ok` verdict and a `views` array with the regular test report for each run. Add `--reduced-motion` to exercise the native system preference override, or `--renderer vulkan` to select the other backend. To capture a single case use `--width 390 --height 640 --dark --out-png state.png` without `--matrix`.

Export `render` from your test module and register async test cases:

```js
import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("submit updates list", async t => {
  await t.expectActionable({ id: "add" });
  await t.type({ id: "entry" }, "hello");
  await t.click({ id: "add" });
  const res = await t.find({ text: "hello" });
  expect(res.found).toBeTruthy();
});
```

The CLI generates `.inlay/inlay-test.d.ts` alongside the app declarations for typed test entries. `t.get(query)` requires a matching node. `t.find(query)` returns a result discriminated by `found`; `t.queryAll(query)` returns matching nodes. A match includes `id`, `role`, `label`, `value`, `bounds`, `focused`, `expanded`, `selected`, `checked`, `disabled` and `invalid`.

`t.expectActionable(query)` moves the pointer and requires a named, enabled target within the viewport whose center is visible and receives native hover. Verify the effect of a click separately. `await t.settle()` advances the native clock until two consecutive frames report zero active animations. It throws when the frame budget is exhausted (default 120; pass `t.settle(maxFrames)` to set a budget). Future timers do not block it. Both it and `t.frame()` report `frames` advanced, `idleJsTicks` during the action, final `animations`, and `nextTimerMs` (negative when no deadline is scheduled). Use `t.frame(count, dt)` for a specific intermediate pose, delayed work, or a looping animation.

`t.expectInViewport(query)` returns bounds or fails for a missing, empty or out-of-viewport rectangle. It does not test occlusion; follow with `t.click` and a state assertion. Exercise both narrow and wide layouts with `inlay-dev test . --width 390 --height 640` and `inlay-dev test . --width 1100 --height 720`.
