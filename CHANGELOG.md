# Changelog

All notable changes to **Inlay** are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html).

> **Versioning Policy**: Day-to-day features, bugfixes, and refactors accumulate under `[Unreleased]` without bumping `INLAY_VERSION_*`, `project(inlay VERSION ...)`, or `INLAY_ABI_VERSION`. Version numbers are bumped only when explicitly cutting a release.

## [Unreleased]

## [0.3.1] - 2026-12-20

Developer preview for Etch 0.3.1 (`INLAY_ABI_VERSION = 2`, `ETCH_ABI_VERSION = 3`). Rebuild native hosts with both SDKs. Rich archives and peers must use schema 6.

- The preview uses a single three-slot update manifest. A store with the old two-slot format fails to open. The updater leaves the files intact. Keep app data separate and provision a new store for this preview.
- Use Etch with table spans and window render results. Desktop releases acknowledge a trial only after submitting a drawable frame. Native plugin calls require string arguments. Omitted or null input still sends zero bytes.
- The live surface owns host action bindings, policies and audit hooks. Each script VM owns its queued requests. Use string action names; embedded NUL bytes no longer match a shorter name.
- Validate replacement and tree runs once per operation. Long documents use native Unicode and NUL checks, including incoming edits.
- Preserve literal list prefixes and leading spaces in Markdown paragraphs. Preserve empty clipboard rows, slider labels and Select status text. Resolve a HoverCard ID to its drawn trigger. Send initial editor and diff ranges once to each replacement script.
- Submit bracketed terminal paste in one write. After the synchronized output timeout, the next frame captures the current screen.
- Install the CLI in a dedicated directory. Upgrades check the installer ownership marker before replacing package files.

- Share offset tables across consecutive plain character inserts. Replay preserves operation IDs, skips erased leaves without outside references and resolves hidden peer cursors together. Long wrapped ASCII paragraphs benefit from the companion Etch update.

- Reject local edits that would leave a mixed rich and tree archive unreadable. Removing a subtree now removes all descendant IDs. Concurrent table edits stay visible when a merge conflicts.
- Rich documents and tree views share one operation log. Use `doc.treeDocument()` for live edits or `treeFromRich` and `richFromTree` for snapshots. Snapshot conversion preserves formatting, images, and tables.
- `createSchema` defines custom blocks and allowed children. Use `RichBlocks` for editable block views. `RichEditor` accepts block tools, shortcuts, and plugins.
- Breaking change. Rich and tree documents share one schema 6 archive and packet version. Use `openDocument(actor, archive).treeDocument()` for a tree. Use `editCells` to change a table in place. All writers and relays must use the same version.
- Group consecutive operation clocks by writer. Store short text edits and undo targets directly. Reopening an ordered edit suffix builds the visible text once and preserves undo, redo and character IDs. Older archives and packets are rejected.
- Editorial shares matching draft text and reuses unchanged storage chunks. It commits both drafts together and offers a retry when storage fails. The development host commits the in-memory update after the file replacement succeeds. It protects invalid storage files against overwrites.
- Merge and split cells in `RichEditor`. Etch lays out merged cells and handles column resizing. HTML preserves spans. Markdown leaves covered cells blank.
- Ordinary edits update the affected text slices and retain deleted slices for undo. Sparse formatting skips plain paragraphs. The undo and redo commands share a single history cursor.
- With `height` set, `RichView` builds blocks for visible and nearby rows on demand. Long documents open in a preview. Typing past the preview threshold keeps the editor active. Click to focus the native editor.
- `compactDocument` removes history from rich-only checkpoints. Documents with structural edits retain the full log so node references stay valid.
- Use `createWindowedGrid` to load editable pages. Selection, validation, commits, and undo use global row numbers.
- Style the slider track, fill, thumb, border, and focus ring. Set hover and active colors independently.
- Hosts can grant native C plugins specific capabilities. Calls require a committed script. Plugins cannot unregister or destroy their host from a callback. `invokeNativePlugin()` and `ctx.native()` use the same dispatch checks and output limits.
- The local MCP server exposes type declarations, previews, and interaction tests.
- Android keeps the current activity and its state when the system font scale changes.
- The [Windows comparison](benchmarks/NSH-COMPARISON.md) reports process time, peak working set, and button latency. The test uses a desktop viewport and omits the fixed wait in NSH standard input mode.

## [0.3.0] - 2026-12-18

Developer preview for Etch 0.3.0 (`INLAY_ABI_VERSION = 2`, `ETCH_ABI_VERSION = 2`). Rebuild the SDK and host together. Rich archives and peers must use schema 3.

- Edit formatted paragraphs directly in RichEditor, with selection-aware tools, checklists, search and replace, rich clipboard, object inspection and anchored undo. Replace externalHistory with onEditCommand and onReplace. Use a single schema 3 for rich archives and packets. Replace duplicated text and scalar IDs with runs and intervals, send individual transactions, and retain gaps in reconnect inventories. Older rich archives are rejected. Index long immutable text in QuickJS-owned buffers and reuse offsets across edits.

- Add optional QuickJS grid and rich document imports, selectable rectangles, editable cells, transactions, replicated edits, presence, source fixtures and the Editorial workspace. Expose Input selection endpoints and programmatic selection.
- Record and replay real window sessions with ordered redraw causes, callback sources, hook-slot tokens and explicit gaps for sensitive inputs. Resolve finite contrast branches across JSX use sites, slots, transparent controls, dialogs and list rows. Report unresolved native paints.

- Add safe-area padding, simulated temperature readings and a search reset to Sensor Monitor.
- Window fixed-width Table body cells horizontally through Etch. Add Up/Down, Home/End and activation to declarative trees. Expose CodeEditor document positioning and change-tracked visible ranges.
- Report clipping ancestors and pointer targets in the inspector. Add test-driver audit, explicit recording, replay and native editor buffer setup. Fix severe contrast on eligible literal text pairs with explicit design fix mode. Combine edits, recheck and rendering via `test --design --fix --matrix`. Sample only whole interior pixels to exclude contrasting neighbors at fractional edges.
- Initialize split and unified diff metadata explicitly for strict Android Clang builds.

- Support two-thumb Slider ranges, vertical rails and Tabs, page adjustments and once-per-gesture `onChangeEnd`. Restore keyboard position on dynamic choice removal and keep global key observers out of the Tab order. Infer numeric callback arguments for indexed JSX choices.
- Add external Combobox filtering, busy/error/empty states, editable queries beyond the original inline buffer, frozen Table columns and source-aware cell clicks. Reject oversized row payloads and support pinning on either side.
- Add DiffView source-line reveal, subscription-based visible ranges for both sides, and dynamically allocated actions and annotations. Report exhausted diff storage.
- Read rendered contrast in the test driver, simulate composition and dragging, validate target size, and resolve inherited literal backgrounds in design checks. Show clipped dimensions, parent layout, keyboard focus and activity counters in the inspector. Add the Review example.

