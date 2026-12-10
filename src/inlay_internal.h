#pragma once
#include <inlay/inlay_c.h>
#include <SDL3/SDL_stdinc.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

inline bool inlay_is_dark_theme(const EtchTheme& theme) noexcept {
 return (uint32_t(theme.bg_canvas.r) * 299u + uint32_t(theme.bg_canvas.g) * 587u + uint32_t(theme.bg_canvas.b) * 114u) < 128000u;
}

template <typename T>
inline bool inlay_grow_pod(T*& ptr, uint32_t& cap, uint32_t needed,
                           uint32_t init_cap, uint32_t hard_cap) noexcept {
 if (needed <= cap) return true;
 if (needed > hard_cap) return false;
 uint32_t next = cap ? cap : (init_cap ? init_cap : 16u);
 if (next > hard_cap) next = hard_cap;
 while (next < needed) {
  next = (next > hard_cap / 2u) ? hard_cap : (next * 2u);
 }
 if (size_t(next) > SIZE_MAX / sizeof(T)) return false;
 void* mem = SDL_realloc(ptr, size_t(next) * sizeof(T));
 if (!mem) return false;
 ptr = static_cast<T*>(mem);
 cap = next;
 return true;
}

inline uint32_t inlay_fnv1a_32(const void* data, size_t len,
                               uint32_t seed = 2166136261u) noexcept {
 uint32_t h = seed;
 const auto* p = static_cast<const uint8_t*>(data);
 for (size_t i = 0; i < len; ++i)
  h = (h ^ uint32_t(p[i])) * 16777619u;
 return h;
}

inline uint64_t inlay_fnv1a_64(const void* data, size_t len,
                               uint64_t seed = 14695981039346656037ull) noexcept {
 uint64_t h = seed;
 const auto* p = static_cast<const uint8_t*>(data);
 for (size_t i = 0; i < len; ++i)
  h = (h ^ uint64_t(p[i])) * 1099511628211ull;
 return h;
}

inline int inlay_hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline bool inlay_json_read_hex4(const char* src, uint32_t len, uint32_t& pos,
                                 uint32_t& value) noexcept {
    if (len - pos < 4u) return false;
    uint32_t result = 0u;
    for (uint32_t i = 0u; i < 4u; ++i) {
        const int digit = inlay_hex_digit(src[pos + i]);
        if (digit < 0) return false;
        result = (result << 4) | static_cast<uint32_t>(digit);
    }
    pos += 4u;
    value = result;
    return true;
}

inline uint32_t inlay_json_decode_escape(const char* src, uint32_t len, uint32_t& pos,
                                         char out[4]) noexcept {
    if (pos >= len) return 0u;
    switch (src[pos++]) {
        case '"':  out[0] = '"';  return 1u;
        case '\\': out[0] = '\\'; return 1u;
        case '/':  out[0] = '/';  return 1u;
        case 'b':  out[0] = '\b'; return 1u;
        case 'f':  out[0] = '\f'; return 1u;
        case 'n':  out[0] = '\n'; return 1u;
        case 'r':  out[0] = '\r'; return 1u;
        case 't':  out[0] = '\t'; return 1u;
        case 'u': {
            uint32_t codepoint = 0u;
            if (!inlay_json_read_hex4(src, len, pos, codepoint)) return 0u;
            if (codepoint >= 0xD800u && codepoint <= 0xDBFFu) {
                if (len - pos < 2u || src[pos] != '\\' || src[pos + 1u] != 'u') return 0u;
                pos += 2u;
                uint32_t low = 0u;
                if (!inlay_json_read_hex4(src, len, pos, low) || low < 0xDC00u || low > 0xDFFFu) return 0u;
                codepoint = 0x10000u + (((codepoint - 0xD800u) << 10) | (low - 0xDC00u));
            } else if (codepoint >= 0xDC00u && codepoint <= 0xDFFFu) {
                return 0u;
            }
            return static_cast<uint32_t>(SDL_UCS4ToUTF8(codepoint, out) - out);
        }
        default:
            return 0u;
    }
}

