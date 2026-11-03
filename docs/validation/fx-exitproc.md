# fx-exitproc: ExitProcess terminates the other threads before DLL process detach

- **Directive:** `docs/directives/fx-exitproc.md` (2026-11-03), the open
  follow-up of fx-cdclose (`docs/validation/fx-cdclose.md`).
- **Branch:** `wt/fx-exitproc`, based on `wt/fx-cdclose` (`915435705`).

## Defect

CiukiOS `ExitProcess` ran `CiukiProcessDetach` (every
`DllMain(DLL_PROCESS_DETACH)`) while the other threads of the process were
still running, and only then terminated the process. An executable entry
point that returned did the same (`services/start.c`). A live peer could:

- hold the USER, GDI, DirectDraw or OpenGL lock, a CRT/heap critical section
  or the audio lock, so the detach that needs it waited forever;
- sit in a w32srv transaction holding `FastPebLock`, which is also the loader
  lock;
- keep changing USER, GL, winmm or loader state while the detach tore it down.

This is the fx-cdclose class (a lock-order hang at thread exit) moved to
process exit.

## Sources

- Microsoft, *ExitProcess function*,
  https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess.
  Exiting a process does this, in order:
  1. "All of the threads in the process, except the calling thread, terminate
     their execution without receiving a DLL_THREAD_DETACH notification."
  2. "The states of all of the threads terminated in step 1 become signaled."
  3. "The entry-point functions of all loaded dynamic-link libraries (DLLs) are
     called with DLL_PROCESS_DETACH."

  The page also warns: "If one of the terminated threads in the process holds
  a lock and the DLL detach code in one of the loaded DLLs attempts to acquire
  the same lock, then calling ExitProcess results in a deadlock."
- Microsoft, *DllMain entry point*,
  https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain:
  - `lpvReserved` is "non-NULL if the process is terminating";
  - in that case "all threads in the process except the current thread either
    have exited already or have been explicitly terminated", and the DLL
    should not clean up;
  - "entry-point functions should not attempt to communicate with other
    threads or processes. Deadlocks may occur as a result."
- Microsoft, *Terminating a Process*,
  https://learn.microsoft.com/en-us/windows/win32/procthread/terminating-a-process:
  - DLLs get the detach on `ExitProcess`;
  - DLLs are not notified on `TerminateProcess`, whose threads "are terminated
    immediately with no chance to run additional code".
- Raymond Chen, *Quick overview of how processes exit on Windows XP*
  (2007-05-03), https://devblogs.microsoft.com/oldnewthing/20070503-00/?p=27003:
  - `ExitProcess` forcibly terminates the other threads, `TerminateThread`
    style;
  - a critical section owned by a terminated thread is then entered by anyone
    ("Open season on critical sections!");
  - a home-grown spin lock held by a dead thread hangs the detach.
- Raymond Chen, *During process termination, the gates are now electrified*
  (2010-01-22), https://devblogs.microsoft.com/oldnewthing/20100122-00/?p=15193:
  - Windows XP lets the detaching thread into an orphaned critical section;
  - Vista terminates the process instead.
- Wine 10.0, `dlls/ntdll/loader.c` `RtlExitUserProcess`, read in place in
  `build/external/wine-10.0`. It does this, in order:
  1. `RtlEnterCriticalSection(&loader_section)`;
  2. `RtlAcquirePebLock()`;
  3. `NtTerminateProcess(0, status)`, which terminates the other threads;
  4. `LdrShutdownProcess()`;
  5. `NtTerminateProcess(GetCurrentProcess(), status)`.

  `dlls/ntdll/sync.c` `RtlpWaitForCriticalSection` does not block while
  `RtlDllShutdownInProgress()`. ReactOS kernel32 `ExitProcess` uses the same
  order with the PEB lock.

Windows 9x and NT both terminate the peers before the process detach. This
is not an NTVDM matter: it concerns Win32 processes only, and DOS VMs are
unaffected.

## Decisions

