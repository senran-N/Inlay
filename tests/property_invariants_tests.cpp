#include <inlay/inlay.h>
#include "../src/inlay_internal.h"
#include "../platforms/shared/mobile_http_framing.h"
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
//   - TeX math non-negative width & Mermaid gantt/timeline/classDiagram invariants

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

bool check_math_and_diagram_invariants(EtchContext* ctx) noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, uint32_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay core property FAILED [%s] detail=%u\n", msg, detail);
        ok = false;
    };

    // 1. TeX math negative spacing must NOT produce negative valid width.
    {
        EtchFrameDesc fd = etch_frame_desc_default();
        etch_begin_frame(ctx, &fd);
        const InlayMathResult mr = inlay_measure_math(ETCH_STR_LIT("\\!\\!\\!\\!"), 20.0f);
        etch_end_frame(ctx);
        if (!mr.valid || mr.width < 0.0f) {
            fail("math_negative_width");
        }
    }

    // 2. Mermaid gantt date collision, timeline >32 periods, and unclosed classDiagram '{'.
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

        const EtchStr workdays = ETCH_STR_LIT(
            "gantt\nexcludes weekends\n"
            "Proof :a, 2026-12-11, 3d\n"
            "Wednesday :2026-12-16, 1d\n"
            "Print :after a, 1d\n");
        if (!inlay_diagram_layout_ex(workdays, &dd, &gmeta).valid || gmeta.gantt_bar_count != 3u ||
            std::fabs(gmeta.gantt_bars[1].bar_bounds.x - gmeta.gantt_bars[2].bar_bounds.x) > 0.01f) {
            fail("mermaid_gantt_friday_three_workdays_end_wednesday");
        }

        // Unclosed classDiagram `{` MUST be rejected (valid == false).
        const EtchStr unclosed_class = ETCH_STR_LIT("classDiagram\nclass Foo {\n+int x\n");
        const InlayDiagramResult cr = inlay_diagram_layout(unclosed_class, &dd);
        if (cr.valid) {
            fail("mermaid_unclosed_class_brace_accepted");
        }

        // Timeline with 34 periods must retain all 34 periods (elastic cap), and past the 256-period
        // safety ceiling a continuation event for a dropped period must NOT attach to period 255.
        {
            char tl[2048];
            uint32_t pos = static_cast<uint32_t>(std::snprintf(tl, sizeof(tl), "timeline\n"));
            for (uint32_t i = 0u; i < 34u; ++i) {
                pos += static_cast<uint32_t>(std::snprintf(tl + pos, sizeof(tl) - pos, "P%u : E%u\n", i, i));
                if (i == 33u) {
                    pos += static_cast<uint32_t>(std::snprintf(tl + pos, sizeof(tl) - pos, "  : TAIL_EVENT\n"));
                }
            }
            const InlayDiagramResult tr = inlay_diagram_layout({tl, pos, false}, &dd);
            bool saw_tail_on_33 = false;
            if (!tr.valid) {
                fail("mermaid_timeline_rejected_valid_fixture");
            } else {
                for (uint32_t i = 0u; i < tr.node_count; ++i) {
                    if (tr.nodes[i].label.length == 10u &&
                        std::memcmp(tr.nodes[i].label.chars, "TAIL_EVENT", 10u) == 0 &&
                        tr.nodes[i].rank == 33u) {
                        saw_tail_on_33 = true;
                        break;
                    }
                }
                if (!saw_tail_on_33) {
                    fail("mermaid_timeline_elastic_34_periods_truncated");
                }
            }
        }
        {
            constexpr size_t kBigCap = 8192u;
            auto* tl = static_cast<char*>(SDL_malloc(kBigCap));
            if (tl) {
                uint32_t pos = static_cast<uint32_t>(std::snprintf(tl, kBigCap, "timeline\n"));
                for (uint32_t i = 0u; i < 258u && pos + 64u < kBigCap; ++i) {
                    pos += static_cast<uint32_t>(std::snprintf(tl + pos, kBigCap - pos, "P%u : E%u\n", i, i));
                    if (i == 257u) {
                        pos += static_cast<uint32_t>(std::snprintf(tl + pos, kBigCap - pos, "  : ORPHAN_EVENT\n"));
                    }
                }
                const InlayDiagramResult tr = inlay_diagram_layout({tl, pos, false}, &dd);
                if (!tr.valid) {
                    fail("mermaid_timeline_rejected_large_fixture");
                } else {
                    for (uint32_t i = 0u; i < tr.node_count; ++i) {
                        if (tr.nodes[i].label.length == 12u &&
                            std::memcmp(tr.nodes[i].label.chars, "ORPHAN_EVENT", 12u) == 0) {
                            fail("mermaid_timeline_dropped_period_attached_orphan");
                            break;
                        }
                    }
                }
                SDL_free(tl);
            }
        }
        etch_end_frame(ctx);
    }

    return ok;
}

