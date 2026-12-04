# Inlay Architecture

| Area | Design boundary |
|---|---|
| Etch | Own the native GPU UI kernel. Inlay consumes its public C99 API. |
| Declarative UI | `inlay_ui` and `inlay-dev` own TSX, QuickJS-NG, and staged hot reload. Native POD views own idle rendering and interaction cascades. |
| Runtime | The host sets memory and stack budgets for optional QuickJS. Filesystem, OS, and network capabilities belong to the host and cross explicit bridge APIs. |
| Markdown | `inlay_doc` produces equivalent CommonMark and GFM parses across UTF-8 chunk sizes. `inlay_view` owns virtualized projection, cross-block selection, streaming scroll, and document diagram caching. |
| Math and diagrams | `inlay_math` owns frame-arena TeX layout. `inlay_diagram` owns Mermaid layout. Both render natively. |
| Portals | A synchronous C99 backend vtable separates host occlusion from geometric visibility. The Windows WebView2 underlay is opt-in. |

[Engineering contract and executable gates](AGENTS.md)
