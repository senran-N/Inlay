#include "inlay_ui_internal.h"
#include <cstring>

// ============================================================================
// Reusable Host Row/Tree Model (Available Both With & Without Script Engine)
// ============================================================================

constexpr uint32_t kModelChangeHistoryCap = 16u;

struct InlayModel {
    InlayModelReadFn read_fn;
    void* user_data;
    EtchContext* bound_ctx;
    uint32_t count;
    uint64_t revision;
    InlayModelChange last_change;
    int64_t pending_scroll_row_delta;
    uint32_t last_structural_index;
    InlayModelChange history[kModelChangeHistoryCap];
    uint32_t history_head;
    uint32_t history_count;
};

namespace {

void model_wake_context(const InlayModel* model) noexcept {
    EtchContext* ctx = model->bound_ctx ? model->bound_ctx : etch_current_context();
    if (ctx) {
        etch_request_redraw(ctx);
        etch_wake_up(ctx);
    }
}

void model_record_change(InlayModel* model, InlayModelChangeKind kind,
                         uint32_t first_row, uint32_t count, uint32_t dst_row) noexcept {
    ++model->revision;
    const InlayModelChange ch = {kind, first_row, count, dst_row, model->revision};
    model->last_change = ch;
    model->history[model->history_head] = ch;
    model->history_head = (model->history_head + 1u) % kModelChangeHistoryCap;
    if (model->history_count < kModelChangeHistoryCap) ++model->history_count;
    model_wake_context(model);
}

} // namespace

bool inlay_ui_model_read(const InlayModel* model, uint32_t index, InlayModelRow* out_row) noexcept {
    if (!model || !model->read_fn || !out_row || index >= model->count) return false;
    *out_row = {};
    return model->read_fn(index, out_row, model->user_data);
}

bool inlay_ui_model_replay_scroll_delta(const InlayModel* model, uint64_t since_rev,
                                        uint32_t first_visible, int64_t* out_row_delta) noexcept {
    if (!model || !out_row_delta || model->revision <= since_rev || model->history_count == 0u) {
        if (out_row_delta) *out_row_delta = 0;
        return false;
    }
    const uint32_t oldest =
        (model->history_head + kModelChangeHistoryCap - model->history_count) % kModelChangeHistoryCap;
    if (since_rev > 0u && model->history[oldest].revision > since_rev + 1u) {
        *out_row_delta = 0;
        return false;
    }
    int64_t cur_vis = static_cast<int64_t>(first_visible);
    int64_t delta = 0;
    for (uint32_t i = 0u; i < model->history_count; ++i) {
        const InlayModelChange& ch = model->history[(oldest + i) % kModelChangeHistoryCap];
        if (ch.revision <= since_rev) continue;
        if (ch.kind == INLAY_MODEL_CHANGE_RESET) {
            *out_row_delta = 0;
            return false;
        }
        if (ch.kind == INLAY_MODEL_CHANGE_INSERT) {
            if (static_cast<int64_t>(ch.first_row) < cur_vis) {
                const int64_t add = static_cast<int64_t>(ch.count);
                delta += add;
                cur_vis += add;
            }
        } else if (ch.kind == INLAY_MODEL_CHANGE_REMOVE) {
            if (static_cast<int64_t>(ch.first_row) < cur_vis) {
                const int64_t avail_above = cur_vis - static_cast<int64_t>(ch.first_row);
                const int64_t sub = static_cast<int64_t>(ch.count) < avail_above
                    ? static_cast<int64_t>(ch.count)
                    : avail_above;
                delta -= sub;
                cur_vis -= sub;
            }
        } else if (ch.kind == INLAY_MODEL_CHANGE_MOVE) {
            const int64_t from = static_cast<int64_t>(ch.first_row);
            const int64_t cnt = static_cast<int64_t>(ch.count);
            const int64_t to = static_cast<int64_t>(ch.dst_row);
            if (cnt > 0 && from != to) {
                int64_t next_vis = cur_vis;
                if (cur_vis >= from && cur_vis < from + cnt) {
                    next_vis = to + (cur_vis - from);
                } else {
                    const int64_t after_rem = (from < cur_vis) ? (cur_vis - cnt) : cur_vis;
                    next_vis = (to <= after_rem) ? (after_rem + cnt) : after_rem;
                }
                delta += (next_vis - cur_vis);
                cur_vis = next_vis;
            }
        }
    }
    *out_row_delta = delta;
    return delta != 0;
}

