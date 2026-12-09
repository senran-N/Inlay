#include "inlay_ui_internal.h"

namespace {
struct Segment {
    uint32_t line, column;
    int32_t source;
    uint32_t original_line, original_column;
};
constexpr int base64(char c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}
bool delta(const char*& p, const char* end, uint32_t& current) {
    uint32_t value = 0;
    for (unsigned shift = 0; shift < 32 && p != end; shift += 5) {
        const int digit = base64(*p++);
        if (digit < 0 || (shift == 30 && digit > 3)) return false;
        value |= uint32_t(digit & 31) << shift;
        if ((digit & 32) == 0) {
            if (value == 1u) return false;
            const int64_t next = int64_t(current) + ((value & 1) ? -int64_t(value >> 1) : int64_t(value >> 1));
            if (next < 0 || next > INT32_MAX) return false;
            current = static_cast<uint32_t>(next);
            return true;
        }
    }
    return false;
}
bool decode(JSContext* js, const char* p, size_t size, uint32_t sources, uint32_t names, Segment*& segments,
            uint32_t& count) {
    const char* end = p + size;
    uint32_t entries = 0;
    bool start = true;
    for (const char* q = p; q != end; ++q) {
        const bool separator = *q == ',' || *q == ';';
        entries += start && !separator;
        start = separator;
    }
    if (entries) {
        segments = static_cast<Segment*>(js_malloc(js, size_t(entries) * sizeof(Segment)));
        if (!segments) return false;
    }
    uint32_t line = 0, column = 0, source = 0, original_line = 0, original_column = 0, name = 0;
    while (p < end) {
        if (*p == ';') {
            ++line;
            column = 0;
            ++p;
            continue;
        }
        const uint32_t prev = column;
        if (!delta(p, end, column) || column < prev) return false;
        Segment seg{line, column, -1, 0, 0};
        if (p < end && *p != ',' && *p != ';') {
            if (!delta(p, end, source) || source >= sources || !delta(p, end, original_line) ||
                !delta(p, end, original_column))
                return false;
            seg.source = static_cast<int32_t>(source);
            seg.original_line = original_line;
            seg.original_column = original_column;
            if (p < end && *p != ',' && *p != ';' && (!delta(p, end, name) || name >= names)) return false;
        }
        if (p < end && *p != ',' && *p != ';') return false;
        segments[count++] = seg;
        if (p < end && *p == ',') {
            ++p;
            if (p == end || *p == ';') return false;
        }
    }
    return true;
}
struct DecodedMap {
    JSRuntime* runtime;
    Segment* segments;
    uint32_t count;
};
void free_map(void* data) {
    auto* map = static_cast<DecodedMap*>(data);
    js_free_rt(map->runtime, map->segments);
    js_free_rt(map->runtime, map);
}

JSValue original_position(JSContext* js, JSValueConst, int argc, JSValueConst* args, int, void* data) {
    uint32_t line = 0, column = 0;
    if (argc != 2 || JS_ToUint32(js, &line, args[0]) || JS_ToUint32(js, &column, args[1]) || !line || !column)
        return JS_NULL;
    const auto* map = static_cast<const DecodedMap*>(data);
    const auto* segments = map->segments;
    size_t lo = 0, hi = map->count;
    while (lo < hi) {
        const size_t m = lo + (hi - lo) / 2;
        const auto& s = segments[m];
        if (s.line < line - 1u || (s.line == line - 1u && s.column <= column - 1u))
            lo = m + 1;
        else
            hi = m;
    }
    if (!lo || segments[lo - 1].line != line - 1 || segments[lo - 1].source < 0) return JS_NULL;
    const auto& s = segments[lo - 1];
    JSValue tuple = JS_NewArray(js);
    if (JS_IsException(tuple)) return tuple;
    if (JS_SetPropertyUint32(js, tuple, 0, JS_NewUint32(js, uint32_t(s.source))) < 0 ||
        JS_SetPropertyUint32(js, tuple, 1, JS_NewUint32(js, s.original_line + 1u)) < 0 ||
        JS_SetPropertyUint32(js, tuple, 2, JS_NewUint32(js, s.original_column + 1u)) < 0) {
        JS_FreeValue(js, tuple);
        return JS_EXCEPTION;
    }
    return tuple;
}
bool array_size(JSContext* js, JSValueConst v, uint32_t& n) {
    if (!JS_IsArray(v)) return false;
    const JSValue len = JS_GetPropertyStr(js, v, "length");
    const bool ok = JS_ToUint32(js, &n, len) == 0;
    JS_FreeValue(js, len);
    return ok;
}
} // namespace

