#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

namespace {
bool invoke(const char* const* args, bool expect_success) {
    SDL_Process* child = SDL_CreateProcess(args, false);
    int code = -1;
    bool ok = child && SDL_WaitProcess(child, true, &code);
    if (child) SDL_DestroyProcess(child);
    if (!ok || code != (expect_success ? 0 : 1)) {
        std::fprintf(stderr, "%s returned %d (%s)\n", args[0], code, SDL_GetError());
        return false;
    }
    return true;
}
bool write_text(const char* file, const char* text) {
    return SDL_SaveFile(file, text, std::strlen(text));
}
}

int main(int argc, char** argv) {
    if (argc != 3) return 1;
#if defined(_WIN32)
    const char* target = "windows";
    const char* app = "dist/Release Sample";
    const char* run = "relocated/App.exe";
    const char* bundle = "relocated/app.inlaybundle";
#elif defined(__APPLE__)
    const char* target = "macos";
    const char* app = "dist/Release Sample.app";
    const char* run = "relocated.app/Contents/MacOS/App";
    const char* bundle = "relocated.app/Contents/Resources/app.inlaybundle";
#else
    const char* target = "linux";
    const char* app = "dist/Release Sample.AppDir";
    const char* run = "relocated/AppRun";
    const char* bundle = "relocated/usr/bin/app.inlaybundle";
#endif
    const char* moved = !std::strcmp(target, "macos") ? "relocated.app" : "relocated";
    char* scratch = nullptr;
    if (SDL_asprintf(&scratch, "%s/package-check-%llu", argv[2],
                     static_cast<unsigned long long>(SDL_GetPerformanceCounter())) < 0) return 1;
    bool ok = SDL_CreateDirectory(scratch);
#ifdef _WIN32
    wchar_t* native = reinterpret_cast<wchar_t*>(SDL_iconv_string("UTF-16LE", "UTF-8", scratch, std::strlen(scratch) + 1));
    ok = ok && native && _wchdir(native) == 0;
    SDL_free(native);
#else
    ok = ok && chdir(scratch) == 0;
#endif
    SDL_free(scratch);
    const char* make[] = {argv[1], "package", "Release Sample", "--target", target, "--out", "dist", nullptr};
    const char* foreign[] = {argv[1], "package", "Release Sample", "--target", "unsupported", "--out", "dist", nullptr};
    const char* render[] = {run, "--headless", "result.png", nullptr};
    const char* framed[] = {run, "--headless", "framed.png", "--borderless", nullptr};
    ok = ok && SDL_CreateDirectory("Release Sample") && invoke(make, false) &&
#ifdef INLAY_PACKAGE_VIDEO
         SDL_CopyFile(INLAY_PACKAGE_VIDEO, "Release Sample/clip.mp4") &&
         write_text("Release Sample/inlay.release.json", "[\"clip.mp4\"]") &&
#endif
         write_text("Release Sample/app.tsx",
                    "export function render(){ if(typeof fetch!=='undefined')throw Error('unexpected network access');"
                    "return <Box cls=\"w-full h-full bg-[#802040] lg:bg-[#208040]\">"
#ifdef INLAY_PACKAGE_VIDEO
                    "<Video src=\"./clip.mp4\" muted width={160} height={90}/>"
#endif
                    "<Text>Packaged application</Text></Box>; }") &&
         write_text("Release Sample/inlay.json","{\"bundler\":false}") && invoke(make, false) &&
         write_text("Release Sample/inlay.json","{\"bundler\":\"builtin\",\"privateDev\":\"development-only-marker\",\"permissions\":{\"net\":[]}}") &&
         invoke(foreign, false) && SDL_CreateDirectory(app) && invoke(make, false) && SDL_RemovePath(app) && invoke(make, true) &&
         invoke(make, true) && write_text("Release Sample/inlay.json","{") && invoke(make, false) &&
         SDL_RenamePath("Release Sample", "source-offline") && SDL_RenamePath(app, moved) && invoke(render, true);
    SDL_Surface* image = ok ? SDL_LoadPNG("result.png") : nullptr;
    Uint8 r = 0, g = 0, b = 0, a = 0;
    // A capture is the first rendered frame. The wide rule must already be active,
    // and the integrated title bar must reserve space only when requested.
    const auto green = [&](int y) {
        return image && SDL_ReadSurfacePixel(image, image->w / 2, y, &r, &g, &b, &a) &&
               g > r + 20 && g > b + 20;
    };
    ok = ok && green(8) && green(image->h - 30);
#ifdef INLAY_PACKAGE_VIDEO
    // The source folder is offline. Only the bundled video can supply the red frame.
    ok = ok && SDL_ReadSurfacePixel(image, 80, 45, &r, &g, &b, &a) && r > 190 && g < 80 && b < 80;
#endif
    SDL_DestroySurface(image);
    image = ok && invoke(framed, true) ? SDL_LoadPNG("framed.png") : nullptr;
    ok = ok && image && !green(8) && green(image->h - 30);
    SDL_DestroySurface(image);

    size_t bytes = 0;
    auto* data = ok ? static_cast<Uint8*>(SDL_LoadFile(bundle, &bytes)) : nullptr;
    constexpr char private_field[] = "development-only-marker";
    for (size_t i = 0; ok && data && i + sizeof(private_field) - 1 <= bytes; ++i)
        ok = std::memcmp(data + i, private_field, sizeof(private_field) - 1) != 0;
    if (data && bytes) data[bytes - 1] ^= 1u;
    ok = ok && data && bytes && SDL_SaveFile(bundle, data, bytes) && invoke(render, false);
    SDL_free(data);
    ok = ok && SDL_RenamePath("source-offline", "Release Sample") &&
         write_text("Release Sample/inlay.json", "{\"permissions\":{\"net\":[\"https://example.org\"]},\"privateDev\":\"development-only-marker\"}");
#ifdef INLAY_ENABLE_NET
    ok = ok && write_text("Release Sample/app.tsx", "export function render(){if(typeof fetch!=='function')throw Error('network absent');return <Text>Ready</Text>;}") &&
         invoke(make, true);
    char* policy = nullptr;
    const char* resources = !std::strcmp(target, "macos") ? "Contents/Resources/" : !std::strcmp(target, "linux") ? "usr/bin/" : "";
    SDL_asprintf(&policy, "%s/%sapp.permissions", app, resources);
    char* config = policy ? static_cast<char*>(SDL_LoadFile(policy, nullptr)) : nullptr;
    ok = ok && config && !std::strcmp(config, "{\"permissions\":{\"net\":[\"https://example.org\"]}}");
    SDL_free(config);
    SDL_free(policy);
    char* binary = nullptr;
    const char* entrypoint = !std::strcmp(target, "macos") ? "Contents/MacOS/App" : !std::strcmp(target, "linux") ? "AppRun" : "App.exe";
    SDL_asprintf(&binary, "%s/%s", app, entrypoint);
    const char* authorized[] = {binary, "--headless", "authorized.png", nullptr};
    ok = ok && binary && invoke(authorized, true);
    SDL_free(binary);
#else
    ok = ok && invoke(make, false);
#endif
    if (!ok) std::fprintf(stderr, "Release package check failed: %s (RGB %u %u %u)\n", SDL_GetError(), r, g, b);
    return ok ? 0 : 1;
}
