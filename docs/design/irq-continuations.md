# Interrupt continuations that cannot be refused

Directive `docs/directives/fx-irqchain.md`, 2026-11-27. Follows fx-w32wake
rounds 2 and 3 (`docs/design/win32-personality-contract.md`, "Round 2" and
"Round 3"), which introduced the work latch (`ciuki/work.h`
`kwork_latch_raise`) and used it for the lease input wake, the PS/2 hand-off
and the COM continuation. Host evidence: `docs/validation/fx-irqchain.md`.

Sections 1 to 8 are round 1 (2026-11-27). Section 9 is round 2 (2026-11-28),
the lead's answers to the four decisions of section 8; where it changes a
statement of an earlier section, that statement carries a note.

## 1. The defect

`kwork_queue` (`core/work.c`) needs one of the 64 slots of the device work
ring. It returns false when the ring holds 64 distinct entries and before the
worker exists; the refusal is counted (`[work] lost=`) and nothing else
happens. A caller whose deferred work must run therefore needs its own answer
to a refusal. Round 3 listed two callers whose answer was wrong and left them
unchanged (decision R3-6):

1. **The shared interrupt chain** (`core/registry.c`). A pass over the members
   of a shared PCI line that cannot finish in the interrupt (the aggregate
   budget `CRIT_BUDGET_US`, 100 us, is reached after a member, for example
   when a firmware SMI falls inside the pass) masks the line and leaves the
   remaining members, the reports and the unmask to `chain_resume` in the
   worker. That request was `kwork_queue(chain_resume, irq)`; on a refusal
   the code ran `chain_quarantine(irq)` ("no unsafe unmask when the ring is
   full"): the line stays masked until the next boot and every member's
   interrupt lease is quarantined (`registry_quarantine`). What a driver does
   with a quarantined interrupt lease is its own: a USB controller masks its
   own interrupt sources and falls back to polling (`usb/usb_core.c`
   `usb_leases_valid`, `[usb] irq_lost controller=... mode=poll`), or is
   quarantined when that mask cannot be read back (`irq_mask_failed`); the
   other members of the line (network, audio, storage, display) lose the
   interrupt they are driven by.
2. **The timer service** (`core/sync.c`). `ktimer_tick` moves at most
   `KTIMER_IRQ_BATCH` (2) expired timers to the due FIFO and asks the worker
   for `timer_work`. That request was `kwork_queue(timer_work, 0)` with the
   result ignored ("full ring: next tick retries"). While the ring stayed
   full every sleep, every wait deadline and every `kwait_wake_irq` fallback
   (USB HID, the poll wake, the pointer tracker: Round 3's table) waited for
   the first 1 ms tick that happened to find a free slot.

The audit of every other caller (section 5) found the same shape four more
times: the chain's detach report, the `rearm_refused` record of a shut-down
timer, the wake of a Linux DRM module's interrupt thread and the EMU10K1
port's `schedule_work`.

As in rounds 2 and 3, the trial log does not show a full ring (boot 086: at
most 3 of 64 slots pending, one `[work] lost=4 pending=1` record for entries
queued before the worker existed). The change removes failures that a full
ring would cause; it does not answer a measured loss.

## 2. Sources

Linux v6.12, read from
`https://raw.githubusercontent.com/torvalds/linux/v6.12/<path>` on 2026-11-27
(the tree of
`https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/?h=v6.12`):

- `kernel/irq/handle.c` `__handle_irq_event_percpu`: `for_each_action_of_desc
  (desc, action) { ... res = action->handler(irq, action->dev_id); ...
  switch (res) { case IRQ_WAKE_THREAD: ... __irq_wake_thread(desc, action);
  ... } retval |= res; }`. Every action of a shared line runs at every
  interrupt; none is skipped because an earlier one claimed it or took long.
- `kernel/irq/handle.c` `__irq_wake_thread`: "Wake up the handler thread for
  this action. If the RUNTHREAD bit is already set, nothing to do."
  `if (test_and_set_bit(IRQTF_RUNTHREAD, &action->thread_flags)) return;`,
  then `desc->threads_oneshot |= action->thread_mask;`,
  `atomic_inc(&desc->threads_active); wake_up_process(action->thread);`. The
  only early return besides the bit is a thread that is exiting
  (`PF_EXITING`). There is no path on which the wake is refused for lack of
  room.
- `kernel/irq/chip.c` `handle_level_irq`: `mask_ack_irq(desc);` ...
  `handle_irq_event(desc); cond_unmask_irq(desc);`, and `cond_unmask_irq`
  unmasks only `if (!irqd_irq_disabled(&desc->irq_data) &&
  irqd_irq_masked(&desc->irq_data) && !desc->threads_oneshot)`: while a
  thread of a oneshot line owes its turn the line stays masked.
- `kernel/irq/manage.c` `irq_thread_fn` and `irq_finalize_oneshot`: after
  `action->thread_fn`, `desc->threads_oneshot &= ~action->thread_mask;` and
  `if (!desc->threads_oneshot && !irqd_irq_disabled(&desc->irq_data) &&
  irqd_irq_masked(&desc->irq_data)) unmask_threaded_irq(desc);`. The thread
  re-arms the line; it does not clear its bit when `IRQTF_RUNTHREAD` was set
  again meanwhile ("Now check again, whether the thread should run").
- `kernel/irq/spurious.c` `note_interrupt`: the only place that disables a
  line because of its interrupts. Quoted and compared in section 6.
- `kernel/time/timer.c` `run_local_timers`: `raise_softirq(TIMER_SOFTIRQ);`
  when a timer base has expired entries; `kernel/softirq.c`
  `__raise_softirq_irqoff`: `or_softirq_pending(1UL << nr);`. The timer
  service is asked for with a pending bit.
- `kernel/workqueue.c` `queue_work_on`: "Return: %false if @work was already
  on a queue, %true otherwise.", by `test_and_set_bit(WORK_STRUCT_PENDING_BIT,
  work_data_bits(work))`. `schedule_work` has no failure path.
- `sound/pci/emu10k1/emu10k1_main.c` `emu1010_interrupt` (the tree in
  `third_party/linux-emu10k1/upstream`): `schedule_work(&emu->emu1010.work);`
  from the interrupt.

Microsoft:

- KeInsertQueueDpc
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keinsertqueuedpc,
  read 2026-11-27): "If the specified DPC object is not currently in a DPC
  queue, KeInsertQueueDpc queues the DPC and returns TRUE." "If the specified
  DPC object has already been queued, no operation is performed except to
  return FALSE."
- WdfDpcEnqueue
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdpc/nf-wdfdpc-wdfdpcenqueue,
  quoted in Round 3): "adds the specified DPC object to the system's DPC
  queue, if it is not already in the queue."
- Windows 98 Resource Kit, chapter 24 (`wrkc24_1.htm`): "the BIOS provides
  the PCI IRQ Steering Table for PCI devices. With the information from the
  PCI IRQ Steering Table, Windows 98 can reassign PCI device resource
  requirements dynamically, if necessary."; "Windows 98 can manipulate only
  the ISA IRQ that is mapped to a particular PCI INT#." The Resource Kit describes the routing
  of shared PCI lines, not how a driver defers interrupt work; it does not
  describe a state in which a shared line is taken away from its devices.

In both systems the deferred half of an interrupt is the caller's own object
with a pending bit. Neither has a shared, bounded queue between the interrupt
and its continuation, so neither has the refusal.

## 3. Decisions

IC-1. **The chain's continuation is one latch per line.** `core/registry.c`
   `chain_latch[16]`, static storage; `irq_chain_add` gives a line's latch
   its callback (`KWORK_LATCH(chain_resume, irq)`) at the line's first
   member, before the handler is published, and never again (a static
   initialiser would make every unit that includes `registry.c` link the
   whole chain through the array; a raise without a callback panics).
   `chain_irq` sets `stats.deferred` and calls
   `kwork_latch_raise(&chain_latch[irq])` in the same interrupts-off section.
   The refusal branch and its quarantine are removed.
IC-2. **Quarantine of a line stays for two causes only**: the unclaimed-pass
   detector (`chain_finish`: `IRQ_CHAIN_STUCK_PASSES` consecutive passes that
   no member claimed) and a member record that no longer matches its registry
   claim (`chain_service`: wrong type, range, owner or state, "corruption of
   the line itself"). The detector's threshold is unchanged; section 6
   compares it with Linux and states the difference as a decision for the
   lead. (Round 2, R2-1: the detector is Linux's; a tripped line is disabled
   and polled, not quarantined. Quarantine stays for the corrupt record
   only.)
IC-3. **The chain's detach report is one latch per line.**
   `detach_latch[16]`, `KWORK_LATCH(chain_detached_report, irq)`, set with
   the continuation's.
   `chain_detach` raises it in every context. It was a ring entry asked for
   only outside a pass, guarded by `detach_queued`, and repeated by "the next
   pass" on a refusal; a line that makes no further pass (its only member
   quarantined its own lease, or the device is quiet) never reported
   `[irq] member_detached`, and the unreported name kept the member slot
   unusable for `irq_chain_add`. `detach_queued` and the two retry loops in
   `chain_irq` are removed. `chain_resume` still reports directly, so a
   deferred pass keeps its records together; the latch's own turn then finds
   no name.
IC-4. **The timer service is a latch.** `core/sync.c`
   `timer_latch = KWORK_LATCH(timer_work, 0)`; `ktimer_tick` raises it while
   the due FIFO is not empty. `timer_work` is unchanged: one due timer, then
   `ktimer_tick(now)`, which transfers the next entries and raises the latch
   again (a new turn, because the worker cleared the bit before the
   callback).
IC-5. **The `rearm_refused` record is a latch.** `timer_refused_latch`. A
   shut-down timer is recorded once (`t->refused`), so a refused ring entry
   left the record in its 8-entry ring until some other timer was refused.
IC-6. **The wake of a Linux DRM module's interrupt thread is a latch.**
   `drivers/video/linuxdrm/irq_kernel.c` `lk_thread_latch`. `lk_thread_queue`
   holds the shared line (`irq_chain_thread_hold`, masked before EOI) and
   then asked for a ring entry; a refusal returned `-ENOMEM` with the line
   held, the layer disabled the action (`irq.c` `run_handler`: "thread wake
   refused") and the line stayed masked for every device on it until the
   module's `free_irq`. The entry carried the hold's token and was cancelled
   at completion; the latch carries nothing and has no cancel: its callback
   serves the hold that is pending when it runs (`lk.thread_pending`). A turn
   owed for a hold that already ended does nothing; a later hold raised
   while that turn is still owed folds into it.
   Integration with fx-nvvieux round 10 (merged in its round 11,
   2026-11-28): the same turn serves a bound IRQ personality (the routed
   `nouveau_irq_handler` of the v3.3 port, `linuxdrm_kernel_irq_personality_bind`)
   under the DRM reservation. Its `-EAGAIN` (presenter held by a mode
   transition or a CPU writer) keeps the line held; after the 1 ms sleep
   outside the reservation the worker raises the latch again while the hold
   is still pending. That retry was a ring entry carrying the hold's token,
   with `-ENOMEM` recorded as the personality's error on refusal; it now
   has no failure path either.
   Integration with fx-irqchain round 2 (fx-nvvieux round 12, 2026-11-28):
   `lk_thread_complete` withdraws the owed turn (`kwork_latch_cancel`,
   section 9.3) for the personality too. A completion from inside the turn
   finds nothing raised (the worker cleared the bit); a detach or `free_irq`
   after the `-EAGAIN` re-raise withdraws the retry; one during the 1 ms
   sleep finds nothing raised and the worker, seeing no pending hold,
   raises nothing.
IC-7. **The EMU10K1 port's `schedule_work` is a latch per context.**
   `drivers/emu10k1/port.c` `work_latch[3]`, one per static
   `emu_linux_contexts[]` entry. A refusal set the context's sticky error
   (`-EIO`), which inhibits the card until the driver starts again
   (`native.c`). The EMU10K1 driver is linked into `VMM.ELF` today, so the
   latch contract ("static kernel storage, no cancel, not exported to
   modules") holds. `docs/design/kernel-modules.md` plans `EMU10K1.CKM`; that
   step needs a latch a module may own (an exported raise with a cancel and
   a flush, as `kwork_cancel_matching`/`kwork_flush_matching` are for ring
   entries). It is a decision for the lead (section 8). (Round 2, R2-2: the
   latch has an exported cancel and flush.)
IC-8. **Three callers stay on ring entries**, with the reason in section 5:
   `kwait_wake_irq`/`wait_irq_work` (the refusal is repaired by the queue's
   notification timer, which no longer depends on the ring), the periodic
   `shared_tick_work` and the periodic `output_log` snapshot.
IC-9. **The registry boot probe exercises the latch path** (section 7).
IC-10. **The `[cpu] deferred` record's `coalesced` number includes latch
   folds** (`core/cpustat.c`: `work.coalesced + work.latch_coalesced`). The
   number counts requests that found their work already pending; the trial
   analyses read it per millisecond (`docs/validation/fx-9-vm-clock-task.md`:
   2.2 to 2.3 a millisecond in the volume-key windows, two per-tick works
   behind a demoted worker). The timer service's per-tick request is one of
   those two and now folds into its latch, so without this the same state
   would read about half. The record's format is unchanged. The replay of
   that trial (`tests/host/t23_vm_clock_test.c`) reads the same sum: its
   f0-46 control gives 2.41 a millisecond (2.40 before this change).
   (Round 2, R2-3: `coalesced=` is the ring's count again and the folds have
   their own field, `latch_folds=`.)

No number is new: no syscall, no ABI record, no user-visible string. The
symbol audit of the EMU10K1 objects (`tests/host/audio/emu10k1_symbols.py`,
`clock_worker`) lists `kwork_latch_raise` in place of `kwork_queue`.

## 4. Why nothing is lost

The latch (`core/work.c`, Round 2): the raised bit is the pending state and
the latch its own list node; `kwork_latch_raise` allocates nothing and has no
failure path, in any context, also before `kwork_init`. The worker clears the
bit before the callback, so a raise from then on is a new turn. A raised
latch runs at the worker's next turn; only a ring entry that waited through a
latch's turn goes before it.

Chain continuation. `stats.deferred` is set and the latch raised in one
interrupts-off section of `chain_irq`, after `chain_mask`. While `deferred`
is set `chain_irq` returns at its first test, so there is one raise per
deferral and the line is masked for all of it. `chain_resume` starts after
the raise: it runs the remaining members in thread context (each followed by
`kwork_yield`), completes the pass accounting (`chain_finish`), writes the
budget and detach records, clears `deferred` and unmasks once unless the line
is quarantined, has no member left or a member's thread still holds it
(`chain_threads_pending`). Removal of a member during the deferral
(`irq_chain_remove`) and a member's own quarantine are handled by
`chain_resume` as before (`tests/host/kernel_sync_test.c`: "A failed member
proof during deferral preserves the peer/rearm").

Detach report. The level is `c->detached[slot]`, written with interrupts off
in `chain_detach` immediately before the raise; `chain_detached_report` takes
each name under the same exclusion.

Timer service. The due FIFO becomes non-empty only in `ktimer_tick`, which
raises the latch in the same interrupts-off section. A callback starts after
that, takes one entry and calls `ktimer_tick` again before it returns. A
cancelled due entry can leave the latch raised over an empty FIFO; that turn
does nothing.

`kwait_wake_irq` after the change: its own ring entry is still refused by a
full ring; the queue's `notification` timer is then armed for the current
tick, becomes due at the next `ktimer_tick` (the next 1 ms tick, or sooner
when the timer service is running a continuation) and is served at the
worker's next turn. For the following waiters of the same queue
`wait_irq_work` re-arms the timer inside the timer service, whose own
continuation (`ktimer_tick` in `timer_work`) transfers it at once: one waiter
per latch turn, no further tick. The bound is one tick plus the worker's
turns, independent of the ring. (Round 2, R2-4: the fallback raises the timer
latch itself; the tick is no longer in the bound.)

DRM thread wake and EMU10K1 work: `lk.thread_pending`, respectively
`c->queued_work`, is set in the caller's interrupts-off section before the
raise and read by the callback.

## 5. Every `kwork_queue` caller in `src/kernel`

"Today" is the code before this change (integration head `a83b8efa5`).

| Caller | What a refusal did | Safe? | Change |
| --- | --- | --- | --- |
| `core/registry.c` `chain_irq` -> `chain_resume` | `chain_quarantine(irq)`: line masked until the next boot, every member's lease quarantined | no: devices lost | latch per line (IC-1) |
| `core/registry.c` `chain_detach`, `chain_irq` (twice) -> `chain_detached_report` | `detach_queued` stayed false; asked again by the next pass on that line or by a deferred pass's `chain_resume` | no: on a line that makes no further pass the `[irq] member_detached` record is never written and the name keeps its member slot | latch per line (IC-3) |
| `core/sync.c` `ktimer_tick` -> `timer_work` | ignored; the next tick asked again | no: every due timer waits for a tick that finds a free slot | latch (IC-4) |
| `core/sync.c` `timer_rearm_refused` -> `timer_refused_work` | ignored; the record stayed in its ring until another timer was refused | no: a timer is recorded once, the `[kmod] rearm_refused` record can stay unwritten | latch (IC-5) |
| `drivers/video/linuxdrm/irq_kernel.c` `lk_thread_queue` -> `lk_thread_worker` | `-ENOMEM` with the shared line held; the layer disabled the action | no: the line stays masked for every member until the module's `free_irq` | latch (IC-6) |
| `drivers/emu10k1/port.c` `emu_linux_work_submit` -> `work_run` | context error `-EIO`, the card inhibited | no: device lost until the driver restarts | latch per context (IC-7) |
| `core/sync.c` `kwait_wake_irq`, `wait_irq_work` -> `wait_irq_deferred` | the queue's `notification` timer armed for the current tick | yes, after IC-4: the timer service no longer needs the ring; bound one tick plus the worker's turns (section 4) | none in round 1; round 2 (R2-4): the refusal also raises the timer latch, so the bound is the worker's turns |
| `arch/pic_pit.c` `timer_irq` -> `shared_tick_work` | ignored | yes: periodic (every 100 ticks), its work is `proc_notify()` and the shared page, both of which read the current state; a refused period costs one more period | none |
| `audio/vm_source.c` `audio_vm_output_poll` -> `output_log` | result checked: `pending->queued = false`, the next poll asks again | yes: a once-a-second diagnostic snapshot of cumulative counters with its own retry | none |
| `probes/registry_probe.c` `deferred_pass` -> `fixture_fill` (new) | never refused: the probe stops at 64 pending | yes: test entries that fill the ring | new |

Callers already converted by fx-w32wake: `proc/lease_input.c` `wake_work`
(round 2), `drivers/i8042.c` `input_work` and `drivers/com.c`
`service_deferred` (round 3).

`kwork_queue` remains exported to modules (`CKM_EXPORT_RETAINS`); no module
calls it today. The rule for a new caller follows from the table: a ring
entry is for work whose loss is repaired by its own caller or by its next
period; work that must run for a masked interrupt source, a held line or a
record written once is a latch.

## 6. The unclaimed-pass detector and Linux `note_interrupt`

CiukiOS (`core/registry.c` `chain_finish`, `ciuki/registry.h`
`IRQ_CHAIN_STUCK_PASSES` 1000):

- a complete pass that no member claimed counts
  (`stats.consecutive_unclaimed++`); a claimed pass resets the count to 0; a
  pass on which a member published an asynchronous delivery or a thread hold
  (`c->pending`) is neither counted nor reset unless it was also claimed;
- at 1000 the line is masked for the rest of the boot and every member's
  lease is quarantined; nothing polls the members afterwards;
- there is no time window: the 1000 unclaimed passes may be spread over any
  time, as long as no claimed pass falls between them.

Linux v6.12 `kernel/irq/spurious.c` `note_interrupt`:

- `if (unlikely(action_ret == IRQ_NONE)) { if (time_after(jiffies,
  desc->last_unhandled + HZ/10)) desc->irqs_unhandled = 1; else
  desc->irqs_unhandled++; desc->last_unhandled = jiffies; }`, with the
  comment "If we are seeing only the odd spurious IRQ caused by bus
  asynchronicity then don't eventually trigger an error, otherwise the
  counter becomes a doomsday timer for otherwise working systems";
- `desc->irq_count++; if (likely(desc->irq_count < 100000)) return;
  desc->irq_count = 0; if (unlikely(desc->irqs_unhandled > 99900)) { ...
  printk(KERN_EMERG "Disabling IRQ #%d\n", irq); desc->istate |=
  IRQS_SPURIOUS_DISABLED; desc->depth++; irq_disable(desc);
  mod_timer(&poll_spurious_irq_timer, jiffies + POLL_SPURIOUS_IRQ_INTERVAL);
  } desc->irqs_unhandled = 0;`;
- `poll_spurious_irqs` then calls the actions of every disabled line every
  `HZ/10` (`try_one_irq(desc, true)`): the devices keep working, slowly;
- a woken thread defers the analysis to the next interrupt
  (`SPURIOUS_DEFERRED`, `threads_handled`).

| | CiukiOS | Linux v6.12 |
| --- | --- | --- |
| What counts | consecutive unclaimed passes | unhandled interrupts among the last 100,000 |
| Threshold | 1000 in a row | more than 99,900 of 100,000 |
| Reset | one claimed pass | an unhandled interrupt more than 100 ms after the previous unhandled one restarts the count at 1; the count is cleared at every 100,000th interrupt |
| Time window | none | 100 ms between unhandled interrupts |
| After the trip | line masked for the boot, members' leases quarantined | line disabled, the actions polled every 100 ms |
| Passes with deferred recognition | not counted | judged at the next interrupt by the threads' handled count |

On a line that is stuck asserted with no member claiming it both detectors
trip, CiukiOS after 1000 passes and Linux after 100,000 interrupts. They
differ on a line whose members work but which also takes unclaimed passes at
a low rate (a source acknowledged by another path before its handler runs, a
device without a driver that asserts now and then): with no claimed pass in
between, CiukiOS accumulates them without limit in time and quarantines at
the 1000th; Linux restarts its count whenever two unhandled interrupts are
more than 100 ms apart and never trips. CiukiOS also has no poll after the
trip. Neither is changed here (IC-2); section 8 states the decision.
(Round 2, R2-1, section 9.2: both differences are removed; the table's left
column describes the code before round 2.)

## 7. The registry boot probe

`probes/registry_probe.c` compiles `core/registry.c` a second time with
private state and fake PIC, register and work boundaries (the "production
shadow"). Its work boundary was `kwork_queue` -> `fixture_queue`, one slot.
Now:

- `kwork_latch_raise` -> `fixture_latch_raise`: a model of `core/work.c`'s
  latch (raised bit, FIFO through the latch's own link, the bit cleared
  before the callback), drained by `fixture_drain` in the probe's thread. The
  existing sequence (two members, removal, 1000 unclaimed passes, quarantine)
  runs on it with unchanged records: the quarantine pass raises the line's
  detach latch and its continuation latch, and the drain writes both reports.
- `irq_budget_elapsed` -> `fixture_elapsed`: the measured time plus a virtual
  cost a fixture member can add, so that a pass can exceed the 100 us budget
  without the probe holding interrupts off for that long.
- `deferred_fixture`, on a second shadow line (an index of the fixture's
  private chain state; no PIC or device is behind it): members `fixture-c`
  and `fixture-d`; `fixture-c` costs 200 us (virtual). One pass: `fixture-c`
  runs in the "interrupt", the budget is exceeded, the line is masked, the
  latch raised, `fixture-d` has not run; a second dispatch (as latched by the
  PIC) does nothing. The continuation runs `fixture-d` in thread context with
  the line masked, writes `[irq] budget exceeded`, unmasks once after the
  EOI. This is done twice:
  1. `latch=model`: the fixture's latch model, drained in the probe's thread.
  2. `latch=production`: the probe first fills the production work ring to
     `KWORK_CAPACITY` entries (`fixture_fill`; it stops at 64 pending, so
     nothing is refused or counted lost; interrupts stay on, and the worker
     cannot take an entry before the probe sleeps because the kernel is not
     preemptible), then makes the pass with the raise forwarded to
     `core/work.c`'s `kwork_latch_raise`, and sleeps (1 ms at a time, at most
     2 s) until the device worker has run the shadow chain's `chain_resume`
     and the 64 entries. This is the state in which the continuation used to
     be refused and the line quarantined.

Records added (probe `registry`, event `DATA`), with the values a passing run
shows:

```
case=deferred_irq irq=<n> latch=model budget_us=200 callbacks_c=1 callbacks_d=1 held=1 resumed=1 quarantined=0 ok=1
case=deferred_irq_ring_full irq=<n> latch=production ring=64 capacity=64 entries=<e> entries_first=<0 or 1> entries_run=<e> worker=1 held=1 resumed=1 quarantined=0 ok=1
```

`held`: after the pass the line was masked, `deferred`, the latch raised,
`fixture-d` not yet called, one mask write. `resumed`: afterwards not
deferred, not quarantined, unmasked once, `fixture-d` called once in thread
context, one budget record, both members still attached. `ring`: entries
pending in the production ring when the latch was raised. `entries`: how many
the probe added to fill it (64, less when another producer's entry was
pending at that instant). `entries_first`: how many of them ran before the
continuation (0, or 1 when a ring entry was owed its turn). `entries_run`:
how many had run when the probe stopped waiting. `worker`: the continuation
ran on the device worker.

The QEMU check (the lead; one QEMU at a time under the usual caps, on the
canonical image):

```
python3 scripts/test/run.py f1-input --case registry
python3 scripts/test/run.py f1-input --case registry-qemu-desktop-1998
python3 scripts/test/run.py f1-input --case registry-qemu-desktop-2002
```

`tests/suites/f1-input.json` requires for each: the two records above exactly
once with `held=1 resumed=1 quarantined=0 ok=1`, `ring=64 capacity=64
worker=1 entries_first<=1` and `entries_run` equal to `entries` on the
second, the existing
`shared_irq` and `stuck_irq` records unchanged (`callbacks_a=2
callbacks_b=1003 passes=1003 unclaimed=1000 eois=1003`), `irq_owner_errors=0`
and `END status=PASS reason=lifecycle`. In the serial capture of that boot no
`[work] lost=` record should follow the probe's `BEGIN` because of it (the
probe never asks for a 65th entry; a record there would come from another
producer refused while the ring was full, which is the case this lane makes
harmless).

## 8. Decisions for the lead

1. **The detector's threshold and window** (section 6). Options: (a) keep
   1000 consecutive passes with no window, as now; (b) add Linux's window
   (an unclaimed pass more than 100 ms after the previous unclaimed pass
   restarts the count at 1) and keep 1000; (c) Linux's numbers (more than
   99,900 unclaimed of 100,000 passes) with the window; (d) also poll the
   members of a tripped line every 100 ms instead of quarantining their
   leases, as `poll_spurious_irqs` does. (b) removes the one case in which
   CiukiOS quarantines a line Linux keeps, at the cost of one tick stamp per
   unclaimed pass; (c) lengthens the time a stuck line holds the CPU from
   1000 to 100,000 passes; (d) is a larger change (the lease model has no
   "polled" state for a chain member). Not changed in this lane.
2. **A latch a module may own.** `EMU10K1.CKM` (kernel-modules.md) will move
   `emu10k1/port.c`, with its three latches and their callback, into a
   module. `kwork_latch_raise` is not exported and a latch has no cancel.
   The module step needs either an exported latch with cancel and flush
   (`kwork_references` already counts raised latches for the unload scan) or
   the three latches kept in a built-in part of the audio class.
3. **The `coalesced` number of `[cpu] deferred`** (IC-10) keeps its name and
   now adds latch folds. The alternative is a second field for the folds,
   which changes the record's format.
4. **`kwait_wake_irq` could skip the tick** it still waits for with a full
   ring (section 4): the fallback could raise the timer latch itself after
   arming the notification for the current tick. Not done: the directive
   asks for the timer service as a latch, and the remaining bound is 1 ms.

## 9. Round 2 (2026-11-28): the lead's four decisions

Directive, "Round 2 (2026-11-27 23:45, lead decisions)". Sources read on
2026-11-27 and 2026-11-28 from
`https://raw.githubusercontent.com/torvalds/linux/v6.12/<path>`:
`kernel/irq/spurious.c`, `kernel/irq/manage.c`, `kernel/irq/chip.c`,
`kernel/irq/handle.c`, `kernel/workqueue.c`.

### 9.1 Decisions

R2-1. **The stuck-line detector is Linux `note_interrupt`, and a disabled
   line is polled as `poll_spurious_irqs` polls it** (9.2). It replaces the
   rule of 1000 consecutive unclaimed passes and its consequence (line
   masked for the boot, every member's lease quarantined).
R2-2. **A latch may be owned by a module**: `kwork_latch_raise` is exported
   and retains; `kwork_latch_cancel`, `kwork_latch_flush` and
   `kwork_latch_cancel_sync` are its releases (9.3). EMU10K1 uses them.
R2-3. **`[cpu] deferred` prints `coalesced=` (ring) and `latch_folds=`
   (latches) apart** (9.4).
R2-4. **`kwait_wake_irq` with a full ring raises the timer latch itself**
   (9.5).

### 9.2 The detector and the poll

Linux v6.12 `kernel/irq/spurious.c`, and what `core/registry.c` does for each
statement. A "pass" is one call of every member of the line
(`chain_pass`); `claimed` is a member's `true` (Linux `IRQ_HANDLED`),
`pending` is a member that published an asynchronous delivery
(`irq_chain_pending`) or a thread hold (`irq_chain_thread_hold`): Linux
`IRQ_WAKE_THREAD`. `stats.async_handled` is Linux `desc->threads_handled`
(`kernel/irq/manage.c` `irq_thread`: `if (action_ret == IRQ_HANDLED)
atomic_inc(&desc->threads_handled);`): a delivery or thread completed as
recognised.

| Linux `note_interrupt` | CiukiOS `chain_note` |
| --- | --- |
| `if (desc->istate & IRQS_POLL_INPROGRESS \|\| irq_settings_is_polled(desc)) return;` | `if (c->polling) return;` a poll pass is not judged |
| `if (action_ret & IRQ_WAKE_THREAD) { if (action_ret == IRQ_WAKE_THREAD) { if (!(desc->threads_handled_last & SPURIOUS_DEFERRED)) { desc->threads_handled_last \|= SPURIOUS_DEFERRED; return; }` | `pending && !claimed`: the first such pass sets `spurious_deferred` and returns |
| `handled = atomic_read(&desc->threads_handled); handled \|= SPURIOUS_DEFERRED; if (handled != desc->threads_handled_last) { action_ret = IRQ_HANDLED; desc->threads_handled_last = handled; } else { action_ret = IRQ_NONE; }` | later ones compare `stats.async_handled` with `threads_handled_last`: changed is handled (and remembered), unchanged is unhandled; the deferred bit stays set |
| `} else { desc->threads_handled_last &= ~SPURIOUS_DEFERRED; }` | `pending && claimed`: `spurious_deferred = false` |
| `if (unlikely(action_ret == IRQ_NONE)) { if (time_after(jiffies, desc->last_unhandled + HZ/10)) desc->irqs_unhandled = 1; else desc->irqs_unhandled++; desc->last_unhandled = jiffies; }` | the same with the 1 ms tick: `(int64_t)(now - (last_unhandled + IRQ_CHAIN_GAP_MS)) > 0` restarts the count at 1 |
| `if (likely(!desc->irqs_unhandled)) return;` | the same: a line with no unhandled interrupt is not counted |
| `desc->irq_count++; if (likely(desc->irq_count < 100000)) return; desc->irq_count = 0;` | `IRQ_CHAIN_WINDOW` 100000 |
| `if (unlikely(desc->irqs_unhandled > 99900)) { __report_bad_irq(desc, action_ret); printk(KERN_EMERG "Disabling IRQ #%d\n", irq); desc->istate \|= IRQS_SPURIOUS_DISABLED; desc->depth++; irq_disable(desc); mod_timer(&poll_spurious_irq_timer, jiffies + POLL_SPURIOUS_IRQ_INTERVAL); }` | `IRQ_CHAIN_UNHANDLED` 99900; `chain_disable`: mask, `stats.disabled`, the record below, the poll timer armed for `IRQ_CHAIN_POLL_MS` (100) later |
| `desc->irqs_unhandled = 0;` | the same |

Not taken from `note_interrupt`: `bad_action_ret` (a member answers a C
`bool`, there is no bogus value) and `try_misrouted_irq` (the `irqfixup` and
`irqpoll` boot options, off by default in Linux).

The comment of the 100 ms rule is the reason for the whole change: "If we
are seeing only the odd spurious IRQ caused by bus asynchronicity then don't
eventually trigger an error, otherwise the counter becomes a doomsday timer
for otherwise working systems". The rule this replaces was that timer:
1000 unclaimed passes at any rate, with no claimed pass between them, took
the line and every device on it for the boot.

**The disabled state.** `stats.disabled` (Linux `IRQS_SPURIOUS_DISABLED`):

- the line is masked at the PIC and stays masked: `chain_irq` returns at
  once for an interrupt the PIC had latched (Linux `kernel/irq/chip.c`
  `handle_level_irq`: `if (unlikely(!desc->action ||
  irqd_irq_disabled(&desc->irq_data))) { desc->istate |= IRQS_PENDING; goto
  out_unlock; }`), a deferred pass's continuation and the end of a thread
  hold do not unmask it (`kernel/irq/manage.c` `irq_finalize_oneshot`:
  `!irqd_irq_disabled(&desc->irq_data)`);
- the members stay attached and their leases stay `ACTIVE`: nothing is
  quarantined, no driver is told anything, no driver changes;
- the record is written once per attached member by the line's latch (the
  trip masks, sets `deferred` and raises `chain_latch`, like any deferral):
  `[irq] quarantined irq=<n> owner=<name> unclaimed=<u> window=100000
  mode=poll`, `<u>` the unhandled count that tripped (99,901 to 100,000).
  The record name is kept (lead decision); `mode=poll` distinguishes it
  from the final quarantine, `mode=masked`, whose `unclaimed` and `window`
  are the detector's counts at that instant. The mode and the count are the
  event's (`report_poll`, `tripped`), not the line's state when the worker
  writes the record: a member added between the trip and that turn has
  enabled the line again (below), and the record is still the trip's, for
  every member then attached.

`chain_note` runs with interrupts off wherever the pass ends, as
`note_interrupt` runs under `desc->lock`: in the interrupt, and in the
continuation of a pass that exceeded its budget (`chain_resume` takes the
section around `chain_finish`; `irq_chain_thread_complete` and
`irq_chain_resolve_pending` change `async_handled` from any context). An
interrupt therefore never finds a line disabled with the window's counts
still standing or its poll not yet armed.

**The poll.** Linux: `static void poll_spurious_irqs(struct timer_list
*unused) { ... for_each_irq_desc(i, desc) { ... if (!(state &
IRQS_SPURIOUS_DISABLED)) continue; local_irq_disable(); try_one_irq(desc,
true); local_irq_enable(); } ... mod_timer(&poll_spurious_irq_timer, jiffies
+ POLL_SPURIOUS_IRQ_INTERVAL); }` with `#define POLL_SPURIOUS_IRQ_INTERVAL
(HZ/10)`, and `try_one_irq` sets `IRQS_POLL_INPROGRESS` and calls
`handle_irq_event(desc)`: every action through the interrupt's own path.

CiukiOS: one `ktimer` for all lines (`chain_poll_timer`). Its callback runs
in the timer service, which may not yield, so it only raises
`chain_poll_latch`; that latch's turn (`chain_poll_work`) makes, for each
disabled line that has a member, one pass with interrupts off
(`chain_pass(irq, true)`: the same function as the interrupt's pass, with
`polling` set), yields between lines and arms the timer for 100 ms later.
Both steps are latches, so a full work ring delays the poll by turns, not
by ticks, and cannot drop it. A poll pass that exceeds the interrupt budget
(`CRIT_BUDGET_US`) is continued by `chain_resume` like an interrupt's and
leaves the line masked. A member's handler needs no change: it is called as
in an interrupt (IF clear, one pass, its own source only).

Differences from Linux that remain, each deliberate:

| | Linux | CiukiOS | Why |
| --- | --- | --- | --- |
| Re-arming the poll | unconditional once a line was disabled | while a disabled line has a member | a line whose members are all removed has nothing to call; `irq_chain_add` re-enables the line anyway |
| Lines polled | shared actions only (`IRQF_SHARED`, not `__IRQF_TIMER`, not per-CPU, not nested) | every chain line | the chain holds only shareable PCI lines (`irq_chain_add` requires a shareable claim) |
| Context of the poll | timer softirq | the device worker (two latch turns) | CiukiOS runs expired timers there (F0-46) |
| Report | `__report_bad_irq`: "nobody cared", stack dump, handler list, at most 100 times | one `[irq] quarantined ... mode=poll` record per member | the record the trial analyses already read |

**Re-enabling.** Linux `kernel/irq/manage.c` `__setup_irq`: "Reset broken
irq detection when installing new handler" (`desc->irq_count = 0;
desc->irqs_unhandled = 0;`) and "Check whether we disabled the irq via the
spurious handler before. Reenable it and give it another chance." (`if
(shared && (desc->istate & IRQS_SPURIOUS_DISABLED)) { desc->istate &=
~IRQS_SPURIOUS_DISABLED; __enable_irq(desc); }`; the non-shared path clears
the flag as well). `irq_chain_add` does the same: both counts to zero,
`disabled` cleared, the line unmasked (at once, or by the continuation or
the thread completion that still holds it). This is the path by which a
device that asserted without a driver gets its line back when its driver
attaches. If the line is still stuck it is disabled again after the next
window (host test: `disables == 2`).

**What quarantine still means.** `stats.quarantined`: a member record that
no longer matches its registry claim (`chain_service`). Unchanged: masked
for the boot, every member's lease quarantined, members detached,
`irq_chain_add` refused. A poll pass finds such a record too.

**Cost of the trip.** A stuck line now makes 100,000 passes before it is
disabled instead of 1000. With the per-member budget of the chain (a pass
is bounded by `CRIT_BUDGET_US`, 100 us, before it defers) the worst case is
about 10 s of interrupt time; a typical empty pass on the trial machine is a
few microseconds per member (well under a second in all). This is Linux's
behaviour and was named in round 1's option (c).

### 9.3 A latch a module may own

Linux v6.12 `kernel/workqueue.c`:

- `cancel_work` (`__cancel_work(work, 0)`: `work_grab_pending`, then
  `set_work_pool_and_clear_pending`): "If @work is pending, it's dequeued";
  it does not wait.
- `flush_work`: "wait for a work to finish executing the last queueing
  instance ... Wait until @work has finished execution. @work is guaranteed
  to be idle on return if it hasn't been requeued since flush started.
  Return: %true if flush_work() waited for the work to finish execution,
  %false if it was already idle."
- `cancel_work_sync` (`__cancel_work_sync`: `ret = __cancel_work(work,
  cflags | WORK_CANCEL_DISABLE); ... if (wq_online) __flush_work(work,
  true); if (!(cflags & WORK_CANCEL_DISABLE)) enable_work(work); return
  ret;`): "Cancel @work and wait for its execution to finish. This function
  can be used even if the work re-queues itself or migrates to another
  workqueue. On return from this function, @work is guaranteed to be not
  pending or executing on any CPU as long as there aren't racing enqueues.
  ... Returns %true if @work was pending, %false otherwise." The work is
  disabled for the duration, which is how a self-requeueing work is caught.

`ciuki/work.h`, `core/work.c`:

| Call | Context | Does | Returns |
| --- | --- | --- | --- |
| `kwork_latch_raise` (exported, `CKM_EXPORT_RETAINS(kwork, kwork_latch_cancel_sync)`) | any | as before; a raise while the owner's `cancel_sync` waits is dropped and counted (`latch_dropped`) | nothing |
| `kwork_latch_cancel` (exported) | any | takes a raised latch off the list (`latch_cancelled`); a running callback is not touched | whether it was raised |
| `kwork_latch_flush` (exported) | task | waits, at most 1 s, for the turn that is raised and the callback that is running at the call; a turn raised later is not waited for | true when that work finished or the latch was idle; false on timeout or from the work thread when there is something to wait for |
| `kwork_latch_cancel_sync` (exported) | task | disables the latch, withdraws it, waits at most 1 s for a running callback, enables it again | true when the latch is neither raised nor running on return; false on timeout or from the work thread for the callback it is running |

Linux returns "was pending" (`cancel_work_sync`) and "waited" (`flush_work`).
The two waits here return "quiet", as `ktimer_shutdown_sync` and
`kwork_flush_matching` do: an unload needs to know that nothing of the
module can still run; "was raised" is `kwork_latch_cancel`'s answer. The
waits are bounded to one second (Linux waits without bound); a module whose
callback does not return is refused its unload by the scan, below.

The waits keep no record of the waiter in `core/work.c`: a flush waits on a
predicate over the latch's own count of settled turns (`settled`: turns that
ran to their end or were withdrawn; the worker adds one in the same
interrupts-off section that ends "running"), a cancel-and-wait on "this
latch's callback is not running". A task destroyed while it waits therefore
leaves nothing behind in the work queue (its wait is unlinked by
`ksync_task_exit`). One state does outlive such a task: the disable depth of
`kwork_latch_cancel_sync`, so a caller destroyed inside that wait (at most
one second) leaves the latch disabled until its owner is unloaded; Linux's
`cancel_work_sync` cannot be interrupted at all. The latch must stay valid
while it is raised, while its callback runs and during a wait.

**Unload.** `kwork_references(lo, hi)` (KM10.7) counts a raised latch whose
node, callback or argument lies in the module, and the running one (the
node is new in round 2; callback and argument were counted). The build
refuses a module that imports `kwork_latch_raise` without
`kwork_latch_cancel_sync` (`scripts/kmod_exports.py` `check_retains`: the
`kwork` table has its scanner and the release is an export). A module's
exit therefore is: stop the interrupt source, `kwork_latch_cancel_sync` each
latch, and the scan finds nothing.

**Users.**

| Latch | Storage | Round 2 |
| --- | --- | --- |
| `drivers/emu10k1/port.c` `work_latch[3]` | built in today, module storage after the `EMU10K1.CKM` step | `emu_linux_work_cancel` (upstream's `cancel_work_sync`: `emu10k1.c` `snd_emu10k1_suspend`, `emu10k1_main.c` `snd_emu10k1_free`) also withdraws the raised latch (`kwork_latch_cancel`); its callers hold the platform mutex every work function runs under, so the function is not running. The release (`native.c` `emu10k1_restore`, after the context is gone and the mutex dropped) calls `emu_linux_work_shutdown` = `kwork_latch_cancel_sync`. The release's result is unchanged |
| `drivers/video/linuxdrm/irq_kernel.c` `lk_thread_latch` | kernel (the file is kernel platform, `scripts/build_kernel.py`); its callback enters the display module | `lk_thread_complete` withdraws a turn still owed for the hold it ends (`kwork_latch_cancel`), as it cancelled the ring entry before round 1. No wait: the callback enters the module only under the render3d lock with the device active |
| `core/registry.c` (`chain_latch`, `detach_latch`, `chain_poll_latch`), `core/sync.c` (`timer_latch`, `timer_refused_latch`), `drivers/i8042.c`, `drivers/com.c`, `proc/lease_input.c` | kernel, callbacks in the kernel | none needed: nothing of theirs is unloaded |

No module (`.CKM`) uses a latch today (checked: every `kwork_latch` user is
in a file `scripts/build_kernel.py` links into `VMM.ELF`).

### 9.4 `[cpu] deferred`

```
[cpu] deferred max_turn_us=%llu max_service_us=%llu coalesced=%llu latch_folds=%llu turn_violations=%llu service_violations=%llu
```

`coalesced` is `kwork_stats.coalesced` (ring) and `latch_folds` is
`kwork_stats.latch_coalesced`. IC-10's sum is undone. The record's schema
changes by one key (`apps/hwreport/log_schema.inc` is regenerated by the
lead; `scripts/gen_log_schema.py --check` fails until then, 9.7).

### 9.5 `kwait_wake_irq` with a full ring

`core/sync.c` `wait_irq_request` (the one place that asks for a queue's next
notification turn, from `kwait_wake_irq` and from `wait_irq_work`): when
`kwork_queue` refuses, `ktimer_arm(&q->notification, g_ticks, ...)` as
before and then `kwork_latch_raise(&timer_latch)`. `timer_work` transfers
expired timers first when its turn finds the due FIFO empty, so that turn
serves the notification. The interrupt does no timer-tree work beyond its
own arm (the transfer of at most `KTIMER_IRQ_BATCH` entries stays in the
worker). Contract: `execution-abi.md`, F0-46 Amendment 3.

Linux has no bounded queue between an interrupt's wake and the sleeper
(`kernel/sched/core.c` `try_to_wake_up`); the nearest thing, the expired
timer service, is the pending bit quoted in section 2.

### 9.6 The registry boot probe

The shadow chain's clock and timer are boundaries too
(`deadline_after_ms` -> the fixture's virtual tick, `ktimer_arm` -> a record
of the armed poll), so the 100 ms rules do not depend on how long the boot's
passes take. `stuck_fixture`, on the shadow line with member `fixture-b`
alone:

1. three unclaimed passes 101 ms apart: each leaves the unhandled count at 1;
2. 99,997 more with no gap: the 100,000th interrupt counted finds 99,998
   unclaimed and disables the line, at that pass and not before; one mask
   write; the member's lease `ACTIVE`; the poll armed for 100 ms later; one
   `[irq] quarantined ... unclaimed=99998 window=100000 mode=poll` record;
3. a latched dispatch runs nothing;
4. three polls (the timer's callback, then the poll latch's turn): the
   member called with interrupts off each time, the third one claimed, the
   timer armed again each time, the detector's counts untouched;
5. a new member re-enables the line (unmasked, a claimed pass served).

Records (probe `registry`, event `DATA`); `shared_irq` now reports
`callbacks_b=3` (it is written before the stuck fixture):

```
case=stuck_irq owner=fixture-b window=100000 threshold=99900 restarts=3 passes=100000 unclaimed=100000 counted=99998 disabled=1 quarantined=0 masked=1 eois=100000 ok=1
case=stuck_irq_poll owner=fixture-b gap_ms=100 poll_ms=100 lease_active=1 reported=1 polls=3 claimed=1 callbacks_if0=3 callbacks_b=100004 rearmed=3 reenabled=1 ok=1
```

The QEMU check is the one of section 7 (the three `registry` cases of
`f1-input`); `tests/suites/f1-input.json` requires the two records above
exactly once with these values. The probe now makes 100,000 fixture passes
instead of 1000; the cases keep their 120 s timeout, which the lead should
confirm on the first run (the host harness makes them in well under a
second).

### 9.7 For the lead

1. `apps/hwreport/log_schema.inc` must be regenerated
   (`python3 scripts/gen_log_schema.py`): `[cpu] deferred` gains
   `latch_folds=`, `[irq] quarantined` gains `window=` and `mode=`, and the
   probe's `stuck_irq` record changes and `stuck_irq_poll` is new.
2. The trial analyses and tools that read `[irq] quarantined` should treat
   `mode=poll` as "line disabled by the detector, devices polled", not as
   devices lost.
3. `irq_chain_add` on a disabled line re-enables it (Linux `__setup_irq`).
   It is part of the same Linux mechanism and was not named in the
   decision; stated here in case the lead wants the line to stay polled.
