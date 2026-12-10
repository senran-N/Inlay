#include "inlay-hook-snapshot.h"
#include <cstdio>
#include <cstring>

namespace {
struct Deadline { unsigned calls; };
int stop_at_seven(JSContext*, void* opaque) {
    return ++static_cast<Deadline*>(opaque)->calls == 7;
}
JSValue eval(JSContext* ctx, const char* code) {
    return JS_Eval(ctx, code, std::strlen(code), "<snapshot contract>", JS_EVAL_TYPE_GLOBAL);
}
bool truth(JSContext* ctx, const char* code) {
    JSValue value = eval(ctx, code);
    const bool result = !JS_IsException(value) && JS_ToBool(ctx, value) == 1;
    JS_FreeValue(ctx, value);
    return result;
}
void clear_error(JSContext* ctx) {
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
}
bool check(bool condition, const char* description) {
    if (!condition)
        std::fprintf(stderr, "FAIL: %s\n", description);
    return condition;
}
bool check_writer(JSContext* live, JSContext* staged) {
    // A getter inherited through an array hole is nested inside a Map. Only the
    // snapshot is data-only. The public QuickJS writer must still resolve it.
    JSValue hooks = eval(live, R"JS(
        globalThis.reads = 0;
        const inherited = Object.create(Array.prototype, {
            0: {get() { ++reads; return 41; }, configurable:true}
        });
        const a = new Array(1);
        Object.setPrototypeOf(a, inherited);
        const plain = new Array(1);
        Object.setPrototypeOf(plain, Object.create(Array.prototype, {0:{value:17}}));
        const rows = Array.from({length:2200}, (_, i) => ({i}));
        ({App:{keep:rows, computed:new Map([["row", a]]), alias:rows, plain}})
    )JS");
    if (JS_IsException(hooks))
        return check(false, "build fixture");
    size_t length = 0;
    uint8_t* bytes = JS_WriteObject(live, &length, hooks, JS_WRITE_OBJ_REFERENCE);
    bool ok = check(bytes && length && truth(live, "reads === 1"), "stock writer resolves inherited index");
    JSValue copied = bytes ? JS_ReadObject(staged, bytes, length, JS_READ_OBJ_REFERENCE) : JS_EXCEPTION;
    js_free(live, bytes);
    JSValue global = JS_GetGlobalObject(staged);
    ok &= check(!JS_IsException(copied) &&
                    JS_SetPropertyStr(staged, global, "stock", JS_DupValue(staged, copied)) >= 0 &&
                    truth(staged, "stock.App.computed.get('row')[0]===41 && stock.App.keep===stock.App.alias"),
                "stock format and reader keep resolved data and identity");
    JS_FreeValue(staged, copied);
    Deadline clock{};
    JS_SetInterruptHandler(JS_GetRuntime(live), stop_at_seven, &clock);
    JSValue stopped = inlay_qjs_snapshot_hooks(live, staged, hooks, 262144);
    JS_SetInterruptHandler(JS_GetRuntime(live), nullptr, nullptr);
    ok &= check(JS_IsException(stopped) && clock.calls >= 7, "interrupt during actual graph traversal");
    JS_FreeValue(staged, stopped);
    clear_error(live); clear_error(staged);
    JSValue result = inlay_qjs_snapshot_hooks(live, staged, hooks, 262144);
    ok &= check(!JS_IsException(result) &&
                    JS_SetPropertyStr(staged, global, "seed", JS_DupValue(staged, result)) >= 0 &&
                    truth(staged, "!Object.hasOwn(seed.App,'computed') && seed.App.keep===seed.App.alias "
                                  "&& seed.App.keep[2199].i===2199 && seed.App.plain[0]===17") &&
                    truth(live, "reads === 1 && rows[2199].i===2199"),
                "retry intact VMs; omit nested inherited getter without running it or losing sibling aliases");
    JS_FreeValue(staged, result);
    JS_FreeValue(staged, global);
    JS_FreeValue(live, hooks);
    return ok;
}
} // namespace

int main() {
    JSRuntime* a = JS_NewRuntime();
    JSRuntime* b = JS_NewRuntime();
    JSContext* live = a ? JS_NewContext(a) : nullptr;
    JSContext* staged = b ? JS_NewContext(b) : nullptr;
    const bool ok = live && staged && check_writer(live, staged);
    if (staged) JS_FreeContext(staged);
    if (live) JS_FreeContext(live);
    if (b) JS_FreeRuntime(b);
    if (a) JS_FreeRuntime(a);
    return ok ? 0 : 1;
}
