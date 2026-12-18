#include <inlay/inlay_cards_c.h>
#include "inlay_internal.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t kDefaultMaxCachedCards = 16u;
constexpr uint32_t kMaxCachedCardsCap = 128u;
constexpr size_t kMinCardMemory = 512u * 1024u;
constexpr size_t kDefaultCardMemory = 4u * 1024u * 1024u;
constexpr size_t kMaxCardMemory = 32u * 1024u * 1024u;
constexpr float kMinCardTickMs = 1.0f;
constexpr float kDefaultCardTickMs = 16.0f;
constexpr float kMaxCardTickMs = 250.0f;
constexpr uint32_t kMinCardNodes = 64u;
constexpr uint32_t kDefaultCardNodes = 2048u;
constexpr uint32_t kMaxCardNodes = 16384u;
constexpr float kDefaultHeightPx = 120.0f;
constexpr float kMinCardHeightPx = 48.0f;
constexpr float kMaxCardHeightFloorPx = 64.0f;
constexpr float kDefaultMaxCardHeightPx = 720.0f;
constexpr float kMaxCardHeightCapPx = 4096.0f;
constexpr float kStreamingCardHeightPx = 104.0f;
constexpr uint32_t kMaxFenceTags = 16u;
constexpr uint32_t kMaxAllowedActions = 64u;
constexpr uint32_t kMaxTagLen = 32u;
constexpr uint32_t kMaxActionNameLen = 64u;
constexpr size_t kMaxSignedCardDecodedBytes = 16u * 1024u * 1024u;
constexpr uint8_t kMaxHeightSyncRedraws = 3u;

struct TagName {
    char value[kMaxTagLen];
    uint32_t length;
};

struct ActionName {
    char value[kMaxActionNameLen];
    uint32_t length;
};

struct CardActionBinding {
    InlayCardHost* host;
    uint32_t slot_index;
    uint32_t action_index;
};

struct CardSlot {
    bool active;
    bool compiled_ok;
    bool sig_rejected;
    bool show_source;
    bool needs_height_sync;
    uint8_t height_redraws;
    uint32_t block_index;
    uint32_t body_len;
    uint64_t body_hash;
    uint64_t body_hash_hi;
    uint64_t last_used_tick;
    uint64_t verified_version;
    float measured_height_px;
    float last_avail_w;
    InlaySurface* surface;
    char error_msg[256];
};

