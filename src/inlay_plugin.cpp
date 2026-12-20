#include "inlay/inlay_plugin_c.h"
#include <cstdlib>
#include <cstring>

struct InlayPluginSlot {
    bool used;
    char name[INLAY_PLUGIN_MAX_NAME + 1u];
    uint32_t required_permissions;
    uint32_t granted_permissions;
    void* user_data;
    InlayPluginInvokeFn invoke;
    InlayPluginDisposeFn dispose;
};

struct InlayPluginHost {
    uint32_t max_plugins;
    uint64_t max_input_bytes;
    uint64_t max_output_bytes;
    uint32_t host_permissions;
    InlayPluginSlot* slots;
    bool busy;
    InlayPluginStats stats;
};

struct PluginWriterState {
    unsigned char* bytes;
    uint32_t capacity;
    uint32_t written;
    bool overflow;
    bool invalid;
};

namespace {
constexpr uint32_t kAllPermissions = INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE |
                                     INLAY_PLUGIN_PERM_EXECUTE | INLAY_PLUGIN_PERM_ADMIN;
bool valid_permissions(uint32_t value) noexcept { return (value & ~kAllPermissions) == 0u; }
bool valid_slice(InlayPluginSlice s, uint32_t max_len, uint32_t min_len) noexcept {
    return s.length >= min_len && s.length <= max_len && (s.length == 0u || s.data != nullptr);
}
bool valid_token(InlayPluginSlice s, bool allow_slash) noexcept {
    if(!valid_slice(s, INLAY_PLUGIN_MAX_NAME, 1u)) return false;
    for(uint32_t i = 0; i < s.length; ++i) {
        const unsigned char c = static_cast<unsigned char>(s.data[i]);
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '-' || (allow_slash && (c == '/' || c == ':'));
        if(!ok) return false;
    }
    return true;
}
bool same_slice(InlayPluginSlice a, const char* b) noexcept {
    const size_t n = std::strlen(b);
    return a.length == n && std::memcmp(a.data, b, n) == 0;
}
InlayPluginSlot* find_slot(InlayPluginHost* host, InlayPluginSlice name) noexcept {
    for(uint32_t i = 0; i < host->max_plugins; ++i)
        if(host->slots[i].used && same_slice(name, host->slots[i].name)) return &host->slots[i];
    return nullptr;
}
}
extern "C" {
INLAY_API InlayPluginHost* inlay_plugin_host_create(uint32_t max_plugins, uint64_t max_input_bytes,
                                                    uint64_t max_output_bytes, uint32_t host_permissions) {
    if(max_plugins == 0u || max_plugins > 1024u || max_input_bytes == 0u || max_output_bytes == 0u ||
       max_input_bytes > (1ull << 30) || max_output_bytes > (1u << 30) || !valid_permissions(host_permissions)) return nullptr;
    auto* host = static_cast<InlayPluginHost*>(std::calloc(1u, sizeof(InlayPluginHost)));
    if(!host) return nullptr;
    host->slots = static_cast<InlayPluginSlot*>(std::calloc(max_plugins, sizeof(InlayPluginSlot)));
    if(!host->slots) { std::free(host); return nullptr; }
    host->max_plugins = max_plugins;host->max_input_bytes = max_input_bytes;
    host->max_output_bytes = max_output_bytes;host->host_permissions = host_permissions;
    return host;
}
INLAY_API void inlay_plugin_host_destroy(InlayPluginHost* host) {
    if(!host || host->busy) return;
    host->busy = true;
    for(uint32_t i = 0; i < host->max_plugins; ++i) {
        if(host->slots[i].used && host->slots[i].dispose) host->slots[i].dispose(host->slots[i].user_data);
        host->slots[i].used = false;
    }
    std::free(host->slots);std::free(host);
}
INLAY_API InlayPluginStatus inlay_plugin_register(InlayPluginHost* host, const InlayPluginDesc* desc,
                                                  uint32_t granted_permissions) {
    if(!host || !desc) return INLAY_PLUGIN_INVALID;
    if(host->busy) return INLAY_PLUGIN_BUSY;
    if(desc->struct_size != sizeof(InlayPluginDesc) || desc->abi_version != INLAY_PLUGIN_ABI_VERSION ||
       !desc->invoke || !valid_token(desc->name, false) ||
       (desc->version.length != 0u && !valid_slice(desc->version, 128u, 0u)) ||
       !valid_permissions(desc->required_permissions) || !valid_permissions(granted_permissions)) return INLAY_PLUGIN_INVALID;
    if(((desc->required_permissions | granted_permissions) & ~host->host_permissions) != 0u ||
       (desc->required_permissions & ~granted_permissions) != 0u) { ++host->stats.denied; return INLAY_PLUGIN_DENIED; }
    if(find_slot(host, desc->name)) return INLAY_PLUGIN_DUPLICATE;
    for(uint32_t i = 0; i < host->max_plugins; ++i) {
        auto& slot = host->slots[i];
        if(slot.used) continue;
        slot = {};
        std::memcpy(slot.name, desc->name.data, desc->name.length);
        slot.name[desc->name.length] = '\0';
        slot.required_permissions = desc->required_permissions;
        slot.granted_permissions = granted_permissions;
        slot.user_data = desc->user_data;slot.invoke = desc->invoke;slot.dispose = desc->dispose;slot.used = true;
        ++host->stats.registered;
        return INLAY_PLUGIN_OK;
    }
    ++host->stats.limited;return INLAY_PLUGIN_LIMIT;
}
INLAY_API InlayPluginStatus inlay_plugin_unregister(InlayPluginHost* host, InlayPluginSlice name) {
    if(!host || !valid_token(name, false)) return INLAY_PLUGIN_INVALID;
    if(host->busy) return INLAY_PLUGIN_BUSY;
    InlayPluginSlot* slot = find_slot(host, name);
    if(!slot) return INLAY_PLUGIN_NOT_FOUND;
    const auto dispose = slot->dispose; void* user = slot->user_data;
    slot->used = false;slot->dispose = nullptr;slot->user_data = nullptr;
    if(host->stats.registered) --host->stats.registered;
    if(dispose) {
        host->busy = true;
        dispose(user);
        host->busy = false;
    }
    return INLAY_PLUGIN_OK;
}
INLAY_API InlayPluginStatus inlay_plugin_invoke(InlayPluginHost* host, InlayPluginSlice name,
                                                uint32_t required_permission, InlayPluginSlice command,
                                                InlayPluginSlice input, void* output, uint32_t output_capacity,
                                                uint32_t* out_written) {
    if(out_written) *out_written = 0u;
    if(!host || !valid_token(name, false) || !valid_token(command, true) || !valid_permissions(required_permission) ||
       required_permission == 0u || (output_capacity != 0u && !output) ||
       !valid_slice(input, 0xffffffffu, 0u)) return INLAY_PLUGIN_INVALID;
    if(uint64_t(input.length) > host->max_input_bytes) { ++host->stats.limited; return INLAY_PLUGIN_LIMIT; }
    if(host->busy) { ++host->stats.busy; return INLAY_PLUGIN_BUSY; }
    InlayPluginSlot* slot = find_slot(host, name);
    if(!slot) { ++host->stats.denied; return INLAY_PLUGIN_NOT_FOUND; }
    if((required_permission & ~slot->granted_permissions) != 0u) { ++host->stats.denied; return INLAY_PLUGIN_DENIED; }
    const uint64_t capped = output_capacity < host->max_output_bytes ? output_capacity : host->max_output_bytes;
    const uint32_t capacity = static_cast<uint32_t>(capped);
    unsigned char* stage = capacity ? static_cast<unsigned char*>(std::malloc(capacity)) : nullptr;
    if(capacity && !stage) { ++host->stats.limited; return INLAY_PLUGIN_NO_MEMORY; }
    PluginWriterState state{stage, capacity, 0u, false, false};
    InlayPluginWriter writer{&state};
    InlayPluginCall call{sizeof(InlayPluginCall), command, input, slot->granted_permissions};
    host->busy = true;++host->stats.calls;
    const bool ok = slot->invoke(slot->user_data, &call, &writer);
    host->busy = false;
    const bool success = ok && !state.overflow && !state.invalid && state.written <= output_capacity && state.written <= host->max_output_bytes;
    InlayPluginStatus result = INLAY_PLUGIN_OK;
    if(!success) {
        if(state.overflow || (ok && state.written > output_capacity)) { ++host->stats.limited; result = INLAY_PLUGIN_LIMIT; }
        else { ++host->stats.failed; result = INLAY_PLUGIN_PLUGIN_ERROR; }
    } else {
        if(state.written && output) std::memcpy(output, stage, state.written);
        if(out_written) *out_written = state.written;
        ++host->stats.succeeded;host->stats.bytes_written += state.written;
    }
    std::free(stage);return result;
}
INLAY_API bool inlay_plugin_write(InlayPluginWriter* writer, const char* data, size_t length) {
    if(!writer || !writer->reserved) return false;
    auto& state = *static_cast<PluginWriterState*>(writer->reserved);
    if(length == 0u) return true;
    if(!data) { state.invalid = true; return false; }
    if(state.overflow || length > size_t(state.capacity - state.written)) { state.overflow = true; return false; }
    std::memcpy(state.bytes + state.written, data, length);
    state.written += static_cast<uint32_t>(length);
    return true;
}
INLAY_API InlayPluginStatus inlay_plugin_stats(const InlayPluginHost* host, InlayPluginStats* out) {
    if(!host || !out || out->struct_size != sizeof(InlayPluginStats)) return INLAY_PLUGIN_INVALID;
    *out = host->stats;out->struct_size = sizeof(InlayPluginStats);return INLAY_PLUGIN_OK;
}
}