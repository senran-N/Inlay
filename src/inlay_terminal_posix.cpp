#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include "inlay_terminal_internal.h"
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

struct InlayTerminalPty {
    int master_fd;
    pid_t child_pid;
    bool child_exited;
    int32_t exit_code;
};

namespace {

char* dup_etch_str(EtchStr s) noexcept {
    if (!s.chars || s.length == 0u) return nullptr;
    auto* out = static_cast<char*>(SDL_malloc(size_t(s.length) + 1u));
    if (!out) return nullptr;
    std::memcpy(out, s.chars, s.length);
    out[s.length] = '\0';
    return out;
}

void check_child_exit(InlayTerminalPty* pty) noexcept {
    if (!pty || pty->child_exited || pty->child_pid <= 0) return;
    int status = 0;
    const pid_t r = waitpid(pty->child_pid, &status, WNOHANG);
    if (r == pty->child_pid) {
        pty->child_exited = true;
        if (WIFEXITED(status)) pty->exit_code = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) pty->exit_code = 128 + WTERMSIG(status);
        else pty->exit_code = 1;
    }
}

} // namespace

namespace inlay_term {

bool pty_is_supported() noexcept {
    return true;
}

InlayTerminalPty* pty_spawn(const InlayTerminalSpawnDesc* desc, uint32_t cols, uint32_t rows) noexcept {
    const int master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0) return nullptr;
    if (grantpt(master_fd) != 0 || unlockpt(master_fd) != 0) {
        close(master_fd);
        return nullptr;
    }
    const char* slave_name_raw = ptsname(master_fd);
    if (!slave_name_raw) {
        close(master_fd);
        return nullptr;
    }
    char slave_path[256] = {};
    const size_t slen = std::strlen(slave_name_raw);
    if (slen == 0u || slen >= sizeof(slave_path)) {
        close(master_fd);
        return nullptr;
    }
    std::memcpy(slave_path, slave_name_raw, slen + 1u);

    const int flags = fcntl(master_fd, F_GETFL, 0);
    if (flags >= 0) fcntl(master_fd, F_SETFL, flags | O_NONBLOCK);
    fcntl(master_fd, F_SETFD, FD_CLOEXEC);

    struct winsize ws{};
    ws.ws_col = static_cast<unsigned short>(cols > 65535u ? 65535u : cols);
    ws.ws_row = static_cast<unsigned short>(rows > 65535u ? 65535u : rows);
    ioctl(master_fd, TIOCSWINSZ, &ws);

    // Pre-allocate argv, cwd, and env strings before fork() so child stays async-signal-safe.
    const char* default_shell = std::getenv("SHELL");
    if (!default_shell || !default_shell[0]) default_shell = "/bin/sh";
    char* prog = (desc && desc->program.chars && desc->program.length > 0u)
        ? dup_etch_str(desc->program) : SDL_strdup(default_shell);
    const uint32_t arg_count = (desc && desc->args) ? desc->arg_count : 0u;
    auto** argv = static_cast<char**>(SDL_calloc(size_t(arg_count) + 2u, sizeof(char*)));
    char* cwd = (desc && desc->cwd.chars && desc->cwd.length > 0u) ? dup_etch_str(desc->cwd) : nullptr;
    const uint32_t env_count = (desc && desc->env) ? desc->env_count : 0u;
    auto** env_k = env_count ? static_cast<char**>(SDL_calloc(env_count, sizeof(char*))) : nullptr;
    auto** env_v = env_count ? static_cast<char**>(SDL_calloc(env_count, sizeof(char*))) : nullptr;

    bool prep_ok = (prog != nullptr) && (argv != nullptr);
    if (prep_ok) {
        argv[0] = prog;
        for (uint32_t i = 0u; i < arg_count; ++i) {
            argv[i + 1u] = desc->args[i].chars ? dup_etch_str(desc->args[i]) : SDL_strdup("");
            if (!argv[i + 1u]) { prep_ok = false; break; }
        }
    }
    if (prep_ok && env_count > 0u) {
        if (!env_k || !env_v) prep_ok = false;
        for (uint32_t i = 0u; i < env_count && prep_ok; ++i) {
            if (!desc->env[i].key.chars || desc->env[i].key.length == 0u) continue;
            env_k[i] = dup_etch_str(desc->env[i].key);
            env_v[i] = desc->env[i].value.chars ? dup_etch_str(desc->env[i].value) : SDL_strdup("");
            if (!env_k[i] || !env_v[i]) prep_ok = false;
        }
    }

    auto cleanup_prep = [&]() noexcept {
        if (argv) {
            for (uint32_t i = 1u; i <= arg_count; ++i) SDL_free(argv[i]);
            SDL_free(argv);
        }
        SDL_free(prog);
        SDL_free(cwd);
        if (env_k) {
            for (uint32_t i = 0u; i < env_count; ++i) SDL_free(env_k[i]);
            SDL_free(env_k);
        }
        if (env_v) {
            for (uint32_t i = 0u; i < env_count; ++i) SDL_free(env_v[i]);
            SDL_free(env_v);
        }
    };

