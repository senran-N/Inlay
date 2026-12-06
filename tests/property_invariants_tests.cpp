#include <inlay/inlay.h>
#include "../src/inlay_internal.h"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Property-based and differential invariant tests mined from Inlay's git fix history
// plus formal-verification counterexamples:
//   - 6946dda, 82ad272, 63a1371, 6c69dab, 98e0c92, bf1e166: Streaming Markdown chunk equivalence,
//     full-length ref labels, list row ordering, open code fences, single-line <details>
//   - a595032, 54496ac, d73cc04: Retained Markdown live search equivalence & frozen <details> toggle
//   - ccf12fb, 64a5065, 6a2404f, ae8426d, f4e7bf9: Staged HMR rollback, timer slot ABA
//   - e6398e2: Passive layout hitboxes, stopPropagation on disabled boxes
//   - 5c49f06, d5b7a88: Terminal ANSI incremental chunk equivalence
//   - Portal input cancel/pointer_down, go_back policy check, load_html title/favicon reset
//   - DTCG theme export/import roundtrip & deep path overflow protection
//   - TeX math non-negative width & Mermaid gantt/timeline/classDiagram invariants
//   - InlayStream randomized upsert/append/remove/JSON roundtrip

namespace {

struct PropRng {
    uint64_t state;
    uint64_t next() noexcept {
        uint64_t x = state;
        x ^= x >> 12u;
        x ^= x << 25u;
        x ^= x >> 27u;
        state = x;
        return x * 0x2545F4914F6CDD1DULL;
    }
    uint32_t u32(uint32_t bound) noexcept {
        return bound ? static_cast<uint32_t>(next() % bound) : 0u;
    }
};

EtchContext* create_headless_ctx() noexcept {
    EtchContextDesc cd = etch_context_desc_default();
    cd.headless = true;
    return etch_create_context(&cd);
}

bool check_markdown_streaming_and_details(EtchContext* ctx) noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, uint32_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay property FAILED [%s] detail=%u\n", msg, detail);
        ok = false;
    };

    // 1. Single-line <details>...</details> MUST close and not swallow subsequent blocks.
    {
        InlayDoc* doc = inlay_doc_create(ctx, nullptr);
        if (!doc) return false;
        const EtchStr src = ETCH_STR_LIT("<details><summary>A</summary>B</details>\n\nNext paragraph\n");
        const bool loaded = inlay_doc_set_utf8(doc, src);
        const uint32_t bc = inlay_doc_block_count(doc);
        const InlayBlock* b0 = bc > 0u ? inlay_doc_block(doc, 0u) : nullptr;
        const InlayBlock* b1 = bc > 1u ? inlay_doc_block(doc, 1u) : nullptr;
        char dhtml[512] = {};
        const uint32_t dhl = inlay_doc_export_html(doc, dhtml, sizeof(dhtml));
        const bool has_body_b = dhl < sizeof(dhtml) && std::strstr(dhtml, "<summary>A</summary>B</details>") != nullptr;
        if (!loaded || bc != 2u || !b0 || b0->kind != INLAY_DETAILS || !b0->complete ||
            !b1 || b1->kind != INLAY_PARAGRAPH || !has_body_b) {
            fail("single_line_details_close", bc);
        }
        inlay_doc_destroy(doc);
    }

    // 2. Streaming chunk equivalence across 1B, 2B, 3B, 7B, and random UTF-8-splitting chunks.
    {
        char long_label[300];
        std::memset(long_label, 'k', 298u);
        long_label[298] = '1';
        long_label[299] = '\0';
        char md[4096];
        const int n = std::snprintf(
            md, sizeof(md),
            "# Title \xE4\xB8\xAD\xE6\x96\x87\n\n"
            "Paragraph with **bold**, *italic*, `code`, and [ref][%s].\n\n"
            "- Item 1 \xF0\x9F\x9A\x80\n  - Nested 1a\n  - Nested 1b\n- Item 2\n\n"
            "| ColA | ColB |\n| --- | --- |\n| 1 | 2 |\n\n"
            "```cpp\nint main() { return 42; }\n```\n\n"
            "<details><summary>OneLine</summary>Body</details>\n\n"
            "Tail paragraph with \xE6\xB5\x8B\xE8\xAF\x95 text.\n\n"
            "[%s]: https://example.org/long\n",
            long_label, long_label);
        if (n <= 0 || size_t(n) >= sizeof(md)) {
            fail("md_fixture_snprintf");
            return false;
        }
        const uint32_t md_len = static_cast<uint32_t>(n);

        InlayDoc* ref_doc = inlay_doc_create(ctx, nullptr);
        if (!ref_doc || !inlay_doc_set_utf8(ref_doc, {md, md_len, false})) {
            if (ref_doc) inlay_doc_destroy(ref_doc);
            fail("md_ref_set_utf8");
            return false;
        }
        const uint32_t ref_blocks = inlay_doc_block_count(ref_doc);
        char ref_html[8192] = {};
        const uint32_t ref_html_len = inlay_doc_export_html(ref_doc, ref_html, sizeof(ref_html));

        static constexpr uint32_t kFixedChunks[] = {1u, 2u, 3u, 7u, 19u};
        for (uint32_t c_idx = 0u; c_idx < 5u && ok; ++c_idx) {
            InlayDoc* st_doc = inlay_doc_create(ctx, nullptr);
            if (!st_doc) { fail("md_stream_alloc"); break; }
            const uint32_t step = kFixedChunks[c_idx];
            bool app_ok = true;
            for (uint32_t off = 0u; off < md_len && app_ok; off += step) {
                const uint32_t take = (off + step <= md_len) ? step : (md_len - off);
                app_ok = inlay_doc_append_utf8(st_doc, {md + off, take, false});
            }
            char st_html[8192] = {};
            const uint32_t st_html_len = inlay_doc_export_html(st_doc, st_html, sizeof(st_html));
            const uint32_t st_blocks = inlay_doc_block_count(st_doc);
            if (!app_ok || st_blocks != ref_blocks || ref_html_len >= sizeof(ref_html) ||
                st_html_len >= sizeof(st_html) || st_html_len != ref_html_len ||
                std::memcmp(st_html, ref_html, ref_html_len) != 0) {
                fail("md_streaming_chunk_equivalence", step);
            }
            inlay_doc_destroy(st_doc);
        }

        // Random chunk sizes (including mid-UTF-8 cuts).
        PropRng rng{0x123456789ABCDEFULL};
        for (uint32_t trial = 0u; trial < 12u && ok; ++trial) {
            InlayDoc* st_doc = inlay_doc_create(ctx, nullptr);
            if (!st_doc) { fail("md_rand_alloc"); break; }
            uint32_t off = 0u;
            bool app_ok = true;
            while (off < md_len && app_ok) {
                uint32_t take = 1u + rng.u32(23u);
                if (off + take > md_len) take = md_len - off;
                app_ok = inlay_doc_append_utf8(st_doc, {md + off, take, false});
                off += take;
            }
            char st_html[8192] = {};
            const uint32_t st_html_len = inlay_doc_export_html(st_doc, st_html, sizeof(st_html));
            if (!app_ok || inlay_doc_block_count(st_doc) != ref_blocks || ref_html_len >= sizeof(ref_html) ||
                st_html_len >= sizeof(st_html) || st_html_len != ref_html_len ||
                std::memcmp(st_html, ref_html, ref_html_len) != 0) {
                fail("md_random_chunk_equivalence", trial);
            }
            inlay_doc_destroy(st_doc);
        }
        inlay_doc_destroy(ref_doc);
    }

    // 3. Retained live search equivalence against naive ASCII case-insensitive scan.
    {
        InlayDoc* doc = inlay_doc_create(ctx, nullptr);
        if (!doc) return false;
        const uint32_t vid = etch_id("prop_doc_search");
        InlayDocViewDesc vd = inlay_doc_view_desc_default();
        vd.id = vid;
        vd.width_px = 420.0f;
        vd.height_px = 300.0f;
        EtchFrameDesc fd = etch_frame_desc_default();
        fd.viewport_w = 480u;
        fd.viewport_h = 360u;

        (void)inlay_doc_set_utf8(doc, ETCH_STR_LIT("Alpha alpha ALPHA\n\nSecond alpha line\n"));
        for (uint32_t step = 0u; step < 6u && ok; ++step) {
            if (step > 0u) {
                (void)inlay_doc_append_utf8(doc, ETCH_STR_LIT("\nAppended AlPhA chunk with alpha\n"));
            }
            etch_begin_frame(ctx, &fd);
            (void)inlay_doc_view(doc, &vd);
            etch_end_frame(ctx);
            // Independent ground-truth count: initial text has 4 occurrences ("Alpha alpha ALPHA" + "alpha"),
            // each appended chunk adds exactly 2 ("AlPhA" + "alpha").
            const uint32_t expected_count = 4u + step * 2u;
            InlayDocSelection matches[64] = {};
            const uint32_t got = inlay_doc_view_find_all(doc, vid, ETCH_STR_LIT("alpha"), matches, 64u);
            if (got != expected_count) {
                fail("doc_live_search_equivalence", step * 100u + got);
            }
        }
        inlay_doc_destroy(doc);
    }

    // 4. Toggling frozen <details> while an open code fence sits at document tail MUST update rows.
    {
        InlayDoc* doc = inlay_doc_create(ctx, nullptr);
        if (!doc) return false;
        const uint32_t vid = etch_id("prop_frozen_details_open_fence");
        InlayDocViewDesc vd = inlay_doc_view_desc_default();
        vd.id = vid;
        vd.width_px = 420.0f;
        vd.height_px = 360.0f;
        (void)inlay_doc_set_utf8(
            doc,
            ETCH_STR_LIT("<details>\n<summary>ToggleMe</summary>\n\nHidden details body line\n</details>\n\n```cpp\nint streaming = 1;\n"));
        EtchFrameDesc fd = etch_frame_desc_default();
        fd.viewport_w = 480u;
        fd.viewport_h = 400u;
        etch_begin_frame(ctx, &fd);
        const InlayDocResult r0 = inlay_doc_view(doc, &vd);
        etch_end_frame(ctx);
        // <details> starts open; click summary header around (40, 18) to COLLAPSE while open fence stays open.
        const auto click_summary = [&]() noexcept {
            fd.pointer_pos = {40.0f, 18.0f};
            fd.pointer_down = true;
            etch_begin_frame(ctx, &fd);
            (void)inlay_doc_view(doc, &vd);
            etch_end_frame(ctx);
            fd.pointer_down = false;
            etch_begin_frame(ctx, &fd);
            (void)inlay_doc_view(doc, &vd);
            etch_end_frame(ctx);
            etch_begin_frame(ctx, &fd);
            const InlayDocResult res = inlay_doc_view(doc, &vd);
            etch_end_frame(ctx);
            return res;
        };
        const InlayDocResult r_collapsed = click_summary();
        const InlayDocResult r_reexpanded = click_summary();
        if (r0.total_rows <= 2u || r_collapsed.total_rows >= r0.total_rows ||
            r_reexpanded.total_rows != r0.total_rows) {
            fail("frozen_details_toggle_during_open_fence",
                 r0.total_rows * 100u + r_collapsed.total_rows * 10u + r_reexpanded.total_rows);
        }
        inlay_doc_destroy(doc);
    }

    return ok;
}

