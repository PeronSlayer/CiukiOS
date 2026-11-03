# fx-exitq3: Quake III crashes in ExitProcess after the other threads are terminated

- **Directive:** `docs/directives/fx-exitq3.md` (2026-11-03), a regression of
  fx-exitproc (`docs/validation/fx-exitproc.md`, commit `ffa114570`).
- **Branch:** `wt/fx-exitq3`, based on `wt/beta-img16` (`dbc67398e`).
- **Evidence:** acc-t23 on beta-img16 (std `efc55365`), case `acc-quake3`,
  run `f1c533ea`, serial lines 3458-3946.

## What the record says

```
[win32] exit-threads pid=15 tid=34 terminated=1 running=0 ms=0
[win32] crash pid=15 tid=34 code=c0000005 module=unknown+004a77d4 eip=004a77d4
        r=00121c78,00fdffa8,00fdff01,00121cdc,00110000,00121cdc,00121c90,00121c4c,00000206
        s=ff:700093a5,00121cdc,00fdffa8,00121d2c,00121c78,00fca0c0,70009bc0,00fdffa8
```

Every address was mapped on the beta-img16 build outputs and on the
`quake3.exe` the demo installer wrote into the run's overlay (read in place
from `run.qcow2`, SHA-256 `2c0dd4d06e3282e0abc41ebc8e84e2d9868a17182ac175b232a9bb604a8269a3`,
image base `0x00400000`, size `0x3da000`, stack reserve 8 MiB). No game bytes
are copied here.

| Value | What it is |
| --- | --- |
| `eip=004a77d4` | `quake3.exe` `.text`: the MSVC CRT `_except_handler3` (the `VC20XC00` signature sits just before it). The faulting instruction is its first one, `push ebp`. |
| `700093a5` (`[esp]`) | `ntdll.dll` (base `0x70000000`) RVA `0x93a5`: the return address after `call *0x4(%ebx)` in the SEH dispatcher (`w32_dispatch_exception`, `invoke` inlined, code at `0x700092e0`, between the exports `RtlLeaveCriticalSection` and `RtlDispatchException`). The dispatcher had just called the handler. |
| `00121cdc`, `00fdffa8`, `00121d2c`, `00121c78` | The handler's arguments: exception record, establisher frame, context, dispatcher context. `0x00fdffa8` is `mainCRTStartup`'s SEH frame near the top of the main thread's stack (`0x00fe0000`). |
| `00fca0c0`, `70009bc0` | The dispatcher's nested-exception registration: the previous chain head and `nested_handler`. |
| `esi=00110000` | The TEB (`fs:0x18`). |
| `esp=00121c4c` | Not on the main stack: the thread's 8 KiB emergency stack (`0x120000`-`0x122000`, `src/kernel/proc/win32/personality.c`). |
| `module=unknown` | The EXE was no longer in the loader's module list. |

The handler's first instruction cannot fault on the stack (the record and
context sit on the same page above `esp`), so the fault is the instruction
fetch: the EXE's code was no longer mapped.

## Thread 35

Thread 35 is the winmm mixer thread, not the game's. `CiukiAudioAcquire`
(`sdk/win32/audio/runtime.c`) creates it on the first audio open,
`CreateThread(0, 65536, mixer_thread, 0, CREATE_SUSPENDED, 0)` at priority 15.
DirectSound shares that engine. Serial line 3747 is
`[audio] transport start ... task=quake3.exe` at about 378947 ms, and tid 35's
first activity window starts at 378945 ms (line 3798). Its
`longest=Wait:257:0:5` is the worker's `WaitForSingleObject(changed, wait)`
with a refill wait of about 5 ms, and 150-170 ms of user time a second is
the mixing and resampling. It owns the mixer, the wave/DirectSound
notification queue and the multimedia timer callbacks.

## Root cause

The quit runs `exit(0)` in Quake's static CRT, then `ExitProcess(0)`:

1. `CiukiProcessExit` takes the loader lock and runs `W32_S_EXIT_THREADS`. The
   mixer thread is terminated without `DLL_THREAD_DETACH` (line 3945), and the
   kernel then collects it (`proc_thread_collect` → `ua_release_owner`), which
   releases its stack, its emergency stack and its TEB.
2. `CiukiProcessDetach` called `w32_ldr_shutdown`, the loader's full teardown.
   `collect(l, 1)` ran every `DllMain(DLL_PROCESS_DETACH)` and then
   `destroy_module` for every module, which unmapped the EXE and every
   non-builtin DLL and removed them from the PEB lists.
