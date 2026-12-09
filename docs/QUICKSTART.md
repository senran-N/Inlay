# Inlay in 5 Minutes

You can use **Inlay** in two ways:
1. **Pure TSX Desktop App (`inlay-dev`)** — write multi-file TypeScript/TSX with instant hot reload and zero C++ boilerplate.
2. **Embedded C99 / C++20 Library (`Inlay::inlay`)** — host reactive `InlaySurface` panels and streaming `InlayDoc` views inside your own native application.

---

## Path A: Build a Multi-File TSX Desktop App (`inlay-dev`)

### 1. Scaffold & Launch

```sh
./build/inlay-dev init my-app
./build/inlay-dev my-app
```

`inlay-dev init` creates `app.tsx`, `components/MetricCard.tsx`, `tsconfig.json`, and `.inlay/inlay-env.d.ts` so VS Code / Cursor / Zed give full TypeScript autocomplete out of the box — with **no `npm install` or `node_modules`**.

### Check an edit without opening the app

Run `inlay-dev check my-app` from a terminal. It checks the files selected by the app's
`tsconfig.json`, including imported components, without opening a window, running TSX,
or writing generated files. A typo such as `<Button variant="ghostly" />` reports the
component's own `file:line:column`. Change it to `"ghost"`, check again, and save in a
running preview to exercise HMR. A type check and a reload verify different things:
the checker checks types, not the resulting layout or state preservation.

Only `check` requires Node.js on PATH and a TypeScript compiler (5.1 or newer).
Use the project's installed `typescript` package, or set `INLAY_TYPESCRIPT` to the
absolute path of an installed TypeScript package. The CLI never downloads a compiler.
`inlay-dev types my-app` refreshes the same host declarations on disk for editors.
For existing configs, use `"lib": ["ES2022"]` instead of DOM types for this native host
and `"resolveJsonModule": true` for JSON imports. New projects get these settings at init.

### 2. Edit `my-app/app.tsx` Live

Save changes in your editor while `inlay-dev` is running; the staged HMR VM reloads in place while preserving your `useState` values:

```tsx
interface Task {
  id: string;
  title: string;
  done: boolean;
}

export function render() {
  const [query, setQuery] = useState<string>('');
  const [tasks, setTasks] = useState<Task[]>([
    { id: '1', title: 'Try pressing F12 for the Node Inspector', done: false },
    { id: '2', title: 'Press Ctrl+Shift+L to switch Light / Dark', done: true },
  ]);

  const trend: [number, number][] = [[0, 42], [40, 28], [80, 34], [120, 16], [160, 10]];

  return (
    <Col cls="w-full h-full bg-canvas p-6 gap-4">
      {/* Focus-within command bar */}
      <InputGroup cls="w-full h-9 px-3 gap-2 items-center rounded-md bg-surface border border-subtle focus-within:border-accent">
        <Icon name="search" size={14} cls="text-muted" />
        <Input
          variant="bare"
          cls="flex-1"
          value={query}
          onChange={setQuery}
          placeholder="Add a task and press Enter..."
          onSubmit={() => {
            if (!query.trim()) return;
            setTasks(prev => [{ id: String(Date.now()), title: query.trim(), done: false }, ...prev]);
            setQuery('');
          }}
        />
        <Kbd>↵</Kbd>
      </InputGroup>

      {/* GPU 2D Vector Sparkline (0 idle JS ticks) */}
      <Card cls="w-full p-4 flex-row items-center justify-between">
        <Col cls="gap-1">
          <Text cls="text-xs text-muted">GPU Frame Time</Text>
          <Text cls="text-lg font-semibold">0.21 ms</Text>
        </Col>
        <Canvas width={160} height={48} viewBox="0 0 160 48">
          <CanvasArea points={trend} baselineY={46} topColor="#6366f155" bottomColor="#6366f100" />
          <CanvasPolyline points={trend} color="var(--etch-accent)" thickness={2} />
        </Canvas>
      </Card>

      {/* Animated FLIP task list with zero-JS group-hover actions */}
      <Col cls="w-full gap-2 animate-children">
        {tasks.map(t => (
          <Row
            key={t.id}
            group
            cls="w-full px-3.5 py-2.5 rounded-md bg-surface border border-line items-center justify-between"
          >
            <Checkbox
              checked={t.done}
              label={t.title}
              onChange={(checked: boolean) =>
                setTasks(prev => prev.map(x => (x.id === t.id ? { ...x, done: checked } : x)))
              }
            />
            <Button
              variant="ghost"
              icon="trash"
              cls="w-7 h-7 p-0 opacity-0 group-hover:opacity-100 text-muted hover:text-primary"
              onClick={() => setTasks(prev => prev.filter(x => x.id !== t.id))}
            />
          </Row>
        ))}
      </Col>
    </Col>
  );
}
```

