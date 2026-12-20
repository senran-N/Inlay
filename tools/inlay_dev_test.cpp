#include <inlay/inlay_c.h>
#include "inlay_cli_renderer.h"
#if defined(INLAY_ENABLE_NET)
#include <inlay/inlay_net_c.h>
#endif
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int dev_check_test_design(const char* target, bool fix) noexcept;
bool dev_register_test_entry(InlaySurface*, const char* path) noexcept;
char* dev_decode_json_string(EtchStr, size_t* pos) noexcept;

namespace {

constexpr char kTestModule[] = R"JS(
const cases = [];
export function test(name, fn) {
  if (typeof name !== 'string' || typeof fn !== 'function') throw Error('test expects a name and a function');
  cases.push([name, fn]);
}
function equal(a, b) {
  if (Object.is(a, b)) return true;
  if (!a || !b || typeof a !== 'object' || typeof b !== 'object' || Array.isArray(a) !== Array.isArray(b)) return false;
  const keys = Object.keys(a);
  return keys.length === Object.keys(b).length && keys.every(k => Object.hasOwn(b, k) && equal(a[k], b[k]));
}
function show(x) {
  try { return JSON.stringify(x) ?? String(x); } catch { return String(x); }
}
export function expect(actual) {
  function check(ok, rule, expected) {
    if (!ok) throw Error('expected ' + show(actual) + ' ' + rule + ' ' + show(expected));
  }
  return {
    toBe: x => check(Object.is(actual, x), 'to be', x),
    toEqual: x => check(equal(actual, x), 'to equal', x),
    toContain: x => check(actual != null && typeof actual.includes === 'function' && actual.includes(x), 'to contain', x),
    toBeTruthy: () => check(!!actual, 'to be', true),
    toBeFalsy: () => check(!actual, 'to be', false),
    toBeGreaterThan: x => check(actual > x, 'to be greater than', x),
    toBeLessThan: x => check(actual < x, 'to be less than', x)
  };
}
const call = (...args) => request('__inlay_test', args.map(String));
const modifiers = m => (m.shift ? 1 : 0) | (m.ctrl ? 2 : 0) | (m.alt ? 4 : 0) | (m.super ? 8 : 0) | (m.primary ? 16 : 0);
function query(op, q = {}) {
  if (typeof q === 'string') q = {text:q};
  const idKind = q.id === undefined ? '' : typeof q.id;
  return call(op, q.role ?? '', q.text ?? '', idKind, q.id ?? '');
}
async function get(q) {
  const node = await query('find', q);
  if (!node.found) throw Error('no accessible node matched ' + show(q));
  return node;
}
async function target(q) { return (await get(q)).bounds; }
const replayOps = ['click','move','hover','key','scroll','drag','type','preedit','frame','settle','expectAudit'];
const driver = {
  async audit(checks) {
    if (!Array.isArray(checks) || !checks.length) throw Error('audit requires a nonempty list of checks');
    const issues = [];
    const view = await call('viewport');
    for (const {query:q, minSize, contrast} of checks) {
      if (!q || (minSize !== undefined && !(Number.isFinite(minSize) && minSize > 0)) ||
          (contrast !== undefined && !(Number.isFinite(contrast) && contrast >= 1 && contrast <= 21)))
        throw Error('invalid audit query or threshold');
      const n = await driver.find(q);
      const issue = (code, fix, measured) => issues.push({query:q, code, fix, measured, bounds:n.bounds, id:n.id});
      if (!n.found) { issue('missing', 'Check mounting and the accessible name or id'); continue; }
      if (n.count !== 1) { issue('ambiguous', 'Use a unique id', n.count); continue; }
      const b = n.bounds;
      if (!(b.w>0 && b.h>0 && b.x>=0 && b.y>=0 && b.x+b.w<=view.width+.01 && b.y+b.h<=view.height+.01)) {
        issue('viewport', 'Check parent width, wrapping and scroll position'); continue;
      }
      const g = await call('geometry', n.id);
      if (g && (g.w+.01 < g.width || g.h+.01 < g.height || g.opacity<=0))
        issue('clipped', 'Inspect ancestor clips and opacity in F12');
      if (contrast !== undefined) {
        if (Math.ceil(b.x) >= Math.floor(b.x+b.w) || Math.ceil(b.y) >= Math.floor(b.y+b.h))
          issue('size', 'Give this measurement a whole pixel inside the target');
        else {
          const ratio = await driver.contrast({id:n.id});
          if (ratio < contrast) issue('contrast', 'Increase ink contrast on the actual surface', ratio);
        }
      }
      if (minSize !== undefined) {
        if (n.disabled) issue('disabled', 'Enable the action before testing');
        if (!n.label.trim()) issue('unnamed', 'Give this action an accessible name');
        if (Math.min(b.w,b.h) < minSize) issue('size', 'Increase both target dimensions to at least '+minSize, Math.min(b.w,b.h));
        if (!n.disabled) {
          const hit = await call('probe', n.id, b.x+b.w/2, b.y+b.h/2);
          if (!hit.ok) issue('blocked', 'Check pointer passthrough and the topmost element', hit.top);
        }
      }
    }
    return issues;
  },
  async expectAudit(checks) {
    const issues = await driver.audit(checks);
    if (issues.length) throw Error('render audit: '+show(issues));
  },
  async replay(steps) {
    if (!Array.isArray(steps)) throw Error('replay expects a list');
    for (let i=0; i<steps.length; ++i) {
      const step = steps[i];
      if (!Array.isArray(step) || !replayOps.includes(step[0])) throw Error('unsupported replay step '+(i+1));
      try { await driver[step[0]](...step.slice(1)); }
      catch (e) { throw Error('step '+(i+1)+' '+step[0]+': '+(e?.message ?? String(e))); }
    }
  },
  async record(fn) {
    const steps = [];
    const capture = {};
    for (const op of replayOps) capture[op] = async (...args) => {
      const copy = JSON.parse(JSON.stringify([op,...args]));
      steps.push(copy);
      return driver[op](...args);
    };
    await fn(capture);
    return steps;
  },
  get,
  frame: (count = 1, dt = 1 / 60) => call('frame', count, dt),
  settle: (maxFrames = 120) => call('settle', maxFrames),
  find: q => query('find', q),
  queryAll: q => query('all', q),
  async expectInViewport(q) {
    const b = await target(q);
    const view = await call('viewport');
    if (!(b.w > 0 && b.h > 0 && b.x >= 0 && b.y >= 0 && b.x + b.w <= view.width + 0.01 && b.y + b.h <= view.height + 0.01)) {
      throw Error(show(q) + ' outside ' + view.width + 'x' + view.height + ': ' + show(b));
    }
    return b;
  },
  async expectActionable(q) {
    const node = await get(q);
    if (node.disabled || !node.label.trim()) throw Error(show(q) + ' disabled or unnamed');
    const b = await driver.expectInViewport(q);
    const hit = await call('hit', node.id, b.x + b.w / 2, b.y + b.h / 2);
    if (!hit) throw Error(show(q) + ' clipped, obscured or not a pointer target at ' + show(b));
    return b;
  },
  async expectTarget(q, minSize = 24) {
    if (!Number.isFinite(minSize) || minSize <= 0) throw Error('expected a positive target size');
    const b = await driver.expectActionable(q);
    if (b.w < minSize || b.h < minSize) throw Error(show(q) + ' smaller than ' + minSize + 'px: ' + show(b));
    return b;
  },
  async contrast(q) {
    const b = await driver.expectInViewport(q);
    // Outward rounding can include a single column of a contrasting ancestor
    // and turn unreadable text into a passing maximum-contrast measurement.
    const left = Math.ceil(b.x), top = Math.ceil(b.y);
    const right = Math.floor(b.x + b.w), bottom = Math.floor(b.y + b.h);
    if (left >= right || top >= bottom) throw Error(show(q) + ' contains no whole pixels');
    return call('contrast', left, top, right, bottom);
  },
  async expectContrast(q, minimum = 4.5) {
    if (!Number.isFinite(minimum) || minimum < 1 || minimum > 21) throw Error('contrast threshold must be 1..21');
    const ratio = await driver.contrast(q);
    if (ratio < minimum) throw Error(show(q) + ' maximum rendered contrast ' + ratio.toFixed(2) + ':1 below ' + minimum + ':1');
    return ratio;
  },
  async drag(q, from, to, steps = 8) {
    if (!Number.isInteger(steps) || steps < 1 || steps > 1000) throw Error('drag steps must be 1..1000');
    const b = await driver.expectInViewport(q);
    const coords = point => {
      if (!Array.isArray(point) || point.length !== 2 || !point.every(v => Number.isFinite(v) && v >= 0 && v <= 1))
        throw Error('drag expects normalized [x,y] coordinates');
      return [b.x + point[0] * Math.max(0,b.w - 1), b.y + point[1] * Math.max(0,b.h - 1)];
    };
    return call('drag', ...coords(from), ...coords(to), steps);
  },
  async dragBy(q, dx, dy, steps = 8) {
    const b = await driver.expectInViewport(q);
    const x = b.x + b.w / 2, y = b.y + b.h / 2;
    return call('drag', x, y, x + dx, y + dy, steps);
  },
  move: (x, y) => call('move', x, y),
  async hover(q) {
    const b = await target(q);
    return driver.move(b.x + b.w / 2, b.y + b.h / 2);
  },
  async click(q, mods = {}) {
    const b = await target(q);
    return call('click', b.x + b.w / 2, b.y + b.h / 2, modifiers(mods), mods.double ? 2 : 1);
  },
  preedit: (text, start = -1, length = 0) => call('preedit', text, start, length),
  async type(q, text) {
    if (q != null) await driver.click(q);
    return call('type', text);
  },
  key: (name, mods = {}) => call('key', name, modifiers(mods)),
  async scroll(q, dx, dy, frames = 1) {
    const {id, bounds:b} = await get(q);
    return call('scroll', b.x + b.w / 2, b.y + b.h / 2, dx, dy, frames, id);
  },
  setEditorText: text => {
    if (typeof text !== 'string' || text.includes('\0')) throw Error('editor text must be a string without NUL');
    return call('editorText', text);
  },
  metric: (name, value) => call('metric', String(name), typeof value === 'string' ? value : JSON.stringify(value)),
  stats: () => call('stats')
};
export const click = driver.click, type = driver.type, scroll = driver.scroll;
export const findByRole = (role, text) => driver.find({role, text});
export const findByText = text => driver.find({text});
let mounted;
export function renderTest(component) {
  if (typeof component !== 'function') throw Error('renderTest expects a render function');
  mounted = component;
  return driver.frame();
}
export function renderApp(suite, state) {
  const view = mounted || suite.render || suite.default;
  return view ? view(state) : ui.text('');
}
export async function run() {
  for (const [name, fn] of cases) {
    if (mounted) { mounted = undefined; await driver.frame(); }
    let ok = true, message = '';
    try { await fn(driver); }
    catch (e) {
      ok = false;
      message = e?.message ?? String(e);
      if (typeof Error.prepareStackTrace === 'function' && typeof e?.stack === 'string') {
        const frame = / \(((?!inlay:|<)[^\n]+:\d+:\d+)\)\n/.exec(e.stack);
        if (frame) message += ' (' + frame[1] + ')';
      }
    }
    await call('result', name, ok ? 'pass' : 'fail', message);
  }
  await call('done');
}
)JS";

