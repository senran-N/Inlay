#include <inlay/inlay_plugin_c.h>
#include <cstring>
static bool ok_handler(void*, const InlayPluginCall*, InlayPluginWriter* out) {
    return inlay_plugin_write(out, "ok", 2u);
}
int main() {
    InlayPluginHost* host = inlay_plugin_host_create(1u, 4u, 4u, INLAY_PLUGIN_PERM_READ);
    if(!host) return 1;
    InlayPluginDesc d{};
    d.struct_size = sizeof(d); d.abi_version = INLAY_PLUGIN_ABI_VERSION;
    d.name = {"cpp", 3u}; d.invoke = ok_handler;
    if(inlay_plugin_register(host, &d, INLAY_PLUGIN_PERM_READ) != INLAY_PLUGIN_OK) return 2;
    char out[4]{}; uint32_t written = 0;
    if(inlay_plugin_invoke(host, d.name, INLAY_PLUGIN_PERM_READ, {"run", 3u}, {"x", 1u}, out, sizeof(out), &written) != INLAY_PLUGIN_OK) return 3;
    const bool good = written == 2u && std::memcmp(out, "ok", 2u) == 0;
    inlay_plugin_host_destroy(host);
    return good ? 0 : 4;
}