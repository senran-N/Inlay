#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
#include <immintrin.h>
#endif

namespace inlay_bundle {

inline constexpr char magic[4] = {'I', 'N', 'L', 'Y'};
inline constexpr uint32_t version = 2u;
inline constexpr uint32_t pretranspiled = 1u;
inline constexpr uint32_t max_modules = 257u;
inline constexpr uint32_t max_records = 1024u;
inline constexpr uint32_t max_name_bytes = 127u;
inline constexpr uint32_t max_source_bytes = 4u * 1024u * 1024u;
inline constexpr uint32_t max_asset_bytes = 16u * 1024u * 1024u;
inline constexpr size_t max_bundle_bytes = 64u * 1024u * 1024u;
inline constexpr size_t digest_offset = 20u;
inline constexpr size_t digest_bytes = 32u;
inline constexpr size_t header_bytes = 52u;
inline constexpr size_t record_bytes = 12u;

// An authenticated release appends metadata and an Ed25519 signature to a v2
// developer bundle. The signature covers every byte of the metadata.
inline constexpr uint8_t signature_domain[] = {
    'I','N','L','A','Y','-','S','I','G','N','A','T','U','R','E','1'
};
inline constexpr size_t signed_metadata_bytes = 96u;
inline constexpr size_t signature_trailer_bytes = signed_metadata_bytes + 64u;
struct ReleaseIdentity {
    char marker[20] = "InlayReleaseTrust1";
    uint8_t public_key[32] = {};
    uint8_t version_le[8] = {};
    uint8_t id_size = 0;
    char application_id[max_name_bytes] = {};
};
static_assert(sizeof(ReleaseIdentity) == 188);
bool sign_release(const uint8_t* payload, size_t size, const char* id, size_t id_bytes,
                  uint64_t version, const uint8_t secret[64], uint8_t trailer[signature_trailer_bytes]) noexcept;

// A transfer is not an executable format. It carries the ordinary signed target
// descriptor, the identity of the confirmed base, and changed positional 4 KiB
// blocks. The updater reconstructs AND verifies the exact ordinary release.
inline constexpr uint8_t delta_domain[8] = {'I', 'N', 'L', 'D', 'L', 'T', 1, 0};
inline constexpr size_t delta_block = 4096;
inline constexpr size_t delta_prefix = sizeof(delta_domain) + 8 + digest_bytes + signature_trailer_bytes;
inline constexpr size_t delta_max_map = (max_bundle_bytes / delta_block + 7) / 8;
inline constexpr size_t delta_max_wire = delta_prefix + delta_max_map + max_bundle_bytes;
// Inputs must have been authenticated by the authoring tool with the same key
// and app identity. Writes into SDL-allocated memory; caller releases it.
bool make_release_delta(const uint8_t* base, size_t base_size, const uint8_t* target, size_t target_size,
                        void** wire, size_t* wire_size) noexcept;

enum RecordKind : uint32_t {
    RecordModule = 0u,
    RecordImage = 1u,
    RecordFont = 2u,
    RecordSourceMap = 3u,
    RecordVideo = 4u
};

struct Sha256Ctx {
    uint32_t state[8];
    uint64_t total_bytes;
    uint8_t block[64];
    uint32_t block_used;
};

inline uint32_t sha256_rotr(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

#if defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
// SHA-NI computes the same FIPS 180-4 rounds as the portable loop. Keep the
// byte decoding, schedule, padding and digest encoding common to both paths.
__attribute__((target("sha,ssse3,sse4.1"))) inline void sha256_x86_rounds(
    uint32_t state[8], const uint32_t w[64], const uint32_t k[64]) noexcept {
    __m128i low = _mm_loadu_si128(reinterpret_cast<const __m128i*>(state));
    __m128i high = _mm_loadu_si128(reinterpret_cast<const __m128i*>(state + 4));
    const __m128i tmp = _mm_shuffle_epi32(low, 0xb1);
    high = _mm_shuffle_epi32(high, 0x1b);
    low = _mm_alignr_epi8(tmp, high, 8);
    high = _mm_blend_epi16(high, tmp, 0xf0);
    const __m128i save_low = low, save_high = high;
    for (unsigned i = 0; i < 64; i += 4) {
        __m128i wk = _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(w + i)),
                                   _mm_loadu_si128(reinterpret_cast<const __m128i*>(k + i)));
        high = _mm_sha256rnds2_epu32(high, low, wk);
        wk = _mm_shuffle_epi32(wk, 0x0e);
        low = _mm_sha256rnds2_epu32(low, high, wk);
    }
    low = _mm_shuffle_epi32(_mm_add_epi32(low, save_low), 0x1b);
    high = _mm_shuffle_epi32(_mm_add_epi32(high, save_high), 0xb1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state), _mm_blend_epi16(low, high, 0xf0));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state + 4), _mm_alignr_epi8(high, low, 8));
}
#endif