constexpr char kEntry[] = R"JS(
import * as suite from 'inlay:test-entry';
import {run, renderApp} from 'inlay:test';
export function render(st) {
  return renderApp(suite, st);
}
export function onEvent(n,p,st) {
  if (n === '__inlay_test_run') { run(); return; }
  if (suite.onEvent) return suite.onEvent(n,p,st);
}
export function onCommand(...args) {
  if (suite.onCommand) return suite.onCommand(...args);
}
)JS";

constexpr uint32_t kMaxSteps = 10000;
struct Host {
    EtchContext* ctx;
    InlaySurface* surface;
    EtchTextBuffer* editor;
    EtchRenderTargetDesc target;
    InlaySurfaceViewDesc view;
    EtchFrameDesc frame;
    uint32_t frames, steps, passed, failed, driver_requests;
    uint64_t idle_ticks, ticks, slow_ticks;
    InlaySurfaceActivity activity;
    uint32_t nodes, last_draw_calls;
    SDL_IOStream* results;
    bool done, json;
};

EtchStr str(const char* s) {
    return {s, static_cast<uint32_t>(std::strlen(s)), false};
}

bool json_string(SDL_IOStream* io, EtchStr s) {
    if (!SDL_WriteU8(io, '"')) return false;
    for (uint32_t i = 0; i < s.length; ++i) {
        unsigned char c = static_cast<unsigned char>(s.chars[i]);
        if (c == '"' || c == '\\') {
            if (!SDL_WriteU8(io, '\\') || !SDL_WriteU8(io, c)) return false;
        } else if (c < 32) {
            if (!SDL_IOprintf(io, "\\u%04x", unsigned(c))) return false;
        } else if (!SDL_WriteU8(io, c)) return false;
    }
    return SDL_WriteU8(io, '"');
}

void* stream_data(SDL_IOStream* io) {
    return SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr);
}

