# Editing with long histories and dense paragraphs

These measurements cover schema 5. See [History storage and memory](HISTORY-MEMORY.md) for schema 6 and the current restore fixture.

The Windows Release build reduced the CPU time of input frames for two workloads. Both started with the same visible text in both builds. Neither result measures input-to-display latency.

## What changed

A CPU profile of the original model showed time in `project`, its interval processing, and garbage collection. Even a one-character edit rebuilt the view from the log. A local replacement now reuses immutable text slices. It retains the removed slices for undo. An incoming replacement takes the same path only if its clock is newer and its target IDs match the visible range. Missing and hidden anchors, reordered edits, mixed tree operations, and schema constraints can still require replay. The log remains authoritative.

A separate trace with 10,000 plain lines showed a large increase after marking three letters bold. The original highlighter visited all 10,001 paragraphs, including the final empty one. The new highlighter skips unstyled runs of plain paragraphs. Previews omit input highlights. An ordered list records the start of each numbering sequence with the newline index. These changes let the read-only fixture display the last numbered item in a 100,000-line document under the default script budget.

## Windows editor measurements

Use `benchmarks/compare_inlay_edits.py` with two Release binaries. Keep each executable beside its SDL library. The script alternates build order between rounds. It runs traced and untraced sessions separately at 960 by 720. The fixture files come from the same checkout for both binaries. It checks final status, renderer, idle JavaScript ticks, and paired counts for nodes, frames, callbacks, and input samples.

```powershell
python -B benchmarks/compare_inlay_edits.py --before path/to/baseline/inlay-dev.exe --after build/inlay-dev.exe --rounds 5 --out .ci/edits-new
```

- `history` loads 1,000 prior insertions and deletions. It sends 32 edits and 32 undo commands and checks every resulting string.
- `sparse` types and deletes eight characters in a document with 10,000 line breaks and three bold letters. It checks final text and formatting boundaries.
- `char`, `undo`, and `long` retain the normal editing and startup cases from the [Windows comparison](NSH-COMPARISON.md).

Each cell gives the median and the minimum and maximum in brackets across five sessions. The first table uses each session's p95 for `update_cpu_us` on post-mount input frames. The counts include test-driver work and can exceed the action count. `long` has no post-mount input frames.

| Task | Renderer | Frames per session | Before (ms) | After (ms) | Reduction |
| --- | --- | ---: | ---: | ---: | ---: |
| history | D3D12 | 119 | 9.387 [9.068, 10.443] | 0.782 [0.737, 1.290] | 91.7% |
| history | Vulkan | 119 | 9.084 [8.826, 10.164] | 0.763 [0.740, 0.851] | 91.6% |
| sparse | D3D12 | 29 | 29.664 [28.528, 30.636] | 1.794 [1.686, 1.921] | 94.0% |
| sparse | Vulkan | 29 | 28.800 [28.011, 30.497] | 1.734 [1.646, 2.363] | 94.0% |
| char | D3D12 | 105 | 1.949 [1.725, 2.171] | 1.590 [1.538, 2.160] | 18.4% |
| char | Vulkan | 105 | 1.801 [1.725, 1.884] | 1.477 [1.448, 1.624] | 18.0% |
| undo | D3D12 | 185 | 1.631 [1.397, 1.818] | 1.213 [1.133, 1.334] | 25.6% |
| undo | Vulkan | 185 | 1.627 [1.613, 1.872] | 1.267 [1.219, 1.629] | 22.2% |

These process times include startup, rendering, validation, and exit. Treat small changes with overlapping ranges as inconclusive.

| Task | Renderer | Before (s) | After (s) |
| --- | --- | ---: | ---: |
| history | D3D12 | 1.080 [1.061, 1.556] | 0.551 [0.542, 0.581] |
| history | Vulkan | 0.947 [0.931, 0.966] | 0.454 [0.443, 0.474] |
| sparse | D3D12 | 0.945 [0.932, 0.950] | 0.496 [0.490, 0.504] |
| sparse | Vulkan | 0.850 [0.839, 0.886] | 0.399 [0.393, 0.407] |
| char | D3D12 | 0.658 [0.638, 0.709] | 0.645 [0.640, 0.665] |
| char | Vulkan | 0.553 [0.541, 0.571] | 0.551 [0.537, 0.586] |
| undo | D3D12 | 0.694 [0.682, 0.707] | 0.683 [0.671, 0.695] |
| undo | Vulkan | 0.610 [0.600, 0.665] | 0.575 [0.564, 0.647] |
| long | D3D12 | 0.498 [0.479, 0.515] | 0.491 [0.466, 0.511] |
| long | Vulkan | 0.380 [0.365, 0.396] | 0.379 [0.365, 0.392] |

## Model and archive checks

`rich_history.mjs` keeps the visible text at five or six Unicode scalars. It loads a log of the requested length and times 40 operations with text, cursor, byte offset, and clock checks. `replace` alternates insertions and deletions. `history` includes undo and redo. `peer` also delivers each change to a second document and checks its text. Setup, forced GC, archive reopening, and checkpoint verification are outside the timer. The two modules ran in separate Node processes in alternating order. Each check used its own archive schema.

