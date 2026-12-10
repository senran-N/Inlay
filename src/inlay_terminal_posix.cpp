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
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#else
extern char** environ;
#endif

struct InlayTerminalPty {
    int master_fd;
    pid_t child_pid;
    bool child_exited;
    int32_t exit_code;
};

namespace {

char** process_environ() noexcept {
#if defined(__APPLE__)
    char*** envp = _NSGetEnviron();
    return envp ? *envp : nullptr;
#else
    return environ;
#endif
}

char* dup_etch_str_or_empty(EtchStr s) noexcept {
    if (!s.chars || s.length == 0u) return SDL_strdup("");
    auto* out = static_cast<char*>(SDL_malloc(size_t(s.length) + 1u));
    if (!out) return nullptr;
    std::memcpy(out, s.chars, s.length);
    out[s.length] = '\0';
    return out;
}

bool env_vec_set(char*** arr, uint32_t* count, uint32_t* cap, const char* key, size_t klen, const char* val, size_t vlen) noexcept {
    if (!key || klen == 0u) return true;
    auto* entry = static_cast<char*>(SDL_malloc(klen + 1u + vlen + 1u));
    if (!entry) return false;
    std::memcpy(entry, key, klen);
    entry[klen] = '=';
    if (vlen > 0u) std::memcpy(entry + klen + 1u, val, vlen);
    entry[klen + 1u + vlen] = '\0';

    for (uint32_t i = 0u; i < *count; ++i) {
        const char* cur = (*arr)[i];
        if (cur && std::strncmp(cur, key, klen) == 0 && cur[klen] == '=') {
            SDL_free((*arr)[i]);
            (*arr)[i] = entry;
            return true;
        }
    }
    if (*count + 2u > *cap) {
        const uint32_t next = *cap ? (*cap * 2u) : 64u;
        auto** grown = static_cast<char**>(SDL_realloc(*arr, size_t(next) * sizeof(char*)));
        if (!grown) {
            SDL_free(entry);
            return false;
        }
        *arr = grown;
        *cap = next;
    }
    (*arr)[(*count)++] = entry;
    (*arr)[*count] = nullptr;
    return true;
}

char** build_child_envp(const InlayTerminalSpawnDesc* desc, const char** out_path_val) noexcept {
    char** arr = nullptr;
    uint32_t count = 0u;
    uint32_t cap = 0u;
    bool ok = true;

    char** parent_env = process_environ();
    if (parent_env) {
        for (size_t i = 0u; parent_env[i] && ok; ++i) {
            const char* eq = std::strchr(parent_env[i], '=');
            if (!eq || eq == parent_env[i]) continue;
            const size_t klen = size_t(eq - parent_env[i]);
            const char* val = eq + 1;
            ok = env_vec_set(&arr, &count, &cap, parent_env[i], klen, val, std::strlen(val));
        }
    }
    if (ok) ok = env_vec_set(&arr, &count, &cap, "TERM", 4u, "xterm-256color", 14u);
    if (ok) ok = env_vec_set(&arr, &count, &cap, "COLORTERM", 9u, "truecolor", 9u);

    if (ok && desc && desc->env && desc->env_count > 0u) {
        for (uint32_t i = 0u; i < desc->env_count && ok; ++i) {
            if (!desc->env[i].key.chars || desc->env[i].key.length == 0u) continue;
            const char* v = desc->env[i].value.chars ? desc->env[i].value.chars : "";
            const size_t vl = desc->env[i].value.chars ? desc->env[i].value.length : 0u;
            ok = env_vec_set(&arr, &count, &cap, desc->env[i].key.chars, desc->env[i].key.length, v, vl);
        }
    }
    if (!ok) {
        for (uint32_t i = 0u; i < count; ++i) SDL_free(arr[i]);
        SDL_free(arr);
        return nullptr;
    }
    if (!arr) {
        arr = static_cast<char**>(SDL_calloc(1u, sizeof(char*)));
        if (!arr) return nullptr;
    }
    if (out_path_val) {
        *out_path_val = nullptr;
        for (uint32_t i = 0u; i < count; ++i) {
            if (std::strncmp(arr[i], "PATH=", 5u) == 0) {
                *out_path_val = arr[i] + 5u;
                break;
            }
        }
    }
    return arr;
}

void free_strv(char** v) noexcept {
    if (!v) return;
    for (size_t i = 0u; v[i]; ++i) SDL_free(v[i]);
    SDL_free(v);
}

char* resolve_executable_path(const char* prog, const char* path_env) noexcept {
    if (!prog || !prog[0]) return nullptr;
    if (std::strchr(prog, '/') != nullptr) return SDL_strdup(prog);
    const char* search = (path_env && path_env[0]) ? path_env : "/usr/bin:/bin";
    const size_t plen = std::strlen(prog);
    const char* p = search;
    while (*p) {
        const char* colon = std::strchr(p, ':');
        const size_t dlen = colon ? size_t(colon - p) : std::strlen(p);
        const char* dir = dlen ? p : ".";
        const size_t eff_dlen = dlen ? dlen : 1u;
        auto* cand = static_cast<char*>(SDL_malloc(eff_dlen + 1u + plen + 1u));
        if (!cand) return nullptr;
        std::memcpy(cand, dir, eff_dlen);
        cand[eff_dlen] = '/';
        std::memcpy(cand + eff_dlen + 1u, prog, plen + 1u);
        struct stat st{};
        if (stat(cand, &st) == 0 && S_ISREG(st.st_mode) && access(cand, X_OK) == 0) {
            return cand;
        }
        SDL_free(cand);
        if (!colon) break;
        p = colon + 1;
    }
    return SDL_strdup(prog);
}

bool get_slave_pty_name(int master_fd, char* out_buf, size_t out_cap) noexcept {
#if defined(__APPLE__) && defined(TIOCPTYGNAME)
    char tmp[128] = {};
    if (ioctl(master_fd, TIOCPTYGNAME, tmp) != 0) return false;
    const size_t n = std::strlen(tmp);
    if (n == 0u || n >= out_cap) return false;
    std::memcpy(out_buf, tmp, n + 1u);
    return true;
#else
    return ptsname_r(master_fd, out_buf, out_cap) == 0 && out_buf[0] != '\0';
#endif
}

pid_t waitpid_no_eintr(pid_t pid, int* status, int options) noexcept {
    pid_t r = -1;
    do {
        r = waitpid(pid, status, options);
    } while (r < 0 && errno == EINTR);
    return r;
}

void check_child_exit(InlayTerminalPty* pty) noexcept {
    if (!pty || pty->child_exited || pty->child_pid <= 0) return;
    int status = 0;
    const pid_t r = waitpid_no_eintr(pty->child_pid, &status, WNOHANG);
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
    char slave_path[256] = {};
    if (!get_slave_pty_name(master_fd, slave_path, sizeof(slave_path))) {
        close(master_fd);
        return nullptr;
    }

    const int flags = fcntl(master_fd, F_GETFL, 0);
    if (flags >= 0) fcntl(master_fd, F_SETFL, flags | O_NONBLOCK);
    fcntl(master_fd, F_SETFD, FD_CLOEXEC);

    struct winsize ws{};
    ws.ws_col = static_cast<unsigned short>(cols > 65535u ? 65535u : cols);
    ws.ws_row = static_cast<unsigned short>(rows > 65535u ? 65535u : rows);
    ioctl(master_fd, TIOCSWINSZ, &ws);

    // Pre-allocate argv, envp, resolved executable path, and cwd BEFORE fork()
    // so the post-fork child executes strictly async-signal-safe syscalls.
    const char* default_shell = std::getenv("SHELL");
    if (!default_shell || !default_shell[0]) default_shell = "/bin/sh";
    char* prog = (desc && desc->program.chars && desc->program.length > 0u)
        ? dup_etch_str_or_empty(desc->program) : SDL_strdup(default_shell);
    const uint32_t arg_count = (desc && desc->args) ? desc->arg_count : 0u;
    auto** argv = static_cast<char**>(SDL_calloc(size_t(arg_count) + 2u, sizeof(char*)));
    char* cwd = (desc && desc->cwd.chars && desc->cwd.length > 0u) ? dup_etch_str_or_empty(desc->cwd) : nullptr;
    const char* path_val = nullptr;
    char** envp = build_child_envp(desc, &path_val);
    char* exec_path = prog ? resolve_executable_path(prog, path_val) : nullptr;

    bool prep_ok = (prog != nullptr) && (argv != nullptr) && (envp != nullptr) && (exec_path != nullptr);
    if (prep_ok) {
        argv[0] = prog;
        for (uint32_t i = 0u; i < arg_count; ++i) {
            argv[i + 1u] = dup_etch_str_or_empty(desc->args[i]);
            if (!argv[i + 1u]) { prep_ok = false; break; }
        }
    }

    auto cleanup_prep = [&]() noexcept {
        if (argv) {
            for (uint32_t i = 1u; i <= arg_count; ++i) SDL_free(argv[i]);
            SDL_free(argv);
        }
        SDL_free(prog);
        SDL_free(exec_path);
        SDL_free(cwd);
        free_strv(envp);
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
        execve(exec_path, argv, envp);
        _exit(127);
    }

    cleanup_prep();
    auto* pty = static_cast<InlayTerminalPty*>(SDL_calloc(1u, sizeof(InlayTerminalPty)));
    if (!pty) {
        kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        waitpid_no_eintr(pid, nullptr, 0);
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
        kill(pty->child_pid, SIGHUP);
        for (int i = 0; i < 10 && !pty->child_exited; ++i) {
            SDL_Delay(10);
            check_child_exit(pty);
        }
        if (!pty->child_exited) {
            kill(-pty->child_pid, SIGKILL);
            kill(pty->child_pid, SIGKILL);
            int status = 0;
            if (waitpid_no_eintr(pty->child_pid, &status, 0) == pty->child_pid) {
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
