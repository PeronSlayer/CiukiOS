# fx-accuninst: an acceptance case that uninstalls installed programs end to end

- **Written:** 2026-10-31 13:04 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accuninst`, branch `wt/fx-accuninst` from `wt/integ-beta`.

## Why

The 1.0 Beta includes a manager of installed programs that can uninstall them, the bundled freeware titles among them. The manager exists:
- Control Panel, Add/Remove Programs, in `apps/control/programs.c` and `components.c`;
- installer registration in `apps/desktop/installer_registry.c` and `win32_registry.c`.

`tests/suites/acc-t23.json` has no case that uninstalls anything, so the feature has never been proven at runtime. The Beta bar is a fully working OS: an uninstall that leaves files, shortcuts, registry keys or a stale list entry behind is a defect.

## Scope

1. **Research first.**
   - Read how Windows 98 Add/Remove Programs works: the `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\<key>` values `DisplayName` and `UninstallString`, the program's own uninstaller, list refresh, and shortcut and folder removal. Sources: the Resource Kit in `build/rskt/` and Microsoft's documentation of the Uninstall key.
   - Cite the sources in `docs/validation/fx-accuninst.md`.
   - Read how CiukiOS registers:
     - DOS titles installed by the acc-install-* routes;
     - the Win32 installers (the acc-installshield5 test archive, the Quake III Demo setup);
     - the bundled titles.
2. **Audit the manager against that behaviour** with host tests. Fix every gap the tests find:
   - every installed program appears in the list;
   - removing one runs its uninstaller (Win32: its `UninstallString`, for example `IsUninst.exe` with its log) or the native removal (DOS titles, bundled titles);
   - its files, Start menu shortcuts and folder, desktop icon and registry keys are removed;
   - the list refreshes;
   - a program that is running, or whose uninstaller fails, reports an error and leaves a consistent state;
   - a Standard user cannot remove a machine-wide program; an administrator can (the user-security rules).
3. **Add runtime acceptance cases** to `tests/suites/acc-t23.json`, in the existing style (steps, `[...]` records, assertions). Add the serial records the cases need, rate-limited and in the existing `[control]` or `[desktop]` style. Cases:
   - `acc-uninstall-dos`: uninstall a DOS title installed earlier in the same run;
   - `acc-uninstall-win32`: uninstall the program installed by acc-installshield5's test archive;
   - `acc-uninstall-bundled`: uninstall one bundled freeware title, then check that a later boot does not bring it back.

   Each case verifies the list, the files, the shortcuts and the registry afterwards, through `sectest` or an existing probe. Do not invent new probe channels when one exists.
   - Order the cases after the installs they depend on.
   - Update `scripts/test/acceptance*.py` and the runner contract tests if the case schema requires it.
4. **Tests.** Run with `nice -n 19` and leak detection:
   - the Control Panel and desktop host tests that cover programs and installers (`tests/host/desktop`, the control tests);
   - `tests/host/win32/installers/`;
   - `tests/host/security`;
   - `python3 -B -m unittest discover -s tests/host -p "test_runner_contract.py"` and the acceptance script tests.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds: the lead runs the new cases on the next image.
- Never copy game bytes into tracked files, and do not name commercial titles in new tracked text beyond what acc-t23.json already names.
- Write the report to `build/codex/fx-accuninst-report.md`, with the exact case ids, what each one checks, and what the lead should look for in the serial log.

## Lead decisions, round 2 (2026-10-31 14:12)

Round 1 is committed on `wt/fx-accuninst` as `3950c9784`. It fixed G2–G8 and added the cases `acc-uninstall-win32`, `acc-uninstall-bundled` and `acc-uninstall-dos`. The Beta bar is a fully working OS, so the open gaps are fixed now:

1. **Win32 case.** The NSIS installer fixture is accepted for `acc-uninstall-win32`. The IS5 test archive registers nothing.
2. **G1, DOS titles installed in the DOS Box.**
   - They must be listed and removable. `acc-uninstall-dos` becomes an active blocking case.
   - Prefer the validated DOS write path (base plus per-user journal) over a new journal writer.
   - A power cut during removal must leave the whole tree or nothing, with fsck clean.
   - Windows 98 lists only registered programs; CiukiOS goes further deliberately.
3. **G10, bundled-title removal.** It must not archive any user's DOS C: journal or lose saves. The title goes for every user while journals and saves stay intact, and the confirmation text says exactly what happens.
4. **G9, Control Panel responsiveness.** Removals run on a worker thread, so the Control Panel keeps painting and answering pings.
5. **i686 compile error.** Round 1 does not compile for i686: `apps/control/main.c` has a missing `reserved` initializer under `-Werror`. The implementer now runs `make CAP= apps` in the worktree.
