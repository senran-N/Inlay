#pragma once
#include <SDL3/SDL.h>
#include <cstdio>

// SDL checks its hint before Etch's per-device property. Only an explicit CLI
// selection should override an inherited hint; do not change the environment.
inline bool inlay_select_cli_renderer(const char* renderer) noexcept {
    if (!renderer || !*renderer) return true;
    if (!SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, renderer, SDL_HINT_OVERRIDE)) {
        std::fprintf(stderr, "Cannot select --renderer %s: %s\n", renderer, SDL_GetError());
        return false;
    }
    const char* inherited = SDL_getenv(SDL_HINT_GPU_DRIVER);
    if (inherited && *inherited && SDL_strcasecmp(inherited, renderer) != 0)
        std::fprintf(stderr, "--renderer %s overrides SDL_GPU_DRIVER=%s for this run\n", renderer, inherited);
    return true;
}
