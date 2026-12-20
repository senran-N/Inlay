// Inlay TSX + QuickJS-NG Benchmark Suite — Apples-to-apples native TSX UI benchmark
// aligned with mygo.run/benchmarks and huacnlee/gui-bench (nsh TSX vs Inlay TSX).
// Public-API only (<inlay/inlay_c.h> + <etch/etch_c.h>), Orthodox C++20.

#include <inlay/inlay_c.h>
#include <etch/etch_c.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#endif

namespace {

double now_ms() noexcept {
    return static_cast<double>(SDL_GetTicksNS()) / 1e6;
}

double os_process_cpu_ms() noexcept {
#ifdef _WIN32
    FILETIME creation = {}, exit_t = {}, kernel = {}, user = {};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit_t, &kernel, &user)) return 0.0;
    ULARGE_INTEGER k = {}, u = {};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    return static_cast<double>(k.QuadPart + u.QuadPart) / 10000.0;
#else
    struct rusage ru = {};
    if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
    const double u = static_cast<double>(ru.ru_utime.tv_sec) * 1000.0 + static_cast<double>(ru.ru_utime.tv_usec) / 1000.0;
    const double s = static_cast<double>(ru.ru_stime.tv_sec) * 1000.0 + static_cast<double>(ru.ru_stime.tv_usec) / 1000.0;
    return u + s;
#endif
}

void os_process_memory_mb(double* out_ws_mb, double* out_commit_mb) noexcept {
    double ws = 0.0;
    double commit = 0.0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        ws = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        commit = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
#elif defined(__APPLE__)
    mach_task_basic_info info = {};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        ws = static_cast<double>(info.resident_size) / (1024.0 * 1024.0);
        commit = ws;
    }
#else
    FILE* fp = std::fopen("/proc/self/statm", "r");
    if (fp) {
        unsigned long size_pages = 0, rss_pages = 0;
        if (std::fscanf(fp, "%lu %lu", &size_pages, &rss_pages) == 2) {
            const double page = static_cast<double>(sysconf(_SC_PAGESIZE));
            ws = (static_cast<double>(rss_pages) * page) / (1024.0 * 1024.0);
            commit = ws;
        }
        std::fclose(fp);
    }
#endif
    if (out_ws_mb) *out_ws_mb = ws;
    if (out_commit_mb) *out_commit_mb = commit;
}

bool discard_pixels(const uint8_t*, uint32_t, uint32_t, uint32_t, void*) {
    return true;
}

double percentile_sorted(const double* sorted, uint32_t count, double p) noexcept {
    if (!sorted || count == 0u) return 0.0;
    const double idx = p * static_cast<double>(count - 1u);
    const uint32_t lo = static_cast<uint32_t>(idx);
    const uint32_t hi = (lo + 1u < count) ? (lo + 1u) : lo;
    const double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

struct BenchOptions {
    const char* scene = "all";
    const char* renderer = nullptr;
    const char* dump_dir = nullptr;
    uint32_t frames = 300u;
    uint32_t warmup = 15u;
    bool windowed = false;
    bool json = false;
    bool profile_startup = false;
};

struct SceneMetrics {
    const char* name = "";
    uint32_t frames = 0u;
    double startup_ms = 0.0;
    double cpu_ms_per_frame = 0.0;
    double build_p50_ms = 0.0;
    double wall_p50_ms = 0.0;
    double wall_p99_ms = 0.0;
    double layout_p50_us = 0.0;
    double js_tick_ms_avg = 0.0;
    uint64_t js_ticks_delta = 0u;
    double sort_p50_ms = 0.0;
    double idle_cpu_pct = 0.0;
    double peak_ws_mb = 0.0;
    double vram_mb = 0.0;
    uint32_t draw_calls = 0u;
    uint32_t prim_count = 0u;
    uint32_t node_count = 0u;
    bool ok = true;
};

struct BenchHost {
    SDL_Window* window = nullptr;
    EtchContext* ctx = nullptr;
    InlaySurface* surface = nullptr;
    bool windowed = false;

    bool init(const BenchOptions& opt, uint32_t w, uint32_t h) noexcept {
        windowed = opt.windowed;
        if (windowed) {
            window = SDL_CreateWindow("Inlay Bench", static_cast<int>(w), static_cast<int>(h),
                                      SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
            if (!window) return false;
        }
        EtchContextDesc cd = etch_context_desc_default();
        cd.window = window;
        cd.headless = !windowed;
        cd.gpu_driver = opt.renderer;
        ctx = etch_create_context(&cd);
        if (!ctx) {
            if (window) { SDL_DestroyWindow(window); window = nullptr; }
            return false;
        }
        const EtchTheme dark = etch_theme_dark();
        etch_set_theme(&dark, ctx);
        InlaySurfaceDesc sd = inlay_surface_desc_default();
        surface = inlay_surface_create(ctx, &sd);
        if (!surface) {
            etch_destroy_context(ctx); ctx = nullptr;
            if (window) { SDL_DestroyWindow(window); window = nullptr; }
            return false;
        }
        return true;
    }

    bool load_script(const char* name, const char* script, size_t len) noexcept {
        if (!inlay_surface_set_script(surface, EtchStr{script, static_cast<uint32_t>(len), false})) {
            const EtchStr err = inlay_surface_error(surface);
            std::fprintf(stderr, "[%s] inlay_surface_set_script failed: %.*s\n",
                         name, static_cast<int>(err.length), err.chars ? err.chars : "");
            return false;
        }
        return true;
    }

    void begin(uint32_t w, uint32_t h) noexcept {
        if (windowed) {
            EtchWindowFrameDesc wfd = etch_window_frame_desc_default();
            wfd.dt = 1.0f / 60.0f;
            etch_begin_window_frame(ctx, window, &wfd);
        } else {
            EtchFrameDesc fd = etch_frame_desc_default();
            fd.viewport_w = w;
            fd.viewport_h = h;
            fd.dt_seconds = 1.0f / 60.0f;
            etch_begin_frame(ctx, &fd);
        }
    }

    void end() noexcept {
        if (windowed) {
            etch_end_window_frame(ctx);
        } else {
            etch_end_frame(ctx);
        }
    }

    bool render(uint32_t w, uint32_t h) noexcept {
        const EtchTheme th = etch_get_theme(ctx);
        if (windowed) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) etch_process_event(ctx, &ev);
            return etch_render_window(ctx, th.bg_canvas, window) == ETCH_WINDOW_RENDER_SUBMITTED;
        }
        EtchReadPixelsDesc rd = etch_read_pixels_desc_default();
        rd.frame_width = w;
        rd.frame_height = h;
        rd.width = 1u;
        rd.height = 1u;
        rd.clear_color = th.bg_canvas;
        rd.receive = discard_pixels;
        return etch_render_headless_pixels(ctx, &rd);
    }

    void maybe_dump(const BenchOptions& opt, const char* name, uint32_t w, uint32_t h) noexcept {
        if (!opt.dump_dir || windowed) return;
        char path[512];
        std::snprintf(path, sizeof(path), "%s/inlay_%s.png", opt.dump_dir, name);
        (void)etch_render_headless_png(ctx, w, h, path, etch_get_theme(ctx).bg_canvas);
    }

    void view(float w = 0.0f, float h = 0.0f) noexcept {
        InlaySurfaceViewDesc vd = inlay_surface_view_desc_default();
        vd.id = etch_id("inlay-bench-surface");
        vd.width_px = w;
        vd.height_px = h;
        inlay_surface_view(surface, &vd);
    }

    static uint32_t find_eid_rec(const InlayUiNode* nodes, uint32_t count, uint32_t idx,
                                 uint32_t parent_eid, uint32_t target_id) noexcept {
        if (idx >= count) return 0u;
        const uint32_t eid = etch_id_index(parent_eid, nodes[idx].id);
        if (nodes[idx].id == target_id) return eid;
        for (uint32_t c = nodes[idx].first_child; c < count; c = nodes[c].next_sibling) {
            if (const uint32_t found = find_eid_rec(nodes, count, c, eid, target_id)) return found;
        }
        return 0u;
    }

    uint32_t find_surface_eid(const char* name) const noexcept {
        uint32_t count = 0u;
        const InlayUiNode* nodes = inlay_surface_nodes(surface, &count);
        if (!nodes || count == 0u) return 0u;
        return find_eid_rec(nodes, count, 0u, etch_id("inlay-bench-surface"), etch_id(name));
    }

    bool check_rendered_ok(const char* name, const SceneMetrics& m) const noexcept {
        const InlaySurfaceStats st = inlay_surface_stats(surface);
        if (st.has_error || st.node_count == 0u || m.draw_calls == 0u) {
            const EtchStr err = inlay_surface_error(surface);
            std::fprintf(stderr, "[%s] invalid render: has_error=%d nodes=%u dc=%u err=%.*s\n",
                         name, st.has_error ? 1 : 0, st.node_count, m.draw_calls,
                         static_cast<int>(err.length), err.chars ? err.chars : "");
            return false;
        }
        return true;
    }

    void shutdown() noexcept {
        if (surface) { inlay_surface_destroy(surface); surface = nullptr; }
        if (ctx) { etch_destroy_context(ctx); ctx = nullptr; }
        if (window) { SDL_DestroyWindow(window); window = nullptr; }
    }
};

