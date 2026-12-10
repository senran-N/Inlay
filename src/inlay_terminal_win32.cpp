#include "inlay_terminal_internal.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016u
#endif

namespace {

using ConPtyHandle = void*;
using CreatePseudoConsoleFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, ConPtyHandle*);
using ResizePseudoConsoleFn = HRESULT(WINAPI*)(ConPtyHandle, COORD);
using ClosePseudoConsoleFn  = void(WINAPI*)(ConPtyHandle);

constexpr DWORD  kPipeBufBytes        = 65536u;
constexpr size_t kMaxPendingWrite     = 256u * 1024u;
constexpr uint64_t kExitQuietGraceMs  = 50u;

struct ConPtyApi {
    CreatePseudoConsoleFn create;
    ResizePseudoConsoleFn resize;
    ClosePseudoConsoleFn  close;
};

ConPtyApi load_conpty_api() noexcept {
    ConPtyApi api{};
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        api.create = reinterpret_cast<CreatePseudoConsoleFn>(GetProcAddress(k32, "CreatePseudoConsole"));
        api.resize = reinterpret_cast<ResizePseudoConsoleFn>(GetProcAddress(k32, "ResizePseudoConsole"));
        api.close  = reinterpret_cast<ClosePseudoConsoleFn>(GetProcAddress(k32, "ClosePseudoConsole"));
    }
    return api;
}

const ConPtyApi& conpty_api() noexcept {
    static const ConPtyApi api = load_conpty_api();
    return api;
}

std::atomic<uint64_t> g_pipe_seq{1u};

bool create_async_input_pipe(HANDLE* out_read, HANDLE* out_write) noexcept {
    *out_read = nullptr;
    *out_write = nullptr;
    const DWORD pid = GetCurrentProcessId();
    const uint64_t seq = g_pipe_seq.fetch_add(1u, std::memory_order_relaxed);
    wchar_t name[96] = {};
    std::swprintf(name, 96u, L"\\\\.\\pipe\\inlay_pty_in_%lu_%llu",
                  static_cast<unsigned long>(pid), static_cast<unsigned long long>(seq));

    HANDLE server = CreateNamedPipeW(
        name,
        PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_WAIT,
        1u,
        kPipeBufBytes,
        0u,
        0u,
        nullptr);
    if (server == INVALID_HANDLE_VALUE) return false;

    OVERLAPPED conn_ov{};
    conn_ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!conn_ov.hEvent) {
        CloseHandle(server);
        return false;
    }
    BOOL conn_ok = ConnectNamedPipe(server, &conn_ov);
    const DWORD conn_err = conn_ok ? ERROR_SUCCESS : GetLastError();
    if (!conn_ok && conn_err != ERROR_IO_PENDING && conn_err != ERROR_PIPE_CONNECTED) {
        CloseHandle(conn_ov.hEvent);
        CloseHandle(server);
        return false;
    }

    HANDLE client = CreateFileW(
        name,
        GENERIC_READ,
        0u,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (client == INVALID_HANDLE_VALUE) {
        CancelIoEx(server, &conn_ov);
        DWORD ignored = 0u;
        GetOverlappedResult(server, &conn_ov, &ignored, TRUE);
        CloseHandle(conn_ov.hEvent);
        CloseHandle(server);
        return false;
    }

    if (!conn_ok && conn_err == ERROR_IO_PENDING) {
        DWORD ignored = 0u;
        if (!GetOverlappedResult(server, &conn_ov, &ignored, TRUE)) {
            CloseHandle(client);
            CloseHandle(conn_ov.hEvent);
            CloseHandle(server);
            return false;
        }
    }
    CloseHandle(conn_ov.hEvent);
    *out_read = client;
    *out_write = server;
    return true;
}

struct WideBuf {
    wchar_t* data;
    size_t len;
    size_t cap;
};

void wide_free(WideBuf* b) noexcept {
    SDL_free(b->data);
    b->data = nullptr;
    b->len = 0u;
    b->cap = 0u;
}

