# fx-exitproc: ExitProcess runs DLL process detach while the process's other threads are still alive

- **Written:** 2026-11-03 12:20 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-exitproc`, branch `wt/fx-exitproc` from `wt/fx-cdclose` (`915435705`).

## Evidence

fx-cdclose (`docs/validation/fx-cdclose.md`, `build/codex/fx-cdclose-report.md`) fixed a loader-lock / USER-lock deadlock at thread exit. Its report leaves one case open: CiukiOS `ExitProcess` runs `DLL_PROCESS_DETACH` while the other threads of the process still run.

Windows does it in this order, as documented in "Terminating a Process" and the `ExitProcess` reference:
1. take the loader lock;
2. terminate every other thread of the process, with no `DLL_THREAD_DETACH` for them;
3. call each DLL's entry point with `DLL_PROCESS_DETACH` (`lpReserved` non-NULL);
4. terminate the calling thread and the process.

A thread that is still alive during process detach can hold or take USER, GL, winmm or loader state. This is the same class of hang and corruption as fx-cdclose, at process exit.

## Scope

1. **Implement that order.**
   - **Kernel:** a Win32 process exit step that stops and reaps all the process's other threads before the caller runs process detach. Respect the existing lock-order and real-time rules, and the thread-exit accounting (`threads=` in `[win32] exit`).
   - **ntdll / kernel32:** `ExitProcess` uses that step.
   - **DLLs:** each DLL's process detach sees `lpReserved` non-NULL, and no threads other than the caller.

   Cite the Microsoft documentation in `docs/validation/fx-exitproc.md`.
2. **Audit** every CiukiOS DLL's `DLL_PROCESS_DETACH` for work that waits on another thread, which is a deadlock once those threads are gone: user32, gdi32, opengl32, winmm / dsound, ws2_32, the broker clients, ddraw. Change such waits to process-exit-safe forms, as Windows DLLs must.
3. **Keep** these paths working:
   - `TerminateProcess`;
   - the desktop's "end task";
   - crash exit;
   - and the existing `reason=` values.
4. **Tests** (`nice -n 19`):
   - a host test where a process exits while a worker holds or waits on the USER lock, an MCI call or a GL context: process detach runs with no other thread alive, and the exit completes in bounded time;
   - the win32 suites (kernel32, user32, media, gl);
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-exitproc-report.md`. Do not run QEMU.
