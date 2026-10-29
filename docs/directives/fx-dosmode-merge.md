# fx-dosmode-merge: resolve the merge of integration 12 into fx-dosmode

- **Written:** 2026-10-29 15:49 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosmode`, branch `wt/fx-dosmode` (`fd6e37cc2`: Restart in MS-DOS mode and per-program MS-DOS mode).
- **Merge in progress:** the lead started `git merge wt/integ12`. Integration 12 contains fx-pif (DOS program properties: shortcut key, Run state, memory limits, fonts, reserved keys, PIF import/export, `DESK_DOS_POLICY`) and many shell and Win32 features.
- **Conflicted files:** `apps/desktop/protocol.h`, `apps/desktop/shell.c`, `apps/desktop/shell.h`, `apps/dosbox/dosbox.c`, `apps/dosbox/window.h`, `docs/design/dos-program-properties.md`, `docs/developer-api.md`, `tests/host/desktop/dosbox_properties_test.c`, `tests/host/desktop/test_dosbox_properties.py`.

## Scope

1. **Keep both features completely.**
   - fx-pif's property pages, profile version, PIF reader and writer, DOS policy message and launch-argument fix.
   - fx-dosmode's Advanced dialog, MS-DOS mode configuration, Shut Down choice and session flow.
   - Both extend the same DOS program profile and property sheet. Merge them into one profile version with one migration path from every older version, and one Program page where the Advanced button sits beside fx-pif's fields as in Windows 98.
2. **Opcodes.** Integration 12 owns `DESK_FOLDER_PATH = 97`, `DESK_FOLDER_OPEN = 98` and `DESK_DOS_POLICY = 99`. Renumber fx-dosmode's `DESK_DOS_MODE` to **100** and update every user and test.
3. **API reference.** Regenerate `docs/developer-api.md` with `scripts/gen_api_reference.py`; never hand-merge it. Keep the docs' sections from both sides.
4. Run sequentially with `nice -n 19`:
   - `tests.host.desktop.test_dosbox_properties`;
   - `tests.host.desktop.test_desktop`;
   - `tests.host.desktop.test_window_model`;
   - `tests.host.desktop.test_g18_shell`;
   - `tests.host.desktop.test_v3`;
   - `tests.host.desktop.test_interaction`;
   - `python3 scripts/gen_api_reference.py --check`.

   The lead runs `lost-lines.py` afterwards; no feature line of either side may be lost.

## Rules

- Resolve conflict markers and edit files only. Never run `git add`, `git commit` or `git merge`.
- Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-dosmode-merge-report.md`.
