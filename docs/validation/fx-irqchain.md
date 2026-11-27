# fx-irqchain: interrupt continuations that cannot be refused

Directive `docs/directives/fx-irqchain.md`, 2026-11-27. Design:
`docs/design/irq-continuations.md` (the defect, sources, decisions IC-1 to
IC-9, the table of every `kwork_queue` caller, the comparison with Linux
`note_interrupt`, the probe's QEMU check); `docs/design/execution-abi.md`,
F0-46 Amendment 2 (the timer contract). Host evidence only: no QEMU run, no
image, nothing on the trial machine. Exact commands and exit codes are in the
implementer report (`build/codex/irqchain-report.md`).

The work ring was not seen full on the trial machine (boot 086: at most 3 of
64 slots pending). Every test below forces it full.

## What changed

- `core/registry.c`: `chain_latch[16]` and `detach_latch[16]`, their
  callbacks set by `irq_chain_add` at a line's first member; `chain_irq`
  raises the line's continuation latch (the refusal branch and its
  `chain_quarantine` are gone); `chain_detach` raises the line's report latch
  in every context; `detach_queued` and the two retry loops of `chain_irq`
  removed. `ciuki/registry.h`: the contract comment.
- `core/sync.c`: `timer_latch` (raised by `ktimer_tick`), `timer_refused_latch`
  (raised by `timer_rearm_refused`).
- `drivers/video/linuxdrm/irq_kernel.c`: `lk_thread_latch`; `lk_thread_queue`
  no longer returns `-ENOMEM`; the token argument and the cancel at
  completion are gone (the callback serves the hold that is pending).
- `drivers/emu10k1/port.c`: `work_latch[3]`; `emu_linux_work_submit` no
  longer sets the context error on a refusal.
  `tests/host/audio/emu10k1_symbols.py`: the audited import `kwork_queue`
  became `kwork_latch_raise`.
- `core/cpustat.c`: the `[cpu] deferred` record's `coalesced` number is the
  ring's coalesced count plus the latches' folds (design IC-10).
  `tests/host/t23_vm_clock_test.c` reads the same sum.
- `probes/registry_probe.c`: the work boundary is a model of the latch; a
  virtual member cost (`fixture_elapsed`); `deferred_fixture` with two new
  records. `tests/suites/f1-input.json`: two predicates in each of the three
  `registry` cases. `tests/host/test_runner.py`: the two fabricated records.
- Fixtures that compile `core/sync.c`'s timer region or `core/registry.c`
  with their own work-queue fake gained the latch beside it:
  `tests/host/proc/signal_test.c`, `tests/host/test_signal_fault_records.py`,
  `tests/host/serial_audio_test.c` (the same one deferred callback as their
  ring fake), `tests/host/ata_test.c`, `tests/host/render3d_atomic_sync.c`
  (nothing deferred runs there, as before),
  `tests/host/accellost_worker_test.c`,
  `tests/host/nv2d_nv61_platform_test.c`, `tests/host/v86_test.c` (unexpected
  there, as the ring entry was).

No ABI record, syscall number, public header or user-visible string changed.

## The shared interrupt chain (`tests/host/kernel_sync_test.c`)

Production `core/registry.c`, `core/irq_budget.c`, `core/sync.c` and
`core/work.c` with the harness's PIC and scheduler boundary. `fill_ring`
queues 64 distinct entries and checks that a 65th is refused and counted;
`fill_ring_again` tops the ring up the same way. `test_irq_chain`, line 9,
the ring full throughout:

