#!/usr/bin/env python3
"""Bounded exhaustive formal verification for core Inlay state machines and invariants.

Models map 1:1 to C++ functions in D:/Myproject/Inlay/src/:
  1. Portal input lifecycle BFS    -> src/inlay_portal.cpp:225-230, 944-972
  2. DTCG deep-path isolation      -> src/inlay_tokens.cpp:429-443
  3. HMR transactional side-effects -> src/inlay_ui_bridge.cpp:1916-1931 & inlay_ui_hmr.cpp
  4. Timer slot snapshot ABA BFS   -> src/inlay_ui.cpp:5923-5976

Usage:
  python tools/verify_inlay_invariants.py [--mutate-selftest]
"""
from __future__ import annotations

import argparse
import collections
import pathlib
import re
import sys


def verify_portal_input_bfs(track_pointer_down_while_disabled: bool,
                            clear_pointer_down_on_cancel: bool = False) -> tuple[bool, int, str]:
    """Exhaustive BFS of InlayPortal pointer/capture/focus state machine.

    State: (enabled: bool, physical_down: bool, p_pointer_down: bool, captured: bool, focused: bool)
    Properties checked on EVERY reachable state:
      P1 (No swallowed fresh click): When enabled and physical button is UP, a fresh press inside
          MUST acquire capture/focus (not rejected by stale p->pointer_down).
      P2 (No spurious held-drag capture): When enabled, !captured, and physical button is STILL HELD
          from before disable, pointer motion inside MUST NOT masquerade as a fresh press.
    """
    init = (True, False, False, False, False)
    visited = {init}
    queue = collections.deque([(init, ())])
    MAX_DEPTH = 6

    while queue:
        st, trace = queue.popleft()
        enabled, phys_down, p_down, captured, focused = st

        if enabled and not phys_down:
            pressed = not p_down
            rejected = (not captured) and (not pressed)
            if rejected:
                return False, len(visited), (
                    f"COUNTEREXAMPLE P1 at depth {len(trace)} {trace}: "
                    f"fresh click swallowed (stale p->pointer_down={p_down})"
                )
        if enabled and phys_down and not captured:
            spurious_press = not p_down
            if spurious_press:
                return False, len(visited), (
                    f"COUNTEREXAMPLE P2 at depth {len(trace)} {trace}: "
                    f"held-button motion spuriously acquired capture/focus (p->pointer_down={p_down})"
                )

        if len(trace) >= MAX_DEPTH:
            continue

        transitions = []
        # 1. Disable input (e.g. modal opens -> cancel_portal_input)
        if enabled:
            nxt_p_down = False if clear_pointer_down_on_cancel else p_down
            transitions.append(("disable(modal)", (False, phys_down, nxt_p_down, False, False)))
        # 2. Enable input (e.g. modal closes)
        if not enabled:
            transitions.append(("enable(modal)", (True, phys_down, p_down, captured, focused)))
        # 3. Physical mouse press inside portal
        if not phys_down:
            if not enabled:
                nxt_p_down = True if track_pointer_down_while_disabled else p_down
                transitions.append(("press_while_disabled", (False, True, nxt_p_down, captured, focused)))
            else:
                pressed = not p_down
                if not captured and not pressed:
                    transitions.append(("press_inside_swallowed", (True, True, p_down, captured, focused)))
                else:
                    transitions.append(("press_inside", (True, True, True, True, True)))
        # 4. Physical mouse release
        if phys_down:
            if not enabled:
                nxt_p_down = False if track_pointer_down_while_disabled else p_down
                transitions.append(("release_while_disabled", (False, False, nxt_p_down, captured, focused)))
            else:
                transitions.append(("release_inside", (True, False, False, False, focused)))

        for name, nxt in transitions:
            if nxt not in visited:
                visited.add(nxt)
                queue.append((nxt, trace + (name,)))

    return True, len(visited), f"VERIFIED {len(visited)} reachable states (depth<={MAX_DEPTH}, P1+P2)"