```powershell
node --expose-gc benchmarks/rich_history.mjs src/modules/rich.mjs 0,1000,10000 40
node --expose-gc benchmarks/rich_endurance.mjs 100000 1
node --expose-gc benchmarks/rich_endurance.mjs 10000 20
```

The table reports milliseconds per 40 operations, with five runs per side. These figures describe the JavaScript model on Node.js 24.14.0. QuickJS and native rendering have different limits.

| Prior edits | Workload | Before (ms) | After (ms) |
| ---: | --- | ---: | ---: |
| 0 | replace | 2.168 [1.272, 3.469] | 0.547 [0.502, 1.111] |
| 0 | history | 1.667 [0.956, 2.297] | 0.444 [0.421, 0.549] |
| 0 | peer | 4.087 [2.813, 7.144] | 0.89 [0.752, 1.156] |
| 1000 | replace | 53.791 [49.618, 67.273] | 0.433 [0.417, 0.573] |
| 1000 | history | 44.345 [41.654, 51.39] | 0.512 [0.469, 1.811] |
| 1000 | peer | 68.877 [66.667, 90.838] | 0.93 [0.871, 0.96] |
| 10000 | replace | 405.79 [382.564, 530.186] | 0.416 [0.394, 0.755] |
| 10000 | history | 434.029 [404.63, 445.765] | 2.142 [1.926, 2.532] |
| 10000 | peer | 812.27 [775.603, 941.65] | 4.375 [3.838, 8.431] |

## Capacity and recovery

The tests used the unchanged `inlay_surface_desc_default()` budgets from `src/inlay_c.cpp`. Run the restore and continuous editing fixtures as separate processes:

```powershell
foreach ($api in 'direct3d12','vulkan') {
    foreach ($case in 'restore','continuous') {
        ./build/inlay-dev.exe test "benchmarks/editor/$case.test.tsx" --width 960 --height 720 --renderer $api --trace --json
    }
}
```

- `rich_ordered_long.test.tsx` creates 100,000 bold lines in one replacement. The first line is a plain paragraph with bold text. The fixture checks the visible label of item 99,999, the last nonempty row. A trailing newline adds an empty item 100,000. The original preview exceeded the tick limit. The new test checks that the idle view has fewer than 300 nodes.
- A separate QuickJS probe reopens a synthetic archive of alternating single-character edits. It checks the restored undo history, new typing, and another undo. An archive with 3,000 operations after the seed failed allocation on the earlier build and passed on the new build. An archive with 4,000 operations after the seed still failed allocation on the new build. The input size and operation mix determine the actual limit. The Node tests below have a different memory budget.
- The continuous UI probe executed 500 edits and 500 undo commands in ten batches on each renderer. It checked text after each action and idle ticks after each batch. Each session advanced 2,141 frames with zero idle JavaScript ticks. Two editors in `rich_dual.test.tsx` also switch focus, receive IME preedit, commit text, and undo independently.
- A single Node run appended 100,000 Unicode scalars, undid all 100,000 edits and redid them. It reopened the 28,205,608-byte log and compared the serialized result. The process reached about 771 MiB peak RSS while testing the live document, snapshots, and reopened replica together. The explicit checkpoint occupied 250,142 bytes. It discards history and requires coordinated replacement of the log on all replicas.
- In a separate Node process, 20 cycles each performed 10,000 appends, 10,000 undos, 10,000 redos, and archive recovery. Retained heap after forced collection ranged from 5.90 to 6.03 MiB in cycles 6 through 20. This short run cannot establish long-term GPU or host memory stability.
- With 20,000 line breaks and sparse formatting, the explicit checkpoint shrank from 1,120,126 bytes to 50,214 bytes. The test reopens it and compares all blocks. Adjacent objects remain distinct. A log containing structural tree edits still requires the full archive.

## Reproduction notes

The measurements used Windows, an Intel Core i7-13620H, and the two Release builds with SHA-256 prefixes `68b0e9844f16` and `75472fc797e8`. The UI comparison ran five workloads, two renderers, two builds, five rounds and separate tracing modes, for 200 processes. Recomputing the percentiles from 8,760 selected frames matched the CLI results. Other programs were running, so each comparison used interleaved runs. No NSH session contributed to these measurements. A subsequent CLI rebuild changed disk writes and driver declarations. The editor module stayed byte-identical. The restore and continuous editing checks passed on both renderers with that rebuild (`669974fa175a`).

Local raw data lives in `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/scale/`. The `verified/` directory contains `rows.json`, the individual UI reports and the Node runs. See `decisions.tsv` for the checks that led to each change. Run `inlay-dev test examples/editorial --width 960 --height 780 --json` for the two-writer storage tests. `ctest --test-dir build -R inlay_dev_cli_smoke --output-on-failure` also exercises failed inserts, updates, removals, and reopening a damaged storage file in a temporary directory.
