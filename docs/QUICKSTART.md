# Inlay in 5 Minutes

You can use **Inlay** in two ways:
1. **Pure TSX Desktop App (`inlay-dev`)** — write multi-file TypeScript/TSX with instant hot reload and zero C++ boilerplate.
2. **Embedded C99 / C++20 Library (`Inlay::inlay`)** — host reactive `InlaySurface` panels and streaming `InlayDoc` views inside your own native application.

---

## Path A: Build a Multi-File TSX Desktop App (`inlay-dev`)

### 1. Make a color notebook

```sh
inlay-dev init my-app
inlay-dev my-app
```

Type `mOsS` in the search box: only Moss remains. Try its hex code instead,
or type something that doesn't match. Clear restores all four colors.

Open `my-app/app.tsx` for the controlled input and its query state.
`ResultList.tsx` contains the palette and draws the matches; those are the
only two application source files. `app.test.js` is a separate interaction test,
not an import of the running app.

### 2. Change a prop, see the error, then keep editing

Leave the preview filtered to Moss. In `app.tsx`, change the Clear button's
`variant="ghost"` to `variant="ghostly"`. In a second terminal run:

```sh
inlay-dev check my-app
```

The checker points to the prop in `app.tsx`. Replace `"ghostly"` with
`"primary"` and save. Check again: it should pass. The preview shows the
changed button while the query still reads `mOsS`; Clear should still
restore Apricot. The checker doesn't control the preview: a semantically
invalid prop can still reload. A malformed TSX tree, by contrast, leaves
the last good view in place until you fix it.

Run the interaction test through the same input and button:

```sh
inlay-dev test my-app
```

A directory run discovers top-level `*.test.js`, `*.test.jsx`, `*.test.ts`, and
`*.test.tsx` files. Pass a file path to run just that suite.

Only `check` requires Node.js on PATH and TypeScript 5.1+ installed in the
project (or `INLAY_TYPESCRIPT` set to an installed compiler package).
It doesn't write files or run your app. Init, preview, and the interaction test
don't need Node. `inlay-dev types my-app` refreshes the editor declarations.

Want a larger project? Open the [workbench](../examples/workbench/README.md)
for tabs, a table, a document and an editor without adding them to your app.

To try a larger data set, run `inlay-dev examples/sensor-monitor`. Click **Receive sample** to increment the sequence, then filter for `09998` to isolate one of 10,000 generated probes. The sample uses `useState`, `useMemo`, and a `VirtualList`; no external signals library or device is needed. Run `inlay-dev test examples/sensor-monitor` for its interaction test.

### Handy `inlay-dev` Shortcuts & Flags
- **`--renderer`** selects the GPU backend for this invocation, even when `SDL_GPU_DRIVER` or `ETCH_GPU_DRIVER` is set. Without the flag, inherited driver selection stays in effect. In `inlay-dev test --json`, `renderer` reports the actual device backend.
- **`F12`**: Toggle the live Declarative Node Inspector (`Ctrl+Shift+C` to pick an element on screen).
- **`Ctrl+Shift+L`**: Toggle Dark and Light themes.
- **`F11`**: Show/hide the compact dev toolbar (`--chromeless` starts hidden).
- **`--headless out.png`**: Render deterministically offscreen and save a PNG screenshot for CI or visual review.

---

## Path B: Embed `InlaySurface` & `InlayDoc` in C++20 / C99

Script loading and hot reload evaluate the candidate before publishing host writes. On success, storage mutations, commands, console messages, and bound actions without an audit hook run in script order against the committed surface. File dialog requests start after commit and settle through the usual frame loop. Each VM receives results on its own Etch file-dialog inbox: native hosts may continue to poll their default inbox independently. A successful script replacement retires its predecessor's requests; a rejected candidate leaves the live VM intact. Script-enabled builds need the companion Etch SDK declaring `etch_create_file_dialog_inbox` and `etch_start_file_dialog`.

`dispatchCommand(id)` returns `false` for an unknown/disabled command or when the surface already has eight callbacks pending. A capacity refusal does not update native command history. A later frame frees space; retry only if your application still wants the operation. During candidate evaluation, admission also accounts for callbacks already pending on the live surface.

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

## Try the generated Palette in a browser

The [opt-in Web export](../platforms/web/README.md) produces a standalone `inlay-web.zip` from Palette or Sensor Monitor. It uses the native release bundler and an Emscripten build of Inlay/Etch. The browser needs WebGPU and WebAssembly JSPI.

## Package a desktop app

Run the native SDK on the target platform. For a generated Palette on Windows:

```sh
inlay-dev package ./Palette --target windows --out ./dist
```

Move the whole `dist/Palette` folder to the target PC and run `App.exe`. This command uses the same release payload as `bundle --transpile` and stages a standalone runner, its libraries and notices. It never requires a second call to replace the payload. If packaging fails, the last complete managed package remains intact. This produces a portable directory, not a system installer; to produce Ed25519-signed bundles and crash-recoverable 3-slot updates, generate a keypair with `inlay-dev keygen`, pass `--key`/`--app-id`/`--version` to `inlay-dev package` (or sign full/delta payloads with `inlay-dev sign [--delta-from]`), and run `inlay-release` with `--update-store` and `--app-data`.