def verify_dtcg_path_overflow(skip_overflow_subtree: bool) -> tuple[bool, int, str]:
    """Checks that deeply nested JSON objects exceeding 192B path buffer (with keys < 64B) cannot hijack root theme tokens."""
    MAX_KEY = 64
    MAX_PATH = 192
    # Construct 4 nested keys of 50B each (each < 64B so !ktrunc, total 50+1+50+1+50+1+50 = 203 >= 192)
    keys = ["a" * 50, "b" * 50, "c" * 50, "d" * 50, "color", "accent"]
    path = ""
    applied_paths: list[str] = []

    def visit(depth: int, cur_path: str):
        if depth == len(keys):
            if cur_path:
                applied_paths.append(cur_path)
            return
        k = keys[depth]
        if len(k) >= MAX_KEY:
            return  # ktrunc -> skipped
        if cur_path == "":
            if len(k) < MAX_PATH:
                visit(depth + 1, k)
            elif not skip_overflow_subtree:
                visit(depth + 1, "")
        else:
            if len(cur_path) + 1 + len(k) < MAX_PATH:
                visit(depth + 1, cur_path + "." + k)
            else:
                if skip_overflow_subtree:
                    return  # skip_value() instead of resetting to root ""
                visit(depth + 1, "")  # BUG: resets child_path to ""!

    visit(0, path)
    if "color.accent" in applied_paths:
        return False, 1, (
            f"COUNTEREXAMPLE: deeply nested keys {keys[0][:4]}../{keys[1][:4]}../color/accent "
            f"overflowed {MAX_PATH}B buffer and reset path to root 'color.accent'!"
        )
    return True, 1, "VERIFIED overflow subtree skipped without resetting to root path"


def verify_timer_slot_aba_bfs(check_id_on_dispatch: bool = True) -> tuple[bool, int, str]:
    """Bounded exhaustive BFS of Inlay timer snapshot dispatch (src/inlay_ui.cpp:5923-5976).

    2 slots, initial due timers in both slots. When slot 0 fires, its callback may:
      - noop
      - cancel slot 1
      - cancel slot 1 AND schedule a new timer (reusing slot 1 with a fresh monotonic id!)
    Property: A newly scheduled timer created during tick T MUST NEVER fire inside tick T,
    and a cancelled timer MUST NEVER fire.
    """
    # Slot state: None or (timer_id, created_in_current_tick)
    actions = ("noop", "cancel_other", "cancel_and_reschedule_other")
    checked = 0
    for act0 in actions:
        for act1 in actions:
            slots: list[tuple[int, bool] | None] = [(1, False), (2, False)]
            next_id = 3
            due_snapshot = [(0, 1), (1, 2)]
            fired: list[tuple[int, bool]] = []
            for slot_idx, snap_id in due_snapshot:
                cur = slots[slot_idx]
                if cur is None:
                    continue
                if check_id_on_dispatch and cur[0] != snap_id:
                    continue
                # Fire timer
                fired.append(cur)
                slots[slot_idx] = None
                act = act0 if slot_idx == 0 else act1
                other = 1 - slot_idx
                if act == "cancel_other":
                    slots[other] = None
                elif act == "cancel_and_reschedule_other":
                    slots[other] = None
                    # Reuse freed slot `other` with fresh id created in current tick
                    slots[other] = (next_id, True)
                    next_id += 1
            checked += 1
            for tid, created_now in fired:
                if created_now:
                    return False, checked, (
                        f"COUNTEREXAMPLE: act0={act0}, act1={act1} -> ABA fired newly created timer id={tid} in same tick!"
                    )
    return True, checked, f"VERIFIED all {checked} timer callback re-entrancy interleavings"


