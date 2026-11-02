# fx-q3ping: the Quake III installer goes "not responding" while its thread waits for messages

- **Written:** 2026-11-02 14:45 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3ping`, branch `wt/fx-q3ping` from `wt/beta-img12` (`0239cb99e`).

## Evidence

acc-t23 on beta-img12 (`d234abfa`), case `acc-quake3`, run `63fa5d2f`. The run directory, read-only, is `/home/peronslayer/Desktop/CiukiOS-wt-beta-img12/build/test-runs/acc-t23/63fa5d2f/` (`serial.log`, `result.json`).

**Check `install`: assertion `installer-never-not-responding`.**
- There are 42 gaps on pid 10 (`Q3ADemo.exe`, window 3), and 86 `[desktop] not-responding` lines.
- Each gap has the same shape: the desktop's ping stays unanswered for 5 to 16 s, and then the pong arrives (`state=0 cause=pong`).
- The installer's thread (tid 23) is not running during a gap. It is blocked: `blocked_total_ms` equals `declared_wait_ms`.
- The longest call in each gap is a chain of `IPCReceive:2147483648:64:516-523`. These are waits of about 517 ms that return and are reissued.

A thread that waits for messages should take the ping at once. Something keeps the ping from waking that wait, or keeps the woken wait from returning it to the message loop.

fx-acc10b (`desk_ping_tracked`) removed the desktop's own CPU spin. It did not address this.

**Check `game`: assertion `game-never-not-responding`.**
- There is one gap on pid 15 (`quake3.exe`), from 820,057 to 825,726 ms.
- Only 273 ms of it was blocked (`ReadFile`, `CreateFile`); the rest was CPU.
- Check whether `fx-swpresent` (branch `wt/fx-swpresent`, `f685843e8`, about 17 times cheaper software present) already removes it. Treat it in this directive only if the cause is the same as the installer's or another CiukiOS defect.

## Scope

1. **Find the cause.** Trace the installer's wait (VISE installer, Win32 through our `kernel32`/`user32` layer) from the user call down to the kernel IPC receive:
   - which API it calls (`GetMessage`, `PeekMessage` plus `Sleep`, `MsgWaitForMultipleObjects`, `WaitMessage`, a modal loop of `DialogBox`/`MessageBox`, or another);
   - which port and timeout it receives on, and where the 516 ms comes from;
   - which queue and port the desktop ping (`WM_NULL`-class or our private ping) is posted to, and to which thread.

   Check them against the documented Windows 98 behaviour of message queues, `SendMessageTimeout`/hung-app detection (`IsHungAppWindow`, the 5 s rule) and wake bits (`QS_*`). Cite the sources in `docs/validation/fx-q3ping.md`.
2. **Fix the class.** Fix it in the product, not the test. A thread waiting for messages through any of these paths must be woken by a posted or sent message and must answer the ping within one scheduling round. That covers:
   - the waiting API used here;
   - the other message-wait APIs;
   - modal loops;
   - threads other than the window's creator, where Windows routes the message to the window's owning thread.
3. **Diagnostics.** Make the next run show it directly. When a window is pinged while its owning thread is in a message wait, log which port that thread waits on and whether the ping was posted to it.
4. **Tests** (`nice -n 19`):
   - a host test with synthetic waits of each kind (`GetMessage`, `MsgWaitForMultipleObjects` with a timeout, `PeekMessage`+`Sleep` loop, modal dialog loop, ping to a window owned by a second thread) that answers the ping within bounded time;
   - the win32 and desktop host suites;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

   The lead runs acc-quake3 under QEMU.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-q3ping-report.md`.
