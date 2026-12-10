#include <SDL3/SDL.h>
#include <inlay/inlay_updater_c.h>
#include "../src/inlay_bundle_format.h"
#include "../third_party/monocypher/monocypher-ed25519.h"
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

bool dev_write_release_bundle(const char* entry, const char* output, const char* permissions) noexcept;

namespace {
bool provision_release(const char* binary, const char* bundle, const char* app_id,
                       uint64_t version, const char* key_file) noexcept;
#if defined(_WIN32)
constexpr char target[] = "windows", suffix[] = "", template_suffix[] = "", assets[] = "", launcher[] = "App.exe";
#elif defined(__APPLE__)
constexpr char target[] = "macos", suffix[] = ".app", template_suffix[] = "/App.app", assets[] = "Contents/Resources/", launcher[] = "Contents/MacOS/App";
#else
constexpr char target[] = "linux", suffix[] = ".AppDir", template_suffix[] = "", assets[] = "usr/bin/", launcher[] = "AppRun";
#endif

char* path(const char* dir, const char* file) {
    char* result = nullptr;
    SDL_asprintf(&result, "%s/%s", dir, file);
    return result;
}

bool regular(const char* filename) {
    SDL_PathInfo info{};
    return SDL_GetPathInfo(filename, &info) && info.type == SDL_PATHTYPE_FILE;
}

#ifdef _WIN32
wchar_t* wide(const char* utf8) {
    return reinterpret_cast<wchar_t*>(SDL_iconv_string("UTF-16LE", "UTF-8", utf8, std::strlen(utf8) + 1));
}
bool directory_link(const char* dir) {
    wchar_t* native = wide(dir);
    DWORD flags = native ? GetFileAttributesW(native) : INVALID_FILE_ATTRIBUTES;
    SDL_free(native);
    return flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}
#else
bool directory_link(const char* dir) {
    struct stat s{};
    return lstat(dir, &s) == 0 && S_ISLNK(s.st_mode);
}

bool command(const char* const* args) {
    SDL_Process* p = SDL_CreateProcess(args, false);
    int status = -1;
    const bool ok = p && SDL_WaitProcess(p, true, &status) && status == 0;
    if (p) SDL_DestroyProcess(p);
    return ok;
}
#endif

bool remove_tree(const char* dir) {
    SDL_PathInfo info{};
    if (!directory_link(dir) && SDL_GetPathInfo(dir, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        const bool ok = SDL_EnumerateDirectory(dir, [](void*, const char* parent, const char* leaf) {
            char* item = path(parent, leaf);
            const bool removed = item && remove_tree(item);
            SDL_free(item);
            return removed ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
        }, nullptr);
        if (!ok) return false;
    }
    return SDL_RemovePath(dir);
}

bool copy_template(const char* src, const char* dst) {
#ifdef _WIN32
    return SDL_EnumerateDirectory(src, [](void* to, const char* parent, const char* leaf) {
        char* source = path(parent, leaf);
        char* dest = path(static_cast<const char*>(to), leaf);
        SDL_PathInfo info{};
        bool ok = source && dest && SDL_GetPathInfo(source, &info);
        if (ok) {
            ok = info.type == SDL_PATHTYPE_DIRECTORY ? SDL_CreateDirectory(dest) && copy_template(source, dest)
                                                      : SDL_CopyFile(source, dest);
        }
        SDL_free(source);
        SDL_free(dest);
        return ok ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
    }, const_cast<char*>(dst));
#else
    char* contents = path(src, ".");
    const char* args[] = {"/bin/cp", "-Rp", contents, dst, nullptr};
    const bool ok = contents && command(args);
    SDL_free(contents);
    return ok;
#endif
}

bool managed(const char* dir) {
    char* marker = nullptr;
    if (directory_link(dir) || SDL_asprintf(&marker, "%s/%sinlay.package", dir, assets) < 0) return false;
    size_t bytes = 0;
    void* contents = SDL_LoadFile(marker, &bytes);
    constexpr char id[] = "Inlay desktop package\n";
    const bool matches = contents && bytes == sizeof(id) - 1 && !std::memcmp(contents, id, bytes);
    SDL_free(contents);
    SDL_free(marker);
    return matches;
}

bool rename_dir(const char* src, const char* dst) noexcept {
#ifdef _WIN32
    wchar_t* wsrc = wide(src);
    wchar_t* wdst = wide(dst);
    bool moved = false;
    if (wsrc && wdst) {
        for (int attempt = 0; attempt < 25; ++attempt) {
            if (MoveFileExW(wsrc, wdst, 0)) {
                moved = true;
                break;
            }
            const DWORD err = GetLastError();
            if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION) break;
            SDL_Delay(20);
        }
    }
    SDL_free(wsrc);
    SDL_free(wdst);
    if (moved) return true;
#endif
    return SDL_RenamePath(src, dst);
}

// The previous directory is retained until the complete replacement has its final name.
bool publish(const char* out, const char* dest, const char* stage) {
    char* previous = nullptr;
    if (SDL_asprintf(&previous, "%s.inlay-previous", dest) < 0) return false;
#ifdef _WIN32
    (void)out;
    char* lock_file = nullptr;
    SDL_asprintf(&lock_file, "%s.inlay-lock", dest);
    wchar_t* native = lock_file ? wide(lock_file) : nullptr;
    HANDLE lock = native ? CreateFileW(native, GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                      FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr) : INVALID_HANDLE_VALUE;
    SDL_free(native);
    SDL_free(lock_file);
    bool ok = lock != INVALID_HANDLE_VALUE;
#else
    const int lock = open(out, O_RDONLY | O_DIRECTORY);
    bool ok = lock >= 0 && flock(lock, LOCK_EX) == 0;
#endif
    bool exists = SDL_GetPathInfo(dest, nullptr) || directory_link(dest);
    if (ok && (SDL_GetPathInfo(previous, nullptr) || directory_link(previous))) {
        ok = managed(previous) && (exists ? managed(dest) && remove_tree(previous) : rename_dir(previous, dest));
        if (ok) exists = true;
    }
    if (ok && exists) {
        if (!managed(dest)) ok = SDL_SetError("Output already contains an unmanaged package directory: %s", dest);
        else ok = rename_dir(dest, previous);
    }
    if (ok) {
        ok = rename_dir(stage, dest);
        if (!ok && exists) (void)rename_dir(previous, dest);
        if (ok && exists && !remove_tree(previous))
            std::fprintf(stderr, "inlay-dev: previous package remains at %s\n", previous);
    }
#ifdef _WIN32
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
#else
    if (lock >= 0) close(lock);
#endif
    SDL_free(previous);
    return ok;
}
}

