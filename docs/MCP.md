# Connect an agent to a local Inlay project

Use the Inlay MCP server to look up TSX declarations, preview a native screen, and inspect interaction tests. You need Python 3.9 or later and a local `inlay-dev` executable. Rendering requires a GPU backend supported by that executable. The server uses only the Python standard library.

**Use a trusted project and binary.** Preview and test calls execute the current project files with the capabilities of `inlay-dev`. Review changes before granting an agent permission to run them. Screenshots, test messages, and diagnostics can contain local paths or application data. Check where your MCP client sends tool results.

## Start the server

Configure your MCP client to launch a stdio process. For example, in a client that uses `mcpServers`, replace these paths with absolute paths on your machine:

```json
{
  "mcpServers": {
    "inlay": {
      "command": "python",
      "args": [
        "/work/Inlay/tools/inlay_mcp.py",
        "--project", "/work/Inlay/examples/counter",
        "--inlay-dev", "/work/Inlay/build/inlay-dev"
      ]
    }
  }
}
```

On Windows, use paths such as `D:/work/Inlay/build/inlay-dev.exe`. To run the same server from a checkout in PowerShell:

```powershell
python tools/inlay_mcp.py --project examples/counter --inlay-dev build/inlay-dev.exe
```

The process waits for newline-delimited JSON-RPC on stdin. It opens no network listener. It supports MCP `2025-11-25` and `2025-06-18` with `initialize`, `notifications/initialized`, `ping`, `tools/list`, and `tools/call`. Close stdin to exit.

Both paths are required. Restart to switch projects or after replacing the executable. Clients cannot supply an executable, project path, output path, extra flags, or code. Calls run one at a time. Set `--timeout` at launch to change the default 30 seconds per preview or test.

## Try the tools

Ask the agent to look up `ButtonProps` and `CommonProps`, preview Counter at phone width, and run its tests in dark mode. Check that the assertion about changing the step passes and inspect the final image. The client sends these `tools/call` parameters separately:

```json
{"name":"inlay_api","arguments":{"query":"ButtonProps"}}
```

```json
{"name":"inlay_preview","arguments":{"width":390,"height":640,"theme":"light"}}
```

```json
{"name":"inlay_test","arguments":{"width":390,"height":640,"theme":"dark","reducedMotion":true}}
```

- `inlay_api` runs a case-insensitive literal search. At startup the server runs `inlay-dev --version` and `inlay-dev types` in a temporary project. It searches the generated `inlay-env.d.ts` and `inlay-test.d.ts` files. Each hit gives the file, line, and declaration text. Omit `query` for the version and documentation references. Narrow the query if `truncated` is true.
- `inlay_preview` runs `inlay-dev run` with `--headless --chromeless --no-types`. It returns the initial screen as an MCP `image/png` block. The preview uses in-memory storage.
- `inlay_test` runs the project's existing `*.test.js`, `*.test.jsx`, `*.test.ts`, and `*.test.tsx` entries with `--out-trace` and `--out-png`. Inspect `report.tests`, `report.renderer`, `report.event_callbacks`, `report.driver_requests`, and `report.idle_js_ticks`. The image shows the last test view when available. Add assertions to the project to cover more interactions. See [headless testing](API_REFERENCE.md#6-headless-testing-inlaytest).

Both rendering tools accept `width`, `height`, `theme` (`light` or `dark`), and `renderer` (`auto`, `direct3d12`, or `vulkan`). Defaults are 1024 by 768, dark, and automatic renderer selection. Only `inlay_test` accepts `reducedMotion`. Use `tools/list` for input ranges. Repeat a call to compare themes or backends.

## Read failures

Each tool returns the same metadata in `structuredContent` and a JSON text block. Check `isError` before interpreting an image. A failed assertion or application error can still produce a PNG. Each run uses a fresh temporary directory. Save the returned image in your client if you need to keep it.

- For a failed run, read `exitCode`, `diagnostics`, and any `report.tests` messages. `timedOut` means the server stopped the child and discarded partial artifacts.
- `diagnosticsTruncated` marks a shortened log. Run the command directly for full output. Oversized reports and PNGs produce explicit tool errors. Reduce the viewport or test output and retry.
- Invalid methods, tool names, and arguments produce JSON-RPC errors. Startup failures go to stderr.

To check the integration from the checkout, run `python tests/check_mcp.py build/inlay-dev.exe` on Windows. Pass `direct3d12` or `vulkan` as a final argument to select a backend. On other systems, use the corresponding local executable path.
