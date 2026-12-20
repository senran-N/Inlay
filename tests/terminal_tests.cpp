#include <etch/etch_c.h>
#include <inlay/inlay_c.h>
#include <inlay/inlay_terminal_c.h>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int g_failures = 0;

bool check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
        return false;
    }
    return true;
}

static EtchStr make_str(const char* s) {
    return {s, s ? uint32_t(std::strlen(s)) : 0u, true};
}

static void feed_str(InlayTerminal* t, const char* s) {
    if (s) inlay_terminal_feed(t, s, std::strlen(s));
}

static bool str_eq(EtchStr a, const char* b) {
    const size_t blen = b ? std::strlen(b) : 0u;
    if (a.length != blen) return false;
    if (blen == 0u) return true;
    return std::memcmp(a.chars, b, blen) == 0;
}

static bool term_color_eq(EtchTerminalColor a, EtchTerminalColor b) {
    return a.mode == b.mode && a.value == b.value;
}

static bool cell_eq(const EtchTerminalCell& a, const EtchTerminalCell& b) {
    return a.codepoint == b.codepoint &&
           term_color_eq(a.foreground, b.foreground) &&
           term_color_eq(a.background, b.background) &&
           a.width == b.width &&
           a.bold == b.bold && a.underline == b.underline && a.inverse == b.inverse &&
           a.italic == b.italic && a.dim == b.dim && a.strikethrough == b.strikethrough &&
           a.underline_style == b.underline_style &&
           term_color_eq(a.underline_color, b.underline_color) &&
           a.hyperlink_id == b.hyperlink_id &&
           a.grapheme_len == b.grapheme_len;
}

static EtchTerminalCell cell_at(const InlayTerminalSnapshot& snap, uint32_t col, uint32_t row) {
    const uint32_t phys_row = snap.first_row + row;
    return snap.cells[size_t(phys_row) * size_t(snap.columns) + size_t(col)];
}

static void read_row_ascii(const InlayTerminalSnapshot& snap, uint32_t row, char* out, size_t cap) {
    uint32_t last = 0u;
    for (uint32_t c = 0u; c < snap.columns; ++c) {
        const EtchTerminalCell cell = cell_at(snap, c, row);
        if (cell.codepoint != 0u && cell.codepoint != uint32_t(' ') && cell.width > 0u) {
            last = c + 1u;
        }
    }
    size_t pos = 0u;
    for (uint32_t c = 0u; c < last && pos + 1u < cap; ++c) {
        const EtchTerminalCell cell = cell_at(snap, c, row);
        if (cell.width == 0u) continue;
        out[pos++] = (cell.codepoint >= 0x20u && cell.codepoint < 0x7Fu) ? char(cell.codepoint) : '?';
    }
    out[pos] = '\0';
}

static bool screen_contains(InlayTerminal* t, const char* needle) {
    InlayTerminalSnapshot snap = inlay_terminal_snapshot_default();
    if (!inlay_terminal_snapshot(t, &snap)) return false;
    char row_buf[512];
    for (uint32_t r = 0u; r < snap.rows; ++r) {
        read_row_ascii(snap, r, row_buf, sizeof(row_buf));
        if (std::strstr(row_buf, needle) != nullptr) return true;
    }
    return false;
}

static void feed_bytewise(InlayTerminal* t, const char* data, size_t len) {
    for (size_t i = 0u; i < len; ++i) {
        inlay_terminal_feed(t, data + i, 1u);
    }
}