inline uint32_t inlay_utf8_next(const char* s, size_t len, size_t* io_pos) noexcept {
 const size_t pos = *io_pos;
 if (pos >= len) return 0u;
 const uint8_t b0 = static_cast<uint8_t>(s[pos]);
 if (b0 < 0x80u) {
  *io_pos = pos + 1u;
  return b0;
 }
 uint32_t n = 0u, cp = 0u, min_cp = 0u;
 if (b0 >= 0xC2u && b0 <= 0xDFu) {
  n = 2u; cp = b0 & 0x1Fu; min_cp = 0x80u;
 } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
  n = 3u; cp = b0 & 0x0Fu; min_cp = 0x800u;
 } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
  n = 4u; cp = b0 & 0x07u; min_cp = 0x10000u;
 } else {
  *io_pos = pos + 1u;
  return 0xFFFDu;
 }
 if (pos + n > len) {
  *io_pos = pos + 1u;
  return 0xFFFDu;
 }
 for (uint32_t i = 1u; i < n; ++i) {
  const uint8_t bx = static_cast<uint8_t>(s[pos + i]);
  if ((bx & 0xC0u) != 0x80u) {
   *io_pos = pos + 1u;
   return 0xFFFDu;
  }
  cp = (cp << 6) | uint32_t(bx & 0x3Fu);
 }
 if (cp < min_cp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
  *io_pos = pos + 1u;
  return 0xFFFDu;
 }
 *io_pos = pos + n;
 return cp;
}

inline bool inlay_is_valid_utf8(const char* s, uint32_t len) noexcept {
 size_t pos = 0u;
 while (pos < len) {
  const size_t before = pos;
  const uint32_t cp = inlay_utf8_next(s, len, &pos);
  if (cp == 0xFFFDu && pos - before == 1u) return false;
 }
 return true;
}

struct InlayArenaChunk {
 InlayArenaChunk* next;
 size_t used;
 size_t cap;
 size_t reserved;
 uint8_t data[16];
};

struct InlayHeapArena {
 InlayArenaChunk* head = nullptr;
 void* alloc(size_t bytes, size_t align, size_t pad = 2048u, size_t min_cap = 8192u) noexcept {
  if (align < 1u) align = 1u;
  if (bytes == 0u) bytes = 1u;
  if (head) {
   const size_t cur = (head->used + align - 1u) & ~(align - 1u);
   if (cur + bytes <= head->cap) {
    head->used = cur + bytes;
    return head->data + cur;
   }
  }
  const size_t need = bytes + align + pad;
  const size_t chunk_cap = need > min_cap ? need : min_cap;
  auto* c = static_cast<InlayArenaChunk*>(SDL_malloc(offsetof(InlayArenaChunk, data) + chunk_cap));
  if (!c) return nullptr;
  c->next = head;
  c->used = 0u;
  c->cap = chunk_cap;
  head = c;
  const size_t cur = (c->used + align - 1u) & ~(align - 1u);
  c->used = cur + bytes;
  return c->data + cur;
 }
 void destroy() noexcept {
  while (head) {
   InlayArenaChunk* nx = head->next;
   SDL_free(head);
   head = nx;
  }
 }
};

struct InlayTextBuf {
 char* buf = nullptr;
 uint32_t cap = 0u;
 uint32_t len = 0u;