bool check_model_move_replay_invariants() noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, int64_t detail = 0) noexcept {
        std::fprintf(stderr, "inlay model property FAILED [%s] detail=%lld\n", msg, static_cast<long long>(detail));
        ok = false;
    };
    auto dummy_read = [](uint32_t, InlayModelRow*, void*) noexcept -> bool { return true; };
    InlayModel* m = inlay_model_create(dummy_read, nullptr);
    if (!m) return false;

    // Exact post-removal two-row move case: 6 rows -> REMOVE(0,2) -> REMOVE(2,2) leaves 2 rows -> MOVE(0, 3, 2).
    // Destination 3 MUST clamp to 2 - 2 = 0 (matching Python formal verifier), NOT replay verbatim as 3!
    inlay_model_set_count(m, 6u);
    const uint64_t rev_base = inlay_model_revision(m);
    inlay_model_notify_remove(m, 0u, 2u); // 4 rows remain
    inlay_model_notify_remove(m, 2u, 2u); // 2 rows remain
    const uint64_t rev_after_removes = inlay_model_revision(m);
    inlay_model_notify_move(m, 0u, 3u, 2u); // clamped dst = 0

    InlayModelChange last = {};
    if (!inlay_model_last_change(m, &last) || last.kind != INLAY_MODEL_CHANGE_MOVE ||
        last.first_row != 0u || last.count != 2u || last.dst_row != 0u) {
        fail("post_removal_move_dst_not_clamped_to_0", static_cast<int64_t>(last.dst_row));
    }
    int64_t move_only_delta = 99;
    const bool move_only_changed = inlay_ui_model_replay_scroll_delta(m, rev_after_removes, 0u, &move_only_delta);
    if (move_only_changed || move_only_delta != 0) {
        fail("post_removal_move_replay_nonzero", move_only_delta);
    }
    int64_t full_delta = 99;
    const bool full_changed = inlay_ui_model_replay_scroll_delta(m, rev_base, 3u, &full_delta);
    if (!full_changed || full_delta != -2) {
        fail("post_removal_full_replay_mismatch", full_delta);
    }

    // Second clamping check: 6 rows -> REMOVE(0,2) leaves 4 rows -> MOVE(0, 3, 2) clamps dst to 4 - 2 = 2 (NOT 3).
    inlay_model_set_count(m, 6u);
    inlay_model_notify_remove(m, 0u, 2u);
    const uint64_t rev_four = inlay_model_revision(m);
    inlay_model_notify_move(m, 0u, 3u, 2u);
    int64_t clamp2_delta = 99;
    const bool clamp2_changed = inlay_ui_model_replay_scroll_delta(m, rev_four, 0u, &clamp2_delta);
    if (!clamp2_changed || clamp2_delta != 2) {
        fail("four_row_move_clamp_to_2_mismatch", clamp2_delta);
    }

    // Out-of-range source range (from_index + count > model->count) MUST be ignored without bumping revision.
    const uint64_t rev_before_bad = inlay_model_revision(m);
    inlay_model_notify_move(m, 3u, 0u, 2u); // 3 + 2 > 4 -> invalid
    if (inlay_model_revision(m) != rev_before_bad) {
        fail("oob_source_move_mutated_revision", static_cast<int64_t>(inlay_model_revision(m) - rev_before_bad));
    }

    inlay_model_destroy(m);
    return ok;
}

