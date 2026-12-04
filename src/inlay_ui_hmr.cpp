#include "inlay_ui_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <cstdio>
#include <cstring>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }

} // namespace

// ============================================================================
// In-Memory ES Module Loader & Transactional HMR Reload
// ============================================================================

static const RegisteredModule* find_registered_module(const SurfaceStorage* stg, const char* name, size_t len) noexcept {
    if (!stg || !name || len == 0u || len >= sizeof(RegisteredModule::name)) return nullptr;
    for (uint32_t i = 0u; i < stg->module_count; ++i) {
        if (inlay_ui_str_eq(name, len, stg->modules[i].name)) return &stg->modules[i];
    }
    return nullptr;
}

char* inlay_ui_module_normalize_cb(JSContext* ctx, const char* base_name, const char* name, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    const auto* stg = s ? ext(s) : nullptr;
    if (!stg || !name || !name[0]) {
        JS_ThrowReferenceError(ctx, "Invalid module specifier");
        return nullptr;
    }
    const size_t name_len = std::strlen(name);
    if (name_len >= sizeof(RegisteredModule::name)) {
        JS_ThrowReferenceError(ctx, "Module specifier too long");
        return nullptr;
    }

    char resolved[128] = {};
    size_t res_len = 0u;
    const bool is_rel = (name[0] == '.' && (name[1] == '/' || (name[1] == '.' && name[2] == '/')));
    if (is_rel) {
        const char* segs[32];
        size_t seg_lens[32];
        uint32_t depth = 0u;
        if (base_name && base_name[0] && base_name[0] != '<') {
            const char* last_slash = std::strrchr(base_name, '/');
            if (last_slash) {
                const char* p = base_name;
                while (p < last_slash) {
                    const char* sl = p;
                    while (sl < last_slash && *sl != '/') ++sl;
                    const size_t slen = size_t(sl - p);
                    if (slen > 0u && !(slen == 1u && p[0] == '.')) {
                        if (depth < 32u) {
                            segs[depth] = p;
                            seg_lens[depth] = slen;
                            ++depth;
                        }
                    }
                    p = (sl < last_slash) ? (sl + 1) : last_slash;
                }
            }
        }
        const char* p = name;
        while (*p) {
            const char* sl = p;
            while (*sl && *sl != '/') ++sl;
            const size_t slen = size_t(sl - p);
            if (slen == 2u && p[0] == '.' && p[1] == '.') {
                if (depth == 0u) {
                    JS_ThrowReferenceError(ctx, "Module specifier escapes sandbox root: %s", name);
                    return nullptr;
                }
                --depth;
            } else if (slen > 0u && !(slen == 1u && p[0] == '.')) {
                if (depth >= 32u) {
                    JS_ThrowReferenceError(ctx, "Module path depth exceeded: %s", name);
                    return nullptr;
                }
                segs[depth] = p;
                seg_lens[depth] = slen;
                ++depth;
            }
            p = *sl ? (sl + 1) : sl;
        }
        for (uint32_t i = 0u; i < depth; ++i) {
            if (i > 0u) {
                if (res_len + 1u >= sizeof(resolved)) {
                    JS_ThrowReferenceError(ctx, "Resolved module specifier too long");
                    return nullptr;
                }
                resolved[res_len++] = '/';
            }
            if (res_len + seg_lens[i] >= sizeof(resolved)) {
                JS_ThrowReferenceError(ctx, "Resolved module specifier too long");
                return nullptr;
            }
            std::memcpy(resolved + res_len, segs[i], seg_lens[i]);
            res_len += seg_lens[i];
        }
        resolved[res_len] = '\0';
    } else {
        std::memcpy(resolved, name, name_len + 1u);
        res_len = name_len;
    }

    if (find_registered_module(stg, resolved, res_len)) {
        return js_strdup(ctx, resolved);
    }
    static constexpr const char* kExts[] = {".tsx", ".ts", ".jsx", ".js"};
    for (const char* ex : kExts) {
        const size_t elen = std::strlen(ex);
        if (res_len + elen < sizeof(resolved)) {
            char cand[128] = {};
            std::memcpy(cand, resolved, res_len);
            std::memcpy(cand + res_len, ex, elen + 1u);
            if (find_registered_module(stg, cand, res_len + elen)) {
                return js_strdup(ctx, cand);
            }
        }
    }
    return js_strdup(ctx, resolved);
}

JSModuleDef* inlay_ui_module_loader_cb(JSContext* ctx, const char* module_name, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    const auto* stg = s ? ext(s) : nullptr;
    if (!stg || !module_name) {
        JS_ThrowReferenceError(ctx, "Module not found");
        return nullptr;
    }
    const RegisteredModule* mod = find_registered_module(stg, module_name, std::strlen(module_name));
    if (!mod || !mod->source) {
        JS_ThrowReferenceError(ctx, "Module not registered: %s", module_name);
        return nullptr;
    }
    const char* src = mod->source;
    size_t src_len = mod->length;
    char* jsx_tmp = nullptr;
    size_t jsx_cap = 0u;
    if (!s->desc.disable_jsx && src_len > 0u) {
        char jsx_err[512] = {};
        size_t jsx_len = 0u;
        if (!inlay_jsx_transpile(src, src_len, module_name, &jsx_tmp, &jsx_cap, &jsx_len,
                                 jsx_err, sizeof(jsx_err))) {
            SDL_free(jsx_tmp);
            JS_ThrowSyntaxError(ctx, "%s", jsx_err[0] ? jsx_err : "JSXSyntaxError in module");
            return nullptr;
        }
        if (jsx_len > 0u && jsx_tmp) {
            src = jsx_tmp;
            src_len = jsx_len;
        }
    }
    const JSValue func_val = JS_Eval(ctx, src, src_len, module_name,
                                     JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    SDL_free(jsx_tmp);
    if (JS_IsException(func_val)) return nullptr;
    auto* def = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(func_val));
    JS_FreeValue(ctx, func_val);
    return def;
}

static bool is_esm_ident_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '$';
}

