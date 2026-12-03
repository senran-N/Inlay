# CLAUDE.md — Inlay Architecture Constitution

## 1. Identity & Relationship to Etch
`Inlay` (`inlay::`, C99 prefix `inlay_` / `Inlay`, macro `INLAY_`, target `Inlay::inlay`) is a strict public C99 API consumer of `Etch` (`<etch/etch_c.h>`), paired with zero-cast C++20 convenience wrappers (`<inlay/inlay.h>`).

Together, **Etch + Inlay** form a self-controlled, zero-Electron native desktop UI stack:
- **`Etch`** provides the GPU rendering, two-pass layout, adaptive typography, input/IME, accessibility, and spring motion kernel.
- **`Inlay`** provides two co-equal pillars on top of Etch:
  1. **Declarative TSX & Instant HMR UI Layer (`inlay_ui` + `inlay-dev`)** for rapid, high-aesthetic application authoring without C++ recompilation.
  2. **Zero-Browser Native Rich Content (`inlay_doc`, `inlay_math`, `inlay_diagram`, `inlay_portal`)** for streaming Markdown/GFM, publication-grade TeX math, Mermaid diagrams, and on-demand WebView portals.

---

## 2. Pillar 1: Declarative TSX & Transactional HMR (`src/inlay_ui*.cpp`)
- **Sandboxed Reactive Runtime**: Powered by optional MIT pure-C `third_party/quickjs-ng` (`INLAY_ENABLE_SCRIPT`) with zero filesystem, OS, or network globals, configurable memory/stack budgets, soft frame-budget telemetry, and a hard infinite-loop watchdog.
- **Zero-Idle-JS Execution Model**: Built-in TypeScript/TSX transpilation (preserving line numbers across type erasure, enums, and constructor parameter properties) runs only when scripts load or events mutate state. Resulting views materialize into flat native POD pools (`RebuildTreePools`) so idle frames, hover/focus cascades, scrolling, `<Canvas>` vector replay, and spring/FLIP animations execute purely in C++.
- **Elastic Restraint & Modular Structure**: Surface pools start small for a minimal idle footprint and grow geometrically on demand (concrete capacities and safety ceilings are defined in `src/inlay_ui_internal.h` and enforced in `tests/ui_tests.cpp`). Extended widgets are split by domain across `inlay_ui_widgets_data.cpp`, `inlay_ui_widgets_overlays.cpp`, `inlay_ui_widgets_content.cpp`, and `inlay_ui_canvas.cpp`.
- **Full Visual & Behavioral Parity with Etch**:
  - *Styling & Cascades*: Multi-layer/inset shadows, multi-stop Oklab gradients, Kawase `backdropBlur` vibrancy, continuous corners, 2D transforms/transitions, cascading text inheritance, and native C++ `hover:`, `active:`, `focus:`, `dark:`, `group-hover:`, `group-active:`, and `focus-within:` modifiers plus `@container` queries.
  - *Layout & Motion*: Full Flexbox (including baseline alignment), 2D CSS Grid track templates (including `auto-fill`/`auto-fit`), `relative`/`absolute`/`fixed`/`sticky` inset positioning, `heroId` shared-element glides, `animateChildren` container FLIP, `<Presence>` unmount snapshot transitions, and velocity-inherited `<Sheet>` / `<Swipeable>` gestures.
  - *Composable Controls & Bridges*: Headless compound `<Tabs>`, `<Select>`, `<DropdownMenu>`, `<Table>`, `<InputGroup>`, `<Dialog>`, variable-height Fenwick `<VirtualList>`, `<SelectionGroup>`, 2D GPU `<Canvas>`, built-in Lucide `<Icon>` and LRU-recycled `<Svg>`, plus native bindings for `InlayDoc`, `InlayModel`, `InlayStream`, `EtchTextBuffer` (`<CodeEditor>`), `<DiffView>`, `<Terminal>`, `<Slot>`, and `<Portal>`.

---

## 3. Pillar 2: Native Rich Content Stack
- **Streaming Document Engine (`src/inlay_doc.cpp`, `src/inlay_view.cpp`, `third_party/md4c`)**: Incremental CommonMark + GFM parser with UTF-8 boundary carry, prefix freezing, strict chunk-size streaming equivalence, virtualized long-document views, sticky-bottom streaming scroll, cross-block selection, and HTML5/Markdown clipboard & export.
- **Native TeX Math (`src/inlay_math.cpp`)**: Frame-arena TeX layout engine supporting display/text/script styles, operator spacing classes, radicals, big-operator limits, matrices/`aligned`/`cases`, stretchy delimiters, baseline-aligned inline math, and SVG/MathML export.
- **Native Mermaid Diagrams (`src/inlay_diagram.cpp`)**: Sugiyama layered graph layout and renderer supporting flowcharts (nested subgraphs, feedback routing), sequence, state, class, ER, pie, gantt, gitGraph, mindmap, and timeline diagrams with cross-frame layout caching and SVG export.
- **Windowless Portals (`src/inlay_portal*.cpp`)**: Synchronous C99 backend vtable separating host occlusion from geometric visibility, with optional Windows DirectComposition WebView2 underlay hosting (`INLAY_ENABLE_PORTAL_WEBVIEW2`).

---

## 4. Craft, Packaging & Release Governance
- **Visual Craft**: Inspect actual Light and Dark headless PNG renders across `direct3d12` and `vulkan` for typographic hierarchy, spacing, math/diagram clarity, and theme cohesion.
- **Pure C99 ABI**: `<inlay/inlay_c.h>` includes only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, and `<etch/etch_c.h>`, with versioned `struct_size` descriptors and `/W4 /WX` clean builds.
- **Release Cadence**: Routine changes accumulate under `## [Unreleased]` in `CHANGELOG.md`; version and ABI numbers advance only when explicitly cutting a release.
