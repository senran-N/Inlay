#ifndef INLAY_TERMINAL_C_H
#define INLAY_TERMINAL_C_H
#include <inlay/inlay_c.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct InlayTerminal InlayTerminal;

/* Optional response callback for VT device-status queries (e.g., DSR CSI 6 n,
   DA1 CSI c) when running without an attached OS PTY. When a PTY is attached
   and write_fn is NULL, VT query responses are written straight to PTY stdin. */
typedef void (*InlayTerminalWriteFn)(const char* data, size_t len, void* user_data);

typedef struct InlayTerminalDesc {
    uint32_t struct_size;
    uint32_t columns;           /* Default: 80  (clamped to [2, 1024]) */
    uint32_t rows;              /* Default: 24  (clamped to [1, 512]) */
    uint32_t scrollback_lines;  /* Default: 2000 (clamped to [0, 100000]) */
    uint32_t max_hyperlinks;    /* Default: 512  (bounded OSC 8 URI table) */
    InlayTerminalWriteFn write_fn;
    void* write_user_data;
} InlayTerminalDesc;

typedef struct InlayTerminalEnv {
    EtchStr key;
    EtchStr value;
} InlayTerminalEnv;

typedef struct InlayTerminalSpawnDesc {
    uint32_t struct_size;
    EtchStr program;            /* UTF-8 executable or shell name; empty = default OS shell */
    const EtchStr* args;        /* Optional argv[1..arg_count] (program is argv[0]) */
    uint32_t arg_count;
    EtchStr cwd;                /* Optional UTF-8 working directory; empty = inherit */
    const InlayTerminalEnv* env;/* Optional KEY=VALUE overrides */
    uint32_t env_count;
} InlayTerminalSpawnDesc;

typedef struct InlayTerminalModes {
    uint32_t struct_size;
    bool app_cursor;            /* DECCKM (CSI ? 1 h/l) */
    bool bracketed_paste;       /* Mode 2004 (CSI ? 2004 h/l) */
    bool mouse_reporting;       /* Any of modes 1000/1002/1003 active */
    bool mouse_sgr;             /* Mode 1006 (SGR extended mouse reporting) */
    bool alt_screen;            /* Modes 47 / 1047 / 1049 active */
    bool cursor_visible;        /* DECTCEM (CSI ? 25 h/l) */
    bool synchronized_output;   /* Mode 2026 (CSI ? 2026 h/l) */
    bool auto_wrap;             /* DECAWM (CSI ? 7 h/l) */
    bool origin_mode;           /* DECOM (CSI ? 6 h/l) */
    EtchTerminalCursorShape cursor_shape;
} InlayTerminalModes;

typedef struct InlayTerminalScrollInfo {
    uint32_t struct_size;
    uint32_t scrollback_lines;  /* Historical lines currently available above active screen */
    uint32_t scrollback_cap;    /* Configured scrollback ring capacity */
    uint32_t viewport_offset;   /* Lines scrolled up from live bottom (0 = live bottom) */
    uint32_t columns;
    uint32_t rows;
} InlayTerminalScrollInfo;

INLAY_API InlayTerminalDesc inlay_terminal_desc_default(void);
INLAY_API InlayTerminalSpawnDesc inlay_terminal_spawn_desc_default(void);

/* Lifecycle (each InlayTerminal instance is single-threaded; independent instances may run on separate threads). */
INLAY_API InlayTerminal* inlay_terminal_create(const InlayTerminalDesc* desc);
INLAY_API void inlay_terminal_destroy(InlayTerminal* term);
INLAY_API void inlay_terminal_reset(InlayTerminal* term);

/* Headless VT100/xterm stream parser (works with or without an attached PTY). */
INLAY_API void inlay_terminal_feed(InlayTerminal* term, const char* bytes, size_t len);

/* Native OS PTY backend (Windows ConPTY / POSIX PTY on macOS & Linux). */
INLAY_API bool inlay_terminal_pty_supported(void);
INLAY_API bool inlay_terminal_spawn(InlayTerminal* term, const InlayTerminalSpawnDesc* desc);
/* Non-blocking drain of PTY output into the VT parser. Returns bytes read. */
INLAY_API size_t inlay_terminal_poll(InlayTerminal* term);
/* Write raw UTF-8 / VT input bytes to PTY stdin (or write_fn when headless). */
INLAY_API bool inlay_terminal_write(InlayTerminal* term, const char* bytes, size_t len);
/* Send pasted UTF-8 text, wrapping in ESC[200~ / ESC[201~ when bracketed paste is active. */
INLAY_API bool inlay_terminal_paste(InlayTerminal* term, const char* utf8, size_t len);
INLAY_API bool inlay_terminal_is_running(const InlayTerminal* term);
INLAY_API bool inlay_terminal_has_exited(const InlayTerminal* term, int32_t* out_exit_code);
INLAY_API void inlay_terminal_terminate(InlayTerminal* term);

/* Geometry, scrollback & revision */
INLAY_API bool inlay_terminal_resize(InlayTerminal* term, uint32_t columns, uint32_t rows);
INLAY_API void inlay_terminal_scroll(InlayTerminal* term, int32_t delta_lines);
INLAY_API void inlay_terminal_scroll_to_bottom(InlayTerminal* term);
INLAY_API void inlay_terminal_scroll_info(const InlayTerminal* term, InlayTerminalScrollInfo* out_info);
INLAY_API uint64_t inlay_terminal_revision(const InlayTerminal* term);

/* Metadata queries */
INLAY_API void inlay_terminal_modes(const InlayTerminal* term, InlayTerminalModes* out_modes);
INLAY_API EtchStr inlay_terminal_title(const InlayTerminal* term);
INLAY_API EtchStr inlay_terminal_cwd(const InlayTerminal* term);
INLAY_API EtchStr inlay_terminal_hyperlink_uri(const InlayTerminal* term, uint32_t hyperlink_id);
INLAY_API uint32_t inlay_terminal_bell_count(const InlayTerminal* term);

/* Viewport selection & search (coordinates are viewport-relative [0..cols-1, 0..rows-1]). */
INLAY_API void inlay_terminal_set_selection(InlayTerminal* term,
    int32_t start_col, int32_t start_row, int32_t end_col, int32_t end_row, bool block);
INLAY_API void inlay_terminal_clear_selection(InlayTerminal* term);
/* Copies selected viewport text as UTF-8 into out_buf (NUL-terminated when out_cap > 0).
   Returns required byte length (excluding NUL). Pass out_buf=NULL, out_cap=0 to measure. */
INLAY_API size_t inlay_terminal_copy_selection(const InlayTerminal* term,
    int32_t start_col, int32_t start_row, int32_t end_col, int32_t end_row,
    bool block, char* out_buf, size_t out_cap);
/* Searches currently visible viewport rows for UTF-8 substring needle.
   Returns total matches found (writes up to max_matches into out_matches). */
INLAY_API uint32_t inlay_terminal_search_viewport(const InlayTerminal* term,
    EtchStr needle, bool case_sensitive, uint32_t active_index,
    EtchTerminalSearchMatch* out_matches, uint32_t max_matches);

/* Zero-copy snapshot & direct InlaySurface binding for <Terminal buffer="name" />. */
INLAY_API bool inlay_terminal_snapshot(const InlayTerminal* term, InlayTerminalSnapshot* out_snapshot);
INLAY_API bool inlay_terminal_bind(InlaySurface* surface, EtchStr name, InlayTerminal* term);

#ifdef __cplusplus
}
#endif
#endif
