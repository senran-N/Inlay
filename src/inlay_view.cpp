#include "inlay_internal.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>

struct InlayDiagramCache {
 static constexpr uint32_t kMaxEntries = 32u;
 struct Entry {
  bool occupied;
  uint64_t lru_clock;
  uint64_t source_hash;
  uint32_t source_len;
  uint32_t width_bucket;
  uint32_t font_bucket;
  uint32_t font_ids_key;
  InlayDiagramResult result;
  InlayDiagramMeta meta;
  InlayDiagramNode* nodes;
  InlayDiagramEdge* edges;
  InlayDiagramShape* shapes;
  uint8_t* edge_styles;
  InlayDiagramSubgraph* subgraphs;
  InlayDiagramEdgePath* edge_paths;
  EtchVec2* waypoints;
  InlayDiagramPieSlice* pie_slices;
  InlayDiagramGanttBar* gantt_bars;
  char* str_buf;
  uint32_t str_len;
 };
 Entry entries[kMaxEntries];
 uint32_t entry_count;
 uint64_t clock;
 uint64_t hits;
 uint64_t misses;
};

namespace {

struct DiagramCacheKey {
 uint64_t source_hash;
 uint32_t source_len;
 uint32_t width_bucket;
 uint32_t font_bucket;
 uint32_t font_ids_key;
};

DiagramCacheKey make_diagram_cache_key(EtchStr body, const InlayDiagramDesc& ddesc) noexcept {
 DiagramCacheKey k = {};
 k.source_hash = inlay_fnv1a_64(body.chars, body.length);
 k.source_len = body.length;
 k.width_bucket = static_cast<uint32_t>(std::lround(std::fmax(0.f, ddesc.max_width_px) * 2.0f));
 k.font_bucket = static_cast<uint32_t>(std::lround(std::fmax(0.f, ddesc.font_size_px) * 4.0f));
 const uint32_t f0 = ddesc.has_custom_fonts ? uint32_t(ddesc.font_id) : 0xFFFFu;
 const uint32_t f1 = ddesc.has_custom_fonts ? uint32_t(ddesc.bold_font_id) : 0xFFFFu;
 k.font_ids_key = (f0 & 0xFFFFu) | ((f1 & 0xFFFFu) << 16);
 return k;
}

void free_diagram_cache_entry(InlayDiagramCache::Entry* e) noexcept {
 if (!e || !e->occupied) return;
 SDL_free(e->nodes);
 SDL_free(e->edges);
 SDL_free(e->shapes);
 SDL_free(e->edge_styles);
 SDL_free(e->subgraphs);
 SDL_free(e->edge_paths);
 SDL_free(e->waypoints);
 SDL_free(e->pie_slices);
 SDL_free(e->gantt_bars);
 SDL_free(e->str_buf);
 *e = {};
}

InlayDiagramCache::Entry* diagram_cache_find(InlayDiagramCache* cache, const DiagramCacheKey& k) noexcept {
 if (!cache) return nullptr;
 for (uint32_t i = 0u; i < InlayDiagramCache::kMaxEntries; ++i) {
  auto& e = cache->entries[i];
  if (e.occupied && e.source_hash == k.source_hash && e.source_len == k.source_len &&
      e.width_bucket == k.width_bucket && e.font_bucket == k.font_bucket && e.font_ids_key == k.font_ids_key) {
   e.lru_clock = ++cache->clock;
   return &e;
  }
 }
 return nullptr;
}

bool diagram_cache_store(InlayDiagramCache* cache, const DiagramCacheKey& k,
                         const InlayDiagramResult& res, const InlayDiagramMeta& meta) noexcept {
 if (!cache || !res.valid) return false;
 uint32_t slot = InlayDiagramCache::kMaxEntries;
 for (uint32_t i = 0u; i < InlayDiagramCache::kMaxEntries; ++i) {
  if (!cache->entries[i].occupied) { slot = i; break; }
 }
 bool replacing = false;
 if (slot == InlayDiagramCache::kMaxEntries) {
  slot = 0u;
  uint64_t oldest = cache->entries[0].lru_clock;
  for (uint32_t i = 1u; i < InlayDiagramCache::kMaxEntries; ++i) {
   if (cache->entries[i].lru_clock < oldest) {
    oldest = cache->entries[i].lru_clock;
    slot = i;
   }
  }
  replacing = true;
 }

 uint32_t total_str = 0u;
 for (uint32_t i = 0u; i < res.node_count; ++i) {
  total_str += res.nodes[i].id.length + res.nodes[i].label.length;
 }
 for (uint32_t i = 0u; i < res.edge_count; ++i) {
  total_str += res.edges[i].label.length;
 }
 for (uint32_t i = 0u; i < meta.subgraph_count; ++i) {
  total_str += meta.subgraphs[i].title.length;
 }
 total_str += meta.title.length;
 for (uint32_t i = 0u; i < meta.pie_slice_count; ++i) {
  total_str += meta.pie_slices[i].label.length;
 }
 for (uint32_t i = 0u; i < meta.gantt_bar_count; ++i) {
  total_str += meta.gantt_bars[i].section.length;
 }

 InlayDiagramCache::Entry e = {};
 bool ok = true;
 if (res.node_count > 0u) {
  e.nodes = static_cast<InlayDiagramNode*>(SDL_malloc(size_t(res.node_count) * sizeof(InlayDiagramNode)));
  if (!e.nodes) ok = false;
  if (ok && meta.shapes) {
   e.shapes = static_cast<InlayDiagramShape*>(SDL_malloc(size_t(res.node_count) * sizeof(InlayDiagramShape)));
   if (!e.shapes) ok = false;
  }
 }
 if (ok && res.edge_count > 0u) {
  e.edges = static_cast<InlayDiagramEdge*>(SDL_malloc(size_t(res.edge_count) * sizeof(InlayDiagramEdge)));
  if (!e.edges) ok = false;
  if (ok && meta.edge_styles) {
   e.edge_styles = static_cast<uint8_t*>(SDL_malloc(size_t(res.edge_count)));
   if (!e.edge_styles) ok = false;
  }
  if (ok && meta.edge_paths) {
   e.edge_paths = static_cast<InlayDiagramEdgePath*>(SDL_malloc(size_t(res.edge_count) * sizeof(InlayDiagramEdgePath)));
   if (!e.edge_paths) ok = false;
  }
 }
 if (ok && meta.subgraph_count > 0u && meta.subgraphs) {
  e.subgraphs = static_cast<InlayDiagramSubgraph*>(SDL_malloc(size_t(meta.subgraph_count) * sizeof(InlayDiagramSubgraph)));
  if (!e.subgraphs) ok = false;
 }
 if (ok && meta.waypoint_count > 0u && meta.waypoints) {
  e.waypoints = static_cast<EtchVec2*>(SDL_malloc(size_t(meta.waypoint_count) * sizeof(EtchVec2)));
  if (!e.waypoints) ok = false;
 }
 if (ok && meta.pie_slice_count > 0u && meta.pie_slices) {
  e.pie_slices = static_cast<InlayDiagramPieSlice*>(SDL_malloc(size_t(meta.pie_slice_count) * sizeof(InlayDiagramPieSlice)));
  if (!e.pie_slices) ok = false;
 }
 if (ok && meta.gantt_bar_count > 0u && meta.gantt_bars) {
  e.gantt_bars = static_cast<InlayDiagramGanttBar*>(SDL_malloc(size_t(meta.gantt_bar_count) * sizeof(InlayDiagramGanttBar)));
  if (!e.gantt_bars) ok = false;
 }
 if (ok && total_str > 0u) {
  e.str_buf = static_cast<char*>(SDL_malloc(total_str));
  if (!e.str_buf) ok = false;
 }
 if (!ok) {
  e.occupied = true;
  free_diagram_cache_entry(&e);
  return false;
 }

 uint32_t soff = 0u;
 const auto copy_str = [&](EtchStr s) noexcept -> EtchStr {
  if (!s.length || !s.chars) return {};
  std::memcpy(e.str_buf + soff, s.chars, s.length);
  EtchStr out = {e.str_buf + soff, s.length, false};
  soff += s.length;
  return out;
 };
 for (uint32_t i = 0u; i < res.node_count; ++i) {
  e.nodes[i] = res.nodes[i];
  e.nodes[i].id = copy_str(res.nodes[i].id);
  e.nodes[i].label = copy_str(res.nodes[i].label);
 }
 if (e.shapes) std::memcpy(e.shapes, meta.shapes, size_t(res.node_count) * sizeof(InlayDiagramShape));
 for (uint32_t i = 0u; i < res.edge_count; ++i) {
  e.edges[i] = res.edges[i];
  e.edges[i].label = copy_str(res.edges[i].label);
 }
 if (e.edge_styles) std::memcpy(e.edge_styles, meta.edge_styles, size_t(res.edge_count));
 if (e.edge_paths) std::memcpy(e.edge_paths, meta.edge_paths, size_t(res.edge_count) * sizeof(InlayDiagramEdgePath));
 for (uint32_t i = 0u; i < meta.subgraph_count; ++i) {
  e.subgraphs[i] = meta.subgraphs[i];
  e.subgraphs[i].title = copy_str(meta.subgraphs[i].title);
 }
 if (e.waypoints) std::memcpy(e.waypoints, meta.waypoints, size_t(meta.waypoint_count) * sizeof(EtchVec2));
 if (e.pie_slices) {
  for (uint32_t i = 0u; i < meta.pie_slice_count; ++i) {
   e.pie_slices[i] = meta.pie_slices[i];
   e.pie_slices[i].label = copy_str(meta.pie_slices[i].label);
  }
 }
 if (e.gantt_bars) {
  for (uint32_t i = 0u; i < meta.gantt_bar_count; ++i) {
   e.gantt_bars[i] = meta.gantt_bars[i];
   e.gantt_bars[i].section = copy_str(meta.gantt_bars[i].section);
  }
 }

 e.str_len = soff;
 e.occupied = true;
 e.lru_clock = ++cache->clock;
 e.source_hash = k.source_hash;
 e.source_len = k.source_len;
 e.width_bucket = k.width_bucket;
 e.font_bucket = k.font_bucket;
 e.font_ids_key = k.font_ids_key;
 e.result = res;
 e.result.nodes = e.nodes;
 e.result.edges = e.edges;
 e.meta = meta;
 e.meta.title = copy_str(meta.title);
 e.meta.shapes = e.shapes;
 e.meta.edge_styles = e.edge_styles;
 e.meta.subgraphs = e.subgraphs;
 e.meta.edge_paths = e.edge_paths;
 e.meta.waypoints = e.waypoints;
 e.meta.pie_slices = e.pie_slices;
 e.meta.gantt_bars = e.gantt_bars;
 e.str_len = soff;

 if (replacing) free_diagram_cache_entry(&cache->entries[slot]);
 else ++cache->entry_count;
 cache->entries[slot] = e;
 return true;
}

bool diagram_cache_materialize(EtchContext* ctx, const InlayDiagramCache::Entry& e,
                               InlayDiagramResult* out_res, InlayDiagramMeta* out_meta) noexcept {
 *out_res = e.result;
 *out_meta = e.meta;
 char* a_str = nullptr;
 if (e.str_len > 0u) {
  a_str = static_cast<char*>(etch_frame_arena_alloc(ctx, e.str_len, 1));
  if (!a_str) return false;
  std::memcpy(a_str, e.str_buf, e.str_len);
 }
 const auto remap = [&](EtchStr s) noexcept -> EtchStr {
  if (!s.length || !s.chars || !a_str) return {};
  return {a_str + (s.chars - e.str_buf), s.length, false};
 };
 if (e.result.node_count > 0u) {
  auto* a_nodes = static_cast<InlayDiagramNode*>(
   etch_frame_arena_alloc(ctx, size_t(e.result.node_count) * sizeof(InlayDiagramNode), alignof(InlayDiagramNode)));
  if (!a_nodes) return false;
  for (uint32_t i = 0u; i < e.result.node_count; ++i) {
   a_nodes[i] = e.nodes[i];
   a_nodes[i].id = remap(e.nodes[i].id);
   a_nodes[i].label = remap(e.nodes[i].label);
  }
  out_res->nodes = a_nodes;
  if (e.shapes) {
   auto* a_shapes = static_cast<InlayDiagramShape*>(
    etch_frame_arena_alloc(ctx, size_t(e.result.node_count) * sizeof(InlayDiagramShape), alignof(InlayDiagramShape)));
   if (!a_shapes) return false;
   std::memcpy(a_shapes, e.shapes, size_t(e.result.node_count) * sizeof(InlayDiagramShape));
   out_meta->shapes = a_shapes;
  }
 }
 if (e.result.edge_count > 0u) {
  auto* a_edges = static_cast<InlayDiagramEdge*>(
   etch_frame_arena_alloc(ctx, size_t(e.result.edge_count) * sizeof(InlayDiagramEdge), alignof(InlayDiagramEdge)));
  if (!a_edges) return false;
  for (uint32_t i = 0u; i < e.result.edge_count; ++i) {
   a_edges[i] = e.edges[i];
   a_edges[i].label = remap(e.edges[i].label);
  }
  out_res->edges = a_edges;
  if (e.edge_styles) {
   auto* a_es = static_cast<uint8_t*>(etch_frame_arena_alloc(ctx, size_t(e.result.edge_count), 1));
   if (!a_es) return false;
   std::memcpy(a_es, e.edge_styles, size_t(e.result.edge_count));
   out_meta->edge_styles = a_es;
  }
  if (e.edge_paths) {
   auto* a_ep = static_cast<InlayDiagramEdgePath*>(
    etch_frame_arena_alloc(ctx, size_t(e.result.edge_count) * sizeof(InlayDiagramEdgePath), alignof(InlayDiagramEdgePath)));
   if (!a_ep) return false;
   std::memcpy(a_ep, e.edge_paths, size_t(e.result.edge_count) * sizeof(InlayDiagramEdgePath));
   out_meta->edge_paths = a_ep;
  }
 }
 if (e.meta.subgraph_count > 0u && e.subgraphs) {
  auto* a_sg = static_cast<InlayDiagramSubgraph*>(
   etch_frame_arena_alloc(ctx, size_t(e.meta.subgraph_count) * sizeof(InlayDiagramSubgraph), alignof(InlayDiagramSubgraph)));
  if (!a_sg) return false;
  for (uint32_t i = 0u; i < e.meta.subgraph_count; ++i) {
   a_sg[i] = e.subgraphs[i];
   a_sg[i].title = remap(e.subgraphs[i].title);
  }
  out_meta->subgraphs = a_sg;
 }
 if (e.meta.waypoint_count > 0u && e.waypoints) {
  auto* a_wp = static_cast<EtchVec2*>(
   etch_frame_arena_alloc(ctx, size_t(e.meta.waypoint_count) * sizeof(EtchVec2), alignof(EtchVec2)));
  if (!a_wp) return false;
  std::memcpy(a_wp, e.waypoints, size_t(e.meta.waypoint_count) * sizeof(EtchVec2));
  out_meta->waypoints = a_wp;
 }
 out_meta->title = remap(e.meta.title);
 if (e.meta.pie_slice_count > 0u && e.pie_slices) {
  auto* a_ps = static_cast<InlayDiagramPieSlice*>(
   etch_frame_arena_alloc(ctx, size_t(e.meta.pie_slice_count) * sizeof(InlayDiagramPieSlice), alignof(InlayDiagramPieSlice)));
  if (!a_ps) return false;
  for (uint32_t i = 0u; i < e.meta.pie_slice_count; ++i) {
   a_ps[i] = e.pie_slices[i];
   a_ps[i].label = remap(e.pie_slices[i].label);
  }
  out_meta->pie_slices = a_ps;
 }
 if (e.meta.gantt_bar_count > 0u && e.gantt_bars) {
  auto* a_gb = static_cast<InlayDiagramGanttBar*>(
   etch_frame_arena_alloc(ctx, size_t(e.meta.gantt_bar_count) * sizeof(InlayDiagramGanttBar), alignof(InlayDiagramGanttBar)));
  if (!a_gb) return false;
  for (uint32_t i = 0u; i < e.meta.gantt_bar_count; ++i) {
   a_gb[i] = e.gantt_bars[i];
   a_gb[i].section = remap(e.gantt_bars[i].section);
  }
  out_meta->gantt_bars = a_gb;
 }
 return true;
}

EtchStr slice(EtchStr source, uint32_t start, uint32_t n) noexcept {
 return {source.chars + start, n, false};
}

EtchStr doc_source_str(const InlayDoc* doc) noexcept {
 return {doc->source, doc->source_size, false};
}

EtchStr block_code_str(const InlayDoc* doc, uint32_t block_idx) noexcept {
 const auto& b = doc->blocks[block_idx];
 if (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
  const auto& m = doc->block_meta[block_idx];
  return {doc->ast_text + m.pool_offset, m.pool_length, false};
 }
 return {doc->source + b.content_offset, b.content_length, false};
}

uint32_t strip_quote_prefix(const char* s, uint32_t len, uint16_t max_quotes) noexcept {
 uint32_t p = 0;
 for (uint16_t q = 0; q < max_quotes && p < len; ++q) {
  uint32_t ind = 0;
  while (p + ind < len && ind < 3u && s[p + ind] == ' ') ++ind;
  if (p + ind < len && s[p + ind] == '>') {
   p += ind + 1u;
   if (p < len && s[p] == ' ') ++p;
  } else {
   break;
  }
 }
 return p;
}

void details_range(EtchStr source, const InlayBlock& b, uint32_t* summary, uint32_t* summary_end, uint32_t* body, uint32_t* end) noexcept {
 *end = b.content_offset + b.content_length;
 *summary = b.content_offset;
 while (*summary < *end && !(*summary + 9u <= *end && !std::memcmp(source.chars + *summary, "<summary>", 9))) ++*summary;
 if (*summary < *end) *summary += 9u;
 *summary_end = *summary;
 while (*summary_end < *end && source.chars[*summary_end] != '<') ++*summary_end;
 *body = *summary_end;
 while (*body < *end && source.chars[*body] != '>' && source.chars[*body] != '\n') ++*body;
 if (*body < *end) ++*body;
 if (*body < *end && source.chars[*body] == '\r') ++*body;
 if (*body < *end && source.chars[*body] == '\n') ++*body;
 for (uint32_t pos = *body; pos + 10u <= *end; ++pos) {
  if (!std::memcmp(source.chars + pos, "</details>", 10)) { *end = pos; break; }
 }
}

bool diagram_block(const InlayDoc* doc, const InlayBlock& block) noexcept {
 return block.kind == INLAY_CODE_BLOCK && block.language_length == 7u &&
        !std::memcmp(doc->source + block.language_offset, "mermaid", 7);
}

float custom_fence_estimate(const InlayDocViewDesc& view, const InlayDoc* doc, uint32_t block_idx, float available_width) noexcept {
 const auto& block = doc->blocks[block_idx];
 if (block.kind != INLAY_CODE_BLOCK || !view.custom_fence_estimate_fn || !view.custom_fence_render_fn || diagram_block(doc, block)) return 0.f;
 const EtchStr lang = {doc->source + block.language_offset, block.language_length, false};
 const EtchStr body = block_code_str(doc, block_idx);
 const float h = view.custom_fence_estimate_fn(lang, body, available_width, view.font_size_px, view.custom_fence_user_data);
 return (std::isfinite(h) && h > 0.f) ? std::fmin(h, 4096.f) : 0.f;
}

struct NativeDraw {
 EtchStr source;
 InlayDiagramResult diagram_result;
 InlayDiagramMeta diagram_meta;
 InlayDiagramDesc diagram_desc;
 InlayMathPrepared math_prep;
 bool diagram;
 EtchTheme theme;
 EtchColor text_color;
};

void draw_native(EtchRect, void* user) {
 const auto& draw = *static_cast<NativeDraw*>(user);
 etch_push_theme(&draw.theme);
 if (draw.diagram) {
  inlay_diagram_draw(draw.diagram_result, draw.diagram_desc, draw.diagram_meta);
 } else {
  const EtchColor col = draw.text_color.a != 0 ? draw.text_color : etch_get_theme(etch_current_context()).text_primary;
  inlay_math_draw_prepared(draw.math_prep, {0, 0}, col);
 }
 etch_pop_theme();
}

float native_math_box(EtchStr source, float font, uint32_t id, float max_width, EtchColor text_color = {},
                      bool display_math = true, const InlayMathPrepared* pre_math = nullptr, float top_pad = 0.f) {
 auto* ctx = etch_current_context();
 EtchStr copied = source;
 if (!pre_math) {
  auto* copy = source.length ? static_cast<char*>(etch_frame_arena_alloc(ctx, source.length, 1)) : nullptr;
  if (source.length && !copy) { etch_text(source, nullptr); return 0.f; }
  if (copy) std::memcpy(copy, source.chars, source.length);
  copied = {copy, source.length, false};
 }
 InlayMathPrepared math_prep = {};
 if (pre_math) {
  math_prep = *pre_math;
 } else {
  if (!inlay_math_prepare(copied, font, display_math, &math_prep)) { etch_text(copied, nullptr); return 0.f; }
  if (display_math && max_width > 0.f && math_prep.metrics.width > max_width) {
   constexpr float kMathMinScale = 0.55f;
   float s = std::fmax(kMathMinScale, std::fmin(1.0f, max_width / math_prep.metrics.width));
   InlayMathPrepared scaled = {};
   if (inlay_math_prepare(copied, std::fmax(8.0f, font * s), true, &scaled)) {
    math_prep = scaled;
    for (int iter = 0; iter < 2 && math_prep.metrics.width > max_width && s > kMathMinScale; ++iter) {
     s = std::fmax(kMathMinScale, s * (max_width / math_prep.metrics.width) * 0.99f);
     if (inlay_math_prepare(copied, std::fmax(8.0f, font * s), true, &scaled)) math_prep = scaled;
     else break;
    }
   }
  }
 }
 const float width = math_prep.metrics.width;
 const float height = math_prep.metrics.height;
 const bool needs_hscroll = width > max_width + 0.5f;
 const float scroll_pad_b = (display_math && needs_hscroll) ? 14.f : 0.f;
 const float extra_h = display_math ? (8.f + scroll_pad_b) : 0.f;
 const bool needs_vscroll = (height + extra_h + top_pad) > 4096.f;
 const float box_h = std::fmin(height + extra_h + top_pad, 4096.f);
 if (display_math && max_width > 0.f) {
  auto wrap = etch_box_desc_default();
  wrap.width = etch_sizing_fixed(max_width);
  wrap.height = etch_sizing_fit(0, 0);
  wrap.align_x = needs_hscroll ? ETCH_ALIGN_X_LEFT : ETCH_ALIGN_X_CENTER;
  etch_begin_box(&wrap);
 }
 auto box = etch_box_desc_default();
 box.id = id;
 box.width = etch_sizing_fixed(std::fmin(width, max_width));
 box.height = etch_sizing_fixed(box_h);
 box.scroll_y = needs_vscroll;
 box.scroll_x = needs_hscroll;
 box.clip_children = true;
 if (top_pad > 0.f) box.padding = {0, 0, top_pad, 0};
 etch_begin_box(&box);
 etch_emit_a11y_node(id, ETCH_A11Y_MATH, ETCH_STR_LIT("Math formula"), copied,
                     ETCH_A11Y_STATE_NONE, 0u, 0.f, {});
 if (needs_hscroll || needs_vscroll) {
  auto content = etch_box_desc_default();
  content.width = etch_sizing_fixed(width);
  content.height = etch_sizing_fixed(height + extra_h);
  etch_begin_box(&content);
 }
 auto* draw = static_cast<NativeDraw*>(etch_frame_arena_alloc(ctx, sizeof(NativeDraw), alignof(NativeDraw)));
 if (draw) {
  *draw = {copied, {}, {}, {}, math_prep, false, etch_get_theme(ctx), text_color};
  etch_draw_after_layout(draw_native, draw, false);
 }
 if (needs_hscroll || needs_vscroll) etch_end_box();
 etch_end_box();
 if (display_math && max_width > 0.f) etch_end_box();
 return box_h;
}

float baseline_top_lead(uint16_t font_id, float font_size, float line_h) noexcept {
 const auto fm = etch_font_metrics(font_id, font_size);
 return std::fmax(0.0f, 0.5f * (line_h - (fm.ascent + fm.descent)));
}

InlayDocStyle resolved_style(const InlayDocViewDesc& view) noexcept {
 InlayDocStyle out = inlay_doc_style_default();
 if (!view.style) return out;
 const uint32_t copy_n = (view.style->struct_size > 0u && view.style->struct_size < sizeof(InlayDocStyle))
  ? view.style->struct_size : uint32_t(sizeof(InlayDocStyle));
 std::memcpy(&out, view.style, copy_n);
 out.struct_size = uint32_t(sizeof(InlayDocStyle));
 return out;
}
float effective_line_scale(const InlayDocStyle& style) noexcept {
 return style.line_height_scale > 0.f ? style.line_height_scale : 1.5f;
}
float effective_heading_font(const InlayDocViewDesc& view, const InlayDocStyle& style, uint32_t level) noexcept {
 if (level >= 1u && level <= 6u && style.heading_scale[level - 1u] > 0.f) return view.font_size_px * style.heading_scale[level - 1u];
 return view.font_size_px + float(7u - level) * 2.f;
}
uint16_t effective_sans_font(const InlayDocStyle& style) noexcept {
 return style.font_id != ETCH_INVALID_FONT ? style.font_id : uint16_t(ETCH_FONT_SANS);
}
uint16_t effective_bold_font(const InlayDocStyle& style) noexcept {
 return style.bold_font_id != ETCH_INVALID_FONT ? style.bold_font_id : uint16_t(ETCH_FONT_BOLD);
}
uint16_t effective_mono_font(const InlayDocStyle& style) noexcept {
 return style.mono_font_id != ETCH_INVALID_FONT ? style.mono_font_id : uint16_t(ETCH_FONT_MONO);
}
float effective_code_font_size(float font, const InlayDocStyle& style) noexcept {
 return (style.code_font_scale > 0.f) ? std::fmax(8.f, font * style.code_font_scale) : std::fmax(9.f, font * 0.90f);
}
float effective_inline_code_font_size(float font, const InlayDocStyle& style) noexcept {
 return (style.code_font_scale > 0.f) ? std::fmax(8.f, font * style.code_font_scale) : std::fmax(9.f, font * 0.88f);
}

struct ResolvedImage {
 struct SDL_GPUTexture* texture;
 float width, height, radius;
 bool valid;
};

ResolvedImage resolve_doc_image(const InlayDocViewDesc& view, EtchStr alt, EtchStr src, float max_width) {
 ResolvedImage out = {};
 if (!view.image_resolver_fn) return out;
 InlayImageResult img = {};
 if (!view.image_resolver_fn(alt, src, &img, view.image_resolver_user_data)) return out;
 if (!img.texture || !std::isfinite(img.width_px) || !std::isfinite(img.height_px) || img.width_px <= 0.f || img.height_px <= 0.f) return out;
 float w = img.width_px, h = img.height_px;
 if (w > max_width && max_width > 0.f) {
  const float s = max_width / w;
  w = max_width;
  h *= s;
 }
 out.texture = img.texture;
 out.width = w;
 out.height = h;
 out.radius = std::isfinite(img.radius_px) && img.radius_px > 0.f ? img.radius_px : 0.f;
 out.valid = true;
 return out;
}

void draw_image_fallback(EtchStr alt, uint32_t id, float font, const InlayDocStyle& style, const EtchTheme& theme) {
 const EtchStr label = alt.length ? alt : ETCH_STR_LIT("image");
 auto pill = etch_box_desc_default();
 pill.id = id;
 pill.padding = etch_padding_xy(8, 4);
 pill.background = theme.surface_subtle;
 pill.border_color = theme.border_subtle;
 pill.border_width = 1;
 pill.radius = etch_corners_all(theme.radius_small_px);
 pill.continuous_corners = true;
 pill.align_y = ETCH_ALIGN_Y_CENTER;
 etch_begin_box(&pill);
 auto td = etch_text_desc_default();
 td.font_size_px = std::fmax(11.f, font * 0.85f);
 td.font_id = effective_sans_font(style);
 td.color = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
 td.wrap = false;
 auto* ctx = etch_current_context();
 char* buf = static_cast<char*>(etch_frame_arena_alloc(ctx, size_t(label.length) + 2, 1));
 if (buf) {
  buf[0] = '[';
  std::memcpy(buf + 1, label.chars, label.length);
  buf[label.length + 1] = ']';
  etch_text({buf, label.length + 2u, false}, &td);
 } else {
  etch_text(label, &td);
 }
 etch_end_box();
}

struct PendingTaskToggle {
 uint32_t source_offset, block_index, item_index;
 bool checked, triggered;
};

float block_padding(const InlayDocViewDesc& view, InlayBlockKind kind) noexcept {
 return kind == INLAY_CODE_BLOCK || kind == INLAY_ALERT || kind == INLAY_BLOCKQUOTE ? 12.f : view.block_padding_px;
}

float block_nest_indent(const InlayBlock& b, float font) noexcept {
 float x = 0.f;
 if (b.quote_depth > 1u) x += float(b.quote_depth - 1u) * 14.f;
 else if (b.quote_depth == 1u && b.kind != INLAY_BLOCKQUOTE && b.kind != INLAY_ALERT) x += 14.f;
 if (b.list_depth > 0u && b.kind != INLAY_LIST && b.kind != INLAY_TASK_LIST) {
  x += float(b.list_depth) * std::fmax(16.f, font * 1.1f);
 }
 return x;
}

bool details_body(const InlayMeasure& m, const InlayRow& row) noexcept {
 const auto& range = m.details[row.block];
 return m.open[row.block] && row.offset + row.length > range.body && row.offset < range.end;
}

bool skipped_row(const InlayMeasure& m, const InlayRow& row) noexcept {
 return row.separator || (row.kind == INLAY_DETAILS && !row.first && !details_body(m, row));
}

constexpr float collapsed_height = -1.f;
constexpr uint32_t inline_open = 1u << 30, inline_close = 1u << 31;

bool append_inline(InlayMeasure* m, InlayInline token) noexcept {
 if (!inlay_grow_pod(m->tokens, m->token_capacity, m->token_count + 1u, 64u, 16u * 1024u * 1024u)) return false;
 m->tokens[m->token_count++] = token;
 return true;
}

bool inline_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\r'; }
bool inline_space_at(const char* text, uint32_t pos, uint32_t end) noexcept {
 if (pos >= end) return false;
 if (inline_space(text[pos])) return true;
 // UTF-8 ideographic space U+3000 (\xE3\x80\x80)
 return pos + 2u < end &&
        static_cast<uint8_t>(text[pos]) == 0xE3u &&
        static_cast<uint8_t>(text[pos + 1u]) == 0x80u &&
        static_cast<uint8_t>(text[pos + 2u]) == 0x80u;
}
bool inline_space_before(const char* text, uint32_t pos, uint32_t line_start) noexcept {
 if (pos <= line_start) return false;
 if (inline_space(text[pos - 1u])) return true;
 return pos >= line_start + 3u &&
        static_cast<uint8_t>(text[pos - 3u]) == 0xE3u &&
        static_cast<uint8_t>(text[pos - 2u]) == 0x80u &&
        static_cast<uint8_t>(text[pos - 1u]) == 0x80u;
}
bool inline_cjk_stop(const char* text, uint32_t p, uint32_t end) noexcept {
 const uint8_t b0 = static_cast<uint8_t>(text[p]);
 if (b0 < 0xE3u || p + 2u >= end) return false;
 const uint8_t b1 = static_cast<uint8_t>(text[p + 1u]);
 return (b0 == 0xE3u && b1 == 0x80u) || (b0 >= 0xE4u && b0 <= 0xE9u) || (b0 == 0xEFu && b1 >= 0xBCu);
}
bool inline_alnum(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool scan_balanced_paren_url(const char* text, uint32_t url_start, uint32_t end, uint32_t* out_close) noexcept {
 uint32_t p = url_start;
 int depth = 0;
 while (p < end) {
  const char ch = text[p];
  if (ch == '\\' && p + 1u < end) { p += 2u; continue; }
  if (ch == '(') { ++depth; ++p; continue; }
  if (ch == ')') { if (depth == 0) { *out_close = p; return true; } --depth; ++p; continue; }
  ++p;
 }
 return false;
}

bool scan_link_bracket(const char* text, uint32_t inner_start, uint32_t end, uint32_t* out_close) noexcept {
 uint32_t p = inner_start;
 int depth = 0;
 while (p < end) {
  const char ch = text[p];
  if (ch == '\\' && p + 1u < end) { p += 2u; continue; }
  if (ch == '[') { ++depth; ++p; continue; }
  if (ch == ']') { if (depth == 0) { *out_close = p; return true; } --depth; ++p; continue; }
  ++p;
 }
 return false;
}

bool match_autolink_url(const char* text, uint32_t pos, uint32_t end, uint32_t* out_end) noexcept {
 const uint32_t rem = end - pos;
 bool ok_scheme = false;
 if (rem >= 8u && (!std::memcmp(text + pos, "https://", 8) || !std::memcmp(text + pos, "http://", 7))) ok_scheme = true;
 else if (rem >= 5u && !std::memcmp(text + pos, "www.", 4)) ok_scheme = true;
 if (!ok_scheme) return false;
 uint32_t p = pos;
 while (p < end && !inline_space(text[p]) && !inline_cjk_stop(text, p, end) &&
        text[p] != '<' && text[p] != '>' && text[p] != '"' && text[p] != '\'') ++p;
 while (p > pos && (text[p - 1u] == '.' || text[p - 1u] == ',' || text[p - 1u] == ';' ||
                    text[p - 1u] == ':' || text[p - 1u] == '!' || text[p - 1u] == '?')) --p;
 if (p > pos && text[p - 1u] == ')') {
  int bal = 0;
  for (uint32_t k = pos; k < p; ++k) { if (text[k] == '(') ++bal; else if (text[k] == ')') --bal; }
  while (bal < 0 && p > pos && text[p - 1u] == ')') { --p; ++bal; }
 }
 if (p <= pos + 7u) return false;
 *out_end = p;
 return true;
}

bool inline_line(InlayMeasure* m, const char* text, uint32_t pos, uint32_t end,
                 uint32_t base_flags = 0, uint32_t link_url_off = 0, uint32_t link_url_len = 0,
                 bool streaming_repair = false, uint32_t html_depth = 0u) noexcept {
 const uint32_t first = m->token_count, line_start = pos;
 uint32_t opens[6], depth = 0;
 bool no_paren_math = false;
 const bool in_link = (base_flags & InlayInlineLink) != 0;
 while (pos < end) {
  const uint32_t start = pos;
  InlayInline token = {pos, 1, link_url_off, link_url_len, base_flags};
  const char c = text[pos];
  if (c == '$' && pos + 1u < end && text[pos + 1u] != '$' && !inline_space_at(text, pos + 1u, end)) {
   uint32_t close = pos + 1u;
   while (close < end) {
    if (text[close] == '\\' && close + 1u < end) { close += 2u; continue; }
    if (text[close] == '$') break;
    ++close;
   }
   const bool valid_close = close < end && close > pos + 1u && !inline_space_before(text, close, line_start) &&
                            (close + 1u >= end || text[close + 1u] < '0' || text[close + 1u] > '9');
   if (valid_close) {
    token = {pos + 1u, close - pos - 1u, pos, close + 1u - pos, InlayInlineMath | base_flags};
    pos = close + 1u;
   } else if (streaming_repair && close == end && end > pos + 1u && !inline_space_before(text, end, line_start)) {
    token = {pos + 1u, end - pos - 1u, pos, end - pos, InlayInlineMath | base_flags};
    pos = end;
   }
  } else if (!no_paren_math && c == '\\' && pos + 1u < end && text[pos + 1u] == '(') {
   uint32_t close = pos + 2u;
   while (close + 1u < end && !(text[close] == '\\' && text[close + 1u] == ')')) ++close;
   if (close + 1u < end) {
    token = {pos + 2u, close - pos - 2u, pos, close + 2u - pos, InlayInlineMath | base_flags};
    pos = close + 2u;
   } else no_paren_math = true;
  } else if (c == '`') {
   uint32_t ticks = 1;
   while (pos + ticks < end && text[pos + ticks] == '`' && ticks < 8u) ++ticks;
   uint32_t scan = pos + ticks, match_pos = end;
   while (scan < end) {
    if (text[scan] == '`') {
     uint32_t run = 1;
     while (scan + run < end && text[scan + run] == '`') ++run;
     if (run == ticks) { match_pos = scan; break; }
     scan += run;
    } else ++scan;
   }
   if (match_pos < end) {
    uint32_t cs = pos + ticks, ce = match_pos;
    if (ticks >= 2u && ce - cs >= 3u && text[cs] == ' ' && text[ce - 1u] == ' ') {
     bool all_sp = true;
     for (uint32_t k = cs; k < ce; ++k) if (text[k] != ' ') { all_sp = false; break; }
     if (!all_sp) { ++cs; --ce; }
    }
    const uint32_t span_off = in_link ? link_url_off : pos;
    const uint32_t span_len = in_link ? link_url_len : (match_pos + ticks - pos);
    token = {cs, ce - cs, span_off, span_len, InlayInlineCode | base_flags};
    pos = match_pos + ticks;
   } else if (streaming_repair) {
    if (pos + ticks < end) {
     const uint32_t span_off = in_link ? link_url_off : pos;
     const uint32_t span_len = in_link ? link_url_len : (end - pos);
     token = {pos + ticks, end - (pos + ticks), span_off, span_len, InlayInlineCode | base_flags};
     pos = end;
    } else {
     pos = end;
     continue;
    }
   } else {
    token = {pos, ticks, link_url_off, link_url_len, base_flags};
    pos += ticks;
   }
  } else if (c == '<') {
   uint32_t close = pos + 1u;
   while (close < end && text[close] != '>') ++close;
   if (close < end && text[close] == '>') {
    const uint32_t inner_len = close - (pos + 1u);
    const char* inner = text + pos + 1u;
    auto tag_ci = [&](const char* s, uint32_t n, const char* lit) noexcept -> bool {
     const size_t ln = std::strlen(lit);
     if (n != ln) return false;
     for (size_t k = 0u; k < ln; ++k) {
      char a = s[k];
      if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a' - 'A'));
      if (a != lit[k]) return false;
     }
     return true;
    };
    auto find_close_tag = [&](const char* tag_name, uint32_t from, uint32_t* out_close_start, uint32_t* out_after) noexcept -> bool {
     const uint32_t tn = static_cast<uint32_t>(std::strlen(tag_name));
     uint32_t nest = 0u;
     for (uint32_t k = from; k + tn + 2u <= end; ++k) {
      if (text[k] != '<') continue;
      if (k + tn + 3u <= end && text[k + 1u] == '/' && tag_ci(text + k + 2u, tn, tag_name)) {
       uint32_t gt = k + 2u + tn;
       while (gt < end && (text[gt] == ' ' || text[gt] == '\t')) ++gt;
       if (gt < end && text[gt] == '>') {
        if (nest == 0u) {
         *out_close_start = k;
         *out_after = gt + 1u;
         return true;
        }
        --nest;
        k = gt;
       }
      } else if (tag_ci(text + k + 1u, tn, tag_name)) {
       const uint32_t nxt = k + 1u + tn;
       if (nxt < end && (text[nxt] == '>' || text[nxt] == ' ' || text[nxt] == '\t')) {
        ++nest;
       }
      }
     }
     return false;
    };
    auto parse_attr = [&](uint32_t name_len_v, const char* attr, uint32_t* out_off, uint32_t* out_len) noexcept -> bool {
     const uint32_t al = static_cast<uint32_t>(std::strlen(attr));
     for (uint32_t k = name_len_v; k + al + 2u < inner_len; ++k) {
      if (tag_ci(inner + k, al, attr) && inner[k + al] == '=') {
       uint32_t v = k + al + 1u;
       if (v < inner_len && (inner[v] == '"' || inner[v] == '\'')) {
        const char q = inner[v++];
        const uint32_t vs = v;
        while (v < inner_len && inner[v] != q) ++v;
        if (v < inner_len) { *out_off = pos + 1u + vs; *out_len = v - vs; return true; }
       }
      }
     }
     return false;
    };
    // 1. Autolink <https://...>, <http://...>, <mailto:...>
    bool no_ws = true;
    for (uint32_t k = 0u; k < inner_len; ++k) if (inline_space(inner[k])) { no_ws = false; break; }
    if (!in_link && no_ws && inner_len >= 8u &&
        (!std::memcmp(inner, "https://", 8) || !std::memcmp(inner, "http://", 7) || !std::memcmp(inner, "mailto:", 7))) {
     token = {pos + 1u, inner_len, pos + 1u, inner_len, InlayInlineLink};
     pos = close + 1u;
    } else {
     // Extract tag name (letters only)
     uint32_t name_len = 0u;
     while (name_len < inner_len && ((inner[name_len] >= 'a' && inner[name_len] <= 'z') || (inner[name_len] >= 'A' && inner[name_len] <= 'Z'))) {
      ++name_len;
     }
     uint32_t cs = 0u, after = 0u;
     uint32_t nested_flag = 0u;
     bool is_html_a = false;
     uint32_t a_href_off = 0u, a_href_len = 0u;
     if (tag_ci(inner, name_len, "br")) {
      token = {pos, close + 1u - pos, link_url_off, link_url_len, InlayInlineBreak | base_flags};
      pos = close + 1u;
     } else if (!in_link && tag_ci(inner, name_len, "img")) {
      uint32_t src_off = 0u, src_len = 0u, alt_off = pos + 1u, alt_len = 0u;
      if (parse_attr(name_len, "src", &src_off, &src_len) && src_len > 0u) {
       (void)parse_attr(name_len, "alt", &alt_off, &alt_len);
       token = {alt_off, alt_len, src_off, src_len, InlayInlineImage};
       pos = close + 1u;
      }
     } else if (!in_link && tag_ci(inner, name_len, "a") && parse_attr(name_len, "href", &a_href_off, &a_href_len) &&
                a_href_len > 0u && find_close_tag("a", close + 1u, &cs, &after)) {
      is_html_a = true;
      nested_flag = InlayInlineLink;
     } else if (tag_ci(inner, name_len, "code") && find_close_tag("code", close + 1u, &cs, &after)) {
      token = {close + 1u, cs - (close + 1u), in_link ? link_url_off : pos, in_link ? link_url_len : (after - pos), InlayInlineCode | base_flags};
      pos = after;
     } else if (tag_ci(inner, name_len, "kbd") && find_close_tag("kbd", close + 1u, &cs, &after)) {
      nested_flag = InlayInlineKbd;
     } else if (tag_ci(inner, name_len, "sub") && find_close_tag("sub", close + 1u, &cs, &after)) {
      nested_flag = InlayInlineSub;
     } else if (tag_ci(inner, name_len, "sup") && find_close_tag("sup", close + 1u, &cs, &after)) {
      nested_flag = InlayInlineSup;
     } else if (tag_ci(inner, name_len, "mark") && find_close_tag("mark", close + 1u, &cs, &after)) {
      nested_flag = InlayInlineHighlight;
     } else if ((tag_ci(inner, name_len, "u") && find_close_tag("u", close + 1u, &cs, &after)) ||
                (tag_ci(inner, name_len, "ins") && find_close_tag("ins", close + 1u, &cs, &after))) {
      nested_flag = InlayInlineUnderline;
     } else if ((tag_ci(inner, name_len, "del") && find_close_tag("del", close + 1u, &cs, &after)) ||
                (tag_ci(inner, name_len, "s") && find_close_tag("s", close + 1u, &cs, &after))) {
      nested_flag = InlayInlineStrike;
     } else if ((tag_ci(inner, name_len, "b") && find_close_tag("b", close + 1u, &cs, &after)) ||
                (tag_ci(inner, name_len, "strong") && find_close_tag("strong", close + 1u, &cs, &after))) {
      nested_flag = InlayInlineBold;
     } else if ((tag_ci(inner, name_len, "i") && find_close_tag("i", close + 1u, &cs, &after)) ||
                (tag_ci(inner, name_len, "em") && find_close_tag("em", close + 1u, &cs, &after))) {
      nested_flag = InlayInlineEmphasis;
     }
     if (nested_flag != 0u) {
      const uint32_t body_start = close + 1u;
      const uint32_t eff_url_off = is_html_a ? a_href_off : link_url_off;
      const uint32_t eff_url_len = is_html_a ? a_href_len : link_url_len;
      bool has_nested_markup = false;
      if (html_depth < 8u) {
       for (uint32_t k = body_start; k < cs; ++k) {
        const char ch = text[k];
        if (ch == '<' || ch == '*' || ch == '_' || ch == '`' || ch == '~' || ch == '[' || ch == '$') {
         has_nested_markup = true;
         break;
        }
       }
      }
      if (has_nested_markup) {
       if (!inline_line(m, text, body_start, cs, base_flags | nested_flag, eff_url_off, eff_url_len, streaming_repair, html_depth + 1u)) {
        return false;
       }
       pos = after;
       continue;
      }
      token = {body_start, cs - body_start, eff_url_off, eff_url_len, nested_flag | base_flags};
      pos = after;
     }
    }
   }
  } else if (!in_link && (c == 'h' || c == 'w') && (pos == line_start || inline_space(text[pos - 1u]) || text[pos - 1u] == '(')) {
   uint32_t url_end = 0;
   if (match_autolink_url(text, pos, end, &url_end)) {
    token = {pos, url_end - pos, pos, url_end - pos, InlayInlineLink};
    pos = url_end;
   }
  } else if (!in_link && c == '!' && pos + 1u < end && text[pos + 1u] == '[') {
   uint32_t bracket = 0, paren = 0;
   if (scan_link_bracket(text, pos + 2u, end, &bracket) && bracket + 1u < end && text[bracket + 1u] == '(' &&
       scan_balanced_paren_url(text, bracket + 2u, end, &paren)) {
    token = {pos + 2u, bracket - (pos + 2u), bracket + 2u, paren - (bracket + 2u), InlayInlineImage};
    pos = paren + 1u;
   }
  } else if (!in_link && c == '[') {
   if (pos + 1u < end && text[pos + 1u] == '^') {
    uint32_t fn_end = pos + 2u;
    while (fn_end < end && text[fn_end] != ']' && !inline_space(text[fn_end]) && text[fn_end] != '[') ++fn_end;
    if (fn_end < end && fn_end > pos + 2u && text[fn_end] == ']') {
     token = {pos + 2u, fn_end - (pos + 2u), pos, fn_end + 1u - pos, InlayInlineFootnote};
     pos = fn_end + 1u;
    }
   }
   if (pos == start) {
    uint32_t bracket = 0, paren = 0;
    if (scan_link_bracket(text, pos + 1u, end, &bracket)) {
     bool matched_link = false;
     uint32_t url_off = 0, url_len = 0, next_pos = 0;
     if (bracket + 1u < end && text[bracket + 1u] == '(' &&
         scan_balanced_paren_url(text, bracket + 2u, end, &paren)) {
      url_off = bracket + 2u;
      url_len = paren - url_off;
      next_pos = paren + 1u;
      matched_link = true;
     } else if (streaming_repair && bracket + 1u < end && text[bracket + 1u] == '(') {
      url_off = bracket + 2u;
      url_len = end - url_off;
      next_pos = end;
      matched_link = true;
     } else if (m->doc && m->doc->ref_def_count > 0u) {
      // Full [text][label], collapsed [label][], or shortcut [label] reference link!
      const InlayRefDef* ref = nullptr;
      if (bracket + 1u < end && text[bracket + 1u] == '[') {
       uint32_t rclose = 0;
       if (scan_link_bracket(text, bracket + 2u, end, &rclose)) {
        const uint32_t lbl_off = (rclose > bracket + 2u) ? (bracket + 2u) : (pos + 1u);
        const uint32_t lbl_len = (rclose > bracket + 2u) ? (rclose - (bracket + 2u)) : (bracket - (pos + 1u));
        ref = inlay_doc_find_ref_def(m->doc, text + lbl_off, lbl_len);
        if (ref) next_pos = rclose + 1u;
       }
      } else {
       ref = inlay_doc_find_ref_def(m->doc, text + pos + 1u, bracket - (pos + 1u));
       if (ref) next_pos = bracket + 1u;
      }
      if (ref) {
       url_off = ref->url_off;
       url_len = ref->url_len;
       matched_link = true;
      }
     }
     if (matched_link) {
      bool has_nested = false;
      for (uint32_t k = pos + 1u; k < bracket; ++k) {
       if (std::strchr("`*_~=", text[k])) { has_nested = true; break; }
      }
      if (has_nested && bracket > pos + 1u) {
       const uint32_t before_nested = m->token_count;
       if (!inline_line(m, text, pos + 1u, bracket, InlayInlineLink, url_off, url_len)) return false;
       if (m->token_count > before_nested) { pos = next_pos; continue; }
      }
      token = {pos + 1u, bracket - pos - 1u, url_off, url_len, InlayInlineLink};
      pos = next_pos;
     }
    }
   }
  } else if (c == '*' || c == '_' || c == '~' || c == '=') {
   uint32_t stop = pos + 1u;
   while (stop < end && text[stop] == c) ++stop;
   const uint32_t run = stop - pos;
   const bool under = c == '_';
   const bool can_close = pos > line_start && !inline_space_before(text, pos, line_start) && (!under || stop == end || !inline_alnum(text[stop]));
   const bool can_open = stop < end && !inline_space_at(text, stop, end) && (!under || pos == line_start || !inline_alnum(text[pos - 1u]));
   if (streaming_repair && !can_close && !can_open && stop == end && run <= 3u &&
       (pos == line_start || inline_space_before(text, pos, line_start))) {
    pos = stop;
    continue;
   }
   if (can_close || (can_open && (((c == '*' || under) && run <= 3u) || ((c == '~' || c == '=') && run == 2u)))) {
    while (pos < stop) {
     const uint32_t left = stop - pos;
     uint32_t flag = c == '~' ? InlayInlineStrike : c == '=' ? InlayInlineHighlight : left >= 2u ? InlayInlineBold : InlayInlineEmphasis;
     uint32_t match = depth;
     if (can_close) {
      for (uint32_t i = depth; i > 0u; --i) {
       const auto& open = m->tokens[opens[i - 1u]];
       if (text[open.offset] == c && (open.length == left || (left >= 3u && open.length < left)) &&
           open.offset + open.length < start) {
        match = i - 1u;
        flag = open.flags;
        break;
       }
      }
     }
     if (match == depth && (left > 3u || ((c == '~' || c == '=') && left != 2u))) {
      if (!append_inline(m, {pos, left, link_url_off, link_url_len, base_flags})) return false;
      break;
     }
     const uint32_t width = flag == InlayInlineEmphasis ? 1u : 2u;
     uint32_t flags = 0;
     if (match < depth) {
      if ((c == '*' || under) && match + 1u < depth) {
       auto& open = m->tokens[opens[match]];
       auto& next = m->tokens[opens[match + 1u]];
       if (open.offset + open.length == next.offset && open.length + next.length == 3u && text[next.offset] == c) {
        const uint32_t outer_width = next.length;
        next.offset = open.offset + outer_width;
        next.length = open.length;
        open.length = outer_width;
        open.flags = next.flags;
        next.flags = flag;
        ++match;
       }
      }
      while (depth > match + 1u) m->tokens[opens[--depth]].flags = base_flags;
      m->tokens[opens[--depth]].flags = flag | inline_open;
      flags = flag | inline_close;
     } else if (can_open && depth < 6u) {
      bool already_open = false;
      for (uint32_t i = 0; i < depth; ++i) already_open |= m->tokens[opens[i]].flags == flag;
      if (!already_open) { opens[depth++] = m->token_count; flags = flag; }
      else flags = base_flags;
     } else {
      flags = base_flags;
     }
     if (!append_inline(m, {pos, width, link_url_off, link_url_len, flags})) return false;
     pos += width;
    }
    pos = stop;
    continue;
   }
   pos = stop;
   token.length = run;
  }
  if (pos == start) {
   if (c == '\\' && pos + 1u < end && std::strchr("\\|`*_~[$=!<", text[pos + 1u])) ++pos;
   ++pos;
   while (pos < end && !std::strchr("`[*_~$\\=!<", text[pos])) {
    if ((text[pos] == 'h' || text[pos] == 'w') && !in_link &&
        (inline_space(text[pos - 1u]) || text[pos - 1u] == '(')) {
     uint32_t dummy = 0;
     if (match_autolink_url(text, pos, end, &dummy)) break;
    }
    ++pos;
   }
   token.length = pos - start;
  }
  if (!append_inline(m, token)) return false;
 }
 if (streaming_repair) {
  while (depth) {
   auto& op = m->tokens[opens[--depth]];
   if (op.offset + op.length < end) {
    op.flags |= inline_open;
   } else {
    op.length = 0u;
    op.flags = base_flags;
   }
  }
 } else {
  while (depth) m->tokens[opens[--depth]].flags = base_flags;
 }
 uint32_t active = 0, out = first;
 for (uint32_t i = first; i < m->token_count; ++i) {
  auto t = m->tokens[i];
  if (t.flags & inline_open) { active |= t.flags & ~inline_open; continue; }
  if (t.flags & inline_close) { active &= ~(t.flags & ~inline_close); continue; }
  if (!t.length && !(t.flags & (InlayInlineMath | InlayInlineImage))) continue;
  t.flags |= active | base_flags;
  if (out > first && !(t.flags & (InlayInlineCode | InlayInlineLink | InlayInlineMath | InlayInlineFootnote | InlayInlineImage))) {
   auto& previous = m->tokens[out - 1u];
   if (previous.flags == t.flags && previous.offset + previous.length == t.offset) {
    previous.length += t.length;
    continue;
   }
  }
  m->tokens[out++] = t;
 }
 m->token_count = out;
 return true;
}

void table_row_range(EtchStr* line, uint32_t* start) noexcept {
 while (*start < line->length && inline_space(line->chars[*start])) ++*start;
 while (line->length > *start && inline_space(line->chars[line->length - 1u])) --line->length;
 if (*start < line->length && line->chars[*start] == '|') ++*start;
}

bool table_escape_at(const char* text, uint32_t end, uint32_t pos) noexcept {
 return text[pos] == '\\' && pos + 1u < end && (text[pos + 1u] == '\\' || text[pos + 1u] == '|');
}

uint32_t table_cell_end(EtchStr line, uint32_t pos) noexcept {
 while (pos < line.length && line.chars[pos] != '|') {
  if (table_escape_at(line.chars, line.length, pos)) ++pos;
  ++pos;
 }
 return pos;
}

EtchStr trimmed_table_cell(EtchStr line, uint32_t start, uint32_t stop) noexcept {
 while (start < stop && inline_space(line.chars[start])) ++start;
 while (stop > start && inline_space(line.chars[stop - 1u])) --stop;
 return {line.chars + start, stop - start, false};
}

EtchStr table_line(EtchStr source, const InlayRow& row, uint16_t quote_depth = 0) noexcept {
 auto line = slice(source, row.offset, row.length);
 if (line.length && line.chars[line.length - 1u] == '\n') --line.length;
 if (line.length && line.chars[line.length - 1u] == '\r') --line.length;
 if (quote_depth > 0u) {
  const uint32_t skip = strip_quote_prefix(line.chars, line.length, quote_depth);
  line.chars += skip;
  line.length -= skip;
 }
 return line;
}

uint32_t table_columns(EtchStr line) noexcept {
 uint32_t start = 0, count = 0;
 table_row_range(&line, &start);
 for (; start < line.length; start = table_cell_end(line, start) + 1u) ++count;
 return count;
}

EtchAlignX table_alignment(EtchStr rule, uint32_t* start) noexcept {
 if (*start >= rule.length) return ETCH_ALIGN_X_LEFT;
 const uint32_t end = table_cell_end(rule, *start);
 uint32_t a = *start, b = end;
 while (a < b && inline_space(rule.chars[a])) ++a;
 while (b > a && inline_space(rule.chars[b - 1u])) --b;
 *start = end + 1u;
 const bool right = a < b && rule.chars[b - 1u] == ':';
 return right ? (rule.chars[a] == ':' ? ETCH_ALIGN_X_CENTER : ETCH_ALIGN_X_RIGHT) : ETCH_ALIGN_X_LEFT;
}

float estimate_row(const InlayDocViewDesc& view, const InlayDocStyle& style, float width, const InlayBlock& b,
                   EtchStr text, bool first, bool last, bool diagram, uint32_t columns = 1, EtchStr img_src = {},
                   uint32_t block_idx = 0) {
 const float padding = block_padding(view, b.kind);
 const float eff_w = std::fmax(1.f, width - block_nest_indent(b, view.font_size_px));
 if (diagram) return 200;
 if (b.kind == INLAY_MATH_BLOCK) return view.font_size_px * 4 + 32;
 if (b.kind == INLAY_THEMATIC_BREAK) return 9.5f + 2 * padding;
 if (b.kind == INLAY_IMAGE) {
  const float avail = std::fmax(1.f, eff_w - 2 * padding);
  const auto img = resolve_doc_image(view, text, img_src, avail);
  return (img.valid ? img.height : std::fmax(11.f, view.font_size_px * 0.85f) * 1.5f + 8.f) + 2 * padding;
 }
 const float line_scale = effective_line_scale(style);
 const float font = b.kind == INLAY_HEADING ? effective_heading_font(view, style, b.level)
  : b.kind == INLAY_FOOTNOTE ? std::fmax(10.f, view.font_size_px * 0.85f) : view.font_size_px;
 const float line_height = font * line_scale;
 if (b.kind == INLAY_TABLE) {
  const float cell_width = std::fmax(1.f, eff_w - 2 * padding) / float(columns);
  const float available = std::fmax(1.f, cell_width - 2 * view.table_cell_padding_x);
  uint32_t start = 0, longest = 0;
  table_row_range(&text, &start);
  for (uint32_t i = 0; i < columns && start < text.length; ++i) {
   const uint32_t stop = table_cell_end(text, start);
   if (stop - start > longest) longest = stop - start;
   start = stop + 1u;
  }
  const float height = std::fmax(1.f, std::ceil(float(longest) * font * .5f / available)) * line_height;
  return std::fmin(4096.f, height + 2 * view.table_cell_padding_y) + (float(first) + float(last)) * padding;
 }
 const bool code = b.kind == INLAY_CODE_BLOCK;
 const float available = std::fmax(1.f, eff_w - 2 * padding);
 float height = 0;
 for (uint32_t pos = 0; pos < text.length;) {
  uint32_t stop = pos;
  while (stop < text.length && text.chars[stop] != '\n') ++stop;
  const float lines = code ? 1.f : std::fmax(1.f, std::ceil(float(stop - pos) * font * .5f / available));
  height += lines * line_height + 4;
  pos = stop + 1u;
 }
 const bool has_code_header = code && first && (!view.hide_code_copy_button || b.language_length || view.code_header_fn);
 const float header = has_code_header
  ? std::fmax((!view.hide_code_copy_button || view.code_header_fn) ? 30.f : 0.f, b.language_length ? line_height : 0.f) + 4.f
  : (b.kind == INLAY_FOOTNOTE && first ? 8.f : 0.f);
 const float list_vpad = (first ? std::fmax(4.f, padding * 0.45f) : 2.f) + (last ? std::fmax(4.f, padding * 0.45f) : 2.f);
 const float v_pad = code
  ? ((first ? (has_code_header ? 8.f : padding) : 2.f) + (last ? padding : 2.f))
  : ((b.kind == INLAY_LIST || b.kind == INLAY_TASK_LIST)
      ? list_vpad
      : (2 * padding + ((b.kind == INLAY_HEADING && first && block_idx > 0u) ? (b.level <= 2u ? 8.f : 5.f) : 0.f)));
 return std::fmax(0.f, height - 4) + v_pad + header;
}

float initial_row_height(const InlayMeasure& m, const InlayRow& row) {
 if (skipped_row(m, row)) return m.view.height_px == 0 ? 0.f : 1.f;
 const auto& block = m.doc->blocks[row.block];
 if (row.kind == INLAY_DETAILS && row.first && !details_body(m, row)) return 32 + 2 * m.view.block_padding_px;
 if (row.is_custom_fence) {
  const float eff_w = std::fmax(32.f, m.width - block_nest_indent(block, m.view.font_size_px));
  const float custom_h = custom_fence_estimate(m.view, m.doc, row.block, std::fmax(1.f, eff_w - 2 * m.view.block_padding_px));
  if (custom_h > 0.f) return custom_h + 2 * m.view.block_padding_px;
 }
 const EtchStr source = doc_source_str(m.doc);
 const EtchStr img_src = block.kind == INLAY_IMAGE ? slice(source, block.language_offset, block.language_length) : EtchStr{};
 EtchStr row_text = (block.flags & INLAY_BLOCK_FLAG_SYNTHETIC)
  ? EtchStr{m.doc->ast_text + m.doc->block_meta[row.block].pool_offset + row.offset, row.length, false}
  : table_line(source, row, block.kind == INLAY_TABLE ? block.quote_depth : 0u);
 return estimate_row(m.view, m.style, m.width, block, row_text,
                     row.first, row.last_in_block, diagram_block(m.doc, block),
                     row.kind == INLAY_TABLE ? m.rows[row.block_first_row].table_columns : 1u, img_src, row.block);
}

float measured_row_height(const InlayMeasure& m, uint32_t row) noexcept {
 // Estimates survive an append. Actual layout heights in the open fence belong to one revision.
 if (m.code_tail.first_row <= row && row <= m.code_tail.row &&
     m.rows[row].height_revision != m.revision) return 0.f;
 return m.heights[row];
}

float block_height(uint32_t index, void* user) {
 const auto& m = *static_cast<InlayMeasure*>(user);
 if (m.revision != m.doc->revision || index >= m.count) return 28;
 const float height = measured_row_height(m, index);
 if (height == collapsed_height) return 0;
 return height == 0 ? m.rows[index].estimate : height;
}

void invalidate_row_height(InlayMeasure& m, uint32_t row) noexcept {
 m.heights[row] = 0.f;
 m.rows[row].estimate = 0.f;
 if (row < m.frozen_rows) m.frozen_rows = 0u;
 if (row < m.code_tail.row) m.code_tail.source_end = 0u;
}

bool cache_inline(InlayMeasure* m, EtchStr source, bool streaming_repair) noexcept {
 const uint32_t tail = m->width == 0 ? 0u : m->parsed_tail;
 while (m->token_count && m->tokens[m->token_count - 1u].offset >= tail) --m->token_count;
 const uint32_t frozen = m->token_count;
 uint32_t low = 0, high = m->doc->block_count;
 while (low < high) {
  const uint32_t mid = low + (high - low) / 2u;
  const auto& b = m->doc->blocks[mid];
  if (b.offset + b.length <= tail) low = mid + 1u; else high = mid;
 }
 for (uint32_t i = low; i < m->doc->block_count; ++i) {
  const auto& b = m->doc->blocks[i];
  if (b.kind == INLAY_CODE_BLOCK || b.kind == INLAY_MATH_BLOCK || b.kind == INLAY_IMAGE ||
      (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC)) continue;
  const uint32_t last = b.offset + b.length;
  const uint32_t start_pos = b.kind == INLAY_FOOTNOTE ? b.content_offset : b.offset;
  for (uint32_t pos = start_pos > tail ? start_pos : tail; pos < last;) {
   uint32_t end = pos;
   while (end < last && source.chars[end] != '\n') ++end;
   uint32_t lpos = pos;
   if (b.quote_depth > 0u) lpos += strip_quote_prefix(source.chars + lpos, end - lpos, b.quote_depth);
   const bool repair_line = streaming_repair && (i + 1u == m->doc->block_count) && (end == last);
   if (b.kind == INLAY_TABLE) {
    auto line = slice(source, lpos, end - lpos);
    uint32_t start = 0;
    table_row_range(&line, &start);
    while (start < line.length) {
     const uint32_t stop = table_cell_end(line, start);
     const bool repair_cell = repair_line && stop >= line.length;
     if (!inline_line(m, source.chars, lpos + start, lpos + stop, 0u, 0u, 0u, repair_cell)) { m->token_count = frozen; return false; }
     start = stop + 1u;
    }
   } else if (!inline_line(m, source.chars, lpos, end, 0u, 0u, 0u, repair_line)) { m->token_count = frozen; return false; }
   pos = end < last ? end + 1u : end;
  }
 }
 return true;
}

uint32_t finish_inline_row(const InlayMeasure* m, uint32_t pos, uint32_t stop, uint32_t limit, bool decorate) noexcept {
 uint32_t low = 0, high = m->token_count;
 while (low < high) { const uint32_t mid = low + (high - low) / 2u; if (m->tokens[mid].offset <= stop) low = mid + 1u; else high = mid; }
 if (low < m->token_count) {
  const auto& t = m->tokens[low];
  if ((t.flags & InlayInlineMath) && stop > t.url_offset && stop < t.url_offset + t.url_length) return t.url_offset + t.url_length;
 }
 if (low) {
  const auto& t = m->tokens[low - 1u];
  if ((t.flags & InlayInlineMath) && stop > t.url_offset && stop < t.url_offset + t.url_length) return t.url_offset + t.url_length;
  if ((t.flags & InlayInlineFootnote) && stop > t.url_offset && stop < t.url_offset + t.url_length) return t.url_offset + t.url_length;
  const uint32_t text_end = t.offset + t.length;
  const bool link = (t.flags & InlayInlineLink) != 0, image = (t.flags & InlayInlineImage) != 0;
  if (link || image || (t.flags & InlayInlineCode)) {
   const bool inline_url = (link || image) && t.url_offset >= text_end &&
                           t.url_offset + t.url_length + 1u <= m->doc->source_size;
   const uint32_t token_end = inline_url ? t.url_offset + t.url_length + 1u
    : ((t.flags & InlayInlineCode) && !link && t.url_length ? t.url_offset + t.url_length : text_end + 1u);
   const uint32_t token_start = image ? (t.offset >= 2u ? t.offset - 2u : 0u)
    : ((t.flags & InlayInlineCode) && !link && t.url_length ? t.url_offset : (t.offset ? t.offset - 1u : 0u));
   if (stop < token_end) {
    if (stop >= text_end || t.length + 2u <= limit) return token_end;
    if (token_start > pos) return token_start;
    if (decorate || token_end - pos <= 16384u) return token_end;
   }
  }
 }
 return stop;
}

uint32_t table_text_copy(const char* src, uint32_t len, char* dst, bool synthetic = false) noexcept {
 uint32_t count = 0;
 for (uint32_t i = 0; i < len; ++i) {
  if (table_escape_at(src, len, i)) {
   if (!synthetic && src[i + 1u] == '\\') {
    if (dst) dst[count] = src[i];
    ++count;
   }
   ++i;
  }
  if (dst) dst[count] = src[i];
  ++count;
 }
 return count;
}

EtchStr table_text(EtchStr text, EtchContext* ctx, bool synthetic = false) {
 uint32_t first = 0;
 while (first + 1u < text.length) {
  if (table_escape_at(text.chars, text.length, first)) {
   if (synthetic || text.chars[first + 1u] == '|') break;
   ++first;
  }
  ++first;
 }
 if (first + 1u >= text.length) return text;
 auto* copy = static_cast<char*>(etch_frame_arena_alloc(ctx, text.length, 1));
 if (!copy) return text;
 std::memcpy(copy, text.chars, first);
 const uint32_t count = table_text_copy(text.chars + first, text.length - first, copy + first, synthetic);
 return {copy, first + count, false};
}

// ---------- Unified Document Plain-Text & Selection Helpers ----------

bool push_u32(uint32_t** arr, uint32_t* count, uint32_t* cap, uint32_t val) noexcept {
 if (!inlay_grow_pod(*arr, *cap, *count + 1u, 64u, 16u * 1024u * 1024u)) return false;
 (*arr)[(*count)++] = val;
 return true;
}

bool id_in_list(const uint32_t* arr, uint32_t count, uint32_t id) noexcept {
 if (!id) return false;
 for (uint32_t i = 0; i < count; ++i) if (arr[i] == id) return true;
 return false;
}

void record_vis_seg(InlayMeasure* m, const InlaySelSegment& seg) noexcept {
 if (!seg.element_id || !seg.doc_len) return;
 if (!inlay_grow_pod(m->vis_segs, m->vis_seg_cap, m->vis_seg_count + 1u, 64u, 16u * 1024u * 1024u)) return;
 m->vis_segs[m->vis_seg_count++] = seg;
}

void apply_segment_selection(const InlayMeasure* m, uint32_t line_id, uint32_t doc_start, uint32_t doc_len) noexcept {
 if (!line_id || !doc_len) return;
 if (m->doc_sel_active && m->doc_sel_anchor != m->doc_sel_focus) {
  const uint32_t lo = m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus;
  const uint32_t hi = m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus;
  const uint32_t ov_lo = lo > doc_start ? lo : doc_start;
  const uint32_t ov_hi = hi < doc_start + doc_len ? hi : doc_start + doc_len;
  if (ov_hi > ov_lo) {
   if (m->doc_sel_sync_needed || !etch_has_text_selection(line_id)) {
    etch_set_text_selection(line_id, ov_lo - doc_start, ov_hi - doc_start);
   }
   return;
  }
 }
 if (etch_has_text_selection(line_id)) {
  etch_clear_text_selection(line_id);
 }
}

uint32_t utf8_clamp(const char* s, uint32_t len, uint32_t pos) noexcept {
 if (pos >= len) return len;
 while (pos > 0u && (uint8_t(s[pos]) & 0xC0u) == 0x80u) --pos;
 return pos;
}

uint32_t utf8_trim_truncated_end(const char* s, uint32_t len) noexcept {
 uint32_t i = len;
 while (i > 0u && (static_cast<uint8_t>(s[i - 1u]) & 0xC0u) == 0x80u) --i;
 if (i == 0u) return 0u;
 const uint8_t lead = static_cast<uint8_t>(s[i - 1u]);
 uint32_t need = 1u;
 if ((lead & 0x80u) == 0u) need = 1u;
 else if ((lead & 0xE0u) == 0xC0u) need = 2u;
 else if ((lead & 0xF0u) == 0xE0u) need = 3u;
 else if ((lead & 0xF8u) == 0xF0u) need = 4u;
 const uint32_t avail = len - (i - 1u);
 return avail < need ? (i - 1u) : len;
}

uint32_t utf8_next(const char* s, uint32_t len, uint32_t pos) noexcept {
 size_t p = pos;
 (void)inlay_utf8_next(s, len, &p);
 return uint32_t(p);
}

uint32_t hit_test_seg_byte(const InlayMeasure* m, const InlaySelSegment& seg, EtchRect r, EtchVec2 ptr) noexcept {
 if (!m->plain_text || seg.doc_start + seg.doc_len > m->plain_len || !seg.doc_len) return seg.doc_start;
 const char* txt = m->plain_text + seg.doc_start;
 const uint32_t n = seg.doc_len;
 const float lx = ptr.x - r.x;
 const float ly = ptr.y - r.y;
 if (ly < 0.f) return seg.doc_start;
 if (ly >= r.h) return seg.doc_start + n;

 // Determine which visual wrapped line ly falls on.
 uint32_t line_beg = 0, line_end = n;
 const float lh = seg.line_height > 1.f ? seg.line_height : (seg.font_size * 1.4f);
 if (seg.wrap && r.h > lh * 1.45f && r.w > 1.f) {
  const uint32_t target_line = uint32_t(std::fmax(0.f, std::floor(ly / lh)));
  uint32_t cur_line = 0, p = 0;
  while (p < n) {
   uint32_t lb = p;
   uint32_t best_break = p;
   while (p < n) {
    uint32_t next_word = p;
    while (next_word < n && txt[next_word] != ' ') next_word = utf8_next(txt, n, next_word);
    uint32_t after_sp = next_word;
    while (after_sp < n && txt[after_sp] == ' ') ++after_sp;
    const float w = etch_measure_text({txt + lb, next_word - lb, false}, seg.font_id, seg.font_size, 0.f).x;
    if (w > r.w && best_break > lb) break;
    best_break = after_sp;
    p = after_sp;
    if (w > r.w) break;
   }
   if (best_break == lb) best_break = utf8_next(txt, n, lb);
   if (cur_line == target_line || best_break >= n) {
    line_beg = lb;
    line_end = best_break;
    break;
   }
   ++cur_line;
   p = best_break;
  }
 }
 if (lx <= 0.f) return seg.doc_start + line_beg;
 uint32_t best_pos = line_beg;
 float best_dist = std::fabs(lx);
 uint32_t p = line_beg;
 while (p < line_end) {
  const uint32_t next = utf8_next(txt, line_end, p);
  const float x = etch_measure_text({txt + line_beg, next - line_beg, false}, seg.font_id, seg.font_size, 0.f).x;
  const float d = std::fabs(x - lx);
  if (d < best_dist) { best_dist = d; best_pos = next; }
  if (x > lx && d > best_dist) break;
  p = next;
 }
 return seg.doc_start + best_pos;
}

uint32_t hit_test_doc_offset(const InlayMeasure* m, EtchVec2 ptr) noexcept {
 if (!m || !m->vis_seg_count) return 0u;
 int32_t exact = -1;
 int32_t best_band = -1;
 float best_band_dx = 1e30f;
 int32_t nearest_above = -1;
 float above_dist = 1e30f;
 int32_t nearest_below = -1;
 float below_dist = 1e30f;

 for (uint32_t i = 0; i < m->vis_seg_count; ++i) {
  const auto& s = m->vis_segs[i];
  const EtchRect r = etch_element_bounds(s.element_id);
  if (r.w <= 0.f || r.h <= 0.f) continue;
  if (ptr.x >= r.x && ptr.x <= r.x + r.w && ptr.y >= r.y && ptr.y <= r.y + r.h) {
   exact = int32_t(i);
   break;
  }
  if (ptr.y >= r.y && ptr.y <= r.y + r.h) {
   const float dx = ptr.x < r.x ? (r.x - ptr.x) : (ptr.x - (r.x + r.w));
   if (dx < best_band_dx) { best_band_dx = dx; best_band = int32_t(i); }
  } else if (r.y + r.h < ptr.y) {
   const float dy = ptr.y - (r.y + r.h);
   if (dy < above_dist || (std::fabs(dy - above_dist) < 1.f)) { above_dist = dy; nearest_above = int32_t(i); }
  } else {
   const float dy = r.y - ptr.y;
   if (dy < below_dist) { below_dist = dy; nearest_below = int32_t(i); }
  }
 }
 if (exact >= 0) {
  const auto& s = m->vis_segs[exact];
  return hit_test_seg_byte(m, s, etch_element_bounds(s.element_id), ptr);
 }
 if (best_band >= 0) {
  const auto& s = m->vis_segs[best_band];
  const EtchRect r = etch_element_bounds(s.element_id);
  return ptr.x <= r.x ? s.doc_start : (s.doc_start + s.doc_len);
 }
 if (nearest_above < 0 && nearest_below >= 0) {
  return m->vis_segs[nearest_below].doc_start;
 }
 if (nearest_below < 0 && nearest_above >= 0) {
  const auto& s = m->vis_segs[nearest_above];
  return s.doc_start + s.doc_len;
 }
 if (nearest_above >= 0 && nearest_below >= 0) {
  if (above_dist <= below_dist) {
   const auto& s = m->vis_segs[nearest_above];
   return s.doc_start + s.doc_len;
  }
  return m->vis_segs[nearest_below].doc_start;
 }
 return 0u;
}

bool append_plain_bytes(InlayMeasure* m, const char* s, uint32_t n) noexcept {
 if (!n) return true;
 if (!inlay_grow_pod(m->plain_text, m->plain_cap, m->plain_len + n, 1024u, 64u * 1024u * 1024u)) {
  m->frozen_rows = 0u; // Rebuild a partial index on the next projection.
  m->code_tail.source_end = 0u;
  return false;
 }
 std::memcpy(m->plain_text + m->plain_len, s, n);
 m->plain_len += n;
 return true;
}

uint32_t extract_inline_range_plain(const InlayMeasure* m, EtchStr source, uint32_t start, uint32_t end, bool table, char* out) noexcept {
 uint32_t low = 0, high = m->token_count;
 while (low < high) {
  const uint32_t mid = low + (high - low) / 2u;
  if (m->tokens[mid].offset + m->tokens[mid].length <= start) low = mid + 1u; else high = mid;
 }
 uint32_t wp = 0;
 for (uint32_t i = low; i < m->token_count && m->tokens[i].offset < end; ++i) {
  const auto& t = m->tokens[i];
  const uint32_t a = t.offset > start ? t.offset : start;
  const uint32_t b = t.offset + t.length < end ? t.offset + t.length : end;
  if (b <= a) continue;
  if (table) {
   wp += table_text_copy(source.chars + a, b - a, out ? out + wp : nullptr);
  } else {
   if (out) std::memcpy(out + wp, source.chars + a, b - a);
   wp += b - a;
  }
 }
 return wp;
}

EtchColor code_header_bg_color(const InlayDocStyle& style, const EtchTheme& theme) noexcept {
 if (style.code_header_bg.a != 0) return style.code_header_bg;
 if (inlay_is_dark_theme(theme)) {
  return theme.surface_control.a != 0 ? theme.surface_control : theme.bg_elevated;
 }
 return theme.bg_node_canvas.a != 0 ? theme.bg_node_canvas : theme.surface_control;
}

void render_copy_button(InlayDoc* doc, InlayMeasure* measure, uint32_t block_idx, uint32_t row_id,
                        float font_size_px, EtchStr payload) noexcept {
 const uint64_t now_ms = SDL_GetTicks();
 const bool copied_active = block_idx < measure->open_capacity && measure->copied_until_ms &&
  measure->copied_until_ms[block_idx] > now_ms;
 if (copied_active) etch_request_redraw(doc->context);
 auto btn = etch_button_desc_default();
 btn.id = etch_id_index(row_id, 1);
 push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, btn.id);
 btn.variant = ETCH_BUTTON_GHOST;
 const EtchStr raw_lbl = copied_active
  ? inlay_ui_string_get(doc->ui_strings, InlayUiStrCopied, ETCH_STR_LIT("Copied"))
  : inlay_ui_string_get(doc->ui_strings, InlayUiStrCopy, ETCH_STR_LIT("Copy"));
 btn.label = doc->context && raw_lbl.length > 0u
  ? etch_frame_arena_push_str(doc->context, raw_lbl.chars, raw_lbl.length) : raw_lbl;
 btn.font_size_px = std::fmax(11.f, font_size_px * 0.78f);
 btn.padding = etch_padding_xy(6, 2);
 if (etch_button(&btn)) {
  char* copy = static_cast<char*>(etch_frame_arena_alloc(doc->context, size_t(payload.length) + 1u, 1));
  if (copy) { std::memcpy(copy, payload.chars, payload.length); copy[payload.length] = 0; etch_set_clipboard_text(copy); }
  if (block_idx < measure->open_capacity && measure->copied_until_ms) {
   measure->copied_until_ms[block_idx] = now_ms + 1500u;
   etch_request_redraw(doc->context);
  }
 }
}

bool ascii_ieq(EtchStr a, const char* lit) noexcept {
 const size_t n = std::strlen(lit);
 if (a.length != n) return false;
 for (size_t i = 0; i < n; ++i) {
  char c = a.chars[i];
  if (c >= 'A' && c <= 'Z') c = char(c + 'a' - 'A');
  if (c != lit[i]) return false;
 }
 return true;
}

EtchColor alert_accent_from_kind(uint8_t alert_kind, const InlayDocStyle& style, const EtchTheme& theme) noexcept {
 if (alert_kind >= INLAY_ALERT_NOTE && alert_kind <= INLAY_ALERT_CAUTION) {
  const EtchColor custom = style.alert_colors[alert_kind - 1u];
  if (custom.a != 0) return custom;
 }
 switch (alert_kind) {
  case INLAY_ALERT_CAUTION: return theme.danger;
  case INLAY_ALERT_WARNING: return theme.warning;
  case INLAY_ALERT_TIP: return theme.syntax_string;
  case INLAY_ALERT_IMPORTANT: return theme.accent_secondary.a != 0 ? theme.accent_secondary : theme.accent;
  default: return theme.accent;
 }
}

EtchColor alert_accent_color(EtchStr source, const InlayBlock& full, const InlayDocStyle& style, const EtchTheme& theme) noexcept {
 if (full.alert_kind != INLAY_ALERT_NONE) return alert_accent_from_kind(full.alert_kind, style, theme);
 uint32_t pos = full.content_offset, end = pos + full.content_length;
 if (pos < end && source.chars[pos] == '>') ++pos;
 if (pos < end && source.chars[pos] == ' ') ++pos;
 if (pos + 2u < end && source.chars[pos] == '[' && source.chars[pos + 1u] == '!') {
  uint32_t s = pos + 2u, e = s;
  while (e < end && source.chars[e] != ']' && source.chars[e] != '\n' && source.chars[e] != '\r') ++e;
  const EtchStr tag = slice(source, s, e - s);
  if (ascii_ieq(tag, "CAUTION")) return alert_accent_from_kind(INLAY_ALERT_CAUTION, style, theme);
  if (ascii_ieq(tag, "WARNING")) return alert_accent_from_kind(INLAY_ALERT_WARNING, style, theme);
  if (ascii_ieq(tag, "TIP")) return alert_accent_from_kind(INLAY_ALERT_TIP, style, theme);
  if (ascii_ieq(tag, "IMPORTANT")) return alert_accent_from_kind(INLAY_ALERT_IMPORTANT, style, theme);
  if (ascii_ieq(tag, "NOTE")) return alert_accent_from_kind(INLAY_ALERT_NOTE, style, theme);
 }
 return alert_accent_from_kind(INLAY_ALERT_NOTE, style, theme);
}

const InlayListItemMeta* list_item_meta(const InlayDoc* doc, const InlayRow& row) noexcept {
 return row.list_item_index < doc->list_item_count ? &doc->list_items[row.list_item_index] : nullptr;
}

bool list_item_source_start(const InlayRow& row, const InlayListItemMeta* meta, uint32_t pos) noexcept {
 return meta ? pos == meta->line_offset : (row.first && pos == row.offset);
}

uint32_t strip_list_indent(EtchStr* line) noexcept {
 uint32_t indent_bytes = 0, indent_spaces = 0;
 while (indent_bytes < line->length && indent_spaces < 32u &&
        (line->chars[indent_bytes] == ' ' || line->chars[indent_bytes] == '\t')) {
  indent_spaces += line->chars[indent_bytes] == '\t' ? 2u : 1u;
  ++indent_bytes;
 }
 line->chars += indent_bytes;
 line->length -= indent_bytes;
 return indent_spaces;
}

// Compute trimmed list line bounds (after stripping quote prefix, indent, and list marker)
void strip_list_marker(EtchStr* line, const InlayListItemMeta* meta, bool* out_ordered, bool* out_task, EtchStr* out_marker, uint32_t* out_trim) noexcept {
 const EtchStr bullets[3] = {ETCH_STR_LIT("•"), ETCH_STR_LIT("◦"), ETCH_STR_LIT("▪")};
 const uint32_t indent_spaces = strip_list_indent(line);
 const uint32_t nest = meta ? (meta->list_depth > 0u ? uint32_t(meta->list_depth - 1u) : 0u)
                            : (indent_spaces / 2u > 6u ? 6u : indent_spaces / 2u);
 EtchStr marker = bullets[nest < 2u ? nest : 2u];
 uint32_t trim = 0;
 bool ordered = false;
 bool task = false;
 if (line->length >= 6u && (line->chars[0] == '-' || line->chars[0] == '*' || line->chars[0] == '+') &&
     line->chars[1] == ' ' && line->chars[2] == '[' && line->chars[4] == ']' && line->chars[5] == ' ') {
  task = true;
  trim = 6u;
 } else if (line->length >= 2u && (line->chars[0] == '-' || line->chars[0] == '*' || line->chars[0] == '+') &&
            (line->chars[1] == ' ' || line->chars[1] == '\t')) {
  trim = 2u;
 } else {
  uint32_t digits = 0;
  while (digits < line->length && line->chars[digits] >= '0' && line->chars[digits] <= '9') ++digits;
  if (digits && digits + 1u < line->length && (line->chars[digits] == '.' || line->chars[digits] == ')') &&
      (line->chars[digits + 1u] == ' ' || line->chars[digits + 1u] == '\t')) {
   marker = {line->chars, digits + 1u, false};
   trim = digits + 2u;
   ordered = true;
   if (line->length >= trim + 4u && line->chars[trim] == '[' && line->chars[trim + 2u] == ']' && line->chars[trim + 3u] == ' ') {
    task = true;
    trim += 4u;
   }
  } else if (meta && meta->is_task) {
   task = true;
  }
 }
 if (out_ordered) *out_ordered = ordered;
 if (out_task) *out_task = task;
 if (out_marker) *out_marker = marker;
 if (out_trim) *out_trim = trim;
}

EtchStr list_line_content(EtchStr line, const InlayDoc* doc, const InlayRow& row, uint32_t pos) noexcept {
 const auto* meta = list_item_meta(doc, row);
 if (list_item_source_start(row, meta, pos)) {
  uint32_t trim = 0u;
  strip_list_marker(&line, meta, nullptr, nullptr, nullptr, &trim);
  line.chars += trim;
  line.length -= trim;
 } else {
  strip_list_indent(&line);
 }
 return line;
}

void build_plain_text_index(InlayMeasure* m, uint32_t first_row, uint32_t plain_len, uint32_t prev_block) noexcept {
 m->plain_len = plain_len;
 const InlayDoc* doc = m->doc;
 const EtchStr source = doc_source_str(doc);

 for (uint32_t i = first_row;; ++i) {
  if (i == m->frozen_rows) {
   m->frozen_plain_len = m->plain_len;
   m->frozen_plain_block = prev_block;
  }
  if (m->code_tail.source_end && i == m->code_tail.row) {
   m->code_tail.plain_len = m->plain_len;
   m->code_tail.plain_block = prev_block;
  }
  if (i == m->count) break;
  auto& row = m->rows[i];
  row.doc_text_offset = m->plain_len;
  row.doc_text_length = 0;
  if (skipped_row(*m, row)) continue;
  const auto& full_blk = doc->blocks[row.block];
  if (full_blk.kind == INLAY_THEMATIC_BREAK || full_blk.kind == INLAY_IMAGE || full_blk.kind == INLAY_MATH_BLOCK ||
      diagram_block(doc, full_blk) || row.is_custom_fence) {
   continue;
  }
  const bool new_block = row.block != prev_block;
  const bool sep_nl = !new_block && row.offset > 0u &&
   ((full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC)
     ? (doc->ast_text[doc->block_meta[row.block].pool_offset + row.offset - 1u] == '\n')
     : (source.chars[row.offset - 1u] == '\n'));

  // Compute row text length first so we only insert block separators for non-empty rows!
  const uint32_t saved_len = m->plain_len;
  if (prev_block != UINT32_MAX) {
   if (new_block) append_plain_bytes(m, "\n\n", 2u);
   else if (sep_nl) append_plain_bytes(m, "\n", 1u);
  }
  const uint32_t row_start = m->plain_len;

  if (full_blk.kind == INLAY_CODE_BLOCK) {
   const EtchStr code_src = block_code_str(doc, row.block);
   const uint32_t base_off = (full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) ? 0u : full_blk.content_offset;
   uint32_t pos = row.offset >= base_off ? (row.offset - base_off) : 0u;
   const uint32_t end = pos + row.length <= code_src.length ? pos + row.length : code_src.length;
   bool first_line = true;
   while (pos < end) {
    uint32_t next = pos;
    while (next < end && code_src.chars[next] != '\n') ++next;
    uint32_t ll = next - pos;
    if (ll && code_src.chars[pos + ll - 1u] == '\r') --ll;
    if (!first_line) append_plain_bytes(m, "\n", 1u);
    first_line = false;
    append_plain_bytes(m, code_src.chars + pos, ll);
    pos = next < end ? next + 1u : end;
   }
  } else if (full_blk.kind == INLAY_TABLE) {
   const bool synth_t = (full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
   const EtchStr tsrc = synth_t ? block_code_str(doc, row.block) : source;
   EtchStr line = table_line(tsrc, row, synth_t ? 0u : full_blk.quote_depth);
   const uint32_t columns = m->rows[row.block_first_row].table_columns;
   uint32_t start = 0;
   table_row_range(&line, &start);
   for (uint32_t col = 0; col < columns && start < line.length; ++col) {
    const uint32_t stop = table_cell_end(line, start);
    if (col > 0u) append_plain_bytes(m, "\t", 1u);
    if (synth_t) {
     const EtchStr cell = trimmed_table_cell(line, start, stop);
     const uint32_t need = table_text_copy(cell.chars, cell.length, nullptr, true);
     const uint32_t dst_off = m->plain_len;
     if (append_plain_bytes(m, cell.chars, need) && need < cell.length) {
      table_text_copy(cell.chars, cell.length, m->plain_text + dst_off, true);
     }
    } else {
     const uint32_t abs_a = uint32_t((line.chars + start) - source.chars);
     const uint32_t abs_b = uint32_t((line.chars + stop) - source.chars);
     const uint32_t need = extract_inline_range_plain(m, source, abs_a, abs_b, true, nullptr);
     if (need > 0u) {
      const uint32_t dst_off = m->plain_len;
      if (append_plain_bytes(m, source.chars, need)) {
       extract_inline_range_plain(m, source, abs_a, abs_b, true, m->plain_text + dst_off);
      }
     }
    }
    start = stop + 1u;
   }
  } else if (full_blk.kind == INLAY_DETAILS) {
   if (m->open[row.block]) {
    const auto& range = m->details[row.block];
    const uint32_t s = row.offset > range.body ? row.offset : range.body;
    const uint32_t e = row.offset + row.length < range.end ? row.offset + row.length : range.end;
    uint32_t pos = s;
    bool first_line = true;
    while (pos < e) {
     uint32_t next = pos;
     while (next < e && source.chars[next] != '\n') ++next;
     if (!first_line) append_plain_bytes(m, "\n", 1u);
     first_line = false;
     const uint32_t need = extract_inline_range_plain(m, source, pos, next, false, nullptr);
     if (need > 0u) {
      const uint32_t dst_off = m->plain_len;
      if (append_plain_bytes(m, source.chars, need)) {
       extract_inline_range_plain(m, source, pos, next, false, m->plain_text + dst_off);
      }
     }
     pos = next < e ? next + 1u : e;
    }
   }
  } else if (full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
   const EtchStr synth_buf = block_code_str(doc, row.block);
   uint32_t pos = row.offset;
   const uint32_t end = pos + row.length <= synth_buf.length ? (pos + row.length) : synth_buf.length;
   bool first_line = true;
   while (pos < end) {
    uint32_t next = pos;
    while (next < end && synth_buf.chars[next] != '\n') ++next;
    uint32_t ll = next - pos;
    if (ll && synth_buf.chars[pos + ll - 1u] == '\r') --ll;
    EtchStr line = {synth_buf.chars + pos, ll, false};
    if (full_blk.kind == INLAY_ALERT && line.length >= 3u && line.chars[0] == '[' && line.chars[1] == '!') {
     pos = next < end ? next + 1u : end;
     continue;
    }
    if (!first_line) append_plain_bytes(m, "\n", 1u);
    first_line = false;
    append_plain_bytes(m, line.chars, line.length);
    pos = next < end ? next + 1u : end;
   }
  } else {
   uint32_t pos = row.offset;
   const uint32_t end = pos + row.length;
   bool first_line = true;
   while (pos < end) {
    uint32_t next = pos;
    while (next < end && source.chars[next] != '\n') ++next;
    uint32_t logical = pos, logical_end = next;
    if (logical_end > logical && source.chars[logical_end - 1u] == '\r') --logical_end;
    uint32_t content_start = full_blk.offset;
    if (full_blk.quote_depth > 0u) {
     content_start += strip_quote_prefix(source.chars + content_start, source.length - content_start, full_blk.quote_depth);
    }
    if (full_blk.kind == INLAY_HEADING) content_start = full_blk.content_offset;
    if (full_blk.kind == INLAY_FOOTNOTE) content_start = full_blk.content_offset;
    const bool continuation = pos > content_start && pos > 0u && source.chars[pos - 1u] != '\n';
    if (!first_line) append_plain_bytes(m, "\n", 1u);
    first_line = false;
    EtchStr line = slice(source, logical, logical_end - logical);
    if (!continuation && full_blk.quote_depth > 0u) {
     const uint32_t qskip = strip_quote_prefix(line.chars, line.length, full_blk.quote_depth);
     line.chars += qskip;
     line.length -= qskip;
    }
    if (full_blk.kind == INLAY_ALERT && !continuation && line.length >= 3u && line.chars[0] == '[' && line.chars[1] == '!') {
     // Alert header tag (not emitted as selectable rich_text, skip in plain text or keep?)
     // Keep consistent with etch_text (non-selectable label) -> 0 selectable bytes!
     pos = next < end ? next + 1u : end;
     continue;
    }
    if ((full_blk.kind == INLAY_LIST || full_blk.kind == INLAY_TASK_LIST) && !continuation) {
     line = list_line_content(line, doc, row, pos);
    }
    const uint32_t off = uint32_t(line.chars - source.chars);
    const uint32_t r_start = pos > off ? pos : off;
    const uint32_t r_end = logical_end < off + line.length ? logical_end : (off + line.length);
    if (r_end > r_start) {
     const uint32_t need = extract_inline_range_plain(m, source, r_start, r_end, false, nullptr);
     if (need > 0u) {
      const uint32_t dst_off = m->plain_len;
      if (append_plain_bytes(m, source.chars, need)) {
       extract_inline_range_plain(m, source, r_start, r_end, false, m->plain_text + dst_off);
      }
     }
    }
    pos = next < end ? next + 1u : end;
   }
  }

  if (m->plain_len > row_start) {
   row.doc_text_offset = row_start;
   row.doc_text_length = m->plain_len - row_start;
   prev_block = row.block;
  } else {
   m->plain_len = saved_len;
   row.doc_text_offset = saved_len;
   row.doc_text_length = 0;
  }
 }
}

struct InlineRowBox {
 const EtchBoxDesc* pending;
 bool suppressed;
};

void begin_inline_row(InlineRowBox& row) {
 if (row.pending) {
  etch_begin_box(row.pending);
  row.pending = nullptr;
 }
}

bool detect_first_strong_rtl(EtchStr s) noexcept {
 if (!s.chars || s.length == 0u) return false;
 size_t p = 0u;
 while (p < s.length) {
  const uint32_t cp = inlay_utf8_next(s.chars, s.length, &p);
  if ((cp >= 0x0590u && cp <= 0x05FFu) || // Hebrew
      (cp >= 0x0600u && cp <= 0x06FFu) || // Arabic
      (cp >= 0x0700u && cp <= 0x074Fu) || // Syriac
      (cp >= 0x0750u && cp <= 0x07BFu) || // Arabic Supplement / Thaana
      (cp >= 0x08A0u && cp <= 0x08FFu) || // Arabic Extended-A
      (cp >= 0xFB50u && cp <= 0xFDFFu) || // Arabic Presentation Forms-A
      (cp >= 0xFE70u && cp <= 0xFEFFu)) { // Arabic Presentation Forms-B
   return true;
  }
  if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
      (cp >= 0x00C0u && cp <= 0x02AFu) || // Latin Extended
      (cp >= 0x0370u && cp <= 0x052Fu) || // Greek / Cyrillic
      (cp >= 0x0900u && cp <= 0x109Fu) || // Indic / Southeast Asian
      (cp >= 0x3040u && cp <= 0x9FFFu) || // CJK / Kana
      (cp >= 0xAC00u && cp <= 0xD7AFu)) { // Hangul
   return false;
  }
 }
 return false;
}

float rich_line(InlayMeasure* m, EtchStr line, uint32_t base_id, float font, InlayDocResult* result, const EtchTheme& theme,
                const InlayDocStyle& style, uint32_t range_start, uint32_t range_end, float width, bool estimate, InlineRowBox& row_box,
                uint32_t row_index, uint32_t block_index, uint32_t* io_doc_cursor,
                bool table = false, bool header = false, EtchAlignX align = ETCH_ALIGN_X_LEFT, EtchColor color_override = {}) {
 const EtchStr source = doc_source_str(m->doc);
 const uint32_t offset = uint32_t(line.chars - source.chars);
 const uint32_t start = offset + range_start, end = offset + (range_end < line.length ? range_end : line.length);
 uint32_t low = 0, high = m->token_count;
 while (low < high) {
  const uint32_t mid = low + (high - low) / 2u;
  const auto& t = m->tokens[mid];
  if (t.offset + t.length <= start) low = mid + 1u; else high = mid;
 }
 uint32_t count = 0;
 for (uint32_t i = low; i < m->token_count && m->tokens[i].offset < end; ++i) ++count;
 if (!count) return 0;
 auto* ctx = etch_current_context();
 bool math = false, has_image = false;
 const uint16_t sans_font = effective_sans_font(style);
 const uint16_t bold_font = effective_bold_font(style);
 const uint16_t mono_font = effective_mono_font(style);
 const uint16_t base_font = header
  ? (table ? bold_font : (style.bold_font_id != ETCH_INVALID_FONT ? style.bold_font_id : static_cast<uint16_t>(ETCH_FONT_SEMIBOLD)))
  : sans_font;
 float line_height = font * effective_line_scale(style);
 auto* spans = static_cast<EtchTextSpan*>(etch_frame_arena_alloc(ctx, size_t(count) * sizeof(EtchTextSpan), alignof(EtchTextSpan)));
 if (!spans) return 0;
 uint32_t emitted = count;
 uint32_t total_text_bytes = 0;
 for (uint32_t i = 0; i < count; ++i) {
  const auto& t = m->tokens[low + i];
  auto span = etch_text_span_default();
  span.font_size_px = font;
  const uint32_t a = t.offset > start ? t.offset : start, b = t.offset + t.length < end ? t.offset + t.length : end;
  span.text = {source.chars + a, b - a, false};
  if (table) span.text = table_text(span.text, ctx);
  total_text_bytes += span.text.length;
  if (t.flags & InlayInlineEmphasis) span.font_id = ETCH_FONT_ITALIC;
  if (t.flags & InlayInlineBold) span.font_id = bold_font;
  if (t.flags & InlayInlineStrike) {
   span.strikethrough = true;
   span.color = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
  }
  if (t.flags & InlayInlineUnderline) span.underline = true;
  if (t.flags & InlayInlineBreak) {
   span.text = ETCH_STR_LIT("\n");
  }
  if (t.flags & (InlayInlineSub | InlayInlineSup)) {
   span.font_size_px = std::fmax(9.f, font * 0.76f);
   span.color = style.muted_color.a != 0 ? style.muted_color : theme.text_secondary;
  }
  if (t.flags & InlayInlineKbd) {
   span.font_id = mono_font;
   span.font_size_px = std::fmax(10.f, font * 0.84f);
   span.color = style.text_color.a != 0 ? style.text_color : theme.text_primary;
   span.background = theme.bg_elevated;
   span.border_color = theme.border_control;
   span.padding_x = 5.5f;
   span.padding_y = 1.0f;
   span.bg_radius = 4.0f;
  }
  if (t.flags & InlayInlineHighlight) {
   span.background = style.highlight_bg.a != 0 ? style.highlight_bg : EtchColor{theme.accent.r, theme.accent.g, theme.accent.b, 56};
   span.padding_x = 4;
   span.bg_radius = theme.radius_small_px;
  }
  if (t.flags & InlayInlineCode) {
   span.font_id = mono_font;
   span.font_size_px = effective_inline_code_font_size(font, style);
   span.background = style.inline_code_bg.a != 0 ? style.inline_code_bg
    : (style.code_bg.a != 0 ? style.code_bg
       : (theme.surface_control.a != 0 ? theme.surface_control : theme.surface_subtle));
   if (!style.inline_code_no_border) {
    if (style.inline_code_border.a != 0) span.border_color = style.inline_code_border;
    else if (style.code_border.a != 0) span.border_color = style.code_border;
   }
   span.color = style.inline_code_color.a != 0 ? style.inline_code_color
    : (style.code_color.a != 0 ? style.code_color : theme.text_code);
   span.padding_x = style.inline_code_padding_x > 0.f ? style.inline_code_padding_x : 4.5f;
   span.padding_y = style.inline_code_padding_y > 0.f ? style.inline_code_padding_y : 0.0f;
   span.bg_radius = style.inline_code_radius_px > 0.f ? style.inline_code_radius_px : 4.0f;
  }
  if (t.flags & InlayInlineFootnote) {
   const EtchColor fn_col = style.link_color.a != 0 ? style.link_color : theme.accent;
   span.color = fn_col;
   span.background = {fn_col.r, fn_col.g, fn_col.b, 32};
   span.border_color = {fn_col.r, fn_col.g, fn_col.b, 96};
   span.font_size_px = std::fmax(10.f, font * 0.78f);
   span.padding_x = 4;
   span.padding_y = 1;
   span.bg_radius = theme.radius_small_px;
   span.id = etch_id_index(base_id, t.offset + 1u);
   line_height = std::fmax(line_height, etch_font_metrics(base_font, span.font_size_px).line_height + 2 * span.padding_y);
   if (span.id) {
    push_u32(&m->vis_span_ids, &m->vis_span_count, &m->vis_span_cap, span.id);
    if (etch_hovered(span.id)) etch_set_cursor(ETCH_CURSOR_HAND);
    if (etch_clicked(span.id) || etch_take_a11y_action(span.id, ETCH_A11Y_ACT_PRESS, nullptr, nullptr)) {
     result->clicked_link = slice(source, t.url_offset, t.url_length);
     m->last_clicked_text = span.text;
     result->clicked_kind = INLAY_INLINE_LINK;
     result->clicked_bounds = etch_element_bounds(span.id);
     result->clicked_block_index = block_index;
     result->clicked_mods = etch_key_mods();
    }
   }
  }
  if (t.flags & (InlayInlineLink | InlayInlineCode)) {
   const bool link = (t.flags & InlayInlineLink) != 0;
   EtchStr url = {};
   if (link) {
    url = slice(source, t.url_offset, t.url_length);
    span.color = style.link_color.a != 0 ? style.link_color : theme.accent;
    span.underline = true;
    span.id = etch_id_index(base_id, t.offset + 1u);
   }
   EtchStr clicked_text = span.text;
   if (m->view.inline_decorator_fn) {
    const bool continuation = a > t.offset;
    const bool split = continuation || b < t.offset + t.length;
    const EtchStr full_text = split ? slice(source, t.offset, t.length) : span.text;
    auto decorated = span;
    decorated.text = full_text;
    if (m->view.inline_decorator_fn(link ? INLAY_INLINE_LINK : INLAY_INLINE_CODE, full_text, url,
                                    &decorated, m->view.inline_decorator_user_data)) {
     const bool replaced = decorated.text.chars != full_text.chars || decorated.text.length != full_text.length;
     if (replaced && continuation) {
      spans[i] = etch_text_span_default();
      --emitted;
      continue;
     }
     clicked_text = decorated.text;
     if (!replaced && split) decorated.text = span.text;
     if (continuation) decorated.icon_id = ETCH_INVALID_ICON;
     span = decorated;
     const float size = span.font_size_px > 0 ? span.font_size_px : font;
     const uint16_t face = span.font_id == ETCH_INVALID_FONT ? base_font : span.font_id;
     const float icon = span.icon_id == ETCH_INVALID_ICON ? 0.f : (span.icon_size_px > 0 ? span.icon_size_px : size * .9f);
     line_height = std::fmax(line_height, std::fmax(etch_font_metrics(face, size).line_height, icon) + 2 * std::fmax(0.f, span.padding_y));
    }
   }
   if (span.id) {
    push_u32(&m->vis_span_ids, &m->vis_span_count, &m->vis_span_cap, span.id);
    if (etch_hovered(span.id)) etch_set_cursor(ETCH_CURSOR_HAND);
    if (link && url.length) etch_set_tooltip_text(span.id, url);
    if (etch_clicked(span.id) || etch_take_a11y_action(span.id, ETCH_A11Y_ACT_PRESS, nullptr, nullptr)) {
     result->clicked_link = link ? url : clicked_text;
     m->last_clicked_text = link ? slice(source, t.offset, t.length) : clicked_text;
     result->clicked_kind = link ? INLAY_INLINE_LINK : INLAY_INLINE_CODE;
     result->clicked_bounds = etch_element_bounds(span.id);
     result->clicked_block_index = block_index;
     result->clicked_mods = etch_key_mods();
    }
   }
  }
  math |= (t.flags & InlayInlineMath) != 0;
  has_image |= (t.flags & InlayInlineImage) != 0;
  spans[i] = span;
 }
 if (!emitted) { row_box.suppressed = true; return 0; }
 begin_inline_row(row_box);
 auto desc = etch_rich_text_desc_default();
 desc.id = base_id;
 desc.selectable = true;
 desc.font_id = base_font;
 desc.font_size_px = font;
 desc.line_height_px = line_height;
 desc.align_x = (!table && align == ETCH_ALIGN_X_LEFT && detect_first_strong_rtl(slice(source, start, end - start)))
  ? ETCH_ALIGN_X_RIGHT : align;
 if (color_override.a != 0) desc.color = color_override;
 else if (style.text_color.a != 0) desc.color = style.text_color;
 if (style.selection_color.a != 0) desc.selection_color = style.selection_color;

 if (math || has_image) {
  const auto text_fm = etch_font_metrics(base_font, font);
  const float text_lead = baseline_top_lead(base_font, font, line_height);
  const float text_base = text_lead + text_fm.ascent;
  const float text_desc = std::fmax(text_fm.descent, line_height - text_base);
  auto* preps = math ? static_cast<InlayMathPrepared*>(etch_frame_arena_alloc(ctx, size_t(count) * sizeof(InlayMathPrepared), alignof(InlayMathPrepared))) : nullptr;
  auto* math_copies = math ? static_cast<EtchStr*>(etch_frame_arena_alloc(ctx, size_t(count) * sizeof(EtchStr), alignof(EtchStr))) : nullptr;
  float max_ascent = text_base, max_descent = text_desc;
  if (preps && math_copies) {
   for (uint32_t i = 0; i < count; ++i) {
    preps[i] = {};
    math_copies[i] = {};
    if (!(m->tokens[low + i].flags & InlayInlineMath)) continue;
    const EtchStr src_m = spans[i].text;
    char* cpy = src_m.length ? static_cast<char*>(etch_frame_arena_alloc(ctx, src_m.length, 1)) : nullptr;
    if (cpy) std::memcpy(cpy, src_m.chars, src_m.length);
    math_copies[i] = {cpy, cpy ? src_m.length : 0u, false};
    if (inlay_math_prepare(math_copies[i], font, false, &preps[i])) {
     max_ascent = std::fmax(max_ascent, preps[i].metrics.baseline);
     max_descent = std::fmax(max_descent, std::fmax(0.f, preps[i].metrics.height - preps[i].metrics.baseline));
    }
   }
  }
  const float total_line_h = max_ascent + max_descent;
  auto row = etch_box_desc_default();
  row.width = etch_sizing_fixed(width);
  row.wrap = true;
  row.align_x = align;
  row.align_y = ETCH_ALIGN_Y_TOP;
  row.gap = 0;
  etch_begin_box(&row);
  for (uint32_t i = 0; i < count;) {
   const auto& t = m->tokens[low + i];
   desc.id = etch_id_index(base_id, i + 1u);
   if (t.flags & InlayInlineMath) {
    const uint32_t tok_len = spans[i].text.length;
    const bool ok_prep = preps && preps[i].metrics.valid;
    const float top_pad = ok_prep ? std::fmax(0.f, max_ascent - preps[i].metrics.baseline) : 0.f;
    const float pad_l = i > 0u ? 2.f : 0.f;
    const float pad_r = (i + 1u < count) ? 2.f : 0.f;
    if (pad_l > 0.f || pad_r > 0.f) {
     auto flank = etch_box_desc_default();
     flank.padding = {pad_l, pad_r, 0.f, 0.f};
     etch_begin_box(&flank);
    }
    native_math_box(ok_prep ? math_copies[i] : spans[i].text, font, desc.id, std::fmax(1.f, width - pad_l - pad_r),
                    desc.color.a != 0 && !etch_color_is_theme_auto(desc.color) ? desc.color : EtchColor{},
                    false, ok_prep ? &preps[i] : nullptr, top_pad);
    if (pad_l > 0.f || pad_r > 0.f) etch_end_box();
    if (io_doc_cursor) *io_doc_cursor += tok_len;
    ++i;
   } else if (t.flags & InlayInlineImage) {
    const uint32_t tok_len = spans[i].text.length;
    const EtchStr alt = slice(source, t.offset, t.length);
    const EtchStr src = slice(source, t.url_offset, t.url_length);
    const auto img = resolve_doc_image(m->view, alt, src, width);
    const float img_h = img.valid ? img.height : std::fmax(11.f, font * 0.85f) * 1.5f + 8.f;
    const float top_pad = std::fmax(0.f, (total_line_h - img_h) * 0.5f);
    const float pad_l = i > 0u ? 2.f : 0.f;
    const float pad_r = (i + 1u < count) ? 2.f : 0.f;
    if (top_pad > 0.5f || pad_l > 0.f || pad_r > 0.f) {
     auto wrap = etch_box_desc_default();
     wrap.padding = {pad_l, pad_r, top_pad, 0.f};
     etch_begin_box(&wrap);
    }
    if (img.valid) {
     auto idesc = etch_image_desc_default();
     idesc.id = desc.id;
     idesc.texture = img.texture;
     idesc.width = etch_sizing_fixed(img.width);
     idesc.height = etch_sizing_fixed(img.height);
     idesc.radius = etch_corners_all(img.radius);
     idesc.continuous_corners = true;
     etch_image(&idesc);
     if (etch_hovered(idesc.id)) etch_set_cursor(ETCH_CURSOR_HAND);
     if (result && etch_clicked(idesc.id)) {
      result->clicked_link = src;
      m->last_clicked_text = alt;
      result->clicked_kind = INLAY_INLINE_IMAGE;
      result->clicked_bounds = etch_element_bounds(idesc.id);
      result->clicked_block_index = block_index;
      result->clicked_mods = etch_key_mods();
     }
    } else draw_image_fallback(alt, desc.id, font, style, theme);
    if (top_pad > 0.5f || pad_l > 0.f || pad_r > 0.f) etch_end_box();
    if (io_doc_cursor) *io_doc_cursor += tok_len;
    ++i;
   } else {
    // Merge contiguous non-math/non-image spans into a single etch_text_spans run!
    uint32_t run_end = i + 1u;
    uint32_t run_bytes = spans[i].text.length;
    while (run_end < count && !(m->tokens[low + run_end].flags & (InlayInlineMath | InlayInlineImage))) {
     run_bytes += spans[run_end].text.length;
     ++run_end;
    }
    const uint32_t seg_start = io_doc_cursor ? *io_doc_cursor : 0u;
    const float top_pad = std::fmax(0.f, max_ascent - text_base);
    if (top_pad > 0.5f) { auto wrap = etch_box_desc_default(); wrap.padding = {0, 0, top_pad, 0}; etch_begin_box(&wrap); }
    etch_text_spans(spans + i, run_end - i, &desc);
    if (io_doc_cursor) {
     apply_segment_selection(m, desc.id, seg_start, run_bytes);
     record_vis_seg(m, {desc.id, row_index, block_index, seg_start, run_bytes, base_font, 0, font, line_height, true});
     *io_doc_cursor += run_bytes;
    }
    if (top_pad > 0.5f) etch_end_box();
    i = run_end;
   }
  }
  etch_end_box();
 } else {
  const uint32_t seg_start = io_doc_cursor ? *io_doc_cursor : 0u;
  etch_text_spans(spans, count, &desc);
  if (io_doc_cursor) {
   apply_segment_selection(m, desc.id, seg_start, total_text_bytes);
   record_vis_seg(m, {desc.id, row_index, block_index, seg_start, total_text_bytes, base_font, 0, font, line_height, true});
   *io_doc_cursor += total_text_bytes;
  }
 }
 for (uint32_t i = 0; i < count; ++i) {
  const auto& t = m->tokens[low + i];
  if ((t.flags & InlayInlineLink) && spans[i].id && spans[i].text.length) {
   const EtchStr url = slice(source, t.url_offset, t.url_length);
   etch_emit_a11y_node(spans[i].id, ETCH_A11Y_LINK, spans[i].text, url,
                       ETCH_A11Y_STATE_NONE, etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS), 0.f, {});
  }
 }
 if (!estimate) return 0;
 float advance = 0, extra_height = 0;
 for (uint32_t i = 0; i < count; ++i) {
  const auto& t = m->tokens[low + i];
  if (t.flags & InlayInlineImage) {
   const EtchStr alt = slice(source, t.offset, t.length);
   const EtchStr src = slice(source, t.url_offset, t.url_length);
   const auto img = resolve_doc_image(m->view, alt, src, width);
   if (img.valid) { advance += img.width + 4; extra_height = std::fmax(extra_height, img.height); }
   else advance += etch_measure_text(alt.length ? alt : ETCH_STR_LIT("image"), sans_font, std::fmax(11.f, font * 0.85f), 0).x + 24;
   continue;
  }
  const auto& span = spans[i];
  const float size = span.font_size_px > 0 ? span.font_size_px : font;
  const uint16_t face = span.font_id == ETCH_INVALID_FONT ? base_font : span.font_id;
  advance += etch_measure_text(span.text, face, size, span.letter_spacing).x + 2 * std::fmax(0.f, span.padding_x);
  if (span.icon_id != ETCH_INVALID_ICON) {
   advance += span.icon_size_px > 0 ? span.icon_size_px : size * .9f;
   if (span.text.length) advance += std::fmax(0.f, span.icon_gap_px);
  }
 }
 return std::fmax(extra_height, std::fmax(1.f, std::ceil(advance / width)) * line_height);
}