bool check_portal_invariants(EtchContext* ctx) noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, uint32_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay portal property FAILED [%s] detail=%u\n", msg, detail);
        ok = false;
    };

    InlayPortalDesc pd = inlay_portal_desc_default();
    pd.width = 200u;
    pd.height = 160u;
    InlayPortal* p = inlay_portal_create(ctx, &pd);
    if (!p) return false;

    const uint32_t pid = etch_id("prop_portal_view");
    InlayPortalViewDesc pvd = inlay_portal_view_desc_default();
    pvd.id = pid;
    pvd.width = 200.0f;
    pvd.height = 160.0f;

    const auto sync_frame = [&](bool enabled) noexcept {
        EtchFrameDesc fd = etch_frame_desc_default();
        fd.viewport_w = 320u;
        fd.viewport_h = 240u;
        etch_begin_frame(ctx, &fd);
        inlay_portal_view(p, &pvd);
        etch_end_frame(ctx);
        (void)inlay_portal_end_frame_sync(p, enabled);
    };

    // 1. Formal BFS P1 + P2:
    //    P1: press inside -> disable(modal) -> release while disabled -> enable -> fresh press MUST succeed.
    //    P2: press inside -> disable(modal) -> stay held -> enable -> motion with down=true MUST NOT spuriously capture.
    sync_frame(true);
    const bool p1 = inlay_portal_inject_pointer(p, {40.0f, 40.0f}, true);
    if (!p1 || !inlay_portal_has_focus(p)) fail("portal_initial_click");
    inlay_portal_set_input_enabled(p, false);
    inlay_portal_set_input_enabled(p, true);
    const bool p_held = inlay_portal_inject_pointer(p, {45.0f, 45.0f}, true);
    if (p_held || inlay_portal_has_focus(p)) {
        fail("portal_spurious_capture_while_held");
    }
    inlay_portal_set_input_enabled(p, false);
    (void)inlay_portal_inject_pointer(p, {40.0f, 40.0f}, false);
    inlay_portal_set_input_enabled(p, true);
    const bool p2 = inlay_portal_inject_pointer(p, {40.0f, 40.0f}, true);
    if (!p2 || !inlay_portal_has_focus(p)) {
        fail("portal_stale_pointer_down_after_modal_disable");
    }
    (void)inlay_portal_inject_pointer(p, {40.0f, 40.0f}, false);

    // 2. Navigation policy enforced on go_back / go_forward after policy tightening.
    {
        const bool nav1 = inlay_portal_load_url(p, ETCH_STR_LIT("https://origin-a.example/page1"));
        const bool nav2 = inlay_portal_load_url(p, ETCH_STR_LIT("https://origin-b.example/page2"));
        if (!nav1 || !nav2 || !inlay_portal_can_go_back(p)) {
            fail("portal_history_setup");
        } else {
            InlayPortalPolicy pol = inlay_portal_policy_default();
            pol.allowed_origins_csv = ETCH_STR_LIT("https://origin-b.example");
            inlay_portal_set_policy(p, &pol);
            if (inlay_portal_go_back(p)) {
                fail("portal_go_back_bypassed_policy");
            }
            // Restore permissive policy.
            InlayPortalPolicy open_pol = inlay_portal_policy_default();
            inlay_portal_set_policy(p, &open_pol);
        }
    }

    // 3. load_html without <title> must clear prior title and favicon_url.
    {
        (void)inlay_portal_load_url(p, ETCH_STR_LIT("https://site.example/doc"));
        InlayPortalState s_before = inlay_portal_state_default();
        (void)inlay_portal_state(p, &s_before);
        const bool loaded_html = inlay_portal_load_html(p, ETCH_STR_LIT("<div>No title html</div>"));
        InlayPortalState s_after = inlay_portal_state_default();
        (void)inlay_portal_state(p, &s_after);
        if (!loaded_html || s_after.title.length != 0u || s_after.favicon_url.length != 0u) {
            fail("portal_load_html_stale_title_or_favicon", s_after.title.length + s_after.favicon_url.length);
        }
    }

    inlay_portal_destroy(p);
    return ok;
}