#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
bool check_signal_graph_oracle(EtchContext* ctx) {
    InlaySurface* s = inlay_surface_create(ctx,nullptr);
    if (!s) return false;
    const char source[] = R"JS(
        const choice=createSignal(false), a=createSignal(0), b=createSignal(0);
        const x=createMemo(()=>choice.get()?a.get():b.get());
        const l=createMemo(()=>x.get()*2), r=createMemo(()=>x.get()+1);
        let renders=0, updates=0;
        function render(){ ++renders;return h('text',{bindText:choice.map(()=>{++updates;return String(l.get()+r.get())})}); }
        function onEvent(n,p){
            if(n==='count'){
                if(renders!==1 || updates!==p)throw Error('unexpected render or notification count');
                return batchSignals(()=>{});
            }
            return batchSignals(()=>{a.set(p[0]);b.set(p[1]);choice.set(p[2]);a.set(p[0]);});
        }
    )JS";
    bool ok=inlay_surface_set_script(s,{source,sizeof(source)-1u,true});
    uint32_t rng=127u, notifications=1;
    bool previous_choice=false;
    unsigned prior_a=0, prior_b=0;
    for(unsigned i=0;ok && i<256;++i){
        rng=rng*1664525u+1013904223u;
        const unsigned a=(rng>>8)&7u, b=(rng>>19)&7u;
        const bool choose=(rng>>31)!=0;
        if (choose!=previous_choice || (previous_choice ? a!=prior_a : b!=prior_b)) ++notifications;
        char payload[40],expected[16];
        const int n=std::snprintf(payload,sizeof(payload),"[%u,%u,%s]",a,b,choose?"true":"false");
        const int len=std::snprintf(expected,sizeof(expected),"%u",3*(choose?a:b)+1);
        ok=inlay_surface_dispatch(s,ETCH_STR_LIT("update"),{payload,uint32_t(n),false});
        uint32_t count=0;const auto* nodes=inlay_surface_nodes(s,&count);
        ok=ok && count==1u && nodes[0].text.length==uint32_t(len) &&
            std::memcmp(nodes[0].text.chars,expected,len)==0;
        previous_choice=choose;prior_a=a;prior_b=b;
    }
    char expected[16];
    const int len=std::snprintf(expected,sizeof(expected),"%u",notifications);
    ok=ok && inlay_surface_dispatch(s,ETCH_STR_LIT("count"),{expected,uint32_t(len),false});
    if(!ok)std::fprintf(stderr,"signal diamond/dynamic dependency update failed\n");
    inlay_surface_destroy(s);
    return ok;
}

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

