# Editing and diagnostic sessions

Run `inlay-dev run examples/editorial` with the matching Etch and Inlay build. The **合刊** workspace keeps the table in memory and two drafts in project storage. Toggle synchronization off, type in each document, and reconnect. The example uses two local replicas. A networked application must provide a room and a transport.

## DataGrid

```tsx
import {createGrid, DataGrid} from 'inlay:grid';
const model = createGrid([
  {key:'label', width:180}, {key:'cost', type:'number', min:0},
  {key:'id', readOnly:true, fixed:'left'},
  {key:'status', type:'select', options:['new','done'], fixed:'right'}
], [['Ink',12,'A1','new'],['Paper',17,'A2','new']]);
export function render() {
  return <DataGrid model={model} id="orders" height={360} reorderable
    onChange={changes=>console.log(JSON.stringify(changes))}/>;
}
```

- Keep the model stable across renders. It copies a nonempty rectangular data set with unique keys. The component projects the current rows into native Table. Etch windows visible fixed-width cells; model projection and sorting still process resident data. Use VirtualList for unbounded remote row streams.
- Click or drag a rectangle. Shift extends it and Ctrl (Command on macOS) adds another. Use arrows, Page Up/Down, Home/End, Ctrl+Home/End and Ctrl+A. Double-click, F2, Enter or typing starts editing. The edit bar hosts text, number, Select and DatePicker editors. Apply commits; Cancel discards. Text and number inputs accept Enter and Escape. Sort toggles direction. Pin cycles left, right and scrolling. Drag the strip above the header to reorder; crossing into another fixed band adopts its pin.
- Ctrl+C serializes rectangles in selection order as TSV rows. Quoted tabs, newlines and doubled quotes round-trip. Ctrl+V pastes at each selection's top-left; a single value fills all selected cells. Multi-area copy concatenates blocks vertically. Delete clears. Ctrl+Z, Ctrl+Y and Ctrl+Shift+Z operate on cell transactions. Order, sort and pin are view changes. Clipboard access requires a host that provides it.
- `select`, `transact`, `sort`, `reorder` and `pin` take zero-based **display** coordinates. `values` and `onChange` use **source** coordinates and include the column key in each change. Validation (`readOnly`, `required`, bounds, calendar date, choices, custom `validate`) runs before writes. A rejected cell aborts the whole batch. `model.edit`, `paste`, `transact`, `undo` and `redo` return changes; after external model calls trigger an app render. Persist changes in your own store.
- For direct Table bindings use `fixed: true | 'left' | 'right'`, `activeRow` paired with `activeColumn`, `cellRanges` with inclusive top/left/bottom/right, `onCellClick` with `shift/additive/doubleClick`, and `onCellDrag` with `first/fromRow/fromColumn`. Here row and column refer to Table source indices. Size pinned bands to leave room for the scrolling body.

## Rich documents

```tsx
import {createDocument, RichEditor} from 'inlay:rich';
const draft = createDocument('client_1', 'Title\nNotes');
draft.block(0, 5, 'heading');
draft.format(6, 11, {italic:true});
export function render() {
  return <RichEditor id="draft" document={draft}/>;
}
```

`RichEditor` applies formatting to the editable native `Input`. A click or drag updates the active paragraph and common marks in the toolbar. A collapsed selection sets typing attributes; a nonempty selection applies the change immediately. The editor uses a uniform line advance sized for its largest heading and reserves a shared gutter for lists and quotes. The `height` prop controls the body in both modes. `readOnly` opens `RichView` directly. Use `fontSize`, `placeholder`, `label` and `labels` for editor text, accessibility and tooltips.

| Action | How to use it |
| --- | --- |
| Inline formatting | Ctrl/Cmd+B, I or U toggles bold, italic or underline. Use the toolbar for strike, code, text color and highlight. **更多** includes clear formatting. |
| Paragraphs | Ctrl/Cmd+0, 1 or 2 chooses body or a heading. The toolbar also offers quotes, ordered and bullet lists, code blocks and tasks. Enter continues a list; Enter in an empty item exits it. Click a task marker or use **完成** to change its state. |
| Links | Select text and press Ctrl/Cmd+K. Inside a link the tool expands to that link. Only HTTP(S) and `mailto:` destinations are accepted. Use **阅读** to follow a link. |
| Search | Ctrl/Cmd+F, type a literal phrase, then select a match with ↑/↓. **替换** replaces the selected match as one edit. Search is case-insensitive in the UI. `doc.search(query,true)` is case-sensitive. |
| Objects | **更多** inserts local images or a table (tab-separated columns and newline-separated rows). An object occupies one selectable character in the body. Moving the caret beside it displays the actual image, table or host-provided `embed` renderer below the input. Click a table cell to edit it directly. Add or remove its row or column from the editor bar. A conflicting change to the same cell keeps your draft visible instead of overwriting the other author. The layout view renders tables in document order; clicking a cell returns to the editor with that cell open. |
| History and clipboard | Ctrl/Cmd+Z, Shift+Z or Y, X, C and V use the document's history and clipboard. Ctrl/Cmd+Shift+V pastes plain text with the destination's typing style. The touch and context menus use the same delegated actions. |