### Handy `inlay-dev` Shortcuts & Flags
- **`F12`**: Toggle the live Declarative Node Inspector (`Ctrl+Shift+C` to pick an element on screen).
- **`Ctrl+Shift+L`**: Toggle Dark and Light themes.
- **`F11`**: Show/hide the compact dev toolbar (`--chromeless` starts hidden).
- **`--headless out.png`**: Render deterministically offscreen and save a PNG screenshot for CI or visual review.

---

## Path B: Embed `InlaySurface` & `InlayDoc` in C++20 / C99

Script loading and hot reload evaluate the candidate before publishing host writes. On success, storage mutations, commands, console messages, and bound actions without an audit hook run in script order against the committed surface. File dialog requests start after commit and settle through the usual frame loop.

Run `openUrl`, `notifyDesktop`, `clipboardWrite`, `loadDockLayout`, `detachDockPane`, `pushFocusRestorePoint`, `popFocusRestorePoint`, and calls to `action` or `request` that invoke a host audit hook from callbacks on the committed surface. Their synchronous results depend on live host effects, so calling them during candidate evaluation raises a script error. Storage getters can supply values during candidate evaluation. Action and slot binding changes and action policy updates return `false` during evaluation. Staged actions use the host binding and policy in effect when each action commits.

When writing a native host in C, C++, Rust, or Zig, bind C callbacks to `action(name, payload)` and stream UTF-8 chunks directly into `InlayDoc`:

```cpp
#include <inlay/inlay.h>
#include <SDL3/SDL.h>

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;

    SDL_Window* win = etch::create_desktop_window("Embedded Inlay", 900, 600, SDL_WINDOW_RESIZABLE);
    etch::Context* ctx = etch::create_context({.window = win});

    // 1. Streaming Markdown + Math + Mermaid document
    InlayDoc* doc = inlay::create_doc(ctx);
    inlay_doc_append_utf8(doc, etch_str_cstr(
        "## Streaming Native Report\n\n"
        "- Quadratic roots: $x = \\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}$\n"
        "~~~mermaid\nflowchart LR\n  Host --> Inlay --> Etch\n~~~\n"));

    // 2. Reactive TSX surface bound to that native document
    InlaySurfaceDesc sdesc = inlay_surface_desc_default();
    InlaySurface* surface = inlay::create_surface(ctx, &sdesc);
    inlay_surface_bind_document(surface, etch_str_cstr("report"), doc);
    inlay_surface_bind_action(surface, etch_str_cstr("appendChunk"),
        [](InlaySurface*, EtchStr, void* ud) {
            inlay_doc_append_utf8(static_cast<InlayDoc*>(ud),
                                  etch_str_cstr("\n> Appended from native C++ host!\n"));
        }, doc);

    inlay_surface_set_script(surface, etch_str_cstr(R"TSX(
        export function render() {
          return (
            <Col cls="w-full h-full bg-canvas p-5 gap-3">
              <Row cls="w-full justify-between items-center">
                <Text cls="text-lg font-semibold">Native C++ + TSX Bridge</Text>
                <Button variant="primary" icon="plus" onClick={() => action('appendChunk')}>
                  Stream Chunk
                </Button>
              </Row>
              <Doc document="report" cls="w-full flex-1" />
            </Col>
          );
        }
    )TSX"));

    uint64_t prev = SDL_GetTicksNS();
    for (bool running = true; running;) {
        SDL_Event ev;
        if (!etch::wait_events(ctx, &ev, inlay_surface_next_timer_ms(surface))) break;
        do {
            etch::process_event(ctx, ev);
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                running = false;
        } while (SDL_PollEvent(&ev));
        if (!running) break;

        uint64_t now = SDL_GetTicksNS();
        float dt = float(double(now - prev) / 1e9);
        prev = now;

        etch::begin_window_frame(ctx, win, dt);
        InlaySurfaceViewDesc vdesc = inlay_surface_view_desc_default();
        vdesc.id = etch::id("root-surface");
        inlay::surface_view(surface, &vdesc);
        etch::end_window_frame(ctx);
        etch::render_window(ctx);
    }

    inlay_surface_bind_document(surface, etch_str_cstr("report"), nullptr);
    inlay_surface_destroy(surface);
    inlay_doc_destroy(doc);
    etch::destroy_context(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
```

