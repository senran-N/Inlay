QuickJS-NG v0.18.0
https://github.com/quickjs-ng/quickjs/tree/v0.18.0
commit d7215b0ad3fc2c562e8317fd9bca058fd4863804
The vendored VM core has one local writer integration (below).
cutils is header-only in this release. No quickjs-libc/std/os modules are built.

## Local optional-root snapshot integration

Pristine bundled v0.18.0 `quickjs.c` SHA-256 (Git file content, LF):
`51b1d3919ffe812d0e01793f85d347bcea48c924c11262c5c5f00df1e4759d74`. Upstream license and public headers remain unchanged.
`inlay-hook-snapshot.{h,inc}` are project-owned, not upstream files. The implementation is private
to this one writer translation unit and excluded when the Inlay snapshot build
definition is absent. No second VM, public clone flag, or alternate wire format.

**On upgrade:** compare the current `quickjs.c` against the clean vendor pin
before replacing it (for example, `git diff --no-index path/to/clean/quickjs.c
third_party/quickjs-ng/quickjs.c`). Reapply only the following integration:
- Share writer initialization, atom-header/checksum finalization, and table
  cleanup with the public upstream writer. Keep the unchanged stock reader.
- Preserve the existing nontransferability decisions (unsupported values and
  property types are different from time, allocation, and budget errors).
- In data-only mode, slow array index lookup must not call getters or proxy
  traps, including inherited indices. Stock JS_WriteObject still resolves them.
- Recheck insertion/rehash order and atom inverse-map semantics before accepting
  suffix rollback; confirm object and atom indices agree with the stock reader.
  Recheck writer polling, retained-byte accounting and count compaction.
- Review the private version/format assertion. Run `ctest -R inlay_snapshot_contract`
  for the real encoder and failure/retry boundary, and run the full product tests
  (including the workbench graph/budget fixture and real HMR/render geometry).
  Standard writer bytecode still runs normal bootstrap and script smoke tests.

The application-facing migration policy and inherited sparse-array behavior are
in `docs/QUICKSTART.md`. This is a local integration; no upstream support is implied.
