#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

bool dev_write_release_bundle(const char* entry, const char* output, const char* permissions) noexcept;

namespace {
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
    const char *entry = nullptr, *out = nullptr, *requested = target;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--target") == 0 && i + 1 < argc) requested = argv[++i];
        else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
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
        char* binary = path(stage, launcher);
        ok = binary && regular(binary);
        SDL_free(binary);
        if (!ok) SDL_SetError("Native release host is missing from %s", shell);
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
