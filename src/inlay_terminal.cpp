#include "inlay_terminal_internal.h"
#include "inlay_internal.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kMinCols = 2u;
constexpr uint32_t kMaxCols = 1024u;
constexpr uint32_t kMinRows = 1u;
constexpr uint32_t kMaxRows = 512u;
constexpr uint32_t kMaxScrollback = 100000u;
constexpr uint32_t kMaxHyperlinksHard = 4096u;
constexpr uint32_t kMaxOscBytes = 8192u;
constexpr uint32_t kMaxGraphemeBytes = 1024u;
constexpr uint32_t kMaxTitleBytes = 4096u;
constexpr uint32_t kMaxCsiParams = 16u;
constexpr uint32_t kMaxSubParams = 6u;
constexpr uint64_t kSyncWatchdogMs = 250u;
constexpr size_t   kPollBudgetBytes = 256u * 1024u;

enum class ParseState : uint8_t {
    Ground = 0,
    Escape,
    EscapeIntermediate,
    CsiEntry,
    CsiParam,
    CsiIgnore,
    OscString,
    OscEsc,
    DcsString,
    DcsEsc,
    SosPmApc,
    SosPmApcEsc
};

struct CsiParam {
    uint32_t value;
    uint32_t subs[kMaxSubParams];
    uint8_t sub_count;
    bool has_value;
};

struct PenAttr {
    EtchTerminalColor fg;
    EtchTerminalColor bg;
    EtchTerminalColor ul_color;
    EtchTerminalUnderlineStyle ul_style;
    bool bold;
    bool dim;
    bool italic;
    bool underline;
    bool inverse;
    bool strikethrough;
    uint32_t hyperlink_id;
};

struct SavedCursor {
    uint32_t col;
    uint32_t row;
    PenAttr pen;
    bool origin_mode;
    bool auto_wrap;
    bool pending_wrap;
    uint8_t g0_charset;
    uint8_t g1_charset;
    uint8_t gl_active;
    bool valid;
};

struct HyperlinkEntry {
    uint32_t id;
    char* uri;
    uint32_t len;
};

struct ViewportBuffer {
    EtchTerminalCell* cells;
    size_t capacity;
};

struct ByteStr {
    char* data;
    uint32_t len;
    uint32_t cap;
};

struct LastGraphic {
    uint32_t codepoint;
    uint32_t last_cp;
    uint32_t col;
    uint8_t width;
    ByteStr text;
};

inline void byte_str_free(ByteStr* s) noexcept {
    SDL_free(s->data);
    s->data = nullptr;
    s->len = 0u;
    s->cap = 0u;
}

inline bool byte_str_set(ByteStr* s, const char* src, uint32_t len, uint32_t max_bytes) noexcept {
    if (len > max_bytes) len = max_bytes;
    if (len + 1u > s->cap) {
        uint32_t next = s->cap ? s->cap : 64u;
        while (next < len + 1u) next = (next <= max_bytes / 2u) ? next * 2u : (max_bytes + 1u);
        auto* grown = static_cast<char*>(SDL_realloc(s->data, next));
        if (!grown) return false;
        s->data = grown;
        s->cap = next;
    }
    if (len > 0u && src) std::memcpy(s->data, src, len);
    if (s->data) s->data[len] = '\0';
    s->len = len;
    return true;
}

inline bool byte_str_push(ByteStr* s, char ch, uint32_t max_bytes) noexcept {
    if (s->len >= max_bytes) return false;
    if (s->len + 2u > s->cap) {
        uint32_t next = s->cap ? s->cap * 2u : 128u;
        if (next > max_bytes + 1u) next = max_bytes + 1u;
        auto* grown = static_cast<char*>(SDL_realloc(s->data, next));
        if (!grown) return false;
        s->data = grown;
        s->cap = next;
    }
    s->data[s->len++] = ch;
    s->data[s->len] = '\0';
    return true;
}

inline PenAttr default_pen() noexcept {
    PenAttr p{};
    p.fg = {ETCH_TERMINAL_DEFAULT, 0u};
    p.bg = {ETCH_TERMINAL_DEFAULT, 0u};
    p.ul_color = {ETCH_TERMINAL_DEFAULT, 0u};
    p.ul_style = ETCH_TERMINAL_UNDERLINE_NONE;
    return p;
}

inline EtchTerminalCell blank_cell(EtchTerminalColor bg) noexcept {
    EtchTerminalCell c = etch_terminal_cell_default();
    c.codepoint = ' ';
    c.width = 1u;
    c.background = bg;
    return c;
}

inline uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Unicode character display width (0 = combining/invisible, 1 = standard, 2 = East Asian wide/emoji).
uint8_t unicode_cell_width(uint32_t cp) noexcept {
    if (cp == 0u || cp == 0x200Bu || cp == 0x200Cu || cp == 0x200Du || cp == 0xFEFFu) return 0u;
    if (cp < 0x20u || (cp >= 0x7Fu && cp < 0xA0u)) return 0u;
    if (cp < 0x0300u) return 1u;
    // Combining diacritical marks & variation selectors.
    if ((cp >= 0x0300u && cp <= 0x036Fu) ||
        (cp >= 0x0483u && cp <= 0x0489u) ||
        (cp >= 0x0591u && cp <= 0x05BDu) ||
        (cp >= 0x05BFu && cp <= 0x05C7u && cp != 0x05C0u && cp != 0x05C3u && cp != 0x05C6u) ||
        (cp >= 0x0610u && cp <= 0x061Au) ||
        (cp >= 0x064Bu && cp <= 0x065Fu) ||
        (cp == 0x0670u) ||
        (cp >= 0x06D6u && cp <= 0x06EDu && cp != 0x06DDu && cp != 0x06DEu && cp != 0x06E9u) ||
        (cp >= 0x1AB0u && cp <= 0x1AFFu) ||
        (cp >= 0x1DC0u && cp <= 0x1DFFu) ||
        (cp >= 0x20D0u && cp <= 0x20FFu) ||
        (cp >= 0xFE00u && cp <= 0xFE0Fu) ||
        (cp >= 0xFE20u && cp <= 0xFE2Fu) ||
        (cp >= 0xE0100u && cp <= 0xE01EFu)) {
        return 0u;
    }
    // East Asian Wide / Fullwidth + common emoji presentation blocks.
    if (cp >= 0x1100u && (
        (cp <= 0x115Fu) ||
        cp == 0x2329u || cp == 0x232Au ||
        (cp >= 0x231Au && cp <= 0x231Bu) ||
        (cp >= 0x23E9u && cp <= 0x23ECu) ||
        cp == 0x23F0u || cp == 0x23F3u ||
        (cp >= 0x25FDu && cp <= 0x25FEu) ||
        (cp >= 0x2614u && cp <= 0x2615u) ||
        (cp >= 0x2648u && cp <= 0x2653u) ||
        cp == 0x267Fu || cp == 0x2693u || cp == 0x26A1u ||
        (cp >= 0x26AAu && cp <= 0x26ABu) ||
        (cp >= 0x26BDu && cp <= 0x26BEu) ||
        (cp >= 0x26C4u && cp <= 0x26C5u) ||
        cp == 0x26CEu || cp == 0x26D4u || cp == 0x26EAu ||
        (cp >= 0x26F2u && cp <= 0x26F3u) || cp == 0x26F5u || cp == 0x26FAu || cp == 0x26FDu ||
        cp == 0x2705u || (cp >= 0x270Au && cp <= 0x270Bu) || cp == 0x2728u ||
        cp == 0x274Cu || cp == 0x274Eu || (cp >= 0x2753u && cp <= 0x2755u) || cp == 0x2757u ||
        (cp >= 0x2795u && cp <= 0x2797u) || cp == 0x27B0u || cp == 0x27BFu ||
        (cp >= 0x2E80u && cp <= 0xA4CFu && cp != 0x303Fu) ||
        (cp >= 0xA960u && cp <= 0xA97Cu) ||
        (cp >= 0xAC00u && cp <= 0xD7A3u) ||
        (cp >= 0xF900u && cp <= 0xFAFFu) ||
        (cp >= 0xFE10u && cp <= 0xFE19u) ||
        (cp >= 0xFE30u && cp <= 0xFE6Fu) ||
        (cp >= 0xFF01u && cp <= 0xFF60u) ||
        (cp >= 0xFFE0u && cp <= 0xFFE6u) ||
        (cp >= 0x1F1E6u && cp <= 0x1F1FFu) ||
        (cp >= 0x1F300u && cp <= 0x1FAFFu) ||
        (cp >= 0x20000u && cp <= 0x3FFFDu))) {
        return 2u;
    }
    return 1u;
}

uint32_t dec_special_graphics(uint32_t cp) noexcept {
    static constexpr uint32_t kTable[31] = {
        0x25C6u, 0x2592u, 0x2409u, 0x240Cu, 0x240Du, 0x240Au, 0x00B0u, 0x00B1u,
        0x2424u, 0x240Bu, 0x2518u, 0x2510u, 0x250Cu, 0x2514u, 0x253Cu, 0x23BAu,
        0x23BBu, 0x2500u, 0x23BCu, 0x23BDu, 0x251Cu, 0x2524u, 0x2534u, 0x252Cu,
        0x2502u, 0x2264u, 0x2265u, 0x03C0u, 0x2260u, 0x00A3u, 0x00B7u
    };
    if (cp >= 0x60u && cp <= 0x7Eu) return kTable[cp - 0x60u];
    return cp;
}

uint32_t encode_utf8(uint32_t cp, char out[4]) noexcept {
    if (cp == 0u) cp = ' ';
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
    if (cp < 0x80u) {
        out[0] = static_cast<char>(cp);
        return 1u;
    }
    if (cp < 0x800u) {
        out[0] = static_cast<char>(0xC0u | (cp >> 6));
        out[1] = static_cast<char>(0x80u | (cp & 0x3Fu));
        return 2u;
    }
    if (cp < 0x10000u) {
        out[0] = static_cast<char>(0xE0u | (cp >> 12));
        out[1] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = static_cast<char>(0x80u | (cp & 0x3Fu));
        return 3u;
    }
    out[0] = static_cast<char>(0xF0u | (cp >> 18));
    out[1] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = static_cast<char>(0x80u | (cp & 0x3Fu));
    return 4u;
}

EtchStr cell_text(const EtchTerminalCell& cell, char scalar[4]) noexcept {
    if (cell.grapheme_len) return {cell.grapheme_utf8, cell.grapheme_len, false};
    return {scalar, encode_utf8(cell.codepoint, scalar), false};
}

bool append_grapheme(LastGraphic& graphic, uint32_t cp) noexcept {
    ByteStr& text = graphic.text;
    char suffix[4];
    const uint32_t n = encode_utf8(cp, suffix);
    char base[4];
    const uint32_t prefix = text.len ? text.len : encode_utf8(graphic.codepoint, base);
    if (!inlay_grow_pod(text.data, text.cap, prefix + n, 16u, kMaxGraphemeBytes)) return false;
    if (!text.len) std::memcpy(text.data, base, prefix);
    std::memcpy(text.data + prefix, suffix, n);
    text.len = prefix + n;
    graphic.last_cp = cp;
    return true;
}

void update_grapheme(EtchTerminalCell& cell, const ByteStr& text) noexcept {
    char* bytes = const_cast<char*>(cell.grapheme_utf8);
    uint32_t cap = bytes ? std::bit_ceil(uint32_t(cell.grapheme_len)) : 0u;
    if (!inlay_grow_pod(bytes, cap, text.len, 4u, kMaxGraphemeBytes)) return;
    std::memcpy(bytes + cell.grapheme_len, text.data + cell.grapheme_len, text.len - cell.grapheme_len);
    cell.grapheme_utf8 = bytes;
    cell.grapheme_len = uint16_t(text.len);
}

void replace_cell(EtchTerminalCell& dst, const EtchTerminalCell& cell) noexcept {
    if (dst.grapheme_utf8) SDL_free(const_cast<char*>(dst.grapheme_utf8));
    dst = cell;
}

void free_grid(EtchTerminalCell* cells, size_t count) noexcept {
    if (!cells) return;
    for (size_t i = 0; i < count; ++i) {
        if (cells[i].grapheme_utf8) SDL_free(const_cast<char*>(cells[i].grapheme_utf8));
    }
    SDL_free(cells);
}

