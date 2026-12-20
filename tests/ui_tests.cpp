#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#undef near
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_properties.h>
#endif
#include <inlay/inlay_c.h>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include "../src/inlay_bundle_format.h"
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_iostream.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
// ASan instruments the allocator teardown after the VM deadline fires.
// Keep the production wall-clock budget strict in uninstrumented builds.
#if defined(__SANITIZE_ADDRESS__)
constexpr double native_conversion_limit_ms = 400;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr double native_conversion_limit_ms = 400;
#else
constexpr double native_conversion_limit_ms = 40;
#endif
#else
constexpr double native_conversion_limit_ms = 40;
#endif
bool check(bool value, const char *message) {
    if (!value)
        std::printf("FAIL: %s\n", message);
    return value;
}
bool write_file(const char *path, const char *source) {
    FILE *file = nullptr;
#ifdef _WIN32
    if (fopen_s(&file, path, "wb"))
        return false;
#else
    file = std::fopen(path, "wb");
    if (!file)
        return false;
#endif
    const auto size = std::strlen(source);
    const bool ok = std::fwrite(source, 1, size, file) == size;
    return std::fclose(file) == 0 && ok;
}
void action(InlaySurface *surface, EtchStr payload, void *user) {
    ++*static_cast<int *>(user);
    if (payload.length)
        inlay_surface_set_state_json(surface, ETCH_STR_LIT("{\"count\":9}"));
}
bool span_table_lifetime(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    auto* surface = inlay_surface_create(ctx, &desc);
    if (!surface) return false;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("span-test");
    view.width_px = 320;
    view.height_px = 180;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 320;
    frame.viewport_h = 180;
    auto draw = [&]() {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surface, &view);
        etch_end_frame(ctx);
    };
    bool ok = check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.table({id:'t',columns:['A','B'],cellIdPrefix:'sheet',"
        "spanCells:[{row:0,column:0,colSpan:2,text:'merged'}]});}")), "load merged table");
    draw();
    const uint32_t id = inlay_surface_resolve_element_id(surface, "sheet-c0-0");
    ok &= check(id && inlay_surface_resolve_element_id(surface, "sheet-resizer-0"), "resolve table children");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.table({columns:['A'],rows:[['B']],spanCells:[{row:0,column:0}]});}")),
        "reject mixed rows and spanCells");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.table({columns:['A','B'],spanCells:["
        "{row:0,column:0,colSpan:2},{row:0,column:1}]});}")), "reject overlapping spans before commit");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.table({columns:['A'],spanCells:[{row:32767,column:0}]});}")),
        "reject unrepresentable span row");
    ok &= check(inlay_surface_resolve_element_id(surface, "sheet-c0-0") == id, "failed replacement keeps live aliases");
    ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT("function render(){return ui.text('gone');}")),
                "remove merged table");
    ok &= check(!inlay_surface_resolve_element_id(surface, "sheet-c0-0"), "discard aliases on script replacement");
    draw();
    ok &= check(!inlay_surface_resolve_element_id(surface, "sheet-resizer-0"), "discard aliases on redraw");
    ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.hoverCard({id:'help'},ui.text('Trigger'),ui.text('Details'));}")),
        "load hover card");
    draw();
    const EtchRect trigger = etch_element_bounds(inlay_surface_resolve_element_id(surface, "help"));
    ok &= check(trigger.w > 0 && trigger.h > 0, "resolve the visible hover card trigger");
    inlay_surface_destroy(surface);
    return ok;
}
bool reactive_controls(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *surface = inlay_surface_create(ctx, &desc);
    if (!surface)
        return false;
    bool ok = check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(s){return h('box',{axis:'column',width:200,bg:'var(--etch-border-subtle)'},"
        "h('input',{value:s.query||'',placeholder:'Filter...',onChange:'setQuery',width:-1}),"
        "h('input',{value:'other'}),h('toggle',{label:'Live',checked:!!s.live,onChange:'setLive'}),"
        "h('text',{text:'status',color:'var(--etch-text-muted)'}));}"
        "function onEvent(n,v,s){if(n==='setQuery')s.query=v;if(n==='setLive')s.live=v;}")),
        "input and toggle script");
    uint32_t count = 0;
    const auto *nodes = inlay_surface_nodes(surface, &count);
    if (count != 5 || nodes[1].kind != INLAY_UI_INPUT || nodes[3].kind != INLAY_UI_TOGGLE) {
        inlay_surface_destroy(surface);
        return check(false, "input and toggle cached nodes");
    }
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("reactive-controls");
    view.width_px = 300;
    view.height_px = 200;
    const uint32_t root = etch_id_index(view.id,nodes[0].id);
    const uint32_t input = etch_id_index(root,nodes[1].id);
    const uint32_t toggle = etch_id_index(root,nodes[3].id);
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 300;frame.viewport_h = 200;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surface, &view);
        etch_end_frame(ctx);
    };
    const auto ticks = [&] { return inlay_surface_stats(surface).js_ticks; };
    const auto before = ticks();
    step();step();
    ok &= check(ticks() == before, "idle controls run zero JS ticks");
    ok &= check(etch_element_bounds(input).w >= 199, "input grow width");
    ok &= check(etch_perform_a11y_action(input, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr),
                "focus input");
    step();
    SDL_Event event = {};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.text = "拼";
    event.edit.start = 1;
    etch_process_event(ctx, &event);
    step();
    ok &= check(ticks() == before, "IME composition runs zero JS ticks");
    event = {};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.text = "拼\"\\";
    etch_process_event(ctx, &event);
    step();
    ok &= check(ticks() == before+1, "committed edit dispatched once");
    auto json = inlay_surface_state_json(surface);
    ok &= check(json.chars && !std::strcmp(json.chars, "{\"query\":\"拼\\\"\\\\\"}"),
                "JSON quotes, backslash and UTF-8 survive input");
    event.text.text = "字";
    etch_process_event(ctx, &event);
    step();
    json = inlay_surface_state_json(surface);
    ok &= check(ticks() == before+2 && json.chars &&
                !std::strcmp(json.chars, "{\"query\":\"拼\\\"\\\\字\"}"),
                "successive controlled edits preserve caret and text");
    ok &= check(etch_perform_a11y_action(toggle, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "activate toggle");
    step();step();
    json = inlay_surface_state_json(surface);
    ok &= check(ticks() == before+3 && json.chars && std::strstr(json.chars, "\"live\":true"),
                "toggle dispatches true once");
    ok &= check(etch_perform_a11y_action(toggle, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "activate toggle again");
    step();step();
    json = inlay_surface_state_json(surface);
    ok &= check(ticks() == before+4 && json.chars && std::strstr(json.chars, "\"live\":false"),
                "toggle dispatches false once");
    for (uint32_t i = 0; i < 16; ++i)
        step();
    ok &= check(ticks() == before+4, "controls return to idle without JS ticks");
    inlay_surface_destroy(surface);
    return ok;
}
bool has_rect_prim(EtchContext *ctx, EtchRect bounds, uint32_t fill_rgba, uint32_t border_rgba, bool want_radius) {
    for (uint32_t i = 0; i < etch_frame_prim_count(ctx); ++i) {
        EtchPrim prim = {};
        if (!etch_get_frame_prim(ctx, i, &prim))
            continue;
        if (prim.bounds.x < bounds.x - 1.f || prim.bounds.y < bounds.y - 1.f ||
            prim.bounds.x + prim.bounds.z > bounds.x + bounds.w + 1.f ||
            prim.bounds.y + prim.bounds.w > bounds.y + bounds.h + 1.f)
            continue;
        const bool fill_ok = !fill_rgba || prim.style.y == fill_rgba;
        const bool border_ok = !border_rgba || prim.style.z == border_rgba;
        const bool rad_ok = !want_radius || prim.payload.z != 0;
        if (fill_ok && border_ok && rad_ok)
            return true;
    }
    return false;
}
bool has_text_prim(EtchContext *ctx, EtchRect bounds, uint32_t color_rgba) {
    for (uint32_t i = 0; i < etch_frame_prim_count(ctx); ++i) {
        EtchPrim prim = {};
        if (!etch_get_frame_prim(ctx, i, &prim))
            continue;
        if (prim.bounds.x >= bounds.x - 1.f && prim.bounds.y >= bounds.y - 1.f &&
            prim.bounds.x + prim.bounds.z <= bounds.x + bounds.w + 1.f &&
            prim.bounds.y + prim.bounds.w <= bounds.y + bounds.h + 1.f &&
            prim.style.y == color_rgba)
            return true;
    }
    return false;
}
bool styled_surface_controls(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *surface = inlay_surface_create(ctx, &desc);
    if (!surface)
        return false;
    bool ok = check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(s){return h('box',{id:'root',axis:'column',width:320,height:240,"
        "bg:'#123456',borderColor:'#abcdef',borderBottom:3,radius:12,alignY:'bottom',padding:10,gap:8},"
        "h('button',{id:'btn',text:'Save',bg:'#224466',color:'#fefefe',borderColor:'#ff3366',borderWidth:2,"
        "radius:10,width:140,height:44,fontSize:16,padding:8,onClick:'save'}),"
        "h('button',{id:'flat',text:'Flat',bg:'#335577',color:'#11ffee',radius:6,width:110,height:36}),"
        "h('input',{id:'inp',value:'abc',bg:'#102030',color:'#eeeeee',borderColor:'#44cc88',borderWidth:2,"
        "radius:8,width:200,height:42,fontSize:14,padding:6}));}"
        "function onEvent(n,v,s){if(n==='save')s.saved=(s.saved||0)+1;}")),
        "styled surface script");
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("styled-surface");
    view.width_px = 400;
    view.height_px = 300;
    uint32_t count = 0;
    const auto *nodes = inlay_surface_nodes(surface, &count);
    if (count != 4) {
        inlay_surface_destroy(surface);
        return check(false, "styled node count");
    }
    const uint32_t root_id = etch_id_index(view.id, nodes[0].id);
    const uint32_t btn_id = etch_id_index(root_id, nodes[1].id);
    const uint32_t flat_id = etch_id_index(root_id, nodes[2].id);
    const uint32_t inp_id = etch_id_index(root_id, nodes[3].id);
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 400;
    frame.viewport_h = 300;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    const auto root_b = etch_element_bounds(root_id);
    const auto btn_b = etch_element_bounds(btn_id);
    const auto flat_b = etch_element_bounds(flat_id);
    const auto inp_b = etch_element_bounds(inp_id);
    ok &= check(root_b.w == 320 && root_b.h == 240, "styled box dimensions");
    ok &= check(btn_b.w == 140 && btn_b.h == 44, "styled bordered button dimensions");
    ok &= check(flat_b.w == 110 && flat_b.h == 36, "styled flat button dimensions");
    ok &= check(inp_b.w == 200 && inp_b.h == 42, "styled input dimensions");
    ok &= check(inp_b.y + inp_b.h >= root_b.y + root_b.h - 11.f, "box alignY bottom positions last child at bottom");
    const uint32_t box_bg = etch_color_pack_rgba8(etch_rgba8(0x12, 0x34, 0x56, 255));
    const uint32_t box_border = etch_color_pack_rgba8(etch_rgba8(0xab, 0xcd, 0xef, 255));
    const uint32_t btn_bg = etch_color_pack_rgba8(etch_rgba8(0x22, 0x44, 0x66, 255));
    const uint32_t btn_fg = etch_color_pack_rgba8(etch_rgba8(0xfe, 0xfe, 0xfe, 255));
    const uint32_t btn_border = etch_color_pack_rgba8(etch_rgba8(0xff, 0x33, 0x66, 255));
    const uint32_t flat_bg = etch_color_pack_rgba8(etch_rgba8(0x33, 0x55, 0x77, 255));
    const uint32_t flat_fg = etch_color_pack_rgba8(etch_rgba8(0x11, 0xff, 0xee, 255));
    const uint32_t inp_bg = etch_color_pack_rgba8(etch_rgba8(0x10, 0x20, 0x30, 255));
    const uint32_t inp_fg = etch_color_pack_rgba8(etch_rgba8(0xee, 0xee, 0xee, 255));
    const uint32_t inp_border = etch_color_pack_rgba8(etch_rgba8(0x44, 0xcc, 0x88, 255));
    ok &= check(has_rect_prim(ctx, root_b, box_bg, 0, true), "box bg and radius");
    ok &= check(has_rect_prim(ctx, root_b, box_border, 0, false), "box borderBottom color");
    ok &= check(has_rect_prim(ctx, btn_b, btn_bg, btn_border, true), "bordered button bg, border and radius");
    ok &= check(has_text_prim(ctx, btn_b, btn_fg), "bordered button text color");
    ok &= check(has_rect_prim(ctx, flat_b, flat_bg, 0, true), "flat button bg and radius");
    ok &= check(has_text_prim(ctx, flat_b, flat_fg), "flat button text color");
    ok &= check(has_rect_prim(ctx, inp_b, inp_bg, inp_border, true), "input bg, border and radius");
    ok &= check(has_text_prim(ctx, inp_b, inp_fg), "input text color");
    ok &= check(etch_perform_a11y_action(btn_id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "press styled bordered button");
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    const auto json = inlay_surface_state_json(surface);
    ok &= check(json.chars && std::strstr(json.chars, "\"saved\":1"), "styled button onClick fires");
    inlay_surface_destroy(surface);
    return ok;
}
uint32_t find_surface_eid(const InlayUiNode *nodes, uint32_t count, uint32_t view_id,
                          const char *name);
bool custom_widget_surface_props(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *surface = inlay_surface_create(ctx, &desc);
    if (!surface)
        return false;
    bool ok = check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(s){return h('box',{id:'root',axis:'column',width:320,height:200,gap:8,windowDragPassthrough:true},"
        "h('toggle',{id:'sw',label:'Compact',checked:!!s.on,width:24,height:16,trackRadius:4,thumbRadius:2,thumbPadding:2,borderWidth:0.5,onChange:'flip'}),"
        "h('toggle',{id:'sw_bare',checked:true,width:24,height:16,trackRadius:4,thumbRadius:2,thumbPadding:2,borderWidth:0.5}),"
        "h('input',{id:'inp',value:s.msg||'',multiline:true,submitOnEnter:true,width:240,height:64}),"
        "h('split',{id:'sp',ratio:0.4,dividerSize:1,dividerHit:6,showGrip:false,width:280,height:80},"
        "h('text',{text:'L'}),h('text',{text:'R'})));}"
        "function onEvent(n,v,s){if(n==='flip')s.on=v;}")),
        "custom widget surface props script");
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("custom-widget-props");
    view.width_px = 360;
    view.height_px = 240;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 360;
    frame.viewport_h = 240;
    const uint64_t ticks0 = inlay_surface_stats(surface).js_ticks;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    ok &= check(inlay_surface_stats(surface).js_ticks == ticks0,
                "custom widget props stay zero-tick idle");
    ok &= check(etch_frame_prim_count(ctx) > 0, "custom widget props emit GPU primitives");
    uint32_t sw_cnt = 0u;
    const auto *sw_nodes = inlay_surface_nodes(surface, &sw_cnt);
    const EtchRect sw_b = etch_element_bounds(find_surface_eid(sw_nodes, sw_cnt, view.id, "sw_bare"));
    ok &= check(sw_b.w >= 23.5f && sw_b.w <= 25.0f && sw_b.h >= 15.5f && sw_b.h <= 17.0f,
                "toggle width/height props size track to 24x16");
    inlay_surface_destroy(surface);
    return ok;
}
bool expanded_surface_primitives(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *surface = inlay_surface_create(ctx, &desc);
    if (!surface)
        return false;
    bool ok = check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(s){return ui.scroll({id:'scr',width:280,height:160,padding:8,gap:6,scrollY:true},"
        "ui.badge({id:'bdg',text:'beta',bg:'#224488',color:'#eef4ff'}),"
        "ui.divider({id:'div',color:'#445566'}),"
        "ui.progress({id:'prg',value:s.gain||50,min:0,max:100,width:240,height:14,color:'#33cc88',bg:'#1a2230'}),"
        "ui.slider({id:'sld',label:'Gain',value:s.gain||50,min:0,max:100,step:10,width:240,action:'setGain'}),"
        "ui.image({id:'img',alt:'cover',width:64,height:48,opacity:0.75}));}"
        "function onEvent(n,v,s){if(n==='setGain')s.gain=v;}")),
        "expanded ui primitives script");
    uint32_t count = 0;
    const auto *nodes = inlay_surface_nodes(surface, &count);
    if (count != 6 || nodes[0].kind != INLAY_UI_SCROLL || nodes[1].kind != INLAY_UI_BADGE ||
        nodes[2].kind != INLAY_UI_DIVIDER || nodes[3].kind != INLAY_UI_PROGRESS ||
        nodes[4].kind != INLAY_UI_SLIDER || nodes[5].kind != INLAY_UI_IMAGE) {
        inlay_surface_destroy(surface);
        return check(false, "expanded ui node kinds");
    }
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("expanded-ui");
    view.width_px = 320;
    view.height_px = 220;
    const uint32_t scr_id = etch_id_index(view.id, nodes[0].id);
    const uint32_t bdg_id = etch_id_index(scr_id, nodes[1].id);
    const uint32_t div_id = etch_id_index(scr_id, nodes[2].id);
    const uint32_t prg_id = etch_id_index(scr_id, nodes[3].id);
    const uint32_t sld_id = etch_id_index(scr_id, nodes[4].id);
    const uint32_t img_id = etch_id_index(scr_id, nodes[5].id);
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 320;
    frame.viewport_h = 220;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    const auto scr_b = etch_element_bounds(scr_id);
    const auto bdg_b = etch_element_bounds(bdg_id);
    const auto div_b = etch_element_bounds(div_id);
    const auto prg_b = etch_element_bounds(prg_id);
    const auto sld_b = etch_element_bounds(sld_id);
    const auto img_b = etch_element_bounds(img_id);
    ok &= check(scr_b.w == 280 && scr_b.h == 160, "scroll dimensions");
    ok &= check(bdg_b.w > 16 && bdg_b.h > 12, "badge dimensions");
    ok &= check(div_b.h == 1 && div_b.w > 100, "divider dimensions");
    ok &= check(prg_b.w == 240 && prg_b.h == 14, "progress dimensions");
    ok &= check(sld_b.w == 240 && sld_b.h > 16, "slider dimensions");
    ok &= check(img_b.w == 64 && img_b.h == 48, "image placeholder dimensions");
    const uint64_t idle_before = inlay_surface_stats(surface).js_ticks;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    ok &= check(inlay_surface_stats(surface).js_ticks == idle_before, "expanded primitives idle zero ticks");
    ok &= check(etch_perform_a11y_action(sld_id, ETCH_A11Y_ACT_INCREMENT, 0, {}, ctx, nullptr),
                "increment slider via a11y");
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    const auto json = inlay_surface_state_json(surface);
    ok &= check(json.chars && std::strstr(json.chars, "\"gain\":60") != nullptr,
                "slider increment updates state via action");
    ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.image({spriteId:4294967295,iconId:65534,width:32,height:32});}")),
        "max valid spriteId and iconId");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.image({spriteId:4294967296});}")),
        "out-of-range spriteId rejected");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.image({iconId:65535});}")),
        "invalid iconId rejected");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.image({spriteId:1.5});}")),
        "fractional spriteId rejected");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
        "function render(){return ui.slider({value:1e100});}")),
        "overflow float slider value rejected");
    inlay_surface_destroy(surface);
    return ok;
}
bool i2_reactive_reconciler_upgrades(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;
    bool ok = check(inlay_surface_next_timer_ms(nullptr) == -1 && inlay_surface_next_timer_ms(s) == -1,
                    "no timers returns -1");
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 400;
    frame.viewport_h = 300;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("i2-reconciler");
    view.width_px = 360;
    view.height_px = 260;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    // 1. Zero-idle timer deadline: 5000ms timer reports remaining ms without spinning redraws.
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "setTimeout(()=>{state.fired=true},5000);"
        "function render(){return ui.text('wait');}")),
        "future timer script");
    for (int i = 0; i < 6; ++i)
        step();
    const int32_t next_ms = inlay_surface_next_timer_ms(s);
    ok &= check(next_ms > 1000 && next_ms <= 5000, "next_timer_ms reports future deadline");
    ok &= check(!etch_needs_redraw(ctx), "future timer settles idle without busy-spin");

    // 2. Sibling-scoped & keyed node ID stability across conditional mount/unmount and list prepend.
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(st){"
        "const items=st.prepend?['z','a','b']:['a','b'];"
        "return ui.box({axis:'column'},"
        "  st.banner?ui.text('Banner'):null,"
        "  ui.input({value:st.q||'',onChange:v=>{st.q=v}}),"
        "  ...items.map(k=>ui.text({key:k,text:k})));}"
        "function onEvent(n,v,st){if(n==='banner')st.banner=v;if(n==='prepend')st.prepend=v;}")),
        "keyed/sibling script");
    uint32_t cnt = 0;
    const auto *n0 = inlay_surface_nodes(s, &cnt);
    ok &= check(cnt == 4 && n0[1].kind == INLAY_UI_INPUT, "initial sibling/keyed count");
    const uint32_t input_id_before = cnt >= 4 ? n0[1].id : 0u;
    const uint32_t key_a_before = cnt >= 4 ? n0[2].id : 0u;
    const uint32_t root_eid = etch_id_index(view.id, n0[0].id);
    const uint32_t inp_eid = etch_id_index(root_eid, input_id_before);
    step();
    ok &= check(etch_perform_a11y_action(inp_eid, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr),
                "focus sibling input");
    step();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("banner"), ETCH_STR_LIT("true")),
                "mount conditional sibling before input");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("prepend"), ETCH_STR_LIT("true")),
                "prepend keyed item before 'a'");
    const auto *n1 = inlay_surface_nodes(s, &cnt);
    ok &= check(cnt == 6 && n1[2].kind == INLAY_UI_INPUT && n1[2].id == input_id_before,
                "conditional mount keeps input node ID invariant");
    ok &= check(cnt == 6 && n1[4].id == key_a_before,
                "keyed list prepend keeps 'a' node ID invariant");
    step();
    // Typing into the still-focused input exercises both focus preservation AND closure onChange!
    SDL_Event ev = {};
    ev.type = SDL_EVENT_TEXT_INPUT;
    ev.text.text = "ok";
    etch_process_event(ctx, &ev);
    step();
    const auto st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"q\":\"ok\"") != nullptr,
                "focus preserved across conditional mount + closure onChange fires");

    // 3. First-class JS closures + useState hook + event batching (2 widgets -> 1 JS tick).
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "clear state for hooks");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){"
        "const [count,setCount]=useState(10);"
        "const [on,setOn]=useState(false);"
        "return ui.box({axis:'column'},"
        "  ui.text('C='+count+','+(on?'Y':'N')),"
        "  ui.button({text:'+1',onClick:()=>setCount(c=>c+1)}),"
        "  ui.toggle({label:'Flag',checked:on,onChange:v=>setOn(v)}));}")),
        "useState + closure script");
    const auto *hn = inlay_surface_nodes(s, &cnt);
    ok &= check(cnt == 4 && hn[1].text.length == 6 && !std::memcmp(hn[1].text.chars, "C=10,N", 6),
                "useState initial render");
    const uint32_t hroot = etch_id_index(view.id, hn[0].id);
    const uint32_t hbtn = etch_id_index(hroot, hn[2].id);
    const uint32_t htog = etch_id_index(hroot, hn[3].id);
    step();
    const uint64_t ticks_before_batch = inlay_surface_stats(s).js_ticks;
    // Trigger BOTH button press and toggle press in the same frame!
    ok &= check(etch_perform_a11y_action(hbtn, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "queue hook button press");
    ok &= check(etch_perform_a11y_action(htog, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "queue hook toggle press");
    step();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_batch + 1,
                "multiple widget events batch into 1 JS tick");
    hn = inlay_surface_nodes(s, &cnt);
    ok &= check(cnt == 4 && hn[1].text.length == 6 && !std::memcmp(hn[1].text.chars, "C=11,Y", 6),
                "useState closures updated both states");
    const auto clean_state = inlay_surface_state_json(s);
    ok &= check(clean_state.length == 2 && !std::memcmp(clean_state.chars, "{}", 2),
                "useState does not pollute state JSON");

    // 4. Lazy state JSON serialization: 3 dispatches do NOT invoke toJSON until state_json() is read.
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "let ser=0;state.n=0;state.toJSON=()=>{ser++;return {n:state.n,ser};};"
        "function render(st){return ui.text(String(st.n));}"
        "function onEvent(name,v,st){if(name==='inc')st.n++;}")),
        "lazy state serialization script");
    for (int i = 0; i < 3; ++i)
        ok &= inlay_surface_dispatch(s, ETCH_STR_LIT("inc"), ETCH_STR_LIT("null"));
    const auto lazy_json = inlay_surface_state_json(s);
    ok &= check(lazy_json.chars && std::strstr(lazy_json.chars, "\"n\":3") != nullptr &&
                    std::strstr(lazy_json.chars, "\"ser\":2") != nullptr,
                "state JSON serialized lazily on read, not per dispatch tick");

    inlay_surface_destroy(s);
    return ok;
}
struct SlotProbe {
    InlaySurface *expected_surface;
    uint32_t calls;
    uint32_t last_eid;
    float last_w, last_h;
    char last_props[128];
    const char *deferred_state_json;
    bool deferred_set_ok;
    bool deferred_reenter_blocked;
};
void slot_probe_cb(InlaySurface *surface, uint32_t element_id, float width_px, float height_px,
                   EtchStr props_json, void *user) {
    auto *p = static_cast<SlotProbe *>(user);
    if (surface == p->expected_surface)
        ++p->calls;
    p->last_eid = element_id;
    p->last_w = width_px;
    p->last_h = height_px;
    const uint32_t n = props_json.length < sizeof(p->last_props) - 1u
                           ? props_json.length
                           : uint32_t(sizeof(p->last_props) - 1u);
    if (props_json.chars && n > 0u)
        std::memcpy(p->last_props, props_json.chars, n);
    p->last_props[n] = '\0';
    if (p->deferred_state_json) {
        const char *json = p->deferred_state_json;
        p->deferred_state_json = nullptr;
        p->deferred_set_ok = inlay_surface_set_state_json(
            surface, {json, uint32_t(std::strlen(json)), false});
        p->deferred_reenter_blocked =
            !inlay_surface_dispatch(surface, ETCH_STR_LIT("noop"), ETCH_STR_LIT("null"));
    }
    auto box = etch_box_desc_default();
    box.width = etch_sizing_grow(0, 0);
    box.height = etch_sizing_grow(0, 0);
    etch_begin_box(&box);
    etch_text(ETCH_STR_LIT("Native slot"), nullptr);
    etch_end_box();
}
uint32_t find_surface_eid_rec(const InlayUiNode *nodes, uint32_t count, uint32_t idx,
                              uint32_t parent_eid, uint32_t target_node_id) {
    if (idx >= count)
        return 0u;
    const uint32_t eid = etch_id_index(parent_eid, nodes[idx].id);
    if (nodes[idx].id == target_node_id)
        return eid;
    for (uint32_t c = nodes[idx].first_child; c < count; c = nodes[c].next_sibling) {
        if (const uint32_t found = find_surface_eid_rec(nodes, count, c, eid, target_node_id))
            return found;
    }
    return 0u;
}
uint32_t find_surface_eid(const InlayUiNode *nodes, uint32_t count, uint32_t view_id,
                          const char *name) {
    return count ? find_surface_eid_rec(nodes, count, 0u, view_id, etch_id(name)) : 0u;
}
bool has_node_kind(const InlayUiNode *nodes, uint32_t count, InlayUiKind kind) {
    for (uint32_t i = 0; i < count; ++i)
        if (nodes[i].kind == kind)
            return true;
    return false;
}
bool str_eq(EtchStr s, const char *lit) {
    const size_t n = std::strlen(lit);
    return s.chars && s.length == n && !std::memcmp(s.chars, lit, n);
}

bool sortable_interactions(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* image_dir) {
    InlaySurface* s = inlay_surface_create(ctx, &desc);
    if (!s) return false;
    bool ok = true;
    constexpr char app[] = R"JS(
function render(st) {
  const lists = st.lists || [Array.from({length:50},(_,i)=>'r'+i),[],['other']];
  const event = e => {
    const next = lists.map(l=>l.slice());
    const row = next[Number(e.fromList)].splice(e.from,1)[0];
    next[Number(e.toList)].splice(e.to,0,row);
    state.lists = next; state.last = e; state.count = (state.count || 0) + 1;
  };
  return <Row id="board" width={600} height={840} gap={8}>
    {lists.map((rows,n)=><Sortable key={String(n)} id={'lane'+n} listId={String(n)}
        group={n===2?'other':'work'} width={180} height={820} bg="#182233" onReorder={event}>
      {rows.map(k=><SortableItem id={k} key={k} itemId={k} height={16} width={175} bg={k==='r0'?'#13bc62':'#455d78'}>
        <Text size={10}>{k}</Text></SortableItem>)}
    </Sortable>)}
  </Row>;
}
)JS";
    ok &= check(inlay_surface_set_script(s, {app, uint32_t(sizeof(app)-1), true}), "sortable: TSX mounts");
    auto frame = etch_frame_desc_default(); frame.viewport_w = 600; frame.viewport_h = 840; frame.dt_seconds=1.f/60.f;
    auto view = inlay_surface_view_desc_default(); view.id = etch_id("sortable-review"); view.width_px=600; view.height_px=840;
    const auto step = [&](float x=-2.f,float y=-2.f,bool down=false) {
        frame.pointer_pos = {x,y}; frame.pointer_down=down;
        etch_begin_frame(ctx,&frame); inlay_surface_view(s,&view); etch_end_frame(ctx);
    };
    const auto eid = [&](const char* name) {
        uint32_t n=0; const auto* nodes=inlay_surface_nodes(s,&n); return find_surface_eid(nodes,n,view.id,name);
    };
    const auto rect = [&](const char* name) {return etch_element_bounds(eid(name));};
    const auto state_has = [&](const char* key) {
        const auto value = inlay_surface_state_json(s); return value.chars && std::strstr(value.chars,key) != nullptr;
    };
    const auto image = [&](const char* name) {
        if (image_dir) {
            char path[1024]; std::snprintf(path,sizeof(path),"%s/%s.png",image_dir,name);
            ok &= check(etch_render_headless_png(ctx,600,840,path,etch_color_black(255)),"sortable: capture PNG");
        }
    };
    step(); step(); step();
    const auto a=rect("r0"), b=rect("r3"), empty=rect("lane1"), reject=rect("lane2");
    ok &= check(a.w>=170 && a.h>=15 && b.y>a.y+35 && empty.x>a.x+100,"sortable: original slots and empty lane are visible");
    const float x=a.x+4, start=a.y+a.h*.5f, end=b.y+b.h*.85f;
    step(x,start,false); step(x,start,true);
    const auto js0=inlay_surface_stats(s).js_ticks;
    double samples[60]{};
    for (int f=0;f<60;++f) {
        step(x,start+(end-start)*float(f+1)/60.f,true);
        samples[f]=1000.0*etch_frame_stats(ctx).layout_ms;
    }
    std::qsort(samples,60,sizeof(double),[](const void* lhs,const void* rhs) {
        const double va=*static_cast<const double*>(lhs), vb=*static_cast<const double*>(rhs);
        return va<vb?-1:va>vb?1:0;
    });
    const auto drag_ticks=inlay_surface_stats(s).js_ticks-js0;
    std::printf("SORTABLE_TRACE items=50 drag_frames=60 js_ticks=%llu layout_p95_us=%.3f\n",
        static_cast<unsigned long long>(drag_ticks),samples[56]);
    ok &= check(drag_ticks==0 && samples[56]<=1500.0,"sortable: 60-frame drag runs no JS and stays within layout budget");
    const auto picked_pixel = [&]() {
        bool green=false;
        auto capture=etch_read_pixels_desc_default();capture.frame_width=600;capture.frame_height=840;
        capture.x=static_cast<uint32_t>(a.x+150);capture.y=static_cast<uint32_t>(end);capture.width=capture.height=1;
        capture.user_data=&green;
        capture.receive=[](const uint8_t* rgba,uint32_t w,uint32_t h,uint32_t,void* data) {
            *static_cast<bool*>(data)=w==1 && h==1 && rgba[1]>2*rgba[0] && 4*rgba[1]>5*rgba[2]; return true;
        };
        return etch_render_headless_pixels(ctx,&capture) && green;
    };
    ok &= check(picked_pixel(),"sortable: held card is painted at the pointer");
    image("dragging");
    step(x,end);
    ok &= check(picked_pixel(),"sortable: release frame retains exactly the picked card at the pointer");
    for(int i=0;i<55;i++) step();
    ok &= check(state_has("\"count\":1") && state_has("\"from\":0") && state_has("\"to\":3") &&
                state_has("\"item\":\"r0\""),"sortable: release after crossing three siblings sends exactly one reorder");
    ok &= check(rect("r1").y < rect("r0").y && rect("r0").x<a.x+2,"sortable: final slot has no floating offset");
    image("settled");
    auto card=rect("r0"); step(card.x+4,card.y+4); step(card.x+4,card.y+4,true);
    step(empty.x+12,empty.y+16,true);step(empty.x+12,empty.y+16);for(int i=0;i<55;i++) step();
    ok &= check(state_has("\"count\":2") && state_has("\"toList\":\"1\"") && state_has("\"to\":0") &&
                rect("r0").x>=empty.x-1,"sortable: cross-container drop into an empty lane");
    card=rect("r0");step(card.x+4,card.y+4);step(card.x+4,card.y+4,true);
    step(reject.x+10,reject.y+20,true);step(reject.x+10,reject.y+20);for(int i=0;i<40;i++) step();
    ok &= check(state_has("\"count\":2") && std::fabs(rect("r0").x-empty.x)<2,"sortable: foreign group refused");
    card=rect("r1"); step(card.x+4,card.y+4);step(card.x+4,card.y+4,true);
    step(card.x+4,card.y+47,true);
    SDL_Event key{};key.type=SDL_EVENT_KEY_DOWN;key.key.key=SDLK_ESCAPE;etch_process_event(ctx,&key);
    step(card.x+4,card.y+47,true);step(card.x+4,card.y+47);for(int i=0;i<40;i++) step();
    ok &= check(state_has("\"count\":2") && std::fabs(rect("r1").y-card.y)<2,"sortable: Escape restores the original slot without a callback");
    etch_request_focus(eid("r1")); step();
    key={};key.type=SDL_EVENT_KEY_DOWN;key.key.key=SDLK_DOWN;key.key.mod=SDL_KMOD_ALT;etch_process_event(ctx,&key);
    frame.key_mods=ETCH_MOD_ALT;step();frame.key_mods=0;for(int i=0;i<40;i++) step();
    ok &= check(state_has("\"count\":3") && state_has("\"item\":\"r1\"") && state_has("\"to\":1"),"sortable: Alt+Down moves focused item");
    auto prefs=etch_system_preferences(ctx); prefs.reduced_motion=true;
    etch_set_system_preferences_override(ctx,&prefs);step();step();card=rect("r1");
    step(card.x+4,card.y+4,true);step(card.x+4,card.y+29,true);step(card.x+4,card.y+29);step();
    ok &= check(state_has("\"count\":4") && rect("r1").y>card.y+5,"sortable: reduced-motion drop settles without a spring");
    etch_set_system_preferences_override(ctx,nullptr);
    if (!ok) std::printf("SORTABLE_DEBUG state=%s rect=%.1f,%.1f:%.1fx%.1f dest=%.1f,%.1f\n",
        inlay_surface_state_json(s).chars,a.x,a.y,a.w,a.h,empty.x,empty.y);
    constexpr char grid[] = R"JS(
function render(st) {
 const cells=st.swapped?['b','a','c','d','e']:['a','b','c','d','e'];
 return <Sortable axis={st.axis||'grid'} id="nav" disabled={st.block==='lane'} width={st.axis==='x'?300:112} height={200}
     onReorder={st.mode==='readonly'?undefined:(e=>{if(st.mode!=='ignore')state.lastMove=e.from+':'+e.to;})}>
   {cells.map(k=><SortableItem key={k} id={k} itemId={k} disabled={st.block===k} width={54} height={32} bg="#59718d"><Text>{k}</Text></SortableItem>)}
 </Sortable>;
}
)JS";
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")) &&
                inlay_surface_set_script(s,{grid,uint32_t(sizeof(grid)-1),true}),"sortable: grid TSX mounts");
    for(int i=0;i<4;++i) step();
    const auto ra=rect("a"), rc=rect("c");
    ok &= check(rc.y>ra.y+20.f,"sortable: grid wraps at the lane width");
    etch_request_focus(eid("a")); step();
    key={};key.type=SDL_EVENT_KEY_DOWN;key.key.key=SDLK_DOWN;key.key.mod=SDL_KMOD_ALT;etch_process_event(ctx,&key);
    frame.key_mods=ETCH_MOD_ALT;step();frame.key_mods=0;step();
    ok &= check(state_has("\"lastMove\":\"0:2\""),"sortable: grid Alt+Down finds the next row in the same column");
    ok &= check(inlay_surface_set_state_json(s,ETCH_STR_LIT("{\"axis\":\"x\"}")),"sortable: horizontal lane state");
    for(int i=0;i<5;++i) step();
    const auto ha=rect("a"), hc=rect("c");
    step(ha.x+4,ha.y+10); step(ha.x+4,ha.y+10,true);step(hc.x+hc.w-4,hc.y+10,true);step(hc.x+hc.w-4,hc.y+10);step();
    ok &= check(state_has("\"lastMove\":\"0:2\""),"sortable: horizontal insertion uses card x centre");

    const auto check_host_change = [&](EtchStr change, const char* label) {
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"axis\":\"x\"}")), "sortable: reset host state");
        for (int n=0;n<4;++n) step();
        const auto first=rect("a"), last=rect("c");
        const float sy=first.y+10, ex=last.x+last.w-4;
        step(first.x+4,sy); step(first.x+4,sy,true); step(ex,sy,true);
        ok &= check(inlay_surface_set_state_json(s, change), "sortable: host edits model during capture");
        step(ex,sy,true); step(ex,sy); step();
        ok &= check(!state_has("\"lastMove\""),label);
    };
    check_host_change(ETCH_STR_LIT("{\"axis\":\"x\",\"block\":\"a\"}"),"sortable: disabling a captured card cancels the drop");
    check_host_change(ETCH_STR_LIT("{\"axis\":\"x\",\"block\":\"lane\"}"),"sortable: disabling the source lane cancels the drop");
    check_host_change(ETCH_STR_LIT("{\"axis\":\"x\",\"swapped\":true}"),"sortable: reordered host model invalidates the old capture");
    const auto check_controlled = [&](EtchStr model, const char* label) {
        ok &= check(inlay_surface_set_state_json(s, model), "sortable: set controlled model");
        for(int n=0;n<5;++n) step();
        const auto first=rect("a"), last=rect("c");
        const float sy=first.y+10, ex=last.x+last.w-4;
        step(first.x+4,sy); step(first.x+4,sy,true); step(ex,sy,true); step(ex,sy);
        for(int n=0;n<50;++n) step();
        const bool stayed=rect("a").x < rect("b").x;
        ok &= check(inlay_surface_set_state_json(s, model),"sortable: explicit model rebuild");
        for(int n=0;n<5;++n) step();
        ok &= check(stayed && rect("a").x < rect("b").x && !state_has("\"lastMove\""),label);
    };
    check_controlled(ETCH_STR_LIT("{\"axis\":\"x\",\"mode\":\"readonly\"}"),"sortable: callback-free source is read-only across rebuilds");
    check_controlled(ETCH_STR_LIT("{\"axis\":\"x\",\"mode\":\"ignore\"}"),"sortable: ignored reorder request never mutates the model");
    constexpr char scroll_lane[] = R"JS(
function render(st) {
 const rows=st.rows||Array.from({length:20},(_,i)=>'c'+i);
 return <Scroll id="scrollLane" width={360} height={250}><Col height={920} width={340}>
  <Sortable id="cards" height={910} width={265} onReorder={e=>{
      const next=rows.slice();next.splice(e.to,0,next.splice(e.from,1)[0]);
      state.rows=next;state.drops=(state.drops||0)+1;}}>
  {rows.map(k=><SortableItem key={k} id={k} itemId={k} width={255} height={45}><Text>{k}</Text></SortableItem>)}
  </Sortable></Col></Scroll>;
}
)JS";
    ok &= check(inlay_surface_set_state_json(s,ETCH_STR_LIT("{}")) &&
                inlay_surface_set_script(s,{scroll_lane,uint32_t(sizeof(scroll_lane)-1),true}),"sortable: touch-scroll board mounts");
    auto touch_frame=etch_frame_desc_default();
    touch_frame.viewport_w=600;touch_frame.viewport_h=840;touch_frame.dt_seconds=1.f/60.f;
    uint64_t ns=SDL_GetTicksNS();
    const auto touch_step=[&]() {ns+=16666667;etch_begin_frame(ctx,&touch_frame);inlay_surface_view(s,&view);etch_end_frame(ctx);};
    const auto finger=[&](SDL_EventType type,float px,float py) {
        SDL_Event ev{};ev.type=type;ev.tfinger.timestamp=ns;ev.tfinger.touchID=41;ev.tfinger.fingerID=17;
        ev.tfinger.x=px/600.f;ev.tfinger.y=py/840.f;ev.tfinger.pressure=type==SDL_EVENT_FINGER_UP?0.f:.75f;
        etch_process_event(ctx,&ev);touch_step();
    };
    for(int i=0;i<5;++i) touch_step();
    const auto start_card=rect("c4");const float px=start_card.x+40,py=start_card.y+14;
    finger(SDL_EVENT_FINGER_DOWN,px,py);
    for(int i=0;i<44;++i)touch_step();
    for(int k=1;k<=18;++k)finger(SDL_EVENT_FINGER_MOTION,px,py-90.f*k/18.f);
    finger(SDL_EVENT_FINGER_UP,px,py-90);for(int i=0;i<20;++i)touch_step();
    ok &= check(state_has("\"drops\":1") && std::fabs(etch_scroll_offset(eid("scrollLane")).y)<1.f &&
                rect("c4").y<start_card.y-70.f,"sortable: native long-press moves the card without scrolling");
    finger(SDL_EVENT_FINGER_DOWN,px,py);
    for(int k=1;k<=5;++k)finger(SDL_EVENT_FINGER_MOTION,px,py-90.f*k/5.f);
    ok &= check(etch_scroll_offset(eid("scrollLane")).y>60.f,"sortable: fast touch swipe scrolls the ancestor");
    finger(SDL_EVENT_FINGER_UP,px,py-90);for(int i=0;i<5;++i)touch_step();
    ok &= check(state_has("\"drops\":1"),"sortable: scroll takeover never dispatches a reorder");
    SDL_Event mouse{};mouse.type=SDL_EVENT_MOUSE_MOTION;mouse.motion.timestamp=ns;
    mouse.motion.x=-2.f;mouse.motion.y=-2.f;etch_process_event(ctx,&mouse);touch_step();
    inlay_surface_destroy(s);
    return ok;
}

bool test_mobile_bundle(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    // 1. Verify built-in FIPS 180-4 SHA-256 against NIST test vectors ("", "abc", 56-byte message).
    bool ok = true;
    {
        auto hex_eq = [](const uint8_t d[32], const char* expect) {
            char hex[65] = {};
            for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 2, 3, "%02x", unsigned(d[i]));
            return std::strcmp(hex, expect) == 0;
        };
        uint8_t d0[32] = {}, d1[32] = {}, d2[32] = {};
        inlay_bundle::sha256("", 0u, d0);
        inlay_bundle::sha256("abc", 3u, d1);
        static constexpr char k56[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        inlay_bundle::sha256(k56, sizeof(k56) - 1u, d2);
        ok &= check(hex_eq(d0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") &&
                    hex_eq(d1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") &&
                    hex_eq(d2, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"),
                    "built-in FIPS 180-4 SHA-256 matches NIST test vectors");
    }

    auto* surface = inlay_surface_create(ctx, &desc);
    if (!check(surface != nullptr, "bundle surface")) return false;
    const auto module = ETCH_STR_LIT("export const label: string = 'Bundle';");
    const auto first = ETCH_STR_LIT(
        "import {label} from '../value';\n"
        "export function render(){const [n]=useState(7);return <Text>{label+':'+n}</Text>;}");
    const auto next = ETCH_STR_LIT(
        "import {label} from '../value';\n"
        "export function render(){const [n]=useState(99);return <Text>{label+' updated:'+n}</Text>;}");

    size_t cap = 4096u;
    unsigned char* bytes = static_cast<unsigned char*>(std::malloc(cap));
    if (!bytes) { inlay_surface_destroy(surface); return false; }
    size_t used = 0u;
    const auto ensure_cap = [&](size_t add) -> bool {
        if (used + add <= cap) return true;
        size_t ncap = cap;
        while (ncap < used + add) ncap *= 2u;
        auto* nb = static_cast<unsigned char*>(std::realloc(bytes, ncap));
        if (!nb) return false;
        bytes = nb;
        cap = ncap;
        return true;
    };
    const auto put_u32 = [&](uint32_t val) {
        if (!ensure_cap(4u)) return;
        for (uint32_t shift = 0u; shift < 32u; shift += 8u) {
            bytes[used++] = static_cast<unsigned char>(val >> shift);
        }
    };
    const auto put_record = [&](const char* name, const void* payload, uint32_t payload_len, uint32_t kind) {
        const auto n = static_cast<uint32_t>(std::strlen(name));
        if (!ensure_cap(inlay_bundle::record_bytes + n + payload_len)) return;
        put_u32(n);
        put_u32(payload_len);
        put_u32(kind);
        std::memcpy(bytes + used, name, n);
        used += n;
        if (payload_len > 0u) std::memcpy(bytes + used, payload, payload_len);
        used += payload_len;
    };
    const auto seal_v2 = [&]() {
        uint8_t digest[inlay_bundle::digest_bytes] = {};
        inlay_bundle::compute_bundle_digest(bytes, used, digest);
        std::memcpy(bytes + inlay_bundle::digest_offset, digest, sizeof(digest));
    };
    const auto begin_v2 = [&](bool compiled, uint32_t record_count, uint32_t entry_idx) {
        used = 0u;
        if (!ensure_cap(inlay_bundle::header_bytes)) return;
        std::memcpy(bytes, inlay_bundle::magic, 4u);
        used = 4u;
        put_u32(inlay_bundle::version);
        put_u32(compiled ? inlay_bundle::pretranspiled : 0u);
        put_u32(record_count);
        put_u32(entry_idx);
        std::memset(bytes + used, 0, inlay_bundle::digest_bytes);
        used += inlay_bundle::digest_bytes;
    };
    const auto pack = [&](bool compiled, EtchStr helper, EtchStr app) {
        begin_v2(compiled, 2u, 1u);
        put_record("value.ts", helper.chars, helper.length, inlay_bundle::RecordModule);
        put_record("src/app.tsx", app.chars, app.length, inlay_bundle::RecordModule);
        seal_v2();
    };
    const auto rendered = [&](const char* expect) {
        uint32_t count = 0u;
        const auto* nodes = inlay_surface_nodes(surface, &count);
        return count == 1u && str_eq(nodes[0].text, expect);
    };

    char js[512] = {}, helper[128] = {}, error[256] = {};
    const auto filename = ETCH_STR_LIT("src/app.tsx");
    const auto js_size = inlay_transpile_tsx(next, filename, js, sizeof(js), error, sizeof(error));
    const auto helper_size = inlay_transpile_tsx(module, ETCH_STR_LIT("value.ts"), helper, sizeof(helper), error, sizeof(error));
    ok &= check(js_size < sizeof(js) && helper_size < sizeof(helper) &&
                js_size == inlay_transpile_tsx(next, filename, nullptr, 0u, nullptr, 0u) &&
                std::strstr(js, "<Text>") == nullptr && std::strstr(helper, ": string") == nullptr,
                "public transpiler lowers JSX and TypeScript and reports size");
    ok &= check(inlay_transpile_tsx(ETCH_STR_LIT("<Text>"), filename, js + 400u, 32u, error, sizeof(error)) ==
                UINT32_MAX && error[0], "public transpiler diagnoses malformed JSX");
    pack(false, module, first);
    ok &= check(inlay_surface_load_bundle(surface, bytes, used) && rendered("Bundle:7"),
                "raw v2 bundle resolves parent-relative import and renders");
    const auto ticks_before_trim = inlay_surface_stats(surface).js_ticks;
    inlay_surface_trim_memory(surface, false);
    inlay_surface_trim_memory(surface, true);
    ok &= check(rendered("Bundle:7") && inlay_surface_stats(surface).js_ticks == ticks_before_trim,
                "trim retains the active tree without a JS render tick");

    if (js_size < sizeof(js) && helper_size < sizeof(helper)) {
        pack(true, {helper, helper_size, true}, {js, js_size, true});
        ok &= check(inlay_surface_load_bundle(surface, bytes, used) && rendered("Bundle updated:7"),
                    "pretranspiled v2 bundle reload retains existing useState");
        // 1-bit tamper test: flipping a single bit in payload MUST fail SHA-256 and preserve live surface!
        bytes[used - 1u] ^= 0x01u;
        ok &= check(!inlay_surface_load_bundle(surface, bytes, used) && rendered("Bundle updated:7"),
                    "v2 bundle rejects 1-bit payload tamper via SHA-256 and preserves live surface");
        bytes[used - 1u] ^= 0x01u;
        ok &= check(!inlay_surface_load_bundle(surface, bytes, used - 1u) && rendered("Bundle updated:7"),
                    "truncated v2 bundle preserves the live surface");
        bytes[16] = 2u;
        seal_v2();
        ok &= check(!inlay_surface_load_bundle(surface, bytes, used), "bundle rejects invalid entry index");
        bytes[16] = 1u;
        bytes[inlay_bundle::header_bytes] = 255u;
        seal_v2();
        ok &= check(!inlay_surface_load_bundle(surface, bytes, used), "bundle rejects oversized module name");
        pack(false, ETCH_STR_LIT("export const label = 'Rejected';"),
             ETCH_STR_LIT("export function render() { throw Error('reject candidate'); }"));
        ok &= check(!inlay_surface_load_bundle(surface, bytes, used) && rendered("Bundle updated:7"),
                    "failed evaluation preserves the live bundle");
        ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "import {label} from './value'; export function render(){return ui.text(label);}")) &&
                    rendered("Bundle"), "failed bundle leaves previous module catalog available");
    }

    // 2. Packaged static RecordImage (PNG) + RecordFont (TTF) inside .inlaybundle v2
    {
        static constexpr unsigned char kDotPng[] = {
            0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
            0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
            0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
            0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
            0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00,
            0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
        };
        // Probe a real system TTF so we exercise real etch_load_font_memory + stem registration!
        void* font_data = nullptr;
        size_t font_len = 0u;
        static constexpr const char* kFontProbes[] = {
            "C:/Windows/Fonts/consola.ttf",
            "C:/Windows/Fonts/arial.ttf",
            "/System/Library/Fonts/Supplemental/Courier New.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        };
        for (const char* fp : kFontProbes) {
            font_data = SDL_LoadFile(fp, &font_len);
            if (font_data && font_len > 256u && font_len <= inlay_bundle::max_asset_bytes) break;
            SDL_free(font_data);
            font_data = nullptr;
            font_len = 0u;
        }
        const auto asset_app = ETCH_STR_LIT(
            "export function render() {\n"
            "  return <Col gap={4}>\n"
            "    <Image id='pkg_img1' src='assets/dot.png' width={24} height={24} />\n"
            "    <Image id='pkg_img2' src='./assets/dot.png' width={16} height={16} />\n"
            "    <Text id='pkg_f1' fontFamily='BundleTestFont'>StemFont</Text>\n"
            "    <Text id='pkg_f2' fontFamily='fonts/BundleTestFont.ttf'>PathFont</Text>\n"
            "  </Col>;\n"
            "}\n");
        const uint32_t rec_count = font_data ? 3u : 2u;
        begin_v2(false, rec_count, 0u);
        put_record("app.tsx", asset_app.chars, asset_app.length, inlay_bundle::RecordModule);
        put_record("assets/dot.png", kDotPng, uint32_t(sizeof(kDotPng)), inlay_bundle::RecordImage);
        if (font_data) {
            put_record("fonts/BundleTestFont.ttf", font_data, uint32_t(font_len), inlay_bundle::RecordFont);
        }
        seal_v2();

        auto* asset_surf = inlay_surface_create(ctx, &desc);
        ok &= check(asset_surf != nullptr && inlay_surface_load_bundle(asset_surf, bytes, used),
                    "v2 bundle with packaged PNG image and TTF font loads cleanly");
        if (asset_surf) {
            auto fd = etch_frame_desc_default();
            fd.viewport_w = 320u; fd.viewport_h = 200u; fd.dt_seconds = 1.f / 60.f;
            auto vd = inlay_surface_view_desc_default();
            vd.id = etch_id("bundle_v2_asset_view");
            vd.width_px = 320.f; vd.height_px = 200.f;
            etch_begin_frame(ctx, &fd);
            inlay_surface_view(asset_surf, &vd);
            etch_end_frame(ctx);
            uint32_t img_prims = 0u;
            const uint32_t pcnt = etch_frame_prim_count(ctx);
            for (uint32_t pi = 0u; pi < pcnt; ++pi) {
                EtchPrim p = {};
                if (etch_get_frame_prim(ctx, pi, &p) && (p.style.x & 15u) == uint32_t(ETCH_PRIM_TEXTURE)) {
                    ++img_prims;
                }
            }
            ok &= check(img_prims >= 2u,
                        "packaged RecordImage PNG resolves for both 'assets/dot.png' and './assets/dot.png' without host resolver");
            // Verify packaged font auto-registration updated font_id (and survives trim + lazy re-decode!).
            inlay_surface_trim_memory(asset_surf, true);
            etch_begin_frame(ctx, &fd);
            inlay_surface_view(asset_surf, &vd);
            etch_end_frame(ctx);
            uint32_t img_prims_after_trim = 0u;
            for (uint32_t pi = 0u; pi < etch_frame_prim_count(ctx); ++pi) {
                EtchPrim p = {};
                if (etch_get_frame_prim(ctx, pi, &p) && (p.style.x & 15u) == uint32_t(ETCH_PRIM_TEXTURE)) {
                    ++img_prims_after_trim;
                }
            }
            ok &= check(img_prims_after_trim >= 2u,
                        "packaged RecordImage lazily re-decodes cleanly after aggressive trim");
            if (font_data) {
                // Verify both stem and full path are registered by checking font id lookup via a fresh Text rebuild
                const EtchStr err_s = inlay_surface_error(asset_surf);
                ok &= check(err_s.length == 0u &&
                            !inlay_surface_register_font(asset_surf, ETCH_STR_LIT("BundleTestFont"), uint16_t(ETCH_INVALID_FONT)),
                            "packaged RecordFont auto-loaded and registered cleanly");
            }
            inlay_surface_destroy(asset_surf);
        }
        SDL_free(font_data);
    }

    std::free(bytes);
    inlay_surface_destroy(surface);
    return ok;
}

bool test_image_loader_trim(EtchContext* ctx) {
    constexpr unsigned char image[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
        0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
        0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00,
        0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
    };
    const auto a = ETCH_STR_LIT("a");
    const auto b = ETCH_STR_LIT("b");
    auto* loader = inlay_image_loader_create(ctx, nullptr);
    if (!check(loader != nullptr, "image loader for trim")) return false;
    bool ok = check(inlay_image_loader_request_memory(loader, a, image, sizeof(image), false) &&
                    inlay_image_loader_request_memory(loader, b, image, sizeof(image), false),
                    "queue textures for trim");
    const uint64_t deadline = SDL_GetTicks() + 2000u;
    while ((inlay_image_loader_status(loader, a) == INLAY_IMAGE_STATUS_LOADING ||
            inlay_image_loader_status(loader, b) == INLAY_IMAGE_STATUS_LOADING) &&
           SDL_GetTicks() < deadline) {
        inlay_image_loader_poll(loader, 2u);
        SDL_Delay(1u);
    }

    InlayImageResult image_result = {};
    ok &= check(inlay_image_loader_status(loader, b) == INLAY_IMAGE_STATUS_READY &&
                inlay_image_loader_resolve(a, &image_result, loader), "two ready textures and one recent hit");
    const auto before = inlay_image_loader_epoch(loader);
    inlay_image_loader_trim_memory(loader, 4u);
    ok &= check(inlay_image_loader_status(loader, a) == INLAY_IMAGE_STATUS_READY &&
                inlay_image_loader_status(loader, b) == INLAY_IMAGE_STATUS_IDLE &&
                inlay_image_loader_epoch(loader) != before, "trim evicts least-recently-used ready texture");
    inlay_image_loader_trim_memory(loader, 0u);
    ok &= check(inlay_image_loader_status(loader, a) == INLAY_IMAGE_STATUS_IDLE,
                "zero VRAM target drops remaining ready texture");
    inlay_image_loader_destroy(loader);
    return ok;
}

bool test_hmr_storage(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* path) {
    struct HostStorage {
        InlaySurface* surface;
        char theme[16];
        char operations[16];
        uint32_t count;
        bool saw_committed_view;
    };
    auto get = [](EtchStr key, char* out, uint32_t cap, uint32_t* length, void* user) {
        const auto& host = *static_cast<HostStorage*>(user);
        const auto size = std::strlen(host.theme);
        if (!str_eq(key, "theme") || size == 0u || size > cap) return false;
        std::memcpy(out, host.theme, size);
        *length = static_cast<uint32_t>(size);
        return true;
    };
    auto set = [](EtchStr key, EtchStr value, void* user) {
        auto& host = *static_cast<HostStorage*>(user);
        if (host.count < sizeof(host.operations) - 1u) host.operations[host.count++] = key.chars[0];
        if (str_eq(key, "theme") && value.length < sizeof(host.theme)) {
            std::memcpy(host.theme, value.chars, value.length);
            host.theme[value.length] = '\0';
        }
        if (str_eq(value, "committed")) {
            uint32_t count = 0u;
            const auto* nodes = inlay_surface_nodes(host.surface, &count);
            host.saw_committed_view = count == 1u && str_eq(nodes[0].text, "committed") &&
                !inlay_surface_dispatch(host.surface, ETCH_STR_LIT("read"), ETCH_STR_LIT("null"));
        }
        return true;
    };
    auto remove = [](EtchStr key, void* user) {
        auto& host = *static_cast<HostStorage*>(user);
        if (host.count < sizeof(host.operations) - 1u) host.operations[host.count++] = key.chars[0] - 'a' + 'A';
        if (str_eq(key, "theme")) host.theme[0] = '\0';
        return true;
    };
    static constexpr char rejected[] = R"JS(
function render() {
  localStorage.setItem('theme', 'temporary');
  if (localStorage.getItem('theme') !== 'temporary') throw Error('missing staged write');
  localStorage.clear();
  if (localStorage.getItem('theme') !== null || localStorage.length) throw Error('missing staged clear');
  throw Error('reject after staging');
}
)JS";
    static constexpr char accepted[] = R"JS(
localStorage.setItem('theme', 'first');
localStorage.setItem('aux', 'a');
localStorage.setItem('late', 'b');
localStorage.removeItem('aux');
if (localStorage.length !== 2 || localStorage.key(0) !== 'theme' || localStorage.key(1) !== 'late')
  throw Error('wrong staged key order');
localStorage.clear();
localStorage.setItem('theme', 'committed');
function render() {
  return ui.text(localStorage.getItem('theme'));
}
function onEvent(n,v,s) { s.theme=localStorage.getItem('theme'); s.keys=localStorage.length; }
)JS";
    bool ok = true;
    for (int with_hooks = 0; with_hooks < 2; ++with_hooks) {
        auto* surface = inlay_surface_create(ctx, &desc);
        if (!surface) return check(false, "HMR storage surface");
        HostStorage host = {surface, {}, {}, 0u, false};
        if (with_hooks) inlay_surface_set_storage_hooks(surface, get, set, remove, &host);
        ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(
            "localStorage.setItem('theme','live');"
            "function render(){return ui.text(localStorage.getItem('theme'));}"
            "function onEvent(n,v,s){s.theme=localStorage.getItem('theme');s.keys=localStorage.length;}")),
            "initial HMR storage value");
        ok &= check(write_file(path, rejected) && !inlay_surface_enable_hmr(surface, path) &&
                        inlay_surface_error(surface).chars &&
                        std::strstr(inlay_surface_error(surface).chars, "reject after staging"),
                    "rejected HMR candidate reads its own storage writes and clears");
        ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("read"), ETCH_STR_LIT("null")) &&
                        str_eq(inlay_surface_state_json(surface), "{\"theme\":\"live\",\"keys\":1}"),
                    "rejected HMR preserves the live storage value and keys");
        if (with_hooks) {
            ok &= check(std::strcmp(host.operations, "t") == 0 && std::strcmp(host.theme, "live") == 0,
                        "rejected HMR never calls host storage mutators");
        }
        ok &= check(write_file(path, accepted) && inlay_surface_poll_hmr(surface), "accept HMR with storage mutations");
        uint32_t count = 0u;
        const auto* nodes = inlay_surface_nodes(surface, &count);
        ok &= check(count == 1u && str_eq(nodes[0].text, "committed"), "accepted HMR renders staged storage value");
        ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("read"), ETCH_STR_LIT("null")) &&
                        str_eq(inlay_surface_state_json(surface), "{\"theme\":\"committed\",\"keys\":1}"),
                    "accepted HMR publishes the stored value and keys");
        if (with_hooks) {
            ok &= check(std::strcmp(host.operations, "ttalATLt") == 0 &&
                            std::strcmp(host.theme, "committed") == 0 && host.saw_committed_view,
                        "accepted HMR replays host storage mutations in order after the view commits");
        }
        inlay_surface_destroy(surface);
    }
    return ok;
}

bool test_candidate_host_effects(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* path) {
    auto* surface = inlay_surface_create(ctx, &desc);
    if (!surface) return check(false, "candidate host effects surface");
    struct Probe {
        uint32_t events;
        uint32_t actions;
        uint32_t audits;
        bool action_saw_view;
    } probe{};
    auto action = [](InlaySurface* live, EtchStr payload, void* user) {
        auto& p = *static_cast<Probe*>(user);
        p.events = p.events * 10u + 2u;
        ++p.actions;
        uint32_t count = 0u;
        const auto* nodes = inlay_surface_nodes(live, &count);
        p.action_saw_view = count == 1u && str_eq(nodes[0].text, "accepted") && str_eq(payload, "{\"n\":1}");
    };
    auto console = [](InlaySurface*, InlayConsoleLevel, EtchStr, void* user) {
        auto& p = *static_cast<Probe*>(user);
        p.events = p.events * 10u + 1u;
    };
    auto storage = [](EtchStr, EtchStr, void* user) {
        auto& p = *static_cast<Probe*>(user);
        p.events = p.events * 10u + 3u;
        return true;
    };
    auto audit = [](InlaySurface*, EtchStr, InlayActionPermission, bool, EtchStr, void* user) {
        ++static_cast<Probe*>(user)->audits;
        return false;
    };
    bool ok = check(inlay_surface_bind_action(surface, ETCH_STR_LIT("probe"), action, &probe), "bind candidate host action");
    inlay_surface_set_console_callback(surface, console, &probe);
    inlay_surface_set_storage_hooks(surface, nullptr, storage, nullptr, &probe);
    const float prior_zoom = etch_ui_zoom(ctx);
    const uint32_t prior_commands = etch_command_count(ctx);
    const uint32_t prior_recent = etch_recent_command_count(ctx);
    static constexpr char rejected[] = R"JS(
function render() {
  console.log('rejected');
  action('probe', {n: 0});
  localStorage.setItem('test', 'rejected');
  setUiZoom(2);
  registerCommand({id: 390120, title: 'Rejected'});
  dispatchCommand(390120);
  state.rejected = true;
  throw Error('rejected candidate');
}
)JS";
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(rejected)) &&
                    probe.events == 0u && etch_ui_zoom(ctx) == prior_zoom &&
                    etch_command_count(ctx) == prior_commands && !etch_is_command_enabled(ctx, 390120u) &&
                    etch_recent_command_count(ctx) == prior_recent,
                "failed first load publishes no host operations");
    ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(R"JS(
if (localStorage.getItem('test') !== null || state.rejected) throw Error('failed load changed state');
console.log('accepted');
if (!action('probe', {n: 1})) throw Error('staged action authorization');
localStorage.setItem('test', 'accepted');
if (setUiZoom(1.25) !== 1.25 || getUiZoom() !== 1.25) throw Error('staged zoom');
if (!registerCommand({id: 390121, title: 'Accepted'}) || !dispatchCommand(390121)) throw Error('staged command');
if (!registerCommand({id: 390122, title: 'Temporary'}) || !unregisterCommand(390122) || dispatchCommand(390122))
  throw Error('staged removal');
function render(){return ui.text('accepted');}
function onEvent(n,v,s){s.allowed=action('probe', {n: 2});}
function onCommand(n,s){s.command=n;}
)JS")) && probe.events == 123u && probe.actions == 1u && probe.action_saw_view &&
                    etch_ui_zoom(ctx) == 1.25f && etch_is_command_enabled(ctx, 390121u) &&
                    !etch_is_command_enabled(ctx, 390122u) && etch_recent_command_at(ctx, 0u) == 390121u,
                "successful candidate commits host effects once in script order");
    if (path) {
        ok &= check(write_file(path, rejected) && !inlay_surface_enable_hmr(surface, path) &&
                        probe.events == 123u && etch_ui_zoom(ctx) == 1.25f && !etch_is_command_enabled(ctx, 390120u) &&
                        etch_recent_command_at(ctx, 0u) == 390121u,
                    "failed HMR preserves committed host effects");
    }
    inlay_surface_set_action_audit_hook(surface, audit, &probe);
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "action('probe',null);function render(){return ui.text('new');}")) && probe.audits == 0u &&
                    inlay_surface_error(surface).chars &&
                    std::strstr(inlay_surface_error(surface).chars, "synchronous action audit"),
                "candidate cannot invoke a synchronous host audit");
    uint32_t count = 0u;
    const auto* nodes = inlay_surface_nodes(surface, &count);
    ok &= check(count == 1u && str_eq(nodes[0].text, "accepted") &&
                    inlay_surface_dispatch(surface, ETCH_STR_LIT("probe"), ETCH_STR_LIT("null")) &&
                    probe.audits == 1u && probe.actions == 1u &&
                    str_eq(inlay_surface_state_json(surface), "{\"allowed\":false}"),
                "committed dispatch preserves synchronous host audit result after rejected replacement");
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 320;
    frame.viewport_h = 240;
    auto view = inlay_surface_view_desc_default();
    view.id = 390123u;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(ctx);
    ok &= check(str_eq(inlay_surface_state_json(surface), "{\"allowed\":false,\"command\":390121}"),
                "command dispatched during load reaches the committed script");
    auto detach_audit = [](EtchStr, char*, uint32_t, uint32_t*, void* user) {
        inlay_surface_set_action_audit_hook(static_cast<InlaySurface*>(user), nullptr, nullptr);
        return false;
    };
    inlay_surface_set_storage_hooks(surface, detach_audit, nullptr, nullptr, surface);
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "localStorage.getItem('detach');action('probe');function render(){return ui.text('new');}")) &&
                    probe.audits == 1u && probe.actions == 1u,
                "detaching the audit hook during a read cannot bypass the candidate's audit requirement");
    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("probe"), ETCH_STR_LIT("null")) &&
                    probe.audits == 1u && probe.actions == 2u,
                "the retained script sees the host's detached audit hook");
    uint32_t rebind = 0u;
    auto old_report = [](InlaySurface*, EtchStr, void* user) {
        *static_cast<uint32_t*>(user) += 5u;
    };
    auto setup = [](InlaySurface* live, EtchStr, void* user) {
        *static_cast<uint32_t*>(user) = 40u;
        inlay_surface_bind_action(live, ETCH_STR_LIT("report"), [](InlaySurface*, EtchStr payload, void* data) {
            if (str_eq(payload, "{\"n\":6}")) *static_cast<uint32_t*>(data) += 6u;
        }, user);
        auto policy = inlay_action_policy_default();
        policy.require_approval = true;
        inlay_surface_set_action_policy(live, ETCH_STR_LIT("restricted"), &policy);
    };
    ok &= check(inlay_surface_bind_action(surface, ETCH_STR_LIT("setup"), setup, &rebind) &&
                    inlay_surface_bind_action(surface, ETCH_STR_LIT("report"), old_report, &rebind) &&
                    inlay_surface_bind_action(surface, ETCH_STR_LIT("restricted"), old_report, &rebind) &&
                    inlay_surface_set_script(surface, ETCH_STR_LIT(
                        "action('setup');action('report',{n:6});action('restricted');"
                        "function render(){return ui.text('rebound');}")) && rebind == 46u,
                "staged actions resolve updated bindings and policy in commit order");
    ok &= check(inlay_surface_bind_action(surface, ETCH_STR_LIT("report"), old_report, &rebind) &&
                    inlay_surface_set_script(surface, ETCH_STR_LIT(R"JS(
function onEvent(){
  action('report',{toJSON(){ action('setup'); return {n:6}; }});
}
function render(){return ui.text('dispatch');}
)JS")) && inlay_surface_dispatch(surface, ETCH_STR_LIT("run"), ETCH_STR_LIT("null")) && rebind == 46u,
                "payload serialization can replace the binding before dispatch");
    rebind = 0u;
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "action('setup\\0suffix');function render(){return ui.text('invalid');}")) && rebind == 0u,
                "action names must match the entire string");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "action({toString(){return 'setup';}});function render(){return ui.text('invalid');}")) && rebind == 0u,
                "action names must be strings without conversion hooks");
    auto storage_get = [](EtchStr, char* out, uint32_t cap, uint32_t* length, void* user) {
        auto* live = static_cast<InlaySurface*>(user);
        const auto action = [](InlaySurface*, EtchStr, void*) {};
        const auto policy = inlay_action_policy_default();
        const bool bind_changed = inlay_surface_bind_action(live, ETCH_STR_LIT("during-get"), action, nullptr);
        const bool policy_changed = inlay_surface_set_action_policy(live, ETCH_STR_LIT("report"), &policy);
        const bool changed = bind_changed || policy_changed;
        if (cap == 0u) return false;
        out[0] = changed ? '1' : '0';
        *length = 1u;
        return true;
    };
    inlay_surface_set_storage_hooks(surface, storage_get, nullptr, nullptr, surface);
    ok &= check(inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "if(localStorage.getItem('lock')!=='0')throw Error('candidate changed host bindings');"
                    "function render(){return ui.text('ready');}")),
                "storage query leaves host bindings and policy stable");
    etch_unregister_command(ctx, 390120u);
    etch_unregister_command(ctx, 390121u);
    etch_unregister_command(ctx, 390122u);
    etch_set_ui_zoom(ctx, prior_zoom);
    inlay_surface_destroy(surface);

    auto* dialog = inlay_surface_create(ctx, &desc);
    if (!dialog) return check(false, "candidate dialog surface");
    ok &= check(!inlay_surface_set_script(dialog, ETCH_STR_LIT(
                    "openFileDialog();function render(){throw Error('rejected dialog');}")),
                "candidate with staged dialog can fail");
    ok &= check(inlay_surface_set_script(dialog, ETCH_STR_LIT(R"JS(
openFileDialog({defaultLocation: 'ignored', filters: [{name:'Text', pattern:'txt'}]}).then(r => {
  state.dialog = r.cancelled && r.error && r.paths.length === 0 && !('selectedFilter' in r);
});
function render(){return ui.text(state.dialog ? 'closed' : 'queued');}
)JS")), "headless candidate can queue a native dialog");
    nodes = inlay_surface_nodes(dialog, &count);
    ok &= check(count == 1u && str_eq(nodes[0].text, "queued"), "dialog result is pending during load");
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(dialog, &view);
    etch_end_frame(ctx);
    nodes = inlay_surface_nodes(dialog, &count);
    ok &= check(count == 1u && str_eq(nodes[0].text, "closed"), "staged headless dialog settles on the committed view");
    inlay_surface_destroy(dialog);
    return ok;
}

bool test_expressive_surface_and_bridges(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;

    bool ok = true;
    // Slot binding boundary validation
    ok &= check(!inlay_surface_bind_slot(nullptr, ETCH_STR_LIT("x"), slot_probe_cb, nullptr),
                "bind_slot rejects null surface");
    ok &= check(!inlay_surface_bind_slot(s, ETCH_STR_LIT(""), slot_probe_cb, nullptr),
                "bind_slot rejects empty name");
    ok &= check(!inlay_surface_bind_slot(s, ETCH_STR_LIT("x"), nullptr, nullptr),
                "bind_slot rejects null callback");

    SlotProbe probe = {};
    probe.expected_surface = s;
    ok &= check(inlay_surface_bind_slot(s, ETCH_STR_LIT("native_box"), slot_probe_cb, &probe),
                "bind_slot registers native_box");

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640;
    frame.viewport_h = 800;
    const EtchVec2 default_ptr = frame.pointer_pos;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("expressive-surface");
    view.width_px = 600;
    view.height_px = 760;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    // Phase 1: Visual props, layout engine props, floating popover, and native bridges.
    static const char visual_layout_script[] = R"JS(
function render(s) {
  return ui.col({ id: 'vroot', width: 560, gap: 8, padding: 8 },
    ui.card({
      id: 'fx_card',
      width: 520,
      padding: [12, 8],
      gap: 6,
      elevation: 'lg',
      continuousCorners: true,
      radius: [12, 12, 4, 4],
      topRimAlpha: 0.2,
      backdropBlur: 12,
      backdropSaturation: 1.3,
      backdropBrightness: 1.05,
      backdropNoise: 0.01,
      hoverBg: '#1e293b',
      hoverBorderColor: '#38bdf8',
      hoverScale: 1.02,
      pressScale: 0.98,
      gradient: {
        kind: 'linear',
        oklab: true,
        dir: [1, 0],
        stops: [
          { color: '#6366f1', pos: 0.0 },
          { color: '#06b6d4', pos: 0.5 },
          { color: '#10b981', pos: 1.0 }
        ]
      }
    },
      ui.text({ text: 'Expressive Card', bold: true, wrap: false, color: '#ffffff' }),
      ui.box({
        id: 'shadow_box',
        width: 240,
        height: 28,
        bg: '#161b24',
        shadows: [
          { x: 0, y: 6, blur: 16, spread: -2, color: '#00000055' },
          { x: 0, y: 2, blur: 4, spread: 0, color: '#00000033' }
        ],
        rotate: 8,
        scale: 0.95,
        translateX: 4,
        translateY: 2
      }, ui.text({ text: 'TRANSFORM', mono: true, fontWeight: 'semibold', fontSize: 11 })),
      ui.box({ id: 'inset_well', width: 220, height: 24, bg: '#0c1017', insetShadow: true, radius: 6 })
    ),
    ui.row({ id: 'sp_row', width: 300, height: 28 },
      ui.box({ id: 'sp_l', width: 40, height: 20, bg: '#334155' }),
      ui.spacer({ id: 'sp_mid' }),
      ui.box({ id: 'sp_r', width: 40, height: 20, bg: '#475569' })
    ),
    ui.row({ id: 'jrow', width: 260, height: 28, justify: 'between' },
      ui.box({ id: 'jl', width: 30, height: 20, bg: '#334155' }),
      ui.box({ id: 'jr', width: 30, height: 20, bg: '#475569' })
    ),
    ui.box({ id: 'grid', width: 240, gridCols: 2, gap: 8 },
      ui.box({ id: 'g_span', colSpan: 2, width: -1, height: 20, bg: '#1e293b' }),
      ui.box({ id: 'g_c1', width: -1, height: 20, bg: '#334155' }),
      ui.box({ id: 'g_c2', width: -1, height: 20, bg: '#475569' })
    ),
    ui.row({ id: 'pad_row', width: 420, gap: 10 },
      ui.box({ id: 'padbox', width: 200, padding: { left: 10, right: 10, top: 6, bottom: 6 }, bg: '#182030' },
        ui.box({ id: 'padchild', width: -1, height: 20, margin: 4, bg: '#2563eb' })
      ),
      ui.box({ id: 'csspad', width: 120, padding: [5, 10, 7, 16], bg: '#182030' },
        ui.box({ id: 'csspad_c', width: -1, height: 12, bg: '#38bdf8' })
      )
    ),
    ui.row({ id: 'bridges', width: 520, gap: 10, alignItems: 'center' },
      ui.math({ id: 'mth', tex: 'x^2+y^2', fontSize: 16 }),
      ui.diagram({ id: 'dgm', source: 'flowchart LR\nA-->B', width: 240, padding: 12, alignX: 'center' }),
      ui.slot({ id: 'slt', name: 'native_box', width: 180, height: 48, props: { k: 42 } })
    ),
    ui.row({ id: 'action_row', width: 420, gap: 12, marginTop: 48, alignItems: 'center' },
      ui.button({ id: 'pbtn', text: 'Deploy', variant: 'primary', elevation: 'sm', continuousCorners: true }),
      ui.box({ id: 'pop_host', width: 180, height: 28, bg: '#1e293b' },
        ui.text({ id: 'slot_st', text: 'slot=' + (s.slotUpdated || 0) }),
        ui.popover({ id: 'pop', open: true, attachTo: 'parent', anchor: 'bottomLeft', anchorParent: 'topLeft', offsetX: 8, offsetY: -4, zIndex: 50, width: 140, padding: 8 },
          ui.text('Floating popover')
        )
      )
    )
  );
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {visual_layout_script, uint32_t(sizeof(visual_layout_script) - 1u), true}),
                "expressive visual/layout/bridge script loads");
    if (inlay_surface_stats(s).has_error) {
        const auto err = inlay_surface_error(s);
        std::printf("expressive phase 1 error: %.*s\n", int(err.length), err.chars ? err.chars : "");
    }
    ok &= check(!inlay_surface_stats(s).has_error, "expressive visual/layout script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_CARD), "card node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_SPACER), "spacer node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_POPOVER), "popover node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_MATH), "math node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_DIAGRAM), "diagram node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_SLOT), "slot node present");

    step();
    step();
    ok &= check(etch_frame_prim_count(ctx) > 0u, "expressive visual/layout emits primitives");

    const auto sp_row_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sp_row"));
    const auto sp_l_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sp_l"));
    const auto sp_r_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sp_r"));
    ok &= check(sp_row_b.w >= 299.f && sp_r_b.x >= sp_row_b.x + 240.f &&
                    sp_r_b.x > sp_l_b.x + sp_l_b.w + 150.f,
                "ui.spacer pushes sibling to right edge");

    const auto jrow_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "jrow"));
    const auto jr_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "jr"));
    ok &= check(jrow_b.w >= 259.f && jr_b.x >= jrow_b.x + 210.f,
                "justify:between pushes trailing child to right edge");

    const auto g_span_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "g_span"));
    const auto g_c1_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "g_c1"));
    const auto g_c2_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "g_c2"));
    ok &= check(g_span_b.w > g_c1_b.w + 40.f && g_c2_b.x > g_c1_b.x + 80.f &&
                    std::fabs(g_c1_b.y - g_c2_b.y) <= 1.5f,
                "gridCols:2 and colSpan:2 layout accurately");

    const auto padbox_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "padbox"));
    const auto padchild_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "padchild"));
    ok &= check(padchild_b.x >= padbox_b.x + 13.f && padchild_b.y >= padbox_b.y + 9.f,
                "per-side padding and margin offset child");

    const auto csspad_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "csspad"));
    const auto csspad_c_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "csspad_c"));
    ok &= check(std::fabs(csspad_c_b.x - (csspad_b.x + 16.f)) <= 0.5f &&
                    std::fabs(csspad_c_b.y - (csspad_b.y + 5.f)) <= 0.5f &&
                    std::fabs(csspad_c_b.w - 94.f) <= 0.5f &&
                    std::fabs(csspad_b.h - 24.f) <= 0.5f,
                "CSS 4-element padding [top,right,bottom,left] order applied accurately");

    const auto pop_host_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pop_host"));
    const auto pop_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pop"));
    ok &= check(pop_b.w >= 139.f && pop_b.h > 0.f &&
                    pop_b.y + pop_b.h <= pop_host_b.y - 3.f &&
                    std::fabs(pop_b.x - (pop_host_b.x + 8.f)) <= 1.5f,
                "floating popover camelCase bottomLeft/topLeft anchor places above parent top-left");

    const auto theme = etch_get_theme(ctx);
    const EtchColor primary_bg = theme.accent_primary.a != 0u ? theme.accent_primary : theme.accent;
    const auto pbtn_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pbtn"));
    ok &= check(pbtn_b.w > 0.f && pbtn_b.h > 0.f &&
                    has_rect_prim(ctx, pbtn_b, etch_color_pack_rgba8(primary_bg), 0, true) &&
                    !has_rect_prim(ctx, pbtn_b, etch_color_pack_rgba8(theme.surface_control), 0, false) &&
                    has_text_prim(ctx, pbtn_b, etch_color_pack_rgba8(theme.on_primary)),
                "rich primary button emits primary accent color instead of surface_control");

    const auto mth_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "mth"));
    ok &= check(mth_b.w > 0.f && mth_b.h > 0.f, "ui.math bridge renders with positive bounds");

    const auto dgm_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "dgm"));
    const EtchRect dgm_inner = {dgm_b.x + 12.f, dgm_b.y + 12.f, dgm_b.w - 24.f, dgm_b.h - 24.f};
    ok &= check(dgm_b.w >= 239.f && dgm_b.h > 24.f &&
                    has_rect_prim(ctx, dgm_inner, 0, 0, false),
                "ui.diagram bridge with padding and alignX renders cleanly inside padded bounds");

    ok &= check(probe.calls >= 2u && probe.last_eid != 0u && probe.last_w > 0.f &&
                    probe.last_h > 0.f && !std::strcmp(probe.last_props, "{\"k\":42}"),
                "ui.slot invokes bound callback with exact props_json and valid size");

    const uint64_t idle_before_p1 = inlay_surface_stats(s).js_ticks;
    const uint32_t slot_calls_before = probe.calls;
    for (int i = 0; i < 8; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == idle_before_p1,
                "expressive visual/bridge surface runs zero JS ticks over 8 idle frames");
    ok &= check(probe.calls == slot_calls_before + 8u,
                "ui.slot continues rendering on cached idle frames");

    // Verify ui.slot callback calling inlay_surface_set_state_json safely defers update without UAF
    probe.deferred_state_json = "{\"slotUpdated\":99}";
    step();
    const auto slot_state = inlay_surface_state_json(s);
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t slot_st_id = etch_id("slot_st");
    bool slot_text_updated = false;
    for (uint32_t i = 0; i < cnt; ++i) {
        if (nodes[i].id == slot_st_id && str_eq(nodes[i].text, "slot=99")) {
            slot_text_updated = true;
            break;
        }
    }
    step();
    ok &= check(probe.deferred_set_ok && probe.deferred_reenter_blocked &&
                    !inlay_surface_stats(s).has_error && slot_state.chars &&
                    std::strstr(slot_state.chars, "\"slotUpdated\":99") != nullptr &&
                    slot_text_updated,
                "ui.slot callback safely defers set_state_json and updates state after frame");

    // Phase 2: Interactive widgets (checkbox, tabs, combobox, tooltip, split, modal).
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "reset state for widgets");
    static const char widgets_script[] = R"JS(
function render(s) {
  return ui.col({ id: 'wroot', width: 520, gap: 10, padding: 8 },
    ui.checkbox({ id: 'chk', label: 'Enable GPU', checked: !!s.chk, onChange: 'setChk' }),
    ui.tabs({ id: 'tabs', items: ['Alpha', 'Beta', 'Gamma'], active: s.tab || 0, onChange: 'setTab' }),
    ui.combobox({ id: 'cmb', items: ['D3D12', 'Vulkan'], selected: s.cmb || 0, onChange: 'setCmb', width: 180 }),
    ui.tooltip({ id: 'tip', text: 'Helpful tooltip' },
      ui.button({ id: 'tip_btn', text: 'Hover target' })
    ),
    ui.split({ id: 'spl', axis: 'row', ratio: 0.5, width: 280, height: 80 },
      ui.box({ id: 'spl_l', width: -1, height: -1, bg: '#1e293b' }, ui.text('Left')),
      ui.box({ id: 'spl_r', width: -1, height: -1, bg: '#334155' }, ui.text('Right'))
    ),
    ui.modal({ id: 'mdl', open: !!s.modalOpen, title: 'Confirm', onClose: 'closeModal' },
      ui.text('Modal body')
    )
  );
}
function onEvent(name, payload, s) {
  if (name === 'setChk') s.chk = payload;
  if (name === 'setTab') s.tab = payload;
  if (name === 'setCmb') s.cmb = payload;
  if (name === 'openModal') s.modalOpen = true;
  if (name === 'closeModal') s.modalOpen = false;
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {widgets_script, uint32_t(sizeof(widgets_script) - 1u), true}),
                "interactive widgets script loads");
    if (inlay_surface_stats(s).has_error) {
        const auto err = inlay_surface_error(s);
        std::printf("expressive phase 2 error: %.*s\n", int(err.length), err.chars ? err.chars : "");
    }
    ok &= check(!inlay_surface_stats(s).has_error, "interactive widgets script has no error");

    nodes = inlay_surface_nodes(s, &cnt);
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_CHECKBOX), "checkbox node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_TABS), "tabs node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_COMBOBOX), "combobox node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_TOOLTIP), "tooltip node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_SPLIT), "split node present");
    ok &= check(nodes && has_node_kind(nodes, cnt, INLAY_UI_MODAL), "modal node present");

    step();
    step();

    // Verify combobox and split bounds
    const auto cmb_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "cmb"));
    ok &= check(cmb_b.w > 0.f && cmb_b.h > 0.f, "ui.combobox renders with positive bounds");
    const auto spl_l_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "spl_l"));
    const auto spl_r_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "spl_r"));
    ok &= check(spl_l_b.w > 50.f && spl_l_b.h > 40.f && spl_r_b.w > 50.f && spl_r_b.h > 40.f &&
                    spl_r_b.x >= spl_l_b.x + spl_l_b.w,
                "ui.split renders two side-by-side panes");

    // Toggle checkbox via a11y press
    uint32_t chk_eid = find_surface_eid(nodes, cnt, view.id, "chk");
    EtchA11yNode chk_node = {};
    if (!etch_find_a11y_node(chk_eid, &chk_node, ctx, nullptr)) {
        for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
            EtchA11yNode n = {};
            if (etch_get_a11y_node(i, &n, ctx, nullptr) && n.role == ETCH_A11Y_CHECKBOX &&
                str_eq(n.label, "Enable GPU")) {
                chk_eid = n.id;
                break;
            }
        }
    }
    ok &= check(etch_perform_a11y_action(chk_eid, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "press checkbox via a11y");
    step();
    step();
    auto wjson = inlay_surface_state_json(s);
    ok &= check(wjson.chars && std::strstr(wjson.chars, "\"chk\":true") != nullptr,
                "checkbox toggle updates state to true");

    // Press/click 2nd tab ('Beta') -> updates active tab state to 1
    bool tab_pressed = false;
    EtchRect beta_bounds = {};
    for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
        EtchA11yNode n = {};
        if (!etch_get_a11y_node(i, &n, ctx, nullptr) || !str_eq(n.label, "Beta"))
            continue;
        if (n.bounds.w > 0.f && n.bounds.h > 0.f)
            beta_bounds = n.bounds;
        if (n.role == ETCH_A11Y_TAB || n.role == ETCH_A11Y_BUTTON) {
            tab_pressed = etch_perform_a11y_action(n.id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr);
            if (tab_pressed)
                break;
        }
    }
    if (tab_pressed) {
        step();
        step();
    }
    wjson = inlay_surface_state_json(s);
    if ((!wjson.chars || std::strstr(wjson.chars, "\"tab\":1") == nullptr) &&
        beta_bounds.w > 0.f && beta_bounds.h > 0.f) {
        frame.pointer_pos = {beta_bounds.x + beta_bounds.w * 0.5f,
                             beta_bounds.y + beta_bounds.h * 0.5f};
        frame.pointer_down = true;
        step();
        frame.pointer_down = false;
        step();
        frame.pointer_pos = default_ptr;
        step();
        wjson = inlay_surface_state_json(s);
    }
    ok &= check(wjson.chars && std::strstr(wjson.chars, "\"tab\":1") != nullptr,
                "clicking 2nd tab updates active state to 1");

    // Open modal and verify it renders safely without errors
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("openModal"), ETCH_STR_LIT("true")),
                "dispatch openModal");
    step();
    step();
    ok &= check(!inlay_surface_stats(s).has_error && etch_frame_prim_count(ctx) > 0u,
                "open modal renders cleanly");

    // Dismiss modal via a11y Dismiss action -> fires onClose ('closeModal')
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t mdl_eid = find_surface_eid(nodes, cnt, view.id, "mdl");
    ok &= check(mdl_eid != 0u &&
                    etch_perform_a11y_action(mdl_eid, ETCH_A11Y_ACT_DISMISS, 0, {}, ctx, nullptr),
                "dismiss modal via a11y");
    step();
    step();
    wjson = inlay_surface_state_json(s);
    ok &= check(wjson.chars && std::strstr(wjson.chars, "\"modalOpen\":false") != nullptr,
                "modal dismissal via a11y fires onClose");

    // Re-open modal and verify Escape key dismissal also fires onClose
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("openModal"), ETCH_STR_LIT("true")),
                "re-dispatch openModal for Escape check");
    step();
    step();
    frame.key_pressed_code = SDLK_ESCAPE;
    step();
    frame.key_pressed_code = 0u;
    step();
    wjson = inlay_surface_state_json(s);
    ok &= check(wjson.chars && std::strstr(wjson.chars, "\"modalOpen\":false") != nullptr,
                "modal dismissal via Escape fires onClose");

    // Verify 8 idle frames incur zero JS ticks
    const uint64_t idle_before_p2 = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 8; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == idle_before_p2,
                "interactive widgets run zero JS ticks over 8 idle frames");

    inlay_surface_destroy(s);
    return ok;
}

bool async_action_lifecycle(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* hmr_path) {
    auto* surface = inlay_surface_create(ctx, &desc);
    if (!surface) return false;
    constexpr EtchStr name = ETCH_STR_LIT("fetch");
    constexpr EtchStr start = ETCH_STR_LIT("start");
    constexpr EtchStr null_json = ETCH_STR_LIT("null");
    constexpr EtchStr script = ETCH_STR_LIT(
        "let pending;"
        "function render(s){return h('text',{text:s.value||s.error||'Waiting'});}"
        "function start(v){pending=request('fetch',v);"
        "pending.then(v=>state.value=v,e=>state.error=e.name||e);}"
        "function onEvent(n,v){if(n==='start')start(v);"
        "if(n==='nested')start({toJSON(){start({nested:1});return {outer:2};}});"
        "if(n==='cancel')pending.cancel();"
        "if(n==='deny'){try{request('different',null);}catch(e){state.error=e.name;}}}");
    bool ok = check(inlay_surface_allow_async_action(surface, name) &&
                    inlay_surface_set_script(surface, script), "allow explicit async action");
    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("deny"), null_json) &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "unregistered async action stays in script");
    ok &= check(inlay_surface_dispatch(surface, start, ETCH_STR_LIT("{\"x\":1}")), "async start event");
    const auto started = inlay_surface_poll_async_action(surface);
    ok &= check(started.struct_size == sizeof(InlayAsyncActionEvent) &&
                started.kind == INLAY_ASYNC_ACTION_START && started.request_id != 0u &&
                str_eq(started.name, "fetch") && str_eq(started.payload_json, "{\"x\":1}"),
                "host receives owned request before completing");
    ok &= check(!inlay_surface_complete_async_action(surface, started.request_id, true, ETCH_STR_LIT("{")) &&
                inlay_surface_complete_async_action(surface, started.request_id, true, ETCH_STR_LIT("\"Ready\"")) &&
                !inlay_surface_complete_async_action(surface, started.request_id, true, null_json),
                "bad JSON preserves request; valid completion settles once");
    uint32_t node_count = 0u;
    const auto* nodes = inlay_surface_nodes(surface, &node_count);
    ok &= check(node_count == 1u && str_eq(nodes[0].text, "Ready"), "completion updates UI");

    constexpr EtchStr cancel = ETCH_STR_LIT("cancel");
    ok &= check(inlay_surface_dispatch(surface, start, null_json) &&
                inlay_surface_dispatch(surface, cancel, null_json) &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "cancellation before poll discards request");
    ok &= check(inlay_surface_dispatch(surface, start, null_json), "start cancellable request");
    const auto running = inlay_surface_poll_async_action(surface);
    ok &= check(running.kind == INLAY_ASYNC_ACTION_START &&
                inlay_surface_dispatch(surface, cancel, null_json), "script cancels started request");
    const auto cancelled = inlay_surface_poll_async_action(surface);
    ok &= check(cancelled.kind == INLAY_ASYNC_ACTION_CANCEL && cancelled.request_id == running.request_id &&
                !inlay_surface_complete_async_action(surface, running.request_id, true, null_json) &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "host sees exactly one cancellation; stale completion rejected");
    const EtchStr state = inlay_surface_state_json(surface);
    ok &= check(state.chars && std::strstr(state.chars, "AbortError") != nullptr,
                "cancel rejects promise with AbortError");

    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("nested"), null_json), "nested request in toJSON");
    const auto nested = inlay_surface_poll_async_action(surface);
    ok &= check(nested.kind == INLAY_ASYNC_ACTION_START && str_eq(nested.payload_json, "{\"nested\":1}"),
                "nested request payload preserved");
    const auto outer = inlay_surface_poll_async_action(surface);
    ok &= check(outer.kind == INLAY_ASYNC_ACTION_START && outer.request_id > nested.request_id &&
                str_eq(outer.payload_json, "{\"outer\":2}"), "outer request gets a distinct ID and payload");
    ok &= check(inlay_surface_complete_async_action(surface, nested.request_id, false, ETCH_STR_LIT("\"Host error\"")),
                "host error rejects promise");
    ok &= check(inlay_surface_set_script(surface, script), "replacing script with requests in flight");
    const auto replaced = inlay_surface_poll_async_action(surface);
    ok &= check(replaced.kind == INLAY_ASYNC_ACTION_CANCEL && replaced.request_id == outer.request_id,
                "script replacement cancels work on the host");

    if (hmr_path) {
        ok &= check(write_file(hmr_path, script.chars) && inlay_surface_enable_hmr(surface, hmr_path) &&
                    inlay_surface_dispatch(surface, start, null_json), "create request under HMR");
        const auto before_bad_hmr = inlay_surface_poll_async_action(surface);
        ok &= check(before_bad_hmr.kind == INLAY_ASYNC_ACTION_START &&
                    write_file(hmr_path, "function render( {") && !inlay_surface_poll_hmr(surface) &&
                    inlay_surface_stats(surface).has_error && inlay_surface_error(surface).length > 0u,
                    "invalid JavaScript in HMR produces a reload error");
        ok &= check(!inlay_surface_poll_hmr(surface) &&
                    inlay_surface_complete_async_action(surface, before_bad_hmr.request_id, true,
                                                       ETCH_STR_LIT("\"Still working\"")),
                    "unchanged invalid file leaves old requests and handlers active");
        nodes = inlay_surface_nodes(surface, &node_count);
        ok &= check(node_count == 1u && str_eq(nodes[0].text, "Still working"),
                    "last good view still updates under reload error");
        ok &= check(inlay_surface_dispatch(surface, start, null_json), "start again while reload error is visible");
        const auto before_hmr = inlay_surface_poll_async_action(surface);
        ok &= check(before_hmr.kind == INLAY_ASYNC_ACTION_START &&
                    write_file(hmr_path, "function render(){return h('text',{text:'Reloaded'});}") &&
                    inlay_surface_poll_hmr(surface) && !inlay_surface_stats(surface).has_error,
                    "hot reload with work running clears the diagnostic");
        const auto after_hmr = inlay_surface_poll_async_action(surface);
        ok &= check(after_hmr.kind == INLAY_ASYNC_ACTION_CANCEL && after_hmr.request_id == before_hmr.request_id,
                    "hot reload cancels work from old script");
        ok &= check(inlay_surface_set_script(surface, script), "restore async lifecycle fixture");
    }

    ok &= check(inlay_surface_dispatch(surface, start, null_json), "start before failed replacement");
    const auto before_failure = inlay_surface_poll_async_action(surface);
    ok &= check(before_failure.kind == INLAY_ASYNC_ACTION_START &&
                !inlay_surface_set_script(surface, ETCH_STR_LIT("function render(){return <Text></Box>;}")),
                "direct invalid script replacement reports error");
    const auto after_failure = inlay_surface_poll_async_action(surface);
    ok &= check(after_failure.kind == INLAY_ASYNC_ACTION_NONE &&
                inlay_surface_complete_async_action(surface, before_failure.request_id, true, ETCH_STR_LIT("\"Still active\"")),
                "failed replacement retains work on the committed surface");
    ok &= check(inlay_surface_set_script(surface, script) && !inlay_surface_stats(surface).has_error,
                "successful replacement clears the candidate error");

    auto policy = inlay_action_policy_default();
    policy.required_keys_csv = ETCH_STR_LIT("id");
    ok &= check(inlay_surface_set_action_policy(surface, name, &policy) &&
                !inlay_surface_set_script(surface, ETCH_STR_LIT(
                    "request('fetch',{id:1});request('fetch',{});function render(){return ui.text('invalid');}")) &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "a policy rejection discards earlier requests from the same load");
    constexpr EtchStr request_on_load = ETCH_STR_LIT(
        "request('fetch',{});function render(){return ui.text('requested');}");
    ok &= check(inlay_surface_set_action_policy(surface, name, nullptr) &&
                inlay_surface_set_script(surface, request_on_load), "removing the policy allows the replacement script");
    const auto before_close = inlay_surface_poll_async_action(surface);
    ok &= check(before_close.kind == INLAY_ASYNC_ACTION_START && str_eq(before_close.name, "fetch") &&
                str_eq(before_close.payload_json, "{}") &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "only the committed script publishes its request");
    inlay_surface_close_async_actions(surface);
    const auto after_close = inlay_surface_poll_async_action(surface);
    ok &= check(after_close.kind == INLAY_ASYNC_ACTION_CANCEL && after_close.request_id == before_close.request_id &&
                !inlay_surface_allow_async_action(surface, name), "close cancels work and prevents new requests");
    ok &= check(!inlay_surface_set_script(surface, request_on_load) &&
                inlay_surface_poll_async_action(surface).kind == INLAY_ASYNC_ACTION_NONE,
                "script replacement cannot reopen closed async actions");
    inlay_surface_destroy(surface);
    return ok;
}

uint32_t find_rect_fill_rgba(EtchContext *ctx, EtchRect bounds) {
    for (uint32_t i = 0; i < etch_frame_prim_count(ctx); ++i) {
        EtchPrim prim = {};
        if (!etch_get_frame_prim(ctx, i, &prim))
            continue;
        if (std::fabs(prim.bounds.x - bounds.x) <= 1.5f &&
            std::fabs(prim.bounds.y - bounds.y) <= 1.5f &&
            std::fabs(prim.bounds.z - bounds.w) <= 1.5f &&
            std::fabs(prim.bounds.w - bounds.h) <= 1.5f &&
            prim.style.y != 0u) {
            return prim.style.y;
        }
    }
    return 0u;
}

const InlayUiNode *find_node_by_id(const InlayUiNode *nodes, uint32_t count, const char *name) {
    const uint32_t target = etch_id(name);
    for (uint32_t i = 0; i < count; ++i) {
        if (nodes[i].id == target)
            return &nodes[i];
    }
    return nullptr;
}

bool test_jsx_transpiler(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;

    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 500;
    frame.viewport_h = 400;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("jsx-transpiler");
    view.width_px = 460;
    view.height_px = 360;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    // 1. Intrinsic tags, PascalCase & function components, fragments, self-closing <Spacer />,
    //    spread override order, JSX inside template literals, comparisons & /regex/g, and Math.max + <Math>.
    static const char jsx_full_script[] = R"JS(
function CustomPill({ id, label, children }) {
  return (
    <row id={id} gap={4}>
      <Badge variant="accent">{label}</Badge>
      {children}
    </row>
  );
}

function render(s) {
  const a = 2, b = 5, c = 9, d = 4;
  const cmpOk = (a < b && c > d);
  const reOk = /<div\s*>/g.test('<div>') && !/<span\s*>/g.test('<div>');
  const mathSum = Math.max(1, 2) + Math.min(3, 4);
  const spreadOverride = { width: 180, height: 24 };
  const tmplTag = `kind:${(<Badge>ok</Badge>).tag}`;
  return (
    <Col id="jroot" width={420} gap={6}>
      <card id="lower_card" padding={6}>
        <>
          <Text id="cmp_txt">{cmpOk && reOk ? 'CMP_RE_OK' : 'BAD'}</Text>
          <Text id="mmax_txt">{String(mathSum)}</Text>
          <Text id="tmpl_txt">{tmplTag}</Text>
        </>
      </card>
      <row id="sp_row" width={260} height={24}>
        <Box id="sp1" width={100} {...spreadOverride} bg="#224466" />
        <Spacer id="self_sp" />
      </row>
      <Box id="sp2" {...spreadOverride} width={120} bg="#335577" />
      <CustomPill id="cpill" label="Fn">
        <Text id="cpill_child">Child</Text>
      </CustomPill>
      <Math id="mtex" tex="x^2 + y^2" fontSize={16} />
    </Col>
  );
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {jsx_full_script, uint32_t(sizeof(jsx_full_script) - 1u), true}),
                "full JSX script loads");
    if (inlay_surface_stats(s).has_error) {
        const auto err = inlay_surface_error(s);
        std::printf("JSX error: %.*s\n", int(err.length), err.chars ? err.chars : "");
    }
    ok &= check(!inlay_surface_stats(s).has_error, "full JSX script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    const auto *cmp_n = find_node_by_id(nodes, cnt, "cmp_txt");
    const auto *mmax_n = find_node_by_id(nodes, cnt, "mmax_txt");
    const auto *tmpl_n = find_node_by_id(nodes, cnt, "tmpl_txt");
    const auto *cpill_c = find_node_by_id(nodes, cnt, "cpill_child");
    const auto *mtex_n = find_node_by_id(nodes, cnt, "mtex");
    ok &= check(cmp_n && str_eq(cmp_n->text, "CMP_RE_OK"),
                "JSX preserves comparisons (a < b && c > d) and /regex/g");
    ok &= check(mmax_n && str_eq(mmax_n->text, "5") && mtex_n && mtex_n->kind == INLAY_UI_MATH,
                "Math.max/min works alongside <Math> tag");
    ok &= check(tmpl_n && str_eq(tmpl_n->text, "kind:badge"),
                "nested JSX inside template literal transpiles cleanly");
    ok &= check(cpill_c && str_eq(cpill_c->text, "Child"),
                "custom JSX function component forwards children");
    ok &= check(has_node_kind(nodes, cnt, INLAY_UI_CARD) &&
                    has_node_kind(nodes, cnt, INLAY_UI_SPACER) &&
                    has_node_kind(nodes, cnt, INLAY_UI_BADGE),
                "lowercase <card>, self-closing <Spacer />, and <Badge> build native nodes");

    step();
    step();
    const auto sp1_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sp1"));
    const auto sp2_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sp2"));
    ok &= check(std::fabs(sp1_b.w - 180.f) <= 0.5f && std::fabs(sp2_b.w - 120.f) <= 0.5f,
                "JSX spread {...p} respects left-to-right override order");

    // 2. 1-to-1 line number preservation in runtime error messages after multiline JSX.
    static const char line_err_script[] =
        "function render() {\n"
        "  const hdr = (\n"
        "    <Col>\n"
        "      <Text>Line 4</Text>\n"
        "    </Col>\n"
        "  );\n"
        "  throw new Error('line7_boom');\n"
        "  return hdr;\n"
        "}\n";
    ok &= check(!inlay_surface_set_script(
                    s, {line_err_script, uint32_t(sizeof(line_err_script) - 1u), true}),
                "runtime error after multiline JSX fails");
    const auto line_err = inlay_surface_error(s);
    ok &= check(line_err.chars && std::strstr(line_err.chars, "line7_boom") != nullptr &&
                    std::strstr(line_err.chars, ":7:") != nullptr,
                "JSX transpiler preserves 1-to-1 line numbers in runtime error stack");

    // 3. Fast-fail JSXSyntaxError on mismatched tags with accurate line number.
    static const char mismatch_script[] =
        "function render() {\n"
        "  return (\n"
        "    <Col>\n"
        "      <Row>\n"
        "        <Text>hi</Text>\n"
        "      </Card>\n"
        "    </Col>\n"
        "  );\n"
        "}\n";
    ok &= check(!inlay_surface_set_script(
                    s, {mismatch_script, uint32_t(sizeof(mismatch_script) - 1u), true}),
                "mismatched JSX tags rejected");
    const auto mm_err = inlay_surface_error(s);
    ok &= check(mm_err.chars && std::strstr(mm_err.chars, "JSXSyntaxError") != nullptr &&
                    std::strstr(mm_err.chars, ":6:") != nullptr,
                "mismatched JSX tag reports JSXSyntaxError with exact line number");

    // 4. disable_jsx = true bypasses transpiler cleanly.
    InlaySurfaceDesc no_jsx_desc = desc;
    no_jsx_desc.disable_jsx = true;
    auto *no_jsx = inlay_surface_create(ctx, &no_jsx_desc);
    ok &= check(no_jsx != nullptr, "create surface with disable_jsx=true");
    if (no_jsx) {
        ok &= check(inlay_surface_set_script(
                        no_jsx, ETCH_STR_LIT("function render(){return h('text',{text:'plain'});}")),
                    "disable_jsx=true runs plain JS");
        ok &= check(!inlay_surface_set_script(
                        no_jsx, ETCH_STR_LIT("function render(){return <Text>nope</Text>;}")),
                    "disable_jsx=true rejects raw JSX");
        const auto nj_err = inlay_surface_error(no_jsx);
        ok &= check(nj_err.chars && std::strstr(nj_err.chars, "JSXSyntaxError") == nullptr,
                    "disable_jsx=true bypasses JSX transpiler (QuickJS SyntaxError)");
        inlay_surface_destroy(no_jsx);
    }

    inlay_surface_destroy(s);
    return ok;
}

bool test_cls_colors_and_themes(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    const EtchTheme dark_t = etch_theme_dark();
    const EtchTheme light_t = etch_theme_light();
    etch_set_theme(&dark_t, ctx);

    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;

    bool ok = true;
    static const char cls_script[] = R"JS(
function render() {
  return (
    <Col id="croot" cls="w-full gap-2 p-2">
      <Box id="util_row" cls="flex-row gap-3 p-4 rounded-xl bg-surface shadow-md hover:bg-hover transition duration-150 ease-out" width={260}>
        <Box id="u1" cls="w-10 h-8 bg-accent/15 rounded-md" />
        <Box id="u2" cls="w-10 h-8 bg-[#334455] rounded-md" />
      </Box>
      <Box id="theme_box" cls="w-16 h-6 bg-surface rounded-md" />
      <Box id="oklch_box" width={80} height={24} bg="oklch(0.7 0.15 240)" />
      <Box id="rgb_box" width={80} height={24} bg="rgb(255 0 0 / 50%)" />
      <Box id="override_box" cls="w-20 h-10 bg-[#112233]" width={150} bg="#445566" />
      <Row gap={8}>
        <Row gap={8} bg="#F8F9F6">
          <Checkbox id="verify" label="Verify" color="#182F2B" />
          <Toggle id="notify" label="Notify" color="#142F33" onColor="#118877" checked />
        </Row>
        <Toggle id="auto" label="Auto" onColor="#118877" />
        <Checkbox id="locked" label="Lock" color="#182F2B" disabled />
      </Row>
    </Col>
  );
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {cls_script, uint32_t(sizeof(cls_script) - 1u), true}),
                "cls & color script loads");
    ok &= check(!inlay_surface_stats(s).has_error, "cls & color script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("cls-colors");
    view.width_px = 400;
    view.height_px = 300;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 400;
    frame.viewport_h = 300;
    frame.dt_seconds = 1.f / 60.f;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    step();
    step();

    const auto row_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "util_row"));
    const auto theme_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "theme_box"));
    const auto u1_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "u1"));
    const auto u2_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "u2"));
    const auto oklch_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "oklch_box"));
    const auto rgb_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "rgb_box"));
    const auto ov_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "override_box"));

    ok &= check(std::fabs(u1_b.x - (row_b.x + 16.f)) <= 1.f &&
                    std::fabs(u1_b.y - (row_b.y + 16.f)) <= 1.f &&
                    std::fabs(u2_b.x - (u1_b.x + u1_b.w + 12.f)) <= 1.f &&
                    std::fabs(u1_b.y - u2_b.y) <= 1.f,
                "cls flex-row gap-3 p-4 layout metrics accurate");

    const uint32_t dark_surf_rgba = etch_color_pack_rgba8(dark_t.bg_surface);
    ok &= check(has_rect_prim(ctx, row_b, dark_surf_rgba, 0, true) &&
                    has_rect_prim(ctx, theme_b, dark_surf_rgba, 0, true),
                "cls bg-surface + rounded-xl resolves live Dark theme token");

    const uint8_t a15 = uint8_t((uint32_t(dark_t.accent.a) * 38u + 127u) / 255u);
    const EtchColor expected_acc15 = etch_rgba8(dark_t.accent.r, dark_t.accent.g, dark_t.accent.b, a15);
    ok &= check(has_rect_prim(ctx, u1_b, etch_color_pack_rgba8(expected_acc15), 0, true),
                "cls bg-accent/15 scales token alpha accurately");

    const EtchColor expected_oklch = etch_color_oklch(0.7f, 0.15f, 240.0f, 1.0f);
    ok &= check(has_rect_prim(ctx, oklch_b, etch_color_pack_rgba8(expected_oklch), 0, false),
                "oklch(0.7 0.15 240) resolves via Etch Oklch");

    const EtchColor expected_rgb50 = etch_rgba8(255u, 0u, 0u, 128u);
    ok &= check(has_rect_prim(ctx, rgb_b, etch_color_pack_rgba8(expected_rgb50), 0, false),
                "rgb(255 0 0 / 50%) resolves modern CSS RGB alpha");

    ok &= check(std::fabs(ov_b.w - 150.f) <= 0.5f && std::fabs(ov_b.h - 40.f) <= 0.5f &&
                    has_rect_prim(ctx, ov_b, etch_color_pack_rgba8(etch_rgba8(0x44, 0x55, 0x66, 255)), 0, false),
                "explicit props override cls width and bg while preserving cls height");

    const auto bounds = [&](const char* id) { return etch_element_bounds(find_surface_eid(nodes, cnt, view.id, id)); };
    const auto ink = etch_color_pack_rgba8(etch_rgb_hex(0x182F2B, 255));
    ok &= check(has_text_prim(ctx, bounds("verify"), ink), "unchecked checkbox uses its explicit label color");
    ok &= check(has_text_prim(ctx, bounds("notify"), etch_color_pack_rgba8(etch_rgb_hex(0x142F33, 255))) &&
                    has_rect_prim(ctx, bounds("notify"), etch_color_pack_rgba8(etch_rgb_hex(0x118877, 255)), 0, true),
                "toggle color styles the label independently of onColor");
    ok &= check(has_text_prim(ctx, bounds("auto"), etch_color_pack_rgba8(dark_t.text_primary)) &&
                    has_text_prim(ctx, bounds("locked"), etch_color_pack_rgba8(dark_t.text_disabled)),
                "track-only and disabled choices keep their theme label colors");

    // Live theme switch Dark -> Light with ZERO JS ticks!
    const uint64_t ticks_before_theme = inlay_surface_stats(s).js_ticks;
    etch_set_theme(&light_t, ctx);
    step();
    const uint32_t light_surf_rgba = etch_color_pack_rgba8(light_t.bg_surface);
    ok &= check(light_surf_rgba != dark_surf_rgba &&
                    has_rect_prim(ctx, theme_b, light_surf_rgba, 0, true),
                "bg-surface updates instantaneously on non-transitioned box in Light theme");
    ok &= check(has_text_prim(ctx, bounds("verify"), ink) &&
                    has_text_prim(ctx, bounds("auto"), etch_color_pack_rgba8(light_t.text_primary)),
                "theme switch updates default choice labels and preserves explicit ink");
    for (int i = 0; i < 30; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_theme,
                "live Dark -> Light theme switch runs zero JS ticks");
    ok &= check(has_rect_prim(ctx, row_b, light_surf_rgba, 0, true),
                "transitioned bg-surface settles to Light theme without JS re-evaluation");

    etch_set_theme(&dark_t, ctx);
    inlay_surface_destroy(s);
    return ok;
}

bool test_transitions_zero_idle_ticks(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;

    bool ok = true;
    static const char trans_script[] = R"JS(
function render(s) {
  return (
    <Col id="tr_root" width={300} gap={12} padding={12}>
      <Box id="tbox" cls="w-32 h-12 bg-[#203040] hover:bg-[#cc4422] transition duration-150 ease-out" />
      <Box id="tfbox" width={64} height={32} bg="#336699" scale={s.big ? 1.25 : 1.0} transition="transform 150ms ease-out" />
      <Button id="feedback" variant="ghost" width={124} borderWidth={2} bg="#102030" color="#ffffff" borderColor="#102030"
        cls="hover:bg-[#204060] hover:border-[#204060] hover:text-[#ffee55] active:bg-[#558899] active:border-[#558899]">Sync</Button>
    </Col>
  );
}
function onEvent(name, v, s) {
  if (name === 'setBig') s.big = !!v;
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {trans_script, uint32_t(sizeof(trans_script) - 1u), true}),
                "transition script loads");
    ok &= check(!inlay_surface_stats(s).has_error, "transition script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("transitions-idle");
    view.width_px = 340;
    view.height_px = 200;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 340;
    frame.viewport_h = 200;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 default_ptr = frame.pointer_pos;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    for (int i = 0; i < 6; ++i)
        step();

    const auto tbox_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "tbox"));
    const uint32_t start_col = etch_color_pack_rgba8(etch_rgba8(0x20, 0x30, 0x40, 255));
    const uint32_t target_col = etch_color_pack_rgba8(etch_rgba8(0xcc, 0x44, 0x22, 255));
    ok &= check(find_rect_fill_rgba(ctx, tbox_b) == start_col, "transition box starts at base color");

    // Hover over tbox -> smooth tween over 150ms with 0 JS ticks!
    const uint64_t ticks_before_hover = inlay_surface_stats(s).js_ticks;
    frame.pointer_pos = {tbox_b.x + tbox_b.w * 0.5f, tbox_b.y + tbox_b.h * 0.5f};
    bool saw_intermediate = false;
    for (int i = 0; i < 6; ++i) {
        step();
        const uint32_t cur = find_rect_fill_rgba(ctx, tbox_b);
        if (cur != 0u && cur != start_col && cur != target_col)
            saw_intermediate = true;
    }
    ok &= check(saw_intermediate, "hover transition interpolates intermediate Oklab color frames");

    for (int i = 0; i < 36; ++i)
        step();
    ok &= check(find_rect_fill_rgba(ctx, tbox_b) == target_col,
                "hover transition reaches exact target color");
    ok &= check(!etch_needs_redraw(ctx), "settled hover transition reports needs_redraw == false");
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_hover,
                "hover transition executes 0 JS ticks during animation and idle");
    frame.pointer_pos = default_ptr;
    for (int i = 0; i < 36; ++i)
        step();

    // Native button feedback shares one motion sample across the fill, stroke and label.
    // Equal fill and stroke endpoints make a single frame of drift visible in the paint stream.
    const EtchRect action = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "feedback"));
    frame.pointer_pos = {action.x + 12.f, action.y + 12.f};
    const auto verify_paint = [&](uint32_t endpoint, bool settled) {
        const uint32_t fill = find_rect_fill_rgba(ctx, action);
        return fill && (settled ? fill == endpoint : fill != endpoint) &&
               has_rect_prim(ctx, action, fill, fill, true);
    };
    // Headless Etch ignores OS motion preferences unless a test overrides them.
    auto prefs = etch_system_preferences(ctx);
    prefs.reduced_motion = false;
    etch_set_system_preferences_override(ctx, &prefs);
    frame.dt_seconds = .1f;
    step();
    frame.dt_seconds = 1.f / 60.f;
    ok &= check(verify_paint(0xff604020u, false) && !has_text_prim(ctx, action, 0xffffffffu) &&
                !has_text_prim(ctx, action, 0xff55eeffu),
                "first hover sample after idle interpolates the shell and text");
    for (int i = 0; i < 32; ++i) step();
    ok &= check(verify_paint(0xff604020u, true) && has_text_prim(ctx, action, 0xff55eeffu),
                "hover reaches the declared border, fill and foreground");
    frame.pointer_down = true;
    step();
    ok &= check(verify_paint(0xff998855u, false), "press stroke follows the fill without snapping");
    for (int i = 0; i < 32; ++i) step();
    ok &= check(verify_paint(0xff998855u, true), "press reaches the declared endpoint");
    frame.pointer_down = false;
    frame.pointer_pos = {330.f, 190.f};
    step();
    ok &= check(verify_paint(0xff302010u, false), "release outside interpolates back to rest");
    for (int i = 0; i < 36; ++i) step();
    ok &= check(verify_paint(0xff302010u, true) && !etch_needs_redraw(ctx) &&
                inlay_surface_stats(s).js_ticks == ticks_before_hover, "feedback returns to sleep without a JS tick");

    prefs.reduced_motion = true;
    etch_set_system_preferences_override(ctx, &prefs);
    frame.pointer_pos = {action.x + 12.f, action.y + 12.f};
    step();
    ok &= check(verify_paint(0xff604020u, true) && has_text_prim(ctx, action, 0xff55eeffu),
                "reduced motion applies hover fill, stroke and text immediately");
    frame.pointer_down = true;
    step();
    ok &= check(verify_paint(0xff998855u, true), "reduced motion applies press immediately");
    frame.pointer_down = false;
    frame.pointer_pos = default_ptr;
    step();
    ok &= check(verify_paint(0xff302010u, true), "reduced motion restores the resting colors immediately");
    etch_set_system_preferences_override(ctx, nullptr);

    // Transform state change and smooth return to identity (does not snap!).
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setBig"), ETCH_STR_LIT("true")),
                "dispatch scale up");
    for (int i = 0; i < 36; ++i)
        step();
    ok &= check(!etch_needs_redraw(ctx), "scaled-up transform settles cleanly");

    const uint64_t ticks_before_ret = inlay_surface_stats(s).js_ticks;
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setBig"), ETCH_STR_LIT("false")),
                "dispatch return to identity transform");
    step();
    step();
    ok &= check(etch_needs_redraw(ctx),
                "returning transform to identity animates smoothly instead of snapping");
    for (int i = 0; i < 36; ++i)
        step();
    ok &= check(!etch_needs_redraw(ctx), "identity return transition settles to needs_redraw == false");
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_ret + 1u,
                "transform return transition executes 0 extra JS ticks during animation and idle");

    inlay_surface_destroy(s);
    return ok;
}

bool test_surface_layout_and_click_regressions(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;

    bool ok = true;
    static const char reg_script[] = R"JS(
function render(s) {
  const deep = [[[ui.text({ id: 'deep3', text: 'Deep3' })]]];
  return (
    <Col id="rroot" width={400} gap={8} padding={8}>
      <Row gap={8}>
        <Box id="neg_sc" width={40} height={24} bg="#4488cc" scale={-2} opacity={0.6} translate={[4, 2]} />
        <Box id="zero_sc" width={40} height={24} bg="#8844cc" scale={0} opacity={0.7} />
      </Row>
      <Row gap={8}>
        <Card id="click_card" width={100} height={34} padding={6} onClick={() => { state.cardClicks = (state.cardClicks || 0) + 1; }}>
          <Text>Card</Text>
        </Card>
        <Box id="click_box" width={100} height={34} padding={6} bg="#223344" onClick={() => { state.boxClicks = (state.boxClicks || 0) + 1; }}>
          <Text>Box</Text>
        </Box>
      </Row>
      <Row gap={8}>
        <Button id="prim_btn" variant="primary" bg="#10b981" color="#111111" width={90} height={32}>Prim</Button>
        <Button id="dang_btn" variant="danger" bg="#991b1b" color="#fef08a" width={90} height={32}>Dang</Button>
        <Button id="dis_btn" variant="primary" bg="#ff00ff" elevation="sm" disabled width={90} height={32} onClick={() => { state.disClicks = (state.disClicks || 0) + 1; }}>Off</Button>
      </Row>
      <Row gap={8}>
        <Button id="ghost_simple" variant="ghost" size="sm" cls="bg-accent text-on-accent">Same</Button>
        <Button id="ghost_cursor" variant="ghost" size="sm" cls="bg-accent text-on-accent cursor-pointer">Same</Button>
        <Button id="ghost_off" variant="ghost" size="sm" cls="bg-accent cursor-pointer" disabled>Off</Button>
        <Text id="sized_text" width={56} cls="w-4 type-label bg-wash-accent text-ink-accent">X</Text>
        <Text id="hidden_text" cls="hidden md:flex">Hidden</Text>
        <Text id="hidden_prop" hidden cls="flex">Hidden</Text>
        <Box id="radius_alias" width={26} height={26} cornerRadius={9} cls="bg-accent border border-strong" />
      </Row>
      <Button id="mbtn" onClick={() => { state.mbtnClicks = (state.mbtnClicks || 0) + 1; }}>
        <Badge id="mbdg" variant="danger">3</Badge> Alerts
      </Button>
      {deep}
      {ui.box(null, s.ins ? ui.text('Ins') : null, ui.text({ id: 'np_a', text: 'NullPropsA' }), ui.text('NullPropsB'))}
    </Col>
  );
}
function onEvent(name, v, s) {
  if (name === 'ins') s.ins = !!v;
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {reg_script, uint32_t(sizeof(reg_script) - 1u), true}),
                "surface regression script loads");
    if (inlay_surface_stats(s).has_error) {
        const auto err = inlay_surface_error(s);
        std::printf("surface regression error: %.*s\n", int(err.length), err.chars ? err.chars : "");
    }
    ok &= check(!inlay_surface_stats(s).has_error, "surface regression script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    const auto *deep3_n = find_node_by_id(nodes, cnt, "deep3");
    const auto *npa_n = find_node_by_id(nodes, cnt, "np_a");
    ok &= check(deep3_n && str_eq(deep3_n->text, "Deep3"),
                "depth-3 nested child arrays flatten cleanly");
    uint32_t npb_id_before = 0u;
    for (uint32_t i = 0; i < cnt; ++i) {
        if (str_eq(nodes[i].text, "NullPropsB"))
            npb_id_before = nodes[i].id;
    }
    ok &= check(npa_n != nullptr && npb_id_before != 0u,
                "ui.box(null, child...) builds children cleanly");

    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("surface-regressions");
    view.width_px = 440;
    view.height_px = 380;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 440;
    frame.viewport_h = 380;
    const EtchVec2 default_ptr = frame.pointer_pos;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_at = [&](EtchRect r) {
        frame.pointer_pos = {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
        frame.pointer_down = true;
        step();
        frame.pointer_down = false;
        step();
        frame.pointer_pos = default_ptr;
        step();
    };

    step();
    step();

    // Bug 1: negative & zero scale boxes render without wiping layer/opacity.
    const auto neg_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "neg_sc"));
    const auto zero_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "zero_sc"));
    ok &= check(neg_b.w > 0.f && zero_b.w > 0.f && etch_frame_prim_count(ctx) > 0u,
                "negative and zero scale clamp cleanly without breaking layer/opacity");

    // Bug 3: primary/danger custom bg & color + disabled rich button.
    const auto theme = etch_get_theme(ctx);
    const auto prim_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "prim_btn"));
    const auto dang_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "dang_btn"));
    const auto dis_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "dis_btn"));
    ok &= check(has_rect_prim(ctx, prim_b, etch_color_pack_rgba8(etch_rgba8(0x10, 0xb9, 0x81, 255)), 0, false) &&
                    has_text_prim(ctx, prim_b, etch_color_pack_rgba8(etch_rgba8(0x11, 0x11, 0x11, 255))),
                "primary button honors custom bg and text color");
    ok &= check(has_rect_prim(ctx, dang_b, etch_color_pack_rgba8(etch_rgba8(0x99, 0x1b, 0x1b, 255)), 0, false) &&
                    has_text_prim(ctx, dang_b, etch_color_pack_rgba8(etch_rgba8(0xfe, 0xf0, 0x8a, 255))),
                "danger button honors custom bg and text color");
    ok &= check(has_rect_prim(ctx, dis_b, etch_color_pack_rgba8(theme.surface_disabled), 0, false) &&
                    !has_rect_prim(ctx, dis_b, etch_color_pack_rgba8(etch_rgba8(0xff, 0x00, 0xff, 255)), 0, false),
                "disabled rich button uses surface_disabled instead of custom bg");

    const auto bounds_for = [&](const char* name) {
        return etch_element_bounds(find_surface_eid(nodes, cnt, view.id, name));
    };
    const auto simple = bounds_for("ghost_simple");
    const auto cursor = bounds_for("ghost_cursor");
    const auto ghost_off = bounds_for("ghost_off");
    const auto accent = etch_color_pack_rgba8(theme.accent);
    const auto on_accent = etch_color_pack_rgba8(etch_color_readable_on(theme.accent));
    ok &= check(simple.w == cursor.w && simple.h == cursor.h &&
                simple.h == etch_control_metrics(ETCH_CONTROL_SMALL, etch_is_touch_density(ctx)).height &&
                has_rect_prim(ctx, simple, accent, 0, true) && has_rect_prim(ctx, cursor, accent, 0, true) &&
                has_text_prim(ctx, simple, on_accent) && has_text_prim(ctx, cursor, on_accent),
                "cursor changes neither the ghost fill, foreground nor size");
    ok &= check(ghost_off.w > 0 && !has_rect_prim(ctx, ghost_off, accent, 0, false) &&
                !has_rect_prim(ctx, ghost_off, etch_color_pack_rgba8(theme.surface_disabled), 0, false),
                "disabled ghost stays clear even with explicit background and cursor");
    // Text paints a glyph run inside a sizing box. Check the space actually
    // reserved between its neighbors, including the two row gaps.
    const float reserved = bounds_for("radius_alias").x - (ghost_off.x + ghost_off.w);
    ok &= check(std::fabs(reserved - (56.f + 2.f * 8.f)) < .01f,
                "Text width overrides cls; hidden nodes reserve no space and flex respects hidden props");
    ok &= check(has_rect_prim(ctx, bounds_for("radius_alias"), accent, etch_color_pack_rgba8(theme.border_control), true),
                "cornerRadius and border-strong reach the rendered primitive");

    const auto wash = etch_tone_colors(&theme, ETCH_TONE_ACCENT);
    const auto tone_box = etch_element_bounds(etch_id_index(find_surface_eid(nodes, cnt, view.id, "sized_text"), 0x7E01u));
    ok &= check(has_rect_prim(ctx, tone_box, etch_color_pack_rgba8(wash.surface), 0, false) &&
                has_text_prim(ctx, tone_box, etch_color_pack_rgba8(wash.ink)),
                "literal tone foreground and background reach the actual text wrapper");

    // Bug 4: multi-child button renders child <Badge> inside button bounds.
    const auto mbtn_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "mbtn"));
    const auto mbdg_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "mbdg"));
    ok &= check(mbtn_b.w > mbdg_b.w && mbdg_b.w > 10.f && mbdg_b.h > 10.f &&
                    mbdg_b.x >= mbtn_b.x && mbdg_b.x + mbdg_b.w <= mbtn_b.x + mbtn_b.w + 1.f,
                "multi-child <Button><Badge>3</Badge> Alerts</Button> lays out badge child");

    // Bug 2 & 3 & 4 clicks: card, box, multi-child button fire; disabled button does NOT.
    const auto card_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "click_card"));
    const auto box_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "click_box"));
    click_at(card_b);
    click_at(box_b);
    click_at(dis_b);
    click_at(mbtn_b);
    const auto st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"cardClicks\":1") != nullptr &&
                    std::strstr(st.chars, "\"boxClicks\":1") != nullptr &&
                    std::strstr(st.chars, "\"mbtnClicks\":1") != nullptr &&
                    std::strstr(st.chars, "disClicks") == nullptr,
                "ui.card, ui.box, multi-child button dispatch onClick while disabled button ignores clicks");

    // Bug 5: sibling ID stability in ui.box(null, ...) across conditional mount.
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("ins"), ETCH_STR_LIT("true")),
                "insert conditional sibling in ui.box(null, ...)");
    nodes = inlay_surface_nodes(s, &cnt);
    uint32_t npb_id_after = 0u;
    for (uint32_t i = 0; i < cnt; ++i) {
        if (str_eq(nodes[i].text, "NullPropsB"))
            npb_id_after = nodes[i].id;
    }
    ok &= check(npb_id_after == npb_id_before,
                "ui.box(null, ...) preserves stable sibling IDs across conditional mount");

    // Bug 8: 0-sized inlay_surface_view grows to fill parent container!
    InlaySurfaceViewDesc grow_view = inlay_surface_view_desc_default();
    grow_view.id = etch_id("grow-surface");
    grow_view.width_px = 0.0f;
    grow_view.height_px = 0.0f;
    auto gframe = etch_frame_desc_default();
    gframe.viewport_w = 500;
    gframe.viewport_h = 400;
    for (int i = 0; i < 2; ++i) {
        etch_begin_frame(ctx, &gframe);
        auto pbox = etch_box_desc_default();
        pbox.axis = ETCH_AXIS_COL;
        pbox.width = etch_sizing_fixed(420.f);
        pbox.height = etch_sizing_fixed(260.f);
        etch_begin_box(&pbox);
        inlay_surface_view(s, &grow_view);
        etch_end_box();
        etch_end_frame(ctx);
    }
    const auto grow_b = etch_element_bounds(grow_view.id);
    ok &= check(std::fabs(grow_b.w - 420.f) <= 1.f && std::fabs(grow_b.h - 260.f) <= 1.f,
                "0-sized inlay_surface_view grows to fill parent container");

    inlay_surface_destroy(s);
    return ok;
}

bool test_terminal_scrolled_rows(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto* surface = inlay_surface_create(ctx, &desc);
    if (!surface) return false;
    const auto script = ETCH_STR_LIT(R"JS(
function render(s) {
    const end = s.alternate ? 'finalB' : 'finalA';
    const direct = '1234567\n\x1b[31m中\x1b[0m\n' + end;
    const scrolling = 'discard\n'.repeat(10) + '\x1b[2J' + 'discard\n'.repeat(8) +
        '1234567\x1b[31m中\x1b[0m\noutdated\r' + end + '\x1b[K';
    return <Terminal cols={8} rows={3} width={225} height={95} showChrome={false}>
        {s.scroll ? scrolling : direct}
    </Terminal>;
}
)JS");
    bool ok = check(inlay_surface_set_script(surface, script), "terminal scroll fixture loads");
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 240;
    frame.viewport_h = 120;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("terminal-scrolled-rows");
    view.width_px = 240;
    view.height_px = 120;
    auto pixels = etch_read_pixels_desc_default();
    pixels.frame_width = 240;
    pixels.frame_height = 120;
    pixels.clear_color = etch_color_black(255);
    pixels.receive = [](const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t pitch, void* data) {
        uint64_t hash = 14695981039346656037ull;
        for (uint32_t y = 0u; y < height; ++y)
            for (uint32_t x = 0u; x < width * 4u; ++x)
                hash = (hash ^ rgba[size_t(y) * pitch + x]) * 1099511628211ull;
        *static_cast<uint64_t*>(data) = hash;
        return true;
    };
    const auto snapshot = [&](EtchStr state, uint64_t& hash) {
        if (!inlay_surface_set_state_json(surface, state)) return false;
        for (unsigned i = 0u; i < 2u; ++i) {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(surface, &view);
            etch_end_frame(ctx);
        }
        pixels.user_data = &hash;
        return etch_render_headless_pixels(ctx, &pixels);
    };
    uint64_t direct_a = 0u, scrolling_a = 0u, scrolling_b = 0u, direct_b = 0u;
    ok &= check(snapshot(ETCH_STR_LIT("{}"), direct_a) &&
                snapshot(ETCH_STR_LIT("{\"scroll\":true}"), scrolling_a) &&
                snapshot(ETCH_STR_LIT("{\"scroll\":true,\"alternate\":true}"), scrolling_b) &&
                snapshot(ETCH_STR_LIT("{\"alternate\":true}"), direct_b),
                "terminal scroll fixture renders all input changes");
    ok &= check(direct_a == scrolling_a && direct_b == scrolling_b && scrolling_a != scrolling_b,
                "terminal scroll, clear, wide glyph wrapping and same-length updates preserve final rows");

    const auto streaming = ETCH_STR_LIT(R"JS(
const parts = ['history\n'.repeat(12) + '\x1b[31mred', '中\nnext\tx', '\x1b', '[1;', '4mX',
    '\x1b]link\x1b', '\\Y', '\x1b[2Jnew\rEND\x1b[K', '\nnext\nrow\nend'];
function render(s) {
    const step = s.step || 0;
    const text = step < 10 ? parts.slice(0, step + 1).join('') : (step === 10 ? 'changed' : '');
    const cols = (step === 8 || step === 9) ? 7 : 8;
    return <Terminal id={s.cold ? 'cold-' + step : 'warm'} cols={cols} rows={3}
                     width={225} height={95} showChrome={false}>{text}</Terminal>;
}
)JS");
    ok &= check(inlay_surface_set_script(surface, streaming), "terminal append fixture loads");
    uint64_t previous = 0u;
    uint32_t different_frames = 0u;
    for (uint32_t step = 0u; step < 12u && ok; ++step) {
        uint64_t warm = 0u, cold = 0u;
        char state[64];
        const int warm_len = std::snprintf(state, sizeof(state), "{\"step\":%u}", step);
        const bool got_warm = snapshot({state, static_cast<uint32_t>(warm_len), false}, warm);
        const int cold_len = std::snprintf(state, sizeof(state), "{\"step\":%u,\"cold\":true}", step);
        ok &= check(got_warm && snapshot({state, static_cast<uint32_t>(cold_len), false}, cold) && warm == cold,
                    "terminal append matches a fresh decode through split escapes, resize and replacement");
        if (step && warm != previous) ++different_frames;
        previous = warm;
    }
    ok &= check(different_frames >= 6u, "terminal streaming fixture changes the rendered screen");
    inlay_surface_destroy(surface);
    return ok;
}

bool test_extended_widgets_and_compositing(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    InlaySurfaceDesc big_desc = desc;
    big_desc.max_text_bytes = 512u * 1024u;
    big_desc.max_nodes = 8192u;
    auto *s = inlay_surface_create(ctx, &big_desc);
    if (!s)
        return false;

    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 720;
    frame.viewport_h = 900;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 default_ptr = frame.pointer_pos;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("extended-widgets");
    view.width_px = 680;
    view.height_px = 860;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_pt = [&](float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = true;
        step();
        frame.pointer_down = false;
        step();
        frame.pointer_pos = default_ptr;
        step();
    };

    // Phase A: Doc (streaming + link click), Terminal (ANSI 256/truecolor + CJK + >8KiB lines growth),
    //          Table (numeric sort 0-JS-tick + row click), Tree/TreeItem, Menu/ContextMenu,
    //          Avatar, Toast (presence enter/exit), Accordion, Skeleton, Progress (ring/indet),
    //          Badge (variant/dot), Switch, blendMode, alphaMask, OpenType tabularNums/noLiga.
    static const char ext_script[] = R"JS(
const BIG_LINES = Array.from({ length: 240 }, (_, i) =>
  `L${i} \x1b[38;2;52;211;153m\x1b[38;5;208m中文测试\x1b[0m 0123456789ABCDEF0123456789`
);
function render(s) {
  return (
    <Col id="eroot" width={640} gap={8} padding={8}>
      <Text id="before_term">BeforeTerm</Text>
      <Doc
        id="udoc"
        width={300}
        blockPadding={4}
        fontSize={16}
        markdown={'[OpenInlayDocs](https://inlay.dev)' + (s.docExtra || '')}
        onLinkClick={e => { state.linkUrl = e.url; }}
      />
      <Table
        id="utbl"
        width={280}
        headerHeight={32}
        rowHeight={30}
        columns={[
          { key: 'name', title: 'Name' },
          { key: 'val', title: 'Value', numeric: true }
        ]}
        rows={[
          { name: 'Beta',  val: '20ms'  },
          { name: 'Alpha', val: '100ms' },
          { name: 'Gamma', val: '9ms'   }
        ]}
        onRowClick={e => { state.clickedRow = e.row; }}
      />
      <Row cls="items-center" gap={10}>
        <Avatar id="uav" name="Ada Lovelace" size="md" status="online" ring />
        <Badge id="ubdg_s" variant="success" dot>Healthy</Badge>
        <Badge id="ubdg_d" variant="danger" dot />
        <Progress id="upring" variant="ring" value={72} min={0} max={100} width={48} height={48} thickness={5} showPercent />
        <Progress id="upind" indeterminate width={100} height={8} />
        <Switch id="usw" label="Mode" size="sm" checked={!!s.sw} onChange={v => { state.sw = v; }} />
      </Row>
      <Row gap={10}>
        <Tree id="utree" width={180}>
          <TreeItem id="ti_root" label="Root" defaultOpen>
            <TreeItem id="ti_leaf" label="LeafNode" leaf onSelect={e => { state.treeSel = e.label; }} />
          </TreeItem>
        </Tree>
        <Accordion id="uacc" title="Details" defaultOpen={false} onToggle={open => { state.accOpen = open; state.accType = typeof open; }}>
          <Text>Accordion Body</Text>
        </Accordion>
      </Row>
      <Row gap={10}>
        <Menu
          id="umnu"
          label="Actions"
          items={[
            { label: 'Copy', shortcut: 'Ctrl+C', value: 'copy' },
            { separator: true },
            { label: 'Delete', danger: true, value: 'del' }
          ]}
          onSelect={e => { state.menuSel = e.value; }}
        />
        <ContextMenu id="uctx" items={['Inspect', 'Reload']}>
          <Box id="uctx_box" width={90} height={28} bg="#1e293b"><Text>Target</Text></Box>
        </ContextMenu>
        <Skeleton id="usk_r" variant="rect" width={80} height={16} animated={false} />
        <Skeleton id="usk_c" variant="circle" width={28} height={28} animated={false} />
        <Skeleton id="usk_t" variant="text" lines={3} width={90} animated={false} />
      </Row>
      <Row gap={8}>
        <Box id="ubm_m" width={40} height={20} bg="#3b82f6" blendMode="multiply" />
        <Box id="ubm_s" width={40} height={20} bg="#10b981" blendMode="screen" />
        <Box id="ubm_a" width={40} height={20} bg="#f59e0b" blendMode="additive" />
        <Box id="uam_f" width={60} height={20} bg="#6366f1" alphaMask="fade-bottom" />
        <Box id="uam_sp" width={60} height={20} bg="#ec4899" alphaMask="spotlight" />
        <Text id="uot" tabularNums noLiga cls="tabular-nums no-liga">0123 fi fl</Text>
      </Row>
      <Terminal id="uterm" title="ansi" cols={42} rows={4} fontSize={11} lines={BIG_LINES} />
      <Toast
        id="utoast"
        open={!!s.toastOpen}
        variant="success"
        title="Saved"
        description="Toast body"
        actionLabel="Undo"
        onClose={() => { state.toastOpen = false; }}
      />
    </Col>
  );
}
function onEvent(name, v, s) {
  if (name === 'docAppend') s.docExtra = v;
  if (name === 'toast') s.toastOpen = !!v;
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {ext_script, uint32_t(sizeof(ext_script) - 1u), true}),
                "extended widgets & compositing props script loads");
    if (inlay_surface_stats(s).has_error) {
        const auto err = inlay_surface_error(s);
        std::printf("extended widgets error: %.*s\n", int(err.length), err.chars ? err.chars : "");
    }
    ok &= check(!inlay_surface_stats(s).has_error, "extended widgets script has no error");

    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    ok &= check(has_node_kind(nodes, cnt, INLAY_UI_DOC) &&
                    has_node_kind(nodes, cnt, INLAY_UI_TERMINAL) &&
                    has_node_kind(nodes, cnt, INLAY_UI_TABLE) &&
                    has_node_kind(nodes, cnt, INLAY_UI_TREE) &&
                    has_node_kind(nodes, cnt, INLAY_UI_TREE_ITEM) &&
                    has_node_kind(nodes, cnt, INLAY_UI_MENU) &&
                    has_node_kind(nodes, cnt, INLAY_UI_CONTEXT_MENU) &&
                    has_node_kind(nodes, cnt, INLAY_UI_AVATAR) &&
                    has_node_kind(nodes, cnt, INLAY_UI_TOAST) &&
                    has_node_kind(nodes, cnt, INLAY_UI_ACCORDION) &&
                    has_node_kind(nodes, cnt, INLAY_UI_SKELETON),
                "all extended widget node kinds present");

    // Verify dynamic s->text growth (> 8 KiB terminal lines) rebased earlier node text cleanly!
    const auto *before_term_n = find_node_by_id(nodes, cnt, "before_term");
    ok &= check(before_term_n && str_eq(before_term_n->text, "BeforeTerm"),
                "terminal >8KiB lines growth preserves and rebases earlier node text");

    step();
    step();

    // Check widget bounds: Avatar, dot-only Badge, Ring Progress, Skeletons, Terminal.
    const auto uav_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "uav"));
    const auto bdg_d_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ubdg_d"));
    const auto ring_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "upring"));
    const auto skr_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "usk_r"));
    const auto skc_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "usk_c"));
    const auto skt_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "usk_t"));
    const auto term_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "uterm"));
    ok &= check(std::fabs(uav_b.w - 32.f) <= 0.5f && std::fabs(uav_b.h - 32.f) <= 0.5f,
                "ui.avatar md renders 32x32");
    ok &= check(std::fabs(bdg_d_b.w - 8.f) <= 0.5f && std::fabs(bdg_d_b.h - 8.f) <= 0.5f,
                "dot-only ui.badge renders 8x8");
    ok &= check(std::fabs(ring_b.w - 48.f) <= 0.5f && std::fabs(ring_b.h - 48.f) <= 0.5f,
                "ui.progress ring renders 48x48");
    ok &= check(std::fabs(skr_b.w - 80.f) <= 0.5f && std::fabs(skc_b.w - 28.f) <= 0.5f &&
                    skt_b.h > 30.f && term_b.w > 100.f && term_b.h > 40.f,
                "ui.skeleton (rect/circle/text) and ui.terminal render with valid bounds");

    // ui.doc link click + streaming prefix append.
    const auto udoc_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "udoc"));
    const float doc_h1 = udoc_b.h;
    click_pt(udoc_b.x + 24.f, udoc_b.y + 12.f);
    auto st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "https://inlay.dev") != nullptr,
                "ui.doc link click dispatches onLinkClick with URL");
    ok &= check(inlay_surface_dispatch(
                    s, ETCH_STR_LIT("docAppend"),
                    ETCH_STR_LIT("\"\\n\\nStreamed paragraph appended via prefix fast-path.\"")),
                "ui.doc streaming prefix append");
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const auto udoc_b2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "udoc"));
    ok &= check(udoc_b2.h > doc_h1 + 10.f, "ui.doc streaming prefix append grows rendered height");

    // ui.table: click numeric Value header -> 0 JS ticks + numeric descending puts 100ms (orig row 1) first!
    // Note: in Etch begin_table, utbl's element_id is the body virtual list below the 32px header.
    const auto tbl_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "utbl"));
    const uint64_t ticks_before_sort = inlay_surface_stats(s).js_ticks;
    click_pt(tbl_b.x + tbl_b.w * 0.72f, tbl_b.y - 16.f);
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_sort,
                "ui.table native column sort runs 0 JS ticks");
    click_pt(tbl_b.x + 60.f, tbl_b.y + 15.f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"clickedRow\":1") != nullptr,
                "ui.table numeric sort orders 100ms > 20ms > 9ms and maps row click to orig row 1");

    // ui.switch toggle via a11y press.
    const uint32_t usw_eid = find_surface_eid(nodes, cnt, view.id, "usw");
    ok &= check(etch_perform_a11y_action(usw_eid, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "activate ui.switch");
    step();
    step();
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"sw\":true") != nullptr,
                "ui.switch updates state to true");

    // ui.treeItem click fires onSelect (click past depth-1 16px indent + 16px chevron spacer onto label).
    nodes = inlay_surface_nodes(s, &cnt);
    const auto leaf_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ti_leaf"));
    click_pt(leaf_b.x + 60.f, leaf_b.y + leaf_b.h * 0.5f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"treeSel\":\"LeafNode\"") != nullptr,
                "ui.treeItem click fires onSelect");

    // ui.accordion header click toggles open and fires onToggle.
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t acc_eid = find_surface_eid(nodes, cnt, view.id, "uacc");
    const auto acc_hdr_b = etch_element_bounds(etch_id_index(acc_eid, 0xC011u));
    click_pt(acc_hdr_b.x + 24.f, acc_hdr_b.y + acc_hdr_b.h * 0.5f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"accOpen\":true") != nullptr &&
                    std::strstr(st_json.chars, "\"accType\":\"boolean\"") != nullptr,
                "ui.accordion toggle opens and dispatches boolean true to onToggle");
    click_pt(acc_hdr_b.x + 24.f, acc_hdr_b.y + acc_hdr_b.h * 0.5f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"accOpen\":false") != nullptr &&
                    std::strstr(st_json.chars, "\"accType\":\"boolean\"") != nullptr,
                "ui.accordion toggle closes and dispatches boolean false to onToggle");

    // ui.menu trigger press opens popup cleanly and Escape dismisses it.
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t mnu_eid = find_surface_eid(nodes, cnt, view.id, "umnu");
    const uint32_t mnu_trig = etch_id_index(mnu_eid, 0xE101u);
    const uint32_t mnu_pop = etch_id_index(mnu_eid, 0xE102u);
    ok &= check(etch_perform_a11y_action(mnu_trig, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "press ui.menu trigger");
    step();
    bool menu_opened = false;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(s, &view);
    menu_opened = etch_is_popup_open(mnu_pop);
    etch_end_frame(ctx);
    ok &= check(menu_opened, "ui.menu opens popup cleanly");
    frame.key_pressed_code = SDLK_ESCAPE;
    step();
    frame.key_pressed_code = 0u;
    bool menu_closed = false;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(s, &view);
    menu_closed = !etch_is_popup_open(mnu_pop);
    etch_end_frame(ctx);
    ok &= check(menu_closed, "ui.menu closes popup on Escape");

    // ui.toast presence enter & exit settles cleanly with 0 extra JS ticks.
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("toast"), ETCH_STR_LIT("true")),
                "open ui.toast");
    for (int i = 0; i < 36; ++i)
        step();
    ok &= check(!inlay_surface_stats(s).has_error && etch_frame_prim_count(ctx) > 0u,
                "ui.toast presence enter renders cleanly");
    const uint64_t ticks_before_toast_exit = inlay_surface_stats(s).js_ticks;
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("toast"), ETCH_STR_LIT("false")),
                "close ui.toast");
    for (int i = 0; i < 48; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_toast_exit + 1u,
                "ui.toast presence exit runs 0 extra JS ticks");

    // Phase B: ui.virtualList — 10,000-item data mode + 10,000-item windowed renderItem mode (O(visible) calls!).
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "reset state for virtualList");
    static const char vlist_data_script[] = R"JS(
const ITEMS_10K = Array.from({ length: 10000 }, (_, i) => 'Item ' + i);
function render() {
  return (
    <VirtualList
      id="vdata"
      items={ITEMS_10K}
      itemHeight={28}
      width={320}
      height={200}
    />
  );
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {vlist_data_script, uint32_t(sizeof(vlist_data_script) - 1u), true}),
                "ui.virtualList 10,000-item data mode loads");
    nodes = inlay_surface_nodes(s, &cnt);
    ok &= check(has_node_kind(nodes, cnt, INLAY_UI_VIRTUAL_LIST) && !inlay_surface_stats(s).has_error,
                "ui.virtualList 10,000-item data mode builds node");
    step();
    step();
    const uint64_t vdata_ticks = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 6; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == vdata_ticks,
                "ui.virtualList 10,000-item data mode runs 0 idle JS ticks");

    static const char vlist_win_script[] = R"JS(
function render(s) {
  s.calls = 0;
  return (
    <VirtualList
      id="vwin"
      count={10000}
      itemHeight={28}
      width={320}
      height={200}
      renderItem={i => {
        s.calls = (s.calls || 0) + 1;
        return <Text key={'r' + i}>{'Row ' + i}</Text>;
      }}
    />
  );
}
)JS";
    ok &= check(inlay_surface_set_script(
                    s, {vlist_win_script, uint32_t(sizeof(vlist_win_script) - 1u), true}),
                "ui.virtualList 10,000-item windowed renderItem mode loads");
    step();
    step();
    const auto vwin_json = inlay_surface_state_json(s);
    int render_calls = 0;
    if (vwin_json.chars) {
        if (const char *p = std::strstr(vwin_json.chars, "\"calls\":"))
            render_calls = std::atoi(p + 8);
    }
    ok &= check(render_calls > 0 && render_calls <= 64,
                "ui.virtualList renderItem invokes O(visible) callbacks, not 10,000");
    const uint64_t vwin_ticks = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 6; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == vwin_ticks,
                "ui.virtualList renderItem mode runs 0 idle JS ticks");

    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){return h('virtualList',{count:1000,itemHeight:8,width:320,height:2560,"
        "renderItem:i=>h('text',{text:'Row '+i})});}")),
        "dense virtual list loads");
    const auto old_height = frame.viewport_h;
    frame.viewport_h = 2600;
    for (int i = 0; i < 5; ++i) step();
    nodes = inlay_surface_nodes(s, &cnt);
    uint32_t rows = 0u;
    for (uint32_t i = 0u; i < cnt; ++i) if (nodes[i].kind == INLAY_UI_TEXT) ++rows;
    ok &= check(rows >= 320u && !inlay_surface_stats(s).has_error, "dense list covers its visible area");
    frame.viewport_h = old_height;

    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){return h('input',{id:'private',type:'password',value:'example-secret'});}")),
        "password input loads");
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t private_id = find_surface_eid(nodes, cnt, view.id, "private");
    EtchA11yNode password_node = {};
    constexpr EtchStr private_value = ETCH_STR_LIT("example-secret");
    ok &= check(etch_find_a11y_node(private_id, &password_node, ctx, nullptr) &&
                (password_node.state_flags & ETCH_A11Y_STATE_PASSWORD) != 0u &&
                (password_node.value_text.length != private_value.length ||
                 std::memcmp(password_node.value_text.chars, private_value.chars, private_value.length) != 0),
                "password value is masked in accessibility");
    for (uint32_t i = 0u; i < cnt; ++i) {
        if (nodes[i].kind == INLAY_UI_INPUT) {
            ok &= check(nodes[i].text.length == 0u, "password excluded from public node text");
        }
    }

    if (InlayDoc* document = inlay_doc_create(ctx, nullptr)) {
        constexpr EtchStr binding = ETCH_STR_LIT("host");
        ok &= check(inlay_doc_append_utf8(document, ETCH_STR_LIT("First paragraph.\n\n")) &&
                    inlay_surface_bind_document(s, binding, document) &&
                    inlay_surface_set_script(s, ETCH_STR_LIT(
                        "function render(){return h('doc',{id:'bound',document:'host',width:320,height:180});}")),
                    "host document bound");
        step();
        nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t view_id = etch_id_index(find_surface_eid(nodes, cnt, view.id, "bound"), 0xD0C0u);
        const uint32_t before = inlay_doc_view_selection(document, view_id).total_bytes;
        const uint64_t ticks = inlay_surface_stats(s).js_ticks;
        ok &= check(inlay_doc_append_utf8(document, ETCH_STR_LIT("Second paragraph.")), "append to bound doc");
        step();
        ok &= check(before > 0u && inlay_doc_view_selection(document, view_id).total_bytes > before &&
                    inlay_surface_stats(s).js_ticks == ticks, "bound doc updates without running JS");
        ok &= check(inlay_surface_bind_document(s, binding, nullptr), "host document unbound");
        inlay_doc_destroy(document);
        step();
    } else {
        ok &= check(false, "create host document");
    }

    EtchTextBuffer* buffer = etch_create_text_buffer(ETCH_STR_LIT("abc"), 0u);
    constexpr EtchStr source_name = ETCH_STR_LIT("source");
    ok &= check(buffer && inlay_surface_bind_text_buffer(s, source_name, buffer) &&
                inlay_surface_set_script(s, ETCH_STR_LIT(
                    "function render(s){return <CodeEditor id='edit' buffer='source' width={320} height={160} "
                    "wordWrap onChange={e=>{s.edited=e.byteLength}}/>;}")), "bind JSX editor buffer");
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t editor_id = find_surface_eid(nodes, cnt, view.id, "edit");
    ok &= check(has_node_kind(nodes, cnt, INLAY_UI_CODE_EDITOR) &&
                etch_perform_a11y_action(editor_id, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr), "focus bound editor");
    step();
    SDL_Event input = {};
    input.type = SDL_EVENT_TEXT_INPUT;
    input.text.text = "字";
    etch_process_event(ctx, &input);
    step();
    const EtchStr state = inlay_surface_state_json(s);
    ok &= check(buffer && etch_text_buffer_byte_length(buffer) == 6u && state.chars &&
                std::strstr(state.chars, "\"edited\":6"), "editor commits to native buffer and sends byte count");
    const uint64_t edit_ticks = inlay_surface_stats(s).js_ticks;
    step();
    ok &= check(inlay_surface_stats(s).js_ticks == edit_ticks, "idle editor has zero script ticks");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){return ui.codeEditor({id:'edit',buffer:'source',readOnly:true});}")), "read-only editor");
    step();
    EtchA11yNode editor_node = {};
    ok &= check(etch_find_a11y_node(editor_id, &editor_node, ctx, nullptr) &&
                (editor_node.state_flags & ETCH_A11Y_STATE_READ_ONLY), "read-only editor semantics");
    etch_process_event(ctx, &input);
    step();
    ok &= check(buffer && etch_text_buffer_byte_length(buffer) == 6u, "read-only editor preserves buffer");
    ok &= check(inlay_surface_bind_text_buffer(s, source_name, nullptr), "unbind native editor buffer");
    step();
    ok &= check(!etch_find_a11y_node(editor_id, &editor_node, ctx, nullptr), "unmounted editor releases reference");
    ok &= check(inlay_surface_bind_text_buffer(s, source_name, buffer), "bind buffer for range callbacks");
    const EtchStr ranges = ETCH_STR_LIT(
        "function render(s){return <Col>"
        "<CodeEditor id='ed' buffer='source' width={300} height={80} "
        "onVisibleRangeChange={r=>{s.ed=(s.ed||0)+1}}/>"
        "<DiffView id='diff' width={300} height={80} oldText='a' newText='b' "
        "onVisibleRangeChange={r=>{s.diff=(s.diff||0)+1}}/>"
        "</Col>;}");
    const auto check_ranges = [&](const char* editor, const char* diff) {
        step();
        step();
        const auto json = inlay_surface_state_json(s);
        return json.chars && std::strstr(json.chars, editor) && std::strstr(json.chars, diff);
    };
    ok &= check(inlay_surface_set_script(s, ranges) && check_ranges("\"ed\":1", "\"diff\":1"),
                "first visible ranges arrive once");
    ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT("throw Error('discard')")) &&
                check_ranges("\"ed\":1", "\"diff\":1"), "failed reload leaves subscriptions unchanged");
    ok &= check(inlay_surface_set_script(s, ranges) && check_ranges("\"ed\":2", "\"diff\":2"),
                "replacement callbacks receive the current ranges once");
    ok &= check(inlay_surface_bind_text_buffer(s, source_name, nullptr), "release range callback buffer");
    etch_destroy_text_buffer(buffer);
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){return ui.col({},...Array.from({length:20},(_,i)=>"
        "ui.doc({key:'file'+i,markdown:'File '+i,height:24})));}")), "twenty native documents");
    step();
    const auto warmed = inlay_surface_stats(s);
    step();
    const auto original_view = view.id;
    view.id = etch_id("second-document-pane");
    step();
    view.id = original_view;
    const auto second_pane = inlay_surface_stats(s);
    ok &= check(warmed.cached_documents == 20u && second_pane.document_cache_misses == warmed.document_cache_misses &&
                second_pane.js_ticks == warmed.js_ticks, "warm documents reused across idle draws and separate views");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT("function render(){return ui.text('closed');}")), "close document panes");
    step();
    ok &= check(inlay_surface_stats(s).cached_documents <= 16u, "surplus inactive document caches released");
    inlay_surface_destroy(s);
    return ok;
}

bool test_payload_and_widget_edge_cases(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    InlaySurfaceDesc big_desc = desc;
    big_desc.max_text_bytes = 512u * 1024u;
    big_desc.max_nodes = 4096u;
    auto *s = inlay_surface_create(ctx, &big_desc);
    if (!s)
        return false;

    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 720;
    frame.viewport_h = 900;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 default_ptr = frame.pointer_pos;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("widget-edge-cases");
    view.width_px = 680;
    view.height_px = 860;
    const auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_pt = [&](float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = true;
        step();
        frame.pointer_down = false;
        step();
        frame.pointer_pos = default_ptr;
        step();
    };
    const auto has_text = [](const InlayUiNode *nodes, uint32_t cnt, const char *lit) {
        for (uint32_t i = 0; i < cnt; ++i) {
            if (str_eq(nodes[i].text, lit))
                return true;
        }
        return false;
    };

    // 1. P0: >64 KiB JSON payload safety (no heap overflow) & control-char escaping (no truncation).
    static const char p0_script[] = R"JS(
const BIG_LBL = 'x'.repeat(70000);
const CTRL_LBL = '\x01\x02\x03\x1f"\\'.repeat(80);
function render() {
  return (
    <Tree id="p0tree" width={300}>
      <TreeItem id="ti_big" label={BIG_LBL} leaf onSelect={e => { state.bigLen = e.label.length; }} />
      <TreeItem id="ti_ctrl" label={CTRL_LBL} leaf onSelect={e => { state.ctrlLen = e.label.length; }} />
    </Tree>
  );
}
)JS";
    ok &= check(inlay_surface_set_script(s, {p0_script, uint32_t(sizeof(p0_script) - 1u), true}),
                "P0 oversized/control-char script loads");
    step();
    step();
    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    const auto big_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ti_big"));
    const auto ctrl_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ti_ctrl"));
    click_pt(big_b.x + 24.f, big_b.y + big_b.h * 0.5f);
    auto st_json = inlay_surface_state_json(s);
    ok &= check(!inlay_surface_stats(s).has_error &&
                    (!st_json.chars || std::strstr(st_json.chars, "bigLen") == nullptr),
                "P0 >64KiB widget event payload safely rejected without crash or error");
    click_pt(ctrl_b.x + 24.f, ctrl_b.y + ctrl_b.h * 0.5f);
    st_json = inlay_surface_state_json(s);
    ok &= check(!inlay_surface_stats(s).has_error && st_json.chars &&
                    std::strstr(st_json.chars, "\"ctrlLen\":480") != nullptr,
                "P0 control-char-heavy JSON string escapes completely without truncation");

    // 2. P1: Two unkeyed side-by-side VirtualList(renderItem) never collide + static-child VirtualList has 0 scroll rebuilds.
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "reset state for vlist collision check");
    static const char vl_script[] = R"JS(
function render() {
  return (
    <Row id="vl_row" width={640} gap={8}>
      <Box id="vl_pane_a" width={200} height={160}>
        <VirtualList count={1000} itemHeight={28} width={200} height={140}
          renderItem={i => <Text key={'a' + i}>{'A_' + i}</Text>} />
      </Box>
      <Box id="vl_pane_b" width={200} height={160}>
        <VirtualList count={1000} itemHeight={28} width={200} height={140}
          renderItem={i => <Text key={'b' + i}>{'B_' + i}</Text>} />
      </Box>
      <Box id="vl_pane_s" width={200} height={160}>
        <VirtualList count={1000} itemHeight={28} width={200} height={140}>
          <Text>StaticRow0</Text>
        </VirtualList>
      </Box>
    </Row>
  );
}
)JS";
    ok &= check(inlay_surface_set_script(s, {vl_script, uint32_t(sizeof(vl_script) - 1u), true}),
                "P1 dual unkeyed VirtualList script loads");
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const auto *pane_a_n = find_node_by_id(nodes, cnt, "vl_pane_a");
    const auto *pane_s_n = find_node_by_id(nodes, cnt, "vl_pane_s");
    const uint32_t pane_a_eid = find_surface_eid(nodes, cnt, view.id, "vl_pane_a");
    const uint32_t pane_s_eid = find_surface_eid(nodes, cnt, view.id, "vl_pane_s");
    const uint32_t vl_a_eid = (pane_a_n && pane_a_n->first_child != UINT32_MAX)
        ? etch_id_index(pane_a_eid, nodes[pane_a_n->first_child].id)
        : 0u;
    const uint32_t vl_s_eid = (pane_s_n && pane_s_n->first_child != UINT32_MAX)
        ? etch_id_index(pane_s_eid, nodes[pane_s_n->first_child].id)
        : 0u;
    ok &= check(vl_a_eid != 0u && vl_s_eid != 0u && has_text(nodes, cnt, "A_0") && has_text(nodes, cnt, "B_0"),
                "P1 both unkeyed VirtualLists render row 0 initially");
    etch_begin_frame(ctx, &frame);
    etch_set_virtual_list_scroll_offset(vl_a_eid, 2800.0, true);
    inlay_surface_view(s, &view);
    etch_end_frame(ctx);
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    ok &= check(has_text(nodes, cnt, "A_100") && has_text(nodes, cnt, "B_0"),
                "P1 scrolling unkeyed VirtualList A refills A_100 while unkeyed VirtualList B stays at B_0");
    const uint64_t vl_idle_ticks = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 6; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == vl_idle_ticks,
                "P1 two unkeyed VirtualLists at different offsets run 0 idle JS ticks");
    etch_begin_frame(ctx, &frame);
    etch_set_virtual_list_scroll_offset(vl_s_eid, 2800.0, true);
    inlay_surface_view(s, &view);
    etch_end_frame(ctx);
    step();
    step();
    ok &= check(inlay_surface_stats(s).js_ticks == vl_idle_ticks,
                "P1 scrolling static-children VirtualList triggers 0 spurious JS rebuilds");

    // A short list must leave the surface's node budget available to its siblings.
    // Check the initial build as well as the tree after the native range is known.
    static const char bounded_rows[] = R"JS(
function render(state) {
  return <Col>
    <VirtualList id="bounded" width={320} height={40} itemHeight={20} overscan={2}
      count={state.size ?? 10000} renderItem={i =>
        <Row height={20}><Text>{'row:' + i}</Text><Text>{'value:' + i}</Text></Row>}/>
    <Text>after-list</Text>
  </Col>;
}
)JS";
    InlaySurfaceDesc limited_desc = desc;
    limited_desc.max_nodes = 64u;
    auto *bounded = inlay_surface_create(ctx, &limited_desc);
    ok &= check(bounded && inlay_surface_set_script(bounded, {bounded_rows, sizeof(bounded_rows) - 1u, true}),
                "short list fits beside a sibling under a small node budget");
    if (bounded) {
        const auto draw = [&] {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(bounded, &view);
            etch_end_frame(ctx);
        };
        const auto contains = [&](const char *label) {
            uint32_t count = 0;
            const auto *tree = inlay_surface_nodes(bounded, &count);
            return has_text(tree, count, label);
        };
        const auto mounted = inlay_surface_stats(bounded).js_ticks;
        ok &= check(contains("row:1") && contains("after-list"), "first build covers visible rows and trailing text");
        draw();
        draw();
        ok &= check(inlay_surface_stats(bounded).js_ticks == mounted, "fixed viewport needs no mount refill");
        nodes = inlay_surface_nodes(bounded, &cnt);
        const auto list_id = find_surface_eid(nodes, cnt, view.id, "bounded");
        etch_begin_frame(ctx, &frame);
        etch_virtual_list_scroll_to_row(list_id, 9999u, 20.f, ETCH_ALIGN_Y_BOTTOM);
        inlay_surface_view(bounded, &view);
        etch_end_frame(ctx);
        draw();
        ok &= check(contains("row:9999") && contains("after-list"), "bounded refill reaches the last row");
        ok &= check(inlay_surface_set_state_json(bounded, ETCH_STR_LIT("{\"size\":0}")), "empty a scrolled list");
        draw();
        ok &= check(!contains("row:9999") && contains("after-list"), "empty range drops stale rows");
        ok &= check(inlay_surface_set_state_json(bounded, ETCH_STR_LIT("{\"size\":3}")), "repopulate an empty list");
        draw();
        ok &= check(contains("row:0") && contains("row:2") && !contains("row:3"), "refill clips to the new count");
        inlay_surface_destroy(bounded);
    }

    static const char many_lists[] = R"JS(
function render() {
  return <Col>{Array.from({ length: 20 }, (_, list) => (
    <VirtualList id={'crowd_' + list} count={200} width={200} height={36} itemHeight={18} overscan={2}
      renderItem={row => <Button id={'item_' + list + '_' + row} height={18}>{list + ':' + row}</Button>} />
  ))}</Col>;
}
)JS";
    ok &= check(inlay_surface_set_script(s, {many_lists, uint32_t(sizeof(many_lists) - 1u), true}),
                "twenty renderItem VirtualLists mount");
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    constexpr uint32_t list_count = 20u;
    constexpr uint32_t middle_list = 10u;
    ok &= check(has_text(nodes, cnt, "0:0") && has_text(nodes, cnt, "19:0"),
                "first and last VirtualLists start at the top");
    etch_begin_frame(ctx, &frame);
    for (uint32_t i = 0u; i < list_count; ++i) {
        if (i == middle_list) continue;
        char name[24];
        std::snprintf(name, sizeof(name), "crowd_%u", i);
        etch_set_virtual_list_scroll_offset(find_surface_eid(nodes, cnt, view.id, name),
                                            double(100u + i) * 18.0, true);
    }
    inlay_surface_view(s, &view);
    etch_end_frame(ctx);
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    bool all_rows_drawn = true;
    for (uint32_t i = 0u; i < list_count; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "item_%u_%u", i, i == middle_list ? 0u : 100u + i);
        const uint32_t row = find_surface_eid(nodes, cnt, view.id, name);
        all_rows_drawn &= row != 0u && etch_element_bounds(row).h > 0.f;
    }
    ok &= check(all_rows_drawn, "twenty VirtualLists draw every refilled range and the untouched middle list");
    const uint64_t many_lists_ticks = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 6; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == many_lists_ticks,
                "twenty VirtualLists run zero idle JavaScript ticks after scrolling");

    // 3. P1: Sparse JS array watchdog safety (`const a = []; a[0x7FFFFFFF] = 'x'`).
    auto *wd = inlay_surface_create(ctx, nullptr);
    ok &= check(wd != nullptr, "watchdog surface for sparse array checks");
    if (wd) {
        const double freq = double(SDL_GetPerformanceFrequency());
        const auto run_bounded = [&](const char *src, bool must_fail, double limit_ms, const char *label) {
            const uint64_t t0 = SDL_GetPerformanceCounter();
            const bool loaded = inlay_surface_set_script(wd, {src, uint32_t(std::strlen(src)), true});
            const double ms = double(SDL_GetPerformanceCounter() - t0) * 1000.0 / freq;
            ok &= check((!must_fail || !loaded) && ms < limit_ms, label);
        };
        run_bounded("const a=[];a[0x7FFFFFFF]='x';function render(){return <Text>{a}</Text>;}",
                    true, native_conversion_limit_ms, "P1 sparse array in <Text> bounded & rejected");
        run_bounded("const a=[];a[0x7FFFFFFF]='x';function render(){return <Terminal lines={a} />;}",
                    true, native_conversion_limit_ms, "P1 sparse array in <Terminal lines> bounded & rejected");
        run_bounded("const a=[];a[0x7FFFFFFF]='x';function render(){return <VirtualList items={a} />;}",
                    false, native_conversion_limit_ms * 3.0, "P1 sparse array in <VirtualList items> bounded by watchdog");
        run_bounded("const a=[];a[0x7FFFFFFF]='x';function render(){return <Table columns={['A']} rows={a} />;}",
                    false, native_conversion_limit_ms * 3.0, "P1 sparse array in <Table rows> bounded by watchdog");
        inlay_surface_destroy(wd);
    }

    // 4. P1: Controlled Table sortColumn switching from non-sortable col 0 -> sortable col 1.
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"sc\":0,\"sd\":false}")),
                "init controlled table sort state");
    static const char ctbl_script[] = R"JS(
function render(s) {
  return (
    <Table
      id="ctbl"
      width={280}
      headerHeight={32}
      rowHeight={30}
      sortColumn={s.sc}
      sortDesc={!!s.sd}
      columns={[
        { key: 'a', title: 'A', sortable: false },
        { key: 'v', title: 'V', numeric: true, sortable: true }
      ]}
      rows={[
        { a: 'R0', v: '50' },
        { a: 'R1', v: '10' },
        { a: 'R2', v: '90' }
      ]}
      onRowClick={e => { state.row = e.row; }}
    />
  );
}
function onEvent(n, v, s) {
  if (n === 'sort') { s.sc = v.c; s.sd = !!v.d; }
}
)JS";
    ok &= check(inlay_surface_set_script(s, {ctbl_script, uint32_t(sizeof(ctbl_script) - 1u), true}),
                "P1 controlled table script loads");
    step();
    step();
    const uint64_t tbl_idle0 = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 4; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == tbl_idle0,
                "P1 controlled table on non-sortable col 0 runs 0 idle JS ticks");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("sort"), ETCH_STR_LIT("{\"c\":1,\"d\":true}")),
                "P1 switch controlled table sortColumn 0 -> 1 desc");
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const auto ctbl_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ctbl"));
    click_pt(ctbl_b.x + 60.f, ctbl_b.y + 15.f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"row\":2") != nullptr,
                "P1 controlled sortColumn switch from non-sortable col 0 to sortable col 1 sorts 90 first (orig row 2)");

    // 5. P1: 16 concurrent <Skeleton animate /> nodes animate cleanly without collision freeze.
    static const char sk16_script[] = R"JS(
function render() {
  const items = [];
  for (let i = 0; i < 16; ++i) {
    items.push(
      <Skeleton key={'sk' + i} id={'sk' + i} variant="rect" width={60} height={12}
                bg="#101820" shimmerColor="#f0f8ff" animate />
    );
  }
  return <Col id="sk_root" width={120} gap={4}>{items}</Col>;
}
)JS";
    ok &= check(inlay_surface_set_script(s, {sk16_script, uint32_t(sizeof(sk16_script) - 1u), true}),
                "P1 16 concurrent animated skeletons script loads");
    const uint64_t sk_ticks0 = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 25; ++i)
        step();
    ok &= check(inlay_surface_stats(s).js_ticks == sk_ticks0,
                "P1 16 animated skeletons run 0 idle JS ticks");
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t sk_base_rgba = etch_color_pack_rgba8(etch_rgba8(0x10u, 0x18u, 0x20u, 0xFFu));
    uint32_t animated_ok = 0u;
    for (int i = 0; i < 16; ++i) {
        char id_buf[16] = {};
        std::snprintf(id_buf, sizeof(id_buf), "sk%d", i);
        const auto b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, id_buf));
        const uint32_t col = find_rect_fill_rgba(ctx, b);
        if (col != 0u && col != sk_base_rgba)
            ++animated_ok;
    }
    ok &= check(animated_ok == 16u,
                "P1 all 16 concurrent <Skeleton animate /> nodes pulse without collision freeze");

    // 6. P2: <Comp children="explicit" />, cls="flex-1" inside <Col> & <Row>,
    //        Button/Avatar events, Menu controlled open={false}, Toast exit disable,
    //        ColorTween duration-0 snap, and non-HMR JSX syntax error state preservation.
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"topen\":true,\"cstep\":0}")),
                "init P2 state");
    static const char p2_script[] = R"JS(
function Comp(props) {
  return <Text id="comp_out">{props.children}</Text>;
}
function render(s) {
  const step = s.cstep || 0;
  const cbg = step === 0 ? '#112233' : (step === 1 ? '#ee2222' : (step === 2 ? '#22ee22' : '#112233'));
  const ccls = step === 2 ? 'transition duration-0' : 'transition duration-200';
  return (
    <Col id="p2root" width={400} gap={6}>
      <Comp children="explicit" />
      <Col id="col_flex" width={200} height={260}>
        <Box width={200} height={60} bg="#223344" />
        <Box id="col_grow" cls="w-full flex-1" bg="#334455" />
      </Col>
      <Row id="row_flex" width={300} height={40}>
        <Box width={80} height={40} bg="#223344" />
        <Box id="row_grow" cls="h-full flex-1" bg="#445566" />
      </Row>
      <Row gap={8}>
        <Button id="p2btn" onHover={h => { state.btnHov = h; }} onFocus={f => { state.btnFoc = f; }}>Btn</Button>
        <Avatar id="p2av" name="Linus Torvalds" onHover={h => { state.avHov = h; }} onRightClick={() => { state.avRc = true; }} />
        <Menu id="p2mnu" open={false} label="Locked" items={['One']} onOpenChange={v => { state.mnuReq = v; }} />
      </Row>
      <Box id="ctw" width={60} height={20} bg={cbg} cls={ccls} />
      <Toast id="p2toast" open={!!s.topen} title="Hi" actionLabel="Undo"
             onAction={() => { state.toastAct = true; }} />
    </Col>
  );
}
function onEvent(n, v, s) {
  if (n === 'topen') s.topen = !!v;
  if (n === 'cstep') s.cstep = v;
  if (n === 'keep') s.kept = v;
}
)JS";
    ok &= check(inlay_surface_set_script(s, {p2_script, uint32_t(sizeof(p2_script) - 1u), true}),
                "P2 polish regressions script loads");
    step();
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const auto *comp_n = find_node_by_id(nodes, cnt, "comp_out");
    ok &= check(comp_n && str_eq(comp_n->text, "explicit"),
                "P2 <Comp children=\"explicit\" /> preserves explicit props.children");
    const auto col_g_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "col_grow"));
    const auto row_g_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "row_grow"));
    ok &= check(std::fabs(col_g_b.h - 200.f) <= 1.f && std::fabs(row_g_b.w - 220.f) <= 1.f,
                "P2 cls=\"flex-1\" grows vertically inside <Col> and horizontally inside <Row>");

    // Button onHover/onFocus & Avatar onHover/onRightClick
    const uint32_t btn_eid = find_surface_eid(nodes, cnt, view.id, "p2btn");
    const auto btn_b = etch_element_bounds(btn_eid);
    frame.pointer_pos = {btn_b.x + btn_b.w * 0.5f, btn_b.y + btn_b.h * 0.5f};
    step();
    step();
    ok &= check(etch_perform_a11y_action(btn_eid, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr),
                "P2 focus button via a11y");
    step();
    step();
    frame.pointer_pos = default_ptr;
    step();
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"btnHov\":") != nullptr &&
                    std::strstr(st_json.chars, "\"btnFoc\":true") != nullptr,
                "P2 Button dispatches onHover and onFocus");

    nodes = inlay_surface_nodes(s, &cnt);
    const auto av_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "p2av"));
    frame.pointer_pos = {av_b.x + av_b.w * 0.5f, av_b.y + av_b.h * 0.5f};
    frame.right_pointer_down = true;
    step();
    frame.right_pointer_down = false;
    step();
    frame.pointer_pos = default_ptr;
    step();
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"avHov\":") != nullptr &&
                    std::strstr(st_json.chars, "\"avRc\":true") != nullptr,
                "P2 Avatar dispatches onHover and onRightClick");

    // Menu controlled open={false} -> zero 1-frame popup flicker + emits onOpenChange(true)
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t mnu_eid = find_surface_eid(nodes, cnt, view.id, "p2mnu");
    const uint32_t mnu_trig = etch_id_index(mnu_eid, 0xE101u);
    const uint32_t mnu_pop = etch_id_index(mnu_eid, 0xE102u);
    ok &= check(etch_perform_a11y_action(mnu_trig, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr),
                "P2 press controlled closed Menu trigger");
    bool flicker_open = true;
    etch_begin_frame(ctx, &frame);
    inlay_surface_view(s, &view);
    flicker_open = etch_is_popup_open(mnu_pop);
    etch_end_frame(ctx);
    st_json = inlay_surface_state_json(s);
    ok &= check(!flicker_open && st_json.chars && std::strstr(st_json.chars, "\"mnuReq\":true") != nullptr,
                "P2 controlled Menu open={false} has zero 1-frame flicker and emits onOpenChange");

    // Toast action button disabled during exit fade-out
    for (int i = 0; i < 20; ++i)
        step();
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t toast_eid = find_surface_eid(nodes, cnt, view.id, "p2toast");
    const auto toast_act_b = etch_element_bounds(etch_id_index(toast_eid, 0x70A1u));
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("topen"), ETCH_STR_LIT("false")),
                "P2 begin Toast exit fade-out");
    step();
    click_pt(toast_act_b.x + toast_act_b.w * 0.5f, toast_act_b.y + toast_act_b.h * 0.5f);
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"toastAct\":true") == nullptr,
                "P2 Toast action button disabled during exit fade-out");

    // ColorTweenSlot duration == 0 snaps slot cleanly before next timed transition
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("cstep"), ETCH_STR_LIT("1")), "cstep 1 (#ee2222)");
    for (int i = 0; i < 20; ++i)
        step();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("cstep"), ETCH_STR_LIT("2")), "cstep 2 (duration-0 #22ee22)");
    step();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("cstep"), ETCH_STR_LIT("3")), "cstep 3 (duration-200 #112233)");
    step();
    nodes = inlay_surface_nodes(s, &cnt);
    const auto ctw_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ctw"));
    const uint32_t ctw_col = find_rect_fill_rgba(ctx, ctw_b);
    const uint8_t ctw_g = static_cast<uint8_t>((ctw_col >> 8) & 0xFFu);
    const uint8_t ctw_r = static_cast<uint8_t>(ctw_col & 0xFFu);
    ok &= check(ctw_g > ctw_r + 80u,
                "P2 ColorTween duration-0 updates slot so next transition starts from snapped green, not stale red");

    // Non-HMR set_script preserves state across JSX syntax error
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("keep"), ETCH_STR_LIT("77")),
                "P2 mutate non-HMR state before JSX syntax error");
    ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT("function render(){return <Box><Text></Box>;}")),
                "P2 broken JSX rejected");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT("function render(s){return <Text>{String(s.kept)}</Text>;}")),
                "P2 valid JSX reloads cleanly");
    st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"kept\":77") != nullptr,
                "P2 non-HMR set_script preserves prior state after JSX syntax error");

    inlay_surface_destroy(s);
    return ok;
}
bool test_scoped_hooks_cls_cache_and_dark(EtchContext *ctx, const InlaySurfaceDesc& functional_desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &functional_desc);
    if (!check(s != nullptr, "scoped hooks surface created")) return false;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("scoped_hooks_cls_view");
    view.width_px = 640.f;
    view.height_px = 480.f;

    auto step_frame = [&](EtchVec2 ptr = {-1.f, -1.f}, bool down = false) {
        auto fd = etch_frame_desc_default();
        fd.viewport_w = 640u;
        fd.viewport_h = 480u;
        fd.pointer_pos = ptr;
        fd.pointer_down = down;
        etch_begin_frame(ctx, &fd);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    // 1. Key-scoped & conditional-mount-safe useState + useRef + useMemo + useCallback + useEffect cleanup
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"showA\":true,\"swap\":false,\"dep\":1,\"tick\":0}")),
                "scoped hooks initial state");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "let memoRuns=0, fxRuns=0, fxCleanups=0, lastCb=null, cbSame=0;"
        "function Counter({label, dep}) {"
        "  const [n, setN] = useState(0);"
        "  const ref = useRef(0);"
        "  ref.current += 1;"
        "  const doubled = useMemo(() => { memoRuns++; return dep * 2; }, [dep]);"
        "  const inc = useCallback(() => setN(c => c + 1), []);"
        "  if (label === 'B') { if (lastCb === inc) cbSame++; lastCb = inc; }"
        "  useEffect(() => { fxRuns++; return () => { fxCleanups++; }; }, [dep]);"
        "  return <Row><Text>{label+':'+n+':'+doubled+':'+ref.current}</Text><Button text={'+'+label} onClick={inc} /></Row>;"
        "}"
        "function Stats() { return <Text>{'M='+memoRuns+',E='+fxRuns+',C='+fxCleanups+',S='+cbSame}</Text>; }"
        "function render(st) {"
        "  const a = st.showA ? <Counter key='a' label='A' dep={st.dep} /> : null;"
        "  const b = <Counter key='b' label='B' dep={st.dep} />;"
        "  return <Col>"
        "    {st.swap ? [b, a] : [a, b]}"
        "    <Stats />"
        "  </Col>;"
        "}"
        "function onEvent(name, val, st) {"
        "  if (name === 'hideA') st.showA = false;"
        "  if (name === 'showA') st.showA = true;"
        "  if (name === 'swap') st.swap = !st.swap;"
        "  if (name === 'dep') st.dep = val;"
        "  if (name === 'noop') st.tick++;"
        "}")),
        "scoped hooks JSX script");

    auto find_text = [&](const char *prefix) -> EtchStr {
        uint32_t cnt = 0;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const size_t plen = std::strlen(prefix);
        for (uint32_t i = 0; i < cnt; ++i) {
            if (nodes[i].kind == INLAY_UI_TEXT && nodes[i].text.length >= plen &&
                std::memcmp(nodes[i].text.chars, prefix, plen) == 0)
            {
                return nodes[i].text;
            }
        }
        return {};
    };
    auto str_is = [](EtchStr a, const char *lit) {
        const size_t n = std::strlen(lit);
        return a.length == n && a.chars && std::memcmp(a.chars, lit, n) == 0;
    };

    // Initial mount: both A and B mounted -> memoRuns=2, fxRuns=2, fxCleanups=0
    ok &= check(str_is(find_text("A:"), "A:0:2:1") && str_is(find_text("B:"), "B:0:2:1"),
                "scoped hooks initial render values");
    step_frame();
    uint32_t cnt = 0;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    uint32_t btn_b_id = 0;
    for (uint32_t i = 0; i < cnt; ++i) {
        if (nodes[i].kind == INLAY_UI_BUTTON && str_is(nodes[i].text, "+B")) {
            uint32_t path[16] = {};
            uint32_t depth = 0;
            uint32_t cur = i;
            while (cur < cnt && depth < 16) {
                path[depth++] = nodes[cur].id;
                uint32_t parent = UINT32_MAX;
                for (uint32_t p = 0; p < cnt; ++p) {
                    for (uint32_t ch = nodes[p].first_child; ch != UINT32_MAX && ch < cnt; ch = nodes[ch].next_sibling) {
                        if (ch == cur) { parent = p; break; }
                    }
                    if (parent != UINT32_MAX) break;
                }
                cur = parent;
            }
            uint32_t eid = view.id;
            for (uint32_t d = depth; d > 0; --d) eid = etch_id_index(eid, path[d - 1]);
            btn_b_id = eid;
            break;
        }
    }
    const EtchRect bb = etch_element_bounds(btn_b_id);
    ok &= check(bb.w > 0.f && bb.h > 0.f, "+B button bounds valid");
    const EtchVec2 bp = {bb.x + bb.w * 0.5f, bb.y + bb.h * 0.5f};
    step_frame(bp, true);
    step_frame(bp, false);
    ok &= check(str_is(find_text("A:"), "A:0:2:2") && str_is(find_text("B:"), "B:1:2:2"),
                "scoped useState click increments only B");
    ok &= check(str_is(find_text("M="), "M=2,E=2,C=0,S=1"),
                "useMemo/useCallback/useEffect stable when dep unchanged");

    // Hide A: A unmounts -> A's useEffect cleanup runs (C=1), B preserves state B:1!
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("hideA"), ETCH_STR_LIT("null")), "hide A");
    ok &= check(find_text("A:").length == 0 && str_is(find_text("B:"), "B:1:2:3"),
                "hiding A preserves B state cleanly");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("noop"), ETCH_STR_LIT("null")), "noop render after hideA");
    ok &= check(str_is(find_text("M="), "M=2,E=2,C=1,S=3"),
                "unmount cleanup ran exactly once and callback identity held");

    // Remount A + swap order: A starts fresh at 0 while B stays at 1!
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("showA"), ETCH_STR_LIT("null")), "show A");
    step_frame();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("swap"), ETCH_STR_LIT("null")), "swap A and B");
    ok &= check(str_is(find_text("A:"), "A:0:2:2") && str_is(find_text("B:"), "B:1:2:6"),
                "keyed swap keeps B=1 and fresh A=0 isolated");

    // Change dep 1 -> 5: both useMemo & useEffect re-run with cleanups first!
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("dep"), ETCH_STR_LIT("5")), "change dep to 5");
    ok &= check(str_is(find_text("A:"), "A:0:10:3") && str_is(find_text("B:"), "B:1:10:7"),
                "useMemo recomputed on dep change");
    step_frame();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("noop"), ETCH_STR_LIT("null")), "observe post-dep counters");
    ok &= check(str_is(find_text("M="), "M=5,E=5,C=3,S=7"),
                "useEffect cleanup ran before re-run on dep change");

    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        let broken=false, attempts=0, effects=0, cleanups=0, clicks=0, reset=0, retry;
        function Panel(){
            ++attempts;
            useEffect(()=>{ ++effects; return ()=>{ ++cleanups; }; },[broken]);
            if (broken) throw Error('chart offline');
            return ui.text('healthy');
        }
        function Sibling(){ return <Text>{'sibling '+clicks+' '+attempts+' '+effects+' '+cleanups}</Text>; }
        function render(){
            return <Col>
                <ErrorBoundary key="chart" resetKey={reset} render={()=>h(Panel,{})}
                    fallback={(e,r)=>{ retry=r; return ui.text(e.message); }} />
                <Sibling />
            </Col>;
        }
        function onEvent(name){
            if(name==='break') broken=true;
            if(name==='click') ++clicks;
            if(name==='retry'){ broken=false; retry(); }
            if(name==='reset'){ broken=false; ++reset; }
        }
    )JS")), "mount scoped error boundary");
    step_frame();
    ok &= check(str_is(find_text("healthy"), "healthy") &&
                inlay_surface_dispatch(s, ETCH_STR_LIT("break"), ETCH_STR_LIT("null")) &&
                str_is(find_text("chart offline"), "chart offline") && !inlay_surface_stats(s).has_error,
                "failed panel displays its fallback");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("click"), ETCH_STR_LIT("null")) &&
                str_is(find_text("sibling"), "sibling 1 2 1 1"), "sibling updates, failed effects discarded");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("retry"), ETCH_STR_LIT("null")) &&
                str_is(find_text("healthy"), "healthy"), "retry remounts healthy panel");
    step_frame();
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("break"), ETCH_STR_LIT("null")) &&
                inlay_surface_dispatch(s, ETCH_STR_LIT("reset"), ETCH_STR_LIT("null")) &&
                str_is(find_text("sibling"), "sibling 1 5 2 2"), "retry and resetKey remount only failed panel");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        function render(){return ui.errorBoundary({render:()=>ui.errorBoundary({
            render:()=>{throw 0;},fallback:()=>{throw Error('fallback failed');}
        })});}
    )JS")) && str_is(find_text("Error:"), "Error: fallback failed"),
                "nested boundary contains failing fallback");

    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        let outer=0, inner=0, plain=0, removed=0, active=0, reverse=false, hide=false, update;
        function Label(p){
            ++plain;
            useEffect(()=>()=>{++removed;},[]);
            return ui.text('static '+p.i);
        }
        const CardPanel=memo(Label);
        const Counter=memo(function Counter(){
            ++inner;
            const [n,set]=useState(0);
            update=set;
            return ui.text('inner '+n);
        });
        const Group=memo(function Group(){ ++outer; return h(Counter,{}); });
        function Calls(){ return ui.text('calls '+outer+' '+inner+' '+plain+' '+removed); }
        function render(){
            const cards=[];
            for(let j=0;j<50;++j) {
                const i=reverse?49-j:j;
                if(!hide || i!==0) cards.push(h(CardPanel,{key:i,i}));
            }
            return ui.col({},cards,h(Group,{}),ui.text('active '+active),h(Calls,{}));
        }
        function onEvent(k){
            if(k==='active') ++active;
            if(k==='reverse') reverse=!reverse;
            if(k==='update') update(n=>n+1);
            if(k==='hide') hide=true;
        }
    )JS")), "mount nested memo components and 50 panels");
    step_frame();
    if (const auto error = inlay_surface_error(s); error.length)
        std::fprintf(stderr, "memo mount: %.*s\n", int(error.length), error.chars);
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("active"), ETCH_STR_LIT("null")) &&
                str_is(find_text("active"), "active 1") &&
                str_is(find_text("calls"), "calls 1 1 50 0"), "unchanged panels skip component execution");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("update"), ETCH_STR_LIT("null")) &&
                str_is(find_text("inner"), "inner 1") && str_is(find_text("calls"), "calls 2 2 50 0"),
                "nested state invalidates memo ancestors");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("reverse"), ETCH_STR_LIT("null")) &&
                str_is(find_text("static"), "static 49") && str_is(find_text("calls"), "calls 2 2 50 0"),
                "keyed reorder keeps cached trees and effects");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("hide"), ETCH_STR_LIT("null")) &&
                inlay_surface_dispatch(s, ETCH_STR_LIT("active"), ETCH_STR_LIT("null")) &&
                str_is(find_text("calls"), "calls 2 2 50 1"), "memo subtree cleanup occurs once");

    // 2. Live `dark:` Tailwind prefix with 0 JS ticks across Light <-> Dark theme switches
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"n\":0}")), "dark cls state");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(st) {"
        "  return <Box cls='w-40 h-20 p-3 rounded-lg bg-[#FFFFFF] dark:bg-[#112233] border border-[#DDDDDD] dark:border-[#445566]'>"
        "    <Text cls='text-[#111111] dark:text-[#EEEEEE]'>{'Mode ' + st.n}</Text>"
        "  </Box>;"
        "}")),
        "dark: cls script");
    const uint64_t ticks_before_theme = inlay_surface_stats(s).js_ticks;
    auto has_rect_color = [&](uint32_t expected_rgba8) -> bool {
        const uint32_t pcnt = etch_frame_prim_count(ctx);
        for (uint32_t i = 0; i < pcnt; ++i) {
            EtchPrim p = {};
            if (etch_get_frame_prim(ctx, i, &p) &&
                (p.style.x & 15u) == uint32_t(ETCH_PRIM_RECT) && p.style.y == expected_rgba8)
            {
                return true;
            }
        }
        return false;
    };
    const EtchTheme prev_theme = etch_get_theme(ctx);
    const EtchTheme light_t = etch_theme_light();
    const EtchTheme dark_t = etch_theme_dark();
    etch_set_theme(&light_t, ctx);
    step_frame();
    ok &= check(has_rect_color(etch_color_pack_rgba8(etch_rgb_hex(0xFFFFFFu, 255u))),
                "light theme uses base bg-[#FFFFFF]");
    etch_set_theme(&dark_t, ctx);
    step_frame();
    ok &= check(has_rect_color(etch_color_pack_rgba8(etch_rgb_hex(0x112233u, 255u))),
                "dark theme switches live to dark:bg-[#112233]");
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_theme,
                "dark: theme switch runs 0 JS ticks");
    etch_set_theme(&prev_theme, ctx);

    // 3. ClsCache stress & latency check (150 repeated Tailwind cards = 301 nodes across 15 rebuilds)
    ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"v\":0}")), "cls cache bench state");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(st) {"
        "  const items = [];"
        "  for (let i = 0; i < 150; ++i) {"
        "    items.push(<Row key={i} cls='w-full px-3 py-2 gap-2 items-center rounded-md bg-surface dark:bg-elevated border border-subtle hover:bg-hover transition-colors'>"
        "<Text cls='text-sm font-medium text-primary dark:text-[#F8FAFC]'>{'Row ' + i + ':' + st.v}</Text>"
        "</Row>);"
        "  }"
        "  return <Col cls='w-full gap-1 p-2'>{items}</Col>;"
        "}"
        "function onEvent(n, v, st) { if (n === 'bump') st.v++; }")),
        "150-row cls cache script");
    double rebuild_ms[15] = {};
    for (int i = 0; i < 15; ++i) {
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bump"), ETCH_STR_LIT("null")), "cls bench bump");
        rebuild_ms[i] = inlay_surface_stats(s).last_tick_ms;
    }
    for (int i = 1; i < 15; ++i)
        for (int j = i; j > 0 && rebuild_ms[j] < rebuild_ms[j - 1]; --j) {
            const double tmp = rebuild_ms[j]; rebuild_ms[j] = rebuild_ms[j - 1]; rebuild_ms[j - 1] = tmp;
        }
    std::printf("Cached 150-row (301-node) cls rebuild median: %.3fms\n", rebuild_ms[7]);
    ok &= check(inlay_surface_stats(s).node_count == 301u && rebuild_ms[7] < 3.0,
                "cached 150-row cls rebuild stays fast and complete");

    inlay_surface_destroy(s);
    return ok;
}

bool test_i2_audit_features(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 960;
    frame.viewport_h = 640;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 default_ptr = frame.pointer_pos;

    // ------------------------------------------------------------------------
    // 1. #14 Action Permissions, Required Keys & Audit Hook
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #14 surface create");
        struct AuditLog {
            bool allow;
            uint32_t calls;
            InlayActionPermission last_perm;
            bool last_req_approval;
            char last_name[64];
        };
        AuditLog audit = {false, 0u, INLAY_ACTION_READ, false, {}};
        int action_calls = 0;

        auto on_delete = [](InlaySurface *, EtchStr, void *user) {
            ++(*static_cast<int *>(user));
        };
        auto on_audit = [](InlaySurface *, EtchStr name, InlayActionPermission perm,
                           bool req_approval, EtchStr, void *user) -> bool {
            auto *log = static_cast<AuditLog *>(user);
            ++log->calls;
            log->last_perm = perm;
            log->last_req_approval = req_approval;
            const uint32_t n = name.length < 63u ? name.length : 63u;
            if (n > 0u) std::memcpy(log->last_name, name.chars, n);
            log->last_name[n] = '\0';
            return log->allow;
        };

        ok &= check(inlay_surface_bind_action(s, ETCH_STR_LIT("delete_item"), on_delete, &action_calls),
                    "i2 #14 bind action");
        ok &= check(inlay_surface_allow_async_action(s, ETCH_STR_LIT("purge_all")),
                    "i2 #14 allow async action");

        InlayActionPolicy pol = inlay_action_policy_default();
        pol.permission = INLAY_ACTION_DESTRUCTIVE;
        pol.require_approval = true;
        pol.required_keys_csv = ETCH_STR_LIT("id, confirm");
        ok &= check(inlay_surface_set_action_policy(s, ETCH_STR_LIT("delete_item"), &pol),
                    "i2 #14 set sync action policy");

        InlayActionPolicy apol = inlay_action_policy_default();
        apol.permission = INLAY_ACTION_DESTRUCTIVE;
        apol.require_approval = true;
        apol.required_keys_csv = ETCH_STR_LIT("scope");
        ok &= check(inlay_surface_set_action_policy(s, ETCH_STR_LIT("purge_all"), &apol),
                    "i2 #14 set async action policy");

        static const char policy_script[] = R"JS(
function render(st) { return <Text>{String(st.res || '')}</Text>; }
function onEvent(n, v, st) {
  if (n === 'sync') { st.res = String(action('delete_item', v)); }
  if (n === 'async') {
    try { request('purge_all', v); st.res = 'async_ok'; }
    catch (e) { st.res = 'async_blocked'; }
  }
}
)JS";
        ok &= check(inlay_surface_set_script(s, {policy_script, uint32_t(sizeof(policy_script) - 1u), true}),
                    "i2 #14 load policy script");

        // Missing required key -> blocked cleanly without error
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("sync"), ETCH_STR_LIT("{\"id\":1}")),
                    "i2 #14 missing key dispatch ok");
        ok &= check(action_calls == 0 && std::strstr(inlay_surface_state_json(s).chars, "\"false\"") != nullptr,
                    "i2 #14 missing required key blocked");

        // All required keys, require_approval=true, no audit hook -> blocked
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("sync"), ETCH_STR_LIT("{\"id\":1,\"confirm\":true}")),
                    "i2 #14 no-hook approval dispatch ok");
        ok &= check(action_calls == 0 && std::strstr(inlay_surface_state_json(s).chars, "\"false\"") != nullptr,
                    "i2 #14 require_approval blocks without audit hook");

        // Audit hook denies -> blocked, audit recorded metadata
        inlay_surface_set_action_audit_hook(s, on_audit, &audit);
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("sync"), ETCH_STR_LIT("{\"id\":1,\"confirm\":true}")),
                    "i2 #14 audit-deny dispatch ok");
        ok &= check(action_calls == 0 && audit.calls == 1u &&
                        audit.last_perm == INLAY_ACTION_DESTRUCTIVE && audit.last_req_approval &&
                        std::strcmp(audit.last_name, "delete_item") == 0,
                    "i2 #14 audit hook deny blocks and reports metadata");

        // Audit hook allows -> runs action
        audit.allow = true;
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("sync"), ETCH_STR_LIT("{\"id\":1,\"confirm\":true}")),
                    "i2 #14 audit-allow dispatch ok");
        ok &= check(action_calls == 1 && std::strstr(inlay_surface_state_json(s).chars, "\"true\"") != nullptr,
                    "i2 #14 audit hook allow executes action");

        // Async action blocked by audit deny and missing key, allowed when valid + approved
        audit.allow = false;
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("async"), ETCH_STR_LIT("{\"scope\":\"all\"}")),
                    "i2 #14 async deny dispatch ok");
        ok &= check(std::strstr(inlay_surface_state_json(s).chars, "async_blocked") != nullptr &&
                        inlay_surface_poll_async_action(s).kind == INLAY_ASYNC_ACTION_NONE,
                    "i2 #14 async action blocked by audit deny");

        audit.allow = true;
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("async"), ETCH_STR_LIT("{}")),
                    "i2 #14 async missing key dispatch ok");
        ok &= check(std::strstr(inlay_surface_state_json(s).chars, "async_blocked") != nullptr &&
                        inlay_surface_poll_async_action(s).kind == INLAY_ASYNC_ACTION_NONE,
                    "i2 #14 async action blocked by missing required key");

        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("async"), ETCH_STR_LIT("{\"scope\":\"all\"}")),
                    "i2 #14 async allow dispatch ok");
        const auto aev = inlay_surface_poll_async_action(s);
        ok &= check(aev.kind == INLAY_ASYNC_ACTION_START && str_eq(aev.name, "purge_all"),
                    "i2 #14 async action starts when policy + audit pass");
        inlay_surface_close_async_actions(s);

        // Direct dispatch_one_event host action fallback respects policy + audit hook
        ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT("function render(){return <Text>direct</Text>;}")),
                    "i2 #14 direct action script");
        audit.allow = false;
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("delete_item"), ETCH_STR_LIT("{\"id\":9,\"confirm\":true}")),
                    "i2 #14 direct deny dispatch ok");
        ok &= check(action_calls == 1, "i2 #14 direct host action blocked by audit deny");
        audit.allow = true;
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("delete_item"), ETCH_STR_LIT("{\"id\":9,\"confirm\":true}")),
                    "i2 #14 direct allow dispatch ok");
        ok &= check(action_calls == 2, "i2 #14 direct host action runs when audit allows");

        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 2. #50 True Native Node Subtree Reuse for memo()
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #50 surface create");
        static const char memo_script[] = R"JS(
const ItemCard = memo(function ItemCard(p) {
  return (
    <Box cls="p-2 bg-surface rounded-md">
      <Text>{'Card ' + p.idx}</Text>
      <Text>{p.label}</Text>
    </Box>
  );
});
function render(st) {
  const list = [];
  for (let i = 0; i < 10; ++i) {
    list.push(<ItemCard key={i} idx={i} label={i === 0 ? (st.lbl0 || 'Alpha') : ('Fixed-' + i)} />);
  }
  return <Col id="mroot"><Text>{'Tick ' + (st.tick || 0)}</Text>{list}</Col>;
}
function onEvent(n, v, st) {
  if (n === 'bump') st.tick = (st.tick || 0) + 1;
  if (n === 'rename') st.lbl0 = String(v);
}
)JS";
        ok &= check(inlay_surface_set_script(s, {memo_script, uint32_t(sizeof(memo_script) - 1u), true}),
                    "i2 #50 memo script loads");
        ok &= check(inlay_surface_memo_reused_nodes(s) == 0u, "i2 #50 initial cold mount has 0 reused nodes");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bump"), ETCH_STR_LIT("null")), "i2 #50 bump 1");
        const uint64_t r1 = inlay_surface_memo_reused_nodes(s);
        ok &= check(r1 >= 30u, "i2 #50 memo splices native subtrees (30+ nodes reused on bump 1)");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bump"), ETCH_STR_LIT("null")), "i2 #50 bump 2");
        const uint64_t r2 = inlay_surface_memo_reused_nodes(s);
        ok &= check(r2 >= r1 + 30u, "i2 #50 memo continues reusing native subtrees on bump 2");

        // Changing prop on card 0 invalidates only card 0 while cards 1..9 reuse natively.
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("rename"), ETCH_STR_LIT("\"Omega\"")), "i2 #50 rename card 0");
        const uint64_t r3 = inlay_surface_memo_reused_nodes(s);
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        bool found_omega = false;
        for (uint32_t i = 0u; i < ncnt; ++i) {
            if (str_eq(nodes[i].text, "Omega")) found_omega = true;
        }
        ok &= check(found_omega && r3 == r2 + 27u,
                    "i2 #50 invalidated memo card rebuilds while 9 unchanged cards reuse natively");
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 3. #51 InlayModel 1,000,000-row VirtualList & Tree + notify_change
    // ------------------------------------------------------------------------
    {
        struct BigModelData {
            uint32_t reads;
            uint32_t version;
            char label[64];
            char detail[64];
        };
        BigModelData mdata = {0u, 1u, {}, {}};
        auto read_model = [](uint32_t index, InlayModelRow *out_row, void *user) -> bool {
            auto *d = static_cast<BigModelData *>(user);
            ++d->reads;
            out_row->row_id = uint64_t(index) + 1000ull;
            out_row->depth = index % 3u;
            out_row->has_children = (index % 3u) == 0u;
            out_row->expanded = true;
            const int ln = std::snprintf(d->label, sizeof(d->label), "Row %u v%u", index, d->version);
            const int dn = std::snprintf(d->detail, sizeof(d->detail), "Detail #%u", index);
            out_row->label = {d->label, ln > 0 ? uint32_t(ln) : 0u, false};
            out_row->detail = {d->detail, dn > 0 ? uint32_t(dn) : 0u, false};
            out_row->badge = ETCH_STR_LIT("MODEL");
            return true;
        };

        InlayModel *model = inlay_model_create(read_model, &mdata);
        ok &= check(model != nullptr, "i2 #51 model create");
        if (model) {
            inlay_model_set_count(model, 1000000u);
            ok &= check(inlay_model_count(model) == 1000000u && inlay_model_revision(model) == 2u,
                        "i2 #51 model 1,000,000 count & revision");

            auto *s = inlay_surface_create(ctx, &desc);
            if (s) {
                ok &= check(inlay_surface_bind_model(s, ETCH_STR_LIT("big_rows"), model),
                            "i2 #51 bind model");
                static const char model_script[] = R"JS(
function render() {
  return (
    <Col id="m_root" width={400} gap={8}>
      <VirtualList id="m_vlist" model="big_rows" height={180} itemHeight={30} />
      <Tree id="m_tree" model="big_rows" height={120} rowHeight={24} />
    </Col>
  );
}
)JS";
                ok &= check(inlay_surface_set_script(s, {model_script, uint32_t(sizeof(model_script) - 1u), true}),
                            "i2 #51 model script loads");
                uint32_t ncnt = 0u;
                const auto *nodes = inlay_surface_nodes(s, &ncnt);
                InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
                view.id = etch_id("i2-model-view");
                view.width_px = 420.f;
                view.height_px = 360.f;
                const uint32_t vlist_eid = find_surface_eid(nodes, ncnt, view.id, "m_vlist");
                const uint32_t tree_eid = find_surface_eid(nodes, ncnt, view.id, "m_tree");

                const auto step = [&] {
                    etch_begin_frame(ctx, &frame);
                    inlay_surface_view(s, &view);
                    etch_end_frame(ctx);
                };

                const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
                step();
                step();
                ok &= check(mdata.reads > 0u && mdata.reads < 256u && inlay_surface_stats(s).js_ticks == ticks0,
                            "i2 #51 1M-row model renders only visible slice with 0 JS ticks");

                // Scroll to row 500,000 and select it natively (row_id = 501000)
                etch_virtual_list_scroll_to_row(vlist_eid, 500000u, 30.f, ETCH_ALIGN_Y_TOP);
                step();
                const uint32_t row500k_eid =
                    etch_id_index(vlist_eid, static_cast<uint32_t>(501000ull ^ (501000ull >> 32)));
                ok &= check(etch_perform_a11y_action(row500k_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                            "i2 #51 select row 500000 via A11y");
                step();
                step();
                EtchA11yNode row_a11y = {};
                ok &= check(etch_find_a11y_node(row500k_eid, &row_a11y, ctx, nullptr) &&
                                row_a11y.role == ETCH_A11Y_LIST_ITEM &&
                                (row_a11y.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u &&
                                str_eq(row_a11y.label, "Row 500000 v1"),
                            "i2 #51 selected row 500000 has LIST_ITEM role & SELECTED state");

                // Incremental notify_change + count update preserves scroll & selection with 0 JS ticks!
                const double scroll_before = etch_virtual_list_scroll_offset(vlist_eid);
                const uint64_t rev_before = inlay_model_revision(model);
                mdata.version = 2u;
                inlay_model_notify_change(model, 500000u, 1u);
                inlay_model_set_count(model, 1000005u);
                ok &= check(inlay_model_revision(model) == rev_before + 2u, "i2 #51 model revision incremented");
                step();
                const double scroll_after = etch_virtual_list_scroll_offset(vlist_eid);
                EtchA11yNode row_a11y2 = {};
                EtchA11yNode tree_a11y = {};
                ok &= check(inlay_surface_stats(s).js_ticks == ticks0 &&
                                std::fabs(scroll_after - scroll_before) < 1.0 && scroll_after > 1000000.0 &&
                                etch_find_a11y_node(row500k_eid, &row_a11y2, ctx, nullptr) &&
                                (row_a11y2.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u &&
                                str_eq(row_a11y2.label, "Row 500000 v2"),
                            "i2 #51 notify_change & set_count update row live, preserve scroll & selection, 0 JS ticks");
                ok &= check(etch_find_a11y_node(tree_eid, &tree_a11y, ctx, nullptr) &&
                                tree_a11y.role == ETCH_A11Y_TREE,
                            "i2 #51 Tree model mode emits ETCH_A11Y_TREE");

                inlay_surface_bind_model(s, ETCH_STR_LIT("big_rows"), nullptr);
                inlay_surface_destroy(s);
            }
            inlay_model_destroy(model);
        }
    }

    // ------------------------------------------------------------------------
    // 4. #52 Responsive & Container-Query Breakpoints (sm:, md:, @sm:, @md:)
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #52 surface create");
        static const char resp_script[] = R"JS(
function render() {
  return (
    <Col id="r_root" cls="w-full">
      <Box id="vp_box" cls="w-20 h-10 bg-[#112233] sm:w-40 md:w-80 md:bg-[#2266aa]" />
      <Box id="ct_narrow" cls="w-[400px]">
        <Box id="ct_s" cls="w-20 h-10 @sm:w-40 @md:w-80" />
      </Box>
      <Box id="ct_wide" cls="w-[640px]">
        <Box id="ct_l" cls="w-20 h-10 @sm:w-40 @md:w-80" />
      </Box>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {resp_script, uint32_t(sizeof(resp_script) - 1u), true}),
                    "i2 #52 responsive script loads");
        InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
        view.id = etch_id("i2-resp-view");
        view.width_px = 900.f;
        view.height_px = 240.f;

        auto step_w = [&](float w) {
            view.width_px = w;
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_end_frame(ctx);
        };

        // First frame at 900px: md: active on viewport, @sm: active on 400px container, @md: active on 640px container
        step_w(900.f);
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        const EtchRect vp_900 = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "vp_box"));
        const EtchRect ct_s_b = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "ct_s"));
        const EtchRect ct_l_b = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "ct_l"));
        ok &= check(std::fabs(vp_900.w - 320.f) <= 1.f &&
                        has_rect_prim(ctx, vp_900, etch_color_pack_rgba8(etch_rgba8(0x22, 0x66, 0xaa, 255)), 0u, false),
                    "i2 #52 md: applies on first frame at 900px");
        ok &= check(std::fabs(ct_s_b.w - 160.f) <= 1.f && std::fabs(ct_l_b.w - 320.f) <= 1.f,
                    "i2 #52 @sm:/@md: evaluate against enclosing container width independently of viewport");

        const uint64_t ticks_steady = inlay_surface_stats(s).js_ticks;
        for (int i = 0; i < 4; ++i) step_w(900.f);
        ok &= check(inlay_surface_stats(s).js_ticks == ticks_steady,
                    "i2 #52 steady viewport runs 0 extra JS ticks");

        // Resize to 520px (sm: active, md: inactive)
        step_w(520.f);
        nodes = inlay_surface_nodes(s, &ncnt);
        const EtchRect vp_520 = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "vp_box"));
        ok &= check(std::fabs(vp_520.w - 160.f) <= 1.f &&
                        has_rect_prim(ctx, vp_520, etch_color_pack_rgba8(etch_rgba8(0x11, 0x22, 0x33, 255)), 0u, false),
                    "i2 #52 resize to 520px switches cleanly to sm:w-40 and base bg");

        // Resize to 340px (base only)
        step_w(340.f);
        nodes = inlay_surface_nodes(s, &ncnt);
        const EtchRect vp_340 = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "vp_box"));
        ok &= check(std::fabs(vp_340.w - 80.f) <= 1.f, "i2 #52 resize to 340px switches cleanly to base w-20");

        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 5. #53 Native Custom Slot First-Frame Measurement & A11y
    // ------------------------------------------------------------------------
    {
        struct SlotState {
            uint32_t measure_calls;
            uint32_t render_calls;
            float last_w;
            float last_h;
            char last_props[64];
        };
        SlotState sl = {0u, 0u, 0.f, 0.f, {}};
        auto slot_measure = [](InlaySurface *, uint32_t, float, float, EtchStr,
                               EtchVec2 *out_size, void *user) -> bool {
            auto *st = static_cast<SlotState *>(user);
            ++st->measure_calls;
            *out_size = {215.f, 77.f};
            return true;
        };
        auto slot_render = [](InlaySurface *, uint32_t, float w, float h, EtchStr props, void *user) {
            auto *st = static_cast<SlotState *>(user);
            ++st->render_calls;
            st->last_w = w;
            st->last_h = h;
            const uint32_t n = props.length < 63u ? props.length : 63u;
            if (n > 0u) std::memcpy(st->last_props, props.chars, n);
            st->last_props[n] = '\0';
        };

        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #53 surface create");
        ok &= check(inlay_surface_bind_slot_ex(s, ETCH_STR_LIT("telemetry"), slot_render, slot_measure,
                                               ETCH_A11Y_FIGURE, ETCH_STR_LIT("Telemetry Chart"), &sl),
                    "i2 #53 bind_slot_ex");
        ok &= check(inlay_surface_set_script(
                        s, ETCH_STR_LIT("function render(){return <Col id='sr'><Slot id='cs' name='telemetry' props={{k:7}} /></Col>;}")),
                    "i2 #53 slot script loads");
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
        view.id = etch_id("i2-slot-view");
        view.width_px = 400.f;
        view.height_px = 200.f;
        const uint32_t slot_eid = find_surface_eid(nodes, ncnt, view.id, "cs");

        // Single frame must apply intrinsic measured dimensions and emit A11y role/label immediately!
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
        const EtchRect sb = etch_element_bounds(slot_eid);
        EtchA11yNode sa = {};
        ok &= check(sl.measure_calls == 1u && sl.render_calls == 1u &&
                        std::fabs(sl.last_w - 215.f) <= 0.5f && std::fabs(sl.last_h - 77.f) <= 0.5f &&
                        std::fabs(sb.w - 215.f) <= 0.5f && std::fabs(sb.h - 77.f) <= 0.5f &&
                        std::strstr(sl.last_props, "\"k\":7") != nullptr,
                    "i2 #53 slot measure_callback sets exact intrinsic box bounds on frame 1");
        ok &= check(etch_find_a11y_node(slot_eid, &sa, ctx, nullptr) &&
                        sa.role == ETCH_A11Y_FIGURE && str_eq(sa.label, "Telemetry Chart"),
                    "i2 #53 slot emits A11y role & label");
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 6. #54 Grouped Form Validation, Error Association, resetKey & Submit
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #54 surface create");
        static const char form_script[] = R"JS(
function render(st) {
  return (
    <Form id="fm" width={280} resetKey={String(st.rk || 0)}
          onSubmit={(vals, state) => { state.submitted = vals; }}
          onInvalid={(fields, state) => { state.invalid = fields; }}>
      <Input id="fm_email" name="email" value={st.email || ''} required minLength={5} width={240}
             onChange={(v, state) => { state.email = v; }} />
      <Input id="fm_tag" name="tag" value={st.tag || ''} maxLength={4} width={240}
             onChange={(v, state) => { state.tag = v; }} />
      <Button id="fm_btn" type="submit" width={100} height={30}>Submit</Button>
    </Form>
  );
}
function onEvent(n, v, st) {
  if (n === 'fill') { st.email = v.email; st.tag = v.tag; }
  if (n === 'reset') { st.rk = (st.rk || 0) + 1; }
}
)JS";
        ok &= check(inlay_surface_set_script(s, {form_script, uint32_t(sizeof(form_script) - 1u), true}),
                    "i2 #54 form script loads");
        InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
        view.id = etch_id("i2-form-view");
        view.width_px = 320.f;
        view.height_px = 260.f;
        auto step = [&] {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_end_frame(ctx);
        };
        step();
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        const uint32_t email_eid = find_surface_eid(nodes, ncnt, view.id, "fm_email");
        const uint32_t btn_eid = find_surface_eid(nodes, ncnt, view.id, "fm_btn");

        // Submit while required email is empty -> blocked, onInvalid fires, A11y INVALID set!
        ok &= check(etch_perform_a11y_action(btn_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                    "i2 #54 press submit (invalid)");
        step();
        step();
        auto sj = inlay_surface_state_json(s);
        EtchA11yNode ea = {};
        ok &= check(sj.chars && std::strstr(sj.chars, "submitted") == nullptr &&
                        std::strstr(sj.chars, "\"invalid\":[\"email\"]") != nullptr &&
                        etch_find_a11y_node(email_eid, &ea, ctx, nullptr) &&
                        (ea.state_flags & ETCH_A11Y_STATE_INVALID) != 0u,
                    "i2 #54 invalid form blocks onSubmit, fires onInvalid, marks ETCH_A11Y_STATE_INVALID");

        // Violate both minLength and maxLength
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("fill"), ETCH_STR_LIT("{\"email\":\"abc\",\"tag\":\"12345\"}")),
                    "i2 #54 fill invalid lengths");
        step();
        ok &= check(etch_perform_a11y_action(btn_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                    "i2 #54 press submit (min/max fail)");
        step();
        step();
        sj = inlay_surface_state_json(s);
        ok &= check(sj.chars && std::strstr(sj.chars, "submitted") == nullptr &&
                        std::strstr(sj.chars, "\"email\"") != nullptr &&
                        std::strstr(sj.chars, "\"tag\"") != nullptr,
                    "i2 #54 minLength & maxLength failures reported together");

        // resetKey clears validation error state
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("reset"), ETCH_STR_LIT("null")), "i2 #54 resetKey");
        step();
        EtchA11yNode ea_reset = {};
        ok &= check(etch_find_a11y_node(email_eid, &ea_reset, ctx, nullptr) &&
                        (ea_reset.state_flags & ETCH_A11Y_STATE_INVALID) == 0u,
                    "i2 #54 resetKey clears form validation error state");

        // Fill valid values -> submit succeeds with JSON object {"email":"...","tag":"..."}
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("fill"), ETCH_STR_LIT("{\"email\":\"a@b.co\",\"tag\":\"ok\"}")),
                    "i2 #54 fill valid values");
        step();
        ok &= check(etch_perform_a11y_action(btn_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                    "i2 #54 press submit (valid)");
        step();
        step();
        sj = inlay_surface_state_json(s);
        ok &= check(sj.chars &&
                        std::strstr(sj.chars, "\"submitted\":{\"email\":\"a@b.co\",\"tag\":\"ok\"}") != nullptr,
                    "i2 #54 valid form submits JSON object with field values");
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 7. #59 Scoped Event Routing & stopPropagation (Nested Button-in-Card)
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (!s) return check(false, "i2 #59 surface create");
        static const char prop_script[] = R"JS(
function render() {
  return (
    <Col id="p_root" width={320} padding={8}>
      <Card id="p_card" width={280} height={130} padding={12} gap={8}
            onClick={(st) => { st.card = (st.card || 0) + 1; }}>
        <Button id="p_btn" width={110} height={32}
                onClick={(st) => { st.btn = (st.btn || 0) + 1; }}>Inner</Button>
        <Box id="p_stop" stopPropagation width={110} height={32} bg="#334455"
             onClick={(st) => { st.stop = (st.stop || 0) + 1; }} />
      </Card>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {prop_script, uint32_t(sizeof(prop_script) - 1u), true}),
                    "i2 #59 stopPropagation script loads");
        InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
        view.id = etch_id("i2-prop-view");
        view.width_px = 340.f;
        view.height_px = 180.f;
        auto step = [&] {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_end_frame(ctx);
        };
        auto click_pt = [&](float x, float y) {
            frame.pointer_pos = {x, y};
            frame.pointer_down = true;
            step();
            frame.pointer_down = false;
            step();
            frame.pointer_pos = default_ptr;
            step();
        };
        step();
        step();
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        const EtchRect card_b = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "p_card"));
        const EtchRect btn_b = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "p_btn"));
        const EtchRect stop_b = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "p_stop"));

        click_pt(btn_b.x + btn_b.w * 0.5f, btn_b.y + btn_b.h * 0.5f);
        auto sj = inlay_surface_state_json(s);
        ok &= check(sj.chars && std::strstr(sj.chars, "\"btn\":1") != nullptr &&
                        std::strstr(sj.chars, "\"card\"") == nullptr,
                    "i2 #59 clicking nested Button does not trigger parent Card onClick");

        click_pt(stop_b.x + stop_b.w * 0.5f, stop_b.y + stop_b.h * 0.5f);
        sj = inlay_surface_state_json(s);
        ok &= check(sj.chars && std::strstr(sj.chars, "\"stop\":1") != nullptr &&
                        std::strstr(sj.chars, "\"card\"") == nullptr,
                    "i2 #59 stopPropagation Box isolates click from parent Card");

        click_pt(card_b.x + card_b.w - 10.f, card_b.y + 10.f);
        sj = inlay_surface_state_json(s);
        ok &= check(sj.chars && std::strstr(sj.chars, "\"card\":1") != nullptr,
                    "i2 #59 clicking parent Card outside isolated children still fires Card onClick");
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 8. #27/#28 CodeEditor ghostText & searchQuery Bridge
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        auto *buf = etch_create_text_buffer(ETCH_STR_LIT("int main() {\n  return 0;\n}\n"), 128u);
        if (!s || !buf) {
            if (buf) etch_destroy_text_buffer(buf);
            if (s) inlay_surface_destroy(s);
            return check(false, "i2 #27/#28 create surface/buffer");
        }
        ok &= check(inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("ed_buf"), buf),
                    "i2 #27/#28 bind text buffer");
        static const char ed_script[] = R"JS(
function render() {
  return <CodeEditor id="ced" buffer="ed_buf" ghostText=" // completed" searchQuery="main" width={360} height={180} />;
}
)JS";
        ok &= check(inlay_surface_set_script(s, {ed_script, uint32_t(sizeof(ed_script) - 1u), true}),
                    "i2 #27/#28 CodeEditor script loads");
        InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
        view.id = etch_id("i2-editor-view");
        view.width_px = 400.f;
        view.height_px = 220.f;
        const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
        for (int i = 0; i < 2; ++i) {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_end_frame(ctx);
        }
        uint32_t ncnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &ncnt);
        const EtchRect eb = etch_element_bounds(find_surface_eid(nodes, ncnt, view.id, "ced"));
        ok &= check(!inlay_surface_stats(s).has_error &&
                        inlay_surface_stats(s).js_ticks == ticks0 &&
                        eb.w >= 359.f && eb.h >= 179.f,
                    "i2 #27/#28 CodeEditor ghostText & searchQuery bridge renders cleanly with 0 idle JS ticks");
        inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("ed_buf"), nullptr);
        inlay_surface_set_script(s, ETCH_STR_LIT("function render(){return <Text>done</Text>;}"));
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
        etch_destroy_text_buffer(buf);
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 9. #45 TypeScript .d.ts Export
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        auto *doc = inlay_doc_create(ctx, nullptr);
        auto *buf = etch_create_text_buffer(ETCH_STR_LIT("x"), 32u);
        auto dummy_read = [](uint32_t, InlayModelRow *, void *) -> bool { return false; };
        auto *model = inlay_model_create(dummy_read, nullptr);
        auto dummy_act = [](InlaySurface *, EtchStr, void *) {};
        auto dummy_slot = [](InlaySurface *, uint32_t, float, float, EtchStr, void *) {};
        if (s && doc && buf && model) {
            ok &= check(inlay_surface_bind_action(s, ETCH_STR_LIT("save_doc"), dummy_act, nullptr) &&
                            inlay_surface_allow_async_action(s, ETCH_STR_LIT("load_remote")) &&
                            inlay_surface_bind_slot(s, ETCH_STR_LIT("viewport_slot"), dummy_slot, nullptr) &&
                            inlay_surface_bind_document(s, ETCH_STR_LIT("readme_md"), doc) &&
                            inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("code_buf"), buf) &&
                            inlay_surface_bind_model(s, ETCH_STR_LIT("list_model"), model),
                        "i2 #45 bind all surface resources");
            const uint32_t req = inlay_surface_export_dts(s, nullptr, 0u);
            ok &= check(req > 256u, "i2 #45 export_dts size query");
            char tiny[16] = {};
            const uint32_t tiny_ret = inlay_surface_export_dts(s, tiny, uint32_t(sizeof(tiny)));
            ok &= check(tiny_ret == req && tiny[15] == '\0', "i2 #45 export_dts truncates safely with NUL");
            auto *dts = static_cast<char *>(std::malloc(size_t(req) + 1u));
            if (dts) {
                const uint32_t got = inlay_surface_export_dts(s, dts, req + 1u);
                ok &= check(got == req && dts[req] == '\0' &&
                                std::strstr(dts, "export type ActionName = 'save_doc';") != nullptr &&
                                std::strstr(dts, "export type AsyncActionName = 'load_remote';") != nullptr &&
                                std::strstr(dts, "export type SlotName = 'viewport_slot';") != nullptr &&
                                std::strstr(dts, "export type DocumentName = 'readme_md';") != nullptr &&
                                std::strstr(dts, "export type BufferName = 'code_buf';") != nullptr &&
                                std::strstr(dts, "export type ModelName = 'list_model';") != nullptr &&
                                std::strstr(dts, "declare function action(") != nullptr &&
                                std::strstr(dts, "declare function request<") != nullptr &&
                                std::strstr(dts, "declare namespace ui {") != nullptr &&
                                std::strstr(dts, "declare namespace JSX {") != nullptr &&
                                std::strstr(dts, "interface IntrinsicElements") != nullptr,
                            "i2 #45 export_dts contains all bound unions, functions, ui namespace & JSX types");
                std::free(dts);
            } else {
                ok &= check(false, "i2 #45 alloc dts buffer");
            }
            inlay_surface_bind_document(s, ETCH_STR_LIT("readme_md"), nullptr);
            inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("code_buf"), nullptr);
            inlay_surface_bind_model(s, ETCH_STR_LIT("list_model"), nullptr);
        } else {
            ok &= check(false, "i2 #45 create fixtures");
        }
        if (model) inlay_model_destroy(model);
        if (buf) etch_destroy_text_buffer(buf);
        if (doc) inlay_doc_destroy(doc);
        if (s) inlay_surface_destroy(s);
    }

    return ok;
}

bool test_wave2_track_i2(EtchContext *ctx, const InlaySurfaceDesc &desc, const char *hmr_path) {
    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 1024;
    frame.viewport_h = 720;

    auto find_text_prefix = [](const InlaySurface *s, const char *prefix) -> EtchStr {
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const size_t plen = std::strlen(prefix);
        for (uint32_t i = 0u; i < cnt; ++i) {
            if (nodes[i].kind == INLAY_UI_TEXT && nodes[i].text.chars && nodes[i].text.length >= plen &&
                std::memcmp(nodes[i].text.chars, prefix, plen) == 0) {
                return nodes[i].text;
            }
        }
        return {};
    };

    // ------------------------------------------------------------------------
    // R03: True Transactional HMR Staging (runtime throw inside render())
    // ------------------------------------------------------------------------
    if (hmr_path && hmr_path[0]) {
        char r03_path[2048] = {};
        std::snprintf(r03_path, sizeof(r03_path), "%s.r03.js", hmr_path);
        static const char good_v1[] = R"JS(
setTimeout(() => { state.timerFired = true; }, 35);
function render(st) {
  return (
    <Col id="r03_root" width={300} gap={6}>
      <Button id="r03_btn" width={120} height={32}
              onClick={(s) => { s.clicks = (s.clicks || 0) + 1; }}>Click</Button>
      <Text id="r03_txt">{'Clicks:' + (st.clicks || 0)}</Text>
    </Col>
  );
}
)JS";
        static const char bad_render_throw[] =
            "function render(st) { throw new Error('candidate render boom'); }";
        static const char good_v2[] =
            "function render(st) { return <Text id=\"r03_ok\">{'Recovered:' + (st.clicks || 0)}</Text>; }";

        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr && write_file(r03_path, good_v1) && inlay_surface_enable_hmr(s, r03_path),
                    "R03 initial valid HMR script mounts");
        if (s) {
            InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
            view.id = etch_id("w2-r03-view");
            view.width_px = 320.f;
            view.height_px = 180.f;
            auto step = [&] {
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_end_frame(ctx);
            };
            step();

            uint32_t cnt_before = 0u;
            const auto *nodes_before = inlay_surface_nodes(s, &cnt_before);
            const uint32_t btn_eid = find_surface_eid(nodes_before, cnt_before, view.id, "r03_btn");
            ok &= check(cnt_before >= 3u && inlay_surface_next_timer_ms(s) >= 0,
                        "R03 live tree and timer active before candidate HMR");

            ok &= check(write_file(r03_path, bad_render_throw) && !inlay_surface_poll_hmr(s),
                        "R03 candidate throwing inside render() fails poll_hmr cleanly");
            uint32_t cnt_after = 0u;
            (void)inlay_surface_nodes(s, &cnt_after);
            const EtchStr err = inlay_surface_error(s);
            ok &= check(cnt_after == cnt_before && cnt_after > 0u &&
                            inlay_surface_stats(s).has_error &&
                            err.chars && std::strstr(err.chars, "candidate render boom") != nullptr &&
                            inlay_surface_next_timer_ms(s) >= 0,
                        "R03 failed render() keeps live node_count, timer, and reports candidate error");

            ok &= check(etch_perform_a11y_action(btn_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "R03 click old live button after failed HMR");
            step();
            step();
            const EtchStr clicks_txt = find_text_prefix(s, "Clicks:");
            const EtchStr st_json = inlay_surface_state_json(s);
            ok &= check(str_eq(clicks_txt, "Clicks:1") &&
                            st_json.chars && std::strstr(st_json.chars, "\"clicks\":1") != nullptr,
                        "R03 old live button stays interactive and updates state");

            SDL_Delay(55u);
            step();
            const EtchStr st_timer = inlay_surface_state_json(s);
            ok &= check(st_timer.chars && std::strstr(st_timer.chars, "\"timerFired\":true") != nullptr,
                        "R03 old live timer survives failed HMR and fires");

            ok &= check(write_file(r03_path, good_v2) && inlay_surface_poll_hmr(s) &&
                            !inlay_surface_stats(s).has_error &&
                            str_eq(find_text_prefix(s, "Recovered:"), "Recovered:1"),
                        "R03 subsequent valid HMR commits cleanly and preserves state");
            inlay_surface_destroy(s);
        }
        std::remove(r03_path);
    }

    // ------------------------------------------------------------------------
    // I01: Range-Aware InlayModel Notifications, Anchor Preservation & Wake-Up
    // ------------------------------------------------------------------------
    {
        struct DynRow {
            uint64_t id;
            char label[32];
        };
        struct DynModelData {
            DynRow rows[256];
            uint32_t count;
        };
        auto *data = static_cast<DynModelData *>(std::calloc(1u, sizeof(DynModelData)));
        ok &= check(data != nullptr, "I01 alloc backing model");
        if (data) {
            data->count = 120u;
            for (uint32_t i = 0u; i < data->count; ++i) {
                data->rows[i].id = 0x100000001ull + uint64_t(i);
                std::snprintf(data->rows[i].label, sizeof(data->rows[i].label), "Row %u", i);
            }
            auto read_dyn = [](uint32_t index, InlayModelRow *out_row, void *user) -> bool {
                const auto *d = static_cast<const DynModelData *>(user);
                if (index >= d->count) return false;
                out_row->row_id = d->rows[index].id;
                out_row->label = {d->rows[index].label, static_cast<uint32_t>(std::strlen(d->rows[index].label)), true};
                return true;
            };
            InlayModel *model = inlay_model_create(read_dyn, data);
            ok &= check(model != nullptr, "I01 create model");
            if (model) {
                InlayModelChange ch = {};
                ok &= check(!inlay_model_last_change(model, &ch), "I01 last_change false before mutations");
                inlay_model_bind_context(model, ctx);
                inlay_model_set_count(model, data->count);
                ok &= check(inlay_model_last_change(model, &ch) &&
                                ch.kind == INLAY_MODEL_CHANGE_RESET && ch.count == 120u,
                            "I01 set_count records RESET change");

                auto *s = inlay_surface_create(ctx, &desc);
                if (s) {
                    ok &= check(inlay_surface_bind_model(s, ETCH_STR_LIT("dyn"), model) &&
                                    inlay_surface_set_script(
                                        s, ETCH_STR_LIT("function render(){return <VirtualList id='i01_vl' model='dyn' width={360} height={150} itemHeight={30} />;}")),
                                "I01 bind and mount VirtualList");
                    uint32_t ncnt = 0u;
                    const auto *nodes = inlay_surface_nodes(s, &ncnt);
                    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
                    view.id = etch_id("w2-i01-view");
                    view.width_px = 380.f;
                    view.height_px = 180.f;
                    const uint32_t vl_eid = find_surface_eid(nodes, ncnt, view.id, "i01_vl");
                    auto step = [&] {
                        etch_begin_frame(ctx, &frame);
                        inlay_surface_view(s, &view);
                        etch_end_frame(ctx);
                    };
                    for (int i = 0; i < 6; ++i) step();

                    inlay_model_notify_change(model, 10u, 2u);
                    ok &= check(etch_needs_redraw(ctx) &&
                                    inlay_model_last_change(model, &ch) &&
                                    ch.kind == INLAY_MODEL_CHANGE_UPDATE &&
                                    ch.first_row == 10u && ch.count == 2u,
                                "I01 notify_change records range and wakes bound context");

                    etch_virtual_list_scroll_to_row(vl_eid, 40u, 30.f, ETCH_ALIGN_Y_TOP);
                    step();
                    step();
                    const double scroll_before = etch_virtual_list_scroll_offset(vl_eid);
                    // Resolve the public semantic ID, not a lossy fold of the host key.
                    uint32_t row40_eid = 0;
                    for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
                        EtchA11yNode item{};
                        if (etch_get_a11y_node(i, &item, ctx, nullptr) && item.role == ETCH_A11Y_LIST_ITEM &&
                            str_eq(item.label, "Row 40")) { row40_eid = item.id; break; }
                    }
                    EtchA11yNode rn0 = {};
                    ok &= check(scroll_before >= 1199.0 &&
                                    etch_find_a11y_node(row40_eid, &rn0, ctx, nullptr) &&
                                    str_eq(rn0.label, "Row 40"),
                                "I01 row_id-keyed Etch ID matches Row 40 before prepend");

                    // Prepend 5 rows above viewport -> scroll shifts by +150px and Row 40 stays anchored!
                    std::memmove(&data->rows[5], &data->rows[0], size_t(data->count) * sizeof(DynRow));
                    for (uint32_t i = 0u; i < 5u; ++i) {
                        data->rows[i].id = 0x200000001ull + uint64_t(i);
                        std::snprintf(data->rows[i].label, sizeof(data->rows[i].label), "New %u", i);
                    }
                    data->count += 5u;
                    inlay_model_notify_insert(model, 0u, 5u);
                    ok &= check(inlay_model_count(model) == 125u &&
                                    etch_needs_redraw(ctx) &&
                                    inlay_model_last_change(model, &ch) &&
                                    ch.kind == INLAY_MODEL_CHANGE_INSERT &&
                                    ch.first_row == 0u && ch.count == 5u,
                                "I01 notify_insert updates count, last_change & redraw");
                    step();
                    const double scroll_after_ins = etch_virtual_list_scroll_offset(vl_eid);
                    EtchA11yNode rn1 = {};
                    ok &= check(std::fabs(scroll_after_ins - (scroll_before + 150.0)) < 1.0 &&
                                    etch_find_a11y_node(row40_eid, &rn1, ctx, nullptr) &&
                                    str_eq(rn1.label, "Row 40"),
                                "I01 insert above viewport preserves scroll anchor & stable row_id");

                    // Remove 3 rows above viewport -> scroll shifts by -90px!
                    std::memmove(&data->rows[0], &data->rows[3], size_t(data->count - 3u) * sizeof(DynRow));
                    data->count -= 3u;
                    inlay_model_notify_remove(model, 0u, 3u);
                    ok &= check(inlay_model_count(model) == 122u &&
                                    inlay_model_last_change(model, &ch) &&
                                    ch.kind == INLAY_MODEL_CHANGE_REMOVE &&
                                    ch.first_row == 0u && ch.count == 3u,
                                "I01 notify_remove updates count & last_change");
                    step();
                    const double scroll_after_rem = etch_virtual_list_scroll_offset(vl_eid);
                    ok &= check(std::fabs(scroll_after_rem - (scroll_before + 60.0)) < 1.0,
                                "I01 remove above viewport preserves scroll anchor");

                    inlay_model_notify_move(model, 10u, 20u, 2u);
                    ok &= check(inlay_model_last_change(model, &ch) &&
                                    ch.kind == INLAY_MODEL_CHANGE_MOVE &&
                                    ch.first_row == 10u && ch.dst_row == 20u && ch.count == 2u,
                                "I01 notify_move records src, dst & count");

                    inlay_surface_bind_model(s, ETCH_STR_LIT("dyn"), nullptr);
                    inlay_surface_destroy(s);
                }
                inlay_model_destroy(model);
            }

            // Underflow clamp check on notify_remove
            InlayModel *small_m = inlay_model_create(read_dyn, data);
            if (small_m) {
                inlay_model_set_count(small_m, 3u);
                inlay_model_notify_remove(small_m, 0u, 10u);
                InlayModelChange sc = {};
                ok &= check(inlay_model_count(small_m) == 0u &&
                                inlay_model_last_change(small_m, &sc) &&
                                sc.kind == INLAY_MODEL_CHANGE_REMOVE && sc.count == 3u,
                            "I01 notify_remove clamps underflow safely");
                inlay_model_destroy(small_m);
            }
            std::free(data);
        }
    }

    // ------------------------------------------------------------------------
    // I02: Raised memo() Native Subtree Cache Budget (50 static + >256-node + 1 hot)
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "I02 surface create");
        if (s) {
            static const char memo_script[] = R"JS(
let staticRuns = 0, bigRuns = 0, hot = 0;
const StaticPanel = memo(function StaticPanel(p) {
  ++staticRuns;
  return <Box cls="p-1"><Text>{'Static ' + p.i}</Text></Box>;
});
const BigPanel = memo(function BigPanel() {
  ++bigRuns;
  const rows = [];
  for (let i = 0; i < 300; ++i) rows.push(<Text key={i}>{'L' + i}</Text>);
  return <Col>{rows}</Col>;
});
function HotStats() {
  return <Text>{'Hot:' + hot + ':' + staticRuns + ':' + bigRuns}</Text>;
}
function render() {
  const panels = [];
  for (let i = 0; i < 50; ++i) panels.push(<StaticPanel key={i} i={i} />);
  return (
    <Col>
      {panels}
      <BigPanel />
      <HotStats />
    </Col>
  );
}
function onEvent(name) {
  if (name === 'bump') ++hot;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {memo_script, uint32_t(sizeof(memo_script) - 1u), true}),
                        "I02 50-static + 300-node memo script mounts");
            ok &= check(str_eq(find_text_prefix(s, "Hot:"), "Hot:0:50:1"),
                        "I02 initial render executes 50 static panels + 1 big panel");
            const uint64_t reused0 = inlay_surface_memo_reused_nodes(s);
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bump"), ETCH_STR_LIT("null")),
                        "I02 hot update dispatches");
            const uint64_t reused_delta = inlay_surface_memo_reused_nodes(s) - reused0;
            ok &= check(str_eq(find_text_prefix(s, "Hot:"), "Hot:1:50:1") && reused_delta >= 400u,
                        "I02 0 JS re-renders on 50 static + 300-node panels and native reuse >= 400 nodes");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // I03: Real Layout-Width Driven @container Breakpoints (grow inside Flex split)
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "I03 surface create");
        if (s) {
            static const char ct_script[] = R"JS(
let sidebarWidth = 160;
const Pane = memo(function Pane() {
  state.paneRenders = (state.paneRenders || 0) + 1;
  return (
    <Row cls="grow">
      <Box id="c_pane" cls="@container grow">
        <Box id="c_target" cls="w-20 h-10 bg-[#112233] @sm:w-40 @md:w-80 @md:bg-[#2266aa]" />
      </Box>
    </Row>
  );
});
function render() {
  return <Row id="c_row" cls="w-full"><Box width={sidebarWidth} cls="h-20" /><Pane /></Row>;
}
function onEvent(name, width) {
  if (name === 'resizeSidebar') sidebarWidth = width;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {ct_script, uint32_t(sizeof(ct_script) - 1u), true}),
                        "I03 @container grow script mounts");
            InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
            view.id = etch_id("w2-i03-view");
            view.height_px = 160.f;
            auto step_w = [&](float w) {
                view.width_px = w;
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_end_frame(ctx);
            };
            const auto target_has_style = [&](float width, uint32_t color) {
                uint32_t count = 0u;
                const auto* nodes = inlay_surface_nodes(s, &count);
                const EtchRect bounds = etch_element_bounds(find_surface_eid(nodes, count, view.id, "c_target"));
                return std::fabs(bounds.w - width) <= 1.f && has_rect_prim(ctx, bounds, color, 0u, false);
            };
            const uint32_t narrow_color = etch_color_pack_rgba8(etch_rgba8(0x11, 0x22, 0x33, 255));
            const uint32_t wide_color = etch_color_pack_rgba8(etch_rgba8(0x22, 0x66, 0xaa, 255));

            for (int i = 0; i < 3; ++i) step_w(820.f);
            ok &= check(target_has_style(320.f, wide_color),
                        "I03 memoized @container at 660px resolves @md:w-80 and its background");
            const uint64_t ticks_initial = inlay_surface_stats(s).js_ticks;
            for (int i = 0; i < 4; ++i) step_w(820.f);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_initial,
                        "I03 steady @container settles with 0 idle JS ticks");

            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("resizeSidebar"), ETCH_STR_LIT("360")),
                        "I03 widen sidebar without resizing viewport");
            for (int i = 0; i < 3; ++i) step_w(820.f);
            ok &= check(target_has_style(160.f, narrow_color),
                        "I03 memoized @container at 460px switches to @sm:w-40 at the same viewport width");
            const uint64_t ticks_sidebar = inlay_surface_stats(s).js_ticks;
            for (int i = 0; i < 4; ++i) step_w(820.f);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_sidebar,
                        "I03 sidebar resize settles with 0 idle JS ticks");

            for (int i = 0; i < 3; ++i) step_w(1020.f);
            ok &= check(target_has_style(320.f, wide_color),
                        "I03 memoized @container switches back to @md:w-80 and its background after viewport resize");
            const uint64_t ticks_wide = inlay_surface_stats(s).js_ticks;
            for (int i = 0; i < 4; ++i) step_w(1020.f);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_wide,
                        "I03 viewport resize settles with 0 idle JS ticks");
            ok &= check(str_eq(inlay_surface_state_json(s), "{\"paneRenders\":1}"),
                        "I03 memoized component renders once across all width changes");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // I06: Form Error Auto-Focus & Assertive A11y Announcement
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "I06 surface create");
        if (s) {
            static const char i06_script[] = R"JS(
function render() {
  return (
    <Form id="i06_fm" width={280}>
      <Input id="i06_email" name="email" value="" required width={240} />
      <Input id="i06_note" name="note" value="ok" width={240} />
      <Button id="i06_sub" type="submit" width={100} height={30}>Submit</Button>
    </Form>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {i06_script, uint32_t(sizeof(i06_script) - 1u), true}),
                        "I06 form script mounts");
            InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
            view.id = etch_id("w2-i06-view");
            view.width_px = 320.f;
            view.height_px = 200.f;
            uint32_t focused_id = 0u;
            auto step = [&] {
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                focused_id = etch_focused_id();
                etch_end_frame(ctx);
            };
            step();
            uint32_t ncnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &ncnt);
            const uint32_t email_eid = find_surface_eid(nodes, ncnt, view.id, "i06_email");
            const uint32_t sub_eid = find_surface_eid(nodes, ncnt, view.id, "i06_sub");

            EtchA11yLiveMode prio_before = ETCH_A11Y_LIVE_OFF;
            uint64_t seq_before = 0u;
            (void)etch_last_a11y_announcement(&prio_before, &seq_before, ctx, nullptr);

            ok &= check(etch_perform_a11y_action(sub_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "I06 press invalid form submit");
            step();
            step();
            EtchA11yLiveMode prio_after = ETCH_A11Y_LIVE_OFF;
            uint64_t seq_after = 0u;
            const EtchStr ann = etch_last_a11y_announcement(&prio_after, &seq_after, ctx, nullptr);
            ok &= check(focused_id == email_eid, "I06 form validation failure auto-focuses first invalid input");
            ok &= check(seq_after > seq_before && prio_after == ETCH_A11Y_LIVE_ASSERTIVE &&
                            ann.chars && ann.length > 0u && std::strstr(ann.chars, "email") != nullptr,
                        "I06 form validation failure fires assertive A11y announcement");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // I07: Boundary-Local Event Error Isolation
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "I07 surface create");
        if (s) {
            static const char i07_script[] = R"JS(
function render(st) {
  return (
    <Row id="i07_root" width={360} gap={12}>
      <ErrorBoundary key="bad_panel"
        render={() => (
          <Button id="i07_bad" width={120} height={32}
                  onClick={() => { throw new Error('click exploded'); }}>Crash</Button>
        )}
        fallback={(e) => <Text id="i07_fb">{'Caught:' + e.message}</Text>}
      />
      <Col id="i07_sib" gap={4}>
        <Button id="i07_ok" width={120} height={32}
                onClick={(state) => { state.ok = (state.ok || 0) + 1; }}>Healthy</Button>
        <Text id="i07_cnt">{'Sibling:' + (st.ok || 0)}</Text>
      </Col>
    </Row>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {i07_script, uint32_t(sizeof(i07_script) - 1u), true}),
                        "I07 error boundary event isolation script mounts");
            InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
            view.id = etch_id("w2-i07-view");
            view.width_px = 400.f;
            view.height_px = 160.f;
            auto step = [&] {
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_end_frame(ctx);
            };
            step();
            uint32_t ncnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &ncnt);
            const uint32_t bad_eid = find_surface_eid(nodes, ncnt, view.id, "i07_bad");
            const uint32_t ok_eid = find_surface_eid(nodes, ncnt, view.id, "i07_ok");

            ok &= check(etch_perform_a11y_action(bad_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "I07 press crashing button inside ErrorBoundary");
            step();
            step();
            ok &= check(!inlay_surface_stats(s).has_error &&
                            str_eq(find_text_prefix(s, "Caught:"), "Caught:click exploded"),
                        "I07 onClick throw degrades ONLY enclosing ErrorBoundary into fallback");

            ok &= check(etch_perform_a11y_action(ok_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "I07 click healthy sibling button after isolated throw");
            step();
            step();
            const EtchStr sj = inlay_surface_state_json(s);
            ok &= check(!inlay_surface_stats(s).has_error &&
                            str_eq(find_text_prefix(s, "Caught:"), "Caught:click exploded") &&
                            str_eq(find_text_prefix(s, "Sibling:"), "Sibling:1") &&
                            sj.chars && std::strstr(sj.chars, "\"ok\":1") != nullptr,
                        "I07 sibling panel remains interactive and updates state cleanly");
            inlay_surface_destroy(s);
        }
    }

    return ok;
}

bool test_model_row_contracts(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    struct Rows { bool swapped; uint32_t max_read; char text[32]; } rows{};
    auto* model = inlay_model_create([](uint32_t index, InlayModelRow* out, void* user) {
        auto& data = *static_cast<Rows*>(user);
        if (index > data.max_read) data.max_read = index;
        const uint32_t key = data.swapped && index < 2 ? 1 - index : index;
        constexpr uint64_t ids[] = {1ull, 4294967296ull, 9007199254740991ull, 9007199254740992ull, 9007199254740993ull};
        out->row_id = key < 5 ? ids[key] : key + 10ull;
        std::snprintf(data.text, sizeof(data.text), "Item%u", key);
        out->label = etch_str_cstr(data.text);
        return true;
    }, &rows);
    if (!model) return false;
    bool ok = true;
    for (int mode=0; mode<2; ++mode) {
        const bool tree = mode != 0;
        auto* s = inlay_surface_create(ctx, &desc);
        if (!s) { ok = false; break; }
        rows = {};
        inlay_model_set_count(model, 600);
        ok &= inlay_surface_bind_model(s, ETCH_STR_LIT("rows"), model);
        char app[640];
        std::snprintf(app, sizeof(app), R"JS(
            function render(){
                const [value,set] = useState('');
                const [locked,lock] = useState(false);
                return <Col><Text>{'Result:'+value}</Text><Button onClick={()=>lock(!locked)}>Lock</Button>
                    <%s id="items" model="rows" disabled={locked} onSelect={e=>set(v=>v+'|'+typeof e.rowId+':'+e.rowId)}/></Col>;
            })JS", tree ? "Tree" : "VirtualList");
        ok &= check(inlay_surface_set_script(s, etch_str_cstr(app)), "model row test loads");
        auto view = inlay_surface_view_desc_default();
        view.id = etch_id(tree ? "rows.tree" : "rows.list"); view.width_px = 480; view.height_px = 420;
        auto frame = etch_frame_desc_default(); frame.viewport_w = 480; frame.viewport_h = 420;
        auto step = [&](uint32_t key=0) {
            frame.key_pressed_code = key;
            etch_begin_frame(ctx, &frame); inlay_surface_view(s, &view); etch_end_frame(ctx);
        };
        const auto role = tree ? ETCH_A11Y_TREE_ITEM : ETCH_A11Y_LIST_ITEM;
        auto find = [&](EtchA11yRole kind, const char* label) {
            for (uint32_t i=0; i<etch_a11y_node_count(ctx,nullptr); ++i) {
                EtchA11yNode n{};
                if (etch_get_a11y_node(i,&n,ctx,nullptr) && n.role==kind && str_eq(n.label,label)) return n;
            }
            return EtchA11yNode{};
        };
        auto press = [&](uint32_t id) { return etch_perform_a11y_action(id,ETCH_A11Y_ACT_PRESS,0,{},ctx,nullptr); };
        step(); step();
        const auto a = find(role,"Item0"), b = find(role,"Item1");
        ok &= check(a.id && b.id && a.id != b.id, "model row keys do not alias");
        frame.pointer_pos = {b.bounds.x+12, b.bounds.y+10}; frame.pointer_down = true; step();
        frame.pointer_down = false; step(); step();
        ok &= check(find(ETCH_A11Y_STATIC_TEXT,"Result:|number:4294967296").id != 0, "one click emits only the target key");
        rows.swapped = true; inlay_model_notify_move(model,0,1,1); step(); step();
        const auto moved = find(role,"Item1");
        ok &= check(moved.id == b.id && (moved.state_flags & ETCH_A11Y_STATE_FOCUSED) &&
                    (moved.state_flags & ETCH_A11Y_STATE_SELECTED), "focus follows the selected row on move");
        ok &= press(find(role,"Item2").id); step(); step();
        ok &= press(find(role,"Item3").id); step(); step();
        ok &= press(find(role,"Item4").id); step(); step();
        ok &= check(find(ETCH_A11Y_STATIC_TEXT,"Result:|number:4294967296|number:9007199254740991"
                        "|string:9007199254740992|string:9007199254740993").id != 0, "JS receives exact 64-bit IDs");
        ok &= press(find(ETCH_A11Y_BUTTON,"Lock").id); step(); step();
        const auto locked = find(role,"Item1");
        ok &= check((locked.state_flags & ETCH_A11Y_STATE_DISABLED) && !locked.actions_mask && !press(locked.id),
                    "disabled model rows reject Press");
        ok &= press(find(ETCH_A11Y_BUTTON,"Lock").id); step(); step();
        ok &= check(press(find(role,"Item1").id), "re-enabled model row accepts Press"); step(); step();
        ok &= check((find(role,"Item1").state_flags & ETCH_A11Y_STATE_SELECTED) != 0, "model row selected after enabling");
        if (tree) {
            uint32_t count = 0;
            const auto* nodes = inlay_surface_nodes(s,&count);
            const uint32_t eid = find_surface_eid(nodes,count,view.id,"items");
            ok &= check(rows.max_read < 100, "auto-height tree virtualizes large models");
            etch_virtual_list_scroll_to_row(eid,599,29,ETCH_ALIGN_Y_BOTTOM); step(); step();
            const auto tail = find(role,"Item599");
            ok &= check(rows.max_read==599 && tail.id && tail.bounds.y >= 0 &&
                        tail.bounds.y + tail.bounds.h <= frame.viewport_h, "last model tree row fits in the viewport");
            ok &= press(tail.id); step(); step();
            ok &= check((find(role,"Item599").state_flags & ETCH_A11Y_STATE_SELECTED) != 0, "last tree row is selectable");
        }
        inlay_surface_destroy(s);
        etch_request_focus(0);
    }
    inlay_model_destroy(model);
    return ok;
}

bool test_per_surface_model_selection_isolation(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    struct SmallModel {
        uint32_t count;
    };
    SmallModel mdata = {4u};
    auto read_row = [](uint32_t index, InlayModelRow *out_row, void *user) -> bool {
        const auto *d = static_cast<const SmallModel *>(user);
        if (index >= d->count) return false;
        static const char *const kLabels[4] = {"Row 0", "Row 1", "Row 2", "Row 3"};
        out_row->row_id = 100ull + uint64_t(index);
        out_row->label = {kLabels[index], static_cast<uint32_t>(std::strlen(kLabels[index])), true};
        return true;
    };
    InlayModel *model = inlay_model_create(read_row, &mdata);
    ok &= check(model != nullptr, "model selection isolation: create model");
    if (!model) return false;
    inlay_model_set_count(model, mdata.count);

    auto *surf_a = inlay_surface_create(ctx, &desc);
    auto *surf_b = inlay_surface_create(ctx, &desc);
    ok &= check(surf_a != nullptr && surf_b != nullptr, "model selection isolation: create two surfaces");
    if (!surf_a || !surf_b) {
        inlay_surface_destroy(surf_a);
        inlay_surface_destroy(surf_b);
        inlay_model_destroy(model);
        return false;
    }

    ok &= check(inlay_surface_bind_model(surf_a, ETCH_STR_LIT("rows"), model), "model selection isolation: bind A");
    ok &= check(inlay_surface_bind_model(surf_b, ETCH_STR_LIT("rows"), model), "model selection isolation: bind B");

    // Surface A renders 40 independent model-backed VirtualLists (> 32 old global cap!)
    static constexpr char kScriptA[] = R"JS(
function render() {
  const lists = [];
  for (let i = 0; i < 40; ++i) {
    lists.push(ui.virtualList({ id: 'ml_' + i, model: 'rows', itemHeight: 20, width: 120, height: 60 }));
  }
  return ui.box({ id: 'root', axis: 'row', wrap: true, width: 960, height: 640 }, ...lists);
}
)JS";
    static constexpr char kScriptB[] = R"JS(
function render() {
  return ui.box({ id: 'root', axis: 'row', wrap: true, width: 960, height: 640 },
    ui.virtualList({ id: 'ml_0', model: 'rows', itemHeight: 20, width: 120, height: 60 }));
}
)JS";

    ok &= check(inlay_surface_set_script(surf_a, {kScriptA, uint32_t(sizeof(kScriptA) - 1u), true}),
                "model selection isolation: load 40-list script A");
    ok &= check(inlay_surface_set_script(surf_b, {kScriptB, uint32_t(sizeof(kScriptB) - 1u), true}),
                "model selection isolation: load colliding-ID script B");

    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("shared-model-sel-view");
    view.width_px = 960.f;
    view.height_px = 640.f;

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 960u;
    frame.viewport_h = 640u;

    auto step_surf = [&](InlaySurface *surf) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surf, &view);
        etch_end_frame(ctx);
    };

    step_surf(surf_a);
    uint32_t cnt_a = 0u;
    const auto *nodes_a = inlay_surface_nodes(surf_a, &cnt_a);
    uint32_t list_eids[40] = {};
    for (uint32_t i = 0u; i < 40u; ++i) {
        char id_buf[16] = {};
        std::snprintf(id_buf, sizeof(id_buf), "ml_%u", i);
        list_eids[i] = find_surface_eid(nodes_a, cnt_a, view.id, id_buf);
    }
    ok &= check(list_eids[0] != 0u && list_eids[39] != 0u, "model selection isolation: resolved 40 list IDs");

    // Select row 1 (row_id=101) in every single one of the 40 lists on Surface A.
    const uint32_t row1_hash = static_cast<uint32_t>(101ull ^ (101ull >> 32));
    const uint32_t row2_hash = static_cast<uint32_t>(102ull ^ (102ull >> 32));
    for (uint32_t i = 0u; i < 40u; ++i) {
        const uint32_t r1_eid = etch_id_index(list_eids[i], row1_hash);
        ok &= check(etch_perform_a11y_action(r1_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                    "model selection isolation: activate row 1");
        step_surf(surf_a);
    }
    step_surf(surf_a);

    // Verify list 0 AND list 39 BOTH retain their selection (zero 32-entry eviction!).
    EtchA11yNode a0 = {}, a39 = {};
    const uint32_t a0_row1 = etch_id_index(list_eids[0], row1_hash);
    const uint32_t a39_row1 = etch_id_index(list_eids[39], row1_hash);
    ok &= check(etch_find_a11y_node(a0_row1, &a0, ctx, nullptr) &&
                    (a0.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u,
                "model selection isolation: list 0 selection NOT evicted after 40 lists");
    ok &= check(etch_find_a11y_node(a39_row1, &a39, ctx, nullptr) &&
                    (a39.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u,
                "model selection isolation: list 39 selection retained");

    // Render Surface B with IDENTICAL view.id and IDENTICAL 'ml_0' element ID -> must NOT inherit Surface A's selection!
    step_surf(surf_b);
    uint32_t cnt_b = 0u;
    const auto *nodes_b = inlay_surface_nodes(surf_b, &cnt_b);
    const uint32_t b0_list = find_surface_eid(nodes_b, cnt_b, view.id, "ml_0");
    const uint32_t b0_row1 = etch_id_index(b0_list, row1_hash);
    const uint32_t b0_row2 = etch_id_index(b0_list, row2_hash);
    EtchA11yNode b_r1 = {};
    ok &= check(b0_list == list_eids[0] &&
                    etch_find_a11y_node(b0_row1, &b_r1, ctx, nullptr) &&
                    (b_r1.state_flags & ETCH_A11Y_STATE_SELECTED) == 0u,
                "model selection isolation: surface B does not inherit surface A selection on same element_id");

    // Select row 2 on Surface B, then destroy Surface B, and confirm Surface A still has row 1 selected!
    ok &= check(etch_perform_a11y_action(b0_row2, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                "model selection isolation: select row 2 on surface B");
    step_surf(surf_b);
    step_surf(surf_b);
    EtchA11yNode b_r2 = {};
    ok &= check(etch_find_a11y_node(b0_row2, &b_r2, ctx, nullptr) &&
                    (b_r2.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u,
                "model selection isolation: surface B selected row 2 independently");
    inlay_surface_destroy(surf_b);

    step_surf(surf_a);
    EtchA11yNode a0_after = {};
    ok &= check(etch_find_a11y_node(a0_row1, &a0_after, ctx, nullptr) &&
                    (a0_after.state_flags & ETCH_A11Y_STATE_SELECTED) != 0u,
                "model selection isolation: surface A selection intact after surface B mutated & destroyed");

    inlay_surface_destroy(surf_a);
    inlay_model_destroy(model);
    return ok;
}

bool test_upgraded_code_editor_capabilities(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &desc);
    ok &= check(s != nullptr, "codeEditor capabilities: create surface");
    if (!s) return false;

    static constexpr char kSource[] =
        "int main() {\n"
        "  int alpha = 1;\n"
        "  int beta = 2;\n"
        "  int Alpha = 3;\n"
        "  return alpha + beta;\n"
        "}\n";
    EtchTextBuffer *buf = etch_create_text_buffer(ETCH_STR_LIT(kSource), 0);
    ok &= check(buf != nullptr, "codeEditor capabilities: create buffer");
    if (!buf) {
        inlay_surface_destroy(s);
        return false;
    }
    ok &= check(inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("main_cpp"), buf),
                "codeEditor capabilities: bind text buffer");

    static constexpr char kScript[] = R"JS(
function render(st) {
  const folds = st.folded === false ? [] : [{ startLine: 1, endLine: 4 }];
  const hints = st.hints === false ? [] : [{ line: 1, colByte: 11, text: ': i32' }];
  return (
    <Box id="root" axis="column" width={520} height={300}>
      <CodeEditor
        id="ed"
        buffer="main_cpp"
        width={500}
        height={260}
        lineNumbers={st.lineNumbers !== false}
        minimap={st.minimap !== false}
        fontSize={16}
        searchQuery={st.query !== undefined ? st.query : 'alpha'}
        searchCaseSensitive={st.cs !== false}
        inlineCompletion={st.ghost !== undefined ? st.ghost : ' // hint'}
        folds={folds}
        inlayHints={hints}
        onCompletionAccept={(txt, state) => { state.accepted = txt; state.ghost = ''; }}
        onCompletionDismiss={(_d, state) => { state.dismissed = (state.dismissed || 0) + 1; state.ghost = ''; }}
      />
    </Box>
  );
}
function onEvent(name, val, st) {
  if (name === 'setFolded') st.folded = val;
  if (name === 'setGhost') st.ghost = val;
  if (name === 'setHints') st.hints = val;
  if (name === 'setQuery') st.query = val;
  if (name === 'setLineNumbers') st.lineNumbers = val;
}
)JS";
    ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                "codeEditor capabilities: load JSX script");

    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("upgraded-code-editor");
    view.width_px = 540.f;
    view.height_px = 320.f;

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 540u;
    frame.viewport_h = 320u;

    auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    step();
    step();
    const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
    step();
    step();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks0,
                "codeEditor capabilities: zero idle JS ticks with minimap/folds/hints/search/completion");
    ok &= check(!etch_needs_redraw(ctx),
                "codeEditor capabilities: change-tracked sync settles idle without spurious redraws");

    uint32_t cnt = 0u;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t ed_eid = find_surface_eid(nodes, cnt, view.id, "ed");
    const EtchRect eb = etch_element_bounds(ed_eid);
    ok &= check(ed_eid != 0u && eb.w >= 499.f && eb.h >= 259.f,
                "codeEditor capabilities: editor bounds match 500x260");

    // Verify fold applied via {startLine, endLine} (defaults to collapsed=true)
    etch_set_current_context(ctx);
    ok &= check(etch_code_editor_is_line_folded(ed_eid, 2u),
                "codeEditor capabilities: line 2 folded via folds=[{startLine:1,endLine:4}]");

    // Remove folds -> verify line 2 cleanly unfolds!
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setFolded"), ETCH_STR_LIT("false")),
                "codeEditor capabilities: dispatch unfold");
    step();
    etch_set_current_context(ctx);
    ok &= check(!etch_code_editor_is_line_folded(ed_eid, 2u),
                "codeEditor capabilities: removing folds unfolds line 2 cleanly");

    // Focus editor and press Escape -> verify onCompletionDismiss fires!
    ok &= check(etch_perform_a11y_action(ed_eid, ETCH_A11Y_ACT_FOCUS, 0.f, {}, ctx, nullptr),
                "codeEditor capabilities: focus editor");
    step();
    etch_set_current_context(ctx);
    etch_code_editor_set_cursor(ed_eid, 12u, 12u, false);
    step();
    SDL_Event esc = {};
    esc.type = SDL_EVENT_KEY_DOWN;
    esc.key.key = SDLK_ESCAPE;
    esc.key.down = true;
    etch_process_event(ctx, &esc);
    step();
    step();
    EtchStr st_json = inlay_surface_state_json(s);
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"dismissed\":1") != nullptr,
                "codeEditor capabilities: Escape fires onCompletionDismiss");

    // Set a fresh inlineCompletion and press Tab -> verify onCompletionAccept fires AND buffer gets text!
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setGhost"), ETCH_STR_LIT("\" // ok\"")),
                "codeEditor capabilities: set new inlineCompletion");
    step();
    SDL_Event tab = {};
    tab.type = SDL_EVENT_KEY_DOWN;
    tab.key.key = SDLK_TAB;
    tab.key.down = true;
    etch_process_event(ctx, &tab);
    step();
    step();
    st_json = inlay_surface_state_json(s);
    char buf_head[64] = {};
    const uint32_t copied = etch_text_buffer_copy_range(buf, 0u, 32u, buf_head, sizeof(buf_head) - 1u);
    buf_head[copied] = '\0';
    ok &= check(st_json.chars && std::strstr(st_json.chars, "\"accepted\":\" // ok\"") != nullptr,
                "codeEditor capabilities: Tab fires onCompletionAccept with accepted text");
    ok &= check(std::strstr(buf_head, " // ok") != nullptr,
                "codeEditor capabilities: Tab inserts inlineCompletion into text buffer");

    // Clear inlayHints, searchQuery, and toggle lineNumbers=false -> verify clean idle settle.
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setHints"), ETCH_STR_LIT("false")),
                "codeEditor capabilities: clear inlayHints");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setQuery"), ETCH_STR_LIT("\"\"")),
                "codeEditor capabilities: clear searchQuery");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setLineNumbers"), ETCH_STR_LIT("false")),
                "codeEditor capabilities: toggle lineNumbers=false");
    step();
    step();
    const uint64_t ticks1 = inlay_surface_stats(s).js_ticks;
    step();
    step();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks1 && !etch_needs_redraw(ctx),
                "codeEditor capabilities: cleared props settle idle with 0 JS ticks");

    // Verify exported .d.ts includes the newly exposed CodeEditor props.
    const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
    auto *dts = dts_req > 0u ? static_cast<char *>(std::malloc(size_t(dts_req) + 1u)) : nullptr;
    if (dts) {
        const uint32_t dts_len = inlay_surface_export_dts(s, dts, dts_req + 1u);
        ok &= check(dts_len == dts_req && dts[dts_req] == '\0' &&
                        std::strstr(dts, "minimap?:") != nullptr &&
                        std::strstr(dts, "lineNumbers?:") != nullptr &&
                        std::strstr(dts, "inlineCompletion?:") != nullptr &&
                        std::strstr(dts, "searchCaseSensitive?:") != nullptr &&
                        std::strstr(dts, "onCompletionAccept?:") != nullptr &&
                        std::strstr(dts, "onCompletionDismiss?:") != nullptr,
                    "codeEditor capabilities: exported .d.ts documents upgraded CodeEditor props");
        std::free(dts);
    } else {
        ok &= check(false, "codeEditor capabilities: allocate .d.ts buffer");
    }

    inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("main_cpp"), nullptr);
    inlay_surface_destroy(s);
    etch_destroy_text_buffer(buf);
    return ok;
}

bool test_f12_surface_inspector(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &desc);
    if (!check(s != nullptr, "F12 inspector surface created"))
        return false;

    ok &= check(!inlay_surface_inspector_open(s) && !inlay_surface_inspector_pick_mode(s) &&
                    inlay_surface_inspector_selected_node(s) == UINT32_MAX,
                "F12 inspector initial state closed/unselected");

    ok &= check(inlay_surface_set_state_json(
                    s, ETCH_STR_LIT("{\"env\":\"production\",\"region\":\"us-east-1\","
                                    "\"replicas\":4,\"clicks\":0,\"latencyMs\":12.4,"
                                    "\"autoScale\":true,\"filter\":\"all\"}")),
                "F12 inspector initial state JSON");

    static const char inspector_app[] = R"TSX(
let booted = false;
function render(s) {
  if (!booted) {
    booted = true;
    console.debug('Inspector telemetry mounted (env=' + s.env + ')');
    console.info('Connected to GPU surface pipeline');
    console.warn('Latency budget threshold set to 16.6ms');
    console.error('Simulated probe check failed (recovered)');
  }
  return (
    <Col id="app_root" cls="w-full h-full p-6 gap-4" bg="var(--etch-bg-canvas)">
      <Row cls="w-full items-center justify-between">
        <Col cls="gap-1">
          <Text cls="text-xl font-bold">Inlay Telemetry Studio</Text>
          <Text cls="text-xs text-muted">Declarative QuickJS surface on Etch GPU renderer</Text>
        </Col>
        <Row cls="gap-2 items-center">
          <Badge tone="accent">Native</Badge>
          <Badge tone="success">0% Idle CPU</Badge>
        </Row>
      </Row>

      <Row cls="w-full gap-3">
        <Card id="metric_card_1" cls="flex-1 p-3 gap-1">
          <Text cls="text-xs text-muted">ACTIVE REPLICAS</Text>
          <Text cls="text-lg font-semibold">{String(s.replicas) + ' / 4'}</Text>
          <Text cls="text-xs text-muted">{s.region}</Text>
        </Card>
        <Card id="metric_card_2" cls="flex-1 p-3 gap-1">
          <Text cls="text-xs text-muted">FRAME LATENCY</Text>
          <Text cls="text-lg font-semibold">{String(s.latencyMs) + ' ms'}</Text>
          <Text cls="text-xs text-muted">p99 steady-state</Text>
        </Card>
        <Card id="metric_card_3" cls="flex-1 p-3 gap-1">
          <Text cls="text-xs text-muted">VERIFY CLICKS</Text>
          <Text cls="text-lg font-semibold">{String(s.clicks)}</Text>
          <Text cls="text-xs text-muted">{s.env}</Text>
        </Card>
      </Row>

      <Card id="hero_card" cls="m-2 p-4 gap-3">
        <Row cls="w-full items-center justify-between">
          <Text cls="text-base font-semibold">Deployment Pipeline</Text>
          <Badge tone="info">Ready</Badge>
        </Row>
        <Text cls="text-sm text-muted">
          Select any element with the F12 picker to inspect live layout geometry, margin, padding, and computed style tokens.
        </Text>
        <Progress value={0.78} />
        <Row cls="gap-3 items-center">
          <Button id="verify_btn" variant="primary" onClick={() => {
            state.clicks = (state.clicks || 0) + 1;
            console.info('Verify build clicked #' + state.clicks);
          }}>Verify Build</Button>
          <Button id="dry_btn" variant="secondary" onClick={() => {
            console.warn('Dry run invoked');
          }}>Dry Run</Button>
          <Toggle id="autoscale_tog" label="Auto-scale" checked={!!s.autoScale}
                  onChange={v => { state.autoScale = !!v; }} />
        </Row>
      </Card>

      <Card id="status_card" cls="p-3 gap-2">
        <Text cls="text-xs font-semibold text-muted">CLUSTER CHECKS</Text>
        <Row cls="w-full justify-between items-center">
          <Text cls="text-sm">Direct3D 12 + Vulkan Backend Parity</Text>
          <Badge tone="success">Passing</Badge>
        </Row>
        <Divider />
        <Row cls="w-full justify-between items-center">
          <Text cls="text-sm">QuickJS Sandbox Memory Budget (&lt; 10 MB)</Text>
          <Badge tone="success">Nominal</Badge>
        </Row>
      </Card>
    </Col>
  );
}
function onEvent(name, val, s) {
  if (name === 'burst_logs') {
    for (let i = 0; i < 80; ++i) console.log('ring-entry-' + i);
  } else if (name === 'log_one') {
    console.warn('user-callback-and-ring-' + String(val));
  }
}
)TSX";

    ok &= check(inlay_surface_set_script(s, {inspector_app, uint32_t(sizeof(inspector_app) - 1u), true}),
                "F12 inspector app TSX loads");

    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("f12_inspector_view");
    view.width_px = 0.f;
    view.height_px = 0.f;

    constexpr uint32_t kW = 1280u;
    constexpr uint32_t kH = 760u;
    const EtchVec2 off_ptr = {-20.f, -20.f};

    auto step_ins = [&](EtchVec2 ptr = {-20.f, -20.f}, bool down = false) {
        auto fd = etch_frame_desc_default();
        fd.viewport_w = kW;
        fd.viewport_h = kH;
        fd.pointer_pos = ptr;
        fd.pointer_down = down;
        etch_begin_frame(ctx, &fd);
        inlay_surface_view(s, &view);
        inlay_surface_inspector_overlay(s, 352.f);
        etch_end_frame(ctx);
    };

    auto click_at = [&](float x, float y) {
        const EtchVec2 p = {x, y};
        step_ins(p, false);
        step_ins(p, true);
        step_ins(p, false);
        step_ins(off_ptr, false);
    };

    // Baseline closed frames
    step_ins();
    step_ins();
    const uint32_t prims_closed = etch_frame_stats(ctx).prim_count;
    ok &= check(prims_closed > 0u, "F12 inspector baseline app renders primitives");

    uint32_t cnt = 0u;
    const auto *nodes = inlay_surface_nodes(s, &cnt);
    uint32_t hero_card_idx = UINT32_MAX;
    uint32_t verify_btn_idx = UINT32_MAX;
    const uint32_t hero_hash = etch_id("hero_card");
    const uint32_t verify_hash = etch_id("verify_btn");
    for (uint32_t i = 0u; i < cnt; ++i) {
        if (nodes[i].id == hero_hash) hero_card_idx = i;
        if (nodes[i].id == verify_hash) verify_btn_idx = i;
    }
    ok &= check(hero_card_idx != UINT32_MAX && verify_btn_idx != UINT32_MAX,
                "F12 inspector found hero_card and verify_btn node indices");

    // Open inspector & select hero_card
    inlay_surface_set_inspector_open(s, true);
    inlay_surface_inspector_select_node(s, hero_card_idx);
    ok &= check(inlay_surface_inspector_open(s) &&
                    inlay_surface_inspector_selected_node(s) == hero_card_idx,
                "F12 inspector open & select_node state updated");

    step_ins();
    step_ins();
    step_ins();
    const uint32_t prims_open = etch_frame_stats(ctx).prim_count;
    ok &= check(prims_open > prims_closed + 20u,
                "F12 inspector overlay emits drawer & box-model primitives");

    // Verify zero idle JS ticks while Inspector is open
    const uint64_t ticks_open = inlay_surface_stats(s).js_ticks;
    for (int i = 0; i < 6; ++i)
        step_ins();
    ok &= check(inlay_surface_stats(s).js_ticks == ticks_open,
                "F12 inspector open preserves zero idle JS ticks");
    ok &= check(!etch_needs_redraw(ctx),
                "F12 inspector settles idle without spurious redraws");

    const uint32_t ins_base = etch_id_index(etch_id("inlay_inspector"), view.id);

    // Optional PNG capture for visual inspection (Dark + Light themes)
    if (const char *png_dir = SDL_getenv("INLAY_INSPECTOR_PNG_DIR")) {
        const EtchTheme saved_theme = etch_get_theme(ctx);
        char path_buf[512] = {};

        // Dark theme (Elements tab with hero_card box-model + canvas highlight)
        const EtchTheme dark_t = etch_theme_dark();
        etch_set_theme(&dark_t, ctx);
        step_ins();
        step_ins();
        std::snprintf(path_buf, sizeof(path_buf), "%s/inspector_dark.png", png_dir);
        ok &= check(etch_render_headless_png(ctx, kW, kH, path_buf, dark_t.bg_canvas),
                    "F12 inspector render inspector_dark.png");

        // Also capture State / Console / Perf tabs when requested for visual audit
        if (SDL_getenv("INLAY_INSPECTOR_PNG_TABS")) {
            static constexpr const char *kTabFiles[3] = {"inspector_state_dark.png",
                                                         "inspector_console_dark.png",
                                                         "inspector_perf_dark.png"};
            for (uint32_t t = 1u; t <= 3u; ++t) {
                const EtchRect tb = etch_element_bounds(etch_id_index(ins_base, 0x1200u + t));
                click_at(tb.x + tb.w * 0.5f, tb.y + tb.h * 0.5f);
                step_ins();
                std::snprintf(path_buf, sizeof(path_buf), "%s/%s", png_dir, kTabFiles[t - 1u]);
                ok &= check(etch_render_headless_png(ctx, kW, kH, path_buf, dark_t.bg_canvas),
                            "F12 inspector render extra tab PNG");
            }
            const EtchRect etb = etch_element_bounds(etch_id_index(ins_base, 0x1200u));
            click_at(etb.x + etb.w * 0.5f, etb.y + etb.h * 0.5f);
            step_ins();
        }

        // Light theme (Elements tab with hero_card box-model + canvas highlight)
        const EtchTheme light_t = etch_theme_light();
        etch_set_theme(&light_t, ctx);
        step_ins();
        step_ins();
        std::snprintf(path_buf, sizeof(path_buf), "%s/inspector_light.png", png_dir);
        ok &= check(etch_render_headless_png(ctx, kW, kH, path_buf, light_t.bg_canvas),
                    "F12 inspector render inspector_light.png");

        etch_set_theme(&saved_theme, ctx);
        step_ins();
        step_ins();
    }

    // Switch across all 4 tabs: State (1), Console (2), Perf (3), Elements (0)
    for (uint32_t t = 1u; t <= 3u; ++t) {
        const EtchRect tb = etch_element_bounds(etch_id_index(ins_base, 0x1200u + t));
        ok &= check(tb.w > 10.f && tb.h > 10.f, "F12 inspector tab has valid bounds");
        click_at(tb.x + tb.w * 0.5f, tb.y + tb.h * 0.5f);
        step_ins();
        ok &= check(etch_frame_stats(ctx).prim_count > prims_closed,
                    "F12 inspector renders active tab cleanly");
    }

    // Console ring + user console_fn dual delivery + ring wraparound (>64 entries) + Clear button
    struct ConsoleCap { int calls; InlayConsoleLevel last_lvl; } cap = {0, INLAY_CONSOLE_INFO};
    inlay_surface_set_console_callback(
        s,
        [](InlaySurface *, InlayConsoleLevel lvl, EtchStr, void *u) {
            auto *c = static_cast<ConsoleCap *>(u);
            ++c->calls;
            c->last_lvl = lvl;
        },
        &cap);
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("log_one"), ETCH_STR_LIT("42")),
                "F12 inspector console dual-delivery dispatch");
    ok &= check(cap.calls == 1 && cap.last_lvl == INLAY_CONSOLE_WARN,
                "F12 inspector preserves user console_fn callback");
    ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("burst_logs"), ETCH_STR_LIT("null")),
                "F12 inspector console ring wraparound (>64 entries)");
    inlay_surface_set_console_callback(s, nullptr, nullptr);

    // Switch back to Console tab and click Clear
    {
        const EtchRect ctab = etch_element_bounds(etch_id_index(ins_base, 0x1202u));
        click_at(ctab.x + ctab.w * 0.5f, ctab.y + ctab.h * 0.5f);
        step_ins();
        const EtchRect clr = etch_element_bounds(etch_id_index(ins_base, 0x4201u));
        ok &= check(clr.w > 10.f && clr.h > 10.f, "F12 inspector Console Clear button mounted");
        click_at(clr.x + clr.w * 0.5f, clr.y + clr.h * 0.5f);
        step_ins();
    }

    // Click Close button (0x1102) -> closes inspector
    {
        const EtchRect cbtn = etch_element_bounds(etch_id_index(ins_base, 0x1102u));
        ok &= check(cbtn.w > 10.f && cbtn.h > 10.f, "F12 inspector Close button mounted");
        click_at(cbtn.x + cbtn.w * 0.5f, cbtn.y + cbtn.h * 0.5f);
        ok &= check(!inlay_surface_inspector_open(s), "F12 inspector Close button closes drawer");
    }

    // Pick mode: click verify_btn -> selects verify_btn, disables pick_mode, opens inspector,
    // and MUST NOT trigger verify_btn's onClick handler!
    nodes = inlay_surface_nodes(s, &cnt);
    const uint32_t verify_eid = find_surface_eid(nodes, cnt, view.id, "verify_btn");
    const EtchRect vbtn_b = etch_element_bounds(verify_eid);
    ok &= check(verify_eid != 0u && vbtn_b.w > 10.f && vbtn_b.h > 10.f,
                "F12 inspector verify_btn has valid layout bounds");

    inlay_surface_inspector_select_node(s, 0u);
    inlay_surface_set_inspector_pick_mode(s, true);
    ok &= check(inlay_surface_inspector_pick_mode(s), "F12 inspector pick_mode enabled");
    step_ins();
    click_at(vbtn_b.x + vbtn_b.w * 0.5f, vbtn_b.y + vbtn_b.h * 0.5f);

    const EtchStr st_after_pick = inlay_surface_state_json(s);
    ok &= check(!inlay_surface_inspector_pick_mode(s),
                "F12 pick_mode auto-disables after picking element");
    ok &= check(inlay_surface_inspector_open(s),
                "F12 pick_mode opens inspector after picking element");
    ok &= check(inlay_surface_inspector_selected_node(s) == verify_btn_idx,
                "F12 pick_mode hit-tests deepest mounted node (verify_btn)");
    ok &= check(st_after_pick.chars && std::strstr(st_after_pick.chars, "\"clicks\":0") != nullptr,
                "F12 pick_mode click does NOT fire underlying app button onClick");

    // Once pick_mode is off, clicking verify_btn normally increments clicks to 1
    click_at(vbtn_b.x + vbtn_b.w * 0.5f, vbtn_b.y + vbtn_b.h * 0.5f);
    const EtchStr st_after_normal = inlay_surface_state_json(s);
    ok &= check(st_after_normal.chars && std::strstr(st_after_normal.chars, "\"clicks\":1") != nullptr,
                "F12 normal button click works once pick_mode is disabled");

    // Verify inlay_surface_export_dts ambient global declarations & buffer size discipline
    const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
    ok &= check(dts_req > 1000u && dts_req < 65536u,
                "export_dts length valid and under 65536B");
    auto *dts = dts_req > 0u ? static_cast<char *>(std::malloc(size_t(dts_req) + 1u)) : nullptr;
    if (dts) {
        const uint32_t dts_len = inlay_surface_export_dts(s, dts, dts_req + 1u);
        ok &= check(dts_len == dts_req && dts[dts_req] == '\0' &&
                        std::strstr(dts, "export type InlayNode") != nullptr &&
                        std::strstr(dts, "export interface CommonProps") != nullptr &&
                        std::strstr(dts, "declare namespace ui {") != nullptr &&
                        std::strstr(dts, "declare namespace JSX {") != nullptr &&
                        std::strstr(dts, "type Element = InlayNode;") != nullptr &&
                        std::strstr(dts, "interface ElementChildrenAttribute") != nullptr &&
                        std::strstr(dts, "declare function __jsx(") != nullptr &&
                        std::strstr(dts, "declare function __frag(") != nullptr &&
                        std::strstr(dts, "declare const state:") != nullptr &&
                        std::strstr(dts, "declare global {") != nullptr &&
                        std::strstr(dts, "const ui: _InlayUiApi;") != nullptr &&
                        std::strstr(dts, "function useState") != nullptr &&
                        std::strstr(dts, "function clipboardWrite") != nullptr &&
                        std::strstr(dts, "const localStorage:") != nullptr,
                    "export_dts includes JSX.Element, __jsx/__frag/state, and full declare global block");
        std::free(dts);
    } else {
        ok &= check(false, "export_dts allocate buffer");
    }

    inlay_surface_destroy(s);
    return ok;
}

bool test_consumer_ui_primitives(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &desc);
    if (!check(s != nullptr, "consumer UI surface create"))
        return false;

    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("consumer-ui-primitives");
    view.width_px = 1024.f;
    view.height_px = 720.f;

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 1024u;
    frame.viewport_h = 720u;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 off_ptr = {-100.f, -100.f};

    const auto step = [&](EtchVec2 ptr = {-100.f, -100.f}, bool down = false) {
        frame.pointer_pos = ptr;
        frame.pointer_down = down;
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_pt = [&](float x, float y) {
        step({x, y}, false);
        step({x, y}, true);
        step({x, y}, false);
        step(off_ptr, false);
    };
    const auto text_bounds = [&](uint32_t eid) -> EtchRect {
        EtchA11yNode an = {};
        if (etch_find_a11y_node(eid, &an, ctx, nullptr)) return an.bounds;
        return etch_element_bounds(eid);
    };
    const auto has_prim_rgba_in = [&](EtchRect b, uint32_t rgba, bool check_border) -> bool {
        const uint32_t pcnt = etch_frame_prim_count(ctx);
        for (uint32_t i = 0u; i < pcnt; ++i) {
            EtchPrim p = {};
            if (!etch_get_frame_prim(ctx, i, &p)) continue;
            if (p.bounds.x >= b.x - 2.f && p.bounds.y >= b.y - 2.f &&
                p.bounds.x + p.bounds.z <= b.x + b.w + 2.f &&
                p.bounds.y + p.bounds.w <= b.y + b.h + 2.f) {
                const uint32_t c = check_border ? p.style.z : p.style.y;
                if (c == rgba) return true;
            }
        }
        return false;
    };

    // ------------------------------------------------------------------------
    // 1. CSS Positioning (absolute/inset/-top-1), Baseline Alignment & Grid Tracks
    // ------------------------------------------------------------------------
    {
        static const char kLayoutScript[] = R"JS(
function render() {
  return (
    <Col id="l_root" width={500} gap={12}>
      <Box id="pos_host" cls="relative" width={200} height={100} bg="#1e293b">
        <Box id="pos_fill" cls="absolute inset-2" bg="#22c55e" />
        <Box id="pos_badge" cls="absolute -top-1 -right-1" width={20} height={20} bg="#ef4444" />
      </Box>
      <Box id="grid_prop" gridCols="120px 1fr 80px" width={400} gap={0}>
        <Box id="gp0" height={24} bg="#334155" />
        <Box id="gp1" height={24} bg="#475569" />
        <Box id="gp2" height={24} bg="#64748b" />
      </Box>
      <Box id="grid_cls" cls="grid-cols-[100px_1fr_60px]" width={360} gap={0}>
        <Box id="gc0" height={24} bg="#334155" />
        <Box id="gc1" height={24} bg="#475569" />
        <Box id="gc2" height={24} bg="#64748b" />
      </Box>
      <Box id="place_grid" cls="grid-cols-3 grid-flow-dense" width={300} gap={0}>
        <Button id="ga0" cls="-col-start-1 row-start-2" width={100} height={20}>Pinned</Button>
        <Box id="ga1" cls="col-span-2" height={20}/>
        <Box id="ga2" cls="col-span-2" height={20}/>
        <Box id="ga3" height={20}/>
      </Box>
      <Row id="base_row" cls="items-baseline" width={300} gap={8}>
        <Text id="base_big" fontSize={34}>42</Text>
        <Text id="base_sm" fontSize={12}>ms</Text>
      </Row>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kLayoutScript, uint32_t(sizeof(kLayoutScript) - 1u), true}),
                    "layout script loads");
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto host_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pos_host"));
        const auto fill_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pos_fill"));
        const auto bdg_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pos_badge"));
        ok &= check(std::fabs(fill_b.x - (host_b.x + 8.f)) <= 1.f &&
                        std::fabs(fill_b.y - (host_b.y + 8.f)) <= 1.f &&
                        std::fabs(fill_b.w - 184.f) <= 1.f &&
                        std::fabs(fill_b.h - 84.f) <= 1.f,
                    "absolute inset-2 spans host minus 8px on all edges");
        ok &= check(std::fabs(bdg_b.x - (host_b.x + 184.f)) <= 1.5f &&
                        std::fabs(bdg_b.y - (host_b.y - 4.f)) <= 1.5f,
                    "absolute -top-1 -right-1 places negative corner badge");

        const auto gp0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gp0"));
        const auto gp1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gp1"));
        const auto gp2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gp2"));
        ok &= check(std::fabs(gp0.w - 120.f) <= 1.5f &&
                        std::fabs(gp1.w - 200.f) <= 1.5f &&
                        std::fabs(gp2.w - 80.f) <= 1.5f,
                    "gridCols='120px 1fr 80px' resolves exact track widths");

        const auto gc0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gc0"));
        const auto gc1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gc1"));
        const auto gc2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "gc2"));
        ok &= check(std::fabs(gc0.w - 100.f) <= 1.5f &&
                        std::fabs(gc1.w - 200.f) <= 1.5f &&
                        std::fabs(gc2.w - 60.f) <= 1.5f,
                    "cls='grid-cols-[100px_1fr_60px]' resolves exact track widths");

        const auto grid_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "place_grid"));
        const auto pinned = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ga0"));
        const auto packed = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ga3"));
        ok &= check(std::fabs(pinned.x - grid_b.x - 200.f) < 1.5f &&
                    std::fabs(pinned.y - grid_b.y - 20.f) < 1.5f &&
                    std::fabs(packed.x - pinned.x) < 1.5f && std::fabs(packed.y - grid_b.y) < 1.5f,
                    "TSX explicit grid placement reserves row 2 column 3; dense backfills row 1");
        const auto big_b = text_bounds(find_surface_eid(nodes, cnt, view.id, "base_big"));
        const auto sm_b = text_bounds(find_surface_eid(nodes, cnt, view.id, "base_sm"));
        ok &= check(big_b.h > sm_b.h + 10.f && sm_b.y > big_b.y + 8.f &&
                        sm_b.y + sm_b.h <= big_b.y + big_b.h + 3.f,
                    "items-baseline aligns small unit text to large metric baseline");
    }

    // ------------------------------------------------------------------------
    // 2. Zero-JS group-hover, focus-within & Cascading Text Inheritance
    // ------------------------------------------------------------------------
    {
        static const char kCascadeScript[] = R"JS(
function render() {
  return (
    <Col id="c_root" width={400} gap={12}>
      <Row id="grp_row" cls="group w-[300px] h-[36px] bg-[#111827] px-2 items-center justify-between">
        <Text id="grp_lbl" cls="text-[#94a3b8] group-hover:text-[#00ff88]">Hover Row</Text>
        <Box id="grp_act" cls="w-[44px] h-[22px] bg-[#224466] group-hover:bg-[#ee3355] opacity-0 group-hover:opacity-100" />
      </Row>
      <InputGroup id="fw_grp" cls="w-[260px] h-[34px] px-2 rounded-md bg-[#0f172a] border border-[#334155] focus-within:border-[#3b82f6]">
        <Icon name="search" size={14} cls="text-muted" />
        <Input id="fw_inp" variant="bare" value="" placeholder="Search..." cls="flex-1" height={24} />
      </InputGroup>
      <Col id="inh_col" cls="text-[#f59e0b]" fontSize={18}>
        <Text id="inh_t">Inherited Amber</Text>
        <Icon id="inh_ic" name="sparkles" size={16} />
      </Col>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kCascadeScript, uint32_t(sizeof(kCascadeScript) - 1u), true}),
                    "cascade script loads");
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
        const auto row_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "grp_row"));
        const auto act_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "grp_act"));
        const uint32_t hover_bg_rgba = etch_color_pack_rgba8(etch_rgb_hex(0xEE3355u, 255u));
        const uint32_t hover_fg_rgba = etch_color_pack_rgba8(etch_rgb_hex(0x00FF88u, 255u));
        const uint32_t amber_rgba = etch_color_pack_rgba8(etch_rgb_hex(0xF59E0Bu, 255u));

        // Inherited text color on descendant <Text> without explicit color prop
        const auto inh_b = text_bounds(find_surface_eid(nodes, cnt, view.id, "inh_t"));
        ok &= check(inh_b.w > 20.f && has_text_prim(ctx, inh_b, amber_rgba),
                    "descendant <Text> inherits parent container text color");

        // Before hover: group-hover bg is not drawn
        ok &= check(!has_prim_rgba_in(act_b, hover_bg_rgba, false),
                    "group-hover inactive before pointer enters group");

        // Hover over grp_row: 0 JS ticks, group-hover bg + text color activate natively
        step({row_b.x + 12.f, row_b.y + row_b.h * 0.5f}, false);
        step({row_b.x + 12.f, row_b.y + row_b.h * 0.5f}, false);
        const auto lbl_b = text_bounds(find_surface_eid(nodes, cnt, view.id, "grp_lbl"));
        ok &= check(inlay_surface_stats(s).js_ticks == ticks0 &&
                        has_prim_rgba_in(act_b, hover_bg_rgba, false) &&
                        lbl_b.w > 20.f && has_text_prim(ctx, lbl_b, hover_fg_rgba),
                    "group-hover activates opacity/bg/text natively with 0 JS ticks");
        step(off_ptr, false);

        // focus-within: focus bare <Input> inside <InputGroup> -> border turns #3b82f6 with 0 JS ticks
        const uint32_t fw_grp_eid = find_surface_eid(nodes, cnt, view.id, "fw_grp");
        const uint32_t fw_inp_eid = find_surface_eid(nodes, cnt, view.id, "fw_inp");
        const auto fw_grp_b = etch_element_bounds(fw_grp_eid);
        const uint32_t fw_blue_rgba = etch_color_pack_rgba8(etch_rgb_hex(0x3B82F6u, 255u));
        ok &= check(!has_prim_rgba_in(fw_grp_b, fw_blue_rgba, true),
                    "focus-within inactive before focusing child input");
        ok &= check(etch_perform_a11y_action(fw_inp_eid, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr),
                    "focus bare input inside InputGroup");
        step();
        step();
        ok &= check(inlay_surface_stats(s).js_ticks == ticks0 &&
                        has_prim_rgba_in(fw_grp_b, fw_blue_rgba, true),
                    "focus-within:border-[#3b82f6] activates natively with 0 JS ticks");
    }

    // ------------------------------------------------------------------------
    // 3. Inline Rich <Text> (etch_text_spans), <Kbd>, <Avatar>, <Icon>, <Svg>
    // ------------------------------------------------------------------------
    {
        ok &= check(etch_builtin_icon(ctx, ETCH_STR_LIT("search")) != 0xFFFFu &&
                        etch_builtin_icon(ctx, ETCH_STR_LIT("sparkles")) != 0xFFFFu &&
                        etch_builtin_icon(ctx, ETCH_STR_LIT("nonexistent-icon-xyz")) == 0xFFFFu,
                    "etch_builtin_icon resolves built-ins and rejects unknown names");

        static const char kRichScript[] = R"JS(
function render(st) {
  return (
    <Col id="r_root" width={420} gap={10}>
      <Text id="rich_t" width={380} fontSize={14}>
        Hello <b>bold</b> <i>italic</i> <code>code()</code> <Kbd>⌘K</Kbd> <Icon name="sparkles" size={14} /> <Link id="r_lnk" href="https://inlay.dev" onClick={u => { state.href = u; }}>docs</Link>
      </Text>
      <Row gap={8} cls="items-center">
        <Kbd id="solo_kbd">ESC</Kbd>
        <Avatar id="solo_av" name="Ada Lovelace" size={28} shape="squircle" status="online" />
        <Icon id="solo_ic" name="search" size={18} />
        <Svg id="solo_svg" path="M 4 12 L 20 12 M 12 4 L 12 20" size={18} strokeWidth={2} />
      </Row>
      <Text id="tick_lbl">{String(st.n || 0)}</Text>
    </Col>
  );
}
function onEvent(name, val, st) { if (name === 'bump') st.n = (st.n || 0) + 1; }
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "rich state reset");
        ok &= check(inlay_surface_set_script(s, {kRichScript, uint32_t(sizeof(kRichScript) - 1u), true}),
                    "rich inline + icon + svg script loads");
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *rt_node = find_node_by_id(nodes, cnt, "rich_t");
        const auto rt_b = text_bounds(find_surface_eid(nodes, cnt, view.id, "rich_t"));
        const auto kbd_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "solo_kbd"));
        const auto av_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "solo_av"));
        const auto ic_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "solo_ic"));
        const auto svg_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "solo_svg"));
        ok &= check(rt_node && rt_node->first_child != UINT32_MAX && rt_b.w > 100.f && rt_b.h >= 14.f,
                    "rich <Text> emits inline child nodes and lays out spans");
        ok &= check(kbd_b.w > 16.f && kbd_b.h >= 16.f &&
                        std::fabs(av_b.w - 28.f) <= 1.f && std::fabs(av_b.h - 28.f) <= 1.f &&
                        std::fabs(ic_b.w - 18.f) <= 1.f && std::fabs(svg_b.w - 18.f) <= 1.f,
                    "standalone <Kbd>, squircle <Avatar>, <Icon>, and <Svg> render with expected bounds");

        // Click the inline <Link> span (near right end of rich_t line) and verify href payload dispatch
        const uint32_t lnk_eid = find_surface_eid(nodes, cnt, view.id, "r_lnk");
        const auto lnk_b = etch_element_bounds(lnk_eid);
        if (lnk_b.w > 0.f && lnk_b.h > 0.f) {
            click_pt(lnk_b.x + lnk_b.w * 0.5f, lnk_b.y + lnk_b.h * 0.5f);
        } else {
            click_pt(rt_b.x + rt_b.w - 10.f, rt_b.y + rt_b.h * 0.5f);
        }
        const EtchStr rjson = inlay_surface_state_json(s);
        ok &= check(rjson.chars && std::strstr(rjson.chars, "https://inlay.dev") != nullptr,
                    "inline <Link> inside rich <Text> dispatches href click payload");

        // Repeated rebuilds hit bounded SVG icon cache cleanly without errors
        for (int i = 0; i < 6; ++i) {
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bump"), ETCH_STR_LIT("null")),
                        "svg cache rebuild bump");
            step();
        }
        ok &= check(!inlay_surface_stats(s).has_error, "svg icon cache survives repeated rebuilds");
    }

    // ------------------------------------------------------------------------
    // 4. <Presence> Exit Motion, Headless <Dialog>, & heroId
    // ------------------------------------------------------------------------
    {
        static const char kMotionScript[] = R"JS(
function render(st) {
  return (
    <Col id="m_root" width={400} gap={8}>
      <Presence id="pres_box" open={!!st.open} exitScale={0.95} exitY={6}>
        <Box id="pres_child" width={140} height={36} bg="#2563eb" />
      </Presence>
      <Dialog id="dlg_h" headless open={!!st.open} width={240}>
        <Box id="dlg_body" width={220} height={60} bg="#0ea5e9">
          <Text>Headless Body</Text>
        </Box>
      </Dialog>
    </Col>
  );
}
function onEvent(name, val, st) { if (name === 'set') st.open = !!val; }
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"open\":true}")), "presence open state");
        ok &= check(inlay_surface_set_script(s, {kMotionScript, uint32_t(sizeof(kMotionScript) - 1u), true}),
                    "presence + headless dialog script loads");
        for (int i = 0; i < 35; ++i) step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t pres_child_eid = find_surface_eid(nodes, cnt, view.id, "pres_child");
        const uint32_t dlg_body_eid = find_surface_eid(nodes, cnt, view.id, "dlg_body");
        const auto pc_b = etch_element_bounds(pres_child_eid);
        const auto db_b = etch_element_bounds(dlg_body_eid);
        const uint32_t pres_rgba = etch_color_pack_rgba8(etch_rgb_hex(0x2563EBu, 255u));
        ok &= check(pc_b.w >= 139.f && db_b.w >= 219.f && has_prim_rgba_in(pc_b, pres_rgba, false),
                    "Presence and headless Dialog mounted while open=true");

        // Close both -> verify smooth exit (NOT hard-cut on frame 1) with 0 extra JS ticks
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("set"), ETCH_STR_LIT("false")), "close presence");
        const uint64_t ticks_after_close = inlay_surface_stats(s).js_ticks;
        step();
        const bool exiting_still_drawn = etch_frame_prim_count(ctx) > 0u && etch_needs_redraw(ctx);
        ok &= check(exiting_still_drawn && inlay_surface_stats(s).js_ticks == ticks_after_close,
                    "Presence/Dialog stay visible during exit spring with 0 JS ticks");
        for (int i = 0; i < 90; ++i) step();
        ok &= check(!has_prim_rgba_in(pc_b, pres_rgba, false) &&
                        !etch_needs_redraw(ctx) &&
                        inlay_surface_stats(s).js_ticks == ticks_after_close,
                    "Presence/Dialog cleanly unmount after exit settles to idle");
    }

    // ------------------------------------------------------------------------
    // 5. Headless Compound Widgets (<Tabs>/<Tab>, <Select>/<Option>, <DropdownMenu>, <Table>) + Legacy Compat
    // ------------------------------------------------------------------------
    {
        static const char kWidgetsScript[] = R"JS(
function render(st) {
  return (
    <Col id="w_root" width={520} gap={12}>
      <Tabs id="ctabs" value={st.tab || 'a'} variant="pill" onChange={v => { state.tab = v; }}>
        <Tab id="tab_a" value="a"><Icon name="inbox" size={14} /><Text>Alpha</Text></Tab>
        <Tab id="tab_b" value="b"><Icon name="zap" size={14} /><Text>Beta</Text></Tab>
      </Tabs>
      <Tabs id="ltabs" items={['OldA', 'OldB']} active={0} />
      <Row gap={12}>
        <Select id="csel" value={st.sel || 'x'} onChange={v => { state.sel = v; }}>
          <Option id="opt_x" value="x" label="Choice X"><Icon name="zap" size={13} /><Text>Choice X</Text></Option>
          <Option id="opt_y" value="y" label="Choice Y"><Icon name="star" size={13} /><Text>Choice Y</Text></Option>
        </Select>
        <DropdownMenu id="cdrop" label="More">
          <MenuItem id="mi_copy" value="copy" icon="copy" shortcut="⌘C" onSelect={v => { state.menuAct = v && v.value; state.menuLbl = v && v.label; }}>Copy</MenuItem>
          <MenuSeparator />
          <MenuItem id="mi_del" value="del" danger>Delete</MenuItem>
        </DropdownMenu>
        <Menu id="lmenu" label="Legacy" items={['One', 'Two']} />
      </Row>
      <Table id="ctbl" width={400} gridCols="120px 1fr 80px">
        <TableHeader>
          <TableCell id="th0"><Text>User</Text></TableCell>
          <TableCell id="th1"><Text>Status</Text></TableCell>
          <TableCell id="th2" numeric><Text>Latency</Text></TableCell>
        </TableHeader>
        <TableRow cls="group">
          <TableCell id="td0"><Avatar name="Ada" size={20} /></TableCell>
          <TableCell id="td1"><Badge variant="success">OK</Badge></TableCell>
          <TableCell id="td2" numeric><Text>12 ms</Text></TableCell>
        </TableRow>
      </Table>
      <Table id="ltbl" width={300} columns={['ColA', 'ColB']} rows={[['1', '2']]} />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "compound widgets state reset");
        ok &= check(inlay_surface_set_script(s, {kWidgetsScript, uint32_t(sizeof(kWidgetsScript) - 1u), true}),
                    "compound widgets + legacy compat script loads");
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);

        // 5a. Composable <Tabs> + <Tab> click switches string value
        const uint32_t tab_b_eid = find_surface_eid(nodes, cnt, view.id, "tab_b");
        const auto tab_b_b = etch_element_bounds(tab_b_eid);
        ok &= check(tab_b_b.w > 20.f && tab_b_b.h > 14.f, "composable <Tab> has valid bounds");
        click_pt(tab_b_b.x + tab_b_b.w * 0.5f, tab_b_b.y + tab_b_b.h * 0.5f);
        EtchStr wjson = inlay_surface_state_json(s);
        ok &= check(wjson.chars && std::strstr(wjson.chars, "\"tab\":\"b\"") != nullptr,
                    "composable <Tabs>/<Tab> click updates string value");

        // 5b. Composable <Select> + <Option>: open with 0 JS ticks, pick Option Y -> dispatches "y"
        nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t csel_eid = find_surface_eid(nodes, cnt, view.id, "csel");
        const auto trig_b = etch_element_bounds(csel_eid);
        const uint64_t ticks_sel = inlay_surface_stats(s).js_ticks;
        click_pt(trig_b.x + trig_b.w * 0.5f, trig_b.y + trig_b.h * 0.5f);
        for (int i = 0; i < 6; ++i) step();
        ok &= check(inlay_surface_stats(s).js_ticks == ticks_sel,
                    "opening composable <Select> runs 0 JS ticks");
        const uint32_t opt_y_eid = etch_id_index(csel_eid, etch_id("opt_y"));
        const auto opt_y_b = etch_element_bounds(opt_y_eid);
        ok &= check(opt_y_b.w > 40.f && opt_y_b.h > 14.f, "composable <Option> opens inside floating popup");
        click_pt(opt_y_b.x + opt_y_b.w * 0.5f, opt_y_b.y + opt_y_b.h * 0.5f);
        wjson = inlay_surface_state_json(s);
        ok &= check(wjson.chars && std::strstr(wjson.chars, "\"sel\":\"y\"") != nullptr,
                    "clicking composable <Option> dispatches value 'y'");

        // 5c. Composable <DropdownMenu> + <MenuItem>: open with 0 JS ticks, click Copy -> dispatches "copy"
        nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t cdrop_eid = find_surface_eid(nodes, cnt, view.id, "cdrop");
        const uint32_t cdrop_trig = etch_id_index(cdrop_eid, 0xE101u);
        const auto dtrig_b = etch_element_bounds(cdrop_trig);
        const uint64_t ticks_drop = inlay_surface_stats(s).js_ticks;
        click_pt(dtrig_b.x + dtrig_b.w * 0.5f, dtrig_b.y + dtrig_b.h * 0.5f);
        for (int i = 0; i < 6; ++i) step();
        ok &= check(inlay_surface_stats(s).js_ticks == ticks_drop,
                    "opening composable <DropdownMenu> runs 0 JS ticks");
        const uint32_t mi_copy_eid = find_surface_eid(nodes, cnt, view.id, "mi_copy");
        const auto mi_b = etch_element_bounds(mi_copy_eid);
        ok &= check(mi_b.w > 40.f && mi_b.h > 14.f, "composable <MenuItem> renders inside popup");
        click_pt(mi_b.x + mi_b.w * 0.5f, mi_b.y + mi_b.h * 0.5f);
        wjson = inlay_surface_state_json(s);
        ok &= check(wjson.chars && std::strstr(wjson.chars, "\"menuAct\":\"copy\"") != nullptr &&
                        std::strstr(wjson.chars, "\"menuLbl\":\"Copy\"") != nullptr,
                    "clicking composable <MenuItem> dispatches {index,value,label}");

        // 5d. Composable <Table> aligns header and body cells to shared Grid tracks (120px 1fr 80px)
        nodes = inlay_surface_nodes(s, &cnt);
        const auto th0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "th0"));
        const auto th1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "th1"));
        const auto th2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "th2"));
        const auto td0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "td0"));
        const auto td1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "td1"));
        const auto td2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "td2"));
        ok &= check(std::fabs(th0.w - td0.w) <= 1.5f && std::fabs(th1.w - td1.w) <= 1.5f &&
                        std::fabs(th2.w - td2.w) <= 1.5f && std::fabs(th0.x - td0.x) <= 1.5f &&
                        std::fabs(th2.x - td2.x) <= 1.5f && std::fabs(th0.w - 120.f) <= 2.f &&
                        std::fabs(th2.w - 80.f) <= 2.f,
                    "composable <Table> aligns header and rich JSX body cells on shared 120px/1fr/80px grid");
    }

    // ------------------------------------------------------------------------
    // 6. TypeScript .d.ts export completeness for consumer UI APIs
    // ------------------------------------------------------------------------
    {
        const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
        ok &= check(dts_req > 2000u && dts_req < 65536u, "export_dts length valid and under 65536B");
        auto *dts = dts_req > 0u ? static_cast<char *>(std::malloc(size_t(dts_req) + 1u)) : nullptr;
        if (dts) {
            const uint32_t dts_len = inlay_surface_export_dts(s, dts, dts_req + 1u);
            ok &= check(dts_len == dts_req &&
                            std::strstr(dts, "export type IconName") != nullptr &&
                            std::strstr(dts, "heroId?:") != nullptr &&
                            std::strstr(dts, "position?:") != nullptr &&
                            std::strstr(dts, "InputGroup:") != nullptr &&
                            std::strstr(dts, "DropdownMenu:") != nullptr &&
                            std::strstr(dts, "MenuItem:") != nullptr &&
                            std::strstr(dts, "MenuSeparator:") != nullptr &&
                            std::strstr(dts, "Presence:") != nullptr &&
                            std::strstr(dts, "Select:") != nullptr &&
                            std::strstr(dts, "Option:") != nullptr &&
                            std::strstr(dts, "TableHeader:") != nullptr &&
                            std::strstr(dts, "TableRow:") != nullptr &&
                            std::strstr(dts, "TableCell:") != nullptr &&
                            std::strstr(dts, "Dialog:") != nullptr &&
                            std::strstr(dts, "Kbd:") != nullptr &&
                            std::strstr(dts, "Icon:") != nullptr &&
                            std::strstr(dts, "Svg:") != nullptr &&
                            std::strstr(dts, "Link:") != nullptr &&
                            std::strstr(dts, "code:") != nullptr,
                        "export_dts exposes IconName, heroId, positioning, and all compound/inline tags");
            std::free(dts);
        } else {
            ok &= check(false, "export_dts allocate buffer");
        }
    }

    inlay_surface_destroy(s);
    return ok;
}

bool test_consumer_ui_wave2(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &desc);
    if (!check(s != nullptr, "wave2 surface create"))
        return false;

    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("wave2-canvas-flip-gesture");
    view.width_px = 1024.f;
    view.height_px = 720.f;

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 1024u;
    frame.viewport_h = 720u;
    frame.dt_seconds = 1.f / 60.f;
    const EtchVec2 off_ptr = {-100.f, -100.f};

    const auto step = [&](EtchVec2 ptr = {-100.f, -100.f}, bool down = false) {
        frame.pointer_pos = ptr;
        frame.pointer_down = down;
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };

    // ------------------------------------------------------------------------
    // 1. <Canvas> Declarative Sub-Tags + Namespace + onPaint + 0 Idle JS Ticks + Click Coords
    // ------------------------------------------------------------------------
    {
        static const char kCanvasScript[] = R"JS(
let paintCalls = 0;
function render(st) {
  const pts = [[0, 90], [60, 70], [120, 80], [180, 40], [240, 20]];
  return (
    <Col id="cv_root" width={400} gap={12}>
      <Canvas
        id="cv_decl"
        width={300}
        height={100}
        viewBox="0 0 240 100"
        onClick={ev => { state.clickU = Math.round(ev.u * 100); state.clickV = Math.round(ev.v * 100); }}
      >
        <CanvasArea points={pts} baselineY={100} topColor="#6366f180" bottomColor="#6366f100" />
        <CanvasPolyline points={pts} color="#818cf8" thickness={2} />
        <Canvas.Ring center={[200, 32]} radius={18} thickness={3.5} startAngle={-90} endAngle={180} color="var(--etch-accent)" />
        <Canvas.Line from={[0, 50]} to={[240, 50]} color="#475569" thickness={1} />
        <Canvas.Bezier p0={[0, 80]} p1={[80, 10]} p2={[160, 90]} p3={[240, 20]} color="#38bdf8" thickness={1.5} />
        <Canvas.Path d="M 10 10 L 30 10 L 20 28 Z" fill="#22c55e" stroke="#ffffff" strokeWidth={1} />
        <Canvas.Rect x={8} y={64} w={28} h={16} radius={4} fill="#f59e0b" />
        <Canvas.Circle cx={240} cy={20} r={4} fill="#818cf8" />
        <Canvas.Text x={8} y={8} text="98.4 FPS" fontSize={11} color="#f8fafc" />
        <Canvas.Icon x={80} y={8} name="zap" size={14} color="#f59e0b" />
      </Canvas>
      <Canvas
        id="cv_paint"
        width={240}
        height={80}
        viewBox="0 0 240 80"
        onPaint={(c, v) => {
          paintCalls++;
          state.pCalls = paintCalls;
          c.area([[0, 60], [120, 30], [240, 15]], { baselineY: 80, topColor: '#38bdf855', bottomColor: '#38bdf800' });
          c.polyline([[0, 60], [120, 30], [240, 15]], { color: '#38bdf8', thickness: 2 });
          c.polygon([[10, 70], [25, 50], [40, 70]], { fill: '#a855f7' });
          c.rect(50, 10, 40, 20, { radius: 4, fill: '#22c55e' });
          c.circle(120, 30, 5, { fill: '#f8fafc' });
          c.ring([200, 40], 18, { thickness: 3, progress: 0.75, color: '#6366f1' });
          c.text(8, 8, String(v.width) + 'x' + String(v.height), { fontSize: 10, color: '#e2e8f0' });
          c.icon(150, 10, 'sparkles', { size: 12, color: '#f59e0b' });
        }}
      />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "wave2 canvas state reset");
        ok &= check(inlay_surface_set_script(s, {kCanvasScript, uint32_t(sizeof(kCanvasScript) - 1u), true}),
                    "wave2 declarative + onPaint <Canvas> script loads");
        const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto decl_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "cv_decl"));
        const auto paint_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "cv_paint"));
        const uint32_t prims_rendered = etch_frame_prim_count(ctx);
        ok &= check(std::fabs(decl_b.w - 300.f) <= 1.f && std::fabs(decl_b.h - 100.f) <= 1.f &&
                        std::fabs(paint_b.w - 240.f) <= 1.f && std::fabs(paint_b.h - 80.f) <= 1.f &&
                        prims_rendered >= 16u,
                    "wave2 declarative and onPaint <Canvas> render GPU vector primitives");

        // 20 idle & hover frames must execute ZERO JS ticks and never re-run onPaint!
        for (int i = 0; i < 10; ++i) step(off_ptr, false);
        for (int i = 0; i < 10; ++i) step({paint_b.x + 20.f + float(i * 4), paint_b.y + 20.f}, false);
        const EtchStr st_idle = inlay_surface_state_json(s);
        ok &= check(inlay_surface_stats(s).js_ticks == ticks0 &&
                        st_idle.chars && std::strstr(st_idle.chars, "\"pCalls\":1") != nullptr,
                    "wave2 <Canvas> replays GPU commands across idle & hover frames with 0 JS ticks");

        // Click midpoint of cv_decl -> verifies normalized {u, v} payload (~50%, ~50%)
        const EtchVec2 mid = {decl_b.x + decl_b.w * 0.5f, decl_b.y + decl_b.h * 0.5f};
        step(mid, false);
        step(mid, true);
        step(mid, false);
        step(off_ptr, false);
        const EtchStr st_clk = inlay_surface_state_json(s);
        ok &= check(st_clk.chars && std::strstr(st_clk.chars, "\"clickU\":50") != nullptr &&
                        std::strstr(st_clk.chars, "\"clickV\":50") != nullptr,
                    "wave2 <Canvas onClick> reports accurate relative {u, v} coordinates");
    }

    // ------------------------------------------------------------------------
    // 2. Container-Level FLIP Reorder (animateChildren + cls="animate-children")
    // ------------------------------------------------------------------------
    {
        static const char kFlipScript[] = R"JS(
function render(st) {
  const arr = st.rev ? ['C', 'B', 'A'] : ['A', 'B', 'C'];
  return (
    <Col id="flip_box" animateChildren cls="animate-children" width={260} gap={6}>
      {arr.map(k => (
        <Box key={k} id={'item_' + k} width={260} height={32} bg="#1e293b">
          <Text>{k}</Text>
        </Box>
      ))}
    </Col>
  );
}
function onEvent(name, val, st) { if (name === 'rev') st.rev = !!val; }
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"rev\":false}")), "wave2 flip state init");
        ok &= check(inlay_surface_set_script(s, {kFlipScript, uint32_t(sizeof(kFlipScript) - 1u), true}),
                    "wave2 animateChildren FLIP script loads");
        for (int i = 0; i < 6; ++i) step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto a_before = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "item_A"));
        const auto c_before = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "item_C"));
        ok &= check(a_before.y < c_before.y - 30.f, "wave2 FLIP initial order has A above C");

        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("rev"), ETCH_STR_LIT("true")), "wave2 reverse list");
        const uint64_t ticks_rev = inlay_surface_stats(s).js_ticks;
        step();
        const bool animating = etch_needs_redraw(ctx);
        for (int i = 0; i < 90; ++i) step();
        nodes = inlay_surface_nodes(s, &cnt);
        const auto a_after = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "item_A"));
        const auto c_after = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "item_C"));
        ok &= check(animating && a_after.y > c_after.y + 30.f &&
                        !etch_needs_redraw(ctx) &&
                        inlay_surface_stats(s).js_ticks == ticks_rev,
                    "wave2 animateChildren runs FLIP spring animation and settles to idle with 0 JS ticks");
    }

    // ------------------------------------------------------------------------
    // 3. Upgraded Physics <Sheet> (snapPoints, snapIndex, onSnapChange, onClose)
    // ------------------------------------------------------------------------
    {
        static const char kSheetScript[] = R"JS(
function render(st) {
  return (
    <Box id="sh_root" width={600} height={500}>
      <Sheet
        id="w2_sheet"
        open={!!st.open}
        edge="bottom"
        extent={240}
        snapPoints={[200, 380]}
        snapIndex={st.snap || 0}
        onSnapChange={idx => { state.snap = idx; }}
        onClose={() => { state.open = false; state.closed = true; }}
      >
        <Box id="sh_body" width={240} height={80} bg="#1d4ed8"><Text>Sheet Body</Text></Box>
      </Sheet>
    </Box>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"open\":true,\"snap\":0}")), "wave2 sheet state");
        ok &= check(inlay_surface_set_script(s, {kSheetScript, uint32_t(sizeof(kSheetScript) - 1u), true}),
                    "wave2 snap-point <Sheet> script loads");
        for (int i = 0; i < 20; ++i) step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto sb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sh_body"));
        ok &= check(sb.w >= 239.f && sb.h >= 79.f, "wave2 <Sheet> renders content while open=true");

        // Escape dismisses Sheet and fires onClose
        SDL_Event esc = {};
        esc.type = SDL_EVENT_KEY_DOWN;
        esc.key.key = SDLK_ESCAPE;
        etch_process_event(ctx, &esc);
        step();
        step();
        const EtchStr sh_json = inlay_surface_state_json(s);
        ok &= check(sh_json.chars && std::strstr(sh_json.chars, "\"closed\":true") != nullptr,
                    "wave2 <Sheet> dismisses on Escape and dispatches onClose");
    }

    // ------------------------------------------------------------------------
    // 4. Interruptible Momentum <Swipeable> (etch_pointer_velocity + etch_spring_vec2_handoff)
    // ------------------------------------------------------------------------
    {
        static const char kSwipeScript[] = R"JS(
function render() {
  return (
    <Col id="sw_root" width={360}>
      <Swipeable
        id="w2_swipe"
        width={300}
        threshold={60}
        velocityThreshold={240}
        snapPoints={[0, -96]}
        leftBg="#22c55e"
        leftLabel="Ship"
        rightBg="#ef4444"
        rightLabel="Archive"
        onSnapChange={idx => { state.swSnap = idx; }}
        onDragEnd={ev => { state.endVx = Math.round(ev.vx); state.endSnap = ev.snapIndex; }}
      >
        <Box id="sw_card" width={300} height={48} bg="#334155">
          <Text>Swipeable Row</Text>
        </Box>
      </Swipeable>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "wave2 swipe state reset");
        ok &= check(inlay_surface_set_script(s, {kSwipeScript, uint32_t(sizeof(kSwipeScript) - 1u), true}),
                    "wave2 <Swipeable> script loads");
        step();
        step();
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto sw_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "w2_swipe"));
        ok &= check(sw_b.w >= 299.f && sw_b.h >= 47.f, "wave2 <Swipeable> initial layout valid");

        // Drag fast to the left across 4 frames (0 JS ticks during drag!) then release
        const uint64_t ticks_drag0 = inlay_surface_stats(s).js_ticks;
        const float cy = sw_b.y + sw_b.h * 0.5f;
        const float x0 = sw_b.x + 220.f;
        step({x0, cy}, false);
        step({x0, cy}, true);
        step({x0 - 20.f, cy}, true);
        step({x0 - 50.f, cy}, true);
        step({x0 - 85.f, cy}, true);
        ok &= check(inlay_surface_stats(s).js_ticks == ticks_drag0,
                    "wave2 <Swipeable> runs 0 JS ticks while dragging");
        // Release pointer -> hands off velocity to Etch spring & snaps to detent 1 (-96px)
        step({x0 - 85.f, cy}, false);
        step(off_ptr, false);
        const EtchStr sw_json = inlay_surface_state_json(s);
        ok &= check(sw_json.chars && std::strstr(sw_json.chars, "\"swSnap\":1") != nullptr &&
                        std::strstr(sw_json.chars, "\"endSnap\":1") != nullptr &&
                        std::strstr(sw_json.chars, "\"endVx\":-") != nullptr,
                    "wave2 <Swipeable> inherits negative release velocity and snaps to detent 1");
        const uint64_t ticks_post = inlay_surface_stats(s).js_ticks;
        for (int i = 0; i < 90; ++i) step();
        ok &= check(!etch_needs_redraw(ctx) && inlay_surface_stats(s).js_ticks == ticks_post,
                    "wave2 <Swipeable> spring settles cleanly to idle with 0 JS ticks");
    }

    // ------------------------------------------------------------------------
    // 5. Wave 2 .d.ts export verification
    // ------------------------------------------------------------------------
    {
        const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
        ok &= check(dts_req > 2000u && dts_req < 65536u, "wave2 export_dts length valid and under 65536B");
        auto *dts = dts_req > 0u ? static_cast<char *>(std::malloc(size_t(dts_req) + 1u)) : nullptr;
        if (dts) {
            const uint32_t dts_len = inlay_surface_export_dts(s, dts, dts_req + 1u);
            ok &= check(dts_len == dts_req &&
                            std::strstr(dts, "animateChildren?: boolean") != nullptr &&
                            std::strstr(dts, "export interface CanvasProps") != nullptr &&
                            std::strstr(dts, "export interface CanvasPaintContext") != nullptr &&
                            std::strstr(dts, "export interface SheetProps") != nullptr &&
                            std::strstr(dts, "export interface SwipeableProps") != nullptr &&
                            std::strstr(dts, "CanvasArea:") != nullptr &&
                            std::strstr(dts, "Swipeable:") != nullptr,
                        "wave2 export_dts exposes animateChildren, Canvas, Sheet, and Swipeable types");
            std::free(dts);
        } else {
            ok &= check(false, "wave2 export_dts allocate buffer");
        }
    }

    inlay_surface_destroy(s);
    return ok;
}

bool test_elastic_pools_and_parity(EtchContext *ctx) {
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("elastic-pools-parity");
    view.width_px = 1024.f;
    view.height_px = 720.f;

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 1024u;
    frame.viewport_h = 720u;
    frame.dt_seconds = 1.f / 60.f;

    auto make_step = [&](InlaySurface *surf) {
        return [&, surf](EtchVec2 ptr = {-100.f, -100.f}, bool down = false) {
            frame.pointer_pos = ptr;
            frame.pointer_down = down;
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(surf, &view);
            etch_end_frame(ctx);
        };
    };

    auto str_eq = [](EtchStr a, const char *lit) -> bool {
        const size_t n = std::strlen(lit);
        return a.chars != nullptr && a.length == n && std::memcmp(a.chars, lit, n) == 0;
    };

    // ------------------------------------------------------------------------
    // 1. 256 KiB async response + > 64 KiB request + > 32 concurrent async requests
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "async surface create");
        if (s) {
            ok &= check(inlay_surface_allow_async_action(s, ETCH_STR_LIT("fetchBig")),
                        "allow fetchBig");
            static const char kAsyncScript[] = R"JS(
function onEvent(name, payload, st) {
  if (name === "goBig") {
    request("fetchBig", { pad: "x".repeat(80000) }).then(r => {
      st.bigLen = r.blob.length;
      st.bigCount = r.count;
    });
  } else if (name === "burst48") {
    st.done = 0;
    for (let i = 0; i < 48; ++i) {
      request("fetchBig", { idx: i }).then(() => { st.done = (st.done || 0) + 1; });
    }
  }
}
function render(st) {
  return <Text>{String(st.bigLen || 0) + ":" + String(st.done || 0)}</Text>;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kAsyncScript, uint32_t(sizeof(kAsyncScript) - 1u), true}),
                        "async script loads");
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("goBig"), ETCH_STR_LIT("null")),
                        "dispatch 80 KiB async request");
            const auto ev = inlay_surface_poll_async_action(s);
            ok &= check(ev.kind == INLAY_ASYNC_ACTION_START && ev.payload_json.length > 80000u,
                        "async request > 64 KiB delivered intact");
            const uint32_t blob_len = 270000u;
            const size_t resp_cap = size_t(blob_len) + 64u;
            auto *resp = static_cast<char *>(std::malloc(resp_cap));
            if (resp) {
                const int pre = std::snprintf(resp, resp_cap, "{\"blob\":\"");
                std::memset(resp + pre, 'a', blob_len);
                const int suf = std::snprintf(resp + pre + blob_len, resp_cap - size_t(pre) - blob_len,
                                              "\",\"count\":42}");
                const uint32_t total_len = uint32_t(pre) + blob_len + uint32_t(suf);
                ok &= check(inlay_surface_complete_async_action(s, ev.request_id, true,
                                                                {resp, total_len, false}),
                            "complete > 256 KiB async response");
                std::free(resp);
            } else {
                ok &= check(false, "alloc 270 KiB response");
            }
            const EtchStr st_json = inlay_surface_state_json(s);
            ok &= check(st_json.chars && std::strstr(st_json.chars, "\"bigLen\":270000") != nullptr &&
                            std::strstr(st_json.chars, "\"bigCount\":42") != nullptr,
                        "JS received full 270 KiB async JSON payload");

            // 48 concurrent requests (> old fixed 32 cap)
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("burst48"), ETCH_STR_LIT("null")),
                        "dispatch 48 concurrent async requests");
            uint32_t ids[48] = {};
            uint32_t started_cnt = 0u;
            for (;;) {
                const auto a = inlay_surface_poll_async_action(s);
                if (a.kind == INLAY_ASYNC_ACTION_NONE) break;
                if (a.kind == INLAY_ASYNC_ACTION_START && started_cnt < 48u) ids[started_cnt++] = a.request_id;
            }
            ok &= check(started_cnt == 48u, "polled all 48 concurrent async requests");
            for (uint32_t i = 0u; i < started_cnt; ++i) {
                ok &= check(inlay_surface_complete_async_action(s, ids[i], true, ETCH_STR_LIT("1")),
                            "complete burst async item");
            }
            const EtchStr burst_json = inlay_surface_state_json(s);
            ok &= check(burst_json.chars && std::strstr(burst_json.chars, "\"done\":48") != nullptr,
                        "all 48 concurrent async promises resolved");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 2. 32 KiB+ multiline <Input> without 8 KiB truncation
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "input surface create");
        if (s) {
            const uint32_t init_len = 36000u;
            auto *st_buf = static_cast<char *>(std::malloc(size_t(init_len) + 64u));
            if (st_buf) {
                const int pre = std::snprintf(st_buf, size_t(init_len) + 64u, "{\"prompt\":\"");
                std::memset(st_buf + pre, 'P', init_len);
                const int suf = std::snprintf(st_buf + pre + init_len, 32u, "\"}");
                ok &= check(inlay_surface_set_state_json(s, {st_buf, uint32_t(pre) + init_len + uint32_t(suf), false}),
                            "set 36 KiB prompt state");
                std::free(st_buf);
            }
            static const char kInputScript[] = R"JS(
function render(st) {
  return (
    <Col width={500}>
      <Input id="big_in" multiline width={480} height={160} value={st.prompt}
             onChange={v => { st.prompt = v; st.len = v.length; }} />
    </Col>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kInputScript, uint32_t(sizeof(kInputScript) - 1u), true}),
                        "36 KiB multiline input script loads");
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t inp_eid = find_surface_eid(nodes, cnt, view.id, "big_in");
            auto step = make_step(s);
            step();
            ok &= check(etch_perform_a11y_action(inp_eid, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr),
                        "focus 36 KiB multiline input");
            step();
            SDL_Event ev = {};
            ev.type = SDL_EVENT_TEXT_INPUT;
            ev.text.text = "Z";
            etch_process_event(ctx, &ev);
            step();
            const EtchStr post = inlay_surface_state_json(s);
            ok &= check(post.chars && std::strstr(post.chars, "\"len\":36001") != nullptr,
                        "36 KiB multiline input preserves full length + edit without 8 KiB truncation");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 3. Soft 4 ms tick budget vs hard 100 ms infinite-loop watchdog
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "watchdog surface create");
        if (s) {
            static const char kSlowScript[] = R"JS(
function render() {
  const t0 = Date.now();
  while (Date.now() - t0 < 12) {}
  return <Text id="slow_ok">AliveAfterSlowTick</Text>;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kSlowScript, uint32_t(sizeof(kSlowScript) - 1u), true}),
                        "~12 ms slow tick does not destroy UI tree");
            const auto st = inlay_surface_stats(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(!st.has_error && st.slow_ticks >= 1u && cnt >= 1u &&
                            nodes[0].text.chars && std::strstr(nodes[0].text.chars, "AliveAfterSlowTick") != nullptr,
                        "slow tick recorded in slow_ticks while UI remains healthy");
            ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT("while(true){}")),
                        "true infinite loop still interrupted at hard watchdog");
            ok &= check(inlay_surface_stats(s).has_error, "infinite loop flags surface error");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 4. > 64 <Select> instances & > 64 timers & > 255 Combobox items
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "pools surface create");
        if (s) {
            static const char kPoolsScript[] = R"JS(
const MANY_ITEMS = Array.from({ length: 1000 }, (_, i) => "Item-" + i);
function render(st) {
  const selects = [];
  for (let i = 0; i < 80; ++i) {
    selects.push(
      <Select key={"s" + i} id={"sel_" + i} value={st.v || "a"} width={120}>
        <Option value="a" label="Alpha" />
        <Option value="b" label="Beta" />
      </Select>
    );
  }
  return (
    <Scroll width={600} height={500}>
      <Col gap={4}>
        <Combobox id="combo_1000" items={MANY_ITEMS} selected={750} width={220} />
        <Row wrap gap={4}>{selects}</Row>
      </Col>
    </Scroll>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kPoolsScript, uint32_t(sizeof(kPoolsScript) - 1u), true}),
                        "80 Selects + 1000-item Combobox script loads");
            auto step = make_step(s);
            step();
            step();
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto *combo = find_node_by_id(nodes, cnt, "combo_1000");
            const uint32_t combo_eid = find_surface_eid(nodes, cnt, view.id, "combo_1000");
            const auto combo_b = etch_element_bounds(combo_eid);
            bool saw_item_750 = false;
            for (uint32_t i = 0u; i < etch_a11y_node_count(ctx, nullptr); ++i) {
                EtchA11yNode an = {};
                if (etch_get_a11y_node(i, &an, ctx, nullptr)) {
                    if (str_eq(an.label, "Item-750") || str_eq(an.value_text, "Item-750")) {
                        saw_item_750 = true;
                        break;
                    }
                }
            }
            ok &= check(combo != nullptr && combo->kind == INLAY_UI_COMBOBOX && combo_b.w >= 219.f && saw_item_750,
                        "1000-item Combobox displays Item-750 without uint8 truncation");
            uint32_t sel_cnt = 0u;
            for (uint32_t i = 0u; i < cnt; ++i) {
                if (nodes[i].kind == INLAY_UI_SELECT) ++sel_cnt;
            }
            ok &= check(sel_cnt == 80u && !inlay_surface_stats(s).has_error,
                        "80 composable <Select> instances render cleanly past old 64 cap");

            static const char kTimersScript[] = R"JS(
state.fired = 0;
state.reused = 0;
let cancelled;
setTimeout(() => {
    clearTimeout(cancelled);
    setTimeout(() => { state.reused += 1; }, 0);
    setTimeout(() => { state.reused += 1; }, 0);
}, 0);
cancelled = setTimeout(() => { state.reused = -100; }, 0);
for (let i = 0; i < 80; ++i) setTimeout(() => { state.fired += 1; }, 0);
function render(st) { return <Text>{String(st.fired || 0)}</Text>; }
)JS";
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{}")), "reset timer state");
            ok &= check(inlay_surface_set_script(s, {kTimersScript, uint32_t(sizeof(kTimersScript) - 1u), true}),
                        "timer batch with cancellation script loads");
            step();
            const EtchStr tj = inlay_surface_state_json(s);
            ok &= check(str_eq(tj, "{\"fired\":80,\"reused\":0}"),
                        "due timers fire and replacements wait after cancellation");
            step();
            ok &= check(str_eq(inlay_surface_state_json(s), "{\"fired\":80,\"reused\":2}"),
                        "replacement timers fire once on the next frame");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 5. TSX enum / const enum / export enum + class constructor parameter properties
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "tsx surface create");
        if (s) {
            static const char kModEnum[] = R"TS(
export enum ThemeMode {
  Light = 10,
  Dark
}
export const enum TagKind {
  Alpha = "alpha",
  Beta = "beta"
}
)TS";
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("enums.ts"),
                                                      {kModEnum, uint32_t(sizeof(kModEnum) - 1u), true}),
                        "register TS export enum module");
            static const char kTsxScript[] = R"TS(
import { ThemeMode, TagKind } from "./enums.ts";

enum Status {
  Pending,
  Active = 5,
  Done,
  Neg = -2,
  Next = Active + 2
}

class User {
  constructor(public id: string, private readonly count: number = 7, protected note?: string) {}
  label(): string { return this.id + ":" + this.count + ":" + (this.note ?? "none"); }
}

class Admin extends User {
  constructor(id: string, public role: string) {
    super(id, 9, "ops");
  }
  full(): string { return this.label() + ":" + this.role; }
}

export function render() {
  const u = new User("u1");
  const a = new Admin("a1", "lead");
  const out = [
    Status.Pending,
    Status.Active,
    Status.Done,
    Status.Neg,
    Status.Next,
    Status[5],
    ThemeMode.Light,
    ThemeMode.Dark,
    TagKind.Beta,
    u.label(),
    a.full()
  ].join("|");
  return <Text id="ts_out">{out}</Text>;
}
)TS";
            ok &= check(inlay_surface_set_script(s, {kTsxScript, uint32_t(sizeof(kTsxScript) - 1u), true}),
                        "TS enum + ctor parameter properties script compiles and runs");
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto *out = find_node_by_id(nodes, cnt, "ts_out");
            ok &= check(out != nullptr && str_eq(out->text, "0|5|6|-2|7|Active|10|11|beta|u1:7:none|a1:9:ops:lead"),
                        "TS enum values, reverse map, export/const enum, and ctor param props exact");

            // Line-number preservation after a multi-line enum
            static const char kLineCheck[] =
                "enum E {\n"
                "  A,\n"
                "  B = 2,\n"
                "  C\n"
                "}\n"
                "function render() {\n"
                "  let line = 0;\n"
                "  try { throw new Error('probe'); } catch (e) {\n"
                "    const m = /:(\\d+)/.exec(String(e.stack || ''));\n"
                "    line = m ? Number(m[1]) : 0;\n"
                "  }\n"
                "  return <Text id='ln'>{String(line) + ':' + E.C}</Text>;\n"
                "}\n";
            ok &= check(inlay_surface_set_script(s, {kLineCheck, uint32_t(sizeof(kLineCheck) - 1u), true}),
                        "multiline enum line-number probe loads");
            nodes = inlay_surface_nodes(s, &cnt);
            const auto *ln = find_node_by_id(nodes, cnt, "ln");
            ok &= check(ln != nullptr && str_eq(ln->text, "8:3"),
                        "multiline enum preserves exact JS stack line numbers (line 8)");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 6. Anonymous arrow component Hook isolation (no 'C' key collision)
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "anon hook surface create");
        if (s) {
            static const char kAnonScript[] = R"JS(
const ANON = [
  () => { const [v] = useState("alpha"); return <Text id="anon_txt">{v}</Text>; },
  () => { const [v] = useState("beta");  return <Text id="anon_txt">{v}</Text>; }
];
function render(st) {
  const C = st.which === 1 ? ANON[1] : ANON[0];
  return <Col><C /></Col>;
}
)JS";
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"which\":0}")), "anon init state");
            ok &= check(inlay_surface_set_script(s, {kAnonScript, uint32_t(sizeof(kAnonScript) - 1u), true}),
                        "anon script loads");
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto *t0 = find_node_by_id(nodes, cnt, "anon_txt");
            ok &= check(t0 && str_eq(t0->text, "alpha"),
                        "anon component 0 initializes alpha");
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"which\":1}")), "swap to anon 1");
            nodes = inlay_surface_nodes(s, &cnt);
            const auto *t1 = find_node_by_id(nodes, cnt, "anon_txt");
            ok &= check(t1 && str_eq(t1->text, "beta"),
                        "anon component 1 gets isolated Hook slot (beta, not collided alpha)");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 7. <Presence>{open && <Card/>}</Presence> dynamic unmount snapshot replay
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "presence surface create");
        if (s) {
            static const char kPresScript[] = R"JS(
function render(st) {
  return (
    <Col width={400} height={300}>
      <Presence id="pres_dyn" exitScale={0.94} exitY={6}>
        {st.open && (
          <Card id="pres_card" width={220} height={64} bg="#334155">
            <Text>GhostSnapshot</Text>
          </Card>
        )}
      </Presence>
    </Col>
  );
}
)JS";
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"open\":true}")), "presence open=true");
            ok &= check(inlay_surface_set_script(s, {kPresScript, uint32_t(sizeof(kPresScript) - 1u), true}),
                        "dynamic Presence script loads");
            auto step = make_step(s);
            for (int i = 0; i < 6; ++i) step();
            const uint32_t prims_open = etch_frame_prim_count(ctx);
            ok &= check(prims_open > 1u, "dynamic Presence mounted child renders prims");

            // Unmount child via React-style conditional {open && <Card/>}
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"open\":false}")), "presence open=false");
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(find_node_by_id(nodes, cnt, "pres_card") == nullptr,
                        "JS tree unmounted pres_card on open=false");
            const uint64_t ticks_before_exit = inlay_surface_stats(s).js_ticks;
            step();
            const uint32_t prims_exiting = etch_frame_prim_count(ctx);
            ok &= check(prims_exiting >= prims_open && etch_needs_redraw(ctx) &&
                            inlay_surface_stats(s).js_ticks == ticks_before_exit,
                        "dynamic Presence replays exiting subtree snapshot at 0 JS ticks");
            for (int i = 0; i < 120; ++i) step();
            const uint32_t prims_settled = etch_frame_prim_count(ctx);
            ok &= check(!etch_needs_redraw(ctx) && prims_settled < prims_open &&
                            inlay_surface_stats(s).js_ticks == ticks_before_exit,
                        "dynamic Presence finishes exit and retires snapshot with 0 JS ticks");
            inlay_surface_destroy(s);
        }
    }

    // Shift the memo's text base, then replay the controls from the compact exit snapshot.
    for (int loading = 0; loading < 2; ++loading) {
        auto *s = inlay_surface_create(ctx, nullptr);
        if (!s) return check(false, "snapshot controls surface create");
        static const char script[] = R"JS(
const Controls = memo(function Controls(p) {
  return <Col width={320}>
    <Slider id="price" range value={[20, 80]} max={100} lowerLabel="Floor" upperLabel="Ceiling" />
    <Select id="cities" open={true} loading={p.loading} emptyText="No cities" loadingText="Finding cities" />
    <Text>Choose your city for local prices including tax and shipping.</Text>
  </Col>;
});
function render(st) {
  return <Col>
    <Text>{st.shift ? 'Search filters' : 'Seed'}</Text>
    <Presence id="snapshot_controls">{!st.hide && <Controls loading={!!st.loading} />}</Presence>
  </Col>;
}
)JS";
        auto step = make_step(s);
        const auto has_label = [&](EtchA11yRole role, const char *label) {
            for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
                EtchA11yNode node = {};
                if (etch_get_a11y_node(i, &node, ctx, nullptr) && node.role == role && str_eq(node.label, label))
                    return true;
            }
            return false;
        };
        const char *status = loading ? "Finding cities" : "No cities";
        ok &= check(inlay_surface_set_state_json(s, loading ? ETCH_STR_LIT("{\"loading\":true}") : ETCH_STR_LIT("{}")) &&
                    inlay_surface_set_script(s, ETCH_STR_LIT(script)), "mount snapshot controls");
        const auto reused = inlay_surface_memo_reused_nodes(s);
        ok &= check(inlay_surface_set_state_json(s, loading ? ETCH_STR_LIT("{\"shift\":true,\"loading\":true}")
                                                            : ETCH_STR_LIT("{\"shift\":true}")) &&
                    inlay_surface_memo_reused_nodes(s) > reused, "reuse native controls after prefix grows");
        for (int i = 0; i < 6; ++i) step();
        ok &= check(has_label(ETCH_A11Y_SLIDER, "Floor") && has_label(ETCH_A11Y_SLIDER, "Ceiling"),
                    "memo preserves both range thumb labels");
        ok &= check(has_label(ETCH_A11Y_STATUS, status), "memo preserves Select status");
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"hide\":true}")), "unmount snapshot controls");
        step();
        ok &= check(has_label(ETCH_A11Y_SLIDER, "Floor") && has_label(ETCH_A11Y_SLIDER, "Ceiling"),
                    "Presence exit preserves both range thumb labels");
        ok &= check(has_label(ETCH_A11Y_STATUS, status), "Presence exit preserves Select status");
        ok &= check(has_label(ETCH_A11Y_STATIC_TEXT, "Choose your city for local prices including tax and shipping."),
                    "Presence reserves enough bytes for text following the controls");
        inlay_surface_destroy(s);
    }

    // ------------------------------------------------------------------------
    // 8. <VirtualList> dynamic variable row height auto-measurement
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "vlist surface create");
        if (s) {
            static const char kVListScript[] = R"JS(
function render() {
  const rows = [];
  for (let i = 0; i < 20; ++i) {
    const h = (i % 2 === 1) ? 110 : 24;
    rows.push(
      <Box key={"r" + i} id={"vl_row_" + i} width={300} height={h} bg={i % 2 ? "#1e293b" : "#334155"}>
        <Text>{"Row " + i}</Text>
      </Box>
    );
  }
  return (
    <Col width={340} height={420}>
      <VirtualList id="dyn_vl" count={20} variableHeight estimatedItemHeight={32} width={320} height={400}>
        {rows}
      </VirtualList>
    </Col>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kVListScript, uint32_t(sizeof(kVListScript) - 1u), true}),
                        "variableHeight VirtualList script loads");
            auto step = make_step(s);
            const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
            step();
            step();
            step();
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto r0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "vl_row_0"));
            const auto r1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "vl_row_1"));
            const auto r2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "vl_row_2"));
            ok &= check(inlay_surface_stats(s).js_ticks == ticks0 &&
                            r0.h >= 23.f && r0.h <= 25.f &&
                            r1.h >= 109.f && r1.h <= 111.f &&
                            (r2.y - r0.y) >= 132.f,
                        "variableHeight VirtualList lays out uneven rows at 0 JS ticks");
            const auto list = find_surface_eid(nodes, cnt, view.id, "dyn_vl");
            etch_virtual_list_scroll_to_row(list, 2u, 32.f, ETCH_ALIGN_Y_TOP);
            step();
            const auto top = etch_element_bounds(list);
            const auto aligned = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "vl_row_2"));
            ok &= check(std::fabs(etch_virtual_list_scroll_offset(list) - (r0.h + r1.h)) < .5 &&
                            std::fabs(aligned.y - top.y) < .5f && inlay_surface_stats(s).js_ticks == ticks0,
                        "variable list scroll position uses measured rows instead of the estimate");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 9. <SelectionGroup>, selectionGroup prop, cls="select-text-group"
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "selection group surface create");
        if (s) {
            static const char kSelGroupScript[] = R"JS(
function render() {
  return (
    <Col width={400} gap={8}>
      <SelectionGroup id="sg_el" width={360} gap={4}>
        <Text id="sg_t1">First selectable chat paragraph</Text>
        <Text id="sg_t2">Second selectable chat paragraph</Text>
      </SelectionGroup>
      <Col id="sg_prop" selectionGroup width={360}>
        <Text>Prop selection group</Text>
      </Col>
      <Col id="sg_cls" cls="select-text-group" width={360}>
        <Text>Cls selection group</Text>
      </Col>
    </Col>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kSelGroupScript, uint32_t(sizeof(kSelGroupScript) - 1u), true}),
                        "SelectionGroup script loads");
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto *sg = find_node_by_id(nodes, cnt, "sg_el");
            ok &= check(sg != nullptr && sg->kind == INLAY_UI_SELECTION_GROUP,
                        "<SelectionGroup> compiles to INLAY_UI_SELECTION_GROUP");
            auto step = make_step(s);
            step();
            step();
            const auto b1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sg_t1"));
            const auto b2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "sg_t2"));
            ok &= check(b1.w > 20.f && b1.h > 8.f && b2.w > 20.f && b2.y > b1.y,
                        "SelectionGroup children laid out cleanly");
            // Drag across both text nodes inside SelectionGroup
            step({b1.x + 12.f, b1.y + b1.h * 0.5f}, false);
            step({b1.x + 12.f, b1.y + b1.h * 0.5f}, true);
            step({b2.x + 80.f, b2.y + b2.h * 0.5f}, true);
            step({b2.x + 80.f, b2.y + b2.h * 0.5f}, false);
            ok &= check(!inlay_surface_stats(s).has_error, "cross-block SelectionGroup drag clean");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 10. position="fixed|sticky", scrollWithParent, repeat(auto-fill|auto-fit, minmax(...))
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "layout surface create");
        if (s) {
            static const char kLayoutScript[] = R"JS(
function render(st) {
  return (
    <Col width={700} height={600} gap={8}>
      <Box id="pos_fixed" cls="fixed top-2 left-2" width={100} height={24} bg="#334155">
        <Text>Fixed</Text>
      </Box>
      <Scroll id="pos_scroll" width={300} height={120}>
        <Box id="pos_sticky" position="sticky" top={0} width={280} height={24} bg="#475569">
          <Text>Sticky</Text>
        </Box>
        <Box id="pos_abs_scroll" position="absolute" scrollWithParent top={40} left={10} width={80} height={20} />
        <Box width={280} height={300} />
      </Scroll>
      <Box id="ag_fill" width={st.w || 640} gridCols="repeat(auto-fill, minmax(200px, 1fr))" gap={10}>
        <Box id="ag_0" height={32} bg="#1e293b" />
        <Box id="ag_1" height={32} bg="#1e293b" />
        <Box id="ag_2" height={32} bg="#1e293b" />
        <Box id="ag_3" height={32} bg="#1e293b" />
      </Box>
      <Box id="ag_fit" width={500} cls="grid-cols-[repeat(auto-fit,minmax(150px,1fr))]" gap={10}>
        <Box id="af_0" height={24} bg="#334155" />
        <Box id="af_1" height={24} bg="#334155" />
      </Box>
    </Col>
  );
}
)JS";
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"w\":640}")), "grid w=640");
            ok &= check(inlay_surface_set_script(s, {kLayoutScript, uint32_t(sizeof(kLayoutScript) - 1u), true}),
                        "fixed/sticky/auto-fill script loads");
            auto step = make_step(s);
            step();
            step();
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto g0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_0"));
            const auto g1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_1"));
            const auto g2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_2"));
            const auto g3 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_3"));
            ok &= check(std::fabs(g0.y - g1.y) < 1.f && std::fabs(g1.y - g2.y) < 1.f &&
                            g2.x > g1.x + 150.f && g3.y > g0.y + 35.f,
                        "repeat(auto-fill, minmax(200px, 1fr)) lays out 3 columns at 640px");

            // Shrink width to 420px -> 2 columns
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"w\":420}")), "grid w=420");
            step();
            step();
            nodes = inlay_surface_nodes(s, &cnt);
            const auto n0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_0"));
            const auto n1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_1"));
            const auto n2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ag_2"));
            ok &= check(std::fabs(n0.y - n1.y) < 1.f && n1.x > n0.x + 150.f && n2.y > n0.y + 35.f,
                        "repeat(auto-fill, minmax(200px, 1fr)) adapts to 2 columns at 420px");

            const auto fx = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pos_fixed"));
            const auto sk = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "pos_sticky"));
            const auto f0 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "af_0"));
            const auto f1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "af_1"));
            ok &= check(fx.w >= 99.f && sk.w >= 279.f && std::fabs(f0.y - f1.y) < 1.f && f1.x > f0.x + 140.f,
                        "fixed, sticky, scrollWithParent, and cls auto-fit layout valid");
            inlay_surface_destroy(s);
        }
    }

    // ------------------------------------------------------------------------
    // 11. <CanvasPath> fillRule/strokeCap/strokeJoin/strokeDash + SVG icon LRU unregister
    // ------------------------------------------------------------------------
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "canvas/icon surface create");
        if (s) {
            static const char kCanvasPathScript[] = R"JS(
function render() {
  const donut = "M 10 10 L 90 10 L 90 90 L 10 90 Z M 30 30 L 70 30 L 70 70 L 30 70 Z";
  return (
    <Row gap={12} width={320}>
      <Canvas id="cp_decl" width={120} height={120} viewBox="0 0 100 100">
        <CanvasPath d={donut} fill="#38bdf8" fillRule="evenodd" stroke="#f8fafc"
                    strokeWidth={2} strokeCap="square" strokeJoin="bevel" strokeDash={[6, 4]} />
      </Canvas>
      <Canvas id="cp_imp" width={120} height={120} viewBox="0 0 100 100"
              onPaint={ctx => {
                ctx.path({
                  d: donut,
                  fill: "#22c55e",
                  fillRule: "evenodd",
                  stroke: "#ffffff",
                  strokeWidth: 2,
                  strokeCap: "round",
                  strokeJoin: "miter",
                  strokeDash: [8, 3]
                });
              }} />
    </Row>
  );
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kCanvasPathScript, uint32_t(sizeof(kCanvasPathScript) - 1u), true}),
                        "CanvasPath fillRule/cap/join/dash script loads");
            auto step = make_step(s);
            const uint64_t ticks0 = inlay_surface_stats(s).js_ticks;
            step();
            step();
            ok &= check(!inlay_surface_stats(s).has_error && inlay_surface_stats(s).js_ticks == ticks0,
                        "CanvasPath evenodd + strokeCap/Join/Dash renders at 0 idle JS ticks");

            // > 256 unique custom SVG icons to exercise LRU eviction + etch_unregister_icon
            static const char kIconChurnScript[] = R"JS(
function render() {
  const icons = [];
  for (let i = 0; i < 280; ++i) {
    const x = 4 + (i % 16);
    const y = 4 + Math.floor(i / 16);
    icons.push(<Icon key={"ic" + i} path={`M 2 2 L ${x} ${y}`} size={12} />);
  }
  return <Row wrap width={400}>{icons}</Row>;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kIconChurnScript, uint32_t(sizeof(kIconChurnScript) - 1u), true}),
                        "280 unique custom SVG icons script loads");
            step();
            ok &= check(!inlay_surface_stats(s).has_error,
                        "SVG icon cache LRU eviction + etch_unregister_icon clean");

            // .d.ts export covers SelectionGroup, fixed/sticky, VirtualList, CanvasPath and stays compact under 64 KiB
            const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
            ok &= check(dts_req > 2000u && dts_req < 65536u, "export_dts length valid and under 65536B");
            auto *dts = dts_req > 0u ? static_cast<char *>(std::malloc(size_t(dts_req) + 1u)) : nullptr;
            if (dts) {
                const uint32_t dts_len = inlay_surface_export_dts(s, dts, dts_req + 1u);
                ok &= check(dts_len == dts_req &&
                                std::strstr(dts, "SelectionGroup:") != nullptr &&
                                std::strstr(dts, "selectionGroup?: boolean") != nullptr &&
                                std::strstr(dts, "scrollWithParent?: boolean") != nullptr &&
                                std::strstr(dts, "'fixed'|'sticky'") != nullptr &&
                                std::strstr(dts, "variableHeight?: boolean") != nullptr &&
                                std::strstr(dts, "estimatedItemHeight?: number") != nullptr &&
                                std::strstr(dts, "fillRule?:") != nullptr &&
                                std::strstr(dts, "strokeCap?:") != nullptr &&
                                std::strstr(dts, "strokeJoin?:") != nullptr &&
                                std::strstr(dts, "strokeDash?:") != nullptr,
                            "export_dts covers SelectionGroup, fixed/sticky, VirtualList, CanvasPath");
                std::free(dts);
            }
            inlay_surface_destroy(s);
        }
    }

    return ok;
}

bool test_passive_children_icons_and_bubbling(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto *s = inlay_surface_create(ctx, &desc);
    if (!check(s != nullptr, "passive/icon/bubbling surface create"))
        return false;

    const char *script =
        "function render(s) {\n"
        "  return h('box', { id: 'root', axis: 'column', width: 480, height: 340, windowDragPassthrough: true },\n"
        "    // 1. Custom chrome titlebar row (y: 0..40): passive deco badge + clickable close button with inner Box & Icon\n"
        "    h('box', { id: 'tb', axis: 'row', width: 480, height: 40, windowDragPassthrough: true },\n"
        "      h('box', { id: 'tb_deco', width: 120, height: 32, bg: '#334155', alignX: 'center', alignY: 'center' },\n"
        "        h('icon', { name: 'star', size: 16 }),\n"
        "        h('text', { text: 'Brand' })\n"
        "      ),\n"
        "      h('spacer', { id: 'tb_sp', width: 60, height: 32 }),\n"
        "      h('box', { id: 'tb_close', width: 44, height: 32, bg: '#b91c1c', alignX: 'center', alignY: 'center', onClick: 'close' },\n"
        "        h('box', { id: 'tb_close_inner', width: 32, height: 24, bg: '#dc2626', alignX: 'center', alignY: 'center' },\n"
        "          h('icon', { id: 'tb_close_ic', name: 'x', size: 16 })\n"
        "        )\n"
        "      )\n"
        "    ),\n"
        "    // 2. Clickable Box with nested decorative Row, Box, Icon, Badge, Kbd (no pointer-events-none!)\n"
        "    h('box', { id: 'start_btn', axis: 'row', width: 300, height: 48, bg: '#15803d', onClick: 'start' },\n"
        "      h('box', { id: 'start_inner', axis: 'row', width: 280, height: 40, bg: '#16a34a', gap: 6, alignY: 'center' },\n"
        "        h('icon', { id: 'start_ic', name: 'play', size: 18 }),\n"
        "        h('badge', { id: 'start_bdg', text: 'LIVE' }),\n"
        "        h('kbd', { id: 'start_kbd', text: 'Enter' }),\n"
        "        h('text', { id: 'start_txt', text: 'Play', flexGrow: 1 })\n"
        "      )\n"
        "    ),\n"
        "    // 3. Styled clickable Icon (need_box=true) + Button with custom Icon & flex-1 Text\n"
        "    h('box', { axis: 'row', width: 300, height: 44, gap: 8 },\n"
        "      h('icon', { id: 'styled_ic', name: 'settings', size: 18, padding: 8, bg: '#334155', onClick: 'icClick' }),\n"
        "      h('button', { id: 'rich_btn', width: 140, height: 36, onClick: 'richBtn' },\n"
        "        h('box', { axis: 'row', gap: 4, alignY: 'center' },\n"
        "          h('icon', { name: 'check', size: 14 }),\n"
        "          h('text', { text: 'Confirm', flexGrow: 1 })\n"
        "        )\n"
        "      )\n"
        "    ),\n"
        "    // 4. Event bubbling & stopPropagation\n"
        "    h('box', { id: 'outer_box', axis: 'row', width: 360, height: 48, gap: 6, bg: '#1e293b', onClick: 'outer' },\n"
        "      h('box', { id: 'inner_bubble', width: 70, height: 36, bg: '#2563eb', onClick: 'innerBubble' }, h('text', { text: 'Bub' })),\n"
        "      h('box', { id: 'inner_stop', width: 70, height: 36, bg: '#7c3aed', onClick: 'innerStop', stopPropagation: true }, h('text', { text: 'Stop' })),\n"
        "      h('box', { id: 'inner_shield', width: 70, height: 36, bg: '#475569', stopPropagation: true }, h('text', { text: 'Shield' })),\n"
        "      h('button', { id: 'inner_btn', width: 70, height: 36, text: 'Btn', onClick: 'innerBtn' })\n"
        "    ),\n"
        "    // 5. pointer-events-none Icon floating over a sibling button\n"
        "    h('box', { axis: 'row', width: 160, height: 44 },\n"
        "      h('button', { id: 'under_btn', width: 120, height: 36, text: 'Under', onClick: 'underBtn' }),\n"
        "      h('icon', { id: 'pass_ic', name: 'star', size: 24, cls: 'pointer-events-none', position: 'absolute', left: 10, top: 6 })\n"
        "    )\n"
        "  );\n"
        "}\n"
        "function onEvent(n, v, s) { s[n] = (s[n] || 0) + 1; }\n";

    ok &= check(inlay_surface_set_script(s, {script, uint32_t(std::strlen(script)), false}),
                "passive/icon/bubbling script compiles");

    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("passive-icon-bubble");
    view.width_px = 480.f;
    view.height_px = 340.f;

    auto find_eid = [&](const char *name) noexcept -> uint32_t {
        uint32_t count = 0;
        const auto *nodes = inlay_surface_nodes(s, &count);
        const uint32_t target = etch_id(name);
        // Walk tree via parent chain (matches inlay_ui_draw_node ID derivation).
        for (uint32_t i = 0; i < count; ++i) {
            if (nodes[i].id == target) {
                uint32_t chain[32] = {};
                uint32_t depth = 0;
                uint32_t cur = i;
                while (cur != UINT32_MAX && depth < 32u) {
                    chain[depth++] = nodes[cur].id;
                    // Find parent of cur
                    uint32_t parent = UINT32_MAX;
                    for (uint32_t p = 0; p < count && parent == UINT32_MAX; ++p) {
                        for (uint32_t c = nodes[p].first_child; c != UINT32_MAX; c = nodes[c].next_sibling) {
                            if (c == cur) { parent = p; break; }
                        }
                    }
                    cur = parent;
                }
                uint32_t eid = view.id;
                for (uint32_t k = depth; k > 0u; --k) eid = etch_id_index(eid, chain[k - 1u]);
                return eid;
            }
        }
        return 0u;
    };

    auto step = [&](float px, float py, bool down) {
        auto frame = etch_frame_desc_default();
        frame.viewport_w = 480;
        frame.viewport_h = 340;
        frame.pointer_pos = {px, py};
        frame.pointer_down = down;
        etch_begin_frame(ctx, &frame);
        etch_window_drag_region({0.f, 0.f, 480.f, 40.f});
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto click_at = [&](float px, float py) {
        step(px, py, false);
        step(px, py, true);
        step(px, py, false);
        step(-1.f, -1.f, false);
    };
    auto click_rect = [&](EtchRect r) {
        click_at(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    };

    auto chrome = etch_window_chrome_desc_default();
    chrome.enabled = true;
    chrome.resizable = true;
    chrome.border_thickness = 4.f;
    etch_set_window_chrome(&chrome, nullptr);

    step(-1.f, -1.f, false);
    step(-1.f, -1.f, false);

    const EtchRect tb_deco_r = etch_element_bounds(find_eid("tb_deco"));
    const EtchRect tb_sp_r = etch_element_bounds(find_eid("tb_sp"));
    const EtchRect tb_close_r = etch_element_bounds(find_eid("tb_close"));
    const EtchRect start_inner_r = etch_element_bounds(find_eid("start_inner"));
    const EtchRect start_bdg_r = etch_element_bounds(find_eid("start_bdg"));
    const EtchRect start_kbd_r = etch_element_bounds(find_eid("start_kbd"));
    const EtchRect styled_ic_r = etch_element_bounds(find_eid("styled_ic"));
    const EtchRect rich_btn_r = etch_element_bounds(find_eid("rich_btn"));
    const EtchRect inner_bubble_r = etch_element_bounds(find_eid("inner_bubble"));
    const EtchRect inner_stop_r = etch_element_bounds(find_eid("inner_stop"));
    const EtchRect inner_shield_r = etch_element_bounds(find_eid("inner_shield"));
    const EtchRect inner_btn_r = etch_element_bounds(find_eid("inner_btn"));
    const EtchRect under_btn_r = etch_element_bounds(find_eid("under_btn"));

    // Custom titlebar hit-testing: decorative box & spacer stay draggable Caption; close button is Client.
    ok &= check(etch_evaluate_window_hit(ctx, {tb_deco_r.x + 20.f, tb_deco_r.y + 16.f}, nullptr) == ETCH_WIN_HIT_CAPTION,
                "passive titlebar deco stays draggable caption");
    ok &= check(etch_evaluate_window_hit(ctx, {tb_sp_r.x + 20.f, tb_sp_r.y + 16.f}, nullptr) == ETCH_WIN_HIT_CAPTION,
                "passive titlebar spacer stays draggable caption");
    ok &= check(etch_evaluate_window_hit(ctx, {tb_close_r.x + tb_close_r.w * 0.5f, tb_close_r.y + tb_close_r.h * 0.5f}, nullptr) == ETCH_WIN_HIT_CLIENT,
                "clickable titlebar button with inner box+icon is client");

    // Clicking center icon inside close button fires onClick('close').
    click_rect(tb_close_r);
    auto st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"close\":1"), "titlebar close button click through inner box+icon");

    // Clicking inner icon, badge, kbd, and flex-1 text inside start_btn all fire onClick('start').
    click_at(start_inner_r.x + 9.f, start_inner_r.y + start_inner_r.h * 0.5f); // over play Icon
    click_rect(start_bdg_r);
    click_rect(start_kbd_r);
    click_at(start_inner_r.x + start_inner_r.w - 20.f, start_inner_r.y + start_inner_r.h * 0.5f); // over flex-1 Text
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"start\":4"),
                "clickable Box receives clicks through inner Icon, Badge, Kbd, and flex-1 Text");

    // Styled clickable Icon (need_box=true) does NOT swallow its own click via inner icon!
    click_rect(styled_ic_r);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"icClick\":1"), "styled clickable Icon fires onClick on center pixels");

    // Button with custom Row + Icon + flex-1 Text fires onClick on both icon and text!
    click_at(rich_btn_r.x + 14.f, rich_btn_r.y + rich_btn_r.h * 0.5f);
    click_at(rich_btn_r.x + rich_btn_r.w - 20.f, rich_btn_r.y + rich_btn_r.h * 0.5f);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"richBtn\":2"), "Button receives clicks through custom Row/Icon/Text");

    // Event bubbling & stopPropagation.
    click_rect(inner_bubble_r);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"innerBubble\":1") && std::strstr(st.chars, "\"outer\":1"),
                "child Box onClick without stopPropagation bubbles to parent Box");

    click_rect(inner_stop_r);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"innerStop\":1") && std::strstr(st.chars, "\"outer\":1"),
                "child Box onClick with stopPropagation does not bubble to parent Box");

    click_rect(inner_shield_r);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"outer\":1"),
                "non-clickable Box with stopPropagation shields parent Box from clicks");

    click_rect(inner_btn_r);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"innerBtn\":1") && std::strstr(st.chars, "\"outer\":1"),
                "child Button consumes click without triggering parent Box");

    // pointer-events-none Icon floating over sibling Button lets clicks reach the Button behind it.
    click_at(under_btn_r.x + 18.f, under_btn_r.y + 18.f);
    st = inlay_surface_state_json(s);
    ok &= check(st.chars && std::strstr(st.chars, "\"underBtn\":1"),
                "pointer-events-none Icon passes clicks through to sibling Button behind it");

    chrome.enabled = false;
    etch_set_window_chrome(&chrome, nullptr);
    inlay_surface_destroy(s);
    return ok;
}
bool test_mobile_declarative_ui(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    auto* surface = inlay_surface_create(ctx, &desc);
    if (!surface) return false;
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("mobile-wave3");
    view.width_px = 390.f;
    view.height_px = 500.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 390u;
    frame.viewport_h = 500u;
    const auto step = [&](float dt = 0.016f) {
        frame.dt_seconds = dt;
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(surface, &view);
        const bool consumed = !etch_back_button_pressed(ctx);
        etch_end_frame(ctx);
        return consumed;
    };
    const auto load = [&](EtchStr script) {
        const bool loaded = inlay_surface_set_script(surface, script);
        if (!loaded) {
            const auto err = inlay_surface_error(surface);
            std::printf("Mobile script error: %.*s\n", int(err.length), err.chars);
        }
        return loaded;
    };
    const auto ticks = [&] { return inlay_surface_stats(surface).js_ticks; };
    const auto eid = [&](const char* name) {
        uint32_t count = 0u;
        const auto* nodes = inlay_surface_nodes(surface, &count);
        return find_surface_eid(nodes, count, view.id, name);
    };
    const auto bounds = [&](const char* name) { return etch_element_bounds(eid(name)); };
    const auto state_has = [&](const char* fragment) {
        const auto state = inlay_surface_state_json(surface);
        return state.chars && std::strstr(state.chars, fragment);
    };
    const auto touch = [&](Uint32 type, float x, float y) {
        SDL_Event event{};
        event.type = type;
        event.tfinger.touchID = 3u;
        event.tfinger.fingerID = 4u;
        event.tfinger.x = x / static_cast<float>(frame.viewport_w);
        event.tfinger.y = y / static_cast<float>(frame.viewport_h);
        event.tfinger.pressure = 1.f;
        etch_process_event(ctx, &event);
    };
    const auto back = [&] {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.key = SDLK_AC_BACK;
        etch_process_event(ctx, &event);
        return step();
    };
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_DESKTOP);
    ok &= check(load(ETCH_STR_LIT(R"JS(
export function render(s) {
  return <Col cls="w-full">
    <Col id="top" cls="pt-safe"><Box id="topChild" width={10} height={10}/></Col>
    <Col id="bottom" cls="pb-safe"><Box width={10} height={10}/></Col>
    <Col id="all" cls="p-safe"><Box id="allChild" width={10} height={10}/></Col>
    <Col id="keyboard" cls="pb-keyboard"><Box width={10} height={10}/></Col>
    <Box id="margin" cls="mb-keyboard" width={10} height={10}/>
    <SafeArea id="safe" edges="top bottom" keyboard><Box id="safeChild" width={10} height={10}/></SafeArea>
    <Button id="target" cls="touch-target w-[20px] h-[20px]">A</Button>
    <Button id="fixed" height={28}>B</Button>
    <Input id="email" type="email" capitalization="words" autocorrect={false} hideTouchHandles/>
    <Button id="hold" width={120} height={44}
      cls="bg-[#26364a] hover:bg-[#cc5522] hover:opacity-70 hover:scale-105"
      onLongPress={() => { s.hold = (s.hold || 0) + 1; haptic('medium'); }}>Hold</Button>
  </Col>;
}
)JS")), "mobile layout JSX");
    step();
    const auto before = ticks();
    const auto hold = bounds("hold");
    ok &= check(bounds("target").h < 44.f, "touch-target leaves desktop sizing alone");
    frame.pointer_pos = {hold.x + 15.f, hold.y + 14.f};
    for (int i = 0; i < 16; ++i) step();
    ok &= check(!has_rect_prim(ctx, {0.f, 0.f, 390.f, 500.f}, 0xff4a3626u, 0u, false),
                "mouse activates hover color and opacity");
    frame.pointer_pos = etch_frame_desc_default().pointer_pos;
    touch(SDL_EVENT_FINGER_DOWN, hold.x + 15.f, hold.y + 14.f);
    step();
    ok &= check(etch_pointer_state(ctx).kind == ETCH_POINTER_TOUCH, "touch pointer modality");
    for (int i = 0; i < 4; ++i) step(0.09f);
    ok &= check(ticks() == before, "touch hover and short hold stay native");
    ok &= check(has_rect_prim(ctx, {0.f, 0.f, 390.f, 500.f}, 0xff4a3626u, 0u, false),
                "hover color and opacity remain inactive during the touch hold");
    step(0.10f);
    ok &= check(state_has("\"hold\":1") && ticks() == before + 1u, "onLongPress fires once with haptic");
    touch(SDL_EVENT_FINGER_UP, hold.x + 15.f, hold.y + 14.f);
    step();
    for (int i = 0; i < 16; ++i) step();
    ok &= check(has_rect_prim(ctx, {0.f, 0.f, 390.f, 500.f}, 0xff4a3626u, 0u, false),
                "touch suppresses hover, opacity and scale");
    const auto before_insets = ticks();
    const EtchSafeAreaInsets safe{21.f, 9.f, 16.f, 7.f};
    etch_set_window_safe_area_override(ctx, &safe, nullptr);
    etch_set_window_keyboard_insets(ctx, {0.f, 0.f, 43.f, 0.f}, nullptr);
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_TOUCH);
    step();
    step();
    const auto near = [](float a, float b) { return std::fabs(a - b) < 1.f; };
    ok &= check(near(bounds("topChild").y - bounds("top").y, safe.top) &&
                near(bounds("bottom").h, 10.f + safe.bottom), "pt-safe and pb-safe use live insets");
    ok &= check(near(bounds("all").h, 10.f + safe.top + safe.bottom) &&
                near(bounds("allChild").x - bounds("all").x, safe.left) &&
                near(bounds("all").w, 10.f + safe.left + safe.right), "p-safe applies four edges");
    ok &= check(near(bounds("keyboard").h, 53.f) &&
                near(bounds("safe").y - bounds("margin").y - bounds("margin").h, 43.f), "keyboard padding and margin");
    ok &= check(near(bounds("safeChild").y - bounds("safe").y, safe.top) &&
                near(bounds("safeChild").x, bounds("safe").x) && near(bounds("safe").h, 90.f),
                "SafeArea selects edges and adds keyboard inset");
    ok &= check(bounds("target").w >= 43.9f && bounds("target").h >= 43.9f &&
                near(bounds("fixed").h, 28.f) && bounds("email").h >= 43.9f,
                "touch target and Input minima preserve explicit fixed height");
    ok &= check(ticks() == before_insets, "native layout changes run zero JS ticks");

    ok &= check(load(ETCH_STR_LIT(R"JS(
export function render() {
  return <Col cls="w-full">
    <Row>
      <Checkbox id="mark" size="sm" />
      <Switch id="track" size="sm" />
      <Switch id="compact" width={24} height={16} />
      <Switch id="roomy" height={48} />
    </Row>
    <Select id="choose" ariaLabel="Language" size="lg" items={["One", {label:"Two",disabled:true}]} />
    <Slider id="range" ariaLabel="Scale" size="lg" showValue={false} />
  </Col>;
}
)JS")), "density-aware choice rows");
    step();
    const auto large_metrics = etch_control_metrics(ETCH_CONTROL_LARGE, true);
    const auto small_metrics = etch_control_metrics(ETCH_CONTROL_SMALL, true);
    ok &= check(near(bounds("mark").h, small_metrics.height) && near(bounds("mark").w, small_metrics.min_target) &&
                near(bounds("track").h, small_metrics.height) && near(bounds("track").w, small_metrics.min_target) &&
                near(bounds("choose").h, large_metrics.height) && near(bounds("range").h, large_metrics.height),
                "touch density sizes control targets and leaves the slider track compact");
    ok &= check(near(bounds("compact").w, 24.f) && near(bounds("compact").h, 16.f) && near(bounds("roomy").h, 48.f),
                "explicit compact dimensions and tall switch rows stay visible");
    const auto open_id = eid("choose");
    ok &= check(etch_perform_a11y_action(open_id, ETCH_A11Y_ACT_EXPAND, 0, {}, ctx, nullptr), "open Select via public ID");
    for (int i = 0; i < 24; ++i) step();
    EtchA11yNode combo{};
    ok &= check(etch_find_a11y_node(open_id, &combo, ctx, nullptr) && combo.role == ETCH_A11Y_COMBO_BOX &&
                (combo.state_flags & ETCH_A11Y_STATE_EXPANDED), "Select reports expanded on the same ID");
    ok &= check(etch_perform_a11y_action(open_id, ETCH_A11Y_ACT_COLLAPSE, 0, {}, ctx, nullptr), "close Select via public ID");
    for (int i = 0; i < 24; ++i) step();
    ok &= check(etch_find_a11y_node(open_id, &combo, ctx, nullptr) && !(combo.state_flags & ETCH_A11Y_STATE_EXPANDED) &&
                (combo.state_flags & ETCH_A11Y_STATE_FOCUSED), "Select restores focus after accessible dismissal");

    ok &= check(load(ETCH_STR_LIT(R"JS(
const Insets = memo(function Insets() {
  const insets = getSafeArea();
  const keyboard = getKeyboardInset();
  if (useSafeArea().top !== insets.top || useKeyboardInset().bottom !== keyboard.bottom ||
      typeof isMobile() !== 'boolean' || !isTouchDensity()) throw Error('mobile helper');
  useBackHandler(() => { state.hook = (state.hook || 0) + 1; return state.hook < 2; });
  return <Text id="insets">{insets.top + ':' + keyboard.bottom}</Text>;
});
export function render(s) {
  return <Col cls="w-full h-full">
    <Insets/>
    <NavigationStack id="nav" title="Test" activeIndex={s.index ?? 1}
      cls="w-full h-[100px]" onBack={() => { s.index = 0; s.navBack = (s.navBack || 0) + 1; }}>
      <Box id="screen0" cls="w-full h-full"/>
      <Box id="screen1" cls="w-full h-full"/>
    </NavigationStack>
    <BottomTabBar id="bar" value={s.tab || 'one'} onChange={v => { s.tab = v; }}>
      <Tab id="one" value="one" icon="home" badge={2}>First</Tab>
      <Tab id="two" value="two">Second</Tab>
    </BottomTabBar>
    <PullToRefresh id="pull" cls="w-full h-[180px]" threshold={14}
      onRefresh={() => { s.refresh = (s.refresh || 0) + 1; }}>
      <Box cls="w-full h-[400px]"/>
    </PullToRefresh>
    <Sheet open={!s.sheetClosed} side="bottom" onClose={() => { s.sheetClosed = true; }}>
      <Text>Sheet</Text>
    </Sheet>
  </Col>;
}
)JS")), "mobile widgets and hooks JSX");
    step();
    const auto helper_ticks = ticks();
    etch_set_window_keyboard_insets(ctx, {0.f, 0.f, 17.f, 0.f}, nullptr);
    step(); step();
    const auto next_ticks = ticks();
    ok &= check(next_ticks == helper_ticks + 1u, "inset subscription causes exactly one JS tick");
    uint32_t n = 0u;
    const auto* nodes = inlay_surface_nodes(surface, &n);
    const auto* inset_text = find_node_by_id(nodes, n, "insets");
    ok &= check(inset_text && inset_text->text.length == 5u &&
                std::memcmp(inset_text->text.chars, "21:17", 5u) == 0, "mobile inset helpers update values");
    ok &= check(back() && state_has("\"sheetClosed\":true") && !state_has("\"navBack\""),
                "sheet handles back ahead of NavigationStack and hook");
    step();
    ok &= check(back() && state_has("\"navBack\":1") && !state_has("\"hook\""),
                "NavigationStack handles back ahead of hook");
    ok &= check(inlay_surface_set_state_json(surface, ETCH_STR_LIT("{\"index\":1,\"navBack\":1,\"sheetClosed\":true}")),
                "reopen navigation screen for edge swipe");
    for (int i = 0; i < 32; ++i) step();
    const auto nav = bounds("nav");
    touch(SDL_EVENT_FINGER_DOWN, nav.x + 8.f, nav.y + nav.h - 12.f);
    step();
    touch(SDL_EVENT_FINGER_MOTION, nav.x + 112.f, nav.y + nav.h - 12.f);
    step();
    touch(SDL_EVENT_FINGER_UP, nav.x + 112.f, nav.y + nav.h - 12.f);
    step();
    ok &= check(state_has("\"navBack\":2"), "NavigationStack handles right swipe from the screen edge");
    ok &= check(back() && state_has("\"hook\":1"), "useBackHandler consumes a handled back press");
    ok &= check(!back() && state_has("\"hook\":2"), "useBackHandler can leave back unconsumed");

    for (int i = 0; i < 30; ++i) step();
    const auto tab = bounds("two");
    const auto bar = bounds("bar");
    ok &= check(tab.w >= 47.9f && tab.h >= 47.9f && bar.y + bar.h - tab.y - tab.h >= safe.bottom,
                "BottomTabBar has safe bottom spacing and 48 px targets");
    touch(SDL_EVENT_FINGER_DOWN, tab.x + tab.w * 0.5f, tab.y + tab.h * 0.5f);
    step();
    touch(SDL_EVENT_FINGER_UP, tab.x + tab.w * 0.5f, tab.y + tab.h * 0.5f);
    step();
    ok &= check(state_has("\"tab\":\"two\""), "BottomTabBar selects the tab value on touch release");

    const auto pull = bounds("pull");
    const auto pull_ticks = ticks();
    touch(SDL_EVENT_FINGER_DOWN, pull.x + 40.f, pull.y + 25.f);
    step();
    touch(SDL_EVENT_FINGER_MOTION, pull.x + 40.f, pull.y + 105.f);
    step();
    ok &= check(ticks() == pull_ticks, "overscroll progress stays native");
    touch(SDL_EVENT_FINGER_UP, pull.x + 40.f, pull.y + 105.f);
    step();
    for (int i = 0; i < 20; ++i) step();
    ok &= check(ticks() == pull_ticks + 1u && state_has("\"refresh\":1"),
                "PullToRefresh dispatches once on release and settles natively");

    ok &= check(load(ETCH_STR_LIT(R"JS(
export function render(s) {
  useBackHandler(() => { s.fallback = true; });
  return <Col cls="w-full h-full">
    <Select open={!!s.dialogClosed && !s.selectClosed} onOpenChange={v => { s.selectClosed = !v; }}>
      <Option value="one">First</Option>
    </Select>
    <Popover open={!!s.selectClosed && !s.popoverClosed} onClose={() => { s.popoverClosed = true; }}>
      <Text>Popover</Text>
    </Popover>
    <Dialog headless open={!s.dialogClosed} onClose={() => { s.dialogClosed = true; }} width={200}>
      <Text>Dialog</Text>
    </Dialog>
  </Col>;
}
)JS")), "controlled overlay back routing");
    step(); step();
    ok &= check(back() && state_has("\"dialogClosed\":true") && !state_has("\"fallback\""),
                "headless Dialog consumes system back");
    for (int i = 0; i < 32; ++i) step();
    ok &= check(back() && state_has("\"selectClosed\":true") && !state_has("\"fallback\""),
                "controlled Select consumes system back");
    step(); step();
    ok &= check(back() && state_has("\"popoverClosed\":true") && !state_has("\"fallback\""),
                "Popover consumes system back");

    const uint32_t dts_size = inlay_surface_export_dts(surface, nullptr, 0u);
    auto* dts = static_cast<char*>(std::malloc(size_t(dts_size) + 1u));
    ok &= check(dts && inlay_surface_export_dts(surface, dts, dts_size + 1u) == dts_size &&
                std::strstr(dts, "function useBackHandler") && std::strstr(dts, "function useKeyboardInset") &&
                std::strstr(dts, "SafeArea: SafeAreaProps") && std::strstr(dts, "BottomTabBar: BottomTabBarProps") &&
                std::strstr(dts, "inputKind?: InputKind"), "mobile types are exported");
    std::free(dts);

    etch_set_window_safe_area_override(ctx, nullptr, nullptr);
    etch_set_window_keyboard_insets(ctx, {}, nullptr);
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_AUTO);
    SDL_Event mouse{};
    mouse.type = SDL_EVENT_MOUSE_MOTION;
    mouse.motion.x = -1.f;
    mouse.motion.y = -1.f;
    etch_process_event(ctx, &mouse);
    inlay_surface_destroy(surface);
    return ok;
}
} // namespace
static bool test_i18n_rtl_json_fonts_a11y(EtchContext *ctx) {
    bool ok = true;
    EtchFrameDesc frame = etch_frame_desc_default();
    frame.viewport_w = 800;
    frame.viewport_h = 600;
    InlaySurfaceViewDesc view = inlay_surface_view_desc_default();
    view.id = etch_id("i18n-tier1b-view");
    view.width_px = 800.f;
    view.height_px = 600.f;

    uint32_t last_focused = 0u;
    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        last_focused = etch_focused_id();
        etch_end_frame(ctx);
    };

    auto a11y_has_label = [&](const char *expected) -> bool {
        const uint32_t cnt = etch_a11y_node_count(ctx, nullptr);
        for (uint32_t i = 0u; i < cnt; ++i) {
            EtchA11yNode an = {};
            if (etch_get_a11y_node(i, &an, ctx, nullptr)) {
                if (str_eq(an.label, expected) || str_eq(an.value_text, expected)) return true;
            }
        }
        return false;
    };

    // Reset context locale/direction cleanly before & after test
    etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
    etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);

    // 1. First-class .json modules, malformed .json rejection, nested i18n, BCP-47 fallback, plurals, formatters, memo & zero idle JS ticks
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "i18n surface create");
        if (s) {
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/en.json"), ETCH_STR_LIT(
                "{\"nav\":{\"home\":\"Home\",\"onlyEn\":\"English Only\"},"
                "\"greet\":\"Hi {name}!\","
                "\"files_one\":\"{count} file\",\"files_other\":\"{count} files\"}")),
                "register locales/en.json");
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/zh.json"), ETCH_STR_LIT(
                "{\"nav\":{\"home\":\"ZH_HOME\"},\"files_other\":\"{count} ZH_FILES\"}")),
                "register locales/zh.json");
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/zh-Hant.json"), ETCH_STR_LIT(
                "{\"nav\":{\"home\":\"ZH_HANT_HOME\"}}")),
                "register locales/zh-Hant.json");
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/ru.json"), ETCH_STR_LIT(
                "{\"files_one\":\"{count} RU1\",\"files_few\":\"{count} RU2\",\"files_many\":\"{count} RU5\"}")),
                "register locales/ru.json");
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/ar.json"), ETCH_STR_LIT(
                "{\"files_zero\":\"AR0\",\"files_one\":\"AR1\",\"files_two\":\"AR2\",\"files_few\":\"AR3\",\"files_many\":\"AR11\",\"files_other\":\"AR100\"}")),
                "register locales/ar.json");
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("locales/bad.json"), ETCH_STR_LIT(
                "{ \"boom\": (function(){ return 1; })() }")),
                "register malformed locales/bad.json");

            // Malformed .json import MUST fail safely
            ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT(
                "import bad from './locales/bad.json'; export function render(){ return <Text>{String(bad)}</Text>; }")),
                "malformed .json module rejected safely");

            static const char kI18nScript[] = R"TSX(
import en from './locales/en.json';
import zh from './locales/zh';
import zhHant from './locales/zh-Hant.json';
import ru from './locales/ru.json';
import ar from './locales/ar.json';

registerMessages('en', en);
registerMessages('zh', zh);
registerMessages('zh-Hant', zhHant);
registerMessages('ru', ru);
registerMessages('ar', ar);
setFallbackLocale('en');

const MemoLabel = memo(() => (
  <Text id="memo_home">{useLocale() + ':' + t('nav.home')}</Text>
));

export function render() {
  const prefs = useSystemPreferences();
  const dir = useLayoutDirection();
  const scale = useTextScale();
  const numDec = formatNumber(1234567.89, { locale: 'en-US' });
  const numCur = formatNumber(1234.5, { locale: 'en-US', style: 'currency', currency: 'USD' });
  const numPct = formatNumber(0.425, { locale: 'en-US', style: 'percent', minimumFractionDigits: 1, maximumFractionDigits: 1 });
  const dtStr = formatDate(new Date(1736951400000), { locale: 'en-US', dateStyle: 'medium', utc: true });
  return (
    <Col gap={4}>
      <MemoLabel />
      <Text id="t_only_en">{t('nav.onlyEn')}</Text>
      <Text id="t_missing">{t('missing.key')}</Text>
      <Text id="t_greet">{t('greet', { name: 'Inlay' })}</Text>
      <Text id="t_f1">{t('files', { count: 1 })}</Text>
      <Text id="t_f2">{t('files', { count: 2 })}</Text>
      <Text id="t_f5">{t('files', { count: 5 })}</Text>
      <Text id="t_f11">{t('files', { count: 11 })}</Text>
      <Text id="t_f21">{t('files', { count: 21 })}</Text>
      <Text id="t_f0">{t('files', { count: 0 })}</Text>
      <Text id="t_prefs">{prefs.locale + '|' + prefs.layoutDirection + '|' + dir + '|' + String(scale)}</Text>
      <Text id="t_fmt">{numDec + '|' + numCur + '|' + numPct + '|' + dtStr}</Text>
      <Button id="btn_switch" onClick={() => { setLocale('zh-Hant-TW'); setLayoutDirection('rtl'); }}>Switch</Button>
    </Col>
  );
}
)TSX";
            ok &= check(inlay_surface_set_script(s, {kI18nScript, uint32_t(sizeof(kI18nScript) - 1u), true}),
                        "i18n + .json import + formatters script loads");
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto node_str = [&](const char *id) -> EtchStr {
                const auto *n = find_node_by_id(nodes, cnt, id);
                return n ? n->text : EtchStr{};
            };
            ok &= check(str_eq(node_str("memo_home"), "en-US:Home"), "initial en-US memo_home");
            ok &= check(str_eq(node_str("t_greet"), "Hi Inlay!"), "variable interpolation");
            ok &= check(str_eq(node_str("t_f1"), "1 file") && str_eq(node_str("t_f2"), "2 files"), "en plurals");
            ok &= check(str_eq(node_str("t_missing"), "missing.key"), "missing key fallback");
            const EtchStr fmt_s = node_str("t_fmt");
            ok &= check(fmt_s.chars && std::strstr(fmt_s.chars, "1,234,567.89") != nullptr &&
                        std::strstr(fmt_s.chars, "$") != nullptr &&
                        std::strstr(fmt_s.chars, "42.5%") != nullptr &&
                        std::strstr(fmt_s.chars, "2025") != nullptr,
                        "formatNumber (decimal/currency/percent) and formatDate work in JS");

            // Zero QuickJS execution on idle frames!
            const uint64_t ticks_before_idle = inlay_surface_stats(s).js_ticks;
            for (int i = 0; i < 6; ++i) step(s);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_before_idle,
                        "zero QuickJS execution on idle frames when observing prefs/locale");

            // Click button -> JS setLocale('zh-Hant-TW') + setLayoutDirection('rtl') invalidates memo & updates fallback chain!
            const uint32_t sw_eid = find_surface_eid(nodes, cnt, view.id, "btn_switch");
            ok &= check(etch_perform_a11y_action(sw_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "press switch locale/dir button");
            step(s);
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("memo_home"), "zh-Hant-TW:ZH_HANT_HOME"),
                        "memo invalidated on locale switch + BCP-47 fallback zh-Hant-TW -> zh-Hant");
            ok &= check(str_eq(node_str("t_f2"), "2 ZH_FILES"), "BCP-47 fallback zh-Hant-TW -> zh");
            ok &= check(str_eq(node_str("t_only_en"), "English Only"), "BCP-47 fallback zh-Hant-TW -> en");
            ok &= check(str_eq(node_str("t_prefs"), "zh-Hant-TW|rtl|rtl|1"),
                        "useSystemPreferences & useLayoutDirection reflect rtl + zh-Hant-TW");

            // Idle frames after switch stay at 0 JS ticks
            const uint64_t ticks_after_sw = inlay_surface_stats(s).js_ticks;
            for (int i = 0; i < 6; ++i) step(s);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_after_sw,
                        "zero JS ticks on idle frames after locale/dir switch");

            // Host C API locale switch to Russian -> verify Slavic plurals (1/2/5/11/21)
            ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("ru")), "inlay_surface_set_locale('ru')");
            ok &= check(str_eq(inlay_surface_locale(s), "ru"), "inlay_surface_locale returns 'ru'");
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("t_f1"), "1 RU1") && str_eq(node_str("t_f2"), "2 RU2") &&
                        str_eq(node_str("t_f5"), "5 RU5") && str_eq(node_str("t_f11"), "11 RU5") &&
                        str_eq(node_str("t_f21"), "21 RU1"),
                        "Russian CLDR plurals (one/few/many)");

            // Host C API locale switch to Arabic -> verify all 6 Arabic plural forms
            ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("ar")), "inlay_surface_set_locale('ar')");
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("t_f0"), "AR0") && str_eq(node_str("t_f1"), "AR1") &&
                        str_eq(node_str("t_f2"), "AR2") && str_eq(node_str("t_f5"), "AR3") &&
                        str_eq(node_str("t_f11"), "AR11"),
                        "Arabic CLDR plurals (zero/one/two/few/many)");

            // Check .d.ts export includes new globals, props and keeps ambient *.json out of module-mode inlay-env.d.ts
            const uint32_t dts_req = inlay_surface_export_dts(s, nullptr, 0u);
            auto *dts = static_cast<char *>(std::malloc(size_t(dts_req) + 1u));
            const uint32_t dts_n = dts ? inlay_surface_export_dts(s, dts, dts_req + 1u) : 0u;
            ok &= check(dts && dts_n == dts_req && dts_n > 0u &&
                        std::strstr(dts, "declare module \"*.json\"") == nullptr &&
                        std::strstr(dts, "useSystemPreferences") != nullptr &&
                        std::strstr(dts, "registerMessages") != nullptr &&
                        std::strstr(dts, "formatNumber") != nullptr &&
                        std::strstr(dts, "formatDate") != nullptr &&
                        std::strstr(dts, "setUiStrings") != nullptr &&
                        std::strstr(dts, "fontFamily?: string") != nullptr &&
                        std::strstr(dts, "ariaLabel?: string") != nullptr,
                        "inlay_surface_export_dts includes i18n, prefs, fontFamily, aria* without module-mode *.json augmentation");
            std::free(dts);

            inlay_surface_destroy(s);
        }
    }

    // 2. Tailwind rtl:/ltr: + logical utilities (ms-4, ps-3, text-start, border-s-2, rounded-s-md) + local dir="rtl"
    {
        etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
        etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "rtl logical surface create");
        if (s) {
            static const char kRtlScript[] = R"TSX(
export function render() {
  return (
    <Col width={400} height={300}>
      <Box id="log_host" width={300} height={60} cls="ms-4 ps-3 border-s-2 rounded-s-md rtl:bg-accent ltr:bg-elevated">
        <Box id="log_child" width={80} height={24} cls="text-start" />
      </Box>
      <Row id="local_rtl_row" dir="rtl" width={200} height={40} gap={8}>
        <Box id="lr_first" width={60} height={30} />
        <Box id="lr_second" width={60} height={30} />
      </Row>
      <Box id="self_rtl" dir="rtl" width={200} height={40} cls="ms-4 pe-3">
        <Box id="self_rtl_ch" width={40} height={20} />
      </Box>
    </Col>
  );
}
)TSX";
            ok &= check(inlay_surface_set_script(s, {kRtlScript, uint32_t(sizeof(kRtlScript) - 1u), true}),
                        "logical styles & dir script loads");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t host_eid = find_surface_eid(nodes, cnt, view.id, "log_host");
            const uint32_t child_eid = find_surface_eid(nodes, cnt, view.id, "log_child");
            const uint32_t first_eid = find_surface_eid(nodes, cnt, view.id, "lr_first");
            const uint32_t second_eid = find_surface_eid(nodes, cnt, view.id, "lr_second");
            const uint32_t self_rtl_eid = find_surface_eid(nodes, cnt, view.id, "self_rtl");
            const uint32_t self_rtl_ch_eid = find_surface_eid(nodes, cnt, view.id, "self_rtl_ch");

            const EtchRect hb_ltr = etch_element_bounds(host_eid);
            const EtchRect cb_ltr = etch_element_bounds(child_eid);
            const EtchRect fb_local = etch_element_bounds(first_eid);
            const EtchRect sb_local = etch_element_bounds(second_eid);
            const EtchRect srb = etch_element_bounds(self_rtl_eid);
            const EtchRect srcb = etch_element_bounds(self_rtl_ch_eid);
            // In LTR: host starts at x >= 16 (ms-4), child starts at host.x + 12 (ps-3)
            ok &= check(hb_ltr.x >= 15.f && std::fabs((cb_ltr.x - hb_ltr.x) - 12.f) < 1.5f,
                        "LTR ms-4 and ps-3 apply to left edge");
            // Local dir="rtl" row inside LTR page flips visual order (first child to the right of second)
            ok &= check(fb_local.x > sb_local.x + sb_local.w - 1.f,
                        "local dir='rtl' row places first child to right of second child");
            // Element carrying both dir="rtl" and cls="ms-4 pe-3" resolves its own logical cls as RTL
            // (ms-4 -> margin-right so srb.x ~= 0; pe-3 -> padding-left so srcb.x - srb.x ~= 12).
            ok &= check(srb.x < 1.5f && std::fabs((srcb.x - srb.x) - 12.f) < 1.5f,
                        "element with dir='rtl' and cls='ms-4 pe-3' resolves logical cls against own dir");

            // Switch global layout direction to RTL -> cls_cache invalidates & ms-4/ps-3 flip to right edge!
            etch_set_layout_direction(ctx, ETCH_LAYOUT_RTL);
            step(s);
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t host_eid_rtl = find_surface_eid(nodes, cnt, view.id, "log_host");
            const uint32_t child_eid_rtl = find_surface_eid(nodes, cnt, view.id, "log_child");
            const EtchRect hb_rtl = etch_element_bounds(host_eid_rtl);
            const EtchRect cb_rtl = etch_element_bounds(child_eid_rtl);
            const float right_inset_rtl = (hb_rtl.x + hb_rtl.w) - (cb_rtl.x + cb_rtl.w);
            // In RTL: ms-4 moves to right margin (host.x near 0 or right-aligned), ps-3 moves to right padding (12px)
            ok &= check(std::fabs(right_inset_rtl - 12.f) < 1.5f &&
                        std::fabs((cb_rtl.x - hb_rtl.x) - 12.f) > 5.f,
                        "RTL switch flips ps-3 padding from left edge to right edge");
            inlay_surface_destroy(s);
        }
        etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
    }

    // 3. Custom fontFamily registration + JSX ariaLabel/ariaDescription/role/lang + setUiStrings
    {
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "fontFamily/a11y/uiStrings surface create");
        if (s) {
            ok &= check(inlay_surface_register_font(s, ETCH_STR_LIT("BrandMono"), uint16_t(ETCH_FONT_MONO)),
                        "inlay_surface_register_font('BrandMono', MONO)");
            static const char kCraftScript[] = R"TSX(
setUiStrings({
  copy: 'Copier',
  copied: 'Copie',
  selectPlaceholder: 'Choisir...',
  menuLabel: 'Options',
  backLabel: 'Retour',
  fieldRequired: 'Champ requis',
  closeLabel: 'Fermer'
});
export function render() {
  return (
    <Col width={600} height={500} gap={8}>
      <Row gap={8}>
        <Box id="wrap_sans"><Text wrap={false} fontFamily="sans">iiiiii</Text></Box>
        <Box id="wrap_brand"><Text wrap={false} fontFamily="BrandMono">iiiiii</Text></Box>
      </Row>
      <Box id="nav_region" role="navigation" ariaLabel="Primary Navigation" ariaDescription="Top links" width={200} height={32}>
        <Button id="btn_close" aria-label="Close panel">X</Button>
      </Box>
      <Select id="loc_sel" width={160}>
        <Option value="a" label="Alpha" />
      </Select>
      <Menu id="loc_menu" items={['One']} />
      <NavigationStack id="loc_nav" activeIndex={1} title="Detail" onBack={() => {}}>
        <Box width={100} height={24} />
        <Box width={100} height={24} />
      </NavigationStack>
      <Doc id="loc_doc" width={360} height={110} markdown={"```c\nint x = 1;\n```\n"} />
      <Form id="loc_form">
        <Input id="req_inp" name="email" required value="" width={180} />
        <Button id="sub_btn" type="submit">Send</Button>
      </Form>
    </Col>
  );
}
)TSX";
            ok &= check(inlay_surface_set_script(s, {kCraftScript, uint32_t(sizeof(kCraftScript) - 1u), true}),
                        "fontFamily + aria-* + setUiStrings script loads");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);

            // Custom fontFamily behavioral check: "iiiiii" in BrandMono (mono) is strictly wider than in sans
            const uint32_t sans_eid = find_surface_eid(nodes, cnt, view.id, "wrap_sans");
            const uint32_t brand_eid = find_surface_eid(nodes, cnt, view.id, "wrap_brand");
            const EtchRect sb = etch_element_bounds(sans_eid);
            const EtchRect bb = etch_element_bounds(brand_eid);
            ok &= check(sb.w > 0.f && bb.w > sb.w + 4.f,
                        "fontFamily='BrandMono' resolves to registered monospace font (wider than sans)");

            // JSX ariaLabel + role="navigation" + ariaDescription observable in Etch A11y tree
            const uint32_t nav_eid = find_surface_eid(nodes, cnt, view.id, "nav_region");
            const uint32_t close_eid = find_surface_eid(nodes, cnt, view.id, "btn_close");
            EtchA11yNode nav_node = {};
            EtchA11yNode close_node = {};
            ok &= check(etch_find_a11y_node(nav_eid, &nav_node, ctx, nullptr) &&
                        nav_node.role == ETCH_A11Y_REGION &&
                        str_eq(nav_node.label, "Primary Navigation") &&
                        str_eq(nav_node.value_text, "Top links"),
                        "ariaLabel + role='navigation' + ariaDescription observable in Etch A11y tree");
            ok &= check(etch_find_a11y_node(close_eid, &close_node, ctx, nullptr) &&
                        close_node.role == ETCH_A11Y_BUTTON &&
                        str_eq(close_node.label, "Close panel"),
                        "aria-label on Button overrides A11y label");

            // setUiStrings localized built-in widget strings ("Copier", "Choisir...", "Options", "Retour")
            ok &= check(a11y_has_label("Copier") && !a11y_has_label("Copy"),
                        "setUiStrings replaces Doc code-block Copy button with Copier");
            ok &= check(a11y_has_label("Choisir...") && !a11y_has_label("Select..."),
                        "setUiStrings replaces Select placeholder with Choisir...");
            ok &= check(a11y_has_label("Options"),
                        "setUiStrings replaces Menu default label with Options");
            ok &= check(a11y_has_label("Retour") && !a11y_has_label("Back"),
                        "setUiStrings replaces NavigationStack Back button with Retour");

            // Submit required form -> shows localized "Champ requis" instead of "This field is required"
            const uint32_t sub_eid = find_surface_eid(nodes, cnt, view.id, "sub_btn");
            ok &= check(etch_perform_a11y_action(sub_eid, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr),
                        "submit empty required form");
            step(s);
            step(s);
            ok &= check(a11y_has_label("Champ requis") && !a11y_has_label("This field is required"),
                        "setUiStrings replaces required form validation message with Champ requis");

            inlay_surface_destroy(s);
        }
    }

    // 4. Tier 1B audit regressions: JSON __proto__, HMR deleted key eviction, formatDate range,
    //    default-locale memo tracking, no-op setLocale/setLayoutDirection, memo direction + ARIA rebase,
    //    dir="auto" inheritance, aria-description without aria-label, late fontFamily registration.
    {
        etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
        etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
        auto *s = inlay_surface_create(ctx, nullptr);
        ok &= check(s != nullptr, "Tier 1B audit regression surface create");
        if (s) {
            // Host C-API catalog entry must survive HMR reload while deleted script JSON keys disappear
            ok &= check(inlay_surface_load_locale_json(s, ETCH_STR_LIT("en"),
                            ETCH_STR_LIT("{\"host_keep\":\"HOST_OK\"}")),
                        "host C-API load_locale_json");
            static const char kProtoJson[] =
                "{\"__proto__\":{\"polluted\":1},\"__proto__\":{\"ok\":2},\"normal\":3}";
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("proto.json"),
                            {kProtoJson, uint32_t(sizeof(kProtoJson) - 1u), true}),
                        "register proto.json with duplicate __proto__");
            static const char kLocV1[] = "{\"keep\":\"V1_KEEP\",\"gone\":\"V1_GONE\"}";
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("loc.json"),
                            {kLocV1, uint32_t(sizeof(kLocV1) - 1u), true}),
                        "register loc.json v1");
            static const char kAuditScript[] = R"TSX(
import protoData from './proto.json';
import locData from './loc.json';
registerMessages('en', locData);
const FmtMemo = memo(function FmtMemo({ tick }: { tick: number }) {
  return (
    <Col>
      <Text id="memo_num">{formatNumber(1234.5)}</Text>
      <Text id="memo_dt">{formatDate(1736951400000, { dateStyle: 'short', utc: true })}</Text>
      <Box id="memo_dir" width={200} height={32} cls="ps-4" ariaLabel="MemoLabel" ariaDescription="MemoDesc">
        <Box id="memo_dir_ch" width={40} height={16} />
      </Box>
    </Col>
  );
});
export function render(state: any) {
  // Repeated no-op calls must not cause idle render loops
  setLocale(getLocale());
  setLayoutDirection(getLayoutDirection());
  const protoOk = Object.getPrototypeOf(protoData) === Object.prototype &&
                  Object.prototype.hasOwnProperty.call(protoData, '__proto__') &&
                  (protoData as any)['__proto__'].ok === 2 &&
                  (protoData as any).polluted === undefined &&
                  (protoData as any).normal === 3;
  const badDt = formatDate(1e20) === '' && formatDate(-1e20) === '';
  const padText = state && state.pad ? 'SHIFT_TEXT_OFFSET_LONGER_STRING_FOR_MEMO_REBASE' : 'S';
  return (
    <Col width={600} height={500}>
      <Text id="pad_t">{padText}</Text>
      <Text id="proto_ok">{protoOk ? 'PROTO_OK' : 'PROTO_BAD'}</Text>
      <Text id="bad_dt">{badDt ? 'DT_SAFE' : 'DT_BAD'}</Text>
      <Text id="k_host">{t('host_keep')}</Text>
      <Text id="k_keep">{t('keep')}</Text>
      <Text id="k_gone">{t('gone')}</Text>
      <FmtMemo tick={0} />
      <Box id="outer_rtl" dir="rtl" width={200} height={40}>
        <Row id="auto_child" dir="auto" width={200} height={40} cls="ps-4">
          <Box id="auto_first" width={40} height={16} />
          <Box id="auto_second" width={40} height={16} />
        </Row>
      </Box>
      <Input id="desc_only_ph" value="hello" placeholder="Email" ariaDescription="Work address" width={180} />
      <Input id="desc_only_bare" value="world" ariaDescription="Just hint" width={180} />
      <Row gap={4}>
        <Box id="late_sans"><Text wrap={false} fontFamily="sans">iiiiii</Text></Box>
        <Box id="late_mono"><Text wrap={false} fontFamily="LateMono">iiiiii</Text></Box>
      </Row>
    </Col>
  );
}
)TSX";
            ok &= check(inlay_surface_set_script(s, {kAuditScript, uint32_t(sizeof(kAuditScript) - 1u), true}),
                        "Tier 1B audit script loads");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            auto node_str = [&](const char *id_str) -> EtchStr {
                const uint32_t nid = etch_id(id_str);
                for (uint32_t i = 0u; i < cnt; ++i) {
                    if (nodes[i].id == nid) return nodes[i].text;
                }
                return {};
            };
            ok &= check(str_eq(node_str("proto_ok"), "PROTO_OK"),
                        ".json C module preserves own __proto__ property without prototype pollution");
            ok &= check(str_eq(node_str("bad_dt"), "DT_SAFE"),
                        "formatDate(+-1e20) returns empty string safely without int64 UB");
            ok &= check(str_eq(node_str("k_host"), "HOST_OK") &&
                        str_eq(node_str("k_keep"), "V1_KEEP") &&
                        str_eq(node_str("k_gone"), "V1_GONE"),
                        "initial host + script locale keys resolve");

            // No-op setLocale/setLayoutDirection inside render must maintain 0 idle JS ticks
            const uint64_t ticks_before = inlay_surface_stats(s).js_ticks;
            step(s);
            step(s);
            ok &= check(inlay_surface_stats(s).js_ticks == ticks_before,
                        "no-op setLocale/setLayoutDirection inside render causes 0 idle JS ticks");

            // dir="auto" inside dir="rtl" inherits parent RTL in both style build (ps-4 -> right, left pad 0) and draw (first to right of second)
            const EtchRect ac_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "auto_child"));
            const EtchRect af_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "auto_first"));
            const EtchRect as_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "auto_second"));
            ok &= check(std::fabs(as_b.x - ac_b.x) < 1.5f && af_b.x > as_b.x + as_b.w - 1.f,
                        "dir='auto' inside dir='rtl' inherits parent RTL for ps-4 and row layout");

            // aria-description without aria-label preserved on Input without clobbering value_text
            EtchA11yNode dph = {}, dbare = {};
            ok &= check(etch_find_a11y_node(find_surface_eid(nodes, cnt, view.id, "desc_only_ph"), &dph, ctx, nullptr) &&
                        str_eq(dph.label, "Email - Work address") && str_eq(dph.value_text, "hello"),
                        "aria-description without aria-label preserves placeholder label and live value");
            ok &= check(etch_find_a11y_node(find_surface_eid(nodes, cnt, view.id, "desc_only_bare"), &dbare, ctx, nullptr) &&
                        str_eq(dbare.label, "Just hint") && str_eq(dbare.value_text, "world"),
                        "aria-description without aria-label or placeholder applies label without clobbering value");

            // Trigger memo replay at a shifted text offset (state.pad = true) -> ARIA slices must rebase cleanly
            ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"pad\":true}")), "shift memo text offset");
            step(s);
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            EtchA11yNode memo_a11y = {};
            ok &= check(etch_find_a11y_node(find_surface_eid(nodes, cnt, view.id, "memo_dir"), &memo_a11y, ctx, nullptr) &&
                        str_eq(memo_a11y.label, "MemoLabel") && str_eq(memo_a11y.value_text, "MemoDesc"),
                        "native memo subtree replay rebases CoreNodeExtra ARIA TextSlice offsets");

            // Flip direction to RTL AFTER a native memo cache hit -> memo must miss & flip ps-4 to right edge
            etch_set_layout_direction(ctx, ETCH_LAYOUT_RTL);
            step(s);
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            const EtchRect md_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "memo_dir"));
            const EtchRect mdc_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "memo_dir_ch"));
            const float memo_right_pad = (md_b.x + md_b.w) - (mdc_b.x + mdc_b.w);
            ok &= check(std::fabs(memo_right_pad - 16.f) < 1.5f && (mdc_b.x - md_b.x) > 20.f,
                        "native memo preserves uses_dir_cls dependency and flips ps-4 on RTL switch");
            etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
            step(s);

            // Default-locale formatNumber/formatDate inside memo updates on host locale switch
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("memo_num"), "1,234.5"), "memo formatNumber defaults to en-US");
            ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("de-DE")), "switch host locale to de-DE");
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("memo_num"), "1.234,5"),
                        "formatNumber inside memo updates when default locale switches to de-DE");
            ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("en-US")), "restore en-US");
            step(s);

            // Late fontFamily registration after script load rebuilds and resolves monospace metrics
            nodes = inlay_surface_nodes(s, &cnt);
            const float before_sans_w = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "late_sans")).w;
            const float before_mono_w = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "late_mono")).w;
            ok &= check(std::fabs(before_mono_w - before_sans_w) < 1.5f,
                        "unregistered LateMono initially falls back to sans");
            ok &= check(inlay_surface_register_font(s, ETCH_STR_LIT("LateMono"), uint16_t(ETCH_FONT_MONO)),
                        "register LateMono after script load");
            step(s);
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            const float after_mono_w = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "late_mono")).w;
            ok &= check(after_mono_w > before_sans_w + 4.f,
                        "late inlay_surface_register_font rebuilds surface and applies monospace font");

            // HMR reload after removing key 'gone' from loc.json must evict 'gone' while preserving host_keep
            static const char kLocV2[] = "{\"keep\":\"V2_KEEP\"}";
            ok &= check(inlay_surface_register_module(s, ETCH_STR_LIT("loc.json"),
                            {kLocV2, uint32_t(sizeof(kLocV2) - 1u), true}),
                        "update loc.json removing key 'gone'");
            ok &= check(inlay_surface_set_script(s, {kAuditScript, uint32_t(sizeof(kAuditScript) - 1u), true}),
                        "HMR reload after removing JSON locale key");
            step(s);
            nodes = inlay_surface_nodes(s, &cnt);
            ok &= check(str_eq(node_str("k_host"), "HOST_OK") &&
                        str_eq(node_str("k_keep"), "V2_KEEP") &&
                        str_eq(node_str("k_gone"), "gone"),
                        "HMR evicts deleted script JSON locale keys while retaining host C-API keys");

            inlay_surface_destroy(s);
        }
    }

    etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
    etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
    etch_set_ui_strings(ctx, nullptr);
    return ok;
}

bool test_tier2b_production_hardening(EtchContext *ctx, const InlaySurfaceDesc &desc, const char *hmr_path) {
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("t2b_view");
    view.width_px = 640.f;
    view.height_px = 480.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640u;
    frame.viewport_h = 480u;
    frame.dt_seconds = 1.f / 60.f;

    uint32_t last_focused = 0u;
    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        last_focused = etch_focused_id();
        etch_end_frame(ctx);
    };
    auto click_pt = [&](InlaySurface *s, float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = false;
        step(s);
        frame.pointer_down = true;
        step(s);
        frame.pointer_down = false;
        step(s);
        step(s);
    };
    auto send_key = [&](InlaySurface *s, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.key = key;
        ev.key.mod = mod;
        etch_process_event(ctx, &ev);
        step(s);
        step(s);
    };
    auto send_text = [&](InlaySurface *s, const char *txt) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.text = txt;
        etch_process_event(ctx, &ev);
        step(s);
        step(s);
    };
    auto touch_ev = [&](uint32_t type, float x, float y, float vw, float vh) {
        SDL_Event ev = {};
        ev.type = type;
        ev.tfinger.touchID = 1;
        ev.tfinger.fingerID = 1;
        ev.tfinger.x = x / vw;
        ev.tfinger.y = y / vh;
        ev.tfinger.pressure = (type == SDL_EVENT_FINGER_UP) ? 0.f : 1.f;
        etch_process_event(ctx, &ev);
    };
    auto a11y_has = [&](const char *needle) {
        const uint32_t n = etch_a11y_node_count(ctx, nullptr);
        for (uint32_t i = 0u; i < n; ++i) {
            EtchA11yNode an = {};
            if (etch_get_a11y_node(i, &an, ctx, nullptr)) {
                if ((an.label.chars && std::strstr(an.label.chars, needle)) ||
                    (an.value_text.chars && std::strstr(an.value_text.chars, needle))) {
                    return true;
                }
            }
        }
        return false;
    };

    // 1. Lazy VNode React core: Ctx.Provider JSX children, ErrorBoundary JSX children, Memo skips descendants, post-layout useEffect
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kReactCore[] = R"JS(
const ThemeCtx = createContext('light');
let memoChildRuns = 0;
let memoGrandRuns = 0;
function GrandChild() { memoGrandRuns++; return <Text id="mc_gc">gc</Text>; }
const MemoPanel = memo(function MemoPanel(p) {
  memoChildRuns++;
  return <Col><Text>{p.label}</Text><GrandChild /></Col>;
});
function CtxReader({ id }) {
  const v = useContext(ThemeCtx);
  return <Text id={id}>{v}</Text>;
}
function Buggy() {
  if (!state.fixed) throw new Error('boom_child_render');
  return <Text id="eb_ok">RECOVERED</Text>;
}
function EffectBox() {
  useEffect(() => {
    const r = measureElement('fx_box');
    state.fxW = r ? Math.round(r.w) : -1;
  }, []);
  return <Box id="fx_box" width={184} height={24}><Text>fx</Text></Box>;
}
function Stats() {
  return <Text id="m_stats">{memoChildRuns + ':' + memoGrandRuns}</Text>;
}
export function render(st) {
  return (
    <Col gap={4}>
      <CtxReader id="ctx_out" />
      <ThemeCtx.Provider value="dark">
        <CtxReader id="ctx_in" />
        <ThemeCtx.Provider value="ocean">
          <CtxReader id="ctx_nested" />
        </ThemeCtx.Provider>
        <CtxReader id="ctx_after" />
      </ThemeCtx.Provider>
      <ErrorBoundary
        resetKey={st.ebReset || 0}
        fallback={(err, retry) => (
          <Button id="eb_retry" onClick={() => { state.fixed = true; retry(); }}>
            {'ERR:' + (err && err.message ? err.message : String(err))}
          </Button>
        )}
      >
        <Buggy />
      </ErrorBoundary>
      <MemoPanel label="static" />
      <Button id="bump_btn" onClick={() => { state.n = (state.n || 0) + 1; }}>Bump</Button>
      <EffectBox />
      <Stats />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kReactCore, uint32_t(sizeof(kReactCore) - 1u), true}),
                    "T2B lazy VNode React core script loads");
        step(s);
        step(s);
        step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        auto str_eq = [](EtchStr a, const char *lit) -> bool {
            const size_t n = std::strlen(lit);
            return a.chars && a.length == n && std::memcmp(a.chars, lit, n) == 0;
        };
        auto str_has = [](EtchStr a, const char *needle) -> bool {
            const size_t n = std::strlen(needle);
            if (!a.chars || n == 0u || a.length < n) return false;
            for (uint32_t i = 0u; i + n <= a.length; ++i) {
                if (std::memcmp(a.chars + i, needle, n) == 0) return true;
            }
            return false;
        };
        auto node_txt_eq = [&](const char *id_str, const char *lit) -> bool {
            const auto *n = find_node_by_id(nodes, cnt, id_str);
            return n && str_eq(n->text, lit);
        };
        auto node_or_child_has = [&](const char *id_str, const char *needle) -> bool {
            const auto *n = find_node_by_id(nodes, cnt, id_str);
            if (!n) return false;
            if (str_has(n->text, needle)) return true;
            for (uint32_t ch = n->first_child; ch != UINT32_MAX && ch < cnt; ch = nodes[ch].next_sibling) {
                if (str_has(nodes[ch].text, needle)) return true;
            }
            return false;
        };
        ok &= check(node_txt_eq("ctx_out", "light") &&
                    node_txt_eq("ctx_in", "dark") &&
                    node_txt_eq("ctx_nested", "ocean") &&
                    node_txt_eq("ctx_after", "dark"),
                    "T2B <Ctx.Provider value=...><Child /></Ctx.Provider> works top-down with nesting");
        ok &= check(node_or_child_has("eb_retry", "boom_child_render"),
                    "T2B <ErrorBoundary><Buggy /></ErrorBoundary> catches direct JSX child render throw");
        const EtchStr fx_json = inlay_surface_state_json(s);
        ok &= check(fx_json.chars && std::strstr(fx_json.chars, "\"fxW\":184") != nullptr,
                    "T2B post-layout useEffect observes real laid-out measureElement width (184px)");

        // Click Bump -> parent re-renders, MemoPanel AND GrandChild both stay at 1 run!
        const auto bump_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "bump_btn"));
        click_pt(s, bump_b.x + bump_b.w * 0.5f, bump_b.y + bump_b.h * 0.5f);
        nodes = inlay_surface_nodes(s, &cnt);
        ok &= check(node_txt_eq("m_stats", "1:1"),
                    "T2B memo(Comp) skips both Comp and nested GrandChild on unchanged props");

        // Click ErrorBoundary retry -> recovers and renders RECOVERED
        const auto retry_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "eb_retry"));
        click_pt(s, retry_b.x + retry_b.w * 0.5f, retry_b.y + retry_b.h * 0.5f);
        nodes = inlay_surface_nodes(s, &cnt);
        ok &= check(node_txt_eq("eb_ok", "RECOVERED"),
                    "T2B <ErrorBoundary> retry() recovers cleanly");
        inlay_surface_destroy(s);
    }

    // 1b. useReducer survives HMR reload
    if (hmr_path && hmr_path[0]) {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kRedV1[] = R"JS(
function Counter() {
  const [n, dispatch] = useReducer((acc, d) => acc + d, 10);
  return <Row><Text id="red_val">{'V1:' + n}</Text><Button id="red_inc" onClick={() => dispatch(5)}>+5</Button></Row>;
}
export function render() { return <Counter />; }
)JS";
        static const char kRedV2[] = R"JS(
function Counter() {
  const [n, dispatch] = useReducer((acc, d) => acc + d, 10);
  return <Row><Text id="red_val">{'V2_hmr:' + n}</Text><Button id="red_inc" onClick={() => dispatch(5)}>+5</Button></Row>;
}
export function render() { return <Counter />; }
)JS";
        ok &= check(write_file(hmr_path, kRedV1) && inlay_surface_enable_hmr(s, hmr_path),
                    "T2B useReducer HMR V1 loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto inc_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "red_inc"));
        click_pt(s, inc_b.x + inc_b.w * 0.5f, inc_b.y + inc_b.h * 0.5f);
        ok &= check(write_file(hmr_path, kRedV2) && inlay_surface_poll_hmr(s),
                    "T2B useReducer HMR V2 reloads");
        nodes = inlay_surface_nodes(s, &cnt);
        const auto *rv = find_node_by_id(nodes, cnt, "red_val");
        ok &= check(rv && rv->text.chars && rv->text.length == 9u &&
                    std::memcmp(rv->text.chars, "V2_hmr:15", 9u) == 0,
                    "T2B useReducer preserves state across HMR reload (10+5=15)");
        inlay_surface_destroy(s);
    }

    // 2. JS Runtime Hardening: error isolation, WHATWG timers, OS CSPRNG crypto, TS stripper, strict .d.ts, host localStorage
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kErrIso[] = R"JS(
setTimeout((a, b) => { state.t1 = a + ':' + b; }, undefined, 'hi', 42);
setTimeout(() => { state.t2 = 'neg'; }, -25);
const ivId = setInterval((tag) => {
  state.iv = (state.iv || 0) + 1;
  state.ivTag = tag;
  if (state.iv >= 2) clearInterval(ivId);
}, -5, 'tick');
const uuids = new Set();
const uuidRe = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/;
let uuidOk = true;
for (let i = 0; i < 8; i++) {
  const u = crypto.randomUUID();
  if (!uuidRe.test(u)) uuidOk = false;
  uuids.add(u);
}
const bytes = new Uint8Array(32);
const ret = crypto.getRandomValues(bytes);
let anyNonZero = false;
for (let i = 0; i < 32; i++) if (bytes[i] !== 0) anyNonZero = true;
let floatErr = false;
try { crypto.getRandomValues(new Float32Array(4)); } catch (e) { floatErr = (e instanceof TypeError); }
let quotaErr = false;
try { crypto.getRandomValues(new Uint8Array(65537)); } catch (e) { quotaErr = (e instanceof RangeError); }
state.cryptoOk = uuidOk && uuids.size === 8 && ret === bytes && anyNonZero && floatErr && quotaErr;

export function render(st) {
  return (
    <Col gap={6}>
      <Button id="btn_throw" onClick={() => { throw new Error('boom_click_err'); }}>Throw</Button>
      <Button id="btn_rej" onClick={() => { Promise.reject(new Error('boom_async_rej')); }}>Reject</Button>
      <Button id="btn_ok" onClick={() => { state.healthy = (state.healthy || 0) + 1; }}>Healthy</Button>
      <Text id="healthy_txt">{'H:' + (st.healthy || 0)}</Text>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kErrIso, uint32_t(sizeof(kErrIso) - 1u), true}),
                    "T2B runtime hardening script loads");
        for (int i = 0; i < 8; ++i) { SDL_Delay(2); step(s); }
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars &&
                    std::strstr(js.chars, "\"t1\":\"hi:42\"") != nullptr &&
                    std::strstr(js.chars, "\"t2\":\"neg\"") != nullptr &&
                    std::strstr(js.chars, "\"iv\":2") != nullptr &&
                    std::strstr(js.chars, "\"ivTag\":\"tick\"") != nullptr,
                    "T2B WHATWG setTimeout/setInterval forward args and clamp negative/undefined delays");
        ok &= check(js.chars && std::strstr(js.chars, "\"cryptoOk\":true") != nullptr,
                    "T2B OS CSPRNG crypto.randomUUID (v4) and crypto.getRandomValues + TypedArray/quota checks");

        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto tb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "btn_throw"));
        click_pt(s, tb.x + tb.w * 0.5f, tb.y + tb.h * 0.5f);
        const EtchStr err1 = inlay_surface_error(s);
        nodes = inlay_surface_nodes(s, &cnt);
        ok &= check(inlay_surface_stats(s).has_error && err1.chars &&
                    std::strstr(err1.chars, "boom_click_err") != nullptr && cnt > 0u,
                    "T2B event throw surfaces error without clearing live UI tree");

        // Healthy sibling button still works and recovers surface!
        const auto hb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "btn_ok"));
        click_pt(s, hb.x + hb.w * 0.5f, hb.y + hb.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(!inlay_surface_stats(s).has_error && js.chars &&
                    std::strstr(js.chars, "\"healthy\":1") != nullptr,
                    "T2B surface stays interactive and recovers after event throw");

        // Unhandled Promise rejection surfaces real error message and stays interactive!
        nodes = inlay_surface_nodes(s, &cnt);
        const auto rb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "btn_rej"));
        click_pt(s, rb.x + rb.w * 0.5f, rb.y + rb.h * 0.5f);
        const EtchStr err2 = inlay_surface_error(s);
        ok &= check(inlay_surface_stats(s).has_error && err2.chars &&
                    std::strstr(err2.chars, "boom_async_rej") != nullptr,
                    "T2B unhandled Promise rejection surfaces real rejection message");
        nodes = inlay_surface_nodes(s, &cnt);
        const auto hb2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "btn_ok"));
        click_pt(s, hb2.x + hb2.w * 0.5f, hb2.y + hb2.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"healthy\":2") != nullptr,
                    "T2B surface stays interactive after unhandled Promise rejection");

        // Strict .d.ts check
        char dts_buf[65536] = {};
        const uint32_t dts_len = inlay_surface_export_dts(s, dts_buf, sizeof(dts_buf));
        ok &= check(dts_len > 1000u && dts_len < 65536u &&
                    std::strstr(dts_buf, "[key: string]: unknown") == nullptr &&
                    std::strstr(dts_buf, "[elemName: string]: _C") == nullptr &&
                    std::strstr(dts_buf, "getRandomValues<T extends ArrayBufferView>") != nullptr &&
                    std::strstr(dts_buf, "defaultChecked?:") != nullptr &&
                    std::strstr(dts_buf, "searchable?:") != nullptr &&
                    std::strstr(dts_buf, "pattern?:") != nullptr,
                    "T2B strict .d.ts removes index-signature escape hatches and types new APIs under 40KB");

        // TS stripper fixes: abstract class + abstract method, parenthesized as, readonly tuple as, catch (e: unknown)
        static const char kTsStrip[] = R"TS(
abstract class Shape {
  abstract area(): number;
  label(): string { return 'shape'; }
}
class BoxShape extends Shape {
  area(): number { return 21; }
}
const val = (42 as (number | string));
const tup = [1, 'ok'] as readonly [number, string];
let caught = '';
try { throw new Error('typed_catch'); } catch (e: unknown) { caught = (e as Error).message; }
const sh = new BoxShape();
state.tsOk = (sh.area() === 21 && sh.label() === 'shape' && val === 42 && tup[1] === 'ok' && caught === 'typed_catch');
export function render() { return <Text>{String(state.tsOk)}</Text>; }
)TS";
        ok &= check(inlay_surface_set_script(s, {kTsStrip, uint32_t(sizeof(kTsStrip) - 1u), true}),
                    "T2B TS stripper compiles abstract class, as (A|B), as readonly tuple, catch (e: unknown)");
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"tsOk\":true") != nullptr,
                    "T2B TS-stripped runtime behavior matches expected values");
        inlay_surface_destroy(s);
    }

    // 3. Focus trapping & responsive narrow-viewport Modal + Popover focus trap
    {
        auto *s = inlay_surface_create(ctx, &desc);
        view.width_px = 320.f;
        view.height_px = 480.f;
        frame.viewport_w = 320u;
        frame.viewport_h = 480u;
        static const char kOverlayTrap[] = R"JS(
export function render(st) {
  return (
    <Col gap={8} padding={8}>
      <Button id="bg_btn" onClick={() => {}}>Background</Button>
      <Modal id="resp_modal" open={!!st.modalOpen} headless onClose={() => { state.modalOpen = false; }}>
        <Col gap={6} padding={12}>
          <Button id="m_b1" onClick={() => {}}>M1</Button>
          <Button id="m_b2" onClick={() => {}}>M2</Button>
        </Col>
      </Modal>
      <Popover id="trap_pop" open={!!st.popOpen} onClose={() => { state.popOpen = false; }}>
        <Button id="p_b1" onClick={() => {}}>P1</Button>
        <Button id="p_b2" onClick={() => {}}>P2</Button>
      </Popover>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"modalOpen\":true,\"popOpen\":false}")) &&
                    inlay_surface_set_script(s, {kOverlayTrap, uint32_t(sizeof(kOverlayTrap) - 1u), true}),
                    "T2B overlay trap script loads");
        for (int i = 0; i < 12; ++i) step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t bg_id = find_surface_eid(nodes, cnt, view.id, "bg_btn");
        const uint32_t modal_id = find_surface_eid(nodes, cnt, view.id, "resp_modal");
        const uint32_t m1_id = find_surface_eid(nodes, cnt, view.id, "m_b1");
        const uint32_t m2_id = find_surface_eid(nodes, cnt, view.id, "m_b2");
        const EtchRect mb = etch_element_bounds(modal_id);
        ok &= check(mb.w > 100.f && mb.w <= 289.f,
                    "T2B responsive Modal width clamps cleanly inside 320px viewport");
        bool modal_escaped = false;
        bool saw_m1 = false, saw_m2 = false;
        for (int t = 0; t < 6; ++t) {
            send_key(s, SDLK_TAB);
            const uint32_t fid = last_focused;
            if (fid == bg_id) modal_escaped = true;
            if (fid == m1_id) saw_m1 = true;
            if (fid == m2_id) saw_m2 = true;
        }
        ok &= check(!modal_escaped && saw_m1 && saw_m2,
                    "T2B headless Modal traps Tab strictly within modal buttons");

        // Switch to open Popover and verify Tab traps strictly inside Popover
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"modalOpen\":false,\"popOpen\":true}")),
                    "T2B open Popover for focus trap test");
        for (int i = 0; i < 12; ++i) step(s);
        nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t p1_id = find_surface_eid(nodes, cnt, view.id, "p_b1");
        const uint32_t p2_id = find_surface_eid(nodes, cnt, view.id, "p_b2");
        bool pop_escaped = false;
        bool saw_p1 = false, saw_p2 = false;
        for (int t = 0; t < 6; ++t) {
            send_key(s, SDLK_TAB);
            const uint32_t fid = last_focused;
            if (fid == bg_id) pop_escaped = true;
            if (fid == p1_id) saw_p1 = true;
            if (fid == p2_id) saw_p2 = true;
        }
        ok &= check(!pop_escaped && saw_p1 && saw_p2,
                    "T2B Popover traps Tab strictly within popover buttons");
        view.width_px = 640.f;
        frame.viewport_w = 640u;
        inlay_surface_destroy(s);
    }

    // 4. <Form> >64 fields dynamic pool, multi-control, uncontrolled defaultValue/defaultChecked, email/number/url/pattern validation
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kBigForm[] = R"JS(
export function render() {
  const inputs = [];
  for (let i = 0; i < 72; i++) {
    inputs.push(<Input key={'f_' + i} name={'f_' + i} defaultValue={'v' + i} />);
  }
  return (
    <Scroll width={600} height={440}>
      <Form id="big_form" onSubmit={d => { state.bigCount = Object.keys(d).length; state.lastVal = d.f_71; }}>
        <Button id="big_sub" type="submit">Submit72</Button>
        {inputs}
      </Form>
    </Scroll>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kBigForm, uint32_t(sizeof(kBigForm) - 1u), true}),
                    "T2B 72-field Form script loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto sb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "big_sub"));
        click_pt(s, sb.x + sb.w * 0.5f, sb.y + sb.h * 0.5f);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"bigCount\":72") != nullptr &&
                    std::strstr(js.chars, "\"lastVal\":\"v71\"") != nullptr,
                    "T2B <Form> submits >64 fields (72) using dynamic pool");

        static const char kValForm[] = R"JS(
export function render(st) {
  return (
    <Form id="v_form"
      onSubmit={d => {
        state.sub = d;
        state.exactLevels = d.speed === 0.65 && d.level === 0.75;
        state.exactPreset = d.preset === 0.125 && d.unit === 1 / 4096;
      }}
      onInvalid={arr => { state.inv = arr; }}>
      <Input id="i_email" name="email" type="email" defaultValue={st.valid ? 'a@b.co' : 'not-an-email'} required />
      <Input id="i_age" name="age" type="number" defaultValue={st.valid ? '42.5' : 'nan_txt'} required />
      <Input id="i_site" name="site" type="url" defaultValue={st.valid ? 'https://etch.dev' : 'ftp://bad'} required />
      <Input id="i_code" name="code" pattern="^[A-Z]{3}-[0-9]{2}$" defaultValue={st.valid ? 'ABC-12' : 'abc-1'} required />
      <Checkbox id="c_agree" name="agree" defaultChecked={!!st.valid} required label="Agree" />
      <Toggle id="t_notify" name="notify" defaultChecked={true} label="Notify" />
      <Row>
        <Slider id="s_level" name="level" defaultValue={0.75} min={0} max={1} step={0.1} />
        <Slider name="preset" defaultValue={0.125} step={1 / 4096} />
      </Row>
      <Row>
        <Slider id="s_speed" name="speed" defaultValue={0.6} step={0.05}
          onChange={v => { state.exactSpeed = v === 0.65; }} />
        <Slider name="unit" defaultValue={1 / 4096} step={1 / 4096} />
      </Row>
      <Select id="sel_role" name="role" defaultValue="admin" required>
        <Option value="user">User</Option>
        <Option value="admin">Admin</Option>
      </Select>
      <RadioGroup id="rg_plan" name="plan" defaultValue="pro" orientation="horizontal" required
        items={[{label:'Free',value:'free'},{label:'Pro',value:'pro'}]} />
      <Button id="v_sub" type="submit">Go</Button>
    </Form>
  );
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"valid\":false}")) &&
                    inlay_surface_set_script(s, {kValForm, uint32_t(sizeof(kValForm) - 1u), true}),
                    "T2B validation Form script loads (invalid defaults)");
        step(s); step(s);
        nodes = inlay_surface_nodes(s, &cnt);
        const auto vsb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "v_sub"));
        click_pt(s, vsb.x + vsb.w * 0.5f, vsb.y + vsb.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars &&
                    std::strstr(js.chars, "\"sub\"") == nullptr &&
                    std::strstr(js.chars, "\"email\"") != nullptr &&
                    std::strstr(js.chars, "\"age\"") != nullptr &&
                    std::strstr(js.chars, "\"site\"") != nullptr &&
                    std::strstr(js.chars, "\"code\"") != nullptr &&
                    std::strstr(js.chars, "\"agree\"") != nullptr &&
                    std::strstr(js.chars, "\"notify\"") == nullptr &&
                    std::strstr(js.chars, "\"role\"") == nullptr &&
                    std::strstr(js.chars, "\"plan\"") == nullptr,
                    "T2B <Form> rejects invalid email/number/url/pattern/required checkbox while accepting valid defaults");

        // Fresh surface with valid defaults + test uncontrolled checkbox toggle + radio click
        inlay_surface_destroy(s);
        s = inlay_surface_create(ctx, &desc);
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"valid\":true}")) &&
                    inlay_surface_set_script(s, {kValForm, uint32_t(sizeof(kValForm) - 1u), true}),
                    "T2B validation Form script loads (valid defaults)");
        step(s); step(s);
        nodes = inlay_surface_nodes(s, &cnt);
        // Click uncontrolled RadioGroup first option ("Free") -> mutates uncontrolled value from "pro" to "free"
        const uint32_t rg_eid = find_surface_eid(nodes, cnt, view.id, "rg_plan");
        const uint32_t rg_opt0 = etch_id_index(rg_eid, etch_id("free"));
        const auto rg_b = etch_element_bounds(rg_opt0);
        click_pt(s, rg_b.x + rg_b.w * 0.5f, rg_b.y + rg_b.h * 0.5f);
        const uint32_t speed = find_surface_eid(nodes, cnt, view.id, "s_speed");
        ok &= check(etch_perform_a11y_action(speed, ETCH_A11Y_ACT_INCREMENT, 0, {}, ctx, nullptr),
                    "T2B increment speed by one decimal step");
        step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"exactSpeed\":true"),
                    "T2B Slider onChange receives exactly 0.65 after stepping from 0.6 by 0.05");
        nodes = inlay_surface_nodes(s, &cnt);
        const auto vsb2 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "v_sub"));
        click_pt(s, vsb2.x + vsb2.w * 0.5f, vsb2.y + vsb2.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"exactLevels\":true"),
                    "T2B Form submits the exact 0.65 tick and preserves the off-grid 0.75 default");
        ok &= check(js.chars && std::strstr(js.chars, "\"exactPreset\":true"),
                    "T2B Form preserves an untouched 0.125 preset and the exact 1/4096 step");
        ok &= check(js.chars &&
                    std::strstr(js.chars, "\"email\":\"a@b.co\"") != nullptr &&
                    std::strstr(js.chars, "\"age\":\"42.5\"") != nullptr &&
                    std::strstr(js.chars, "\"site\":\"https://etch.dev\"") != nullptr &&
                    std::strstr(js.chars, "\"code\":\"ABC-12\"") != nullptr &&
                    std::strstr(js.chars, "\"agree\":true") != nullptr &&
                    std::strstr(js.chars, "\"notify\":true") != nullptr &&
                    std::strstr(js.chars, "\"role\":\"admin\"") != nullptr &&
                    std::strstr(js.chars, "\"plan\":\"free\"") != nullptr,
                    "T2B <Form> submits all valid controls including uncontrolled RadioGroup mutation, Checkbox, Toggle, Slider, Select");
        inlay_surface_destroy(s);
    }

    // 5. Searchable <Combobox> filtering, Enter commit, and "No results" empty state
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kCombo[] = R"JS(
export function render(st) {
  return (
    <Col padding={12}>
      <Combobox id="s_cmb" placeholder="Fruit..." onChange={v => { state.fruit = v; }}>
        <Option value="apple">Apple</Option>
        <Option value="banana">Banana</Option>
        <Option value="apricot">Apricot</Option>
      </Combobox>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kCombo, uint32_t(sizeof(kCombo) - 1u), true}),
                    "T2B searchable Combobox script loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t cmb_id = find_surface_eid(nodes, cnt, view.id, "s_cmb");
        const auto cb = etch_element_bounds(cmb_id);
        click_pt(s, cb.x + cb.w * 0.5f, cb.y + cb.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        const uint32_t pop_id = etch_id_index(cmb_id, 0x5E02u);
        const uint32_t flt_id = etch_id_index(pop_id, 0x5E04u);
        ok &= check(last_focused == flt_id,
                    "T2B opening searchable Combobox auto-focuses filter input");
        send_text(s, "ban");
        send_key(s, SDLK_RETURN);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"fruit\":\"banana\"") != nullptr,
                    "T2B searchable Combobox filters to 'Banana' and Enter commits 'banana'");

        // Re-open and type non-matching query -> shows localized "No results"
        click_pt(s, cb.x + cb.w * 0.5f, cb.y + cb.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        send_text(s, "zzz");
        ok &= check(a11y_has("No results"),
                    "T2B searchable Combobox displays 'No results' when filter matches 0 items");
        inlay_surface_destroy(s);
    }

    // 6. <ColorPicker>: persistent Hue across #000000, editable hex input, keyboard arrows
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kCp[] = R"JS(
export function render(st) {
  return <Col padding={12}><ColorPicker id="cp1" value={st.col || '#00FF00'} onChange={c => { state.col = c; }} /></Col>;
}
)JS";
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"col\":\"#00FF00\"}")) &&
                    inlay_surface_set_script(s, {kCp, uint32_t(sizeof(kCp) - 1u), true}),
                    "T2B ColorPicker script loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t cp_id = find_surface_eid(nodes, cnt, view.id, "cp1");
        const uint32_t sv_id = etch_id_index(cp_id, 0xC001u);
        const uint32_t hue_id = etch_id_index(cp_id, 0xC002u);
        const uint32_t hex_id = etch_id_index(cp_id, 0xC003u);

        // Transition controlled value to #000000 (achromatic black), then raise V via ArrowUp on SV pad!
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"col\":\"#000000\"}")),
                    "T2B ColorPicker set value to #000000");
        step(s); step(s);
        const auto sv_b = etch_element_bounds(sv_id);
        click_pt(s, sv_b.x + sv_b.w * 0.9f, sv_b.y + sv_b.h * 0.99f); // focuses sv pad at bottom (S~0.9, V~0)
        // Now focus SV pad and press ArrowUp twice -> V increases while green Hue (120°) is preserved!
        (void)etch_perform_a11y_action(sv_id, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr);
        step(s);
        send_key(s, SDLK_UP);
        send_key(s, SDLK_UP);
        send_key(s, SDLK_RIGHT);
        EtchStr js = inlay_surface_state_json(s);
        auto hex2 = [](const char *p) noexcept -> unsigned {
            auto d = [](char c) noexcept -> unsigned {
                if (c >= '0' && c <= '9') return unsigned(c - '0');
                if (c >= 'A' && c <= 'F') return unsigned(c - 'A' + 10);
                if (c >= 'a' && c <= 'f') return unsigned(c - 'a' + 10);
                return 0u;
            };
            return (d(p[0]) << 4) | d(p[1]);
        };
        unsigned r = 0u, g = 0u, b = 0u;
        const char *hp = js.chars ? std::strstr(js.chars, "\"col\":\"#") : nullptr;
        if (hp && std::strlen(hp) >= 14u) {
            r = hex2(hp + 8);
            g = hex2(hp + 10);
            b = hex2(hp + 12);
        }
        ok &= check(hp != nullptr && g > r && g > b && g > 0u,
                    "T2B ColorPicker preserves green Hue across #000000 and SV keyboard ArrowUp");

        // Editable hex input: focus hex_id, select all, type "#0000FF", Enter -> emits "#0000FF"
        const auto hex_b = etch_element_bounds(hex_id);
        click_pt(s, hex_b.x + hex_b.w * 0.5f, hex_b.y + hex_b.h * 0.5f);
        send_key(s, SDLK_A, SDL_KMOD_CTRL);
        send_text(s, "#0000FF");
        send_key(s, SDLK_RETURN);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"col\":\"#0000FF\"") != nullptr,
                    "T2B ColorPicker editable hex input commits #0000FF");

        // Hue slider bar keyboard ArrowRight shifts hue away from pure blue #0000FF
        const auto hue_b = etch_element_bounds(hue_id);
        click_pt(s, hue_b.x + hue_b.w * 0.666f, hue_b.y + hue_b.h * 0.5f);
        (void)etch_perform_a11y_action(hue_id, ETCH_A11Y_ACT_FOCUS, 0, {}, ctx, nullptr);
        step(s);
        const EtchStr before_hue = inlay_surface_state_json(s);
        char prev_col[16] = {};
        if (const char *p = before_hue.chars ? std::strstr(before_hue.chars, "\"col\":\"#") : nullptr) {
            std::snprintf(prev_col, sizeof(prev_col), "%.7s", p + 7);
        }
        send_key(s, SDLK_RIGHT);
        send_key(s, SDLK_RIGHT);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && prev_col[0] && std::strstr(js.chars, prev_col) == nullptr,
                    "T2B ColorPicker Hue slider ArrowRight updates color");
        inlay_surface_destroy(s);
    }

    // 7. <NavigationStack>: no safe.top double-pad inside <SafeArea>, prev_screen drawn during swipe, RTL edge swipe
    {
        auto *s = inlay_surface_create(ctx, &desc);
        const EtchSafeAreaInsets safe = {30.f, 0.f, 0.f, 0.f};
        etch_set_window_safe_area_override(ctx, &safe, nullptr);
        static const char kNav[] = R"JS(
export function render(st) {
  return (
    <Col width={360} height={440}>
      <SafeArea edges="top" width={360} height={180}>
        <NavigationStack id="nav_safe" title="Inside" activeIndex={1} width={360} height={150}
          onBack={() => { state.safeBack = (state.safeBack || 0) + 1; }}>
          <Box id="nav_scr0" width={360} height={80}><Text>PrevScreen</Text></Box>
          <Box id="nav_scr1" width={360} height={80}><Text>CurScreen</Text></Box>
        </NavigationStack>
      </SafeArea>
      <NavigationStack id="nav_raw" title="Outside" activeIndex={0} width={360} height={100}>
        <Box width={360} height={40}><Text>Raw</Text></Box>
      </NavigationStack>
      <Box dir="rtl" width={360} height={140}>
        <NavigationStack id="nav_rtl" title="RTL" activeIndex={1} width={360} height={140}
          onBack={() => { state.rtlBack = (state.rtlBack || 0) + 1; }}>
          <Box id="rtl_s0" width={360} height={80}><Text>RTL0</Text></Box>
          <Box id="rtl_s1" width={360} height={80}><Text>RTL1</Text></Box>
        </NavigationStack>
      </Box>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kNav, uint32_t(sizeof(kNav) - 1u), true}),
                    "T2B NavigationStack parity script loads");
        for (int i = 0; i < 6; ++i) step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t safe_nav_id = find_surface_eid(nodes, cnt, view.id, "nav_safe");
        const uint32_t raw_nav_id = find_surface_eid(nodes, cnt, view.id, "nav_raw");
        const auto h_safe = etch_element_bounds(etch_id_index(safe_nav_id, etch_id("mobile-header")));
        const auto h_raw = etch_element_bounds(etch_id_index(raw_nav_id, etch_id("mobile-header")));
        ok &= check(h_safe.h <= 52.f && h_raw.h >= 77.f,
                    "T2B NavigationStack skips safe.top padding inside <SafeArea> and keeps it outside");

        // Touch drag on nav_safe -> prev_screen (nav_scr0) is rendered underneath while swiping!
        frame.pointer_pos = etch_frame_desc_default().pointer_pos;
        frame.pointer_down = false;
        const auto nb = etch_element_bounds(etch_id_index(safe_nav_id, etch_id("mobile-screen")));
        touch_ev(SDL_EVENT_FINGER_DOWN, nb.x + 6.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);
        touch_ev(SDL_EVENT_FINGER_MOTION, nb.x + 64.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);
        const auto scr0_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "nav_scr0"));
        ok &= check(scr0_b.w > 100.f && scr0_b.h > 20.f,
                    "T2B NavigationStack renders previous screen underneath during back swipe");
        touch_ev(SDL_EVENT_FINGER_UP, nb.x + 64.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);

        // RTL right-edge leftward swipe triggers onBack!
        const uint32_t rtl_nav_id = find_surface_eid(nodes, cnt, view.id, "nav_rtl");
        const auto rb = etch_element_bounds(etch_id_index(rtl_nav_id, etch_id("mobile-screen")));
        touch_ev(SDL_EVENT_FINGER_DOWN, rb.x + rb.w - 6.f, rb.y + 20.f, view.width_px, view.height_px);
        step(s);
        touch_ev(SDL_EVENT_FINGER_MOTION, rb.x + rb.w - 130.f, rb.y + 20.f, view.width_px, view.height_px);
        step(s);
        touch_ev(SDL_EVENT_FINGER_UP, rb.x + rb.w - 130.f, rb.y + 20.f, view.width_px, view.height_px);
        step(s);
        step(s);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"rtlBack\":1") != nullptr,
                    "T2B NavigationStack supports right-edge leftward swipe in RTL");
        const EtchSafeAreaInsets zero_safe = {};
        etch_set_window_safe_area_override(ctx, &zero_safe, nullptr);
        inlay_surface_destroy(s);
    }

    // 8. <Swipeable>: clickable revealed action tray + vertical scroll-axis lock
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kSwp[] = R"JS(
export function render() {
  return (
    <Col padding={12} gap={12}>
      <Swipeable id="sw_tray" width={300} snapPoints={[0, -96]} rightLabel="Delete"
        onSwipeLeft={() => { state.deleted = (state.deleted || 0) + 1; }}>
        <Box width={300} height={44} bg="#222222"><Text>Row 1</Text></Box>
      </Swipeable>
      <Swipeable id="sw_lock" width={300} threshold={40}
        onSwipeLeft={() => { state.lockedSwiped = (state.lockedSwiped || 0) + 1; }}>
        <Box width={300} height={44} bg="#222222"><Text>Row 2</Text></Box>
      </Swipeable>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kSwp, uint32_t(sizeof(kSwp) - 1u), true}),
                    "T2B Swipeable parity script loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t sw_id = find_surface_eid(nodes, cnt, view.id, "sw_tray");
        const auto sb = etch_element_bounds(sw_id);

        // Drag left to reveal right tray and settle at snap point -96
        frame.pointer_pos = {sb.x + 200.f, sb.y + 22.f};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        frame.pointer_pos = {sb.x + 100.f, sb.y + 22.f}; step(s);
        frame.pointer_down = false; step(s);
        for (int i = 0; i < 30; ++i) step(s);

        // Click revealed right tray area (far right of Swipeable, exposed by -96px shift)
        click_pt(s, sb.x + sb.w - 20.f, sb.y + 22.f);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"deleted\":1") != nullptr,
                    "T2B Swipeable revealed action tray is clickable and fires onSwipeLeft");

        // Scroll-axis lock: vertical motion locks out horizontal swipe!
        const uint32_t swl_id = find_surface_eid(nodes, cnt, view.id, "sw_lock");
        const auto lb = etch_element_bounds(swl_id);
        frame.pointer_pos = {lb.x + 200.f, lb.y + 22.f};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        // 4px diagonal horizontal drift with 7px vertical drift must NOT prematurely capture at 3px!
        frame.pointer_pos = {lb.x + 196.f, lb.y + 29.f}; step(s);
        frame.pointer_pos = {lb.x + 194.f, lb.y + 46.f}; step(s); // vertical dy=+24 -> locks out horizontal swipe
        frame.pointer_pos = {lb.x + 110.f, lb.y + 46.f}; step(s); // subsequent horizontal drag ignored
        frame.pointer_down = false; step(s);
        step(s);
        js = inlay_surface_state_json(s);
        ok &= check(!js.chars || std::strstr(js.chars, "\"lockedSwiped\"") == nullptr,
                    "T2B Swipeable locks out horizontal swipe even with 4px initial diagonal drift");
        inlay_surface_destroy(s);
    }

    // 9. Tier 2B audit regression suite: hoisted VNode immutability, pre-layout dispatch defer,
    //    throwing effects/timers isolation, TS class abstract() method, SelectTrigger slot growth,
    //    Combobox same-frame filter+Enter, UTF-8 NFA pattern, local dir="ltr" NavigationStack in RTL.
    {
        auto *s = inlay_surface_create(ctx, &desc);
        // 9a. Hoisted host VNode immutability across Context changes + pre-layout dispatch defer + TS `abstract()` method
        static const char kHoistAndTs[] = R"JS(
const ThemeCtx = createContext('light');
function ThemedLabel() {
  return <Text id="hoist_lbl">{useContext(ThemeCtx)}</Text>;
}
const HOISTED_EL = <Box><ThemedLabel /></Box>;
class MethodAbstract {
  abstract(): number { return 42; }
  abstractVal: number = 7;
}
abstract class BaseAbstract {
  abstract compute(): number;
}
class ImplAbstract extends BaseAbstract {
  compute(): number { return 99; }
}
state.absOk = (new MethodAbstract().abstract() === 42) && (new ImplAbstract().compute() === 99);
let fxRuns = 0;
function PostLayoutProbe() {
  useEffect(() => {
    fxRuns++;
    const r = measureElement('post_fx_box');
    state.postW = r ? Math.round(r.w) : -1;
    state.fxRuns = fxRuns;
  }, []);
  return <Box id="post_fx_box" width={160} height={24}><Text>probe</Text></Box>;
}
export function onEvent(name, val) {
  if (name === 'setTheme') state.theme = val;
  if (name === 'ping') state.pings = (state.pings || 0) + 1;
}
export function render(st) {
  return (
    <Col>
      <ThemeCtx.Provider value={st.theme || 'light'}>
        {HOISTED_EL}
      </ThemeCtx.Provider>
      <PostLayoutProbe />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kHoistAndTs, uint32_t(sizeof(kHoistAndTs) - 1u), true}),
                    "audit 9a script loads");
        // Dispatch BEFORE any inlay_surface_view -> effect must NOT flush pre-layout!
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("ping"), ETCH_STR_LIT("null")),
                    "audit 9a pre-layout dispatch succeeds");
        EtchStr st0 = inlay_surface_state_json(s);
        ok &= check(st0.chars && std::strstr(st0.chars, "\"absOk\":true") != nullptr,
                    "audit 9a TS class method named abstract() preserved alongside abstract class");
        ok &= check(st0.chars && std::strstr(st0.chars, "\"fxRuns\"") == nullptr,
                    "audit 9a dispatch before first layout does not prematurely flush post-layout useEffect");
        // Now run layout frames -> post-layout effect flushes with real 160px width!
        step(s); step(s); step(s);
        EtchStr st1 = inlay_surface_state_json(s);
        ok &= check(st1.chars && std::strstr(st1.chars, "\"postW\":160") != nullptr &&
                    std::strstr(st1.chars, "\"fxRuns\":1") != nullptr,
                    "audit 9a post-layout useEffect runs after layout with real 160px width");
        // Switch Context value light -> dark -> ocean: hoisted VNode must re-resolve cleanly!
        auto read_lbl = [&]() -> EtchStr {
            uint32_t c = 0u;
            const auto *ns = inlay_surface_nodes(s, &c);
            const auto *n = find_node_by_id(ns, c, "hoist_lbl");
            return n ? n->text : EtchStr{};
        };
        auto eq_lit = [](EtchStr a, const char *lit) {
            const size_t n = std::strlen(lit);
            return a.chars && a.length == n && std::memcmp(a.chars, lit, n) == 0;
        };
        ok &= check(eq_lit(read_lbl(), "light"), "audit 9a hoisted VNode initial Context=light");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setTheme"), ETCH_STR_LIT("\"dark\"")) &&
                    eq_lit(read_lbl(), "dark"),
                    "audit 9a hoisted VNode re-resolves when Context switches to dark");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("setTheme"), ETCH_STR_LIT("\"ocean\"")) &&
                    eq_lit(read_lbl(), "ocean"),
                    "audit 9a hoisted VNode re-resolves when Context switches to ocean");
        inlay_surface_destroy(s);
    }

    // 9b. Throwing useEffect/cleanup does not strand remaining effects; throwing setInterval does not starve sibling timers
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kIsoFxTimers[] = R"JS(
let secondFx = 0;
function BadFx({ step }) {
  useEffect(() => {
    if (step === 1) throw new Error('boom_fx');
  }, [step]);
  return <Text>bad</Text>;
}
function GoodFx({ step }) {
  useEffect(() => {
    secondFx = step;
    state.goodFx = secondFx;
  }, [step]);
  return <Text>good</Text>;
}
let badTicks = 0;
const badIv = setInterval(() => {
  badTicks++;
  if (badTicks >= 1) clearInterval(badIv);
  throw new Error('boom_interval');
}, 0);
setTimeout(() => { state.afterBadTimer = 'ALIVE'; }, 0);
export function onEvent(name, val) {
  if (name === 'step') state.step = val;
}
export function render(st) {
  const n = st.step || 1;
  return <Col><BadFx step={n} /><GoodFx step={n} /></Col>;
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kIsoFxTimers, uint32_t(sizeof(kIsoFxTimers) - 1u), true}),
                    "audit 9b throwing effect + timer script loads");
        for (int i = 0; i < 4; ++i) { SDL_Delay(2); step(s); }
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"goodFx\":1") != nullptr,
                    "audit 9b sibling useEffect still runs when earlier useEffect throws");
        ok &= check(js.chars && std::strstr(js.chars, "\"afterBadTimer\":\"ALIVE\"") != nullptr,
                    "audit 9b sibling due timer still fires when earlier setInterval throws");
        // Now change dep 1 -> 2: GoodFx must NOT be stuck with queued=true and must re-run!
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("step"), ETCH_STR_LIT("2")), "audit 9b step=2");
        step(s); step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"goodFx\":2") != nullptr,
                    "audit 9b sibling useEffect re-queues cleanly on subsequent dep change");
        inlay_surface_destroy(s);
    }

    // 9c. SelectTrigger uncontrolled slot reallocation safety + Combobox same-frame filter+Enter + UTF-8 Form pattern
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kWidgetsAudit[] = R"JS(
const fillerInputs = [];
for (let i = 0; i < 20; ++i) fillerInputs.push(<Input key={i} defaultValue={'v' + i} width={16} height={16} />);
export function render() {
  return (
    <Col padding={8} gap={8}>
      <Select id="sel_grow" defaultValue="alpha" onChange={(v) => { state.selVal = v; }}>
        <SelectTrigger id="sel_grow_trig">
          <Row gap={2}><Text width={48}>Pick</Text>{fillerInputs}</Row>
        </SelectTrigger>
        <Option value="alpha">Alpha</Option>
        <Option value="beta">Beta</Option>
      </Select>
      <Combobox id="cb_same" searchable={true} onChange={(v) => { state.cbVal = v; }}>
        <Option value="Rust">Rust</Option>
        <Option value="Python">Python</Option>
        <Option value="Zig">Zig</Option>
      </Combobox>
      <Form id="utf8_form" onSubmit={(data) => { state.utf8Sub = data; }}>
        <Input id="utf8_dot" name="one" defaultValue="é" pattern="^.$" />
        <Input id="utf8_han" name="han" defaultValue="汉" pattern="^[é汉]$" />
        <Button id="utf8_submit" type="submit">Submit</Button>
      </Form>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kWidgetsAudit, uint32_t(sizeof(kWidgetsAudit) - 1u), true}),
                    "audit 9c widgets script loads");
        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);

        // Open sel_grow (with 20 uncontrolled Inputs inside SelectTrigger causing slot reallocation) and choose Beta
        const uint32_t sel_eid = find_surface_eid(nodes, cnt, view.id, "sel_grow");
        const auto sb = etch_element_bounds(sel_eid);
        click_pt(s, sb.x + 12.f, sb.y + sb.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        send_key(s, SDLK_DOWN);
        send_key(s, SDLK_RETURN);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"selVal\":\"beta\"") != nullptr,
                    "audit 9c uncontrolled Select with growing SelectTrigger children commits cleanly");

        // Combobox same-frame search text edit ("py") + Return commits "Python" (NOT stale "Rust"!)
        const uint32_t cb_eid = find_surface_eid(nodes, cnt, view.id, "cb_same");
        const auto cbb = etch_element_bounds(cb_eid);
        click_pt(s, cbb.x + cbb.w * 0.5f, cbb.y + cbb.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        // Inject BOTH text "py" AND Return key in the EXACT SAME frame!
        {
            SDL_Event tev = {};
            tev.type = SDL_EVENT_TEXT_INPUT;
            tev.text.text = "py";
            etch_process_event(ctx, &tev);
            SDL_Event kev = {};
            kev.type = SDL_EVENT_KEY_DOWN;
            kev.key.key = SDLK_RETURN;
            kev.key.down = true;
            etch_process_event(ctx, &kev);
            step(s);
            step(s);
        }
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"cbVal\":\"Python\"") != nullptr,
                    "audit 9c Combobox same-frame search edit + Enter commits freshly filtered Python");

        // UTF-8 Form NFA pattern="^.$" matches "é" and "^[é汉]$" matches "汉"
        const auto sub_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "utf8_submit"));
        click_pt(s, sub_b.x + sub_b.w * 0.5f, sub_b.y + sub_b.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"utf8Sub\"") != nullptr,
                    "audit 9c Form NFA pattern matches UTF-8 multi-byte codepoints (é and 汉)");
        inlay_surface_destroy(s);
    }

    // 9d. Local dir="ltr" <NavigationStack> inside global RTL window uses left-edge swipe + atomic load_locale_json
    {
        auto *s = inlay_surface_create(ctx, &desc);
        etch_set_layout_direction(ctx, ETCH_LAYOUT_RTL);
        static const char kLtrInRtl[] = R"JS(
export function render() {
  return (
    <Box dir="ltr" width={360} height={160}>
      <NavigationStack id="nav_ltr_in_rtl" title="LTR" activeIndex={1} width={360} height={160}
        onBack={() => { state.ltrBack = (state.ltrBack || 0) + 1; }}>
        <Box width={360} height={80}><Text>S0</Text></Box>
        <Box width={360} height={80}><Text>S1</Text></Box>
      </NavigationStack>
    </Box>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kLtrInRtl, uint32_t(sizeof(kLtrInRtl) - 1u), true}),
                    "audit 9d dir=ltr NavigationStack inside RTL window loads");
        for (int i = 0; i < 4; ++i) step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t nid = find_surface_eid(nodes, cnt, view.id, "nav_ltr_in_rtl");
        const auto nb = etch_element_bounds(etch_id_index(nid, etch_id("mobile-screen")));
        // Left-edge rightward swipe MUST fire onBack even though window is RTL!
        frame.pointer_pos = etch_frame_desc_default().pointer_pos;
        frame.pointer_down = false;
        touch_ev(SDL_EVENT_FINGER_DOWN, nb.x + 6.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);
        touch_ev(SDL_EVENT_FINGER_MOTION, nb.x + 130.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);
        touch_ev(SDL_EVENT_FINGER_UP, nb.x + 130.f, nb.y + 20.f, view.width_px, view.height_px);
        step(s);
        step(s);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"ltrBack\":1") != nullptr,
                    "audit 9d local dir=ltr NavigationStack inside RTL window uses left-edge swipe");
        etch_set_layout_direction(ctx, ETCH_LAYOUT_LTR);
        // Transactional inlay_surface_load_locale_json: invalid JSON leaves surface locale catalog clean
        ok &= check(inlay_surface_load_locale_json(s, ETCH_STR_LIT("en"), ETCH_STR_LIT("{\"k\":\"v1\"}")) &&
                    !inlay_surface_load_locale_json(s, ETCH_STR_LIT("en"), ETCH_STR_LIT("{bad")),
                    "audit 9d transactional inlay_surface_load_locale_json rejects malformed JSON cleanly");
        inlay_surface_destroy(s);
    }

    return ok;
}

bool test_wave4_p0_logic_hardening(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("w4_p0_view");
    view.width_px = 640.f;
    view.height_px = 480.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640u;
    frame.viewport_h = 480u;
    frame.dt_seconds = 1.f / 60.f;

    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto send_key = [&](InlaySurface *s, SDL_Keycode key) {
        SDL_Event ev = {};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.key = key;
        ev.key.down = true;
        etch_process_event(ctx, &ev);
        step(s);
        step(s);
    };
    auto click_pt = [&](InlaySurface *s, float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        frame.pointer_down = false; step(s);
        step(s);
    };

    // 1. Shared hoisted VNode in two memo() instances + quoted TS abstract methods + two views in one Etch frame
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kScript[] = R"TSX(
const SHARED_LEAF = Object.freeze(<Text id="shared_leaf">SHARED</Text>);
let m1Runs = 0, m2Runs = 0;
const M1 = memo(function M1({ n }: { n: number }) { m1Runs++; return SHARED_LEAF; });
const M2 = memo(function M2({ n }: { n: number }) { m2Runs++; return SHARED_LEAF; });
function Counts() { return <Text id="m_counts">{m1Runs + ':' + m2Runs}</Text>; }
abstract class QuotedAbs {
  abstract 'render-body'(): void;
  abstract "emit-val"(): number;
}
class QuotedImpl extends QuotedAbs {
  'render-body'() {}
  "emit-val"() { return 77; }
}
state.quotedAbsOk = (new QuotedImpl()["emit-val"]() === 77);
function LayoutFx() {
  useEffect(() => {
    const r = measureElement('two_view_box');
    state.twoViewW = r ? Math.round(r.w) : -1;
    state.twoViewRuns = (state.twoViewRuns || 0) + 1;
  }, []);
  return <Box id="two_view_box" width={144} height={24}><Text>box</Text></Box>;
}
export function onEvent(name: string, val: any) {
  if (name === 'bumpA') state.a = (state.a || 1) + 1;
}
export function render(st: any) {
  return (
    <Col>
      <M1 n={st.a || 1} />
      <M2 n={st.b || 10} />
      <Counts />
      <LayoutFx />
    </Col>
  );
}
)TSX";
        ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                    "W4P0-1 memo shared VNode + quoted abstract + 2-view script loads");
        // Call inlay_surface_view TWICE in ONE Etch frame -> must NOT flush post-layout effect prematurely!
        auto view2 = view;
        view2.id = etch_id("w4_p0_view_second");
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        inlay_surface_view(s, &view2);
        etch_end_frame(ctx);
        EtchStr js0 = inlay_surface_state_json(s);
        ok &= check(js0.chars && std::strstr(js0.chars, "\"quotedAbsOk\":true") != nullptr,
                    "W4P0-1 TS stripper erases quoted abstract member declarations cleanly");
        ok &= check(js0.chars && std::strstr(js0.chars, "\"twoViewRuns\"") == nullptr,
                    "W4P0-1 two inlay_surface_view calls in one Etch frame do not flush effects pre-layout");
        // Next Etch frame sees layout completed -> post-layout effect measures 144px!
        step(s);
        step(s);
        EtchStr js1 = inlay_surface_state_json(s);
        ok &= check(js1.chars && std::strstr(js1.chars, "\"twoViewRuns\":1") != nullptr &&
                    std::strstr(js1.chars, "\"twoViewW\":144") != nullptr,
                    "W4P0-1 post-layout effect flushes on next Etch frame with laid-out 144px width");
        // Updating only M1's prop re-renders M1 while M2 keeps its own distinct memo slot (m2Runs stays 1)
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("bumpA"), ETCH_STR_LIT("null")), "W4P0-1 bumpA");
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *mc = find_node_by_id(nodes, cnt, "m_counts");
        ok &= check(mc && str_eq(mc->text, "2:1"),
                    "W4P0-1 shared hoisted VNode in two memo() instances does not collide memo slots");
        inlay_surface_destroy(s);
    }

    // 2. Throwing useEffect does not suppress sibling useState update; throwing unmount cleanup does not suppress new mount useEffect
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kEffectIso[] = R"JS(
function BadMount() {
  useEffect(() => { throw new Error('bad_fx_boom'); }, []);
  return <Text>bad</Text>;
}
function GoodStateFx() {
  const [label, setLabel] = useState('INIT');
  useEffect(() => { setLabel('UPDATED_BY_SIBLING'); }, []);
  return <Text id="good_st_lbl">{label}</Text>;
}
function BadUnmount() {
  useEffect(() => {
    return () => { throw new Error('unmount_cleanup_boom'); };
  }, []);
  return <Text>leaving</Text>;
}
function FreshMount() {
  useEffect(() => { state.freshMounted = true; }, []);
  return <Text id="fresh_lbl">arrived</Text>;
}
export function onEvent(name) {
  if (name === 'swap') state.swapped = true;
}
export function render(st) {
  return (
    <Col>
      <BadMount />
      <GoodStateFx />
      {st.swapped ? <FreshMount /> : <BadUnmount />}
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kEffectIso, uint32_t(sizeof(kEffectIso) - 1u), true}),
                    "W4P0-2 effect isolation script loads");
        step(s); step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *gl = find_node_by_id(nodes, cnt, "good_st_lbl");
        ok &= check(gl && str_eq(gl->text, "UPDATED_BY_SIBLING"),
                    "W4P0-2 throwing useEffect does not suppress sibling useState update");
        // Now unmount BadUnmount (throws in cleanup) and mount FreshMount in the same commit
        (void)inlay_surface_dispatch(s, ETCH_STR_LIT("swap"), ETCH_STR_LIT("null"));
        step(s); step(s); step(s);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"freshMounted\":true") != nullptr,
                    "W4P0-2 throwing unmount cleanup does not suppress newly mounted sibling useEffect");
        inlay_surface_destroy(s);
    }

    // 3. Throwing timer does not erase sibling timer's unhandled Promise rejection
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kTimerRej[] = R"JS(
setTimeout(() => { Promise.reject(new Error('SIBLING_PROMISE_REJ')); }, 0);
setTimeout(() => { throw new Error('SECOND_SYNC_THROW'); }, 0);
export function render() { return <Text>timers</Text>; }
)JS";
        ok &= check(inlay_surface_set_script(s, {kTimerRej, uint32_t(sizeof(kTimerRej) - 1u), true}),
                    "W4P0-3 timer rejection script loads");
        SDL_Delay(2);
        step(s);
        const EtchStr err = inlay_surface_error(s);
        ok &= check(inlay_surface_stats(s).has_error && err.chars &&
                    std::strstr(err.chars, "SIBLING_PROMISE_REJ") != nullptr,
                    "W4P0-3 throwing timer preserves sibling unhandled Promise rejection");
        inlay_surface_destroy(s);
    }

    // 4. BCP-47 private-use 'x-acme' accepted (bare 'x' rejected) & Hindi plural 1.5 -> other
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("x-acme")),
                    "W4P0-4 BCP-47 leading private-use tag 'x-acme' accepted");
        ok &= check(!inlay_surface_set_locale(s, ETCH_STR_LIT("x")),
                    "W4P0-4 bare 'x' without private subtag rejected");
        ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("hi-IN")), "W4P0-4 set hi-IN");
        ok &= check(inlay_surface_load_locale_json(s, ETCH_STR_LIT("hi"),
                        ETCH_STR_LIT("{\"n_one\":\"ONE\",\"n_other\":\"OTHER\"}")),
                    "W4P0-4 load Hindi plural keys");
        static const char kHindi[] = R"JS(
export function render() {
  return (
    <Col>
      <Text id="hi0">{t('n', { count: 0 })}</Text>
      <Text id="hi05">{t('n', { count: 0.5 })}</Text>
      <Text id="hi1">{t('n', { count: 1 })}</Text>
      <Text id="hi15">{t('n', { count: 1.5 })}</Text>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kHindi, uint32_t(sizeof(kHindi) - 1u), true}),
                    "W4P0-4 Hindi plural script loads");
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *n0 = find_node_by_id(nodes, cnt, "hi0");
        const auto *n05 = find_node_by_id(nodes, cnt, "hi05");
        const auto *n1 = find_node_by_id(nodes, cnt, "hi1");
        const auto *n15 = find_node_by_id(nodes, cnt, "hi15");
        ok &= check(n0 && str_eq(n0->text, "ONE") &&
                    n05 && str_eq(n05->text, "ONE") &&
                    n1 && str_eq(n1->text, "ONE") &&
                    n15 && str_eq(n15->text, "OTHER"),
                    "W4P0-4 Hindi CLDR plural: 0/0.5/1 -> one, 1.5 -> other");
        inlay_surface_destroy(s);
    }

    // 5. Controlled open disabled <Select> blocks commit + <Form> 20-char non-ASCII character class
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kSelAndRegex[] = R"JS(
export function render() {
  return (
    <Col padding={8} gap={8}>
      <Select id="dis_open_sel" open={true} disabled={true} value="a" width={160}
              onChange={(v) => { state.disPicked = v; }}>
        <Option value="a">Alpha</Option>
        <Option value="b">Beta</Option>
      </Select>
      <Form id="greek_form" onSubmit={(d) => { state.greekOk = d.ch; }}>
        <Input id="greek_in" name="ch" defaultValue="υ" pattern="^[αβγδεζηθικλμνξοπρστυ]$" width={120} />
        <Button id="greek_sub" type="submit">Go</Button>
      </Form>
      <Form id="greek_bad_form" onSubmit={(d) => { state.greekBad = d.ch; }}>
        <Input id="greek_bad_in" name="ch" defaultValue="ω" pattern="^[αβγδεζηθικλμνξοπρστυ]$" width={120} />
        <Button id="greek_bad_sub" type="submit">Bad</Button>
      </Form>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kSelAndRegex, uint32_t(sizeof(kSelAndRegex) - 1u), true}),
                    "W4P0-5 disabled open Select + 20-char regex script loads");
        step(s); step(s);
        send_key(s, SDLK_DOWN);
        send_key(s, SDLK_RETURN);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(!js.chars || std::strstr(js.chars, "\"disPicked\"") == nullptr,
                    "W4P0-5 controlled open disabled Select ignores keyboard navigation and commit");
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto gb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "greek_sub"));
        click_pt(s, gb.x + gb.w * 0.5f, gb.y + gb.h * 0.5f);
        const auto bb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "greek_bad_sub"));
        click_pt(s, bb.x + bb.w * 0.5f, bb.y + bb.h * 0.5f);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"greekOk\"") != nullptr &&
                    std::strstr(js.chars, "\"greekBad\"") == nullptr,
                    "W4P0-5 Form NFA character class with 20 non-ASCII literals matches 20th char and rejects non-member");
        inlay_surface_destroy(s);
    }

    // 6. localStorage 65,536-byte boundary preservation + host write failure propagation
    {
        struct MemStore {
            char big_val[65536];
            uint32_t big_len;
            bool fail_writes;
        };
        auto *store = static_cast<MemStore *>(std::calloc(1u, sizeof(MemStore)));
        if (store) {
            std::memset(store->big_val, 'A', 65535u);
            store->big_val[65535u] = 'Z';
            store->big_len = 65536u;
            store->fail_writes = false;
            auto get_fn = [](EtchStr key, char *out, uint32_t cap, uint32_t *out_len, void *u) -> bool {
                auto *st = static_cast<MemStore *>(u);
                if (!str_eq(key, "big")) return false;
                if (out_len) *out_len = st->big_len;
                const uint32_t take = st->big_len < cap ? st->big_len : cap;
                if (out && take) std::memcpy(out, st->big_val, take);
                if (out && take < cap) out[take] = '\0';
                return true;
            };
            auto set_fn = [](EtchStr, EtchStr, void *u) -> bool {
                return !static_cast<MemStore *>(u)->fail_writes;
            };
            auto rem_fn = [](EtchStr, void *u) -> bool {
                return !static_cast<MemStore *>(u)->fail_writes;
            };
            auto keys_fn = [](EtchStr *out_keys, uint32_t max_keys, void *) -> uint32_t {
                if (out_keys && max_keys > 0u) out_keys[0] = ETCH_STR_LIT("big");
                return 1u;
            };
            auto *s = inlay_surface_create(ctx, &desc);
            inlay_surface_set_storage_hooks_ex(s, get_fn, set_fn, rem_fn, keys_fn, store);
            static const char kLsTest[] = R"JS(
const v = localStorage.getItem('big');
state.len = v ? v.length : -1;
state.last = v ? v[v.length - 1] : '';
export function onEvent(name) {
  if (name === 'tryWrite') {
    const before = localStorage.length;
    let threw = false;
    try { localStorage.setItem('denied', '1'); } catch (e) { threw = true; }
    state.threw = threw;
    state.lenUnchanged = (localStorage.length === before);
  }
}
export function render() { return <Text>ls</Text>; }
)JS";
            ok &= check(inlay_surface_set_script(s, {kLsTest, uint32_t(sizeof(kLsTest) - 1u), true}),
                        "W4P0-6 localStorage 64KiB script loads");
            EtchStr js = inlay_surface_state_json(s);
            ok &= check(js.chars && std::strstr(js.chars, "\"len\":65536") != nullptr &&
                        std::strstr(js.chars, "\"last\":\"Z\"") != nullptr,
                        "W4P0-6 localStorage 65536-byte getItem preserves final byte without NUL truncation");
            store->fail_writes = true;
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("tryWrite"), ETCH_STR_LIT("null")),
                        "W4P0-6 tryWrite dispatch");
            js = inlay_surface_state_json(s);
            ok &= check(js.chars && std::strstr(js.chars, "\"threw\":true") != nullptr &&
                        std::strstr(js.chars, "\"lenUnchanged\":true") != nullptr,
                        "W4P0-6 host storage_set_fn failure throws in JS without mutating localStorage mirror");
            inlay_surface_destroy(s);
            std::free(store);
        }
    }

    // 7. .inlaybundle v2 font transactional rollback on failed render + reload removal preserving host fonts
    {
        const char *mono_candidates[] = {
            "C:\\Windows\\Fonts\\consola.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            "/System/Library/Fonts/Supplemental/Courier New.ttf"
        };
        void *font_data = nullptr;
        size_t font_size = 0u;
        for (const char *cand : mono_candidates) {
            font_data = SDL_LoadFile(cand, &font_size);
            if (font_data && font_size > 0u) break;
        }
        if (font_data && font_size > 0u) {
            auto pack_bundle = [&](const char *entry_src, const char *font_name,
                                   const void *fdata, uint32_t fsize,
                                   unsigned char **out_buf, size_t *out_len) -> bool {
                const uint32_t rec_cnt = font_name ? 2u : 1u;
                const uint32_t ename_len = 7u;
                const uint32_t esrc_len = uint32_t(std::strlen(entry_src));
                const uint32_t fname_len = font_name ? uint32_t(std::strlen(font_name)) : 0u;
                const size_t total = inlay_bundle::header_bytes +
                                     inlay_bundle::record_bytes + ename_len + esrc_len +
                                     (font_name ? (inlay_bundle::record_bytes + fname_len + fsize) : 0u);
                auto *b = static_cast<unsigned char *>(std::malloc(total));
                if (!b) return false;
                size_t p = 0u;
                auto put32 = [&](uint32_t v) {
                    b[p++] = uint8_t(v); b[p++] = uint8_t(v >> 8);
                    b[p++] = uint8_t(v >> 16); b[p++] = uint8_t(v >> 24);
                };
                std::memcpy(b, inlay_bundle::magic, 4u); p = 4u;
                put32(inlay_bundle::version);
                put32(0u);
                put32(rec_cnt);
                put32(0u);
                std::memset(b + p, 0, inlay_bundle::digest_bytes); p += inlay_bundle::digest_bytes;
                put32(ename_len); put32(esrc_len); put32(inlay_bundle::RecordModule);
                std::memcpy(b + p, "app.tsx", ename_len); p += ename_len;
                std::memcpy(b + p, entry_src, esrc_len); p += esrc_len;
                if (font_name) {
                    put32(fname_len); put32(fsize); put32(inlay_bundle::RecordFont);
                    std::memcpy(b + p, font_name, fname_len); p += fname_len;
                    std::memcpy(b + p, fdata, fsize); p += fsize;
                }
                uint8_t digest[inlay_bundle::digest_bytes] = {};
                inlay_bundle::compute_bundle_digest(b, p, digest);
                std::memcpy(b + inlay_bundle::digest_offset, digest, sizeof(digest));
                *out_buf = b;
                *out_len = p;
                return true;
            };
            static const char kGoodApp[] =
                "export function render(){return <Col><Box id=\"b_sans\"><Text wrap={false} fontFamily=\"sans\">iiiiii</Text></Box>"
                "<Box id=\"b_pkg\"><Text wrap={false} fontFamily=\"PkgMono\">iiiiii</Text></Box>"
                "<Box id=\"b_host\"><Text wrap={false} fontFamily=\"HostMono\">iiiiii</Text></Box></Col>;}";
            static const char kBadApp[] =
                "export function render(){throw new Error('bundle_render_boom');}";
            auto *s = inlay_surface_create(ctx, &desc);
            ok &= check(inlay_surface_register_font(s, ETCH_STR_LIT("HostMono"), uint16_t(ETCH_FONT_MONO)),
                        "W4P0-7 register host HostMono");
            unsigned char *b1 = nullptr, *b2 = nullptr, *b3 = nullptr;
            size_t b1_len = 0u, b2_len = 0u, b3_len = 0u;
            const uint32_t fsz32 = uint32_t(font_size);
            if (pack_bundle(kGoodApp, "fonts/PkgMono.ttf", font_data, fsz32, &b1, &b1_len) &&
                pack_bundle(kBadApp, "fonts/BadMono.ttf", font_data, fsz32, &b2, &b2_len) &&
                pack_bundle(kGoodApp, nullptr, nullptr, 0u, &b3, &b3_len)) {
                ok &= check(inlay_surface_load_bundle(s, b1, b1_len), "W4P0-7 load v2 bundle with PkgMono");
                step(s); step(s);
                uint32_t cnt = 0u;
                const auto *nodes = inlay_surface_nodes(s, &cnt);
                const float w_sans = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_sans")).w;
                const float w_pkg1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_pkg")).w;
                const float w_host1 = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_host")).w;
                ok &= check(w_pkg1 > w_sans + 4.f && w_host1 > w_sans + 4.f,
                            "W4P0-7 bundle PkgMono and host HostMono both resolve wider than sans");

                // Bundle with throwing render() MUST return false and preserve live bundle + PkgMono!
                ok &= check(!inlay_surface_load_bundle(s, b2, b2_len),
                            "W4P0-7 failing bundle with font returns false (rolls back staged fonts)");
                step(s); step(s);
                nodes = inlay_surface_nodes(s, &cnt);
                const float w_pkg_after_fail = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_pkg")).w;
                ok &= check(w_pkg_after_fail > w_sans + 4.f,
                            "W4P0-7 failed bundle preserves previous live PkgMono font");

                // Reload bundle without PkgMono -> PkgMono is removed while host HostMono survives!
                ok &= check(inlay_surface_load_bundle(s, b3, b3_len),
                            "W4P0-7 load v2 bundle dropping PkgMono");
                step(s); step(s);
                nodes = inlay_surface_nodes(s, &cnt);
                const float w_pkg_drop = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_pkg")).w;
                const float w_host_keep = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "b_host")).w;
                ok &= check(std::fabs(w_pkg_drop - w_sans) < 1.5f && w_host_keep > w_sans + 4.f,
                            "W4P0-7 dropped bundle font unloads cleanly while host font survives");
            }
            std::free(b1); std::free(b2); std::free(b3);
            inlay_surface_destroy(s);
            SDL_free(font_data);
        }
    }

    // 8. Nested recursive Form / Menu / Sheet / DockSpace / CodeEditor pool reallocation safety
    {
        auto *s = inlay_surface_create(ctx, &desc);
        EtchTextBuffer *ebuf = etch_create_text_buffer(ETCH_STR_LIT("line1\nline2\nline3\n"), 0);
        if (ebuf) (void)inlay_surface_bind_text_buffer(s, ETCH_STR_LIT("nested_buf"), ebuf);
        static const char kNestedGrow[] = R"JS(
const innerForms = [];
for (let i = 0; i < 18; ++i) innerForms.push(<Form key={i}><Input name={'f' + i} defaultValue="x" width={20} /></Form>);
const innerMenus = [];
for (let i = 0; i < 18; ++i) innerMenus.push(<Menu key={i} items={['A']} />);
const innerSheets = [];
for (let i = 0; i < 18; ++i) innerSheets.push(<Sheet key={i} open={false}><Text>s</Text></Sheet>);
const innerDocks = [];
for (let i = 0; i < 10; ++i) innerDocks.push(<DockSpace key={i} width={40} height={24}><DockPane id={'p' + i} title="P"><Text>d</Text></DockPane></DockSpace>);
const innerEditors = [];
for (let i = 0; i < 18; ++i) innerEditors.push(<CodeEditor key={i} buffer="nested_buf" width={40} height={18} />);
export function render() {
  return (
    <Col width={600} height={440} gap={4}>
      <Form id="outer_f">{innerForms}</Form>
      <Menu id="outer_m" open={true}>
        <Row>{innerMenus}</Row>
        <MenuItem value="x">Item X</MenuItem>
      </Menu>
      <Sheet id="outer_sh" open={true}>{innerSheets}</Sheet>
      <DockSpace id="outer_dk" width={300} height={120}>
        <DockPane id="dp_main" title="Main"><Col>{innerDocks}</Col></DockPane>
      </DockSpace>
      <CodeEditor id="outer_ce" buffer="nested_buf" width={260} height={80} viewZones={[{id: 1, afterLine: 1, height: 24}]}>
        <ViewZone zoneId={1}><Row>{innerEditors}</Row></ViewZone>
      </CodeEditor>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kNestedGrow, uint32_t(sizeof(kNestedGrow) - 1u), true}),
                    "W4P0-8 nested recursive pool-growth widget script loads");
        for (int i = 0; i < 4; ++i) step(s);
        ok &= check(!inlay_surface_stats(s).has_error,
                    "W4P0-8 nested recursive Form/Menu/Sheet/DockSpace/CodeEditor render cleanly");
        inlay_surface_destroy(s);
        if (ebuf) etch_destroy_text_buffer(ebuf);
    }

    // 9. inlay_doc_view_copy_markdown stale revision guard after doc mutation
    {
        auto *doc = inlay_doc_create(ctx, nullptr);
        if (doc) {
            inlay_doc_set_utf8(doc, ETCH_STR_LIT("# Heading\n\nParagraph text."));
            auto dvd = inlay_doc_view_desc_default();
            dvd.id = etch_id("w4_p0_doc_copy");
            dvd.width_px = 400.f;
            dvd.height_px = 200.f;
            etch_begin_frame(ctx, &frame);
            inlay_doc_view(doc, &dvd);
            etch_end_frame(ctx);
            inlay_doc_view_select_all(doc, dvd.id);
            char md_buf[256] = {};
            const uint32_t copied1 = inlay_doc_view_copy_markdown(doc, dvd.id, md_buf, sizeof(md_buf));
            ok &= check(copied1 > 0u && std::strstr(md_buf, "Heading") != nullptr,
                        "W4P0-9 inlay_doc_view_copy_markdown succeeds on matching doc revision");
            inlay_doc_set_utf8(doc, ETCH_STR_LIT("Short."));
            const uint32_t copied_stale = inlay_doc_view_copy_markdown(doc, dvd.id, md_buf, sizeof(md_buf));
            ok &= check(copied_stale == 0u,
                        "W4P0-9 inlay_doc_view_copy_markdown returns 0 cleanly on stale doc revision");
        }
        inlay_doc_destroy(doc);
    }

    etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
    return ok;
}

bool test_wave4_p1_behavioral_parity(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("w4_p1_view");
    view.width_px = 640.f;
    view.height_px = 480.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640u;
    frame.viewport_h = 480u;
    frame.dt_seconds = 1.f / 60.f;

    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto click_pt = [&](InlaySurface *s, float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        frame.pointer_down = false; step(s);
        step(s);
    };

    // 1. focusRingColor + static ring-* + <Text onClick> + axis="vertical" + TreeItem expanded + ColorPicker swatches + .d.ts honesty
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kP1Ui[] = R"TSX(
export function render() {
  return (
    <Col padding={8} gap={8} width={600} height={440}>
      <Box id="ring_static" cls="ring-2 ring-red-500" width={80} height={24} />
      <Box id="ring_foc" focusable={true} focusRingColor="#22c55e" width={80} height={24} />
      <Text id="click_txt" onClick={() => { state.txtClicked = (state.txtClicked || 0) + 1; }}>Clickable Text</Text>
      <Box id="v_box" axis="vertical" clip={true} width={120} height={60}>
        <Box id="v_a" width={40} height={20} />
        <Box id="v_b" width={40} height={20} />
      </Box>
      <Tree id="tr_root" width={160} height={60}>
        <TreeItem id="ti_exp" label="Parent" expanded={true}>
          <Box id="ti_ch" width={60} height={16}><Text>Expanded Child</Text></Box>
        </TreeItem>
      </Tree>
      <ColorPicker id="cp_sw" swatches={['#112233', '#445566']} />
      <Canvas id="cv_pos" width={120} height={60} onPaint={(c) => {
        c.line({x: 6, y: 6}, {x: 100, y: 48}, {color: '#ff2244', thickness: 2});
        c.ring({x: 60, y: 30}, 16, {color: '#22ff66', thickness: 2});
      }} />
    </Col>
  );
}
)TSX";
        ok &= check(inlay_surface_set_script(s, {kP1Ui, uint32_t(sizeof(kP1Ui) - 1u), true}),
                    "W4P1-1 UI parity script loads");
        // Verify .d.ts honesty: dead props removed, wired aliases & timeZone union present
        const uint32_t dts_len = inlay_surface_export_dts(s, nullptr, 0u);
        char *dts = dts_len ? static_cast<char *>(std::malloc(size_t(dts_len) + 1u)) : nullptr;
        if (dts) {
            inlay_surface_export_dts(s, dts, dts_len + 1u);
            ok &= check(std::strstr(dts, "lang?:") == nullptr &&
                        std::strstr(dts, "overflow?:") == nullptr &&
                        std::strstr(dts, "tabIndex?:") == nullptr &&
                        std::strstr(dts, "onBlur?:") == nullptr &&
                        std::strstr(dts, "dismissOnOutside?:") == nullptr &&
                        std::strstr(dts, "showAlpha?:") == nullptr &&
                        std::strstr(dts, "focusRingColor?:") != nullptr &&
                        std::strstr(dts, "onRightClick?:") != nullptr &&
                        std::strstr(dts, "timeZone?:'UTC'|'GMT'|'local'") != nullptr,
                        "W4P1-1 inlay-env.d.ts removes dead props and documents real runtime props");
            std::free(dts);
        }

        step(s); step(s);
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);

        // focusRingColor renders a shadow prim when focused (compare prim count focused vs unfocused)
        const uint32_t prims_unfoc = etch_frame_prim_count(ctx);
        const uint32_t rf_eid = find_surface_eid(nodes, cnt, view.id, "ring_foc");
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_request_focus(rf_eid);
        etch_end_frame(ctx);
        step(s);
        const uint32_t prims_foc = etch_frame_prim_count(ctx);
        ok &= check(prims_foc > prims_unfoc,
                    "W4P1-1 focusRingColor emits focus ring GPU primitive when focused");
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_request_focus(0u);
        etch_end_frame(ctx);
        step(s);

        // <Text onClick> fires handler on real pointer click
        const auto tb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "click_txt"));
        click_pt(s, tb.x + tb.w * 0.5f, tb.y + tb.h * 0.5f);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"txtClicked\":1") != nullptr,
                    "W4P1-1 <Text onClick> fires click handler");

        // axis="vertical" stacks children vertically
        const auto va = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "v_a"));
        const auto vb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "v_b"));
        ok &= check(vb.y >= va.y + va.h - 1.f,
                    "W4P1-1 axis='vertical' stacks children vertically");

        // TreeItem expanded={true} reveals child
        const auto chb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "ti_ch"));
        ok &= check(chb.w > 0.f && chb.h > 0.f,
                    "W4P1-1 TreeItem expanded={true} renders child");

        // Canvas positional {x, y} arguments emit non-empty geometry
        const auto cvb = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "cv_pos"));
        ok &= check(cvb.w >= 119.f && cvb.h >= 59.f && etch_frame_prim_count(ctx) > 0u,
                    "W4P1-1 Canvas onPaint positional {x,y} arguments record cleanly");
        inlay_surface_destroy(s);
    }

    // 2. TextEncoder.encodeInto exact read/written, TextDecoder UTF-8 validation/fatal, formatDate timeZone, memo + local Provider
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kWebPoly[] = R"JS(
const enc = new TextEncoder();
const b4 = new Uint8Array(4);
const r4 = enc.encodeInto('a\uD83D\uDE00b', b4);
const b5 = new Uint8Array(5);
const r5 = enc.encodeInto('a\uD83D\uDE00b', b5);
const dec = new TextDecoder('utf-8');
const decFatal = new TextDecoder('utf-8', { fatal: true });
let overlongThrew = false;
try { decFatal.decode(new Uint8Array([0xC0, 0xAF])); } catch (e) { overlongThrew = true; }
const repl = dec.decode(new Uint8Array([0xC0, 0xAF, 0x41]));
let badTzThrew = false;
try { formatDate(0, { timeZone: 'Asia/Tokyo' }); } catch (e) { badTzThrew = true; }
const utcOk = formatDate(0, { dateStyle: 'short', timeZone: 'UTC' }).length > 0;
state.polyOk = (r4.read === 1 && r4.written === 1 &&
                r5.read === 3 && r5.written === 5 &&
                overlongThrew && repl === '\uFFFD\uFFFDA' &&
                badTzThrew && utcOk);

const LocalCtx = createContext('outer');
let outerMemoRuns = 0;
function CtxReader() { return <Text id="ctx_val">{useContext(LocalCtx)}</Text>; }
const OuterMemo = memo(function OuterMemo({ tick }) {
  outerMemoRuns++;
  return <LocalCtx.Provider value="local"><CtxReader /></LocalCtx.Provider>;
});
function RunCount() { return <Text id="om_runs">{String(outerMemoRuns)}</Text>; }
export function onEvent(name) {
  if (name === 'rerender') state.unrelated = (state.unrelated || 0) + 1;
}
export function render(st) {
  return (
    <Col>
      <LocalCtx.Provider value={st.unrelated ? 'outer2' : 'outer'}>
        <OuterMemo tick={1} />
      </LocalCtx.Provider>
      <RunCount />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kWebPoly, uint32_t(sizeof(kWebPoly) - 1u), true}),
                    "W4P1-2 web polyfills + memo/local-Provider script loads");
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"polyOk\":true") != nullptr,
                    "W4P1-2 TextEncoder.encodeInto, TextDecoder fatal/replacement, formatDate timeZone verified");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("rerender"), ETCH_STR_LIT("null")),
                    "W4P1-2 rerender unrelated state & outer context");
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *om = find_node_by_id(nodes, cnt, "om_runs");
        const auto *cv = find_node_by_id(nodes, cnt, "ctx_val");
        ok &= check(om && str_eq(om->text, "1") && cv && str_eq(cv->text, "local"),
                    "W4P1-2 memo() wrapping local Ctx.Provider hits memo cleanly without thrashing");
        inlay_surface_destroy(s);
    }

    // 3. <Portal onMessage> invalid JSON string delivered safely + inlay_doc_view_copy_plain_text UTF-8 boundary truncation
    {
        auto *doc = inlay_doc_create(ctx, nullptr);
        if (doc) {
            inlay_doc_set_utf8(doc, ETCH_STR_LIT("\xC3\xA9\xE6\xB1\x89"));
            auto dvd = inlay_doc_view_desc_default();
            dvd.id = etch_id("w4_p1_utf8_copy");
            dvd.width_px = 300.f;
            dvd.height_px = 100.f;
            etch_begin_frame(ctx, &frame);
            inlay_doc_view(doc, &dvd);
            etch_end_frame(ctx);
            inlay_doc_view_select_all(doc, dvd.id);
            char b4[4] = {};
            const uint32_t tot = inlay_doc_view_copy_plain_text(doc, dvd.id, b4, sizeof(b4));
            ok &= check(tot == 5u && std::strcmp(b4, "\xC3\xA9") == 0,
                        "W4P1-3 inlay_doc_view_copy_plain_text truncates cleanly on UTF-8 codepoint boundary (cap=4)");
            char b2[2] = {};
            (void)inlay_doc_view_copy_plain_text(doc, dvd.id, b2, sizeof(b2));
            ok &= check(b2[0] == '\0',
                        "W4P1-3 inlay_doc_view_copy_plain_text never splits 2-byte UTF-8 sequence (cap=2)");
            inlay_doc_destroy(doc);
        }

        auto pdesc = inlay_portal_desc_default();
        pdesc.width = 200u;
        pdesc.height = 120u;
        InlayPortal *portal = inlay_portal_create(ctx, &pdesc);
        auto *s = inlay_surface_create(ctx, &desc);
        if (portal && s) {
            ok &= check(inlay_surface_bind_portal(s, ETCH_STR_LIT("p1_p"), portal), "W4P1-3 bind portal");
            static const char kPortalMsg[] = R"JS(
export function render() {
  return <Portal name="p1_p" width={200} height={120} onMessage={(m) => { state.lastMsg = String(m); }} />;
}
)JS";
            ok &= check(inlay_surface_set_script(s, {kPortalMsg, uint32_t(sizeof(kPortalMsg) - 1u), true}),
                        "W4P1-3 portal onMessage script loads");
            step(s);
            // Send malformed JSON starting with '{' — must be quoted as string rather than failing JSON parse!
            ok &= check(inlay_portal_post_message(portal, ETCH_STR_LIT("{broken json")),
                        "W4P1-3 post malformed JSON to mock portal");
            step(s); step(s);
            const EtchStr js = inlay_surface_state_json(s);
            ok &= check(!inlay_surface_stats(s).has_error && js.chars &&
                        std::strstr(js.chars, "\"lastMsg\":\"{broken json\"") != nullptr,
                        "W4P1-3 <Portal onMessage> quotes invalid JSON starting with '{' cleanly");
        }
        inlay_surface_destroy(s);
        inlay_portal_destroy(portal);
    }

    // 4. <ErrorBoundary> inside memo() + InlayModel MOVE scroll replay + ring wrap-around guard
    {
        auto *s = inlay_surface_create(ctx, &desc);
        static const char kEbMemo[] = R"JS(
function Inner({ bad }) {
  if (bad) throw new Error('inner_eb_boom');
  return <Text id="eb_in">OK</Text>;
}
const MemoEb = memo(function MemoEb({ bad }) {
  return <ErrorBoundary fallback={() => <Text id="eb_caught">CAUGHT_IN_MEMO</Text>}><Inner bad={bad} /></ErrorBoundary>;
});
export function onEvent(name) {
  if (name === 'noop') state.n = (state.n || 0) + 1;
  if (name === 'boom') state.bad = true;
}
export function render(st) {
  return <Col><MemoEb bad={!!st.bad} /><Text>{String(st.n || 0)}</Text></Col>;
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kEbMemo, uint32_t(sizeof(kEbMemo) - 1u), true}),
                    "W4P1-4 ErrorBoundary inside memo script loads");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("noop"), ETCH_STR_LIT("null")), "W4P1-4 memo hit noop");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("boom"), ETCH_STR_LIT("null")), "W4P1-4 trigger error inside memo");
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const auto *caught = find_node_by_id(nodes, cnt, "eb_caught");
        ok &= check(caught && str_eq(caught->text, "CAUGHT_IN_MEMO"),
                    "W4P1-4 ErrorBoundary inside memo() survives memo cache hits");
        inlay_surface_destroy(s);

        // InlayModel MOVE scroll anchor replay + >16 ring wrap-around safety
        auto read_row = [](uint32_t idx, InlayModelRow *out, void *) -> bool {
            static char labels[64][16];
            std::snprintf(labels[idx % 64u], 16u, "Row %u", idx);
            out->row_id = idx + 1u;
            out->label = {labels[idx % 64u], uint32_t(std::strlen(labels[idx % 64u])), false};
            return true;
        };
        InlayModel *model = inlay_model_create(read_row, nullptr);
        auto *ms = inlay_surface_create(ctx, &desc);
        if (model && ms) {
            inlay_model_set_count(model, 50u);
            ok &= check(inlay_surface_bind_model(ms, ETCH_STR_LIT("m_move"), model), "W4P1-4 bind model");
            static const char kModelList[] = R"JS(
export function render() {
  return <VirtualList id="vl_move" model="m_move" itemHeight={24} width={240} height={120} />;
}
)JS";
            ok &= check(inlay_surface_set_script(ms, {kModelList, uint32_t(sizeof(kModelList) - 1u), true}),
                        "W4P1-4 VirtualList model script loads");
            step(ms); step(ms);
            uint32_t mcnt = 0u;
            const auto *mnodes = inlay_surface_nodes(ms, &mcnt);
            const uint32_t vl_eid = find_surface_eid(mnodes, mcnt, view.id, "vl_move");
            etch_set_virtual_list_scroll_offset(vl_eid, 240.0, true); // row 10 visible
            step(ms);
            // Move 3 rows from index 20 (below row 10) to index 2 (above row 10) -> anchor shifts +3 rows (+72px)!
            inlay_model_notify_move(model, 20u, 2u, 3u);
            step(ms);
            const double after_move_y = etch_virtual_list_scroll_offset(vl_eid);
            ok &= check(std::fabs(after_move_y - 312.0) < 2.0,
                        "W4P1-4 InlayModel MOVE below->above anchor shifts scroll offset by +3 rows");
            // Ring wrap-around: >16 inserts before next frame must NOT blindly apply truncated delta!
            for (int ri = 0; ri < 20; ++ri) inlay_model_notify_insert(model, 0u, 1u);
            step(ms);
            const double after_wrap_y = etch_virtual_list_scroll_offset(vl_eid);
            ok &= check(std::fabs(after_wrap_y - 312.0) < 2.0,
                        "W4P1-4 InlayModel ring wrap-around (>16 changes) suppresses partial blind delta");
        }
        inlay_surface_destroy(ms);
        inlay_model_destroy(model);
    }

    // 5. Packaged .inlaybundle v2 PNG rendered by both <Avatar> and <Doc> without host image_resolver_fn
    {
        // Minimal valid 1x1 red RGBA PNG (69 bytes)
        static const uint8_t kTinyPng[] = {
            0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A, 0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,
            0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01, 0x08,0x06,0x00,0x00,0x00,0x1F,0x15,0xC4,
            0x89,0x00,0x00,0x00,0x0D,0x49,0x44,0x41, 0x54,0x78,0x9C,0x63,0xF8,0xCF,0xC0,0xF0,
            0x1F,0x00,0x05,0x00,0x01,0xFF,0x89,0x99, 0x3D,0x1D,0x00,0x00,0x00,0x00,0x49,0x45,
            0x4E,0x44,0xAE,0x42,0x60,0x82
        };
        static const char kPkgImgApp[] =
            "export function render(){return <Col width={240} height={160}>"
            "<Avatar id=\"av_pkg\" src=\"assets/red.png\" size={32} />"
            "<Doc id=\"doc_pkg\" width={200} height={80} markdown=\"![pic](assets/red.png)\" />"
            "</Col>;}";
        const uint32_t elen = 7u, slen = uint32_t(sizeof(kPkgImgApp) - 1u);
        const uint32_t ilen = 14u, plen = uint32_t(sizeof(kTinyPng));
        const size_t tot = inlay_bundle::header_bytes +
                           inlay_bundle::record_bytes + elen + slen +
                           inlay_bundle::record_bytes + ilen + plen;
        auto *buf = static_cast<unsigned char *>(std::malloc(tot));
        auto *s = inlay_surface_create(ctx, &desc);
        if (buf && s) {
            size_t p = 0u;
            auto put32 = [&](uint32_t v) {
                buf[p++] = uint8_t(v); buf[p++] = uint8_t(v >> 8);
                buf[p++] = uint8_t(v >> 16); buf[p++] = uint8_t(v >> 24);
            };
            std::memcpy(buf, inlay_bundle::magic, 4u); p = 4u;
            put32(inlay_bundle::version); put32(0u); put32(2u); put32(0u);
            std::memset(buf + p, 0, inlay_bundle::digest_bytes); p += inlay_bundle::digest_bytes;
            put32(elen); put32(slen); put32(inlay_bundle::RecordModule);
            std::memcpy(buf + p, "app.tsx", elen); p += elen;
            std::memcpy(buf + p, kPkgImgApp, slen); p += slen;
            put32(ilen); put32(plen); put32(inlay_bundle::RecordImage);
            std::memcpy(buf + p, "assets/red.png", ilen); p += ilen;
            std::memcpy(buf + p, kTinyPng, plen); p += plen;
            uint8_t digest[inlay_bundle::digest_bytes] = {};
            inlay_bundle::compute_bundle_digest(buf, p, digest);
            std::memcpy(buf + inlay_bundle::digest_offset, digest, sizeof(digest));
            ok &= check(inlay_surface_load_bundle(s, buf, p), "W4P1-5 load v2 bundle with PNG for Avatar & Doc");
            step(s); step(s);
            uint32_t img_prims = 0u;
            const uint32_t pcnt = etch_frame_prim_count(ctx);
            for (uint32_t pi = 0u; pi < pcnt; ++pi) {
                EtchPrim prim = {};
                if (etch_get_frame_prim(ctx, pi, &prim) && (prim.style.x & 15u) == uint32_t(ETCH_PRIM_TEXTURE)) ++img_prims;
            }
            ok &= check(img_prims >= 2u,
                        "W4P1-5 packaged .inlaybundle v2 image renders in BOTH <Avatar> and <Doc> without host resolver");
        }
        inlay_surface_destroy(s);
        std::free(buf);
    }

    etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
    return ok;
}

bool test_wave4_p2_caps_and_fastpath(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    bool ok = true;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("w4p2_view");
    view.width_px = 4096.f;
    view.height_px = 2400.f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 4096u;
    frame.viewport_h = 2400u;
    frame.dt_seconds = 1.f / 60.f;

    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto click_pt = [&](InlaySurface *s, float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        frame.pointer_down = false; step(s);
        step(s);
    };
    auto has_text = [](InlaySurface *s, const char *needle) {
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const size_t nlen = std::strlen(needle);
        for (uint32_t i = 0u; i < cnt; ++i) {
            if (nodes[i].text.chars && nodes[i].text.length == nlen &&
                std::memcmp(nodes[i].text.chars, needle, nlen) == 0) {
                return true;
            }
        }
        return false;
    };

    // 1. NativeVNode zero-alloc fast path preserves nested components, props.actions, and ErrorBoundary
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "W4P2-1 create surface");
        if (s) {
            static const char kScript[] = R"TSX(
                function Inner({ label }: { label: string }) {
                    return <Text id="inner_txt">{label}</Text>;
                }
                function ActBtn() {
                    return <Button id="act_btn">Act</Button>;
                }
                function Boom() {
                    throw new Error('boom');
                }
                export function render() {
                    const pure = <Col><Box><Text>Pure</Text></Box></Col>;
                    const withChild = <Col><Inner label="NestedOK" /></Col>;
                    const withAct = <Box actions={<ActBtn />} />;
                    const cPure = globalThis.__inlay_vnode_clean(pure);
                    const cChild = globalThis.__inlay_vnode_clean(withChild);
                    const cAct = globalThis.__inlay_vnode_clean(withAct);
                    return (
                        <Col width={400} height={300}>
                            <Text>{`clean:${cPure}:${cChild}:${cAct}`}</Text>
                            {pure}
                            {withChild}
                            <ErrorBoundary fallback={() => <Text>EB_CAUGHT_OK</Text>}>
                                <Col><Boom /></Col>
                            </ErrorBoundary>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                        "W4P2-1 load NativeVNode fast-path script");
            step(s);
            ok &= check(has_text(s, "clean:true:false:false"),
                        "W4P2-1 __inlay_vnode_clean accepts pure NativeVNode and rejects nested fn / props.actions");
            ok &= check(has_text(s, "Pure") && has_text(s, "NestedOK") && has_text(s, "EB_CAUGHT_OK"),
                        "W4P2-1 __inlay_resolve renders pure NativeVNode, nested component, and ErrorBoundary");
        }
        inlay_surface_destroy(s);
    }

    // 2. <Tabs> beyond 16 disabled mask and beyond 64 rendered tabs
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kScript[] = R"TSX(
                export function render() {
                    const [active, setActive] = useState(75);
                    const items = [];
                    for (let i = 0; i < 80; ++i) {
                        items.push({ label: 'T' + i, disabled: (i === 20 || i === 70) });
                    }
                    return (
                        <Col width={4000} height={120}>
                            <Tabs id="tabs80" items={items} value={active} onChange={(v: number) => setActive(v)} />
                            <Text>{`tab_active:${active}`}</Text>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                        "W4P2-2 load 80-tab script");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t tabs_eid = find_surface_eid(nodes, cnt, view.id, "tabs80");
            const uint32_t tid20 = etch_id_index(tabs_eid, 0x7AB0u + 20u);
            const uint32_t tid70 = etch_id_index(tabs_eid, 0x7AB0u + 70u);
            const uint32_t tid72 = etch_id_index(tabs_eid, 0x7AB0u + 72u);
            const EtchRect b20 = etch_element_bounds(tid20);
            const EtchRect b70 = etch_element_bounds(tid70);
            const EtchRect b72 = etch_element_bounds(tid72);
            const bool have_bounds = (b20.w > 0.f && b70.w > 0.f && b72.w > 0.f);
            ok &= check(have_bounds, "W4P2-2 <Tabs> renders items past 64 (indices 20, 70, 72 all laid out)");
            if (have_bounds) {
                click_pt(s, b20.x + b20.w * 0.5f, b20.y + b20.h * 0.5f);
                click_pt(s, b70.x + b70.w * 0.5f, b70.y + b70.h * 0.5f);
                ok &= check(has_text(s, "tab_active:75"),
                            "W4P2-2 disabled tabs at indices 20 and 70 (past old 16-bit mask) block activation");
                click_pt(s, b72.x + b72.w * 0.5f, b72.y + b72.h * 0.5f);
                ok &= check(has_text(s, "tab_active:72"),
                            "W4P2-2 enabled tab at index 72 (past old 64 cap) activates cleanly");
            }
        }
        inlay_surface_destroy(s);
    }

    // 3. <ToggleGroup multiple> beyond 32 items
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kScript[] = R"TSX(
                export function render() {
                    const [vals, setVals] = useState<string[]>(['v0', 'v35']);
                    const items = [];
                    for (let i = 0; i < 40; ++i) items.push({ label: 'I' + i, value: 'v' + i });
                    return (
                        <Col width={4000} height={120}>
                            <ToggleGroup id="tg40" multiple items={items} values={vals} onChange={(v: string[]) => setVals(v)} />
                            <Text>{`tg:${vals.join(',')}`}</Text>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                        "W4P2-3 load 40-item ToggleGroup");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t tg_eid = find_surface_eid(nodes, cnt, view.id, "tg40");
            const uint32_t seg36 = etch_id_index(tg_eid, etch_id("v36"));
            const EtchRect b36 = etch_element_bounds(seg36);
            ok &= check(b36.w > 0.f && b36.h > 0.f, "W4P2-3 <ToggleGroup> renders item #36 past 32 cap");
            if (b36.w > 0.f) {
                click_pt(s, b36.x + b36.w * 0.5f, b36.y + b36.h * 0.5f);
                ok &= check(has_text(s, "tg:v0,v35,v36"),
                            "W4P2-3 <ToggleGroup multiple> toggles index 36 preserving index 0 and 35");
            }
        }
        inlay_surface_destroy(s);
    }

    // 4. <Menu> >64 items, <DockSpace> >32 panes, and composable <Table> >32 inferred cols + idle sort cache
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kScript[] = R"TSX(
                export function render() {
                    const [picked, setPicked] = useState('none');
                    const menuItems = [];
                    for (let i = 0; i < 70; ++i) {
                        menuItems.push(<MenuItem key={i} id={`mi_${i}`} onClick={() => setPicked('M' + i)}>{'Item ' + i}</MenuItem>);
                    }
                    const dockPanes = [];
                    for (let i = 0; i < 36; ++i) {
                        dockPanes.push(<DockPane key={i} id={`dp_${i}`} title={'P' + i}><Text>{'Pane ' + i}</Text></DockPane>);
                    }
                    const cells = [];
                    for (let i = 0; i < 40; ++i) {
                        cells.push(<TableCell key={i} id={`tc_${i}`}><Text>{'C' + i}</Text></TableCell>);
                    }
                    const tcols = [{ key: 'k', title: 'K', sortable: true }, { key: 'v', title: 'V', numeric: true, sortable: true }];
                    const trows = [{ k: 'b', v: '20' }, { k: 'a', v: '10' }, { k: 'c', v: '30' }];
                    return (
                        <Col width={2400} height={2200}>
                            <Text>{`picked:${picked}`}</Text>
                            <DropdownMenu id="menu70" open={true}>
                                <Button id="m70_trig">Open</Button>
                                {menuItems}
                            </DropdownMenu>
                            <DockSpace id="dock36" width={600} height={200}>{dockPanes}</DockSpace>
                            <Table id="tbl40" width={2000}><TableRow>{cells}</TableRow></Table>
                            <Table id="tbl_sort" width={400} height={160} columns={tcols} rows={trows} sortColumn={1} />
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}),
                        "W4P2-4 load >64 Menu, >32 DockSpace, >32 Table cols");
            step(s);
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t mi68_eid = find_surface_eid(nodes, cnt, view.id, "mi_68");
            const uint32_t tc39 = find_surface_eid(nodes, cnt, view.id, "tc_39");
            const EtchRect b_tc39 = etch_element_bounds(tc39);
            ok &= check(b_tc39.w > 0.f && b_tc39.h > 0.f,
                        "W4P2-4 composable <Table> lays out inferred column #39 past old 32 cap");
            const EtchRect b_mi68 = etch_element_bounds(mi68_eid);
            ok &= check(b_mi68.w > 0.f && b_mi68.h > 0.f,
                        "W4P2-4 composable <DropdownMenu> lays out MenuItem #68 past old 64 cap");
            const InlaySurfaceStats st = inlay_surface_stats(s);
            ok &= check(!st.has_error && st.node_count > 140u,
                        "W4P2-4 >32 DockPane & idle sortable Table survive multi-frame draw cleanly");
        }
        inlay_surface_destroy(s);
    }

    return ok;
}

bool test_wave4b_logic_audit_fixes(EtchContext *ctx, InlaySurfaceDesc desc) {
    bool ok = true;
    desc.max_tick_ms = 80.0f;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 800;
    frame.viewport_h = 600;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("wave4b_audit_fixes");
    view.width_px = 800.f;
    view.height_px = 600.f;

    auto step = [&](InlaySurface *s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto click_pt = [&](InlaySurface *s, float x, float y) {
        frame.pointer_pos = {x, y};
        frame.pointer_down = false; step(s);
        frame.pointer_down = true;  step(s);
        frame.pointer_down = false; step(s);
        step(s);
    };
    auto has_text = [](InlaySurface *s, const char *needle) {
        uint32_t cnt = 0u;
        const auto *nodes = inlay_surface_nodes(s, &cnt);
        const size_t nlen = std::strlen(needle);
        for (uint32_t i = 0u; i < cnt; ++i) {
            if (nodes[i].text.chars && nodes[i].text.length == nlen &&
                std::memcmp(nodes[i].text.chars, needle, nlen) == 0) {
                return true;
            }
        }
        return false;
    };

    // 1. Props Proxy `has` trap growing NativeVNode pool during __inlay_vnode_clean
    {
        auto *s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "W4B-1 create surface");
        if (s) {
            static const char kProxyScript[] = R"TSX(
                function InnerComp() { return <Text>InnerProxyComp</Text>; }
                export function render() {
                    const keep: unknown[] = [];
                    const growingProps = new Proxy({}, {
                        has(target, prop) {
                            for (let i = 0; i < 200; ++i) {
                                keep.push(<Box><Text>{'grow_' + i}</Text></Box>);
                            }
                            return prop in target;
                        }
                    });
                    const pureProxied = h('box', growingProps, <Text>ProxyPureOK</Text>);
                    const dirtyProxied = h('box', growingProps, <InnerComp />);
                    const cPure = globalThis.__inlay_vnode_clean(pureProxied);
                    const cDirty = globalThis.__inlay_vnode_clean(dirtyProxied);
                    return (
                        <Col width={400} height={200}>
                            <Text>{`proxy_clean:${cPure}:${cDirty}`}</Text>
                            {pureProxied}
                            {dirtyProxied}
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kProxyScript, uint32_t(sizeof(kProxyScript) - 1u), true}),
                        "W4B-1 load props Proxy VNodePool growth script");
            step(s);
            ok &= check(has_text(s, "proxy_clean:true:false"),
                        "W4B-1 __inlay_vnode_clean survives props Proxy growing VNodePool");
            ok &= check(has_text(s, "ProxyPureOK") && has_text(s, "InnerProxyComp"),
                        "W4B-1 proxied VNode children remain retained across pool reallocation");
        }
        inlay_surface_destroy(s);
    }

    // 2. Editable <DiffView> preserves unsynced user edits across light/dark theme switch
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            const EtchTheme light_th = etch_theme_light();
            const EtchTheme dark_th = etch_theme_dark();
            etch_set_theme(&light_th, ctx);
            static const char kDiffScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    return (
                        <Col width={720} height={260}>
                            <DiffView
                                id="dv_theme_edit"
                                editable={true}
                                mode="split"
                                oldText={"alpha\nbeta"}
                                newText={"alpha\ngamma"}
                                onChange={(txt: string) => { s.edited = txt; }}
                                width={700}
                                height={220}
                            />
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kDiffScript, uint32_t(sizeof(kDiffScript) - 1u), true}),
                        "W4B-2 load editable DiffView script");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t dv_eid = find_surface_eid(nodes, cnt, view.id, "dv_theme_edit");
            const uint32_t right_id = etch_id_index(dv_eid, 0xDF02u);
            const EtchRect rb = etch_element_bounds(right_id);
            ok &= check(rb.w > 20.f && rb.h > 20.f, "W4B-2 editable DiffView right editor laid out");
            if (rb.w > 20.f) {
                click_pt(s, rb.x + rb.w * 0.5f, rb.y + 18.f);
                SDL_Event tev = {};
                tev.type = SDL_EVENT_TEXT_INPUT;
                tev.text.text = "FIRST";
                etch_process_event(ctx, &tev);
                step(s);
                step(s);
                const EtchStr sj1 = inlay_surface_state_json(s);
                ok &= check(sj1.chars && std::strstr(sj1.chars, "FIRST") != nullptr,
                            "W4B-2 editable DiffView records initial unsynced edit");

                // Switch light -> dark WITHOUT syncing newText prop; unsynced edit MUST survive!
                etch_set_theme(&dark_th, ctx);
                step(s);
                step(s);
                SDL_Event tev2 = {};
                tev2.type = SDL_EVENT_TEXT_INPUT;
                tev2.text.text = "_SECOND";
                etch_process_event(ctx, &tev2);
                step(s);
                step(s);
                const EtchStr sj2 = inlay_surface_state_json(s);
                ok &= check(sj2.chars && std::strstr(sj2.chars, "FIRST") != nullptr &&
                                std::strstr(sj2.chars, "_SECOND") != nullptr,
                            "W4B-2 dark theme toggle preserves unsynced editable DiffView buffer");
            }
            etch_set_theme(&light_th, ctx);
        }
        inlay_surface_destroy(s);
    }

    // 3. 65 simultaneously rendered timed <Toast> widgets all fire without LRU thrashing
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kToastScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    const fired = (s.fired as Record<string, number>) || {};
                    const items = [];
                    for (let i = 0; i < 65; ++i) {
                        const key = 't' + i;
                        items.push(
                            <Toast
                                key={key}
                                id={key}
                                open={!fired[key]}
                                durationMs={20}
                                text={'Toast ' + i}
                                onDismiss={() => {
                                    const next = Object.assign({}, (s.fired as Record<string, number>) || {});
                                    next[key] = 1;
                                    s.fired = next;
                                    s.firedCount = Object.keys(next).length;
                                }}
                            />
                        );
                    }
                    return <Col width={400} height={200}>{items}</Col>;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kToastScript, uint32_t(sizeof(kToastScript) - 1u), true}),
                        "W4B-3 load 65 simultaneous timed Toasts script");
            bool all_fired = false;
            for (int iter = 0; iter < 50; ++iter) {
                step(s);
                const EtchStr sj = inlay_surface_state_json(s);
                if (sj.chars && std::strstr(sj.chars, "\"firedCount\":65") != nullptr) {
                    all_fired = true;
                    break;
                }
                SDL_Delay(5u);
            }
            ok &= check(all_fired, "W4B-3 all 65 simultaneous timed toasts dismiss without evicting toast 0 / 64");
        }
        inlay_surface_destroy(s);
    }

    // 4 & 5. <Text disabled onClick> blocks clicks; <Text onHover> fires without onClick & stays passive to parent clicks
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kTextScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    return (
                        <Col padding={10} gap={8} width={400} height={220}>
                            <Text id="t_dis" disabled={true} onClick={() => { s.disClicks = ((s.disClicks as number) || 0) + 1; }}>
                                Disabled Clickable Text
                            </Text>
                            <Text id="t_hov" onHover={(h: boolean) => { s.hovLog = ((s.hovLog as string) || '') + (h ? '1' : '0'); }}>
                                Hover Only Text
                            </Text>
                            <Box id="parent_clk" padding={6} onClick={() => { s.parentClicks = ((s.parentClicks as number) || 0) + 1; }}>
                                <Text id="t_hov_child" onHover={(h: boolean) => { s.childHov = h ? 1 : 0; }}>
                                    Hover Child In Clickable Box
                                </Text>
                            </Box>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kTextScript, uint32_t(sizeof(kTextScript) - 1u), true}),
                        "W4B-4/5 load Text disabled & hover-only script");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const EtchRect b_dis = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "t_dis"));
            const EtchRect b_hov = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "t_hov"));
            const EtchRect b_ch = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "t_hov_child"));
            ok &= check(b_dis.w > 10.f && b_hov.w > 10.f && b_ch.w > 10.f,
                        "W4B-4/5 text widgets laid out");
            if (b_dis.w > 10.f && b_hov.w > 10.f && b_ch.w > 10.f) {
                click_pt(s, b_dis.x + b_dis.w * 0.5f, b_dis.y + b_dis.h * 0.5f);
                // Hover enter then leave on hover-only Text
                frame.pointer_down = false;
                frame.pointer_pos = {b_hov.x + b_hov.w * 0.5f, b_hov.y + b_hov.h * 0.5f};
                step(s);
                step(s);
                frame.pointer_pos = {780.f, 580.f};
                step(s);
                step(s);
                // Click hover-only Text inside clickable parent Box -> parent click MUST fire
                click_pt(s, b_ch.x + b_ch.w * 0.5f, b_ch.y + b_ch.h * 0.5f);

                const EtchStr sj = inlay_surface_state_json(s);
                ok &= check(sj.chars && std::strstr(sj.chars, "\"disClicks\"") == nullptr,
                            "W4B-4 <Text disabled onClick> suppresses click dispatch");
                ok &= check(sj.chars && std::strstr(sj.chars, "\"hovLog\":\"10\"") != nullptr,
                            "W4B-5 <Text onHover> dispatches hover enter and leave without onClick");
                ok &= check(sj.chars && std::strstr(sj.chars, "\"parentClicks\":1") != nullptr,
                            "W4B-5 hover-only <Text> remains passive and does not steal parent Box clicks");
            }
        }
        inlay_surface_destroy(s);
    }

    // 6. <Doc onSelectionChange> UTF-8 multi-byte snap near byte 4095 emits valid UTF-8 and ZERO embedded NUL
    {
        auto bounded_contains = [](const char *hay, uint32_t hlen, const char *needle, uint32_t nlen) noexcept -> bool {
            if (!hay || !needle || nlen == 0u || nlen > hlen) return false;
            for (uint32_t i = 0u; i + nlen <= hlen; ++i) {
                if (std::memcmp(hay + i, needle, nlen) == 0) return true;
            }
            return false;
        };
        auto is_valid_utf8_bytes = [](const char *s, uint32_t len) noexcept -> bool {
            uint32_t i = 0u;
            while (i < len) {
                const uint8_t b0 = static_cast<uint8_t>(s[i]);
                if (b0 < 0x80u) {
                    ++i;
                } else if (b0 >= 0xC2u && b0 <= 0xDFu) {
                    if (i + 1u >= len) return false;
                    const uint8_t b1 = static_cast<uint8_t>(s[i + 1u]);
                    if ((b1 & 0xC0u) != 0x80u) return false;
                    i += 2u;
                } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
                    if (i + 2u >= len) return false;
                    const uint8_t b1 = static_cast<uint8_t>(s[i + 1u]);
                    const uint8_t b2 = static_cast<uint8_t>(s[i + 2u]);
                    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
                    if (b0 == 0xE0u && b1 < 0xA0u) return false; // overlong
                    if (b0 == 0xEDu && b1 >= 0xA0u) return false; // UTF-16 surrogate
                    i += 3u;
                } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
                    if (i + 3u >= len) return false;
                    const uint8_t b1 = static_cast<uint8_t>(s[i + 1u]);
                    const uint8_t b2 = static_cast<uint8_t>(s[i + 2u]);
                    const uint8_t b3 = static_cast<uint8_t>(s[i + 3u]);
                    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return false;
                    if (b0 == 0xF0u && b1 < 0x90u) return false; // overlong
                    if (b0 == 0xF4u && b1 >= 0x90u) return false; // > U+10FFFF
                    i += 4u;
                } else {
                    return false;
                }
            }
            return true;
        };

        auto *s = inlay_surface_create(ctx, &desc);
        InlayDoc *doc = inlay_doc_create(ctx, nullptr);
        if (s && doc) {
            // 4094 'a' bytes + 3-byte UTF-8 '中' (0xE4 0xB8 0xAD) spanning bytes 4094..4096 + "TAIL"
            char raw_md[4120] = {};
            std::memset(raw_md, 'a', 4094u);
            raw_md[4094] = '\xE4';
            raw_md[4095] = '\xB8';
            raw_md[4096] = '\xAD';
            std::memcpy(raw_md + 4097, "TAIL", 4u);
            const uint32_t md_len = 4101u;
            ok &= check(inlay_doc_set_utf8(doc, {raw_md, md_len, false}), "W4B-6 load 4101-byte UTF-8 boundary doc");
            ok &= check(inlay_surface_bind_document(s, ETCH_STR_LIT("u8sel_doc"), doc), "W4B-6 bind doc");

            struct SelPayloadProbe {
                bool fired;
                bool has_embedded_nul;
                bool valid_utf8;
                uint32_t payload_len;
            } probe = {};
            struct ProbeCtx {
                SelPayloadProbe *p;
                bool (*contains_fn)(const char *, uint32_t, const char *, uint32_t) noexcept;
                bool (*utf8_fn)(const char *, uint32_t) noexcept;
            } pctx = {&probe, bounded_contains, is_valid_utf8_bytes};
            ok &= check(inlay_surface_bind_action(
                            s, ETCH_STR_LIT("u8_sel"),
                            [](InlaySurface *, EtchStr payload, void *ud) noexcept {
                                auto *c = static_cast<ProbeCtx *>(ud);
                                auto *p = c->p;
                                p->fired = true;
                                p->payload_len = payload.length;
                                if (payload.chars && payload.length > 0u) {
                                    if (std::memchr(payload.chars, '\0', payload.length) != nullptr ||
                                        c->contains_fn(payload.chars, payload.length, "\\u0000", 6u)) {
                                        p->has_embedded_nul = true;
                                    }
                                    p->valid_utf8 = c->utf8_fn(payload.chars, payload.length);
                                }
                            },
                            &pctx),
                        "W4B-6 bind selection action");

            static const char kDocScript[] = R"TSX(
                export function render() {
                    return <Doc id="doc_u8" document="u8sel_doc" width={520} height={240} onSelectionChange="u8_sel" />;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kDocScript, uint32_t(sizeof(kDocScript) - 1u), true}),
                        "W4B-6 load Doc selection script");
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t doc_eid = find_surface_eid(nodes, cnt, view.id, "doc_u8");
            const uint32_t doc_vid = etch_id_index(doc_eid, 0xD0C0u);
            inlay_doc_view_set_selection(doc, doc_vid, 0u, md_len);
            step(s);
            ok &= check(probe.fired && probe.payload_len > 8000u && !probe.has_embedded_nul && probe.valid_utf8,
                        "W4B-6 <Doc onSelectionChange> UTF-8 boundary snap at byte 4095 emits valid UTF-8 and zero NUL");

            // Direct API check on both 1-of-3 and 2-of-3 UTF-8 boundary splits for copy_markdown & copy_html.
            char md_out[4096] = {};
            (void)inlay_doc_view_copy_markdown(doc, doc_vid, md_out, sizeof(md_out));
            const uint32_t md_out_len = static_cast<uint32_t>(std::strlen(md_out));
            ok &= check(md_out_len == 4094u && is_valid_utf8_bytes(md_out, md_out_len),
                        "W4B-6 inlay_doc_view_copy_markdown snaps 1-of-3 split UTF-8 at byte 4095");
            char md_out2[4097] = {};
            (void)inlay_doc_view_copy_markdown(doc, doc_vid, md_out2, sizeof(md_out2));
            const uint32_t md_out2_len = static_cast<uint32_t>(std::strlen(md_out2));
            ok &= check(md_out2_len == 4094u && is_valid_utf8_bytes(md_out2, md_out2_len),
                        "W4B-6 inlay_doc_view_copy_markdown snaps 2-of-3 split UTF-8 at byte 4096");
            char html_out[4099] = {}; // "<p>" (3 bytes) + 4094 'a' = 4097 -> byte 4097 is 0xE4 (1-of-3 split at cap-1=4098)
            (void)inlay_doc_view_copy_html(doc, doc_vid, html_out, sizeof(html_out));
            const uint32_t html_out_len = static_cast<uint32_t>(std::strlen(html_out));
            ok &= check(html_out_len == 4097u && is_valid_utf8_bytes(html_out, html_out_len),
                        "W4B-6 inlay_doc_view_copy_html snaps split UTF-8 at truncation boundary");

            inlay_surface_bind_document(s, ETCH_STR_LIT("u8sel_doc"), nullptr);
        }
        if (doc) inlay_doc_destroy(doc);
        if (s) inlay_surface_destroy(s);
    }

    // 7. ring-0, focus:ring-0, and focus-within:ring-0 suppress ring shadows while unset width still defaults to 2px
    {
        struct Stroke { uint32_t color = 0, width = 0, shadows = 0; };
        auto measure_prims = [&](const char *tsx_src, const char *focus_id, Stroke* stroke = nullptr) -> uint32_t {
            auto *s = inlay_surface_create(ctx, &desc);
            if (!s) return UINT32_MAX;
            const bool loaded = inlay_surface_set_script(s, {tsx_src, uint32_t(std::strlen(tsx_src)), true});
            if (!loaded) { inlay_surface_destroy(s); return UINT32_MAX; }
            step(s);
            step(s);
            if (focus_id) {
                uint32_t cnt = 0u;
                const auto *nodes = inlay_surface_nodes(s, &cnt);
                const uint32_t fid = find_surface_eid(nodes, cnt, view.id, focus_id);
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_request_focus(fid);
                etch_end_frame(ctx);
                step(s);
                step(s);
            }
            const uint32_t prims = etch_frame_prim_count(ctx);
            if (stroke) {
                for (uint32_t i = 0; i < prims; ++i) {
                    EtchPrim p{};
                    if (!etch_get_frame_prim(ctx, i, &p)) continue;
                    if ((p.style.x & 15u) == ETCH_PRIM_SHADOW) ++stroke->shadows;
                    if ((p.style.x & 15u) == ETCH_PRIM_RECT && p.bounds.z == 140.f && p.bounds.w == 32.f) {
                        stroke->color = p.style.z;
                        stroke->width = p.style.w & 0xFFFFu;
                    }
                }
            }
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_request_focus(0u);
            etch_end_frame(ctx);
            inlay_surface_destroy(s);
            return prims;
        };

        const uint32_t p_plain = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} bg='#334455' width={80} height={24} /></Col>;}",
            nullptr);
        const uint32_t p_plain_foc = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} bg='#334455' width={80} height={24} /></Col>;}",
            "b");
        const uint32_t p_ring0 = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} cls='ring-2 ring-danger ring-0' bg='#334455' width={80} height={24} /></Col>;}",
            nullptr);
        const uint32_t p_ring_def = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} cls='ring-danger' bg='#334455' width={80} height={24} /></Col>;}",
            nullptr);
        const uint32_t p_fring0 = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} cls='focus:ring-danger focus:ring-0' bg='#334455' width={80} height={24} /></Col>;}",
            "b");
        const uint32_t p_fring_def = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='b' onClick={() => {}} cls='focus:ring-danger' bg='#334455' width={80} height={24} /></Col>;}",
            "b");
        const uint32_t p_fw_zero = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='p' cls='focus-within:ring-danger focus-within:ring-0' bg='#334455' width={100} height={36}><Box id='c' onClick={() => {}} width={40} height={16} /></Box></Col>;}",
            "c");
        const uint32_t p_fw_def = measure_prims(
            "export function render(){return <Col padding={12} width={200} height={80}><Box id='p' cls='focus-within:ring-danger' bg='#334455' width={100} height={36}><Box id='c' onClick={() => {}} width={40} height={16} /></Box></Col>;}",
            "c");

        ok &= check(p_plain != UINT32_MAX && p_ring0 == p_plain && p_ring_def > p_plain,
                    "W4B-7 ring-0 suppresses static ring while ring-danger defaults to 2px");
        ok &= check(p_fring0 == p_plain_foc && p_fring_def > p_plain_foc,
                    "W4B-7 focus:ring-0 suppresses focus ring while focus:ring-danger defaults to 2px");
        ok &= check(p_fw_def > p_fw_zero,
                    "W4B-7 focus-within:ring-0 suppresses ring relative to focus-within:ring-danger");

        Stroke normal_stroke, override_stroke;
        const uint32_t p_inp_def = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' width={140} height={32} /></Col>;}",
            "inp", &normal_stroke);
        const uint32_t p_inp_fring0 = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' cls='focus:ring-0' width={140} height={32} /></Col>;}",
            "inp");
        const uint32_t p_inp_ring0 = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' cls='ring-0' width={140} height={32} /></Col>;}",
            "inp");
        const uint32_t p_inp_bare = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' variant='bare' width={140} height={32} /></Col>;}",
            "inp");
        const uint32_t p_inp_bare_cls = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' cls='border-0 bg-transparent focus:ring-0' width={140} height={32} /></Col>;}",
            "inp");
        const uint32_t p_inp_override = measure_prims(
            "export function render(){return <Col padding={12} width={220} height={80}><Input id='inp' value='hi' cls='ring-0 focus:ring-3 focus:ring-danger' width={140} height={32} /></Col>;}",
            "inp", &override_stroke);
        const auto palette = etch_get_theme(ctx);
        ok &= check(p_inp_def != UINT32_MAX && p_inp_fring0 == p_inp_def && p_inp_ring0 == p_inp_fring0 &&
                    !normal_stroke.shadows && normal_stroke.width && normal_stroke.color == etch_color_pack_rgba8(palette.accent),
                    "Input defaults to a crisp accent border, also with ring-0");
        ok &= check(p_inp_bare_cls == p_inp_bare && p_inp_override == p_inp_def && !override_stroke.shadows &&
                    override_stroke.color == etch_color_pack_rgba8(palette.danger) && override_stroke.width > normal_stroke.width,
                    "Bare inputs match explicit zero styles; a focus ring overrides ring-0 with its color and width");
    }

    // 8. Props-free native <Text> with object key that reallocates VNodePool during key coercion
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kObjKeyScript[] = R"TSX(
                const sink: unknown[] = [];
                export function render() {
                    let targetNode: unknown = null;
                    const evilKey = {
                        toString() {
                            for (let i = 0; i < 1024; ++i) {
                                sink.push(<Text>{'pad_' + i}</Text>);
                            }
                            if (targetNode) {
                                // Access props getter which frees internal vn.key slot during coercion.
                                void (targetNode as Record<string, unknown>).props;
                            }
                            return 'stable_reallocated_key';
                        }
                    };
                    targetNode = <Text key={evilKey}>SURVIVED_VNODE_REALLOC</Text>;
                    return <Col width={320} height={80}>{targetNode}</Col>;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kObjKeyScript, uint32_t(sizeof(kObjKeyScript) - 1u), true}),
                        "Native Text object key reallocating VNodePool loads cleanly");
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            bool found_text = false;
            for (uint32_t i = 0u; i < cnt && nodes; ++i) {
                if (nodes[i].text.length == 22u &&
                    std::memcmp(nodes[i].text.chars, "SURVIVED_VNODE_REALLOC", 22u) == 0) {
                    found_text = true;
                    break;
                }
            }
            ok &= check(found_text && !inlay_surface_stats(s).has_error,
                        "Native Text object key retains children text across VNodePool reallocation");
        }
        inlay_surface_destroy(s);
    }

    // 9. Prepending a 65th open keyed <Toast> preserves existing 64 timers instead of cascading eviction
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kPrependToastScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    const fired = (s.fired as Record<string, number>) || {};
                    const items = [];
                    if (s.prepended) {
                        items.push(
                            <Toast
                                key="t_prepended"
                                id="t_prepended"
                                open={!fired['t_prepended']}
                                durationMs={5000}
                                text="Prepended"
                                onDismiss={() => {
                                    const next = Object.assign({}, (s.fired as Record<string, number>) || {});
                                    next['t_prepended'] = 1;
                                    s.fired = next;
                                    s.prependedFired = 1;
                                }}
                            />
                        );
                    }
                    for (let i = 0; i < 64; ++i) {
                        const key = 'old_' + i;
                        items.push(
                            <Toast
                                key={key}
                                id={key}
                                open={!fired[key]}
                                durationMs={600}
                                text={'Old ' + i}
                                onDismiss={() => {
                                    const next = Object.assign({}, (s.fired as Record<string, number>) || {});
                                    next[key] = 1;
                                    s.fired = next;
                                    s.oldFired = ((s.oldFired as number) || 0) + 1;
                                }}
                            />
                        );
                    }
                    return <Col width={400} height={200}>{items}</Col>;
                }
                export function onEvent(name: string, _payload: unknown, s: Record<string, unknown>) {
                    if (name === 'prepend') s.prepended = true;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kPrependToastScript, uint32_t(sizeof(kPrependToastScript) - 1u), true}),
                        "Prepend 65th Toast script loads");
            const uint64_t toast_t0 = SDL_GetTicks();
            step(s);
            SDL_Delay(200u);
            step(s);
            const EtchStr sj_mid = inlay_surface_state_json(s);
            ok &= check(sj_mid.chars && std::strstr(sj_mid.chars, "\"oldFired\"") == nullptr,
                        "64 existing toasts have not expired yet at 200ms");
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("prepend"), ETCH_STR_LIT("null")),
                        "Prepend 65th toast before existing 64");
            step(s);
            const uint64_t elapsed_ms = SDL_GetTicks() - toast_t0;
            if (elapsed_ms < 660u) {
                SDL_Delay(static_cast<Uint32>(660u - elapsed_ms));
            }
            step(s);
            step(s);
            const EtchStr sj_end = inlay_surface_state_json(s);
            ok &= check(sj_end.chars && std::strstr(sj_end.chars, "\"oldFired\":64") != nullptr &&
                            std::strstr(sj_end.chars, "\"prependedFired\"") == nullptr,
                        "Prepending 65th open keyed Toast preserves all 64 existing timers without restart");
        }
        inlay_surface_destroy(s);
    }

    // 10. Reopening a timed <Toast> during its exit animation resets timer & fired flag
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kReopenToastScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    const isOpen = s.open !== false;
                    return (
                        <Col width={400} height={200}>
                            <Toast
                                id="t_reopen"
                                open={isOpen}
                                durationMs={55}
                                text="Reopenable Toast"
                                onDismiss={() => {
                                    s.open = false;
                                    s.dismisses = ((s.dismisses as number) || 0) + 1;
                                }}
                            />
                        </Col>
                    );
                }
                export function onEvent(name: string, _payload: unknown, s: Record<string, unknown>) {
                    if (name === 'reopen') s.open = true;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kReopenToastScript, uint32_t(sizeof(kReopenToastScript) - 1u), true}),
                        "Reopen timed Toast during exit animation script loads");
            step(s);
            SDL_Delay(75u);
            step(s);
            step(s);
            const EtchStr sj1 = inlay_surface_state_json(s);
            ok &= check(sj1.chars && std::strstr(sj1.chars, "\"dismisses\":1") != nullptr,
                        "Timed Toast auto-dismisses first time and enters exit animation");
            // Reopen immediately on next frame while exit animation is still visible.
            ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("reopen"), ETCH_STR_LIT("null")),
                        "Reopen Toast during active exit animation");
            step(s);
            SDL_Delay(75u);
            step(s);
            step(s);
            const EtchStr sj2 = inlay_surface_state_json(s);
            ok &= check(sj2.chars && std::strstr(sj2.chars, "\"dismisses\":2") != nullptr,
                        "Reopened Toast during exit animation resets timer and auto-dismisses a second time");
        }
        inlay_surface_destroy(s);
    }

    // 11. 65 simultaneously drawn <DiffView>s preserve unsynced edits in active entries
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kDiff65Script[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    const items = [];
                    if (s.prependExtra) {
                        items.push(
                            <DiffView
                                key="dv_extra"
                                id="dv_extra"
                                mode="split"
                                oldText={"x0\nx1"}
                                newText={"x0\nx2"}
                                width={300}
                                height={40}
                            />
                        );
                    }
                    items.push(
                        <DiffView
                            key="dv_0"
                            id="dv_0"
                            editable={true}
                            mode="split"
                            oldText={"alpha\nbeta"}
                            newText={"alpha\ngamma"}
                            onChange={(txt: string) => { s.dv0Edited = txt; }}
                            width={700}
                            height={180}
                        />
                    );
                    for (let i = 1; i < 64; ++i) {
                        const key = 'dv_' + i;
                        items.push(
                            <DiffView
                                key={key}
                                id={key}
                                mode="split"
                                oldText={'a' + i}
                                newText={'b' + i}
                                width={200}
                                height={24}
                            />
                        );
                    }
                    return <Col width={720} height={560}>{items}</Col>;
                }
                export function onEvent(name: string, _payload: unknown, s: Record<string, unknown>) {
                    if (name === 'add65') s.prependExtra = true;
                }
            )TSX";
            ok &= check(inlay_surface_set_script(s, {kDiff65Script, uint32_t(sizeof(kDiff65Script) - 1u), true}),
                        "65 simultaneous DiffViews script loads");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t dv0_eid = find_surface_eid(nodes, cnt, view.id, "dv_0");
            const uint32_t right_id = etch_id_index(dv0_eid, 0xDF02u);
            const EtchRect rb = etch_element_bounds(right_id);
            ok &= check(rb.w > 20.f && rb.h > 20.f, "65 DiffViews first editable right editor laid out");
            if (rb.w > 20.f) {
                click_pt(s, rb.x + rb.w * 0.5f, rb.y + 18.f);
                SDL_Event tev = {};
                tev.type = SDL_EVENT_TEXT_INPUT;
                tev.text.text = "KEEP1";
                etch_process_event(ctx, &tev);
                step(s);
                step(s);
                const EtchStr sj1 = inlay_surface_state_json(s);
                ok &= check(sj1.chars && std::strstr(sj1.chars, "KEEP1") != nullptr,
                            "DiffView 0 records unsynced edit before 65th DiffView mounts");

                // Prepend 65th DiffView so all 65 draw simultaneously.
                ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("add65"), ETCH_STR_LIT("null")),
                            "Prepend 65th DiffView");
                step(s);
                step(s);

                // Focus dv_0 right editor and append more text — KEEP1 MUST still be present!
                const auto *nodes2 = inlay_surface_nodes(s, &cnt);
                const uint32_t dv0_eid2 = find_surface_eid(nodes2, cnt, view.id, "dv_0");
                const uint32_t right_id2 = etch_id_index(dv0_eid2, 0xDF02u);
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_request_focus(right_id2);
                etch_end_frame(ctx);
                SDL_Event tev2 = {};
                tev2.type = SDL_EVENT_TEXT_INPUT;
                tev2.text.text = "_KEEP2";
                etch_process_event(ctx, &tev2);
                step(s);
                step(s);
                const EtchStr sj2 = inlay_surface_state_json(s);
                ok &= check(sj2.chars && std::strstr(sj2.chars, "KEEP1") != nullptr &&
                                std::strstr(sj2.chars, "_KEEP2") != nullptr,
                            "65 simultaneously drawn DiffViews preserve unsynced edits without active eviction");
            }
        }
        inlay_surface_destroy(s);
    }

    // 12 & 13. <Text disabled onFocus> cannot take focus; inline rich-text <Text onHover> dispatches hover passively
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kFocusAndInlineHoverScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    return (
                        <Col padding={10} gap={10} width={480} height={240}>
                            <Text id="t_dis_foc" disabled={true} onFocus={(f: boolean) => { s.disFoc = ((s.disFoc as number) || 0) + (f ? 1 : 10); }}>
                                Disabled Focusable Text
                            </Text>
                            <Text id="t_en_foc" onFocus={(f: boolean) => { if (f) s.enFoc = ((s.enFoc as number) || 0) + 1; }}>
                                Enabled Focusable Text
                            </Text>
                            <Box id="rich_box" padding={8} onClick={() => { s.richBoxClicks = ((s.richBoxClicks as number) || 0) + 1; }}>
                                <Text id="rich_p">
                                    {'Before '}
                                    <Text id="rich_inline_hov" onHover={(h: boolean) => { s.inlineHov = ((s.inlineHov as string) || '') + (h ? '1' : '0'); }}>
                                        INLINE_HOVER
                                    </Text>
                                    {' after'}
                                </Text>
                            </Box>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(
                            s, {kFocusAndInlineHoverScript, uint32_t(sizeof(kFocusAndInlineHoverScript) - 1u), true}),
                        "Text disabled onFocus & rich-text inline onHover script loads");
            step(s);
            step(s);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const uint32_t dis_foc_eid = find_surface_eid(nodes, cnt, view.id, "t_dis_foc");
            const uint32_t en_foc_eid = find_surface_eid(nodes, cnt, view.id, "t_en_foc");
            const uint32_t inline_hov_eid = find_surface_eid(nodes, cnt, view.id, "rich_inline_hov");
            const EtchRect b_dis_foc = etch_element_bounds(dis_foc_eid);
            const EtchRect b_inline_hov = etch_element_bounds(inline_hov_eid);

            // Clicking and Tab-focusing disabled <Text onFocus> must NOT focus it; Tab must land on enabled <Text onFocus>.
            click_pt(s, b_dis_foc.x + b_dis_foc.w * 0.5f, b_dis_foc.y + b_dis_foc.h * 0.5f);
            SDL_Event tab_ev = {};
            tab_ev.type = SDL_EVENT_KEY_DOWN;
            tab_ev.key.key = SDLK_TAB;
            etch_process_event(ctx, &tab_ev);
            step(s);
            step(s);
            const bool dis_focused = etch_focused(dis_foc_eid);
            const bool en_focused = etch_focused(en_foc_eid);
            ok &= check(!dis_focused && en_focused,
                        "<Text disabled onFocus> does not take keyboard focus while enabled <Text onFocus> does");

            // Hover enter, click (must bubble to parent Box!), then hover leave on rich-text inline <Text onHover>.
            ok &= check(b_inline_hov.w > 10.f && b_inline_hov.h > 4.f,
                        "Rich-text inline <Text onHover> registers span hit region");
            if (b_inline_hov.w > 10.f && b_inline_hov.h > 4.f) {
                frame.pointer_down = false;
                frame.pointer_pos = {b_inline_hov.x + b_inline_hov.w * 0.5f, b_inline_hov.y + b_inline_hov.h * 0.5f};
                step(s);
                step(s);
                click_pt(s, b_inline_hov.x + b_inline_hov.w * 0.5f, b_inline_hov.y + b_inline_hov.h * 0.5f);
                frame.pointer_pos = {780.f, 580.f};
                step(s);
                step(s);
                const EtchStr sj = inlay_surface_state_json(s);
                ok &= check(sj.chars && std::strstr(sj.chars, "\"disFoc\"") == nullptr &&
                                std::strstr(sj.chars, "\"enFoc\":1") != nullptr,
                            "<Text disabled onFocus> suppresses focus callback while enabled dispatches");
                ok &= check(sj.chars && std::strstr(sj.chars, "\"inlineHov\":\"10\"") != nullptr,
                            "Rich-text inline <Text onHover> dispatches enter and leave transitions");
                ok &= check(sj.chars && std::strstr(sj.chars, "\"richBoxClicks\":1") != nullptr,
                            "Rich-text inline <Text onHover> remains passive and forwards click to parent Box");
            }
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_request_focus(0u);
            etch_end_frame(ctx);
        }
        inlay_surface_destroy(s);
    }

    // 14. Rich inline spans inside <Text disabled> and disabled <Link> emit neither clicks nor hover/interactive state
    {
        auto *s = inlay_surface_create(ctx, &desc);
        if (s) {
            static const char kDisabledRichSpanScript[] = R"TSX(
                export function render(s: Record<string, unknown>) {
                    return (
                        <Col padding={10} gap={10} width={480} height={240}>
                            <Text id="dis_nested_root">
                                <Text disabled={true}>
                                    <Text
                                        id="dis_nested_btn"
                                        onClick={() => { s.nestedClicks = ((s.nestedClicks as number) || 0) + 1; }}
                                        onHover={(h: boolean) => { if (h) s.nestedHover = ((s.nestedHover as number) || 0) + 1; }}
                                    >
                                        NestedDisabledClick
                                    </Text>
                                </Text>
                            </Text>
                            <Text id="dis_inner_root">
                                <Text onClick={() => { s.outerClicks = ((s.outerClicks as number) || 0) + 1; }}>
                                    <Text disabled={true}>DisabledInnerChild</Text>
                                </Text>
                            </Text>
                            <Text id="dis_link_root">
                                <Link
                                    id="dis_link_inline"
                                    disabled={true}
                                    href="https://a"
                                    onClick={() => { s.disLinkClicks = ((s.disLinkClicks as number) || 0) + 1; }}
                                    onHover={(h: boolean) => { if (h) s.disLinkHover = ((s.disLinkHover as number) || 0) + 1; }}
                                >
                                    DisabledInlineLink
                                </Link>
                            </Text>
                            <Text id="en_link_root">
                                <Link
                                    id="en_link_inline"
                                    href="https://ok"
                                    onClick={() => { s.enLinkClicks = ((s.enLinkClicks as number) || 0) + 1; }}
                                >
                                    EnabledInlineLink
                                </Link>
                            </Text>
                        </Col>
                    );
                }
            )TSX";
            ok &= check(inlay_surface_set_script(
                            s, {kDisabledRichSpanScript, uint32_t(sizeof(kDisabledRichSpanScript) - 1u), true}),
                        "Disabled nested rich span & disabled inline Link script loads");
            frame.pointer_down = false;
            frame.pointer_pos = {780.f, 580.f};
            step(s);
            step(s);
            const uint32_t base_prims = etch_frame_prim_count(ctx);
            uint32_t cnt = 0u;
            const auto *nodes = inlay_surface_nodes(s, &cnt);
            const auto text_rect = [&](const char *nid) -> EtchRect {
                const uint32_t eid = find_surface_eid(nodes, cnt, view.id, nid);
                EtchA11yNode an = {};
                if (etch_find_a11y_node(eid, &an, ctx, nullptr)) return an.bounds;
                return etch_element_bounds(eid);
            };
            const EtchRect b_nested = text_rect("dis_nested_root");
            const EtchRect b_inner = text_rect("dis_inner_root");
            const EtchRect b_dis_link = text_rect("dis_link_root");
            const EtchRect b_en_link = text_rect("en_link_root");
            const EtchRect b_dis_nested_span = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "dis_nested_btn"));
            const EtchRect b_dis_link_span = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "dis_link_inline"));
            const EtchRect b_en_link_span = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "en_link_inline"));

            ok &= check(b_nested.w > 10.f && b_inner.w > 10.f && b_dis_link.w > 10.f && b_en_link.w > 10.f,
                        "Disabled & enabled rich text roots lay out with non-zero bounds");
            ok &= check(b_dis_nested_span.w == 0.f && b_dis_link_span.w == 0.f && b_en_link_span.w > 10.f,
                        "Disabled nested span & disabled inline Link register no interactive span hitbox while enabled Link does");

            // Hover disabled inline Link: must NOT emit hover_bg primitive (prim count stays equal to baseline)
            frame.pointer_pos = {b_dis_link.x + b_dis_link.w * 0.5f, b_dis_link.y + b_dis_link.h * 0.5f};
            step(s);
            step(s);
            const uint32_t dis_link_hover_prims = etch_frame_prim_count(ctx);
            // Hover enabled inline Link: MUST emit hover_bg primitive (prim count increases over baseline)
            frame.pointer_pos = {b_en_link.x + b_en_link.w * 0.5f, b_en_link.y + b_en_link.h * 0.5f};
            step(s);
            step(s);
            const uint32_t en_link_hover_prims = etch_frame_prim_count(ctx);
            ok &= check(dis_link_hover_prims == base_prims && en_link_hover_prims > base_prims,
                        "Disabled inline Link emits no hover highlight while enabled inline Link does");

            // Click all three disabled targets, then click the enabled Link
            click_pt(s, b_nested.x + b_nested.w * 0.5f, b_nested.y + b_nested.h * 0.5f);
            click_pt(s, b_inner.x + b_inner.w * 0.5f, b_inner.y + b_inner.h * 0.5f);
            click_pt(s, b_dis_link.x + b_dis_link.w * 0.5f, b_dis_link.y + b_dis_link.h * 0.5f);
            click_pt(s, b_en_link.x + b_en_link.w * 0.5f, b_en_link.y + b_en_link.h * 0.5f);
            const EtchStr sj = inlay_surface_state_json(s);
            ok &= check(sj.chars &&
                            std::strstr(sj.chars, "\"nestedClicks\"") == nullptr &&
                            std::strstr(sj.chars, "\"nestedHover\"") == nullptr &&
                            std::strstr(sj.chars, "\"outerClicks\"") == nullptr &&
                            std::strstr(sj.chars, "\"disLinkClicks\"") == nullptr &&
                            std::strstr(sj.chars, "\"disLinkHover\"") == nullptr &&
                            std::strstr(sj.chars, "\"enLinkClicks\":1") != nullptr,
                        "Disabled nested span, disabled inner child, and disabled inline Link suppress clicks/hover while enabled Link fires");
        }
        inlay_surface_destroy(s);
    }

    return ok;
}

bool inlay_ui_apply_dev_bundle(InlaySurface*, EtchStr, EtchStr, bool);
static bool mapped_reload(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    auto* s = inlay_surface_create(ctx, &desc);
    if (!s) return false;
    constexpr auto good = ETCH_STR_LIT("export function render(){return h('text',{text:'live'});}");
    constexpr auto bad = ETCH_STR_LIT("export {};\nthrow new Error('failed candidate');");
    constexpr auto map = ETCH_STR_LIT(
        R"({"version":3,"file":"inlay:app","sourceRoot":"src","sources":["demo.tsx"],"names":[],"mappings":"AAyCO;AADN"})");
    bool ok = check(inlay_ui_apply_dev_bundle(s, good, map, false), "mapped app mounts");
    ok &= check(!inlay_ui_apply_dev_bundle(s, bad, map, false) &&
                    std::strstr(inlay_surface_error(s).chars, "src/demo.tsx:41:2") != nullptr,
                "QuickJS stack uses signed VLQ source line and column");
    uint32_t count = 0;
    const auto* nodes = inlay_surface_nodes(s, &count);
    ok &=
        check(nodes && count == 1 && nodes[0].text.length == 4 && !std::memcmp(nodes[0].text.chars, "live", 4),
              "failed mapped candidate preserves the active tree");
    constexpr auto truncated =
        ETCH_STR_LIT(R"({"version":3,"file":"inlay:app","sources":["demo"],"mappings":"g"})");
    constexpr auto wrong_source =
        ETCH_STR_LIT(R"({"version":3,"file":"inlay:app","sources":["demo"],"mappings":"ACAA"})");
    const EtchStr invalid_maps[] = {truncated, wrong_source};
    for (auto invalid : invalid_maps) {
        ok &= check(!inlay_ui_apply_dev_bundle(s, good, invalid, false) &&
                        std::strstr(inlay_surface_error(s).chars, "Invalid Source Map v3") != nullptr,
                    "malformed map rejected");
    }
    ok &= check(inlay_ui_apply_dev_bundle(s, good, map, false), "mapped app recovers after bad map");
    inlay_surface_destroy(s);
    return ok;
}

static bool test_signal_bindings(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* path) {
    InlaySurface* s = inlay_surface_create(ctx, &desc);
    bool ok = s != nullptr;
    if (!ok) return false;
    const char* source = R"JS(
        const a=createSignal(1), b=createSignal(5), pick=createSignal(true);
        let count, choose, renders=0, calls=0, effects=0, cleans=0;
        const left=createMemo(()=>a.get()*2), right=createMemo(()=>a.get()+1);
        const sum=createMemo(()=>{++calls;return left.get()+right.get()});
        const watcher=createEffect(()=>{left.get(); right.get(); ++effects;return ()=>{++cleans}});
        const Label=memo(()=>h('badge',{bindText:()=>String(sum.get())}));
        function render(state) {
            ++renders;
            count=useSignal(3);choose=useSignal(true);
            const structural=choose.get();
            return h('col',{},h('text',{text:'root'+renders}),
                structural ? h(Label,{key:'a'}) : h('badge',{text:'hidden'}),
                h('text',{bindText:()=>String(pick.get()?a.get():b.get())}),
                h('input',{bindValue:count.map(String)}),
                h('input',{type:'password',bindValue:()=>String(count.get())}));
        }
        function onEvent(n,p,st) {
            if(n==='push')return batchSignals(()=>{a.set(p);a.set(p+1);count.set(p)});
            if(n==='switch')return batchSignals(()=>pick.set(false));
            if(n==='hide')return batchSignals(()=>choose.set(false));
            if(n==='reveal')return batchSignals(()=>choose.set(true));
            if(n==='check')return batchSignals(()=>{if(effects!==p || cleans!==p-1)throw Error('diamond effect executed '+effects+'/'+cleans)});
            if(n==='dispose'){watcher();return batchSignals(()=>{});}
            if(n==='stopped')return batchSignals(()=>{if(effects!==p || cleans!==p)throw Error('disposed effect still active')});
            if(n==='b')return batchSignals(()=>b.set(p));
            st.other=p;
        }
    )JS";
    ok &= check(inlay_surface_set_script(s,{source,uint32_t(std::strlen(source)),false}),"mount signal field bindings");
    auto has = [&](InlayUiKind kind, const char* value) {
        uint32_t n=0; const InlayUiNode* nodes=inlay_surface_nodes(s,&n);
        for(uint32_t i=0;i<n;++i) {
            const auto& text=nodes[i].text;
            if(nodes[i].kind==kind && text.length==std::strlen(value) &&
               (!text.length || !std::memcmp(text.chars,value,text.length))) return true;
        }
        return false;
    };
    auto send = [&](const char* name, const char* json) {
        return inlay_surface_dispatch(s,{name,uint32_t(std::strlen(name)),false},{json,uint32_t(std::strlen(json)),false});
    };
    ok &= check(has(INLAY_UI_BADGE,"4") && has(INLAY_UI_INPUT,"3"),"signals mount computed badge and input");
    ok &= check(send("push","7") && has(INLAY_UI_BADGE,"25") && has(INLAY_UI_INPUT,"7") &&
                has(INLAY_UI_INPUT,"") && has(INLAY_UI_TEXT,"root1"),"signal update patches native leaves without root render");
    ok &= check(send("check","2"),"diamond invalidation and repeated writes coalesce");
    ok &= check(send("switch","null") && has(INLAY_UI_TEXT,"5") && send("push","9") &&
                has(INLAY_UI_TEXT,"5"),"dynamic signal dependencies unsubscribe the old branch");
    ok &= check(send("hide","null") && has(INLAY_UI_BADGE,"hidden") && has(INLAY_UI_TEXT,"root2"),
                "structural signal read reconciles tree");
    ok &= check(send("push","11") && send("reveal","null") && has(INLAY_UI_BADGE,"37") &&
                has(INLAY_UI_TEXT,"root3"),"memoized subtree reinstalls bindings after remount");
    ok &= check(send("legacy","1") && send("b","33") && has(INLAY_UI_TEXT,"33") &&
                has(INLAY_UI_TEXT,"root4"),"legacy updates rebuild before further local updates");
    ok &= check(send("dispose","null") && send("push","13") && has(INLAY_UI_BADGE,"43") &&
                send("stopped","4"),"disposed effects detach");
    const auto idle=inlay_surface_stats(s).js_ticks;
    auto view=inlay_surface_view_desc_default();view.id=etch_id("signal-test");view.width_px=320;view.height_px=240;
    auto frame=etch_frame_desc_default();frame.viewport_w=320;frame.viewport_h=240;
    for(int i=0;i<12;++i){etch_begin_frame(ctx,&frame);inlay_surface_view(s,&view);etch_end_frame(ctx);}
    ok &= check(inlay_surface_stats(s).js_ticks==idle,"signal idle frames skip JS");
    if(path) {
        ok &= check(write_file(path,"throw Error('bad candidate')") && !inlay_surface_enable_hmr(s,path) &&
                    send("push","15") && has(INLAY_UI_INPUT,"15"),"failed HMR preserves live graph");
        ok &= check(write_file(path,source) && inlay_surface_enable_hmr(s,path) &&
                    has(INLAY_UI_INPUT,"15") && send("push","17") && has(INLAY_UI_BADGE,"55"),
                    "successful HMR seeds hook signals and replaces dependency graph");
    }
    if(!ok) {
        const EtchStr e=inlay_surface_error(s);
        std::fprintf(stderr,"Signal test error: %.*s\n",int(e.length),e.chars?e.chars:"");
    }
    inlay_surface_destroy(s);
    return ok;
}

static bool test_signal_lifetime_and_capacity(EtchContext* ctx, InlaySurfaceDesc desc) {
    desc.max_text_bytes=4096;
    auto* s=inlay_surface_create(ctx,&desc);
    if(!s)return false;
    const char source[]=R"JS(
        const shown=createSignal(true), value=createSignal(0), left=createSignal(''), right=createSignal('');
        let runs=0, cleanups=0;
        function Child(){ createEffect(()=>{value.get();++runs;return ()=>{++cleanups}});
            return h('text',{text:'mounted'}); }
        function render(){return h('col',{},shown.get()?h(Child,{}):null,
            h('text',{bindText:()=>left.get()}),h('text',{bindText:()=>right.get()}));}
        function onEvent(n,p){
            if(n==='side')return batchSignals(()=>{
                left.set(p?'é'.repeat(1400):'');right.set(p?'':'界'.repeat(900));
            });
            if(n==='unmount')return batchSignals(()=>shown.set(false));
            if(n==='push')return batchSignals(()=>value.set(p));
            if(n==='check')return batchSignals(()=>{if(runs!==p[0]||cleanups!==p[1])throw Error('effect lifecycle '+runs+'/'+cleanups)});
        }
    )JS";
    bool ok=inlay_surface_set_script(s,{source,sizeof(source)-1u,true});
    auto view=inlay_surface_view_desc_default();view.id=etch_id("signal-life");view.width_px=320;view.height_px=240;
    auto frame=etch_frame_desc_default();frame.viewport_w=320;frame.viewport_h=240;
    for(int i=0;i<3;++i){etch_begin_frame(ctx,&frame);inlay_surface_view(s,&view);etch_end_frame(ctx);}
    ok &= check(inlay_surface_dispatch(s,ETCH_STR_LIT("check"),ETCH_STR_LIT("[1,0]")) &&
                inlay_surface_dispatch(s,ETCH_STR_LIT("push"),ETCH_STR_LIT("1")) &&
                inlay_surface_dispatch(s,ETCH_STR_LIT("check"),ETCH_STR_LIT("[2,1]")),"mounted effect observes dependency");
    ok &= check(inlay_surface_dispatch(s,ETCH_STR_LIT("unmount"),ETCH_STR_LIT("null")) &&
                inlay_surface_dispatch(s,ETCH_STR_LIT("push"),ETCH_STR_LIT("2")) &&
                inlay_surface_dispatch(s,ETCH_STR_LIT("check"),ETCH_STR_LIT("[2,2]")),"unmount disposes subscriptions and cleanup");
    for(int i=0;ok && i<12;++i){
        const bool left=(i%2)==0;
        ok=inlay_surface_dispatch(s,ETCH_STR_LIT("side"),left?ETCH_STR_LIT("true"):ETCH_STR_LIT("false"));
        uint32_t count=0;const auto* nodes=inlay_surface_nodes(s,&count);
        const char* unit=left?"é":"界";
        const uint32_t len=left?2800u:2700u;
        bool found=false;
        for(uint32_t j=0;j<count;++j){
            if(nodes[j].text.length!=len)continue;
            found=true;
            for(size_t k=0;k<len;k+=std::strlen(unit)) {
                if(std::memcmp(nodes[j].text.chars+k,unit,std::strlen(unit))) {found=false;break;}
            }
        }
        ok=ok&&found;
    }
    check(ok,"signal fields compact under the configured UTF-8 text limit");
    inlay_surface_destroy(s);
    return ok;
}

static bool test_compile_time_fine_grained_signals(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    bool ok = true;

    // 1. TSX `"use signals";` full fine-grained reactive dashboard + auto-local updates + GPU pixel verification.
    {
        InlaySurface* s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "phase2a: create surface");
        if (!s) return false;

        const char* source = R"TSX(
            "use signals";
            const count = createSignal(1);
            const active = createSignal(false);
            const alpha = createSignal(0.95);
            const widthPx = createSignal(180);
            const accentHex = createSignal('#10b981');
            const shadowMode = createSignal(0);
            const rows = [
                { id: 'r0', label: createSignal('Alpha'), load: createSignal(25) },
                { id: 'r1', label: createSignal('Beta'),  load: createSignal(60) },
                { id: 'r2', label: createSignal('Gamma'), load: createSignal(85) }
            ];
            const doubled = createMemo(() => count.get() * 2);
            let renders = 0;
            let rowRenders = 0;

            function RowItem(p) {
                ++rowRenders;
                const item = p.item;
                return (
                    <Row cls="items-center gap-3 p-2 rounded-md bg-surface">
                        <Text cls="text-sm font-medium">{item.label.get()}</Text>
                        <Progress width={120} value={item.load.get()} max={100} />
                        <Badge text={`${item.load.get()}%`} />
                    </Row>
                );
            }

            function render(state) {
                ++renders;
                const snap = untrack(() => count.get());
                return (
                    <Col cls="p-4 gap-3 bg-canvas">
                        <Text id="hdr" cls="text-lg font-bold">
                            Count: {count.get()} / Double: {doubled.get()} (snap={snap}, r={renders})
                        </Text>
                        <Box
                            id="swatch"
                            cls={shadowMode.get() === 3
                                ? "p-3 rounded-lg bg-[#dc2626]"
                                : (shadowMode.get() === 2
                                    ? "p-3 md:p-4 grid-cols-2 rounded-lg bg-[#7c3aed]"
                                    : (shadowMode.get() === 1
                                        ? "p-3 rounded-lg shadow-lg bg-surface"
                                        : (active.get() ? "p-3 rounded-lg bg-accent" : "p-3 rounded-lg bg-surface")))}
                            bg={shadowMode.get() >= 2 ? null : accentHex.get()}
                            opacity={alpha.get()}
                            width={widthPx.get()}
                            height={44}
                        >
                            <Text id="swatch_lbl" cls="text-sm font-semibold">
                                Mode: {active.get() ? "ACTIVE" : "STANDBY"}
                            </Text>
                        </Box>
                        <Row cls="items-center gap-3">
                            <Progress id="prog" width={200} value={count.get() * 10} max={100} />
                            <Toggle id="tog" checked={active.get()} label="Live" />
                            <Checkbox id="chk" checked={active.get()} label="Armed" />
                            <Button id="btn" text="Trigger" disabled={count.get() >= 5} />
                        </Row>
                        <Show when={count.get() > 0} keepMounted fallback={<Text id="km_fb">KM-OFF</Text>}>
                            <Badge id="km_on" text={`KM-${count.get()}`} />
                        </Show>
                        <Show when={count.get() > 0} fallback={<Text id="st_fb">ST-ZERO</Text>}>
                            <Badge id="st_on" text="ST-POSITIVE" />
                        </Show>
                        <Col cls="gap-2">
                            <For each={rows}>
                                {(item) => <RowItem key={item.id} item={item} />}
                            </For>
                        </Col>
                    </Col>
                );
            }

            function onEvent(name, payload, st) {
                // Deliberately NO batchSignals(...) wrapper: auto-local detection must keep renders === 1!
                if (name === 'tick') {
                    count.set(payload);
                    active.set((payload & 1) === 0);
                    alpha.set(0.4 + payload * 0.1);
                    widthPx.set(160 + payload * 15);
                    accentHex.set((payload & 1) === 0 ? '#2563eb' : '#10b981');
                    return;
                }
                if (name === 'row1') {
                    rows[1].label.set('Beta-Live');
                    rows[1].load.set(92);
                    return;
                }
                if (name === 'zero') {
                    count.set(0);
                    return;
                }
                if (name === 'shadow') {
                    shadowMode.set(1);
                    return;
                }
                if (name === 'gradient') {
                    shadowMode.set(2);
                    return;
                }
                if (name === 'recolor') {
                    shadowMode.set(3);
                    return;
                }
                if (name === 'mixed') {
                    count.set(3);
                    st.legacyBump = (st.legacyBump || 0) + 1;
                    return;
                }
                if (name === 'assert') {
                    return batchSignals(() => {
                        if (renders !== payload.renders)
                            throw Error('renders=' + renders + ' want=' + payload.renders);
                        if (rowRenders !== payload.rowRenders)
                            throw Error('rowRenders=' + rowRenders + ' want=' + payload.rowRenders);
                    });
                }
            }
        )TSX";

        ok &= check(inlay_surface_set_script(s, {source, uint32_t(std::strlen(source)), false}),
                    "phase2a: compile and mount use-signals TSX app");

        auto send = [&](const char* name, const char* json) {
            return inlay_surface_dispatch(
                s, {name, uint32_t(std::strlen(name)), false},
                {json, uint32_t(std::strlen(json)), false});
        };
        auto has_text = [&](InlayUiKind kind, const char* expected) {
            uint32_t n = 0u;
            const InlayUiNode* nodes = inlay_surface_nodes(s, &n);
            for (uint32_t i = 0u; i < n; ++i) {
                if (nodes[i].kind == kind && nodes[i].text.length == std::strlen(expected) &&
                    std::memcmp(nodes[i].text.chars, expected, nodes[i].text.length) == 0) {
                    return true;
                }
            }
            return false;
        };
        auto render_hash = [&](const char* png_name, int settle_frames = 1) {
            auto view = inlay_surface_view_desc_default();
            view.id = etch_id("phase2a-view");
            view.width_px = 560.f;
            view.height_px = 420.f;
            auto frame = etch_frame_desc_default();
            frame.viewport_w = 560u;
            frame.viewport_h = 420u;
            frame.dt_seconds = 0.016f;
            for (int f = 0; f < settle_frames; ++f) {
                etch_begin_frame(ctx, &frame);
                inlay_surface_view(s, &view);
                etch_end_frame(ctx);
            }
            uint64_t hash = 14695981039346656037ull;
            auto pixels = etch_read_pixels_desc_default();
            pixels.frame_width = 560u;
            pixels.frame_height = 420u;
            pixels.clear_color = etch_theme_dark().bg_canvas;
            pixels.user_data = &hash;
            pixels.receive = [](const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t pitch, void* ud) {
                auto& hsh = *static_cast<uint64_t*>(ud);
                for (uint32_t y = 0u; y < h; ++y) {
                    const uint8_t* row = rgba + size_t(y) * pitch;
                    for (uint32_t x = 0u; x < w * 4u; ++x) {
                        hsh = (hsh ^ row[x]) * 1099511628211ull;
                    }
                }
                return true;
            };
            ok &= check(etch_render_headless_pixels(ctx, &pixels), "phase2a: headless readback");
            if (png_name) {
                if (const char* dir = SDL_getenv("INLAY_SIGNALS_PNG_DIR")) {
                    char pbuf[1024];
                    std::snprintf(pbuf, sizeof(pbuf), "%s/%s", dir, png_name);
                    etch_render_headless_png(ctx, 560u, 420u, pbuf, etch_theme_dark().bg_canvas);
                }
            }
            return hash;
        };

        ok &= check(has_text(INLAY_UI_TEXT, "Count: 1 / Double: 2 (snap=1, r=1)") &&
                    has_text(INLAY_UI_TEXT, "Mode: STANDBY") &&
                    has_text(INLAY_UI_BADGE, "KM-1") &&
                    has_text(INLAY_UI_BADGE, "ST-POSITIVE") &&
                    has_text(INLAY_UI_TEXT, "Beta") &&
                    has_text(INLAY_UI_BADGE, "60%"),
                    "phase2a: initial use-signals mount evaluates interpolated text, Show, and For");

        const uint64_t hash_initial = render_hash("phase2a_initial.png");

        // Rapid auto-local updates WITHOUT batchSignals(...): count 2, 3, 4 stay strictly positive ->
        // non-keepMounted <Show when={count.get() > 0}> boolean gate stays true -> renders MUST STAY 1!
        ok &= check(send("tick", "2") && send("tick", "3") && send("tick", "4"),
                    "phase2a: auto-local signal ticks succeed");
        ok &= check(has_text(INLAY_UI_TEXT, "Count: 4 / Double: 8 (snap=1, r=1)") &&
                    has_text(INLAY_UI_TEXT, "Mode: ACTIVE") &&
                    has_text(INLAY_UI_BADGE, "KM-4"),
                    "phase2a: fine-grained updates patch interpolated text/cls/bg/opacity/width/toggle/progress with 0 root renders");
        ok &= check(send("assert", "{\"renders\":1,\"rowRenders\":3}"),
                    "phase2a: renders===1 and rowRenders===3 after positive-range signal ticks (Show gate & untrack hold)");

        const uint64_t hash_after_tick4 = render_hash("phase2a_tick4.png", 30);
        ok &= check(hash_after_tick4 != hash_initial,
                    "phase2a: GPU framebuffer pixels reflect fine-grained bg/opacity/width/progress/text updates (not frozen by SubtreeCache)");

        // Row-level signal update inside <For>: 0 parent renders, 0 sibling row renders!
        ok &= check(send("row1", "null") &&
                    has_text(INLAY_UI_TEXT, "Beta-Live") &&
                    has_text(INLAY_UI_BADGE, "92%") &&
                    send("assert", "{\"renders\":1,\"rowRenders\":3}"),
                    "phase2a: For row-level signal updates patch row without parent or sibling re-render");

        // Crossing boolean threshold 4 -> 0 triggers structural Show rebuild (renders: 1 -> 2).
        ok &= check(send("zero", "null") &&
                    has_text(INLAY_UI_TEXT, "ST-ZERO") &&
                    send("assert", "{\"renders\":2,\"rowRenders\":6}"),
                    "phase2a: Show boolean gate triggers structural rebuild only when boolean condition flips");

        // Dynamic cls introducing preset shadow-lg applies IN-PLACE with 0 rebuilds (renders stays 2)!
        const uint64_t hash_before_shadow = render_hash(nullptr);
        ok &= check(send("shadow", "null") &&
                    send("assert", "{\"renders\":2,\"rowRenders\":6}"),
                    "phase2a: dynamic cls preset shadow-lg patches in-place without rebuild");
        const uint64_t hash_after_shadow = render_hash("phase2a_shadow.png");
        ok &= check(hash_after_shadow != hash_before_shadow,
                    "phase2a: in-place shadow-lg patch changes rendered GPU pixels");

        // Dynamic cls introducing responsive/pooled grid-tracks cleanly falls back to structural rebuild (renders: 2 -> 3),
        // AND bg={null} preserves cls bg-[#7c3aed] (100% parity with static Inlay parse_color_prop)!
        ok &= check(send("gradient", "null") &&
                    send("assert", "{\"renders\":3,\"rowRenders\":9}"),
                    "phase2a: dynamic cls introducing responsive/grid-tracks cleanly falls back to structural rebuild");
        const uint64_t hash_after_grad = render_hash("phase2a_gradient.png");
        ok &= check(hash_after_grad != hash_after_shadow,
                    "phase2a: dynamic cls structural fallback updates rendered GPU pixels");
        {
            const EtchRect area = {0.f, 0.f, 560.f, 420.f};
            // swatch has opacity=0.8 (alpha=0.4 + 4*0.1), so alpha byte is round(0.8 * 255) = 204.
            const uint32_t violet_rgba = etch_color_pack_rgba8(etch_rgb_hex(0x7C3AEDu, 204u));
            ok &= check(has_rect_prim(ctx, area, violet_rgba, 0u, false),
                        "phase2a: bg={null} preserves cls bg-[#7c3aed] (never clobbered to transparent)");
        }

        // Subsequent in-place cls color change while bg={null} applies with 0 rebuilds (live_active_mask)!
        ok &= check(send("recolor", "null") &&
                    send("assert", "{\"renders\":3,\"rowRenders\":9}"),
                    "phase2a: dynamic cls color change while bg={null} patches in-place without rebuild");
        const uint64_t hash_after_recolor = render_hash("phase2a_recolor.png");
        ok &= check(hash_after_recolor != hash_after_grad,
                    "phase2a: in-place cls recolor while bg={null} changes rendered GPU pixels");
        {
            const EtchRect area = {0.f, 0.f, 560.f, 420.f};
            const uint32_t crimson_rgba = etch_color_pack_rgba8(etch_rgb_hex(0xDC2626u, 204u));
            ok &= check(has_rect_prim(ctx, area, crimson_rgba, 0u, false),
                        "phase2a: live_active_mask lets dynamic cls bg-[#dc2626] take effect while bg={null}");
        }

        // Mixed signal + legacy global state mutation MUST rebuild (renders: 3 -> 4).
        ok &= check(send("mixed", "null") &&
                    has_text(INLAY_UI_TEXT, "Count: 3 / Double: 6 (snap=3, r=4)") &&
                    send("assert", "{\"renders\":4,\"rowRenders\":12}"),
                    "phase2a: mixed signal + legacy state mutation forces full rebuild");

        if (!ok) {
            const EtchStr err = inlay_surface_error(s);
            std::fprintf(stderr, "phase2a error: %.*s\n", int(err.length), err.chars ? err.chars : "");
        }
        inlay_surface_destroy(s);
    }

    // 2. Static props cache soundness: user-owned mutable plain JS props object MUST NOT stale-cache.
    {
        InlaySurface* s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "phase2a: create mutable-props soundness surface");
        if (!s) return false;
        const char* src = R"JS(
            const shared = { id: 'mut', bg: '#ff0000', width: 100, height: 40 };
            function render(st) {
                shared.bg = st.green ? '#00ff00' : '#ff0000';
                return h('col', { width: 120, height: 60 }, h('box', shared));
            }
            function onEvent(n, p, st) { if (n === 'flip') st.green = true; }
        )JS";
        ok &= check(inlay_surface_set_script(s, {src, uint32_t(std::strlen(src)), false}),
                    "phase2a: mount mutable-props soundness script");
        auto view = inlay_surface_view_desc_default();
        view.id = etch_id("phase2a-mut");
        view.width_px = 120.f;
        view.height_px = 60.f;
        auto frame = etch_frame_desc_default();
        frame.viewport_w = 120u;
        frame.viewport_h = 60u;
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
        const uint32_t red_rgba = etch_color_pack_rgba8(etch_rgb_hex(0xFF0000u, 255u));
        const uint32_t grn_rgba = etch_color_pack_rgba8(etch_rgb_hex(0x00FF00u, 255u));
        const EtchRect area = {0.f, 0.f, 120.f, 60.f};
        ok &= check(has_rect_prim(ctx, area, red_rgba, 0u, false),
                    "phase2a: mutable JS props initial color is red");
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("flip"), ETCH_STR_LIT("null")),
                    "phase2a: flip mutable JS props");
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
        ok &= check(has_rect_prim(ctx, area, grn_rgba, 0u, false),
                    "phase2a: mutable JS props object updates immediately without stale static-props cache hit");
        inlay_surface_destroy(s);
    }

    // 3. Performance telemetry: 200-row fine-grained dashboard update median (us) with 0 root renders.
    {
        InlaySurface* s = inlay_surface_create(ctx, &desc);
        ok &= check(s != nullptr, "phase2a: create perf surface");
        if (!s) return false;
        const char* perf_src = R"TSX(
            "use signals";
            const N = 200;
            const rows = [];
            for (let i = 0; i < N; ++i) {
                rows.push({
                    id: 'p' + i,
                    name: 'Service-' + i,
                    val: createSignal(i % 100),
                    ok: createSignal((i % 2) === 0)
                });
            }
            let renders = 0;
            function render() {
                ++renders;
                return (
                    <Col cls="p-3 gap-1">
                        <For each={rows}>
                            {(r) => (
                                <Row key={r.id} cls="items-center gap-2 p-1 rounded-sm bg-surface">
                                    <Text cls="text-xs font-medium">{r.name}</Text>
                                    <Badge text={`${r.val.get()}%`} bg={r.ok.get() ? '#10b981' : '#ef4444'} />
                                    <Progress width={80} value={r.val.get()} max={100} />
                                </Row>
                            )}
                        </For>
                    </Col>
                );
            }
            function onEvent(n, p) {
                if (n === 'pulse') {
                    const r = rows[p % N];
                    r.val.set((r.val.peek() + 7) % 100);
                    r.ok.set(!r.ok.peek());
                } else if (n === 'check' && renders !== 1) {
                    throw Error('perf renders=' + renders);
                }
            }
        )TSX";
        ok &= check(inlay_surface_set_script(s, {perf_src, uint32_t(std::strlen(perf_src)), false}),
                    "phase2a: mount 200-row fine-grained telemetry dashboard");
        double samples_us[61];
        for (int i = 0; i < 61; ++i) {
            char payload[16];
            std::snprintf(payload, sizeof(payload), "%d", i);
            const uint64_t t0 = SDL_GetPerformanceCounter();
            ok &= inlay_surface_dispatch(s, ETCH_STR_LIT("pulse"), {payload, uint32_t(std::strlen(payload)), false});
            const uint64_t t1 = SDL_GetPerformanceCounter();
            samples_us[i] = double(t1 - t0) * 1e6 / double(SDL_GetPerformanceFrequency());
        }
        for (int i = 1; i < 61; ++i) {
            const double key = samples_us[i];
            int j = i - 1;
            while (j >= 0 && samples_us[j] > key) {
                samples_us[j + 1] = samples_us[j];
                --j;
            }
            samples_us[j + 1] = key;
        }
        ok &= check(inlay_surface_dispatch(s, ETCH_STR_LIT("check"), ETCH_STR_LIT("null")),
                    "phase2a: 200-row dashboard stayed at renders===1 across 61 fine-grained updates");
        std::printf("Fine-grained 200-row (801-node) signal patch median: %.1f us (%.3f ms)\n",
                    samples_us[30], samples_us[30] / 1000.0);
        inlay_surface_destroy(s);
    }

    return ok;
}

static bool test_picker_semantics(EtchContext* ctx) {
    auto* s = inlay_surface_create(ctx, nullptr);
    if (!s) return false;
    bool ok = true;
    EtchFrameDesc frame = etch_frame_desc_default();
    frame.viewport_w = 800;
    frame.viewport_h = 640;
    frame.dt_seconds = 1.f / 60.f;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("picker-semantics");
    view.width_px = 800;
    view.height_px = 640;
    auto step = [&] {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    auto find = [&](EtchA11yRole role, const char* label) {
        EtchA11yNode n{};
        for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
            if (etch_get_a11y_node(i, &n, ctx, nullptr) && n.role == role && str_eq(n.label, label)) return n;
        }
        return EtchA11yNode{};
    };
    constexpr const char* bad[] = {
        "function render(){return <Calendar value='1900-02-29'/>}",
        "function render(){return <Calendar value='2023-02-29'/>}",
        "function render(){return <Calendar value='2024-02-29T00:00:00+14:00'/>}",
        "function render(){return <Calendar value='2024-02-29' disabledDates={['2024-02-29']}/>}",
        "function render(){return <TimeField value='24:00'/>}",
        "function render(){return <TimeField value='23:60'/>}"
    };
    for (const char* source : bad)
        ok &= check(!inlay_surface_set_script(s, etch_str_cstr(source)), "invalid picker input rejected at TSX boundary");
    ok &= check(inlay_surface_set_locale(s, ETCH_STR_LIT("fr-FR")), "set calendar locale");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"TSX(
function render(st) {
  return <Col><Calendar id="leap" defaultValue="2000-02-29" disabledDates={['2000-02-01']}
    onChange={date => { state.picked = date; }}><Text>Calendar footer</Text></Calendar>
    <TimeField defaultValue="00:00" onChange={time => { state.clock = time; }}/>
    <DatePicker ariaLabel="Check date" defaultMonth="2024-02" />
    <Text>{st.picked || 'No change'}</Text><Text>{st.clock || 'No time change'}</Text></Col>;
})TSX")), "pickers mount with Gregorian leap century");
    step();
    step();
    auto grid = find(ETCH_A11Y_GRID, "février 2000");
    auto day = find(ETCH_A11Y_GRID_CELL, "2000-02-29");
    auto blocked = find(ETCH_A11Y_GRID_CELL, "2000-02-01");
    EtchA11yNode row{};
    ok &= check(grid.id && day.id && etch_find_a11y_node(day.parent_id, &row, ctx, nullptr) &&
                row.role == ETCH_A11Y_GROUP && row.parent_id == grid.id, "grid, week and day accessibility hierarchy");
    ok &= check((day.state_flags & ETCH_A11Y_STATE_SELECTED) && (blocked.state_flags & ETCH_A11Y_STATE_DISABLED) &&
                !(blocked.actions_mask & etch_a11y_action_bit(ETCH_A11Y_ACT_PRESS)), "selected and unavailable day semantics");
    ok &= check(find(ETCH_A11Y_STATIC_TEXT, "Calendar footer").id != 0, "Calendar renders composable TSX content");
    auto monday = find(ETCH_A11Y_STATIC_TEXT, "lu"), sunday = find(ETCH_A11Y_STATIC_TEXT, "di");
    ok &= check(monday.id && sunday.id && monday.bounds.x < sunday.bounds.x, "French weekday labels start on Monday");
    const auto choose = find(ETCH_A11Y_GRID_CELL, "2000-02-28");
    ok &= check(etch_perform_a11y_action(choose.id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr), "press day through accessibility");
    const auto hour = find(ETCH_A11Y_SPIN_BUTTON, "Hour");
    auto minute = find(ETCH_A11Y_SPIN_BUTTON, "Minute");
    ok &= check(hour.min_value == 0 && hour.max_value == 23 && minute.min_value == 0 && minute.max_value == 59,
                "screen reader receives the actual hour and minute limits");
    ok &= check(etch_perform_a11y_action(minute.id, ETCH_A11Y_ACT_DECREMENT, 0, {}, ctx, nullptr), "decrement minute via accessibility");
    step();
    step();
    ok &= check(find(ETCH_A11Y_STATIC_TEXT, "2000-02-28").id && find(ETCH_A11Y_STATIC_TEXT, "00:59").id,
                "accessibility actions deliver typed change events");
    ok &= check(etch_perform_a11y_action(hour.id, ETCH_A11Y_ACT_SET_VALUE, 16, {}, ctx, nullptr), "set hour via accessibility");
    step();
    step();
    ok &= check(find(ETCH_A11Y_STATIC_TEXT, "16:59").id, "numeric accessibility action sets hour independently");
    ok &= check(inlay_surface_load_locale_json(s, ETCH_STR_LIT("fr-FR"), ETCH_STR_LIT(
                    "{\"calendar\":{\"month\":{\"2\":\"Custom February\"},\"weekday\":{\"0\":\"SU0\"},\"firstDayOfWeek\":\"0\"}}")),
                "host calendar localization catalog");
    step();
    step();
    auto sun = find(ETCH_A11Y_STATIC_TEXT, "SU0");
    monday = find(ETCH_A11Y_STATIC_TEXT, "lu");
    ok &= check(find(ETCH_A11Y_GRID, "Custom February 2000").id && sun.id && sun.bounds.x < monday.bounds.x,
                "catalog controls month, weekday names and first day without a JS date formatter");

    const auto trigger = find(ETCH_A11Y_BUTTON, "Check date");
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_TOUCH);
    ok &= check(etch_perform_a11y_action(trigger.id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr), "open native DatePicker through accessibility");
    for (int i = 0; i < 90; ++i) step();
    const auto mobile = find(ETCH_A11Y_GRID, "Custom February 2024");
    if (!mobile.id || mobile.bounds.w < 600 || mobile.bounds.y < 200 || mobile.bounds.y + mobile.bounds.h > 640)
        std::printf("mobile grid id=%u bounds=(%.1f, %.1f, %.1f, %.1f)\n", mobile.id,
                    mobile.bounds.x, mobile.bounds.y, mobile.bounds.w, mobile.bounds.h);
    ok &= check(mobile.id && mobile.bounds.w > 600 && mobile.bounds.y > 200 &&
                mobile.bounds.y + mobile.bounds.h <= 640.f, "touch DatePicker opens a full-width bottom sheet");
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_DESKTOP);
    step();
    step();
    const auto desktop = find(ETCH_A11Y_GRID, "Custom February 2024");
    ok &= check(desktop.id && desktop.bounds.w < 320 &&
                desktop.bounds.y + desktop.bounds.h <= 640.f, "desktop DatePicker uses a viewport-clamped popover");

    frame.viewport_h = 240;
    view.height_px = 240;
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(
        "function render(){return <DatePicker ariaLabel='Due' defaultValue='2026-08-31' firstDayOfWeek={0}/>;}")),
        "mount a six-week month in a short view");
    step();
    const auto due = find(ETCH_A11Y_BUTTON, "Due");
    auto click_month = [&](const char* label) {
        const auto b = find(ETCH_A11Y_BUTTON, label).bounds;
        frame.pointer_pos = {b.x + b.w * .5f, b.y + b.h * .5f};
        step();
        frame.pointer_down = true; step();
        frame.pointer_down = false; step();
        step();
    };
    const EtchInputDensity densities[] = {ETCH_INPUT_DENSITY_DESKTOP, ETCH_INPUT_DENSITY_TOUCH};
    for (auto density : densities) {
        etch_set_input_density(ctx, density);
        ok &= check(etch_perform_a11y_action(due.id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr), "open short DatePicker");
        for (int i = 0; i < 90; ++i) step();
        const auto last = find(ETCH_A11Y_GRID_CELL, "2026-08-31");
        ok &= check((last.state_flags & ETCH_A11Y_STATE_FOCUSED) && (last.state_flags & ETCH_A11Y_STATE_SELECTED),
                    "DatePicker focuses the selected day in the sixth week");
        ok &= check(last.bounds.y >= 0 && last.bounds.h > 0 && last.bounds.y + last.bounds.h <= view.height_px,
                    density == ETCH_INPUT_DENSITY_TOUCH ? "focused day fits in a short DatePicker sheet"
                                                       : "focused day fits in a short DatePicker popover");
        click_month("Next month");
        const auto first = find(ETCH_A11Y_GRID_CELL, "2026-09-01");
        EtchElementGeometry cell{};
        ok &= check(first.id && etch_element_geometry(first.id, &cell) && cell.visible_bounds.h == first.bounds.h,
                    "Next month shows September 1 below the weekdays");
        click_month("Previous month");
        ok &= check(etch_perform_a11y_action(last.id, ETCH_A11Y_ACT_PRESS, 0, {}, ctx, nullptr), "choose the selected day");
        step();
    }
    etch_set_input_density(ctx, ETCH_INPUT_DENSITY_AUTO);
    etch_set_locale(ctx, ETCH_STR_LIT("en-US"));
    inlay_surface_destroy(s);
    return ok;
}

struct MediaMemory {
    uint64_t working, gpu;
};
MediaMemory media_memory(EtchContext *ctx) {
    MediaMemory result{};
#if defined(_WIN32)
    auto *device = etch_gpu_device(ctx);
    SDL_WaitForGPUIdle(device);
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        result.working = counters.WorkingSetSize;
    auto *d3d = static_cast<ID3D12Device *>(
        SDL_GetPointerProperty(SDL_GetGPUDeviceProperties(device), "Etch.video.d3d12.device", nullptr));
    IDXGIFactory4 *factory = nullptr;
    IDXGIAdapter3 *adapter = nullptr;
    if (d3d && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        if (SUCCEEDED(factory->EnumAdapterByLuid(d3d->GetAdapterLuid(), IID_PPV_ARGS(&adapter)))) {
            DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) &&
                SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared)))
                result.gpu = local.CurrentUsage + shared.CurrentUsage;
            adapter->Release();
        }
        factory->Release();
    }
#else
    (void)ctx;
#endif
    return result;
}
struct MediaFixture {
    const char *filename;
    const char *gif_path;
    uint32_t allocations, releases;
};
bool fixture_media_read(EtchStr key, const char *, const void **bytes, size_t *size, void *user) {
    auto &f = *static_cast<MediaFixture *>(user);
    const char *filename = nullptr;
    if (key.length == 9 && !std::memcmp(key.chars, "movie.mp4", 9))
        filename = f.filename;
    if ((key.length == 10 && !std::memcmp(key.chars, "motion.gif", 10)) ||
        (key.length == 5 && (!std::memcmp(key.chars, "a.gif", 5) || !std::memcmp(key.chars, "b.gif", 5))))
        filename = f.gif_path;
    if (!filename)
        return false;
    *bytes = SDL_LoadFile(filename, size);
    if (*bytes)
        ++f.allocations;
    return *bytes != nullptr;
}
void fixture_media_release(const void *bytes, void *user) {
    ++static_cast<MediaFixture *>(user)->releases;
    SDL_free(const_cast<void *>(bytes));
}

bool silent_media_types(EtchContext *ctx, const InlaySurfaceDesc &desc) {
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;
    bool ok = check(inlay_surface_set_script(
                        s, ETCH_STR_LIT("function render(){return <Col><Image src='motion.gif' "
                                        "paused/><Video src='movie.mp4' controls muted volume={0.5}/></Col>}")),
                    "TSX accepts Image.paused and native Video intrinsic");
    uint32_t count = 0;
    const auto *nodes = inlay_surface_nodes(s, &count);
    ok &= check(count == 3 && nodes && nodes[1].kind == INLAY_UI_IMAGE && nodes[2].kind == INLAY_UI_VIDEO,
                "Image and Video have distinct native node kinds");
    ok &= check(!inlay_surface_set_script(
                    s, ETCH_STR_LIT("function render(){return <Video src='movie.mp4' volume={1.5}/>}")),
                "out-of-range volume is rejected rather than silently clamped");
    inlay_surface_destroy(s);
    return ok;
}

struct MixWindow {
    // One writer on SDL's mixer thread. Stop the callback before reading; never lock or allocate in it.
    uint64_t frames = 0, crossings = 0;
    double squares = 0.;
    float previous = 0.f;
    int sample_rate = 0;
};
void SDLCALL inspect_dummy_mix(void* user, const SDL_AudioSpec* spec, float* pcm, int bytes) {
    auto& b = *static_cast<MixWindow*>(user);
    const int count = bytes / int(sizeof(float)) / spec->channels;
    b.sample_rate = spec->freq;
    for (int i = 0; i < count; ++i) {
        const float v = pcm[i * spec->channels];
        b.squares += double(v) * v;
        if (b.previous <= 0.f && v > 0.f)
            ++b.crossings;
        b.previous = v;
    }
    b.frames += count;
}
bool native_sound_probe(EtchContext* ctx, const char* movie) {
    // Verify the selected driver before opening any device. Never fall through to desktop speakers.
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return false;
    if (!SDL_GetCurrentAudioDriver() || std::strcmp(SDL_GetCurrentAudioDriver(), "dummy")) {
        std::fprintf(stderr, "Refusing audio probe: SDL_AUDIO_DRIVER must be dummy\n");
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    const SDL_AudioSpec fmt{SDL_AUDIO_F32, 2, 48000};
    const auto device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &fmt);
    auto desc = inlay_surface_desc_default();
    desc.max_tick_ms = 1000;
    auto* s = inlay_surface_create(ctx, &desc);
    MediaFixture fixture{movie, nullptr, 0, 0};
    InlayVideoPolicy policy{};
    policy.struct_size = sizeof(policy);
    policy.read = fixture_media_read;
    policy.release = fixture_media_release;
    policy.user = &fixture;
#if defined(_WIN32)
    SDL_GPUDevice* sound_gpu = etch_gpu_device(ctx);
    policy.transfer =
        sound_gpu && SDL_GetPointerProperty(SDL_GetGPUDeviceProperties(sound_gpu), "Etch.video.d3d12.device", nullptr)
            ? ETCH_VIDEO_GPU_IMPORT
            : ETCH_VIDEO_CPU_UPLOAD;
#else
    policy.transfer = ETCH_VIDEO_CPU_UPLOAD;
#endif
    policy.audio_device = device;
    bool ok = s && device && inlay_surface_set_video_policy(s, &policy);
    if (ok)
        ok =
            inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(function render(s){return <Col width={320} height={200}>
          {!s.hidden && <Video src="movie.mp4" playing={!!s.play} loop={!!s.loop} muted={!!s.muted} volume={s.vol ?? 1}
           playbackRate={s.speed || 1} currentTime={s.t || 0} width={320}/>}</Col>;})JS"));
    if (!ok) {
        if (s)
            inlay_surface_destroy(s);
        if (device)
            SDL_CloseAudioDevice(device);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 320;
    frame.viewport_h = 200;
    auto view = inlay_surface_view_desc_default();
    view.width_px = 320;
    view.height_px = 200;
    view.id = etch_id("sound-probe");
    auto pump = [&](uint32_t ms) {
        const auto start = SDL_GetTicks();
        do {
            etch_begin_frame(ctx, &frame);
            inlay_surface_view(s, &view);
            etch_end_frame(ctx);
            SDL_Delay(8);
        } while (SDL_GetTicks() - start < ms);
        return !inlay_surface_stats(s).has_error;
    };
    auto test = [&](const char* label, const char* json, float expected_hz, double low, double high) {
        bool valid = inlay_surface_set_state_json(s, {json, uint32_t(std::strlen(json)), false}) &&
                     pump(0) && pump(150);
        const auto js = inlay_surface_stats(s).js_ticks;
        MixWindow snap{};
        valid &= SDL_SetAudioPostmixCallback(device, inspect_dummy_mix, &snap);
        valid &= pump(180);
        valid &= SDL_SetAudioPostmixCallback(device, nullptr, nullptr);
        const auto rms = snap.frames ? std::sqrt(snap.squares / double(snap.frames)) : 0.;
        const auto hz = snap.frames ? double(snap.crossings) * snap.sample_rate / double(snap.frames) : 0.;
        std::printf("audio %-10s frames=%llu rms=%.6f hz=%.1f js_idle=%llu\n", label,
                    (unsigned long long)snap.frames, rms, hz,
                    (unsigned long long)(inlay_surface_stats(s).js_ticks - js));
        valid &= snap.frames > 0 && rms >= low && rms <= high &&
                 (!expected_hz || std::abs(hz - expected_hz) < expected_hz * .15);
        valid &= inlay_surface_stats(s).js_ticks == js;
        return check(valid, label);
    };
    // Measure cold first-sample latency separately. Counting startup silence as low pitch would
    // conflate decoder preparation with the frequency and gain of the samples that actually played.
    SDL_AtomicInt signaled{};
    const auto start = SDL_GetTicks();
    ok &= SDL_SetAudioPostmixCallback(
        device,
        [](void* user, const SDL_AudioSpec*, float* samples, int bytes) {
            for (int i = 0; i < bytes / int(sizeof(float)); ++i)
                if (std::abs(samples[i]) > 0.02f) {
                    SDL_SetAtomicInt(static_cast<SDL_AtomicInt*>(user), 1);
                    break;
                }
        },
        &signaled);
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"play\":true,\"t\":0}"));
    while (!SDL_GetAtomicInt(&signaled) && SDL_GetTicks() - start < 2000)
        ok &= pump(8);
    ok &= SDL_SetAudioPostmixCallback(device, nullptr, nullptr);
    std::printf("cold first non-silent dummy output: %llu ms\n", (unsigned long long)(SDL_GetTicks() - start));
    ok &= check(SDL_GetAtomicInt(&signaled) != 0, "cold playback must produce a real sample within two seconds");
    ok &= test("tone440", R"({"play":true,"t":0.05})", 440, .035, .15);
    ok &= test("gain25%", R"({"play":true,"vol":0.25,"t":0.05})", 440, .009, .032);
    ok &= test("mute", R"({"play":true,"muted":true,"t":0.05})", 0, 0, .0001);
    ok &= test("seek880", R"({"play":true,"t":1.05})", 880, .035, .15);
    ok &= test("paused", R"({"play":false,"t":1.05})", 0, 0, .0001);
    ok &= test("2x rate", R"({"play":true,"t":1.01,"speed":2})", 1760, .030, .15);
    ok &= test("loop wrap", R"({"play":true,"loop":true,"t":1.96})", 440, .03, .15);
    ok &= test("zero gain", R"({"play":true,"vol":0,"t":0.21})", 0, 0, .0001);
    ok &= test("ended", R"({"play":true,"t":1.97})", 0, 0, .0001);
    ok &= test("unmount", R"({"hidden":true})", 0, 0, .0001);
    ok &= check(fixture.allocations == fixture.releases, "sound source host bytes released");
    inlay_surface_destroy(s);
    SDL_CloseAudioDevice(device);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return ok;
}

bool native_media_probe(EtchContext *ctx, const char *mp4, const char *gif, const char *out) {
    MediaFixture fixture{mp4, gif, 0, 0};
    InlayVideoPolicy policy = {};
    policy.struct_size = sizeof(policy);
    policy.read = fixture_media_read;
    policy.release = fixture_media_release;
    policy.user = &fixture;
#if defined(_WIN32)
    SDL_GPUDevice* media_gpu = etch_gpu_device(ctx);
    policy.transfer =
        media_gpu && SDL_GetPointerProperty(SDL_GetGPUDeviceProperties(media_gpu), "Etch.video.d3d12.device", nullptr)
            ? ETCH_VIDEO_GPU_IMPORT
            : ETCH_VIDEO_CPU_UPLOAD;
#else
    policy.transfer = ETCH_VIDEO_CPU_UPLOAD;
#endif
    auto desc = inlay_surface_desc_default();
    desc.max_tick_ms = 1000;
    auto *s = inlay_surface_create(ctx, &desc);
    if (!s)
        return false;
    bool ok = check(inlay_surface_set_video_policy(s, &policy), "host media policy accepted");
    auto invalid_policy = policy;
    invalid_policy.struct_size = 0;
    ok &= check(!inlay_surface_set_video_policy(s, &invalid_policy),
                "invalid policy leaves valid registration intact");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        function render(s) {
           return <Col width={400} height={340}>
             {s.hidden ? <Text>No video</Text> : <Video src="movie.mp4" controls={true} disabled={!!s.locked}
                 playing={!!s.play} loop={!!s.loop} currentTime={s.time || 0} width={320}/>}
             {!s.hidden && <Image src="motion.gif" paused={!!s.paused} width={64} height={48}/>}
           </Col>;
        })JS")),
                "load local silent media program");
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 400;
    frame.viewport_h = 340;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("native-media-probe");
    view.width_px = 400;
    view.height_px = 340;
    const auto draw = [&]() {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
        return !inlay_surface_stats(s).has_error;
    };
    auto pixels = etch_read_pixels_desc_default();
    pixels.frame_width = 400;
    pixels.frame_height = 340;
    pixels.clear_color = etch_color_black(255);
    struct PixelCount {
        unsigned red, blue;
        uint64_t digest;
    } rgb{};
    pixels.user_data = &rgb;
    pixels.receive = [](const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t pitch, void *user) {
        auto &seen = *static_cast<PixelCount *>(user);
        seen = {};
        seen.digest = 14695981039346656037ull;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                const auto *p = rgba + size_t(y) * pitch + size_t(x) * 4;
                seen.red += p[0] > 190 && p[1] < 80 && p[2] < 80;
                seen.blue += p[2] > 180 && p[0] < 90 && p[1] < 90;
                for (int ch = 0; ch < 3; ++ch)
                    seen.digest = (seen.digest ^ p[ch]) * 1099511628211ull;
            }
        return true;
    };
    auto record = [&](const char *name) {
        char path[1024];
        const int n = std::snprintf(path, sizeof(path), "%s/%s.png", out, name);
        return n > 0 && size_t(n) < sizeof(path) && etch_render_headless_pixels(ctx, &pixels) &&
               etch_render_headless_png(ctx, 400, 340, path, pixels.clear_color);
    };
    const auto dark = etch_theme_dark();
    etch_set_theme(&dark, ctx);
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"hidden\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= etch_render_headless_pixels(ctx, &pixels);
    const auto before_media = media_memory(ctx);
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= record("dark-first-frame");
    std::printf("first frame red=%u blue=%u\n", rgb.red, rgb.blue);
    ok &= check(rgb.red > 5000 && rgb.red > rgb.blue * 2, "native video first frame shows the red fixture");
    EtchA11yNode seek{};
    for (uint32_t i = 0; i < etch_a11y_node_count(ctx, nullptr); ++i) {
        if (etch_get_a11y_node(i, &seek, ctx, nullptr) && seek.role == ETCH_A11Y_SLIDER) break;
    }
    const auto track = seek.bounds;
    ok &= check(seek.role == ETCH_A11Y_SLIDER && str_eq(seek.label, "Seek") && track.w > 0 &&
                    track.x >= 0 && track.x + track.w <= 320 && track.y + track.h <= view.height_px,
                "the seek control fits inside the video");
    const auto click_seek = [&]() {
        frame.pointer_pos = {track.x + track.w * .6f, track.y + track.h * .5f};
        ok &= draw();
        frame.pointer_down = true;
        ok &= draw();
        frame.pointer_down = false;
        ok &= draw() && etch_render_headless_pixels(ctx, &pixels);
    };
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":true,\"locked\":true}"));
    click_seek();
    ok &= check(rgb.red > 5000 && rgb.red > rgb.blue * 2, "a disabled seek track leaves the frame unchanged");
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":true}"));
    click_seek();
    ok &= check(rgb.blue > 5000 && rgb.blue > rgb.red * 2, "clicking the track seeks to the blue frame");
    const auto light = etch_theme_light();
    etch_set_theme(&light, ctx);
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"time\":1,\"paused\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= record("light-seek");
    std::printf("seek frame red=%u blue=%u\n", rgb.red, rgb.blue);
    ok &= check(rgb.blue > 5000 && rgb.blue > rgb.red * 2, "absolute seek shows the blue fixture");
    const auto t0 = inlay_surface_stats(s).js_ticks;
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"play\":true,\"loop\":true,\"time\":0}"));
    ok &= draw();
    const auto t1 = inlay_surface_stats(s).js_ticks;
    const auto start = SDL_GetTicks();
    unsigned frames = 0;
    do {
        ok &= draw();
        ok &= etch_render_headless_pixels(ctx, &pixels);
        ++frames;
        SDL_Delay(16);
    } while (SDL_GetTicks() - start < 3000u);
    const auto idle = inlay_surface_stats(s).js_ticks - t1;
    std::printf("nativeMedia play_ms=%llu frames=%u idle_js_ticks=%llu setup_ticks=%llu\n",
                static_cast<unsigned long long>(SDL_GetTicks() - start), frames,
                static_cast<unsigned long long>(idle), static_cast<unsigned long long>(t1 - t0));
    ok &= check(idle == 0 && frames >= 4,
                "three seconds of native playback with no JS callbacks add zero ticks");
    const auto mounted_media = media_memory(ctx);
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"hidden\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= check(inlay_surface_next_timer_ms(s) == -1, "unmounted media schedules no frames");
    ok &= etch_render_headless_pixels(ctx, &pixels);
    SDL_Delay(300);
    const auto after_media = media_memory(ctx);
    std::printf(
        "process memory bytes before/playing/unmounted: working_set=%llu/%llu/%llu dxgi=%llu/%llu/%llu\n",
        static_cast<unsigned long long>(before_media.working),
        static_cast<unsigned long long>(mounted_media.working),
        static_cast<unsigned long long>(after_media.working),
        static_cast<unsigned long long>(before_media.gpu), static_cast<unsigned long long>(mounted_media.gpu),
        static_cast<unsigned long long>(after_media.gpu));
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= check(fixture.allocations == 4 && fixture.releases == 4, "remount reopens both released assets");
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        function render(s) {
         return <Col width={220} height={100}><Image src="motion.gif" paused={!!s.paused} width={72} height={48}/></Col>;
        })JS")),
                "mount isolated animated Image");
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= etch_render_headless_pixels(ctx, &pixels);
    const auto frozen = rgb.digest;
    SDL_Delay(170);
    ok &= draw();
    ok &= etch_render_headless_pixels(ctx, &pixels);
    ok &= check(rgb.digest == frozen && inlay_surface_next_timer_ms(s) == -1,
                "paused GIF pixels stay fixed without a deadline");
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"paused\":false}"));
    ok &= draw();
    const uint64_t gif_start = SDL_GetTicks();
    bool changed = false;
    do {
        SDL_Delay(17);
        ok &= draw();
        ok &= etch_render_headless_pixels(ctx, &pixels);
        changed |= rgb.digest != frozen;
    } while (!changed && SDL_GetTicks() - gif_start < 1000u);
    ok &= check(changed, "playing GIF advances actual rendered pixels");
    auto prefs = etch_system_preferences(ctx);
    prefs.reduced_motion = true;
    etch_set_system_preferences_override(ctx, &prefs);
    ok &= draw();
    ok &= draw();
    ok &= etch_render_headless_pixels(ctx, &pixels);
    ok &= check(rgb.digest == frozen && inlay_surface_next_timer_ms(s) == -1,
                "reduced-motion GIF freezes on frame 0");
    etch_set_system_preferences_override(ctx, nullptr);
    policy.max_animated_vram_bytes = 12u * 8u * 4u; // exactly one GIF canvas
    inlay_surface_set_video_policy(s, &policy);
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
        function render(s) {
         return <Row width={220} height={80}>{s.secondOnly ? null : <Image id="first" src="a.gif" paused width={72} height={48}/>}
                   <Image id="second" src="b.gif" paused width={72} height={48}/></Row>;
        })JS")),
                "mount two paused animations against one-canvas budget");
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{}"));
    const unsigned before = fixture.allocations;
    ok &= draw();
    ok &= draw();
    ok &= draw();
    const unsigned pinned = fixture.allocations;
    ok &= check(pinned == before + 2u, "visible animation pin and denied entry do not repeatedly decode");
    ok &= inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"secondOnly\":true}"));
    ok &= draw();
    ok &= draw();
    ok &= etch_render_headless_pixels(ctx, &pixels);
    ok &= check(fixture.allocations == pinned + 1u && fixture.allocations == fixture.releases && rgb.red > 0,
                "reclaiming the previous canvas lets the waiting image render without an asset leak");
    struct EventCounts {
        unsigned time, ended;
        bool invalid;
    } callbacks{};
    ok &= inlay_surface_set_video_policy(s, &policy);
    ok &= check(inlay_surface_set_script(s, ETCH_STR_LIT(R"JS(
      function render(){return <Video src="movie.mp4" playing playbackRate={2} onTimeUpdate="tick" onEnded="end"/>}
      )JS")),
                "load native playback event fixture");
    ok &= inlay_surface_bind_action(
        s, ETCH_STR_LIT("tick"),
        [](InlaySurface *, EtchStr payload, void *data) {
            auto &c = *static_cast<EventCounts *>(data);
            ++c.time;
            c.invalid |= !payload.length || payload.chars[0] < '0' || payload.chars[0] > '9';
        },
        &callbacks);
    ok &= inlay_surface_bind_action(
        s, ETCH_STR_LIT("end"),
        [](InlaySurface *, EtchStr, void *data) { ++static_cast<EventCounts *>(data)->ended; }, &callbacks);
    // The playback clock starts after decoder setup, which may take longer than the clip.
    ok &= draw();
    const auto event_start = SDL_GetTicks();
    do {
        ok &= draw();
        ok &= etch_render_headless_pixels(ctx, &pixels);
        SDL_Delay(15);
    } while (SDL_GetTicks() - event_start < 1800u);
    std::printf("throttled time updates=%u natural-end events=%u\n", callbacks.time, callbacks.ended);
    ok &= check(!callbacks.invalid && callbacks.time > 0 && callbacks.time <= 6 && callbacks.ended == 1,
                "native time updates are throttled and natural end is delivered exactly once");
    std::printf("GIF frozenHash=%llu movement=%d LRU reads %u/%u/%u\n",
                static_cast<unsigned long long>(frozen), int(changed), before, pinned, fixture.allocations);
    inlay_surface_destroy(s);
    return ok;
}

static bool test_route_history(EtchContext* ctx, const InlaySurfaceDesc& desc, const char* hmr_path) {
    constexpr const char script[] = R"JS(
function Page() {
    const r=useRouter(), params=useParams();
    return <Col><Text>{JSON.stringify([r.location.pathname,params.id,r.location.query.get('mode'),r.index,r.canGoForward])}</Text>
        <Button id="open" onClick={()=>r.push('/items/one?mode=read')}>Open</Button></Col>;
}
function Shell() {
    return <Col><Text>shell-layout</Text><Outlet/></Col>;
}
export function render() {
    return <Router id="router" cls="w-full h-full" initialPath="/home">
        <Route path="/home" component={Page}/>
        <Route path="/items/:id" component={Page}/>
        <Route path="/items/static"><Text>static match</Text></Route>
        <Route path="/orders" element={<Text>element-orders</Text>} />
        <Route path="/docs" layout element={<Shell/>}><Route path=":slug" element={<Text>doc-leaf</Text>} /></Route>
        <Route path="/admin" guard={()=>'/home'}><Route path=":id" component={Page}/></Route>
        <Route path="/loop" guard={()=>'/loop'} component={Page}/>
        <Route path="/denied" guard={()=>false} component={Page}/>
    </Router>;
})JS";
    auto* s = inlay_surface_create(ctx, &desc);
    if (!s) return false;
    const auto has = [&](const char* text) {
        uint32_t n = 0; const auto* nodes = inlay_surface_nodes(s, &n);
        for (uint32_t k = 0; k < n; ++k) if (str_eq(nodes[k].text, text)) return true;
        return false;
    };
    struct Events { unsigned count; uint32_t index; InlayRouteChange kind; };
    Events events = {};
    inlay_surface_set_route_callback(s, [](InlaySurface*, EtchStr, uint32_t at, InlayRouteChange kind, void* user) {
        auto& e = *static_cast<Events*>(user); ++e.count; e.index = at; e.kind = kind;
    }, &events);
    bool ok = check(hmr_path && write_file(hmr_path, script) && inlay_surface_enable_hmr(s, hmr_path), "load route HMR fixture");
    const auto route = [&](const char* url) { return inlay_surface_push_deep_link(s, {url, uint32_t(std::strlen(url)), false}); };
    const auto replace = [&](const char* url) { return inlay_surface_replace_deep_link(s, {url, uint32_t(std::strlen(url)), false}); };
    ok &= check(has("[\"/home\",null,null,0,false]"), "initial route");
    ok &= check(route("app://items/%E6%97%A5?mode=a+b#section") &&
        has("[\"/items/%E6%97%A5\",\"日\",\"a b\",1,false]"), "custom scheme, Unicode parameter and form query");
    ok &= check(route("https://app.example/items/static") && has("static match"), "static match wins over dynamic");
    ok &= check(inlay_surface_move_history(s, -1) &&
        has("[\"/items/%E6%97%A5\",\"日\",\"a b\",1,true]"), "back preserves path and forward history");
    ok &= check(events.kind == INLAY_ROUTE_TRAVERSE && events.index == 1u, "host receives traverse");
    ok &= check(!route("/items/\xC0\xAF") && !route("/%") && !route("/denied") && !route("/loop") && !route("/missing") &&
        !inlay_surface_move_history(s, -3), "rejected URLs and guards preserve current history");
    ok &= check(route("/docs/intro") && has("shell-layout") && has("doc-leaf"), "nested layout route element renders via Outlet");
    ok &= check(replace("/orders") && has("element-orders"), "Route element prop renders matched view");
    ok &= check(replace("/admin/child") && has("[\"/home\",null,null,2,false]") &&
        events.kind == INLAY_ROUTE_REPLACE && !inlay_surface_move_history(s, 1),
        "replace + ancestor guard redirects without growing stack");
    ok &= check(inlay_surface_move_history(s, -1) && inlay_surface_move_history(s, 1), "forward traversal");
    const auto published = events.count;
    ok &= check(write_file(hmr_path, "function render( {") && !inlay_surface_poll_hmr(s) &&
        has("[\"/home\",null,null,2,false]") && events.count == published, "failed candidate keeps routed view");
    char revision[sizeof(script) + 40]; std::snprintf(revision, sizeof revision, "%s\n// reload\n", script);
    ok &= check(write_file(hmr_path, revision) && inlay_surface_poll_hmr(s) &&
        inlay_surface_move_history(s, -1) && has("[\"/items/%E6%97%A5\",\"日\",\"a b\",1,true]"), "HMR retains complete history");
    auto view = inlay_surface_view_desc_default(); view.id = etch_id("routed-view"); view.width_px = 390; view.height_px = 500;
    auto frame = etch_frame_desc_default(); frame.viewport_w = 390; frame.viewport_h = 500;
    const auto step = [&]() { etch_begin_frame(ctx, &frame); inlay_surface_view(s, &view); etch_end_frame(ctx); };
    step(); step();
    uint32_t n = 0; const auto* nodes = inlay_surface_nodes(s, &n);
    const uint32_t focus_id = find_surface_eid(nodes, n, view.id, "open");
    etch_request_focus(focus_id); step();
    ok &= check(etch_focused_id() == focus_id && route("/items/static"), "remember focused control before push");
    step(); step();
    ok &= check(inlay_surface_move_history(s, -1), "return to previous focus");
    for (unsigned j = 0; j < 6; ++j) step();
    ok &= check(etch_focused_id() == focus_id, "restore focused control on return");
    const auto count = inlay_surface_stats(s).js_ticks;
    for (unsigned j = 0; j < 24; ++j) step();
    ok &= check(inlay_surface_stats(s).js_ticks == count, "settled navigation executes zero JS");
    inlay_surface_destroy(s);
    return ok;
}

static bool test_form_choice_and_disabled_contracts(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640; frame.viewport_h = 560; frame.dt_seconds = 1.f / 60.f;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("audit-contracts"); view.width_px = 640; view.height_px = 560;
    const auto step = [&](InlaySurface* s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_pt = [&](InlaySurface* s, float x, float y) {
        frame.pointer_pos = {x, y}; frame.pointer_down = true; step(s);
        frame.pointer_down = false; step(s); step(s);
    };
    const auto press_key = [&](InlaySurface* s, uint32_t key) {
        frame.key_pressed_code = key; step(s);
        frame.key_pressed_code = 0; step(s);
    };

    // 1. Numeric Select/Combobox IDs (large >32-bit, >65535, negative, decimal, duplicate labels)
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kNumeric[] = R"JS(
export function render(st) {
  const cur = st.cur === undefined ? 21 : st.cur;
  return (
    <Form id="nf" onSubmit={d => {
      state.sub = d;
      state.exactBig = d.project === 4294967331 && typeof d.project === 'number';
      state.exactDup = d.owner === 35 && typeof d.owner === 'number';
      state.exactNeg = d.temp === -2 && typeof d.temp === 'number';
      state.exactHalf = d.scale === 35.5 && typeof d.scale === 'number';
      state.exactWide = d.wide === 65536 && typeof d.wide === 'number';
      state.exactTiny = d.tiny === 1e-24 && d.eps === Number.EPSILON && d.sub === 1e-50 && d.sub !== 0;
    }}>
      <Select id="sel_big" name="project" ariaLabel="Project" value={cur}
        onChange={v => { state.cur = v; state.changedBig = v === 4294967331; }}>
        <Option value={21} label="Default" />
        <Option value={35} label="OldProject" />
        <Option value={4294967331} label="NewProject" />
      </Select>
      <Select id="sel_dup" name="owner" ariaLabel="Owner" defaultValue={35} required>
        <Option value={21} label="SameName" />
        <Option value={35} label="SameName" />
      </Select>
      <Combobox id="sel_neg" name="temp" ariaLabel="Temp" defaultValue={-2} required>
        <Option value={21} label="Normal" />
        <Option value={-2} label="Temporary" />
      </Combobox>
      <Select id="sel_half" name="scale" ariaLabel="Scale" value={35.5} required>
        <Option value={35} label="Exact35" />
        <Option value={35.5} label="Half35" />
      </Select>
      <Select id="sel_wide" name="wide" ariaLabel="Wide" value={65536} required>
        <Option value={65536} label="Wide65536" />
      </Select>
      <Select id="sel_tiny" name="tiny" ariaLabel="Tiny" value={1e-24} required>
        <Option value={0} label="Zero" />
        <Option value={1e-24} label="Tiny" />
      </Select>
      <Select id="sel_eps" name="eps" ariaLabel="Eps" value={Number.EPSILON} required>
        <Option value={Number.EPSILON} label="Eps" />
      </Select>
      <Select id="sel_sub" name="sub" ariaLabel="Sub" value={1e-50} required>
        <Option value={0} label="Zero" />
        <Option value={1e-50} label="Sub" />
      </Select>
      <Button id="nf_go" type="submit">Submit</Button>
    </Form>
  );
}
)JS";
        ok &= check(s && inlay_surface_set_script(s, {kNumeric, uint32_t(sizeof(kNumeric) - 1u), true}),
                    "numeric choice contract script loads");
        step(s); step(s);
        uint32_t cnt = 0; const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t big_id = find_surface_eid(nodes, cnt, view.id, "sel_big");
        ok &= check(etch_perform_a11y_action(big_id, ETCH_A11Y_ACT_EXPAND, 0, {}, ctx, nullptr), "open numeric Select");
        step(s); step(s);
        // ArrowDown twice from Default (21) -> OldProject (35) -> NewProject (4294967331), then Enter
        press_key(s, SDLK_DOWN); press_key(s, SDLK_DOWN); press_key(s, SDLK_RETURN);
        step(s); step(s);
        EtchA11yNode sel_a11y = {};
        ok &= check(etch_find_a11y_node(big_id, &sel_a11y, ctx, nullptr) && str_eq(sel_a11y.value_text, "NewProject"),
                    "selecting 4294967331 displays NewProject rather than colliding with 35");
        nodes = inlay_surface_nodes(s, &cnt);
        const auto go_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "nf_go"));
        click_pt(s, go_b.x + go_b.w * 0.5f, go_b.y + go_b.h * 0.5f);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars &&
                    std::strstr(js.chars, "\"changedBig\":true") &&
                    std::strstr(js.chars, "\"exactBig\":true") &&
                    std::strstr(js.chars, "\"exactDup\":true") &&
                    std::strstr(js.chars, "\"exactNeg\":true") &&
                    std::strstr(js.chars, "\"exactHalf\":true") &&
                    std::strstr(js.chars, "\"exactWide\":true") &&
                    std::strstr(js.chars, "\"exactTiny\":true"),
                    "numeric Select/Combobox IDs round-trip cleanly into onChange and Form.onSubmit");
        // Reject non-finite / unsafe numeric Option & Select values immediately.
        ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT("export function render(){return <Select value={Infinity}><Option value={1} label='A'/></Select>;}")),
                    "non-finite Select value is rejected at declaration");
        ok &= check(!inlay_surface_set_script(s, ETCH_STR_LIT("export function render(){return <Select value={1}><Option value={1e20} label='A'/></Select>;}")),
                    "unsafe integer Option value is rejected at declaration");
        inlay_surface_destroy(s);
    }

    // Invalid grouped choices must fail before they can overwrite another member's identity.
    {
        auto* s = inlay_surface_create(ctx, &desc);
        const auto reject = [&](EtchStr script, const char* reason) {
            const bool loaded = inlay_surface_set_script(s, script);
            const auto err = inlay_surface_error(s);
            ok &= check(!loaded && err.chars && std::strstr(err.chars, reason), reason);
        };
        reject(ETCH_STR_LIT("export function render(){return <RadioGroup items={['City','City']}/>;}"),
               "RadioGroup items[0] and items[1] have duplicate values");
        reject(ETCH_STR_LIT("export function render(){return <ToggleGroup items={[{label:'A',value:'x'},{label:'B',value:'x'}]}/>;}"),
               "ToggleGroup items[0] and items[1] have duplicate values");
        reject(ETCH_STR_LIT("export function render(){return <RadioGroup items={new Array(65537)}/>;}"), "Use a VirtualList");
        reject(ETCH_STR_LIT("export function render(){return <Tabs items={new Array(65537)}/>;}"), "Use a VirtualList");
        inlay_surface_destroy(s);
    }

    // 2. RadioGroup removed option clears stale value and blocks required Form submit
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kRadio[] = R"JS(
export function render(st) {
  return (
    <Form id="rf" onSubmit={d => { state.ok = d; }} onInvalid={a => { state.bad = a; }}>
      <RadioGroup id="rg" name="point" required items={st.gone ? ['South', 'North'] : ['East', 'South']} />
      <Button id="rf_go" type="submit">Save</Button>
    </Form>
  );
}
)JS";
        ok &= check(s && inlay_surface_set_script(s, {kRadio, uint32_t(sizeof(kRadio) - 1u), true}),
                    "RadioGroup stale-option fixture loads");
        step(s); step(s);
        uint32_t cnt = 0; const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t rg_id = find_surface_eid(nodes, cnt, view.id, "rg");
        const auto east_b = etch_element_bounds(etch_id_index(rg_id, etch_id("East")));
        click_pt(s, east_b.x + east_b.w * 0.5f, east_b.y + east_b.h * 0.5f);
        // Remove 'East' from items and submit
        ok &= check(inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"gone\":true}")), "update RadioGroup items");
        step(s); step(s);
        nodes = inlay_surface_nodes(s, &cnt);
        const auto go_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "rf_go"));
        click_pt(s, go_b.x + go_b.w * 0.5f, go_b.y + go_b.h * 0.5f);
        const EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && !std::strstr(js.chars, "\"ok\"") && std::strstr(js.chars, "\"point\""),
                    "RadioGroup rejects required submit after previously chosen option is removed");
        inlay_surface_destroy(s);
    }

    // 3. Disabled DatePicker/Calendar/TimeField/ColorPicker/TreeItem + Form disabled required exclusion + TreeItem boolean onToggle
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kDisabled[] = R"JS(
export function render(st) {
  return (
    <Col gap={8}>
      <Form id="df" onSubmit={d => { state.sub = d; }} onInvalid={a => { state.inv = a; }}>
        <Input id="d_req" name="archived" required disabled />
        <Input id="ro_in" name="kept" readOnly defaultValue="retain" />
        <Checkbox id="d_chk" name="ok" required disabled label="Locked" />
        <Select id="d_sel" name="store" required disabled items={['A', 'B']} />
        <RadioGroup id="d_rg" name="zone" required disabled items={['X', 'Y']} />
        <Button id="df_go" type="submit">Submit</Button>
      </Form>
      <DatePicker id="d_dp" defaultValue="2026-12-14" disabled onChange={v => { state.dp = v; }} />
      <Calendar id="d_cal" defaultValue="2026-12-14" disabled onChange={v => { state.cal = v; }} />
      <TimeField id="d_tf" defaultValue="10:00" disabled onChange={v => { state.tf = v; }} />
      <ColorPicker id="d_cp" defaultValue="#00FF00" disabled onChange={v => { state.cp = v; }} />
      <Tree id="d_tree" height={80}>
        <TreeItem id="d_ti" label="LockedNode" disabled defaultOpen={false} onToggle={o => { state.tiDis = o; }}>
          <TreeItem label="Child" leaf />
        </TreeItem>
        <TreeItem id="e_ti" label="LiveNode" defaultOpen={false} onToggle={o => { state.tiOpen = o; state.tiType = typeof o; }}>
          <TreeItem label="Leaf" leaf />
        </TreeItem>
      </Tree>
    </Col>
  );
}
)JS";
        ok &= check(s && inlay_surface_set_script(s, {kDisabled, uint32_t(sizeof(kDisabled) - 1u), true}),
                    "disabled controls & form exclusion fixture loads");
        step(s); step(s);
        uint32_t cnt = 0; const auto* nodes = inlay_surface_nodes(s, &cnt);
        // Submit Form: disabled required fields must not block or submit; readOnly field must submit.
        const auto go_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "df_go"));
        click_pt(s, go_b.x + go_b.w * 0.5f, go_b.y + go_b.h * 0.5f);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && !std::strstr(js.chars, "\"inv\"") &&
                    std::strstr(js.chars, "\"kept\":\"retain\"") &&
                    !std::strstr(js.chars, "\"archived\"") &&
                    !std::strstr(js.chars, "\"ok\"") &&
                    !std::strstr(js.chars, "\"store\"") &&
                    !std::strstr(js.chars, "\"zone\""),
                    "disabled required fields neither block submit nor serialize; readOnly submits");
        // Check a11y disabled state on DatePicker, TimeField, ColorPicker, TreeItem
        auto is_a11y_disabled = [&](const char* name) {
            EtchA11yNode a = {};
            return etch_find_a11y_node(find_surface_eid(nodes, cnt, view.id, name), &a, ctx, nullptr) &&
                   (a.state_flags & ETCH_A11Y_STATE_DISABLED) != 0u;
        };
        ok &= check(is_a11y_disabled("d_dp") && is_a11y_disabled("d_tf") &&
                    is_a11y_disabled("d_cp") && is_a11y_disabled("d_ti"),
                    "DatePicker, TimeField, ColorPicker, and TreeItem expose A11Y_STATE_DISABLED");
        // Verify disabled controls reject clicks and keyboard mutations
        const auto dp_b = etch_element_bounds(find_surface_eid(nodes, cnt, view.id, "d_dp"));
        click_pt(s, dp_b.x + dp_b.w * 0.5f, dp_b.y + dp_b.h * 0.5f);
        const uint32_t tf_id = find_surface_eid(nodes, cnt, view.id, "d_tf");
        etch_request_focus(etch_id_index(tf_id, 1u)); step(s); press_key(s, SDLK_UP);
        const uint32_t cp_id = find_surface_eid(nodes, cnt, view.id, "d_cp");
        etch_request_focus(etch_id_index(cp_id, 0xC001u)); step(s); press_key(s, SDLK_LEFT);
        const uint32_t dti_id = find_surface_eid(nodes, cnt, view.id, "d_ti");
        etch_request_focus(dti_id); step(s); press_key(s, SDLK_RIGHT);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && !std::strstr(js.chars, "\"dp\"") && !std::strstr(js.chars, "\"tf\"") &&
                    !std::strstr(js.chars, "\"cp\"") && !std::strstr(js.chars, "\"tiDis\""),
                    "disabled DatePicker, TimeField, ColorPicker, and TreeItem ignore mutations");
        // Verify live TreeItem onToggle emits boolean true on expand and false on collapse
        const uint32_t eti_id = find_surface_eid(nodes, cnt, view.id, "e_ti");
        ok &= check(etch_perform_a11y_action(eti_id, ETCH_A11Y_ACT_EXPAND, 0, {}, ctx, nullptr), "expand live TreeItem");
        step(s); step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"tiOpen\":true") && std::strstr(js.chars, "\"tiType\":\"boolean\""),
                    "TreeItem onToggle dispatches boolean true on expand");
        ok &= check(etch_perform_a11y_action(eti_id, ETCH_A11Y_ACT_COLLAPSE, 0, {}, ctx, nullptr), "collapse live TreeItem");
        step(s); step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"tiOpen\":false") && std::strstr(js.chars, "\"tiType\":\"boolean\""),
                    "TreeItem onToggle dispatches boolean false on collapse");
        inlay_surface_destroy(s);
    }

    // 4. Calendar keyboard navigation crosses disabledDates without deadlocking and clears focus when disabled
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kCalNav[] = R"JS(
export function render(st) {
  return <Calendar id="nav_cal" defaultValue="2024-02-25" disabledDates={['2024-02-26']}
    disabled={!!st.locked} onChange={v => { state.picked = v; }} />;
}
)JS";
        ok &= check(s && inlay_surface_set_script(s, {kCalNav, uint32_t(sizeof(kCalNav) - 1u), true}),
                    "Calendar disabledDates navigation fixture loads");
        step(s); step(s);
        uint32_t cnt = 0; const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t cal_id = find_surface_eid(nodes, cnt, view.id, "nav_cal");
        const uint32_t grid_id = etch_id_index(cal_id, 11u);
        const uint32_t day25 = etch_id_index(grid_id, 20240225u);
        const uint32_t day27 = etch_id_index(grid_id, 20240227u);
        etch_request_focus(day25); step(s);
        // Step right onto disabled 2024-02-26 (Enter must not select), then right again to 2024-02-27 and Enter
        press_key(s, SDLK_RIGHT); press_key(s, SDLK_RETURN);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && !std::strstr(js.chars, "\"picked\""),
                    "Enter on disabledDates day does not select it");
        press_key(s, SDLK_RIGHT); press_key(s, SDLK_RETURN);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"picked\":\"2024-02-27\""),
                    "ArrowRight crosses disabledDates onto 2024-02-27 and selects it");
        // Dynamically locking the calendar clears focus before emitting a11y semantics on the same frame
        ok &= check(etch_focused(day27) && inlay_surface_set_state_json(s, ETCH_STR_LIT("{\"locked\":true}")),
                    "lock focused calendar");
        step(s);
        EtchA11yNode d27 = {};
        ok &= check(etch_find_a11y_node(day27, &d27, ctx, nullptr) &&
                    (d27.state_flags & ETCH_A11Y_STATE_DISABLED) != 0u &&
                    (d27.state_flags & ETCH_A11Y_STATE_FOCUSED) == 0u,
                    "locking Calendar clears focus before emitting disabled cell semantics");
        inlay_surface_destroy(s);
    }

    return ok;
}

static bool test_round3_audit_fixes(EtchContext* ctx, const InlaySurfaceDesc& desc) {
    bool ok = true;
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640; frame.viewport_h = 520; frame.dt_seconds = 1.f / 60.f;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("r3-audit"); view.width_px = 640; view.height_px = 520;
    const auto step = [&](InlaySurface* s) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(s, &view);
        etch_end_frame(ctx);
    };
    const auto click_pt = [&](InlaySurface* s, float x, float y) {
        frame.pointer_pos = {x, y}; frame.pointer_down = true; step(s);
        frame.pointer_down = false; step(s); step(s);
    };
    const auto press_key = [&](InlaySurface* s, uint32_t key) {
        frame.key_pressed_code = key; step(s);
        frame.key_pressed_code = 0; step(s);
    };
    const auto find_a11y = [&](EtchA11yRole role, const char* label, EtchA11yNode* out) -> bool {
        const uint32_t n = etch_a11y_node_count(ctx, nullptr);
        for (uint32_t i = 0u; i < n; ++i) {
            EtchA11yNode an{};
            if (etch_get_a11y_node(i, &an, ctx, nullptr) && an.role == role &&
                (!label || (an.label.chars && an.label.length == std::strlen(label) &&
                            std::memcmp(an.label.chars, label, an.label.length) == 0))) {
                if (out) *out = an;
                return true;
            }
        }
        return false;
    };

    // 1. R3-01: Modal + overflowing Select + Toast z-order & Esc cascade
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kScript[] = R"JS(
export function render() {
  const [m, setM] = useState(true);
  const [t, setT] = useState(true);
  const [sel, setSel] = useState(1);
  state.modalOpen = m;
  state.sel = sel;
  return (
    <Col cls="w-full h-full p-4 gap-2 bg-surface">
      <Modal id="r3m" title="Modal" open={m} onClose={() => { setM(false); state.modalClosed = true; }}>
        <Select id="r3sel" ariaLabel="Dept" value={sel} onChange={v => { setSel(v); state.picked = v; }}>
          {[1,2,3,4,5,6,7,8].map(i => <Option key={i} value={i} label={'Opt ' + i} />)}
        </Select>
      </Modal>
      <Toast id="r3tst" open={t} title="Notice" actionLabel="ActNow" onAction={() => { state.toastAct = true; }} onDismiss={() => setT(false)} />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}), "R3-01 script loads");
        for (int i = 0; i < 20; ++i) step(s);
        // Click Toast action button above Modal backdrop: must trigger toastAct without closing Modal.
        EtchA11yNode act_btn{};
        ok &= check(find_a11y(ETCH_A11Y_BUTTON, "ActNow", &act_btn) && act_btn.bounds.w > 10.f, "R3-01 Toast action found");
        click_pt(s, act_btn.bounds.x + act_btn.bounds.w * 0.5f, act_btn.bounds.y + act_btn.bounds.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"toastAct\":true") != nullptr &&
                        std::strstr(js.chars, "\"modalOpen\":true") != nullptr,
                    "R3-01 Toast click triggers onAction without closing Modal");
        // Open Select inside Modal, press Escape -> closes Select only, Modal remains open.
        uint32_t cnt = 0u;
        const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t sel_eid = find_surface_eid(nodes, cnt, view.id, "r3sel");
        const auto sb = etch_element_bounds(sel_eid);
        click_pt(s, sb.x + sb.w * 0.5f, sb.y + sb.h * 0.5f);
        for (int i = 0; i < 12; ++i) step(s);
        EtchA11yNode opt8{};
        ok &= check(find_a11y(ETCH_A11Y_LIST_ITEM, "Opt 8", &opt8), "R3-01 Select option 8 open inside Modal");
        press_key(s, SDLK_ESCAPE);
        for (int i = 0; i < 36; ++i) step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"modalOpen\":true") != nullptr &&
                        !find_a11y(ETCH_A11Y_LIST_ITEM, "Opt 8", nullptr),
                    "R3-01 Escape closes Select first while Modal stays open");
        // Re-open Select and click overflowing Opt 8 -> picks 8 and keeps Modal open.
        click_pt(s, sb.x + sb.w * 0.5f, sb.y + sb.h * 0.5f);
        for (int i = 0; i < 12; ++i) step(s);
        ok &= check(find_a11y(ETCH_A11Y_LIST_ITEM, "Opt 8", &opt8), "R3-01 Select option 8 re-opened");
        click_pt(s, opt8.bounds.x + opt8.bounds.w * 0.5f, opt8.bounds.y + opt8.bounds.h * 0.5f);
        for (int i = 0; i < 12; ++i) step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"picked\":8") != nullptr &&
                        std::strstr(js.chars, "\"modalOpen\":true") != nullptr,
                    "R3-01 clicking overflowing Select option inside Modal commits 8 without closing Modal");
        inlay_surface_destroy(s);
    }

    // 2. R3-02 (JS fuzzyMatch UTF-16 indices) + R3-03 (bindOpen on Toast/Sheet/Menu/TreeItem) + R3-04 (Link payload/a11y)
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kScript[] = R"JS(
const openSig = createSignal(false);
export function render() {
  const fh = fuzzyMatch('北', '大包丗');
  const th = fuzzyMatch('北灯', '北厅吊灯闪烁');
  state.fuzzyOk = !fh.matched && th.matched && th.positions.length === 2 && th.positions[0] === 0 && th.positions[1] === 3;
  return (
    <Col cls="w-full h-full p-4 gap-2 bg-surface">
      <Button id="r3open" onClick={() => batchSignals(() => openSig.set(true))}>OpenAll</Button>
      <Tree id="r3tree"><TreeItem id="r3ti" label="Folder" bindOpen={openSig}><Text id="r3tc">LeafNode</Text></TreeItem></Tree>
      <Toast id="r3bt" bindOpen={openSig} title="BoundToast" />
      <Sheet id="r3bs" bindOpen={openSig} edge="bottom" extent={120}><Text>SheetBody</Text></Sheet>
      <Link id="r3lk1" href="https://example.com/a" onClick={u => { state.lk1 = u; }}>SoloLink</Link>
      <Link id="r3lk2" onClick={u => { state.lk2 = (u === null ? 'NULL_OK' : typeof u); }}>NoHrefLink</Link>
      <Text>Go <Link id="r3lkin" href="https://example.com/in" onClick={u => { state.lkin = u; }}>InlineLink</Link> now</Text>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}), "R3-02/03/04 script loads");
        for (int i = 0; i < 16; ++i) step(s);
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"fuzzyOk\":true") != nullptr, "R3-02 JS fuzzyMatch CJK UTF-16 ok");
        ok &= check(!find_a11y(ETCH_A11Y_STATIC_TEXT, "BoundToast", nullptr) &&
                        !find_a11y(ETCH_A11Y_STATIC_TEXT, "LeafNode", nullptr) &&
                        !find_a11y(ETCH_A11Y_STATIC_TEXT, "SheetBody", nullptr),
                    "R3-03 bindOpen(false) keeps Toast, TreeItem and Sheet closed initially");
        // Verify standalone + inline Link roles, non-zero bounds, and href/null payloads before Sheet opens
        EtchA11yNode lk1{}, lk2{}, lkin{};
        ok &= check(find_a11y(ETCH_A11Y_LINK, "SoloLink", &lk1) && lk1.bounds.w > 10.f &&
                        find_a11y(ETCH_A11Y_LINK, "NoHrefLink", &lk2) && lk2.bounds.w > 10.f &&
                        find_a11y(ETCH_A11Y_LINK, "InlineLink", &lkin) && lkin.bounds.w > 10.f,
                    "R3-04 standalone and inline Links expose Link role with non-zero bounds");
        etch_perform_a11y_action(lk1.id, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr); step(s); step(s);
        etch_perform_a11y_action(lk2.id, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr); step(s); step(s);
        etch_perform_a11y_action(lkin.id, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr); step(s); step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"lk1\":\"https://example.com/a\"") != nullptr &&
                        std::strstr(js.chars, "\"lk2\":\"NULL_OK\"") != nullptr &&
                        std::strstr(js.chars, "\"lkin\":\"https://example.com/in\"") != nullptr,
                    "R3-04 standalone and inline Links emit href string or null payload");
        EtchA11yNode ob{};
        ok &= check(find_a11y(ETCH_A11Y_BUTTON, "OpenAll", &ob), "R3-03 OpenAll button found");
        click_pt(s, ob.bounds.x + ob.bounds.w * 0.5f, ob.bounds.y + ob.bounds.h * 0.5f);
        for (int i = 0; i < 20; ++i) step(s);
        ok &= check(find_a11y(ETCH_A11Y_STATIC_TEXT, "BoundToast", nullptr) &&
                        find_a11y(ETCH_A11Y_STATIC_TEXT, "LeafNode", nullptr) &&
                        find_a11y(ETCH_A11Y_STATIC_TEXT, "SheetBody", nullptr),
                    "R3-03 bindOpen(true) opens Toast, TreeItem and Sheet");
        inlay_surface_destroy(s);
    }

    // 3. R3-07 (declarative <Terminal ansi> OSC 8 + ZWJ emoji) + R3-08 (<Doc> link a11y bounds/click) + R3-09 (Table numeric blank last)
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kScript[] = R"JS(
export function render() {
  return (
    <Col cls="w-full h-full p-4 gap-2 bg-surface">
      <Terminal id="r3term" cols={32} rows={3}
        ansi={'\x1b]8;;https://example.com/term\x1b\\TermLink\x1b]8;;\x1b\\ \uD83D\uDC69\uD83C\uDFFD\u200D\uD83D\uDD2C'}
        onLinkClick={e => { state.termLinkId = e.hyperlinkId; }} />
      <Doc id="r3doc" height={72} markdown={'Read [DocLink](https://example.com/doc) here'}
        onLinkClick={e => { state.docUrl = e.url; }} />
      <Table id="r3tbl" height={160} sortColumn={1} sortDesc={true}
        columns={[{key:'name',title:'Name'},{key:'val',title:'Val',numeric:true,sortable:true}]}
        rows={[{name:'A',val:'$10'},{name:'Blank',val:''},{name:'Big',val:'$900'}]}
        onRowClick={e => { state.clickedRow = e.row; }} />
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}), "R3-07/08/09 script loads");
        for (int i = 0; i < 12; ++i) step(s);
        // R3-07: click row 0 col 2 inside Terminal where "TermLink" is rendered
        uint32_t cnt = 0u;
        const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t term_eid = find_surface_eid(nodes, cnt, view.id, "r3term");
        const auto tb = etch_element_bounds(etch_id_index(term_eid, 0x7E4Au));
        ok &= check(tb.w > 40.f && tb.h > 20.f, "R3-07 Terminal grid has non-zero bounds");
        click_pt(s, tb.x + 14.f, tb.y + 8.f);
        for (int i = 0; i < 4; ++i) step(s);
        // R3-08: Doc link a11y bounds non-zero and PRESS triggers onLinkClick
        EtchA11yNode dlk{};
        ok &= check(find_a11y(ETCH_A11Y_LINK, "DocLink", &dlk) && dlk.bounds.w > 20.f && dlk.bounds.h > 10.f,
                    "R3-08 Doc link has non-zero a11y bounds");
        etch_perform_a11y_action(dlk.id, ETCH_A11Y_ACT_PRESS, 0.f, {}, ctx, nullptr);
        step(s); step(s);
        // R3-09: verify descending numeric sort places Blank row LAST (after $900 and $10)
        EtchA11yNode c_big{}, c_a{}, c_blank{};
        const bool got_cells = find_a11y(ETCH_A11Y_STATIC_TEXT, "Big", &c_big) &&
                               find_a11y(ETCH_A11Y_STATIC_TEXT, "A", &c_a) &&
                               find_a11y(ETCH_A11Y_STATIC_TEXT, "Blank", &c_blank);
        ok &= check(got_cells && c_big.bounds.y < c_a.bounds.y && c_a.bounds.y < c_blank.bounds.y,
                    "R3-09 Table descending numeric sort keeps blank cell at bottom");
        EtchStr js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"termLinkId\":1") != nullptr,
                    "R3-07 declarative Terminal triggers OSC 8 onLinkClick with hyperlinkId=1");
        ok &= check(js.chars && std::strstr(js.chars, "\"docUrl\":\"https://example.com/doc\"") != nullptr,
                    "R3-08 Doc link a11y Press triggers onLinkClick");
        inlay_surface_destroy(s);
    }

    // 4. Review follow-up regressions: nested Titled+Headless Modal, items-Menu in Headless Modal,
    //    4-byte surrogate-pair fuzzyMatch, bindOpen on Menu, composable Menu trigger/a11y/Kbd,
    //    declarative Terminal LF->CRLF incremental append, and Table ascending blank stability.
    {
        auto* s = inlay_surface_create(ctx, &desc);
        static const char kScript[] = R"JS(
const menuSig = createSignal(false);
export function render(st) {
  const [outerM, setOuterM] = useState(true);
  const [innerH, setInnerH] = useState(true);
  const [termLines, setTermLines] = useState('Row0\nRow1');
  const em = fuzzyMatch('🚀x', 'a🚀b_x');
  state.outerM = outerM;
  state.innerH = innerH;
  state.surrogateOk = em.matched && em.positions.length === 2 && em.positions[0] === 1 && em.positions[1] === 5;
  return (
    <Col cls="w-full h-full p-4 gap-2 bg-surface">
      <Button id="r3_mopen" onClick={() => batchSignals(() => menuSig.set(true))}>OpenMenuSig</Button>
      <Menu id="r3_bmenu" label="SigMenu" open={false} bindOpen={menuSig}
        onClose={() => batchSignals(() => menuSig.set(false))}
        items={[{label:'SigItem', value:'si'}]} />
      <Menu id="r3_cmenu" onSelect={e => { state.cmenuLbl = e.label; state.cmenuVal = e.value; }}>
        <Button id="r3_ctrig">CustomTrig</Button>
        <MenuItem id="r3_cmi" value="act"><Text>DoAction</Text><Kbd>Ctrl+D</Kbd></MenuItem>
        <MenuItem id="r3_cdis" disabled>DisabledItem</MenuItem>
      </Menu>
      <Button id="r3_tadd" onClick={() => setTermLines(v => v + '\nRow2')}>AppendTerm</Button>
      <Terminal id="r3_tinc" cols={24} rows={4} ansi={termLines} />
      <Table id="r3_tasc" height={140} sortColumn={1} sortDesc={false}
        columns={[{key:'name',title:'Name'},{key:'val',title:'Val',numeric:true,sortable:true}]}
        rows={[{name:'NA1',val:''},{name:'High',val:'$50'},{name:'NA2',val:'N/A'},{name:'Low',val:'$5'}]} />
      <Modal id="r3_outer" title="Outer" open={outerM} onClose={() => setOuterM(false)}>
        <Text>OuterBody</Text>
        <Modal id="r3_inner_h" headless open={innerH} onClose={() => setInnerH(false)}>
          <Col p={12}><Text>InnerHeadless</Text></Col>
        </Modal>
      </Modal>
    </Col>
  );
}
)JS";
        ok &= check(inlay_surface_set_script(s, {kScript, uint32_t(sizeof(kScript) - 1u), true}), "R3 review extra script loads");
        for (int i = 0; i < 16; ++i) step(s);
        EtchStr js = inlay_surface_state_json(s);
        // 'a'(0) + '🚀'(1,2) + 'b'(3) + '_'(4) + 'x'(5) -> positions [1, 5]
        ok &= check(js.chars && std::strstr(js.chars, "\"surrogateOk\":true") != nullptr,
                    "R3-02 JS fuzzyMatch 4-byte emoji surrogate pair UTF-16 index ok");
        // Press Escape once -> closes inner Headless Modal only; Outer Titled Modal stays open!
        press_key(s, SDLK_ESCAPE);
        for (int i = 0; i < 24; ++i) step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"innerH\":false") != nullptr &&
                        std::strstr(js.chars, "\"outerM\":true") != nullptr,
                    "R3-01 Escape closes nested Headless Modal first while outer Titled Modal stays open");
        // Press Escape second time -> now closes outer Titled Modal cleanly!
        press_key(s, SDLK_ESCAPE);
        for (int i = 0; i < 24; ++i) step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"outerM\":false") != nullptr,
                    "R3-01 second Escape closes outer Titled Modal cleanly");
        // R3-03: bindOpen overrides literal open={false} on Menu
        ok &= check(!find_a11y(ETCH_A11Y_MENU_ITEM, "SigItem", nullptr), "R3-03 Menu bindOpen(false) initially closed");
        EtchA11yNode omb{};
        ok &= check(find_a11y(ETCH_A11Y_BUTTON, "OpenMenuSig", &omb), "R3-03 OpenMenuSig button found");
        click_pt(s, omb.bounds.x + omb.bounds.w * 0.5f, omb.bounds.y + omb.bounds.h * 0.5f);
        for (int i = 0; i < 16; ++i) step(s);
        ok &= check(find_a11y(ETCH_A11Y_MENU_ITEM, "SigItem", nullptr), "R3-03 Menu bindOpen(true) opens menu");
        press_key(s, SDLK_ESCAPE);
        for (int i = 0; i < 16; ++i) step(s);
        // R3-05: Composable Menu custom trigger explicit id addressable, MenuItem a11y/disabled, Kbd excluded from label
        uint32_t cnt = 0u;
        const auto* nodes = inlay_surface_nodes(s, &cnt);
        const uint32_t ctrig_eid = find_surface_eid(nodes, cnt, view.id, "r3_ctrig");
        const auto ctb = etch_element_bounds(ctrig_eid);
        ok &= check(ctb.w > 20.f && ctb.h > 10.f, "R3-05 custom trigger explicit id has valid bounds");
        click_pt(s, ctb.x + ctb.w * 0.5f, ctb.y + ctb.h * 0.5f);
        for (int i = 0; i < 16; ++i) step(s);
        EtchA11yNode cmi{}, cdis{};
        ok &= check(find_a11y(ETCH_A11Y_MENU_ITEM, "DoAction", &cmi) &&
                        find_a11y(ETCH_A11Y_MENU_ITEM, "DisabledItem", &cdis) &&
                        (cdis.state_flags & ETCH_A11Y_STATE_DISABLED) != 0u,
                    "R3-05 composable MenuItem exposes role, disabled state, and excludes Kbd from label");
        click_pt(s, cmi.bounds.x + cmi.bounds.w * 0.5f, cmi.bounds.y + cmi.bounds.h * 0.5f);
        for (int i = 0; i < 10; ++i) step(s);
        js = inlay_surface_state_json(s);
        ok &= check(js.chars && std::strstr(js.chars, "\"cmenuLbl\":\"DoAction\"") != nullptr &&
                        std::strstr(js.chars, "\"cmenuVal\":\"act\"") != nullptr,
                    "R3-05 composable Menu onSelect receives clean label without Kbd text");
        // R3-09: Table ascending numeric sort keeps NA1 before NA2 stably at the bottom after Low & High
        EtchA11yNode low{}, high{}, na1{}, na2{};
        const bool got_asc = find_a11y(ETCH_A11Y_STATIC_TEXT, "Low", &low) &&
                             find_a11y(ETCH_A11Y_STATIC_TEXT, "High", &high) &&
                             find_a11y(ETCH_A11Y_STATIC_TEXT, "NA1", &na1) &&
                             find_a11y(ETCH_A11Y_STATIC_TEXT, "NA2", &na2);
        ok &= check(got_asc && low.bounds.y < high.bounds.y && high.bounds.y < na1.bounds.y && na1.bounds.y < na2.bounds.y,
                    "R3-09 Table ascending numeric sort anchors non-numeric/blank rows stably at bottom");
        // R3-07: Incremental declarative Terminal append works without error
        EtchA11yNode tadd{};
        ok &= check(find_a11y(ETCH_A11Y_BUTTON, "AppendTerm", &tadd), "R3-07 AppendTerm button found");
        click_pt(s, tadd.bounds.x + tadd.bounds.w * 0.5f, tadd.bounds.y + tadd.bounds.h * 0.5f);
        for (int i = 0; i < 6; ++i) step(s);
        ok &= check(!inlay_surface_stats(s).has_error, "R3-07 declarative Terminal incremental LF append clean");
        inlay_surface_destroy(s);
    }
    return ok;
}
int main(int argc, char **argv) {
    auto config = etch_context_desc_default();
    config.headless = true;
    auto *context = etch_create_context(&config);
    if (!context)
        return 1;
    if (argc == 3 && std::strcmp(argv[1], "--native-sound") == 0) {
        const bool ok = native_sound_probe(context, argv[2]);
        etch_destroy_context(context);
        return ok ? 0 : 1;
    }
    if (argc == 5 && std::strcmp(argv[1],"--native-media")==0) {
        const bool passed=native_media_probe(context,argv[2],argv[3],argv[4]);
        etch_destroy_context(context);return passed?0:1;
    }
    // Functional checks tolerate host scheduling; deadline checks use a separate default VM.
    auto functional_desc = inlay_surface_desc_default();
    functional_desc.max_tick_ms = 50;
    if (argc == 3 && std::strcmp(argv[1], "--route-history") == 0) {
        const bool passed = test_route_history(context, functional_desc, argv[2]);
        etch_destroy_context(context);
        return passed ? 0 : 1;
    }
    auto *surface = inlay_surface_create(context, &functional_desc);
    if (!surface) {
        etch_destroy_context(context);
        return 1;
    }
    if (argc > 1 && !std::strcmp(argv[1], "--sortable")) {
        const bool passed = sortable_interactions(context, functional_desc, argc > 2 ? argv[2] : nullptr);
        inlay_surface_destroy(surface);
        etch_destroy_context(context);
        return passed ? 0 : 1;
    }
    bool ok = silent_media_types(context, functional_desc);
    ok &= sortable_interactions(context, functional_desc, nullptr);
    ok &= test_picker_semantics(context);
    ok &= span_table_lifetime(context, functional_desc);
    ok &= reactive_controls(context, functional_desc);
    ok &= mapped_reload(context, functional_desc);
    ok &= test_mobile_bundle(context, functional_desc);
    ok &= test_mobile_declarative_ui(context, functional_desc);
    ok &= test_image_loader_trim(context);
    if (argc > 1) {
        char route_path[512];
        std::snprintf(route_path, sizeof(route_path), "%s-route.js", argv[1]);
        ok &= test_route_history(context, functional_desc, route_path);
        ok &= test_hmr_storage(context, functional_desc, argv[1]);
    }
    ok &= test_candidate_host_effects(context, functional_desc, argc > 1 ? argv[1] : nullptr);
    ok &= async_action_lifecycle(context, functional_desc, argc > 1 ? argv[1] : nullptr);
    ok &= styled_surface_controls(context, functional_desc);
    ok &= expanded_surface_primitives(context, functional_desc);
    ok &= i2_reactive_reconciler_upgrades(context, functional_desc);
    ok &= test_expressive_surface_and_bridges(context, functional_desc);
    ok &= test_jsx_transpiler(context, functional_desc);
    ok &= test_cls_colors_and_themes(context, functional_desc);
    ok &= test_transitions_zero_idle_ticks(context, functional_desc);
    ok &= test_surface_layout_and_click_regressions(context, functional_desc);
    if (argc > 2) ok &= test_terminal_scrolled_rows(context, functional_desc);
    ok &= test_extended_widgets_and_compositing(context, functional_desc);
    ok &= test_payload_and_widget_edge_cases(context, functional_desc);
    const auto script = ETCH_STR_LIT(
        "function render(s){return "
        "h('box',{axis:'column',gap:8,padding:12,bg:'var(--etch-bg-elevated)',radius:'panel',"
        "animateLayout:true},h('text',{text:'Count "
        "'+(s.count||0)}),h('button',{text:'Increment',onClick:'increment'}));} function "
        "onEvent(name,payload,s){if(name==='increment')s.count=(s.count||0)+1;if(name==='host')"
        "action('ping',payload);}");
    ok &= check(inlay_surface_set_state_json(surface, ETCH_STR_LIT("{\"count\":7}")),
                "state before source");
    ok &= check(inlay_surface_set_script(surface, script), "basic script");
    if (inlay_surface_stats(surface).has_error)
        std::printf("%.*s\n", int(inlay_surface_error(surface).length),
                    inlay_surface_error(surface).chars);
    uint32_t count = 0;
    const auto *nodes = inlay_surface_nodes(surface, &count);
    ok &= check(count == 3 && nodes[0].first_child == 1 && nodes[1].next_sibling == 2,
                "flat node links");
    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("increment"), ETCH_STR_LIT("null")),
                "dispatch");
    auto state = inlay_surface_state_json(surface);
    ok &=
        check(state.length == 11 && !std::memcmp(state.chars, "{\"count\":8}", 11), "event state");
    const auto before = inlay_surface_stats(surface).js_ticks;
    auto view = inlay_surface_view_desc_default();
    view.id = etch_id("script-view");
    for (int frame = 0; frame < 32; ++frame) {
        auto f = etch_frame_desc_default();
        f.viewport_w = 640;
        f.viewport_h = 480;
        etch_begin_frame(context, &f);
        inlay_surface_view(surface, &view);
        etch_end_frame(context);
    }
    ok &= check(inlay_surface_stats(surface).js_ticks == before, "zero idle JS ticks");
    if (argc > 2)
        ok &= check(etch_render_headless_png(context, 640, 480, argv[2], etch_color_black(255)),
                    "surface screenshot");
    int calls = 0;
    ok &= inlay_surface_bind_action(surface, ETCH_STR_LIT("ping"), action, &calls);
    ok &= check(inlay_surface_dispatch(surface, ETCH_STR_LIT("host"), ETCH_STR_LIT("{}")) &&
                    calls == 1,
                "bound action");
    auto setter_desc = inlay_surface_desc_default();
    setter_desc.max_tick_ms = 8.0f;
    auto *setter = inlay_surface_create(context, &setter_desc);
    if (!setter)
        return 1;
    // Script-defined global setters must run under the same watchdog as events.
    ok &= check(inlay_surface_set_script(
                    setter, ETCH_STR_LIT("function render(){return h('text',{text:'setter'})} "
                                         "Object.defineProperty(globalThis,'state',{get(){return "
                                         "{}},set(){while(true){}},configurable:true});")),
                "hostile setter installed");
    auto setter_start = SDL_GetPerformanceCounter();
    ok &= check(!inlay_surface_set_state_json(setter, ETCH_STR_LIT("{}")),
                "state setter interrupted");
    ok &= check(double(SDL_GetPerformanceCounter() - setter_start) * 1000 /
                        double(SDL_GetPerformanceFrequency()) <
                    40,
                "setter deadline");
    ok &= check(inlay_surface_set_script(setter, script), "setter recovery");
    inlay_surface_destroy(setter);
    ok &= check(!inlay_surface_set_state_json(surface, ETCH_STR_LIT("{broken")),
                "invalid JSON rejected");
    ok &= inlay_surface_set_script(surface, script);
    ok &= check(
        inlay_surface_set_script(
            surface, ETCH_STR_LIT("state.n=0;Promise.resolve().then(()=>{state.n=42});function "
                                  "render(){return h('text',{text:String(state.n)})}")),
        "promise script");
    state = inlay_surface_state_json(surface);
    ok &= check(state.length && std::strstr(state.chars, "42"), "promise jobs drained");
    ok &= check(inlay_surface_set_script(
                    surface, ETCH_STR_LIT("let once=false;function "
                                          "render(){if(!once){once=true;Promise.resolve().then(()=>"
                                          "state.n=43)}return h('text',{text:String(state.n)})}")),
                "render jobs settle");
    state = inlay_surface_state_json(surface);
    ok &= check(std::strstr(state.chars, "43"), "render promise state");
    ok &= check(
        !inlay_surface_set_script(
            surface,
            ETCH_STR_LIT("Promise.resolve().then(()=>action('ping',null));throw Error('failed');")),
        "failed script queues job");
    const int old_calls = calls;
    ok &= check(inlay_surface_set_script(surface, script) && calls == old_calls,
                "failed script jobs discarded");
    ok &= check(
        !inlay_surface_set_script(
            surface,
            ETCH_STR_LIT(
                "state.x='a'.repeat(270000);function render(){return h('text',{text:'big'})}")),
        "oversized state fails update");
    ok &= check(inlay_surface_set_script(surface, script), "oversized state recovery");
    ok &= check(inlay_surface_set_script(
                    surface, ETCH_STR_LIT("function render(){return h('text',{text:'json'})}")),
                "JSON dispatch script");
    const int json_calls = calls;
    ok &= check(!inlay_surface_dispatch(surface, ETCH_STR_LIT("ping"), ETCH_STR_LIT("not JSON")) &&
                    calls == json_calls,
                "host action validates JSON");
    ok &= check(
        !inlay_surface_set_script(
            surface,
            ETCH_STR_LIT(
                "state=undefined;function render(){return h('text',{text:'invalid state'})}")),
        "undefined state rejected");
    ok &= check(inlay_surface_set_script(surface, script), "recover valid persisted state");
    ok &= check(
        !inlay_surface_set_script(
            surface, ETCH_STR_LIT("Promise.resolve().then(()=>{throw Error('oops')});function "
                                  "render(){return h('text',{text:'no'})}")),
        "unhandled Promise rejection reported");
    ok &= check(inlay_surface_set_script(
                    surface, ETCH_STR_LIT("Promise.reject(Error('caught')).catch(()=>{});function "
                                          "render(){return h('text',{text:'yes'})}")),
                "handled rejection allowed");
    auto big_desc = inlay_surface_desc_default();
    big_desc.max_nodes = 65536;
    big_desc.max_text_bytes = 1048576;
    big_desc.max_tick_ms = 0.2f;
    auto *big = inlay_surface_create(context, &big_desc);
    ok &= check(big != nullptr, "large tree surface");
    if (big) {
        const auto started = SDL_GetPerformanceCounter();
        ok &= check(
            !inlay_surface_set_script(
                big, ETCH_STR_LIT(
                         "const t=h('box',{},...new "
                         "Array(60000).fill(h('text',{text:'x'})));function render(){return t}")),
            "native conversion deadline");
        ok &= check(double(SDL_GetPerformanceCounter() - started) * 1000 /
                            double(SDL_GetPerformanceFrequency()) <
                        native_conversion_limit_ms,
                    "large tree bounded");
        inlay_surface_destroy(big);
    }
    const int failed_timer_calls = calls;
    ok &= check(
        !inlay_surface_set_script(
            surface, ETCH_STR_LIT("setTimeout(()=>action('ping',null),0);throw Error('failed')")),
        "failed timer script rejected");
    auto failed_frame = etch_frame_desc_default();
    failed_frame.viewport_w = 640;
    failed_frame.viewport_h = 480;
    etch_begin_frame(context, &failed_frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(context);
    ok &= check(calls == failed_timer_calls, "failed script timers discarded");
    const double frequency = double(SDL_GetPerformanceFrequency());
    auto *watchdog = inlay_surface_create(context, nullptr);
    if (!watchdog)
        return 1;
    auto start = SDL_GetPerformanceCounter();
    ok &= check(!inlay_surface_set_script(watchdog, ETCH_STR_LIT("while(true){}")),
                "loop interrupted");
    const double loop_ms = double(SDL_GetPerformanceCounter() - start) * 1000 / frequency;
    ok &= check(loop_ms >= 50.0 && loop_ms < (native_conversion_limit_ms + 300.0) &&
                    inlay_surface_stats(watchdog).has_error,
                "loop deadline");
    if (argc > 3) {
        auto diagnostic = etch_frame_desc_default();
        diagnostic.viewport_w = 640;
        diagnostic.viewport_h = 480;
        etch_begin_frame(context, &diagnostic);
        inlay_surface_view(watchdog, &view);
        etch_end_frame(context);
        ok &= check(etch_render_headless_png(context, 640, 480, argv[3], etch_color_black(255)),
                    "diagnostic screenshot");
    }
    std::printf("Infinite loop interrupted in %.3fms\n", loop_ms);
    ok &= check(inlay_surface_set_script(watchdog, script), "recover after timeout");
    inlay_surface_destroy(watchdog);
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT("new ArrayBuffer(64*1024*1024);")),
                "OOM contained");
    ok &= check(inlay_surface_set_script(surface, script), "recover after OOM");
    ok &= check(!inlay_surface_set_script(surface, ETCH_STR_LIT("function f(){return f()}f()")),
                "stack bounded");
    ok &= check(inlay_surface_set_script(
                    surface,
                    ETCH_STR_LIT(
                        "if(typeof std!=='undefined'||typeof os!=='undefined'||typeof "
                        "fetch!=='undefined'||typeof Atomics!=='undefined')throw "
                        "Error('ambient');function render(){return h('text',{text:'sandbox'});} ")),
                "no ambient authority");
    ok &= check(inlay_surface_set_state_json(surface, ETCH_STR_LIT("{}")), "reset timer state");
    ok &= check(inlay_surface_set_script(
                    surface, ETCH_STR_LIT("setTimeout(()=>{state.count=42},0);function "
                                          "render(){return h('text',{text:String(state.count)})}")),
                "timer script");
    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640;
    frame.viewport_h = 480;
    etch_begin_frame(context, &frame);
    inlay_surface_view(surface, &view);
    etch_end_frame(context);
    state = inlay_surface_state_json(surface);
    ok &=
        check(state.length == 12 && !std::memcmp(state.chars, "{\"count\":42}", 12), "timer state");
    if (argc > 1) {
        ok &= write_file(argv[1], "function render(s){return h('text',{text:'First '+s.count})}");
        char unicode_path[2048] = {};
        std::snprintf(unicode_path, sizeof(unicode_path), "%s-测试.js", argv[1]);
        // SDL uses UTF-8 paths on every platform, matching the public HMR API.
        ok &=
            check(SDL_SaveFile(unicode_path, "function render(){return h('text',{text:'unicode'})}",
                               std::strlen("function render(){return h('text',{text:'unicode'})}")),
                  "write UTF8 HMR path");
        auto *unicode_surface = inlay_surface_create(context, nullptr);
        ok &= check(unicode_surface && inlay_surface_enable_hmr(unicode_surface, unicode_path),
                    "UTF8 HMR path");
        inlay_surface_destroy(unicode_surface);
        auto *fresh_hmr = inlay_surface_create(context, nullptr);
        ok &= check(fresh_hmr && inlay_surface_enable_hmr(fresh_hmr, argv[1]),
                    "first-use HMR bootstrap");
        inlay_surface_destroy(fresh_hmr);
        ok &= check(inlay_surface_enable_hmr(surface, argv[1]), "initial HMR");
        char moved[2048] = {};
        std::snprintf(moved, sizeof(moved), "%s.moved", argv[1]);
        ok &= check(std::rename(argv[1], moved) == 0, "hide HMR file");
        ok &= check(!inlay_surface_poll_hmr(surface), "missing HMR error");
        ok &= check(std::rename(moved, argv[1]) == 0, "restore HMR file");
        ok &= check(inlay_surface_poll_hmr(surface) && !inlay_surface_stats(surface).has_error,
                    "unchanged restored HMR recovers");
        const auto ticks = inlay_surface_stats(surface).js_ticks;
        ok &= inlay_surface_poll_hmr(surface);
        ok &= check(inlay_surface_stats(surface).js_ticks == ticks, "unchanged HMR idle");
        ok &= write_file(
            argv[1], "function render(s){return h('text',{text:'Reloaded preserved '+s.count})}");
        ok &= check(inlay_surface_poll_hmr(surface), "changed HMR");
        state = inlay_surface_state_json(surface);
        ok &= check(state.length == 12 && !std::memcmp(state.chars, "{\"count\":42}", 12),
                    "HMR state preserved");
        // Measure a median so a scheduler preemption does not masquerade as VM work.
        double samples[9] = {}, totals[9] = {};
        for (int i = 0; i < 9; ++i) {
            ok &= write_file(
                argv[1],
                i % 2 ? "function render(s){return h('text',{text:'Warm '+s.count})}"
                      : "function render(s){return h('text',{text:'Warm reload '+s.count})}");
            ok &= inlay_surface_poll_hmr(surface);
            samples[i] = inlay_surface_stats(surface).last_reload_ms;
            totals[i] = inlay_surface_stats(surface).last_reload_total_ms;
        }
        for (int i = 1; i < 9; ++i)
            for (int j = i; j > 0 && samples[j] < samples[j - 1]; --j) {
                const double tmp = samples[j];
                samples[j] = samples[j - 1];
                samples[j - 1] = tmp;
            }
        for (int i = 1; i < 9; ++i)
            for (int j = i; j > 0 && totals[j] < totals[j - 1]; --j) {
                const double tmp = totals[j];
                totals[j] = totals[j - 1];
                totals[j - 1] = tmp;
            }
        std::printf("HMR engine median %.3fms, filesystem-inclusive median %.3fms\n", samples[4],
                    totals[4]);
        ok &= check(samples[4] < 2, "HMR median below 2ms");
    }
    // Node labels are copied to frame storage before host updates mutate cached UI.
    etch_begin_frame(context, &frame);
    inlay_surface_view(surface, &view);
    ok &= inlay_surface_set_state_json(surface, ETCH_STR_LIT("{\"count\":100}"));
    etch_end_frame(context);
    if (argc > 1) {
        auto *missing = inlay_surface_create(context, nullptr);
        char missing_path[2048] = {};
        std::snprintf(missing_path, sizeof(missing_path), "%s.absent", argv[1]);
        ok &= check(missing && !inlay_surface_enable_hmr(missing, missing_path),
                    "missing HMR file error");
        for (int i = 0; i < 32; ++i) {
            etch_begin_frame(context, &frame);
            inlay_surface_view(missing, &view);
            etch_end_frame(context);
        }
        ok &= check(!etch_needs_redraw(context), "persistent HMR error settles idle");
        inlay_surface_destroy(missing);
    }
    ok &= test_scoped_hooks_cls_cache_and_dark(context, functional_desc);
    ok &= test_signal_bindings(context, functional_desc, argc > 1 ? argv[1] : nullptr);
    ok &= test_signal_lifetime_and_capacity(context, functional_desc);
    ok &= test_compile_time_fine_grained_signals(context, functional_desc);
    ok &= test_i2_audit_features(context, functional_desc);
    ok &= test_wave2_track_i2(context, functional_desc, argc > 1 ? argv[1] : nullptr);
    ok &= custom_widget_surface_props(context, functional_desc);
    ok &= test_model_row_contracts(context, functional_desc);
    ok &= test_per_surface_model_selection_isolation(context, functional_desc);
    ok &= test_upgraded_code_editor_capabilities(context, functional_desc);
    ok &= test_f12_surface_inspector(context, functional_desc);
    ok &= test_consumer_ui_primitives(context, functional_desc);
    ok &= test_consumer_ui_wave2(context, functional_desc);
    ok &= test_elastic_pools_and_parity(context);
    ok &= test_passive_children_icons_and_bubbling(context, functional_desc);
    ok &= test_i18n_rtl_json_fonts_a11y(context);
    ok &= test_tier2b_production_hardening(context, functional_desc, argc > 1 ? argv[1] : nullptr);
    ok &= test_wave4_p0_logic_hardening(context, functional_desc);
    ok &= test_wave4_p1_behavioral_parity(context, functional_desc);
    ok &= test_wave4_p2_caps_and_fastpath(context, functional_desc);
    ok &= test_wave4b_logic_audit_fixes(context, functional_desc);
    ok &= test_form_choice_and_disabled_contracts(context, functional_desc);
    ok &= test_round3_audit_fixes(context, functional_desc);
    inlay_surface_destroy(surface);
    etch_destroy_context(context);
    std::puts(ok ? "Sandbox reactive/HMR PASS" : "Sandbox reactive/HMR FAIL");
    return ok ? 0 : 1;
}