void inlay_ui_model_bind_context_if_unset(InlayModel* model, EtchContext* ctx) noexcept {
    if (model && !model->bound_ctx) {
        model->bound_ctx = ctx;
    }
}

extern "C" {
INLAY_API InlayModel* inlay_model_create(InlayModelReadFn read_fn, void* user_data) {
    if (!read_fn) return nullptr;
    auto* m = static_cast<InlayModel*>(SDL_calloc(1u, sizeof(InlayModel)));
    if (!m) return nullptr;
    m->read_fn = read_fn;
    m->user_data = user_data;
    m->count = 0u;
    m->revision = 1u;
    return m;
}

INLAY_API void inlay_model_destroy(InlayModel* model) {
    SDL_free(model);
}

INLAY_API void inlay_model_bind_context(InlayModel* model, EtchContext* ctx) {
    if (!model) return;
    model->bound_ctx = ctx;
}

INLAY_API void inlay_model_set_count(InlayModel* model, uint32_t count) {
    if (!model) return;
    if (model->count != count) {
        model->count = count;
        model->pending_scroll_row_delta = 0;
        model->last_structural_index = 0u;
        model_record_change(model, INLAY_MODEL_CHANGE_RESET, 0u, count, 0u);
    }
}

INLAY_API void inlay_model_notify_change(InlayModel* model, uint32_t first_row, uint32_t count) {
    if (!model) return;
    model_record_change(model, INLAY_MODEL_CHANGE_UPDATE, first_row, count, 0u);
}

INLAY_API void inlay_model_notify_insert(InlayModel* model, uint32_t index, uint32_t count) {
    if (!model || count == 0u) return;
    const uint32_t clamped_idx = index <= model->count ? index : model->count;
    const uint32_t max_add = UINT32_MAX - model->count;
    const uint32_t added = count <= max_add ? count : max_add;
    if (added == 0u) return;
    model->count += added;
    model->pending_scroll_row_delta += static_cast<int64_t>(added);
    model->last_structural_index = clamped_idx;
    model_record_change(model, INLAY_MODEL_CHANGE_INSERT, clamped_idx, added, 0u);
}

INLAY_API void inlay_model_notify_remove(InlayModel* model, uint32_t index, uint32_t count) {
    if (!model || count == 0u) return;
    const uint32_t avail = index < model->count ? (model->count - index) : 0u;
    const uint32_t removed = count <= avail ? count : avail;
    if (removed == 0u) return;
    model->count -= removed;
    model->pending_scroll_row_delta -= static_cast<int64_t>(removed);
    model->last_structural_index = index;
    model_record_change(model, INLAY_MODEL_CHANGE_REMOVE, index, removed, 0u);
}

INLAY_API void inlay_model_notify_move(InlayModel* model, uint32_t from_index, uint32_t to_index, uint32_t count) {
    if (!model || count == 0u) return;
    model_record_change(model, INLAY_MODEL_CHANGE_MOVE, from_index, count, to_index);
}

INLAY_API bool inlay_model_last_change(const InlayModel* model, InlayModelChange* out) {
    if (!model || !out) return false;
    if (model->last_change.kind == INLAY_MODEL_CHANGE_NONE) {
        *out = {};
        return false;
    }
    *out = model->last_change;
    return true;
}

INLAY_API uint32_t inlay_model_count(const InlayModel* model) {
    return model ? model->count : 0u;
}

INLAY_API uint64_t inlay_model_revision(const InlayModel* model) {
    return model ? model->revision : 0u;
}
} // extern "C"