bool is_code_ident_start(char c) noexcept {
 return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool is_code_ident_char(char c) noexcept {
 return is_code_ident_start(c) || (c >= '0' && c <= '9');
}
bool is_code_keyword(const char* s, uint32_t len, bool sql_mode) noexcept {
 static constexpr const char* kWords[] = {
  "const","let","var","mut","fn","func","function","def","class","struct","enum","union",
  "trait","impl","interface","type","typedef","namespace","using","import","export","from","as",
  "pub","public","private","protected","static","extern","inline","constexpr","consteval","virtual","override",
  "final","noexcept","template","typename","concept","requires","auto","void","bool","char","int","long","short",
  "float","double","unsigned","signed","size_t","uint8_t","uint16_t","uint32_t","uint64_t",
  "int32_t","int64_t","usize","isize","u8","u16","u32","u64","i32","i64","f32","f64","str",
  "string","number","boolean","any","unknown","never","readonly","declare","extends","implements","abstract",
  "keyof","typeof","infer","satisfies","if","else","elif","for","while","loop","do","switch","match","case",
  "default","break","continue","return","yield","async","await","co_await","co_return","co_yield",
  "try","catch","finally","throw","raise","with","in","of","is","not","and","or","true","false",
  "null","nullptr","nil","None","True","False","self","this","super","new","delete","sizeof",
  "alignof","where","unsafe","move","ref","pass","lambda","package","module","local","then","fi","done",
  "defer","chan","go","range","select","map","export","echo","set","unset","exit","cmake_minimum_required",
  "project","add_executable","add_library","target_link_libraries","target_include_directories","find_package","option"
 };
 for (const char* word : kWords) {
  if (std::strlen(word) == len && !std::memcmp(word, s, len)) return true;
 }
 if (sql_mode) {
  static constexpr const char* kSql[] = {
   "SELECT","FROM","WHERE","JOIN","LEFT","RIGHT","INNER","OUTER","ON","GROUP","ORDER","BY",
   "HAVING","LIMIT","OFFSET","INSERT","INTO","VALUES","UPDATE","SET","DELETE","CREATE","ALTER",
   "DROP","TABLE","INDEX","VIEW","PRIMARY","KEY","FOREIGN","REFERENCES","NOT","NULL","UNIQUE",
   "AS","AND","OR","IN","IS","LIKE","DISTINCT","UNION","ALL","CASE","WHEN","THEN","ELSE","END"
  };
  for (const char* word : kSql) {
   if (std::strlen(word) == len) {
    bool eq = true;
    for (uint32_t k = 0; k < len; ++k) {
     char ch = s[k];
     if (ch >= 'a' && ch <= 'z') ch = char(ch - ('a' - 'A'));
     if (ch != word[k]) { eq = false; break; }
    }
    if (eq) return true;
   }
  }
 }
 return false;
}
bool code_supports_block_comment(EtchStr language) noexcept {
 return !(ascii_ieq(language, "diff") || ascii_ieq(language, "patch") || ascii_ieq(language, "sh") ||
          ascii_ieq(language, "bash") || ascii_ieq(language, "zsh") || ascii_ieq(language, "shell") ||
          ascii_ieq(language, "yaml") || ascii_ieq(language, "yml") || ascii_ieq(language, "toml") ||
          ascii_ieq(language, "python") || ascii_ieq(language, "py"));
}
bool code_supports_triple_string(EtchStr language) noexcept {
 return ascii_ieq(language, "python") || ascii_ieq(language, "py") || ascii_ieq(language, "toml");
}
uint8_t advance_code_lex_state(EtchStr line, EtchStr language, uint8_t state) noexcept {
 if (ascii_ieq(language, "diff") || ascii_ieq(language, "patch")) return 0;
 const bool blk_cm = code_supports_block_comment(language);
 const bool tri_str = code_supports_triple_string(language);
 if (!blk_cm && !tri_str) return 0;
 uint32_t pos = 0;
 while (pos < line.length) {
  if (state == 1) {
   while (pos + 1u < line.length && !(line.chars[pos] == '*' && line.chars[pos + 1u] == '/')) ++pos;
   if (pos + 1u < line.length) { pos += 2u; state = 0; continue; }
   return 1;
  }
  if (state == 2 || state == 3) {
   const char q = state == 2 ? '"' : '\'';
   while (pos < line.length) {
    if (line.chars[pos] == '\\' && pos + 1u < line.length) { pos += 2u; continue; }
    if (pos + 2u < line.length && line.chars[pos] == q && line.chars[pos + 1u] == q && line.chars[pos + 2u] == q) { pos += 3u; state = 0; break; }
    ++pos;
   }
   if (state != 0) return state;
   continue;
  }
  const char c = line.chars[pos];
  if (c == '/' && pos + 1u < line.length && line.chars[pos + 1u] == '/') return 0;
  if (blk_cm && c == '/' && pos + 1u < line.length && line.chars[pos + 1u] == '*') {
   pos += 2u;
   while (pos + 1u < line.length && !(line.chars[pos] == '*' && line.chars[pos + 1u] == '/')) ++pos;
   if (pos + 1u < line.length) pos += 2u; else return 1;
   continue;
  }
  if (tri_str && (c == '"' || c == '\'') && pos + 2u < line.length && line.chars[pos + 1u] == c && line.chars[pos + 2u] == c) {
   pos += 3u;
   const uint8_t target = c == '"' ? 2u : 3u;
   while (pos < line.length) {
    if (line.chars[pos] == '\\' && pos + 1u < line.length) { pos += 2u; continue; }
    if (pos + 2u < line.length && line.chars[pos] == c && line.chars[pos + 1u] == c && line.chars[pos + 2u] == c) { pos += 3u; break; }
    ++pos;
   }
   if (pos >= line.length) {
    if (!(pos >= 6u && line.chars[pos - 1u] == c && line.chars[pos - 2u] == c && line.chars[pos - 3u] == c)) return target;
   }
   continue;
  }
  if (c == '"' || c == '\'' || c == '`') {
   ++pos;
   while (pos < line.length) { const char nx = line.chars[pos++]; if (nx == '\\' && pos < line.length) ++pos; else if (nx == c) break; }
   continue;
  }
  ++pos;
 }
 return state;
}

void code_line(InlayMeasure* m, EtchStr line, EtchStr language, uint32_t id, float font, const EtchTheme& theme,
               const InlayDocStyle& style, uint32_t row_index, uint32_t block_index, uint32_t* io_doc_cursor,
               bool wrap_lines = false, uint8_t* io_lex_state = nullptr,
               InlayCodeHighlightFn custom_hl = nullptr, void* custom_hl_user = nullptr,
               uint32_t code_line_idx = 0u) {
 const uint16_t mono_font = effective_mono_font(style);
 const float code_font = effective_code_font_size(font, style);
 const float line_height = code_font * effective_line_scale(style);
 if (!line.length) {
  auto spacer = etch_box_desc_default();
  spacer.height = etch_sizing_fixed(line_height);
  etch_box(&spacer);
  return;
 }
 const uint32_t seg_start = io_doc_cursor ? *io_doc_cursor : 0u;
 const EtchColor base_code_color = style.code_color.a != 0 ? style.code_color : theme.text_code;
 if (custom_hl) {
  InlayCodeHighlightToken toks[128];
  const uint32_t raw_n = custom_hl(language, line, code_line_idx, toks, 128u, custom_hl_user);
  const uint32_t n = raw_n <= 128u ? raw_n : 128u;
  if (n > 0u) {
   uint32_t span_cap = n * 2u + 1u;
   auto* hl_spans = static_cast<EtchTextSpan*>(
       etch_frame_arena_alloc(etch_current_context(), size_t(span_cap) * sizeof(EtchTextSpan), alignof(EtchTextSpan)));
   if (hl_spans) {
    uint32_t out_n = 0u;
    uint32_t cur = 0u;
    for (uint32_t ti = 0u; ti < n && cur < line.length; ++ti) {
     const auto& tk = toks[ti];
     if (tk.length_bytes == 0u || tk.start_byte >= line.length) continue;
     const uint32_t st = tk.start_byte < cur ? cur : tk.start_byte;
     const uint32_t end_raw = tk.start_byte + tk.length_bytes;
     const uint32_t en = (end_raw < tk.start_byte || end_raw > line.length) ? line.length : end_raw;
     if (en <= st) continue;
     if (st > cur) {
      auto gap = etch_text_span_default();
      gap.font_id = mono_font;
      gap.font_size_px = code_font;
      gap.color = base_code_color;
      gap.text = {line.chars + cur, st - cur, false};
      hl_spans[out_n++] = gap;
     }
     auto sp = etch_text_span_default();
     sp.font_id = (tk.font_id != 0u && tk.font_id != ETCH_INVALID_FONT) ? tk.font_id : mono_font;
     sp.font_size_px = code_font;
     sp.color = tk.color.a != 0u ? tk.color : base_code_color;
     sp.text = {line.chars + st, en - st, false};
     hl_spans[out_n++] = sp;
     cur = en;
    }
    if (cur < line.length) {
     auto tail = etch_text_span_default();
     tail.font_id = mono_font;
     tail.font_size_px = code_font;
     tail.color = base_code_color;
     tail.text = {line.chars + cur, line.length - cur, false};
     hl_spans[out_n++] = tail;
    }
    if (out_n > 0u) {
     auto desc = etch_rich_text_desc_default();
     desc.id = id;
     desc.selectable = true;
     desc.font_id = mono_font;
     desc.font_size_px = code_font;
     desc.line_height_px = line_height;
     desc.wrap = wrap_lines;
     if (style.selection_color.a != 0) desc.selection_color = style.selection_color;
     etch_text_spans(hl_spans, out_n, &desc);
     if (io_doc_cursor) {
      apply_segment_selection(m, id, seg_start, line.length);
      record_vis_seg(m, {id, row_index, block_index, seg_start, line.length, mono_font, 0, code_font, line_height, wrap_lines});
      *io_doc_cursor += line.length;
     }
     return;
    }
   }
  }
 }
 if (ascii_ieq(language, "diff") || ascii_ieq(language, "patch")) {
  auto span = etch_text_span_default();
  span.font_id = mono_font;
  span.font_size_px = code_font;
  span.text = line;
  span.color = base_code_color;
  EtchColor row_bg = {0, 0, 0, 0};
  EtchColor row_accent = {0, 0, 0, 0};
  const bool is_hunk = (line.length >= 2u && line.chars[0] == '@' && line.chars[1] == '@');
  const bool is_hdr = (line.length >= 3u && ((line.chars[0] == '+' && line.chars[1] == '+' && line.chars[2] == '+') ||
                                             (line.chars[0] == '-' && line.chars[1] == '-' && line.chars[2] == '-')));
  const bool is_add = (!is_hdr && line.chars[0] == '+');
  const bool is_del = (!is_hdr && line.chars[0] == '-');
  if (is_hunk) {
   span.color = theme.accent;
   row_bg = {theme.accent.r, theme.accent.g, theme.accent.b, 20};
  } else if (is_hdr) {
   span.color = theme.syntax_keyword;
  } else if (is_add) {
   span.color = theme.syntax_string;
   row_bg = {theme.syntax_string.r, theme.syntax_string.g, theme.syntax_string.b, 32};
   row_accent = theme.syntax_string;
  } else if (is_del) {
   span.color = theme.danger;
   row_bg = {theme.danger.r, theme.danger.g, theme.danger.b, 32};
   row_accent = theme.danger;
  }
  auto row_box = etch_box_desc_default();
  row_box.width = etch_sizing_grow(0, 0);
  row_box.padding = {6.0f, 4.0f, 0.5f, 0.5f};
  row_box.background = row_bg;
  if (row_accent.a != 0) {
   row_box.border_color = row_accent;
   row_box.border_sides = {2.0f, 0.0f, 0.0f, 0.0f};
  }
  row_box.radius = etch_corners_all(3.0f);
  row_box.continuous_corners = true;
  etch_begin_box(&row_box);
  auto desc = etch_rich_text_desc_default();
  desc.id = id;
  desc.selectable = true;
  desc.font_id = mono_font;
  desc.font_size_px = code_font;
  desc.line_height_px = line_height;
  desc.wrap = wrap_lines;
  if (style.selection_color.a != 0) desc.selection_color = style.selection_color;
  etch_text_spans(&span, 1, &desc);
  etch_end_box();
  if (io_doc_cursor) {
   apply_segment_selection(m, id, seg_start, line.length);
   record_vis_seg(m, {id, row_index, block_index, seg_start, line.length, mono_font, 0, code_font, line_height, wrap_lines});
   *io_doc_cursor += line.length;
  }
  return;
 }
 const bool c_like = ascii_ieq(language, "c") || ascii_ieq(language, "cpp") || ascii_ieq(language, "c++") ||
                     ascii_ieq(language, "cxx") || ascii_ieq(language, "cc") || ascii_ieq(language, "h") ||
                     ascii_ieq(language, "hpp") || ascii_ieq(language, "hlsl") || ascii_ieq(language, "glsl");
 const bool shell_like = ascii_ieq(language, "sh") || ascii_ieq(language, "bash") || ascii_ieq(language, "zsh") ||
                         ascii_ieq(language, "shell") || ascii_ieq(language, "ps1") || ascii_ieq(language, "powershell");
 const bool json_like = ascii_ieq(language, "json") || ascii_ieq(language, "jsonc");
 const bool yaml_like = ascii_ieq(language, "yaml") || ascii_ieq(language, "yml") || ascii_ieq(language, "toml");
 const bool sql_like = ascii_ieq(language, "sql");
 const bool blk_cm = code_supports_block_comment(language);
 const bool tri_str = code_supports_triple_string(language);
 const uint8_t entry_state = io_lex_state ? *io_lex_state : 0u;
 uint8_t end_state = entry_state;
 const EtchColor type_col = theme.accent_secondary.a != 0 ? theme.accent_secondary : theme.accent;
 EtchTextSpan* spans = nullptr;
 uint32_t count = 0, pos = 0;
 for (uint32_t pass = 0; pass < 2u; ++pass) {
  count = 0;
  pos = 0;
  uint8_t state = entry_state;
  while (pos < line.length) {
   uint32_t start = pos;
   auto span = etch_text_span_default();
   span.font_id = mono_font;
   span.font_size_px = code_font;
   span.color = base_code_color;
   if (state == 1) {
    while (pos + 1u < line.length && !(line.chars[pos] == '*' && line.chars[pos + 1u] == '/')) ++pos;
    if (pos + 1u < line.length) { pos += 2u; state = 0; } else pos = line.length;
    span.color = theme.syntax_comment;
    span.text = {line.chars + start, pos - start, false};
    if (spans) spans[count] = span;
    ++count;
    continue;
   }
   if (state == 2 || state == 3) {
    const char q = state == 2 ? '"' : '\'';
    while (pos < line.length) {
     if (line.chars[pos] == '\\' && pos + 1u < line.length) { pos += 2u; continue; }
     if (pos + 2u < line.length && line.chars[pos] == q && line.chars[pos + 1u] == q && line.chars[pos + 2u] == q) { pos += 3u; state = 0; break; }
     ++pos;
    }
    span.color = theme.syntax_string;
    span.text = {line.chars + start, pos - start, false};
    if (spans) spans[count] = span;
    ++count;
    continue;
   }
   const char c = line.chars[pos];
   if (uint8_t(c) >= 0x80u) { size_t p = pos; (void)inlay_utf8_next(line.chars, line.length, &p); pos = uint32_t(p); }
   else if ((c == '/' && pos + 1u < line.length && line.chars[pos + 1u] == '/') ||
            (c == '-' && pos + 1u < line.length && line.chars[pos + 1u] == '-' && (pos + 2u == line.length || line.chars[pos + 2u] == ' ' || line.chars[pos + 2u] == '-'))) {
    pos = line.length;
    span.color = theme.syntax_comment;
   } else if (blk_cm && c == '/' && pos + 1u < line.length && line.chars[pos + 1u] == '*') {
    pos += 2u;
    while (pos + 1u < line.length && !(line.chars[pos] == '*' && line.chars[pos + 1u] == '/')) ++pos;
    if (pos + 1u < line.length) pos += 2u; else { pos = line.length; state = 1; }
    span.color = theme.syntax_comment;
   } else if (c == '#') {
    if (c_like) { ++pos; while (pos < line.length && is_code_ident_char(line.chars[pos])) ++pos; span.color = theme.syntax_keyword; }
    else if (pos + 1u < line.length && line.chars[pos + 1u] == '[') { ++pos; span.color = theme.accent; }
    else { pos = line.length; span.color = theme.syntax_comment; }
   } else if (c == '@' && pos + 1u < line.length && is_code_ident_start(line.chars[pos + 1u])) {
    ++pos;
    while (pos < line.length && is_code_ident_char(line.chars[pos])) ++pos;
    span.color = theme.accent;
   } else if (shell_like && c == '$' && pos + 1u < line.length && (is_code_ident_start(line.chars[pos + 1u]) || line.chars[pos + 1u] == '{')) {
    ++pos;
    if (line.chars[pos] == '{') { ++pos; while (pos < line.length && line.chars[pos] != '}') ++pos; if (pos < line.length) ++pos; }
    else { while (pos < line.length && is_code_ident_char(line.chars[pos])) ++pos; }
    span.color = theme.syntax_number;
   } else if (shell_like && c == '-' && pos + 1u < line.length && (line.chars[pos + 1u] == '-' || is_code_ident_start(line.chars[pos + 1u])) &&
              (start == 0 || line.chars[start - 1u] == ' ')) {
    ++pos;
    while (pos < line.length && (is_code_ident_char(line.chars[pos]) || line.chars[pos] == '-')) ++pos;
    span.color = type_col;
   } else if (tri_str && (c == '"' || c == '\'') && pos + 2u < line.length && line.chars[pos + 1u] == c && line.chars[pos + 2u] == c) {
    pos += 3u;
    bool closed = false;
    while (pos < line.length) {
     if (line.chars[pos] == '\\' && pos + 1u < line.length) { pos += 2u; continue; }
     if (pos + 2u < line.length && line.chars[pos] == c && line.chars[pos + 1u] == c && line.chars[pos + 2u] == c) { pos += 3u; closed = true; break; }
     ++pos;
    }
    if (!closed) state = c == '"' ? 2u : 3u;
    span.color = theme.syntax_string;
   } else if (c == '"' || c == '\'' || c == '`') {
    ++pos;
    while (pos < line.length) { const char next = line.chars[pos++]; if (next == '\\' && pos < line.length) ++pos; else if (next == c) break; }
    uint32_t peek = pos;
    while (peek < line.length && line.chars[peek] == ' ') ++peek;
    span.color = (json_like && c == '"' && peek < line.length && line.chars[peek] == ':') ? type_col : theme.syntax_string;
   } else if (c >= '0' && c <= '9') {
    ++pos;
    if (c == '0' && pos < line.length && (line.chars[pos] == 'x' || line.chars[pos] == 'X' || line.chars[pos] == 'b' || line.chars[pos] == 'B')) {
     ++pos;
     while (pos < line.length && ((line.chars[pos] >= '0' && line.chars[pos] <= '9') || (line.chars[pos] >= 'a' && line.chars[pos] <= 'f') ||
                                  (line.chars[pos] >= 'A' && line.chars[pos] <= 'F') || line.chars[pos] == '_')) ++pos;
    } else {
     while (pos < line.length && ((line.chars[pos] >= '0' && line.chars[pos] <= '9') || line.chars[pos] == '.' || line.chars[pos] == '_')) ++pos;
    }
    while (pos < line.length && (line.chars[pos] == 'u' || line.chars[pos] == 'U' || line.chars[pos] == 'l' || line.chars[pos] == 'L' || line.chars[pos] == 'f' || line.chars[pos] == 'F')) ++pos;
    span.color = theme.syntax_number;
   } else if (is_code_ident_start(c)) {
    ++pos;
    while (pos < line.length && (is_code_ident_char(line.chars[pos]) || (yaml_like && line.chars[pos] == '-'))) ++pos;
    const uint32_t tok_len = pos - start;
    uint32_t peek = pos;
    while (peek < line.length && line.chars[peek] == ' ') ++peek;
    if (yaml_like && peek < line.length && line.chars[peek] == ':') span.color = type_col;
    else if (is_code_keyword(line.chars + start, tok_len, sql_like)) span.color = theme.syntax_keyword;
    else if (c >= 'A' && c <= 'Z' && tok_len > 1u) {
     bool has_lower = false;
     for (uint32_t k = start + 1u; k < pos; ++k) if (line.chars[k] >= 'a' && line.chars[k] <= 'z') { has_lower = true; break; }
     if (has_lower) span.color = type_col;
    }
   } else {
    ++pos;
   }
   span.text = {line.chars + start, pos - start, false};
   if (spans) spans[count] = span;
   ++count;
  }
  end_state = state;
  if (pass == 0) {
   spans = static_cast<EtchTextSpan*>(etch_frame_arena_alloc(etch_current_context(), size_t(count) * sizeof(EtchTextSpan), alignof(EtchTextSpan)));
   if (!spans) return;
  }
 }
 if (io_lex_state) *io_lex_state = end_state;
 auto desc = etch_rich_text_desc_default();
 desc.id = id;
 desc.selectable = true;
 desc.font_id = mono_font;
 desc.font_size_px = code_font;
 desc.line_height_px = line_height;
 desc.wrap = wrap_lines;
 if (style.selection_color.a != 0) desc.selection_color = style.selection_color;
 etch_text_spans(spans, count, &desc);
 if (io_doc_cursor) {
  apply_segment_selection(m, id, seg_start, line.length);
  record_vis_seg(m, {id, row_index, block_index, seg_start, line.length, mono_font, 0, code_font, line_height, wrap_lines});
  *io_doc_cursor += line.length;
 }
}

float compute_table_col_widths(const InlayMeasure* measure, EtchStr source, const InlayRow& info, uint32_t columns,
                               float width, float font, const InlayDocStyle& style, const InlayDocViewDesc& view,
                               float* out_widths) noexcept {
 if (!columns) return width;
 if (columns == 1u) { out_widths[0] = width; return width; }
 constexpr uint32_t kMaxAutoCols = 32;
 if (columns > kMaxAutoCols) {
  const float col_w = std::fmax(88.f, width / float(columns));
  for (uint32_t c = 0; c < columns; ++c) out_widths[c] = col_w;
  return col_w * float(columns);
 }
 float natural[kMaxAutoCols] = {};
 const uint16_t sans_fid = effective_sans_font(style);
 const uint16_t bold_fid = effective_bold_font(style);
 const float min_col = std::fmin(52.f, width / float(columns));
 const float max_col_fit = std::fmax(min_col, width * 0.62f);
 for (uint32_t c = 0; c < columns; ++c) natural[c] = min_col;
 const uint16_t qd = measure->doc->blocks[info.block].quote_depth;
 uint32_t scanned = 0;
 for (uint32_t r = info.block_first_row; r < measure->count && measure->rows[r].block == info.block && scanned < 32u; ++r) {
  const auto& row = measure->rows[r];
  if (row.separator) continue;
  ++scanned;
  EtchStr rstr = table_line(source, row, qd);
  uint32_t cstart = 0;
  table_row_range(&rstr, &cstart);
  const float cf = row.first ? std::fmax(11.f, font * 0.88f) : font;
  const uint16_t fid = row.first ? bold_fid : sans_fid;
  for (uint32_t c = 0; c < columns && cstart < rstr.length; ++c) {
   const uint32_t cstop = table_cell_end(rstr, cstart);
   char buf[256];
   uint32_t blen = 0;
   auto append_plain = [&](uint32_t s0, uint32_t s1) noexcept {
    for (uint32_t m = s0; m < s1 && blen < 254u; ++m) {
     const char mc = rstr.chars[m];
     if (mc == '`' || mc == '*' || mc == '~' || mc == '=' || mc == '$') continue;
     if (mc == '\\' && m + 1u < s1 && (rstr.chars[m + 1u] == '|' || rstr.chars[m + 1u] == '\\')) {
      buf[blen++] = rstr.chars[++m];
      continue;
     }
     buf[blen++] = mc;
    }
   };
   for (uint32_t k = cstart; k < cstop && blen < 254u; ++k) {
    const char ch = rstr.chars[k];
    if (ch == '`' || ch == '*' || ch == '~' || ch == '=' || ch == '$') continue;
    // Strip raw image/link URLs: ![alt](url), [text](url), [text][ref]
    if ((ch == '!' && k + 1u < cstop && rstr.chars[k + 1u] == '[') ||
        (ch == '[' && !(k + 1u < cstop && rstr.chars[k + 1u] == '^'))) {
     const uint32_t open_b = (ch == '!') ? (k + 1u) : k;
     uint32_t close_b = 0;
     if (scan_link_bracket(rstr.chars, open_b + 1u, cstop, &close_b)) {
      uint32_t close_u = 0;
      if (close_b + 1u < cstop && rstr.chars[close_b + 1u] == '(' &&
          scan_balanced_paren_url(rstr.chars, close_b + 2u, cstop, &close_u)) {
       append_plain(open_b + 1u, close_b);
       k = close_u;
       continue;
      }
      if (ch == '[' && close_b + 1u < cstop && rstr.chars[close_b + 1u] == '[' &&
          scan_link_bracket(rstr.chars, close_b + 2u, cstop, &close_u)) {
       append_plain(open_b + 1u, close_b);
       k = close_u;
       continue;
      }
     }
    }
    if (ch == '\\' && k + 1u < cstop && (rstr.chars[k + 1u] == '|' || rstr.chars[k + 1u] == '\\')) {
     buf[blen++] = rstr.chars[++k];
     continue;
    }
    if (ch == '\\' && k + 1u < cstop && ((rstr.chars[k + 1u] >= 'a' && rstr.chars[k + 1u] <= 'z') || (rstr.chars[k + 1u] >= 'A' && rstr.chars[k + 1u] <= 'Z'))) {
     ++k;
     while (k + 1u < cstop && ((rstr.chars[k + 1u] >= 'a' && rstr.chars[k + 1u] <= 'z') || (rstr.chars[k + 1u] >= 'A' && rstr.chars[k + 1u] <= 'Z'))) ++k;
     buf[blen++] = ' ';
     continue;
    }
    if (ch == '{' || ch == '}') continue;
    buf[blen++] = ch;
   }
   while (blen > 0u && buf[blen - 1u] == ' ') --blen;
   uint32_t b0 = 0;
   while (b0 < blen && buf[b0] == ' ') ++b0;
   const float tw = blen > b0 ? etch_measure_text({buf + b0, blen - b0, false}, fid, cf, 0.f).x : 0.f;
   const float cw = std::fmax(min_col, tw + 2.f * view.table_cell_padding_x + 16.f);
   natural[c] = std::fmax(natural[c], cw);
   cstart = cstop + 1u;
  }
 }
 float col_floor[kMaxAutoCols] = {};
 float min_total = 0.f;
 for (uint32_t c = 0; c < columns; ++c) {
  col_floor[c] = std::fmax(44.f, std::fmin(88.f, natural[c]));
  min_total += col_floor[c];
 }
 if (min_total > width + 0.5f) {
  // Columns exceed available width: keep readable column widths and scroll horizontally!
  float total_w = 0.f;
  for (uint32_t c = 0; c < columns; ++c) {
   out_widths[c] = std::fmax(col_floor[c], std::fmin(natural[c], 260.f));
   total_w += out_widths[c];
  }
  return total_w;
 }
 float sum = 0.f;
 for (uint32_t c = 0; c < columns; ++c) {
  natural[c] = std::fmin(max_col_fit, natural[c]);
  sum += natural[c];
 }
 if (sum <= 0.f) {
  const float eq = width / float(columns);
  for (uint32_t c = 0; c < columns; ++c) out_widths[c] = eq;
  return width;
 }
 float used = 0.f;
 for (uint32_t c = 0; c < columns; ++c) {
  const float w = (c + 1u == columns) ? std::fmax(1.f, width - used) : std::fmax(min_col, width * (natural[c] / sum));
  out_widths[c] = w;
  used += w;
 }
 return width;
}

float get_table_col_widths(InlayMeasure* measure, EtchStr source, const InlayRow& info, uint32_t columns,
                           float width, float font, const InlayDocStyle& style, const InlayDocViewDesc& view,
                           float* out_widths) noexcept {
 if (!columns) return width;
 if (columns > 32u) return compute_table_col_widths(measure, source, info, columns, width, font, style, view, out_widths);
 for (uint32_t i = 0; i < measure->table_cols_count; ++i) {
  if (measure->table_cols[i].header_row == info.block_first_row && measure->table_cols[i].columns == columns) {
   std::memcpy(out_widths, measure->table_cols[i].widths, size_t(columns) * sizeof(float));
   return measure->table_cols[i].total_width > 0.f ? measure->table_cols[i].total_width : width;
  }
 }
 const float total_w = compute_table_col_widths(measure, source, info, columns, width, font, style, view, out_widths);
 if (!inlay_grow_pod(measure->table_cols, measure->table_cols_capacity, measure->table_cols_count + 1u, 16u, 1024u * 1024u)) return total_w;
 auto& entry = measure->table_cols[measure->table_cols_count++];
 entry.header_row = info.block_first_row;
 entry.columns = columns;
 entry.total_width = total_w;
 std::memcpy(entry.widths, out_widths, size_t(columns) * sizeof(float));
 return total_w;
}

float block_lines(InlayMeasure* measure, const InlayBlock& b, EtchStr source, uint32_t id, float font,
                  InlayDocResult* result, const EtchTheme& theme, const InlayDocStyle& style, const InlayRow& info,
                  uint32_t row_index, float avail_width, bool estimate = false,
                  const EtchBoxDesc* pending_box = nullptr, PendingTaskToggle* toggle_out = nullptr, EtchColor color_override = {},
                  bool wrap_code = false, uint32_t code_start_line = 0, float code_gutter_w = 0.f, float code_row_w = 0.f) {
 const auto& view = measure->view;
 const float padding = block_padding(view, b.kind);
 const float width = avail_width > 0.f ? avail_width : std::fmax(1.f, measure->width - 2 * padding);
 float height = 0;
 InlineRowBox row_box = {pending_box, false};
 uint8_t lex_state = info.code_lex_state;
 uint32_t doc_cursor = info.doc_text_offset;

 if (b.kind == INLAY_CODE_BLOCK) {
  const EtchStr code_src = block_code_str(measure->doc, info.block);
  const auto& full_blk = measure->doc->blocks[info.block];
  const uint32_t base_off = (full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) ? 0u : full_blk.content_offset;
  uint32_t pos = info.offset >= base_off ? (info.offset - base_off) : 0u;
  const uint32_t end = pos + info.length <= code_src.length ? pos + info.length : code_src.length;
  uint32_t line_index = 0;
  const EtchStr lang = slice(source, full_blk.language_offset, full_blk.language_length);
  while (pos < end) {
   uint32_t next = pos;
   while (next < end && code_src.chars[next] != '\n') ++next;
   uint32_t ll = next - pos;
   if (ll && code_src.chars[pos + ll - 1u] == '\r') --ll;
   if (line_index > 0u) ++doc_cursor; // '\n' separator between lines in same code row
   const EtchStr line = {code_src.chars + pos, ll, false};
   const uint32_t line_id = etch_id_index(id, ++line_index);
   if (wrap_code && code_gutter_w > 0.f) {
    const uint16_t mono_f = effective_mono_font(style);
    const float code_font = effective_code_font_size(font, style);
    const float line_h = code_font * effective_line_scale(style);
    const float ln_font = std::fmax(10.f, code_font * 0.92f);
    const auto code_fm = etch_font_metrics(mono_f, code_font);
    const auto ln_fm = etch_font_metrics(mono_f, ln_font);
    const float code_lead = std::fmax(0.f, 0.5f * (line_h - (code_fm.ascent + code_fm.descent)));
    const float ln_pad_top = std::fmax(0.f, code_lead + code_fm.ascent - ln_fm.ascent);
    auto wrow = etch_box_desc_default();
    wrow.axis = ETCH_AXIS_ROW;
    wrow.width = etch_sizing_fixed(std::fmax(1.f, code_row_w));
    wrow.height = etch_sizing_fit(0, 0);
    wrow.gap = 10;
    wrow.align_y = ETCH_ALIGN_Y_TOP;
    etch_begin_box(&wrow);
    auto gbox = etch_box_desc_default();
    gbox.width = etch_sizing_fixed(code_gutter_w);
    gbox.height = etch_sizing_fit(0, 0);
    gbox.padding = {0, 8, ln_pad_top, 0};
    gbox.align_x = ETCH_ALIGN_X_RIGHT;
    gbox.border_color = style.code_border.a != 0 ? style.code_border : theme.border_subtle;
    gbox.border_sides = {0, 1, 0, 0};
    etch_begin_box(&gbox);
    char nb[16];
    const int n = std::snprintf(nb, sizeof(nb), "%u", code_start_line + line_index - 1u);
    if (n > 0) {
     char* arena_s = static_cast<char*>(etch_frame_arena_alloc(measure->doc->context, size_t(n), 1));
     if (arena_s) {
      std::memcpy(arena_s, nb, size_t(n));
      auto lnd = etch_text_desc_default();
      lnd.font_id = mono_f;
      lnd.font_size_px = ln_font;
      lnd.color = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
      lnd.wrap = false;
      etch_text({arena_s, uint32_t(n), false}, &lnd);
     }
    }
    etch_end_box();
    auto cbox = etch_box_desc_default();
    cbox.width = etch_sizing_grow(0, 0);
    cbox.height = etch_sizing_fit(0, 0);
    cbox.shrink_width = true;
    etch_begin_box(&cbox);
    code_line(measure, line, lang, line_id, font, theme, style, row_index, info.block, &doc_cursor, true, &lex_state,
              view.code_highlight_fn, view.code_highlight_user_data,
              (code_start_line > 0u ? code_start_line - 1u : 0u) + (line_index - 1u));
    etch_end_box();
    etch_end_box();
   } else {
    code_line(measure, line, lang, line_id, font, theme, style, row_index, info.block, &doc_cursor, wrap_code, &lex_state,
              view.code_highlight_fn, view.code_highlight_user_data,
              (code_start_line > 0u ? code_start_line - 1u : 0u) + (line_index - 1u));
   }
   pos = next < end ? next + 1u : end;
  }
  return 0.f;
 }

 const auto& full_blk = measure->doc->blocks[info.block];
 const bool synth_blk = (full_blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
 const EtchStr blk_buf = synth_blk ? block_code_str(measure->doc, info.block) : source;
 uint32_t pos = synth_blk ? info.offset : b.content_offset;
 uint32_t end = synth_blk ? (info.offset + info.length) : (pos + b.content_length);
 if (end > blk_buf.length) end = blk_buf.length;
 uint32_t line_index = 0;
 bool emitted_plain_line = false;
 while (pos < end) {
  uint32_t next = pos;
  while (next < end && blk_buf.chars[next] != '\n') ++next;
  uint32_t logical = pos, logical_end = next;
  if (logical_end > logical && blk_buf.chars[logical_end - 1u] == '\r') --logical_end;
  uint32_t content_start = synth_blk ? 0u : full_blk.offset;
  if (!synth_blk && full_blk.quote_depth > 0u) {
   content_start += strip_quote_prefix(source.chars + content_start, source.length - content_start, full_blk.quote_depth);
  }
  if (!synth_blk && (b.kind == INLAY_HEADING || b.kind == INLAY_FOOTNOTE)) content_start = full_blk.content_offset;
  const bool continuation = !synth_blk && pos > content_start && pos > 0u && source.chars[pos - 1u] != '\n';
  EtchStr line = slice(blk_buf, logical, logical_end - logical);
  const uint32_t line_id = etch_id_index(id, ++line_index);
  const auto render_rich = [&](EtchStr text, float avail_override = 0.f) {
   if (emitted_plain_line) ++doc_cursor;
   emitted_plain_line = true;
   if (synth_blk) {
    begin_inline_row(row_box);
    auto td = etch_text_desc_default();
    td.id = line_id;
    td.font_id = b.kind == INLAY_HEADING ? (style.bold_font_id != ETCH_INVALID_FONT ? style.bold_font_id : static_cast<uint16_t>(ETCH_FONT_SEMIBOLD)) : effective_sans_font(style);
    td.font_size_px = font;
    td.line_height_px = font * effective_line_scale(style);
    if (color_override.a != 0) td.color = color_override;
    else if (style.text_color.a != 0) td.color = style.text_color;
    td.wrap = true;
    etch_text(text, &td);
    doc_cursor += text.length;
    if (estimate) height += (height > 0 ? 4.f : 0.f) + td.line_height_px;
    return;
   }
   const uint32_t offset = uint32_t(text.chars - source.chars);
   const float available = avail_override > 0.f ? avail_override : (b.kind == INLAY_LIST || b.kind == INLAY_TASK_LIST ? std::fmax(1.f, width - 8 - std::fmax(14.f, font)) : width);
   const float line_height = rich_line(measure, text, line_id, font, result, theme, style,
                                       pos > offset ? pos - offset : 0u, logical_end > offset ? logical_end - offset : 0u,
                                       available, estimate, row_box, row_index, info.block, &doc_cursor,
                                       false, b.kind == INLAY_HEADING, ETCH_ALIGN_X_LEFT, color_override);
   if (line_height > 0) height += (height > 0 ? 4.f : 0.f) + line_height;
  };

  if (b.kind == INLAY_TABLE) {
   const auto& header = measure->rows[info.block_first_row];
   const uint32_t columns = header.table_columns;
   if (full_blk.quote_depth > 0u) {
    const uint32_t qskip = strip_quote_prefix(line.chars, line.length, full_blk.quote_depth);
    line.chars += qskip;
    line.length -= qskip;
   }
   EtchStr rule = {};
   uint32_t rule_start = 0;
   if (info.block_first_row + 1u < measure->count && measure->rows[info.block_first_row + 1u].separator &&
       measure->rows[info.block_first_row + 1u].block == info.block) {
    rule = table_line(blk_buf, measure->rows[info.block_first_row + 1u], synth_blk ? 0u : full_blk.quote_depth);
    table_row_range(&rule, &rule_start);
   }
   float col_widths_stack[32] = {};
   float* col_widths = columns <= 32u ? col_widths_stack : nullptr;
   const float total_table_w = col_widths
    ? get_table_col_widths(measure, blk_buf, info, columns, width, font, style, view, col_widths)
    : std::fmax(width, float(columns) * 88.f);
   const bool table_hscroll = total_table_w > width + 0.5f;
   if (table_hscroll) {
    const uint32_t tscroll_id = etch_id_index(id, 2);
    if (info.block < measure->open_capacity && measure->code_scroll_x) {
     const float target_x = measure->code_scroll_x[info.block];
     const float cur_x = etch_scroll_offset(tscroll_id).x;
     if (std::fabs(cur_x - target_x) > 0.5f) {
      etch_set_scroll_offset(tscroll_id, {target_x, 0.f}, true);
     }
     measure->rows[row_index].last_scroll_x = target_x;
    }
    auto tscroll = etch_box_desc_default();
    tscroll.id = tscroll_id;
    tscroll.width = etch_sizing_fixed(width);
    tscroll.height = etch_sizing_fit(0, 4096);
    tscroll.scroll_x = true;
    tscroll.show_scrollbar = info.last_in_block &&
     (etch_hovered(tscroll_id) || etch_active(etch_id_index(tscroll_id, 0x53435258u)) ||
      std::fabs(etch_scroll_delta().x) > 0.01f);
    tscroll.clip_children = true;
    if (info.last_in_block) tscroll.padding = {0, 0, 0, 10.f};
    etch_begin_box(&tscroll);
   }
   auto row = etch_box_desc_default();
   row.id = line_id;
   row.width = etch_sizing_fixed(table_hscroll ? total_table_w : width);
   row.height = etch_sizing_fit(0, 4096);
   row.align_y = ETCH_ALIGN_Y_CENTER;
   row.scroll_y = true;
   row.clip_children = true;
   const EtchColor hdr_bg = style.table_header_bg.a != 0 ? style.table_header_bg : theme.bg_elevated;
   const EtchColor tbl_bg = style.table_bg.a != 0 ? style.table_bg : theme.bg_table;
   const EtchColor zebra_bg = style.table_zebra_bg.a != 0 ? style.table_zebra_bg : etch_color_blend_over(tbl_bg, theme.zebra_row);
   row.background = info.first ? hdr_bg : (info.zebra ? zebra_bg : tbl_bg);
   row.border_color = style.table_border.a != 0 ? style.table_border : theme.border_subtle;
   const float tbw = style.table_border_width > 0.f ? style.table_border_width : 1.f;
   const bool has_vlist_sep = (view.height_px > 0.f) && info.first && !info.last_in_block;
   row.border_sides = {tbw, tbw, info.first ? tbw : 0.f, has_vlist_sep ? 0.f : tbw};
   const float radius = view.table_radius_px;
   const float top = info.first ? radius : 0.f, bottom = info.last_in_block ? radius : 0.f;
   row.radius = {top, top, bottom, bottom};
   row.continuous_corners = true;
   etch_begin_box(&row);
   uint32_t start = 0;
   table_row_range(&line, &start);
   const float eq_width = (table_hscroll ? total_table_w : width) / float(columns);
   float tallest = 0;
   for (uint32_t column = 0; column < columns; ++column) {
    const float cell_width = col_widths ? col_widths[column] : eq_width;
    const float pad_x = std::fmin(view.table_cell_padding_x, cell_width * .5f);
    const auto align = table_alignment(rule, &rule_start);
    auto cell = etch_box_desc_default();
    cell.width = etch_sizing_fixed(cell_width);
    cell.axis = ETCH_AXIS_COL;
    cell.align_x = align;
    cell.height = etch_sizing_fit(0, 0);
    cell.shrink_width = true;
    cell.padding = etch_padding_xy(pad_x, view.table_cell_padding_y);
    etch_begin_box(&cell);
    if (start < line.length) {
     if (column > 0u) ++doc_cursor; // '\t' separator between cells
     const uint32_t stop = table_cell_end(line, start);
     const float cell_font = info.first ? std::fmax(11.f, font * 0.88f) : font;
     EtchColor cell_col = color_override;
     if (info.first) {
      if (style.table_header_color.a != 0) cell_col = style.table_header_color;
      else if (style.heading_color.a != 0) cell_col = style.heading_color;
      else if (style.text_color.a != 0) cell_col = style.text_color;
     }
     float cell_height = 0.f;
     if (synth_blk) {
      const EtchStr raw = trimmed_table_cell(line, start, stop);
      const EtchStr ctxt = table_text(raw, etch_current_context(), true);
      auto td = etch_text_desc_default();
      td.id = etch_id_index(line_id, column + 1u);
      td.font_id = info.first ? effective_bold_font(style) : effective_sans_font(style);
      td.font_size_px = cell_font;
      td.line_height_px = cell_font * effective_line_scale(style);
      td.align_x = align;
      if (cell_col.a != 0) td.color = cell_col;
      else if (style.text_color.a != 0) td.color = style.text_color;
      td.wrap = true;
      td.selectable = true;
      if (style.selection_color.a != 0) td.selection_color = style.selection_color;
      etch_text(ctxt, &td);
      apply_segment_selection(measure, td.id, doc_cursor, ctxt.length);
      record_vis_seg(measure, {td.id, row_index, info.block, doc_cursor, ctxt.length,
                               td.font_id, 0, cell_font, td.line_height_px, true});
      doc_cursor += ctxt.length;
      cell_height = td.line_height_px;
     } else {
      cell_height = rich_line(measure, {line.chars + start, stop - start, false}, etch_id_index(line_id, column + 1u),
                              cell_font, result, theme, style, 0, stop - start, std::fmax(1.f, cell_width - 2 * pad_x),
                              estimate, row_box, row_index, info.block, &doc_cursor, true, info.first, align, cell_col);
     }
     tallest = std::fmax(tallest, cell_height);
     start = stop + 1u;
    }
    etch_end_box();
   }
   etch_end_box();
   if (table_hscroll) etch_end_box();
   if (estimate) return std::fmin(4096.f, tallest + 2 * view.table_cell_padding_y) +
    (float(info.first) + float(info.last_in_block)) * padding + (table_hscroll && info.last_in_block ? 10.f : 0.f);
  } else {
   bool is_alert_tag = false;
   if (!continuation && !synth_blk && full_blk.quote_depth > 0u) {
    const uint32_t qskip = strip_quote_prefix(line.chars, line.length, full_blk.quote_depth);
    line.chars += qskip;
    line.length -= qskip;
   }
   if (b.kind == INLAY_ALERT && !continuation && line.length >= 3u && line.chars[0] == '[' && line.chars[1] == '!') {
    line.chars += 2;
    line.length -= 2;
    if (line.length && line.chars[line.length - 1u] == ']') --line.length;
    is_alert_tag = true;
   }
   if (is_alert_tag) {
    begin_inline_row(row_box);
    const EtchColor acol = alert_accent_color(source, full_blk, style, theme);
    auto hdr_wrap = etch_box_desc_default();
    hdr_wrap.axis = ETCH_AXIS_ROW;
    hdr_wrap.align_y = ETCH_ALIGN_Y_CENTER;
    hdr_wrap.gap = 6.f;
    hdr_wrap.padding = {0.f, 0.f, 0.f, 2.f};
    etch_begin_box(&hdr_wrap);
    auto dot = etch_box_desc_default();
    dot.width = etch_sizing_fixed(5.f);
    dot.height = etch_sizing_fixed(5.f);
    dot.background = acol;
    dot.radius = etch_corners_all(2.5f);
    etch_box(&dot);
    auto ad = etch_text_desc_default();
    ad.font_id = effective_bold_font(style);
    ad.font_size_px = std::fmax(10.5f, font * 0.80f);
    ad.line_height_px = ad.font_size_px * 1.3f;
    ad.letter_spacing = 0.6f;
    ad.color = acol;
    ad.wrap = false;
    etch_text(line, &ad);
    etch_end_box();
    if (estimate) height += (height > 0 ? 4.f : 0.f) + ad.line_height_px + 2.f;
   } else if ((b.kind == INLAY_LIST || b.kind == INLAY_TASK_LIST) && !continuation) {
    begin_inline_row(row_box);
    const auto* meta = list_item_meta(measure->doc, info);
    const bool item_start = synth_blk || list_item_source_start(info, meta, pos);
    EtchStr unindented = line;
    const uint32_t indent_spaces = strip_list_indent(&unindented);
    const uint32_t nest_level = meta ? (meta->list_depth > 0u ? uint32_t(meta->list_depth - 1u) : 0u)
                                     : (indent_spaces / 2u > 6u ? 6u : indent_spaces / 2u);
    const float nest_pad = float(nest_level) * std::fmax(16.f, font * 1.1f);
    auto row = etch_box_desc_default();
    row.width = etch_sizing_fixed(width);
    row.gap = 8;
    row.align_y = ETCH_ALIGN_Y_TOP;
    row.shrink_width = true;
    if (nest_pad > 0.f) row.padding = {nest_pad, 0, 0, 0};
    etch_begin_box(&row);

    bool ordered = meta && meta->ordered, task = false;
    EtchStr marker = {};
    uint32_t trim = 0;
    if (item_start) strip_list_marker(&line, meta, &ordered, &task, &marker, &trim);
    else line = unindented;
    const float marker_w = ordered ? std::fmax(20.f, font * 1.4f) : std::fmax(14.f, font);
    const uint16_t sans_f = effective_sans_font(style);
    const float body_line_h = font * effective_line_scale(style);
    const auto body_fm = etch_font_metrics(sans_f, font);
    const float top_lead = baseline_top_lead(sans_f, font, body_line_h);

    if (item_start) {
     if (task) {
      const uint32_t check_offset = (meta && meta->task_mark_offset != UINT32_MAX)
       ? meta->task_mark_offset
       : uint32_t((line.chars + (trim >= 3u ? trim - 3u : 3u)) - source.chars);
      bool checked = check_offset < source.length ? (source.chars[check_offset] != ' ') : (meta && meta->checked != 0);
      const uint32_t cb_id = etch_id_index(line_id, 0x5441u);
      push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, cb_id);
      const bool dark = inlay_is_dark_theme(theme);
      const EtchColor accent = style.link_color.a != 0 ? style.link_color : (theme.accent_primary.a != 0 ? theme.accent_primary : theme.accent);
      const float cb_sz = std::fmax(14.f, std::round(font * 0.94f));
      const float cb_pad_top = std::fmax(0.f, std::round((top_lead + body_fm.ascent * 0.58f) - cb_sz * 0.5f));
      if (etch_hovered(cb_id)) etch_set_cursor(ETCH_CURSOR_HAND);
      const bool toggled = etch_clicked(cb_id) ||
       (etch_focused(cb_id) && (etch_key_pressed(13u, false) || etch_key_pressed(32u, false)));
      if (toggled) checked = !checked;
      if (cb_pad_top > 0.25f) {
       auto cwrap = etch_box_desc_default();
       cwrap.padding = {0.f, 0.f, cb_pad_top, 0.f};
       etch_begin_box(&cwrap);
      }
      auto cbox = etch_box_desc_default();
      cbox.id = cb_id;
      cbox.width = etch_sizing_fixed(cb_sz);
      cbox.height = etch_sizing_fixed(cb_sz);
      cbox.focusable = true;
      cbox.radius = etch_corners_all(std::fmax(3.5f, cb_sz * 0.25f));
      cbox.continuous_corners = true;
      if (checked) {
       cbox.background = accent;
       cbox.border_color = accent;
       cbox.border_width = 1.f;
       if (dark) cbox.top_rim_alpha = 0.10f;
      } else {
       cbox.background = dark ? etch_rgba8(255, 255, 255, 8) : theme.bg_elevated;
       cbox.hover_background = theme.surface_hover;
       cbox.border_color = dark ? etch_rgba8(255, 255, 255, 64) : etch_rgba8(20, 20, 22, 68);
       cbox.hover_border_color = accent;
       cbox.border_width = 1.15f;
      }
      etch_begin_box(&cbox);
      EtchA11yOverrideDesc a11y_ov = {};
      a11y_ov.element_id = cb_id;
      a11y_ov.has_role = true;
      a11y_ov.role = ETCH_A11Y_CHECKBOX;
      a11y_ov.add_states = checked ? uint32_t(ETCH_A11Y_STATE_CHECKED) : 0u;
      a11y_ov.clear_states = checked ? 0u : uint32_t(ETCH_A11Y_STATE_CHECKED);
      a11y_ov.has_actions_mask = true;
      a11y_ov.actions_mask = etch_a11y_action_bit(ETCH_A11Y_ACT_FOCUS) | etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS);
      etch_set_a11y_override(&a11y_ov);
      if (checked) {
       const float ck_w = std::fmax(1.6f, cb_sz * 0.125f);
       EtchLineDesc l1 = etch_line_draw_desc_default();
       l1.from = {cb_sz * 0.23f, cb_sz * 0.52f};
       l1.to = {cb_sz * 0.43f, cb_sz * 0.72f};
       l1.color = theme.on_primary;
       l1.thickness = ck_w;
       etch_draw_line(&l1);
       EtchLineDesc l2 = etch_line_draw_desc_default();
       l2.from = {cb_sz * 0.43f, cb_sz * 0.72f};
       l2.to = {cb_sz * 0.78f, cb_sz * 0.29f};
       l2.color = theme.on_primary;
       l2.thickness = ck_w;
       etch_draw_line(&l2);
      }
      etch_end_box();
      if (cb_pad_top > 0.25f) etch_end_box();
      if (toggled && toggle_out) {
       uint32_t item_index = 0;
       const auto& bm = measure->doc->block_meta[info.block];
       if (meta && bm.list_item_count > 0u) {
        for (uint32_t k = bm.list_item_first; k < info.list_item_index && k < bm.list_item_first + bm.list_item_count; ++k) {
         if (measure->doc->list_items[k].is_task) ++item_index;
        }
       }
       *toggle_out = {check_offset, info.block, item_index, checked, true};
      }
     } else {
      auto mbox = etch_box_desc_default();
      if (ordered) {
       mbox.width = etch_sizing_fit(marker_w, 0);
       mbox.align_x = ETCH_ALIGN_X_RIGHT;
      }
      mbox.padding = {0, 0, top_lead, 0};
      etch_begin_box(&mbox);
      auto md = etch_text_desc_default();
      md.font_size_px = font;
      md.font_id = sans_f;
      md.wrap = false;
      md.color = style.muted_color.a != 0 ? style.muted_color : (style.text_color.a != 0 ? style.text_color : theme.text_muted);
      etch_text(marker, &md);
      etch_end_box();
     }
    }
    auto item_body = etch_box_desc_default();
    item_body.axis = ETCH_AXIS_COL;
    item_body.width = etch_sizing_grow(0, 0);
    item_body.height = etch_sizing_fit(0, 0);
    item_body.shrink_width = true;
    etch_begin_box(&item_body);
    line.chars += trim;
    line.length -= trim;
    render_rich(line, std::fmax(1.f, width - nest_pad - 8.f - marker_w));
    etch_end_box();
    etch_end_box();
   } else {
    render_rich(line);
   }
  }
  pos = next < end ? next + 1u : end;
 }
 if (pending_box) {
  if (row_box.pending && row_box.suppressed) return collapsed_height;
  begin_inline_row(row_box);
  etch_end_box();
 }
 return estimate ? height + 2 * padding : 0.f;
}

