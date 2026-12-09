#pragma once
#include <cstddef>
#include <cstdint>

// Probe/record use canonical project-relative paths; the writer owns inventory and file limits.
struct InlayReleaseInputs {
    void* owner;
    bool (*exists)(void*, const char*);
    bool (*read)(void*, const char*, char**, size_t*);
    uint32_t (*record)(void*, const char*); // record kind or UINT32_MAX
};
bool inlay_collect_release(const char* entry, const InlayReleaseInputs&) noexcept;
