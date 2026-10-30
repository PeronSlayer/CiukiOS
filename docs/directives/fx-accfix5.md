# fx-accfix5: four acceptance defects from acc-t23 on integration 11b

- **Written:** 2026-10-30 11:06 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accfix5`, branch `wt/fx-accfix5` from `wt/integ11b` (`f0b05b85f`).
- **Evidence:** the acceptance agent's report on image `90e64163…`; serial logs and screens in `/tmp/claude-1000/-home-peronslayer-Desktop-CiukiOS/88756c13-25ec-415c-b3bb-f5ae18059100/scratchpad/evidence`.

1. **The Start menu treats a pid as an error.**
   - **Where:** launching from the Start menu shows the balloon `notify icon=error title="Taskbar & Start Menu" text=" (15)"`. `ciuki_win32_shell_launch` returns the new pid on success, but `apps/desktop/customize_runtime.inc:80` treats any non-zero value as an error, and line 152 reports it. The desktop links and Run callers already use `>=0`.
   - **Required:** fix it. Audit every caller of the launch APIs for the same convention.
   - **Tests:** a host test, plus a "no `notify icon=error`" assertion in `tests/suites/acc-t23.json` acc-quake3.
2. **CD Player with no disc.**
   - **Where:** CD Player's synchronous `open cdaudio` on the empty drive blocked for 10.6 s, and its `refresh()` → `error()` → `MessageBoxA` box (`apps/desktop/cdplayer.c`) appeared about 40 s later and stole the keystrokes.
   - **Required:** Windows CD Player shows a "no disc" state, not an error box. Make the MCI open non-blocking for the UI and show no message box when the drive is empty.
   - **Harness:** the acc-accounts `b1-win32-closed` step must wait for `[win32] exit pid=<<boot_win32>>`, not for focus returning to the desktop.
3. **The Run history save.**
   - **Where:** "Run history could not be saved: Broken pipe (32)" appears twice: registry error 1062 mapped to EPIPE (`apps/desktop/win32_registry.c:43`, reported at `desktop.c:3142`).
   - **Required:** Windows writes RunMRU silently. Retry or defer the write while the registry service is briefly unavailable, and never show an error box for it.
4. **The registry backup during the self-test (regression).**
   - **Where:** acc-selftest (run `46dbd0e1`) has `security.registry_backup result=-3` (ESRCH). The broker refused after 314 ms, and no `[registry] checker backup` line was written. The daily backup at desktop start worked, and the self-test passed on `89c2f278`.
   - **Required:** record why the broker refused: the link identity check at `apps/registry/broker.c:131` (uid, session or process generation) or the lease check at `server.c:23`. Fix whatever makes the desktop's link stale between start-up and the self-test.
   - **Tests:** a host test of a backup after the DOS-window checks.

**Rules:**
- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - the desktop shell, taskbar and customize tests;
  - the CD Player and Win32 media tests;
  - the registry broker tests (`tests.host.security.test_win32_broker`, `tests.host.win32.test_registry`);
  - `tests.host.test_acceptance`;
  - the self-test host tests.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-accfix5-report.md`.

## Amendment 1 (2026-10-30 12:24, lead): review findings, round 2 as fx-accfix6

Round 1 is merged into integration 11b (`c83d12bca`). The Codex review (`build/codex/fx-accfix5-review-1217.md`) found two P2 defects. Implement both in a new worktree.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accfix6`, branch `wt/fx-accfix6` from `wt/integ11b` (`fecd0cffd`).
- **Implementer:** Codex `gpt-6.1-sol`, effort `high`.

1. **Run history retries are unbounded and block an orderly shutdown** (`apps/desktop/desktop.c:3120`). A persistent outage keeps `history_save` pending, so `run_history_idle()` stays false and `power_request()` keeps returning `EAGAIN`.
   - Give each pending save a finite retry budget (attempts and a deadline).
   - Give shutdown and Log Off a finite history-drain deadline, after which an exhausted save is abandoned silently and its pending state cleared, as Windows 98 does for Explorer's MRU on shutdown.
   - Later saves must not queue behind an exhausted one.
   - **Test:** a persistent registry outage followed by an ordinary shutdown and Log Off, both within bounds, plus the existing recovery case.
2. **The CD Player keeps the previous disc's tracks after a media change during pending I/O** (`apps/desktop/cdplayer.c:133`, `:69`).
   - Check media identity on the worker (MCI media generation, TOC identity or the disc ID) and reload the full TOC when it changes.
   - Discard stale snapshots before playback.
   - Propagate real MCI errors from `cdp_load()` and invalidate incomplete loads, so that no positive track count survives a failed load.
   - **Tests:** a replacement during a pending request without an empty-media result reaching the app; an incomplete load that fails after part of the TOC.

**Rules.** The same as round 1: no commit or staging, no QEMU, `systemd-run` or image builds. Run sequentially with `nice -n 19`:
- the taskbar, desktop, CD Player, broker, registry, registry checker, self-test and acceptance host tests;
- the shutdown/power tests that cover `power_request()`.

Never call a failure a sanitizer limitation unless every functional assertion completed. Write the report to `build/codex/fx-accfix6-report.md`.