uint32_t row_end(const InlayMeasure* m, const InlayBlock& b, uint32_t block, uint32_t pos, uint32_t limit, bool decorate, bool is_custom_fence) noexcept {
 const auto* doc = m->doc;
 if (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
  const auto& meta = doc->block_meta[block];
  const uint32_t end = meta.pool_length;
  if (b.kind == INLAY_TABLE) {
   uint32_t stop = pos;
   while (stop < end && doc->ast_text[meta.pool_offset + stop] != '\n') ++stop;
   if (stop < end && doc->ast_text[meta.pool_offset + stop] == '\n') ++stop;
   return stop;
  }
  if (b.kind != INLAY_CODE_BLOCK || diagram_block(doc, b) || is_custom_fence) return end;
  uint32_t stop = pos;
  for (uint32_t line = 0; line < 16u && stop < end; ++line) {
   while (stop < end && doc->ast_text[meta.pool_offset + stop] != '\n') ++stop;
   if (stop < end) ++stop;
  }
  return stop;
 }
 const uint32_t end = b.content_offset + b.content_length;
 if ((b.kind == INLAY_DETAILS && !m->open[block]) || b.kind == INLAY_MATH_BLOCK || b.kind == INLAY_IMAGE || b.kind == INLAY_FOOTNOTE ||
     diagram_block(doc, b) || is_custom_fence) return end;
 uint32_t stop = pos;
 if (b.kind == INLAY_CODE_BLOCK) {
  for (uint32_t line = 0; line < 16u && stop < end; ++line) {
   while (stop < end && doc->source[stop] != '\n') ++stop;
   if (stop < end) ++stop;
  }
  return stop;
 }
 const bool synth_r = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
 const char* rbuf = synth_r ? (doc->ast_text + doc->block_meta[block].pool_offset) : doc->source;
 while (stop < end && rbuf[stop] != '\n' && (b.kind == INLAY_TABLE || stop - pos < limit)) ++stop;
 while (stop < end && (uint8_t(rbuf[stop]) & 0xc0u) == 0x80u) ++stop;
 if (!synth_r && b.kind != INLAY_TABLE && stop < end) stop = finish_inline_row(m, pos, stop, limit, decorate);
 if (stop < end && rbuf[stop] == '\n') ++stop;
 return stop;
}

