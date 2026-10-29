# fx-topmost-merge: native topmost windows with integration 12

- **Written:** 2026-10-29 16:57 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-topmost`, branch `wt/fx-topmost` (`6e9862e21`).
- **Merge in progress:** the lead started `git merge wt/integ12`. Conflicts: `apps/desktop/client.c`, `apps/desktop/protocol.c`, `apps/desktop/protocol.h`, `docs/developer-api.md` and `tests/host/abi_layout_test.c`.

## Scope

1. **Opcodes.** Integration 12 owns these desktop protocol opcodes:
   - `DESK_FOLDER_PATH = 97`;
   - `DESK_FOLDER_OPEN = 98`;
   - `DESK_DOS_POLICY = 99`;
   - `DESK_DOS_MODE = 100`.

   Renumber fx-topmost's `DESK_SET_WINDOW_FLAGS` to **101** and update every user, validator (`protocol.c`), ABI row (`abi_layout_test.c`) and test.
2. **Keep both sides completely.** In `client.c`, the launch permissions and message handling of integration 12 (Quick View, DOS settings, DOS policy, DOS mode, folder open) and fx-topmost's window-flags handling and topmost band ordering.
3. Regenerate `docs/developer-api.md` with `scripts/gen_api_reference.py`; never hand-merge it.
4. Run sequentially with `nice -n 19`:
   - `tests.host.test_display_driver_model` (ABI oracle);
   - the taskbar and toolkit tests fx-topmost ran;
   - `tests.host.desktop.test_desktop.DesktopTests.test_native_production_model`;
   - `tests.host.desktop.test_dosbox_properties`.

## Rules

- Resolve conflict markers and edit files only. Never run `git add`, `git commit` or `git merge`.
- Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-topmost-merge-report.md`.
