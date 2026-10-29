# fx-layouts-merge: per-layout virtual keys on the shared scan-code table

- **Written:** 2026-10-29 16:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-layouts`, branch `wt/fx-layouts` (`b46f72818`, 19 layouts).
- **Merge in progress:** the lead started `git merge wt/integ12`. The only conflict is `sdk/win32/user32/layout.c`.

## The conflict

- Integration 12 (fx-keys2) replaced USER32's local scan-code-to-VK table with the shared `ciuki_input_vk(layout, code)` in `apps/desktop/input_vk.h`. The native toolkit and Win32 now use one table: `VK_APPS` and E0 5D, Ctrl+Break, SysRq.
- fx-layouts edited the old local table and `u32_scan_vk`.

## Scope

1. Keep the shared `input_vk.h` as the single source.
2. Move fx-layouts' per-layout virtual-key rules into it. Windows assigns VKs per layout: QWERTZ swaps the Y and Z virtual keys, AZERTY moves A, Q, W, Z and M, and the OEM keys differ per layout. Both the native toolkit and Win32 must agree on them.
3. Keep every fx-keys2 special case.
4. Remove the duplicate local table from `layout.c`.
5. Run the layout tests, `tests.host.win32.user32.test_user32`, `tests.host.win32.input.test_input` and the desktop keymap/input tests sequentially with `nice -n 19`.

## Rules

- Resolve conflict markers and edit files only. Never run `git add`, `git commit` or `git merge`.
- Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-layouts-merge-report.md`.
