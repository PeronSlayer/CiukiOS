# integ12-glue2: host suites of integration 12 after the canonical build

- **Written:** 2026-10-29 19:15 by the lead. Implementer: a Claude Sonnet agent (Codex is out of usage until 2026-11-04).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-integ12-glue2`, branch `wt/integ12-glue2` from `wt/integ12` (`71a529106`).

The fx-cursors agent ran these on a clean snapshot of integration 12 (`16f8ea203`) and got identical failures there, so they belong to integration 12 itself, not to its last merge. The lead also saw the `test_desktop` failures directly.

## Items

1. **Golden frames.**
   - Failing: `tests.host.desktop.test_v3` (all 42 frames differ from `v3-goldens.json`), and in `test_desktop` the look reference frames, the Run dialog, the interactions, the Start orb and the display modes.
   - Likely cause: the language indicator "EN" in the tray (fx-layouts), or other integration-12 rendering changes.
   - For every frame:
     - render it and diff it against the old golden's image where one can be rebuilt;
     - check that the difference is limited to the expected area (the tray indicator, or a documented integration-12 change);
     - only then re-pin.
   - List each re-pinned frame with its cause. A difference outside an expected area is a defect: report it, do not re-pin it.
   - The Shut Down frame was re-pinned by the lead in `e9b05a262` for the CiukiDOS mode label; check it still passes.
2. **`tests.host.desktop.test_control_jobs` fails to compile.** `apps/control/main.c` includes `<ciuki/runtime.h>` since fx-fontinstall (`dccb0ce8b`), and on the host that needs `reent.h`. Fix the host include setup the way the other control tests provide the runtime header, without changing the target build.
3. **`AppCaseReplayTests` setup fails** (`test_desktop`). `apps/files/people.c` includes `control/profile_lock.h`, which includes `<signal.h>`, and its `ILL_*` macros clash with `abi.h`. Fix the inclusion order or scope so that both the target and the host builds compile.
4. **`test_shell_launcher` aborts** (SIGABRT). Capture its stderr, find the cause and fix it, in the product if it is a product defect.
5. **`test_actual_desktop_payload_fat_readback` and `test_build_provenance_and_payloads` error.** Find out whether they need the canonical build outputs; this worktree has none, but the lead's `../CiukiOS-wt-integ12` has a canonical build of `16f8ea203`'s parent line. If they do, say so, and do not copy images.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the tests sequentially with `nice -n 19`:
  - `test_v3`, `test_desktop`, `test_control_jobs`, `test_deskui`, `test_appearance`, `test_theme`;
  - `tests.host.win32.user32.test_user32`.
- Write the report to `build/codex/integ12-glue2-report.md`.
