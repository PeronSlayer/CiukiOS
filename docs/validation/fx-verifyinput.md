# fx-verifyinput: Start-menu keys during the first DOS image verification

## Cause (from the code and the calibration serial logs)

Runs `bcf627bc` and `0f667006` (image `ee36794b`) show the verifier (`dos-image`, idle class, own task)
taking 85 s with 833 pauses. The verifier does not run on the desktop thread and holds no desktop lock,
so the desktop kept running. The defect is in how the Start menu consumes keys: its folder-backed contents
(Programs, Games, the Trial shortcut) come from a snapshot built by the `customize` worker
(`apps/desktop/customize_runtime.inc`), which is rebuilt on every menu open (`custom_refresh`). Under
the contended disk the scan is slow, so Ctrl+Esc, P, G, Enter, T, Enter were applied one by one to the
stale menu (Games missing: G matched nothing, Enter ran the highlighted StartUp row), and the snapshot
landing mid-sequence rebuilt open menus under a kept highlight index.

## Fix

`apps/desktop/shell.c` (`menu_keys_blocked`, `menu_key_hold`, `desk_shell_menu_keys_service`): while the
snapshot is pending, menu key presses are queued in order (32 deep, modifiers kept) and replayed, each
re-checking the pending state, once the worker has published. The wait is bounded (10 s) so a stuck
worker cannot swallow keys. `apps/desktop/customize_runtime.inc` provides the predicate
(`custom_snapshot_pending`: worker busy, pending, result unpublished or refresh requested);
`apps/desktop/desktop.c` replays after `custom_service`. Windows 98 builds menus from the file system
inside the keystroke, so type-ahead never meets a half-built menu; this reproduces that visible behaviour.

## Test

`tests/host/desktop/taskbar_custom_test.h` `g20_type_ahead` (run by `tests.host.desktop.test_taskbar`).
It failed before the fix (`held_count==3` assertion: keys were applied to the stale menu) and passes after.

## Sources

- Raymond Chen, Windows 95 input queue behaviour: https://devblogs.microsoft.com/oldnewthing/20130605-00/?p=4163
- Microsoft, About Keyboard Input (keys queue in order to the focus thread): https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input
- Windows 95/98 system message queue model: https://devblogs.microsoft.com/oldnewthing/?p=16663
