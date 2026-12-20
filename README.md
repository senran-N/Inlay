# Inlay

Inlay renders TypeScript and TSX through [Etch](https://github.com/senran-N/Etch)'s public C99 API. It includes a hot reload server, a streaming Markdown viewer, TeX and Mermaid renderers, and optional WebView portals.

Start with the [quickstart](docs/QUICKSTART.md) or run `inlay-dev --demo`. Press F12 to inspect a node and Ctrl+Shift+L to switch themes.

## Your first TSX app

```sh
inlay-dev init my-app
inlay-dev my-app
```

The starter is a searchable color notebook: [app.tsx](examples/palette/app.tsx)
owns the search and [ResultList.tsx](examples/palette/ResultList.tsx) draws
the matches. Run `inlay-dev test my-app/app.test.js` to exercise its input
and Clear button. None of these commands needs Node.js.

The [quickstart](docs/QUICKSTART.md) walks through a deliberate TypeScript
error and a live edit without restarting the app. For a larger interface see
the [workbench example](examples/workbench/README.md).

---

## Architecture Overview

Inlay turns TSX/JSX into native trees. Etch handles idle frames, hover effects, scrolling and animations in C++ with **zero idle QuickJS ticks**. Explicit hover listeners run on entry and exit. A `<VirtualList>` calls `renderItem` when scrolling exposes rows outside the prefetched window.

```mermaid
flowchart TB
    subgraph Authoring["Declarative & Host Inputs"]
        TSX["TSX / ES Modules<br/>(Built-in Transpiler + Hooks)"]
        Stream["Streaming UTF-8 / Host Models<br/>(InlayDoc / InlayModel)"]
    end

    subgraph InlayCore["Inlay Native Core (Orthodox C++20 / C99 ABI)"]
        VM["Sandboxed QuickJS-NG<br/>(Events, Row Creation & Staged HMR)"]
        Pools["Cached Native POD Tree<br/>(NodeStyle + CanvasCmd + Cascades)"]
        Rich["Rich Content Engines<br/>(Markdown / TeX Math / Mermaid / Portal)"]
    end

    TSX --> VM --> Pools
    Stream --> Rich
    Pools --> Etch["Etch Public C99 ABI (<etch/etch_c.h>)<br/>2-Pass Layout · Adaptive Text · Springs · SDL3 GPU"]
    Rich --> Etch
```

### State and host services

Each `InlaySurface` owns its script runtime, router history and native widget caches. A reload evaluates the replacement script in a separate VM. The live tree keeps handling events if staging fails. After a successful swap, the new editor and diff callbacks receive the visible range once. Further notifications require a range change.

The host supplies documents, text buffers and plugins through the public binding functions. Detach borrowed objects before destroying them. Network access and device extensions require explicit build options and host authorization. See [native plugins](docs/PLUGINS.md) and [editing](docs/EDITING.md).

## Install the CLI

The installer uses `$HOME/.inlay`. Choose a new or empty directory with `INLAY_INSTALL_DIR` if the existing directory has no `.inlay-install` marker. Upgrades replace the packaged `bin`, `lib`, `share`, license, notices and `llms.txt`. Keep personal files outside those paths.

```bash
# macOS (Apple Silicon) / Linux (x86_64)
curl -fsSL https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.sh | sh
```

```powershell
# Windows (x64 PowerShell)
irm https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.ps1 | iex
```

Create, run with live HMR, test headlessly, and package a native desktop binary in four commands:

```bash
inlay-dev init my-app --template todo   # templates: palette (default), counter, todo, workbench, settings, folio
inlay-dev run my-app                    # native GPU window with live TSX HMR
inlay-dev test my-app                   # headless GPU interaction & a11y test runner
inlay-dev package my-app --target windows --out dist   # or --target macos / linux
```

The Todo starter includes editable [page, row and filter components](examples/todo/ui/ListPage.tsx). The [Workbench](examples/workbench) starter switches between a list, a table and a two-pane layout. Run `inlay-dev test my-app --width 390 --height 640` and compare the [light and dark previews](docs/QUICKSTART.md#3-verify-the-first-screen).

Preview and packaged apps use an integrated borderless title bar by default. See [desktop windows and feedback](docs/QUICKSTART.md#desktop-windows-and-feedback) for `--system-frame`, button tooltips and hover tests.

### AI Agent & IDE Support

- **`llms.txt`** — [compact API and tested authoring examples](llms.txt).
- **Agent Skill** — drop-in skill file at `skills/inlay/SKILL.md` for Claude Code, Codex, Cursor, and Pi.
- **Typed IntelliSense** — `inlay-dev init` and `inlay-dev types` generate `.inlay/inlay-env.d.ts` + `tsconfig.json`; run `inlay-dev check <dir>` to check types and flag unsupported literal utility classes using the native style parser.
- **API Reference** — full TSX reference at `docs/API_REFERENCE.md`.

### Runnable Examples

| Example | Demonstrates | Run |
|---|---|---|
| `examples/counter` | Fine-grained Signals & reactive leaf `<Text>` (0 idle JS ticks) | `inlay-dev run examples/counter` |
| `examples/todo` | Stateful tasks, keyboard `Enter` submit, filters & `inlay:test` | `inlay-dev run examples/todo` |
| `examples/palette` | Multi-file TSX + search filter + `inlay:test` (default `init` template) | `inlay-dev run examples/palette` |
| `examples/folio` | Responsive reading library with [editable library components](examples/folio/ui/Library.tsx), search, command palette and undo | `inlay-dev run examples/folio` |
| `examples/settings` | Bilingual preferences, editable [field layouts](examples/settings/ui/Settings.tsx), live draft preview, validation and save | `inlay-dev run examples/settings` |
| `examples/workbench` | Multi-panel native workspace with custom subcomponents | `inlay-dev run examples/workbench` |
| `examples/sensor-monitor` | Reactive telemetry stream & headless assertions | `inlay-dev test examples/sensor-monitor` |

## Build From Source & Verify

Use CMake 3.24 or newer and Ninja. This preview requires [Etch v0.3.1](https://github.com/senran-N/Etch/releases/tag/v0.3.1) (ABI 3) with `etch_table_begin_span_cell` and `EtchWindowRenderResult`. Rebuild clients with the matching headers and library. CMake looks for an installed SDK first, then the sibling `../Etch`. Set `-DCMAKE_DISABLE_FIND_PACKAGE_Etch=ON` to use the sibling checkout explicitly.

For the Windows release configuration, run these commands from an x64 developer shell with Git and HarfBuzz available. Reuse the same SDK if you built Etch first. Pass your vcpkg toolchain to the Inlay configure step if needed.

```powershell
cmake -S ../Etch/tools/windows-sdl3 -B ../Etch/.ci/windows-sdl3 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ../Etch/.ci/windows-sdl3 --parallel
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL3_DIR="$PWD/../Etch/.ci/windows-sdl3/install/cmake"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The Windows SDK can reuse D3D12 pipelines between preview and a packaged app
on the same machine. The cache lives under `%LOCALAPPDATA%\Etch.D3D12`, outside
application data and release bundles. Set `ETCH_D3D12_CACHE_DIR=0` before launch
to measure the native driver path alone.

For a system SDK or another platform:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Useful binaries built in `build/`:
- `inlay-dev`: Standalone TSX HMR host, project scaffolder (`init`), `.d.ts` sync (`types`), signed desktop app packager (`package`, `keygen`, `sign [--delta-from]`), mobile `.inlaybundle` packer (`bundle`), mobile bundle server (`serve`), and demo (`--demo`). The stock mobile host downloads once on startup. Continuous refresh requires a custom host.
- `inlay-release`: Authenticated desktop release runner supporting crash-recoverable 3-slot updates (`--update-store`, `--stage-update`, `--update-port`) and durable private JS `localStorage` (`--app-data`).
- `cromma_workbench_demo`: Integrated C++ workbench combining streaming docs, math, diagrams, terminal, shader surface, and portal.
- `inlay_document`: Standalone headless Markdown, TeX math, and Mermaid renderer.

### Mobile & Browser Templates (Android, Apple iOS/iPadOS & WebGPU)

- **Android (Vulkan + Gradle + NDK r29)**: See [platforms/android/README.md](platforms/android/README.md) (`InlayMobileActivity`, `EtchBridge`, `InlayPortalHost`, edge-to-edge safe areas, `.inlaybundle` asset loading, and `adb reverse` for local previews).
- **Apple iOS / iPadOS (Metal + Xcode/CMake)**: See [platforms/ios/README.md](platforms/ios/README.md) (120Hz ProMotion `Info.plist`, QuickJS-NG zero-JIT App Store runtime, CoreText, VoiceOver, and `WKWebView` underlay portal).
- **Browser Preview (Emscripten + WebGPU + JSPI)**: See [platforms/web/README.md](platforms/web/README.md) (static `inlay-web.zip` export with native `<Router>` hash-history synchronization).

---

## Consume with CMake

Include `<inlay/inlay_c.h>` from pure C99 or `<inlay/inlay.h>` from C++20:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my_app LANGUAGES C CXX)

# Subproject mode (discovers sibling ../Etch automatically) or find_package(Inlay 0.3.1 CONFIG REQUIRED)
add_subdirectory(external/Inlay)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE Inlay::inlay)
```

---

## Documentation Map

| Document | Audience & Purpose |
|---|---|
| [docs/QUICKSTART.md](docs/QUICKSTART.md) | **5-Minute Quickstart**: `inlay-dev` TSX workflow + embedding `InlaySurface` & `InlayDoc` in C/C++ |
| [include/inlay/inlay_c.h](include/inlay/inlay_c.h) / [inlay.h](include/inlay/inlay.h) | Public C99 and C++20 API headers |
| [docs/CONSUMER_UI_AUTHORING_SPEC.md](docs/CONSUMER_UI_AUTHORING_SPEC.md) | Composable TSX tags, utility classes, `<Canvas>`, and gesture motion reference |
| [CLAUDE.md](CLAUDE.md) & [AGENTS.md](AGENTS.md) | Architecture constitution, elastic-restraint rules, and automated CI guardrails |
| [CHANGELOG.md](CHANGELOG.md) | Release history and `[Unreleased]` changes |

## License

Inlay is released under the [MIT License](LICENSE). Bundled dependencies (`md4c`, `quickjs-ng`, `monocypher`) and attributions are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