bool step(Host& h) {
    if (++h.steps > kMaxSteps) return SDL_SetError("test exceeded the step budget");
    etch_begin_frame(h.ctx, &h.frame);
    inlay_surface_view(h.surface, &h.view);
    etch_end_frame(h.ctx);
    ++h.frames;
    if (!etch_render_to_texture(h.ctx, &h.target)) return false;
    h.last_draw_calls = etch_frame_stats(h.ctx).draw_call_count;
    return !inlay_surface_stats(h.surface).has_error;
}

bool number(const char* s, double& out) {
    char* end = nullptr;
    out = std::strtod(s, &end);
    return end != s && *end == '\0' && std::isfinite(out) && std::isfinite(static_cast<float>(out));
}

uint16_t test_modifiers(uint32_t bits) {
    // The low four bits use EtchKeyMod. Resolve the portable shortcut at replay time.
    return static_cast<uint16_t>((bits & 15u) | ((bits & 16u) ? ETCH_MOD_PRIMARY : ETCH_MOD_NONE));
}

bool integer(const char* s, uint32_t lo, uint32_t hi, uint32_t& out) {
    if (!*s || std::strspn(s, "0123456789") != std::strlen(s)) return false;
    unsigned long long n = std::strtoull(s, nullptr, 10);
    if (n < lo || n > hi) return false;
    out = static_cast<uint32_t>(n);
    return true;
}

void sort_doubles(double* values, uint32_t count) noexcept {
    for (uint32_t gap = count / 2u; gap > 0u; gap /= 2u) {
        for (uint32_t i = gap; i < count; ++i) {
            const double v = values[i];
            uint32_t j = i;
            while (j >= gap && values[j - gap] > v) { values[j] = values[j - gap]; j -= gap; }
            values[j] = v;
        }
    }
}
struct Distribution { double p50, p95, p99; };

double phase_sum(const EtchFrameTraceSample& s) noexcept {
    return s.layout_us + s.text_shape_us + s.prim_build_us + s.gpu_upload_us + s.gpu_submit_us;
}

bool input_frame(const EtchFrameTraceSample& s) noexcept {
    constexpr uint32_t input = ETCH_REDRAW_POINTER | ETCH_REDRAW_WHEEL | ETCH_REDRAW_KEY | ETCH_REDRAW_TEXT;
    return !(s.reasons & ETCH_REDRAW_INITIAL) && ((s.reasons & input) || s.callbacks || s.state_writes);
}

Distribution distribution(double* values, uint32_t count) noexcept {
    if (!count) return {};
    sort_doubles(values, count);
    auto percentile = [&](double q) {
        const double pos = double(count - 1u) * q;
        const uint32_t lo = static_cast<uint32_t>(pos);
        const uint32_t hi = lo + 1u < count ? lo + 1u : lo;
        return values[lo] + (values[hi] - values[lo]) * (pos - lo);
    };
    return {percentile(0.50), percentile(0.95), percentile(0.99)};
}

bool write_frame_samples(SDL_IOStream* report, const EtchContext* ctx) {
    if (!SDL_IOprintf(report, ",\"frame_samples\":[")) return false;
    const uint32_t count = etch_trace_sample_count(ctx);
    for (uint32_t i = 0; i < count; ++i) {
        EtchFrameTraceSample s{};
        if (!etch_trace_get_sample(ctx, i, &s) || !SDL_IOprintf(report,
            "%s{\"frame\":%llu,\"input_frame\":%s,\"layout_us\":%.6f,\"update_cpu_us\":%.6f,\"frame_total_us\":%.6f,\"phase_sum_us\":%.6f}",
            i ? "," : "", static_cast<unsigned long long>(s.frame_index), input_frame(s) ? "true" : "false",
            s.layout_us, s.update_cpu_us, s.frame_total_us, phase_sum(s))) return false;
    }
    return SDL_WriteU8(report, ']');
}

bool record(Host& h, const char* name, bool pass, const char* message) {
    if (!h.json) std::printf("%s %s%s%s\n", pass ? "PASS" : "FAIL", name, *message ? " — " : "", message);
    if ((h.passed || h.failed) && !SDL_WriteU8(h.results, ',')) return false;
    if (pass) ++h.passed; else ++h.failed;
    return SDL_IOprintf(h.results, "{\"name\":") && json_string(h.results, str(name)) &&
        SDL_IOprintf(h.results, ",\"ok\":%s,\"message\":", pass ? "true" : "false") &&
        json_string(h.results, str(message)) && SDL_WriteU8(h.results, '}');
}

uint32_t element_id(const InlayUiNode* nodes, uint32_t count, uint32_t index, uint32_t parent, uint32_t local_id) {
    const InlayUiNode& n = nodes[index];
    uint32_t id = etch_id_index(parent, n.id);
    if (n.id == local_id) return id;
    for (uint32_t child = n.first_child; child < count; child = nodes[child].next_sibling) {
        if (uint32_t found = element_id(nodes, count, child, id, local_id)) return found;
    }
    return 0;
}

bool find(Host& h, char** args, SDL_IOStream* io, bool all) {
    EtchAutomationQuery query = {};
    query.label_contains = str(args[2]);
    if (*args[1]) {
        for (int i = 1; i <= ETCH_A11Y_RADIO_GROUP; ++i) {
            auto role = static_cast<EtchA11yRole>(i);
            if (!SDL_strcasecmp(etch_a11y_role_name(role), args[1])) { query.role = role; break; }
        }
        if (query.role == ETCH_A11Y_NONE) return SDL_SetError("unknown accessibility role '%s'", args[1]);
    }
    uint32_t filter = 0;
    const bool by_id = *args[3] != '\0';
    if (!std::strcmp(args[3], "number")) {
        if (!integer(args[4], 1, UINT32_MAX, filter)) return SDL_SetError("invalid numeric node id");
    } else if (!std::strcmp(args[3], "string")) {
        uint32_t count = 0;
        const InlayUiNode* nodes = inlay_surface_nodes(h.surface, &count);
        if (count) filter = element_id(nodes, count, 0, h.view.id, etch_id(args[4]));
        if (!filter) filter = inlay_surface_resolve_element_id(h.surface, args[4]);
    } else if (by_id) return SDL_SetError("invalid node id type");

    uint32_t count = etch_automation_find_nodes(h.ctx, &query, nullptr, 0, nullptr);
    auto* ids = static_cast<uint32_t*>(SDL_malloc(sizeof(uint32_t) * count));
    if (count && !ids) return false;
    if (count) count = etch_automation_find_nodes(h.ctx, &query, ids, count, nullptr);
    if (by_id) {
        uint32_t matched = 0;
        for (uint32_t i = 0; i < count; ++i) if (ids[i] == filter) ids[matched++] = ids[i];
        count = matched;
    }
    bool ok = !all || SDL_WriteU8(io, '[');
    uint32_t next_node = 0;
    const uint32_t tree_size = etch_a11y_node_count(h.ctx, nullptr);
    for (uint32_t i = 0; ok && i < count && (all || i == 0); ++i) {
        EtchA11yNode node = {};
        do {
            ok = next_node < tree_size && etch_get_a11y_node(next_node++, &node, h.ctx, nullptr);
        } while (ok && node.id != ids[i]);
        ok = ok &&
            SDL_IOprintf(io, "%s{\"found\":true,\"count\":%u,\"id\":%u,\"role\":", i ? "," : "", count, node.id) &&
            json_string(io, str(etch_a11y_role_name(node.role))) && SDL_IOprintf(io, ",\"label\":") && json_string(io, node.label) &&
            SDL_IOprintf(io, ",\"value\":") && json_string(io, node.value_text) &&
            ((node.role != ETCH_A11Y_SLIDER && node.role != ETCH_A11Y_SPIN_BUTTON && node.role != ETCH_A11Y_PROGRESS_BAR) ||
             !std::isfinite(node.value_num) || !std::isfinite(node.min_value) || !std::isfinite(node.max_value) ||
             SDL_IOprintf(io, ",\"valueNum\":%.9g,\"minValue\":%.9g,\"maxValue\":%.9g",
                          node.value_num, node.min_value, node.max_value)) &&
            SDL_IOprintf(io, ",\"focused\":%s,\"selected\":%s,\"checked\":%s,\"mixed\":%s,\"expanded\":%s,\"disabled\":%s,\"busy\":%s,\"invalid\":%s",
                (node.state_flags & ETCH_A11Y_STATE_FOCUSED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_SELECTED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_CHECKED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_MIXED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_EXPANDED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_DISABLED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_BUSY) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_INVALID) ? "true" : "false") &&
            SDL_IOprintf(io, ",\"bounds\":{\"x\":%.8g,\"y\":%.8g,\"w\":%.8g,\"h\":%.8g}}",
                node.bounds.x, node.bounds.y, node.bounds.w, node.bounds.h);
    }
    SDL_free(ids);
    if (!ok) return false;
    if (all) return SDL_WriteU8(io, ']');
    return count || SDL_IOprintf(io, "{\"found\":false,\"count\":0}");
}

