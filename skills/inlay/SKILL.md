---
name: inlay
description: Build, test, type-check, and package native GPU desktop/mobile apps with Inlay (TSX + QuickJS-NG + Etch GPU engine). Use when authoring or editing Inlay TSX apps, writing inlay:test suites, or running inlay-dev CLI commands.
---

# Inlay TSX Development Skill

Inlay renders TSX directly on a pure C++20 GPU engine (`Etch` + SDL3 GPU + QuickJS-NG) with zero Node.js runtime, zero browser/WebView shell, fine-grained Signals, and zero JS execution on idle/animation frames.

## Design the screen before the tree

1. Identify the action that must stay reachable in the narrowest window. Give it a stable `id`. Reserve the trailing action's space; let the middle label wrap (`flex-1 min-w-0`). Keep the header and composer outside the scrolling region. A `Scroll` and its child column both need `w-full` for a full-width list.
2. Reuse app components and their states. Start a new list with `inlay-dev init tasks --template todo`; `ui/ListPage.tsx` owns the reading width, title, row slots and filters. Use `--template workbench` for a secondary pane with a narrow-window route back. Extract one repeated pattern at a time into the app's `ui/`.
3. Choose roles (`type-title`, `type-heading`, `type-body`, `type-label`, `type-caption`) and semantic colors before tweaking pixels. Use the same `size="sm"`, `"md"` or `"lg"` for actions, inputs and choices on one row. Use primary for the main action, secondary for a visible alternative and ghost for inline actions. Keep selection distinct from the primary action. Give icon-only actions a meaningful `ariaLabel`.
4. Group by spacing first. Separate repeated rows with `border-b border-line` when needed; reserve bordered/elevated surfaces for content that actually sits above its neighbor. On narrow screens, move secondary detail to a reachable view; use `hidden md:flex` and `md:hidden` for alternative layouts. `hidden` omits a subtree from drawing/layout, not from construction. For large data, virtualize.
5. Check the actual first screen, a long translated string, the empty state and keyboard focus. Look at both renders. Test `await t.expectActionable({id: "add"})` on critical controls before interacting. Replace `my-app` with the project path:

```sh
inlay-dev check my-app --design
inlay-dev test my-app --matrix --json
inlay-dev test my-app --matrix --reduced-motion --json
inlay-dev test my-app --width 390 --height 640
inlay-dev test my-app --width 1100 --height 720
inlay-dev run my-app --no-types --chromeless --width 390 --height 640 --light --headless narrow.png
inlay-dev run my-app --no-types --chromeless --width 1100 --height 720 --dark --dpi 1.5 --headless desktop.png
```

Use an ignored output directory for the PNGs. `check` diagnoses unsupported static utilities on built-in JSX tags (including literal conditional branches). Verify computed classes, visibility and content fit in the preview.

## Forms and preferences

## Library, detail and command surfaces

Start with `inlay-dev init reader --template folio` for a queue, collection or master/detail workspace. `ui/Library.tsx` contains editable `Sidebar`, `DataTable`, `Details`, `CommandPanel`, `EmptyState` and `Notice`. Change the content and the actions together. Keep one source of truth for selection and resolve the selected ID against the filtered rows. The sample uses small rich records; choose native `Table` or `VirtualList` for large collections.

