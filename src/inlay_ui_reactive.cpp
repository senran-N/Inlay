#include "inlay_ui_internal.h"

namespace {
constexpr const char* api[] = {
    "createSignal", "createMemo", "createEffect", "useSignal", "useSignalEffect", "batchSignals"
};

constexpr char graph[] = R"JS(
(function(G, patch, project, rendering) {
    const queued = [], bindings = [], writes = [];
    const direct = new WeakMap();
    const root = {kind:'root', sources:[], used:0, dirty:false};
    const token = Symbol('signal batch');
    let active = rendering ? root : null;
    let depth = 0, flushing = false;

    function subscribe(source) {
        if (!active || active.stopped || active.source === source) return;
        const deps = active.sources;
        const next = active.used;
        if (deps[next] === source) {
            ++active.used;
        } else {
            const at = deps.indexOf(source);
            if (at >= 0 && at < next) return;
            if (at < 0) {
                if (next < deps.length) deps.push(deps[next]);
                source.users.push(active);
            } else {
                deps[at] = deps[next];
            }
            deps[next] = source;
            ++active.used;
        }
        if (active === root) {
            const frames = G.__inlay_stk;
            for (let m = frames[frames.length - 1]?.memo; m; m = m.parent) m.readsSignals = true;
        }
    }
    function release(source, observer) {
        const users = source.users;
        const index = users.indexOf(observer);
        users[index] = users[users.length - 1];
        users.pop();
        if (source.kind === 'memo' && !users.length && !source.running) {
            while (source.sources.length) release(source.sources.pop(), source);
            source.dirty = true;
        }
    }
    function evaluate(observer) {
        const prev = active;
        observer.used = 0;
        active = observer;
        observer.running = true;
        try { return observer.fn(); }
        finally {
            observer.running = false;
            active = prev;
            while (observer.sources.length > observer.used) release(observer.sources.pop(), observer);
        }
    }
    function invalidate(source) {
        const users = source.users;
        for (let i = 0; i < users.length; ++i) {
            const user = users[i];
            if (user.dirty) continue;
            user.dirty = true;
            if (user.kind === 'memo') invalidate(user);
            else if (user !== root) queued.push(user);
        }
    }

    function signal(value, save) {
        const source = {users:[], value};
        const cell = {
            get() { subscribe(source); return source.value; },
            map(project) {
                if (typeof project !== 'function') throw TypeError('signal.map expects a function');
                const derived = {get:() => project(cell.get())};
                direct.set(derived, {source, project});
                return derived;
            },
            set(next) {
                if (Object.is(source.value, next)) return;
                source.value = next;
                if (save) save(next);
                invalidate(source);
                if (!active) flush();
            }
        };
        direct.set(cell, {source, project:null});
        return cell;
    }
    G.createSignal = value => signal(value, null);
    G.createMemo = fn => {
        if (typeof fn !== 'function') throw TypeError('createMemo expects a function');
        const memo = {kind:'memo', fn, sources:[], used:0, users:[], dirty:true};
        return {get() {
            if (memo.running) throw Error('cyclic signal memo');
            subscribe(memo);
            if (memo.dirty) {
                memo.dirty = false;
                try { memo.value = evaluate(memo); }
                catch (error) { memo.dirty = true; throw error; }
            }
            // A standalone read has no subscriber to detach this memo later.
            if (!memo.users.length) {
                while (memo.sources.length) release(memo.sources.pop(), memo);
                memo.dirty = true;
            }
            return memo.value;
        }};
    };

    function stop(observer) {
        observer.stopped = true;
        while (observer.sources.length) release(observer.sources.pop(), observer);
        if (observer.source) {
            release(observer.source, observer);
            observer.source.fields = null;
        }
        if (observer.cleanup) {
            const cleanup = observer.cleanup;
            observer.cleanup = null;
            cleanup();
        }
    }
    function run(observer) {
        observer.dirty = false;
        if (observer.kind === 'fields') {
            const prev = active;
            observer.used = 0;
            active = observer;
            try {
                if (!project(observer.source.value, observer.first)) root.dirty = true;
            } finally {
                active = prev;
                while (observer.sources.length > observer.used) release(observer.sources.pop(), observer);
            }
            return;
        }
        if (observer.cleanup) {
            const cleanup = observer.cleanup;
            observer.cleanup = null;
            cleanup();
        }
        const result = evaluate(observer);
        if (observer.kind === 'binding') {
            writes.push(observer.slot, typeof result === 'string' ? result : result == null ? '' : String(result));
        } else if (typeof result === 'function') {
            if (observer.stopped) result(); else observer.cleanup = result;
        }
    }
    function publish() {
        if (!writes.length) return;
        try {
            // Bound the call argument stack while accepting arbitrary numbers of mounted fields.
            if (writes.length <= 128) {
                if (!patch(...writes)) root.dirty = true;
            } else {
                for (let i = 0; i < writes.length; i += 128) {
                    if (!patch(...writes.slice(i, i + 128))) { root.dirty = true; break; }
                }
            }
        }
        finally { writes.length = 0; }
    }
    function flush() {
        if (depth || flushing) return;
        flushing = true;
        let consumed = 0;
        try {
            while (consumed < queued.length) {
                const observer = queued[consumed++];
                if (!observer.stopped) run(observer);
            }
            publish();
        } catch (error) {
            writes.length = 0;
            root.dirty = true;
            throw error;
        } finally {
            if (consumed === queued.length) queued.length = 0;
            else queued.splice(0, consumed);
            flushing = false;
        }
        if (root.dirty) G.__inlay_dirty = true;
    }
    function effect(fn) {
        if (typeof fn !== 'function') throw TypeError('createEffect expects a function');
        const observer = {kind:'effect', fn, sources:[], used:0, dirty:true};
        try { run(observer); } catch (error) { stop(observer); throw error; }
        return () => stop(observer);
    }
    G.createEffect = fn => {
        if (active !== root) return effect(fn);
        if (typeof fn !== 'function') throw TypeError('createEffect expects a function');
        const ref = G.useRef(null);
        if (!ref.current) {
            const owner = {disabled:false, stop:null};
            owner.dispose = () => {
                owner.disabled = true;
                if (owner.stop) owner.stop();
                owner.stop = null;
            };
            ref.current = owner;
        }
        const owner = ref.current;
        G.useEffect(() => {
            if (!owner.disabled) owner.stop = effect(fn);
            return () => {
                if (owner.stop) owner.stop();
                owner.stop = null;
            };
        });
        return owner.dispose;
    };
    G.useSignalEffect = (fn, deps) => G.useEffect(() => effect(fn), deps);
    G.useSignal = initial => {
        const ref = G.useRef(null);
        if (!ref.current) {
            const frame = G.__inlay_stk[G.__inlay_stk.length - 1];
            const i = frame.i - 1, k = frame.k;
            const saved = G.__inlay_hmr_state[k] ||= Object.create(null);
            const prior = G.__inlay_hmr_seed?.[k];
            saved[i] = prior && Object.hasOwn(prior, i) ? prior[i] : initial;
            ref.current = signal(saved[i], v => { saved[i] = v; });
        }
        return ref.current;
    };
    G.batchSignals = fn => {
        ++depth;
        try { fn(); } finally { --depth; }
        flush();
        if (root.dirty) G.__inlay_dirty = true;
        return token;
    };
    G.__inlay_signal_token = token;
    G.__inlay_signals_begin = () => {
        writes.length = 0;
        for (const b of bindings) stop(b);
        bindings.length = 0;
        while (root.sources.length) release(root.sources.pop(), root);
        root.used = 0;
        root.dirty = false;
        active = root;
    };
    G.__inlay_signals_end = () => {
        active = null;
        flush();
        if (root.dirty) G.__inlay_dirty = true;
    };
    G.__inlay_bind_signal = (slot, field) => {
        const link = direct.get(field);
        const fn = link ? null : typeof field === 'function' ? field : () => field.get();
        if (!link && typeof field !== 'function' && typeof field?.get !== 'function')
            throw TypeError('A field binding expects a signal or a function');
        if (link) {
            let group = link.source.fields;
            if (!group) {
                group = link.source.fields = {kind:'fields', source:link.source, first:slot, last:-1, sources:[], used:0, dirty:false};
                link.source.users.push(group);
                bindings.push(group);
            }
            const prev = active;
            active = group;
            group.used = group.sources.length;
            try {
                project(link.source.value, slot, group.last, link.project);
                group.last = slot;
            } finally { active = prev; }
        } else {
            const b = {kind:'binding', slot, fn, sources:[], used:0, dirty:true};
            bindings.push(b);
            run(b);
            publish();
        }
    };
})
)JS";

