# fx-hlperf2 validation: Half-Life kernel time, level transitions, swap growth

Directive: `docs/directives/fx-hlperf2.md`. Implemented on 2026-12-20 in `wt/hlperf2`
(base `be06ecaf1`). Host evidence only. The trial-machine records to check are listed at
the end.

## Evidence (T23 boot 197, as quoted in the directive)

- During play, each window of about 3.5 s has 4000-8500 system calls, kernel_ms 400-566
  and user_ms 180-210 (IRQ0 samples at 1000 Hz, `arch/pic_pit.c`).
- 41.4 % of the user samples fall on one ntdll address, the int 0x80 return of the
  system-call stub.
- `[3d] vm` shows runtime=546-580 allocations per window with alloc_kib equal to the
  count. Matching that, `[3d] ops` has 546-580 calls each of `3.0` (W32_VM_ALLOC) and
  `4.0` (W32_VM_FREE), beside 764 waits (`257.0`) and 3168 `265.4` (W32_FILE seek).

## 1. Where the kernel time comes from

### Waits made a page-allocator pair each

`kernel32 wait()`, used by WaitForSingleObject(Ex), WaitForMultipleObjects(Ex) and
SignalObjectAndWait, took its handle array from `k32_alloc`. `k32_alloc` is the services
page allocator (`sdk/win32/services/ciuki.c` map/release): one W32_VM_ALLOC
(MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN at no address), one W32_VM_FREE (MEM_RELEASE), and a
demand-zero fault when the first handle is written. These are exactly the `runtime`
class flags of `[3d] vm`. The DirectSound/WinMM mixer worker (`audio/runtime.c`
mixer_thread) calls `WaitForSingleObject(changed, wait)` on every pass.

ntdll `NtWaitForSingleObject` and USER32 `MsgWaitForMultipleObjectsEx` already kept the
array on the stack. On Windows each of these waits is one kernel call:
- [WaitForSingleObject](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject)
- [WaitForMultipleObjects](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitformultipleobjects),
  at most MAXIMUM_WAIT_OBJECTS (64) handles

Windows heaps also keep freed pages committed below a threshold rather than returning
each page (RTL_HEAP_PARAMETERS
[DeCommitFreeBlockThreshold](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/ns-ntifs-rtl_heap_parameters),
default one page; DeCommitTotalFreeThreshold 64 KiB).

Fix (`sdk/win32/kernel32/core.c`): the array (at most 64 entries, 256 bytes) is on the
caller's stack in `wait()` and in `SignalObjectAndWait`.
[Sleep(0)](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep)
gives up the rest of the time slice and returns, so a non-alertable `SleepEx(0)` is now
the yield alone, not a yield followed by a zero-timeout wait
([SleepEx](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepex)
documents the same zero case).

Kernel calls per operation, `tests/host/win32/hlperf2_wait_test.c`, 1000 passes each,
production `core.c` at base `be06ecaf1` against the fixed version:

| Operation | Base calls (VM pair, faults) | Fixed calls | Windows |
| --- | --- | --- | --- |
| mixer pass, WaitForSingleObject | 3 (1+1, 1) | 1 | 1 |
| WaitForSingleObjectEx, signalled | 3 (1+1, 1) | 1 | 1 |
| WaitForMultipleObjects, 3 handles | 3 (1+1, 1) | 1 | 1 |
| WaitForMultipleObjectsEx, 64 handles | 3 (1+1, 1) | 1 | 1 |
| SignalObjectAndWait | 3 (1+1, 1) | 1 | 1 |
| Sleep(0) | 2 | 1 | 1 |
| Sleep(2) | 1 | 1 | 1 |
| SleepEx(0, TRUE) | 3 | 3 | 1 |

`SleepEx(0, TRUE)` stays at 3 calls: yield, APC registration, wait. The per-wait W32_APC
registration cannot be cached in kernel32, because ntdll registers its own dispatcher
for the same process (`apc_dispatcher` is per process).