- Choose a reading order before adding panels. `type-title` identifies the current task; `type-heading` marks a section. `type-body` is for paragraphs, `type-detail` for rows, `type-label` for controls and `type-caption` for metadata. Use `type-code`, `type-metric` and `type-display` only when content needs them. Roles supply face, size and leading; `lineHeight` remains explicit.
- Pair `bg-wash-success text-ink-success` (also neutral, accent, warning, danger). Start with one continuous surface. Use headings, aligned columns, space and sparse dividers. Keep rows and preview sections flat. Review nested cards (`INLAY107`); keep them only when they convey distinct surfaces. Use `material="floating"` for a menu and `dialog` for a modal. Draw a layered illustration inside one clipped Canvas so the renderer can composite its rounded silhouette once.
- Preserve a stable slot: `<Col id="preview" revealKey={record.id}>…</Col>`. Use `animateChildren` for order-preserving insertion/removal. On wholesale sorting, reveal the new ordering as one unit; crossing text rows are unreadable. Native `motion` roles are feedback, layout, view, overlay and notice. Check the first frame, a mid-transition sample, a rapid reversal and rest. Leave native titlebar chrome enabled; include `--borderless` in the headless screenshot to inspect it.
- Run `inlay-dev check . --design`. Fix errors. Review advisory typography and panel warnings in context. `--design --fix` writes narrow, mechanical edits (copy a literal icon tooltip into a missing accessible name; add `min-w-0` to an eligible flexible text column; adjust severely low contrast on explicit opaque hex pairs), then rechecks. Inspect the diff and render both themes. Static analysis skips computed colors and does not predict layout. Inspect both themes at a phone width, a breakpoint and a wide width.
- Use `axis="vertical"` for vertical Tabs or Slider. Use `<Slider range value={pair} onChange={setPair} lowerLabel="Minimum" upperLabel="Maximum" />` with a typed number pair. Save expensive changes in `onChangeEnd`. For external Combobox results, set `filterable={false}`, drive `onQueryChange` and `loading`, and discard outdated responses. Supply `emptyText` and `errorText`.
- Run `inlay-dev test . --design --fix --matrix --trace --json` on an editable test project to apply eligible fixes and rerun checks and views. Edits persist on failure. Leave out `--fix` for read-only validation.
- Use `t.audit([{query:{id:'save'}, minSize:32}, {query:{id:'caption'}, contrast:4.5}])` to collect independent issues. Use `expectAudit` in CI. Record only synthetic inputs with `t.record` and run the resulting JSON with `t.replay` on a known starting state. The recorder includes typed text. See tests/fixtures/frontier_audit.test.tsx.
- For wide data use `fixed: "left"` or `fixed: "right"` on any column. For editing use `DataGrid` from `inlay:grid` or `RichEditor` from `inlay:rich`; keep the model stable. See examples/editorial and docs/EDITING.md. Use `onCellClick` to resolve the source row and key. See `examples/review` for a compact list alternative. Verify drag and keyboard behavior, use `t.expectTarget` for dimensions and center hit testing, and use `t.expectContrast` on isolated glyphs only. Read back computed labels and check effects after each action.
- For the main action, run `await t.expectActionable({id:"mark"})` before and during transient notifications. It moves the pointer to the center, checks a name, enabled state, viewport, clip and native hit testing. Then click and assert the actual change. Use `t.expectInViewport` for non-interactive content. Check `idleJsTicks` on `t.frame`, `animations` after settling and `nextTimerMs` for delayed work. Test Tab, Enter, Escape, no results, long text and focus return. Avoid replacing a hidden primary action with a keyboard-only shortcut.
Start a settings screen with `inlay-dev init preferences --template settings`. The editable `ui/Settings.tsx` defines the page width, a scrolling body, a fixed action row, sections and fields. Keep domain labels, defaults and persistence in the app. `NotePreview.tsx` is an example of previewing a draft, not a required panel.

- A `Field` pairs one label with an input, select or segmented choice. Put the hint or error below the control. A `Preference` pairs a wrapping description with one trailing switch or checkbox. Pass the visible label as `ariaLabel` to the control; visual proximity alone does not name it.
- Use `@container` on the actual field column and `@md:flex-row` on the field. A wide window may still have a narrow field column beside a preview. Reflow one instance of each control; preserve IDs, focus, typed text and selection.
- Pick one size for a row. Use `trackWidth` and `trackHeight` to tune a switch's paint. A `Slider` beside a separate value label can use `showValue={false}` with `ariaLabel`. Let touch density provide the larger hit target.
- Use checkboxes for independent selections, a switch for an on/off setting, a short `ToggleGroup` for visible alternatives, `Select` for a longer list, and `Combobox` when search helps. Use `<Option value="stable-key" label={...} />` if order may change. `items` on Select reports an index. Keep translated labels out of stored values.
- With Save/Cancel, preview the draft and restore the last save on Cancel. Restore defaults edits the draft. Disable Save until valid and dirty. Show errors beside the affected field and leave the draft intact after a failed write.
- In tests, `await t.get({id: "start"})` fails on a missing node and returns its role, value and states. For optional content use `t.find` and narrow on `found`. Check Tab → Enter → Down → Enter, Escape without a change, and switching locale mid-edit. Use `await t.settle()` for finite native transitions. It waits for two quiet frames, with a bounded frame budget. Use `t.frame(count)` for a deliberate intermediate pose, a looping view or a timer.