JSValue patch_text(InlaySurface* s, uint32_t slot, JSValueConst value) {
    JSContext* js = s->js;
    size_t size = 0;
    const char* str = nullptr;
    if (!JS_IsUndefined(value) && !JS_IsNull(value)) {
        str = JS_ToCStringLen(js, &size, value);
        if (!str) return JS_EXCEPTION;
    }
    auto& b = s->tree.bindings[slot];
    auto& node = s->tree.nodes[b.node];
    if (size > b.capacity) {
        const uint32_t remaining = s->desc.max_text_bytes - s->tree.text_used;
        if (size > remaining) {
            JS_FreeCString(js, str);
            // An update can reclaim earlier growth regions by rebuilding; a fresh mount cannot.
            return s->rendering_script ? JS_ThrowRangeError(js, "UI text capacity exceeded") : JS_FALSE;
        }
        const uint32_t grow = SDL_min(remaining, SDL_max(static_cast<uint32_t>(size), b.capacity * 2u));
        if (!inlay_ui_ensure_text_space(s, grow)) { JS_FreeCString(js, str); return JS_EXCEPTION; }
        b.offset = s->tree.text_used;
        b.capacity = grow;
        s->tree.text_used += grow;
    }
    if (size) std::memcpy(s->tree.text + b.offset, str, size);
    JS_FreeCString(js, str);
    const uint32_t len = static_cast<uint32_t>(size);
    if (node.kind == INLAY_UI_INPUT && (s->tree.core_extras[s->tree.node_extra_idx[b.node]].flags & CefInputPassword)) {
        s->tree.core_extras[s->tree.node_extra_idx[b.node]].password_text = {b.offset, len};
        node.text = {};
    } else {
        node.text = len ? EtchStr{s->tree.text + b.offset, len, false} : EtchStr{};
    }
    return JS_TRUE;
}

