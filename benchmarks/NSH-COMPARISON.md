# Windows rich editor comparison

This report records the schema 4 baseline. See [Editing with long histories and dense paragraphs](EDITING-SCALE.md) for the subsequent Inlay changes and the separate before-and-after measurements.

On December 19, 2026, Inlay had a lower median process time on five of nine tasks with either renderer. Those tasks were table rendering, row insertion, cell editing, column resizing, and resizing after a merge. NSH had lower medians on character edits, long documents, undo, and merge followed by split. The five-run ranges overlap for long documents, undo, and merge followed by split on Vulkan, and for table rendering and column resizing on D3D12.

For each of the five tasks with a lower Inlay median, Inlay finished sooner in all five pairs per renderer. Row insertion took 59% less time on D3D12 and 67% less on Vulkan. Cell editing took 60% and 67% less, respectively. The order was fixed within each pair.

NSH had a lower median peak working set on eight tasks against D3D12 and six against Vulkan. The exception for both renderers was `table`. Vulkan also used less memory on `table-edit` and `cell`.

The earlier nine-task ranking included an extra 1,200 ms on every NSH run. NSH adds `await app.wait(1200)` when `nsh test` reads steps from standard input. See `crates/nsh-cli/src/test.rs` in the NSH checkout, lines 59 and 1167. The old `long` and `table` scripts added another 100 ms. Those runs also used NSH's default phone viewport.

The revised script opens an NSH test file at 960 by 720 with `platform: "windows"`. It waits for the editor or target control. Both sides time a fresh CLI process through exit. Inlay uses SDL GPU. NSH uses its headless engine. These measurements include startup, script loading, rendering, and test-driver work. They cannot establish which editor responds faster to a keystroke.

## Reproduce the comparison

Build Inlay in Release mode. From the Inlay directory, run these commands against the sibling NSH checkout. Clear any Cargo profile overrides before building.

```powershell
$nsh = (Resolve-Path ../nsh).Path
Push-Location $nsh
cargo build --release -p nsh-cli -j 4
Pop-Location
$tasks = 'char','long','undo','table','table-edit','cell','table-resize','table-merge','table-merge-resize'
foreach ($task in $tasks) {
    python -B benchmarks/compare_nsh_rich.py --nsh $nsh --rounds 5 --task $task
    python -B benchmarks/compare_nsh_rich.py --nsh $nsh --rounds 5 --task $task --inlay-renderer vulkan
    python -B benchmarks/compare_nsh_rich.py --nsh $nsh --rounds 2 --task $task --trace
}
python -B benchmarks/compare_action_latency.py --nsh $nsh --rounds 5
```

The primary run used NSH Release with fat LTO and one code generation unit. The earlier fast-link build disabled LTO and used 16 units. The local archives under `.ci/forward/` contain these binaries:

| Executable | Bytes | SHA-256 |
| --- | ---: | --- |
| `nsh-default-release.exe` | 93,441,536 | `a1f641aa3366ab26b75f8817944c376849f840e3aafcb3aeaa361d830305bc41` |
| `nsh-release-lto-off.exe` | 106,747,904 | `a8286831f4135798aa050605cce397542110f77fd42e6e517c27722464a4ea1d` |

## Process time and peak working set

Each cell shows the median of five runs per executable. Windows reports the peak working set of the top-level process through `GetProcessMemoryInfo`. The script samples it every 2 ms and divides bytes by 1,048,576. The values include resident driver pages and exclude dedicated video memory.

The NSH columns come from separate runs paired with each renderer. Each round ran Inlay first and NSH second. All 90 Inlay sessions reported zero idle JavaScript ticks. The local directory `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/editing/matched/` contains the individual runs in `ready-default-*.json` and `ready-vulkan-*.json`.

| Task | Inlay D3D12 | NSH paired with D3D12 | Inlay Vulkan | NSH paired with Vulkan |
| --- | ---: | ---: | ---: | ---: |
| char | 0.690 s / 89.0 MiB | 0.420 s / 42.9 MiB | 0.646 s / 71.9 MiB | 0.524 s / 43.0 MiB |
| long | 0.555 s / 85.9 MiB | 0.378 s / 43.5 MiB | 0.405 s / 68.7 MiB | 0.373 s / 43.4 MiB |
| undo | 0.791 s / 85.7 MiB | 0.586 s / 43.6 MiB | 0.618 s / 68.9 MiB | 0.577 s / 43.5 MiB |
| table | 0.486 s / 85.2 MiB | 0.654 s / 335.9 MiB | 0.369 s / 69.1 MiB | 0.563 s / 336.1 MiB |
| table-edit | 0.924 s / 85.8 MiB | 2.241 s / 80.5 MiB | 0.726 s / 68.8 MiB | 2.224 s / 80.2 MiB |
| cell | 0.791 s / 85.8 MiB | 1.961 s / 84.0 MiB | 0.648 s / 68.7 MiB | 1.937 s / 84.0 MiB |
| table-resize | 0.450 s / 84.1 MiB | 0.706 s / 38.3 MiB | 0.341 s / 68.0 MiB | 0.693 s / 38.1 MiB |
| table-merge | 0.497 s / 85.4 MiB | 0.336 s / 36.5 MiB | 0.375 s / 68.6 MiB | 0.345 s / 36.5 MiB |
| table-merge-resize | 0.470 s / 85.0 MiB | 0.727 s / 39.0 MiB | 0.358 s / 68.4 MiB | 0.718 s / 39.0 MiB |

