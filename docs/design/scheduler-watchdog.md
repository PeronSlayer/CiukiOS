# Scheduler stall watchdog (fx-sessionr2, 2026-11-20)

## Why

The kernel is not preemptible: `arch/trap.c` calls `schedule()` only on the
way back to user mode, so a kernel task gives the CPU away only where it
blocks, sleeps, yields or reaches `kpreempt_point()` with a reschedule due.
`kwait_wait_until` also returns without a scheduling point while its
predicate already holds. A kernel loop whose condition stays true while only
another task can clear it therefore stops the machine: no task runs, so
neither the disk log, the black-box flusher nor netlog's TCP/IP thread
records anything. fx-shutdownfix found PID 1 in that state (T23 upd12f,
"Saving your settings", about 150 s with no record). The class audit of
fx-sessionr2 found four more loops of the same shape (pager manager,
vm-cdaudio, storage writer during Shut Down, IPX port retry; see the
fx-sessionr2 report).

## Model

Linux's soft lockup detector (`kernel/watchdog.c` v6.12,
`watchdog_timer_fn`/`is_softlockup`, and
[lockup-watchdogs](https://docs.kernel.org/admin-guide/lockup-watchdogs.html))
checks from a timer interrupt whether a per-CPU stopper thread has run
within `2 * watchdog_thresh` (20 s by default), prints
`BUG: soft lockup - CPU#%d stuck for %us! [%s:%d]` with the interrupted
registers, and repeats while the CPU stays stuck. Interrupts disabled for
good stop that timer too; Linux catches them with a separate NMI detector.

CiukiOS has one CPU and a 1000 Hz PIT. `core/sched_watchdog.c` runs at the
end of `timer_irq` (`arch/pic_pit.c`) with IF=0:

- **Progress** is any dispatch of another task (`g_sched_switches`, counted
  in `schedule()`) or the idle task running. Every tick compares two words.
- After `SCHED_WD_STALL_MS` (5000 ms) without progress the handler walks the
  task list at most once a second (`sched_stall_waiters`, `core/task.c`) for
  **waiters**: ready tasks that should have run, i.e. starvation-eligible
  tasks (the 100 ms dispatch would have boosted them) or tasks at the
  current task's level or above. A lone busy task, or one with only P_IDLE
  work behind it, is not a stall.
- A stall is reported when the oldest waiter has been ready for 5000 ms.

## Records

All are `klog` lines (`[sched]` prefix, ordinary records, never suppressed
as periodic statistics). Through `bootlog_capture` they reach the netlog
queue as kind `NETLOG_BOOT`, app `kernel`, and the black box RAM ring.

```
[sched] watchdog stall task=<name> id=<id> class=<prio> level=<eff> ms=<since progress> eip=<hex8> mode=<kernel|user|v86> calls=<schedule() calls> holds=<preempt_holds> waiters=<n> oldest=<name> oldest_id=<id> oldest_level=<eff> waited=<ms> episode=<n>
[sched] watchdog stall-emergency <same fields>      (at 10000 ms, once per episode)
[sched] watchdog still-stalled <same fields>        (every 20000 ms after)
[sched] watchdog recovered task=<name> id=<id> ms=<length> calls=<n> episode=<n> next=<task now running>
```

- `eip` is the interrupted instruction (symbolize with `VMM.ELF`);
  `mode=kernel` with `calls=0` is a loop without a scheduling point (the
  PID 1 class); `calls>0` is a task `schedule()` keeps re-picking.
- `stall-emergency` is also kept in memory (`sched_watchdog_emergency`).
  fx-sessionr3 (lead decision, 2026-11-20): the timer interrupt never writes
  to the disk or the network. Round 2 wrote this record from the interrupt
  through the panic paths (`blackbox_panic`, `netlog_panic_record`,
  `netlog_panic_flush`); that is removed. The record is in the boot log RAM
  ring, the black-box RAM capture and the netlog queue like every `klog`
  line; PID 1's `supervisor_poll` calls `sched_watchdog_flush`, which asks
  the black box's own flusher task (`blackbox_flush_request`) for the durable
  copy once tasks run again, and netlog's thread sends its queue as usual.
  A stall that never ends leaves the record on the serial line and in RAM
  only. Past a restart's point of no return (`power_watchdog_armed`) no
  flush is requested (the disk is fenced).
- fx-hangdiag (2026-11-21, `docs/validation/fx-hangdiag.md`; lead decision
  requested): one bounded exception for a stall that does not end. At
  `stall-emergency` and at every `still-stalled` record, `core/hangdiag.c`
  dumps the stuck context (`[hangdiag] soft-lockup ...`) and sends the
  netlog queue by polled transmit (`netlog_emergency_drain`, oldest first,
  nothing older dropped) and the dump lines to raw black-box sectors
  (`blackbox_panic`, idle ATA channel only); still nothing past the restart
  point of no return. The ICH TCO watchdog stops being kicked after 30 s of
  stall, so a stall that never ends resets the machine about 30 s later and
  the next boot reports it.
- fx-hangdiag2 (2026-11-22, same document): the `stall-emergency` dump goes
  to RAM, serial and the polled network push only. The raw black-box sectors
  are written when the TCO kicks are withheld (30 s of stall, the reset is
  scheduled), with a second dump of the stuck context: a raw write to a
  drive spun down by its standby timer times out (0.2 s port-poll budget)
  and the ATA driver's next command then quarantines the whole controller,
  which a stall that ends must not leave behind. While the timer interrupt
  dumps or pushes, the NMI hard-lockup detector is excused (Linux
  `touch_nmi_watchdog`).

Example (host test `tests/host/sched_watchdog_test.c`, the fx-shutdownfix
schedule):

```
[sched] watchdog stall task=pid1-reaper id=3 class=2 level=7 ms=5000 eip=c0123456 mode=kernel calls=0 holds=0 waiters=1 oldest=logon oldest_id=41 oldest_level=9 waited=5000 episode=1
[sched] watchdog recovered task=pid1-reaper id=3 ms=50001 calls=0 episode=1 next=logon
```

## Limits

- Interrupts left off stop the PIT, so this watchdog cannot see such a hang.
  fx-hangdiag adds Linux's answer: an NMI from the P6 performance counter
  through the local APIC, where the firmware runs the APIC or with
  `watchdog.cfg lapic=1`. It also adds the ICH TCO reset of last resort
  (`docs/validation/fx-hangdiag.md`).
- The record names the task and EIP, not a stack trace.
- Thresholds are compile-time constants (`<ciuki/sched_watchdog.h>`).
