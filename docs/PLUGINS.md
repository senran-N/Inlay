# Native C plugins

Include `<inlay/inlay_plugin_c.h>` to register trusted native code. Plugins run in the host process. The host limits permissions and transfer sizes. It cannot isolate a plugin that accesses memory directly.

| API | Contract |
| --- | --- |
| `inlay_plugin_host_create` | Set the plugin count, input and output limits, and permissions the host can grant. Invalid limits or unknown permission bits return `NULL`. |
| `inlay_plugin_register` | Supply a unique name and a descriptor with the matching size and ABI version. The grant must include every required permission and stay within the host's permissions. |
| `inlay_plugin_invoke` | Request a nonempty subset of the plugin's grant. The handler receives the call and a writer. |
| `inlay_plugin_write` | Append to the temporary output buffer. Invalid data or overflow fails the whole call. |
| `inlay_plugin_unregister` | Remove the plugin and call its optional `dispose` once. Later invocations return `INLAY_PLUGIN_NOT_FOUND`. |
| `inlay_plugin_stats` | Set `struct_size` before reading the counters. |

The host copies output to the caller only if the handler succeeds and the data fits both output limits. While an invocation or disposal callback runs, the same host rejects registration, removal, and invocation with `INLAY_PLUGIN_BUSY`. Calling `inlay_plugin_host_destroy` during a callback has no effect. Destroy the host after all callbacks return and all surfaces detach.

## QuickJS and RichEditor

Attach the host with `inlay_surface_set_plugin_host(surface, host)`. Call a plugin from an event handler after the script loads:

```ts
function onEvent() {
	return invokeNativePlugin('echo', 'write', 'render.card', 'input text');
}
```

Pass primitive strings for the plugin name, permission, command and any non-null input. The permission must be `read`, `write`, `execute`, or `admin`. An omitted or null input sends zero bytes. Invalid requests and failed calls throw `TypeError`. The bridge enforces both its output limit and the host's limit.

`RichEditor` plugins use `ctx.native(name, permission, command, input)`. The bridge rejects calls during script loading and hot reload so a failed load cannot change native state. Without scripting, host attachment returns `false`. Native C calls still work.