    if (!prep_ok) {
        cleanup_prep();
        close(master_fd);
        return nullptr;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        cleanup_prep();
        close(master_fd);
        return nullptr;
    }
    if (pid == 0) {
        setsid();
        const int slave_fd = open(slave_path, O_RDWR);
        if (slave_fd < 0) _exit(127);
        ioctl(slave_fd, TIOCSCTTY, 0);
        ioctl(slave_fd, TIOCSWINSZ, &ws);
        dup2(slave_fd, STDIN_FILENO);
        dup2(slave_fd, STDOUT_FILENO);
        dup2(slave_fd, STDERR_FILENO);
        if (slave_fd > STDERR_FILENO) close(slave_fd);
        close(master_fd);
        if (cwd && cwd[0]) {
            if (chdir(cwd) != 0) { /* continue with inherited cwd */ }
        }
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        for (uint32_t i = 0u; i < env_count; ++i) {
            if (env_k[i] && env_k[i][0]) setenv(env_k[i], env_v[i] ? env_v[i] : "", 1);
        }
        execvp(argv[0], argv);
        _exit(127);
    }

    cleanup_prep();
    auto* pty = static_cast<InlayTerminalPty*>(SDL_calloc(1u, sizeof(InlayTerminalPty)));
    if (!pty) {
        kill(-pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        close(master_fd);
        return nullptr;
    }
    pty->master_fd = master_fd;
    pty->child_pid = pid;
    return pty;
}

void pty_terminate(InlayTerminalPty* pty) noexcept {
    if (!pty || pty->child_pid <= 0) return;
    check_child_exit(pty);
    if (!pty->child_exited) {
        kill(-pty->child_pid, SIGHUP);
        for (int i = 0; i < 10 && !pty->child_exited; ++i) {
            SDL_Delay(10);
            check_child_exit(pty);
        }
        if (!pty->child_exited) {
            kill(-pty->child_pid, SIGKILL);
            int status = 0;
            if (waitpid(pty->child_pid, &status, 0) == pty->child_pid) {
                pty->child_exited = true;
                pty->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 137;
            }
        }
    }
}

void pty_destroy(InlayTerminalPty* pty) noexcept {
    if (!pty) return;
    pty_terminate(pty);
    if (pty->master_fd >= 0) {
        close(pty->master_fd);
        pty->master_fd = -1;
    }
    SDL_free(pty);
}

bool pty_resize(InlayTerminalPty* pty, uint32_t cols, uint32_t rows) noexcept {
    if (!pty || pty->master_fd < 0) return false;
    struct winsize ws{};
    ws.ws_col = static_cast<unsigned short>(cols > 65535u ? 65535u : cols);
    ws.ws_row = static_cast<unsigned short>(rows > 65535u ? 65535u : rows);
    return ioctl(pty->master_fd, TIOCSWINSZ, &ws) == 0;
}

bool pty_write(InlayTerminalPty* pty, const char* data, size_t len) noexcept {
    if (!pty || pty->master_fd < 0 || !data || len == 0u) return false;
    size_t sent = 0u;
    int retries = 0;
    while (sent < len) {
        const ssize_t n = write(pty->master_fd, data + sent, len - sent);
        if (n > 0) {
            sent += size_t(n);
            retries = 0;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && retries < 20) {
            SDL_Delay(1);
            ++retries;
        } else {
            return false;
        }
    }
    return true;
}

size_t pty_read_nonblocking(InlayTerminalPty* pty, char* out_buf, size_t cap, bool* out_eof) noexcept {
    if (out_eof) *out_eof = false;
    if (!pty || pty->master_fd < 0 || !out_buf || cap == 0u) {
        if (out_eof) *out_eof = true;
        return 0u;
    }
    const ssize_t n = read(pty->master_fd, out_buf, cap);
    if (n > 0) return size_t(n);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        check_child_exit(pty);
        if (out_eof) *out_eof = true;
        return 0u;
    }
    check_child_exit(pty);
    return 0u;
}

bool pty_is_running(const InlayTerminalPty* pty) noexcept {
    if (!pty) return false;
    check_child_exit(const_cast<InlayTerminalPty*>(pty));
    return !pty->child_exited;
}

bool pty_has_exited(const InlayTerminalPty* pty, int32_t* out_exit_code) noexcept {
    if (!pty) return false;
    check_child_exit(const_cast<InlayTerminalPty*>(pty));
    if (!pty->child_exited) return false;
    if (out_exit_code) *out_exit_code = pty->exit_code;
    return true;
}

} // namespace inlay_term