int cmd_package(int argc, char** argv) noexcept {
    const char* key_file = nullptr;
    const char* identity = nullptr;
    uint64_t release_version = 1;
    const char *entry = nullptr, *out = nullptr, *requested = target;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--target") == 0 && i + 1 < argc) requested = argv[++i];
        else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
        else if (std::strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_file = argv[++i];
        else if (std::strcmp(argv[i], "--app-id") == 0 && i + 1 < argc) identity = argv[++i];
        else if (std::strcmp(argv[i], "--version") == 0 && i + 1 < argc) {
            const char* text = argv[++i];
            errno = 0;
            if (!*text || std::strspn(text, "0123456789") != std::strlen(text)) return 2;
            release_version = std::strtoull(text, nullptr, 10);
            if (!release_version || errno == ERANGE) return 2;
        }
        else if (argv[i][0] != '-' && !entry) entry = argv[i];
        else {
            std::fprintf(stderr, "inlay-dev package: unexpected argument %s\n", argv[i]);
            return 1;
        }
    }
    SDL_PathInfo project{};
    if (!entry || !out || !*out || !SDL_GetPathInfo(entry, &project) || project.type != SDL_PATHTYPE_DIRECTORY) {
        std::fprintf(stderr, "usage: inlay-dev package <project-directory> --target windows|macos|linux --out <directory>\n");
        return 1;
    }
    if (std::strcmp(requested, target)) {
        std::fprintf(stderr, "inlay-dev package: target '%s' requires its native SDK; this SDK targets %s\n", requested, target);
        return 1;
    }

    const char* base = SDL_GetBasePath();
    char* unavailable = nullptr;
    if (!base || SDL_asprintf(&unavailable, "%sinlay-runtime/%s/package-unavailable.txt", base, target) < 0)
        return 1;
    if (regular(unavailable)) {
        char* reason = static_cast<char*>(SDL_LoadFile(unavailable, nullptr));
        std::fprintf(stderr, "inlay-dev package: %s", reason ? reason : "Could not read the runtime notice diagnostic.\n");
        SDL_free(reason);
        SDL_free(unavailable);
        return 1;
    }
    SDL_free(unavailable);
    const char* end = entry + std::strlen(entry);
    while (end > entry && (end[-1] == '/' || end[-1] == '\\')) --end;
    const char* leaf = end;
    while (leaf > entry && leaf[-1] != '/' && leaf[-1] != '\\') --leaf;
    char* name = SDL_strndup(leaf, size_t(end - leaf));
    char *dest = nullptr, *stage = nullptr, *shell = nullptr, *bundle = nullptr, *label = nullptr, *marker = nullptr,
         *permissions = nullptr, *payload_dir = nullptr;
    const char* app = name && *name && std::strcmp(name, ".") && std::strcmp(name, "..") ? name : "App";
    bool ok = SDL_CreateDirectory(out) && SDL_asprintf(&dest, "%s/%s%s", out, app, suffix) >= 0 &&
              SDL_asprintf(&stage, "%s/.inlay-%s-%llu-%u%s", out, app,
                           static_cast<unsigned long long>(SDL_GetPerformanceCounter()),
#ifdef _WIN32
                           unsigned(GetCurrentProcessId()),
#else
                           unsigned(getpid()),
#endif
                           suffix) >= 0 &&
              SDL_asprintf(&shell, "%sinlay-runtime/%s%s", base, target, template_suffix) >= 0 &&
              SDL_asprintf(&payload_dir, "%s/%s", stage, assets) >= 0 &&
              SDL_asprintf(&bundle, "%s/%sapp.inlaybundle", stage, assets) >= 0 &&
              SDL_asprintf(&permissions, "%s/%sapp.permissions", stage, assets) >= 0 &&
              SDL_asprintf(&label, "%s/%sapp.name", stage, assets) >= 0 &&
              SDL_asprintf(&marker, "%s/%sinlay.package", stage, assets) >= 0;
    bool created = false;
    if (ok) {
#ifdef _WIN32
        wchar_t* native = wide(stage);
        created = native && CreateDirectoryW(native, nullptr);
        SDL_free(native);
#else
        created = mkdir(stage, 0755) == 0;
#endif
        ok = created && SDL_CreateDirectory(payload_dir) && dev_write_release_bundle(entry, bundle, permissions) &&
             copy_template(shell, stage);
    }
    if (ok) {
#if defined(__APPLE__) || defined(_WIN32)
        char* binary = path(stage, launcher);
#else
        char* binary = path(stage, "usr/bin/App");
#endif
        ok = binary && regular(binary) && provision_release(binary, bundle, identity ? identity : app, release_version, key_file);
        SDL_free(binary);
        if (!ok) SDL_SetError("Cannot sign the staged application or provision its native release host");
    }
    constexpr char id[] = "Inlay desktop package\n";
    if (ok) ok = SDL_SaveFile(label, app, std::strlen(app)) &&
                 SDL_SaveFile(marker, id, sizeof(id) - 1);
#ifdef __APPLE__
    if (ok) {
        char identifier[48];
        SDL_snprintf(identifier, sizeof(identifier), "org.inlay.app.%08x", unsigned(SDL_crc32(0, app, std::strlen(app))));
        char* plist = path(stage, "Contents/Info.plist");
        const char* set_id[] = {"/usr/bin/plutil", "-replace", "CFBundleIdentifier", "-string", identifier, "--", plist, nullptr};
        const char* set_name[] = {"/usr/bin/plutil", "-insert", "CFBundleName", "-string", app, "--", plist, nullptr};
        const char* sign[] = {"/usr/bin/codesign", "--force", "--deep", "--sign", "-", stage, nullptr};
        ok = plist && command(set_id) && command(set_name) && command(sign);
        SDL_free(plist);
    }
#endif
    if (ok) ok = publish(out, dest, stage);
    if (ok) std::printf("Packaged %s application: %s/%s\n", target, dest, launcher);
    else {
        std::fprintf(stderr, "inlay-dev package failed: %s\n", SDL_GetError());
        if (created) (void)remove_tree(stage);
    }
    SDL_free(payload_dir); SDL_free(permissions); SDL_free(marker); SDL_free(label); SDL_free(bundle); SDL_free(shell);
    SDL_free(stage); SDL_free(dest); SDL_free(name);
    return ok ? 0 : 1;
}

