# Long paragraphs and history replay

A single unbroken 10,001-byte ASCII paragraph took about 66 ms per input frame at p95 even with a single text run. Splitting the same number of bytes over 5,000 short lines took about 1.4 ms. The original wrapper repeatedly shaped the remaining text from each visual line. The original model also built one layout piece per inserted character. The tests below measure the two changes together and isolate history replay in Node.

## Windows editor

Five rounds alternated two Release executables (SHA-256 prefixes `0a383ef12d1c` and `78822348595f`) at 960 × 720. The table shows the median and range of per-process input-frame CPU update p95, in milliseconds. The samples include input dispatch and host updates. They exclude the wait for a presented frame. Other processes ran on the same machine, including builds and other tests. The slowest baseline measurements varied widely under load. The previous ASCII-only stage also showed disjoint ranges on both renderers (`final-paired/`).

| Fixture | Renderer | Before (ms) | After (ms) | Reduction |
| --- | --- | ---: | ---: | ---: |
| visible | D3D12 | 85.171 [68.695–97.017] | 2.055 [1.876–2.817] | 97.6% |
| visible | Vulkan | 75.289 [73.062–108.736] | 2.116 [1.876–4.716] | 97.2% |
| styled | D3D12 | 535.985 [336.826–603.930] | 7.641 [7.253–8.183] | 98.6% |
| styled | Vulkan | 403.649 [227.232–1066.804] | 7.891 [7.352–10.668] | 98.0% |
| han | D3D12 | 103.609 [96.403–121.217] | 5.262 [5.093–15.391] | 94.9% |
| han | Vulkan | 101.464 [97.801–148.284] | 5.516 [5.086–10.724] | 94.6% |

- `visible` restores 10,000 individual ASCII insertions after a one-character seed. It checks an ID inside the paragraph and performs four type/undo cycles at the end.
- `styled` starts with the same text in one run and makes one character bold at byte 5,000. It edits the end and checks that undo preserves formatting.
- `han` starts from a 2,976-character Chinese paragraph including commas and full stops, types a trailing Latin character and undoes the edit.
- `mixed` alternates insertion and deletion 5,000 times, applies bold to the seed and opens the archive. It then checks two hidden peer anchors, undo/redo and new input. The previous executable exceeded its script tick on both renderers before the first frame. The new one opened the archive in 36 ms [36–55] on D3D12 and 37 ms [36–58] on Vulkan. The timer spans `openDocument()` only. Both builds used the default script heap and tick budgets.

The comparison included 70 successful sessions, two failed mixed-history probes and one timed-out baseline Vulkan visible run. Its trace is retained as `vulkan-visible-before-0-failure.json`. A fresh baseline run filled that cell after the paired run. Independent percentile calculations from 740 input frames agreed with the CLI. All successful runs had zero idle JavaScript ticks. Short sessions have few input samples, so the five-run ranges matter.

### Wrapping

Etch carries the scan for spaces across visual line breaks. When the active font and text permit it, the wrapper uses validated ASCII advances while respecting the same shaping chunk boundaries and kerning pairs. For a single styled range the fast path first checks the complete shaped glyphs against the fast fonts. It stops kerning across style boundaries. Multiple styles, complex pairs, RTL and inline insets still enter the full shaping path. The single-style check is bounded by the shaping run limit.

For long paragraphs with Han characters, the full shaping path can reuse the remaining cluster advances across several rows. Each glyph must match exactly one grapheme, the direction must stay left-to-right, and HarfBuzz must allow independent breaks. Etch preserves break restrictions around punctuation. It shapes again after a font revision change, at the batch boundary, or when the next row could inherit a different script. Adjacent unsupported scripts, combining sequences and extended runs beyond a single shaping chunk can still be expensive. A separate Vulkan probe with a leading Latin letter followed by 6,000 unbroken Han characters still measured 76 ms at p95. The fast path needs a shaping run that reaches the end of the paragraph.

In Etch's isolated plain-ASCII probe, median wrap cost at 5,001 / 10,001 / 20,001 bytes was 0.123 / 0.242 / 0.473 ms. A differential comparison covered 724 inputs and 62,023 callback records; line offsets, indexes and width bits matched. A second comparison rendered text with kerning pairs and a bold range in both themes and renderers. The old and new screenshots matched pixel for pixel. The Chinese fixture also matched in all four combinations.

## Document model

Inlay groups consecutive plain scalar insertions by writer and clock when they can share an offset table. Slices retain the original character IDs. Before replay the model identifies externally referenced records and takes the last toggle for each target by clock. It can omit an erased leaf from the view while preserving its log record. A late remote child or a requested cursor can still use that leaf. Cursor replay handles the current peer endpoints together. Reopening an ordered suffix checks each consecutive undo/redo target and applies only the net movement of the history cursor. Schema 6 and packet identity are unchanged.

Five alternating rounds used 40 fresh Node 24.14.0 processes. The samples below report medians and ranges. Heap values are changes in `heapUsed` after forced collection and exclude external storage. Process RSS includes the runtime, temporary allocations and garbage. The archived bytes did not change.

