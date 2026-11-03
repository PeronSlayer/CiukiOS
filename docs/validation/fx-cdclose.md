# fx-cdclose: CD Player hides on Alt+F4 but never exits

- **Directive:** `docs/directives/fx-cdclose.md` (2026-11-03).
- **Evidence:** acc-t23 on beta-img15 (std `a43d4e1c`), case `acc-desktop-cd`,
  run `b14642f9`, `serial.log` lines 665-787 (read in place).

## Root cause: a loader lock / USER lock order inversion at thread exit

### What the evidence shows

After Alt+F4 the desktop records `state=hidden` for pid 10. In the following
30 s there is no `state=closed` and no `[win32] exit pid=10`. Both CD Player
threads then report only `longest=Sleep:2147483648:4:<5..9>`:

- tid 23 is the window thread;
- tid 24 is the `device_work` thread.

`2147483648` is `W32_NATIVE_DIAGNOSTIC` and action `4` is `CIUKI_SYS_SLEEP_MS`
(`src/kernel/proc/win32/latency.h`). So both threads complete nothing but
native 1 ms sleeps. Neither thread finishes a `Wait` (the GetMessage or
`WaitForSingleObject` path); `user_ms` is 0–3.

A Win32 thread makes native 1 ms sleeps only in these places:

- the USER lock spin (`u32_lock`, `u32_backend.pause(1)`);
- the w32srv transport lock spin (`transport_lock` in `sdk/win32/ntdll/server.c`);
- a few bounded user32 loops.

A blocked worker device call would show `Native`, and kernel32 `Sleep`
would show `Wait`. So does a dead drive. Neither matches.

### The two locks

**1. Every w32srv RPC holds the loader lock.** `server_exchange` serializes on
`PEB->FastPebLock`. The CiukiOS loader makes `FastPebLock` its loader lock
(`sdk/win32/ldr/loader.c` `w32_ldr_init`: `peb->FastPebLock = &l->lock`).
USER calls such RPCs while it holds the USER lock:

- `ShowWindow(SW_HIDE)` → `set_pos` → `u32_place` (the desktop wire, which
  logs `state=hidden`) → `u32_sync_window` → `W32R_WINDOW_SET`;
- `SetWindowTextA` → `WM_SETTEXT` → `u32_sync_window`;
- `DestroyWindow` → `W32R_WINDOW_FREE`.

USER holders also call `GetModuleHandleA`/`GetProcAddress`, which take the
same lock.

**2. Thread exit took USER under the loader lock.** `ExitThread` →
`CiukiThreadDetach` → `w32_ldr_thread_detach` takes the loader lock and calls
every `DllMain(DLL_THREAD_DETACH)`. `UserDllMain(3)` then did `U32_GUARD`,
which takes the USER lock.

### The deadlock

1. `WM_CLOSE` sets `closing=1` and immediately calls `ShowWindow(h,0)`.
2. With `closing` set, every further `send()` of the worker returns
   `MCIERR_DEVICE_NOT_READY` at once. The in-flight open request therefore ends
   quickly and the worker exits. Its `DLL_THREAD_DETACH` takes the loader lock
   and waits for USER.
3. At that moment the window thread is inside `ShowWindow`. It holds USER and
   waits in `transport_lock` for the loader lock, for `W32R_WINDOW_SET`.
4. Both threads spin with 1 ms sleeps forever. The `WM_TIMER` that would call
   `device_poll` never runs.

The close itself provokes the worker's exit. That explains why the failure
follows Close specifically, and why it is intermittent: the worker must reach
its detach inside the short window of the hide's RPC. On passing runs the
worker was still in a device call, or had already exited.

The same inversion exists for:

- every Win32 program whose thread exits while another thread makes a
  user32 call that reaches w32srv or the loader. The Media Player broker's
  receiver thread is one;
- opengl32. `GlDllMain(3)` took the GL lock under the loader lock, while GL
  holders bind user32/gdi32 exports (`GetModuleHandleA`) and call into USER.

### Earlier attempts

fx-accfix5 moved every device call to the worker, and fx-acc2-cd made Close
silent. Both assumed that a hidden window whose worker has finished reaches
`device_poll` on the next timer tick. The deadlock happens below the program,
in the system DLLs, so neither change could see it. The CD Player close also
had no bound: a request that does not answer (fx-hlautorun's 30 s spin-up
deadline, NOT READY retries) kept the hidden process alive for as long as
the request lasted.

## Sources

- Microsoft, *Dynamic-Link Library Best Practices*
  (https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices).
  The relevant rules:
  - `DllMain` runs with the loader lock held, and the loader lock has the
    highest precedence in the lock hierarchy;
  - `DllMain` must not "acquire a synchronization object that is owned by code
    that is waiting to acquire the loader lock";
  - `DllMain` must not call `User32.dll` functions;
  - the page's own example (a worker holding lock G calls `GetModuleHandle`
    while `DllMain` waits for G) is exactly this deadlock.
- Microsoft, *ExitProcess*
  (https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess).
  The other threads end without `DLL_THREAD_DETACH` before `DLL_PROCESS_DETACH`.
  A detach that needs a lock held by a terminated thread deadlocks.
