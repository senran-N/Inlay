#pragma once
#include <cstddef>

// Internal compiler contract shared by inlay-dev and the native TSX runtime.
bool inlay_utility_supported(const char* token, std::size_t length) noexcept;

struct InlayContrast { float ratio, minimum; };
InlayContrast inlay_design_contrast(const char* cls, std::size_t length, const char* fg, std::size_t fg_len,
                                    const char* bg, std::size_t bg_len, bool dark) noexcept;