- `type`: 100,000 Unicode inserts, 100,000 undos and 100,000 redos. The full archive remains 1,827,842 bytes. The first implementation reduced heap usage but slowed opening from 83 to 110 ms in an earlier comparison. Applying the net movement of successive toggles eliminated that slowdown. Append, undo and redo time ranges still overlap between the final two builds.
- `visible`: 10,000 individual insertions, one bold character in the middle. The cursor endpoints are both visible.
- `mixed`: 5,000 insert/erase pairs followed by formatting. The cursor endpoints are both hidden. The first lookup now incurs an extra replay for those IDs. This moves work out of loading and into the first request for a missing position. The model caches the resolved peer positions for that view.
- `hidden`: The same pairs without formatting. Both versions first build the tail directly. The new replay expands only the required records for the cursor query.

| Workload | Measurement | Before | After |
| --- | --- | ---: | ---: |
| type | Live heap (MiB) | 19.787 [19.786–19.788] | 7.339 [7.339–7.34] |
| type | Reopened heap (MiB) | 19.748 [19.747–19.748] | 5.901 [5.9–5.901] |
| type | Peak RSS (MiB) | 198.203 [197.461–198.613] | 161.371 [160.848–162.211] |
| type | Open (ms) | 81.955 [77.875–88.416] | 28.641 [28.07–29.062] |
| visible | Heap after cursor lookup (MiB) | 4.551 [4.537–4.557] | 0.404 [0.403–0.404] |
| visible | Peak RSS (MiB) | 73.547 [72.785–74.324] | 53.102 [52.961–53.688] |
| visible | Open (ms) | 47.744 [44.48–54] | 9.578 [9.495–9.716] |
| visible | First cursor lookup (ms) | 0.127 [0.119–0.445] | 0.271 [0.203–0.391] |
| mixed | Heap after cursor lookup (MiB) | 2.485 [2.482–2.486] | 0.966 [0.951–1.438] |
| mixed | Peak RSS (MiB) | 72.703 [72.664–73.25] | 56.578 [56.316–57.352] |
| mixed | Open (ms) | 44.903 [40.69–50.851] | 10.541 [10.201–11.433] |
| mixed | First cursor lookup (ms) | 0.117 [0.115–0.149] | 4.084 [3.289–4.462] |
| hidden | Heap after cursor lookup (MiB) | 2.514 [2.51–2.514] | 1.003 [1.003–1.003] |
| hidden | Peak RSS (MiB) | 70.492 [70.281–70.793] | 54.977 [54.84–55.164] |
| hidden | Open (ms) | 5.063 [4.954–5.831] | 5.419 [5.298–5.698] |
| hidden | First cursor lookup (ms) | 28.587 [24.84–34.69] | 4.986 [4.709–5.433] |

## Correctness and boundaries

The regression tests compare Unicode scalar positions, UTF-8 and UTF-16 offsets, line identities, pre-edit virtual views, undo branches and remote children of previously erased anchors. Additional comparisons against the previous implementation covered 12,000 tail edits and 2,602 writer/peer reopens, 3,200 mixed steps, 1,440 edits following 3,840 single-character insertions, and 7,095 out-of-order operations with 480 intermediate checkpoints.

The number of live references, the distribution of formatting and the number of writers affect memory usage. Many independently styled or referenced characters still need separate pieces. Large selections may still produce one ID per operation. The log retains deleted text until an explicit [checkpoint](../docs/EDITING.md). These measurements cover the tested workloads, not a universal size guarantee.

The full 20-cycle release test performed 600,000 actions. Node heap usage after forced GC in cycles 6–20 stayed between 5.048 and 5.133 MiB. It is a short-run retention check only.

The final Inlay build passed all 56 selected CTest entries, both sets of 37 UI checks, and 36 Node checks. The Etch Unity and modular builds passed the i18n suite and four selected CTest entries each. An earlier run of the sortable drag check exceeded its 1.5 ms layout budget at 2.088 ms, and one of five isolated repeats measured 1.537 ms. All had zero JavaScript ticks. Re-linking the same standalone test with the old and new Etch libraries and alternating 12 times each produced 24 passes. The timing spike remains unexplained. The original limit is unchanged.

## Reproduction

From the Inlay project root with the matching Etch Release build:

```powershell
foreach ($api in 'direct3d12','vulkan') {
    foreach ($case in 'visible','styled','han','mixed') {
        ./build/inlay-dev.exe test "benchmarks/editor/$case.test.tsx" --renderer $api --width 960 --height 720 --trace --json
    }
}
foreach ($case in 'visible','mixed','hidden') {
    node --expose-gc benchmarks/rich_replay.mjs src/modules/rich.mjs 10000 $case
}
node --expose-gc benchmarks/rich_memory.mjs src/modules/rich.mjs 100000 type
node --test tests/rich_history_test.mjs
```

Local evidence lives under `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/scale/memory/pieces/`. See `integrated/summary.json` and the adjacent traces, `accepted.json` for model samples, `before.mjs` for the comparison module and `visual/` for the rendering comparison. See `han-final-ctest.log` for the final suite and `accepted-ctest.log` for the original drag failure. The native probes are in `../Etch/.ci/wrap-cost/`.