void test_vt_sgr_and_chunk_equivalence() {
    auto desc = inlay_terminal_desc_default();
    desc.columns = 40u;
    desc.rows = 8u;
    InlayTerminal* bulk = inlay_terminal_create(&desc);
    InlayTerminal* step = inlay_terminal_create(&desc);
    check(bulk != nullptr && step != nullptr, "vt: create bulk and bytewise terminals");
    if (!bulk || !step) return;

    const char* seq =
        "\x1b[1;3;38;2;255;128;64;48;5;19;4:3;58;2;0;255;180mHi\x1b[0m"
        "\x1b[7;9mInv\x1b[0m"
        " \xE4\xB8\xAD\xE6\x96\x87 " // 中文
        "\x1b]0;Demo Title\x07"
        "\x1b]8;;https://inlay.dev/docs\x1b\\Docs\x1b]8;;\x1b\\";
    const size_t seq_len = std::strlen(seq);
    inlay_terminal_feed(bulk, seq, seq_len);
    feed_bytewise(step, seq, seq_len);

    InlayTerminalSnapshot sb = inlay_terminal_snapshot_default();
    InlayTerminalSnapshot ss = inlay_terminal_snapshot_default();
    check(inlay_terminal_snapshot(bulk, &sb) && inlay_terminal_snapshot(step, &ss), "vt: snapshots succeed");
    check(sb.columns == 40u && sb.rows == 8u, "vt: snapshot dimensions match");
    check(sb.cursor_column == ss.cursor_column && sb.cursor_row == ss.cursor_row,
          "vt: bulk vs 1-byte chunked cursor identical");

    bool identical = true;
    for (uint32_t r = 0u; r < sb.rows && identical; ++r) {
        for (uint32_t c = 0u; c < sb.columns; ++c) {
            const auto a = cell_at(sb, c, r);
            const auto b = cell_at(ss, c, r);
            if (!cell_eq(a, b)) {
                identical = false;
                break;
            }
        }
    }
    check(identical, "vt: bulk vs 1-byte chunked cell grid is bit-identical");

    // Verify SGR attributes on 'H' (col 0, row 0).
    const EtchTerminalCell h = cell_at(sb, 0u, 0u);
    check(h.codepoint == uint32_t('H') && h.width == 1u, "vt: char H at (0,0)");
    check(h.bold && h.italic && h.underline && h.underline_style == ETCH_TERMINAL_UNDERLINE_CURLY,
          "vt: SGR bold+italic+curly-underline attributes");
    check(h.foreground.mode == ETCH_TERMINAL_TRUE_COLOR &&
          h.foreground.value == ((255u << 16) | (128u << 8) | 64u),
          "vt: truecolor fg");
    check(h.background.mode == ETCH_TERMINAL_ANSI256 && h.background.value == 19u,
          "vt: 256-color index 19 bg");
    check(h.underline_color.mode == ETCH_TERMINAL_TRUE_COLOR &&
          h.underline_color.value == ((0u << 16) | (255u << 8) | 180u),
          "vt: SGR 58 underline color");

    // Verify inverse + strikethrough on 'I' at col 2.
    const EtchTerminalCell inv = cell_at(sb, 2u, 0u);
    check(inv.codepoint == uint32_t('I') && inv.inverse && inv.strikethrough,
          "vt: SGR inverse + strikethrough");

    // Verify CJK wide chars '中' (U+4E2D) and '文' (U+6587) at cols 6..9.
    const EtchTerminalCell cjk0 = cell_at(sb, 6u, 0u);
    const EtchTerminalCell cjk0_trail = cell_at(sb, 7u, 0u);
    const EtchTerminalCell cjk1 = cell_at(sb, 8u, 0u);
    const EtchTerminalCell cjk1_trail = cell_at(sb, 9u, 0u);
    check(cjk0.codepoint == 0x4E2Du && cjk0.width == 2u && cjk0_trail.width == 0u, "vt: wide char 中 + trail");
    check(cjk1.codepoint == 0x6587u && cjk1.width == 2u && cjk1_trail.width == 0u, "vt: wide char 文 + trail");

    // Verify OSC 0 title & OSC 8 hyperlink.
    check(str_eq(inlay_terminal_title(bulk), "Demo Title"), "vt: OSC 0 title parsed");
    check(str_eq(inlay_terminal_title(step), "Demo Title"), "vt: bytewise OSC 0 title parsed");
    const EtchTerminalCell link_cell = cell_at(sb, 11u, 0u);
    check(link_cell.codepoint == uint32_t('D') && link_cell.hyperlink_id != 0u, "vt: OSC 8 hyperlink id assigned");
    check(str_eq(inlay_terminal_hyperlink_uri(bulk, link_cell.hyperlink_id), "https://inlay.dev/docs"),
          "vt: OSC 8 hyperlink URI lookup");

    inlay_terminal_destroy(bulk);
    inlay_terminal_destroy(step);
}

void test_vt_chunked_graphemes() {
    auto desc = inlay_terminal_desc_default();
    InlayTerminal* t = inlay_terminal_create(&desc);
    if (!check(t != nullptr, "graphemes: create")) return;

    const char text[] = "cafe\u0301\U0001F469\u200D\U0001F4BB";
    feed_bytewise(t, text, sizeof(text) - 1u);
    auto snap = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &snap);
    const auto accent = cell_at(snap, 3u, 0u);
    const auto emoji = cell_at(snap, 4u, 0u);
    check(accent.grapheme_len == 3u && std::memcmp(accent.grapheme_utf8, text + 3, 3u) == 0,
          "graphemes: combining acute stays with e");
    check(emoji.grapheme_len == 11u && std::memcmp(emoji.grapheme_utf8, text + 6, 11u) == 0 &&
          emoji.width == 2u && cell_at(snap, 5u, 0u).width == 0u && snap.cursor_column == 6,
          "graphemes: woman technologist occupies one wide cell");
    char copy[sizeof(text)];
    check(inlay_terminal_copy_selection(t, 0, 0, 5, 0, false, copy, sizeof(copy)) == sizeof(text) - 1u &&
          std::strcmp(copy, text) == 0, "graphemes: copy preserves the input bytes");
    EtchTerminalSearchMatch match{};
    check(inlay_terminal_search_viewport(t, make_str(text + 3), true, 0u, &match, 1u) == 1u &&
          match.start_col == 3u && match.end_col == 6u, "graphemes: search returns visual columns");
    inlay_terminal_destroy(t);
}