inline void sha256_transform(uint32_t state[8], const uint8_t block[64]) noexcept {
    static constexpr uint32_t kRound[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t w[64];
    for (uint32_t i = 0u; i < 16u; ++i) {
        w[i] = (uint32_t(block[i * 4u]) << 24u) |
               (uint32_t(block[i * 4u + 1u]) << 16u) |
               (uint32_t(block[i * 4u + 2u]) << 8u) |
               uint32_t(block[i * 4u + 3u]);
    }
    for (uint32_t i = 16u; i < 64u; ++i) {
        const uint32_t s0 = sha256_rotr(w[i - 15u], 7u) ^ sha256_rotr(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
        const uint32_t s1 = sha256_rotr(w[i - 2u], 17u) ^ sha256_rotr(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
#if defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
    if (__builtin_cpu_supports("sha") && __builtin_cpu_supports("ssse3") && __builtin_cpu_supports("sse4.1")) {
        sha256_x86_rounds(state, w, kRound);
        return;
    }
#endif
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t S1 = sha256_rotr(e, 6u) ^ sha256_rotr(e, 11u) ^ sha256_rotr(e, 25u);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t temp1 = h + S1 + ch + kRound[i] + w[i];
        const uint32_t S0 = sha256_rotr(a, 2u) ^ sha256_rotr(a, 13u) ^ sha256_rotr(a, 22u);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

inline void sha256_init(Sha256Ctx* ctx) noexcept {
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->total_bytes = 0ull;
    ctx->block_used = 0u;
}

inline void sha256_update(Sha256Ctx* ctx, const void* data, size_t len) noexcept {
    const auto* p = static_cast<const uint8_t*>(data);
    ctx->total_bytes += uint64_t(len);
    if (ctx->block_used > 0u) {
        const size_t need = 64u - ctx->block_used;
        const size_t take = len < need ? len : need;
        memcpy(ctx->block + ctx->block_used, p, take);
        ctx->block_used += static_cast<uint32_t>(take);
        p += take;
        len -= take;
        if (ctx->block_used == 64u) {
            sha256_transform(ctx->state, ctx->block);
            ctx->block_used = 0u;
        }
    }
    while (len >= 64u) {
        sha256_transform(ctx->state, p);
        p += 64u;
        len -= 64u;
    }
    if (len > 0u) {
        memcpy(ctx->block, p, len);
        ctx->block_used = static_cast<uint32_t>(len);
    }
}

inline void sha256_final(Sha256Ctx* ctx, uint8_t out[32]) noexcept {
    const uint64_t bit_len = ctx->total_bytes * 8ull;
    ctx->block[ctx->block_used++] = 0x80u;
    if (ctx->block_used > 56u) {
        memset(ctx->block + ctx->block_used, 0, 64u - ctx->block_used);
        sha256_transform(ctx->state, ctx->block);
        ctx->block_used = 0u;
    }
    memset(ctx->block + ctx->block_used, 0, 56u - ctx->block_used);
    for (uint32_t i = 0u; i < 8u; ++i) {
        ctx->block[56u + i] = static_cast<uint8_t>((bit_len >> (56u - i * 8u)) & 0xFFu);
    }
    sha256_transform(ctx->state, ctx->block);
    for (uint32_t i = 0u; i < 8u; ++i) {
        out[i * 4u]      = static_cast<uint8_t>((ctx->state[i] >> 24u) & 0xFFu);
        out[i * 4u + 1u] = static_cast<uint8_t>((ctx->state[i] >> 16u) & 0xFFu);
        out[i * 4u + 2u] = static_cast<uint8_t>((ctx->state[i] >> 8u) & 0xFFu);
        out[i * 4u + 3u] = static_cast<uint8_t>(ctx->state[i] & 0xFFu);
    }
}

inline void sha256(const void* data, size_t len, uint8_t out[32]) noexcept {
    Sha256Ctx ctx = {};
    sha256_init(&ctx);
    if (len > 0u && data) sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

inline bool sha256_equal_ct(const uint8_t a[32], const uint8_t b[32]) noexcept {
    uint8_t diff = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    return diff == 0u;
}

inline void compute_bundle_digest(const unsigned char* bytes, size_t size, uint8_t out[32]) noexcept {
    Sha256Ctx ctx = {};
    sha256_init(&ctx);
    const uint8_t zeros[digest_bytes] = {};
    sha256_update(&ctx, bytes, digest_offset);
    sha256_update(&ctx, zeros, digest_bytes);
    if (size > header_bytes) {
        sha256_update(&ctx, bytes + header_bytes, size - header_bytes);
    }
    sha256_final(&ctx, out);
}

}
