# Inlay

**Inlay** is the declarative UI and native rich-content layer built strictly on [**Etch**](../Etch)'s public C99 ABI (`<etch/etch_c.h>`). It lets desktop applications author high-aesthetic, zero-Electron interfaces in TypeScript/TSX with instant hot reload, alongside streaming Markdown/GFM, native TeX math, Mermaid diagrams, and on-demand WebView portals.

- **New here?** Jump into the [**5-Minute Quickstart**](docs/QUICKSTART.md).
- **Try the live playground**: `inlay-dev --demo` (press `F12` for the live Node Inspector, `Ctrl+Shift+L` to toggle Light/Dark).

---

## 60-Second TSX App (`inlay-dev`)

Scaffold and run a native desktop app with **zero Node.js, zero bundler, and zero Electron**:

```sh
inlay-dev init my-app
inlay-dev my-app
```

```tsx
export function render() {
  const [tab, setTab] = useState<string>('overview');
  const [count, setCount] = useState<number>(0);

  return (
    <Col cls="w-full h-full bg-canvas p-6 gap-4">
      <Row cls="w-full items-center justify-between">
        <Tabs value={tab} onChange={setTab} variant="pill">
          <Tab value="overview"><Icon name="layout-grid" size={14} /><Text>Overview</Text></Tab>
          <Tab value="docs"><Icon name="file-text" size={14} /><Text>Docs</Text></Tab>
        </Tabs>
        <Button variant="primary" icon="zap" onClick={() => setCount(c => c + 1)}>
          Clicked {count}
        </Button>
      </Row>

      {tab === 'overview' ? (
        <Card cls="w-full p-5 gap-3">
          <Text cls="text-base font-semibold">Zero Idle JS Ticks</Text>
          <Text cls="text-sm text-secondary">
            Hover, springs, <Kbd>⌘K</Kbd> focus rings, and GPU <code>&lt;Canvas&gt;</code> vectors run natively in C++ between state updates.
          </Text>
        </Card>
      ) : (
        <Doc cls="w-full flex-1" markdown={'# Native Markdown & Math\n\nInline Euler identity: $e^{i\\pi} + 1 = 0$.'} />
      )}
    </Col>
  );
}
```

See [**docs/QUICKSTART.md**](docs/QUICKSTART.md) for embedding `InlaySurface` and streaming `InlayDoc` directly inside a C99 or C++20 host.

---

## Architecture Overview

Inlay compiles TSX/JSX into flat native POD trees once on state change, then hands every idle, hover, scroll, and animation frame directly to Etch in C++ at **zero QuickJS execution**:

```mermaid
flowchart TB
    subgraph Authoring["Declarative & Host Inputs"]
        TSX["TSX / ES Modules<br/>(Built-in Transpiler + Hooks)"]
        Stream["Streaming UTF-8 / Host Models<br/>(InlayDoc / InlayStream / InlayModel)"]
    end

    subgraph InlayCore["Inlay Native Core (Orthodox C++20 / C99 ABI)"]
        VM["Sandboxed QuickJS-NG<br/>(Runs Only on Events & Staged HMR)"]
        Pools["Cached Native POD Tree<br/>(NodeStyle + CanvasCmd + Cascades)"]
        Rich["Rich Content Engines<br/>(Markdown / TeX Math / Mermaid / Portal)"]
    end

    TSX --> VM --> Pools
    Stream --> Rich
    Pools --> Etch["Etch Public C99 ABI (<etch/etch_c.h>)<br/>2-Pass Layout · Adaptive Text · Springs · SDL3 GPU"]
    Rich --> Etch
```

### Two Core Pillars

