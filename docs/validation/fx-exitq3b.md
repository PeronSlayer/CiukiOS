# fx-exitq3b: process-termination detach touches no dead thread's state; peers signalled before detach

- **Date:** 2026-11-04.
- **Follows:** fx-exitproc and fx-exitq3 (`docs/validation/fx-exitproc.md`,
  `docs/validation/fx-exitq3.md`).
- **Input:** the read-only Codex review of fx-exitq3
  (`build/codex/fx-exitq3-review.md`, five findings).
- **Branch:** `wt/fx-exitq3b`, from `wt/fx-exitq3` `0bb911be3`.

## Sources

1. **Microsoft, DllMain entry point**
   (<https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain>),
   remarks on `DLL_PROCESS_DETACH`:
   - "If the process is terminating (the lpvReserved parameter is non-NULL),
     all threads in the process except the current thread either have exited
     already or have been explicitly terminated by a call to the ExitProcess
     function, which might leave some process resources such as heaps in an
     inconsistent state.
   - "In this case, it is not safe for the DLL to clean up the resources.
     Instead, the DLL should allow the operating system to reclaim the
     memory."
2. **Microsoft, ExitProcess remarks**
   (<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess>):
   - all the threads of the process, except the caller, terminate without
     `DLL_THREAD_DETACH`;
   - "the states of all threads of the process become signaled";
   - then the DLLs receive `DLL_PROCESS_DETACH`.
3. **Microsoft, Dynamic-Link Library Best Practices**
   (<https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices>):
   at process termination, do no cleanup in `DllMain`.
4. **Wine 10.0** (`build/external/wine-10.0`):
   - `dlls/opengl32/wgl.c` DllMain `DLL_PROCESS_DETACH`: `if (reserved) break;`
   - `dlls/ddraw/main.c` DllMain `DLL_PROCESS_DETACH`:
     - it releases no object;
     - it only emits debug warnings for leaked objects;
     - `if (reserved) break;` skips even `UnregisterClass`.
   - `dlls/gdi32/objects.c` DllMain: nothing at detach.
   - `dlls/user32/user_main.c` DllMain `DLL_PROCESS_DETACH`: only
     `FreeLibrary(imm32_module)`. No window or thread state is released;
     win32u/the server clean the process up.
5. **CiukiOS real-time rules**: `docs/design/win98-class-resource-management.md`
   R1.
   - IRQ-disabled software work is limited to ≤100 µs.
   - Work between safe points targets ≤1 ms.
   - A fixed iteration count needs a conservative cost model.
6. **CiukiOS kernel model**: `docs/design/device-manager.md` and
   `docs/design/kernel-entropy.md`. The uniprocessor kernel does not preempt
   kernel code.

## Findings checked against the code

All five findings were confirmed. None was rejected.

### 1. [P1] USER detach walks stack-local send frames: confirmed

- `u32_sent` (`sdk/win32/user32/messages.c`) published
  `struct u32_send_frame frame` from its own stack in `t->send`.
- `cleanup_thread` (`sdk/win32/user32/runtime.c`) walked `t->send` and read
  `f->data` and `f->prev`. It does so in three modes:
  - `U32_TEARDOWN`: the process detach;
  - `U32_VICTIM`: `w32_user_thread_cleanup` after `TerminateThread`;
  - `U32_NORMAL`.
- The VICTIM case has the same defect class as the review's case: the
  terminated thread's stack belongs to the kernel once it is reaped.

**Host reproduction on the old code.** A worker runs on its own ucontext
stack. It receives a sent message and is never resumed. The stack is then
made `PROT_NONE`:
- `w32_user_thread_cleanup`: AddressSanitizer SEGV at `runtime.c:487` in
  `cleanup_thread`.

### 2. [P1] DirectDraw reads the application IUnknown before checking the exit path: confirmed

- In `dd_surface_destroy`, `obj->vt[2]` was loaded before
  `w32_exit_takeover()` was tested.
- Old code, with the object on an inaccessible page: SEGV at
  `surface.c:226` in `dd_surface_destroy`.

### 3. [P1] Lock takeover lets the exit teardown destroy half-built state: confirmed

- `dd_init` linked the object into `objects` before setting the interface
  owners.
- `w32_ddraw_process_exit` then called `dd_release(&objects->interfaces[0])`.
- Old code, with an object published but not yet initialised: UBSan
  "member access within null pointer" at `objects.c:156` in `dd_release`.
- The same class exists wherever a takeover lets a detach free structures
  a terminated thread was updating. The detaches of user32, gdi32 and
  opengl32 all freed in-process state after taking over their locks.

### 4. [P2] Detach can begin with peer handles unsignalled: confirmed

- `exit_threads` returned after `W32_EXIT_THREADS_MS` with a victim still
  inside a kernel call.
- That victim's thread object stayed unsignalled (`STILL_ACTIVE`) and its
  mutexes stayed owned.
- The fx-exitproc kernel test asserted exactly that state:
  `!busy->w32->identity->signalled`.

### 5. [P2] IRQ-off scan without a cost bound: confirmed