static bool script_uses_esm(const char* s, size_t len) noexcept {
    if (!s || len < 6u) return false;
    int brace = 0, paren = 0, bracket = 0;
    bool stmt_start = true;
    size_t i = 0u;
    while (i < len) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '\n') {
            if (brace == 0 && paren == 0 && bracket == 0) stmt_start = true;
            ++i;
            continue;
        }
        if (c == '/' && i + 1u < len && s[i + 1u] == '/') {
            i += 2u;
            while (i < len && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1u < len && s[i + 1u] == '*') {
            i += 2u;
            while (i + 1u < len && !(s[i] == '*' && s[i + 1u] == '/')) ++i;
            i = (i + 1u < len) ? (i + 2u) : len;
            continue;
        }
        if (c == '\'' || c == '"' || c == '`') {
            const char q = c;
            ++i;
            while (i < len) {
                if (s[i] == '\\' && i + 1u < len) { i += 2u; continue; }
                if (s[i] == q) { ++i; break; }
                ++i;
            }
            stmt_start = false;
            continue;
        }
        if (brace == 0 && paren == 0 && bracket == 0 && stmt_start) {
            if (i + 6u <= len && std::memcmp(s + i, "import", 6u) == 0 &&
                (i + 6u == len || !is_esm_ident_char(s[i + 6u]))) {
                size_t k = i + 6u;
                while (k < len && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r' || s[k] == '\n')) ++k;
                if (k < len && s[k] != '(' && s[k] != '.' && s[k] != ':' && s[k] != '=') return true;
            }
            if (i + 6u <= len && std::memcmp(s + i, "export", 6u) == 0 &&
                (i + 6u == len || !is_esm_ident_char(s[i + 6u]))) {
                size_t k = i + 6u;
                while (k < len && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r' || s[k] == '\n')) ++k;
                if (k < len && s[k] != ':' && s[k] != '=' && s[k] != '.') return true;
            }
        }
        if (is_esm_ident_char(c)) {
            while (i < len && is_esm_ident_char(s[i])) ++i;
            stmt_start = false;
            continue;
        }
        if (c == '{') { ++brace; stmt_start = false; }
        else if (c == '}') { if (brace > 0) --brace; stmt_start = (brace == 0 && paren == 0 && bracket == 0); }
        else if (c == '(') { ++paren; stmt_start = false; }
        else if (c == ')') { if (paren > 0) --paren; stmt_start = false; }
        else if (c == '[') { ++bracket; stmt_start = false; }
        else if (c == ']') { if (bracket > 0) --bracket; stmt_start = false; }
        else if (c == ';') { stmt_start = (brace == 0 && paren == 0 && bracket == 0); }
        else { stmt_start = false; }
        ++i;
    }
    return false;
}

static bool eval_entry_module(InlaySurface* s, const char* src, size_t len, const char* filename) {
    const JSValue mod_fn = JS_Eval(s->js, src, len, filename,
                                   JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(mod_fn)) return false;
    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(mod_fn));
    const JSValue eval_res = JS_EvalFunction(s->js, mod_fn);
    if (JS_IsException(eval_res)) return false;

    JSContext* pctx = nullptr;
    int job_rc = 0;
    while (!s->timed_out && (job_rc = JS_ExecutePendingJob(s->runtime, &pctx)) > 0) {}
    if (job_rc < 0 || s->timed_out) {
        JS_FreeValue(s->js, eval_res);
        return false;
    }

    const JSPromiseStateEnum pstate = JS_PromiseState(s->js, eval_res);
    if (pstate == JS_PROMISE_REJECTED) {
        const JSValue err = JS_PromiseResult(s->js, eval_res);
        JS_FreeValue(s->js, eval_res);
        JS_Throw(s->js, err);
        return false;
    }
    if (pstate == JS_PROMISE_PENDING) {
        JS_FreeValue(s->js, eval_res);
        JS_ThrowTypeError(s->js, "Top-level await is not supported in surface entry modules");
        return false;
    }
    JS_FreeValue(s->js, eval_res);

    const JSValue ns = JS_GetModuleNamespace(s->js, mod);
    if (JS_IsException(ns)) return false;
    const JSValue target = JS_GetGlobalObject(s->js);
    JSValue render_fn = JS_GetPropertyStr(s->js, ns, "render");
    if (!JS_IsFunction(s->js, render_fn)) {
        JS_FreeValue(s->js, render_fn);
        render_fn = JS_GetPropertyStr(s->js, ns, "default");
    }
    if (JS_IsFunction(s->js, render_fn)) {
        JS_SetPropertyStr(s->js, target, "render", render_fn);
    } else {
        JS_FreeValue(s->js, render_fn);
    }
    const JSValue ev_fn = JS_GetPropertyStr(s->js, ns, "onEvent");
    if (JS_IsFunction(s->js, ev_fn)) {
        JS_SetPropertyStr(s->js, target, "onEvent", ev_fn);
    } else {
        JS_FreeValue(s->js, ev_fn);
    }
    const JSValue cmd_fn = JS_GetPropertyStr(s->js, ns, "onCommand");
    if (JS_IsFunction(s->js, cmd_fn)) {
        JS_SetPropertyStr(s->js, target, "onCommand", cmd_fn);
    } else {
        JS_FreeValue(s->js, cmd_fn);
    }
    JS_FreeValue(s->js, target);
    JS_FreeValue(s->js, ns);
    return !JS_HasException(s->js);
}