uint32_t list_item_for_row(const InlayListItemMeta* items, uint32_t& first, uint32_t end, uint32_t offset,
                           bool ordered_offsets) noexcept {
 while (first < end && items[first].line_offset + items[first].line_length <= offset) ++first;
 for (uint32_t i = first; i < end; ++i) {
  const auto& item = items[i];
  if (offset >= item.line_offset && offset - item.line_offset < item.line_length) return i;
  if (ordered_offsets && offset < item.line_offset) break;
 }
 return UINT32_MAX;
}

bool prepare_view(InlayDoc* doc, InlayMeasure* measure, const InlayDocViewDesc& view, float row_width, bool reflow) {
 if (doc->block_count > measure->open_capacity) {
  constexpr uint32_t kMaxBlocks = 64u * 1024u * 1024u;
  const uint32_t old_cap = measure->open_capacity;
  uint32_t c0 = old_cap, c1 = old_cap, c2 = old_cap, c3 = old_cap, c4 = old_cap, c5 = old_cap, c6 = old_cap;
  if (!inlay_grow_pod(measure->details, c0, doc->block_count, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->open, c1, c0, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->code_wrap, c2, c0, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->code_scroll_x, c3, c0, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->diagram_full_scale, c4, c0, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->diagram_zoom, c6, c0, 64u, kMaxBlocks) ||
      !inlay_grow_pod(measure->copied_until_ms, c5, c0, 64u, kMaxBlocks)) return false;
  for (uint32_t i = old_cap; i < c5; ++i) {
   measure->open[i] = true; measure->code_wrap[i] = false; measure->code_scroll_x[i] = 0.f;
   measure->diagram_full_scale[i] = false; measure->diagram_zoom[i] = 1.f; measure->copied_until_ms[i] = 0u;
  }
  measure->open_capacity = c5;
 }
 if (measure->width == 0) {
  for (uint32_t i = 0; i < measure->open_capacity; ++i) {
   measure->open[i] = true; measure->code_wrap[i] = false; measure->code_scroll_x[i] = 0.f;
   measure->diagram_full_scale[i] = false; measure->diagram_zoom[i] = 1.f; measure->copied_until_ms[i] = 0u;
  }
  measure->doc_sel_active = false;
  measure->doc_sel_dragging = false;
  measure->doc_sel_pending_span = false;
 }
 measure->table_cols_count = 0;
 measure->doc = doc;
 const EtchStr source = doc_source_str(doc);
 for (uint32_t block = measure->width == 0 ? 0u : measure->frozen_count; block < doc->block_count; ++block) {
  if (doc->blocks[block].kind == INLAY_DETAILS) {
   auto& r = measure->details[block];
   details_range(source, doc->blocks[block], &r.summary, &r.summary_end, &r.body, &r.end);
  }
 }
 if (!cache_inline(measure, source, view.streaming_repair)) return false;
 const uint32_t limit = uint32_t(std::fmin(2048.f, std::fmax(32.f, (row_width - 48) / (view.font_size_px + 12) * 24)));
 const bool decorate = view.inline_decorator_fn != nullptr;
 const bool has_custom_fence_cb = view.custom_fence_estimate_fn && view.custom_fence_render_fn;
 const bool reuse_prefix = !reflow && !has_custom_fence_cb && measure->frozen_rows &&
  doc->source_size > measure->projected_source_size &&
  measure->frozen_count <= doc->frozen_count;
 uint32_t open_code = UINT32_MAX;
 if (doc->block_count && !has_custom_fence_cb) {
  const uint32_t last = doc->block_count - 1u;
  const auto& b = doc->blocks[last];
  if (b.kind == INLAY_CODE_BLOCK && !b.complete && !b.depth && !b.list_depth && !b.quote_depth &&
      !(b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) && b.content_offset + b.content_length == doc->source_size &&
      b.content_offset > b.offset && doc->source[b.content_offset - 1u] == '\n' &&
      !measure->code_wrap[last] && !diagram_block(doc, b)) {
   open_code = last;
  }
 }
 const InlayCodeTail previous_code = measure->code_tail;
 const bool resume_code = !reflow && previous_code.source_end && previous_code.block == open_code &&
  doc->source_size >= previous_code.source_end && measure->frozen_count == doc->frozen_count;
 const uint32_t first_block = resume_code ? open_code : (reuse_prefix ? measure->frozen_count : 0u);
 const uint32_t first_row = resume_code ? previous_code.row : (reuse_prefix ? measure->frozen_rows : 0u);
 const InlayRow resume_row = resume_code ? measure->rows[first_row] : InlayRow{};
 float* custom_est = (doc->block_count && has_custom_fence_cb)
  ? static_cast<float*>(etch_frame_arena_alloc(doc->context, size_t(doc->block_count) * sizeof(float), alignof(float)))
  : nullptr;
 uint32_t needed = first_row;
 for (uint32_t block = first_block; block < doc->block_count; ++block) {
  const auto& b = doc->blocks[block];
  float ch = 0.f;
  if (has_custom_fence_cb) {
   const float eff_row_w = std::fmax(32.f, row_width - block_nest_indent(b, view.font_size_px));
   ch = custom_fence_estimate(view, doc, block, std::fmax(1.f, eff_row_w - 2.f * view.block_padding_px));
   if (custom_est) custom_est[block] = ch;
  }
  const bool is_custom = ch > 0.f;
  const bool synth = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
  uint32_t pos = resume_code && block == open_code ? resume_row.offset : (synth ? 0u : b.content_offset);
  const uint32_t end = synth ? doc->block_meta[block].pool_length : b.content_offset + b.content_length;
  do {
   const uint32_t stop = row_end(measure, b, block, pos, limit, decorate, is_custom);
   ++needed;
   pos = stop;
  } while (pos < end);
 }
 if (needed > measure->capacity) {
  const uint32_t old_cap = measure->capacity;
  uint32_t rcap = old_cap, hcap = old_cap;
  if (!inlay_grow_pod(measure->rows, rcap, needed, 64u, 16u * 1024u * 1024u) ||
      !inlay_grow_pod(measure->heights, hcap, rcap, 64u, 16u * 1024u * 1024u)) return false;
  std::memset(measure->heights + old_cap, 0, size_t(hcap - old_cap) * sizeof(float));
  measure->capacity = hcap;
 }
 uint32_t row = first_row;
 uint32_t frozen_rows = resume_code ? measure->frozen_rows : first_row;
 measure->code_tail = {};
 measure->code_tail.first_row = UINT32_MAX;
 for (uint32_t block = first_block; block < doc->block_count; ++block) {
  const auto& b = doc->blocks[block];
  float ch = 0.f;
  if (has_custom_fence_cb) {
   ch = custom_est ? custom_est[block]
    : custom_fence_estimate(view, doc, block, std::fmax(1.f, std::fmax(32.f, row_width - block_nest_indent(b, view.font_size_px)) - 2.f * view.block_padding_px));
  }
  const bool is_custom = ch > 0.f;
  const bool synth = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
  const bool resume_block = resume_code && block == open_code;
  uint32_t pos = resume_block ? resume_row.offset : (synth ? 0u : b.content_offset);
  const uint32_t end = synth ? doc->block_meta[block].pool_length : b.content_offset + b.content_length;
  const uint32_t header = resume_block ? resume_row.block_first_row : row;
  uint32_t last = row;
  bool zebra = false, need_separator = b.kind == INLAY_TABLE;
  uint32_t list_first = 0u, list_end = 0u;
  bool source_ordered = true;
  if (b.kind == INLAY_LIST || b.kind == INLAY_TASK_LIST) {
   const auto& meta = doc->block_meta[block];
   list_first = meta.list_item_first;
   list_end = std::min(list_first + meta.list_item_count, doc->list_item_count);
   for (uint32_t i = list_first; i + 1u < list_end; ++i) {
    if (doc->list_items[i].line_offset > doc->list_items[i + 1u].line_offset) {
     source_ordered = false;
     break;
    }
   }
  }
  const bool is_code = b.kind == INLAY_CODE_BLOCK && !diagram_block(doc, b) && !is_custom;
  const EtchStr lang = is_code ? slice(source, b.language_offset, b.language_length) : EtchStr{};
  const EtchStr code_src = is_code ? block_code_str(doc, block) : EtchStr{};
  const uint32_t code_base = synth ? 0u : b.content_offset;
  uint32_t code_line_num = resume_block ? resume_row.code_start_line : 1u;
  uint32_t max_line_off = resume_block ? previous_code.longest_offset : 0u;
  uint32_t max_line_len = resume_block ? previous_code.longest_length : 0u;
  uint8_t lex_st = resume_block ? resume_row.code_lex_state : 0u;
  do {
   const uint32_t stop = row_end(measure, b, block, pos, limit, decorate, is_custom);
   const bool first = pos == (synth ? 0u : b.content_offset);
   bool separator = false;
   const EtchStr tbl_src = (b.kind == INLAY_TABLE && synth) ? block_code_str(doc, block) : source;
   if (need_separator && !first) {
    const uint32_t qskip = (!synth && b.quote_depth) ? strip_quote_prefix(tbl_src.chars + pos, stop - pos, b.quote_depth) : 0u;
    separator = inlay_table_rule(tbl_src.chars + pos + qskip, (stop - pos) - qskip);
   }
   const uint32_t li_idx = list_item_for_row(doc->list_items, list_first, list_end, pos, source_ordered);
   InlayRow next = {block, pos, stop - pos, header, 0, code_line_num, 0, 0, li_idx, 0.f, 0.f, 0.f, lex_st, 24u, first, zebra, separator, false, is_custom, b.kind};
   if (is_custom) next.estimate = ch + 2.f * view.block_padding_px;
   if (is_code) {
    if (block == open_code && stop == end) {
     // Keep the last row mutable. Appending can extend its final line and change its lexer state.
     measure->code_tail = {.source_end = doc->source_size, .block = block, .row = row, .first_row = header,
                           .longest_offset = max_line_off, .longest_length = max_line_len,
                           .plain_len = 0u, .plain_block = 0u, .height = 0.0};
    }
    uint32_t lp = pos >= code_base ? (pos - code_base) : 0u;
    const uint32_t le = stop >= code_base ? (stop - code_base) : 0u;
    while (lp < le && lp < code_src.length) {
     uint32_t ln = lp;
     while (ln < le && ln < code_src.length && code_src.chars[ln] != '\n') ++ln;
     if (ln - lp > max_line_len) { max_line_off = lp; max_line_len = ln - lp; }
     lex_st = advance_code_lex_state({code_src.chars + lp, ln - lp, false}, lang, lex_st);
     ++code_line_num;
     lp = ln < le ? ln + 1u : le;
    }
   }
   if (first && b.kind == INLAY_TABLE) {
    const uint32_t columns = table_columns(table_line(tbl_src, next, synth ? 0u : b.quote_depth));
    next.table_columns = columns ? columns : 1u;
   }
   if (!first) need_separator = false;
   if (!separator) { last = row; if (!first) zebra = !zebra; }
   const bool same = !reflow && block < measure->frozen_count && row < measure->count &&
    measure->rows[row].block == block && measure->rows[row].offset == pos &&
    measure->rows[row].length == stop - pos && measure->rows[row].kind == b.kind &&
    measure->rows[row].is_custom_fence == is_custom;
   if (same) { next.estimate = measure->rows[row].estimate; next.last_scroll_x = measure->rows[row].last_scroll_x; }
   else measure->heights[row] = 0;
   measure->rows[row++] = next;
   pos = stop;
  } while (pos < end);
  if (is_code) {
   const uint32_t total_lines = code_line_num > 1u ? code_line_num - 1u : 1u;
   float min_w = 0.f;
   if (row - header > 1u && max_line_len > 0u) {
    const InlayDocStyle rstyle = resolved_style(view);
    min_w = std::ceil(etch_measure_text({code_src.chars + max_line_off, max_line_len, false},
                                        effective_mono_font(rstyle),
                                        effective_code_font_size(view.font_size_px, rstyle), 0.f).x);
   }
   measure->rows[header].code_gutter_px = total_lines >= 1000u ? 40u : (total_lines >= 100u ? 32u : 24u);
   measure->rows[header].code_min_width = min_w;
  }
  measure->rows[last].last_in_block = true;
  if (block < doc->frozen_count) frozen_rows = row;
 }
 measure->count = row;
 measure->frozen_count = doc->frozen_count;
 measure->frozen_rows = frozen_rows;
 measure->id = view.id;
 measure->width = row_width;
 measure->font = view.font_size_px;
 measure->revision = doc->revision;
 measure->parsed_tail = doc->tail_start;
 measure->style = resolved_style(view);
 measure->view = view;
 measure->view.style = &measure->style;
 const uint32_t plain_len = resume_code ? previous_code.plain_len : (first_row ? measure->frozen_plain_len : 0u);
 const uint32_t plain_block = resume_code ? previous_code.plain_block : (first_row ? measure->frozen_plain_block : UINT32_MAX);
 build_plain_text_index(measure, first_row, plain_len, plain_block);
 if (plain_len < measure->find.prefix_bytes) {
  measure->find.prefix = {};
  measure->find.prefix_bytes = 0u;
 }
 measure->find.dirty = true;
 if (measure->doc_sel_anchor > measure->plain_len) measure->doc_sel_anchor = measure->plain_len;
 if (measure->doc_sel_focus > measure->plain_len) measure->doc_sel_focus = measure->plain_len;
 measure->total_height = resume_code ? previous_code.height : (first_row ? measure->frozen_height : 0.0);
 if (!resume_code) measure->frozen_height = measure->total_height;
 for (uint32_t i = first_row; i < measure->count; ++i) {
  if (measure->code_tail.source_end && i == measure->code_tail.row) measure->code_tail.height = measure->total_height;
  if (measure->rows[i].estimate == 0) measure->rows[i].estimate = initial_row_height(*measure, measure->rows[i]);
  measure->total_height += block_height(i, measure);
  if (view.height_px == 0 && i && measure->rows[i].first) measure->total_height += view.block_gap_px;
  if (i + 1u == measure->frozen_rows) measure->frozen_height = measure->total_height;
 }
 measure->projected_source_size = doc->source_size;
 return true;
}

