# Inlay Engineering Contract

Read `CLAUDE.md` first and follow the companion Etch contract in `../Etch/AGENTS.md`. Concrete pool capacities, watchdog timeouts, and line-count thresholds live in source constants (`src/inlay_ui_internal.h`), CMake guardrails (`cmake/check_repo_guardrails.cmake`), and tests (`tests/`), not hardcoded in prose where they go stale.

- **Orthodox C++20 Core**: No exceptions, RTTI, virtual widget trees, STL heap containers (`std::vector`, `std::string`, `std::shared_ptr`, etc.), or resource-owning RAII wrappers in `src/`, `tools/`, and `extensions/`.
- **Anti-Over-Defensive Precision**: Validate untrusted caller/script inputs once at public `inlay_*` / `inlay::` and QuickJS bridge boundaries; trust internal invariants. Per-frame rendering allocates temporaries strictly from Etch's frame arena.
- **Elastic Restraint (No Hardcoded Deadlocks)**: Start surface pools small for a lean idle footprint and grow geometrically (`inlay_grow_pod`) on demand; reserve hard upper bounds strictly for infinite-loop, OOM, or untrusted-payload safety, and separate soft frame-budget telemetry (`slow_ticks`) from the hard JS watchdog. Recycle GPU icon slots (`etch_unregister_icon`) on SVG cache eviction and surface teardown.
- **Strict Public-API Boundary**: Never include private Etch headers (`etch/src/*`) or link private Etch symbols. Public C99 headers (`include/inlay/inlay_c.h`, `include/inlay/inlay_net_c.h`, `include/inlay/inlay_updater_c.h`, and optional `extensions/inlay_extra_c.h`) include only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, `<etch/etch_c.h>`, or `<inlay/inlay_c.h>`, using `INLAY_API` (or `Inlay::inlay_extra` C ABI) and versioned `struct_size` descriptors. Optional extensions (`INLAY_ENABLE_NET=OFF`, `INLAY_ENABLE_EXTRA=OFF`, `INLAY_MOBILE_EXTRA_HOST=OFF`) remain strictly opt-in so core binary/memory footprint stays lean.
- **High-Aesthetic Expressiveness & Zero-Idle-JS Invariant**:
  - Keep `inlay_ui` in parity with Etch's visual, layout, typography, vector `<Canvas>`, selection, native `<Video>` (with synchronized audio timeline) / animated GIF/WebP, `<Calendar>`/`<DatePicker>`/`<TimeField>`, `<Sortable>`, `<Router>`, opt-in signals (`bindText`/`bindValue`), and physical motion primitives while guaranteeing **zero QuickJS execution on idle, hover, scroll, native drag, animated-media, and spring-settle frames**.
  - Maintain transactional staged HMR (`RebuildTreePools`) that snapshots `useState`/`useReducer` as a single shared data graph, preserves surface-owned router history, isolates per-VM `FileDialogInbox` lifetimes, and leaves live state intact on reload errors.
  - Visually inspect Light and Dark headless PNG renders under ignored `.ci/` across `direct3d12` and `vulkan` after layout, styling, or rendering changes.
- **Permitted Pure-C Kernels**: Single-purpose MIT/BSD/CC0 pure-C kernels (`third_party/md4c`, `third_party/quickjs-ng`, `third_party/monocypher`) are permitted; every `third_party/*` directory must be covered in `THIRD_PARTY_NOTICES.md` and shipped in `_inlay_notices` for packaged notice gates.
- **Agent Execution Protocol (`pstack`)**: When `pstack` is installed, run non-trivial engineering tasks in `poteto-mode` by default — read `poteto-mode/SKILL.md` and the matching `playbooks/<name>.md` before coding, and re-read the active playbook after context compaction instead of relying on summary memory.
- **0.x Developer Preview Architecture Policy**: While major version is `0`, optimize for clean end-state architecture over backward compatibility: subtract non-core modules first, migrate callers and delete legacy APIs in the same wave, and keep demo-grade / "exists-in-name-only" features out of the core library.
- **Verification & Release Cadence**: Release builds must compile with `/W4 /WX` (zero warnings) and pass all CTest targets. Record routine features, fixes, and refactors under `## [Unreleased]` in `CHANGELOG.md` — **never bump `project(inlay VERSION ...)`, `INLAY_VERSION_*`, or `INLAY_ABI_VERSION` unless the user explicitly asks to cut a release**.

