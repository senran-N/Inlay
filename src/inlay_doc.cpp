#include "inlay_internal.h"
#include <md4c.h>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace {
constexpr uint32_t max_bytes = 64u * 1024u * 1024u;

bool reserve_source(InlayDoc* d, uint32_t needed) noexcept {
 return inlay_grow_pod(d->source, d->source_capacity, needed, 4096u, max_bytes);
}

bool reserve_blocks(InlayDoc* d, uint32_t needed) noexcept {
 if (needed <= d->block_capacity) return true;
 uint32_t bcap = d->block_capacity;
 if (!inlay_grow_pod(d->blocks, bcap, needed, 64u, max_bytes)) return false;
 uint32_t mcap = d->block_capacity;
 if (!inlay_grow_pod(d->block_meta, mcap, bcap, 64u, max_bytes)) return false;
 d->block_capacity = mcap;
 return true;
}

bool reserve_ast(InlayDoc* d, uint32_t needed) noexcept {
 return inlay_grow_pod(d->ast_nodes, d->ast_node_capacity, needed, 64u, max_bytes);
}

bool reserve_list_items(InlayDoc* d, uint32_t needed) noexcept {
 return inlay_grow_pod(d->list_items, d->list_item_capacity, needed, 64u, max_bytes);
}

bool reserve_ast_text(InlayDoc* d, uint32_t needed) noexcept {
 return inlay_grow_pod(d->ast_text, d->ast_text_capacity, needed, 1024u, max_bytes);
}

uint32_t append_ast_text(InlayDoc* d, const char* s, uint32_t n) noexcept {
 if (!n) return d->ast_text_size;
 if (!reserve_ast_text(d, d->ast_text_size + n)) return UINT32_MAX;
 const uint32_t off = d->ast_text_size;
 std::memcpy(d->ast_text + off, s, n);
 d->ast_text_size += n;
 return off;
}

bool reserve_ref_defs(InlayDoc* d, uint32_t needed) noexcept {
 return inlay_grow_pod(d->ref_defs, d->ref_def_capacity, needed, 16u, max_bytes);
}

bool starts(const char* text, uint32_t length, const char* prefix) noexcept {
 const size_t n = std::strlen(prefix);
 return n <= length && std::memcmp(text, prefix, n) == 0;
}

bool is_blank_line(const char* s, uint32_t len) noexcept {
 for (uint32_t i = 0; i < len; ++i) {
  if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') return false;
 }
 return true;
}

uint32_t line_start_of(const char* src, uint32_t pos, uint32_t min_pos) noexcept {
 while (pos > min_pos && src[pos - 1] != '\n') --pos;
 return pos;
}

uint32_t line_end_of(const char* src, uint32_t pos, uint32_t max_pos) noexcept {
 if (pos >= max_pos) return max_pos;
 const void* nl = std::memchr(src + pos, '\n', max_pos - pos);
 return nl ? uint32_t(static_cast<const char*>(nl) - src) : max_pos;
}

uint32_t line_end_with_nl(const char* src, uint32_t pos, uint32_t max_pos) noexcept {
 const uint32_t e = line_end_of(src, pos, max_pos);
 return e < max_pos ? e + 1u : e;
}

uint32_t excl_end_to_line_end(const char* src, uint32_t first_off, uint32_t excl_end, uint32_t max_pos) noexcept {
 if (excl_end > first_off && src[excl_end - 1u] == '\n') return excl_end - 1u;
 return line_end_of(src, excl_end, max_pos);
}

uint32_t excl_end_to_line_end_nl(const char* src, uint32_t first_off, uint32_t excl_end, uint32_t max_pos) noexcept {
 if (excl_end > first_off && src[excl_end - 1u] == '\n') return excl_end;
 return line_end_with_nl(src, excl_end, max_pos);
}

bool is_code_fence_open(const char* line, uint32_t len, char* out_char, uint32_t* out_count, uint32_t* out_indent) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 if (ind >= len || (line[ind] != '`' && line[ind] != '~')) return false;
 const char ch = line[ind];
 uint32_t cnt = 0;
 while (ind + cnt < len && line[ind + cnt] == ch) ++cnt;
 if (cnt < 3u) return false;
 if (ch == '`') {
  for (uint32_t i = ind + cnt; i < len; ++i) {
   if (line[i] == '`') return false;
  }
 }
 if (out_char) *out_char = ch;
 if (out_count) *out_count = cnt;
 if (out_indent) *out_indent = ind;
 return true;
}

bool is_code_fence_close(const char* line, uint32_t len, char fence_char, uint32_t fence_len) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 uint32_t cnt = 0;
 while (ind + cnt < len && line[ind + cnt] == fence_char) ++cnt;
 if (cnt < fence_len) return false;
 for (uint32_t i = ind + cnt; i < len; ++i) {
  if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') return false;
 }
 return true;
}

bool is_thematic_break_line(const char* line, uint32_t len) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 if (ind >= len) return false;
 const char ch = line[ind];
 if (ch != '-' && ch != '*' && ch != '_') return false;
 uint32_t marks = 0;
 for (uint32_t i = ind; i < len; ++i) {
  if (line[i] == ch) ++marks;
  else if (line[i] != ' ' && line[i] != '\t' && line[i] != '\r') return false;
 }
 return marks >= 3u;
}

bool is_list_starter_line(const char* line, uint32_t len) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 const char* s = line + ind;
 const uint32_t n = len - ind;
 if (n >= 2u && (s[0] == '-' || s[0] == '*' || s[0] == '+') && (s[1] == ' ' || s[1] == '\t')) return true;
 if (n == 1u && (s[0] == '-' || s[0] == '*' || s[0] == '+')) return true;
 uint32_t d = 0;
 while (d < n && d < 9u && s[d] >= '0' && s[d] <= '9') ++d;
 return d > 0u && d < n && (s[d] == '.' || s[d] == ')') && (d + 1u == n || s[d + 1u] == ' ' || s[d + 1u] == '\t');
}

bool is_footnote_def_line(const char* line, uint32_t len, uint32_t* out_indent,
                          uint32_t* out_label_off, uint32_t* out_label_len, uint32_t* out_body_off) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 const char* s = line + ind;
 const uint32_t n = len - ind;
 if (n < 4u || s[0] != '[' || s[1] != '^') return false;
 uint32_t k = 2u;
 while (k < n && s[k] != ']' && s[k] != ' ' && s[k] != '\t' && s[k] != '[' && s[k] != '\r') ++k;
 if (k <= 2u || k + 1u >= n || s[k] != ']' || s[k + 1u] != ':') return false;
 uint32_t body = k + 2u;
 while (body < n && (s[body] == ' ' || s[body] == '\t')) ++body;
 if (out_indent) *out_indent = ind;
 if (out_label_off) *out_label_off = ind + 2u;
 if (out_label_len) *out_label_len = k - 2u;
 if (out_body_off) *out_body_off = ind + body;
 return true;
}

struct RefLabelBytes {
 const char* src;
 uint32_t len, pos = 0u;

 int next() noexcept {
  const uint32_t before = pos;
  while (pos < len && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
  if (pos == len) return -1;
  if (before && pos != before) return ' ';
  const unsigned char c = static_cast<unsigned char>(src[pos++]);
  return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
 }
};

uint64_t ref_label_hash(RefLabelBytes label) noexcept {
 uint64_t hash = 14695981039346656037ull;
 for (int byte = label.next(); byte >= 0; byte = label.next()) {
  hash = (hash ^ static_cast<uint32_t>(byte)) * 1099511628211ull;
 }
 return hash;
}

uint32_t ref_home_slot(uint64_t hash, uint32_t capacity) noexcept {
 return static_cast<uint32_t>(hash ^ (hash >> 32u)) & (capacity - 1u);
}

uint32_t find_ref_slot(const InlayDoc* d, RefLabelBytes label, uint64_t hash) noexcept {
 const uint32_t mask = d->ref_slot_capacity - 1u;
 uint32_t slot = ref_home_slot(hash, d->ref_slot_capacity);
 while (const uint32_t index = d->ref_slots[slot]) {
  const auto& r = d->ref_defs[index - 1u];
  if (r.norm_hash == hash) {
   auto probe = label;
   const auto* key = reinterpret_cast<const unsigned char*>(d->ast_text + r.norm_label_off);
   uint32_t i = 0u;
   while (i < r.norm_label_len && probe.next() == key[i]) ++i;
   if (i == r.norm_label_len && probe.next() < 0) break;
  }
  slot = (slot + 1u) & mask;
 }
 return slot;
}

bool grow_ref_slots(InlayDoc* d) noexcept {
 constexpr uint32_t initial_slots = 32u;
 const uint32_t capacity = d->ref_slot_capacity ? d->ref_slot_capacity * 2u : initial_slots;
 auto* slots = static_cast<uint32_t*>(SDL_calloc(capacity, sizeof(uint32_t)));
 if (!slots) return false;
 for (uint32_t i = 0u; i < d->ref_def_count; ++i) {
  uint32_t slot = ref_home_slot(d->ref_defs[i].norm_hash, capacity);
  while (slots[slot]) slot = (slot + 1u) & (capacity - 1u);
  slots[slot] = i + 1u;
 }
 SDL_free(d->ref_slots);
 d->ref_slots = slots;
 d->ref_slot_capacity = capacity;
 return true;
}

void add_ref_def(InlayDoc* d, RefLabelBytes label, uint32_t url_off, uint32_t url_len) noexcept {
 const uint64_t hash = ref_label_hash(label);
 uint32_t slot = 0u;
 if (d->ref_slot_capacity) {
  slot = find_ref_slot(d, label, hash);
  if (d->ref_slots[slot]) return;
 }
 if (d->ref_def_count == d->ref_slot_capacity / 2u) {
  if (!grow_ref_slots(d)) return;
  slot = find_ref_slot(d, label, hash);
 }
 if (!reserve_ref_defs(d, d->ref_def_count + 1u) ||
     !reserve_ast_text(d, d->ast_text_size + label.len)) return;
 const uint32_t offset = d->ast_text_size;
 for (int byte = label.next(); byte >= 0; byte = label.next()) {
  d->ast_text[d->ast_text_size++] = static_cast<char>(byte);
 }
 d->ref_defs[d->ref_def_count++] = {offset, d->ast_text_size - offset, url_off, url_len, hash};
 d->ref_slots[slot] = d->ref_def_count;
}

bool line_looks_like_ref_def(const char* line, uint32_t len) noexcept {
 uint32_t ind = 0;
 while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
 if (ind + 4u > len || line[ind] != '[') return false;
 if (ind + 1u < len && line[ind + 1u] == '^') return false;
 for (uint32_t i = ind + 1u; i + 1u < len; ++i) {
  if (line[i] == '\\' && i + 1u < len) { ++i; continue; }
  if (line[i] == '[') return false;
  if (line[i] == ']') return line[i + 1u] == ':';
 }
 return false;
}

void scan_ref_defs(InlayDoc* d) noexcept {
 d->ref_def_count = 0;
 if (d->ref_slot_capacity) std::memset(d->ref_slots, 0, size_t(d->ref_slot_capacity) * sizeof(uint32_t));
 uint32_t pos = 0;
 bool in_code = false;
 char fence_ch = 0;
 uint32_t fence_len = 0;
 bool in_math = false;
 bool math_bracket = false;
 bool in_details = false;
 while (pos < d->source_size) {
  uint32_t end = line_end_of(d->source, pos, d->source_size);
  uint32_t len = end - pos;
  if (len && d->source[end - 1u] == '\r') --len;
  const char* line = d->source + pos;
  const uint32_t after = end < d->source_size ? end + 1u : end;
  if (in_code) {
   if (is_code_fence_close(line, len, fence_ch, fence_len)) in_code = false;
   pos = after;
   continue;
  }
  if (in_math) {
   uint32_t ind = 0; while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
   if (starts(line + ind, len - ind, math_bracket ? "\\]" : "$$")) in_math = false;
   pos = after;
   continue;
  }
  if (in_details) {
   uint32_t ind = 0; while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
   if (starts(line + ind, len - ind, "</details>")) in_details = false;
   pos = after;
   continue;
  }
  if (is_code_fence_open(line, len, &fence_ch, &fence_len, nullptr)) {
   in_code = true;
   pos = after;
   continue;
  }
  {
   uint32_t ind = 0; while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
   const char* s = line + ind; const uint32_t n = len - ind;
   if (starts(s, n, "$$") || starts(s, n, "\\[")) {
    const bool br = s[0] == '\\';
    uint32_t tr = n; while (tr && (s[tr - 1u] == ' ' || s[tr - 1u] == '\t')) --tr;
    if (!(tr >= 4u && std::memcmp(s + tr - 2u, br ? "\\]" : "$$", 2) == 0)) {
     in_math = true; math_bracket = br;
    }
    pos = after;
    continue;
   }
   if (starts(s, n, "<details")) {
    in_details = true;
    pos = after;
    continue;
   }
  }
  uint32_t ind = 0;
  while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
  if (ind < len && line[ind] == '[' && !(ind + 1u < len && line[ind + 1u] == '^')) {
   uint32_t close = ind + 1u;
   bool valid = false;
   while (close + 1u < len) {
    if (line[close] == '\\' && close + 1u < len) { close += 2u; continue; }
    if (line[close] == '[') break;
    if (line[close] == ']' && line[close + 1u] == ':') { valid = true; break; }
    ++close;
   }
   if (valid && close > ind + 1u) {
    const uint32_t label_len = close - (ind + 1u);
    const auto label = RefLabelBytes{line + ind + 1u, label_len};
    if (auto probe = label; probe.next() >= 0) {
     uint32_t p = pos + close + 2u;
     while (p < d->source_size && (d->source[p] == ' ' || d->source[p] == '\t')) ++p;
     if (p < d->source_size && d->source[p] == '\r') ++p;
     if (p < d->source_size && d->source[p] == '\n') {
      ++p;
      while (p < d->source_size && (d->source[p] == ' ' || d->source[p] == '\t')) ++p;
     }
     uint32_t url_off = 0, url_len = 0;
     if (p < d->source_size && d->source[p] == '<') {
      ++p;
      url_off = p;
      while (p < d->source_size && d->source[p] != '>' && d->source[p] != '\n') ++p;
      if (p < d->source_size && d->source[p] == '>') url_len = p - url_off;
     } else if (p < d->source_size && d->source[p] != '\n') {
      url_off = p;
      int parens = 0;
      while (p < d->source_size && d->source[p] != ' ' && d->source[p] != '\t' &&
             d->source[p] != '\r' && d->source[p] != '\n') {
       if (d->source[p] == '\\' && p + 1u < d->source_size) { p += 2u; continue; }
       if (d->source[p] == '(') ++parens;
       else if (d->source[p] == ')') { if (parens == 0) break; --parens; }
       ++p;
      }
      url_len = p - url_off;
     }
     if (url_len > 0u) add_ref_def(d, label, url_off, url_len);
    }
   }
  }
  pos = after;
 }
}

int32_t alloc_ast_node(InlayDoc* d, InlayAstKind kind, int32_t parent) noexcept {
 if (!reserve_ast(d, d->ast_node_count + 1u)) return -1;
 const int32_t idx = int32_t(d->ast_node_count++);
 InlayAstNode& n = d->ast_nodes[idx];
 n = {};
 n.kind = kind;
 n.parent = parent;
 n.first_child = -1;
 n.next_sibling = -1;
 n.block_index = UINT32_MAX;
 n.task_mark_offset = UINT32_MAX;
 return idx;
}

uint8_t map_alert_kind(const MD_CHAR* s, MD_SIZE n) noexcept {
 if (n == 4 && !std::memcmp(s, "note", 4)) return INLAY_ALERT_NOTE;
 if (n == 3 && !std::memcmp(s, "tip", 3)) return INLAY_ALERT_TIP;
 if (n == 9 && !std::memcmp(s, "important", 9)) return INLAY_ALERT_IMPORTANT;
 if (n == 7 && !std::memcmp(s, "warning", 7)) return INLAY_ALERT_WARNING;
 if (n == 7 && !std::memcmp(s, "caution", 7)) return INLAY_ALERT_CAUTION;
 return INLAY_ALERT_NOTE;
}

const char* alert_tag_name(uint8_t k) noexcept {
 switch (k) {
  case INLAY_ALERT_TIP: return "[!TIP]";
  case INLAY_ALERT_IMPORTANT: return "[!IMPORTANT]";
  case INLAY_ALERT_WARNING: return "[!WARNING]";
  case INLAY_ALERT_CAUTION: return "[!CAUTION]";
  default: return "[!NOTE]";
 }
}

struct AstExtra {
 uint32_t content_off, content_len;
 uint32_t own_off, own_len;
 uint32_t lang_off, lang_len;
 uint32_t pool_off, pool_len;
 uint32_t img_src_off, img_src_len;
 uint32_t fence_len;
 bool synthetic, closed_nl, pure_list, list_marker_emitted;
};

struct MdFrame {
 int32_t ast_idx;
 int32_t last_child;
 MD_BLOCKTYPE type;
 uint32_t next_ordinal;
 uint32_t first_text_off, last_text_end;
 uint32_t own_first_off, own_last_end;
 bool has_text, has_own_text;
 uint32_t code_pool_off, code_pool_len;
 uint32_t lang_off, lang_len;
 char fence_char;
 uint32_t table_cols;
};

struct MdBuilder {
 InlayDoc* doc;
 uint32_t seg_start, seg_end;
 bool at_eof;
 uint32_t ast_base;
 uint32_t scan_cursor;
 AstExtra* extras;
 uint32_t extra_cap;
 bool extras_heap;
 MdFrame* stack;
 uint32_t sp, stack_cap;
 bool stack_heap;
 uint16_t quote_depth, list_depth;
 bool failed;
 MdFrame inline_stack[16];
 AstExtra inline_extras[64];

 bool ensure_extra(uint32_t rel_idx) noexcept {
  if (rel_idx < extra_cap) return true;
  const uint32_t old_cap = extra_cap;
  if (!extras_heap) {
   uint32_t cap = 128u;
   while (cap <= rel_idx) {
    if (cap > max_bytes / 2u) { cap = rel_idx + 1u; break; }
    cap *= 2u;
   }
   auto* mem = static_cast<AstExtra*>(SDL_malloc(size_t(cap) * sizeof(AstExtra)));
   if (!mem) { failed = true; return false; }
   if (old_cap > 0u) std::memcpy(mem, extras, size_t(old_cap) * sizeof(AstExtra));
   std::memset(mem + old_cap, 0, size_t(cap - old_cap) * sizeof(AstExtra));
   extras = mem;
   extra_cap = cap;
   extras_heap = true;
   return true;
  }
  if (!inlay_grow_pod(extras, extra_cap, rel_idx + 1u, 128u, max_bytes)) { failed = true; return false; }
  std::memset(extras + old_cap, 0, size_t(extra_cap - old_cap) * sizeof(AstExtra));
  return true;
 }

 bool ensure_stack(uint32_t needed, uint32_t max_frames) noexcept {
  if (needed <= stack_cap) return true;
  if (needed > max_frames) { failed = true; return false; }
  if (!stack_heap) {
   uint32_t cap = 32u;
   while (cap < needed && cap < max_frames) cap *= 2u;
   if (cap > max_frames) cap = max_frames;
   auto* mem = static_cast<MdFrame*>(SDL_malloc(size_t(cap) * sizeof(MdFrame)));
   if (!mem) { failed = true; return false; }
   if (sp > 0u) std::memcpy(mem, stack, size_t(sp) * sizeof(MdFrame));
   stack = mem;
   stack_cap = cap;
   stack_heap = true;
   return true;
  }
  if (!inlay_grow_pod(stack, stack_cap, needed, 32u, max_frames)) { failed = true; return false; }
  return true;
 }