bool check_mobile_http_framing_invariants() noexcept {
    bool ok = true;
    const auto fail = [&](const char* msg, size_t detail = 0u) noexcept {
        std::fprintf(stderr, "inlay mobile_http property FAILED [%s] detail=%zu\n", msg, detail);
        ok = false;
    };
    using namespace inlay_mobile_http;
    constexpr size_t kMaxBytes = 1024u * 1024u;

    // 1. Folded (obs-fold) continuation lines & malformed colon-less header lines MUST be rejected.
    const char* bad_headers[] = {
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n , gzip\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\tgzip\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n X-Folded: true\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nMALFORMED_NO_COLON\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding : chunked\r\n",
        "HTTP/1.1 200 OK\r\n: empty-name\r\n",
        "HTTP/1.1 200 OK\r\nX-A: 1\nTransfer-Encoding: gzip\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked, chunked\r\n",
    };
    for (size_t i = 0u; i < sizeof(bad_headers) / sizeof(bad_headers[0]); ++i) {
        MobileHttpHeaderInfo info = {};
        if (parse_mobile_http_headers(bad_headers[i], std::strlen(bad_headers[i]), kMaxBytes, &info)) {
            fail("accepted_malformed_or_folded_header", i);
        }
    }

    // Valid framing headers accepted.
    {
        const char* ok_chunked = "HTTP/1.1 200 OK\r\nX-Dev: 1\r\nTransfer-Encoding: CHUNKED\r\n";
        MobileHttpHeaderInfo info = {};
        if (!parse_mobile_http_headers(ok_chunked, std::strlen(ok_chunked), kMaxBytes, &info) ||
            !info.is_chunked || !info.has_transfer_encoding || info.has_content_length) {
            fail("rejected_valid_chunked_headers");
        }
        const char* ok_cl = "HTTP/1.0 200 OK\r\nContent-Length: 42\r\n";
        if (!parse_mobile_http_headers(ok_cl, std::strlen(ok_cl), kMaxBytes, &info) ||
            info.is_chunked || !info.has_content_length || info.content_length != 42u) {
            fail("rejected_valid_content_length_headers");
        }
        // Small max_body_bytes boundary: digit > max_body_bytes must reject without underflow.
        if (parse_mobile_http_headers(ok_cl, std::strlen(ok_cl), 3u, &info)) {
            fail("accepted_content_length_exceeding_small_cap");
        }
    }

    // 2. Incremental O(N) chunked framing scanner across 12,000 tiny chunks + split CRLFs + trailers.
    {
        constexpr size_t kChunkCount = 12000u;
        const char* trailer = "0;ext=1\r\nX-Check: ok\r\n\r\n";
        const size_t trailer_len = std::strlen(trailer);
        const size_t wire_len = kChunkCount * 6u + trailer_len;
        auto* wire = static_cast<char*>(std::malloc(wire_len));
        if (!wire) return false;
        for (size_t i = 0u; i < kChunkCount; ++i) {
            std::memcpy(wire + i * 6u, "1\r\na\r\n", 6u);
        }
        std::memcpy(wire + kChunkCount * 6u, trailer, trailer_len);

        ChunkedScanState st = {};
        size_t prev_pos = 0u;
        ChunkedScanStatus last_status = ChunkedScanStatus::Incomplete;
        for (size_t fed = 1u; fed <= wire_len; fed = (fed + 3u < wire_len || fed == wire_len) ? (fed + 3u) : wire_len) {
            last_status = advance_chunked_scan(st, wire, fed, kMaxBytes);
            if (st.pos < prev_pos) {
                fail("chunked_state_pos_regressed", fed);
                break;
            }
            prev_pos = st.pos;
            if (fed < wire_len && last_status != ChunkedScanStatus::Incomplete) {
                fail("chunked_premature_status", fed);
                break;
            }
            if (fed == wire_len) break;
        }
        if (last_status != ChunkedScanStatus::Complete || st.pos != wire_len || st.decoded_total != kChunkCount) {
            fail("chunked_many_small_chunks_failed", st.decoded_total);
        }
        std::free(wire);
    }

    // 3. Byte-by-byte split CRLF + folded trailer rejection + trailing garbage rejection.
    {
        const char* good = "4;foo=bar\r\nTest\r\n0\r\nX-T: 1\r\n\r\n";
        const size_t glen = std::strlen(good);
        ChunkedScanState st = {};
        for (size_t fed = 1u; fed <= glen; ++fed) {
            const auto cs = advance_chunked_scan(st, good, fed, kMaxBytes);
            if (fed < glen && cs != ChunkedScanStatus::Incomplete) fail("byte_by_byte_early_finish", fed);
            if (fed == glen && cs != ChunkedScanStatus::Complete) fail("byte_by_byte_did_not_complete", fed);
        }

        const char* bad_folded_trailer = "1\r\nx\r\n0\r\nX-T: 1\r\n folded\r\n\r\n";
        ChunkedScanState st_ft = {};
        if (advance_chunked_scan(st_ft, bad_folded_trailer, std::strlen(bad_folded_trailer), kMaxBytes) !=
            ChunkedScanStatus::Invalid) {
            fail("accepted_folded_chunk_trailer");
        }

        const char* bad_trailing = "1\r\nx\r\n0\r\n\r\nEXTRA";
        ChunkedScanState st_tr = {};
        if (advance_chunked_scan(st_tr, bad_trailing, std::strlen(bad_trailing), kMaxBytes) !=
            ChunkedScanStatus::Invalid) {
            fail("accepted_trailing_garbage_after_chunked_end");
        }
    }

    return ok;
}

int main() {
    EtchContext* ctx = create_headless_ctx();
    if (!ctx) return 1;
    etch_set_current_context(ctx);
    bool ok = true;
    ok &= check_markdown_streaming_and_details(ctx);
    ok &= check_portal_invariants(ctx);
    ok &= check_math_and_diagram_invariants(ctx);
    ok &= check_model_move_replay_invariants();
    ok &= check_mobile_http_framing_invariants();
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
    ok &= check_surface_hmr_timers_bubbling_invariants(ctx);
    ok &= check_signal_graph_oracle(ctx);
#endif
    etch_destroy_context(ctx);
    etch_set_current_context(nullptr);
    std::printf("inlay_property_invariants: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