bool valid_dimensions(uint32_t id, float width, float font) noexcept {
 return id && std::isfinite(width) && width >= 32 && std::isfinite(font) && font >= 6 && font <= 128;
}
bool valid_spacing(float value) noexcept { return std::isfinite(value) && value >= 0; }
bool valid_style(const InlayDocStyle* s) noexcept {
 if (!s) return true;
 if (!std::isfinite(s->line_height_scale) || s->line_height_scale < 0.f || s->line_height_scale > 10.f) return false;
 if (!std::isfinite(s->code_font_scale) || s->code_font_scale < 0.f || s->code_font_scale > 4.f) return false;
 if (!std::isfinite(s->inline_code_padding_x) || s->inline_code_padding_x < 0.f || s->inline_code_padding_x > 64.f) return false;
 if (!std::isfinite(s->inline_code_padding_y) || s->inline_code_padding_y < -1.f || s->inline_code_padding_y > 32.f) return false;
 if (!std::isfinite(s->inline_code_radius_px) || s->inline_code_radius_px < 0.f || s->inline_code_radius_px > 64.f) return false;
 if (!std::isfinite(s->alert_bg_alpha) || s->alert_bg_alpha < -1.f || s->alert_bg_alpha > 1.f) return false;
 for (float hs : s->heading_scale) if (!std::isfinite(hs) || hs < 0.f || hs > 10.f) return false;
 return true;
}
bool style_reflow_changed(const InlayDocStyle& a, const InlayDocStyle& b) noexcept {
 if (a.font_id != b.font_id || a.bold_font_id != b.bold_font_id || a.mono_font_id != b.mono_font_id ||
     a.line_height_scale != b.line_height_scale || a.code_font_scale != b.code_font_scale ||
     a.inline_code_padding_x != b.inline_code_padding_x || a.inline_code_padding_y != b.inline_code_padding_y) return true;
 for (int i = 0; i < 6; ++i) if (a.heading_scale[i] != b.heading_scale[i]) return true;
 return false;
}

