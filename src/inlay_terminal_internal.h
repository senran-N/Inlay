#pragma once
#include <inlay/inlay_terminal_c.h>
#include <SDL3/SDL.h>

struct InlayTerminalPty;

namespace inlay_term {

bool pty_is_supported() noexcept;
InlayTerminalPty* pty_spawn(const InlayTerminalSpawnDesc* desc, uint32_t cols, uint32_t rows) noexcept;
void pty_destroy(InlayTerminalPty* pty) noexcept;
void pty_terminate(InlayTerminalPty* pty) noexcept;
bool pty_resize(InlayTerminalPty* pty, uint32_t cols, uint32_t rows) noexcept;
bool pty_write(InlayTerminalPty* pty, const char* data, size_t len) noexcept;
/* Non-blocking read into out_buf (up to cap bytes). Returns bytes read.
   Sets *out_eof = true once the child has exited and the output pipe is drained. */
size_t pty_read_nonblocking(InlayTerminalPty* pty, char* out_buf, size_t cap, bool* out_eof) noexcept;
bool pty_is_running(const InlayTerminalPty* pty) noexcept;
bool pty_has_exited(const InlayTerminalPty* pty, int32_t* out_exit_code) noexcept;

} // namespace inlay_term