 void write_char(char c) noexcept {
  if (buf && cap > 1u && len < cap - 1u) buf[len] = c;
  ++len;
 }
 void write(const char* s, uint32_t n) noexcept {
  if (!n) return;
  if (buf && cap > 1u && len < cap - 1u) {
   const uint32_t avail = (cap - 1u) - len;
   const uint32_t cp = n < avail ? n : avail;
   if (cp > 0u) std::memcpy(buf + len, s, cp);
  }
  len += n;
 }
 void write_lit(const char* lit) noexcept {
  write(lit, static_cast<uint32_t>(std::strlen(lit)));
 }
 void write_num(float v) noexcept {
  char tmp[32];
  const int n = std::snprintf(tmp, sizeof(tmp), "%.2f", std::isfinite(v) ? v : 0.0f);
  if (n <= 0) return;
  uint32_t l = static_cast<uint32_t>(n);
  while (l > 1u && tmp[l - 1u] == '0') --l;
  if (l > 1u && tmp[l - 1u] == '.') --l;
  write(tmp, l);
 }
 void write_escaped(const char* s, uint32_t n) noexcept {
  uint32_t run = 0u;
  for (uint32_t i = 0u; i < n; ++i) {
   const char* rep = nullptr;
   switch (s[i]) {
    case '&': rep = "&amp;"; break;
    case '<': rep = "&lt;"; break;
    case '>': rep = "&gt;"; break;
    case '"': rep = "&quot;"; break;
    default: break;
   }
   if (rep) {
    if (i > run) write(s + run, i - run);
    write_lit(rep);
    run = i + 1u;
   }
  }
  if (n > run) write(s + run, n - run);
 }
 uint32_t finish() noexcept {
  if (buf && cap > 0u) {
   uint32_t w = len < cap - 1u ? len : cap - 1u;
   if (len >= cap && w > 0u) {
    uint32_t start = w - 1u;
    while (start > 0u && (static_cast<uint8_t>(buf[start]) & 0xC0u) == 0x80u) {
     --start;
    }
    const uint8_t lead = static_cast<uint8_t>(buf[start]);
    uint32_t need = 1u;
    if ((lead & 0x80u) == 0x00u) need = 1u;
    else if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    else need = 0u;
    if (need == 0u || (w - start) < need) {
     w = start;
    }
   }
   buf[w] = '\0';
  }
  return len;
 }
};

struct InlayJsonScanner {
 const char* src = nullptr;
 uint32_t len = 0u;
 uint32_t pos = 0u;

 void skip_ws() noexcept {
  while (pos < len) {
   const char c = src[pos];
   if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
   else break;
  }
 }
 bool peek(char* out) noexcept {
  skip_ws();
  if (pos >= len) return false;
  *out = src[pos];
  return true;
 }
 bool consume(char expected) noexcept {
  skip_ws();
  if (pos >= len || src[pos] != expected) return false;
  ++pos;
  return true;
 }
 bool parse_string_buf(char* out, uint32_t cap, uint32_t* out_len, bool* out_truncated) noexcept {
  if (!consume('"')) return false;
  uint32_t n = 0u;
  bool trunc = false;
  while (pos < len) {
   const uint8_t ch = static_cast<uint8_t>(src[pos]);
   if (ch < 0x20u) return false;
   if (ch == '"') {
    ++pos;
    if (out && cap > 0u) out[n < cap ? n : cap - 1u] = '\0';
    if (out_len) *out_len = n;
    if (out_truncated) *out_truncated = trunc;
    return true;
   }
   if (ch == '\\') {
    ++pos;
    char esc[4] = {};
    const uint32_t esc_n = inlay_json_decode_escape(src, len, pos, esc);
    if (esc_n == 0u) return false;
    for (uint32_t i = 0u; i < esc_n; ++i) {
     if (out && n + 1u < cap) out[n++] = esc[i];
     else trunc = true;
    }
    continue;
   }
   if (out && n + 1u < cap) out[n++] = static_cast<char>(ch);
   else trunc = true;
   ++pos;
  }
  return false;
 }
 bool parse_number(double* out) noexcept {
  skip_ws();
  const uint32_t start = pos;
  if (pos < len && src[pos] == '-') ++pos;
  if (pos >= len || src[pos] < '0' || src[pos] > '9') return false;
  if (src[pos] == '0') {
   ++pos;
   if (pos < len && src[pos] >= '0' && src[pos] <= '9') return false;
  } else {
   while (pos < len && src[pos] >= '0' && src[pos] <= '9') ++pos;
  }
  if (pos < len && src[pos] == '.') {
   ++pos;
   if (pos >= len || src[pos] < '0' || src[pos] > '9') return false;
   while (pos < len && src[pos] >= '0' && src[pos] <= '9') ++pos;
  }
  if (pos < len && (src[pos] == 'e' || src[pos] == 'E')) {
   ++pos;
   if (pos < len && (src[pos] == '+' || src[pos] == '-')) ++pos;
   if (pos >= len || src[pos] < '0' || src[pos] > '9') return false;
   while (pos < len && src[pos] >= '0' && src[pos] <= '9') ++pos;
  }
  const uint32_t n = pos - start;
  if (n == 0u || n >= 128u) return false;
  char tmp[128] = {};
  std::memcpy(tmp, src + start, n);
  char* end = nullptr;
  const double v = std::strtod(tmp, &end);
  if (end != tmp + n || !std::isfinite(v)) return false;
  if (out) *out = v;
  return true;
 }
 bool skip_value_bounded(uint32_t depth, uint32_t max_depth) noexcept {
  if (depth > max_depth) return false;
  char c = '\0';
  if (!peek(&c)) return false;
  if (c == '"') return parse_string_buf(nullptr, 0u, nullptr, nullptr);
  if (c == '{') {
   ++pos;
   if (peek(&c) && c == '}') { ++pos; return true; }
   for (;;) {
    if (!parse_string_buf(nullptr, 0u, nullptr, nullptr) ||
        !consume(':') || !skip_value_bounded(depth + 1u, max_depth)) {
     return false;
    }
    if (!peek(&c)) return false;
    if (c == ',') { ++pos; continue; }
    if (c == '}') { ++pos; return true; }
    return false;
   }
  }
  if (c == '[') {
   ++pos;
   if (peek(&c) && c == ']') { ++pos; return true; }
   for (;;) {
    if (!skip_value_bounded(depth + 1u, max_depth)) return false;
    if (!peek(&c)) return false;
    if (c == ',') { ++pos; continue; }
    if (c == ']') { ++pos; return true; }
    return false;
   }
  }
  if (c == 't') {
   if (pos + 4u > len || std::memcmp(src + pos, "true", 4u) != 0) return false;
   pos += 4u;
   return true;
  }
  if (c == 'f') {
   if (pos + 5u > len || std::memcmp(src + pos, "false", 5u) != 0) return false;
   pos += 5u;
   return true;
  }
  if (c == 'n') {
   if (pos + 4u > len || std::memcmp(src + pos, "null", 4u) != 0) return false;
   pos += 4u;
   return true;
  }
  return parse_number(nullptr);
 }
};

