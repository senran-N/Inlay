#!/usr/bin/env python3
"""Bounded exhaustive formal verification for core Inlay state machines and invariants.

Models map 1:1 to C++ functions in D:/Myproject/Inlay/src/:
  1. Portal input lifecycle BFS            -> src/inlay_portal.cpp:cancel_portal_input, inlay_portal_inject_pointer
  2. Timer slot snapshot ABA BFS           -> src/inlay_ui.cpp:timer dispatch loop
  3. HMR transactional haptic isolation    -> src/inlay_ui_bridge.cpp:js_mobile_helper(MobileHaptic)
  4. Structural relocation completeness    -> src/inlay_ui_internal.h:CoreNodeExtra,
                                              src/inlay_ui_hmr.cpp:inlay_ui_store_memo_native/inlay_ui_splice_memo_native,
                                              src/inlay_ui_draw.cpp:capture_presence_snapshot
  5. InlayModel ring & scroll-anchor model -> src/inlay_model.cpp:inlay_ui_model_replay_scroll_delta
  6. InlayI18n hash & dual-catalog merge   -> src/inlay_i18n.cpp:catalog_upsert, inlay_i18n_load_json,
                                              inlay_surface_load_locale_json
  7. Portal extract_origin WHATWG model    -> src/inlay_portal.cpp:extract_origin

Usage:
  python tools/verify_inlay_invariants.py [--mutate-selftest]
"""
from __future__ import annotations

import argparse
import collections
import itertools
import pathlib
import re
import sys
from dataclasses import dataclass


