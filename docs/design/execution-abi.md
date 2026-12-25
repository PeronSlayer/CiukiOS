# Execution and ABI contract

Contract 3 of 7 required by decision D11. Author: Claude (lead). Reviewer:
Codex. Status: approved after the Claude–Codex cross-review, 2026-10-09.

## Decision

Ciuki VMM is built with pinned clang, ld.lld and NASM as a freestanding i386
ELF executable linked at `0xC0100000`. Native programs are static ELF32
executables with no interpreter. Ring-3 code enters the kernel only through
the DPL 3 interrupt gate `0x80` with arguments in registers. The kernel is
uniprocessor, non-preemptible in F0–F1 (it runs with interrupts enabled and
yields only at defined points), schedules threads preemptively by effective
priority with round-robin inside a priority, keeps x87 out of the kernel,
and switches user FPU state lazily through `#NM`. Every process resource
has one owner and a defined teardown order.

## Sources

- Clang, [Users Manual: freestanding builds](https://clang.llvm.org/docs/UsersManual.html):
  a freestanding build may still emit calls to `memcpy`, `memmove`, `memset`
  and `memcmp`, which the environment must provide.
- LLD, [ELF linker scripts](https://lld.llvm.org/ELF/linker_script.html).
- [System V ABI, Intel386 supplement](https://www.sco.com/developers/devspecs/abi386-4.pdf):
  cdecl calling convention, preserved registers `EBX ESI EDI EBP`, ELF32
  relocation and program-header rules.
- [ELF specification](https://refspecs.linuxfoundation.org/elf/elf.pdf): `ET_EXEC`,
  `PT_LOAD`, `PT_INTERP`, `PT_GNU_STACK`.
- Intel, [64 and IA-32 Architectures SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  Vol. 3A chapters "Task Management" (TSS, stack switch on privilege change),
  "Interrupt and Exception Handling" (gates, DPL checks, error codes, `CR2`)
  and "System Architecture Overview" (`CR0.WP`, `CR0.TS`, `CR0.NE`); Vol. 1
  "Programming with the x87 FPU" and the `FXSAVE`/`FXRSTOR` instruction
  reference for lazy FPU switching.
- Linux i386 `int 0x80` convention (`eax` number, `ebx ecx edx esi edi ebp`
  arguments), documented in
  [syscall(2)](https://man7.org/linux/man-pages/man2/syscall.2.html), used
  here only as a familiar register convention, not as an ABI promise.
- Repository facts: the existing CPL3 gate (`src/native/native_entry.asm`,
  `src/vm/session_native_process.inc`) already runs a process with a private
  page directory, `NPROC_MAX_SLOTS 4`, and fixed code/data/stack addresses;
  it is a reference, not reused code (`foundations-transition.md`).

## Toolchain (mandatory from F0)

| Item | Rule |
| --- | --- |
| Compiler | `clang --target=i686-unknown-elf`, version recorded by the build; the build fails if the major version differs from `config/toolchain.json` |
| Linker | `ld.lld -m elf_i386` with a linker script; never `--image-base` alone |
| Assembler | NASM `-f elf32` for kernel objects, `-f bin` for MBR and loader |
| Kernel flags | `-ffreestanding -fno-pic -fno-pie -fno-builtin -nostdlib -mno-sse -mno-sse2 -mno-mmx -mno-80387 -mno-red-zone -fno-omit-frame-pointer -fno-strict-aliasing -std=c17 -O2 -Wall -Wextra -Werror` |
| User flags | as kernel, but x87 allowed (`-mno-80387` dropped) and SSE only after F2 adds `FXSR` checks |
| CPU baseline | i686 (Pentium Pro instruction set: `CMOV` allowed); `-march=pentiumpro` |
| Stack | 4-byte aligned at calls (`-mstack-alignment=4`); kernel entry stubs keep it aligned |
| Stack protector | `-fstack-protector-strong` in the kernel from F1 with a boot-time random guard; off in F0 |
| Runtime helpers | 64-bit division and shifts (`__udivdi3`, `__umoddi3`, `__divdi3`, `__moddi3`, `__ashldi3`, `__lshrdi3`) implemented and unit-tested in `src/kernel/lib/`; the link MUST fail on any other undefined symbol |
| String routines | `memcpy`, `memmove`, `memset`, `memcmp`, `strlen` in `src/kernel/lib/`, with host unit tests |
| Output | `VMM.ELF` (physical load address `0x00100000`, virtual `0xC0100000`), plus a symbol map for crash decoding |

The kernel linker script defines `.text`, `.rodata`, `.data`, `.bss` with
4 KiB-aligned boundaries, `AT()` load addresses equal to virtual minus
`0xC0000000`, symbols for each section's start and end, and discards
`.eh_frame` and `.comment`.

## Privilege model and descriptors

- GDT: null, kernel code (DPL 0), kernel data (DPL 0), user code (DPL 3),
  user data (DPL 3), one TSS, and LDT/V86 entries reserved for
  `dos-dpmi-contract.md`. All code and data segments are flat 0–4 GiB;
  protection is by paging.
- One TSS; `ESP0` is updated on every switch to the incoming thread's kernel
  stack. The I/O permission bitmap is empty (all ports denied to ring 3)
  except where `device-firmware-ownership.md` grants a V86 VM a port.
- IDT: exception vectors `0x00–0x1F` (interrupt gates, DPL 0, except `#BP` at
  DPL 3), PIC vectors `0x20–0x2F`, syscall vector `0x80` as an **interrupt
  gate** with DPL 3; the handler re-enables interrupts only after the
  complete kernel frame is saved. `CR0`: `PE`, `PG`, `WP`, `NE` set, `EM`
  clear, `TS` managed by the FPU policy; `CR4`: `PSE`/`PGE` only as allowed
  in `boot-memory.md`, `OSFXSR` only when CPUID reports FXSR, `VME`/`PVI`
  clear (`dos-dpmi-contract.md`).
  Double fault uses a task gate to a dedicated TSS and stack so a kernel
  stack overflow still reaches the crash screen.
- Kernel stacks: 32 KiB per thread (16 KiB until 2026-10-11, raised after the
  optical probe path double-faulted on QEMU) plus an unmapped guard page below, in the `F0000000`
  region (`boot-memory.md`), superseding F0's 8 KiB bound for f2-20. The T23 sweep
  `44444444` (boot 33, image `cb33aec3…`, commit `f7286ca`) exhausted that bound after
  `inherit-cloexec` (ESP 8204 bytes below the top, faulting CR2 access at depth 8208).
  The capture reports 523260 KiB usable RAM, 3276 free DMA pages and 126816 free NORMAL
  pages; the pre-change build/map at `6c6dfc471aa1` places `c01139a0` inside `fat_next`
  (an operand, so the historical instruction needs the matching historical ELF). The
  next source operation is the legacy share test, with the identifiable chain
  `probe_f2_fd_table` (inlined `kernel_cases`) → `vfs_open` → `resolve` → `fat_lookup` →
  `fat_next` → directory/cache/device I/O; the first five compiler stack-usage entries
  alone total 7104 bytes before directory reads, callers and interrupts. Before
  enlargement, the production fd cases, FAT executable snapshot/load, inherited-fd spawn
  and durable cases measured 8208 touched bytes on a diagnostic host stack; a guarded
  8192-byte host stack faulted with and without a simulated IRQ (host x86-64 is not T23
  evidence). Choose four mapped pages rather than two for every thread, because native
  threads also run spawn/VFS syscalls: cost +2 physical pages (8 KiB) per live task, +2
  virtual pages per slot, no new page tables in the preallocated kernel region, same
  guard and dedicated double-fault TSS. Preserve the 4096-byte single-frame guard and
  stricter 1024-byte app/supervisor guard. [Intel SDM Vol. 3A
  §6.12.1](https://www.sra.uni-hannover.de/Lehre/SS22/V_BSB/doc/intel_manual_vol3.pdf)
  confirms same-CPL IRQ entry uses the current stack; [FreeRTOS's upstream
  fill/scan](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/tasks.c) informs the
  bounded, on-demand byte watermark: fill before the first frame, skip the reserved
  canary, report full size if it is damaged. This measures touched bytes, can
  underestimate untouched reservations/pattern collisions, and adds O(stack size)
  creation/scan work without scheduler/IRQ instrumentation; fd-table DATA and completed
  sweep SWEEP records carry task, size and high_water. Host regression reserves the
  68-byte IA-32 entry frame plus 512 handler bytes at every storage callback and keeps
  overflow negative controls; the guarded 16 KiB run passes with 8208 touched bytes,
  8176 bytes of headroom and 230 simulated interrupts; QEMU and T23 requalification
  remain the lead's acceptance gate.

## Decision for F2: a POSIX-compatible native API (2026-10-09)

The owner decided ([dev diary 2026-10-09-10](../../dev_diary/2026-10-09-10-scope-retrogaming-posix-rete.md))
that native programs use a POSIX subset through a ported C library instead
of a bespoke API. Reason: SDL, lwIP, Mesa, the open-source game engines and
Wine (the planned Win32 personality, LGPL-2.1-or-later) are written against
POSIX. A documented POSIX subset should reduce the porting work; it does
not remove platform backends, and Wine will additionally need host
services (signals with machine context, fine-grained `mmap`) and a CiukiOS
backend of its own. F2 does not guarantee Wine compatibility. The kernel
keeps its own system-call numbers (this contract); the library translates.
Before F2 code this contract MUST:

- select the libc (newlib, whose porting model is a board-support layer,
  or musl, which is Linux-oriented and needs more adaptation) and the set
  of supported interfaces;
- specify `errno` values, fundamental types, descriptor inheritance,
  process creation (`spawn`-style creation is the baseline; `fork` is
  marked supported or excluded explicitly), `exec`, `exit`, `wait`;
- specify threads (1:1 with kernel threads), TLS and pthreads, and any
  futex-like wait/wake primitive as a separate CiukiOS extension (futex is
  a Linux interface, not POSIX);
- specify signal masks, delivery context and return, including
  `SIGSEGV`/`SIGFPE`/`SIGILL` with the fault context;
- specify memory mapping semantics (`mmap`, `munmap`, `mprotect`, `brk`),
  blocking and interruption of system calls;
- specify files and directories (`open`, `read`, `write`, `lseek` with
  64-bit offsets, `stat`, `readdir`, `mkdir`, `rename`, `unlink`, `dup`,
  `fcntl`), time (`clock_gettime`, `nanosleep`), and path mapping between
  drive letters and POSIX paths;
- state what is excluded (users and Unix permissions, terminals); sockets
  arrive with F6.

Static ELF32 stays the initial executable format; dynamic loading is a
later decision. The F2 gate: an identified upstream application builds
against the CiukiOS SDK and passes named runtime tests. The F0 calls below
stay as the probe interface; the POSIX table extends the same numbering
space.

## Address space of a native process

| Range | Use |
| --- | --- |
| `00000000–003FFFFF` | unmapped (null-pointer and low-address faults) |
| `00400000–` | ELF `PT_LOAD` segments |
| above segments | heap, grown by `mem_map`; never above `BFBFFFFF` |
| `BFC00000–BFFFFFFF` | main thread stack (default 1 MiB committed on demand, guard page below) |

The kernel half is shared and supervisor-only. A process cannot map pages in
the kernel half or at page 0.

## Native executable format

- ELF32, `ET_EXEC`, `EM_386`, no `PT_INTERP`, no dynamic section; `PT_LOAD`
  segments page-aligned, inside `00400000–BFBFFFFF`, not overlapping;
  writable and executable at the same time is rejected; `PT_GNU_STACK` must
  not request an executable stack.
- Entry: `ESP` points to `argc`, `argv`, `envp` as in the SysV i386 process
  start-up; `EAX..EDI` zero; `EFLAGS.IF = 1`; FPU in its reset state.
- PE32 is not accepted by the native loader; it is a later compatibility
  personality (decision D4).

## System calls

- Entry: `int 0x80`. `EAX` = call number; arguments in `EBX, ECX, EDX, ESI,
  EDI, EBP`; result in `EAX`. Values in `[-4095, -1]` are errors
  (`-CIUKI_E*`); everything else is success. All other registers are
  preserved except `EFLAGS` arithmetic flags.
- Numbers are stable once published; a removed call returns `-CIUKI_ENOSYS`.
- User pointers are checked against the process's user range and copied with
  `copy_from_user`/`copy_to_user`, which use an exception-fixup table: a fault
  inside them returns `-CIUKI_EFAULT` instead of crashing the kernel. The
  complete buffer (start, length, wrap-around, user range, and for output
  buffers writability) is validated before any externally visible side
  effect.
- No call blocks with interrupts disabled. Long operations are interruptible
  by process termination.

F0 calls are frozen now (numbers, registers, errors):

| No. | Call | Arguments | Result / errors |
| --- | --- | --- | --- |
| 0 | `exit` | `EBX` exit code | does not return |
| 1 | `yield` | — | `0` |
| 2 | `debug_write` | `EBX` buffer, `ECX` length ≤ 240 | bytes written; `-EFAULT`, `-EINVAL` |
| 3 | `probe_report` | `EBX` record buffer, `ECX` length ≤ 240 | `0`; `-EFAULT`, `-EINVAL` (record grammar in `f0-acceptance.md`) |
| 4 | `sleep_ms` | `EBX` milliseconds ≤ 60,000 | `0`; `-EINVAL` |
| 5 | `probe_query` | `EBX` output buffer, `ECX` capacity ≤ 4,096 | bytes written into the user buffer (task id, tick count, probe parameters); `-EFAULT`, `-EINVAL`, `-ENOSPC` |

Error values: `EFAULT` = 14, `EINVAL` = 22, `ENOSPC` = 28, `ENOSYS` = 38
(returned negated). `probe_query` writes, packed little-endian,
`task_id: u32`, `ticks: u64`, `request_len: u32`, then `request_len` ASCII
selector bytes; insufficient capacity returns `-ENOSPC` without writing.
Other numbers return `-ENOSYS`. `probe_query` is the output-buffer path used
by the `syslife` probe for unwritable-destination tests.

| Phase | Further calls |
| --- | --- |
| F2 | `spawn`, `wait`, `mem_map`, `mem_unmap`, `open`, `read`, `write`, `seek64`, `close`, `stat`, `readdir`, `time`, `handle_close`, event queue for input, shared-memory objects, display/compositor channel |

The F2 list is indicative; each call is specified with its errors before it
is implemented, in an update to this contract.

## Threads and scheduling

Research closure for f0-45 (2026-10-19): the original Microsoft SDK
[Priority Inversion](https://techshelps.github.io/Win32Api%20Documentation/html/o9bn.3.htm)
describes Windows 95 dependency-owner boosting, distinct from the NT heuristic.
The original DDK [Deadlocks](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31A7.HTM)
distinguishes the ring-0 scheduler/time slicer from Kernel32's ring-3 waits.
[Pietrek, thread priorities pp. 138–142](https://manualzz.com/doc/46388115/microsoft-windows-system-programming-secrets-manual)
describes 32 levels, foreground/background normal bases 9/7, high 13 and
temporary I/O boosts for Windows 95. The
[Oney 1996 scan](https://archive.org/details/systemsprogrammi00oney) remains
access-restricted; the accessible Win95 DDK topics and searches for the 98
time-slicer topics do not establish exact Windows 98 input/starvation/decay
constants. R2's boost amounts, expiry, budgets and quantum are **CiukiOS
policy**, not claimed Windows 98 constants. The implementation replaces the
repository's four queues, 1000 ms starvation guard and absolute DOS 8/10
allowance, while retaining public priority encodings and R3 audio policy.

- A process has one or more threads (F0 probes: one each). Kernel threads
  exist for deferred device work.
- Thirty-two internal levels, highest first; FIFO round-robin within a
  level. The stable class encodings remain device=0, interactive=1,
  normal=2, idle=3; privileged high=4 is kernel-only. Their default levels
  are 24, 9, 7, 0 and 13. Native foreground promotion adds two to ordinary
  configured base (default 7 → 9); since fx-fgproc (below) it covers every
  thread of the focused thread's process. Effective priority is the maximum of
  base, input boost, I/O boost, starvation promotion and inherited priority.
  Every change explicitly reinserts READY tasks without resetting ready age.
  Ordinary quantum stays 10 ms; existing DOS/audio-sensitive quanta stay
  2 ms. Input delivery to the focused endpoint's owner adds two (cap 15)
  for 20 ms, refreshing rather than stacking. Focus loss clears it.
  Valid device completion wakes add one (cap 15) for ten running PIT ticks;
  polling, false completion predicates and already-ready tasks earn nothing.
  Class/foreground changes recompute active boosts from the new base.
- A DOS window keeps the VM's configured ordinary base (normally 7), even
  when its native client is focused at 9. WAIT_PRESENT retains dependency
  donation. Actual input accepted by the bound VM forwards a focused
  client's +2/20 ms grant to that VM explicitly; focus messages alone do
  not grant it. The grant expires and is withdrawn on DOS/native focus
  loss, teardown and fullscreen transitions. Repeated forwarded input shares
  the existing bounded DOS preference, preserving desktop progress after
  that preference is exhausted. Fullscreen transitions restore the binding's
  base before releasing the held VM, including hotkey and watchdog paths.
- Ring-3 timer preemption also honours a newly ready higher-priority task.
  Measurement counters preserve timer-caused transitions between measured
  users when an intervening device dispatch services the wake; intermediate
  kernel dispatches are not counted, and exact-target parking is retained.
  Ring 0 remains voluntarily scheduled: `kpreempt_point()` honours a pending
  reschedule only with IF set and no automatic-preemption hold. It closes the
  measured kernel stretch even when no switch is needed. Kernel loops target
  one point per 1 ms (5 ms limit), including each 64 KiB of ELF copying and
  each sixteen newly zeroed pages. A point is never inserted in an IRQ.
- F3-41 window presentation targets a stricter 4 ms stretch limit: a VGA
  source/destination row is one conversion/copy unit, with at most four rows
  between points; compositor submission yields after each staged tile
  (at most 4096 bytes), with its framebuffer
  mutex and drawing claim released. Retained surfaces/grants survive that
  point; cancellation, live display and mapping generation are rechecked.
  VGA scanout reads live planes between row groups, retaining only derived
  row addresses/geometry, palette and the previous scanout bytes used by
  exact comparison. Window tearing is acceptable: guest stores across a
  point may appear in this sample or the next. New dirt/change counters
  remain pending and changed rows are re-sampled next time. No complete
  plane snapshot or per-point timing is added; the host replay times whole
  samples separately from the production scheduler/cpustat stretch replay.
  VM creation reserves its commitment before clearing its unpublished slot
  in 4096-byte chunks, then yields after each initialized guest page.
- At a safe point a focused DOS VM with a PIC-pending virtual IRQ0 or SB16
  IRQ requests dispatch ahead of
  presentation work of the same priority. Device work still wins; the
  focus budget is neither extended nor renewed by IRQs. It now counts
  eight of ten **non-device-service running ticks**, instead of eight of
  ten elapsed ticks. After exhausting it, peers run for the remaining two
  ordinary ticks. Input boosts, donated owners, privileged high work and
  overdue normal dispatches take precedence over DOS preference. Masked/in-service
  IRQs, blocked/stopping VMs and unrelated input IRQs add no preference.
  Guest IF/STI shadows do not suppress this scheduling hint: running the
  guest lets it reach its next delivery boundary. The existing virtual IF,
  shadow and IRQ-acknowledgement rules remain in the monitor.
  This preserves the desktop's reserved share under continuous IRQ load.
  Source comparison and host/physical evidence limits are recorded in
  [F3-41 validation](../validation/f3-41-bounded-presentation.md).
- Device-priority service uses at most four running ticks in a rolling
  ten-tick history across **all** device workers. CPU-cycle charges at
  IRQ/switch boundaries also debit ten rolling 1 ms buckets, so short turns
  between PIT ticks cannot escape accounting. The PIT history remains a
  conservative additional guard; neither budget is renewed by a yield.
  At exhaustion, device work
  is reinserted at ordinary level, retaining its configured device class;
  neither yielding nor blocking renews aggregate credit. Credit returns as
  charged ticks leave the history. The audio worker annotates its existing
  absolute wake deadline; due service runs even beyond budget and increments
  `audio_urgent`. Such overload is reported, not treated as admitted load.
  A device/starvation turn is at most 2 ms. IRQ-off/unsafe kernel holds still
  defer switching; R1 bounds require qualified safe points.
- The supervisor gives only the desktop's initial UI thread interactive
  priority, before publication. Further native threads retain normal priority
  unless the program lowers or (with administrator rights) raises them through
  the POSIX priority calls, which map onto the Win32 thread priority steps
  (fx-threadprio, call 104); those calls never change the compositor's class.
- Interrupt handlers do the minimum (acknowledge, capture state) and defer
  the rest to a `device` thread. Handlers never call the scheduler directly
  except to mark a thread runnable.
- Interrupt-disabled sections are bounded; the budget is set in
  `device-firmware-ownership.md` and measured by an F0 probe.

### fx-fgproc amendment — the foreground boost belongs to the process (2026-11-07)

Supersedes the per-thread reading of "native foreground promotion" above.
Sources: Microsoft's
[Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
says that when a `NORMAL_PRIORITY_CLASS` process is brought to the
foreground "the scheduler boosts the priority class of the process
associated with the foreground window", returning it when the process
leaves the foreground; the input boost, by contrast, goes to "the thread
that owns the window". [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities)
makes the priority class a process property from which every thread's
base priority is derived, and Pietrek (cited above) gives the Windows 95
normal-class bases as 9 foreground / 7 background — class bases, hence
per process. The Windows 98 Resource Kit (`build/rskt`, chapter 25
"Application Support") describes preemptive scheduling of Win32 threads
but gives no scheduler constants; it does not contradict this.

Evidence: on img27c (`docs/validation/fx-acc26.md`, img27c section) the
focused NetSurf UI thread ran at 9 while its own save worker stayed at 7;
the worker ran only on the 100 ms anti-starvation step and its disk
requests donated 7 to `storage-io`, so each request waited for that step
too (404 ms barriers).

Decision (**CiukiOS policy** for the levels, Win32 semantics for the
scope):

- Every live thread of the process that owns the focused thread
  (`task_focus`) gets the foreground base: a normal-class thread's base or
  configured level plus two (7 → 9), as the focused thread did before.
  Threads created while their process is in the foreground start there.
- Focus changes move the boost for the whole old and new process inside one
  interrupt-disabled section, requeueing ready threads at their new level.
  Focus moving between threads of one process changes no base.
- Unchanged: the input boost (+2/20 ms) still goes only to the focused
  thread, and forwarded input still only to the bound VM; the I/O boost;
  starvation promotion; inheritance/donation (a foreground worker's I/O
  request now donates 9 to `storage-io` through the existing
  `KSYNC_DEPEND_IO` dependency); device, audio and producer classes;
  idle-class and interactive-class threads; the DOS VM foreground policy
  (the VM worker is a kernel task with no process, so it keeps its base 7
  in a window and the fx-dossched/fullscreen levels); background processes.
- Kernel tasks have no process and never receive the foreground base.

Host evidence (`tests/host/scheduler_priorities_test.c`,
`foreground_process_test`, production scheduler and sync.c): with the
focused UI thread spinning, the worker's first dispatch moves from 100 ms
(19 starvation dispatches, 20 ms of work not finished in 2 s) to 10 ms (work
done in 40 ms, no starvation dispatch); a 4 ms `storage-io` request from
the worker moves from 404 ms (inherits 7) to 14 ms (inherits 9,
`[sched] inherit ... level=9 reason=io`); a background process's thread
still waits the 100 ms step.

### fx-duke3dperf round 3 amendment — the foreground DOS VM's minimum time slice (2026-11-29)

Supersedes, for a focused full-screen or exclusive-foreground DOS VM only,
the 2-tick re-pick of a playing full-screen VM and the rule that input
boosts, overdue normal dispatches and the desktop share take precedence over
DOS preference at every dispatch decision.

- Windows model: SYSTEM.INI `[386Enh] MinTimeSlice`, default 20, "the
  minimum amount of time (in milliseconds) a virtual machine is allowed to run
  before other virtual machines can take over" (KB Q83436, Windows 3.1
  Resource Kit); `Set_Time_Slice_Granularity` sets "the minimum amount of time
  the time-slice scheduler will allocate to a VM"; the focus VM runs with its
  foreground priority (`Set_Execution_Focus`); the time slicer's
  `Cur_Run_VM_Boost` is below every device boost (`Low_Pri_Device_Boost`,
  `High_Pri_Device_Boost`, `Critical_Section_Boost`, `Time_Critical_Boost`,
  which VPICD uses to simulate hardware interrupts) (Windows 3.0 DDK, Virtual
  Device Adaptation Guide ch. 24-25, pcjs.org). The Windows 98 Resource Kit
  (ch. 25, 28) gives no numeric values.
- `task.h` `SCHED_FG_MIN_SLICE` (20 ticks of 1 ms) and `SCHED_FG_BACKGROUND`
  (2 ticks). While the foreground VM is ready and its slice is open, `rq_pop`
  takes only device service: urgent deadlines and service-level donation, the
  VM's own SB IRQ edge, the device band (level 16 and above) and the VM's
  presenter. Input/I/O/frame boosts at levels 10-15, the 100 ms starvation
  dispatch and the desktop share wait for the background turn that follows
  the slice. That turn lasts at most 2 ticks, and the VM ends it early when
  nothing else is ready. Device work runs before the boosted tasks in that turn.
- A VM that blocks gives its slice up. When it wakes, a new slice opens if it
  slept at least 2 ticks, otherwise the old slice continues. A ready
  foreground VM behind ordinary work gets the CPU back at the next tick.
- The foreground share rate keeps 50 per mille. Its bank is one slice plus
  its turn (1.1 ms instead of 1 ms), so the share stays 5 %.
- Records: `group=vm_perf_preempt` (preemptions of the full-screen VM by the
  scheduler's pick reason, `sched_pick_reason`; slice counters,
  `sched_fg_snapshot`) and `group=vm_perf_preempt_by` (the four tasks that
  preempted it most). Evidence: `docs/validation/fx-duke3dperf.md` Round 3.

### F0-46 interrupt and timer implementation

Research checked 2026-10-19 before implementation: Microsoft DDK
[Virtual Devices (P08)](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S22EB.HTM)
places hardware interrupt callbacks behind VPICD;
[VxD thread events (P11)](https://techshelps.github.io/MSDN/TECHART/html/msdn_chicvxd.htm)
ties events to thread lifecycle;
[Q169592 (P15)](https://helparchive.huntertur.net/document/37467)
explicitly identifies timeout creation and cancellation as asynchronous;
[timeGetTime (P16)](https://techshelps.github.io/MSDN/MULTIMED/devdoc/live/pdref/mmfunc_2q3p.htm)
requires difference arithmetic across wrap and describes 1 ms precision on
Windows 95. None specifies CiukiOS's 100 us/1 ms/2 ms limits or proves a
callback latency. Those limits follow R1/R3, not historical timer precision.

Repository comparison: the old PIT callback scanned every task, the work
ring admitted duplicate notifications, and critical-section violations used
raw elapsed time with a 250 us threshold. The implementation uses intrusive
ordered deadline entries, bounded expiry transfer and thread dispatch, and
separate raw/software/firmware/unclassified evidence. Owner destruction must
cancel both armed and pending entries before freeing storage; callbacks must
validate the captured generation. PIT divisor 1193, calibration, scheduler
priority policy and audio period/lead policy remain the existing contracts.

`ktimer` is embedded in its owner and linked into an AVL-ordered deadline
queue and an intrusive due FIFO. Arm/cancel cost O(log timers); a PIT turn
transfers at most two due entries and executes no owner callback. An idle
tick only tests the earliest deadline, independently of the task population.
Thread work completes one timer per turn, then asks for its next turn (the
request is the timer latch since Amendment 2 below). Cancellation removes
both armed and due entries; cancellation during execution returns false and
requires retaining storage until completion. Callbacks cannot block/yield.
The generation address stays live through that fence; validation precedes
the callback, and a revision protects callback rearm from old completion.
Task generations are allocated without reuse, and exit/reap cancel embedded
wake/input/ready timers. Timed native sleep and wait-word publication use the
same explicit queue state, including deadline zero. Ready-queue back links
keep timer-driven promotion/reinsert independent of queue length without
changing priority values or dispatch policy.

The 64-entry device work ring coalesces identical callback/argument pairs,
retains a saturating notification count, and reserves a later turn for a
notification received during execution. Every callback return yields. Turn
and total callback CPU costs are recorded separately (1 ms/2 ms limits),
using the existing task runtime clock to exclude other tasks and IRQ CPU
time. Device IRQ notifications capture only queue state; the worker checks
one waiter per continuation, with unlink cancellation of its cursor. These
notification queues have permanent driver storage. Ring exhaustion remains
counted. The timer service does not take a ring slot (Amendment 2 below); a
wait notification whose ring entry is refused retains its retry through the
queue's own timer, and the input hand-offs are latches (fx-w32wake rounds 2
and 3). Native i8042 decoding and the virtual DOS audio
clock/shared Win32 clock publication execute in thread context. Hardware
audio cursor/inhibit operations retain their existing immediate safety role.

Critical-section violations charge all elapsed work except the existing
adjacent-TSC 2000–2300 us no-work SMI heuristic. Raw maxima, charged maxima,
firmware maxima/counts, unattributed overruns, owner and site remain separate;
unknown gaps remain fully charged. The software limit is 100 us, with the
existing 50 us NIC limit retained. The PIT still counts delivered edges and
does not synthesize lost PIC ticks. Queue pause tests advance the supplied
absolute deadline clock; they do not establish wall-clock accuracy through
lost hardware ticks or qualify firmware service latency.

F0-46 Amendment 1 research (2026-10-19): Creative's
[Sound Blaster Hardware Programming Guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
chapter 3, describes continuous auto-init DMA and block-size interrupts;
the upstream [DOSBox Staging SB implementation](https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/main/src/hardware/audio/soundblaster.cpp)
also separates DMA service from interrupt acknowledgement. Comparison with
`sb_advance`, `sb_boundary` and `sb_ack` confirms that the existing nominal
unit timestamps, DMA phase and asserted-line merging must survive a worker
return. The failing 18,425 us tiny-block catch-up is therefore split into
preallocated continuations, each advancing at most 24 DSP timeline frames
(0.5 ms virtual time). Absolute audio time still receives the entire elapsed
interval; the existing 64 ms DSP catch-up allowance and one-second backlog
drop remain. PIT advancement retains its 64-tick cap. A work-ring argument
holds the immutable, nonreused VM generation, checked before accessing the
slot; stopped or reused slots reject stale work. Notifications coalesce with
the ring's saturating count, each continuation requeues and returns,
and failed enqueue is retried by the next tick without losing elapsed time.
The generic worker measures each returned callback's CPU service separately
and yields between continuations. Physical qualification remains separate.

F0-46 Amendment 2 (fx-irqchain, 2026-11-27; design
`docs/design/irq-continuations.md`, evidence `docs/validation/fx-irqchain.md`):
the timer service's request is a latch of the device work queue
(`core/sync.c` `timer_latch`, `ciuki/work.h` `kwork_latch_raise`), no longer a
ring entry. Before, `ktimer_tick` called `kwork_queue(timer_work, 0)` and
ignored the result: with 64 other entries in the ring the request was
refused, counted as lost and repeated only by the next tick, so every due
timer (sleeps, wait deadlines, the `kwait_wake_irq` fallback) waited for the
first tick that found a free slot. Now:

- `ktimer_tick` raises the latch whenever the due FIFO is not empty. The
  raise takes no ring slot, counts no loss and cannot be refused; raises
  while the bit is set fold into it.
- The worker serves the first due timer at its next turn, before the ring's
  entries (only a ring entry that waited through a latch's turn goes first).
- `timer_work` is unchanged: one timer a turn, then `ktimer_tick(now)`, which
  transfers the next due entries (at most `KTIMER_IRQ_BATCH`) and raises the
  latch again, a new turn. With the ring busy its turns alternate with ring
  entries, so n due timers complete within n latch turns and at most n ring
  callbacks, with no further tick.
- A full ring therefore neither loses nor delays the timer service. A wait
  notification refused by the ring (`kwait_wake_irq`) is armed for the
  current tick and served after the next tick's transfer; its following
  waiters are served by the service's own continuation, one a turn.
- The `rearm_refused` record of a shut-down timer (fx-kmod KM10.4) is handed
  over by a latch as well (`timer_refused_latch`): a timer is recorded once,
  so a refused ring entry could leave the record unwritten.

Linux runs expired timers from `TIMER_SOFTIRQ`, raised with a pending bit
(`kernel/time/timer.c` v6.12 `run_local_timers`: `raise_softirq
(TIMER_SOFTIRQ)`; `kernel/softirq.c` `__raise_softirq_irqoff`:
`or_softirq_pending(1UL << nr)`). Host tests: `tests/host/kernel_sync_test.c`
`test_timer_ring_full` and `tests/host/timer_audio_load_test.c`
`pit_full_ring` (1000 due timers behind a full 64-entry ring).

F0-46 Amendment 3 (fx-irqchain round 2, 2026-11-28; lead decisions 3 and 4,
`docs/design/irq-continuations.md` section 9). It supersedes the fourth item
of Amendment 2 ("served after the next tick's transfer"):

- A wait notification refused by the ring (`kwait_wake_irq`, and the
  continuation of a notification chain in `wait_irq_work`: one helper,
  `core/sync.c` `wait_irq_request`) arms the queue's notification timer for
  the current tick, as before, and raises the timer service's latch itself.
  The interrupt does no timer-tree work beyond its own `ktimer_arm`: the
  transfer to the due FIFO stays in the service.
- `timer_work`, when its turn finds the due FIFO empty, first transfers
  expired timers (at most `KTIMER_IRQ_BATCH`) and then serves one, so the
  turn asked for by that raise serves the notification. It is still one
  callback a turn, followed by `ktimer_tick(now)`.
- A wait whose ring entry is refused is therefore served at the worker's
  next turn (after at most one ring entry that was owed its turn), with no
  dependence on the next 1 ms tick; the following waiters of the queue are
  served one a turn by the service's continuation, as before.
- The `[cpu] deferred` record prints the two fold counts apart:
  `coalesced=` is again the ring's count alone (requests that found their
  entry pending) and the new `latch_folds=` is the latches' (raises that
  found the bit set). The per-millisecond reading of the trial analyses
  (`docs/validation/fx-9-vm-clock-task.md`) is their sum, since the timer
  service's per-tick request moved from the first to the second.

Host test: `tests/host/kernel_sync_test.c` `test_timer_ring_full` (two
waiters woken in three worker turns with the ring full and `g_ticks`
unchanged; the interrupt transfers no timer).

Amendment fx-9 (2026-10-23, `docs/validation/fx-9-vm-clock-task.md`): the
VM clock no longer rides the shared `device-work` ring. On the T23 (trial
423b803a) another device task exhausting the shared device budget demoted
the worker below the focused VM; the DSP timeline then trailed the VM clock
up to the one-second backlog and every SB16 IRQ and acknowledgement carried
that age. The PIT top half (`sched_tick` -> `dosvm_tick`) now only samples
which task it interrupted while an SB16 entry is pending (the cadence
record's `descheduled`/`if_clear`/`parked` milliseconds) and wakes the
audio-class `vm-clock` task in O(1) with an immediate service deadline
(`vm/dosvm_clock.c`). That task runs every due VM to its tick allowance in
the same `DOSVM_AUDIO_TURN` steps, with a preemption point between turns
instead of a worker return, at most `DOSVM_CLOCK_TURNS` per VM per tick;
its CPU is charged to its own audio-class budget and other tasks'
consumption never demotes it (Win95 DDK: VPICD simulates hardware
interrupts with `Time_Critical_Boost`). The generation pin, the 64 ms
allowance, the one-second backlog drop and the 64-tick PIT cap are
unchanged.

Amendment fx-16 (2026-10-23, `docs/validation/fx-16-doom-stutter-crackle.md`):

- **Suspended VMs keep no device time.** A VM parked at its full-screen
  checkpoint (`fullscreen_parked`: the switch, or a background full-screen VM
  its settings suspend) advances neither its PIT nor its SB16/OPL timeline;
  the clock turn discards the parked milliseconds (`dosvm.parked_ms`).
  Win95 DDK `VPICD_Set_Int_Request`: no interrupt is simulated into a VM that
  "is suspended, or not able to run". Before, the DSP replayed the unrefilled
  auto-init buffer for the whole switch (trial: `parked=808`, ack age 809 ms)
  and the PIT edges of the switch merged away.
- **IRQ0 reinjection, paced.** An 8259A latches one request per line, so a
  PIT edge that finds IRQ0 still requested, or a second edge of one late
  clock turn, was lost. The edge is now owed (at most
  `DOSVM_PIT_OWED_MAX` = 4) and re-raised at a later clock turn when IRQ0 is
  neither requested nor in service and half a timer period has passed since
  the last IRQ0, as Linux KVM's i8254 keeps pending ticks in its default
  reinject mode (`arch/x86/kvm/i8254.c`). The pacing keeps a handler slower
  than its own timer from being re-entered back to back. A new edge still
  raises at once; a masked IRQ0 latches as before and owes nothing; a
  control word to channel 0 clears the debt; edges beyond the cap are
  counted (`lost_edges`). DOSBox needs none of this: its PIT events are
  placed in emulated time (`hardware/timer.cpp`, `PIT0_Event`).

### fx-16 amendment to F3-44: proven CLI sites and the Windows 95 pattern

- **Proof cache.** A CLI whose PUSHF[; POP r] adjacency was proven by the
  forward decode keeps that proof per site (`dpmi_cli_site`, 32 per VM,
  cleared at client entry and exit) with the 16 bytes before the CLI; every
  reuse compares those bytes and still requires the live image (stack top
  or register) to equal the flags image before setting TF.
- **Windows 95 rule.** When no forward decode reaches the CLI (no seed, a
  seed after it, or a path through a stack switch), the code immediately
  before it must be `[66] 9C` or `[66] 9C [66] 5r` with matching operand
  sizes, plus the same image check. This is the rule Windows 95 used for DOS
  extender games: "inspects the code before the cli for the pushf pattern or
  a known variant. It also checks that the value on top of the stack matches
  the VM's current flags" (R. Chen, The Old New Thing, 2016-04-11). A decode
  that does reach the CLI and finds other instructions is a disproof (the
  f3-08 immediate-operand cases); pattern sites stay provisional and are
  decoded again whenever a boundary before them is known.
- **No recovery steps for an armed image.** Pending-IRQ recovery does not
  single-step towards a restore while an armed image is in flight; that
  image's TF trap reports the restore one instruction after its POPF/IRET.
  The 2 ms time bound and the unarmed 4096-step budget are unchanged.

Evidence: DOOM/DMX's timer service at 01df:00244264 (`push ebx; push edx;
pushfd; pop eax; cli`) is reached through `sti; ... lss esp` and missed the
proof 1,134 times in the host DOOM replay, leaving virtual IF clear after
DMX's POPFD for the rest of the timer handler (where recovery is excluded),
so the SB16 IRQ DMX had re-enabled waited for the handler's return.
- Starvation guard: at 100 ms READY age, an ordinary thread receives one
  bounded dispatch at 15, without changing class. Actual device deadlines
  retain precedence; overdue dispatches precede nonurgent device work.
  The promotion expires on the first running tick or voluntary redispatch.
  `[cpu]` windows include granted/expired input, I/O and starvation counters,
  wakeups, budget exhaustion and urgent audio exceptions; per-task list
  records show class/base/effective/input/I/O/inherited levels and expiry.
- Mutex waiters donate their highest effective priority transitively through
  owned mutex queues. Unlock, ready/timeout, cancellation and owner death
  withdraw the edge and recompute all affected owners. Device queues have no
  owner and never donate. A cycle produces a protected `[sched]
  donation_cycle` record and its closing edge does not donate; the actual
  wait still follows its condition/deadline. `kmutex_lock_until` provides
  a finite timeout. Ordered acquisition remains mandatory outside detected
  cycles. **fx-5 (2026-10-23):** the order key is (level, address).
  Ordinary mutexes have level 0 and keep the address rule. Mutexes of one
  module that nest are members of one struct declared in acquisition order:
  C fixes member addresses in declaration order
  ([N1570](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)
  6.7.2.1p15). The compiler and the linker place separate statics, so a
  nesting across objects never rests on their addresses. Its outer class
  takes `KMUTEX_LEVEL_OUTER` instead, for example the audio service/control
  pair around the DMA register lock and the ThinkPad EC lock. The T23 trial of
  image `9a60215f` panicked when two statics, audio control (`c06a89b0`) and
  service (`c06adb20`), nested service→control. A violation record names both
  locks, as Linux lockdep's report names the lock being acquired and the lock
  already held, each with its acquisition site
  ([lockdep design](https://docs.kernel.org/locking/lockdep-design.html)):
  `mutex: lock order want=CLASS/ADDRESS@SITE held=CLASS/ADDRESS@SITE task=NAME`.
  CLASS is the `kmutex_init_named`/`kmutex_init_level` name. An unnamed
  mutex prints `init@ADDRESS` of its `kmutex_init` caller, as lockdep keys a
  class by its `mutex_init` site
  ([mutex.h](https://github.com/torvalds/linux/blob/v6.12/include/linux/mutex.h)).
  The address is resolved with `build/f0/VMM.map`. Recursion, unlock-order,
  non-owner and cyclic-timeout panics use the same record.
  **Lead decision 2026-10-23 (fx-5 follow-up): an order report is not a
  panic in a normal boot.** Every image placed objects anew, so a nesting
  that rested on link addresses made each build a lottery. The T23 trial
  lost that lottery.
  - **Normal boot.** A want/held report is logged once per (want class,
    held class) pair as `[kernel] lock_order want=… held=… task=…
    pairs=N action=continue`. A table of 16 pairs bounds this, and
    `dropped` counts later new pairs. Every report increments `violations`,
    published in the cpustat window as `[kernel] lock_order violations=N
    pairs=P dropped=D`. The acquisition then continues.
  - **Where it stays fatal.** The report remains the `mutex: lock order`
    panic when the boot carries a test request (`CBI_F_TEST_REQUEST`, the
    fw_cfg selector), so QEMU suites still catch it. It also remains fatal
    in hosted host harnesses (`ksync_order_fatal`, default
    `__STDC_HOSTED__`).
  - **What stays fatal everywhere:** recursive acquisition, unlock order,
    unlock by a non-owner and the cyclic-wait timeout.
  - **Rationale.** Linux lockdep is a debug facility
    ([lockdep design](https://docs.kernel.org/locking/lockdep-design.html),
    `CONFIG_PROVE_LOCKING`): production kernels do not panic on its order
    reports. A real deadlock here still ends in the cyclic-timeout panic,
    or in the timed API's failure.
  - **Cross-object inventory.** A static scan of every kmutex acquisition
    site found three cross-object nestings that rested only on addresses:
    display lease → fbdev presenter; lwIP `net.control` → network settings
    lock; `net.control` → netif mutex. Their outer classes now carry
    `KMUTEX_LEVEL_OUTER`, beside the audio pair. `tests/host/test_lock_levels.py`
    fails if a listed pair loses its level (report:
    `build/codex/fx-5-report.md`, Follow-up). The void lock API waits without donation for its 1000 ms
  safety interval, then panics on a persistent cycle instead of deadlocking
  indefinitely; callers needing recovery use the timed API. Owner death retires kmutex ownership
  and wakes waiters before the owner's stack is freed. FIFO filesystem
  ticket locks retain their serving order and donate to the current holder.

Internal API translation (f0-45, `proc/priority.c`; **CiukiOS policy**):

| API value | Internal base level |
| --- | --- |
| POSIX SCHED_OTHER=0, sched_priority=0, nice=0 | 7 |
| POSIX nice −20..19 | Explicit monotonic table from 13 down to 1; roughly three nice values per internal level |
| Other POSIX policy/nonzero sched_priority | Rejected; no public realtime elevation |
| Win32 IDLE_PRIORITY_CLASS=0x40 | 4 (distinct from kernel idle 0) |
| Win32 NORMAL_PRIORITY_CLASS=0x20 | 7 background / 9 foreground |
| Win32 HIGH_PRIORITY_CLASS=0x80 | 13, kernel-authorized only |
| Win32 relative −2, −1, 0, +1, +2 | Add to class base, clamp 1..15 |
| Win32 THREAD_PRIORITY_IDLE=−15 / TIME_CRITICAL=15 | 1 / 15, subject to authorization |
| Win32 REALTIME_PRIORITY_CLASS=0x100 | Rejected/reserved |

These translations preserve the API encodings. Native/Win32 initial threads
use the normal translation. They do not add public priority setters or grant
elevation authority; existing unsupported APIs remain unsupported. Channel
send adds delivery hints (FOCUS=2, UNFOCUS=4, INPUT=8), accepted only from an
owned input grant. The desktop derives them from its existing focus/input
messages. Only a successfully enqueued message applies a hint. Receiver IDs
and generations identify the actual endpoint thread. Focus loss returns
focus to the compositor. Successful owned-grant input reads boost the
compositor only when it owns focus (including shell/internal windows after
client teardown); failed sends, empty reads and resynchronization events
grant nothing. The kernel does not parse
the desktop message protocol. Task Manager's process record layout remains
unchanged; full scheduling state is available in the kernel task list and
per-task `[cpu]` records.

### Bounded output and CPU evidence (f0-21)

The [latency research](research/kernel-latency-2026-10-14.md) is the design
input. The implementation was compared with Linux's official
[console callback contract](https://docs.kernel.org/driver-api/tty/console.html)
(thread output versus emergency atomic output),
[RT throttling policy](https://docs.kernel.org/scheduler/sched-rt-group.html),
[bounded softirq processing](https://github.com/torvalds/linux/blob/v6.12/kernel/softirq.c),
and [mutex rules](https://docs.kernel.org/locking/mutex-design.html).
Ciuki uses these mechanisms as references; no upstream code is copied.

`serial_write` always copies a whole record into a bounded 64 KiB RAM queue,
including before scheduler start and during audio playback. It performs no UART
read, drain, sleep or yield. Overflow drops the whole incoming record and
increments a cumulative counter; the consumer inserts one `[serial] dropped=N`
notice when the backlog empties. This directive's nonblocking/drop requirement
supersedes the research proposal for lossless task-context back-pressure.
The device-priority `log-writer` sends at most 64 verified FIFO bursts per wake,
stops at the first busy THRE, and sleeps 1 ms. The timer retains its bounded
single-burst sender. Only explicit `serial_panic` enables synchronous draining,
including subsequent panic records. Disk capture remains independent.

Ordinary console writes append history and mark it dirty. The normal-priority
console task paints at most once per 100 ms. Pixel rendering holds presenter
claims with IF restored, releases the claim before each preemption point, and
checks display ownership/mapping again after yielding. A scroll moves existing
scanlines in bounded chunks and rasterizes only new rows and the partial line.
Panic output remains immediate; explicit operator/evidence overlays remain
synchronous. No normal console drawing occurs while the desktop owns the grant.

The device-priority cpustat task emits the research section 5 records every
2000 ms in verbose/test boots, and on a threshold in normal boots. Normal
boots admit at most one full dump per 60 seconds. A complete `[desktop] stall`
diagnostic submitted to the console stream requests a report using the same
budget; only an admitted request wakes the reporter (`fx-acc-serialcap`).
Sampling and counter resets continue between published windows. Repeated
donation-cycle warnings share a one-second limit across the two kwait paths;
every cyclic edge is still refused. Dispatch/IRQ boundaries charge calibrated TSC cycles (PIT ticks
before calibration); IRQ time is separated from task shares. Timer samples
separate kernel and user/VM86 execution. The class shares total 1000 permille
(rounding belongs to normal); reaping preserves class totals and reports
`exited_pm`. Native task names derive from the process basename. Top five entries use
eight-character names plus the full task ID (record delimiters in names become underscores);
`kpm` is a timer-sampled kernel share, not cycle-exact mode accounting. Records
retain the maximum stretch, its sampled EIP, reschedule latency, timing evidence
and active-CPU path totals. IRQ-off/timer-gap counters and work maximum retain
the existing timing/work subsystem's cumulative scope. Queue drops are
cumulative. All formatting/output happens on the cpustat task, never the IRQ.

Sleeping mutexes and filesystem mutexes count automatic-preemption holds per
task. Generic points defer under those holds; the existing audited `fs_service`
blocking/yield path remains responsible for progress under filesystem locks.
Graphics hardware waits have a separate audited boundary, `fbdev_hw_wait_point`
(fx-kstall): with the presenter as the calling task's only hold, retain its
mutex and drawing/generation/lease claims, lift just that hold around
`kpreempt_point`, then restore it. Another display user blocks on the mutex;
no partial mode or cache transfer is published. Nested holds and IF-clear
sections remain excluded. Checked Savage DDX/owner accesses bound polling
slices, including loops without delays. Runtime fence/final-idle waits spin
briefly then sleep one tick through the existing claimed-job callback. See
`docs/validation/fx-kstall.md`. Stretch records retain the active `udelay`
caller's return address alongside EIP, including the peak across quiet windows.
The UHCI schedule dump releases only its transfer mutex between records,
retaining the per-controller general-transfer reservation. Address-map zeroing
publishes a non-readable provisional extent before yielding: overlapping
mutations are busy and first-fit skips it. Protection changes reserve their
whole boundary extents with an internal pin across backing allocation; existing
readable pages remain readable. Failure removes provisional state/backing. Provisional thread IDs are hidden from
join/detach lookup, and thread creation rechecks process state before publication
when stack allocation has yielded.
New heap pages are already zero, so brk only clears the previously exposed tail.

Each USB controller gets its own host worker and keeps its own reservation.
Workers sleep to the next 250 ms root-scan deadline. The independent HID worker
retains 1 ms completion service: the endpoint's 8 ms hardware interval does not
justify adding up to 8 ms of software delivery delay, and the directive requires
1 ms service during another controller's bind. This intentionally resolves the
research C10 suggestion in favour of its existing measured HID cadence.
Storage-writer deadline changes and bind-log flush changes belong to f1-63 and
f1-62 respectively (`mount.c` and `usb_storage.c` are outside f0-21). Audio refill
and the firmware idle worker already use condition/deadline waits; diagnostic
self-test/backlog waits keep their existing bounds. Lazy CR3 (research C11)
remains conditional on measurements and is outside this directive.

Host evidence lives in the serial UART model, scheduler/console latency replays,
process allocation/ELF and desktop tests, and USB worker/register replays. These
do not establish the T23's 1/5/10 ms timing gates; QEMU and hardware qualification
remain with the lead.

## Locking (uniprocessor)

- `irq_lock` (save `EFLAGS`, `cli` / restore) protects data shared with
  interrupt handlers. Held only for short, non-blocking sections.
- `mutex` (sleeping) protects data shared between threads; never taken in an
  interrupt handler; ordering documented per subsystem, with a debug build
  that checks the order.
- No lock is held across a return to user mode or across a BIOS call.

## FPU policy

- Kernel arithmetic is integer-only: C code is compiled without x87, MMX or
  SSE (flags above). A T1 audit scans the executable kernel ranges for
  x87/MMX/SSE opcodes, with explicit exceptions only for the FPU
  state-management routines (`FNSAVE`/`FRSTOR`/`FXSAVE`/`FXRSTOR`/`FNINIT`/
  `CLTS`); embedded probe payloads are audited separately because the FPU
  probe uses x87 at ring 3.
- User and VM FPU state: lazy switching. On a context switch the kernel sets
  `CR0.TS`; the first FPU instruction raises `#NM`. The `#NM` handler clears
  `TS`, saves the previous owner's state (`FXSAVE` when CPUID reports `FXSR`,
  else `FNSAVE`) into that owner's resident, correctly aligned (16-byte for
  `FXSAVE`) buffer, then restores the new owner's state; on first use it
  restores a fully initialised state image (all x87 registers, and, once
  `CR4.OSFXSR` is enabled in a later phase, also `MXCSR` and the XMM
  registers) — `FNINIT` alone is insufficient. In F0 `OSFXSR` stays clear:
  SSE instructions raise `#UD` in ring 3, so no XMM state exists to
  preserve, and `FXSAVE` is used only for the x87 part of the image.
  When the owner is destroyed, ownership is dropped without saving.
  `CR0.MP = 1` and `CR0.NE = 1`. From F0, an unmasked x87 exception
  (`#MF`, or `#XM` with SSE) in ring 3 terminates only the faulting process
  like any other user fault; from F2 it is delivered to the faulting thread
  as a fault event that the program can handle.
- F0 criterion (`f0-acceptance.md`, probe `fpu`): two preempted probes with
  different x87 control and data state keep it through 1,000 switches and
  the destruction of one of them; a probe that faults in the FPU does not
  disturb the other.

## Faults and process teardown

- A fault in ring 3 (`#GP`, `#PF` outside a valid mapping, `#UD`, privileged
  instruction, unauthorized `in`/`out`) terminates that process with an exit
  code naming the vector; other processes continue (F0 criterion).
- A fault in ring 0 outside a fixup range is a kernel panic: the crash screen
  shows vector, error code, `EIP`, `CR2`, registers and a symbolized
  backtrace when the map is present, on screen and COM1, then halts. The
  panic path allocates nothing, takes no lock other than a re-entry guard,
  and performs no disk I/O.
- Teardown order on exit or kill: stop threads (no thread of the process can
  run again); cancel pending waits and timers; close handles (files, events,
  shared memory, device grants); release device ownership and DMA buffers;
  release FPU ownership; unmap user pages and free page tables; free the
  kernel stack after switching away from it; record the exit code; wake
  waiters. Each step is idempotent so a failed teardown can be retried.
- F0 criterion: 100 create/fault/exit cycles return the physical free count
  and kernel heap usage to their starting values.

## Acceptance tests

- T1: build from a clean clone with the pinned toolchain; the link fails on
  an undefined symbol; the opcode audit passes with only the listed FPU
  state-management exceptions; host unit tests for `src/kernel/lib/` pass.
- F0 probes (names in `f0-acceptance.md`): two ring-3 probes with identical
  virtual addresses and different backing pages; 10,000 preemptive switches
  between non-yielding probes; user access to kernel memory, `cli`, `hlt`,
  `in`/`out`, and an invalid syscall buffer each fault or fail locally; FPU
  isolation; 100 create/fault/exit cycles without leaks; kernel `#PF` and
  stack overflow reach the crash screen (destructive test, run last).

## Open questions

- Time-slice length and the `device` priority's share need measurement with
  audio in F4; 10 ms is a starting value.
- Whether SSE in native programs is worth enabling before F4 (FXSR is on the
  P-III; QEMU `pentium3` reports it). Needs a use case.
- Whether F2 needs kernel preemption at all, or only shorter kernel paths.

## Interfaces required from other contracts

- `boot-memory.md`: virtual regions for kernel stacks and the direct map.
- `device-firmware-ownership.md`: interrupt-disabled budget, I/O permission
  grants, deferred-work model for drivers.
- `dos-dpmi-contract.md`: GDT/LDT entries, V86 and DPMI client FPU state, VM
  threads and their priority.
- `f0-acceptance.md`: probe names and `probe_report` record format.

## User-security precedence (sec-contract)

The reconciled [kernel security contract](user-security-kernel.md) reserves
SYS_SECURITY=101 after NET_INFO=100, leaving F6's 92–95 gap untouched. Its
credentials/authorization supersede the old per-binary security grants when
implemented; existing native record prefixes and Win32 call 96 stay frozen.
The [account contract](user-security-contract.md) specifies provisioning and
session lifecycle. [Lead amendments 1–2 interface delta](user-security-contract.md#delta-for-sec-k01-and-sec-user-01)
extends the family to fourteen operations with explicit role-bound session launch,
secure-console handoff and service connections. Round 2 names formerly reserved
launch/console epoch fields without changing sizes; the credential/profile/args/link
layouts stay fixed. Cancellation is best effort before server admission; durable
mutation status and authorized profile information use account-service codecs.
This is a design reservation, not a header/runtime change.

## F2 extension: native ABI version 1

Author: Codex. Directive: f2-00. Revised after cross-review 2026-10-10;
lead approval pending. The text above is preserved verbatim. **[F2]** This
extension MUST be read with [posix-subset.md](posix-subset.md) and
[f2-acceptance.md](f2-acceptance.md). Its requirements MUST extend the frozen
F0 interface; they MUST NOT retroactively change F0 probe behavior. In
particular, the earlier statement that other numbers return ENOSYS describes
F0: F2 MUST additionally implement exactly calls 16–68 below. Numbers 6–15 and
unassigned numbers MUST return ENOSYS. The old indicative F2 names `mem_map`,
`mem_unmap`, `seek64`, `time` and `handle_close` MUST mean the finalized mmap,
munmap, lseek64, clock_gettime and close interfaces below, not extra calls.

**[F2]** Normative tables and record definitions in this extension MUST be
implemented exactly. `u8/u16/u32/u64` and `i32/i64` MUST denote fixed-width
little-endian integers. Every pointer MUST be a u32 user virtual address;
wire records MUST have four-byte alignment, explicit padding and the exact
sizes below. Output padding MUST be zero and input reserved fields MUST be
zero. ABI version 1 MUST use no host-compiler-dependent enums, bitfields,
`long` widths or pointers inside kernel-private objects.

### Types, constants and records

**[F2]** C MUST use ILP32: char 8 bits, short 16, int/long/pointer 32,
long long 64; plain char MUST be signed. `size_t/uintptr_t` MUST be u32;
`ssize_t/ptrdiff_t/pid_t` i32; `off_t/time_t/clock_t` i64; `ino_t` u64;
`mode_t/nlink_t/uid_t/gid_t/dev_t` u32; `blksize_t` i32; `blkcnt_t` i64;
`pthread_t` u32; `sigset_t` u64. Float/double MUST be IEEE binary32/binary64;
long double MUST be i386 x87 extended precision in a 12-byte, four-byte-aligned
object. The cdecl preserved registers and four-byte call alignment above MUST
apply to all static libraries. These are the original
[i386 SysV ABI](https://www.sco.com/developers/devspecs/abi386-4.pdf) conventions
with explicit CiukiOS 64-bit public offset/time types; they are not a modern
Linux i386 binary-layout claim.

**[F2]** Errno numbers MUST use Linux i386 numbering, independently of custom
syscall numbers and newlib's default headers. Kernel returns MUST be negative;
ordinary libc wrappers MUST return -1 (MAP_FAILED for mmap) and set the calling
thread's errno. Success MUST NOT clear errno. All error names used in this
contract MUST have these values:

```text
EPERM=1 ENOENT=2 ESRCH=3 EINTR=4 EIO=5 ENXIO=6 E2BIG=7 ENOEXEC=8
EBADF=9 ECHILD=10 EAGAIN=11 ENOMEM=12 EACCES=13 EFAULT=14 EBUSY=16
EEXIST=17 EXDEV=18 ENODEV=19 ENOTDIR=20 EISDIR=21 EINVAL=22 ENFILE=23
EMFILE=24 ENOTTY=25 ETXTBSY=26 EFBIG=27 ENOSPC=28 ESPIPE=29 EROFS=30
EPIPE=32 EDOM=33 ERANGE=34 EDEADLK=35 ENAMETOOLONG=36 ENOSYS=38
ENOTEMPTY=39 EOVERFLOW=75 EILSEQ=84 EMSGSIZE=90 EOPNOTSUPP=95
ETIMEDOUT=110 ECANCELED=125
EWOULDBLOCK=EAGAIN ENOTSUP=EOPNOTSUPP
```

The primary numbering sources are Linux's
[base error list](https://github.com/torvalds/linux/blob/v6.12/include/uapi/asm-generic/errno-base.h)
and [extended list](https://github.com/torvalds/linux/blob/v6.12/include/uapi/asm-generic/errno.h).
**[F2]** Headers MAY define the remaining Linux i386 errors for source tables;
syscalls MUST return only their closed error sets below. Invalid syscall
numbers MUST return ENOSYS before pointer validation.

**[F2]** The following constants MUST have these values. Recognized but
excluded mmap modes MUST return EOPNOTSUPP; unknown flag bits MUST return
EINVAL. Native permission bits MUST be informational, as defined in the subset.

```text
O_RDONLY=0 O_WRONLY=1 O_RDWR=2 O_ACCMODE=3
O_CREAT=0x40 O_EXCL=0x80 O_TRUNC=0x200 O_APPEND=0x400 O_NONBLOCK=0x800
O_DIRECTORY=0x10000 O_CLOEXEC=0x80000
F_DUPFD=0 F_GETFD=1 F_SETFD=2 F_GETFL=3 F_SETFL=4 F_DUPFD_CLOEXEC=1030
FD_CLOEXEC=1 SEEK_SET=0 SEEK_CUR=1 SEEK_END=2
S_IFMT=0170000 S_IFREG=0100000 S_IFDIR=0040000 S_IFCHR=0020000
PROT_NONE=0 PROT_READ=1 PROT_WRITE=2 PROT_EXEC=4
MAP_SHARED=1 MAP_PRIVATE=2 MAP_FIXED=0x10 MAP_ANONYMOUS=0x20
MAP_FAILED=0xffffffff
CLOCK_REALTIME=0 CLOCK_MONOTONIC=1 CLOCK_PROCESS_CPUTIME_ID=2
WNOHANG=1 CIUKI_SPAWN_NEW_GROUP=1 CIUKI_THREAD_DETACHED=1
_SC_PAGESIZE=1 _SC_OPEN_MAX=2 _SC_ARG_MAX=3 _SC_THREAD_KEYS_MAX=4
_SC_THREAD_STACK_MIN=5 CLOCKS_PER_SEC=1000000
SIG_BLOCK=0 SIG_UNBLOCK=1 SIG_SETMASK=2
SIG_DFL=0 SIG_IGN=1 SA_SIGINFO=4
SIGINT=2 SIGILL=4 SIGABRT=6 SIGBUS=7 SIGFPE=8 SIGKILL=9 SIGUSR1=10
SIGSEGV=11 SIGUSR2=12 SIGPIPE=13 SIGTERM=15 SIGCHLD=17
```

**[F2]** `O_EXCL` MUST require O_CREAT; O_TRUNC MUST require writable access;
O_DIRECTORY with creation/truncation or non-read-only access MUST fail EINVAL.
O_NONBLOCK MUST affect streams/channels/input, not turn regular disk I/O into
asynchronous I/O. F_SETFL MUST accept only O_APPEND and O_NONBLOCK, preserving
access mode; F_GETFL MUST return access mode and these status flags, without
open-only flags. As POSIX.1-2017 fcntl() and Linux F_SETFL(2const) require,
F_SETFL MUST ignore the access-mode bits and the open-only flags (O_CREAT,
O_EXCL, O_TRUNC, O_DIRECTORY, O_CLOEXEC) set in its argument, so that
`fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK)` works on every
description; any other bit fails EINVAL (fx-11, accepted by the lead
2026-10-23). F_SETFD MUST accept only FD_CLOEXEC. Other fcntl commands MUST
return EINVAL. Mode arguments MUST accept only octal 0777, ignore their access
meaning, and reject other bits with EINVAL.

**[F2]** These public structures MUST use the offsets and sizes shown:

| Record | Size | Fields in byte-offset order |
| --- | --- | --- |
| `timespec` | 16 | 0:i64 tv_sec, 8:i32 tv_nsec, 12:u32 reserved=0. tv_nsec MUST be 0–999999999. |
| `timeval` (library only) | 16 | 0:i64 tv_sec, 8:i32 tv_usec, 12:u32 reserved=0. |
| `stat` | 104 | 0:u32 st_dev, 4:u32 st_mode, 8:u64 st_ino, 16:u32 st_nlink, 20:u32 st_uid, 24:u32 st_gid, 28:u32 st_rdev, 32:i64 st_size, 40:i32 st_blksize, 44:u32 reserved, 48:i64 st_blocks, 56:timespec st_atim, 72:timespec st_mtim, 88:timespec st_ctim. |
| `dirent` | 792 | 0:u64 d_ino, 8:i64 d_off (next cookie), 16:u16 d_reclen=792, 18:u16 d_namlen (UTF-8 bytes), 20:u8 d_type, 21:u8 reserved[3], 24:char d_name[768], NUL-terminated and zero-filled. DT_DIR=4, DT_REG=8, DT_CHR=2, DT_UNKNOWN=0. |
| `ciuki_spawn_fd` | 8 | 0:i32 source, 4:i32 target; source=-1 means explicitly close target in child. |
| `ciuki_spawn_args` | 32 | 0:u32 size=32, 4:u32 path, 8:u32 argv, 12:u32 envp, 16:u32 fd_list, 20:u32 fd_count, 24:u32 flags, 28:u32 reserved=0. |
| `ciuki_thread_args` | 32 | 0:u32 size=32, 4:u32 entry, 8:u32 argument, 12:u32 return_trampoline, 16:u32 stack_bytes, 20:u32 flags, 24:u32 reserved[2]. |
| `ciuki_mmap_args` | 32 | 0:u32 size=32, 4:u32 hint, 8:u32 length, 12:u32 prot, 16:u32 flags, 20:i32 fd, 24:i64 offset. |
| `sigaction` | 24 | 0:u32 handler (one/three-argument union), 4:u32 flags, 8:u64 mask, 16:u32 restorer, 20:u32 reserved. Restorer MUST be the SDK's executable sigreturn trampoline when catching a signal. |
| `siginfo_t` | 32 | 0:i32 signo, 4:i32 code, 8:i32 error=0, 12:i32 sender_pid, 16:u32 fault_addr, 20:u32 vector, 24:u32 trap_error, 28:u32 reserved. |
| `utsname` | 336 | Five consecutive char[65]: sysname, nodename, release, version, machine; bytes 325–327 zero; 328:u32 abi_version=1; 332:u32 realtime_source (1=rtc, 0=build epoch). |

**[F2]** Stat MUST report st_dev as volume number (C=3, D=4, synthetic=0),
mount-lifetime stable node identities in st_ino, nlink=1 for named files and
directories, nlink=0 for open-unlinked files, uid/gid=0, rdev=0 except the
character devices, and 512-byte allocation units in st_blocks. Device numbers
are disjoint: null=1, console=2, audio=3, mixer=4, net=5, media=6,
/dev/com1..8=16..23, /dev/lpt1..8=24..31 and /dev/ata0..3=32..35 (staging
merge 2026-10-23: LPT moved from 32+slot, which overlapped the f9-02 ATA
nodes; compile-time assertions in posixpath.c guard the ranges). Regular modes MUST
be S_IFREG|0666 (0444 for FAT read-only); directories S_IFDIR|0777; streams
S_IFCHR|0666. St_blksize MUST be the cluster size for FAT and 4096 for synthetic
nodes. Directory/stream st_size MUST be zero. FAT timestamps MUST be interpreted
as UTC in this single-timezone subset; ctime MUST start as mtime on mount and
track in-memory metadata changes thereafter. Unavailable timestamps MUST be
zero. Subsecond precision MUST NOT be invented for on-disk timestamps.

### Register and validation rules

**[F2]** Calls MUST retain EAX=result and the six argument registers in the
frozen order. In the table, `B/C/D/S/I/P` MUST mean EBX/ECX/EDX/ESI/EDI/EBP;
`*` MUST mean a checked user pointer. Omitted registers MUST be ignored.
64-bit scalar inputs MUST use low then high u32 halves; signed values MUST
use two's-complement reconstruction. A 64-bit output MUST use a checked i64
pointer with EAX=0, never an EDX:EAX return that would break preserved EDX.
Successful addresses above 0x80000000 MUST be treated as unsigned pointers;
only 0xfffff001–0xffffffff MUST denote syscall errors.

**[F2]** The complete input/output ranges MUST be validated and held stable
against concurrent unmap/protection changes before side effects. Metadata,
paths, argv/envp, fd lists and descriptors MUST be copied into bounded kernel
storage once. User-modifiable fields MUST NOT be reread for authorization.
Output pages MUST remain pinned through completion; no lock protecting the
whole address space MUST remain held during device waits. A competing munmap
or mprotect of pinned pages MUST return EBUSY. Byte I/O contents MAY change
concurrently through another writable alias, but their address/range MUST remain
valid. Failed validation MUST produce zero external side effects. Partial
completed I/O MUST return its positive count rather than EINTR/EIO for the
uncompleted suffix. Backend failures after issuance MUST follow F1 quarantine.

**[F2]** Blocking classes MUST mean:

- `N`: no external wait, though normal scheduling/preemption still applies.
- `I`: interruptible wait; a caught signal eligible for delivery to the calling
  thread before progress MUST cause EINTR, subject to the issued-read drain
  rule below, then handler delivery before the interrupted code resumes.
- `D`: device/namespace operation; waits before commit MUST be interruptible
  by an eligible caught signal, except close and dup2, which MUST defer caught
  signals throughout and MUST NOT return EINTR. Once a mutation is committed
  or a command issued, the operation MUST finish or return its I/O failure,
  never ambiguous EINTR; process termination MUST cancel/quiesce safely.
- `X`: does not return to this invocation.

**[F2]** A caught signal MUST be eligible for delivery only if it is pending
for the calling thread (or selected for it from the process queue), unmasked,
has a catcher and the thread has no active handler. Merely pending catchers
MUST NOT interrupt a blocking call made inside a handler; such a call MUST
continue to completion, timeout or an independent error. Fatal default actions
MUST follow the separate rules in the signal section, without returning EINTR.

**[F2]** Command issuance MUST mean the first action that hands the request
to the backend for execution (the native command-register write or entry into
the serialized firmware operation). Queuing/reserving a request alone MUST NOT
count as issuance. A D-class commit MUST occur at its first namespace/data
mutation or command issuance, whichever comes first. For an I-class disk read
interrupted after issuance but before any byte is transferred to userspace,
the kernel MUST latch interruption, issue no further commands for that read,
retain its buffers/pins and drain the outstanding command under F1's original
deadline before handler entry. Data arriving during this drain MUST be discarded
for the interrupted read; its user buffer and description offset MUST remain
unchanged. A successful drain MUST yield EINTR; failure/timeout MUST yield EIO
and F1 quarantine. If bytes were already transferred, their positive count
MUST take precedence over EINTR/EIO. This adapts
[POSIX read interruption](https://pubs.opengroup.org/onlinepubs/9799919799/functions/read.html)
to the qualified F1 device lifecycle.

**[F2]** Before entering a pending handler, the kernel MUST store the completed
syscall result (success, partial count or error) in the interrupted context's
EAX and finish its output writes. Sigreturn MUST restore that result unless the
handler explicitly edits the permitted context; the syscall MUST NOT run again.

**[F2]** SA_RESTART MUST be excluded. Libc MUST NOT retry partial writes or
mutating operations automatically. It MUST perform the synchronization retries
required by posix-subset.md. A fatal signal action MUST interrupt all classes
safely; cleanup MUST wait for pinned issued I/O before freeing its memory. No
operation MUST block with interrupts disabled. Entry validation order MUST be structure/
flags, descriptor identity/type, copied paths/ranges, resource reservation, then
commit. Where several errors apply in the same stage their precedence is
unspecified; tests MUST arrange single-error cases.

### Complete syscall table

**[F2]** Each row's errors MUST be the complete allowed set, after expanding
`PATH` as `EFAULT, EINVAL, ENAMETOOLONG, EILSEQ, ENOENT, ENOTDIR, EIO, ENOMEM`.
PATH MUST apply to each path argument and represent lookup/copy errors only.
ENOMEM MUST include bounded scratch/metadata allocation failure. Error lists
MUST NOT imply that no side effects are possible after a D-class commit.
`none` MUST mean no returning error. Calls 0–5 MUST keep the earlier table
exactly; process exit MUST use call 0 and MUST NOT receive a duplicate number.

| No. | Call and register signature | Success / semantics | Block | Complete errors |
| --- | --- | --- | --- | --- |
| 16 | `spawn(B=args*)` | New PID; atomic preparation and inheritance below. | D | PATH, E2BIG, ENOEXEC, EACCES, EBADF, EPERM, EAGAIN, EMFILE, EINTR |
| 17 | `waitpid(B=pid,C=status*,D=options)` | Reaped PID; 0 for WNOHANG without an exited matching child. Optional status pointer. | I | EINVAL, EFAULT, ECHILD, EINTR |
| 18 | `getpid()` | Calling process PID. | N | none |
| 19 | `getppid()` | Parent PID, or 1 after adoption. | N | none |
| 20 | `thread_create(B=args*)` | New TID; same process, kernel-owned stack/TLS. | N | EFAULT, EINVAL, EAGAIN, ENOMEM |
| 21 | `thread_exit(B=value)` | End calling thread; save opaque u32 join value. Last live thread MUST terminate process with normal status 0. | X | none |
| 22 | `tls_set(B=base,C=bytes)` | 0; set calling thread's GS base to a writable 4096-byte TLS page. | N | EFAULT, EINVAL, EBUSY |
| 23 | `wait_word(B=word*,C=expected,D=deadline*,S=clock)` | 0 on wake, including spurious wake; optional absolute deadline. | I | EFAULT, EINVAL, EAGAIN, ETIMEDOUT, EINTR, ECANCELED |
| 24 | `wake_word(B=word*,C=count)` | Number woken, at most count; zero count allowed. | N | EFAULT, EINVAL |
| 25 | `mmap(B=args*)` | Base address of zero-filled private anonymous pages. | N | EFAULT, EINVAL, EOPNOTSUPP, EACCES, ENOMEM |
| 26 | `munmap(B=base,C=length)` | 0; unmap whole pages in mmap arena, including holes. | N | EINVAL, EBUSY, ENOMEM |
| 27 | `mprotect(B=base,C=length,D=prot)` | 0; atomic protection change on fully mapped pages. | N | EINVAL, EACCES, ENOMEM, EBUSY |
| 28 | `brk(B=end)` | Current break for end=0; new break on success. | N | EINVAL, ENOMEM, EBUSY |
| 29 | `open(B=path*,C=flags,D=mode)` | Lowest free fd; mode considered only with O_CREAT. | D | PATH, EACCES, EEXIST, EISDIR, EROFS, ENOSPC, EMFILE, ENFILE, EINTR |
| 30 | `read(B=fd,C=buffer*,D=bytes)` | Bytes read or 0 at EOF; at most 1 MiB. | I | EBADF, EFAULT, EINVAL, EISDIR, EIO, EAGAIN, EINTR, ENOMEM |
| 31 | `write(B=fd,C=buffer*,D=bytes)` | Bytes written; at most 1 MiB, atomic append placement. | D | EBADF, EFAULT, EINVAL, EISDIR, EIO, EAGAIN, EINTR, EFBIG, ENOSPC, EROFS, ENOMEM |
| 32 | `pread(B=fd,C=buffer*,D=bytes,S=off_lo,I=off_hi)` | Positioned read; description offset unchanged. | I | EBADF, EFAULT, EINVAL, EISDIR, EIO, ESPIPE, EINTR, ENOMEM |
| 33 | `pwrite(B=fd,C=buffer*,D=bytes,S=off_lo,I=off_hi)` | Positioned write; ignores append status, offset unchanged. | D | EBADF, EFAULT, EINVAL, EISDIR, EIO, ESPIPE, EINTR, EFBIG, ENOSPC, EROFS, ENOMEM |
| 34 | `lseek64(B=fd,C=off_lo,D=off_hi,S=whence,I=result*)` | 0 with resulting i64 offset; no file allocation. | N | EBADF, EFAULT, EINVAL, ESPIPE, EOVERFLOW |
| 35 | `close(B=fd)` | 0; only EBX is read, all other registers are ignored. Native transport teardown is deferred. fd released even on EIO; caught signals deferred throughout. | D | EBADF, EIO |
| 36 | `fstat(B=fd,C=stat*)` | 0; coherent regular/directory/stream metadata. | D | EBADF, EFAULT, EIO, ENOMEM, EINTR, EOPNOTSUPP |
| 37 | `stat(B=path*,C=stat*)` | 0; path lookup and same metadata layout. | D | PATH, EINTR |
| 38 | `getdents(B=fd,C=records*,D=bytes)` | Bytes of complete dirent records; 0 at end. | I | EBADF, EFAULT, EINVAL, ENOTDIR, EIO, ENOMEM, EINTR |
| 39 | `mkdir(B=path*,C=mode)` | 0; create one directory. | D | PATH, EACCES, EEXIST, EROFS, ENOSPC, EINTR |
| 40 | `rmdir(B=path*)` | 0; remove empty, unpinned directory. | D | PATH, EACCES, ENOTEMPTY, EBUSY, EROFS, EINTR |
| 41 | `rename(B=old*,C=new*)` | 0; replace/rename on same volume; identical-entry no-op before replacement/pinning checks, except case-only spelling update. | D | PATH, EACCES, EXDEV, EISDIR (file over directory), ENOTDIR (directory over file), EINVAL (directory into own descendant), ENOTEMPTY, EBUSY, EROFS, ENOSPC, EINTR |
| 42 | `unlink(B=path*)` | 0; remove regular-file name, defer chain release if open. | D | PATH, EACCES, EISDIR, EBUSY, EROFS, EINTR |
| 43 | `dup(B=fd)` | Lowest unused fd referring to same description; CLOEXEC clear. | N | EBADF, EMFILE |
| 44 | `dup2(B=oldfd,C=newfd)` | newfd after atomic replacement; oldfd==newfd MUST be a no-op on a valid fd; caught signals deferred throughout. | D | EBADF |
| 45 | `fcntl(B=fd,C=cmd,D=arg)` | FD/status flags or new fd for supported commands; setters return 0. | N | EBADF, EINVAL, EMFILE |
| 46 | `fsync(B=fd)` | 0 after data/metadata and device durability barrier. | D | EBADF, EINVAL, EIO, EROFS, EINTR |
| 47 | `ftruncate(B=fd,C=len_lo,D=len_hi)` | 0; change regular-file size, preserving position. | D | EBADF, EINVAL, EISDIR, EFBIG, ENOSPC, EROFS, EIO, ENOMEM, EINTR |
| 48 | `getcwd(B=buffer*,C=capacity)` | Bytes including NUL; libc MUST return buffer. | N | EFAULT, EINVAL, ERANGE, ENOMEM |
| 49 | `chdir(B=path*)` | 0; replace process cwd node reference. | D | PATH, EINTR |
| 50 | `clock_gettime(B=clock,C=timespec*)` | 0; REALTIME, MONOTONIC or calling process CPU time. | N | EFAULT, EINVAL |
| 51 | `nanosleep(B=request*,C=remaining*)` | 0 after relative MONOTONIC interval; remaining optional. | I | EFAULT, EINVAL, EOVERFLOW, EINTR |
| 52 | `sigaction(B=signal,C=new*,D=old*)` | 0; either pointer MAY be null; process-wide disposition. | N | EFAULT, EINVAL |
| 53 | `sigprocmask(B=how,C=set*,D=old*)` | 0; calling thread's mask; null set queries only. | N | EFAULT, EINVAL |
| 54 | `kill(B=pid,C=signal)` | 0; signal/probe targets in caller's process group only. | N | EINVAL, ESRCH, EPERM |
| 55 | `sigreturn(B=frame*)` | Restore validated active signal frame; no ordinary return. | X | none; malformed frame MUST terminate caller with SIGSEGV |
| 56 | `uname(B=utsname*)` | 0; sysname CiukiOS, nodename ciuki, machine i686, `release` the recorded build ID, `version` the CiukiOS version string (`config/version.json`, e.g. `1.0.0-beta.1`). | N | EFAULT |
| 57 | `surface_create(B=width,C=height,D=format)` | New CLOEXEC fd for zeroed shared surface; format=1 XRGB8888. | N | EINVAL, EOVERFLOW, ENOMEM, EMFILE, ENFILE |
| 58 | `surface_map(B=fd,C=prot)` | Base address; whole shared object, READ or READ plus WRITE. | N | EBADF, EINVAL, EACCES, ENOMEM |
| 59 | `surface_info(B=fd,C=info*)` | 0; immutable geometry and allocation length. | N | EBADF, EFAULT |
| 60 | `present(B=display_fd,C=surface_fd,D=rect*)` | 0 after synchronous, clipped copy to qualified F1 framebuffer. | D | EBADF, EFAULT, EINVAL, EACCES, ENODEV, EIO, EINTR |
| 61 | `input_read(B=input_fd,C=events*,D=capacity)` | Event count; capacity in records, 1–64. | I | EBADF, EFAULT, EINVAL, EACCES, ENODEV, EIO, EAGAIN, EINTR |
| 62 | `channel_pair(B=two_fds*, C=mode)` | Mode 0: two CLOEXEC bidirectional message endpoints. `CIUKI_CHANNEL_PIPE` (1): read then write byte-stream endpoints, blocking, CLOEXEC clear, shared across dup/spawn; 4096-byte bounded buffer and atomic short writes, EOF/EPIPE/poll semantics. | N | EINVAL, EFAULT, ENOMEM, EMFILE, ENFILE |
| 63 | `channel_send(B=fd,C=message*,D=flags)` | 0 after atomic enqueue; flags=0 or DONTWAIT=1. | I | EBADF, EFAULT, EINVAL, EMSGSIZE, EAGAIN, EPIPE, EINTR, ENOMEM |
| 64 | `channel_recv(B=fd,C=message*,D=flags)` | 1 for one message, 0 for peer-closed and drained. | I | EBADF, EFAULT, EINVAL, EAGAIN, EMFILE, EINTR |
| 65 | `thread_join(B=tid,C=value*)` | 0 and optional opaque u32 exit value; reap joinable thread. | I | ESRCH, EINVAL, EDEADLK, EFAULT, EINTR |
| 66 | `thread_detach(B=tid)` | 0; release retained result automatically at exit. | N | ESRCH, EINVAL |
| 67 | `display_info(B=display_fd,C=info*)` | 0; current geometry, masks and generation, without physical address. | N | EBADF, EFAULT, EACCES, ENODEV |
| 68 | `thread_kill(B=tid,C=signal)` | 0; signal/probe one thread of the calling process. | N | EINVAL, ESRCH |

There are **53 new calls (16–68)** and **59 assigned calls including 0–5**.
**[F2]** The count MUST NOT include the ten reserved numbers or library-only
wrappers. Fstat on surface/channel/grant objects MUST return EOPNOTSUPP;
other wrong-kind descriptor uses MUST return EBADF unless the row specifies
EISDIR, ENOTDIR, ESPIPE or EINVAL. Dup2 MUST discard an implicit-close error
while keeping that delayed error on the underlying filesystem for fsync; its
replacement MUST never be half-completed. Getdents capacity MUST be 792–65536
bytes; the unused suffix MUST remain untouched. Fsync MUST accept regular files
and directories and return EINVAL for non-filesystem objects; a read-only file
fd on a writable volume MUST still be accepted.

### ELF loading and initial state

**[F2]** Native files MUST be ELFCLASS32, ELFDATA2LSB, EV_CURRENT, ET_EXEC,
EM_386, e_flags=0, ELFOSABI_NONE, ABI version zero. The loader MUST validate
the 52-byte ELF header, e_phentsize=32, 1–16 program headers, checked file/table
extents, p_filesz<=p_memsz and bounded additions before allocating. It MUST load
only PT_LOAD segments. PT_NULL and bounded PT_NOTE/PT_PHDR metadata MAY be
ignored; PT_GNU_STACK MUST lack PF_X. Other program-header types, PT_INTERP,
PT_DYNAMIC and PT_TLS MUST cause ENOEXEC. A section table MAY be absent; when
present its bounds MUST be checked and SHT_DYNAMIC MUST cause ENOEXEC. Section
names MUST NOT determine mappings. This is a deliberately restricted profile of
the [ELF program-loading specification](https://refspecs.linuxfoundation.org/elf/elf.pdf).

**[F2]** Every nonempty LOAD MUST have p_align=4096, page-aligned p_vaddr and
p_offset, PF_R set and only PF_R/PF_W/PF_X bits. Rounded memory extents MUST
not overlap, wrap, or leave `0x00400000..0x0fffffff`; this is F2's loader limit
within the frozen user-image range. Both file size and the sum of rounded LOAD
memory sizes MUST be at most 32 MiB. The entry MUST lie in the initialized
file-backed portion of an executable, non-writable LOAD. The loader MUST copy
exactly p_filesz and zero BSS and final-page padding. W+X, executable GNU_STACK,
PIE and unresolved dynamic relocation requirements MUST be rejected. Loading
MUST hold a consistent file snapshot against concurrent writes/truncation;
failure MUST free all provisional resources without publishing a child.

**[F2, fx-8]** The snapshot MAY hold only the bytes the loader reads: the ELF
header, the program-header table, the section-header table and each PT_LOAD's
`p_offset..p_offset+p_filesz`; a file whose header is not a plausible ELF32
header (PE images, malformed headers) is snapshotted whole, so every
validation result is unchanged. Callers that read the whole file (digests)
use the whole-file open. Sections such as DWARF are never needed for
execution: Linux `load_elf_binary` reads only the ELF and program headers and
maps PT_LOAD segments ([fs/binfmt_elf.c](https://github.com/torvalds/linux/blob/master/fs/binfmt_elf.c)).
Measured on the T23 trial of image 423b803a: the whole-file snapshot read
13.5 MB for NetSurf's 2.6 MB of PT_LOAD bytes (3.9 s at about 3.2 MB/s).

**[F2]** Main stack reservation MUST remain `0xbfc00000..0xbfffffff`. Its
usable default range MUST be `0xbff00000..0xbfffffff` (1 MiB); the guard at
`0xbfeff000..0xbfefffff` and remaining reservation MUST stay unmapped. Backing
credits MUST be reserved before successful spawn; pages MAY be committed on
first access. ESP MUST be four-byte aligned and point to this consecutive
u32-word sequence:

```text
argc, argv[0] ... argv[argc-1], 0,
envp[0] ... envp[envc-1], 0,
AT_PAGESZ=6, 4096,
AT_ENTRY=9, entry,
AT_CIUKI_TLS=0x60000001, tls_base,
AT_CIUKI_TLS_SIZE=0x60000002, 4096,
AT_CIUKI_ABI=0x60000003, 1,
AT_NULL=0, 0
```

**[F2]** Strings MUST be copied above these arrays in the stack, with no kernel
pointers or parent aliases. Combined strings (including NUL), pointers,
terminators, argc, auxv and alignment padding MUST fit ARG_MAX=65536 bytes;
argv MUST contain 1–256 strings, envp 0–256. A null envp MUST mean empty;
null argv MUST fail EINVAL. EAX..EDI and EBP MUST start zero, EFLAGS=0x202,
CS/SS/DS/ES/FS MUST be ordinary DPL3 flat selectors and GS the TLS selector.
The startup arrangement follows
[SysV process initialization](https://www.sco.com/developers/devspecs/abi386-4.pdf)
with explicitly named CiukiOS auxv extensions. No function return address MUST
precede argc. Initial x87 state MUST follow the frozen reset policy.

### Processes, inheritance and teardown

**[F2]** PID 1 MUST be a supervisor/reaper with no public way to acquire its
authority. Positive process and thread IDs MUST be monotonically allocated
through INT32_MAX and MUST NOT be reused within one boot; exhaustion MUST
return EAGAIN. Limits MUST be 64 processes including zombies, 256 live/retained
threads system-wide, 16 threads per process, 128 fds per process and 1024 open
descriptions/object endpoints system-wide. These are bounds on metadata, not
reservations of all corresponding physical memory. A process MUST own its
address space, fd table, cwd, signal dispositions and process group; threads
MUST share these and own masks, registers, TLS, stacks and x87 state.

**[F2] Per-process thread bound amendment (2026-11-07, fx-desk-threads).**
The per-process bound is 64 threads (`CIUKI_PROCESS_THREAD_MAX`), replacing
16; the system-wide 256 and every other limit above are unchanged. Win32
has no fixed per-process thread count: "The number of threads a process can
create is limited by the available virtual memory"
([CreateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createthread));
see also [Raymond Chen, "Does Windows have a limit of 2000 threads per
process?"](https://devblogs.microsoft.com/oldnewthing/20050729-14/?p=34773).
CiukiOS keeps a bound so that one process cannot take the whole system table;
64 is a quarter of it. Nothing is sized by the bound: each thread still costs
what it allocates (measured in `docs/validation/fx-desk-threads.md`: about
35 KiB of kernel memory and 1 MiB of user commit charge at the default stack)
and creation still fails with EAGAIN when the system table, kernel stack
frames or commit charge run out. A Win16 host keeps `W32_WIN16_THREADS_MAX`.

**[F2]** Spawn MUST resolve the copied POSIX path through the production VFS,
without PATH search, script interpreter or PE fallback. It MUST copy the caller's
cwd reference, snapshot fd sources and signal state, validate/load everything,
then publish one runnable child and return its PID. Failed preparation MUST
create no visible PID/child and leave parent state unchanged. Signals caught
by the parent MUST reset to default; ignored dispositions MUST remain ignored;
the calling thread mask MUST be inherited and pending signals MUST be empty.
The child MUST inherit its parent's group unless NEW_GROUP is set, in which
case its PGID MUST equal its PID. No setpgid/setsid operation exists in F2.

**[F2]** Fds 0–2 MUST be inherited at the same numbers if open and not CLOEXEC;
closed or CLOEXEC slots MUST remain closed, with no automatic device opening.
Every other fd MUST be absent unless named in the explicit list. The list MUST
contain 0–128 entries with distinct targets in 0–127. Entries MUST apply
simultaneously to the parent snapshot, so swapping two fds is well-defined;
they MUST override the default 0–2 inheritance. Source=-1 MUST explicitly close
a target. A CLOEXEC source explicitly named MUST fail EBADF, not override its
close-on-spawn policy. Successful inherited descriptions MUST share position
and status flags; child descriptor CLOEXEC MUST be clear. Fd ownership MUST NOT
be consumed in the parent. Display/input grants MUST be non-inheritable even
through the explicit list (EPERM). The bootstrap supervisor MAY install them
directly in the trusted desktop, outside the public spawn interface.

**[F2]** Call 0 MUST terminate the entire native process from any thread;
the F0 single-thread probe semantics MUST stay identical. Libc normal exit
MUST expose only the low eight status bits to waitpid. Kernel diagnostics MUST
retain the full raw exit code and fault vector; F0's `0x100+vector` code MUST
remain available to its probes. Wait status MUST be `code<<8` for normal exit
and the signal number in bits 0–6 for signal termination; the core bit MUST
stay zero. WIFEXITED/WEXITSTATUS/WIFSIGNALED/WTERMSIG MUST decode this layout.
Stopped/continued children MUST NOT be reported because job control is excluded.

**[F2]** Waitpid MUST accept a positive child PID or -1 (any direct child)
and options 0/WNOHANG only. Pid zero or less than -1 MUST fail EINVAL. With
multiple exited children, -1 MUST choose the lowest PID. Status copyout and
reaping MUST be one transaction; invalid status pointers MUST leave the zombie
waitable. Only one waiter MUST reap a child; remaining waiters MUST recheck
their predicate. Orphans MUST be reparented to PID 1, which MUST reap them.
Default SIGCHLD MUST be ignored without suppressing zombies; explicit SIG_IGN
MUST auto-reap children and make later waits fail ECHILD when none remain.

**[F2]** Process termination MUST first prevent every thread from running,
then cancel waits/timers and drain or quarantine outstanding requests, close
handles, release device claims/DMA, release FPU ownership, unmap and free page
tables, and free thread stacks only after switching away. This MUST preserve
the frozen teardown order. Last-handle surface backing MUST remain alive while
another process mapping or a queued message holds it. Only a small zombie
record (PID, parent, status, diagnostic reason) MUST survive until reaping;
exit publication, SIGCHLD and waiter wakeup MUST occur after resource release.
Every step MUST be idempotent. A user fault MUST NOT panic the kernel or tear
down an unrelated process or the desktop.

**[F2]** The supervisor MUST close/reap its own completed children and MUST
never exit through the public ABI. Default program scheduling MUST be normal;
only the bootstrap supervisor MUST give the desktop interactive priority.
Public spawn/thread calls MUST NOT accept priority elevation. No process MUST
be published before all of its minimum stack, TLS, page-table and diagnostic
resources have been reserved. A pending termination during creation MUST cancel
publication and reclaim the provisional child.

### Threads, TLS and private wait queues

**[F2]** F2 MUST append one DPL3 writable TLS data descriptor at GDT index 7,
selector 0x3b, without changing existing flat selectors or TSS descriptors.
The existing flat-segment rule MUST continue to apply to ordinary CS/DS/ES/SS;
this additional GS-only descriptor MUST have the current thread's base and
byte limit 4095. Every switch MUST reload its descriptor and GS; no LDT or
user-supplied descriptor flags MUST be accepted. The kernel MUST use its own
saved thread identity, never user TCB values, for authorization. This follows
the descriptor and privilege rules in the
[Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).

The current F0 protection probe checks a seven-entry GDT limit in
`src/kernel/probes/probes.c`. **[F2]** That structural check MUST be extended to
verify the added TLS descriptor, its DPL/limit and per-switch base isolation;
all earlier protection checks and calls 0–5 MUST continue to pass. The reserved
future DOS LDT entries MUST NOT reuse index 7.

**[F2]** A TLS page MUST initially be zero except its 64-byte TCB header:
u32 self at 0, tid at 4, reent pointer at 8, pthread-private pointer at 12,
stack base at 16, stack bytes at 20, flags at 24 and nine reserved u32 at
28–63. Flags MUST be zero in F2. The kernel MUST initialize self/tid/stack;
crt0 or the pthread trampoline MUST initialize the two library pointers before
using libc. `tls_set` MUST validate a four-byte-aligned writable 4096-byte
private anonymous range, set self/tid/stack fields, pin it for the caller and
unpin the former page atomically. It MUST fail EBUSY inside an active signal
handler or if another thread already owns that TLS range. Extra compiler TLS
and PT_TLS templates MUST remain excluded; pthread keys and `_reent` are the
supported F2 thread-local interfaces.

**[F2]** Thread-create entry and return trampoline MUST name executable image
addresses. Stack_bytes=0 MUST select 1 MiB; other sizes MUST be page multiples
from 64 KiB through 4 MiB. The kernel MUST allocate stack plus a guard page
and TLS in the mmap arena, initialize a cdecl stack `(return_trampoline,arg)`,
inherit the creating thread's mask, reset x87 and zero other registers, then
publish the thread. Libc's entry trampoline MUST allocate/init `_reent` before
the user routine and call thread_exit after destructors. Failure there MUST
terminate the process with SIGABRT rather than run with shared errno.

**[F2]** Kernel-owned stack/TLS mappings MUST be protected from munmap while
their thread is live; detached threads MUST release them after switching away.
Joinable exited threads MUST retain only their TID/value until joined; their
stack/TLS MUST already be released. Join MUST reject self with EDEADLK,
detached or already-claimed joins with EINVAL, and another process's/unknown
TID with ESRCH. An interrupted join MUST release its claim. Detach MUST reject
already-detached/claimed joins with EINVAL and unknown TIDs with ESRCH.
Thread exit MUST NOT close process fds or release other threads' mappings.

**[F2]** Wait_word MUST require a four-byte-aligned readable u32 in private
user RAM (ELF data/BSS, heap, stack or private anonymous mmap). Static pthread
objects in BSS MUST therefore work. The key MUST be
`(process identity, mapping generation, virtual address)`,
never physical address alone. Shared surface words MUST be rejected with
EINVAL. Compare and enqueue MUST be atomic with respect to wake/unmap; mismatch
MUST return EAGAIN without sleeping. Deadline MUST be null (infinite) or an
absolute timespec on REALTIME/MONOTONIC; an expired matching wait MUST return
ETIMEDOUT. Wake MUST choose FIFO waiters up to count without saving wake credits.
Unmap MUST remove such waiters with ECANCELED before the virtual address can
be reused; these waits MUST NOT pin their page indefinitely. A queued wait MUST
not prevent normal page reclamation. A kernel wait/wake operation already bound
to a mapping generation MUST NOT affect a later mapping at the same address;
the kernel MUST bind the key while validating the mapping and MUST NOT rebind
an in-flight operation after unmap. Wake_word has no userspace generation token:
a delayed userspace call made after address reuse MUST resolve the current
mapping and MAY wake its waiters. Applications MUST coordinate object lifetime,
including outstanding userspace wakers, before destroying or reusing its storage.

### Memory and clocks

**[F2]** The heap MUST start at page-rounded highest LOAD end and grow below
0x20000000. The mmap arena MUST be `0x20000000..0xbfbfffff`, disjoint from the
frozen main-stack reservation. Mmap, surfaces and additional thread resources
MUST use this arena with at most 256 mapping extents per process. Mmap MUST
support exactly MAP_PRIVATE|MAP_ANONYMOUS, fd=-1 and offset=0. It MUST treat
hint as an optional page-rounded placement preference, use first-fit from the
arena bottom otherwise, and never replace existing mappings. MAP_FIXED,
MAP_SHARED and file-backed requests MUST fail EOPNOTSUPP. Bad combinations,
zero lengths, wraps and out-of-range results MUST fail EINVAL.

**[F2]** Private anonymous pages MUST be zero-filled, with all backing pages
or credits reserved before success; demand commitment MUST NOT permit later
physical overcommit. PROT_NONE MUST reserve VA and retain existing backing
contents if reached through mprotect. New PROT_NONE ranges MAY omit backing
until access is enabled; mprotect MUST reserve it transactionally then. Allowed
protections MUST be NONE, READ, READ|WRITE and READ|EXEC. W+X and WRITE/EXEC
without READ MUST fail EACCES. Every private anonymous mapping MUST have maximum
rights READ|WRITE|EXEC independently of its initial protection. Those maximum
rights MUST permit later mprotect transitions between any of the four allowed
combinations, including NONE to READ|WRITE and READ|WRITE to READ|EXEC and back;
they MUST NOT permit simultaneous W+X. Lowering protection MUST NOT lower these
maximum rights or discard contents. This is an intentional subset of
[POSIX mmap](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mmap.html).
Non-PAE i686 lacks NX: write/read protection MUST be enforced, but F2 MUST NOT
claim hardware prevention of instruction fetch from readable data pages.

**[F2]** Munmap/mprotect MUST require aligned starts and round positive lengths
up to pages with overflow checks. Munmap MUST support partial anonymous/surface
unmaps and harmless holes, but only within the arena. Mprotect MUST reject holes
with ENOMEM and requests beyond an object's maximum rights with EACCES; it MAY
restrict ELF data/image mappings but MUST NOT make original RX/R image pages
writable or change main-stack/TLS protections. Reserved/live stack/TLS/pinned
I/O ranges MUST fail EBUSY. Extent splitting MUST be prepared before mutation;
metadata exhaustion MUST leave all mappings unchanged. Brk(end) MUST be byte
granular, preserve a partial page, zero newly exposed bytes, release complete
pages on shrink and reject outside-heap addresses with EINVAL. Failed growth
MUST leave the old break unchanged. Libc brk MUST convert successful pointer
returns to 0 and sbrk MUST return the previous break.

**[F2]** CLOCK_MONOTONIC MUST start at zero at kernel timer initialization and
never decrease. CLOCK_REALTIME MUST use a valid UTC seed from the F1 read-only
RTC provider when that provider qualified under the
[device contract's RTC rules](device-firmware-ownership.md), with owned ports,
serialized index/data access, NMI-mask preservation, bounded UIP/seconds checks
and BCD/binary and 12/24-hour handling. Uname MUST then report realtime_source=1.
The kernel MUST record the RTC seed and its corresponding MONOTONIC sample;
REALTIME MUST advance by elapsed MONOTONIC time from that sample. If no qualified
valid RTC seed is available, REALTIME MUST instead use the canonical build's
recorded UTC epoch plus MONOTONIC, and uname MUST report realtime_source=0.
That fallback MUST NOT be presented as measured wall time. F2 MUST consume the
provider result without adding any port access or CMOS writes; a clock-setting
interface remains excluded. The provider's read discipline follows the device
contract's [MC146818 reference](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/rtc/rtc-mc146818-lib.c).
CLOCK_PROCESS_CPUTIME_ID MUST accumulate scheduled execution time of all the
caller's threads, including kernel work on their behalf, with 1 ms accounting.
Clock_getres MUST report 1 ms for all three clocks; clock() MUST convert CPU time
to CLOCKS_PER_SEC=1000000. UTC MUST be the sole timezone in F2; gettimeofday
MUST derive REALTIME and truncate nanoseconds to microseconds.

**[F2]** Nanosleep MUST round deadlines upward to the 1 ms timer quantum and
never return success early; a zero request MUST return immediately. On EINTR
it MUST write the nonnegative remainder when requested; on success it MUST
write zero there. Negative seconds/bad nanoseconds MUST fail EINVAL and an
unrepresentable absolute deadline EOVERFLOW. Tick conversion MUST use checked
64-bit arithmetic. Timing evidence MUST distinguish QEMU icount time from
host elapsed time as required by F0.

### Signals, faults and signal return

**[F2]** Only the signal numbers listed above MUST be supported; kill signal
zero MUST test target existence/authority without delivery. SIGKILL MUST be
uncatchable and unmaskable. Sigaction MUST reject attempts to set its action;
mask operations MUST silently clear its bit. Other unsupported bits/signals
MUST fail EINVAL. A signal bit MUST be `1ULL << (signo-1)`. Dispositions MUST
be process-wide, masks per thread. Async process-directed signals MUST select
the lowest-TID eligible live thread or stay process-pending; thread-directed
signals MUST remain pending for that thread. Repeated standard signals MUST
coalesce. SIGCHLD's default action MUST be ignore; all other supported defaults
MUST terminate the process without a core file.

**[F2]** A pending signal with a fatal default action MUST be eligible when
unmasked for the target thread, even if that thread has an active handler.
It MUST terminate the process through safe I/O quiescence and teardown, without
entering a catcher or returning EINTR. A masked fatal default signal MUST remain
pending; SIGKILL MUST bypass both the mask and the active-handler restriction.

**[F2]** Sigaction MUST accept only flags zero or SA_SIGINFO. When installing
a catcher (handler other than DFL/IGN), both handler and restorer MUST point
into mapped executable image code, or installation MUST fail EINVAL. DFL/IGN
actions MUST ignore the restorer. A null new-action pointer MUST leave
the action unchanged. Sigprocmask with null set MUST ignore how and query only;
otherwise it MUST accept exactly the three mask operations above. Pending
signals with SIG_IGN disposition MUST be discarded, except synchronous fault
signals, whose fatal rule below MUST apply. Of several eligible pending
signals, the lowest signal number MUST be delivered first; SIGKILL MUST take
precedence regardless of mask or active handler.

**[F2]** Kill MUST accept pid>0 for one process, pid=0 for the caller's group,
or pid=-pgid for that same group; -1 MUST fail EINVAL. An existing positive PID
in another group, or any other group target, MUST fail EPERM. An absent positive
PID MUST fail ESRCH. Supervisor PID 1 MUST be excluded from public kill targets
with EPERM. Thread_kill MUST target only a live thread of the calling process.
SIGPIPE MUST be generated for channel sends to a closed peer, remaining pending
when blocked and discarded when ignored; the syscall result MUST remain EPIPE
when the process survives.

**[F2]** User exceptions MUST map as follows: #DE and #MF to SIGFPE; #UD to
SIGILL; invalid/protection #PF and #GP to SIGSEGV; #AC to SIGBUS. Kernel fixup
faults MUST remain EFAULT, and lazy #NM MUST remain an FPU ownership event.
F2 MUST set CR0.AM while ordinary startup EFLAGS.AC remains clear, permitting
controlled user alignment faults without changing normal access behavior.
Other user exceptions MUST terminate with SIGSEGV and retain their vector in
diagnostics. An executable mapping is a software label without NX enforcement.
Blocked/ignored synchronous fault signals MUST terminate immediately; no thread
MUST loop indefinitely on an undeliverable fault. This is the F2 handler
extension anticipated by the earlier FPU/fault sections; F0 probe payloads
MUST retain their terminate-and-report path without installing handlers.

**[F2]** Delivery MUST occur on return to user mode, or immediately for the
faulting user thread, with no kernel lock held. SA_SIGINFO handlers MUST receive
`(signo,siginfo*,ucontext*)`; other handlers MUST receive signo only. The signal
and action mask MUST be blocked until return. F2 MUST support one active handler
per thread: async signals with catchers MUST remain pending for that thread
while it runs, including during blocking syscalls inside the handler. After
successful sigreturn their eligibility MUST depend on the restored mask.
Fatal default actions MUST obey the separate rule above. Any synchronous fault
in a handler MUST terminate the process with the new signal. An unwritable or
exhausted user stack MUST terminate with SIGSEGV; F2 has no alternate stack.
These are explicit restrictions on
[POSIX signal actions](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sigaction.html).

**[F2]** Handler entry MUST clear live DF, TF and AC while preserving their
interrupted values in the context. After saving the interrupted x87 image the
kernel MUST give the handler a clean reset x87 environment and data state;
otherwise a pending unmasked x87 exception could immediately fault the handler.
Sigreturn MUST restore the saved, validated x87 image, including deliberate
handler repairs, through the existing lazy ownership machinery. No handler
MUST inherit another thread's FPU state. Siginfo fault_addr MUST be CR2 for #PF,
the faulting EIP for #UD/#DE/#MF/#GP, and zero for #AC (whose operand address
the processor does not report). Vector/trap_error MUST be zero for explicit
signals and SIGCHLD; unused fields MUST be zero. SIGCHLD code MUST be 0 in
this subset; waitpid MUST supply the exit status.

**[F2]** `ciuki_ucontext` MUST occupy 256 bytes: u32 size=256 at 0, flags=0 at
4, link=0 at 8, stack_base at 12, stack_bytes at 16, stack_flags=0 at 20;
saved u64 mask at 24; nineteen u32 general slots at 32 in the order
`gs,fs,es,ds,edi,esi,ebp,esp,ebx,edx,ecx,eax,vector,error,eip,cs,eflags,user_esp,ss`;
u32 cr2 at 108, fp_format=1 at 112, 108-byte 32-bit FNSAVE-format x87 image
at 116, and 32 zero padding bytes at 224. Both ESP slots MUST contain the
interrupted user ESP. FPU reserved bytes MUST be zero; selectors MUST refer
only to user segments. A thread without previous FPU use MUST expose initialized
reset state, not another thread's registers. The kernel MUST save the actual
lazy owner first and translate its FXSR representation if needed. User SSE
MUST stay disabled, so no XMM state is part of version 1.

**[F2]** The signal frame MUST occupy 320 bytes at a four-byte-aligned address
below interrupted ESP: offset 0 restorer address, 4 signo, 8 pointer to siginfo
at frame+32, 12 pointer to context at frame+64, 16 frame size=320, 20 version=1,
24:u64 kernel-generated per-delivery token, then siginfo and ucontext. Entry
ESP MUST equal frame base. On handler return the restorer MUST derive that
base from ESP-4 and issue sigreturn. The kernel MUST retain the active address,
token, restorer and original immutable context fields in supervisor memory.
`siginfo.code` MUST be 0 for kill/thread_kill, 1 for SEGV_MAPERR/ILL_ILLOPC/
BUS_ADRALN/FPE_INTDIV as applicable, 2 for SEGV_ACCERR, and 7 for x87 faults
(the saved x87 status supplies finer diagnosis). Sender_pid MUST be zero for
CPU faults, caller PID for explicit signals and child PID for SIGCHLD.

**[F2]** Sigreturn MUST accept only the current thread's active frame and
matching token, size and version; it MUST validate and copy the entire frame
before restoring. The caller MAY edit GPRs, EIP, both equal ESP values, permitted
arithmetic flags, signal mask and x87 environment/registers. EIP MUST name a
mapped executable region and ESP a writable user stack location. CS/SS and
data selectors MUST remain their original user values; vector/error/CR2,
stack description, TLS base and reserved fields MUST remain unchanged. IF and
reserved EFLAGS bit 1 MUST remain set; IOPL/NT/VM/VIF/VIP MUST remain clear;
only CF/PF/AF/ZF/SF/TF/DF/OF/AC MAY change. FPU reserved fields and user pointer/
selector fields MUST be sanitized before hardware restore. A bad frame MUST
terminate only this process with SIGSEGV. A successful sigreturn MUST replace
the saved syscall frame entirely, never return as an ordinary EAX result.
Longjmp out of a signal handler MUST remain unsupported; a handler MUST return
normally or terminate through _exit.

### Desktop surfaces, input and channels

**[F2]** The desktop/compositor MUST be an ordinary ring-3 process. Only the
bootstrap supervisor MUST install its exclusive display/input grants; clients
MUST receive a channel endpoint through explicit spawn inheritance and submit
shared surfaces to the desktop. The desktop MUST composite into its own output
surface and call present. No syscall MUST expose a framebuffer physical address,
device MMIO or controller ports. Panic/diagnostic console ownership MUST remain
serialized with F1 presentation; losing the desktop MUST leave a kernel console
fallback and MUST NOT corrupt unrelated processes.

**[F2]** Surface format 1 MUST be XRGB8888, little-endian B,G,R,ignored-X,
four bytes per pixel; width/height MUST each be 1–2048, stride=width*4, and
allocation length=page-rounded stride*height, at most 16 MiB. Geometry and
allocation arithmetic MUST be checked before allocation. Surface_create MUST
return a read/write description; transferred surface descriptions MUST have
read-only mapping rights. Surface_map MUST map the complete object in the mmap
arena, retaining an independent backing reference, and MUST reject executable
or private/COW requests. Closing a surface fd MUST NOT invalidate mappings;
munmap or process death MUST release them. A mapping MUST never grant access
to bytes outside the zero-initialized rounded allocation. A client MAY race
its own drawing, but MUST NOT be able to change geometry through shared pixels.

**[F2]** `ciuki_surface_info` MUST be 24 bytes: six u32, in order size=24,
width, height, stride, format=1, allocation_bytes. `ciuki_framebuffer_info` (syscall 67) MUST be
48 bytes: twelve u32, size=48, width, height, pitch, bpp, red_size, red_pos,
green_size, green_pos, blue_size, blue_pos, generation. Display generation MUST
identify the F1 active lease and MUST NOT authorize runtime modesetting.
`ciuki_rect` MUST be 24 bytes: i32 src_x, src_y, dst_x, dst_y, then u32 width,
height. The presenter MUST intersect source and destination bounds preserving
their translation, accept empty/clipped-away rectangles as no-ops, reject
signed endpoint overflow with EINVAL, and convert XRGB8888 into F1's qualified
pixel masks/pitch. It MUST synchronously pin backing and wait for copy completion;
there is no vsync, fence, DMA, blending or GPU acceleration promise.

**[F2]** The exclusive input grant MUST read the F1 queue without touching
devices. An event MUST be 40 bytes: u32 sequence at 0, source at 4,
generation at 8, type at 12; u64 monotonic_ns at 16; i32 code at 24,
value at 28, value2 at 32; u32 lost_count at 36. Types MUST be KEY=1
(code=PS/2 set-1 base scan code, E0 extended codes OR 0x100, Pause=0x200;
value 1=down, 0=up, 2=repeat), TEXT=2 (code=Unicode scalar), MOTION=3
(value=dx,value2=dy, positive right/down), BUTTON=4 (code 1=left,2=right,
3=middle; value down/up), RESYNC=5. **[F1-42]** WHEEL=6 adds signed
detents in value (positive away from the user), without pointer motion;
source=3 identifies USB. Existing source 1=native PS/2 and 2=firmware
retain their meanings. Unused fields MUST be zero. Both F1
backends MUST normalize to these values; missing physical transitions MUST
remain an F1 qualification failure.

The current F1 native `i8042.c:keyboard_byte` stores set-2 positions, and
`input.h:INPUT_KEY_A`/`input_unshifted` use that space (A=0x1c). **[F2]** The
native decoder MUST translate set 2 to the public set-1 code space at decode
time, before updating key state or enqueueing an event (A=0x1e, E0 keys with
0x100, Pause=0x200). The firmware backend already yields set 1; it MUST preserve
that code space. Both backends, their text/digest helpers and the F1 input probe
MUST share one public key-code table, without backend-specific public codes.
The upstream reference for firmware scan-code handling is
[SeaBIOS keyboard decoding](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/kbd.c).

**[F2]** Input queue capacity MUST be 256 events. Overflow MUST clear stale
queued events, emit one RESYNC with cumulative lost_count and current button
bitmap in value (bits 0–2), and permit new transitions; the desktop MUST release
its remembered keys on RESYNC. Empty blocking reads MUST wait interruptibly;
O_NONBLOCK MUST produce EAGAIN. EOF MUST NOT be fabricated on device failure;
revoked/quarantined sources MUST return EIO and absent input ENODEV. Present
and display_info MUST return ENODEV if no LFB was qualified; the no-LFB text/
serial fallback MUST still support console/test operation.

**[F2]** Each channel direction MUST queue at most 64 messages. A
`ciuki_message` MUST occupy 288 bytes: u32 length at 0, fd_count at 4,
i32 fds[4] at 8, u32 sender_pid at 24, reserved=0 at 28, u8 data[256]
at 32. Send MUST require length<=256 and fd_count<=4, sender_pid=0 on input,
zero unused fd slots/payload bytes, and only owned surface fds as attachments.
Invalid attachment kinds MUST fail EBADF. The kernel MUST overwrite sender_pid
with the true sender and create read-only references to attachments. Receipt
MUST allocate fresh CLOEXEC fds in the receiver. It MUST copy bytes/fds and
dequeue as one transaction; bad buffers or insufficient fd slots MUST leave
the head message queued. Oversize length/count MUST return EMSGSIZE.

**fx-rfix-gaps amendment (lead integration review):** the 288-byte layout is
retained, with offset 28 now named `sender_tid`. Both identity words MUST be
zero on send; the kernel stamps the native calling thread's TID as well as its
PID. Kernel-generated/aggregated messages may have TID zero when no individual
native sender exists. This supersedes the reserved-word description above.
Desktop parsers accept authenticated metadata; accessibility publications MUST
have a nonzero TID matching their payload, preventing forged thread filters.
Rebuild the native consumers together with this kernel. The independent oracle
checks offset 28 under its new name. See [the validation](../validation/fx-rfix-gaps.md).

**fx-instexit amendment (2026-11-27, pending the lead's contract review):** an
attachment MAY also be an end of an anonymous pipe (`CIUKI_CHANNEL_PIPE`),
besides a surface. Windows 98 hands a Win32 parent's redirected standard
handles to the MS-DOS program it starts (Microsoft KB Q150956); here the DOS
window is started by the session desktop, so the ends travel in the request
(`DESK_DOS_RUN` with `DESK_DOS_RUN_STDIO` from the DOS agent, `DESK_DOS_PIPE`
from the Terminal) and reach `/Programs/dosbox` by ordinary inheritance.
Rules: the sender MUST be able to use the end itself (bound credential, not
revoked; else EACCES); the receiving endpoint MUST be bound to the same
credential as the end (else EPERM), which keeps the attachment row of
`user-security-kernel.md` ("Rights may only be reduced. Cross-session/
credential descriptor transfer is refused"); the open description itself
travels (same end, same access, no new right) and arrives as a fresh CLOEXEC
fd; while queued it holds its pipe side, so its creator's close does not
revoke the side. A named pipe, a mailslot, a message endpoint, a display or
input grant and every role, readiness or service description remain invalid
attachment kinds (EBADF, EPERM for grants, as before). Surfaces are unchanged
(read-only reference). Host test: `tests/host/proc/pipe_test.c`
`pipe_attachments`; see [the validation](../validation/fx-instexit.md).

**fx-instexit round 3 (2026-11-27, design review findings P2-1 and P2-2):**
the retention rule of the next paragraph ("closing the sender's fd MUST NOT
invalidate them") holds for a pipe end from the moment the send retains it,
not only once the message is queued: a send that waits for queue space MUST
hold its attached ends against a close of the sender's descriptors until it
queues the message or is given up; when it is given up, an end its process
no longer holds through a descriptor MUST be treated as closed by that
process then. A side of an anonymous pipe that a live process of the same
credential still holds (a descriptor, an end queued for it, such a waiting
send) MUST survive the exit of the process that created the pipe and stays
usable by that credential only; a side nobody of that credential holds is
revoked at that exit as before. The rule and its limits are in
`user-security-kernel.md` ("fx-instexit round 3 amendment"). Host tests:
`tests/host/proc/pipe_test.c` `pipe_attachment_waits`, `pipe_creator_exit`.

**[F2]** Send MUST copy/pin the entire message before waiting and MUST retain
attachment references while queued; closing the sender's fd MUST NOT invalidate
them. O_NONBLOCK or DONTWAIT MUST select EAGAIN on full/empty queues. Closing
the last reference to an endpoint MUST release messages destined to it and wake
peers; already-queued messages from that endpoint MUST remain readable until
drained, then receive MUST return zero. Endpoint transfer inside messages MUST
be excluded, preventing reference cycles. Endpoint duplication and inheritance
MUST count as ordinary references. A client fault MUST close its endpoints and
release all its surfaces without terminating the desktop or another client.

**[F2]** Bootstrap MUST give the desktop a separate process group and SHOULD
spawn each application in a new group, so the explicit own-group signal policy
does not grant clients authority over the desktop. Client protocol, window
management, Ciuki assets and UI remain desktop code directives; these syscalls
MUST NOT encode window titles, theme details or application policy.

**[F2]** Surface mappings MUST inherit maximum rights from the description
that created them; a later close or duplicate MUST NOT increase these rights.
Transferred descriptions MUST report O_RDONLY through F_GETFL; created surfaces
MUST report O_RDWR. Surface, channel and device-grant objects MUST reject
O_APPEND via F_SETFL with EINVAL. Input grants MUST report O_RDONLY, display
grants O_WRONLY and channel endpoints O_RDWR. Only O_NONBLOCK MUST be mutable
on these objects; byte read/write on them MUST fail EBADF. Unknown/stale fd
numbers MUST fail EBADF before grant authorization; an owned descriptor of the
correct kind without the required grant rights MUST fail EACCES. A valid
display/input grant MAY be duplicated within the same process, but MUST NOT
escape that process through inheritance or channel attachment.


## F4-01 amendment: copied audio device control (frozen 2026-10-11)

Syscall **69**, `CIUKI_SYS_DEVCTL`, uses B=fd, C=operation, D=buffer,
S=byte size, returns 0 or a negative errno. No F0/F2 number changes.
All records are little endian, four-byte aligned, version=1 at byte 0 and
size at byte 4. Size must equal both the record size and S. Reserved words
must be zero. Unknown operation: ENOTTY; unknown version: EOPNOTSUPP;
wrong size/reserved/range: EINVAL. The entire record is copied and its writable
user range pinned before mutation or waiting; getters also take a header and
reserved zeros. No hardware address or user DMA mapping is returned.

| Operation | Number | Record / bytes |
| --- | --- | --- |
| AUDIO_GET_CAPS | 0x4101 | ciuki_audio_caps / 80 |
| AUDIO_SET_FORMAT | 0x4102 | ciuki_audio_format / 32 |
| AUDIO_GET_STATUS | 0x4103 | ciuki_audio_status / 112 |
| AUDIO_SET_GAIN | 0x4104 | ciuki_audio_gain / 24 |
| AUDIO_DRAIN | 0x4105 | ciuki_audio_command / 16 |
| AUDIO_RESET | 0x4106 | ciuki_audio_command / 16 |
| AUDIO_REFILL_READ | 0x4107 | ciuki_audio_command / 16 |
| AUDIO_GET_PRODUCER | 0x4108 | ciuki_audio_producer / 32 (f1-101) |
| AUDIO_SET_PRODUCER_TARGET | 0x4112 | ciuki_audio_producer_target / 16 (fx-w32audio amendment 1; 0x4111 is AUDIO_NOTIFY_SOUND, integration 12) |
| MIXER_GET_MASTER | 0x4201 | ciuki_mixer_master / 32 |
| MIXER_SET_MASTER | 0x4202 | ciuki_mixer_master / 32 |
| MIXER_REFRESH_MASTER | 0x4204 | ciuki_mixer_master / 32 (f1-100) |

The exact fields below are consecutive u32 unless marked u64/i32. All records
start with version,size. U8=1, S16LE=2; caps formats uses bits 0/1.

`AUDIO_REFILL_READ` declares source-read demand for the calling thread, using
a writable output descriptor. A started, non-draining stream with at most
1536 queued frames permits up to 64 KiB of source reads for 20 ms. Each read
consumes that allowance; close, reset and expiry invalidate it. A replenished
stream is ineligible while above the threshold. Other threads sharing the descriptor receive no allowance.
Music's decoder declares demand before each decode batch; the decoded
reservoir (filled to the ring when the CPU allows; playback starts after one
second since f1-101) covers slow I/O. VFS admission still closes to
new urgent reads when a queued volume ticket reaches 100 ms (C3). These
limits bound urgency and do not promise a hardware completion time.

| Record | Remaining fields, in byte order |
| --- | --- |
| caps | formats, min_rate, max_rate, output_rate, max_streams, ring_frames, period_frames, published_periods, backend (see transport IDs below), generation, vendor, device, subsystem (sub_vendor low 16), revision, codec_id, drain_ms, reserved[2] |
| format | rate, format, channels, output_rate (input zero), reserved[2] |
| gain | left, right, reserved[2] |
| command | reserved[2] |
| status | queued_frames, state (0=idle,1=started,2=failed), output_rate, generation, u64 accepted_frames, consumed_frames, output_frames, fetched_frames, source_starvation, fifo_errors, dma_halts, deadline_misses; i32 last_error; stream_generation, max_service_us, max_irq_us, transport_frames, latency_frames |
| producer (f1-101) | flags (1 behind, 2 boosted, 4 withheld by the budget), boosts, over_budget, producers, u64 boost_us; output only, like status |
| producer target | output_frames, reserved |

F1-101 amendment (2026-10-22): the kernel raises the producers of a native
stream that is behind its target lead. The mixer measures the lead (frames
still queued in the stream, converted to output frames); the stream is
behind below `ring_frames - 2 * period_frames` (1536) and refilled again at
`ring_frames - period_frames` (1792). Its producers are the thread that last
wrote it and the thread that last issued `AUDIO_REFILL_READ` on it; while
the stream is behind they run at scheduler level 16, the lower edge of the
device band, inside one budget of 20 ms of CPU per 100 ms shared by every
producer, and a lock holder they wait for inherits at most level 15. No
operation sets the state: `AUDIO_GET_PRODUCER` only reports it, with the
stream's boost episodes, budget withholdings and boosted CPU since the
stream was opened or reset. Validation:
`docs/validation/f1-101-audio-producer-priority.md`.

Fx-w32audio amendment 1: a producer with a smaller queue declares its target
with `AUDIO_SET_PRODUCER_TARGET` before producing. The target is in output
frames after resampling, must exceed 256 and fit the configured stream ring.
The mixer enters behind below `target - 256` and recovers at `target`.
Omitting the declaration preserves the native 1536/1792 thresholds; DOS SB16
is unchanged. A configured/MIDI stream rejects changes with EBUSY. Reset
retains the target; setting the format restores the default. Version, size,
reserved and user-copy validation follow the other copied controls. WinMM
declares `512 * output_rate / engine_rate`. The existing producer roles,
shared budget and donation cap remain unchanged. See
`docs/design/win32-audio-worker.md` for priority comparisons and replay bounds.

| master | left, right, mute (0/1), save_state (0=defaults,1=saved,2=applied_unsaved), i32 save_error, reserved |

f4-31 assigns the former final reserved status word (offset 108) to output
`latency_frames`, retaining v1/112-byte layout. Status has no reserved input
words and can be reused for queries. Latency is the current source queue
converted upward to output frames, plus outstanding DMA frames and the caps
drain allowance, saturated at UINT32_MAX. It estimates the delay to the last
accepted frame from the latest worker cursor; it is not a measured analog
DAC position. `transport_frames` keeps its prior meaning. Native write on a
stopped, healthy device establishes RUN before returning successfully.
When its source queue is empty, latency uses that stream's last mixed output
position instead of subsequent sources/idle silence. A stream with no accepted
data has zero latency. Music position and EOF use this stream-specific delay.

F4-11 transport IDs (record layout and existing commands unchanged): 1 is the
Intel-layout AC'97 engine (Intel ICH, SiS 7012, nForce/nForce2), 2 ES1370,
3 ES1371/ES1373/CT5880, 4 ISA SB16, 5 VIA VT82C686, 6 VIA VT8233/VT8235.
F1-116 appends 7 ESS Maestro1, 8 ESS Maestro2, 9 ESS Maestro2E; all use
the existing S16LE stereo playback contract at 48,000 Hz with a measured
APU clock. Kernel diagnostic capture adds no public or guest recording ABI.
See [Maestro source and transport decisions](f4-maestro.md).
F1-117 appends 10 EMU10K1 (SB Live!) and 11 EMU10K2 (original Audigy),
both at 48,000 Hz. Their cyclic cursors count stereo frames, including the
documented voice-cache offset compensation. No record layout or command changes;
capture remains private to the kernel, pending a separately approved recording ABI.
F1-118 adds 12 C-Media CMI8338/8738, with 48,000 Hz S16LE stereo output.
Its `codec_id` is zero (no external codec ID); PCI device/revision identify
the integrated codec. Private capture is not a public recording capability.
See [C-Media transport](f4-cmipci.md).
F1-119 adds 13 Yamaha DS-XG (YMF724/740/744/754),
fixed 48,000 Hz stereo output; record bytes and existing IDs are unchanged.
DS-XG bank positions and remaining counts are stereo frames; its hardware
legacy functions stay disabled and DOS SB16 uses the common virtual source.
See [the DS-XG transport decision](f1-119-yamaha-ds-xg.md).
F1-120 adds 14 Trident 4DWave DX, 15 Trident 4DWave NX and 16 ALi M5451,
all with 48,000-Hz output. Existing values and record layouts are unchanged.
Their private kernel capture interface does not advertise native or DOS
recording; `/dev/audio` remains the playback ABI described above.
`output_rate` is the effective physical rate: 44,100 Hz on ES1370/SB16,
48,000 Hz on the AC'97 transports. The default *input* remains 48,000 Hz;
SET_FORMAT reports both rates and never substitutes the requested source rate.
Generated/fetched/transport frame counters use physical output frames. DOS
DSP/event/OPL time and their source taps remain at their existing 48 kHz clock.
For write-only AK4531, `codec_id=414b4531h` is a software model tag derived
from the ES1370 identity; it is not a codec register read. SB16 reports the
observed DSP major/minor version in that field. The diagnostics cursor fields
retain native transport units: ICH PICB in words, SiS in bytes, cyclic engine
remaining counts in stereo frames; no field means audible completion. See
[transport decisions and sources](f4-audio-second-set.md).

SET_MASTER input save_state/save_error must be zero. Volumes/gains are 0..100.
A successful SET_MASTER applies immediately and reports an unsuccessful save
in save_state/save_error; a codec failure returns EIO. Public mixer descriptions
are read-only, and SET_MASTER returns EACCES. Only the bootstrap supervisor may
install a non-inheritable O_RDWR control description into a trusted process;
dup retains that authority in that process. Ordinary spawn and attachments
cannot acquire it. Audio dup/inheritance share one stream, including status flags.
Status separately exposes the unconsumed source queue and the current published
transport queue in frames; lifetime generated/fetched counters include earlier
runs and cannot be subtracted to infer the current queue after a stop.

Complete devctl errors: EBADF, EFAULT, ENOTTY, EOPNOTSUPP, EINVAL, EACCES,
EBUSY, ENODEV, ENOMEM, EINTR, EIO. DRAIN is I-class and waits for the snapshot
of accepted frames and its converted/published tail plus drain_ms. RESET is
nonblocking, discards uncommitted frames and changes stream generation; published
periods remain owned. SET_FORMAT requires reset after the first queued frame.
AUDIO open additionally permits ENODEV/ENOMEM; byte writes retain F2 positive
partial-count precedence over EINTR/EIO. Device seeks/positioned I/O: ESPIPE.
No ioctl, poll/select, recording or master authority through public opens.

### fx-26 amendment: mixer and media change readiness

`poll` (call 88) accepts `/dev/mixer` (public and delegated control
descriptions) and `/dev/media` descriptions with POLLIN. A mixer
description is readable while the current master record differs from the
one it last read (`MIXER_GET_MASTER`, `MIXER_REFRESH_MASTER`, or its own
successful `MIXER_SET_MASTER`), or before its first read; a media
description while the drive namespace changed (a volume published or
withdrawn) after its last `MEDIA_GET_STATE`, or before its first. Each
description keeps its own state; dup shares it. Readiness never changes
state and needs no grant; reads keep every rule above. Other events stay
0; audio stream descriptions keep no poll support. A master change or a
namespace change wakes waiting polls at once.

### fx-idlework2 amendment: session, network and directory change readiness

`/dev/session` (fixed device 7, read-only, any native client) is readable
while its description has not read the current change serials; its one
operation `SESSION_GET_EVENTS` (5301h) copies the 32-byte
`ciuki_session_events` (version/size, serial, screen, power, backlight,
two reserved words that must be zero) and marks them read. A serial moves
only when its facts changed: `screen` with a `CIUKI_DISPLAY_SCREEN` policy
revision (CONFIG, SPI 15/17/97, SC_SCREENSAVE, SC_MONITORPOWER) or with the
saver's display inhibition (bit 31 is the inhibition itself); `power` with
the call-73 STATUS facts the desktop acts on (provider, ownership, error,
AC, lid, shutdown requests, the stop latch, per battery presence, unit,
state, charge percent and the 5-minute remaining-time threshold) or an
EVENTS counter, never with an unchanged provider poll; `backlight` with the
BRIGHTNESS record apart from its own `sequence`. The facts are read with
the existing calls and their rules.

A `/dev/net` description is readable while it has not read (NET_GET_STATE)
the current adapter state: presence, driver, MAC, link, running,
quarantined or disabled state, reason, or the stack's IPv4 address; the
frame counters are not a change. Before this amendment `/dev/net` answered
POLLNVAL.

`CIUKI_DIR_WATCH` (4601h) on a directory descriptor arms a change watch of
that directory (`ciuki_dir_watch`: version/size, filter of
`CIUKI_DIR_NOTIFY_*` = FILE_NOTIFY_CHANGE_* classes, subtree 0/1, out
flags with `CIUKI_DIR_WATCH_WIDE`, reserved zero); a later call re-arms it
(filter and subtree of the first call stay). It is the native twin of the
Win32 `W32_F_WATCH` over the same VFS watch registry. The description's
READ right is required; device-provider directories answer EOPNOTSUPP, a
non-directory ENOTDIR, no watch left ENOSPC. Once armed, the directory
description is readable only while a change is pending (an unarmed one
stays always readable). The watch ends at the description's final close.
Arming a subtree watch reads the tree (at most `VFS_WATCH_DIRS`
directories) inside the call; every `VFS_WATCH_SCAN_SERVICE` (16) entries
the walk offers a preemption point with the namespace and the drive
released, so other tasks and other users of the drive run during a long
arming (fx-duke3dperf, `docs/validation/fx-duke3dperf.md`). A large walk
is recorded as `[storage] vfs_watch_arm`. Two threads arming the same
description at once keep one watch.

### F4-08 amendment: hardware observations

`MIXER_GET_DIAGNOSTICS` (4203h) is a read-only operation on `/dev/mixer`,
including when audio activation failed or the device is absent. It follows
the copied, pinned version/size/reserved rules above and needs no master grant.
The 64-byte `ciuki_audio_diagnostics` record has version/size at 0/4;
codec_id/controller at 8/12 (controller = PCI vendor << 16 | device);
flags/irq_line/civ/picb at 16/20/24/28; u64 fetched_frames/irqs at 32/40;
i32 last_error at 48; u16 power/master/pcm/rate at 52/54/56/58; reserved u32
at 60. Flags are ready=1, running=2, quarantined=4. Fields are cached kernel
observations, not physical addresses or an assertion of audible sound.
Fetch and owned-IRQ counters are monotonic over transport stops. Getters
accept a returned record again with its reserved word zero. No existing
record size or operation number changes.

### F1-100 amendment: requested hardware master read (2026-10-22)

`MIXER_REFRESH_MASTER` (4204h) uses the `ciuki_mixer_master` record and the
copied version/size/reserved rules of `MIXER_GET_MASTER`. It needs the
delegated control handle (EACCES on a public open). It asks the kernel to
read the hardware master once (the ThinkPad EC volume register; nothing on
other machines), asynchronously in the EC worker and at most once per
second, and returns the current master like `MIXER_GET_MASTER`; a changed
hardware state appears in later reads. The desktop issues it when the user
opens the tray volume popup. Reason: with no periodic EC traffic (f1-100,
`docs/validation/f1-100-ec-traffic.md`) the mirror of the hardware volume
keys is updated only by an explicit user action. No existing number or
record changes.

## F2-33 amendment: process enumeration and termination requests (2026-10-11)

Directive f2-33 (Task Manager). Implementer draft, lead review pending. No
F0/F2/F4 number changes; both calls are unadvertised to the F2 gate programs
(no probe or SDK test issues them) and every other unassigned number keeps
returning ENOSYS.

Research: the Linux [`/proc/PID/stat` fields](https://docs.kernel.org/filesystems/proc.html)
(state, ppid, pgrp, utime in jiffies, num_threads, start time after boot, rss)
fix the per-process set; the [POSIX kill permission rule](https://pubs.opengroup.org/onlinepubs/9799919799/functions/kill.html)
(EPERM without permission, ESRCH without a target) the error vocabulary;
Windows separates [EndTask](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-endtask)
(WM_CLOSE first, then forced) from [TerminateProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminateprocess)
(unconditional, needs PROCESS_TERMINATE on the handle). Ciuki keeps the close
path in the desktop (f2-30 CLOSE_REQUEST, SIGTERM after 2 s) and models the
access right as a delegated descriptor, as the F4-01 mixer control handle does.

| No. | Call and register signature | Success / semantics | Block | Complete errors |
| --- | --- | --- | --- | --- |
| 70 | `proc_list(B=buffer*,C=bytes)` | Number of process records written after one system record; readable by every process. | N | EINVAL, EFAULT |
| 71 | `proc_terminate(B=pid,C=signal,D=authority_fd)` | 0 after posting SIGTERM or SIGKILL; D=0xffffffff means no authority. | N | EINVAL, EBADF, EPERM, ESRCH |

**Call 70.** `bytes` must be 64..65536 (`CIUKI_PROC_LIST_MIN/MAX`), otherwise
EINVAL. The whole `[buffer, buffer+bytes)` range must be mapped writable
(EFAULT, checked before any side effect). The kernel takes a consistent
snapshot with interrupts held off into one static 5184-byte buffer (the
kernel heap stops at 2 KiB objects; nothing between snapshot and copy-out
waits and kernel code is not preempted, so calls never share it), then stores
the 64-byte system record and
`min(64, (bytes-64)/80)` process records; the unused suffix stays untouched.
Records follow in ascending PID order and include zombies.

| Record | Size | Fields in byte-offset order |
| --- | --- | --- |
| `ciuki_proc_system` | 64 | 0:u32 version=1, 4:u32 size=64, 8:u32 tick_hz=1000, 12:u32 records (written), 16:u64 total_ticks, 24:u64 idle_ticks (timer ticks taken by the idle task), 32:u32 usable_pages, 36:u32 free_pages, 40:u32 kheap_pages, 44:u32 kheap_bytes (in use), 48:u32 kheap_high_water (bytes), 52:u32 processes (published, may exceed records), 56:u32 reserved[2]=0 |
| `ciuki_proc_record` | 80 | 0:u32 version=1, 4:u32 size=80, 8:u32 pid, 12:u32 ppid (0 for PID 1), 16:u32 pgid, 20:u32 state (1 live, 2 stopping, 3 zombie), 24:u32 threads (live threads; PID 1 reports its one reaper task), 28:u32 resident_pages (owned backing pages incl. mapped shared surfaces), 32:u64 cpu_ticks (ticks charged while a thread of the process ran), 40:u64 start_tick (g_ticks at publication), 48:char name[32] (image basename, printable ASCII, NUL-terminated, zero-filled; empty for kernel controller owners) |

**Call 70, creators (fx-b2acc, 2026-11-27).** `edx` carries flags: 1
(`CIUKI_PROC_LIST_SESSIONS`, fx-sshfix, `docs/design/ssh-admin.md` M2) and 2
(`CIUKI_PROC_LIST_CREATORS`); any other bit is EINVAL. With bit 1 set the
records are `struct ciuki_proc_creator_record`: 112 bytes, version 3, the
96-byte session record followed by 96:u32 `creators[4]`, the processes that
created this one as they were at its creation, nearest first (0 ends the
list, the supervisor is 1). They are set once in `proc_prepare` (the
creator's PID, then the creator's own list shifted by one) and never change;
`ppid` still names the supervisor once the creator has ended. A PID is used
once in a boot (`next_pid` only grows), so an ended creator is never taken
for a later process. The values are as public as `ppid`. A kernel before
fx-b2acc answers EINVAL: callers fall back to the plain list. SDK:
`ciuki_proc_list_creators`. Use: the desktop's foreground rule
(`apps/desktop/fg_chain.h`, `docs/validation/fx-b2acc.md`).

**Call 71.** Validation order: signal must be SIGTERM or SIGKILL and pid > 0
and not the caller (EINVAL); a D other than 0xffffffff must name an open
authority descriptor of the caller (EBADF, also for any other descriptor
kind); PID 1 gives EPERM; a missing, unpublished, stopping or zombie target
gives ESRCH; then permission: a target in the group of the live desktop that
PID 1 bootstrapped is refused (EPERM) unless the caller is that desktop (its
group ends only through the desktop's close path); with an authority descriptor, a target in the
group of the descriptor's owner is refused (EPERM) unless the caller is the
owner, so a delegate never ends the desktop or its group even where PID 1
recorded no desktop; a target without live user
threads (a kernel controller owner) is refused (EPERM); a descendant of the
caller is allowed; any other target requires the authority, honoured only
when the caller is the descriptor's owner or the owner's direct child (EPERM
otherwise). Success posts the signal exactly like `kill`; a caught or ignored
SIGTERM is the target's choice, SIGKILL is not. `kill` (54) keeps its
group-local rule unchanged.

**Authority descriptor.** `supervisor_spawn(..., desktop=true)` installs one
authority object at the lowest free fd >= 3 of the trusted desktop, FD_CLOEXEC
clear, and passes its number as `CIUKI_TASKS_FD`. Default inheritance covers
only fds 0-2, so it never travels implicitly; the desktop names it in the
explicit spawn list (target fd 4) only for `/Programs/tasks`. Close, dup, dup2 and
fcntl treat it as a generic object; fstat gives EOPNOTSUPP, byte I/O EBADF.
The object is freed with its last descriptor. The F0/F2 ledgers count it as a
handle of its holder; no device, description or grant counter changes.

## F3-02 amendment: DOS window virtual machine (2026-10-11, pending lead review)

Syscall **72**, `CIUKI_SYS_DOSVM`, uses B=operation, C=record, D=byte size
and returns 0 or a negative errno. No F0, F2 or F4 number changes. The
record `ciuki_dosvm_command` is 136 bytes, little endian, four-byte aligned,
version=1 at byte 0 and size at byte 4; size must equal both 136 and D.
Every field an operation does not take, outputs included, must be zero on
input. The record is copied, then its user range is pinned writable before
any reservation or sleep; results are copied back only on success.

| Bytes | Field | Use |
| --- | --- | --- |
| 0, 4 | version, size | 1, 136 |
| 8, 12 | id, generation | VM key from CREATE; input of every other operation |
| 16 | i32 surface_fd | CREATE: owned writable 640x480 XRGB8888 surface (stride 2560) |
| 20, 24 | state, reason | STATUS/CREATE output: 0 booting, 1 running, 2 stopped; reason when stopped (0 exit, 1 terminate, 2 fault, 3 reset, 4 timeout); STATUS launch failure: DOS EXEC error when known |
| 28 | focused | FOCUS input 0/1; STATUS output |
| 32 | changed | PRESENT/PRESENT_BANDS output: 1 when rows were written; STATUS: VIDEO_READY=1, LAUNCH_FAILED=2 |
| 36 | video_mode | output: guest BIOS mode (BDA 0049h) |
| 40 | name[32] | CREATE: 1-31 printable ASCII bytes, NUL, zero padding; STATUS failure: last console context, at most 31 bytes and NUL |
| 72 | ciuki_input_event / presentation | INPUT: one desktop event with the F2 validation rules; PRESENT_BANDS: low/high u32 destination band mask at 72/76, remaining 32 bytes zero |
| 112 | ciuki_rect | PRESENT output: damage rows, src=dst, full 640-pixel width |

| Operation | Number | Semantics |
| --- | --- | --- |
| CREATE | 1 | Admit, create and boot one DOS VM bound to the caller and the surface; one VM per process. |
| PRESENT | 2 | Render changed 8-source-line bands into the bound surface; completion writes or programmed refresh for direct chain-4, integer scale, centred, black borders. |
| INPUT | 3 | Requires focus. KEY events reach the guest keyboard (US layout BIOS words until the f3-01 device path); TEXT, MOTION and BUTTON are accepted and have no consumer yet. A full guest queue returns EAGAIN. |
| FOCUS | 4 | Set focus; losing it releases held modifiers. |
| CLOSE | 5 | Destroy the VM and drop the surface reference; a running VM is forcibly terminated. |
| STATUS | 6 | State, reason, focus and video mode. |
| LAUNCH | 7 | Once DOS is ready, arm command visibility immediately before typing its final Enter. EAGAIN before ready, EBUSY if already armed. The prompt does not arm it. |
| PRESENT_BANDS | 8 | PRESENT plus an exact mask of destination 8-line bands written by this call; bits 60-63 are zero. |

F3-13 additions preserve version 1, size 136 and every existing offset. All
outputs must still be zero on input. An armed launch reports VIDEO_READY only
after observing DOS EXEC and a supported video-mode set, BIOS drawing or VGA
store. Its presentation is suppressed until then. An EXEC error or a return to
keyboard input before any frame sets LAUNCH_FAILED; the native client retains
an error panel. A direct CPU store is observed through the page dirty bit.
Presentation retains the chain-4 window; BIOS/model mutations, latch semantics,
teardown and digest/model consumers still close and harvest it.

Window VM workers keep the normal run queue and starvation guard. Their
quantum is capped at 4 ms without focus and 8 ms with focus (or the configured
normal quantum, if shorter). This doubles their share among runnable peers
when focused while bounding the delay before a native client can poll/present.
Probe workers and all other tasks retain their ordinary quantum and priority.

Authority is not a descriptor. The kernel marks a process at spawn only when
its exact path is `/Programs/dosbox` and its parent is the bootstrap supervisor or
owns both a display and an input grant (the desktop); grants never leave
their owner, so no other launcher can confer it. Keys belong to the owner:
another process, a stale generation or a closed VM gets ESRCH. Owner death
(exit, signal, fault) makes the supervisor's collection pass destroy the VM
through the idempotent f3-00 cleanup and release the surface. The kernel
writes the shared surface pages directly; no framebuffer address, VM memory
or device is exposed, and the desktop composites the surface like any other
client window.

Complete dosvm errors: EPERM (no authority), EINVAL, EFAULT, EOPNOTSUPP
(version), EBADF (surface descriptor), EACCES (read-only surface; input
without focus), EBUSY (caller already owns or is creating a VM; operation in
progress), ESRCH, ENOMEM (admission or allocation), ENOSPC (VM or creation
slots), EAGAIN, EINTR (owner stopping during creation), EIO (private disk or
boot failure, presenter write failure).
### F2-87 amendment: bundled-program management (2026-10-21)

Operations 12 (`CIUKI_DOSVM_GAME_QUERY`) and 13
(`CIUKI_DOSVM_GAME_REMOVE`) preserve version 1, size 136 and all offsets.
Only version, size and `launch.game` (1 Wolfenstein 3D, 2 DOOM, 3 Quake)
are inputs; every other byte, including outputs and reserved fields, must
be zero. Unsupported versions return EOPNOTSUPP; malformed records return
EINVAL. Both calls pin the complete writable reply before filesystem work.

QUERY requires no VM capability and does not enable writes. It reports
`state=0` when absent, `state=1` when installed, and `state=2` while removal
cleanup remains pending. `changed` is allocated bytes (zero for an absent
directory still awaiting cleanup). REMOVE requires a separate management
capability, assigned by the supervisor's spawn delegation only to the exact
`/Programs/desktop` and `/Programs/control` images launched by the supervisor
or a parent owning both display and input grants. This authority is not
inherited by their arbitrary children and does not confer DOSVM creation,
input or display access. Lack of management authority returns EPERM before
filesystem access. The outer C: write gate and file sharing remain additional
requirements, independent of caller authorization.

REMOVE reserves its game against every VM creation and refuses EBUSY before
any write if a matching VM is creating, alive, stopped but retaining resources,
or being destroyed, on either DOS kernel. Creation retains the opposite
reservation across its presence check, sleeping admission and backing open.
A pending removal refuses creation with ENOENT. No interrupt lock spans I/O.

Before mutation, REMOVE durably creates `C:\System\REMOVE<n>.PND`; the fixed
filename supplies the game identity. It removes the bounded FAT subtree,
invalidates the digest cache after an attempted mutation and clears matching
per-kernel COW files. An absent subtree is a successful idempotent step,
including when retrying after restart. The marker remains until Control Panel
has removed per-game settings, durably saved forgotten icon positions and
removed owned launch records. QUERY keeps this game in the applet for retry;
the desktop treats state 2 as unavailable for launching. Successful REMOVE
reports `state=1`; storage/cleanup failures return their VFS/FAT errno,
including EROFS, EBUSY, EIO and allocation/traversal errors. Confirmation,
logging and launcher refresh are responsibilities of the two trusted managers.
This is recoverable staged cleanup, not a cross-filesystem transaction or a
power-failure atomicity claim for the underlying FAT mutations.

### fx-accuninst amendment: bundled removal without base writes, DOS Box programs (2026-10-31)

REMOVE (operation 13) no longer mutates `UNIFIED.IMG`, its digest or the
verified stamp. After `REMOVE<n>.PND` it records
`C:\SYSTEM\DOS\GONE<n>.FLG` (`first=<cluster>`: the first cluster the base
gives the title's directory), then clears the machine-namespace COW files as
before. QUERY reports the title absent (ENOENT, `state=0`) once the record
exists and the pending marker is gone; while the marker exists it still
reports `state=2`, now with the base's allocated bytes. CREATE refuses a
removed title with ENOENT as before. Each persistent unified view (every
user's desktop C: and title namespaces) drops the untouched directory when a
VM next opens its journal: one journal transaction before the guest runs,
recorded in the journal's `.GON` sidecar so it is applied once; a failure is
logged (`[dosvm] titles apply ... result=`) and never blocks the window.

Operations 24 (`CIUKI_DOSVM_TITLE_LIST`) and 25 (`CIUKI_DOSVM_TITLE_REMOVE`)
keep version 1, size 136 and all offsets. Both are own-session (an ACTIVE
interactive caller, every user class) and take no VM handle. LIST inputs are
version, size, `text.buffer` and `text.capacity` (16..4096); every other byte
must be zero. It returns `NAME\tKIB\n` lines for each directory
`C:\GAME\<name>` holding an `.EXE`, `.COM` or `.BAT` file on the caller's
desktop DOS Box C:, `changed` = bytes, `reason` = count and `state` = 1 when
that C: has a journal (0: the base alone, no programs). REMOVE inputs are
version, size and a NUL-terminated 8.3 `name`; it deletes that directory as
one journal transaction (all of its FAT and directory sectors under a single
commit marker) and returns `changed` = KiB. Both open the journal as a DOS
window does: EBUSY while a window of the user holds it (nothing is written),
ENOENT for no such program or no journal, ENOSPC for a full journal (nothing
is visible), EIO for a journal of another base identity (never archived by
these operations), EINVAL, EFAULT, EOPNOTSUPP (version).

## F3-04 amendment: DPMI client entry path (2026-10-11)

**[F3]** GDT index 8 (selector 40h) is the per-VM LDT descriptor. It is
loaded with LLDT by `dosvm_task_switch` (called from the scheduler after
`ESP0` is set) when a DOS VM worker with an active DPMI client is switched
in, and LDTR is null for every other task; F2's TLS descriptor stays at
index 7. The F0 protection probe now expects a nine-entry GDT, LDTR null and
index 8 not present outside a DPMI worker.

**[F5] Win16 amendment (2026-11-06, f5-19b).** The null branch of
`dosvm_task_switch` is replaced by one rule: a DOS VM worker with an active
DPMI client gets its VM LDT and watchpoints (unchanged); a thread of a Win16
host (`task.w16_host`, set when the kernel creates the host at an NE launch,
P6) gets the host's LDT at GDT index 10 through `w32_win16_ldt`; every
other task gets a null LDTR. The sentence "LDTR is null for every other
task" above and in the selector 40h amendment reads with that exception.
Selector 40h (index 8) stays null for a Win16 host: the Win16 runtime serves
`__0040H` from its own read-only synthetic BIOS data area (P3). The host's
LDT is created by `W32_LDT` CREATE (loaded at once for the calling thread,
at the next switch for the others) and freed with the host process after its
last thread exits. A Win16 host may hold `W32_WIN16_THREADS_MAX` (32)
threads instead of `CIUKI_PROCESS_THREAD_MAX`; the ring-3 trap path takes a
thread running 16-bit code inside `W32_WIN16` RUN before the native IRQ and
INT 80h branches (`trap.c`), and `W32_SPAWN_WIN16_ATTACH` (kernel32-private,
honoured only for the host) attaches a PE child to the host's group so that
an abnormal host end terminates it. Records: the operations table below.

**[F3] Selector 40h amendment (2026-10-25).** GDT index 8, selector 40h,
is now the running VM's BIOS data area for its DPMI clients (base 400h,
limit FFFFh, DPL 3 writable data: the "bimodal" selector 40h Windows
provides, which the DOS/16M kernel of DOS/4GW loads in its INT 21h 2Ah/2Ch
handlers). The per-VM LDT descriptor moved to index 10, selector 50h, after
the Win32 FS slot 9. Both are loaded together by `arch_ldt_load` when a DOS
VM worker with an active DPMI client is switched in and are null for every
other task; the GDT has eleven entries and the F0 protection probe expects
indices 8 and 10 not present and LDTR null outside a DPMI worker. Native
selectors, TLS slot 7 and Win32 FS slot 9 (0x4B) are unchanged. Decision and
sources: [dos-dpmi-contract.md](dos-dpmi-contract.md#selector-40h-and-nested-saved-flags-images-2026-10-25).

**[F3] fx-irqstack amendment: ESPFIX (2026-10-31, reviewed and accepted by the lead 2026-10-31).**
An IRET to ring 3 whose SS is a 16-bit segment (B=0) loads only SP. The
high word of ESP is left from the kernel stack the IRET ran on, which is
F020h for the DOS VM worker in calibration runs `d2fd39d3`, `a0cd4f68`
and `347f1900`. The Apogee Sound System's 32-bit ISRs then faulted on
their 0100h DOS-memory stacks.

GDT index 11, selector 58h, is now a DPL 0, 32-bit, 4 GiB data segment:
- `trap_return` rebases it for every ring-3 return whose SS LAR reports
  as 16-bit and that is not V86. The flat 23h is skipped before the check.
- Its base is the IRET frame minus 1000h plus the frame's page offset.
- `trap_return` executes the IRET on it after `LSS`.
- The client resumes with ESP[31:16]=0, as on Windows 95/98 and HDPMI.
- `isr_common` rebases a fault taken by that IRET onto the flat stack.

The GDT has twelve entries. The F0 protection probe expects that limit.
32-bit stacks, V86 and native tasks keep the ordinary IRET. Sources and
tests: [fx-irqstack validation](../validation/fx-irqstack.md).

**[F3]** DPMI clients run at CPL 3, IOPL 0, EFLAGS.VM=0, in the VM's address
space and LDT. `INT n` through the DPL 0 gates arrives as #GP(n*8+2) and is
decoded by the VM monitor (INT 31h services, virtual interrupts); `INT3`
and `INT 80h` use their DPL 3 gates and are delivered to the client's
protected-mode vectors 3 and 80h. `trap.c` routes every trap of a worker
whose saved frame is a client frame (`dosvm_client`) to `dosvm_trap` before
the native fault and syscall paths, after acknowledging hardware IRQs; a
DPMI client never reaches `syscall_dispatch`. Kernel-mode debug traps caused
by a VM's DR0–DR3 watchpoints are dismissed with RF; the debug registers are
loaded per VM by the same switch hook.

**[F3]** `v86_enter` copies a 92-byte V86 frame when EFLAGS.VM is set and a
76-byte ring-3 frame otherwise; the VM worker re-enters after every mode
change. Every client frame passes `dpmi_frame_check` before the kernel IRET.

### fx-4b amendment: DOS system image check (2026-10-23)

Operation 17 (`CIUKI_DOSVM_IMAGE_QUERY`) preserves version 1, size 136 and
all offsets. Only version and size are inputs; every other byte must be zero
(EINVAL), other versions return EOPNOTSUPP. It needs no VM or management
capability and changes nothing. It returns `state` 0 `UNCHECKED` (not
verified this boot: CREATE verifies synchronously as before), 1 `VERIFYING`
(the background check of `C:\SYSTEM\DOS\UNIFIED.IMG` is armed or running),
2 `VERIFIED`, 3 `MISMATCH` (the image does not match `UNIFIED.SHA`; CREATE of
a DOS window refuses with EIO) or 4 `FAILED` (`reason` = positive errno);
`changed` is the progress in per mille. A launcher polls it before CREATE,
shows the progress and keeps serving its window; a VERIFYING answer makes
the check urgent (no pacing, normal class). A CREATE issued during the check
waits for it inside the kernel (EINTR if the owner stops) and reuses its
result. Design: `dos-dpmi-contract.md`, fx-4b section.

### F3-44 virtual IF and hardware ISR obligations (2026-10-19)

CPL 3, IOPL 0 clients execute with physical IF set. CLI/STI trap, but
POPF/IRET silently preserve physical IF and IOPL. Consequently the monitor
MUST NOT infer virtual IF from an arbitrary physical EFLAGS.IF snapshot.
The host CPU replay MUST preserve IF/IOPL between instructions too, so a
PUSHF following an IF-clear POPF sees the same physical flags as hardware.

On every monitor entry and before IRQ delivery, reconcile the hardware ISR
records against the actual guest context. The host HLT/INT FE return remains
the immediate path that restores the complete interrupted context. F3-45
supersedes the consumed-frame inference: outside those stubs, only the exact
saved mode, CS:EIP and SS:ESP retires that IRQ and nested continuation
records. Preserve the actual guest registers and restore virtual IF from
the interrupted host record. An edited target or a stack pointer at or above
the constructed frame MUST NOT prove return: a flat-model client's single
selector can cover several private stacks, including higher addresses used
by a still-running handler. DOS/4GW also interposes its own stack switching.
Keep the allocator below a still-live host stack with `dpmi_lock_below` after
an exact return. Exact return to an interrupted V86 DOS prompt MUST leave
no outstanding IRQ record.

At IRQRET, if the top record is not the current client's hardware PMINT,
use the newest hardware continuation belonging to that client and retire
all records above it. Close each measured ISR once and restore only the
host-owned saved context. Count these late returns and emit their protected
diagnostic at most once per second per VM. With no matching hardware
continuation, IRQRET MUST still fault; SOFTRET MUST still match a software
PMINT. No guest-supplied return frame grants authority to invent a saved
context. Research and regressions: `f3-42-guest-isr-latency.md`, F3-45.

A hardware ISR obligation expires after 50 ms even without return proof.
Its duration is closed once; it no longer blocks ordinary-code IF recovery
or deferred diagnostics. Retain its continuation until a proven return or
the normal trampoline, so a late return still restores the right context.
Neither exact return nor expiry acknowledges the virtual PIC: guest EOI,
masks, priorities and STI shadows continue to determine eligibility.

Verified saved-image TF, as used by Windows 95, and checked POPF/IRET
retirement remain the preferred IF evidence. For an unobserved restore,
an eligible pending IRQ outside a live hardware ISR starts a grace period.
Software handlers, exception frames and callbacks also exclude recovery;
their host return restores the suspended IF state.
Every trapped CLI or DPMI 0900h disable restarts that period, including when
virtual IF is already clear. After two 1 kHz ticks (more than 1 ms) at an
ordinary PM client boundary, the monitor assumes IF enabled. A host stub or
halted client is excluded. Recovery tracing is capped at 4096 instructions;
exhausting that cap stops tracing and waits for the time bound, rather than
enabling IF early. A late armed TF image retains its owner until consumed.
This bounded fallback is a compatibility policy, not proof of a POPF or a
guarantee that a client can hold virtual CLI indefinitely.

Primary sources rechecked before implementation:
[Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
Vol. 2 POPF/IRET and Vol. 3 interrupt/debug handling; Intel's
[80386 POPF reference](https://pdos.csail.mit.edu/6.828/2005/readings/i386/POPF.htm);
[DPMI 0.9 sections 2.3, 2.4.1 and 3.1.2](https://www.phatcode.net/res/262/files/dpmi09.html);
and [Microsoft's Windows 95 saved-TF account](https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281/).
The latter describes Win95 DOS sessions, not NT NTVDM. Repository comparison
and the corrected host baseline are in
[`f3-42-guest-isr-latency.md`](../validation/f3-42-guest-isr-latency.md).

#### fx-raptorkbd amendment: traced CLI regions and the STI window (2026-10-31)

- **Traced regions keep IF clear.** The time bound stands for a restore
  the monitor could not observe. When every instruction since the client's
  own trapped CLI has been observed (each one a retired recovery step, or a
  trap at the very boundary the client was resumed at), no POPF/IRET can
  have restored IF. The monitor then does not force virtual IF for the
  first 64 recovery steps of that wait (`DPMI_IF_TRACE_STEPS`), whatever
  the elapsed host time. The proof ends at an instruction run unobserved, a
  lean exit, a mode switch, a handler or callback frame, or an armed image
  (which is not stepped); the 2 ms bound then applies as before. A traced
  region longer than 64 steps also meets the bound, so its stepping cost
  stays about what the bound already allowed. DPMI 0900h does not start a
  proof.
- **STI window.** A virtual IRQ that is already deliverable when a PM STI
  traps is taken after the next instruction (Intel SDM Vol. 2B, STI). The
  monitor single-steps that instruction with its own TF (the t23-dosperf
  shadow step, under the same `return_step_safe` rules: never across
  PUSHF, POPF/IRET, an SS load, INT or a far transfer), and the BS trap
  delivers the IRQ. Before, it waited for the next exit, which in a tight
  `_disable()`/`_enable()` loop is the next CLI.

Evidence and sources: Raptor's Choose Difficulty dialog lost Enter when
IRQ 1 was forced between `SWD_Dialog`'s read and clear of `lastscan`;
[`fx-raptorkbd.md`](../validation/fx-raptorkbd.md).

## Power control amendment: system call 73 (2026-10-12)

Syscall **73**, `CIUKI_SYS_POWER`, takes B=action and returns a
non-negative value or a negative errno. No other number changes. Constants
are in `ciuki/abi.h`; the SDK wrapper is `int ciuki_power(uint32_t action)`
in `ciuki/power.h` (`-1` with errno on failure).

| Action | Value | Semantics |
| --- | --- | --- |
| `CIUKI_POWER_REBOOT` | 1 | Flush storage, then `kernel_reboot()` (8042 reset pulse, then triple fault). Does not return on success. Amendment fx-t34-reboot (2026-11-10): before the final flush the display acceleration attempts are settled (no new attempt BEGIN, a 3D qualification in progress cancelled, at most 2 s); past the storage stop a 20 s restart watchdog on the timer interrupt bounds every later stage, each stage (`netlog`, `bootstat`, `dos-display`, `display`, `network`, `audio`, `usb`, `disk`) first writes a durable `[power] shutdown stage=<name> kind=<reboot\|off>` black-box record, a restart stops the display accelerator, and `kernel_reboot()` writes the CMOS shutdown status byte 0, then the qualified hard reset (0CF9h, PCIRST#) first, then the 8042 pulse, then the triple fault. The next boot logs `[power] previous shutdown stopped at stage=...` (`docs/validation/fx-t34-reboot.md`). |
| `CIUKI_POWER_OFF` | 2 | Flush storage, then ACPI S5 soft-off. Returns `ENOTSUP` when no soft-off method was found and `EIO` when the S5 write left the machine running after 2 s; in both cases storage is already stopped and the caller shows "It is now safe to turn off your computer". |
| `CIUKI_POWER_QUERY` | 3 | Returns `CIUKI_POWER_CAN_REBOOT` (1) and, when ACPI soft-off was found, `CIUKI_POWER_CAN_OFF` (2). No side effect except the one-time table parse. Amendment fx-hlautorun (2026-11-02): after a refused REBOOT/OFF, bits 8-15 name the refusing component (`CIUKI_POWER_COMPONENT_*`: STORAGE 1, NETWORK 2, AUDIO 3, USB 4, DISK 5, PROVIDER 6) and bits 16-23 its instance (the ATA channel of DISK); each REBOOT/OFF attempt clears them (`power-policy.md`). |
| `CIUKI_POWER_FORCE_REBOOT` | 9 | T23 c42f556e (2026-10-25): the forced end of a shutdown that cannot finish, after the user's explicit choice. Never waits for the orderly sequence, a lock or a program: at most 3 s of best-effort flush through the bounded suspend-flush worker (`storage_sync_bounded`), then `CIUKI_POWER_UNCERTAIN`, then `kernel_reboot()`. Allowed while an orderly REBOOT/OFF is still running on another thread. Returns `EBUSY` (UNCERTAIN latched, resources kept, reset-button message in the desktop) when device DMA could not be stopped and no qualified hard PCI reset exists or it did not take; otherwise it does not return. |
| `CIUKI_POWER_FORCE_OFF` | 10 | As FORCE_REBOOT (flush, then a bounded 2 s device fence: the platform's suspend-capable stop through `power_source_quiesce_dma` for network/audio/USB, then the terminal ATA storage fence `ata_power_quiesce`: submissions refused, bus mastering and interrupts stopped or revoked, empty channels fenced without a status read), then the provider's **forced** soft-off entry (`power_source_soft_off_forced`) only when the fence proved every native DMA/IRQ owner stopped (emergency latch, `power_source_mark_emergency_stopped`; the orderly proof stays strict and never accepts it): `EBUSY` when the fence failed or timed out (the user turns the machine off with its power button), `ENOTSUP` without a forced soft-off entry, `EIO` if the machine stayed on. FORCE_REBOOT with a failed platform fence (DMA unresolved) writes only the qualified 0CF9h hard PCI reset and otherwise returns `EBUSY` with every resource kept (the user presses the reset button); a failed disk proof alone (bus masters stopped or revoked) still resets through the 8042 pulse. Volumes left dirty are checked by ScanDisk at the next start. |

**Authority.** Only the process whose PID is the supervisor's live desktop
(`supervisor_desktop_pid()`, the `/Programs/desktop` spawned by PID 1 with
`desktop=true`) may call it; every other caller gets `EPERM`, including
queries. Unknown actions give `EINVAL`.

**Storage.** REBOOT and OFF call `storage_sync()` (boot log shutdown, then
`storage_shutdown`) when writable storage is mounted and running. A failure
is returned unchanged before any power action: `EBUSY` while any process
still has a file open on a FAT volume (the desktop closes its applications
and DOS windows first), or the flush error. A FAT volume left dirty mounts
read-only on the next boot (`FAT_RO_DIRTY`), so no power action follows a
failed flush. Since 2026-10-25 (T23 c42f556e, review P1-1) every preflight
wait of `storage_sync()` is bounded by `storage_shutdown_wait_ms` (5 s) and
a timeout is the same `EBUSY` refusal (`vfs-storage-contract.md`); the
desktop runs the call on a worker thread and, when it has not returned after
15 s, offers Force, whose second press is `CIUKI_POWER_FORCE_*`.

**ACPI soft-off.** Once per boot (on a normal boot right after the desktop
bootstrap, otherwise at the first QUERY or OFF) the kernel reads, through
cached `vmm_map_mmio` windows, the RSDP the loader recorded
(`acpi_rsdp_phys`), the RSDT (or, when absent and the RSDP revision is 2 or
more, the XSDT with entries below 4 GiB), the FADT (`FACP`, at least 116
bytes) and the DSDT, verifying each signature, length (DSDT at most 256 KiB)
and checksum. From the FADT it takes PM1a_CNT_BLK (offset 64) and
PM1b_CNT_BLK (68), or X_PM1a/X_PM1b_CNT_BLK (172/184) in SystemIO space when
the legacy field is zero, SMI_CMD (48), ACPI_ENABLE (52) and DSDT (40, or
X_DSDT at 140). In the DSDT AML it looks for `Name(_S5, Package)` or
`Name(\_S5, Package)` (NameOp 08h, optional RootChar 5Ch, PackageOp 12h) and
reads the first two elements as ZeroOp, OneOp or Byte/Word/DWord constants
of at most 7. OFF then, if SCI_EN (PM1 control bit 0) is clear and the FADT
names SMI_CMD and ACPI_ENABLE, writes ACPI_ENABLE to SMI_CMD and waits up to
3 s for SCI_EN; writes SLP_TYPx (bits 10-12) with SLP_EN clear, then
SLP_TYPx | SLP_EN (bit 13), to PM1a and, if present, PM1b. No AML method
(`_PTS`, `_GTS`) is executed. The parse result is logged once on serial and
in the boot log (`[power] acpi soft-off ...` or `... unavailable: step=`).
APM is not used.

Sources checked on 2026-10-12: FADT offsets, Linux
[`include/acpi/actbl.h`](https://raw.githubusercontent.com/torvalds/linux/master/include/acpi/actbl.h);
PM1 bits, Linux
[`drivers/acpi/acpica/aclocal.h`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/aclocal.h);
two-write sequence, Linux
[`drivers/acpi/acpica/hwsleep.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/hwsleep.c)
`acpi_hw_legacy_sleep`; AML opcodes, Linux
[`drivers/acpi/acpica/amlcode.h`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/amlcode.h);
QEMU [`hw/acpi/core.c`](https://raw.githubusercontent.com/qemu/qemu/master/hw/acpi/core.c)
`acpi_pm_cnt_write` (SLP_EN with SLP_TYP 0 requests a guest shutdown; SCI_EN
is not tested) and
[`hw/i386/acpi-build.c`](https://raw.githubusercontent.com/qemu/qemu/master/hw/i386/acpi-build.c)
(`_S5` = Package(4){0, 0, 0, 0}); SeaBIOS
[`src/fw/paravirt.c`](https://raw.githubusercontent.com/coreboot/seabios/master/src/fw/paravirt.c)
sets the PM base to 0x600 when QEMU provides `etc/table-loader`, so the
QEMU FADT reports PM1a_CNT 0x604. The T23 tables were not read: its values
come from its own FADT/DSDT at run time and are recorded by the log line
above. Host test: `tests/host/power_test.c` (QEMU-shaped and ICH-shaped
fixtures, refusals).

**Amendment (f1-110 with f1-121, staging integration 2026-10-23).** OFF no
longer parses tables or writes PM1 registers itself. After the storage flush
and native device quiescence (QUERY then reports `CIUKI_POWER_STOPPED`, 4; a
failed proof after irreversible progress reports `CIUKI_POWER_UNCERTAIN`, 8)
it calls the one soft-off provider of the kernel's `ciuki/power_source.h`:
ACPI S5 (`_PTS(5)`, evaluated `\_S5`) on the ACPICA power worker, or APM 1.2
Set Power State Off on pre-ACPI machines. `CIUKI_POWER_CAN_OFF` reflects that
provider. B=`CIUKI_POWER_STATUS` (4), C=record, D=756 copies the cached
`ciuki_power_status` record without firmware calls; `provider` names ACPI (1),
APM (2) or none (0). Details: [`acpi-events-power.md`](acpi-events-power.md).

**Amendment (fx-acpioff, 2026-10-26).** A third soft-off path exists behind
the same call: the ACPI S5 register fallback (`core/power_acpi_s5.c`,
[`acpi-events-power.md`](acpi-events-power.md) "ACPI S5 register
fallback"). OFF and FORCE_OFF consult it only when no active provider is
qualified for Off, or after the active provider's Off returned; it writes
SLP_TYPx|SLP_EN from a bounded read-only parse of the FADT and the `\_S5`
package (DSDT, SSDTs, or the inventory's evaluated value) after the same
latch, with the SCI_EN handshake when needed and no AML. `CIUKI_POWER_CAN_OFF`
is set when either the provider or the fallback is qualified. `ENOTSUP`
from OFF after STOPPED now means "no soft-off method on this computer" and
the desktop shows the safe-to-turn-off screen without an error code;
`EIO` (a method left the machine on) still names its error.

**Amendment (f9 Setup authority, staging merge 2026-10-23).** In Setup mode
(`setup=1`, `core/setup_mode.c`) the process holding the supervisor's
non-inherited Setup capability may also call 73, besides the live desktop;
the capability without Setup mode, or Setup mode without the capability,
still gives `EPERM`. Setup's restart and shutdown take exactly the path
above: storage flush, native device quiescence, the stopped latch, then
`kernel_reboot()` for REBOOT or `power_source_soft_off()` (ACPI S5 or APM Off)
for OFF. Host test: `tests/host/power_runtime_test.c`.


### f1-23 display ABI amendment

Syscall **74**, `CIUKI_SYS_DISPLAY`: EBX=CIUKI_DISPLAY_QUERY (0), ECX points to
`ciuki_display_info` (612 bytes, version=1 and size=612 supplied by caller),
or EBX=CIUKI_DISPLAY_SET (1), ECX is a uint16 mode id encoded in u32. EDX,
ESI, EDI and EBP are zero. The mode entry is 12 bytes. Query is public; set
requires the live supervisor desktop PID and exclusive display descriptor.
The `<ciuki/display.h>` wrappers return 0 or negative errno directly.
The original syscall-67 layout/function remain binary compatible under the
C record name `ciuki_framebuffer_info`; framebuffer lease generation conveys
no mode-setting authority. Reading exactly four bytes from the owner's display
fd returns its current nonblocking u32 mode-change counter. Complete successful
presents with the active lease generation acknowledge the 10 s switch watchdog.
See the [f1-23 acceptance amendment](f1-acceptance.md#amendment-f1-23--display-inventory-and-runtime-vbe-modes-2026-10-12)
for the precise structure, validation, firmware transaction and qualification.

## F2-39 amendment — launch diagnostics (2026-10-12)

Additive syscall 75, `LAUNCH_MARK`: `ebx=event`, `ecx=pid`,
`edx=click_us_low`, `esi=click_us_high`, `edi=ebp=0`. No wire record,
no change to desktop messages or process-list records. The F1-23 integration
keeps its specified display call at 74 and moves the new launch diagnostics
call from main's provisional 74 to 75; rebuild the SDK and diagnostic clients
with this merged header.
The SDK wrapper is `ciuki_launch_mark(event, pid, click_us)`.

Events: STATUS (0), BEGIN (1), CONFIGURE (2), DAMAGE (3), FRAME (4). STATUS
requires pid/timestamp zero and returns 1 when the console is verbose, 0 when
quiet. BEGIN requires pid zero and a CLOCK_MONOTONIC timestamp in microseconds
no later than the current clock. It records the click for the next spawn; even
a rejected or cancelled spawn consumes it. The other events require timestamp
zero and the PID of a direct child of the supervisor's desktop. Only that
desktop may issue markers (EPERM otherwise); unknown or unrelated PIDs give
ESRCH, invalid arguments/stage order EINVAL. Quiet mode accepts authorized
markers without collecting or emitting diagnostics.

CONFIGURE is marked after the initial committed configuration is queued. DAMAGE
is marked after the first valid initial damage message. FRAME is marked after
the desktop successfully presents all dirty regions containing that frame.
Duplicate stages do not reset times or emit duplicate launch records. A failed
present leaves FRAME pending. Minimized/collapsed windows wait for presentation
after restoration. Native surface mapping is timestamped by the kernel.

Kernel timestamps use an atomic PIT tick snapshot, expressed in microseconds
with 1000 us resolution. Wall-clock corrections cannot change them. Verbose
records identify the name and PID: `[launch-stage]` on ELF completion, `[launch]`
on first presentation, `[launch-detail]` for surface/configuration/damage/#PF,
`[launch-io]` for volume payload and physical cache-miss requests, and
`[launch-image]` for immutable ELF snapshot reads. All times are absolute
CLOCK_MONOTONIC timestamps; total_us is first_frame_us minus click_us.
Volume read_bytes counts returned payload bytes, including the entire immutable
ELF snapshot once, and excludes RAM snapshot copies. Physical disk_bytes includes
metadata and cache misses only. read_max/disk_max/image_max are requested bytes
per operation at the respective layer, not throughput. Successful physical
requests are counted; a failed request does not claim bytes transferred.

This is diagnostic N-class work: markers never wait or allocate. Serial emission
uses the existing klog sinks; launch timestamps are captured before emitting
the record. Counters stop at FRAME. No launch output is emitted in quiet boot.
Sources, host evidence and pending T23 qualification:
`docs/validation/f2-39-app-launch-latency.md`, `build/codex/f2-39-report.md`.


## F2-41 amendment — read-only devices (2026-10-12)

Call 76 `DEVICES`: `ebx=output`, `ecx=34696`, other argument registers
ignored. The SDK `ciuki_devices(struct ciuki_devices_info *)` supplies the
extent. The first two caller words must be version 1 and size 34696.
Returns 0 on success, EINVAL for an unsupported extent/version/size,
EFAULT for an inaccessible/overflowing full readable and writable range,
or EAGAIN if resource quarantine changes the generation during both bounded
snapshot attempts. The output is a pointer-free pack(4) record. Counts never
exceed 64 devices, 16 drivers and 64 leases; resource lists stop at 8.
Unfilled array slots, unused bytes and string tails are zero. The target
layout has literal expectations in `tests/host/abi_layout_test.c`.

Device states are ready (0), absent/inactive (1), quarantined (2),
firmware-first (3). PCI identity alone never proves a native binding. Lease
states preserve the registry's firmware (0), claimed (1), active (2),
quiescing (3), released (4), quarantined (5), discovered (6); released
leases are omitted. Resource types are I/O (0), IRQ (1), ISA DMA (2), memory
(3), with start inclusive/end exclusive. UNKNOWN_SIZE (bit 0) has end=start
and conveys a PCI BAR base without an extent. TRUNCATED (bit 0) in the
snapshot means device/PCI discovery reached a bound; in a device record
it means additional resources are omitted. CPU vendor/brand/family/model,
uptime milliseconds and current boot policy are read-only metadata.

N-class: no allocation, waits, hardware I/O, BAR sizing, probing, activation,
lease changes or quarantine recovery. A private static buffer follows call
70's UP non-preemptible-kernel rule. Registry capture holds a short IRQ lock;
CPUID and formatting run after restoring interrupts. Static snapshot storage
is approximately 38 KiB including its private registry copy. See
[device-manager.md](device-manager.md) for sources and Control Panel behavior.

### F3-20 amendment — DOS window full-screen command (2026-10-14)

Call 72 keeps its 136-byte version-1 command and existing owner delegation.
Operation 9 (`CIUKI_DOSVM_FULLSCREEN`) takes `focused=1` to enter, or zero to
return; entry requires the focused DOS window and a restorable desktop grant.
Operation 10 (`CIUKI_DOSVM_BACKGROUND`) takes `focused=1` for pause on Alt+Tab,
or zero (default) for continued windowed execution. All other input/output
fields must be zero. STATUS.changed gains bits 4 (full screen), 8 (suspended)
and 16 (entry refused, positive errno in reason). STOPPED and launch-failure
reasons retain precedence. There is no physical-address, arbitrary-port or
firmware entry in the native ABI. The kernel retains the window's surface and
binding across ownership changes. Physical access ends before VM destruction.

The kernel input filter consumes Alt+Enter and full-screen Alt+Tab make,
repeat and break edges. It routes full-screen keys and relative PS/2/USB mouse
reports directly to the existing virtual 8042/INT33h devices. A returned session
resynchronizes desktop input; Alt+Tab additionally supplies a balanced desktop
switch chord. Re-focusing or requesting full screen resumes a paused session.
The dated F3-20 amendment in `device-firmware-ownership.md` defines the precise
VGA/firmware authority and the hardware state readback limits.
### fx-dosfull amendment — graphics and Alt+Enter in STATUS (2026-10-27)

STATUS.changed gains two output bits; the 136-byte command is unchanged.
`CIUKI_DOSVM_GRAPHICS` (256): the guest display is in a graphics mode (an
active VBE mode, a BIOS graphics mode in BDA 0049h other than 0-3 and 7, or a
windowed VGA model in a graphics layout); computed in the STATUS call only.
`CIUKI_DOSVM_FULLSCREEN_HOTKEY` (512): the last full-screen entry or return was
the user's Alt+Enter through the kernel input filter; an entry by operation 9,
a mode-change, Alt+Tab, watchdog or stop return clears it, and a refused entry
leaves it unchanged. The DOS Box uses them to enter full screen at a program's
first graphics mode and to remember the user's choice per program
(`docs/design/dos-program-properties.md`, fx-dosfull).

## f5-03a — Win32 kernel transport freeze (2026-10-14)

The additive Win32 family is global call **96**, `CIUKI_SYS_W32`; native
0–5/16–77 retain their numbers and all existing ELF semantics; the number is
declared in a separate `enum ciuki_w32_syscall`, so `enum ciuki_syscall` is unchanged. 78–95 remain
unassigned here for F6. `EBX=record`, `ECX=exact size`, other argument registers
zero. The 16-byte version/size/operation/reserved header and fixed records in
`abi.h` are frozen by the dated f5-03a amendment of
[the personality contract](win32-personality-contract.md#f5-03a--kernel-record-freeze-and-research-2026-10-14).
Malformed transport uses -errno; authorized operations return NTSTATUS.
Core rows require Win32 personality; native service/display authority must be
assigned explicitly by later amendments. Fixed diagnostic size is 240 bytes;
i386 CONTEXT is 716 bytes, EXCEPTION_RECORD 80 bytes, x87 save area 112 bytes.
Win32 FS is GDT slot 9/selector 0x4B/base TEB/limit 8191. Native GS slot 7,
DOS LDT slot 8 and all previous selectors remain unchanged. SSE is enabled
only for Win32 with CPU FXSR+SSE; native ELF still observes #UD. Lazy state
transitions temporarily enable OSFXSR for XMM preservation. No native signal
record is extended. See the contract amendment for rounding, errors, safe
context restoration, loader handoff and emergency exception-stack semantics.

## f5-04 — Win32 objects, sections and service channels (2026-10-19)

This is additive to call 96. Native F2 numbers and record layouts do not change.
`ciuki/w32_objects.h` freezes the version-1 records below (all words/pointers
are 32 bits, alignment 4, no host pointer or compiler enum on the wire).
Header/version/size/reserved and zero output fields are validated before effects.
The transport returns NTSTATUS/native validation errors; successful transport
returns the Win32 operation result and last-error in `result`/`error`.
`ERROR_ALREADY_EXISTS` is a successful named-object open with a valid handle.

| Operation | Record size | Authority |
| --- | ---: | --- |
| 0x100 object create/open/close/duplicate/signal/query/timer | 72 | Live Win32 process; duplicate resolves source and target through process handles held by the caller. |
| 0x101 waits and signal-and-wait | 56 | Live Win32 thread; 0–64 handles (zero for SleepEx), optional own queue mask, retained object identities. |
| 0x102 APC queue/dispatcher registration/return | 40 | Win32; registration only in mapped builtin executable memory. Return requires an outstanding kernel-owned APC context. |
| 0x103 suspend/resume/get/set context | 40 | Win32, thread of the same process. Context requires the suspended user-return boundary; debug flags accepted with zero registers. |
| 0x104 posted/sent message/get/reply/status | 76 | Win32; reply tokens bound to the receiving TID; copied payloads limited to 64 KiB for WM_COPYDATA/WM_SETTEXT/WM_GETTEXT. |
| 0x105 create section | 48 | Win32; file handle retains a VFS description and its access/share metadata. |
| 0x106 map/unmap/flush view | 56 | Own Win32 views; offsets and requested bases aligned to 64 KiB. |
| 0x200 service registration/connect/accept/priority/focus/input | 40 | Native registration/accept only for a path-delegated service role; Win32 connect and own permitted priorities; focus/input only for the registered supervisor desktop. |

The 24-byte process-parameters prefix remains intact. Version 2 has size 32
and appends desktop and w32srv private F2 endpoint descriptors; UINT32_MAX
means absent. Missing services do not prevent PE startup. A later connection
returns ERROR_SERVICE_NOT_ACTIVE (1062) while the server is absent and can be
retried after registration. Only the exact `/Programs/desktop` started by PID 1
and `/System/Win32/w32srv` started by that supervisor desktop gain service
roles. A basename, arbitrary PID or inherited channel conveys no service role.
Native callers have no authority for core/object/context/memory operations.
F5-09B native CONNECT amendment (2026-10-19): endpoint slot 1 is the
registry (`W32_SERVICE_W32SRV`, wire service id 2; slot 0/id 1 is desktop).
The current supervisor desktop must retain its writable display grant to
CONNECT to that registry. Its exact `/Programs/control` native child gains a
private, nonregistrable launch role at spawn; CONNECT rechecks its parent is
that same live display-owning desktop. Basenames, user copies, descendants,
and other native programs receive error 5 and a `[win32] service` refusal
record. The private role conveys no core Win32 operations or desktop endpoint
access. Win32 CONNECT policy is unchanged; service channel inheritance and
re-registration/reconnect rules remain unchanged.

Both ends of a service channel are noninheritable. Channels keep existing
queue limits, description charges, donation and delivery hints. Win32 endpoint
links also consume one of the 8192 object credits; loss of either service drops
its links, without stopping clients. Restart permits fresh endpoints.

The f5-07A native `w32srv` payload protocol is version 1 in
`sdk/win32/include/w32/server.h`. It adds **no kernel operation** and does not
change these service records. The native owner registers service 2 and accepts
each authenticated PID/descriptor pair. Peers exchange exactly 256 payload bytes
per native message, with no descriptor attachments. `BEGIN`/`WRITE` carry
contiguous, acknowledged fragments of one copied request; `READ` pulls the
copied response. Each fragment carries version, transaction ID, kind, total,
offset and error (six u32 words), followed by at most 232 bytes. Totals are
bounded by `W32R_MAX`; malformed offsets, versions and lengths have no registry
effect. Server-side session PID comes from ACCEPT, never the request bytes.

Registry request/reply prefixes are 40 bytes with no pointers. UTF-8 key/value
names and canonical UTF-16LE string value bytes are converted in the A/W facade;
binary/NONE/DWORD bytes are unchanged. Paths are bounded to 4096 bytes, names to
255 Unicode scalars and 1020 UTF-8 bytes, values to 65536 canonical bytes. The
server serializes operations from all accepted channels. Disconnect flushes dirty
hives and closes the PID's registry handles/local atoms/windows. A reconnect
does not replay mutations with ambiguous completion. Deleted key handles return
1018 until close; registry handles belong to one PID and never alias a stale
handle after restart. Atom changes and the HWND high-water reservation are written before
publication as bounded checksummed deltas into the VFS cache, without fsync or
barriers (fx-q3resp amendment 1). Each delta contains only the changed atom or
reservation, not a directory copy. This survives a w32srv **process** crash;
power-cut durability for atoms is not required. Microsoft's
[GlobalAddAtom](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-globaladdatoma)
describes reference-counted strings in memory, surviving a client's exit.
Windows 98 atoms do not survive a system restart; CiukiOS's crash recovery is
an additional server-lifetime guarantee, not a power-failure contract.
The directory checkpoint remains lazy: changes mark it dirty, and it commits
once dirty for 2000 ms (`wr_tick`, in session-only servers too) or at `wr_flush`
(disconnect, orderly exit, profile switch and server stop). Only a successful
checkpoint permits journal compaction; journal capacity exhaustion refuses a
mutation without forcing a barrier. Failed checkpoints retry after 2000 ms.
No request truncates a file (fx-w32fix): on FAT an `O_TRUNC` of a non-empty
file publishes its entry, chain release and FSInfo with device barriers
(3-6 flushes in `tests/host/fs/test_w32srv_atoms.c`), so the former journal
reset after every checkpoint made the next atom wait on the disk; on image
a7530f8447db02dc each of user32's ten class atoms paid it and the first Win32
window missed `acc-desktop-cd`'s 60 s limit. `SERVICE.CRD` is therefore
append-only across checkpoints (replay skips records at or below the loaded
checkpoint; their sequence numbers keep rising) and a successful checkpoint
empties it only once it holds `WR_JOURNAL_COMPACT` (64 KiB) bytes. A checkpoint
rewrites an existing `SERVICE.CRS.<slot>` in place, with the same write, fsync,
marker, fsync order; the slot's CRC-checked declared length is the record and
later bytes are stale. A checkpoint thus costs its two fsyncs and an atom
request costs one cache write.
fx-w32fix round 2 (lead decisions 1 and 2, 2026-11-22): the checkpoint is due
2000 ms after the first unsaved change, postponed while requests keep
arriving until `WR_DIRECTORY_QUIET` (2000 ms) after the last one, and never
later than `WR_DIRECTORY_CAP` (10 000 ms) after the first change
(`apps/w32srv/directory.c` `due`; every request through `wr_dispatch`
counts). A burst of requests therefore pays at most one checkpoint (two
fsyncs on w32srv's only thread) per 10 s instead of one every 2 s; in
`tests/host/win32/registry_test.c` a change a second with a read between
them for 30 s costs 2 checkpoints instead of 10. A client's exit (`wr_exit`)
no longer commits: its window and local atom removals (the latter journaled)
wait for the lazy checkpoint, and a crash before it leaves the dead client's
records to the next server's reconciliation, which drops processes that are
not alive (`wr_reconcile`). Windows commits nothing at a process's exit.
A w32srv crash may lose window metadata changed since the last checkpoint;
it never loses an acknowledged atom, and an issued HWND or atom id is never
reused within the recovered server lifetime. The journal also preserves atom
reference counts, deletions and reservation boundaries across checkpoints.
The SYSTEM registry broker (sec-k06) applies the same lazy hive rule
since fx-acc4: requests leave hives dirty, and they commit after 2000 ms, on
RegFlushKey, on a profile switch, on an orderly stop and when the desktop ends the session (Log
Off, Restart, Shut Down: `desk_w32_flush` in `apps/desktop/desktop.c`
`logon_end`, before LOGON's power call), never after every request.
fx-w32fix round 2 (lead decision 2): no longer when a client link closes
(`rb_disconnect` -> `wr_exit`): ntdll keeps one link per process and a
Registry Checker call or a short-lived tool opens one per operation, so
every exit paid a write and two fsyncs per dirty hive. A user hive mounted
beside the primary one (fx-sshchk decision 3) stays loaded while a logon
session of its user is active (`authority.session_live`, kernel
SESSION_QUERY, re-asked at most once a second), not only while a link or a
handle of that user exists: Windows keeps HKEY_USERS\<SID> for the logon
session and unloads it at logoff
([UnloadUserProfile](https://learn.microsoft.com/windows/win32/api/userenv/nf-userenv-unloaduserprofile)).
An unused dirty mount is committed by the lazy flush (`rb_tick`) and only
then unloaded; under memory pressure unused mounts still go at once (commit
first). A hive commit rewrites an existing slot file in place (the same
write, fsync, marker, fsync order; `wr_hive.file_bytes`), instead of
truncating it: on FAT the truncation published its entry, chain release and
FSInfo behind device barriers on top of the two fsyncs. A slot may thus be
longer than its record: every CRG reader (`apps/w32srv/storage.c` `valid`,
`apps/sysrecovery/regcheck.c` `slot_valid`, `scripts/test/win32_inventory.py`
`parse_hive`) takes the CRC-checked declared length as the record and
ignores later bytes. Windows 98
does the same: "data is written to the registry when a flush occurs, that is,
after changed data has aged more than a few seconds, or when an application
intentionally flushes the data" (Windows 98 Resource Kit, chapter 31,
local extraction `build/rskt/wrkc31_4.htm`); Microsoft's
[RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
limits its guarantee to registry hives: production ntdll routes W32R_FLUSH
only to REGISTRY, and the session-only window server rejects that request.
RegFlushKey does not checkpoint the window directory. The same documentation
notes that the registry is flushed lazily and that a flush is expensive.
Orderly session end retains the session on a failed hive flush. The desktop
runs the RPC on a worker, retries at its 250 ms shutdown cadence, and after
5 s uses the existing busy dialog with Cancel and Force. A completed flush
from a canceled request cannot satisfy a new request. Only an explicit forced
transition bypasses this barrier. Registry broker SIGTERM/SIGINT retries at
1 s intervals; after 5 s it reports teardown pending and retains dirty state,
continuing paced recovery attempts until a flush succeeds.
fx-w32fix round 3 (lead decisions 1 and 2, 2026-11-22): a dirty hive's lazy
commit follows the window directory's rule (`wr_lazy_due` in
`apps/w32srv/registry.h`, used by `wr_tick` and `wr_hive_deadline` in w32srv
and in the registry broker): it is due 2000 ms after the hive's first
unsaved change, postponed while requests keep arriving until 2000 ms after
the last one, and never later than 10 000 ms after the first change. In the
broker every request counts (`rb_exchange` marks `wr_server.request_at`:
native, Win32 and Registry Checker requests alike). An installer's burst of
registry calls (Half-Life's setup: 315 requests on one link) pays one commit
per 10 s instead of one every 2 s; a Win32 write a second with a native read
between them for 24 s costs 2 commits instead of 8
(`tests/host/security/win32_broker_test.c` `w32fix_flow_cases`,
`tests/host/win32/registry_test.c` `hive_flow`). Registry Checker backups
(`RB_CHECKER_BACKUP`, `RB_CHECKER_DAILY`) no longer commit the hives and copy
their files inside the request. The broker copies the registry in memory on
its own thread between requests: the native roots' committed texts and the
Win32 machine hive as the committed slot record it stands for
(`wr_hive_image`: a clean hive's committed record, or the record its next
commit would write, so uncommitted changes made before the copy are in the
backup and later ones are not). One worker thread then reads the
configuration files, rotates the backups and writes and syncs the archive
(`rb_checker_begin`, `rc_capture_backup`). The request waits parked
(`rb_exchange` -EINPROGRESS) while every other link is served, and is
answered by the service loop when the job ends (`rb_parked_next`,
`rb_resume`; the loop polls every 50 ms while a job runs). LIST, BACKUP,
DAILY, RESTORE and FIX requests that arrive meanwhile queue behind the job in
arrival order, because they use the backup directory; STATUS is answered at
once. A requester that leaves does not stop the backup; its reply is
dropped. An orderly stop waits for the archive (`rb_checker_join`). Windows
saves a loaded hive from the registry's memory
([RegSaveKey](https://learn.microsoft.com/windows/win32/api/winreg/nf-winreg-regsavekeyw)),
and Windows 98's Registry Checker backs up the registry once a day into a
CAB in its Sysbckup folder (Windows 98 Resource Kit, chapter 27 "Restoring
the Registry" and chapter 31 "Using Registry Checker", local extraction
`build/rskt/wrkc27_3.htm`, `wrkc31_3.htm`).
fx-w32fix round 4 (lead decision 2, 2026-11-22): System Backup's export and
System Recovery's capture take the same in-memory copy, so neither commits a
hive nor holds other clients while its image is built or its set written.
The export's BEGIN (`RB_SNAPSHOT_BEGIN`) copies the registry on the broker's
thread when it is taken (`wr_hive_image`, the native roots' committed texts)
and runs as a Registry Checker job: the worker adds the configuration files
and builds the CRB in memory (`rc_capture_export`); BEGIN waits parked, behind
a running backup when there is one, and the service loop answers it with the
64-byte header (`snapshot_ready`: the commit-point identity check runs then);
READ and END are unchanged. System Recovery's CAPTURE no longer commits the
hives: its worker freezes ACCOUNT/OWNER and, while that barrier is held, asks
the broker's thread for the registry copy, which the service loop takes
between requests (`rb_background_step`, `rb_recovery_copy`; the loop polls
every 50 ms until it is given, and the worker waits at most 30 s); the worker
then builds the REGISTRY stream from it. Before, the worker read the hive slot
files while lazy commits rewrote them in place (round 2), so the stream could
hold a torn slot.
Window ALLOC and SET reject a mutation before publication when its serialized
checkpoint would exceed W32R_TEXT; atom changes, deletion, recovery and
reconciliation maintain the same running byte count.
Integer atoms remain 1..0xbfff, string atoms 0xc000..0xffff;
exhaustion fails rather than wrapping. Global atoms survive a client's exit;
local atoms are scoped to the accepted PID.

The server exposes `wr_flush` for orderly restart/shutdown integration. Native
SIGTERM/SIGINT flush before exit. Desktop startup, restart supervision and the
authorized virtual-restart sequence remain f5-09/f5-07B integration points; the
native executable cannot restart itself after SIGKILL. This checkout's f5-07A
host evidence does not qualify that desktop flow or FAT power-loss durability.

Handles encode an 18-bit generation and 12-bit slot, shifted left by two.
Generation zero and exhausted slots are unavailable; a closed generation never
wraps. A table has 4096 slots in 64 lazily allocated chunks. Names are UTF-16,
flat, case sensitive, at most 260 characters, with contract-defined prefix
stripping. Metadata uses the ledger-accounted kernel heap, while section pages
and COW credits use MM_USER_SHARED/MM_USER_PRIVATE and RAM commit promises.
Reference/handle/payload/backing counts are separately observable. Empty message
queues allocate no record array; posted records are charged to the target's
4 MiB personality-data budget and synchronous relay buffers to the sender.

Wait-all tests readiness and consumes its entire set in one UP publication;
wait-any consumes the lowest ready index. Wait enrollment retains objects and
PulseEvent satisfies enrolled waiters before resetting. Timeouts use the same
PIT millisecond epoch published in shared user data. Termination interrupts
blocked waits. APCs drain FIFO through a registered user dispatcher and a
kernel-owned original context; APC_RETURN resumes delivery until drained, then
restores that context. No kernel lock crosses a user callback. Suspend counts
stop threads only at return to user mode, never while holding a kernel lock.
A context request before that boundary reports busy and may be retried.

Sent-message relay uses an opaque token. SEND blocks for a reply; if the
caller receives a sent message, it returns WAIT_SENT and its outstanding token.
The user32 relay drains and dispatches sent records in user mode, replies, then
re-enters SEND with that token. This explicitly supports reentrant send chains
without invoking window procedures in the kernel. GET copies approved payloads
into a receiver-provided buffer and substitutes that VA for the sender's lParam.
The desktop protocol/window-procedure layer remains f5-09.

Sections retain backing independently of handles. Image identity includes the
file SHA-256 and fixed image base: identical EXEs/application DLLs at the same
base can share as well as builtins. Writable image/copy views reserve physical
COW credits at map time and copy bytes on first write, ensuring RAM commitment
without swap/overcommit. Pagefile data is zero-filled and populated on demand.
The clock/gate page has one shared physical backing. VirtualProtect preserves
private COW identity and refuses permissions beyond the view's maximum.

File sections share backing by retained VFS file identity, including separately
named section objects. Their aliases retain individual size/protection limits.
Mapped stores are immediately visible to other section aliases; flush/unmap/exit
write resident data through `file_io_locked` into f1-82's cache/barrier path.
Native file I/O first writes mapped data to that same cache; successful native
writes refresh resident section pages. Flush failure leaves a public view
mapped and retryable; exit logs its error before teardown. This does not claim
coherence with legacy direct FAT writers outside that native VFS boundary;
the common identity/range-lock work belongs to f1-84. The contracted departure
remains: a file may have writable shared views in only one process at a time;
private FILE_MAP_COPY views do not acquire that writer lease. Device durability
continues to belong to the VFS and is not invented by the view layer.

Research and host budget evidence: [f5-04 validation](../validation/f5-04-objects-sections.md).
The `w32-objects-qemu-t23` case is registered and deliberately unrun.

## F5-08 delegated presentation amendment (2026-10-19)

Call 96 carries copied operation `W32_DISPLAY=0x201`, the 80-byte record in
`ciuki/present_abi.h`. The desktop's accepted F5-04 endpoint authenticates its
Win32 client. Only the authorized desktop can grant/revoke an exact
PID/token/framebuffer-generation lease; the holder can present a pinned RAM
surface or update its palette/gamma. Games receive neither a display grant,
a framebuffer mapping nor call-74 authority. Revocation serializes with every
bounded native upload and drains WC writes before returning. Mode switches
retain the confirmed VBE transaction and rollback; no mutex crosses firmware.

The shared surface schema, conversion precision, palette/gamma damage rules,
mode-selection helper, lifecycle and f5-09 handoff are specified in
[f5-presenter-display.md](f5-presenter-display.md), including the inspected
primary references. Present pacing uses absolute 60 Hz software deadlines
rounded up to PIT milliseconds. Hardware vsync is not advertised. Existing
native XRGB surface calls and desktop protocol v1/v2 retain their layouts.

## f5-05B — PE startup and loader service amendment (2026-10-19)

The F2 syscall numbers and existing Win32 record layouts are unchanged. Call
96 (`CIUKI_SYS_W32`) gains these version-1 records in `ciuki/abi.h`:

| Operation | Bytes | Fields after the common 16-byte header |
| --- | ---: | --- |
| `W32_LOADER` (`0x107`) | 40 | action, path, source, bytes, address, flags |
| `W32_WORD` (`0x108`) | 32 | address, expected, wake, reserved |

`LOADER/OPEN` (1) takes a NUL-terminated path of at most 259 bytes, with all
other fields zero. It returns a read-only private raw-file snapshot in
`address/bytes`. The source is the existing immutable executable-snapshot
service through the VFS drive view; UNC/device namespaces are refused. Native
ELF file lookup is unchanged. The original EXE snapshot is retained during
spawn and handed to the loader on its first request for that exact image path,
so later writes to the disk file cannot change the process being started.
An empty file can be opened and receives the parser's named malformed-header
refusal. Snapshot buffers are released with VM_FREE/MEM_RELEASE.

`LOADER/IMAGE` (2) takes a readable, nonwritable snapshot in `source/bytes` and
returns a populated image-section view in `address`. Input address is zero or
the preferred base. Flags are EXACT (1), BUILTIN (2), DATAFILE (4). The kernel
pins the snapshot against protection/release changes while hashing/seeding.
EXACT prevents fallback placement; BUILTIN selects the existing builtin arena;
DATAFILE selects an independent application-arena view without user callbacks.
All image views use f5-04 section ownership and COW credits. Relocations, IAT
and TLS-index patches request write access only for the affected pages; ntdll
restores PE characteristics after binding. The kernel returns an existing seed
view only when its file digest, base and size match. No copy overwrites the
currently executing ntdll. `LOADER/UNMAP` (3) takes address only. Production
ntdll retains builtin views through user shutdown; kernel teardown frees them
after user execution has stopped.

`WORD` takes an aligned private user word and an expected value. With wake=0
it uses the native generation-keyed compare/enqueue wait; with wake=1 it wakes
all current waiters. Reserved is zero. Mismatch/interruption may return as a
spurious wake; the critical-section owner CAS is retried by user code. It adds
no successful credits and preserves unmap/reuse cancellation. Native callers
cannot use either new operation. Record copies, pinning, field validation and
NTSTATUS transport are the same as other Win32 calls.

An MZ candidate enters Win32 validation (including a DOS executable, refused
with 193); ELF retains its native path. Spawn maps the EXE first and the
`/WINDOWS/SYSTEM/ntdll.dll` seed, requires the executable
`CiukiProcessStart` export, constructs the kernel-owned TEB/PEB, v2 bootstrap
parameters/endpoints and stack, and publishes only after that preparation
succeeds. The bootstrap registers `KiUserExceptionDispatcher`, reads the
builtin manifest, constructs RTL parameters without parsing the command line,
installs static TLS, registers the running ntdll module, and starts the EXE
through the shared loader. The v2 block remains at PEB.SubSystemData for its
endpoint handoff. Loader failures after entry emit protected `[win32] load`
records and exit with the corresponding NTSTATUS; pre-entry failures return
through atomic native spawn rollback. This does not claim that user-mode
DllMain failures can be returned synchronously before the loader has run.

The builtin producer is `scripts/win32/builtins.py`, invoked by `make apps`.
`build_image.py` checks JSON metadata, SHA-256, PE bases/sizes, fixed version
resources, nonoverlap, and its byte-exact `BUILTIN.BIN` companion before image
mutation. Both manifests and all DLLs are included in the ordinary T1 payload
readback. The system view is `C:\WINDOWS\SYSTEM`. Placeholders retain version
0.0.0.0 and diagnose once per export/process with a noncontinuable not-implemented
exception. The Wine 10.0 audit's debug helper ABI is implemented independently;
no Wine Unix backend is introduced.

The added `w32-fixtures-qemu-t23` case selects five original executable
fixtures (SEH, nested SEH, TLS, imports/DllMain, packed code). It is written
and unrun. Synthetic fixtures use observer callbacks only in the host model.

This startup error boundary matches Microsoft's documented
[CreateProcess return behavior](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa#return-value):
a missing or failing DLL can terminate a successfully created child during its
initialization. The loader's status is observable through the existing process
exit/object path; adding a synchronous native spawn handshake would change that
boundary and is not required here.

W32_CONTINUE also supports plain RtlUnwind without a pending CPU delivery, and
unwind out of a handled noncontinuable exception. Ntdll owns SEH disposition
checks; the kernel always validates selectors, EFLAGS, addresses and floating
state and drops a pending delivery record when present. The pinned i386
[RtlUnwind implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/signal_i386.c)
uses the same NtContinue endpoint. Invalid privilege state remains fatal only
to the calling process. Stub diagnostics additionally have a process-wide
64-record kernel budget, preserving fatal load/crash diagnostics after that
budget is exhausted. Raw Wine debug text is not emitted into W21 records.

Amendment w32crash (2026-11-19, `docs/validation/w32crash.md`): W32_CONTINUE,
W32_RAISE and W32_CTX_SET no longer refuse a CONTEXT. As Windows' NtContinue,
NtRaiseException and NtSetContextThread (Wine 10.0
`dlls/ntdll/unix/signal_i386.c` `NtSetContextThread`), the kernel applies only
the parts `ContextFlags` names (each needs the CONTEXT_i386 bit) over the live
thread state, never loads debug registers, and forces what it owns: the flat
user selectors, EFLAGS (user bits = arithmetic, TF, DF, AC, ID; IF on), the
x87/SSE reserved fields (`context.c` `w32_context_merge`/`w32_context_sanitize`).
EIP and ESP are the program's: a bad one faults in ring 3 and is delivered as
an access violation. The earlier refusal ("invalid privilege state remains
fatal") killed programs whose RtlCaptureContext left stack bytes in the debug
fields (trial upd12f, `code=c000000d`). A 16-bit selector still never reaches
a PE continuation: it is replaced by the flat one (win16-subsystem-contract
option 3 stays rejected).

## f5-06 — kernel32 transport amendment (2026-10-19)

Global call 96 and every existing record retain their numbers and layouts.
`ciuki/w32_transport.h` now contains the unchanged f5-04 wire declarations;
`w32_objects.h` includes it and retains the private kernel object definitions.
The additive records in `ciuki/w32_core.h` are version 1:

| Operation | Bytes | Meaning |
| --- | ---: | --- |
| `W32_FILE` (`0x109`) | 72 | Drive path or Win32 file handle, copied buffer, access/share/disposition/flags, split offset, result and DOS error. Actions 1–19 are enumerated in the header. |
| `W32_SYSTEM` (`0x10a`) | 48 | FILETIME, physical-memory pages, process/thread termination, or current-thread exit. |
| `W32_PROCESS` (`0x10b`) | 72 | Image name, original command line, optional cwd, explicit double-NUL environment and byte count, inheritance and creation flags; process/thread handles and PID/TID returned after admission; optional startup record and returned-handle inheritance flags. |

Transport errors are NTSTATUS (negative errno for malformed/faulting transport);
API errors are in `error`, not disguised as successful results. Output words
must be zero on entry. File buffers contain either bytes, an 844-byte
`ciuki_w32_file_info` or a 120-byte `ciuki_w32_disk_info`. Names in these records
are VFS UTF-8; kernel32 converts CP1252 paths and results. Packed FAT calendar
fields are converted to FILETIME in user mode.

F5-12B amendment 4 appends `uint64_t file_id` at byte 832 and
`uint32_t volume_serial` at byte 840 to the file-info record. Its wire alignment
is four bytes on both the host adapter and i686; the original 832-byte prefix
is unchanged. All file-info producers and consumers use the new 844-byte size;
no action numbers, argument records or native F2 records change. Handle STAT
copies the FAT boot-sector volume serial from the mounted volume. Amendment 5
derives the file index from the owning short directory entry:
`((uint64_t)directory_first_cluster << 32 | entry_index) + 1`. The volume
serial supplies the volume part of the identity tuple; adding one reserves
zero for unavailable identities, including FAT16's fixed root directory.
Long names and 8.3 aliases agree, distinct live files differ (including empty
files), and closing/reopening with unrelated opens in between cannot change
the index. The recyclable cache serial remains internal to VFS page/handle
identity. A rename that relocates the owning entry changes the exported index;
a rename preserving that entry's location preserves it. FAT indices are not
persistent across renames or deletion/recreation, as Microsoft documents.
On unlink, a retained identity receives an independent session generation
tagged with bit 63 (outside FAT directory-cluster location indices), so a new
file reusing the slot differs from every retained unlinked file. That tag lasts
for the retained identity's lifetime; if its 63-bit sequence is exhausted the
query returns zero identity fields. These tags are not on-disk identifiers.
The identity lock protects the validity/mount-media generation check and both
output fields as one snapshot. Expired identities and quarantined volumes
return zero fields, including expiry between open and handle STAT.
Path-only STAT and enumeration do not acquire an identity. Providers without
a retained FAT identity, including device nodes, leave both fields zero; pipe
handles retain their existing unsupported handle-STAT error.

fx-ntfswrite round 4 amendment: file actions 25 `W32_F_FSCTL` (by handle;
`flags` = FSCTL_GET_COMPRESSION 0x9003C or FSCTL_SET_COMPRESSION 0x9C040,
`low` the COMPRESSION_FORMAT_* state to set, `result` the state read) and 26
`W32_F_COMPRESSED_SIZE` (by path; `low`/`high` the bytes a compressed or
sparse NTFS file holds, otherwise its size) follow `W32_F_WATCH_NEXT`; the
copied-record validator accepts actions 1–26. The file-info `attributes`
word of an NTFS object may carry FILE_ATTRIBUTE_COMPRESSED (0x800),
_SPARSE_FILE (0x200) and _ENCRYPTED (0x4000); NORMAL (0x80) only alone. The
native call 98 gains operation 4 `CIUKI_FILE_INFO_COMPRESSION_STEP` with the
40-byte `ciuki_compression_step` record, and `ciuki_dirent.d_flags` gains
`CIUKI_DIRENT_COMPRESSED` (2) and `CIUKI_DIRENT_ENCRYPTED` (4); see
`../validation/fx-ntfswrite.md`, "Round 4".

Kernel32 splits `file_id` into `nFileIndexHigh/Low` and copies `volume_serial`
to `dwVolumeSerialNumber` in `GetFileInformationByHandle`. This follows
Microsoft's [handle query](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getfileinformationbyhandle)
and [BY_HANDLE_FILE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/ns-fileapi-by_handle_file_information)
identity tuple; Microsoft notes that FAT IDs derive from the containing
directory/entry location and are not guaranteed stable over time. MCI refuses
file opens with a zero file index
as `MCIERR_FILE_READ`, even when the query succeeded, rather than comparing
unknown identities. A zero volume serial alone is valid when the index is
nonzero. This supplies the resource key for the nonsharable waveform/sequence
files required by [MCI_OPEN](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-open).

Existing VM/section/wait records
are reused without renumbering. `SYSTEM/TERMINATE_THREAD` with a handle queues
termination at a user-return boundary. Its private cancellation form uses
handle=0 and extra=TID within the caller's process, allowing CreateThread to
cancel a suspended initializer after handle admission fails. On admission of a
target in the caller's own process `result` returns the target TID (zero for
another process), so kernel32 can release the victim's in-process USER state;
the target never executes user code again. Other extra/input
output words remain zero. Native F2 processes cannot submit these records.

`W32_SNAPSHOT` (`0x10c`, 48 bytes) creates an immutable process/thread/module
snapshot or reads the first/next record of one kind. Its copied output record
is 552 bytes; kernel cursors advance only after successful publication. Snapshot
handles use the same generational table and CloseHandle teardown. Other-process
module lists may be empty. Heap snapshots are refused with error 120.

CreateProcess can hand off version-3 startup parameters (84 bytes, preserving
the version-2 prefix), scalar STARTUPINFO fields, inherited standard handles
and a copied title. Ntdll still accepts version 2 for existing launchers.
SYSTEM also provides yield, thread/process priority and priority query actions.
The existing F0-45 restriction on REALTIME_PRIORITY_CLASS is retained; this is
a pending contract discrepancy, not a claim of realtime-class parity.

The file description is retained across blocking I/O and shared by duplicated
handles. The native fd table is not used for Win32 opens. The existing VFS
provides sharing and aliases; F1-84's common byte-lock/delete ownership remains
unmerged and is not represented as an isolated Win32 lock registry.

The unrun `w32-kernel32-qemu-t23` case describes future guest evidence. Its
integration-pending annotation must be removed only when an executing probe is
provided and qualified. Host wrappers do not establish PE instruction execution.

The FILE OPEN record uses private flag bit `0x10000` for handle inheritance,
leaving the FAT read-only attribute bit independent. Other FILE actions assign
flags by action (for example positioned I/O and short/long path lookup).

### F3-63 CREATE: unified-only DOS

The existing 136-byte version-1 record retains its layout. On CREATE,
`launch.kernel` at offset 72 accepts historical values 0, 1 and 2; all map to
`CIUKI_DOSVM_UNIFIED` (2). Values 0/1 no longer select the classic/reference
kernel. Game 0 opens the unified interactive shell; 1–3 identify the catalog
entries. Unknown kernel/game values return EINVAL. The image contains only the
qualified unified fork, FreeCOM, SHARE, CIUKIDF.SYS and the existing tools/games.
The pristine FreeDOS conformance reference remains inside the host harness.

The native DOS Box reads expert configuration files and never writes them.
There is no DOS settings UI or intercepted settings key. Explicit legacy kernel
tokens are invalid configuration and use the unified pageable default. A
`--dos-kernel=unified` runtime assertion remains for the probe; other values are
refused. It does not persist anything. Private COW names retain game, kernel,
full base SHA-256 and fresh generation. Full-file verification is still required
on the first open of a content version; cached versions retain the sidecar check.
A bounded VFS counter watch prevents unrelated change-ledger eviction from
forcing another hash. STATUS adds `CIUKI_DOSVM_SHELL_READY` (32), an output flag
for the blocked shell with empty key queues; the native typist uses it before
each command line.

fx-pmwvesa (2026-11-27) defines "blocked": the shell (no EXEC record
outstanding, no DPMI client) waits for keyboard input when DOS announces it
with INT 28h, or when it blocks in the BIOS keyboard read (INT 16h 00h/10h).
RBIL 61, INT 28h (https://fd.lod.bz/rbil/interrup/dos_kernel/28.html): "This
interrupt is invoked each time one of the DOS character input functions loops
while waiting for input"; the FreeDOS kernel issues it only for functions
01h-0Ch (`kernel/chario.c` `read_char_sft_dev`), and FreeCOM reads its prompt
with INT 21h AX=0700h (`lib/cgetch.c`). The announced wait ends at the next
INT 21h call above 0Ch and at an EXEC boundary. HLT, INT 2Fh/1680h and the
monitor's count of empty INT 16h 01h/11h peeks are scheduling hints (Windows
98's idle sensitivity is a scheduling setting too, Resource Kit chapter 27):
they neither start nor end the wait. The peek count in particular is reached
between two lines of a batch, because with BREAK ON the FreeDOS kernel peeks
the console at the entry of every INT 21h call (`kernel/inthndlr.c`,
`kernel/break.c`). `CIUKI_DOSVM_PROGRAM_RETURNED` with `SHELL_READY` therefore
means that the armed command, a batch included, has finished: Windows 98
closes the window "after the batch file has finished" (Resource Kit chapter
25, Close on exit). Record: `docs/validation/fx-pmwvesa.md`.

fx-batchpause (2026-11-27) narrows "blocked" for a shell that announces its
state. DOS's announcement cannot tell the shell's prompt from a key wait
inside the command it runs: PAUSE, a (Y/N) question and the prompt are the
same character input call (FreeCOM `lib/cgetch.c` `cgetchar`: INT 21h
AX=0700h for all three) with the same INT 28h, so the armed command of a
batch "finished" at its first PAUSE after a program. The session shell, the
CiukiDOS FreeCOM fork (`third_party/freedos/unified/ciuki/patches/0003-freecom-shell-state.patch`,
`shell/batch.c` `ciukiShellState`), calls the monitor at three points:

| Register | Value |
| --- | --- |
| INT 2Fh AX, BX, CX | C149h, 4853h ("SH"), 0002h (the CIUKISH startup query is CX=0001h) |
| DH | 00h a command line was taken and runs; 01h the shell waits for an interactive command line; 02h a batch file started or ended |
| DL | batch files in progress (CALL nesting), 255 at most |
| Return | AX=0000h, nothing else changes; no guest memory is read or written |

The prompt announcement brackets the interactive read
(`shell/command.c` `process_input`, around `readcommand`); the batch
announcement follows `batch()` and the removal of a batch file's context in
`exit_batch()` (a FOR context is not a batch file). The monitor keeps the
announcements of the session shell only: with an EXEC record or a DPMI
client outstanding the caller is somebody's child and describes itself
(`dosvm.c` `dosvm_shell_state`). From the first announcement on
(`shell.aware`):

- `CIUKI_DOSVM_SHELL_READY`, the close of a window without the "still
  running" request and the retirement of the audio devices require the
  announced prompt as the wait in progress. A key wait of the shell inside a
  batch, or of one of its own commands, is a running command.
- `CIUKI_DOSVM_LAUNCH_FAILED` is decided at the prompt after the armed command
  line: no batch file, no EXEC and no frame. A key wait before that (PAUSE
  before the batch's first program, a program that reads before it draws)
  sets `CIUKI_DOSVM_VIDEO_READY` instead: the DOS Box must show the screen
  that asks.
- A batch file that ran no program reports `CIUKI_DOSVM_PROGRAM_RETURNED` at
  that prompt (no EXEC record exists to return; `exit_status` is not valid).

A shell that never announces (the pinned FreeCOM release binary of the
conformance reference, any other COMMAND.COM) keeps the fx-pmwvesa rule
unchanged. No flag, record layout or syscall number changes. Windows 98's own
shell announcement, the close-awareness calls of INT 2Fh AX=168Fh (RBIL 61,
https://fd.lod.bz/rbil/interrup/windows/2f168fdh00.html: "enable or disable
the system menu Close command for an application"), answers a different
question (may the window be closed without a warning) and is not implemented:
no program is told that it runs under Windows by this call.
Record: `docs/validation/fx-batchpause.md`.

CLOSE requests ordinary guest keyboard quit input while a program is running
and returns EBUSY, retaining the VM. The client declines the desktop close
request and continues forwarding input. Idle shell and stopped VM close use the
existing destroy path. Owner loss permits forced cleanup and records its reason;
private scratch deletion records the dirty state and cause. This does not add
cross-session save-file persistence to the existing private COW contract.

### F3-46 CREATE memory mode (2026-10-20, pending lead review)

The 136-byte version-1 record keeps its layout. On CREATE, `launch.memory` at
offset 80 (formerly the first reserved word of the union) selects the DOS
pool: `CIUKI_DOSVM_MEMORY_PAGED` (0, the default and the value of every
existing zero-initialized client) commits the 24 MiB XMS/EMS/DPMI pool and
backs it on demand, pageable under memory pressure; `CIUKI_DOSVM_MEMORY_LOCKED`
(1) backs the whole pool at creation and keeps it resident, the former
behaviour, for games that need it (the role of the Windows 98 PIF "XMS/EMS
memory locked" flags). Any other value returns EINVAL. The remaining seven
reserved words stay zero. The launcher stores the choice per game as an
optional second line `DOS memory=locked` of `/system/settings/dos-game-N.cfg`
(absent or invalid: paged). The f3-63 launcher reads it only when the kernel
line is exactly unified. There is no settings UI or command-line settings
writer. Changes apply on the next launch. Admission is unchanged.

### fx-pif CREATE limits and POLICY guest keys (2026-10-29, pending lead review)

The record keeps its 136 bytes. On CREATE the four words at offset 112, the
`damage` rectangle no CREATE took, are `limits` (`struct
ciuki_dosvm_limits`): `conventional_kb` (0 Auto = 640, else
`CIUKI_DOSVM_CONVENTIONAL_MIN`..`MAX`, 160..640), `ems_kb` and `xms_kb` (0
Auto, `CIUKI_DOSVM_LIMIT_NONE`, or 1..65535), `dpmi_kb` (0 Auto or 1..65535).
Anything else returns EINVAL; zero-initialized clients keep the earlier VM.
The conventional total is the VM's INT 12h and 0040:0013 size; the EMS, XMS
and DPMI words cap what each provider gives from the existing pool and what
its queries report. No cap, quota or admission grows. In the POLICY record
`guest_keys` takes the first reserved word (offset 80): `CIUKI_DOSVM_KEY_*`
(the Windows 98 PIF option bits 20h-800h) given to the program; other bits
return EINVAL and seven reserved words remain zero. The DOS Box fills both
from the program's PIF settings (`docs/design/dos-program-properties.md`).
## f5-16 — compatibility and diagnostics (2026-10-19)

The additive wire layouts are in `ciuki/w32_diagnostics.h` (kernel and SDK
copies are identical). Existing record layouts and syscall numbers remain
unchanged. All requests use version 1, exact size and zero reserved/output
words. The regular transport still pins/copies its request before effects.

| Operation | Bytes | Meaning |
| --- | ---: | --- |
| `W32_COMPAT` (`0x10d`) | 48 | action 1 hashes a readable original snapshot into 65 ASCII SHA-256 bytes and returns PE timestamp, image size and file size; action 2 copies the 800-byte shim settings exactly once before EXE/DLL callbacks. fx-peimage round 2: action 1's SHA-256 is empty (65 zero bytes) for a demand-paged image; action 3 (`W32_COMPAT_ATTRIBUTES`) fills the 2,072-byte `struct ciuki_w32_compat_attributes` (file size, TimeDateStamp, SizeOfImage, CheckSum, flags, up to 2,048 bytes of the RT_VERSION data) from action 1's sources, reading the headers and the version resource only. |
| `W32_LDT` (`0x10f`) | 40 | f5-19b P1: the Win16 host's LDT. Accepted only from the Win16 host of a group (otherwise `W32_STATUS_ACCESS_DENIED`, error 5). Action 1 CREATE (capacity 16–8,192, once per host, else error 183); 2 ALLOC the lowest free contiguous run of 1–256 entries, not present (error 8 when none); 3 FREE an allocated run (6 for an unallocated entry); 4 SET a raw 16-bit descriptor checked by `sdk/win16/rt/desc16.h` (S=1, DPL 3, data or non-conforming code, D/B=0 → error 50, L=0, non-empty extent inside [`CIUKI_W32_LOW`, `CIUKI_W32_APP_LIMIT`) mapped with read, plus write for writable data; P=0 stores a placeholder); 5 GET the words. Selectors are `(index << 3) | 7`. |
| `W32_WIN16` (`0x110`) | 92 | f5-19b P1: the blocking RUN call (action 1). The frame is validated against the live LDT (CS present non-conforming 16-bit code with EIP inside the limit; SS present writable 16-bit data with SP inside; DS/ES/FS/GS null or loadable, RPL 3; EFLAGS = (in & 40DD5h) \| 202h), the caller's flat frame is saved in the thread (one slot) and the thread returns to user mode in the 16-bit frame. Physical IRQs, #NM and resolved page faults resume the 16-bit code; every other trap ends RUN with `event` 1 (CPU exception: `vector`, `error_code`, `address` = CR2 for #PF), 2 (INT 80h, never a syscall) or 3 (a frame made invalid by an LDT change, re-checked before every return to 16-bit code), written into the record with the 16-bit state, and the flat frame comes back with EAX = 0. A failed copy-out, an LDT CS outside RUN or a GDT CS inside RUN terminates the host (`win16-run-copy-out`, `win16-outside-run`, `win16-flat-transfer`). |
| `W32_REPORT` (`0x10e`) | 48 | action 1 submits exception code/context; action 2 submits a refusal enum/error/module; action 3 copies the next 224-byte fault to the authorized native desktop; action 4 closes its crashed PID using the retained exception exit code; action 5 tags the calling Win32 process for virtual restart. fx-peimage round 2: kind 8 (`W32_REPORT_HARD_ERROR`, never an action) is the kernel's "insert the disk" prompt (code = `0xC0000013`/`0xC0000012`, eip = prompt id, offset = drive, valid = volume serial, registers[0] = serial known, exe, module = label); action 9 (`W32_REPORT_ANSWER`, desktop only: code = prompt id, base = 1 Retry or 2 Cancel, every other word zero) answers it, result 1 when a thread was waiting. |

Report actions 3/4 require the live delegated desktop PID; ordinary native
processes cannot consume another process's registers. Fault data contains no
pointers: kind, PID, TID, code, EIP, module offset, eight-bit stack-valid mask,
nine registers (EAX, EBX, ECX, EDX, ESI, EDI, EBP, ESP, EFLAGS), eight stack
words and two 64-byte name arrays. The kernel resolves the module through
bounded safe reads of the copied loader-list ABI. Unreadable/cyclic lists and
invalid/wrapped stack addresses cannot fault the formatter. A missing stack
word has value zero, a clear valid bit, and is displayed as `????????`.

An unhandled user-dispatcher report waits for desktop Close while that
desktop exists. Close stops the process with its exception code. An absent
desktop, full 16-record mailbox or emergency kernel failure still records
the fault and allows termination; diagnostics must not introduce a panic or
leave a permanently blocked task when its server dies. The native desktop
writes crash files on a disk worker, separately from dialog rendering.

Protected serial/boot-log formats (single logical lines):

```text
[win32] start pid=<decimal> exe=<escaped-title-path> pe=<8hex>:<8hex> shims=<canonical-name@version(parameters),...>
[win32] crash pid=<decimal> tid=<decimal> code=<8hex> module=<basename>+<8hex-offset> eip=<8hex> r=<nine comma-separated 8hex words> s=<2hex-valid-mask>:<eight comma-separated 8hex words>
[win32] stub DLL!FUNCTION pid=<decimal> tid=<decimal>
[win32] warning check=<reason-token> module=<basename> pid=<decimal> tid=<decimal>
[win32] warning pid=<decimal> suppressed=<decimal>
[win32] refuse <msi|driver|runtime|missing-dll|missing-export|invalid-image|no-server> pid=<decimal> module=<basename> error=<decimal>
[win32] exit pid=<decimal> code=<8hex> reason=<normal|crash|killed|restart> peak_commit=<bytes> peak_handles=<count> threads=<peak-live-count>
```

`r` order is the register order above. Title paths retain drive/separators;
nonidentifier bytes are escaped as underscores. Other strings are bounded
basenames or DLL/export/reason tokens. Debug strings, dialog text, registry
values and command lines never enter the protected diagnostic path. Stubs
are deduplicated by exact DLL/export per process, up to 4096 identities; their
budget is independent of the 64 warnings (including structural PE warnings). One aggregate
suppression record appears on exit. Fatal crash/refusal records are independent
of warning exhaustion. Start/crash records use a separate 1536-byte formatter
so the ordinary 256-byte log buffer cannot silently truncate their facts.

Peak commit is the high-water count of eagerly backed user pages in this
kernel, converted to bytes; reserved VA is excluded. Peak handles and live
threads survive subsequent closes/exits. Executable basenames for process
enumeration recognize both slash forms within the existing native name bound.

The desktop writes `C:\WINDOWS\CRASH\CRASH0.TXT` through `CRASH7.TXT`, replacing
the lowest persisted sequence. Fixed fields and names bound every file below
2 KiB (the contract permits 16 KiB); only the eight stack words are included.
Read/write failure leaves the protected record available and emits a fixed
warning. There is no memory-dump interface. The AppCompat grammar, reader,
writer authority and version/requalification rule are in
`docs/design/f5-16-diagnostics.md`.

### F5-10A: additive USER queue actions

Call 96 operations 0x101/0x104 retain their frozen record sizes (56/76 bytes)
and numbers. Existing actions 1–6 and zero-reserved waits keep their behavior.
`ciuki_w32_message_args.action` adds SELECT=7, MARK=8, CANCEL=9, NOTIFY=10,
QUIT=11 and START=12. SELECT takes an inclusive message range in
`message.message/wparam`, HWND in `message.window` (zero all, -1 thread-only),
and optionally a copied array of at most 256 HWNDs in buffer/bytes for child
filters. Input token bits are REMOVE=1 and SENT_ONLY=2; returned token is a send
reply token. Sent records precede matching posted records, then input. A peek
retains a posted record; sent dispatch always removes its delivery record.
A coalesced QUIT retains its latest exit code independently of range/window
filters and is never consumed by sent-only draining.

STATUS returns current QS classes in result, changed classes in message.wparam,
posted count in token, and clears changed classes selected by bits (zero retains
the old all-class status operation). MARK replaces synthetic bits selected by
message.wparam with bits. A nonzero tid can mark only another thread of the same
process: USER uses this to wake a UI thread after routing a v3 event from its
shared channel. Kernel node counts remain independent of synthetic classes.

START allocates the same copied relay as SEND and returns immediately with its
token. POLL_REPLY retains WAIT_PENDING/WAIT_SENT continuations, and clears token
only when a completed reply is consumed. This avoids confusing an application
LRESULT with those continuation values. CANCEL disposes the calling sender's
pending token; an already delivered receiver cannot reply into freed storage.
NOTIFY sends asynchronously and releases its relay on reply/receiver teardown.
Copied pointer payloads remain limited to SETTEXT, GETTEXT and COPYDATA; the
USER COPYDATA encoding is two u32 metadata words followed by counted bytes.
Other documented pointer-bearing messages are rejected across processes.

Wait reserved bit W32_WAIT_NEW_INPUT=1 selects changed-and-still-present QS
classes; zero keeps existing unread-input behavior. USER selects zero for
MWMO_INPUTAVAILABLE, bit one otherwise. Handle and queue readiness are still
acquired atomically by the production kernel wait path. No native syscall was
added, renumbered or widened.

### F5-06 Amendment 1 additive operations

CIUKI_SYS_W32 (96) keeps its number and record sizes. W32_FILE adds actions
20/21 (LOCK/UNLOCK): low/high are the 64-bit offset, bytes/share the 64-bit
length, flags bit 0 fails immediately and bit 1 requests exclusive access.
Synchronous file completion applies to locks as to OVERLAPPED I/O.
W32_SYSTEM adds actions 10/11 (READ_MEMORY/WRITE_MEMORY): handle must name
the caller, low/high are source/destination VAs, extra is byte count;
result is the copied count. Both complete spans are pinned before mutation.
There is no native F2 syscall or record change.
The private w32srv v1 protocol keeps COMPAT (23), adds
PROFILE_ACQUIRE/PROFILE_RELEASE (24/25), and preserves the clipboard block at
0x100 and WINDOW_CLASS (0x109). Profile requests use empty path/name and no
payload. Authenticated PID owns the global INI
update lease; contention is ERROR_BUSY, foreign release ERROR_ACCESS_DENIED,
and disconnect/death releases ownership. All kernel32 and advapi32 fragments
share ntdll's recursive per-process transport lock and request sequence.


## F6 extension: IPv4 sockets and readiness (approved 2026-10-20)

Directive f6-10 assigns native calls 78–89; call 90 is reserved for the later
configuration service and currently returns ENOSYS. Calls 75–77 and W32=96
retain their assignments. f6-16 adds getentropy=91; Amendment 1 keeps 90
reserved ENOSYS and uses the existing /dev/net status query. The normative
register table, layouts, constants,
validation order and closed error sets are in
[network-contract.md](network-contract.md#approved-extension-syscalls-7890-2026-10-20).
The `ciuki/abi.h` records are shared with the SDK and checked by the i686
layout dump and independent literal oracle. All unused argument registers
must be zero. Syscall failures use the existing negative errno convention.

| Calls | Interface |
| --- | --- |
| 78–82 | socket, bind, connect, listen, accept |
| 83–87 | sendto/recvfrom records, shutdown, local/peer sockname, sockopt record |
| 88–89 | mixed descriptor poll, bounded IPv4 resolver record |
| 90 | netctl(B=operation, C=record, D=400); see network-settings.md |
| 91 | getentropy(B=buffer, C=bytes), bytes <=256; 0 on success |

The address is a 16-byte IPv4 sockaddr (u16 family, network-order u16 port,
network-order u32 address, eight zero bytes). The 40-byte I/O and option
records and 32-byte resolver/control records carry version 1, exact size and
zero reserved fields; nested addresses are u32 user virtual addresses.
Poll entries are eight bytes; timeout is signed milliseconds, -1 forever.
Socket descriptions share NONBLOCK across dup/spawn; CLOEXEC remains per fd.
Close invalidates the fd immediately and defers bounded transport teardown.
For synchronous UDP port release, SOCKOPT operation
`CIUKI_SOCKOPT_CLOSE_WAIT_UDP` (2) consumes a socket fd and waits for final
IPv4 UDP endpoint deletion. Its level/name/value/length/reserved fields must
be zero; operations 0/1 keep their get/set meanings. Other references retain
the endpoint, other socket types keep deferred teardown, and non-sockets
return ENOTSOCK without consuming the fd. EIO can follow descriptor release
if endpoint deletion fails. No syscall number or record layout changes.
Interruptible user waits run outside the serialized netconn worker. Outputs
are pinned before receive/accept commits; user pointers never reach lwIP.
Kernel lwIP and SDK timeval types remain separate (SDK time stays 64 bit).

### Kernel entropy (f6-16, 2026-10-21)

Call 91 writes exactly C bytes and returns zero, or negative EINVAL (C>256
or nonzero unused registers), EFAULT (invalid/nonwritable output), or EAGAIN
(unseeded, health failure, or fresh reseed overdue). A zero-length request
succeeds without a buffer. It never blocks waiting for entropy and leaves
output unchanged on readiness refusal. Writable user access is rechecked
transactionally at copyout. The SDK `ciuki_entropy_wait` retries EAGAIN
with interruptible 10 ms nanosleeps and may wait indefinitely (the old
`ciuki_getentropy_wait` name remains an alias). `arc4random*` has a shared
5 s monotonic EAGAIN deadline per call and aborts with a diagnostic on expiry
or a permanent error. The entropy source, 256-bit estimated seeding threshold, health tests, boot guard safety,
reseed limits and qualification boundary are specified in
[kernel-entropy.md](kernel-entropy.md). No weak fallback is permitted for
getentropy or arc4random.

The f2-100 proposal implements the formerly reserved call 90; its configuration
record and capability policy are documented in [network-settings.md](network-settings.md).
The SDK helper
`ciuki_net_status(struct ciuki_net_state *)` opens `/dev/net` read-only,
initializes the existing 96-byte versioned record, issues NET_GET_STATE,
and closes the descriptor on every completed open. `present`, `link`,
`state`, `address_configured` and `ipv4` classify local availability without
sending DNS traffic. The record and all earlier syscall assignments remain
unchanged. The privileged `ciuki_net_control` helper adds configuration and
adapter/lease details without changing that public snapshot.

### F3-52 DOS window frame wait (2026-10-20, pending lead review)

Operation 11 (`CIUKI_DOSVM_WAIT_PRESENT`) retains record version 1, size 136
and all existing offsets. Its union at 72 contains `wait.timeout_ms` (input,
1..50), `wait.frame_ms` (output, programmed/presentation frame period rounded
up to 1..50 ms), `wait.events` (output), then seven zero reserved u32s.
All other non-key fields must be zero on input. Events are VIDEO=1 (new VGA
model/dirty stores, geometry, mode, VBE stores or text blink phase), STATE=2
(public VM state, launch visibility/failure, fullscreen/suspension/refusal),
CONSOLE=4 (completed console line), TIMEOUT=8 (successful timeout with no
other event). Events may be combined. The first observation reports the
current state and video; later observations acknowledge only returned video
events. A VIDEO observation remains pending until PRESENT actually samples it;
a cadence-deferred PRESENT does not acknowledge it. VIDEO is frame paced even
when an overlay suppresses presentation. Internally, absolute microsecond
deadlines retain fractional phase and are quantized once to the host tick;
the rounded `frame_ms` is only a timeout bound. A completed PRESENT shares
its next sample deadline with WAIT, including after a delayed sample.
WAIT_PRESENT never writes the surface, so it is also safe during loading.
A timeout does not consume VGA dirt. The application passes the returned
frame period to its next wait and services desktop messages between waits.

The binding's busy gate permits one wait. A caught signal or process stop
returns EINTR; predicates retain the waiting thread rather than inspecting the
notifying worker's signals. Stop/fault remains observable as STATE before CLOSE. Other
validation/ownership errors retain the F3-02 closed set. The owned wait queue
donates the sleeping client's effective priority to the VM worker (normally
7 <- 9, with focused input up to 11 and ordinary starvation capped at 15).
Donation follows boost expiry and downstream lock dependencies and ends
when the waiter is made runnable, times out, is cancelled or dies. This
request dependency leaves the existing device/focus budgets and quanta intact.
Predicates compare only scalar observations; safe VM/deferred checkpoints
sample direct VGA/VBE dirty pages at most once per frame and notify satisfied
waiters without awarding an I/O boost. PRESENT never wakes an idle VM.

Wait/present command copies use bounded `ua_user_read`/`ua_user_write` transactions,
checking readable input and writable output inside each range reservation;
they do not retain/pin a pageable user command across the sleep. Copyout may
return EFAULT if another thread unmapped/protected the record. The surface
already owns resident MM_USER_SHARED backing, retained for the binding's
lifetime; no per-call surface pin walk is required, and only damaged rows
are written. Other operations retain their original writable record pin.
PRESENT_BANDS additionally accepts `presentation.redraw` (u32 at 80, 0/1)
for a whole frame after an application overlay. The remaining seven u32s
are zero. Zero preserves all old clients. Bands/changed/damage remain output.
The forced redraw still uses the existing row yields and reports exact bands.

Research, policy comparison and qualification limits:
[window wait validation](../validation/f3-52-window-wait.md).

### f5-15C installers-tier probe tokens (2026-10-21, pending lead review)

The QEMU `installers` tier selects one probe per acceptance title with the
existing F5 selector grammar, `f5:<alias> run=<8 hex>`, where `<alias>` is the
title's `probe` field of `tests/win32/workloads.json` (at most 23 bytes,
`struct probe_selection.probe[24]`): `win32-diablo-shareware`, `win32-sc`,
`win32-aoe-trial`, `win32-half-life-uplink`, `win32-ut-demo-348`, `win32-wa`,
`win32-heroes3-demo`, `win32-rct-demo`, `win32-jazz2-shareware`,
`win32-ta-demo`. No suffix and no new grammar: the same tokens serve the
f5-17B `titles` tier, and the probe tells the tiers apart by the `tier=` line
of the run's parameter disk (`CIUKI-ID.TXT`); a `titles` request ends
`END status=NOT_RUN reason=title_driver_pending` until its guest driver
exists. The tokens are in `src/kernel/probes/selector.c` (`f5_names`) and
`scripts/test/loader_model.py` (`F5_PROBES`); the loader table line
(`src/boot/ciukldr/menu.inc` `f5_probe_names`, 168 bytes) is applied with the
f0-54 byte budget (`build/codex/f5-15c-menu-inc.patch`).

Each probe opens the C: write gate (`storage_enable_write(storage_get(),2)`)
before it starts the desktop, maps the private checkpoint range
`0x10100000`–`0x10103fff` (four pages, `TITLE_RESULT_VA`,
`src/probes/win32_installers/title_controller.h`) into the desktop before
the shared gate command `GATE_W32_FIXTURE "title-installer:<run><cd>"` (the
parameter-disk and CD drive letters), and publishes records only in its own
scope (`probe=<alias>`, the f5-17A/B serial schema of
`scripts/test/win32_evidence.py` with the f5-15C DATA cases `ui`,
`inventory`, `residue`, `ledger_summary`, `snapshot` and the `title`/`class`
name fields). The desktop reports `case=w32-title phase=<n> serial=<n>`
through the existing probe-report hook; the kernel reads the checkpoint page
in that call. No system call, record buffer or boot-info field changes.

## G1 — system time zone and clock, call 97 (2026-10-23 21:33)

Directive G1 (`docs/directives/g1-g6-os-gaps-batch-1.md`) adds one native
call outside 78–95 (left to F6) and after the Win32 family's 96:
`CIUKI_SYS_TIME = 97`, `EBX = struct ciuki_time_zone *`, `ECX = exact size`
(208), other registers ignored; 0 or -errno. The record (`abi.h`, oracle rows
in `tests/host/abi_layout_test.c`) carries `version`/`size`/`operation`, the
flags `AUTO_DST`, `RTC_LOCAL`, `DAYLIGHT`, `ADJUSTED`, `AUTHORITY`, UTC and
local seconds, milliseconds, the offset in force and the standard/daylight
offsets (minutes east of UTC), the RTC bias, a change generation, the next
daylight-saving change, the IANA zone, the POSIX rule and the two
abbreviations. Operations: `GET` (any process; it also moves the RTC after a
daylight-saving change), `SET_ZONE`, `SET_LOCAL`, `SET_UTC`, `ACKNOWLEDGE`
(the process needs `time_capability`, granted with the same parent check as
`network_capability` to `/Programs/desktop` and `/Programs/control` only;
EPERM otherwise; EINVAL for a malformed record, rule, zone name or a local
time outside 1980–2079; EBUSY while another change runs; EIO when clock.cfg
or the RTC write fails, nothing changed). Win32 processes reach the same
operation through `W32_SYSTEM`, action `W32_S_TIME_ZONE` (errors 1314, 87,
170, 31). The behaviour is specified in [local-time.md](local-time.md).

## G14 — startup recovery, call 99 (2026-10-24)

Directive G14 (`docs/directives/g13-g16-os-gaps-batch-3.md`) adds
`CIUKI_SYS_RECOVERY = 99`, the next number after main's highest (98,
`CIUKI_SYS_FILE_INFO`): `EBX = operation`, `ECX = record *`, `EDX = exact
record size`, other registers ignored; 0 or -errno. `STATUS` (any process)
fills `struct ciuki_recovery_status` (72 bytes): this start's boot flags
mirrored as `CIUKI_BOOT_*`, and the boot-status record's disabled, skipped,
newly skipped, active and blamed driver classes, requests, failure counts,
boots and completed starts (`VALID` clear: the system volume has no
record). `SET` stores `disabled` and `request` for the next start, `ENABLE`
clears the classes in `skipped` (Automatic Skip Driver); both need
`recovery_capability` (EPERM), granted with the time authority's parent
check to `/Programs/desktop`, `control`, `terminal`, `scandisk` and
`msconfig`; ENODEV without a record; EINVAL for undefined bits. `SCANDISK`
(same authority) and `REPORT` (any process) use `struct ciuki_scandisk`
(200 bytes): `drive` (0 = A:) and the input flags `FIX`, `THOROUGH`,
`FREE_LOST`, `NO_COPY`; the output flags `RAN`, `AT_START`, `ERRORS`,
`FIXED`, `SCHEDULED`, `DIRTY`, `HARD_ERROR`, `TRUNCATED`, the check's own
`result`, the geometry and the counts of every finding. `SCANDISK` returns
ENODEV for a drive that is not a mounted FAT volume, EBUSY while another
check runs; with `FIX` and errors on a fixed volume the repair is scheduled
for the next start. Behaviour: [startup-recovery.md](startup-recovery.md).
The SDK wrappers are in `ciuki/recovery.h` (`ciuki_recovery_status`,
`ciuki_recovery_configure`, `ciuki_recovery_enable`, `ciuki_scandisk`,
`ciuki_scandisk_report`).

### fx-w32idle additive operation census

CIUKI_SYS_W32 (96) and all record sizes remain unchanged. The private
`ciuki/w32_transport.h` adds these operations/constants, covered by literal
assertions in `tests/host/abi_layout_test.c`:

| Value | Operation | Inputs and result |
| --- | --- | --- |
| 7 | W32_SVC_WAIT | Registered native service only. `service` selects its own registration, `pid` is the timeout in ms (INFINITE allowed), `endpoint=0`. Blocks until a new connection or accepted channel input/closure; `result=1` means work, 0 timeout, error 995 interruption. |
| 8 | W32_SVC_NOTIFY | Registered native w32srv only. `pid` and `endpoint` select a live same-credential client PID/TID with an accepted retained service link. Sets its coalesced session latch; error 5 denies untrusted targets/callers. |
| 9 | W32_SVC_SESSION | Win32 calling thread only, service 2, zero pid/endpoint. Atomically consumes its session latch into `result`. No service RPC. |
| 2 | W32_WAIT_SERVICES | `wait.reserved` flag. Include desktop channel input/closure and the calling thread's session latch in the wait. Composes with W32_WAIT_NEW_INPUT=1. |
| 4 | W32_WAIT_SESSION | `wait.reserved` flag. Include only the session latch after USER has observed desktop disconnection, avoiding repeated hangup wakes while retaining session delivery. |
| 0x104 | W32_WAIT_SERVICE | Internal wait result. USER drains its transport and retries the original application wait with its remaining timeout; never returned as an application handle index. |

The native service's wait predicate retains endpoint identities through its
service links, and rechecks them at enrollment. Channel enqueue/close and
connection publication wake this wait domain. No channel wire opcode, native
syscall, public Win32 export or record field is introduced. GUI timers still
synthesize WM_TIMER only after higher-priority messages; the timeout is the
nearest requested timer deadline instead of a fixed polling slice. Kernel
waitable timers also bound kernel sleep by their next actual deadline.

## fx-bc-ax8 round 4 — Win32 named pipes, call 102 (2026-11-11)

Additive native call **102**, `CIUKI_SYS_NPIPE`, the next free number after
call 101. `ebx` points to `struct ciuki_npipe_args` (version 1, 72 bytes,
eighteen `uint32_t`/`int32_t` fields, each with its own oracle row in
`tests/host/abi_layout_test.c`). The return value is 0 or `-errno`; the
record is copied back on failure too, so a refused nonblocking call reports
the end's cancel generation. No existing record, call or field changes.

- **Names.** `name`/`name_bytes` hold the UTF-8 name after `\\.\pipe\`
  (1–256 bytes, no NUL), compared without ASCII case. One global namespace,
  as NT's `\Device\NamedPipe`. A name lives while it has server instances.
- **Ends.** A server instance is side 0 of a channel and the connected client
  side 1. Both are ordinary descriptors: `dup`, inheritance (`CLOEXEC` bit at
  creation, `fcntl` afterwards), `close`, `read`/`write` (the end's read mode;
  end of file after a closed peer), `fstat` (FIFO) and `poll`.
- **Actions.** CREATE (mode, instances 1–255, quotas, default timeout; same
  access for every instance, the first instance's maximum, the type per
  instance as in Wine's tests; `FIRST` refuses an existing name), OPEN (access bits as the client's data directions), LISTEN,
  DISCONNECT, WAIT (0 = the pipe's default, `~0` = forever), PEEK (also on an
  anonymous pipe's read end), INFO, SET_STATE (`READ_MESSAGE`, `NOWAIT`),
  READ, WRITE, CANCEL.
- **States.** LISTENING (a new instance, or after LISTEN on a disconnected
  one), CONNECTED, CLOSING (the other end closed; buffered data stays
  readable), DISCONNECTED (after DISCONNECT; buffered data is discarded and
  the old client end never reaches a later connection).
- **Messages.** Message-type pipes keep boundaries in each direction (64
  queued messages); a message read stops inside a message with state flag
  `MORE` and `message` = bytes left; byte reads cross messages. Rings are
  4 KiB–64 KiB per direction from the quotas; larger messages stream.
- **Cancellation.** READ, WRITE and LISTEN given a nonzero `cancel`
  generation return `-ECANCELED` once CANCEL advanced the end's generation.
  Kernel32 uses this for CancelIo and CloseHandle of overlapped requests.


## fx-aboutui amendment — processor identity and build number in call 76 (2026-11-19)

`CIUKI_DEVICES_VERSION` is 3 and `struct ciuki_devices_info` is 38572 bytes (it was 38536 at version 2).
Call 76 `DEVICES` keeps its dispatch by extent: `ecx` is now 38572 and the first two caller words must be
version 3 and size 38572. Every earlier field keeps its offset; nine `uint32_t` fields are appended after
`leases[]` (offsets 38536 to 38568, each with an oracle row in `tests/host/abi_layout_test.c` and a
`_Static_assert` in `abi.h`):

| Field | Meaning |
| --- | --- |
| `cpu_signature` | CPUID function 1 `eax` (the raw processor signature; `cpu_family`, `cpu_model` and `cpu_stepping` stay the composed values) |
| `cpu_brand_index` | CPUID function 1 `ebx[7:0]`, the Intel Brand ID (0: unsupported) |
| `cpu_extended_max` | EAX of CPUID `80000000h` when the processor has extended functions, else 0 (the brand string is valid from `80000004h`) |
| `cpu_cache_source` | `CIUKI_CPU_CACHE_NONE` (0), `_LEAF2` (1: Intel function 2 descriptors) or `_EXT` (2: AMD `80000005h`/`80000006h`) |
| `cpu_cache_l1d_kb`, `cpu_cache_l1i_kb`, `cpu_cache_l2_kb`, `cpu_cache_l3_kb` | cache sizes in KB; 0 when the processor reports none (the P4 trace cache is not a KB size and is not decoded) |
| `build_number` | the commit count of the built source (`scripts/build_kernel.py` `build_number()`, passed as `CIUKI_BUILD_NUMBER`; also in `build-clock.json` and `build-manifest.json`), 0 when unknown |

No syscall, message number or devctl command is added. The decoding is `src/kernel/include/ciuki/cpuid_cache.h`
(host test `tests/host/cpuid_cache_test.c`; production path `devices_test.c`); the sources are recorded in
`docs/validation/2026-11-19-aboutui-cpuid.md`. Callers that compare the version use `CIUKI_DEVICES_VERSION`; the
SDK and the desktop are built with the kernel, so no old-version caller exists.
