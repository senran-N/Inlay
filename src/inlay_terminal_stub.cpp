#include "inlay_terminal_internal.h"

namespace inlay_term {

bool pty_is_supported() noexcept { return false; }
InlayTerminalPty* pty_spawn(const InlayTerminalSpawnDesc*, uint32_t, uint32_t) noexcept { return nullptr; }
void pty_destroy(InlayTerminalPty*) noexcept {}
void pty_terminate(InlayTerminalPty*) noexcept {}
bool pty_resize(InlayTerminalPty*, uint32_t, uint32_t) noexcept { return false; }
bool pty_write(InlayTerminalPty*, const char*, size_t) noexcept { return false; }
size_t pty_read_nonblocking(InlayTerminalPty*, char*, size_t, bool* out_eof) noexcept {
    if (out_eof) *out_eof = true;
    return 0u;
}
bool pty_is_running(const InlayTerminalPty*) noexcept { return false; }
bool pty_has_exited(const InlayTerminalPty*, int32_t*) noexcept { return false; }

} // namespace inlay_term
