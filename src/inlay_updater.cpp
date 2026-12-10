#include <inlay/inlay_updater_c.h>
#include "inlay_bundle_format.h"
#include "monocypher-ed25519.h"
#include <cstring>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#endif

namespace {
bool update_digest(const void* bytes, size_t size, uint8_t digest[32]) noexcept {
#if defined(_WIN32)
    BCRYPT_ALG_HANDLE sha;
    if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    const auto status = BCryptHash(sha, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(bytes)),
                                   static_cast<ULONG>(size), digest, 32);
    BCryptCloseAlgorithmProvider(sha, 0);
    return status >= 0;
#elif defined(__APPLE__)
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    const auto* p = static_cast<const uint8_t*>(bytes);
    size_t left = size;
    while (left > 0u) {
        const CC_LONG chunk = left > 0x40000000u ? 0x40000000u : static_cast<CC_LONG>(left);
        CC_SHA256_Update(&ctx, p, chunk);
        p += chunk;
        left -= chunk;
    }
    CC_SHA256_Final(digest, &ctx);
    return true;
#else
    inlay_bundle::sha256(bytes, size, digest);
    return true;
#endif
}

bool valid_release_input(const uint8_t* bytes, size_t size, const char* id, size_t id_bytes) noexcept {
    return bytes && size >= inlay_bundle::header_bytes && size <= inlay_bundle::max_bundle_bytes &&
           !std::memcmp(bytes, inlay_bundle::magic, 4) && id && id_bytes &&
           id_bytes <= inlay_bundle::max_name_bytes && !std::memchr(id, 0, id_bytes);
}

void store_le64(uint8_t* out, uint64_t value) noexcept {
    for (unsigned i = 0; i < 8; ++i) out[i] = uint8_t(value >> (8u * i));
}
uint64_t load_le64(const uint8_t* bytes) noexcept {
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value |= uint64_t(bytes[i]) << (8u * i);
    return value;
}
}

bool inlay_bundle::sign_release(const uint8_t* bytes, size_t size, const char* id, size_t id_bytes,
                                uint64_t version_number, const uint8_t secret[64], uint8_t* trailer) noexcept {
    if (!version_number || !valid_release_input(bytes, size, id, id_bytes)) return false;
    std::memcpy(trailer, signature_domain, sizeof signature_domain);
    store_le64(trailer + 16, version_number);
    store_le64(trailer + 24, size);
    if (!update_digest(id, id_bytes, trailer + 32) || !update_digest(bytes, size, trailer + 64)) return false;
    crypto_ed25519_sign(trailer + signed_metadata_bytes, secret, trailer, signed_metadata_bytes);
    return true;
}

namespace {
enum class Verification { Verified, Invalid, Unavailable };
Verification verify_descriptor(const InlayUpdateTrust& trust, const uint8_t* trailer, uint64_t payload_size) {
    using namespace inlay_bundle;
    const uint64_t signed_version = load_le64(trailer + 16);
    if (payload_size < header_bytes || payload_size > max_bundle_bytes ||
        std::memcmp(trailer, signature_domain, sizeof signature_domain) ||
        load_le64(trailer + 24) != payload_size || !signed_version || signed_version < trust.minimum_version ||
        crypto_ed25519_check(trailer + signed_metadata_bytes, trust.public_key, trailer, signed_metadata_bytes))
        return Verification::Invalid;
    uint8_t id[32];
    if (!update_digest(trust.application_id.chars, trust.application_id.length, id))
        return Verification::Unavailable;
    return sha256_equal_ct(id, trailer + 32) ? Verification::Verified : Verification::Invalid;
}
Verification verify_release(const InlayUpdateTrust* trust, const void* signed_bytes,
                                               size_t size, InlayVerifiedBundle* out) {
    using namespace inlay_bundle;
    if (!out) return Verification::Invalid;
    *out = {};
    if (!trust || trust->struct_size < sizeof(InlayUpdateTrust) || size < signature_trailer_bytes) return Verification::Invalid;
    size_t payload_size = size - signature_trailer_bytes;
    const auto* bytes = static_cast<const uint8_t*>(signed_bytes);
    if (!valid_release_input(bytes, payload_size, trust->application_id.chars, trust->application_id.length)) return Verification::Invalid;
    const uint8_t* trailer = bytes + payload_size;
    const uint64_t release = load_le64(trailer + 16);
    const auto descriptor = verify_descriptor(*trust, trailer, payload_size);
    if (descriptor != Verification::Verified)
        return descriptor;
    uint8_t digest[32];
    if (!update_digest(bytes, payload_size, digest)) return Verification::Unavailable;
    if (!sha256_equal_ct(digest, trailer + 64)) return Verification::Invalid;
    *out = {bytes, payload_size, release};
    return Verification::Verified;
}
}
extern "C" INLAY_API bool inlay_update_verify(const InlayUpdateTrust* trust, const void* bytes,
                                               size_t size, InlayVerifiedBundle* out) {
    return verify_release(trust, bytes, size, out) == Verification::Verified;
}