## Automated Rule-to-Gate Mapping (`/correct`)

| Engineering Rule | Automated Gate | Trigger |
| --- | --- | --- |
| No private Etch includes (`etch/src/*`) | `cmake/check_repo_guardrails.cmake` | `ctest` (`inlay_repo_guardrails`) |
| Strict C99 public header hygiene (`inlay_c.h`, `inlay_net_c.h`, `inlay_updater_c.h`, `inlay_extra_c.h`) | `cmake/check_repo_guardrails.cmake` + C99 `tests/consumer.c` | `ctest` (`inlay_repo_guardrails`, `inlay_c_abi_smoke`, `inlay_downstream_consumers`) |
| No forbidden STL containers or RTTI in `src/`, `tools/`, & `extensions/` | `cmake/check_repo_guardrails.cmake` | `ctest` (`inlay_repo_guardrails`) |
| Authenticated Ed25519 bundles, 3-slot atomic updater, rollback, delta reconstruction & recovery | `tests/updater_tests.cpp` (`inlay_signed_update_and_rollback`) | `ctest` |
| Default-off host-authorized `Inlay::inlay_extra` capability/lease contract | `tests/extra_tests.cpp` (`inlay_extra_contract`) | `ctest` with `-DINLAY_ENABLE_EXTRA=ON` |
| Elastic Restraint: growable pools instead of fixed deadlock arrays in `InlaySurface` | `cmake/check_repo_guardrails.cmake` + `tests/ui_tests.cpp` | `ctest` (`inlay_repo_guardrails`, `sandbox_reactive_hmr`) |
| Compact hot layout style (`sizeof(NodeStyle) == 128`) | `static_assert` in `src/inlay_ui_internal.h` | Every compile |
| Modular widget split (`inlay_ui_widgets_{data,overlays,content,forms,sortable,media}.cpp`, `inlay_ui_canvas.cpp`) & module size caps | `cmake/check_repo_guardrails.cmake` | `ctest` (`inlay_repo_guardrails`) |
| Zero-idle-JS interactive invariants (signals leaf patch, `<Sortable>` drags, `<Video>` + PCM audio / animated images, `<Router>` history & HMR preservation) | `tests/ui_tests.cpp` (`--sortable`, `--native-media`, `--native-sound`, `--route-history`, `sandbox_reactive_hmr`) | `ctest` + D3D12 & Vulkan headless runs |
| No removed legacy symbols (`INLAY_UI_CHART`, `Cf2Position*`, `Nf2Bare`, `inlay_genui_*`, `inlay_tokens_*`, `inlay_stream_*`, `inlay_*_export_*`, etc.) | `cmake/check_repo_guardrails.cmake` | `ctest` (`inlay_repo_guardrails`) |
| SemVer, `## [Unreleased]` policy, Etch version sync & no hardcoded/version-stamped labels | `cmake/check_repo_guardrails.cmake` + `tests/consumer.c` / `tests/consumer.cpp` | `ctest` (`inlay_repo_guardrails`, `inlay_downstream_consumers`) |
| Governance docs (`README.md`, `docs/QUICKSTART.md`, `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md`) & clean root | `cmake/check_repo_guardrails.cmake` | `ctest` (`inlay_repo_guardrails`) |
| Zero compiler warnings & dual-backend visual/behavioral verification | `/W4 /WX` + full `ctest` on `direct3d12` and `vulkan` + `.ci/` PNG inspection | Every build & pre-commit check |
