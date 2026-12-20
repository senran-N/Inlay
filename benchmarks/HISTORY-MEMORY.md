# History storage and memory

This report measures the first schema 6 implementation. See [Long paragraphs and history replay](PARAGRAPHS-REPLAY.md) for the next round of changes with the same format.

Schema 6 stores consecutive edits from the same writer together. A gap in the clock starts a new group. Inserts, single-range deletions and undo targets use compact values. Formatting, table and tree operations retain their structured payloads. The log keeps each operation's identity, deleted content and undo target. No automatic checkpoint runs on save. The previous schema and its storage keys are unsupported.

The model holds the compact values in per-writer dictionaries. During restore it validates group bounds, builds the formatted prefix and applies ordered tail edits to the visible pieces. A character inserted and immediately removed needs two records and no visible piece. The model builds the final string once. When clocks overlap or anchors need more context, the event projection resolves the history. A different actor sees the same content and can undo its own edits only.

## Model measurements

Windows, Node 24.14.0. Each row compares five fresh processes per build with alternating order. Numbers are medians; brackets show the observed minimum and maximum. Both versions used the same runner and scripts, with a new process for each workload. Timers exclude forced garbage collection and assertions after each timed phase.

- **Type:** Append 100,000 Unicode scalars (a, 中, 😀, newline repeated), undo every edit, then redo every edit. The archive holds 300,000 operations.
- **Erase:** Start with a one-character seed, insert and erase a character 5,000 times. The final archive holds the seed and 10,000 operations.

Live heap is the increase in Node's `heapUsed` after forced collection while the source document is live. Reopened heap uses the same method with the serialized string already in the baseline and the original document out of scope. These measurements exclude external allocations. Peak RSS includes Node, the timed work, garbage and the reserialization check. It is sampled before the final undo/redo assertions.

| Metric | Before | After | Reduction |
| --- | ---: | ---: | ---: |
| type: archive (B) | 26,205,613 | 1,827,842 | 93.0% |
| type: live heap (MiB) | 129.11 | 19.79 | 84.7% |
| type: reopened heap (MiB) | 146.47 [146.47–146.48] | 19.75 | 86.5% |
| type: peak RSS (MiB) | 557.82 [556.57–558.54] | 197.95 [197.80–198.27] | 64.5% |
| type: serialize (ms) | 115.19 [111.63–131.72] | 37.12 [35.84–37.99] | 67.8% |
| type: open (ms) | 865.00 [761.44–881.43] | 85.02 [78.99–87.44] | 90.2% |
| erase: archive (B) | 1,033,490 | 150,067 | 85.5% |
| erase: live heap (MiB) | 6.95 | 1.40 | 79.8% |
| erase: reopened heap (MiB) | 5.34 | 0.86 [0.84–0.87] | 83.9% |
| erase: peak RSS (MiB) | 85.64 [84.16–85.90] | 62.64 [62.38–62.80] | 26.9% |
| erase: serialize (ms) | 4.66 [4.50–5.08] | 2.34 [2.18–2.81] | 49.8% |
| erase: open (ms) | 44.83 [44.57–47.38] | 5.10 [4.54–6.17] | 88.6% |

In a separate endurance run, both live and reopened documents stayed in memory during verification. Peak RSS was 258.23 MiB. The writer ID was longer, so the full log was 1,827,847 bytes. The explicit checkpoint occupied 250,058 bytes and discarded history. In the separate 20-cycle test (600,000 actions) heap readings after forced GC in cycles 6–20 ranged from 4.96 to 7.08 MiB, median 5.04 MiB. These short tests do not establish long-term stability.

## Default Windows host

The Release builds had SHA-256 prefixes `669974fa175a` and `0a383ef12d1c`. The host kept its 8 MiB QuickJS limit and 100 ms tick budget. This probe starts with one character and alternately appends and removes a single character. An accepted run must restore undo, redo, type through the editor, undo again and reach zero idle script ticks. Each cell shows the median and range in milliseconds for five fresh processes. The failure probes ran once per renderer. The script uses `Date.now()` around `openDocument` only. It measures JSON parsing, validation and model reconstruction, excluding test input generation and subsequent rendering.