extern "C" INLAY_API bool inlay_surface_load_signed_bundle(InlaySurface* surface, const InlayUpdateTrust* trust,
                                                           const void* signed_bytes, size_t size_bytes,
                                                           uint64_t* out_version) {
    if (!surface || !trust || !signed_bytes || !size_bytes) return false;
    InlayVerifiedBundle verified = {};
    if (!inlay_update_verify(trust, signed_bytes, size_bytes, &verified)) return false;
    if (!inlay_surface_load_bundle(surface, verified.payload, verified.payload_size)) return false;
    if (out_version) *out_version = verified.version;
    return true;
}

#include <SDL3/SDL.h>
#include <cstdio>
#include <new>
#if !defined(_WIN32)
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// Only the manifest selects a slot. A crash writing an inactive bundle cannot
// expose a partial payload; a crash after Trial and before confirm rolls back.
namespace {
enum StorePhase : uint8_t { Stable, Staged, Trial };
struct StoreState {
    uint64_t current = 0, highest = 0;
    uint8_t slot = 0;
    StorePhase phase = Stable;
    uint8_t pending = 1;
};
constexpr size_t manifest_bytes = 64;
constexpr uint8_t store_magic[7] = {'I','N','L','A','Y','U','P'};
constexpr const char* slot_name[3] = {"inlay-release-a.bundle", "inlay-release-b.bundle", "inlay-release-c.bundle"};
constexpr char manifest_name[] = "inlay-update.state";
constexpr char lock_name[] = "inlay-update.lock";
#if defined(_WIN32)
wchar_t* native_path(const char* path) {
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    wchar_t* w = n > 0 ? static_cast<wchar_t*>(SDL_malloc(size_t(n) * sizeof(wchar_t))) : nullptr;
    if (w) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, n);
    return w;
}
#endif

bool replace_durable(const char* directory, const char* dest, const void* bytes, size_t size) {
    char* temp = nullptr;
    if (SDL_asprintf(&temp, "%s.incomplete", dest) < 0) return false;
#if defined(_WIN32)
    (void)directory;
    wchar_t* src = native_path(temp);
    wchar_t* dst = native_path(dest);
    HANDLE h = src ? CreateFileW(src, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr) : INVALID_HANDLE_VALUE;
    DWORD written = 0;
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, bytes, DWORD(size), &written, nullptr) &&
              written == size && FlushFileBuffers(h);
    if (h != INVALID_HANDLE_VALUE && !CloseHandle(h)) ok = false;
    ok = ok && dst && MoveFileExW(src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    SDL_free(src); SDL_free(dst);
#else
    int file = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    bool ok = file >= 0;
    for (size_t n = 0; ok && n < size;) {
        const ssize_t count = write(file, static_cast<const uint8_t*>(bytes) + n, size - n);
        if (count > 0) n += size_t(count);
        else if (count == 0 || errno != EINTR) ok = false;
    }
    if (ok) ok = fsync(file) == 0;
    if (file >= 0 && close(file) != 0) ok = false;
    ok = ok && rename(temp, dest) == 0;
    if (ok) {
        const int dir = open(directory, O_RDONLY | O_CLOEXEC | O_DIRECTORY);
        ok = dir >= 0 && fsync(dir) == 0;
        if (dir >= 0) close(dir);
    }
#endif
    SDL_free(temp);
    return ok;
}

bool missing_path(const char* path) {
#if defined(_WIN32)
    wchar_t* p = native_path(path);
    if (!p) return false;
    const bool missing = GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES &&
                         GetLastError() == ERROR_FILE_NOT_FOUND;
    SDL_free(p);
    return missing;
#else
    struct stat result;
    return lstat(path, &result) != 0 && errno == ENOENT;
#endif
}
}

