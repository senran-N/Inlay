# Inlay in 5 Minutes

You can use **Inlay** in two ways:
1. **Pure TSX Desktop App (`inlay-dev`)** — write multi-file TypeScript/TSX with instant hot reload and zero C++ boilerplate.
2. **Embedded C99 / C++20 Library (`Inlay::inlay`)** — host reactive `InlaySurface` panels and streaming `InlayDoc` views inside your own native application.

---

## Path A: Build a Multi-File TSX Desktop App (`inlay-dev`)

Windows binaries include their SDL runtime. When building from source, follow the [Windows release configuration](../README.md#build-from-source--verify) so preview and packaged apps use the same SDK.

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
restore Apricot. An unsupported button variant is also a runtime error. A failed
hot reload keeps the last working view while you fix the code.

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

### 3. Verify the first screen

Start with one page surface. Use aligned columns, headings, space and an occasional hairline. Keep rows and sections flat. For an example compare the queue and guide in [Workbench](../examples/workbench); `check --design` warns about nested cards and framed containers. These warnings allow intentional dense layouts.

Try an unsupported utility such as `cls="bg-red-500"` on a built-in tag. `inlay-dev check my-app` reports `INLAY001` at the token. Replace it with `bg-danger` (theme color) or `bg="#DC4C46"` (explicit color). Literal class branches are checked; composed strings still need a preview.

```sh
inlay-dev test my-app --width 390 --height 640
inlay-dev test my-app --width 1100 --height 720
inlay-dev run my-app --chromeless --no-types --width 390 --height 640 --light --headless narrow.png
inlay-dev run my-app --chromeless --no-types --width 1100 --height 720 --dark --headless desktop.png
```

Check fine type and rounded controls at the target display scale. Add `--dpi 1.5` to either headless command: a 390 × 640 layout produces a 585 × 960 PNG. Compare at one image pixel per display pixel; a scaled preview introduces a second filter. Desktop windows use their actual screen scale.

Compare the renders: two swatches per row become four. The generated `app.test.js` calls `await t.expectInViewport({id: "clear"})` before clicking. It checks that the whole control is on screen; the click and result assertions test what the user can do.

For a task list, `inlay-dev init tasks --template todo` includes an editable [page and row composition](../examples/todo/ui/ListPage.tsx). Its header, filters and action row stay outside the scroll region. For a table and secondary pane, `inlay-dev init queue --template workbench` gives the guide its own route back to the queue in small windows.

For a library with detail navigation, run `inlay-dev init library --template folio`. Try Ctrl+K, select an article, mark it read, and undo. Reuse [the product components](../examples/folio/ui/Library.tsx) with your own content. Run `inlay-dev check library --design`, then `inlay-dev test library --width 320 --height 580 --light` and `inlay-dev test library --width 1280 --height 720 --dark`. Run the full viewport sweep with `inlay-dev test library --matrix --json`; repeat with `--reduced-motion`. The sweep initializes one GPU device. Each viewport starts with a fresh Etch context, script VM, UI state and trace. See [diagnostics and fixes](API_REFERENCE.md#design-review-and-motion-contracts).

For preferences, run `inlay-dev init prefs --template settings` and `inlay-dev run prefs`. Edit the name, change the start page, and switch between English and Chinese while keeping the draft. The preview moves under the form on smaller screens. Cancel restores the last save; Restore defaults stages a new draft. Try `inlay-dev test prefs --width 390 --height 640` and inspect [the reusable fields](../examples/settings/ui/Settings.tsx).

The interactive preview stores values in `.inlay/storage.json`. Tests and headless previews use memory. For durable packaged storage supply `--app-data` with an existing private directory when launching the app.

To try a larger data set, run `inlay-dev examples/sensor-monitor`. Click **Receive sample** to increment the sequence, then filter for `09998` to isolate one of 10,000 generated probes. Each click generates deterministic simulated temperatures. The sample uses `p-safe` around the content, `useState`, `useMemo` and a `VirtualList`. Clear an empty search with **Show all probes**. No sensor hardware is needed. Run `inlay-dev test examples/sensor-monitor` for its interaction test.

For a project with test entries, run `inlay-dev test . --design --fix --matrix --trace --json` to apply eligible source edits, recheck the project and run each viewport. Review the diff even on failure: fixes persist if a later assertion fails. Omit `--fix` for read-only checks. Include explicit pixel and target assertions in your tests.

Run `inlay-dev run examples/editorial` for a data grid and two editable replicas. Disconnect, make changes in both tabs and reconnect. See [editing and session recording](EDITING.md) for model APIs, serialization, transport and replay checks.

Try [Review](../examples/review/app.tsx) with `inlay-dev run examples/review`. Drag either end of the range, search for a color and switch between the compact list, wide table and code diff. Run `inlay-dev test examples/review --matrix --trace --json` to verify the flow in both themes.

### Desktop windows and feedback

Start with the integrated, borderless title bar. Both the developer window and packaged desktop runner create the drag strip, resize edges and system buttons. Keep the application header in the content area. `--chromeless` hides the developer tools; `--system-frame` uses OS decorations. Offscreen images show only app chrome and any enabled tools by default. Include the actual title bar with `--borderless`.

Use `variant="ghost"` on toolbar and row actions. Reserve the raised style for decisions. For an icon-only action, set an accessible name and describe the effect in `tooltip`: `<Button id="export" icon="download" variant="ghost" ariaLabel="Export" tooltip="Save a copy as PDF" onClick={exportPdf} />`. A compound target can use `<Tooltip tip="Save a copy as PDF">...</Tooltip>`. Avoid nested tooltips. The native host handles delay, keyboard focus, Escape, positioning and foreground contrast.

Keep the button ID, padding, border width and elevation stable through hover, press and release. Use native state colors (`hover:bg-hover`, `active:bg-selected`, `hover:text-fg`) and `transition-colors` for explicit color overrides. Changing the tree, geometry or shadow preset on pointer entry causes jumps. Verify a stationary hover with `await t.hover({id: "export"}); await t.frame(32); await t.expectInViewport({role: "Tooltip", text: "Save a copy as PDF"})`. Move away with `await t.move(0, 0)`.

### Handy `inlay-dev` Shortcuts & Flags
- **`--renderer`** selects the GPU backend for this invocation, even when `SDL_GPU_DRIVER` or `ETCH_GPU_DRIVER` is set. Without the flag, inherited driver selection stays in effect. In `inlay-dev test --json`, `renderer` reports the actual device backend.
- **`F12`**: Toggle the live Declarative Node Inspector (`Ctrl+Shift+C` to pick an element on screen).
- **`Ctrl+Shift+L`**: Toggle Dark and Light themes.
- **`F11`**: Show/hide the compact dev toolbar (`--chromeless` starts hidden).
- **`--headless out.png`**: Render deterministically offscreen and save a PNG screenshot for CI or visual review.

---

## Path B: Embed `InlaySurface` & `InlayDoc` in C++20 / C99

Script loading and hot reload evaluate the candidate before publishing host writes. On success, storage mutations, commands, console messages, and bound actions without an audit hook run in script order against the committed surface. File dialog requests start after commit and settle through the usual frame loop. Each VM receives results on its own Etch file-dialog inbox: native hosts may continue to poll their default inbox independently. A successful script replacement retires its predecessor's requests; a rejected candidate leaves the live VM intact. Script-enabled builds need the companion Etch SDK declaring `etch_create_file_dialog_inbox`, `etch_start_file_dialog` and `etch_overlay_accepts_keyboard`. When building this development branch, use the matching Etch headers and library together.

`dispatchCommand(id)` returns `false` for an unknown/disabled command or when the surface already has eight callbacks pending. A capacity refusal does not update native command history. A later frame frees space; retry only if your application still wants the operation. During candidate evaluation, admission also accounts for callbacks already pending on the live surface.

Run `openUrl`, `notifyDesktop`, `clipboardWrite`, `loadDockLayout`, `detachDockPane`, `pushFocusRestorePoint`, `popFocusRestorePoint`, and calls to `action` or `request` that invoke a host audit hook from callbacks on the committed surface. Their synchronous results depend on live host effects, so calling them during candidate evaluation raises a script error. Storage getters can supply values during candidate evaluation. Action and slot binding changes and action policy updates return `false` during evaluation. Staged actions use the host binding and policy in effect when each action commits. Pass a string name to `action`. Names match by their full byte length. A callback replaced during payload serialization is no longer invoked.

When writing a native host in C, C++, Rust, or Zig, bind C callbacks to `action(name, payload)` and stream UTF-8 chunks directly into `InlayDoc`:

```cpp
#include <inlay/inlay.h>
#include <SDL3/SDL.h>

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
#if !defined(__APPLE__)
    flags |= SDL_WINDOW_BORDERLESS;
#endif
    auto* win = etch::create_desktop_window("Embedded Inlay", 900, 600, flags);
    if (!win) return 1;
    auto* ctx = etch::create_context({.window = win});
    if (!ctx) return 1;
    etch::set_window_chrome({.enabled = true}, win);
    etch::set_desktop_window_min_size(win, 480, 300);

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
                <Button variant="primary" icon="plus" tooltip="Append a paragraph to the report" onClick={() => action('appendChunk')}>
                  Stream Chunk
                </Button>
              </Row>
              <Doc document="report" cls="w-full flex-1" />
            </Col>
          );
        }
    )TSX"));

    uint64_t prev = SDL_GetTicksNS();
    bool first = true;
    for (bool running = true; running;) {
        SDL_Event ev;
        if (!first && etch::wait_events(ctx, &ev, inlay_surface_next_timer_ms(surface))) {
            do {
                etch::process_event(ctx, ev);
                if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                    running = false;
            } while (SDL_PollEvent(&ev));
        }
        if (!running) break;
        if (!first && !etch::needs_redraw(ctx) && inlay_surface_next_timer_ms(surface) != 0) continue;

        const uint64_t now = SDL_GetTicksNS();
        etch::begin_window_frame(ctx, win, float(double(now - prev) / 1e9));
        prev = now;
        const auto bg = etch::theme().bg_canvas;
        ETCH_BOX({.axis = etch::Axis::Col, .width = etch::Sizing::grow(),
                  .height = etch::Sizing::grow(), .background = bg}) {
            if (!etch::is_window_fullscreen(ctx, win) && etch::begin_title_bar({.background = bg})) {
                etch::text("Embedded Inlay");
                etch::box({.width = etch::Sizing::grow()});
#if !defined(__APPLE__)
                etch::window_caption_buttons();
#endif
                etch::end_title_bar();
            }
            int width = 0;
            SDL_GetWindowSizeInPixels(win, &width, nullptr);
            auto view = inlay_surface_view_desc_default();
            view.id = etch::id("root-surface");
            view.width_px = float(width) / etch::dpi_scale(ctx);
            view.height_px = 0;
            inlay::surface_view(surface, &view);
        }
        etch::end_window_frame(ctx);
        if (first && !SDL_ShowWindow(win)) break;
        first = false;
        const auto result = etch::render_window(ctx, bg);
        if (result == etch::WindowRenderResult::Failed) break;
        if (result == etch::WindowRenderResult::Skipped) etch::request_redraw(ctx);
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

The built-in packer follows static imports. With a project-local Rolldown installation, configure `"bundler": "rolldown"` in `inlay.json` (or use an npm project); Rolldown owns the module graph. During preview, the initial build runs alongside window and GPU setup. The host evaluates the result only after installing the surface bindings and permissions. For that mode, list only runtime assets (images, fonts and videos) in `inlay.release.json`, and import modules from the application. The release bundle omits the project's configuration; supported runtime permissions are handled separately by the packaging command.

### Include local media in a desktop app

Preview can read project files. A packaged desktop app reads its own bundle, so list the files it will need in `inlay.release.json` at the project root:

```json
["media/film.mp4", "media/pulse.gif"]
```

Use those project-relative paths in TSX:

```tsx
export function render() {
  return <Col>
    <Video src="media/film.mp4" width={320} controls muted />
    <Image src="media/pulse.gif" width={108} height={72} />
  </Col>;
}
```

Build the package with the matching desktop runner. MP4 playback requires an Etch build with `ETCH_ENABLE_NATIVE_VIDEO=ON` and a system decoder. An older runner cannot read bundles with video records. Missing or unsupported video reports `video-unavailable` through `onError`. You can move the output directory without copying the original media files next to the executable.

## Mobile portals and app bundles

Build Inlay with a target SDL3 and Etch package or sibling Etch source. CMake enables the native portal for the target mobile platform and defaults the tests, examples, and tools to off when cross-compiling. Use a desktop build of `inlay-dev` to package and serve the app.

```sh
inlay-dev bundle ./my-app -o app.inlaybundle --transpile
inlay-dev serve ./my-app --port 8787 --transpile
```

The release packer starts at the application entry and follows static imports and re-exports, including JSON modules. It does not copy unrelated project files. This keeps the starter's `app.test.js` and its test-only dependencies out of the bundle; a module imported by the app is included regardless of its filename.

For paths that are not static imports (images, fonts, videos, or modules loaded at runtime), add an `inlay.release.json` array at the project root. For example:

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
