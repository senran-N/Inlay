#include "inlay_release_graph.h"
#include "inlay_grid.h"
#include "inlay_rich.h"
#include "../src/inlay_bundle_format.h"
#include <inlay/inlay_c.h>
#include <SDL3/SDL.h>
#include <quickjs.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
constexpr size_t cap = inlay_bundle::max_name_bytes + 1;
using Inputs = InlayReleaseInputs;
const char* builtin_source(const char* spec) {
    if(!std::strcmp(spec,"inlay:grid"))return inlay_grid_module;
    if(!std::strcmp(spec,"inlay:rich"))return inlay_rich_module;
    return nullptr;
}

// Match the runtime's project-relative ESM names, including its exact-before-extension ordering.
// No shell, Node resolver or evaluation of the app is involved.
char* resolve(JSContext* ctx, const char* base, const char* spec, void* opaque) {
    auto& in = *static_cast<Inputs*>(opaque);
    if(builtin_source(spec))return js_strdup(ctx,spec);
    char path[cap]{};
    const bool relative = !std::strncmp(spec, "./", 2) || !std::strncmp(spec, "../", 3);
    size_t n = 0;
    if (relative) {
        const char* slash = std::strrchr(base, '/');
        if (slash) {
            n = size_t(slash - base);
            if (n >= cap) return nullptr;
            std::memcpy(path, base, n);
        }
    }
    for (const char* p = spec; *p;) {
        const char* end = std::strchr(p, '/');
        const size_t k = end ? size_t(end - p) : std::strlen(p);
        if (relative && k == 2 && p[0] == '.' && p[1] == '.') {
            if (!n) break;
            while (n && path[n - 1] != '/') --n;
            if (n) --n;
        } else if (!relative || (k && !(k == 1 && *p == '.'))) {
            if (n) {
                if (n >= cap - 1) break;
                path[n++] = '/';
            }
            if (!k || k >= cap - n) break;
            std::memcpy(path + n, p, k);
            n += k;
        }
        if (end) { p = end + 1; continue; }
        if (n) {
            for (const char* ext : {"", ".tsx", ".ts", ".jsx", ".js", ".json"}) {
                const size_t extra = std::strlen(ext);
                if (n >= cap || extra >= cap - n) continue;
                std::memcpy(path + n, ext, extra + 1);
                if (in.exists(in.owner, path)) return js_strdup(ctx, path);
            }
        }
        break;
    }
    JS_ThrowReferenceError(ctx, "%s: cannot resolve '%s'", base, spec);
    return nullptr;
}

int json_init(JSContext*, JSModuleDef*) { return 0; }
JSModuleDef* load(JSContext* ctx, const char* name, void* opaque) {
    auto& in = *static_cast<Inputs*>(opaque);
    if(const char* source=builtin_source(name)){
        const JSValue def=JS_Eval(ctx,source,std::strlen(source),name,JS_EVAL_TYPE_MODULE|JS_EVAL_FLAG_COMPILE_ONLY);
        if(JS_IsException(def))return nullptr;
        auto* module=static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(def));
        JS_FreeValue(ctx,def);return module;
    }
    char* bytes = nullptr;
    size_t size = 0;
    if (in.record(in.owner, name) != inlay_bundle::RecordModule || !in.read(in.owner, name, &bytes, &size)) {
        JS_ThrowReferenceError(ctx, "cannot read release module '%s'", name);
        return nullptr;
    }
    JSModuleDef* module = nullptr;
    const char* ext = std::strrchr(name, '.');
    if (ext && !SDL_strcasecmp(ext, ".json")) {
        const JSValue value = JS_ParseJSON(ctx, bytes, size, name);
        if (!JS_IsException(value)) {
            module = JS_NewCModule(ctx, name, json_init);
            if (module && JS_AddModuleExport(ctx, module, "default") < 0) module = nullptr;
        }
        JS_FreeValue(ctx, value);
    } else {
        const EtchStr source{bytes, uint32_t(size), true}, filename{name, uint32_t(std::strlen(name)), true};
        char error[512]{};
        const uint32_t len = inlay_transpile_tsx(source, filename, nullptr, 0, error, sizeof(error));
        char* js = len <= inlay_bundle::max_source_bytes && !error[0] ? static_cast<char*>(SDL_malloc(size_t(len) + 1)) : nullptr;
        if (js && inlay_transpile_tsx(source, filename, js, len + 1, error, sizeof(error)) == len && !error[0]) {
            const JSValue def = JS_Eval(ctx, js, len, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
            if (!JS_IsException(def)) module = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(def));
            JS_FreeValue(ctx, def);
        } else JS_ThrowSyntaxError(ctx, "%s: %s", name, error[0] ? error : "cannot lower module");
        SDL_free(js);
    }
    SDL_free(bytes);
    return module;
}