bool wide_reserve(WideBuf* b, size_t need) noexcept {
    if (need <= b->cap) return true;
    size_t next = b->cap ? b->cap * 2u : 128u;
    while (next < need) next *= 2u;
    auto* grown = static_cast<wchar_t*>(SDL_realloc(b->data, next * sizeof(wchar_t)));
    if (!grown) return false;
    b->data = grown;
    b->cap = next;
    return true;
}

bool wide_push(WideBuf* b, wchar_t ch) noexcept {
    if (!wide_reserve(b, b->len + 2u)) return false;
    b->data[b->len++] = ch;
    b->data[b->len] = L'\0';
    return true;
}

bool wide_append(WideBuf* b, const wchar_t* s, size_t n) noexcept {
    if (n == 0u) return true;
    if (!wide_reserve(b, b->len + n + 1u)) return false;
    std::memcpy(b->data + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->data[b->len] = L'\0';
    return true;
}

bool utf8_to_wide(EtchStr s, WideBuf* out) noexcept {
    if (!wide_reserve(out, 1u)) return false;
    out->len = 0u;
    out->data[0] = L'\0';
    if (!s.chars || s.length == 0u) return true;
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.chars, int(s.length), nullptr, 0);
    if (needed <= 0) return false;
    if (!wide_reserve(out, size_t(needed) + 1u)) return false;
    const int wrote = MultiByteToWideChar(CP_UTF8, 0, s.chars, int(s.length), out->data, needed);
    if (wrote <= 0) return false;
    out->len = size_t(wrote);
    out->data[out->len] = L'\0';
    return true;
}

bool append_quoted_arg(WideBuf* cmd, const wchar_t* arg, size_t len) noexcept {
    bool needs_quote = (len == 0u);
    for (size_t i = 0u; i < len && !needs_quote; ++i) {
        if (arg[i] == L' ' || arg[i] == L'\t' || arg[i] == L'"') needs_quote = true;
    }
    if (!needs_quote) return wide_append(cmd, arg, len);
    if (!wide_push(cmd, L'"')) return false;
    size_t backslashes = 0u;
    for (size_t i = 0u; i < len; ++i) {
        if (arg[i] == L'\\') {
            ++backslashes;
        } else if (arg[i] == L'"') {
            for (size_t k = 0u; k < backslashes * 2u + 1u; ++k) {
                if (!wide_push(cmd, L'\\')) return false;
            }
            backslashes = 0u;
            if (!wide_push(cmd, L'"')) return false;
        } else {
            for (size_t k = 0u; k < backslashes; ++k) {
                if (!wide_push(cmd, L'\\')) return false;
            }
            backslashes = 0u;
            if (!wide_push(cmd, arg[i])) return false;
        }
    }
    for (size_t k = 0u; k < backslashes * 2u; ++k) {
        if (!wide_push(cmd, L'\\')) return false;
    }
    return wide_push(cmd, L'"');
}

struct EnvPair {
    wchar_t* key;
    wchar_t* val;
};

int wcs_icmp(const wchar_t* a, const wchar_t* b) noexcept {
    return CompareStringOrdinal(a, -1, b, -1, TRUE) - CSTR_EQUAL;
}

bool env_set(EnvPair** arr, uint32_t* count, uint32_t* cap, const wchar_t* key, const wchar_t* val) noexcept {
    if (!key || !key[0]) return true;
    for (uint32_t i = 0u; i < *count; ++i) {
        if (wcs_icmp((*arr)[i].key, key) == 0) {
            const size_t vlen = std::wcslen(val);
            auto* nv = static_cast<wchar_t*>(SDL_malloc((vlen + 1u) * sizeof(wchar_t)));
            if (!nv) return false;
            std::memcpy(nv, val, (vlen + 1u) * sizeof(wchar_t));
            SDL_free((*arr)[i].val);
            (*arr)[i].val = nv;
            return true;
        }
    }
    if (*count == *cap) {
        const uint32_t next = *cap ? (*cap * 2u) : 64u;
        auto* grown = static_cast<EnvPair*>(SDL_realloc(*arr, size_t(next) * sizeof(EnvPair)));
        if (!grown) return false;
        *arr = grown;
        *cap = next;
    }
    const size_t klen = std::wcslen(key);
    const size_t vlen = std::wcslen(val);
    auto* nk = static_cast<wchar_t*>(SDL_malloc((klen + 1u) * sizeof(wchar_t)));
    auto* nv = static_cast<wchar_t*>(SDL_malloc((vlen + 1u) * sizeof(wchar_t)));
    if (!nk || !nv) {
        SDL_free(nk);
        SDL_free(nv);
        return false;
    }
    std::memcpy(nk, key, (klen + 1u) * sizeof(wchar_t));
    std::memcpy(nv, val, (vlen + 1u) * sizeof(wchar_t));
    (*arr)[(*count)++] = {nk, nv};
    return true;
}

