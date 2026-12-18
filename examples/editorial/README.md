# 合刊 / Editorial

Run `inlay-dev run examples/editorial` or `inlay-dev test examples/editorial --width 960 --height 780 --trace --json`.

Double-click a table cell to edit. Shift extends the range, Ctrl adds a range. Use the two editor tabs and the sync switch to exercise concurrent offline edits. Local replicas share an in-process packet channel. See [the transport and storage notes](../../docs/EDITING.md).

Open **林的文稿** to edit a heading, highlight, quote and checklist in place. Click a checkbox or select text and use Ctrl+B. Ctrl+K edits a link, Ctrl+F opens search and replace, and **更多** opens object and clipboard tools. **阅读** switches to a selectable reading view.

Drafts use schema 3 and separate local keys (`rich:3:lin` and `rich:3:su`). The preview does not import earlier archives. Start a packaged build with `--app-data <private-directory>` to retain drafts between launches.