// Explicit roots for lazy imports and host-resolved resources, whose names may be computed.
bool extra_roots(JSContext* ctx, Inputs& in) {
    constexpr char manifest[] = "inlay.release.json";
    if (!in.exists(in.owner, manifest)) return true;
    char* bytes = nullptr; size_t size = 0;
    if (!in.read(in.owner, manifest, &bytes, &size)) return false;
    const JSValue paths = JS_ParseJSON(ctx, bytes, size, manifest);
    SDL_free(bytes);
    bool ok = !JS_IsException(paths) && JS_IsArray(paths);
    uint32_t count = 0;
    if (ok) {
        const JSValue length = JS_GetPropertyStr(ctx, paths, "length");
        ok = JS_ToUint32(ctx, &count, length) == 0 && count <= inlay_bundle::max_records;
        JS_FreeValue(ctx, length);
    }
    if (!ok) std::fprintf(stderr, "%s must contain an array of release paths\n", manifest);
    for (uint32_t i = 0; ok && i < count; ++i) {
        const JSValue item = JS_GetPropertyUint32(ctx, paths, i);
        size_t chars = 0;
        const char* name = JS_IsString(item) ? JS_ToCStringLen(ctx, &chars, item) : nullptr;
        const uint32_t kind = name && chars && chars == std::strlen(name) ? in.record(in.owner, name) : UINT32_MAX;
        ok = kind != UINT32_MAX;
        if (!ok) std::fprintf(stderr, "%s[%u]: cannot include release path '%s'\n",
                              manifest, i, name ? name : "(not a string)");
        else if (kind == inlay_bundle::RecordModule) {
            // A synthetic static import goes through the compiler's interned module table.
            // Never evaluate a module to discover its dependencies.
            const JSValue quoted = JS_JSONStringify(ctx, item, JS_UNDEFINED, JS_UNDEFINED);
            const char* literal = JS_ToCString(ctx, quoted);
            char* source = nullptr;
            const int n = literal ? SDL_asprintf(&source, "import %s;", literal) : -1;
            JSValue unit = n > 0 ? JS_Eval(ctx, source, size_t(n), "<release>", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY) : JS_EXCEPTION;
            ok = !JS_IsException(unit);
            SDL_free(source);
            JS_FreeValue(ctx, unit);
            JS_FreeCString(ctx, literal);
            JS_FreeValue(ctx, quoted);
        }
        JS_FreeCString(ctx, name);
        JS_FreeValue(ctx, item);
    }
    JS_FreeValue(ctx, paths);
    return ok;
}
}

bool inlay_collect_release(const char* entry, const Inputs& inputs) noexcept {
    Inputs in = inputs;
    JSRuntime* rt = JS_NewRuntime();
    if (!rt) return false;
    JS_SetMemoryLimit(rt, size_t(128)*1024*1024);
    JSContext* ctx = JS_NewContext(rt);
    bool ok = false;
    if (ctx) {
        JS_SetModuleLoaderFunc(rt, resolve, load, &in);
        ok = (!entry || load(ctx, entry, &in)) && extra_roots(ctx, in);
        if (!ok && JS_HasException(ctx)) {
            JSValue error = JS_GetException(ctx);
            const char* detail = JS_ToCString(ctx, error);
            std::fprintf(stderr, "inlay-dev bundle: %s\n", detail ? detail : "could not link modules");
            JS_FreeCString(ctx, detail);
            JS_FreeValue(ctx, error);
        }
        JS_FreeContext(ctx);
    }
    JS_FreeRuntime(rt);
    return ok;
}