SDL_Keycode key_code(const char* name) {
    struct Key { const char* name; SDL_Keycode key; };
    constexpr Key aliases[] = {{"Enter", SDLK_RETURN}, {"ArrowUp", SDLK_UP}, {"ArrowDown", SDLK_DOWN},
        {"ArrowLeft", SDLK_LEFT}, {"ArrowRight", SDLK_RIGHT}, {"PageUp", SDLK_PAGEUP}, {"PageDown", SDLK_PAGEDOWN}};
    for (const Key& k : aliases) if (!std::strcmp(name, k.name)) return k.key;
    return SDL_GetKeyFromName(name);
}

// Deliberately report a measured upper bound, not an inferred text colour:
// other paint inside the crop can raise the ratio. A low maximum is decisive.
struct PixelSample {
    double low = 1., high = 0.;
    bool opaque = true;
};
bool sample_pixels(const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t pitch, void* data) {
    auto& result = *static_cast<PixelSample*>(data);
    double linear[256];
    for (int i = 0; i < 256; ++i) {
        const double c = i / 255.;
        linear[i] = c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
    }
    for (uint32_t y = 0; y < h; ++y) {
        const auto* p = rgba + size_t(y) * pitch;
        for (uint32_t x = 0; x < w; ++x, p += 4) {
            if (p[3] != 255) result.opaque = false;
            const double l = .2126 * linear[p[0]] + .7152 * linear[p[1]] + .0722 * linear[p[2]];
            if (l < result.low) result.low = l;
            if (l > result.high) result.high = l;
        }
    }
    return true;
}

