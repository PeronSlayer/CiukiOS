# fx-menuhold: keys typed while the Start menu loads are lost or launch the wrong item

- **Written:** 2026-11-02 04:08 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-menuhold`, branch `wt/fx-menuhold` from `wt/beta-img10` (`d918d2267`).

## Evidence

On beta-img10 (image `43cc51c9`), 12 of 16 DOS gameplay rebinds failed twice, three QEMU at a time. On beta-img9 the same failure appears in some runs. The step is `vm`, the launch step: `timeout after 240 s waiting for [launch-stage] name=dosbox`.

Every failing run carries `[desktop] menu snapshot ms=~4700 held=3 replayed=1`. Every passing run carries `held=5 replayed=5`, `held=1 replayed=1`, or no record. The table below lists the run directories under `build/test-runs/dos-calibration/` of each worktree.

| Image | Failing (`held=3 replayed=1`) | Passing |
| --- | --- | --- |
| img10, `/home/peronslayer/Desktop/CiukiOS-wt-beta-img10` | `759ddcbe`, `15cbee8e`, `5b6b6bad`, `7769f30e`, `8f3d3b24`, `f086675a` | none kept (passing runs are deleted) |
| img9, `/home/peronslayer/Desktop/CiukiOS-wt-beta-img9` | `079d7832`, `1c42b8ae`, `b0443178` | `0004dd70`, `07a71eea` |

In `759ddcbe`:
- `[desktop] launch name=files` comes right after the snapshot record (serial lines 516–540), and a second Files launch follows;
- the screen (`screen-fail.ppm`) shows two Files windows on C:\, with "Cannot open the folder. The file or folder cannot be found." over an empty listing that reports 105 MB free.

The harness keys come from `scripts/test/dos_games.py:778-779`, with a 1 s pause between keys:
- `menu-refresh`: `ctrl+esc, p`, then sleep 5, then `esc, esc`;
- `launch`: `ctrl+esc, p, g, ret, t, ret`.

The code is `apps/desktop/shell.c`:
- `menu_keys_blocked`, `menu_key_hold` and `desk_shell_menu_keys_service`, around line 5645 (from fx-verifyinput);
- the hold site, around line 6428;
- the menu open, around line 1034.

`desk_shell_menu_keys_service` drops every remaining held key as soon as `levels` becomes 0.

## Scope

1. **Find the exact sequence.**
   - Which keys are held?
   - Which replayed key closes the menu, and why does it launch Files instead of opening Programs?
     - Is it an accelerator that matches a different item while the snapshot is partial?
     - Is it a replay against a menu rebuilt under the held key?
     - Is it the `menu-refresh` `esc, esc` landing in the next menu open?
   - Why does C:\ then show "Cannot open the folder" over an empty listing? That is a second defect: Files must list C:\.

   Reproduce it in the desktop host tests (`tests/host/test_desktop*` / the shell harness) with the snapshot delayed by 4.7 s and the harness key timings.
2. **Fix the class, following Windows 98 type-ahead semantics.**
   - Keys typed into a menu apply, in order, to the menu as the user will see it.
   - A key that closes or replaces the menu passes the remaining keys on to whatever then has focus, exactly as if they had been typed after it. They are not silently dropped.
   - No key reaches an item that was not visible when the key applies.
   - Check every other place that holds or replays input, such as the desktop's scripted-input replay in `desktop.c:175` and the folder service waits, for the same drop.
3. **Find why the Start menu snapshot takes about 4.7 s in QEMU** (`wait=folder-service` stall records), and make it fast or record the cause. Windows 98 builds the menu inside the keystroke.
4. **Tests** (`nice -n 19`):
   - the desktop host suites (`tests/host/test_desktop*.py`, the shell C tests);
   - `scripts/test/host_kernel_tests.sh --dosvm`;
   - H57 `--deice`.

   Add a regression test for held-key replay across a menu close.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-menuhold-report.md`.
