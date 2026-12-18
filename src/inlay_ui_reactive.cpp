#include "inlay_ui_internal.h"

namespace {
constexpr const char* api[] = {
    "createSignal", "createMemo", "createEffect", "useSignal", "useSignalEffect",
    "batchSignals", "untrack", "Show", "For"
};

constexpr char graph[] = R"JS(
(function(G, patch, project, rendering) {
    const queued = [], bindings = [], writes = [];
    const direct = new WeakMap();
    const root = {kind:'root', sources:[], vers:[], used:0, dirty:false};
    const token = Symbol('signal batch');
    const sigDesc = {value:true};
    let active = rendering ? root : null;
    let depth = 0, flushing = false, forceRootRebuild = false;

    function tagSig(o) {
        Object.defineProperty(o, '__inlay_sig', sigDesc);
        return o;
    }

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
        const source = {users:[], value, ver:0};
        const cell = tagSig({
            get() { subscribe(source); return source.value; },
            peek() { return source.value; },
            map(project) {
                if (typeof project !== 'function') throw TypeError('signal.map expects a function');
                const derived = tagSig({get:() => project(cell.get())});
                direct.set(derived, {source, project});
                return derived;
            },
            set(next) {
                G.__inlay_sig_touched = true;
                if (Object.is(source.value, next)) return;
                source.value = next;
                ++source.ver;
                if (save) save(next);
                invalidate(source);
                if (!active) flush();
            }
        });
        direct.set(cell, {source, project:null});
        return cell;
    }
    G.createSignal = value => signal(value, null);
    function evalMemo(memo) {
        memo.dirty = false;
        try {
            const next = evaluate(memo);
            if (!memo.hasValue || !Object.is(memo.value, next)) {
                memo.value = next;
                memo.hasValue = true;
                ++memo.ver;
            }
        } catch (error) {
            memo.dirty = true;
            throw error;
        }
    }
    G.createMemo = fn => {
        if (typeof fn !== 'function') throw TypeError('createMemo expects a function');
        const memo = {kind:'memo', fn, sources:[], used:0, users:[], dirty:true, ver:0, hasValue:false};
        return tagSig({get() {
            if (memo.running) throw Error('cyclic signal memo');
            subscribe(memo);
            if (memo.dirty) evalMemo(memo);
            // A standalone read has no subscriber to detach this memo later.
            if (!memo.users.length) {
                while (memo.sources.length) release(memo.sources.pop(), memo);
                memo.dirty = true;
            }
            return memo.value;
        }});
    };
    G.untrack = fn => {
        if (typeof fn !== 'function') throw TypeError('untrack expects a function');
        const prev = active;
        active = null;
        try { return fn(); } finally { active = prev; }
    };
    G.Show = props => {
        if (!props) return null;
        const when = props.when;
        const reactive = typeof when === 'function' || !!(when && when.__inlay_sig);
        if (props.keepMounted && reactive) {
            const ch = typeof props.children === 'function'
                ? props.children(G.untrack(() => typeof when === 'function' ? when() : when.get()))
                : props.children;
            const mainProps = props.cls ? {visible: when, cls: props.cls} : {visible: when};
            const main = G.__jsx('box', mainProps, ch);
            if (props.fallback == null) return main;
            const fbProps = props.cls ? {hidden: when, cls: props.cls} : {hidden: when};
            return [main, G.__jsx('box', fbProps, props.fallback)];
        }
        let cond;
        if (reactive && typeof props.children !== 'function' && active === root && G.__inlay_stk && G.__inlay_stk.length) {
            const ref = G.useRef(null);
            if (!ref.current) {
                const box = {when};
                box.memo = G.createMemo(() => Boolean(typeof box.when === 'function' ? box.when() : box.when.get()));
                ref.current = box;
            }
            ref.current.when = when;
            cond = ref.current.memo.get();
        } else {
            cond = reactive ? (typeof when === 'function' ? when() : when.get()) : when;
        }
        if (cond) return typeof props.children === 'function' ? props.children(cond) : (props.children ?? null);
        return props.fallback ?? null;
    };
    G.For = props => {
        if (!props) return null;
        const src = props.each;
        const list = typeof src === 'function' ? src() : (src && src.__inlay_sig ? src.get() : src);
        if (!list || !list.length) return props.fallback ?? null;
        const render = typeof props.children === 'function'
            ? props.children
            : (Array.isArray(props.children) && typeof props.children[0] === 'function' ? props.children[0] : null);
        if (!render) return null;
        const out = new Array(list.length);
        for (let i = 0; i < list.length; ++i) out[i] = render(list[i], i);
        return out;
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
        if (observer.kind === 'binding') {
            const prev = active;
            observer.used = 0;
            active = observer;
            let result;
            try { result = observer.fn(); }
            finally {
                active = prev;
                while (observer.sources.length > observer.used) release(observer.sources.pop(), observer);
            }
            writes.push(observer.slot, result);
            return;
        }
        if (observer.kind === 'fields') {
            const prev = active;
            observer.used = 0;
            active = observer;
            try {
                if (!project(observer.source.value, observer.first)) { root.dirty = true; forceRootRebuild = true; }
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
        if (typeof result === 'function') {
            if (observer.stopped) result(); else observer.cleanup = result;
        }
    }
    function publish() {
        if (!writes.length) return;
        try {
            if (!patch(writes)) { root.dirty = true; forceRootRebuild = true; }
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
            forceRootRebuild = true;
            throw error;
        } finally {
            if (consumed === queued.length) queued.length = 0;
            else queued.splice(0, consumed);
            flushing = false;
        }
        if (root.dirty && !forceRootRebuild) {
            let changed = false;
            for (let i = 0; i < root.sources.length; ++i) {
                const src = root.sources[i];
                if (src.kind === 'memo' && src.dirty) {
                    try { evalMemo(src); }
                    catch (_) { changed = true; break; }
                }
                if (src.ver !== root.vers[i]) { changed = true; break; }
            }
            if (!changed) root.dirty = false;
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
    G.__inlay_sig_touched = false;
    G.__inlay_signals_begin = () => {
        writes.length = 0;
        for (const b of bindings) stop(b);
        bindings.length = 0;
        while (root.sources.length) release(root.sources.pop(), root);
        root.vers.length = 0;
        root.used = 0;
        root.dirty = false;
        forceRootRebuild = false;
        active = root;
    };
    G.__inlay_signals_end = () => {
        active = null;
        root.vers.length = root.sources.length;
        for (let i = 0; i < root.sources.length; ++i) root.vers[i] = root.sources[i].ver;
        flush();
        if (root.dirty) G.__inlay_dirty = true;
    };
    function appendPart(p) {
        if (Array.isArray(p)) {
            let out = '';
            for (let i = 0; i < p.length; ++i) out += appendPart(p[i]);
            return out;
        }
        const v = typeof p === 'function' ? p() : (p && p.__inlay_sig ? p.get() : p);
        return (v == null || v === false || v === true) ? '' : String(v);
    }
    G.__inlay_bind_text_parts = (slot, parts) => G.__inlay_bind_signal(slot, () => appendPart(parts));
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

bool read_opt_finite_float(JSContext* js, JSValueConst v, double* out) noexcept {
    if (JS_IsUndefined(v) || JS_IsNull(v)) return false;
    double d = 0.0;
    if (JS_ToFloat64(js, &d, v) != 0 || !std::isfinite(d)) return false;
    *out = d;
    return true;
}

bool parse_color_js(JSContext* js, JSValueConst value, ColorRef* out) noexcept {
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        *out = {};
        return true;
    }
    size_t len = 0u;
    const char* str = JS_ToCStringLen(js, &len, value);
    if (!str) return false;
    *out = (len > 0u) ? inlay_ui_parse_color(str, len) : ColorRef{};
    JS_FreeCString(js, str);
    return true;
}

void overlay_static_style_overrides(NodeStyle& dst, const NodeStyle& src) noexcept {
    if (src.bg.set) dst.bg = src.bg;
    if (src.color.set) dst.color = src.color;
    if (src.border_color.set) dst.border_color = src.border_color;
    if (src.flags & NfHasOpacity) { dst.opacity = src.opacity; dst.flags |= NfHasOpacity; }
    if (src.flags & NfHasPadding) { dst.padding = src.padding; dst.flags |= NfHasPadding; }
    if (src.flags & NfHasGap) { dst.gap = src.gap; dst.flags |= NfHasGap; }
    if (src.flags & NfHasSize) { dst.font_size = src.font_size; dst.flags |= NfHasSize; }
    if (src.flags & NfHasBorderWidth) { dst.border_width = src.border_width; dst.flags |= NfHasBorderWidth; }
    if (src.flags & NfRadiusSet) { dst.radius_px = src.radius_px; dst.radius_tok = src.radius_tok; dst.flags |= NfRadiusSet; }
    if (src.flags & NfHasFontId) { dst.font_id = src.font_id; dst.flags |= NfHasFontId; }
    if (src.flags & NfHasAlignX) { dst.align_x = src.align_x; dst.flags |= NfHasAlignX; }
    if (src.flags & NfHasAlignY) { dst.align_y = src.align_y; dst.flags |= NfHasAlignY; }
    if (src.flags & NfHasAlignSelf) { dst.align_self = src.align_self; dst.flags |= NfHasAlignSelf; }
    if (src.flags & NfHasFlexGrow) { dst.flex_grow = src.flex_grow; dst.flags |= NfHasFlexGrow; }
    if (src.flags & NfHasFlexShrink) { dst.flex_shrink = src.flex_shrink; dst.flags |= NfHasFlexShrink; }
    if (src.flags & NfHasWrap) {
        dst.flags |= NfHasWrap;
        if (src.flags & NfWrapFlag) dst.flags |= NfWrapFlag;
        else dst.flags &= ~NfWrapFlag;
    }
    if (src.flags & NfHasScrollX) {
        dst.flags |= NfHasScrollX;
        if (src.flags & NfScrollX) dst.flags |= NfScrollX; else dst.flags &= ~NfScrollX;
    }
    if (src.flags & NfHasScrollY) {
        dst.flags |= NfHasScrollY;
        if (src.flags & NfScrollY) dst.flags |= NfScrollY; else dst.flags &= ~NfScrollY;
    }
    if (src.flags & NfHasClipChildren) {
        dst.flags |= NfHasClipChildren;
        if (src.flags & NfClipChildren) dst.flags |= NfClipChildren; else dst.flags &= ~NfClipChildren;
    }
    if (src.flags & NfDisabled) dst.flags |= NfDisabled;
    if (src.flags & NfChecked) dst.flags |= NfChecked;
    if (src.flags & NfIndeterminate) dst.flags |= NfIndeterminate;
    if (src.flags & NfOpen) dst.flags |= NfOpen;
    if (src.flags & NfClickable) dst.flags |= NfClickable;
    if (src.flags & NfEllipsis) dst.flags |= NfEllipsis;
    if (src.flags & NfShrinkWidth) dst.flags |= NfShrinkWidth;
    if (src.flags & NfShrinkHeight) dst.flags |= NfShrinkHeight;
    if (src.flags & NfDisplayMath) dst.flags |= NfDisplayMath;
    if (src.flags & NfHasJustify) { dst.justify = src.justify; dst.flags |= NfHasJustify; }
    if (src.flags2 & Nf2WExplicit) { dst.w_kind = src.w_kind; dst.w_val = src.w_val; dst.flags2 |= Nf2WExplicit; }
    if (src.flags2 & Nf2HExplicit) { dst.h_kind = src.h_kind; dst.h_val = src.h_val; dst.flags2 |= Nf2HExplicit; }
    if (src.flags2 & Nf2HasValue) { dst.value = src.value; dst.flags2 |= Nf2HasValue; }
    if (src.flags2 & Nf2HasMin) dst.flags2 |= Nf2HasMin;
    if (src.flags2 & Nf2HasMax) dst.flags2 |= Nf2HasMax;
    if (src.flags2 & Nf2HasStep) dst.flags2 |= Nf2HasStep;
    if (src.flags2 & Nf2HasOpen) dst.flags2 |= Nf2HasOpen;
    if (src.flags2 & Nf2Selected) dst.flags2 |= Nf2Selected;
    if (src.flags2 & Nf2HasIcon) { dst.icon_id = src.icon_id; dst.flags2 |= Nf2HasIcon; }
    if (src.flags2 & Nf2HasSpacerSize) { dst.value = src.value; dst.flags2 |= Nf2HasSpacerSize; }
    if (src.flags2 & Nf2RichInline) dst.flags2 |= Nf2RichInline;
    if (src.button_variant != 0u) dst.button_variant = src.button_variant;
    if (src.control_size != 0u) dst.control_size = src.control_size;
    if (src.type_role != 0u) dst.type_role = src.type_role;
    dst.flags |= src.flags & NfAnimateLayout;
    dst.flags3 |= src.flags3 & Nf3AnimateChildren;
    if (src.image_fit != 0u) dst.image_fit = src.image_fit;
    if (src.max_lines != 0u) dst.max_lines = src.max_lines;
    if (src.flags3 & Nf3Hidden) dst.flags3 |= Nf3Hidden;
}

void restore_live_style_fields(NodeStyle& dst, const NodeStyle& prev, uint16_t live_mask) noexcept {
    if (live_mask & SigLiveOpacity) {
        dst.opacity = prev.opacity;
        dst.flags = (dst.flags & ~NfHasOpacity) | (prev.flags & NfHasOpacity);
    }
    if (live_mask & SigLiveColor) dst.color = prev.color;
    if (live_mask & SigLiveBg) dst.bg = prev.bg;
    if (live_mask & SigLiveBorderColor) dst.border_color = prev.border_color;
    if (live_mask & SigLiveDisabled) dst.flags = (dst.flags & ~NfDisabled) | (prev.flags & NfDisabled);
    if (live_mask & SigLiveChecked) dst.flags = (dst.flags & ~NfChecked) | (prev.flags & NfChecked);
    if (live_mask & SigLiveOpen) {
        dst.flags = (dst.flags & ~NfOpen) | (prev.flags & NfOpen);
        dst.flags2 = (dst.flags2 & ~Nf2HasOpen) | (prev.flags2 & Nf2HasOpen);
    }
    if (live_mask & SigLiveHidden) {
        dst.flags3 = static_cast<uint8_t>((dst.flags3 & ~Nf3Hidden) | (prev.flags3 & Nf3Hidden));
    }
    if (live_mask & SigLiveWidth) {
        dst.w_kind = prev.w_kind;
        dst.w_val = prev.w_val;
        dst.flags2 = (dst.flags2 & ~Nf2WExplicit) | (prev.flags2 & Nf2WExplicit);
    }
    if (live_mask & SigLiveHeight) {
        dst.h_kind = prev.h_kind;
        dst.h_val = prev.h_val;
        dst.flags2 = (dst.flags2 & ~Nf2HExplicit) | (prev.flags2 & Nf2HExplicit);
    }
    if (live_mask & SigLiveNumValue) {
        dst.value = prev.value;
        dst.flags2 = (dst.flags2 & ~Nf2HasValue) | (prev.flags2 & Nf2HasValue);
    }
}

JSValue patch_text(InlaySurface* s, uint32_t slot, JSValueConst value) {
    JSContext* js = s->js;
    char int_buf[16];
    size_t size = 0;
    const char* str = nullptr;
    bool free_cstr = false;
    if (JS_VALUE_GET_TAG(value) == JS_TAG_INT) {
        int32_t iv = JS_VALUE_GET_INT(value);
        uint32_t uv = iv < 0 ? (0u - static_cast<uint32_t>(iv)) : static_cast<uint32_t>(iv);
        char* p = int_buf + sizeof(int_buf);
        do {
            *--p = static_cast<char>('0' + (uv % 10u));
            uv /= 10u;
        } while (uv != 0u);
        if (iv < 0) *--p = '-';
        str = p;
        size = static_cast<size_t>((int_buf + sizeof(int_buf)) - p);
    } else if (!JS_IsUndefined(value) && !JS_IsNull(value)) {
        str = JS_ToCStringLen(js, &size, value);
        if (!str) return JS_EXCEPTION;
        free_cstr = true;
    }
    auto& b = s->tree.bindings[slot];
    auto& node = s->tree.nodes[b.node];
    if (size > b.capacity) {
        const uint32_t remaining = s->desc.max_text_bytes - s->tree.text_used;
        if (size > remaining) {
            if (free_cstr) JS_FreeCString(js, str);
            // An update can reclaim earlier growth regions by rebuilding; a fresh mount cannot.
            return s->rendering_script ? JS_ThrowRangeError(js, "UI text capacity exceeded") : JS_FALSE;
        }
        const uint32_t grow = SDL_min(remaining, SDL_max(static_cast<uint32_t>(size), b.capacity * 2u));
        if (!inlay_ui_ensure_text_space(s, grow)) { if (free_cstr) JS_FreeCString(js, str); return JS_EXCEPTION; }
        b.offset = s->tree.text_used;
        b.capacity = grow;
        s->tree.text_used += grow;
    }
    if (size) std::memcpy(s->tree.text + b.offset, str, size);
    if (free_cstr) JS_FreeCString(js, str);
    const uint32_t len = static_cast<uint32_t>(size);
    const uint32_t ex = s->tree.node_extra_idx[b.node];
    if (node.kind == INLAY_UI_INPUT && ex != INLAY_UI_NONE &&
        (s->tree.core_extras[ex].flags & CefInputPassword)) {
        s->tree.core_extras[ex].password_text = {b.offset, len};
        node.text = {};
    } else {
        node.text = len ? EtchStr{s->tree.text + b.offset, len, false} : EtchStr{};
    }
    return JS_TRUE;
}

JSValue patch_cls(InlaySurface* s, uint32_t slot, JSValueConst value) {
    JSContext* js = s->js;
    const auto& b = s->tree.bindings[slot];
    if (b.style_base_idx == INLAY_UI_NONE || b.style_base_idx >= s->tree.style_base_count) return JS_FALSE;
    const auto& base = s->tree.style_bases[b.style_base_idx];
    const auto& node = s->tree.nodes[b.node];
    auto& st = s->tree.styles[b.node];

    size_t size = 0u;
    const char* str = nullptr;
    if (!JS_IsUndefined(value) && !JS_IsNull(value)) {
        str = JS_ToCStringLen(js, &size, value);
        if (!str) return JS_EXCEPTION;
    }

    const NodeStyle prev_st = st;
    const uint32_t prev_shadows = s->tree.shadow_pool_count;
    const uint32_t prev_grads = s->tree.gradient_pool_count;
    const uint32_t prev_tracks = s->tree.grid_track_count;
    const uint32_t prev_resp = s->tree.responsive_cls_hits;
    const uint32_t prev_dir = s->tree.dir_cls_hits;

    NodeStyle next_st;
    inlay_ui_init_node_style(next_st);
    if (base.default_col) next_st.flags |= NfColumn;
    next_st.action = prev_st.action;
    next_st.handler = prev_st.handler;
    next_st.ext_idx = prev_st.ext_idx;
    next_st.int_value = prev_st.int_value;
    next_st.boundary_slot = prev_st.boundary_slot;
    next_st.cold_idx = prev_st.cold_idx;
    if (next_st.cold_idx != INLAY_UI_NONE && next_st.cold_idx < s->tree.cold_visual_count) {
        s->tree.cold_visuals[next_st.cold_idx] = base.has_static_cold ? base.static_cold : ColdVisualStyle{};
    }

    if (str && size > 0u) {
        inlay_ui_apply_cls(s, str, size, node.kind, next_st);
    }
    JS_FreeCString(js, str);
    if (JS_HasException(js)) return JS_EXCEPTION;

    // If dynamic cls introduced pooled/layout-structural state after mount, cleanly rebuild.
    if (!s->rendering_script) {
        if (s->tree.shadow_pool_count != prev_shadows ||
            s->tree.gradient_pool_count != prev_grads ||
            s->tree.grid_track_count != prev_tracks ||
            s->tree.responsive_cls_hits != prev_resp ||
            s->tree.dir_cls_hits != prev_dir ||
            ((next_st.flags & NfAnimateLayout) != (prev_st.flags & NfAnimateLayout)) ||
            ((next_st.flags2 & kNf2Container) != (prev_st.flags2 & kNf2Container))) {
            return JS_FALSE;
        }
    }

    overlay_static_style_overrides(next_st, base.static_style);
    restore_live_style_fields(next_st, prev_st, base.live_active_mask);
    next_st.flags3 |= static_cast<uint8_t>(prev_st.flags3 & (Nf3BoundText | Nf3HasSignalBind));
    st = next_st;
    return JS_TRUE;
}

JSValue patch_style_obj(InlaySurface* s, uint32_t slot, JSValueConst value) {
    JSContext* js = s->js;
    const auto& b = s->tree.bindings[slot];
    if (b.style_base_idx == INLAY_UI_NONE || b.style_base_idx >= s->tree.style_base_count) return JS_FALSE;
    const auto& base = s->tree.style_bases[b.style_base_idx];
    auto& st = s->tree.styles[b.node];

    const NodeStyle prev_st = st;
    NodeStyle next_st = base.static_style;
    next_st.action = prev_st.action;
    next_st.handler = prev_st.handler;
    next_st.ext_idx = prev_st.ext_idx;
    next_st.int_value = prev_st.int_value;
    next_st.boundary_slot = prev_st.boundary_slot;
    next_st.cold_idx = prev_st.cold_idx;
    if (next_st.cold_idx != INLAY_UI_NONE && next_st.cold_idx < s->tree.cold_visual_count) {
        s->tree.cold_visuals[next_st.cold_idx] = base.has_static_cold ? base.static_cold : ColdVisualStyle{};
    }

    if (JS_IsObject(value) && !JS_IsNull(value)) {
        auto get_num = [&](const char* k, double* out) -> bool {
            const JSValue pv = JS_GetPropertyStr(js, value, k);
            const bool ok = read_opt_finite_float(js, pv, out);
            JS_FreeValue(js, pv);
            return ok;
        };
        auto apply_col = [&](const char* k, ColorRef* out) -> bool {
            const JSValue pv = JS_GetPropertyStr(js, value, k);
            if (JS_IsUndefined(pv) || JS_IsNull(pv)) { JS_FreeValue(js, pv); return false; }
            const bool ok = parse_color_js(js, pv, out);
            JS_FreeValue(js, pv);
            return ok;
        };
        if (!apply_col("bg", &next_st.bg)) apply_col("background", &next_st.bg);
        apply_col("color", &next_st.color);
        apply_col("borderColor", &next_st.border_color);

        double d = 0.0;
        if (get_num("opacity", &d)) {
            next_st.opacity = static_cast<float>(d < 0.0 ? 0.0 : (d > 1.0 ? 1.0 : d));
            next_st.flags |= NfHasOpacity;
        }
        if (get_num("gap", &d) && d >= 0.0 && d <= 4096.0) {
            next_st.gap = static_cast<float>(d);
            next_st.flags |= NfHasGap;
        }
        if (get_num("padding", &d) && d >= 0.0 && d <= 4096.0) {
            const float f = static_cast<float>(d);
            next_st.padding = {f, f, f, f};
            next_st.flags |= NfHasPadding;
        }
        if (get_num("borderWidth", &d) && d >= 0.0 && d <= 256.0) {
            next_st.border_width = static_cast<float>(d);
            next_st.flags |= NfHasBorderWidth;
        }
        if (get_num("radius", &d) && d >= 0.0 && d <= 2048.0) {
            next_st.radius_px = static_cast<float>(d);
            next_st.radius_tok = 0u;
            next_st.flags |= NfRadiusSet;
        }
        if (get_num("fontSize", &d) && d >= 4.0 && d <= 512.0) {
            next_st.font_size = static_cast<float>(d);
            next_st.flags |= NfHasSize;
        }
        if (get_num("flexGrow", &d) && d >= 0.0) {
            next_st.flex_grow = static_cast<float>(d);
            next_st.flags |= NfHasFlexGrow;
        }
        if (get_num("flexShrink", &d) && d >= 0.0) {
            next_st.flex_shrink = static_cast<float>(d);
            next_st.flags |= NfHasFlexShrink;
        }
        {
            const JSValue wv = JS_GetPropertyStr(js, value, "width");
            if (!JS_IsUndefined(wv)) {
                if (JS_IsNull(wv)) { next_st.flags2 &= ~Nf2WExplicit; next_st.w_kind = 0u; next_st.w_val = 0.f; }
                else inlay_ui_parse_sizing_value(s, wv, "width", &next_st.w_kind, &next_st.w_val, &next_st.flags2, Nf2WExplicit, false);
            }
            JS_FreeValue(js, wv);
            const JSValue hv = JS_GetPropertyStr(js, value, "height");
            if (!JS_IsUndefined(hv)) {
                if (JS_IsNull(hv)) { next_st.flags2 &= ~Nf2HExplicit; next_st.h_kind = 0u; next_st.h_val = 0.f; }
                else inlay_ui_parse_sizing_value(s, hv, "height", &next_st.h_kind, &next_st.h_val, &next_st.flags2, Nf2HExplicit, false);
            }
            JS_FreeValue(js, hv);
        }
        double tx = 0.0, ty = 0.0, sc = 0.0, sx = 0.0, sy = 0.0, rot = 0.0;
        const bool h_tx = get_num("translateX", &tx);
        const bool h_ty = get_num("translateY", &ty);
        const bool h_sc = get_num("scale", &sc);
        const bool h_sx = get_num("scaleX", &sx);
        const bool h_sy = get_num("scaleY", &sy);
        const bool h_rot = get_num("rotate", &rot);
        if (h_tx || h_ty || h_sc || h_sx || h_sy || h_rot) {
            if (auto* c = inlay_ui_ensure_cold(s, next_st)) {
                if ((c->cflags & CfHasTransform) == 0u) {
                    c->transform = {0.f, 0.f, 1.f, 1.f, 0.f};
                }
                if (h_tx) c->transform.tx = static_cast<float>(tx);
                if (h_ty) c->transform.ty = static_cast<float>(ty);
                if (h_sc) { c->transform.sx = static_cast<float>(sc); c->transform.sy = static_cast<float>(sc); }
                if (h_sx) c->transform.sx = static_cast<float>(sx);
                if (h_sy) c->transform.sy = static_cast<float>(sy);
                if (h_rot) c->transform.rotation_rad = static_cast<float>(rot * (3.14159265358979323846 / 180.0));
                c->cflags |= CfHasTransform;
            }
        }
        {
            const JSValue hv = JS_GetPropertyStr(js, value, "hidden");
            if (!JS_IsUndefined(hv)) {
                if (JS_ToBool(js, hv) > 0) next_st.flags3 |= Nf3Hidden;
                else next_st.flags3 &= static_cast<uint8_t>(~Nf3Hidden);
            }
            JS_FreeValue(js, hv);
            const JSValue vv = JS_GetPropertyStr(js, value, "visible");
            if (!JS_IsUndefined(vv)) {
                if (JS_ToBool(js, vv) > 0) next_st.flags3 &= static_cast<uint8_t>(~Nf3Hidden);
                else next_st.flags3 |= Nf3Hidden;
            }
            JS_FreeValue(js, vv);
            const JSValue dv = JS_GetPropertyStr(js, value, "disabled");
            if (!JS_IsUndefined(dv)) {
                if (JS_ToBool(js, dv) > 0) next_st.flags |= NfDisabled;
                else next_st.flags &= ~NfDisabled;
            }
            JS_FreeValue(js, dv);
        }
    }

    restore_live_style_fields(next_st, prev_st, base.live_active_mask);
    next_st.flags3 |= static_cast<uint8_t>(prev_st.flags3 & (Nf3BoundText | Nf3HasSignalBind));
    st = next_st;
    return JS_TRUE;
}

void set_live_active(InlaySurface* s, SignalBinding& b, uint16_t bit, bool active) noexcept {
    if (active) b.flags |= SigBindFlagActive;
    else b.flags &= static_cast<uint8_t>(~SigBindFlagActive);
    if (b.style_base_idx == INLAY_UI_NONE || b.style_base_idx >= s->tree.style_base_count) return;
    auto& mask = s->tree.style_bases[b.style_base_idx].live_active_mask;
    if (active) mask |= bit;
    else mask &= static_cast<uint16_t>(~bit);
}

JSValue patch_color_binding(InlaySurface* s, SignalBinding& b, JSValueConst value,
                            ColorRef* out, uint16_t live_bit) {
    JSContext* js = s->js;
    const bool was_active = (b.flags & SigBindFlagActive) != 0u;
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        set_live_active(s, b, live_bit, false);
        if (s->rendering_script || !was_active) return JS_TRUE;
        if (b.flags & SigBindFlagHasBaseStyle) return JS_FALSE;
        *out = {};
        return JS_TRUE;
    }
    ColorRef c = {};
    if (!parse_color_js(js, value, &c)) return JS_EXCEPTION;
    if (!c.set) {
        set_live_active(s, b, live_bit, false);
        if (s->rendering_script || !was_active) return JS_TRUE;
        if (b.flags & SigBindFlagHasBaseStyle) return JS_FALSE;
        *out = {};
        return JS_TRUE;
    }
    *out = c;
    set_live_active(s, b, live_bit, true);
    return JS_TRUE;
}

JSValue patch_binding(InlaySurface* s, uint32_t slot, JSValueConst value) {
    JSContext* js = s->js;
    auto& b = s->tree.bindings[slot];
    auto& st = s->tree.styles[b.node];
    if (!s->rendering_script && etch_trace_enabled(s->etch)) {
        const auto* ext = inlay_ui_ext(s);
        const uint32_t id = ext->node_drawn_ids && b.node < ext->node_drawn_cap ? ext->node_drawn_ids[b.node] : 0u;
        etch_trace_cause(s->etch, ETCH_REDRAW_SIGNAL, id, 0);
    }
    switch (b.kind) {
        case SigBindText:
        case SigBindValue:
            return patch_text(s, slot, value);
        case SigBindNumValue: {
            const bool was_active = (b.flags & SigBindFlagActive) != 0u;
            if (JS_IsUndefined(value) || JS_IsNull(value)) {
                set_live_active(s, b, SigLiveNumValue, false);
                if (s->rendering_script || !was_active) return JS_TRUE;
                st.flags2 &= ~Nf2HasValue;
                st.value = 0.f;
                return JS_TRUE;
            }
            double d = 0.0;
            if (!read_opt_finite_float(js, value, &d)) return JS_TRUE;
            st.value = static_cast<float>(d);
            st.flags2 |= Nf2HasValue;
            set_live_active(s, b, SigLiveNumValue, true);
            return JS_TRUE;
        }
        case SigBindOpacity: {
            const bool was_active = (b.flags & SigBindFlagActive) != 0u;
            if (JS_IsUndefined(value) || JS_IsNull(value)) {
                set_live_active(s, b, SigLiveOpacity, false);
                if (s->rendering_script || !was_active) return JS_TRUE;
                if (b.flags & SigBindFlagHasBaseStyle) return JS_FALSE;
                st.flags &= ~NfHasOpacity;
                st.opacity = 1.f;
                return JS_TRUE;
            }
            double d = 1.0;
            if (!read_opt_finite_float(js, value, &d)) return JS_TRUE;
            st.opacity = static_cast<float>(d < 0.0 ? 0.0 : (d > 1.0 ? 1.0 : d));
            st.flags |= NfHasOpacity;
            set_live_active(s, b, SigLiveOpacity, true);
            return JS_TRUE;
        }
        case SigBindColor:
            return patch_color_binding(s, b, value, &st.color, SigLiveColor);
        case SigBindBg:
            return patch_color_binding(s, b, value, &st.bg, SigLiveBg);
        case SigBindBorderColor:
            return patch_color_binding(s, b, value, &st.border_color, SigLiveBorderColor);
        case SigBindDisabled:
            if (JS_ToBool(js, value) > 0) st.flags |= NfDisabled;
            else st.flags &= ~NfDisabled;
            set_live_active(s, b, SigLiveDisabled, true);
            return JS_TRUE;
        case SigBindChecked:
            if (JS_ToBool(js, value) > 0) st.flags |= NfChecked;
            else st.flags &= ~NfChecked;
            set_live_active(s, b, SigLiveChecked, true);
            return JS_TRUE;
        case SigBindOpen:
            st.flags2 |= Nf2HasOpen;
            if (JS_ToBool(js, value) > 0) st.flags |= NfOpen;
            else st.flags &= ~NfOpen;
            set_live_active(s, b, SigLiveOpen, true);
            return JS_TRUE;
        case SigBindVisible:
            if (JS_ToBool(js, value) > 0) st.flags3 &= static_cast<uint8_t>(~Nf3Hidden);
            else st.flags3 |= Nf3Hidden;
            set_live_active(s, b, SigLiveHidden, true);
            return JS_TRUE;
        case SigBindHidden:
            if (JS_ToBool(js, value) > 0) st.flags3 |= Nf3Hidden;
            else st.flags3 &= static_cast<uint8_t>(~Nf3Hidden);
            set_live_active(s, b, SigLiveHidden, true);
            return JS_TRUE;
        case SigBindWidth: {
            const bool was_active = (b.flags & SigBindFlagActive) != 0u;
            if (JS_IsUndefined(value) || JS_IsNull(value)) {
                set_live_active(s, b, SigLiveWidth, false);
                if (s->rendering_script || !was_active) return JS_TRUE;
                if (b.flags & SigBindFlagHasBaseStyle) return JS_FALSE;
                st.flags2 &= ~Nf2WExplicit;
                st.w_kind = 0u;
                st.w_val = 0.f;
                return JS_TRUE;
            }
            inlay_ui_parse_sizing_value(s, value, "width", &st.w_kind, &st.w_val, &st.flags2, Nf2WExplicit, false);
            if (JS_HasException(js)) return JS_EXCEPTION;
            set_live_active(s, b, SigLiveWidth, true);
            return JS_TRUE;
        }
        case SigBindHeight: {
            const bool was_active = (b.flags & SigBindFlagActive) != 0u;
            if (JS_IsUndefined(value) || JS_IsNull(value)) {
                set_live_active(s, b, SigLiveHeight, false);
                if (s->rendering_script || !was_active) return JS_TRUE;
                if (b.flags & SigBindFlagHasBaseStyle) return JS_FALSE;
                st.flags2 &= ~Nf2HExplicit;
                st.h_kind = 0u;
                st.h_val = 0.f;
                return JS_TRUE;
            }
            inlay_ui_parse_sizing_value(s, value, "height", &st.h_kind, &st.h_val, &st.flags2, Nf2HExplicit, false);
            if (JS_HasException(js)) return JS_EXCEPTION;
            set_live_active(s, b, SigLiveHeight, true);
            return JS_TRUE;
        }
        case SigBindCls:
            return patch_cls(s, slot, value);
        case SigBindStyle:
            return patch_style_obj(s, slot, value);
    }
    return JS_FALSE;
}

JSValue publish_bindings(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (argc == 1 && JS_IsArray(argv[0])) {
        int64_t len64 = 0;
        if (JS_GetLength(js, argv[0], &len64) != 0 || len64 < 0 || len64 > UINT32_MAX || (len64 & 1) != 0)
            return JS_ThrowTypeError(js, "Invalid signal binding batch");
        const uint32_t len = static_cast<uint32_t>(len64);
        for (uint32_t i = 0u; i < len; i += 2u) {
            const JSValue sv = JS_GetPropertyUint32(js, argv[0], i);
            if (JS_IsException(sv)) return JS_EXCEPTION;
            uint32_t slot = 0u;
            const int rc = JS_ToUint32(js, &slot, sv);
            JS_FreeValue(js, sv);
            if (rc != 0 || slot >= s->tree.binding_count)
                return JS_ThrowRangeError(js, "Invalid signal binding index");
            const JSValue val = JS_GetPropertyUint32(js, argv[0], i + 1u);
            if (JS_IsException(val)) return JS_EXCEPTION;
            const JSValue applied = patch_binding(s, slot, val);
            JS_FreeValue(js, val);
            if (JS_IsException(applied) || !JS_ToBool(js, applied)) return applied;
        }
        if (!s->rendering_script) ++s->tree_revision;
        return JS_TRUE;
    }
    if (argc & 1)
        return JS_ThrowTypeError(js, "Invalid signal binding batch");
    for (int i = 0; i < argc; i += 2) {
        uint32_t slot;
        if (JS_ToUint32(js, &slot, argv[i]) != 0 || slot >= s->tree.binding_count)
            return JS_ThrowRangeError(js, "Invalid signal binding index");
        const JSValue applied = patch_binding(s, slot, argv[i + 1]);
        if (JS_IsException(applied) || !JS_ToBool(js, applied)) return applied;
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
        const JSValue applied = patch_binding(s, slot, result);
        JS_FreeValue(js, result);
        if (JS_IsException(applied) || !JS_ToBool(js, applied)) return applied;
    }
    if (!s->rendering_script) ++s->tree_revision;
    return JS_TRUE;
}

bool ensure_graph(InlaySurface* s, JSValueConst global) {
    if (s->tree.uses_signals) return true;
    JSContext* js = s->js;
    const JSValue factory = JS_Eval(js, graph, sizeof(graph) - 1, "<signals>", JS_EVAL_TYPE_GLOBAL);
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

uint32_t alloc_binding_slot(InlaySurface* s, uint32_t node, SignalBindingKind kind,
                            uint32_t style_base_idx, uint8_t flags = SigBindFlagNone) {
    auto& t = s->tree;
    const uint32_t hard_cap = (s->desc.max_nodes <= (UINT32_MAX / 8u)) ? (s->desc.max_nodes * 8u) : UINT32_MAX;
    if (!inlay_grow_pod(t.bindings, t.binding_cap, t.binding_count + 1u, 8u, hard_cap)) {
        JS_ThrowOutOfMemory(s->js);
        return INLAY_UI_NONE;
    }
    const uint32_t slot = t.binding_count++;
    t.bindings[slot] = {node, 0u, 0u, INLAY_UI_NONE, style_base_idx, kind, flags, JS_UNDEFINED};
    t.styles[node].flags3 |= Nf3HasSignalBind;
    if (kind == SigBindText || kind == SigBindValue) t.styles[node].flags3 |= Nf3BoundText;
    return slot;
}

uint32_t register_style_base(InlaySurface* s, uint32_t node, bool default_col, uint16_t live_mask) {
    auto& t = s->tree;
    if (!inlay_grow_pod(t.style_bases, t.style_base_cap, t.style_base_count + 1u, 8u, s->desc.max_nodes)) {
        JS_ThrowOutOfMemory(s->js);
        return INLAY_UI_NONE;
    }
    const uint32_t idx = t.style_base_count++;
    auto& sb = t.style_bases[idx];
    sb = {};
    sb.static_style = t.styles[node];
    sb.node = node;
    sb.live_mask = live_mask;
    sb.default_col = default_col ? 1u : 0u;
    if (sb.static_style.cold_idx != INLAY_UI_NONE && sb.static_style.cold_idx < t.cold_visual_count) {
        sb.static_cold = t.cold_visuals[sb.static_style.cold_idx];
        sb.has_static_cold = 1u;
    }
    return idx;
}

bool attach_slot_to_js(InlaySurface* s, JSValueConst global, uint32_t slot, JSValueConst field, bool parts_array = false) {
    JSContext* js = s->js;
    const JSValue bind = JS_GetPropertyStr(js, global, parts_array ? "__inlay_bind_text_parts" : "__inlay_bind_signal");
    JSValue args[] = {JS_NewUint32(js, slot), field};
    const JSValue result = JS_Call(js, bind, global, 2, args);
    JS_FreeValue(js, result);
    JS_FreeValue(js, bind);
    return !JS_HasException(js);
}

bool signal_state_unchanged(InlaySurface* s, JSValueConst global) noexcept {
    JSContext* js = s->js;
    const JSValue st = JS_GetPropertyStr(js, global, "state");
    const bool saved_empty = !s->state || s->state_size == 0u ||
                             (s->state_size == 2u && s->state[0] == '{' && s->state[1] == '}');
    if (JS_IsUndefined(st) || JS_IsNull(st)) {
        JS_FreeValue(js, st);
        return saved_empty;
    }
    if (saved_empty && JS_IsObject(st)) {
        JSPropertyEnum* props = nullptr;
        uint32_t plen = 0u;
        if (JS_GetOwnPropertyNames(js, &props, &plen, st, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
            for (uint32_t i = 0u; i < plen; ++i) JS_FreeAtom(js, props[i].atom);
            js_free(js, props);
            JS_FreeValue(js, st);
            return plen == 0u;
        }
    }
    const JSValue json = JS_JSONStringify(js, st, JS_UNDEFINED, JS_UNDEFINED);
    JS_FreeValue(js, st);
    if (JS_IsException(json) || JS_IsUndefined(json)) {
        JS_FreeValue(js, json);
        return false;
    }
    size_t len = 0u;
    const char* chars = JS_ToCStringLen(js, &len, json);
    bool same = false;
    if (chars) {
        if (saved_empty) same = (len == 2u && chars[0] == '{' && chars[1] == '}');
        else same = (len == s->state_size && std::memcmp(chars, s->state, len) == 0);
        JS_FreeCString(js, chars);
    }
    JS_FreeValue(js, json);
    return same;
}
} // namespace

void inlay_ui_register_signals(InlaySurface* s, JSValueConst global) {
    s->tree.uses_signals = false;
    for (int i = 0; i < int(sizeof(api) / sizeof(*api)); ++i) {
        JS_SetPropertyStr(s->js, global, api[i],
                          JS_NewCFunctionMagic(s->js, lazy_api, api[i], 1, JS_CFUNC_generic_magic, i));
    }
}

void inlay_ui_signal_phase(InlaySurface* s, JSValueConst global, const char* phase) {
    const JSValue fn = JS_GetPropertyStr(s->js, global, phase);
    const JSValue result = JS_Call(s->js, fn, global, 0, nullptr);
    JS_FreeValue(s->js, result);
    JS_FreeValue(s->js, fn);
}

bool inlay_ui_is_signal_value(InlaySurface* s, JSValueConst v) noexcept {
    if (!JS_IsObject(v) || JS_IsNull(v) || JS_IsArray(v) || JS_IsFunction(s->js, v)) return false;
    const JSAtom tag = inlay_ui_ext(s)->atom_sig_tag;
    if (tag == JS_ATOM_NULL) return false;
    return JS_HasProperty(s->js, v, tag) > 0;
}

bool inlay_ui_bind_node_signals(InlaySurface* s, JSValueConst props, uint32_t node,
                                InlayUiKind kind, bool default_col_hint) {
    JSContext* js = s->js;
    struct PendingBind {
        SignalBindingKind kind;
        JSValue val;
        bool explicit_bind;
    };
    PendingBind pending[18];
    uint32_t pcount = 0u;
    uint16_t live_mask = SigLiveNone;
    bool has_cls_or_style = false;

    auto free_pending = [&]() noexcept {
        for (uint32_t i = 0u; i < pcount; ++i) JS_FreeValue(js, pending[i].val);
    };
    auto add_prop = [&](const char* name, SignalBindingKind bkind, uint16_t mask_bit, bool explicit_bind) -> bool {
        if (pcount >= 18u) return true;
        const JSValue v = JS_GetPropertyStr(js, props, name);
        if (JS_IsException(v)) return false;
        if (JS_IsUndefined(v)) return true;
        if (!explicit_bind && !inlay_ui_is_reactive_value(s, v)) {
            JS_FreeValue(js, v);
            return true;
        }
        pending[pcount++] = {bkind, v, explicit_bind};
        live_mask |= mask_bit;
        if (bkind == SigBindCls || bkind == SigBindStyle) has_cls_or_style = true;
        return true;
    };

    // 1. Style/cls bindings first (ordered before sibling field overrides).
    if (!add_prop("bindCls", SigBindCls, SigLiveNone, true) ||
        !add_prop("cls", SigBindCls, SigLiveNone, false) ||
        !add_prop("className", SigBindCls, SigLiveNone, false) ||
        !add_prop("bindStyle", SigBindStyle, SigLiveNone, true) ||
        !add_prop("style", SigBindStyle, SigLiveNone, false)) {
        free_pending();
        return false;
    }

    // 2. Text / Value bindings.
    const bool is_input = (kind == INLAY_UI_INPUT);
    const bool is_num_widget = (kind == INLAY_UI_PROGRESS || kind == INLAY_UI_SLIDER);
    if (!add_prop("bindText", SigBindText, SigLiveNone, true) ||
        !add_prop("text", SigBindText, SigLiveNone, false)) {
        free_pending();
        return false;
    }
    if (is_input) {
        if (!add_prop("bindValue", SigBindValue, SigLiveNone, true) ||
            !add_prop("value", SigBindValue, SigLiveNone, false)) {
            free_pending();
            return false;
        }
    } else if (is_num_widget) {
        if (!add_prop("bindValue", SigBindNumValue, SigLiveNumValue, true) ||
            !add_prop("bindProgress", SigBindNumValue, SigLiveNumValue, true) ||
            !add_prop("value", SigBindNumValue, SigLiveNumValue, false) ||
            !add_prop("progress", SigBindNumValue, SigLiveNumValue, false)) {
            free_pending();
            return false;
        }
    } else if (kind == INLAY_UI_TOGGLE || kind == INLAY_UI_CHECKBOX ||
               kind == INLAY_UI_TAB || kind == INLAY_UI_OPTION ||
               kind == INLAY_UI_SELECT || kind == INLAY_UI_COMBOBOX ||
               kind == INLAY_UI_MENU_ITEM || kind == INLAY_UI_BUTTON ||
               kind == INLAY_UI_BADGE) {
        if (!add_prop("label", SigBindText, SigLiveNone, false)) {
            free_pending();
            return false;
        }
    } else if (kind == INLAY_UI_MODAL) {
        if (!add_prop("title", SigBindText, SigLiveNone, false)) {
            free_pending();
            return false;
        }
    }
    if (kind == INLAY_UI_PROGRESS || kind == INLAY_UI_SLIDER) {
        if (!add_prop("label", SigBindText, SigLiveNone, false)) {
            free_pending();
            return false;
        }
    }

    // 3. Visual, sizing, state & visibility bindings (applicable to all widget kinds).
    if (!add_prop("bindOpacity", SigBindOpacity, SigLiveOpacity, true) ||
        !add_prop("opacity", SigBindOpacity, SigLiveOpacity, false) ||
        !add_prop("bindColor", SigBindColor, SigLiveColor, true) ||
        !add_prop("color", SigBindColor, SigLiveColor, false) ||
        !add_prop("bindBg", SigBindBg, SigLiveBg, true) ||
        !add_prop("bg", SigBindBg, SigLiveBg, false) ||
        !add_prop("background", SigBindBg, SigLiveBg, false) ||
        !add_prop("bindBorderColor", SigBindBorderColor, SigLiveBorderColor, true) ||
        !add_prop("borderColor", SigBindBorderColor, SigLiveBorderColor, false) ||
        !add_prop("bindDisabled", SigBindDisabled, SigLiveDisabled, true) ||
        !add_prop("disabled", SigBindDisabled, SigLiveDisabled, false) ||
        !add_prop("bindChecked", SigBindChecked, SigLiveChecked, true) ||
        !add_prop("checked", SigBindChecked, SigLiveChecked, false) ||
        !add_prop("bindOpen", SigBindOpen, SigLiveOpen, true) ||
        !add_prop("open", SigBindOpen, SigLiveOpen, false) ||
        !add_prop("bindVisible", SigBindVisible, SigLiveHidden, true) ||
        !add_prop("visible", SigBindVisible, SigLiveHidden, false) ||
        !add_prop("show", kind == INLAY_UI_PRESENCE ? SigBindOpen : SigBindVisible,
                  kind == INLAY_UI_PRESENCE ? SigLiveOpen : SigLiveHidden, false) ||
        !add_prop("bindHidden", SigBindHidden, SigLiveHidden, true) ||
        !add_prop("hidden", SigBindHidden, SigLiveHidden, false) ||
        !add_prop("bindWidth", SigBindWidth, SigLiveWidth, true) ||
        !add_prop("width", SigBindWidth, SigLiveWidth, false) ||
        !add_prop("bindHeight", SigBindHeight, SigLiveHeight, true) ||
        !add_prop("height", SigBindHeight, SigLiveHeight, false)) {
        free_pending();
        return false;
    }

    if (pcount == 0u) return true;

    const JSValue global = JS_GetGlobalObject(js);
    bool ok = ensure_graph(s, global);
    uint32_t style_base_idx = INLAY_UI_NONE;
    if (ok && has_cls_or_style) {
        const bool default_col = default_col_hint ||
            kind == INLAY_UI_SCROLL || kind == INLAY_UI_CARD || kind == INLAY_UI_FORM ||
            kind == INLAY_UI_MODAL || kind == INLAY_UI_POPOVER || kind == INLAY_UI_TOOLTIP ||
            kind == INLAY_UI_TREE || kind == INLAY_UI_MENU || kind == INLAY_UI_CONTEXT_MENU ||
            kind == INLAY_UI_ACCORDION || kind == INLAY_UI_TOAST || kind == INLAY_UI_TABLE ||
            kind == INLAY_UI_DOCK_PANE || kind == INLAY_UI_SHEET || kind == INLAY_UI_HOVER_CARD ||
            kind == INLAY_UI_RADIO_GROUP || kind == INLAY_UI_COLOR_PICKER ||
            kind == INLAY_UI_VIEW_ZONE || kind == INLAY_UI_DIFF_VIEW ||
            kind == INLAY_UI_PRESENCE || kind == INLAY_UI_SWIPEABLE || kind == INLAY_UI_SELECTION_GROUP ||
            kind == INLAY_UI_SAFE_AREA || kind == INLAY_UI_PULL_TO_REFRESH || kind == INLAY_UI_NAVIGATION_STACK;
        style_base_idx = register_style_base(s, node, default_col, live_mask);
        if (style_base_idx == INLAY_UI_NONE) ok = false;
    }

    auto has_non_null_prop = [&](const char* name) -> bool {
        const JSValue v = JS_GetPropertyStr(js, props, name);
        const bool present = !JS_IsException(v) && !JS_IsUndefined(v) && !JS_IsNull(v);
        JS_FreeValue(js, v);
        return present;
    };
    const uint8_t bind_flags =
        (has_cls_or_style || has_non_null_prop("cls") || has_non_null_prop("className") ||
         has_non_null_prop("style"))
            ? SigBindFlagHasBaseStyle
            : SigBindFlagNone;

    for (uint32_t i = 0u; ok && i < pcount; ++i) {
        const SignalBindingKind bk = pending[i].kind;
        if ((bk == SigBindValue && is_input) ||
            (bk == SigBindChecked && (kind == INLAY_UI_TOGGLE || kind == INLAY_UI_CHECKBOX))) {
            auto* extra = inlay_ui_ensure_core_extra(s, node);
            if (!extra) { ok = false; break; }
            extra->flags2 |= Cef2ControlledVal;
        }
        const uint32_t slot = alloc_binding_slot(s, node, bk, style_base_idx, bind_flags);
        if (slot == INLAY_UI_NONE) { ok = false; break; }
        ok = attach_slot_to_js(s, global, slot, pending[i].val, false);
    }

    JS_FreeValue(js, global);
    free_pending();
    return ok && !JS_HasException(js);
}

bool inlay_ui_bind_text_children_signal(InlaySurface* s, JSValueConst children, uint32_t node) {
    JSContext* js = s->js;
    const JSValue global = JS_GetGlobalObject(js);
    bool ok = ensure_graph(s, global);
    if (ok) {
        const uint32_t slot = alloc_binding_slot(s, node, SigBindText, INLAY_UI_NONE);
        if (slot == INLAY_UI_NONE) {
            ok = false;
        } else if (JS_IsArray(children)) {
            uint32_t len = 0u;
            const JSValue lv = JS_GetProperty(js, children, inlay_ui_ext(s)->atoms.length);
            JS_ToUint32(js, &len, lv);
            JS_FreeValue(js, lv);
            if (len == 1u) {
                const JSValue c0 = JS_GetPropertyUint32(js, children, 0u);
                if (inlay_ui_is_reactive_value(s, c0)) {
                    ok = attach_slot_to_js(s, global, slot, c0, false);
                } else {
                    ok = attach_slot_to_js(s, global, slot, children, true);
                }
                JS_FreeValue(js, c0);
            } else {
                ok = attach_slot_to_js(s, global, slot, children, true);
            }
        } else {
            ok = attach_slot_to_js(s, global, slot, children, false);
        }
    }
    JS_FreeValue(js, global);
    return ok && !JS_HasException(js);
}

void inlay_ui_signal_tick_begin(InlaySurface* s, JSValueConst global) noexcept {
    if (!s->tree.uses_signals) return;
    JS_SetPropertyStr(s->js, global, "__inlay_sig_touched", JS_FALSE);
}

bool inlay_ui_signal_result(InlaySurface* s, JSValueConst global, JSValueConst result) {
    if (!s->tree.uses_signals || !JS_IsSymbol(result)) return false;
    const JSValue token = JS_GetPropertyStr(s->js, global, "__inlay_signal_token");
    const bool local = JS_IsStrictEqual(s->js, result, token);
    JS_FreeValue(s->js, token);
    return local;
}

bool inlay_ui_signal_can_stay_local(InlaySurface* s, JSValueConst global, JSValueConst result) {
    if (inlay_ui_signal_result(s, global, result)) return true;
    if (!s->tree.uses_signals || s->pending_state || JS_IsJobPending(s->runtime)) return false;
    if (!inlay_ui_bool_prop(s, global, "__inlay_sig_touched")) return false;
    if (inlay_ui_bool_prop(s, global, "__inlay_dirty")) return false;
    return signal_state_unchanged(s, global);
}
