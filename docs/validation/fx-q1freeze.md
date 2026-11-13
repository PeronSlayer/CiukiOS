# fx-q1freeze: PIT polling and concurrent log reads

Directive: [fx-q1freeze](../directives/fx-q1freeze.md). Host qualification
only; the lead owns image and hardware qualification. Private logs were
read in place; no log contents or game payloads are included here.

## Primary sources and implementation decision

- [Intel 8254 datasheet, 231164-005](https://www.scs.stanford.edu/23wi-cs212/pintos/specs/8254.pdf),
  pp. 7–9, Counter Latch Command, Read-Back Command and Figure 14:
  a latched count stays frozen until its programmed number of bytes is
  consumed; another latch does not overwrite it. Status is consumed first
  when both latches are pending. Reading the control port is a three-state
  no-operation. Preserve the existing FFh floating-bus convention.
- [DOSBox Staging timer.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/timer.cpp),
  `read_latch`: consume saved status/count and maintain the byte phase;
  no oscillator calculation is needed to return a frozen latch.
- [Microsoft Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  sections 20.1–20.3 and `VTD_Disable_Trapping`: VxDs answer trapped
  byte I/O through device handlers and can disable trapping where physical
  access is appropriate. This is the documented enhanced-mode predecessor
  interface, not evidence of Windows 98's private VTD implementation.
  The locally supplied Windows 98 Resource Kit, chapter 28, sections
  `wrkc28_3.htm` and `wrkc28_4.htm`, confirms timer virtualization and
  preemptive scheduling of native applications alongside DOS VMs.
- [id Software sys_dos.c](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_dos.c),
  `Sys_FloatTime`, and [dos_v2.c](https://github.com/id-Software/Quake/blob/master/WinQuake/dos_v2.c),
  `dos_inportb`/`dos_outportb`: one latch and two byte reads, through C
  wrappers. The existing host DJGPP model includes their call/return and
  stack setup, so contiguous IN/OUT batching alone cannot remove these
  three architectural traps.
- [Linux v6.12 watchdog.c](https://github.com/torvalds/linux/blob/v6.12/kernel/watchdog.c):
  observe missing progress from an independent execution context and rate
  limit repeated reports. Use the existing cpustat worker and nonblocking
  diagnostic sink; do not add a panic or reset policy.

Repository comparison before implementation: `dosvm_trap_fast` already
handles quiet single-byte PIT accesses at trap entry. `dosvm_io_hot`
recognizes only 40h/43h, although the PIT registry covers 40h–43h. Both
latched byte reads currently run the complete oscillator synchronization
inside `dosvm_pit_port`, followed by another synchronization at the
instruction boundary. The hot path can consume the immutable latch directly
and retain the boundary synchronization for IRQ delivery. Direct scalar
device callers retain their existing synchronization contract. Programming
writes keep the ordinary trace path; no physical timer access is granted.
The host PIT is programmed to divisor 1193, mode 2 (`arch/pic_pit.c`), which
cannot stand in for a VM's independent divisor/mode.

The final VFS read record is `scope=file`; it is a completed private read,
not proof of a drive lock being held. `vfs.c` drops namespace before the
private FAT read and retakes it after completion. The reader pins its
description/identity; writer publication drains readers. The DOS disk gate
is acquired before provider operations; native SSH reads do not acquire it.
Logging publishes contention records after unlocking. The existing storage
watchdog reports stalled writer progress but does not name a private read
that never finishes while the writer remains healthy. Add bounded live-read
evidence at that gap without changing lock ordering or cancelling I/O.

The repeated `Service op=512 action=7` records are the existing
`W32_SERVICE` / `W32_SVC_WAIT` native-server wait (`w32_transport.h`,
`win32/service.c`), which takes a caller-supplied timeout. Their roughly
five-second durations and `wait=server` do not establish a storage deadlock.
The writer still completed short barriers near the end of the first
session. The freeze's cause is therefore unproven by the available logs.

## Implemented boundaries

`dosvm_io_hot` accepts byte reads on 40h–43h and valid latch/read-back
commands for all channels. It checks the authoritative port registration
before consuming saved state. Counter programming, invalid commands,
unsupported widths and replaced handlers retain the scalar path. The saved
count's access format, status priority, latch phase, interleaved writes,
duplicate-latch behavior and independent live-read phase remain the PIT
model's. A live read still synchronizes the oscillator; every retired hot
instruction still reaches `lean_quiet` or `burst_blocked` before IRQ return.

The live-read watchdog samples the existing reader list with a namespace
try-lock; it never takes a drive/cache lock or waits for a ticket. It scans
at most 128 list nodes and retains the two oldest reads of at least 2 s in
that prefix. cpustat emits at most two `read_stall` records every 10 s,
outside filesystem locks, through `klog_periodic`, and requests the existing
asynchronous black-box flusher. Each record names the read's task,
operation, site, byte request, age, scheduler state, ready age and current
lock/cache/drive dependency if any. A task generation check prevents a
reused task address from being attributed to a finished reader. A time
sample predating a reader's start is ignored instead of wrapping into a
false long stall. The writer pointer and time are sampled again after the
reader snapshot can yield, so intervening writer progress or shutdown does
not leave a stale pointer or a wrapped age. No read is cancelled and no
panic/reset path is added.

This is evidence while cpustat can run. A hard lockup with interrupts
disabled cannot be diagnosed by this software worker; a namespace try-lock
failure also deliberately produces no private-reader snapshot. Existing
writer-stall and lock-wait diagnostics cover the latter if they can run.

## Expected reduction

For Quake's out-of-line wrappers, architectural #GP exits remain three per
PIT sample: **0% expected exit reduction**. This change removes the handler's
extra oscillator synchronization from both frozen counter reads. Including
the unchanged synchronization at each instruction boundary, a quiet
latch/low/high sample goes from six PIT synchronizations to four (33.3%
fewer synchronizations). In the directive's 56,926 counter reads / 28,464
latch writes window, approximately 56,926 redundant synchronizations are
removed. This is not a prediction of 33.3% less total monitor time: trap
entry, decoding, boundary work and return remain. Inline bursts keep their
existing exit reduction. Hardware must measure the resulting latency and
CPU share; no hardware speedup or freeze resolution is claimed here.

## Qualification

Host checks were sequential at nice level 19:

| Command | Result |
| --- | --- |
| `nice -n 19 bash scripts/test/host_fs_tests.sh` | Exit 0; 79 groups, zero failures. Includes the real paused private FAT read, contention/fairness and durability cases, and 93 translation units with production kernel flags. |
| `nice -n 19 python3 -B tests/host/test_storage_throughput.py` | Exit 0; three tests, one LSan-environment skip. Watchdog assertions pass under UBSan, including a writer advancing/starting during the reader snapshot. |
| Production i686 compilation of `dosvm_bios.c`, `dosvm_pit.c`, and final `mount.c` | Exit 0 with the exact kernel CFLAGS. |
| Old `dosvm_bios.c` from HEAD with the new PIT regression | Rejected at the frozen-read clock-stamp assertion; current source restored afterward. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm` | The default DOS runtime reaches PASS: 184,945,813 checks. Aggregate exit 1: 24 groups, 11 blocked by LSan under sandbox ptrace. No CHECK failure, ASan memory error or UBSan runtime error in the final run. |
| `nice -n 19 env CIUKI_VM_Q1FREEZE=1 build/host/dosvm_test` | 18,043 checks PASS, then LSan/ptrace exit 1. |
| `git diff --check` | Exit 0. |

No new leak-detection override was added. The filesystem runner retains its
existing ASan/UBSan-on, LSan-off policy; the DOS runner and new watchdog
sanitizer attempt keep leak detection enabled. The DOS aggregate gate must
be repeated where LSan can operate. No image or hardware qualification was
performed. No public ABI/SDK header changed and no code was vendored.

Exact commands, comparison recipe, text logs, decisions needed and remaining
hardware questions are in `build/codex/fx-q1freeze-report.md`, also copied
to the directive's requested `build/codex/fx-q1freeze.md`.