### File calls already match Windows

SetFilePointer, ReadFile and GetFileSize are one W32_FILE call each, as on Windows, where
[SetFilePointer](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfilepointer)
is a kernel call too. The seeks without reads come from the C runtime and the game's
file layer: a size or EOF check is ftell/fseek/ftell/fseek. MSVCRT shrinks the buffer of
a seeked read-only stream to `_SMALL_BUFSIZ` (512), as `tests/host/fs/q3load_paths.c`
records. The fx-q3load cached path serves these calls under one namespace hold.

Host costs per call, `tests/host/fs/q3load.py --timing`, this host:

| Call | Complete path | Cached path |
| --- | --- | --- |
| SetFilePointer | 1.24 µs, 3 namespace holds, 9 scopes | 0.89 µs, 1 hold, 5 scopes |
| ReadFile(512) | 2.71 µs, 4 holds, 39 scopes | 1.62 µs, 1 hold, 12 scopes |
| ReadFile(4096) | 2.58 µs, 4 holds, 31 scopes | (not cached; complete path) |

No file-call change is justified. The 4096-byte read is cheaper per byte on the complete
path, as the comment at `W32_CACHED_READ` in `proc/win32/files.c` says.

### The ntdll samples are the system calls' IF-clear exit

The int 0x80 gate is an interrupt gate (`arch/desc.c`, type 0xEE), so IF is clear from
the int 0x80 until the `sti` in `arch/trap.c`. The exit path does `cli`, then
`schedule()` if a reschedule is pending, then `user_return`, then IRET. A timer tick
that arrives while IF is clear is delivered after the instruction that sets IF again;
`docs/validation/fx-q3load.md` records the same effect for kernel sections.
- In the exit path, that instruction is the IRET, so the tick's frame holds the user
  return address.
- Interrupt gates clear IF and IRET restores EFLAGS: Intel 64 and IA-32 SDM Vol. 3A,
  chapter 6, "Interrupt and Exception Handling"
  (<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>).

The 41.4 % of user samples at the ntdll int 0x80 return are therefore kernel time: the
exits of system calls, including `schedule()` when a call made another thread ready or
yielded. On boot 197 that is about 75-87 of the 180-210 user samples per window, so the
kernel share of the game's CPU is about 82-84 %, not the 70 % or so that kernel_ms shows.

## 5. Per-operation CPU record

`[3d] ops` counts wall milliseconds, which is 0 for every call under 1 ms. A new bounded
record gives the CPU of each operation:

```
[3d] ops-cpu pid=P calls=N cpu_us=T tail_us=X tail_max_us=Y other_us=O top=op.action:count/us/max_us,...
[3d] ops-cpu pid=P more=op.action:count/us/max_us,...
```

- **Body.** `cpustat.c cpu_trap_enter` stamps the thread's CPU clock (`cpu_path_clock`
  value: no interrupt, no time switched out) at the int 0x80 entry. At the call's
  record point, `cpu_call_end()` returns the body's cycles and opens the tail.
- **Tail.** `cpu_user_return` gives the tail (record point to return to user mode,
  mostly the IF-clear exit) to the game's window. `tail_us` is therefore the time that
  the sampler credits to the ntdll return.
- **Table.** 16 slots weighted by cycles. A newcomer replaces the slot with the fewest
  cycles, and those cycles go to `other_us`. The 10 largest are printed.
- **Size bound.** The head is about 100 bytes, followed by at most 139 bytes of entries.
  `klog_periodic` keeps 254 bytes per record (`core/output.c` `log_line`), so the
  entries that do not fit go to one `more` record.
- `struct task` gains `syscall_cpu` and `syscall_tail`. `abi.h`, the public SDK headers
  and `lease_perf_syscall`'s signature are unchanged, so old-revision fixtures still
  build.

## 3. Level transitions

