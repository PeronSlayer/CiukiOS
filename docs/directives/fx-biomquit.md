# fx-biomquit: Bio Menace's VM page-faults when the game quits

- **Written:** 2026-10-30 19:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-dos-biomenace.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-biomquit`, branch `wt/fx-biomquit` from `wt/integ-beta` (it contains fx-irq0poll and the DPMI conformance work).

## Evidence

Bio Menace shareware 1.1 (`build/downloads/dos-titles/1bio11.zip`; read-only, never copy its bytes into tracked files) ran its gameplay on the Beta image `bfb587cd…`, run `471100bb`. The last 150 serial lines are in `build/codex/evidence/`.
- **What works.** Title, menu, New Game, level 1, full screen and OPL music all pass. Esc goes to the main menu, then "Really quit? Press Y to quit".
- **What fails.** Y stops the VM with a fault instead of returning to DOS:

  ```
  [dosvm] lifecycle stage=stop vm=1 generation=7761 reason=2 vector=14 eip=000139ee
  [dosvm] fullscreen_watchdog vm=1 generation=7761 reason=return-or-fault cause=stopping stop_reason=2 vector=14
  ```

- **What the user sees.** The desktop reports "The DOS session stopped — …\G20RUN.BAT".
- **The game's mode.** It runs in real mode with no DOS extender. There are no `[dpmi]` or `irq_wait` records. The last windows show heavy real-mode INT exits and OPL traffic.

So an access during the program's exit path (vector 14, a page fault) reached the VM monitor as a fatal fault. Candidates:
- the program's exit and restore: INT vector restore, EMS/XMS release, the video mode reset through INT 10h;
- memory the VM had unmapped or never mapped: the HMA/A20, the UMB or EMS page frame, a freed DOS block;
- a monitor bug in handling a legal real-mode access.

**Real hardware and Windows 98:** Bio Menace quits cleanly to DOS.

## Scope

1. **Reproduce** the quit path in the host DOS VM harness from a scratch copy of the archive (`BMENACE1.EXE`), or with an independent probe once the access is known. Capture the faulting linear address, CS:IP and mode, the page-table state, and what the program was restoring.
2. **Fix the cause.** A real-mode program's legal access must never become a fatal VM fault. If the program really touches unmapped memory, do what Windows 98 does for a V86 VM: unmapped below 1 MiB plus the HMA reads as open bus (FFh) or as mapped, as on the PC; record the source.
3. **Audit the class.** Check the other exit paths that touch the same mapping: every game's quit to DOS, `INT 21h 4Ch` with EMS still allocated, and the A20 state at exit.
4. **Tests.** The reproduction must fail before the fix and pass after. Then run with `nice -n 19` and leak detection:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-biomquit-report.md`. The lead reruns Bio Menace on QEMU.