bool build_env_block(const InlayTerminalSpawnDesc* desc, WideBuf* out) noexcept {
    EnvPair* pairs = nullptr;
    uint32_t count = 0u;
    uint32_t cap = 0u;
    bool ok = true;

    LPWCH parent = GetEnvironmentStringsW();
    if (parent) {
        for (const wchar_t* p = parent; *p && ok; p += std::wcslen(p) + 1u) {
            const wchar_t* eq = std::wcschr(p + 1, L'='); // allow "=C:=..." hidden drive vars
            if (!eq) continue;
            const size_t klen = size_t(eq - p);
            auto* kbuf = static_cast<wchar_t*>(SDL_malloc((klen + 1u) * sizeof(wchar_t)));
            if (!kbuf) { ok = false; break; }
            std::memcpy(kbuf, p, klen * sizeof(wchar_t));
            kbuf[klen] = L'\0';
            ok = env_set(&pairs, &count, &cap, kbuf, eq + 1);
            SDL_free(kbuf);
        }
        FreeEnvironmentStringsW(parent);
    }

    if (ok) ok = env_set(&pairs, &count, &cap, L"TERM", L"xterm-256color");
    if (ok) ok = env_set(&pairs, &count, &cap, L"COLORTERM", L"truecolor");

    WideBuf wk{}, wv{};
    if (ok && desc && desc->env && desc->env_count > 0u) {
        for (uint32_t i = 0u; i < desc->env_count && ok; ++i) {
            if (!desc->env[i].key.chars || desc->env[i].key.length == 0u) continue;
            if (!utf8_to_wide(desc->env[i].key, &wk) || !utf8_to_wide(desc->env[i].value, &wv)) {
                ok = false;
                break;
            }
            ok = env_set(&pairs, &count, &cap, wk.data ? wk.data : L"", wv.data ? wv.data : L"");
        }
    }
    wide_free(&wk);
    wide_free(&wv);

    // Insertion-sort keys case-insensitively (required by CreateProcessW Unicode env blocks).
    for (uint32_t i = 1u; i < count; ++i) {
        EnvPair cur = pairs[i];
        uint32_t j = i;
        while (j > 0u && wcs_icmp(pairs[j - 1u].key, cur.key) > 0) {
            pairs[j] = pairs[j - 1u];
            --j;
        }
        pairs[j] = cur;
    }

    out->len = 0u;
    for (uint32_t i = 0u; i < count && ok; ++i) {
        ok = wide_append(out, pairs[i].key, std::wcslen(pairs[i].key)) &&
             wide_push(out, L'=') &&
             wide_append(out, pairs[i].val, std::wcslen(pairs[i].val)) &&
             wide_push(out, L'\0');
    }
    if (ok) ok = wide_push(out, L'\0');

    for (uint32_t i = 0u; i < count; ++i) {
        SDL_free(pairs[i].key);
        SDL_free(pairs[i].val);
    }
    SDL_free(pairs);
    return ok;
}

} // namespace

struct InlayTerminalPty {
    ConPtyHandle hpc;
    HANDLE in_write;
    HANDLE out_read;
    HANDLE proc_handle;
    HANDLE thread_handle;
    HANDLE write_event;
    OVERLAPPED write_ov;
    char* inflight_buf;
    size_t inflight_cap;
    size_t inflight_len;
    bool write_inflight;
    char* pending_buf;
    size_t pending_len;
    size_t pending_cap;
    uint64_t exit_quiet_since_ms;
    bool child_exited;
    int32_t exit_code;
};