- Restore linking a C99 card consumer with scripting disabled. Expose semantic numeric values and limits in automation queries.
- Run static checks before GPU tests with `inlay-dev test --design`. Report unchecked dynamic spreads and text contrast cases. Refresh embedded test declarations on incremental builds.
- Keep focus attached to radio and toggle values across reordering. Tab crosses a choice group in one step. Reject duplicate values and excessive item sets with diagnostics; preserve explicit empty strings and prevent duplicate field name overwrites. Retain live controls when their state pool grows, and diagnose oversized form submissions.
- Align grouped selection events with TypeScript, clamp slider form values on range changes, and show fine steps. Expose Radio, RadioGroup, mixed checkboxes and invalid choice states through matching Etch headers and the test driver.
- Track only active hover and focus transitions. Keep script failures in test reports and report event callbacks, list refill batches and driver requests separately. Review literal JSX spreads and unnamed controls. Typography and panel-density diagnostics are advisory.
- Fit the sensor monitor and task entry to narrow windows. Development builds require matching Etch sources or SDK.

## [0.2.7] - 2026-12-17

Patch release for Etch 0.2.7. `INLAY_ABI_VERSION` remains `1`.

- Preserve keyed selection across updates, match implicit Option form values to change events, release disabled focus and redirect invalid radio groups to enabled choices. Reset invalid uncontrolled date ranges after constraints change.
- Skip hidden table content and sortable targets. Keep model-backed list and tree identities distinct on reorder, disable row activation consistently and virtualize tall trees without a fixed height. Selection events expose unsafe-integer row IDs as decimal strings.
- Align onSelect declarations and menu documentation with runtime payloads. Share host validation between URL fields and scripts, encode URL components, retain live query iterators, and preserve aliasing in structuredClone.

**Application changes:** Use `String(event.rowId)` when comparing model keys across the JS safe integer boundary. An `Option` without `value` now submits its zero-based source index. Assign unique values if an explicit number would collide with an implicit index.

## [0.2.6] - 2026-12-16

Patch release for Etch 0.2.6. `INLAY_ABI_VERSION` remains `1`.

- Keep menu focus, keyboard selection and activation synchronized across reordering, competing overlays and long lists. Route Escape to the upper layer and restore sheet backdrop dismissal.
- Respect hidden choices, disabled menu and tab parents, and disabled table interaction. Type `Menu.onOpenChange` in the TSX declarations.
- Preserve numeric sorting in wide tables, retain every UTF-16 fuzzy match position and handle longer rich paragraphs without losing runs or links.
- Give inline links one keyboard stop and an accessible name across hoverable spans. Preserve empty string hrefs separately from missing hrefs.
- Reject hostless HTTP(S) form values and whitespace-only required fields. Keep URL query references live and normalize fragments and relative paths.

**Application changes:** With `sortColumn` set, update the sort props in response to `onSort` to accept a request. For `Select` and `Combobox` using `items`, `Form.onSubmit` now returns the same zero-based index as `onChange`. Use explicit `<Option value="...">` entries for string payloads.

## [0.2.5] - 2026-12-15

Patch release for Etch 0.2.5. `INLAY_ABI_VERSION` remains `1`.

- Lift z-index dynamically for popovers, hover cards, selects, date pickers, and menus rendered inside `Modal` or `Sheet`, elevate `Toast` above modal backdrops, register active overlays with Etch, and prevent headless modals from re-consuming Escape after nested overlays close.
- Convert UTF-8 codepoint byte offsets from `etch_fuzzy_match` to JS UTF-16 code-unit indices in `fuzzyMatch`.
- Honor `bindOpen` (`Nf2HasOpen` / `NfOpen`) in `Toast`, `Sheet`, `Menu`, and `TreeItem` so fine-grained signal bindings control initial and subsequent open state consistently.
- Emit `href ?? null` (never `state`) from standalone and inline `<Link onClick>`, expose `ETCH_A11Y_LINK` semantics for both, and accept accessibility `Press` actions on `<Doc>` and inline links.
- Align composable `<Menu>` / `<MenuItem>` with `items` mode: emit `{index, value, label}` with subtree label fallback, expose `MenuItem` / `Disabled` / `Checked` / `Selected` accessibility semantics, and preserve explicit `id` addressing on custom triggers and menu items.
- Delegate declarative `<Terminal ansi / lines>` rendering to `InlayTerminal` so compound emoji clusters and OSC 8 hyperlinks work identically to live host-bound terminals.
- Declare `sortColumn`, `sortDesc`, `onSort`, and table styling props on `TableProps`, and keep blank/non-numeric cells anchored at the bottom in both ascending and descending numeric sorts.

## [0.2.4] - 2026-12-15

Patch release for Etch 0.2.4. `INLAY_ABI_VERSION` remains `1`.

- Preserve explicit numeric `Option` values (including negative, decimal, and safe integers up to `Number.MAX_SAFE_INTEGER`) across `Select`/`Combobox` selection, `onChange`, and `Form.onSubmit`, rejecting non-finite or unsafe numbers at declaration time.
- Clear stale `RadioGroup` values when the selected option is removed from `items` so `required` forms do not submit deleted values.
- Enforce `disabled` consistently across `DatePicker`, `Calendar`, `TimeField`, `ColorPicker`, and `TreeItem`, and exclude disabled fields from `Form` validation, focus redirection, and submission while keeping `readOnly` inputs included.
- Emit a `boolean` payload from `Accordion` and `TreeItem` `onToggle` handlers, support the documented `element` prop on `<Route>`, and expose a strict global JSX signature for `<Math>` without shadowing `Math.*` methods.
- Apply explicit foreground `color` to `Checkbox` and `Toggle` labels (with `Toggle` keeping `onColor` independent of label color) so labels stay readable across theme overrides.
- Send decimal slider steps consistently to `onChange` and form submissions. A playback speed set to `0.65` now saves as `0.65`, including on hosts that use a decimal comma.
- Keep the focused date visible in short windows. Date picker popovers and bottom sheets now scroll to the selected day when opened and follow keyboard navigation across months.
- Include explicitly listed MP4 files in release bundles. The desktop runner reads videos and animated GIF/WebP images from the app bundle after relocation. Packages with video records require an updated runner and native playback requires a decoder-enabled Etch build.
- Report the size and allowed range of rejected release resources instead of treating a valid manifest as malformed.

## [0.2.3] - 2026-12-13

Patch release for Etch 0.2.3. `INLAY_ABI_VERSION` remains `1`.

- Preserve decomposed accents and joined emoji across terminal feed chunks, grid edits, snapshots, selection and search. A joined emoji uses a single wide cell.
- Respect explicit `focusable` on custom containers. Resolve `aria-describedby` IDs to visible text without replacing a field’s current value.
- Lay out video controls beneath the frame, keep the seek track clickable, and report unavailable media or audio through `onError` once per continuous failure. Enable native MP4 preview in the Windows and macOS CLI downloads.
- Apply Mermaid Gantt weekend, weekday and date exclusions to task durations and dependent start times. Keep explicit end dates fixed and diagnose unsupported date formats.
- Correct cardinal forms for Hebrew, Georgian, Filipino, Danish, Kannada, Armenian and Punjabi. Add Welsh, Irish, Icelandic, Slovenian, Romanian, Latvian, Lithuanian, Maltese and Macedonian rules.
- Exercise native video controls in desktop CI and run the TypeScript semantic fixtures with a pinned compiler on Linux.

## [0.2.2] - 2026-12-13

Patch release (`INLAY_ABI_VERSION = 1`), built against the Etch 0.2.2 C99 API.