void test_vt_cursor_scroll_region_and_alt_screen() {
    auto desc = inlay_terminal_desc_default();
    desc.columns = 20u;
    desc.rows = 6u;
    desc.scrollback_lines = 10u;
    InlayTerminal* t = inlay_terminal_create(&desc);
    check(t != nullptr, "scroll: create");
    if (!t) return;

    // Header on row 1, footer on row 6, scroll region rows 2..5.
    feed_str(t,
        "\x1b[1;1HHEADER"
        "\x1b[6;1HFOOTER"
        "\x1b[2;5r"
        "\x1b[2;1HL1\r\nL2\r\nL3\r\nL4\r\nL5\r\nL6");

    InlayTerminalSnapshot snap = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &snap);
    char r0[64], r1[64], r4[64], r5[64];
    read_row_ascii(snap, 0u, r0, sizeof(r0));
    read_row_ascii(snap, 1u, r1, sizeof(r1));
    read_row_ascii(snap, 4u, r4, sizeof(r4));
    read_row_ascii(snap, 5u, r5, sizeof(r5));
    check(std::strcmp(r0, "HEADER") == 0, "scroll: DECSTBM preserves top fixed header");
    check(std::strcmp(r1, "L3") == 0 && std::strcmp(r4, "L6") == 0, "scroll: DECSTBM scrolls rows 2..5");
    check(std::strcmp(r5, "FOOTER") == 0, "scroll: DECSTBM preserves bottom fixed footer");

    // Reset scroll region and push lines into scrollback ring (> scrollback_lines capacity).
    feed_str(t, "\x1b[r\x1b[2J\x1b[H");
    for (int i = 0; i < 20; ++i) {
        char line[32];
        const int n = std::snprintf(line, sizeof(line), "ROW-%02d%s", i, i < 19 ? "\r\n" : "");
        inlay_terminal_feed(t, line, size_t(n));
    }
    InlayTerminalScrollInfo si{};
    InlayTerminalModes modes{};
    inlay_terminal_scroll_info(t, &si);
    inlay_terminal_modes(t, &modes);
    check(si.scrollback_lines == 10u && si.viewport_offset == 0u && !modes.alt_screen,
          "scroll: scrollback ring capped at 10 rows");

    // Scroll up 5 rows and verify viewport shifts cleanly.
    inlay_terminal_scroll(t, 5);
    inlay_terminal_scroll_info(t, &si);
    check(si.viewport_offset == 5u, "scroll: viewport_offset == 5");
    inlay_terminal_snapshot(t, &snap);
    read_row_ascii(snap, 0u, r0, sizeof(r0));
    check(std::strcmp(r0, "ROW-09") == 0, "scroll: top visible row matches scrolled-back line ROW-09");
    check(!snap.cursor_visible, "scroll: cursor hidden while scrolled back");

    inlay_terminal_scroll_to_bottom(t);
    inlay_terminal_snapshot(t, &snap);
    read_row_ascii(snap, 5u, r5, sizeof(r5));
    check(std::strcmp(r5, "ROW-19") == 0, "scroll: scroll_to_bottom restores live tail ROW-19");

    // Enter alternate screen (CSI ? 1049 h), draw TUI, then leave (CSI ? 1049 l).
    feed_str(t, "\x1b[?1049h\x1b[2;3HALT-TUI");
    inlay_terminal_scroll_info(t, &si);
    inlay_terminal_modes(t, &modes);
    check(modes.alt_screen && si.scrollback_lines == 0u, "alt: in_alt_screen has no scrollback");
    inlay_terminal_snapshot(t, &snap);
    read_row_ascii(snap, 1u, r1, sizeof(r1));
    check(std::strcmp(r1, "  ALT-TUI") == 0, "alt: draws onto alt grid");

    feed_str(t, "\x1b[?1049l");
    inlay_terminal_scroll_info(t, &si);
    inlay_terminal_modes(t, &modes);
    check(!modes.alt_screen && si.scrollback_lines == 10u, "alt: exit restores main screen + scrollback");
    inlay_terminal_snapshot(t, &snap);
    read_row_ascii(snap, 5u, r5, sizeof(r5));
    check(std::strcmp(r5, "ROW-19") == 0, "alt: main grid contents intact after alt exit");

    inlay_terminal_destroy(t);
}

void test_vt_dec_graphics_wide_repair_and_edits() {
    auto desc = inlay_terminal_desc_default();
    desc.columns = 10u;
    desc.rows = 4u;
    InlayTerminal* t = inlay_terminal_create(&desc);
    check(t != nullptr, "edits: create");
    if (!t) return;

    // DEC Special Graphics box drawing + return to ASCII.
    feed_str(t, "\x1b(0lqqk\x1b(B");
    InlayTerminalSnapshot snap = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &snap);
    check(cell_at(snap, 0u, 0u).codepoint == 0x250Cu && // ┌
          cell_at(snap, 1u, 0u).codepoint == 0x2500u && // ─
          cell_at(snap, 3u, 0u).codepoint == 0x2510u,   // ┐
          "edits: DEC Special Graphics box drawing");

    // Wide char auto-wrap at last column (col 9) must wrap cleanly to next row without splitting.
    feed_str(t, "\x1b[2;10H\xE4\xB8\xAD");
    inlay_terminal_snapshot(t, &snap);
    check(cell_at(snap, 9u, 1u).codepoint == uint32_t(' '), "edits: last col stays blank before wide wrap");
    check(cell_at(snap, 0u, 2u).codepoint == 0x4E2Du &&
          cell_at(snap, 0u, 2u).width == 2u &&
          cell_at(snap, 1u, 2u).width == 0u,
          "edits: wide char wraps whole to row 2 col 0..1");

    // Overwrite right half (col 1) of wide char -> left half must be repaired to space.
    feed_str(t, "\x1b[3;2HX");
    inlay_terminal_snapshot(t, &snap);
    check(cell_at(snap, 0u, 2u).codepoint == uint32_t(' ') &&
          cell_at(snap, 0u, 2u).width == 1u &&
          cell_at(snap, 1u, 2u).codepoint == uint32_t('X') &&
          cell_at(snap, 1u, 2u).width == 1u,
          "edits: overwriting right half of wide char repairs left half");

    // ICH / DCH / REP test on row 4.
    feed_str(t, "\x1b[4;1HABC\x1b[4;2H\x1b[2@Z\x1b[1b"); // A Z Z B C
    inlay_terminal_snapshot(t, &snap);
    char r3[32];
    read_row_ascii(snap, 3u, r3, sizeof(r3));
    check(std::strcmp(r3, "AZZBC") == 0, "edits: ICH + REP produces AZZBC");

    feed_str(t, "\x1b[4;2H\x1b[2P"); // delete 2 -> ABC
    inlay_terminal_snapshot(t, &snap);
    read_row_ascii(snap, 3u, r3, sizeof(r3));
    check(std::strcmp(r3, "ABC") == 0, "edits: DCH deletes 2 chars -> ABC");

    inlay_terminal_destroy(t);
}