namespace inlay_private_io {
bool replace(const char* directory, const char* destination, const void* bytes, size_t size) {
    return replace_durable(directory, destination, bytes, size);
}
bool missing(const char* filename) {
    return missing_path(filename);
}
} // namespace inlay_private_io
struct InlayUpdateStore {
    StoreState state{};
    InlayUpdateTrust trust{};
    char id[inlay_bundle::max_name_bytes]{};
    char *dir = nullptr, *manifest = nullptr, *slots[3] = {};
    void* selected = nullptr;
    bool trial = false, failed = false;
#if defined(_WIN32)
    HANDLE lock = INVALID_HANDLE_VALUE;
#else
    int lock = -1;
#endif
};

namespace {
bool record(InlayUpdateStore& s, const StoreState& state) {
    uint8_t raw[manifest_bytes] = {};
    std::memcpy(raw, store_magic, sizeof store_magic);
    // Keep the original on-disk layout whenever the classic A/B pair suffices.
    // A legacy host must fail closed if the upgrade-only third slot is in use.
    const bool classic = state.slot < 2 && state.pending == 1 - state.slot;
    raw[7] = classic ? 1 : 2;
    if (!classic) raw[10] = state.pending;
    raw[8] = state.slot; raw[9] = state.phase;
    store_le64(raw + 16, state.current); store_le64(raw + 24, state.highest);
    if (!update_digest(raw, 32, raw + 32) || !replace_durable(s.dir, s.manifest, raw, sizeof raw)) {
        s.failed = true; // The OS may already have performed the rename.
        return false;
    }
    s.state = state;
    return true;
}

enum class SlotRead { Verified, Invalid, FileUnavailable, ResourceUnavailable };

// Never discard a candidate for a temporary open/read/allocation failure.
// A fully read, authenticated file with the wrong version is invalid.
SlotRead read_slot(const char* path, const InlayUpdateTrust& trust, uint64_t version,
                   void*& data, InlayVerifiedBundle& value) {
    data = nullptr; value = {};
    SDL_IOStream* io = SDL_IOFromFile(path, "rb");
    if (!io) return SlotRead::FileUnavailable;
    const Sint64 len = SDL_GetIOSize(io);
    constexpr auto limit = inlay_bundle::max_bundle_bytes + inlay_bundle::signature_trailer_bytes;
    const bool valid_size = len > 0 && len <= Sint64(limit);
    if (valid_size) {
        data = SDL_malloc(size_t(len));
        if (!data) { SDL_CloseIO(io); return SlotRead::ResourceUnavailable; }
    }
    const bool complete = data && SDL_ReadIO(io, data, size_t(len)) == size_t(len);
    const bool closed = SDL_CloseIO(io);
    if (!complete || !closed) {
        SDL_free(data); data = nullptr;
        return closed && len >= 0 && !valid_size ? SlotRead::Invalid : SlotRead::FileUnavailable;
    }
    const auto check = verify_release(&trust, data, size_t(len), &value);
    if (check == Verification::Verified && value.version == version)
        return SlotRead::Verified;
    SDL_free(data); data = nullptr; value = {};
    return check == Verification::Unavailable ? SlotRead::ResourceUnavailable : SlotRead::Invalid;
}

bool load_state(InlayUpdateStore& s) {
    SDL_IOStream* io = SDL_IOFromFile(s.manifest, "rb");
    uint8_t raw[manifest_bytes]{}, digest[32]{};
    bool ok = io && SDL_GetIOSize(io) == sizeof raw && SDL_ReadIO(io, raw, sizeof raw) == sizeof raw;
    if (io) ok = SDL_CloseIO(io) && ok;
    if (!ok || std::memcmp(raw, store_magic, sizeof store_magic) || raw[9] > Trial ||
        !update_digest(raw, 32, digest) || !inlay_bundle::sha256_equal_ct(digest, raw + 32)) return false;
    const bool legacy = raw[7] == 1;
    if ((!legacy && raw[7] != 2) || raw[8] >= (legacy ? 2 : 3)) return false;
    const uint8_t pending = legacy ? uint8_t(1 - raw[8]) : raw[10];
    if (pending >= 3 || pending == raw[8]) return false;
    s.state = {load_le64(raw + 16), load_le64(raw + 24), raw[8], StorePhase(raw[9]), pending};
    return s.state.current > 0 && s.state.highest >= s.state.current &&
           (s.state.phase == Stable || s.state.highest > s.state.current);
}

// Never overwrite a file referenced by the current manifest when both slots
// matter. The versioned three-slot representation is also used for native upgrades.
uint8_t spare_slot(const StoreState& state) {
    uint8_t slot = 0;
    while (slot == state.slot || slot == state.pending) ++slot;
    return slot;
}

bool migrate_factory(InlayUpdateStore& s, const void* factory, size_t size) {
    InlayVerifiedBundle fresh{}, prior{};
    if (!inlay_update_verify(&s.trust, factory, size, &fresh)) return false;
    // Authenticate old identity without its obsolete floor for migration ONLY.
    // No byte of the old selection can be returned to the caller or executed.
    auto previous_trust = s.trust; previous_trust.minimum_version = 0;
    void* previous_bytes = nullptr;
    const bool same_app = read_slot(s.slots[s.state.slot], previous_trust, s.state.current,
                                    previous_bytes, prior) == SlotRead::Verified;
    SDL_free(previous_bytes);
    if (!same_app) return false;
    // The usual stable-host upgrade costs only two slots. A staged candidate
    // requires a spare so neither referenced file is overwritten before commit.
    uint8_t spare = s.state.pending;
    if (s.state.phase == Staged) spare = spare_slot(s.state);
    const bool keep_stage = s.state.phase == Staged && s.state.highest > fresh.version;
    StoreState next{fresh.version, fresh.version > s.state.highest ? fresh.version : s.state.highest,
                    spare, keep_stage ? Staged : Stable, keep_stage ? s.state.pending : s.state.slot};
    return replace_durable(s.dir, s.slots[spare], factory, size) && record(s, next);
}
}