| Case | Checked |
| --- | --- |
| a complete claiming pass | no mask write, no latch raised |
| a pass that exceeds the budget after its first member | line masked once, `deferred`, `chain_latch[9]` raised, second member not yet called; ring still 64, no loss counted, both leases ACTIVE |
| a dispatch the PIC had latched while the pass is deferred | nothing runs, no second raise (no fold counted) |
| the worker's next turn | the continuation, before any of the 64 entries: second member called in thread context with the line masked, one `[irq] budget exceeded` record, one unmask, not quarantined, two members, both leases ACTIVE |
| the next interrupt, ring still full | both members called, no mask write |
| three more deferrals in a row | each finished within two worker turns (one ring entry waits through each latch turn); never quarantined |
| a member quarantines its own lease from thread context; the line makes no further pass | `detach_latch[9]` raised, no loss counted; within two turns `[irq] member_detached irq=9 owner=irq-a` is written and the slot's name cleared; the peer stays ACTIVE and unmasked |
| a new member on that line | takes the freed slot 0 and is called by the next pass |
| `IRQ_CHAIN_STUCK_PASSES` unclaimed passes, ring full | line quarantined and masked, the lease QUARANTINED, both latches raised, no loss counted; the worker then writes `member_detached` and one `[irq] quarantined` record; counters balanced at the end |

`test_chain_smi_budget` (the third genuine overrun detaches the offender in
a deferred pass) now runs that pass with the ring full: the report and the
continuation used to compete for ring slots.