InlayMeasure* find_view(const InlayDoc* doc, uint32_t view_id) noexcept {
 if (!doc || !view_id) return nullptr;
 for (uint32_t i = 0; i < doc->view_count; ++i) if (doc->views[i].id == view_id) return &doc->views[i];
 return nullptr;
}

InlayMeasure* find_or_add_view(InlayDoc* doc, uint32_t view_id) noexcept {
 if (auto* existing = find_view(doc, view_id)) return existing;
 const uint32_t old_cap = doc->view_capacity;
 if (!inlay_grow_pod(doc->views, doc->view_capacity, doc->view_count + 1u, 4u, 4096u)) return nullptr;
 if (doc->view_capacity > old_cap) {
  std::memset(doc->views + old_cap, 0, size_t(doc->view_capacity - old_cap) * sizeof(InlayMeasure));
 }
 auto* slot = &doc->views[doc->view_count++];
 *slot = {};
 return slot;
}

void update_doc_selection(InlayDoc* doc, InlayMeasure* m, const InlayDocViewDesc& view) noexcept {
 const uint32_t prev_anchor = m->doc_sel_anchor;
 const uint32_t prev_focus = m->doc_sel_focus;
 const bool prev_active = m->doc_sel_active;
 if (m->doc_sel_anchor > m->plain_len) m->doc_sel_anchor = m->plain_len;
 if (m->doc_sel_focus > m->plain_len) m->doc_sel_focus = m->plain_len;
 const uint32_t act = etch_active_id();
 const EtchVec2 ptr = etch_pointer_pos();
 const EtchRect vb = etch_element_bounds(view.id);
 const bool ptr_in_view = vb.w > 0.f && vb.h > 0.f && ptr.x >= vb.x && ptr.x <= vb.x + vb.w && ptr.y >= vb.y && ptr.y <= vb.y + vb.h;
 const bool view_hovered = etch_hovered(view.id) || ptr_in_view;

 // 1. Escape clears selection.
 if (m->doc_sel_active && etch_key_pressed(27u, false)) {
  m->doc_sel_active = false;
  m->doc_sel_dragging = false;
  m->doc_sel_pending_span = false;
  etch_request_redraw(doc->context);
 }

 // 2. Ctrl+A selects the entire unified document.
 const uint32_t foc = etch_focused_id();
 const bool can_select_all = (foc == view.id) || m->doc_sel_active || view_hovered || (foc == 0u && doc->view_count <= 1u);
 if (can_select_all && m->plain_len > 0u && etch_consume_shortcut(ETCH_MOD_PRIMARY, 'a', false)) {
  m->doc_sel_anchor = 0u;
  m->doc_sel_focus = m->plain_len;
  m->doc_sel_active = true;
  m->doc_sel_dragging = false;
  m->doc_sel_pending_span = false;
  etch_request_focus(view.id);
  etch_request_redraw(doc->context);
 }

 // 3. Mouse press & drag selection across single or arbitrary multiple blocks.
 const bool is_ctrl = id_in_list(m->vis_ctrl_ids, m->vis_ctrl_count, act);
 const bool is_span = id_in_list(m->vis_span_ids, m->vis_span_count, act);
 bool is_seg = false;
 for (uint32_t i = 0; i < m->vis_seg_count; ++i) {
  if (m->vis_segs[i].element_id == act) { is_seg = true; break; }
 }
 const bool is_doc_hit = (act == view.id) || is_seg || id_in_list(m->vis_row_ids, m->vis_row_count, act);

 if (act != 0u && act != m->doc_sel_last_active) {
  if (is_ctrl) {
   m->doc_sel_dragging = false;
   m->doc_sel_pending_span = false;
  } else if (is_span) {
   const uint32_t hit = hit_test_doc_offset(m, ptr);
   m->doc_sel_anchor = hit;
   m->doc_sel_focus = hit;
   m->doc_sel_press_pos = ptr;
   m->doc_sel_dragging = true;
   m->doc_sel_pending_span = true;
   m->doc_sel_drag_active_id = act;
  } else if (is_doc_hit && m->vis_seg_count > 0u) {
   const uint32_t hit = hit_test_doc_offset(m, ptr);
   if ((etch_key_mods() & ETCH_MOD_SHIFT) && m->doc_sel_active) {
    m->doc_sel_focus = hit;
    m->doc_sel_active = (m->doc_sel_focus != m->doc_sel_anchor);
   } else {
    m->doc_sel_anchor = hit;
    m->doc_sel_focus = hit;
    m->doc_sel_active = false;
   }
   m->doc_sel_press_pos = ptr;
   m->doc_sel_dragging = true;
   m->doc_sel_pending_span = false;
   m->doc_sel_drag_active_id = view.id;
   etch_set_active(view.id);
   etch_request_focus(view.id);
   etch_request_redraw(doc->context);
  } else if (m->doc_sel_active) {
   m->doc_sel_active = false;
   m->doc_sel_dragging = false;
   m->doc_sel_pending_span = false;
   etch_request_redraw(doc->context);
  }
 }

 if (m->doc_sel_dragging) {
  const uint32_t cur_act = etch_active_id();
  if (cur_act == 0u) {
   m->doc_sel_dragging = false;
   m->doc_sel_pending_span = false;
  } else if (cur_act == m->doc_sel_drag_active_id || cur_act == view.id) {
   const float dx = ptr.x - m->doc_sel_press_pos.x;
   const float dy = ptr.y - m->doc_sel_press_pos.y;
   if (!m->doc_sel_pending_span || dx * dx + dy * dy >= 9.f) {
    if (m->doc_sel_pending_span) {
     m->doc_sel_pending_span = false;
     m->doc_sel_drag_active_id = view.id;
     etch_set_active(view.id);
     etch_request_focus(view.id);
    }
    const uint32_t hit = hit_test_doc_offset(m, ptr);
    if (hit != m->doc_sel_focus) {
     m->doc_sel_focus = hit;
     m->doc_sel_active = (m->doc_sel_focus != m->doc_sel_anchor);
     etch_request_redraw(doc->context);
    }
   }
  } else {
   m->doc_sel_dragging = false;
   m->doc_sel_pending_span = false;
  }
 }
 m->doc_sel_last_active = etch_active_id();

 // 4. Ctrl+C copies clean plain text across all selected spans/blocks.
 if (m->doc_sel_active && m->doc_sel_anchor != m->doc_sel_focus && etch_consume_shortcut(ETCH_MOD_PRIMARY, 'c', false)) {
  const uint32_t lo = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
  const uint32_t hi = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
  if (hi > lo) {
   char* copy = static_cast<char*>(etch_frame_arena_alloc(doc->context, size_t(hi - lo) + 1u, 1));
   if (copy) {
    std::memcpy(copy, m->plain_text + lo, hi - lo);
    copy[hi - lo] = 0;
    etch_set_clipboard_text(copy);
   }
  }
 }
 if (m->doc_sel_anchor != prev_anchor || m->doc_sel_focus != prev_focus || m->doc_sel_active != prev_active) {
  m->doc_sel_sync_needed = true;
  m->find.owns_selection = false;
 }
}

// Balanced Markdown writer for inlay_doc_view_copy_markdown
using MdOut = InlayTextBuf;

void emit_inline_markdown_slice(const InlayMeasure* m, EtchStr source, uint32_t line_src_a, uint32_t line_src_b,
                                uint32_t local_lo, uint32_t local_hi, bool table, MdOut* out) noexcept {
 uint32_t low = 0, high = m->token_count;
 while (low < high) {
  const uint32_t mid = low + (high - low) / 2u;
  if (m->tokens[mid].offset + m->tokens[mid].length <= line_src_a) low = mid + 1u; else high = mid;
 }
 uint32_t pcur = 0;
 for (uint32_t i = low; i < m->token_count && m->tokens[i].offset < line_src_b; ++i) {
  const auto& t = m->tokens[i];
  const uint32_t a = t.offset > line_src_a ? t.offset : line_src_a;
  const uint32_t b = t.offset + t.length < line_src_b ? t.offset + t.length : line_src_b;
  if (b <= a) continue;
  const uint32_t plen = table ? table_text_copy(source.chars + a, b - a, nullptr) : (b - a);
  const uint32_t ov_lo = local_lo > pcur ? local_lo : pcur;
  const uint32_t ov_hi = local_hi < pcur + plen ? local_hi : (pcur + plen);
  if (ov_hi > ov_lo) {
   const uint32_t sub_a = a + (ov_lo - pcur);
   const uint32_t sub_n = ov_hi - ov_lo;
   const bool link = (t.flags & InlayInlineLink) != 0;
   const bool bold = (t.flags & InlayInlineBold) != 0;
   const bool em = (t.flags & InlayInlineEmphasis) != 0;
   const bool strike = (t.flags & InlayInlineStrike) != 0;
   const bool hl = (t.flags & InlayInlineHighlight) != 0;
   const bool code = (t.flags & InlayInlineCode) != 0;
   if (link) out->write_lit("[");
   if (bold) out->write_lit("**");
   if (em) out->write_lit("*");
   if (strike) out->write_lit("~~");
   if (hl) out->write_lit("==");
   if (code) out->write_lit("`");
   out->write(source.chars + sub_a, sub_a + sub_n <= b ? sub_n : (b - sub_a));
   if (code) out->write_lit("`");
   if (hl) out->write_lit("==");
   if (strike) out->write_lit("~~");
   if (em) out->write_lit("*");
   if (bold) out->write_lit("**");
   if (link) {
    out->write_lit("](");
    const EtchStr url = slice(source, t.url_offset, t.url_length);
    out->write(url.chars, url.length);
    out->write_lit(")");
   }
  }
  pcur += plen;
 }
}

void md_out_write_html_escaped(MdOut* out, const char* s, uint32_t n) noexcept {
 out->write_escaped(s, n);
}

void emit_inline_html_slice(const InlayMeasure* m, EtchStr source, uint32_t line_src_a, uint32_t line_src_b,
                            uint32_t local_lo, uint32_t local_hi, bool table, MdOut* out) noexcept {
 uint32_t low = 0u, high = m->token_count;
 while (low < high) {
  const uint32_t mid = low + (high - low) / 2u;
  if (m->tokens[mid].offset + m->tokens[mid].length <= line_src_a) low = mid + 1u; else high = mid;
 }
 uint32_t pcur = 0u;
 for (uint32_t i = low; i < m->token_count && m->tokens[i].offset < line_src_b; ++i) {
  const auto& t = m->tokens[i];
  const uint32_t a = t.offset > line_src_a ? t.offset : line_src_a;
  const uint32_t b = t.offset + t.length < line_src_b ? t.offset + t.length : line_src_b;
  if (b <= a) continue;
  const uint32_t plen = table ? table_text_copy(source.chars + a, b - a, nullptr) : (b - a);
  const uint32_t ov_lo = local_lo > pcur ? local_lo : pcur;
  const uint32_t ov_hi = local_hi < pcur + plen ? local_hi : (pcur + plen);
  if (ov_hi > ov_lo) {
   const bool link = (t.flags & InlayInlineLink) != 0u;
   const bool bold = (t.flags & InlayInlineBold) != 0u;
   const bool em = (t.flags & InlayInlineEmphasis) != 0u;
   const bool strike = (t.flags & InlayInlineStrike) != 0u;
   const bool hl = (t.flags & InlayInlineHighlight) != 0u;
   const bool code = (t.flags & InlayInlineCode) != 0u;
   const bool math = (t.flags & InlayInlineMath) != 0u;
   const bool fn = (t.flags & InlayInlineFootnote) != 0u;
   const bool img = (t.flags & InlayInlineImage) != 0u;
   if (img && ov_lo == pcur && ov_hi == pcur + plen) {
    out->write_lit("<img src=\"");
    const EtchStr src_u = slice(source, t.url_offset, t.url_length);
    md_out_write_html_escaped(out, src_u.chars, src_u.length);
    out->write_lit("\" alt=\"");
    md_out_write_html_escaped(out, source.chars + a, b - a);
    out->write_lit("\">");
    pcur += plen;
    continue;
   }
   if (link) {
    out->write_lit("<a href=\"");
    const EtchStr url = slice(source, t.url_offset, t.url_length);
    md_out_write_html_escaped(out, url.chars, url.length);
    out->write_lit("\">");
   }
   if (bold) out->write_lit("<strong>");
   if (em) out->write_lit("<em>");
   if (strike) out->write_lit("<del>");
   if (hl) out->write_lit("<mark>");
   if (code) out->write_lit("<code>");
   if (math) out->write_lit("<span class=\"math\">");
   if (fn) out->write_lit("<sup>");
   if (table) {
    uint32_t ti = 0u;
    const uint32_t want_lo = ov_lo - pcur;
    const uint32_t want_hi = ov_hi - pcur;
    for (uint32_t k = a; k < b; ++k) {
     if (source.chars[k] == '\\' && k + 1u < b) {
      if (source.chars[k + 1u] == '|') {
       ++k;
      } else if (source.chars[k + 1u] == '\\') {
       if (ti >= want_lo && ti < want_hi) md_out_write_html_escaped(out, source.chars + k, 1u);
       ++ti;
       ++k;
      }
     }
     if (ti >= want_lo && ti < want_hi) md_out_write_html_escaped(out, source.chars + k, 1u);
     ++ti;
    }
   } else {
    const uint32_t sub_a = a + (ov_lo - pcur);
    const uint32_t sub_n = ov_hi - ov_lo;
    md_out_write_html_escaped(out, source.chars + sub_a, sub_a + sub_n <= b ? sub_n : (b - sub_a));
   }
   if (fn) out->write_lit("</sup>");
   if (math) out->write_lit("</span>");
   if (code) out->write_lit("</code>");
   if (hl) out->write_lit("</mark>");
   if (strike) out->write_lit("</del>");
   if (em) out->write_lit("</em>");
   if (bold) out->write_lit("</strong>");
   if (link) out->write_lit("</a>");
  }
  pcur += plen;
 }
}

uint32_t list_hard_break_start(const char* source, uint32_t newline) noexcept {
 uint32_t end = newline;
 if (end > 0u && source[end - 1u] == '\r') --end;
 uint32_t start = end;
 if (end >= 2u && source[end - 1u] == ' ' && source[end - 2u] == ' ') {
  while (start > 0u && (source[start - 1u] == ' ' || source[start - 1u] == '\t')) --start;
  return start;
 }
 while (start > 0u && source[start - 1u] == '\\') --start;
 return (end - start) % 2u != 0u ? end - 1u : UINT32_MAX;
}

void emit_row_inline_html(const InlayDoc* doc, const InlayMeasure* m, EtchStr source,
                          const InlayRow& row, const InlayBlock& blk,
                          uint32_t ov_lo, uint32_t ov_hi, MdOut* out,
                          uint32_t end_limit = UINT32_MAX) noexcept {
 if (blk.kind == INLAY_DETAILS) {
  const auto& range = m->details[row.block];
  const uint32_t s = row.offset > range.body ? row.offset : range.body;
  const uint32_t e = row.offset + row.length < range.end ? row.offset + row.length : range.end;
  uint32_t pos = s;
  uint32_t row_pcur = 0u;
  bool first_line = true;
  while (pos < e) {
   uint32_t next = pos;
   while (next < e && source.chars[next] != '\n') ++next;
   if (!first_line) {
    if (row_pcur >= ov_lo && row_pcur < ov_hi) out->write_lit("\n");
    ++row_pcur;
   }
   first_line = false;
   const uint32_t need = extract_inline_range_plain(m, source, pos, next, false, nullptr);
   if (need > 0u) {
    const uint32_t l_lo = ov_lo > row_pcur ? (ov_lo - row_pcur) : 0u;
    const uint32_t l_hi = ov_hi < row_pcur + need ? (ov_hi - row_pcur) : need;
    if (l_hi > l_lo) emit_inline_html_slice(m, source, pos, next, l_lo, l_hi, false, out);
    row_pcur += need;
   }
   pos = next < e ? next + 1u : e;
  }
  return;
 }
 uint32_t pos = row.offset;
 const uint32_t end = std::min(pos + row.length, end_limit);
 uint32_t row_pcur = 0u;
 bool first_line = true;
 while (pos < end) {
  uint32_t next = pos;
  while (next < end && source.chars[next] != '\n') ++next;
  uint32_t logical = pos, logical_end = next;
  if (logical_end > logical && source.chars[logical_end - 1u] == '\r') --logical_end;
  uint32_t content_start = blk.offset;
  if (blk.quote_depth > 0u) {
   content_start += strip_quote_prefix(source.chars + content_start, source.length - content_start, blk.quote_depth);
  }
  if (blk.kind == INLAY_HEADING || blk.kind == INLAY_FOOTNOTE) content_start = blk.content_offset;
  const bool continuation = pos > content_start && pos > 0u && source.chars[pos - 1u] != '\n';
  if (!first_line) {
   if (row_pcur >= ov_lo && row_pcur < ov_hi) out->write_lit("\n");
   ++row_pcur;
  }
  first_line = false;
  EtchStr line = slice(source, logical, logical_end - logical);
  if (!continuation && blk.quote_depth > 0u) {
   const uint32_t qskip = strip_quote_prefix(line.chars, line.length, blk.quote_depth);
   line.chars += qskip;
   line.length -= qskip;
  }
  if (blk.kind == INLAY_ALERT && !continuation && line.length >= 3u && line.chars[0] == '[' && line.chars[1] == '!') {
   pos = next < end ? next + 1u : end;
   continue;
  }
  if ((blk.kind == INLAY_LIST || blk.kind == INLAY_TASK_LIST) && !continuation) {
   line = list_line_content(line, doc, row, pos);
  }
  const uint32_t off = uint32_t(line.chars - source.chars);
  const uint32_t r_start = pos > off ? pos : off;
  const uint32_t r_end = logical_end < off + line.length ? logical_end : (off + line.length);
  if (r_end > r_start) {
   const uint32_t need = extract_inline_range_plain(m, source, r_start, r_end, false, nullptr);
   if (need > 0u) {
    const uint32_t l_lo = ov_lo > row_pcur ? (ov_lo - row_pcur) : 0u;
    const uint32_t l_hi = ov_hi < row_pcur + need ? (ov_hi - row_pcur) : need;
    if (l_hi > l_lo) emit_inline_html_slice(m, source, r_start, r_end, l_lo, l_hi, false, out);
    row_pcur += need;
   }
  }
  pos = next < end ? next + 1u : end;
 }
}

uint8_t search_fold(uint8_t byte) noexcept {
 return byte >= 'A' && byte <= 'Z' ? uint8_t(byte + ('a' - 'A')) : byte;
}

struct SearchFactor {
 uint32_t cut, period;
};

// Two-Way search factors the folded query at its maximal suffix.
SearchFactor search_factor(EtchStr query, bool descending) noexcept {
 uint32_t cut = 0u, start = 0u, offset = 1u, period = 1u;
 while (offset < query.length - start) {
  const uint8_t a = search_fold(query.chars[start + offset]);
  const uint8_t b = search_fold(query.chars[cut + offset - 1u]);
  if (a == b) {
   if (offset == period) {
    start += period;
    offset = 1u;
   } else {
    ++offset;
   }
  } else if ((a < b) != descending) {
   start += offset;
   offset = 1u;
   period = start + 1u - cut;
  } else {
   cut = ++start;
   offset = period = 1u;
  }
 }
 return {cut, period};
}

struct SearchByte {
 uint64_t fold_mask, target;
};

SearchByte search_byte(uint8_t byte) noexcept {
 constexpr uint64_t broadcast = 0x0101010101010101ull;
 return {byte >= 'a' && byte <= 'z' ? broadcast * 0x20u : 0u, broadcast * byte};
}

uint64_t search_word(const char* text) noexcept {
 uint64_t word;
 std::memcpy(&word, text, sizeof(word));
 return word;
}

uint64_t search_zero_lanes(uint64_t diff) noexcept {
 // Set the high bit for each equal byte, with no carry between lanes.
 constexpr uint64_t low_bits = 0x7f7f7f7f7f7f7f7full;
 return ~(((diff & low_bits) + low_bits) | diff | low_bits);
}

uint64_t search_lanes(const char* text, SearchByte pattern) noexcept {
 return search_zero_lanes((search_word(text) | pattern.fold_mask) ^ pattern.target);
}

struct SearchScan {
 uint32_t count,next;
};

SearchScan search_range(EtchStr text, EtchStr query, uint32_t pos, uint32_t end,
                        InlayDocSelection* out, uint32_t cap) noexcept {
 const SearchFactor ascending = search_factor(query, false);
 const SearchFactor descending = search_factor(query, true);
 auto [cut, period] = ascending.cut >= descending.cut ? ascending : descending;
 uint32_t prefix = 0u;
 while (prefix < cut && search_fold(query.chars[prefix]) == search_fold(query.chars[prefix + period])) {
  ++prefix;
 }
 const uint32_t remembered_after_shift = prefix == cut ? query.length - period : 0u;
 if (prefix != cut) period = std::max(cut, query.length - cut + 1u);

 const uint8_t first = search_fold(query.chars[0]);
 uint32_t probe = query.length - 1u;
 while (probe > 0u && search_fold(query.chars[probe]) == first) --probe;
 const uint8_t second = search_fold(query.chars[probe]);
 const SearchByte first_byte = search_byte(first), second_byte = search_byte(second);
 const bool starts_codepoint = (first & 0xc0u) != 0x80u;
 const bool single_byte = query.length == 1u && starts_codepoint;
 uint32_t count = 0u, remembered = 0u;
 uint32_t block = 0u, next_block = 0u;
 uint64_t lanes = 0u;
 while (pos < end) {
  // Keep the period's known bytes until the next comparison uses them.
  if (!remembered) {
   if (pos >= next_block) {
    block = pos;
    next_block = block + 1u;
    if (std::endian::native == std::endian::little && end - block >= sizeof(uint64_t)) {
     next_block = block + sizeof(uint64_t);
     lanes = search_lanes(text.chars + block, first_byte);
     if (probe && lanes) lanes &= search_lanes(text.chars + block + probe, second_byte);
     if (single_byte && (!out || count >= cap) && next_block < end) {
      // Only count matches whose following byte starts a new code point.
      const uint64_t following = search_word(text.chars + block + 1u);
      const uint64_t continuations = search_zero_lanes((following & 0xc0c0c0c0c0c0c0c0ull) ^ 0x8080808080808080ull);
      count += uint32_t(std::popcount(lanes & ~continuations));
      pos = next_block;
      continue;
     }
    } else {
     lanes = search_fold(text.chars[block]) == first && search_fold(text.chars[block + probe]) == second ? 0x80u : 0u;
    }
   }
   lanes &= UINT64_MAX << ((pos - block) * 8u);
   if (!lanes) {
    pos = next_block;
    continue;
   }
   pos = block + uint32_t(std::countr_zero(lanes) / 8);
  }

  uint32_t i = std::max(cut, remembered);
  while (i < query.length && search_fold(query.chars[i]) == search_fold(text.chars[pos + i])) ++i;
  if (i < query.length) {
   pos += i - cut + 1u;
   remembered = 0u;
   continue;
  }
  i = cut;
  while (i > remembered && search_fold(query.chars[i - 1u]) == search_fold(text.chars[pos + i - 1u])) --i;
  const uint32_t match_end = pos + query.length;
  if (i <= remembered && (starts_codepoint || pos == 0u) &&
      (match_end == text.length || (uint8_t(text.chars[match_end]) & 0xc0u) != 0x80u)) {
   if (out && count < cap) out[count] = {pos, match_end, text.length, true};
   ++count;
   pos = match_end;
   remembered = 0u;
  } else {
   pos += period;
   remembered = remembered_after_shift;
  }
 }
 return {count, pos};
}

uint32_t search_all(EtchStr text, EtchStr query, InlayDocSelection* out, uint32_t cap) noexcept {
 return search_range(text, query, 0u, text.length - query.length + 1u, out, cap).count;
}

void advance_find(InlayFindProgress& progress, EtchStr text, EtchStr query, uint32_t end) noexcept {
 if (progress.next >= end) return;
 InlayDocSelection first = {};
 const auto result = search_range(text, query, progress.next, end, &first, progress.count ? 0u : 1u);
 if (first.active) progress.first = first.anchor;
 progress.count += result.count;
 progress.next = result.next;
}

void set_doc_selection(InlayMeasure& measure, uint32_t anchor, uint32_t focus) noexcept {
 measure.doc_sel_anchor = anchor;
 measure.doc_sel_focus = focus;
 measure.doc_sel_active = anchor != focus;
 measure.doc_sel_dragging = false;
 measure.doc_sel_pending_span = false;
 measure.doc_sel_sync_needed = true;
 measure.find.owns_selection = false;
}

bool update_doc_find(InlayMeasure& measure, InlayDocViewInteraction& interaction) noexcept {
 auto& find = measure.find;
 const EtchStr query = interaction.find_query;
 const bool query_changed = find.hash != interaction.find_hash;
 if (!query_changed && (!query.length || !find.dirty)) return false;
 find.hash = interaction.find_hash;
 find.dirty = false;

 const uint32_t stable_bytes = measure.code_tail.source_end ? measure.code_tail.plain_len : measure.frozen_plain_len;
 if (query_changed || stable_bytes < find.prefix_bytes) find.prefix = {};
 find.prefix_bytes = query.length ? stable_bytes : 0u;
 InlayFindProgress result = {};
 if (query.length && query.length <= measure.plain_len) {
  const EtchStr text = {measure.plain_text, measure.plain_len, false};
  // Keep the byte after a match in the retained prefix for its UTF-8 boundary check.
  if (stable_bytes > query.length) advance_find(find.prefix, text, query, stable_bytes - query.length);
  result = find.prefix;
  advance_find(result, text, query, text.length - query.length + 1u);
 }
 interaction.find_changed = query_changed || result.count != find.count;
 interaction.find_count = result.count;
 const bool first_changed = !find.count || result.first != find.first;
 find.count = result.count;
 find.first = result.first;

 if (!result.count) {
  if (find.owns_selection) set_doc_selection(measure, 0u, 0u);
  return false;
 }
 const bool can_replace = find.owns_selection || !measure.doc_sel_active;
 const bool needs_restore = find.owns_selection && !measure.doc_sel_active;
 if (!query_changed && !needs_restore && !(first_changed && can_replace)) return false;

 set_doc_selection(measure, result.first, result.first + query.length);
 find.owns_selection = true;
 measure.reveal_pending = true;
 measure.reveal_revision = measure.revision;
 measure.reveal_offset = result.first;
 measure.reveal_align = ETCH_ALIGN_Y_CENTER;
 return true;
}

void update_doc_interaction(InlayMeasure& measure, InlayDocViewInteraction& interaction) noexcept {
 const bool revealed = update_doc_find(measure, interaction);
 if (interaction.track_selection) {
  const auto& reported = measure.reported_selection;
  const bool active = measure.doc_sel_active && measure.doc_sel_anchor != measure.doc_sel_focus;
  if (active != reported.active ||
      (active && (measure.doc_sel_anchor != reported.anchor || measure.doc_sel_focus != reported.focus))) {
   if (active && revealed) {
    // Selection callbacks can read the newly revealed row's bounds after layout.
    etch_request_redraw(measure.doc->context);
   } else {
    measure.reported_selection = {measure.doc_sel_anchor, measure.doc_sel_focus, measure.plain_len, active};
    interaction.selection_changed = true;
    interaction.selection = measure.reported_selection;
   }
  }
 }
}

} // namespace

extern "C" {
INLAY_API float inlay_doc_measure_height(InlayDoc* doc, uint32_t view_id, float width_px, float font_size_px) {
 if (!doc || !valid_dimensions(view_id, width_px, font_size_px)) return 0;
 inlay_doc_parse_pending(doc);
 const InlayMeasure* matched = nullptr;
 for (uint32_t vi = 0; vi < doc->view_count; ++vi) {
  auto& slot = doc->views[vi];
  if (slot.id != view_id || slot.view.width_px != width_px || slot.font != font_size_px) continue;
  matched = &slot;
  if (slot.width && slot.revision == doc->revision) {
   if (!slot.view.height_px && etch_current_context() == doc->context &&
       (slot.layout_settled || !etch_frame_in_progress(doc->context))) {
    const float height = etch_element_bounds(view_id).h;
    if (height > 0) {
     slot.layout_settled = true;
     return height;
    }
   }
   return float(slot.total_height);
  }
  break;
 }
 auto view = matched ? matched->view : inlay_doc_view_desc_default();
 const auto style = matched ? matched->style : inlay_doc_style_default();
 if (!matched) view.height_px = 0;
 view.font_size_px = font_size_px;
 const float width = view.height_px > 0 && width_px > 48 ? width_px - 12 : width_px;
 const EtchStr source = doc_source_str(doc);
 double total = 0;
 for (uint32_t i = 0; i < doc->block_count; ++i) {
  const auto& b = doc->blocks[i];
  if (i && view.height_px == 0) total += view.block_gap_px;
  if (b.kind != INLAY_TABLE) {
   const float eff_w = std::fmax(32.f, width - block_nest_indent(b, view.font_size_px));
   const float custom_h = custom_fence_estimate(view, doc, i, std::fmax(1.f, eff_w - 2 * view.block_padding_px));
   if (custom_h > 0.f) {
    total += custom_h + 2 * view.block_padding_px;
    continue;
   }
   const EtchStr img_src = b.kind == INLAY_IMAGE ? slice(source, b.language_offset, b.language_length) : EtchStr{};
   const EtchStr body = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) ? block_code_str(doc, i) : slice(source, b.content_offset, b.content_length);
   total += estimate_row(view, style, width, b, body, true, true, diagram_block(doc, b), 1, img_src, i);
   continue;
  }
  const bool synth_t = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0;
  const EtchStr tsrc = synth_t ? block_code_str(doc, i) : source;
  uint32_t pos = synth_t ? 0u : b.content_offset, end = synth_t ? tsrc.length : (pos + b.content_length), columns = 1;
  bool first = true, rule = false;
  while (pos < end) {
   uint32_t stop = pos;
   while (stop < end && tsrc.chars[stop] != '\n') ++stop;
   const uint32_t next = stop < end ? stop + 1u : stop;
   EtchStr line = slice(tsrc, pos, stop - pos);
   if (!synth_t && b.quote_depth) {
    const uint32_t qskip = strip_quote_prefix(line.chars, line.length, b.quote_depth);
    line.chars += qskip;
    line.length -= qskip;
   }
   if (first) {
    columns = table_columns(line);
    if (!columns) columns = 1;
   }
   const bool separator = rule && inlay_table_rule(line.chars, line.length);
   const bool last = next == end || (first && !std::memchr(tsrc.chars + next, '\n', end - next - 1u) &&
                                     inlay_table_rule(tsrc.chars + next, end - next));
   if (separator) total += view.height_px == 0 ? 0.f : 1.f;
   else total += estimate_row(view, style, width, b, line, first, last, false, columns);
   rule = first;
   first = false;
   pos = next;
  }
 }
 return float(total);
}

INLAY_API bool inlay_doc_view_is_at_bottom(uint32_t view_id) {
 return view_id ? etch_virtual_list_is_at_bottom(view_id) : true;
}

INLAY_API void inlay_doc_view_scroll_to_bottom(uint32_t view_id, bool stop_momentum) {
 if (view_id) etch_virtual_list_scroll_to_bottom(view_id, stop_momentum);
}

INLAY_API InlayDocSelection inlay_doc_view_selection(const InlayDoc* doc, uint32_t view_id) {
 InlayDocSelection s = {};
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m) return s;
 s.anchor = m->doc_sel_anchor;
 s.focus = m->doc_sel_focus;
 s.total_bytes = m->plain_len;
 s.active = m->doc_sel_active && m->doc_sel_anchor != m->doc_sel_focus;
 return s;
}

INLAY_API bool inlay_doc_view_selection_rect(const InlayDoc* doc, uint32_t view_id, EtchRect* out_rect) {
 if (!out_rect) return false;
 *out_rect = {};
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || !m->doc_sel_active || m->doc_sel_anchor == m->doc_sel_focus) return false;
 const uint32_t lo = m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus;
 const uint32_t hi = m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus;
 bool any = false;
 float min_x = 0.f, min_y = 0.f, max_x = 0.f, max_y = 0.f;
 for (uint32_t i = 0u; i < m->vis_seg_count; ++i) {
  const auto& seg = m->vis_segs[i];
  const uint32_t s_hi = seg.doc_start + seg.doc_len;
  if (s_hi <= lo || seg.doc_start >= hi) continue;
  const EtchRect b = etch_element_bounds(seg.element_id);
  if (b.w <= 0.f || b.h <= 0.f) continue;
  if (!any) {
   min_x = b.x; min_y = b.y; max_x = b.x + b.w; max_y = b.y + b.h;
   any = true;
  } else {
   if (b.x < min_x) min_x = b.x;
   if (b.y < min_y) min_y = b.y;
   if (b.x + b.w > max_x) max_x = b.x + b.w;
   if (b.y + b.h > max_y) max_y = b.y + b.h;
  }
 }
 if (!any) return false;
 *out_rect = {min_x, min_y, max_x - min_x, max_y - min_y};
 return true;
}