The package keeps its notice files under `licenses/Inlay` and `licenses/Etch` next to the payload. When building the tools against an installed Etch SDK, use one that exports its notice manifest. Older SDKs still support development; the package command explains the missing dependency without writing an output.

The built-in packer follows static imports. With a project-local Rolldown installation, configure `"bundler": "rolldown"` in `inlay.json` (or use an npm project); Rolldown owns the module graph. For that mode, list only host-loaded images and fonts in `inlay.release.json`, and import modules from the application. The release bundle omits the project's configuration; supported runtime permissions are handled separately by the packaging command.

## Mobile portals and app bundles

Build Inlay with a target SDL3 and Etch package or sibling Etch source. CMake enables the native portal for the target mobile platform and defaults the tests, examples, and tools to off when cross-compiling. Use a desktop build of `inlay-dev` to package and serve the app.

```sh
inlay-dev bundle ./my-app -o app.inlaybundle --transpile
inlay-dev serve ./my-app --port 8787 --transpile
```

The release packer starts at the application entry and follows static imports and re-exports, including JSON modules. It does not copy unrelated project files. This keeps the starter's `app.test.js` and its test-only dependencies out of the bundle; a module imported by the app is included regardless of its filename.

For paths that are not static imports (images, fonts, or modules loaded at runtime), add an `inlay.release.json` array at the project root. For example:

```json
["assets/logo.svg", "fonts/body.ttf", "panels/settings.tsx"]
```

Use project-relative paths to supported files, not globs. Listed modules bring their own static dependencies. When migrating a project that relied on folder scanning, list its runtime-only resources before shipping. The development server still scans the project for hot reload.

Add the resulting bundle to the Android APK assets or iOS app bundle and load it using `inlay_surface_load_bundle_file`. On Android pass the asset-relative name. On iOS pass the path resolved from the app bundle.

The included mobile template (`platforms/shared/mobile_host.cpp`) supports startup bundle pulls in Debug builds when `INLAY_DEV_SERVER_URL` is set (defaulting the request path to `/app.inlaybundle` and falling back to the packaged `app.inlaybundle` asset). Custom development hosts that want continuous wireless reload can poll `/manifest.json`, fetch `/bundle.inlaybundle` (or `/app.inlaybundle`) when the revision changes, and call `inlay_surface_load_bundle` on the surface thread between frames. The server checks source timestamps and sizes when either endpoint is requested. Apply the new revision after a successful load. The loader retains the current UI and hook state if staging fails. A successful reload snapshots the **data graph** held by `useState` and `useReducer` together. Identity and cycles are preserved across hooks and components, including Map keys and typed-array backing stores. The retained encoded payload (including graph metadata) is bounded by `max_state_bytes`; serialization scratch and individual temporary allocations instead use the VM heap limit. A shared object is encoded once; if the full snapshot exceeds that limit the reload fails and the live VM remains installed.

Hook migration is **data-only**: if a slot in `useState` or `useReducer` contains a VM-local function, proxy, or unsupported accessor, that whole slot starts from the new revision's initializer/initial value. Other transferable slots keep their data and shared references. This also applies inside otherwise transferable arrays, objects, Maps, and Sets.

An enumerable accessor on an ordinary object, or an indexed array accessor (own or inherited), is not called when reading the old VM for migration. Older versions could run an indexed getter even when a reload subsequently failed, and store its result as an array element when it succeeded. Normal application rendering can still call getters on the active revision. To keep a computed selection across edits, store its plain ID when selection changes or compute its label at render time from stored IDs.

Indices inherited as ordinary data values are still read. A hole whose prototype chain reaches an exotic non-array object (such as a proxy) before a data descriptor is found resets the slot rather than probing that object. Non-enumerable properties on ordinary objects are outside the serialized data. As before, a sparse array hole decodes as an **own** undefined element; `Object.keys` and `Object.hasOwn` may therefore change across a successful reload.

The development server serves source over plain HTTP, so run it on a trusted LAN.

Create native portals in `INLAY_PORTAL_MODE_UNDERLAY` with the platform backend and its options as `backend_user_data`. The app's native surface must allow the portal beneath it to show through.

- **iOS** uses a `UIView` or the root controller's view of a supplied `UIWindow`. Omit the view to use the key window. Create, drive, and destroy the portal on the UIKit main thread. WebKit uses the default website data store. Page zoom requires iOS 14.
- **Android** includes the Java sources under `android/src/main/java` in the host app and adds AndroidX WebKit 1.12.0 as a Gradle dependency. CMake installs the helper sources under `share/inlay/android/java` in Android packages. Keep the `org.inlay.InlayPortalHost` class and its members when using R8 because JNI resolves them by name. The helper uses the Activity's content view, and WebView operations run on the Android UI thread. Call `inlay_portal_poll` on the native portal's owning thread to deliver callbacks and resolve page-initiated main-frame GET navigation. Document-start scripts require WebView's `DOCUMENT_START_SCRIPT` feature. A custom WebView data-directory suffix requires API 28+ and must be configured before the process creates a WebView.
- Use `inlay_surface_trim_memory` and `inlay_image_loader_trim_memory` between frames when the mobile host receives a memory pressure notification.