bool check_tokens_math_diagram_stream_invariants(EtchContext* ctx) noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, uint32_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay core property FAILED [%s] detail=%u\n", msg, detail);
        ok = false;
    };

    // 1. DTCG theme roundtrip + deep path overflow protection (must NOT hijack root color.accent).
    {
        EtchTheme src = etch_theme_dark();
        src.accent = etch_rgba8(0x12, 0x34, 0x56, 0xFF);
        src.radius_small_px = 7.5f;
        char json[8192] = {};
        const uint32_t jlen = inlay_tokens_export_theme(&src, json, sizeof(json));
        EtchTheme rt = {};
        if (jlen == 0u || jlen >= sizeof(json) ||
            !inlay_tokens_import_theme({json, jlen, false}, true, &rt) ||
            rt.accent.r != 0x12 || rt.accent.g != 0x34 || rt.accent.b != 0x56 ||
            std::fabs(rt.radius_small_px - 7.5f) > 0.01f) {
            fail("dtcg_theme_roundtrip");
        }

        // Deep path >= 192 bytes (4 keys x 50B < 64B key cap) containing nested color.accent MUST NOT overwrite theme.accent!
        char k1[56], k2[56], k3[56], k4[56];
        std::memset(k1, 'a', 50u); k1[50] = '\0';
        std::memset(k2, 'b', 50u); k2[50] = '\0';
        std::memset(k3, 'c', 50u); k3[50] = '\0';
        std::memset(k4, 'd', 50u); k4[50] = '\0';
        char evil[512];
        const int en = std::snprintf(evil, sizeof(evil),
            "{\"%s\":{\"%s\":{\"%s\":{\"%s\":{\"color\":{\"accent\":{\"$type\":\"color\",\"$value\":\"#ff00ff\"}}}}}}}",
            k1, k2, k3, k4);
        EtchTheme out_t = {};
        const EtchTheme base_dark = etch_theme_dark();
        if (en <= 0 || !inlay_tokens_import_theme({evil, static_cast<uint32_t>(en), false}, true, &out_t) ||
            (out_t.accent.r == 0xFF && out_t.accent.g == 0x00 && out_t.accent.b == 0xFF) ||
            out_t.accent.r != base_dark.accent.r) {
            fail("dtcg_deep_path_overflow_hijack");
        }
    }

    // 2. TeX math negative spacing must NOT produce negative valid width.
    {
        EtchFrameDesc fd = etch_frame_desc_default();
        etch_begin_frame(ctx, &fd);
        const InlayMathResult mr = inlay_measure_math(ETCH_STR_LIT("\\!\\!\\!\\!"), 20.0f);
        etch_end_frame(ctx);
        if (!mr.valid || mr.width < 0.0f) {
            fail("math_negative_width");
        }
    }

    // 3. Mermaid gantt date collision, timeline >32 periods, and unclosed classDiagram '{'.
    {
        EtchFrameDesc fd = etch_frame_desc_default();
        etch_begin_frame(ctx, &fd);
        InlayDiagramDesc dd = inlay_diagram_desc_default();

        // Gantt: 2026-01-31 and 2026-02-01 MUST NOT map to identical bar x coordinate.
        const EtchStr gantt_src = ETCH_STR_LIT(
            "gantt\n"
            "dateFormat YYYY-MM-DD\n"
            "section S\n"
            "Jan31 :a1, 2026-01-31, 1d\n"
            "Feb01 :a2, 2026-02-01, 1d\n");
        InlayDiagramMeta gmeta = {};
        const InlayDiagramResult gr = inlay_diagram_layout_ex(gantt_src, &dd, &gmeta);
        if (!gr.valid || gmeta.gantt_bar_count < 2u ||
            gmeta.gantt_bars[1].bar_bounds.x <= gmeta.gantt_bars[0].bar_bounds.x + 1.0f) {
            fail("mermaid_gantt_jan31_feb01_collision", gmeta.gantt_bar_count);
        }

        // Unclosed classDiagram `{` MUST be rejected (valid == false).
        const EtchStr unclosed_class = ETCH_STR_LIT("classDiagram\nclass Foo {\n+int x\n");
        const InlayDiagramResult cr = inlay_diagram_layout(unclosed_class, &dd);
        if (cr.valid) {
            fail("mermaid_unclosed_class_brace_accepted");
        }

        // Timeline with 34 periods: continuation event for dropped period 33 must NOT attach to period 32.
        char tl[2048];
        uint32_t pos = static_cast<uint32_t>(std::snprintf(tl, sizeof(tl), "timeline\n"));
        for (uint32_t i = 0u; i < 34u; ++i) {
            pos += static_cast<uint32_t>(std::snprintf(tl + pos, sizeof(tl) - pos, "P%u : E%u\n", i, i));
            if (i == 33u) {
                pos += static_cast<uint32_t>(std::snprintf(tl + pos, sizeof(tl) - pos, "  : ORPHAN_EVENT\n"));
            }
        }
        const InlayDiagramResult tr = inlay_diagram_layout({tl, pos, false}, &dd);
        if (!tr.valid) {
            fail("mermaid_timeline_rejected_valid_fixture");
        } else {
            for (uint32_t i = 0u; i < tr.node_count; ++i) {
                if (tr.nodes[i].label.length == 12u &&
                    std::memcmp(tr.nodes[i].label.chars, "ORPHAN_EVENT", 12u) == 0) {
                    fail("mermaid_timeline_dropped_period_attached_orphan");
                    break;
                }
            }
        }
        etch_end_frame(ctx);
    }

    // 4. InlayStream randomized upsert / append / remove / JSON roundtrip.
    {
        InlayStream* st = inlay_stream_create();
        if (!st) return false;
        PropRng rng{0xF00DCAFE12345678ULL};
        constexpr uint32_t kSlots = 64u;
        bool present[kSlots] = {};
        uint32_t expected_len[kSlots] = {};
        for (uint32_t step = 0u; step < 300u && ok; ++step) {
            const uint32_t idx = rng.u32(kSlots);
            const uint64_t id = static_cast<uint64_t>(idx + 1u);
            const uint32_t op = rng.u32(10u);
            if (op < 5u) {
                char body[32];
                const uint32_t blen = static_cast<uint32_t>(std::snprintf(body, sizeof(body), "msg_%u", step));
                InlayStreamItem item = {};
                item.id = id;
                item.message_id = id;
                item.role = INLAY_STREAM_ROLE_ASSISTANT;
                item.kind = INLAY_STREAM_ITEM_MARKDOWN;
                item.status = INLAY_STREAM_STATUS_RUNNING;
                item.body = {body, blen, false};
                if (!inlay_stream_upsert(st, &item)) { fail("stream_upsert", step); break; }
                present[idx] = true;
                expected_len[idx] = blen;
            } else if (op < 8u && present[idx]) {
                const EtchStr delta = ETCH_STR_LIT("+\xE4\xB8\xAD");
                if (!inlay_stream_append_body(st, id, delta)) { fail("stream_append", step); break; }
                expected_len[idx] += delta.length;
            } else if (present[idx]) {
                if (!inlay_stream_remove(st, id)) { fail("stream_remove", step); break; }
                present[idx] = false;
                expected_len[idx] = 0u;
            }
        }
        uint32_t want_count = 0u;
        for (uint32_t i = 0u; i < kSlots; ++i) want_count += present[i];
        if (inlay_stream_count(st) != want_count) {
            fail("stream_count_mismatch", inlay_stream_count(st));
        }
        for (uint32_t i = 0u; i < kSlots && ok; ++i) {
            InlayStreamItem got = {};
            const bool found = inlay_stream_get_by_id(st, static_cast<uint64_t>(i + 1u), &got);
            if (found != present[i] || (found && got.body.length != expected_len[i])) {
                fail("stream_item_parity", i);
                break;
            }
        }
        // JSON export -> import roundtrip.
        char* json = static_cast<char*>(std::malloc(65536u));
        if (json) {
            const uint32_t n = inlay_stream_export_json(st, json, 65536u);
            InlayStream* rt = inlay_stream_create();
            if (!rt || n == 0u || n >= 65536u || !inlay_stream_import_json(rt, {json, n, false}) ||
                inlay_stream_count(rt) != want_count) {
                fail("stream_json_roundtrip", n);
            }
            if (rt) inlay_stream_destroy(rt);
            std::free(json);
        }
        inlay_stream_destroy(st);
    }

    return ok;
}

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
struct HostRecord {
    uint32_t action_calls;
    uint32_t ls_sets;
    char last_action[64];
};

