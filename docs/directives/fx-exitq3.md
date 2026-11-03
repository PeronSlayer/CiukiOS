# fx-exitq3: Quake III crashes in ExitProcess after the other threads are terminated (fx-exitproc regression)

- **Written:** 2026-11-03 20:55 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-exitq3`, branch `wt/fx-exitq3` from `wt/beta-img16` (`dbc67398e`).

## Evidence

acc-t23 on beta-img16 (std `efc55365`), case `acc-quake3`, run `f1c533ea`. The case passed on beta-img15, which did not have fx-exitproc. The `serial.log` and `result.json` are copied, read-only, to `/home/peronslayer/Desktop/CiukiOS/build/codex/evidence-fx-exitq3/`.

**Process.** `C:\Q3Ademo\quake3.exe` runs as pid 15 (`pe=3842f471:003da000`, line 3458).
- tid 34 is the main thread.
- tid 35 is a second thread: `Wait` about every 5 ms, around 150 ms of user time per second. Find out whose it is: the game's, or a CiukiOS DLL worker (dsound, winmm, opengl32 present, ddraw pacing).

**What happens at quit (lines 3924–3946).**
1. The display lease is revoked and the display restored.
2. The game window and the console window close.
3. Line 3945: `[win32] exit-threads pid=15 tid=34 terminated=1 running=0 ms=0`.
4. Line 3946: `[win32] crash pid=15 tid=34 code=c0000005 module=unknown+004a77d4 eip=004a77d4`. The caller frame on the stack is `700093a5`.

The faulting EIP is inside the EXE's image range, but the crash happens after the fx-exitproc step, so it is in the `DLL_PROCESS_DETACH` sequence or in what runs after it. Before fx-exitproc the same exit gave `[win32] exit … reason=normal threads=2`.

**This is the only `exit-threads` record across the whole img16 acceptance run**, so Quake III is the only exercised multi-thread `ExitProcess`.

The game's files come from the demo installer (`scripts/q3a_demo.py`), so the disassembly of `quake3.exe` around `0x004a77d4` is available.

## Scope

1. **Find the root cause.**
   - Map `700093a5` to its module and function from the build's map or listing files.
   - Disassemble `quake3.exe` at `0x004a77d4` and identify what the game code is: a callback (window procedure, MCI/waveOut/timeSetEvent callback, DirectSound notification, atexit/onexit through a CiukiOS msvcrt, TLS callback), or code the detach sequence calls.
   - Explain why it faults:
     - state owned by the terminated tid 35;
     - a callback into the EXE after its threads are gone;
     - a lock takeover that left a structure half-updated;
     - something else.

   Check this against Windows behaviour: which callbacks Windows still makes during `ExitProcess` (`DLL_PROCESS_DETACH` with `lpReserved` non-NULL) and which it does not. Microsoft documents that a DLL must not call into other modules or rely on other threads at that point. Wine's and ReactOS's `ExitProcess`/`LdrShutdownProcess` are the references. Cite them in `docs/validation/fx-exitq3.md`.
2. **Fix it the Windows way.** Keep the fx-exitproc order (other threads terminated before process detach). Keep the fx-exitproc and fx-cdclose guarantees. The process detach of every CiukiOS DLL must make no callback into application code, and must not depend on state a terminated thread left mid-update, unless Windows does exactly that.
3. **Audit the class.** Check every CiukiOS DLL detach path that can reach application code or worker-owned state, beyond the path that crashed here: winmm/MCI callbacks, multimedia timers, dsound notifications, user32 window destruction and hooks, opengl32, ddraw, msvcrt onexit tables, TLS callbacks.
4. **Tests** (`nice -n 19`):
   - a host test reproducing the class: a process with a worker that owns callback or mixer state exits through `ExitProcess`; detach runs with no callback into the EXE and no fault;
   - the win32 suites (kernel32, user32, media, gl, audio);
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-exitq3-report.md`. Do not run QEMU: the lead reruns `acc-quake3`.
