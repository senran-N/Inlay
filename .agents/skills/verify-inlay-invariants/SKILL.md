---
name: verify-inlay-invariants
description: Formal bounded model checking and property-based verification for Inlay core state machines (Portal input lifecycle, DTCG deep-path isolation, HMR transactional side-effects, timer slot ABA, Markdown streaming equivalence, Mermaid diagrams, and Box stopPropagation). Use whenever touching src/inlay_portal.cpp, src/inlay_tokens.cpp, src/inlay_ui_bridge.cpp, src/inlay_ui_draw.cpp, src/inlay_ui.cpp, src/inlay_doc.cpp, src/inlay_view.cpp, src/inlay_math.cpp, or src/inlay_diagram.cpp.
---

# Verify Inlay Invariants

## Coverage & Sync
- Sync commit: `8456807` on `exp/delusional-pstack` (verified via `tools/verify_inlay_invariants.py`, scratch-mutation test removing `p->pointer_down = false` -> caught RC=1, and full `ctest` 12/12 PASS).
- Covered files & functions:
  - `src/inlay_portal.cpp`: `cancel_portal_input`, `inlay_portal_load_html`, `inlay_portal_poll`, `inlay_portal_go_back`, `inlay_portal_go_forward`
  - `src/inlay_tokens.cpp`: `DtcgParser::parse_object` (192B path buffer isolation)
  - `src/inlay_ui_bridge.cpp`: `apply_stream_cursor`, `js_ls_set_item`, `js_mobile_helper(MobileHaptic)`
  - `src/inlay_ui_draw.cpp`: `dispatch_box_interaction` (`stopPropagation` on disabled Box)
  - `src/inlay_ui.cpp`: timer snapshot dispatch (slot ABA protection)
  - `src/inlay_doc.cpp` & `src/inlay_view.cpp`: single-line `<details>`, streaming chunk equivalence, frozen `<details>` toggle with open code fence
  - `src/inlay_math.cpp` & `src/inlay_diagram.cpp`: non-negative math width, Gregorian Gantt day math, timeline period-cap orphan guard, unclosed class/ER braces

## What is verified (and bounds)
1. **Bounded exhaustive model checker** (`python tools/verify_inlay_invariants.py`):
   - Portal input lifecycle BFS (depth <= 6): proves fresh click after modal/occlusion disable is never swallowed by stale `pointer_down`.
   - DTCG deep-path overflow isolation (`MAX_KEY=64`, `MAX_PATH=192`): proves overflow subtrees skip without resetting path to root `""`.
   - Timer slot snapshot ABA BFS (all 9 re-entrancy interleavings): proves a cancelled+rescheduled slot never fires in the same tick.
   - HMR haptic isolation: verifies `host_surface` staging guard suppresses eager OS haptics during staged HMR.
2. **Executable C++20 property & differential suite** (`ctest --test-dir build -R inlay_property_invariants`):
   - Runs directly against compiled `inlay.lib` verifying streaming UTF-8 chunk equivalence (fixed & random splits), retained live search parity, frozen `<details>` toggle during open code fence, portal input/policy/html-reset, DTCG roundtrip & overflow isolation, math non-negative width, Mermaid gantt/timeline/classDiagram invariants, randomized `InlayStream` differential oracle, transactional HMR rollback, timer ABA, and disabled Box `stopPropagation`.
3. **Out of scope / assumptions**:
   - Models verify single-threaded UI-thread state machines; native WebView2/WKWebView/Android/GTK IPC timing and GPU compositor pixels remain covered by `portal_composition_pixels`, `sandbox_reactive_hmr`, and `inlay_headless_document`.

## Commands
```powershell
python tools/verify_inlay_invariants.py
python tools/verify_inlay_invariants.py --mutate-selftest
ctest --test-dir build -R inlay_property_invariants --output-on-failure
```

## Interpreting failures
- If `--mutate-selftest` fails, the verifier lost mutation sensitivity; fix `tools/verify_inlay_invariants.py`.
- If `verify_inlay_invariants.py` fails on current source, read the printed counterexample and check whether a code edit broke the invariant or intentionally changed the state machine before updating the model.