The `[win32] file-load ... at=close` record is the interval's read/seek totals,
published when the handle closes. `CloseHandle` issues no barrier, so the ~100 ms per
.HL file is the read and seek calls themselves.

The host model cannot replay the transition: the game's call trace is private and was
not copied. The wait fix also applies during transitions, where the mixer keeps running.
The rest is measured per operation by `[3d] ops-cpu` on the next trial.

A 0-fps gap during changelevel is inherent to the GoldSrc engine, which shows the
loading plaque and renders no frames while it loads. What is not inherent can only be
judged against a reference timing of the same transition on Windows 98 on the same
machine.

## 4. Swap-file growth

The Windows 98 Resource Kit gives no initial size and no growth step. It says the swap
file is dynamic and grows or shrinks with the operations performed and the free disk
space, that Minimum and Maximum can be set under Virtual Memory, and that ample free
space is the best way to keep it fast:
- ch. 26, "Optimizing the Swap File" (`wrkc26_3.htm`)
- ch. 28, "Windows 98 Swap File" (`wrkc28_8.htm`)

The 16 MiB extent (`PAGER_EXTENT_BYTES`) is a CiukiOS choice.

Cost of one extent (`tests/host/fs/test_pagergrow.c`): 3 device flushes, 37 write
requests and 13.0 ms of device time.

| Condition | Time per extent |
| --- | --- |
| Counts only | 73.0 ms |
| Model range, host processor ratio | 54.5-176.6 ms |
| Every flush behind 200 ms of game I/O | 652.1 ms |
| Before fx-pagergrow (f0-49: 256 flushes) | 539 ms |

The 652.1 ms case matches the trial's 506-960 ms per growth during the Half-Life load.
The cost is per growth, and comes from the barrier queued behind the game's own writes.
Ahead growth starts when headroom falls below max(32 MiB, commit limit / 10)
(`core/pager.c low_water`), so a load that commits 128 MiB grows eight times.

Not implemented; this needs a decision. One option is several extents per transaction
with one barrier, for example sized to the deficit. The other is a larger minimum or
initial size.

## Records to check on the next trial

- `[3d] ops` and `[3d] vm` during play: `3.0`/`4.0` and `runtime` near 0.
- `[3d] calls syscalls=` up to about 1100 fewer per window (the VM pairs).
- `[3d] ops-cpu`: `cpu_us` and `tail_us` per window against `kernel_ms`. `tail_us`
  should cover the time behind the ntdll int 0x80 return samples, and the top entries
  name the operations that hold the remaining kernel time.

## fx-hostred (2026-12-23): the H0 kernel-loader model and stack handle arrays

`win32.test_kernel_loader` `test_kernel32_wrappers_on_kernel_model` failed at
`kernel32_runtime.c:200` (`WaitForSingleObject(event, 0) == 258`, error 998) since 49b263bdc.
The x86-64 harness runs the fixture on its own stack above 4 GiB, so `K32_PTR` truncates the
address of `wait()`'s stack array and the model kernel's `copy_from_user` refuses it. The fixture
passed on 658c955e5 (fx-hostfix2), which predates this lane. The product is right: on the i686
target the array is user memory.

The harness now does what `hlperf2_wait_test.c` does, with one extra step.

- The fixture runs on a `MAP_32BIT` stack on the same thread, so the TEB and the other
  thread-locals stay the same (`tests/host/win32/low_stack.c`).
- Each model call switches back to a stack above 4 GiB, as a trap moves to the kernel stack. The
  host `copy_user` (`tests/host/proc/proc_test.c:178`) treats any address at or below 4 GiB as a
  user address.
- The bridge copies the wait's handle array from the low stack into the transport page after the
  record (`kernel_loader_bridge.c`).
- ASan's fake stack is off for this one command (`detect_stack_use_after_return=0`, as in
  `test_kernel32.py`'s hlperf2 test), because it would move the array above 4 GiB again.
