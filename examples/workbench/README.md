# Workbench example

The queue changes from a list to a table as the window grows. Open Guide and return to the queue on narrow screens; on desktop the guide sits beside the table. The document and editor tabs exercise native host bindings. Task records are sample data.

From the repository root:

```sh
inlay-dev examples/workbench
inlay-dev check examples/workbench
inlay-dev test examples/workbench --width 390 --height 640
inlay-dev test examples/workbench --width 1100 --height 720
inlay-dev examples/workbench --headless workbench.png --no-types
```

The last command renders this example, not the built-in `--demo` playground. To try live edits without changing the reference example, copy the directory first.
