#include "inlay_ui_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include "inlay_ui_builtins.h"
#include "inlay-hook-snapshot.h"
#include "inlay_grid.h"
#include "inlay_rich.h"
#include "inlay_ui_url.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }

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

static bool module_name_is_json(const char* name) noexcept {
    if (!name) return false;
    const size_t n = std::strlen(name);
    if (n < 5u) return false;
    const char* ext_p = name + (n - 5u);
    auto lo = [](char c) noexcept -> char {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    return ext_p[0] == '.' && lo(ext_p[1]) == 'j' && lo(ext_p[2]) == 's' &&
           lo(ext_p[3]) == 'o' && lo(ext_p[4]) == 'n';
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
    static constexpr const char* kExts[] = {".tsx", ".ts", ".jsx", ".js", ".json"};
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

static int json_module_init(JSContext* ctx, JSModuleDef* m) {
    const JSValue val = JS_GetModulePrivateValue(ctx, m);
    JS_SetModulePrivateValue(ctx, m, JS_UNDEFINED);
    if (JS_IsException(val)) return -1;
    return JS_SetModuleExport(ctx, m, "default", val);
}

JSModuleDef* inlay_ui_module_loader_cb(JSContext* ctx, const char* module_name, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    const auto* stg = s ? ext(s) : nullptr;
    if (!stg || !module_name) {
        JS_ThrowReferenceError(ctx, "Module not found");
        return nullptr;
    }
    const RegisteredModule* mod = find_registered_module(stg, module_name, std::strlen(module_name));
    const char* builtin = !std::strcmp(module_name, "inlay:grid") ? inlay_grid_module :
                          !std::strcmp(module_name, "inlay:rich") ? inlay_rich_module : nullptr;
    if (!builtin && (!mod || !mod->source)) {
        JS_ThrowReferenceError(ctx, "Module not registered: %s", module_name);
        return nullptr;
    }
    const char* src = builtin ? builtin : mod->source;
    size_t src_len = builtin ? std::strlen(builtin) : mod->length;
    if (module_name_is_json(module_name)) {
        const JSValue parsed = JS_ParseJSON(ctx, src, src_len, module_name);
        if (JS_IsException(parsed)) return nullptr;
        JSModuleDef* def = JS_NewCModule(ctx, module_name, json_module_init);
        if (!def) {
            JS_FreeValue(ctx, parsed);
            return nullptr;
        }
        JS_SetModulePrivateValue(ctx, def, parsed);
        if (JS_AddModuleExport(ctx, def, "default") < 0) {
            return nullptr;
        }
        return def;
    }
    char* jsx_tmp = nullptr;
    size_t jsx_cap = 0u;
    if (!builtin && !mod->pretranspiled && !s->desc.disable_jsx && src_len > 0u) {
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



static JSValue js_inlay_eb_push(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    if (s) {
        auto* stg = ext(s);
        stg->eb_used = true;
        ++stg->active_eb_depth;
    }
    return JS_UNDEFINED;
}

static JSValue js_inlay_eb_pop(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    if (s && ext(s)->active_eb_depth > 0u) --ext(s)->active_eb_depth;
    return JS_UNDEFINED;
}

static JSValue js_inlay_memo_mark(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    if (s) ext(s)->memo_used = true;
    return JS_UNDEFINED;
}

static void vnode_pool_runtime_finalizer(JSRuntime*, void* arg) {
    auto* pool = static_cast<VNodePool*>(arg);
    if (!pool) return;
    SDL_free(pool->items);
    SDL_free(pool);
}

static void vnode_finalizer(JSRuntime* rt, JSValue val) {
    auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(rt));
    if (!pool) return;
    const uintptr_t h = reinterpret_cast<uintptr_t>(JS_GetOpaque(val, pool->class_id));
    if (h == 0u || h > pool->count) return;
    const uint32_t idx = static_cast<uint32_t>(h - 1u);
    NativeVNode& vn = pool->items[idx];
    JS_FreeValueRT(rt, vn.tag);
    JS_FreeValueRT(rt, vn.props);
    JS_FreeValueRT(rt, vn.children);
    JS_FreeValueRT(rt, vn.key);
    vn.tag = JS_UNDEFINED;
    vn.props = JS_UNDEFINED;
    vn.children = JS_UNDEFINED;
    vn.key = JS_UNDEFINED;
    vn.flags = 0u;
    vn.next_free = pool->free_head;
    pool->free_head = idx;
}

static void vnode_gc_mark(JSRuntime* rt, JSValueConst val, JS_MarkFunc* mark_func) {
    auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(rt));
    if (!pool) return;
    const uintptr_t h = reinterpret_cast<uintptr_t>(JS_GetOpaque(val, pool->class_id));
    if (h == 0u || h > pool->count) return;
    const NativeVNode& vn = pool->items[h - 1u];
    JS_MarkValue(rt, vn.tag, mark_func);
    JS_MarkValue(rt, vn.props, mark_func);
    JS_MarkValue(rt, vn.children, mark_func);
    JS_MarkValue(rt, vn.key, mark_func);
}

static NativeVNode* vnode_from_this(JSContext* ctx, JSValueConst this_val, SurfaceStorage** out_stg = nullptr) noexcept {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    auto* stg = s ? ext(s) : nullptr;
    if (out_stg) *out_stg = stg;
    if (!stg || stg->vnode_class_id == 0u) return nullptr;
    auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
    const uintptr_t h = reinterpret_cast<uintptr_t>(JS_GetOpaque(this_val, stg->vnode_class_id));
    if (!pool || h == 0u || h > pool->count) return nullptr;
    return &pool->items[h - 1u];
}

static JSValue vnode_get_tag(JSContext* ctx, JSValueConst this_val) {
    NativeVNode* vn = vnode_from_this(ctx, this_val);
    return vn ? JS_DupValue(ctx, vn->tag) : JS_UNDEFINED;
}

static JSValue vnode_set_tag(JSContext* ctx, JSValueConst this_val, JSValueConst val) {
    NativeVNode* vn = vnode_from_this(ctx, this_val);
    if (!vn) return JS_UNDEFINED;
    JS_FreeValue(ctx, vn->tag);
    vn->tag = JS_DupValue(ctx, val);
    vn->flags &= static_cast<uint8_t>(~(NvnValidKind | NvnDefaultCol));
    return JS_UNDEFINED;
}

static JSValue vnode_get_props(JSContext* ctx, JSValueConst this_val) {
    SurfaceStorage* stg = nullptr;
    NativeVNode* vn = vnode_from_this(ctx, this_val, &stg);
    if (!vn) return JS_UNDEFINED;
    if (JS_IsUndefined(vn->props)) {
        JSValue obj = JS_NewObject(ctx);
        if (JS_IsException(obj)) return obj;
        if ((vn->flags & NvnHasKey) != 0u && stg) {
            JS_DefinePropertyValue(ctx, obj, stg->atoms.key, JS_DupValue(ctx, vn->key), JS_PROP_C_W_E);
            JS_FreeValue(ctx, vn->key);
            vn->key = JS_UNDEFINED;
            vn->flags &= static_cast<uint8_t>(~NvnHasKey);
        }
        vn->props = obj;
    }
    return JS_DupValue(ctx, vn->props);
}

static JSValue vnode_set_props(JSContext* ctx, JSValueConst this_val, JSValueConst val) {
    NativeVNode* vn = vnode_from_this(ctx, this_val);
    if (!vn) return JS_UNDEFINED;
    JS_FreeValue(ctx, vn->props);
    vn->props = JS_DupValue(ctx, val);
    if ((vn->flags & NvnHasKey) != 0u) {
        JS_FreeValue(ctx, vn->key);
        vn->key = JS_UNDEFINED;
        vn->flags &= static_cast<uint8_t>(~NvnHasKey);
    }
    return JS_UNDEFINED;
}

static JSValue vnode_get_children(JSContext* ctx, JSValueConst this_val) {
    NativeVNode* vn = vnode_from_this(ctx, this_val);
    if (!vn) return JS_UNDEFINED;
    if (JS_IsArray(vn->children)) return JS_DupValue(ctx, vn->children);
    JSValue arr = JS_NewArray(ctx);
    if (JS_IsException(arr)) return arr;
    if (!JS_IsUndefined(vn->children)) {
        if (JS_DefinePropertyValueUint32(ctx, arr, 0u, JS_DupValue(ctx, vn->children), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, arr);
            return JS_EXCEPTION;
        }
        JS_FreeValue(ctx, vn->children);
    }
    vn->children = arr;
    return JS_DupValue(ctx, vn->children);
}

static JSValue vnode_set_children(JSContext* ctx, JSValueConst this_val, JSValueConst val) {
    NativeVNode* vn = vnode_from_this(ctx, this_val);
    if (!vn) return JS_UNDEFINED;
    JS_FreeValue(ctx, vn->children);
    vn->children = JS_DupValue(ctx, val);
    return JS_UNDEFINED;
}

static int vnode_value_is_clean(JSContext* ctx, SurfaceStorage* stg, VNodePool* pool,
                                JSValueConst val, uint32_t depth) noexcept {
    if (depth > 64u) return 0;
    if (JS_IsNull(val) || JS_IsUndefined(val) || !JS_IsObject(val)) return 1;
    if (void* op = JS_GetOpaque(val, stg->vnode_class_id)) {
        const uintptr_t h = reinterpret_cast<uintptr_t>(op);
        if (!pool || h == 0u || h > pool->count) return 0;
        const size_t idx = static_cast<size_t>(h - 1u);
        if (!JS_IsString(pool->items[idx].tag)) return 0;
        if (!JS_IsUndefined(pool->items[idx].props) && !JS_IsNull(pool->items[idx].props)) {
            if (!JS_IsObject(pool->items[idx].props)) return 0;
            JSValue props = JS_DupValue(ctx, pool->items[idx].props);
            const int has_act = JS_HasProperty(ctx, props, stg->atoms.actions);
            JS_FreeValue(ctx, props);
            if (has_act < 0) return -1;
            if (has_act != 0) return 0;
        }
        if (h > pool->count || !JS_IsString(pool->items[idx].tag)) return 0;
        JSValue children = JS_DupValue(ctx, pool->items[idx].children);
        const int r = vnode_value_is_clean(ctx, stg, pool, children, depth + 1u);
        JS_FreeValue(ctx, children);
        return r;
    }
    if (JS_IsArray(val)) {
        const JSValue lv = JS_GetProperty(ctx, val, stg->atoms.length);
        if (JS_IsException(lv)) return -1;
        int64_t len = 0;
        const int rc = JS_ToInt64(ctx, &len, lv);
        JS_FreeValue(ctx, lv);
        if (rc < 0) return -1;
        if (len < 0 || len > 262144) return 0;
        for (uint32_t i = 0u; i < static_cast<uint32_t>(len); ++i) {
            const JSValue el = JS_GetPropertyUint32(ctx, val, i);
            if (JS_IsException(el)) return -1;
            const int r = vnode_value_is_clean(ctx, stg, pool, el, depth + 1u);
            JS_FreeValue(ctx, el);
            if (r <= 0) return r;
        }
        return 1;
    }
    return 0;
}

static JSValue js_inlay_vnode_clean(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_FALSE;
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    auto* stg = s ? ext(s) : nullptr;
    if (!stg || !stg->has_hot_js_vals || !JS_GetOpaque(argv[0], stg->vnode_class_id)) return JS_FALSE;
    auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
    const int r = vnode_value_is_clean(ctx, stg, pool, argv[0], 0u);
    if (r < 0) return JS_EXCEPTION;
    return r > 0 ? JS_TRUE : JS_FALSE;
}

static uint32_t vnode_alloc_slot(VNodePool* pool) noexcept {
    if (!pool) return INLAY_UI_NONE;
    if (pool->free_head != INLAY_UI_NONE) {
        const uint32_t idx = pool->free_head;
        pool->free_head = pool->items[idx].next_free;
        return idx;
    }
    if (pool->count >= pool->cap) {
        constexpr uint32_t kHard = 4u * 1024u * 1024u;
        if (pool->cap >= kHard) return INLAY_UI_NONE;
        uint32_t ncap = pool->cap ? (pool->cap * 2u) : 64u;
        if (ncap > kHard) ncap = kHard;
        auto* nb = static_cast<NativeVNode*>(SDL_realloc(pool->items, size_t(ncap) * sizeof(NativeVNode)));
        if (!nb) return INLAY_UI_NONE;
        pool->items = nb;
        pool->cap = ncap;
    }
    return pool->count++;
}

static JSValue make_native_vnode(JSContext* ctx, InlaySurface* s, SurfaceStorage* stg,
                                 JSValueConst tag_arg, JSValueConst props_arg,
                                 JSValueConst key_arg, bool has_key,
                                 int child_start, int argc, JSValueConst* argv) {
    auto* pool = static_cast<VNodePool*>(JS_GetRuntimeOpaque(s->runtime));
    const uint32_t idx = vnode_alloc_slot(pool);
    if (idx == INLAY_UI_NONE) return JS_ThrowOutOfMemory(ctx);
    JSValue v = JS_NewObjectProtoClass(ctx, stg->vnode_proto, stg->vnode_class_id);
    if (JS_IsException(v)) {
        pool->items[idx].next_free = pool->free_head;
        pool->free_head = idx;
        return v;
    }
    NativeVNode& vn = pool->items[idx];
    vn.inline_cf2 = 0u;
    vn.pad = 0u;
    vn.next_free = INLAY_UI_NONE;
    uint8_t flags = has_key ? uint8_t(NvnHasKey) : uint8_t(0u);
    // These pre-interned strings are a QuickJS fast path, not an independent mapping of
    // tag names to behavior. Ordinary names get the same catalogue semantics at tree build.
    const inlay_builtin::Spec* spec = nullptr;
    JSValueConst normal = tag_arg;
    if (JS_IsStrictEqual(ctx, tag_arg, stg->val_text)) spec = &inlay_builtin::Text;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_box)) spec = &inlay_builtin::Box;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_row)) spec = &inlay_builtin::Row;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_col)) spec = &inlay_builtin::Col;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_scroll)) spec = &inlay_builtin::Scroll;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_button)) spec = &inlay_builtin::Button;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_span)) spec = &inlay_builtin::Span;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_card)) spec = &inlay_builtin::Card;
    else if (JS_IsStrictEqual(ctx, tag_arg, stg->val_switch)) {
        normal = stg->val_toggle;
        spec = &inlay_builtin::Switch;
    }
    vn.tag = JS_DupValue(ctx, normal);
    vn.kind = spec ? spec->kind : INLAY_UI_TEXT;
    if (spec) {
        flags |= NvnValidKind;
        if (spec->defaults.column) flags |= NvnDefaultCol;
        vn.inline_cf2 = spec->defaults.inline_flags;
    }
    vn.flags = flags;
    if (has_key) {
        vn.props = JS_UNDEFINED;
        vn.key = JS_DupValue(ctx, key_arg);
    } else {
        vn.key = JS_UNDEFINED;
        if (JS_IsUndefined(props_arg) || JS_IsNull(props_arg)) {
            vn.props = JS_UNDEFINED;
        } else if (JS_IsObject(props_arg) || JS_ToBool(ctx, props_arg) > 0) {
            vn.props = JS_DupValue(ctx, props_arg);
        } else {
            vn.props = JS_UNDEFINED;
        }
    }
    if (argc <= child_start) {
        vn.children = JS_UNDEFINED;
    } else if (argc == child_start + 1 && !JS_IsArray(argv[child_start])) {
        vn.children = JS_DupValue(ctx, argv[child_start]);
    } else {
        JSValue arr = JS_NewArray(ctx);
        bool arr_ok = !JS_IsException(arr);
        if (arr_ok) {
            for (int i = child_start; i < argc; ++i) {
                if (JS_DefinePropertyValueUint32(ctx, arr, static_cast<uint32_t>(i - child_start),
                                                 JS_DupValue(ctx, argv[i]), JS_PROP_C_W_E) < 0) {
                    arr_ok = false;
                    break;
                }
            }
        }
        if (!arr_ok) {
            JS_FreeValue(ctx, arr);
            JS_FreeValue(ctx, vn.tag);
            JS_FreeValue(ctx, vn.props);
            JS_FreeValue(ctx, vn.key);
            vn.tag = JS_UNDEFINED;
            vn.props = JS_UNDEFINED;
            vn.key = JS_UNDEFINED;
            vn.children = JS_UNDEFINED;
            vn.next_free = pool->free_head;
            pool->free_head = idx;
            JS_FreeValue(ctx, v);
            return JS_EXCEPTION;
        }
        vn.children = arr;
    }
    JS_SetOpaque(v, reinterpret_cast<void*>(static_cast<uintptr_t>(idx) + 1u));
    return v;
}

static JSValue js_inlay_h(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    auto* stg = s ? ext(s) : nullptr;
    if (stg && stg->has_hot_js_vals && argc >= 1 && JS_IsString(argv[0]) && stg->active_eb_depth == 0u) {
        return make_native_vnode(ctx, s, stg, argv[0], argc >= 2 ? argv[1] : JS_UNDEFINED,
                                 JS_UNDEFINED, false, 2, argc, argv);
    }
    if (stg && stg->has_hot_js_vals && !JS_IsUndefined(stg->val_h_slow)) {
        return JS_Call(ctx, stg->val_h_slow, this_val, argc, argv);
    }
    return JS_UNDEFINED;
}

static JSValue js_inlay_jsxk(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    auto* stg = s ? ext(s) : nullptr;
    if (stg && stg->has_hot_js_vals && argc >= 2 && JS_IsString(argv[0]) && stg->active_eb_depth == 0u) {
        return make_native_vnode(ctx, s, stg, argv[0], JS_UNDEFINED, argv[1], true, 2, argc, argv);
    }
    if (stg && stg->has_hot_js_vals && !JS_IsUndefined(stg->val_h_slow) && argc >= 2) {
        JSValue props = JS_NewObject(ctx);
        if (JS_IsException(props)) return props;
        JS_DefinePropertyValue(ctx, props, stg->atoms.key, JS_DupValue(ctx, argv[1]), JS_PROP_C_W_E);
        JSValue stack_args[16];
        JSValue* call_args = argc <= 16 ? stack_args : static_cast<JSValue*>(SDL_malloc(size_t(argc) * sizeof(JSValue)));
        if (!call_args) {
            JS_FreeValue(ctx, props);
            return JS_ThrowOutOfMemory(ctx);
        }
        call_args[0] = argv[0];
        call_args[1] = props;
        for (int i = 2; i < argc; ++i) call_args[i] = argv[i];
        const JSValue res = JS_Call(ctx, stg->val_h_slow, this_val, argc, call_args);
        if (call_args != stack_args) SDL_free(call_args);
        JS_FreeValue(ctx, props);
        return res;
    }
    return JS_UNDEFINED;
}

static constexpr const char* kLazyWebGlobals[6] = {
    "queueMicrotask", "structuredClone", "TextEncoder", "TextDecoder", "URLSearchParams", "URL"
};