namespace {
bool fresh_signing_seed(uint8_t seed[32]) noexcept {
#ifdef _WIN32
    return BCryptGenRandom(nullptr, seed, 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    SDL_IOStream* entropy = SDL_IOFromFile("/dev/urandom", "rb");
    if (!entropy) return false;
    const bool ok = SDL_ReadIO(entropy, seed, 32) == 32;
    return SDL_CloseIO(entropy) && ok;
#endif
}

bool write_new_seed(const char* name, const uint8_t seed[32]) noexcept {
#ifdef _WIN32
    wchar_t* native = wide(name);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!native || !ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;FA;;;OW)(A;;FA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr)) {
        SDL_free(native);
        return false;
    }
    SECURITY_ATTRIBUTES attributes = {sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    HANDLE file = CreateFileW(native, GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    bool ok = false;
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        ok = WriteFile(file, seed, 32, &written, nullptr) && written == 32 && FlushFileBuffers(file);
        ok = CloseHandle(file) && ok;
        if (!ok) DeleteFileW(native);
    }
    SDL_free(native);
    return ok;
#else
    int fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < 32) {
        const ssize_t n = write(fd, seed + done, 32 - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += size_t(n);
    }
    bool ok = done == 32 && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    if (!ok) unlink(name);
    return ok;
#endif
}

bool read_signing_seed(const char* name, uint8_t seed[32]) noexcept {
    SDL_IOStream* file = SDL_IOFromFile(name, "rb");
    if (!file) return false;
    const bool ok = SDL_GetIOSize(file) == 32 && SDL_ReadIO(file, seed, 32) == 32;
    return SDL_CloseIO(file) && ok;
}

bool signed_release_file(const char* input, const char* output, const char* application_id, uint64_t version,
                         const uint8_t secret[64], const char* delta_from = nullptr,
                         const uint8_t* public_key = nullptr) noexcept {
    using namespace inlay_bundle;
    SDL_IOStream* file = SDL_IOFromFile(input, "rb");
    if (!file) return false;
    const Sint64 length = SDL_GetIOSize(file);
    auto* bytes = length >= Sint64(header_bytes) && length <= Sint64(max_bundle_bytes)
        ? static_cast<uint8_t*>(SDL_malloc(size_t(length) + signature_trailer_bytes)) : nullptr;
    bool ok = bytes && SDL_ReadIO(file, bytes, size_t(length)) == size_t(length);
    ok = SDL_CloseIO(file) && ok;
    if (ok) {
        uint8_t digest[32];
        compute_bundle_digest(bytes, size_t(length), digest);
        ok = sha256_equal_ct(digest, bytes + digest_offset) &&
             sign_release(bytes, size_t(length), application_id, std::strlen(application_id),
                          version, secret, bytes + length);
    }
    size_t output_size = bytes ? size_t(length) + signature_trailer_bytes : 0;
    if (ok && delta_from) {
        InlayUpdateTrust trust{};
        trust.struct_size = sizeof(trust);
        std::memcpy(trust.public_key, public_key, 32);
        trust.application_id = {application_id, uint32_t(std::strlen(application_id)), false};
        SDL_IOStream* src = SDL_IOFromFile(delta_from, "rb");
        const Sint64 n = src ? SDL_GetIOSize(src) : 0;
        auto* base = n >= Sint64(header_bytes + signature_trailer_bytes) &&
                             n <= Sint64(max_bundle_bytes + signature_trailer_bytes)
                         ? static_cast<uint8_t*>(SDL_malloc(size_t(n)))
                         : nullptr;
        ok = base && SDL_ReadIO(src, base, size_t(n)) == size_t(n);
        if (src)
            ok = SDL_CloseIO(src) && ok;
        InlayVerifiedBundle prior{};
        void* wire = nullptr;
        size_t wire_size = 0;
        ok = ok && inlay_update_verify(&trust, base, size_t(n), &prior) && prior.version < version &&
             make_release_delta(base, prior.payload_size, bytes, size_t(length), &wire, &wire_size);
        SDL_free(base);
        SDL_free(bytes);
        bytes = static_cast<uint8_t*>(wire);
        output_size = wire_size;
    }
    if (ok) {
        // A private, exclusively created staging directory keeps concurrent sign
        // commands from sharing temporary bytes or truncating the output file.
        char* stage = nullptr;
        SDL_asprintf(&stage, "%s.sign-%llu-%u", output, static_cast<unsigned long long>(SDL_GetPerformanceCounter()),
#ifdef _WIN32
                     unsigned(GetCurrentProcessId()));
        wchar_t* native = stage ? wide(stage) : nullptr;
        ok = native && CreateDirectoryW(native, nullptr);
        SDL_free(native);
#else
                     unsigned(getpid()));
        ok = stage && mkdir(stage, 0700) == 0;
#endif
        if (ok) {
            char* temp = path(stage, "signed");
            ok = temp && SDL_SaveFile(temp, bytes, output_size) && SDL_RenamePath(temp, output);
            if (temp) SDL_RemovePath(temp);
            SDL_free(temp);
            SDL_RemovePath(stage);
        }
        SDL_free(stage);
    }
    SDL_free(bytes);
    return ok;
}
}