Document operations use Unicode scalar indices with half-open ranges. `byteAt` / `indexAt` convert to and from UTF-8 offsets. `unitAt` / `indexFromUnit` convert JavaScript string offsets. At the `Input` level `onCaret`, `onEditCommand` and `selectInput` use UTF-8 bytes. `onReplace({start,end,text})` reports a replacement in the previous value, covering the edits in that input frame. It requires `onEditCommand`. Use `canUndo` and `canRedo` to enable the native menu items. Rebuild native clients after updating Etch.

`replace`, `replaceRuns`, `pasteHTML`, `replaceMarkdown`, `clear`, `format`, `block` and `insertObject` each create a transaction. `copy` returns text, HTML and formatted runs; `replaceRuns` accepts an optional first paragraph type. `clipboardWriteRich(text,html)` and `clipboardReadHTML()` are registered alongside the plain clipboard APIs outside the sandbox. Windows uses UTF-8 byte offsets in CF_HTML; other platforms use SDL MIME. If formatted clipboard content cannot be imported, the toolbar reports the fallback and uses plain text. A failed write leaves a cut selection intact. The surface's input, script heap, text and update budgets still apply.

## Import and export

`fromHTML` accepts paragraphs, divs, h1 through h3, quotes, preformatted text, lists, line breaks, and plain-text tables. Inline markup includes strong, emphasis, underline, strike, code, links, style spans, local assets, and encoded objects. Styles support hex and RGB colors and basic text decoration. The importer rejects unsupported markup, nested cell markup, and ragged rows.

`fromMarkdown` accepts block prefixes, emphasis, strike, inline code, pipe tables, and the supported inline HTML subset. Standalone plain-text tables export as HTML or GFM pipe tables. Tables with inline objects or formatting use encoded object spans.

## Tables

A table occupies one character at `at`. Its insertion operation identifies the table. Initial rows and columns use their seed indexes. Inserted rows and columns use operation IDs.

- `editCells(at, changes)` updates the listed cells. Edit a merged cell through its anchor. Use this method to preserve row and column IDs. Replacing the object creates a new table.
- `insertAxis(at, axis, index)` inserts before `index`. `deleteAxis` removes a row or column. Index zero stays in place. Split a merged region before deleting one of its rows or columns or inserting inside it.
- `mergeCells(at, top, left, bottom, right)` joins the text in an inclusive rectangle. `splitCell(at, row, column)` leaves the joined text in the anchor and clears the other cells. Use undo to restore the original values.

The grid stores `\uE001{rows}x{cols}\uE002{text}` in the top left cell and `\uE000` in covered cells. The editor escapes literal marker text. A concurrent edit to a covered cell cancels the merge and keeps the edited text visible. HTML preserves `rowspan` and `colspan`. Markdown keeps the anchor text and leaves covered cells blank.

Etch lays out every anchor in a merged table. Tables without spans use virtualized rows. Drag a header divider to resize a column. Double-click to reset it or use the left and right arrow keys when the divider has focus.

## Blocks and tree views

Pass `createSchema({blocks, tree})` to `createDocument`, `fromHTML`, or `fromMarkdown`. The `tree` map lists allowed children for `document` and each parent type. Snapshots retain custom block names and nesting rules. `doc.tree()` uses indentation to find each block's parent.

Use `doc.treeDocument()` for live structural edits. The view shares the document's operation log, clock, and undo history. `doc.nodeTree()` returns the tree with stable node IDs. Start a tree with `createTreeDocument(actor, schema, initialTree)`. Reopen it with `openDocument(actor, archive).treeDocument()`. Both views produce the same archive. Empty undo and redo stacks return `undefined`.