struct FrameSamples {
    double* build_ms = nullptr;
    double* wall_ms = nullptr;
    double* layout_us = nullptr;
    uint32_t cap = 0u;
    uint32_t count = 0u;

    bool init(uint32_t n) noexcept {
        cap = n; count = 0u;
        build_ms = static_cast<double*>(std::calloc(n, sizeof(double)));
        wall_ms = static_cast<double*>(std::calloc(n, sizeof(double)));
        layout_us = static_cast<double*>(std::calloc(n, sizeof(double)));
        return build_ms && wall_ms && layout_us;
    }
    void free_all() noexcept {
        std::free(build_ms); std::free(wall_ms); std::free(layout_us);
        *this = {};
    }
    void push(double b, double w, double lay) noexcept {
        if (count >= cap) return;
        build_ms[count] = b; wall_ms[count] = w; layout_us[count] = lay;
        ++count;
    }
    void summarize(SceneMetrics* out) noexcept {
        if (count == 0u) return;
        std::sort(build_ms, build_ms + count);
        std::sort(wall_ms, wall_ms + count);
        std::sort(layout_us, layout_us + count);
        out->build_p50_ms = percentile_sorted(build_ms, count, 0.50);
        out->wall_p50_ms = percentile_sorted(wall_ms, count, 0.50);
        out->wall_p99_ms = percentile_sorted(wall_ms, count, 0.99);
        out->layout_p50_us = percentile_sorted(layout_us, count, 0.50);
    }
};

void sample_trace_and_mem(EtchContext* ctx, InlaySurface* s, double* out_layout_us, SceneMetrics* m) noexcept {
    EtchFrameTraceSample tr = {};
    const uint32_t n = etch_trace_sample_count(ctx);
    if (n > 0u && etch_trace_get_sample(ctx, n - 1u, &tr)) {
        m->draw_calls = tr.ui_draw_calls;
        m->prim_count = tr.prim_count;
        const double vram = static_cast<double>(tr.estimated_vram_bytes) / (1024.0 * 1024.0);
        if (vram > m->vram_mb) m->vram_mb = vram;
        if (out_layout_us) *out_layout_us = tr.layout_us;
    } else if (out_layout_us) {
        *out_layout_us = 0.0;
    }
    const InlaySurfaceStats st = inlay_surface_stats(s);
    m->node_count = st.node_count;
    double ws = 0.0, commit = 0.0;
    os_process_memory_mb(&ws, &commit);
    if (ws > m->peak_ws_mb) m->peak_ws_mb = ws;
}