 AstExtra& extra_for(int32_t ast_idx) noexcept {
  return extras[uint32_t(ast_idx) - ast_base];
 }

 uint8_t current_alert() const noexcept {
  return sp ? doc->ast_nodes[stack[sp - 1u].ast_idx].alert_kind : uint8_t(INLAY_ALERT_NONE);
 }
};

struct StandaloneImgProbe {
 const char* doc_src;
 uint32_t doc_size;
 uint32_t img_count, non_img_count;
 bool in_img;
 uint32_t alt_off, alt_len, src_off, src_len;
};

int img_probe_enter_block(MD_BLOCKTYPE, void*, void*) { return 0; }
int img_probe_leave_block(MD_BLOCKTYPE, void*, void*) { return 0; }

int img_probe_enter_span(MD_SPANTYPE type, void* detail, void* userdata) {
 auto* p = static_cast<StandaloneImgProbe*>(userdata);
 if (type == MD_SPAN_IMG) {
  ++p->img_count;
  p->in_img = true;
  p->alt_off = UINT32_MAX;
  p->alt_len = 0u;
  const auto* det = static_cast<const MD_SPAN_IMG_DETAIL*>(detail);
  if (det && det->src.text && det->src.text >= p->doc_src && det->src.text + det->src.size <= p->doc_src + p->doc_size) {
   p->src_off = uint32_t(det->src.text - p->doc_src);
   p->src_len = det->src.size;
  }
 } else if (!p->in_img) {
  ++p->non_img_count;
 }
 return 0;
}

int img_probe_leave_span(MD_SPANTYPE type, void*, void* userdata) {
 auto* p = static_cast<StandaloneImgProbe*>(userdata);
 if (type == MD_SPAN_IMG) p->in_img = false;
 return 0;
}

int img_probe_text(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
 auto* p = static_cast<StandaloneImgProbe*>(userdata);
 if (!text || !size) return 0;
 if (p->in_img) {
  if (text >= p->doc_src && text + size <= p->doc_src + p->doc_size) {
   const uint32_t off = uint32_t(text - p->doc_src);
   if (p->alt_off == UINT32_MAX) {
    p->alt_off = off;
    p->alt_len = size;
   } else {
    p->alt_len = (off + size) - p->alt_off;
   }
  }
 } else if (type != MD_TEXT_SOFTBR) {
  ++p->non_img_count;
 }
 return 0;
}

void propagate_range_up(MdBuilder* b, uint32_t off, uint32_t end) noexcept {
 for (uint32_t i = 0; i < b->sp; ++i) {
  auto& f = b->stack[i];
  if (!f.has_text || off < f.first_text_off) f.first_text_off = off;
  if (!f.has_text || end > f.last_text_end) f.last_text_end = end;
  f.has_text = true;
 }
}

int md_enter_block(MD_BLOCKTYPE type, void* detail, void* userdata) {
 auto* b = static_cast<MdBuilder*>(userdata);
 if (b->failed) return -1;
 if (type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY || type == MD_BLOCK_TR ||
     type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
  return 0;
 }
 // The public block metadata stores depth in uint16_t. Include the document frame and depth-zero blocks.
 constexpr uint32_t max_frames = uint32_t(UINT16_MAX) + 2u;
 if (((type == MD_BLOCK_QUOTE || type == MD_BLOCK_ADMONITION) && b->quote_depth == UINT16_MAX) ||
     !b->ensure_stack(b->sp + 1u, max_frames)) {
  b->failed = true;
  return -1;
 }
 InlayAstKind ak = InlayAstParagraph;
 uint8_t alert_k = b->current_alert();
 uint8_t flags = 0;
 uint16_t level = 0;
 uint32_t ordinal = 0;
 uint32_t task_off = UINT32_MAX;
 uint32_t next_ord = 1u;
 if (b->quote_depth) flags |= INLAY_BLOCK_FLAG_IN_QUOTE;
 if (alert_k != INLAY_ALERT_NONE) flags |= INLAY_BLOCK_FLAG_IN_ALERT;
 if (b->list_depth) flags |= INLAY_BLOCK_FLAG_IN_LIST;

 switch (type) {
  case MD_BLOCK_DOC: ak = InlayAstDoc; break;
  case MD_BLOCK_QUOTE:
   ak = InlayAstQuote;
   ++b->quote_depth;
   break;
  case MD_BLOCK_ADMONITION: {
   ak = InlayAstAlert;
   ++b->quote_depth;
   const auto* det = static_cast<const MD_BLOCK_ADMONITION_DETAIL*>(detail);
   alert_k = (det && det->type.text) ? map_alert_kind(det->type.text, det->type.size) : uint8_t(INLAY_ALERT_NOTE);
   flags |= INLAY_BLOCK_FLAG_IN_ALERT;
   break;
  }
  case MD_BLOCK_UL:
   ak = InlayAstUl;
   ++b->list_depth;
   break;
  case MD_BLOCK_OL: {
   ak = InlayAstOl;
   ++b->list_depth;
   flags |= INLAY_BLOCK_FLAG_ORDERED;
   const auto* det = static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
   ordinal = det ? det->start : 1u;
   next_ord = ordinal;
   break;
  }
  case MD_BLOCK_LI: {
   ak = InlayAstLi;
   const auto* det = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
   if (b->sp > 0u && b->stack[b->sp - 1u].type == MD_BLOCK_OL) {
    flags |= INLAY_BLOCK_FLAG_ORDERED;
    ordinal = b->stack[b->sp - 1u].next_ordinal++;
   }
   if (det && det->is_task) {
    flags |= INLAY_BLOCK_FLAG_TASK;
    if (det->task_mark == 'x' || det->task_mark == 'X') flags |= INLAY_BLOCK_FLAG_CHECKED;
    task_off = b->seg_start + det->task_mark_offset;
   }
   break;
  }
  case MD_BLOCK_H: {
   ak = InlayAstHeading;
   const auto* det = static_cast<const MD_BLOCK_H_DETAIL*>(detail);
   level = det ? uint16_t(det->level) : 1u;
   break;
  }
  case MD_BLOCK_CODE: ak = InlayAstCode; break;
  case MD_BLOCK_TABLE: ak = InlayAstTable; break;
  case MD_BLOCK_HR: ak = InlayAstThematicBreak; break;
  case MD_BLOCK_P: ak = InlayAstParagraph; break;
  case MD_BLOCK_HTML: ak = InlayAstParagraph; break;
  default: ak = InlayAstParagraph; break;
 }

 const int32_t parent = b->sp > 0u ? b->stack[b->sp - 1u].ast_idx : -1;
 const int32_t idx = alloc_ast_node(b->doc, ak, parent);
 if (idx < 0 || !b->ensure_extra(uint32_t(idx) - b->ast_base)) {
  b->failed = true;
  return -1;
 }
 if (b->sp > 0u) {
  MdFrame& parent_frame = b->stack[b->sp - 1u];
  if (parent_frame.last_child < 0) b->doc->ast_nodes[parent].first_child = idx;
  else b->doc->ast_nodes[parent_frame.last_child].next_sibling = idx;
  parent_frame.last_child = idx;
 }
 auto& node = b->doc->ast_nodes[idx];
 node.alert_kind = alert_k;
 node.flags = flags;
 node.depth = b->sp > 0u ? uint16_t(b->sp - 1u) : 0u;
 node.quote_depth = b->quote_depth;
 node.list_depth = b->list_depth;
 node.level = level;
 node.ordinal = ordinal;
 node.task_mark_offset = task_off;

 MdFrame f = {};
 f.ast_idx = idx;
 f.last_child = -1;
 f.type = type;
 f.next_ordinal = next_ord;
 f.first_text_off = UINT32_MAX;
 f.own_first_off = UINT32_MAX;
 if (type == MD_BLOCK_CODE) {
  f.code_pool_off = b->doc->ast_text_size;
  if (detail) {
   const auto* det = static_cast<const MD_BLOCK_CODE_DETAIL*>(detail);
   f.fence_char = det->fence_char;
   if (det->lang.text && det->lang.size > 0u) {
    const char* base = b->doc->source;
    if (det->lang.text >= base && det->lang.text + det->lang.size <= base + b->doc->source_size) {
     f.lang_off = uint32_t(det->lang.text - base);
     f.lang_len = det->lang.size;
    }
   }
  }
 } else if (type == MD_BLOCK_TABLE && detail) {
  const auto* det = static_cast<const MD_BLOCK_TABLE_DETAIL*>(detail);
  f.table_cols = det->col_count;
 }
 if (type == MD_BLOCK_LI && task_off != UINT32_MAX) {
  propagate_range_up(b, task_off, task_off + 1u);
  f.first_text_off = task_off;
  f.last_text_end = task_off + 1u;
  f.own_first_off = task_off;
  f.own_last_end = task_off + 1u;
  f.has_text = true;
  f.has_own_text = true;
 }
 b->stack[b->sp++] = f;
 return 0;
}

int md_text(MD_TEXTTYPE, const MD_CHAR* text, MD_SIZE size, void* userdata) {
 auto* b = static_cast<MdBuilder*>(userdata);
 if (b->failed || !b->sp || !text || !size) return 0;
 auto& f = b->stack[b->sp - 1u];
 const char* base = b->doc->source;
 const bool in_src = text >= base && text + size <= base + b->doc->source_size;
 const uint32_t off = in_src ? uint32_t(text - base) : UINT32_MAX;

 if (f.type == MD_BLOCK_CODE) {
  const auto& node = b->doc->ast_nodes[f.ast_idx];
  if (node.quote_depth > 0u || node.list_depth > 0u) {
   const uint32_t po = append_ast_text(b->doc, text, size);
   if (po == UINT32_MAX) { b->failed = true; return -1; }
   if (f.code_pool_len == 0u) f.code_pool_off = po;
   f.code_pool_len += size;
  }
  if (in_src) propagate_range_up(b, off, off + size);
  return 0;
 }

 if (in_src) {
  if (!f.has_own_text || off < f.own_first_off) f.own_first_off = off;
  if (!f.has_own_text || off + size > f.own_last_end) f.own_last_end = off + size;
  f.has_own_text = true;
  propagate_range_up(b, off, off + size);
 }
 return 0;
}

uint32_t strip_quote_prefix_on_line(const char* src, uint32_t line_start, uint32_t line_end, uint16_t max_quotes) noexcept {
 uint32_t p = line_start;
 for (uint16_t q = 0; q < max_quotes && p < line_end; ++q) {
  uint32_t ind = 0;
  while (p + ind < line_end && ind < 3u && src[p + ind] == ' ') ++ind;
  if (p + ind < line_end && src[p + ind] == '>') {
   p += ind + 1u;
   if (p < line_end && src[p] == ' ') ++p;
  } else {
   break;
  }
 }
 return p;
}

bool list_children_are_simple(MdBuilder* b, const InlayAstNode& list) noexcept {
 const auto* nodes = b->doc->ast_nodes;
 for (int32_t item = list.first_child; item >= 0; item = nodes[item].next_sibling) {
  if (nodes[item].kind != InlayAstLi) return false;
  bool has_paragraph = false;
  for (int32_t child = nodes[item].first_child; child >= 0; child = nodes[child].next_sibling) {
   const auto kind = nodes[child].kind;
   if (kind == InlayAstParagraph && !has_paragraph) has_paragraph = true;
   else if ((kind != InlayAstUl && kind != InlayAstOl) || !b->extra_for(child).pure_list) return false;
  }
 }
 return true;
}

static bool try_promote_standalone_md_image(const MdBuilder* b, uint32_t a, uint32_t le,
                                            InlayAstNode& node, AstExtra& ex) noexcept {
 const char* src = b->doc->source;
 uint32_t c = le;
 if (c > a && src[c - 1u] == '\r') --c;
 while (c > a && (src[c - 1u] == ' ' || src[c - 1u] == '\t')) --c;
 if (c - a < 5u || src[c - 1u] != ')') return false;
 StandaloneImgProbe probe = {};
 probe.doc_src = src;
 probe.doc_size = b->doc->source_size;
 probe.alt_off = UINT32_MAX;
 MD_PARSER ip = {};
 ip.abi_version = 0;
 ip.flags = MD_FLAG_NOINDENTEDCODEBLOCKS | MD_FLAG_NOHTMLBLOCKS;
 ip.enter_block = img_probe_enter_block;
 ip.leave_block = img_probe_leave_block;
 ip.enter_span = img_probe_enter_span;
 ip.leave_span = img_probe_leave_span;
 ip.text = img_probe_text;
 if (md_parse(src + a, c - a, &ip, &probe) != 0 ||
     probe.img_count != 1u || probe.non_img_count != 0u || probe.src_len == 0u) {
  return false;
 }
 node.kind = InlayAstImage;
 ex.content_off = probe.alt_off != UINT32_MAX ? probe.alt_off : a + 2u;
 ex.content_len = probe.alt_off != UINT32_MAX ? probe.alt_len : 0u;
 ex.img_src_off = probe.src_off;
 ex.img_src_len = probe.src_len;
 return true;
}

int md_leave_block(MD_BLOCKTYPE type, void*, void* userdata) {
 auto* b = static_cast<MdBuilder*>(userdata);
 if (b->failed) return -1;
 if (type == MD_BLOCK_THEAD || type == MD_BLOCK_TBODY || type == MD_BLOCK_TR ||
     type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
  return 0;
 }
 if (!b->sp) return 0;
 MdFrame f = b->stack[--b->sp];
 auto& node = b->doc->ast_nodes[f.ast_idx];
 auto& ex = b->extra_for(f.ast_idx);
 const char* src = b->doc->source;

 if (type == MD_BLOCK_QUOTE || type == MD_BLOCK_ADMONITION) {
  --b->quote_depth;
 } else if (type == MD_BLOCK_UL || type == MD_BLOCK_OL) {
  if (b->list_depth) --b->list_depth;
  ex.pure_list = list_children_are_simple(b, node);
 }

 if (type == MD_BLOCK_HR) {
  uint32_t p = b->scan_cursor;
  while (p < b->seg_end) {
   uint32_t e = line_end_of(src, p, b->seg_end);
   uint32_t l = e - p;
   if (l && src[e - 1u] == '\r') --l;
   const uint32_t stripped = strip_quote_prefix_on_line(src, p, p + l, node.quote_depth);
   const uint32_t after = e < b->seg_end ? e + 1u : e;
   if (is_thematic_break_line(src + stripped, (p + l) - stripped)) {
    node.src_offset = p;
    node.src_length = after - p;
    ex.content_off = stripped;
    ex.content_len = (p + l) - stripped;
    ex.closed_nl = e < b->seg_end;
    b->scan_cursor = after;
    propagate_range_up(b, p, after);
    return 0;
   }
   p = after;
  }
  return 0;
 }

 if (type == MD_BLOCK_CODE) {
  uint32_t open_line = UINT32_MAX;
  if (f.lang_len > 0u) {
   open_line = line_start_of(src, f.lang_off, b->seg_start);
  } else if (f.has_text) {
   uint32_t first_line = line_start_of(src, f.first_text_off, b->seg_start);
   if (first_line > b->seg_start) {
    uint32_t prev = line_start_of(src, first_line - 1u, b->seg_start);
    uint32_t pe = line_end_of(src, prev, b->seg_end);
    uint32_t pl = pe - prev; if (pl && src[pe - 1u] == '\r') --pl;
    const uint32_t st = strip_quote_prefix_on_line(src, prev, prev + pl, node.quote_depth);
    char fc = 0; uint32_t fl = 0;
    if (is_code_fence_open(src + st, (prev + pl) - st, &fc, &fl, nullptr)) {
     open_line = prev;
    }
   }
  }
  if (open_line == UINT32_MAX) {
   uint32_t p = b->scan_cursor;
   while (p < b->seg_end) {
    uint32_t e = line_end_of(src, p, b->seg_end);
    uint32_t l = e - p; if (l && src[e - 1u] == '\r') --l;
    const uint32_t st = strip_quote_prefix_on_line(src, p, p + l, node.quote_depth);
    if (is_code_fence_open(src + st, (p + l) - st, nullptr, nullptr, nullptr)) {
     open_line = p;
     break;
    }
    p = e < b->seg_end ? e + 1u : e;
   }
  }
  if (open_line == UINT32_MAX) open_line = b->scan_cursor;
  uint32_t open_e = line_end_of(src, open_line, b->seg_end);
  uint32_t open_l = open_e - open_line;
  if (open_l && src[open_e - 1u] == '\r') --open_l;
  const uint32_t open_st = strip_quote_prefix_on_line(src, open_line, open_line + open_l, node.quote_depth);
  char fc = '`'; uint32_t fl = 3u; uint32_t fi = 0;
  if (is_code_fence_open(src + open_st, (open_line + open_l) - open_st, &fc, &fl, &fi)) {
   ex.fence_len = fl;
   if (f.lang_len == 0u) {
    uint32_t lo = open_st + fi + fl;
    uint32_t le = open_line + open_l;
    while (lo < le && (src[lo] == ' ' || src[lo] == '\t')) ++lo;
    while (le > lo && (src[le - 1u] == ' ' || src[le - 1u] == '\t')) --le;
    if (le > lo) { f.lang_off = lo; f.lang_len = le - lo; }
   }
  }
  const uint32_t after_open = open_e < b->seg_end ? open_e + 1u : open_e;
  ex.lang_off = f.lang_off;
  ex.lang_len = f.lang_len;
  uint32_t block_end = after_open;
  if (node.quote_depth == 0u && node.list_depth == 0u) {
   // Scan directly in source from after_open to matching closing fence line for exact byte fidelity.
   ex.content_off = after_open;
   ex.content_len = 0u;
   uint32_t scan = after_open;
   while (scan < b->seg_end) {
    const uint32_t ce = line_end_of(src, scan, b->seg_end);
    uint32_t cl = ce - scan; if (cl && src[ce - 1u] == '\r') --cl;
    const uint32_t cafter = ce < b->seg_end ? ce + 1u : ce;
    if (is_code_fence_close(src + scan, cl, fc, fl)) {
     ex.content_len = scan - after_open;
     block_end = cafter;
     ex.closed_nl = ce < b->seg_end;
     break;
    }
    ex.content_len = cafter - after_open;
    block_end = cafter;
    scan = cafter;
   }
  } else {
   ex.synthetic = true;
   ex.pool_off = f.code_pool_off;
   ex.pool_len = f.code_pool_len;
   ex.content_off = after_open;
   ex.content_len = f.code_pool_len;
   block_end = f.has_text ? excl_end_to_line_end_nl(src, f.first_text_off, f.last_text_end, b->seg_end) : after_open;
   if (block_end < b->seg_end) {
    const uint32_t ce = line_end_of(src, block_end, b->seg_end);
    uint32_t cl = ce - block_end; if (cl && src[ce - 1u] == '\r') --cl;
    const uint32_t cst = strip_quote_prefix_on_line(src, block_end, block_end + cl, node.quote_depth);
    if (is_code_fence_close(src + cst, (block_end + cl) - cst, fc, fl)) {
     block_end = ce < b->seg_end ? ce + 1u : ce;
     ex.closed_nl = ce < b->seg_end;
    }
   }
  }
  node.src_offset = open_line;
  node.src_length = block_end - open_line;
  if (block_end > b->scan_cursor) b->scan_cursor = block_end;
  propagate_range_up(b, open_line, block_end);
  return 0;
 }

 if (type == MD_BLOCK_H) {
  if (!f.has_text) return 0;
  const uint32_t ls = line_start_of(src, f.first_text_off, b->seg_start);
  const uint32_t le = excl_end_to_line_end(src, f.first_text_off, f.last_text_end, b->seg_end);
  const uint32_t after = le < b->seg_end ? le + 1u : le;
  const uint32_t st = strip_quote_prefix_on_line(src, ls, le, node.quote_depth);
  uint32_t p = st;
  while (p < le && p - st < 3u && src[p] == ' ') ++p;
  if (p < le && src[p] == '#') {
   uint32_t h = 0;
   while (p + h < le && src[p + h] == '#') ++h;
   uint32_t co = p + h;
   if (co < le && (src[co] == ' ' || src[co] == '\t')) ++co;
   uint32_t ce = le;
   if (ce > co && src[ce - 1u] == '\r') --ce;
   node.src_offset = ls;
   node.src_length = after - ls;
   ex.content_off = co;
   ex.content_len = ce > co ? ce - co : 0u;
   ex.closed_nl = le < b->seg_end;
   if (after > b->scan_cursor) b->scan_cursor = after;
   propagate_range_up(b, ls, after);
  } else {
   // Setext heading: consume the underline line below.
   uint32_t ul_end = after < b->seg_end ? line_end_with_nl(src, after, b->seg_end) : after;
   uint32_t ce = le;
   if (ce > st && src[ce - 1u] == '\r') --ce;
   node.src_offset = ls;
   node.src_length = ul_end - ls;
   ex.content_off = st;
   ex.content_len = ce > st ? ce - st : 0u;
   ex.closed_nl = ul_end <= b->seg_end && ul_end > after && src[ul_end - 1u] == '\n';
   if (ul_end > b->scan_cursor) b->scan_cursor = ul_end;
   propagate_range_up(b, ls, ul_end);
  }
  return 0;
 }

 if (type == MD_BLOCK_TABLE) {
  if (!f.has_text) return 0;
  const uint32_t ls = line_start_of(src, f.first_text_off, b->seg_start);
  uint32_t te = excl_end_to_line_end_nl(src, f.first_text_off, f.last_text_end, b->seg_end);
  // If table has only a header row (no body rows), include the delimiter rule line right after header.
  const uint32_t hdr_after = line_end_with_nl(src, ls, b->seg_end);
  if (te <= hdr_after && hdr_after < b->seg_end) {
   te = line_end_with_nl(src, hdr_after, b->seg_end);
  }
  node.src_offset = ls;
  node.src_length = te - ls;
  ex.content_off = ls;
  ex.content_len = te - ls;
  ex.closed_nl = te > ls && src[te - 1u] == '\n';
  if (te > b->scan_cursor) b->scan_cursor = te;
  propagate_range_up(b, ls, te);
  return 0;
 }

 if (type == MD_BLOCK_P || type == MD_BLOCK_HTML) {
  if (!f.has_text) return 0;
  const uint32_t ls = line_start_of(src, f.first_text_off, b->seg_start);
  const uint32_t le = excl_end_to_line_end(src, f.first_text_off, f.last_text_end, b->seg_end);
  const uint32_t after = le < b->seg_end ? le + 1u : le;
  node.src_offset = ls;
  node.src_length = after - ls;
  ex.content_off = ls;
  ex.content_len = after - ls;
  ex.closed_nl = le < b->seg_end;
  if (node.quote_depth == 0u && node.list_depth == 0u) {
   auto is_ws_ch = [](char ch) noexcept { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; };
   uint32_t a = ls;
   while (a < le && is_ws_ch(src[a])) ++a;
   const char lead_ch = (a < le) ? src[a] : '\0';
   if (type == MD_BLOCK_P && lead_ch == '!' && a + 1u < le && src[a + 1u] == '[') {
    try_promote_standalone_md_image(b, a, le, node, ex);
   }
   if (node.kind != InlayAstImage && lead_ch == '<') {
    uint32_t c = le;
    auto ci_eq = [](const char* p, uint32_t n, const char* lit) noexcept {
     uint32_t k = 0u;
     while (lit[k] && k < n) {
      char ch = p[k];
      if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
      if (ch != lit[k]) return false;
      ++k;
     }
     return lit[k] == '\0' && k == n;
    };
    while (c > a && is_ws_ch(src[c - 1u])) --c;
   // Unwrap one optional outer container tag (<p ...>...</p>, <div ...>...</div>, <center>...</center>).
   if (c - a >= 7u && src[a] == '<' && src[c - 1u] == '>') {
    uint32_t t0 = a + 1u, t1 = t0;
    while (t1 < c && ((src[t1] >= 'a' && src[t1] <= 'z') || (src[t1] >= 'A' && src[t1] <= 'Z'))) ++t1;
    const bool is_wrap = ci_eq(src + t0, t1 - t0, "p") || ci_eq(src + t0, t1 - t0, "div") || ci_eq(src + t0, t1 - t0, "center");
    if (is_wrap) {
     uint32_t open_gt = t1;
     while (open_gt < c && src[open_gt] != '>') ++open_gt;
     uint32_t close_lt = c - 1u;
     while (close_lt > open_gt && src[close_lt] != '<') --close_lt;
     if (open_gt < close_lt && close_lt + 2u < c && src[close_lt + 1u] == '/' &&
         ci_eq(src + close_lt + 2u, (c - 1u) - (close_lt + 2u),
               ci_eq(src + t0, t1 - t0, "p") ? "p" : (ci_eq(src + t0, t1 - t0, "div") ? "div" : "center"))) {
      a = open_gt + 1u;
      c = close_lt;
      while (a < c && is_ws_ch(src[a])) ++a;
      while (c > a && is_ws_ch(src[c - 1u])) --c;
     }
    }
   }
   if (c - a >= 6u && src[a] == '<' && src[c - 1u] == '>' &&
       ci_eq(src + a + 1u, 3u, "img") && (is_ws_ch(src[a + 4u]) || src[a + 4u] == '/')) {
    // Ensure there is only one tag (no second '<' before the closing '>').
    bool single_tag = true;
    uint32_t p = a + 4u;
    uint32_t img_src_off = 0u, img_src_len = 0u, img_alt_off = 0u, img_alt_len = 0u;
    while (p < c - 1u) {
     while (p < c - 1u && (is_ws_ch(src[p]) || src[p] == '/')) ++p;
     if (p >= c - 1u) break;
     if (src[p] == '<' || src[p] == '>') { single_tag = false; break; }
     const uint32_t k0 = p;
     while (p < c - 1u && !is_ws_ch(src[p]) && src[p] != '=' && src[p] != '>' && src[p] != '/') ++p;
     const uint32_t k1 = p;
     while (p < c - 1u && is_ws_ch(src[p])) ++p;
     uint32_t v0 = p, v1 = p;
     if (p < c - 1u && src[p] == '=') {
      ++p;
      while (p < c - 1u && is_ws_ch(src[p])) ++p;
      if (p < c - 1u && (src[p] == '"' || src[p] == '\'')) {
       const char q = src[p++];
       v0 = p;
       while (p < c - 1u && src[p] != q) ++p;
       v1 = p;
       if (p < c - 1u && src[p] == q) ++p;
      } else {
       v0 = p;
       while (p < c - 1u && !is_ws_ch(src[p]) && src[p] != '>' && src[p] != '/') ++p;
       v1 = p;
      }
     }
     if (ci_eq(src + k0, k1 - k0, "src") && v1 > v0) {
      img_src_off = v0;
      img_src_len = v1 - v0;
     } else if (ci_eq(src + k0, k1 - k0, "alt")) {
      img_alt_off = v0;
      img_alt_len = v1 - v0;
     }
    }
    if (single_tag && img_src_len > 0u) {
     node.kind = InlayAstImage;
     ex.content_off = img_alt_len > 0u ? img_alt_off : img_src_off;
     ex.content_len = img_alt_len;
     ex.img_src_off = img_src_off;
     ex.img_src_len = img_src_len;
    }
   }
   // Promote block HTML <table>...</table> into a synthetic Markdown pipe table so it inherits table layout & HTML export.
   if (type == MD_BLOCK_HTML && node.kind != InlayAstImage && c - a >= 15u && src[a] == '<' &&
       ci_eq(src + a + 1u, 5u, "table") && (is_ws_ch(src[a + 6u]) || src[a + 6u] == '>')) {
    char* tbuf = nullptr;
    uint32_t tlen = 0u, tcap = 0u;
    auto push_ch = [&](char ch) noexcept -> bool {
     if (!inlay_grow_pod(tbuf, tcap, tlen + 2u, 256u, 512u * 1024u)) return false;
     tbuf[tlen++] = ch;
     tbuf[tlen] = '\0';
     return true;
    };
    auto push_lit = [&](const char* lit) noexcept -> bool {
     const uint32_t ln = static_cast<uint32_t>(std::strlen(lit));
     if (!inlay_grow_pod(tbuf, tcap, tlen + ln + 1u, 256u, 512u * 1024u)) return false;
     std::memcpy(tbuf + tlen, lit, ln);
     tlen += ln;
     tbuf[tlen] = '\0';
     return true;
    };
    uint32_t p = a;
    uint32_t row_count = 0u;
    uint32_t header_cols = 0u;
    while (p < c) {
     // Find next <tr ...>
     uint32_t tr_start = UINT32_MAX;
     while (p + 3u < c) {
      if (src[p] == '<' && ci_eq(src + p + 1u, 2u, "tr") && (is_ws_ch(src[p + 3u]) || src[p + 3u] == '>')) {
       uint32_t gt = p + 3u;
       while (gt < c && src[gt] != '>') ++gt;
       if (gt < c) { tr_start = gt + 1u; p = tr_start; break; }
      }
      ++p;
     }
     if (tr_start == UINT32_MAX) break;
     // Find matching </tr> (or next <tr / </table)
     uint32_t tr_end = c;
     for (uint32_t q = tr_start; q + 4u < c; ++q) {
      if (src[q] == '<' && src[q + 1u] == '/' && ci_eq(src + q + 2u, 2u, "tr") && (src[q + 4u] == '>' || is_ws_ch(src[q + 4u]))) {
       tr_end = q;
       break;
      }
     }
     // Extract <th> / <td> cells within [tr_start, tr_end)
     uint32_t cell_count = 0u;
     uint32_t cp = tr_start;
     uint32_t row_start_len = tlen;
     while (cp < tr_end) {
      uint32_t cs = UINT32_MAX;
      bool is_th = false;
      while (cp + 3u < tr_end) {
       if (src[cp] == '<' && (ci_eq(src + cp + 1u, 2u, "th") || ci_eq(src + cp + 1u, 2u, "td")) &&
           (is_ws_ch(src[cp + 3u]) || src[cp + 3u] == '>')) {
        is_th = ci_eq(src + cp + 1u, 2u, "th");
        uint32_t gt = cp + 3u;
        while (gt < tr_end && src[gt] != '>') ++gt;
        if (gt < tr_end) { cs = gt + 1u; cp = cs; break; }
       }
       ++cp;
      }
      if (cs == UINT32_MAX) break;
      uint32_t ce = tr_end;
      const char* close_tag = is_th ? "th" : "td";
      for (uint32_t q = cs; q + 4u < tr_end; ++q) {
       if (src[q] == '<' && src[q + 1u] == '/' && ci_eq(src + q + 2u, 2u, close_tag) &&
           (src[q + 4u] == '>' || is_ws_ch(src[q + 4u]))) {
        ce = q;
        break;
       }
      }
      if (cell_count == 0u) {
       if (row_count > 0u) push_ch('\n');
       push_lit("| ");
      } else {
       push_lit(" | ");
      }
      // Strip inner HTML tags, collapse whitespace, decode common entities, escape '|'
      bool prev_sp = true;
      for (uint32_t k = cs; k < ce; ) {
       if (src[k] == '<') {
        while (k < ce && src[k] != '>') ++k;
        if (k < ce) ++k;
        continue;
       }
       if (src[k] == '&') {
        if (k + 4u <= ce && ci_eq(src + k, 4u, "&lt;")) { push_ch('<'); prev_sp = false; k += 4u; continue; }
        if (k + 4u <= ce && ci_eq(src + k, 4u, "&gt;")) { push_ch('>'); prev_sp = false; k += 4u; continue; }
        if (k + 5u <= ce && ci_eq(src + k, 5u, "&amp;")) { push_ch('&'); prev_sp = false; k += 5u; continue; }
        if (k + 6u <= ce && ci_eq(src + k, 6u, "&quot;")) { push_ch('"'); prev_sp = false; k += 6u; continue; }
        if (k + 6u <= ce && ci_eq(src + k, 6u, "&nbsp;")) { if (!prev_sp) { push_ch(' '); prev_sp = true; } k += 6u; continue; }
       }
       if (is_ws_ch(src[k])) {
        if (!prev_sp) { push_ch(' '); prev_sp = true; }
        ++k;
        continue;
       }
       if (src[k] == '|') { push_lit("\\|"); prev_sp = false; ++k; continue; }
       push_ch(src[k++]);
       prev_sp = false;
      }
      while (tlen > row_start_len && tbuf[tlen - 1u] == ' ') --tlen;
      tbuf[tlen] = '\0';
      ++cell_count;
      cp = (ce < tr_end) ? (ce + 5u) : tr_end;
     }
     if (cell_count > 0u) {
      push_lit(" |");
      if (row_count == 0u) {
       header_cols = cell_count;
       push_lit("\n|");
       for (uint32_t ci = 0u; ci < header_cols; ++ci) push_lit(" --- |");
      }
      ++row_count;
     }
     p = (tr_end < c) ? (tr_end + 5u) : c;
    }
    if (row_count > 0u && tbuf && tlen > 0u) {
     const uint32_t po = append_ast_text(b->doc, tbuf, tlen);
     if (po != UINT32_MAX) {
      node.kind = InlayAstTable;
      ex.synthetic = true;
      ex.pool_off = po;
      ex.pool_len = tlen;
     }
    }
    SDL_free(tbuf);
   }
   }
  }
  if (after > b->scan_cursor) b->scan_cursor = after;
  propagate_range_up(b, ls, after);
  return 0;
 }

 // Containers: MD_BLOCK_QUOTE, MD_BLOCK_ADMONITION, MD_BLOCK_UL, MD_BLOCK_OL, MD_BLOCK_LI
 if (type == MD_BLOCK_ADMONITION) {
  // Include the opening `> [!TYPE]` line before the first child text!
  uint32_t start = b->scan_cursor;
  if (f.has_text) {
   uint32_t cur = line_start_of(src, f.first_text_off, b->seg_start);
   while (cur > b->seg_start) {
    uint32_t prev = line_start_of(src, cur - 1u, b->seg_start);
    uint32_t pe = line_end_of(src, prev, b->seg_end);
    uint32_t pl = pe - prev; if (pl && src[pe - 1u] == '\r') --pl;
    const uint32_t st = strip_quote_prefix_on_line(src, prev, prev + pl, uint16_t(node.quote_depth));
    if (starts(src + st, (prev + pl) - st, "[!")) {
     start = prev;
     break;
    }
    if (st == prev) break;
    cur = prev;
   }
   const uint32_t end = excl_end_to_line_end_nl(src, f.first_text_off, f.last_text_end, b->seg_end);
   node.src_offset = start;
   node.src_length = end > start ? end - start : 0u;
   ex.content_off = strip_quote_prefix_on_line(src, start, end, uint16_t(node.quote_depth));
   ex.content_len = end > ex.content_off ? end - ex.content_off : 0u;
   if (end > b->scan_cursor) b->scan_cursor = end;
   propagate_range_up(b, start, end);
  } else {
   // Empty admonition containing only `> [!NOTE]`
   uint32_t p = b->scan_cursor;
   while (p < b->seg_end) {
    uint32_t e = line_end_of(src, p, b->seg_end);
    uint32_t l = e - p; if (l && src[e - 1u] == '\r') --l;
    const uint32_t st = strip_quote_prefix_on_line(src, p, p + l, uint16_t(node.quote_depth));
    const uint32_t after = e < b->seg_end ? e + 1u : e;
    if (starts(src + st, (p + l) - st, "[!")) {
     node.src_offset = p;
     node.src_length = after - p;
     ex.content_off = st;
     ex.content_len = after - st;
     b->scan_cursor = after;
     propagate_range_up(b, p, after);
     break;
    }
    p = after;
   }
  }
  return 0;
 }

 if (f.has_own_text) {
  const uint32_t ols = line_start_of(src, f.own_first_off, b->seg_start);
  const uint32_t oend = excl_end_to_line_end_nl(src, f.own_first_off, f.own_last_end, b->seg_end);
  ex.own_off = ols;
  ex.own_len = oend - ols;
 }
 if (f.has_text) {
  const uint32_t ls = line_start_of(src, f.first_text_off, b->seg_start);
  const uint32_t end = excl_end_to_line_end_nl(src, f.first_text_off, f.last_text_end, b->seg_end);
  node.src_offset = ls;
  node.src_length = end - ls;
  ex.content_off = (type == MD_BLOCK_QUOTE)
   ? strip_quote_prefix_on_line(src, ls, end, uint16_t(node.quote_depth))
   : ls;
  ex.content_len = end > ex.content_off ? end - ex.content_off : 0u;
  if (end > b->scan_cursor) b->scan_cursor = end;
  propagate_range_up(b, ls, end);
 }
 return 0;
}

bool emit_block(InlayDoc* d, const InlayBlock& blk, const InlayBlockMeta& meta) noexcept {
 if (!reserve_blocks(d, d->block_count + 1u)) return false;
 const uint32_t bi = d->block_count++;
 d->blocks[bi] = blk;
 d->block_meta[bi] = meta;
 if (meta.ast_index >= 0 && uint32_t(meta.ast_index) < d->ast_node_count) {
  d->ast_nodes[meta.ast_index].block_index = bi;
 }
 return true;
}

int32_t next_ast_node(const InlayAstNode* nodes, int32_t root, int32_t idx, bool descend) noexcept {
 if (descend && nodes[idx].first_child >= 0) return nodes[idx].first_child;
 while (idx != root) {
  if (nodes[idx].next_sibling >= 0) return nodes[idx].next_sibling;
  idx = nodes[idx].parent;
 }
 return -1;
}

void collect_list_items(MdBuilder* b, int32_t list_idx) noexcept {
 InlayDoc* d = b->doc;
 const auto* nodes = d->ast_nodes;
 for (int32_t c = nodes[list_idx].first_child; c >= 0; c = next_ast_node(nodes, list_idx, c, true)) {
  const auto& li = nodes[c];
  if (li.kind != InlayAstLi) continue;
  // Find direct paragraph child (if any) for this item's own text line(s).
  int32_t p_idx = -1;
  for (int32_t gc = li.first_child; gc >= 0; gc = d->ast_nodes[gc].next_sibling) {
   if (d->ast_nodes[gc].kind == InlayAstParagraph) { p_idx = gc; break; }
  }
  const auto& li_ex = b->extra_for(c);
  const uint32_t line_off = p_idx >= 0 ? d->ast_nodes[p_idx].src_offset
   : (li_ex.own_len > 0u ? li_ex.own_off : li.src_offset);
  const uint32_t line_len = p_idx >= 0 ? d->ast_nodes[p_idx].src_length
   : (li_ex.own_len > 0u ? li_ex.own_len : li.src_length);
  if (line_len > 0u && reserve_list_items(d, d->list_item_count + 1u)) {
   InlayListItemMeta m = {};
   m.line_offset = line_off;
   m.line_length = line_len;
   m.content_offset = line_off;
   m.content_length = line_len;
   m.ordinal = li.ordinal;
   m.task_mark_offset = li.task_mark_offset;
   m.ast_index = c;
   m.list_depth = li.list_depth;
   m.ordered = (li.flags & INLAY_BLOCK_FLAG_ORDERED) ? 1u : 0u;
   m.is_task = (li.flags & INLAY_BLOCK_FLAG_TASK) ? 1u : 0u;
   m.checked = (li.flags & INLAY_BLOCK_FLAG_CHECKED) ? 1u : 0u;
   d->list_items[d->list_item_count++] = m;
  }
 }
}

bool list_has_task_item(const InlayDoc* d, int32_t list_idx) noexcept {
 const auto& list = d->ast_nodes[list_idx];
 for (int32_t c = list.first_child; c >= 0; c = d->ast_nodes[c].next_sibling) {
  if (d->ast_nodes[c].flags & INLAY_BLOCK_FLAG_TASK) return true;
 }
 return false;
}

bool simple_quote_or_alert(const InlayDoc* d, int32_t q_idx) noexcept {
 const auto& q = d->ast_nodes[q_idx];
 if (q.quote_depth != 1u || q.list_depth != 0u) return false;
 const int32_t c = q.first_child;
 if (c < 0) return q.kind == InlayAstAlert;
 const auto& child = d->ast_nodes[c];
 return child.next_sibling < 0 && child.kind == InlayAstParagraph;
}

bool project_ast_node(MdBuilder* b, int32_t idx) noexcept {
 InlayDoc* d = b->doc;
 const auto& n = d->ast_nodes[idx];
 const auto& ex = b->extra_for(idx);
 auto make_base = [&](InlayBlockKind kind) noexcept {
  InlayBlock blk = {};
  blk.kind = kind;
  blk.offset = n.src_offset;
  blk.length = n.src_length;
  blk.content_offset = ex.content_off ? ex.content_off : n.src_offset;
  blk.content_length = ex.content_len ? ex.content_len : n.src_length;
  blk.level = n.level;
  blk.parent_index = n.parent >= 0 && d->ast_nodes[n.parent].kind != InlayAstDoc ? n.parent : -1;
  blk.depth = n.depth;
  blk.quote_depth = n.quote_depth;
  blk.list_depth = n.list_depth;
  blk.alert_kind = n.alert_kind;
  blk.flags = n.flags;
  blk.list_ordinal = n.ordinal;
  blk.task_mark_offset = n.task_mark_offset;
  return blk;
 };

 switch (n.kind) {
  case InlayAstDoc:
   return true;

  case InlayAstQuote:
  case InlayAstAlert: {
   if (simple_quote_or_alert(d, idx)) {
    InlayBlock blk = make_base(n.kind == InlayAstAlert ? INLAY_ALERT : INLAY_BLOCKQUOTE);
    blk.content_offset = ex.content_off;
    blk.content_length = ex.content_len;
    InlayBlockMeta meta = {idx, 0, 0, 0, 0};
    emit_block(d, blk, meta);
    break;
   }
   if (n.kind == InlayAstAlert) {
    // Emit a dedicated alert title header block for complex multi-block alerts!
    const char* tag = alert_tag_name(n.alert_kind);
    const uint32_t tlen = uint32_t(std::strlen(tag));
    uint32_t h_off = ex.content_off;
    uint32_t h_end = line_end_with_nl(d->source, n.src_offset, b->seg_end);
    InlayBlock hdr = make_base(INLAY_ALERT);
    hdr.length = h_end > hdr.offset ? h_end - hdr.offset : 0u;
    if (h_off < h_end && starts(d->source + h_off, h_end - h_off, "[!")) {
     hdr.content_offset = h_off;
     hdr.content_length = h_end - h_off;
     InlayBlockMeta meta = {idx, 0, 0, 0, 0};
     emit_block(d, hdr, meta);
    } else {
     const uint32_t po = append_ast_text(d, tag, tlen);
     if (po != UINT32_MAX) {
      hdr.flags |= INLAY_BLOCK_FLAG_SYNTHETIC;
      hdr.content_offset = 0;
      hdr.content_length = tlen;
      InlayBlockMeta meta = {idx, 0, 0, po, tlen};
      emit_block(d, hdr, meta);
     }
    }
   }
   return true;
  }

  case InlayAstUl:
  case InlayAstOl: {
   if (ex.pure_list) {
    const uint32_t first_item = d->list_item_count;
    collect_list_items(b, idx);
    const uint32_t item_cnt = d->list_item_count - first_item;
    const bool is_task = list_has_task_item(d, idx);
    InlayBlock blk = make_base(is_task ? INLAY_TASK_LIST : INLAY_LIST);
    blk.content_offset = n.src_offset;
    blk.content_length = n.src_length;
    if (is_task) blk.flags |= INLAY_BLOCK_FLAG_TASK;
    InlayBlockMeta meta = {idx, first_item, item_cnt, 0, 0};
    emit_block(d, blk, meta);
    break;
   }
   return true;
  }

  case InlayAstLi: {
   if (ex.own_len > 0u) {
    // Tight list item with direct text before nested code/table/list children.
    b->extra_for(idx).list_marker_emitted = true;
    const bool is_task = (n.flags & INLAY_BLOCK_FLAG_TASK) != 0;
    const uint32_t first_item = d->list_item_count;
    if (reserve_list_items(d, d->list_item_count + 1u)) {
     InlayListItemMeta m = {};
     m.line_offset = ex.own_off;
     m.line_length = ex.own_len;
     m.content_offset = ex.own_off;
     m.content_length = ex.own_len;
     m.ordinal = n.ordinal;
     m.task_mark_offset = n.task_mark_offset;
     m.ast_index = idx;
     m.list_depth = n.list_depth;
     m.ordered = (n.flags & INLAY_BLOCK_FLAG_ORDERED) ? 1u : 0u;
     m.is_task = is_task ? 1u : 0u;
     m.checked = (n.flags & INLAY_BLOCK_FLAG_CHECKED) ? 1u : 0u;
     d->list_items[d->list_item_count++] = m;
    }
    InlayBlock blk = make_base(is_task ? INLAY_TASK_LIST : INLAY_LIST);
    blk.offset = ex.own_off;
    blk.length = ex.own_len;
    blk.content_offset = ex.own_off;
    blk.content_length = ex.own_len;
    InlayBlockMeta meta = {idx, first_item, d->list_item_count - first_item, 0, 0};
    emit_block(d, blk, meta);
   }
   return true;
  }

  case InlayAstHeading: {
   InlayBlock blk = make_base(INLAY_HEADING);
   blk.content_offset = ex.content_off;
   blk.content_length = ex.content_len;
   blk.complete = ex.closed_nl;
   InlayBlockMeta meta = {idx, 0, 0, 0, 0};
   emit_block(d, blk, meta);
   break;
  }

  case InlayAstCode: {
   InlayBlock blk = make_base(INLAY_CODE_BLOCK);
   blk.level = ex.fence_len;
   blk.language_offset = ex.lang_off;
   blk.language_length = ex.lang_len;
   blk.complete = ex.closed_nl;
   InlayBlockMeta meta = {idx, 0, 0, 0, 0};
   if (ex.synthetic) {
    blk.flags |= INLAY_BLOCK_FLAG_SYNTHETIC;
    blk.content_offset = 0;
    blk.content_length = ex.pool_len;
    meta.pool_offset = ex.pool_off;
    meta.pool_length = ex.pool_len;
   } else {
    blk.content_offset = ex.content_off;
    blk.content_length = ex.content_len;
   }
   emit_block(d, blk, meta);
   break;
  }

  case InlayAstTable: {
   InlayBlock blk = make_base(INLAY_TABLE);
   InlayBlockMeta meta = {idx, 0, 0, 0, 0};
   if (ex.synthetic) {
    blk.flags |= INLAY_BLOCK_FLAG_SYNTHETIC;
    blk.content_offset = 0;
    blk.content_length = ex.pool_len;
    meta.pool_offset = ex.pool_off;
    meta.pool_length = ex.pool_len;
   } else {
    blk.content_offset = ex.content_off;
    blk.content_length = ex.content_len;
   }
   emit_block(d, blk, meta);
   break;
  }

  case InlayAstThematicBreak: {
   InlayBlock blk = make_base(INLAY_THEMATIC_BREAK);
   blk.content_offset = ex.content_off;
   blk.content_length = ex.content_len;
   blk.complete = ex.closed_nl;
   InlayBlockMeta meta = {idx, 0, 0, 0, 0};
   emit_block(d, blk, meta);
   break;
  }

  case InlayAstImage: {
   InlayBlock blk = make_base(INLAY_IMAGE);
   blk.content_offset = ex.content_off;
   blk.content_length = ex.content_len;
   blk.language_offset = ex.img_src_off;
   blk.language_length = ex.img_src_len;
   blk.complete = ex.closed_nl;
   InlayBlockMeta meta = {idx, 0, 0, 0, 0};
   emit_block(d, blk, meta);
   break;
  }

  case InlayAstParagraph: {
   if (n.parent >= 0 && d->ast_nodes[n.parent].kind == InlayAstLi && !b->extra_for(n.parent).list_marker_emitted) {
    b->extra_for(n.parent).list_marker_emitted = true;
    const auto& li = d->ast_nodes[n.parent];
    const bool is_task = (li.flags & INLAY_BLOCK_FLAG_TASK) != 0;
    const uint32_t first_item = d->list_item_count;
    if (reserve_list_items(d, d->list_item_count + 1u)) {
     InlayListItemMeta m = {};
     m.line_offset = n.src_offset;
     m.line_length = n.src_length;
     m.content_offset = n.src_offset;
     m.content_length = n.src_length;
     m.ordinal = li.ordinal;
     m.task_mark_offset = li.task_mark_offset;
     m.ast_index = n.parent;
     m.list_depth = li.list_depth;
     m.ordered = (li.flags & INLAY_BLOCK_FLAG_ORDERED) ? 1u : 0u;
     m.is_task = is_task ? 1u : 0u;
     m.checked = (li.flags & INLAY_BLOCK_FLAG_CHECKED) ? 1u : 0u;
     d->list_items[d->list_item_count++] = m;
    }
    InlayBlock blk = make_base(is_task ? INLAY_TASK_LIST : INLAY_LIST);
    blk.flags = li.flags;
    blk.list_ordinal = li.ordinal;
    blk.task_mark_offset = li.task_mark_offset;
    blk.list_depth = li.list_depth;
    InlayBlockMeta meta = {idx, first_item, d->list_item_count - first_item, 0, 0};
    emit_block(d, blk, meta);
   } else {
    const InlayBlockKind k = n.quote_depth > 0u
     ? (n.alert_kind != INLAY_ALERT_NONE ? INLAY_ALERT : INLAY_BLOCKQUOTE)
     : INLAY_PARAGRAPH;
    InlayBlock blk = make_base(k);
    blk.content_offset = n.src_offset;
    blk.content_length = n.src_length;
    InlayBlockMeta meta = {idx, 0, 0, 0, 0};
    emit_block(d, blk, meta);
   }
   break;
  }

  default: break;
 }
 return false;
}

void run_md4c_segment(InlayDoc* d, uint32_t seg_start, uint32_t seg_end, bool at_eof) noexcept {
 if (seg_end <= seg_start) return;
 MdBuilder builder = {};
 builder.doc = d;
 builder.seg_start = seg_start;
 builder.seg_end = seg_end;
 builder.at_eof = at_eof;
 builder.ast_base = d->ast_node_count;
 builder.scan_cursor = seg_start;
 builder.stack = builder.inline_stack;
 builder.stack_cap = 16u;
 builder.extras = builder.inline_extras;
 builder.extra_cap = 64u;

 const uint32_t seg_len = seg_end - seg_start;
 (void)seg_len;

 MD_PARSER parser = {};
 parser.abi_version = 0;
 parser.flags = MD_FLAG_TABLES | MD_FLAG_TASKLISTS | MD_FLAG_ADMONITIONS |
                MD_FLAG_NOINDENTEDCODEBLOCKS | MD_FLAG_BLOCKONLY;
 parser.enter_block = md_enter_block;
 parser.leave_block = md_leave_block;
 parser.enter_span = nullptr;
 parser.leave_span = nullptr;
 parser.text = md_text;

 const int rc = md_parse(d->source + seg_start, seg_end - seg_start, &parser, &builder);
 if (rc == 0 && !builder.failed && d->ast_node_count > builder.ast_base) {
  const int32_t root = int32_t(builder.ast_base);
  for (int32_t idx = root; idx >= 0;) {
   const bool descend = project_ast_node(&builder, idx);
   idx = next_ast_node(d->ast_nodes, root, idx, descend);
  }
 }
 if (builder.stack_heap) SDL_free(builder.stack);
 if (builder.extras_heap) SDL_free(builder.extras);
}

bool has_blank_line_between(const char* src, uint32_t from, uint32_t to, uint32_t* out_after_blank) noexcept {
 if (from >= to) return false;
 const char c0 = src[from];
 if (c0 != '\n' && c0 != '\r' && c0 != ' ' && c0 != '\t') return false;
 if (c0 == '\n') {
  uint32_t cur = from + 1u;
  while (cur < to) {
   const char cn = src[cur];
   if (cn != '\n' && cn != '\r' && cn != ' ' && cn != '\t') break;
   if (cn == '\n') { ++cur; continue; }
   const uint32_t ce = line_end_of(src, cur, to);
   if (ce >= to) break;
   uint32_t cl = ce - cur;
   if (cl && src[ce - 1u] == '\r') --cl;
   if (!is_blank_line(src + cur, cl)) break;
   cur = ce + 1u;
  }
  if (out_after_blank) *out_after_blank = cur;
  return true;
 }
 const uint32_t e = line_end_of(src, from, to);
 if (e >= to) return false;
 uint32_t l = e - from;
 if (l && src[e - 1u] == '\r') --l;
 if (is_blank_line(src + from, l)) {
  uint32_t cur = e + 1u;
  while (cur < to) {
   const char cn = src[cur];
   if (cn != '\n' && cn != '\r' && cn != ' ' && cn != '\t') break;
   if (cn == '\n') { ++cur; continue; }
   const uint32_t ce = line_end_of(src, cur, to);
   if (ce >= to) break;
   uint32_t cl = ce - cur;
   if (cl && src[ce - 1u] == '\r') --cl;
   if (!is_blank_line(src + cur, cl)) break;
   cur = ce + 1u;
  }
  if (out_after_blank) *out_after_blank = cur;
  return true;
 }
 return false;
}

struct PoolOffsets {
 uint32_t list_items;
 uint32_t text;
};

PoolOffsets* collect_suffix_pool_offsets(const InlayDoc* d, uint32_t first) noexcept {
 auto* offsets = static_cast<PoolOffsets*>(SDL_malloc(size_t(d->block_count - first) * sizeof(PoolOffsets)));
 if (!offsets) return nullptr;
 PoolOffsets earliest = {UINT32_MAX, UINT32_MAX};
 for (uint32_t i = d->block_count; i > first;) {
  const auto& meta = d->block_meta[--i];
  if (meta.list_item_count && meta.list_item_first < earliest.list_items) earliest.list_items = meta.list_item_first;
  if ((d->blocks[i].flags & INLAY_BLOCK_FLAG_SYNTHETIC) && meta.pool_offset < earliest.text) earliest.text = meta.pool_offset;
  offsets[i - first] = earliest;
 }
 return offsets;
}

static bool blank_line_breaks_top_level(const char* src, uint32_t size, uint32_t after_blank,
                                        uint32_t* out_next_nonblank) noexcept {
 uint32_t nb = after_blank;
 while (nb < size) {
  const uint32_t nbe = line_end_of(src, nb, size);
  uint32_t nbl = nbe - nb;
  if (nbl && src[nbe - 1u] == '\r') --nbl;
  if (!is_blank_line(src + nb, nbl)) break;
  if (nbe >= size) { nb = size; break; }
  nb = nbe + 1u;
 }
 if (nb >= size) return false;
 const uint32_t nbe = line_end_of(src, nb, size);
 uint32_t nbl = nbe - nb;
 if (nbl && src[nbe - 1u] == '\r') --nbl;
 const char nc = src[nb];
 if (nbe >= size || nc == ' ' || nc == '\t' || is_list_starter_line(src + nb, nbl)) return false;
 if (out_next_nonblank) *out_next_nonblank = nb;
 return true;
}

void parse_tail(InlayDoc* d, uint32_t ref_scan_from = UINT32_MAX) noexcept {
 bool check_refs = ref_scan_from < d->source_size;
restart_parse_tail:
 if (d->has_ref_defs && d->tail_start == 0u) {
  d->ast_text_size = 0;
  scan_ref_defs(d);
  d->frozen_ast_text_size = d->ast_text_size;
 }
 d->block_count = d->frozen_count;
 d->ast_node_count = d->frozen_ast_count;
 d->list_item_count = d->frozen_list_item_count;
 d->ast_text_size = d->frozen_ast_text_size;

 const uint32_t start_blocks = d->block_count;
 uint32_t pos = d->tail_start;
 uint32_t md_seg_start = pos;
 bool in_code = false;
 bool seg_has_html = false;
 char fence_ch = 0;
 uint32_t fence_len = 0;

 while (pos < d->source_size) {
  const uint32_t end = line_end_of(d->source, pos, d->source_size);
  const bool full = end < d->source_size;
  uint32_t len = end - pos;
  if (len && d->source[end - 1u] == '\r') --len;
  const char* line = d->source + pos;
  const uint32_t after = full ? end + 1u : end;

  if (in_code) {
   uint32_t ci = 0;
   while (ci < len && ci < 3u && line[ci] == ' ') ++ci;
   if (ci < len && line[ci] == fence_ch && is_code_fence_close(line, len, fence_ch, fence_len)) in_code = false;
   pos = after;
   continue;
  }

  uint32_t ind = 0;
  while (ind < len && ind < 3u && line[ind] == ' ') ++ind;
  const uint32_t n = len - ind;
  if (n == 0u) {
   if (pos == md_seg_start) {
    md_seg_start = after;
   } else if (full && !seg_has_html) {
    uint32_t nb = 0u;
    if (blank_line_breaks_top_level(d->source, d->source_size, after, &nb)) {
     run_md4c_segment(d, md_seg_start, after, false);
     md_seg_start = nb;
     seg_has_html = false;
     pos = nb;
     continue;
    }
   }
   pos = after;
   continue;
  }
  const char* s = line + ind;
  const char lead = s[0];
  if (pos > md_seg_start && lead == '<') seg_has_html = true;

  if (pos == md_seg_start) {
   const uint8_t ulead = static_cast<uint8_t>(lead);
   if (ind == 0u && full &&
       ((ulead >= 'A' && ulead <= 'Z') || (ulead >= 'a' && ulead <= 'z') || ulead >= 0x80u) &&
       after < d->source_size &&
       (d->source[after] == '\n' ||
        (d->source[after] == '\r' && after + 1u < d->source_size && d->source[after + 1u] == '\n'))) {
    InlayBlock blk = {};
    blk.kind = INLAY_PARAGRAPH;
    blk.offset = pos;
    blk.length = after - pos;
    blk.content_offset = pos;
    blk.content_length = after - pos;
    blk.complete = true;
    blk.parent_index = -1;
    blk.task_mark_offset = UINT32_MAX;
    emit_block(d, blk, {-1, 0, 0, 0, 0});
    pos = after;
    md_seg_start = after;
    continue;
   }

   if (lead == '#') {
    uint32_t h = 0u;
    while (h < n && h < 7u && s[h] == '#') ++h;
    if (h >= 1u && h <= 6u && h < n && (s[h] == ' ' || s[h] == '\t')) {
     const uint32_t co = pos + ind + h + 1u;
     const uint32_t ce = pos + len;
     bool has_non_hash = false;
     for (uint32_t k = co; k < ce; ++k) {
      if (d->source[k] != ' ' && d->source[k] != '\t' && d->source[k] != '#') {
       has_non_hash = true;
       break;
      }
     }
     if (has_non_hash) {
      InlayBlock blk = {};
      blk.kind = INLAY_HEADING;
      blk.offset = pos;
      blk.length = after - pos;
      blk.content_offset = co;
      blk.content_length = ce - co;
      blk.level = uint16_t(h);
      blk.complete = full;
      blk.parent_index = -1;
      blk.task_mark_offset = UINT32_MAX;
      emit_block(d, blk, {-1, 0, 0, 0, 0});
      pos = after;
      md_seg_start = after;
      continue;
     }
    }
   }

   if ((lead == '`' || lead == '~') && is_code_fence_open(line, len, &fence_ch, &fence_len, nullptr)) {
    uint32_t lo = ind + fence_len;
    uint32_t le_trim = len;
    while (lo < le_trim && line[lo] == ' ') ++lo;
    while (le_trim > lo && line[le_trim - 1u] == ' ') --le_trim;
    uint32_t lang_end = lo;
    bool simple_lang = true;
    while (lang_end < le_trim && line[lang_end] != ' ' && line[lang_end] != '\t') {
     if (line[lang_end] == '\\' || line[lang_end] == '&') { simple_lang = false; break; }
     ++lang_end;
    }
    if (simple_lang) {
     const uint32_t lang_off = (lang_end > lo) ? (pos + lo) : 0u;
     const uint32_t lang_len = lang_end - lo;
     const uint32_t after_open = after;
     uint32_t content_len = 0u;
     uint32_t block_end = after_open;
     bool closed_nl = false;
     uint32_t scan = after_open;
     while (scan < d->source_size) {
      const uint32_t ce = line_end_of(d->source, scan, d->source_size);
      uint32_t cl = ce - scan;
      if (cl && d->source[ce - 1u] == '\r') --cl;
      const uint32_t cafter = ce < d->source_size ? ce + 1u : ce;
      uint32_t ci = 0u;
      while (ci < cl && ci < 3u && d->source[scan + ci] == ' ') ++ci;
      if (ci < cl && d->source[scan + ci] == fence_ch && is_code_fence_close(d->source + scan, cl, fence_ch, fence_len)) {
       content_len = scan - after_open;
       block_end = cafter;
       closed_nl = ce < d->source_size;
       break;
      }
      content_len = cafter - after_open;
      block_end = cafter;
      scan = cafter;
     }
     InlayBlock blk = {};
     blk.kind = INLAY_CODE_BLOCK;
     blk.offset = pos;
     blk.length = block_end - pos;
     blk.content_offset = after_open;
     blk.content_length = content_len;
     blk.language_offset = lang_off;
     blk.language_length = lang_len;
     blk.level = uint16_t(fence_len);
     blk.complete = closed_nl;
     blk.parent_index = -1;
     blk.task_mark_offset = UINT32_MAX;
     emit_block(d, blk, {-1, 0, 0, 0, 0});
     pos = block_end;
     md_seg_start = block_end;
     continue;
    }
   }

   if (ind == 0u && full && (lead == '-' || lead == '*' || lead == '+') && n >= 2u && s[1] == ' ') {
    const char marker = lead;
    uint32_t scan = pos;
    uint32_t item_count = 0u;
    bool any_task = false;
    bool ok_fast_list = true;
    bool closed_by_blank = false;
    const uint32_t first_li = d->list_item_count;
    while (scan < d->source_size) {
     const uint32_t le = line_end_of(d->source, scan, d->source_size);
     const bool lfull = le < d->source_size;
     uint32_t ll = le - scan;
     if (ll && d->source[le - 1u] == '\r') --ll;
     const uint32_t lafter = lfull ? le + 1u : le;
     const char* lp = d->source + scan;
     if (is_blank_line(lp, ll)) {
      if (!lfull || !blank_line_breaks_top_level(d->source, d->source_size, lafter, nullptr)) {
       ok_fast_list = false;
      } else {
       closed_by_blank = true;
      }
      break;
     }
     if (!lfull || ll < 3u || lp[0] != marker || lp[1] != ' ' || is_thematic_break_line(lp, ll)) {
      ok_fast_list = false;
      break;
     }
     uint32_t body = 2u;
     while (body < ll && lp[body] == ' ') ++body;
     bool is_task = false;
     bool checked = false;
     uint32_t task_off = UINT32_MAX;
     if (body + 3u <= ll && body <= 4u && lp[body] == '[' &&
         (lp[body + 1u] == 'x' || lp[body + 1u] == 'X' || lp[body + 1u] == ' ') &&
         lp[body + 2u] == ']' && (body + 3u == ll || lp[body + 3u] == ' ' || lp[body + 3u] == '\t')) {
      is_task = true;
      checked = (lp[body + 1u] == 'x' || lp[body + 1u] == 'X');
      task_off = scan + body + 1u;
      body += 3u;
      while (body < ll && (lp[body] == ' ' || lp[body] == '\t')) ++body;
     }
     if (body >= ll) { ok_fast_list = false; break; }
     const uint8_t bc = static_cast<uint8_t>(lp[body]);
     if (!((bc >= 'A' && bc <= 'Z') || (bc >= 'a' && bc <= 'z') || (bc >= '0' && bc <= '9') || bc >= 0x80u)) {
      ok_fast_list = false;
      break;
     }
     if (!reserve_list_items(d, d->list_item_count + 1u)) { ok_fast_list = false; break; }
     InlayListItemMeta m = {};
     m.line_offset = scan;
     m.line_length = lafter - scan;
     m.content_offset = scan;
     m.content_length = lafter - scan;
     m.ordinal = 0u;
     m.task_mark_offset = task_off;
     m.ast_index = -1;
     m.list_depth = 1u;
     m.ordered = 0u;
     m.is_task = is_task ? 1u : 0u;
     m.checked = checked ? 1u : 0u;
     d->list_items[d->list_item_count++] = m;
     if (is_task) any_task = true;
     ++item_count;
     scan = lafter;
    }
    if (ok_fast_list && closed_by_blank && item_count > 0u) {
     InlayBlock blk = {};
     blk.kind = any_task ? INLAY_TASK_LIST : INLAY_LIST;
     blk.offset = pos;
     blk.length = scan - pos;
     blk.content_offset = pos;
     blk.content_length = scan - pos;
     blk.list_depth = 1u;
     if (any_task) blk.flags |= INLAY_BLOCK_FLAG_TASK;
     blk.complete = true;
     blk.parent_index = -1;
     blk.task_mark_offset = UINT32_MAX;
     emit_block(d, blk, {-1, first_li, item_count, 0, 0});
     pos = scan;
     md_seg_start = scan;
     continue;
    }
    d->list_item_count = first_li;
   }
  }

  if (lead == '<') seg_has_html = true;
  if (lead != '`' && lead != '~' && lead != '$' && lead != '\\' && lead != '<' && lead != '[') {
   pos = after;
   continue;
  }

  if ((lead == '`' || lead == '~') && is_code_fence_open(line, len, &fence_ch, &fence_len, nullptr)) {
   in_code = true;
   pos = after;
   continue;
  }

  if (check_refs && pos >= ref_scan_from && lead == '[' && line_looks_like_ref_def(line, len)) {
   d->has_ref_defs = true;
   d->frozen_count = 0;
   d->frozen_ast_count = 0;
   d->frozen_list_item_count = 0;
   d->frozen_ast_text_size = 0;
   d->tail_start = 0;
   for (uint32_t vi = 0; vi < d->view_count; ++vi) {
    d->views[vi].width = 0;
   }
   check_refs = false;
   goto restart_parse_tail;
  }

  // Special block 1: Display math block ($$ ... $$ or \[ ... \])
  if ((lead == '$' || lead == '\\') && (starts(s, n, "$$") || starts(s, n, "\\["))) {
   if (pos > md_seg_start) { run_md4c_segment(d, md_seg_start, pos, false); seg_has_html = false; }
   const bool bracket = s[0] == '\\';
   const char* close = bracket ? "\\]" : "$$";
   const uint32_t open_off = pos;
   const uint32_t content_off = pos + ind + 2u;
   uint32_t content_len = 0;
   uint32_t block_end = after;
   bool closed = false;

   uint32_t trimmed = len;
   while (trimmed && (line[trimmed - 1u] == ' ' || line[trimmed - 1u] == '\t')) --trimmed;
   if (trimmed >= ind + 4u && std::memcmp(line + trimmed - 2u, close, 2) == 0) {
    content_len = (pos + trimmed - 2u) - content_off;
    closed = full;
   } else {
    uint32_t scan = after;
    content_len = after - content_off;
    while (scan < d->source_size) {
     const uint32_t se = line_end_of(d->source, scan, d->source_size);
     const bool sfull = se < d->source_size;
     uint32_t sl = se - scan;
     if (sl && d->source[se - 1u] == '\r') --sl;
     const uint32_t safter = sfull ? se + 1u : se;
     uint32_t sind = 0;
     while (sind < sl && sind < 3u && d->source[scan + sind] == ' ') ++sind;
     if (starts(d->source + scan + sind, sl - sind, close)) {
      content_len = scan - content_off;
      block_end = safter;
      closed = sfull;
      break;
     }
     block_end = safter;
     content_len = safter - content_off;
     scan = safter;
    }
   }
   const int32_t ast_idx = alloc_ast_node(d, InlayAstMathBlock, -1);
   if (ast_idx >= 0) {
    d->ast_nodes[ast_idx].src_offset = open_off;
    d->ast_nodes[ast_idx].src_length = block_end - open_off;
   }
   InlayBlock blk = {};
   blk.kind = INLAY_MATH_BLOCK;
   blk.offset = open_off;
   blk.length = block_end - open_off;
   blk.content_offset = content_off;
   blk.content_length = content_len;
   blk.level = bracket ? 1u : 0u;
   blk.complete = closed;
   blk.parent_index = -1;
   blk.task_mark_offset = UINT32_MAX;
   emit_block(d, blk, {ast_idx, 0, 0, 0, 0});
   pos = block_end;
   md_seg_start = block_end;
   continue;
  }

  // Special block 2: <details> ... </details>
  if (lead == '<' && starts(s, n, "<details")) {
   if (pos > md_seg_start) { run_md4c_segment(d, md_seg_start, pos, false); seg_has_html = false; }
   const uint32_t open_off = pos;
   uint32_t block_end = after;
   bool closed = false;
   bool close_on_open = false;
   uint32_t open_gt = 8u;
   char in_quote = '\0';
   while (open_gt < n) {
    const char ch = s[open_gt++];
    if (in_quote) { if (ch == in_quote) in_quote = '\0'; }
    else if (ch == '"' || ch == '\'') in_quote = ch;
    else if (ch == '>') break;
   }
   for (uint32_t ci = open_gt; ci + 10u <= n; ++ci) {
    if (std::memcmp(s + ci, "</details>", 10u) == 0) {
     close_on_open = true;
     break;
    }
   }
   if (close_on_open) {
    closed = full;
   } else {
    uint32_t scan = after;
    while (scan < d->source_size) {
     const uint32_t se = line_end_of(d->source, scan, d->source_size);
     const bool sfull = se < d->source_size;
     uint32_t sl = se - scan;
     if (sl && d->source[se - 1u] == '\r') --sl;
     const uint32_t safter = sfull ? se + 1u : se;
     uint32_t sind = 0;
     while (sind < sl && sind < 3u && d->source[scan + sind] == ' ') ++sind;
     block_end = safter;
     if (starts(d->source + scan + sind, sl - sind, "</details>")) {
      closed = sfull;
      break;
     }
     scan = safter;
    }
   }
   const int32_t ast_idx = alloc_ast_node(d, InlayAstDetails, -1);
   if (ast_idx >= 0) {
    d->ast_nodes[ast_idx].src_offset = open_off;
    d->ast_nodes[ast_idx].src_length = block_end - open_off;
   }
   InlayBlock blk = {};
   blk.kind = INLAY_DETAILS;
   blk.offset = open_off;
   blk.length = block_end - open_off;
   blk.content_offset = open_off;
   blk.content_length = block_end - open_off;
   blk.complete = closed;
   blk.parent_index = -1;
   blk.task_mark_offset = UINT32_MAX;
   emit_block(d, blk, {ast_idx, 0, 0, 0, 0});
   pos = block_end;
   md_seg_start = block_end;
   continue;
  }

  // Special block 3: Footnote definition [^label]: body (+ 2-space/tab continuation lines)
  uint32_t fn_ind = 0, fn_lbl_off = 0, fn_lbl_len = 0, fn_body_off = 0;
  if (lead == '[' && n >= 4u && s[1] == '^' &&
      is_footnote_def_line(line, len, &fn_ind, &fn_lbl_off, &fn_lbl_len, &fn_body_off)) {
   if (pos > md_seg_start) { run_md4c_segment(d, md_seg_start, pos, false); seg_has_html = false; }
   const uint32_t open_off = pos;
   uint32_t block_end = after;
   uint32_t scan = after;
   while (scan < d->source_size) {
    const uint32_t se = line_end_of(d->source, scan, d->source_size);
    const bool sfull = se < d->source_size;
    uint32_t sl = se - scan;
    if (sl && d->source[se - 1u] == '\r') --sl;
    const uint32_t safter = sfull ? se + 1u : se;
    if (sl >= 2u && (d->source[scan] == ' ' || d->source[scan] == '\t') &&
        !is_blank_line(d->source + scan, sl)) {
     block_end = safter;
     scan = safter;
     continue;
    }
    break;
   }
   const int32_t ast_idx = alloc_ast_node(d, InlayAstFootnote, -1);
   if (ast_idx >= 0) {
    d->ast_nodes[ast_idx].src_offset = open_off;
    d->ast_nodes[ast_idx].src_length = block_end - open_off;
   }
   InlayBlock blk = {};
   blk.kind = INLAY_FOOTNOTE;
   blk.offset = open_off;
   blk.length = block_end - open_off;
   blk.language_offset = open_off + fn_lbl_off;
   blk.language_length = fn_lbl_len;
   blk.content_offset = open_off + fn_body_off;
   blk.content_length = block_end - blk.content_offset;
   blk.parent_index = -1;
   blk.task_mark_offset = UINT32_MAX;
   emit_block(d, blk, {ast_idx, 0, 0, 0, 0});
   pos = block_end;
   md_seg_start = block_end;
   continue;
  }

  pos = after;
 }

 if (d->source_size > md_seg_start) {
  run_md4c_segment(d, md_seg_start, d->source_size, true);
 }

 // Finalize `complete` flags for newly parsed blocks and advance incremental freeze boundary.
 for (uint32_t i = start_blocks; i < d->block_count; ++i) {
  auto& blk = d->blocks[i];
  if (blk.complete || blk.kind == INLAY_CODE_BLOCK || blk.kind == INLAY_MATH_BLOCK || blk.kind == INLAY_DETAILS) {
   continue;
  }
  if (i + 1u < d->block_count || has_blank_line_between(d->source, blk.offset + blk.length, d->source_size, nullptr)) {
   blk.complete = true;
  }
 }

 // Advance frozen boundary across safe, parse-independent top-level commits!
 // Group consecutive blocks sharing the same top-level AST ancestor (e.g. a complex blockquote or list).
 // Synthetic content may be allocated in parser callbacks or when projecting blocks.
 // Cache the earliest pool reference in each suffix to check all cut points in linear time.
 const bool pools_grew = d->list_item_count != d->frozen_list_item_count ||
                        d->ast_text_size != d->frozen_ast_text_size;
 auto* const suffix_offsets = pools_grew && d->block_count - start_blocks > 1u
  ? collect_suffix_pool_offsets(d, start_blocks) : nullptr;
 uint32_t i = start_blocks;
 while (i < d->block_count) {
  // Find the top-level span starting at block i.
  uint32_t j = i + 1u;
  if (d->blocks[i].quote_depth > 0u || d->blocks[i].depth > 0u) {
   int32_t top_ast = d->block_meta[i].ast_index;
   while (top_ast >= 0 && d->ast_nodes[top_ast].parent >= 0 &&
          d->ast_nodes[d->ast_nodes[top_ast].parent].kind != InlayAstDoc) {
    top_ast = d->ast_nodes[top_ast].parent;
   }
   while (j < d->block_count) {
    int32_t next_top = d->block_meta[j].ast_index;
    while (next_top >= 0 && d->ast_nodes[next_top].parent >= 0 &&
           d->ast_nodes[d->ast_nodes[next_top].parent].kind != InlayAstDoc) {
     next_top = d->ast_nodes[next_top].parent;
    }
    if (next_top != top_ast) break;
    ++j;
   }
  }

  // Last block in this top-level unit is j - 1.
  const auto& first_blk = d->blocks[i];
  const auto& last_blk = d->blocks[j - 1u];
  uint32_t group_end = last_blk.offset + last_blk.length;
  for (uint32_t k = i; k < j; ++k) {
   const uint32_t e = d->blocks[k].offset + d->blocks[k].length;
   if (e > group_end) group_end = e;
  }
  uint32_t after_blank = group_end;
  const bool blank_after = has_blank_line_between(d->source, group_end, d->source_size, &after_blank);
  bool can_freeze = false;
  uint32_t freeze_pos = after_blank;

  if (first_blk.quote_depth == 0u && first_blk.depth == 0u && j == i + 1u) {
   const auto k = first_blk.kind;
   if ((k == INLAY_CODE_BLOCK || k == INLAY_MATH_BLOCK || k == INLAY_DETAILS ||
        k == INLAY_HEADING || k == INLAY_THEMATIC_BREAK) && first_blk.complete) {
    can_freeze = true;
    freeze_pos = blank_after ? after_blank : group_end;
   } else if ((k == INLAY_PARAGRAPH || k == INLAY_TABLE || k == INLAY_IMAGE) && blank_after) {
    can_freeze = true;
    freeze_pos = after_blank;
   } else if ((k == INLAY_LIST || k == INLAY_TASK_LIST || k == INLAY_FOOTNOTE) && blank_after && j < d->block_count) {
    // Only freeze a list/footnote after blank line once a non-indented, non-list top-level block follows!
    const uint32_t nl_end = line_end_of(d->source, after_blank, d->source_size);
    uint32_t nl_len = nl_end - after_blank;
    if (nl_len && d->source[nl_end - 1u] == '\r') --nl_len;
    const char* next_line = d->source + after_blank;
    const bool indented = nl_len > 0u && (next_line[0] == ' ' || next_line[0] == '\t');
    if (nl_end < d->source_size && !indented && !is_list_starter_line(next_line, nl_len)) {
     can_freeze = true;
     freeze_pos = after_blank;
    }
   }
  } else if (blank_after) {
   // Top-level blockquote/alert or complex list container followed by blank line.
   const bool is_list_group = (first_blk.quote_depth == 0u && first_blk.list_depth > 0u);
   if (!is_list_group) {
    can_freeze = true;
    freeze_pos = after_blank;
   } else if (j < d->block_count) {
    const uint32_t nl_end = line_end_of(d->source, after_blank, d->source_size);
    uint32_t nl_len = nl_end - after_blank;
    if (nl_len && d->source[nl_end - 1u] == '\r') --nl_len;
    const char* next_line = d->source + after_blank;
    const bool indented = nl_len > 0u && (next_line[0] == ' ' || next_line[0] == '\t');
    if (nl_end < d->source_size && !indented && !is_list_starter_line(next_line, nl_len)) {
     can_freeze = true;
     freeze_pos = after_blank;
    }
   }
  }

  if (!can_freeze) break;

  for (uint32_t k = i; k < j; ++k) d->blocks[k].complete = true;
  // Only advance frozen_count if ALL subsequent AST/list/pool entries belong strictly after j (i.e. j == d->block_count
  // OR we are freezing the prefix cleanly). Since we don't want partial-segment AST truncation mid-parse,
  // compute the exact AST/list/pool watermark for blocks [0..j)!
  if (j == d->block_count) {
   d->frozen_count = j;
   d->frozen_ast_count = d->ast_node_count;
   d->frozen_list_item_count = d->list_item_count;
   d->frozen_ast_text_size = d->ast_text_size;
   d->tail_start = freeze_pos;
  } else {
   // Check if blocks [j..block_count) were produced in the same md4c segment.
   // Keep frozen watermark safely at exact next block's AST/list/pool start.
   const uint32_t next_ast = d->block_meta[j].ast_index >= 0 ? uint32_t(d->block_meta[j].ast_index) : d->ast_node_count;
   bool safe_watermark = true;
   for (uint32_t k = i; k < j; ++k) {
    if (d->block_meta[k].ast_index >= 0 && uint32_t(d->block_meta[k].ast_index) >= next_ast) safe_watermark = false;
   }
   if (safe_watermark && freeze_pos <= d->blocks[j].offset) {
    // Also check no block in [0..j) uses ast_text past next block's pool offset, and keep ast_text watermark safe.
    uint32_t max_li = d->frozen_list_item_count;
    uint32_t max_pool = d->frozen_ast_text_size;
    for (uint32_t k = i; k < j; ++k) {
     const uint32_t li_end = d->block_meta[k].list_item_first + d->block_meta[k].list_item_count;
     if (d->block_meta[k].list_item_count && li_end > max_li) max_li = li_end;
     if (d->blocks[k].flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
      const uint32_t pe = d->block_meta[k].pool_offset + d->block_meta[k].pool_length;
      if (pe > max_pool) max_pool = pe;
     }
    }
    bool pool_ok = true;
    if (suffix_offsets) {
     const auto earliest = suffix_offsets[j - start_blocks];
     pool_ok = max_li <= earliest.list_items && max_pool <= earliest.text;
    } else if (pools_grew) {
     // Keep the same freeze decisions if the scratch allocation fails.
     for (uint32_t k = j; k < d->block_count; ++k) {
      const auto& meta = d->block_meta[k];
      if ((meta.list_item_count && meta.list_item_first < max_li) ||
          ((d->blocks[k].flags & INLAY_BLOCK_FLAG_SYNTHETIC) && meta.pool_offset < max_pool)) {
       pool_ok = false;
       break;
      }
     }
    }
    if (pool_ok) {
     d->frozen_count = j;
     d->frozen_ast_count = next_ast;
     d->frozen_list_item_count = max_li;
     d->frozen_ast_text_size = max_pool;
     d->tail_start = freeze_pos;
    } else {
     break;
    }
   } else {
    break;
   }
  }
  i = j;
 }
 SDL_free(suffix_offsets);
}
} // namespace

