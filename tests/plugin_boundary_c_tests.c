#include <inlay/inlay_plugin_c.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

typedef struct State {
    InlayPluginHost* host;
    InlayPluginStatus nested;
    int calls;
    int disposals;
    int mode;
    char command[64];
} State;

static bool handler(void* user, const InlayPluginCall* call, InlayPluginWriter* out) {
    State* st = (State*)user;
    ++st->calls;
    CHECK(call && call->struct_size == sizeof(InlayPluginCall));
    CHECK(call->granted_permissions == (INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE));
    memset(st->command, 0, sizeof(st->command));
    uint32_t n = call->command.length < sizeof(st->command) - 1u ? call->command.length : (uint32_t)(sizeof(st->command) - 1u);
    memcpy(st->command, call->command.data, n);
    if (st->mode == 1) {
        (void)inlay_plugin_write(out, "partial", 7u);
        return false;
    }
    if (st->mode == 2) {
        (void)inlay_plugin_write(out, "start", 5u);
        char big[512]; memset(big, 'x', sizeof(big));
        (void)inlay_plugin_write(out, big, sizeof(big));
        return true;
    }
    if (st->mode == 3) {
        InlayPluginSlice name = { "echo", 4u }, cmd = { "nested", 6u }, input = { "", 0u };
        uint32_t nested_written = 77u;
        char nested[8];
        st->nested = inlay_plugin_invoke(st->host, name, INLAY_PLUGIN_PERM_READ, cmd, input, nested, sizeof(nested), &nested_written);
        CHECK(nested_written == 0u);
        CHECK(inlay_plugin_unregister(st->host, name) == INLAY_PLUGIN_BUSY);
        inlay_plugin_host_destroy(st->host);
        CHECK(st->disposals == 0);
        return inlay_plugin_write(out, "after", 5u);
    }
    if (st->mode == 4) {
        (void)inlay_plugin_write(out, NULL, 4u);
        return true;
    }
    if (!inlay_plugin_write(out, "echo:", 5u)) return false;
    return inlay_plugin_write(out, call->input.data, call->input.length);
}

static void dispose(void* user) { ++((State*)user)->disposals; }
static InlayPluginDesc make_desc(const char* name, State* st) {
    InlayPluginDesc d; memset(&d, 0, sizeof(d));
    d.struct_size = sizeof(d); d.abi_version = INLAY_PLUGIN_ABI_VERSION;
    d.name.data = name; d.name.length = (uint32_t)strlen(name);
    d.version.data = "1.0"; d.version.length = 3u;
    d.required_permissions = INLAY_PLUGIN_PERM_WRITE;
    d.user_data = st; d.invoke = handler; d.dispose = dispose;
    return d;
}