1. **Order.** `ExitProcess` → ntdll `CiukiProcessExit(code)` →
   `w32_terminate(code)`. An entry point that returns, and the installer
   intercept, take the same path. `CiukiProcessExit` does this:
   1. **The loader lock (`FastPebLock`).** No peer is left inside a DllMain or
      a w32srv transaction.
      - A transaction that is not modal releases the lock when its reply
        arrives. A wait of about one second is named
        `[win32] warning check=exit-loader-lock-wait module=ntdll.dll`.
      - A modal transaction keeps the lock for as long as its dialog is open,
        so ExitProcess does not wait for it. The holder is terminated in the
        next step, and its transaction is abandoned in step 3.
   2. **Kernel `W32_S_EXIT_THREADS`** (`src/kernel/proc/win32/system.c`).
      - Every other Win32 thread of the process is admitted for termination
        exactly as `TerminateThread` admits one: `terminate_requested`, the
        suspend count cleared, interrupted, unparked.
      - It leaves at its next user return without running user code, with no
        `DLL_THREAD_DETACH`. `w32_thread_died` signals its thread object with
        the exit code and abandons its mutexes.
      - The caller waits on `w32_changed`, bounded by
        `W32_EXIT_THREADS_MS` = 250 ms. Each peer gets its next run and
        leaves at once. A peer that is still inside a kernel call (a device
        request) at the bound can never return to user mode, so it cannot
        run beside the detach. It is counted (`running=`) and the exit goes
        on.
      - A thread created by a peer's in-flight `CreateThread` is admitted
        too. A creator that has already been admitted gets
        `W32_STATUS_ACCESS_DENIED` (`syscall.c` `create_thread`).
      - A caller that is itself being terminated gets error 5, and the race
        between two `ExitProcess` calls is decided by the loader lock.
      - Record, only when a peer was terminated:
        `[win32] exit-threads pid= tid= terminated= running= ms=`.
   3. **Exit thread.** `w32_process_exit_begin(tid)`, and
      `RtlDllShutdownInProgress()` (a Windows XP export, as in Wine) becomes
      true. A w32srv transaction a terminated peer left in flight is
      abandoned: the channel is closed and the next request reconnects.
   4. **`CiukiProcessDetach`.** `DLL_PROCESS_DETACH` runs with `lpReserved`
      non-NULL (the loader already passed `terminating`), on the calling
      thread alone.
2. **Orphaned locks are entered, as Windows XP does.** After step 3 an owner
   other than the exit thread is dead. Taking the lock over is the only way
   the detach can finish, and its data is the same one Windows XP DLLs see.
   - The test is `w32_exit_takeover()`, through a new `w32_services` member,
     `process_exit`: the production `services/ciuki.c` and `ciuki_stub.c`
     answer `w32_process_exit_current()`, and host fixtures leave it NULL.
   - Owner-tracked locks are taken over with a compare-and-swap from the dead
     owner:
     - ntdll critical sections (`RtlEnterCriticalSection`): loader, heap,
       winmm/dsound and every application critical section;
     - USER (`u32_lock`);
     - GDI (`gdi_lock`);
     - DirectDraw (`dd_lock`);
     - OpenGL (`gl_lock`).
   - Anonymous spin locks stop spinning on the exit thread:
     - kernel32 TLS (`TlsFree` in CRT detaches);
     - kernel32 console handlers;
     - wsock32/ws2_32 (`WSACleanup`);
     - the ntdll registry key tracker;
     - the advapi32 registry broker client.

     advapi32 now imports `w32_get_services` (`scripts/win32/facades.py`).
   - Vista's alternative, terminating the process at the first orphaned lock,
     was rejected: it skips the remaining detaches, and CiukiOS targets
     Windows 98/ME/XP behaviour.
3. **The process exit is unchanged in other ways.**
   - The exit code is the `ExitProcess` value.
   - `reason=normal` stays: a peer leaves through `proc_thread_exit`, so it
     never stops the process and never sets `exit_reason`.
   - `threads=` still reports `peak_threads`.
   - `TerminateProcess` and the desktop's End Task use `W32_S_TERMINATE_PROCESS`
     (`proc_stop`, reason `killed`). A crash exit uses `w32_terminate` from
     the exception path (reason `crash`). Neither runs a detach, as on
     Windows, and neither is changed.

## Audit of `DLL_PROCESS_DETACH` (directive item 2)

The CiukiOS DLLs that have an entry point are user32, gdi32, opengl32,
ddraw, winmm, ntdll (`CiukiDllMain`) and dsetup. The rest are linked with
`/noentry`: kernel32, advapi32, version, lz32, wsock32, ws2_32 (a forwarder),
dsound, the codecs, shell, input and the help facades.