const InlayRefDef* inlay_doc_find_ref_def(const InlayDoc* doc, const char* label, uint32_t len) noexcept {
 if (!doc || !doc->ref_def_count || !label || !len) return nullptr;
 const RefLabelBytes key{label, len};
 const uint32_t index = doc->ref_slots[find_ref_slot(doc, key, ref_label_hash(key))];
 return index ? &doc->ref_defs[index - 1u] : nullptr;
}

extern "C" {
INLAY_API InlayDoc* inlay_doc_create(EtchContext* context, const InlayDocConfig* config) {
 if (!context) return nullptr;
 InlayDocConfig c = inlay_doc_config_default();
 if (config && !inlay_read_abi_struct(config, &c)) return nullptr;
 if (c.initial_source_bytes == 0u) c.initial_source_bytes = 4096u;
 if (c.initial_blocks == 0u) c.initial_blocks = 64u;
 if (c.initial_source_bytes < 4u || c.initial_source_bytes > max_bytes || c.initial_blocks > max_bytes) return nullptr;
 auto* d = static_cast<InlayDoc*>(SDL_calloc(1, sizeof(InlayDoc)));
 if (!d) return nullptr;
 d->context = context;
 d->source_capacity = c.initial_source_bytes;
 d->block_capacity = c.initial_blocks;
 d->source = static_cast<char*>(SDL_malloc(d->source_capacity));
 d->blocks = static_cast<InlayBlock*>(SDL_malloc(size_t(d->block_capacity) * sizeof(InlayBlock)));
 d->block_meta = static_cast<InlayBlockMeta*>(SDL_calloc(d->block_capacity, sizeof(InlayBlockMeta)));
 if (!d->source || !d->blocks || !d->block_meta) {
  inlay_doc_destroy(d);
  return nullptr;
 }
 return d;
}

INLAY_API void inlay_doc_destroy(InlayDoc* d) {
 if (!d) return;
 for (uint32_t i = 0; i < d->view_count; ++i) {
  auto& view = d->views[i];
  SDL_free(view.rows);
  SDL_free(view.heights);
  SDL_free(view.open);
  SDL_free(view.code_wrap);
  SDL_free(view.code_scroll_x);
  SDL_free(view.diagram_full_scale);
  SDL_free(view.diagram_zoom);
  SDL_free(view.copied_until_ms);
  SDL_free(view.details);
  SDL_free(view.table_cols);
  SDL_free(view.plain_text);
  SDL_free(view.vis_segs);
  SDL_free(view.vis_row_ids);
  SDL_free(view.vis_ctrl_ids);
  SDL_free(view.vis_span_ids);
  SDL_free(view.tokens);
 }
 SDL_free(d->views);
 SDL_free(d->anchors);
 SDL_free(d->anchor_slots);
 SDL_free(d->source);
 SDL_free(d->blocks);
 SDL_free(d->block_meta);
 SDL_free(d->ast_nodes);
 SDL_free(d->list_items);
 SDL_free(d->ast_text);
 SDL_free(d->ref_defs);
 SDL_free(d->ref_slots);
 inlay_doc_free_diagram_cache(d);
 SDL_free(d);
}

} // extern "C"