The review named one IRQ-disabled section. There were two:
- `exit_admit` scanned all 256 thread slots under `irq_save`.
- The kwait predicate `exit_settled` scanned all 256 slots too
  (`exit_running`). `wait_until` (`src/kernel/core/sync.c`) evaluates its
  predicate with interrupts disabled.

**Conservative model of the old sections** (PIII-M at 1.13 GHz, SDRAM
latency of about 150 ns):
- Each occupied slot costs up to 4 cold cache lines: `threads[]`,
  `proc_thread`, `w32_thread`, and the identity object.
- One cold scan: 256 × 4 × 150 ns ≈ **154 µs**.
- That is above the 100 µs IRQ-off budget.
- This is a model, not a measured overrun. It is still a validation failure
  under R1.

## Decisions and fix

### A. Peers are signalled before the detach (finding 4)

- New `w32_thread_terminated(t, code)` (`src/kernel/proc/win32/objects.c`):
  the **logical** termination of a thread that cannot return to user mode.
  - It signals the thread object with the exit code.
  - It abandons the mutexes the thread owns.
  - It drops its timer APCs.
  - It wakes the waiters.
- `w32_thread_died` still performs the **real** death when the kernel call
  drains. That is the only point where the kernel state is released: send
  records, queue, TEB and stack. The draining call may still be using them.
  - A send record freed early is a use-after-free. `w32_messages_thread_died`
    would free the record a victim blocked in `W32_MSG_SEND` still reads.
  - The real death repeats the mutex pass, so a mutex acquired in between is
    abandoned too.
  - It keeps the exit code of the logical termination.
- **`exit_threads`** (`src/kernel/proc/win32/system.c`), at the bound:
  1. It admits any thread that appeared late.
  2. It calls `w32_thread_terminated` for every victim still running, with
     that victim's own `terminate_code`.
  3. It returns `extra` = the threads still draining. The `running=` field
     of `[win32] exit-threads` now counts these threads, which are already
     signalled.
- `exit_victim` excludes signalled threads. A second `ExitProcess` call
  therefore returns at once.
- A thread admitted for termination is no longer given initial ownership of
  a mutex it creates (`CreateMutex(bInitialOwner)` from inside a draining
  call).
- **What a DLL detach now observes:**
  - `WaitForSingleObject` on a peer handle succeeds;
  - `GetExitCodeThread` returns the code;
  - the peer's mutexes are abandoned.

  This is Microsoft's step 2.

### B. Nothing runs with interrupts disabled over the slots (finding 5)

- `exit_admit` no longer uses `irq_save`.
  - The kernel is uniprocessor and does not preempt kernel code. A pass
    that does not block is therefore atomic with respect to every task.
  - No IRQ handler reads or writes `terminate_requested`, `suspend` or the
    thread slots. `TerminateThread`'s admission already ran without
    `irq_save`.
- The wait predicate is O(1): `exit_settled` compares
  `w32_changed_generation()` with a snapshot taken before the pass.
  - Every relevant change calls `w32_changed_wake`, which bumps the
    generation: a victim's death, a signal, an admission.
  - `w32_changed` is woken only from `w32_changed_wake`.
  - The caller rescans with interrupts enabled.
- **Cost bound**, same model as above:
  - **IRQ-disabled:** the predicate is three loads and a compare.
    - `proc_interrupt` and `w32_unpark` still have their existing O(1)
      sections per victim. These sections are shared with
      `TerminateThread`.
  - **Interrupts enabled, longest span between blocking points:**
    - the last loop iteration: up to 3 scans;
    - the closing admission: up to 2 scans;
    - the final signal pass: 1 scan.

    That is 6 scans: one cold (154 µs) and five warm (each 256 × 4 lines ×
    about 7 ns in L2 ≈ 7 µs). The total is about **190 µs**, plus the
    per-victim calls. This is within the 1 ms target between safe points.
  - **Per draining victim,** `w32_thread_terminated` walks the object list,
    up to `W32_OBJECT_MAX` (8192), once. It then runs `w32_changed_wake`.
    That is the same work `w32_thread_died` already does at every thread
    death, so the bound is inherited, not new. It occurs only for victims
    still inside a device call after 250 ms.

### C. A DLL's detach for process termination touches no state (findings 1, 2, 3)

Every CiukiOS DLL entry point now distinguishes `lpReserved`. The rules
come from Microsoft's DllMain guidance and Wine 10.0:

