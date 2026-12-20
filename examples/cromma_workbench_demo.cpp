// Integrated public-API consumer: flagship Cromma native systems workbench.
#include "cromma_aurora_dxil.h"
#include "cromma_aurora_msl.h"
#include "cromma_aurora_spv.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <inlay/inlay.h>

namespace {
using namespace etch;

constexpr uint32_t kTermCols = 76u;
constexpr uint32_t kTermRows = 6u;

struct Workbench {
  Context *ctx = nullptr;
  InlayDoc *document = nullptr;
  InlaySurface *inspector = nullptr;
  InlayPortal *portal = nullptr;
  ShaderSurfaceId field_shader = 0u;
  TerminalCell terminal[kTermCols * kTermRows] = {};
  bool inspect = true;
  bool light_mode = false;
  bool terminal_light = false;
  bool terminal_init = false;
};

void label(const char *s, float size, Color col,
           uint16_t font = kFontSans) noexcept {
  text(str_cstr(s),
       {.color = col, .font_size_px = size, .font_id = font, .wrap = false});
}

void write_term_seg(TerminalCell *row_cells, uint32_t &col, const char *utf8,
                    uint32_t rgb, bool bold = false) noexcept {
  const auto *p = reinterpret_cast<const unsigned char *>(utf8);
  while (*p && col < kTermCols) {
    uint32_t cp = *p++;
    if ((cp & 0xE0u) == 0xC0u && p[0]) {
      cp = ((cp & 0x1Fu) << 6) | (uint32_t(*p++) & 0x3Fu);
    } else if ((cp & 0xF0u) == 0xE0u && p[0] && p[1]) {
      cp = ((cp & 0x0Fu) << 12) | ((uint32_t(p[0]) & 0x3Fu) << 6) |
           (uint32_t(p[1]) & 0x3Fu);
      p += 2;
    } else if ((cp & 0xF8u) == 0xF0u && p[0] && p[1] && p[2]) {
      cp = ((cp & 0x07u) << 18) | ((uint32_t(p[0]) & 0x3Fu) << 12) |
           ((uint32_t(p[1]) & 0x3Fu) << 6) | (uint32_t(p[2]) & 0x3Fu);
      p += 3;
    }
    auto &cell = row_cells[col++];
    cell = {};
    cell.codepoint = cp;
    cell.foreground = {TerminalColorMode::TrueColor, rgb};
    cell.bold = bold;
  }
}

void populate_terminal(Workbench *app, bool light) noexcept {
  const uint32_t c_body = light ? 0x1D1D21u : 0xD4D4DCu;
  const uint32_t c_primary = light ? 0x141416u : 0xEDEDEFu;
  const uint32_t c_muted = light ? 0x6E6E78u : 0x71717Cu;
  const uint32_t c_tag = light ? 0x3F3F46u : 0xA1A1AAu;
  const uint32_t c_ok = light ? 0x2B7247u : 0x7BA97Bu;
  const uint32_t c_accent = light ? 0x2E5CE0u : 0x6B93FFu;

  for (uint32_t i = 0; i < kTermCols * kTermRows; ++i) {
    app->terminal[i] = {};
    app->terminal[i].codepoint = ' ';
    app->terminal[i].foreground = {TerminalColorMode::TrueColor, c_body};
  }

  {
    uint32_t col = 0;
    auto *r = app->terminal + 0u * kTermCols;
    write_term_seg(r, col, "00:00.012  ", c_muted);
    write_term_seg(r, col, "$ ", c_accent, true);
    write_term_seg(r, col, "cromma attach --surface native --gpu", c_primary);
  }
  {
    uint32_t col = 0;
    auto *r = app->terminal + 1u * kTermCols;
    write_term_seg(r, col, "00:00.184  ", c_muted);
    write_term_seg(r, col, "doc     ", c_tag, true);
    write_term_seg(r, col, "md4c stream · TeX math · Mermaid subgraph     ", c_body);
    write_term_seg(r, col, "READY", c_ok, true);
  }
  {
    uint32_t col = 0;
    auto *r = app->terminal + 2u * kTermCols;
    write_term_seg(r, col, "00:00.312  ", c_muted);
    write_term_seg(r, col, "portal  ", c_tag, true);
    write_term_seg(r, col, "456x240 compositor · viewport @ 65% zoom      ", c_body);
    write_term_seg(r, col, "SYNCED", c_ok, true);
  }
  {
    uint32_t col = 0;
    auto *r = app->terminal + 3u * kTermCols;
    write_term_seg(r, col, "00:00.340  ", c_muted);
    write_term_seg(r, col, "ui      ", c_tag, true);
    write_term_seg(r, col, "QuickJS-NG v" INLAY_VERSION_STRING " JSX + cls · idle ticks     ", c_body);
    write_term_seg(r, col, "0 IDLE", c_tag, true);
  }
  {
    uint32_t col = 0;
    auto *r = app->terminal + 4u * kTermCols;
    write_term_seg(r, col, "00:00.415  ", c_muted);
    write_term_seg(r, col, "gpu     ", c_tag, true);
    write_term_seg(r, col, "Etch v" ETCH_VERSION_STRING " frame arena · stem-darkened R8    ", c_body);
    write_term_seg(r, col, "OK", c_ok, true);
  }
  {
    uint32_t col = 0;
    auto *r = app->terminal + 5u * kTermCols;
    write_term_seg(r, col, "00:00.418  ", c_muted);
    write_term_seg(r, col, "> awaiting input", c_muted);
  }
  app->terminal_light = light;
  app->terminal_init = true;
}

void draw_section_header(const char *title, const char *meta,
                         const Theme &t) noexcept {
  begin_box({
      .axis = Axis::Row,
      .width = Sizing::grow(),
      .height = Sizing::fixed(32.0f),
      .padding = Padding::xy(14.0f, 0.0f),
      .gap = 8.0f,
      .align_y = AlignY::Center,
      .background = t.bg_surface,
      .border_color = t.border_line,
      .border_sides = {.bottom = 1.0f},
  });
  label(title, 12.0f, t.text_primary, kFontSemiBold);
  box({.width = Sizing::grow()});
  label(meta, 10.5f, t.text_muted, kFontMono);
  end_box();
}

void render_telemetry_slot(InlaySurface *, uint32_t, float, float, EtchStr,
                           void *user) {
  auto *app = static_cast<Workbench *>(user);
  const auto &t = theme(app->ctx);
  const auto st = app->inspector ? inlay_surface_stats(app->inspector)
                                 : InlaySurfaceStats{};
  const double eval_ms = st.last_tick_ms > 0.0 ? st.last_tick_ms : st.last_reload_ms;
  char nodes_s[16], ticks_s[16], reload_s[16];
  std::snprintf(nodes_s, sizeof(nodes_s), "%u", st.node_count);
  std::snprintf(ticks_s, sizeof(ticks_s), "%llu",
                static_cast<unsigned long long>(st.js_ticks));
  if (eval_ms > 0.0 && eval_ms < 0.01) {
    std::snprintf(reload_s, sizeof(reload_s), "<0.01ms");
  } else {
    std::snprintf(reload_s, sizeof(reload_s), "%.2fms", eval_ms);
  }

  begin_box({
      .axis = Axis::Row,
      .width = Sizing::grow(),
      .height = Sizing::fixed(46.0f),
      .background = t.bg_canvas,
      .border_color = t.border_line,
      .border_width = 1.0f,
      .radius = Corners::all(6.0f),
      .clip_children = true,
  });
  const char *keys[3] = {"NODES", "TICKS", "EVAL"};
  const char *vals[3] = {nodes_s, ticks_s, reload_s};
  for (int i = 0; i < 3; ++i) {
    begin_box({
        .axis = Axis::Col,
        .width = Sizing::grow(),
        .height = Sizing::grow(),
        .padding = Padding::xy(8.0f, 5.0f),
        .gap = 2.0f,
        .align_x = AlignX::Center,
        .align_y = AlignY::Center,
        .border_color = t.border_line,
        .border_sides = {.left = i > 0 ? 1.0f : 0.0f},
    });
    label(keys[i], 9.0f, t.text_muted, kFontMono);
    label(vals[i], 12.0f, i == 2 ? t.accent : t.text_primary, kFontMono);
    end_box();
  }
  end_box();
}

void build(Context *ctx, Workbench *app) noexcept {
  const auto &t = theme(ctx);
  const bool light = app->light_mode;
  if (!app->terminal_init || app->terminal_light != light) {
    populate_terminal(app, light);
  }

  // Root full-bleed precision desktop frame
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .background = t.bg_canvas,
  });

  // Flat 38px Top Chrome Bar (1px bottom hairline, zero gradients or pill soup)
  begin_box({
      .axis = Axis::Row,
      .width = Sizing::grow(),
      .height = Sizing::fixed(38.0f),
      .padding = Padding::xy(14.0f, 0.0f),
      .gap = 10.0f,
      .align_y = AlignY::Center,
      .background = t.bg_chrome,
      .border_color = t.border_line,
      .border_sides = {.bottom = 1.0f},
  });

  // Minimal geometric brand mark (18x18)
  begin_box({
      .width = Sizing::fixed(18.0f),
      .height = Sizing::fixed(18.0f),
      .align_x = AlignX::Center,
      .align_y = AlignY::Center,
      .background = t.bg_elevated,
      .border_color = t.border_control,
      .border_width = 1.0f,
      .radius = Corners::all(4.0f),
  });
  box({
      .width = Sizing::fixed(6.0f),
      .height = Sizing::fixed(6.0f),
      .background = t.accent_primary,
      .radius = Corners::all(1.5f),
  });
  end_box();

  label("Cromma", 13.5f, t.text_primary, kFontSemiBold);
  box({
      .width = Sizing::fixed(1.0f),
      .height = Sizing::fixed(14.0f),
      .background = t.border_control,
  });
  label("Systems Workbench", 12.0f, t.text_muted, kFontSans);

  box({.width = Sizing::grow()});

  label("Etch " ETCH_VERSION_STRING " · Inlay " INLAY_VERSION_STRING, 11.0f,
        t.text_muted, kFontMono);

  box({
      .width = Sizing::fixed(1.0f),
      .height = Sizing::fixed(14.0f),
      .background = t.border_line,
  });

  if (button({
          .id = id("theme-toggle"),
          .label = light ? str_lit("Dark") : str_lit("Light"),
          .variant = ButtonVariant::Ghost,
          .height = Sizing::fixed(26.0f),
          .padding = Padding::xy(9.0f, 0.0f),
          .font_size_px = 11.5f,
          .radius = Corners::all(5.0f),
      })) {
    app->light_mode = !app->light_mode;
    set_theme(app->light_mode ? Theme::light() : Theme::dark(), ctx);
  }

  if (button({
          .id = id("inspector-toggle"),
          .label =
              app->inspect ? str_lit("Hide Inspector") : str_lit("Inspector"),
          .variant = ButtonVariant::Default,
          .height = Sizing::fixed(26.0f),
          .padding = Padding::xy(10.0f, 0.0f),
          .font_size_px = 11.5f,
          .radius = Corners::all(5.0f),
      })) {
    app->inspect = !app->inspect;
  }
  end_box();

  // Main 3-Pane Hairline Split Workspace
  begin_box({
      .axis = Axis::Row,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
  });

  // Left Pane: Publication-Grade Streamed Technical Specification (392px)
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::fixed(392.0f),
      .height = Sizing::grow(),
      .background = t.bg_surface,
      .border_color = t.border_line,
      .border_sides = {.right = 1.0f},
  });
  draw_section_header("Specification", "inlay_doc · stream", t);

  const uint32_t doc_scroll_id = id("research-scroll");
  begin_box({
      .id = doc_scroll_id,
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .padding = Padding::xy(14.0f, 10.0f),
      .clip_children = true,
      .scroll_y = true,
      .show_scrollbar = hovered(doc_scroll_id),
  });
  auto doc_view = inlay_doc_view_desc_default();
  doc_view.id = id("research");
  doc_view.width_px = 362.0f;
  doc_view.height_px = 0.0f;
  doc_view.font_size_px = 13.5f;
  doc_view.block_padding_px = 5.0f;
  doc_view.block_gap_px = 5.0f;
  doc_view.table_cell_padding_x = 9.0f;
  doc_view.table_cell_padding_y = 5.0f;
  inlay_doc_view(app->document, &doc_view);
  end_box();
  end_box();

  // Center Column (Grow): Architectural Shader Field + Portal (Top) & Event Trace (Bottom)
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
  });

  // Center Top: Execution Viewport (488px)
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::fixed(488.0f),
      .background = t.bg_canvas,
      .border_color = t.border_line,
      .border_sides = {.bottom = 1.0f},
  });
  draw_section_header("Execution Viewport", "portal @ 65% · contour field", t);

  begin_box({
      .id = id("canvas-well"),
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .background = t.bg_node_canvas,
      .clip_children = true,
  });
  const Rect well_bounds = element_bounds(id("canvas-well"));
  ShaderSurfaceEvalDesc eval = {.width = 900u, .height = 456u};
  eval.params[0].w = -1.0f;
  eval.params[1].x = light ? 1.0f : 0.0f;
  if (auto *texture = eval_shader_surface(ctx, app->field_shader, eval)) {
    draw_image({.texture = texture,
                .rect = {0.0f, 0.0f,
                         well_bounds.w > 0.0f ? well_bounds.w : 716.0f,
                         well_bounds.h > 0.0f ? well_bounds.h : 456.0f}});
  }

  begin_canvas({
      .id = id("portal-canvas"),
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .default_pan = {184.0f, 114.0f},
      .default_zoom = 0.65f,
      .background = Color::transparent(),
      .border_color = Color::transparent(),
      .border_width = 0.0f,
      .show_grid = false,
  });
  begin_canvas_node({
      .id = id("portal-agent"),
      .pos_value = {20.0f, 20.0f},
      .width_world = Sizing::fixed(480.0f),
      .height_world = Sizing::fixed(296.0f),
      .background = Color::transparent(),
      .border_color = Color::transparent(),
      .border_width_world = 0.0f,
      .shadow_color = Color::transparent(),
      .shadow_blur_world = 0.0f,
  });
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::fixed(480.0f),
      .height = Sizing::fixed(296.0f),
      .padding = Padding::all(12.0f),
      .gap = 8.0f,
      .background = light ? Color::rgba8(255, 255, 255, 232)
                          : Color::rgba8(20, 20, 23, 218),
      .border_color = light ? Color::rgba8(20, 20, 22, 42)
                            : Color::rgba8(255, 255, 255, 34),
      .border_width = 1.0f,
      .radius = Corners::all(10.0f),
      .backdrop_blur = 14.0f,
      .continuous_corners = true,
      .elevation = Elevation::Md,
  });
  begin_box({
      .axis = Axis::Row,
      .width = Sizing::grow(),
      .height = Sizing::fixed(22.0f),
      .gap = 8.0f,
      .align_y = AlignY::Center,
  });
  label("Browser Portal", 14.0f, t.text_primary, kFontSemiBold);
  box({.width = Sizing::grow()});
  label("456x240 · 65%", 11.0f, t.text_muted, kFontMono);
  end_box();

  InlayPortalViewDesc portal_view = inlay_portal_view_desc_default();
  portal_view.id = id("browser-portal");
  portal_view.width = 456.0f;
  portal_view.height = 240.0f;
  portal_view.radius = 6.0f;
  inlay_portal_view(app->portal, &portal_view);
  end_box();
  end_canvas_node();
  end_canvas();
  end_box();
  end_box();

  // Center Bottom: Clean Diagnostic Terminal (flat header, zero fake traffic lights)
  begin_box({
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .background = light ? t.bg_surface : Color::rgb_hex(0x0D0D0F),
  });
  draw_section_header("Event Trace", "ansi · zero-copy ring", t);

  begin_box({
      .axis = Axis::Col,
      .width = Sizing::grow(),
      .height = Sizing::grow(),
      .padding = Padding::xy(14.0f, 10.0f),
      .background = light ? t.bg_surface : Color::rgb_hex(0x0D0D0F),
  });
  terminal_grid({
      .id = id("event-terminal"),
      .cells = app->terminal,
      .columns = kTermCols,
      .rows = kTermRows,
      .cell_width_px = 7.8f,
      .line_height_px = 21.0f,
      .font_size_px = 12.0f,
      .foreground = light ? t.text_body : Color::rgb_hex(0xD4D4DC),
      .background = Color::transparent(),
      .cursor_column = 28,
      .cursor_row = 5,
      .cursor_color = t.accent_primary,
  });
  end_box();
  end_box();
  end_box();

  // Right Pane: Restrained Declarative Inspector (332px, toggleable)
  if (app->inspect) {
    begin_box({
        .axis = Axis::Col,
        .width = Sizing::fixed(332.0f),
        .height = Sizing::grow(),
        .background = t.bg_surface,
        .border_color = t.border_line,
        .border_sides = {.left = 1.0f},
    });
    draw_section_header("Inspector", "jsx · quickjs-ng", t);

    begin_box({
        .axis = Axis::Col,
        .width = Sizing::grow(),
        .height = Sizing::grow(),
        .padding = Padding::all(12.0f),
    });
    if (app->inspector) {
      InlaySurfaceViewDesc surface_view = inlay_surface_view_desc_default();
      surface_view.id = id("sandbox-inspector");
      surface_view.width_px = 0.0f;
      surface_view.height_px = 0.0f;
      inlay_surface_view(app->inspector, &surface_view);
    } else {
      label("Scripting disabled", 12.0f, t.text_muted);
    }
    end_box();
    end_box();
  }

  end_box();
  end_box();
}

} // namespace

