---
name: verify-inlay-invariants
description: Formal bounded model checking and property-based verification for Inlay core state machines (Portal input lifecycle, timer slot ABA, HMR transactional side-effects, CoreNodeExtra structural relocation completeness, InlayModel ring buffer scroll replay, InlayI18n open-addressing & dual-catalog merge, Portal extract_origin WHATWG authority/port invariants, Markdown streaming equivalence, Mermaid diagrams, and Box stopPropagation). Use whenever touching src/inlay_portal.cpp, src/inlay_ui_bridge.cpp, src/inlay_ui_draw.cpp, src/inlay_ui_hmr.cpp, src/inlay_ui_internal.h, src/inlay_ui.cpp, src/inlay_model.cpp, src/inlay_i18n.cpp, src/inlay_doc.cpp, src/inlay_view.cpp, src/inlay_math.cpp, or src/inlay_diagram.cpp.
---

# Verify Inlay Invariants

## Coverage & Sync
- Covered files & functions:
  - `src/inlay_portal.cpp`: `cancel_portal_input`, `inlay_portal_inject_pointer`, `extract_origin`, `inlay_portal_load_html`, `inlay_portal_poll`, `inlay_portal_go_back`, `inlay_portal_go_forward`
  - `src/inlay_ui_bridge.cpp`: `js_ls_set_item`, `js_mobile_helper(MobileHaptic)`
  - `src/inlay_ui_internal.h`, `src/inlay_ui_hmr.cpp`, `src/inlay_ui_draw.cpp`: `CoreNodeExtra` field relocation across `inlay_ui_store_memo_native`, `inlay_ui_splice_memo_native`, and `capture_presence_snapshot`, plus `<ErrorBoundary>` `boundary_slot` guard
  - `src/inlay_model.cpp`: `inlay_ui_model_replay_scroll_delta` (`INSERT`/`REMOVE`/`MOVE`/`RESET` + 16-entry ring wrap-around)
  - `src/inlay_i18n.cpp`: `catalog_upsert`, `catalog_rehash`, `inlay_i18n_load_json`, `inlay_surface_load_locale_json`
  - `src/inlay_ui.cpp`: timer snapshot dispatch (slot ABA protection)
  - `src/inlay_doc.cpp` & `src/inlay_view.cpp`: single-line `<details>`, streaming chunk equivalence, frozen `<details>` toggle with open code fence
  - `src/inlay_math.cpp` & `src/inlay_diagram.cpp`: non-negative math width, Gregorian Gantt day math, elastic timeline period bounds & orphan guard, unclosed class/ER braces

## What is verified (and bounds)
1. **Bounded exhaustive model checker** (`python tools/verify_inlay_invariants.py`):
   - **[1] Portal input lifecycle BFS (depth <= 6)**: proves fresh click after modal/occlusion disable is never swallowed by stale `pointer_down` and held drags never spuriously acquire capture.
   - **[2] Timer slot snapshot ABA BFS (all 9 re-entrancy interleavings)**: proves a cancelled+rescheduled slot never fires in the same tick.
   - **[3] HMR haptic isolation**: verifies `host_surface` staging guard suppresses eager OS haptics during staged HMR.
   - **[4] Structural relocation completeness**: parses every `TextSlice`, `*_handler`, and `navigation_actions` field of `struct CoreNodeExtra` from `src/inlay_ui_internal.h` and proves every field (plus `st.boundary_slot != 0u`) is handled in `inlay_ui_store_memo_native`, `inlay_ui_splice_memo_native`, and `capture_presence_snapshot`.
   - **[5] `InlayModel` ring buffer & scroll-anchor replay**: exhaustively checks length 1..3 sequences of `INSERT`/`REMOVE`/`MOVE`/`RESET` against an exact row-ID array plus >16-change ring wrap-around resync.
   - **[6] `InlayI18n` open-addressing & dual-catalog merge**: checks linear-probing rehash invariants and atomic host+live dual-catalog rollback under failure and HMR reset.
   - **[7] Portal `extract_origin` WHATWG authority/port invariants**: checks `'\\'` authority termination before `'@'` userinfo stripping, IPv6 brackets, `1..65535` numeric validation, and default port (`80`/`443`) canonicalization.
2. **Executable C++20 property & differential suite** (`ctest --test-dir build -R inlay_property_invariants`):
   - Runs directly against compiled `inlay.lib` verifying streaming UTF-8 chunk equivalence, retained live search parity, frozen `<details>` toggle, portal input/policy/html-reset, math non-negative width, Mermaid gantt/timeline/classDiagram invariants, transactional HMR rollback, timer ABA, and disabled Box `stopPropagation`.
3. **Out of scope / assumptions**:
   - Models verify single-threaded UI-thread state machines; native WebView2/WKWebView/Android/GTK IPC timing and GPU compositor pixels remain covered by `portal_composition_pixels`, `sandbox_reactive_hmr`, and `inlay_headless_document`.

## Commands
```powershell
python tools/verify_inlay_invariants.py
python tools/verify_inlay_invariants.py --mutate-selftest
ctest --test-dir build -R inlay_property_invariants --output-on-failure
```

## Interpreting failures
- If `--mutate-selftest` fails (any of the 11 mutations not caught), the verifier lost mutation sensitivity; fix `tools/verify_inlay_invariants.py`.
- If `verify_inlay_invariants.py` fails on current source, read the printed counterexample and check whether a code edit broke the invariant or intentionally changed the state machine before updating the model.