1. **Declarative TSX & Transactional HMR (`inlay_ui` + `inlay-dev`)**:
   - Built-in zero-dependency TypeScript/TSX transpiler and sandboxed QuickJS-NG VM (no filesystem or network globals) with automatic `.inlay/inlay-env.d.ts` IntelliSense generation and staged HMR that preserves live state on syntax/runtime errors.
   - Composable headless controls (`<Tabs>`, `<Select>`, `<DropdownMenu>`, `<Table>`, `<InputGroup>`, `<Dialog>`, `<Sheet>`, `<Swipeable>`, `<VirtualList>`, `<Presence>`, `<SelectionGroup>`, `<SafeArea>`, `<PullToRefresh>`, `<BottomTabBar>`, `<NavigationStack>`), utility-class cascades (`hover:`, `dark:`, `group-hover:`, `focus-within:`, `@container`, `p-safe`/`pt-safe`/`pb-safe`, `pb-keyboard`, `touch-target`), and a dual-mode 2D GPU `<Canvas>` escape hatch.
   - Typed C/C++ interop via synchronous `action(name, payload)`, cancellable async `request(name, payload)`, million-row `InlayModel` bindings, `EtchTextBuffer` `<CodeEditor>`, zero-copy `<Terminal>`, and custom native `<Slot>` views.
2. **Zero-Browser Rich Content (`inlay_doc`, `inlay_math`, `inlay_diagram`, `inlay_portal`)**:
   - **Streaming Markdown & GFM (`InlayDoc`)**: Incremental CommonMark/GFM parser (`md4c`) with UTF-8 boundary carry, prefix freezing, sticky-bottom LLM streaming, virtualized long documents, cross-block selection, and HTML5 clipboard/export.
   - **Native TeX Math & Mermaid Diagrams**: Frame-arena TeX math typesetter (inline/display math, matrices, radicals, stretchy delimiters, SVG/MathML export) and Sugiyama/Mermaid diagram layout & renderer (flowcharts, sequence, state, class, ER, gantt, gitGraph, mindmap, timeline).
   - **Windowless Portals (`InlayPortal`)**: C99 backend vtable with native underlay support on Windows (WebView2), macOS (`WKWebView`), iOS/iPadOS (`WKWebView`), Android (`android.webkit.WebView`), and Linux (`WebKitGTK`).

---

## Build & Verify

Inlay builds with **CMake 3.24+** and **Ninja**, automatically using a sibling `../Etch` checkout when `Etch 0.1` is not pre-installed.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Useful binaries built in `build/`:
- `inlay-dev`: Standalone TSX HMR host, project scaffolder (`init`), `.d.ts` sync (`types`), mobile `.inlaybundle` packer (`bundle`), wireless mobile HMR server (`serve`), and showcase (`--demo`).
- `cromma_workbench_demo`: Integrated C++ workbench combining streaming docs, math, diagrams, terminal, shader surface, and portal.
- `inlay_document`: Standalone headless Markdown, TeX math, and Mermaid renderer.

### Mobile Templates (Android & Apple iOS/iPadOS)

- **Android (Vulkan + Gradle + NDK r29)**: See [platforms/android/README.md](platforms/android/README.md) (`InlayMobileActivity`, `EtchBridge`, `InlayPortalHost`, edge-to-edge safe areas, `.inlaybundle` asset loading, and `adb reverse` wireless HMR).
- **Apple iOS / iPadOS (Metal + Xcode/CMake)**: See [platforms/ios/README.md](platforms/ios/README.md) (120Hz ProMotion `Info.plist`, QuickJS-NG zero-JIT App Store runtime, CoreText, VoiceOver, and `WKWebView` underlay portal).

---

## Consume with CMake

Include `<inlay/inlay_c.h>` from pure C99 or `<inlay/inlay.h>` from C++20:

```cmake
cmake_minimum_required(VERSION 3.24)
project(my_app LANGUAGES C CXX)

# Subproject mode (discovers sibling ../Etch automatically) or find_package(Inlay 0.1 CONFIG REQUIRED)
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

Inlay is released under the [MIT License](LICENSE). Bundled dependencies (`md4c`, `quickjs-ng`) and attributions are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