bool action(Host& h, char** a, unsigned argc, SDL_IOStream* io) {
    auto is = [&](const char* op, unsigned n) { return argc == n && !std::strcmp(a[0], op); };
    uint32_t count = 0;
    double x = 0, y = 0, dx = 0, dy = 0, dt = 0;
    const uint64_t before = inlay_surface_stats(h.surface).js_ticks;
    const auto start_activity = inlay_surface_activity(h.surface);
    const uint32_t start_frame = h.frames;
    if (is("viewport", 1)) return SDL_IOprintf(io, "{\"width\":%u,\"height\":%u}", h.frame.viewport_w, h.frame.viewport_h) > 0;
    if (is("metric", 3)) {
        std::fprintf(stderr, "[inlay-metric] %s=%s\n", a[1], a[2] ? a[2] : "");
        std::fflush(stderr);
        return SDL_IOprintf(io, "{}") > 0;
    }
    if (is("contrast", 5)) {
        auto desc = etch_read_pixels_desc_default();
        desc.frame_width = h.frame.viewport_w;
        desc.frame_height = h.frame.viewport_h;
        uint32_t right, bottom;
        if (!integer(a[1], 0, desc.frame_width, desc.x) || !integer(a[2], 0, desc.frame_height, desc.y) ||
            !integer(a[3], desc.x + 1, desc.frame_width, right) || !integer(a[4], desc.y + 1, desc.frame_height, bottom))
            return SDL_SetError("contrast expects a nonempty crop inside the viewport");
        desc.width = right - desc.x;
        desc.height = bottom - desc.y;
        desc.clear_color = h.target.clear_color;
        PixelSample sample{};
        desc.receive = sample_pixels;
        desc.user_data = &sample;
        if (!etch_render_headless_pixels(h.ctx, &desc)) return false;
        if (!sample.opaque) return SDL_SetError("contrast needs an opaque background");
        return SDL_IOprintf(io, "%.9g", (sample.high + .05) / (sample.low + .05)) > 0;
    }
    if (is("geometry", 2) && integer(a[1], 1, UINT32_MAX, count)) {
        EtchElementGeometry g{};
        if (!etch_element_geometry(count, &g)) return SDL_IOprintf(io, "null") > 0;
        return SDL_IOprintf(io, "{\"width\":%.8g,\"height\":%.8g,\"w\":%.8g,\"h\":%.8g,\"opacity\":%.8g}",
            g.bounds.w, g.bounds.h, g.visible_bounds.w, g.visible_bounds.h, g.opacity) > 0;
    }
    if ((is("hit", 4) || is("probe", 4)) && integer(a[1], 1, UINT32_MAX, count) && number(a[2], x) && number(a[3], y)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        EtchElementGeometry geometry{};
        const bool has_box = etch_element_geometry(count, &geometry);
        const auto& visible = geometry.visible_bounds;
        const bool inside = has_box && geometry.opacity > 0.f && visible.w > 0.f && visible.h > 0.f &&
            x >= visible.x && x < visible.x + visible.w && y >= visible.y && y < visible.y + visible.h;
        const char* hit = inside && etch_hovered(count) ? "true" : "false";
        if (is("probe", 4)) return SDL_IOprintf(io, "{\"ok\":%s,\"top\":%u}", hit, etch_topmost_hovered_id()) > 0;
        return SDL_IOprintf(io, "%s", hit) > 0;
    }
    if (is("find", 5) || is("all", 5)) return find(h, a, io, !std::strcmp(a[0], "all"));
    if (is("editorText", 2)) {
        if (!etch_text_buffer_set(h.editor, str(a[1])) || !step(h)) return false;
    } else if (is("settle", 2)) {
        if (!integer(a[1], 2, kMaxSteps, count)) return SDL_SetError("settle expects a frame budget of at least 2");
        // A closing surface can hand off to another animation on the next
        // layout pass. Require two quiet frames; don't wait for future timers.
        unsigned quiet = 0;
        for (uint32_t i = 0; i < count && quiet < 2; ++i) {
            if (!step(h)) return false;
            quiet = etch_frame_stats(h.ctx).active_animations ? 0 : quiet + 1;
        }
        if (quiet < 2) return SDL_SetError("motion did not settle in %u frames (%u active)", count,
                                           etch_frame_stats(h.ctx).active_animations);
    } else if (is("frame", 3) && integer(a[1], 1, kMaxSteps, count) && number(a[2], dt) && dt > 0) {
        const float saved = h.frame.dt_seconds;
        h.frame.dt_seconds = static_cast<float>(dt);
        for (uint32_t i = 0; i < count; ++i) if (!step(h)) return false;
        h.frame.dt_seconds = saved;
    } else if (is("move", 3) && number(a[1], x) && number(a[2], y)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
    } else if (is("click", 5) && number(a[1], x) && number(a[2], y) && integer(a[3],0,31,count) &&
               (!std::strcmp(a[4],"1") || !std::strcmp(a[4],"2"))) {
        h.frame.key_mods = test_modifiers(count);
        h.frame.pointer_clicks=static_cast<uint8_t>(a[4][0]-'0');
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        h.frame.pointer_down = true;
        if (!step(h)) return false;
        h.frame.pointer_down = false;
        if (!step(h)) return false;
        h.frame.key_mods=0;h.frame.pointer_clicks=0;
        if (!step(h)) return false;
    } else if (is("drag", 6) && number(a[1], x) && number(a[2], y) && number(a[3], dx) &&
               number(a[4], dy) && integer(a[5], 1, 1000, count)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        h.frame.pointer_down = true;
        for (uint32_t i = 0; i <= count; ++i) {
            const double f = double(i) / count;
            h.frame.pointer_pos = {float(x + (dx - x) * f), float(y + (dy - y) * f)};
            if (!step(h)) { h.frame.pointer_down = false; return false; }
        }
        h.frame.pointer_down = false;
        if (!step(h) || !step(h)) return false;
    } else if (is("scroll", 7) && number(a[1], x) && number(a[2], y) &&
               number(a[3], dx) && number(a[4], dy) && integer(a[5], 1, kMaxSteps, count)) {
        // The center of a wide list can lie outside its scrolling viewport.
        uint32_t id;
        EtchElementGeometry geometry{};
        if (integer(a[6], 1, UINT32_MAX, id) && etch_element_geometry(id, &geometry)) {
            const auto& visible = geometry.visible_bounds;
            if (visible.w > 0 && visible.h > 0) {
                x = visible.x + visible.w * .5;
                y = visible.y + visible.h * .5;
            }
        }
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        h.frame.scroll_delta = {float(dx), float(dy)};
        for (uint32_t i = 0; i < count; ++i) if (!step(h)) return false;
        h.frame.scroll_delta = {};
        if (!step(h)) return false;
    } else if (is("preedit", 4)) {
        SDL_Event ev{};
        ev.type = SDL_EVENT_TEXT_EDITING;
        ev.edit.text = a[1];
        const int chars = static_cast<int>(SDL_utf8strlen(a[1]));
        uint32_t start = 0, length = 0;
        const bool at_end = !std::strcmp(a[2], "-1");
        if ((!at_end && !integer(a[2], 0, uint32_t(chars), start)) ||
            !integer(a[3], 0, at_end ? 0 : uint32_t(chars) - start, length))
            return SDL_SetError("preedit: invalid selection in Unicode code points");
        ev.edit.start = at_end ? -1 : int(start);
        ev.edit.length = int(length);
        etch_process_event(h.ctx, &ev);
        if (!step(h)) return false;
    } else if (is("type", 2)) {
        const char* p = a[1];
        size_t remaining = std::strlen(p);
        while (remaining) {
            char chunk[32] = {};
            size_t n = remaining < sizeof(chunk) ? remaining : sizeof(chunk) - 1;
            while (n < remaining && (static_cast<unsigned char>(p[n]) & 0xc0u) == 0x80u) --n;
            if (!n) return SDL_SetError("invalid UTF-8 text input");
            std::memcpy(chunk, p, n);
            SDL_Event ev = {};
            ev.type = SDL_EVENT_TEXT_INPUT;
            ev.text.text = chunk;
            etch_process_event(h.ctx, &ev);
            if (!step(h)) return false;
            remaining -= n; p += n;
        }
        if (!step(h)) return false;
    } else if (is("key", 3) && integer(a[2], 0, 31, count)) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.down = true;
        ev.key.key = key_code(a[1]);
        if (!ev.key.key) return SDL_SetError("unknown key '%s'", a[1]);
        ev.key.scancode = SDL_GetScancodeFromKey(ev.key.key, nullptr);
        const uint16_t mods = test_modifiers(count);
        ev.key.mod = static_cast<SDL_Keymod>(((mods & ETCH_MOD_CTRL) ? SDL_KMOD_CTRL : 0) |
            ((mods & ETCH_MOD_SHIFT) ? SDL_KMOD_SHIFT : 0) | ((mods & ETCH_MOD_ALT) ? SDL_KMOD_ALT : 0) |
            ((mods & ETCH_MOD_SUPER) ? SDL_KMOD_GUI : 0));
        etch_process_event(h.ctx, &ev);
        if (!step(h)) return false;
        ev.type = SDL_EVENT_KEY_UP;
        ev.key.down = false;
        etch_process_event(h.ctx, &ev);
        if (!step(h)) return false;
    } else if (is("result", 4) && (!std::strcmp(a[2], "pass") || !std::strcmp(a[2], "fail"))) {
        if (!record(h, a[1], !std::strcmp(a[2], "pass"), a[3])) return false;
    } else if (is("done", 1)) {
        h.done = true;
    } else if (!is("stats", 1)) return SDL_SetError("invalid test action or arguments");

    const InlaySurfaceStats s = inlay_surface_stats(h.surface);
    const auto activity = inlay_surface_activity(h.surface);
    const EtchFrameStats f = etch_frame_stats(h.ctx);
    return SDL_IOprintf(io, "{\"frames\":%u,\"jsTicks\":%llu,\"idleJsTicks\":%llu,\"slowTicks\":%llu,\"nodeCount\":%u,"
        "\"eventCallbacks\":%llu,\"listRefills\":%llu,\"primCount\":%u,\"drawCalls\":%u,\"layoutMs\":%.6f,\"animations\":%u,\"nextTimerMs\":%d}", h.frames - start_frame, static_cast<unsigned long long>(s.js_ticks),
        static_cast<unsigned long long>(s.js_ticks - before), static_cast<unsigned long long>(s.slow_ticks),
        s.node_count, static_cast<unsigned long long>(activity.event_callbacks - start_activity.event_callbacks),
        static_cast<unsigned long long>(activity.list_refills - start_activity.list_refills), f.prim_count, f.draw_call_count, f.layout_ms, f.active_animations, inlay_surface_next_timer_ms(h.surface)) != 0;
}