template <typename T>
inline bool inlay_read_abi_struct(const T* input, T* out) noexcept {
 if(!input || !out)return false;
 const uint32_t sz=input->struct_size;
 if(sz==0u || sz==uint32_t(sizeof(T))) {
  *out=*input;
  out->struct_size=uint32_t(sizeof(T));
  return true;
 }
 if(sz<uint32_t(sizeof(uint32_t)) || sz>uint32_t(sizeof(T)))return false;
 std::memcpy(out,input,sz);
 out->struct_size=uint32_t(sizeof(T));
 return true;
}

enum InlayAstKind : uint8_t {
 InlayAstDoc=0,
 InlayAstQuote,
 InlayAstAlert,
 InlayAstUl,
 InlayAstOl,
 InlayAstLi,
 InlayAstHeading,
 InlayAstParagraph,
 InlayAstCode,
 InlayAstTable,
 InlayAstThematicBreak,
 InlayAstDetails,
 InlayAstMathBlock,
 InlayAstImage,
 InlayAstFootnote
};

struct InlayAstNode {
 InlayAstKind kind;
 uint8_t alert_kind;
 uint8_t flags;
 uint8_t pad;
 int32_t parent;
 int32_t first_child;
 int32_t next_sibling;
 uint16_t depth;
 uint16_t quote_depth;
 uint16_t list_depth;
 uint16_t level;
 uint32_t ordinal;
 uint32_t block_index;
 uint32_t src_offset,src_length;
 uint32_t task_mark_offset;
};

struct InlayListItemMeta {
 uint32_t line_offset,line_length;
 uint32_t content_offset,content_length;
 uint32_t ordinal;
 uint32_t task_mark_offset;
 int32_t ast_index;
 uint16_t list_depth;
 uint8_t ordered,is_task,checked,pad;
};

struct InlayRefDef {
 uint32_t norm_label_off,norm_label_len; /* in doc->ast_text */
 uint32_t url_off,url_len;               /* in doc->source */
 uint64_t norm_hash;
};

struct InlayBlockMeta {
 int32_t ast_index;
 uint32_t list_item_first,list_item_count;
 uint32_t pool_offset,pool_length;       /* in doc->ast_text when INLAY_BLOCK_FLAG_SYNTHETIC */
};