static constexpr char kBootstrapGlobalsSrc[] = R"JS(
    (() => {
        const G = globalThis;
        if (typeof G.queueMicrotask !== 'function') {
            G.queueMicrotask = fn => { Promise.resolve().then(fn); };
        }
        if (typeof G.structuredClone !== 'function') {
            G.structuredClone = val => {
                const seen = new WeakMap();
                const clone = v => {
                    if (v === null || typeof v !== 'object') return v;
                    if (seen.has(v)) return seen.get(v);
                    if (v instanceof Date || v instanceof RegExp || v instanceof ArrayBuffer || ArrayBuffer.isView(v)) {
                        let out;
                        if (v instanceof Date) out = new Date(v.getTime());
                        else if (v instanceof RegExp) out = new RegExp(v.source, v.flags);
                        else if (v instanceof ArrayBuffer) out = v.slice(0);
                        else {
                            const buffer = clone(v.buffer);
                            out = v instanceof DataView ? new DataView(buffer, v.byteOffset, v.byteLength)
                                : new v.constructor(buffer, v.byteOffset, v.length);
                        }
                        seen.set(v, out);
                        return out;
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
                    const out = Array.isArray(v) ? new Array(v.length) : {};
                    seen.set(v, out);
                    for (const k of Object.keys(v)) Object.defineProperty(out, k, {
                        value: clone(v[k]), enumerable: true, writable: true, configurable: true
                    });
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
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (i + 1 < s.length) {
                                const lo = s.charCodeAt(i + 1);
                                if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); ++i; }
                                else cp = 0xFFFD;
                            } else cp = 0xFFFD;
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            cp = 0xFFFD;
                        }
                        if (cp < 0x80) out.push(cp);
                        else if (cp < 0x800) out.push(0xC0 | (cp >> 6), 0x80 | (cp & 0x3F));
                        else if (cp < 0x10000) out.push(0xE0 | (cp >> 12), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F));
                        else out.push(0xF0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3F), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F));
                    }
                    return new Uint8Array(out);
                }
                encodeInto(str, dest) {
                    const s = String(str);
                    const cap = dest ? dest.length : 0;
                    let read = 0, written = 0;
                    for (let i = 0; i < s.length; ) {
                        let cp = s.charCodeAt(i), units = 1;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (i + 1 < s.length) {
                                const lo = s.charCodeAt(i + 1);
                                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                    units = 2;
                                } else cp = 0xFFFD;
                            } else cp = 0xFFFD;
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            cp = 0xFFFD;
                        }
                        const need = cp < 0x80 ? 1 : (cp < 0x800 ? 2 : (cp < 0x10000 ? 3 : 4));
                        if (written + need > cap) break;
                        if (need === 1) dest[written++] = cp;
                        else if (need === 2) { dest[written++] = 0xC0 | (cp >> 6); dest[written++] = 0x80 | (cp & 0x3F); }
                        else if (need === 3) { dest[written++] = 0xE0 | (cp >> 12); dest[written++] = 0x80 | ((cp >> 6) & 0x3F); dest[written++] = 0x80 | (cp & 0x3F); }
                        else { dest[written++] = 0xF0 | (cp >> 18); dest[written++] = 0x80 | ((cp >> 12) & 0x3F); dest[written++] = 0x80 | ((cp >> 6) & 0x3F); dest[written++] = 0x80 | (cp & 0x3F); }
                        i += units;
                        read += units;
                    }
                    return { read, written };
                }
            };
        }
        if (typeof G.TextDecoder !== 'function') {
            G.TextDecoder = class TextDecoder {
                constructor(enc = 'utf-8', opts = {}) {
                    this.encoding = String(enc).toLowerCase();
                    this.fatal = !!(opts && opts.fatal);
                    this.ignoreBOM = !!(opts && opts.ignoreBOM);
                }
                decode(input) {
                    if (!input) return '';
                    const b = input instanceof Uint8Array ? input
                        : ArrayBuffer.isView(input) ? new Uint8Array(input.buffer, input.byteOffset, input.byteLength)
                        : new Uint8Array(input);
                    let i = 0;
                    if (!this.ignoreBOM && b.length >= 3 && b[0] === 0xEF && b[1] === 0xBB && b[2] === 0xBF) i = 3;
                    const bad = () => { if (this.fatal) throw new TypeError('Invalid UTF-8 sequence'); return '\uFFFD'; };
                    let res = '';
                    while (i < b.length) {
                        const c0 = b[i];
                        if (c0 < 0x80) { res += String.fromCharCode(c0); ++i; continue; }
                        if (c0 >= 0xC2 && c0 <= 0xDF) {
                            if (i + 1 < b.length && (b[i + 1] & 0xC0) === 0x80) {
                                res += String.fromCharCode(((c0 & 0x1F) << 6) | (b[i + 1] & 0x3F));
                                i += 2;
                            } else { res += bad(); ++i; }
                        } else if (c0 >= 0xE0 && c0 <= 0xEF) {
                            const c1 = i + 1 < b.length ? b[i + 1] : -1;
                            const lo1 = c0 === 0xE0 ? 0xA0 : 0x80;
                            const hi1 = c0 === 0xED ? 0x9F : 0xBF;
                            if (c1 >= lo1 && c1 <= hi1) {
                                const c2 = i + 2 < b.length ? b[i + 2] : -1;
                                if (c2 >= 0x80 && c2 <= 0xBF) {
                                    res += String.fromCharCode(((c0 & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F));
                                    i += 3;
                                } else { res += bad(); i += 2; }
                            } else { res += bad(); ++i; }
                        } else if (c0 >= 0xF0 && c0 <= 0xF4) {
                            const c1 = i + 1 < b.length ? b[i + 1] : -1;
                            const lo1 = c0 === 0xF0 ? 0x90 : 0x80;
                            const hi1 = c0 === 0xF4 ? 0x8F : 0xBF;
                            if (c1 >= lo1 && c1 <= hi1) {
                                const c2 = i + 2 < b.length ? b[i + 2] : -1;
                                if (c2 >= 0x80 && c2 <= 0xBF) {
                                    const c3 = i + 3 < b.length ? b[i + 3] : -1;
                                    if (c3 >= 0x80 && c3 <= 0xBF) {
                                        let cp = ((c0 & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
                                        cp -= 0x10000;
                                        res += String.fromCharCode(0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
                                        i += 4;
                                    } else { res += bad(); i += 3; }
                                } else { res += bad(); i += 2; }
                            } else { res += bad(); ++i; }
                        } else {
                            res += bad();
                            ++i;
                        }
                    }
                    return res;
                }
            };
        }
)JS" R"JS(
        const scalarString = value => String(value).replace(/[\uD800-\uDFFF]/gu, '\uFFFD');
        if (typeof G.URLSearchParams !== 'function') {
            function decQ(raw) {
                const s = raw.replace(/\+/g, ' ');
                if (!s.includes('%')) return s;
                try { return decodeURIComponent(s); } catch (_) {
                    // Invalid escapes remain literal; valid bytes around them still decode.
                    const bytes = new G.TextEncoder().encode(s);
                    let out = 0;
                    const hex = c => c >= 48 && c <= 57 ? c-48 : (c|32) >= 97 && (c|32) <= 102 ? (c|32)-87 : -1;
                    for (let i=0; i<bytes.length; ++i) {
                        if (bytes[i] === 37 && i+2 < bytes.length) {
                            const hi = hex(bytes[i+1]), lo = hex(bytes[i+2]);
                            if (hi >= 0 && lo >= 0) { bytes[out++] = hi*16 + lo; i += 2; continue; }
                        }
                        bytes[out++] = bytes[i];
                    }
                    return new G.TextDecoder('utf-8', {ignoreBOM:true}).decode(bytes.subarray(0,out));
                }
            }
            const encQ = s => encodeURIComponent(s).replace(/%20/g, '+').replace(/[!'()~]/g, c => '%' + c.charCodeAt(0).toString(16).toUpperCase());
            G.URLSearchParams = class URLSearchParams {
                constructor(init = '') {
                    this._p = [];
                    this._cb = null;
                    if (typeof init === 'string') {
                        init = scalarString(init);
                        const s = init.startsWith('?') ? init.slice(1) : init;
                        if (s) for (const part of s.split('&')) {
                            if (!part) continue;
                            const eq = part.indexOf('=');
                            this._p.push(eq >= 0 ? [decQ(part.slice(0, eq)), decQ(part.slice(eq + 1))] : [decQ(part), '']);
                        }
                    } else if (Array.isArray(init)) {
                        for (const kv of init) if (kv && kv.length >= 2) this._p.push([scalarString(kv[0]), scalarString(kv[1])]);
                    } else if (init && typeof init === 'object') {
                        if (init instanceof URLSearchParams) {
                            for (const [k, v] of init._p) this._p.push([k, v]);
                        } else {
                            for (const k of Object.keys(init)) this._p.push([scalarString(k), scalarString(init[k])]);
                        }
                    }
                }
                _sync() { if (this._cb) this._cb(); }
                get size() { return this._p.length; }
                append(k, v) { this._p.push([scalarString(k), scalarString(v)]); this._sync(); }
                delete(k) { const ks = scalarString(k); this._p = this._p.filter(e => e[0] !== ks); this._sync(); }
                get(k) { const ks = scalarString(k); const e = this._p.find(x => x[0] === ks); return e ? e[1] : null; }
                getAll(k) { const ks = scalarString(k); return this._p.filter(x => x[0] === ks).map(x => x[1]); }
                has(k) { const ks = scalarString(k); return this._p.some(x => x[0] === ks); }
                set(k, v) {
                    const ks = scalarString(k), vs = scalarString(v);
                    let found = false;
                    this._p = this._p.filter(x => { if (x[0] !== ks) return true; if (!found) { x[1] = vs; found = true; return true; } return false; });
                    if (!found) this._p.push([ks, vs]);
                    this._sync();
                }
                sort() { this._p.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); this._sync(); }
                *entries() { for (let i=0; i<this._p.length; i++) yield this._p[i].slice(); }
                *keys() { for (let i=0; i<this._p.length; i++) yield this._p[i][0]; }
                *values() { for (let i=0; i<this._p.length; i++) yield this._p[i][1]; }
                forEach(fn, thisArg) { for (const [k, v] of this) fn.call(thisArg, v, k, this); }
                [Symbol.iterator]() { return this.entries(); }
                toString() { return this._p.map(([k, v]) => encQ(k) + '=' + encQ(v)).join('&'); }
            };
        }
        if (typeof G.URL !== 'function') {
            const validHost = G.__inlay_valid_host;
            const defaults = {'https:':'443', 'http:':'80', 'wss:':'443', 'ws:':'80', 'ftp:':'21'};
            const encodePart = (s, re) => scalarString(s).replace(re, c => c === "'" ? '%27' : encodeURIComponent(c));
            function parseHost(raw, scheme) {
                const parts = /^(\[[^\]]+\]|[^:]*)(?::([0-9]*))?$/.exec(raw);
                if (!parts || !validHost(parts[1]) || +parts[2] > 65535) return null;
                const port = parts[2] ? String(+parts[2]) : '';
                return [parts[1].toLowerCase(), port === defaults[scheme] ? '' : port];
            }
            function normalizedPath(path) {
                if (!path.startsWith('/')) return path;
                const parts = path.split('/'), out = [''];
                for (let i = 1; i < parts.length; ++i) {
                    const dot = parts[i].replace(/%2e/ig, '.');
                    if (dot === '.' || dot === '..') {
                        if (dot === '..' && out.length > 1) out.pop();
                        if (i === parts.length - 1) out.push('');
                    } else out.push(parts[i]);
                }
                return out.join('/');
            }
            G.URL = class URL {
                constructor(url, base) {
                    let raw = String(url);
                    if (base !== undefined) {
                        const b = base instanceof URL ? base : new URL(base);
                        if (!/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(raw)) {
                            if (!raw) raw = b.href.split('#', 1)[0];
                            else if (raw.startsWith('//')) raw = b.protocol + raw;
                            else if (raw.startsWith('/')) raw = b.origin + raw;
                            else if (raw.startsWith('?')) raw = b.origin + b.pathname + raw;
                            else if (raw.startsWith('#')) raw = b.origin + b.pathname + b.search + raw;
                            else {
                                const dir = b.pathname.slice(0, b.pathname.lastIndexOf('/') + 1);
                                raw = b.origin + dir + raw;
                            }
                        }
                    }
                    const m = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(?:\/\/([^/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(raw);
                    if (!m) throw new TypeError('Invalid URL: ' + raw);
                    this.protocol = m[1].toLowerCase();
                    this._authority = m[2] !== undefined;
                    const authority = m[2] || '', at = authority.lastIndexOf('@');
                    const login = at < 0 ? '' : authority.slice(0, at), colon = login.indexOf(':');
                    this.username = colon < 0 ? login : login.slice(0, colon);
                    this.password = colon < 0 ? '' : login.slice(colon+1);
                    const host = authority.slice(at+1);
                    const pair = host ? parseHost(host, this.protocol) : null;
                    if (!pair && (host || at >= 0 || defaults[this.protocol])) throw new TypeError('Invalid URL host');
                    this._hostname = pair ? pair[0] : '';
                    this._port = pair ? pair[1] : '';
                    this.pathname = m[3] || '';
                    this.searchParams = new G.URLSearchParams();
                    this.search = m[4] || '';
                    this.hash = m[5] || '';
                    this.searchParams._cb = () => { const s = this.searchParams.toString(); this._search = s ? ('?' + s) : ''; };
                }
                get host() { return this.port ? this.hostname + ':' + this.port : this.hostname; }
                set host(v) {
                    const h = parseHost(String(v), this.protocol);
                    if (h) [this._hostname, this._port] = h;
                }
                get hostname() { return this._hostname; }
                set hostname(v) { const s = String(v); if (validHost(s)) this._hostname = s.toLowerCase(); }
                get port() { return this._port; }
                set port(v) {
                    const s = String(v);
                    if (/^\d*$/.test(s) && +s <= 65535) {
                        const port = s && String(+s);
                        this._port = port === defaults[this.protocol] ? '' : port;
                    }
                }
                get pathname() { return this._path; }
                set pathname(v) {
                    let s = String(v);
                    if (defaults[this.protocol]) s = s.replace(/\\/g, '/');
                    if (this._authority && !s.startsWith('/')) s = '/' + s;
                    this._path = encodePart(normalizedPath(s), /[^!-~]|["#<>?^`{}]/gu);
                }
                get origin() { return this.hostname ? (this.protocol + '//' + this.host) : 'null'; }
                get search() { return this._search === '?' ? '' : this._search; }
                set search(v) {
                    const s = String(v);
                    const re = defaults[this.protocol] ? /[^!-~]|["#'<>]/gu : /[^!-~]|["#<>]/gu;
                    this._search = s ? '?' + encodePart(s.replace(/^\?/, ''), re) : '';
                    this.searchParams._p = new G.URLSearchParams(this._search)._p;
                }
                get hash() { return this._hash === '#' ? '' : this._hash; }
                set hash(v) {
                    const s = String(v);
                    this._hash = s ? '#' + encodePart(s.replace(/^#/, ''), /[^!-~]|["<>`]/gu) : '';
                }
                get href() {
                    const auth = this.username ? (this.username + (this.password ? ':' + this.password : '') + '@') : '';
                    const authHost = this._authority ? ('//' + auth + this.host) : '';
                    return this.protocol + authHost + this.pathname + this._search + this._hash;
                }
                toString() { return this.href; }
                toJSON() { return this.href; }
            };
        }
    })();
)JS";

// Process-wide immutable QuickJS bytecode cache for built-in bootstrap chunks.
// Serialized QuickJS bytecode (JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE) is
// runtime-independent, so sharing it across surfaces/cards/reloads skips JS source parsing.
struct SharedBootstrapBc {
    std::atomic<int> state; // 0 = empty, 1 = publishing, 2 = ready
    const uint8_t* data;
    size_t len;
};
static SharedBootstrapBc g_shared_bootstrap_bc = {};
static SharedBootstrapBc g_shared_globals_bc = {};

static bool read_shared_bc(const SharedBootstrapBc& cache, const uint8_t** out_data, size_t* out_len) noexcept {
    if (cache.state.load(std::memory_order_acquire) == 2 && cache.data && cache.len > 0u) {
        *out_data = cache.data;
        *out_len = cache.len;
        return true;
    }
    return false;
}

static void publish_shared_bc(SharedBootstrapBc& cache, JSContext* ctx, JSValueConst fn) noexcept {
    int expected = 0;
    if (!cache.state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) return;
    size_t bc_len = 0u;
    uint8_t* raw = JS_WriteObject(ctx, &bc_len, fn,
                                  JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
    if (raw) {
        if (bc_len > 0u) {
            auto* copy = static_cast<uint8_t*>(SDL_malloc(bc_len));
            if (copy) {
                std::memcpy(copy, raw, bc_len);
                cache.data = copy;
                cache.len = bc_len;
                cache.state.store(2, std::memory_order_release);
                js_free(ctx, raw);
                return;
            }
        }
        js_free(ctx, raw);
    } else if (JS_HasException(ctx)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    cache.state.store(0, std::memory_order_release);
}

static JSValue js_valid_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (!argc || !JS_IsString(argv[0])) return JS_FALSE;
    size_t len = 0;
    const char* host = JS_ToCStringLen(ctx, &len, argv[0]);
    if (!host) return JS_EXCEPTION;
    const bool ok = inlay_url::valid_host(host, len);
    JS_FreeCString(ctx, host);
    return JS_NewBool(ctx, ok);
}

static JSValue js_inlay_lazy_web_get(JSContext* ctx, JSValueConst, int, JSValueConst*, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(ctx));
    auto* stg = s ? ext(s) : nullptr;
    if (!stg || magic < 0 || magic >= 6) return JS_UNDEFINED;
    const JSValue global = JS_GetGlobalObject(ctx);
    if (!stg->globals_installed) {
        stg->globals_installed = true;
        for (int i = 0; i < 6; ++i) {
            const JSAtom a = JS_NewAtom(ctx, kLazyWebGlobals[i]);
            JSPropertyDescriptor desc = {};
            if (JS_GetOwnProperty(ctx, &desc, global, a) > 0) {
                const bool is_getset = (desc.flags & JS_PROP_GETSET) != 0;
                JS_FreeValue(ctx, desc.value);
                JS_FreeValue(ctx, desc.getter);
                JS_FreeValue(ctx, desc.setter);
                if (is_getset) JS_DeleteProperty(ctx, global, a, 0);
            }
            JS_FreeAtom(ctx, a);
        }
        JS_DefinePropertyValueStr(ctx, global, "__inlay_valid_host",
            JS_NewCFunction(ctx, js_valid_host, "validHost", 1), JS_PROP_CONFIGURABLE);
        bool ran = false;
        const uint8_t* bc_ptr = stg->bootstrap_globals_bc;
        size_t bc_sz = stg->bootstrap_globals_bc_len;
        if (!bc_ptr || bc_sz == 0u) {
            (void)read_shared_bc(g_shared_globals_bc, &bc_ptr, &bc_sz);
        }
        if (bc_ptr && bc_sz > 0u) {
            const JSValue fn = JS_ReadObject(ctx, bc_ptr, bc_sz, JS_READ_OBJ_BYTECODE);
            if (!JS_IsException(fn)) {
                const JSValue r = JS_EvalFunction(ctx, fn);
                ran = !JS_IsException(r);
                JS_FreeValue(ctx, r);
            }
            if (!ran && JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
        }
        if (!ran) {
            const JSValue fn = JS_Eval(ctx, kBootstrapGlobalsSrc, sizeof(kBootstrapGlobalsSrc) - 1u,
                                       "<inlay-web>", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
            if (!JS_IsException(fn)) {
                publish_shared_bc(g_shared_globals_bc, ctx, fn);
                const JSValue r = JS_EvalFunction(ctx, fn);
                JS_FreeValue(ctx, r);
            }
        }
        const JSAtom host_atom = JS_NewAtom(ctx, "__inlay_valid_host");
        JS_DeleteProperty(ctx, global, host_atom, 0);
        JS_FreeAtom(ctx, host_atom);
    }
    const JSValue out = JS_GetPropertyStr(ctx, global, kLazyWebGlobals[magic]);
    JS_FreeValue(ctx, global);
    return out;
}

static JSValue js_inlay_lazy_web_set(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    if (magic < 0 || magic >= 6) return JS_UNDEFINED;
    const JSValue global = JS_GetGlobalObject(ctx);
    const JSAtom a = JS_NewAtom(ctx, kLazyWebGlobals[magic]);
    JS_DeleteProperty(ctx, global, a, 0);
    JS_DefinePropertyValue(ctx, global, a, argc >= 1 ? JS_DupValue(ctx, argv[0]) : JS_UNDEFINED, JS_PROP_C_W_E);
    JS_FreeAtom(ctx, a);
    JS_FreeValue(ctx, global);
    return JS_UNDEFINED;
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
    auto* vpool = static_cast<VNodePool*>(SDL_calloc(1u, sizeof(VNodePool)));
    if (!vpool) {
        if (out_err) *out_err = "Unable to allocate VNode pool";
        return false;
    }
    vpool->free_head = INLAY_UI_NONE;
    uint32_t init_vnodes = s->tree.node_capacity > 64u ? s->tree.node_capacity : 64u;
    if (init_vnodes > 16384u) init_vnodes = 16384u;
    vpool->items = static_cast<NativeVNode*>(SDL_malloc(size_t(init_vnodes) * sizeof(NativeVNode)));
    if (vpool->items) vpool->cap = init_vnodes;
    stg->vnode_class_id = 0u;
    JS_NewClassID(s->runtime, &stg->vnode_class_id);
    vpool->class_id = stg->vnode_class_id;
    static constexpr JSClassDef kVNodeClassDef = {
        "InlayVNode",
        vnode_finalizer,
        vnode_gc_mark,
        nullptr,
        nullptr,
    };
    JS_NewClass(s->runtime, stg->vnode_class_id, &kVNodeClassDef);
    JS_SetRuntimeOpaque(s->runtime, vpool);
    JS_AddRuntimeFinalizer(s->runtime, vnode_pool_runtime_finalizer, vpool);

    stg->atom_memo_key = JS_NewAtom(s->js, "__memoKey");
    stg->atom_memo_rev = JS_NewAtom(s->js, "__memoRev");
    stg->atom_eb_key = JS_NewAtom(s->js, "__ebKey");
    stg->atom_sig_tag = JS_NewAtom(s->js, "__inlay_sig");
    stg->atoms.tag = JS_NewAtom(s->js, "tag");
    stg->atoms.props = JS_NewAtom(s->js, "props");
    stg->atoms.children = JS_NewAtom(s->js, "children");
    stg->atoms.length = JS_NewAtom(s->js, "length");
    stg->atoms.id = JS_NewAtom(s->js, "id");
    stg->atoms.key = JS_NewAtom(s->js, "key");
    stg->atoms.text = JS_NewAtom(s->js, "text");
    stg->atoms.cls = JS_NewAtom(s->js, "cls");
    stg->atoms.className = JS_NewAtom(s->js, "className");
    stg->atoms.width = JS_NewAtom(s->js, "width");
    stg->atoms.height = JS_NewAtom(s->js, "height");
    stg->atoms.color = JS_NewAtom(s->js, "color");
    stg->atoms.bg = JS_NewAtom(s->js, "bg");
    stg->atoms.background = JS_NewAtom(s->js, "background");
    stg->atoms.fontSize = JS_NewAtom(s->js, "fontSize");
    stg->atoms.gap = JS_NewAtom(s->js, "gap");
    stg->atoms.padding = JS_NewAtom(s->js, "padding");
    stg->atoms.axis = JS_NewAtom(s->js, "axis");
    stg->atoms.onClick = JS_NewAtom(s->js, "onClick");
    stg->atoms.opacity = JS_NewAtom(s->js, "opacity");
    stg->atoms.radius = JS_NewAtom(s->js, "radius");
    stg->atoms.disabled = JS_NewAtom(s->js, "disabled");
    stg->atoms.wrap = JS_NewAtom(s->js, "wrap");
    stg->atoms.actions = JS_NewAtom(s->js, "actions");

    stg->vnode_proto = JS_NewObject(s->js);
    {
        static const JSCFunctionListEntry kVNodeProtoFuncs[] = {
            JS_CGETSET_DEF("tag", vnode_get_tag, vnode_set_tag),
            JS_CGETSET_DEF("props", vnode_get_props, vnode_set_props),
            JS_CGETSET_DEF("children", vnode_get_children, vnode_set_children),
        };
        JS_SetPropertyFunctionList(s->js, stg->vnode_proto, kVNodeProtoFuncs, 3);
        JS_SetClassProto(s->js, stg->vnode_class_id, JS_DupValue(s->js, stg->vnode_proto));
    }

    stg->val_switch = JS_NewStringLen(s->js, "switch", 6u);
    stg->val_toggle = JS_NewStringLen(s->js, "toggle", 6u);
    stg->val_text = JS_NewStringLen(s->js, "text", 4u);
    stg->val_box = JS_NewStringLen(s->js, "box", 3u);
    stg->val_row = JS_NewStringLen(s->js, "row", 3u);
    stg->val_col = JS_NewStringLen(s->js, "col", 3u);
    stg->val_scroll = JS_NewStringLen(s->js, "scroll", 6u);
    stg->val_button = JS_NewStringLen(s->js, "button", 6u);
    stg->val_span = JS_NewStringLen(s->js, "span", 4u);
    stg->val_card = JS_NewStringLen(s->js, "card", 4u);
    stg->val_h_slow = JS_UNDEFINED;
    stg->active_eb_depth = 0u;
    stg->globals_installed = false;
    stg->memo_used = false;
    stg->eb_used = false;
    stg->has_hot_js_vals = true;

    const JSValue global = JS_GetGlobalObject(s->js);
    inlay_ui_install_host_globals(s, global);
    JS_SetPropertyStr(s->js, global, "__inlay_eb_push",
                      JS_NewCFunction(s->js, js_inlay_eb_push, "__inlay_eb_push", 0));
    JS_SetPropertyStr(s->js, global, "__inlay_eb_pop",
                      JS_NewCFunction(s->js, js_inlay_eb_pop, "__inlay_eb_pop", 0));
    JS_SetPropertyStr(s->js, global, "__inlay_memo_mark",
                      JS_NewCFunction(s->js, js_inlay_memo_mark, "__inlay_memo_mark", 0));
    JS_SetPropertyStr(s->js, global, "__inlay_vnode_clean",
                      JS_NewCFunction(s->js, js_inlay_vnode_clean, "__inlay_vnode_clean", 1));
    for (int i = 0; i < 6; ++i) {
        const JSAtom a = JS_NewAtom(s->js, kLazyWebGlobals[i]);
        const JSValue getter = JS_NewCFunctionMagic(s->js, js_inlay_lazy_web_get, kLazyWebGlobals[i], 0, JS_CFUNC_generic_magic, i);
        const JSValue setter = JS_NewCFunctionMagic(s->js, js_inlay_lazy_web_set, kLazyWebGlobals[i], 1, JS_CFUNC_generic_magic, i);
        JS_DefinePropertyGetSet(s->js, global, a, getter, setter, JS_PROP_CONFIGURABLE);
        JS_FreeAtom(s->js, a);
    }
    JS_FreeValue(s->js, global);

    static constexpr char bootstrap[] =
        "globalThis.__frag=Symbol('frag');"
        "globalThis.__inlay_hm=Object.create(null);globalThis.__inlay_eb_map=Object.create(null);"
        "const hmrState=Object.create(null);"
        "Object.defineProperty(globalThis,'__inlay_hmr_state',{value:hmrState});"
        "globalThis.__inlay_hmr_seed=null;"
        "globalThis.__inlay_anon=new WeakMap();globalThis.__inlay_anon_id=0;"
        "globalThis.__inlay_stk=[];globalThis.__inlay_has_hm=false;"
        "globalThis.__inlay_seen=Object.create(null);globalThis.__inlay_fx=[];globalThis.__inlay_dirty=false;globalThis.__inlay_fx_err=null;"
        "globalThis.__inlay_begin=()=>{globalThis.__inlay_dirty=false;globalThis.__inlay_seen=Object.create(null);"
        "globalThis.__inlay_stk=[{k:'__root',i:0,c:0,eb:'',ctx:null,ctxSrc:null}];"
        "globalThis.__inlay_seen.__root=globalThis.__inlay_visit=1;};"
        "globalThis.__inlay_take_fx_err=()=>{const e=globalThis.__inlay_fx_err;globalThis.__inlay_fx_err=null;return e;};"
        "globalThis.__inlay_commit_unmount=()=>{const cls=[];if(globalThis.__inlay_has_hm){const hm=globalThis.__inlay_hm,seen=globalThis.__inlay_seen;"
        "let any=false;for(const k in hm){if(!seen[k]){const a=hm[k];for(let j=0;j<a.length;++j){"
        "const sl=a[j];if(sl&&sl.__fx){sl.unmounted=true;sl.queued=false;if(typeof sl.cl==='function'){cls.push(sl.cl);sl.cl=undefined;}}}delete hm[k];delete hmrState[k];delete globalThis.__inlay_eb_map[k];}else any=true;}"
        "globalThis.__inlay_has_hm=any;}"
        "if(globalThis.__inlay_route&&!globalThis.__inlay_seen[globalThis.__inlay_route.key])globalThis.__inlay_route=null;"
        "for(let j=0;j<cls.length;++j){try{cls[j]();}catch(e){if(!globalThis.__inlay_fx_err)globalThis.__inlay_fx_err={e};}}"
        "return globalThis.__inlay_fx.length>0;};"
        "globalThis.__inlay_flush_effects=()=>{const fx=globalThis.__inlay_fx;if(!fx.length)return;"
        "globalThis.__inlay_fx=[];for(let j=0;j<fx.length;++j)fx[j].queued=false;"
        "for(let j=0;j<fx.length;++j){const r=fx[j];if(r.unmounted)continue;"
        "const prevCl=r.cl;r.cl=undefined;"
        "if(typeof prevCl==='function'){try{prevCl();}catch(e){if(!globalThis.__inlay_fx_err)globalThis.__inlay_fx_err={e};}}"
        "try{const cl=r.fn();r.cl=typeof cl==='function'?cl:undefined;}catch(e){if(!globalThis.__inlay_fx_err)globalThis.__inlay_fx_err={e};}}};"
        "globalThis.__inlay_commit=()=>{globalThis.__inlay_commit_unmount();globalThis.__inlay_flush_effects();const er=globalThis.__inlay_take_fx_err();if(er)throw er.e;};"
        "globalThis.__inlay_resolve=function resolve(v){"
        "if(v===null||v===undefined||typeof v!=='object')return v;"
        "if(Array.isArray(v)){if(v.__resolved)return v;if(v.length>262144)throw new RangeError('UI children array exceeds limit');let chg=false;"
        "for(let i=0;i<v.length;++i){const r=resolve(v[i]);if(r!==v[i]){if(!chg){v=v.slice();chg=true;}v[i]=r;}}return v;}"
        "if(typeof v.__fn==='function'){const tag=v.__fn,stk=globalThis.__inlay_stk,"
        "pf=stk.length?stk[stk.length-1]:{k:'__root',i:0,c:0,eb:'',ctx:null,ctxSrc:null};"
        "let nm=tag.name;if(!nm){nm=globalThis.__inlay_anon.get(tag);if(!nm){nm='Anon'+(++globalThis.__inlay_anon_id);globalThis.__inlay_anon.set(tag,nm);}}"
        "const sk=pf.k+'/'+(v.key!==undefined?(nm+'#'+String(v.key)):(nm+'@'+(pf.c++)));"
        "globalThis.__inlay_seen[sk]=++globalThis.__inlay_visit;"
        "stk.push({k:sk,i:0,c:0,memo:pf.memo,eb:pf.eb||'',ctx:pf.ctx||null,ctxSrc:pf.ctxSrc||null});"
        "try{return resolve(tag(v.props));}finally{stk.pop();}}"
        "const stk=globalThis.__inlay_stk,pf=stk.length?stk[stk.length-1]:null;"
        "const pEb=pf&&pf.eb?pf.eb:'';"
        "if(!pEb&&globalThis.__inlay_vnode_clean(v))return v;"
        "const eb=pEb&&typeof v.tag==='string'?pEb:'';"
        "const needEb=!!(eb&&!Object.hasOwn(v,'__ebKey'));"
        "const cp=(pr2,ch2,res)=>{const o={tag:v.tag,props:pr2,children:ch2};"
        "if(v.key!==undefined)o.key=v.key;"
        "if(eb)Object.defineProperty(o,'__ebKey',{value:eb,configurable:true});"
        "else if(Object.hasOwn(v,'__ebKey'))Object.defineProperty(o,'__ebKey',{value:v.__ebKey,configurable:true});"
        "if(Object.hasOwn(v,'__memoKey')){Object.defineProperty(o,'__memoKey',{value:v.__memoKey,configurable:true});"
        "Object.defineProperty(o,'__memoRev',{value:v.__memoRev,configurable:true});}"
        "if(res)Object.defineProperty(o,'__resolved',{value:true,configurable:true});return o;};"
        "if(v.__resolved)return needEb?cp(v.props,v.children,true):v;"
        "const pr=v.props;let npr=pr;if(pr&&typeof pr==='object'&&pr.actions&&typeof pr.actions==='object'){const ra=resolve(pr.actions);if(ra!==pr.actions)npr=Object.assign({},pr,{actions:ra});}"
        "const ch=v.children;let nch=ch;if(ch!==undefined&&ch!==null&&typeof ch==='object')nch=resolve(ch);"
        "if(npr!==pr||nch!==ch||needEb)return cp(npr,nch,false);"
        "return v;};"
        "globalThis.__inlay_h_js=(tag,props,...children)=>{"
        "if(tag===globalThis.__frag)return children;"
        "if(tag===Math)tag='math';"
        "if(typeof tag==='function'){"
        "if(tag.__ui)return tag(props||{},...children);"
        "const mp=children.length||!(props&&'children'in props)?Object.assign({},props,{children}):Object.assign({},props);"
        "const key=props&&props.key!==undefined&&props.key!==null?props.key:undefined;"
        "return{__fn:tag,props:mp,key};}"
        "return{tag:tag==='switch'?'toggle':tag,props:props||{},children};};"
        "globalThis.h=globalThis.__inlay_h_js;globalThis.__jsx=globalThis.__inlay_h_js;"
        "(()=>{"
        "const isP=p=>!!(p&&typeof p==='object'&&!Array.isArray(p)&&typeof p.tag!=='string'&&typeof p.__fn!=='function'),"
        "mk=f=>{f.__ui=true;return f;},"
        "m=t=>mk((p,...c)=>isP(p)?h(t,p,...c):((p===undefined||p===null)&&!c.length?h(t,{}):h(t,{},p,...c))),"
        "x=(t,k='text')=>mk((p,...c)=>typeof p==='string'?h(t,{[k]:p},...c):m(t)(p,...c));"
        "const xk={text:'text',button:'text',badge:'text',math:'text',diagram:'text',slot:'name',portal:'name',"
        "doc:'markdown',codeEditor:'buffer',terminal:'ansi',treeItem:'label',avatar:'name',toast:'description',"
        "accordion:'title',icon:'name',svg:'path',kbd:'text',span:'text',link:'text'};"
        "const ma={switch:'toggle',dropdownMenu:'menu',dialog:'modal',canvasLine:'canvas-line',"
        "canvasPolyline:'canvas-polyline',canvasArea:'canvas-area',canvasBezier:'canvas-bezier',"
        "canvasPath:'canvas-path',canvasPolygon:'canvas-polygon',canvasRing:'canvas-ring',"
        "canvasRect:'canvas-rect',canvasCircle:'canvas-circle',canvasText:'canvas-text',canvasIcon:'canvas-icon'};"
        "const md={"
#define INLAY_FACTORY_Factory(wire) "'" wire "':1,"
#define INLAY_FACTORY_Other(wire)
#define INLAY_TAG(name, wire, kind, defaults, factory) INLAY_FACTORY_##factory(wire)
#define INLAY_CHOICE(name, wire, kind, handler) INLAY_FACTORY_Factory(#wire)
#define INLAY_RAW(wire, target)
#define INLAY_EXTRA(name, target)
        INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)
#undef INLAY_FACTORY_Factory
#undef INLAY_FACTORY_Other
#undef INLAY_TAG
#undef INLAY_CHOICE
#undef INLAY_RAW
#undef INLAY_EXTRA
        "};"
        "const G=globalThis;"
        "let cvCache=null;"
        "const getCv=()=>{if(cvCache)return cvCache;const cv=m('canvas');"
        "cv.Line='canvas-line';cv.Polyline='canvas-polyline';cv.Area='canvas-area';"
        "cv.Bezier='canvas-bezier';cv.Path='canvas-path';cv.Polygon='canvas-polygon';"
        "cv.Ring='canvas-ring';cv.Rect='canvas-rect';cv.Circle='canvas-circle';"
        "cv.Text='canvas-text';cv.Icon='canvas-icon';"
        "cv.line=G.ui.canvasLine;cv.polyline=G.ui.canvasPolyline;cv.area=G.ui.canvasArea;"
        "cv.bezier=G.ui.canvasBezier;cv.path=G.ui.canvasPath;cv.polygon=G.ui.canvasPolygon;"
        "cv.ring=G.ui.canvasRing;cv.rect=G.ui.canvasRect;cv.circle=G.ui.canvasCircle;"
        "cv.text=G.ui.canvasText;cv.icon=G.ui.canvasIcon;cvCache=cv;return cv;};"
        "const uiTarget={h:G.h,fragment:(...c)=>c};"
        "G.ui=new Proxy(uiTarget,{get(t,k,r){"
        "if(k in t)return t[k];"
        "if(typeof k!=='string')return Reflect.get(t,k,r);"
        "if(k==='canvas')return getCv();"
        "if(k in xk){const f=x(k,xk[k]);t[k]=f;return f;}"
        "if(k in ma){const f=m(ma[k]);t[k]=f;return f;}"
        "if(k in md){const f=m(k);t[k]=f;return f;}"
        "return undefined;}});"
        "Object.defineProperty(G,'Canvas',{configurable:true,enumerable:true,get:getCv,set(v){Object.defineProperty(G,'Canvas',{value:v,writable:true,configurable:true,enumerable:true});}});"
#define INLAY_TAG(name, wire, kind, defaults, factory) "G." #name "='" wire "';"
#define INLAY_CHOICE(name, wire, kind, handler) "G." #name "='" #wire "';"
#define INLAY_EXTRA(name, target) "G." #name "=G." #target ";"
#define INLAY_RAW(wire, target)
        INLAY_BUILTIN_TAGS(INLAY_TAG, INLAY_CHOICE, INLAY_RAW, INLAY_EXTRA)
#undef INLAY_TAG
#undef INLAY_CHOICE
#undef INLAY_EXTRA
#undef INLAY_RAW
        "G.Fragment=G.__frag;"
        "const slot=()=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:{k:'__root',i:0,c:0,eb:'',ctx:null};"
        "if(f.i===0&&G.__inlay_collect)G.__inlay_collect.push(f.k);"
        "const hm=G.__inlay_hm;let a=hm[f.k];if(!a){a=hm[f.k]=[];G.__inlay_has_hm=true;}return[a,f.i++];};"
        "const same=(a,b)=>{if(!a||!b||a.length!==b.length)return false;"
        "for(let j=0;j<a.length;++j)if(!Object.is(a[j],b[j]))return false;return true;};"
        "G.useState=init=>{const[a,i]=slot();"
        "const frame=G.__inlay_stk[G.__inlay_stk.length-1],owner=frame&&frame.memo,k=frame?frame.k:'__root';"
        "let saved=hmrState[k];if(!saved)saved=hmrState[k]=Object.create(null);"
        "if(i>=a.length){const seed=G.__inlay_hmr_seed&&G.__inlay_hmr_seed[k];"
        "saved[i]=a[i]=seed&&i in seed?seed[i]:(typeof init==='function'?init():init);}"
        "return[a[i],v=>{const n=typeof v==='function'?v(a[i]):v;"
        "if(!Object.is(a[i],n)){G.__inlay_trace_write(k,i);saved[i]=a[i]=n;for(let m=owner;m;m=m.parent)m.dirty=true;G.__inlay_dirty=true;}}];};"
        "G.useReducer=(reducer,initArg,init)=>{const[a,i]=slot();"
        "const frame=G.__inlay_stk[G.__inlay_stk.length-1],owner=frame&&frame.memo,k=frame?frame.k:'__root';"
        "let saved=hmrState[k];if(!saved)saved=hmrState[k]=Object.create(null);"
        "if(i>=a.length){const seed=G.__inlay_hmr_seed&&G.__inlay_hmr_seed[k];"
        "const st=seed&&i in seed?seed[i]:(typeof init==='function'?init(initArg):initArg);"
        "saved[i]=st;const cell={s:st,r:reducer,d:null};"
        "cell.d=act=>{const n=cell.r(cell.s,act);if(!Object.is(cell.s,n)){G.__inlay_trace_write(k,i);saved[i]=cell.s=n;for(let m=owner;m;m=m.parent)m.dirty=true;G.__inlay_dirty=true;}};"
        "a[i]=cell;}else{a[i].r=reducer;}return[a[i].s,a[i].d];};"
        "G.useRef=init=>{const[a,i]=slot();if(i>=a.length)a[i]={current:init};return a[i];};"
        "G.useMemo=(fn,deps)=>{const[a,i]=slot();"
        "if(i>=a.length||!deps||!same(a[i].d,deps))a[i]={v:fn(),d:deps?deps.slice():null};return a[i].v;};"
        "G.useCallback=(fn,deps)=>G.useMemo(()=>fn,deps);"
        "G.useEffect=(fn,deps)=>{const[a,i]=slot();"
        "if(i>=a.length){const r={__fx:1,d:deps?deps.slice():null,fn,cl:undefined,queued:true,unmounted:false};a[i]=r;G.__inlay_fx.push(r);}"
        "else if(!deps||!same(a[i].d,deps)){a[i].d=deps?deps.slice():null;a[i].fn=fn;a[i].unmounted=false;if(!a[i].queued){a[i].queued=true;G.__inlay_fx.push(a[i]);}}};"
        "let nextCtxId=1;"
        "G.provideContext=(ctx,value)=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:null;"
        "if(!f||!ctx||!ctx.__ctxId)return;"
        "if(!f.ctxOwn){f.ctx=Object.create(f.ctx||null);f.ctxSrc=Object.create(f.ctxSrc||null);f.ctxOwn=true;}"
        "f.ctx[ctx.__ctxId]=value;f.ctxSrc[ctx.__ctxId]=f.memo||null;};"
        "G.useContext=ctx=>{const stk=G.__inlay_stk,f=stk.length?stk[stk.length-1]:null;"
        "if(!ctx||!ctx.__ctxId)return undefined;"
        "const v=(f&&f.ctx&&(ctx.__ctxId in f.ctx))?f.ctx[ctx.__ctxId]:ctx.defaultValue;"
        "const src=(f&&f.ctxSrc&&(ctx.__ctxId in f.ctxSrc))?f.ctxSrc[ctx.__ctxId]:null;"
        "for(let m=f&&f.memo;m&&m!==src;m=m.parent){if(!m.ctxs)m.ctxs=[];m.ctxs.push({c:ctx,v});}"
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
        R"ROUTER(
        (() => {
            const G = globalThis;
            const pageContext = G.createContext(null);
            function location(input, base) {
                if (typeof input !== 'string' || !input || /[\u0000-\u0020\\]/.test(input) || input.startsWith('//')) return null;
                try {
                    const relative = !/^(?:[/?#]|[A-Za-z][A-Za-z0-9+.-]*:)/.test(input);
                    const baseHref = relative ? base.split(/[?#]/,1)[0].replace(/\/?$/, '/') : base;
                    const url = new URL(input, 'https://inlay.local' + baseHref);
                    if (url.username || url.password) return null;
                    let path = url.pathname;
                    if (/^[A-Za-z][A-Za-z0-9+.-]*:/.test(input) && !/^https?:$/.test(url.protocol)) {
                        if (!/^[A-Za-z][A-Za-z0-9+.-]*:\/\//.test(input)) return null;
                        if (url.hostname) path = '/' + url.hostname + '/' + path;
                    }
                    const encoded = [], segments = [];
                    for (const part of path.split('/')) {
                        if (!part) continue;
                        const value = decodeURIComponent(part);
                        if (value === '.') continue;
                        if (value === '..') { encoded.pop(); segments.pop(); continue; }
                        if (/[\u0000-\u001f\u007f]/.test(value)) return null;
                        encoded.push(encodeURIComponent(value));
                        segments.push(value);
                    }
                    decodeURIComponent(url.search);
                    decodeURIComponent(url.hash);
                    const pathname = '/' + encoded.join('/');
                    return {href: pathname + url.search + url.hash, pathname, query: url.searchParams, hash: url.hash, segments};
                } catch (_) { return null; }
            }
            const childList = value => Array.isArray(value) ? value.flat(Infinity) : [value];
            function routes(children, parent, table) {
                for (const node of childList(children)) {
                    if (!node || node.__fn !== G.Route) continue;
                    const p = node.props, pattern = p.path;
                    if (typeof pattern !== 'string') throw TypeError('Route requires a path');
                    const parts = pattern.split('/').filter(Boolean);
                    const tokens = parent && !pattern.startsWith('/') ? parent.tokens.concat(parts) : parts;
                    const views = [], nested = [];
                    for (const child of childList(p.children)) {
                        if (child && child.__fn === G.Route) nested.push(child);
                        else if (child != null && child !== false) views.push(child);
                    }
                    if (tokens.some((token, i) => token === '*' && i !== tokens.length - 1))
                        throw TypeError('A wildcard must end its route');
                    const route = {tokens, props:p, views, parent, depth:parent ? parent.depth + 1 : 0, ranks:tokens.map(t => t === '*' ? 0 : t.startsWith(':') ? 1 : 2)};
                    table.push(route);
                    routes(nested, route, table);
                }
            }
            function rank(a, b) {
                const n = Math.min(a.ranks.length, b.ranks.length);
                for (let i = 0; i < n; ++i) if (a.ranks[i] !== b.ranks[i]) return b.ranks[i] - a.ranks[i];
                if (a.ranks.length !== b.ranks.length) {
                    if (a.ranks[n] === 0) return 1;
                    if (b.ranks[n] === 0) return -1;
                    return b.ranks.length - a.ranks.length;
                }
                return b.depth - a.depth;
            }
            function match(table, loc) {
                for (const route of table) {
                    const parts = loc.segments, tokens = route.tokens, params = Object.create(null);
                    const wildcard = tokens[tokens.length - 1] === '*';
                    if (wildcard ? parts.length < tokens.length - 1 : parts.length !== tokens.length) continue;
                    let i = 0;
                    for (; i < tokens.length; ++i) {
                        const token = tokens[i];
                        if (token === '*') params['*'] = parts.slice(i).join('/');
                        else if (token[0] === ':') params[token.slice(1)] = parts[i];
                        else if (token !== parts[i]) break;
                    }
                    if (i === tokens.length) return {route, params, location:loc};
                }
                return null;
            }
            function permitted(table, target, base) {
                const seen = new Set();
                // A guard may compute a new URL each time. Bound the redirect chain as well as cycles.
                for (let redirects = 0; redirects <= 16; ++redirects) {
                    const loc = location(target, base);
                    if (!loc || seen.has(loc.href)) return null;
                    seen.add(loc.href);
                    const found = match(table, loc);
                    if (!found) return null;
                    const chain = [];
                    for (let route = found.route; route; route = route.parent) chain.push(route);
                    let redirect;
                    for (let i = chain.length - 1; i >= 0; --i) {
                        const guard = chain[i].props.guard;
                        if (!guard) continue;
                        const answer = guard({location:loc, params:found.params});
                        if (answer === false) return null;
                        if (typeof answer === 'string') { redirect = answer; break; }
                        if (answer !== true && answer !== undefined) throw TypeError('Invalid route guard result');
                    }
                    if (redirect === undefined) return found;
                    base = loc.href; target = redirect;
                }
                return null;
            }
            G.Route = function Route() { throw TypeError('Route must be a child of Router or Route'); };
            G.useRouter = () => {
                const page = G.useContext(pageContext);
                if (!page) throw TypeError('useRouter requires Router');
                return page.router;
            };
            G.useParams = () => G.useRouter().params;
            G.Outlet = function Outlet() { return G.useContext(pageContext)?.outlet || null; };
            function RoutePage(p) {
                const r = p.route, outlet = p.outlet;
                G.provideContext(pageContext, {router:p.router, outlet});
                const props = {params:p.router.params, location:p.router.location, outlet, children:outlet};
                if (r.props.component) return G.h(r.props.component, props);
                if (r.props.render) return r.props.render(props);
                if (r.props.element !== undefined && r.props.element !== null) return r.props.element;
                return r.views.length ? r.views : outlet;
            }
            function RouteLink(p) {
                const {to, replace, onClick, children, ...native} = p;
                const router = G.useRouter();
                return G.h('link', {...native, onClick() {
                    if (typeof onClick === 'function') onClick(to);
                    else if (typeof onClick === 'string') G.action(onClick,to);
                    return (replace ? router.replace : router.push)(to, p.id);
                }}, ...childList(children));
            }
            const nativeLink = G.ui.link;
            G.Link = (p,...children) => !p || p.to === undefined ? G.h('link',p,...children) : G.h(RouteLink,p,...children);
            G.Link.__ui = true;
            G.ui.link = (p,...children) => p && p.to !== undefined ? G.h(RouteLink,p,...children) : nativeLink(p,...children);
            G.Router = function Router(p) {
                const table = [];
                routes(p.children, null, table);
                table.sort(rank);
                let [history, save] = G.useState(() => {
                    const initial = location(p.initialPath || '/', '/');
                    return {entries:initial ? [{href:initial.href,focus:0}] : [], at:0};
                });
                const owner = G.useRef(null);
                const key = G.__inlay_stk[G.__inlay_stk.length - 1].k;
                if (G.__inlay_route && G.__inlay_route.key !== key && G.__inlay_seen[G.__inlay_route.key])
                    throw TypeError('Only one Router may be mounted per surface');
                if (!owner.current) {
                    owner.current = {key};
                    const saved = history.entries[history.at];
                    if (saved) {
                        const allowed = permitted(table, saved.href, '/');
                        if (!allowed || allowed.location.href !== saved.href) {
                            const entries = history.entries.slice();
                            if (allowed) entries[history.at] = {href:allowed.location.href,focus:0};
                            history = allowed ? {entries,at:history.at} : {entries:[],at:0};
                            save(history);
                        }
                    }
                }
                const handle = owner.current;
                handle.history = history;
                G.__inlay_route = handle;
                const entry = history.entries[history.at];
                const loc = entry && location(entry.href, '/');
                const current = loc && match(table, loc);
                function navigate(target, kind, origin, delta) {
                    if (G.__inlay_route !== handle) return false;
                    const old = handle.history, from = old.entries[old.at];
                    const at = kind === 'traverse' ? old.at + delta : kind === 'push' && from ? old.at + 1 : old.at;
                    if (kind === 'traverse' && (!delta || !old.entries[at])) return false;
                    const resolved = permitted(table, kind === 'traverse' ? old.entries[at].href : target, from ? from.href : '/');
                    if (!resolved) return false;
                    const href = resolved.location.href;
                    if (kind !== 'traverse' && from?.href === href) return true;
                    const entries = kind === 'push' ? old.entries.slice(0,at) : old.entries.slice();
                    if (from && old.at !== at) entries[old.at] = {href:from.href,focus:typeof origin === 'string' || typeof origin === 'number' ? origin : G.__inlay_focused_id()};
                    const was = entries[at];
                    entries[at] = {href,focus:kind === 'traverse' && was.href === href ? was.focus : 0};
                    if (!handle.published && from) G.__inlay_route_changed(from.href, old.at, 0);
                    handle.published = true;
                    handle.history = {entries,at};
                    save(handle.history);
                    G.__inlay_route_changed(href, at, kind === 'push' ? 1 : kind === 'traverse' ? 2 : 0);
                    return true;
                }
                handle.push = (to, origin) => navigate(to, 'push', origin, 0);
                handle.replace = (to, origin) => navigate(to, 'replace', origin, 0);
                handle.go = delta => Number.isInteger(delta) && navigate(null, 'traverse', null, delta);
                const router = {
                    location:loc || location(p.initialPath || '/', '/') || location('/', '/'), params:current?.params || Object.create(null), index:history.at,
                    canGoBack:history.at > 0, canGoForward:history.at + 1 < history.entries.length,
                    push:(to, origin) => handle.push(to, origin), replace:to => handle.replace(to), back:() => handle.go(-1), forward:() => handle.go(1)
                };
                G.useBackHandler(router.back);
                G.useEffect(() => {
                    if (!current) return;
                    const focus = entry.focus || current.route.props.focus;
                    if (focus) G.focusElement(focus);
                    if (!handle.published) {
                        handle.published = true;
                        G.__inlay_route_changed(loc.href, history.at, 0);
                    }
                }, [entry?.href,history.at]);
                G.provideContext(pageContext, {router, outlet:null});
                if (!current) return p.fallback || null;
                let page = null;
                for (let r = current.route; r; r = r.parent) {
                    if (r === current.route || r.props.layout)
                        page = G.h(RoutePage, {key:r.tokens.join('/'), route:r, router, outlet:page});
                }
                return G.h('navigationStack', {id:p.id, width:p.width, height:p.height, cls:p.cls,
                    title:current.route.props.title || '', routeDepth:history.at, showBack:router.canGoBack,
                    onBack:router.back}, page);
            };
        })();
        )ROUTER"
        R"JS(
        (() => {
            const G = globalThis;
            // These helpers must run on each render that visits a memoized component.
            for (const name of [
                'getSafeArea', 'useSafeArea', 'getKeyboardInset', 'useKeyboardInset', 'useBackHandler',
                'getSystemPreferences', 'useSystemPreferences', 'getLocale', 'useLocale',
                'getLayoutDirection', 'useLayoutDirection', 'getTextScale', 'useTextScale',
                't', 'formatNumber', 'formatDate'
            ]) {
                const helper = G[name];
                G[name] = (...args) => {
                    const stack = G.__inlay_stk;
                    const frame = stack[stack.length - 1];
                    for (let m = frame && frame.memo; m; m = m.parent) m.usesMobileHooks = true;
                    return helper(...args);
                };
            }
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
                G.__inlay_memo_mark();
                function Memo(props) {
                    const ref = G.useRef(null);
                    const cache = ref.current || (ref.current = {id: nextMemoKey++, rev: 0});
                    const stack = G.__inlay_stk, frame = stack[stack.length - 1];
                    const collect = G.__inlay_collect;
                    cache.parent = frame.memo;
                    const ctxMatch = !cache.ctxs || cache.ctxs.every(e => Object.is(readCtxVal(frame.ctx, e.c), e.v));
                    if (cache.component === component && !cache.dirty && !cache.usesMobileHooks && !cache.readsSignals &&
                        ctxMatch && equal(cache.props, props)) {
                        for (const key of cache.scopes) {
                            G.__inlay_seen[key] = ++G.__inlay_visit;
                            if (collect) collect.push(key);
                        }
                        if (cache.ctxs) {
                            for (const e of cache.ctxs) {
                                const src = (frame.ctxSrc && (e.c.__ctxId in frame.ctxSrc)) ? frame.ctxSrc[e.c.__ctxId] : null;
                                for (let m = cache.parent; m && m !== src; m = m.parent) {
                                    if (!m.ctxs) m.ctxs = [];
                                    m.ctxs.push(e);
                                }
                            }
                        }
                        return cache.tree;
                    }
                    cache.component = null;
                    cache.dirty = false;
                    cache.ctxs = null;
                    cache.usesMobileHooks = false;
                    cache.readsSignals = false;
                    frame.memo = cache;
                    const scopes = [];
                    G.__inlay_collect = scopes;
                    try {
                        cache.tree = G.__inlay_resolve(G.h(component, props));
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
                    if (cache.tree && typeof cache.tree === 'object') {
                        if (!Array.isArray(cache.tree) && typeof cache.tree.tag === 'string') {
                            const t = cache.tree;
                            const clone = {tag: t.tag, props: t.props, children: t.children};
                            if (t.key !== undefined) clone.key = t.key;
                            if (Object.hasOwn(t, '__ebKey')) Object.defineProperty(clone, '__ebKey', {value: t.__ebKey, configurable: true});
                            Object.defineProperty(clone, '__memoKey', {value: cache.id, configurable: true});
                            Object.defineProperty(clone, '__memoRev', {value: cache.rev, configurable: true});
                            Object.defineProperty(clone, '__resolved', {value: true, configurable: true});
                            cache.tree = clone;
                        } else if (Array.isArray(cache.tree)) {
                            const arr = cache.tree.slice();
                            Object.defineProperty(arr, '__resolved', {value: true, configurable: true});
                            cache.tree = arr;
                        } else if (Object.isExtensible(cache.tree)) {
                            Object.defineProperty(cache.tree, '__resolved', {value: true, configurable: true});
                        }
                    }
                    return cache.tree;
                }
                Object.defineProperty(Memo, 'name', {value: 'memo(' + component.name + ')'});
                return Memo;
            };
            function Content(p) {
                const stk = G.__inlay_stk;
                if (stk.length) stk[stk.length - 1].eb = p.ebKey;
                G.__inlay_eb_push();
                try {
                    const raw = typeof p.render === 'function'
                        ? p.render()
                        : (typeof p.children === 'function'
                            ? p.children()
                            : (Array.isArray(p.children) && p.children.length === 1 && typeof p.children[0] === 'function'
                                ? p.children[0]()
                                : p.children));
                    const out = G.__inlay_resolve(raw);
                    if (out && typeof out === 'object' && Object.isExtensible(out) && !Object.hasOwn(out, '__resolved')) {
                        Object.defineProperty(out, '__resolved', {value: true, configurable: true});
                    }
                    return out;
                } finally {
                    G.__inlay_eb_pop();
                }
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
                        return G.__inlay_resolve(G.h(Content, {render: p.render, children: p.children, ebKey}));
                    } catch (error) {
                        for (let j = effects; j < G.__inlay_fx.length; ++j) G.__inlay_fx[j].queued = false;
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
            G.ui.errorBoundary = (p, ...c) => G.h(ErrorBoundary, p, ...c);
            G.ui.errorBoundary.__ui = true;
        })();
        )JS";

    bool ran_bc = false;
    const uint8_t* boot_ptr = stg->bootstrap_bc;
    size_t boot_sz = stg->bootstrap_bc_len;
    if (!boot_ptr || boot_sz == 0u) {
        (void)read_shared_bc(g_shared_bootstrap_bc, &boot_ptr, &boot_sz);
    }
    if (boot_ptr && boot_sz > 0u) {
        const JSValue fn = JS_ReadObject(s->js, boot_ptr, boot_sz, JS_READ_OBJ_BYTECODE);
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
        const JSValue fn = JS_Eval(s->js, bootstrap, sizeof(bootstrap) - 1u, "<inlay>",
                                   JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(fn)) {
            publish_shared_bc(g_shared_bootstrap_bc, s->js, fn);
            const JSValue br = JS_EvalFunction(s->js, fn);
            JS_FreeValue(s->js, br);
        }
    }
    if (JS_HasException(s->js)) {
        if (out_err) *out_err = "Unable to initialize script bootstrap";
        return false;
    }
    {
        const JSValue g = JS_GetGlobalObject(s->js);
        stg->val_h_slow = JS_GetPropertyStr(s->js, g, "__inlay_h_js");
        const JSValue fast_h = JS_NewCFunction(s->js, js_inlay_h, "h", 2);
        const JSValue fast_jsxk = JS_NewCFunction(s->js, js_inlay_jsxk, "__jsxk", 2);
        JS_SetPropertyStr(s->js, g, "h", JS_DupValue(s->js, fast_h));
        JS_SetPropertyStr(s->js, g, "__jsx", fast_h);
        JS_SetPropertyStr(s->js, g, "__jsxk", fast_jsxk);
        inlay_ui_register_signals(s, g);
        const JSValue ui_obj = JS_GetPropertyStr(s->js, g, "ui");
        if (JS_IsObject(ui_obj)) {
            JS_SetPropertyStr(s->js, ui_obj, "h", JS_GetPropertyStr(s->js, g, "h"));
        }
        JS_FreeValue(s->js, ui_obj);
        JS_FreeValue(s->js, g);
    }
    return !JS_HasException(s->js);
}

static bool seed_hmr_hooks(InlaySurface* live, InlaySurface* staged) {
    const bool old_timeout = live->timed_out;
    const auto old_deadline = live->deadline;
    live->deadline = staged->deadline;
    const JSValue source_global = JS_GetGlobalObject(live->js);
    const JSValue hooks = JS_GetPropertyStr(live->js, source_global, "__inlay_hmr_state");
    JS_FreeValue(live->js, source_global);
    const JSValue seed = JS_IsObject(hooks)
                             ? inlay_qjs_snapshot_hooks(live->js, staged->js, hooks, live->desc.max_state_bytes)
                             : JS_EXCEPTION;
    JS_FreeValue(live->js, hooks);
    bool ok = !JS_IsException(seed) && !live->timed_out;
    if (JS_HasException(live->js))
        JS_FreeValue(live->js, JS_GetException(live->js));
    live->timed_out = old_timeout;
    live->deadline = old_deadline;
    // The wire reader normally creates ordinary objects. These two private maps
    // intentionally have no prototype: omitted slots must not inherit a seed.
    JSPropertyEnum* components = nullptr;
    uint32_t count = 0;
    JSContext* js = staged->js;
    if (ok)
        ok = JS_SetPrototype(js, seed, JS_NULL) >= 0 &&
             JS_GetOwnPropertyNames(js, &components, &count, seed, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0;
    for (uint32_t i = 0; ok && i < count; ++i) {
        const JSValue slots = JS_GetProperty(js, seed, components[i].atom);
        ok = !JS_IsException(slots) && JS_SetPrototype(js, slots, JS_NULL) >= 0 && !inlay_ui_interrupt(js, staged);
        JS_FreeValue(js, slots);
    }
    if (components)
        JS_FreePropertyEnum(js, components, count);
    if (ok) {
        const JSValue target = JS_GetGlobalObject(js);
        ok = JS_SetPropertyStr(js, target, "__inlay_hmr_seed", JS_DupValue(js, seed)) >= 0;
        JS_FreeValue(js, target);
    }
    JS_FreeValue(js, seed);
    if (!ok && !JS_HasException(staged->js))
        JS_ThrowInternalError(staged->js, "Unable to migrate hook state during reload");
    return ok;
}

static bool load_staged(InlaySurface* s, EtchStr effective, const char* filename, bool is_hmr,
                        RegisteredModuleSet* bundle, const RegisteredFontFamily* staged_bundle_fonts = nullptr,
                        uint32_t staged_bundle_font_count = 0u, EtchStr dev_map = {}) {
    static constexpr char prefix[] = "(function(){";
    static constexpr char suffix[] =
        "\n;return {render:typeof render==='function'?render:undefined,onEvent:typeof "
        "onEvent==='function'?onEvent:undefined,onCommand:typeof onCommand==='function'?onCommand:undefined};})()";

    auto* staged = static_cast<SurfaceStorage*>(SDL_calloc(1u, sizeof(SurfaceStorage)));
    if (!staged) {
        inlay_ui_record_reload_error(s, "Script staging allocation failed");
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
    st->code_tok_fn = s->code_tok_fn;
    st->code_tok_user_data = s->code_tok_user_data;
    st->doc_hl_fn = s->doc_hl_fn;
    st->doc_hl_user_data = s->doc_hl_user_data;
    st->doc_fence_est = s->doc_fence_est;
    st->doc_fence_ren = s->doc_fence_ren;
    st->doc_fence_user_data = s->doc_fence_user_data;
    staged->last_view_id = live_ext->last_view_id;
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
    // A staged callback must reserve space alongside commands already acknowledged to the host.
    staged->commands.count = live_ext->commands.count;
    if (is_hmr && live_ext->container_width_count > 0u) {
        if (inlay_grow_pod(staged->container_widths, staged->container_width_cap,
                           live_ext->container_width_count, kContainerWidthInitCap, kContainerWidthHardCap)) {
            std::memcpy(staged->container_widths, live_ext->container_widths,
                        size_t(live_ext->container_width_count) * sizeof(ContainerWidthEntry));
            staged->container_width_count = live_ext->container_width_count;
        }
    }

    // Borrow shared/read-only buffers from live surface (always restored & nulled before teardown).
    st->content = s->content;
    st->content_count = s->content_count;
    st->content_cap = s->content_cap;
    st->terminals = s->terminals;
    st->terminal_count = s->terminal_count;
    st->terminal_cap = s->terminal_cap;
    staged->modules = bundle ? bundle->modules : live_ext->modules;
    staged->module_count = bundle ? bundle->count : live_ext->module_count;
    staged->module_cap = bundle ? bundle->cap : live_ext->module_cap;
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
    staged->bootstrap_globals_bc = live_ext->bootstrap_globals_bc;
    staged->bootstrap_globals_bc_len = live_ext->bootstrap_globals_bc_len;
    staged->registered_fonts = live_ext->registered_fonts;
    staged->registered_font_count = live_ext->registered_font_count;
    staged->registered_font_cap = live_ext->registered_font_cap;
    staged->bundle_fonts = bundle
        ? const_cast<RegisteredFontFamily*>(staged_bundle_fonts)
        : live_ext->bundle_fonts;
    staged->bundle_font_count = bundle
        ? staged_bundle_font_count
        : live_ext->bundle_font_count;
    staged->bundle_font_cap = bundle ? staged_bundle_font_count : live_ext->bundle_font_cap;
    staged->i18n = live_ext->host_i18n ? inlay_i18n_clone(live_ext->host_i18n) : inlay_i18n_create();
    if (staged->i18n && live_ext->i18n) {
        const EtchStr cur_loc = inlay_i18n_locale(live_ext->i18n);
        if (cur_loc.length > 0u) inlay_i18n_set_locale(staged->i18n, cur_loc);
        const EtchStr cur_fb = inlay_i18n_fallback_locale(live_ext->i18n);
        inlay_i18n_set_fallback_locale(staged->i18n, cur_fb);
    }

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
        if (!live_ext->bootstrap_globals_bc && staged->bootstrap_globals_bc) {
            live_ext->bootstrap_globals_bc = staged->bootstrap_globals_bc;
            live_ext->bootstrap_globals_bc_len = staged->bootstrap_globals_bc_len;
        }
        st->actions = nullptr;
        st->action_count = 0u;
        st->action_cap = 0u;
        st->slots = nullptr;
        st->slot_count = 0u;
        st->slot_cap = 0u;
        st->content = nullptr;
        st->content_count = 0u;
        st->content_cap = 0u;
        st->terminals = nullptr;
        st->terminal_count = 0u;
        st->terminal_cap = 0u;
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
        staged->bootstrap_globals_bc = nullptr;
        staged->bootstrap_globals_bc_len = 0u;
        staged->registered_fonts = nullptr;
        staged->registered_font_count = 0u;
        staged->registered_font_cap = 0u;
        staged->bundle_fonts = nullptr;
        staged->bundle_font_count = 0u;
        staged->bundle_font_cap = 0u;
    };

    auto destroy_staged = [&]() noexcept {
        release_borrowed();
        inlay_i18n_destroy(staged->i18n);
        staged->i18n = nullptr;
        inlay_ui_discard_storage_stage(st);
        inlay_ui_discard_host_effects(st);
        SDL_free(staged->command_names);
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
        SDL_free(st->json_scratch);
        SDL_free(staged);
    };

    uint32_t init_nodes = s->tree.node_capacity > 64u ? s->tree.node_capacity : 64u;
    if (init_nodes > 65536u) init_nodes = 65536u;
    if (init_nodes > st->desc.max_nodes) init_nodes = st->desc.max_nodes;
    uint32_t init_text = s->tree.text_capacity > 2048u ? s->tree.text_capacity : 2048u;
    if (init_text > 1024u * 1024u) init_text = 1024u * 1024u;
    if (init_text > st->desc.max_text_bytes) init_text = st->desc.max_text_bytes;
    st->tree.nodes = static_cast<InlayUiNode*>(SDL_malloc(size_t(init_nodes) * sizeof(InlayUiNode)));
    st->tree.styles = static_cast<NodeStyle*>(SDL_malloc(size_t(init_nodes) * sizeof(NodeStyle)));
    st->tree.node_extra_idx = static_cast<uint32_t*>(SDL_malloc(size_t(init_nodes) * sizeof(uint32_t)));
    if (st->tree.node_extra_idx) {
        std::memset(st->tree.node_extra_idx, 0xFF, size_t(init_nodes) * sizeof(uint32_t));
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
    bool commands_ok = true;
    if (live_ext->command_name_count > 0u) {
        commands_ok = inlay_grow_pod(staged->command_names, staged->command_name_cap,
                                     live_ext->command_name_count, kCommandNameInitCap, kCommandNameHardCap);
        if (commands_ok) {
            staged->command_name_count = live_ext->command_name_count;
            std::memcpy(staged->command_names, live_ext->command_names,
                        size_t(staged->command_name_count) * sizeof(CommandNameEntry));
        }
    }
    if (!st->tree.nodes || !st->tree.styles || !st->tree.node_extra_idx || !text_ok || !st->tree.text || !st->source || !state_ok || !commands_ok) {
        destroy_staged();
        inlay_ui_record_reload_error(s, "Script staging storage allocation failed");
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
        inlay_ui_record_reload_error(s, vm_err ? vm_err : "Script staging VM initialization failed");
        return false;
    }

    s->running = true;
    live_ext->validating_candidate = true;
    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(st, 4.0);
    bool ok = !is_hmr || !s->loaded || seed_hmr_hooks(s, st);
    const JSValue global = JS_GetGlobalObject(st->js);
    ok = ok && !JS_HasException(st->js) && inlay_ui_install_state(st, global);
    JS_FreeValue(st->js, global);
    if (live_ext->has_dev_source_map && !bundle && !dev_map.length) {
        const auto* map =
            find_registered_module(staged, "inlay:dev-map.json", sizeof("inlay:dev-map.json") - 1u);
        if (map) dev_map = {map->source, map->length, false};
    }
    if (ok && dev_map.length) ok = inlay_ui_install_source_map(st->js, dev_map.chars, dev_map.length);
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
    if (ok && is_hmr) {
        const JSValue target = JS_GetGlobalObject(st->js);
        ok = JS_SetPropertyStr(st->js, target, "__inlay_hmr_seed", JS_NULL) >= 0;
        JS_FreeValue(st->js, target);
    }
    const bool completed = inlay_ui_finish_tick(st, start) && ok && !st->stats.has_error && !st->timed_out;
    live_ext->validating_candidate = false;
    s->running = false;

    s->stats.js_ticks += st->stats.js_ticks;
    s->stats.slow_ticks += st->stats.slow_ticks;
    s->stats.last_tick_ms = st->stats.last_tick_ms;

    if (!completed) {
        char err_copy[1024] = {};
        std::snprintf(err_copy, sizeof(err_copy), "%s", st->error[0] ? st->error : "Script candidate failed");
        destroy_staged();
        inlay_ui_record_reload_error(s, err_copy);
        return false;
    }

    uint32_t queued = 0u;
    for (uint32_t i = 0u; i < staged->async_action_cap; ++i) {
        queued += staged->async_actions[i].phase == AsyncActionPhase::Queued;
    }
    if (queued) {
        uint32_t required = queued;
        for (uint32_t i = 0u; i < live_ext->async_action_cap; ++i) {
            const auto phase = live_ext->async_actions[i].phase;
            required += phase == AsyncActionPhase::Started || phase == AsyncActionPhase::Cancelled;
        }
        if (!inlay_ui_ensure_async_actions_cap(s, required)) {
            destroy_staged();
            inlay_ui_record_reload_error(s, "Unable to commit staged async actions");
            return false;
        }
    }

    // Candidate fully succeeded: commit transaction atomically into live surface.
    release_borrowed();

    // Retire old live runtime, timers, handlers, memo cache, and started async actions.
#if defined(INLAY_ENABLE_NET)
    if (live_ext->net) inlay_net_retire_vm(s);
#endif
    inlay_ui_clear_context(s);
    if (s->runtime) {
        JS_FreeRuntime(s->runtime);
        s->runtime = nullptr;
    }

    // Merge newly queued async actions from staged into live surface slots.
    if (queued) {
        uint32_t dest = 0u;
        for (uint32_t i = 0u; i < staged->async_action_cap; ++i) {
            auto& src_slot = staged->async_actions[i];
            if (src_slot.phase != AsyncActionPhase::Queued) continue;
            while (live_ext->async_actions[dest].phase != AsyncActionPhase::Empty) ++dest;
            live_ext->async_actions[dest++] = src_slot;
            src_slot = {};
        }
    }
    live_ext->next_async_action = staged->next_async_action;
    std::memcpy(live_ext->pending_dialogs, staged->pending_dialogs, sizeof(live_ext->pending_dialogs));
    SDL_free(live_ext->command_names);
    live_ext->command_names = staged->command_names;
    live_ext->command_name_count = staged->command_name_count;
    live_ext->command_name_cap = staged->command_name_cap;
    staged->command_names = nullptr;

    // Move validated VM, atoms, and atomically commit RebuildTreePools + timers/memo/source/state.
    s->runtime = st->runtime;           st->runtime = nullptr;
    s->js = st->js;                     st->js = nullptr;
    s->back_handlers = st->back_handlers;
    s->back_handler_count = st->back_handler_count;
    st->back_handler_count = 0u;
    s->reads_mobile_insets = st->reads_mobile_insets;
    s->last_safe_area = st->last_safe_area;
    s->last_keyboard_inset = st->last_keyboard_inset;
    inlay_i18n_destroy(live_ext->i18n);
    live_ext->i18n = staged->i18n;
    staged->i18n = nullptr;
    live_ext->reads_system_prefs = staged->reads_system_prefs;
    live_ext->last_locale_hash = staged->last_locale_hash;
    live_ext->last_i18n_rev = staged->last_i18n_rev;
    live_ext->last_layout_dir = staged->last_layout_dir;
    live_ext->last_text_scale = staged->last_text_scale;
    live_ext->last_dark_mode = staged->last_dark_mode;
    live_ext->last_reduced_motion = staged->last_reduced_motion;
    live_ext->last_high_contrast = staged->last_high_contrast;
    live_ext->atom_memo_key = staged->atom_memo_key; staged->atom_memo_key = JS_ATOM_NULL;
    live_ext->atom_memo_rev = staged->atom_memo_rev; staged->atom_memo_rev = JS_ATOM_NULL;
    live_ext->atom_eb_key = staged->atom_eb_key;     staged->atom_eb_key = JS_ATOM_NULL;
    live_ext->atom_sig_tag = staged->atom_sig_tag;   staged->atom_sig_tag = JS_ATOM_NULL;
    live_ext->static_props_cache = staged->static_props_cache; staged->static_props_cache = nullptr;
    live_ext->atoms = staged->atoms;                 staged->atoms = {};
    live_ext->has_hot_js_vals = staged->has_hot_js_vals; staged->has_hot_js_vals = false;
    live_ext->globals_installed = staged->globals_installed;
    live_ext->memo_used = staged->memo_used;
    live_ext->eb_used = staged->eb_used;
    live_ext->active_eb_depth = 0u;
    live_ext->vnode_class_id = staged->vnode_class_id; staged->vnode_class_id = 0u;
    live_ext->vnode_proto = staged->vnode_proto;
    live_ext->val_switch = staged->val_switch;
    live_ext->val_toggle = staged->val_toggle;
    live_ext->val_text = staged->val_text;
    live_ext->val_box = staged->val_box;
    live_ext->val_row = staged->val_row;
    live_ext->val_col = staged->val_col;
    live_ext->val_scroll = staged->val_scroll;
    live_ext->val_button = staged->val_button;
    live_ext->val_span = staged->val_span;
    live_ext->val_card = staged->val_card;
    live_ext->val_h_slow = staged->val_h_slow;
    JS_SetInterruptHandler(s->runtime, inlay_ui_interrupt, s);
    JS_SetHostPromiseRejectionTracker(s->runtime, inlay_ui_rejection_tracker, s);
    JS_SetModuleLoaderFunc(s->runtime, inlay_ui_module_normalize_cb, inlay_ui_module_loader_cb, s);
    JS_SetContextOpaque(s->js, s);

    inlay_ui_commit_staged_pools(s, st);
    live_ext->element_alias_count = 0u;
    s->tree.cur_eb_key = {};

    // Preserve measured @container widths on live surface; merge built_bucket updates & new entries from staged.
    if (!is_hmr) live_ext->container_width_count = 0u;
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
    if (live_ext->pending_effects) {
        live_ext->pending_effects_tree_rev = s->tree_revision;
    }

    s->loaded = true;
    s->stats.has_error = false;
    s->error[0] = '\0';
    s->stats.node_count = s->tree.node_count;
    s->pending_state = false;
    s->state_dirty = false;
    live_ext->reload_error = false;
    live_ext->runtime_error = false;

    if (bundle) {
        RegisteredModuleSet old = {live_ext->modules, live_ext->module_count, live_ext->module_cap};
        live_ext->modules = bundle->modules;
        live_ext->module_count = bundle->count;
        live_ext->module_cap = bundle->cap;
        *bundle = {};
        inlay_ui_free_modules(old);
    }
    inlay_ui_commit_storage_stage(s, st);
    inlay_ui_commit_host_effects(s, st);
    live_ext->i18n_dirty = false;
    destroy_staged();
    etch_request_redraw(s->etch);
    return true;
}

static bool load_script(InlaySurface* s, EtchStr script, const char* filename, bool is_hmr, bool pretranspiled,
                        RegisteredModuleSet* bundle, const RegisteredFontFamily* staged_bundle_fonts = nullptr,
                        uint32_t staged_bundle_font_count = 0u, EtchStr dev_map = {}) {
    EtchStr effective = script;

    if (s->state_dirty && s->js && s->loaded && !s->stats.has_error && !s->pending_state) {
        inlay_ui_sync_state_json(s);
    }

    // Transpile JSX cleanly when enabled (zero-copy fast-path if no JSX candidate).
    if (!pretranspiled && !s->desc.disable_jsx && script.length > 0u) {
        char jsx_err[1024] = {};
        size_t jsx_len = 0u;
        if (!inlay_jsx_transpile(script.chars, script.length, filename,
                                 &s->jsx_buf, &s->jsx_cap, &jsx_len,
                                 jsx_err, sizeof(jsx_err))) {
            // Fail fast; keep last-good tree/state intact on HMR.
            const char* message = jsx_err[0] ? jsx_err : "JSXSyntaxError: Failed to transpile JSX";
            inlay_ui_record_reload_error(s, message);
            return false;
        }
        if (jsx_len > 0u) {
            effective = {s->jsx_buf, static_cast<uint32_t>(jsx_len), false};
        }
    }

    return load_staged(s, effective, filename, is_hmr, bundle, staged_bundle_fonts, staged_bundle_font_count,
                       dev_map);
}

bool inlay_ui_load_script(InlaySurface* s, EtchStr script, bool is_hmr) {
    return load_script(s, script, s->path[0] ? s->path : "<surface>", is_hmr, false, nullptr);
}

bool inlay_ui_apply_dev_bundle(InlaySurface* s, EtchStr code, EtchStr map, bool test) {
    if (test) {
        if (!inlay_surface_register_module(s, ETCH_STR_LIT("inlay:dev-map.json"), map)) return false;
        auto* storage = ext(s);
        storage->has_dev_source_map = true;
        RegisteredModuleSet mods = {storage->modules, storage->module_count, storage->module_cap};
        if (!inlay_ui_register_module(mods, ETCH_STR_LIT("inlay:test-entry"), code, true)) return false;
        storage->modules = mods.modules;
        storage->module_count = mods.count;
        storage->module_cap = mods.cap;
        return true;
    }
    const uint64_t start = SDL_GetPerformanceCounter();
    const bool ok = load_script(s, code, "inlay:app", true, true, nullptr, nullptr, 0u, map);
    ++s->stats.reloads;
    s->stats.last_reload_ms = double(SDL_GetPerformanceCounter() - start) * 1000.0 / s->frequency;
    s->stats.last_reload_total_ms = s->stats.last_reload_ms;
    return ok;
}

static uint32_t bundle_u32(const unsigned char* bytes) noexcept {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8u) |
           (uint32_t(bytes[2]) << 16u) | (uint32_t(bytes[3]) << 24u);
}

static bool bundle_utf8(EtchStr text) noexcept {
    if (text.length > 0u && std::memchr(text.chars, '\0', text.length)) return false;
    return inlay_is_valid_utf8(text.chars, text.length);
}

static bool bundle_name(EtchStr name) noexcept {
    if (!name.length || name.length > inlay_bundle::max_name_bytes || !bundle_utf8(name)) return false;
    uint32_t start = 0u;
    for (uint32_t i = 0u; i <= name.length; ++i) {
        if (i < name.length && name.chars[i] != '/') {
            if (name.chars[i] == '\\' || name.chars[i] == ':' ||
                static_cast<unsigned char>(name.chars[i]) < 0x20u) return false;
            continue;
        }
        const uint32_t len = i - start;
        if (!len || (len == 1u && name.chars[start] == '.') ||
            (len == 2u && std::memcmp(name.chars + start, "..", 2u) == 0)) return false;
        start = i + 1u;
    }
    return true;
}

void inlay_ui_free_bundle_assets(EtchContext* ctx, BundleAssetSet& set) noexcept {
    for (uint32_t i = 0u; i < set.count; ++i) {
        if (ctx && set.items[i].cached_tex.texture) {
            etch_destroy_loaded_texture(ctx, &set.items[i].cached_tex);
        }
        SDL_free(set.items[i].data);
    }
    SDL_free(set.items);
    set = {};
}

void inlay_ui_trim_bundle_textures(InlaySurface* s) noexcept {
    if (!s || !s->etch) return;
    auto& set = ext(s)->bundle_assets;
    for (uint32_t i = 0u; i < set.count; ++i) {
        if (set.items[i].cached_tex.texture) {
            etch_destroy_loaded_texture(s->etch, &set.items[i].cached_tex);
            set.items[i].cached_tex = {};
        }
        set.items[i].decode_attempted = false;
    }
}

static bool bundle_ends_with_ci(const char* s, uint32_t len, const char* suf) noexcept {
    const size_t slen = std::strlen(suf);
    if (!s || len < slen) return false;
    const char* p = s + (len - slen);
    for (size_t i = 0u; i < slen; ++i) {
        char a = p[i];
        char b = suf[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

static BundleAsset* find_bundle_asset(InlaySurface* s, EtchStr src, inlay_bundle::RecordKind kind) noexcept {
    auto& set = ext(s)->bundle_assets;
    if (!set.count || !src.chars || !src.length) return nullptr;
    uint32_t start = 0u;
    while (start + 1u < src.length && src.chars[start] == '.' &&
           (src.chars[start + 1u] == '/' || src.chars[start + 1u] == '\\')) {
        start += 2u;
        while (start < src.length && (src.chars[start] == '/' || src.chars[start] == '\\')) ++start;
    }
    const uint32_t rem = src.length - start;
    if (rem == 0u || rem > inlay_bundle::max_name_bytes) return nullptr;
    char norm[inlay_bundle::max_name_bytes];
    for (uint32_t i = 0u; i < rem; ++i) {
        norm[i] = (src.chars[start + i] == '\\') ? '/' : src.chars[start + i];
    }
    for (uint32_t i = 0u; i < set.count; ++i) {
        auto& a = set.items[i];
        if (a.kind == kind && a.name_len == rem && !std::memcmp(a.name, norm, rem)) return &a;
    }
    return nullptr;
}

bool inlay_ui_resolve_bundle_image(InlaySurface* s, EtchStr src, InlayImageResult* out) noexcept {
    if (!s || !s->etch || !out) return false;
    auto* a = find_bundle_asset(s, src, inlay_bundle::RecordImage);
    if (!a) return false;
    auto& tex = a->cached_tex;
    if (!a->decode_attempted) {
        a->decode_attempted = true;
        tex = bundle_ends_with_ci(a->name, a->name_len, ".svg")
            ? etch_load_svg_memory(s->etch, a->data, a->data_len, nullptr)
            : etch_load_texture_memory(s->etch, a->data, a->data_len, true);
    }
    if (!tex.texture || !tex.width || !tex.height) return false;
    *out = {tex.texture, float(tex.width), float(tex.height), 0.f};
    return true;
}

bool inlay_ui_read_bundle_media(EtchStr src, const char*, const void** bytes, size_t* size, void* user) noexcept {
    const bool video = bundle_ends_with_ci(src.chars, src.length, ".mp4");
    if (!video && !bundle_ends_with_ci(src.chars, src.length, ".gif") &&
        !bundle_ends_with_ci(src.chars, src.length, ".webp")) return false;
    const auto* asset = find_bundle_asset(static_cast<InlaySurface*>(user), src,
                                          video ? inlay_bundle::RecordVideo : inlay_bundle::RecordImage);
    if (!asset) return false;
    *bytes = asset->data;
    *size = asset->data_len;
    return true;
}

static bool bundle_add_asset(BundleAssetSet& set, EtchStr name, uint32_t kind,
                             const unsigned char* payload, uint32_t payload_len) noexcept {
    for (uint32_t i = 0u; i < set.count; ++i) {
        if (set.items[i].name_len == name.length &&
            std::memcmp(set.items[i].name, name.chars, name.length) == 0) {
            return false;
        }
    }
    if (!inlay_grow_pod(set.items, set.cap, set.count + 1u, 8u, inlay_bundle::max_records)) {
        return false;
    }
    uint8_t* copy = static_cast<uint8_t*>(SDL_malloc(payload_len));
    if (!copy) return false;
    std::memcpy(copy, payload, payload_len);
    auto& dst = set.items[set.count++];
    dst = {};
    std::memcpy(dst.name, name.chars, name.length);
    dst.name[name.length] = '\0';
    dst.name_len = name.length;
    dst.kind = kind;
    dst.data = copy;
    dst.data_len = payload_len;
    return true;
}

static bool parse_bundle(const unsigned char* bytes, size_t size, RegisteredModuleSet& modules,
                         BundleAssetSet& assets, EtchStr& entry, char* entry_name, bool& pretranspiled,
                         EtchStr& source_map) {
    using namespace inlay_bundle;
    if (size < header_bytes || size > max_bundle_bytes ||
        std::memcmp(bytes, magic, 4u) != 0 || bundle_u32(bytes + 4u) != version) {
        return false;
    }
    uint8_t expected_digest[digest_bytes] = {};
    compute_bundle_digest(bytes, size, expected_digest);
    if (!sha256_equal_ct(expected_digest, bytes + digest_offset)) return false;

    const uint32_t flags = bundle_u32(bytes + 8u);
    const uint32_t count = bundle_u32(bytes + 12u);
    const uint32_t entry_index = bundle_u32(bytes + 16u);
    if ((flags & ~inlay_bundle::pretranspiled) || count == 0u || count > max_records || entry_index >= count) {
        return false;
    }
    pretranspiled = (flags & inlay_bundle::pretranspiled) != 0u;
    size_t offset = header_bytes;
    uint32_t module_count = 0u;
    bool saw_entry = false;
    for (uint32_t i = 0u; i < count; ++i) {
        if (size - offset < record_bytes) return false;
        const uint32_t name_len = bundle_u32(bytes + offset);
        const uint32_t payload_len = bundle_u32(bytes + offset + 4u);
        const uint32_t kind = bundle_u32(bytes + offset + 8u);
        offset += record_bytes;
        if (kind > RecordVideo || name_len > size - offset || payload_len > size - offset - name_len) {
            return false;
        }
        const EtchStr name = {reinterpret_cast<const char*>(bytes + offset), name_len, false};
        offset += name_len;
        const unsigned char* payload = bytes + offset;
        offset += payload_len;
        if (!bundle_name(name)) return false;
        if (kind == RecordModule) {
            if (payload_len > max_source_bytes || module_count >= max_modules) return false;
            const EtchStr source = {reinterpret_cast<const char*>(payload), payload_len, false};
            if (!bundle_utf8(source) || inlay_ui_equal(name, entry_name)) return false;
            ++module_count;
            if (i == entry_index) {
                for (uint32_t j = 0u; j < modules.count; ++j) {
                    if (inlay_ui_equal(name, modules.modules[j].name)) return false;
                }
                std::memcpy(entry_name, name.chars, name.length);
                entry_name[name.length] = '\0';
                entry = source;
                saw_entry = true;
            } else {
                const uint32_t before = modules.count;
                if (!inlay_ui_register_module(modules, name, source, pretranspiled) || modules.count == before) {
                    return false;
                }
            }
        } else if (kind == RecordSourceMap) {
            if (i == entry_index || source_map.length || !pretranspiled || payload_len < 2 ||
                payload_len > max_source_bytes + 1u || payload[payload_len - 1u] != 0)
                return false;
            source_map = {reinterpret_cast<const char*>(payload), payload_len - 1u, false};
            if (!bundle_utf8(source_map)) return false;
        } else {
            if (i == entry_index || payload_len == 0u || payload_len > max_asset_bytes) return false;
            if (!bundle_add_asset(assets, name, kind, payload, payload_len)) return false;
        }
    }
    return offset == size && saw_entry;
}

static bool extract_stack_location(const char* stack, char* out, size_t out_cap) noexcept {
    if (!stack || !out || out_cap < 8u) return false;
    char fallback[256] = {};
    const char* p = stack;
    while (*p) {
        const char* line_start = p;
        while (*p && *p != '\n' && *p != '\r') ++p;
        const char* line_end = p;
        while (*p == '\n' || *p == '\r') ++p;

        while (line_start < line_end && (*line_start == ' ' || *line_start == '\t')) ++line_start;
        if (size_t(line_end - line_start) >= 3u &&
            line_start[0] == 'a' && line_start[1] == 't' && line_start[2] == ' ') {
            line_start += 3;
        }
        while (line_start < line_end && (*line_start == ' ' || *line_start == '\t')) ++line_start;
        while (line_end > line_start && (line_end[-1] == ' ' || line_end[-1] == '\t')) --line_end;
        if (line_end <= line_start) continue;

        const char* cand_start = line_start;
        const char* cand_end = line_end;
        if (cand_end[-1] == ')') {
            const char* lp = cand_end - 1;
            while (lp > cand_start && *lp != '(') --lp;
            if (*lp == '(') {
                cand_start = lp + 1;
                cand_end = cand_end - 1;
            }
        }
        const char* q = cand_end;
        const char* col_end = q;
        while (q > cand_start && q[-1] >= '0' && q[-1] <= '9') --q;
        if (q == col_end || q <= cand_start || q[-1] != ':') continue;
        --q;
        const char* line_num_end = q;
        while (q > cand_start && q[-1] >= '0' && q[-1] <= '9') --q;
        if (q == line_num_end || q <= cand_start || q[-1] != ':') continue;
        --q;
        if (q <= cand_start) continue;

        const size_t len = size_t(cand_end - cand_start);
        const bool is_internal = (size_t(q - cand_start) == 7u && !std::memcmp(cand_start, "<inlay>", 7u));
        if (!is_internal) {
            const size_t take = len < out_cap - 1u ? len : out_cap - 1u;
            std::memcpy(out, cand_start, take);
            out[take] = '\0';
            return true;
        }
        if (!fallback[0]) {
            const size_t take = len < sizeof(fallback) - 1u ? len : sizeof(fallback) - 1u;
            std::memcpy(fallback, cand_start, take);
            fallback[take] = '\0';
        }
    }
    if (fallback[0]) {
        std::snprintf(out, out_cap, "%s", fallback);
        return true;
    }
    return false;
}

static void format_js_error_value(JSContext* js, JSValueConst exc, char* out, size_t out_cap) noexcept {
    if (!out || out_cap == 0u) return;
    out[0] = '\0';
    const char* message = JS_ToCString(js, exc);
    if (!message) {
        std::snprintf(out, out_cap, "Script allocation failed");
        return;
    }
    bool wrote = false;
    if (JS_IsError(exc) || (JS_IsObject(exc) && !JS_IsNull(exc))) {
        const JSValue stack_v = JS_GetPropertyStr(js, exc, "stack");
        if (!JS_IsUndefined(stack_v) && !JS_IsNull(stack_v) && !JS_IsException(stack_v)) {
            const char* stack_str = JS_ToCString(js, stack_v);
            if (stack_str) {
                char loc[256] = {};
                if (extract_stack_location(stack_str, loc, sizeof(loc)) &&
                    std::strstr(message, loc) == nullptr) {
                    std::snprintf(out, out_cap, "%s (%s)", message, loc);
                    wrote = true;
                }
                JS_FreeCString(js, stack_str);
            }
        }
        JS_FreeValue(js, stack_v);
    }
    if (!wrote) std::snprintf(out, out_cap, "%s", message);
    JS_FreeCString(js, message);
}

void inlay_ui_clear_timers(InlaySurface* s) noexcept {
    if (!s) return;
    for (uint32_t ti = 0u; ti < s->timer_cap; ++ti) {
        auto& timer = s->timers[ti];
        if (s->js) {
            JS_FreeValue(s->js, timer.function);
            JS_FreeValue(s->js, timer.args);
        }
        timer.function = JS_UNDEFINED;
        timer.args = JS_UNDEFINED;
        timer.due = 0.0;
        timer.interval_ms = 0.0;
        timer.id = 0u;
        timer.is_raf = false;
    }
}

void inlay_ui_clear_rejections(InlaySurface* s) noexcept {
    if (!s) return;
    if (s->js) {
        for (uint32_t i = 0u; i < s->rejection_count; ++i) {
            JS_FreeValue(s->js, s->rejections[i]);
            JS_FreeValue(s->js, s->rejection_reasons[i]);
        }
    }
    s->rejection_count = 0u;
}

void inlay_ui_rejection_tracker(JSContext* js, JSValueConst promise, JSValueConst reason,
                                bool handled, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    if (handled) {
        for (uint32_t i = 0u; i < s->rejection_count; ++i) {
            if (JS_IsStrictEqual(js, promise, s->rejections[i])) {
                JS_FreeValue(js, s->rejections[i]);
                JS_FreeValue(js, s->rejection_reasons[i]);
                const uint32_t last = --s->rejection_count;
                s->rejections[i] = s->rejections[last];
                s->rejection_reasons[i] = s->rejection_reasons[last];
                break;
            }
        }
    } else if (s->rejection_count < 32u) {
        const uint32_t idx = s->rejection_count++;
        s->rejections[idx] = JS_DupValue(js, promise);
        s->rejection_reasons[idx] = JS_DupValue(js, reason);
    } else {
        inlay_ui_record_error(s, "Too many unhandled Promise rejections");
    }
}

void inlay_ui_throw_first_rejection(InlaySurface* s) {
    if (!s || !s->js || s->rejection_count == 0u) return;
    char reason_msg[960] = {};
    format_js_error_value(s->js, s->rejection_reasons[0], reason_msg, sizeof(reason_msg));
    inlay_ui_clear_rejections(s);
    if (reason_msg[0]) {
        JS_ThrowPlainError(s->js, "Unhandled Promise rejection: %s", reason_msg);
    } else {
        JS_ThrowPlainError(s->js, "Unhandled Promise rejection");
    }
}

bool inlay_ui_finish_tick_ex(InlaySurface* s, uint64_t start, bool allow_nonfatal) {
    if (s->deadline && SDL_GetPerformanceCounter() >= s->deadline) s->timed_out = true;
    if (!s->timed_out && !JS_HasException(s->js) && s->rejection_count > 0u) {
        inlay_ui_throw_first_rejection(s);
    }
    const bool failed = s->timed_out || JS_HasException(s->js) || s->stats.has_error;
    if (failed) {
        const JSValue exception = JS_GetException(s->js);
        const bool is_uncatchable = !JS_IsNull(exception) && !JS_IsUndefined(exception) &&
                                    JS_IsUncatchableError(exception);
        char formatted[1024] = {};
        if (s->timed_out) {
            std::snprintf(formatted, sizeof(formatted), "Script exceeded its tick time limit");
        } else if (!JS_IsUndefined(exception) && !JS_IsNull(exception)) {
            format_js_error_value(s->js, exception, formatted, sizeof(formatted));
        } else if (s->stats.has_error && s->error[0]) {
            std::snprintf(formatted, sizeof(formatted), "%s", s->error);
        } else {
            std::snprintf(formatted, sizeof(formatted), "Script allocation failed");
        }
        JS_FreeValue(s->js, exception);
        if (JS_HasException(s->js)) {
            const JSValue nested = JS_GetException(s->js);
            JS_FreeValue(s->js, nested);
        }
        inlay_ui_clear_rejections(s);
        if (s->js) {
            const JSValue g = JS_GetGlobalObject(s->js);
            (void)JS_SetPropertyStr(s->js, g, "__inlay_fx_err", JS_NULL);
            JS_FreeValue(s->js, g);
        }

        const bool isolate_nonfatal = allow_nonfatal && s->loaded && !s->timed_out &&
                                      !is_uncatchable && !ext(s)->host_surface && !s->stats.has_error;
        if (isolate_nonfatal) {
            std::snprintf(s->error, sizeof(s->error), "%s", formatted);
            ext(s)->runtime_error = true;
            inlay_ui_emit_runtime_console_error(s, s->error);
            etch_request_redraw(s->etch);
        } else {
            inlay_ui_record_error(s, formatted);
            inlay_ui_clear_handlers(s);
            inlay_ui_clear_timers(s);
            s->state_dirty = false;
            s->loaded = false;
        }
    }
    s->deadline = 0u;
    s->running = false;
    const double elapsed_ms = double(SDL_GetPerformanceCounter() - start) * 1000.0 / s->frequency;
    s->stats.last_tick_ms = elapsed_ms;
    if (elapsed_ms > kSoftTickBudgetMs) {
        ++s->stats.slow_ticks;
    }
    return !failed;
}

bool inlay_ui_finish_tick(InlaySurface* s, uint64_t start) {
    return inlay_ui_finish_tick_ex(s, start, false);
}

JSValue inlay_ui_resolve_vnode(InlaySurface* s, JSValue tree) {
    if (!s || !s->js || JS_IsException(tree) || !JS_IsObject(tree)) return tree;
    const JSValue global = JS_GetGlobalObject(s->js);
    const JSValue resolve_fn = JS_GetPropertyStr(s->js, global, "__inlay_resolve");
    JSValue resolved = tree;
    if (JS_IsFunction(s->js, resolve_fn)) {
        JSValue arg = tree;
        resolved = JS_Call(s->js, resolve_fn, global, 1, &arg);
        JS_FreeValue(s->js, tree);
    }
    JS_FreeValue(s->js, resolve_fn);
    JS_FreeValue(s->js, global);
    return resolved;
}

void inlay_ui_flush_pending_effects(InlaySurface* s, JSValueConst global) {
    if (!s || !s->js || !ext(s)->pending_effects || JS_HasException(s->js)) return;
    ext(s)->pending_effects = false;
    ext(s)->effect_layout_marker_id = 0u;
    const JSValue flush_fn = JS_GetPropertyStr(s->js, global, "__inlay_flush_effects");
    if (JS_IsFunction(s->js, flush_fn)) {
        const JSValue fr = JS_Call(s->js, flush_fn, global, 0, nullptr);
        JS_FreeValue(s->js, fr);
    }
    JS_FreeValue(s->js, flush_fn);
}

void inlay_ui_rethrow_pending_effect_error(InlaySurface* s, JSValueConst global) {
    if (!s || !s->js || JS_HasException(s->js)) return;
    const JSValue take_fn = JS_GetPropertyStr(s->js, global, "__inlay_take_fx_err");
    if (JS_IsFunction(s->js, take_fn)) {
        const JSValue er = JS_Call(s->js, take_fn, global, 0, nullptr);
        if (!JS_IsException(er) && JS_IsObject(er) && !JS_IsNull(er)) {
            const JSValue err_val = JS_GetPropertyStr(s->js, er, "e");
            if (!JS_IsException(err_val)) {
                (void)JS_Throw(s->js, err_val);
            }
        }
        JS_FreeValue(s->js, er);
    }
    JS_FreeValue(s->js, take_fn);
}

bool inlay_ui_run_post_layout_effects(InlaySurface* s) {
    if (!s || !s->js || !s->loaded || s->stats.has_error) return true;
    if (!inlay_ui_effects_ready_to_flush(s)) return true;
    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(s, 1.0);
    const JSValue global = JS_GetGlobalObject(s->js);
    inlay_ui_flush_pending_effects(s, global);
    const bool jobs = !JS_HasException(s->js) && JS_IsJobPending(s->runtime);
    const bool dirty = !JS_HasException(s->js) && inlay_ui_bool_prop(s, global, "__inlay_dirty");
    if (!JS_HasException(s->js) && (jobs || dirty)) {
        inlay_ui_rebuild(s, false);
    } else if (!JS_HasException(s->js)) {
        s->state_dirty = true;
    }
    inlay_ui_rethrow_pending_effect_error(s, global);
    JS_FreeValue(s->js, global);
    const bool ok = inlay_ui_finish_tick_ex(s, start, true);
    etch_request_redraw(s->etch);
    return ok;
}

bool inlay_ui_isolate_timer_exception(InlaySurface* s) {
    if (!s || !s->js) return false;
    if (s->deadline && SDL_GetPerformanceCounter() >= s->deadline) s->timed_out = true;
    if (s->timed_out || ext(s)->host_surface || s->stats.has_error) return false;
    const JSValue exception = JS_GetException(s->js);
    if (!JS_IsNull(exception) && !JS_IsUndefined(exception) && JS_IsUncatchableError(exception)) {
        JS_Throw(s->js, exception);
        return false;
    }
    char formatted[1024] = {};
    if (!JS_IsUndefined(exception) && !JS_IsNull(exception)) {
        format_js_error_value(s->js, exception, formatted, sizeof(formatted));
    } else {
        std::snprintf(formatted, sizeof(formatted), "Timer callback threw an exception");
    }
    JS_FreeValue(s->js, exception);
    if (JS_HasException(s->js)) {
        const JSValue nested = JS_GetException(s->js);
        JS_FreeValue(s->js, nested);
    }
    std::snprintf(s->error, sizeof(s->error), "%s", formatted);
    ext(s)->runtime_error = true;
    inlay_ui_emit_runtime_console_error(s, s->error);
    return true;
}

static bool append_bundle_font_alias(RegisteredFontFamily*& fonts, uint32_t& count, uint32_t& cap,
                                     const char* name, uint32_t len, uint16_t fid) noexcept {
    if (!name || len == 0u || len >= 64u || fid == uint16_t(ETCH_INVALID_FONT)) return false;
    for (uint32_t i = 0u; i < count; ++i) {
        if (std::strlen(fonts[i].name) == len) {
            bool eq = true;
            for (uint32_t k = 0u; k < len; ++k) {
                char a = fonts[i].name[k], b = name[k];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a' - 'A'));
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + ('a' - 'A'));
                if (a != b) { eq = false; break; }
            }
            if (eq) {
                fonts[i].font_id = fid;
                return true;
            }
        }
    }
    if (!inlay_grow_pod(fonts, cap, count + 1u, 8u, 128u)) return false;
    auto& dst = fonts[count++];
    std::memcpy(dst.name, name, len);
    dst.name[len] = '\0';
    dst.font_id = fid;
    return true;
}

static void recycle_bundle_font_slots(SurfaceStorage* e, const uint16_t* slots, uint32_t count) noexcept {
    if (!e || !slots || count == 0u) return;
    for (uint32_t i = 0u; i < count; ++i) {
        const uint16_t slot = slots[i];
        if (slot == uint16_t(ETCH_INVALID_FONT)) continue;
        bool already = false;
        for (uint32_t j = 0u; j < e->free_bundle_font_slot_count; ++j) {
            if (e->free_bundle_font_slots[j] == slot) { already = true; break; }
        }
        if (!already &&
            inlay_grow_pod(e->free_bundle_font_slots, e->free_bundle_font_slot_cap,
                           e->free_bundle_font_slot_count + 1u, 8u, 256u)) {
            e->free_bundle_font_slots[e->free_bundle_font_slot_count++] = slot;
        }
    }
}

namespace {

uint8_t current_bp_bucket(const InlaySurface* s) noexcept {
    const uint8_t vp = inlay_ui_responsive_width_bucket(s->last_view_width_px);
    const float cw = s->current_container_width_px > 0.f ? s->current_container_width_px : s->last_view_width_px;
    const uint8_t ct = inlay_ui_responsive_width_bucket(cw);
    return static_cast<uint8_t>((vp & 7u) | ((ct & 7u) << 3));
}

inline size_t memo_align8(size_t v) noexcept {
    return (v + 7u) & ~size_t(7u);
}

inline bool memo_slice_in_range(TextSlice sl, uint32_t text_start, uint32_t text_end) noexcept {
    return sl.len == 0u || (sl.off >= text_start && sl.off <= text_end && sl.len <= text_end - sl.off);
}

inline TextSlice memo_rel_slice(TextSlice sl, uint32_t text_start) noexcept {
    return sl.len ? TextSlice{sl.off - text_start, sl.len} : TextSlice{};
}

inline TextSlice memo_abs_slice(TextSlice sl, uint32_t base_text) noexcept {
    return sl.len ? TextSlice{sl.off + base_text, sl.len} : TextSlice{};
}

struct MemoBlobOffsets {
    size_t nodes;
    size_t node_texts;
    size_t styles;
    size_t extra_idx;
    size_t colds;
    size_t extras;
    size_t text;
    size_t total;
};

MemoBlobOffsets compute_memo_blob_offsets(uint32_t node_count, uint32_t cold_count,
                                          uint32_t extra_count, uint32_t text_len) noexcept {
    MemoBlobOffsets o = {};
    o.nodes = 0u;
    o.node_texts = memo_align8(o.nodes + size_t(node_count) * sizeof(InlayUiNode));
    o.styles = memo_align8(o.node_texts + size_t(node_count) * sizeof(TextSlice));
    o.extra_idx = memo_align8(o.styles + size_t(node_count) * sizeof(NodeStyle));
    o.colds = memo_align8(o.extra_idx + size_t(node_count) * sizeof(uint32_t));
    o.extras = memo_align8(o.colds + size_t(cold_count) * sizeof(ColdVisualStyle));
    o.text = memo_align8(o.extras + size_t(extra_count) * sizeof(CoreNodeExtra));
    o.total = o.text + size_t(text_len);
    return o;
}

}

uint32_t inlay_ui_splice_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev, uint32_t sibling_slot) {
    auto* e = ext(s);
    const uint8_t bp = current_bp_bucket(s);
    MemoNativeEntry* hit = nullptr;
    if (e->memo_cache) {
        for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
            auto& ent = e->memo_cache[i];
            if (ent.blob && ent.memo_key == memo_key && ent.memo_rev == memo_rev &&
                ent.bp_bucket == bp && ent.dir_is_rtl == static_cast<uint8_t>(ext(s)->build_is_rtl)) {
                hit = &ent;
                break;
            }
        }
    }
    if (!hit || hit->node_count == 0u) return INLAY_UI_NONE;

    if (!inlay_ui_ensure_node_capacity_for(s, hit->node_count)) {
        JS_ThrowInternalError(s->js, "UI node/depth capacity exceeded");
        return INLAY_UI_NONE;
    }
    if (hit->text_len > 0u && !inlay_ui_ensure_text_space(s, hit->text_len)) {
        return INLAY_UI_NONE;
    }

    uint32_t base_cold = 0u;
    if (hit->cold_count > 0u) {
        base_cold = inlay_ui_alloc_pool(s, s->tree.cold_visuals, s->tree.cold_visual_count,
                                        s->tree.cold_visual_cap, hit->cold_count, s->desc.max_nodes);
        if (base_cold == INLAY_UI_NONE) return INLAY_UI_NONE;
    }
    uint32_t base_extra = 0u;
    if (hit->extra_count > 0u) {
        base_extra = inlay_ui_alloc_pool(s, s->tree.core_extras, s->tree.core_extra_count,
                                         s->tree.core_extra_cap, hit->extra_count, s->desc.max_nodes);
        if (base_extra == INLAY_UI_NONE) {
            s->tree.cold_visual_count -= hit->cold_count;
            return INLAY_UI_NONE;
        }
    }

    const MemoBlobOffsets o = compute_memo_blob_offsets(hit->node_count, hit->cold_count,
                                                        hit->extra_count, hit->text_len);
    const uint8_t* blob = hit->blob;
    const auto* src_nodes = reinterpret_cast<const InlayUiNode*>(blob + o.nodes);
    const auto* src_ntext = reinterpret_cast<const TextSlice*>(blob + o.node_texts);
    const auto* src_styles = reinterpret_cast<const NodeStyle*>(blob + o.styles);
    const auto* src_xidx = reinterpret_cast<const uint32_t*>(blob + o.extra_idx);
    const auto* src_colds = reinterpret_cast<const ColdVisualStyle*>(blob + o.colds);
    const auto* src_extras = reinterpret_cast<const CoreNodeExtra*>(blob + o.extras);
    const char* src_text = reinterpret_cast<const char*>(blob + o.text);

    const uint32_t base_node = s->tree.node_count;
    const uint32_t base_text = s->tree.text_used;
    if (hit->text_len > 0u) {
        std::memcpy(s->tree.text + base_text, src_text, hit->text_len);
        s->tree.text_used += hit->text_len;
    }

    for (uint32_t i = 0u; i < hit->cold_count; ++i) {
        ColdVisualStyle c = src_colds[i];
        c.placeholder = memo_abs_slice(c.placeholder, base_text);
        c.src = memo_abs_slice(c.src, base_text);
        c.on_hover_action = memo_abs_slice(c.on_hover_action, base_text);
        c.on_focus_action = memo_abs_slice(c.on_focus_action, base_text);
        c.icon_name = memo_abs_slice(c.icon_name, base_text);
        c.trailing_icon_name = memo_abs_slice(c.trailing_icon_name, base_text);
        c.svg_path = memo_abs_slice(c.svg_path, base_text);
        c.value_str = memo_abs_slice(c.value_str, base_text);
        c.label_str = memo_abs_slice(c.label_str, base_text);
        s->tree.cold_visuals[base_cold + i] = c;
    }

    for (uint32_t i = 0u; i < hit->extra_count; ++i) {
        CoreNodeExtra cx = src_extras[i];
        cx.dbl_action = memo_abs_slice(cx.dbl_action, base_text);
        cx.rclick_action = memo_abs_slice(cx.rclick_action, base_text);
        cx.password_text = memo_abs_slice(cx.password_text, base_text);
        cx.submit_action = memo_abs_slice(cx.submit_action, base_text);
        cx.field_name = memo_abs_slice(cx.field_name, base_text);
        cx.form_reset_key = memo_abs_slice(cx.form_reset_key, base_text);
        cx.editor_ghost_text = memo_abs_slice(cx.editor_ghost_text, base_text);
        cx.field_error = memo_abs_slice(cx.field_error, base_text);
        cx.field_pattern = memo_abs_slice(cx.field_pattern, base_text);
        cx.default_val_str = memo_abs_slice(cx.default_val_str, base_text);
        cx.slot_props_json = memo_abs_slice(cx.slot_props_json, base_text);
        cx.a11y_label = memo_abs_slice(cx.a11y_label, base_text);
        cx.a11y_description = memo_abs_slice(cx.a11y_description, base_text);
        s->tree.core_extras[base_extra + i] = cx;
    }

    for (uint32_t i = 0u; i < hit->node_count; ++i) {
        InlayUiNode nd = src_nodes[i];
        if (nd.first_child != INLAY_UI_NONE) nd.first_child += base_node;
        if (nd.next_sibling != INLAY_UI_NONE) nd.next_sibling += base_node;
        const TextSlice nt = src_ntext[i];
        nd.text = nt.len ? EtchStr{s->tree.text + base_text + nt.off, nt.len, false} : EtchStr{};
        s->tree.nodes[base_node + i] = nd;

        NodeStyle st = src_styles[i];
        if (st.cold_idx != INLAY_UI_NONE) st.cold_idx += base_cold;
        st.action = memo_abs_slice(st.action, base_text);
        s->tree.styles[base_node + i] = st;

        const uint32_t xi = src_xidx[i];
        s->tree.node_extra_idx[base_node + i] = (xi != INLAY_UI_NONE) ? (xi + base_extra) : INLAY_UI_NONE;
    }

    s->tree.nodes[base_node].next_sibling = INLAY_UI_NONE;
    if (!hit->root_explicit_id) {
        s->tree.nodes[base_node].id = inlay_ui_hash_slot_id(sibling_slot, s->tree.nodes[base_node].kind);
    }
    s->tree.node_count += hit->node_count;
    if (hit->has_responsive) inlay_ui_note_responsive_cls(s);
    if (hit->uses_dir_cls) inlay_ui_note_dir_cls(s);
    hit->last_used = ++e->memo_cache_clock;
    s->memo_reused_nodes += hit->node_count;
    return base_node;
}

void inlay_ui_store_memo_native(InlaySurface* s, uint32_t memo_key, uint32_t memo_rev,
                                uint32_t node_start, uint32_t cold_start, uint32_t extra_start,
                                uint32_t text_start, uint32_t handler_start, uint32_t shadow_start,
                                uint32_t grad_start, uint32_t item_start, uint32_t grid_track_start,
                                uint32_t resp_hits_start, uint32_t dir_hits_start, bool root_explicit_id) noexcept {
    if (JS_HasException(s->js)) return;
    auto* e = ext(s);
    if (s->tree.node_count <= node_start) return;
    const uint32_t node_count = s->tree.node_count - node_start;
    const uint32_t cold_count = s->tree.cold_visual_count - cold_start;
    const uint32_t extra_count = s->tree.core_extra_count - extra_start;
    const uint32_t text_len = s->tree.text_used - text_start;
    if (node_count > kMaxMemoSubtreeNodes || text_len > kMaxMemoSubtreeText) return;
    if (s->tree.handler_count != handler_start || s->tree.shadow_pool_count != shadow_start ||
        s->tree.gradient_pool_count != grad_start || s->tree.item_pool_count != item_start ||
        s->tree.grid_track_count != grid_track_start) {
        return;
    }

    const uint32_t text_end = s->tree.text_used;
    const char* text_lo = s->tree.text ? (s->tree.text + text_start) : nullptr;
    const char* text_hi = s->tree.text ? (s->tree.text + text_end) : nullptr;
    for (uint32_t i = 0u; i < node_count; ++i) {
        const uint32_t ni = node_start + i;
        const auto& nd = s->tree.nodes[ni];
        const auto& st = s->tree.styles[ni];
        if (inlay_ui_is_ext_widget(nd.kind) || nd.kind == INLAY_UI_FORM) return;
        if (st.boundary_slot != 0u) return;
        if ((st.flags2 & kNf2Container) != 0u) return;
        if ((st.flags3 & (Nf3BoundText | Nf3HasSignalBind)) != 0u) return;
        if (st.ext_idx != INLAY_UI_NONE || st.handler != INLAY_UI_NONE) return;
        if (st.cold_idx != INLAY_UI_NONE && st.cold_idx < s->tree.cold_visual_count) {
            const auto& c = s->tree.cold_visuals[st.cold_idx];
            if (c.dnd_idx != INLAY_UI_NONE || c.on_key_handler != INLAY_UI_NONE || c.on_key_action.len > 0u ||
                c.on_text_handler != INLAY_UI_NONE || c.on_text_action.len > 0u) return;
        }
        if (nd.first_child != INLAY_UI_NONE && (nd.first_child < node_start || nd.first_child >= s->tree.node_count)) return;
        if (i > 0u && nd.next_sibling != INLAY_UI_NONE &&
            (nd.next_sibling < node_start || nd.next_sibling >= s->tree.node_count)) return;
        if (nd.text.length > 0u) {
            if (!text_lo || !nd.text.chars || nd.text.chars < text_lo ||
                size_t(text_hi - nd.text.chars) < nd.text.length) return;
        }
        if (!memo_slice_in_range(st.action, text_start, text_end)) return;
        if (st.cold_idx != INLAY_UI_NONE) {
            if (st.cold_idx < cold_start || st.cold_idx >= s->tree.cold_visual_count) return;
            const auto& c = s->tree.cold_visuals[st.cold_idx];
            if (c.on_hover_handler != INLAY_UI_NONE || c.on_focus_handler != INLAY_UI_NONE) return;
            if (c.shadow_count > 0u || c.gradient_idx != INLAY_UI_NONE ||
                c.grid_col_track_cnt > 0u || c.grid_row_track_cnt > 0u) return;
            if (!memo_slice_in_range(c.placeholder, text_start, text_end) ||
                !memo_slice_in_range(c.src, text_start, text_end) ||
                !memo_slice_in_range(c.on_hover_action, text_start, text_end) ||
                !memo_slice_in_range(c.on_focus_action, text_start, text_end) ||
                !memo_slice_in_range(c.icon_name, text_start, text_end) ||
                !memo_slice_in_range(c.trailing_icon_name, text_start, text_end) ||
                !memo_slice_in_range(c.svg_path, text_start, text_end) ||
                !memo_slice_in_range(c.value_str, text_start, text_end) ||
                !memo_slice_in_range(c.label_str, text_start, text_end)) {
                return;
            }
        }
        const uint32_t xi = s->tree.node_extra_idx[ni];
        if (xi != INLAY_UI_NONE) {
            if (xi < extra_start || xi >= s->tree.core_extra_count) return;
            const auto& cx = s->tree.core_extras[xi];
            if (cx.dbl_handler != INLAY_UI_NONE || cx.rclick_handler != INLAY_UI_NONE ||
                cx.submit_handler != INLAY_UI_NONE || cx.invalid_handler != INLAY_UI_NONE ||
                cx.long_press_handler != INLAY_UI_NONE || cx.long_press_action.len > 0u ||
                cx.tab_badge.len > 0u || cx.navigation_actions != INLAY_UI_NONE) {
                return;
            }
            if (!memo_slice_in_range(cx.dbl_action, text_start, text_end) ||
                !memo_slice_in_range(cx.rclick_action, text_start, text_end) ||
                !memo_slice_in_range(cx.password_text, text_start, text_end) ||
                !memo_slice_in_range(cx.submit_action, text_start, text_end) ||
                !memo_slice_in_range(cx.field_name, text_start, text_end) ||
                !memo_slice_in_range(cx.form_reset_key, text_start, text_end) ||
                !memo_slice_in_range(cx.editor_ghost_text, text_start, text_end) ||
                !memo_slice_in_range(cx.field_error, text_start, text_end) ||
                !memo_slice_in_range(cx.field_pattern, text_start, text_end) ||
                !memo_slice_in_range(cx.default_val_str, text_start, text_end) ||
                !memo_slice_in_range(cx.slot_props_json, text_start, text_end) ||
                !memo_slice_in_range(cx.a11y_label, text_start, text_end) ||
                !memo_slice_in_range(cx.a11y_description, text_start, text_end)) {
                return;
            }
        }
    }

    const MemoBlobOffsets o = compute_memo_blob_offsets(node_count, cold_count, extra_count, text_len);
    if (o.total > kMaxMemoCacheTotalBytes) return;
    auto* blob = static_cast<uint8_t*>(SDL_malloc(o.total));
    if (!blob) return;

    auto* dst_nodes = reinterpret_cast<InlayUiNode*>(blob + o.nodes);
    auto* dst_ntext = reinterpret_cast<TextSlice*>(blob + o.node_texts);
    auto* dst_styles = reinterpret_cast<NodeStyle*>(blob + o.styles);
    auto* dst_xidx = reinterpret_cast<uint32_t*>(blob + o.extra_idx);
    auto* dst_colds = reinterpret_cast<ColdVisualStyle*>(blob + o.colds);
    auto* dst_extras = reinterpret_cast<CoreNodeExtra*>(blob + o.extras);
    char* dst_text = reinterpret_cast<char*>(blob + o.text);

    if (text_len > 0u) {
        std::memcpy(dst_text, s->tree.text + text_start, text_len);
    }
    for (uint32_t i = 0u; i < cold_count; ++i) {
        ColdVisualStyle c = s->tree.cold_visuals[cold_start + i];
        c.placeholder = memo_rel_slice(c.placeholder, text_start);
        c.src = memo_rel_slice(c.src, text_start);
        c.on_hover_action = memo_rel_slice(c.on_hover_action, text_start);
        c.on_focus_action = memo_rel_slice(c.on_focus_action, text_start);
        c.icon_name = memo_rel_slice(c.icon_name, text_start);
        c.trailing_icon_name = memo_rel_slice(c.trailing_icon_name, text_start);
        c.svg_path = memo_rel_slice(c.svg_path, text_start);
        c.value_str = memo_rel_slice(c.value_str, text_start);
        c.label_str = memo_rel_slice(c.label_str, text_start);
        dst_colds[i] = c;
    }
    for (uint32_t i = 0u; i < extra_count; ++i) {
        CoreNodeExtra cx = s->tree.core_extras[extra_start + i];
        cx.dbl_action = memo_rel_slice(cx.dbl_action, text_start);
        cx.rclick_action = memo_rel_slice(cx.rclick_action, text_start);
        cx.password_text = memo_rel_slice(cx.password_text, text_start);
        cx.submit_action = memo_rel_slice(cx.submit_action, text_start);
        cx.field_name = memo_rel_slice(cx.field_name, text_start);
        cx.form_reset_key = memo_rel_slice(cx.form_reset_key, text_start);
        cx.editor_ghost_text = memo_rel_slice(cx.editor_ghost_text, text_start);
        cx.field_error = memo_rel_slice(cx.field_error, text_start);
        cx.field_pattern = memo_rel_slice(cx.field_pattern, text_start);
        cx.default_val_str = memo_rel_slice(cx.default_val_str, text_start);
        cx.slot_props_json = memo_rel_slice(cx.slot_props_json, text_start);
        cx.a11y_label = memo_rel_slice(cx.a11y_label, text_start);
        cx.a11y_description = memo_rel_slice(cx.a11y_description, text_start);
        dst_extras[i] = cx;
    }
    for (uint32_t i = 0u; i < node_count; ++i) {
        const uint32_t ni = node_start + i;
        InlayUiNode nd = s->tree.nodes[ni];
        if (nd.first_child != INLAY_UI_NONE) nd.first_child -= node_start;
        if (i == 0u) nd.next_sibling = INLAY_UI_NONE;
        else if (nd.next_sibling != INLAY_UI_NONE) nd.next_sibling -= node_start;
        dst_ntext[i] = nd.text.length > 0u
            ? TextSlice{static_cast<uint32_t>(nd.text.chars - text_lo), nd.text.length}
            : TextSlice{};
        nd.text = {};
        dst_nodes[i] = nd;

        NodeStyle st = s->tree.styles[ni];
        if (st.cold_idx != INLAY_UI_NONE) st.cold_idx -= cold_start;
        st.action = memo_rel_slice(st.action, text_start);
        st.boundary_slot = 0u;
        dst_styles[i] = st;

        const uint32_t xi = s->tree.node_extra_idx[ni];
        dst_xidx[i] = (xi != INLAY_UI_NONE) ? (xi - extra_start) : INLAY_UI_NONE;
    }

    if (!e->memo_cache) {
        if (!inlay_grow_pod(e->memo_cache, e->memo_cache_cap, kMemoCacheInitCap,
                            kMemoCacheInitCap, kMemoCacheHardCap)) {
            SDL_free(blob);
            return;
        }
        std::memset(e->memo_cache, 0, size_t(e->memo_cache_cap) * sizeof(MemoNativeEntry));
    }
    MemoNativeEntry* slot = nullptr;
    for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
        if (e->memo_cache[i].blob && e->memo_cache[i].memo_key == memo_key) {
            slot = &e->memo_cache[i];
            e->memo_cache_bytes -= slot->blob_bytes;
            SDL_free(slot->blob);
            *slot = {};
            break;
        }
        if (!e->memo_cache[i].blob && !slot) {
            slot = &e->memo_cache[i];
        }
    }
    while (e->memo_cache_bytes + o.total > kMaxMemoCacheTotalBytes) {
        uint32_t lru = e->memo_cache_cap;
        for (uint32_t i = 0u; i < e->memo_cache_cap; ++i) {
            if (!e->memo_cache[i].blob) continue;
            if (lru == e->memo_cache_cap || e->memo_cache[i].last_used < e->memo_cache[lru].last_used) {
                lru = i;
            }
        }
        if (lru == e->memo_cache_cap) break;
        e->memo_cache_bytes -= e->memo_cache[lru].blob_bytes;
        SDL_free(e->memo_cache[lru].blob);
        e->memo_cache[lru] = {};
        if (!slot) slot = &e->memo_cache[lru];
    }
    if (!slot) {
        if (e->memo_cache_cap < kMemoCacheHardCap) {
            const uint32_t old_cap = e->memo_cache_cap;
            if (inlay_grow_pod(e->memo_cache, e->memo_cache_cap, old_cap + 1u,
                               kMemoCacheInitCap, kMemoCacheHardCap)) {
                std::memset(e->memo_cache + old_cap, 0,
                            size_t(e->memo_cache_cap - old_cap) * sizeof(MemoNativeEntry));
                slot = &e->memo_cache[old_cap];
            }
        }
        if (!slot) {
            uint32_t victim = 0u;
            for (uint32_t i = 1u; i < e->memo_cache_cap; ++i) {
                if (e->memo_cache[i].last_used < e->memo_cache[victim].last_used) {
                    victim = i;
                }
            }
            slot = &e->memo_cache[victim];
            e->memo_cache_bytes -= slot->blob_bytes;
            SDL_free(slot->blob);
            *slot = {};
        }
    }
    *slot = {
        memo_key,
        memo_rev,
        ++e->memo_cache_clock,
        node_count,
        cold_count,
        extra_count,
        text_len,
        current_bp_bucket(s),
        root_explicit_id,
        s->tree.responsive_cls_hits > resp_hits_start,
        s->tree.dir_cls_hits > dir_hits_start,
        static_cast<uint8_t>(ext(s)->build_is_rtl),
        blob,
        o.total
    };
    e->memo_cache_bytes += o.total;
}

extern "C" {

INLAY_API bool inlay_surface_load_bundle(InlaySurface* s, const void* bytes, size_t size_bytes) {
    if (!s || s->running || s->drawing || !bytes) return false;
    RegisteredModuleSet modules = {};
    BundleAssetSet assets = {};
    EtchStr entry = {};
    char name[inlay_bundle::max_name_bytes + 1u] = {};
    bool pretranspiled = false;
    EtchStr source_map = {};
    if (!parse_bundle(static_cast<const unsigned char*>(bytes), size_bytes, modules, assets, entry, name,
                      pretranspiled, source_map)) {
        inlay_ui_free_modules(modules);
        inlay_ui_free_bundle_assets(s->etch, assets);
        inlay_ui_record_reload_error(s, "Invalid Inlay bundle");
        return false;
    }

    auto* e = ext(s);
    RegisteredFontFamily* staged_fonts = nullptr;
    uint32_t staged_font_count = 0u, staged_font_cap = 0u;
    uint16_t* staged_slots = nullptr;
    uint32_t staged_slot_count = 0u, staged_slot_cap = 0u;

    for (uint32_t i = 0u; i < assets.count; ++i) {
        const auto& a = assets.items[i];
        if (a.kind != inlay_bundle::RecordFont || !s->etch) continue;
        uint16_t hint = uint16_t(ETCH_INVALID_FONT);
        if (e->free_bundle_font_slot_count > 0u) {
            hint = e->free_bundle_font_slots[--e->free_bundle_font_slot_count];
        }
        const uint16_t fid = etch_load_font_memory(s->etch, a.data, a.data_len, hint, 0);
        if (fid == uint16_t(ETCH_INVALID_FONT)) {
            if (hint != uint16_t(ETCH_INVALID_FONT)) recycle_bundle_font_slots(e, &hint, 1u);
            continue;
        }
        if (inlay_grow_pod(staged_slots, staged_slot_cap, staged_slot_count + 1u, 8u, 256u)) {
            staged_slots[staged_slot_count++] = fid;
        }
        (void)append_bundle_font_alias(staged_fonts, staged_font_count, staged_font_cap, a.name, a.name_len, fid);
        uint32_t slash = 0u;
        for (uint32_t j = 0u; j < a.name_len; ++j) {
            if (a.name[j] == '/') slash = j + 1u;
        }
        uint32_t dot = a.name_len;
        for (uint32_t j = a.name_len; j > slash; --j) {
            if (a.name[j - 1u] == '.') { dot = j - 1u; break; }
        }
        if (dot > slash) {
            (void)append_bundle_font_alias(staged_fonts, staged_font_count, staged_font_cap,
                                           a.name + slash, dot - slash, fid);
        }
    }

    const uint64_t start = SDL_GetPerformanceCounter();
    const bool reloading = s->loaded;
    const bool ok = load_script(s, entry, source_map.length ? "inlay:app" : name, reloading, pretranspiled,
                                &modules, staged_fonts, staged_font_count, source_map);
    inlay_ui_free_modules(modules);
    if (ok) {
        if (s->media_policy.read == inlay_ui_read_bundle_media) inlay_ui_sweep_media(s, true);
        inlay_ui_free_bundle_assets(s->etch, e->bundle_assets);
        e->bundle_assets = assets;
        recycle_bundle_font_slots(e, e->active_bundle_font_slots, e->active_bundle_font_slot_count);
        SDL_free(e->active_bundle_font_slots);
        e->active_bundle_font_slots = staged_slots;
        e->active_bundle_font_slot_count = staged_slot_count;
        e->active_bundle_font_slot_cap = staged_slot_cap;
        SDL_free(e->bundle_fonts);
        e->bundle_fonts = staged_fonts;
        e->bundle_font_count = staged_font_count;
        e->bundle_font_cap = staged_font_cap;
    } else {
        inlay_ui_free_bundle_assets(s->etch, assets);
        recycle_bundle_font_slots(e, staged_slots, staged_slot_count);
        SDL_free(staged_slots);
        SDL_free(staged_fonts);
    }
    if (reloading) {
        ++s->stats.reloads;
        s->stats.last_reload_ms = double(SDL_GetPerformanceCounter() - start) * 1000.0 / s->frequency;
        s->stats.last_reload_total_ms = s->stats.last_reload_ms;
    }
    return ok;
}

INLAY_API bool inlay_surface_load_bundle_file(InlaySurface* s, const char* path) {
    if (!s || s->running || s->drawing || !path || !path[0]) return false;
    SDL_IOStream* io = SDL_IOFromFile(path, "rb");
    if (!io) {
        inlay_ui_record_reload_error(s, "Inlay bundle could not be opened");
        return false;
    }
    const Sint64 size = SDL_GetIOSize(io);
    void* bytes = size >= Sint64(inlay_bundle::header_bytes) && size <= Sint64(inlay_bundle::max_bundle_bytes)
        ? SDL_malloc(static_cast<size_t>(size)) : nullptr;
    const bool read = bytes && SDL_ReadIO(io, bytes, static_cast<size_t>(size)) == static_cast<size_t>(size);
    SDL_CloseIO(io);
    if (!read) inlay_ui_record_reload_error(s, "Inlay bundle could not be read");
    const bool ok = read && inlay_surface_load_bundle(s, bytes, static_cast<size_t>(size));
    SDL_free(bytes);
    return ok;
}

INLAY_API uint32_t inlay_transpile_tsx(EtchStr source, EtchStr filename, char* out_buf, uint32_t cap,
                                     char* err_buf, uint32_t err_cap) {
    if (err_buf && err_cap) err_buf[0] = '\0';
    if ((source.length && !source.chars) || source.length > kMaxScriptBytes ||
        (filename.length && !filename.chars) || filename.length > 1023u || (!out_buf && cap)) {
        if (err_buf && err_cap) SDL_strlcpy(err_buf, "Invalid transpiler arguments", err_cap);
        return UINT32_MAX;
    }
    char name[1024] = {};
    if (filename.length) std::memcpy(name, filename.chars, filename.length);
    char* transformed = nullptr;
    size_t transformed_cap = 0u;
    size_t length = 0u;
    const bool ok = inlay_jsx_transpile(source.chars, source.length, name, &transformed, &transformed_cap,
                                        &length, err_buf, err_cap);
    if (!transformed) length = source.length;
    if (ok && out_buf && cap > length) {
        if (length) std::memmove(out_buf, transformed ? transformed : source.chars, length);
        out_buf[length] = '\0';
    } else if (out_buf && cap) {
        out_buf[0] = '\0';
    }
    SDL_free(transformed);
    return ok ? static_cast<uint32_t>(length) : UINT32_MAX;
}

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
