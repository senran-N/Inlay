#ifndef INLAY_CARDS_C_H
#define INLAY_CARDS_C_H
#include <inlay/inlay_c.h>
#include <inlay/inlay_updater_c.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sandboxed, streaming-aware interactive TSX / signed-bundle card host for
   InlayDoc fenced code blocks (e.g. ```inlay-card ... ```).
   Each live card runs inside a capability-isolated child InlaySurface with
   bounded memory, CPU tick budget, LRU eviction, and explicit action allowlist. */
typedef struct InlayCardHost InlayCardHost;

typedef void (*InlayCardActionFn)(InlayCardHost* host, uint32_t block_index,
                                  EtchStr action_name, EtchStr payload_json,
                                  void* user_data);

typedef struct InlayCardHostDesc {
    uint32_t struct_size;
    EtchStr fence_languages_csv;    /* Comma-separated fence tags (empty = "inlay-card,inlay-tsx"). */
    uint32_t max_cached_cards;      /* 0 = default 16 (clamped to 1..128). LRU eviction when full. */
    size_t card_memory_limit_bytes; /* 0 = default 4 MiB (clamped to 512 KiB..32 MiB). */
    float card_max_tick_ms;         /* 0 = default 16.0 ms (clamped to 1..250 ms). */
    uint32_t card_max_nodes;        /* 0 = default 2048 (clamped to 64..16384). */
    float default_height_px;        /* 0 = default 120.0 px initial height estimate. */
    float max_card_height_px;       /* 0 = default 720.0 px (clamped to 64..4096). */
    bool require_signature;         /* Require base64 Ed25519-signed bundle verified by `trust`. */
    InlayUpdateTrust trust;         /* Trust anchor used only when `require_signature` is true. */
    EtchStr allowed_actions_csv;    /* Comma-separated allowlisted action names cards may invoke. */
    InlayCardActionFn on_action;    /* Optional host callback for allowlisted card actions. */
    void* action_user_data;
    InlayActionAuditFn audit_fn;    /* Optional per-action audit hook forwarded to card surfaces. */
    void* audit_user_data;
} InlayCardHostDesc;

typedef struct InlayCardHostStats {
    uint32_t struct_size;
    uint32_t active_cards;
    uint32_t error_cards;
    uint32_t streaming_cards;
    uint64_t compiled_total;
    uint64_t evicted_total;
    uint64_t signature_rejections;
    uint64_t cache_hits;
    uint64_t cache_misses;
} InlayCardHostStats;

INLAY_API InlayCardHostDesc inlay_card_host_desc_default(void);
INLAY_API InlayCardHost* inlay_card_host_create(EtchContext* ctx, const InlayCardHostDesc* desc);
INLAY_API void inlay_card_host_destroy(InlayCardHost* host);

/* Push shared host JSON state into all active and future cards (must be valid JSON). */
INLAY_API bool inlay_card_host_set_state_json(InlayCardHost* host, EtchStr json_utf8);

/* Dispatch an event to the card at `block_index`, or UINT32_MAX to broadcast to all active cards. */
INLAY_API bool inlay_card_host_dispatch(InlayCardHost* host, uint32_t block_index,
                                        EtchStr name, EtchStr payload_json);

/* Associate a document so the host can distinguish open streaming fences from completed blocks. */
INLAY_API void inlay_card_host_set_document(InlayCardHost* host, const InlayDoc* doc);

/* Attach custom fence estimate/render hooks to an InlayDocViewDesc (preserves highlight hooks). */
INLAY_API bool inlay_card_host_attach_doc_view(InlayCardHost* host, const InlayDoc* doc,
                                               InlayDocViewDesc* inout_view_desc);

/* Bind the card host to a parent InlaySurface's <Doc> custom-fence hooks. */
INLAY_API bool inlay_card_host_bind_surface(InlayCardHost* host, InlaySurface* surface,
                                            const InlayDoc* doc);

/* Destroy all cached card surfaces (e.g., on conversation reset or aggressive memory trim). */
INLAY_API void inlay_card_host_clear(InlayCardHost* host);

/* Read operational metrics. */
INLAY_API bool inlay_card_host_stats(const InlayCardHost* host, InlayCardHostStats* out_stats);

#ifdef __cplusplus
}
#endif
#endif
