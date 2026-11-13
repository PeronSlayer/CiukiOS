# fx-w16r7: Win16 thunk/DDE/clipboard review findings (round 7)

- **Lead:** Claude.
- **Implementer:** Codex (`gpt-6.1-sol`, effort `xhigh`).
- **Date:** 2026-11-13 00:30.
- **Worktree:** `../CiukiOS-wt-fx-w16r7`, branch `wt/fx-w16r7`, at the frozen integration head fb9dd4c1a.
- **Deadline:** host-tested and reported by 2026-11-13 02:30 CET. The lead builds the next hardware image right after.

## Input

The Codex design-conformance review of `57f6be604~1..38d7d2a6b` (fx-bc-w16c generic and flat thunks, DDE, clipboard and metafile adapters):

`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/codex-r7/win16-review.md`

## Scope

Fix the findings in this order, and stop at a consistent tested state if time runs out:

1. **Crash and memory-safety P1s first:**
   - finding 5: the temporary-file construction overwrites the native stack;
   - finding 6: the metafile record arithmetic allows an infinite enumeration loop.
2. **The ownership and lifetime P1s:** findings 1, 2, 3, 4, 7, 8 and 9 (thunk target provenance, the Win16 token across native waits, retention of a loaded NE partner, `ThunkConnect32` token ownership, shared DDE copies, stale ownership records, clipboard block ownership).
3. **The P2s,** if time remains.

## Rules

- Follow Windows 9x behaviour and the Wine sources the existing code already cites. Record the source of each changed sequence in `docs/validation/fx-bc-w16c.md`, in a new section "fx-w16r7".
- Every fix needs a host regression that fails on the old code. Run the existing Win16 host suites:
  - `tests/host/win16` and its related win32 suites;
  - the w16c tests named in `docs/validation/fx-bc-w16c.md`.
- Do not change unrelated areas, and do not touch the `abi.h` layout without an `abi_layout` row.
- Do not commit. Do not run QEMU or image builds.

## Report

Write `build/codex/fx-w16r7.md` in the worktree. It lists:

- each finding: fixed, deferred or disputed, with the reason;
- the files changed;
- the test commands and their results.
