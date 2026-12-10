#ifndef INLAY_NET_C_H
#define INLAY_NET_C_H
#include <inlay/inlay_c.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Called on the surface owner thread with a borrowed URL. */
typedef void (*InlayNetAuditFn)(EtchStr url, void* user_data);
typedef struct InlayNetPolicy {
    uint32_t struct_size;
    const EtchStr* origins; /* Absolute http(s)/ws(s) origins. Scheme, host and port must match. */
    uint32_t origin_count, max_connections, timeout_ms;
    InlayNetAuditFn denied;
    void* user_data;
} InlayNetPolicy;
INLAY_API InlayNetPolicy inlay_net_policy_default(void);
/* The surface owns the copied policy and cancels its requests on destruction or successful reload. */
INLAY_API bool inlay_net_attach(InlaySurface* surface, const InlayNetPolicy* policy);
/* Reads {"permissions":{"net":["https://example.org"]}} before mounting a project. */
INLAY_API bool inlay_net_attach_manifest(InlaySurface* surface, EtchStr json);
/* Owner-thread query for hosts waiting on pending I/O. */
INLAY_API bool inlay_net_pending(const InlaySurface* surface);
#ifdef __cplusplus
}
#endif
#endif