### Process time ranges in seconds

| Task | D3D12 | NSH paired with D3D12 | Vulkan | NSH paired with Vulkan |
| --- | ---: | ---: | ---: | ---: |
| char | 0.663 to 0.708 | 0.401 to 0.617 | 0.591 to 0.720 | 0.407 to 0.579 |
| long | 0.512 to 0.592 | 0.324 to 0.421 | 0.374 to 0.511 | 0.319 to 0.455 |
| undo | 0.709 to 0.845 | 0.479 to 0.605 | 0.597 to 0.667 | 0.536 to 0.655 |
| table | 0.447 to 0.552 | 0.545 to 0.704 | 0.366 to 0.378 | 0.556 to 0.647 |
| table-edit | 0.780 to 1.082 | 2.181 to 2.263 | 0.667 to 0.781 | 2.180 to 2.310 |
| cell | 0.705 to 0.984 | 1.945 to 2.020 | 0.596 to 0.717 | 1.866 to 2.005 |
| table-resize | 0.439 to 0.699 | 0.601 to 0.731 | 0.334 to 0.351 | 0.672 to 0.748 |
| table-merge | 0.479 to 0.620 | 0.313 to 0.448 | 0.358 to 0.487 | 0.314 to 0.405 |
| table-merge-resize | 0.458 to 0.504 | 0.718 to 0.799 | 0.341 to 0.377 | 0.710 to 0.807 |

### What the scripts do

| Task | Work and differences between drivers |
| --- | --- |
| `char` | Toggle an `x` after character 20 of the first of 1,000 paragraphs. Inlay sends keys. NSH presses a command button. Both drivers check the result after each of 40 edits. |
| `long` | Mount 1,500 paragraphs. Inlay opens a preview. NSH opens the editor. |
| `undo` | Make 40 alternating edits in 200 paragraphs and undo them individually. Both drivers check the text after each of the 80 actions. |
| `table` | Mount a table with 121 rows and four columns. |
| `table-edit` | Insert 40 rows into a 41-row table. Both scripts click once per row and verify every count. |
| `cell` | Alternate the first header between `Key` and `xKey` 40 times. Both scripts verify the text after each click. |
| `table-resize` | Drag a divider 80 pixels. Inlay checks that one column grows and the other shrinks. NSH checks for stored column widths. |
| `table-merge` | Merge C and D in a two-by-two table, then split the cell. Inlay checks the rendered width. NSH checks the span and cell count. |
| `table-merge-resize` | Merge the header in an 11-row table and drag 80 pixels. Inlay measures both columns. NSH checks the span and stored widths. |

NSH counts the opening paragraph token in its selection position, so position 21 matches 20 Right keystrokes in Inlay. Inlay checks the length and the characters around the edit. NSH waits for the expected first paragraph on screen. The undo fixture uses `setMeta("closeHistory$", true)` to start a history entry per edit (see `crates/nsh-base/src/rich_editor/extensions/history.rs`). A control run with default grouping failed the first undo check. Discard the previous undo timing: it counted button presses and produced only 41 post-mount commits per session.

The two table editing commands read the model differently. Inlay reads cell marks. NSH walks editor JSON. Both drivers wait for the displayed value. The checks cover the requested state changes, but the drivers need different numbers of frames and commits.

## Editing changes within Inlay

The editor now looks up paragraph boundaries in the existing newline offsets for each text run. A virtual preview can read an individual block without constructing every block first. Plain text skips highlight generation. Etch scans for newlines with `memchr` and computes line cache indices in eight-byte chunks. It still compares the full text and checks typography before using a cached width.

The two builds ran the same fixtures five times per renderer, reversing order each round. The before and after executables had SHA-256 prefixes `680aa00c46a7` and `68b0e9844f16` respectively. Each cell shows the median before and after. Process times in seconds come from untraced runs. The other columns show the median of the five per-session input-frame percentiles, in milliseconds. Each pair had matching frame, node, callback and input sample counts. The long preview has no post-mount input.

