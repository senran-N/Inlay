# 拾页 · Folio

Run `inlay-dev init reader --template folio` or run this directory directly. Use Ctrl+K (Cmd+K on macOS), Up/Down and Enter to find an article or change views. Escape closes the panel. On small screens the list and detail view share one slot. Reading state and bookmarks use the host's local storage; launch a packaged app with a private `--app-data` directory to keep them between runs.

- `app.tsx`: selection by ID, derived counts and filters, local persistence and one-step undo.
- `ui/Library.tsx`: six editable components. Small lists can use rich rows. Use a virtualized table for large datasets.
- `Print.tsx`: original resolution-independent Canvas art with a single rounded cutout.
- `app.test.js`: tests search, sort, pointer reachability during notifications, undo, keyboard navigation, command filtering and focus return.

Run `inlay-dev check . --design`, `inlay-dev test . --light --width 320 --height 580` and `inlay-dev test . --dark --width 1280 --height 760`. Inspect the intermediate frames before choosing row-level or whole-list transitions.