inline int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

} // namespace

struct InlayTerminal {
    // Grid geometry & ring-buffered storage
    uint32_t cols;
    uint32_t rows;
    uint32_t scrollback_cap;
    uint32_t ring_rows; // scrollback_cap + rows

    EtchTerminalCell* main_cells;
    uint8_t* main_wrapped;
    uint32_t main_top;          // ring row index of active screen row 0
    uint32_t scrollback_count;  // valid scrollback lines before main_top
    uint32_t viewport_offset;   // lines scrolled up into scrollback [0..scrollback_count]

    EtchTerminalCell* alt_cells;
    uint8_t* alt_wrapped;
    bool alt_screen;

    // Contiguous linear viewport mirror (lazy-allocated only when ring wraps across ring_rows)
    ViewportBuffer view;
    uint64_t view_revision;
    uint32_t view_first_row;

    // Synchronized output (DEC 2026) freeze buffer (lazy-allocated)
    ViewportBuffer sync;
    int32_t sync_cursor_col;
    int32_t sync_cursor_row;
    EtchTerminalCursorShape sync_cursor_shape;
    bool sync_cursor_visible;
    uint64_t sync_deadline_ms;

    // Cursor, scroll margins, tabs & pen state
    uint32_t cursor_col;
    uint32_t cursor_row;
    bool pending_wrap;
    uint32_t scroll_top;
    uint32_t scroll_bottom;
    uint8_t* tab_stops;
    PenAttr pen;
    LastGraphic graphic;
    uint8_t g0_charset; // 0 = ASCII, 1 = DEC Special Graphics
    uint8_t g1_charset;
    uint8_t gl_active;  // 0 = G0, 1 = G1
    SavedCursor saved_main;
    SavedCursor saved_alt;

    // Terminal modes
    bool mode_app_cursor;
    bool mode_bracketed_paste;
    bool mode_mouse_1000;
    bool mode_mouse_1002;
    bool mode_mouse_1003;
    bool mode_mouse_sgr;
    bool mode_cursor_visible;
    bool mode_auto_wrap;
    bool mode_origin;
    bool mode_app_keypad;
    EtchTerminalCursorShape cursor_shape;

    // Selection overlay state
    bool has_selection;
    int32_t sel_start_col;
    int32_t sel_start_row;
    int32_t sel_end_col;
    int32_t sel_end_row;
    bool sel_block;

    // OSC metadata (title, CWD, OSC 8 hyperlinks, bell)
    ByteStr title;
    ByteStr cwd;
    HyperlinkEntry* hyperlinks;
    uint32_t hyperlink_cap;
    uint32_t hyperlink_limit;
    uint32_t hyperlink_cursor;
    uint32_t next_hyperlink_id;
    uint32_t bell_count;

    // Streaming VT parser state
    ParseState parse_state;
    char esc_intermediate;
    char csi_private;
    char csi_intermediate;
    CsiParam csi_params[kMaxCsiParams];
    uint32_t csi_param_count;
    bool csi_in_sub;
    ByteStr osc_buf;

    // Streaming UTF-8 decoder state
    uint32_t utf8_cp;
    uint8_t utf8_remaining;
    uint32_t utf8_min_cp;

    // Host write callback & OS PTY
    InlayTerminalWriteFn write_fn;
    void* write_user;
    InlayTerminalPty* pty;
    bool last_pty_exited;
    int32_t last_pty_exit_code;

    uint64_t revision;
};

