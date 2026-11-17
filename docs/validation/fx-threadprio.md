# fx-threadprio: native thread priorities (POSIX) on the Win32 table

Directive: `docs/directives/fx-threadprio.md`. Written on 2026-11-17 (clock checked). Base: `wt/threadprio` at `da6462472`. Host work only; the QEMU and hardware checks are listed in section 6.

## 1. Sources

- Microsoft Learn, [SetThreadPriority](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority): the seven thread priority values THREAD_PRIORITY_IDLE (-15), LOWEST (-2), BELOW_NORMAL (-1), NORMAL (0), ABOVE_NORMAL (1), HIGHEST (2), TIME_CRITICAL (15), relative to the process class.
- Microsoft Learn, [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities): the base priority of a thread is derived from the process class and the thread value; IDLE and TIME_CRITICAL give fixed levels.
- Microsoft Learn, [SetPriorityClass](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setpriorityclass) and [Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts): only the realtime class needs a privilege; the foreground process's class is raised and input boosts the window owner.
- Pietrek, *Windows 95 System Programming Secrets*, pp. 124–142, as already recorded in `docs/design/win98-class-resource-management.md`: Windows 95 class bases (idle 4, normal 7/9, high 13) and relative offsets -2..+2. The kernel's existing `proc_priority_win32` follows it.
- The Open Group Base Specifications Issue 8: [pthread_setschedparam](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_setschedparam.html), [sched_get_priority_max](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sched_get_priority_max.html), [getpriority/setpriority](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getpriority.html), [nice](https://pubs.opengroup.org/onlinepubs/9799919799/functions/nice.html). nice returns the new value and fails with EPERM for a raise without privilege; pthread calls return the error number.
- Linux man-pages, [setpriority(2)](https://man7.org/linux/man-pages/man2/setpriority.2.html):
  - EACCES when a caller without CAP_SYS_NICE asks for a lower nice value;
  - EPERM when the target belongs to another user;
  - under NPTL the nice value is a per-thread attribute, and `who` may be a thread ID;
  - the raw system call returns `20 - nice` so that no nice value looks like an error.
- pthreads-win32 (the POSIX threads layer for Windows), [sched_get_priority_max.c](https://github.com/GerHobbelt/pthread-win32/blob/master/sched_get_priority_max.c) and [pthread_setschedparam.c](https://github.com/GerHobbelt/pthread-win32/blob/master/pthread_setschedparam.c):
  - SCHED_OTHER's `sched_priority` is the Win32 thread priority value;
  - the range is THREAD_PRIORITY_IDLE..TIME_CRITICAL, for every policy;
  - values strictly between IDLE and LOWEST become LOWEST, and values between HIGHEST and TIME_CRITICAL become HIGHEST;
  - policies other than SCHED_OTHER are ENOTSUP.
- Wine, [server/thread.c](https://github.com/wine-mirror/wine/blob/master/server/thread.c) `apply_thread_priority` (Linux): maps an NT level 1..15 linearly onto nice 19..-19, `niceness = min + (level - 1) * range / 14`. Applied to the normal class (NT base 8), it gives the nice values that CiukiOS reports for each step: 19, 6, 3, 0, -2, -5, -19.

## 2. What the code did before

- `src/kernel/proc/priority.c` had two unrelated translations. The Win32 one, `proc_priority_win32`, was used by SetThreadPriority and SetPriorityClass (`proc/win32/system.c`) and CreateProcess (`proc/win32/process.c`). The POSIX one, `proc_priority_posix`, was a private nice band table (-20 → 13, 0 → 7, 19 → 1) used only for nice 0 in `task_create_native`.
- There was no system call and no libc function for a native program to change any priority. `pthread_setschedparam`, `sched_get_priority_*`, `setpriority`, `getpriority` and `nice` were not in the SDK (newlib's `<sched.h>` declarations are disabled for this target; `<sys/resource.h>` had only `getrusage`).
- Every native thread therefore ran at the normal level. In the focused process that is 7 + 2 = 9, the compositor's own level. A decode or network worker shared round-robin turns with the compositor, so on one CPU the pointer waited up to a quantum (the negative control in section 4 measures 6 ms dispatch and 8 ms per 2 ms frame).
- The Win32 thread class (P_IDLE/P_NORMAL/P_INTERACTIVE) was computed inline in three places, and the service priority call (`proc/win32/service.c`, W32_SVC_PRIORITY) always used P_NORMAL, even for the idle class or the IDLE step. SetThreadPriority used P_IDLE in those cases. That is the defect class: the same Win32 value got a different scheduler class depending on the caller.

## 3. Decisions and the change

1. **One table** (`src/kernel/proc/priority.c`).
   - `priority_steps[]` lists the seven Win32 steps with their reported nice values.
   - `proc_priority_kind()` is the class of a step: the idle class and the IDLE step are P_IDLE, TIME_CRITICAL is P_INTERACTIVE, every other step is P_NORMAL.
   - `proc_priority_win32()` (unchanged values) gives the level.
   - `proc_priority_nice_step()` and `proc_priority_step_nice()` convert nice values; `proc_priority_snap()` applies the pthreads-win32 rounding.
   - SetThreadPriority/SetPriorityClass (`system.c priority_apply`), CreateProcess (`win32/process.c`), the Win32 service priority call (`service.c`) and the POSIX calls all use these functions. A host test checks that the shared class equals the expression SetThreadPriority used before, for 3 classes × 7 steps.
2. **Nice bands.**

   | Nice set | Step | Nice reported | Level (normal class) |
   | --- | --- | --- | --- |
   | 19 | IDLE (-15) | 19 | 1, P_IDLE |
   | 5..18 | LOWEST (-2) | 6 | 5 |
   | 1..4 | BELOW_NORMAL (-1) | 3 | 6 |
   | 0 | NORMAL (0) | 0 | 7 |
   | -1..-3 | ABOVE_NORMAL (1) | -2 | 8 |
   | -4..-18 | HIGHEST (2) | -5 | 9 |
   | -19, -20 | TIME_CRITICAL (15) | -19 | 15, P_INTERACTIVE |

   - The reported values come from Wine's mapping. Each band boundary lies halfway between two reported values.
   - No nonzero nice value collapses to NORMAL, because every nonzero nice changes a Linux CFS weight.
   - Only the range ends reach IDLE and TIME_CRITICAL, as pthreads-win32 reserves those two steps.
   - A thread keeps the exact nice value it was given: `setpriority(…, 7)` then `getpriority` returns 7. A step set through pthread reports the table's nice value.
   - `proc_priority_posix` now goes through this table. Nice 0 is still level 7. Its only caller passes nice 0, so no running thread changes; nice -20 is now 15 instead of the old private 13.
3. **System call 104, `CIUKI_SYS_PRIORITY`** (`abi.h`; `proc/thread.c proc_priority_call`, dispatched from `syscalls_proc.c`).
   - Arguments: GET or SET; scope PROCESS (a PID, 0 for the caller) or THREAD (a thread ID of the caller's own process, 0 for the calling thread); encoding NICE or STEP.
   - GET returns the value plus 32, so no nice value or step falls in the error interval. This is the Linux kernel's technique; Linux uses `20 - nice`.
   - Order of checks: arguments (EINVAL), Win32 caller or target (EPERM), the target (ESRCH, then EPERM), then the raise privilege (EACCES).
4. **Security.**
   - Any value at or below normal is free. A negative nice value (ABOVE_NORMAL and higher) needs an administrator or SYSTEM (`security_device_admin`).
   - This follows the directive and Unix (CAP_SYS_NICE). On Windows, unlike Unix, the thread steps need no privilege; only the realtime class does. Win32 SetThreadPriority keeps its behaviour and is not changed by this rule.
   - Returning to normal after lowering is allowed, as on Windows. Linux with the default RLIMIT_NICE 0 refuses it.
   - Another process: GET is public, as on Unix. SET follows the existing kill/terminate rule: the same user or an administrator; SYSTEM processes only for SYSTEM callers; never PID 1.
5. **Process and thread scope.**
   - `PRIO_PROCESS` sets the process value and applies it to every thread. The POSIX nice value is per process, and Linux/NPTL threads inherit it, so `nice -n 10`-style use lowers the whole program.
   - `PRIO_THREAD` (3, CiukiOS) and the pthread calls change one thread.
   - A new thread starts at its creator's value (Linux/NPTL).
   - A spawned child starts at a positive parent value, never a negative one. Unix inherits nice; CreateProcess inherits only an idle parent class; a spawn never carries a privilege.
6. **System classes stay.** A thread whose class the system gave keeps it: the session compositor (P_INTERACTIVE from `proc_compositor_class`, with no configured level), device and high service classes. Scope THREAD refuses such a thread with EPERM; scope PROCESS skips it. TIME_CRITICAL set through the API is P_INTERACTIVE with a configured level, so it stays adjustable. The foreground boost (+2 for P_NORMAL threads of the focused process) and the input boost (+2 for 20 ms) are unchanged.
7. **Not supported.**
   - Win32 processes: native call 104 returns EPERM; they keep SetThreadPriority/SetPriorityClass.
   - PRIO_PGRP and PRIO_USER: EINVAL.
   - SCHED_FIFO and SCHED_RR: ENOTSUP from pthread_setschedparam. `sched_get_priority_min/max` report -15/15 for these policies as well, as pthreads-win32 does.
8. **SDK** (`sdk/libciuki/priority.c`, MIT).
   - New and changed headers in `sdk/sysroot-overlay/include`:
     - `<sched.h>` replaces newlib's, with `sched_get_priority_min/max`;
     - `<sys/resource.h>` replaces newlib's: rusage is unchanged, and PRIO_* and getpriority/setpriority are added;
     - `<pthread.h>` adds `pthread_setschedparam/getschedparam/setschedprio`;
     - `<sys/unistd.h>` adds `nice`;
     - `<sys/types.h>` adds `id_t`;
     - `<ciuki/priority.h>` documents the table.
   - Behaviour:
     - pthread calls turn a kernel EACCES into EPERM, as POSIX specifies;
     - nice returns EPERM;
     - setpriority clamps its value to -20..19 and keeps EACCES, as Linux does.
   - `docs/developer-api.md` is regenerated. `scripts/gen_api_reference.py` now also covers `sched.h` and `sys/resource.h`.

## 4. Host evidence

- `tests/host/scheduler_priorities_test.c` (production `task.c`, run by `test_kernel_latency.py`). In `lowered_worker_test`, the session compositor (P_INTERACTIVE user thread) wakes every 16 ms for 2 ms of work. Beside it, a CPU-bound worker of the focused process is set through the shared table.

  | Worker | Worker level | Compositor's worst dispatch | Compositor's worst 2 ms frame |
  | --- | --- | --- | --- |
  | IDLE | 1 | 0 ms | 2 ms |
  | LOWEST | 7 | 0 ms | 2 ms |
  | BELOW_NORMAL | 8 | 0 ms | 2 ms |
  | NORMAL (negative control, the state before this change) | 9 | 6 ms | 8 ms |

  The bound checked for the lowered workers is dispatch 0 ms and frame ≤ 3 ms, far inside the 20 ms input-boost window. The test also checks that there were no starvation boosts.
  `mappings()` checks:
  - the shared class against the old SetThreadPriority expression (all classes and steps);
  - the nice round trip for every value from -20 to 19;
  - the reported nice values;
  - the pthreads-win32 rounding.
- `tests/host/proc/proc_test.c` `test_priority` runs call 104 through `proc_syscall` on the production `thread.c`/`process.c`/`security.c`. It covers:
  - argument errors, ESRCH, and the EACCES raise refusal for an ordinary user, with no change made;
  - every unprivileged step compared against `proc_priority_kind`/`proc_priority_win32`, plus the rounding;
  - exact nice values;
  - the administrator raise up to TIME_CRITICAL and back;
  - PRIO_PROCESS on all threads, and inheritance by later threads from their creator;
  - compositor class protection;
  - spawn inheritance: positive values inherited, negative values not;
  - cross-process rules: another user, the same user, SYSTEM, PID 1, a foreign thread ID;
  - Win32 caller and target (EPERM).

  On the old kernel every call returns ENOSYS.
- `tests/host/test_thread_priority.py` covers the SDK wrappers, compiled with the real overlay headers and a scripted call-104 model, and the public ABI: the call number, the THREAD_PRIORITY values, the documented table equal to the kernel's, and that the Win32 paths use the shared class.
- ABI oracle rows for every new `abi.h` constant (`tests/host/abi_layout_test.c`); policy census row for call 104 (`tests/host/security/policy_census.py`); `tests/host/test_boot_modes.py` syscall enum tail.
- `tests/host/fs/kernel_compile.py` now also compiles `proc/priority.c`, `proc/thread.c` and `proc/win32/{system,process,service}.c` with the exact kernel CFLAGS, including the 4 KiB frame limit.

## 5. Changes to existing behaviour

- The W32_SVC_PRIORITY service call takes its class from the shared table. The idle class or the IDLE step is now P_IDLE, as SetThreadPriority already gave; before, it was P_NORMAL. No client uses this call today.
- `proc_priority_posix(0, 0, -20)` returns 15 (TIME_CRITICAL), not 13. It has no caller with a nonzero nice value.

## 6. Still to verify in QEMU or on hardware

- Through the SDK: the next `make build-full` rebuilds the SDK (`SDK_INPUTS` covers `sdk/` and `abi.h`). After that rebuild, `tests/host/test_sdk_smoke.py` compiles `sdk/libciuki/priority.c` against the installed headers.
- A native program that calls `pthread_setschedparam(worker, SCHED_OTHER, {-1})` beside a busy worker, in the focused window, while the pointer is moved. With the existing verbose CPU records, look for the following:
  - `[cpu] task=<worker>#N class=2 base=8`: the focused process's below-normal worker at 6 + 2;
  - `class=3 base=1` for IDLE;
  - the desktop thread at `class=1 base=9`, still above the worker;
  - the desktop's `interactive_pm` and `[desktop] interact kind=drag` records showing no frame gaps over 16 ms while the worker is busy.
- A Win32 program's SetThreadPriority records (`[cpu] ... class=… base=…`) are unchanged from the previous image for the same program.