int main(int argc, char **argv) {
  bool headless = false;
  bool light_mode = false;
  const char *out_png = "build/cromma-workbench.png";
  const char *gpu_driver = nullptr;

  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--headless") == 0) {
      headless = true;
    } else if (std::strcmp(argv[i], "--light") == 0) {
      light_mode = true;
    } else if (std::strcmp(argv[i], "--dark") == 0) {
      light_mode = false;
    } else if (std::strcmp(argv[i], "--renderer") == 0 && (i + 1) < argc) {
      gpu_driver = argv[++i];
      if (std::strcmp(gpu_driver, "d3d12") == 0)
        gpu_driver = "direct3d12";
    } else if (argv[i][0] != '-') {
      out_png = argv[i];
    }
  }

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    return 1;
  auto *window = headless
                     ? nullptr
                     : SDL_CreateWindow("Cromma Workbench", 1440, 800,
                                        SDL_WINDOW_RESIZABLE |
                                            SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (!headless && !window) {
    SDL_Quit();
    return 1;
  }
  auto *ctx = create_context(
      {.window = window, .headless = headless, .gpu_driver = gpu_driver});
  if (!ctx) {
    if (window)
      SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  set_theme(light_mode ? Theme::light() : Theme::dark(), ctx);

  auto *c = inlay::to_c_context(ctx);
  Workbench app = {};
  app.ctx = ctx;
  app.light_mode = light_mode;
  app.document = inlay_doc_create(c, nullptr);
  app.inspector = inlay_surface_create(c, nullptr);
  auto portal_desc = inlay_portal_desc_default();
  portal_desc.width = 456u;
  portal_desc.height = 240u;
  app.portal = inlay_portal_create(c, &portal_desc);
  app.field_shader = create_shader_surface(
      ctx, {.spirv = {g_cromma_aurora_spv, sizeof(g_cromma_aurora_spv)},
            .dxil = {g_cromma_aurora_dxil, sizeof(g_cromma_aurora_dxil)},
            .msl = {g_cromma_aurora_msl, sizeof(g_cromma_aurora_msl)},
            .continuous_time = false});
  bool ok = app.document && app.portal && app.field_shader;

  if (app.document) {
    const char *chunks[] = {
        "# Native Render Loop\n\n",
        "Stream **verified telemetry** through `inlay_doc`, [public C99 ABI]"
        "(https://example.org), and *zero-copy* layout. "
        "~~Manual refresh~~\n\n",
        "> [!NOTE]\n> Completed blocks freeze during incremental UTF-8 "
        "streaming with zero per-frame heap allocation.\n\n",
        "Budget model $E = mc^2$ and residual norm:\n\n"
        "$$\\sum_{i=1}^{n} \\frac{a_i}{\\sqrt{1 + \\sigma_i^2}}$$\n\n",
        "| Stage | Engine | Status |\n| --- | --- | --- |\n"
        "| Parse \\| stream | md4c | Ready |\n"
        "| Layout | Etch GPU | Active |\n\n",
        "```mermaid\nflowchart LR\nsubgraph Research\n"
        "A[Plan] --> B[Portal]\n"
        "B --> C[Inspect]\n"
        "C -. refine .-> A\nend\n```\n\n",
        "## Frame Arena Contract\n\n"
        "```cpp\nconst auto res = inlay_doc_view(doc, &view);\n"
        "if (res.at_bottom) sync_portal(app->portal);\n```\n\n",
        "- [x] Native TeX math and Mermaid diagrams\n"
        "- [x] QuickJS-NG declarative inspector\n"
        "- [x] Windowless portal compositor\n\n",
    };
    for (const auto *chunk : chunks)
      ok &= inlay_doc_append_utf8(
          app.document,
          {chunk, static_cast<uint32_t>(std::strlen(chunk)), false});
  }

  if (app.inspector) {
    ok &= inlay_surface_bind_slot(app.inspector, ETCH_STR_LIT("live-badge"),
                                  render_telemetry_slot, &app);
    ok &= inlay_surface_bind_slot(app.inspector, ETCH_STR_LIT("telemetry"),
                                  render_telemetry_slot, &app);
    static const char inspector_js[] = R"JS(
const PIPELINE_COLS = [
  { key: 'pass',   title: 'Pass',   minWidth: 72 },
  { key: 'time',   title: 'Time',   width: 66, numeric: true },
  { key: 'mem',    title: 'Mem',    width: 62, numeric: true },
  { key: 'status', title: 'Status', width: 58, align: 'right' }
];

const PIPELINE_ROWS = [
  { pass: 'Doc',      time: '0.42ms', mem: '1.8MB', status: 'Ready' },
  { pass: 'Portal',   time: '1.15ms', mem: '4.2MB', status: 'Sync'  },
  { pass: 'JSX UI',   time: '0.00ms', mem: '0.6MB', status: 'Idle'  },
  { pass: 'Etch GPU', time: '0.68ms', mem: '6.4MB', status: 'OK'    }
];

function SectionHeader({ title, meta }) {
  return (
    <Row cls="w-full justify-between items-center">
      <Text cls="text-2xs font-mono text-muted tracking-wide">{title}</Text>
      {meta ? <Text cls="text-2xs font-mono tabular-nums text-muted">{meta}</Text> : null}
    </Row>
  );
}

function render(s) {
  const tab = s.tab || 0;
  const budget = s.budget !== undefined ? s.budget : 4.0;
  const pct = Math.round(Math.min(100, Math.max(0, (budget / 8.0) * 100)));
  const selectedNode = s.node || 'portal';
  const selectedRow = s.row !== undefined ? s.row : 2;
  const checks = s.checks || 1;
  const vibrancy = s.vibrancy !== false;
  const liveSync = s.live !== false;
  const tabular = s.tabular !== false;

  const overviewPane = (
    <Col cls="w-full gap-3">
      <Col cls="w-full gap-1.5">
        <SectionHeader title="PIPELINE" meta="0-tick sort" />
        <Table
          id="pipeline-table"
          columns={PIPELINE_COLS}
          rows={PIPELINE_ROWS}
          headerHeight={26}
          rowHeight={25}
          cellPaddingX={6}
          fontSize={11.5}
          selectedRow={selectedRow}
          onRowClick={e => { state.row = e.row; }}
        />
      </Col>

      <Divider cls="w-full" />

      <Col cls="w-full gap-2">
        <SectionHeader title="FRAME HEADROOM" meta={pct + '%'} />
        <Progress value={pct} min={0} max={100} cls="w-full h-1.5 rounded-full" />
        <Slider
          id="budget-slider"
          label="Budget (ms)"
          value={budget}
          min={1}
          max={8}
          step={0.5}
          width="grow"
          onChange={v => { state.budget = v; }}
        />
      </Col>

      <Divider cls="w-full" />

      <Col cls="w-full gap-2">
        <Row cls="w-full justify-between items-center">
          <Text cls="text-2xs font-mono text-muted tracking-wide">LATENCY GUARD</Text>
          <Math tex={'\\Delta t < 2\\,\\text{ms}'} fontSize={12} />
        </Row>
        <Slot name="live-badge" cls="w-full h-[46px]" props={{ tab, budget }} />
      </Col>

      <Divider cls="w-full" />

      <Row cls="w-full items-center gap-2">
        <Button
          id="run-check"
          variant="primary"
          cls="flex-1 h-8 rounded-md text-xs"
          onClick={() => { state.checks = checks + 1; state.toastOpen = true; }}
        >
          {'Verify (' + checks + ')'}
        </Button>
        <Button
          id="open-scene"
          variant="default"
          cls="h-8 rounded-md text-xs"
          onClick={() => { state.tab = 1; }}
        >
          Scene
        </Button>
      </Row>
    </Col>
  );

  const scenePane = (
    <Col cls="w-full gap-3">
      <Col cls="w-full gap-1.5">
        <SectionHeader title="SCENE TREE" meta={selectedNode} />
        <Tree id="scene-tree" showIndentGuide>
          <TreeItem label="Cromma Workbench" defaultOpen selected={selectedNode === 'root'} onSelect={() => { state.node = 'root'; }}>
            <TreeItem label="Contour Field" leaf selected={selectedNode === 'field'} onSelect={() => { state.node = 'field'; }} />
            <TreeItem label="Portal @ 65%" defaultOpen selected={selectedNode === 'portal'} onSelect={() => { state.node = 'portal'; }}>
              <TreeItem label="Compositor Surface" leaf selected={selectedNode === 'frost'} onSelect={() => { state.node = 'frost'; }} />
            </TreeItem>
            <TreeItem label="Specification Doc" leaf selected={selectedNode === 'doc'} onSelect={() => { state.node = 'doc'; }} />
            <TreeItem label="Event Trace" leaf selected={selectedNode === 'term'} onSelect={() => { state.node = 'term'; }} />
            <TreeItem label="Inspector JSX" leaf selected={selectedNode === 'jsx'} onSelect={() => { state.node = 'jsx'; }} />
          </TreeItem>
        </Tree>
      </Col>

      <Divider cls="w-full" />

      <Accordion id="render-opts" title="Compositor Settings" defaultOpen cls="w-full">
        <Switch label="Live stream sync" size="sm" checked={liveSync} onChange={v => { state.live = v; }} />
        <Switch label="Backdrop blur" size="sm" checked={vibrancy} onChange={v => { state.vibrancy = v; }} />
        <Switch label="Tabular numerals" size="sm" checked={tabular} onChange={v => { state.tabular = v; }} />
      </Accordion>
    </Col>
  );

  const consolePane = (
    <Col cls="w-full gap-3">
      <Terminal
        id="jsx-term"
        title="jsx-probe"
        cols={34}
        rows={6}
        fontSize={11}
        cls="w-full"
        lines={[
          '$ inlay inspect --jsx --cls',
          'jsx   zero-Node transpile    OK',
          'cls   live theme tokens      OK',
          'vm    idle JS ticks          0',
          '> ready for HMR reload...'
        ]}
      />

      <Divider cls="w-full" />

      <Col cls="w-full gap-1.5">
        <SectionHeader title="RUNTIME" meta={'v)JS" INLAY_VERSION_STRING R"JS('} />
        <Doc
          fontSize={12}
          markdown={'- Zero-build **JSX** + utility `cls`\n- Native **Table**, **Tree**, **Terminal**\n- Automatic layout · **0** idle ticks'}
        />
      </Col>

      <Row cls="w-full items-center gap-2">
        <Button
          id="show-toast"
          variant="primary"
          cls="flex-1 h-8 rounded-md text-xs"
          onClick={() => { state.toastOpen = true; }}
        >
          Show Toast
        </Button>
        <Button
          id="hide-toast"
          variant="default"
          cls="h-8 rounded-md text-xs"
          onClick={() => { state.toastOpen = false; }}
        >
          Dismiss
        </Button>
      </Row>
    </Col>
  );

  return (
    <Col cls="w-full h-full gap-3">
      <Tabs
        id="mode"
        cls="w-full"
        fontSize={11.5}
        items={['Overview', 'Scene', 'Console']}
        active={tab}
        onChange={i => { state.tab = i; }}
      />

      <Scroll id="inspector-body" cls="w-full h-full">
        {tab === 0 ? overviewPane : tab === 1 ? scenePane : consolePane}
      </Scroll>

      <Toast
        id="status-toast"
        open={!!s.toastOpen}
        variant="success"
        position="bottom-right"
        title="Workbench Verified"
        description="Zero-Node JSX, theme tokens & 0 idle JS ticks."
        actionLabel="Scene"
        onAction={() => { state.tab = 1; state.toastOpen = false; }}
        onClose={() => { state.toastOpen = false; }}
      />
    </Col>
  );
}

function onEvent(name, payload, s) {
  if (name === 'setTab') s.tab = payload;
  if (name === 'setBudget') s.budget = payload;
  if (name === 'setLive') s.live = payload;
  if (name === 'setVibrancy') s.vibrancy = payload;
}
)JS";
    ok &= inlay_surface_set_script(
        app.inspector,
        {inspector_js, static_cast<uint32_t>(sizeof(inspector_js) - 1u), true});
    if (inlay_surface_stats(app.inspector).has_error) {
      const auto err = inlay_surface_error(app.inspector);
      std::fprintf(stderr, "Inspector script error: %.*s\n", int(err.length),
                   err.chars ? err.chars : "");
    }
  }

  populate_terminal(&app, light_mode);

  bool running = ok;
  uint32_t frames = 0;
  while (running) {
    if (!headless) {
      const float input_scale =
          SDL_GetWindowPixelDensity(window) / SDL_GetWindowDisplayScale(window);
      SDL_Event event;
      if (wait_events(ctx, &event))
        do {
          process_event(ctx, event);
          if (event.type == SDL_EVENT_QUIT ||
              event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            running = false;
          if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
              event.button.button == SDL_BUTTON_LEFT)
            inlay_portal_inject_pointer(
                app.portal,
                {event.button.x * input_scale, event.button.y * input_scale},
                event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
          if (event.type == SDL_EVENT_MOUSE_MOTION)
            inlay_portal_inject_pointer(
                app.portal,
                {event.motion.x * input_scale, event.motion.y * input_scale},
                (event.motion.state & SDL_BUTTON_LMASK) != 0);
          if (event.type == SDL_EVENT_TEXT_INPUT)
            inlay_portal_inject_text(
                app.portal,
                {event.text.text,
                 static_cast<uint32_t>(std::strlen(event.text.text)), false});
          if (event.type == SDL_EVENT_KEY_DOWN ||
              event.type == SDL_EVENT_KEY_UP)
            inlay_portal_inject_key(app.portal, event.key.key, event.key.down,
                                    event.key.mod);
          if (event.type == SDL_EVENT_MOUSE_WHEEL)
            inlay_portal_inject_wheel(app.portal,
                                      {event.wheel.x, event.wheel.y});
        } while (SDL_PollEvent(&event));
    }
    if (!running)
      break;
    ok &= inlay_portal_poll(app.portal);
    if (headless)
      begin_frame(ctx,
                  {.viewport_w = 1440u, .viewport_h = 800u, .dt_seconds = 1.f / 60.f});
    else
      begin_window_frame(ctx, window, 1.f / 60.f);
    build(ctx, &app);
    if (headless)
      end_frame(ctx);
    else
      end_window_frame(ctx);
    const bool portal_visible = inlay_portal_sync_geometry(app.portal);
    inlay_portal_set_input_enabled(app.portal, portal_visible);
    if (!headless) {
      EtchRect caret = {};
      if (inlay_portal_has_focus(app.portal) &&
          inlay_portal_query_ime_rect(app.portal, &caret)) {
        const float caret_scale = SDL_GetWindowDisplayScale(window) /
                                  SDL_GetWindowPixelDensity(window);
        const SDL_Rect area = {
            int(caret.x * caret_scale), int(caret.y * caret_scale),
            int(caret.w * caret_scale), int(caret.h * caret_scale)};
        SDL_SetTextInputArea(window, &area, 0);
        SDL_StartTextInput(window);
      } else
        SDL_StopTextInput(window);
      ok &= render_window(ctx, theme(ctx).bg_canvas) != etch::WindowRenderResult::Failed;
    }
    if (headless && ++frames == 12u) {
      const bool png_ok = render_headless_png(ctx, 1440u, 800u, out_png,
                                              theme(ctx).bg_canvas);
      const auto stats = frame_stats(ctx);
      const bool dc_ok = stats.draw_call_count > 0u && stats.draw_call_count <= 48u;
      const bool insp_ok = !app.inspector || !inlay_surface_stats(app.inspector).has_error;
      if (!ok || !png_ok || !dc_ok || !portal_visible || !insp_ok) {
        std::fprintf(stderr, "Cromma frame12: prev_ok=%d png=%d dc_ok=%d portal_vis=%d insp_ok=%d\n",
                     ok, png_ok, dc_ok, portal_visible, insp_ok);
      }
      ok &= png_ok && dc_ok && portal_visible && insp_ok;
      running = false;
    }
    if (!headless || !running)
      inlay_portal_frame_submitted(app.portal);
  }
  if (headless) {
    const auto stats = frame_stats(ctx);
    std::printf("Cromma integration: %s (dc=%u)\n", ok ? "PASS" : "FAIL",
                stats.draw_call_count);
    if (!ok) {
      std::fprintf(stderr, "Cromma diag: doc=%d portal=%d shader=%d insp_err=%d dc=%u\n",
                   app.document != nullptr, app.portal != nullptr, app.field_shader != 0u,
                   app.inspector ? int(inlay_surface_stats(app.inspector).has_error) : -1,
                   stats.draw_call_count);
    }
  }
  inlay_portal_frame_submitted(app.portal);
  inlay_portal_destroy(app.portal);
  inlay_surface_destroy(app.inspector);
  inlay_doc_destroy(app.document);
  if (app.field_shader)
    destroy_shader_surface(ctx, app.field_shader);
  destroy_context(ctx);
  if (window)
    SDL_DestroyWindow(window);
  SDL_Quit();
  return ok ? 0 : 1;
}
