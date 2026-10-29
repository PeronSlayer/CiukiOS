# fx-acc-round4: Warcraft II after a real full-screen switch, Quake III responsiveness

- **Written:** 2026-10-29 20:46 by the lead. Implementer: a Claude Opus agent (Codex is out of usage until 2026-11-04).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc4`, branch `wt/fx-acc4` from `wt/integ11b` (`48c3ff2f8`).
- **Evidence:** acc-t23 on integration 11b round 3, image `89c2f278…`. Serial logs are in `/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/test-runs/acc-t23/<run>/`; read them, never modify them. `summary.txt` in that folder has the verdicts.
  - Run `e66ad0a4`: acc-dos-games.
  - Run `b5a0666e`: acc-quake3.

Round 3 fixed several things that change what this round sees:
- **3C3h:** the full-screen register readback no longer checks port 3C3h, so QEMU's standard VGA now enters a real full screen at mode 13h.
- **Scheduler:** a ready-list cycle froze the whole guest under Quake III's audio producer; that is fixed.
- **Logon:** the logon screen now retries a busy power request.

## A. Warcraft II (acc-dos-games, check war2)

- What happens:
  - the game's first graphics mode now enters full screen (`[dosvm] fullscreen=1 … mode=19`);
  - the case's fs-auto-return step returns to the window with the hotkey (`fullscreen_watchdog … reason=return-or-fault cause=hotkey`);
  - war2-graphics then waits 900 s for `[dosvm-window] video vm=… text=0` and never sees it.
- The only window video record is `width=640 height=400 text=1`, from before the switch.
- Determine whether:
  - the window really shows the game's graphics after the return and only the record is missing (the window adopts the mode it had from the full-screen session without logging it); or
  - the window stays in text or blank (a product defect in returning from full screen).
- Fix the product if it is a defect. Otherwise emit the record on a return to the window, as on a mode change.
- Wolfenstein 3D carries `known_failure` f3-29 for the old QEMU refusal. Check whether that still applies now that full screen works on QEMU, and update the case expectations (`tests/suites/acc-t23.json`) to the new behaviour. Keep the refusal path covered where QEMU still refuses.

## B. Quake III (acc-quake3)

1. **Installer:** "never not responding" fails with 87 `not-responding … cause=ping` lines for the VISE installer (pid 10).
   - Round 1 fixed a PONG queued behind the receive budget. Round 2 let pings bypass window-creation deferral.
   - Find which waits leave the installer's thread without retrieving messages for more than 5 s: storage, copy loops, MessageBox, the VISE extraction.
   - Fix the class so that a Win32 thread blocked in a long operation still answers the desktop's ping when Windows 98 would. Windows 98 marks a program "Not responding" only when it does not retrieve messages; research which VISE operations retrieve messages.
2. **Start menu launch:** game-start waits 180 s for `[win32] start … quake3.exe` after Start ▸ Programs ▸ Quake III Arena Demo ▸ Quake III Arena and times out; the Run fallback works. Find whether the keys land elsewhere (menu timing) or the shortcut launch is slow or refused, and fix the cause.
3. **Game:** 11 not-responding lines during the game (pid 16). Determine whether they are real; for example, the window thread is busy while the renderer holds the lease. Fix them, or reclassify if Windows 98 would not report them.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run host tests sequentially with `nice -n 19`:
  - `tests.host.test_acceptance`;
  - the desktop and Win32 user32 modules;
  - `scripts/test/host_kernel_tests.sh` sections for dosvm, if you touch the kernel.
- Write the report to `build/codex/fx-acc4-report.md`. State, for each item, what the lead must verify on QEMU.

## Amendment 1 (2026-10-29 23:13, lead): from the Codex review of `5ec00bf56`

Implementer: Codex `gpt-6.1-sol`, effort `high`, in the same worktree. The full review is `build/lead-scratch/fx-acc4-review-2305.md` on the lead's tree. It is quoted here.

1. **P1: a failed lifecycle flush does not block teardown.**
   - **Where:** `apps/desktop/desktop.c:2243` logs a failed `desk_w32_flush()` and ends the session anyway. `apps/registry/main.c:73` destroys the dirty registry and returns success after a failed stop flush.
   - **Required:** keep the dirty state and keep an orderly teardown pending until a flush succeeds, with a bounded retry. Report a persistent failure through the shutdown state machine, as the logon coordinator already does with power-request progress. Data loss happens only on an explicit forced transition.
   - **Tests:** flush failure, then recovery, at Log Off, Restart, Shut Down and on broker SIGTERM.
2. **P2: lazy window changes can exceed the checkpoint size.**
   - **Where:** `apps/w32srv/directory.c:196` and `:216` publish ALLOC and SET without the size check that `save()` used to make.
   - **Required:** keep a running count of the serialized size and refuse an oversized change before it is published.
   - **Tests:** boundary tests for both operations; after a refused change, the directory can still be flushed.
3. **P2: the production `RegFlushKey` routing.**
   - **Where:** `sdk/win32/ntdll/server.c:64` sends `W32R_FLUSH` only to REGISTRY, and the session server rejects it (`apps/w32srv/registry.c:402`). The amended guarantee (RegFlushKey also checkpoints the window directory) does not hold in production.
   - **Required:** limit the documented `RegFlushKey` guarantee to registry hives, as Microsoft documents it. The window directory keeps its 2 s policy and its exit, switch and stop flushes.
   - **Documents:** update `execution-abi.md`. Fix the test that bypasses routing.
4. **P2: the present wait counts sleeps, not elapsed time.**
   - **Where:** `src/kernel/core/display.c:818` counts 250 `task_sleep_ms(1)` calls.
   - **Required:** use `deadline_after_ms(250)` and `deadline_passed()`, keeping the refusal conditions.
   - **Tests:** an oversleeping clock and irregular wake-ups.
5. **P2: matching Programs groups are not merged.**
   - **Where:** `apps/desktop/shell.c:543`.
   - **Required:** merge groups recursively by case-insensitive relative name, as Windows 98 shows All Users and personal entries in one tree. The personal shortcut wins on a duplicate name.
   - **Tests:** matching groups, nested groups and shortcut collisions.
6. **P2: overflow hides personal entries.**
   - **Where:** `apps/desktop/shell.c:551` and `:560`. "More…" opens only the common folder.
   - **Required:** the fallback shows the merged contents. Use the existing menu paging if there is one; otherwise open both physical folders.
   - **Tests:** a mixed-root overflow.

**Rules:**
- Do not commit or stage.
- Run the w32srv lazy-directory, lifecycle, users and faults tests, the desktop shell and Programs tests, the display kernel test and the registry broker tests, sequentially with `nice -n 19`.
- Append to `build/codex/fx-acc4-report.md`.