namespace {

inline EtchTerminalCell* active_row_ptr(InlayTerminal* t, uint32_t screen_row) noexcept {
    if (t->alt_screen) return t->alt_cells + size_t(screen_row) * t->cols;
    const uint32_t r = (t->main_top + screen_row) % t->ring_rows;
    return t->main_cells + size_t(r) * t->cols;
}

inline const EtchTerminalCell* viewport_row_ptr(const InlayTerminal* t, uint32_t vis_row, bool* out_wrapped) noexcept {
    if (t->alt_screen) {
        if (out_wrapped) *out_wrapped = t->alt_wrapped[vis_row] != 0u;
        return t->alt_cells + size_t(vis_row) * t->cols;
    }
    const uint32_t first_row = (t->main_top + t->ring_rows - t->viewport_offset) % t->ring_rows;
    const uint32_t r = (first_row + vis_row) % t->ring_rows;
    if (out_wrapped) *out_wrapped = t->main_wrapped[r] != 0u;
    return t->main_cells + size_t(r) * t->cols;
}

inline uint8_t* active_wrap_ptr(InlayTerminal* t, uint32_t screen_row) noexcept {
    if (t->alt_screen) return &t->alt_wrapped[screen_row];
    const uint32_t r = (t->main_top + screen_row) % t->ring_rows;
    return &t->main_wrapped[r];
}

inline void clear_row_cells(EtchTerminalCell* row, uint32_t start_col, uint32_t end_col, EtchTerminalColor bg) noexcept {
    const EtchTerminalCell b = blank_cell(bg);
    for (uint32_t c = start_col; c < end_col; ++c) replace_cell(row[c], b);
}

inline void clear_split_wide(EtchTerminalCell* row, uint32_t boundary, EtchTerminalColor bg) noexcept {
    if (boundary > 0u && row[boundary - 1u].width == 2u) {
        clear_row_cells(row, boundary - 1u, boundary + 1u, bg);
    }
}

void clear_active_screen(InlayTerminal* t, EtchTerminalColor bg) noexcept {
    for (uint32_t r = 0u; r < t->rows; ++r) {
        clear_row_cells(active_row_ptr(t, r), 0u, t->cols, bg);
        *active_wrap_ptr(t, r) = 0u;
    }
}

void reset_tab_stops(InlayTerminal* t) noexcept {
    if (!t->tab_stops) return;
    std::memset(t->tab_stops, 0, t->cols);
    for (uint32_t c = 8u; c < t->cols; c += 8u) t->tab_stops[c] = 1u;
}

void scroll_region_up(InlayTerminal* t, uint32_t top, uint32_t bottom, uint32_t count) noexcept {
    if (top > bottom || bottom >= t->rows || count == 0u) return;
    const uint32_t region_h = bottom - top + 1u;
    if (count > region_h) count = region_h;
    const EtchTerminalColor bce = t->pen.bg;

    // Fast O(1)-per-line ring advance when scrolling the full primary screen.
    if (!t->alt_screen && top == 0u && bottom == t->rows - 1u) {
        for (uint32_t k = 0u; k < count; ++k) {
            t->main_top = (t->main_top + 1u) % t->ring_rows;
            if (t->scrollback_count < t->scrollback_cap) ++t->scrollback_count;
            if (t->viewport_offset > 0u) {
                t->viewport_offset = (t->viewport_offset + 1u <= t->scrollback_count)
                    ? (t->viewport_offset + 1u) : t->scrollback_count;
            }
            const uint32_t cleared_ring = (t->main_top + t->rows - 1u) % t->ring_rows;
            clear_row_cells(t->main_cells + size_t(cleared_ring) * t->cols, 0u, t->cols, bce);
            t->main_wrapped[cleared_ring] = 0u;
        }
        return;
    }

    if (count < region_h) {
        const uint32_t copy_end = bottom - count;
        for (uint32_t r = top; r <= copy_end; ++r) {
            auto* dst = active_row_ptr(t, r);
            std::swap_ranges(dst, dst + t->cols, active_row_ptr(t, r + count));
            *active_wrap_ptr(t, r) = *active_wrap_ptr(t, r + count);
        }
    }
    for (uint32_t r = bottom + 1u - count; r <= bottom; ++r) {
        clear_row_cells(active_row_ptr(t, r), 0u, t->cols, bce);
        *active_wrap_ptr(t, r) = 0u;
    }
}

void scroll_region_down(InlayTerminal* t, uint32_t top, uint32_t bottom, uint32_t count) noexcept {
    if (top > bottom || bottom >= t->rows || count == 0u) return;
    const uint32_t region_h = bottom - top + 1u;
    if (count > region_h) count = region_h;
    const EtchTerminalColor bce = t->pen.bg;

    if (count < region_h) {
        const uint32_t stop = top + count;
        for (uint32_t r = bottom; ; --r) {
            auto* dst = active_row_ptr(t, r);
            std::swap_ranges(dst, dst + t->cols, active_row_ptr(t, r - count));
            *active_wrap_ptr(t, r) = *active_wrap_ptr(t, r - count);
            if (r == stop) break;
        }
    }
    for (uint32_t r = top; r < top + count; ++r) {
        clear_row_cells(active_row_ptr(t, r), 0u, t->cols, bce);
        *active_wrap_ptr(t, r) = 0u;
    }
}

void linefeed(InlayTerminal* t) noexcept {
    t->pending_wrap = false;
    if (t->cursor_row == t->scroll_bottom) {
        scroll_region_up(t, t->scroll_top, t->scroll_bottom, 1u);
    } else if (t->cursor_row + 1u < t->rows) {
        ++t->cursor_row;
    }
}

void reverse_index(InlayTerminal* t) noexcept {
    t->pending_wrap = false;
    if (t->cursor_row == t->scroll_top) {
        scroll_region_down(t, t->scroll_top, t->scroll_bottom, 1u);
    } else if (t->cursor_row > 0u) {
        --t->cursor_row;
    }
}

void save_cursor(InlayTerminal* t) noexcept {
    SavedCursor& s = t->alt_screen ? t->saved_alt : t->saved_main;
    s.col = t->cursor_col;
    s.row = t->cursor_row;
    s.pen = t->pen;
    s.origin_mode = t->mode_origin;
    s.auto_wrap = t->mode_auto_wrap;
    s.pending_wrap = t->pending_wrap;
    s.g0_charset = t->g0_charset;
    s.g1_charset = t->g1_charset;
    s.gl_active = t->gl_active;
    s.valid = true;
}

void restore_cursor(InlayTerminal* t) noexcept {
    const SavedCursor& s = t->alt_screen ? t->saved_alt : t->saved_main;
    if (!s.valid) {
        t->cursor_col = 0u;
        t->cursor_row = 0u;
        t->pending_wrap = false;
        t->pen = default_pen();
        return;
    }
    t->cursor_col = s.col < t->cols ? s.col : (t->cols - 1u);
    t->cursor_row = s.row < t->rows ? s.row : (t->rows - 1u);
    t->pen = s.pen;
    t->mode_origin = s.origin_mode;
    t->mode_auto_wrap = s.auto_wrap;
    t->pending_wrap = s.pending_wrap && (t->cursor_col + 1u == t->cols);
    t->g0_charset = s.g0_charset;
    t->g1_charset = s.g1_charset;
    t->gl_active = s.gl_active;
}

void enter_alt_screen(InlayTerminal* t, bool save_cur, bool clear_alt) noexcept {
    if (save_cur) save_cursor(t);
    if (!t->alt_screen) {
        t->alt_screen = true;
        t->viewport_offset = 0u;
        t->scroll_top = 0u;
        t->scroll_bottom = t->rows - 1u;
        t->pending_wrap = false;
        t->has_selection = false;
    }
    if (clear_alt) {
        clear_active_screen(t, {ETCH_TERMINAL_DEFAULT, 0u});
        t->cursor_col = 0u;
        t->cursor_row = 0u;
    }
}

void leave_alt_screen(InlayTerminal* t, bool restore_cur) noexcept {
    if (t->alt_screen) {
        t->alt_screen = false;
        t->scroll_top = 0u;
        t->scroll_bottom = t->rows - 1u;
        t->pending_wrap = false;
        t->has_selection = false;
    }
    if (restore_cur) restore_cursor(t);
}

void emit_response(InlayTerminal* t, const char* data, size_t len) noexcept {
    if (!data || len == 0u) return;
    if (t->write_fn) {
        t->write_fn(data, len, t->write_user);
    } else if (t->pty) {
        inlay_term::pty_write(t->pty, data, len);
    }
}

bool copy_viewport(const InlayTerminal* t, ViewportBuffer& buffer) noexcept {
    const size_t cell_bytes = size_t(t->rows) * t->cols * sizeof(EtchTerminalCell);
    size_t text_bytes = 0u;
    for (uint32_t r = 0u; r < t->rows; ++r) {
        const auto* row = viewport_row_ptr(t, r, nullptr);
        for (uint32_t c = 0u; c < t->cols; ++c) text_bytes += row[c].grapheme_len;
    }
    if (cell_bytes + text_bytes > buffer.capacity) {
        const size_t capacity = cell_bytes + std::bit_ceil(text_bytes);
        auto* cells = static_cast<EtchTerminalCell*>(SDL_realloc(buffer.cells, capacity));
        if (!cells) return false;
        buffer.cells = cells;
        buffer.capacity = capacity;
    }
    char* text = reinterpret_cast<char*>(buffer.cells) + cell_bytes;
    for (uint32_t r = 0u; r < t->rows; ++r) {
        auto* row = buffer.cells + size_t(r) * t->cols;
        std::memcpy(row, viewport_row_ptr(t, r, nullptr), size_t(t->cols) * sizeof(EtchTerminalCell));
        if (!text_bytes) continue;
        for (uint32_t c = 0u; c < t->cols; ++c) {
            auto& cell = row[c];
            if (!cell.grapheme_len) continue;
            std::memcpy(text, cell.grapheme_utf8, cell.grapheme_len);
            cell.grapheme_utf8 = text;
            text += cell.grapheme_len;
        }
    }
    return true;
}

bool sync_active(const InlayTerminal* t) noexcept {
    return t->sync_deadline_ms != 0u && SDL_GetTicks() < t->sync_deadline_ms;
}

void capture_sync_snapshot(InlayTerminal* t) noexcept {
    if (!copy_viewport(t, t->sync)) return;
    if (t->alt_screen) {
        t->sync_cursor_col = int32_t(t->cursor_col);
        t->sync_cursor_row = int32_t(t->cursor_row);
        t->sync_cursor_visible = t->mode_cursor_visible;
    } else {
        const int32_t vr = int32_t(t->cursor_row) + int32_t(t->viewport_offset);
        t->sync_cursor_col = int32_t(t->cursor_col);
        t->sync_cursor_row = vr < int32_t(t->rows) ? vr : -1;
        t->sync_cursor_visible = t->mode_cursor_visible && (vr < int32_t(t->rows));
    }
    t->sync_cursor_shape = t->cursor_shape;
    t->sync_deadline_ms = SDL_GetTicks() + kSyncWatchdogMs;
}

uint32_t intern_hyperlink(InlayTerminal* t, const char* uri, uint32_t len) noexcept {
    if (!uri || len == 0u || t->hyperlink_limit == 0u) return 0u;
    if (len > kMaxOscBytes) len = kMaxOscBytes;
    // Reuse existing entry if exact URI already interned.
    for (uint32_t i = 0u; i < t->hyperlink_cap; ++i) {
        const auto& e = t->hyperlinks[i];
        if (e.id != 0u && e.len == len && e.uri && std::memcmp(e.uri, uri, len) == 0) {
            return e.id;
        }
    }
    if (t->hyperlink_cursor >= t->hyperlink_cap && t->hyperlink_cap < t->hyperlink_limit) {
        uint32_t next = t->hyperlink_cap ? t->hyperlink_cap * 2u : 16u;
        if (next > t->hyperlink_limit) next = t->hyperlink_limit;
        auto* grown = static_cast<HyperlinkEntry*>(SDL_realloc(t->hyperlinks, size_t(next) * sizeof(HyperlinkEntry)));
        if (!grown) return 0u;
        std::memset(grown + t->hyperlink_cap, 0, size_t(next - t->hyperlink_cap) * sizeof(HyperlinkEntry));
        t->hyperlinks = grown;
        t->hyperlink_cap = next;
    }
    const uint32_t slot = t->hyperlink_cursor % t->hyperlink_cap;
    t->hyperlink_cursor = (slot + 1u) % t->hyperlink_limit;
    auto* copy = static_cast<char*>(SDL_malloc(size_t(len) + 1u));
    if (!copy) return 0u;
    std::memcpy(copy, uri, len);
    copy[len] = '\0';
    SDL_free(t->hyperlinks[slot].uri);
    ++t->next_hyperlink_id;
    if (t->next_hyperlink_id == 0u) t->next_hyperlink_id = 1u;
    t->hyperlinks[slot].id = t->next_hyperlink_id;
    t->hyperlinks[slot].uri = copy;
    t->hyperlinks[slot].len = len;
    return t->hyperlinks[slot].id;
}

void advance_past_graphic(InlayTerminal* t) noexcept {
    const uint32_t end = t->graphic.col + t->graphic.width;
    t->cursor_col = std::min(end, t->cols - 1u);
    t->pending_wrap = t->mode_auto_wrap && end == t->cols;
}

void write_graphic(InlayTerminal* t) noexcept {
    const uint8_t w = t->graphic.width;
    if (t->pending_wrap) {
        if (t->mode_auto_wrap) {
            *active_wrap_ptr(t, t->cursor_row) = 1u;
            t->cursor_col = 0u;
            linefeed(t);
        } else {
            t->pending_wrap = false;
        }
    }

    if (w == 2u && t->cursor_col + 1u >= t->cols) {
        if (t->mode_auto_wrap) {
            EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
            clear_split_wide(rptr, t->cursor_col, t->pen.bg);
            replace_cell(rptr[t->cursor_col], blank_cell(t->pen.bg));
            *active_wrap_ptr(t, t->cursor_row) = 1u;
            t->cursor_col = 0u;
            linefeed(t);
        } else {
            t->cursor_col = t->cols - 2u;
        }
    }

    EtchTerminalCell* row = active_row_ptr(t, t->cursor_row);
    clear_split_wide(row, t->cursor_col, t->pen.bg);
    clear_split_wide(row, t->cursor_col + w, t->pen.bg);

    EtchTerminalCell cell = etch_terminal_cell_default();
    cell.codepoint = t->graphic.codepoint;
    cell.foreground = t->pen.fg;
    cell.background = t->pen.bg;
    cell.width = w;
    cell.bold = t->pen.bold;
    cell.dim = t->pen.dim;
    cell.italic = t->pen.italic;
    cell.underline = t->pen.underline;
    cell.inverse = t->pen.inverse;
    cell.strikethrough = t->pen.strikethrough;
    cell.underline_style = t->pen.ul_style;
    cell.underline_color = t->pen.ul_color;
    cell.hyperlink_id = t->pen.hyperlink_id;
    t->graphic.col = t->cursor_col;
    replace_cell(row[t->cursor_col], cell);
    if (t->graphic.text.len) update_grapheme(row[t->cursor_col], t->graphic.text);

    if (w == 2u) {
        EtchTerminalCell cont = cell;
        cont.codepoint = 0u;
        cont.width = 0u;
        replace_cell(row[t->cursor_col + 1u], cont);
    }

    advance_past_graphic(t);
}

bool emoji_base(uint32_t cp) noexcept {
    return (cp >= 0x1F300u && cp <= 0x1FAFFu) || (cp >= 0x2600u && cp <= 0x27BFu) ||
           cp == 0x2194u || cp == 0x2195u || cp == 0x2B1Bu;
}

bool extends_grapheme(const LastGraphic& graphic, uint32_t cp) noexcept {
    if (cp < 0x093Cu) return false;
    const uint32_t last = graphic.last_cp;
    if (cp >= 0x1161u && cp <= 0x1175u) return last >= 0x1100u && last <= 0x1112u;
    if (cp >= 0x11A8u && cp <= 0x11C2u) return last >= 0x1161u && last <= 0x1175u;
    if (cp == 0x16D67u) return last == 0x16D63u || last == 0x16D67u;
    if (emoji_base(graphic.codepoint) &&
        ((cp >= 0x1F3FBu && cp <= 0x1F3FFu) || (last == 0x200Du && emoji_base(cp)))) return true;

    // Unicode 17 UnicodeData.txt: trailing marks in canonical decompositions not covered by unicode_cell_width.
    static constexpr uint32_t nfd_marks[] = {
        0x093Cu, 0x09BCu, 0x09BEu, 0x09D7u, 0x0A3Cu, 0x0B3Cu, 0x0B3Eu, 0x0B56u,
        0x0B57u, 0x0BBEu, 0x0BD7u, 0x0C56u, 0x0CC2u, 0x0CD5u, 0x0CD6u, 0x0D3Eu,
        0x0D57u, 0x0DCAu, 0x0DCFu, 0x0DDFu, 0x0F72u, 0x0F74u, 0x0F80u, 0x0FB5u,
        0x0FB7u, 0x102Eu, 0x1B35u, 0x3099u, 0x309Au, 0x110BAu, 0x11127u, 0x1133Eu,
        0x11357u, 0x113B8u, 0x113BBu, 0x113C2u, 0x113C9u, 0x114B0u, 0x114BAu, 0x114BDu,
        0x115AFu, 0x11930u, 0x1611Eu, 0x1611Fu, 0x16120u, 0x16129u, 0x1D165u, 0x1D16Eu,
        0x1D16Fu, 0x1D170u, 0x1D171u, 0x1D172u
    };
    return std::ranges::binary_search(nfd_marks, cp);
}

void write_codepoint(InlayTerminal* t, uint32_t cp) noexcept {
    const uint8_t active_cs = (t->gl_active == 0u) ? t->g0_charset : t->g1_charset;
    if (active_cs == 1u) cp = dec_special_graphics(cp);

    const uint8_t w = unicode_cell_width(cp);
    LastGraphic& graphic = t->graphic;
    if (w == 0u && (cp < 0x0300u || cp == 0x200Bu || cp == 0xFEFFu)) {
        graphic.col = kMaxCols;
        return;
    }
    if (graphic.col < t->cols && (w == 0u || extends_grapheme(graphic, cp))) {
        if (!append_grapheme(graphic, cp)) return;
        if (graphic.width == 1u && emoji_base(graphic.codepoint) && (w == 2u || cp == 0xFE0Fu)) {
            t->cursor_col = graphic.col;
            t->pending_wrap = false;
            graphic.width = 2u;
            write_graphic(t);
        } else {
            update_grapheme(active_row_ptr(t, t->cursor_row)[graphic.col], graphic.text);
        }
        return;
    }
    if (cp == 0x200Cu || cp == 0x200Du || (cp >= 0xFE00u && cp <= 0xFE0Fu) ||
        (cp >= 0xE0100u && cp <= 0xE01EFu)) return;
    graphic.codepoint = graphic.last_cp = cp;
    graphic.width = w ? w : 1u;
    graphic.text.len = 0u;
    write_graphic(t);
}

void decode_osc7_cwd(InlayTerminal* t, const char* payload, uint32_t len) noexcept {
    // Expect file://host/path (percent-encoded).
    const char* p = payload;
    const char* end = payload + len;
    if (len >= 7u && std::memcmp(p, "file://", 7u) == 0) {
        p += 7u;
        // Skip host up to first '/'.
        while (p < end && *p != '/') ++p;
#if defined(_WIN32)
        // Strip leading '/' before Windows drive letter: /C:/Users/... -> C:/Users/...
        if (end - p >= 3 && p[0] == '/' &&
            ((p[1] >= 'A' && p[1] <= 'Z') || (p[1] >= 'a' && p[1] <= 'z')) &&
            p[2] == ':') {
            ++p;
        }
#endif
    }
    char decoded[kMaxTitleBytes];
    uint32_t out = 0u;
    while (p < end && out < kMaxTitleBytes - 1u) {
        if (*p == '%' && p + 2 < end) {
            const int hi = hex_val(p[1]);
            const int lo = hex_val(p[2]);
            if (hi >= 0 && lo >= 0) {
                decoded[out++] = static_cast<char>((hi << 4) | lo);
                p += 3;
                continue;
            }
        }
        decoded[out++] = *p++;
    }
    byte_str_set(&t->cwd, decoded, out, kMaxTitleBytes);
}

void dispatch_osc(InlayTerminal* t) noexcept {
    if (!t->osc_buf.data || t->osc_buf.len == 0u) return;
    const char* s = t->osc_buf.data;
    const uint32_t len = t->osc_buf.len;
    uint32_t code = 0u;
    uint32_t i = 0u;
    bool has_code = false;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        code = code * 10u + uint32_t(s[i] - '0');
        if (code > 99999u) code = 99999u;
        has_code = true;
        ++i;
    }
    if (!has_code || i >= len || s[i] != ';') return;
    ++i; // Skip ';'
    const char* rest = s + i;
    const uint32_t rest_len = len - i;