- Reuse one SDL GPU device across `inlay-dev test --matrix` views while keeping a fresh Etch context, surface, script VM and trace for each view.
- Start the optional Rolldown build during preview startup so it can overlap GPU initialization. Install the result after host bindings and permissions are ready, and close the watcher on startup failure.
- Windows preview and release apps built with the matching Etch SDK can share compatible D3D12 pipelines outside the bundle, including after relocation.
- Windows releases use Etch’s pinned SDL build. Restage on runtime manifest or DLL changes and verify the SDK, extracted CLI, runtime template and packaged application share the same SDL binary.
- Build virtual-list rows for the viewport plus scroll prefetch. Reuse Etch's latest slice without triggering script ticks just to trim the window. Delegate variable row measurement and scroll anchoring to Etch so a jump uses measured heights.

- Resolve focus, focus-within and static rings through one precedence rule. Inputs paint an explicit ring as a sharp native stroke with the requested color and width.
- Flatten the Workbench queue, guide, document and editor and the Settings preview. Detect nested framed groups (`INLAY107`) in design review, respecting controls and independent overlays.
- Let GPU interaction tests wait for native animations with `t.settle(maxFrames?)`. Report frames advanced per driver operation; keep explicit time control for delays and intermediate frames.
- Add `run --headless ... --dpi 1.5` to verify physical-pixel sharpness at the same logical layout size as the desktop app. Paint literal Text backgrounds through the shared box resolver.
- Add the Folio library starter with adaptive navigation, rich table rows, command search, reading preview, empty recovery and undo. Generate and test the editable modules with the CLI.
- Share Etch type metrics, wash/ink pairs, materials and motion roles. Add keyed reveals and deadline-driven notifications and hover cards. Use the same badge ink for inline, standalone and button-hosted badges.
- Add opt-in `check --design` diagnostics, targeted `--fix` with recheck, and native pointer reachability and animation/deadline observations in `inlay:test`. Run independent compact, medium and wide views via `test --matrix` with optional `--reduced-motion`.

- Use UTF-8 process arguments for the Windows developer CLI so projects with non-ASCII names are created and packaged at the requested path.
- Add the bilingual `settings` starter with responsive field layouts, draft preview, validation, cancellation, restore defaults and host-backed saves. Extend shared density metrics to choices, tabs, selectors and sliders, and keep touch targets independent of mark sizes.
- Use the public Select ID for focus, accessibility and automation. Navigate enabled choices by keyboard, preserve text editing in Combobox, and expose state flags and `t.get` in `inlay:test`. Generate test declarations for editors and check them in memory with the SDK.

- Desktop preview and release windows default to integrated, borderless controls and use the actual logical width on the first frame. Use `--system-frame` for native decoration or `--borderless` to include the frame in a PNG. Add `Button tooltip`, focus-aware `Tooltip` anchors, and native `t.hover` / `t.move` test actions.

- Use the same Etch button shell and activation path for simple and compound content. Button and Input share `sm`, `md` and `lg` control metrics. Generate control size and button variant types from the runtime definitions. Unknown button variants and control sizes now raise script errors.
- Add typography roles, responsive `hidden` / `flex` visibility and contrast-aware `text-on-accent`. Resolve `text-fg`, `border-strong`, box `cornerRadius` and explicit Text sizing consistently.
- Validate literal utilities in `inlay-dev check` with the native parser. Add `t.expectInViewport()` and test narrow layouts, the six generated starters, and the authoring examples in `skills/inlay/SKILL.md` and `llms.txt`.
- Ship editable page, row and filter components in Todo. Adapt Palette, Workbench and Counter to compact windows. Building from source requires the corresponding Etch control APIs.

## [0.2.1] - 2026-12-10

Patch release (`INLAY_ABI_VERSION = 1`, built on `Etch 0.2.1` C99 ABI).

- Add one-line prebuilt CLI installers (`scripts/install.sh`, `scripts/install.ps1`) and cross-platform portable binary release workflow (`.github/workflows/release-binaries.yml` for Windows x64, macOS arm64, and Linux x64 with `SHA256SUMS.txt` verification and fresh-host smoke checks).
- Add AI-agent and developer onboarding guides (`llms.txt`, `skills/inlay/SKILL.md`, `docs/API_REFERENCE.md`) synchronized with `src/inlay_surface.d.ts`.
- Add `inlay-dev init --template palette|counter|todo|workbench` multi-template scaffolding, `inlay-dev run` command alias, and runnable `examples/counter` + `examples/todo` starter projects with headless `inlay:test` suites.
- Add opt-in reproducible TSX/QuickJS benchmark harness (`benchmarks/inlay_bench.cpp`, `-DINLAY_BUILD_BENCHMARKS=ON`) covering resting idle, 100K/1M `InlayModel` and TSX `renderItem` virtual lists, 600-cell live dashboard (VDOM, closure Signal, and direct `.map` Signal projection), 20K-word resize, and cold-startup waterfall profiling (`--profile-startup`).
- Optimize reactive signal & UI draw hot paths: zero-slice array batching in `publish_bindings`, stack ASCII conversion for `JS_TAG_INT` text bindings, fast `#RRGGBB`/`#RRGGBBAA` parsing, plain `<Box>` fast draw path (`try_draw_plain_box` preserving `@container` path IDs), and cold-style-gated hover/press/focus queries.
- Eliminate eager throwaway QuickJS runtime creation in `inlay_surface_create()`, start node pools at 64 entries, and share immutable compiled QuickJS bootstrap bytecode across surfaces/cards/HMR reloads (`SharedBootstrapBc`) to cut cold surface creation and idle memory.

## [0.2.0] - 2026-12-10

Minor release (`INLAY_ABI_VERSION = 1`, built on `Etch 0.2` C99 ABI).

- Harden `InlayTerminal` ConPTY/POSIX PTY lifecycle (safe non-blocking reader/writer shutdown, thread-safe resize/title/hyperlinks, UTF-8/wide-cell bounds, bracketed paste injection guarding, and C99 ABI struct-size checks) and `InlayCardHost` sandbox isolation (per-document multi-slot card routing, strict capability gating, and memory/action budgets).

- Accelerate Ed25519 bundle SHA-256 verification on macOS and iOS with Apple CommonCrypto (`CC_SHA256`) and harden Android Java dependency caching in CI.

- Add sandboxed, streaming-aware interactive TSX / Ed25519 signed-bundle card host (`<inlay/inlay_cards_c.h>`, `src/inlay_cards.cpp`, `InlayCardHost`, `inlay_card_host_create`, `inlay_card_host_attach_doc_view`, `inlay_card_host_bind_surface`) for `InlayDoc` fenced code blocks (`inlay-card`/`inlay-tsx`), backed by capability-isolated child surfaces (`InlaySurfaceDesc::sandbox`), measured intrinsic height (`InlaySurfaceViewDesc::fit_height`), atomic signed-bundle loading (`inlay_surface_load_signed_bundle`), LRU eviction, explicit action allowlists + audit hooks, and D3D12/Vulkan regression tests (`tests/cards_tests.cpp`).

- Fix GCC `-Werror=format-truncation` buffer sizing in `src/inlay_ui_widgets_pickers.cpp`, macOS Clang `-Wc++11-narrowing` in `tools/inlay_release_services.h`, dynamic `.d.ts` buffer sizing in `tests/workbench_features_tests.cpp`, headless reduced-motion override restoration in `tests/ui_tests.cpp`, and transient Maven retry resilience in `.github/workflows/ci.yml`.