INLAY_API InlayDocSelection inlay_doc_view_find_text(
 const InlayDoc* doc, uint32_t view_id, EtchStr query, uint32_t from_byte) {
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || m->revision != doc->revision || !query.chars || !query.length || from_byte > m->plain_len ||
     query.length > m->plain_len - from_byte) return {};
 const uint32_t last_start = m->plain_len - query.length;
 uint32_t pos = from_byte;
 while (pos <= last_start) {
  const auto* found = static_cast<const char*>(
   std::memchr(m->plain_text + pos, static_cast<unsigned char>(query.chars[0]), last_start - pos + 1u));
  if (!found) break;
  pos = static_cast<uint32_t>(found - m->plain_text);
  const uint32_t end = pos + query.length;
  if (utf8_clamp(m->plain_text, m->plain_len, pos) == pos &&
      utf8_clamp(m->plain_text, m->plain_len, end) == end &&
      std::memcmp(found, query.chars, query.length) == 0) {
   return {pos, end, m->plain_len, true};
  }
  ++pos;
 }
 return {0u, 0u, m->plain_len, false};
}

INLAY_API uint32_t inlay_doc_view_find_all(
 const InlayDoc* doc, uint32_t view_id, EtchStr query, InlayDocSelection* out_matches, uint32_t max_matches) {
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || m->revision != doc->revision || !query.chars || !query.length || query.length > m->plain_len) {
  return 0u;
 }
 return search_all({m->plain_text, m->plain_len, false}, query, out_matches, max_matches);
}

INLAY_API bool inlay_doc_view_reveal_text(
 InlayDoc* doc, uint32_t view_id, uint32_t byte_offset, EtchAlignY align) {
 InlayMeasure* m = find_view(doc, view_id);
 if (!m || m->revision != doc->revision || m->view.height_px <= 0.f || byte_offset >= m->plain_len ||
     (align != ETCH_ALIGN_Y_TOP && align != ETCH_ALIGN_Y_CENTER && align != ETCH_ALIGN_Y_BOTTOM)) return false;
 m->reveal_pending = true;
 m->reveal_revision = doc->revision;
 m->reveal_offset = utf8_clamp(m->plain_text, m->plain_len, byte_offset);
 m->reveal_align = align;
 etch_request_redraw(doc->context);
 return true;
}

INLAY_API void inlay_doc_view_set_selection(InlayDoc* doc, uint32_t view_id, uint32_t anchor, uint32_t focus) {
 InlayMeasure* m = find_view(doc, view_id);
 if (!m) return;
 set_doc_selection(*m, utf8_clamp(m->plain_text, m->plain_len, anchor),
                   utf8_clamp(m->plain_text, m->plain_len, focus));
 etch_request_redraw(doc->context);
}

INLAY_API void inlay_doc_view_select_all(InlayDoc* doc, uint32_t view_id) {
 InlayMeasure* m = find_view(doc, view_id);
 if (!m) return;
 set_doc_selection(*m, 0u, m->plain_len);
 etch_request_redraw(doc->context);
}

INLAY_API void inlay_doc_view_clear_selection(InlayDoc* doc, uint32_t view_id) {
 InlayMeasure* m = find_view(doc, view_id);
 if (!m) return;
 set_doc_selection(*m, 0u, 0u);
 etch_request_redraw(doc->context);
}

INLAY_API uint32_t inlay_doc_view_copy_plain_text(const InlayDoc* doc, uint32_t view_id, char* out_buf, uint32_t cap) {
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || !m->doc_sel_active || m->doc_sel_anchor == m->doc_sel_focus || !m->plain_text) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 const uint32_t lo = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 const uint32_t hi = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 const uint32_t n = hi > lo ? (hi - lo) : 0u;
 if (out_buf && cap > 0u) {
  uint32_t cp = n < cap - 1u ? n : (cap - 1u);
  if (cp < n) cp = utf8_clamp(m->plain_text + lo, n, cp);
  if (cp > 0u) std::memcpy(out_buf, m->plain_text + lo, cp);
  out_buf[cp] = 0;
 }
 return n;
}

INLAY_API uint32_t inlay_doc_view_copy_markdown(const InlayDoc* doc, uint32_t view_id, char* out_buf, uint32_t cap) {
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || m->revision != doc->revision || !m->doc_sel_active || m->doc_sel_anchor == m->doc_sel_focus || !m->plain_text) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 const uint32_t lo = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 const uint32_t hi = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 if (hi <= lo) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 MdOut out = {out_buf, cap, 0u};
 const EtchStr source = doc_source_str(doc);
 uint32_t prev_blk = UINT32_MAX;
 uint32_t prev_list_item = UINT32_MAX;
 bool in_code_fence = false;
 bool emitted_any = false;
 bool list_marker_emitted = false;

 for (uint32_t r = 0; r < m->count; ++r) {
  const auto& row = m->rows[r];
  if (row.doc_text_length == 0u || row.block >= doc->block_count) continue;
  const uint32_t r_lo = row.doc_text_offset;
  const uint32_t r_hi = r_lo + row.doc_text_length;
  if (r_hi <= lo || r_lo >= hi) continue;
  const uint32_t ov_lo = lo > r_lo ? (lo - r_lo) : 0u;
  const uint32_t ov_hi = hi < r_hi ? (hi - r_lo) : row.doc_text_length;
  const auto& blk = doc->blocks[row.block];
  const bool synth_blk = (blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0u;
  const bool new_blk = row.block != prev_blk;
  const bool prev_is_nl = row.offset > 0u &&
   (synth_blk
     ? (doc->ast_text[doc->block_meta[row.block].pool_offset + row.offset - 1u] == '\n')
     : (source.chars[row.offset - 1u] == '\n'));
  const bool sep_nl = !new_blk && prev_is_nl;
  const bool src_line_start = row.first || prev_is_nl;
  const bool list_line_start = src_line_start && (blk.kind == INLAY_LIST || blk.kind == INLAY_TASK_LIST);
  const auto* meta = list_line_start ? list_item_meta(doc, row) : nullptr;
  const bool list_item_start = list_line_start && list_item_source_start(row, meta, row.offset);
  if (new_blk || row.list_item_index != prev_list_item) list_marker_emitted = false;
  prev_list_item = row.list_item_index;
  if (new_blk && in_code_fence) {
   out.write_lit("\n```");
   in_code_fence = false;
  }
  if (emitted_any) {
   if (new_blk) out.write_lit("\n\n");
   else if (sep_nl) out.write_lit("\n");
  }
  emitted_any = true;
  prev_blk = row.block;

  if (blk.kind == INLAY_CODE_BLOCK) {
   if (new_blk) {
    out.write_lit("```");
    if (blk.language_length) out.write(source.chars + blk.language_offset, blk.language_length);
    out.write_lit("\n");
    in_code_fence = true;
   }
   out.write(m->plain_text + r_lo + ov_lo, ov_hi - ov_lo);
   continue;
  }

  if (new_blk || prev_is_nl) {
   for (uint16_t q = 0; q < blk.quote_depth; ++q) out.write_lit("> ");
  }
  if (blk.kind == INLAY_HEADING && ov_lo == 0u && row.first) {
   for (uint32_t h = 0; h < blk.level && h < 6u; ++h) out.write_lit("#");
   out.write_lit(" ");
  } else if (list_item_start && ov_lo == 0u) {
   const uint32_t ind = meta && meta->list_depth > 1u ? uint32_t(meta->list_depth - 1u) * 2u : 0u;
   for (uint32_t k = 0; k < ind; ++k) out.write_lit(" ");
   if (meta && meta->ordered) {
    char nb[16];
    const int n = std::snprintf(nb, sizeof(nb), "%u. ", meta->ordinal ? meta->ordinal : 1u);
    if (n > 0) out.write(nb, uint32_t(n));
   } else {
    out.write_lit("- ");
   }
   list_marker_emitted = true;
   if (meta && meta->is_task) {
    const bool chk = (meta->task_mark_offset < source.length) ? (source.chars[meta->task_mark_offset] != ' ') : (meta->checked != 0);
    out.write_lit(chk ? "[x] " : "[ ] ");
   }
  }

  if (blk.kind == INLAY_TABLE || synth_blk) {
   out.write(m->plain_text + r_lo + ov_lo, ov_hi - ov_lo);
  } else {
   uint32_t src_a = row.offset, src_b = row.offset + row.length;
   if (src_b > src_a && source.chars[src_b - 1u] == '\n') --src_b;
   if (src_b > src_a && source.chars[src_b - 1u] == '\r') --src_b;
   if (src_line_start && blk.quote_depth) src_a += strip_quote_prefix(source.chars + src_a, src_b - src_a, blk.quote_depth);
   if (list_line_start) {
    EtchStr line = {source.chars + src_a, src_b - src_a, false};
    uint32_t trim = 0;
    if (list_item_start) {
     strip_list_marker(&line, meta, nullptr, nullptr, nullptr, &trim);
    } else {
     strip_list_indent(&line);
     if (list_marker_emitted && ov_lo == 0u) {
      out.write(source.chars + src_a, uint32_t(line.chars - source.chars) - src_a);
     }
    }
    src_a = uint32_t((line.chars + trim) - source.chars);
   }
   emit_inline_markdown_slice(m, source, src_a, src_b, ov_lo, ov_hi, false, &out);
  }
 }
 if (in_code_fence) out.write_lit("\n```");
 if (out_buf && cap > 0u) {
  uint32_t cp = out.len < cap - 1u ? out.len : (cap - 1u);
  if (out.len > cp) cp = utf8_trim_truncated_end(out_buf, cp);
  out_buf[cp] = 0;
 }
 return out.len;
}

INLAY_API uint32_t inlay_doc_view_copy_html(const InlayDoc* doc, uint32_t view_id, char* out_buf, uint32_t cap) {
 const InlayMeasure* m = find_view(doc, view_id);
 if (!m || m->revision != doc->revision || !m->doc_sel_active || m->doc_sel_anchor == m->doc_sel_focus || !m->plain_text) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 const uint32_t lo = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor < m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 const uint32_t hi = utf8_clamp(m->plain_text, m->plain_len, m->doc_sel_anchor > m->doc_sel_focus ? m->doc_sel_anchor : m->doc_sel_focus);
 if (hi <= lo) {
  if (out_buf && cap > 0u) out_buf[0] = 0;
  return 0u;
 }
 enum OpenHtmlBlk : uint8_t {
  HtmlBlkNone = 0u,
  HtmlBlkHeading,
  HtmlBlkPara,
  HtmlBlkCode,
  HtmlBlkQuote,
  HtmlBlkUl,
  HtmlBlkOl,
  HtmlBlkTable
 };
 MdOut out = {out_buf, cap, 0u};
 const EtchStr source = doc_source_str(doc);
 uint32_t prev_blk = UINT32_MAX;
 uint32_t prev_list_item = UINT32_MAX;
 OpenHtmlBlk open_blk = HtmlBlkNone;
 uint32_t open_heading_lvl = 1u;
 bool li_open = false;
 bool prev_list_hard_break = false;

 const auto close_open_block = [&]() noexcept {
  if (li_open) {
   out.write_lit("</li>\n");
   li_open = false;
  }
  switch (open_blk) {
   case HtmlBlkHeading: {
    const char ch[5] = {'<', '/', 'h', char('0' + open_heading_lvl), '>'};
    out.write(ch, 5u);
    break;
   }
   case HtmlBlkPara:  out.write_lit("</p>"); break;
   case HtmlBlkCode:  out.write_lit("</code></pre>"); break;
   case HtmlBlkQuote: out.write_lit("</p></blockquote>"); break;
   case HtmlBlkUl:    out.write_lit("</ul>"); break;
   case HtmlBlkOl:    out.write_lit("</ol>"); break;
   case HtmlBlkTable: out.write_lit("</table>"); break;
   case HtmlBlkNone:  break;
  }
  open_blk = HtmlBlkNone;
 };

 for (uint32_t r = 0u; r < m->count; ++r) {
  const auto& row = m->rows[r];
  if (row.doc_text_length == 0u || row.block >= doc->block_count) continue;
  const uint32_t r_lo = row.doc_text_offset;
  const uint32_t r_hi = r_lo + row.doc_text_length;
  if (r_hi <= lo || r_lo >= hi) continue;
  const uint32_t ov_lo = lo > r_lo ? (lo - r_lo) : 0u;
  const uint32_t ov_hi = hi < r_hi ? (hi - r_lo) : row.doc_text_length;
  const auto& blk = doc->blocks[row.block];
  const bool new_blk = row.block != prev_blk;
  const bool sep_nl = !new_blk && row.offset > 0u &&
   ((blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC)
     ? (doc->ast_text[doc->block_meta[row.block].pool_offset + row.offset - 1u] == '\n')
     : (source.chars[row.offset - 1u] == '\n'));

  if (new_blk) {
   if (open_blk != HtmlBlkNone) {
    close_open_block();
    out.write_lit("\n");
   }
   prev_blk = row.block;
   if (blk.kind == INLAY_HEADING) {
    open_heading_lvl = blk.level < 1u ? 1u : (blk.level > 6u ? 6u : blk.level);
    const char oh[4] = {'<', 'h', char('0' + open_heading_lvl), '>'};
    out.write(oh, 4u);
    open_blk = HtmlBlkHeading;
   } else if (blk.kind == INLAY_CODE_BLOCK) {
    out.write_lit("<pre><code");
    if (blk.language_length > 0u && blk.language_offset + blk.language_length <= source.length) {
     out.write_lit(" class=\"language-");
     md_out_write_html_escaped(&out, source.chars + blk.language_offset, blk.language_length);
     out.write_lit("\"");
    }
    out.write_lit(">");
    open_blk = HtmlBlkCode;
   } else if (blk.kind == INLAY_BLOCKQUOTE || blk.kind == INLAY_ALERT) {
    out.write_lit("<blockquote><p>");
    open_blk = HtmlBlkQuote;
   } else if (blk.kind == INLAY_LIST || blk.kind == INLAY_TASK_LIST) {
    const auto* meta = list_item_meta(doc, row);
    const bool ordered = meta ? (meta->ordered != 0u) : ((blk.flags & INLAY_BLOCK_FLAG_ORDERED) != 0u);
    out.write_lit(ordered ? "<ol>\n" : "<ul>\n");
    open_blk = ordered ? HtmlBlkOl : HtmlBlkUl;
   } else if (blk.kind == INLAY_TABLE) {
    out.write_lit("<table>\n");
    open_blk = HtmlBlkTable;
   } else {
    out.write_lit("<p>");
    open_blk = HtmlBlkPara;
   }
  }

  if (blk.kind == INLAY_CODE_BLOCK) {
   if (!new_blk && sep_nl) out.write_lit("\n");
   md_out_write_html_escaped(&out, m->plain_text + r_lo + ov_lo, ov_hi - ov_lo);
   continue;
  }

  if (blk.kind == INLAY_TABLE) {
   const bool synth_t = (blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) != 0u;
   const EtchStr tsrc = synth_t ? block_code_str(doc, row.block) : source;
   EtchStr line = table_line(tsrc, row, synth_t ? 0u : blk.quote_depth);
   const uint32_t columns = m->rows[row.block_first_row].table_columns;
   uint32_t start = 0u;
   table_row_range(&line, &start);
   uint32_t cell_pcur = 0u;
   out.write_lit("<tr>");
   for (uint32_t col = 0u; col < columns && start < line.length; ++col) {
    if (col > 0u) ++cell_pcur;
    if (cell_pcur >= ov_hi) break;
    const uint32_t stop = table_cell_end(line, start);
    const uint32_t c_lo = ov_lo > cell_pcur ? ov_lo - cell_pcur : 0u;
    if (synth_t) {
     const EtchStr cell = trimmed_table_cell(line, start, stop);
     const uint32_t need = table_text_copy(cell.chars, cell.length, nullptr, true);
     const uint32_t c_hi = std::min(ov_hi - cell_pcur, need);
     if (c_hi > c_lo) {
      out.write_lit(row.first ? "<th>" : "<td>");
      md_out_write_html_escaped(&out, m->plain_text + r_lo + cell_pcur + c_lo, c_hi - c_lo);
      out.write_lit(row.first ? "</th>" : "</td>");
     }
     cell_pcur += need;
    } else {
     const uint32_t abs_a = uint32_t((line.chars + start) - source.chars);
     const uint32_t abs_b = uint32_t((line.chars + stop) - source.chars);
     const uint32_t need = extract_inline_range_plain(m, source, abs_a, abs_b, true, nullptr);
     const uint32_t c_hi = std::min(ov_hi - cell_pcur, need);
     if (c_hi > c_lo) {
      out.write_lit(row.first ? "<th>" : "<td>");
      emit_inline_html_slice(m, source, abs_a, abs_b, c_lo, c_hi, true, &out);
      out.write_lit(row.first ? "</th>" : "</td>");
     }
     cell_pcur += need;
    }
    start = stop + 1u;
   }
   out.write_lit("</tr>\n");
   continue;
  }

  if (blk.kind == INLAY_LIST || blk.kind == INLAY_TASK_LIST) {
   const bool list_item_start = !new_blk && row.list_item_index != UINT32_MAX && row.list_item_index != prev_list_item;
   if (!li_open || list_item_start) {
    if (li_open) out.write_lit("</li>\n");
    out.write_lit("<li>");
    li_open = true;
    const auto* meta = list_item_meta(doc, row);
    if (ov_lo == 0u && meta && meta->is_task) {
     const bool chk = (meta->task_mark_offset < source.length) ? (source.chars[meta->task_mark_offset] != ' ') : (meta->checked != 0u);
     out.write_lit(chk ? "<input type=\"checkbox\" disabled checked> " : "<input type=\"checkbox\" disabled> ");
    }
   } else if (sep_nl) out.write_lit(prev_list_hard_break ? "<br>\n" : "\n");
   prev_list_item = row.list_item_index;
   prev_list_hard_break = false;
   if (blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
    md_out_write_html_escaped(&out, m->plain_text + r_lo + ov_lo, ov_hi - ov_lo);
   } else {
    uint32_t break_start = UINT32_MAX;
    const uint32_t end = row.offset + row.length;
    if (r + 1u < m->count && source.chars[end - 1u] == '\n') {
     const auto& next = m->rows[r + 1u];
     if (next.block == row.block && next.list_item_index == row.list_item_index &&
         next.doc_text_length > 0u && next.doc_text_offset < hi) {
      break_start = list_hard_break_start(source.chars, end - 1u);
     }
    }
    prev_list_hard_break = break_start != UINT32_MAX;
    emit_row_inline_html(doc, m, source, row, blk, ov_lo, ov_hi, &out, break_start);
   }
   continue;
  }

  if (!new_blk && sep_nl) out.write_lit("\n");
  if (blk.flags & INLAY_BLOCK_FLAG_SYNTHETIC) {
   md_out_write_html_escaped(&out, m->plain_text + r_lo + ov_lo, ov_hi - ov_lo);
  } else {
   emit_row_inline_html(doc, m, source, row, blk, ov_lo, ov_hi, &out);
  }
 }

 close_open_block();
 if (out_buf && cap > 0u) {
  uint32_t cp = out.len < cap - 1u ? out.len : (cap - 1u);
  if (out.len > cp) cp = utf8_trim_truncated_end(out_buf, cp);
  out_buf[cp] = '\0';
 }
 return out.len;
}

} // extern "C"