static uint64_t fnv1a_64(const char* data, uint32_t len) noexcept {
    uint64_t h = 14695981039346656037ull;
    for (uint32_t i = 0u; i < len; ++i) {
        h ^= static_cast<uint8_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

static uint64_t fnv1a_64_hi(const char* data, uint32_t len) noexcept {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ (uint64_t(len) * 0xBF58476D1CE4E5B9ull);
    for (uint32_t i = len; i > 0u; --i) {
        h ^= static_cast<uint8_t>(data[i - 1u]);
        h *= 0x94D049BB133111EBull;
        h ^= (h >> 31);
    }
    return h;
}

static char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

static bool ascii_ieq(const char* a, uint32_t alen, const char* b, uint32_t blen) noexcept {
    if (alen != blen) return false;
    for (uint32_t i = 0u; i < alen; ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

static bool is_ascii_ws(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static void trim_slice(const char*& p, uint32_t& len) noexcept {
    while (len > 0u && is_ascii_ws(p[0])) { ++p; --len; }
    while (len > 0u && is_ascii_ws(p[len - 1u])) { --len; }
}

static uint32_t parse_tags_csv(EtchStr csv, TagName out[kMaxFenceTags]) noexcept {
    const char* src = (csv.chars && csv.length > 0u) ? csv.chars : "inlay-card,inlay-tsx";
    const uint32_t total = (csv.chars && csv.length > 0u) ? csv.length : 20u;
    uint32_t count = 0u;
    uint32_t pos = 0u;
    while (pos < total && count < kMaxFenceTags) {
        uint32_t end = pos;
        while (end < total && src[end] != ',') ++end;
        const char* seg = src + pos;
        uint32_t slen = end - pos;
        trim_slice(seg, slen);
        if (slen > 0u && slen < kMaxTagLen) {
            bool dup = false;
            for (uint32_t i = 0u; i < count; ++i) {
                if (ascii_ieq(out[i].value, out[i].length, seg, slen)) { dup = true; break; }
            }
            if (!dup) {
                std::memcpy(out[count].value, seg, slen);
                out[count].value[slen] = '\0';
                out[count].length = slen;
                ++count;
            }
        }
        pos = (end < total) ? (end + 1u) : total;
    }
    if (count == 0u) {
        std::memcpy(out[0].value, "inlay-card", 11u);
        out[0].length = 10u;
        count = 1u;
    }
    return count;
}

static uint32_t parse_actions_csv(EtchStr csv, ActionName out[kMaxAllowedActions]) noexcept {
    if (!csv.chars || csv.length == 0u) return 0u;
    uint32_t count = 0u;
    uint32_t pos = 0u;
    while (pos < csv.length && count < kMaxAllowedActions) {
        uint32_t end = pos;
        while (end < csv.length && csv.chars[end] != ',') ++end;
        const char* seg = csv.chars + pos;
        uint32_t slen = end - pos;
        trim_slice(seg, slen);
        if (slen > 0u && slen < kMaxActionNameLen && !std::memchr(seg, 0, slen)) {
            bool dup = false;
            for (uint32_t i = 0u; i < count; ++i) {
                if (out[i].length == slen && std::memcmp(out[i].value, seg, slen) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                std::memcpy(out[count].value, seg, slen);
                out[count].value[slen] = '\0';
                out[count].length = slen;
                ++count;
            }
        }
        pos = (end < csv.length) ? (end + 1u) : csv.length;
    }
    return count;
}

static int b64_val(unsigned char c) noexcept {
    if (c >= 'A' && c <= 'Z') return int(c - 'A');
    if (c >= 'a' && c <= 'z') return int(c - 'a') + 26;
    if (c >= '0' && c <= '9') return int(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool decode_base64_alloc(EtchStr input, uint8_t** out_bytes, size_t* out_len) noexcept {
    *out_bytes = nullptr;
    *out_len = 0u;
    if (!input.chars || input.length == 0u) return false;
    size_t non_ws = 0u;
    for (uint32_t i = 0u; i < input.length; ++i) {
        if (!is_ascii_ws(input.chars[i])) ++non_ws;
    }
    if (non_ws == 0u || (non_ws % 4u) != 0u) return false;
    const size_t max_out = (non_ws / 4u) * 3u;
    if (max_out > kMaxSignedCardDecodedBytes) return false;
    auto* buf = static_cast<uint8_t*>(SDL_malloc(max_out ? max_out : 1u));
    if (!buf) return false;

    size_t out_pos = 0u;
    int quad[4] = {};
    int qlen = 0;
    int pad_seen = 0;
    for (uint32_t i = 0u; i < input.length; ++i) {
        const char ch = input.chars[i];
        if (is_ascii_ws(ch)) continue;
        if (ch == '=') {
            if (qlen < 2 || pad_seen >= 2) { SDL_free(buf); return false; }
            quad[qlen++] = -2;
            ++pad_seen;
        } else {
            if (pad_seen > 0) { SDL_free(buf); return false; }
            const int v = b64_val(static_cast<unsigned char>(ch));
            if (v < 0) { SDL_free(buf); return false; }
            quad[qlen++] = v;
        }
        if (qlen == 4) {
            if (quad[0] < 0 || quad[1] < 0) { SDL_free(buf); return false; }
            buf[out_pos++] = static_cast<uint8_t>((quad[0] << 2) | (quad[1] >> 4));
            if (quad[2] == -2) {
                if (quad[3] != -2) { SDL_free(buf); return false; }
            } else {
                buf[out_pos++] = static_cast<uint8_t>(((quad[1] & 0x0F) << 4) | (quad[2] >> 2));
                if (quad[3] != -2) {
                    buf[out_pos++] = static_cast<uint8_t>(((quad[2] & 0x03) << 6) | quad[3]);
                }
            }
            qlen = 0;
        }
    }
    if (qlen != 0 || out_pos == 0u) {
        SDL_free(buf);
        return false;
    }
    *out_bytes = buf;
    *out_len = out_pos;
    return true;
}

static void set_slot_error(CardSlot& slot, const char* msg) noexcept {
    if (!msg || !msg[0]) msg = "Card failed to load";
    const size_t n = std::strlen(msg);
    const size_t copy = n < sizeof(slot.error_msg) - 1u ? n : sizeof(slot.error_msg) - 1u;
    std::memcpy(slot.error_msg, msg, copy);
    slot.error_msg[copy] = '\0';
}

static EtchColor blend_tint(EtchColor base, EtchColor accent, float t) noexcept {
    auto ch = [t](uint8_t a, uint8_t b) -> uint8_t {
        const float v = float(a) * (1.f - t) + float(b) * t;
        return static_cast<uint8_t>(v < 0.f ? 0.f : (v > 255.f ? 255.f : v + 0.5f));
    };
    return {ch(base.r, accent.r), ch(base.g, accent.g), ch(base.b, accent.b), 255u};
}

} // namespace

struct InlayCardHost {
    EtchContext* ctx;
    InlayCardHostDesc desc;
    const InlayDoc* doc;
    TagName fence_tags[kMaxFenceTags];
    uint32_t fence_tag_count;
    ActionName allowed_actions[kMaxAllowedActions];
    uint32_t allowed_action_count;
    CardSlot* slots;
    uint32_t slot_capacity;
    CardActionBinding* bindings;
    InlaySurface** retired;
    uint32_t retired_count;
    uint32_t retired_cap;
    size_t last_frame_arena_used;
    char* state_json;
    uint32_t state_json_len;
    uint64_t lru_clock;
    uint64_t compiled_total;
    uint64_t evicted_total;
    uint64_t signature_rejections;
    uint64_t cache_hits;
    uint64_t cache_misses;
};

namespace {

static void flush_retired_surfaces(InlayCardHost* host) noexcept {
    if (!host || host->retired_count == 0u) return;
    for (uint32_t i = 0u; i < host->retired_count; ++i) {
        if (host->retired[i]) inlay_surface_destroy(host->retired[i]);
    }
    host->retired_count = 0u;
}

static void retire_surface(InlayCardHost* host, InlaySurface* surf) noexcept {
    if (!surf) return;
    if (host && host->ctx && etch_frame_in_progress(host->ctx)) {
        if (host->retired_count == host->retired_cap) {
            const uint32_t next = host->retired_cap ? (host->retired_cap * 2u) : 8u;
            auto* grown = static_cast<InlaySurface**>(
                SDL_realloc(host->retired, size_t(next) * sizeof(InlaySurface*)));
            if (grown) {
                host->retired = grown;
                host->retired_cap = next;
            }
        }
        if (host->retired_count < host->retired_cap) {
            host->retired[host->retired_count++] = surf;
            return;
        }
    }
    inlay_surface_destroy(surf);
}

static bool matches_card_language(const InlayCardHost* host, EtchStr lang) noexcept {
    if (!host || !lang.chars || lang.length == 0u) return false;
    const char* p = lang.chars;
    uint32_t n = lang.length;
    trim_slice(p, n);
    // Match the first info-string token (e.g. "inlay-card title=..." -> "inlay-card").
    uint32_t tok_len = 0u;
    while (tok_len < n && !is_ascii_ws(p[tok_len])) ++tok_len;
    if (tok_len == 0u) return false;
    for (uint32_t i = 0u; i < host->fence_tag_count; ++i) {
        if (ascii_ieq(host->fence_tags[i].value, host->fence_tags[i].length, p, tok_len)) {
            return true;
        }
    }
    return false;
}

static void card_action_trampoline(InlaySurface*, EtchStr payload_json, void* user_data) {
    auto* b = static_cast<CardActionBinding*>(user_data);
    if (!b || !b->host || !b->host->desc.on_action) return;
    InlayCardHost* host = b->host;
    if (b->slot_index >= host->slot_capacity || b->action_index >= host->allowed_action_count) return;
    const CardSlot& slot = host->slots[b->slot_index];
    const ActionName& an = host->allowed_actions[b->action_index];
    const EtchStr name_str = {an.value, an.length, true};
    host->desc.on_action(host, slot.block_index, name_str, payload_json, host->desc.action_user_data);
}

static void release_slot(InlayCardHost* host, CardSlot& slot) noexcept {
    if (slot.surface) {
        retire_surface(host, slot.surface);
        slot.surface = nullptr;
    }
    slot = {};
}

static bool compile_slot(InlayCardHost* host, uint32_t slot_index, uint32_t block_index,
                         EtchStr body, uint64_t body_hash, uint64_t body_hash_hi) noexcept {
    CardSlot& slot = host->slots[slot_index];
    release_slot(host, slot);
    slot.active = true;
    slot.block_index = block_index;
    slot.body_hash = body_hash;
    slot.body_hash_hi = body_hash_hi;
    slot.body_len = body.length;
    slot.last_used_tick = ++host->lru_clock;
    slot.measured_height_px = host->desc.default_height_px;
    slot.needs_height_sync = true;

    InlaySurfaceDesc sd = inlay_surface_desc_default();
    sd.sandbox = true;
    sd.memory_limit_bytes = host->desc.card_memory_limit_bytes;
    sd.max_tick_ms = host->desc.card_max_tick_ms;
    sd.max_nodes = host->desc.card_max_nodes;
    sd.disable_jsx = false;

    slot.surface = inlay_surface_create(host->ctx, &sd);
    if (!slot.surface) {
        set_slot_error(slot, "Failed to create sandboxed card runtime");
        return false;
    }

    if (host->desc.audit_fn) {
        inlay_surface_set_action_audit_hook(slot.surface, host->desc.audit_fn, host->desc.audit_user_data);
    }
    for (uint32_t ai = 0u; ai < host->allowed_action_count; ++ai) {
        CardActionBinding& binding = host->bindings[slot_index * host->allowed_action_count + ai];
        binding.host = host;
        binding.slot_index = slot_index;
        binding.action_index = ai;
        const EtchStr an = {host->allowed_actions[ai].value, host->allowed_actions[ai].length, true};
        inlay_surface_bind_action(slot.surface, an, card_action_trampoline, &binding);
    }
    if (host->state_json && host->state_json_len > 0u) {
        inlay_surface_set_state_json(slot.surface, {host->state_json, host->state_json_len, true});
    }

    if (host->desc.require_signature) {
        uint8_t* decoded = nullptr;
        size_t decoded_len = 0u;
        if (!decode_base64_alloc(body, &decoded, &decoded_len)) {
            slot.sig_rejected = true;
            ++host->signature_rejections;
            set_slot_error(slot, "Card blocked: invalid base64 signed bundle payload");
            inlay_surface_destroy(slot.surface);
            slot.surface = nullptr;
            return false;
        }
        uint64_t ver = 0u;
        const bool ok = inlay_surface_load_signed_bundle(slot.surface, &host->desc.trust,
                                                         decoded, decoded_len, &ver);
        SDL_free(decoded);
        if (!ok) {
            slot.sig_rejected = true;
            ++host->signature_rejections;
            const EtchStr err = inlay_surface_error(slot.surface);
            if (err.chars && err.length > 0u) {
                char tmp[256];
                const uint32_t n = err.length < sizeof(tmp) - 1u ? err.length : uint32_t(sizeof(tmp) - 1u);
                std::memcpy(tmp, err.chars, n);
                tmp[n] = '\0';
                set_slot_error(slot, tmp);
            } else {
                set_slot_error(slot, "Card blocked: Ed25519 signature or trust policy verification failed");
            }
            inlay_surface_destroy(slot.surface);
            slot.surface = nullptr;
            return false;
        }
        slot.verified_version = ver;
        slot.compiled_ok = true;
        ++host->compiled_total;
        return true;
    }

    if (!inlay_surface_set_script(slot.surface, body)) {
        const EtchStr err = inlay_surface_error(slot.surface);
        if (err.chars && err.length > 0u) {
            char tmp[256];
            const uint32_t n = err.length < sizeof(tmp) - 1u ? err.length : uint32_t(sizeof(tmp) - 1u);
            std::memcpy(tmp, err.chars, n);
            tmp[n] = '\0';
            set_slot_error(slot, tmp);
        } else {
            set_slot_error(slot, "Card TSX compilation or initialization failed");
        }
        return false;
    }

    slot.compiled_ok = true;
    ++host->compiled_total;
    return true;
}

static uint32_t find_slot_by_hash(const InlayCardHost* host, uint64_t hash, uint64_t hash_hi,
                                  uint32_t len, uint32_t prefer_block, bool require_exact_block) noexcept {
    uint32_t fallback = UINT32_MAX;
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        const CardSlot& s = host->slots[i];
        if (!s.active || s.body_hash != hash || s.body_hash_hi != hash_hi || s.body_len != len) continue;
        if (prefer_block != UINT32_MAX && s.block_index == prefer_block) return i;
        if (!require_exact_block && fallback == UINT32_MAX) fallback = i;
    }
    return require_exact_block ? UINT32_MAX : fallback;
}

static uint32_t acquire_slot(InlayCardHost* host, uint32_t block_index, EtchStr body,
                             uint64_t body_hash, uint64_t body_hash_hi) noexcept {
    const uint32_t existing = find_slot_by_hash(host, body_hash, body_hash_hi, body.length, block_index, true);
    if (existing != UINT32_MAX) {
        CardSlot& slot = host->slots[existing];
        slot.last_used_tick = ++host->lru_clock;
        ++host->cache_hits;
        return existing;
    }

    ++host->cache_misses;
    uint32_t target = UINT32_MAX;
    // Prefer replacing a stale slot occupying the same block_index first so in-place document
    // edits do not leave obsolete zombie card slots active, then take an inactive slot, else LRU.
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        if (host->slots[i].active && host->slots[i].block_index == block_index) { target = i; break; }
    }
    if (target == UINT32_MAX) {
        for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
            if (!host->slots[i].active) { target = i; break; }
        }
    }
    if (target == UINT32_MAX) {
        uint64_t oldest = UINT64_MAX;
        target = 0u;
        for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
            if (host->slots[i].last_used_tick < oldest) {
                oldest = host->slots[i].last_used_tick;
                target = i;
            }
        }
        ++host->evicted_total;
    }
    compile_slot(host, target, block_index, body, body_hash, body_hash_hi);
    return target;
}

static void draw_pill(EtchStr label, EtchColor bg, EtchColor fg,
                      float font_size_px) noexcept {
    auto pill = etch_box_desc_default();
    pill.width = etch_sizing_fit(0.f, 0.f);
    pill.height = etch_sizing_fit(0.f, 0.f);
    pill.padding = etch_padding_xy(7.f, 2.f);
    pill.background = bg;
    pill.radius = {999.f, 999.f, 999.f, 999.f};
    pill.align_y = ETCH_ALIGN_Y_CENTER;
    etch_begin_box(&pill);
    auto td = etch_text_desc_default();
    td.font_size_px = std::fmax(10.f, font_size_px * 0.74f);
    td.color = fg;
    td.wrap = false;
    etch_text(label, &td);
    etch_end_box();
}

static void render_streaming_card(InlayCardHost* host, uint32_t row_id, EtchStr body,
                                  float avail_w, float font_size_px, const EtchTheme& theme) noexcept {
    const float r = theme.radius_panel_px;
    auto outer = etch_box_desc_default();
    outer.id = etch_id_index(row_id, 0xC410u);
    outer.axis = ETCH_AXIS_COL;
    outer.width = etch_sizing_fixed(avail_w);
    outer.height = etch_sizing_fit(0.f, host->desc.max_card_height_px);
    outer.background = theme.bg_surface;
    outer.border_color = theme.border_subtle;
    outer.border_width = 1.f;
    outer.radius = {r, r, r, r};
    outer.continuous_corners = true;
    outer.clip_children = true;
    etch_begin_box(&outer);

    auto hdr = etch_box_desc_default();
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_fixed(avail_w);
    hdr.height = etch_sizing_fit(0.f, 0.f);
    hdr.padding = {10.f, 10.f, 6.f, 6.f};
    hdr.gap = 8.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.background = blend_tint(theme.bg_surface, theme.accent_primary, 0.06f);
    hdr.border_color = theme.border_subtle;
    hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
    etch_begin_box(&hdr);
    draw_pill(ETCH_STR_LIT("Interactive Card · Streaming..."),
              blend_tint(theme.bg_surface, theme.warning, 0.22f), theme.text_primary, font_size_px);
    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0.f, 0.f);
    sp.height = etch_sizing_fixed(1.f);
    etch_box(&sp);
    char meta[48];
    const int mn = std::snprintf(meta, sizeof(meta), "%u bytes", body.length);
    if (mn > 0) {
        auto mt = etch_text_desc_default();
        mt.font_id = ETCH_FONT_MONO;
        mt.font_size_px = std::fmax(10.f, font_size_px * 0.76f);
        mt.color = theme.text_muted;
        mt.wrap = false;
        etch_text({meta, static_cast<uint32_t>(mn), true}, &mt);
    }
    etch_end_box();

    auto inner = etch_box_desc_default();
    inner.axis = ETCH_AXIS_COL;
    inner.width = etch_sizing_fixed(avail_w);
    inner.height = etch_sizing_fit(0.f, 0.f);
    inner.padding = {12.f, 12.f, 10.f, 10.f};
    inner.gap = 6.f;
    etch_begin_box(&inner);

    // Show tail preview (up to 160 bytes) so the user sees live streaming progress without premature compilation.
    const uint32_t tail_max = 160u;
    uint32_t start = body.length > tail_max ? body.length - tail_max : 0u;
    while (start < body.length && (static_cast<uint8_t>(body.chars[start]) & 0xC0u) == 0x80u) ++start;
    const EtchStr preview = body.length > start
        ? EtchStr{body.chars + start, body.length - start, false}
        : ETCH_STR_LIT("Waiting for card code...");
    auto pt = etch_text_desc_default();
    pt.font_id = ETCH_FONT_MONO;
    pt.font_size_px = std::fmax(11.f, font_size_px * 0.80f);
    pt.color = theme.text_muted;
    pt.wrap = true;
    pt.max_lines = 3u;
    etch_text(preview, &pt);

    auto bar_track = etch_box_desc_default();
    bar_track.width = etch_sizing_fixed(std::fmax(32.f, avail_w - 24.f));
    bar_track.height = etch_sizing_fixed(3.f);
    bar_track.background = theme.bg_elevated;
    bar_track.radius = {2.f, 2.f, 2.f, 2.f};
    bar_track.clip_children = true;
    etch_begin_box(&bar_track);
    const float fill_frac = std::fmin(0.92f, 0.15f + float(body.length) / 1024.f);
    auto bar_fill = etch_box_desc_default();
    bar_fill.width = etch_sizing_fixed(std::fmax(12.f, (avail_w - 24.f) * fill_frac));
    bar_fill.height = etch_sizing_fixed(3.f);
    bar_fill.background = theme.accent_primary;
    bar_fill.radius = {2.f, 2.f, 2.f, 2.f};
    etch_box(&bar_fill);
    etch_end_box();

    etch_end_box();
    etch_end_box();
}

static float card_fence_estimate(EtchStr language, EtchStr body, float available_width_px,
                                 float, void* user_data) {
    auto* host = static_cast<InlayCardHost*>(user_data);
    if (!host || !matches_card_language(host, language)) return 0.f;

    // Check if the document currently ends with an open streaming fence matching this body.
    if (host->doc && inlay_doc_stream_status(host->doc) == INLAY_DOC_STREAM_OPEN_FENCE) {
        const uint32_t bc = inlay_doc_block_count(host->doc);
        if (bc > 0u) {
            const InlayBlock* last = inlay_doc_block(host->doc, bc - 1u);
            if (last && !last->complete && last->kind == INLAY_CODE_BLOCK &&
                last->content_length == body.length) {
                return kStreamingCardHeightPx;
            }
        }
    }

    const char* bp = body.chars ? body.chars : "";
    const uint64_t hash = fnv1a_64(bp, body.length);
    const uint64_t hash_hi = fnv1a_64_hi(bp, body.length);
    const uint32_t idx = find_slot_by_hash(host, hash, hash_hi, body.length, UINT32_MAX, false);
    if (idx != UINT32_MAX) {
        const CardSlot& slot = host->slots[idx];
        if (slot.measured_height_px >= kMinCardHeightPx) {
            return std::fmin(host->desc.max_card_height_px, slot.measured_height_px);
        }
    }
    (void)available_width_px;
    return host->desc.default_height_px;
}

static void card_fence_render(uint32_t block_index, uint32_t row_id, EtchStr language, EtchStr body,
                              float available_width_px, float font_size_px, void* user_data) {
    auto* host = static_cast<InlayCardHost*>(user_data);
    if (!host || !matches_card_language(host, language)) return;

    const size_t cur_arena = etch_frame_stats(host->ctx).arena_used_bytes;
    if (cur_arena < host->last_frame_arena_used) {
        flush_retired_surfaces(host);
    }
    host->last_frame_arena_used = cur_arena;

    const EtchTheme theme = etch_get_theme(host->ctx);
    const float avail_w = std::fmax(64.f, available_width_px);

    if (host->doc) {
        const InlayBlock* blk = inlay_doc_block(host->doc, block_index);
        if (blk && !blk->complete) {
            render_streaming_card(host, row_id, body, avail_w, font_size_px, theme);
            return;
        }
    }

    const char* bp = body.chars ? body.chars : "";
    const uint64_t body_hash = fnv1a_64(bp, body.length);
    const uint64_t body_hash_hi = fnv1a_64_hi(bp, body.length);
    const uint32_t slot_idx = acquire_slot(host, block_index, body, body_hash, body_hash_hi);
    CardSlot& slot = host->slots[slot_idx];

    const uint32_t outer_id = etch_id_index(row_id, 0xC400u);
    const EtchRect prev_bounds = etch_element_bounds(outer_id);
    if (prev_bounds.h >= 16.f) {
        const float clamped_h = std::fmax(kMinCardHeightPx,
                                          std::fmin(host->desc.max_card_height_px, prev_bounds.h));
        if (std::fabs(clamped_h - slot.measured_height_px) > 1.0f) {
            slot.measured_height_px = clamped_h;
            slot.needs_height_sync = false;
            if (slot.height_redraws < kMaxHeightSyncRedraws) {
                ++slot.height_redraws;
                etch_request_redraw(host->ctx);
            }
        } else {
            slot.needs_height_sync = false;
        }
    } else if (slot.needs_height_sync && slot.height_redraws < kMaxHeightSyncRedraws) {
        ++slot.height_redraws;
        etch_request_redraw(host->ctx);
    }

    if (std::fabs(avail_w - slot.last_avail_w) > 1.0f) {
        slot.last_avail_w = avail_w;
        slot.height_redraws = 0u;
    }

    const bool live_ok = slot.compiled_ok && slot.surface &&
                         !inlay_surface_stats(slot.surface).has_error;
    if (slot.compiled_ok && slot.surface && inlay_surface_stats(slot.surface).has_error && !slot.error_msg[0]) {
        const EtchStr err = inlay_surface_error(slot.surface);
        if (err.chars && err.length > 0u) {
            char tmp[256];
            const uint32_t n = err.length < sizeof(tmp) - 1u ? err.length : uint32_t(sizeof(tmp) - 1u);
            std::memcpy(tmp, err.chars, n);
            tmp[n] = '\0';
            set_slot_error(slot, tmp);
        }
    }

    const float r = theme.radius_panel_px;
    auto outer = etch_box_desc_default();
    outer.id = outer_id;
    outer.axis = ETCH_AXIS_COL;
    outer.width = etch_sizing_fixed(avail_w);
    outer.height = etch_sizing_fit(0.f, host->desc.max_card_height_px);
    outer.background = theme.bg_surface;
    outer.border_color = live_ok ? theme.border_subtle
                                 : blend_tint(theme.border_subtle, theme.danger, 0.55f);
    outer.border_width = 1.f;
    outer.radius = {r, r, r, r};
    outer.continuous_corners = true;
    outer.clip_children = true;
    etch_begin_box(&outer);

    // Header strip
    auto hdr = etch_box_desc_default();
    hdr.axis = ETCH_AXIS_ROW;
    hdr.width = etch_sizing_fixed(avail_w);
    hdr.height = etch_sizing_fit(0.f, 0.f);
    hdr.padding = {10.f, 10.f, 5.f, 5.f};
    hdr.gap = 8.f;
    hdr.align_y = ETCH_ALIGN_Y_CENTER;
    hdr.background = live_ok ? blend_tint(theme.bg_surface, theme.accent_primary, 0.05f)
                             : blend_tint(theme.bg_surface, theme.danger, 0.10f);
    hdr.border_color = theme.border_subtle;
    hdr.border_sides = {0.f, 0.f, 0.f, 1.f};
    etch_begin_box(&hdr);

    if (slot.sig_rejected) {
        draw_pill(ETCH_STR_LIT("Signature Blocked"),
                  blend_tint(theme.bg_surface, theme.danger, 0.25f), theme.text_primary, font_size_px);
    } else if (!live_ok) {
        draw_pill(ETCH_STR_LIT("Card Error"),
                  blend_tint(theme.bg_surface, theme.danger, 0.25f), theme.text_primary, font_size_px);
    } else if (host->desc.require_signature) {
        char ver_buf[48];
        const int vn = std::snprintf(ver_buf, sizeof(ver_buf), "Signed Card · v%llu",
                                     static_cast<unsigned long long>(slot.verified_version));
        const EtchColor verified_green = {34u, 197u, 94u, 255u};
        draw_pill({ver_buf, vn > 0 ? static_cast<uint32_t>(vn) : 11u, true},
                  blend_tint(theme.bg_surface, verified_green, 0.24f), theme.text_primary, font_size_px);
    } else {
        draw_pill(ETCH_STR_LIT("Interactive Card"),
                  blend_tint(theme.bg_surface, theme.accent_primary, 0.20f), theme.text_primary, font_size_px);
    }

    auto sp = etch_box_desc_default();
    sp.width = etch_sizing_grow(0.f, 0.f);
    sp.height = etch_sizing_fixed(1.f);
    etch_box(&sp);

    auto toggle_btn = etch_button_desc_default();
    toggle_btn.id = etch_id_index(row_id, 0xC401u);
    toggle_btn.variant = ETCH_BUTTON_GHOST;
    toggle_btn.label = slot.show_source ? ETCH_STR_LIT("Preview") : ETCH_STR_LIT("Source");
    toggle_btn.font_size_px = std::fmax(10.f, font_size_px * 0.76f);
    toggle_btn.padding = etch_padding_xy(6.f, 2.f);
    if (etch_button(&toggle_btn)) {
        slot.show_source = !slot.show_source;
        slot.height_redraws = 0u;
        slot.needs_height_sync = true;
        etch_request_redraw(host->ctx);
    }
    etch_end_box();

    // Body area
    const float body_pad_x = 10.f;
    const float body_pad_y = 8.f;
    const float max_body_h = std::fmax(32.f, host->desc.max_card_height_px - 34.f);
    auto body_box = etch_box_desc_default();
    body_box.axis = ETCH_AXIS_COL;
    body_box.width = etch_sizing_fixed(avail_w);
    body_box.height = etch_sizing_fit(0.f, max_body_h);
    body_box.padding = {body_pad_x, body_pad_x, body_pad_y, body_pad_y};
    body_box.gap = 6.f;
    body_box.clip_children = true;
    etch_begin_box(&body_box);

    if (slot.show_source) {
        auto src_td = etch_text_desc_default();
        src_td.font_id = ETCH_FONT_MONO;
        src_td.font_size_px = std::fmax(11.f, font_size_px * 0.80f);
        src_td.color = theme.text_body;
        src_td.wrap = true;
        etch_text(body.length > 0u ? body : ETCH_STR_LIT("(empty)"), &src_td);
    } else if (!live_ok) {
        auto err_td = etch_text_desc_default();
        err_td.font_size_px = std::fmax(11.f, font_size_px * 0.86f);
        err_td.color = theme.danger;
        err_td.wrap = true;
        const char* msg = slot.error_msg[0] ? slot.error_msg : "Card failed to render";
        etch_text({msg, static_cast<uint32_t>(std::strlen(msg)), true}, &err_td);
    } else {
        InlaySurfaceViewDesc svd = inlay_surface_view_desc_default();
        svd.id = etch_id_index(row_id, 0xC402u);
        svd.width_px = std::fmax(32.f, avail_w - 2.f * body_pad_x);
        svd.height_px = 0.f;
        svd.fit_height = true;
        inlay_surface_view(slot.surface, &svd);
    }

    etch_end_box();
    etch_end_box();
}

} // namespace

extern "C" {

INLAY_API InlayCardHostDesc inlay_card_host_desc_default(void) {
    InlayCardHostDesc d = {};
    d.struct_size = uint32_t(sizeof(InlayCardHostDesc));
    d.fence_languages_csv = ETCH_STR_LIT("inlay-card,inlay-tsx");
    d.max_cached_cards = kDefaultMaxCachedCards;
    d.card_memory_limit_bytes = kDefaultCardMemory;
    d.card_max_tick_ms = kDefaultCardTickMs;
    d.card_max_nodes = kDefaultCardNodes;
    d.default_height_px = kDefaultHeightPx;
    d.max_card_height_px = kDefaultMaxCardHeightPx;
    d.require_signature = false;
    d.trust.struct_size = uint32_t(sizeof(InlayUpdateTrust));
    return d;
}

INLAY_API InlayCardHost* inlay_card_host_create(EtchContext* ctx, const InlayCardHostDesc* desc_in) {
    if (!ctx) return nullptr;
    InlayCardHostDesc d = inlay_card_host_desc_default();
    if (desc_in && !inlay_read_abi_struct(desc_in, &d)) return nullptr;

    if (d.max_cached_cards == 0u) d.max_cached_cards = kDefaultMaxCachedCards;
    if (d.max_cached_cards > kMaxCachedCardsCap) d.max_cached_cards = kMaxCachedCardsCap;
    if (d.card_memory_limit_bytes == 0u) d.card_memory_limit_bytes = kDefaultCardMemory;
    if (d.card_memory_limit_bytes < kMinCardMemory) d.card_memory_limit_bytes = kMinCardMemory;
    if (d.card_memory_limit_bytes > kMaxCardMemory) d.card_memory_limit_bytes = kMaxCardMemory;
    if (!std::isfinite(d.card_max_tick_ms) || d.card_max_tick_ms <= 0.f) d.card_max_tick_ms = kDefaultCardTickMs;
    if (d.card_max_tick_ms < kMinCardTickMs) d.card_max_tick_ms = kMinCardTickMs;
    if (d.card_max_tick_ms > kMaxCardTickMs) d.card_max_tick_ms = kMaxCardTickMs;
    if (d.card_max_nodes == 0u) d.card_max_nodes = kDefaultCardNodes;
    if (d.card_max_nodes < kMinCardNodes) d.card_max_nodes = kMinCardNodes;
    if (d.card_max_nodes > kMaxCardNodes) d.card_max_nodes = kMaxCardNodes;
    if (!std::isfinite(d.max_card_height_px) || d.max_card_height_px <= 0.f) {
        d.max_card_height_px = kDefaultMaxCardHeightPx;
    }
    if (d.max_card_height_px < kMaxCardHeightFloorPx) d.max_card_height_px = kMaxCardHeightFloorPx;
    if (d.max_card_height_px > kMaxCardHeightCapPx) d.max_card_height_px = kMaxCardHeightCapPx;
    if (!std::isfinite(d.default_height_px) || d.default_height_px <= 0.f) {
        d.default_height_px = kDefaultHeightPx;
    }
    if (d.default_height_px < kMinCardHeightPx) d.default_height_px = kMinCardHeightPx;
    if (d.default_height_px > d.max_card_height_px) d.default_height_px = d.max_card_height_px;

    auto* host = static_cast<InlayCardHost*>(SDL_calloc(1u, sizeof(InlayCardHost)));
    if (!host) return nullptr;
    host->ctx = ctx;
    host->desc = d;
    // Copy CSV strings into fixed tables; clear borrowed EtchStr views so host never dereferences them later.
    host->fence_tag_count = parse_tags_csv(d.fence_languages_csv, host->fence_tags);
    host->allowed_action_count = parse_actions_csv(d.allowed_actions_csv, host->allowed_actions);
    host->desc.fence_languages_csv = {};
    host->desc.allowed_actions_csv = {};
    if (d.require_signature && d.trust.application_id.chars && d.trust.application_id.length > 0u) {
        // Store a durable copy of application_id so caller's string need not outlive create().
        auto* app_copy = static_cast<char*>(SDL_malloc(size_t(d.trust.application_id.length) + 1u));
        if (!app_copy) {
            SDL_free(host);
            return nullptr;
        }
        std::memcpy(app_copy, d.trust.application_id.chars, d.trust.application_id.length);
        app_copy[d.trust.application_id.length] = '\0';
        host->desc.trust.application_id = {app_copy, d.trust.application_id.length, true};
    } else {
        host->desc.trust.application_id = {};
    }

    host->slot_capacity = d.max_cached_cards;
    host->slots = static_cast<CardSlot*>(SDL_calloc(host->slot_capacity, sizeof(CardSlot)));
    if (!host->slots) {
        inlay_card_host_destroy(host);
        return nullptr;
    }
    if (host->allowed_action_count > 0u) {
        const size_t total_bindings = size_t(host->slot_capacity) * size_t(host->allowed_action_count);
        host->bindings = static_cast<CardActionBinding*>(SDL_calloc(total_bindings, sizeof(CardActionBinding)));
        if (!host->bindings) {
            inlay_card_host_destroy(host);
            return nullptr;
        }
    }
    return host;
}

INLAY_API void inlay_card_host_destroy(InlayCardHost* host) {
    if (!host) return;
    inlay_card_host_clear(host);
    flush_retired_surfaces(host);
    SDL_free(host->retired);
    SDL_free(host->slots);
    SDL_free(host->bindings);
    SDL_free(host->state_json);
    if (host->desc.trust.application_id.chars) {
        SDL_free(const_cast<char*>(host->desc.trust.application_id.chars));
    }
    SDL_free(host);
}

INLAY_API bool inlay_card_host_set_state_json(InlayCardHost* host, EtchStr json_utf8) {
    if (!host || !json_utf8.chars || json_utf8.length == 0u || json_utf8.length > 256u * 1024u) {
        return false;
    }
    InlayJsonScanner sc{json_utf8.chars, json_utf8.length, 0u};
    if (!sc.skip_value_bounded(0u, 64u)) return false;
    sc.skip_ws();
    if (sc.pos != sc.len) return false;

    auto* copy = static_cast<char*>(SDL_malloc(size_t(json_utf8.length) + 1u));
    if (!copy) return false;
    std::memcpy(copy, json_utf8.chars, json_utf8.length);
    copy[json_utf8.length] = '\0';

    bool all_ok = true;
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        if (host->slots[i].active && host->slots[i].surface) {
            if (!inlay_surface_set_state_json(host->slots[i].surface, {copy, json_utf8.length, true})) {
                all_ok = false;
            }
        }
    }
    if (!all_ok) {
        SDL_free(copy);
        return false;
    }
    SDL_free(host->state_json);
    host->state_json = copy;
    host->state_json_len = json_utf8.length;
    return true;
}

INLAY_API bool inlay_card_host_dispatch(InlayCardHost* host, uint32_t block_index,
                                        EtchStr name, EtchStr payload_json) {
    if (!host || !name.chars || name.length == 0u) return false;
    bool dispatched = false;
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        CardSlot& s = host->slots[i];
        if (!s.active || !s.compiled_ok || !s.surface) continue;
        if (block_index != UINT32_MAX && s.block_index != block_index) continue;
        if (inlay_surface_dispatch(s.surface, name, payload_json)) {
            dispatched = true;
            s.height_redraws = 0u;
            s.needs_height_sync = true;
        }
    }
    return dispatched;
}

INLAY_API void inlay_card_host_set_document(InlayCardHost* host, const InlayDoc* doc) {
    if (!host) return;
    host->doc = doc;
}

INLAY_API bool inlay_card_host_attach_doc_view(InlayCardHost* host, const InlayDoc* doc,
                                               InlayDocViewDesc* inout_view_desc) {
    if (!host || !inout_view_desc) return false;
    host->doc = doc;
    inout_view_desc->custom_fence_estimate_fn = card_fence_estimate;
    inout_view_desc->custom_fence_render_fn = card_fence_render;
    inout_view_desc->custom_fence_user_data = host;
    return true;
}

INLAY_API bool inlay_card_host_bind_surface(InlayCardHost* host, InlaySurface* surface,
                                            const InlayDoc* doc) {
#if INLAY_ENABLE_SCRIPT
    if (!host || !surface) return false;
    host->doc = doc;
    inlay_surface_set_doc_fence_hooks(surface, card_fence_estimate, card_fence_render, host);
    return true;
#else
    (void)host;
    (void)surface;
    (void)doc;
    return false;
#endif
}

INLAY_API void inlay_card_host_clear(InlayCardHost* host) {
    if (!host || !host->slots) return;
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        release_slot(host, host->slots[i]);
    }
    if (!host->ctx || !etch_frame_in_progress(host->ctx)) {
        flush_retired_surfaces(host);
    }
}

