# fx-q3shortcut: a VISE shortcut takes milliseconds, not 36 s

- **Written:** 2026-10-30 11:06 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-quake3 (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3shortcut`, branch `wt/fx-q3shortcut` from `wt/integ11b` (`f0b05b85f`). That base contains fx-q3resp and its amendment.

## Evidence

acc-t23 `acc-quake3` on image `90e64163…`, run `3afbd877`. The serial log is in `/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/test-runs/acc-t23/3afbd877/`; copies are in `/tmp/claude-1000/-home-peronslayer-Desktop-CiukiOS/88756c13-25ec-415c-b3bb-f5ae18059100/scratchpad/evidence`.

The installer still has 87 not-responding records, the same as before fx-q3resp:
- **36 s per shortcut.** The Start-menu shortcut phase creates exactly one shortcut every 36 s (FAT stamps 08:53:42 → 08:59:32, ten shortcuts).
- **Shortcuts are written in-process, not through PROGMAN.** VISE writes them through IShellLink: the overlay's `.lnk` files carry `CIUKLNK3`, written by `sdk/win32/shell/link.c` `save()` (CreateFile, WriteFile, FlushFileBuffers, CloseHandle). w32srv logged no `progman op=`, no `[dde] wait`, and no `slow-rpc` in this phase.
- **A titleless window steals focus.** Each shortcut creates a titleless top-level window of the installer that is published shown and takes focus, then is destroyed. Pings go unanswered for about 11 s while it exists, and about 17.5 s between shortcuts.
- **The installer is blocked, not computing.** The CPU is 22–55 % idle and the disk sees 3–14 commands/s. When the installer runs it is about 98 % kernel time, with 34–50 I/O waits per 2 s. So it is blocked in synchronous kernel or file calls that no current record attributes.
- **Every installer ReadFile is slow.** Each one takes 270–450 ms whatever its size (4 B to 64 KiB). `cache_hits=0` on Win32 reads is a reporting gap (`tagged=1`).

**Windows 98:** `IPersistFile::Save` takes milliseconds, and a ReadFile from the cache returns in microseconds.

## Scope

1. **Attribution.** Add a rate-limited record for any Win32 syscall that takes more than 250 ms (name, ms, wait kind), and record FlushFileBuffers and barrier time with the bytes flushed. Make Win32 read cache hits real in the read record.
2. **Find out what blocks.** Determine what each shortcut save waits on: the per-file FlushFileBuffers barrier, directory publication, the Start-menu folder notification to the desktop (G18 snapshot, worker rescan), or icon extraction. Determine why a cached small ReadFile takes about 300 ms.
3. **The titleless window.** Identify it; it is likely ole32's apartment window, which Windows creates message-only (HWND_MESSAGE) and never shows. Fix that class together with fx-hiddencreate.
4. **Fix the class.** Model a shortcut save and a small cached read in the host tests, with time bounds: a save under 50 ms of model time, a read under 1 ms. The lead reruns acc-quake3 on QEMU.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - the Win32 shell, kernel32, user32 and registry tests;
  - `test_server_turns`;
  - `scripts/test/host_fs_tests.sh`;
  - `discover -s tests/host -p test_kernel_latency.py`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-q3shortcut-report.md`.

## Lead decision: the game's not-responding gaps under TCG

The acceptance agent found 5 game-phase gaps in run `3afbd877`:
- 8.0 s and 7.5 s at start-up: the console window's first paint took 10.5 s, while quake3 used 668‰ CPU, mostly in user mode;
- 5.48 s in game, with software `path=copy` frames under QEMU `-icount shift=1` (about 500 MIPS) and no 3D.

**Decision.** The acceptance criterion distinguishes a CiukiOS wait from the program's own work. A not-responding gap fails the case when the window's thread was blocked in CiukiOS: a syscall over 250 ms, a drive hold, a lock, the desktop or a server. A gap where the thread was runnable and CPU-bound in user mode is reported with its CPU split, but it does not fail on a TCG profile. On hardware, the trial's figure applies unchanged.

Implement this in the acc-quake3 assertion (`scripts/test/acceptance.py` and the case in `tests/suites/acc-t23.json`), using the attribution records of scope 1. Write the rule into the acceptance documentation.

## Amendment 1 (2026-10-30 13:04, lead): review findings, round 2 as fx-q3shortcut2

Round 1 is merged into integration 11b, and the lead verified it with leak detection. The Codex review (`build/codex/fx-q3shortcut-review-1256.md`) found two P2 defects.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3shortcut2`, branch `wt/fx-q3shortcut2` from `wt/integ11b`.
- **Implementer:** Codex `gpt-6.1-sol`, effort `high`.

1. **CPU-only gaps can still fail acceptance.** `src/kernel/proc/win32/syscall.c:170` emits thread activity only when a syscall returns, and `scripts/test/acceptance.py:713` rejects activity intervals longer than 2 s. A thread computing in user mode for 7 s therefore yields evidence the classifier refuses: a replay with `user_ms=6800 kernel_ms=0 blocked_ms=0` returns `unattributed`, which fails. That is the lead decision's case, which must not fail on a TCG profile.
   - Emit bounded, rate-limited activity snapshots independently of syscall returns, from the scheduler tick or the not-responding detector's own sampling.
   - The classifier then attributes a long user-mode interval as CPU-bound.
   - **Tests:** the 6.8 s user-mode replay classifies as CPU-bound (reported, not failed on TCG); a gap blocked in a syscall over 250 ms still fails.
2. **Close errors cannot reach `IPersistFile::Save`.** `sdk/win32/shell/link.c:103` checks `CloseHandle`, but `src/kernel/proc/win32/objects.c:253` releases the file and returns success, and `fdtable.c:44` discards `file_description_close()` errors.
   - Give the final close of a Win32 file handle a checked retire that returns the close or publication error to `CloseHandle`, as Windows does (`CloseHandle` fails with the I/O error).
   - Keep the handle released either way.
   - **Test:** a real final-close publication failure reaches Save, not only the mocked one.

**Rules.** The same as round 1. Run the Win32 shell, kernel32, user32 and registry tests, `test_server_turns`, the acceptance tests, `scripts/test/host_fs_tests.sh` and `test_kernel_latency.py`, sequentially with `nice -n 19`. Write the report to `build/codex/fx-q3shortcut2-report.md`.