| DLL | lpReserved non-NULL (ExitProcess) | lpReserved NULL (FreeLibrary) |
| --- | --- | --- |
| user32 `UserDllMain` | Sets `u32_exiting`, nothing else. No lock is taken, and no window, thread record, send frame or class is walked or freed. w32srv retires the windows at channel close (`wr_exit`); the desktop drops the clients and the display lease (`desk_drop_client`). | Full teardown as before. |
| ddraw `DDrawDllMain` (moved from `native.c` to `objects.c`, same PE entry) | Nothing: no object, surface or lock is touched, no application `IUnknown` is read, and the pacing worker is not joined. The desktop revokes the lease and restores the mode on client drop. | `w32_ddraw_process_exit` as before. |
| gdi32 `GdiDllMain` | Frees nothing. If no terminated thread holds the GDI lock, it aborts open print jobs (`gdi_printer_exit`: spool files deleted, the one effect outside the process); otherwise nothing. | `w32_gdi_process_exit` as before. |
| opengl32 `GlDllMain` | Frees and closes nothing; the kernel's render3d sweep (`render3d_process_exit`) retires the contexts. If no terminated thread holds the GL lock, it writes the GL census of each context left open (`gl_census_exit`); otherwise nothing. | Every context deleted as before. |
| winmm `AudioDllMain` | Unchanged. It frees nothing: it sets `quitting`, signals the event and closes the stream descriptor, and takes no lock a peer could hold. | Unchanged. |
| `CiukiDllMain` (ntdll services), `CiukiSetupDllMain` | No-ops (unchanged). | No-ops. |

Other changes in this group:

- **The send frame is a USER heap block** (`u32_sent`).
  - It is published in the thread record and released by `u32_sent` itself
    or by `cleanup_thread`. No cleanup path reads a thread's stack.
  - If the allocation fails, the message is answered 0 at once, so the
    sender is not left waiting forever.
  - The only other stack frame stored in a thread record is `hook_frame`
    (`hooks.c`). Only its own thread walks it, and cleanup zeroes it without
    reading it.
  - Wine-built DLLs follow Wine's own detach rules.
- **ddraw `dd_surface_destroy`:** the object and its vtable are read only
  on the non-exit branch (finding 2). That path is still reachable when
  another module's detach releases a surface on the exit thread.
- **ddraw `dd_init`:** the object is published last, with a release store
  (finding 3, defence in depth). No teardown can find an object whose
  interface owners are unset.

Lock takeover ("open season") stays as it was for calls that still run on
the exit thread, such as an application TLS callback or another DLL calling
into USER or GDI. The DLLs' own termination detaches no longer depend on it.

## Regression tests (each fails on the old code)

| Test | Old code result |
| --- | --- |
| `tests/host/win32/kernel_exit_threads_test.inc` (`test_kernel_core`): the device-call victim is signalled with code `0x2a` and its mutex is abandoned before the call returns; a late `CreateMutex(TRUE)` gets no owner; a second call returns at once; the real death keeps the code | FAIL at `busy->w32->identity->signalled && ... exit_code == 0x2a` |
| `user32_test.c` `test_victim_send_frame`: a worker terminated inside its window procedure while handling a sent message, its stack made `PROT_NONE`, then `w32_user_thread_cleanup` | AddressSanitizer SEGV, `runtime.c:487` `cleanup_thread` |
| `user32_test.c` `test_process_exit_detach`: the same parked sender on the termination detach; the detach frees no USER allocation and takes no lock, then a FreeLibrary detach reclaims everything | Old `UserDllMain`: `allocations == before` fails (and with the old stack frames the walk faults) |
| `ddraw/engine.c` `exit-private`: an application `IUnknown` on an inaccessible page, released on the exit path | SEGV, `surface.c:226` `dd_surface_destroy` |
| `ddraw/engine.c` `exit-terminate`: a device, a surface, and an object published before its interfaces (the old `dd_init` state); `DDrawDllMain(…, 1)` frees nothing | UBSan null member access, `objects.c:156` `dd_release` |
| `gl/hardware.c`: `GlDllMain(…, 1)` leaves hardware contexts, textures and closes unchanged; `GlDllMain(…, 0)` still collects them | Old `GlDllMain` closed everything (assertion fails) |

**How the old code was checked.**
- The kernel and user32 rows used the HEAD (`0bb911be3`) files, restored
  temporarily.
- ddraw `exit-terminate` used the old `DDrawDllMain` body (detach regardless
  of `lpReserved`). The old file is in `native.c`, which the engine fixture
  does not link.

## QEMU and hardware evidence still needed

The lead must collect it. `serial.log` is read with `/usr/bin/grep -a`.

- **`acc-quake3`:**
  - `[win32] exit-threads pid=<p> tid=<t> terminated=1 running=0 ms=<0..250>`,
    then `[win32] exit pid=<p> code=00000000 reason=normal ... threads=2`;
  - no `[win32] crash pid=<p>` between them;
  - the display returns to the desktop mode; the desktop log shows the lease
    revoked at client drop.
- **Every acceptance case that ends a full-screen DirectDraw or OpenGL
  program without releasing it:**
  - the desktop mode is restored after the exit;
  - no stale lease;
  - `GL_CENSUS` records still appear for contexts the program left open.
- **`running=<n>` with n > 0** in an `exit-threads` record now means
  signalled threads that are still draining. Look for a `[win32] exit`
  record of the same pid afterwards.
- **No new `check=exit-loader-lock-wait`, `user-lock-wait` or
  `server-transport-lock-wait` warnings.**
- **Print spooling:** a job left open at exit leaves no spool directory
  under the spool path.
