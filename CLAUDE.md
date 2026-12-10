# Inlay Architecture

| Area | Design boundary |
|---|---|
| Etch | Own the native GPU UI kernel. Inlay consumes its public C99 API. |
| Declarative UI | `inlay_ui` and `inlay-dev` own TSX, QuickJS-NG, opt-in fine-grained signals, surface-owned declarative routing (`<Router>`/`<Route>`/`<Outlet>`/`<Link to>`), and staged hot reload. Native POD views own idle rendering, `<Sortable>` pointer/touch drags, and interaction cascades. |
| Media & i18n | Native `<Video>` (with synchronized PCM audio timeline, mute/volume/playbackRate/seek), animated GIF/WebP `<Image>` frame deadlines, and `InlayI18n` localization/RTL run in C++ over Etch without JS timers on idle frames. |
| Runtime | The host sets memory and stack budgets for optional QuickJS. Filesystem, OS, opt-in origin-scoped network (`inlay_net_c.h`), and opt-in host-authorized device extensions (`Inlay::inlay_extra` / `inlay_extra_c.h`, default `OFF`) belong to the host and cross explicit bridge APIs. |
| Packaging & Updater | `inlay-dev package` provisions Ed25519-authenticated release bundles (`inlay-dev keygen`/`sign [--delta-from]`) backed by Monocypher 4.0.3. `<inlay/inlay_updater_c.h>` owns the crash-recoverable 3-slot update store, monotonic high-water check, native-floor migration, Staged→Staged unavailable-file recovery, and bounded delta verification; `inlay-release` confirms first-frame startup and optional private `--app-data` JS storage without adding internet transport or JS filesystem access. |
| Markdown | `inlay_doc` produces equivalent CommonMark and GFM parses across UTF-8 chunk sizes. `inlay_view` owns virtualized projection, cross-block selection, streaming scroll, and document diagram caching. |
| Math and diagrams | `inlay_math` owns frame-arena TeX layout. `inlay_diagram` owns Mermaid layout. Both render natively. |
| Portals | A synchronous C99 backend vtable separates host occlusion from geometric visibility. The Windows WebView2 underlay is opt-in. |

[Engineering contract and executable gates](AGENTS.md)
