# Inlay TSX API Reference

This guide summarizes the runtime surface declared in `src/inlay_surface.d.ts` (exported into any project via `inlay-dev types`). Every runtime global below is injected automatically by the QuickJS-NG host — no `import React` or npm bundler is required.

---

## 1. CLI Commands (`inlay-dev`)

| Command | Purpose |
|---|---|
| `inlay-dev init [dir] [--template palette\|counter\|todo\|workbench]` | Scaffold a runnable TSX project with `app.tsx`, `tsconfig.json`, and `.inlay/inlay-env.d.ts`. |
| `inlay-dev run [dir]` | Launch native GPU preview with live HMR. Passing a directory directly (`inlay-dev my-app`) is equivalent. |
| `inlay-dev test [dir\|file.test.js]` | Run headless GPU interaction & accessibility tests using `inlay:test`. |
| `inlay-dev check [dir]` | Run full TypeScript compiler validation against `.inlay/inlay-env.d.ts` (requires `tsc`). |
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

All elements accept `id`, `key`, `cls`, `style`, `ariaLabel`, `role`, and layout props (`width`, `height`, `minWidth`, `maxWidth`, `flex`, `gap`, `padding`, `margin`, `align`, `justify`, `radius`, `bg`, `fg`, `border`).

### Containers
| Tag | Role |
|---|---|
| `<Box>` | Generic block / styled container |
| `<Row>` / `<Col>` | Horizontal / vertical flex layout |
| `<Stack>` | Overlapping Z-stack |
| `<Grid cols={...} gap={...}>` | 2D CSS-like grid |
| `<Wrap>` | Wrapping flex flow |
| `<Scroll>` | Native GPU clipped scroll region with momentum & scrollbars |
| `<Split>` | Resizable split pane |
| `<Dock>` | Dockable workspace layout |
| `<VirtualList>` | O(1) viewport-culled virtualized list (`itemCount`/`renderItem` or `items`/`renderRow`) |
| `<Spacer>` / `<Divider>` | Flexible space / hairline separator |

### Semantic `cls` Utility Tokens
- **Surfaces & Colors**: `bg-canvas`, `bg-surface`, `bg-elevated`, `bg-subtle`, `bg-accent`, `bg-danger`, `bg-success`, `bg-warning`, `text-fg`, `text-muted`, `text-accent`, `text-on-accent`, `border-subtle`, `border-strong`, `border-accent`
- **Sizing & Spacing**: `w-full`, `h-full`, `flex-1`, `p-*`, `px-*`, `py-*`, `m-*`, `gap-*`, `rounded-sm|md|lg|xl|full`
- **Typography**: `text-2xs|xs|sm|base|lg|xl|2xl`, `font-normal|medium|semibold|bold`, `font-mono`, `truncate`, `select-text`
- **Zero-JS State Variants**: `hover:*`, `active:*`, `focus:*`, `focus-within:*`, `disabled:*`, `group`, `group-hover:*`

---

## 4. Controls, Rich Content & Overlays

### Interactive Controls
- `<Button variant="primary|secondary|ghost|danger" disabled={...} onClick={...}>`
- `<Input id="..." value={...} placeholder={...} multiline={...} password={...} onChange={...} onSubmit={...} />`
- `<Toggle checked={...} label="..." onChange={...} />`
- `<Checkbox checked={...} label="..." onChange={...} />`
- `<Radio checked={...} label="..." onChange={...} />`
- `<Slider value={...} min={0} max={100} step={1} onChange={...} />`
- `<NumberInput>` / `<Stepper>` / `<Progress value={0..1} />`
- `<Tabs value={...} onChange={...}><Tab value="a" label="Overview">...</Tab></Tabs>`
- `<Select value={...} onChange={...}><Option value="x" label="Option X" /></Select>` (also supports compound `<SelectTrigger>` + `<SelectContent>`)
- `<ComboBox>`, `<DatePicker>`, `<ColorPicker>`, `<Segmented>`, `<Accordion>`

### Rich Content & Media
- `<Text>`, `<RichText>`, `<Link href="..." onClick={...}>`, `<Badge>`, `<Kbd>`, `<Icon name="..." size={16} />`
- `<Markdown source={md} />` — native CommonMark/GFM + TeX math + Mermaid diagrams
- `<Code language="ts" source={...} />` / `<Editor value={...} language="..." onChange={...} />`
- `<Table>`, `<Tree>`, `<List>`, `<Card>`, `<SectionHeader>`, `<Avatar>`, `<Spinner>`, `<Skeleton>`, `<EmptyState>`
- `<Image src="..." fit="cover|contain" />`, `<Video src="..." />`
- `<Canvas width={...} height={...} onDraw={(ctx, w, h) => ...} />` — immediate GPU 2D vector drawing

### Overlays & Motion
- `<Overlay>`, `<Portal>`, `<Dialog open={...} onClose={...}>`, `<Sheet>`, `<Popover>`, `<Tooltip content="...">`, `<Toast>`, `<ContextMenu>`, `<MenuBar>` / `<Menu>` / `<MenuItem>`
- `<Animated>` & `<Presence>` — spring/tween motion evaluated natively on C++/GPU without waking JS

---

## 5. Host Bridge & Platform Services

- `action(name: string, payload?: unknown)` — emit a typed host action handled by the embedding C/C++ app (`InlayActionCallback`).
- `request(url: string, init?: RequestInit)` — capability-gated HTTP client (requires `INLAY_ENABLE_NET=ON` and origin allowlist in `inlay.json`).
- `etch.clipboardRead()` / `etch.clipboardWrite(text)` / `etch.clipboardReadImage()`
- `etch.openUrl(url)` / `etch.notifyDesktop(title, body, tag?)` / `etch.openFileDialog(opts)`
- `etch.registerCommand(cmd)` / `etch.setUiZoom(factor)`

---

## 6. Headless Testing (`inlay:test`)

Export `render` from your test module and register async test cases:

```js
import { test, expect } from "inlay:test";
export { render } from "./app.tsx";

test("submit updates list", async t => {
  await t.type({ id: "entry" }, "hello");
  await t.click({ id: "add" });
  const res = await t.find({ text: "hello" });
  expect(res.found).toBeTruthy();
});
```

Run `inlay-dev test` for sub-second headless GPU execution against the live accessibility and hit-test tree.