    if (code == 0u || code == 2u) {
        byte_str_set(&t->title, rest, rest_len, kMaxTitleBytes);
    } else if (code == 7u) {
        decode_osc7_cwd(t, rest, rest_len);
    } else if (code == 8u) {
        // OSC 8 ; params ; uri
        const char* sep = static_cast<const char*>(std::memchr(rest, ';', rest_len));
        if (!sep) return;
        const char* uri = sep + 1;
        const uint32_t uri_len = static_cast<uint32_t>((rest + rest_len) - uri);
        if (uri_len == 0u) {
            t->pen.hyperlink_id = 0u;
        } else {
            t->pen.hyperlink_id = intern_hyperlink(t, uri, uri_len);
        }
    }
}

void apply_sgr_color_sub(const CsiParam& p, EtchTerminalColor* target) noexcept {
    if (p.sub_count == 0u) return;
    const uint32_t mode = p.subs[0];
    if (mode == 5u && p.sub_count >= 2u) {
        *target = {ETCH_TERMINAL_ANSI256, p.subs[1] & 255u};
    } else if (mode == 2u) {
        // ISO 8613-6 allows both 38:2:R:G:B (sub_count==4) and 38:2:CS:R:G:B (sub_count>=5).
        const uint32_t off = (p.sub_count >= 5u) ? 2u : 1u;
        if (p.sub_count >= off + 3u) {
            const uint32_t r = p.subs[off] & 255u;
            const uint32_t g = p.subs[off + 1u] & 255u;
            const uint32_t b = p.subs[off + 2u] & 255u;
            *target = {ETCH_TERMINAL_TRUE_COLOR, (r << 16) | (g << 8) | b};
        }
    }
}

void dispatch_sgr(InlayTerminal* t) noexcept {
    if (t->csi_param_count == 0u) {
        const uint32_t hl = t->pen.hyperlink_id;
        t->pen = default_pen();
        t->pen.hyperlink_id = hl;
        return;
    }
    for (uint32_t i = 0u; i < t->csi_param_count; ++i) {
        const CsiParam& p = t->csi_params[i];
        const uint32_t v = p.has_value ? p.value : 0u;
        if (v == 0u) {
            const uint32_t hl = t->pen.hyperlink_id;
            t->pen = default_pen();
            t->pen.hyperlink_id = hl;
        } else if (v == 1u) {
            t->pen.bold = true;
        } else if (v == 2u) {
            t->pen.dim = true;
        } else if (v == 3u) {
            t->pen.italic = true;
        } else if (v == 4u) {
            if (p.sub_count > 0u) {
                const uint32_t style = p.subs[0];
                if (style == 0u) {
                    t->pen.underline = false;
                    t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_NONE;
                } else {
                    t->pen.underline = true;
                    if (style == 1u) t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_SINGLE;
                    else if (style == 2u) t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_DOUBLE;
                    else if (style == 3u) t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_CURLY;
                    else t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_DOTTED;
                }
            } else {
                t->pen.underline = true;
                t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_SINGLE;
            }
        } else if (v == 7u) {
            t->pen.inverse = true;
        } else if (v == 9u) {
            t->pen.strikethrough = true;
        } else if (v == 21u) {
            t->pen.underline = true;
            t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_DOUBLE;
        } else if (v == 22u) {
            t->pen.bold = false;
            t->pen.dim = false;
        } else if (v == 23u) {
            t->pen.italic = false;
        } else if (v == 24u) {
            t->pen.underline = false;
            t->pen.ul_style = ETCH_TERMINAL_UNDERLINE_NONE;
        } else if (v == 27u) {
            t->pen.inverse = false;
        } else if (v == 29u) {
            t->pen.strikethrough = false;
        } else if (v >= 30u && v <= 37u) {
            t->pen.fg = {ETCH_TERMINAL_ANSI16, v - 30u};
        } else if (v == 39u) {
            t->pen.fg = {ETCH_TERMINAL_DEFAULT, 0u};
        } else if (v >= 40u && v <= 47u) {
            t->pen.bg = {ETCH_TERMINAL_ANSI16, v - 40u};
        } else if (v == 49u) {
            t->pen.bg = {ETCH_TERMINAL_DEFAULT, 0u};
        } else if (v >= 90u && v <= 97u) {
            t->pen.fg = {ETCH_TERMINAL_ANSI16, 8u + (v - 90u)};
        } else if (v >= 100u && v <= 107u) {
            t->pen.bg = {ETCH_TERMINAL_ANSI16, 8u + (v - 100u)};
        } else if (v == 59u) {
            t->pen.ul_color = {ETCH_TERMINAL_DEFAULT, 0u};
        } else if (v == 38u || v == 48u || v == 58u) {
            EtchTerminalColor* target = (v == 38u) ? &t->pen.fg : ((v == 48u) ? &t->pen.bg : &t->pen.ul_color);
            if (p.sub_count > 0u) {
                apply_sgr_color_sub(p, target);
            } else if (i + 1u < t->csi_param_count) {
                const uint32_t mode = t->csi_params[i + 1u].value;
                if (mode == 5u && i + 2u < t->csi_param_count) {
                    *target = {ETCH_TERMINAL_ANSI256, t->csi_params[i + 2u].value & 255u};
                    i += 2u;
                } else if (mode == 2u && i + 4u < t->csi_param_count) {
                    const uint32_t r = t->csi_params[i + 2u].value & 255u;
                    const uint32_t g = t->csi_params[i + 3u].value & 255u;
                    const uint32_t b = t->csi_params[i + 4u].value & 255u;
                    *target = {ETCH_TERMINAL_TRUE_COLOR, (r << 16) | (g << 8) | b};
                    i += 4u;
                }
            }
        }
    }
}

inline uint32_t csi_param_or(const InlayTerminal* t, uint32_t idx, uint32_t def) noexcept {
    if (idx >= t->csi_param_count || !t->csi_params[idx].has_value || t->csi_params[idx].value == 0u) {
        return def;
    }
    return t->csi_params[idx].value;
}

inline uint32_t csi_param_raw(const InlayTerminal* t, uint32_t idx, uint32_t def) noexcept {
    if (idx >= t->csi_param_count || !t->csi_params[idx].has_value) return def;
    return t->csi_params[idx].value;
}

void dispatch_dec_private_mode(InlayTerminal* t, bool enable) noexcept {
    for (uint32_t i = 0u; i < t->csi_param_count; ++i) {
        const uint32_t mode = t->csi_params[i].value;
        switch (mode) {
            case 1u: t->mode_app_cursor = enable; break;
            case 6u:
                t->mode_origin = enable;
                t->cursor_col = 0u;
                t->cursor_row = enable ? t->scroll_top : 0u;
                t->pending_wrap = false;
                break;
            case 7u: t->mode_auto_wrap = enable; break;
            case 25u: t->mode_cursor_visible = enable; break;
            case 47u:
            case 1047u:
                if (enable) enter_alt_screen(t, false, mode == 1047u);
                else leave_alt_screen(t, false);
                break;
            case 1048u:
                if (enable) save_cursor(t);
                else restore_cursor(t);
                break;
            case 1049u:
                if (enable) enter_alt_screen(t, true, true);
                else leave_alt_screen(t, true);
                break;
            case 1000u: t->mode_mouse_1000 = enable; break;
            case 1002u: t->mode_mouse_1002 = enable; break;
            case 1003u: t->mode_mouse_1003 = enable; break;
            case 1006u: t->mode_mouse_sgr = enable; break;
            case 2004u: t->mode_bracketed_paste = enable; break;
            case 2026u:
                if (enable) {
                    if (!sync_active(t)) capture_sync_snapshot(t);
                    else t->sync_deadline_ms = SDL_GetTicks() + kSyncWatchdogMs;
                } else {
                    t->sync_deadline_ms = 0u;
                }
                break;
            default: break;
        }
    }
}