struct InlayRow {
 uint32_t block,offset,length,block_first_row,table_columns;
 uint32_t code_start_line;
 uint32_t doc_text_offset,doc_text_length;
 uint32_t list_item_index;               /* UINT32_MAX if none */
 float estimate,last_scroll_x,code_min_width;
 uint8_t code_lex_state,code_gutter_px;
 bool first,zebra,separator,last_in_block,is_custom_fence;
 InlayBlockKind kind;
 uint32_t height_revision = 0u;
};

enum InlayInlineStyle : uint32_t {
 InlayInlineCode=1u<<0, InlayInlineLink=1u<<1, InlayInlineMath=1u<<2,
 InlayInlineBold=1u<<3, InlayInlineEmphasis=1u<<4, InlayInlineStrike=1u<<5,
 InlayInlineHighlight=1u<<6, InlayInlineFootnote=1u<<7, InlayInlineImage=1u<<8,
 InlayInlineKbd=1u<<9, InlayInlineSub=1u<<10, InlayInlineSup=1u<<11,
 InlayInlineUnderline=1u<<12, InlayInlineBreak=1u<<13
};

struct InlayInline {uint32_t offset,length,url_offset,url_length,flags;};

inline bool inlay_table_rule(const char* text,uint32_t length) noexcept {
 if(length && text[length-1]=='\n')--length;
 uint32_t dashes=0;bool pipe=false;
 for(uint32_t i=0;i<length;++i) {
  const char c=text[i];
  if(c=='-')++dashes;
  else if(c=='|')pipe=true;
  else if(c!=':' && c!=' ' && c!='\t' && c!='\r')return false;
 }
 return pipe && dashes>=3;
}

struct InlayDetails {uint32_t summary,summary_end,body,end;};
struct InlayTableCols {uint32_t header_row,columns;float total_width;float widths[32];};

struct InlaySelSegment {
 uint32_t element_id;
 uint32_t row_index;
 uint32_t block_index;
 uint32_t doc_start,doc_len;
 uint16_t font_id;
 uint16_t pad;
 float font_size;
 float line_height;
 bool wrap;
};

struct InlayCodeTail {
 uint32_t source_end,block,row,first_row;
 uint32_t longest_offset,longest_length;
 uint32_t plain_len,plain_block;
 double height;
};

struct InlayDocViewInteraction {
 EtchStr find_query;
 uint64_t find_hash;
 bool track_selection;
 bool find_changed;
 bool selection_changed;
 uint32_t find_count;
 InlayDocSelection selection;
 EtchStr clicked_text;
};

struct InlayFindProgress {
 uint32_t count,first,next;
};

struct InlayFindState {
 uint64_t hash;
 InlayFindProgress prefix;
 uint32_t prefix_bytes,count,first;
 bool dirty,owns_selection;
};

InlayDocResult inlay_doc_view_interactive(InlayDoc*, const InlayDocViewDesc*, InlayDocViewInteraction*) noexcept;

struct InlayMeasure {
 InlayDoc* doc;
 uint32_t id;
 float width,font;
 InlayDocViewDesc view;
 InlayDocStyle style;
 double total_height;
 uint32_t revision;
 bool layout_settled;
 bool reveal_pending;
 uint32_t reveal_revision,reveal_offset;
 EtchAlignY reveal_align;
 InlayRow* rows;
 float* heights;
 uint32_t count,capacity,frozen_count;
 uint32_t frozen_rows,frozen_plain_len,frozen_plain_block,projected_source_size;
 double frozen_height;
 InlayCodeTail code_tail;
 InlayDetails* details;
 bool* open;
 bool* code_wrap;
 float* code_scroll_x;
 bool* diagram_full_scale;
 float* diagram_zoom;
 uint64_t* copied_until_ms;
 uint32_t open_capacity;
 InlayTableCols* table_cols;
 uint32_t table_cols_count,table_cols_capacity;
 char* plain_text;
 uint32_t plain_len,plain_cap;
 InlaySelSegment* vis_segs;
 uint32_t vis_seg_count,vis_seg_cap;
 uint32_t* vis_row_ids;
 uint32_t vis_row_count,vis_row_cap;
 uint32_t* vis_ctrl_ids;
 uint32_t vis_ctrl_count,vis_ctrl_cap;
 EtchStr last_clicked_text;
 uint32_t* vis_span_ids;
 uint32_t vis_span_count,vis_span_cap;
 InlayFindState find;
 InlayDocSelection reported_selection;
 bool doc_sel_active,doc_sel_dragging,doc_sel_pending_span,doc_sel_sync_needed;
 uint32_t doc_sel_anchor,doc_sel_focus,doc_sel_drag_active_id,doc_sel_last_active;
 EtchVec2 doc_sel_press_pos;
 InlayInline* tokens;
 uint32_t token_count,token_capacity,parsed_tail;
};