// Install only in the candidate VM. A rejected reload releases its decoded segments with the candidate.
bool inlay_ui_install_source_map(JSContext* js, const char* json, size_t size) {
    JSValue map = JS_ParseJSON(js, json, size, "<source map>");
    if (JS_IsException(map)) return false;
    JSValue file = JS_GetPropertyStr(js, map, "file"), sources = JS_GetPropertyStr(js, map, "sources");
    JSValue names = JS_GetPropertyStr(js, map, "names"), mappings = JS_GetPropertyStr(js, map, "mappings");
    JSValue version = JS_GetPropertyStr(js, map, "version");
    uint32_t src_count = 0, name_count = 0;
    double version_number = 0;
    bool ok = JS_IsNumber(version) && JS_ToFloat64(js, &version_number, version) == 0 &&
              version_number == 3.0 && JS_IsString(file) && JS_IsString(mappings) &&
              array_size(js, sources, src_count) &&
              (JS_IsUndefined(names) || array_size(js, names, name_count));
    for (uint32_t i = 0; ok && i < src_count; ++i) {
        JSValue src = JS_GetPropertyUint32(js, sources, i);
        ok = JS_IsString(src);
        JS_FreeValue(js, src);
    }
    size_t len = 0;
    const char* p = ok ? JS_ToCStringLen(js, &len, mappings) : nullptr;
    Segment* segments = nullptr;
    uint32_t count = 0;
    if (!ok && !JS_HasException(js)) JS_ThrowSyntaxError(js, "Invalid Source Map v3 fields");
    ok = p && decode(js, p, len, src_count, name_count, segments, count);
    if (!ok && !JS_HasException(js))
        JS_ThrowSyntaxError(js, "Invalid Source Map v3 mappings after segment %u", count);
    if (p) JS_FreeCString(js, p);
    if (ok) {
        auto* decoded = static_cast<DecodedMap*>(js_malloc(js, sizeof(DecodedMap)));
        if (!decoded) {
            JS_ThrowOutOfMemory(js);
            ok = false;
        } else {
            *decoded = {JS_GetRuntime(js), segments, count};
            segments = nullptr;
            const JSValue lookup = JS_NewCClosure(js, original_position, nullptr, free_map, 2, 0, decoded);
            if (JS_IsException(lookup)) free_map(decoded);
            constexpr char install[] =
                "((locate,generated,sources,root)=>{Error.prepareStackTrace=(_,frames)=>frames.map(f=>{"
                "const file=f.getFileName(),line=f.getLineNumber(),column=f.getColumnNumber();"
                "const hit=file===generated&&locate(line,column);"
                "const "
                "pos=hit?((root?root.replace(/\\/?$/,'/"
                "'):'')+sources[hit[0]]+':'+hit[1]+':'+hit[2]):(file?(file+':'+line+':'+column):'native');"
                "return '    at '+(f.getFunctionName()||'<anonymous>')+' ('+pos+')\\n';}).join('');})";
            const JSValue fn = JS_Eval(js, install, sizeof(install) - 1, "<source map>", JS_EVAL_TYPE_GLOBAL);
            JSValue res = JS_EXCEPTION;
            JSValue root = JS_GetPropertyStr(js, map, "sourceRoot");
            JSValue args[] = {lookup, file, sources, root};
            if (!JS_IsException(fn) && !JS_IsException(lookup) &&
                (JS_IsUndefined(root) || JS_IsNull(root) || JS_IsString(root)))
                res = JS_Call(js, fn, JS_UNDEFINED, 4, args);
            JS_FreeValue(js, root);
            ok = !JS_IsException(res);
            JS_FreeValue(js, res);
            JS_FreeValue(js, fn);
            JS_FreeValue(js, lookup);
        }
    }
    js_free(js, segments);
    JS_FreeValue(js, file);
    JS_FreeValue(js, sources);
    JS_FreeValue(js, names);
    JS_FreeValue(js, mappings);
    JS_FreeValue(js, version);
    JS_FreeValue(js, map);
    if (!ok && !JS_HasException(js)) JS_ThrowSyntaxError(js, "Invalid Source Map v3");
    return ok;
}
