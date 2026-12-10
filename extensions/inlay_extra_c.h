#ifndef INLAY_EXTRA_C_H
#define INLAY_EXTRA_C_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct InlaySurface;
struct InlayAsyncActionEvent;
typedef struct InlayExtra InlayExtra;
typedef struct InlayExtraTicket InlayExtraTicket;

typedef enum InlayExtraCapability {
    INLAY_EXTRA_SHARE, INLAY_EXTRA_PICK_PHOTO, INLAY_EXTRA_PICK_FILE,
    INLAY_EXTRA_DEEP_LINK, INLAY_EXTRA_LOCAL_NOTIFICATION, INLAY_EXTRA_PUSH_TOKEN,
    INLAY_EXTRA_BIOMETRIC, INLAY_EXTRA_CAPABILITY_COUNT
} InlayExtraCapability;
#define INLAY_EXTRA_BIT(cap) (UINT32_C(1) << (cap))
typedef enum InlayExtraStatus {
    INLAY_EXTRA_OK, INLAY_EXTRA_DENIED, INLAY_EXTRA_UNSUPPORTED, INLAY_EXTRA_CANCELLED,
    INLAY_EXTRA_INVALID, INLAY_EXTRA_FAILED, INLAY_EXTRA_BUSY
} InlayExtraStatus;

/* Only the host authorizes each action, on its owner thread. Absence of an audit
 * callback denies every supported action. Never infer OS permission from script.
 * For deep links authorize the incoming origin/path; never open a URL on behalf of a script.
 * Push tokens consent to the local caller only, not transmission to any server. */
typedef bool (*InlayExtraAuthorize)(void* user, InlayExtraCapability cap,
                                    const char* payload_json, size_t size);
/* Input is borrowed for the duration of start. On return the backend owns one
 * ticket reference and must call finish exactly once (also after cancellation).
 * Request sensitive OS consent in native UI as appropriate; do not cache it here. */
typedef void (*InlayExtraStart)(void* user, InlayExtraCapability cap, InlayExtraTicket* ticket,
                                const char* payload_json, size_t size);
typedef void (*InlayExtraCancel)(void* user, InlayExtraTicket* ticket);
typedef struct InlayExtraHost {
    uint32_t struct_size;
    uint32_t capabilities;
    InlayExtraAuthorize authorize;
    InlayExtraStart start;
    InlayExtraCancel cancel;
    void* user;
    /* Optional event handoff. Enable DEEP_LINK/PUSH_TOKEN in capabilities and
     * supply a verifier for incoming OS-validated events. Called only if a script
     * is currently waiting. Reject unexpected schemes, domains, paths or issuers.
     * Never log or send the token elsewhere. */
    bool (*accept_incoming)(void* user, InlayExtraCapability cap, const char* value, size_t size);
    /* Optional SDL_RegisterEvents(1) type to wake an idle owner; never carries payload or handles. */
    uint32_t wake_event_type;
} InlayExtraHost;

/* At most one registration per surface, before loading a script. Attach,
 * handle, drain, deliver and destroy belong to that same owner thread. Import share, pickPhotos,
 * pickFile, nextDeepLink, notify, pushToken, authenticateBiometric from 'inlay:extra'.
 * Host routes its normal poll_async_action events here. A false return leaves
 * unrelated events untouched. Call drain on the owner thread in the event loop.
 * Destroy only during surface shutdown, immediately before destroying the surface.
 * If attach fails, discard the not-yet-mounted surface; core action allowlists are
 * per-surface and cannot be removed individually. User data outlives native callbacks.
 *
 * Example: InlayExtraHost h = inlay_extra_native_host();
 * h.authorize = my_per_call_permission; h.user = my_app;
 * InlayExtra* extra = inlay_extra_attach(surface, &h);
 * On each nonempty polled event, pass &event to inlay_extra_handle(extra, &event)
 * before other handlers. Call inlay_extra_drain(extra) after draining events.
 * For APNs/FCM or validated OS link callbacks, additionally enable the matching
 * bit, set accept_incoming, and call inlay_extra_deliver on the owner thread.
 * Never hand a raw external intent to a script without validating its origin. */
InlayExtra* inlay_extra_attach(struct InlaySurface*, const InlayExtraHost*);
bool inlay_extra_handle(InlayExtra*, const struct InlayAsyncActionEvent*);
size_t inlay_extra_drain(InlayExtra*);
/* Owner thread only: deliver to the oldest waiting request, never cache unsolicited events. */
bool inlay_extra_deliver(InlayExtra*, InlayExtraCapability, const char* utf8, size_t size);
void inlay_extra_destroy(InlayExtra*);
typedef enum InlayExtraShareOutcome {
    INLAY_EXTRA_SHARE_PRESENTATION_REQUESTED, INLAY_EXTRA_SHARE_TARGET_SELECTED, INLAY_EXTRA_SHARE_COMPLETED
} InlayExtraShareOutcome;
void inlay_extra_finish_share(InlayExtraTicket*, InlayExtraShareOutcome);
/* share() resolves {outcome:"presentation_requested"|"target_selected"|"completed"}.
 * "presentation_requested" means the OS accepted the request, not proof of visibility.
 * "completed" means the OS reports activity completion, not message delivery.
 * Native share success uses finish_share; plain finish(OK) is not an outcome.
 * Picking resolves {locator:string,lease:number}. A zero lease means the host/OS
 * controls access and persistence is not promised. For an imported temporary
 * file pass the result to releasePick(result) when finished. Outstanding leases
 * are dropped on surface shutdown. At most 16 retained picks per surface.
 * cleanup consumes user exactly once, on any thread, even after cancellation.
 * Do not pass files the application does not own to a deletion callback. */
typedef void (*InlayExtraRelease)(void* user);
void inlay_extra_finish_pick(InlayExtraTicket*, const char* locator, size_t size,
                             InlayExtraRelease cleanup, void* user);
/* Native cancel may queue work to a platform thread. Retain before queuing,
 * release after consumption; these references do not settle the request. */
void inlay_extra_ticket_retain(InlayExtraTicket*);
void inlay_extra_ticket_release(InlayExtraTicket*);
/* May run on another thread. Copies text before returning; success results
 * are a UTF-8 string or null, failures have a stable JS 'code' member. Never
 * include credentials, biometrics, or file contents in the status message. */
void inlay_extra_finish(InlayExtraTicket*, InlayExtraStatus, const char* utf8, size_t size);
bool inlay_extra_cancelled(const InlayExtraTicket*);
/* Native adapters never authorize requests themselves. Set authorize/user before
 * attaching; desktop pickers use SDL's focused window.
 * Overriding start permits a host to select its own OS integration. */
/* Build-time upper bound; individual platforms may offer fewer operations. */
uint32_t inlay_extra_compiled_capabilities(void);
InlayExtraHost inlay_extra_native_host(void);
#ifdef __cplusplus
}
#endif
#endif