| Task | Renderer | Process (s) | p50 (ms) | p95 (ms) | p99 (ms) |
| --- | --- | ---: | ---: | ---: | ---: |
| char | D3D12 | 0.831 → 0.671 | 1.479 → 1.273 | 4.350 → 1.966 | 4.849 → 2.367 |
| char | Vulkan | 0.741 → 0.566 | 1.448 → 1.203 | 4.291 → 1.817 | 4.639 → 2.039 |
| undo | D3D12 | 0.747 → 0.689 | 0.990 → 0.941 | 1.904 → 1.456 | 2.093 → 1.633 |
| undo | Vulkan | 0.642 → 0.593 | 0.976 → 0.949 | 2.029 → 1.489 | 2.308 → 1.592 |
| long | D3D12 | 0.519 → 0.462 | — | — | — |
| long | Vulkan | 0.435 → 0.365 | — | — | — |

Both renderers produced pixel-identical final RGB screenshots before and after the change for `char`, `undo`, `long`, and the 1,500-row Unicode scrolling test. These checks cover the final image of each fixture. The p95 ranges across five sessions did not overlap for these edits:

| Task | Renderer | Before (ms) | After (ms) |
| --- | --- | ---: | ---: |
| char | D3D12 | 4.220–4.524 | 1.756–2.140 |
| char | Vulkan | 4.097–4.490 | 1.653–2.154 |
| undo | D3D12 | 1.884–2.112 | 1.401–1.545 |
| undo | Vulkan | 1.888–2.131 | 1.445–1.680 |

To repeat with two Release builds, keep each executable beside its own SDL library. Use a new output directory for each run:

```powershell
python -B benchmarks/compare_inlay_edits.py --before path/to/previous/inlay-dev.exe --after build/inlay-dev.exe --rounds 5 --out .ci/edit-comparison
```

The new build had lower p50 and p95 in all five pairs for both editing tasks on both renderers. Across 5,800 input frames, the median per-session p95 fell by 55% on D3D12 and 58% on Vulkan for `char`, and by 24% and 27% for `undo`. The local reports and raw frame samples are under `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/editing/matched-ab/`. The comparison with NSH below pools samples across two traced sessions, so the percentiles can differ from these five-run medians.

## Button latency

`benchmarks/compare_action_latency.py` times one awaited Edit button press with `Date.now()`. Both applications insert or remove an `x` at the start of `Hello world` and display the result. The test checks the displayed text after each timed press. Each side ran five sessions of 50 presses. Startup is outside the timer. The clock has millisecond resolution, so a zero sample can represent a short action.

| Implementation | Samples | p50 | p95 | p99 | Range |
| --- | ---: | ---: | ---: | ---: | ---: |
| Inlay D3D12 | 250 | 3 ms | 4 ms | 6 ms | 0 to 7 ms |
| Inlay Vulkan | 250 | 2 ms | 4 ms | 4.51 ms | 1 to 5 ms |
| NSH | 250 | 1 ms | 2 ms | 15.02 ms | 0 to 16 ms |

NSH had lower p50 and p95 values and a higher p99. The interval includes driver scheduling and callback work. See `readyaction.json`.

## Frame and commit traces

Pass `--trace --rounds 2` to collect samples. The script pools the raw samples across rounds before computing percentiles. Each distribution reports its sample count. A count of zero means the test produced no matching samples.

- Etch measures `update_cpu_us` from `begin_bound_frame` through `end_frame`. This includes layout and draw commands. After mount, the driver selects frames with pointer, wheel, key, or text input, callbacks, or state writes. The selection can include test-driver work.
- `frame_total_us` ends after command submission and before process memory sampling. It does not measure time to display a frame. `frame_work_*` and the layout distribution cover all retained frames.
- NSH reports `perf commit` through the mount batch. The script excludes the first commit in each process and converts durations to microseconds.

The table shows sample counts and elapsed time at p50, p95, and p99 in milliseconds. Each row covers two traced D3D12 sessions and their NSH counterparts. A frame and a commit cover different work. Use these counters for diagnosis within each implementation.

