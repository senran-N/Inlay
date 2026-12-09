#include "inlay_ui_internal.h"
#if defined(INLAY_ENABLE_SCRIPT) && INLAY_ENABLE_SCRIPT
#include <SDL3/SDL_keycode.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <bcrypt.h>
#elif defined(__APPLE__)
#  include <stdlib.h>
#else
#  include <cerrno>
#  include <fcntl.h>
#  if !defined(__ANDROID__) || (defined(__ANDROID_API__) && __ANDROID_API__ >= 28)
#    include <sys/random.h>
#  endif
#  include <unistd.h>
#endif

struct HostEffect {
    HostEffect* previous;
    void (*apply)(InlaySurface*, const HostEffect*);
};

struct CommandEffect {
    CommandEffect* previous;
    EtchCommandDesc desc;
    bool remove;
};

struct LocalStorageMutation {
    LocalStorageMutation* previous;
    EtchStr key;
    EtchStr value;
};

namespace {

inline SurfaceStorage* ext(InlaySurface* s) noexcept { return inlay_ui_ext(s); }
inline const SurfaceStorage* ext(const InlaySurface* s) noexcept { return inlay_ui_ext(s); }

template <typename T, void (*Apply)(InlaySurface*, const T&)>
T* stage_effect(InlaySurface* s, size_t extra = 0u) {
    struct Entry { HostEffect effect; T value; };
    auto* entry = static_cast<Entry*>(js_mallocz(s->js, sizeof(Entry) + extra));
    if (!entry) return nullptr;
    auto* storage = ext(s);
    entry->effect = {storage->host_effects, [](InlaySurface* live, const HostEffect* effect) {
        Apply(live, reinterpret_cast<const Entry*>(effect)->value);
    }};
    storage->host_effects = &entry->effect;
    return &entry->value;
}

EtchStr copy_effect_text(char*& dest, EtchStr text) {
    if (!text.chars) return {};
    char* start = dest;
    std::memcpy(dest, text.chars, text.length);
    dest += text.length;
    *dest++ = '\0';
    return {start, text.length, false};
}

JSValue unavailable_during_load(JSContext* js, const char* operation) {
    return JS_ThrowTypeError(js, "%s requires committed UI execution", operation);
}

template <typename Fn>
bool peek_str_prop(InlaySurface* s, JSValueConst object, const char* name, Fn&& fn) {
    const JSValue v = JS_GetPropertyStr(s->js, object, name);
    if (JS_IsException(v)) return false;
    if (JS_IsUndefined(v) || JS_IsNull(v)) {
        JS_FreeValue(s->js, v);
        return false;
    }
    size_t n = 0u;
    const char* chars = JS_ToCStringLen(s->js, &n, v);
    bool matched = false;
    if (chars) {
        matched = fn(chars, n);
        JS_FreeCString(s->js, chars);
    }
    JS_FreeValue(s->js, v);
    return matched;
}

} // namespace

void inlay_ui_release_async_action(InlaySurface* s, AsyncActionSlot& slot, bool notify_host) noexcept {
    JS_FreeValue(s->js, slot.settle[0]);
    JS_FreeValue(s->js, slot.settle[1]);
    SDL_free(slot.payload);
    const uint32_t id = slot.id;
    const bool notify = notify_host && slot.phase == AsyncActionPhase::Started;
    slot = {};
    if (notify) {
        slot.id = id;
        slot.phase = AsyncActionPhase::Cancelled;
    }
}

void inlay_ui_retire_async_actions(InlaySurface* s) noexcept {
    auto* storage = ext(s);
    if (auto* slots = storage->async_actions) {
        for (uint32_t i = 0u; i < storage->async_action_cap; ++i) {
            auto& slot = slots[i];
            if (slot.phase == AsyncActionPhase::Queued || slot.phase == AsyncActionPhase::Started) {
                inlay_ui_release_async_action(s, slot, true);
            }
        }
    }
}

AsyncActionSlot* inlay_ui_find_async_action(InlaySurface* s, uint32_t id) noexcept {
    auto* storage = ext(s);
    if (auto* slots = storage->async_actions) {
        for (uint32_t i = 0u; i < storage->async_action_cap; ++i) {
            if (slots[i].id == id) return &slots[i];
        }
    }
    return nullptr;
}



// ============================================================================
// Action Permission Policy, Audit Gate & JS Host Globals
// ============================================================================

namespace {

// ============================================================================
// Action Permission Policy & Audit Gate
// ============================================================================

const ActionPolicyEntry* find_action_policy(const InlaySurface* s, EtchStr name) noexcept {
    const auto* storage = ext(s);
    for (uint32_t i = 0u; i < storage->action_policy_count; ++i) {
        if (inlay_ui_equal(name, storage->action_policies[i].name)) {
            return &storage->action_policies[i];
        }
    }
    return nullptr;
}

bool json_object_has_key(EtchStr payload, const char* key, size_t key_len) noexcept {
    if (!payload.chars || payload.length < 2u || !key || key_len == 0u) return false;
    const char* p = payload.chars;
    const char* end = p + payload.length;
    auto skip_ws = [&]() noexcept {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    };
    auto skip_str = [&]() noexcept -> bool {
        if (p >= end || *p != '"') return false;
        ++p;
        while (p < end) {
            if (*p == '\\') {
                ++p;
                if (p < end) ++p;
                continue;
            }
            if (*p == '"') {
                ++p;
                return true;
            }
            ++p;
        }
        return false;
    };
    skip_ws();
    if (p >= end || *p != '{') return false;
    ++p;
    while (p < end) {
        skip_ws();
        if (p >= end || *p == '}') return false;
        if (*p != '"') return false;
        const char* kstart = p + 1;
        if (!skip_str()) return false;
        const char* kend = p - 1;
        skip_ws();
        if (p >= end || *p != ':') return false;
        ++p;
        if (size_t(kend - kstart) == key_len && std::memcmp(kstart, key, key_len) == 0) {
            return true;
        }
        int depth = 0;
        while (p < end) {
            const char ch = *p;
            if (ch == '"') {
                if (!skip_str()) return false;
                continue;
            }
            if (ch == '{' || ch == '[') {
                ++depth;
            } else if (ch == '}' || ch == ']') {
                if (depth == 0) break;
                --depth;
            } else if (ch == ',' && depth == 0) {
                ++p;
                break;
            }
            ++p;
        }
    }
    return false;
}

bool payload_satisfies_required_keys(const char* csv, EtchStr payload) noexcept {
    if (!csv || !csv[0]) return true;
    const char* p = csv;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        if (!*p) break;
        const char* tok = p;
        while (*p && *p != ',') ++p;
        const char* tok_end = p;
        while (tok_end > tok && (tok_end[-1] == ' ' || tok_end[-1] == '\t')) --tok_end;
        const size_t len = size_t(tok_end - tok);
        if (len > 0u && !json_object_has_key(payload, tok, len)) {
            return false;
        }
    }
    return true;
}

bool check_action_authorized_impl(InlaySurface* s, EtchStr name, EtchStr payload) {
    const ActionPolicyEntry* pol = find_action_policy(s, name);
    const InlayActionPermission perm = pol ? pol->permission : INLAY_ACTION_READ;
    const bool req_approval = pol ? pol->require_approval : false;
    if (pol && pol->required_keys_csv[0] != '\0') {
        if (!payload_satisfies_required_keys(pol->required_keys_csv, payload)) {
            return false;
        }
    }
    auto* storage = ext(s);
    if (storage->audit_fn) {
        if (storage->host_surface) {
            unavailable_during_load(s->js, "A synchronous action audit");
            return false;
        }
        return storage->audit_fn(s, name, perm, req_approval, payload, storage->audit_user);
    }
    if (req_approval) return false;
    return true;
}

struct ActionEffect {
    EtchStr name;
    EtchStr payload;
};

void apply_action(InlaySurface* live, const ActionEffect& effect) {
    if (!check_action_authorized_impl(live, effect.name, effect.payload)) return;
    for (uint32_t i = 0u; i < live->action_count; ++i) {
        const ActionBinding& binding = live->actions[i];
        if (inlay_ui_equal(effect.name, binding.name)) {
            binding.callback(live, effect.payload, binding.user);
            return;
        }
    }
}

JSValue js_action(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (argc < 1) return JS_ThrowTypeError(js, "action requires a name");
    const char* name = JS_ToCString(js, argv[0]);
    if (!name) return JS_EXCEPTION;
    ActionBinding binding{};
    for (uint32_t i = 0u; i < s->action_count; ++i) {
        if (!std::strcmp(name, s->actions[i].name)) {
            binding = s->actions[i];
            break;
        }
    }
    JS_FreeCString(js, name);
    if (!binding.callback) return JS_ThrowTypeError(js, "Action is not bound");
    const JSValue json =
        JS_JSONStringify(js, argc > 1 ? argv[1] : JS_NULL, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException(json)) return json;
    if (JS_IsUndefined(json)) return JS_ThrowTypeError(js, "Action payload is not JSON serializable");
    size_t length = 0u;
    const char* payload = JS_ToCStringLen(js, &length, json);
    bool allowed = false;
    const uint32_t max_payload = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (payload && length <= max_payload) {
        const EtchStr name_str = {binding.name, static_cast<uint32_t>(std::strlen(binding.name)), false};
        const EtchStr payload_str = {payload, static_cast<uint32_t>(length), false};
        if (check_action_authorized_impl(s, name_str, payload_str)) {
            if (ext(s)->host_surface) {
                auto* effect = stage_effect<ActionEffect, apply_action>(s, name_str.length + length + 2u);
                if (effect) {
                    char* text = reinterpret_cast<char*>(effect + 1);
                    effect->name = copy_effect_text(text, name_str);
                    effect->payload = copy_effect_text(text, payload_str);
                    allowed = true;
                }
            } else {
                allowed = true;
                binding.callback(s, payload_str, binding.user);
            }
        }
    } else if (payload) {
        JS_ThrowTypeError(js, "Action payload exceeds max_state_bytes");
    }
    if (payload) JS_FreeCString(js, payload);
    JS_FreeValue(js, json);
    return JS_HasException(js) ? JS_EXCEPTION : JS_NewBool(js, allowed);
}

JSValue settle_async_action(InlaySurface* s, AsyncActionSlot& slot, JSValueConst result,
                           bool success, bool notify_host) {
    JSValue function = JS_DupValue(s->js, slot.settle[success ? 0 : 1]);
    inlay_ui_release_async_action(s, slot, notify_host);
    JSValue completed = JS_Call(s->js, function, JS_UNDEFINED, 1, &result);
    JS_FreeValue(s->js, function);
    return completed;
}

JSValue js_cancel_async_action(JSContext* js, JSValueConst, int, JSValueConst*, int, JSValueConst* data) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    uint32_t id = 0u;
    if (JS_ToUint32(js, &id, data[0]) < 0) return JS_EXCEPTION;
    auto* slot = inlay_ui_find_async_action(s, id);
    if (!slot || slot->phase == AsyncActionPhase::Cancelled) return JS_NewBool(js, false);
    const JSValue error = JS_NewError(js);
    if (JS_IsException(error)) return error;
    if (JS_SetPropertyStr(js, error, "name", JS_NewString(js, "AbortError")) < 0 ||
        JS_SetPropertyStr(js, error, "message", JS_NewString(js, "Async action cancelled")) < 0) {
        JS_FreeValue(js, error);
        return JS_EXCEPTION;
    }
    JSValue done = settle_async_action(s, *slot, error, false, true);
    JS_FreeValue(js, error);
    if (JS_IsException(done)) return done;
    JS_FreeValue(js, done);
    return JS_NewBool(js, true);
}

JSValue js_request_async_action(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    auto* storage = ext(s);
    if (s->stats.has_error) return JS_ThrowTypeError(js, "Surface has an error");
    if (storage->async_actions_closed) return JS_ThrowTypeError(js, "Async actions are closed");
    if (argc < 1 || !JS_IsString(argv[0])) return JS_ThrowTypeError(js, "request requires an action name");
    size_t name_length = 0u;
    const char* name = JS_ToCStringLen(js, &name_length, argv[0]);
    if (!name) return JS_EXCEPTION;
    uint32_t name_index = 0u;
    for (; name_index < storage->async_action_name_count; ++name_index) {
        const char* allowed = storage->async_action_names[name_index].value;
        if (name_length == std::strlen(allowed) && std::memcmp(name, allowed, name_length) == 0) break;
    }
    JS_FreeCString(js, name);
    if (name_index == storage->async_action_name_count) {
        return JS_ThrowTypeError(js, "Async action is not allowed");
    }

    const JSValue json = JS_JSONStringify(js, argc > 1 ? argv[1] : JS_NULL, JS_UNDEFINED, JS_UNDEFINED);
    if (JS_IsException(json)) return json;
    if (JS_IsUndefined(json)) return JS_ThrowTypeError(js, "Async action payload must be JSON serializable");
    size_t payload_length = 0u;
    const char* payload = JS_ToCStringLen(js, &payload_length, json);
    JS_FreeValue(js, json);
    if (!payload) return JS_EXCEPTION;
    if (payload_length > kAsyncPayloadLimit) {
        JS_FreeCString(js, payload);
        return JS_ThrowTypeError(js, "Async action payload exceeds 16 MiB");
    }
    {
        const char* allowed_name = storage->async_action_names[name_index].value;
        const EtchStr name_str = {allowed_name, static_cast<uint32_t>(std::strlen(allowed_name)), true};
        const EtchStr payload_str = {payload, static_cast<uint32_t>(payload_length), false};
        if (!check_action_authorized_impl(s, name_str, payload_str)) {
            JS_FreeCString(js, payload);
            return JS_HasException(js) ? JS_EXCEPTION : JS_ThrowTypeError(js, "Async action blocked by policy");
        }
    }
    // JSON serialization can run toJSON and enqueue another action.
    AsyncActionSlot* slot = nullptr;
    for (uint32_t i = 0u; i < storage->async_action_cap; ++i) {
        if (storage->async_actions[i].phase == AsyncActionPhase::Empty) {
            slot = &storage->async_actions[i];
            break;
        }
    }
    if (!slot && storage->async_action_cap < kAsyncActionHardCap) {
        const uint32_t old_cap = storage->async_action_cap;
        if (inlay_ui_ensure_async_actions_cap(s, old_cap + 1u)) {
            slot = &storage->async_actions[old_cap];
        }
    }
    if (!slot || storage->next_async_action == UINT32_MAX) {
        JS_FreeCString(js, payload);
        return JS_ThrowInternalError(js, "Async action capacity exceeded");
    }
    auto* copy = static_cast<char*>(SDL_malloc(payload_length));
    if (copy) std::memcpy(copy, payload, payload_length);
    JS_FreeCString(js, payload);
    if (!copy) return JS_ThrowOutOfMemory(js);

    const JSValue promise = JS_NewPromiseCapability(js, slot->settle);
    if (JS_IsException(promise)) {
        SDL_free(copy);
        return promise;
    }
    slot->id = ++storage->next_async_action;
    slot->payload = copy;
    slot->payload_length = static_cast<uint32_t>(payload_length);
    slot->name_index = name_index;
    slot->phase = AsyncActionPhase::Queued;
    JSValue id = JS_NewUint32(js, slot->id);
    const JSValue cancel = JS_NewCFunctionData(js, js_cancel_async_action, 0, 0, 1, &id);
    if (JS_IsException(cancel) || JS_DefinePropertyValueStr(js, promise, "cancel", cancel, 0) < 0) {
        inlay_ui_release_async_action(s, *slot, false);
        JS_FreeValue(js, promise);
        return JS_EXCEPTION;
    }
    return promise;
}

JSValue schedule_js_timer(JSContext* js, int argc, JSValueConst* argv, bool is_interval, bool is_raf) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    double delay = 0.0;
    if (argc < 1 || !JS_IsFunction(js, argv[0])) {
        return JS_ThrowTypeError(js, "Invalid timer");
    }
    if (!is_raf) {
        if (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
            if (JS_ToFloat64(js, &delay, argv[1]) < 0) return JS_EXCEPTION;
            if (!std::isfinite(delay) || delay < 0.0) delay = 0.0;
            else if (delay > 86400000.0) delay = 86400000.0;
        }
        if (is_interval && delay < 1.0) delay = 1.0;
    }
    TimerEntry* slot = nullptr;
    for (uint32_t i = 0u; i < s->timer_cap; ++i) {
        if (JS_IsUndefined(s->timers[i].function)) {
            slot = &s->timers[i];
            break;
        }
    }
    if (!slot && s->timer_cap < kTimerHardCap) {
        const uint32_t old_cap = s->timer_cap;
        if (inlay_ui_ensure_timers_cap(s, old_cap + 1u)) {
            slot = &s->timers[old_cap];
        }
    }
    if (slot) {
        JSValue args_arr = JS_UNDEFINED;
        if (!is_raf && argc > 2) {
            args_arr = JS_NewArray(js);
            if (JS_IsException(args_arr)) return args_arr;
            const int cap_args = argc - 2 > 64 ? 64 : (argc - 2);
            for (int ai = 0; ai < cap_args; ++ai) {
                if (JS_DefinePropertyValueUint32(js, args_arr, static_cast<uint32_t>(ai),
                                                 JS_DupValue(js, argv[2 + ai]), JS_PROP_C_W_E) < 0) {
                    JS_FreeValue(js, args_arr);
                    return JS_EXCEPTION;
                }
            }
        }
        slot->function = JS_DupValue(js, argv[0]);
        slot->args = args_arr;
        slot->due = inlay_ui_now_ms(s) + (is_raf ? 0.0 : delay);
        slot->interval_ms = is_interval ? delay : 0.0;
        slot->id = ++s->next_timer;
        slot->is_raf = is_raf;
        if (is_raf && s->etch && !ext(s)->host_surface) etch_request_redraw(s->etch);
        return JS_NewUint32(js, slot->id);
    }
    return JS_ThrowInternalError(js, "Timer capacity exceeded");
}

JSValue js_set_timeout(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return schedule_js_timer(js, argc, argv, false, false);
}

JSValue js_set_interval(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return schedule_js_timer(js, argc, argv, true, false);
}

JSValue js_request_animation_frame(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return schedule_js_timer(js, argc, argv, false, true);
}

JSValue js_clear_timeout(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    uint32_t id = 0u;
    if (argc && JS_ToUint32(js, &id, argv[0]) < 0) return JS_EXCEPTION;
    for (uint32_t i = 0u; i < s->timer_cap; ++i) {
        auto& timer = s->timers[i];
        if (timer.id == id && id != 0u) {
            JS_FreeValue(js, timer.function);
            JS_FreeValue(js, timer.args);
            timer.function = JS_UNDEFINED;
            timer.args = JS_UNDEFINED;
            timer.due = 0.0;
            timer.interval_ms = 0.0;
            timer.id = 0u;
            timer.is_raf = false;
        }
    }
    return JS_UNDEFINED;
}

struct ConsoleEffect {
    InlayConsoleLevel level;
    EtchStr message;
};

void apply_console(InlaySurface* live, const ConsoleEffect& effect) {
    inlay_ui_inspector_push_console(live, effect.level, effect.message.chars, effect.message.length);
    if (live->console_fn) live->console_fn(live, effect.level, effect.message, live->console_user_data);
}

JSValue js_console_emit(JSContext* js, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s) return JS_UNDEFINED;
    char stack_buf[1024];
    char* heap_buf = nullptr;
    char* dst = stack_buf;
    size_t cap = sizeof(stack_buf);
    size_t len = 0u;
    auto append = [&](const char* p, size_t n) {
        if (!p || n == 0u) return;
        if (len + n + 1u > cap) {
            size_t ncap = cap * 2u;
            while (ncap < len + n + 1u) ncap *= 2u;
            if (ncap > 65536u) ncap = 65536u;
            if (len + 1u >= ncap) return;
            auto* nb = static_cast<char*>(heap_buf ? SDL_realloc(heap_buf, ncap) : SDL_malloc(ncap));
            if (!nb) return;
            if (!heap_buf && len > 0u) std::memcpy(nb, stack_buf, len);
            heap_buf = nb;
            dst = heap_buf;
            cap = ncap;
        }
        const size_t avail = cap - 1u - len;
        const size_t take = n < avail ? n : avail;
        if (take > 0u) {
            std::memcpy(dst + len, p, take);
            len += take;
        }
    };
    for (int i = 0; i < argc; ++i) {
        if (i > 0) append(" ", 1u);
        JSValue str_v = JS_UNDEFINED;
        bool use_json = JS_IsObject(argv[i]) && !JS_IsNull(argv[i]) && !JS_IsFunction(js, argv[i]);
        if (use_json) {
            str_v = JS_JSONStringify(js, argv[i], JS_UNDEFINED, JS_UNDEFINED);
            if (JS_IsException(str_v)) {
                JS_FreeValue(js, JS_GetException(js));
                str_v = JS_UNDEFINED;
                use_json = false;
            } else if (JS_IsUndefined(str_v)) {
                use_json = false;
            }
        }
        size_t slen = 0u;
        const char* cs = JS_ToCStringLen(js, &slen, use_json ? str_v : argv[i]);
        if (cs) {
            append(cs, slen);
            JS_FreeCString(js, cs);
        } else if (JS_HasException(js)) {
            JS_FreeValue(js, JS_GetException(js));
        }
        if (use_json) JS_FreeValue(js, str_v);
    }
    dst[len] = '\0';
    const auto level = static_cast<InlayConsoleLevel>(magic);
    const EtchStr message{dst, static_cast<uint32_t>(len), false};
    if (ext(s)->host_surface) {
        auto* effect = stage_effect<ConsoleEffect, apply_console>(s, len + 1u);
        if (effect) {
            char* text = reinterpret_cast<char*>(effect + 1);
            *effect = {level, copy_effect_text(text, message)};
        }
    } else {
        apply_console(s, {level, message});
    }
    SDL_free(heap_buf);
    return JS_HasException(js) ? JS_EXCEPTION : JS_UNDEFINED;
}

uint32_t find_rendered_node_rec(const InlaySurface* s, uint32_t idx, uint32_t parent_id,
                                uint32_t target_raw_id, uint32_t depth, uint32_t* out_node_idx) noexcept {
    if (idx == INLAY_UI_NONE || idx >= s->tree.node_count || depth > 64u) return 0u;
    const auto& n = s->tree.nodes[idx];
    const uint32_t eid = etch_id_index(parent_id, n.id);
    if (n.id == target_raw_id) {
        if (out_node_idx) *out_node_idx = idx;
        return eid;
    }
    for (uint32_t ch = n.first_child; ch != INLAY_UI_NONE; ch = s->tree.nodes[ch].next_sibling) {
        const uint32_t found = find_rendered_node_rec(s, ch, eid, target_raw_id, depth + 1u, out_node_idx);
        if (found != 0u) return found;
    }
    return 0u;
}

uint32_t resolve_js_element_id(const InlaySurface* s, JSContext* js, JSValueConst val,
                               InlayUiKind* kind = nullptr) noexcept {
    if (kind) *kind = INLAY_UI_BOX;
    if (!s || JS_IsUndefined(val) || JS_IsNull(val)) return 0u;
    if (JS_IsNumber(val)) {
        uint32_t u = 0u;
        return JS_ToUint32(js, &u, val) == 0 ? u : 0u;
    }
    size_t n = 0u;
    const char* chars = JS_ToCStringLen(js, &n, val);
    if (!chars || n == 0u) {
        if (chars) JS_FreeCString(js, chars);
        return 0u;
    }
    const uint32_t h = inlay_fnv1a_32(chars, n, 2166136261u);
    const uint32_t raw_id = h ? h : 1u;
    JS_FreeCString(js, chars);
    const InlaySurface* target = s;
    if (!s->tree.node_count && ext(s)->host_surface) target = ext(s)->host_surface;
    if (target->tree.node_count > 0u && ext(target)->last_view_id != 0u) {
        uint32_t index = INLAY_UI_NONE;
        const uint32_t found = find_rendered_node_rec(target, 0u, ext(target)->last_view_id, raw_id, 0u, &index);
        if (found != 0u) {
            if (kind) *kind = target->tree.nodes[index].kind;
            return found;
        }
    }
    return raw_id;
}

enum class ViewOperation { Focus, Scroll, Bottom, IntoView };

struct ViewEffect {
    ViewOperation operation;
    uint32_t id;
    InlayUiKind kind;
    uint32_t item;
    double x;
    double y;
};

void apply_view_effect(InlaySurface* live, const ViewEffect& effect) {
    EtchContext* prev = etch_current_context();
    etch_set_current_context(live->etch);
    const uint32_t id = effect.id;
    switch (effect.operation) {
        case ViewOperation::Focus:
            etch_request_focus(id);
            break;
        case ViewOperation::Scroll:
            if (effect.kind == INLAY_UI_VIRTUAL_LIST) {
                etch_set_virtual_list_scroll_offset(id, effect.y < 0.0 ? 0.0 : effect.y, true);
            } else if (effect.kind == INLAY_UI_CODE_EDITOR) {
                etch_code_editor_set_scroll_offset(id, {float(effect.x), float(effect.y)}, true);
            } else {
                etch_set_scroll_offset(id, {float(effect.x), float(effect.y)}, true);
            }
            break;
        case ViewOperation::Bottom:
            if (effect.kind == INLAY_UI_VIRTUAL_LIST) {
                etch_virtual_list_scroll_to_bottom(id, true);
            } else if (effect.kind == INLAY_UI_DOC) {
                inlay_doc_view_scroll_to_bottom(etch_id_index(id, 0xD0C0u), true);
            } else {
                const EtchVec2 max = etch_scroll_max(id);
                const EtchVec2 offset = etch_scroll_offset(id);
                etch_set_scroll_offset(id, {offset.x, max.y}, true);
                etch_set_scroll_stuck_to_bottom(id, true);
            }
            break;
        case ViewOperation::IntoView:
            etch_scroll_into_view(id, effect.item, float(effect.x));
            break;
    }
    etch_set_current_context(prev);
    etch_request_redraw(live->etch);
}

bool submit_view_effect(InlaySurface* s, const ViewEffect& effect) {
    if (!ext(s)->host_surface) {
        apply_view_effect(s, effect);
        return true;
    }
    auto* entry = stage_effect<ViewEffect, apply_view_effect>(s);
    if (!entry) return false;
    *entry = effect;
    return true;
}

JSValue js_focus_element(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewBool(js, false);
    InlayUiKind kind{};
    uint32_t eid = resolve_js_element_id(s, js, argv[0], &kind);
    if (JS_HasException(js)) return JS_EXCEPTION;
    if (!eid) return JS_NewBool(js, false);
    if (kind == INLAY_UI_TERMINAL) {
        eid = etch_id_index(eid, 0x7E4Au);
    }
    return submit_view_effect(s, {ViewOperation::Focus, eid, {}, 0u, 0.0, 0.0})
        ? JS_NewBool(js, true) : JS_EXCEPTION;
}

JSValue js_blur_element(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch) return JS_UNDEFINED;
    return submit_view_effect(s, {ViewOperation::Focus, 0u, {}, 0u, 0.0, 0.0})
        ? JS_UNDEFINED : JS_EXCEPTION;
}

JSValue js_scroll_to(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 3) return JS_NewBool(js, false);
    InlayUiKind kind{};
    const uint32_t eid = resolve_js_element_id(s, js, argv[0], &kind);
    if (JS_HasException(js)) return JS_EXCEPTION;
    double x = 0.0, y = 0.0;
    if (JS_ToFloat64(js, &x, argv[1]) < 0 || JS_ToFloat64(js, &y, argv[2]) < 0) {
        return JS_EXCEPTION;
    }
    if (!eid || !std::isfinite(x) || !std::isfinite(y)) {
        return JS_NewBool(js, false);
    }
    return submit_view_effect(s, {ViewOperation::Scroll, eid, kind, 0u, x, y})
        ? JS_NewBool(js, true) : JS_EXCEPTION;
}

JSValue js_scroll_to_bottom(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewBool(js, false);
    InlayUiKind kind{};
    const uint32_t eid = resolve_js_element_id(s, js, argv[0], &kind);
    if (JS_HasException(js)) return JS_EXCEPTION;
    if (!eid) return JS_NewBool(js, false);
    return submit_view_effect(s, {ViewOperation::Bottom, eid, kind, 0u, 0.0, 0.0})
        ? JS_NewBool(js, true) : JS_EXCEPTION;
}

JSValue js_scroll_into_view(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 2) return JS_NewBool(js, false);
    const uint32_t sc_id = resolve_js_element_id(s, js, argv[0]);
    if (JS_HasException(js)) return JS_EXCEPTION;
    const uint32_t item_id = resolve_js_element_id(s, js, argv[1]);
    if (JS_HasException(js)) return JS_EXCEPTION;
    double margin = 8.0;
    if (argc > 2 && JS_ToFloat64(js, &margin, argv[2]) < 0) return JS_EXCEPTION;
    if (!sc_id || !item_id || !std::isfinite(margin)) return JS_NewBool(js, false);
    return submit_view_effect(s, {ViewOperation::IntoView, sc_id, {}, item_id, margin, 0.0})
        ? JS_NewBool(js, true) : JS_EXCEPTION;
}

JSValue js_measure_element(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NULL;
    const uint32_t eid = resolve_js_element_id(s, js, argv[0]);
    if (JS_HasException(js)) return JS_EXCEPTION;
    if (!eid) return JS_NULL;
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    EtchElementGeometry geom = {};
    const bool ok = etch_element_geometry(eid, &geom);
    const EtchRect b = ok ? geom.bounds : etch_element_bounds(eid);
    etch_set_current_context(prev);
    if (!ok && b.w <= 0.f && b.h <= 0.f) return JS_NULL;
    const JSValue obj = JS_NewObject(js);
    if (JS_IsException(obj)) return obj;
    JS_SetPropertyStr(js, obj, "x", JS_NewFloat64(js, double(b.x)));
    JS_SetPropertyStr(js, obj, "y", JS_NewFloat64(js, double(b.y)));
    JS_SetPropertyStr(js, obj, "w", JS_NewFloat64(js, double(b.w)));
    JS_SetPropertyStr(js, obj, "h", JS_NewFloat64(js, double(b.h)));
    JS_SetPropertyStr(js, obj, "visible", JS_NewBool(js, ok && geom.visible_bounds.w > 0.f && geom.visible_bounds.h > 0.f));
    JS_SetPropertyStr(js, obj, "visibleX", JS_NewFloat64(js, double(geom.visible_bounds.x)));
    JS_SetPropertyStr(js, obj, "visibleY", JS_NewFloat64(js, double(geom.visible_bounds.y)));
    JS_SetPropertyStr(js, obj, "visibleW", JS_NewFloat64(js, double(geom.visible_bounds.w)));
    JS_SetPropertyStr(js, obj, "visibleH", JS_NewFloat64(js, double(geom.visible_bounds.h)));
    JS_SetPropertyStr(js, obj, "opacity", JS_NewFloat64(js, ok ? double(geom.opacity) : 1.0));
    return obj;
}