bool inlay_ui_init_vm_context(InlaySurface* s, const char** out_err) {
    inlay_ui_clear_context(s);
    if (s->runtime) {
        JS_FreeRuntime(s->runtime);
        s->runtime = nullptr;
    }
    s->runtime = JS_NewRuntime();
    if (!s->runtime) {
        if (out_err) *out_err = "Unable to allocate script runtime";
        return false;
    }
    JS_SetMemoryLimit(s->runtime, s->desc.memory_limit_bytes);
    JS_SetMaxStackSize(s->runtime, s->desc.max_stack_bytes);
    JS_SetInterruptHandler(s->runtime, inlay_ui_interrupt, s);
    JS_SetHostPromiseRejectionTracker(s->runtime, inlay_ui_rejection_tracker, s);
    JS_SetModuleLoaderFunc(s->runtime, inlay_ui_module_normalize_cb, inlay_ui_module_loader_cb, s);
    s->js = JS_NewContext(s->runtime);
    if (!s->js) {
        if (out_err) *out_err = "Unable to allocate script context";
        return false;
    }
    JS_SetContextOpaque(s->js, s);
    auto* stg = ext(s);
    stg->atom_memo_key = JS_NewAtom(s->js, "__memoKey");
    stg->atom_memo_rev = JS_NewAtom(s->js, "__memoRev");
    stg->atom_eb_key = JS_NewAtom(s->js, "__ebKey");

    const JSValue global = JS_GetGlobalObject(s->js);
    inlay_ui_install_host_globals(s, global);
    JS_FreeValue(s->js, global);

    static constexpr char bootstrap[] =
        "globalThis.__frag=Symbol('frag');"
        "globalThis.__inlay_hm=Object.create(null);globalThis.__inlay_eb_map=Object.create(null);"
        "globalThis.__inlay_anon=new WeakMap();globalThis.__inlay_anon_id=0;"
        "globalThis.__inlay_stk=[];globalThis.__inlay_has_hm=false;"
        "globalThis.__inlay_seen=Object.create(null);globalThis.__inlay_fx=[];globalThis.__inlay_dirty=false;"
        "globalThis.__inlay_begin=()=>{globalThis.__inlay_dirty=false;globalThis.__inlay_seen=Object.create(null);"
        "globalThis.__inlay_fx.length=0;globalThis.__inlay_stk=[{k:'__root',i:0,c:0,eb:'',ctx:null}];"
        "globalThis.__inlay_seen.__root=globalThis.__inlay_visit=1;};"
        "globalThis.__inlay_commit=()=>{if(globalThis.__inlay_has_hm){const hm=globalThis.__inlay_hm,seen=globalThis.__inlay_seen;"
        "let any=false;for(const k in hm){if(!seen[k]){const a=hm[k];for(let j=0;j<a.length;++j){"
        "const sl=a[j];if(sl&&sl.__fx&&typeof sl.cl==='function'){try{sl.cl();}catch(_){}}}delete hm[k];delete globalThis.__inlay_eb_map[k];}else any=true;}"
        "globalThis.__inlay_has_hm=any;}const fx=globalThis.__inlay_fx;if(!fx.length)return;"
        "globalThis.__inlay_fx=[];for(let j=0;j<fx.length;++j){const r=fx[j];if(typeof r.cl==='function')r.cl();"
        "const cl=r.fn();r.cl=typeof cl==='function'?cl:undefined;}};"
        "globalThis.h=(tag,props,...children)=>{"
        "if(tag===globalThis.__frag)return children;"
        "if(tag===Math)tag='math';"
        "if(typeof tag==='function'){"
        "if(tag.__ui)return tag(props||{},...children);"
        "const stk=globalThis.__inlay_stk,pf=stk.length?stk[stk.length-1]:{k:'__root',i:0,c:0,eb:'',ctx:null};"
        "let nm=tag.name;if(!nm){nm=globalThis.__inlay_anon.get(tag);if(!nm){nm='Anon'+(++globalThis.__inlay_anon_id);globalThis.__inlay_anon.set(tag,nm);}}"
        "const hk=props&&props.key!==undefined&&props.key!==null;"
        "const sk=pf.k+'/'+(hk?(nm+'#'+String(props.key)):(nm+'@'+(pf.c++)));"
        "globalThis.__inlay_seen[sk]=++globalThis.__inlay_visit;stk.push({k:sk,i:0,c:0,memo:pf.memo,eb:pf.eb||'',ctx:pf.ctx||null});"
        "const mp=children.length||!(props&&'children'in props)?Object.assign({},props,{children}):Object.assign({},props);"
        "try{return tag(mp);}finally{stk.pop();}}"
        "const stk=globalThis.__inlay_stk,pf=stk.length?stk[stk.length-1]:null;"
        "const v={tag:tag==='switch'?'toggle':tag,props:props||{},children};"
        "if(pf&&pf.eb)Object.defineProperty(v,'__ebKey',{value:pf.eb,configurable:true});"
        "return v;};"
        "globalThis.__jsx=globalThis.h;"
        "(()=>{"
        "const isP=p=>!!(p&&typeof p==='object'&&!Array.isArray(p)&&typeof p.tag!=='string'),"
        "mk=f=>{f.__ui=true;return f;},"
        "m=t=>mk((p,...c)=>isP(p)?h(t,p,...c):((p===undefined||p===null)&&!c.length?h(t,{}):h(t,{},p,...c))),"
        "x=(t,k='text')=>mk((p,...c)=>typeof p==='string'?h(t,{[k]:p},...c):m(t)(p,...c));"
        "globalThis.ui={"
        "box:m('box'),row:m('row'),col:m('col'),card:m('card'),form:m('form'),spacer:m('spacer'),"
        "text:x('text'),button:x('button'),input:m('input'),toggle:m('toggle'),switch:m('toggle'),"
        "checkbox:m('checkbox'),tabs:m('tabs'),combobox:m('combobox'),scroll:m('scroll'),"
        "progress:m('progress'),slider:m('slider'),badge:x('badge'),divider:m('divider'),"
        "image:m('image'),modal:m('modal'),popover:m('popover'),tooltip:m('tooltip'),"
        "split:m('split'),math:x('math'),diagram:x('diagram'),slot:x('slot','name'),portal:x('portal','name'),"
        "doc:x('doc','markdown'),codeEditor:x('codeEditor','buffer'),terminal:x('terminal','ansi'),virtualList:m('virtualList'),"
        "table:m('table'),tree:m('tree'),treeItem:x('treeItem','label'),"
        "menu:m('menu'),contextMenu:m('contextMenu'),avatar:x('avatar','name'),"
        "toast:x('toast','description'),accordion:x('accordion','title'),skeleton:m('skeleton'),"
        "dockSpace:m('dockSpace'),dockPane:m('dockPane'),sheet:m('sheet'),hoverCard:m('hoverCard'),"
        "radioGroup:m('radioGroup'),toggleGroup:m('toggleGroup'),colorPicker:m('colorPicker'),"
        "viewZone:m('viewZone'),diffView:m('diffView'),"
        "icon:x('icon','name'),svg:x('svg','path'),kbd:x('kbd'),presence:m('presence'),"
        "tab:m('tab'),select:m('select'),selectTrigger:m('selectTrigger'),option:m('option'),"
        "dropdownMenu:m('menu'),menuItem:m('menuItem'),menuSeparator:m('menuSeparator'),"
        "tableHeader:m('tableHeader'),tableRow:m('tableRow'),tableCell:m('tableCell'),"
        "inputGroup:m('inputGroup'),dialog:m('modal'),span:x('span'),link:x('link'),"
        "swipeable:m('swipeable'),selectionGroup:m('selectionGroup'),"
        "canvasLine:m('canvas-line'),canvasPolyline:m('canvas-polyline'),canvasArea:m('canvas-area'),"
        "canvasBezier:m('canvas-bezier'),canvasPath:m('canvas-path'),canvasPolygon:m('canvas-polygon'),"
        "canvasRing:m('canvas-ring'),canvasRect:m('canvas-rect'),canvasCircle:m('canvas-circle'),"
        "canvasText:m('canvas-text'),canvasIcon:m('canvas-icon'),"
        "h:globalThis.h,fragment:(...c)=>c};"
        "const cv=m('canvas');"
        "cv.Line='canvas-line';cv.Polyline='canvas-polyline';cv.Area='canvas-area';"
        "cv.Bezier='canvas-bezier';cv.Path='canvas-path';cv.Polygon='canvas-polygon';"
        "cv.Ring='canvas-ring';cv.Rect='canvas-rect';cv.Circle='canvas-circle';"
        "cv.Text='canvas-text';cv.Icon='canvas-icon';"
        "cv.line=ui.canvasLine;cv.polyline=ui.canvasPolyline;cv.area=ui.canvasArea;"
        "cv.bezier=ui.canvasBezier;cv.path=ui.canvasPath;cv.polygon=ui.canvasPolygon;"
        "cv.ring=ui.canvasRing;cv.rect=ui.canvasRect;cv.circle=ui.canvasCircle;"
        "cv.text=ui.canvasText;cv.icon=ui.canvasIcon;"
        "globalThis.ui.canvas=cv;"
        "const G=globalThis;"
        "G.Canvas=cv;G.Swipeable='swipeable';G.SelectionGroup='selectionGroup';"
        "G.CanvasLine='canvas-line';G.CanvasPolyline='canvas-polyline';G.CanvasArea='canvas-area';"
        "G.CanvasBezier='canvas-bezier';G.CanvasPath='canvas-path';G.CanvasPolygon='canvas-polygon';"
        "G.CanvasRing='canvas-ring';G.CanvasRect='canvas-rect';G.CanvasCircle='canvas-circle';"
        "G.CanvasText='canvas-text';G.CanvasIcon='canvas-icon';"
        "G.Box='box';G.Row='row';G.Col='col';G.Card='card';G.Form='form';G.Text='text';"
        "G.Button='button';G.Input='input';G.Toggle='toggle';G.Switch='switch';"
        "G.Checkbox='checkbox';G.Tabs='tabs';G.Combobox='combobox';G.Scroll='scroll';"
        "G.Progress='progress';G.Slider='slider';G.Badge='badge';G.Divider='divider';"
        "G.Image='image';G.Modal='modal';G.Dialog='modal';G.Popover='popover';G.Tooltip='tooltip';"
        "G.Split='split';G.Spacer='spacer';G.Diagram='diagram';G.Slot='slot';G.Portal='portal';"
        "G.Doc='doc';G.CodeEditor='codeEditor';G.Terminal='terminal';G.VirtualList='virtualList';G.Table='table';"
        "G.Tree='tree';G.TreeItem='treeItem';G.Menu='menu';G.DropdownMenu='menu';G.ContextMenu='contextMenu';"
        "G.Avatar='avatar';G.Toast='toast';G.Accordion='accordion';G.Skeleton='skeleton';"
        "G.DockSpace='dockSpace';G.DockPane='dockPane';G.Sheet='sheet';G.HoverCard='hoverCard';"
        "G.RadioGroup='radioGroup';G.ToggleGroup='toggleGroup';G.ColorPicker='colorPicker';"
        "G.ViewZone='viewZone';G.DiffView='diffView';"
        "G.Icon='icon';G.Svg='svg';G.Kbd='kbd';G.Presence='presence';"
        "G.Tab='tab';G.Select='select';G.SelectTrigger='selectTrigger';G.Option='option';"
        "G.MenuItem='menuItem';G.MenuSeparator='menuSeparator';"
        "G.TableHeader='tableHeader';G.TableRow='tableRow';G.TableCell='tableCell';"
        "G.InputGroup='inputGroup';G.Span='span';G.Link='link';"
        "G.Fragment=G.__frag;"
        "const slot=()=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:{k:'__root',i:0,c:0,eb:'',ctx:null};"
        "if(f.i===0&&G.__inlay_collect)G.__inlay_collect.push(f.k);"
        "const hm=G.__inlay_hm;let a=hm[f.k];if(!a){a=hm[f.k]=[];G.__inlay_has_hm=true;}return[a,f.i++];};"
        "const same=(a,b)=>{if(!a||!b||a.length!==b.length)return false;"
        "for(let j=0;j<a.length;++j)if(!Object.is(a[j],b[j]))return false;return true;};"
        "G.useState=init=>{const[a,i]=slot();if(i>=a.length)a[i]=typeof init==='function'?init():init;"
        "const frame=G.__inlay_stk[G.__inlay_stk.length-1],owner=frame&&frame.memo;"
        "return[a[i],v=>{const n=typeof v==='function'?v(a[i]):v;"
        "if(!Object.is(a[i],n)){a[i]=n;for(let m=owner;m;m=m.parent)m.dirty=true;G.__inlay_dirty=true;}}];};"
        "G.useReducer=(reducer,initArg,init)=>{const[a,i]=slot();"
        "const frame=G.__inlay_stk[G.__inlay_stk.length-1],owner=frame&&frame.memo;"
        "if(i>=a.length){const st=typeof init==='function'?init(initArg):initArg;"
        "const cell={s:st,r:reducer,d:null};"
        "cell.d=act=>{const n=cell.r(cell.s,act);if(!Object.is(cell.s,n)){cell.s=n;for(let m=owner;m;m=m.parent)m.dirty=true;G.__inlay_dirty=true;}};"
        "a[i]=cell;}else{a[i].r=reducer;}return[a[i].s,a[i].d];};"
        "G.useRef=init=>{const[a,i]=slot();if(i>=a.length)a[i]={current:init};return a[i];};"
        "G.useMemo=(fn,deps)=>{const[a,i]=slot();"
        "if(i>=a.length||!deps||!same(a[i].d,deps))a[i]={v:fn(),d:deps?deps.slice():null};return a[i].v;};"
        "G.useCallback=(fn,deps)=>G.useMemo(()=>fn,deps);"
        "G.useEffect=(fn,deps)=>{const[a,i]=slot();"
        "if(i>=a.length){const r={__fx:1,d:deps?deps.slice():null,fn,cl:undefined};a[i]=r;G.__inlay_fx.push(r);}"
        "else if(!deps||!same(a[i].d,deps)){a[i].d=deps?deps.slice():null;a[i].fn=fn;G.__inlay_fx.push(a[i]);}};"
        "let nextCtxId=1;"
        "G.provideContext=(ctx,value)=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:null;"
        "if(!f||!ctx||!ctx.__ctxId)return;"
        "if(!f.ctxOwn){f.ctx=Object.create(f.ctx||null);f.ctxOwn=true;}"
        "f.ctx[ctx.__ctxId]=value;};"
        "G.useContext=ctx=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:null;"
        "if(!ctx||!ctx.__ctxId)return undefined;"
        "const v=(f&&f.ctx&&(ctx.__ctxId in f.ctx))?f.ctx[ctx.__ctxId]:ctx.defaultValue;"
        "for(let m=f&&f.memo;m;m=m.parent){if(!m.ctxs)m.ctxs=[];m.ctxs.push({c:ctx,v});}"
        "return v;};"
        "G.createContext=defaultValue=>{const id=nextCtxId++;"
        "const ctx={__ctxId:id,defaultValue,Provider:null};"
        "function Provider(p){G.provideContext(ctx,p.value);"
        "if(typeof p.render==='function')return p.render(p.value);"
        "const ch=p.children;"
        "if(typeof ch==='function')return ch(p.value);"
        "if(Array.isArray(ch)&&ch.length===1&&typeof ch[0]==='function')return ch[0](p.value);"
        "return ch;}"
        "ctx.Provider=Provider;return ctx;};})();"
        R"JS(
        (() => {
            const G = globalThis;
            const readCtxVal = (map, c) => (map && (c.__ctxId in map)) ? map[c.__ctxId] : c.defaultValue;
            function equalProps(a, b) {
                const keys = Object.keys(a);
                if (keys.length !== Object.keys(b).length) return false;
                for (const key of keys) {
                    if (!Object.hasOwn(b, key)) return false;
                    const x = a[key], y = b[key];
                    if (Object.is(x, y)) continue;
                    if (key !== 'children' || !Array.isArray(x) || !Array.isArray(y) ||
                        x.length !== y.length || !x.every((v, i) => Object.is(v, y[i]))) return false;
                }
                return true;
            }
            let nextMemoKey = 1;
            G.memo = (component, equal = equalProps) => {
                function Memo(props) {
                    const ref = G.useRef(null);
                    const cache = ref.current || (ref.current = {id: nextMemoKey++, rev: 0});
                    const stack = G.__inlay_stk, frame = stack[stack.length - 1];
                    const collect = G.__inlay_collect;
                    cache.parent = frame.memo;
                    const ctxMatch = !cache.ctxs || cache.ctxs.every(e => Object.is(readCtxVal(frame.ctx, e.c), e.v));
                    if (cache.component === component && !cache.dirty && ctxMatch && equal(cache.props, props)) {
                        for (const key of cache.scopes) {
                            G.__inlay_seen[key] = ++G.__inlay_visit;
                            if (collect) collect.push(key);
                        }
                        if (cache.ctxs) {
                            for (let m = cache.parent; m; m = m.parent) {
                                if (!m.ctxs) m.ctxs = [];
                                for (const e of cache.ctxs) m.ctxs.push(e);
                            }
                        }
                        return cache.tree;
                    }
                    cache.component = null;
                    cache.dirty = false;
                    cache.ctxs = null;
                    frame.memo = cache;
                    const scopes = [];
                    G.__inlay_collect = scopes;
                    try {
                        cache.tree = G.h(component, props);
                    } finally {
                        G.__inlay_collect = collect;
                        frame.memo = cache.parent;
                    }
                    // A nested boundary may have unmounted scopes while rendering.
                    cache.scopes = scopes.filter(k => Object.hasOwn(G.__inlay_seen, k));
                    if (collect) for (const key of cache.scopes) collect.push(key);
                    cache.props = props;
                    cache.component = component;
                    cache.rev = (cache.rev + 1) >>> 0;
                    if (cache.tree && typeof cache.tree === 'object' && !Array.isArray(cache.tree) &&
                        typeof cache.tree.tag === 'string' && Object.isExtensible(cache.tree)) {
                        Object.defineProperty(cache.tree, '__memoKey', {value: cache.id, configurable: true});
                        Object.defineProperty(cache.tree, '__memoRev', {value: cache.rev, configurable: true});
                    }
                    return cache.tree;
                }
                Object.defineProperty(Memo, 'name', {value: 'memo(' + component.name + ')'});
                return Memo;
            };
            function Content(p) {
                const stk = G.__inlay_stk;
                if (stk.length) stk[stk.length - 1].eb = p.ebKey;
                return p.render();
            }
            function Fallback(p) { return p.render(p.error, p.retry); }
            function ErrorBoundary(p) {
                const stk = G.__inlay_stk, frame = stk.length ? stk[stk.length - 1] : null;
                const ebKey = frame ? frame.k : '__root';
                const slot = G.useRef(null);
                const [, invalidate] = G.useState(0);
                if (!slot.current || !Object.is(slot.current.key, p.resetKey))
                    slot.current = {key: p.resetKey, failed: false};
                const state = slot.current;
                G.__inlay_eb_map[ebKey] = {slot, state, invalidate};
                if (!state.failed) {
                    const visit = G.__inlay_visit, effects = G.__inlay_fx.length;
                    try {
                        return G.h(Content, {render: p.render, ebKey});
                    } catch (error) {
                        G.__inlay_fx.length = effects;
                        for (const key in G.__inlay_seen)
                            if (G.__inlay_seen[key] > visit) delete G.__inlay_seen[key];
                        state.failed = true;
                        state.error = error;
                    }
                }
                const retry = () => {
                    if (state !== slot.current || !state.failed) return;
                    slot.current = null;
                    invalidate(n => n + 1);
                };
                return typeof p.fallback === 'function'
                    ? G.h(Fallback, {render: p.fallback, error: state.error, retry})
                    : G.ui.text(String(state.error));
            }
            G.__inlay_trip_eb = (key, err) => {
                const r = G.__inlay_eb_map[key];
                if (!r || r.state !== r.slot.current || r.state.failed) return false;
                r.state.failed = true;
                r.state.error = err;
                r.invalidate(n => n + 1);
                return true;
            };
            G.ErrorBoundary = ErrorBoundary;
            G.ui.errorBoundary = p => G.h(ErrorBoundary, p);
            G.ui.errorBoundary.__ui = true;
        })();
        )JS";
    static constexpr char bootstrap_globals[] = R"JS(
        (() => {
            const G = globalThis;
            // Standard JS/Web globals: queueMicrotask, structuredClone, TextEncoder/Decoder, URL/URLSearchParams
            if (typeof G.queueMicrotask !== 'function') {
                G.queueMicrotask = fn => { Promise.resolve().then(fn); };
            }
            if (typeof G.structuredClone !== 'function') {
                G.structuredClone = val => {
                    const seen = new WeakMap();
                    const clone = v => {
                        if (v === null || typeof v !== 'object') return v;
                        if (seen.has(v)) return seen.get(v);
                        if (v instanceof Date) return new Date(v.getTime());
                        if (v instanceof RegExp) return new RegExp(v.source, v.flags);
                        if (v instanceof ArrayBuffer) return v.slice(0);
                        if (ArrayBuffer.isView(v)) {
                            const Ctor = v.constructor;
                            return new Ctor(v.buffer.slice(v.byteOffset, v.byteOffset + v.byteLength));
                        }
                        if (v instanceof Map) {
                            const out = new Map();
                            seen.set(v, out);
                            for (const [k, x] of v) out.set(clone(k), clone(x));
                            return out;
                        }
                        if (v instanceof Set) {
                            const out = new Set();
                            seen.set(v, out);
                            for (const x of v) out.add(clone(x));
                            return out;
                        }
                        if (Array.isArray(v)) {
                            const out = new Array(v.length);
                            seen.set(v, out);
                            for (let i = 0; i < v.length; ++i) out[i] = clone(v[i]);
                            return out;
                        }
                        const out = {};
                        seen.set(v, out);
                        for (const k of Object.keys(v)) out[k] = clone(v[k]);
                        return out;
                    };
                    return clone(val);
                };
            }
            if (typeof G.TextEncoder !== 'function') {
                G.TextEncoder = class TextEncoder {
                    constructor() { this.encoding = 'utf-8'; }
                    encode(str = '') {
                        const s = String(str), out = [];
                        for (let i = 0; i < s.length; ++i) {
                            let cp = s.charCodeAt(i);
                            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.length) {
                                const lo = s.charCodeAt(i + 1);
                                if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); ++i; }
                            }
                            if (cp < 0x80) out.push(cp);
                            else if (cp < 0x800) out.push(0xC0 | (cp >> 6), 0x80 | (cp & 0x3F));
                            else if (cp < 0x10000) out.push(0xE0 | (cp >> 12), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F));
                            else out.push(0xF0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3F), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F));
                        }
                        return new Uint8Array(out);
                    }
                    encodeInto(str, dest) {
                        const bytes = this.encode(str);
                        const n = Math.min(bytes.length, dest.length);
                        dest.set(bytes.subarray(0, n));
                        return { read: str.length, written: n };
                    }
                };
            }
            if (typeof G.TextDecoder !== 'function') {
                G.TextDecoder = class TextDecoder {
                    constructor(enc = 'utf-8') { this.encoding = String(enc).toLowerCase(); }
                    decode(input) {
                        if (!input) return '';
                        const b = input instanceof Uint8Array ? input
                            : ArrayBuffer.isView(input) ? new Uint8Array(input.buffer, input.byteOffset, input.byteLength)
                            : new Uint8Array(input);
                        let res = '';
                        for (let i = 0; i < b.length; ) {
                            const c0 = b[i++];
                            if (c0 < 0x80) { res += String.fromCharCode(c0); continue; }
                            if ((c0 & 0xE0) === 0xC0 && i < b.length) {
                                const cp = ((c0 & 0x1F) << 6) | (b[i++] & 0x3F);
                                res += String.fromCharCode(cp);
                            } else if ((c0 & 0xF0) === 0xE0 && i + 1 < b.length) {
                                const cp = ((c0 & 0x0F) << 12) | ((b[i++] & 0x3F) << 6) | (b[i++] & 0x3F);
                                res += String.fromCharCode(cp);
                            } else if ((c0 & 0xF8) === 0xF0 && i + 2 < b.length) {
                                let cp = ((c0 & 0x07) << 18) | ((b[i++] & 0x3F) << 12) | ((b[i++] & 0x3F) << 6) | (b[i++] & 0x3F);
                                cp -= 0x10000;
                                res += String.fromCharCode(0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
                            } else {
                                res += '\uFFFD';
                            }
                        }
                        return res;
                    }
                };
            }
            if (typeof G.URLSearchParams !== 'function') {
                const decQ = s => { try { return decodeURIComponent(s.replace(/\+/g, ' ')); } catch (_) { return s; } };
                const encQ = s => encodeURIComponent(String(s)).replace(/%20/g, '+');
                G.URLSearchParams = class URLSearchParams {
                    constructor(init = '') {
                        this._p = [];
                        this._cb = null;
                        if (typeof init === 'string') {
                            const s = init.startsWith('?') ? init.slice(1) : init;
                            if (s) for (const part of s.split('&')) {
                                if (!part) continue;
                                const eq = part.indexOf('=');
                                this._p.push(eq >= 0 ? [decQ(part.slice(0, eq)), decQ(part.slice(eq + 1))] : [decQ(part), '']);
                            }
                        } else if (Array.isArray(init)) {
                            for (const kv of init) if (kv && kv.length >= 2) this._p.push([String(kv[0]), String(kv[1])]);
                        } else if (init && typeof init === 'object') {
                            if (init instanceof URLSearchParams) {
                                for (const [k, v] of init._p) this._p.push([k, v]);
                            } else {
                                for (const k of Object.keys(init)) this._p.push([k, String(init[k])]);
                            }
                        }
                    }
                    _sync() { if (this._cb) this._cb(); }
                    get size() { return this._p.length; }
                    append(k, v) { this._p.push([String(k), String(v)]); this._sync(); }
                    delete(k) { const ks = String(k); this._p = this._p.filter(e => e[0] !== ks); this._sync(); }
                    get(k) { const ks = String(k); const e = this._p.find(x => x[0] === ks); return e ? e[1] : null; }
                    getAll(k) { const ks = String(k); return this._p.filter(x => x[0] === ks).map(x => x[1]); }
                    has(k) { const ks = String(k); return this._p.some(x => x[0] === ks); }
                    set(k, v) {
                        const ks = String(k), vs = String(v);
                        let found = false;
                        this._p = this._p.filter(x => { if (x[0] !== ks) return true; if (!found) { x[1] = vs; found = true; return true; } return false; });
                        if (!found) this._p.push([ks, vs]);
                        this._sync();
                    }
                    sort() { this._p.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); this._sync(); }
                    entries() { return this._p.map(e => [e[0], e[1]])[Symbol.iterator](); }
                    keys() { return this._p.map(e => e[0])[Symbol.iterator](); }
                    values() { return this._p.map(e => e[1])[Symbol.iterator](); }
                    forEach(fn, thisArg) { for (const [k, v] of this._p) fn.call(thisArg, v, k, this); }
                    [Symbol.iterator]() { return this.entries(); }
                    toString() { return this._p.map(([k, v]) => encQ(k) + '=' + encQ(v)).join('&'); }
                };
            }
            if (typeof G.URL !== 'function') {
                G.URL = class URL {
                    constructor(url, base) {
                        let raw = String(url);
                        if (base !== undefined) {
                            const b = base instanceof URL ? base : new URL(base);
                            if (!/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(raw)) {
                                if (raw.startsWith('//')) raw = b.protocol + raw;
                                else if (raw.startsWith('/')) raw = b.origin + raw;
                                else if (raw.startsWith('?')) raw = b.origin + b.pathname + raw;
                                else if (raw.startsWith('#')) raw = b.origin + b.pathname + b.search + raw;
                                else {
                                    const dir = b.pathname.slice(0, b.pathname.lastIndexOf('/') + 1);
                                    raw = b.origin + dir + raw;
                                }
                            }
                        }
                        const m = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(?:\/\/(?:([^:@/?#]*)(?::([^@/?#]*))?@)?(\[[^\]]+\]|[^:/?#]*)(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(raw);
                        if (!m) throw new TypeError('Invalid URL: ' + raw);
                        this.protocol = m[1].toLowerCase();
                        this.username = m[2] || '';
                        this.password = m[3] || '';
                        this.hostname = (m[4] || '').toLowerCase();
                        this.port = m[5] || '';
                        this.pathname = m[6] || (this.hostname ? '/' : '');
                        this._search = m[7] || '';
                        this.hash = m[8] || '';
                        this.searchParams = new G.URLSearchParams(this._search);
                        this.searchParams._cb = () => { const s = this.searchParams.toString(); this._search = s ? ('?' + s) : ''; };
                    }
                    get host() { return this.port ? (this.hostname + ':' + this.port) : this.hostname; }
                    set host(v) { const s = String(v), c = s.lastIndexOf(':'); if (c >= 0) { this.hostname = s.slice(0, c); this.port = s.slice(c + 1); } else { this.hostname = s; this.port = ''; } }
                    get origin() { return this.hostname ? (this.protocol + '//' + this.host) : 'null'; }
                    get search() { return this._search; }
                    set search(v) { const s = String(v); this._search = s ? (s.startsWith('?') ? s : '?' + s) : ''; this.searchParams = new G.URLSearchParams(this._search); this.searchParams._cb = () => { const qs = this.searchParams.toString(); this._search = qs ? ('?' + qs) : ''; }; }
                    get href() {
                        const auth = this.username ? (this.username + (this.password ? ':' + this.password : '') + '@') : '';
                        const authHost = this.hostname ? ('//' + auth + this.host) : '';
                        return this.protocol + authHost + this.pathname + this._search + this.hash;
                    }
                    toString() { return this.href; }
                    toJSON() { return this.href; }
                };
            }
        })();
        )JS";

    bool ran_bc = false;
    if (stg->bootstrap_bc && stg->bootstrap_bc_len > 0u) {
        const JSValue fn = JS_ReadObject(s->js, stg->bootstrap_bc, stg->bootstrap_bc_len, JS_READ_OBJ_BYTECODE);
        if (!JS_IsException(fn)) {
            const JSValue br = JS_EvalFunction(s->js, fn);
            ran_bc = !JS_IsException(br);
            JS_FreeValue(s->js, br);
        }
        if (!ran_bc && JS_HasException(s->js)) {
            JS_FreeValue(s->js, JS_GetException(s->js));
        }
    }
    if (!ran_bc) {
        const size_t len1 = sizeof(bootstrap) - 1u;
        const size_t len2 = sizeof(bootstrap_globals) - 1u;
        const size_t total = len1 + 1u + len2;
        auto* joined = static_cast<char*>(SDL_malloc(total + 1u));
        if (!joined) {
            if (out_err) *out_err = "Unable to allocate script bootstrap";
            return false;
        }
        std::memcpy(joined, bootstrap, len1);
        joined[len1] = '\n';
        std::memcpy(joined + len1 + 1u, bootstrap_globals, len2);
        joined[total] = '\0';
        const JSValue fn = JS_Eval(s->js, joined, total, "<inlay>",
                                   JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        SDL_free(joined);
        if (!JS_IsException(fn)) {
            if (!stg->bootstrap_bc) {
                size_t bc_len = 0u;
                uint8_t* raw = JS_WriteObject(s->js, &bc_len, fn,
                                              JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
                if (raw) {
                    if (bc_len > 0u) {
                        auto* copy = static_cast<uint8_t*>(SDL_malloc(bc_len));
                        if (copy) {
                            std::memcpy(copy, raw, bc_len);
                            stg->bootstrap_bc = copy;
                            stg->bootstrap_bc_len = bc_len;
                        }
                    }
                    js_free(s->js, raw);
                } else if (JS_HasException(s->js)) {
                    JS_FreeValue(s->js, JS_GetException(s->js));
                }
            }
            const JSValue br = JS_EvalFunction(s->js, fn);
            JS_FreeValue(s->js, br);
        }
    }
    if (JS_HasException(s->js)) {
        if (out_err) *out_err = "Unable to initialize script bootstrap";
        return false;
    }
    return true;
}

bool load_hmr_staged(InlaySurface* s, EtchStr effective, const char* filename) {
    static constexpr char prefix[] = "(function(){";
    static constexpr char suffix[] =
        "\n;return {render:typeof render==='function'?render:undefined,onEvent:typeof "
        "onEvent==='function'?onEvent:undefined,onCommand:typeof onCommand==='function'?onCommand:undefined};})()";

    auto* staged = static_cast<SurfaceStorage*>(SDL_calloc(1u, sizeof(SurfaceStorage)));
    if (!staged) {
        inlay_ui_record_reload_error(s, "HMR staging allocation failed");
        return false;
    }
    InlaySurface* st = &staged->pub;
    auto* live_ext = ext(s);

    st->etch = s->etch;
    st->desc = s->desc;
    st->frequency = s->frequency;
    st->frame_counter = s->frame_counter;
    st->last_view_width_px = s->last_view_width_px;
    st->current_container_width_px = s->last_view_width_px;
    st->next_timer = s->next_timer;
    st->image_resolver_fn = s->image_resolver_fn;
    st->image_resolver_user_data = s->image_resolver_user_data;
    st->console_fn = s->console_fn;
    st->console_user_data = s->console_user_data;
    st->code_tok_fn = s->code_tok_fn;
    st->code_tok_user_data = s->code_tok_user_data;
    st->doc_hl_fn = s->doc_hl_fn;
    st->doc_hl_user_data = s->doc_hl_user_data;
    st->doc_fence_est = s->doc_fence_est;
    st->doc_fence_ren = s->doc_fence_ren;
    st->doc_fence_user_data = s->doc_fence_user_data;
    staged->last_view_id = live_ext->last_view_id;
    staged->command_names = live_ext->command_names;
    staged->command_name_count = live_ext->command_name_count;
    staged->command_name_cap = live_ext->command_name_cap;
    std::memcpy(st->path, s->path, sizeof(st->path));
    st->actions = s->actions;
    st->action_count = s->action_count;
    st->action_cap = s->action_cap;
    st->slots = s->slots;
    st->slot_count = s->slot_count;
    st->slot_cap = s->slot_cap;

    staged->host_surface = s;
    staged->has_view_width = live_ext->has_view_width;
    staged->audit_fn = live_ext->audit_fn;
    staged->audit_user = live_ext->audit_user;
    staged->async_actions_closed = live_ext->async_actions_closed;
    staged->next_async_action = live_ext->next_async_action;
    if (live_ext->container_width_count > 0u && live_ext->container_widths) {
        if (inlay_grow_pod(staged->container_widths, staged->container_width_cap,
                           live_ext->container_width_count, kContainerWidthInitCap, kContainerWidthHardCap)) {
            std::memcpy(staged->container_widths, live_ext->container_widths,
                        size_t(live_ext->container_width_count) * sizeof(ContainerWidthEntry));
            staged->container_width_count = live_ext->container_width_count;
        }
    }

    // Borrow shared/read-only buffers from live surface (always restored & nulled before teardown).
    st->json_scratch = s->json_scratch;
    st->json_scratch_cap = s->json_scratch_cap;
    st->content = s->content;
    st->content_count = s->content_count;
    st->content_cap = s->content_cap;
    st->terminals = s->terminals;
    st->terminal_count = s->terminal_count;
    st->terminal_cap = s->terminal_cap;
    st->streams = s->streams;
    st->stream_count = s->stream_count;
    st->stream_cap = s->stream_cap;
    staged->modules = live_ext->modules;
    staged->module_count = live_ext->module_count;
    staged->module_cap = live_ext->module_cap;
    st->vlist_cache = s->vlist_cache;
    st->vlist_cache_count = s->vlist_cache_count;
    st->vlist_cache_cap = s->vlist_cache_cap;
    st->cls_cache = s->cls_cache;
    st->cls_cache_strs = s->cls_cache_strs;
    st->cls_cache_str_used = s->cls_cache_str_used;
    st->cls_cache_clock = s->cls_cache_clock;
    staged->action_policies = live_ext->action_policies;
    staged->action_policy_count = live_ext->action_policy_count;
    staged->action_policy_cap = live_ext->action_policy_cap;
    staged->async_action_names = live_ext->async_action_names;
    staged->async_action_name_count = live_ext->async_action_name_count;
    staged->async_action_name_cap = live_ext->async_action_name_cap;
    staged->bootstrap_bc = live_ext->bootstrap_bc;
    staged->bootstrap_bc_len = live_ext->bootstrap_bc_len;

    bool borrowed_released = false;
    auto release_borrowed = [&]() noexcept {
        if (borrowed_released) return;
        borrowed_released = true;
        s->cls_cache = st->cls_cache;
        s->cls_cache_strs = st->cls_cache_strs;
        s->cls_cache_str_used = st->cls_cache_str_used;
        s->cls_cache_clock = st->cls_cache_clock;
        if (!live_ext->bootstrap_bc && staged->bootstrap_bc) {
            live_ext->bootstrap_bc = staged->bootstrap_bc;
            live_ext->bootstrap_bc_len = staged->bootstrap_bc_len;
        }
        live_ext->command_names = staged->command_names;
        live_ext->command_name_count = staged->command_name_count;
        live_ext->command_name_cap = staged->command_name_cap;
        staged->command_names = nullptr;
        staged->command_name_count = 0u;
        staged->command_name_cap = 0u;
        st->actions = nullptr;
        st->action_count = 0u;
        st->action_cap = 0u;
        st->slots = nullptr;
        st->slot_count = 0u;
        st->slot_cap = 0u;
        s->json_scratch = st->json_scratch;
        s->json_scratch_cap = st->json_scratch_cap;
        st->json_scratch = nullptr;
        st->json_scratch_cap = 0u;
        st->content = nullptr;
        st->content_count = 0u;
        st->content_cap = 0u;
        st->terminals = nullptr;
        st->terminal_count = 0u;
        st->terminal_cap = 0u;
        st->streams = nullptr;
        st->stream_count = 0u;
        st->stream_cap = 0u;
        staged->modules = nullptr;
        staged->module_count = 0u;
        staged->module_cap = 0u;
        st->vlist_cache = nullptr;
        st->vlist_cache_count = 0u;
        st->vlist_cache_cap = 0u;
        st->cls_cache = nullptr;
        st->cls_cache_strs = nullptr;
        staged->action_policies = nullptr;
        staged->action_policy_count = 0u;
        staged->action_policy_cap = 0u;
        staged->async_action_names = nullptr;
        staged->async_action_name_count = 0u;
        staged->async_action_name_cap = 0u;
        staged->bootstrap_bc = nullptr;
        staged->bootstrap_bc_len = 0u;
    };

    auto destroy_staged = [&]() noexcept {
        release_borrowed();
        inlay_ui_discard_storage_stage(st);
        if (staged->async_actions) {
            if (st->js) {
                for (uint32_t i = 0u; i < staged->async_action_cap; ++i) {
                    auto& slot = staged->async_actions[i];
                    if (slot.phase == AsyncActionPhase::Queued || slot.phase == AsyncActionPhase::Started) {
                        inlay_ui_release_async_action(st, slot, false);
                    }
                }
            }
            SDL_free(staged->async_actions);
            staged->async_actions = nullptr;
            staged->async_action_cap = 0u;
        }
        inlay_ui_clear_context(st);
        if (st->runtime) {
            JS_FreeRuntime(st->runtime);
            st->runtime = nullptr;
        }
        inlay_ui_destroy_transient_state(st);
        SDL_free(staged);
    };

    const uint32_t init_nodes = st->desc.max_nodes < 64u ? st->desc.max_nodes : 64u;
    const uint32_t init_text = st->desc.max_text_bytes < 2048u ? st->desc.max_text_bytes : 2048u;
    st->tree.nodes = static_cast<InlayUiNode*>(SDL_calloc(init_nodes, sizeof(InlayUiNode)));
    st->tree.styles = static_cast<NodeStyle*>(SDL_calloc(init_nodes, sizeof(NodeStyle)));
    st->tree.node_extra_idx = static_cast<uint32_t*>(SDL_malloc(size_t(init_nodes) * sizeof(uint32_t)));
    if (st->tree.node_extra_idx) {
        for (uint32_t i = 0u; i < init_nodes; ++i) st->tree.node_extra_idx[i] = INLAY_UI_NONE;
    }
    st->tree.node_capacity = init_nodes;
    const bool text_ok = inlay_grow_pod(st->tree.text, st->tree.text_capacity, init_text, init_text, st->desc.max_text_bytes);

    const bool is_module = effective.length > 0u && script_uses_esm(effective.chars, effective.length);
    const uint32_t needed = is_module
        ? (effective.length + 1u)
        : (effective.length + uint32_t(sizeof(prefix) + sizeof(suffix)));
    uint32_t src_cap = 4096u;
    while (src_cap < needed) src_cap *= 2u;
    st->source = static_cast<char*>(SDL_malloc(src_cap));
    st->source_capacity = st->source ? src_cap : 0u;

    const bool state_ok = inlay_ui_save_state(st, s->state ? s->state : "{}", s->state ? s->state_size : 2u);
    if (!st->tree.nodes || !st->tree.styles || !st->tree.node_extra_idx || !text_ok || !st->tree.text || !st->source || !state_ok) {
        destroy_staged();
        inlay_ui_record_reload_error(s, "HMR staging storage allocation failed");
        return false;
    }
    size_t length = 0u;
    if (is_module) {
        std::memcpy(st->source, effective.chars, effective.length);
        st->source[effective.length] = '\0';
        length = effective.length;
    } else {
        std::memcpy(st->source, prefix, sizeof(prefix) - 1u);
        if (effective.length > 0u) {
            std::memcpy(st->source + sizeof(prefix) - 1u, effective.chars, effective.length);
        }
        std::memcpy(st->source + sizeof(prefix) - 1u + effective.length, suffix, sizeof(suffix));
        length = sizeof(prefix) - 1u + effective.length + sizeof(suffix) - 1u;
    }

    const char* vm_err = nullptr;
    if (!inlay_ui_init_vm_context(st, &vm_err)) {
        destroy_staged();
        inlay_ui_record_reload_error(s, vm_err ? vm_err : "HMR staging VM initialization failed");
        return false;
    }

    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(st, 4.0);
    const JSValue global = JS_GetGlobalObject(st->js);
    bool ok = !JS_HasException(st->js) && inlay_ui_install_state(st, global);
    JS_FreeValue(st->js, global);
    if (ok) {
        if (is_module) {
            ok = eval_entry_module(st, st->source, length, filename);
        } else {
            const JSValue result = JS_Eval(st->js, st->source, length, filename, JS_EVAL_TYPE_GLOBAL);
            ok = !JS_IsException(result);
            if (ok) {
                const JSValue target = JS_GetGlobalObject(st->js);
                JS_SetPropertyStr(st->js, target, "render", JS_GetPropertyStr(st->js, result, "render"));
                JS_SetPropertyStr(st->js, target, "onEvent", JS_GetPropertyStr(st->js, result, "onEvent"));
                JS_SetPropertyStr(st->js, target, "onCommand", JS_GetPropertyStr(st->js, result, "onCommand"));
                JS_FreeValue(st->js, target);
            }
            JS_FreeValue(st->js, result);
        }
    }
    if (ok && !JS_HasException(st->js)) ok = inlay_ui_rebuild(st, true);
    const bool completed = inlay_ui_finish_tick(st, start) && ok && !st->stats.has_error && !st->timed_out;

    s->stats.js_ticks += st->stats.js_ticks;
    s->stats.slow_ticks += st->stats.slow_ticks;
    s->stats.last_tick_ms = st->stats.last_tick_ms;

    if (!completed) {
        char err_copy[1024] = {};
        std::snprintf(err_copy, sizeof(err_copy), "%s", st->error[0] ? st->error : "HMR candidate reload failed");
        destroy_staged();
        inlay_ui_record_reload_error(s, err_copy);
        return false;
    }

    // Candidate fully succeeded: commit transaction atomically into live surface.
    release_borrowed();

    // Retire old live runtime, timers, handlers, memo cache, and started async actions.
    inlay_ui_clear_context(s);
    if (s->runtime) {
        JS_FreeRuntime(s->runtime);
        s->runtime = nullptr;
    }

    // Merge newly queued async actions from staged into live surface slots.
    if (staged->async_actions) {
        for (uint32_t i = 0u; i < staged->async_action_cap; ++i) {
            auto& src_slot = staged->async_actions[i];
            if (src_slot.phase != AsyncActionPhase::Queued) continue;
            bool placed = false;
            for (uint32_t j = 0u; j < live_ext->async_action_cap; ++j) {
                if (live_ext->async_actions[j].phase == AsyncActionPhase::Empty) {
                    live_ext->async_actions[j] = src_slot;
                    src_slot = {};
                    placed = true;
                    break;
                }
            }
            if (!placed && live_ext->async_action_cap < kAsyncActionHardCap) {
                const uint32_t old_cap = live_ext->async_action_cap;
                if (inlay_ui_ensure_async_actions_cap(s, old_cap + 1u)) {
                    live_ext->async_actions[old_cap] = src_slot;
                    src_slot = {};
                    placed = true;
                }
            }
            if (!placed) inlay_ui_release_async_action(st, src_slot, false);
        }
        SDL_free(staged->async_actions);
        staged->async_actions = nullptr;
        staged->async_action_cap = 0u;
    }
    live_ext->next_async_action = staged->next_async_action;

    // Move validated VM, atoms, and atomically commit RebuildTreePools + timers/memo/source/state.
    s->runtime = st->runtime;           st->runtime = nullptr;
    s->js = st->js;                     st->js = nullptr;
    live_ext->atom_memo_key = staged->atom_memo_key; staged->atom_memo_key = JS_ATOM_NULL;
    live_ext->atom_memo_rev = staged->atom_memo_rev; staged->atom_memo_rev = JS_ATOM_NULL;
    live_ext->atom_eb_key = staged->atom_eb_key;     staged->atom_eb_key = JS_ATOM_NULL;
    JS_SetInterruptHandler(s->runtime, inlay_ui_interrupt, s);
    JS_SetHostPromiseRejectionTracker(s->runtime, inlay_ui_rejection_tracker, s);
    JS_SetModuleLoaderFunc(s->runtime, inlay_ui_module_normalize_cb, inlay_ui_module_loader_cb, s);
    JS_SetContextOpaque(s->js, s);

    inlay_ui_commit_staged_pools(s, st);
    s->tree.cur_eb_key = {};

    // Preserve measured @container widths on live surface; merge built_bucket updates & new entries from staged.
    for (uint32_t i = 0u; i < staged->container_width_count; ++i) {
        const auto& src_cw = staged->container_widths[i];
        bool merged = false;
        for (uint32_t j = 0u; j < live_ext->container_width_count; ++j) {
            if (live_ext->container_widths[j].node_id == src_cw.node_id) {
                live_ext->container_widths[j].built_bucket = src_cw.built_bucket;
                live_ext->container_widths[j].last_used_frame = src_cw.last_used_frame;
                merged = true;
                break;
            }
        }
        if (!merged && live_ext->container_width_count < kContainerWidthHardCap &&
            inlay_grow_pod(live_ext->container_widths, live_ext->container_width_cap,
                           live_ext->container_width_count + 1u, kContainerWidthInitCap, kContainerWidthHardCap)) {
            live_ext->container_widths[live_ext->container_width_count++] = src_cw;
        }
    }
    live_ext->needs_container_rebuild = false;
    s->memo_reused_nodes += st->memo_reused_nodes;
    ++s->tree_revision;

    s->loaded = true;
    s->stats.has_error = false;
    s->error[0] = '\0';
    s->stats.node_count = s->tree.node_count;
    s->pending_state = false;
    s->state_dirty = false;
    SDL_free(live_ext->reload_error);
    live_ext->reload_error = nullptr;

    inlay_ui_commit_storage_stage(s, st);
    destroy_staged();
    etch_request_redraw(s->etch);
    return true;
}

bool inlay_ui_load_script(InlaySurface* s, EtchStr script, bool is_hmr) {
    // No newline in prefix so QuickJS line 1 == user script line 1!
    static constexpr char prefix[] = "(function(){";
    static constexpr char suffix[] =
        "\n;return {render:typeof render==='function'?render:undefined,onEvent:typeof "
        "onEvent==='function'?onEvent:undefined,onCommand:typeof onCommand==='function'?onCommand:undefined};})()";

    const char* filename = s->path[0] ? s->path : "<surface>";
    EtchStr effective = script;

    if (s->state_dirty && s->js && s->loaded && !s->stats.has_error && !s->pending_state) {
        inlay_ui_sync_state_json(s);
    }

    // Transpile JSX cleanly when enabled (zero-copy fast-path if no JSX candidate).
    if (!s->desc.disable_jsx && script.length > 0u) {
        char jsx_err[1024] = {};
        size_t jsx_len = 0u;
        if (!inlay_jsx_transpile(script.chars, script.length, filename,
                                 &s->jsx_buf, &s->jsx_cap, &jsx_len,
                                 jsx_err, sizeof(jsx_err))) {
            // Fail fast; keep last-good tree/state intact on HMR.
            const char* message = jsx_err[0] ? jsx_err : "JSXSyntaxError: Failed to transpile JSX";
            if (is_hmr) inlay_ui_record_reload_error(s, message);
            else inlay_ui_record_error(s, message);
            return false;
        }
        if (jsx_len > 0u) {
            effective = {s->jsx_buf, static_cast<uint32_t>(jsx_len), false};
        }
    }

    // Transactional HMR staging on live surfaces: candidate compiles, inits & renders in isolation.
    if (is_hmr && s->loaded && !s->stats.has_error && s->js) {
        return load_hmr_staged(s, effective, filename);
    }

    const bool is_module = effective.length > 0u && script_uses_esm(effective.chars, effective.length);
    const uint32_t needed = is_module
        ? (effective.length + 1u)
        : (effective.length + uint32_t(sizeof(prefix) + sizeof(suffix)));
    if (needed > s->source_capacity) {
        uint32_t cap = s->source_capacity ? s->source_capacity : 4096u;
        while (cap < needed) cap *= 2u;
        auto* memory = static_cast<char*>(SDL_realloc(s->source, cap));
        if (!memory) {
            if (is_hmr) inlay_ui_record_reload_error(s, "Source storage allocation failed");
            else inlay_ui_record_error(s, "Source storage allocation failed");
            return false;
        }
        s->source = memory;
        s->source_capacity = cap;
    }
    size_t length = 0u;
    if (is_module) {
        std::memcpy(s->source, effective.chars, effective.length);
        s->source[effective.length] = '\0';
        length = effective.length;
    } else {
        std::memcpy(s->source, prefix, sizeof(prefix) - 1u);
        if (effective.length) {
            std::memcpy(s->source + sizeof(prefix) - 1u, effective.chars, effective.length);
        }
        std::memcpy(s->source + sizeof(prefix) - 1u + effective.length, suffix, sizeof(suffix));
        length = sizeof(prefix) - 1u + effective.length + sizeof(suffix) - 1u;
    }

    if (!is_hmr) {
        ext(s)->container_width_count = 0u;
    }
    ext(s)->needs_container_rebuild = false;
    const char* vm_err = nullptr;
    if (!inlay_ui_init_vm_context(s, &vm_err)) {
        inlay_ui_record_error(s, vm_err ? vm_err : "Unable to allocate script context");
        return false;
    }

    s->stats.has_error = false;
    s->error[0] = '\0';
    s->pending_state = false;
    s->state_dirty = false;
    // The fixed framework bootstrap runs in a new, empty VM. Start the
    // caller's execution budget before installing state or running user JS.
    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(s, 4.0);
    const JSValue global = JS_GetGlobalObject(s->js);
    bool ok = !JS_HasException(s->js) && inlay_ui_install_state(s, global);
    JS_FreeValue(s->js, global);
    if (ok) {
        if (is_module) {
            ok = eval_entry_module(s, s->source, length, filename);
        } else {
            const JSValue result = JS_Eval(s->js, s->source, length, filename, JS_EVAL_TYPE_GLOBAL);
            ok = !JS_IsException(result);
            if (ok) {
                const JSValue target = JS_GetGlobalObject(s->js);
                JS_SetPropertyStr(s->js, target, "render", JS_GetPropertyStr(s->js, result, "render"));
                JS_SetPropertyStr(s->js, target, "onEvent", JS_GetPropertyStr(s->js, result, "onEvent"));
                JS_SetPropertyStr(s->js, target, "onCommand", JS_GetPropertyStr(s->js, result, "onCommand"));
                JS_FreeValue(s->js, target);
            }
            JS_FreeValue(s->js, result);
        }
    }
    if (ok && !JS_HasException(s->js)) ok = inlay_ui_rebuild(s, true);
    const bool completed = inlay_ui_finish_tick(s, start) && ok;
    s->loaded = completed;
    if (completed) {
        SDL_free(ext(s)->reload_error);
        ext(s)->reload_error = nullptr;
    }
    etch_request_redraw(s->etch);
    return completed;
}


extern "C" {
INLAY_API bool inlay_surface_enable_hmr(InlaySurface* s, const char* path) {
    if (!s || s->running || s->drawing || !path || std::strlen(path) >= sizeof(s->path)) return false;
    std::memcpy(s->path, path, std::strlen(path) + 1u);
    s->modified = -1;
    ext(s)->last_hmr_check_ms = -1000.0;
    return inlay_surface_poll_hmr(s);
}

INLAY_API bool inlay_surface_poll_hmr(InlaySurface* s) {
    if (!s || !s->path[0] || s->running || s->drawing) return false;
    ext(s)->last_hmr_check_ms = inlay_ui_now_ms(s);
    SDL_PathInfo info = {};
    if (!SDL_GetPathInfo(s->path, &info)) {
        s->hmr_file_error = true;
        inlay_ui_record_reload_error(s, "HMR file is unavailable");
        return false;
    }
    if (info.modify_time == s->modified && info.size == s->file_size && !s->hmr_file_error) {
        return !s->stats.has_error && !ext(s)->reload_error;
    }
    const uint64_t start = SDL_GetPerformanceCounter();
    size_t length = 0u;
    char* script =
        info.size <= kMaxScriptBytes ? static_cast<char*>(SDL_LoadFile(s->path, &length)) : nullptr;
    if (script && length > kMaxScriptBytes) {
        SDL_free(script);
        script = nullptr;
    }
    if (!script) {
        s->hmr_file_error = true;
        inlay_ui_record_reload_error(s, "HMR source could not be read");
        return false;
    }
    s->hmr_file_error = false;
    const uint64_t io_done = SDL_GetPerformanceCounter();
    const bool ok = inlay_ui_load_script(s, {script, static_cast<uint32_t>(length), false}, true);
    const uint64_t eval_done = SDL_GetPerformanceCounter();
    SDL_free(script);
    s->modified = info.modify_time;
    s->file_size = info.size;
    ++s->stats.reloads;
    s->stats.last_reload_ms = double(eval_done - io_done) * 1000.0 / s->frequency;
    s->stats.last_reload_total_ms = double(SDL_GetPerformanceCounter() - start) * 1000.0 / s->frequency;
    return ok;
}


} // extern "C"

#endif // INLAY_ENABLE_SCRIPT