Before the change the second row ended with the line quarantined and both
leases QUARANTINED (the case's old assertion, "No continuation slot: line
and claims must remain quarantined").

## The timer service (`tests/host/kernel_sync_test.c`, `tests/host/timer_audio_load_test.c`)

`test_timer_ring_full`:

| Case | Checked |
| --- | --- |
| ten timers due, ring full, one tick | 2 due (`KTIMER_IRQ_BATCH`), `timer_latch` raised, ring still 64, no loss counted, nothing queued |
| 100 more ticks before the worker runs | fold into the bit: one latch pending |
| the worker's next turn | one timer callback, no ring entry first |
| 18 more turns, `g_ticks` unchanged | all ten timers done in ten latch turns that alternate with nine ring entries; nothing armed or due; latch clear |
| `kwait_wake_irq` on a queue with two waiters, ring full | its ring entry refused (loss counted), the queue's notification timer armed, nobody started |
| the next tick, then one worker turn | first waiter started, no ring entry first; the notification re-armed and already due again |
| two more turns, no further tick | one ring entry, then the second waiter started; notification inactive |
| a shut-down timer armed twice from an interrupt, ring full | refused and counted, `timer_refused_latch` raised, no loss counted; the next turn writes one `[kmod] rearm_refused` record; none later |

`timer_audio_load_test.c` `pit_full_ring` (the f0-46 full-ring test; the PIT
handler of `arch/pic_pit.c`, the production scheduler slice, `core/sync.c`,
`core/work.c`): 1000 timers due, the ring filled with 64 entries (a 65th
refused), one `timer_irq`. Before: `stats.lost==1` for the refused timer
request, the timers then cancelled. Now: the request is not refused
(`timer_latch.raised`, one latch pending), the first timer runs at the
worker's next turn before any ring entry, 64 more beside the 64 ring entries,
all 1000 with `g_ticks` still 1; a second part cancels due entries before
their turn (the owed turn runs nothing). The replay model of the same unit
(`tests/host/irq_work_replay.py`, `PIT-full-ring-1000-timers`) keeps the PIT
handler within its 100 us budget.

The fx-9 replay (`tests/host/t23_vm_clock_test.c`, trial 423b803a) has an
f0-46 control that must reproduce the trial's `[cpu] deferred coalesced`
rate. With the timer request a latch and the record adding latch folds the
control reads 2.41 coalesced works a millisecond and 193 device-work
demotions per 2 s (2.40 and 192 on the head before the change); the fx-9
rows are identical. Reading the ring's count alone, as before, the control
failed its own check (`coalesced_key>=2u*key_ms`): the one regression this
lane's change caused in an existing test, found by running every latency
unit.

## The DRM interrupt thread wake (`tests/host/linuxdrm_irq_kernel_test.c`)

`irq_kernel.c` on the DRI1 interrupt core with models of the registry, the
chain and the work queue. The ring of the model refuses every entry
throughout (and counts the requests: none is made); the latch model is
`core/work.c`'s (bit cleared before the callback). Checked: the wake raises
`lk_thread_latch` once per hold and returns 0; a second request for the same
hold raises nothing; the turn runs the thread under the 3D reservation and
the completion releases the hold; a hold ended before its turn leaves the
bit raised (no cancel) and that turn enters no module; a later hold raised
while such a turn is owed folds into the bit and is served by the one turn.
The latch on the production queue with the ring full is the work-queue
test's (`test_work_latch`, fx-w32wake round 2).

## The EMU10K1 hand-off (`tests/host/audio/emu10k1_test.c`)

The same model (a ring that refuses every entry, the latch): a submit raises
the context's latch and leaves `c->error` 0; a second submit of the pending
work raises nothing; the turn runs the work once; a submit cancelled before
its turn runs nothing; a further submit runs; no ring entry was asked for.

## The registry probe on the host (`tests/host/kernel_sync_test.c` `test_registry_probe`)

`probe_registry()` runs unchanged code paths plus `deferred_fixture`. Its
second pass goes through `core/work.c`: the test is the device worker while
the probe sleeps (`task_sleep_ms`, `task_yield` hooks). Checked: the two new
records, exactly

```
case=deferred_irq irq=11 latch=model budget_us=200 callbacks_c=1 callbacks_d=1 held=1 resumed=1 quarantined=0 ok=1
case=deferred_irq_ring_full irq=11 latch=production ring=64 capacity=64 entries=64 entries_first=0 entries_run=64 worker=1 held=1 resumed=1 quarantined=0 ok=1
```

one production latch raised and completed, 64 ring entries queued and run,
no loss counted, nothing pending; the fixture's latch model ran three latches
(the stuck sequence's detach report and continuation, the model pass's
continuation); registry counters and the existing records unchanged. (On the
host the production registry's line 11 is already quarantined by an earlier
test, so the probe reserves 10 and its second shadow line is 11; in QEMU the
expected lines are 11 and 10.)

## Mutation checks

`build/codex/irqchain-mutants.py`: each mutant applied to one kernel source
file, the named harness rebuilt and run; every mutant fails at a test check
(sources restored and verified by SHA-256). Harnesses: *sync*
`kernel_sync_test`; *pit* `timer_audio_load_test` (built and run by
`test_kernel_latency.py`'s own preparation); *drm*
`linuxdrm_irq_kernel_test`; *audio* `tests/host/audio/run.sh`.

| Mutant | Harness | Fails at |
| --- | --- | --- |
| chain continuation back on a ring entry, quarantine on refusal (the code before) | sync | the pass deferred with the ring full: `s.deferred && !s.quarantined && masked[9] && chain_latch[9].raised` |
| `chain_irq` does not raise the continuation | sync | the existing deferral case on line 10: second member called by the worker, one unmask |
| `chain_irq` raises without setting `deferred` | sync | `fake_irq`: the line is masked exactly while deferred, quarantined or held |
| detach report back on a ring entry outside a pass (the code before) | sync | the idle-line detach with the ring full: `detach_latch[9].raised`, no loss counted |
| `chain_detach` does not raise the report | sync | the same check |
| the line latches get no callback at the first member | sync | panic `work: latch without a callback` (exit 2) |
| timer service back on a ring entry (the code before) | sync; pit | `timer_latch.raised` after the tick with the ring full; `pit_full_ring`: `stats.lost==1 && timer_latch.raised` (the refused request counts a second loss) |
| `ktimer_tick` does not raise the timer latch | sync; pit | `test_timer_queue`: timers still armed after the drain; `pit_full_ring`, the same check (five other latency units fail as well: no timer is ever served) |
| `timer_work` does not continue (no transfer after its timer) | sync; pit | ten timers within 19 turns with no further tick; `pit_full_ring`: a worker turn with nothing to run |
| `rearm_refused` record back on a ring entry (the code before) | sync | `timer_refused_latch.raised` with the ring full |
| `rearm_refused` record not handed over | sync | the same check |
| DRM thread wake back on a ring entry, `-ENOMEM` on refusal (the code before) | drm | the first wake with the refusing ring: `!p.irq_thread_queue(...)` |
| DRM thread wake not raised | drm | the same assertion (`raised_latch`) |
| DRM thread callback runs without a pending hold | drm | the turn owed for an ended hold: `thread_runs == 1` |
| EMU10K1 submit back on a ring entry, `-EIO` on refusal (the code before) | audio | `emu10k1_test.c`: the submit with the refusing ring; and the symbol audit (`kwork_queue` is no longer an audited import) |
| latch waits behind the whole ring (`core/work.c`) | sync; pit | `test_work_latch` (the latch raised before `kwork_init`); `pit_full_ring`: first timer at the next turn, no ring entry first |
| probe: the production raise is not `core/work.c`'s | sync | the probe's END record is not PASS (the continuation never runs; the probe gives up after 2 s) |

17 mutants, 21 harness runs, none survived; the four harnesses pass on the
unmutated sources before the first mutant.

## Failures on this head that are not this lane's

The same commands were run on a copy of the integration head
(`git archive` of `a83b8efa5`, no change of this lane). These fail there in
the same way:

| Command | Failure (worktree and head alike) |
| --- | --- |
| `tests/host/test_native_layout_inventory.py` | `stale 0 unclassified 1; first: ['src/kernel/fs/mount.c:3287']` on the final tree. That file is not touched by this lane and it is the checker's only unclassified entry: no string added here needs a class. (The head copy is not a git tree, so the inventory cannot run there.) |
| `scripts/test/host_kernel_tests.sh` as one command | stops at the native layout group above and then at `tests/host/test_play_observer.py`: `audioroute_test.inc: 'audioroute_ids.inc' file not found` (generated by `tests/host/audio/run.sh`, which the script runs later; absent in a fresh `build/host`) |
| `test_kernel_latency.py` `test_pic_mask_write_sites` | the allowed list lacks `core/registry.c` `chain_thread_rearm` and four `drivers/sata_native.c` sites |
| `test_kernel_latency.py` `test_scheduler_and_sampler` | `channel_donation_test` crashes at `control_display_wait_test.c:294` (null `struct controller`); `fs/publish_fifo_test.c` does not link (`pmm_alloc_contig`, `fs_service`); the units after them are then not run by the test. Run one by one (`build/codex/irqchain-latency-units.py`) the 21 units give the same result on both trees (44 build and run steps, the same four non-zero: the two above and the expected failure of `cached_read_latency_test`'s negative control), including `timer_audio_load_test` and the six T23 replays |
| `registry_bar_size_test` | `registry_bar_size_test.c:185: pci_count() == NFN` |
| `v86_test`; `irq_work_replay.py` (its firmware-input replay) | link: `biosvm.c:1453: undefined reference to pmm_alloc_normal_run`. The replay's f0-46 models before that point pass on both trees (`PIT-full-ring-1000-timers` max 63 us of 100) |
| `signal_test` | `signal_scheduler.inc: redefinition of 'task_frame_boost'` (also in `proc_test.c:126`) |
| `tests/host/usb/run.sh` | `usb/latency_test.c:124: Assertion consumed[i]==REPORTS failed` |

## Not covered on the host

- The real interrupt, PIC and scheduler: the tests call the chain's handler
  with interrupts off and run `kwork_run_one` as the worker. The registry
  probe's `deferred_irq_ring_full` case is the check on the real worker; it
  needs QEMU (design, section 7: `python3 scripts/test/run.py f1-input --case
  registry`, and the two desktop twins).
- A real shared PCI line with two devices and a pass that exceeds the budget
  (an SMI inside the pass on the trial machine): only on hardware. Expected
  there: `[irq] budget exceeded irq=...` records as before, never followed by
  `[irq] quarantined` for that reason; no `[usb] irq_lost` caused by a full
  ring.
- The DRM thread wake and the EMU10K1 hand-off with the production work
  queue: tested on a model of the queue whose ring refuses every entry.
- A full work ring is produced by the tests, not observed on the trial
  machine.