JSValue js_open_url(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewBool(js, false);
    size_t n = 0u;
    const char* u = JS_ToCStringLen(js, &n, argv[0]);
    if (!u) return JS_EXCEPTION;
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (ext(s)->host_surface) {
        JS_FreeCString(js, u);
        return unavailable_during_load(js, "openUrl");
    }
    const bool ok = etch_open_url({u, static_cast<uint32_t>(n), false});
    JS_FreeCString(js, u);
    return JS_NewBool(js, ok);
}

JSValue js_notify_desktop(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewBool(js, false);
    size_t tlen = 0u, blen = 0u;
    const char* title = JS_ToCStringLen(js, &tlen, argv[0]);
    if (!title) return JS_EXCEPTION;
    const bool has_body = argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]);
    const char* body = has_body ? JS_ToCStringLen(js, &blen, argv[1]) : nullptr;
    if (has_body && !body) {
        JS_FreeCString(js, title);
        return JS_EXCEPTION;
    }
    EtchDesktopNotificationDesc d = etch_desktop_notification_desc_default();
    d.title = {title, static_cast<uint32_t>(tlen), false};
    d.body = {body ? body : "", static_cast<uint32_t>(blen), false};
    if (argc > 2 && JS_IsObject(argv[2]) && !JS_IsNull(argv[2])) {
        d.silent = inlay_ui_bool_prop(s, argv[2], "silent");
        uint32_t tag = 0u;
        if (!JS_HasException(js) && inlay_ui_opt_uint_prop(s, argv[2], "tag", UINT32_MAX, &tag)) d.tag = tag;
        if (JS_HasException(js)) {
            JS_FreeCString(js, title);
            if (body) JS_FreeCString(js, body);
            return JS_EXCEPTION;
        }
    }
    const bool staged = ext(s)->host_surface != nullptr;
    const bool ok = !staged && etch_notify_desktop(s->etch, &d);
    JS_FreeCString(js, title);
    if (body) JS_FreeCString(js, body);
    return staged ? unavailable_during_load(js, "notifyDesktop") : JS_NewBool(js, ok);
}

struct DialogEffect {
    const char* location;
    EtchFileDialogFilter* filters;
    uint32_t filter_count;
    uint32_t slot;
    uint32_t tag;
    uint8_t kind;
    bool allow_many;
};

bool start_dialog(InlaySurface* live, const DialogEffect& dialog) {
    if (dialog.kind == 0u) {
        return etch_open_file_dialog(live->etch, nullptr, dialog.filters, dialog.filter_count,
                                     dialog.location, dialog.tag, dialog.allow_many);
    }
    if (dialog.kind == 1u) {
        return etch_open_folder_dialog(live->etch, nullptr, dialog.location, dialog.tag, dialog.allow_many);
    }
    return etch_open_save_file_dialog(live->etch, nullptr, dialog.filters, dialog.filter_count,
                                      dialog.location, dialog.tag);
}

void apply_dialog(InlaySurface* live, const DialogEffect& dialog) {
    ext(live)->pending_dialogs[dialog.slot].start_failed = !start_dialog(live, dialog);
}

bool stage_dialog(InlaySurface* s, const DialogEffect& request, const char* const* filter_strs) {
    const uint32_t location_length = request.location ? static_cast<uint32_t>(std::strlen(request.location)) : 0u;
    size_t bytes = request.location ? size_t(location_length) + 1u : 0u;
    for (uint32_t i = 0u; i < request.filter_count * 2u; ++i) bytes += std::strlen(filter_strs[i]) + 1u;
    auto* effect = stage_effect<DialogEffect, apply_dialog>(s, sizeof(EtchFileDialogFilter) * request.filter_count + bytes);
    if (!effect) return false;
    *effect = request;
    auto* stored_filters = reinterpret_cast<EtchFileDialogFilter*>(effect + 1);
    effect->filters = request.filter_count ? stored_filters : nullptr;
    char* text = reinterpret_cast<char*>(stored_filters + request.filter_count);
    effect->location = copy_effect_text(text, {request.location, location_length, false}).chars;
    for (uint32_t i = 0u; i < request.filter_count; ++i) {
        const char* name = request.filters[i].name;
        const char* pattern = request.filters[i].pattern;
        stored_filters[i] = {
            copy_effect_text(text, {name, static_cast<uint32_t>(std::strlen(name)), false}).chars,
            copy_effect_text(text, {pattern, static_cast<uint32_t>(std::strlen(pattern)), false}).chars,
        };
    }
    return true;
}

JSValue start_js_file_dialog(JSContext* js, int argc, JSValueConst* argv, uint8_t kind) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    auto* stg = ext(s);
    JSValue settle[2] = {JS_UNDEFINED, JS_UNDEFINED};
    const JSValue promise = JS_NewPromiseCapability(js, settle);
    if (JS_IsException(promise)) return promise;

    auto resolve_failed = [&]() -> JSValue {
        JSValue res = JS_NewObject(js);
        JS_SetPropertyStr(js, res, "cancelled", JS_NewBool(js, true));
        JS_SetPropertyStr(js, res, "error", JS_NewBool(js, true));
        JS_SetPropertyStr(js, res, "paths", JS_NewArray(js));
        const JSValue call = JS_Call(js, settle[0], JS_UNDEFINED, 1, &res);
        JS_FreeValue(js, call);
        JS_FreeValue(js, res);
        JS_FreeValue(js, settle[0]);
        JS_FreeValue(js, settle[1]);
        return promise;
    };

    if (!s->etch) return resolve_failed();

    const char* def_loc = nullptr;
    bool allow_many = false;
    EtchFileDialogFilter filters[8] = {};
    const char* filter_strs[16] = {};
    uint32_t filter_count = 0u;
    if (argc > 0 && JS_IsObject(argv[0]) && !JS_IsNull(argv[0])) {
        const JSValue dv = JS_GetPropertyStr(js, argv[0], "defaultLocation");
        if (JS_IsString(dv)) def_loc = JS_ToCString(js, dv);
        JS_FreeValue(js, dv);
        allow_many = inlay_ui_bool_prop(s, argv[0], "multiple");
        const JSValue fv = JS_GetPropertyStr(js, argv[0], "filters");
        if (JS_IsArray(fv)) {
            const JSValue lv = JS_GetPropertyStr(js, fv, "length");
            uint32_t n = 0u;
            (void)JS_ToUint32(js, &n, lv);
            JS_FreeValue(js, lv);
            if (n > 8u) n = 8u;
            for (uint32_t i = 0u; i < n; ++i) {
                const JSValue el = JS_GetPropertyUint32(js, fv, i);
                if (JS_IsObject(el) && !JS_IsNull(el)) {
                    const JSValue nv = JS_GetPropertyStr(js, el, "name");
                    const JSValue pv = JS_GetPropertyStr(js, el, "pattern");
                    const char* ns = JS_IsString(nv) ? JS_ToCString(js, nv) : nullptr;
                    const char* ps = JS_IsString(pv) ? JS_ToCString(js, pv) : nullptr;
                    if (ns && ps) {
                        filter_strs[filter_count * 2u] = ns;
                        filter_strs[filter_count * 2u + 1u] = ps;
                        filters[filter_count++] = {ns, ps};
                    } else {
                        if (ns) JS_FreeCString(js, ns);
                        if (ps) JS_FreeCString(js, ps);
                    }
                    JS_FreeValue(js, nv);
                    JS_FreeValue(js, pv);
                }
                JS_FreeValue(js, el);
            }
        }
        JS_FreeValue(js, fv);
    }

    PendingDialogSlot* slot = nullptr;
    for (auto& dialog : stg->pending_dialogs) {
        if (!dialog.active) { slot = &dialog; break; }
    }
    uint32_t tag = 0u;
    bool started = false;
    if (slot && !JS_HasException(js)) {
        tag = ++stg->next_dialog_tag;
        if (tag == 0u) tag = ++stg->next_dialog_tag;
        const DialogEffect request{def_loc, filter_count ? filters : nullptr, filter_count,
                                   static_cast<uint32_t>(slot - stg->pending_dialogs), tag, kind, allow_many};
        started = stg->host_surface ? stage_dialog(s, request, filter_strs) : start_dialog(s, request);
    }
    if (def_loc) JS_FreeCString(js, def_loc);
    for (uint32_t i = 0u; i < filter_count * 2u; ++i) {
        if (filter_strs[i]) JS_FreeCString(js, filter_strs[i]);
    }
    if (!started) {
        if (!JS_HasException(js)) return resolve_failed();
        JS_FreeValue(js, settle[0]);
        JS_FreeValue(js, settle[1]);
        JS_FreeValue(js, promise);
        return JS_EXCEPTION;
    }
    *slot = {tag, {settle[0], settle[1]}, true, false};
    return promise;
}

JSValue js_open_file_dialog(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return start_js_file_dialog(js, argc, argv, 0u);
}
JSValue js_open_folder_dialog(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return start_js_file_dialog(js, argc, argv, 1u);
}
JSValue js_save_file_dialog(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    return start_js_file_dialog(js, argc, argv, 2u);
}

static char* b64_encode_alloc(const uint8_t* bytes, size_t len, size_t* out_len) noexcept {
    static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t enc_len = ((len + 2u) / 3u) * 4u;
    auto* out = static_cast<char*>(SDL_malloc(enc_len + 1u));
    if (!out) return nullptr;
    size_t o = 0u;
    for (size_t i = 0u; i < len; i += 3u) {
        const uint32_t v0 = bytes[i];
        const uint32_t v1 = (i + 1u < len) ? bytes[i + 1u] : 0u;
        const uint32_t v2 = (i + 2u < len) ? bytes[i + 2u] : 0u;
        const uint32_t tri = (v0 << 16) | (v1 << 8) | v2;
        out[o++] = kB64[(tri >> 18) & 0x3Fu];
        out[o++] = kB64[(tri >> 12) & 0x3Fu];
        out[o++] = (i + 1u < len) ? kB64[(tri >> 6) & 0x3Fu] : '=';
        out[o++] = (i + 2u < len) ? kB64[tri & 0x3Fu] : '=';
    }
    out[o] = '\0';
    *out_len = o;
    return out;
}

JSValue js_clipboard_read_image(JSContext* js, JSValueConst, int, JSValueConst*) {
    EtchArena arena = etch_arena_create(2u * 1024u * 1024u);
    const EtchClipboardImageData img = etch_get_clipboard_image(&arena);
    if (!img.bytes || img.size_bytes == 0u) {
        etch_arena_destroy(&arena);
        return JS_NULL;
    }
    size_t oi = 0u;
    char* b64 = b64_encode_alloc(img.bytes, img.size_bytes, &oi);
    if (!b64) {
        etch_arena_destroy(&arena);
        return JS_ThrowOutOfMemory(js);
    }
    const JSValue obj = JS_NewObject(js);
    if (!JS_IsException(obj)) {
        JS_SetPropertyStr(js, obj, "mime", JS_NewStringLen(js, img.mime_type.chars ? img.mime_type.chars : "image/png",
                                                           img.mime_type.chars ? img.mime_type.length : 9u));
        JS_SetPropertyStr(js, obj, "sizeBytes", JS_NewUint32(js, img.size_bytes));
        JS_SetPropertyStr(js, obj, "base64", JS_NewStringLen(js, b64, oi));
    }
    SDL_free(b64);
    etch_arena_destroy(&arena);
    return obj;
}

bool parse_shortcut_token(const char* str, size_t len, uint16_t* out_mods, uint32_t* out_key) noexcept {
    *out_mods = 0u;
    *out_key = 0u;
    if (!str || len == 0u) return false;
    size_t p = 0u;
    while (p < len) {
        size_t s = p;
        while (p < len && str[p] != '+') ++p;
        size_t tlen = p - s;
        if (p < len && str[p] == '+') ++p;
        while (tlen > 0u && str[s] == ' ') { ++s; --tlen; }
        while (tlen > 0u && str[s + tlen - 1u] == ' ') --tlen;
        if (tlen == 0u) continue;
        const char* tok = str + s;
        auto eq_ci = [&](const char* lit) noexcept -> bool {
            const size_t ln = std::strlen(lit);
            if (tlen != ln) return false;
            for (size_t i = 0u; i < ln; ++i) {
                char a = tok[i]; if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
                char b = lit[i]; if (b >= 'A' && b <= 'Z') b = char(b - 'A' + 'a');
                if (a != b) return false;
            }
            return true;
        };
        if (eq_ci("ctrl") || eq_ci("control")) *out_mods |= ETCH_MOD_CTRL;
        else if (eq_ci("shift")) *out_mods |= ETCH_MOD_SHIFT;
        else if (eq_ci("alt") || eq_ci("option")) *out_mods |= ETCH_MOD_ALT;
        else if (eq_ci("cmd") || eq_ci("meta") || eq_ci("super")) *out_mods |= ETCH_MOD_SUPER;
        else if (eq_ci("primary") || eq_ci("mod")) *out_mods |= ETCH_MOD_PRIMARY;
        else if (eq_ci("escape") || eq_ci("esc")) *out_key = SDLK_ESCAPE;
        else if (eq_ci("enter") || eq_ci("return")) *out_key = SDLK_RETURN;
        else if (eq_ci("tab")) *out_key = SDLK_TAB;
        else if (eq_ci("space")) *out_key = SDLK_SPACE;
        else if (eq_ci("backspace")) *out_key = SDLK_BACKSPACE;
        else if (eq_ci("delete") || eq_ci("del")) *out_key = SDLK_DELETE;
        else if (eq_ci("arrowup") || eq_ci("up")) *out_key = SDLK_UP;
        else if (eq_ci("arrowdown") || eq_ci("down")) *out_key = SDLK_DOWN;
        else if (eq_ci("arrowleft") || eq_ci("left")) *out_key = SDLK_LEFT;
        else if (eq_ci("arrowright") || eq_ci("right")) *out_key = SDLK_RIGHT;
        else if (eq_ci("home")) *out_key = SDLK_HOME;
        else if (eq_ci("end")) *out_key = SDLK_END;
        else if (eq_ci("pageup")) *out_key = SDLK_PAGEUP;
        else if (eq_ci("pagedown")) *out_key = SDLK_PAGEDOWN;
        else if (tlen == 2u && (tok[0] == 'F' || tok[0] == 'f') && tok[1] >= '1' && tok[1] <= '9') {
            *out_key = SDLK_F1 + uint32_t(tok[1] - '1');
        } else if (tlen == 3u && (tok[0] == 'F' || tok[0] == 'f') && tok[1] == '1' && tok[2] >= '0' && tok[2] <= '2') {
            *out_key = SDLK_F10 + uint32_t(tok[2] - '0');
        } else if (tlen == 1u) {
            char c = tok[0];
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
            *out_key = static_cast<uint32_t>(static_cast<uint8_t>(c));
        }
    }
    return *out_key != 0u;
}

uint32_t resolve_command_id(SurfaceStorage* stg, JSContext* js, JSValueConst val, bool record_name) noexcept {
    if (JS_IsNumber(val)) {
        uint32_t u = 0u;
        return JS_ToUint32(js, &u, val) == 0 ? u : 0u;
    }
    size_t n = 0u;
    const char* str = JS_ToCStringLen(js, &n, val);
    if (!str || n == 0u) {
        if (str) JS_FreeCString(js, str);
        return 0u;
    }
    const uint32_t h = inlay_fnv1a_32(str, n, 2166136261u);
    const uint32_t cid = h ? h : 1u;
    if (record_name && stg && n < sizeof(CommandNameEntry::name)) {
        bool found = false;
        for (uint32_t i = 0u; i < stg->command_name_count; ++i) {
            if (stg->command_names[i].id == cid) {
                std::memcpy(stg->command_names[i].name, str, n);
                stg->command_names[i].name[n] = '\0';
                found = true;
                break;
            }
        }
        if (!found && inlay_grow_pod(stg->command_names, stg->command_name_cap, stg->command_name_count + 1u,
                                    kCommandNameInitCap, kCommandNameHardCap)) {
            auto& ent = stg->command_names[stg->command_name_count++];
            ent.id = cid;
            std::memcpy(ent.name, str, n);
            ent.name[n] = '\0';
        }
    }
    JS_FreeCString(js, str);
    return cid;
}

void apply_command(InlaySurface* live, const CommandEffect& effect) {
    if (effect.remove) etch_unregister_command(live->etch, effect.desc.id);
    else etch_register_command(live->etch, &effect.desc);
}

bool stage_command(InlaySurface* s, const EtchCommandDesc& desc, bool remove) {
    auto* effect = stage_effect<CommandEffect, apply_command>(s,
        size_t(desc.name.length) + desc.title.length + desc.category.length + 3u);
    if (!effect) return false;
    auto* storage = ext(s);
    *effect = {storage->staged_commands, desc, remove};
    storage->staged_commands = effect;
    char* text = reinterpret_cast<char*>(effect + 1);
    effect->desc.name = copy_effect_text(text, desc.name);
    effect->desc.title = copy_effect_text(text, desc.title);
    effect->desc.category = copy_effect_text(text, desc.category);
    return true;
}

bool command_matches(InlaySurface* s, uint32_t id, bool require_enabled) {
    for (auto* change = ext(s)->staged_commands; change; change = change->previous) {
        if (change->desc.id == id) return !change->remove && (!require_enabled || change->desc.enabled);
    }
    if (require_enabled) return etch_is_command_enabled(s->etch, id);
    const uint32_t count = etch_command_count(s->etch);
    for (uint32_t i = 0u; i < count; ++i) {
        EtchCommandDesc desc{};
        if (etch_get_command(s->etch, i, &desc) && desc.id == id) return true;
    }
    return false;
}

JSValue js_register_command(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1 || !JS_IsObject(argv[0]) || JS_IsNull(argv[0])) {
        return JS_NewBool(js, false);
    }
    const JSValue id_v = JS_GetPropertyStr(js, argv[0], "id");
    const uint32_t cid = resolve_command_id(ext(s), js, id_v, true);
    JS_FreeValue(js, id_v);
    if (!cid) return JS_NewBool(js, false);
    EtchCommandDesc desc = etch_command_desc_default();
    desc.id = cid;
    size_t nlen = 0u, tlen = 0u, clen = 0u;
    const JSValue nv = JS_GetPropertyStr(js, argv[0], "name");
    const JSValue tv = JS_GetPropertyStr(js, argv[0], "title");
    const JSValue cv = JS_GetPropertyStr(js, argv[0], "category");
    const char* ns = JS_IsString(nv) ? JS_ToCStringLen(js, &nlen, nv) : nullptr;
    const char* ts = JS_IsString(tv) ? JS_ToCStringLen(js, &tlen, tv) : nullptr;
    const char* cs = JS_IsString(cv) ? JS_ToCStringLen(js, &clen, cv) : nullptr;
    if (ns) desc.name = {ns, static_cast<uint32_t>(nlen), false};
    if (ts) desc.title = {ts, static_cast<uint32_t>(tlen), false};
    if (cs) desc.category = {cs, static_cast<uint32_t>(clen), false};
    if (!desc.name.length && desc.title.length) desc.name = desc.title;
    bool en = true;
    if (inlay_ui_opt_bool_prop(s, argv[0], "enabled", &en)) desc.enabled = en;
    desc.allow_when_typing = inlay_ui_bool_prop(s, argv[0], "allowWhenTyping");
    const JSValue scv = JS_GetPropertyStr(js, argv[0], "scope");
    if (!JS_IsUndefined(scv) && !JS_IsNull(scv)) desc.scope_id = resolve_command_id(nullptr, js, scv, false);
    JS_FreeValue(js, scv);
    peek_str_prop(s, argv[0], "shortcut", [&](const char* str, size_t len) noexcept {
        return parse_shortcut_token(str, len, &desc.shortcut_mods, &desc.shortcut_keycode);
    });
    peek_str_prop(s, argv[0], "chord", [&](const char* str, size_t len) noexcept {
        return parse_shortcut_token(str, len, &desc.chord_mods, &desc.chord_keycode);
    });
    const bool ok = !JS_HasException(js) && (ext(s)->host_surface
        ? stage_command(s, desc, false) : etch_register_command(s->etch, &desc));
    if (ns) JS_FreeCString(js, ns);
    if (ts) JS_FreeCString(js, ts);
    if (cs) JS_FreeCString(js, cs);
    JS_FreeValue(js, nv);
    JS_FreeValue(js, tv);
    JS_FreeValue(js, cv);
    return JS_HasException(js) ? JS_EXCEPTION : JS_NewBool(js, ok);
}

JSValue js_unregister_command(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewBool(js, false);
    const uint32_t cid = resolve_command_id(nullptr, js, argv[0], false);
    if (!cid) return JS_NewBool(js, false);
    if (!ext(s)->host_surface) return JS_NewBool(js, etch_unregister_command(s->etch, cid));
    if (!command_matches(s, cid, false)) return JS_NewBool(js, false);
    auto desc = etch_command_desc_default();
    desc.id = cid;
    return stage_command(s, desc, true) ? JS_NewBool(js, true) : JS_EXCEPTION;
}

bool dispatch_command(InlaySurface* s, uint32_t cid) {
    if (!etch_dispatch_command(s->etch, cid)) return false;
    auto* storage = ext(s);
    if (storage->pending_cmd_count < 8u) storage->pending_cmds[storage->pending_cmd_count++] = cid;
    etch_request_redraw(s->etch);
    return true;
}

void apply_dispatch(InlaySurface* live, const uint32_t& id) {
    dispatch_command(live, id);
}

JSValue js_dispatch_command(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewBool(js, false);
    const uint32_t cid = resolve_command_id(nullptr, js, argv[0], false);
    if (!cid) return JS_NewBool(js, false);
    if (!ext(s)->host_surface) return JS_NewBool(js, dispatch_command(s, cid));
    if (!command_matches(s, cid, true)) return JS_NewBool(js, false);
    auto* effect = stage_effect<uint32_t, apply_dispatch>(s);
    if (!effect) return JS_EXCEPTION;
    *effect = cid;
    return JS_NewBool(js, true);
}

void apply_command_scope(InlaySurface* s, const uint32_t& id) {
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    if (id) etch_push_command_scope(id);
    else etch_pop_command_scope();
    etch_set_current_context(prev);
}

JSValue change_command_scope(InlaySurface* s, uint32_t id) {
    if (ext(s)->host_surface) {
        auto* effect = stage_effect<uint32_t, apply_command_scope>(s);
        if (!effect) return JS_EXCEPTION;
        *effect = id;
    } else {
        apply_command_scope(s, id);
    }
    return JS_UNDEFINED;
}

JSValue js_push_command_scope(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_UNDEFINED;
    const uint32_t sid = resolve_command_id(nullptr, js, argv[0], false);
    return sid ? change_command_scope(s, sid) : JS_UNDEFINED;
}

JSValue js_pop_command_scope(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch) return JS_UNDEFINED;
    return change_command_scope(s, 0u);
}

JSValue js_save_dock_layout(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 1) return JS_NewString(js, "");
    const uint32_t eid = resolve_js_element_id(s, js, argv[0]);
    if (!eid) return JS_NewString(js, "");
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    char stack_buf[8192];
    const uint32_t need = etch_dock_save_layout_json(eid, stack_buf, sizeof(stack_buf));
    JSValue ret = JS_UNDEFINED;
    if (need < sizeof(stack_buf)) {
        ret = JS_NewStringLen(js, stack_buf, need);
    } else {
        auto* heap = static_cast<char*>(SDL_malloc(size_t(need) + 1u));
        if (heap) {
            etch_dock_save_layout_json(eid, heap, need + 1u);
            ret = JS_NewStringLen(js, heap, need);
            SDL_free(heap);
        } else {
            ret = JS_ThrowOutOfMemory(js);
        }
    }
    etch_set_current_context(prev);
    return ret;
}

JSValue js_load_dock_layout(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 2) return JS_NewBool(js, false);
    const uint32_t eid = resolve_js_element_id(s, js, argv[0]);
    size_t len = 0u;
    const char* json = JS_ToCStringLen(js, &len, argv[1]);
    if (!eid || !json) {
        if (json) JS_FreeCString(js, json);
        return JS_NewBool(js, false);
    }
    if (ext(s)->host_surface) {
        JS_FreeCString(js, json);
        return unavailable_during_load(js, "loadDockLayout");
    }
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    const bool ok = etch_dock_load_layout_json(eid, {json, static_cast<uint32_t>(len), false});
    etch_set_current_context(prev);
    JS_FreeCString(js, json);
    if (ok) etch_request_redraw(s->etch);
    return JS_NewBool(js, ok);
}

JSValue js_detach_dock_pane(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || !s->etch || argc < 2) return JS_NewBool(js, false);
    const uint32_t dock_id = resolve_js_element_id(s, js, argv[0]);
    uint32_t pane_id = 0u;
    if (JS_IsNumber(argv[1])) {
        (void)JS_ToUint32(js, &pane_id, argv[1]);
    } else if (JS_IsString(argv[1])) {
        size_t n = 0u;
        const char* ps = JS_ToCStringLen(js, &n, argv[1]);
        if (ps && n > 0u) {
            const uint32_t h = inlay_fnv1a_32(ps, n, 2166136261u);
            pane_id = h ? h : 1u;
        }
        if (ps) JS_FreeCString(js, ps);
    }
    if (!dock_id || !pane_id) return JS_NewBool(js, false);
    if (ext(s)->host_surface) return unavailable_during_load(js, "detachDockPane");
    EtchContext* prev = etch_current_context();
    etch_set_current_context(s->etch);
    const bool ok = etch_dock_detach_pane(dock_id, pane_id);
    etch_set_current_context(prev);
    if (ok) etch_request_redraw(s->etch);
    return JS_NewBool(js, ok);
}

JSValue js_encode_terminal_key(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewString(js, "");
    uint32_t keycode = 0u, mods = 0u;
    if (JS_ToUint32(js, &keycode, argv[0]) < 0) return JS_EXCEPTION;
    if (argc > 1 && JS_ToUint32(js, &mods, argv[1]) < 0) return JS_EXCEPTION;
    const bool app_cursor = argc > 2 && JS_ToBool(js, argv[2]) > 0;
    char buf[32] = {};
    const uint32_t len = etch_terminal_encode_key(keycode, static_cast<uint16_t>(mods), app_cursor, buf, sizeof(buf));
    return JS_NewStringLen(js, buf, len < sizeof(buf) ? len : (sizeof(buf) - 1u));
}

JSValue js_encode_terminal_mouse_sgr(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 6) return JS_NewString(js, "");
    uint32_t btn = 0u, mods = 0u;
    int32_t col = 0, row = 0;
    if (JS_ToUint32(js, &btn, argv[0]) < 0 || JS_ToInt32(js, &col, argv[1]) < 0 ||
        JS_ToInt32(js, &row, argv[2]) < 0 || JS_ToUint32(js, &mods, argv[3]) < 0) {
        return JS_EXCEPTION;
    }
    const bool pressed = JS_ToBool(js, argv[4]) > 0;
    const bool motion = JS_ToBool(js, argv[5]) > 0;
    char buf[48] = {};
    const uint32_t len = etch_terminal_encode_mouse_sgr(static_cast<uint8_t>(btn), col, row,
                                                        static_cast<uint16_t>(mods), pressed, motion,
                                                        buf, sizeof(buf));
    return JS_NewStringLen(js, buf, len < sizeof(buf) ? len : (sizeof(buf) - 1u));
}

JSValue js_fuzzy_match(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 2) return JS_ThrowTypeError(js, "fuzzyMatch(pattern, candidate) requires 2 arguments");
    size_t plen = 0u, clen = 0u;
    const char* pat = JS_ToCStringLen(js, &plen, argv[0]);
    const char* cand = JS_ToCStringLen(js, &clen, argv[1]);
    if (!pat || !cand) {
        if (pat) JS_FreeCString(js, pat);
        if (cand) JS_FreeCString(js, cand);
        return JS_EXCEPTION;
    }
    uint32_t pos[64] = {};
    const EtchFuzzyMatchResult r = etch_fuzzy_match(
        {pat, static_cast<uint32_t>(plen), false},
        {cand, static_cast<uint32_t>(clen), false},
        pos, 64u);
    JS_FreeCString(js, pat);
    JS_FreeCString(js, cand);
    const JSValue obj = JS_NewObject(js);
    if (JS_IsException(obj)) return obj;
    JS_SetPropertyStr(js, obj, "matched", JS_NewBool(js, r.matched));
    JS_SetPropertyStr(js, obj, "score", JS_NewInt32(js, r.score));
    const JSValue arr = JS_NewArray(js);
    const uint32_t n = r.match_count > 64u ? 64u : r.match_count;
    for (uint32_t i = 0u; i < n; ++i) {
        JS_SetPropertyUint32(js, arr, i, JS_NewUint32(js, pos[i]));
    }
    JS_SetPropertyStr(js, obj, "positions", arr);
    return obj;
}

JSValue js_clipboard_write(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_NewBool(js, false);
    const char* txt = JS_ToCString(js, argv[0]);
    if (!txt) return JS_EXCEPTION;
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (ext(s)->host_surface) {
        JS_FreeCString(js, txt);
        return unavailable_during_load(js, "clipboardWrite");
    }
    const bool ok = etch_set_clipboard_text(txt);
    JS_FreeCString(js, txt);
    return JS_NewBool(js, ok);
}

JSValue js_clipboard_read(JSContext* js, JSValueConst, int, JSValueConst*) {
    char scratch[16384];
    EtchArena arena = etch_arena_from_buffer(scratch, sizeof(scratch));
    const EtchStr s = etch_get_clipboard_text(&arena);
    return JS_NewStringLen(js, s.chars ? s.chars : "", s.length);
}

JSValue js_push_focus_restore(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (s && ext(s)->host_surface) return unavailable_during_load(js, "pushFocusRestorePoint");
    return JS_NewBool(js, s && s->etch ? etch_push_focus_restore_point(s->etch) : false);
}

JSValue js_pop_focus_restore(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (s && ext(s)->host_surface) return unavailable_during_load(js, "popFocusRestorePoint");
    return JS_NewUint32(js, s && s->etch ? etch_pop_focus_restore_point(s->etch) : 0u);
}

void apply_zoom(InlaySurface* live, const float& zoom) {
    etch_set_ui_zoom(live->etch, zoom);
}

float ui_zoom(InlaySurface* s) {
    if (!s || !s->etch) return 1.0f;
    const auto* storage = ext(s);
    return storage->has_staged_zoom ? storage->staged_zoom : etch_ui_zoom(s->etch);
}