void dispatch_csi(InlayTerminal* t, char final_ch) noexcept {
    if (t->csi_private == '?') {
        if (final_ch == 'h') dispatch_dec_private_mode(t, true);
        else if (final_ch == 'l') dispatch_dec_private_mode(t, false);
        return;
    }
    if (t->csi_private == '>') {
        if (final_ch == 'c') {
            static constexpr char kDa2[] = "\x1b[>1;10;0c";
            emit_response(t, kDa2, sizeof(kDa2) - 1u);
        }
        return;
    }
    if (t->csi_private != '\0') return;

    if (t->csi_intermediate == ' ' && final_ch == 'q') {
        const uint32_t ps = csi_param_raw(t, 0u, 0u);
        if (ps <= 2u) t->cursor_shape = ETCH_TERMINAL_CURSOR_BLOCK;
        else if (ps <= 4u) t->cursor_shape = ETCH_TERMINAL_CURSOR_UNDERLINE;
        else if (ps <= 6u) t->cursor_shape = ETCH_TERMINAL_CURSOR_BAR;
        return;
    }
    if (t->csi_intermediate != '\0') return;

    const EtchTerminalColor bce = t->pen.bg;
    switch (final_ch) {
        case 'm':
            dispatch_sgr(t);
            break;
        case 'A': { // CUU
            const uint32_t n = csi_param_or(t, 0u, 1u);
            const uint32_t top = (t->cursor_row >= t->scroll_top) ? t->scroll_top : 0u;
            t->cursor_row = (t->cursor_row > top + n) ? (t->cursor_row - n) : top;
            t->pending_wrap = false;
            break;
        }
        case 'B': { // CUD
            const uint32_t n = csi_param_or(t, 0u, 1u);
            const uint32_t bot = (t->cursor_row <= t->scroll_bottom) ? t->scroll_bottom : (t->rows - 1u);
            t->cursor_row = (t->cursor_row + n < bot) ? (t->cursor_row + n) : bot;
            t->pending_wrap = false;
            break;
        }
        case 'C': { // CUF
            const uint32_t n = csi_param_or(t, 0u, 1u);
            t->cursor_col = (t->cursor_col + n < t->cols) ? (t->cursor_col + n) : (t->cols - 1u);
            t->pending_wrap = false;
            break;
        }
        case 'D': { // CUB
            const uint32_t n = csi_param_or(t, 0u, 1u);
            t->cursor_col = (t->cursor_col > n) ? (t->cursor_col - n) : 0u;
            t->pending_wrap = false;
            break;
        }
        case 'E': { // CNL
            const uint32_t n = csi_param_or(t, 0u, 1u);
            const uint32_t bot = (t->cursor_row <= t->scroll_bottom) ? t->scroll_bottom : (t->rows - 1u);
            t->cursor_row = (t->cursor_row + n < bot) ? (t->cursor_row + n) : bot;
            t->cursor_col = 0u;
            t->pending_wrap = false;
            break;
        }
        case 'F': { // CPL
            const uint32_t n = csi_param_or(t, 0u, 1u);
            const uint32_t top = (t->cursor_row >= t->scroll_top) ? t->scroll_top : 0u;
            t->cursor_row = (t->cursor_row > top + n) ? (t->cursor_row - n) : top;
            t->cursor_col = 0u;
            t->pending_wrap = false;
            break;
        }
        case 'G':
        case '`': { // CHA / HPA
            const uint32_t col1 = csi_param_or(t, 0u, 1u);
            t->cursor_col = (col1 - 1u < t->cols) ? (col1 - 1u) : (t->cols - 1u);
            t->pending_wrap = false;
            break;
        }
        case 'd': { // VPA
            const uint32_t row1 = csi_param_or(t, 0u, 1u);
            const uint32_t base = t->mode_origin ? t->scroll_top : 0u;
            const uint32_t limit = t->mode_origin ? t->scroll_bottom : (t->rows - 1u);
            const uint32_t target = base + (row1 - 1u);
            t->cursor_row = target <= limit ? target : limit;
            t->pending_wrap = false;
            break;
        }
        case 'H':
        case 'f': { // CUP / HVP
            const uint32_t row1 = csi_param_or(t, 0u, 1u);
            const uint32_t col1 = csi_param_or(t, 1u, 1u);
            const uint32_t base = t->mode_origin ? t->scroll_top : 0u;
            const uint32_t limit = t->mode_origin ? t->scroll_bottom : (t->rows - 1u);
            const uint32_t r = base + (row1 - 1u);
            t->cursor_row = r <= limit ? r : limit;
            t->cursor_col = (col1 - 1u < t->cols) ? (col1 - 1u) : (t->cols - 1u);
            t->pending_wrap = false;
            break;
        }
        case 'J': { // ED
            const uint32_t mode = csi_param_raw(t, 0u, 0u);
            if (mode == 0u) {
                EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
                clear_split_wide(rptr, t->cursor_col, bce);
                clear_row_cells(rptr, t->cursor_col, t->cols, bce);
                *active_wrap_ptr(t, t->cursor_row) = 0u;
                for (uint32_t r = t->cursor_row + 1u; r < t->rows; ++r) {
                    clear_row_cells(active_row_ptr(t, r), 0u, t->cols, bce);
                    *active_wrap_ptr(t, r) = 0u;
                }
            } else if (mode == 1u) {
                for (uint32_t r = 0u; r < t->cursor_row; ++r) {
                    clear_row_cells(active_row_ptr(t, r), 0u, t->cols, bce);
                    *active_wrap_ptr(t, r) = 0u;
                }
                EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
                clear_split_wide(rptr, t->cursor_col + 1u, bce);
                clear_row_cells(rptr, 0u, t->cursor_col + 1u, bce);
            } else if (mode == 2u) {
                clear_active_screen(t, bce);
            } else if (mode == 3u) {
                for (uint32_t i = 1u; i <= t->scrollback_count; ++i) {
                    const uint32_t r = (t->main_top + t->ring_rows - i) % t->ring_rows;
                    clear_row_cells(t->main_cells + size_t(r) * t->cols, 0u, t->cols, bce);
                }
                t->scrollback_count = 0u;
                t->viewport_offset = 0u;
            }
            break;
        }
        case 'K': { // EL
            const uint32_t mode = csi_param_raw(t, 0u, 0u);
            EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
            if (mode == 0u) {
                clear_split_wide(rptr, t->cursor_col, bce);
                clear_row_cells(rptr, t->cursor_col, t->cols, bce);
                *active_wrap_ptr(t, t->cursor_row) = 0u;
            } else if (mode == 1u) {
                clear_split_wide(rptr, t->cursor_col + 1u, bce);
                clear_row_cells(rptr, 0u, t->cursor_col + 1u, bce);
            } else if (mode == 2u) {
                clear_row_cells(rptr, 0u, t->cols, bce);
                *active_wrap_ptr(t, t->cursor_row) = 0u;
            }
            break;
        }
        case 'X': { // ECH
            uint32_t n = csi_param_or(t, 0u, 1u);
            if (n > t->cols - t->cursor_col) n = t->cols - t->cursor_col;
            EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
            const uint32_t end = t->cursor_col + n;
            clear_split_wide(rptr, t->cursor_col, bce);
            clear_split_wide(rptr, end, bce);
            clear_row_cells(rptr, t->cursor_col, end, bce);
            break;
        }
        case '@': { // ICH
            uint32_t n = csi_param_or(t, 0u, 1u);
            if (n > t->cols - t->cursor_col) n = t->cols - t->cursor_col;
            EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
            clear_split_wide(rptr, t->cursor_col, bce);
            clear_split_wide(rptr, t->cols - n, bce);
            std::rotate(rptr + t->cursor_col, rptr + t->cols - n, rptr + t->cols);
            clear_row_cells(rptr, t->cursor_col, t->cursor_col + n, bce);
            break;
        }
        case 'P': { // DCH
            uint32_t n = csi_param_or(t, 0u, 1u);
            if (n > t->cols - t->cursor_col) n = t->cols - t->cursor_col;
            EtchTerminalCell* rptr = active_row_ptr(t, t->cursor_row);
            const uint32_t end = t->cursor_col + n;
            clear_split_wide(rptr, t->cursor_col, bce);
            clear_split_wide(rptr, end, bce);
            std::rotate(rptr + t->cursor_col, rptr + end, rptr + t->cols);
            clear_row_cells(rptr, t->cols - n, t->cols, bce);
            *active_wrap_ptr(t, t->cursor_row) = 0u;
            break;
        }
        case 'L': { // IL
            if (t->cursor_row >= t->scroll_top && t->cursor_row <= t->scroll_bottom) {
                const uint32_t n = csi_param_or(t, 0u, 1u);
                scroll_region_down(t, t->cursor_row, t->scroll_bottom, n);
                t->cursor_col = 0u;
                t->pending_wrap = false;
            }
            break;
        }
        case 'M': { // DL
            if (t->cursor_row >= t->scroll_top && t->cursor_row <= t->scroll_bottom) {
                const uint32_t n = csi_param_or(t, 0u, 1u);
                scroll_region_up(t, t->cursor_row, t->scroll_bottom, n);
                t->cursor_col = 0u;
                t->pending_wrap = false;
            }
            break;
        }
        case 'S': { // SU
            const uint32_t n = csi_param_or(t, 0u, 1u);
            scroll_region_up(t, t->scroll_top, t->scroll_bottom, n);
            break;
        }
        case 'T': { // SD
            const uint32_t n = csi_param_or(t, 0u, 1u);
            scroll_region_down(t, t->scroll_top, t->scroll_bottom, n);
            break;
        }
        case 'b': { // REP
            if (t->graphic.codepoint != 0u) {
                uint32_t n = csi_param_or(t, 0u, 1u);
                const uint32_t max_rep = t->cols * t->rows;
                if (n > max_rep) n = max_rep;
                for (uint32_t k = 0u; k < n; ++k) write_graphic(t);
            }
            break;
        }
        case 'r': { // DECSTBM
            const uint32_t top1 = csi_param_or(t, 0u, 1u);
            const uint32_t bot1 = csi_param_or(t, 1u, t->rows);
            const uint32_t top = (top1 >= 1u) ? (top1 - 1u) : 0u;
            const uint32_t bot = (bot1 >= 1u && bot1 <= t->rows) ? (bot1 - 1u) : (t->rows - 1u);
            if (top < bot && bot < t->rows) {
                t->scroll_top = top;
                t->scroll_bottom = bot;
            } else {
                t->scroll_top = 0u;
                t->scroll_bottom = t->rows - 1u;
            }
            t->cursor_col = 0u;
            t->cursor_row = t->mode_origin ? t->scroll_top : 0u;
            t->pending_wrap = false;
            break;
        }
        case 'I': { // CHT (forward tab)
            uint32_t n = csi_param_or(t, 0u, 1u);
            t->pending_wrap = false;
            while (n-- > 0u && t->cursor_col + 1u < t->cols) {
                ++t->cursor_col;
                while (t->cursor_col + 1u < t->cols && !t->tab_stops[t->cursor_col]) ++t->cursor_col;
            }
            break;
        }
        case 'Z': { // CBT (backward tab)
            uint32_t n = csi_param_or(t, 0u, 1u);
            t->pending_wrap = false;
            while (n-- > 0u && t->cursor_col > 0u) {
                --t->cursor_col;
                while (t->cursor_col > 0u && !t->tab_stops[t->cursor_col]) --t->cursor_col;
            }
            break;
        }
        case 'g': { // TBC
            const uint32_t mode = csi_param_raw(t, 0u, 0u);
            if (mode == 0u && t->tab_stops) t->tab_stops[t->cursor_col] = 0u;
            else if (mode == 3u && t->tab_stops) std::memset(t->tab_stops, 0, t->cols);
            break;
        }
        case 's': save_cursor(t); break;
        case 'u': restore_cursor(t); break;
        case 'c': { // DA1
            if (csi_param_raw(t, 0u, 0u) == 0u) {
                static constexpr char kDa1[] = "\x1b[?62;22c";
                emit_response(t, kDa1, sizeof(kDa1) - 1u);
            }
            break;
        }
        case 'n': { // DSR
            const uint32_t ps = csi_param_raw(t, 0u, 0u);
            if (ps == 5u) {
                static constexpr char kOk[] = "\x1b[0n";
                emit_response(t, kOk, sizeof(kOk) - 1u);
            } else if (ps == 6u) {
                const uint32_t r = t->mode_origin
                    ? (t->cursor_row >= t->scroll_top ? (t->cursor_row - t->scroll_top + 1u) : 1u)
                    : (t->cursor_row + 1u);
                const uint32_t c = t->cursor_col + 1u;
                char resp[32];
                const int n = std::snprintf(resp, sizeof(resp), "\x1b[%u;%uR", r, c);
                if (n > 0) emit_response(t, resp, size_t(n));
            }
            break;
        }
        default: break;
    }
}

void reset_csi_params(InlayTerminal* t) noexcept {
    t->csi_private = '\0';
    t->csi_intermediate = '\0';
    t->csi_param_count = 0u;
    t->csi_in_sub = false;
    std::memset(t->csi_params, 0, sizeof(t->csi_params));
}

void execute_c0(InlayTerminal* t, uint8_t b) noexcept {
    switch (b) {
        case 0x07u: ++t->bell_count; break;
        case 0x08u: // BS
            t->pending_wrap = false;
            if (t->cursor_col > 0u) --t->cursor_col;
            break;
        case 0x09u: // HT
            t->pending_wrap = false;
            if (t->cursor_col + 1u < t->cols) {
                ++t->cursor_col;
                while (t->cursor_col + 1u < t->cols && t->tab_stops && !t->tab_stops[t->cursor_col]) {
                    ++t->cursor_col;
                }
            }
            break;
        case 0x0Au:
        case 0x0Bu:
        case 0x0Cu:
            linefeed(t);
            break;
        case 0x0Du:
            t->cursor_col = 0u;
            t->pending_wrap = false;
            break;
        case 0x0Eu: t->gl_active = 1u; break;
        case 0x0Fu: t->gl_active = 0u; break;
        default: break;
    }
}

void feed_ground_byte(InlayTerminal* t, uint8_t b) noexcept {
    if (t->utf8_remaining > 0u) {
        if ((b & 0xC0u) == 0x80u) {
            t->utf8_cp = (t->utf8_cp << 6) | uint32_t(b & 0x3Fu);
            if (--t->utf8_remaining == 0u) {
                uint32_t cp = t->utf8_cp;
                if (cp < t->utf8_min_cp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                    cp = 0xFFFDu;
                }
                write_codepoint(t, cp);
            }
            return;
        }
        // Broken UTF-8 continuation -> emit replacement and reprocess current byte.
        t->utf8_remaining = 0u;
        write_codepoint(t, 0xFFFDu);
    }

    if (b < 0x20u) {
        execute_c0(t, b);
    } else if (b < 0x7Fu) {
        write_codepoint(t, b);
    } else if (b == 0x7Fu) {
        // DEL ignored in ground state.
    } else if ((b & 0xE0u) == 0xC0u) {
        t->utf8_cp = uint32_t(b & 0x1Fu);
        t->utf8_remaining = 1u;
        t->utf8_min_cp = 0x80u;
    } else if ((b & 0xF0u) == 0xE0u) {
        t->utf8_cp = uint32_t(b & 0x0Fu);
        t->utf8_remaining = 2u;
        t->utf8_min_cp = 0x800u;
    } else if ((b & 0xF8u) == 0xF0u) {
        t->utf8_cp = uint32_t(b & 0x07u);
        t->utf8_remaining = 3u;
        t->utf8_min_cp = 0x10000u;
    } else {
        write_codepoint(t, 0xFFFDu);
    }
}