namespace {
void reset_doc_parse(InlayDoc* d) noexcept {
 d->block_count = 0;
 d->frozen_count = 0;
 d->tail_start = 0;
 d->ast_node_count = 0;
 d->frozen_ast_count = 0;
 d->list_item_count = 0;
 d->frozen_list_item_count = 0;
 d->ast_text_size = 0;
 d->frozen_ast_text_size = 0;
 d->ref_def_count = 0;
 d->has_ref_defs = false;
 d->parse_pending = false;
 d->parse_from = 0u;
}

void invalidate_doc_views(InlayDoc* d) noexcept {
 for (uint32_t i = 0; i < d->view_count; ++i) {
  auto& view = d->views[i];
  view.width = 0;
  view.table_cols_count = 0;
  view.plain_len = 0;
  view.vis_seg_count = 0;
  view.doc_sel_active = false;
  view.doc_sel_dragging = false;
  view.doc_sel_pending_span = false;
 }
}

bool scan_doc_utf8(EtchStr chunk, const char* carry, uint32_t carry_len, uint32_t& valid) noexcept {
 const uint32_t total = carry_len + chunk.length;
 const auto byte = [&](uint32_t i) noexcept {
  return uint8_t(i < carry_len ? carry[i] : chunk.chars[i - carry_len]);
 };
 while (valid < total) {
  if (valid >= carry_len) {
   const char* p = chunk.chars + (valid - carry_len);
   uint32_t rem8 = total - valid;
   while (rem8 >= 8u) {
    uint64_t w;
    std::memcpy(&w, p, 8u);
    if (((w | (w - 0x0101010101010101ULL)) & 0x8080808080808080ULL) != 0ULL) break;
    p += 8u;
    valid += 8u;
    rem8 -= 8u;
   }
   if (valid >= total) break;
  }
  const uint8_t lead = byte(valid);
  if (lead == 0u) return false;
  if (lead < 0x80u) {
   ++valid;
   continue;
  }
  uint32_t n = 0u;
  if (lead >= 0xC2u && lead <= 0xDFu) n = 2u;
  else if (lead >= 0xE0u && lead <= 0xEFu) n = 3u;
  else if (lead >= 0xF0u && lead <= 0xF4u) n = 4u;
  else return false;
  const uint32_t rem = total - valid;
  if (rem < n) {
   if (rem >= 2u) {
    const uint8_t second = byte(valid + 1u);
    if ((lead == 0xE0u && second < 0xA0u) || (lead == 0xEDu && second >= 0xA0u) ||
        (lead == 0xF0u && second < 0x90u) || (lead == 0xF4u && second >= 0x90u)) return false;
   }
   for (uint32_t j = 1u; j < rem; ++j) {
    if ((byte(valid + j) & 0xC0u) != 0x80u) return false;
   }
   break;
  }
  const uint8_t b1 = byte(valid + 1u);
  if ((b1 & 0xC0u) != 0x80u) return false;
  if (n >= 3u) {
   if ((lead == 0xE0u && b1 < 0xA0u) || (lead == 0xEDu && b1 >= 0xA0u) ||
       (lead == 0xF0u && b1 < 0x90u) || (lead == 0xF4u && b1 >= 0x90u)) return false;
   if ((byte(valid + 2u) & 0xC0u) != 0x80u) return false;
   if (n == 4u && (byte(valid + 3u) & 0xC0u) != 0x80u) return false;
  }
  valid += n;
 }
 return true;
}

bool source_boundary(const InlayDoc* d, uint32_t byte) noexcept {
 return byte == d->source_size || (uint8_t(d->source[byte]) & 0xc0u) != 0x80u;
}

inline uint64_t anchor_hash_id(uint64_t x) noexcept {
 x ^= x >> 30u;
 x *= 0xBF58476D1CE4E5B9ULL;
 x ^= x >> 27u;
 x *= 0x94D049BB133111EBULL;
 x ^= x >> 31u;
 return x;
}

void anchor_index_clear(InlayDoc* d) noexcept {
 d->anchor_count = 0u;
 d->anchors_dirty = false;
 if (d->anchor_slots && d->anchor_slot_capacity) {
  std::memset(d->anchor_slots, 0xFF, size_t(d->anchor_slot_capacity) * sizeof(uint32_t));
 }
}

void anchor_index_rebuild(InlayDoc* d, uint32_t min_items) noexcept {
 uint32_t want = d->anchor_slot_capacity ? d->anchor_slot_capacity : 32u;
 while (want < min_items * 2u + 2u && want < 262144u) want <<= 1u;
 if (want > d->anchor_slot_capacity || !d->anchor_slots) {
  auto* next = static_cast<uint32_t*>(SDL_malloc(size_t(want) * sizeof(uint32_t)));
  if (!next) {
   SDL_free(d->anchor_slots);
   d->anchor_slots = nullptr;
   d->anchor_slot_capacity = 0u;
   return;
  }
  SDL_free(d->anchor_slots);
  d->anchor_slots = next;
  d->anchor_slot_capacity = want;
 }
 std::memset(d->anchor_slots, 0xFF, size_t(d->anchor_slot_capacity) * sizeof(uint32_t));
 const uint32_t mask = d->anchor_slot_capacity - 1u;
 for (uint32_t i = 0u; i < d->anchor_count; ++i) {
  uint32_t slot = static_cast<uint32_t>(anchor_hash_id(d->anchors[i].id)) & mask;
  while (d->anchor_slots[slot] != UINT32_MAX) slot = (slot + 1u) & mask;
  d->anchor_slots[slot] = i;
 }
}

void anchor_index_insert(InlayDoc* d, uint64_t id, uint32_t idx) noexcept {
 if (!d->anchor_slots || (d->anchor_count + 1u) * 2u > d->anchor_slot_capacity) {
  anchor_index_rebuild(d, d->anchor_count + 1u);
  return;
 }
 const uint32_t mask = d->anchor_slot_capacity - 1u;
 uint32_t slot = static_cast<uint32_t>(anchor_hash_id(id)) & mask;
 while (d->anchor_slots[slot] != UINT32_MAX) slot = (slot + 1u) & mask;
 d->anchor_slots[slot] = idx;
}

uint32_t anchor_find(const InlayDoc* d, uint64_t id) noexcept {
 if (d->anchor_slots && d->anchor_slot_capacity) {
  const uint32_t mask = d->anchor_slot_capacity - 1u;
  uint32_t slot = static_cast<uint32_t>(anchor_hash_id(id)) & mask;
  for (;;) {
   const uint32_t idx = d->anchor_slots[slot];
   if (idx == UINT32_MAX) return UINT32_MAX;
   if (d->anchors[idx].id == id) return idx;
   slot = (slot + 1u) & mask;
  }
 }
 for (uint32_t i = 0u; i < d->anchor_count; ++i) {
  if (d->anchors[i].id == id) return i;
 }
 return UINT32_MAX;
}

void anchor_sort_if_dirty(InlayDoc* d) noexcept {
 if (!d->anchors_dirty) return;
 // Iterative heapsort (zero heap allocations, O(N log N) worst case, Orthodox C++20).
 const uint32_t n = d->anchor_count;
 auto sift = [&](uint32_t root, uint32_t end) noexcept {
  while (root * 2u + 1u < end) {
   uint32_t child = root * 2u + 1u;
   if (child + 1u < end && d->anchors[child].id < d->anchors[child + 1u].id) ++child;
   if (d->anchors[root].id < d->anchors[child].id) {
    const InlayDocAnchor tmp = d->anchors[root];
    d->anchors[root] = d->anchors[child];
    d->anchors[child] = tmp;
    root = child;
   } else break;
  }
 };
 for (uint32_t i = n / 2u; i-- > 0u;) sift(i, n);
 for (uint32_t end = n; end-- > 1u;) {
  const InlayDocAnchor tmp = d->anchors[0];
  d->anchors[0] = d->anchors[end];
  d->anchors[end] = tmp;
  sift(0u, end);
 }
 d->anchors_dirty = false;
 if (d->anchor_slots) anchor_index_rebuild(d, d->anchor_count);
}

void move_anchors(InlayDoc* d, uint32_t begin, uint32_t end, uint32_t inserted) noexcept {
 const uint32_t new_end = begin + inserted;
 for (uint32_t i = 0u; i < d->anchor_count; ++i) {
  auto& a = d->anchors[i];
  if (a.begin == UINT32_MAX) continue;
  if (a.begin >= end) {
   a.begin = new_end + (a.begin - end);
   a.end = new_end + (a.end - end);
  } else if (a.begin == a.end && a.begin >= begin) {
   a.begin = a.end = new_end;
  } else if (a.end > begin) {
   if (a.begin > begin) a.begin = begin;
   a.end = a.end > end ? new_end + (a.end - end) : new_end;
  }
  if (a.begin == d->source_size) a.begin = a.end = UINT32_MAX;
 }
}

bool delta_may_close_code_fence(const char* src, uint32_t content_off, uint32_t old_size, uint32_t new_size,
                                char fence_char, uint32_t fence_len) noexcept {
 uint32_t scan = old_size;
 if (old_size > content_off && src[old_size - 1u] != '\n') {
  uint32_t p = old_size;
  uint32_t fc_cnt = 0u;
  while (p > content_off && src[p - 1u] == fence_char && fc_cnt < fence_len) { --p; ++fc_cnt; }
  uint32_t sp_cnt = 0u;
  while (p > content_off && src[p - 1u] == ' ' && sp_cnt < 3u) { --p; ++sp_cnt; }
  const bool at_line_start = (p == content_off || src[p - 1u] == '\n');
  const uint32_t first_nl = line_end_of(src, old_size, new_size);
  if (at_line_start) {
   uint32_t ll = first_nl - p;
   if (ll && src[first_nl - 1u] == '\r') --ll;
   if (is_code_fence_close(src + p, ll, fence_char, fence_len)) return true;
  }
  scan = first_nl < new_size ? (first_nl + 1u) : new_size;
 }
 while (scan < new_size) {
  const uint32_t le = line_end_of(src, scan, new_size);
  uint32_t ll = le - scan;
  if (ll && src[le - 1u] == '\r') --ll;
  uint32_t ind = 0u;
  while (ind < ll && ind < 3u && src[scan + ind] == ' ') ++ind;
  if (ind < ll && src[scan + ind] == fence_char) return true;
  scan = le < new_size ? (le + 1u) : new_size;
 }
 return false;
}

bool try_extend_open_code_fence(InlayDoc* d, uint32_t old_size) noexcept {
 if (!d || d->block_count == 0u || d->source_size <= old_size) return false;
 InlayBlock& tail = d->blocks[d->block_count - 1u];
 if (tail.kind != INLAY_CODE_BLOCK || tail.complete) return false;
 if (tail.quote_depth != 0u || tail.list_depth != 0u || tail.depth != 0u) return false;
 if ((tail.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0u) return false;
 if (tail.level < 3u) return false;
 if (tail.offset + tail.length != old_size) return false;
 if (tail.content_offset <= tail.offset || tail.content_offset > old_size) return false;
 if (d->source[tail.content_offset - 1u] != '\n') return false;
 if (tail.content_offset + tail.content_length != old_size) return false;
 uint32_t fi = 0u;
 while (tail.offset + fi < tail.content_offset && fi < 3u && d->source[tail.offset + fi] == ' ') ++fi;
 if (tail.offset + fi >= tail.content_offset) return false;
 const char fence_char = d->source[tail.offset + fi];
 if (fence_char != '`' && fence_char != '~') return false;
 if (delta_may_close_code_fence(d->source, tail.content_offset, old_size, d->source_size, fence_char, tail.level)) {
  return false;
 }
 const uint32_t delta = d->source_size - old_size;
 tail.length += delta;
 tail.content_length += delta;
 const int32_t ast_idx = d->block_meta[d->block_count - 1u].ast_index;
 if (ast_idx >= 0 && uint32_t(ast_idx) < d->ast_node_count) {
  auto& node = d->ast_nodes[ast_idx];
  node.src_length += delta;
  if (node.parent >= 0 && uint32_t(node.parent) < d->ast_node_count) {
   auto& par = d->ast_nodes[node.parent];
   if (par.src_offset + par.src_length == old_size) par.src_length += delta;
  }
 }
 return true;
}

bool update_doc_text(InlayDoc* d, EtchStr chunk, bool replace) noexcept {
 if (!d || (!chunk.chars && chunk.length)) return false;
 const uint32_t old_size = replace ? 0u : d->source_size;
 const uint32_t carry_len = replace ? 0u : d->utf8_carry_len;
 if (chunk.length > max_bytes - old_size - carry_len) return false;
 const uintptr_t ptr = reinterpret_cast<uintptr_t>(chunk.chars), base = reinterpret_cast<uintptr_t>(d->source);
 const bool aliases = ptr >= base && ptr - base < d->source_size;
 const uint32_t source_offset = aliases ? uint32_t(ptr - base) : 0u;
 if (aliases && chunk.length > d->source_size - source_offset) return false;
 uint32_t valid = 0;
 if (!scan_doc_utf8(chunk, d->utf8_carry, carry_len, valid) || !reserve_source(d, old_size + valid)) return false;
 if (aliases) chunk.chars = d->source + source_offset;
 char carry[4] = {};
 const uint32_t carry_count = carry_len + chunk.length - valid;
 for (uint32_t i = 0; i < carry_count; ++i) {
  const uint32_t at = valid + i;
  carry[i] = at < carry_len ? d->utf8_carry[at] : chunk.chars[at - carry_len];
 }
 if (replace) {
  anchor_index_clear(d);
  reset_doc_parse(d);
  invalidate_doc_views(d);
 }
 if (valid > 0u) {
  if (carry_len) std::memcpy(d->source + old_size, d->utf8_carry, carry_len);
  const uint32_t chunk_bytes = valid - carry_len;
  if (chunk_bytes) std::memmove(d->source + old_size + carry_len, chunk.chars, chunk_bytes);
 }
 d->source_size = old_size + valid;
 d->utf8_carry_len = uint8_t(carry_count);
 std::memcpy(d->utf8_carry, carry, 4);

 if (valid > 0u && !d->parse_pending) {
  if (replace || !try_extend_open_code_fence(d, old_size)) {
   d->parse_pending = true;
   d->parse_from = old_size;
  }
 }
 ++d->revision;
 etch_request_redraw(d->context);
 return true;
}
} // namespace

void inlay_doc_parse_pending(InlayDoc* d) noexcept {
 if (!d->parse_pending) return;
 if (try_extend_open_code_fence(d, d->parse_from)) {
  d->parse_pending = false;
  return;
 }
 // A new definition can resolve links in the frozen prefix.
 uint32_t scan = line_start_of(d->source, d->parse_from, 0u);
 // A reference destination can stream in on the line after its label.
 if (d->has_ref_defs && scan > 0u) scan = line_start_of(d->source, scan - 1u, 0u);
 bool reset_for_refs = false;
 while (scan < d->tail_start) {
  const uint32_t le = line_end_of(d->source, scan, d->source_size);
  uint32_t ll = le - scan;
  if (ll && d->source[le - 1u] == '\r') --ll;
  if (line_looks_like_ref_def(d->source + scan, ll)) {
   d->has_ref_defs = true;
   d->frozen_count = 0;
   d->frozen_ast_count = 0;
   d->frozen_list_item_count = 0;
   d->frozen_ast_text_size = 0;
   d->tail_start = 0;
   for (uint32_t vi = 0; vi < d->view_count; ++vi) {
    d->views[vi].width = 0;
   }
   reset_for_refs = true;
   break;
  }
  scan = le < d->source_size ? le + 1u : le;
 }
 parse_tail(d, reset_for_refs ? UINT32_MAX : scan);
 d->parse_pending = false;
}

extern "C" {
INLAY_API void inlay_doc_clear(InlayDoc* d) {
 if (!d) return;
 anchor_index_clear(d);
 d->source_size = 0;
 d->utf8_carry_len = 0;
 reset_doc_parse(d);
 invalidate_doc_views(d);
 inlay_doc_free_diagram_cache(d);
 ++d->revision;
 etch_request_redraw(d->context);
}

INLAY_API bool inlay_doc_append_utf8(InlayDoc* d, EtchStr chunk) {
 return update_doc_text(d, chunk, false);
}

INLAY_API bool inlay_doc_set_utf8(InlayDoc* d, EtchStr text) {
 return update_doc_text(d, text, true);
}

INLAY_API bool inlay_doc_replace_utf8(InlayDoc* d, uint32_t begin, uint32_t end, EtchStr text) {
 if (!d || begin > end || end > d->source_size || (!text.chars && text.length) || d->utf8_carry_len) return false;
 const uint32_t retained = d->source_size - (end - begin);
 if (text.length > max_bytes - retained || !source_boundary(d, begin) || !source_boundary(d, end)) return false;
 if (begin == end && !text.length) return true;

 const uintptr_t ptr = reinterpret_cast<uintptr_t>(text.chars), base = reinterpret_cast<uintptr_t>(d->source);
 const bool aliases = text.length && ptr >= base && ptr - base <= d->source_size;
 if (aliases && text.length > d->source_size - uint32_t(ptr - base)) return false;
 uint32_t valid = 0;
 if (!scan_doc_utf8(text, nullptr, 0u, valid) || valid != text.length) return false;
 if (text.length == end - begin && std::memcmp(d->source + begin, text.chars, text.length) == 0) return true;

 char* saved = nullptr;
 if (aliases) {
  saved = static_cast<char*>(SDL_malloc(text.length));
  if (!saved) return false;
  std::memcpy(saved, text.chars, text.length);
  text.chars = saved;
 }
 if (!reserve_source(d, retained + text.length)) {
  SDL_free(saved);
  return false;
 }
 // A frozen list may depend on the first complete line of the tail.
 const uint32_t edit_line = line_start_of(d->source, begin, 0u);
 const bool keep_prefix = !d->has_ref_defs && edit_line > d->tail_start;
 const uint32_t parse_from = d->parse_pending && d->parse_from < edit_line ? d->parse_from : edit_line;
 std::memmove(d->source + begin + text.length, d->source + end, d->source_size - end);
 if (text.length) std::memcpy(d->source + begin, text.chars, text.length);
 SDL_free(saved);
 d->source_size = retained + text.length;
 move_anchors(d, begin, end, text.length);
 if (!keep_prefix) reset_doc_parse(d);
 d->parse_from = keep_prefix ? parse_from : 0u;
 d->parse_pending = d->source_size != 0u;
 invalidate_doc_views(d);
 ++d->revision;
 etch_request_redraw(d->context);
 return true;
}

INLAY_API uint32_t inlay_doc_revision(const InlayDoc* d) {
 return d ? d->revision : 0u;
}

INLAY_API bool inlay_doc_set_anchor(InlayDoc* d, InlayDocAnchor anchor) {
 if (!d || !anchor.id || anchor.begin > anchor.end || anchor.end > d->source_size ||
     !source_boundary(d, anchor.begin) || !source_boundary(d, anchor.end)) return false;
 // A point at EOF follows the stream. Keeping it symbolic makes appends O(1)
 // in the number of annotations, including while a UTF-8 sequence is pending.
 if (anchor.begin == d->source_size) anchor.begin = anchor.end = UINT32_MAX;
 const uint32_t existing = anchor_find(d, anchor.id);
 if (existing != UINT32_MAX) {
  d->anchors[existing] = anchor;
  return true;
 }
 if (!inlay_grow_pod(d->anchors, d->anchor_capacity, d->anchor_count + 1u, 8u, 65536u)) return false;
 const uint32_t idx = d->anchor_count++;
 if (idx > 0u && d->anchors[idx - 1u].id > anchor.id) d->anchors_dirty = true;
 d->anchors[idx] = anchor;
 anchor_index_insert(d, anchor.id, idx);
 return true;
}

INLAY_API bool inlay_doc_get_anchor(const InlayDoc* d, uint64_t id, InlayDocAnchor* out) {
 if (!d || !out) return false;
 const uint32_t i = anchor_find(d, id);
 if (i == UINT32_MAX) return false;
 *out = d->anchors[i];
 if (out->begin == UINT32_MAX) out->begin = out->end = d->source_size;
 return true;
}

INLAY_API bool inlay_doc_remove_anchor(InlayDoc* d, uint64_t id) {
 if (!d) return false;
 uint32_t idx = UINT32_MAX;
 uint32_t ds = UINT32_MAX;
 if (d->anchor_slots && d->anchor_slot_capacity) {
  const uint32_t mask = d->anchor_slot_capacity - 1u;
  uint32_t slot = static_cast<uint32_t>(anchor_hash_id(id)) & mask;
  for (;;) {
   const uint32_t cur = d->anchor_slots[slot];
   if (cur == UINT32_MAX) return false;
   if (d->anchors[cur].id == id) { idx = cur; ds = slot; break; }
   slot = (slot + 1u) & mask;
  }
 } else {
  idx = anchor_find(d, id);
  if (idx == UINT32_MAX) return false;
 }
 const uint32_t last = --d->anchor_count;
 const bool moved = (idx != last);
 uint64_t moved_id = 0u;
 if (moved) {
  d->anchors[idx] = d->anchors[last];
  moved_id = d->anchors[idx].id;
  if (d->anchor_count > 1u) d->anchors_dirty = true;
 }
 if (d->anchor_slots && d->anchor_slot_capacity) {
  const uint32_t mask = d->anchor_slot_capacity - 1u;
  if (moved) {
   uint32_t ms = static_cast<uint32_t>(anchor_hash_id(moved_id)) & mask;
   while (d->anchor_slots[ms] != UINT32_MAX) {
    if (d->anchor_slots[ms] == last) { d->anchor_slots[ms] = idx; break; }
    ms = (ms + 1u) & mask;
   }
  }
  uint32_t hole = ds;
  uint32_t cur = (hole + 1u) & mask;
  while (d->anchor_slots[cur] != UINT32_MAX) {
   const uint32_t cur_idx = d->anchor_slots[cur];
   const uint32_t home = static_cast<uint32_t>(anchor_hash_id(d->anchors[cur_idx].id)) & mask;
   if (((cur - home) & mask) >= ((cur - hole) & mask)) {
    d->anchor_slots[hole] = cur_idx;
    hole = cur;
   }
   cur = (cur + 1u) & mask;
  }
  d->anchor_slots[hole] = UINT32_MAX;
 }
 return true;
}

INLAY_API uint32_t inlay_doc_anchor_count(const InlayDoc* d) { return d ? d->anchor_count : 0u; }
INLAY_API bool inlay_doc_anchor_at(const InlayDoc* d, uint32_t index, InlayDocAnchor* out) {
 if (!d || !out || index >= d->anchor_count) return false;
 anchor_sort_if_dirty(const_cast<InlayDoc*>(d));
 *out = d->anchors[index];
 if (out->begin == UINT32_MAX) out->begin = out->end = d->source_size;
 return true;
}

INLAY_API InlayDocStreamStatus inlay_doc_stream_status(const InlayDoc* d) {
 if (!d) return INLAY_DOC_STREAM_INVALID;
 if (d->utf8_carry_len) return INLAY_DOC_STREAM_PARTIAL_UTF8;
 inlay_doc_parse_pending(const_cast<InlayDoc*>(d));
 if (d->block_count) {
  const InlayBlock& tail = d->blocks[d->block_count - 1u];
  if (!tail.complete && (tail.kind == INLAY_CODE_BLOCK || tail.kind == INLAY_MATH_BLOCK)) {
   return INLAY_DOC_STREAM_OPEN_FENCE;
  }
 }
 return INLAY_DOC_STREAM_READY;
}

INLAY_API uint32_t inlay_doc_block_count(const InlayDoc* d) {
 if (!d) return 0u;
 inlay_doc_parse_pending(const_cast<InlayDoc*>(d));
 return d->block_count;
}
INLAY_API const InlayBlock* inlay_doc_block(const InlayDoc* d, uint32_t i) {
 return i < inlay_doc_block_count(d) ? d->blocks + i : nullptr;
}
INLAY_API EtchStr inlay_doc_source(const InlayDoc* d) { return d ? EtchStr{d->source, d->source_size, false} : EtchStr{}; }
} // extern "C"

namespace {
struct HtmlOut {
 char* buf;
 uint32_t cap;
 uint32_t len;