void test_selection_search_queries_paste_sync_resize() {
    struct Capture {
        char buf[256];
        size_t len;
    } cap{};

    auto desc = inlay_terminal_desc_default();
    desc.columns = 10u;
    desc.rows = 6u;
    desc.scrollback_lines = 20u;
    desc.write_fn = [](const char* data, size_t length, void* ud) {
        auto* c = static_cast<Capture*>(ud);
        const size_t avail = sizeof(c->buf) - 1u - c->len;
        const size_t take = length < avail ? length : avail;
        std::memcpy(c->buf + c->len, data, take);
        c->len += take;
        c->buf[c->len] = '\0';
    };
    desc.write_user_data = &cap;

    InlayTerminal* t = inlay_terminal_create(&desc);
    check(t != nullptr, "aux: create");
    if (!t) return;

    // Soft-wrapped 14-char string across 10-col viewport -> "abcdefghij" + "klmn" (soft-wrapped) + hard newline "Hello 中文!"
    feed_str(t, "abcdefghijklmn\r\nHello \xE4\xB8\xAD\xE6\x96\x87!");

    // Linear selection spanning rows 0..2 should join soft wrap without newline and keep hard newline.
    char sel[128] = {};
    const size_t sel_len = inlay_terminal_copy_selection(t, 0, 0, 10, 2, false, sel, sizeof(sel));
    check(sel_len > 0u && std::strcmp(sel, "abcdefghijklmn\nHello \xE4\xB8\xAD\xE6\x96\x87") == 0,
          "aux: linear selection preserves soft wrap + hard newline + UTF-8");

    // Rectangular block selection (inclusive cols 0..2 across rows 0..1 -> "abc\nklm"; cols 0..3 -> "abcd\nklmn").
    const size_t blk_len = inlay_terminal_copy_selection(t, 0, 0, 2, 1, true, sel, sizeof(sel));
    check(blk_len > 0u && std::strcmp(sel, "abc\nklm") == 0, "aux: block selection extracts inclusive rectangle");
    const size_t blk4_len = inlay_terminal_copy_selection(t, 0, 0, 3, 1, true, sel, sizeof(sel));
    check(blk4_len > 0u && std::strcmp(sel, "abcd\nklmn") == 0, "aux: block selection 4-col rectangle");

    // Search viewport (case-insensitive & CJK).
    EtchTerminalSearchMatch matches[8] = {};
    const uint32_t m_ci = inlay_terminal_search_viewport(t, make_str("hello"), false, 0u, matches, 8u);
    check(m_ci == 1u && matches[0].row == 2u && matches[0].start_col == 0u && matches[0].end_col == 5u &&
          matches[0].active,
          "aux: case-insensitive search locates Hello at row 2 col 0..5");
    const uint32_t m_cjk = inlay_terminal_search_viewport(t, make_str("\xE4\xB8\xAD\xE6\x96\x87"), true, 0u, matches, 8u);
    check(m_cjk == 1u && matches[0].row == 2u && matches[0].start_col == 6u && matches[0].end_col == 10u,
          "aux: search maps wide CJK chars to visual col span 6..10");

    // OSC 7 percent-decoded CWD (Windows strips leading '/' before drive letter).
    feed_str(t, "\x1b]7;file://localhost/D:/My%20Project/Etch\x07");
#ifdef _WIN32
    check(str_eq(inlay_terminal_cwd(t), "D:/My Project/Etch"), "aux: OSC 7 percent-decoded Windows CWD");
#else
    check(str_eq(inlay_terminal_cwd(t), "/D:/My Project/Etch"), "aux: OSC 7 percent-decoded POSIX CWD");
#endif

    // DSR cursor report (CSI 6 n) routed through write_fn.
    feed_str(t, "\x1b[3;4H\x1b[6n");
    check(std::strcmp(cap.buf, "\x1b[3;4R") == 0, "aux: CSI 6 n replies with ESC[3;4R");

    // Bracketed paste mode (CSI ? 2004 h) wraps text & strips embedded ESC[201~ injection!
    cap.len = 0u;
    cap.buf[0] = '\0';
    feed_str(t, "\x1b[?2004h");
    InlayTerminalModes modes{};
    inlay_terminal_modes(t, &modes);
    check(modes.bracketed_paste, "aux: bracketed paste mode set");
    const char* pasted = "safe\x1b[201~evil";
    inlay_terminal_paste(t, pasted, std::strlen(pasted));
    check(std::strcmp(cap.buf, "\x1b[200~safeevil\x1b[201~") == 0,
          "aux: bracketed paste sanitizes injected ESC[201~");

    // DEC 2026 synchronized output freezes snapshot until CSI ? 2026 l.
    InlayTerminalSnapshot s_before = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &s_before);
    const uint32_t cp_before = cell_at(s_before, 0u, 0u).codepoint;
    feed_str(t, "\x1b[?2026h\x1b[1;1H!");
    InlayTerminalSnapshot s_frozen = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &s_frozen);
    check(cell_at(s_frozen, 0u, 0u).codepoint == cp_before, "aux: DEC 2026 freezes snapshot mid-frame");
    feed_str(t, "\x1b[?2026l");
    InlayTerminalSnapshot s_after = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &s_after);
    check(cell_at(s_after, 0u, 0u).codepoint == uint32_t('!'), "aux: DEC 2026 release exposes new frame");

    feed_str(t, "\x1b[?2026h\r?");
    inlay_terminal_modes(t, &modes);
    check(modes.synchronized_output, "aux: DEC 2026 reports active before timeout");
    SDL_Delay(300u); // Let the DEC 2026 watchdog expire without an explicit release.
    inlay_terminal_modes(t, &modes);
    check(!modes.synchronized_output, "aux: DEC 2026 reports inactive after timeout");
    inlay_terminal_snapshot(t, &s_after);
    check(cell_at(s_after, 0u, 0u).codepoint == uint32_t('?'), "aux: timeout exposes the live frame");
    feed_str(t, "\x1b[?2026h\r#");
    inlay_terminal_snapshot(t, &s_frozen);
    check(cell_at(s_frozen, 0u, 0u).codepoint == uint32_t('?'), "aux: re-enable freezes the latest frame");
    feed_str(t, "\x1b[?2026l");
    inlay_terminal_snapshot(t, &s_after);
    check(cell_at(s_after, 0u, 0u).codepoint == uint32_t('#'), "aux: release exposes the next frame");

    // Reversible resize: fill 6 rows -> shrink to 3 -> grow back to 6; content & cursor preserved!
    inlay_terminal_reset(t);
    feed_str(t, "L0\r\nL1\r\nL2\r\nL3\r\nL4\r\nL5");
    inlay_terminal_resize(t, 10u, 3u);
    InlayTerminalSnapshot s_shrunk = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &s_shrunk);
    char r2[32];
    read_row_ascii(s_shrunk, 2u, r2, sizeof(r2));
    check(std::strcmp(r2, "L5") == 0 && s_shrunk.cursor_row == 2u, "resize: shrink keeps cursor line L5 visible");
    inlay_terminal_resize(t, 10u, 6u);
    InlayTerminalSnapshot s_grown = inlay_terminal_snapshot_default();
    inlay_terminal_snapshot(t, &s_grown);
    char r0[32], r5[32];
    read_row_ascii(s_grown, 0u, r0, sizeof(r0));
    read_row_ascii(s_grown, 5u, r5, sizeof(r5));
    check(std::strcmp(r0, "L0") == 0 && std::strcmp(r5, "L5") == 0 && s_grown.cursor_row == 5u,
          "resize: grow pulls scrollback lines L0..L2 cleanly back into viewport");

    inlay_terminal_destroy(t);

    // Zero-init C99 ABI struct compatibility + struct_size on output descriptors.
    {
        InlayTerminalDesc zero_d{};
        InlayTerminal* zt = inlay_terminal_create(&zero_d);
        check(zt != nullptr, "abi: zero-initialized InlayTerminalDesc accepted");
        if (zt) {
            InlayTerminalModes zm{};
            inlay_terminal_modes(zt, &zm);
            check(zm.struct_size == sizeof(InlayTerminalModes), "abi: modes sets struct_size");
            InlayTerminalScrollInfo zs{};
            inlay_terminal_scroll_info(zt, &zs);
            check(zs.struct_size == sizeof(InlayTerminalScrollInfo) && zs.columns == 80u && zs.rows == 24u,
                  "abi: scroll_info sets struct_size and defaults");

            // Alt-screen full scroll (CSI 99 S / CSI 99 M) and top-anchored DECSTBM full scroll:
            // regression for scroll_region_up unsigned underflow when count == region_h.
            feed_str(zt, "\x1b[?1049hABC\r\nDEF\x1b[99S\x1b[H\x1b[99M\x1b[99T\x1b[?1049l");
            feed_str(zt, "\x1b[1;5rA\r\nB\r\nC\r\nD\r\nE\x1b[5S\x1b[5T\x1b[r");
            InlayTerminalSnapshot zsnap = inlay_terminal_snapshot_default();
            check(inlay_terminal_snapshot(zt, &zsnap) && zsnap.rows == 24u,
                  "scroll: alt-screen and top-anchored DECSTBM full-region scrolls stay safe");
            inlay_terminal_destroy(zt);
        }
    }

    // Wide-char ECH / ICH / DCH boundary preservation (zero orphaned width==0 cells, intact adjacent CJK).
    {
        auto wd = inlay_terminal_desc_default();
        wd.columns = 10u;
        wd.rows = 2u;
        InlayTerminal* wt = inlay_terminal_create(&wd);
        check(wt != nullptr, "wide-edit: create terminal");
        if (wt) {
            // Row: "a" (0) + "中" (1,2) + "文" (3,4) + "b" (5)
            feed_str(wt, "a\xE4\xB8\xAD\xE6\x96\x87" "b");
            // ECH 2 at col 1 erases "中" (cols 1..2); "文" at cols 3..4 MUST stay intact!
            feed_str(wt, "\x1b[1;2H\x1b[2X");
            InlayTerminalSnapshot s1 = inlay_terminal_snapshot_default();
            inlay_terminal_snapshot(wt, &s1);
            check(cell_at(s1, 3u, 0u).codepoint == 0x6587u && cell_at(s1, 3u, 0u).width == 2u &&
                  cell_at(s1, 4u, 0u).width == 0u,
                  "wide-edit: ECH preserves intact wide char immediately after erased span");

            // ICH 1 on the right half (col 4) of "文": blanks col 3..4, shifts intact 'b' right, zero orphan width==0!
            feed_str(wt, "\x1b[1;5H\x1b[1@");
            InlayTerminalSnapshot s2 = inlay_terminal_snapshot_default();
            inlay_terminal_snapshot(wt, &s2);
            bool any_orphan = false;
            for (uint32_t c = 0u; c < s2.columns; ++c) {
                if (cell_at(s2, c, 0u).width == 0u && (c == 0u || cell_at(s2, c - 1u, 0u).width != 2u)) {
                    any_orphan = true;
                }
            }
            check(!any_orphan && cell_at(s2, 6u, 0u).codepoint == uint32_t('b'),
                  "wide-edit: ICH on continuation half leaves no orphaned width==0 cell");

            // DCH 1 at col 0 on "a中文b" (deleting 'a') must keep "中" (now cols 0..1) and "文" (cols 2..3) intact!
            inlay_terminal_reset(wt);
            feed_str(wt, "a\xE4\xB8\xAD\xE6\x96\x87" "b\x1b[1;1H\x1b[1P");
            InlayTerminalSnapshot s3 = inlay_terminal_snapshot_default();
            inlay_terminal_snapshot(wt, &s3);
            check(cell_at(s3, 0u, 0u).codepoint == 0x4E2Du && cell_at(s3, 0u, 0u).width == 2u &&
                  cell_at(s3, 1u, 0u).width == 0u && cell_at(s3, 2u, 0u).codepoint == 0x6587u &&
                  cell_at(s3, 3u, 0u).width == 0u,
                  "wide-edit: DCH preserves wide chars immediately after deleted span");
            inlay_terminal_destroy(wt);
        }
    }

    // Nested bracketed-paste injection resistance (fixed-point rewind).
    {
        struct PasteCapture {
            char buf[256];
            size_t len;
            size_t writes;
        } pcap{};
        auto on_paste_write = [](const char* data, size_t len, void* ud) {
            auto* c = static_cast<PasteCapture*>(ud);
            ++c->writes;
            const size_t avail = sizeof(c->buf) - c->len;
            const size_t n = len < avail ? len : avail;
            if (n > 0u) std::memcpy(c->buf + c->len, data, n);
            c->len += n;
        };
        auto pd = inlay_terminal_desc_default();
        pd.write_fn = on_paste_write;
        pd.write_user_data = &pcap;
        InlayTerminal* pt = inlay_terminal_create(&pd);
        check(pt != nullptr, "paste-sec: create terminal");
        if (pt) {
            feed_str(pt, "\x1b[?2004h");
            const char nested[] = "ok\x1b[\x1b[201~201~evil\xc2\x9b\xc2\x9b" "201~201~end";
            check(inlay_terminal_paste(pt, nested, sizeof(nested) - 1u), "paste-sec: nested paste succeeds");
            check(pcap.writes == 1u, "paste-sec: both markers and sanitized text arrive in one write");
            const char expected[] = "\x1b[200~okevilend\x1b[201~";
            check(pcap.len == sizeof(expected) - 1u && std::memcmp(pcap.buf, expected, pcap.len) == 0,
                  "paste-sec: nested ESC[201~ and C1 CSI 201~ cannot reconstruct terminator");
            inlay_terminal_destroy(pt);
        }
    }
}