- Add production terminal emulator & native PTY engine (`<inlay/inlay_terminal_c.h>`, `src/inlay_terminal.cpp`, `src/inlay_terminal_win32.cpp`, `src/inlay_terminal_posix.cpp`, `src/inlay_terminal_stub.cpp`) with VT100/xterm-256color/truecolor state machine, DECSTBM scroll regions, alternate screen (1049), DEC private modes (DECCKM/DECAWM/DECTCEM/bracketed paste/mouse reporting), UTF-8 wide CJK/Emoji cell layout, OSC 0/2 titles, OSC 8 hyperlinks, scrollback ring with viewport offset and search, selection text extraction, native non-blocking Windows ConPTY and POSIX `openpty`/`fork` PTY backend, and zero-copy `inlay_terminal_bind()` integration with `<Terminal>`.

- Fix `inlay_terminal_snapshot_default()` selection highlight default (`etch_color_theme_auto()`) so `<Terminal>` selections render visibly without manual override, synchronize `src/inlay_surface.d.ts` with runtime `<Terminal>` props and opt-in network globals (`fetch`, `Headers`, `Response`, `RequestInit`, `AbortController`, `AbortSignal`, `WebSocket`), and silence CMake 4 `CMP0207` normalization warnings in `cmake/InlayWindowsRuntime.cmake`.

- Add opt-in compile-time fine-grained reactivity (`"use signals";` TSX directive) with automatic reactive JSX prop/text-child lowering, `untrack`, `onCleanup`, `<Show>` (both boolean-gated structural and `keepMounted` visibility), and `<For>` keyed list scoping. Extend native fine-grained signal bindings to cover `cls`/`style`, `bg`/`color`/`borderColor`, `opacity`, `width`/`height`, `disabled`/`checked`/`open`/`visible`/`hidden`, and numeric `value`/`progress` with `live_active_mask` style precedence parity, auto-local event flushing (without requiring `batchSignals`), sound `SubtreeCache` invalidation on fine-grained mutations, and strict static-props caching (`__inlay_static` compiler-emitted constants only).

- Add signed Ed25519 application bundles (`inlay-dev keygen`, `inlay-dev sign [--delta-from]`, `inlay-dev package --key/--app-id/--version`) backed by vendored Monocypher 4.0.3, crash-recoverable 3-slot atomic update store with monotonic high-water verification, native-floor migration, Staged→Staged unavailable-file supersession (`<inlay/inlay_updater_c.h>`), bounded host-owned loopback `/update.delta` receipt (`--update-port`), and durable private JS `localStorage` (`--app-data`) confirmed only after first rendered frame.

- Add optional, default-off `Inlay::inlay_extra` host-authorized device extension (`-DINLAY_ENABLE_EXTRA=ON`, `<inlay/inlay_extra_c.h>`, `inlay:extra` ESM module) providing capability-gated share sheet (with explicit `presentation_requested`/`target_selected`/`completed` outcomes), leased photo/file picking (`releasePick`), validated deep-link/push-token handoff, local notifications, and biometric authentication without touching core `inlay` binary/memory footprint when disabled, plus opt-in stock mobile host wiring (`-DINLAY_MOBILE_EXTRA_HOST=ON` + explicit `INLAY_MOBILE_EXTRA_CAPABILITIES`).

- Add surface-owned declarative routing (`<Router>`, `<Route>`, `<Outlet>`, `<Link to>`, `useRouter`, `useParams`), nested route guards with cycle protection, C99 deep-link/history APIs (`inlay_surface_set_route_callback`, `inlay_surface_push_deep_link`, `inlay_surface_replace_deep_link`, `inlay_surface_move_history`), transactional HMR history preservation, focus restoration, native `NavigationStack` transitions, and Web hash-history synchronization.

- Native video with project-authorized local MP4 assets, play/pause, looping, seeking, and accessible controls. Animated GIF/WebP images follow native frame deadlines; pausing them does not start a JavaScript timer. Embedded audio follows the video timeline; mute, linear volume, seeking and playback rate are applied natively. Unsupported output is reported rather than silently ignored.

- Add native `<Sortable>` and `<SortableItem>` lists with controlled `onReorder` requests, grouped pointer transfers, FLIP drop handoff, in-list Alt+arrow reordering, and touch long-press / scroll-takeover separation.

- Add native `<Calendar>`, `<DatePicker>`, and `<TimeField>` widgets with Gregorian leap-century validation, localized month/weekday catalogs, desktop popover / touch bottom-sheet adaptation, and explicit TSX CSS Grid placement utilities (`col-start-*`, `-col-start-*`, `row-start-*`, `-row-start-*`, `grid-flow-dense`).

- Add opt-in fine-grained reactive primitives (`createSignal`, `useSignal`, `createMemo`, `createEffect`, `useSignalEffect`, `batchSignals`) with native leaf `bindText` / `bindValue` patching that skips full tree rebuilds and preserves zero-JS idle frames.

- Snapshot `useState` and `useReducer` hooks as a single shared data graph across HMR reloads, preserving cross-hook aliases, cycles, Map/Set keys, and shared typed-array backing stores without invoking live accessors.

- Route native file-dialog results to the requesting QuickJS VM via per-VM Etch file-dialog inboxes, preserving host default inbox isolation across script replacement and teardown.

- `dispatchCommand` refuses full callback queues before recording recent commands and preserves FIFO ordering across frames and callback reentry.

- Embed the Inlay version in the iOS host Info.plist and reject explicitly missing app bundles at configure time.

- Export an opt-in browser app and its declared notices as `inlay-web.zip` with the `inlay_web_export` build target.

- Add a runnable 10,000-probe Sensor Monitor example using supported state hooks and a virtual list.

- Add an opt-in Emscripten target and a real-browser interaction check for the generated Palette on Etch WebGPU.

- Explicit `--renderer` selections in the preview, test host and packaged runner no longer silently use a different backend from `SDL_GPU_DRIVER`.

- Portable desktop apps retain the linked Etch notice files and the vendored MD4C and QuickJS-NG licenses. A missing SDK notice blocks packaging, not development.

- Directory test runs include JS, JSX and TS suites alongside TSX, including the generated starter interaction test.

- Package the application entry, its static imports and explicit `inlay.release.json` resources. Unused tests and assets no longer enter release bundles; the development server still watches the project.
- Fix macOS runtime staging so CMake can locate the .app launcher before relocating its libraries.

- `inlay-dev init` now creates a filterable color notebook with two application files and a runnable interaction test. The former multi-panel starter lives in `examples/workbench`.

- Add read-only `inlay-dev check` for real TypeScript diagnostics on the source TSX. Static host declarations power `types`, preview and checking without booting a graphics context for tooling; JSON types come from the imported file.

- Consolidate builtin tag aliases, JSX globals and plain factories in a private compile-time catalogue. Choice controls now use its direct native parse/draw registrations; their public names, behavior and ABI are unchanged.

### Added

- Hosts can opt into origin-scoped streaming HTTP and WebSocket access with the network plugin and `inlay.json` network permissions.

- Package a desktop TSX project and its assets as a standalone Windows application, macOS app bundle, or Linux AppDir with `inlay-dev package` on the target platform.

- Build TSX applications with project-local Rolldown and npm packages. Runtime errors and console stacks identify the original source file, line, and column.

- Run interactive TSX application tests on a headless GPU with `inlay-dev test`. The `inlay:test` module drives input and queries accessibility nodes. Use `--trace --json` for frame and memory measurements.

### Changed

- Split form widgets and the surface lifecycle into dedicated compilation units within the UI runtime.
- Overlap Wasm runtime startup with app bundle fetching in the browser preview host.

### Fixed