| Task | Inlay frames | Inlay p50 / p95 / p99 | NSH commits | NSH p50 / p95 / p99 |
| --- | ---: | ---: | ---: | ---: |
| char | 210 | 1.235 / 1.962 / 2.704 | 80 | 0.130 / 0.223 / 0.361 |
| long | 0 | No samples | 0 | No samples |
| undo | 370 | 0.963 / 1.906 / 3.517 | 160 | 0.165 / 0.356 / 0.517 |
| table | 0 | No samples | 0 | No samples |
| table-edit | 162 | 0.490 / 2.771 / 3.613 | 160 | 5.907 / 11.479 / 12.620 |
| cell | 162 | 0.298 / 1.997 / 2.137 | 160 | 15.182 / 36.655 / 43.732 |
| table-resize | 26 | 0.079 / 0.116 / 0.122 | 2 | 0.778 / 0.794 / 0.796 |
| table-merge | 30 | 0.167 / 0.834 / 0.852 | 8 | 1.081 / 1.426 / 1.484 |
| table-merge-resize | 32 | 0.101 / 0.318 / 0.523 | 6 | 1.204 / 3.833 / 4.151 |

The trace files are `readytrace-default-*.json`. A mount-only task can have no input frames or later commits. Do not treat missing samples as zero elapsed time.

## Memory diagnostics

The NSH table test reached 335.69 to 336.46 MiB across the ten Windows runs. To check why the previous report showed about 71 MiB, I ran the same NSH table once per platform and viewport combination. The Windows setting produced 335.82 MiB at 390 by 844 and 336.11 MiB at 960 by 720. The iOS setting produced 70.72 and 71.01 MiB respectively. In this test the increase tracked the simulated platform. The allocation responsible remains unknown. See `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/viewport/results.json`.

These earlier measurements used separate fixtures. Each pair shows peak working set and peak private commit in MiB. The Etch device test already includes the process and its loaded modules. Subtracting two fixtures cannot isolate allocations owned by the driver.

| Layer / fixture | D3D12 working set / commit | Vulkan working set / commit |
| --- | ---: | ---: |
| Etch bench after `gpu_device(init)` only | 69.7 / 85.2 | 53.8 / 48.5 |
| Inlay test host, no fixture/surface created | 70.4 / 89.8 | 56.4 / 56.1 |
| Inlay surface + QuickJS loaded, test fails before UI render | 79.8 / 97.9 | 62.2 / 67.7 |
| Inlay empty Text UI | 80.6-84.6 / 101-105 | 64.4-64.8 / 69-70 |
| Document model only: 1,500 paragraphs (~120 KB text) | 81.6 / 103.6 | 64.8 / 69.8 |
| RichEditor with a small document | 83.6 / 104.9 | 67.2 / 71.8 |
| RichEditor with the 1,500-paragraph document (before lazy edit) | 86.9 / 108.7 | 69.5 / 73.4 |
| RichEditor long doc, lazy virtual preview before click | 84.5 / 106.4 | 67.7 / 72.0 |
| RichEditor long doc after click (native input armed) | 88.2 / 108.4 | 72.0 / 76.2 |
| RichView rendering the 1,500-paragraph document (before virtualization) | 92.0 / 113.0 | 75.3 / 80.7 |
| RichView virtualized (`height=620`, 1,500 paragraphs) | 84.5 / 106.8 | 68.3 / 71.6 |

The D3D12 process loaded `nvgpucomp64.dll`, `nvwgf2umx.dll`, `nvldumdx.dll`, and `D3D12Core.dll`. The NSH headless process loaded no GPU driver. Increasing the D3D12 target from 64 by 64 to 1920 by 1080 kept the observed peak between 80.6 and 80.9 MiB. An earlier hash-only line cache experiment changed the observed D3D12 peak after activation from 88.3 to about 87.9 MiB. Etch now checks the text bytes again before it reuses a cached width.

## Earlier runs

The following files are local to `.ci/forward/`. The earlier NSH process measurements include the fixed startup wait. The earlier button script did not verify each edit. Do not use these results to rank the editors.

| Files | Contents |
| --- | --- |
| `compact-*.json.log`, `trace9c-*.json.log`, `action-latency.json.log` | Previous process, trace, and button measurements |
| `mem-*.json.log` | Earlier fast-link NSH build |
| `default-release-*.json.log`, `vulkan-release-*.json.log` | Earlier pairs with default NSH Release |
| `aftervirt-*.json.log`, `afterlazy-*.json.log`, `span-*.json.log` | RichView virtualization, deferred input activation, and native table spans |
| `latency-default-*.json.log` | Ten D3D12 sessions each for `char`, `table-edit`, and `table-merge-resize` |
| `trace-default-*.json.log`, `trace9-*.json.log`, `trace9b-*.json.log` | Frame layout, phase sums, and NSH commit counters |
| `collab-multiprocess.log` | Four local Inlay replicas, 4,800 steps, packet loss, duplicate delivery, reordering, and process restarts |

The collaboration run used local IPC. It measured neither a public relay nor an NSH implementation. See the [editing guide](../docs/EDITING.md) for checkpoint and recovery requirements.