extern "C" INLAY_API void inlay_update_store_close(InlayUpdateStore* s) {
    if (!s) return;
#if defined(_WIN32)
    if (s->lock != INVALID_HANDLE_VALUE) CloseHandle(s->lock);
#else
    if (s->lock >= 0) close(s->lock);
#endif
    SDL_free(s->selected); SDL_free(s->dir); SDL_free(s->manifest);
    for (char* slot : s->slots) SDL_free(slot);
    delete s;
}

extern "C" INLAY_API InlayUpdateStore* inlay_update_store_open_ex(const char* dir, const InlayUpdateTrust* trust,
    const void* factory, size_t size, InlayUpdateOpenStatus* status) {
    if (status) *status = INLAY_UPDATE_OPEN_FAILED;
    if (!dir || !*dir || !trust || trust->struct_size < sizeof(*trust) || !trust->application_id.chars ||
        !trust->application_id.length || trust->application_id.length > inlay_bundle::max_name_bytes ||
        std::memchr(trust->application_id.chars, 0, trust->application_id.length)) return nullptr;
    InlayUpdateStore* s = new (std::nothrow) InlayUpdateStore;
    if (!s) return nullptr;
    s->trust = *trust;
    std::memcpy(s->id, trust->application_id.chars, trust->application_id.length);
    s->trust.application_id = {s->id, trust->application_id.length, false};
    s->dir = SDL_strdup(dir);
    char* lock = nullptr;
    bool ok = s->dir && SDL_asprintf(&lock, "%s/%s", dir, lock_name) >= 0 &&
              SDL_asprintf(&s->manifest, "%s/%s", dir, manifest_name) >= 0 &&
              SDL_asprintf(&s->slots[0], "%s/%s", dir, slot_name[0]) >= 0 &&
              SDL_asprintf(&s->slots[1], "%s/%s", dir, slot_name[1]) >= 0 &&
              SDL_asprintf(&s->slots[2], "%s/%s", dir, slot_name[2]) >= 0;
#if defined(_WIN32)
    wchar_t* lp = ok ? native_path(lock) : nullptr;
    if (lp) s->lock = CreateFileW(lp, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    SDL_free(lp);
    ok = s->lock != INVALID_HANDLE_VALUE;
#else
    if (ok) s->lock = open(lock, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    ok = s->lock >= 0 && flock(s->lock, LOCK_EX | LOCK_NB) == 0;
#endif
    SDL_free(lock);
    if (ok) {
        const bool initialize = missing_path(s->manifest);
        if (!initialize) ok = load_state(*s);
        if (ok && (initialize || s->state.current < trust->minimum_version)) {
            if (!factory && !size) {
                if (status) *status = INLAY_UPDATE_OPEN_NEED_FACTORY;
                ok = false;
            } else if (initialize) {
                InlayVerifiedBundle first{};
                ok = inlay_update_verify(&s->trust, factory, size, &first) &&
                     replace_durable(s->dir, s->slots[0], factory, size) &&
                     record(*s, {first.version, first.version, 0, Stable, 1});
            } else ok = migrate_factory(*s, factory, size);
        } else if (ok && s->state.phase == Trial) {
            StoreState fallback = s->state; fallback.phase = Stable;
            ok = record(*s, fallback);
        }
    }
    if (!ok) { inlay_update_store_close(s); return nullptr; }
    if (status) *status = INLAY_UPDATE_OPEN_READY;
    return s;
}

extern "C" INLAY_API InlayUpdateStore* inlay_update_store_open(const char* dir, const InlayUpdateTrust* trust,
                                                               const void* factory, size_t size) {
    return inlay_update_store_open_ex(dir, trust, factory, size, nullptr);
}

extern "C" INLAY_API bool inlay_update_stage(InlayUpdateStore* s, const void* bytes, size_t size) {
    if (!s || s->failed || s->state.phase == Trial) return false;
    InlayVerifiedBundle v{};
    if (!inlay_update_verify(&s->trust, bytes, size, &v) || v.version <= s->state.highest) return false;
    StoreState next = s->state;
    if (next.phase == Staged) {
        // A newer signature permits recovery, not pre-emption of a valid queued
        // trial. Memory pressure or crypto-provider failure says nothing about
        // the old file; keep its place. Never reset the high-water to recover.
        void* previous = nullptr;
        InlayVerifiedBundle discarded{};
        const auto old = read_slot(s->slots[next.pending], s->trust, next.highest, previous, discarded);
        SDL_free(previous);
        if (old != SlotRead::FileUnavailable) return false;
        next.pending = spare_slot(s->state);
    }
    if (!replace_durable(s->dir, s->slots[next.pending], bytes, size)) return false;
    next.phase = Staged; next.highest = v.version;
    return record(*s, next);
}

namespace {
size_t delta_blocks(size_t n) {
    return (n + inlay_bundle::delta_block - 1) / inlay_bundle::delta_block;
}
size_t block_bytes(size_t n, size_t offset) {
    return (n - offset < inlay_bundle::delta_block) ? n - offset : inlay_bundle::delta_block;
}
bool read_fully(InlayUpdateReadFn read, void* user, void* out, size_t n) {
    auto* p = static_cast<uint8_t*>(out);
    while (n) {
        const size_t got = read(user, p, n);
        if (!got || got > n)
            return false;
        p += got;
        n -= got;
    }
    return true;
}
} // namespace
bool inlay_bundle::make_release_delta(const uint8_t* base, size_t base_size, const uint8_t* target,
                                      size_t target_size, void** wire, size_t* size) noexcept {
    if (!wire || !size)
        return false;
    *wire = nullptr;
    *size = 0;
    if (!base || !target || base_size < header_bytes || target_size < header_bytes ||
        base_size > max_bundle_bytes || target_size > max_bundle_bytes)
        return false;
    const size_t count = delta_blocks(target_size), map_size = (count + 7) / 8;
    auto* out = static_cast<uint8_t*>(SDL_calloc(1, delta_prefix + map_size + target_size));
    if (!out)
        return false;
    std::memcpy(out, delta_domain, sizeof delta_domain);
    std::memcpy(out + 8, base + base_size + 16, 8);
    std::memcpy(out + 16, base + base_size + 64, 32);
    std::memcpy(out + 48, target + target_size, signature_trailer_bytes);
    size_t used = delta_prefix + map_size;
    for (size_t i = 0; i < count; ++i) {
        const size_t off = i * delta_block, n = block_bytes(target_size, off);
        if (off <= base_size && n <= base_size - off && !std::memcmp(target + off, base + off, n))
            continue;
        out[delta_prefix + i / 8] |= uint8_t(1u << (i % 8));
        std::memcpy(out + used, target + off, n);
        used += n;
    }
    *wire = out;
    *size = used;
    return true;
}

extern "C" INLAY_API bool inlay_update_stage_delta(InlayUpdateStore* s, size_t wire_size, InlayUpdateReadFn read,
                                                   void* user) {
    using namespace inlay_bundle;
    if (!s || s->failed || s->selected || s->state.phase == Trial || !read || wire_size < delta_prefix + 1 ||
        wire_size > delta_max_wire)
        return false;
    uint8_t hdr[delta_prefix]{};
    if (!read_fully(read, user, hdr, sizeof hdr) || std::memcmp(hdr, delta_domain, sizeof delta_domain) ||
        load_le64(hdr + 8) != s->state.current)
        return false;
    const uint8_t* trailer = hdr + 48;
    const uint64_t target_len = load_le64(trailer + 24);
    if (verify_descriptor(s->trust, trailer, target_len) != Verification::Verified ||
        load_le64(trailer + 16) <= s->state.highest)
        return false;
    // Version, identity, signed target size and signature precede target allocation.
    const size_t n = size_t(target_len), count = delta_blocks(n), map_size = (count + 7) / 8;
    uint8_t map[delta_max_map]{};
    if (wire_size < delta_prefix + map_size || !read_fully(read, user, map, map_size) ||
        (count % 8 && (map[map_size - 1] >> (count % 8))))
        return false;
    size_t expected = delta_prefix + map_size;
    for (size_t i = 0; i < count; ++i)
        if (map[i / 8] & (1u << (i % 8)))
            expected += block_bytes(n, i * delta_block);
    if (expected != wire_size)
        return false;
    void* base = nullptr;
    InlayVerifiedBundle prior{};
    if (read_slot(s->slots[s->state.slot], s->trust, s->state.current, base, prior) != SlotRead::Verified)
        return false;
    const auto* old = static_cast<const uint8_t*>(base);
    bool ok = sha256_equal_ct(hdr + 16, old + prior.payload_size + 64);
    auto* target = ok ? static_cast<uint8_t*>(SDL_malloc(n + signature_trailer_bytes)) : nullptr;
    ok = target != nullptr;
    for (size_t i = 0; ok && i < count; ++i) {
        const size_t off = i * delta_block, bytes = block_bytes(n, off);
        if (map[i / 8] & (1u << (i % 8)))
            ok = read_fully(read, user, target + off, bytes);
        else if (off > prior.payload_size || bytes > prior.payload_size - off)
            ok = false;
        else
            std::memcpy(target + off, old + off, bytes);
    }
    SDL_free(base);
    if (ok) {
        std::memcpy(target + n, trailer, signature_trailer_bytes);
        ok = inlay_update_stage(s, target, n + signature_trailer_bytes);
    }
    SDL_free(target);
    return ok;
}
extern "C" INLAY_API InlayUpdateSelection inlay_update_begin_ex(InlayUpdateStore* s, InlayVerifiedBundle* value) {
    if (!value) return INLAY_UPDATE_SELECTION_FAILED;
    *value = {};
    if (!s || s->failed || s->selected) return INLAY_UPDATE_SELECTION_FAILED;
    auto outcome = INLAY_UPDATE_SELECTION_STABLE;
    if (s->state.phase == Staged) {
        StoreState next = s->state;
        const auto read = read_slot(s->slots[next.pending], s->trust, next.highest, s->selected, *value);
        if (read == SlotRead::Verified) {
            next.phase = Trial;
            if (!record(*s, next)) { *value = {}; return INLAY_UPDATE_SELECTION_FAILED; }
            s->trial = true;
            return INLAY_UPDATE_SELECTION_TRIAL;
        }
        if (read == SlotRead::Invalid) {
            next.phase = Stable;
            if (!record(*s, next)) return INLAY_UPDATE_SELECTION_FAILED;
            outcome = INLAY_UPDATE_SELECTION_REJECTED;
        } else outcome = INLAY_UPDATE_SELECTION_DEFERRED;
    }
    return read_slot(s->slots[s->state.slot], s->trust, s->state.current, s->selected, *value)
              == SlotRead::Verified ? outcome : INLAY_UPDATE_SELECTION_FAILED;
}

extern "C" INLAY_API bool inlay_update_begin(InlayUpdateStore* s, InlayVerifiedBundle* value) {
    return inlay_update_begin_ex(s, value) != INLAY_UPDATE_SELECTION_FAILED;
}

extern "C" INLAY_API bool inlay_update_confirm(InlayUpdateStore* s) {
    if (!s || s->failed || !s->selected) return false;
    if (!s->trial) return true;
    StoreState next = s->state;
    next.slot = s->state.pending; next.pending = s->state.slot; next.current = next.highest; next.phase = Stable;
    if (!record(*s, next)) return false;
    s->trial = false;
    return true;
}