// ============================================================================
// Scene 1: resting_tsx (Counter + 3 buttons + 60 idle frames verify 0 JS ticks)
// ============================================================================
SceneMetrics run_resting_tsx(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "resting_tsx";
    m.frames = 60u;

    static constexpr const char kScript[] = R"TSX(
function render() {
  const [n, setN] = useState(0);
  return <Col width={800} height={600} align="center" justify="center" gap={18} padding={32}>
    <Text fontSize={42} bold>{String(n)}</Text>
    <Row gap={12}>
      <Button width={120} onClick={() => setN(n - 1)}>Decrement</Button>
      <Button variant="primary" width={120} onClick={() => setN(n + 1)}>Increment</Button>
      <Button variant="ghost" width={100} onClick={() => setN(0)}>Reset</Button>
    </Row>
  </Col>;
}
)TSX";

    BenchHost host = {};
    const double t0 = now_ms();
    if (!host.init(opt, 800u, 600u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    etch_set_trace_enabled(host.ctx, true);

    host.begin(800u, 600u);
    host.view();
    host.end();
    m.ok &= host.render(800u, 600u);
    m.startup_ms = now_ms() - t0;
    host.maybe_dump(opt, "resting_tsx", 800u, 600u);

    const uint64_t ticks0 = inlay_surface_stats(host.surface).js_ticks;
    FrameSamples samples = {};
    if (!samples.init(60u)) { host.shutdown(); m.ok = false; return m; }
    const double cpu0 = os_process_cpu_ms();
    for (uint32_t f = 0u; f < 60u; ++f) {
        const double ft0 = now_ms();
        host.begin(800u, 600u);
        host.view();
        host.end();
        const double b = now_ms() - ft0;
        m.ok &= host.render(800u, 600u);
        const double w = now_ms() - ft0;
        double lay = 0.0;
        sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
        samples.push(b, w, lay);
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu0) / 60.0;
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks0;
    m.ok &= (m.js_ticks_delta == 0u);
    m.ok &= host.check_rendered_ok(m.name, m);
    samples.summarize(&m);
    samples.free_all();

    const double it0 = now_ms();
    const double ic0 = os_process_cpu_ms();
    while ((now_ms() - it0) < 1000.0) SDL_Delay(50);
    m.idle_cpu_pct = ((os_process_cpu_ms() - ic0) / (now_ms() - it0)) * 100.0;

    host.shutdown();
    return m;
}

// ============================================================================
// Scene 2: list_100k_model (InlayModel-backed 100K VirtualList — 0 JS per scroll!)
// ============================================================================
struct LogModelState {
    char label_buf[64];
    char detail_buf[96];
    char badge_buf[16];
};

bool read_log_row(uint32_t idx, InlayModelRow* out, void* ud) {
    static constexpr const char* kLvls[4] = {"INFO", "WARN", "DEBUG", "ERROR"};
    static constexpr const char* kTopics[4] = {
        "scheduler: flushed render batch with zero heap allocs",
        "gpu.pipeline: reused persistent ring slice for quads",
        "text.harfbuzz: shaped cluster run hit glyph atlas",
        "layout.flex: resolved constraint pass across tree",
    };
    auto* st = static_cast<LogModelState*>(ud);
    const int n1 = std::snprintf(st->label_buf, sizeof(st->label_buf), "%02u:%02u:%02u.%03u #%06u",
                                 (idx / 3600u) % 24u, (idx / 60u) % 60u, idx % 60u, idx % 1000u, idx);
    const int n2 = std::snprintf(st->detail_buf, sizeof(st->detail_buf), "%s", kTopics[idx & 3u]);
    const int n3 = std::snprintf(st->badge_buf, sizeof(st->badge_buf), "%s", kLvls[idx & 3u]);
    *out = {};
    out->row_id = static_cast<uint64_t>(idx) + 1u;
    out->label = EtchStr{st->label_buf, static_cast<uint32_t>(n1 > 0 ? n1 : 0), false};
    out->detail = EtchStr{st->detail_buf, static_cast<uint32_t>(n2 > 0 ? n2 : 0), false};
    out->badge = EtchStr{st->badge_buf, static_cast<uint32_t>(n3 > 0 ? n3 : 0), false};
    return true;
}

SceneMetrics run_list_100k_model(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "list_100k_model";
    m.frames = opt.frames;

    static constexpr const char kScript[] = R"TSX(
function render() {
  return <Col width={1000} height={700} padding={12}>
    <VirtualList id="logs" model="logs" width={976} height={676} itemHeight={46} overscan={2} />
  </Col>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1000u, 700u)) { m.ok = false; return m; }
    LogModelState model_state = {};
    InlayModel* model = inlay_model_create(read_log_row, &model_state);
    inlay_model_bind_context(model, host.ctx);
    inlay_model_set_count(model, 100000u);
    inlay_surface_bind_model(host.surface, ETCH_STR_LIT("logs"), model);
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        inlay_model_destroy(model); host.shutdown(); m.ok = false; return m;
    }

    FrameSamples samples = {};
    if (!samples.init(opt.frames)) { inlay_model_destroy(model); host.shutdown(); m.ok = false; return m; }

    host.begin(1000u, 700u);
    host.view();
    host.end();
    m.ok &= host.render(1000u, 700u);
    const uint32_t vlist_id = host.find_surface_eid("logs");
    if (!vlist_id) {
        std::fprintf(stderr, "[%s] failed to resolve VirtualList Etch ID\n", m.name);
        m.ok = false;
    }

    double scroll_y = 0.0;
    double cpu_start = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + opt.frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        const double t0 = now_ms();
        host.begin(1000u, 700u);
        if (vlist_id) etch_set_virtual_list_scroll_offset(vlist_id, scroll_y, true);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1000u, 700u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            samples.push(b, w, lay);
        }
        scroll_y += 8.0;
    }
    const double actual_scroll = vlist_id ? etch_virtual_list_scroll_offset(vlist_id) : 0.0;
    if (actual_scroll < static_cast<double>(opt.frames) * 4.0) {
        std::fprintf(stderr, "[%s] VirtualList did not scroll (offset=%.1f)\n", m.name, actual_scroll);
        m.ok = false;
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(opt.frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "list_100k_model", 1000u, 700u);
    samples.summarize(&m);
    samples.free_all();
    inlay_surface_bind_model(host.surface, ETCH_STR_LIT("logs"), nullptr);
    inlay_model_destroy(model);
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 3: list_100k_tsx_js (Pure TSX VirtualList with JS renderItem callback)
// ============================================================================
SceneMetrics run_list_100k_tsx_js(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "list_100k_tsx_js";
    m.frames = opt.frames;

    static constexpr const char kScript[] = R"TSX(
const LVLS = ['INFO ', 'WARN ', 'DEBUG', 'ERROR'];
const TOPICS = [
  'scheduler: flushed render batch with zero heap allocs',
  'gpu.pipeline: reused persistent ring slice for quads',
  'text.harfbuzz: shaped cluster run hit glyph atlas',
  'layout.flex: resolved constraint pass across tree',
];
function render() {
  return <Col width={1000} height={700} padding={12}>
    <VirtualList id="logs" width={976} height={676} count={100000} itemHeight={26} overscan={2}
      renderItem={i => (
        <Row width={960} height={26} align="center" gap={12} paddingX={10}>
          <Text cls="text-xs font-mono text-muted">{'00:12:' + String(i % 60).padStart(2, '0') + '.' + String(i % 1000).padStart(3, '0')}</Text>
          <Text cls="text-xs font-bold text-accent">{LVLS[i & 3]}</Text>
          <Text cls="text-xs">{'#' + i + ' ' + TOPICS[i & 3]}</Text>
        </Row>
      )} />
  </Col>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1000u, 700u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    FrameSamples samples = {};
    if (!samples.init(opt.frames)) { host.shutdown(); m.ok = false; return m; }

    host.begin(1000u, 700u);
    host.view();
    host.end();
    m.ok &= host.render(1000u, 700u);
    const uint32_t vlist_id = host.find_surface_eid("logs");
    if (!vlist_id) {
        std::fprintf(stderr, "[%s] failed to resolve VirtualList Etch ID\n", m.name);
        m.ok = false;
    }

    double scroll_y = 0.0;
    double cpu_start = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + opt.frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        const double t0 = now_ms();
        host.begin(1000u, 700u);
        if (vlist_id) etch_set_virtual_list_scroll_offset(vlist_id, scroll_y, true);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1000u, 700u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            samples.push(b, w, lay);
        }
        scroll_y += 8.0;
    }
    const double actual_scroll = vlist_id ? etch_virtual_list_scroll_offset(vlist_id) : 0.0;
    if (actual_scroll < static_cast<double>(opt.frames) * 4.0) {
        std::fprintf(stderr, "[%s] VirtualList did not scroll (offset=%.1f)\n", m.name, actual_scroll);
        m.ok = false;
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(opt.frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "list_100k_tsx_js", 1000u, 700u);
    samples.summarize(&m);
    samples.free_all();
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 4A: dashboard_600_tsx (Full VDOM rebuild of 600 cells every frame)
// ============================================================================
SceneMetrics run_dashboard_600_tsx(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "dashboard_600_tsx";
    const uint32_t run_frames = (opt.frames > 120u) ? 120u : opt.frames;
    m.frames = run_frames;

    static constexpr const char kScript[] = R"TSX(
const IDX = Array.from({length: 600}, (_, i) => i);
function render(state) {
  const tick = (state && state.tick) ? state.tick : 0;
  return <Box width={1280} height={800} padding={8} gap={3} gridCols={20}>
    {IDX.map(c => {
      const v = (c * 37 + tick * 13) % 10000;
      return <Box key={c} height={22} align="center" justify="center" radius={3}
        bg={v >= 5000 ? '#1c4638' : '#3a1e2a'}>
        <Text cls="text-xs font-mono">{String(v).padStart(4, '0')}</Text>
      </Box>;
    })}
  </Box>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1280u, 800u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    FrameSamples samples = {};
    if (!samples.init(run_frames)) { host.shutdown(); m.ok = false; return m; }

    double cpu_start = 0.0;
    double js_tick_sum = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + run_frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        char json_buf[48];
        const int jn = std::snprintf(json_buf, sizeof(json_buf), "{\"tick\":%u}", f + 1u);
        const double t0 = now_ms();
        inlay_surface_set_state_json(host.surface, EtchStr{json_buf, static_cast<uint32_t>(jn > 0 ? jn : 0), false});
        host.begin(1280u, 800u);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1280u, 800u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            js_tick_sum += inlay_surface_stats(host.surface).last_tick_ms;
            samples.push(b, w, lay);
        }
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(run_frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.js_tick_ms_avg = js_tick_sum / static_cast<double>(run_frames);
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "dashboard_600_tsx", 1280u, 800u);
    samples.summarize(&m);
    samples.free_all();
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 4B: dashboard_600_sig (Fine-grained Inlay Signals: bindText + bindBg,
// updating all 600 cells in-place with ZERO VDOM rebuild!)
// ============================================================================
SceneMetrics run_dashboard_600_sig(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "dashboard_600_sig";
    const uint32_t run_frames = (opt.frames > 120u) ? 120u : opt.frames;
    m.frames = run_frames;

    static constexpr const char kScript[] = R"TSX(
const IDX = Array.from({length: 600}, (_, i) => i);
const tickSig = createSignal(0);
function onEvent(name, payload) {
  if (name === 'tick') tickSig.set(payload | 0);
}
function render() {
  return <Box width={1280} height={800} padding={8} gap={3} gridCols={20}>
    {IDX.map(c => (
      <Box key={c} height={22} align="center" justify="center" radius={3}
        bindBg={() => (((c * 37 + tickSig.get() * 13) % 10000) >= 5000 ? '#1c4638' : '#3a1e2a')}>
        <Text cls="text-xs font-mono"
          bindText={() => String((c * 37 + tickSig.get() * 13) % 10000).padStart(4, '0')} />
      </Box>
    ))}
  </Box>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1280u, 800u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    FrameSamples samples = {};
    if (!samples.init(run_frames)) { host.shutdown(); m.ok = false; return m; }

    double cpu_start = 0.0;
    double js_tick_sum = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + run_frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        char payload[24];
        const int pn = std::snprintf(payload, sizeof(payload), "%u", f + 1u);
        const double t0 = now_ms();
        inlay_surface_dispatch(host.surface, ETCH_STR_LIT("tick"),
                               EtchStr{payload, static_cast<uint32_t>(pn > 0 ? pn : 0), false});
        host.begin(1280u, 800u);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1280u, 800u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            js_tick_sum += inlay_surface_stats(host.surface).last_tick_ms;
            samples.push(b, w, lay);
        }
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(run_frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.js_tick_ms_avg = js_tick_sum / static_cast<double>(run_frames);
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "dashboard_600_sig", 1280u, 800u);
    samples.summarize(&m);
    samples.free_all();
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 4C: dashboard_600_map (Direct-projected Inlay Signals: tickSig.map(t => ...)
// — C++ loops the signal's bound fields directly with zero JS observer graph!)
// ============================================================================
SceneMetrics run_dashboard_600_map(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "dashboard_600_map";
    const uint32_t run_frames = (opt.frames > 120u) ? 120u : opt.frames;
    m.frames = run_frames;

    static constexpr const char kScript[] = R"TSX(
const IDX = Array.from({length: 600}, (_, i) => i);
const tickSig = createSignal(0);
function onEvent(name, payload) {
  if (name === 'tick') tickSig.set(payload | 0);
}
function render() {
  return <Box width={1280} height={800} padding={8} gap={3} gridCols={20}>
    {IDX.map(c => (
      <Box key={c} height={22} align="center" justify="center" radius={3}
        bindBg={tickSig.map(t => (((c * 37 + t * 13) % 10000) >= 5000 ? '#1c4638' : '#3a1e2a'))}>
        <Text cls="text-xs font-mono"
          bindText={tickSig.map(t => ((c * 37 + t * 13) % 10000))} />
      </Box>
    ))}
  </Box>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1280u, 800u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    FrameSamples samples = {};
    if (!samples.init(run_frames)) { host.shutdown(); m.ok = false; return m; }

    double cpu_start = 0.0;
    double js_tick_sum = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + run_frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        char pbuf[24];
        const int pn = std::snprintf(pbuf, sizeof(pbuf), "%u", f + 1u);
        const double t0 = now_ms();
        inlay_surface_dispatch(host.surface, ETCH_STR_LIT("tick"),
                               EtchStr{pbuf, static_cast<uint32_t>(pn > 0 ? pn : 0), false});
        host.begin(1280u, 800u);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1280u, 800u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            js_tick_sum += inlay_surface_stats(host.surface).last_tick_ms;
            samples.push(b, w, lay);
        }
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(run_frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.js_tick_ms_avg = js_tick_sum / static_cast<double>(run_frames);
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "dashboard_600_map", 1280u, 800u);
    samples.summarize(&m);
    samples.free_all();
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 5: doc_resize_20k_tsx (40 paragraphs, ~20,000 chars, width changes
// every frame — 0 JS re-execution during resize!)
// ============================================================================
SceneMetrics run_doc_resize_20k_tsx(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "doc_resize_20k_tsx";
    m.frames = opt.frames;

    static constexpr const char kScript[] = R"TSX(
const SEEDS = [
  'Modern GPU user interfaces balance subpixel text sharpness with predictable frame budgets. When a user drags a window border smoothly across a high-refresh display, every paragraph in view must re-break line clusters without stalling the main thread or thrashing the glyph atlas cache. Deterministic arena allocators eliminate per-frame heap churn so tail latencies remain flat even under sustained resize sweeps across wide and narrow viewports. ',
  'Immediate-mode ergonomics paired with retained layout caching let application authors write straightforward C++ or TSX trees without hand-tuning invalidation graphs. By separating shaping, line breaking, and instance submission into compact POD structures, the engine streams thousands of text runs into a handful of coalesced draw calls while keeping resident memory tight and shader register pressure minimal across D3D12, Vulkan, and Metal. ',
  'Typography readability depends on consistent baseline alignment, optical weight selection, and polarity-aware stem darkening on standard-DPI panels. Continuous quadratic Bezier evaluation handles zoomed headings and vector icons cleanly without snapping glyph strokes during spring animations, whereas hinted single-channel coverage atlases keep dense prose paragraphs crisp at body sizes from eleven to sixteen logical pixels. ',
  'Accessibility trees, IME composition windows, bidirectional cursor navigation, and cross-block text selection must share the exact same geometry produced during the layout pass. Maintaining a single source of truth prevents drift between painted glyphs, pointer hitboxes, and platform screen readers, ensuring that resizing a document never breaks caret placement or selection rectangles for either left-to-right or right-to-left scripts. ',
  'Production desktop workbenches combine long-form technical documentation, multi-cursor code editors, terminal emulators, and sandboxed interactive cards inside one unified window. Measuring cold startup, resting power draw, virtualized list scrolling, high-frequency telemetry grids, and continuous prose reflow gives an honest picture of real-world responsiveness rather than synthetic micro-benchmarks that ignore GPU submission and memory residency. ',
];
const PARAS = Array.from({length: 40}, (_, i) => '[' + String(i + 1).padStart(2, '0') + '] ' + SEEDS[i % 5]);
function render() {
  return <Scroll cls="w-full h-full p-4">
    <Col cls="w-full gap-3">
      {PARAS.map((p, i) => <Text key={i} cls="text-sm">{p}</Text>)}
    </Col>
  </Scroll>;
}
)TSX";

    BenchHost host = {};
    if (!host.init(opt, 1000u, 800u)) { m.ok = false; return m; }
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        host.shutdown(); m.ok = false; return m;
    }
    FrameSamples samples = {};
    if (!samples.init(opt.frames)) { host.shutdown(); m.ok = false; return m; }

    double cpu_start = 0.0;
    uint64_t ticks_start = 0u;
    const uint32_t total = opt.warmup + opt.frames;
    for (uint32_t f = 0u; f < total; ++f) {
        if (f == opt.warmup) {
            etch_trace_clear(host.ctx);
            etch_set_trace_enabled(host.ctx, true);
            cpu_start = os_process_cpu_ms();
            ticks_start = inlay_surface_stats(host.surface).js_ticks;
        }
        const float phase = static_cast<float>(f % 100u) / 100.0f;
        const float tri = (phase < 0.5f) ? (phase * 2.0f) : ((1.0f - phase) * 2.0f);
        const float col_w = 420.0f + tri * 500.0f;

        const double t0 = now_ms();
        host.begin(1000u, 800u);
        host.view(col_w, 800.0f);
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1000u, 800u);
        const double w = now_ms() - t0;
        if (f >= opt.warmup) {
            double lay = 0.0;
            sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
            samples.push(b, w, lay);
        }
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu_start) / static_cast<double>(opt.frames);
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks_start;
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "doc_resize_20k_tsx", 1000u, 800u);
    samples.summarize(&m);
    samples.free_all();
    host.shutdown();
    return m;
}

// ============================================================================
// Scene 6: list_1m_model (InlayModel 1,000,000 rows sort + render from TSX)
// ============================================================================
struct OrderItem {
    uint32_t id;
    uint32_t cents;
    uint8_t status;
};

struct OrderModelCtx {
    OrderItem* items;
    char lbuf[48];
    char dbuf[48];
    char bbuf[16];
};

int cmp_item_asc(const void* a, const void* b) {
    const auto* oa = static_cast<const OrderItem*>(a);
    const auto* ob = static_cast<const OrderItem*>(b);
    return (oa->cents < ob->cents) ? -1 : (oa->cents > ob->cents ? 1 : (oa->id < ob->id ? -1 : 1));
}
int cmp_item_desc(const void* a, const void* b) { return -cmp_item_asc(a, b); }

bool read_order_row(uint32_t idx, InlayModelRow* out, void* ud) {
    static constexpr const char* kSt[4] = {"Paid", "Pending", "Shipped", "Refunded"};
    auto* c = static_cast<OrderModelCtx*>(ud);
    const OrderItem& it = c->items[idx];
    const int n1 = std::snprintf(c->lbuf, sizeof(c->lbuf), "ORD-%07u", it.id);
    const int n2 = std::snprintf(c->dbuf, sizeof(c->dbuf), "$%u.%02u", it.cents / 100u, it.cents % 100u);
    const int n3 = std::snprintf(c->bbuf, sizeof(c->bbuf), "%s", kSt[it.status & 3u]);
    *out = {};
    out->row_id = static_cast<uint64_t>(it.id);
    out->label = EtchStr{c->lbuf, static_cast<uint32_t>(n1 > 0 ? n1 : 0), false};
    out->detail = EtchStr{c->dbuf, static_cast<uint32_t>(n2 > 0 ? n2 : 0), false};
    out->badge = EtchStr{c->bbuf, static_cast<uint32_t>(n3 > 0 ? n3 : 0), false};
    return true;
}

SceneMetrics run_list_1m_model(const BenchOptions& opt) noexcept {
    SceneMetrics m = {};
    m.name = "list_1m_model";
    m.frames = 60u;

    constexpr uint32_t kRows = 1000000u;
    auto* items = static_cast<OrderItem*>(std::malloc(sizeof(OrderItem) * kRows));
    if (!items) { m.ok = false; return m; }
    uint32_t rng = 0xCAFEBABEu;
    for (uint32_t i = 0u; i < kRows; ++i) {
        rng = rng * 1664525u + 1013904223u;
        items[i] = {i + 1u, 500u + (rng % 950000u), static_cast<uint8_t>((rng >> 24) & 3u)};
    }

    static constexpr const char kScript[] = R"TSX(
function render() {
  return <Col width={1280} height={800} padding={12}>
    <VirtualList id="orders" model="orders" width={1256} height={776} itemHeight={46} overscan={2} />
  </Col>;
}
)TSX";

    BenchHost host = {};
    const double st0 = now_ms();
    if (!host.init(opt, 1280u, 800u)) { std::free(items); m.ok = false; return m; }
    OrderModelCtx mctx = {items, {}, {}, {}};
    InlayModel* model = inlay_model_create(read_order_row, &mctx);
    inlay_model_bind_context(model, host.ctx);
    inlay_model_set_count(model, kRows);
    inlay_surface_bind_model(host.surface, ETCH_STR_LIT("orders"), model);
    if (!host.load_script(m.name, kScript, sizeof(kScript) - 1u)) {
        inlay_model_destroy(model); host.shutdown(); std::free(items); m.ok = false; return m;
    }

    host.begin(1280u, 800u);
    host.view();
    host.end();
    m.ok &= host.render(1280u, 800u);
    m.startup_ms = now_ms() - st0;

    double sort_ms[5] = {};
    for (uint32_t s = 0u; s < 5u; ++s) {
        const double t0 = now_ms();
        std::qsort(items, kRows, sizeof(OrderItem), (s & 1u) ? cmp_item_desc : cmp_item_asc);
        inlay_model_notify_change(model, 0u, kRows);
        host.begin(1280u, 800u);
        host.view();
        host.end();
        m.ok &= host.render(1280u, 800u);
        sort_ms[s] = now_ms() - t0;
    }
    std::sort(sort_ms, sort_ms + 5);
    m.sort_p50_ms = sort_ms[2];

    const uint32_t vlist_id = host.find_surface_eid("orders");
    if (!vlist_id) {
        std::fprintf(stderr, "[%s] failed to resolve VirtualList Etch ID\n", m.name);
        m.ok = false;
    }
    FrameSamples samples = {};
    if (!samples.init(60u)) { inlay_model_destroy(model); host.shutdown(); std::free(items); m.ok = false; return m; }
    etch_trace_clear(host.ctx);
    etch_set_trace_enabled(host.ctx, true);
    const double cpu0 = os_process_cpu_ms();
    const uint64_t ticks0 = inlay_surface_stats(host.surface).js_ticks;
    for (uint32_t f = 0u; f < 60u; ++f) {
        const double t0 = now_ms();
        host.begin(1280u, 800u);
        if (vlist_id) etch_set_virtual_list_scroll_offset(vlist_id, static_cast<double>(f) * 12.0, true);
        host.view();
        host.end();
        const double b = now_ms() - t0;
        m.ok &= host.render(1280u, 800u);
        const double w = now_ms() - t0;
        double lay = 0.0;
        sample_trace_and_mem(host.ctx, host.surface, &lay, &m);
        samples.push(b, w, lay);
    }
    const double actual_scroll = vlist_id ? etch_virtual_list_scroll_offset(vlist_id) : 0.0;
    if (actual_scroll < 400.0) {
        std::fprintf(stderr, "[%s] VirtualList did not scroll (offset=%.1f)\n", m.name, actual_scroll);
        m.ok = false;
    }
    m.cpu_ms_per_frame = (os_process_cpu_ms() - cpu0) / 60.0;
    m.js_ticks_delta = inlay_surface_stats(host.surface).js_ticks - ticks0;
    m.ok &= host.check_rendered_ok(m.name, m);
    host.maybe_dump(opt, "list_1m_model", 1280u, 800u);
    samples.summarize(&m);
    samples.free_all();

    inlay_surface_bind_model(host.surface, ETCH_STR_LIT("orders"), nullptr);
    inlay_model_destroy(model);
    host.shutdown();
    std::free(items);
    return m;
}

void print_table(const SceneMetrics* list, uint32_t count, const BenchOptions& opt) noexcept {
    std::printf("\nInlay " INLAY_VERSION_STRING " (Etch " ETCH_VERSION_STRING ") TSX Benchmark (%s, renderer=%s)\n",
                opt.windowed ? "windowed" : "headless-gpu",
                opt.renderer ? opt.renderer : "default");
    std::printf("%-20s %8s %8s %8s %8s %8s %7s %5s %6s %7s %7s %s\n",
                "Scene", "CPU/f", "Build50", "Wall50", "Wall99", "Lay(us)",
                "JSTicks", "DC", "Prims", "WS(MB)", "VR(MB)", "Extra");
    std::printf("-----------------------------------------------------------------------------------------------------------------------\n");
    for (uint32_t i = 0u; i < count; ++i) {
        const SceneMetrics& m = list[i];
        char extra[64] = "-";
        if (std::strcmp(m.name, "resting_tsx") == 0) {
            std::snprintf(extra, sizeof(extra), "start=%.1fms idle=%.2f%%", m.startup_ms, m.idle_cpu_pct);
        } else if (std::strcmp(m.name, "dashboard_600_tsx") == 0 || std::strcmp(m.name, "dashboard_600_sig") == 0) {
            std::snprintf(extra, sizeof(extra), "jsAvg=%.2fms nodes=%u", m.js_tick_ms_avg, m.node_count);
        } else if (std::strcmp(m.name, "list_1m_model") == 0) {
            std::snprintf(extra, sizeof(extra), "sort1M=%.1fms", m.sort_p50_ms);
        }
        std::printf("%-20s %7.2fms %7.2fms %7.2fms %7.2fms %8.0f %7llu %5u %6u %7.1f %7.1f %s\n",
                    m.name, m.cpu_ms_per_frame, m.build_p50_ms, m.wall_p50_ms, m.wall_p99_ms,
                    m.layout_p50_us, static_cast<unsigned long long>(m.js_ticks_delta),
                    m.draw_calls, m.prim_count, m.peak_ws_mb, m.vram_mb, extra);
    }
}

void print_json(const SceneMetrics* list, uint32_t count, const BenchOptions& opt) noexcept {
    std::printf("{\"framework\":\"inlay\",\"version\":\"" INLAY_VERSION_STRING "\",\"etch_version\":\"" ETCH_VERSION_STRING "\","
                "\"mode\":\"%s\",\"renderer\":\"%s\",\"scenes\":[",
                opt.windowed ? "windowed" : "headless-gpu",
                opt.renderer ? opt.renderer : "default");
    for (uint32_t i = 0u; i < count; ++i) {
        const SceneMetrics& m = list[i];
        if (i > 0u) std::printf(",");
        std::printf("{\"name\":\"%s\",\"ok\":%s,\"frames\":%u,\"startup_ms\":%.3f,\"cpu_ms_per_frame\":%.3f,"
                    "\"build_p50_ms\":%.3f,\"wall_p50_ms\":%.3f,\"wall_p99_ms\":%.3f,\"layout_p50_us\":%.1f,"
                    "\"js_ticks_delta\":%llu,\"js_tick_ms_avg\":%.3f,\"sort_p50_ms\":%.3f,\"idle_cpu_pct\":%.3f,"
                    "\"draw_calls\":%u,\"prim_count\":%u,\"node_count\":%u,\"peak_ws_mb\":%.2f,\"vram_mb\":%.2f}",
                    m.name, m.ok ? "true" : "false", m.frames, m.startup_ms, m.cpu_ms_per_frame,
                    m.build_p50_ms, m.wall_p50_ms, m.wall_p99_ms, m.layout_p50_us,
                    static_cast<unsigned long long>(m.js_ticks_delta), m.js_tick_ms_avg,
                    m.sort_p50_ms, m.idle_cpu_pct, m.draw_calls, m.prim_count, m.node_count, m.peak_ws_mb, m.vram_mb);
    }
    std::printf("]}\n");
}

} // namespace

int main(int argc, char** argv) {
    BenchOptions opt = {};
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--scene") == 0 && (i + 1) < argc) {
            opt.scene = argv[++i];
        } else if (std::strcmp(argv[i], "--renderer") == 0 && (i + 1) < argc) {
            opt.renderer = argv[++i];
            if (std::strcmp(opt.renderer, "d3d12") == 0) opt.renderer = "direct3d12";
        } else if (std::strcmp(argv[i], "--dump-dir") == 0 && (i + 1) < argc) {
            opt.dump_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            const int v = std::atoi(argv[++i]);
            if (v > 0) opt.frames = static_cast<uint32_t>(v);
        } else if (std::strcmp(argv[i], "--warmup") == 0 && (i + 1) < argc) {
            const int v = std::atoi(argv[++i]);
            if (v >= 0) opt.warmup = static_cast<uint32_t>(v);
        } else if (std::strcmp(argv[i], "--windowed") == 0) {
            opt.windowed = true;
        } else if (std::strcmp(argv[i], "--json") == 0) {
            opt.json = true;
        } else if (std::strcmp(argv[i], "--profile-startup") == 0) {
            opt.profile_startup = true;
        }
    }

    auto log_step = [&](const char* label, double t_start, double* prev_t) noexcept {
        if (!opt.profile_startup) return;
        const double now = now_ms();
        double ws = 0.0, commit = 0.0;
        os_process_memory_mb(&ws, &commit);
        std::printf("[startup] %-24s +%6.1fms (total %6.1fms) | WS=%5.1fMB Commit=%5.1fMB\n",
                    label, now - *prev_t, now - t_start, ws, commit);
        *prev_t = now;
    };
    const double proc_t0 = now_ms();
    double prev_t = proc_t0;
    log_step("process_entry", proc_t0, &prev_t);

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    log_step("SDL_Init(VIDEO|EVENTS)", proc_t0, &prev_t);

    if (opt.profile_startup) {
        static constexpr const char kProfileTsx[] = R"TSX(
function render() {
  const [n, setN] = useState(0);
  return <Col width={800} height={600} align="center" justify="center" gap={18} padding={32}>
    <Text fontSize={42} bold>{String(n)}</Text>
    <Row gap={12}>
      <Button width={120} onClick={() => setN(n - 1)}>Decrement</Button>
      <Button variant="primary" width={120} onClick={() => setN(n + 1)}>Increment</Button>
      <Button variant="ghost" width={100} onClick={() => setN(0)}>Reset</Button>
    </Row>
  </Col>;
}
)TSX";
        EtchContextDesc cd = etch_context_desc_default();
        cd.headless = true;
        cd.gpu_driver = opt.renderer;
        EtchContext* ctx = etch_create_context(&cd);
        log_step("etch_create_context", proc_t0, &prev_t);
        const EtchTheme dark = etch_theme_dark();
        etch_set_theme(&dark, ctx);
        InlaySurfaceDesc sd = inlay_surface_desc_default();
        InlaySurface* s = inlay_surface_create(ctx, &sd);
        log_step("inlay_surface_create", proc_t0, &prev_t);
        (void)inlay_surface_set_script(s, EtchStr{kProfileTsx, static_cast<uint32_t>(sizeof(kProfileTsx) - 1u), true});
        log_step("inlay_set_script(TSX)", proc_t0, &prev_t);
        EtchFrameDesc fd = etch_frame_desc_default();
        fd.viewport_w = 800u; fd.viewport_h = 600u; fd.dt_seconds = 1.0f / 60.0f;
        etch_begin_frame(ctx, &fd);
        InlaySurfaceViewDesc vd = inlay_surface_view_desc_default();
        vd.id = etch_id("inlay-bench-surface");
        inlay_surface_view(s, &vd);
        etch_end_frame(ctx);
        log_step("frame0_cpu_build", proc_t0, &prev_t);
        EtchReadPixelsDesc rd = etch_read_pixels_desc_default();
        rd.frame_width = 800u; rd.frame_height = 600u; rd.width = 1u; rd.height = 1u;
        rd.clear_color = dark.bg_canvas; rd.receive = discard_pixels;
        (void)etch_render_headless_pixels(ctx, &rd);
        log_step("frame0_gpu_render", proc_t0, &prev_t);
        inlay_surface_destroy(s);
        etch_destroy_context(ctx);
        SDL_Quit();
        return 0;
    }

    SceneMetrics results[8] = {};
    uint32_t count = 0u;
    const auto want = [&](const char* name) noexcept -> bool {
        return std::strcmp(opt.scene, "all") == 0 || std::strcmp(opt.scene, name) == 0;
    };

    if (want("resting_tsx")) results[count++] = run_resting_tsx(opt);
    if (want("list_100k_model")) results[count++] = run_list_100k_model(opt);
    if (want("list_100k_tsx_js")) results[count++] = run_list_100k_tsx_js(opt);
    if (want("dashboard_600_tsx")) results[count++] = run_dashboard_600_tsx(opt);
    if (want("dashboard_600_sig")) results[count++] = run_dashboard_600_sig(opt);
    if (want("dashboard_600_map")) results[count++] = run_dashboard_600_map(opt);
    if (want("doc_resize_20k_tsx")) results[count++] = run_doc_resize_20k_tsx(opt);
    if (want("list_1m_model")) results[count++] = run_list_1m_model(opt);

    bool all_ok = (count > 0u);
    for (uint32_t i = 0u; i < count; ++i) all_ok &= results[i].ok;

    if (opt.json) {
        print_json(results, count, opt);
    } else {
        print_table(results, count, opt);
    }

    SDL_Quit();
    return all_ok ? 0 : 1;
}