- Stop a recreated Android activity from being closed by a dying prior SDL activity instance, and release unhandled Android Back input back to the system.
- Keep host page keyboard focus intact when an embedded browser preview starts.
- Widen the wall-clock timing margin in the 65-toast preservation test in `tests/ui_tests.cpp` (`durationMs={600}` with elapsed-time sleep) to eliminate CI scheduler jitter flakes on macOS runners.

## [0.1.3] - 2026-12-07

Patch release (`INLAY_ABI_VERSION = 1`, built on `Etch 0.1` C99 ABI).

### Added

- Add `InlayI18n` localization catalog (`inlay_i18n_*`, `inlay_surface_load_locale_json`, `inlay_surface_set_locale`, `inlay_surface_set_ui_strings`), table-driven CLDR cardinal plurals (including Romance `many` at 1,000,000 and South Slavic fractional rules), OS number/date formatters, first-class `.json` ES module imports with ambient `.inlay/inlay-json.d.ts` declarations, logical CSS utilities (`ps-*`/`pe-*`/`ms-*`/`me-*`/`start-*`/`end-*`), custom `fontFamily` registration (`inlay_surface_register_font`, `inlay_surface_load_font_file`), and `aria-*` / `role` accessibility props.
- Add `.inlaybundle` v2 (`"INLY"`, 52-byte header) with built-in zero-dependency FIPS 180-4 SHA-256 integrity verification, packaged static `RecordImage` assets (lazy GPU decode fallback for `<Image src>`), and packaged `RecordFont` assets (auto-loaded via `etch_load_font_memory` and registered by relative path and filename stem).
- Inject uniform `window.__inlayPostMessage` bridge across all five native Portal backends (WebView2, macOS WKWebView, iOS WKWebView, Linux WebKitGTK, and Android WebView), and wire disk-backed `localStorage`, file-based image loading, and debug-only `INLAY_DEV_SERVER_URL` HTTP bundle pulling (`/app.inlaybundle` + `/health`) in `platforms/shared/mobile_host.cpp`.

### Changed

- Name internal layout direction states, separate form reset keys and editor completions from field names, and type the invariant verifier's source inspection results.
- Redesign TSX rendering around lazy top-down VNode resolution (`<Ctx.Provider>` JSX children, `<ErrorBoundary>` JSX children, true descendant-skipping `memo`, post-layout `useEffect`, and HMR-preserving `useReducer`).
- Harden JS runtime with non-fatal runtime error isolation, WHATWG timer argument forwarding and negative/undefined delay clamping, OS CSPRNG `crypto.randomUUID` / `crypto.getRandomValues`, expanded TypeScript stripping, and host `localStorage` key enumeration.
- Upgrade `<Modal>`/`<Popover>` focus trapping and responsive widths, dynamic-pool `<Form>` validation (email/number/url/UTF-8 NFA `pattern`) with uncontrolled defaults, searchable `<Combobox>` filtering, persistent-hue `<ColorPicker>` with editable hex and keyboard navigation, `<NavigationStack>` safe-area deduplication and RTL swipe support, and clickable `<Swipeable>` action trays with symmetric scroll-axis lockout.
- Stage `INLAY_IOS_APP_BUNDLE_FILE` as `app.inlaybundle` in `platforms/ios/CMakeLists.txt` (avoiding self-dependency when already targeting `app.inlaybundle`) and disable cleartext traffic in release Android builds (`src/main/AndroidManifest.xml`), allowing cleartext only in `src/debug/AndroidManifest.xml`.
- Restore the zero-allocation `NativeVNode` fast path in `__inlay_resolve` via `globalThis.__inlay_vnode_clean`, relocate native memo subtree caching into `src/inlay_ui_hmr.cpp`, enforce the 6,200-line module guardrail on `src/inlay_ui.cpp`, consolidate `InlayPortalHostHooks` into `src/inlay_portal_mobile.h`, and lift hardcoded caps across `<Menu>`, `<Tabs>`, `<DockSpace>`, `<RadioGroup>`, `<ToggleGroup>`, composable `<Table>`, Mermaid diagrams, and `inlay-dev` while skipping idle per-frame `<Table>` cell re-hashing.
- Expand `tools/verify_inlay_invariants.py` (and `--mutate-selftest`) to 7 bounded model checks covering `CoreNodeExtra` structural relocation completeness, `InlayModel` ring-buffer scroll replay, `InlayI18n` open-addressing and dual-catalog merge atomicity, and Portal `extract_origin` WHATWG authority/port invariants.

### Fixed