`move(id, parent, index)` moves a subtree. Count the zero-based index after removing the node. `cut(id)` returns a detached subtree. `paste(clipboard, parent, index)` assigns fresh IDs. Replicas replay operations in clock and actor order. Missing dependencies stay pending across snapshots. Invalid schema changes reject the batch. If two authors change a block type and indentation at the same logical time, their edits can conflict. When each change is valid alone, the view keeps the block type and omits the conflicting indentation. Both operations stay in the log.

For a separate snapshot, `treeFromRich(doc, actor)` copies the indented rich blocks. `richFromTree(tree, actor)` copies the tree back to rich blocks. Both preserve formatting, tables, images, and nesting rules. A node cannot contain an internal line break during conversion.

### Reading and editing

Set `height` on `RichView` to render visible blocks and nearby rows in a variable-height list. Omit it when the parent owns scrolling and you need the full block tree. `RichEditor` opens long documents in a preview. Click the preview to load and focus the native input. Typing past the preview threshold keeps the input active. Switching documents resets the choice.

`RichEditor` accepts `blockTools`, `plugins`, and `nodeViews`. A block tool applies a schema block to the selected paragraphs. A plugin can add a toolbar button and a shortcut with `key`, `mod`, `shift`, and `alt`. Its `run(context)` receives the selection and the commands `replace`, `format`, `block`, `select`, and `notice`. See [native plugins](PLUGINS.md) for `ctx.native`.

`RichEditor` and `RichView` pass `type`, `index`, `indent`, `text`, a copy of `runs`, and the document to `nodeViews[type]`. For editable custom nodes, render `<RichBlocks id="canvas" document={doc} nodeViews={{ callout: Card }} />`. Each custom block occupies a paragraph. Its view also receives `editable` and `update(text)`.

`update(text)` changes the range between the common prefix and suffix. Formatting and objects outside that range survive. Use `doc.replaceRuns` for changes that include embedded objects. The editor records one transaction and calls `onChange`. Set `minBlockHeight`, `maxBlockHeight`, and `height` to bound the inputs and viewport.

`doc.setIndent(from, to, level)` sets the selected paragraphs to a level between 0 and 8. Use `Ctrl+]` and `Ctrl+[` or the toolbar commands **增加缩进** and **减少缩进**. Enter continues the list. HTML stores `data-indent`. Markdown uses two spaces per level.

## Archives and checkpoints

Use `serialize()` and `openDocument(actor, archive)` for both document views. Schema 6 is required for archives and transport packets. Upgrade writers and relays together. The loader rejects other schemas. There is no conversion step.

Keep the archive opaque. It groups consecutive clocks by writer, including separate groups for gaps. Short records preserve individual edits and undo targets. The public `operations()` method expands the entire history into independent objects. Use `serialize()` for storage and `connectDocument()` for incremental delivery. Reopening with the original actor restores that writer's undo position. A different actor sees the same content with its own history.

Consecutive plain insertions can share a text slice and an offset table. Indexes and cursors still use the original character IDs. During replay, an insert immediately erased can be omitted from the view when no dependent edit or requested cursor needs its position. Its log records survive and a late remote child still attaches to it. See [Long paragraphs and history replay](../benchmarks/PARAGRAPHS-REPLAY.md) for the measured workloads.

The editor updates visible text slices directly for ordinary replacements. It keeps the removed slices for local undo. A remote change invalidates the saved offsets. Out-of-order changes, hidden anchors, tables, and structural constraints can require a full replay. Closing and reopening a document restores its history from the log. Each repeated edit adds an operation, even when the visible text returns to the same value.

Archives can contain deleted text. Treat them as sensitive. `compactDocument(doc)` has two outcomes:

- For rich edits alone, it creates a fresh seed with visible blocks, marks, indentation, schema, and objects. This discards old operations, tombstones, and undo history.
- If the log contains a structural operation, it returns the full archive. Replacing the seed would invalidate node IDs. This checkpoint retains deleted data.

To change the room epoch:

1. Pause writes and synchronize all replicas. Save a backup of the authoritative document.
2. Call `compactDocument(doc)` and publish the archive with a new epoch.
3. Have each client reopen the archive with its own actor ID. Clear old presence and discard packets from the previous epoch.
4. Resume writes after all peers acknowledge the new epoch. Never merge a new seed into the previous log.

`doc.version` changes on presence or content. `doc.revision` changes only on content. Subscribers receive `true` for content and `false` for presence.