| DLL | Process detach work | Waits on another thread? | Change |
| --- | --- | --- | --- |
| user32 `UserDllMain(0)` | `cleanup_thread(0, U32_TEARDOWN)`: no procedure calls, no cross-thread sends. Clipboard and desktop RPCs are bounded (3 s). It also frees the classes and icons. | The USER lock. | Takeover. |
| gdi32 `GdiDllMain(0)` | Deletes the DCs and objects, releases the fonts, `gdi_printer_exit`. | The GDI lock. | Takeover. |
| opengl32 `GlDllMain(0)` | `wglDeleteContext` for each context. | The GL lock (a render thread inside a GL call). | Takeover. |
| ddraw `DDrawDllMain(0)` | `dd_native_stop` joined the pacing worker (`WaitForSingleObject`, INFINITE), then released the devices. | The pacing worker and the DirectDraw lock. | No join on process exit (the worker is already terminated; `FreeLibrary` still joins). Lock takeover. |
| winmm `AudioDllMain(0)` | Sets `quitting`, `SetEvent`, closes the native audio descriptor. | Nothing. It takes no audio lock and does not join the mixer. | None. Host check added. |
| dsound | `/noentry`. Its lock is the winmm audio critical section. | n/a | Covered by the critical-section takeover. |
| ws2_32 / wsock32 | `/noentry`. Applications call `WSACleanup` from their own detach or atexit. | The wsock guard spin lock. | Exit-thread break. |
| Broker clients | ntdll w32srv transport, registry broker and tracker; advapi32 registry. All are `/noentry`, reached from application detach code. | `FastPebLock` (a critical section), an in-flight transaction, the tracker and `busy` spin locks. | Loader lock first, abandonment, takeover and break. |
| ntdll `CiukiDllMain`, dsetup | No-op. | No. | None. |

Application DLLs and Wine-built upper DLLs (msvcrt atexit handlers) use
ntdll critical sections and kernel32 TLS, which are covered by the takeover.

## Tests

- **Kernel, production code** (`kernel_exit_threads_test.inc` in
  `tests/host/win32/kernel_core_test.c`). Three peers are tested: one
  preempted in user mode, one blocked in a native sleep (a lock spin), and
  one inside a device call that never returns.
  - The two runnable peers leave at their user return.
  - Their thread objects are signalled with the `ExitProcess` code before the
    call returns.
  - The device call is admitted, bounded (at most 251 ms of ticks) and
    reported as `running=1`.
  - A doomed creator is refused.
  - A doomed caller gets error 5.
  - The process stays live, with `reason` still normal.
  - Record validation is checked.

  On the old kernel the record is refused (`-EINVAL`, action 17 unknown).
- **ntdll, production code** (`tests/host/win32/process_exit_test.c`:
  `critical.c`, `ldr_exports.c`, `server.c`). Thread 1 calls ExitProcess from
  inside the dialog pump of thread 2's modal w32srv transaction, while
  thread 3 died holding the heap critical section. The test checks:
  - the order is kernel step, then detach (`KDX`);
  - no wait for the modal holder (a 1 ms sleep aborts the test);
  - the detach enters the orphaned loader lock and heap lock without
    `wait_word` (a wait aborts with "waited for a lock of a thread
    ExitProcess terminated");
  - the transaction was abandoned (one channel close);
  - `RtlDllShutdownInProgress()` is true.

  Before ExitProcess no thread takes over a held lock.
- **kernel32** (`kernel32_thread_exit_test.c`). `ExitProcess(0x2a)` runs
  ntdll's process exit, then terminates with the same code (`PT`). It does
  not call the detach directly.
- **DLLs, production code** (`tests/host/win32/user32/user32_test.c`
  `test_process_exit_detach`, plain and GL builds). Modelled thread 2 holds
  USER, and a real host thread, parked for good, holds the GDI, DirectDraw
  and (GL build) OpenGL locks. The DirectDraw pacing worker is running. Then
  the test runs, on the exit thread with `lpReserved = 1`:
  1. `GlDllMain`;
  2. `DDrawDllMain`;
  3. `UserDllMain`;
  4. `GdiDllMain`.

  All four must return with no USER spin, no futex wait (a 20 s watchdog)
  and no pacing-worker join, and USER must be free afterwards. Checked with
  the old code, file by file:
  - old `gdi32/objects.c`: watchdog FAIL;
  - old `user32/runtime.c`: spin guard FAIL;
  - old `ddraw/native.c`: "waited for the DirectDraw pacing worker" FAIL;
  - old `opengl32/context.c` (GL build): watchdog FAIL.
- **winmm audit** (`tests/host/win32/audio/runtime_test.c`). With the audio
  lock held by the terminated mixer, `AudioDllMain(0, 1)` takes no lock and
  waits for nothing.

## QEMU and hardware evidence

These records are expected:

- `[win32] exit-threads pid=<p> tid=<t> terminated=<n> running=0 ms=<0..250>`
  just before `[win32] exit pid=<p> ... reason=normal`, for each multi-thread
  Win32 program that exits through ExitProcess: CD Player, Media Player,
  installers and 3D titles.
- `running=` above 0 only with a device request in flight, such as CD Player
  Close during a spin-up.
- No `check=user-lock-wait`, `server-transport-lock-wait` or
  `exit-loader-lock-wait` warnings at exit.