namespace {
bool provision_release(const char* binary, const char* bundle, const char* app_id,
                       uint64_t version, const char* key_file) noexcept {
    using namespace inlay_bundle;
    const size_t id_length = std::strlen(app_id);
    if (!id_length || id_length > max_name_bytes) return false;
    uint8_t seed[32] = {}, secret[64] = {};
    ReleaseIdentity identity;
    bool ok = key_file ? read_signing_seed(key_file, seed) : fresh_signing_seed(seed);
    if (ok) {
        crypto_ed25519_key_pair(secret, identity.public_key, seed);
        ok = signed_release_file(bundle, bundle, app_id, version, secret);
    }
    crypto_wipe(secret, sizeof secret);
    crypto_wipe(seed, sizeof seed);
    if (!ok) return false;
    std::memcpy(identity.application_id, app_id, id_length);
    identity.id_size = static_cast<uint8_t>(id_length);
    for (unsigned i = 0; i < 8; ++i) identity.version_le[i] = uint8_t(version >> (8u * i));
    size_t size = 0;
    auto* bytes = static_cast<uint8_t*>(SDL_LoadFile(binary, &size));
    if (!bytes) return false;
    const ReleaseIdentity blank;
    unsigned slots = 0;
    // Universal binaries contain one compiled identity per architecture.
    for (size_t i = 0; i + sizeof(blank) <= size; ++i) {
        if (bytes[i] == uint8_t(blank.marker[0]) && !std::memcmp(bytes + i, &blank, sizeof(blank))) {
            std::memcpy(bytes + i, &identity, sizeof(identity));
            ++slots;
            i += sizeof(identity) - 1;
        }
    }
    ok = slots && SDL_SaveFile(binary, bytes, size);
    SDL_free(bytes);
    return ok;
}
}