## Desktop windows and feedback

Start with the integrated, borderless title bar. Both the developer window and packaged desktop runner create the drag strip, resize edges and system buttons. Keep the application header in the content area. `--chromeless` hides the developer tools; `--system-frame` uses OS decorations. Offscreen images show only app chrome and any enabled tools by default. Include the actual title bar with `--borderless`.

Use `variant="ghost"` on toolbar and row actions. Reserve the raised style for decisions. For an icon-only action, set an accessible name and describe the effect in `tooltip`: `<Button id="export" icon="download" variant="ghost" ariaLabel="Export" tooltip="Save a copy as PDF" onClick={exportPdf} />`. A compound target can use `<Tooltip tip="Save a copy as PDF">...</Tooltip>`. Avoid nested tooltips. The native host handles delay, keyboard focus, Escape, positioning and foreground contrast.

Keep the button ID, padding, border width and elevation stable through hover, press and release. Use native state colors (`hover:bg-hover`, `active:bg-selected`, `hover:text-fg`) and `transition-colors` for explicit color overrides. Changing the tree, geometry or shadow preset on pointer entry causes jumps. Verify a stationary hover with `await t.hover({id: "export"}); await t.frame(32); await t.expectInViewport({role: "Tooltip", text: "Save a copy as PDF"})`. Move away with `await t.move(0, 0)`.

## 1. Setup & Verification Commands

- Scaffold a new project:
  `inlay-dev init my-app [--template palette|counter|todo|workbench|settings|folio]`
- Live preview with HMR:
  `inlay-dev run my-app` (or `inlay-dev my-app`)
- Headless GPU test suite (`app.test.js`):
  `inlay-dev test my-app`
- Type and static utility check against the current SDK (Node.js + TypeScript 5.1+):
  `inlay-dev check my-app`
- Regenerate `.inlay/inlay-env.d.ts` after upgrading `inlay-dev`:
  `inlay-dev types my-app`
- Package standalone native desktop app:
  `inlay-dev package my-app --target windows|macos|linux --out dist`

Always run `inlay-dev test <dir>` (and `inlay-dev check <dir>` when TypeScript is available) after every code change. Never claim an app works without running `inlay-dev test`.

## 2. Project Layout

A standard Inlay TSX project contains:
- `app.tsx` — exports `render()` (or `render(state)`) returning a `JSX.Element` tree
- `app.test.js` — headless interaction tests importing `{ test, expect } from "inlay:test"` and re-exporting `{ render } from "./app.tsx"`
- `.inlay/inlay-env.d.ts` & `tsconfig.json` — auto-generated by `inlay-dev init` / `inlay-dev types` for IDE autocomplete

## 3. Core Authoring Rules