void soft_reset_state(InlayTerminal* t) noexcept {
    t->main_top = 0u;
    t->scrollback_count = 0u;
    t->viewport_offset = 0u;
    t->alt_screen = false;
    t->sync_deadline_ms = 0u;
    t->cursor_col = 0u;
    t->cursor_row = 0u;
    t->pending_wrap = false;
    t->scroll_top = 0u;
    t->scroll_bottom = t->rows - 1u;
    t->pen = default_pen();
    byte_str_free(&t->graphic.text);
    t->graphic = {};
    t->graphic.col = kMaxCols;
    t->g0_charset = 0u;
    t->g1_charset = 0u;
    t->gl_active = 0u;
    t->saved_main = {};
    t->saved_alt = {};
    t->mode_app_cursor = false;
    t->mode_bracketed_paste = false;
    t->mode_mouse_1000 = false;
    t->mode_mouse_1002 = false;
    t->mode_mouse_1003 = false;
    t->mode_mouse_sgr = false;
    t->mode_cursor_visible = true;
    t->mode_auto_wrap = true;
    t->mode_origin = false;
    t->mode_app_keypad = false;
    t->cursor_shape = ETCH_TERMINAL_CURSOR_BLOCK;
    t->has_selection = false;
    t->parse_state = ParseState::Ground;
    t->esc_intermediate = '\0';
    reset_csi_params(t);
    t->osc_buf.len = 0u;
    if (t->hyperlinks) {
        for (uint32_t i = 0u; i < t->hyperlink_cap; ++i) {
            if (t->hyperlinks[i].uri) {
                SDL_free(t->hyperlinks[i].uri);
                t->hyperlinks[i].uri = nullptr;
            }
            t->hyperlinks[i].id = 0u;
            t->hyperlinks[i].len = 0u;
        }
    }
    t->hyperlink_cursor = 0u;
    t->next_hyperlink_id = 0u;
    t->utf8_remaining = 0u;
    t->utf8_cp = 0u;
    reset_tab_stops(t);
    const EtchTerminalColor def = {ETCH_TERMINAL_DEFAULT, 0u};
    for (uint32_t r = 0u; r < t->ring_rows; ++r) {
        clear_row_cells(t->main_cells + size_t(r) * t->cols, 0u, t->cols, def);
        t->main_wrapped[r] = 0u;
    }
    for (uint32_t r = 0u; r < t->rows; ++r) {
        clear_row_cells(t->alt_cells + size_t(r) * t->cols, 0u, t->cols, def);
        t->alt_wrapped[r] = 0u;
    }
    ++t->revision;
}

void feed_byte(InlayTerminal* t, uint8_t b) noexcept {
    if (b < 0x20u || b == 0x7Fu) t->graphic.col = kMaxCols;
    // CAN / SUB abort any escape sequence immediately.
    if (b == 0x18u || b == 0x1Au) {
        t->parse_state = ParseState::Ground;
        t->utf8_remaining = 0u;
        return;
    }
    // ESC inside non-string states restarts Escape immediately.
    if (b == 0x1Bu &&
        t->parse_state != ParseState::OscString &&
        t->parse_state != ParseState::DcsString &&
        t->parse_state != ParseState::SosPmApc) {
        t->parse_state = ParseState::Escape;
        t->esc_intermediate = '\0';
        t->utf8_remaining = 0u;
        return;
    }

    switch (t->parse_state) {
        case ParseState::Ground:
            feed_ground_byte(t, b);
            break;

        case ParseState::Escape:
            if (b < 0x20u) {
                execute_c0(t, b);
                break;
            }
            if (b >= 0x20u && b <= 0x2Fu) {
                t->esc_intermediate = static_cast<char>(b);
                t->parse_state = ParseState::EscapeIntermediate;
                break;
            }
            t->parse_state = ParseState::Ground;
            if (b == '[') {
                reset_csi_params(t);
                t->parse_state = ParseState::CsiEntry;
            } else if (b == ']') {
                t->osc_buf.len = 0u;
                t->parse_state = ParseState::OscString;
            } else if (b == 'P') {
                t->parse_state = ParseState::DcsString;
            } else if (b == 'X' || b == '^' || b == '_') {
                t->parse_state = ParseState::SosPmApc;
            } else if (b == '7') {
                save_cursor(t);
            } else if (b == '8') {
                restore_cursor(t);
            } else if (b == 'D') {
                linefeed(t);
            } else if (b == 'E') {
                t->cursor_col = 0u;
                linefeed(t);
            } else if (b == 'M') {
                reverse_index(t);
            } else if (b == 'H') {
                if (t->tab_stops) t->tab_stops[t->cursor_col] = 1u;
            } else if (b == '=') {
                t->mode_app_keypad = true;
            } else if (b == '>') {
                t->mode_app_keypad = false;
            } else if (b == 'c') {
                soft_reset_state(t);
            }
            break;

        case ParseState::EscapeIntermediate:
            if (b < 0x20u) {
                execute_c0(t, b);
                break;
            }
            if (b >= 0x20u && b <= 0x2Fu) {
                t->esc_intermediate = static_cast<char>(b);
                break;
            }
            if (t->esc_intermediate == '(') {
                t->g0_charset = (b == '0') ? 1u : 0u;
            } else if (t->esc_intermediate == ')') {
                t->g1_charset = (b == '0') ? 1u : 0u;
            }
            t->parse_state = ParseState::Ground;
            break;

        case ParseState::CsiEntry:
            if (b < 0x20u) {
                execute_c0(t, b);
                break;
            }
            if (b >= 0x3Cu && b <= 0x3Fu) {
                t->csi_private = static_cast<char>(b);
                t->parse_state = ParseState::CsiParam;
                break;
            }
            t->parse_state = ParseState::CsiParam;
            [[fallthrough]];

        case ParseState::CsiParam:
            if (b < 0x20u) {
                execute_c0(t, b);
                break;
            }
            if (b >= '0' && b <= '9') {
                if (t->csi_param_count == 0u) t->csi_param_count = 1u;
                CsiParam& cur = t->csi_params[t->csi_param_count - 1u];
                const uint32_t digit = uint32_t(b - '0');
                if (!t->csi_in_sub) {
                    cur.value = (cur.value <= 6553u) ? (cur.value * 10u + digit) : 65535u;
                    cur.has_value = true;
                } else if (cur.sub_count > 0u && cur.sub_count <= kMaxSubParams) {
                    uint32_t& sv = cur.subs[cur.sub_count - 1u];
                    sv = (sv <= 6553u) ? (sv * 10u + digit) : 65535u;
                }
            } else if (b == ':') {
                if (t->csi_param_count == 0u) t->csi_param_count = 1u;
                CsiParam& cur = t->csi_params[t->csi_param_count - 1u];
                t->csi_in_sub = true;
                if (cur.sub_count < kMaxSubParams) {
                    cur.subs[cur.sub_count++] = 0u;
                }
            } else if (b == ';') {
                if (t->csi_param_count == 0u) t->csi_param_count = 1u;
                if (t->csi_param_count < kMaxCsiParams) {
                    ++t->csi_param_count;
                }
                t->csi_in_sub = false;
            } else if (b >= 0x20u && b <= 0x2Fu) {
                t->csi_intermediate = static_cast<char>(b);
            } else if (b >= 0x40u && b <= 0x7Eu) {
                dispatch_csi(t, static_cast<char>(b));
                t->parse_state = ParseState::Ground;
            } else if (b >= 0x3Cu && b <= 0x3Fu) {
                t->parse_state = ParseState::CsiIgnore;
            }
            break;

        case ParseState::CsiIgnore:
            if (b < 0x20u) {
                execute_c0(t, b);
            } else if (b >= 0x40u && b <= 0x7Eu) {
                t->parse_state = ParseState::Ground;
            }
            break;

        case ParseState::OscString:
            if (b == 0x07u) {
                dispatch_osc(t);
                t->osc_buf.len = 0u;
                t->parse_state = ParseState::Ground;
            } else if (b == 0x1Bu) {
                t->parse_state = ParseState::OscEsc;
            } else {
                byte_str_push(&t->osc_buf, static_cast<char>(b), kMaxOscBytes);
            }
            break;

        case ParseState::OscEsc:
            if (b == '\\') {
                dispatch_osc(t);
                t->osc_buf.len = 0u;
                t->parse_state = ParseState::Ground;
            } else {
                t->osc_buf.len = 0u;
                t->parse_state = ParseState::Escape;
                feed_byte(t, b);
            }
            break;

        case ParseState::DcsString:
            if (b == 0x1Bu) t->parse_state = ParseState::DcsEsc;
            break;

        case ParseState::DcsEsc:
            if (b == '\\') {
                t->parse_state = ParseState::Ground;
            } else {
                t->parse_state = ParseState::Escape;
                feed_byte(t, b);
            }
            break;

        case ParseState::SosPmApc:
            if (b == 0x1Bu) t->parse_state = ParseState::SosPmApcEsc;
            break;

        case ParseState::SosPmApcEsc:
            if (b == '\\') {
                t->parse_state = ParseState::Ground;
            } else {
                t->parse_state = ParseState::Escape;
                feed_byte(t, b);
            }
            break;
    }
}

bool surface_terminal_read_cb(InlayTerminalSnapshot* out_snapshot, void* user_data) {
    return inlay_terminal_snapshot(static_cast<const InlayTerminal*>(user_data), out_snapshot);
}

void normalize_selection(int32_t& sc, int32_t& sr, int32_t& ec, int32_t& er, bool block,
                         uint32_t cols, uint32_t rows) noexcept {
    sc = sc < 0 ? 0 : (sc >= int32_t(cols) ? int32_t(cols) - 1 : sc);
    ec = ec < 0 ? 0 : (ec >= int32_t(cols) ? int32_t(cols) - 1 : ec);
    sr = sr < 0 ? 0 : (sr >= int32_t(rows) ? int32_t(rows) - 1 : sr);
    er = er < 0 ? 0 : (er >= int32_t(rows) ? int32_t(rows) - 1 : er);
    if (block) {
        if (sc > ec) std::swap(sc, ec);
        if (sr > er) std::swap(sr, er);
    } else if (sr > er || (sr == er && sc > ec)) {
        std::swap(sr, er);
        std::swap(sc, ec);
    }
}

} // namespace

extern "C" {

INLAY_API InlayTerminalDesc inlay_terminal_desc_default(void) {
    InlayTerminalDesc d{};
    d.struct_size = uint32_t(sizeof(InlayTerminalDesc));
    d.columns = 80u;
    d.rows = 24u;
    d.scrollback_lines = 2000u;
    d.max_hyperlinks = 512u;
    return d;
}

INLAY_API InlayTerminalSpawnDesc inlay_terminal_spawn_desc_default(void) {
    InlayTerminalSpawnDesc d{};
    d.struct_size = uint32_t(sizeof(InlayTerminalSpawnDesc));
    return d;
}

INLAY_API InlayTerminal* inlay_terminal_create(const InlayTerminalDesc* desc) {
    InlayTerminalDesc cfg = inlay_terminal_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &cfg)) return nullptr;
    const uint32_t cols = clamp_u32(cfg.columns ? cfg.columns : 80u, kMinCols, kMaxCols);
    const uint32_t rows = clamp_u32(cfg.rows ? cfg.rows : 24u, kMinRows, kMaxRows);
    const uint32_t sb = cfg.scrollback_lines <= kMaxScrollback ? cfg.scrollback_lines : kMaxScrollback;
    const uint32_t hl_limit = cfg.max_hyperlinks <= kMaxHyperlinksHard ? cfg.max_hyperlinks : kMaxHyperlinksHard;
    const uint32_t ring_rows = sb + rows;

    auto* t = static_cast<InlayTerminal*>(SDL_calloc(1u, sizeof(InlayTerminal)));
    if (!t) return nullptr;

    t->cols = cols;
    t->rows = rows;
    t->scrollback_cap = sb;
    t->ring_rows = ring_rows;
    t->hyperlink_limit = hl_limit;
    t->write_fn = cfg.write_fn;
    t->write_user = cfg.write_user_data;

    t->main_cells = static_cast<EtchTerminalCell*>(SDL_calloc(size_t(ring_rows) * cols, sizeof(EtchTerminalCell)));
    t->main_wrapped = static_cast<uint8_t*>(SDL_calloc(ring_rows, 1u));
    t->alt_cells = static_cast<EtchTerminalCell*>(SDL_calloc(size_t(rows) * cols, sizeof(EtchTerminalCell)));
    t->alt_wrapped = static_cast<uint8_t*>(SDL_calloc(rows, 1u));
    t->tab_stops = static_cast<uint8_t*>(SDL_calloc(cols, 1u));

    if (!t->main_cells || !t->main_wrapped || !t->alt_cells || !t->alt_wrapped || !t->tab_stops) {
        inlay_terminal_destroy(t);
        return nullptr;
    }

    soft_reset_state(t);
    return t;
}

