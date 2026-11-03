# fx-os-fileops: align Recycle Bin policy, Undo and registered commands

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-fileops`, branch `wt/fx-os-fileops` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 3, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 3: align Recycle Bin policy, Undo and registered commands

**Inventory rows:** FM-17, FM-23, FM-25. **Verified state:** substantive partial; basic Undo and file associations already exist.

**Evidence:** `sdk/win32/shell/fileop.c:96` says Win32 deletes defer bin trimming to a later native delete; `:106` defines RB_ASSUMED as 512 MiB and `:176` uses it for the quota. `apps/files/operations.inc:158` discards Undo on skipped/kept/partial transfers; `:394` rejects registry command values unless their type is REG_SZ. `tests/host/desktop/file_operations_test.c:32` tests ordinary Undo, with explicit overwrite invalidation at `:49`. `docs/design/file-operations.md:257` documents journal and concurrency limits. Later `fx-dnd2-report.md:33` preserves unsafe-Undo invalidation rather than closing it. Browser download enforcement belongs to excluded fx-beta-download and is not part of this directive.

**Implement:** use actual per-volume capacity and identical eviction/order rules for native and SHFileOperation recycled deletes, without waiting for another application to trim. Serialize shared Undo publication/execution; retain an inverse for successfully completed independent items in a partly skipped batch when it is safe to do so. Keep permanent deletes non-undoable and keep changed-copy/conflicting-original safeguards. Accept and expand REG_EXPAND_SZ association commands using the launching user's environment, with existing argument quoting. Full DDE and restoration of overwritten content are outside this bounded scope.

**Windows behavior/source:** Resource Kit Ch. 10, “Managing the Recycle Bin” (`wrkc10_5.htm:347`, `:363`) describes restore and a percentage capacity limit. Appendix G (`wrkappg_1.htm:222`) defines Undo. Microsoft's [File Types](https://learn.microsoft.com/en-us/windows/win32/shell/fa-file-types) and [Shell verbs](https://learn.microsoft.com/en-us/windows/win32/shell/context) define registered actions. Exact historical overwrite recoverability is not established by this audit, so do not promise it.

**Host tests:** extend native and Win32 file-operation fixtures with 64 MiB/large-volume quotas, identical oldest-item trimming, oversized files, full disk, failed INFO2 updates, concurrent journal writers, a skipped item plus undoable successful items, modified targets and expanded commands containing spaces/unset variables. Test final filesystem state, not merely return codes.

**Size:** L. **Files/ownership:** `apps/files/operations.inc`, `operations.h`, `recycle.inc`, `transfer.c`, `sdk/win32/shell/fileop.c`, file-operation/recycle/shell host fixtures. No new Files menu ownership is needed; coordinate shared operations fixtures with item 1.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-fileops-report.md`.