3. The teardown then walked the per-thread records and wrote
   `t->teb->ThreadLocalStoragePointer = 0` for each (`0x700046af`,
   `movl $0x0,0x2c(%ecx)`). The mixer thread's record was still there,
   because it never ran `DLL_THREAD_DETACH`, and its TEB was gone: an access
   violation on the exit thread.
4. The dispatcher walked the main thread's SEH chain to `mainCRTStartup`'s
   frame and called `_except_handler3` in the unmapped EXE: a second access
   violation. The nested dispatch calls the same frame again (as Windows
   does: `ExceptionNestedException` skips frames up to the nested one, and that
   frame is called again), so the faults recursed down the stack, about 1 KiB
   each.
5. When a delivery frame reached the guard page (below `0xfca0c0`), the
   kernel's stack probe did not commit it (see "Secondary defect" below) and
   delivered the next fault on the emergency stack. There the dispatcher's
   own nested registration lies outside the TEB stack bounds, the dispatch
   returned `STATUS_BAD_STACK`, and ntdll reported the last context as the
   crash: `eip=004a77d4`, `esp=00121c4c`, `module=unknown`.

Before fx-exitproc the mixer thread was still alive during this teardown, so
its TEB was mapped and step 3 did not fault. The EXE was unmapped then too,
but nothing touched it before `w32_terminate`. fx-exitproc made the dead
thread record reachable. The latent defects are the teardown at process exit
(images unmapped while the exit thread still runs) and the loader's records
of threads that ended without `DLL_THREAD_DETACH`.

The host reproduction confirms the chain: the new regression test with the
old exit teardown, built for the real i386 adapter, ends with
`[win32] crash exception unhandled` (exit 90) in the same write.

## Sources

- Microsoft, *ExitProcess*,
  https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess:
  the other threads terminate without `DLL_THREAD_DETACH`, then the DLLs get
  `DLL_PROCESS_DETACH`; process termination then frees the resources.
- Microsoft, *DllMain entry point*,
  https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain: with
  `lpvReserved` non-NULL "all threads in the process except the current thread
  either have exited already or have been explicitly terminated by a call to
  the ExitProcess function, which might leave some process resources such as
  heaps in an inconsistent state. In this case, it is not safe for the DLL to
  clean up the resources. Instead, the DLL should allow the operating system
  to reclaim the memory."
- Microsoft, *Dynamic-Link Library Best Practices*,
  https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices:
  a DllMain must not call into code that can take other locks or wait for
  other threads.
- Microsoft, *TerminateThread*,
  https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread:
  DLLs attached to the thread are not notified; the thread's state is
  abandoned as it was.
- Raymond Chen, *Quick overview of how processes exit on Windows XP*,
  https://devblogs.microsoft.com/oldnewthing/20070503-00/?p=27003, and
  *During process termination, the gates are now electrified*,
  https://devblogs.microsoft.com/oldnewthing/20100122-00/?p=15193: the detach
  runs with the peers already gone, and their state is whatever they left.
- Wine 10.0, read in place in `build/external/wine-10.0`:
  - `dlls/ntdll/loader.c` `RtlExitUserProcess` → `LdrShutdownProcess` →
    `process_detach`: only `MODULE_InitDLL(..., DLL_PROCESS_DETACH,
    process_detaching)`. No module is unloaded or unmapped, no other thread's
    TEB is touched, and `process_detaching` stays TRUE (`LdrShutdownThread`
    and `process_attach` return at once afterwards).
  - `dlls/ddraw/main.c` DllMain: at `DLL_PROCESS_DETACH` with `reserved`
    non-NULL it releases no DirectDraw object (leftovers are only reported).
  - `dlls/opengl32/wgl.c`, `dlls/dsound/dsound_main.c`, `dlls/winmm/winmm.c`
    (`fImpLoad`): no cleanup when the process terminates.
- ReactOS: `dll/ntdll/ldr/ldrinit.c` `LdrShutdownProcess` (detach
  notifications, no unmapping),
  https://github.com/reactos/reactos/blob/master/dll/ntdll/ldr/ldrinit.c;
  `ntoskrnl/ke/i386/exp.c` `KiDispatchException` (the exception frame is
  copied to the user stack under a probe) and `ntoskrnl/mm/ARM3/pagfault.c`
  `MiCheckForUserStackOverflow` (a guard-page hit grows the user stack),
  https://github.com/reactos/reactos/tree/master/ntoskrnl.

This concerns Win32 processes only. DOS sessions (Windows 9x V86 VMs, and the
unrelated NT NTVDM) are not involved.

## Decisions