namespace {

void cancel_and_close_input(InlayTerminalPty* pty) noexcept {
    if (!pty) return;
    if (pty->in_write) {
        if (pty->write_inflight) {
            CancelIoEx(pty->in_write, &pty->write_ov);
            DWORD ignored = 0u;
            GetOverlappedResult(pty->in_write, &pty->write_ov, &ignored, TRUE);
            pty->write_inflight = false;
            pty->inflight_len = 0u;
        }
        CloseHandle(pty->in_write);
        pty->in_write = nullptr;
    }
    pty->pending_len = 0u;
}

void close_console_deadlock_free(InlayTerminalPty* pty) noexcept {
    if (!pty) return;
    const ConPtyApi& api = conpty_api();
    // Break the output pipe BEFORE ClosePseudoConsole so conhost can never block flushing into out_write.
    if (pty->out_read) {
        CloseHandle(pty->out_read);
        pty->out_read = nullptr;
    }
    cancel_and_close_input(pty);
    if (pty->hpc && api.close) {
        api.close(pty->hpc);
        pty->hpc = nullptr;
    }
}

bool pump_pending_write(InlayTerminalPty* pty) noexcept {
    if (!pty || !pty->in_write) return false;
    for (;;) {
        if (pty->write_inflight) {
            DWORD wrote = 0u;
            if (!GetOverlappedResult(pty->in_write, &pty->write_ov, &wrote, FALSE)) {
                const DWORD err = GetLastError();
                if (err == ERROR_IO_INCOMPLETE || err == ERROR_IO_PENDING) return true;
                pty->write_inflight = false;
                pty->inflight_len = 0u;
                return false;
            }
            pty->write_inflight = false;
            pty->inflight_len = 0u;
        }
        if (pty->pending_len == 0u) return true;
        const size_t chunk = pty->pending_len > kPipeBufBytes ? kPipeBufBytes : pty->pending_len;
        if (chunk > pty->inflight_cap) {
            auto* grown = static_cast<char*>(SDL_realloc(pty->inflight_buf, chunk));
            if (!grown) return false;
            pty->inflight_buf = grown;
            pty->inflight_cap = chunk;
        }
        std::memcpy(pty->inflight_buf, pty->pending_buf, chunk);
        pty->inflight_len = chunk;
        const size_t remain = pty->pending_len - chunk;
        if (remain > 0u) std::memmove(pty->pending_buf, pty->pending_buf + chunk, remain);
        pty->pending_len = remain;

        ResetEvent(pty->write_event);
        std::memset(&pty->write_ov, 0, sizeof(pty->write_ov));
        pty->write_ov.hEvent = pty->write_event;
        DWORD wrote = 0u;
        if (WriteFile(pty->in_write, pty->inflight_buf, DWORD(chunk), &wrote, &pty->write_ov)) {
            pty->inflight_len = 0u;
            continue;
        }
        const DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            pty->write_inflight = true;
            return true;
        }
        pty->inflight_len = 0u;
        return false;
    }
}

void check_child_exit(InlayTerminalPty* pty) noexcept {
    if (!pty || pty->child_exited || !pty->proc_handle) return;
    if (WaitForSingleObject(pty->proc_handle, 0u) == WAIT_OBJECT_0) {
        DWORD code = 0u;
        if (GetExitCodeProcess(pty->proc_handle, &code)) {
            pty->exit_code = static_cast<int32_t>(code);
        }
        pty->child_exited = true;
    }
}

} // namespace

