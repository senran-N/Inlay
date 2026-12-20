# Inlay engineering rules

Read `CLAUDE.md` first. Follow `../Etch/AGENTS.md` as well. Keep pool capacities and watchdog settings in `src/inlay_ui_internal.h`, `include/inlay/inlay_c.h`, and `tests/`. The line counts in `cmake/check_repo_guardrails.cmake` prompt review and do not block releases.

## C++20 and memory use

- Disable exceptions and RTTI. In `src/`, `extensions/`, and host frame paths, exclude virtual widget trees, heap containers such as `std::vector`, `std::string`, and `std::shared_ptr`, and resource-owning RAII wrappers.
- Standalone packaging, bundle generation, and offline tools may use standard containers and scoped resources. Review startup cost, binary size, and cleanup. Keep exceptions and RTTI disabled.
- Validate untrusted caller and script inputs once at `inlay_*`, `inlay::`, and QuickJS bridge boundaries. Trust those checks internally. Allocate temporary rendering data in Etch's frame arena.
- Start surface pools small and grow them geometrically with `inlay_grow_pod`. Use hard limits only to prevent runaway loops, memory exhaustion, or unsafe payloads. Keep `slow_ticks` telemetry separate from the JavaScript watchdog.
- Report rejected payloads at the public boundary. Name the component and the remedy. Never truncate lists to fit a budget. Recycle GPU icon slots with `etch_unregister_icon` on SVG cache eviction and surface teardown.

## Public APIs

- Use only public Etch headers and symbols. Never include `etch/src/*`. Use `INLAY_API` and version descriptors with `struct_size`. Keep the optional `Inlay::inlay_extra` C ABI separate.
- Keep `include/inlay/inlay_c.h` C99-compatible. Include only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, and `<etch/etch_c.h>`. The network, terminal, plugin, and updater headers may also include `<inlay/inlay_c.h>`. The cards header may also include `<inlay/inlay_updater_c.h>`. Restrict `extensions/inlay_extra_c.h` to the three standard C headers.
- Keep `INLAY_ENABLE_NET`, `INLAY_ENABLE_EXTRA`, and `INLAY_MOBILE_EXTRA_HOST` off by default.

## Rendering and reloads

- Keep `inlay_ui` consistent with Etch for layout, styling, typography, selection, motion, and `<Canvas>` drawing. Preserve native `<Video>` with synchronized audio, animated GIF and WebP, pickers, `<Sortable>`, `<Router>`, and opt-in `bindText` and `bindValue` signals.
- Run no QuickJS while idle or during native feedback alone. Explicit subscriptions may dispatch on state changes. `<VirtualList>` may refill rows beyond the prefetch window. Count application callbacks, refills, and test-driver requests separately. Subscriptions must not start an idle loop.
- Block on accessibility, invalid data, and interaction failures. Report advisory design checks such as nesting and text density without blocking valid designs.
- Stage hot reloads with `RebuildTreePools`. Snapshot `useState` and `useReducer` as one shared graph. Preserve router history on the surface and isolate each VM's `FileDialogInbox`. Keep live state intact if reload fails.
- After layout, style, or rendering changes, inspect light and dark PNGs in the ignored `.ci/` directory on `direct3d12` and `vulkan`.

## Dependencies and releases

- Allow single-purpose C libraries under MIT, BSD, or CC0, including `third_party/md4c`, `third_party/quickjs-ng`, and `third_party/monocypher`. Document every `third_party/*` directory in `THIRD_PARTY_NOTICES.md` and package the notices in `_inlay_notices`.
- When `pstack` is installed, use `poteto-mode` by default for nontrivial engineering tasks. Read `poteto-mode/SKILL.md` and the matching `playbooks/<name>.md` before coding. Reread the active playbook after context compaction.
- During 0.x, prioritize the target architecture over backward compatibility. Remove non-core modules first. Migrate callers and delete obsolete APIs in the same change. Keep demos and incomplete implementations out of the core library.
- Use targeted builds and tests during development. Exercise changed interactions and visuals on both renderers. Retain the first failure. CI and release builds must compile without warnings under `/W4 /WX` and pass all CTest targets.
- Record routine changes under `## [Unreleased]` in `CHANGELOG.md`. Never bump `project(inlay VERSION ...)`, `INLAY_VERSION_*`, or `INLAY_ABI_VERSION` unless the user explicitly requests a release.

## Checks by rule (`/correct`)

| Rule | Coverage | Checks |
| --- | --- | --- |
| Public Etch API only | `cmake/check_repo_guardrails.cmake` | `inlay_repo_guardrails` |
| C99 public headers | `inlay_c.h`, `inlay_cards_c.h`, `inlay_net_c.h`, `inlay_terminal_c.h`, `inlay_plugin_c.h`, `inlay_updater_c.h`, and `inlay_extra_c.h` | `inlay_repo_guardrails`, `inlay_c_abi_smoke`, `inlay_downstream_consumers`, `inlay_plugin_boundary_c`, `inlay_plugin_boundary_cpp` |
| Terminal and PTY | `tests/terminal_tests.cpp` covers VT parsing, scrollback, OSC 8, ConPTY, POSIX PTYs, and `<Terminal>` rendering. | `inlay_terminal_contract` runs `inlay_terminal_tests` |
| TSX and signed bundle cards | `tests/cards_tests.cpp` covers streaming fences, isolation, Ed25519 signatures, allowlists, auditing, LRU eviction, and rendering. | `inlay_cards_contract` |
| Core and live host modules | RTTI and container restrictions | Compiler flags, `inlay_repo_guardrails` |
| Signed updates | `tests/updater_tests.cpp` covers Ed25519 bundles, three update slots, rollback, delta reconstruction, and recovery. | `inlay_signed_update_and_rollback` |
| Optional device access | `tests/extra_tests.cpp` covers host authorization and leases. | `inlay_extra_contract` with `-DINLAY_ENABLE_EXTRA=ON` |
| Pool growth | `InlaySurface` pools and `tests/ui_tests.cpp` | `inlay_repo_guardrails`, `sandbox_reactive_hmr` |
| Layout size | `sizeof(NodeStyle) == 128` | `static_assert` in `src/inlay_ui_internal.h` |
| Widget modules | Keep `inlay_ui_widgets_*.cpp` and `inlay_ui_canvas.cpp` separate. Review module length warnings. | `inlay_repo_guardrails` |
| Native interactions | Check signal updates, sorting, video, PCM audio, animated images, and router history across reloads. | `sandbox_reactive_hmr`, `inlay_ui_tests` modes `--sortable`, `--native-media`, `--native-sound`, `--route-history`, and headless D3D12 and Vulkan runs |
| Removed symbols | See `cmake/check_repo_guardrails.cmake` for the list, including `INLAY_UI_CHART`, `Cf2PositionAbsolute`, `Nf2Bare`, and obsolete export functions. | `inlay_repo_guardrails` |
| Versions and labels | Check Etch version sync, `## [Unreleased]`, and generated labels against `tests/consumer.c` and `tests/consumer.cpp`. | `inlay_repo_guardrails`, `inlay_downstream_consumers` |
| Documentation and repository root | Check required documents and stray artifacts. | `inlay_repo_guardrails` |
| CI and release | Compile with `/W4 /WX`. Run CTest and inspect PNGs on both renderers. | `direct3d12` and `vulkan` |
