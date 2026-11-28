# Interrupt continuations that cannot be refused

Directive `docs/directives/fx-irqchain.md`, 2026-11-27. Follows fx-w32wake
rounds 2 and 3 (`docs/design/win32-personality-contract.md`, "Round 2" and
"Round 3"), which introduced the work latch (`ciuki/work.h`
`kwork_latch_raise`) and used it for the lease input wake, the PS/2 hand-off
and the COM continuation. Host evidence: `docs/validation/fx-irqchain.md`.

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
   lead.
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
IC-7. **The EMU10K1 port's `schedule_work` is a latch per context.**
   `drivers/emu10k1/port.c` `work_latch[3]`, one per static
   `emu_linux_contexts[]` entry. A refusal set the context's sticky error
   (`-EIO`), which inhibits the card until the driver starts again
   (`native.c`). The EMU10K1 driver is linked into `VMM.ELF` today, so the
   latch contract ("static kernel storage, no cancel, not exported to
   modules") holds. `docs/design/kernel-modules.md` plans `EMU10K1.CKM`; that
   step needs a latch a module may own (an exported raise with a cancel and
   a flush, as `kwork_cancel_matching`/`kwork_flush_matching` are for ring
   entries). It is a decision for the lead (section 8).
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
turns, independent of the ring.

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
| `core/sync.c` `kwait_wake_irq`, `wait_irq_work` -> `wait_irq_deferred` | the queue's `notification` timer armed for the current tick | yes, after IC-4: the timer service no longer needs the ring; bound one tick plus the worker's turns (section 4) | none |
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