int cmd_signed_bundle(int argc, char** argv) noexcept {
    uint8_t seed[32] = {}, public_key[32], secret[64] = {};
    if (std::strcmp(argv[1], "keygen") == 0) {
        if (argc != 3) { std::fputs("usage: inlay-dev keygen <new-private-key-file>\n", stderr); return 2; }
        const bool ok = fresh_signing_seed(seed) && write_new_seed(argv[2], seed);
        if (ok) {
            crypto_ed25519_key_pair(secret, public_key, seed);
            for (uint8_t byte : public_key) std::printf("%02x", unsigned(byte));
            std::putchar('\n');
        } else std::fputs("Could not create a new private signing key.\n", stderr);
        crypto_wipe(seed, sizeof seed);
        crypto_wipe(secret, sizeof secret);
        return ok ? 0 : 1;
    }
    const char* key = nullptr;
    const char* app_id = nullptr;
    const char *output = nullptr, *delta_from = nullptr;
    uint64_t version = 0;
    for (int i = 3; i + 1 < argc; i += 2) {
        const char* arg = argv[i + 1];
        if (std::strcmp(argv[i], "--key") == 0) key = arg;
        else if (std::strcmp(argv[i], "--app-id") == 0) app_id = arg;
        else if (std::strcmp(argv[i], "--out") == 0) output = arg;
        else if (std::strcmp(argv[i], "--delta-from") == 0 && !delta_from)
            delta_from = arg;
        else if (std::strcmp(argv[i], "--version") == 0) {
            if (!*arg || std::strspn(arg, "0123456789") != std::strlen(arg)) return 2;
            errno = 0;
            version = std::strtoull(arg, nullptr, 10);
            if (errno == ERANGE) return 2;
        } else return 2;
    }
    if (argc != (delta_from ? 13 : 11) || !key || !app_id || !output || !version) {
        std::fputs("usage: inlay-dev sign <bundle> --key <private-key> --app-id <id> --version <number> --out "
                   "<output> [--delta-from <signed-base>]\n",
                   stderr);
        return 2;
    }
    bool ok = read_signing_seed(key, seed);
    if (ok) {
        crypto_ed25519_key_pair(secret, public_key, seed);
        ok = signed_release_file(argv[2], output, app_id, version, secret, delta_from, public_key);
    }
    crypto_wipe(seed, sizeof seed);
    crypto_wipe(secret, sizeof secret);
    if (!ok) std::fputs("Could not sign the application bundle.\n", stderr);
    return ok ? 0 : 1;
}
