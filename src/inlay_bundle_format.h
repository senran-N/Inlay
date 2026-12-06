#pragma once
#include <stddef.h>
#include <stdint.h>

namespace inlay_bundle {
inline constexpr uint32_t version = 1u;
inline constexpr uint32_t pretranspiled = 1u;
inline constexpr uint32_t max_modules = 257u;
inline constexpr uint32_t max_name_bytes = 127u;
inline constexpr uint32_t max_source_bytes = 4u * 1024u * 1024u;
inline constexpr size_t max_bundle_bytes = 64u * 1024u * 1024u;
inline constexpr size_t header_bytes = 20u;
inline constexpr size_t record_bytes = 12u;
}