void test_real_os_pty() {
    if (!inlay_terminal_pty_supported()) {
        std::printf("NOTE: OS PTY not supported on this platform; skipping live PTY test.\n");
        return;
    }

    // 1. One-shot command output + zero exit code.
    {
        auto desc = inlay_terminal_desc_default();
        desc.columns = 80u;
        desc.rows = 24u;
        InlayTerminal* t = inlay_terminal_create(&desc);
        check(t != nullptr, "pty: create one-shot terminal");
        if (!t) return;

        auto sp = inlay_terminal_spawn_desc_default();
#ifdef _WIN32
        EtchStr args[] = {make_str("/c"), make_str("echo"), make_str("INLAY_PTY_MARKER_777")};
        sp.program = make_str("cmd.exe");
        sp.args = args;
        sp.arg_count = 3u;
#else
        EtchStr args[] = {make_str("-c"), make_str("printf 'INLAY_PTY_MARKER_777\\n'")};
        sp.program = make_str("/bin/sh");
        sp.args = args;
        sp.arg_count = 2u;
#endif
        check(inlay_terminal_spawn(t, &sp), "pty: spawn echo command");
        const uint64_t deadline = SDL_GetTicks() + 8000u;
        int32_t exit_code = -1;
        while (SDL_GetTicks() < deadline) {
            inlay_terminal_poll(t);
            if (inlay_terminal_has_exited(t, &exit_code) && screen_contains(t, "INLAY_PTY_MARKER_777")) {
                break;
            }
            SDL_Delay(10);
        }
        inlay_terminal_poll(t);
        const bool exited = inlay_terminal_has_exited(t, &exit_code);
        check(exited && exit_code == 0, "pty: echo command exited cleanly with code 0");
        check(screen_contains(t, "INLAY_PTY_MARKER_777"), "pty: rendered real child stdout into cell grid");
        inlay_terminal_destroy(t);
    }

    // 2. Non-zero exit status propagation.
    {
        auto desc = inlay_terminal_desc_default();
        InlayTerminal* t = inlay_terminal_create(&desc);
        auto sp = inlay_terminal_spawn_desc_default();
#ifdef _WIN32
        EtchStr args[] = {make_str("/c"), make_str("exit"), make_str("42")};
        sp.program = make_str("cmd.exe");
        sp.args = args;
        sp.arg_count = 3u;
#else
        EtchStr args[] = {make_str("-c"), make_str("exit 42")};
        sp.program = make_str("/bin/sh");
        sp.args = args;
        sp.arg_count = 2u;
#endif
        check(inlay_terminal_spawn(t, &sp), "pty: spawn exit-42 command");
        const uint64_t deadline = SDL_GetTicks() + 8000u;
        int32_t code = -1;
        while (SDL_GetTicks() < deadline) {
            inlay_terminal_poll(t);
            if (inlay_terminal_has_exited(t, &code)) break;
            SDL_Delay(10);
        }
        check(inlay_terminal_has_exited(t, &code) && code == 42, "pty: propagates exit code 42");
        inlay_terminal_destroy(t);
    }

    // 3. Interactive PTY session: custom env var + stdin write + live resize + clean exit.
    {
        auto desc = inlay_terminal_desc_default();
        desc.columns = 80u;
        desc.rows = 24u;
        InlayTerminal* t = inlay_terminal_create(&desc);
        auto sp = inlay_terminal_spawn_desc_default();
        InlayTerminalEnv env[] = {
            {make_str("INLAY_EMPTY_VAR"), make_str("")},
            {make_str("INLAY_CUSTOM_TOKEN"), make_str("LIVE_9001")},
        };
        sp.env = env;
        sp.env_count = 2u;
#ifdef _WIN32
        EtchStr args[] = {make_str("/Q")};
        sp.program = make_str("cmd.exe");
        sp.args = args;
        sp.arg_count = 1u;
#else
        sp.program = make_str("/bin/sh");
#endif
        check(inlay_terminal_spawn(t, &sp), "pty: spawn interactive shell");
        check(inlay_terminal_is_running(t), "pty: interactive shell is running");
        inlay_terminal_resize(t, 96u, 28u);

#ifdef _WIN32
        const char* cmd_str = "echo %INLAY_CUSTOM_TOKEN%\r\nexit 0\r\n";
#else
        const char* cmd_str = "printf '%s\\n' \"$INLAY_CUSTOM_TOKEN\"\nexit 0\n";
#endif
        check(inlay_terminal_write(t, cmd_str, std::strlen(cmd_str)),
              "pty: write interactive command + exit");
        const uint64_t deadline = SDL_GetTicks() + 10000u;
        int32_t code = -1;
        while (SDL_GetTicks() < deadline) {
            inlay_terminal_poll(t);
            if (inlay_terminal_has_exited(t, &code) && screen_contains(t, "LIVE_9001")) break;
            SDL_Delay(10);
        }
        inlay_terminal_poll(t);
        check(inlay_terminal_has_exited(t, &code) && code == 0, "pty: interactive shell exited with code 0");
        check(screen_contains(t, "LIVE_9001"), "pty: interactive stdin + custom env var echoed to screen");
        inlay_terminal_destroy(t);
    }

    // 4. Clean terminate of a running child without deadlock.
    {
        auto desc = inlay_terminal_desc_default();
        InlayTerminal* t = inlay_terminal_create(&desc);
        auto sp = inlay_terminal_spawn_desc_default();
#ifdef _WIN32
        sp.program = make_str("cmd.exe");
#else
        EtchStr args[] = {make_str("-c"), make_str("sleep 30")};
        sp.program = make_str("/bin/sh");
        sp.args = args;
        sp.arg_count = 2u;
#endif
        check(inlay_terminal_spawn(t, &sp), "pty: spawn long-lived child for terminate");
        SDL_Delay(40);
        inlay_terminal_terminate(t);
        int32_t code = 0;
        check(inlay_terminal_has_exited(t, &code), "pty: terminate stops running child immediately");
        inlay_terminal_destroy(t);
    }
}