namespace inlay_term {

bool pty_is_supported() noexcept {
    const ConPtyApi& api = conpty_api();
    return api.create && api.resize && api.close;
}

InlayTerminalPty* pty_spawn(const InlayTerminalSpawnDesc* desc, uint32_t cols, uint32_t rows) noexcept {
    const ConPtyApi& api = conpty_api();
    if (!api.create || !api.resize || !api.close) return nullptr;

    HANDLE in_read = nullptr, in_write = nullptr;
    HANDLE out_read = nullptr, out_write = nullptr;
    if (!create_async_input_pipe(&in_read, &in_write)) return nullptr;
    if (!CreatePipe(&out_read, &out_write, nullptr, kPipeBufBytes)) {
        CloseHandle(in_read);
        CloseHandle(in_write);
        return nullptr;
    }

    const COORD size = {SHORT(cols > 32767u ? 32767u : cols), SHORT(rows > 32767u ? 32767u : rows)};
    ConPtyHandle hpc = nullptr;
    const HRESULT hr = api.create(size, in_read, out_write, 0u, &hpc);
    // ConPTY duplicated these ends; close our copies immediately so EOF propagates cleanly.
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (FAILED(hr) || !hpc) {
        CloseHandle(in_write);
        CloseHandle(out_read);
        return nullptr;
    }

    WideBuf cmd{}, arg_w{}, cwd_w{}, env_w{};
    bool ok = true;
    if (desc && desc->program.chars && desc->program.length > 0u) {
        ok = utf8_to_wide(desc->program, &arg_w) &&
             append_quoted_arg(&cmd, arg_w.data ? arg_w.data : L"", arg_w.len);
    } else {
        wchar_t comspec[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableW(L"COMSPEC", comspec, MAX_PATH);
        const wchar_t* shell = (n > 0u && n < MAX_PATH) ? comspec : L"C:\\Windows\\System32\\cmd.exe";
        ok = append_quoted_arg(&cmd, shell, std::wcslen(shell));
    }
    if (ok && desc && desc->args && desc->arg_count > 0u) {
        for (uint32_t i = 0u; i < desc->arg_count && ok; ++i) {
            ok = wide_push(&cmd, L' ') &&
                 utf8_to_wide(desc->args[i], &arg_w) &&
                 append_quoted_arg(&cmd, arg_w.data ? arg_w.data : L"", arg_w.len);
        }
    }
    const wchar_t* cwd_ptr = nullptr;
    if (ok && desc && desc->cwd.chars && desc->cwd.length > 0u) {
        ok = utf8_to_wide(desc->cwd, &cwd_w);
        cwd_ptr = cwd_w.data;
    }
    if (ok) ok = build_env_block(desc, &env_w);

    SIZE_T attr_size = 0u;
    InitializeProcThreadAttributeList(nullptr, 1u, 0u, &attr_size);
    auto* attr_list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(ok && attr_size > 0u ? SDL_malloc(attr_size) : nullptr);
    bool attr_init = false;
    if (ok && attr_list) {
        attr_init = InitializeProcThreadAttributeList(attr_list, 1u, 0u, &attr_size) != FALSE &&
                    UpdateProcThreadAttribute(attr_list, 0u, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                              hpc, sizeof(hpc), nullptr, nullptr) != FALSE;
        ok = attr_init;
    } else {
        ok = false;
    }

    PROCESS_INFORMATION pi{};
    if (ok) {
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(STARTUPINFOEXW);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.lpAttributeList = attr_list;
        const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
        ok = CreateProcessW(nullptr, cmd.data, nullptr, nullptr, FALSE, flags,
                            env_w.data, cwd_ptr, &si.StartupInfo, &pi) != FALSE;
    }

    if (attr_init) DeleteProcThreadAttributeList(attr_list);
    SDL_free(attr_list);
    wide_free(&cmd);
    wide_free(&arg_w);
    wide_free(&cwd_w);
    wide_free(&env_w);

    if (!ok) {
        CloseHandle(out_read);
        CloseHandle(in_write);
        api.close(hpc);
        return nullptr;
    }

    HANDLE write_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    auto* pty = static_cast<InlayTerminalPty*>(SDL_calloc(1u, sizeof(InlayTerminalPty)));
    if (!pty || !write_event) {
        if (write_event) CloseHandle(write_event);
        SDL_free(pty);
        TerminateProcess(pi.hProcess, 1u);
        CloseHandle(out_read);
        CloseHandle(in_write);
        api.close(hpc);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return nullptr;
    }
    pty->hpc = hpc;
    pty->in_write = in_write;
    pty->out_read = out_read;
    pty->proc_handle = pi.hProcess;
    pty->thread_handle = pi.hThread;
    pty->write_event = write_event;
    return pty;
}

void pty_terminate(InlayTerminalPty* pty) noexcept {
    if (!pty) return;
    check_child_exit(pty);
    if (!pty->child_exited && pty->proc_handle) {
        TerminateProcess(pty->proc_handle, 1u);
        WaitForSingleObject(pty->proc_handle, 200u);
        check_child_exit(pty);
    }
}

void pty_destroy(InlayTerminalPty* pty) noexcept {
    if (!pty) return;
    pty_terminate(pty);
    close_console_deadlock_free(pty);
    if (pty->write_event) {
        CloseHandle(pty->write_event);
        pty->write_event = nullptr;
    }
    SDL_free(pty->inflight_buf);
    SDL_free(pty->pending_buf);
    if (pty->proc_handle) {
        WaitForSingleObject(pty->proc_handle, 100u);
        CloseHandle(pty->proc_handle);
        pty->proc_handle = nullptr;
    }
    if (pty->thread_handle) {
        CloseHandle(pty->thread_handle);
        pty->thread_handle = nullptr;
    }
    SDL_free(pty);
}

bool pty_resize(InlayTerminalPty* pty, uint32_t cols, uint32_t rows) noexcept {
    const ConPtyApi& api = conpty_api();
    if (!pty || !pty->hpc || !api.resize) return false;
    const COORD size = {SHORT(cols > 32767u ? 32767u : cols), SHORT(rows > 32767u ? 32767u : rows)};
    return SUCCEEDED(api.resize(pty->hpc, size));
}

bool pty_write(InlayTerminalPty* pty, const char* data, size_t len) noexcept {
    if (!pty || !pty->in_write || !data || len == 0u) return false;
    if (!pump_pending_write(pty)) return false;
    if (len > kMaxPendingWrite || pty->pending_len > kMaxPendingWrite - len) return false;
    const size_t need = pty->pending_len + len;
    if (need > pty->pending_cap) {
        size_t next = pty->pending_cap ? pty->pending_cap * 2u : 4096u;
        while (next < need) next *= 2u;
        if (next > kMaxPendingWrite) next = kMaxPendingWrite;
        auto* grown = static_cast<char*>(SDL_realloc(pty->pending_buf, next));
        if (!grown) return false;
        pty->pending_buf = grown;
        pty->pending_cap = next;
    }
    std::memcpy(pty->pending_buf + pty->pending_len, data, len);
    pty->pending_len += len;
    return pump_pending_write(pty);
}

size_t pty_read_nonblocking(InlayTerminalPty* pty, char* out_buf, size_t cap, bool* out_eof) noexcept {
    if (out_eof) *out_eof = false;
    if (!pty || !pty->out_read || !out_buf || cap == 0u) {
        if (out_eof) *out_eof = true;
        return 0u;
    }
    if (pty->in_write && (pty->write_inflight || pty->pending_len > 0u)) {
        pump_pending_write(pty);
    }
    DWORD avail = 0u;
    if (!PeekNamedPipe(pty->out_read, nullptr, 0u, nullptr, &avail, nullptr)) {
        check_child_exit(pty);
        close_console_deadlock_free(pty);
        if (out_eof) *out_eof = true;
        return 0u;
    }
    if (avail > 0u) {
        pty->exit_quiet_since_ms = 0u;
        const DWORD want = (cap < size_t(avail)) ? DWORD(cap) : avail;
        DWORD got = 0u;
        if (ReadFile(pty->out_read, out_buf, want, &got, nullptr) && got > 0u) {
            return size_t(got);
        }
        check_child_exit(pty);
        close_console_deadlock_free(pty);
        if (out_eof) *out_eof = true;
        return 0u;
    }
    check_child_exit(pty);
    if (pty->child_exited && pty->hpc) {
        const uint64_t now = SDL_GetTicks();
        if (pty->exit_quiet_since_ms == 0u) {
            pty->exit_quiet_since_ms = now ? now : 1u;
        } else if (now >= pty->exit_quiet_since_ms && (now - pty->exit_quiet_since_ms) >= kExitQuietGraceMs) {
            close_console_deadlock_free(pty);
            if (out_eof) *out_eof = true;
        }
    }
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