1. **No DOM or HTML tags.** Never emit `<div>`, `<span>`, `<p>`, `<button>`, `<input>`, `<a>`, or `<img>`. Use `<Box>`, `<Row>`, `<Col>`, `<Box cls="grid-cols-2">`, `<Row wrap>`, `<Scroll>`, `<Text>`, `<Button>`, `<Input>`, `<Link>`, `<Image>`.
2. **Use Signals for live updates.** `useSignal<T>(init)` and `createSignal<T>(init)` return a `Signal<T>` object with `.get()`, `.peek()`, `.set(v)`, and `.map(fn)` (not a `[get, set]` tuple). Bind `<Text>{sig.map(...)}</Text>` and return `batchSignals(() => ...)` from hot event handlers to patch leaves without rebuilding the tree.
3. **Prefer `cls` design tokens over raw hex colors.** Use semantic tokens (`bg-canvas`, `bg-surface`, `bg-subtle`, `bg-accent`, `text-fg`, `text-muted`, `border-subtle`) so dark/light themes and native accent colors stay consistent.
4. **Use zero-JS interactive utilities.** `hover:*`, `active:*`, `focus:*`, `focus-within:*`, `group`, and `group-hover:*` execute entirely in C++ without waking QuickJS.
5. **Virtualize large collections.** Use `<VirtualList count={rows.length} itemHeight={32} renderItem={i => <Text>{rows[i].title}</Text>} />` in a bounded region.
6. **Assign stable `id` props and explicit `w-full` on flex rows.** Every testable control (`Input`, `Button`, `Toggle`, `Select`, `Tabs`, `Text` readouts) should have a stable `id`, and any `<Row>` using `justify-between` or `flex-1` children needs `cls="w-full"` (containers size to content by default).
7. **Keep side effects explicit.** Use `clipboardRead()`, `clipboardWrite(text)`, `openUrl(url)`, `notifyDesktop(title, body)`, `openFileDialog()`, `request(name, payload)` and `action(name, payload)` to invoke C++/native host commands.

## 4. Minimal Reactive Pattern

```tsx
export function render() {
  const [filter, setFilter] = useState("");
  const [items, setItems] = useState([
    { id: "1", title: "Ship the update", done: true },
    { id: "2", title: "Add installer", done: false },
  ]);

  const toggle = (id: string) =>
    setItems(list => list.map(x => (x.id === id ? { ...x, done: !x.done } : x)));
  const visible = items.filter(x => x.title.toLowerCase().includes(filter.toLowerCase()));

  return (
    <Col cls="w-full h-full bg-surface p-5 md:p-8 items-center">
      <Col cls="w-full max-w-[608px] h-full gap-4">
        <Row cls="w-full items-center justify-between gap-3">
          <Text cls="type-title text-fg">Tasks</Text>
          <Text cls="type-label text-muted">{`${items.filter(x => !x.done).length} open`}</Text>
        </Row>
        <Input id="search" ariaLabel="Filter tasks" placeholder="Filter tasks..." value={filter} onChange={setFilter} />
        <Scroll cls="w-full flex-1 min-h-0">
          <Col cls="w-full">
            {visible.map(item => (
              <Row key={item.id} cls="w-full py-3 items-center border-b border-line">
                <Checkbox id={`chk-${item.id}`} checked={item.done} onChange={() => toggle(item.id)}>{item.title}</Checkbox>
              </Row>
            ))}
            {visible.length === 0 && <Text cls="text-muted">No matching tasks</Text>}
          </Col>
        </Scroll>
      </Col>
    </Col>
  );
}
```

## 5. Testing Pattern (`inlay:test`)

```js
import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("filtering narrows visible rows", async t => {
  await t.expectInViewport({ id: "search" });
  await t.type({ id: "search" }, "installer");
  expect((await t.find({ text: "Add installer" })).found).toBeTruthy();
  expect((await t.find({ text: "Ship the update" })).found).toBeFalsy();
});
```

Available `t` test-driver methods include `t.find(query)`, `t.click(target)`, `t.hover(target)`, `t.move(x, y)`, `t.type(target, text)`, `t.key(key)`, `t.scroll(target, dx, dy)`, `t.frame(count)`, `t.settle(maxFrames?)`, `t.queryAll(query)` and `t.stats()`.

## 6. Reference Files

Read `.inlay/inlay-env.d.ts` in the project directory (generated directly from `src/inlay_surface.d.ts`) or `docs/API_REFERENCE.md` whenever you need exact prop names, utility class tokens, or `Canvas` / `Router` / host methods.