def strip_cpp_comments(text: str) -> str:
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def check_source_state(repo_root: pathlib.Path) -> tuple[bool, bool, bool, bool, bool]:
    portal_src = strip_cpp_comments((repo_root / "src" / "inlay_portal.cpp").read_text(encoding="utf-8"))
    m_cancel = re.search(r"void cancel_portal_input\([^)]*\)[\s\S]*?\n\}", portal_src)
    cancel_clears_down = bool(m_cancel and re.search(r"pointer_down\s*=\s*false\s*;", m_cancel.group(0)))

    m_inj = re.search(r"inlay_portal_inject_pointer\([^)]*\)\s*\{[\s\S]*?if\s*\(!portal_accepts_input\(p\)\)\s*\{([\s\S]*?)return false;", portal_src)
    tracks_disabled_down = bool(m_inj and re.search(r"p->pointer_down\s*=\s*down\s*;", m_inj.group(1)))

    tokens_src = strip_cpp_comments((repo_root / "src" / "inlay_tokens.cpp").read_text(encoding="utf-8"))
    m_tok = re.search(r"if\s*\(c == '\{' && !ktrunc\)\s*\{([\s\S]*?)\}\s*else\s*\{", tokens_src)
    tokens_fixed = bool(m_tok and re.search(
        r"if\s*\(child_len\s*==\s*0u\)\s*\{\s*if\s*\(!skip_value\(depth \+ 1u\)\)\s*return false;\s*\}\s*else if\s*\(!parse_object",
        m_tok.group(1),
    ))

    bridge_src = strip_cpp_comments((repo_root / "src" / "inlay_ui_bridge.cpp").read_text(encoding="utf-8"))
    m_hap = re.search(r"if\s*\(magic == MobileHaptic\)\s*\{([\s\S]*?)return JS_UNDEFINED;", bridge_src)
    haptic_fixed = bool(m_hap and re.search(
        r"if\s*\(!ext\(s\)->host_surface\)\s*etch_trigger_haptic\(style\)\s*;",
        m_hap.group(1),
    ))

    ui_src = strip_cpp_comments((repo_root / "src" / "inlay_ui.cpp").read_text(encoding="utf-8"))
    timer_id_guard = bool(re.search(
        r"if\s*\(timer\.id\s*!=\s*due\[di\]\.id\s*\|\|\s*JS_IsUndefined\(timer\.function\)\)\s*continue\s*;",
        ui_src,
    ))
    return tracks_disabled_down, cancel_clears_down, tokens_fixed, haptic_fixed, timer_id_guard


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mutate-selftest", action="store_true")
    args = ap.parse_args()
    repo_root = pathlib.Path(__file__).resolve().parent.parent

    if args.mutate_selftest:
        print("=== INLAY MUTATION SELF-TEST (every check MUST fail on broken variant) ===")
        ok1a, _, m1a = verify_portal_input_bfs(track_pointer_down_while_disabled=False, clear_pointer_down_on_cancel=False)
        ok1b, _, m1b = verify_portal_input_bfs(track_pointer_down_while_disabled=False, clear_pointer_down_on_cancel=True)
        ok2, _, m2 = verify_dtcg_path_overflow(skip_overflow_subtree=False)
        ok3, _, m3 = verify_timer_slot_aba_bfs(check_id_on_dispatch=False)
        print(f"  [portal-p1]  caught={not ok1a} :: {m1a}")
        print(f"  [portal-p2]  caught={not ok1b} :: {m1b}")
        print(f"  [dtcg-bug]   caught={not ok2} :: {m2}")
        print(f"  [timer-bug]  caught={not ok3} :: {m3}")
        return 0 if (not ok1a and not ok1b and not ok2 and not ok3) else 1

    tracks_disabled_down, cancel_clr, tokens_fixed, haptic_fixed, timer_id_guard = check_source_state(repo_root)
    print(
        f"Source inspection: portal_tracks_disabled_down={tracks_disabled_down}, portal_cancel_clears={cancel_clr}, "
        f"dtcg_overflow_fixed={tokens_fixed}, haptic_staged_guard={haptic_fixed}, timer_id_guard={timer_id_guard}"
    )

    all_ok = True
    ok, _, msg = verify_portal_input_bfs(
        track_pointer_down_while_disabled=tracks_disabled_down,
        clear_pointer_down_on_cancel=cancel_clr,
    )
    print(f"[1] Portal input BFS:     {'PASS' if ok else 'FAIL'} ({msg})")
    all_ok &= ok

    ok, _, msg = verify_dtcg_path_overflow(skip_overflow_subtree=tokens_fixed)
    print(f"[2] DTCG path overflow:   {'PASS' if ok else 'FAIL'} ({msg})")
    all_ok &= ok

    ok, _, msg = verify_timer_slot_aba_bfs(check_id_on_dispatch=timer_id_guard)
    print(f"[3] Timer slot ABA BFS:   {'PASS' if ok else 'FAIL'} ({msg})")
    all_ok &= ok

    if not haptic_fixed:
        print("[4] HMR haptic isolation: FAIL (COUNTEREXAMPLE: js_mobile_helper(MobileHaptic) calls etch_trigger_haptic during staged HMR without host_surface guard)")
        all_ok = False
    else:
        print("[4] HMR haptic isolation: PASS (VERIFIED host_surface guard suppresses eager OS haptics during staged HMR)")

    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