1. **Process detach is notifications only** (`sdk/win32/ldr/loader.c`
   `w32_ldr_process_detach`, called by ntdll `CiukiProcessDetach`). Every
   `DllMain(DLL_PROCESS_DETACH, lpReserved non-NULL)` and TLS callback runs in
   reverse initialization order, once. No image is unmapped and no module
   leaves the PEB lists: the exit thread's SEH frames, TLS callbacks and any
   application code a DLL legitimately reaches stay valid, and a crash record
   still names the module. The kernel releases the views with the address
   space (`w32_terminate`), as NtTerminateProcess does. `terminating` and
   `collecting` stay set, so a later `LoadLibrary` attaches nothing and a
   later `FreeLibrary` unmaps nothing (Wine keeps `process_detaching` TRUE).
   A nested `ExitProcess` from a DllMain continues with the modules not yet
   detached. The fx-exitproc order (loader lock, peers terminated, takeover,
   then detach) is unchanged.
2. **No record of a dead thread is dereferenced.** The process detach does not
   walk the per-thread records at all. `w32_ldr_shutdown`, now only the host
   fixtures' full teardown, writes only the caller's TEB.
3. **A reused TEB address is a new thread** (`w32_ldr_thread_attach`). A record
   left by a thread that ended without `DLL_THREAD_DETACH` (TerminateThread,
   or `W32_S_EXIT_THREADS`) matched the next thread the kernel gave the same
   TEB address, which was then taken as already attached: no TLS array, no
   `DLL_THREAD_ATTACH`. A fresh TEB's `ThreadLocalStoragePointer` is zero, so
   a record whose TEB no longer points at its own array is dropped and the
   new thread is attached fully. The dead thread's TLS blocks are the
   loader's and are freed then. Windows itself leaks a terminated thread's
   TLS; CiukiOS frees it only when the address is reused.
4. **DirectDraw makes no call into the application at process exit**
   (`sdk/win32/ddraw/surface.c`). Surface private data stored with
   `DDSPD_IUNKNOWNPOINTER` is an application object; the process-exit detach
   released it with the application's `Release`. On the exit thread
   (`w32_exit_takeover()`) the reference is dropped instead, as Wine's ddraw
   releases nothing when `reserved` is non-NULL. `FreePrivateData`,
   `IDirectDrawSurface::Release` and a `FreeLibrary` teardown still call
   `Release`.
5. **Secondary defect, kernel exception delivery at the guard page**
   (`src/kernel/proc/win32/exception.c` `w32_deliver`). The stack probe only
   committed guard pages while the frame started at or below the guard
   address (`sp <= stack_guard`). A frame that started inside the guard page,
   the usual case when an exception is taken within about 800 bytes of the
   committed stack, went to the emergency stack, where a second exception is
   fatal. The probe now runs while the frame reaches the guard page
   (`sp < stack_guard + PAGE_SIZE`), so the stack grows as Windows grows it.
   This did not cause the Quake crash (the recursion would have exhausted the
   8 MiB stack instead), but it is why the record shows the emergency stack.
6. **Lock takeover is kept.** The detach still enters a lock a terminated
   thread held (fx-exitproc). Windows XP does exactly that ("open season"),
   which the directive allows. The data behind such a lock may be half
   updated; Microsoft's guidance is that a DLL should then not clean up. The
   CiukiOS user32, gdi32, opengl32 and DirectDraw detaches still free their
   in-process state at process exit (fx-exitproc decision); moving them to
   "no in-process cleanup when lpReserved is non-NULL", as Wine's opengl32,
   dsound and ddraw do, is a possible follow-up and is not part of this fix.

## Audit of the class (directive item 3)

The class: work that runs on the exit thread after `W32_S_EXIT_THREADS` and
reaches application code, state a terminated thread owned, or memory the
kernel released with it.

