# fx-t23noise: the trial's missing KERNEL32 export and the log volume

- **Written:** 2026-10-30 18:48 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **From the owner's trial on real hardware (hardware image `74f361b1…`, about an hour, 26,051 serial lines).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-t23noise`, branch `wt/fx-t23noise` from `wt/integ-beta`.

## Evidence

Samples are in `build/codex/evidence/`.

1. **A missing KERNEL32 export.** `D:\demo32.exe` from a game CD fails with "The demo32.exe file is linked to missing export KERNEL32.dll:VerLanguageNameA". Windows 98's KERNEL32 exports `VerLanguageNameA` and `VerLanguageNameW`.
2. **`syscall-slow` floods the log.** About 7,200 records in an hour:
   - 3,855 from `pid=6 Service op=512 action=7 wait=server`, a service that blocks for its events;
   - 3,199 from `Wait op=257` of an installer thread with a 1 s timeout;
   - 234 from `IPCReceive`.

   These are intended blocking waits, not CiukiOS delays.
3. **`[desktop] stall` records about once a second while the desktop is idle.** 2,443 of them, with `stage=shell wait=shell`, `no_frame_ms` 500–800, `input_pending=0` and `work_pending=0`, about one per second for most of the hour. An idle desktop that has nothing to draw is not a stall.
4. **The disk boot log cost.** `[kernel] bootlog writes=1793 bytes=58753024`, about 32 KiB/s, each write with a 12 ms storage barrier, and `budget_dropped_lines=1603`.

## Scope

1. **Implement `VerLanguageNameA`/`VerLanguageNameW`** with Windows 98 semantics: language-ID-to-name strings from our NLS data, the return value, truncation, and an unknown ID returning "Language Neutral". Then audit the KERNEL32 export list against Windows 98's for other version-API gaps (`GetFileVersionInfo*` live in VERSION.DLL; check them too).
2. **`syscall-slow` must record only CiukiOS delays.** Exclude calls whose semantics are to block (Wait*, IPC receive, service event waits) when they end by their own timeout or event. Keep the record for a blocking call that took longer than its requested timeout plus a margin, and for every non-blocking call over 250 ms. fx-q3shortcut's acceptance attribution must keep working: check `scripts/test/acceptance.py` and its tests.
3. **`[desktop] stall` only when a frame is owed.** Record a stall only when input or work is pending, a damage or present is outstanding, or a client waits for a frame. An idle desktop records nothing. Keep the stall detector's real cases and their tests.
4. **Boot log budget.** Make the steady-state disk boot log rate proportional to real events: with items 2–3 most of the volume goes. Check that no other periodic record (`[mem]`, `[cpu]`, `[storage] barrier`, `[kernel] smi`) writes more than needed, and that a quiet hour costs a few MB at most. Keep every record the acceptance and hardware analysis rely on.
5. **Tests.** The kernel32 Win32 tests, the acceptance tests (attribution), the desktop stall tests and the boot log tests, with `nice -n 19` and leak detection.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-t23noise-report.md`.

## Amendment 1 (2026-10-30 19:10, lead): persistence window

Round 1 (committed in the worktree) brings a quiet hour from about 58 MB down to 2.23 MB. The 60-second sparse-tail coalescing is **not** accepted as is. On real hardware without a serial cable, the disk boot log is the only evidence of a hang or power-off, and losing up to the last 60 s of it hides exactly what a diagnosis needs.

1. **The window.** Coalesce sparse tails for at most **10 seconds**.
2. **What drains at once.** Any record that is not a periodic statistic drains the tail immediately. That covers the warning, error, fault, watchdog, panic, not-responding, stall-with-debt, fullscreen, lifecycle-stop, `dpmi fail`, `irq_wait` and storage error classes, plus the records the acceptance or hardware analysis names as evidence.
3. **What may coalesce.** Only the statistic classes: `[cpu]`, `[mem] ledger/activity`, `[kernel] smi` registers, `[win32] activity` and barrier rows.
4. **What stays as round 1 made it.** Shutdown, explicit sync and pressure keep their immediate paths. Metadata publication must not lag data by more than the window.
5. **Tests.** Extend the replay: a fault record after a quiet period reaches the disk within one drain, and the quiet-hour bytes stay within a few MB.
6. **Also.** Report the "unrelated DOS fullscreen predicate mismatch" from round 1 precisely (test, predicate, expected and observed), so the lead can route it.

Write "Round 2" into `build/codex/fx-t23noise-report.md`.