> [!IMPORTANT]
> Always unbind borrowed host objects (`inlay_surface_bind_document(..., nullptr)`, `inlay_surface_bind_text_buffer(..., nullptr)`) before destroying them while a surface is still alive, and pass `inlay_surface_next_timer_ms(surface)` to `etch::wait_events` so JS `setTimeout` timers wake the event loop cleanly without polling.

---

## Next Steps

- **Full TSX Component & Styling Reference**: [docs/CONSUMER_UI_AUTHORING_SPEC.md](CONSUMER_UI_AUTHORING_SPEC.md)
- **Full Native Workbench Example**: [examples/cromma_workbench_demo.cpp](../examples/cromma_workbench_demo.cpp)
- **Public C99 ABI Reference**: [include/inlay/inlay_c.h](../include/inlay/inlay_c.h)

## Mobile portals and app bundles

Build Inlay with a target SDL3 and Etch package or sibling Etch source. CMake enables the native portal for the target mobile platform and defaults the tests, examples, and tools to off when cross-compiling. Use a desktop build of `inlay-dev` to package and serve the app.

```sh
inlay-dev bundle ./my-app -o app.inlaybundle --transpile
inlay-dev serve ./my-app --port 8787 --transpile
```

A bundle includes the project's script files, with paths relative to the project root. Add the file to the Android APK assets or iOS app bundle and load it using `inlay_surface_load_bundle_file`. On Android pass the asset-relative name. On iOS pass the path resolved from the app bundle.

The included mobile template (`platforms/shared/mobile_host.cpp`) supports startup bundle pulls in Debug builds when `INLAY_DEV_SERVER_URL` is set (defaulting the request path to `/app.inlaybundle` and falling back to the packaged `app.inlaybundle` asset). Custom development hosts that want continuous wireless reload can poll `/manifest.json`, fetch `/bundle.inlaybundle` (or `/app.inlaybundle`) when the revision changes, and call `inlay_surface_load_bundle` on the surface thread between frames. The server checks source timestamps and sizes when either endpoint is requested. Apply the new revision after a successful load. The loader retains the current UI and hook state if staging fails. A successful reload migrates serializable values held by `useState`. Values tied to the previous VM, such as functions, initialize in the new VM. The development server serves source over plain HTTP, so run it on a trusted LAN.

Create native portals in `INLAY_PORTAL_MODE_UNDERLAY` with the platform backend and its options as `backend_user_data`. The app's native surface must allow the portal beneath it to show through.

- **iOS** uses a `UIView` or the root controller's view of a supplied `UIWindow`. Omit the view to use the key window. Create, drive, and destroy the portal on the UIKit main thread. WebKit uses the default website data store. Page zoom requires iOS 14.
- **Android** includes the Java sources under `android/src/main/java` in the host app and adds AndroidX WebKit 1.12.0 as a Gradle dependency. CMake installs the helper sources under `share/inlay/android/java` in Android packages. Keep the `org.inlay.InlayPortalHost` class and its members when using R8 because JNI resolves them by name. The helper uses the Activity's content view, and WebView operations run on the Android UI thread. Call `inlay_portal_poll` on the native portal's owning thread to deliver callbacks and resolve page-initiated main-frame GET navigation. Document-start scripts require WebView's `DOCUMENT_START_SCRIPT` feature. A custom WebView data-directory suffix requires API 28+ and must be configured before the process creates a WebView.
- Use `inlay_surface_trim_memory` and `inlay_image_loader_trim_memory` between frames when the mobile host receives a memory pressure notification.