enum InlayUiStringId : uint8_t {
 InlayUiStrCopy = 0,
 InlayUiStrCopied,
 InlayUiStrSelectPlaceholder,
 InlayUiStrMenuLabel,
 InlayUiStrBackLabel,
 InlayUiStrPrevLabel,
 InlayUiStrNextLabel,
 InlayUiStrFieldRequired,
 InlayUiStrFieldTooShort,
 InlayUiStrFieldTooLong,
 InlayUiStrFormValidationFailed,
 InlayUiStrNoResults,
 InlayUiStrSearchPlaceholder,
 InlayUiStrCloseLabel,
 InlayUiStrCount
};

struct InlayUiStringsStorage {
 char* buf;
 uint32_t offsets[InlayUiStrCount];
 uint32_t lengths[InlayUiStrCount];
};

inline EtchStr inlay_ui_string_get(const InlayUiStringsStorage& st, InlayUiStringId id, EtchStr fallback) noexcept {
 const uint8_t idx = static_cast<uint8_t>(id);
 if (idx < InlayUiStrCount && st.buf && st.lengths[idx] > 0u) {
  return EtchStr{st.buf + st.offsets[idx], st.lengths[idx], false};
 }
 return fallback;
}

void inlay_ui_strings_free(InlayUiStringsStorage& st) noexcept;
void inlay_ui_strings_set(InlayUiStringsStorage& st, const InlayUiStringsDesc* desc) noexcept;
void inlay_ui_strings_copy(InlayUiStringsStorage& dst, const InlayUiStringsStorage& src) noexcept;
uint32_t inlay_i18n_normalize_locale(EtchStr input, char out[32]) noexcept;
uint64_t inlay_i18n_revision(const InlayI18n* i18n) noexcept;
InlayI18n* inlay_i18n_clone(const InlayI18n* src) noexcept;

struct InlayDoc {
 EtchContext* context;
 char* source;
 InlayBlock* blocks;
 InlayBlockMeta* block_meta;
 uint32_t source_size,source_capacity,block_count,block_capacity,frozen_count,tail_start;
 InlayAstNode* ast_nodes;
 uint32_t ast_node_count,ast_node_capacity,frozen_ast_count;
 InlayListItemMeta* list_items;
 uint32_t list_item_count,list_item_capacity,frozen_list_item_count;
 char* ast_text;
 uint32_t ast_text_size,ast_text_capacity,frozen_ast_text_size;
 InlayRefDef* ref_defs;
 uint32_t ref_def_count,ref_def_capacity;
 uint32_t* ref_slots;
 uint32_t ref_slot_capacity;
 bool has_ref_defs;
 bool parse_pending;
 uint32_t parse_from;
 uint32_t revision;
 InlayDocAnchor* anchors;
 uint32_t anchor_count,anchor_capacity;
 uint32_t* anchor_slots;
 uint32_t anchor_slot_capacity;
 bool anchors_dirty;
 InlayMeasure* views;
 uint32_t view_count,view_capacity;
 char utf8_carry[4];uint8_t utf8_carry_len;
 struct InlayDiagramCache* diagram_cache;
 struct InlayUiStringsStorage ui_strings;
};

void inlay_doc_free_diagram_cache(InlayDoc* doc) noexcept;

const InlayRefDef* inlay_doc_find_ref_def(const InlayDoc* doc,const char* label,uint32_t len) noexcept;
void inlay_doc_parse_pending(InlayDoc* doc) noexcept;

