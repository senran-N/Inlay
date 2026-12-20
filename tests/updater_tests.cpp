#if defined(INLAY_TEST_RELEASE_HOST)
#include "../tools/inlay_release_services.h"
#endif
#include <inlay/inlay_updater_c.h>
#include "../src/inlay_bundle_format.h"
#include "monocypher-ed25519.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace inlay_bundle;
InlayUpdateTrust trust{};
uint8_t fixture_secret[64]{};
constexpr char app_id[] = "org.inlay.updater.fixture";

struct Fragments {
    const uint8_t* p;
    size_t left;
};
size_t fragments(void* user, void* out, size_t n) {
    auto* f = static_cast<Fragments*>(user);
    if (n > f->left)
        n = f->left;
    if (n > 37)
        n = 37;
    if (n)
        std::memcpy(out, f->p, n);
    f->p += n;
    f->left -= n;
    return n;
}
void key() {
    // Public deterministic test material, generated independently on each invocation.
    uint8_t seed[32] = {};
    for (size_t i = 0; i < sizeof seed; ++i) seed[i] = uint8_t(i);
    trust.struct_size = sizeof trust;
    trust.application_id = {app_id, sizeof(app_id) - 1, false};
    trust.minimum_version = 1;
    crypto_ed25519_key_pair(fixture_secret, trust.public_key, seed);
}

void bundle(uint8_t* data, size_t n, uint64_t ver) {
    std::memset(data, 0, n + signature_trailer_bytes);
    std::memcpy(data, magic, 4);
    data[4] = uint8_t(version);
    data[header_bytes] = uint8_t(ver);
    uint8_t digest[32]; compute_bundle_digest(data, n, digest);
    std::memcpy(data + digest_offset, digest, sizeof digest);
    if (!sign_release(data, n, app_id, sizeof(app_id) - 1, ver, fixture_secret, data + n)) std::abort();
}
}

#define CHECK(expr) do {if (!(expr)) {std::fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); return 1;}} while (0)