bool run_case_file(Host& h, const char* entry, bool trace) {
    h.steps = 0; h.done = false;
    if (!dev_register_test_entry(h.surface, entry) ||
        !inlay_surface_register_module(h.surface, ETCH_STR_LIT("inlay:test"), str(kTestModule)) ||
        !inlay_surface_allow_async_action(h.surface, ETCH_STR_LIT("__inlay_test")) ||
        !inlay_surface_set_script(h.surface, str(kEntry)) || !step(h) ||
        !inlay_surface_dispatch(h.surface, ETCH_STR_LIT("__inlay_test_run"), ETCH_STR_LIT("null"))) return false;
    const uint32_t initial_results = h.passed + h.failed;
    uint32_t waiting = 0;
    while (!h.done) {
        if (++h.steps > kMaxSteps) return SDL_SetError("test exceeded the step budget");
        const InlayAsyncActionEvent ev = inlay_surface_poll_async_action(h.surface);
        if (ev.kind == INLAY_ASYNC_ACTION_NONE) {
#if defined(INLAY_ENABLE_NET)
            if (inlay_net_pending(h.surface)) {
                SDL_Delay(2);
                waiting=0;
            } else
#endif
            if (++waiting > 240) return SDL_SetError("test did not complete after 240 frames without a driver request");
            if (!step(h)) return false;
            continue;
        }
        waiting = 0;
        if (ev.kind == INLAY_ASYNC_ACTION_CANCEL) continue;
        ++h.driver_requests;
        // Copy the borrowed payload before advancing frames or completing any request.
        char* a[7] = {};
        unsigned argc = 0;
        size_t p = 0;
        EtchStr json = ev.payload_json;
        bool valid = json.length >= 3 && json.chars[p++] == '[';
        while (valid && p < json.length && json.chars[p] != ']') {
            if (argc == SDL_arraysize(a) || (argc && json.chars[p++] != ',')) { valid = false; break; }
            a[argc] = dev_decode_json_string(json, &p);
            valid = a[argc++] != nullptr;
        }
        valid = valid && argc && p + 1 == json.length && json.chars[p] == ']';
        SDL_IOStream* reply = SDL_IOFromDynamicMem();
        if (!reply) { for (char* arg : a) SDL_free(arg); return false; }
        bool ok = valid && action(h, a, argc, reply);
        for (char* arg : a) SDL_free(arg);
        if (ok) {
            EtchStr response = {static_cast<const char*>(stream_data(reply)), static_cast<uint32_t>(SDL_GetIOSize(reply)), false};
            ok = inlay_surface_complete_async_action(h.surface, ev.request_id, true, response);
        } else if (inlay_surface_stats(h.surface).has_error) {
            // Preserve the original handler exception for run_case_file's caller.
            // Resolving the driver's promise runs another JS tick and clears it.
            SDL_CloseIO(reply);
            return false;
        } else {
            const char* why = valid ? SDL_GetError() : "invalid test action payload";
            std::fprintf(stderr, "inlay-dev test: %s\n", why);
            SDL_SeekIO(reply, 0, SDL_IO_SEEK_SET);
            ok = json_string(reply, str(why)) && inlay_surface_complete_async_action(h.surface, ev.request_id, false,
                {static_cast<const char*>(stream_data(reply)), static_cast<uint32_t>(SDL_TellIO(reply)), false});
        }
        SDL_CloseIO(reply);
        if (!ok) return false;
    }
    if (h.passed + h.failed == initial_results) return SDL_SetError("no tests registered");
    if (trace) {
        uint64_t initial = inlay_surface_stats(h.surface).js_ticks;
        for (int i = 0; i < 10; ++i) if (!step(h)) return false;
        h.idle_ticks += inlay_surface_stats(h.surface).js_ticks - initial;
    }
    return true;
}

struct TestView { uint32_t width, height; bool light; };

struct TestOptions {
    const char* path;
    const char* renderer;
    const char* output;
    const char* png;
    bool json, trace, reduced;
};