 void write_char(char c) noexcept {
  if (buf && cap > 0u && len + 1u < cap) buf[len] = c;
  ++len;
 }
 void write(const char* s, uint32_t n) noexcept {
  if (!n) return;
  if (buf && cap > 0u && len + 1u < cap) {
   const uint32_t avail = (cap - 1u) - len;
   const uint32_t cp = n < avail ? n : avail;
   if (cp > 0u) std::memcpy(buf + len, s, cp);
  }
  len += n;
 }
 void write_lit(const char* lit) noexcept {
  write(lit, static_cast<uint32_t>(std::strlen(lit)));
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
};

uint32_t html_trim_eol(const char* s, uint32_t n) noexcept {
 while (n > 0u && (s[n - 1u] == '\n' || s[n - 1u] == '\r')) --n;
 return n;
}

uint32_t html_strip_quotes(const char* s, uint32_t n, uint16_t max_depth) noexcept {
 uint32_t p = 0u;
 for (uint16_t q = 0u; q < max_depth && p < n; ++q) {
  uint32_t ind = 0u;
  while (p + ind < n && ind < 3u && s[p + ind] == ' ') ++ind;
  if (p + ind < n && s[p + ind] == '>') {
   p += ind + 1u;
   if (p < n && s[p] == ' ') ++p;
  } else {
   break;
  }
 }
 return p;
}

uint32_t html_strip_list_marker(const char* s, uint32_t n, bool* out_ordered, bool* out_task, bool* out_checked) noexcept {
 uint32_t p = 0u;
 while (p < n && (s[p] == ' ' || s[p] == '\t')) ++p;
 bool ordered = false;
 if (p < n && (s[p] == '-' || s[p] == '*' || s[p] == '+') && (p + 1u == n || s[p + 1u] == ' ' || s[p + 1u] == '\t')) {
  ++p;
  if (p < n && (s[p] == ' ' || s[p] == '\t')) ++p;
 } else {
  uint32_t d = p;
  while (d < n && s[d] >= '0' && s[d] <= '9' && d - p < 9u) ++d;
  if (d > p && d < n && (s[d] == '.' || s[d] == ')') && (d + 1u == n || s[d + 1u] == ' ' || s[d + 1u] == '\t')) {
   ordered = true;
   p = d + 1u;
   if (p < n && (s[p] == ' ' || s[p] == '\t')) ++p;
  }
 }
 bool is_task = false;
 bool checked = false;
 if (p + 3u <= n && s[p] == '[' && (s[p + 1u] == ' ' || s[p + 1u] == 'x' || s[p + 1u] == 'X') && s[p + 2u] == ']' &&
     (p + 3u == n || s[p + 3u] == ' ' || s[p + 3u] == '\t')) {
  is_task = true;
  checked = (s[p + 1u] != ' ');
  p += 3u;
  if (p < n && (s[p] == ' ' || s[p] == '\t')) ++p;
 }
 if (out_ordered) *out_ordered = ordered;
 if (out_task) *out_task = is_task;
 if (out_checked) *out_checked = checked;
 return p;
}

bool html_is_ascii_alnum(char c) noexcept {
 return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool html_is_md_escapable(char c) noexcept {
 switch (c) {
  case '\\': case '`': case '*': case '_': case '{': case '}': case '[': case ']':
  case '(': case ')': case '#': case '+': case '-': case '.': case '!': case '|':
  case '~': case '=': case '$': case '<': case '>':
   return true;
  default: return false;
 }
}

void write_inline_html(const InlayDoc* doc, const char* s, uint32_t n, HtmlOut* out, uint32_t depth = 0u) noexcept {
 if (depth >= 8u) {
  out->write_escaped(s, n);
  return;
 }
 uint32_t i = 0u;
 while (i < n) {
  const char c = s[i];
  // Backslash escape
  if (c == '\\' && i + 1u < n && html_is_md_escapable(s[i + 1u])) {
   out->write_escaped(s + i + 1u, 1u);
   i += 2u;
   continue;
  }
  // Inline code span: `...` or ``...``
  if (c == '`') {
   uint32_t ticks = 0u;
   while (i + ticks < n && s[i + ticks] == '`') ++ticks;
   uint32_t p = i + ticks;
   uint32_t close = UINT32_MAX;
   while (p < n) {
    if (s[p] == '`') {
     uint32_t run = 0u;
     while (p + run < n && s[p + run] == '`') ++run;
     if (run == ticks) { close = p; break; }
     p += run;
    } else {
     ++p;
    }
   }
   if (close != UINT32_MAX) {
    uint32_t a = i + ticks;
    uint32_t b = close;
    if (b >= a + 2u && s[a] == ' ' && s[b - 1u] == ' ') {
     bool all_spaces = true;
     for (uint32_t k = a; k < b; ++k) if (s[k] != ' ') { all_spaces = false; break; }
     if (!all_spaces) { ++a; --b; }
    }
    out->write_lit("<code>");
    out->write_escaped(s + a, b - a);
    out->write_lit("</code>");
    i = close + ticks;
    continue;
   }
   out->write_escaped(s + i, ticks);
   i += ticks;
   continue;
  }
  // Inline math: $...$
  if (c == '$' && i + 1u < n && s[i + 1u] != '$' && s[i + 1u] != ' ' && s[i + 1u] != '\t') {
   uint32_t close = i + 1u;
   while (close < n) {
    if (s[close] == '\\' && close + 1u < n) { close += 2u; continue; }
    if (s[close] == '$') break;
    ++close;
   }
   if (close < n && close > i + 1u && s[close - 1u] != ' ' && s[close - 1u] != '\t') {
    const bool next_digit = (close + 1u < n && s[close + 1u] >= '0' && s[close + 1u] <= '9');
    if (!next_digit) {
     out->write_lit("<span class=\"math\">");
     out->write_escaped(s + i + 1u, close - (i + 1u));
     out->write_lit("</span>");
     i = close + 1u;
     continue;
    }
   }
  }
  // Inline image: ![alt](src)
  if (c == '!' && i + 1u < n && s[i + 1u] == '[') {
   uint32_t rb = i + 2u;
   while (rb < n && s[rb] != ']') {
    if (s[rb] == '\\' && rb + 1u < n) rb += 2u;
    else ++rb;
   }
   if (rb + 2u < n && s[rb] == ']' && s[rb + 1u] == '(') {
    uint32_t rp = rb + 2u;
    int parens = 0;
    while (rp < n) {
     if (s[rp] == '\\' && rp + 1u < n) { rp += 2u; continue; }
     if (s[rp] == '(') ++parens;
     else if (s[rp] == ')') { if (parens == 0) break; --parens; }
     ++rp;
    }
    if (rp < n && s[rp] == ')') {
     uint32_t src_a = rb + 2u, src_b = rp;
     while (src_a < src_b && (s[src_a] == ' ' || s[src_a] == '\t')) ++src_a;
     while (src_b > src_a && (s[src_b - 1u] == ' ' || s[src_b - 1u] == '\t')) --src_b;
     out->write_lit("<img src=\"");
     out->write_escaped(s + src_a, src_b - src_a);
     out->write_lit("\" alt=\"");
     out->write_escaped(s + i + 2u, rb - (i + 2u));
     out->write_lit("\">");
     i = rp + 1u;
     continue;
    }
   }
  }
  // Links and footnote references: [label](url), [label][ref], [^fn]
  if (c == '[') {
   if (i + 2u < n && s[i + 1u] == '^') {
    uint32_t rb = i + 2u;
    while (rb < n && s[rb] != ']' && s[rb] != ' ' && s[rb] != '\t') ++rb;
    if (rb > i + 2u && rb < n && s[rb] == ']') {
     out->write_lit("<sup><a href=\"#fn-");
     out->write_escaped(s + i + 2u, rb - (i + 2u));
     out->write_lit("\">");
     out->write_escaped(s + i + 2u, rb - (i + 2u));
     out->write_lit("</a></sup>");
     i = rb + 1u;
     continue;
    }
   }
   uint32_t rb = i + 1u;
   int brackets = 0;
   while (rb < n) {
    if (s[rb] == '\\' && rb + 1u < n) { rb += 2u; continue; }
    if (s[rb] == '[') ++brackets;
    else if (s[rb] == ']') { if (brackets == 0) break; --brackets; }
    ++rb;
   }
   if (rb < n && s[rb] == ']') {
    const uint32_t lbl_a = i + 1u, lbl_len = rb - lbl_a;
    if (rb + 1u < n && s[rb + 1u] == '(') {
     uint32_t rp = rb + 2u;
     int parens = 0;
     while (rp < n) {
      if (s[rp] == '\\' && rp + 1u < n) { rp += 2u; continue; }
      if (s[rp] == '(') ++parens;
      else if (s[rp] == ')') { if (parens == 0) break; --parens; }
      ++rp;
     }
     if (rp < n && s[rp] == ')') {
      uint32_t url_a = rb + 2u, url_b = rp;
      while (url_a < url_b && (s[url_a] == ' ' || s[url_a] == '\t')) ++url_a;
      while (url_b > url_a && (s[url_b - 1u] == ' ' || s[url_b - 1u] == '\t')) --url_b;
      out->write_lit("<a href=\"");
      out->write_escaped(s + url_a, url_b - url_a);
      out->write_lit("\">");
      write_inline_html(doc, s + lbl_a, lbl_len, out, depth + 1u);
      out->write_lit("</a>");
      i = rp + 1u;
      continue;
     }
    } else if (doc && doc->ref_def_count > 0u) {
     uint32_t ref_a = lbl_a, ref_len = lbl_len, after = rb + 1u;
     if (rb + 1u < n && s[rb + 1u] == '[') {
      uint32_t rb2 = rb + 2u;
      while (rb2 < n && s[rb2] != ']') ++rb2;
      if (rb2 < n && s[rb2] == ']') {
       if (rb2 > rb + 2u) { ref_a = rb + 2u; ref_len = rb2 - (rb + 2u); }
       after = rb2 + 1u;
      }
     }
     const InlayRefDef* rd = inlay_doc_find_ref_def(doc, s + ref_a, ref_len);
     if (rd) {
      out->write_lit("<a href=\"");
      out->write_escaped(doc->source + rd->url_off, rd->url_len);
      out->write_lit("\">");
      write_inline_html(doc, s + lbl_a, lbl_len, out, depth + 1u);
      out->write_lit("</a>");
      i = after;
      continue;
     }
    }
   }
  }
  // Double delimiters: **bold**, __bold__, ~~del~~, ==mark==
  if (i + 3u < n && ((c == '*' && s[i + 1u] == '*') || (c == '_' && s[i + 1u] == '_') ||
                     (c == '~' && s[i + 1u] == '~') || (c == '=' && s[i + 1u] == '='))) {
   const bool ok_open = (c != '_') || (i == 0u || !html_is_ascii_alnum(s[i - 1u]));
   if (ok_open && s[i + 2u] != ' ' && s[i + 2u] != '\t') {
    uint32_t close = UINT32_MAX;
    for (uint32_t p = i + 2u; p + 1u < n; ++p) {
     if (s[p] == '\\' && p + 1u < n) { ++p; continue; }
     if (s[p] == c && s[p + 1u] == c && s[p - 1u] != ' ' && s[p - 1u] != '\t') {
      if (c == '_' && p + 2u < n && html_is_ascii_alnum(s[p + 2u])) continue;
      close = p;
      break;
     }
    }
    if (close != UINT32_MAX && close > i + 2u) {
     const char* open_tag = (c == '~') ? "<del>" : (c == '=' ? "<mark>" : "<strong>");
     const char* close_tag = (c == '~') ? "</del>" : (c == '=' ? "</mark>" : "</strong>");
     out->write_lit(open_tag);
     write_inline_html(doc, s + i + 2u, close - (i + 2u), out, depth + 1u);
     out->write_lit(close_tag);
     i = close + 2u;
     continue;
    }
   }
  }
  // Single emphasis: *em* or _em_
  if (i + 2u < n && (c == '*' || c == '_') && s[i + 1u] != c && s[i + 1u] != ' ' && s[i + 1u] != '\t') {
   const bool ok_open = (c != '_') || (i == 0u || !html_is_ascii_alnum(s[i - 1u]));
   if (ok_open) {
    uint32_t close = UINT32_MAX;
    for (uint32_t p = i + 1u; p < n; ++p) {
     if (s[p] == '\\' && p + 1u < n) { ++p; continue; }
     if (s[p] == c && s[p - 1u] != ' ' && s[p - 1u] != '\t') {
      if (p + 1u < n && s[p + 1u] == c) { ++p; continue; }
      if (c == '_' && p + 1u < n && html_is_ascii_alnum(s[p + 1u])) continue;
      close = p;
      break;
     }
    }
    if (close != UINT32_MAX && close > i + 1u) {
     out->write_lit("<em>");
     write_inline_html(doc, s + i + 1u, close - (i + 1u), out, depth + 1u);
     out->write_lit("</em>");
     i = close + 1u;
     continue;
    }
   }
  }
  // Plain character
  out->write_escaped(s + i, 1u);
  ++i;
 }
}

const char* html_alert_class(uint8_t kind) noexcept {
 switch (kind) {
  case INLAY_ALERT_TIP:       return "tip";
  case INLAY_ALERT_IMPORTANT: return "important";
  case INLAY_ALERT_WARNING:   return "warning";
  case INLAY_ALERT_CAUTION:   return "caution";
  default:                    return "note";
 }
}

void write_table_cells_html(const InlayDoc* doc, const char* line, uint32_t len, bool header, HtmlOut* out) noexcept {
 uint32_t a = 0u, b = len;
 while (a < b && (line[a] == ' ' || line[a] == '\t')) ++a;
 while (b > a && (line[b - 1u] == ' ' || line[b - 1u] == '\t')) --b;
 if (a < b && line[a] == '|') ++a;
 if (b > a && line[b - 1u] == '|' && !(b >= a + 2u && line[b - 2u] == '\\')) --b;
 out->write_lit("<tr>");
 uint32_t p = a;
 while (p <= b) {
  uint32_t cell_end = p;
  while (cell_end < b) {
   if (line[cell_end] == '\\' && cell_end + 1u < b) { cell_end += 2u; continue; }
   if (line[cell_end] == '|') break;
   ++cell_end;
  }
  uint32_t ca = p, cb = cell_end;
  while (ca < cb && (line[ca] == ' ' || line[ca] == '\t')) ++ca;
  while (cb > ca && (line[cb - 1u] == ' ' || line[cb - 1u] == '\t')) --cb;
  out->write_lit(header ? "<th>" : "<td>");
  write_inline_html(doc, line + ca, cb - ca, out);
  out->write_lit(header ? "</th>" : "</td>");
  if (cell_end >= b) break;
  p = cell_end + 1u;
 }
 out->write_lit("</tr>\n");
}
} // namespace

extern "C" {
INLAY_API uint32_t inlay_doc_export_html(const InlayDoc* doc, char* out_buf, uint32_t cap) {
 if (!doc) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 inlay_doc_parse_pending(const_cast<InlayDoc*>(doc));
 HtmlOut out = {out_buf, cap, 0u};
 const char* src = doc->source;
 const uint32_t src_len = doc->source_size;

 for (uint32_t bi = 0u; bi < doc->block_count; ++bi) {
  const InlayBlock& b = doc->blocks[bi];
  const InlayBlockMeta& meta = doc->block_meta[bi];
  const bool synthetic = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0u;
  const char* body_ptr = synthetic ? (doc->ast_text + meta.pool_offset)
   : (b.content_offset <= src_len ? src + b.content_offset : src);
  const uint32_t body_len = synthetic ? meta.pool_length
   : (b.content_offset <= src_len ? (b.content_length <= src_len - b.content_offset ? b.content_length : src_len - b.content_offset) : 0u);

  switch (b.kind) {
   case INLAY_HEADING: {
    const uint32_t lvl = b.level < 1u ? 1u : (b.level > 6u ? 6u : b.level);
    const char open_h[4] = {'<', 'h', char('0' + lvl), '>'};
    const char close_h[6] = {'<', '/', 'h', char('0' + lvl), '>', '\n'};
    const uint32_t trim_n = html_trim_eol(body_ptr, body_len);
    out.write(open_h, 4u);
    write_inline_html(doc, body_ptr, trim_n, &out);
    out.write(close_h, 6u);
    break;
   }
   case INLAY_PARAGRAPH: {
    out.write_lit("<p>");
    uint32_t pos = 0u;
    bool first_line = true;
    while (pos < body_len) {
     uint32_t e = pos;
     while (e < body_len && body_ptr[e] != '\n') ++e;
     uint32_t ll = html_trim_eol(body_ptr + pos, e - pos);
     const uint32_t q = b.quote_depth ? html_strip_quotes(body_ptr + pos, ll, b.quote_depth) : 0u;
     if (!first_line) out.write_char('\n');
     first_line = false;
     write_inline_html(doc, body_ptr + pos + q, ll - q, &out);
     pos = e < body_len ? e + 1u : e;
    }
    out.write_lit("</p>\n");
    break;
   }
   case INLAY_CODE_BLOCK: {
    const char* lang_ptr = b.language_offset <= src_len ? src + b.language_offset : src;
    const uint32_t lang_len = b.language_offset <= src_len
     ? (b.language_length <= src_len - b.language_offset ? b.language_length : src_len - b.language_offset) : 0u;
    const bool is_mermaid = lang_len == 7u && std::memcmp(lang_ptr, "mermaid", 7u) == 0;
    if (is_mermaid) {
     out.write_lit("<div class=\"mermaid\">");
     out.write_escaped(body_ptr, body_len);
     out.write_lit("</div>\n");
    } else {
     out.write_lit("<pre><code");
     if (lang_len > 0u) {
      out.write_lit(" class=\"language-");
      out.write_escaped(lang_ptr, lang_len);
      out.write_char('"');
     }
     out.write_char('>');
     out.write_escaped(body_ptr, body_len);
     out.write_lit("</code></pre>\n");
    }
    break;
   }
   case INLAY_BLOCKQUOTE:
   case INLAY_ALERT: {
    if (b.kind == INLAY_ALERT) {
     out.write_lit("<blockquote class=\"alert alert-");
     out.write_lit(html_alert_class(b.alert_kind));
     out.write_lit("\"><p>");
    } else {
     out.write_lit("<blockquote><p>");
    }
    const uint16_t qd = b.quote_depth ? b.quote_depth : 1u;
    uint32_t pos = 0u;
    bool first_line = true;
    bool emitted_line = false;
    while (pos < body_len) {
     uint32_t e = pos;
     while (e < body_len && body_ptr[e] != '\n') ++e;
     uint32_t ll = html_trim_eol(body_ptr + pos, e - pos);
     const uint32_t q = html_strip_quotes(body_ptr + pos, ll, qd);
     const char* lp = body_ptr + pos + q;
     const uint32_t lrem = ll - q;
     if (first_line && b.kind == INLAY_ALERT && starts(lp, lrem, "[!")) {
      first_line = false;
      pos = e < body_len ? e + 1u : e;
      continue;
     }
     first_line = false;
     if (emitted_line) out.write_char('\n');
     emitted_line = true;
     write_inline_html(doc, lp, lrem, &out);
     pos = e < body_len ? e + 1u : e;
    }
    out.write_lit("</p></blockquote>\n");
    break;
   }
   case INLAY_LIST:
   case INLAY_TASK_LIST: {
    if (meta.list_item_count > 0u && meta.list_item_first + meta.list_item_count <= doc->list_item_count) {
     const bool ordered = doc->list_items[meta.list_item_first].ordered != 0u;
     out.write_lit(ordered ? "<ol>\n" : "<ul>\n");
     for (uint32_t k = 0u; k < meta.list_item_count; ++k) {
      const InlayListItemMeta& it = doc->list_items[meta.list_item_first + k];
      const uint32_t off = it.content_offset <= src_len ? it.content_offset : src_len;
      const uint32_t len = it.content_length <= src_len - off ? it.content_length : src_len - off;
      uint32_t ll = html_trim_eol(src + off, len);
      uint32_t skip = b.quote_depth ? html_strip_quotes(src + off, ll, b.quote_depth) : 0u;
      skip += html_strip_list_marker(src + off + skip, ll - skip, nullptr, nullptr, nullptr);
      out.write_lit("<li>");
      if (it.is_task) {
       const bool chk = (it.task_mark_offset < src_len) ? (src[it.task_mark_offset] != ' ') : (it.checked != 0u);
       out.write_lit(chk ? "<input type=\"checkbox\" disabled checked> " : "<input type=\"checkbox\" disabled> ");
      }
      write_inline_html(doc, src + off + skip, ll - skip, &out);
      out.write_lit("</li>\n");
     }
     out.write_lit(ordered ? "</ol>\n" : "</ul>\n");
    } else {
     const bool ordered = (b.flags & INLAY_BLOCK_FLAG_ORDERED) != 0u;
     out.write_lit(ordered ? "<ol>\n" : "<ul>\n");
     uint32_t pos = 0u;
     while (pos < body_len) {
      uint32_t e = pos;
      while (e < body_len && body_ptr[e] != '\n') ++e;
      uint32_t ll = html_trim_eol(body_ptr + pos, e - pos);
      uint32_t skip = b.quote_depth ? html_strip_quotes(body_ptr + pos, ll, b.quote_depth) : 0u;
      bool is_task = false, checked = false;
      skip += html_strip_list_marker(body_ptr + pos + skip, ll - skip, nullptr, &is_task, &checked);
      if (ll > 0u) {
       out.write_lit("<li>");
       if (is_task) out.write_lit(checked ? "<input type=\"checkbox\" disabled checked> " : "<input type=\"checkbox\" disabled> ");
       write_inline_html(doc, body_ptr + pos + skip, ll - skip, &out);
       out.write_lit("</li>\n");
      }
      pos = e < body_len ? e + 1u : e;
     }
     out.write_lit(ordered ? "</ol>\n" : "</ul>\n");
    }
    break;
   }
   case INLAY_TABLE: {
    out.write_lit("<table>\n");
    uint32_t pos = 0u;
    uint32_t row_idx = 0u;
    bool tbody_open = false;
    while (pos < body_len) {
     uint32_t e = pos;
     while (e < body_len && body_ptr[e] != '\n') ++e;
     uint32_t ll = html_trim_eol(body_ptr + pos, e - pos);
     const uint32_t q = b.quote_depth ? html_strip_quotes(body_ptr + pos, ll, b.quote_depth) : 0u;
     const char* lp = body_ptr + pos + q;
     const uint32_t lrem = ll - q;
     if (row_idx == 0u) {
      out.write_lit("<thead>\n");
      write_table_cells_html(doc, lp, lrem, true, &out);
      out.write_lit("</thead>\n");
     } else if (row_idx == 1u && inlay_table_rule(lp, lrem)) {
      // Skip Markdown table alignment delimiter row
     } else {
      if (!tbody_open) { out.write_lit("<tbody>\n"); tbody_open = true; }
      write_table_cells_html(doc, lp, lrem, false, &out);
     }
     ++row_idx;
     pos = e < body_len ? e + 1u : e;
    }
    if (tbody_open) out.write_lit("</tbody>\n");
    out.write_lit("</table>\n");
    break;
   }
   case INLAY_THEMATIC_BREAK:
    out.write_lit("<hr>\n");
    break;
   case INLAY_IMAGE: {
    const char* img_src = b.language_offset <= src_len ? src + b.language_offset : src;
    const uint32_t img_src_len = b.language_offset <= src_len
     ? (b.language_length <= src_len - b.language_offset ? b.language_length : src_len - b.language_offset) : 0u;
    out.write_lit("<figure><img src=\"");
    out.write_escaped(img_src, img_src_len);
    out.write_lit("\" alt=\"");
    out.write_escaped(body_ptr, body_len);
    out.write_lit("\"></figure>\n");
    break;
   }
   case INLAY_MATH_BLOCK:
    out.write_lit("<div class=\"math\">");
    out.write_escaped(body_ptr, body_len);
    out.write_lit("</div>\n");
    break;
   case INLAY_DETAILS: {
    uint32_t sum_a = 0u, sum_b = 0u, det_body = 0u, det_end = body_len;
    uint32_t p = 0u;
    while (p + 9u <= body_len && std::memcmp(body_ptr + p, "<summary>", 9u) != 0) ++p;
    if (p + 9u <= body_len) {
     sum_a = p + 9u;
     sum_b = sum_a;
     while (sum_b < body_len && body_ptr[sum_b] != '<') ++sum_b;
     det_body = sum_b;
     while (det_body < body_len && body_ptr[det_body] != '>' && body_ptr[det_body] != '\n') ++det_body;
     if (det_body < body_len) ++det_body;
     if (det_body < body_len && body_ptr[det_body] == '\r') ++det_body;
     if (det_body < body_len && body_ptr[det_body] == '\n') ++det_body;
    }
    for (uint32_t k = det_body; k + 10u <= body_len; ++k) {
     if (std::memcmp(body_ptr + k, "</details>", 10u) == 0) { det_end = k; break; }
    }
    out.write_lit("<details><summary>");
    if (sum_b > sum_a) write_inline_html(doc, body_ptr + sum_a, sum_b - sum_a, &out);
    else out.write_lit("Details");
    out.write_lit("</summary>");
    if (det_end > det_body) {
     const uint32_t db_trim = html_trim_eol(body_ptr + det_body, det_end - det_body);
     write_inline_html(doc, body_ptr + det_body, db_trim, &out);
    }
    out.write_lit("</details>\n");
    break;
   }
   case INLAY_FOOTNOTE: {
    const char* fn_id = b.language_offset <= src_len ? src + b.language_offset : src;
    const uint32_t fn_len = b.language_offset <= src_len
     ? (b.language_length <= src_len - b.language_offset ? b.language_length : src_len - b.language_offset) : 0u;
    out.write_lit("<aside class=\"footnote\" id=\"fn-");
    out.write_escaped(fn_id, fn_len);
    out.write_lit("\">");
    write_inline_html(doc, body_ptr, html_trim_eol(body_ptr, body_len), &out);
    out.write_lit("</aside>\n");
    break;
   }
  }
 }

 if (out_buf && cap > 0u) {
  out_buf[out.len < cap - 1u ? out.len : (cap - 1u)] = '\0';
 }
 return out.len;
}

INLAY_API uint32_t inlay_doc_outline_count(const InlayDoc* doc) {
 if (!doc) return 0u;
 inlay_doc_parse_pending(const_cast<InlayDoc*>(doc));
 uint32_t count = 0u;
 for (uint32_t bi = 0u; bi < doc->block_count; ++bi) {
  if (doc->blocks[bi].kind == INLAY_HEADING) ++count;
 }
 return count;
}

INLAY_API bool inlay_doc_outline_at(const InlayDoc* doc, uint32_t index, InlayDocOutlineEntry* out) {
 if (!doc || !out) return false;
 inlay_doc_parse_pending(const_cast<InlayDoc*>(doc));
 const char* src = doc->source;
 const uint32_t src_len = doc->source_size;
 uint32_t seen = 0u;
 for (uint32_t bi = 0u; bi < doc->block_count; ++bi) {
  const InlayBlock& b = doc->blocks[bi];
  if (b.kind != INLAY_HEADING) continue;
  if (seen++ != index) continue;
  const InlayBlockMeta& meta = doc->block_meta[bi];
  const bool synthetic = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0u;
  const char* ptr = synthetic ? (doc->ast_text + meta.pool_offset)
   : (b.content_offset <= src_len ? src + b.content_offset : src);
  const uint32_t raw_len = synthetic ? meta.pool_length
   : (b.content_offset <= src_len ? (b.content_length <= src_len - b.content_offset ? b.content_length : src_len - b.content_offset) : 0u);
  const uint32_t len = html_trim_eol(ptr, raw_len);
  const uint8_t lvl = b.level < 1u ? 1u : (b.level > 6u ? 6u : static_cast<uint8_t>(b.level));
  *out = {bi, b.offset, lvl, EtchStr{ptr, len, false}};
  return true;
 }
 return false;
}
} // extern "C"