int main(int argc, char** argv) {
    key();
    if (argc == 3 && !std::strcmp(argv[1], "--cold-verify")) {
        size_t n = 0;
        void* signed_data = SDL_LoadFile(argv[2], &n);
        CHECK(signed_data && n == 5u * 1024 * 1024 + signature_trailer_bytes);
        InlayVerifiedBundle result{};
        double times[9];
        for (double& elapsed : times) {
            const Uint64 start = SDL_GetTicksNS();
            CHECK(inlay_update_verify(&trust, signed_data, n, &result) && result.version == 7);
            elapsed = double(SDL_GetTicksNS() - start) / 1.0e6;
        }
        std::printf("5 MiB verification fresh process first %.3f ms; samples:", times[0]);
        for (double elapsed : times) std::printf(" %.3f", elapsed);
        std::printf("\n");
        SDL_free(signed_data);
        return times[0] <= 25.0 ? 0 : 1;
    }
    constexpr size_t bytes = header_bytes + 64, total = bytes + signature_trailer_bytes;
    uint8_t a[total], b[total], c[total], d[total];
    bundle(a, bytes, 1); bundle(b, bytes, 2); bundle(c, bytes, 3); bundle(d, bytes, 4);
    InlayVerifiedBundle v{};
    if (argc == 3 && !std::strcmp(argv[1], "--abandon")) {
        auto* s = inlay_update_store_open(argv[2], &trust, nullptr, 0);
        CHECK(s && inlay_update_begin(s, &v) && v.version == 3);
        std::_Exit(37); // Simulate an app exit before the successful first-frame acknowledgement.
    }
    CHECK(argc == 2);
    // FIPS 180-4 known-answer vectors exercise padding and thousands of blocks
    // independently of the reference signing and verification paths.
    const uint8_t abc[32] = {0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    const uint8_t million_a[32] = {0xcd,0xc7,0x6e,0x5c,0x99,0x14,0xfb,0x92,0x81,0xa1,0xc7,0xe2,0x84,0xd7,0x3e,0x67,0xf1,0x80,0x9a,0x48,0xa4,0x97,0x20,0x0e,0x04,0x6d,0x39,0xcc,0xc7,0x11,0x2c,0xd0};
    uint8_t digest[32], chunk[1000]; std::memset(chunk, 'a', sizeof chunk);
    sha256("abc", 3, digest); CHECK(!std::memcmp(digest, abc, sizeof digest));
    Sha256Ctx hashing{}; sha256_init(&hashing);
    for (unsigned i = 0; i < 1000; ++i) sha256_update(&hashing, chunk, sizeof chunk);
    sha256_final(&hashing, digest); CHECK(!std::memcmp(digest, million_a, sizeof digest));
    char* dir = nullptr;
    CHECK(SDL_asprintf(&dir, "%s/updater-cases-%llu", argv[1], static_cast<unsigned long long>(SDL_GetPerformanceCounter())) > 0);
    CHECK(SDL_CreateDirectory(dir));
    char *manifest = nullptr, *slot = nullptr, *partial = nullptr, *storage = nullptr;
    CHECK(SDL_asprintf(&manifest, "%s/inlay-update.state", dir) > 0 &&
          SDL_asprintf(&slot, "%s/inlay-release-a.bundle", dir) > 0 &&
          SDL_asprintf(&partial, "%s/inlay-release-a.bundle.incomplete", dir) > 0 &&
          SDL_asprintf(&storage, "%s/localStorage-fixture", dir) > 0);
    CHECK(SDL_SaveFile(storage, "saved", 5));
    CHECK(inlay_update_verify(&trust, a, total, &v) && v.version == 1);
    auto other = trust; other.application_id = {"different", 9, false};
    CHECK(!inlay_update_verify(&other, a, total, &v) && !v.payload);
    other = trust; other.public_key[1] ^= 1;
    CHECK(!inlay_update_verify(&other, a, total, &v));
    other = trust; other.minimum_version = 2;
    CHECK(!inlay_update_verify(&other, a, total, &v));
    CHECK(!inlay_update_verify(&trust, a, bytes, &v));
    CHECK(!inlay_update_store_open(dir, &trust, a, bytes));
    auto* s = inlay_update_store_open(dir, &trust, a, total);
    CHECK(s && !inlay_update_store_open(dir, &trust, a, total));
    CHECK(inlay_update_begin(s, &v) && v.version == 1 && inlay_update_confirm(s));
    b[header_bytes] ^= 1;
    CHECK(!inlay_update_stage(s, b, total)); b[header_bytes] ^= 1;
    b[total - 1] ^= 1;
    CHECK(!inlay_update_stage(s, b, total)); b[total - 1] ^= 1;
    CHECK(inlay_update_stage(s, b, total));
    inlay_update_store_close(s);
    s = inlay_update_store_open(dir, &trust, nullptr, 0);
    CHECK(s && inlay_update_begin_ex(s, &v) == INLAY_UPDATE_SELECTION_TRIAL && v.version == 2);
#if defined(INLAY_TEST_RELEASE_HOST)
    {
        release_services::AppState data;
        auto* pending = &data;
        CHECK(data.open(dir, trust));
        CHECK(release_services::finish_startup(ETCH_WINDOW_RENDER_SKIPPED, s, pending));
        CHECK(s && pending && data.provisional);
        CHECK(!release_services::finish_startup(ETCH_WINDOW_RENDER_FAILED, s, pending));
        CHECK(s && pending && data.provisional);
        data.fault = true;
        CHECK(!release_services::finish_startup(ETCH_WINDOW_RENDER_SUBMITTED, s, pending));
        CHECK(s && pending && data.provisional);
        data.fault = false;
        CHECK(release_services::finish_startup(ETCH_WINDOW_RENDER_SUBMITTED, s, pending));
        CHECK(!s && !pending && !data.provisional);
    }
    s = inlay_update_store_open(dir, &trust, nullptr, 0);
    CHECK(s && inlay_update_begin_ex(s, &v) == INLAY_UPDATE_SELECTION_STABLE && v.version == 2);
#endif
    CHECK(inlay_update_confirm(s) && inlay_update_confirm(s));
    CHECK(!inlay_update_stage(s, a, total) && !inlay_update_stage(s, b, total));
    CHECK(inlay_update_stage(s, c, total));
    inlay_update_store_close(s);
    const char* cmd[] = {argv[0], "--abandon", dir, nullptr};
    SDL_Process* child = SDL_CreateProcess(cmd, false);
    int result = 0;
    CHECK(child && SDL_WaitProcess(child, true, &result) && result == 37); SDL_DestroyProcess(child);
    s = inlay_update_store_open(dir, &trust, nullptr, 0);
    CHECK(s && inlay_update_begin(s, &v) && v.version == 2 && inlay_update_confirm(s));
    CHECK(!inlay_update_stage(s, c, total) && inlay_update_stage(s, d, total));
    inlay_update_store_close(s);
    CHECK(SDL_SaveFile(slot, d, bytes / 2)); // incomplete staged file ignored, active slot untouched.
    CHECK(SDL_SaveFile(partial, "partial", 7)); // leftover pre-rename temporary must never become live.
    s = inlay_update_store_open(dir, &trust, nullptr, 0);
    CHECK(s && inlay_update_begin(s, &v) && v.version == 2 && inlay_update_confirm(s));
    inlay_update_store_close(s);
    size_t saved_size = 0;
    void* saved = SDL_LoadFile(storage, &saved_size);
    CHECK(saved && saved_size == 5 && !std::memcmp(saved, "saved", 5)); SDL_free(saved);
    CHECK(SDL_SaveFile(manifest, "damaged", 7) && !inlay_update_store_open(dir, &trust, a, total));
    // A native host upgrade reuses its application store, not a freshly seeded directory.
    char* upgrade = nullptr;
    CHECK(SDL_asprintf(&upgrade, "%s/new-host",dir)>0 && SDL_CreateDirectory(upgrade));
    InlayUpdateOpenStatus status{};
    CHECK(!inlay_update_store_open_ex(upgrade,&trust,nullptr,0,&status) && status==INLAY_UPDATE_OPEN_NEED_FACTORY);
    s=inlay_update_store_open(upgrade,&trust,a,total);
    CHECK(s && inlay_update_begin(s,&v) && inlay_update_confirm(s));
    inlay_update_store_close(s);
    s = inlay_update_store_open(upgrade, &trust, nullptr, 0);
    CHECK(s && inlay_update_begin_ex(s, &v) == INLAY_UPDATE_SELECTION_STABLE && v.version == 1);
    inlay_update_store_close(s);
    auto host2=trust; host2.minimum_version=2;
    CHECK(!inlay_update_store_open_ex(upgrade,&host2,nullptr,0,&status) && status==INLAY_UPDATE_OPEN_NEED_FACTORY);
    s=inlay_update_store_open_ex(upgrade,&host2,b,total,&status);
    CHECK(status==INLAY_UPDATE_OPEN_READY && s && inlay_update_begin_ex(s,&v)==INLAY_UPDATE_SELECTION_STABLE &&
          v.version==2 && inlay_update_confirm(s));
    CHECK(!inlay_update_stage(s,b,total));
    inlay_update_store_close(s);
    s=inlay_update_store_open_ex(upgrade,&host2,nullptr,0,&status);
    CHECK(s && status==INLAY_UPDATE_OPEN_READY && inlay_update_stage(s,d,total));
    inlay_update_store_close(s);
    // v4 was signed and staged before the installed host moves to v3. Keep
    // that trial and the verified v3 fallback, never re-run obsolete stable v2.
    auto host3=trust; host3.minimum_version=3;
    s=inlay_update_store_open(upgrade,&host3,c,total);
    CHECK(s && inlay_update_begin_ex(s,&v)==INLAY_UPDATE_SELECTION_TRIAL && v.version==4);
    inlay_update_store_close(s); // v4 never acknowledged; v3, not v2, must boot.
    s=inlay_update_store_open(upgrade,&host3,nullptr,0);
    CHECK(s && inlay_update_begin_ex(s,&v)==INLAY_UPDATE_SELECTION_STABLE && v.version==3 &&
          inlay_update_confirm(s) && !inlay_update_stage(s,d,total));
    inlay_update_store_close(s); SDL_free(upgrade);

    char *retry=nullptr,*pending=nullptr,*unavailable=nullptr;
    CHECK(SDL_asprintf(&retry,"%s/retry",dir)>0 && SDL_CreateDirectory(retry));
    CHECK(SDL_asprintf(&pending,"%s/inlay-release-b.bundle",retry)>0 &&
          SDL_asprintf(&unavailable,"%s/temporarily-unavailable",retry)>0);
    s=inlay_update_store_open(retry,&trust,a,total);
    CHECK(s && inlay_update_stage(s,b,total)); inlay_update_store_close(s);
    CHECK(SDL_RenamePath(pending,unavailable));
    s=inlay_update_store_open(retry,&trust,nullptr,0);
    CHECK(s && inlay_update_begin_ex(s,&v)==INLAY_UPDATE_SELECTION_DEFERRED && v.version==1 && inlay_update_confirm(s));
    inlay_update_store_close(s);
    CHECK(SDL_RenamePath(unavailable,pending));
    s=inlay_update_store_open(retry,&trust,nullptr,0);
    CHECK(s && inlay_update_begin_ex(s,&v)==INLAY_UPDATE_SELECTION_TRIAL && v.version==2 && inlay_update_confirm(s));
    inlay_update_store_close(s); SDL_free(retry); SDL_free(pending); SDL_free(unavailable);
    // The same store transition accepts either transport. A readable queued
    // release keeps priority. If its file is unavailable, a strictly newer
    // signed release can supersede it without overwriting either referenced slot.
    for (int from_delta = 0; from_delta != 2; ++from_delta) {
        char *root = nullptr, *queued = nullptr, *held = nullptr;
        CHECK(SDL_asprintf(&root, "%s/supersede-%d", dir, from_delta) > 0 && SDL_CreateDirectory(root));
        CHECK(SDL_asprintf(&queued, "%s/inlay-release-b.bundle", root) > 0 &&
              SDL_asprintf(&held, "%s/fixture-held", root) > 0);
        void* wire = nullptr;
        size_t amount = 0;
        CHECK(make_release_delta(a, bytes, c, bytes, &wire, &amount));
        const auto offer_c = [&](InlayUpdateStore* store) {
            Fragments input{static_cast<const uint8_t*>(wire), amount};
            return from_delta ? inlay_update_stage_delta(store, amount, fragments, &input)
                              : inlay_update_stage(store, c, total);
        };
        auto* store = inlay_update_store_open(root, &trust, a, total);
        CHECK(store && inlay_update_stage(store, b, total) && !offer_c(store));
        inlay_update_store_close(store);
        CHECK(SDL_RenamePath(queued, held));
        store = inlay_update_store_open(root, &trust, nullptr, 0);
        CHECK(store && inlay_update_begin_ex(store, &v) == INLAY_UPDATE_SELECTION_DEFERRED &&
              v.version == 1 && inlay_update_confirm(store));
        inlay_update_store_close(store);
        store = inlay_update_store_open(root, &trust, nullptr, 0);
        CHECK(store && !inlay_update_stage(store, b, total) && offer_c(store));
        inlay_update_store_close(store);
        // If the old v2 later returns, its filename must no longer be selected.
        CHECK(SDL_RenamePath(held, queued));
        store = inlay_update_store_open(root, &trust, nullptr, 0);
        CHECK(store && inlay_update_begin_ex(store, &v) == INLAY_UPDATE_SELECTION_TRIAL &&
              v.version == 3 && !inlay_update_stage(store, d, total));
        if (from_delta) CHECK(inlay_update_confirm(store));
        inlay_update_store_close(store);
        store = inlay_update_store_open(root, &trust, nullptr, 0);
        CHECK(store && inlay_update_begin_ex(store, &v) == INLAY_UPDATE_SELECTION_STABLE &&
              v.version == (from_delta ? 3u : 1u) && !inlay_update_stage(store, c, total));
        inlay_update_store_close(store);
        SDL_free(wire); SDL_free(held); SDL_free(queued); SDL_free(root);
    }
    std::puts("Authenticated supersession: healthy queue, deferred retry, spare slot, trial and high-water passed.");
    // Transfer only touched positional blocks. Deliberately stop and retry a read;
    // failures must not change the existing confirmed selection or high-water.
    char* deltadir = nullptr;
    CHECK(SDL_asprintf(&deltadir, "%s/delta", dir) > 0 && SDL_CreateDirectory(deltadir));
    constexpr size_t blockfixture = 5 * delta_block, signedfixture = blockfixture + signature_trailer_bytes;
    auto* src = static_cast<uint8_t*>(SDL_malloc(signedfixture));
    auto* dst = static_cast<uint8_t*>(SDL_malloc(signedfixture));
    CHECK(src && dst);
    bundle(src, blockfixture, 1);
    bundle(dst, blockfixture, 2);
    void* transfer = nullptr;
    size_t amount = 0;
    CHECK(make_release_delta(src, blockfixture, dst, blockfixture, &transfer, &amount) &&
          amount < signedfixture / 3);
    auto* packet = static_cast<uint8_t*>(transfer);
    auto* ds = inlay_update_store_open(deltadir, &trust, src, signedfixture);
    CHECK(ds);
    Fragments body{packet, amount - 1};
    CHECK(!inlay_update_stage_delta(ds, amount, fragments, &body));
    body = {packet, amount};
    CHECK(!inlay_update_stage_delta(ds, delta_max_wire + 1, fragments, &body) && body.left == amount);
    packet[48 + signed_metadata_bytes] ^= 1;
    body = {packet, amount};
    CHECK(!inlay_update_stage_delta(ds, amount, fragments, &body) && body.left == amount - delta_prefix);
    packet[48 + signed_metadata_bytes] ^= 1;
    packet[amount - 1] ^= 1;
    body = {packet, amount};
    CHECK(!inlay_update_stage_delta(ds, amount, fragments, &body));
    packet[amount - 1] ^= 1;
    packet[16] ^= 1;
    body = {packet, amount};
    CHECK(!inlay_update_stage_delta(ds, amount, fragments, &body));
    packet[16] ^= 1;
    body = {packet, amount};
    CHECK(inlay_update_stage_delta(ds, amount, fragments, &body) && !body.left);
    CHECK(inlay_update_begin_ex(ds, &v) == INLAY_UPDATE_SELECTION_TRIAL && v.version == 2 &&
          v.payload_size == blockfixture && !std::memcmp(v.payload, dst, blockfixture) &&
          inlay_update_confirm(ds));
    inlay_update_store_close(ds);
    ds = inlay_update_store_open(deltadir, &trust, nullptr, 0);
    body = {packet, amount};
    CHECK(ds && !inlay_update_stage_delta(ds, amount, fragments, &body));
    CHECK(inlay_update_begin(ds, &v) && v.version == 2);
    inlay_update_store_close(ds);
    std::printf("Bounded signed delta: %zu wire bytes for %zu signed bytes, fragmentation and retry passed.\n",
                amount, signedfixture);
    SDL_free(deltadir);
    SDL_free(transfer);
    SDL_free(dst);
    SDL_free(src);
    constexpr size_t five_mb = 5u * 1024 * 1024;
    uint8_t* big = static_cast<uint8_t*>(SDL_malloc(five_mb + signature_trailer_bytes));
    CHECK(big); bundle(big, five_mb, 7);
    char* large_path = nullptr;
    CHECK(SDL_asprintf(&large_path, "%s/5MiB.signed", dir) > 0);
    CHECK(SDL_SaveFile(large_path, big, five_mb + signature_trailer_bytes));
    const char* perf[] = {argv[0], "--cold-verify", large_path, nullptr};
    SDL_Process* proc = SDL_CreateProcess(perf, false);
    CHECK(proc && SDL_WaitProcess(proc, true, &result) && result == 0);
    SDL_DestroyProcess(proc);
    std::printf("Offline rejection, single-writer, durability, process crash, rollback and state preservation passed.\n");
    SDL_free(large_path); SDL_free(big); SDL_free(dir); SDL_free(manifest); SDL_free(slot); SDL_free(partial); SDL_free(storage);
    return 0;
}