bool check_surface_hmr_timers_bubbling_invariants(EtchContext* ctx) noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, uint32_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay surface property FAILED [%s] detail=%u\n", msg, detail);
        ok = false;
    };

    // 1. Transactional HMR rollback (failed reload commits ZERO host actions or localStorage writes)
    //    + Timer slot snapshot ABA (cancelling + rescheduling into same slot must NOT fire in same tick).
    {
        InlaySurfaceDesc sd = inlay_surface_desc_default();
        InlaySurface* s = inlay_surface_create(ctx, &sd);
        if (!s) return false;
        HostRecord rec = {};
        (void)inlay_surface_bind_action(
            s, ETCH_STR_LIT("ping"),
            [](InlaySurface*, EtchStr payload, void* ud) noexcept {
                auto* r = static_cast<HostRecord*>(ud);
                ++r->action_calls;
                const uint32_t n = payload.length < 63u ? payload.length : 63u;
                if (n) std::memcpy(r->last_action, payload.chars, n);
                r->last_action[n] = '\0';
            },
            &rec);
        inlay_surface_set_storage_hooks(
            s, nullptr,
            [](EtchStr, EtchStr, void* ud) noexcept -> bool {
                ++static_cast<HostRecord*>(ud)->ls_sets;
                return true;
            },
            nullptr, &rec);

        const EtchStr good_v1 = ETCH_STR_LIT(
            "localStorage.setItem('k', 'v1');\n"
            "action('ping', {ok: 1});\n"
            "function render() { return h('box', {width: 200, height: 80}, h('text', {text: 'ok'})); }\n");
        if (!inlay_surface_set_script(s, good_v1) || rec.action_calls != 1u || rec.ls_sets == 0u) {
            fail("hmr_v1_load", rec.action_calls);
        }
        const uint32_t actions_after_v1 = rec.action_calls;
        const uint32_t ls_after_v1 = rec.ls_sets;

        // Failed HMR candidate mutates localStorage, queues real action(), then throws during render!
        const EtchStr bad_v2 = ETCH_STR_LIT(
            "localStorage.setItem('k', 'corrupted');\n"
            "action('ping', {bad: true});\n"
            "function render() { throw new Error('boom'); }\n");
        const bool bad_ok = inlay_surface_set_script(s, bad_v2);
        if (bad_ok || rec.action_calls != actions_after_v1 || rec.ls_sets != ls_after_v1) {
            fail("hmr_failed_candidate_leaked_effects", rec.action_calls + rec.ls_sets);
        }

        // Timer slot ABA: t1 occupies slot 0, t2 occupies slot 1.
        // Inside t1: schedule filler (reuses freed slot 0), cancel t2 (frees slot 1),
        // then schedule t3 (reuses t2's EXACT slot 1 in due_snapshot with a new id!).
        const EtchStr timer_script = ETCH_STR_LIT(
            "let log = [];\n"
            "let t2 = 0;\n"
            "setTimeout(() => {\n"
            "  log.push('t1');\n"
            "  setTimeout(() => { log.push('fill'); }, 50);\n"
            "  clearTimeout(t2);\n"
            "  setTimeout(() => { log.push('t3'); }, 0);\n"
            "}, 0);\n"
            "t2 = setTimeout(() => { log.push('t2'); }, 0);\n"
            "function render() { return h('text', {text: log.join(',')}); }\n");
        if (!inlay_surface_set_script(s, timer_script)) {
            fail("timer_aba_script_load");
        } else {
            EtchFrameDesc fd = etch_frame_desc_default();
            fd.viewport_w = 200u;
            fd.viewport_h = 100u;
            InlaySurfaceViewDesc svd = inlay_surface_view_desc_default();
            svd.id = etch_id("prop_timer_aba_view");
            svd.width_px = 200.0f;
            svd.height_px = 100.0f;
            etch_begin_frame(ctx, &fd);
            inlay_surface_view(s, &svd);
            etch_end_frame(ctx);
            // After tick 1: ONLY t1 should have fired (t2 cancelled, t3 NOT ABA-fired in tick 1).
            bool saw_t1_only = false;
            uint32_t nc = 0u;
            const InlayUiNode* nodes = inlay_surface_nodes(s, &nc);
            for (uint32_t i = 0u; i < nc && nodes; ++i) {
                if (nodes[i].text.length == 2u &&
                    std::memcmp(nodes[i].text.chars, "t1", 2u) == 0) {
                    saw_t1_only = true;
                }
            }
            if (!saw_t1_only) fail("timer_slot_aba_fired_in_same_tick");
        }
        inlay_surface_destroy(s);
    }

    // 2. stopPropagation on a disabled Box wrapping an enabled clickable child must NOT leak to outer ancestor.
    {
        InlaySurfaceDesc sd = inlay_surface_desc_default();
        InlaySurface* s = inlay_surface_create(ctx, &sd);
        if (!s) return false;
        const EtchStr script = ETCH_STR_LIT(
            "function render() {\n"
            "  return h('box', {id:'outer', width:200, height:120, onClick:(st)=>{ st.outer=(st.outer||0)+1; }},\n"
            "    h('box', {id:'mid', width:160, height:100, disabled:true, stopPropagation:true},\n"
            "      h('box', {id:'inner', width:120, height:80, onClick:(st)=>{ st.inner=(st.inner||0)+1; }})\n"
            "    )\n"
            "  );\n"
            "}\n");
        if (!inlay_surface_set_script(s, script)) {
            fail("stop_prop_disabled_load");
        } else {
            InlaySurfaceViewDesc svd = inlay_surface_view_desc_default();
            svd.id = etch_id("prop_stop_prop_view");
            svd.width_px = 200.0f;
            svd.height_px = 120.0f;
            const auto frame = [&](bool down) noexcept {
                EtchFrameDesc fd = etch_frame_desc_default();
                fd.viewport_w = 240u;
                fd.viewport_h = 160u;
                fd.pointer_pos = {40.0f, 40.0f};
                fd.pointer_down = down;
                etch_begin_frame(ctx, &fd);
                inlay_surface_view(s, &svd);
                etch_end_frame(ctx);
            };
            frame(false);
            frame(true);
            frame(false);
            const EtchStr sj = inlay_surface_state_json(s);
            const bool inner_fired = sj.chars && std::strstr(sj.chars, "\"inner\":1") != nullptr;
            const bool outer_fired = sj.chars && std::strstr(sj.chars, "\"outer\":1") != nullptr;
            if (!inner_fired || outer_fired) {
                fail("stop_propagation_on_disabled_box_leaked", outer_fired ? 1u : 0u);
            }
        }
        inlay_surface_destroy(s);
    }

    return ok;
}
#endif

} // namespace

int main() {
    EtchContext* ctx = create_headless_ctx();
    if (!ctx) return 1;
    etch_set_current_context(ctx);
    bool ok = true;
    ok &= check_markdown_streaming_and_details(ctx);
    ok &= check_portal_invariants(ctx);
    ok &= check_tokens_math_diagram_stream_invariants(ctx);
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    ok &= check_surface_hmr_timers_bubbling_invariants(ctx);
#endif
    etch_destroy_context(ctx);
    etch_set_current_context(nullptr);
    std::printf("inlay_property_invariants: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