- Bound HTML table copies to the selected cells and preserve literal backslashes and pipes in HTML-derived tables. Preserve list continuation text across copy formats, restore Markdown indentation when its item marker is copied, and retain hard line breaks in HTML copies.
- Preserve hoisted host VNode immutability during `__inlay_resolve`, defer post-layout `useEffect` flushes during pre-layout `inlay_surface_dispatch`, isolate throwing effects/cleanups and due timers so sibling effects and timers are never stranded or starved, and remove the non-CSPRNG SplitMix64 fallback from `crypto.randomUUID`.
- Canonicalize project root and candidate paths (`GetFinalPathNameByHandleW` / `realpath`) in `inlay-dev`'s image path-traversal guard to block symlink/junction escapes, make `inlay_surface_load_locale_json` transactional across host and live catalogs, preserve BCP-47 private-use tags like `en-x-a`, and preserve class methods named `abstract()`.
- Re-lookup `UncontrolledControlSlot` and `SelectStateSlot` safely across custom `<SelectTrigger>`/`<Option>` child draws, prevent exiting `<Select>` option rows and stale focused rows from clobbering clicks or keyboard-highlighted selection, rebuild `<Combobox>` filtered options before evaluating same-frame Enter submission, decode full UTF-8 codepoints in the Form NFA pattern matcher, honor local `dir="ltr"` subtrees on `<NavigationStack>`, and require symmetric horizontal capture threshold on `<Swipeable>`.
- Close Linux WebKitGTK `"decide-policy"` origin-allowlist bypass and add `"inlay"` script messaging + navigation/postMessage parity on macOS (`-fobjc-arc`) and GTK, prevent non-mock `inlay_portal_post_message` loopback, and scale Android Portal bounds/corner radius by display density while allowing synchronous main-frame POST navigation when approved.
- Harden Portal security, lifetimes, and cross-platform parity: terminate `extract_origin` authority scans on `'\\'` and canonicalize numeric ports (`80`/`443`), synchronize Android navigation policy snapshots across UI and SDL threads, allowlist `http`/`https`/`mailto` before opening `INLAY_PORTAL_NAV_OPEN_EXTERNAL` across all five backends, keep `WebView2Loader.dll` out of COM `Release()` teardown, use `PostWebMessageAsJson` on WebView2, sink GTK `WebKitWebView` floating refs, and wire GTK/macOS/Android Portal options, zoom/history/key modifiers, and `find_in_page` bridge parity.
- Fix recursive `inlay_ui_draw_node` dangling-pointer UAFs in `<Form>`, `<CodeEditor>`, `<Menu>`, `<DockSpace>`, and `<Sheet>`, relocate all `CoreNodeExtra` fields in `capture_presence_snapshot`, guard `<ErrorBoundary>` subtrees in `inlay_ui_store_memo_native`, guard `inlay_doc_view_copy_markdown` revision/bounds and `inlay_doc_view_copy_plain_text` UTF-8 truncation, fix `<DiffView>` partial-OOM capacity commits, dark-mode cache keying, and UTF-8 word-diff boundaries, and fix QuickJS exception propagation, `memo()` shared-VNode cloning and local `<Ctx.Provider>` tracking, post-layout effect gating, `TextEncoder`/`TextDecoder` UTF-8 accuracy, `<Text onClick>`, `focusRingColor` / `ring-*` rendering, LRU eviction across six widget caches, `.inlaybundle` v2 packer/loader parity and atomic font reloads, and `platforms/shared/mobile_host.cpp` storage atomicity, JSON surrogates, JNI local refs, and chunked HTTP framing.
- Reacquire `NativeVNode` slots by index and retain children across `JS_HasProperty` in `__inlay_vnode_clean`, refresh `<DiffView>` highlight/marker theme colors without destroying unsynced editable buffers, dynamically grow active LRU widget slots (e.g. 65+ simultaneous timed `<Toast>` instances) while evicting only inactive entries, parse `disabled` before `<Text>` early returns and dispatch hover-only `<Text onHover>` passively, use actual written UTF-8 byte lengths in `<Doc onSelectionChange>`, distinguish unset vs explicit `ring-0` / `focus:ring-0`, clamp `InlayModel` move bounds consistently with the formal verifier, track and destroy pending Android popup WebViews, snapshot Portal state/message callbacks with their `user_data` under `policy_mutex`, preserve explicit `:0` Portal origins with a `-1` default-port sentinel, harden `mobile_host.cpp` `Transfer-Encoding` token validation and framed response completion without waiting for EOF, open POSIX `inlay-dev` image files with `O_NONBLOCK` and reject literal backslashes before bundle path joins, and stage iOS bundles with `VERBATIM`.
- Retain `NativeVNode` keys and reacquire slots by index across object-key coercion in `build_node`, protect previous-frame slots in `inlay_ui_lru_acquire_slot` and dynamically grow active `<DiffView>` caches, reset timed `<Toast>` state immediately when `open` becomes `false` during exit animations, gate `<Text onFocus>` focusability on `!disabled`, dispatch hover transitions passively for inline rich-text `<Text onHover>` spans, snap truncated `inlay_doc_view_copy_markdown` / `inlay_doc_view_copy_html` buffers to UTF-8 codepoint boundaries, apply `focus:ring-0` / `ring-0` and `border-0` to `<Input>` focus glow and border width, require `isForMainFrame()` on Android popup proxy navigation/error callbacks, snapshot `allow_new_windows` inside the same `policy_mutex` lock as `on_navigate`, and reject folded/colon-less HTTP headers while scanning chunked dev-server responses incrementally in O(N) in `platforms/shared/mobile_host.cpp`.
- Distinguish `src_line_start` from `new_blk` in `inlay_doc_view_copy_markdown` so soft-wrapped continuation selections emit no spurious list bullets and preserve continuation prefixes, read `doc->ast_text` via `block_code_str` for synthetic `INLAY_TABLE` and synthetic block copies in `inlay_doc_view_copy_markdown` and `inlay_doc_view_copy_html`, and clear/suppress inherited click and hover span state under `<Text disabled>` and disabled `<Link>` in `collect_rich_spans_rec`.
- Fix Apple CoreFoundation `kCFNumberFormatterUseGroupingSeparator` identifier, validate ISO language codes before creating `CFLocaleRef` (falling back to `en-US` on unknown tags), and guard `format_canonical_decimal` with `#if !defined(__APPLE__)` in `src/inlay_i18n.cpp`, include `<arpa/inet.h>` in POSIX `tools/inlay_dev.cpp`, avoid `-Wbitwise-instead-of-logical` in `tests/ui_tests.cpp`, fix `const char*` `user_data_path` handling in GTK and macOS Portal backends, remove GNU `?:` extension under `-Wpedantic -Werror` in `src/inlay_portal_macos.mm` and deprecated `keyWindow` branch in `src/inlay_portal_ios.mm`, search `CMAKE_PREFIX_PATH` with `NO_CMAKE_FIND_ROOT_PATH` when cross-compiling `SDL3::SDL3` in `platforms/ios/CMakeLists.txt`, forward `VCPKG_INSTALLED_DIR` in `cmake/check_downstream_consumers.cmake`, and run Linux CI CTest under `xvfb-run` with auto-discovered Lavapipe ICD plus Android `javac` `kotlin-stdlib` classpath.

### Removed

- Remove legacy non-core GenUI, DTCG token, streaming, and SVG/MathML export APIs under the 0.x preview architecture policy, enforced by `cmake/check_repo_guardrails.cmake`.

## [0.1.2] - 2026-12-06

Patch release (`INLAY_ABI_VERSION = 1`, built on `Etch 0.1` C99 ABI).

### Added

- Add native mobile safe-area and keyboard spacing utilities, touch targets, and touch-aware hover styling.
- Add SafeArea, PullToRefresh, BottomTabBar, and NavigationStack, plus mobile input props, long presses, haptics, and reactive inset and back-button hooks.
- Native WKWebView underlays on iOS and WebView underlays on Android, with platform-specific CMake switches and desktop stubs.
- Transactional mobile bundle loading, a public TSX transpiler, and surface and image cache trimming.
- `inlay-dev bundle` and `inlay-dev serve` for packaging apps and serving updated bundles to mobile development hosts.

### Fixed

- Mark non-interactive layout and display containers (`Box`, `Row`, `Col`, `Card`, `Badge`, `Kbd`, `Spacer`, `Divider`, `Tooltip`, `Avatar`, `Skeleton`, `Progress`, `Presence`, and text layout wrappers) with `ETCH_HITBOX_PASSIVE` so child containers and decorations inside clickable parents never steal clicks, press animations, or custom titlebar dragging.
- Stop `<Icon>`, `<Svg>`, and icon-backed `<Image>` elements from stealing pointer clicks from parent buttons or from their own styled wrapper box, and honor `pointer-events-none` on icons.
- Propagate unconsumed click, double-click, and right-click events from child `<Box>` elements to interactive ancestors unless `stopPropagation` (or an inherently consuming control such as `<Button>` or `<Tab>`) stops propagation.
- Fix single-line `<details>` body projection and HTML export, `<details>` toggle freezing inside unclosed code fences, and quoted HTML attribute scanning in Markdown parsing.
- Track portal pointer-down state unconditionally while disabled, validate portal history steps and poll batches before committing side effects, clear stale title/favicon state on `inlay_portal_load_html`, and avoid callback-induced history UAF during `go_back`/`go_forward`.
- Reject overflowed DTCG token paths without resetting to root, validate Gregorian dates in Mermaid `gantt`, guard `timeline` period overflow and unclosed `classDiagram` blocks, clamp TeX `\!` negative spacing, and guard staged HMR haptics, stream cursor bounds, disabled `<Box>` propagation, and `localStorage` quota/NUL edge cases.

### Performance

- Index `InlayStream` item IDs with an open-addressed O(1) hash table for upsert, lookup, and JSON import.
- Index `InlayDoc` anchors with an O(1) hash table and lazy in-place heapsort preserving sorted `inlay_doc_anchor_at` queries.
- Replace O(N^2) Mermaid mindmap child scans with O(N) linked child lists.

### Refactored

- Unify duplicated heap arenas (`InlayHeapArena`), bounded text/XML writers (`InlayTextBuf`), RFC 8259 JSON scanner primitives (`InlayJsonScanner`), UTF-8 validation (`inlay_is_valid_utf8`), Base64 encoding, portal history stepping, and QuickJS timer/value helpers across `src/`.
- Add `tests/property_invariants_tests.cpp`, bounded model verifier `tools/verify_inlay_invariants.py`, and project skill `.agents/skills/verify-inlay-invariants/SKILL.md`.