InlayDocResult inlay_doc_view_interactive(
 InlayDoc* doc, const InlayDocViewDesc* input_in, InlayDocViewInteraction* interaction) noexcept {
 InlayDocResult result = {};
 InlayDocViewDesc view = inlay_doc_view_desc_default();
 if (!doc || !inlay_read_abi_struct(input_in, &view) || !valid_dimensions(view.id, view.width_px, view.font_size_px) ||
     !std::isfinite(view.height_px) || view.height_px < 0 || (view.height_px > 0 && view.height_px < 1) ||
     !valid_spacing(view.block_padding_px) || !valid_spacing(view.block_gap_px) ||
     !valid_spacing(view.table_cell_padding_x) || !valid_spacing(view.table_cell_padding_y) ||
     !valid_spacing(view.table_radius_px) ||
     etch_current_context() != doc->context || !etch_frame_in_progress(doc->context)) return result;

 InlayDocStyle style = inlay_doc_style_default();
 if (view.style) {
  if (!inlay_read_abi_struct(view.style, &style) || !valid_style(&style)) return result;
  view.style = &style;
 }

 inlay_doc_parse_pending(doc);
 InlayMeasure* measure = find_or_add_view(doc, view.id);
 if (!measure) return result;
 measure->last_clicked_text = {};
 const bool flow = view.height_px == 0;
 const float row_width = !flow && view.width_px > 48 ? view.width_px - 12 : view.width_px;
 const auto& old = measure->view;
 const bool reflow = measure->width != row_width || measure->font != view.font_size_px ||
  flow != (old.height_px == 0) || old.block_padding_px != view.block_padding_px || old.block_gap_px != view.block_gap_px ||
  old.table_cell_padding_x != view.table_cell_padding_x || old.table_cell_padding_y != view.table_cell_padding_y ||
  old.hide_code_copy_button != view.hide_code_copy_button || old.inline_decorator_fn != view.inline_decorator_fn ||
  old.inline_decorator_user_data != view.inline_decorator_user_data ||
  old.image_resolver_fn != view.image_resolver_fn || old.image_resolver_user_data != view.image_resolver_user_data ||
  old.image_epoch != view.image_epoch ||
  old.custom_fence_estimate_fn != view.custom_fence_estimate_fn ||
  old.custom_fence_render_fn != view.custom_fence_render_fn ||
  old.custom_fence_user_data != view.custom_fence_user_data ||
  old.code_header_fn != view.code_header_fn ||
  old.code_header_user_data != view.code_header_user_data ||
  old.show_code_line_numbers != view.show_code_line_numbers ||
  old.diagram_header_fn != view.diagram_header_fn ||
  old.diagram_header_user_data != view.diagram_header_user_data ||
  old.streaming_repair != view.streaming_repair ||
  (measure->width != 0 && style_reflow_changed(measure->style, style));
 const bool refresh = reflow || measure->revision != doc->revision;
 float previous_height = flow && !refresh ? etch_element_bounds(view.id).h : 0.f;
 measure->layout_settled = previous_height > 0;
 if (refresh) {
  if (old.streaming_repair != view.streaming_repair) measure->parsed_tail = 0u;
  if (!prepare_view(doc, measure, view, row_width, reflow)) return result;
  if (!flow) etch_virtual_list_invalidate_heights(view.id);
  if (measure->doc_sel_active) measure->doc_sel_sync_needed = true;
 }
 measure->style = style;
 measure->view = view;
 measure->view.style = &measure->style;
 update_doc_selection(doc, measure, view);
 if (interaction) update_doc_interaction(*measure, *interaction);
 if (measure->reveal_pending) {
  measure->reveal_pending = false;
  if (!flow && measure->reveal_revision == doc->revision && measure->count) {
   uint32_t lo = 0u, hi = measure->count;
   while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2u;
    const auto& row = measure->rows[mid];
    if (row.doc_text_offset + row.doc_text_length <= measure->reveal_offset) lo = mid + 1u;
    else hi = mid;
   }
   if (lo < measure->count) {
    etch_virtual_list_scroll_to_row(view.id, lo, block_height(lo, measure), measure->reveal_align);
   }
  }
 }

 measure->vis_seg_count = 0;
 measure->vis_row_count = 0;
 measure->vis_ctrl_count = 0;
 measure->vis_span_count = 0;

 result.total_rows = measure->count;
 if (flow) {
  auto box = etch_box_desc_default();
  box.id = view.id;
  box.axis = ETCH_AXIS_COL;
  box.width = etch_sizing_fixed(view.width_px);
  box.height = etch_sizing_fit(0, 0);
  box.gap = view.block_gap_px;
  if (style.has_background || style.background.a != 0) box.background = style.background;
  etch_begin_box(&box);
  result.visible_end = measure->count;
  result.at_bottom = true;
 } else {
  auto list = etch_virtual_list_desc_default();
  list.id = view.id;
  list.item_count = measure->count;
  list.variable_height = true;
  list.width = etch_sizing_fixed(view.width_px);
  list.height = etch_sizing_fixed(view.height_px);
  list.scroll_fade_px = 20;
  list.measure_height_fn = block_height;
  list.measure_user_data = measure;
  list.stick_to_bottom = view.stick_to_bottom;
  const uint32_t vlist_sb_id = etch_id_index(view.id, 0x53435259u);
  list.show_scrollbar = etch_hovered(view.id) || etch_active(view.id) || etch_active(vlist_sb_id) ||
   std::fabs(etch_scroll_delta().y) > 0.01f;
  if (style.has_background || style.background.a != 0) list.background = style.background;
  const auto visible = etch_begin_virtual_list(&list);
  result.visible_first = visible.first_index;
  result.visible_end = visible.end_index;
  result.at_bottom = visible.at_bottom;
 }
 const uint32_t doc_a11y_actions = flow ? 0u
  : (etch_a11y_action_bit(ETCH_A11Y_ACT_SCROLL_UP) | etch_a11y_action_bit(ETCH_A11Y_ACT_SCROLL_DOWN));
 etch_emit_a11y_node(view.id, ETCH_A11Y_DOCUMENT, ETCH_STR_LIT("Document"), {},
                     ETCH_A11Y_STATE_NONE, doc_a11y_actions, 0.f, {});
 const auto theme = etch_get_theme(doc->context);
 const EtchStr source = doc_source_str(doc);
 PendingTaskToggle pending_toggle = {};
 bool group_open = false;

 if (measure->code_scroll_x) {
  for (uint32_t i = result.visible_first; i < result.visible_end; ++i) {
   const auto& rinfo = measure->rows[i];
   if ((rinfo.kind != INLAY_CODE_BLOCK && rinfo.kind != INLAY_TABLE) || rinfo.block >= measure->open_capacity) continue;
   if (rinfo.kind == INLAY_CODE_BLOCK && measure->code_wrap && measure->code_wrap[rinfo.block]) continue;
   if (rinfo.separator) continue;
   const uint32_t base_off = (doc->blocks[rinfo.block].flags & INLAY_BLOCK_FLAG_SYNTHETIC) ? 0u : doc->blocks[rinfo.block].content_offset;
   const uint32_t rid = etch_id_index(etch_id_index(view.id, rinfo.block + 1u), (rinfo.offset - base_off) + 1u);
   const float cur_x = etch_scroll_offset(etch_id_index(rid, 2)).x;
   if (std::fabs(cur_x - rinfo.last_scroll_x) > 0.5f) {
    measure->code_scroll_x[rinfo.block] = cur_x;
   }
  }
 }

 for (uint32_t i = result.visible_first; i < result.visible_end; ++i) {
  const auto& info = measure->rows[i];
  auto b = doc->blocks[info.block];
  const uint32_t base_off = (b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) ? 0u : b.content_offset;
  b.content_offset = info.offset;
  b.content_length = info.length;
  const uint32_t row_id = etch_id_index(etch_id_index(view.id, info.block + 1u), (info.offset - base_off) + 1u);
  if (flow && info.first) {
   if (group_open) etch_end_box();
   auto group = etch_box_desc_default();
   group.axis = ETCH_AXIS_COL;
   group.width = etch_sizing_fixed(row_width);
   group.height = etch_sizing_fit(0, 0);
   etch_begin_box(&group);
   group_open = true;
  }
  if (skipped_row(*measure, info)) {
   if (!flow) {
    auto spacer = etch_box_desc_default();
    spacer.height = etch_sizing_fixed(1);
    if (info.separator && !measure->rows[info.block_first_row].last_in_block) {
     const float sep_indent = block_nest_indent(doc->blocks[info.block], view.font_size_px);
     spacer.width = etch_sizing_fixed(row_width);
     spacer.padding = {sep_indent + view.block_padding_px, view.block_padding_px, 0.f, 0.f};
     etch_begin_box(&spacer);
     auto seam = etch_box_desc_default();
     seam.width = etch_sizing_grow(0, 0);
     seam.height = etch_sizing_fixed(1);
     seam.background = style.table_border.a != 0 ? style.table_border : theme.border_subtle;
     etch_box(&seam);
     etch_end_box();
    } else etch_box(&spacer);
   }
   continue;
  }
  const bool is_custom_fence = info.is_custom_fence && info.first;
  if (!is_custom_fence) push_u32(&measure->vis_row_ids, &measure->vis_row_count, &measure->vis_row_cap, row_id);

  // Nested blockquote/alert/list indentation wrapper for nested AST nodes!
  const uint16_t extra_quotes = (b.kind == INLAY_BLOCKQUOTE || b.kind == INLAY_ALERT)
   ? (b.quote_depth > 1u ? uint16_t(b.quote_depth - 1u) : 0u)
   : b.quote_depth;
  const float list_nest_indent = (b.list_depth > 0u && b.kind != INLAY_LIST && b.kind != INLAY_TASK_LIST)
   ? float(b.list_depth) * std::fmax(16.f, view.font_size_px * 1.1f) : 0.f;
  const float outer_indent = float(extra_quotes) * 14.f + list_nest_indent;
  const float eff_row_width = std::fmax(32.f, row_width - outer_indent);

  uint32_t open_wrappers = 0;
  if (list_nest_indent > 0.f) {
   auto lw = etch_box_desc_default();
   lw.axis = ETCH_AXIS_COL;
   lw.width = etch_sizing_fixed(row_width);
   lw.height = etch_sizing_fit(0, 0);
   lw.padding = {list_nest_indent, 0.f, 0.f, 0.f};
   etch_begin_box(&lw);
   ++open_wrappers;
  }
  for (uint16_t q = 0; q < extra_quotes; ++q) {
   auto qw = etch_box_desc_default();
   qw.axis = ETCH_AXIS_COL;
   qw.width = etch_sizing_fixed(std::fmax(32.f, row_width - list_nest_indent - float(q) * 14.f));
   qw.height = etch_sizing_fit(0, 0);
   qw.padding = {12.f, 0.f, 2.f, 2.f};
   qw.border_color = b.alert_kind != INLAY_ALERT_NONE
    ? alert_accent_from_kind(b.alert_kind, style, theme)
    : (style.quote_border.a != 0 ? style.quote_border : (theme.border_control.a != 0 ? theme.border_control : theme.border_subtle));
   const float qbw = style.quote_border_width > 0.f ? style.quote_border_width : 2.5f;
   qw.border_sides = {qbw, 0.f, 0.f, 0.f};
   etch_begin_box(&qw);
   ++open_wrappers;
  }

  const bool is_mermaid = diagram_block(doc, b);
  const bool is_code_card = b.kind == INLAY_CODE_BLOCK && !is_custom_fence;
  const float padding = is_custom_fence ? view.block_padding_px : block_padding(view, b.kind);
  auto box = etch_box_desc_default();
  box.id = row_id;
  box.axis = ETCH_AXIS_COL;
  box.width = etch_sizing_fixed(eff_row_width);
  box.height = etch_sizing_fit(0, 0);
  box.padding = etch_padding_all(padding);
  box.gap = 4;
  box.clip_children = true;
  box.shrink_width = true;
  if (b.kind == INLAY_HEADING && info.first && info.block > 0u) {
   box.padding.top += (b.level <= 2u ? 8.f : 5.f);
  }
  if (b.kind == INLAY_TABLE) {
   box.padding = {padding, padding, info.first ? padding : 0.f, info.last_in_block ? padding : 0.f};
   box.gap = 0;
  }
  if (b.kind == INLAY_LIST || b.kind == INLAY_TASK_LIST) {
   box.padding = {padding, padding, info.first ? std::fmax(4.f, padding * 0.45f) : 2.f,
                  info.last_in_block ? std::fmax(4.f, padding * 0.45f) : 2.f};
  }
  if (b.kind == INLAY_THEMATIC_BREAK) {
   box.padding.top += 4.f;
   box.padding.bottom += 4.f;
  }
  if (is_code_card) {
   const float r = style.code_radius_px > 0.f ? style.code_radius_px : theme.radius_panel_px;
   const float cbw = style.code_border_width > 0.f ? style.code_border_width : 1.f;
   box.background = style.code_bg.a != 0 ? style.code_bg : theme.bg_elevated;
   box.border_color = style.code_border.a != 0 ? style.code_border
    : ((is_mermaid && !inlay_is_dark_theme(theme)) ? theme.border_control : theme.border_subtle);
   box.border_width = 0.f;
   box.border_sides = {cbw, cbw, info.first ? cbw : 0.f, info.last_in_block ? cbw : 0.f};
   box.radius = {info.first ? r : 0.f, info.first ? r : 0.f, info.last_in_block ? r : 0.f, info.last_in_block ? r : 0.f};
   box.continuous_corners = true;
   if (info.first && inlay_is_dark_theme(theme)) box.top_rim_alpha = 0.04f;
   box.padding = {0.f, 0.f, 0.f, 0.f};
   box.gap = 0.f;
  } else if (b.kind == INLAY_ALERT) {
   const EtchColor acol = alert_accent_color(source, doc->blocks[info.block], style, theme);
   const EtchColor base_bg = style.quote_bg.a != 0 ? style.quote_bg : theme.bg_elevated;
   const float tint_a = style.alert_bg_alpha < 0.f ? 0.f : (style.alert_bg_alpha > 0.f ? style.alert_bg_alpha : 0.09f);
   if (tint_a > 0.f) {
    const uint8_t a8 = uint8_t(std::fmin(255.f, std::round(tint_a * 255.f)));
    box.background = etch_color_blend_over(base_bg, {acol.r, acol.g, acol.b, a8});
   } else {
    box.background = base_bg;
   }
   box.border_color = acol;
   box.border_sides = {3.f, 0.f, 0.f, 0.f};
   box.radius = {info.first ? 2.f : 0.f, info.first ? 6.f : 0.f, info.last_in_block ? 6.f : 0.f, info.last_in_block ? 2.f : 0.f};
   box.continuous_corners = true;
   box.padding = {padding + 5.f, padding + 2.f, info.first ? padding * 0.85f : 2.f, info.last_in_block ? padding * 0.85f : 2.f};
  } else if (b.kind == INLAY_BLOCKQUOTE) {
   const float qbw = style.quote_border_width > 0.f ? style.quote_border_width : 2.5f;
   box.background = style.quote_no_bg ? etch_color_transparent() : (style.quote_bg.a != 0 ? style.quote_bg : theme.bg_elevated);
   box.border_color = style.quote_border.a != 0 ? style.quote_border : (theme.border_control.a != 0 ? theme.border_control : theme.border_subtle);
   box.border_sides = {qbw, 0.f, 0.f, 0.f};
   box.radius = style.quote_no_bg ? etch_corners_all(0.f)
    : EtchCorners{info.first ? 2.f : 0.f, info.first ? 6.f : 0.f, info.last_in_block ? 6.f : 0.f, info.last_in_block ? 2.f : 0.f};
   box.continuous_corners = !style.quote_no_bg;
   box.padding = style.quote_no_bg
    ? EtchPadding{10.f, 0.f, info.first ? 2.f : 0.f, info.last_in_block ? 2.f : 0.f}
    : EtchPadding{padding + 5.f, padding + 2.f, info.first ? padding * 0.85f : 2.f, info.last_in_block ? padding * 0.85f : 2.f};
  }

  const float inner_w = is_code_card
   ? std::fmax(1.f, eff_row_width - 2.f * padding)
   : std::fmax(1.f, eff_row_width - box.padding.left - box.padding.right);
  const EtchBoxDesc* pending_box = !info.first && view.inline_decorator_fn && !(b.flags & INLAY_BLOCK_FLAG_SYNTHETIC) &&
   info.offset > 0u && source.chars[info.offset - 1u] != '\n' &&
   b.kind != INLAY_CODE_BLOCK && b.kind != INLAY_TABLE && b.kind != INLAY_THEMATIC_BREAK && b.kind != INLAY_IMAGE && b.kind != INLAY_FOOTNOTE ? &box : nullptr;
  if (!pending_box) etch_begin_box(&box);
  if (b.kind == INLAY_HEADING && info.first) {
   const uint32_t h_lvl = b.level < 1u ? 1u : (b.level > 6u ? 6u : b.level);
   EtchStr h_label = {};
   if (measure->plain_text && info.doc_text_offset < measure->plain_len) {
    uint32_t h_end = info.doc_text_offset + info.doc_text_length;
    for (uint32_t j = i + 1u; j < measure->count && measure->rows[j].block == info.block; ++j) {
     const uint32_t re = measure->rows[j].doc_text_offset + measure->rows[j].doc_text_length;
     if (re > h_end) h_end = re;
    }
    if (h_end > measure->plain_len) h_end = measure->plain_len;
    if (h_end > info.doc_text_offset) {
     h_label = {measure->plain_text + info.doc_text_offset, h_end - info.doc_text_offset, false};
    }
   }
   if (!h_label.length) {
    const auto& full_h = doc->blocks[info.block];
    uint32_t hl = full_h.content_length;
    while (hl > 0u && (source.chars[full_h.content_offset + hl - 1u] == '\n' ||
                       source.chars[full_h.content_offset + hl - 1u] == '\r')) --hl;
    h_label = slice(source, full_h.content_offset, hl);
   }
   etch_emit_a11y_node(row_id, ETCH_A11Y_HEADING, h_label, {}, ETCH_A11Y_STATE_NONE, 0u, float(h_lvl), {});
  }

  float styled_height = 0;
  if (b.kind == INLAY_THEMATIC_BREAK) {
   auto rule = etch_box_desc_default();
   rule.width = etch_sizing_grow(0, 0);
   rule.height = etch_sizing_fixed(1.0f);
   rule.background = theme.border_line.a != 0 ? theme.border_line : theme.border_subtle;
   etch_box(&rule);
  } else if (b.kind == INLAY_MATH_BLOCK) {
   const EtchStr body = slice(source, b.content_offset, b.content_length);
   const float mh = native_math_box(body, view.font_size_px, etch_id_index(row_id, 7), inner_w, style.text_color, true);
   if (mh > 0.f && measure->heights[i] == 0.f) {
    styled_height = mh + box.padding.top + box.padding.bottom;
   }
  } else if (is_mermaid) {
   const auto& full = doc->blocks[info.block];
   const EtchStr body = block_code_str(doc, info.block);
   const float r = theme.radius_panel_px;
   const uint16_t mono_f = effective_mono_font(style);
   const float code_font = effective_code_font_size(view.font_size_px, style);
   const EtchColor muted_col = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
   const bool full_scale = info.block < measure->open_capacity && measure->diagram_full_scale && measure->diagram_full_scale[info.block];
   const float zoom_raw = (info.block < measure->open_capacity && measure->diagram_zoom) ? measure->diagram_zoom[info.block] : 1.0f;
   const float zoom = std::fmax(0.5f, std::fmin(3.0f, zoom_raw > 0.f ? zoom_raw : 1.0f));
   const auto set_diagram_zoom = [&](float nz) {
    if (info.block >= measure->open_capacity || !measure->diagram_zoom) return;
    const float cz = std::fmax(0.5f, std::fmin(3.0f, nz));
    if (std::fabs(cz - measure->diagram_zoom[info.block]) < 0.005f) return;
    measure->diagram_zoom[info.block] = cz;
    invalidate_row_height(*measure, i);
    if (!flow) etch_virtual_list_invalidate_heights(view.id);
    etch_request_redraw(doc->context);
   };

   EtchStr copied = body;
   InlayDiagramResult diagram_result = {};
   InlayDiagramMeta diagram_meta = {};
   InlayDiagramDesc ddesc = inlay_diagram_desc_default();
   if (full.complete) {
    ddesc.font_size_px = std::fmax(7.f, std::fmin(96.f, view.font_size_px * zoom));
    ddesc.node_gap_px *= zoom;
    ddesc.rank_gap_px *= zoom;
    ddesc.max_width_px = (full_scale || zoom > 1.01f) ? 0.f : inner_w;
    if (style.font_id != ETCH_INVALID_FONT || style.bold_font_id != ETCH_INVALID_FONT) {
     ddesc.has_custom_fonts = true;
     ddesc.font_id = style.font_id;
     ddesc.bold_font_id = style.bold_font_id;
    }
    if (!doc->diagram_cache) {
     doc->diagram_cache = static_cast<InlayDiagramCache*>(SDL_calloc(1u, sizeof(InlayDiagramCache)));
    }
    const DiagramCacheKey dkey = make_diagram_cache_key(body, ddesc);
    InlayDiagramCache::Entry* cached_entry = diagram_cache_find(doc->diagram_cache, dkey);
    if (cached_entry && diagram_cache_materialize(doc->context, *cached_entry, &diagram_result, &diagram_meta)) {
     ++doc->diagram_cache->hits;
     copied = {};
    } else {
     auto* copy = body.length ? static_cast<char*>(etch_frame_arena_alloc(doc->context, body.length, 1)) : nullptr;
     if (copy) { std::memcpy(copy, body.chars, body.length); copied = {copy, body.length, false}; }
     if (!body.length || copy) {
      diagram_result = inlay_diagram_layout_ex(copied, &ddesc, &diagram_meta);
      if (doc->diagram_cache) {
       ++doc->diagram_cache->misses;
       if (diagram_result.valid) {
        diagram_cache_store(doc->diagram_cache, dkey, diagram_result, diagram_meta);
       }
      }
     }
    }
   }

   // Compact Mermaid header strip
   {
    auto hdr = etch_box_desc_default();
    hdr.width = etch_sizing_fixed(eff_row_width);
    hdr.height = etch_sizing_fit(0, 0);
    hdr.padding = {padding, padding, 5.f, 5.f};
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.gap = 6;
    hdr.background = code_header_bg_color(style, theme);
    hdr.radius = {r, r, 0.f, 0.f};
    hdr.continuous_corners = true;
    hdr.border_color = style.code_border.a != 0 ? style.code_border : theme.border_subtle;
    hdr.border_sides = {0, 0, 0, 1};
    etch_begin_box(&hdr);
    auto ld = etch_text_desc_default();
    ld.font_id = mono_f;
    ld.font_size_px = std::fmax(11.f, view.font_size_px * 0.82f);
    ld.color = muted_col;
    ld.wrap = false;
    etch_text(full.complete ? ETCH_STR_LIT("Mermaid") : ETCH_STR_LIT("Mermaid..."), &ld);
    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0, 0);
    sp.height = etch_sizing_fixed(1);
    sp.shrink_width = true;
    etch_box(&sp);
    if (full.complete && diagram_result.valid && info.block < measure->open_capacity && measure->diagram_zoom) {
     const float zbtn_font = std::fmax(11.f, view.font_size_px * 0.78f);
     auto zminus = etch_button_desc_default();
     zminus.id = etch_id_index(row_id, 9);
     zminus.variant = ETCH_BUTTON_GHOST;
     zminus.label = ETCH_STR_LIT("-");
     zminus.font_size_px = zbtn_font;
     zminus.padding = etch_padding_xy(5, 2);
     push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, zminus.id);
     if (etch_button(&zminus)) set_diagram_zoom(zoom / 1.2f);

     char zbuf[16];
     const int zn = std::snprintf(zbuf, sizeof(zbuf), "%u%%", static_cast<unsigned>(std::round(zoom * 100.f)));
     auto zreset = etch_button_desc_default();
     zreset.id = etch_id_index(row_id, 10);
     zreset.variant = ETCH_BUTTON_GHOST;
     zreset.label = zn > 0 ? etch_frame_arena_push_str(doc->context, zbuf, static_cast<uint32_t>(zn)) : ETCH_STR_LIT("100%");
     zreset.font_size_px = zbtn_font;
     zreset.padding = etch_padding_xy(5, 2);
     push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, zreset.id);
     if (etch_button(&zreset)) set_diagram_zoom(1.0f);

     auto zplus = etch_button_desc_default();
     zplus.id = etch_id_index(row_id, 11);
     zplus.variant = ETCH_BUTTON_GHOST;
     zplus.label = ETCH_STR_LIT("+");
     zplus.font_size_px = zbtn_font;
     zplus.padding = etch_padding_xy(5, 2);
     push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, zplus.id);
     if (etch_button(&zplus)) set_diagram_zoom(zoom * 1.2f);
    }
    if (full.complete && diagram_result.valid && diagram_result.natural_width > inner_w + 0.5f &&
        info.block < measure->open_capacity && measure->diagram_full_scale) {
     const uint32_t fit_id = etch_id_index(row_id, 4);
     push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, fit_id);
     auto fbtn = etch_button_desc_default();
     fbtn.id = fit_id;
     fbtn.variant = ETCH_BUTTON_GHOST;
     fbtn.label = full_scale ? ETCH_STR_LIT("Fit") : ETCH_STR_LIT("100%");
     fbtn.font_size_px = std::fmax(11.f, view.font_size_px * 0.78f);
     fbtn.padding = etch_padding_xy(6, 2);
     if (etch_button(&fbtn)) {
      measure->diagram_full_scale[info.block] = !measure->diagram_full_scale[info.block];
      invalidate_row_height(*measure, i);
      if (!flow) etch_virtual_list_invalidate_heights(view.id);
      etch_request_redraw(doc->context);
     }
    }
    if (view.diagram_header_fn) {
     view.diagram_header_fn(info.block, row_id, ETCH_STR_LIT("mermaid"), body, view.diagram_header_user_data);
    }
    if (!view.hide_code_copy_button) {
     render_copy_button(doc, measure, info.block, row_id, view.font_size_px, body);
    }
    etch_end_box();
   }

   const bool valid_diagram = full.complete && diagram_result.valid;
   const bool needs_hscroll = valid_diagram && diagram_result.width > inner_w + 0.5f;
   auto dbody = etch_box_desc_default();
   dbody.axis = ETCH_AXIS_COL;
   dbody.width = etch_sizing_fixed(eff_row_width);
   dbody.height = etch_sizing_fit(0, 0);
   dbody.padding = {padding, padding, 10.f, 10.f};
   if (valid_diagram) dbody.align_x = needs_hscroll ? ETCH_ALIGN_X_LEFT : ETCH_ALIGN_X_CENTER;
   etch_begin_box(&dbody);
   if (!valid_diagram) {
    auto ph = etch_text_desc_default();
    ph.font_id = mono_f;
    ph.font_size_px = code_font;
    ph.line_height_px = code_font * effective_line_scale(style);
    ph.color = !full.complete ? muted_col : (style.code_color.a != 0 ? style.code_color : theme.text_code);
    ph.wrap = true;
    etch_text(body.length ? body : ETCH_STR_LIT("..."), &ph);
    etch_emit_a11y_node(etch_id_index(row_id, 7), ETCH_A11Y_FIGURE, ETCH_STR_LIT("Diagram"),
                        full.complete ? ETCH_STR_LIT("Mermaid diagram") : ETCH_STR_LIT("Loading diagram"),
                        ETCH_A11Y_STATE_NONE, 0u, 0.f, {});
   } else {
    const float dw = diagram_result.width;
    const float dh = diagram_result.height;
    const float scroll_pad_b = needs_hscroll ? 14.f : 0.f;
    const float extra_h = 4.f + scroll_pad_b;
    const bool needs_vscroll = (dh + extra_h) > 4096.f;
    const float box_h = std::fmin(dh + extra_h, 4096.f);
    auto dbox = etch_box_desc_default();
    dbox.id = etch_id_index(row_id, 7);
    dbox.width = etch_sizing_fixed(std::fmin(dw, inner_w));
    dbox.height = etch_sizing_fixed(box_h);
    dbox.scroll_y = needs_vscroll;
    dbox.scroll_x = needs_hscroll;
    dbox.show_scrollbar = (needs_hscroll || needs_vscroll) &&
     (etch_hovered(dbox.id) || etch_active(etch_id_index(dbox.id, 0x53435258u)) ||
      etch_active(etch_id_index(dbox.id, 0x53435259u)) ||
      std::fabs(etch_scroll_delta().x) > 0.01f || std::fabs(etch_scroll_delta().y) > 0.01f);
    dbox.clip_children = true;
    etch_begin_box(&dbox);
    {
     char fig_summary[128];
     int n = 0;
     if (diagram_result.sequence) {
      n = std::snprintf(fig_summary, sizeof(fig_summary), "Sequence diagram: %u participants, %u messages",
                        diagram_result.node_count, diagram_result.edge_count);
     } else if (diagram_meta.diagram_kind == InlayDiagramGitGraph) {
      n = std::snprintf(fig_summary, sizeof(fig_summary), "Git graph: %u commits, %u branches",
                        diagram_result.node_count, diagram_meta.subgraph_count);
     } else if (diagram_meta.diagram_kind == InlayDiagramMindmap) {
      n = std::snprintf(fig_summary, sizeof(fig_summary), "Mindmap: %u nodes", diagram_result.node_count);
     } else if (diagram_meta.diagram_kind == InlayDiagramTimeline) {
      n = std::snprintf(fig_summary, sizeof(fig_summary), "Timeline: %u entries", diagram_result.node_count);
     } else {
      n = std::snprintf(fig_summary, sizeof(fig_summary), "Flowchart: %u nodes, %u edges",
                        diagram_result.node_count, diagram_result.edge_count);
     }
     const EtchStr fig_val = n > 0 ? EtchStr{fig_summary, static_cast<uint32_t>(n), false} : EtchStr{};
     etch_emit_a11y_node(dbox.id, ETCH_A11Y_FIGURE, ETCH_STR_LIT("Diagram"), fig_val,
                         ETCH_A11Y_STATE_NONE, 0u, 0.f, {});
    }
    // Interactive Ctrl+Wheel zoom, drag-to-pan, and diagram node click hit-testing.
    if (etch_hovered(dbox.id)) {
     const float wy = etch_scroll_delta().y;
     if (std::fabs(wy) > 0.01f && (etch_key_mods() & (ETCH_MOD_CTRL | ETCH_MOD_SUPER)) != 0u) {
      set_diagram_zoom(wy > 0.f ? (zoom * 1.15f) : (zoom / 1.15f));
     }
    }
    if ((needs_hscroll || needs_vscroll) && etch_dragging(dbox.id, 3.0f)) {
     const EtchVec2 md = etch_pointer_delta();
     if (std::fabs(md.x) > 0.1f || std::fabs(md.y) > 0.1f) {
      const EtchVec2 cur_off = etch_scroll_offset(dbox.id);
      etch_set_scroll_offset(dbox.id, {std::fmax(0.f, cur_off.x - md.x), std::fmax(0.f, cur_off.y - md.y)}, true);
      etch_request_redraw(doc->context);
     }
    }
    if (etch_clicked_without_drag(dbox.id, 4.0f) && diagram_result.nodes && diagram_result.node_count > 0u) {
     EtchVec2 local = {};
     if (etch_screen_to_element_local(dbox.id, etch_pointer_pos(), &local)) {
      const EtchVec2 soff = etch_scroll_offset(dbox.id);
      const float lx = local.x + soff.x;
      const float ly = local.y + soff.y;
      for (uint32_t ni = 0u; ni < diagram_result.node_count; ++ni) {
       const auto& dn = diagram_result.nodes[ni];
       if (lx >= dn.bounds.x && lx <= dn.bounds.x + dn.bounds.w &&
           ly >= dn.bounds.y && ly <= dn.bounds.y + dn.bounds.h) {
        const EtchStr nid = dn.id.length ? dn.id : dn.label;
        if (nid.length > 0u) {
         result.clicked_diagram_node = etch_frame_arena_push_str(doc->context, nid.chars, nid.length);
         result.clicked_block_index = info.block;
         result.clicked_bounds = dn.bounds;
         result.clicked_mods = etch_key_mods();
        }
        break;
       }
      }
     }
    }
    if (needs_hscroll || needs_vscroll) {
     auto dcontent = etch_box_desc_default();
     dcontent.width = etch_sizing_fixed(dw);
     dcontent.height = etch_sizing_fixed(dh + extra_h);
     etch_begin_box(&dcontent);
    }
    auto* draw = static_cast<NativeDraw*>(etch_frame_arena_alloc(doc->context, sizeof(NativeDraw), alignof(NativeDraw)));
    if (draw) {
     *draw = {copied, diagram_result, diagram_meta, ddesc, {}, true, theme, style.text_color};
     etch_draw_after_layout(draw_native, draw, false);
    }
    if (needs_hscroll || needs_vscroll) etch_end_box();
    etch_end_box();
    if (measure->heights[i] == 0.f) {
     const float hdr_lbl_font = std::fmax(11.f, view.font_size_px * 0.82f);
     const float hdr_btn_font = std::fmax(11.f, view.font_size_px * 0.78f);
     const float hdr_h = std::fmax(etch_font_metrics(mono_f, hdr_lbl_font).line_height,
                                   etch_font_metrics(effective_sans_font(style), hdr_btn_font).line_height + 4.f) + 11.f;
     styled_height = hdr_h + 20.f + box_h + 2.f;
    }
   }
   etch_end_box();
  } else if (b.kind == INLAY_IMAGE) {
   const auto& full = doc->blocks[info.block];
   const EtchStr alt = slice(source, full.content_offset, full.content_length);
   const EtchStr src = slice(source, full.language_offset, full.language_length);
   const auto img = resolve_doc_image(view, alt, src, inner_w);
   if (img.valid) {
    auto idesc = etch_image_desc_default();
    idesc.id = etch_id_index(row_id, 1);
    idesc.texture = img.texture;
    idesc.width = etch_sizing_fixed(img.width);
    idesc.height = etch_sizing_fixed(img.height);
    idesc.radius = etch_corners_all(img.radius);
    idesc.continuous_corners = true;
    etch_image(&idesc);
    if (etch_hovered(idesc.id)) etch_set_cursor(ETCH_CURSOR_HAND);
    if (etch_clicked(idesc.id)) {
     result.clicked_link = src;
     result.clicked_kind = INLAY_INLINE_IMAGE;
     result.clicked_bounds = etch_element_bounds(idesc.id);
     result.clicked_block_index = info.block;
     result.clicked_mods = etch_key_mods();
    }
   } else draw_image_fallback(alt, etch_id_index(row_id, 1), view.font_size_px, style, theme);
  } else if (b.kind == INLAY_FOOTNOTE) {
   const float fn_font = std::fmax(10.f, view.font_size_px * 0.85f);
   const uint16_t fn_fid = effective_sans_font(style);
   const float fn_line_h = fn_font * effective_line_scale(style);
   const float fn_top_lead = baseline_top_lead(fn_fid, fn_font, fn_line_h);
   const EtchColor muted = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
   if (info.first) {
    auto div = etch_box_desc_default();
    div.width = etch_sizing_grow(0, 0);
    div.height = etch_sizing_fixed(1);
    div.background = theme.border_subtle;
    etch_box(&div);
   }
   auto fn_row = etch_box_desc_default();
   fn_row.width = etch_sizing_fixed(inner_w);
   fn_row.gap = 8;
   fn_row.align_y = ETCH_ALIGN_Y_TOP;
   etch_begin_box(&fn_row);
   if (info.first && b.language_length) {
    auto lwrap = etch_box_desc_default();
    lwrap.padding = {0, 0, fn_top_lead, 0};
    etch_begin_box(&lwrap);
    auto lbl = etch_text_desc_default();
    lbl.font_size_px = fn_font;
    lbl.font_id = fn_fid;
    lbl.color = style.link_color.a != 0 ? style.link_color : muted;
    lbl.wrap = false;
    char* lbuf = static_cast<char*>(etch_frame_arena_alloc(doc->context, size_t(b.language_length) + 3, 1));
    if (lbuf) {
     lbuf[0] = '[';
     std::memcpy(lbuf + 1, source.chars + b.language_offset, b.language_length);
     lbuf[b.language_length + 1u] = ']';
     lbuf[b.language_length + 2u] = ':';
     etch_text({lbuf, b.language_length + 3u, false}, &lbl);
    } else etch_text(slice(source, b.language_offset, b.language_length), &lbl);
    etch_end_box();
   }
   auto fn_body = etch_box_desc_default();
   fn_body.axis = ETCH_AXIS_COL;
   fn_body.width = etch_sizing_grow(0, 0);
   fn_body.height = etch_sizing_fit(0, 0);
   fn_body.gap = 4;
   etch_begin_box(&fn_body);
   styled_height = block_lines(measure, b, source, row_id, fn_font, &result, theme, style, info, i, inner_w, false, pending_box, nullptr, muted);
   etch_end_box();
   etch_end_box();
  } else if (b.kind == INLAY_DETAILS) {
   const auto& range = measure->details[info.block];
   const uint32_t summary = range.summary, summary_end = range.summary_end, body = range.body, end = range.end;
   if (info.first) {
    const EtchStr raw_sum = summary_end > summary ? slice(source, summary, summary_end - summary) : ETCH_STR_LIT("Details");
    const bool is_open = measure->open[info.block];
    const char* chev = is_open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ";
    const uint32_t chev_len = 4u;
    EtchStr btn_lbl = raw_sum;
    if (char* dbuf = static_cast<char*>(etch_frame_arena_alloc(doc->context, size_t(chev_len) + raw_sum.length, 1))) {
     std::memcpy(dbuf, chev, chev_len);
     if (raw_sum.length) std::memcpy(dbuf + chev_len, raw_sum.chars, raw_sum.length);
     btn_lbl = {dbuf, chev_len + raw_sum.length, false};
    }
    auto button = etch_button_desc_default();
    button.id = etch_id_index(row_id, 900);
    button.variant = ETCH_BUTTON_GHOST;
    button.font_size_px = std::fmax(11.f, view.font_size_px * 0.94f);
    button.padding = etch_padding_xy(8.f, 4.f);
    push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, button.id);
    button.label = btn_lbl;
    if (etch_button(&button)) {
     measure->open[info.block] = !measure->open[info.block];
     measure->revision = doc->revision - 1u;
     measure->frozen_rows = 0u;
     measure->code_tail = {};
     for (uint32_t j = i; j < measure->count && measure->rows[j].block == info.block; ++j) {
      invalidate_row_height(*measure, j);
     }
     if (!flow) etch_virtual_list_invalidate_heights(view.id);
     etch_request_redraw(doc->context);
    }
   }
   if (measure->open[info.block]) {
    const uint32_t start = b.content_offset > body ? b.content_offset : body;
    const uint32_t stop = b.content_offset + b.content_length < end ? b.content_offset + b.content_length : end;
    if (stop > start) {
     b.kind = INLAY_PARAGRAPH;
     b.content_offset = start;
     b.content_length = stop - start;
     styled_height = block_lines(measure, b, source, row_id, view.font_size_px, &result, theme, style, info, i, inner_w, false, pending_box);
    }
   }
  } else if (is_custom_fence) {
   const auto& full = doc->blocks[info.block];
   const EtchStr lang = slice(source, full.language_offset, full.language_length);
   const EtchStr body = block_code_str(doc, info.block);
   view.custom_fence_render_fn(info.block, row_id, lang, body, inner_w, view.font_size_px, view.custom_fence_user_data);
  } else if (b.kind == INLAY_CODE_BLOCK) {
   const auto& full = doc->blocks[info.block];
   const float code_inner_w = inner_w;
   const float r = theme.radius_panel_px;
   const bool wrap_code = info.block < measure->open_capacity && measure->code_wrap && measure->code_wrap[info.block];
   const EtchStr full_code = block_code_str(doc, info.block);
   const bool has_hdr = info.first && (!view.hide_code_copy_button || b.language_length || view.code_header_fn);
   if (has_hdr) {
    const EtchStr lang = slice(source, full.language_offset, full.language_length);
    auto hdr = etch_box_desc_default();
    hdr.width = etch_sizing_fixed(eff_row_width);
    hdr.height = etch_sizing_fit(0, 0);
    hdr.padding = {padding, padding, 5.f, 5.f};
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.gap = 6;
    hdr.background = code_header_bg_color(style, theme);
    hdr.radius = {r, r, 0.f, 0.f};
    hdr.continuous_corners = true;
    hdr.border_color = style.code_border.a != 0 ? style.code_border : theme.border_subtle;
    hdr.border_sides = {0, 0, 0, 1};
    etch_begin_box(&hdr);
    if (lang.length) {
     auto ld = etch_text_desc_default();
     ld.font_id = effective_mono_font(style);
     ld.font_size_px = std::fmax(11.f, view.font_size_px * 0.82f);
     ld.color = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
     ld.wrap = false;
     etch_text(lang, &ld);
    }
    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0, 0);
    sp.height = etch_sizing_fixed(1);
    sp.shrink_width = true;
    etch_box(&sp);
    if (info.block < measure->open_capacity && measure->code_wrap) {
     const uint32_t wrap_id = etch_id_index(row_id, 3);
     push_u32(&measure->vis_ctrl_ids, &measure->vis_ctrl_count, &measure->vis_ctrl_cap, wrap_id);
     auto wbtn = etch_button_desc_default();
     wbtn.id = wrap_id;
     wbtn.variant = ETCH_BUTTON_GHOST;
     wbtn.label = wrap_code ? ETCH_STR_LIT("Wrap: On") : ETCH_STR_LIT("Wrap");
     wbtn.font_size_px = std::fmax(11.f, view.font_size_px * 0.78f);
     wbtn.padding = etch_padding_xy(6, 2);
     if (etch_button(&wbtn)) {
      measure->code_wrap[info.block] = !measure->code_wrap[info.block];
      for (uint32_t j = i; j < measure->count && measure->rows[j].block == info.block; ++j) {
       invalidate_row_height(*measure, j);
      }
      if (!flow) etch_virtual_list_invalidate_heights(view.id);
      etch_request_redraw(doc->context);
     }
    }
    if (view.code_header_fn) {
     view.code_header_fn(info.block, row_id, lang, full_code, view.code_header_user_data);
    }
    if (!view.hide_code_copy_button) {
     render_copy_button(doc, measure, info.block, row_id, view.font_size_px, full_code);
    }
    etch_end_box();
   }
   auto cbody = etch_box_desc_default();
   cbody.axis = ETCH_AXIS_COL;
   cbody.width = etch_sizing_fixed(eff_row_width);
   cbody.height = etch_sizing_fit(0, 0);
   cbody.padding = {padding, padding, info.first ? (has_hdr ? 8.f : padding) : 2.f, info.last_in_block ? padding : 2.f};
   if (info.first && info.last_in_block) {
    auto sh = etch_shadow_layer_default();
    sh.inset = true;
    sh.blur_px = 6.f;
    sh.offset = {0.f, 1.f};
    sh.color = inlay_is_dark_theme(theme) ? etch_rgba8(0, 0, 0, 36) : etch_rgba8(20, 20, 22, 12);
    cbody.shadows[cbody.shadow_count++] = sh;
    cbody.radius = {has_hdr ? 0.f : r, has_hdr ? 0.f : r, r, r};
    cbody.continuous_corners = true;
   }
   etch_begin_box(&cbody);
   const bool show_ln = view.show_code_line_numbers;
   const uint32_t start_line = info.code_start_line ? info.code_start_line : 1u;
   const auto& header = measure->rows[info.block_first_row];
   uint32_t chunk_lines = 0;
   float gutter_w = 0.f;
   if (show_ln) {
    uint32_t lp = info.offset >= base_off ? (info.offset - base_off) : 0u;
    const uint32_t le = lp + info.length <= full_code.length ? lp + info.length : full_code.length;
    while (lp < le) {
     uint32_t ln = lp;
     while (ln < le && full_code.chars[ln] != '\n') ++ln;
     ++chunk_lines;
     lp = ln < le ? ln + 1u : le;
    }
    gutter_w = float(header.code_gutter_px);
   }
   if (wrap_code) {
    auto scroll = etch_box_desc_default();
    scroll.id = etch_id_index(row_id, 2);
    scroll.axis = ETCH_AXIS_COL;
    scroll.width = etch_sizing_fixed(code_inner_w);
    scroll.height = etch_sizing_fit(0, 0);
    scroll.gap = 4;
    scroll.clip_children = true;
    scroll.shrink_width = true;
    etch_begin_box(&scroll);
    block_lines(measure, b, source, scroll.id, view.font_size_px, &result, theme, style, info, i, code_inner_w,
                false, nullptr, nullptr, {}, true, start_line, show_ln ? gutter_w : 0.f, code_inner_w);
    etch_end_box();
   } else {
    float scroll_w = code_inner_w;
    if (show_ln) {
     const uint16_t mono_f = effective_mono_font(style);
     const float code_font = effective_code_font_size(view.font_size_px, style);
     const float line_h = code_font * effective_line_scale(style);
     const float ln_font = std::fmax(10.f, code_font * 0.92f);
     const auto code_fm = etch_font_metrics(mono_f, code_font);
     const auto ln_fm = etch_font_metrics(mono_f, ln_font);
     const float code_lead = std::fmax(0.f, 0.5f * (line_h - (code_fm.ascent + code_fm.descent)));
     const float ln_pad_top = std::fmax(0.f, code_lead + code_fm.ascent - ln_fm.ascent);
     scroll_w = std::fmax(1.f, code_inner_w - gutter_w - 10.f);
     auto row_wrap = etch_box_desc_default();
     row_wrap.axis = ETCH_AXIS_ROW;
     row_wrap.width = etch_sizing_fixed(code_inner_w);
     row_wrap.height = etch_sizing_fit(0, 0);
     row_wrap.gap = 10;
     etch_begin_box(&row_wrap);
     auto gutter = etch_box_desc_default();
     gutter.axis = ETCH_AXIS_COL;
     gutter.width = etch_sizing_fixed(gutter_w);
     gutter.height = etch_sizing_fit(0, 0);
     gutter.padding = {0, 8, 0, 0};
     gutter.gap = 4;
     gutter.align_x = ETCH_ALIGN_X_RIGHT;
     gutter.border_color = style.code_border.a != 0 ? style.code_border : theme.border_subtle;
     gutter.border_sides = {0, 1, 0, 0};
     etch_begin_box(&gutter);
     auto lnd = etch_text_desc_default();
     lnd.font_id = mono_f;
     lnd.font_size_px = ln_font;
     lnd.color = style.muted_color.a != 0 ? style.muted_color : theme.text_muted;
     lnd.wrap = false;
     for (uint32_t li = 0; li < chunk_lines; ++li) {
      char nb[16];
      const int n = std::snprintf(nb, sizeof(nb), "%u", start_line + li);
      if (n > 0) {
       char* arena_s = static_cast<char*>(etch_frame_arena_alloc(doc->context, size_t(n), 1));
       if (arena_s) {
        std::memcpy(arena_s, nb, size_t(n));
        auto ln_row = etch_box_desc_default();
        ln_row.height = etch_sizing_fixed(line_h);
        ln_row.padding = {0, 0, ln_pad_top, 0};
        ln_row.align_x = ETCH_ALIGN_X_RIGHT;
        etch_begin_box(&ln_row);
        etch_text({arena_s, uint32_t(n), false}, &lnd);
        etch_end_box();
       }
      }
     }
     etch_end_box();
    }
    const uint32_t chunk_scroll_id = etch_id_index(row_id, 2);
    if (info.block < measure->open_capacity && measure->code_scroll_x) {
     const float target_x = measure->code_scroll_x[info.block];
     const float cur_x = etch_scroll_offset(chunk_scroll_id).x;
     if (std::fabs(cur_x - target_x) > 0.5f) {
      etch_set_scroll_offset(chunk_scroll_id, {target_x, 0.f}, true);
     }
     measure->rows[i].last_scroll_x = target_x;
    }
    auto scroll = etch_box_desc_default();
    scroll.id = chunk_scroll_id;
    scroll.width = etch_sizing_fixed(scroll_w);
    scroll.height = etch_sizing_fit(0, 0);
    scroll.scroll_x = true;
    scroll.show_scrollbar = etch_hovered(chunk_scroll_id) || etch_active(etch_id_index(chunk_scroll_id, 0x53435258u)) ||
     std::fabs(etch_scroll_delta().x) > 0.01f;
    scroll.clip_children = true;
    etch_begin_box(&scroll);
    auto content = etch_box_desc_default();
    content.axis = ETCH_AXIS_COL;
    content.width = etch_sizing_fit(header.code_min_width, 0);
    content.height = etch_sizing_fit(0, 0);
    content.gap = 4;
    etch_begin_box(&content);
    block_lines(measure, b, source, scroll.id, view.font_size_px, &result, theme, style, info, i, scroll_w);
    etch_end_box();
    etch_end_box();
    if (show_ln) etch_end_box();
   }
   etch_end_box(); // cbody
  } else {
   const float measured = measured_row_height(*measure, i);
   const bool estimate = view.inline_decorator_fn && (measured == collapsed_height ||
                         (measured == 0 && (refresh || etch_element_bounds(row_id).h <= 0)));
   const float font = b.kind == INLAY_HEADING ? effective_heading_font(view, style, b.level) : view.font_size_px;
   const EtchColor color_ov = b.kind == INLAY_HEADING ? style.heading_color
    : (b.kind == INLAY_BLOCKQUOTE ? style.muted_color : EtchColor{});
   styled_height = block_lines(measure, b, source, row_id, font, &result, theme, style, info, i, inner_w, estimate, pending_box, &pending_toggle, color_ov);
  }
  if (!pending_box) etch_end_box();
  while (open_wrappers--) etch_end_box();

  const float cached = measured_row_height(*measure, i);
  bool height_updated = false;
  if (measure->revision == doc->revision && styled_height != cached &&
      (styled_height != 0 || cached == collapsed_height)) {
   const float before = block_height(i, measure);
   measure->heights[i] = styled_height;
   measure->rows[i].height_revision = measure->revision;
   const float after = block_height(i, measure);
   const float change = after - before;
   measure->total_height += change;
   if (i < measure->frozen_rows) measure->frozen_height += change;
   if (i < measure->code_tail.first_row && measure->code_tail.source_end) measure->code_tail.height += change;
   if (!flow) etch_virtual_list_set_item_height(view.id, i, std::fmax(1.f, after));
   if (styled_height == collapsed_height || cached == collapsed_height) {
    previous_height = 0;
    measure->layout_settled = false;
   }
   height_updated = true;
  }
  if (styled_height == collapsed_height) continue;
  if (!height_updated && !reflow && cached != collapsed_height && measure->revision == doc->revision) {
   const EtchRect previous = etch_element_bounds(row_id);
   if (previous.h > 0 && std::fabs(previous.h - cached) > .01f) {
    const float change = previous.h - block_height(i, measure);
    measure->total_height += change;
    if (i < measure->frozen_rows) measure->frozen_height += change;
    if (i < measure->code_tail.first_row && measure->code_tail.source_end) measure->code_tail.height += change;
    measure->heights[i] = previous.h;
    measure->rows[i].height_revision = measure->revision;
    if (!flow) etch_virtual_list_set_item_height(view.id, i, previous.h);
   }
  }
 }
 if (flow) {
  if (group_open) etch_end_box();
  etch_end_box();
 } else etch_end_virtual_list();
 measure->doc_sel_sync_needed = false;

 result.measured_height_px = previous_height > 0 ? previous_height : float(measure->total_height);
 if (pending_toggle.triggered && pending_toggle.source_offset < doc->source_size) {
  doc->source[pending_toggle.source_offset] = pending_toggle.checked ? 'x' : ' ';
  for (uint32_t k = 0; k < doc->list_item_count; ++k) {
   if (doc->list_items[k].task_mark_offset == pending_toggle.source_offset) {
    doc->list_items[k].checked = pending_toggle.checked ? 1u : 0u;
   }
  }
  for (uint32_t vi = 0; vi < doc->view_count; ++vi) {
   doc->views[vi].frozen_rows = 0u;
   doc->views[vi].code_tail.source_end = 0u;
  }
  ++doc->revision;
  etch_request_redraw(doc->context);
  if (view.task_toggle_fn) {
   view.task_toggle_fn(pending_toggle.block_index, pending_toggle.item_index, pending_toggle.checked, view.task_toggle_user_data);
  }
 }
 if (interaction) interaction->clicked_text = measure->last_clicked_text;
 return result;
}

extern "C" {
INLAY_API InlayDocResult inlay_doc_view(InlayDoc* doc, const InlayDocViewDesc* input_in) {
 return inlay_doc_view_interactive(doc, input_in, nullptr);
}

INLAY_API void inlay_doc_diagram_cache_stats(const InlayDoc* doc, uint32_t* out_entries, uint64_t* out_hits, uint64_t* out_misses) {
 const InlayDiagramCache* c = doc ? doc->diagram_cache : nullptr;
 if (out_entries) *out_entries = c ? c->entry_count : 0u;
 if (out_hits) *out_hits = c ? c->hits : 0ull;
 if (out_misses) *out_misses = c ? c->misses : 0ull;
}
} // extern "C"

void inlay_doc_free_diagram_cache(InlayDoc* doc) noexcept {
 if (!doc || !doc->diagram_cache) return;
 for (uint32_t i = 0u; i < InlayDiagramCache::kMaxEntries; ++i) {
  free_diagram_cache_entry(&doc->diagram_cache->entries[i]);
 }
 SDL_free(doc->diagram_cache);
 doc->diagram_cache = nullptr;
}
