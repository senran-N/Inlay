# Inlay Engineering Contract

Read `CLAUDE.md` first. Follow the Etch `AGENTS.md` contract in `../Etch/AGENTS.md`.
- **Orthodox C++20 Core**: No exceptions, RTTI, virtual widget trees, per-frame STL heap containers, or resource-owning RAII wrappers.
- **Anti-Over-Defensive Precision**: Validate untrusted inputs once at public `inlay_*` / `inlay::` boundaries; trust internal invariants. Per-frame rendering uses Etch's frame arena exclusively.
- **Elastic Restraint (No Hardcoded Deadlocks)**: Never use tiny fixed arrays or small hardcoded caps that turn real-world workloads into deadlocks or silent truncation. Start pools small (`8`–`256` entries, `512 B`–`8 KiB` buffers) so idle memory stays lean (`< 10 MB`), grow geometrically on demand, and reserve hard ceilings for genuine DoS / infinite-loop / OOM safety (e.g., `100 ms` default hard JS watchdog with `4 ms` soft `slow_ticks` telemetry; `16 MiB` async/text/state safety caps; `1 MiB` `<Input>` buffer; growable slots/timers/select/form/container/memo/presence pools; `uint32_t` item counts).
- **Strict Public-API Boundary**: Never include private Etch headers (`etch/src/*`) or link private Etch internals. Public C99 headers (`include/inlay/inlay_c.h`) include only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, and `<etch/etch_c.h>`, with `INLAY_API` export macros and versioned `struct_size` ABI descriptors.
- **High-Aesthetic Expressiveness Mandate**:
  - Keep `inlay_ui` in parity with Etch's visual and layout primitives (multi-shadow, multi-stop gradients, vibrancy blur, hover/press/focus, Flexbox/Grid including `auto-fill`/`auto-fit`, `fixed`/`sticky` positioning, 2D transforms/transitions, icons with LRU unregister recycling, overlays, `<SelectionGroup>`, `<CanvasPath>` fillRule/caps/joins/dashes, dynamic `<VirtualList>`, and native `doc`/`math`/`diagram`/`terminal`/`surface`/`portal` bridges) while preserving zero-idle JS ticks and `< 2 ms` HMR.
  - Enforce publication-grade typography and visual craft across `inlay_doc`, `inlay_math`, `inlay_diagram`, and demos in both Light and Dark themes; visually inspect rendered PNGs under ignored `.ci/` after every layout/styling/rendering change.
- **Memory Discipline**: Keep Inlay's own steady-state memory footprint lean (`< 10 MB` typical above Etch) with bounded caches, icon slot recycling (`etch_unregister_icon`), and zero per-frame heap churn.
- **Permitted Pure-C Kernels**: Single-purpose, MIT/BSD pure-C zero-dependency kernels (`third_party/md4c`, `third_party/quickjs-ng`) are permitted when they strictly outperform hand-rolled prototypes; every `third_party/*` dependency MUST be covered in `THIRD_PARTY_NOTICES.md`.
- **Verification & Hygiene**: Release builds must compile with `/W4 /WX` (zero warnings). Verify C99 and C++20 consumers (installed and `add_subdirectory`), streaming chunk equivalence, repo guardrails, and both GPU backends (`direct3d12` and `vulkan`). Keep screenshots and build caches strictly under ignored `.ci/`. Never commit root PNGs or mark unfinished milestones complete.
- **Release Cadence & No Auto-Version-Bumping**: Never bump `project(inlay VERSION ...)`, `INLAY_VERSION_*`, or `INLAY_ABI_VERSION` during normal feature, bugfix, or refactor tasks. Record unreleased work under `## [Unreleased]` in `CHANGELOG.md`; bump version numbers ONLY when the user explicitly requests cutting a release.

## Automated Rule-to-Gate Mapping (`/correct`)

| Engineering Rule | Automated Gate | Trigger |
| --- | --- | --- |
| No private Etch includes (`etch/src/*`) | `cmake/check_repo_guardrails.cmake` (`etch/src/` regex) | `ctest` (`inlay_repo_guardrails`) |
| Strict C99 public header hygiene (`inlay_c.h` includes only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, `<etch/etch_c.h>`) | `cmake/check_repo_guardrails.cmake` + C99 `tests/consumer.c` | `ctest` (`inlay_repo_guardrails`, `inlay_consumer_c`) |
| No STL heap containers (`std::vector`, `std::string`, `std::shared_ptr`, etc.) in `src/` & `tools/` | `cmake/check_repo_guardrails.cmake` (`std::` forbidden token scan) | `ctest` (`inlay_repo_guardrails`) |
| Elastic Restraint: no fixed-size deadlock arrays in `InlaySurface` (`edit_buffer[]`, `slots[]`, `timers[]`, `select_states[]`, `form_states[]`, `container_widths[]`, `memo_cache[]`) | `cmake/check_repo_guardrails.cmake` (`src/inlay_ui_internal.h` pool regex) + behavioral tests in `tests/ui_tests.cpp` | `ctest` (`inlay_repo_guardrails`, `inlay_ui_tests`) |
| Compact hot layout style (`sizeof(NodeStyle) == 128`) | `static_assert(sizeof(NodeStyle) == 128)` in `src/inlay_ui_internal.h` | Every compile |
| Modular widgets & single-file bloat ceiling (`src/inlay_ui_widgets_*.cpp`, `src/inlay_ui_canvas.cpp`, no `inlay_ui_widgets.cpp` monolith) | `cmake/check_repo_guardrails.cmake` (module existence & line caps) | `ctest` (`inlay_repo_guardrails`) |
| No legacy/removed ABI regressions (`INLAY_UI_CHART`, `Cf2Position*`, `Nf2Bare`/`Nf2Leaf`, `etch_terminal_grid_ex`, `shadow_inset`, `open_state`) | `cmake/check_repo_guardrails.cmake` (forbidden legacy token scan) | `ctest` (`inlay_repo_guardrails`) |
| SemVer, `## [Unreleased]` policy & Etch minor version sync (`CMakeLists.txt`, `inlay_c.h`, `CHANGELOG.md`, `InlayConfig.cmake.in`, `check_downstream_consumers.cmake`) + zero hardcoded version literals in `tools/` & `examples/` + no version-stamped test prefixes (`v0NN_`) | `cmake/check_repo_guardrails.cmake` + `tests/consumer.c` / `tests/consumer.cpp` | `ctest` (`inlay_repo_guardrails`, `inlay_downstream_consumers`) |
| `third_party/*` license notice coverage | `cmake/check_repo_guardrails.cmake` (`THIRD_PARTY_NOTICES.md` check) | `ctest` (`inlay_repo_guardrails`) |
| Zero root PNGs & zero `.vectors.png` dumps | `cmake/check_repo_guardrails.cmake` (root `*.png` & `*.vectors.png` glob) | `ctest` (`inlay_repo_guardrails`) |
| Zero compiler warnings (`/W4 /WX` or `-Wall -Wextra -Werror`) | `CMakeLists.txt` warning flags on all targets | Every Release build |
| Dual GPU backend & Light/Dark visual craft | `ctest` on `direct3d12` + `vulkan` and headless PNG renders under `.ci/` | Pre-commit verification |