INLAY_API void inlay_terminal_destroy(InlayTerminal* term) {
    if (!term) return;
    if (term->pty) {
        inlay_term::pty_destroy(term->pty);
        term->pty = nullptr;
    }
    if (term->hyperlinks) {
        for (uint32_t i = 0u; i < term->hyperlink_cap; ++i) SDL_free(term->hyperlinks[i].uri);
        SDL_free(term->hyperlinks);
    }
    byte_str_free(&term->title);
    byte_str_free(&term->cwd);
    byte_str_free(&term->osc_buf);
    byte_str_free(&term->graphic.text);
    free_grid(term->main_cells, size_t(term->ring_rows) * term->cols);
    SDL_free(term->main_wrapped);
    free_grid(term->alt_cells, size_t(term->rows) * term->cols);
    SDL_free(term->alt_wrapped);
    SDL_free(term->view.cells);
    SDL_free(term->sync.cells);
    SDL_free(term->tab_stops);
    SDL_free(term);
}

INLAY_API void inlay_terminal_reset(InlayTerminal* term) {
    if (!term) return;
    soft_reset_state(term);
}

INLAY_API void inlay_terminal_feed(InlayTerminal* term, const char* bytes, size_t len) {
    if (!term || !bytes || len == 0u) return;
    for (size_t i = 0u; i < len; ++i) {
        feed_byte(term, static_cast<uint8_t>(bytes[i]));
    }
    ++term->revision;
}

INLAY_API bool inlay_terminal_pty_supported(void) {
    return inlay_term::pty_is_supported();
}

INLAY_API bool inlay_terminal_spawn(InlayTerminal* term, const InlayTerminalSpawnDesc* desc) {
    if (!term) return false;
    InlayTerminalSpawnDesc cfg = inlay_terminal_spawn_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &cfg)) return false;
    if (term->pty) {
        inlay_term::pty_destroy(term->pty);
        term->pty = nullptr;
    }
    term->last_pty_exited = false;
    term->last_pty_exit_code = 0;
    term->pty = inlay_term::pty_spawn(&cfg, term->cols, term->rows);
    return term->pty != nullptr;
}

INLAY_API size_t inlay_terminal_poll(InlayTerminal* term) {
    if (!term || !term->pty) return 0u;
    char chunk[16384];
    size_t total = 0u;
    bool eof = false;
    while (total < kPollBudgetBytes) {
        const size_t want = (kPollBudgetBytes - total) < sizeof(chunk) ? (kPollBudgetBytes - total) : sizeof(chunk);
        const size_t n = inlay_term::pty_read_nonblocking(term->pty, chunk, want, &eof);
        if (n > 0u) {
            inlay_terminal_feed(term, chunk, n);
            total += n;
        }
        if (n < want || eof) break;
    }
    int32_t code = 0;
    if (inlay_term::pty_has_exited(term->pty, &code)) {
        term->last_pty_exited = true;
        term->last_pty_exit_code = code;
    }
    return total;
}

INLAY_API bool inlay_terminal_write(InlayTerminal* term, const char* bytes, size_t len) {
    if (!term || !bytes || len == 0u) return false;
    if (term->pty) return inlay_term::pty_write(term->pty, bytes, len);
    if (term->write_fn) {
        term->write_fn(bytes, len, term->write_user);
        return true;
    }
    return false;
}

INLAY_API bool inlay_terminal_paste(InlayTerminal* term, const char* utf8, size_t len) {
    if (!term || !utf8 || len == 0u) return false;
    if (!term->mode_bracketed_paste) {
        return inlay_terminal_write(term, utf8, len);
    }
    static constexpr char kStart[]   = "\x1b[200~";
    static constexpr char kEnd[]     = "\x1b[201~";
    static constexpr char kC1Start[] = "\xc2\x9b" "200~";
    static constexpr char kC1End[]   = "\xc2\x9b" "201~";
    // Compact into a stack/heap scratch buffer with stack-rewind matching so nested
    // payloads like "\x1b[\x1b[201~201~" cannot reconstruct a live terminator.
    constexpr size_t kStartLen = sizeof(kStart) - 1u;
    constexpr size_t kEndLen = sizeof(kEnd) - 1u;
    if (len > SIZE_MAX - kStartLen - kEndLen) return false;
    const size_t capacity = kStartLen + len + kEndLen;
    char stack_buf[4096];
    char* frame = capacity <= sizeof(stack_buf) ? stack_buf : static_cast<char*>(SDL_malloc(capacity));
    if (!frame) return false;
    char* out = frame + kStartLen;
    size_t out_len = 0u;
    for (size_t i = 0u; i < len; ++i) {
        out[out_len++] = utf8[i];
        while (out_len >= 6u) {
            const char* tail = out + out_len - 6u;
            if (std::memcmp(tail, kStart, 6u) == 0 || std::memcmp(tail, kEnd, 6u) == 0 ||
                std::memcmp(tail, kC1Start, 6u) == 0 || std::memcmp(tail, kC1End, 6u) == 0) {
                out_len -= 6u;
            } else {
                break;
            }
        }
    }
    // Let the PTY queue accept or reject both markers and the payload together.
    std::memcpy(frame, kStart, kStartLen);
    std::memcpy(out + out_len, kEnd, kEndLen);
    const bool ok = inlay_terminal_write(term, frame, kStartLen + out_len + kEndLen);
    if (frame != stack_buf) SDL_free(frame);
    return ok;
}

INLAY_API bool inlay_terminal_is_running(const InlayTerminal* term) {
    if (!term || !term->pty) return false;
    return inlay_term::pty_is_running(term->pty);
}

INLAY_API bool inlay_terminal_has_exited(const InlayTerminal* term, int32_t* out_exit_code) {
    if (!term) return false;
    int32_t code = 0;
    if (term->pty && inlay_term::pty_has_exited(term->pty, &code)) {
        if (out_exit_code) *out_exit_code = code;
        return true;
    }
    if (term->last_pty_exited) {
        if (out_exit_code) *out_exit_code = term->last_pty_exit_code;
        return true;
    }
    return false;
}

INLAY_API void inlay_terminal_terminate(InlayTerminal* term) {
    if (!term || !term->pty) return;
    inlay_term::pty_terminate(term->pty);
    int32_t code = 0;
    if (inlay_term::pty_has_exited(term->pty, &code)) {
        term->last_pty_exited = true;
        term->last_pty_exit_code = code;
    }
}

INLAY_API bool inlay_terminal_resize(InlayTerminal* term, uint32_t columns, uint32_t rows) {
    if (!term) return false;
    const uint32_t new_cols = clamp_u32(columns ? columns : 80u, kMinCols, kMaxCols);
    const uint32_t new_rows = clamp_u32(rows ? rows : 24u, kMinRows, kMaxRows);
    if (new_cols == term->cols && new_rows == term->rows) return true;

    const uint32_t new_ring = term->scrollback_cap + new_rows;
    auto* new_main = static_cast<EtchTerminalCell*>(SDL_malloc(size_t(new_ring) * new_cols * sizeof(EtchTerminalCell)));
    auto* new_main_wrap = static_cast<uint8_t*>(SDL_calloc(new_ring, 1u));
    auto* new_alt = static_cast<EtchTerminalCell*>(SDL_malloc(size_t(new_rows) * new_cols * sizeof(EtchTerminalCell)));
    auto* new_alt_wrap = static_cast<uint8_t*>(SDL_calloc(new_rows, 1u));
    auto* new_tabs = static_cast<uint8_t*>(SDL_calloc(new_cols, 1u));
    if (!new_main || !new_main_wrap || !new_alt || !new_alt_wrap || !new_tabs) {
        SDL_free(new_main);
        SDL_free(new_main_wrap);
        SDL_free(new_alt);
        SDL_free(new_alt_wrap);
        SDL_free(new_tabs);
        return false;
    }

    const EtchTerminalColor def = {ETCH_TERMINAL_DEFAULT, 0u};
    std::fill_n(new_main, size_t(new_ring) * new_cols, blank_cell(def));
    std::fill_n(new_alt, size_t(new_rows) * new_cols, blank_cell(def));

    const uint32_t copy_cols = term->cols < new_cols ? term->cols : new_cols;
    // Preserve scrollback + active rows cleanly: on vertical shrink trim trailing rows
    // below cursor before pushing top rows into scrollback; on grow pull from scrollback.
    uint32_t kept_active = term->rows;
    if (new_rows < term->rows) {
        const uint32_t min_active = term->cursor_row + 1u;
        kept_active = new_rows >= min_active ? new_rows : min_active;
    }
    const uint32_t old_total = term->scrollback_count + kept_active;
    const uint32_t keep_total = old_total <= new_ring ? old_total : new_ring;
    const uint32_t old_oldest = (term->main_top + term->ring_rows - term->scrollback_count) % term->ring_rows;
    const uint32_t skip = old_total - keep_total;
    for (uint32_t i = 0u; i < keep_total; ++i) {
        const uint32_t src_r = (old_oldest + skip + i) % term->ring_rows;
        EtchTerminalCell* dst_row = new_main + size_t(i) * new_cols;
        std::swap_ranges(dst_row, dst_row + copy_cols, term->main_cells + size_t(src_r) * term->cols);
        if (dst_row[copy_cols - 1u].width == 2u) {
            replace_cell(dst_row[copy_cols - 1u], blank_cell(def));
        }
        new_main_wrap[i] = term->main_wrapped[src_r];
    }
    uint32_t new_main_top = 0u;
    uint32_t new_sb_count = 0u;
    uint32_t new_cursor_row = term->cursor_row;
    if (keep_total > new_rows) {
        new_sb_count = keep_total - new_rows;
        new_main_top = new_sb_count;
    }
    if (!term->alt_screen) {
        // Compute where the old cursor row landed inside [0..keep_total-1], then offset from new_main_top.
        const uint32_t old_cursor_abs = term->scrollback_count + term->cursor_row;
        const uint32_t shifted = old_cursor_abs >= skip ? (old_cursor_abs - skip) : 0u;
        new_cursor_row = shifted >= new_main_top ? (shifted - new_main_top) : 0u;
    }
    if (new_cursor_row >= new_rows) new_cursor_row = new_rows - 1u;

    // Copy alt screen top-aligned.
    const uint32_t copy_alt_rows = term->rows < new_rows ? term->rows : new_rows;
    for (uint32_t r = 0u; r < copy_alt_rows; ++r) {
        EtchTerminalCell* dst_row = new_alt + size_t(r) * new_cols;
        std::swap_ranges(dst_row, dst_row + copy_cols, term->alt_cells + size_t(r) * term->cols);
        if (dst_row[copy_cols - 1u].width == 2u) {
            replace_cell(dst_row[copy_cols - 1u], blank_cell(def));
        }
        new_alt_wrap[r] = term->alt_wrapped[r];
    }

    free_grid(term->main_cells, size_t(term->ring_rows) * term->cols);
    SDL_free(term->main_wrapped);
    free_grid(term->alt_cells, size_t(term->rows) * term->cols);
    SDL_free(term->alt_wrapped);
    SDL_free(term->tab_stops);
    SDL_free(term->view.cells);
    SDL_free(term->sync.cells);

    term->main_cells = new_main;
    term->main_wrapped = new_main_wrap;
    term->alt_cells = new_alt;
    term->alt_wrapped = new_alt_wrap;
    term->tab_stops = new_tabs;
    term->view = {};
    term->view_revision = 0u;
    term->sync = {};
    term->sync_deadline_ms = 0u;

    if (term->graphic.col + term->graphic.width > new_cols || (term->alt_screen && term->cursor_row >= new_rows)) {
        term->graphic.col = kMaxCols;
    }
    term->cols = new_cols;
    term->rows = new_rows;
    term->ring_rows = new_ring;
    term->main_top = new_main_top;
    term->scrollback_count = new_sb_count;
    if (term->viewport_offset > new_sb_count) term->viewport_offset = new_sb_count;
    term->scroll_top = 0u;
    term->scroll_bottom = new_rows - 1u;
    if (term->cursor_col >= new_cols) term->cursor_col = new_cols - 1u;
    term->cursor_row = new_cursor_row;
    term->pending_wrap = false;
    if (term->graphic.col < new_cols) advance_past_graphic(term);
    term->has_selection = false;
    reset_tab_stops(term);
    ++term->revision;

    if (term->pty) {
        inlay_term::pty_resize(term->pty, new_cols, new_rows);
    }
    return true;
}

