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
  return <RichEditor id="draft" document={draft}
    onChange={()=>localStorage.setItem('draft',draft.serialize())}/>;
}
```

`RichEditor` applies formatting to the editable native `Input`. A click or drag updates the active paragraph and common marks in the toolbar. A collapsed selection sets typing attributes; a nonempty selection applies the change immediately. The editor uses a uniform line advance sized for its largest heading and reserves a shared gutter for lists and quotes. The `height` prop controls the body in both modes. `readOnly` opens `RichView` directly. Use `fontSize`, `placeholder`, `label` and `labels` for editor text, accessibility and tooltips.

| Action | How to use it |
| --- | --- |
| Inline formatting | Ctrl/Cmd+B, I or U toggles bold, italic or underline. Use the toolbar for strike, code, text color and highlight. **更多** includes clear formatting. |
| Paragraphs | Ctrl/Cmd+0, 1 or 2 chooses body or a heading. The toolbar also offers quotes, ordered and bullet lists, code blocks and tasks. Enter continues a list; Enter in an empty item exits it. Click a task marker or use **完成** to change its state. |
| Links | Select text and press Ctrl/Cmd+K. Inside a link the tool expands to that link. Only HTTP(S) and `mailto:` destinations are accepted. Use **阅读** to follow a link. |
| Search | Ctrl/Cmd+F, type a literal phrase, then select a match with ↑/↓. **替换** replaces the selected match as one edit. Search is case-insensitive in the UI. `doc.search(query,true)` is case-sensitive. |
| Objects | **更多** inserts local images or a table (tab-separated columns and newline-separated rows). An object occupies one selectable character in the body. Moving the caret beside it displays the actual image, table or host-provided `embed` renderer below the input. Edit or remove it there. The reading view renders objects in document order. |
| History and clipboard | Ctrl/Cmd+Z, Shift+Z or Y, X, C and V use the document's history and clipboard. Ctrl/Cmd+Shift+V pastes plain text with the destination's typing style. The touch and context menus use the same delegated actions. |

Document operations use Unicode scalar indices with half-open ranges. `byteAt` / `indexAt` convert to and from UTF-8 offsets. `unitAt` / `indexFromUnit` convert JavaScript string offsets. At the `Input` level `onCaret`, `onEditCommand` and `selectInput` use UTF-8 bytes. `onReplace({start,end,text})` reports a replacement in the previous value, covering the edits in that input frame. It requires `onEditCommand`. Use `canUndo` and `canRedo` to enable the native menu items. These hooks supersede `externalHistory`. Rebuild native clients after updating Etch.

`replace`, `replaceRuns`, `pasteHTML`, `replaceMarkdown`, `clear`, `format`, `block` and `insertObject` each create a transaction. `copy` returns text, HTML and formatted runs; `replaceRuns` accepts an optional first paragraph type. `clipboardWriteRich(text,html)` and `clipboardReadHTML()` are registered alongside the plain clipboard APIs outside the sandbox. Windows uses UTF-8 byte offsets in CF_HTML; other platforms use SDL MIME. If formatted clipboard content cannot be imported, the toolbar reports the fallback and uses plain text. A failed write leaves a cut selection intact. The surface's input, script heap, text and update budgets still apply.

`fromHTML` accepts a restricted fragment grammar: p, div, h1–h3, blockquote, pre, ul/ol with li (including `data-checked`), br, strong/b, em/i, u, s/del/strike, code, links, style spans, local assets and encoded object spans. Styles include hex and RGB colors and basic text decoration. No scripts, event handlers, arbitrary CSS or remote image fetches. Unsupported fragments throw on explicit import. `fromMarkdown` supports corresponding line prefixes, emphasis, strike, inline code, links and the inline HTML subset. It does not implement full CommonMark or Word formatting.

Use `serialize()` / `openDocument()` for lossless history. Rich archives and transport packets accept only schema 3. Old archives fail explicitly. The Editorial sample uses separate storage keys so earlier drafts remain untouched. Update all writers and relays together. A replacement carries its text once in `Run[]`. Every range uses `[firstId,count]`, including single scalars. Operations have an explicit `kind`: `replace`, `format` or `toggle`. A toggle targets a previous operation from the same actor. Archives include deleted text. Treat them as sensitive. `doc.version` changes on presence or content; `doc.revision` changes only for content. A subscriber receives `true` for content and `false` for presence.

## Collaboration

Assign unique actor IDs per writer. All replicas start from identical seed content or a shared snapshot. Each change has a Lamport clock and an actor; inserted scalars have stable identities. Concurrent insertions are ordered by clock then actor. Formatting merges per attribute. Deletions keep anchors and local undo toggles the originating operation. `receive` validates a batch before installation, deduplicates operations, retains missing-parent operations and rejects ID conflicts. Remote selections are anchored to identities; unresolved endpoints remain pending. Presence is ephemeral.

Use `connectDocument(doc, send)` for a packet channel. Deliver each incoming packet to `receive`, call `sync()` after connection or recovery, publish `cursor(anchor,head)` when selection changes, and call `close()` before disposal. `attachSocket(doc, socket, onError)` adapts a WebSocket with JSON messages. Create a fresh adapter on reconnect. The host owns authorization, TLS, actor ownership, quotas and storage. Relay packets only to other members of the same document. A host using Inlay's network API must enable networking and authorize its origin. No server is started by the SDK. A local edit sends one operation. A sync inventory uses inclusive `[actor,firstClock,lastClock]` intervals, ordered within each actor. Gaps stay separate. A reply exchanges the opposite inventory and each side sends only missing operations. A disconnected transport can call `sync()` after recovery; retain the local archive even on send failure. History and tombstones grow with edits; plan a coordinated snapshot reset for long-running rooms. LocalStorage has a host budget. Handle write failures and retain unsaved operations.

## Real window recording

```sh
inlay-dev run examples/editorial --chromeless --record-session repro.rec
inlay-dev run examples/editorial --chromeless --replay-session repro.rec --headless after.png
```

Choose a new output path. Sessions use system window frames and in-memory app storage. Start with identical source, assets and initial dependencies. Recording stops on a surface error. Keep the source tree, recording, stderr and platform/renderer details together. Replay returns zero for a matching outcome, including a reproduced fault; inspect `reproduced_error`. Missing commits, changed source, mismatched callbacks, state slots, focus, tree or error fingerprints and redacted events fail verification. Each frame is flushed before entering application code. A native crash may leave an incomplete final frame; an incomplete recording cannot certify success.

Record only synthetic data. Text is excluded by default. `--record-text` opts into reversible text and composition bytes. Password fields trigger conservative redaction; clipboard shortcuts and unsupported device events leave explicit gaps. Treat all recordings as sensitive. Do not share unrestricted logs. Files stop at 32 MiB. The journal does not snapshot the VM, application values, files, server responses, wall clock, OS IME windows or device state. The semantic fingerprint covers IDs, roles and selected state flags. It cannot certify every label, pixel or hidden state value. Add assertions and controlled external fixtures for them.

`INLAY1` records logical motion/button/wheel, keys and UTF-8 text (`M/B/W/K/T`), gaps (`X`), frame inputs (`F`), ordered causes (`A`), commits (`C`) and a terminator. `A` contains reason bits, source and one-based handler index (zero for unnamed sources); state writes use a hash of component identity and hook slot, signals use a binding's target node. `C` includes frame, failure, semantic fingerprint, cumulative callbacks/refills, reasons, source, handler, old/new focus, hit, timing and fault hash. F12 performance displays recent changes. Scripted driver recording with `t.record` is a separate format.

Set `INLAY_CONTRAST_REPORT=1` for per-location light/dark ratios from `check --design`. Finite branches and ancestor paints are analyzed without running the app. Unknown paints remain `unchecked`. Test dynamic visuals with isolated pixel assertions. See [the negative tests](../tests/dev_check_test.cjs).