JSValue publish_bindings(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (argc & 1)
        return JS_ThrowTypeError(js, "Invalid signal binding batch");
    for (int i = 0; i < argc; i += 2) {
        uint32_t slot;
        if (JS_ToUint32(js, &slot, argv[i]) != 0 || slot >= s->tree.binding_count)
            return JS_ThrowRangeError(js, "Invalid signal binding index");
        const JSValue applied = patch_text(s,slot,argv[i+1]);
        if (JS_IsException(applied) || !JS_ToBool(js,applied)) return applied;
    }
    if (!s->rendering_script) ++s->tree_revision;
    return JS_TRUE;
}

JSValue project_bindings(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    uint32_t slot;
    if ((argc != 2 && argc != 4) || JS_ToUint32(js, &slot, argv[1]) || slot >= s->tree.binding_count)
        return JS_ThrowTypeError(js, "Invalid projected field");
    if (argc == 4) {
        int32_t previous;
        if (!s->rendering_script || !JS_IsUndefined(s->tree.bindings[slot].project) ||
            JS_ToInt32(js, &previous, argv[2]) || previous < -1 ||
            (previous >= 0 && static_cast<uint32_t>(previous) >= slot) ||
            (!JS_IsNull(argv[3]) && !JS_IsFunction(js, argv[3])))
            return JS_ThrowTypeError(js, "Invalid field projection");
        if (previous >= 0) s->tree.bindings[previous].next = slot;
        s->tree.bindings[slot].project = JS_DupValue(js, argv[3]);
    }
    for (; slot != INLAY_UI_NONE; slot = s->tree.bindings[slot].next) {
        const JSValue fn = s->tree.bindings[slot].project;
        const JSValue result = JS_IsNull(fn) ? JS_DupValue(js, argv[0]) : JS_Call(js, fn, JS_UNDEFINED, 1, argv);
        if (JS_IsException(result)) return JS_EXCEPTION;
        const JSValue applied = patch_text(s,slot,result);
        JS_FreeValue(js,result);
        if (JS_IsException(applied) || !JS_ToBool(js,applied)) return applied;
    }
    if (!s->rendering_script) ++s->tree_revision;
    return JS_TRUE;
}