INLAY_API void inlay_terminal_scroll(InlayTerminal* term, int32_t delta_lines) {
    if (!term || term->alt_screen || delta_lines == 0) return;
    int64_t next = int64_t(term->viewport_offset) + int64_t(delta_lines);
    if (next < 0) next = 0;
    if (next > int64_t(term->scrollback_count)) next = int64_t(term->scrollback_count);
    const uint32_t clamped = static_cast<uint32_t>(next);
    if (clamped != term->viewport_offset) {
        term->viewport_offset = clamped;
        ++term->revision;
    }
}

INLAY_API void inlay_terminal_scroll_to_bottom(InlayTerminal* term) {
    if (!term || term->viewport_offset == 0u) return;
    term->viewport_offset = 0u;
    ++term->revision;
}

INLAY_API void inlay_terminal_scroll_info(const InlayTerminal* term, InlayTerminalScrollInfo* out_info) {
    if (!out_info) return;
    *out_info = {};
    out_info->struct_size = uint32_t(sizeof(InlayTerminalScrollInfo));
    if (!term) return;
    out_info->scrollback_lines = term->alt_screen ? 0u : term->scrollback_count;
    out_info->scrollback_cap = term->scrollback_cap;
    out_info->viewport_offset = term->alt_screen ? 0u : term->viewport_offset;
    out_info->columns = term->cols;
    out_info->rows = term->rows;
}

INLAY_API uint64_t inlay_terminal_revision(const InlayTerminal* term) {
    return term ? term->revision : 0u;
}

INLAY_API void inlay_terminal_modes(const InlayTerminal* term, InlayTerminalModes* out_modes) {
    if (!out_modes) return;
    *out_modes = {};
    out_modes->struct_size = uint32_t(sizeof(InlayTerminalModes));
    if (!term) return;
    out_modes->app_cursor = term->mode_app_cursor;
    out_modes->bracketed_paste = term->mode_bracketed_paste;
    out_modes->mouse_reporting = term->mode_mouse_1000 || term->mode_mouse_1002 || term->mode_mouse_1003;
    out_modes->mouse_sgr = term->mode_mouse_sgr;
    out_modes->alt_screen = term->alt_screen;
    out_modes->cursor_visible = term->mode_cursor_visible;
    out_modes->synchronized_output = sync_active(term);
    out_modes->auto_wrap = term->mode_auto_wrap;
    out_modes->origin_mode = term->mode_origin;
    out_modes->cursor_shape = term->cursor_shape;
}

INLAY_API EtchStr inlay_terminal_title(const InlayTerminal* term) {
    if (!term || !term->title.data || term->title.len == 0u) return {nullptr, 0u, false};
    return {term->title.data, term->title.len, false};
}

INLAY_API EtchStr inlay_terminal_cwd(const InlayTerminal* term) {
    if (!term || !term->cwd.data || term->cwd.len == 0u) return {nullptr, 0u, false};
    return {term->cwd.data, term->cwd.len, false};
}

INLAY_API EtchStr inlay_terminal_hyperlink_uri(const InlayTerminal* term, uint32_t hyperlink_id) {
    if (!term || hyperlink_id == 0u || !term->hyperlinks) return {nullptr, 0u, false};
    for (uint32_t i = 0u; i < term->hyperlink_cap; ++i) {
        if (term->hyperlinks[i].id == hyperlink_id && term->hyperlinks[i].uri) {
            return {term->hyperlinks[i].uri, term->hyperlinks[i].len, false};
        }
    }
    return {nullptr, 0u, false};
}

INLAY_API uint32_t inlay_terminal_bell_count(const InlayTerminal* term) {
    return term ? term->bell_count : 0u;
}

INLAY_API void inlay_terminal_set_selection(InlayTerminal* term,
    int32_t start_col, int32_t start_row, int32_t end_col, int32_t end_row, bool block) {
    if (!term) return;
    term->has_selection = true;
    term->sel_start_col = start_col;
    term->sel_start_row = start_row;
    term->sel_end_col = end_col;
    term->sel_end_row = end_row;
    term->sel_block = block;
    ++term->revision;
}

INLAY_API void inlay_terminal_clear_selection(InlayTerminal* term) {
    if (!term || !term->has_selection) return;
    term->has_selection = false;
    ++term->revision;
}

INLAY_API size_t inlay_terminal_copy_selection(const InlayTerminal* term,
    int32_t start_col, int32_t start_row, int32_t end_col, int32_t end_row,
    bool block, char* out_buf, size_t out_cap) {
    if (!term || term->cols == 0u || term->rows == 0u) {
        if (out_buf && out_cap > 0u) out_buf[0] = '\0';
        return 0u;
    }
    normalize_selection(start_col, start_row, end_col, end_row, block, term->cols, term->rows);
    size_t written = 0u;
    size_t copied = 0u;
    const auto emit = [&](const char* s, size_t n) noexcept {
        if (out_buf && written + n < out_cap) {
            std::memcpy(out_buf + written, s, n);
            copied = written + n;
        }
        written += n;
    };

    for (int32_t r = start_row; r <= end_row; ++r) {
        bool wrapped = false;
        const EtchTerminalCell* row = viewport_row_ptr(term, uint32_t(r), &wrapped);
        int32_t c0 = block ? start_col : (r == start_row ? start_col : 0);
        int32_t c1 = block ? end_col : (r == end_row ? end_col : int32_t(term->cols) - 1);
        // If selection starts on trailing continuation cell of a wide char, include leading cell.
        if (c0 > 0 && row[c0].width == 0u) --c0;
        // Trim trailing default spaces on non-wrapped rows (or on the final selected row / block rows).
        const bool join_next = (!block && r < end_row && wrapped);
        int32_t effective_end = c1;
        if (!join_next) {
            while (effective_end >= c0) {
                const EtchTerminalCell& cell = row[effective_end];
                if (cell.grapheme_len || (cell.width != 0u && cell.codepoint != ' ' && cell.codepoint != 0u)) break;
                --effective_end;
            }
        }
        for (int32_t c = c0; c <= effective_end; ++c) {
            const EtchTerminalCell& cell = row[c];
            if (cell.width == 0u) continue;
            char scalar[4];
            const EtchStr text = cell_text(cell, scalar);
            emit(text.chars, text.length);
        }
        if (r < end_row && !join_next) {
            const char nl = '\n';
            emit(&nl, 1u);
        }
    }
    if (out_buf && out_cap > 0u) out_buf[copied] = '\0';
    return written;
}

INLAY_API uint32_t inlay_terminal_search_viewport(const InlayTerminal* term,
    EtchStr needle, bool case_sensitive, uint32_t active_index,
    EtchTerminalSearchMatch* out_matches, uint32_t max_matches) {
    if (!term || !needle.chars || needle.length == 0u || term->cols == 0u || term->rows == 0u) return 0u;

    size_t row_cap = 0u;
    for (uint32_t r = 0u; r < term->rows; ++r) {
        const auto* row = viewport_row_ptr(term, r, nullptr);
        size_t bytes = 0u;
        for (uint32_t c = 0u; c < term->cols; ++c) bytes += row[c].grapheme_len ? row[c].grapheme_len : 4u;
        row_cap = std::max(row_cap, bytes);
    }
    auto* row_utf8 = static_cast<char*>(SDL_malloc(row_cap));
    auto* byte_col = static_cast<uint32_t*>(SDL_malloc(row_cap * sizeof(uint32_t)));
    if (!row_utf8 || !byte_col) {
        SDL_free(row_utf8);
        SDL_free(byte_col);
        return 0u;
    }

    uint32_t total = 0u;
    for (uint32_t r = 0u; r < term->rows; ++r) {
        const EtchTerminalCell* row = viewport_row_ptr(term, r, nullptr);
        uint32_t rlen = 0u;
        for (uint32_t c = 0u; c < term->cols; ++c) {
            if (row[c].width == 0u) continue;
            char scalar[4];
            const EtchStr text = cell_text(row[c], scalar);
            for (uint32_t b = 0u; b < text.length; ++b) {
                row_utf8[rlen] = text.chars[b];
                byte_col[rlen] = c;
                ++rlen;
            }
        }
        if (rlen < needle.length) continue;
        for (uint32_t pos = 0u; pos + needle.length <= rlen; ) {
            bool match = true;
            for (uint32_t k = 0u; k < needle.length; ++k) {
                const char a = case_sensitive ? row_utf8[pos + k] : ascii_lower(row_utf8[pos + k]);
                const char b = case_sensitive ? needle.chars[k] : ascii_lower(needle.chars[k]);
                if (a != b) { match = false; break; }
            }
            if (match) {
                const uint32_t start_c = byte_col[pos];
                const uint32_t end_cell_c = byte_col[pos + needle.length - 1u];
                const uint32_t end_c = end_cell_c + (row[end_cell_c].width == 2u ? 2u : 1u);
                if (out_matches && total < max_matches) {
                    out_matches[total] = {r, start_c, end_c <= term->cols ? end_c : term->cols, total == active_index};
                }
                ++total;
                pos += needle.length;
            } else {
                ++pos;
            }
        }
    }

    SDL_free(row_utf8);
    SDL_free(byte_col);
    return total;
}

INLAY_API bool inlay_terminal_snapshot(const InlayTerminal* term, InlayTerminalSnapshot* out_snapshot) {
    if (!term || !out_snapshot) return false;
    *out_snapshot = inlay_terminal_snapshot_default();

    if (sync_active(term)) {
        out_snapshot->cells = term->sync.cells;
        out_snapshot->cell_count = size_t(term->cols) * term->rows;
        out_snapshot->columns = term->cols;
        out_snapshot->rows = term->rows;
        out_snapshot->first_row = 0u;
        out_snapshot->cursor_column = term->sync_cursor_col;
        out_snapshot->cursor_row = term->sync_cursor_row;
        out_snapshot->cursor_shape = term->sync_cursor_shape;
        out_snapshot->cursor_visible = term->sync_cursor_visible;
    } else if (term->alt_screen) {
        out_snapshot->cells = term->alt_cells;
        out_snapshot->cell_count = size_t(term->cols) * size_t(term->rows);
        out_snapshot->columns = term->cols;
        out_snapshot->rows = term->rows;
        out_snapshot->first_row = 0u;
        out_snapshot->cursor_column = int32_t(term->cursor_col);
        out_snapshot->cursor_row = int32_t(term->cursor_row);
        out_snapshot->cursor_shape = term->cursor_shape;
        out_snapshot->cursor_visible = term->mode_cursor_visible;
    } else {
        const uint32_t start_row = (term->main_top + term->ring_rows - term->viewport_offset) % term->ring_rows;
        const size_t total_cells = size_t(term->cols) * size_t(term->rows);
        if (start_row + term->rows <= term->ring_rows) {
            out_snapshot->cells = term->main_cells + size_t(start_row) * size_t(term->cols);
        } else {
            auto* mt = const_cast<InlayTerminal*>(term);
            if (!mt->view.cells || mt->view_revision != term->revision || mt->view_first_row != start_row) {
                if (!copy_viewport(term, mt->view)) return false;
                mt->view_revision = term->revision;
                mt->view_first_row = start_row;
            }
            out_snapshot->cells = mt->view.cells;
        }
        out_snapshot->cell_count = total_cells;
        out_snapshot->columns = term->cols;
        out_snapshot->rows = term->rows;
        out_snapshot->first_row = 0u;
        const int32_t vis_row = int32_t(term->cursor_row) + int32_t(term->viewport_offset);
        const bool on_screen = vis_row >= 0 && vis_row < int32_t(term->rows);
        out_snapshot->cursor_column = on_screen ? int32_t(term->cursor_col) : -1;
        out_snapshot->cursor_row = on_screen ? vis_row : -1;
        out_snapshot->cursor_shape = term->cursor_shape;
        out_snapshot->cursor_visible = term->mode_cursor_visible && on_screen;
    }

    if (term->has_selection) {
        out_snapshot->selection_start_col = term->sel_start_col;
        out_snapshot->selection_start_row = term->sel_start_row;
        out_snapshot->selection_end_col = term->sel_end_col;
        out_snapshot->selection_end_row = term->sel_end_row;
        out_snapshot->selection_block = term->sel_block;
    }
    out_snapshot->revision = term->revision;
    return true;
}

INLAY_API bool inlay_terminal_bind(InlaySurface* surface, EtchStr name, InlayTerminal* term) {
    if (!surface) return false;
    return inlay_surface_bind_terminal(surface, name, term ? surface_terminal_read_cb : nullptr, term);
}

} // extern "C"