| Path | Application code? | Terminated thread's state? | Result |
| --- | --- | --- | --- |
| Loader process detach (`CiukiProcessDetach`) | Only what Windows calls: DLL entry points and TLS callbacks, EXE TLS callbacks included, with the images mapped. | Wrote the dead mixer thread's TEB; unmapped the EXE under the exit thread's SEH chain. | Fixed (decisions 1-2). |
| Loader thread attach after a thread died without detach | No. | Stale record matched a reused TEB address. | Fixed (decision 3). |
| winmm `AudioDllMain(0)` | No: it sets `quitting`, `SetEvent(changed)` and closes the native stream (`wa_close`). Wave, MIDI, MCI and DirectSound notifications, `timeSetEvent` callbacks and `CALLBACK_FUNCTION` deliveries run only on the mixer thread, which is dead. | `wa_close` reads `engine.opened` and closes the descriptor; it takes no lock and joins nothing. | No change. |
| winmm MCI worker (`mci.c`), CD reader (`mcicd.c`), kernel32 timer-queue and console-control threads | Not reached: no DLL entry runs them at detach (kernel32 is `/noentry`; winmm has one entry, above). | Terminated with the other threads. | No change. |
| dsound | `/noentry`; notifications are the winmm worker's. | n/a | No change. |
| user32 `UserDllMain(0)` | No: `U32_TEARDOWN` sends no message and calls no window procedure, hook, `TIMERPROC` or clipboard render (`windows.c` `u32_destroy`, `callbacks = mode == U32_NORMAL`). | Windows of terminated threads are released, with the USER lock taken over. | No change (decision 6). |
| gdi32 `GdiDllMain(0)` | No: DCs, objects and fonts are freed; `gdi_printer_exit` closes spool handles. A printer `AbortProc` is called only by `StartPage`. | GDI lock taken over. | No change (decision 6). |
| opengl32 `GlDllMain(0)` | No: `wglDeleteContext` on every context. | A context a terminated render thread was using; GL lock taken over. | No change (decision 6). |
| ddraw `DDrawDllMain(0)` | Yes: `IUnknown::Release` of application objects kept as surface private data. | Pacing worker not joined (fx-exitproc). | Fixed (decision 4). |
| msvcrt `onexit` tables | CiukiOS ships no msvcrt with a DllMain; the application's CRT runs its `atexit` table in `exit()`, before `ExitProcess`, with every image mapped. | n/a | No change. |
| ntdll `CiukiDllMain`, dsetup | No-op. | n/a | No change. |
| kernel32 `TlsFree` from a CRT detach | No. | Clears by generation; never writes another thread's TEB. | No change. |
| Kernel exception delivery near the guard page | n/a | n/a | Fixed (decision 5). |

## Tests

- **Loader, production `loader.c`** (`tests/host/win32/adapter/runtime_tests.c`
  mode `process-exit`, in `test_loader.py` `test_runtime_models` and, on the
  real i386 adapter, `test_real_i386_runtime_models`). The process is
  `compiled-tls.exe` (static TLS and TLS callbacks) with `consumer-dll.dll` and
  `provider.dll` (DllMain). A worker thread is attached, terminated without
  detach, and its TEB is replaced by a fresh one at the same address for the
  next thread, the audio mixer, which is then terminated with its TEB
  released. `w32_ldr_process_detach` must:
  - deliver exactly one `DLL_PROCESS_DETACH` to each attached DLL and none to
    the EXE's entry point;
  - keep every mapping, the module count, `loader.main`, the PEB image base
    and the EXE's `MZ` header readable;
  - keep the exit thread's TLS array;
  - write no dead TEB (on i386 the TEB page is unmapped);
  - afterwards, attach nothing on `LoadLibrary`, unmap nothing on
    `FreeLibrary`, and notify nothing on a nested call.

  Failing on the old code:
  - old `loader.c` (with the old exit teardown): FAIL at the reused TEB (no
    TLS array) on both builds;
  - old exit teardown with the attach fix: i386 adapter
    `[win32] crash exception unhandled` (exit 90), the write into the freed
    TEB; H0 model FAIL at the mapping check (the images were unmapped).
- **Kernel, production `exception.c`** (`tests/host/win32/kernel_core_test.c`):
  an exception taken 64 bytes above the guard page is delivered on the
  thread's stack with the guard page committed and moved down one page.
  Old `exception.c`: FAIL (emergency delivery).
- **DirectDraw, production `surface.c`** (`tests/host/win32/ddraw/engine.c`
  mode `exit-private`, `test_ddraw.py`): a surface holding an application
  `IUnknown` as private data; the process-exit detach on the exit thread
  calls no `Release`, a non-exit teardown calls it once, and nothing leaks.
  Old `surface.c`: FAIL (`app_releases == 1` on the exit thread).
- `tests/host/win32/process_exit_test.c` (fx-exitproc) now stubs
  `w32_ldr_process_detach`, the call `CiukiProcessDetach` makes.

## QEMU evidence still needed (lead)

On this branch's canonical build, `acc-quake3` and the other multi-thread
Win32 exits, with `/usr/bin/grep -a` on `serial.log`:

- `[win32] exit-threads pid=<p> tid=<t> terminated=<n> running=0 ms=<0..250>`
  followed by `[win32] exit pid=<p> code=00000000 reason=normal ... threads=2`
  for `quake3.exe`, and no `[win32] crash pid=<p>` between the two.
- No `[win32] crash` naming `module=unknown` at any program exit.
- The fx-exitproc expectations still hold: no `check=exit-loader-lock-wait`,
  `check=user-lock-wait` or `check=server-transport-lock-wait`; End Task
  gives `reason=killed` with no `exit-threads` record.