## [0.1.1] - 2026-12-06

Patch release (`INLAY_ABI_VERSION = 1`, built on `Etch 0.1` C99 ABI).

### Fixed

- Keep the static Inlay package linkable in Windows applications that set `BUILD_SHARED_LIBS=ON`.
- Refresh declarative document search results as Markdown streams in or is edited.
- Clear a document search selection when its query is removed or has no matches.
- Resolve long Markdown reference labels without truncating their normalized keys.
- Preserve Markdown block ordering and source ranges through deeply nested quotes and lists.
- Resolve Markdown reference links when their definitions arrive across separate appends.
- Keep visible `VirtualList` windows independent when multiple lists refill in one frame.
- Update container queries inside memoized components when the measured container width changes.
- Preserve in-memory and host-backed `localStorage` when hot reload rejects a candidate.
- Stage host writes, command changes, and native dialog requests during initial script loading and replacement, and retain the active view and pending work if the candidate fails.
- Resolve staged actions against current host bindings and policy in commit order.
- Include the standard declaration used to parse diagram coordinates.

### Performance

- Reuse search results from the unchanged prefix of a streaming document.
- Reveal declarative document search results in the same frame and reuse the native view's selection state.
- Scan Markdown view searches in word-sized groups and avoid rechecking long repeated prefixes.
- Collect small timer batches in one scan and dispatch by slot while preserving cancellation and next-frame scheduling.
- Append Markdown AST siblings in constant time and evaluate prefix freezing in one pass over projected blocks.
- Accumulate Mermaid crossing-reduction scores in one pass over virtual edges per sweep.
- Traverse outgoing Mermaid edges directly during cycle detection and rank assignment, and place rank members in layout order.
- Index Mermaid node IDs during parsing to avoid scanning previously parsed nodes.
- Advance through Markdown list items as document rows are prepared, avoiding repeated prefix scans on reflow.
- Reuse frozen Markdown rows, plain text, and measured heights across streaming appends.
- Reuse completed rows within a streaming Markdown code fence, including syntax state, plain text, and measured heights.
- Index Markdown reference labels so parsing, native projection, and HTML export resolve links without scanning the full definition list.
- Resolve each native error boundary directly from its root node during TSX drawing.
- Recycle ANSI terminal rows during parsing and fingerprint terminal input when publishing the native tree.
- Continue native ANSI terminal decoding from the previous screen when the published log only appends bytes.
- Add block-only Markdown scanning, word-parallel UTF-8 scanning, and blank-line segment flushing to speed up one-shot and streaming CommonMark parsing.
- Bucket Mermaid diagram vertices by rank in linear time and fast-path single-line label measurement during Sugiyama layout.
- Tag pure static TSX subtrees bottom-up and wrap static hosts in Etch cached layout scopes so unchanged UI frames skip per-node re-emission.
- Represent TSX virtual nodes as runtime-pooled native QuickJS objects with pre-interned atoms, separate-key JSX lowering (`__jsxk`), and lazy standard-global bootstrapping.
- Compare inline Markdown with the retained document on tree-revision changes and drop the full-string hash during TSX publication.
- Mark frame-arena virtual-list row text static so Etch reuses its static text and deferred accessibility paths.

### Refactored

- Share JSON escape decoding across GenUI, streams, and design tokens, and reuse hexadecimal digit parsing for style colors.

### Documentation

- Reduce the architecture brief to subsystem boundaries and link to the engineering contract for verification.
- Streamline `README.md` with an inline TSX example, Mermaid architecture diagram, and documentation map, add the `docs/QUICKSTART.md` 5-minute guide (`inlay-dev` + C/C++ embedding), and remove brittle hardcoded capacity numbers from `AGENTS.md`, `CLAUDE.md`, and `docs/CONSUMER_UI_AUTHORING_SPEC.md` in favor of source constants and automated tests.

## [0.1.0] - 2026-12-03

Initial public baseline release of **Inlay `0.1.0`** (`INLAY_ABI_VERSION = 1`), built strictly on top of **`Etch 0.1`**'s public C99 ABI (`SameMinorVersion` compatibility).

### Added

- **Built-in Zero-Node TSX/JSX Transpiler & QuickJS-NG Reactive Core (`src/inlay_ui*.cpp`, `third_party/quickjs-ng`)**:
  - Optional sandboxed QuickJS-NG runtime (`INLAY_ENABLE_SCRIPT=ON`) with zero `std`/`os`/filesystem/network globals, configurable memory/stack budgets, soft `4 ms` frame-budget telemetry (`InlaySurfaceStats::slow_ticks`), and `100 ms` default hard infinite-loop watchdog (configurable up to `5,000 ms`).
  - Zero-dependency, line-number-preserving TSX/JSX transpiler supporting fragments, spread override ordering, TypeScript type erasure, `[export] [const] enum` IIFE lowering, class constructor parameter properties, and sandboxed in-memory ES module imports (`inlay_surface_register_module`).
  - Keyed and call-path-scoped Hooks (`useState`, `useRef`, `useMemo`, `useCallback`, `useEffect` with automatic unmount cleanup), `WeakMap`-backed anonymous function component isolation, keyed `memo()` native POD subtree caching (`inlay_surface_memo_reused_nodes`), `<ErrorBoundary>` render and event isolation, first-class JS closures, single-tick event batching, and zero QuickJS execution on idle frames.
  - Typed host interop: synchronous `action(name, payload)` with permission policies and audit hooks (`inlay_surface_set_action_policy`, `inlay_surface_set_action_audit_hook`), cancellable Promise-based `request(name, payload)` async actions, `InlayInbox` worker-to-owner thread queue, `InlayModel` million-row host data binding with range notifications, `InlayStream` structured AI conversation stream with strict UTF-8 4-byte carry and resumable cursors, verifiable Generative UI schema validation (`inlay_genui_*`), W3C DTCG Design Token theme import/export (`inlay_tokens_*`), and live `.d.ts` declaration export (`inlay_surface_export_dts`).

