#ifndef INLAY_PLUGIN_C_H
#define INLAY_PLUGIN_C_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <inlay/inlay_c.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INLAY_PLUGIN_ABI_VERSION 1u
#define INLAY_PLUGIN_MAX_NAME 63u

typedef enum InlayPluginPermissions {
    INLAY_PLUGIN_PERM_NONE = 0u,
    INLAY_PLUGIN_PERM_READ = 1u << 0,
    INLAY_PLUGIN_PERM_WRITE = 1u << 1,
    INLAY_PLUGIN_PERM_EXECUTE = 1u << 2,
    INLAY_PLUGIN_PERM_ADMIN = 1u << 3
} InlayPluginPermissions;

typedef enum InlayPluginStatus {
    INLAY_PLUGIN_OK = 0,
    INLAY_PLUGIN_INVALID = 1,
    INLAY_PLUGIN_NOT_FOUND = 2,
    INLAY_PLUGIN_DUPLICATE = 3,
    INLAY_PLUGIN_DENIED = 4,
    INLAY_PLUGIN_LIMIT = 5,
    INLAY_PLUGIN_PLUGIN_ERROR = 6,
    INLAY_PLUGIN_BUSY = 7,
    INLAY_PLUGIN_NO_MEMORY = 8
} InlayPluginStatus;

typedef struct InlayPluginSlice { const char* data; uint32_t length; } InlayPluginSlice;
typedef struct InlayPluginHost InlayPluginHost;
typedef struct InlayPluginWriter { void* reserved; } InlayPluginWriter;

typedef struct InlayPluginCall {
    uint32_t struct_size;
    InlayPluginSlice command;
    InlayPluginSlice input;
    uint32_t granted_permissions;
} InlayPluginCall;

typedef bool (*InlayPluginInvokeFn)(void* user_data, const InlayPluginCall* call, InlayPluginWriter* output);
typedef void (*InlayPluginDisposeFn)(void* user_data);

typedef struct InlayPluginDesc {
    uint32_t struct_size;
    uint32_t abi_version;
    InlayPluginSlice name;
    InlayPluginSlice version;
    uint32_t required_permissions;
    void* user_data;
    InlayPluginInvokeFn invoke;
    InlayPluginDisposeFn dispose;
} InlayPluginDesc;

typedef struct InlayPluginStats {
    uint32_t struct_size;
    uint32_t registered;
    uint64_t calls;
    uint64_t succeeded;
    uint64_t failed;
    uint64_t denied;
    uint64_t limited;
    uint64_t busy;
    uint64_t bytes_written;
} InlayPluginStats;

/* Native plugins run in-process and must be memory-safe code. This boundary
   enforces capability grants, bounded input/output, staging-buffer atomicity,
   reentrancy rejection and deterministic lifecycle rather than process isolation. */
INLAY_API InlayPluginHost* inlay_plugin_host_create(uint32_t max_plugins, uint64_t max_input_bytes,
                                                    uint64_t max_output_bytes, uint32_t host_permissions);
/* Destroy only outside plugin callbacks. A call during invoke or dispose has no effect. */
INLAY_API void inlay_plugin_host_destroy(InlayPluginHost* host);
INLAY_API InlayPluginStatus inlay_plugin_register(InlayPluginHost* host, const InlayPluginDesc* desc,
                                                  uint32_t granted_permissions);
INLAY_API InlayPluginStatus inlay_plugin_unregister(InlayPluginHost* host, InlayPluginSlice name);
INLAY_API InlayPluginStatus inlay_plugin_invoke(InlayPluginHost* host, InlayPluginSlice name,
                                                uint32_t required_permission, InlayPluginSlice command,
                                                InlayPluginSlice input, void* output, uint32_t output_capacity,
                                                uint32_t* out_written);
INLAY_API bool inlay_plugin_write(InlayPluginWriter* writer, const char* data, size_t length);
INLAY_API InlayPluginStatus inlay_plugin_stats(const InlayPluginHost* host, InlayPluginStats* out);
/* Attach a host to an InlaySurface so invokeNativePlugin() can reach it. The caller owns host and keeps it alive while attached. */
INLAY_API bool inlay_surface_set_plugin_host(InlaySurface* surface, InlayPluginHost* host);

#ifdef __cplusplus
}
#endif
#endif