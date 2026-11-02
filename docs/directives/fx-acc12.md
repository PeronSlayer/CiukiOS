# fx-acc12: beta-img12 acceptance failures in uninstall (Win32 result -32, second DOS Box without a video record)

- **Written:** 2026-11-02 15:30 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc12`, branch `wt/fx-acc12` from `wt/beta-img12` (`0239cb99e`).

## Evidence

acc-t23 on beta-img12 (`d234abfa`) finished with verdict BLOCKED: 45 PASS, 3 FAIL and 14 NOT_RUN. acc-quake3 is fx-q3ping. The other two failures are below. Both run directories are under `/home/peronslayer/Desktop/CiukiOS-wt-beta-img12/build/test-runs/acc-t23/` and are read-only.

**A. `acc-uninstall-win32`, run `79aa75b1`.**
- Step `rm-result` fails on `[control] remove name=Ciuki Installer Fixture kind=win32 result=-32` (serial line 1639).
- fx-acc10a fixed the MKDIR 183 failure, so the NSIS fixture now uninstalls the normal way. pid 13 (`uninstall.exe`) starts pid 14 (`Au_.exe` in `Temp\_nsuA.tmp`) and exits with 0. pid 14 shows "Confirmation" and then "Uninstalling".
- About 70 s after `remove begin`, Control records -32 while pid 14 is still at work. A `[desktop] not-responding` on pid 14 comes just before.
- -32 is `-EPIPE`. `apps/desktop/win32_registry.c` `native_error()` maps Win32 error 1062 to it. The call is most likely `ciuki_win32_uninstall_registered()` inside the settle loop of `cp_program_remove_begin()` (`apps/control/programs.c` about 612–626), or the launch wait of `ciuki_win32_uninstall_run()`.
- Find which call failed, why the Win32 registry or shell service answered 1062 (or EPIPE) while an uninstaller was running, and fix the class:
  - a transient service state during a running uninstaller must not end the removal as a failure;
  - a real failure must keep the program listed and be retried, as Windows 98 Add/Remove Programs does.

  Also check why pid 14 went not-responding there. If the cause is the same message-wait wake defect as fx-q3ping (`docs/directives/fx-q3ping.md`, worktree `../CiukiOS-wt-fx-q3ping`), name it in the report and do not fix it twice.

**B. `acc-uninstall-bundled`, run `61c9eec4`.**
- Step `dos2-vm` timed out after 240 s waiting for `^\[dosvm-window\] video vm=\d+ gen=\d+ vbe=… text=[01]$`. This came after removing a bundled title and launching a second DOS Box (`dos2-run`, `dos2-type` passed at about 315 s; serial line about 2243).
- The second DOS Box process starts and gets its window and first frame (`[desktop] first-frame name=dosbox`), but no `[dosvm-window] video` record follows. The serial shows `[dosvm] titles apply game=0 gone=2 removed=1` and `[dosvm] lifecycle stage=cleanup vm=1` around that point.
- Find out whether the second VM:
  - never reached the video state,
  - reached it with a record that is suppressed because it equals the previous VM's, or
  - was torn down by the pending title removal.

  Fix the product, not the test, unless the test contradicts documented behaviour.

## Scope

1. Find and fix the cause of A and of B, with host tests reproducing each:
   - the Control remove state machine with a service error during settle;
   - the DOS VM video record after a title removal and a VM restart.
2. Tests (`nice -n 19`):
   - the Control and desktop host suites;
   - `scripts/test/host_kernel_tests.sh`, if kernel files change;
   - `--dosvm` and H57 `--deice`, if DOS VM files change.

   The lead reruns both cases under QEMU.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-acc12-report.md`.