## Collaboration

Assign unique actor IDs per writer. All replicas start from identical seed content or a shared snapshot. Each change has a Lamport clock and an actor; inserted scalars have stable identities. Concurrent insertions are ordered by clock then actor. Formatting merges per attribute. Deletions keep anchors and local undo toggles the originating operation. `receive` validates a batch before installation, deduplicates operations, retains missing-parent operations and rejects ID conflicts. Remote selections are anchored to identities; unresolved endpoints remain pending. Presence is ephemeral.

The embedded QuickJS runtime validates text with `String.prototype.isWellFormed()` and rejects embedded NUL characters. Run the standalone JavaScript model tests with Node.js 20 or newer.

Use `connectDocument(doc, send)` for a packet channel. Deliver each incoming packet to `receive`, call `sync()` after connection or recovery, publish `cursor(anchor,head)` when selection changes, and call `close()` before disposal. `attachSocket(doc, socket, onError)` adapts a WebSocket with JSON messages. Create a fresh adapter on reconnect. The host owns authorization, TLS, actor ownership, quotas and storage. Relay packets only to other members of the same document. A host using Inlay's network API must enable networking and authorize its origin. No server is started by the SDK. A local edit sends one operation. A sync inventory uses inclusive `[actor,firstClock,lastClock]` intervals, ordered within each actor. Gaps stay separate. A reply exchanges the opposite inventory and each side sends only missing operations. A disconnected transport can call `sync()` after recovery; retain the local archive even on send failure. History and tombstones grow with edits; plan a coordinated snapshot reset for long-running rooms. Each `localStorage` value can hold up to 65,536 UTF-8 bytes. The [Editorial example](../examples/editorial/README.md) reuses unchanged text and chunks. One index commits both drafts. A failed write leaves the previous pair selected and offers a retry. Earlier drafts still use space until you remove them. See [History storage and memory](../benchmarks/HISTORY-MEMORY.md) for the workloads and measured limits. Check the script heap and tick budgets with representative archives before choosing a checkpoint interval.

`tests/collab_multiprocess_test.mjs` verifies convergence across four local processes under packet loss, reordering, duplication, and restarts. See the [Windows measurements](../benchmarks/NSH-COMPARISON.md) for test scope.

## Real window recording

```sh
inlay-dev run examples/editorial --chromeless --record-session repro.rec
inlay-dev run examples/editorial --chromeless --replay-session repro.rec --headless after.png
```

Choose a new output path. Sessions use system window frames and in-memory app storage. Start with identical source, assets and initial dependencies. Recording stops on a surface error. Keep the source tree, recording, stderr and platform/renderer details together. Replay returns zero for a matching outcome, including a reproduced fault; inspect `reproduced_error`. Missing commits, changed source, mismatched callbacks, state slots, focus, tree or error fingerprints and redacted events fail verification. Each frame is flushed before entering application code. A native crash may leave an incomplete final frame; an incomplete recording cannot certify success.

Record only synthetic data. Text is excluded by default. `--record-text` opts into reversible text and composition bytes. Password fields trigger conservative redaction; clipboard shortcuts and unsupported device events leave explicit gaps. Treat all recordings as sensitive. Do not share unrestricted logs. Files stop at 32 MiB. The journal does not snapshot the VM, application values, files, server responses, wall clock, OS IME windows or device state. The semantic fingerprint covers IDs, roles and selected state flags. It cannot certify every label, pixel or hidden state value. Add assertions and controlled external fixtures for them.

`INLAY1` records logical motion/button/wheel, keys and UTF-8 text (`M/B/W/K/T`), gaps (`X`), frame inputs (`F`), ordered causes (`A`), commits (`C`) and a terminator. `A` contains reason bits, source and one-based handler index (zero for unnamed sources); state writes use a hash of component identity and hook slot, signals use a binding's target node. `C` includes frame, failure, semantic fingerprint, cumulative callbacks/refills, reasons, source, handler, old/new focus, hit, timing and fault hash. F12 performance displays recent changes. Scripted driver recording with `t.record` is a separate format.

Set `INLAY_CONTRAST_REPORT=1` for per-location light/dark ratios from `check --design`. Finite branches and ancestor paints are analyzed without running the app. Unknown paints remain `unchecked`. Test dynamic visuals with isolated pixel assertions. See [the negative tests](../tests/dev_check_test.cjs).