int run_test_view(const TestOptions& opts, const TestView& view, const EtchContextDesc& desc,
                  SDL_GPUDevice* shared, const char* setup_error) noexcept {
    const uint32_t width = view.width, height = view.height;
    const bool light = view.light;
    const char* path = opts.path;
    const char* output = opts.output;
    Host h = {};
    h.json = opts.json;
    if (!setup_error) h.ctx = etch_create_context(&desc);
    SDL_GPUDevice* gpu = nullptr;
    if (h.ctx && (!shared || etch_borrow_gpu_device(h.ctx, shared))) gpu = etch_gpu_device(h.ctx);
    SDL_GPUTextureCreateInfo info = {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = width; info.height = height;
    info.layer_count_or_depth = 1; info.num_levels = 1;
    h.target = etch_render_target_desc_default();
    h.target.texture = gpu ? SDL_CreateGPUTexture(gpu, &info) : nullptr;
    h.target.width = width; h.target.height = height; h.target.sdl_texture_format = info.format;
    h.results = SDL_IOFromDynamicMem();
    if (h.target.texture && h.results) {
        const EtchTheme theme = light ? etch_theme_light() : etch_theme_dark();
        if (opts.reduced) {
            auto prefs = etch_system_preferences(h.ctx);
            prefs.reduced_motion = true;
            etch_set_system_preferences_override(h.ctx, &prefs);
        }
        etch_set_theme(&theme, h.ctx);
        h.target.clear_color = theme.bg_canvas;
        if (opts.trace) etch_set_trace_enabled(h.ctx, true);
        SDL_PathInfo path_info = {};
        const bool dir = SDL_GetPathInfo(path, &path_info) && path_info.type == SDL_PATHTYPE_DIRECTORY;
        int num_paths = 0;
        char** paths = dir ? SDL_GlobDirectory(path, "*.test.*", 0, &num_paths) : nullptr;
        if (num_paths > 1) {
            std::qsort(paths, static_cast<size_t>(num_paths), sizeof(char*), [](const void* a, const void* b) {
                return std::strcmp(*static_cast<const char* const*>(a), *static_cast<const char* const*>(b));
            });
        }
        bool found_entry = false;
        if (dir && !paths) record(h, path, false, SDL_GetError());
        for (int i = 0; i < (dir ? num_paths : 1); ++i) {
            char* full_path = nullptr;
            if (dir) {
                const char* name = paths[i];
                const char* ext = std::strrchr(name, '.');
                if (!ext || ext - name < 5 || std::memcmp(ext - 5, ".test", 5) ||
                    (std::strcmp(ext, ".js") && std::strcmp(ext, ".jsx") &&
                     std::strcmp(ext, ".ts") && std::strcmp(ext, ".tsx"))) continue;
                if (SDL_asprintf(&full_path, "%s/%s", path, name) < 0) {
                    record(h, path, false, SDL_GetError()); break;
                }
                SDL_PathInfo item{};
                if (!SDL_GetPathInfo(full_path, &item)) record(h, full_path, false, SDL_GetError());
                if (item.type != SDL_PATHTYPE_FILE) {
                    SDL_free(full_path);
                    continue;
                }
                found_entry = true;
            }
            const char* entry = full_path ? full_path : path;
            h.frame = etch_frame_desc_default();
            h.frame.viewport_w = width; h.frame.viewport_h = height;
            h.frame.dt_seconds = 1.f / 60.f;
            h.view = inlay_surface_view_desc_default();
            h.view.width_px = float(width); h.view.height_px = float(height);
            h.view.id = etch_id_index(etch_id("inlay-dev:test"), static_cast<uint32_t>(i));
            h.surface = inlay_surface_create(h.ctx, nullptr);
            SDL_ClearError();
            h.editor = etch_create_text_buffer({}, 0u);
            if (!h.surface || !h.editor || !inlay_surface_bind_text_buffer(h.surface, ETCH_STR_LIT("editor"), h.editor) ||
                !run_case_file(h, entry, opts.trace)) {
                EtchStr err = h.surface ? inlay_surface_error(h.surface) : EtchStr{};
                const char* msg = SDL_GetError();
                char* script_error = err.length ? SDL_strndup(err.chars, err.length) : nullptr;
                record(h, entry, false, script_error ? script_error : (*msg ? msg : "could not load or run test entry"));
                SDL_free(script_error);
            }
            if (opts.png && h.surface && i + 1 == (dir ? num_paths : 1) &&
                !etch_render_headless_png(h.ctx, width, height, opts.png, theme.bg_canvas))
                record(h, opts.png, false, SDL_GetError());
            if (h.surface) {
                const auto stats = inlay_surface_stats(h.surface);
                const auto activity = inlay_surface_activity(h.surface);
                h.activity.event_callbacks += activity.event_callbacks;
                h.activity.list_refills += activity.list_refills;
                h.ticks += stats.js_ticks; h.slow_ticks += stats.slow_ticks; h.nodes = stats.node_count;
                inlay_surface_destroy(h.surface);
            }
            if (h.editor) etch_destroy_text_buffer(h.editor);
            SDL_free(full_path);
        }
        if (dir && paths && !found_entry && !h.failed)
            record(h, path, false, "no *.test.js, *.test.jsx, *.test.ts, or *.test.tsx files in directory");
        SDL_free(paths);
    } else if (h.results) record(h, path ? path : "arguments", false, setup_error ? setup_error : SDL_GetError());

    Distribution work{}, update{}, total{};
    const uint32_t samples = opts.trace && h.ctx ? etch_trace_sample_count(h.ctx) : 0u;
    if (samples) {
        auto* values = static_cast<double*>(SDL_malloc(3u * size_t(samples) * sizeof(double)));
        if (!values) record(h, path, false, "could not allocate trace samples");
        else {
            uint32_t frames = 0, inputs = 0;
            for (uint32_t i = 0; i < samples; ++i) {
                EtchFrameTraceSample s{};
                if (!etch_trace_get_sample(h.ctx, i, &s)) continue;
                values[frames++] = phase_sum(s);
                if (!input_frame(s)) continue;
                values[samples + inputs] = s.update_cpu_us;
                values[2u * samples + inputs++] = s.frame_total_us;
            }
            work = distribution(values, frames);
            update = distribution(values + samples, inputs);
            total = distribution(values + 2u * samples, inputs);
            SDL_free(values);
        }
    }
    EtchTracePercentiles pct = {};
    if (opts.trace && h.ctx && h.frames && !etch_trace_compute_percentiles(h.ctx, &pct))
        record(h, path, false, "could not compute frame trace percentiles");
    SDL_IOStream* dest = output && !setup_error ? SDL_IOFromFile(output, "wb") : nullptr;
    if (output && !setup_error && !dest && h.results) record(h, output, false, SDL_GetError());
    bool ok = h.results && h.passed && !h.failed;
    const char* driver = gpu ? SDL_GetGPUDeviceDriver(gpu) : "unavailable";
    if (h.json || output) {
        auto* report = SDL_IOFromDynamicMem();
        const auto len = h.results ? static_cast<size_t>(SDL_GetIOSize(h.results)) : 0;
        const bool wrote = report && SDL_IOprintf(report,
            "{\"width\":%u,\"height\":%u,\"theme\":\"%s\",\"reduced_motion\":%s,"
            "\"ok\":%s,\"renderer\":\"%s\",\"passed\":%u,\"failed\":%u,\"total_frames\":%u,"
            "\"event_callbacks\":%llu,\"list_refills\":%llu,\"driver_requests\":%u,\"js_ticks\":%llu,\"idle_js_ticks\":%llu,\"slow_ticks\":%llu,\"node_count\":%u,\"draw_call_count\":%u,"
            "\"layout_p50_us\":%.3f,\"layout_p95_us\":%.3f,\"layout_p99_us\":%.3f,"
            "\"frame_work_p50_us\":%.3f,\"frame_work_p95_us\":%.3f,\"frame_work_p99_us\":%.3f,"
            "\"update_cpu_p50_us\":%.3f,\"update_cpu_p95_us\":%.3f,\"update_cpu_p99_us\":%.3f,"
            "\"frame_total_p50_us\":%.3f,\"frame_total_p95_us\":%.3f,\"frame_total_p99_us\":%.3f,"
            "\"gpu_p50_us\":%.3f,\"gpu_p95_us\":%.3f,\"gpu_p99_us\":%.3f,"
            "\"peak_working_set_bytes\":%llu,\"peak_vram_bytes\":%llu,\"tests\":[",
            width, height, light ? "light" : "dark", opts.reduced ? "true" : "false",
            ok ? "true" : "false", driver, h.passed, h.failed, h.frames,
            static_cast<unsigned long long>(h.activity.event_callbacks), static_cast<unsigned long long>(h.activity.list_refills),
            h.driver_requests, static_cast<unsigned long long>(h.ticks), static_cast<unsigned long long>(h.idle_ticks),
            static_cast<unsigned long long>(h.slow_ticks), h.nodes, h.last_draw_calls, pct.layout_p50_us, pct.layout_p95_us, pct.layout_p99_us,
            work.p50, work.p95, work.p99, update.p50, update.p95, update.p99, total.p50, total.p95, total.p99,
            pct.gpu_p50_us, pct.gpu_p95_us, pct.gpu_p99_us, static_cast<unsigned long long>(pct.peak_working_set_bytes),
            static_cast<unsigned long long>(pct.peak_vram_bytes)) &&
            (!len || SDL_WriteIO(report, stream_data(h.results), len) == len) && SDL_WriteU8(report, ']') &&
            (!opts.trace || write_frame_samples(report, h.ctx)) && SDL_IOprintf(report, "}\n");
        if (wrote) {
            const auto size = static_cast<size_t>(SDL_GetIOSize(report));
            if (dest && SDL_WriteIO(dest, stream_data(report), size) != size) {
                std::fprintf(stderr, "inlay-dev test: %s\n", SDL_GetError()); ok = false;
            }
            if (h.json && std::fwrite(stream_data(report), 1, size, stdout) != size) ok = false;
        } else ok = false;
        if (report) SDL_CloseIO(report);
    }
    if (dest && !SDL_CloseIO(dest)) { std::fprintf(stderr, "inlay-dev test: %s\n", SDL_GetError()); ok = false; }
    if (!h.json) std::printf("%u passed, %u failed (%s, %u frames)\n", h.passed, h.failed, driver, h.frames);
    if (h.results) SDL_CloseIO(h.results);
    if (h.target.texture) SDL_ReleaseGPUTexture(gpu, h.target.texture);
    if (h.ctx) etch_destroy_context(h.ctx);
    return ok ? 0 : 1;
}
} // namespace

