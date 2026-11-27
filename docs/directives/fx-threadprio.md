# fx-threadprio — native thread priorities (POSIX) so background workers never compete with the cursor

fx-tgpolish found that native CiukiOS programs cannot lower a worker thread's priority: all threads of the foreground
program run at the same priority as the desktop compositor (which draws the cursor), so decode/network workers make the
cursor lag on a single CPU. Win32 programs have SetThreadPriority (check what it maps to in the kernel). Windows 98 model
(owner requirement: Win98/ME-class scheduling, docs/directives/f0-42 and the scheduler contract): thread priority levels
idle/lowest/below normal/normal/above normal/highest/time-critical relative to the process class; the foreground boost and
input boost of the desktop/compositor stay.
Required: implement pthread_setschedparam/pthread_getschedparam, sched_get_priority_min/max, setpriority/getpriority
(PRIO_PROCESS / per-thread via the CiukiOS thread id), and nice(), mapped onto the kernel's existing priority classes the
same way the Win32 SetThreadPriority mapping does (one mapping table shared), with the security rules (a normal user may
lower, raising above normal needs privilege as on Windows/Unix). Expose them in the SDK libc headers and docs
(docs/developer-api.md regenerated with scripts/gen_api_reference.py). Scheduler host tests: a below-normal busy worker never
delays the compositor/input thread beyond the input-boost bound; Win32 SetThreadPriority keeps its behaviour.
Run kernel_compile.py with the kernel flags. No QEMU, no image builds, no commits. Report: build/codex/fx-threadprio-report.md.
