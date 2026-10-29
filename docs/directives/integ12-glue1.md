# integ12-glue1: G19 Ctrl+Shift link drop on integration 12

- **Written:** 2026-10-29 16:13 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-integ12-glue1`, branch `wt/integ12-glue1`, from `wt/integ12` (`335874cc4`).

## Failure

`tests.host.desktop.test_window_model.WindowModelTests.test_every_row_equals_a_full_redraw` aborts in mode software at "G19 icon drop targets" (`tests/host/desktop/window_model_test.c:2738`):

```
assert(files_drag_begin(files,2)); pointer_to(200,180); key(0x1d,1); key(0x2a,1);
assert(d.sh.dnd.effect==FM_EFFECT_LINK);   // fails
```

Ctrl+Shift held during a drag must show the link (Create Shortcut) effect, as Windows does.

## Candidates

- **fx-layouts** added a Ctrl+Shift keyboard-layout switch. The Windows default is Left Alt+Shift; Ctrl+Shift switches only when the user chooses it. Even then, Windows does not consume the keys while a mouse drag is in progress.
- **fx-dnd2** changed the drag modifiers and feedback.
- **fx-select** and **fx-keys2** changed key routing on the desktop.

## Scope

Find which merged change breaks this, with evidence from a bisect over the merge commits of `wt/integ12`. Fix the product so that during a drag the modifiers always reach the drop-effect logic and never trigger a layout switch, matching Windows. Keep the test as it is unless its expectation is wrong by Windows behaviour.

Run `test_window_model` and the layout and input tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/integ12-glue1-report.md`.
