# fx-userr7: USER review findings of fx-bc-w32q rounds 5-6

- **Lead:** Claude.
- **Implementer:** Codex (`gpt-6.1-sol`, effort `high`).
- **Date:** 2026-11-13 00:30.
- **Worktree:** `../CiukiOS-wt-fx-userr7`, branch `wt/fx-userr7`, at the frozen integration head fb9dd4c1a.
- **Deadline:** host-tested and reported by 2026-11-13 02:30 CET. The lead builds the next hardware image right after.

## Input

The Codex design-conformance review of `7b901c85d` and `6402a0001` (USER creation clamping, activation, z-order, WM_NC*, paint):

`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/codex-r7/user-review.md`

## Already fixed — check, do not redo

The review read revisions before fx-sfix-r7. Check each finding against the current tree first:

- Findings 1 and 2 are already fixed by fx-sfix-r7:
  - the style-bit collision: `DESK_V3_BORDER` and related bits moved to 512/1024/2048;
  - `DispatchMessageW` now shares the post-WM_PAINT handling.
- `docs/validation/fx-sfix-r7.md` records those changes.

## Scope

Fix findings 3 to 13 and the rest of the P2 list, following Windows behaviour as Wine 10.0 implements it. Record the Wine file and function for each sequence. The findings are:

- the preliminary clamping and the limit refusal;
- the cached min/max answer;
- activation focus;
- the `WM_ACTIVATEAPP` thread identifier;
- implicit styles before the CBT hook;
- clamping of sizable children;
- `WM_NCCREATE` text;
- the paint order of transparent siblings;
- client validation;
- the shape of NC update regions;
- the remaining items.

Stop at a consistent tested state if time runs out. Leave the remaining items listed as deferred.

## Rules

- Every fix needs a host regression that fails on the old code.
- Run these and report the results:
  - `tests/host/win32` user32, dialogs, input and window-model tests;
  - `tests/host/desktop` owned_dialogs and v3 tests, if the desktop protocol is touched;
  - the strict 31-unit gate `python3 -m unittest tests.host.win32.wine.test_w32a_controls`, which must stay 31/31.
- Do not change `apps/desktop` unless a finding requires it.
- Do not commit. Do not run QEMU or image builds.

## Report

Write `build/codex/fx-userr7.md` in the worktree. It lists:

- each finding: fixed, already fixed, deferred or disputed;
- the files changed;
- the test results.

Also add a section "fx-userr7" to `docs/validation/fx-bc-w32q.md`.