| Build and edits after seed | D3D12 | Vulkan |
| --- | ---: | ---: |
| Before: 3,000 | 73 [68–78] | 68 [65–78] |
| Before: 4,000 | Allocation failed | Allocation failed |
| After: 3,000 | 6 [5–7] | 6 [4–7] |
| After: 4,000 | 7 [6–11] | 7 [7–8] |
| After: 10,000 | 19 [17–22] | 18 [17–19] |
| After: 18,000 | 34 [31–38] | 31 [31–32] |
| After: 22,000 | Out of memory | Out of memory |

The checked-in `restore.test.tsx` also compares the saved archive, undoes and redoes, serializes again and opens a second replica while the first stays live. All five 10,000-edit runs on each renderer passed. The continuous editing fixture ran 1,000 actions on each renderer with zero idle ticks.

Capacity depends on how many pieces remain visible, their attributes, the operation order and how many documents are live. A separate probe with 10,000 visible single-character inserts passed but still had slow input frames. These limits apply to different workloads. Mixed structural edits and hidden cursor anchors can require expansion of the whole log. Reconnecting an empty peer can also produce a large packet. Complete history still grows with edits. Use [coordinated checkpoints](../docs/EDITING.md) when it is safe to discard history.

## Editorial drafts

The `editorial:6` index references chunks for the first archive and the differing middle of the second. The writer verifies full chunk equality before reusing a key. It saves changed chunks first and publishes the new index last. An interruption before that write keeps the previous pair selected. The next attempt also retries cleanup of orphaned chunks. A missing chunk stops loading.

The comparison used the same schema 6 strings for both storage implementations. Each scenario ran five times in Node. The meter counted the packaged host's 44 fixed bytes, 8 bytes per entry, UTF-8 keys and UTF-8 values. It enforced the packaged quotas and read back each selected pair. This measures storage bytes, not disk latency or the heap used by a packaged application.

| Scenario | Old storage | New storage |
| --- | ---: | ---: |
| Two offline writers after three saves (210,128 and 210,127 bytes) | 841,044 B | 245,791 B |
| Second save of two similar 210,004-byte strings | 840,542 B | 210,285 B |
| Update of two similar 630,004-byte strings | Exceeded quota | 630,506 B (714,467 B peak) |
| Replace the smaller pair with two single-character drafts | 420,343 B | 175 B |

The last saved pair must fit alongside the changed chunks during a commit. Divergent edits can exhaust the quota. A repeated prefix can prevent the search from finding an otherwise reusable shifted chunk. Older drafts remain on disk and count toward the quota. See [Editorial](../examples/editorial/README.md) for failure handling.

## Reproduce

From the Inlay project root, use the Release build and run each command in a separate process:

```powershell
node --expose-gc benchmarks/rich_memory.mjs src/modules/rich.mjs 100000 type
node --expose-gc benchmarks/rich_memory.mjs src/modules/rich.mjs 10000 erase
node --expose-gc benchmarks/rich_endurance.mjs 100000 1
node --expose-gc benchmarks/rich_endurance.mjs 10000 20
foreach ($api in 'direct3d12','vulkan') {
    foreach ($case in 'restore','continuous') {
        ./build/inlay-dev.exe test "benchmarks/editor/$case.test.tsx" --width 960 --height 720 --renderer $api --trace --json
    }
    ./build/inlay-dev.exe test examples/editorial --width 960 --height 780 --renderer $api --trace --json
}
```

Local evidence: `.ci/forward/review-ses_d7c663300ffdz9aSxkQEY2S1JV/scale/memory/`. See `before.mjs` for the baseline, `ab8.json` for the 20 Node processes, `timings/` for Release comparisons, `checked-*` for both stress fixtures, `drafts/verified.json` for storage accounting and `ctest.log` for the selected suite.