int main(void) {
    CHECK(inlay_plugin_host_create(0u, 8u, 16u, INLAY_PLUGIN_PERM_READ) == NULL);
    CHECK(inlay_plugin_host_create(1u, 0u, 16u, INLAY_PLUGIN_PERM_READ) == NULL);
    CHECK(inlay_plugin_host_create(1u, 8u, 16u, 0x1000u) == NULL);
    InlayPluginHost* host = inlay_plugin_host_create(2u, 8u, 16u, INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE);
    CHECK(host != NULL);
    State a = {0}, b = {0}; a.host = host;
    const uint32_t grants = INLAY_PLUGIN_PERM_READ | INLAY_PLUGIN_PERM_WRITE;
    InlayPluginDesc d = make_desc("echo", &a);
    InlayPluginDesc bad = d; bad.struct_size = sizeof(bad) - 1u;
    CHECK(inlay_plugin_register(host, &bad, grants) == INLAY_PLUGIN_INVALID);
    bad = d; bad.abi_version = 99u;
    CHECK(inlay_plugin_register(host, &bad, grants) == INLAY_PLUGIN_INVALID);
    bad = d; bad.name.data = "bad name"; bad.name.length = 8u;
    CHECK(inlay_plugin_register(host, &bad, grants) == INLAY_PLUGIN_INVALID);
    bad = d; bad.required_permissions = INLAY_PLUGIN_PERM_WRITE | INLAY_PLUGIN_PERM_ADMIN;
    CHECK(inlay_plugin_register(host, &bad, grants) == INLAY_PLUGIN_DENIED);
    CHECK(inlay_plugin_register(host, &d, INLAY_PLUGIN_PERM_READ) == INLAY_PLUGIN_DENIED);
    CHECK(inlay_plugin_register(host, &d, grants) == INLAY_PLUGIN_OK);
    CHECK(inlay_plugin_register(host, &d, grants) == INLAY_PLUGIN_DUPLICATE);
    InlayPluginDesc other = make_desc("other", &b); other.required_permissions = INLAY_PLUGIN_PERM_READ;
    CHECK(inlay_plugin_register(host, &other, INLAY_PLUGIN_PERM_READ) == INLAY_PLUGIN_OK);
    InlayPluginDesc third = make_desc("third", &b); third.required_permissions = INLAY_PLUGIN_PERM_NONE;
    CHECK(inlay_plugin_register(host, &third, INLAY_PLUGIN_PERM_NONE) == INLAY_PLUGIN_LIMIT);

    InlayPluginSlice name = { "echo", 4u }, cmd = { "render.card", 11u }, input = { "hello", 5u };
    char out[16]; uint32_t written = 99u;
    memset(out, (int)0xAA, sizeof(out));
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_OK);
    CHECK(written == 10u && memcmp(out, "echo:hello", 10u) == 0 && (unsigned char)out[10] == 0xAA);
    CHECK(strcmp(a.command, "render.card") == 0);
    InlayPluginSlice longinput = { "123456789", 9u };
    memset(out, (int)0xAA, sizeof(out));
    written = 88u;
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, longinput, out, sizeof(out), &written) == INLAY_PLUGIN_LIMIT);
    CHECK(written == 0u && (unsigned char)out[0] == 0xAA);
    InlayPluginSlice missing = { "absent", 6u };
    CHECK(inlay_plugin_invoke(host, missing, INLAY_PLUGIN_PERM_READ, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_NOT_FOUND);
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_ADMIN, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_DENIED);
    CHECK(inlay_plugin_invoke(NULL, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_INVALID);
    /* Failure after a partial write leaves the caller's output untouched. */
    a.mode = 1; memset(out, (int)0x55, sizeof(out)); written = 99u;
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_PLUGIN_ERROR);
    CHECK(written == 0u && (unsigned char)out[0] == 0x55 && (unsigned char)out[15] == 0x55);
    /* Oversized staged output is capped and rejected atomically. */
    a.mode = 2; memset(out, (int)0x66, sizeof(out));
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_LIMIT);
    CHECK(written == 0u && (unsigned char)out[0] == 0x66);
    /* Caller capacity smaller than output also rejects atomically. */
    a.mode = 0; memset(out, (int)0x77, sizeof(out));
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, 2u, &written) == INLAY_PLUGIN_LIMIT);
    CHECK(written == 0u && (unsigned char)out[0] == 0x77);
    /* Invalid writer use (null data) is rejected, even if the handler ignores the false return. */
    a.mode = 4; memset(out, (int)0x22, sizeof(out));
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_PLUGIN_ERROR);
    CHECK(written == 0u && (unsigned char)out[0] == 0x22);
    /* Reentrant invocation is blocked and does not enter the handler twice. */
    a.mode = 3; int callsBefore = a.calls; memset(out, 0, sizeof(out));
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_OK);
    CHECK(a.nested == INLAY_PLUGIN_BUSY && a.calls == callsBefore + 1);
    CHECK(written == 5u && memcmp(out, "after", 5u) == 0);
    InlayPluginStats stats; memset(&stats, 0, sizeof(stats)); stats.struct_size = sizeof(stats);
    CHECK(inlay_plugin_stats(host, &stats) == INLAY_PLUGIN_OK);
    CHECK(stats.registered == 2u && stats.succeeded == 2u && stats.failed >= 2u && stats.limited >= 3u && stats.denied >= 2u && stats.busy == 1u);
    stats.struct_size = 4u;
    CHECK(inlay_plugin_stats(host, &stats) == INLAY_PLUGIN_INVALID);
    CHECK(stats.struct_size == 4u); /* invalid stats call must not partially overwrite */
    CHECK(inlay_plugin_unregister(host, name) == INLAY_PLUGIN_OK);
    CHECK(a.disposals == 1);
    CHECK(inlay_plugin_unregister(host, name) == INLAY_PLUGIN_NOT_FOUND);
    CHECK(inlay_plugin_invoke(host, name, INLAY_PLUGIN_PERM_WRITE, cmd, input, out, sizeof(out), &written) == INLAY_PLUGIN_NOT_FOUND);
    inlay_plugin_host_destroy(host);
    CHECK(a.disposals == 1 && b.disposals == 1);
    inlay_plugin_host_destroy(NULL);
    if (failures) { fprintf(stderr, "plugin_boundary_c_tests: %d failures\n", failures); return 1; }
    puts("PASS plugin capability grants, bounded atomic output, reentrancy blocking and disposal");
    return 0;
}