- Microsoft, *close command (MCI)*
  (https://learn.microsoft.com/en-us/windows/win32/multimedia/close):
  - "Closing the cdaudio device stops audio playback" (Windows 9x);
  - Windows 2000/XP do not stop it, so a stop is sent first.

  The existing CiukiOS rule (close the device on exit, analog playback
  included) follows the Windows 98 behaviour and is kept.
- Microsoft, *The Wait Flag (MCI)*
  (https://learn.microsoft.com/en-us/windows/win32/multimedia/the-wait-flag).
  - MCI commands normally return at once.
  - `wait` blocks until the action completes.
  - A break returns control "without interrupting the command".

  So a pending MCI request cannot be cancelled from the caller. The caller can
  only stop waiting for it. CD Player sends no `wait` and no `notify` (the
  callback window is passed, but without the `notify` flag MCI posts nothing).
- Microsoft, *MsgWaitForMultipleObjectsEx*
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex).
  - A thread handle is a valid wait object.
  - `MWMO_INPUTAVAILABLE` returns for input already in the queue, so a message
    seen by `PeekMessage` cannot be lost between the peek and the wait.

## Decisions

1. **USER thread state is released outside the loader lock.**
   - New export: `w32_user_thread_exit` (`sdk/win32/user32/runtime.c`).
     It runs the former `DLL_THREAD_DETACH` body, in `U32_NORMAL` mode: the
     exiting thread's windows are destroyed on that thread, procedures
     included, as before.
   - `UserDllMain(DLL_THREAD_DETACH)` no longer touches USER.
   - kernel32 `ExitThread` calls the export before `CiukiThreadDetach`. At that
     point TLS is still alive and no lock is held. Windows behaves the same way:
     it releases a thread's USER state at thread termination (in win32k), not in
     USER32's `DllMain`.
   - `TerminateThread` keeps its existing victim cleanup.
2. **OpenGL thread state follows the same path.**
   - New export: `CiukiGlThreadExit` (the former `GlDllMain(3)` body).
   - `GlDllMain` keeps only `DLL_PROCESS_DETACH`.
3. **Lock waits are named.**
   - `u32_lock` emits `[win32] warning check=user-lock-wait module=user32.dll`.
   - The w32srv transport lock emits `check=server-transport-lock-wait module=ntdll.dll`.

   Each record is emitted once per acquisition, after about 1000 pauses of
   1 ms or more. A future inversion or stalled transaction then has a record
   instead of silent `Sleep` windows. The kernel caps warnings at 64 per process.
4. **CD Player Close is bounded and event-driven** (`apps/desktop/cdplayer.c`):
   - `WM_CLOSE` hides the window, arms a one-shot `CLOSE_TIMER` of
     `CLOSE_GRACE_MS` = 2000 ms, and takes over a finished request.
   - If the device was opened, the device close still runs on the worker.
   - When the deadline expires with a request or the device close still
     pending, the window is destroyed anyway. `ExitProcess` ends the abandoned
     worker. No error box appears, and nothing more is sent to the device.
   - The message loop waits on the queue and the worker's thread handle together
     (`MsgWaitForMultipleObjectsEx`, `MWMO_INPUTAVAILABLE`). A finished request
     is therefore taken over at once, never on a later 250 ms poll tick, and the
     close cannot lose a wake between the worker's exit and the next tick.
   - The 250 ms timer remains only for the position display and empty-drive
     retries.
   - The existing rules are kept: no error box at close, and the worker
     publishes only a complete disc model.
5. **Not changed: process exit.** `ExitProcess` still runs `DLL_PROCESS_DETACH`
   (`UserDllMain(0)`, `GlDllMain(0)`) while other threads run. Windows ends them
   first, and CiukiOS has no "terminate the other threads" step before the detach.
   - A thread that holds USER and waits for the loader lock can still block
     process exit.
   - CD Player is not exposed: its worker never takes USER.
   - Closing this gap needs a kernel W32 operation, so it is reported as
     follow-up work, not changed here.

## Audit of other desktop programs with a worker and a close path

| Program | Kind | Finding |
| --- | --- | --- |
| Media Player broker (`apps/mplayer/broker.c`) | Win32 PE | The receiver thread posts `WM_CLOSE` and exits while the window thread runs `DestroyWindow` (a `W32R_WINDOW_FREE` RPC under USER). This is the same inversion, fixed by decision 1. Close sends a local MCI close of a file device: no drive spin-up path. |
| Sound Recorder (`apps/accessories/recorder.c`) | native | No worker thread. Close is synchronous file I/O with the existing save prompt. |
| Control Panel network page (`apps/control/network_io.inc`) | native, pthread | No Win32 loader lock. `network_worker_stop` joins at teardown before `du_window_destroy`, bounded by the kernel network control call. Not this defect class. |
| Files transfer (`apps/files/transfer.c`) | native, pthread | `fm_transfer_destroy` sets `stopping` and joins. The copy loop checks `stopping` between chunks, and its I/O is bounded by the storage timeouts. Not this defect class. |
| Every third-party Win32 program | Win32 PE | Any thread exit racing a user32 or opengl32 call that reaches w32srv or the loader. Fixed by decisions 1 and 2. |

## Tests

- `tests/host/desktop/cdplayer_async_test.c` (production `cdplayer.c`):
  - a request that never answers: `WM_CLOSE`, then eight poll ticks, then the
    deadline. The window is destroyed with no box and no device call;
  - a hung device close;
  - Close racing the worker's exit, in both orders (worker finished before
    `WM_CLOSE`, and finished after it), with no double destroy;
  - the message loop taking a finished request from the worker handle with no
    timer.

  The old `cdplayer.c` never destroys the window after the deadline.
- `tests/host/win32/user32/user32_test.c` `test_lifecycle`: another thread
  holds USER and `UserDllMain(DLL_THREAD_DETACH)` must return without a pause.
  The old code spins and the guard aborts with "FAIL DLL_THREAD_DETACH waited
  for USER". `w32_user_thread_exit` still destroys the windows, procedures
  included.
- `tests/host/win32/kernel32_thread_exit_test.c`, run by `test_kernel32`
  (production `core.c`):
  - `ExitThread` order is USER, then GL, then the loader detach, then the
    kernel exit;
  - the lookups never run under the modelled loader lock.

  The old `ExitThread` ran no callout.