bool ensure_graph(InlaySurface* s, JSValueConst global) {
    if (s->tree.uses_signals) return true;
    JSContext* js = s->js;
    const JSValue factory = JS_Eval(js, graph, sizeof(graph)-1, "<signals>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(factory)) return false;
    JSValue args[] = {global, JS_NewCFunction(js, publish_bindings, "publishBindings", 2),
                      JS_NewCFunction(js, project_bindings, "projectBindings", 2), JS_NewBool(js, s->rendering_script)};
    const JSValue result = JS_Call(js, factory, JS_UNDEFINED, 4, args);
    JS_FreeValue(js, args[1]);
    JS_FreeValue(js, args[2]);
    JS_FreeValue(js, result);
    JS_FreeValue(js, factory);
    s->tree.uses_signals = !JS_HasException(js);
    return s->tree.uses_signals;
}

JSValue lazy_api(JSContext* js, JSValueConst, int argc, JSValueConst* args, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    const JSValue global = JS_GetGlobalObject(js);
    JSValue result = JS_EXCEPTION;
    if (ensure_graph(s, global)) {
        const JSValue fn = JS_GetPropertyStr(js, global, api[magic]);
        result = JS_Call(js, fn, global, argc, args);
        JS_FreeValue(js, fn);
    }
    JS_FreeValue(js, global);
    return result;
}
} // namespace

void inlay_ui_register_signals(InlaySurface* s, JSValueConst global) {
    s->tree.uses_signals = false;
    for (int i = 0; i < int(sizeof(api)/sizeof(*api)); ++i) {
        JS_SetPropertyStr(s->js, global, api[i], JS_NewCFunctionMagic(s->js, lazy_api, api[i], 1, JS_CFUNC_generic_magic, i));
    }
}

void inlay_ui_signal_phase(InlaySurface* s, JSValueConst global, const char* phase) {
    const JSValue fn = JS_GetPropertyStr(s->js, global, phase);
    const JSValue result = JS_Call(s->js, fn, global, 0, nullptr);
    JS_FreeValue(s->js, result);
    JS_FreeValue(s->js, fn);
}

bool inlay_ui_bind_signal(InlaySurface* s, JSValueConst props, uint32_t node) {
    JSContext* js = s->js;
    const bool input = s->tree.nodes[node].kind == INLAY_UI_INPUT;
    const JSValue fn = JS_GetPropertyStr(js, props, input ? "bindValue" : "bindText");
    if (JS_IsUndefined(fn)) return true;
    if (JS_IsException(fn)) return false;
    const JSValue global = JS_GetGlobalObject(js);
    if (ensure_graph(s, global)) {
        auto& t = s->tree;
        if (!inlay_grow_pod(t.bindings,t.binding_cap,t.binding_count+1u,8u,s->desc.max_nodes)) {
            JS_ThrowOutOfMemory(js);
        } else {
            const uint32_t slot = t.binding_count++;
            t.bindings[slot] = {node,0u,0u,INLAY_UI_NONE,JS_UNDEFINED};
            t.styles[node].flags3 |= Nf3BoundText;
            if (input) {
                auto* extra = inlay_ui_ensure_core_extra(s,node);
                if (!extra) {
                    JS_FreeValue(js,global);
                    JS_FreeValue(js,fn);
                    return false;
                }
                extra->flags2 |= Cef2ControlledVal;
            }
            const JSValue bind = JS_GetPropertyStr(js, global, "__inlay_bind_signal");
            JSValue args[] = {JS_NewUint32(js,slot), fn};
            const JSValue result = JS_Call(js, bind, global, 2, args);
            JS_FreeValue(js,result);
            JS_FreeValue(js,bind);
        }
    }
    JS_FreeValue(js,global);
    JS_FreeValue(js,fn);
    return !JS_HasException(js);
}

bool inlay_ui_signal_result(InlaySurface* s, JSValueConst global, JSValueConst result) {
    if (!s->tree.uses_signals || !JS_IsSymbol(result)) return false;
    const JSValue token = JS_GetPropertyStr(s->js,global,"__inlay_signal_token");
    const bool local = JS_IsStrictEqual(s->js, result, token);
    JS_FreeValue(s->js,token);
    return local;
}
