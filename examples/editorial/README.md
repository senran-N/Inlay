# 合刊 / Editorial

Run `inlay-dev run examples/editorial` or `inlay-dev test examples/editorial --width 960 --height 780 --trace --json`.

Double-click a table cell to edit. Shift extends the range, Ctrl adds a range. Use the two editor tabs and the sync switch to exercise concurrent offline edits. Local replicas share an in-process packet channel. See [the transport and storage notes](../../docs/EDITING.md).

Open **林的文稿** to edit a heading, highlight, quote and checklist in place. Click a checkbox or select text and use Ctrl+B. Ctrl+K edits a link, Ctrl+F opens search and replace, and **更多** opens object and clipboard tools. **阅读** switches to a selectable reading view.

Start a packaged build with `--app-data <private-directory>` to retain drafts between launches. Interactive previews use `.inlay/storage.json`. Tests use memory.

## Saving drafts

Editorial accepts only schema 6. It leaves earlier drafts in place and does not load or migrate them. They still count toward the storage quota.

The `editorial:6` index selects both authors' archives. The second archive shares the first archive's matching prefix and suffix. Both can reuse unchanged chunks, even when edits move the text. Each chunk holds at most 21,845 UTF-16 units and keeps surrogate pairs together.

The packaged host allows 1 MiB across 256 keys, including key names and record overhead. Each value can hold up to 65,536 UTF-8 bytes. Leave room for changed chunks alongside the last saved pair. Editorial writes the index after all chunks succeed. It removes unused chunks after each attempt and retries interrupted cleanup before the next save.

If a write fails, the last saved pair stays selected. Keep the window open, fix the storage problem, and click **重试保存**. A damaged preview storage file makes the development host read-only. Back up the file before repair. A missing chunk stops loading so an empty draft cannot replace saved work.