- **Composable Headless Consumer UI & Zero-Idle-JS Utility Styles/Cascades (`src/inlay_ui_style.cpp`, `src/inlay_ui_draw.cpp`, `src/inlay_ui_widgets_*.cpp`)**:
  - Full Etch styling parity from declarative views: multi-layer and inset shadows (`elevation`, `shadow`/`shadows`, `insetShadow`), multi-stop Oklab gradients, optical `backdropBlur` vibrancy, continuous corners, per-corner radii, per-side borders, blend modes, alpha masks, OpenType flags, and 2D affine transforms/transitions.
  - Full Flexbox and 2D CSS Grid layout (`gridCols`/`gridRows` track templates including `px`/`fr`/`auto`/`%`/`minmax()`/`repeat(N, ...)` and responsive `repeat(auto-fill|auto-fit, minmax(...))`), CSS `relative`/`absolute`/`fixed`/`sticky` + `scrollWithParent` + four-edge `inset` positioning (including negative offsets), `items-baseline`/`self-baseline`, and viewport/container-query breakpoints (`sm:`..`xl:`, `@sm:`..`@lg:`).
  - Native C++ zero-JS-tick interaction cascades (`hover:`, `active:`, `focus:`, `dark:`, `group-hover:`, `group-active:`, `focus-within:`), cascading container text style inheritance, and persistent 2-way utility style caching.
  - Headless composable compound widgets and micro-primitives: `<Tabs>`+`<Tab>` (with automatic `heroId` spring-gliding indicator), `<Select>`/`<Combobox>`+`<Option>`/`<SelectTrigger>`, `<DropdownMenu>`+`<MenuItem>`+`<MenuSeparator>`, `<Table>`+`<TableHeader>`/`<TableRow>`/`<TableCell>`, `<InputGroup>` + bare `<Input>`, headless `<Dialog>`/`<Modal>`, `<Popover>`, `<Tooltip>`, `<HoverCard>`, `<DockSpace>`/`<DockPane>`, `<Split>`, `<Tree>`/`<TreeItem>`, `<Accordion>`, `<Form>` with grouped validation and assertive A11y announcements, `<Toast>`, `<Skeleton>`, `<Avatar>`, `<Kbd>`, `<Badge>`, `<Progress>`, `<Slider>`, `<Toggle>`/`<Checkbox>`/`<RadioGroup>`/`<ToggleGroup>`, `<ColorPicker>`, mixed inline rich `<Text>` (`<Span>`, `<b>`, `<i>`, `<u>`, `<s>`, `<code>`, `<Kbd>`, `<Link>`, inline `<Icon>`), `<SelectionGroup>` cross-block text selection, dynamic variable-height Fenwick-tree `<VirtualList>`, 70 built-in Lucide `<Icon name="..." />` glyphs, and `<Svg>` with bounded LRU GPU slot recycling (`etch_unregister_icon`).

- **2D GPU `<Canvas>` Vector Escape Hatch & Velocity/FLIP Motion (`src/inlay_ui_canvas.cpp`, `src/inlay_ui_widgets_overlays.cpp`)**:
  - Dual-mode 2D GPU `<Canvas>` supporting declarative JSX sub-primitives (`<CanvasLine>`, `<CanvasPolyline>`, `<CanvasArea>`, `<CanvasBezier>`, `<CanvasPath>` with `fillRule`/`strokeCap`/`strokeJoin`/`strokeDash`, `<CanvasPolygon>`, `<CanvasRing>`, `<CanvasRect>`, `<CanvasCircle>`, `<CanvasText>`, `<CanvasIcon>`, plus `<Canvas.*>` namespace syntax) and build-time imperative `onPaint={(ctx, view) => ...}`, replayed from flat POD command pools on Etch's frame arena at zero idle JS ticks with Frame-1 `viewBox` mapping and normalized pointer coordinates.
  - Motion primitives wired directly to Etch: `heroId` shared-element glides, `animateChildren` container-level auto-FLIP, `<Presence>` exit transitions with automatic conditional-unmount subtree snapshot replay, physics `<Sheet>` drawers with snap detents and flick-to-dismiss velocity inheritance, and interruptible momentum `<Swipeable>` containers with rubber-band clamping and reveal action trays.

- **Elastic Restraint Pools & Transactional `< 2 ms` HMR + `inlay-dev` CLI/Inspector (`src/inlay_ui_hmr.cpp`, `src/inlay_ui_inspector.cpp`, `tools/inlay_dev.cpp`)**:
  - Small-start geometric pools (`inlay_grow_pod`) across `InlaySurface` (`nodes`, `text`, `async_actions`, `<Input>` edit buffer up to `1 MiB`, `slots`, `timers`, `select_states`, `form_states`, `container_widths`, `memo_cache`, and `uint32_t` item counts) keeping idle memory lean (`< 10 MB` typical above Etch) with generous safety ceilings and zero hardcoded deadlocks.
  - Transactional staged HMR (`RebuildTreePools`) validating compilation, module initialization, and initial `render()` before committing live state, preserving JSON state, measured `@container` widths, live timers, and active UI on candidate syntax/runtime errors with `< 2 ms` median engine reload.
  - Standalone `inlay-dev` zero-Node TSX HMR host with multi-file watch, automatic `.inlay/inlay-env.d.ts` + `tsconfig.json` syncing, disk-backed `localStorage` persistence, headless screenshot capture, consumer UI showcase (`--demo`), and built-in `F12` Declarative Node Inspector overlay (`inlay_surface_inspector_overlay`).

- **Streaming Markdown, Native LaTeX Math, Mermaid Diagrams, DiffView, Terminal & Native Portal Bridges (`src/inlay_doc.cpp`, `src/inlay_view.cpp`, `src/inlay_math.cpp`, `src/inlay_diagram.cpp`, `src/inlay_image_loader.cpp`, `src/inlay_portal*.cpp`, `third_party/md4c`)**:
  - Streaming CommonMark + GFM document engine powered by pure-C `third_party/md4c` with 4-byte UTF-8 carry, incremental prefix freezing, byte-by-byte streaming equivalence, O(delta) trailing-fence updates, source range edits/revisions/anchors, sticky-bottom streaming scroll, virtualized long-document views, unified cross-block selection and plain-text/Markdown/HTML5 clipboard copy, heading outlines, multi-match search/reveal, custom fenced-block and header hooks, multi-language syntax highlighting, semantic A11y emission, and `InlayImageLoader` off-thread CPU decoding with bounded VRAM LRU caching.
  - Native frame-arena TeX math engine (`inlay_measure_math`, `inlay_draw_math`, SVG and MathML export) with 4-level TeX styles, 7-class operator spacing, roots, scripts, accents, matrices/`aligned`/`cases`, stretchy delimiters, and structured error offsets.
  - Native Mermaid diagram engine (`inlay_diagram_layout`, `inlay_diagram_view`, SVG export, cross-frame layout LRU cache) supporting flowcharts (Sugiyama layered layout, nested subgraphs, feedback edges, auto-fit), sequence, state, class, ER, pie, gantt, gitGraph, mindmap, and timeline diagrams with byte-range diagnostics.
  - Native `<CodeEditor>` (host-owned `EtchTextBuffer`), `<DiffView>`, `<Terminal>` (zero-copy `InlayTerminalSnapshot` cell grid), custom host `<Slot>` (`inlay_surface_bind_slot_ex`), and windowless `<Portal>` (`inlay_portal_*`) with texture/underlay C99 backend vtable, Windows DirectComposition WebView2 backend (`INLAY_ENABLE_PORTAL_WEBVIEW2`), navigation/origin/permission policies, and bidirectional host-web messaging.

- **Modular Orthodox C++20 Implementation & Pure C99 ABI (`include/inlay/inlay_c.h`, `include/inlay/inlay.h`, `CMakeLists.txt`)**:
  - Strict pure C99 public header (`<inlay/inlay_c.h>`) including only `<stdbool.h>`, `<stddef.h>`, `<stdint.h>`, and `<etch/etch_c.h>`, exporting `INLAY_API`, `INLAY_ABI_VERSION = 1`, `inlay_abi_version()`, and versioned `struct_size` ABI descriptors, plus zero-cast C++20 convenience aliases in `<inlay/inlay.h>`.
  - Orthodox C++20 core (no exceptions, no RTTI, no STL heap containers in `src/`/`tools/`, compact `sizeof(NodeStyle) == 128`, modular widget files under strict line-count caps), `/W4 /WX` zero-warning Release builds, CMake install/export (`Inlay::inlay`), automated repository guardrails, C99/C++20 installed and subproject consumer tests, and dual GPU backend verification (`direct3d12` and `vulkan`).