JSValue js_set_ui_zoom(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    double z = 1.0;
    if (argc < 1 || JS_ToFloat64(js, &z, argv[0]) < 0 || !std::isfinite(z)) {
        return JS_ThrowTypeError(js, "setUiZoom expects a finite number");
    }
    const float zoom = static_cast<float>(z);
    if (s && s->etch && std::isfinite(zoom)) {
        auto* storage = ext(s);
        if (storage->host_surface) {
            const float next = zoom < 0.5f ? 0.5f : zoom > 3.0f ? 3.0f : zoom;
            if (std::fabs(ui_zoom(s) - next) > 1e-4f) {
                auto* effect = stage_effect<float, apply_zoom>(s);
                if (!effect) return JS_EXCEPTION;
                *effect = next;
                storage->staged_zoom = next;
                storage->has_staged_zoom = true;
            }
        } else {
            apply_zoom(s, zoom);
        }
    }
    return JS_NewFloat64(js, ui_zoom(s));
}

JSValue js_get_ui_zoom(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    return JS_NewFloat64(js, ui_zoom(s));
}



// ============================================================================
// Built-In Standard Web/JS Globals (performance, crypto, Base64, localStorage)
// ============================================================================

static JSValue js_perf_now(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    return JS_NewFloat64(js, s ? inlay_ui_now_ms(s) : 0.0);
}

