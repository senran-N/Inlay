#ifndef INLAY_UPDATER_C_H
#define INLAY_UPDATER_C_H
#include <inlay/inlay_c.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct InlayUpdateTrust {
    uint32_t struct_size;
    uint8_t public_key[32];
    EtchStr application_id;
    uint64_t minimum_version;
} InlayUpdateTrust;

typedef struct InlayVerifiedBundle {
    const void* payload;
    size_t payload_size;
    uint64_t version;
} InlayVerifiedBundle;

/* The verified payload borrows the caller's immutable signed bytes. */
INLAY_API bool inlay_update_verify(const InlayUpdateTrust* trust, const void* signed_bytes,
                                   size_t size, InlayVerifiedBundle* out_bundle);
/* Atomically verify an Ed25519-signed bundle against `trust` and load it into `surface`.
   On verification or load failure, `surface` keeps its previous active VM and state untouched. */
INLAY_API bool inlay_surface_load_signed_bundle(InlaySurface* surface, const InlayUpdateTrust* trust,
                                                const void* signed_bytes, size_t size_bytes,
                                                uint64_t* out_version);

/* Authenticated, crash-recoverable full-bundle updates. directory must exist,
 * be persistent and private to the application. This API owns only its fixed
 * inlay-* filenames. Use one store per app/release channel. Local privileged
 * modification of the host or its persistent storage is outside this model.
 * Open holds an exclusive process lock until close. The signed factory bundle
 * seeds a new store or replaces a verified predecessor below the native floor.
 * An upgrade with an existing staged candidate can temporarily require space
 * for a third signed bundle; at most three fixed bundle filenames are used. */
typedef struct InlayUpdateStore InlayUpdateStore;
/* A factory is required only to seed a new store or advance an existing
 * authentic store to the installed host's higher minimum. Retry with the
 * signed factory only for NEED_FACTORY. An invalid manifest is never reset. */
typedef enum InlayUpdateOpenStatus {
    INLAY_UPDATE_OPEN_FAILED, INLAY_UPDATE_OPEN_READY, INLAY_UPDATE_OPEN_NEED_FACTORY
} InlayUpdateOpenStatus;
INLAY_API InlayUpdateStore* inlay_update_store_open_ex(const char* directory_utf8,
    const InlayUpdateTrust* trust, const void* factory_bytes, size_t factory_size,
    InlayUpdateOpenStatus* status);
INLAY_API InlayUpdateStore* inlay_update_store_open(const char* directory_utf8,
    const InlayUpdateTrust* trust, const void* factory_bytes, size_t factory_size);
INLAY_API void inlay_update_store_close(InlayUpdateStore* store);
/* Reject wrong identity, damaged data and releases no newer than the highest
 * accepted version. A readable queued release keeps priority. Only when its
 * file cannot be read may a newer authenticated release supersede it, in a
 * spare slot. A running trial is never superseded. No high-water reset.
 * A failed stage never replaces the confirmed slot. */
INLAY_API bool inlay_update_stage(InlayUpdateStore* store, const void* signed_bytes, size_t size);
/* Synchronous, transport-independent receipt. The host explicitly supplies
 * exactly wire_size bytes from an approved source. A reader may return short
 * chunks; zero means failure/end and must not block indefinitely. Never reads
 * past wire_size; no URL handling, network permission or JS exposure here.
 * Always stages through the same complete Ed25519 verification and store rules. */
typedef size_t (*InlayUpdateReadFn)(void* user, void* destination, size_t capacity);
INLAY_API bool inlay_update_stage_delta(InlayUpdateStore* store, size_t wire_size,
                                        InlayUpdateReadFn read, void* user);
/* Call once per open. The selected verified payload remains valid until close.
 * A trial must be confirmed only after successful application startup. If a
 * process exits before that confirmation, the next open uses the stable slot. */
/* DEFERRED selects the stable release for this launch, retaining a staged
 * candidate after temporary file/memory failure. REJECTED selects stable
 * when contents or version failed verification: this candidate is not retried. */
typedef enum InlayUpdateSelection {
    INLAY_UPDATE_SELECTION_FAILED, INLAY_UPDATE_SELECTION_STABLE, INLAY_UPDATE_SELECTION_TRIAL,
    INLAY_UPDATE_SELECTION_DEFERRED, INLAY_UPDATE_SELECTION_REJECTED
} InlayUpdateSelection;
INLAY_API InlayUpdateSelection inlay_update_begin_ex(InlayUpdateStore* store, InlayVerifiedBundle* out_bundle);
INLAY_API bool inlay_update_begin(InlayUpdateStore* store, InlayVerifiedBundle* out_bundle);
INLAY_API bool inlay_update_confirm(InlayUpdateStore* store);

#ifdef __cplusplus
}
#endif
#endif