void test_surface_bind_and_headless_gpu_render() {
    auto ctx_desc = etch_context_desc_default();
    ctx_desc.headless = true;
    EtchContext* ctx = etch_create_context(&ctx_desc);
    check(ctx != nullptr, "gpu: create headless EtchContext");
    if (!ctx) return;

    auto s_desc = inlay_surface_desc_default();
    s_desc.max_tick_ms = 50u;
    InlaySurface* surface = inlay_surface_create(ctx, &s_desc);
    check(surface != nullptr, "gpu: create InlaySurface");
    if (!surface) {
        etch_destroy_context(ctx);
        return;
    }

    auto t_desc = inlay_terminal_desc_default();
    t_desc.columns = 74u;
    t_desc.rows = 18u;
    InlayTerminal* term = inlay_terminal_create(&t_desc);
    check(term != nullptr, "gpu: create live terminal");
    if (!term) {
        inlay_surface_destroy(surface);
        etch_destroy_context(ctx);
        return;
    }

    // Populate with rich visual craft: box drawing, truecolor badges, curly diagnostics, CJK, OSC 8 link, selection.
    // 74 columns wide: 'l' + 72 'q' + 'k'. Inner row width = 72 cells:
    // " INLAY TERMINAL  " (17) + " ConPTY + VT100 " (16) + "  256/TrueColor " (16) + "中文" (4) + 19 spaces = 72 cells.
    feed_str(term,
        "\x1b(0lqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqk\x1b(B\r\n"
        "\x1b(0x\x1b(B \x1b[1;38;2;96;165;250mINLAY TERMINAL\x1b[0m  "
        "\x1b[48;2;22;101;52;38;2;220;252;231m ConPTY + VT100 \x1b[0m  "
        "\x1b[38;2;148;163;184m256/TrueColor \xE4\xB8\xAD\xE6\x96\x87\x1b[0m                   \x1b(0x\x1b(B\r\n"
        "\x1b(0mqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqj\x1b(B\r\n"
        "\r\n"
        "\x1b[1;32muser@inlay\x1b[0m:\x1b[1;34m~/Etch\x1b[0m$ cmake --build build --config Release\r\n"
        "  \x1b[38;2;56;189;248m[1/4]\x1b[0m Building src/inlay_terminal.cpp\r\n"
        "  \x1b[38;2;56;189;248m[2/4]\x1b[0m Building src/inlay_terminal_win32.cpp\r\n"
        "  \x1b[38;2;250;204;21mwarning\x1b[0m: \x1b[4:3;58;2;248;113;113mcurly_underline_diagnostic\x1b[0m (sample)\r\n"
        "  \x1b[38;2;74;222;128m[4/4]\x1b[0m Linked inlay_terminal_tests \x1b[1;32m0 errors\x1b[0m\r\n"
        "\r\n"
        "  Docs: \x1b[38;2;125;211;252m\x1b]8;;https://inlay.dev/terminal\x1b\\https://inlay.dev/terminal\x1b]8;;\x1b\\\x1b[0m\r\n"
        "  UTF-8: \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E / \xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87 / Box \x1b(0tqqqqqqqu\x1b(B\r\n"
        "\r\n"
        "\x1b[1;32muser@inlay\x1b[0m:\x1b[1;34m~/Etch\x1b[0m$ ");
    inlay_terminal_set_selection(term, 2, 5, 38, 5, false);

    check(inlay_terminal_bind(surface, make_str("live"), term), "gpu: bind terminal to InlaySurface");

    const char* tsx = R"TSX(
function render() {
  return (
    <Col id="root" width={720} height={420} padding={16} gap={10} bg="#101318">
      <Text id="hdr" fontSize={16} bold color="#E6EDF3">Inlay Live Terminal (VT100 + ConPTY)</Text>
      <Terminal id="term" buffer="live" title="Inlay Shell" fontSize={13} width={688} height={356} />
    </Col>
  );
}
)TSX";
    check(inlay_surface_set_script(surface, make_str(tsx)), "gpu: load TSX with <Terminal>");

    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("inlay_terminal_gpu_test");
    view.width_px = 720.f;
    view.height_px = 420.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 720u;
    frame.viewport_h = 420u;
    frame.dt_seconds = 0.016f;
    for (int f = 0; f < 3; ++f) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surface, &view);
        etch_end_frame(ctx);
    }
    check(!inlay_surface_stats(surface).has_error, "gpu: surface renders without JS runtime error");

    struct PixelStats {
        uint64_t non_clear_pixels;
        uint64_t distinct_sum;
        EtchColor clear;
    } stats{0u, 0u, etch_theme_dark().bg_canvas};

    auto pixels = etch_read_pixels_desc_default();
    pixels.frame_width = 720u;
    pixels.frame_height = 420u;
    pixels.clear_color = stats.clear;
    pixels.user_data = &stats;
    pixels.receive = [](const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t pitch, void* ud) {
        auto* st = static_cast<PixelStats*>(ud);
        for (uint32_t y = 0u; y < h; ++y) {
            const uint8_t* row = rgba + size_t(y) * pitch;
            for (uint32_t x = 0u; x < w; ++x) {
                const uint8_t r = row[x * 4u + 0u];
                const uint8_t g = row[x * 4u + 1u];
                const uint8_t b = row[x * 4u + 2u];
                if (r != st->clear.r || g != st->clear.g || b != st->clear.b) {
                    ++st->non_clear_pixels;
                    st->distinct_sum += uint64_t(r) + uint64_t(g) + uint64_t(b);
                }
            }
        }
        return true;
    };
    check(etch_render_headless_pixels(ctx, &pixels), "gpu: headless readback succeeds");
    check(stats.non_clear_pixels > 5000u && stats.distinct_sum > 0u,
          "gpu: <Terminal buffer=\"live\"> renders visible non-blank GPU content");

    if (const char* png_path = SDL_getenv("INLAY_TERMINAL_PNG")) {
        if (png_path[0]) {
            check(etch_render_headless_png(ctx, 720u, 420u, png_path, stats.clear),
                  "gpu: save headless PNG screenshot");
        }
    }

    inlay_terminal_bind(surface, make_str("live"), nullptr);
    inlay_terminal_destroy(term);
    inlay_surface_destroy(surface);
    etch_destroy_context(ctx);
}

} // namespace

int main() {
    test_vt_sgr_and_chunk_equivalence();
    test_vt_chunked_graphemes();
    test_vt_cursor_scroll_region_and_alt_screen();
    test_vt_dec_graphics_wide_repair_and_edits();
    test_selection_search_queries_paste_sync_resize();
    test_real_os_pty();
    test_surface_bind_and_headless_gpu_render();

    if (g_failures != 0) {
        std::fprintf(stderr, "inlay_terminal_tests FAILED (%d failures)\n", g_failures);
        return 1;
    }
    std::printf("inlay_terminal_tests PASSED\n");
    return 0;
}