static bool inlay_os_random_bytes(uint8_t* out, size_t len) noexcept {
    if (len == 0u) return true;
    if (!out) return false;
#if defined(_WIN32)
    size_t off = 0u;
    while (off < len) {
        const size_t rem = len - off;
        const ULONG chunk = rem > 65536u ? 65536u : static_cast<ULONG>(rem);
        if (BCryptGenRandom(nullptr, out + off, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
            return false;
        }
        off += chunk;
    }
    return true;
#elif defined(__APPLE__)
    arc4random_buf(out, len);
    return true;
#else
    size_t off = 0u;
#  if !defined(__ANDROID__) || (defined(__ANDROID_API__) && __ANDROID_API__ >= 28)
    while (off < len) {
        const ssize_t r = getrandom(out + off, len - off, 0u);
        if (r > 0) {
            off += static_cast<size_t>(r);
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    if (off == len) return true;
#  endif
    const int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return false;
    while (off < len) {
        const ssize_t r = read(fd, out + off, len - off);
        if (r > 0) {
            off += static_cast<size_t>(r);
        } else if (r < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(fd);
    return off == len;
#endif
}

static JSValue js_crypto_random_uuid(JSContext* js, JSValueConst, int, JSValueConst*) {
    uint8_t b[16] = {};
    if (!inlay_os_random_bytes(b, sizeof(b))) {
        return JS_ThrowInternalError(js, "OS CSPRNG unavailable");
    }
    b[6] = static_cast<uint8_t>((b[6] & 0x0Fu) | 0x40u); // UUID v4
    b[8] = static_cast<uint8_t>((b[8] & 0x3Fu) | 0x80u); // RFC 4122 variant
    char out[40];
    std::snprintf(out, sizeof(out),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
        b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return JS_NewStringLen(js, out, 36u);
}

static JSValue js_crypto_get_random_values(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(js, "crypto.getRandomValues requires a TypedArray argument");
    const int t = JS_GetTypedArrayType(argv[0]);
    if (t < JS_TYPED_ARRAY_UINT8C || t > JS_TYPED_ARRAY_BIG_UINT64) {
        return JS_ThrowTypeError(js, "crypto.getRandomValues requires an integer TypedArray");
    }
    size_t byte_offset = 0u, byte_len = 0u, bpe = 0u;
    const JSValue ab = JS_GetTypedArrayBuffer(js, argv[0], &byte_offset, &byte_len, &bpe);
    if (JS_IsException(ab)) return ab;
    if (byte_len > 65536u) {
        JS_FreeValue(js, ab);
        return JS_ThrowRangeError(js, "crypto.getRandomValues quota exceeded (max 65536 bytes)");
    }
    size_t ab_size = 0u;
    uint8_t* ptr = JS_GetArrayBuffer(js, &ab_size, ab);
    if (!ptr || byte_offset > ab_size || byte_len > ab_size - byte_offset) {
        JS_FreeValue(js, ab);
        return JS_ThrowTypeError(js, "crypto.getRandomValues buffer is detached or invalid");
    }
    if (byte_len > 0u && !inlay_os_random_bytes(ptr + byte_offset, byte_len)) {
        JS_FreeValue(js, ab);
        return JS_ThrowInternalError(js, "OS CSPRNG unavailable");
    }
    JS_FreeValue(js, ab);
    return JS_DupValue(js, argv[0]);
}

static JSValue js_btoa(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(js, "btoa requires 1 argument");
    size_t len = 0u;
    const char* raw = JS_ToCStringLen(js, &len, argv[0]);
    if (!raw) return JS_EXCEPTION;
    if (len > 1024u * 1024u) {
        JS_FreeCString(js, raw);
        return JS_ThrowRangeError(js, "btoa input too large");
    }
    // Decode UTF-8 input to Latin-1 code points (Web API btoa contract).
    uint8_t* bytes = static_cast<uint8_t*>(SDL_malloc(len ? len : 1u));
    if (!bytes) { JS_FreeCString(js, raw); return JS_ThrowOutOfMemory(js); }
    size_t blen = 0u;
    for (size_t i = 0u; i < len; ) {
        const uint8_t c0 = static_cast<uint8_t>(raw[i]);
        if (c0 < 0x80u) {
            bytes[blen++] = c0;
            ++i;
        } else if ((c0 & 0xE0u) == 0xC0u && i + 1u < len) {
            const uint32_t cp = ((uint32_t(c0 & 0x1Fu) << 6) | uint32_t(static_cast<uint8_t>(raw[i + 1u]) & 0x3Fu));
            if (cp > 0xFFu) {
                SDL_free(bytes); JS_FreeCString(js, raw);
                return JS_ThrowRangeError(js, "btoa: string contains character outside Latin-1 range");
            }
            bytes[blen++] = static_cast<uint8_t>(cp);
            i += 2u;
        } else {
            SDL_free(bytes); JS_FreeCString(js, raw);
            return JS_ThrowRangeError(js, "btoa: string contains character outside Latin-1 range");
        }
    }
    JS_FreeCString(js, raw);
    size_t o = 0u;
    char* out = b64_encode_alloc(bytes, blen, &o);
    SDL_free(bytes);
    if (!out) return JS_ThrowOutOfMemory(js);
    const JSValue res = JS_NewStringLen(js, out, o);
    SDL_free(out);
    return res;
}

static int b64_dec_val(uint8_t c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static JSValue js_atob(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    if (argc < 1) return JS_ThrowTypeError(js, "atob requires 1 argument");
    size_t len = 0u;
    const char* raw = JS_ToCStringLen(js, &len, argv[0]);
    if (!raw) return JS_EXCEPTION;
    if (len > 2u * 1024u * 1024u) {
        JS_FreeCString(js, raw);
        return JS_ThrowRangeError(js, "atob input too large");
    }
    // Strip ASCII whitespace per WHATWG atob spec.
    uint8_t* clean = static_cast<uint8_t*>(SDL_malloc(len ? len : 1u));
    if (!clean) { JS_FreeCString(js, raw); return JS_ThrowOutOfMemory(js); }
    size_t clen = 0u;
    for (size_t i = 0u; i < len; ++i) {
        const uint8_t ch = static_cast<uint8_t>(raw[i]);
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f') continue;
        clean[clen++] = ch;
    }
    JS_FreeCString(js, raw);
    if (clen % 4u == 1u) {
        SDL_free(clean);
        return JS_ThrowRangeError(js, "atob: invalid base64 length");
    }
    // Encode decoded Latin-1 bytes as UTF-8 (max 2 bytes per byte).
    const size_t max_bytes = (clen * 3u) / 4u + 4u;
    char* utf8 = static_cast<char*>(SDL_malloc(max_bytes * 2u + 1u));
    if (!utf8) { SDL_free(clean); return JS_ThrowOutOfMemory(js); }
    size_t uo = 0u;
    auto push_latin1 = [&](uint8_t b) noexcept {
        if (b < 0x80u) {
            utf8[uo++] = static_cast<char>(b);
        } else {
            utf8[uo++] = static_cast<char>(0xC0u | (b >> 6));
            utf8[uo++] = static_cast<char>(0x80u | (b & 0x3Fu));
        }
    };
    bool ok = true;
    for (size_t i = 0u; i < clen && ok; i += 4u) {
        const size_t rem = clen - i;
        const int v0 = b64_dec_val(clean[i]);
        const int v1 = (rem > 1u) ? b64_dec_val(clean[i + 1u]) : -1;
        const bool p2 = (rem <= 2u) || clean[i + 2u] == '=';
        const bool p3 = (rem <= 3u) || clean[i + 3u] == '=';
        const int v2 = p2 ? 0 : b64_dec_val(clean[i + 2u]);
        const int v3 = p3 ? 0 : b64_dec_val(clean[i + 3u]);
        if (v0 < 0 || v1 < 0 || (!p2 && v2 < 0) || (!p3 && v3 < 0) || (p2 && !p3)) {
            ok = false;
            break;
        }
        const uint32_t tri = (uint32_t(v0) << 18) | (uint32_t(v1) << 12) | (uint32_t(v2) << 6) | uint32_t(v3);
        push_latin1(static_cast<uint8_t>((tri >> 16) & 0xFFu));
        if (!p2) push_latin1(static_cast<uint8_t>((tri >> 8) & 0xFFu));
        if (!p3) push_latin1(static_cast<uint8_t>(tri & 0xFFu));
    }
    SDL_free(clean);
    if (!ok) {
        SDL_free(utf8);
        return JS_ThrowRangeError(js, "atob: invalid base64 character");
    }
    utf8[uo] = '\0';
    const JSValue res = JS_NewStringLen(js, utf8, uo);
    SDL_free(utf8);
    return res;
}

static SurfaceStorage* ls_owner(SurfaceStorage* storage) noexcept {
    return storage->host_surface ? ext(storage->host_surface) : storage;
}

static void ls_clear_mirror(SurfaceStorage* storage) {
    for (uint32_t i = 0u; i < storage->ls_count; ++i) {
        SDL_free(storage->ls_entries[i].key);
        SDL_free(storage->ls_entries[i].value);
    }
    storage->ls_count = 0u;
}

static bool ls_prepare_mirror(JSContext* js, SurfaceStorage* stage, const SurfaceStorage* owner) {
    if (stage == owner || stage->ls_entries) return true;
    const uint32_t needed = owner->ls_count ? owner->ls_count : 1u;
    if (inlay_grow_pod(stage->ls_entries, stage->ls_cap, needed, kLocalStorageInitCap, kLocalStorageHardCap)) {
        for (; stage->ls_count < owner->ls_count; ++stage->ls_count) {
            const auto& original = owner->ls_entries[stage->ls_count];
            char* key = SDL_strdup(original.key);
            char* value = SDL_strdup(original.value);
            if (key && value) {
                stage->ls_entries[stage->ls_count] = {key, value};
            } else {
                SDL_free(key);
                SDL_free(value);
                break;
            }
        }
        if (stage->ls_count == owner->ls_count) return true;
        ls_clear_mirror(stage);
        SDL_free(stage->ls_entries);
        stage->ls_entries = nullptr;
        stage->ls_cap = 0u;
    }
    JS_ThrowOutOfMemory(js);
    return false;
}

static bool ls_apply_host(SurfaceStorage* owner, EtchStr key, EtchStr value) {
    if (value.chars) {
        return !owner->storage_set_fn || owner->storage_set_fn(key, value, owner->storage_user);
    }
    return !owner->storage_remove_fn || owner->storage_remove_fn(key, owner->storage_user);
}

static void apply_storage_mutation(InlaySurface* live, const LocalStorageMutation& mutation) {
    (void)ls_apply_host(ext(live), mutation.key, mutation.value);
}

static bool ls_mutate(JSContext* js, SurfaceStorage* stage, SurfaceStorage* owner, EtchStr key, EtchStr value) {
    if (stage == owner) {
        if (!ls_apply_host(owner, key, value)) {
            JS_ThrowPlainError(js, "localStorage persistence failed");
            return false;
        }
        return true;
    }
    if (!owner->storage_set_fn && !owner->storage_remove_fn) return true;
    const size_t key_bytes = size_t(key.length) + 1u;
    const size_t value_bytes = value.chars ? size_t(value.length) + 1u : 0u;
    auto* surface = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    auto* mutation = stage_effect<LocalStorageMutation, apply_storage_mutation>(surface, key_bytes + value_bytes);
    if (!mutation) return false;
    auto* bytes = reinterpret_cast<char*>(mutation + 1);
    *mutation = {
        stage->ls_mutations,
        copy_effect_text(bytes, key),
        copy_effect_text(bytes, value),
    };
    stage->ls_mutations = mutation;
    return true;
}

static void discard_effects(JSContext* js, SurfaceStorage* stage, HostEffect* keep) {
    while (stage->host_effects != keep) {
        auto* effect = stage->host_effects;
        stage->host_effects = effect->previous;
        js_free(js, effect);
    }
}

static JSValue js_ls_get_item(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* stage = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    if (argc < 1) return JS_NULL;
    auto* owner = ls_owner(stage);
    size_t klen = 0u;
    const char* key = JS_ToCStringLen(js, &klen, argv[0]);
    if (!key) return JS_EXCEPTION;
    if (owner->storage_get_fn) {
        for (auto* mutation = stage->ls_mutations; mutation; mutation = mutation->previous) {
            const bool writes_host = mutation->value.chars ? owner->storage_set_fn != nullptr : owner->storage_remove_fn != nullptr;
            if (writes_host && mutation->key.length == klen && std::memcmp(mutation->key.chars, key, klen) == 0) {
                JS_FreeCString(js, key);
                const EtchStr value = mutation->value;
                return value.chars ? JS_NewStringLen(js, value.chars, value.length) : JS_NULL;
            }
        }
        const uint32_t buf_cap = kLocalStorageMaxValueBytes + 1u;
        char* buf = static_cast<char*>(SDL_malloc(buf_cap));
        if (!buf) { JS_FreeCString(js, key); return JS_ThrowOutOfMemory(js); }
        uint32_t out_len = 0u;
        const bool found = owner->storage_get_fn({key, static_cast<uint32_t>(klen), false},
                                                 buf, buf_cap, &out_len, owner->storage_user);
        JS_FreeCString(js, key);
        if (!found) { SDL_free(buf); return JS_NULL; }
        const uint32_t n = out_len <= kLocalStorageMaxValueBytes ? out_len : kLocalStorageMaxValueBytes;
        const JSValue res = JS_NewStringLen(js, buf, n);
        SDL_free(buf);
        return res;
    }
    const auto* mirror = stage->ls_entries ? stage : owner;
    for (uint32_t i = 0u; i < mirror->ls_count; ++i) {
        if (std::strcmp(mirror->ls_entries[i].key, key) == 0) {
            JS_FreeCString(js, key);
            return JS_NewString(js, mirror->ls_entries[i].value);
        }
    }
    JS_FreeCString(js, key);
    return JS_NULL;
}

static JSValue js_ls_set_item(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* stg = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    if (argc < 2) return JS_UNDEFINED;
    size_t klen = 0u, vlen = 0u;
    const char* key = JS_ToCStringLen(js, &klen, argv[0]);
    if (!key) return JS_EXCEPTION;
    const char* val = JS_ToCStringLen(js, &vlen, argv[1]);
    if (!val) { JS_FreeCString(js, key); return JS_EXCEPTION; }
    if (klen > kLocalStorageMaxKeyBytes || vlen > kLocalStorageMaxValueBytes ||
        (klen > 0u && std::memchr(key, '\0', klen) != nullptr) ||
        (vlen > 0u && std::memchr(val, '\0', vlen) != nullptr)) {
        JS_FreeCString(js, key);
        JS_FreeCString(js, val);
        return JS_ThrowRangeError(js, "localStorage entry exceeds limit or contains NUL");
    }
    auto* owner = ls_owner(stg);
    if (!ls_prepare_mirror(js, stg, owner)) {
        JS_FreeCString(js, key);
        JS_FreeCString(js, val);
        return JS_EXCEPTION;
    }
    uint32_t existing_idx = UINT32_MAX;
    for (uint32_t i = 0u; i < stg->ls_count; ++i) {
        if (stg->ls_entries[i].key && std::strcmp(stg->ls_entries[i].key, key) == 0) {
            existing_idx = i;
            break;
        }
    }
    if (existing_idx == UINT32_MAX && stg->ls_count >= kLocalStorageHardCap) {
        JS_FreeCString(js, key);
        JS_FreeCString(js, val);
        return JS_ThrowRangeError(js, "localStorage quota exceeded");
    }
    // Pre-allocate local mirror memory BEFORE mutating host hooks so OOM never splits host vs mirror state.
    char* nk = (existing_idx == UINT32_MAX) ? SDL_strdup(key) : nullptr;
    char* nv = SDL_strdup(val);
    const bool cap_ok = (existing_idx != UINT32_MAX) ||
        inlay_grow_pod(stg->ls_entries, stg->ls_cap, stg->ls_count + 1u, kLocalStorageInitCap, kLocalStorageHardCap);
    if (!nv || (existing_idx == UINT32_MAX && !nk) || !cap_ok) {
        SDL_free(nk);
        SDL_free(nv);
        JS_FreeCString(js, key);
        JS_FreeCString(js, val);
        return JS_ThrowOutOfMemory(js);
    }
    if (!ls_mutate(js, stg, owner, {key, uint32_t(klen), false}, {val, uint32_t(vlen), false})) {
        SDL_free(nk);
        SDL_free(nv);
        JS_FreeCString(js, key);
        JS_FreeCString(js, val);
        return JS_EXCEPTION;
    }
    // Commit local mirror entry (allocations already succeeded above).
    if (existing_idx != UINT32_MAX) {
        SDL_free(stg->ls_entries[existing_idx].value);
        stg->ls_entries[existing_idx].value = nv;
    } else {
        stg->ls_entries[stg->ls_count++] = {nk, nv};
    }
    JS_FreeCString(js, key);
    JS_FreeCString(js, val);
    return JS_UNDEFINED;
}

static JSValue js_ls_remove_item(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* stg = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    if (argc < 1) return JS_UNDEFINED;
    size_t klen = 0u;
    const char* key = JS_ToCStringLen(js, &klen, argv[0]);
    if (!key) return JS_EXCEPTION;
    auto* owner = ls_owner(stg);
    if (!ls_prepare_mirror(js, stg, owner) || !ls_mutate(js, stg, owner, {key, uint32_t(klen), false}, {})) {
        JS_FreeCString(js, key);
        return JS_EXCEPTION;
    }
    for (uint32_t i = 0u; i < stg->ls_count; ++i) {
        if (stg->ls_entries[i].key && std::strcmp(stg->ls_entries[i].key, key) == 0) {
            SDL_free(stg->ls_entries[i].key);
            SDL_free(stg->ls_entries[i].value);
            stg->ls_entries[i] = stg->ls_entries[--stg->ls_count];
            break;
        }
    }
    JS_FreeCString(js, key);
    return JS_UNDEFINED;
}

static JSValue js_ls_clear(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* stg = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    auto* owner = ls_owner(stg);
    if (!ls_prepare_mirror(js, stg, owner)) return JS_EXCEPTION;
    auto* keep = stg->ls_mutations;
    auto* effects = stg->host_effects;
    for (uint32_t i = 0u; i < stg->ls_count; ++i) {
        const char* key = stg->ls_entries[i].key;
        if (!ls_mutate(js, stg, owner, {key, uint32_t(std::strlen(key)), false}, {})) {
            if (stg != owner) {
                discard_effects(js, stg, effects);
                stg->ls_mutations = keep;
            } else if (i > 0u) {
                for (uint32_t j = 0u; j < i; ++j) {
                    SDL_free(stg->ls_entries[j].key);
                    SDL_free(stg->ls_entries[j].value);
                }
                const uint32_t rem = stg->ls_count - i;
                std::memmove(stg->ls_entries, stg->ls_entries + i, rem * sizeof(*stg->ls_entries));
                stg->ls_count = rem;
            }
            return JS_EXCEPTION;
        }
    }
    ls_clear_mirror(stg);
    return JS_UNDEFINED;
}

static JSValue js_ls_key(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* stage = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    if (argc < 1) return JS_NULL;
    uint32_t idx = 0u;
    if (JS_ToUint32(js, &idx, argv[0]) != 0) return JS_EXCEPTION;
    const auto* mirror = stage->ls_entries ? stage : ls_owner(stage);
    return idx < mirror->ls_count ? JS_NewString(js, mirror->ls_entries[idx].key) : JS_NULL;
}

static JSValue js_ls_length(JSContext* js, JSValueConst, int, JSValueConst*) {
    auto* stage = ext(static_cast<InlaySurface*>(JS_GetContextOpaque(js)));
    const auto* mirror = stage->ls_entries ? stage : ls_owner(stage);
    return JS_NewUint32(js, mirror->ls_count);
}



static void ls_sync_from_host(SurfaceStorage* owner) noexcept {
    if (!owner || !owner->storage_keys_fn) return;
    ls_clear_mirror(owner);
    const uint32_t total = owner->storage_keys_fn(nullptr, 0u, owner->storage_user);
    if (total == 0u) return;
    const uint32_t take = total > kLocalStorageHardCap ? kLocalStorageHardCap : total;
    auto* keys = static_cast<EtchStr*>(SDL_malloc(size_t(take) * sizeof(EtchStr)));
    if (!keys) return;
    const uint32_t got = owner->storage_keys_fn(keys, take, owner->storage_user);
    const uint32_t n = got < take ? got : take;
    const uint32_t vbuf_cap = kLocalStorageMaxValueBytes + 1u;
    char* vbuf = owner->storage_get_fn ? static_cast<char*>(SDL_malloc(vbuf_cap)) : nullptr;
    if (n > 0u && inlay_grow_pod(owner->ls_entries, owner->ls_cap, n, kLocalStorageInitCap, kLocalStorageHardCap)) {
        for (uint32_t i = 0u; i < n; ++i) {
            const EtchStr k = keys[i];
            if (!k.chars || k.length == 0u || k.length > kLocalStorageMaxKeyBytes) continue;
            auto* nk = static_cast<char*>(SDL_malloc(size_t(k.length) + 1u));
            if (!nk) break;
            std::memcpy(nk, k.chars, k.length);
            nk[k.length] = '\0';
            char* nv = nullptr;
            if (owner->storage_get_fn && vbuf) {
                uint32_t vlen = 0u;
                if (owner->storage_get_fn(k, vbuf, vbuf_cap, &vlen, owner->storage_user)) {
                    const uint32_t cv = vlen <= kLocalStorageMaxValueBytes ? vlen : kLocalStorageMaxValueBytes;
                    nv = static_cast<char*>(SDL_malloc(size_t(cv) + 1u));
                    if (nv) {
                        if (cv > 0u) std::memcpy(nv, vbuf, cv);
                        nv[cv] = '\0';
                    }
                }
            }
            if (!nv) nv = SDL_strdup("");
            if (!nv) { SDL_free(nk); break; }
            owner->ls_entries[owner->ls_count++] = {nk, nv};
        }
    }
    SDL_free(vbuf);
    SDL_free(keys);
}

} // namespace

void inlay_ui_emit_runtime_console_error(InlaySurface* s, const char* msg) noexcept {
    if (!s || !msg || !msg[0]) return;
    apply_console(s, {INLAY_CONSOLE_ERROR, {msg, static_cast<uint32_t>(std::strlen(msg)), true}});
}

void inlay_ui_commit_storage_stage(InlaySurface* live, InlaySurface* stage) {
    auto* owner = ext(live);
    auto* candidate = ext(stage);
    if (!candidate->ls_entries) return;
    ls_clear_mirror(owner);
    SDL_free(owner->ls_entries);
    owner->ls_entries = candidate->ls_entries;
    owner->ls_count = candidate->ls_count;
    owner->ls_cap = candidate->ls_cap;
    candidate->ls_entries = nullptr;
    candidate->ls_count = 0u;
}

void inlay_ui_discard_storage_stage(InlaySurface* stage) {
    auto* candidate = ext(stage);
    ls_clear_mirror(candidate);
    SDL_free(candidate->ls_entries);
}

void inlay_ui_commit_host_effects(InlaySurface* live, InlaySurface* stage) {
    auto* candidate = ext(stage);
    HostEffect* first = nullptr;
    while (candidate->host_effects) {
        auto* effect = candidate->host_effects;
        candidate->host_effects = effect->previous;
        effect->previous = first;
        first = effect;
    }
    live->running = true;
    while (first) {
        auto* effect = first;
        first = effect->previous;
        effect->apply(live, effect);
        js_free(live->js, effect);
    }
    live->running = false;
}

void inlay_ui_discard_host_effects(InlaySurface* stage) {
    discard_effects(stage->js, ext(stage), nullptr);
}

bool inlay_ui_check_action_authorized(InlaySurface* s, EtchStr name, EtchStr payload) {
    return check_action_authorized_impl(s, name, payload);
}

enum MobileHelper {
    MobileHaptic, MobileSafeArea, MobileKeyboardInset, MobilePlatform, MobileDensity, MobileBackHandler
};

static JSValue js_mobile_helper(JSContext* js, JSValueConst, int argc, JSValueConst* argv, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (magic == MobilePlatform) return JS_NewBool(js, etch_is_mobile_platform());
    if (magic == MobileDensity) return JS_NewBool(js, etch_is_touch_density(s->etch));
    if (magic == MobileHaptic) {
        EtchHapticStyle style = ETCH_HAPTIC_LIGHT;
        if (argc && !JS_IsUndefined(argv[0])) {
            if (!JS_IsString(argv[0])) return JS_ThrowTypeError(js, "Expected a haptic style");
            size_t len = 0u;
            const char* name = JS_ToCStringLen(js, &len, argv[0]);
            if (!name) return JS_EXCEPTION;
            constexpr const char* names[] = {"light", "medium", "heavy", "selection", "success", "warning", "error"};
            size_t i = 0u;
            while (i < SDL_arraysize(names) && !inlay_ui_str_eq(name, len, names[i])) ++i;
            JS_FreeCString(js, name);
            if (i == SDL_arraysize(names)) return JS_ThrowRangeError(js, "Unknown haptic style");
            style = static_cast<EtchHapticStyle>(i);
        }
        if (!ext(s)->host_surface) etch_trigger_haptic(style);
        return JS_UNDEFINED;
    }
    if (magic == MobileBackHandler) {
        if (!s->rendering_script || !argc || !JS_IsFunction(js, argv[0])) {
            return JS_ThrowTypeError(js, "useBackHandler requires a function during render");
        }
        if (!s->back_handler_count) {
            s->back_handlers = JS_NewArray(js);
            if (JS_IsException(s->back_handlers)) return JS_EXCEPTION;
        }
        if (JS_SetPropertyUint32(js, s->back_handlers, s->back_handler_count, JS_DupValue(js, argv[0])) < 0) {
            if (!s->back_handler_count) JS_FreeValue(js, s->back_handlers);
            return JS_EXCEPTION;
        }
        ++s->back_handler_count;
        return JS_UNDEFINED;
    }

    const bool safe = magic == MobileSafeArea;
    const auto inset = safe ? etch_window_safe_area_insets(s->etch, nullptr)
                            : etch_window_keyboard_insets(s->etch, nullptr);
    if (s->rendering_script) {
        s->reads_mobile_insets |= safe ? kReadsSafeArea : kReadsKeyboardInset;
        if (safe) s->last_safe_area = inset;
        else s->last_keyboard_inset = inset;
    }
    const JSValue object = JS_NewObject(js);
    if (JS_IsException(object)) return object;
    if (JS_SetPropertyStr(js, object, "top", JS_NewFloat64(js, inset.top)) < 0 ||
        JS_SetPropertyStr(js, object, "right", JS_NewFloat64(js, inset.right)) < 0 ||
        JS_SetPropertyStr(js, object, "bottom", JS_NewFloat64(js, inset.bottom)) < 0 ||
        JS_SetPropertyStr(js, object, "left", JS_NewFloat64(js, inset.left)) < 0) {
        JS_FreeValue(js, object);
        return JS_EXCEPTION;
    }
    return object;
}

struct PrefsSnapshot {
    uint64_t locale_hash;
    uint64_t i18n_rev;
    EtchLayoutDirection layout_dir;
    float text_scale;
    bool dark_mode;
    bool reduced_motion;
    bool high_contrast;
};

static PrefsSnapshot sample_system_prefs(const InlaySurface* s, char loc_buf[32], uint32_t* out_loc_len) noexcept {
    PrefsSnapshot snap = {};
    const EtchSystemPreferences ep = s && s->etch ? etch_system_preferences(s->etch) : EtchSystemPreferences{};
    const EtchStr loc = inlay_ui_effective_locale(s, loc_buf);
    if (out_loc_len) *out_loc_len = loc.length;
    snap.locale_hash = inlay_fnv1a_64(loc.chars, loc.length);
    snap.i18n_rev = (s && ext(s)->i18n) ? inlay_i18n_revision(ext(s)->i18n) : 0u;
    snap.layout_dir = inlay_ui_effective_is_rtl(s) ? ETCH_LAYOUT_RTL : ETCH_LAYOUT_LTR;
    const float active_scale = (s && s->etch) ? etch_active_text_scale(s->etch) : 1.0f;
    snap.text_scale = (std::isfinite(active_scale) && active_scale > 0.0f)
        ? active_scale
        : ((std::isfinite(ep.text_scale) && ep.text_scale > 0.0f) ? ep.text_scale : 1.0f);
    if (ep.theme == ETCH_SYSTEM_THEME_DARK) snap.dark_mode = true;
    else if (ep.theme == ETCH_SYSTEM_THEME_LIGHT) snap.dark_mode = false;
    else snap.dark_mode = (s && s->etch) ? inlay_is_dark_theme(etch_get_theme(s->etch)) : false;
    snap.reduced_motion = ep.reduced_motion;
    snap.high_contrast = ep.high_contrast;
    return snap;
}

static void record_prefs_read(InlaySurface* s, uint8_t bits, const PrefsSnapshot& snap) noexcept {
    auto* e = ext(s);
    if (!s->rendering_script && !e->validating_candidate) return;
    e->reads_system_prefs |= bits;
    if (bits & kReadsPrefsLocale) {
        e->last_locale_hash = snap.locale_hash;
        e->last_i18n_rev = snap.i18n_rev;
    }
    if (bits & kReadsPrefsDir) e->last_layout_dir = snap.layout_dir;
    if (bits & kReadsPrefsScale) e->last_text_scale = snap.text_scale;
    if (bits & kReadsPrefsTheme) {
        e->last_dark_mode = snap.dark_mode;
        e->last_reduced_motion = snap.reduced_motion;
        e->last_high_contrast = snap.high_contrast;
    }
}

bool inlay_ui_check_system_prefs_changed(InlaySurface* s) noexcept {
    if (!s || !s->loaded || s->stats.has_error) return false;
    auto* e = ext(s);
    bool changed = e->i18n_dirty;
    if (!changed && e->reads_system_prefs == 0u) return false;
    char lbuf[32] = {};
    const PrefsSnapshot cur = sample_system_prefs(s, lbuf, nullptr);
    if (!changed && (e->reads_system_prefs & kReadsPrefsLocale)) {
        if (cur.locale_hash != e->last_locale_hash || cur.i18n_rev != e->last_i18n_rev) changed = true;
    }
    if (!changed && (e->reads_system_prefs & kReadsPrefsDir)) {
        if (cur.layout_dir != e->last_layout_dir) changed = true;
    }
    if (!changed && (e->reads_system_prefs & kReadsPrefsScale)) {
        if (std::fabs(cur.text_scale - e->last_text_scale) > 1e-4f) changed = true;
    }
    if (!changed && (e->reads_system_prefs & kReadsPrefsTheme)) {
        if (cur.dark_mode != e->last_dark_mode ||
            cur.reduced_motion != e->last_reduced_motion ||
            cur.high_contrast != e->last_high_contrast) {
            changed = true;
        }
    }
    if (changed) {
        inlay_ui_sync_surface_i18n_locale(s);
        e->i18n_dirty = false;
    }
    return changed;
}

void inlay_ui_parse_dir_prop(InlaySurface* s, JSValueConst props, NodeStyle& st) {
    peek_str_prop(s, props, "dir", [&](const char* c, size_t n) {
        if (inlay_ui_str_eq(c, n, "rtl")) {
            ext(s)->build_is_rtl = true;
            if (auto* cold = inlay_ui_ensure_cold(s, st)) cold->dir_override = InlayDirOverride::Rtl;
            return true;
        }
        if (inlay_ui_str_eq(c, n, "ltr")) {
            ext(s)->build_is_rtl = false;
            if (auto* cold = inlay_ui_ensure_cold(s, st)) cold->dir_override = InlayDirOverride::Ltr;
            return true;
        }
        if (inlay_ui_str_eq(c, n, "auto")) {
            if (auto* cold = inlay_ui_ensure_cold(s, st)) cold->dir_override = InlayDirOverride::Inherit;
            return true;
        }
        return false;
    });
}

void inlay_ui_parse_a11y_props(InlaySurface* s, JSValueConst props, uint32_t node_index) {
    TextSlice lbl = inlay_ui_string_slice_prop(s, props, "ariaLabel");
    if (lbl.len == 0u && !JS_HasException(s->js)) lbl = inlay_ui_string_slice_prop(s, props, "aria-label");

    TextSlice desc = inlay_ui_string_slice_prop(s, props, "ariaDescription");
    if (desc.len == 0u && !JS_HasException(s->js)) desc = inlay_ui_string_slice_prop(s, props, "aria-description");
    if (desc.len == 0u && !JS_HasException(s->js)) desc = inlay_ui_string_slice_prop(s, props, "ariaDescribedBy");
    if (desc.len == 0u && !JS_HasException(s->js)) desc = inlay_ui_string_slice_prop(s, props, "aria-describedby");

    EtchA11yRole role = ETCH_A11Y_NONE;
    bool has_role = false;
    if (!JS_HasException(s->js)) {
        has_role = peek_str_prop(s, props, "role", [&](const char* c, size_t n) noexcept {
            return inlay_ui_parse_a11y_role(c, n, &role);
        });
    }
    if (JS_HasException(s->js)) return;
    if (lbl.len > 0u || desc.len > 0u || has_role) {
        if (auto* cx = inlay_ui_ensure_core_extra(s, node_index)) {
            cx->flags2 |= Cef2HasA11y;
            if (lbl.len > 0u) cx->a11y_label = lbl;
            if (desc.len > 0u) cx->a11y_description = desc;
            if (has_role) {
                cx->a11y_role = static_cast<uint8_t>(role);
                cx->has_a11y_role = true;
            }
        }
    }
}

enum PrefsHelperMagic {
    PrefsGetAll = 0,
    PrefsGetLocale,
    PrefsGetDir,
    PrefsGetTextScale
};

static JSValue js_prefs_helper(JSContext* js, JSValueConst, int, JSValueConst*, int magic) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s) return JS_UNDEFINED;
    char lbuf[32] = {};
    uint32_t llen = 0u;
    const PrefsSnapshot snap = sample_system_prefs(s, lbuf, &llen);
    if (magic == PrefsGetLocale) {
        record_prefs_read(s, kReadsPrefsLocale, snap);
        return JS_NewStringLen(js, lbuf, llen);
    }
    if (magic == PrefsGetDir) {
        record_prefs_read(s, kReadsPrefsDir, snap);
        return JS_NewString(js, snap.layout_dir == ETCH_LAYOUT_RTL ? "rtl" : "ltr");
    }
    if (magic == PrefsGetTextScale) {
        record_prefs_read(s, kReadsPrefsScale, snap);
        return JS_NewFloat64(js, double(snap.text_scale));
    }
    record_prefs_read(s, kReadsPrefsAll, snap);
    const JSValue obj = JS_NewObject(js);
    if (JS_IsException(obj)) return obj;
    if (JS_SetPropertyStr(js, obj, "darkMode", JS_NewBool(js, snap.dark_mode)) < 0 ||
        JS_SetPropertyStr(js, obj, "reducedMotion", JS_NewBool(js, snap.reduced_motion)) < 0 ||
        JS_SetPropertyStr(js, obj, "highContrast", JS_NewBool(js, snap.high_contrast)) < 0 ||
        JS_SetPropertyStr(js, obj, "textScale", JS_NewFloat64(js, double(snap.text_scale))) < 0 ||
        JS_SetPropertyStr(js, obj, "layoutDirection", JS_NewString(js, snap.layout_dir == ETCH_LAYOUT_RTL ? "rtl" : "ltr")) < 0 ||
        JS_SetPropertyStr(js, obj, "locale", JS_NewStringLen(js, lbuf, llen)) < 0) {
        JS_FreeValue(js, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

struct LocaleEffect { char tag[32]; uint32_t len; };
static void apply_locale_effect(InlaySurface* live, const LocaleEffect& eff) {
    if (!live || !live->etch) return;
    etch_set_locale(live->etch, EtchStr{eff.tag, eff.len, false});
    etch_request_redraw(live->etch);
}

static JSValue js_set_locale(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1 || !JS_IsString(argv[0])) return JS_FALSE;
    size_t slen = 0u;
    const char* str = JS_ToCStringLen(js, &slen, argv[0]);
    if (!str) return JS_EXCEPTION;
    char norm[32] = {};
    const uint32_t nlen = inlay_i18n_normalize_locale(EtchStr{str, static_cast<uint32_t>(slen), false}, norm);
    JS_FreeCString(js, str);
    if (nlen == 0u) return JS_FALSE;

    auto* e = ext(s);
    char cur_buf[32] = {};
    const EtchStr cur_eff = inlay_ui_effective_locale(s, cur_buf);
    if (cur_eff.length == nlen && std::memcmp(cur_eff.chars, norm, nlen) == 0) {
        if (e->i18n) inlay_i18n_set_locale(e->i18n, EtchStr{norm, nlen, false});
        return JS_TRUE;
    }
    if (!e->i18n) e->i18n = inlay_i18n_create();
    if (e->i18n) inlay_i18n_set_locale(e->i18n, EtchStr{norm, nlen, false});
    if (e->host_surface) {
        std::memcpy(e->staged_locale, norm, nlen + 1u);
        if (auto* eff = stage_effect<LocaleEffect, apply_locale_effect>(s)) {
            std::memcpy(eff->tag, norm, nlen + 1u);
            eff->len = nlen;
        }
    } else if (s->etch) {
        etch_set_locale(s->etch, EtchStr{norm, nlen, false});
        e->i18n_dirty = true;
        etch_request_redraw(s->etch);
    }
    return JS_TRUE;
}

struct DirEffect { InlayDirMode mode; };
static void apply_dir_effect(InlaySurface* live, const DirEffect& eff) {
    if (!live || !live->etch) return;
    if (eff.mode == InlayDirMode::Ltr) etch_set_layout_direction(live->etch, ETCH_LAYOUT_LTR);
    else if (eff.mode == InlayDirMode::Rtl) etch_set_layout_direction(live->etch, ETCH_LAYOUT_RTL);
    else if (eff.mode == InlayDirMode::Auto) etch_reset_layout_direction(live->etch);
    etch_request_redraw(live->etch);
}

static JSValue js_set_layout_direction(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1 || !JS_IsString(argv[0])) {
        return JS_ThrowTypeError(js, "setLayoutDirection expects 'ltr', 'rtl', or 'auto'");
    }
    size_t len = 0u;
    const char* str = JS_ToCStringLen(js, &len, argv[0]);
    if (!str) return JS_EXCEPTION;
    InlayDirMode mode = InlayDirMode::Unset;
    if (inlay_ui_str_eq(str, len, "ltr")) mode = InlayDirMode::Ltr;
    else if (inlay_ui_str_eq(str, len, "rtl")) mode = InlayDirMode::Rtl;
    else if (inlay_ui_str_eq(str, len, "auto")) mode = InlayDirMode::Auto;
    JS_FreeCString(js, str);
    if (mode == InlayDirMode::Unset) {
        return JS_ThrowRangeError(js, "Unknown layout direction; expected 'ltr', 'rtl', or 'auto'");
    }
    auto* e = ext(s);
    if (e->host_surface) {
        if (e->staged_dir_mode == mode) return JS_TRUE;
        e->staged_dir_mode = mode;
        if (auto* eff = stage_effect<DirEffect, apply_dir_effect>(s)) eff->mode = mode;
    } else if (s->etch) {
        const EtchLayoutDirection prev_dir = etch_active_layout_direction(s->etch);
        if (mode == InlayDirMode::Ltr) etch_set_layout_direction(s->etch, ETCH_LAYOUT_LTR);
        else if (mode == InlayDirMode::Rtl) etch_set_layout_direction(s->etch, ETCH_LAYOUT_RTL);
        else etch_reset_layout_direction(s->etch);
        if (etch_active_layout_direction(s->etch) != prev_dir) {
            e->i18n_dirty = true;
            etch_request_redraw(s->etch);
        }
    }
    return JS_TRUE;
}

static JSValue js_register_messages(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 2 || !JS_IsString(argv[0])) return JS_FALSE;
    size_t loc_len = 0u;
    const char* loc = JS_ToCStringLen(js, &loc_len, argv[0]);
    if (!loc) return JS_EXCEPTION;
    JSValue json_val = JS_UNDEFINED;
    bool owned = false;
    if (JS_IsString(argv[1])) {
        json_val = argv[1];
    } else if (JS_IsObject(argv[1]) && !JS_IsNull(argv[1])) {
        json_val = JS_JSONStringify(js, argv[1], JS_UNDEFINED, JS_UNDEFINED);
        if (JS_IsException(json_val)) {
            JS_FreeCString(js, loc);
            return JS_EXCEPTION;
        }
        owned = true;
    } else {
        JS_FreeCString(js, loc);
        return JS_FALSE;
    }
    size_t json_len = 0u;
    const char* json_str = JS_ToCStringLen(js, &json_len, json_val);
    if (!json_str) {
        if (owned) JS_FreeValue(js, json_val);
        JS_FreeCString(js, loc);
        return JS_EXCEPTION;
    }
    auto* e = ext(s);
    if (!e->i18n) e->i18n = inlay_i18n_create();
    const bool ok = e->i18n && inlay_i18n_load_json(
        e->i18n,
        EtchStr{loc, static_cast<uint32_t>(loc_len), false},
        EtchStr{json_str, static_cast<uint32_t>(json_len), false});
    JS_FreeCString(js, json_str);
    if (owned) JS_FreeValue(js, json_val);
    JS_FreeCString(js, loc);
    if (ok && !e->host_surface && !s->rendering_script) {
        e->i18n_dirty = true;
        if (s->etch) etch_request_redraw(s->etch);
    }
    return JS_NewBool(js, ok);
}

static JSValue js_set_fallback_locale(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1) return JS_FALSE;
    auto* e = ext(s);
    if (!e->i18n) e->i18n = inlay_i18n_create();
    if (!e->i18n) return JS_FALSE;
    bool ok = false;
    if (JS_IsNull(argv[0]) || JS_IsUndefined(argv[0])) {
        ok = inlay_i18n_set_fallback_locale(e->i18n, EtchStr{});
    } else if (JS_IsString(argv[0])) {
        size_t len = 0u;
        const char* str = JS_ToCStringLen(js, &len, argv[0]);
        if (!str) return JS_EXCEPTION;
        ok = inlay_i18n_set_fallback_locale(e->i18n, EtchStr{str, static_cast<uint32_t>(len), false});
        JS_FreeCString(js, str);
    }
    if (ok && !e->host_surface && !s->rendering_script) {
        e->i18n_dirty = true;
        if (s->etch) etch_request_redraw(s->etch);
    }
    return JS_NewBool(js, ok);
}

static JSValue js_translate(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1) return JS_NewString(js, "");
    size_t klen = 0u;
    const char* key = JS_ToCStringLen(js, &klen, argv[0]);
    if (!key) return JS_EXCEPTION;

    auto* e = ext(s);
    inlay_ui_sync_surface_i18n_locale(s);
    char lbuf[32] = {};
    const PrefsSnapshot snap = sample_system_prefs(s, lbuf, nullptr);
    record_prefs_read(s, kReadsPrefsLocale, snap);

    InlayI18nVar stack_vars[16] = {};
    const char* stack_names[16] = {};
    const char* stack_vals[16] = {};
    InlayI18nVar* vars = stack_vars;
    const char** c_names = stack_names;
    const char** c_vals = stack_vals;
    uint32_t var_count = 0u;
    uint32_t var_cap = 16u;
    bool dyn_vars = false;
    bool has_count = false;
    double count = 0.0;

    bool prop_failed = false;
    if (argc >= 2 && JS_IsObject(argv[1]) && !JS_IsNull(argv[1])) {
        JSPropertyEnum* props = nullptr;
        uint32_t pcnt = 0u;
        if (JS_GetOwnPropertyNames(js, &props, &pcnt, argv[1], JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
            prop_failed = true;
        } else {
            if (pcnt > var_cap) {
                const uint32_t clamped = pcnt > 256u ? 256u : pcnt;
                auto* vmem = static_cast<InlayI18nVar*>(SDL_malloc(size_t(clamped) * sizeof(InlayI18nVar)));
                auto* nmem = static_cast<const char**>(SDL_malloc(size_t(clamped) * sizeof(const char*)));
                auto* smem = static_cast<const char**>(SDL_malloc(size_t(clamped) * sizeof(const char*)));
                if (vmem && nmem && smem) {
                    vars = vmem;
                    c_names = nmem;
                    c_vals = smem;
                    var_cap = clamped;
                    dyn_vars = true;
                } else {
                    SDL_free(vmem);
                    SDL_free(nmem);
                    SDL_free(smem);
                }
            }
            for (uint32_t i = 0u; i < pcnt && var_count < var_cap; ++i) {
                const char* pn = JS_AtomToCString(js, props[i].atom);
                if (!pn) { prop_failed = true; break; }
                const JSValue pv = JS_GetProperty(js, argv[1], props[i].atom);
                if (JS_IsException(pv)) {
                    JS_FreeCString(js, pn);
                    prop_failed = true;
                    break;
                }
                if (std::strcmp(pn, "count") == 0 && JS_IsNumber(pv)) {
                    double dv = 0.0;
                    if (JS_ToFloat64(js, &dv, pv) == 0 && std::isfinite(dv)) {
                        has_count = true;
                        count = dv;
                    }
                }
                size_t pv_len = 0u;
                const char* ps = JS_ToCStringLen(js, &pv_len, pv);
                JS_FreeValue(js, pv);
                if (!ps) {
                    JS_FreeCString(js, pn);
                    prop_failed = true;
                    break;
                }
                c_names[var_count] = pn;
                c_vals[var_count] = ps;
                vars[var_count] = {
                    EtchStr{pn, static_cast<uint32_t>(std::strlen(pn)), false},
                    EtchStr{ps, static_cast<uint32_t>(pv_len), false}
                };
                ++var_count;
            }
            JS_FreePropertyEnum(js, props, pcnt);
        }
    }

    JSValue out = JS_EXCEPTION;
    if (!prop_failed) {
        char sbuf[512];
        const EtchStr kstr{key, static_cast<uint32_t>(klen), false};
        const uint32_t need = inlay_i18n_translate(e->i18n, kstr, vars, var_count, has_count, count, sbuf, sizeof(sbuf));
        if (need < sizeof(sbuf)) {
            out = JS_NewStringLen(js, sbuf, need);
        } else {
            auto* big = static_cast<char*>(SDL_malloc(size_t(need) + 1u));
            if (big) {
                inlay_i18n_translate(e->i18n, kstr, vars, var_count, has_count, count, big, need + 1u);
                out = JS_NewStringLen(js, big, need);
                SDL_free(big);
            } else {
                out = JS_ThrowOutOfMemory(js);
            }
        }
    }

    for (uint32_t i = 0u; i < var_count; ++i) {
        JS_FreeCString(js, c_names[i]);
        JS_FreeCString(js, c_vals[i]);
    }
    if (dyn_vars) {
        SDL_free(vars);
        SDL_free(c_names);
        SDL_free(c_vals);
    }
    JS_FreeCString(js, key);
    return out;
}

static JSValue js_format_number(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1) return JS_NewString(js, "");
    double val = 0.0;
    if (JS_ToFloat64(js, &val, argv[0]) < 0) return JS_EXCEPTION;

    char loc_buf[32] = {};
    EtchStr loc = inlay_ui_effective_locale(s, loc_buf);
    bool used_default_locale = true;
    InlayNumberFormatDesc d = inlay_number_format_desc_default();
    if (argc >= 2 && JS_IsObject(argv[1]) && !JS_IsNull(argv[1])) {
        peek_str_prop(s, argv[1], "locale", [&](const char* c, size_t n) noexcept {
            const uint32_t nl = inlay_i18n_normalize_locale(EtchStr{c, static_cast<uint32_t>(n), false}, loc_buf);
            if (nl > 0u) {
                loc = EtchStr{loc_buf, nl, false};
                used_default_locale = false;
            }
            return nl > 0u;
        });
        peek_str_prop(s, argv[1], "style", [&](const char* c, size_t n) noexcept {
            if (inlay_ui_str_eq(c, n, "currency")) d.style = INLAY_NUMBER_CURRENCY;
            else if (inlay_ui_str_eq(c, n, "percent")) d.style = INLAY_NUMBER_PERCENT;
            else if (inlay_ui_str_eq(c, n, "decimal")) d.style = INLAY_NUMBER_DECIMAL;
            return true;
        });
        peek_str_prop(s, argv[1], "currency", [&](const char* c, size_t n) noexcept {
            if (n >= 3u) {
                d.currency[0] = c[0]; d.currency[1] = c[1]; d.currency[2] = c[2]; d.currency[3] = '\0';
            }
            return true;
        });
        int32_t iv = 0;
        if (inlay_ui_opt_int_prop(s, argv[1], "minimumFractionDigits", 0, 15, &iv) ||
            inlay_ui_opt_int_prop(s, argv[1], "minFractionDigits", 0, 15, &iv)) {
            d.min_fraction = static_cast<int8_t>(iv);
        }
        if (inlay_ui_opt_int_prop(s, argv[1], "maximumFractionDigits", 0, 15, &iv) ||
            inlay_ui_opt_int_prop(s, argv[1], "maxFractionDigits", 0, 15, &iv)) {
            d.max_fraction = static_cast<int8_t>(iv);
        }
        bool grp = true;
        if (!JS_HasException(js) && inlay_ui_opt_bool_prop(s, argv[1], "useGrouping", &grp)) d.use_grouping = grp;
        if (JS_HasException(js)) return JS_EXCEPTION;
    }
    if (used_default_locale) {
        char snap_lbuf[32] = {};
        const PrefsSnapshot snap = sample_system_prefs(s, snap_lbuf, nullptr);
        record_prefs_read(s, kReadsPrefsLocale, snap);
    }
    char out[512] = {};
    const uint32_t len = inlay_format_number(loc, val, &d, out, sizeof(out));
    if (len < sizeof(out)) {
        return JS_NewStringLen(js, out, len);
    }
    auto* big = static_cast<char*>(SDL_malloc(size_t(len) + 1u));
    if (!big) return JS_ThrowOutOfMemory(js);
    inlay_format_number(loc, val, &d, big, len + 1u);
    const JSValue res = JS_NewStringLen(js, big, len);
    SDL_free(big);
    return res;
}

static InlayDateStyle parse_date_style_token(const char* c, size_t n, InlayDateStyle fallback) noexcept {
    if (inlay_ui_str_eq(c, n, "none")) return INLAY_DATE_NONE;
    if (inlay_ui_str_eq(c, n, "short")) return INLAY_DATE_SHORT;
    if (inlay_ui_str_eq(c, n, "medium")) return INLAY_DATE_MEDIUM;
    if (inlay_ui_str_eq(c, n, "long") || inlay_ui_str_eq(c, n, "full")) return INLAY_DATE_LONG;
    return fallback;
}

static JSValue js_format_date(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s || argc < 1) return JS_NewString(js, "");
    double ms_f = 0.0;
    if (JS_ToFloat64(js, &ms_f, argv[0]) < 0) return JS_EXCEPTION;
    if (!std::isfinite(ms_f) || ms_f < -8.64e15 || ms_f > 8.64e15) return JS_NewString(js, "");

    char loc_buf[32] = {};
    EtchStr loc = inlay_ui_effective_locale(s, loc_buf);
    bool used_default_locale = true;
    InlayDateFormatDesc d = inlay_date_format_desc_default();
    if (argc >= 2 && JS_IsObject(argv[1]) && !JS_IsNull(argv[1])) {
        peek_str_prop(s, argv[1], "locale", [&](const char* c, size_t n) noexcept {
            const uint32_t nl = inlay_i18n_normalize_locale(EtchStr{c, static_cast<uint32_t>(n), false}, loc_buf);
            if (nl > 0u) {
                loc = EtchStr{loc_buf, nl, false};
                used_default_locale = false;
            }
            return nl > 0u;
        });
        bool has_date = false;
        bool has_time = false;
        peek_str_prop(s, argv[1], "dateStyle", [&](const char* c, size_t n) noexcept {
            d.date_style = parse_date_style_token(c, n, d.date_style);
            has_date = true;
            return true;
        });
        peek_str_prop(s, argv[1], "timeStyle", [&](const char* c, size_t n) noexcept {
            d.time_style = parse_date_style_token(c, n, d.time_style);
            has_time = true;
            return true;
        });
        if (has_time && !has_date) d.date_style = INLAY_DATE_NONE;
        bool utc = false;
        if (inlay_ui_opt_bool_prop(s, argv[1], "utc", &utc)) d.utc = utc;
        bool bad_tz = false;
        peek_str_prop(s, argv[1], "timeZone", [&](const char* c, size_t n) noexcept {
            if (n == 0u || inlay_ui_str_eq(c, n, "local")) {
                d.utc = false;
            } else if (inlay_ui_str_eq(c, n, "UTC") || inlay_ui_str_eq(c, n, "utc") ||
                       inlay_ui_str_eq(c, n, "GMT") || inlay_ui_str_eq(c, n, "gmt")) {
                d.utc = true;
            } else {
                bad_tz = true;
            }
            return true;
        });
        if (JS_HasException(js)) return JS_EXCEPTION;
        if (bad_tz) {
            return JS_ThrowRangeError(js, "Unsupported timeZone; expected 'UTC', 'GMT', or 'local'");
        }
    }
    if (used_default_locale) {
        char snap_lbuf[32] = {};
        const PrefsSnapshot snap = sample_system_prefs(s, snap_lbuf, nullptr);
        record_prefs_read(s, kReadsPrefsLocale, snap);
    }
    char out[256] = {};
    const uint32_t len = inlay_format_date(loc, static_cast<int64_t>(ms_f), &d, out, sizeof(out));
    return JS_NewStringLen(js, out, len < sizeof(out) ? len : (sizeof(out) - 1u));
}

struct UiStringsEffect {
    InlayUiStringsDesc inlay_desc;
    EtchUiStringsDesc etch_desc;
    bool has_etch;
};

static void apply_ui_strings_effect(InlaySurface* live, const UiStringsEffect& eff) {
    if (!live) return;
    inlay_surface_set_ui_strings(live, &eff.inlay_desc);
    if (eff.has_etch && live->etch) etch_set_ui_strings(live->etch, &eff.etch_desc);
}

static JSValue js_set_ui_strings(JSContext* js, JSValueConst, int argc, JSValueConst* argv) {
    auto* s = static_cast<InlaySurface*>(JS_GetContextOpaque(js));
    if (!s) return JS_UNDEFINED;
    if (argc < 1 || JS_IsNull(argv[0]) || JS_IsUndefined(argv[0])) {
        if (ext(s)->host_surface) {
            auto* eff = stage_effect<UiStringsEffect, apply_ui_strings_effect>(s);
            if (!eff) return JS_EXCEPTION;
            eff->inlay_desc = inlay_ui_strings_desc_default();
            eff->etch_desc = etch_ui_strings_desc_default();
            eff->has_etch = true;
        } else {
            inlay_surface_set_ui_strings(s, nullptr);
            if (s->etch) etch_set_ui_strings(s->etch, nullptr);
        }
        return JS_UNDEFINED;
    }
    if (!JS_IsObject(argv[0])) return JS_ThrowTypeError(js, "setUiStrings expects an object or null");

    InlayUiStringsDesc inlay_desc = inlay_ui_strings_desc_default();
    EtchUiStringsDesc etch_desc = etch_ui_strings_desc_default();
    struct StrSlot {
        const char* camel;
        const char* snake;
        EtchStr& target;
        const char* cstr = nullptr;
    };
    StrSlot inlay_slots[] = {
        {"copy", "copy", inlay_desc.copy},
        {"copied", "copied", inlay_desc.copied},
        {"selectPlaceholder", "select_placeholder", inlay_desc.select_placeholder},
        {"menuLabel", "menu_label", inlay_desc.menu_label},
        {"backLabel", "back_label", inlay_desc.back_label},
        {"prevLabel", "prev_label", inlay_desc.prev_label},
        {"nextLabel", "next_label", inlay_desc.next_label},
        {"fieldRequired", "field_required", inlay_desc.field_required},
        {"fieldTooShort", "field_too_short", inlay_desc.field_too_short},
        {"fieldTooLong", "field_too_long", inlay_desc.field_too_long},
        {"formValidationFailed", "form_validation_failed", inlay_desc.form_validation_failed},
        {"noResults", "no_results", inlay_desc.no_results},
        {"searchPlaceholder", "search_placeholder", inlay_desc.search_placeholder},
        {"closeLabel", "close_label", inlay_desc.close_label},
    };
    StrSlot etch_slots[] = {
        {"cut", "cut", etch_desc.cut},
        {"paste", "paste", etch_desc.paste},
        {"selectAll", "select_all", etch_desc.select_all},
        {"undo", "undo", etch_desc.undo},
        {"redo", "redo", etch_desc.redo},
        {"on", "on", etch_desc.on},
        {"off", "off", etch_desc.off},
        {"increase", "increase", etch_desc.increase},
        {"decrease", "decrease", etch_desc.decrease},
    };
    const std::span<StrSlot> tables[] = {inlay_slots, etch_slots};
    size_t extra_bytes = 0u;
    auto read_slots = [&]() {
        for (const auto slots : tables) {
            for (auto& sl : slots) {
                JSValue v = JS_GetPropertyStr(js, argv[0], sl.camel);
                if (JS_IsException(v)) return false;
                if ((JS_IsUndefined(v) || JS_IsNull(v)) && std::strcmp(sl.camel, sl.snake) != 0) {
                    JS_FreeValue(js, v);
                    v = JS_GetPropertyStr(js, argv[0], sl.snake);
                    if (JS_IsException(v)) return false;
                }
                sl.target = {};
                if (JS_IsString(v)) {
                    size_t len = 0u;
                    sl.cstr = JS_ToCStringLen(js, &len, v);
                    JS_FreeValue(js, v);
                    if (!sl.cstr) return false;
                    sl.target = {sl.cstr, static_cast<uint32_t>(len), false};
                    extra_bytes += len + 1u;
                } else {
                    JS_FreeValue(js, v);
                }
            }
        }
        return true;
    };
    auto free_slots = [&]() {
        for (const auto slots : tables) {
            for (const auto& sl : slots) {
                if (sl.cstr) JS_FreeCString(js, sl.cstr);
            }
        }
    };
    if (!read_slots()) {
        free_slots();
        return JS_EXCEPTION;
    }

    bool has_etch = inlay_desc.copy.chars != nullptr;
    for (const auto& sl : etch_slots) {
        if (sl.cstr) has_etch = true;
    }
    if (ext(s)->host_surface) {
        auto* eff = stage_effect<UiStringsEffect, apply_ui_strings_effect>(s, extra_bytes);
        if (!eff) {
            free_slots();
            return JS_EXCEPTION;
        }
        char* dst = reinterpret_cast<char*>(eff + 1);
        for (const auto slots : tables) {
            for (auto& sl : slots) sl.target = copy_effect_text(dst, sl.target);
        }
        etch_desc.copy = inlay_desc.copy;
        *eff = {inlay_desc, etch_desc, has_etch};
    } else {
        inlay_surface_set_ui_strings(s, &inlay_desc);
        if (has_etch && s->etch) {
            etch_desc.copy = inlay_desc.copy;
            etch_set_ui_strings(s->etch, &etch_desc);
        }
    }
    free_slots();
    return JS_UNDEFINED;
}

void inlay_ui_install_host_globals(InlaySurface* s, JSValueConst global) {
    const struct { const char* name; int magic; int argc; } prefs_helpers[] = {
        {"getSystemPreferences", PrefsGetAll, 0}, {"useSystemPreferences", PrefsGetAll, 0},
        {"getLocale", PrefsGetLocale, 0}, {"useLocale", PrefsGetLocale, 0},
        {"getLayoutDirection", PrefsGetDir, 0}, {"useLayoutDirection", PrefsGetDir, 0},
        {"getTextScale", PrefsGetTextScale, 0}, {"useTextScale", PrefsGetTextScale, 0}
    };
    for (const auto& helper : prefs_helpers) {
        JS_SetPropertyStr(s->js, global, helper.name,
                          JS_NewCFunctionMagic(s->js, js_prefs_helper, helper.name, helper.argc,
                                               JS_CFUNC_generic_magic, helper.magic));
    }
    JS_SetPropertyStr(s->js, global, "setLocale", JS_NewCFunction(s->js, js_set_locale, "setLocale", 1));
    JS_SetPropertyStr(s->js, global, "setLayoutDirection", JS_NewCFunction(s->js, js_set_layout_direction, "setLayoutDirection", 1));
    JS_SetPropertyStr(s->js, global, "registerMessages", JS_NewCFunction(s->js, js_register_messages, "registerMessages", 2));
    JS_SetPropertyStr(s->js, global, "setFallbackLocale", JS_NewCFunction(s->js, js_set_fallback_locale, "setFallbackLocale", 1));
    JS_SetPropertyStr(s->js, global, "t", JS_NewCFunction(s->js, js_translate, "t", 2));
    JS_SetPropertyStr(s->js, global, "formatNumber", JS_NewCFunction(s->js, js_format_number, "formatNumber", 2));
    JS_SetPropertyStr(s->js, global, "formatDate", JS_NewCFunction(s->js, js_format_date, "formatDate", 2));
    JS_SetPropertyStr(s->js, global, "setUiStrings", JS_NewCFunction(s->js, js_set_ui_strings, "setUiStrings", 1));
    const struct { const char* name; int magic; int argc; } mobile_helpers[] = {
        {"haptic", MobileHaptic, 1}, {"getSafeArea", MobileSafeArea, 0}, {"useSafeArea", MobileSafeArea, 0},
        {"getKeyboardInset", MobileKeyboardInset, 0}, {"useKeyboardInset", MobileKeyboardInset, 0},
        {"isMobile", MobilePlatform, 0}, {"isTouchDensity", MobileDensity, 0},
        {"useBackHandler", MobileBackHandler, 1}
    };
    for (const auto& helper : mobile_helpers) {
        JS_SetPropertyStr(s->js, global, helper.name,
                          JS_NewCFunctionMagic(s->js, js_mobile_helper, helper.name, helper.argc,
                                               JS_CFUNC_generic_magic, helper.magic));
    }
    JS_SetPropertyStr(s->js, global, "action", JS_NewCFunction(s->js, js_action, "action", 2));
    JS_SetPropertyStr(s->js, global, "request", JS_NewCFunction(s->js, js_request_async_action, "request", 2));
    JS_SetPropertyStr(s->js, global, "setTimeout",
                      JS_NewCFunction(s->js, js_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(s->js, global, "clearTimeout",
                      JS_NewCFunction(s->js, js_clear_timeout, "clearTimeout", 1));
    JS_SetPropertyStr(s->js, global, "setInterval",
                      JS_NewCFunction(s->js, js_set_interval, "setInterval", 2));
    JS_SetPropertyStr(s->js, global, "clearInterval",
                      JS_NewCFunction(s->js, js_clear_timeout, "clearInterval", 1));
    JS_SetPropertyStr(s->js, global, "requestAnimationFrame",
                      JS_NewCFunction(s->js, js_request_animation_frame, "requestAnimationFrame", 1));
    JS_SetPropertyStr(s->js, global, "cancelAnimationFrame",
                      JS_NewCFunction(s->js, js_clear_timeout, "cancelAnimationFrame", 1));
    {
        const JSValue con = JS_NewObject(s->js);
        JS_SetPropertyStr(s->js, con, "debug",
                          JS_NewCFunctionMagic(s->js, js_console_emit, "debug", 1, JS_CFUNC_generic_magic, INLAY_CONSOLE_DEBUG));
        JS_SetPropertyStr(s->js, con, "log",
                          JS_NewCFunctionMagic(s->js, js_console_emit, "log", 1, JS_CFUNC_generic_magic, INLAY_CONSOLE_INFO));
        JS_SetPropertyStr(s->js, con, "info",
                          JS_NewCFunctionMagic(s->js, js_console_emit, "info", 1, JS_CFUNC_generic_magic, INLAY_CONSOLE_INFO));
        JS_SetPropertyStr(s->js, con, "warn",
                          JS_NewCFunctionMagic(s->js, js_console_emit, "warn", 1, JS_CFUNC_generic_magic, INLAY_CONSOLE_WARN));
        JS_SetPropertyStr(s->js, con, "error",
                          JS_NewCFunctionMagic(s->js, js_console_emit, "error", 1, JS_CFUNC_generic_magic, INLAY_CONSOLE_ERROR));
        JS_SetPropertyStr(s->js, global, "console", con);
    }
    JS_SetPropertyStr(s->js, global, "fuzzyMatch",
                      JS_NewCFunction(s->js, js_fuzzy_match, "fuzzyMatch", 2));
    JS_SetPropertyStr(s->js, global, "clipboardWrite",
                      JS_NewCFunction(s->js, js_clipboard_write, "clipboardWrite", 1));
    JS_SetPropertyStr(s->js, global, "clipboardRead",
                      JS_NewCFunction(s->js, js_clipboard_read, "clipboardRead", 0));
    JS_SetPropertyStr(s->js, global, "clipboardReadImage",
                      JS_NewCFunction(s->js, js_clipboard_read_image, "clipboardReadImage", 0));
    JS_SetPropertyStr(s->js, global, "pushFocusRestorePoint",
                      JS_NewCFunction(s->js, js_push_focus_restore, "pushFocusRestorePoint", 0));
    JS_SetPropertyStr(s->js, global, "popFocusRestorePoint",
                      JS_NewCFunction(s->js, js_pop_focus_restore, "popFocusRestorePoint", 0));
    JS_SetPropertyStr(s->js, global, "setUiZoom",
                      JS_NewCFunction(s->js, js_set_ui_zoom, "setUiZoom", 1));
    JS_SetPropertyStr(s->js, global, "getUiZoom",
                      JS_NewCFunction(s->js, js_get_ui_zoom, "getUiZoom", 0));
    JS_SetPropertyStr(s->js, global, "focusElement",
                      JS_NewCFunction(s->js, js_focus_element, "focusElement", 1));
    JS_SetPropertyStr(s->js, global, "blurElement",
                      JS_NewCFunction(s->js, js_blur_element, "blurElement", 0));
    JS_SetPropertyStr(s->js, global, "scrollTo",
                      JS_NewCFunction(s->js, js_scroll_to, "scrollTo", 3));
    JS_SetPropertyStr(s->js, global, "scrollToBottom",
                      JS_NewCFunction(s->js, js_scroll_to_bottom, "scrollToBottom", 1));
    JS_SetPropertyStr(s->js, global, "scrollIntoView",
                      JS_NewCFunction(s->js, js_scroll_into_view, "scrollIntoView", 3));
    JS_SetPropertyStr(s->js, global, "measureElement",
                      JS_NewCFunction(s->js, js_measure_element, "measureElement", 1));
    JS_SetPropertyStr(s->js, global, "openUrl",
                      JS_NewCFunction(s->js, js_open_url, "openUrl", 1));
    JS_SetPropertyStr(s->js, global, "notifyDesktop",
                      JS_NewCFunction(s->js, js_notify_desktop, "notifyDesktop", 3));
    JS_SetPropertyStr(s->js, global, "openFileDialog",
                      JS_NewCFunction(s->js, js_open_file_dialog, "openFileDialog", 1));
    JS_SetPropertyStr(s->js, global, "openFolderDialog",
                      JS_NewCFunction(s->js, js_open_folder_dialog, "openFolderDialog", 1));
    JS_SetPropertyStr(s->js, global, "saveFileDialog",
                      JS_NewCFunction(s->js, js_save_file_dialog, "saveFileDialog", 1));
    JS_SetPropertyStr(s->js, global, "registerCommand",
                      JS_NewCFunction(s->js, js_register_command, "registerCommand", 1));
    JS_SetPropertyStr(s->js, global, "unregisterCommand",
                      JS_NewCFunction(s->js, js_unregister_command, "unregisterCommand", 1));
    JS_SetPropertyStr(s->js, global, "dispatchCommand",
                      JS_NewCFunction(s->js, js_dispatch_command, "dispatchCommand", 1));
    JS_SetPropertyStr(s->js, global, "pushCommandScope",
                      JS_NewCFunction(s->js, js_push_command_scope, "pushCommandScope", 1));
    JS_SetPropertyStr(s->js, global, "popCommandScope",
                      JS_NewCFunction(s->js, js_pop_command_scope, "popCommandScope", 0));
    JS_SetPropertyStr(s->js, global, "saveDockLayout",
                      JS_NewCFunction(s->js, js_save_dock_layout, "saveDockLayout", 1));
    JS_SetPropertyStr(s->js, global, "loadDockLayout",
                      JS_NewCFunction(s->js, js_load_dock_layout, "loadDockLayout", 2));
    JS_SetPropertyStr(s->js, global, "detachDockPane",
                      JS_NewCFunction(s->js, js_detach_dock_pane, "detachDockPane", 2));
    JS_SetPropertyStr(s->js, global, "encodeTerminalKey",
                      JS_NewCFunction(s->js, js_encode_terminal_key, "encodeTerminalKey", 3));
    JS_SetPropertyStr(s->js, global, "encodeTerminalMouseSgr",
                      JS_NewCFunction(s->js, js_encode_terminal_mouse_sgr, "encodeTerminalMouseSgr", 6));
    {
        const JSValue perf = JS_NewObject(s->js);
        JS_SetPropertyStr(s->js, perf, "now", JS_NewCFunction(s->js, js_perf_now, "now", 0));
        JS_SetPropertyStr(s->js, global, "performance", perf);
    }
    {
        const JSValue cry = JS_NewObject(s->js);
        JS_SetPropertyStr(s->js, cry, "randomUUID", JS_NewCFunction(s->js, js_crypto_random_uuid, "randomUUID", 0));
        JS_SetPropertyStr(s->js, cry, "getRandomValues", JS_NewCFunction(s->js, js_crypto_get_random_values, "getRandomValues", 1));
        JS_SetPropertyStr(s->js, global, "crypto", cry);
    }
    JS_SetPropertyStr(s->js, global, "btoa", JS_NewCFunction(s->js, js_btoa, "btoa", 1));
    JS_SetPropertyStr(s->js, global, "atob", JS_NewCFunction(s->js, js_atob, "atob", 1));
    {
        const JSValue ls = JS_NewObject(s->js);
        JS_SetPropertyStr(s->js, ls, "getItem", JS_NewCFunction(s->js, js_ls_get_item, "getItem", 1));
        JS_SetPropertyStr(s->js, ls, "setItem", JS_NewCFunction(s->js, js_ls_set_item, "setItem", 2));
        JS_SetPropertyStr(s->js, ls, "removeItem", JS_NewCFunction(s->js, js_ls_remove_item, "removeItem", 1));
        JS_SetPropertyStr(s->js, ls, "clear", JS_NewCFunction(s->js, js_ls_clear, "clear", 0));
        JS_SetPropertyStr(s->js, ls, "key", JS_NewCFunction(s->js, js_ls_key, "key", 1));
        const JSAtom len_atom = JS_NewAtom(s->js, "length");
        const JSValue len_get = JS_NewCFunction(s->js, js_ls_length, "get length", 0);
        JS_DefinePropertyGetSet(s->js, ls, len_atom, len_get, JS_UNDEFINED, JS_PROP_CONFIGURABLE);
        JS_FreeAtom(s->js, len_atom);
        JS_SetPropertyStr(s->js, global, "localStorage", ls);
    }
    JS_SetPropertyStr(s->js, global, "Atomics", JS_UNDEFINED);
    JS_SetPropertyStr(s->js, global, "SharedArrayBuffer", JS_UNDEFINED);
}

// ============================================================================
// Public C ABI Host Bindings, Async Actions, Action Policies & .d.ts Export
// ============================================================================

extern "C" {
INLAY_API bool inlay_surface_bind_action(InlaySurface* s, EtchStr name, InlayActionFn fn, void* user) {
    if (!s || ext(s)->validating_candidate || !name.chars || !name.length || name.length >= 64u || !fn ||
        std::memchr(name.chars, 0, name.length)) {
        return false;
    }
    for (uint32_t i = 0u; i < s->action_count; ++i) {
        if (inlay_ui_equal(name, s->actions[i].name)) {
            s->actions[i].callback = fn;
            s->actions[i].user = user;
            return true;
        }
    }
    if (!inlay_grow_pod(s->actions, s->action_cap, s->action_count + 1u, 16u, 512u)) return false;
    auto& a = s->actions[s->action_count++];
    std::memcpy(a.name, name.chars, name.length);
    a.name[name.length] = '\0';
    a.callback = fn;
    a.user = user;
    return true;
}

INLAY_API bool inlay_surface_allow_async_action(InlaySurface* s, EtchStr name) {
    if (!s || s->running || s->drawing || !name.chars || !name.length ||
        name.length >= sizeof(AsyncActionName::value) || std::memchr(name.chars, 0, name.length)) return false;
    auto* storage = ext(s);
    if (storage->async_actions_closed) return false;
    for (uint32_t i = 0u; i < storage->async_action_name_count; ++i) {
        if (inlay_ui_equal(name, storage->async_action_names[i].value)) return true;
    }
    if (!inlay_grow_pod(storage->async_action_names, storage->async_action_name_cap,
                        storage->async_action_name_count + 1u, 8u, kAsyncActionHardCap)) return false;
    auto& allowed = storage->async_action_names[storage->async_action_name_count++];
    std::memcpy(allowed.value, name.chars, name.length);
    allowed.value[name.length] = '\0';
    return true;
}

INLAY_API InlayAsyncActionEvent inlay_surface_poll_async_action(InlaySurface* s) {
    InlayAsyncActionEvent event = {sizeof(InlayAsyncActionEvent), INLAY_ASYNC_ACTION_NONE, 0u, {}, {}};
    if (!s || s->running || s->drawing || !ext(s)->async_actions) return event;
    auto* storage = ext(s);
    AsyncActionSlot* next = nullptr;
    for (uint32_t i = 0u; i < storage->async_action_cap; ++i) {
        auto& slot = storage->async_actions[i];
        if ((slot.phase == AsyncActionPhase::Queued || slot.phase == AsyncActionPhase::Cancelled) &&
            (!next || slot.id < next->id)) next = &slot;
    }
    if (!next) return event;
    event.request_id = next->id;
    if (next->phase == AsyncActionPhase::Cancelled) {
        event.kind = INLAY_ASYNC_ACTION_CANCEL;
        *next = {};
    } else {
        event.kind = INLAY_ASYNC_ACTION_START;
        const char* name = storage->async_action_names[next->name_index].value;
        event.name = {name, static_cast<uint32_t>(std::strlen(name)), true};
        event.payload_json = {next->payload, next->payload_length, false};
        next->phase = AsyncActionPhase::Started;
    }
    return event;
}

INLAY_API bool inlay_surface_complete_async_action(InlaySurface* s, uint32_t id, bool success, EtchStr json) {
    if (!s || !s->loaded || s->stats.has_error || s->running || s->drawing ||
        !id || !json.chars || !json.length || json.length > kAsyncPayloadLimit) return false;
    auto* slot = inlay_ui_find_async_action(s, id);
    if (!slot || slot->phase != AsyncActionPhase::Started) return false;
    const JSValue result = inlay_ui_parse_json(s, json, static_cast<uint32_t>(kAsyncPayloadLimit));
    if (JS_IsException(result)) {
        JS_FreeValue(s->js, JS_GetException(s->js));
        return false;
    }
    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(s);
    const JSValue done = settle_async_action(s, *slot, result, success, false);
    bool ok = !JS_IsException(done);
    JS_FreeValue(s->js, done);
    JS_FreeValue(s->js, result);
    if (ok) ok = inlay_ui_rebuild(s, false);
    ok = inlay_ui_finish_tick_ex(s, start, true) && ok;
    etch_request_redraw(s->etch);
    return ok;
}

INLAY_API void inlay_surface_close_async_actions(InlaySurface* s) {
    if (!s || s->running || s->drawing) return;
    ext(s)->async_actions_closed = true;
    inlay_ui_retire_async_actions(s);
}

INLAY_API bool inlay_surface_bind_slot_ex(InlaySurface* s, EtchStr name, InlaySlotRenderFn fn,
                                          InlaySlotMeasureFn measure_fn, EtchA11yRole a11y_role,
                                          EtchStr a11y_label, void* user) {
    if (!s || ext(s)->validating_candidate || !name.chars || !name.length || name.length >= 64u || !fn ||
        std::memchr(name.chars, 0, name.length)) {
        return false;
    }
    if (a11y_label.length > 0u && (!a11y_label.chars || std::memchr(a11y_label.chars, 0, a11y_label.length))) {
        return false;
    }
    SlotBinding* slot = nullptr;
    for (uint32_t i = 0u; i < s->slot_count; ++i) {
        if (inlay_ui_equal(name, s->slots[i].name)) {
            slot = &s->slots[i];
            break;
        }
    }
    if (!slot) {
        if (!inlay_grow_pod(s->slots, s->slot_cap, s->slot_count + 1u, kSlotInitCap, kSlotHardCap)) return false;
        slot = &s->slots[s->slot_count++];
        *slot = {};
        std::memcpy(slot->name, name.chars, name.length);
        slot->name[name.length] = '\0';
    }
    slot->callback = fn;
    slot->measure_callback = measure_fn;
    slot->a11y_role = a11y_role;
    slot->a11y_label[0] = '\0';
    if (a11y_label.length > 0u) {
        const uint32_t copy_n = a11y_label.length < (sizeof(slot->a11y_label) - 1u)
            ? a11y_label.length
            : uint32_t(sizeof(slot->a11y_label) - 1u);
        std::memcpy(slot->a11y_label, a11y_label.chars, copy_n);
        slot->a11y_label[copy_n] = '\0';
    }
    slot->user = user;
    etch_request_redraw(s->etch);
    return true;
}

INLAY_API bool inlay_surface_bind_slot(InlaySurface* s, EtchStr name, InlaySlotRenderFn fn, void* user) {
    return inlay_surface_bind_slot_ex(s, name, fn, nullptr, ETCH_A11Y_NONE, {}, user);
}

INLAY_API bool inlay_surface_set_action_policy(InlaySurface* s, EtchStr name, const InlayActionPolicy* policy_in) {
    if (!s || ext(s)->validating_candidate || !name.chars || !name.length || name.length >= sizeof(ActionPolicyEntry::name) ||
        std::memchr(name.chars, 0, name.length)) {
        return false;
    }
    auto* storage = ext(s);
    uint32_t found = storage->action_policy_count;
    for (uint32_t i = 0u; i < storage->action_policy_count; ++i) {
        if (inlay_ui_equal(name, storage->action_policies[i].name)) {
            found = i;
            break;
        }
    }
    if (!policy_in) {
        if (found < storage->action_policy_count) {
            storage->action_policies[found] = storage->action_policies[--storage->action_policy_count];
        }
        return true;
    }
    InlayActionPolicy policy = inlay_action_policy_default();
    if (!inlay_read_abi_struct(policy_in, &policy)) return false;
    if (policy.required_keys_csv.length > 0u &&
        (!policy.required_keys_csv.chars ||
         policy.required_keys_csv.length >= sizeof(ActionPolicyEntry::required_keys_csv) ||
         std::memchr(policy.required_keys_csv.chars, 0, policy.required_keys_csv.length))) {
        return false;
    }
    if (found == storage->action_policy_count) {
        if (!inlay_grow_pod(storage->action_policies, storage->action_policy_cap,
                            storage->action_policy_count + 1u, 8u, 128u)) {
            return false;
        }
        ++storage->action_policy_count;
    }
    auto& dst = storage->action_policies[found];
    dst = {};
    std::memcpy(dst.name, name.chars, name.length);
    dst.name[name.length] = '\0';
    dst.permission = policy.permission;
    dst.require_approval = policy.require_approval;
    if (policy.required_keys_csv.length > 0u) {
        std::memcpy(dst.required_keys_csv, policy.required_keys_csv.chars, policy.required_keys_csv.length);
        dst.required_keys_csv[policy.required_keys_csv.length] = '\0';
    }
    return true;
}

INLAY_API void inlay_surface_set_action_audit_hook(InlaySurface* s, InlayActionAuditFn fn, void* user_data) {
    if (!s) return;
    ext(s)->audit_fn = fn;
    ext(s)->audit_user = user_data;
}

static bool bind_content(InlaySurface* s, EtchStr name, InlayUiKind kind, void* resource) {
    if (!s || s->running || s->drawing || !name.chars || !name.length ||
        name.length >= sizeof(ContentBinding::name) || std::memchr(name.chars, 0, name.length)) return false;
    const uint32_t i = inlay_ui_content_index(s, kind, name);
    if (i < s->content_count) {
        if (resource) s->content[i].resource = resource;
        else s->content[i] = s->content[--s->content_count];
    } else {
        if (!resource) return true;
        if (!inlay_grow_pod(s->content, s->content_cap, i + 1u, 4u, 64u)) return false;
        auto& binding = s->content[s->content_count++];
        std::memcpy(binding.name, name.chars, name.length);
        binding.name[name.length] = '\0';
        binding.kind = kind;
        binding.resource = resource;
    }
    etch_request_redraw(s->etch);
    return true;
}

INLAY_API bool inlay_surface_bind_model(InlaySurface* s, EtchStr name, InlayModel* model) {
    const bool ok = bind_content(s, name, INLAY_UI_VIRTUAL_LIST, model);
    if (ok) inlay_ui_model_bind_context_if_unset(model, s->etch);
    return ok;
}


INLAY_API uint32_t inlay_surface_export_dts(const InlaySurface* s, char* out_buf, uint32_t cap) {
    if (!s) {
        if (out_buf && cap > 0u) out_buf[0] = '\0';
        return 0u;
    }
    struct DtsWriter {
        char* buf;
        uint32_t cap;
        uint32_t len;
        void put_raw(const char* p, uint32_t n) noexcept {
            if (buf && cap > 1u && len < cap - 1u) {
                const uint32_t avail = (cap - 1u) - len;
                const uint32_t take = n < avail ? n : avail;
                std::memcpy(buf + len, p, take);
            }
            len += n;
        }
        void put(const char* lit) noexcept {
            put_raw(lit, static_cast<uint32_t>(std::strlen(lit)));
        }
        void put_ts_str(const char* str) noexcept {
            put_raw("'", 1u);
            for (const char* p = str; *p; ++p) {
                const char c = *p;
                if (c == '\'' || c == '\\') {
                    put_raw("\\", 1u);
                    put_raw(&c, 1u);
                } else if (c == '\n') {
                    put_raw("\\n", 2u);
                } else if (c == '\r') {
                    put_raw("\\r", 2u);
                } else {
                    put_raw(&c, 1u);
                }
            }
            put_raw("'", 1u);
        }
    };

    DtsWriter w = {out_buf, cap, 0u};
    const auto* storage = ext(s);
    w.put("// Auto-generated Inlay surface declarations\n");

    auto emit_content_union = [&](const char* type_name, InlayUiKind kind) noexcept {
        w.put("export type ");
        w.put(type_name);
        w.put(" = ");
        bool any = false;
        for (uint32_t i = 0u; i < s->content_count; ++i) {
            if (s->content[i].kind != kind) continue;
            if (any) w.put(" | ");
            w.put_ts_str(s->content[i].name);
            any = true;
        }
        if (!any) w.put("never");
        w.put(";\n");
    };

    w.put("export type ActionName = ");
    if (s->action_count == 0u) {
        w.put("never");
    } else {
        for (uint32_t i = 0u; i < s->action_count; ++i) {
            if (i > 0u) w.put(" | ");
            w.put_ts_str(s->actions[i].name);
        }
    }
    w.put(";\n");

    w.put("export type AsyncActionName = ");
    if (storage->async_action_name_count == 0u) {
        w.put("never");
    } else {
        for (uint32_t i = 0u; i < storage->async_action_name_count; ++i) {
            if (i > 0u) w.put(" | ");
            w.put_ts_str(storage->async_action_names[i].value);
        }
    }
    w.put(";\n");

    w.put("export type SlotName = ");
    if (s->slot_count == 0u) {
        w.put("never");
    } else {
        for (uint32_t i = 0u; i < s->slot_count; ++i) {
            if (i > 0u) w.put(" | ");
            w.put_ts_str(s->slots[i].name);
        }
    }
    w.put(";\n");

    emit_content_union("DocumentName", INLAY_UI_DOC);
    emit_content_union("BufferName", INLAY_UI_CODE_EDITOR);
    emit_content_union("ModelName", INLAY_UI_VIRTUAL_LIST);
    emit_content_union("PortalName", INLAY_UI_PORTAL);
    w.put("export type TerminalName = ");
    if (s->terminal_count == 0u) {
        w.put("never");
    } else {
        for (uint32_t i = 0u; i < s->terminal_count; ++i) {
            if (i > 0u) w.put(" | ");
            w.put_ts_str(s->terminals[i].name);
        }
    }
    w.put(";\n");

    w.put(
        "\n"
        "export type IconName = 'chevron-down'|'chevron-up'|'chevron-left'|'chevron-right'|'chevrons-up-down'|'arrow-left'|'arrow-right'|'arrow-up'|'arrow-down'|'arrow-up-right'|'external-link'|'panel-left'|'panel-right'|'layout-grid'|'sidebar'|'home'|'menu'|'search'|'plus'|'minus'|'x'|'check'|'copy'|'clipboard'|'edit'|'trash'|'refresh-cw'|'download'|'upload'|'send'|'paperclip'|'sliders-horizontal'|'filter'|'more-horizontal'|'more-vertical'|'command'|'sparkles'|'play'|'pause'|'square'|'crosshair'|'undo'|'info'|'alert-circle'|'alert-triangle'|'check-circle'|'circle-dot'|'clock'|'calendar'|'sun'|'moon'|'eye'|'eye-off'|'lock'|'unlock'|'user'|'users'|'bell'|'star'|'heart'|'folder'|'file-text'|'code'|'terminal'|'settings'|'globe'|'zap'|'layers'|'inbox'|'tag'|(string & {});\n"
        "export type InlayNode = { tag: string; props: Record<string, unknown>; children: unknown[] } | string | number | boolean | null | undefined | InlayNode[];\n"
        "type Ev<T = unknown> = ActionName | ((v: T, state: unknown) => void);\n"
        "type _S = string; type _N0 = number; type _B = boolean; type _SN = string|number; type _Side = 'top'|'bottom'|'left'|'right';\n"
        "type _Al = 'left'|'right'|'top'|'bottom'|'start'|'center'|'end'|'stretch'|'baseline';\n"
        "type _Jst = 'start'|'center'|'end'|'between'|'around'|'evenly'|'space-between'|'space-around'|'space-evenly';\n"
        "type _Ch = _S|{value?:_S;label?:_S;disabled?:_B};\n"
        "export interface CommonProps {\n"
        "  id?:_S;key?:_SN;cls?:_S;className?:_S;children?:InlayNode;text?:_S;label?:_S;title?:_S;\n"
        "  width?:_SN;height?:_SN;minWidth?:_N0;maxWidth?:_N0;minHeight?:_N0;maxHeight?:_N0;flexGrow?:_N0;flexShrink?:_N0;\n"
        "  gap?:_N0;padding?:_N0|[_N0,_N0]|[_N0,_N0,_N0,_N0];paddingX?:_N0;paddingY?:_N0;margin?:_N0;axis?:'row'|'col'|'column'|'horizontal'|'vertical';\n"
        "  justify?:_Jst;align?:_Al;alignItems?:_Al;alignSelf?:'auto'|'start'|'center'|'end'|'stretch'|'baseline';wrap?:_B;clip?:_B;clipChildren?:_B;\n"
        "  position?:'relative'|'absolute'|'fixed'|'sticky'|'static'|'flow';scrollWithParent?: boolean;selectionGroup?: boolean|string|number;\n"
        "  inset?:_N0;top?:_N0;right?:_N0;bottom?:_N0;left?:_N0;zIndex?:_N0;\n"
        "  heroId?:_SN;animateLayout?: boolean;animateChildren?: boolean;group?:_B|_S;gridCols?:_SN;gridRows?:_SN;colSpan?:_N0;rowSpan?:_N0;\n"
        "  bg?:_S;background?:_S;hoverBg?:_S;activeBg?:_S;pressBg?:_S;color?:_S;borderColor?:_S;borderWidth?:_N0;focusRingColor?:_S;\n"
        "  radius?:_N0|[_N0,_N0,_N0,_N0];cornerRadius?:_N0;shadow?:_S|_B;opacity?:_N0;\n"
        "  fontSize?:_N0;fontWeight?:_SN;fontFamily?: string;lineHeight?:_N0;letterSpacing?:_N0;ellipsis?:_B;selectable?:_B;cursor?:_S;\n"
        "  transition?:_S;scale?:_N0;rotate?:_N0;translateX?:_N0;translateY?:_N0;disabled?:_B;stopPropagation?:_B;focusable?:_B;\n"
        "  draggable?:_B;dragKind?:_S;dragLabel?:_S;dragData?:unknown;dropAccept?:_S;globalKeys?:_B;consumeKeys?:_B;\n"
        "  onClick?:ActionName|((s:unknown)=>void);onDoubleClick?:Ev<null>;onRightClick?:Ev<null>;onContextMenu?:Ev<null>;onLongPress?:Ev<null>;onHover?:Ev<_B>;onFocus?:Ev<_B>;\n"
        "  onDrop?:Ev<{kindHash:_N0;label:_S;data:_S}>;onFileDrop?:Ev<{files:_S[];texts:_S[]}>;onDragHover?:Ev<_B>;\n"
        "  onKeyDown?:Ev<{key:_S;keyCode:_N0;ctrl:_B;shift:_B;alt:_B;meta:_B;repeat:_B}>;onTextInput?:Ev<_S>;\n"
        "  dir?:'ltr'|'rtl'|'auto';ariaLabel?: string;'aria-label'?:_S;ariaDescribedBy?:_S;'aria-describedby'?:_S;ariaDescription?:_S;'aria-description'?:_S;role?:_S;\n"
        "}\n"
        "export interface ButtonProps extends CommonProps { variant?:'default'|'primary'|'ghost'|'danger';type?:'button'|'submit';icon?:IconName;iconId?:_N0; }\n"
        "export interface ToggleProps extends CommonProps { checked?:_B;defaultChecked?:_B;name?:_S;required?:_B;size?:'sm'|'md'|'lg';onColor?:_S;offColor?:_S;thumbColor?:_S;trackWidth?:_N0;trackHeight?:_N0;trackRadius?:_N0;thumbRadius?:_N0;thumbPadding?:_N0;onChange?:Ev<_B>;action?:ActionName; }\n"
        "export interface CheckboxProps extends CommonProps { checked?:_B;defaultChecked?:_B;indeterminate?:_B;name?:_S;required?:_B;onChange?:Ev<_B>;action?:ActionName; }\n"
        "export interface ProgressProps extends CommonProps { value?:_N0;min?:_N0;max?:_N0;trackColor?:_S;animated?:_B;indeterminate?:_B;showPercent?:_B;variant?:'bar'|'ring'|'circular';thickness?:_N0; }\n"
        "export interface SliderProps extends CommonProps { value?:_N0;defaultValue?:_N0;min?:_N0;max?:_N0;step?:_N0;trackColor?:_S;name?:_S;required?:_B;onChange?:Ev<_N0>;action?:ActionName; }\n"
        "export interface BadgeProps extends CommonProps { variant?:'default'|'secondary'|'accent'|'primary'|'success'|'warning'|'warn'|'danger'|'error'|'info'|'outline';dot?:_B; }\n"
        "export interface ImageProps extends CommonProps { src?:_S;alt?:_S;spriteId?:_N0;iconId?:_N0;secondaryColor?:_S;fit?:'contain'|'cover'|'fill'; }\n"
        "export interface PopoverProps extends CommonProps { open?:_B;onClose?:Ev<_B>; }\n"
        "export interface TooltipProps extends CommonProps { tip?:_S; }\n"
        "export interface SplitProps extends CommonProps { ratio?:_N0;minRatio?:_N0;maxRatio?:_N0;dividerSize?:_N0;onChange?:Ev<_N0>;onRatioChange?:Ev<_N0>; }\n"
        "export interface ScrollProps extends CommonProps { scrollX?:_B;scrollY?:_B; }\n"
        "export interface MenuProps extends CommonProps { open?:_B;items?:(_S|{value?:_S;label?:_S;shortcut?:_S;disabled?:_B;danger?:_B;separator?:_B})[];onSelect?:Ev<{index:_N0;value:_S;label:_S}>;onClose?:Ev<_B>; }\n"
        "export interface ToastProps extends CommonProps { open?:_B;description?:_S;actionLabel?:_S;variant?:'info'|'success'|'warning'|'danger';position?:'bottom-right'|'bottom-left'|'bottom-center'|'top-right'|'top-left'|'top-center';dismissible?:_B;durationMs?:_N0;onAction?:Ev<null>;onDismiss?:Ev<_B>; }\n"
        "export interface AccordionProps extends CommonProps { open?:_B;defaultOpen?:_B;onToggle?:Ev<_B>; }\n"
        "export interface SkeletonProps extends CommonProps { shape?:'rect'|'circle'|'text';animated?:_B;lines?:_N0; }\n"
        "export interface RadioGroupProps extends CommonProps { items?:_Ch[];value?:_SN;defaultValue?:_SN;orientation?:'vertical'|'horizontal';name?:_S;required?:_B;onChange?:Ev<any>; }\n"
        "export interface ToggleGroupProps extends CommonProps { items?:_Ch[];value?:_SN|_S[];multiple?:_B;onChange?:Ev<any>; }\n"
        "export interface ColorPickerProps extends CommonProps { value?:_S;defaultValue?:_S;presets?:_S[];swatches?:_S[];onChange?:Ev<_S>; }\n"
        "export interface HoverCardProps extends CommonProps { openDelayMs?:_N0;closeDelayMs?:_N0; }\n"
        "export interface DockSpaceProps extends CommonProps { tabBarHeight?:_N0;dividerSize?:_N0;layoutJson?:_S;onActiveChange?:Ev<_S>;onLayoutChange?:Ev<_S>;onTearOff?:Ev<_S>; }\n"
        "export interface DockPaneProps extends CommonProps { paneId?:_SN;closable?:_B;pinned?:_B;dirty?:_B;splitSecond?:_B;badgeColor?:_S;iconId?:_N0;onClose?:Ev<_S>; }\n"
        "export interface MathProps extends CommonProps { tex?:_S;display?:_B; }\n"
        "export interface DiagramProps extends CommonProps { source?:_S; }\n"
        "export interface TreeItemProps extends CommonProps { open?:_B;defaultOpen?:_B;expanded?:_B;selected?:_B;icon?:IconName;onToggle?:Ev<_B>; }\n"
        "export interface IconProps extends CommonProps { name?:IconName;iconId?:_N0;path?:_S;d?:_S;viewBox?:_S|[_N0,_N0,_N0,_N0];strokeWidth?:_N0;filled?:_B;size?:_N0;secondaryColor?:_S; }\n"
        "export interface SvgProps extends IconProps {}\n"
        "export interface KbdProps extends CommonProps {}\n"
        "export interface PresenceProps extends CommonProps { open?:_B;show?:_B;mounted?:_B;exitScale?:_N0;exitY?:_N0; }\n"
        "export interface TabsProps extends CommonProps { variant?:'pill'|'underline';value?:_SN;active?:_SN;selected?:_SN;items?:_Ch[];onChange?:Ev<any>; }\n"
        "export interface TabProps extends CommonProps { value?:_SN;icon?:IconName;iconId?:_N0;badge?:_SN; }\n"
        "export interface SelectProps extends CommonProps { value?:_SN;defaultValue?:_SN;selected?:_SN;placeholder?:_S;open?:_B;searchable?:_B;name?:_S;required?:_B;items?:_S[];onChange?:Ev<any>;onOpenChange?:Ev<_B>; }\n"
        "export interface OptionProps extends CommonProps { value?:_SN; }\n"
        "export interface MenuItemProps extends CommonProps { value?:_S;shortcut?:_S;icon?:IconName;iconId?:_N0;checked?:_B;danger?:_B;destructive?:_B;onSelect?:Ev<{index:_N0;value:_S;label:_S}>; }\n"
        "export interface TableProps extends CommonProps { columns?:(_S|{key?:_S;title?:_S;label?:_S;width?:_N0;minWidth?:_N0;maxWidth?:_N0;align?:'left'|'center'|'right';numeric?:_B;sortable?:_B;resizable?:_B})[];rows?:unknown[];headerHeight?:_N0;rowHeight?:_N0;cellPaddingX?:_N0;selectedRow?:_N0;stickyHeader?:_B;striped?:_B;onRowClick?:Ev<{row:_N0}>; }\n"
        "export interface TableRowProps extends CommonProps { selected?:_B; }\n"
        "export interface TableCellProps extends CommonProps { align?:'left'|'center'|'right';numeric?:_B; }\n"
        "export interface ModalProps extends CommonProps { open?:_B;headless?:_B;bare?:_B;onClose?:Ev<_B>; }\n"
        "export interface AvatarProps extends CommonProps { name?:_S;initials?:_S;src?:_S;spriteId?:_N0;size?:_N0|'xs'|'sm'|'md'|'lg'|'xl'|'2xl';shape?:'circle'|'squircle'|'rounded';status?:'online'|'busy'|'away'|'offline'|'none';statusColor?:_S;ring?:_B;ringColor?:_S; }\n"
        "export interface SpanProps extends CommonProps { bold?:_B;italic?:_B;underline?:_B;strikethrough?:_B;code?:_B; }\n"
        "export interface LinkProps extends SpanProps { href?:_S;onClick?:Ev<_S|null>; }\n"
        "export interface FormProps extends CommonProps { resetKey?:_S;onSubmit?:Ev<Record<_S,_S|_B|_N0>>;onInvalid?:Ev<_S[]>; }\n"
        "export type InputKind = 'text'|'email'|'number'|'phone'|'tel'|'url'|'search'|'password';\n"
        "export interface InputProps extends CommonProps {\n"
        "  type?:InputKind;inputKind?: InputKind;capitalization?:'none'|'sentences'|'words'|'letters';autocorrect?:_B;hideTouchHandles?:_B;\n"
        "  name?:_S;value?:_S;defaultValue?:_S;placeholder?:_S;pattern?:_S;variant?:'default'|'bare'|'unstyled'|'ghost';bare?:_B;\n"
        "  leadingIcon?:IconName|_N0;trailingIcon?:IconName|_N0;required?:_B;minLength?:_N0;maxLength?:_N0;error?:_S;\n"
        "  password?:_B;multiline?:_B;autoGrow?: boolean;minHeight?:_N0;maxHeight?:_N0;readOnly?:_B;submitOnEnter?:_B;\n"
        "  highlights?:{offset:_N0;length:_N0;color?:_S;bg?:_S;borderColor?:_S;radius?:_N0;atomic?:_B}[];ghostText?:_S;ghostColor?:_S;acceptGhostOnTab?:_B;\n"
        "  onAcceptGhost?:Ev<_S>;onPasteImage?:Ev<_B>;onCaret?:Ev<{cursor:_N0;x:_N0;y:_N0;w:_N0;h:_N0}>;onChange?:Ev<_S>;onSubmit?:Ev<_S>;\n"
        "}\n"
        "export interface SlotProps extends CommonProps { name:SlotName;props?:unknown; }\n"
        "export interface PortalProps extends CommonProps {\n"
        "  name:PortalName;url?:_S;html?:_S;zoom?:_N0;findQuery?:_S;findMatchCase?:_B;findForward?:_B;navAction?:_S;evalScript?:_S;initScript?:_S;postMessage?:_S;\n"
        "  onStateChange?:Ev<{loading:_B;canGoBack:_B;canGoForward:_B;zoom:_N0;title:_S;url:_S;faviconUrl:_S;find:{active:_B;activeMatch:_N0;totalMatches:_N0}}>;\n"
        "  onMessage?:Ev<unknown>;onNavigate?:Ev<{url:_S}>;\n"
        "}\n"
        "export interface DocProps extends CommonProps {\n"
        "  document?:DocumentName;markdown?:_S;streamingRepair?:_B;findQuery?:_S;autoHeight?:_B;blockPadding?:_N0;blockGap?:_N0;\n"
        "  onLinkClick?:Ev<{url:_S;text:_S;kind:_S}>;onSelectionChange?:Ev<{active:_B;text:_S;markdown:_S;rect:{x:_N0;y:_N0;w:_N0;h:_N0}}>;\n"
        "  onFindResult?:Ev<{count:_N0;activeIndex:_N0}>;onTaskToggle?:Ev<{blockIndex:_N0;checked:_B}>;onDiagramNodeClick?:Ev<{nodeId:_S;blockIndex:_N0}>;\n"
        "}\n"
        "export interface TerminalProps extends CommonProps {\n"
        "  buffer?:TerminalName;ansi?:_S;autoFit?:_B;focusable?:_B;interactiveSelection?:_B;palette?:_S[];captureInput?:_B;bracketedPaste?:_B;mouseReporting?:_B;appCursor?:_B;\n"
        "  searchMatches?:{row:_N0;startCol:_N0;endCol:_N0;active?:_B}[];cursorShape?:'underline'|'block'|'bar'|'hollow';cursorVisible?:_B;\n"
        "  onCellClick?:Ev<{col:_N0;row:_N0;right:_B}>;onLinkClick?:Ev<{hyperlinkId:_N0;col:_N0;row:_N0}>;onResize?:Ev<{cols:_N0;rows:_N0}>;\n"
        "  onSelectionChange?:Ev<{hasSelection:_B;startCol:_N0;startRow:_N0;endCol:_N0;endRow:_N0}>;onWheel?:Ev<{deltaY:_N0}>;\n"
        "  onInput?:Ev<{text:_S;keyCode:_N0;mods:_N0;repeat:_B;vt:_S}>;onPaste?:Ev<{text:_S}>;onMouse?:Ev<{button:_N0;col:_N0;row:_N0;down:_B;released:_B;moved:_B;sgr:_S}>;\n"
        "}\n"
        "export interface CodeEditorProps extends CommonProps {\n"
        "  buffer:BufferName;language?:_S;highlightBrackets?:_B;showIndentGuides?:_B;showDiagnosticTooltips?:_B;readOnly?:_B;wordWrap?:_B;autoHeight?:_B;\n"
        "  showOverviewRuler?:_B;showMinimap?: boolean;minimap?:_B;showLineNumbers?:_B;lineNumbers?:_B;fontSize?:_N0;stickyHeader?:_S;ghostText?:_S;inlineCompletion?:_S;\n"
        "  searchQuery?:_S;searchCaseSensitive?:_B;scrollX?:_N0;scrollY?:_N0;\n"
        "  inlayHints?:{line:_N0;col?:_N0;colByte?:_N0;text:_S;color?:_S;bg?:_S;borderColor?:_S;radius?:_N0}[];\n"
        "  inlineHighlights?:{line:_N0;startCol:_N0;endCol:_N0;bg?:_S;borderColor?:_S;radius?:_N0}[];\n"
        "  overviewMarkers?:{line:_N0;color?:_S;lane?:_N0}[];lineDecorations?:{line:_N0;rowBg?:_S;gutterBar?:_S;gutterTag?:_S;gutterTagColor?:_S}[];\n"
        "  folds?:{start?:_N0;end?:_N0;startLine?:_N0;endLine?:_N0;collapsed?:_B}[];viewZones?:{id:_N0;afterLine:_N0;height:_N0;aboveLine?:_B;fillColor?:_S}[];\n"
        "  onScroll?:Ev<{x:_N0;y:_N0}>;onCursorChange?:Ev<{cursorByte:_N0;anchorByte:_N0;line:_N0;col:_N0;cursorCount:_N0}>;\n"
        "  onCompletionAccept?:Ev<_S>;onCompletionDismiss?:Ev<_B>;onGutterClick?:Ev<{line:_N0}>;onGutterRange?:Ev<{startLine:_N0;endLine:_N0;dragging:_B}>;\n"
        "}\n"
        "export interface DiffViewProps extends CommonProps {\n"
        "  oldText:_S;newText:_S;language?:_S;filePath?:_S;mode?:'split'|'unified';contextLines?:_N0;collapseUnchanged?:_B;wordDiff?:_B;showOverviewRuler?:_B;showLineNumbers?:_B;editable?:_B;\n"
        "  hunkActions?:{id:_S;label:_S}[];annotations?:{line:_N0;side?:'old'|'new';height?:_N0;author?:_S;body:_S;color?:_S}[];\n"
        "  onGutterClick?:Ev<{line:_N0;side:_S;origLine:_N0}>;onGutterRange?:Ev<{startLine:_N0;endLine:_N0;dragging:_B;side:_S}>;\n"
        "  onChange?:Ev<_S>;onHunkAction?:Ev<{hunkIndex:_N0;actionId:_S;oldStart:_N0;oldCount:_N0;newStart:_N0;newCount:_N0}>;\n"
        "}\n"
        "export interface VirtualListProps extends CommonProps { model?:ModelName;count?:_N0;itemHeight?:_N0;estimatedItemHeight?: number;variableHeight?: boolean;rowGap?:_N0;overscan?:_N0;stickToBottom?:_B;showScrollbar?:_B;items?:unknown[];renderItem?:(i:_N0)=>InlayNode;onRange?:Ev<{first:_N0;end:_N0}>; }\n"
        "export interface TreeProps extends CommonProps { model?:ModelName;showIndentGuide?:_B;rowHeight?:_N0;indent?:_N0; }\n");

    w.put(
        "\n"
        "type _FileDlgOpts = {defaultLocation?:_S;multiple?:_B;filters?:{name:_S;pattern:_S}[]};\n"
        "type _FileDlgRes = Promise<{cancelled:_B;error:_B;selectedFilter?:_N0;paths:_S[]}>;\n"
        "type _CmdDesc = {id:_SN;title?:_S;name?:_S;category?:_S;shortcut?:_S;chord?:_S;enabled?:_B;allowWhenTyping?:_B;scope?:_SN};\n"
        "type _ElemRect = {x:_N0;y:_N0;w:_N0;h:_N0;visible:_B;visibleX:_N0;visibleY:_N0;visibleW:_N0;visibleH:_N0;opacity:_N0}|null;\n"
        "type _ConsoleApi = {debug(...a:unknown[]):void;log(...a:unknown[]):void;info(...a:unknown[]):void;warn(...a:unknown[]):void;error(...a:unknown[]):void};\n"
        "type _StorageApi = {readonly length:_N0;getItem(k:_S):_S|null;setItem(k:_S,v:_S):void;removeItem(k:_S):void;clear():void;key(i:_N0):_S|null};\n"
        "export interface Context<T> {defaultValue:T;Provider:(p:{value:T;render?:(v:T)=>_N;children?:((v:T)=>_N)|_N})=>_N;}\n"
        "declare function action(name:ActionName,payload?:unknown):_B;\n"
        "declare function request<T=unknown>(name:AsyncActionName,payload?:unknown):Promise<T>&{cancel():_B};\n"
        "declare function fuzzyMatch(p:_S,c:_S):{matched:_B;score:_N0;positions:_N0[]};\n"
        "declare function setUiZoom(z:_N0):_N0;\n"
        "declare function __jsx(t:unknown,p:Record<_S,unknown>|null,...c:unknown[]):_N;\n"
        "declare function __frag(p?:{children?:unknown},...c:unknown[]):_N[];\n"
        "declare const state:Record<_S,any>;\n"
        "declare class TextEncoder {readonly encoding:_S;encode(i?:_S):Uint8Array;encodeInto(s:_S,d:Uint8Array):{read:_N0;written:_N0};}\n"
        "declare class TextDecoder {readonly encoding:_S;constructor(l?:_S);decode(i?:ArrayBuffer|ArrayBufferView):_S;}\n"
        "declare class URLSearchParams implements Iterable<[_S,_S]> {readonly size:_N0;constructor(i?:_S|_S[][]|Record<_S,_S>|URLSearchParams);append(n:_S,v:_S):void;delete(n:_S):void;get(n:_S):_S|null;getAll(n:_S):_S[];has(n:_S):_B;set(n:_S,v:_S):void;sort():void;entries():IterableIterator<[_S,_S]>;keys():IterableIterator<_S>;values():IterableIterator<_S>;forEach(cb:(v:_S,k:_S,p:URLSearchParams)=>void):void;[Symbol.iterator]():IterableIterator<[_S,_S]>;toString():_S;}\n"
        "declare class URL {protocol:_S;username:_S;password:_S;hostname:_S;port:_S;host:_S;readonly origin:_S;pathname:_S;search:_S;readonly searchParams:URLSearchParams;hash:_S;readonly href:_S;constructor(u:_S,b?:_S|URL);toString():_S;toJSON():_S;}\n"
        "\n"
        "type _N = InlayNode; type _C = CommonProps;\n"
        "declare namespace ui {\n"
        "  function box(p?:_C|_N,...c:_N[]):_N;function row(p?:_C|_N,...c:_N[]):_N;function col(p?:_C|_N,...c:_N[]):_N;\n"
        "  function card(p?:_C|_N,...c:_N[]):_N;function form(p?:FormProps|_N,...c:_N[]):_N;function spacer(p?:_C):_N;\n"
        "  function text(p?:_S|_C,...c:_N[]):_N;function button(p?:_S|ButtonProps,...c:_N[]):_N;function input(p?:InputProps):_N;\n"
        "  function toggle(p?:ToggleProps):_N;function checkbox(p?:CheckboxProps):_N;function tabs(p?:TabsProps,...c:_N[]):_N;function combobox(p?:SelectProps,...c:_N[]):_N;\n"
        "  function scroll(p?:ScrollProps|_N,...c:_N[]):_N;function progress(p?:ProgressProps):_N;function slider(p?:SliderProps):_N;function badge(p?:_S|BadgeProps,...c:_N[]):_N;\n"
        "  function divider(p?:_C):_N;function image(p?:ImageProps):_N;function modal(p?:ModalProps|_N,...c:_N[]):_N;function popover(p?:PopoverProps|_N,...c:_N[]):_N;\n"
        "  function tooltip(p?:TooltipProps|_N,...c:_N[]):_N;function split(p?:SplitProps|_N,...c:_N[]):_N;function math(p?:_S|MathProps):_N;function diagram(p?:_S|DiagramProps):_N;\n"
        "  function slot(p?:SlotName|SlotProps):_N;function portal(p?:PortalName|PortalProps):_N;function doc(p?:_S|DocProps):_N;\n"
        "  function codeEditor(p?:BufferName|CodeEditorProps,...c:_N[]):_N;function terminal(p?:_S|TerminalProps):_N;\n"
        "  function dockSpace(p?:DockSpaceProps|_N,...c:_N[]):_N;function dockPane(p?:DockPaneProps|_N,...c:_N[]):_N;function sheet(p?:SheetProps|_N,...c:_N[]):_N;\n"
        "  function hoverCard(p?:HoverCardProps|_N,...c:_N[]):_N;function radioGroup(p?:RadioGroupProps):_N;function toggleGroup(p?:ToggleGroupProps):_N;\n"
        "  function colorPicker(p?:ColorPickerProps):_N;function viewZone(p?:{zoneId:_N0},...c:_N[]):_N;\n"
        "  function diffView(p?:DiffViewProps):_N;function virtualList(p?:VirtualListProps,...c:_N[]):_N;function table(p?:TableProps,...c:_N[]):_N;\n"
        "  function tree(p?:TreeProps,...c:_N[]):_N;function treeItem(p?:_S|TreeItemProps,...c:_N[]):_N;function menu(p?:MenuProps,...c:_N[]):_N;\n"
        "  function contextMenu(p?:MenuProps,...c:_N[]):_N;function avatar(p?:_S|AvatarProps):_N;function toast(p?:_S|ToastProps,...c:_N[]):_N;\n"
        "  function accordion(p?:_S|AccordionProps,...c:_N[]):_N;function skeleton(p?:SkeletonProps):_N;function icon(p?:IconName|IconProps):_N;\n"
        "  function svg(p?:_S|SvgProps):_N;function kbd(p?:_S|KbdProps):_N;function presence(p?:PresenceProps|_N,...c:_N[]):_N;\n"
        "  function tab(p?:TabProps|_N,...c:_N[]):_N;function select(p?:SelectProps,...c:_N[]):_N;function selectTrigger(p?:_C|_N,...c:_N[]):_N;\n"
        "  function option(p?:OptionProps,...c:_N[]):_N;function dropdownMenu(p?:MenuProps,...c:_N[]):_N;function menuItem(p?:MenuItemProps,...c:_N[]):_N;\n"
        "  function menuSeparator(p?:_C):_N;function tableHeader(p?:_C,...c:_N[]):_N;function tableRow(p?:TableRowProps,...c:_N[]):_N;\n"
        "  function tableCell(p?:TableCellProps,...c:_N[]):_N;function inputGroup(p?:_C|_N,...c:_N[]):_N;function dialog(p?:ModalProps|_N,...c:_N[]):_N;\n"
        "  function span(p?:_S|SpanProps,...c:_N[]):_N;function link(p?:_S|LinkProps,...c:_N[]):_N;\n"
        "  function safeArea(p?:SafeAreaProps,...c:_N[]):_N;function pullToRefresh(p?:PullToRefreshProps,...c:_N[]):_N;\n"
        "  function bottomTabBar(p?:BottomTabBarProps,...c:_N[]):_N;function navigationStack(p?:NavigationStackProps,...c:_N[]):_N;\n"
        "  function canvas(p?:CanvasProps|_N,...c:_N[]):_N;function swipeable(p?:SwipeableProps|_N,...c:_N[]):_N;function selectionGroup(p?:_C|_N,...c:_N[]):_N;\n"
        "  function errorBoundary(p:{key?:_SN;resetKey?:unknown;render?:()=>_N;children?:_N|(()=>_N);fallback?:(err:unknown,retry:()=>void)=>_N},...c:_N[]):_N;\n"
        "  function h(t:_S|((p:Record<_S,unknown>)=>_N),p?:Record<_S,unknown>|null,...c:unknown[]):_N;\n"
        "  function fragment(...c:_N[]):_N[];\n"
        "}\n"
        "\n"
        "export interface SheetProps extends CommonProps { open?:_B;edge?:'bottom'|'left'|'right';extent?:_N0;snapPoints?:_N0[];snapIndex?:_N0;dismissOnBackdrop?:_B;dismissOnEscape?:_B;showHandle?:_B;cornerRadius?:_N0;inset?:_N0;topInset?:_N0;backdropBlur?:_N0;backdropColor?:_S;onClose?:Ev<_B>;onSnapChange?:Ev<_N0>; }\n"
        "export type CanvasPt = [_N0,_N0]|{x:_N0;y:_N0};\n"
        "export type CanvasPointerEv = {x:_N0;y:_N0;width:_N0;height:_N0;u:_N0;v:_N0;vx:_N0;vy:_N0;hovered:_B};\n"
        "export interface CanvasLineProps { from?:CanvasPt;to?:CanvasPt;x1?:_N0;y1?:_N0;x2?:_N0;y2?:_N0;color?:_S;colorEnd?:_S;thickness?:_N0;glowColor?:_S;glowPx?:_N0;foreground?:_B; }\n"
        "export interface CanvasPolylineProps { points?:CanvasPt[]|_N0[];color?:_S;thickness?:_N0;closed?:_B;glowColor?:_S;glowPx?:_N0;foreground?:_B; }\n"
        "export interface CanvasAreaProps { points?:CanvasPt[]|_N0[];baselineY?:_N0;topColor?:_S;bottomColor?:_S;lineColor?:_S;lineThickness?:_N0;smooth?:_B;foreground?:_B; }\n"
        "export interface CanvasBezierProps { p0?:CanvasPt;p1?:CanvasPt;p2?:CanvasPt;p3?:CanvasPt;cubic?:_B;color?:_S;colorEnd?:_S;thickness?:_N0;glowColor?:_S;glowPx?:_N0;foreground?:_B; }\n"
        "export interface CanvasPathProps { d?:_S;path?:_S;offset?:CanvasPt;x?:_N0;y?:_N0;scale?:_N0;fill?:_S;fillEnd?:_S;fillRule?:'nonzero'|'evenodd';stroke?:_S;strokeWidth?:_N0;strokeCap?:'round'|'butt'|'square';strokeJoin?:'round'|'miter'|'bevel';strokeDash?:[_N0,_N0]|_N0;radialGradient?:_B;foreground?:_B; }\n"
        "export interface CanvasPolygonProps { points?:CanvasPt[]|_N0[];fill?:_S;fillEnd?:_S;stroke?:_S;strokeWidth?:_N0;radialGradient?:_B;foreground?:_B; }\n"
        "export interface CanvasRingProps { center?:CanvasPt;cx?:_N0;cy?:_N0;radius?:_N0;r?:_N0;thickness?:_N0;startAngle?:_N0;endAngle?:_N0;sweepAngle?:_N0;progress?:_N0;color?:_S;colorEnd?:_S;trackColor?:_S;glowColor?:_S;glowPx?:_N0;roundCaps?:_B;foreground?:_B; }\n"
        "export interface CanvasRectProps { x?:_N0;y?:_N0;w?:_N0;h?:_N0;width?:_N0;height?:_N0;radius?:_N0;fill?:_S;fillEnd?:_S;borderColor?:_S;borderWidth?:_N0;continuousCorners?:_B;foreground?:_B; }\n"
        "export interface CanvasCircleProps { center?:CanvasPt;cx?:_N0;cy?:_N0;r?:_N0;radius?:_N0;fill?:_S;stroke?:_S;strokeWidth?:_N0;foreground?:_B; }\n"
        "export interface CanvasTextProps { x?:_N0;y?:_N0;text?:_S;fontSize?:_N0;color?:_S;font?:'sans'|'mono'|'bold'|'semibold'|'italic';align?:'left'|'center'|'right';alignY?:'top'|'center'|'bottom'|'baseline';maxWidth?:_N0;foreground?:_B; }\n"
        "export interface CanvasIconProps { x?:_N0;y?:_N0;name?:IconName;iconId?:_N0;size?:_N0;color?:_S;angle?:_N0;foreground?:_B; }\n"
        "export interface CanvasPaintContext { line(a:CanvasPt|CanvasLineProps,b?:CanvasPt,o?:CanvasLineProps):void;polyline(p:CanvasPt[]|_N0[]|CanvasPolylineProps,o?:CanvasPolylineProps):void;area(p:CanvasPt[]|_N0[]|CanvasAreaProps,o?:CanvasAreaProps):void;bezier(p0:CanvasPt|CanvasBezierProps,p1?:CanvasPt,p2?:CanvasPt,p3?:CanvasPt,o?:CanvasBezierProps):void;path(d:_S|CanvasPathProps,o?:CanvasPathProps):void;polygon(p:CanvasPt[]|_N0[]|CanvasPolygonProps,o?:CanvasPolygonProps):void;ring(c:CanvasPt|CanvasRingProps,r?:_N0,o?:CanvasRingProps):void;rect(x:_N0|CanvasRectProps,y?:_N0,w?:_N0,h?:_N0,o?:CanvasRectProps):void;circle(x:_N0|CanvasCircleProps,y?:_N0,r?:_N0,o?:CanvasCircleProps):void;text(x:_N0|CanvasTextProps,y?:_N0,t?:_S,o?:CanvasTextProps):void;icon(x:_N0|CanvasIconProps,y?:_N0,n?:IconName,o?:CanvasIconProps):void; }\n"
        "export interface CanvasProps extends CommonProps { viewBox?:_S|[_N0,_N0,_N0,_N0];clip?:_B;foreground?:_B;onPaint?:(ctx:CanvasPaintContext,v:{width:_N0;height:_N0;dark:_B})=>void;onClick?:Ev<CanvasPointerEv>;onHover?:Ev<CanvasPointerEv>; }\n"
        "export type HapticStyle = 'light'|'medium'|'heavy'|'selection'|'success'|'warning'|'error';\n"
        "export interface MobileInsets { top:_N0;right:_N0;bottom:_N0;left:_N0; }\n"
        "export interface SafeAreaProps extends CommonProps { edges?:_S;keyboard?:_B; }\n"
        "export interface PullToRefreshProps extends CommonProps { refreshing?:_B;threshold?:_N0;onRefresh?:Ev<null>; }\n"
        "export interface BottomTabBarProps extends CommonProps { value?:_SN;onChange?:Ev<_SN>; }\n"
        "export interface NavigationStackProps extends CommonProps { activeIndex?:_N0;title?:_S;showBack?:_B;actions?:InlayNode;onBack?:Ev<null>; }\n"
        "export interface SwipeableProps extends CommonProps { axis?:'x'|'y'|'both';threshold?:_N0;velocityThreshold?:_N0;maxLeft?:_N0;maxRight?:_N0;minX?:_N0;maxX?:_N0;minY?:_N0;maxY?:_N0;snapPoints?:_N0[];snapIndex?:_N0;snapBack?:_B;dismissOnSwipe?:_B;handoffLayout?:_B;leftBg?:_S;rightBg?:_S;leftLabel?:_S;rightLabel?:_S;leftIcon?:IconName;rightIcon?:IconName;onSwipeLeft?:Ev<_S>;onSwipeRight?:Ev<_S>;onSwipe?:Ev<_S>;onSnapChange?:Ev<_N0>;onDragEnd?:Ev<{x:_N0;y:_N0;vx:_N0;vy:_N0;snapIndex:_N0;direction?:_S}>; }\n");

    w.put(
        "\n"
        "declare namespace JSX {\n"
        "  type Element = InlayNode;\n"
        "  interface ElementChildrenAttribute { children: {}; }\n"
        "  interface IntrinsicElements {\n"
        "    Box: _C; Row: _C; Col: _C; Card: _C; Form: FormProps; Text: _C; Button: ButtonProps; Input: InputProps; InputGroup: _C;\n"
        "    Toggle: ToggleProps; Switch: ToggleProps; Checkbox: CheckboxProps; Tabs: TabsProps; Tab: TabProps; Combobox: SelectProps; Select: SelectProps; SelectTrigger: _C; Option: OptionProps;\n"
        "    Scroll: ScrollProps; Progress: ProgressProps; Slider: SliderProps; Badge: BadgeProps; Divider: _C; Image: ImageProps; Icon: IconProps; Svg: SvgProps; Kbd: KbdProps; Presence: PresenceProps;\n"
        "    Span: SpanProps; Link: LinkProps; Modal: ModalProps; Dialog: ModalProps; Popover: PopoverProps; Tooltip: TooltipProps; Split: SplitProps; Spacer: _C; Math: MathProps; Diagram: DiagramProps;\n"
        "    Slot: SlotProps; Portal: PortalProps; Doc: DocProps; CodeEditor: CodeEditorProps; Terminal: TerminalProps; VirtualList: VirtualListProps;\n"
        "    Table: TableProps; TableHeader: _C; TableRow: TableRowProps; TableCell: TableCellProps; Tree: TreeProps; TreeItem: TreeItemProps;\n"
        "    Menu: MenuProps; DropdownMenu: MenuProps; MenuItem: MenuItemProps; MenuSeparator: _C; ContextMenu: MenuProps; Avatar: AvatarProps; Toast: ToastProps; Accordion: AccordionProps; Skeleton: SkeletonProps;\n"
        "    SafeArea: SafeAreaProps; PullToRefresh: PullToRefreshProps; BottomTabBar: BottomTabBarProps; NavigationStack: NavigationStackProps;\n"
        "    DockSpace: DockSpaceProps; DockPane: DockPaneProps; Sheet: SheetProps; Swipeable: SwipeableProps; SelectionGroup: _C; HoverCard: HoverCardProps; RadioGroup: RadioGroupProps; ToggleGroup: ToggleGroupProps; ColorPicker: ColorPickerProps; ViewZone: { zoneId?: number; children?: _N }; DiffView: DiffViewProps;\n"
        "    Canvas: CanvasProps; CanvasLine: CanvasLineProps; CanvasPolyline: CanvasPolylineProps; CanvasArea: CanvasAreaProps; CanvasBezier: CanvasBezierProps;\n"
        "    CanvasPath: CanvasPathProps; CanvasPolygon: CanvasPolygonProps; CanvasRing: CanvasRingProps; CanvasRect: CanvasRectProps; CanvasCircle: CanvasCircleProps; CanvasText: CanvasTextProps; CanvasIcon: CanvasIconProps;\n"
        "    b: SpanProps; strong: SpanProps; i: SpanProps; em: SpanProps; u: SpanProps; s: SpanProps; del: SpanProps; code: SpanProps; span: SpanProps; a: LinkProps; kbd: KbdProps;\n"
        "  }\n"
        "}\n");

    w.put(
        "\n"
        "type _InlayUiApi = typeof ui;\n"
        "type _InlayJsxIntrinsicElements = JSX.IntrinsicElements;\n"
        "type _InlayTextEncoder = TextEncoder; type _InlayTextEncoderCtor = typeof TextEncoder;\n"
        "type _InlayTextDecoder = TextDecoder; type _InlayTextDecoderCtor = typeof TextDecoder;\n"
        "type _InlayURLSearchParams = URLSearchParams; type _InlayURLSearchParamsCtor = typeof URLSearchParams;\n"
        "type _InlayURL = URL; type _InlayURLCtor = typeof URL;\n"
        "\n"
        "declare global {\n"
        "  namespace JSX {\n"
        "    type Element = InlayNode;\n"
        "    interface ElementChildrenAttribute { children: {}; }\n"
        "    interface IntrinsicElements extends _InlayJsxIntrinsicElements {}\n"
        "  }\n"
        "  const ui: _InlayUiApi;\n"
        "  function h(t:_S|((p:Record<_S,unknown>)=>_N),p?:Record<_S,unknown>|null,...c:unknown[]):_N;\n"
        "  function __jsx(t:unknown,p:Record<_S,unknown>|null,...c:unknown[]):_N;\n"
        "  function __frag(p?:{children?:unknown},...c:unknown[]):_N[];\n"
        "  const state:Record<_S,any>;\n"
        "  function haptic(s?:HapticStyle):void;\n"
        "  function getSafeArea():MobileInsets;function useSafeArea():MobileInsets;\n"
        "  function getKeyboardInset():MobileInsets;function useKeyboardInset():MobileInsets;\n"
        "  function isMobile():_B;function isTouchDensity():_B;\n"
        "  function useBackHandler(h:()=>_B|void):void;\n"
        "  interface SystemPreferences {darkMode:_B;reducedMotion:_B;highContrast:_B;textScale:_N0;layoutDirection:'ltr'|'rtl';locale:_S;}\n"
        "  interface NumberFormatOptions {locale?:_S;style?:'decimal'|'currency'|'percent';currency?:_S;minimumFractionDigits?:_N0;maximumFractionDigits?:_N0;useGrouping?:_B;}\n"
        "  interface DateFormatOptions {locale?:_S;dateStyle?:'none'|'short'|'medium'|'long';timeStyle?:'none'|'short'|'medium'|'long';utc?:_B;timeZone?:'UTC'|'GMT'|'local';}\n"
        "  interface UiStringsDesc {copy?:_S;copied?:_S;selectPlaceholder?:_S;menuLabel?:_S;backLabel?:_S;prevLabel?:_S;nextLabel?:_S;fieldRequired?:_S;fieldTooShort?:_S;fieldTooLong?:_S;formValidationFailed?:_S;noResults?:_S;searchPlaceholder?:_S;closeLabel?:_S;cut?:_S;paste?:_S;selectAll?:_S;undo?:_S;redo?:_S;on?:_S;off?:_S;increase?:_S;decrease?:_S;}\n"
        "  function getSystemPreferences():SystemPreferences;function useSystemPreferences():SystemPreferences;\n"
        "  function getLocale():_S;function useLocale():_S;function setLocale(t:_S):_B;\n"
        "  function getLayoutDirection():'ltr'|'rtl';function useLayoutDirection():'ltr'|'rtl';function setLayoutDirection(d:'ltr'|'rtl'|'auto'):_B;\n"
        "  function getTextScale():_N0;function useTextScale():_N0;\n"
        "  function registerMessages(l:_S,m:Record<_S,unknown>|_S):_B;function setFallbackLocale(l:_S|null):_B;\n"
        "  function t(k:_S,p?:Record<_S,_S|_N0|_B>):_S;function formatNumber(v:_N0,o?:NumberFormatOptions):_S;function formatDate(d:_N0|Date,o?:DateFormatOptions):_S;function setUiStrings(s:UiStringsDesc|null):void;\n"
        "  function useState<T>(i:T|(()=>T)):[T,(n:T|((p:T)=>T))=>void];\n"
        "  function useReducer<S,A>(r:(s:S,a:A)=>S,i:S):[S,(a:A)=>void];function useReducer<S,I,A>(r:(s:S,a:A)=>S,a:I,i:(x:I)=>S):[S,(a:A)=>void];\n"
        "  function createContext<T>(v:T):Context<T>;function useContext<T>(c:Context<T>):T;function provideContext<T>(c:Context<T>,v:T):void;\n"
        "  function useRef<T>(v:T):{current:T};function useMemo<T>(fn:()=>T,d?:readonly unknown[]):T;\n"
        "  function useCallback<T extends (...a:unknown[])=>unknown>(fn:T,d?:readonly unknown[]):T;\n"
        "  function useEffect(fn:()=>void|(()=>void),d?:readonly unknown[]):void;\n"
        "  function memo<P extends object>(c:(p:P)=>_N,eq?:(a:P,b:P)=>_B):(p:P)=>_N;\n"
        "  function action(n:ActionName,p?:unknown):_B;function request<T=unknown>(n:AsyncActionName,p?:unknown):Promise<T>&{cancel():_B};\n"
        "  const console:_ConsoleApi;const localStorage:_StorageApi;\n"
        "  function setTimeout(fn:(...a:any[])=>void,ms?:_N0,...a:unknown[]):_N0;function clearTimeout(id:_N0):void;\n"
        "  function setInterval(fn:(...a:any[])=>void,ms?:_N0,...a:unknown[]):_N0;function clearInterval(id:_N0):void;\n"
        "  function requestAnimationFrame(fn:(ms:_N0)=>void):_N0;function cancelAnimationFrame(id:_N0):void;\n"
        "  type TextEncoder = _InlayTextEncoder;const TextEncoder:_InlayTextEncoderCtor;\n"
        "  type TextDecoder = _InlayTextDecoder;const TextDecoder:_InlayTextDecoderCtor;\n"
        "  type URLSearchParams = _InlayURLSearchParams;const URLSearchParams:_InlayURLSearchParamsCtor;\n"
        "  type URL = _InlayURL;const URL:_InlayURLCtor;\n"
        "  const crypto:{randomUUID():_S;getRandomValues<T extends ArrayBufferView>(array:T):T};const performance:{now():_N0};\n"
        "  function ErrorBoundary(p:{key?:_SN;resetKey?:unknown;render?:()=>_N;children?:_N|(()=>_N);fallback?:(err:unknown,retry:()=>void)=>_N}):_N;\n"
        "  function btoa(d:_S):_S;function atob(d:_S):_S;function queueMicrotask(fn:()=>void):void;function structuredClone<T>(v:T):T;\n"
        "  function openFileDialog(o?:_FileDlgOpts):_FileDlgRes;function openFolderDialog(o?:{defaultLocation?:_S;multiple?:_B}):Promise<{cancelled:_B;error:_B;paths:_S[]}>;function saveFileDialog(o?:{defaultLocation?:_S;filters?:{name:_S;pattern:_S}[]}):_FileDlgRes;\n"
        "  function registerCommand(d:_CmdDesc):_B;function unregisterCommand(id:_SN):_B;function dispatchCommand(id:_SN):_B;function pushCommandScope(id:_SN):void;function popCommandScope():void;\n"
        "  function measureElement(id:_SN):_ElemRect;function focusElement(id:_SN):_B;function blurElement():void;\n"
        "  function scrollTo(id:_SN,x:_N0,y:_N0):_B;function scrollToBottom(id:_SN):_B;function scrollIntoView(s:_SN,i:_SN,m?:_N0):_B;\n"
        "  function clipboardWrite(t:_S):_B;function clipboardRead():_S;function clipboardReadImage():{mime:_S;sizeBytes:_N0;base64:_S}|null;\n"
        "  function fuzzyMatch(p:_S,c:_S):{matched:_B;score:_N0;positions:_N0[]};function openUrl(u:_S):_B;\n"
        "  function notifyDesktop(t:_S,b?:_S,o?:{tag?:_N0;silent?:_B}):_B;\n"
        "  function saveDockLayout(id:_SN):_S;function loadDockLayout(id:_SN,j:_S):_B;function detachDockPane(d:_SN,p:_SN):_B;\n"
        "  function encodeTerminalKey(k:_N0,m?:_N0,a?:_B):_S;function encodeTerminalMouseSgr(b:_N0,c:_N0,r:_N0,m:_N0,p:_B,mv:_B):_S;\n"
        "  function pushFocusRestorePoint():_B;function popFocusRestorePoint():_N0;function setUiZoom(z:_N0):_N0;function getUiZoom():_N0;\n"
        "  const Canvas:((p?:CanvasProps,...c:_N[])=>_N)&{Line:_S;Polyline:_S;Area:_S;Bezier:_S;Path:_S;Polygon:_S;Ring:_S;Rect:_S;Circle:_S;Text:_S;Icon:_S};\n"
        "}\n");

    if (out_buf && cap > 0u) {
        const uint32_t nul_pos = w.len < cap - 1u ? w.len : (cap - 1u);
        out_buf[nul_pos] = '\0';
    }
    return w.len;
}

INLAY_API bool inlay_surface_bind_document(InlaySurface* s, EtchStr name, InlayDoc* doc) {
    if (doc && (!s || doc->context != s->etch)) return false;
    return bind_content(s, name, INLAY_UI_DOC, doc);
}

INLAY_API bool inlay_surface_bind_text_buffer(InlaySurface* s, EtchStr name, EtchTextBuffer* buffer) {
    return bind_content(s, name, INLAY_UI_CODE_EDITOR, buffer);
}

INLAY_API bool inlay_surface_bind_terminal(InlaySurface* s, EtchStr name, InlayTerminalReadFn read_fn, void* user_data) {
    if (!s || s->running || s->drawing || !name.chars || !name.length ||
        name.length >= sizeof(TerminalBinding::name) || std::memchr(name.chars, 0, name.length)) {
        return false;
    }
    uint32_t found = s->terminal_count;
    for (uint32_t i = 0u; i < s->terminal_count; ++i) {
        if (inlay_ui_equal(name, s->terminals[i].name)) {
            found = i;
            break;
        }
    }
    if (!read_fn) {
        if (found < s->terminal_count) {
            s->terminals[found] = s->terminals[--s->terminal_count];
            etch_request_redraw(s->etch);
        }
        return true;
    }
    if (found == s->terminal_count) {
        if (!inlay_grow_pod(s->terminals, s->terminal_cap, s->terminal_count + 1u, 4u, 64u)) return false;
        ++s->terminal_count;
    }
    auto& dst = s->terminals[found];
    dst = {};
    std::memcpy(dst.name, name.chars, name.length);
    dst.name[name.length] = '\0';
    dst.read_fn = read_fn;
    dst.user = user_data;
    etch_request_redraw(s->etch);
    return true;
}

INLAY_API bool inlay_surface_bind_portal(InlaySurface* s, EtchStr name, InlayPortal* portal) {
    if (portal && (!s || inlay_portal_context(portal) != s->etch)) return false;
    return bind_content(s, name, INLAY_UI_PORTAL, portal);
}

INLAY_API void inlay_surface_set_console_callback(InlaySurface* s, InlayConsoleFn fn, void* user_data) {
    if (!s) return;
    s->console_fn = fn;
    s->console_user_data = user_data;
}

INLAY_API void inlay_surface_set_storage_hooks_ex(InlaySurface* s, InlayStorageGetFn get_fn,
                                                  InlayStorageSetFn set_fn, InlayStorageRemoveFn remove_fn,
                                                  InlayStorageKeysFn keys_fn, void* user_data) {
    if (!s) return;
    auto* stg = ext(s);
    stg->storage_get_fn = get_fn;
    stg->storage_set_fn = set_fn;
    stg->storage_remove_fn = remove_fn;
    stg->storage_keys_fn = keys_fn;
    stg->storage_user = user_data;
    ls_sync_from_host(stg);
}

INLAY_API void inlay_surface_set_storage_hooks(InlaySurface* s, InlayStorageGetFn get_fn,
                                               InlayStorageSetFn set_fn, InlayStorageRemoveFn remove_fn,
                                               void* user_data) {
    inlay_surface_set_storage_hooks_ex(s, get_fn, set_fn, remove_fn, nullptr, user_data);
}

INLAY_API void inlay_surface_set_code_tokenizer(InlaySurface* s, EtchSyntaxTokenizeFn fn, void* user_data) {
    if (!s) return;
    s->code_tok_fn = fn;
    s->code_tok_user_data = user_data;
    etch_request_redraw(s->etch);
}

INLAY_API void inlay_surface_set_doc_hooks(InlaySurface* s, InlayCodeHighlightFn hl_fn, void* hl_user,
                                           InlayCustomFenceEstimateFn fence_est, InlayCustomFenceRenderFn fence_ren,
                                           void* fence_user) {
    if (!s) return;
    s->doc_hl_fn = hl_fn;
    s->doc_hl_user_data = hl_user;
    s->doc_fence_est = fence_est;
    s->doc_fence_ren = fence_ren;
    s->doc_fence_user_data = fence_user;
    etch_request_redraw(s->etch);
}

} // extern "C"

bool inlay_ui_register_module(RegisteredModuleSet& set, EtchStr name, EtchStr source,
                              bool pretranspiled) noexcept {
    uint32_t found = set.count;
    for (uint32_t i = 0u; i < set.count; ++i) {
        if (inlay_ui_equal(name, set.modules[i].name)) {
            found = i;
            break;
        }
    }
    auto* copy = static_cast<char*>(SDL_malloc(size_t(source.length) + 1u));
    if (!copy) return false;
    if (source.length) std::memcpy(copy, source.chars, source.length);
    copy[source.length] = '\0';
    if (found == set.count) {
        if (!inlay_grow_pod(set.modules, set.cap, set.count + 1u, 8u, inlay_bundle::max_modules - 1u)) {
            SDL_free(copy);
            return false;
        }
        auto& dst = set.modules[set.count++];
        dst = {};
        std::memcpy(dst.name, name.chars, name.length);
    } else {
        SDL_free(set.modules[found].source);
    }
    auto& dst = set.modules[found];
    dst.source = copy;
    dst.length = source.length;
    dst.pretranspiled = pretranspiled;
    return true;
}

void inlay_ui_free_modules(RegisteredModuleSet& set) noexcept {
    for (uint32_t i = 0u; i < set.count; ++i) SDL_free(set.modules[i].source);
    SDL_free(set.modules);
    set = {};
}

extern "C" {

INLAY_API bool inlay_surface_register_module(InlaySurface* s, EtchStr module_name, EtchStr source_utf8) {
    if (!s || s->running || s->drawing || !module_name.chars || !module_name.length ||
        module_name.length >= sizeof(RegisteredModule::name) ||
        std::memchr(module_name.chars, 0, module_name.length) ||
        (!source_utf8.chars && source_utf8.length > 0u) ||
        source_utf8.length > kMaxScriptBytes ||
        (source_utf8.length > 0u && std::memchr(source_utf8.chars, 0, source_utf8.length))) {
        return false;
    }
    auto* stg = ext(s);
    RegisteredModuleSet set = {stg->modules, stg->module_count, stg->module_cap};
    if (!inlay_ui_register_module(set, module_name, source_utf8, false)) return false;
    stg->modules = set.modules;
    stg->module_count = set.count;
    stg->module_cap = set.cap;
    return true;
}

INLAY_API bool inlay_surface_unregister_module(InlaySurface* s, EtchStr module_name) {
    if (!s || s->running || s->drawing || !module_name.chars || !module_name.length ||
        module_name.length >= sizeof(RegisteredModule::name) ||
        std::memchr(module_name.chars, 0, module_name.length)) {
        return false;
    }
    auto* stg = ext(s);
    for (uint32_t i = 0u; i < stg->module_count; ++i) {
        if (inlay_ui_equal(module_name, stg->modules[i].name)) {
            SDL_free(stg->modules[i].source);
            stg->modules[i] = stg->modules[--stg->module_count];
            return true;
        }
    }
    return false;
}

INLAY_API bool inlay_surface_set_image_resolver(InlaySurface* s, InlayImageResolverFn fn, void* user_data) {
    if (!s) return false;
    s->image_resolver_fn = fn;
    s->image_resolver_user_data = user_data;
    etch_request_redraw(s->etch);
    return true;
}


} // extern "C"

static bool ensure_json_scratch(InlaySurface* s, uint32_t need) noexcept {
    if (need <= s->json_scratch_cap) return true;
    uint32_t new_cap = s->json_scratch_cap ? s->json_scratch_cap : 4096u;
    const uint32_t hard = static_cast<uint32_t>(kAsyncPayloadLimit) + 1u;
    if (need > hard) return false;
    while (new_cap < need) {
        if (new_cap >= hard / 2u) {
            new_cap = hard;
            break;
        }
        new_cap *= 2u;
    }
    if (new_cap < need) new_cap = need;
    auto* nb = static_cast<char*>(SDL_realloc(s->json_scratch, new_cap));
    if (!nb) return false;
    s->json_scratch = nb;
    s->json_scratch_cap = new_cap;
    return true;
}

JSValue inlay_ui_parse_json(InlaySurface* s, EtchStr json, uint32_t max_bytes) {
    const uint32_t limit = max_bytes > 0u
        ? max_bytes
        : (s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes);
    if (json.length > limit) {
        return JS_ThrowRangeError(s->js, "JSON payload exceeds limit");
    }
    if (!ensure_json_scratch(s, json.length + 1u)) {
        return JS_ThrowOutOfMemory(s->js);
    }
    if (json.length > 0u) {
        std::memcpy(s->json_scratch, json.chars, json.length);
    }
    s->json_scratch[json.length] = '\0';
    return JS_ParseJSON(s->js, s->json_scratch, json.length, "<json>");
}

void inlay_ui_record_error(InlaySurface* s, const char* message) {
    if (s->stats.has_error && !std::strcmp(s->error, message)) return;
    inlay_ui_retire_async_actions(s);
    std::snprintf(s->error, sizeof(s->error), "%s", message);
    s->stats.has_error = true;
    if (!ext(s)->host_surface) etch_request_redraw(s->etch);
}

void inlay_ui_record_reload_error(InlaySurface* s, const char* message) {
    if (!s->loaded || s->stats.has_error) {
        inlay_ui_record_error(s, message);
        return;
    }
    auto* storage = ext(s);
    if (storage->reload_error && std::strcmp(s->error, message) == 0) return;
    std::snprintf(s->error, sizeof(s->error), "%s", message);
    storage->reload_error = true;
    etch_request_redraw(s->etch);
}

int inlay_ui_interrupt(JSContext*, void* opaque) {
    auto* s = static_cast<InlaySurface*>(opaque);
    if (s->deadline && SDL_GetPerformanceCounter() >= s->deadline) {
        s->timed_out = true;
        return 1;
    }
    return 0;
}

void inlay_ui_begin_tick(InlaySurface* s, double budget_scale) {
    s->running = true;
    s->timed_out = false;
    double ms = double(s->desc.max_tick_ms);
    if (budget_scale > 1.0) {
        const double scaled = ms * budget_scale;
        const double load_cap = (ms > 100.0) ? ms : 100.0;
        ms = (scaled < load_cap) ? scaled : load_cap;
    } else if (budget_scale > 0.0 && budget_scale < 1.0) {
        ms *= budget_scale;
    }
    if (ms > double(kMaxTickMsHardCap)) ms = double(kMaxTickMsHardCap);
    s->deadline =
        SDL_GetPerformanceCounter() + uint64_t(ms * s->frequency / 1000.0);
    ++s->stats.js_ticks;
}

void inlay_ui_clear_handlers(InlaySurface* s) noexcept {
    if (s->js) {
        for (uint32_t i = 0u; i < s->tree.handler_count; ++i) {
            JS_FreeValue(s->js, s->tree.handlers[i]);
        }
    }
    s->tree.handler_count = 0u;
}

bool inlay_ui_save_state(InlaySurface* s, const char* bytes, size_t length) {
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (length > limit) {
        inlay_ui_record_error(s, "State JSON exceeds max_state_bytes");
        return false;
    }
    if (length + 1u > s->state_capacity) {
        uint32_t cap = s->state_capacity ? s->state_capacity : 128u;
        while (cap < length + 1u) cap *= 2u;
        auto* data = static_cast<char*>(SDL_realloc(s->state, cap));
        if (!data) {
            inlay_ui_record_error(s, "State storage allocation failed");
            return false;
        }
        s->state = data;
        s->state_capacity = cap;
    }
    std::memmove(s->state, bytes, length);
    s->state[length] = '\0';
    s->state_size = static_cast<uint32_t>(length);
    return true;
}

bool inlay_ui_drain_jobs(InlaySurface* s) {
    while (JS_IsJobPending(s->runtime)) {
        if (inlay_ui_interrupt(s->js, s)) {
            JS_ThrowInternalError(s->js, "Script job deadline exceeded");
            return false;
        }
        JSContext* job_context = nullptr;
        if (JS_ExecutePendingJob(s->runtime, &job_context) < 0) return false;
    }
    return true;
}

static TextSlice find_event_eb_key(const InlaySurface* s, const WidgetEvent* ev) noexcept {
    const auto* e = ext(s);
    for (uint32_t i = 0u; i < e->event_eb_tag_count; ++i) {
        if (e->event_eb_tags[i].ev == ev) return e->event_eb_tags[i].eb_key;
    }
    return {};
}

static bool try_trip_error_boundary(InlaySurface* s, JSValueConst global, TextSlice eb_key) {
    if (s->timed_out || eb_key.len == 0u || !s->tree.text ||
        eb_key.off > s->tree.text_used || eb_key.len > s->tree.text_used - eb_key.off) {
        return false;
    }
    const JSValue exc = JS_GetException(s->js);
    if (JS_IsUncatchableError(exc)) {
        JS_Throw(s->js, exc);
        return false;
    }
    const JSValue trip_fn = JS_GetPropertyStr(s->js, global, "__inlay_trip_eb");
    bool tripped = false;
    if (JS_IsFunction(s->js, trip_fn)) {
        JSValue args[2] = {
            JS_NewStringLen(s->js, s->tree.text + eb_key.off, eb_key.len),
            JS_DupValue(s->js, exc)
        };
        const JSValue res = JS_Call(s->js, trip_fn, global, 2, args);
        if (!JS_IsException(res)) {
            tripped = JS_ToBool(s->js, res) > 0;
        }
        JS_FreeValue(s->js, res);
        JS_FreeValue(s->js, args[0]);
        JS_FreeValue(s->js, args[1]);
    }
    JS_FreeValue(s->js, trip_fn);
    if (tripped && !JS_HasException(s->js)) {
        JS_FreeValue(s->js, exc);
        return true;
    }
    if (!JS_HasException(s->js)) {
        JS_Throw(s->js, exc);
    } else {
        JS_FreeValue(s->js, exc);
    }
    return false;
}

static bool dispatch_one_event(InlaySurface* s, JSValueConst global, const WidgetEvent& ev) {
    if (ev.handler != INLAY_UI_NONE) {
        if (ev.handler >= s->tree.handler_count) return true;
        const JSValue fn = JS_DupValue(s->js, s->tree.handlers[ev.handler]);
        const JSValue state = JS_GetPropertyStr(s->js, global, "state");
        JSValue result = JS_UNDEFINED;
        const bool bare_click =
            ev.is_click && (!ev.payload.length || inlay_ui_equal(ev.payload, "null"));
        if (bare_click) {
            JSValue args[] = {state};
            result = JS_Call(s->js, fn, global, 1, args);
        } else {
            const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
            const uint32_t ev_lim = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
            const JSValue parsed = inlay_ui_parse_json(s, ev.payload, ev_lim);
            if (!JS_IsException(parsed)) {
                JSValue args[] = {parsed, state};
                result = JS_Call(s->js, fn, global, 2, args);
            }
            JS_FreeValue(s->js, parsed);
        }
        JS_FreeValue(s->js, result);
        JS_FreeValue(s->js, state);
        JS_FreeValue(s->js, fn);
        if (JS_HasException(s->js)) {
            TextSlice eb_key = s->tree.handler_eb_keys ? s->tree.handler_eb_keys[ev.handler] : TextSlice{};
            if (eb_key.len == 0u) eb_key = find_event_eb_key(s, &ev);
            if (eb_key.len > 0u && try_trip_error_boundary(s, global, eb_key)) {
                return true;
            }
            return false;
        }
        return true;
    }
    if (!ev.name.length) return true;
    const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    const uint32_t ev_lim = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
    const JSValue parsed = inlay_ui_parse_json(s, ev.payload, ev_lim);
    if (!JS_IsException(parsed)) {
        const JSValue handler = JS_GetPropertyStr(s->js, global, "onEvent");
        if (JS_IsFunction(s->js, handler)) {
            JSValue args[] = {
                JS_NewStringLen(s->js, ev.name.chars, ev.name.length),
                JS_DupValue(s->js, parsed),
                JS_GetPropertyStr(s->js, global, "state")
            };
            if (!JS_IsException(args[1])) {
                const JSValue result = JS_Call(s->js, handler, global, 3, args);
                JS_FreeValue(s->js, result);
            }
            for (auto arg : args) JS_FreeValue(s->js, arg);
        } else {
            for (uint32_t i = 0u; i < s->action_count; ++i) {
                if (inlay_ui_equal(ev.name, s->actions[i].name)) {
                    if (inlay_ui_check_action_authorized(s, ev.name, ev.payload)) {
                        s->actions[i].callback(s, ev.payload, s->actions[i].user);
                    }
                    break;
                }
            }
        }
        JS_FreeValue(s->js, handler);
    }
    JS_FreeValue(s->js, parsed);
    if (JS_HasException(s->js)) {
        const TextSlice eb_key = find_event_eb_key(s, &ev);
        if (eb_key.len > 0u && try_trip_error_boundary(s, global, eb_key)) {
            return true;
        }
        return false;
    }
    return true;
}

static bool run_batch(InlaySurface* s, const WidgetEvent* first, bool dispatch_back = false) {
    const uint64_t start = SDL_GetPerformanceCounter();
    inlay_ui_begin_tick(s);
    s->stats.has_error = false;
    ext(s)->runtime_error = false;
    if (!ext(s)->reload_error) s->error[0] = '\0';
    const JSValue global = JS_GetGlobalObject(s->js);
    bool ok = true;
    if (inlay_ui_effects_ready_to_flush(s) && !JS_HasException(s->js)) {
        inlay_ui_flush_pending_effects(s, global);
        if (JS_IsJobPending(s->runtime) && !JS_HasException(s->js)) inlay_ui_drain_jobs(s);
    }
    if (s->pending_state) {
        s->pending_state = false;
        s->state_dirty = false;
        ok = inlay_ui_install_state(s, global);
    }
    for (const auto* ev = first; ok && ev && !JS_HasException(s->js); ev = ev->next) {
        ok = dispatch_one_event(s, global, *ev) && ok;
    }
    if (dispatch_back && !JS_HasException(s->js) && etch_back_button_pressed(s->etch)) {
        for (uint32_t i = s->back_handler_count; i > 0u; --i) {
            const JSValue handler = JS_GetPropertyUint32(s->js, s->back_handlers, i - 1u);
            const JSValue result = JS_Call(s->js, handler, JS_UNDEFINED, 0, nullptr);
            JS_FreeValue(s->js, handler);
            const bool pass = JS_IsBool(result) && !JS_ToBool(s->js, result);
            JS_FreeValue(s->js, result);
            if (JS_HasException(s->js)) break;
            if (!pass) {
                (void)etch_consume_back_button(s->etch);
                break;
            }
        }
    }
    if (!JS_HasException(s->js)) ok = inlay_ui_rebuild(s, false) && ok;
    JS_FreeValue(s->js, global);
    const bool result = inlay_ui_finish_tick_ex(s, start, true) && ok;
    etch_request_redraw(s->etch);
    return result;
}

static bool run_update(InlaySurface* s, EtchStr name, EtchStr payload) {
    WidgetEvent ev = {nullptr, name, payload, INLAY_UI_NONE, false};
    return run_batch(s, name.length ? &ev : nullptr);
}

void inlay_ui_clear_context(InlaySurface* s) {
    inlay_ui_clear_memo_cache(s);
    if (s->js) {
        inlay_ui_retire_async_actions(s);
        if (s->back_handler_count) JS_FreeValue(s->js, s->back_handlers);
        s->back_handler_count = 0u;
        s->reads_mobile_insets = 0u;
        ext(s)->reads_system_prefs = 0u;
        ext(s)->pending_effects = false;
        ext(s)->pending_effects_tree_rev = 0u;
        ext(s)->drawn_tree_rev = 0u;
        ext(s)->drawn_frame = 0u;
        ext(s)->effect_layout_marker_id = 0u;
        ext(s)->runtime_error = false;
        inlay_ui_clear_handlers(s);
        inlay_ui_clear_rejections(s);
        inlay_ui_clear_timers(s);
        auto* storage = ext(s);
        for (auto& pd : storage->pending_dialogs) {
            if (pd.active) {
                JS_FreeValue(s->js, pd.settle[0]);
                JS_FreeValue(s->js, pd.settle[1]);
                pd = {};
            }
        }
        if (storage->atom_memo_key != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_memo_key);
            storage->atom_memo_key = JS_ATOM_NULL;
        }
        if (storage->atom_memo_rev != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_memo_rev);
            storage->atom_memo_rev = JS_ATOM_NULL;
        }
        if (storage->atom_eb_key != JS_ATOM_NULL) {
            JS_FreeAtom(s->js, storage->atom_eb_key);
            storage->atom_eb_key = JS_ATOM_NULL;
        }
        auto free_atom = [&](JSAtom& atom) noexcept {
            if (atom != JS_ATOM_NULL) {
                JS_FreeAtom(s->js, atom);
                atom = JS_ATOM_NULL;
            }
        };
        free_atom(storage->atoms.tag);
        free_atom(storage->atoms.props);
        free_atom(storage->atoms.children);
        free_atom(storage->atoms.length);
        free_atom(storage->atoms.id);
        free_atom(storage->atoms.key);
        free_atom(storage->atoms.text);
        free_atom(storage->atoms.cls);
        free_atom(storage->atoms.className);
        free_atom(storage->atoms.width);
        free_atom(storage->atoms.height);
        free_atom(storage->atoms.color);
        free_atom(storage->atoms.bg);
        free_atom(storage->atoms.background);
        free_atom(storage->atoms.fontSize);
        free_atom(storage->atoms.gap);
        free_atom(storage->atoms.padding);
        free_atom(storage->atoms.axis);
        free_atom(storage->atoms.onClick);
        free_atom(storage->atoms.opacity);
        free_atom(storage->atoms.radius);
        free_atom(storage->atoms.disabled);
        free_atom(storage->atoms.wrap);
        free_atom(storage->atoms.actions);
        if (storage->has_hot_js_vals) {
            JS_FreeValue(s->js, storage->vnode_proto);
            JS_FreeValue(s->js, storage->val_switch);
            JS_FreeValue(s->js, storage->val_toggle);
            JS_FreeValue(s->js, storage->val_text);
            JS_FreeValue(s->js, storage->val_box);
            JS_FreeValue(s->js, storage->val_row);
            JS_FreeValue(s->js, storage->val_col);
            JS_FreeValue(s->js, storage->val_scroll);
            JS_FreeValue(s->js, storage->val_button);
            JS_FreeValue(s->js, storage->val_span);
            JS_FreeValue(s->js, storage->val_card);
            JS_FreeValue(s->js, storage->val_h_slow);
            storage->has_hot_js_vals = false;
            storage->globals_installed = false;
            storage->memo_used = false;
            storage->eb_used = false;
            storage->active_eb_depth = 0u;
            storage->vnode_class_id = 0u;
        }
        JS_FreeContext(s->js);
        s->js = nullptr;
    }
}


bool inlay_ui_ensure_timers_cap(InlaySurface* s, uint32_t needed) noexcept {
    if (!s || needed == 0u) return true;
    if (needed <= s->timer_cap) return true;
    const uint32_t old_cap = s->timer_cap;
    if (!inlay_grow_pod(s->timers, s->timer_cap, needed, kTimerInitCap, kTimerHardCap)) {
        return false;
    }
    for (uint32_t i = old_cap; i < s->timer_cap; ++i) {
        s->timers[i] = {JS_UNDEFINED, JS_UNDEFINED, 0.0, 0.0, 0u, false};
    }
    return true;
}

bool inlay_ui_ensure_async_actions_cap(InlaySurface* s, uint32_t needed) noexcept {
    if (!s || needed == 0u) return true;
    auto* storage = ext(s);
    if (needed <= storage->async_action_cap) return true;
    const uint32_t old_cap = storage->async_action_cap;
    if (!inlay_grow_pod(storage->async_actions, storage->async_action_cap, needed,
                        kAsyncActionInitCap, kAsyncActionHardCap)) {
        return false;
    }
    std::memset(storage->async_actions + old_cap, 0,
                size_t(storage->async_action_cap - old_cap) * sizeof(AsyncActionSlot));
    return true;
}

bool inlay_ui_ensure_edit_buffer(InlaySurface* s, uint32_t needed) noexcept {
    if (!s) return false;
    if (needed < kInputBufInitCap) needed = kInputBufInitCap;
    if (needed > kInputBufHardCap) needed = kInputBufHardCap;
    if (s->edit_buffer && needed <= s->edit_buffer_cap) return true;
    return inlay_grow_pod(s->edit_buffer, s->edit_buffer_cap, needed, kInputBufInitCap, kInputBufHardCap);
}

void inlay_ui_queue_event(InlaySurface* s, WidgetEvents* events, EtchStr name, uint32_t handler,
                          EtchStr payload, bool is_click) {
    const bool has_name = name.length > 0u && name.length < 64u;
    const bool has_handler = handler != INLAY_UI_NONE;
    const uint32_t st_lim = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    const uint32_t max_payload = st_lim > kInputBufHardCap * 2u ? st_lim : kInputBufHardCap * 2u;
    if ((!has_name && !has_handler) || (!is_click && !payload.length) || payload.length > max_payload) return;
    auto* event = static_cast<WidgetEvent*>(
        etch_frame_arena_alloc(s->etch, sizeof(WidgetEvent), alignof(WidgetEvent)));
    if (!event) return;
    EtchStr copy = {};
    if (has_name) {
        copy = inlay_ui_frame_text(s, name);
        if (!copy.chars) return;
    }
    *event = {nullptr, copy, payload, handler, is_click};
    if (ext(s)->draw_eb_key.len > 0u && ext(s)->event_eb_tag_count < kMaxEventBoundaryTags) {
        ext(s)->event_eb_tags[ext(s)->event_eb_tag_count++] = {event, ext(s)->draw_eb_key};
    }
    if (events->last) events->last->next = event;
    else events->first = event;
    events->last = event;
}



void inlay_ui_destroy_transient_state(InlaySurface* s) noexcept {
    if (!s) return;
    auto* storage = ext(s);
    inlay_ui_free_svg_icon_cache(s);
    inlay_ui_free_presence_snapshots(s);
    inlay_ui_free_widget_caches(s);
    inlay_ui_destroy_rebuild_pools(s->tree);
    SDL_free(s->timers);
    s->timers = nullptr;
    s->timer_cap = 0u;
    SDL_free(storage->memo_cache);
    storage->memo_cache = nullptr;
    storage->memo_cache_cap = 0u;
    SDL_free(storage->form_states);
    storage->form_states = nullptr;
    storage->form_state_count = 0u;
    storage->form_state_cap = 0u;
    SDL_free(storage->form_field_pool);
    storage->form_field_pool = nullptr;
    storage->form_field_pool_used = 0u;
    storage->form_field_pool_cap = 0u;
    inlay_ui_free_uncontrolled_slots(s);
    SDL_free(storage->container_widths);
    storage->container_widths = nullptr;
    storage->container_width_count = 0u;
    storage->container_width_cap = 0u;
    SDL_free(storage->select_states);
    storage->select_states = nullptr;
    storage->select_state_count = 0u;
    storage->select_state_cap = 0u;
    SDL_free(storage->node_drawn_ids);
    storage->node_drawn_ids = nullptr;
    storage->node_drawn_cap = 0u;
    SDL_free(s->color_tweens);
    s->color_tweens = nullptr;
    s->color_tween_count = 0u;
    s->color_tween_cap = 0u;
    SDL_free(s->source);
    s->source = nullptr;
    s->source_capacity = 0u;
    SDL_free(s->state);
    s->state = nullptr;
    s->state_size = 0u;
    s->state_capacity = 0u;
}

// ============================================================================
// Public C ABI Surface Lifecycle & Rendering
// ============================================================================

extern "C" {
INLAY_API InlaySurface* inlay_surface_create(EtchContext* context, const InlaySurfaceDesc* desc) {
    InlaySurfaceDesc d = inlay_surface_desc_default();
    if (desc && !inlay_read_abi_struct(desc, &d)) return nullptr;
    if (d.max_text_bytes == 0u) d.max_text_bytes = kDefaultMaxTextBytes;
    if (d.max_state_bytes == 0u) d.max_state_bytes = kDefaultMaxStateBytes;
    if (!context || d.memory_limit_bytes < 512u * 1024u ||
        d.memory_limit_bytes > 256u * 1024u * 1024u || d.max_stack_bytes < 16384u ||
        d.max_stack_bytes > 512u * 1024u || !std::isfinite(d.max_tick_ms) || d.max_tick_ms <= 0.f ||
        d.max_tick_ms > kMaxTickMsHardCap || !d.max_nodes || d.max_nodes > kHardMaxNodes ||
        d.max_text_bytes > kHardMaxTextBytes ||
        d.max_state_bytes < 1024u || d.max_state_bytes > kHardMaxStateBytes) {
        return nullptr;
    }

    auto* storage = static_cast<SurfaceStorage*>(SDL_calloc(1u, sizeof(SurfaceStorage)));
    if (!storage) return nullptr;
    InlaySurface* s = &storage->pub;
    s->etch = context;
    s->desc = d;
    s->frequency = double(SDL_GetPerformanceFrequency());
    storage->last_hmr_check_ms = -1000.0;
    storage->inspector_selected_node = INLAY_UI_NONE;
    storage->inspector_hovered_node = INLAY_UI_NONE;
    storage->inspector_pick_down_node = INLAY_UI_NONE;
    storage->i18n = inlay_i18n_create();
    inlay_ui_sync_surface_i18n_locale(s);

    const uint32_t init_nodes = d.max_nodes < 256u ? d.max_nodes : 256u;
    const uint32_t init_text = d.max_text_bytes < kInitTextBytes ? d.max_text_bytes : kInitTextBytes;
    s->tree.nodes = static_cast<InlayUiNode*>(SDL_calloc(init_nodes, sizeof(InlayUiNode)));
    s->tree.styles = static_cast<NodeStyle*>(SDL_calloc(init_nodes, sizeof(NodeStyle)));
    s->tree.node_extra_idx = static_cast<uint32_t*>(SDL_malloc(size_t(init_nodes) * sizeof(uint32_t)));
    if (s->tree.node_extra_idx) {
        for (uint32_t i = 0u; i < init_nodes; ++i) s->tree.node_extra_idx[i] = INLAY_UI_NONE;
    }
    storage->node_drawn_ids = static_cast<uint32_t*>(SDL_calloc(init_nodes, sizeof(uint32_t)));
    storage->node_drawn_cap = storage->node_drawn_ids ? init_nodes : 0u;
    s->tree.node_capacity = init_nodes;

    const bool text_ok = inlay_grow_pod(s->tree.text, s->tree.text_capacity, init_text, init_text, d.max_text_bytes);
    const bool scratch_ok = ensure_json_scratch(s, 4096u);
    s->runtime = JS_NewRuntime();
    if (!s->tree.nodes || !s->tree.styles || !s->tree.node_extra_idx || !storage->node_drawn_ids || !text_ok || !s->tree.text ||
        !scratch_ok || !s->json_scratch || !s->runtime || !inlay_ui_save_state(s, "{}", 2u)) {
        inlay_surface_destroy(s);
        return nullptr;
    }
    JS_SetMemoryLimit(s->runtime, d.memory_limit_bytes);
    JS_SetMaxStackSize(s->runtime, d.max_stack_bytes);
    JS_SetInterruptHandler(s->runtime, inlay_ui_interrupt, s);
    JS_SetHostPromiseRejectionTracker(s->runtime, inlay_ui_rejection_tracker, s);
    s->js = JS_NewContext(s->runtime);
    if (!s->js) {
        inlay_surface_destroy(s);
        return nullptr;
    }
    JS_SetContextOpaque(s->js, s);
    storage->atom_memo_key = JS_NewAtom(s->js, "__memoKey");
    storage->atom_memo_rev = JS_NewAtom(s->js, "__memoRev");
    storage->atom_eb_key = JS_NewAtom(s->js, "__ebKey");
    return s;
}

INLAY_API void inlay_surface_destroy(InlaySurface* s) {
    if (!s) return;
    auto* storage = ext(s);
    SDL_free(s->actions);
    SDL_free(s->slots);
    SDL_free(s->content);
    SDL_free(s->terminals);
    SDL_free(storage->command_names);
    for (uint32_t i = 0u; i < storage->ls_count; ++i) {
        SDL_free(storage->ls_entries[i].key);
        SDL_free(storage->ls_entries[i].value);
    }
    SDL_free(storage->ls_entries);
    for (uint32_t i = 0u; i < storage->module_count; ++i) {
        SDL_free(storage->modules[i].source);
    }
    SDL_free(storage->modules);
    inlay_ui_clear_context(s);
    SDL_free(storage->action_policies);
    SDL_free(storage->async_actions);
    SDL_free(storage->async_action_names);
    SDL_free(storage->bootstrap_bc);
    SDL_free(storage->bootstrap_globals_bc);
    if (s->runtime) JS_FreeRuntime(s->runtime);
    inlay_ui_destroy_transient_state(s);
    SDL_free(s->cls_cache);
    SDL_free(s->cls_cache_strs);
    SDL_free(s->jsx_buf);
    SDL_free(s->json_scratch);
    SDL_free(s->edit_buffer);
    inlay_ui_inspector_clear_console(s);
    inlay_ui_strings_free(storage->ui_strings);
    inlay_i18n_destroy(storage->i18n);
    inlay_i18n_destroy(storage->host_i18n);
    SDL_free(storage->registered_fonts);
    SDL_free(storage->bundle_fonts);
    SDL_free(storage->active_bundle_font_slots);
    SDL_free(storage->free_bundle_font_slots);
    inlay_ui_free_bundle_assets(s->etch, storage->bundle_assets);
    SDL_free(storage);
}

INLAY_API bool inlay_surface_set_script(InlaySurface* s, EtchStr script) {
    if (!s || s->running || s->drawing || (!script.chars && script.length) ||
        script.length > kMaxScriptBytes) {
        return false;
    }
    return inlay_ui_load_script(s, script, false);
}

INLAY_API void inlay_surface_trim_memory(InlaySurface* s, bool aggressive) {
    if (!s || s->running || s->drawing) return;
    if (aggressive) {
        inlay_ui_clear_memo_cache(s);
        auto* storage = ext(s);
        SDL_free(storage->memo_cache);
        storage->memo_cache = nullptr;
        storage->memo_cache_cap = 0u;
        inlay_ui_free_content_widget_caches(s);
        inlay_ui_free_svg_icon_cache(s);
        inlay_ui_trim_bundle_textures(s);
        SDL_free(s->jsx_buf);
        s->jsx_buf = nullptr;
        s->jsx_cap = 0u;
        etch_request_redraw(s->etch);
    } else {
        inlay_ui_trim_document_cache(s);
    }
    if (s->runtime) JS_RunGC(s->runtime);
}

INLAY_API bool inlay_surface_set_state_json(InlaySurface* s, EtchStr json) {
    if (!s || !json.chars || !json.length) return false;
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (json.length > limit) return false;
    if (!s->js) return false;
    const JSValue parsed = inlay_ui_parse_json(s, json);
    if (JS_IsException(parsed)) {
        const JSValue exception = JS_GetException(s->js);
        JS_FreeValue(s->js, exception);
        inlay_ui_record_error(s, "Invalid state JSON");
        return false;
    }
    JS_FreeValue(s->js, parsed);
    if (!inlay_ui_save_state(s, json.chars, json.length)) return false;
    s->pending_state = true;
    s->state_dirty = false;
    etch_request_redraw(s->etch);
    return s->running || s->drawing || !s->loaded ? true : run_update(s, {}, {});
}

INLAY_API EtchStr inlay_surface_state_json(const InlaySurface* s) {
    if (!s) return {};
    if (s->state_dirty) inlay_ui_sync_state_json(const_cast<InlaySurface*>(s));
    return EtchStr{s->state, s->state_size, false};
}


INLAY_API uint64_t inlay_surface_memo_reused_nodes(const InlaySurface* s) {
    return s ? s->memo_reused_nodes : 0u;
}


INLAY_API bool inlay_surface_dispatch(InlaySurface* s, EtchStr name, EtchStr payload) {
    if (!s || !s->js || !s->loaded || s->running || s->drawing || !name.chars || !name.length ||
        name.length >= 64u || !payload.chars || !payload.length) {
        return false;
    }
    const uint32_t limit = s->desc.max_state_bytes ? s->desc.max_state_bytes : kDefaultMaxStateBytes;
    if (payload.length > limit) return false;
    return run_update(s, name, payload);
}


INLAY_API void inlay_surface_view(InlaySurface* s, const InlaySurfaceViewDesc* input_in) {
    InlaySurfaceViewDesc input = inlay_surface_view_desc_default();
    if (!s || !inlay_read_abi_struct(input_in, &input) || !input.id ||
        !std::isfinite(input.width_px) || !std::isfinite(input.height_px) ||
        etch_current_context() != s->etch || !etch_frame_in_progress(s->etch) ||
        s->running || s->drawing) {
        return;
    }
    ++s->frame_counter;
    ext(s)->last_view_id = input.id;

    const double current = inlay_ui_now_ms(s);
    if (s->path[0] && (current - ext(s)->last_hmr_check_ms) >= kHmrViewPollIntervalMs) {
        inlay_surface_poll_hmr(s);
    }
    if (s->pending_state && s->loaded && !s->stats.has_error) run_update(s, {}, {});
    if (ext(s)->pending_effects) inlay_ui_run_post_layout_effects(s);

    // Async native file/folder/save dialog completion bridge.
    if (s->loaded && !s->stats.has_error) {
        bool any_dialog_pending = false;
        uint32_t failed_tag = 0u;
        for (const auto& pd : ext(s)->pending_dialogs) {
            if (!pd.active) continue;
            any_dialog_pending = true;
            if (pd.start_failed) {
                failed_tag = pd.tag;
                break;
            }
        }
        if (any_dialog_pending) {
            char dscratch[8192];
            EtchArena darena = etch_arena_from_buffer(dscratch, sizeof(dscratch));
            EtchFileDialogResult dres{};
            if (failed_tag) {
                dres.ready = dres.cancelled = dres.error = true;
                dres.request_tag = failed_tag;
            } else {
                dres = etch_poll_file_dialog(s->etch, &darena);
            }
            if (dres.ready) {
                for (auto& pd : ext(s)->pending_dialogs) {
                    if (!pd.active || pd.tag != dres.request_tag) continue;
                    const JSValue resolve_fn = pd.settle[0];
                    const JSValue reject_fn = pd.settle[1];
                    pd = {};
                    const uint64_t start = SDL_GetPerformanceCounter();
                    inlay_ui_begin_tick(s);
                    JSValue obj = JS_NewObject(s->js);
                    JS_SetPropertyStr(s->js, obj, "cancelled", JS_NewBool(s->js, dres.cancelled));
                    JS_SetPropertyStr(s->js, obj, "error", JS_NewBool(s->js, dres.error));
                    if (!failed_tag) {
                        JS_SetPropertyStr(s->js, obj, "selectedFilter", JS_NewInt32(s->js, dres.selected_filter));
                    }
                    const JSValue parr = JS_NewArray(s->js);
                    for (uint32_t pi = 0u; pi < dres.path_count; ++pi) {
                        JS_SetPropertyUint32(s->js, parr, pi,
                            JS_NewStringLen(s->js, dres.paths[pi].chars ? dres.paths[pi].chars : "", dres.paths[pi].length));
                    }
                    JS_SetPropertyStr(s->js, obj, "paths", parr);
                    const JSValue call_r = JS_Call(s->js, resolve_fn, JS_UNDEFINED, 1, &obj);
                    JS_FreeValue(s->js, call_r);
                    JS_FreeValue(s->js, obj);
                    JS_FreeValue(s->js, resolve_fn);
                    JS_FreeValue(s->js, reject_fn);
                    if (!JS_HasException(s->js)) inlay_ui_rebuild(s, false);
                    inlay_ui_finish_tick_ex(s, start, true);
                    etch_request_redraw(s->etch);
                    break;
                }
            }
        }
    }

    // Command registry triggered-command dispatch -> global onCommand(id, state).
    if (s->loaded && !s->stats.has_error) {
        auto* stg = ext(s);
        uint32_t trig[8] = {};
        uint32_t trig_n = 0u;
        for (uint32_t pi = 0u; pi < stg->pending_cmd_count && trig_n < 8u; ++pi) {
            trig[trig_n++] = stg->pending_cmds[pi];
        }
        stg->pending_cmd_count = 0u;
        while (trig_n < 8u) {
            const uint32_t cid = etch_poll_triggered_command(s->etch);
            if (!cid) break;
            trig[trig_n++] = cid;
        }
        if (trig_n > 0u) {
            const uint64_t start = SDL_GetPerformanceCounter();
            inlay_ui_begin_tick(s);
            const JSValue global = JS_GetGlobalObject(s->js);
            const JSValue cmd_fn = JS_GetPropertyStr(s->js, global, "onCommand");
            if (JS_IsFunction(s->js, cmd_fn)) {
                for (uint32_t ti = 0u; ti < trig_n && !JS_HasException(s->js); ++ti) {
                    JSValue id_arg = JS_NewUint32(s->js, trig[ti]);
                    for (uint32_t ni = 0u; ni < stg->command_name_count; ++ni) {
                        if (stg->command_names[ni].id == trig[ti]) {
                            JS_FreeValue(s->js, id_arg);
                            id_arg = JS_NewString(s->js, stg->command_names[ni].name);
                            break;
                        }
                    }
                    JSValue args[2] = {id_arg, JS_GetPropertyStr(s->js, global, "state")};
                    const JSValue res = JS_Call(s->js, cmd_fn, global, 2, args);
                    JS_FreeValue(s->js, res);
                    JS_FreeValue(s->js, args[0]);
                    JS_FreeValue(s->js, args[1]);
                }
            }
            JS_FreeValue(s->js, cmd_fn);
            JS_FreeValue(s->js, global);
            if (!JS_HasException(s->js)) inlay_ui_rebuild(s, false);
            inlay_ui_finish_tick_ex(s, start, true);
            etch_request_redraw(s->etch);
        }
    }

    inlay_ui_dispatch_due_timers(s, current);

    {
        float eff_view_w = input.width_px;
        if (eff_view_w <= 0.f) {
            const EtchRect prev_b = etch_element_bounds(input.id);
            if (prev_b.w > 0.f) eff_view_w = prev_b.w;
        }
        if (eff_view_w > 0.f) {
            const bool had_width = ext(s)->has_view_width;
            const float prev_view_w = s->last_view_width_px;
            const uint8_t prev_bp = inlay_ui_responsive_width_bucket(prev_view_w);
            const uint8_t next_bp = inlay_ui_responsive_width_bucket(eff_view_w);
            s->last_view_width_px = eff_view_w;
            s->current_container_width_px = eff_view_w;
            ext(s)->has_view_width = true;
            if (s->tree.uses_responsive_cls && (!had_width || prev_bp != next_bp) &&
                s->js && s->loaded && !s->stats.has_error) {
                run_update(s, {}, {});
            } else if (ext(s)->container_width_count > 0u &&
                       (!had_width || std::fabs(eff_view_w - prev_view_w) > 0.5f)) {
                etch_request_redraw(s->etch);
            }
        } else if (s->tree.uses_responsive_cls && !ext(s)->has_view_width) {
            etch_request_redraw(s->etch);
        }
    }

    const auto changed = [](EtchSafeAreaInsets a, EtchSafeAreaInsets b) noexcept {
        return a.top != b.top || a.right != b.right || a.bottom != b.bottom || a.left != b.left;
    };
    if (s->loaded && !s->stats.has_error &&
        (((s->reads_mobile_insets & kReadsSafeArea) &&
          changed(s->last_safe_area, etch_window_safe_area_insets(s->etch, nullptr))) ||
         ((s->reads_mobile_insets & kReadsKeyboardInset) &&
          changed(s->last_keyboard_inset, etch_window_keyboard_insets(s->etch, nullptr))) ||
         inlay_ui_check_system_prefs_changed(s))) {
        run_update(s, {}, {});
    }

    const EtchTheme theme = etch_get_theme(s->etch);
    auto box = etch_box_desc_default();
    box.id = input.id;
    box.axis = ETCH_AXIS_COL;
    box.width = input.width_px > 0.f ? etch_sizing_fixed(input.width_px) : etch_sizing_grow(0.f, 0.f);
    box.height = input.height_px > 0.f ? etch_sizing_fixed(input.height_px) : etch_sizing_grow(0.f, 0.f);
    box.clip_children = true;
    etch_begin_box(&box);

    WidgetEvents events = {};
    {
        auto* stg = ext(s);
        const uint32_t need = s->tree.node_capacity > s->tree.node_count ? s->tree.node_capacity : s->tree.node_count;
        if (need > stg->node_drawn_cap) {
            if (inlay_grow_pod(stg->node_drawn_ids, stg->node_drawn_cap, need, 256u, s->desc.max_nodes)) {
                std::memset(stg->node_drawn_ids, 0, size_t(stg->node_drawn_cap) * sizeof(uint32_t));
            }
        }
        if (stg->node_drawn_ids && s->tree.node_count > 0u) {
            const uint32_t clear_n = s->tree.node_count <= stg->node_drawn_cap ? s->tree.node_count : stg->node_drawn_cap;
            std::memset(stg->node_drawn_ids, 0, size_t(clear_n) * sizeof(uint32_t));
        }
    }
    if (s->stats.has_error) {
        inlay_ui_draw_error_card(s, theme, s->error, false);
    } else {
        if (ext(s)->reload_error || ext(s)->runtime_error) inlay_ui_draw_error_card(s, theme, s->error, true);
        if (s->tree.node_count > 0u) {
            inlay_ui_prepare_vlist_cache(s);
            s->drawing = true;
            s->draw_parent_col = true;
            ext(s)->child_consumed_mask = 0u;
            ext(s)->child_bubbled_mask = 0u;
            ext(s)->draw_path_id = 0u;
            ext(s)->draw_eb_key = {};
            ext(s)->event_eb_tag_count = 0u;
            ext(s)->needs_container_rebuild = false;
            ext(s)->form_field_pool_used = 0u;
            ext(s)->safe_area_top_depth = 0u;
            ext(s)->draw_is_rtl = inlay_ui_effective_is_rtl(s);
            inlay_ui_draw_node(s, 0u, input.id, theme, &events);
            s->drawing = false;
            ext(s)->drawn_tree_rev = s->tree_revision;
            ext(s)->drawn_frame = s->frame_counter;
        }
    }
    etch_end_box();
    if (ext(s)->pending_effects) {
        if (ext(s)->drawn_tree_rev >= ext(s)->pending_effects_tree_rev) {
            if (ext(s)->effect_layout_marker_id == 0u) {
                uint32_t mid = etch_id_index(etch_id("__inlay_fx_layout"), ++ext(s)->effect_layout_epoch);
                if (mid == 0u) mid = 1u;
                ext(s)->effect_layout_marker_id = mid;
            }
            auto mbox = etch_box_desc_default();
            mbox.id = ext(s)->effect_layout_marker_id;
            mbox.attach_to = ETCH_ATTACH_ROOT;
            mbox.width = etch_sizing_fixed(1.f);
            mbox.height = etch_sizing_fixed(1.f);
            mbox.pointer_passthrough = true;
            mbox.hitbox_behavior = ETCH_HITBOX_PASSTHROUGH;
            etch_box(&mbox);
        }
        etch_request_redraw(s->etch);
    }

    if (!ext(s)->inspector_pick_mode && etch_back_button_pressed(s->etch)) {
        if (events.has_overlay_back && etch_consume_back_button(s->etch)) {
            if (events.overlay_select_id) {
                auto* select = inlay_ui_find_or_add_select_state(s, events.overlay_select_id);
                if (select) select->open = false;
                etch_request_redraw(s->etch);
            }
            const auto& back = events.overlay_back;
            inlay_ui_queue_event(s, &events, back.name, back.handler, back.payload);
        } else if (events.has_navigation_back && etch_consume_back_button(s->etch)) {
            const auto& back = events.navigation_back;
            inlay_ui_queue_event(s, &events, back.name, back.handler, back.payload);
        }
    }
    const bool dispatch_back = !ext(s)->inspector_pick_mode && s->back_handler_count &&
        !s->stats.has_error && etch_back_button_pressed(s->etch);
    inlay_ui_trim_document_cache(s);
    const WidgetEvent* dispatch_first = ext(s)->inspector_pick_mode ? nullptr : events.first;
    if ((dispatch_first || dispatch_back || s->pending_state || events.vlist_refill || ext(s)->needs_container_rebuild) &&
        s->js && s->loaded && !s->running) {
        ext(s)->needs_container_rebuild = false;
        run_batch(s, dispatch_first, dispatch_back);
    }
}

INLAY_API int32_t inlay_surface_next_timer_ms(const InlaySurface* s) {
    if (!s || !s->loaded || s->stats.has_error) return -1;
    if (ext(s)->pending_effects) return 0;
    bool has = false;
    double soonest = 0.0;
    for (uint32_t ti = 0u; ti < s->timer_cap; ++ti) {
        const auto& timer = s->timers[ti];
        if (JS_IsUndefined(timer.function)) continue;
        if (timer.is_raf) return 0;
        if (!has || timer.due < soonest) {
            soonest = timer.due;
            has = true;
        }
    }
    if (!has) return -1;
    const double rem = soonest - inlay_ui_now_ms(s);
    if (rem <= 0.0) return 0;
    const double ceiled = std::ceil(rem);
    return ceiled >= double(INT32_MAX) ? INT32_MAX : static_cast<int32_t>(ceiled);
}

INLAY_API InlaySurfaceStats inlay_surface_stats(const InlaySurface* s) {
    if (!s) return {};
    InlaySurfaceStats result = s->stats;
    result.cached_documents = s->doc_cache_count;
    result.has_error |= (ext(s)->reload_error || ext(s)->runtime_error);
    return result;
}

INLAY_API EtchStr inlay_surface_error(const InlaySurface* s) {
    if (!s) return {};
    return (s->stats.has_error || ext(s)->reload_error || ext(s)->runtime_error)
        ? EtchStr{s->error, static_cast<uint32_t>(std::strlen(s->error)), true} : EtchStr{};
}

INLAY_API const InlayUiNode* inlay_surface_nodes(const InlaySurface* s, uint32_t* count) {
    if (count) *count = s ? s->tree.node_count : 0u;
    return s ? s->tree.nodes : nullptr;
}
} // extern "C"

#endif // INLAY_ENABLE_SCRIPT
