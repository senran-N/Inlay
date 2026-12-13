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
const driver = {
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
  move: (x, y) => call('move', x, y),
  async hover(q) {
    const b = await target(q);
    return driver.move(b.x + b.w / 2, b.y + b.h / 2);
  },
  async click(q) {
    const b = await target(q);
    return call('click', b.x + b.w / 2, b.y + b.h / 2);
  },
  async type(q, text) {
    if (q != null) await driver.click(q);
    return call('type', text);
  },
  key: (name, mods = {}) => call('key', name, (mods.ctrl ? 1 : 0) | (mods.shift ? 2 : 0) | (mods.alt ? 4 : 0) | (mods.super ? 8 : 0)),
  async scroll(q, dx, dy, frames = 1) {
    const b = await target(q);
    return call('scroll', b.x + b.w / 2, b.y + b.h / 2, dx, dy, frames);
  },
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
    EtchRenderTargetDesc target;
    InlaySurfaceViewDesc view;
    EtchFrameDesc frame;
    uint32_t frames, steps, passed, failed;
    uint64_t idle_ticks, ticks, slow_ticks;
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

bool integer(const char* s, uint32_t lo, uint32_t hi, uint32_t& out) {
    if (!*s || std::strspn(s, "0123456789") != std::strlen(s)) return false;
    unsigned long long n = std::strtoull(s, nullptr, 10);
    if (n < lo || n > hi) return false;
    out = static_cast<uint32_t>(n);
    return true;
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
        for (int i = 1; i <= ETCH_A11Y_GRID_CELL; ++i) {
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
            SDL_IOprintf(io, ",\"focused\":%s,\"selected\":%s,\"checked\":%s,\"expanded\":%s,\"disabled\":%s,\"invalid\":%s",
                (node.state_flags & ETCH_A11Y_STATE_FOCUSED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_SELECTED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_CHECKED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_EXPANDED) ? "true" : "false",
                (node.state_flags & ETCH_A11Y_STATE_DISABLED) ? "true" : "false",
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

bool action(Host& h, char** a, unsigned argc, SDL_IOStream* io) {
    auto is = [&](const char* op, unsigned n) { return argc == n && !std::strcmp(a[0], op); };
    uint32_t count = 0;
    double x = 0, y = 0, dx = 0, dy = 0, dt = 0;
    const uint64_t before = inlay_surface_stats(h.surface).js_ticks;
    const uint32_t start_frame = h.frames;
    if (is("viewport", 1)) return SDL_IOprintf(io, "{\"width\":%u,\"height\":%u}", h.frame.viewport_w, h.frame.viewport_h) > 0;
    if (is("hit", 4) && integer(a[1], 1, UINT32_MAX, count) && number(a[2], x) && number(a[3], y)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        EtchElementGeometry geometry{};
        const bool has_box = etch_element_geometry(count, &geometry);
        const auto& visible = geometry.visible_bounds;
        const bool inside = has_box && geometry.opacity > 0.f && visible.w > 0.f && visible.h > 0.f &&
            x >= visible.x && x < visible.x + visible.w && y >= visible.y && y < visible.y + visible.h;
        return SDL_IOprintf(io, "%s", inside && etch_hovered(count) ? "true" : "false") > 0;
    }
    if (is("find", 5) || is("all", 5)) return find(h, a, io, !std::strcmp(a[0], "all"));
    if (is("settle", 2)) {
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
    } else if (is("click", 3) && number(a[1], x) && number(a[2], y)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        h.frame.pointer_down = true;
        if (!step(h)) return false;
        h.frame.pointer_down = false;
        if (!step(h) || !step(h)) return false;
    } else if (is("scroll", 6) && number(a[1], x) && number(a[2], y) &&
               number(a[3], dx) && number(a[4], dy) && integer(a[5], 1, kMaxSteps, count)) {
        h.frame.pointer_pos = {float(x), float(y)};
        if (!step(h)) return false;
        h.frame.scroll_delta = {float(dx), float(dy)};
        for (uint32_t i = 0; i < count; ++i) if (!step(h)) return false;
        h.frame.scroll_delta = {};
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
    } else if (is("key", 3) && integer(a[2], 0, 15, count)) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.down = true;
        ev.key.key = key_code(a[1]);
        if (!ev.key.key) return SDL_SetError("unknown key '%s'", a[1]);
        ev.key.scancode = SDL_GetScancodeFromKey(ev.key.key, nullptr);
        ev.key.mod = static_cast<SDL_Keymod>(((count & 1u) ? SDL_KMOD_CTRL : 0) | ((count & 2u) ? SDL_KMOD_SHIFT : 0) |
            ((count & 4u) ? SDL_KMOD_ALT : 0) | ((count & 8u) ? SDL_KMOD_GUI : 0));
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
    const EtchFrameStats f = etch_frame_stats(h.ctx);
    return SDL_IOprintf(io, "{\"frames\":%u,\"jsTicks\":%llu,\"idleJsTicks\":%llu,\"slowTicks\":%llu,\"nodeCount\":%u,"
        "\"primCount\":%u,\"drawCalls\":%u,\"layoutMs\":%.6f,\"animations\":%u,\"nextTimerMs\":%d}", h.frames - start_frame, static_cast<unsigned long long>(s.js_ticks),
        static_cast<unsigned long long>(s.js_ticks - before), static_cast<unsigned long long>(s.slow_ticks),
        s.node_count, f.prim_count, f.draw_call_count, f.layout_ms, f.active_animations, inlay_surface_next_timer_ms(h.surface)) != 0;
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
        // Copy the borrowed payload before advancing frames or completing any request.
        char* a[6] = {};
        unsigned argc = 0;
        size_t p = 0;
        EtchStr json = ev.payload_json;
        bool valid = json.length >= 3 && json.chars[p++] == '[';
        while (valid && p < json.length && json.chars[p] != ']') {
            if (argc == 6 || (argc && json.chars[p++] != ',')) { valid = false; break; }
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
            if (!h.surface || !run_case_file(h, entry, opts.trace)) {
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
                h.ticks += stats.js_ticks; h.slow_ticks += stats.slow_ticks; h.nodes = stats.node_count;
                inlay_surface_destroy(h.surface);
            }
            SDL_free(full_path);
        }
        if (dir && paths && !found_entry && !h.failed)
            record(h, path, false, "no *.test.js, *.test.jsx, *.test.ts, or *.test.tsx files in directory");
        SDL_free(paths);
    } else if (h.results) record(h, path ? path : "arguments", false, setup_error ? setup_error : SDL_GetError());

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
            "\"js_ticks\":%llu,\"idle_js_ticks\":%llu,\"slow_ticks\":%llu,\"node_count\":%u,\"draw_call_count\":%u,"
            "\"layout_p50_us\":%.3f,\"layout_p95_us\":%.3f,\"layout_p99_us\":%.3f,"
            "\"gpu_p50_us\":%.3f,\"gpu_p95_us\":%.3f,\"gpu_p99_us\":%.3f,"
            "\"peak_working_set_bytes\":%llu,\"peak_vram_bytes\":%llu,\"tests\":[",
            width, height, light ? "light" : "dark", opts.reduced ? "true" : "false",
            ok ? "true" : "false", driver, h.passed, h.failed, h.frames,
            static_cast<unsigned long long>(h.ticks), static_cast<unsigned long long>(h.idle_ticks),
            static_cast<unsigned long long>(h.slow_ticks), h.nodes, h.last_draw_calls, pct.layout_p50_us, pct.layout_p95_us, pct.layout_p99_us,
            pct.gpu_p50_us, pct.gpu_p95_us, pct.gpu_p99_us, static_cast<unsigned long long>(pct.peak_working_set_bytes),
            static_cast<unsigned long long>(pct.peak_vram_bytes)) &&
            (!len || SDL_WriteIO(report, stream_data(h.results), len) == len) && SDL_IOprintf(report, "]}\n");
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
    bool matrix = false;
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
        if (!std::strcmp(a, "--reduced-motion")) opts.reduced = true;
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
    if (!opts.path && !setup_error) setup_error = "usage: inlay-dev test <entry-or-dir> [--width px] [--height px] [--trace] [--json]";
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