int cmd_test(int argc, char** argv) noexcept {
    TestOptions opts = {};
    TestView single = {1024u, 768u, false};
    bool matrix = false, design = false, fix = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--matrix")) matrix = true;
        if (!std::strcmp(argv[i], "--json")) opts.json = true;
    }
    const char* setup_error = nullptr;
    for (int i = 2; i < argc && !setup_error; ++i) {
        const char* a = argv[i];
        if (!std::strcmp(a, "--matrix") || !std::strcmp(a, "--json")) continue;
        if (matrix && (!std::strcmp(a, "--width") || !std::strcmp(a, "--height") || !std::strcmp(a, "--light") ||
                       !std::strcmp(a, "--dark") || !std::strcmp(a, "--out-png") || !std::strcmp(a, "--out-trace"))) {
            std::fprintf(stderr, "inlay-dev test: --matrix sets view size and theme; use a single view for %s\n", a);
            return 2;
        }
        if (!std::strcmp(a, "--design")) design = true;
        else if (!std::strcmp(a, "--fix")) fix = true;
        else if (!std::strcmp(a, "--reduced-motion")) opts.reduced = true;
        else if (!std::strcmp(a, "--trace")) opts.trace = true;
        else if (!std::strcmp(a, "--light")) single.light = true;
        else if (!std::strcmp(a, "--dark")) single.light = false;
        else if (!std::strcmp(a, "--out-trace") && i + 1 < argc && argv[i + 1][0] != '-') {
            opts.output = argv[++i]; opts.trace = true;
        }
        else if (!std::strcmp(a, "--out-png") && i + 1 < argc && argv[i + 1][0] != '-') opts.png = argv[++i];
        else if ((!std::strcmp(a, "--renderer") && i + 1 < argc) || !std::strncmp(a, "--renderer=", 11)) {
            opts.renderer = a[10] ? a + 11 : argv[++i];
            if (!std::strcmp(opts.renderer, "d3d12")) opts.renderer = "direct3d12";
            if (std::strcmp(opts.renderer, "direct3d12") && std::strcmp(opts.renderer, "vulkan")) {
                setup_error = "renderer must be direct3d12, d3d12, or vulkan";
            }
        } else if ((!std::strcmp(a, "--width") || !std::strcmp(a, "--height")) && i + 1 < argc) {
            if (!integer(argv[++i], 1, 16384, !std::strcmp(a, "--width") ? single.width : single.height)) {
                setup_error = "invalid viewport dimension";
            }
        } else if (a[0] != '-' && !opts.path) opts.path = a;
        else setup_error = "unexpected argument or missing option value";
    }
    if (!opts.path && !setup_error) setup_error = "usage: inlay-dev test <entry-or-dir> [--design [--fix]] [--width px] [--height px] [--trace] [--json]";
    // Run once before any GPU initialization. Keep stdout reserved for the test report.
    if (!setup_error && fix && !design) setup_error = "--fix requires --design";
    if (!setup_error && design && dev_check_test_design(opts.path, fix) != 0)
        setup_error = "design check failed; see stderr for source diagnostics";
    if (!setup_error && !inlay_select_cli_renderer(opts.renderer)) setup_error = "could not select requested renderer";

    EtchContextDesc desc = etch_context_desc_default();
    desc.headless = true; desc.enable_os_a11y = false; desc.gpu_driver = opts.renderer;
    EtchContext* owner = nullptr;
    SDL_GPUDevice* shared = nullptr;
    char detail[512] = {};
    if (!setup_error) {
        const bool ready = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
        if (ready && matrix) {
            // The owner never runs a view. Each view gets a fresh VM, UI state and trace.
            owner = etch_create_context(&desc);
            if (owner) shared = etch_gpu_device(owner);
        }
        if (!ready || (matrix && !shared)) {
            SDL_strlcpy(detail, SDL_GetError(), sizeof(detail));
            setup_error = *detail ? detail : "could not initialize the test renderer";
        }
    }

    constexpr TestView views[] = {{320, 580, true}, {390, 640, false}, {768, 680, true},
                                  {1024, 720, false}, {1280, 760, true}, {1280, 760, false}};
    bool ok = true;
    if (matrix && opts.json) std::printf("{\"views\":[");
    const int count = matrix ? int(SDL_arraysize(views)) : 1;
    for (int i = 0; i < count; ++i) {
        const TestView& view = matrix ? views[i] : single;
        if (matrix && opts.json && i) std::printf(",");
        if (matrix && !opts.json) std::printf("%ux%u %s\n", view.width, view.height, view.light ? "light" : "dark");
        if (run_test_view(opts, view, desc, shared, setup_error)) ok = false;
    }
    if (matrix && opts.json) std::printf("],\"ok\":%s}\n", ok ? "true" : "false");
    if (owner) etch_destroy_context(owner);
    SDL_Quit();
    return ok ? 0 : 1;
}