INLAY_API bool inlay_card_host_stats(const InlayCardHost* host, InlayCardHostStats* out_stats) {
    if (!host || !out_stats) return false;
    if (out_stats->struct_size != 0u && out_stats->struct_size < sizeof(InlayCardHostStats)) return false;
    InlayCardHostStats s = {};
    s.struct_size = uint32_t(sizeof(InlayCardHostStats));
    for (uint32_t i = 0u; i < host->slot_capacity; ++i) {
        if (!host->slots[i].active) continue;
        ++s.active_cards;
        const bool has_err = !host->slots[i].compiled_ok ||
                             (host->slots[i].surface && inlay_surface_stats(host->slots[i].surface).has_error);
        if (has_err) ++s.error_cards;
    }
    if (host->doc && inlay_doc_stream_status(host->doc) == INLAY_DOC_STREAM_OPEN_FENCE) {
        const EtchStr src = inlay_doc_source(host->doc);
        const uint32_t bc = inlay_doc_block_count(host->doc);
        for (uint32_t i = 0u; i < bc; ++i) {
            const InlayBlock* blk = inlay_doc_block(host->doc, i);
            if (!blk || blk->complete || blk->kind != INLAY_CODE_BLOCK) continue;
            if (blk->language_offset + blk->language_length <= src.length) {
                const EtchStr lang = {src.chars + blk->language_offset, blk->language_length, false};
                if (matches_card_language(host, lang)) ++s.streaming_cards;
            }
        }
    }
    s.compiled_total = host->compiled_total;
    s.evicted_total = host->evicted_total;
    s.signature_rejections = host->signature_rejections;
    s.cache_hits = host->cache_hits;
    s.cache_misses = host->cache_misses;
    *out_stats = s;
    return true;
}

} // extern "C"