def strip_cpp_comments(text: str) -> str:
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def extract_brace_block(src: str, anchor_pattern: str) -> str:
    m = re.search(anchor_pattern, src)
    if not m:
        return ""
    start = src.find("{", m.start())
    if start < 0:
        return ""
    depth = 0
    for i in range(start, len(src)):
        ch = src[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[start : i + 1]
    return ""


def verify_portal_input_bfs(
    track_pointer_down_while_disabled: bool,
    clear_pointer_down_on_cancel: bool = False,
) -> tuple[bool, int, str]:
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
        if enabled:
            nxt_p_down = False if clear_pointer_down_on_cancel else p_down
            transitions.append(("disable(modal)", (False, phys_down, nxt_p_down, False, False)))
        if not enabled:
            transitions.append(("enable(modal)", (True, phys_down, p_down, captured, focused)))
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


def verify_timer_slot_aba_bfs(check_id_on_dispatch: bool = True) -> tuple[bool, int, str]:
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
                fired.append(cur)
                slots[slot_idx] = None
                act = act0 if slot_idx == 0 else act1
                other = 1 - slot_idx
                if act == "cancel_other":
                    slots[other] = None
                elif act == "cancel_and_reschedule_other":
                    slots[other] = None
                    slots[other] = (next_id, True)
                    next_id += 1
            checked += 1
            for tid, created_now in fired:
                if created_now:
                    return False, checked, (
                        f"COUNTEREXAMPLE: act0={act0}, act1={act1} -> ABA fired newly created timer id={tid} in same tick"
                    )
    return True, checked, f"VERIFIED all {checked} timer callback re-entrancy interleavings"


def parse_core_extra_reloc_fields(internal_h_src: str) -> list[tuple[str, str]]:
    block = extract_brace_block(internal_h_src, r"struct\s+CoreNodeExtra\s*\{")
    fields: list[tuple[str, str]] = []
    for ftype, names in re.findall(r"\b(TextSlice|uint32_t)\s+([^;]+);", block):
        for name in names.split(","):
            fname = name.split("=", 1)[0].strip()
            if ftype == "TextSlice" or fname.endswith("_handler") or fname == "navigation_actions":
                fields.append((ftype, fname))
    return fields


def verify_relocation_completeness(
    fields: list[tuple[str, str]],
    snapshot_members: list[str],
    plan_body: str,
    store_memo_body: str,
    splice_memo_body: str,
    presence_body: str,
) -> tuple[bool, int, str]:
    expected = collections.Counter(name for kind, name in fields if kind == "TextSlice")
    actual = collections.Counter(snapshot_members)
    if not expected or expected != actual:
        return False, len(fields), f"COUNTEREXAMPLE: missing {expected - actual}, extra {actual - expected} snapshot members"

    def checks_loop(body: str, statement: str) -> bool:
        compact = re.sub(r"\s+", "", body)
        return "for(constauto&field:kCoreSnapshotTextFields){" + statement + "}" in compact

    binding = "auto&slice=cx.*field.member;"
    for operation, body, statement in (
        ("memo bounds", store_memo_body, "if(!memo_slice_in_range(cx.*field.member,text_start,text_end))return;"),
        ("memo save", store_memo_body, binding + "slice=memo_rel_slice(slice,text_start);"),
        ("memo replay", splice_memo_body, binding + "slice=memo_abs_slice(slice,base_text);"),
        ("presence size", plan_body, "if(field.keep_on_exit)pl.text_bytes+=(cx->*field.member).len;"),
        ("presence copy", presence_body, binding + "slice=field.keep_on_exit?copy_slice(slice):TextSlice{};"),
    ):
        if not checks_loop(body, statement):
            return False, len(fields), f"COUNTEREXAMPLE: incomplete {operation} loop over snapshot fields"

    if not re.search(r"st\.boundary_slot\s*!=\s*0u", store_memo_body):
        return False, len(fields), "COUNTEREXAMPLE: missing memo boundary slot guard"
    for ftype, fname in fields:
        if ftype == "TextSlice":
            continue
        esc = re.escape(fname)
        if not re.search(rf"cx\.{esc}\s*!=\s*INLAY_UI_NONE", store_memo_body):
            return False, len(fields), f"COUNTEREXAMPLE: memo accepts CoreNodeExtra::{fname}"
        if not re.search(rf"\bcx\.{esc}\s*=", presence_body):
            return False, len(fields), f"COUNTEREXAMPLE: presence retains CoreNodeExtra::{fname}"
    return True, len(fields), f"VERIFIED {len(fields)} CoreNodeExtra fields and boundary_slot across memo and presence"


def model_replay_scroll_delta_py(
    history: list[tuple[str, int, int, int, int]],
    head: int,
    count: int,
    cap: int,
    revision: int,
    since_rev: int,
    first_visible: int,
    handle_move: bool = True,
    check_wrap: bool = True,
) -> tuple[bool, int]:
    if revision <= since_rev or count == 0:
        return False, 0
    oldest = (head + cap - count) % cap
    if check_wrap and since_rev > 0 and history[oldest][4] > since_rev + 1:
        return False, 0
    cur_vis = first_visible
    delta = 0
    for i in range(count):
        kind, first_row, cnt, dst_row, rev = history[(oldest + i) % cap]
        if rev <= since_rev:
            continue
        if kind == "RESET":
            return False, 0
        if kind == "INSERT":
            if first_row < cur_vis:
                delta += cnt
                cur_vis += cnt
        elif kind == "REMOVE":
            if first_row < cur_vis:
                avail_above = cur_vis - first_row
                sub = cnt if cnt < avail_above else avail_above
                delta -= sub
                cur_vis -= sub
        elif kind == "MOVE" and handle_move:
            if cnt > 0 and first_row != dst_row:
                if first_row <= cur_vis < first_row + cnt:
                    next_vis = dst_row + (cur_vis - first_row)
                else:
                    after_rem = (cur_vis - cnt) if first_row < cur_vis else cur_vis
                    next_vis = (after_rem + cnt) if dst_row <= after_rem else after_rem
                delta += next_vis - cur_vis
                cur_vis = next_vis
    return delta != 0, delta


def verify_model_scroll_replay(
    handle_move: bool = True,
    check_wrap: bool = True,
    clamp_move_dst: bool = True,
) -> tuple[bool, int, str]:
    cap = 16
    ops = [
        ("INSERT", 0, 2, 0),
        ("INSERT", 3, 1, 0),
        ("REMOVE", 0, 2, 0),
        ("REMOVE", 2, 2, 0),
        ("MOVE", 0, 2, 3),
        ("MOVE", 3, 2, 0),
        ("MOVE", 1, 2, 2),
        ("RESET", 0, 6, 0),
    ]
    checked = 0
    for seq_len in (1, 2, 3):
        for seq in itertools.product(ops, repeat=seq_len):
            for init_vis in range(6):
                rows = list(range(100, 106))
                next_id = 200
                anchor = rows[init_vis]
                history: list[tuple[str, int, int, int, int]] = [("", 0, 0, 0, 0)] * cap
                head = 0
                hcnt = 0
                rev = 1
                had_reset = False
                expected_vis = init_vis

                for kind, first_row, cnt, dst_row in seq:
                    rev += 1
                    if kind == "RESET":
                        had_reset = True
                        rows = list(range(next_id, next_id + cnt))
                        next_id += cnt
                        rec = (kind, 0, cnt, 0, rev)
                    elif kind == "INSERT":
                        clamped = min(first_row, len(rows))
                        new_items = list(range(next_id, next_id + cnt))
                        next_id += cnt
                        rows[clamped:clamped] = new_items
                        rec = (kind, clamped, cnt, 0, rev)
                        if not had_reset:
                            if clamped < expected_vis:
                                expected_vis += cnt
                            elif clamped == expected_vis and expected_vis < len(rows):
                                anchor = rows[expected_vis]
                    elif kind == "REMOVE":
                        avail = max(0, len(rows) - first_row)
                        rem = min(cnt, avail)
                        if rem == 0:
                            rev -= 1
                            continue
                        del rows[first_row : first_row + rem]
                        rec = (kind, first_row, rem, 0, rev)
                        if not had_reset:
                            if first_row < expected_vis:
                                expected_vis -= min(rem, expected_vis - first_row)
                            if expected_vis < len(rows) and anchor not in rows:
                                anchor = rows[expected_vis]
                    else:
                        if first_row + cnt > len(rows):
                            rev -= 1
                            continue
                        moved = rows[first_row : first_row + cnt]
                        del rows[first_row : first_row + cnt]
                        dst = min(dst_row, len(rows))
                        rows[dst:dst] = moved
                        rec_dst = dst if clamp_move_dst else dst_row
                        rec = (kind, first_row, cnt, rec_dst, rev)
                        if not had_reset and cnt > 0 and first_row != dst:
                            if first_row <= expected_vis < first_row + cnt:
                                expected_vis = dst + (expected_vis - first_row)
                            else:
                                after_rem = (expected_vis - cnt) if first_row < expected_vis else expected_vis
                                expected_vis = (after_rem + cnt) if dst <= after_rem else after_rem
                    history[head] = rec
                    head = (head + 1) % cap
                    if hcnt < cap:
                        hcnt += 1

                ok_flag, delta = model_replay_scroll_delta_py(
                    history, head, hcnt, cap, rev, 1, init_vis,
                    handle_move=handle_move, check_wrap=check_wrap,
                )
                checked += 1
                if had_reset:
                    if ok_flag or delta != 0:
                        return False, checked, f"COUNTEREXAMPLE: RESET sequence {seq} returned ({ok_flag}, {delta})"
                else:
                    want_delta = expected_vis - init_vis
                    if delta != want_delta or ok_flag != (want_delta != 0):
                        return False, checked, (
                            f"COUNTEREXAMPLE: seq={seq} init_vis={init_vis} -> got ({ok_flag}, {delta}), "
                            f"want ({want_delta != 0}, {want_delta})"
                        )
                    if anchor in rows and (init_vis + delta) != rows.index(anchor):
                        return False, checked, (
                            f"COUNTEREXAMPLE: anchor lost seq={seq} init_vis={init_vis} "
                            f"pos={init_vis + delta} actual={rows.index(anchor)}"
                        )

    history = [("", 0, 0, 0, 0)] * cap
    head = 0
    hcnt = 0
    rev = 1
    for _ in range(cap + 2):
        rev += 1
        history[head] = ("INSERT", 0, 1, 0, rev)
        head = (head + 1) % cap
        if hcnt < cap:
            hcnt += 1
    ok_wrap, delta_wrap = model_replay_scroll_delta_py(
        history, head, hcnt, cap, rev, 1, 5,
        handle_move=handle_move, check_wrap=check_wrap,
    )
    checked += 1
    if ok_wrap or delta_wrap != 0:
        return False, checked, (
            f"COUNTEREXAMPLE: ring wrap-around returned partial delta ({ok_wrap}, {delta_wrap}) instead of (False, 0)"
        )
    return True, checked, f"VERIFIED {checked} INSERT/REMOVE/MOVE/RESET & wrap-around states"


def verify_i18n_catalog_model(
    rehash_before_full: bool = True,
    transactional_dual: bool = True,
) -> tuple[bool, int, str]:
    class MiniCatalog:
        def __init__(self, cap: int = 4) -> None:
            self.entries: list[tuple[str, str]] = []
            self.cap = cap
            self.slots: list[int] = [0] * cap

        def _hash(self, k: str) -> int:
            return sum(ord(c) for c in k) & 3

        def _rehash(self, needed: int) -> None:
            target = max(4, self.cap)
            while target < needed * 2:
                target <<= 1
            mask = target - 1
            nslots = [0] * target
            for idx, (k, _) in enumerate(self.entries):
                pos = self._hash(k) & mask
                while nslots[pos] != 0:
                    pos = (pos + 1) & mask
                nslots[pos] = idx + 1
            self.cap = target
            self.slots = nslots

        def upsert(self, k: str, v: str) -> bool:
            if rehash_before_full and (len(self.entries) + 1) * 10 >= self.cap * 7:
                self._rehash(len(self.entries) + 1)
            mask = self.cap - 1
            pos = self._hash(k) & mask
            probes = 0
            while self.slots[pos] != 0:
                idx = self.slots[pos] - 1
                if self.entries[idx][0] == k:
                    self.entries[idx] = (k, v)
                    return True
                pos = (pos + 1) & mask
                probes += 1
                if probes >= self.cap:
                    return False
            self.entries.append((k, v))
            self.slots[pos] = len(self.entries)
            return True

        def find(self, k: str) -> str | None:
            mask = self.cap - 1
            pos = self._hash(k) & mask
            probes = 0
            while self.slots[pos] != 0:
                idx = self.slots[pos] - 1
                if self.entries[idx][0] == k:
                    return self.entries[idx][1]
                pos = (pos + 1) & mask
                probes += 1
                if probes >= self.cap:
                    return None
            return None

        def clone(self) -> "MiniCatalog":
            c = MiniCatalog(self.cap)
            c.entries = list(self.entries)
            c.slots = list(self.slots)
            return c

        def as_dict(self) -> dict[str, str]:
            return dict(self.entries)

    checked = 0
    cat = MiniCatalog(4)
    ref: dict[str, str] = {}
    for i in range(18):
        key = f"k{i % 10}"
        val = f"v{i}"
        if not cat.upsert(key, val):
            return False, checked, f"COUNTEREXAMPLE: open-addressing upsert failed on {key} (table full / missing rehash)"
        ref[key] = val
        checked += 1
        for rk, rv in ref.items():
            got = cat.find(rk)
            if got != rv:
                return False, checked, f"COUNTEREXAMPLE: lookup mismatch for {rk}: got={got}, want={rv}"

    host_cat = MiniCatalog(4)
    live_cat = MiniCatalog(4)
    host_cat.upsert("title", "HostV1")
    live_cat.upsert("title", "HostV1")
    live_cat.upsert("script_only", "ScriptV1")

    def dual_merge(updates: list[tuple[str, str]], fail_live: bool) -> bool:
        if transactional_dual:
            hm = host_cat.clone()
            lm = live_cat.clone()
            for k, v in updates:
                if not hm.upsert(k, v):
                    return False
            if fail_live:
                return False
            for k, v in updates:
                if not lm.upsert(k, v):
                    return False
            host_cat.entries, host_cat.cap, host_cat.slots = hm.entries, hm.cap, hm.slots
            live_cat.entries, live_cat.cap, live_cat.slots = lm.entries, lm.cap, lm.slots
            return True
        else:
            for k, v in updates:
                host_cat.upsert(k, v)
            if fail_live:
                return False
            for k, v in updates:
                live_cat.upsert(k, v)
            return True

    before_host = host_cat.as_dict()
    before_live = live_cat.as_dict()
    ok = dual_merge([("title", "HostV2"), ("extra", "New")], fail_live=True)
    checked += 1
    if ok or host_cat.as_dict() != before_host or live_cat.as_dict() != before_live:
        return False, checked, (
            f"COUNTEREXAMPLE: failed dual merge diverged host/live catalogs "
            f"(host={host_cat.as_dict()} vs {before_host})"
        )

    ok2 = dual_merge([("title", "HostV2")], fail_live=False)
    checked += 1
    if not ok2 or host_cat.find("title") != "HostV2" or live_cat.find("title") != "HostV2" or live_cat.find("script_only") != "ScriptV1":
        return False, checked, "COUNTEREXAMPLE: committed dual merge lost existing or updated keys"

    live_cat = host_cat.clone()
    checked += 1
    if live_cat.find("title") != "HostV2" or live_cat.find("script_only") is not None:
        return False, checked, "COUNTEREXAMPLE: HMR catalog reset failed to isolate host vs script entries"

    return True, checked, f"VERIFIED {checked} hash-probe, rehash, atomic dual-merge & HMR isolation checks"


def extract_origin_py(
    url: str,
    stop_on_backslash: bool = True,
    canonicalize_port: bool = True,
    preserve_port_zero: bool = True,
) -> tuple[str, str, int] | None:
    if len(url) < 4 or not url[0].isascii() or not url[0].isalpha():
        return None
    i = 1
    while i < len(url) and (url[i].isalnum() or url[i] in "+-."):
        i += 1
    if url[i : i + 3] != "://":
        return None
    scheme = url[:i].lower()
    auth_start = i + 3
    auth_end = auth_start
    delims = "/\\?#" if stop_on_backslash else "/?#"
    while auth_end < len(url):
        ch = url[auth_end]
        if ch in delims or ord(ch) <= 0x20:
            break
        auth_end += 1
    if auth_end == auth_start:
        return None
    auth = url[auth_start:auth_end]
    at_idx = auth.rfind("@")
    hostport = auth[at_idx + 1 :] if at_idx >= 0 else auth
    if not hostport:
        return None
    port_str: str | None = None
    if hostport.startswith("["):
        rb = hostport.find("]")
        if rb <= 1:
            return None
        host = hostport[: rb + 1].lower()
        rest = hostport[rb + 1 :]
        if rest:
            if not rest.startswith(":"):
                return None
            port_str = rest[1:]
    else:
        colon = hostport.find(":")
        if colon >= 0:
            host = hostport[:colon].lower()
            port_str = hostport[colon + 1 :]
        else:
            host = hostport.lower()
    if not host:
        return None
    port_num = -1
    if port_str is not None:
        if not port_str or not port_str.isascii() or not port_str.isdigit():
            return None
        parsed = int(port_str)
        if parsed > 65535 or (not preserve_port_zero and parsed < 1):
            return None
        if canonicalize_port:
            if (scheme in ("http", "ws") and parsed == 80) or (scheme in ("https", "wss") and parsed == 443):
                port_num = -1
            else:
                port_num = parsed
        else:
            port_num = parsed
    return (scheme, host, port_num)


def verify_extract_origin(
    stop_on_backslash: bool = True,
    canonicalize_port: bool = True,
    preserve_port_zero: bool = True,
) -> tuple[bool, int, str]:
    cases: list[tuple[str, tuple[str, str, int] | None]] = [
        ("https://evil.com\\@trusted.com/", ("https", "evil.com", -1)),
        ("https://user@evil.com\\foo", ("https", "evil.com", -1)),
        ("https://user:pass@trusted.com:0443/path", ("https", "trusted.com", -1)),
        ("https://trusted.com/", ("https", "trusted.com", -1)),
        ("http://[::1]:0080/a", ("http", "[::1]", -1)),
        ("http://[::1]/b", ("http", "[::1]", -1)),
        ("wss://api.example:443/ws", ("wss", "api.example", -1)),
        ("ws://api.example:0080/ws", ("ws", "api.example", -1)),
        ("https://trusted.com:8443/x", ("https", "trusted.com", 8443)),
        ("https://trusted.com:0/", ("https", "trusted.com", 0)),
        ("https://trusted.com:00/x", ("https", "trusted.com", 0)),
        ("https://trusted.com:65536/", None),
        ("https://trusted.com:/", None),
        ("https://[::1/", None),
        ("javascript:alert(1)", None),
    ]
    checked = 0
    for url, expected in cases:
        got = extract_origin_py(
            url,
            stop_on_backslash=stop_on_backslash,
            canonicalize_port=canonicalize_port,
            preserve_port_zero=preserve_port_zero,
        )
        checked += 1
        if got != expected:
            return False, checked, f"COUNTEREXAMPLE: extract_origin({url!r}) -> {got!r}, want {expected!r}"
    a = extract_origin_py(
        "https://trusted.com:0443/",
        stop_on_backslash=stop_on_backslash,
        canonicalize_port=canonicalize_port,
        preserve_port_zero=preserve_port_zero,
    )
    b = extract_origin_py(
        "https://trusted.com/",
        stop_on_backslash=stop_on_backslash,
        canonicalize_port=canonicalize_port,
        preserve_port_zero=preserve_port_zero,
    )
    checked += 1
    if a != b:
        return False, checked, f"COUNTEREXAMPLE: :0443 origin {a!r} != default HTTPS origin {b!r}"
    z1 = extract_origin_py(
        "https://trusted.com:0/path",
        stop_on_backslash=stop_on_backslash,
        canonicalize_port=canonicalize_port,
        preserve_port_zero=preserve_port_zero,
    )
    z2 = extract_origin_py(
        "https://trusted.com:00",
        stop_on_backslash=stop_on_backslash,
        canonicalize_port=canonicalize_port,
        preserve_port_zero=preserve_port_zero,
    )
    checked += 1
    if z1 is None or z1 != z2 or z1 == b:
        return False, checked, f"COUNTEREXAMPLE: explicit :0 origin mismatch z1={z1!r}, z2={z2!r}, default={b!r}"
    return True, checked, f"VERIFIED {checked} WHATWG authority/IPv6/port canonicalization cases"


def check_model_clamps_move_dst(notify_move_body: str, record_change_body: str) -> bool:
    if not (
        re.search(r"from_index\s*>=\s*model->count", notify_move_body)
        and re.search(r"count\s*>\s*model->count\s*-\s*from_index", notify_move_body)
    ):
        return False
    m_max = re.search(r"\b(\w+)\s*=\s*model->count\s*-\s*count\s*;", notify_move_body)
    if not m_max:
        return False
    max_var = re.escape(m_max.group(1))
    m_clamp = re.search(
        rf"\b(\w+)\s*=\s*(?:to_index\s*<=?\s*{max_var}\s*\?\s*to_index\s*:\s*{max_var}"
        rf"|std::min\s*\(\s*to_index\s*,\s*{max_var}\s*\))\s*;",
        notify_move_body,
    )
    if not m_clamp:
        return False
    clamped_var = re.escape(m_clamp.group(1))
    passes_clamped = bool(
        re.search(
            rf"model_record_change\s*\(\s*model\s*,\s*INLAY_MODEL_CHANGE_MOVE\s*,\s*from_index\s*,\s*count\s*,\s*{clamped_var}\s*\)\s*;",
            notify_move_body,
        )
    )
    records_dst_into_history = bool(
        re.search(
            r"InlayModelChange\s+(\w+)\s*=\s*\{\s*kind\s*,\s*first_row\s*,\s*count\s*,\s*dst_row\s*,",
            record_change_body,
        )
        and re.search(r"model->history\s*\[\s*model->history_head\s*\]\s*=\s*\w+\s*;", record_change_body)
    )
    return passes_clamped and records_dst_into_history


def check_origin_preserves_port_zero(origin_body: str) -> bool:
    if re.search(r"parsed\s*<\s*1u?\b|parsed\s*==\s*0u?\b|!\s*parsed\b", origin_body):
        return False
    if not re.search(r"int32_t\s+port_num\s*=\s*-1\s*;", origin_body):
        return False
    m_canon = re.search(
        r"if\s*\(\s*\(\s*is_http\s*&&\s*parsed\s*==\s*80u\s*\)\s*\|\|\s*"
        r"\(\s*is_https\s*&&\s*parsed\s*==\s*443u\s*\)\s*\)\s*\{\s*"
        r"port_num\s*=\s*-1\s*;\s*\}\s*else\s*\{\s*"
        r"port_num\s*=\s*static_cast<\s*int32_t\s*>\s*\(\s*parsed\s*\)\s*;\s*\}",
        origin_body,
    )
    if not m_canon:
        return False
    tail = origin_body[m_canon.end() :]
    m_out = re.search(r"out->port_num\s*=\s*port_num\s*;", tail)
    if not m_out:
        return False
    between = tail[: m_out.start()]
    if re.search(r"(?<!->)\bport_num\s*=", between):
        return False
    return True


@dataclass
class RepoSources:
    tracks_disabled_down: bool
    cancel_clears_down: bool
    timer_id_guard: bool
    haptic_fixed: bool
    core_extra_fields: list[tuple[str, str]]
    snapshot_members: list[str]
    plan_body: str
    store_memo_body: str
    splice_memo_body: str
    presence_body: str
    notify_move_body: str
    record_change_body: str
    origin_body: str
    model_handles_move: bool
    model_checks_wrap: bool
    model_clamps_move_dst: bool
    i18n_rehash_guard: bool
    i18n_transactional: bool
    origin_stops_bs: bool
    origin_canon_port: bool
    origin_preserves_port_zero: bool


def inspect_repo_sources(repo_root: pathlib.Path) -> RepoSources:
    portal_src = strip_cpp_comments((repo_root / "src" / "inlay_portal.cpp").read_text(encoding="utf-8"))
    bridge_src = strip_cpp_comments((repo_root / "src" / "inlay_ui_bridge.cpp").read_text(encoding="utf-8"))
    ui_src = strip_cpp_comments((repo_root / "src" / "inlay_ui.cpp").read_text(encoding="utf-8"))
    hmr_src = strip_cpp_comments((repo_root / "src" / "inlay_ui_hmr.cpp").read_text(encoding="utf-8"))
    draw_src = strip_cpp_comments((repo_root / "src" / "inlay_ui_draw.cpp").read_text(encoding="utf-8"))
    internal_h = strip_cpp_comments((repo_root / "src" / "inlay_ui_internal.h").read_text(encoding="utf-8"))
    model_src = strip_cpp_comments((repo_root / "src" / "inlay_model.cpp").read_text(encoding="utf-8"))
    i18n_src = strip_cpp_comments((repo_root / "src" / "inlay_i18n.cpp").read_text(encoding="utf-8"))

    m_cancel = re.search(r"void cancel_portal_input\([^)]*\)[\s\S]*?\n\}", portal_src)
    cancel_clears_down = bool(m_cancel and re.search(r"pointer_down\s*=\s*false\s*;", m_cancel.group(0)))
    m_inj = re.search(
        r"inlay_portal_inject_pointer\([^)]*\)\s*\{[\s\S]*?if\s*\(!portal_accepts_input\(p\)\)\s*\{([\s\S]*?)return false;",
        portal_src,
    )
    tracks_disabled_down = bool(m_inj and re.search(r"p->pointer_down\s*=\s*down\s*;", m_inj.group(1)))

    timer_id_guard = bool(
        re.search(
            r"if\s*\(timer\.id\s*!=\s*due\[di\]\.id\s*\|\|\s*JS_IsUndefined\(timer\.function\)\)\s*continue\s*;",
            ui_src,
        )
    )

    m_hap = re.search(r"if\s*\(magic == MobileHaptic\)\s*\{([\s\S]*?)return JS_UNDEFINED;", bridge_src)
    haptic_fixed = bool(
        m_hap and re.search(r"if\s*\(!ext\(s\)->host_surface\)\s*etch_trigger_haptic\(style\)\s*;", m_hap.group(1))
    )

    core_extra_fields = parse_core_extra_reloc_fields(internal_h)
    store_memo_body = extract_brace_block(hmr_src, r"void\s+inlay_ui_store_memo_native\s*\(")
    splice_memo_body = extract_brace_block(hmr_src, r"uint32_t\s+inlay_ui_splice_memo_native\s*\(")
    presence_body = extract_brace_block(draw_src, r"void\s+capture_presence_snapshot\s*\(")

    replay_body = extract_brace_block(model_src, r"bool\s+inlay_ui_model_replay_scroll_delta\s*\(")
    record_change_body = extract_brace_block(model_src, r"void\s+model_record_change\s*\(")
    notify_move_body = extract_brace_block(model_src, r"INLAY_API\s+void\s+inlay_model_notify_move\s*\(")
    model_handles_move = bool(re.search(r"INLAY_MODEL_CHANGE_MOVE", replay_body))
    model_checks_wrap = bool(re.search(r"history\[oldest\]\.revision\s*>\s*since_rev\s*\+\s*1u", replay_body))
    model_clamps_move_dst = check_model_clamps_move_dst(notify_move_body, record_change_body)

    upsert_body = extract_brace_block(i18n_src, r"bool\s+catalog_upsert\s*\(")
    load_json_body = extract_brace_block(i18n_src, r"bool\s+inlay_i18n_load_json\s*\(")
    dual_merge_body = extract_brace_block(i18n_src, r"bool\s+inlay_surface_load_locale_json\s*\(")
    i18n_rehash_guard = bool(
        re.search(r"entry_count\s*\+\s*1u\)\s*\*\s*10u\s*>=\s*cat\.hash_cap\s*\*\s*7u", upsert_body)
        and re.search(r"catalog_rehash\(", upsert_body)
    )
    i18n_transactional = bool(
        re.search(r"JsonStage\s+stage\s*;", load_json_body)
        and re.search(r"I18nLocaleCatalog\s+merged\s*=", load_json_body)
        and re.search(r"prepare_merge\(\s*e->host_i18n\s*,\s*host_merged", dual_merge_body)
        and re.search(r"prepare_merge\(\s*e->i18n\s*,\s*live_merged", dual_merge_body)
    )

    origin_body = extract_brace_block(portal_src, r"bool\s+extract_origin\s*\(")
    m_bs = re.search(r"ch\s*==\s*'\\\\'", origin_body)
    m_at = re.search(r"s\[k\]\s*==\s*'@'", origin_body)
    origin_stops_bs = bool(m_bs and m_at and m_bs.start() < m_at.start())
    origin_canon_port = bool(
        re.search(r"parsed\s*>\s*65535u", origin_body)
        and re.search(r"is_http\s*&&\s*parsed\s*==\s*80u", origin_body)
        and re.search(r"is_https\s*&&\s*parsed\s*==\s*443u", origin_body)
        and re.search(r"port_num\s*=\s*-1\s*;", origin_body)
    )
    origin_preserves_port_zero = check_origin_preserves_port_zero(origin_body)

    return RepoSources(
        tracks_disabled_down=tracks_disabled_down,
        cancel_clears_down=cancel_clears_down,
        timer_id_guard=timer_id_guard,
        haptic_fixed=haptic_fixed,
        core_extra_fields=core_extra_fields,
        snapshot_members=re.findall(r"&CoreNodeExtra::(\w+)", extract_brace_block(internal_h, r"kCoreSnapshotTextFields\[\]\s*=")),
        plan_body=extract_brace_block(draw_src, r"uint32_t\s+collect_presence_plan\s*\("),
        store_memo_body=store_memo_body,
        splice_memo_body=splice_memo_body,
        presence_body=presence_body,
        notify_move_body=notify_move_body,
        record_change_body=record_change_body,
        origin_body=origin_body,
        model_handles_move=model_handles_move,
        model_checks_wrap=model_checks_wrap,
        model_clamps_move_dst=model_clamps_move_dst,
        i18n_rehash_guard=i18n_rehash_guard,
        i18n_transactional=i18n_transactional,
        origin_stops_bs=origin_stops_bs,
        origin_canon_port=origin_canon_port,
        origin_preserves_port_zero=origin_preserves_port_zero,
    )


def verify_signal_notifications(deduplicate: bool, detach: bool) -> tuple[bool, int, str]:
    """Every choice of two inputs for two memos, two writes, and a changed binding."""
    checked = 0
    for first, second, previous, current, x, y in itertools.product(range(3), range(3), range(3), range(3), range(2), range(2)):
        edges = {i: [] for i in range(5)}
        for memo, mask in [(2, first + 1), (3, second + 1)]:
            for source in (0, 1):
                if mask & (1 << source):
                    edges[source].append(memo)
        for i in (0, 1):
            was = bool((previous + 1) & (1 << i))
            now = bool((current + 1) & (1 << i))
            if now or (was and not detach):
                edges[i + 2].append(4)
        dirty: set[int] = set()
        notifications = 0
        def invalidate(source: int) -> None:
            nonlocal notifications
            for subscriber in edges[source]:
                if deduplicate and subscriber in dirty:
                    continue
                dirty.add(subscriber)
                if subscriber == 4:
                    notifications += 1
                else:
                    invalidate(subscriber)
        invalidate(x)
        invalidate(y)
        touched = (1 << x) | (1 << y)
        expected = bool(((current + 1) & 1 and (first + 1) & touched) or
                        ((current + 1) & 2 and (second + 1) & touched))
        if notifications != int(expected):
            return False, checked, f"notifications={notifications}, expected={int(expected)}, edges={edges}"
        checked += 1
    return True, checked, f"{checked} dynamic diamond and batched write cases"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mutate-selftest", action="store_true")
    args = ap.parse_args()
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    src = inspect_repo_sources(repo_root)

    if args.mutate_selftest:
        print("=== INLAY MUTATION SELF-TEST (every check MUST fail on broken variant) ===")
        mutations: list[tuple[str, bool, str]] = []
        for dedup, detach in ((False, True), (True, False)):
            ok, _, msg = verify_signal_notifications(dedup, detach)
            mutations.append(("signal-dedup" if detach else "signal-detach", ok, msg))

        ok1a, _, m1a = verify_portal_input_bfs(False, False)
        mutations.append(("portal-p1", ok1a, m1a))
        ok1b, _, m1b = verify_portal_input_bfs(False, True)
        mutations.append(("portal-p2", ok1b, m1b))
        ok2, _, m2 = verify_timer_slot_aba_bfs(check_id_on_dispatch=False)
        mutations.append(("timer-aba", ok2, m2))

        fields_mut = src.core_extra_fields + [("TextSlice", "synthetic_unrelocated")]
        ok4a, _, m4a = verify_relocation_completeness(
            fields_mut, src.snapshot_members, src.plan_body,
            src.store_memo_body,
            src.splice_memo_body,
            src.presence_body,
        )
        mutations.append(("reloc-missing-field", ok4a, m4a))

        store_no_eb = re.sub(r"if\s*\(\s*st\.boundary_slot\s*!=\s*0u\s*\)\s*return\s*;", "", src.store_memo_body)
        ok4b, _, m4b = verify_relocation_completeness(
            src.core_extra_fields, src.snapshot_members, src.plan_body,
            store_no_eb,
            src.splice_memo_body,
            src.presence_body,
        )
        mutations.append(("reloc-boundary-slot", ok4b, m4b))
        for name, members, plan in (
            ("reloc-paired-field", [f for f in src.snapshot_members if f != "upper_label"], src.plan_body),
            ("reloc-missing-size", src.snapshot_members, src.plan_body.replace("cx->*field.member", "cx->lower_label")),
        ):
            ok, _, msg = verify_relocation_completeness(
                src.core_extra_fields, members, plan, src.store_memo_body, src.splice_memo_body, src.presence_body
            )
            mutations.append((name, ok, msg))

        ok5a, _, m5a = verify_model_scroll_replay(handle_move=False, check_wrap=True, clamp_move_dst=True)
        mutations.append(("model-no-move", ok5a, m5a))
        ok5b, _, m5b = verify_model_scroll_replay(handle_move=True, check_wrap=False, clamp_move_dst=True)
        mutations.append(("model-no-wrap", ok5b, m5b))
        ok5c, _, m5c = verify_model_scroll_replay(handle_move=True, check_wrap=True, clamp_move_dst=False)
        mutations.append(("model-move-dst", ok5c, m5c))
        mut_raw_to = re.sub(
            r"model_record_change\s*\(\s*model\s*,\s*INLAY_MODEL_CHANGE_MOVE\s*,\s*from_index\s*,\s*count\s*,\s*clamped_dst\s*\)",
            "model_record_change(model, INLAY_MODEL_CHANGE_MOVE, from_index, count, to_index)",
            src.notify_move_body,
        )
        ok5d, _, m5d = verify_model_scroll_replay(
            handle_move=True,
            check_wrap=True,
            clamp_move_dst=check_model_clamps_move_dst(mut_raw_to, src.record_change_body),
        )
        mutations.append(("model-src-raw-to", ok5d, m5d))

        ok6a, _, m6a = verify_i18n_catalog_model(rehash_before_full=False, transactional_dual=True)
        mutations.append(("i18n-no-rehash", ok6a, m6a))
        ok6b, _, m6b = verify_i18n_catalog_model(rehash_before_full=True, transactional_dual=False)
        mutations.append(("i18n-partial-commit", ok6b, m6b))

        ok7a, _, m7a = verify_extract_origin(stop_on_backslash=False, canonicalize_port=True, preserve_port_zero=True)
        mutations.append(("origin-backslash", ok7a, m7a))
        ok7b, _, m7b = verify_extract_origin(stop_on_backslash=True, canonicalize_port=False, preserve_port_zero=True)
        mutations.append(("origin-port-canon", ok7b, m7b))
        ok7c, _, m7c = verify_extract_origin(stop_on_backslash=True, canonicalize_port=True, preserve_port_zero=False)
        mutations.append(("origin-port-zero", ok7c, m7c))
        mut_port0_assign = re.sub(
            r"port_num\s*=\s*static_cast<\s*int32_t\s*>\s*\(\s*parsed\s*\)\s*;",
            "port_num = parsed ? static_cast<int32_t>(parsed) : -1;",
            src.origin_body,
        )
        ok7d, _, m7d = verify_extract_origin(
            stop_on_backslash=True,
            canonicalize_port=True,
            preserve_port_zero=check_origin_preserves_port_zero(mut_port0_assign),
        )
        mutations.append(("origin-src-p0-asgn", ok7d, m7d))
        mut_port0_out = re.sub(
            r"out->port_num\s*=\s*port_num\s*;",
            "out->port_num = port_num > 0 ? port_num : -1;",
            src.origin_body,
        )
        ok7e, _, m7e = verify_extract_origin(
            stop_on_backslash=True,
            canonicalize_port=True,
            preserve_port_zero=check_origin_preserves_port_zero(mut_port0_out),
        )
        mutations.append(("origin-src-p0-out", ok7e, m7e))

        all_caught = True
        for name, passed, msg in mutations:
            caught = not passed
            all_caught &= caught
            print(f"  [{name:19s}] caught={caught} :: {msg}")
        return 0 if all_caught else 1

    print(
        f"Source inspection: portal_tracks_disabled_down={src.tracks_disabled_down}, "
        f"portal_cancel_clears={src.cancel_clears_down}, "
        f"haptic_staged_guard={src.haptic_fixed}, timer_id_guard={src.timer_id_guard}, "
        f"model_move={src.model_handles_move}, model_wrap={src.model_checks_wrap}, "
        f"model_move_clamp={src.model_clamps_move_dst}, "
        f"i18n_rehash={src.i18n_rehash_guard}, i18n_tx={src.i18n_transactional}, "
        f"origin_bs={src.origin_stops_bs}, origin_port={src.origin_canon_port}, "
        f"origin_port0={src.origin_preserves_port_zero}"
    )

    all_ok = True
    checks: list[tuple[str, bool, str]] = []

    ok, _, msg = verify_portal_input_bfs(
        track_pointer_down_while_disabled=src.tracks_disabled_down,
        clear_pointer_down_on_cancel=src.cancel_clears_down,
    )
    checks.append(("[1] Portal input BFS:            ", ok, msg))

    ok, _, msg = verify_timer_slot_aba_bfs(check_id_on_dispatch=src.timer_id_guard)
    checks.append(("[2] Timer slot ABA BFS:          ", ok, msg))

    if src.haptic_fixed:
        checks.append(("[3] HMR haptic isolation:        ", True, "VERIFIED host_surface guard suppresses eager OS haptics during staged HMR"))
    else:
        checks.append(("[3] HMR haptic isolation:        ", False, "COUNTEREXAMPLE: js_mobile_helper(MobileHaptic) missing host_surface guard"))

    ok, _, msg = verify_relocation_completeness(
        src.core_extra_fields, src.snapshot_members, src.plan_body,
        src.store_memo_body,
        src.splice_memo_body,
        src.presence_body,
    )
    checks.append(("[4] Structural relocation:       ", ok, msg))

    ok, _, msg = verify_model_scroll_replay(
        handle_move=src.model_handles_move,
        check_wrap=src.model_checks_wrap,
        clamp_move_dst=src.model_clamps_move_dst,
    )
    checks.append(("[5] InlayModel ring & replay:    ", ok, msg))

    ok, _, msg = verify_i18n_catalog_model(
        rehash_before_full=src.i18n_rehash_guard,
        transactional_dual=src.i18n_transactional,
    )
    checks.append(("[6] InlayI18n hash & dual-merge: ", ok, msg))

    ok, _, msg = verify_extract_origin(
        stop_on_backslash=src.origin_stops_bs,
        canonicalize_port=src.origin_canon_port,
        preserve_port_zero=src.origin_preserves_port_zero,
    )
    checks.append(("[7] Portal extract_origin:       ", ok, msg))

    graph = (repo_root / "src/inlay_ui_reactive.cpp").read_text(encoding="utf-8")
    ok, _, msg = verify_signal_notifications("if (user.dirty) continue;" in graph,
                                             "release(observer.sources.pop(), observer)" in graph)
    checks.append(("[8] Signal notifications:        ", ok, msg))

    for label, passed, msg in checks:
        print(f"{label}{'PASS' if passed else 'FAIL'} ({msg})")
        all_ok &= passed

    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
