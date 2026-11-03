# fx-cdclose: CD Player sometimes hides on Alt+F4 but never exits

- **Written:** 2026-11-03 10:45 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-cdclose`, branch `wt/fx-cdclose` from `wt/beta-img15` (`76a43ee7f`).

## Evidence

acc-t23 on beta-img15 (std `a43d4e1c`), case `acc-desktop-cd`, run `b14642f9`. The `serial.log` and `result.json` are copied, read-only, to `/home/peronslayer/Desktop/CiukiOS/build/codex/evidence-fx-cdclose/`.

**The failure.** Step `b1-win32-window` sends Alt+F4 to `C:\WINDOWS\CDPLAYER.EXE` (pid 10).
- At line 717 the window goes `state=hidden`. That is the `WM_CLOSE` branch of `apps/desktop/cdplayer.c`: `closing=1`, `ShowWindow(h,0)`, `device_poll`.
- No `state=closed` and no `[win32] exit pid=10` follow in the next 30 s.
- Both threads then only report `longest=Sleep` with `user_ms` 0–3:
  - tid 23 (the UI thread);
  - tid 24 (the `device_work` MCI worker).

**Intermittent.** The same case passed on beta-img14, and on beta-img15 when rerun alone. On the passing runs:
- img14: hidden → closed in under 1 s, then `exit`;
- img15 rerun: `state=hidden` twice, then `closed`, then `exit`.

**Earlier report.** fx-acceptwake reported a 7 s CD Player stall between creating two controls.

## Scope

1. **Find why the close never completes.** The close relies on:
   - the worker thread ending;
   - a later `WM_TIMER` (0x113) calling `device_poll`;
   - `device_poll` starting `IO_CLOSE` or calling `DestroyWindow`.

   Candidates:
   - an `mciSendStringA` on the worker blocked or polling with `Sleep` for a long time: the cdaudio driver, the CD service, the fx-hlautorun 30 s spin-up deadline and NOT READY retry, or an empty drive;
   - the timer no longer delivered to a hidden window;
   - a lost wake between the worker's exit and `WaitForSingleObject(io_thread,0)`;
   - the UI thread itself sleeping in a winmm call.

   Use the evidence log, `[win32] activity` and the MCI / CD service records. Add records where they are missing.
2. **Fix it the way Windows CD Player behaves.** Closing exits silently and promptly, even with a device operation in flight or a drive that is empty, spinning up, or in error. The close must not depend on a device that does not answer: it is bounded and cancellable, with no polling loops. Keep the existing rules in `cdplayer.c` (no error box at close, the worker publishes only a complete disc model). Research the MCI cdaudio `close` / `MCI_WAIT` / notify semantics in the Win32 documentation and cite them in `docs/validation/fx-cdclose.md`.
3. **Audit** the other desktop apps with a worker thread and a close path for the same class: the media player, Sound Recorder, the network and file tools.
4. **Tests** (`nice -n 19`):
   - a host test for the close with a slow or hung MCI worker, and for a close racing with the worker's exit;
   - the desktop / win32 / media host suites;
   - `scripts/test/host_kernel_tests.sh`, if kernel files change.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-cdclose-report.md`. Do not run QEMU.