enum InlayDiagramShape : uint8_t {
 InlayShapeRect=0, InlayShapeRound=1, InlayShapeDiamond=2, InlayShapeCircle=3,
 InlayShapeStateStart=4, InlayShapeStateEnd=5, InlayShapeClassBox=6,
 InlayShapePieSlice=7, InlayShapeGanttTask=8,
 InlayShapeGitCommit=9, InlayShapeMindmapNode=10, InlayShapeTimelineCard=11
};
enum InlayDiagramKind : uint8_t {
 InlayDiagramFlowchart=0, InlayDiagramSequence=1, InlayDiagramState=2,
 InlayDiagramClass=3, InlayDiagramEr=4, InlayDiagramPie=5, InlayDiagramGantt=6,
 InlayDiagramGitGraph=7, InlayDiagramMindmap=8, InlayDiagramTimeline=9
};
struct InlayDiagramPieSlice {
 EtchStr label;
 float value;
 float start_rad;
 float sweep_rad;
 uint8_t color_index;
};
struct InlayDiagramGanttBar {
 EtchStr section;
 EtchRect bar_bounds;
 uint8_t status; // 0=normal, 1=done, 2=active, 3=crit
 bool section_first;
};
EtchContext* inlay_portal_context(const InlayPortal* p) noexcept;
enum InlayDiagramEdgeStyle : uint8_t {
 InlayEdgeStyleNone=0u,
 InlayEdgeStyleNoArrow=1u<<0,
 InlayEdgeStyleThick=1u<<1,
 InlayEdgeStyleBidir=1u<<2
};
struct InlayDiagramSubgraph {
 EtchStr title;
 EtchRect bounds;
 int32_t parent;
 bool has_nodes;
};
struct InlayDiagramEdgePath {
 uint32_t point_offset,point_count;
 int32_t feedback_lane;
};
struct InlayDiagramMeta {
 const InlayDiagramShape* shapes;
 const uint8_t* edge_styles;
 const InlayDiagramSubgraph* subgraphs;
 uint32_t subgraph_count;
 const InlayDiagramEdgePath* edge_paths;
 const EtchVec2* waypoints;
 uint32_t waypoint_count;
 bool reversed_dir;
 InlayDiagramKind diagram_kind;
 EtchStr title;
 EtchVec2 pie_center;
 float pie_radius;
 const InlayDiagramPieSlice* pie_slices;
 uint32_t pie_slice_count;
 const InlayDiagramGanttBar* gantt_bars;
 uint32_t gantt_bar_count;
 float gantt_label_width;
};
struct InlayMathPrepared {
 const void* root;
 InlayMathResult metrics;
};
bool inlay_math_prepare(EtchStr tex,float font_size_px,bool display_style,InlayMathPrepared* out) noexcept;
void inlay_math_draw_prepared(const InlayMathPrepared& prep,EtchVec2 pos,EtchColor color) noexcept;
InlayDiagramResult inlay_diagram_layout_ex(EtchStr source,const InlayDiagramDesc* desc,InlayDiagramMeta* out_meta) noexcept;
void inlay_diagram_draw(const InlayDiagramResult& result,const InlayDiagramDesc& input,const InlayDiagramMeta& meta) noexcept;

struct InlayDCompClipGeom {
 float offset_x,offset_y;
 float width,height;
 float left,top,right,bottom;
 float tl_r,tr_r,br_r,bl_r;
 bool visible,clipped,need_clip;
};
InlayDCompClipGeom inlay_dcomp_compute_clip(EtchRect bounds,EtchRect visible_bounds,float radius_logical,float dpi_scale) noexcept;

bool inlay_ui_model_read(const InlayModel* model, uint32_t index, InlayModelRow* out_row) noexcept;
bool inlay_ui_model_replay_scroll_delta(const InlayModel* model, uint64_t since_rev,
                                        uint32_t first_visible, int64_t* out_row_delta) noexcept;
void inlay_ui_model_bind_context_if_unset(InlayModel* model, EtchContext* ctx) noexcept;
void inlay_surface_set_doc_fence_hooks(InlaySurface* s, InlayCustomFenceEstimateFn fence_est,
                                       InlayCustomFenceRenderFn fence_ren, void* fence_user) noexcept;
