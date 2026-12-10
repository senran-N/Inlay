#include <etch/etch_c.h>
#include <inlay/inlay_c.h>
#include <inlay/inlay_cards_c.h>
#include <inlay/inlay_updater_c.h>
#include "../src/inlay_bundle_format.h"
#include "monocypher-ed25519.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_failures;
    }
}

static EtchStr make_str(const char* s) {
    return {s, s ? uint32_t(std::strlen(s)) : 0u, true};
}

static uint32_t encode_base64(const uint8_t* data, size_t len, char* out, size_t cap) {
    static constexpr char kTab[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t pos = 0u;
    for (size_t i = 0u; i < len; i += 3u) {
        if (pos + 4u >= cap) return 0u;
        const uint32_t a = data[i];
        const uint32_t b = (i + 1u < len) ? data[i + 1u] : 0u;
        const uint32_t c = (i + 2u < len) ? data[i + 2u] : 0u;
        const uint32_t triple = (a << 16u) | (b << 8u) | c;
        out[pos++] = kTab[(triple >> 18u) & 0x3Fu];
        out[pos++] = kTab[(triple >> 12u) & 0x3Fu];
        out[pos++] = (i + 1u < len) ? kTab[(triple >> 6u) & 0x3Fu] : '=';
        out[pos++] = (i + 2u < len) ? kTab[triple & 0x3Fu] : '=';
    }
    if (pos < cap) out[pos] = '\0';
    return uint32_t(pos);
}

static size_t build_signed_card_markdown(const char* tsx, const char* app_id, uint64_t ver,
                                         const uint8_t secret_key[64], bool tamper_byte,
                                         char* out_md, size_t out_cap) {
    uint8_t raw[8192];
    size_t used = 0u;
    const auto put_u32 = [&](uint32_t v) {
        for (uint32_t shift = 0u; shift < 32u; shift += 8u) {
            raw[used++] = uint8_t(v >> shift);
        }
    };
    const char* mod_name = "card.tsx";
    const uint32_t mod_name_len = uint32_t(std::strlen(mod_name));
    const uint32_t tsx_len = uint32_t(std::strlen(tsx));
    if (inlay_bundle::header_bytes + inlay_bundle::record_bytes + mod_name_len + tsx_len +
            inlay_bundle::signature_trailer_bytes > sizeof(raw)) {
        return 0u;
    }

    std::memcpy(raw, inlay_bundle::magic, 4u);
    used = 4u;
    put_u32(inlay_bundle::version);
    put_u32(0u); // raw TSX module
    put_u32(1u); // record_count
    put_u32(0u); // entry_idx
    std::memset(raw + used, 0, inlay_bundle::digest_bytes);
    used += inlay_bundle::digest_bytes;

    put_u32(mod_name_len);
    put_u32(tsx_len);
    put_u32(inlay_bundle::RecordModule);
    std::memcpy(raw + used, mod_name, mod_name_len);
    used += mod_name_len;
    std::memcpy(raw + used, tsx, tsx_len);
    used += tsx_len;

    uint8_t digest[inlay_bundle::digest_bytes] = {};
    inlay_bundle::compute_bundle_digest(raw, used, digest);
    std::memcpy(raw + inlay_bundle::digest_offset, digest, sizeof(digest));

    if (!inlay_bundle::sign_release(raw, used, app_id, std::strlen(app_id), ver,
                                    secret_key, raw + used)) {
        return 0u;
    }
    const size_t total = used + inlay_bundle::signature_trailer_bytes;
    if (tamper_byte && used > inlay_bundle::header_bytes + inlay_bundle::record_bytes) {
        raw[used - 1u] ^= 0x01u;
    }

    char b64[12288] = {};
    if (encode_base64(raw, total, b64, sizeof(b64)) == 0u) return 0u;

    const int n = std::snprintf(out_md, out_cap, "```inlay-card\n%s\n```\n", b64);
    return (n > 0 && size_t(n) < out_cap) ? size_t(n) : 0u;
}

struct ActionCapture {
    int action_count;
    int audit_count;
    uint32_t last_block;
    char last_name[64];
    char last_payload[256];
};

static void on_card_action(InlayCardHost* /*host*/, uint32_t block_index,
                           EtchStr action_name, EtchStr payload_json, void* user_data) {
    auto* cap = static_cast<ActionCapture*>(user_data);
    ++cap->action_count;
    cap->last_block = block_index;
    const size_t nl = action_name.length < sizeof(cap->last_name) - 1u
                          ? action_name.length
                          : sizeof(cap->last_name) - 1u;
    if (nl > 0u && action_name.chars) std::memcpy(cap->last_name, action_name.chars, nl);
    cap->last_name[nl] = '\0';
    const size_t pl = payload_json.length < sizeof(cap->last_payload) - 1u
                          ? payload_json.length
                          : sizeof(cap->last_payload) - 1u;
    if (pl > 0u && payload_json.chars) std::memcpy(cap->last_payload, payload_json.chars, pl);
    cap->last_payload[pl] = '\0';
}

static bool on_card_audit(InlaySurface* /*surface*/, EtchStr /*action_name*/,
                          InlayActionPermission /*permission*/,
                          bool /*requires_approval*/,
                          EtchStr /*payload_json*/, void* user_data) {
    auto* cap = static_cast<ActionCapture*>(user_data);
    ++cap->audit_count;
    return true;
}

static void render_doc_frame(EtchContext* ctx, InlayDoc* doc, InlayCardHost* host,
                             float width, float height, const char* png_out = nullptr) {
    auto frame = etch_frame_desc_default();
    frame.viewport_w = uint32_t(width);
    frame.viewport_h = uint32_t(height);
    frame.dt_seconds = 0.016f;
    etch_begin_frame(ctx, &frame);
    auto vdesc = inlay_doc_view_desc_default();
    vdesc.id = etch_id("cards_test_doc");
    vdesc.width_px = width;
    vdesc.height_px = height;
    check(inlay_card_host_attach_doc_view(host, doc, &vdesc), "cards: attach host to doc view");
    inlay_doc_view(doc, &vdesc);
    etch_end_frame(ctx);
    if (png_out && png_out[0] != '\0') {
        const EtchTheme theme = etch_theme_dark();
        check(etch_render_headless_png(ctx, uint32_t(width), uint32_t(height),
                                       png_out, theme.bg_canvas),
              "cards: save headless PNG screenshot");
    }
}

static void test_cards_streaming_sandbox_and_actions(EtchContext* ctx, const char* png_path) {
    ActionCapture cap = {};

    auto cfg = inlay_doc_config_default();
    InlayDoc* doc = inlay_doc_create(ctx, &cfg);
    check(doc != nullptr, "cards: create doc");

    auto hdesc = inlay_card_host_desc_default();
    hdesc.max_cached_cards = 3u;
    hdesc.max_card_height_px = 260.f;
    hdesc.card_memory_limit_bytes = 2u * 1024u * 1024u;
    hdesc.card_max_tick_ms = 12.f;
    hdesc.allowed_actions_csv = make_str("approve_deploy");
    hdesc.on_action = on_card_action;
    hdesc.action_user_data = &cap;
    hdesc.audit_fn = on_card_audit;
    hdesc.audit_user_data = &cap;

    InlayCardHost* host = inlay_card_host_create(ctx, &hdesc);
    check(host != nullptr, "cards: create host");
    inlay_card_host_set_document(host, doc);
    check(!inlay_card_host_set_state_json(host, make_str("{bad json")),
          "cards: reject invalid JSON state before any cards exist");
    check(inlay_card_host_set_state_json(host, make_str("{\"cluster\":\"us-east-1\",\"fps\":120}")),
          "cards: push shared JSON state");

    // 1. Streaming open fence: MUST NOT compile JS yet; must show streaming placeholder.
    const char* chunk1 =
        "# Live AI Assistant Response\n\n"
        "Streaming an interactive telemetry card below:\n\n"
        "```inlay-card\n"
        "export default function Card(state) {\n"
        "  const [clicks, setClicks] = useState(0);\n"
        "  const st = state || {};\n";
    check(inlay_doc_append_utf8(doc, make_str(chunk1)), "cards: append open fence chunk");
    check(inlay_doc_stream_status(doc) == INLAY_DOC_STREAM_OPEN_FENCE,
          "cards: doc reports OPEN_FENCE during streaming");
    render_doc_frame(ctx, doc, host, 760.f, 520.f);

    InlayCardHostStats st = {};
    check(inlay_card_host_stats(host, &st), "cards: read stats during streaming");
    check(st.active_cards == 0u, "cards: zero compiled surfaces while fence is incomplete");
    check(st.compiled_total == 0u, "cards: zero compilations while fence is incomplete");
    check(st.streaming_cards == 1u, "cards: streaming_cards == 1 while fence is open");

    // 2. Close fence + include a second card with a runtime error (isolation test).
    const char* chunk2 =
        "  return (\n"
        "    <Col gap={8}>\n"
        "      <Row gap={8} align=\"center\">\n"
        "        <Text bold fontSize={14}>GPU Render Telemetry ({st.cluster || 'local'})</Text>\n"
        "        <Badge tone=\"success\">LIVE</Badge>\n"
        "      </Row>\n"
        "      <Text muted fontSize={12}>Sandboxed TSX card rendered inline inside InlayDoc (fps: {st.fps || 60}).</Text>\n"
        "      <Row gap={8}>\n"
        "        <Button id=\"approve_btn\" variant=\"primary\" onClick={() => action('approve_deploy', { env: 'prod', clicks })}>Approve Action</Button>\n"
        "        <Button id=\"inc_btn\" onClick={() => setClicks(clicks + 1)}>Increment ({clicks})</Button>\n"
        "      </Row>\n"
        "    </Col>\n"
        "  );\n"
        "}\n"
        "export function onEvent(name, payload) {\n"
        "  if (name === 'trigger_approved') action('approve_deploy', { env: payload.env || 'prod' });\n"
        "  if (name === 'trigger_denied') {\n"
        "    try { action('rm_rf_host', { bad: true }); } catch (e) { /* fail-closed default deny */ }\n"
        "  }\n"
        "}\n"
        "```\n\n"
        "And a broken card right below to prove error isolation:\n\n"
        "```inlay-card\n"
        "export default function BrokenCard() {\n"
        "  throw new Error('intentional card boom');\n"
        "}\n"
        "```\n";
    check(inlay_doc_append_utf8(doc, make_str(chunk2)), "cards: close fence + append broken card");
    check(inlay_doc_stream_status(doc) == INLAY_DOC_STREAM_READY,
          "cards: doc stream ready after fence closes");

    render_doc_frame(ctx, doc, host, 760.f, 520.f);
    render_doc_frame(ctx, doc, host, 760.f, 520.f, png_path);

    check(inlay_card_host_stats(host, &st), "cards: read stats after completion");
    check(st.active_cards == 2u, "cards: 2 active card surfaces");
    check(st.compiled_total == 1u, "cards: compiled exactly 1 healthy card (broken card rejected)");
    check(st.error_cards == 1u, "cards: broken card isolated as 1 error card while healthy card stays live");
    check(st.streaming_cards == 0u, "cards: zero streaming cards after fence closes");

    // 3. Test host -> card dispatch & allowlisted vs non-allowlisted action boundary!
    check(inlay_card_host_dispatch(host, UINT32_MAX, make_str("trigger_approved"),
                                   make_str("{\"env\":\"staging\"}")),
          "cards: broadcast trigger_approved event");
    render_doc_frame(ctx, doc, host, 760.f, 520.f);
    check(cap.action_count == 1 && std::strcmp(cap.last_name, "approve_deploy") == 0,
          "cards: allowlisted action delivered to host callback");
    check(std::strstr(cap.last_payload, "staging") != nullptr,
          "cards: allowlisted action payload forwarded accurately");
    check(cap.audit_count >= 1, "cards: audit hook invoked for allowlisted action");

    const int actions_before_denied = cap.action_count;
    check(inlay_card_host_dispatch(host, UINT32_MAX, make_str("trigger_denied"),
                                   make_str("{}")),
          "cards: broadcast trigger_denied event");
    render_doc_frame(ctx, doc, host, 760.f, 520.f);
    check(cap.action_count == actions_before_denied,
          "cards: non-allowlisted action blocked from reaching host");

    // 4. Re-render unchanged markdown: MUST NOT recompile (content hash cache hit).
    InlayCardHostStats st_before = {};
    check(inlay_card_host_stats(host, &st_before), "cards: stats before cached frame");
    render_doc_frame(ctx, doc, host, 760.f, 520.f);
    InlayCardHostStats st_after = {};
    check(inlay_card_host_stats(host, &st_after), "cards: stats after cached frame");
    check(st_after.compiled_total == st_before.compiled_total &&
              st_after.cache_hits > st_before.cache_hits,
          "cards: unchanged card content hits cache with zero recompilation");

    // 5. Verify non-card code blocks remain ordinary syntax-highlighted code blocks.
    const char* chunk3 = "\n```cpp\nint main() { return 0; }\n```\n";
    check(inlay_doc_append_utf8(doc, make_str(chunk3)), "cards: append ordinary cpp fence");
    render_doc_frame(ctx, doc, host, 760.f, 520.f);
    check(inlay_card_host_stats(host, &st_after), "cards: stats after ordinary fence");
    check(st_after.active_cards == 2u, "cards: ordinary cpp block does not spawn a card surface");

    inlay_card_host_destroy(host);
    inlay_doc_destroy(doc);
}

static void test_cards_signed_policy_and_tamper_rejection(EtchContext* ctx) {
    static constexpr char kAppId[] = "org.inlay.cards.test";
    uint8_t seed[32] = {};
    for (size_t i = 0u; i < sizeof(seed); ++i) seed[i] = uint8_t(0x41u + i);
    uint8_t sk[64] = {};
    InlayUpdateTrust trust = {};
    trust.struct_size = uint32_t(sizeof(InlayUpdateTrust));
    trust.application_id = make_str(kAppId);
    trust.minimum_version = 2u;
    crypto_ed25519_key_pair(sk, trust.public_key, seed);

    auto cfg = inlay_doc_config_default();
    InlayDoc* doc = inlay_doc_create(ctx, &cfg);
    check(doc != nullptr, "cards_sig: create doc");

    auto hdesc = inlay_card_host_desc_default();
    hdesc.require_signature = true;
    hdesc.trust = trust;

    InlayCardHost* host = inlay_card_host_create(ctx, &hdesc);
    check(host != nullptr, "cards_sig: create signed host");

    const char* valid_tsx =
        "export default function SignedCard() {\n"
        "  return <Text bold>Verified Signed Card</Text>;\n"
        "}";

    // Case A: Unsigned raw TSX -> MUST be rejected.
    check(inlay_doc_set_utf8(doc, make_str("```inlay-card\nexport default function X(){return <Text>NoSig</Text>;}\n```\n")),
          "cards_sig: set unsigned doc");
    render_doc_frame(ctx, doc, host, 640.f, 320.f);
    InlayCardHostStats st = {};
    check(inlay_card_host_stats(host, &st), "cards_sig: stats unsigned");
    check(st.signature_rejections == 1u && st.error_cards == 1u,
          "cards_sig: unsigned card rejected");

    // Case B: Valid Ed25519 signature, but version 1 < minimum_version (2) -> rollback rejected.
    char md_buf[16384] = {};
    check(build_signed_card_markdown(valid_tsx, kAppId, 1u, sk, false, md_buf, sizeof(md_buf)) > 0u,
          "cards_sig: build signed v1 bundle");
    check(inlay_doc_set_utf8(doc, make_str(md_buf)), "cards_sig: set v1 doc");
    render_doc_frame(ctx, doc, host, 640.f, 320.f);
    check(inlay_card_host_stats(host, &st), "cards_sig: stats rollback");
    check(st.signature_rejections == 2u, "cards_sig: rollback version < minimum_version rejected");

    // Case C: Valid Ed25519 signature + version 3 >= minimum_version -> compiles and runs!
    check(build_signed_card_markdown(valid_tsx, kAppId, 3u, sk, false, md_buf, sizeof(md_buf)) > 0u,
          "cards_sig: build signed v3 bundle");
    check(inlay_doc_set_utf8(doc, make_str(md_buf)), "cards_sig: set v3 doc");
    render_doc_frame(ctx, doc, host, 640.f, 320.f);
    check(inlay_card_host_stats(host, &st), "cards_sig: stats valid");
    check(st.signature_rejections == 2u, "cards_sig: valid signed card not rejected");
    check(st.error_cards == 0u && st.active_cards == 1u && st.compiled_total == 1u,
          "cards_sig: valid signed card verified, loaded, and active");

    // Case D: Tamper 1 bit in signed bundle -> MUST be rejected!
    check(build_signed_card_markdown(valid_tsx, kAppId, 3u, sk, true, md_buf, sizeof(md_buf)) > 0u,
          "cards_sig: build tampered v3 bundle");
    check(inlay_doc_set_utf8(doc, make_str(md_buf)), "cards_sig: set tampered doc");
    render_doc_frame(ctx, doc, host, 640.f, 320.f);
    check(inlay_card_host_stats(host, &st), "cards_sig: stats tampered");
    check(st.signature_rejections == 3u && st.error_cards == 1u,
          "cards_sig: 1-bit tampered signed card rejected");

    inlay_card_host_destroy(host);
    inlay_doc_destroy(doc);
}

static void test_cards_lru_eviction(EtchContext* ctx) {
    auto cfg = inlay_doc_config_default();
    InlayDoc* doc = inlay_doc_create(ctx, &cfg);
    check(doc != nullptr, "cards_lru: create doc");

    auto hdesc = inlay_card_host_desc_default();
    hdesc.max_cached_cards = 2u;
    InlayCardHost* host = inlay_card_host_create(ctx, &hdesc);
    check(host != nullptr, "cards_lru: create lru host");

    const char* four_cards =
        "```inlay-card\nexport default function A(){return <Text>Card A</Text>;}\n```\n\n"
        "```inlay-card\nexport default function B(){return <Text>Card B</Text>;}\n```\n\n"
        "```inlay-card\nexport default function C(){return <Text>Card C</Text>;}\n```\n\n"
        "```inlay-card\nexport default function D(){return <Text>Card D</Text>;}\n```\n";
    check(inlay_doc_set_utf8(doc, make_str(four_cards)), "cards_lru: set 4 cards");
    render_doc_frame(ctx, doc, host, 640.f, 960.f);

    InlayCardHostStats st = {};
    check(inlay_card_host_stats(host, &st), "cards_lru: stats");
    check(st.active_cards == 2u, "cards_lru: live cards bounded to max_cached_cards (2)");
    check(st.evicted_total >= 2u, "cards_lru: evicted >= 2 older cards under cap");

    inlay_card_host_clear(host);
    check(inlay_card_host_stats(host, &st), "cards_lru: stats after clear");
    check(st.active_cards == 0u, "cards_lru: clear destroys all live cards");

    inlay_card_host_destroy(host);
    inlay_doc_destroy(doc);
}

static void test_cards_instruction_budget_and_surface_bind(EtchContext* ctx) {
    auto cfg = inlay_doc_config_default();
    InlayDoc* doc = inlay_doc_create(ctx, &cfg);
    check(doc != nullptr, "cards_timeout: create doc");

    auto hdesc = inlay_card_host_desc_default();
    hdesc.card_max_tick_ms = 5.f;
    InlayCardHost* host = inlay_card_host_create(ctx, &hdesc);
    check(host != nullptr, "cards_timeout: create host");

    const char* infinite_loop =
        "```inlay-card\n"
        "export default function Hang() {\n"
        "  while (true) {}\n"
        "  return <Text>Never</Text>;\n"
        "}\n"
        "```\n";
    check(inlay_doc_set_utf8(doc, make_str(infinite_loop)), "cards_timeout: set infinite loop card");
    render_doc_frame(ctx, doc, host, 640.f, 320.f);

    InlayCardHostStats st = {};
    check(inlay_card_host_stats(host, &st), "cards_timeout: stats");
    check(st.error_cards == 1u, "cards_timeout: infinite loop terminated cleanly by instruction budget");

    // Also verify binding to a parent InlaySurface hosting <Doc document="chat" />.
    auto sdesc = inlay_surface_desc_default();
    InlaySurface* parent = inlay_surface_create(ctx, &sdesc);
    check(parent != nullptr, "cards_surface: create parent surface");
    check(inlay_doc_set_utf8(doc, make_str("```inlay-card\nexport default function Ok(){return <Text>Bound OK</Text>;}\n```\n")),
          "cards_surface: set doc");
    check(inlay_surface_bind_document(parent, make_str("chat"), doc), "cards_surface: bind doc");
    check(inlay_card_host_bind_surface(host, parent, doc), "cards_surface: bind card host to parent surface");
    check(inlay_surface_set_script(parent, make_str(
        "export function render() { return <Col width={640} height={320}><Doc document=\"chat\" width={620} height={300} /></Col>; }")),
          "cards_surface: set parent script");

    auto frame = etch_frame_desc_default();
    frame.viewport_w = 640u;
    frame.viewport_h = 320u;
    frame.dt_seconds = 0.016f;
    auto sv = inlay_surface_view_desc_default();
    sv.id = etch_id("cards_parent_surface");
    sv.width_px = 640.f;
    sv.height_px = 320.f;
    for (int i = 0; i < 2; ++i) {
        etch_begin_frame(ctx, &frame);
        inlay_surface_view(parent, &sv);
        etch_end_frame(ctx);
    }
    check(!inlay_surface_stats(parent).has_error, "cards_surface: parent surface renders cleanly");
    check(inlay_card_host_stats(host, &st), "cards_surface: read host stats");
    check(st.active_cards == 1u && st.error_cards == 0u,
          "cards_surface: card compiled & rendered through parent <Doc>");

    inlay_surface_bind_document(parent, make_str("chat"), nullptr);
    inlay_surface_destroy(parent);
    inlay_card_host_destroy(host);
    inlay_doc_destroy(doc);

    // Sandbox host-global isolation & duplicate-body independent block routing.
    {
        auto cfg2 = inlay_doc_config_default();
        InlayDoc* d2 = inlay_doc_create(ctx, &cfg2);
        ActionCapture cap2 = {};
        auto hd2 = inlay_card_host_desc_default();
        hd2.max_cached_cards = 4u;
        hd2.allowed_actions_csv = make_str("ping");
        hd2.on_action = on_card_action;
        hd2.action_user_data = &cap2;
        InlayCardHost* h2 = inlay_card_host_create(ctx, &hd2);
        inlay_card_host_set_document(h2, d2);

        const char* dup_md =
            "```inlay-card\n"
            "export default function Card() {\n"
            "  const isolated = (typeof setLocale === 'undefined') && (typeof setUiStrings === 'undefined') &&\n"
            "                   (typeof haptic === 'undefined') && (typeof pushFocusRestorePoint === 'undefined') &&\n"
            "                   (typeof getSystemPreferences === 'undefined') && (focusElement(12345) === false);\n"
            "  return <Box id=\"c\"><Text>{isolated ? 'SANDBOX_OK' : 'LEAKED'}</Text></Box>;\n"
            "}\n"
            "export function onEvent(n) { if (n === 'go') action('ping', { ok: typeof setLocale === 'undefined' && focusElement(999) === false }); }\n"
            "```\n\n"
            "```inlay-card\n"
            "export default function Card() {\n"
            "  const isolated = (typeof setLocale === 'undefined') && (typeof setUiStrings === 'undefined') &&\n"
            "                   (typeof haptic === 'undefined') && (typeof pushFocusRestorePoint === 'undefined') &&\n"
            "                   (typeof getSystemPreferences === 'undefined') && (focusElement(12345) === false);\n"
            "  return <Box id=\"c\"><Text>{isolated ? 'SANDBOX_OK' : 'LEAKED'}</Text></Box>;\n"
            "}\n"
            "export function onEvent(n) { if (n === 'go') action('ping', { ok: typeof setLocale === 'undefined' && focusElement(999) === false }); }\n"
            "```\n";
        inlay_doc_set_utf8(d2, make_str(dup_md));
        render_doc_frame(ctx, d2, h2, 640.f, 520.f);
        render_doc_frame(ctx, d2, h2, 640.f, 520.f);

        InlayCardHostStats st2 = {};
        check(inlay_card_host_stats(h2, &st2), "cards_iso: stats");
        check(st2.active_cards == 2u && st2.error_cards == 0u,
              "cards_iso: identical card bodies keep distinct slots per block_index");
        check(inlay_card_host_dispatch(h2, 0u, make_str("go"), make_str("{}")), "cards_iso: dispatch block 0");
        const uint32_t first_blk = cap2.last_block;
        const bool first_ok = std::strstr(cap2.last_payload, "true") != nullptr;
        check(inlay_card_host_dispatch(h2, 1u, make_str("go"), make_str("{}")), "cards_iso: dispatch block 1");
        const uint32_t second_blk = cap2.last_block;
        check(first_ok && first_blk == 0u && second_blk == 1u && cap2.action_count == 2,
              "cards_iso: sandbox globals stripped and identical cards route distinct block_index");

        inlay_card_host_destroy(h2);
        inlay_doc_destroy(d2);
    }
}

} // namespace

int main(int argc, char** argv) {
    const char* png_path = nullptr;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--png") == 0) png_path = argv[i + 1];
    }

    auto cdesc = etch_context_desc_default();
    cdesc.headless = true;
    EtchContext* ctx = etch_create_context(&cdesc);
    check(ctx != nullptr, "cards: create headless Etch context");
    if (!ctx) return 1;

    test_cards_streaming_sandbox_and_actions(ctx, png_path);
    test_cards_signed_policy_and_tamper_rejection(ctx);
    test_cards_lru_eviction(ctx);
    test_cards_instruction_budget_and_surface_bind(ctx);

    etch_destroy_context(ctx);
    if (g_failures != 0) {
        std::fprintf(stderr, "inlay_cards_tests FAILED (%d failures)\n", g_failures);
        return 1;
    }
    std::printf("inlay_cards_tests PASSED\n");
    return 0;
}
