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
| `IRQ_CHAIN_STUCK_PASSES` unclaimed passes, ring full (round 1; replaced in round 2, below) | line quarantined and masked, the lease QUARANTINED, both latches raised, no loss counted; the worker then writes `member_detached` and one `[irq] quarantined` record; counters balanced at the end |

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

# Round 2 (2026-11-28)

Directive, "Round 2 (2026-11-27 23:45, lead decisions)": the four decisions
of round 1's report. Design: `docs/design/irq-continuations.md`, section 9
(R2-1 to R2-4, the line-by-line table against Linux `note_interrupt`, the
latch API against Linux `cancel_work` / `flush_work` / `cancel_work_sync`);
`docs/design/execution-abi.md`, F0-46 Amendment 3. Host evidence only, as
round 1. Commands and exit codes: `build/codex/irqchain-report.md`,
"Round 2".

## What changed in round 2

- `ciuki/registry.h`: `IRQ_CHAIN_STUCK_PASSES` is gone; `IRQ_CHAIN_WINDOW`
  100000, `IRQ_CHAIN_UNHANDLED` 99900, `IRQ_CHAIN_GAP_MS` 100,
  `IRQ_CHAIN_POLL_MS` 100. `struct irq_chain_stats`: `consecutive_unclaimed`
  is gone; `irqs_unhandled`, `irq_count`, `disabled`, `disables`, `polls`,
  `poll_handled` are new (kernel internal, no ABI).
- `core/registry.c`: `chain_note` (Linux `note_interrupt`, with interrupts
  off in the interrupt and in the continuation), `chain_disable`,
  `chain_pass` (the interrupt's pass and the poll's), `chain_poll_tick` and
  `chain_poll_work` (Linux `poll_spurious_irqs`), one `ktimer` and one latch
  for the poll; `irq_chain_add` restarts the detector and re-enables a
  disabled line (Linux `__setup_irq`); a disabled line is not unmasked by a
  continuation or a thread completion. `[irq] quarantined` gains
  `window=%u mode=%s` (`poll`, or `masked` for the corrupt-record
  quarantine).
- `ciuki/work.h`, `core/work.c`: `kwork_latch_cancel`, `kwork_latch_flush`,
  `kwork_latch_cancel_sync`; these and `kwork_latch_raise` are module
  exports (`CKM_EXPORT`, the raise `CKM_EXPORT_RETAINS(kwork,
  kwork_latch_cancel_sync)`); `struct kwork_latch` gains `disabled` (the
  cancel-and-wait's depth) and `settled` (turns run to their end or
  withdrawn, what a flush waits on); `struct kwork_stats` gains
  `latch_cancelled`, `latch_dropped`; `kwork_references` counts the running
  latch's node. The waits keep no pointer to the waiting task.
- `core/sync.c`: `wait_irq_request` (the refused notification arms its timer
  and raises `timer_latch`); `timer_transfer`; `timer_work` transfers first
  when its turn finds the due FIFO empty.
- `core/cpustat.c`: `[cpu] deferred ... coalesced=%llu latch_folds=%llu ...`.
- `drivers/emu10k1/port.c`, `native.c`, `internal.h`: `emu_linux_work_cancel`
  withdraws the raised latch; `emu_linux_work_shutdown`
  (`kwork_latch_cancel_sync`) called by `emu10k1_restore` after the platform
  mutex is dropped. `tests/host/audio/emu10k1_symbols.py`: the audited
  imports gain `kwork_latch_cancel` and `kwork_latch_cancel_sync`.
- `drivers/video/linuxdrm/irq_kernel.c`: `lk_thread_complete` withdraws the
  owed turn (`kwork_latch_cancel`).
- `probes/registry_probe.c`: `stuck_fixture` (clock and timer of the shadow
  chain are boundaries); records `stuck_irq` (new fields) and
  `stuck_irq_poll` (new); `shared_irq` reports `callbacks_b=3`.
  `tests/suites/f1-input.json`: the three `registry` cases;
  `tests/host/test_runner.py`: the fabricated records.
- `tests/host/v86_test.c`: a `ktimer_arm` fake beside its latch fake (it
  links `core/registry.c`; the poll timer is never armed there).

No ABI record, syscall or message number, public SDK header or user-visible
string changed (`abi.h` untouched: no layout row, no
`scripts/gen_api_reference.py` run). No app or SDK C file touched. Three
record formats changed (`[cpu] deferred`, `[irq] quarantined`, the probe's
records): `apps/hwreport/log_schema.inc` is to be regenerated by the lead.

## The stuck-line detector (`tests/host/kernel_sync_test.c`)

`test_stuck_line`, line 14, production `core/registry.c`, `core/sync.c`
(timers), `core/work.c`. `g_ticks` is the harness's.

| Case | Checked |
| --- | --- |
| 200 unclaimed interrupts 101 ms apart | the unhandled count is 1 after each (restart); the window's count runs on |
| one more exactly 100 ms after the previous | the count is 2 (`time_after`: strictly later than last + 100 ms) |
| 1000 more, 101 ms apart (1202 unclaimed passes in a row, no claimed pass) | count 1, not disabled, not masked: the rule of 1000 consecutive passes would have taken the line at the 1000th |
| the window completed by claimed interrupts | at the 100,000th counted: 1 unhandled, nothing happens, both counts restart |
| 5000 claimed interrupts | not counted at all (`irq_count` 0): the window starts with the first unhandled one |
| 99,900 unhandled of 100,000 | not disabled, no mask write, no record |
| a second member added with counts at 5 | both counts 0 (Linux `__setup_irq`) |
| 99,901 unhandled of 100,000 | disabled at the 100,000th interrupt and not before: one mask write, `disables` 1, `quarantines` 0, both members attached, both leases `ACTIVE` and valid, the line's latch raised, the poll timer armed for 100 ms later |
| the worker's turn | one `[irq] quarantined irq=14 owner=<member> unclaimed=99901 window=100000 mode=poll` record per member, no `member_detached`, line still masked |
| an interrupt the PIC had latched | no member called, no pass counted |
| 99 ms later | no poll |
| 100 ms after the trip | every member called once with IF clear; `polls` 1; the timer armed again |
| member b asserts | served by the next poll (`poll_handled` 1); 20 unclaimed polls afterwards leave the detector's counts at 0 |
| a poll pass that exceeds the interrupt budget | member a in the pass, member b by the worker's continuation, one `[irq] budget exceeded` record, line still masked |
| `irq_chain_add` of a third member | line enabled and unmasked, a claimed interrupt served; the next poll period makes no pass and the timer is not armed again |
| 100,000 unclaimed interrupts again | disabled again (`disables` 2), two more records, polled again |
| a member added between the third trip and the worker's turn that reports it | the line is enabled at once and stays masked for the continuation; the records written afterwards are the trip's (`unclaimed=100000 window=100000 mode=poll`, one per member now attached, none `mode=masked`); the continuation unmasks; a claimed interrupt is served; the poll armed by that trip makes no pass and is not armed again |
| a fourth trip judged by the continuation (the window's last pass exceeds the interrupt budget after member a) | member b is called by the worker; at every instant interrupts are on again the line is either not disabled or disabled with both counts at 0 and the poll armed (hook on `irq_restore`); three more `mode=poll` records |
| both members removed | the poll ends; the line stays masked; a member added later finds it enabled |
| a fifth trip, reported; a member added; then a pass finds one member's claim corrupt while another member's record cannot be quarantined through the registry (wrong generation) and stays attached | the line is quarantined (`quarantines` 1), two members detached and reported, and the record of the member that stays is the quarantine's: `unclaimed=2 window=2 mode=masked`, not the earlier trip's |

`test_stuck_line_threads`, line 15, the deferred judgement
(`SPURIOUS_DEFERRED`):

| Case | Checked |
| --- | --- |
| 200,000 passes that only publish a delivery, each completed as recognised | never counted, not disabled |
| the same with deliveries completed as not recognised | the first is only noted; the line is disabled at the 100,000th counted, not at the one before; `unclaimed=100000 window=100000 mode=poll` |
| a poll on that line | the member is called; its delivery completes; line masked |
| a threaded member (`irq_chain_thread_hold`), 100,001 holds never recognised | each hold's completion re-arms the line until the trip (100,000 unmasks); the trip's does not |
| that member polled | takes its hold in the poll pass; the completion leaves the line masked |

`test_irq_chain` (round 1's cases, updated): on line 11, 1000 consecutive
unclaimed passes now take nothing (counts 1000 of 1000, no mask write), and
the one remaining quarantine is exercised by a member record that no longer
matches its claim (`mode=masked`, lease `QUARANTINED`, `irq_chain_add`
refused). On line 9, with the work ring full: 100,000 unclaimed interrupts
disable the line without a loss counted; the record is written within two
worker turns, ahead of the 64 entries; the first poll, 100 ms later, serves
the device within four worker turns while at least 61 entries are still
pending; a corrupt record found by a poll quarantines the line and ends the
poll. `test_async_irq`: 1002 delivery-only passes count 1001 unhandled of
1001 (the first is noted).

## The latch a module may own (`tests/host/kmod_shared_test.c`)

`test_kwork_latch_module`: production `core/work.c` and `core/sync.c`; the
module is a storage range that holds the latch node and its argument. A
worker turn during a wait is production `kwork_run_one` (hook `worker_turn`);
a callback that was already running is ended by `core/work.c`'s own
`turn_finished`.

| Case | Checked |
| --- | --- |
| raised from an interrupt | `kwork_references` 1 (node), 3 with a latch whose argument and one whose callback lie in the module; 0 for the range beyond |
| `kwork_latch_cancel` (IF clear too) | true, the latch off the list, `latch_cancelled` counted, the scan 0; a second cancel false; the callback never runs |
| head, middle and tail of five withdrawn, one raised again | the others run in order, the new one last; a lone latch withdrawn and another raised: that one runs |
| unload with the latch raised: `kwork_latch_cancel_sync` | true with no wait, not raised, not disabled, scan 0, callback never runs |
| unload while the callback runs | scan 1 before; `cancel_sync` waits; the callback's own raise during the wait is dropped (`latch_dropped`) and nothing is raised after; scan 0; raises accepted again |
| raised again while its callback runs | the raised turn withdrawn, the running one waited for |
| `cancel_sync` on the work thread for its own callback | false at once, latch enabled again; another latch that is only raised is withdrawn there |
| a callback that never returns | false after 1000 ms; the scan still counts it |
| `kwork_latch_flush`: idle | true at once |
| raised | the worker runs that turn; true |
| the callback raises itself | the later turn is not waited for (the latch is raised on return) |
| behind two other latches | true after the third turn, in order |
| a callback already running; running and raised again | waited for; both, and not the turn raised by the second callback |
| the raised turn cancelled during the flush | the flush ends, true |
| on the work thread with the latch raised; a worker that never runs it | false at once; false after 1000 ms |
| the work ring forced full (64 entries, a 65th refused) | the flushed turn runs within two worker turns, at most one ring entry before it; `kwork_latch_cancel_sync` then withdraws a raised latch with no wait; no loss counted beyond the refused 65th, the 64 entries all run afterwards |

The waiting task is woken by the end of the awaited turn or by the cancel
(checked in the hooks: the task is `READY` before any time passes), not by
its deadline.

`tests/host/test_kmod_exports.py` `test_retains_registrations_are_paired`:
`kwork_latch_raise` is a `RETAINS` export of table `kwork` released by
`kwork_latch_cancel_sync`; the cancel, the flush and the cancel-and-wait are
exports.

EMU10K1 (`tests/host/audio/emu10k1_test.c`, every chip class):
upstream's `cancel_work_sync` withdraws the raised latch and a turn the
worker had begun finds an empty context; a cancel of work that is not queued
leaves the latch alone; the release with the latch raised calls
`kwork_latch_cancel_sync` once, without the platform mutex, finds it raised
and leaves nothing raised, and the work never runs. The target symbol audit
passes with the two new imports.

DRM thread wake (`tests/host/linuxdrm_irq_kernel_test.c`): a hold ended
before its turn takes the turn with it (nothing raised, no reservation
taken); the next hold is a new raise; a turn begun before the hold ended
enters no module.

The test is bounded whatever `core/work.c` does: every failed check is
counted and the first 100 are printed; a hook that ends a wait acts once and
then lets the wait reach its deadline (`finish_latch`, `cancel_instead`); and
`schedule()` stops the test after 10,000 rounds of one wait with no tick
passing. Before this, the mutant "a withdrawn turn is not settled" made the
flush case wait for ever, printing two lines a round (round 2 mutation
checks, below). `tests/host/kernel_sync_test.c` prints its first 100
failures as well: its stuck-line cases check inside loops of 100,000
interrupts.

## The timer latch raised by the wake (`tests/host/kernel_sync_test.c`)

`test_timer_ring_full`, ring full: `kwait_wake_irq` is refused by the ring
(one loss counted), arms the notification for the current tick and raises
`timer_latch`; the interrupt transfers no timer (`transferred` unchanged, due
FIFO empty). The worker's next turn wakes the first waiter, the turn after
is a ring entry, the third wakes the second waiter; `g_ticks` never changes
(round 1: the first waiter needed the next tick).

## `[cpu] deferred` (`tests/host/kernel_latency_test.c`)

The harness's work snapshot reports 7 coalesced ring requests and 11 latch
folds; the emitted record is `[cpu] deferred max_turn_us=0 max_service_us=0
coalesced=7 latch_folds=11 turn_violations=0 service_violations=0`.
`tests/host/t23_vm_clock_test.c` (fx-9 replay) reads the sum of the two,
unchanged from round 1: 2.41 a millisecond in its f0-46 control.

## The registry probe on the host, round 2

`test_registry_probe` requires the probe's two new records verbatim:

```
case=stuck_irq owner=fixture-b window=100000 threshold=99900 restarts=3 passes=100000 unclaimed=100000 counted=99998 disabled=1 quarantined=0 masked=1 eois=100000 ok=1
case=stuck_irq_poll owner=fixture-b gap_ms=100 poll_ms=100 lease_active=1 reported=1 polls=3 claimed=1 callbacks_if0=3 callbacks_b=100004 rearmed=3 reenabled=1 ok=1
```

and the latch model's counts (one raise for the trip's report, three for the
polls, one for the deferred pass). The two deferred-pass records of round 1
are unchanged. `tests/host/test_runner.py`: the suite's predicates accept
the fabricated records and reject each field changed (98 tests).

## Mutation checks, round 2

`nice -n 19 python3 -B build/codex/irqchain-mutants-r2.py` (the script and
its table `irqchain-mutants-r2.md` are beside the report). Each mutant
changes one kernel source file; the named harness is rebuilt and run and
must fail. Harnesses: `sync` = `kernel_sync_test`, `kmod` =
`kmod_shared_test`, `drm` = `linuxdrm_irq_kernel_test`, `emu` and
`emu-target` = `tests/host/audio/run.sh --emu10k1` and `--emu10k1-target`
(the host test and the audit of the i686 objects' imports), `cpu` and `pit` =
`kernel_latency_test` and `timer_audio_load_test` through
`tests/host/test_kernel_latency.py`'s own preparation. All seven pass on the
unmutated sources first. 75 mutants (58 of round 2, round 1's 17 again), 80
harness runs: 79 killed, 1 equivalent, none survived; the eight source files
have the same SHA-256 afterwards.

Round 2 mutants:

| Mutant | Harness | Exit | Fails at |
| --- | --- | --- | --- |
| the rule before: 1000 unclaimed passes take the line (window 1000, threshold 999) | sync | 1 | `kernel_sync_test.c:1502` |
| the trip quarantines the line and its leases (the consequence before) | sync | 1 | `kernel_sync_test.c:1688` |
| no restart of the unhandled count after a gap | sync | 1 | `kernel_sync_test.c:1783` |
| the gap restarts the count at exactly 100 ms (time_after_eq) | sync | 1 | `kernel_sync_test.c:1786` |
| last_unhandled not recorded | sync | 1 | `kernel_sync_test.c:1290` |
| threshold reached at 99,900 (>= instead of >) | sync | 1 | `kernel_sync_test.c:1812` |
| the window counts handled interrupts before the first unhandled one | sync | 1 | `kernel_sync_test.c:1502` |
| the unhandled count is kept across windows | sync | 1 | `kernel_sync_test.c:1799` |
| the window count is not restarted | sync | 1 | `kernel_sync_test.c:1799` |
| a pass that only woke a thread is never judged (the code before) | sync | 1 | `kernel_sync_test.c:1290` |
| the threads' recognition is ignored | sync | 1 | `kernel_sync_test.c:1244` |
| a poll pass is judged by the detector | sync | 1 | `kernel_sync_test.c:1866` |
| the trip does not arm the poll | sync | 1 | `kernel_sync_test.c:1692` |
| the trip writes no record | sync | 1 | `kernel_sync_test.c:1691` |
| the trip does not mask the line in chain_disable | sync | 0 | survives, equivalent (below) |
| the tripping pass is not deferred for its report | sync | 1 | `kernel_sync_test.c:1691` |
| the trip masks nothing (neither chain_disable nor the deferral of the tripping pass) | sync | 1 | `kernel_sync_test.c:1250` |
| the trip's record takes its mode from the line's state at the worker's turn | sync | 1 | `kernel_sync_test.c:1920` |
| the trip's marker is not cleared with its report | sync | 1 | `kernel_sync_test.c:1998` |
| the continuation judges its pass with interrupts on | sync | 1 | `kernel_sync_test.c:1766` |
| a latched interrupt is served on a disabled line | sync | 1 | `kernel_sync_test.c:1848` |
| the continuation unmasks a disabled line | sync | 1 | `kernel_sync_test.c:1697` |
| the end of a thread hold unmasks a disabled line | sync | 1 | `kernel_sync_test.c:1951` |
| the poll calls the members with interrupts on | sync | 1 | `kernel_sync_test.c:1858` |
| the poll timer is not armed again | sync | 1 | `kernel_sync_test.c:1710` |
| the poll goes on for a line with no member | sync | 1 | `kernel_sync_test.c:1722` |
| the poll timer's callback does not raise the poll latch | sync | 1 | `kernel_sync_test.c:1707` |
| a claiming poll is not counted | sync | 1 | `kernel_sync_test.c:1707` |
| a new member does not re-enable the line | sync | 1 | `kernel_sync_test.c:1887` |
| a new member re-enables without unmasking | sync | 1 | `kernel_sync_test.c:1887` |
| a new member does not restart the detector's counts | sync | 1 | `kernel_sync_test.c:1290` |
| cancel clears the bit but leaves the latch on the list | kmod | 2 | `kmod_shared_test.c:458` |
| cancel of the last raised latch leaves the tail pointer | kmod | 2 | `kmod_shared_test.c:475` |
| a withdrawn turn is not settled (a flush keeps waiting for it) | kmod | 1 | `kmod_shared_test.c:569` |
| cancel does not wake a flush waiting for that turn | kmod | 1 | `kmod_shared_test.c:427` |
| raises are accepted while cancel_sync waits | kmod | 1 | `kmod_shared_test.c:394` |
| cancel_sync does not wait for a running callback | kmod | 2 | `kmod_shared_test.c:502` |
| cancel_sync does not withdraw the raised latch | kmod | 1 | `kmod_shared_test.c:489` |
| cancel_sync leaves the latch disabled | kmod | 1 | `kmod_shared_test.c:489` |
| cancel_sync from the work thread waits for its own callback | kmod | 1 | `kmod_shared_test.c:520` |
| flush does not wait for the running callback | kmod | 1 | `kmod_shared_test.c:558` |
| flush does not wait for the raised turn | kmod | 1 | `kmod_shared_test.c:539` |
| flush from the work thread waits for a raised turn | kmod | 1 | `kmod_shared_test.c:574` |
| the worker does not settle a latch's turn | kmod | 1 | `kmod_shared_test.c:539` |
| the end of a turn does not wake the waiting tasks | kmod | 1 | `kmod_shared_test.c:398` |
| the unload scan ignores the running latch's node | kmod | 1 | `kmod_shared_test.c:499` |
| the unload scan ignores raised latches | kmod | 1 | `kmod_shared_test.c:452` |
| EMU10K1 cancel leaves the latch raised (the code before) | emu | 1 | `audio/emu10k1_test.c:356` |
| EMU10K1 release does not shut its latch down | emu | 1 | `audio/emu10k1_test.c:392` |
| EMU10K1 release shuts the latch down under the platform mutex | emu | 1 | `audio/emu10k1_test.c:392` |
| DRM thread completion leaves the owed turn raised (round 1) | drm | -6 | `linuxdrm_irq_kernel_test.c:235` |
| coalesced= adds the latch folds again (round 1) | cpu | 1 | `kernel_latency_test.c:314` |
| latch_folds= prints the ring count | cpu | 1 | `kernel_latency_test.c:314` |
| the refused notification waits for the next tick (round 1) | sync | 1 | `kernel_sync_test.c:1064` |
| the timer service does not transfer before it serves | sync | 1 | `kernel_sync_test.c:1065` |
| the refused notification is transferred in the interrupt | sync | 1 | `kernel_sync_test.c:1063` |
| probe: the shadow chain's clock is the boot's | sync | 1 | `kernel_sync_test.c:177` |
| probe: the poll is not run | sync | 1 | `kernel_sync_test.c:177` |

Round 1 mutants (round 1's list again, on round 2's sources):

| Mutant | Harness | Exit | Fails at |
| --- | --- | --- | --- |
| chain continuation back on a ring entry, quarantine on refusal (the code before) | sync | 1 | `kernel_sync_test.c:1621` |
| chain_irq does not raise the continuation | sync | 1 | `kernel_sync_test.c:1543` |
| chain_irq raises without setting deferred | sync | 1 | `kernel_sync_test.c:1250` |
| detach report back on a ring entry outside a pass (the code before) | sync | 1 | `kernel_sync_test.c:1658` |
| chain_detach does not raise the report | sync | 1 | `kernel_sync_test.c:1658` |
| the line latches get no callback at the first member | sync | 2 | panic `work: latch without a callback` |
| timer service back on a ring entry (the code before) | sync | 1 | `kernel_sync_test.c:1023` |
| timer service back on a ring entry (the code before) | pit | 1 | `timer_audio_load_test.c:96` |
| ktimer_tick does not raise the timer latch | sync | 1 | `kernel_sync_test.c:960` |
| ktimer_tick does not raise the timer latch | pit | 1 | `timer_audio_load_test.c:96` |
| timer_work does not continue (no transfer after its timer) | sync | 1 | `kernel_sync_test.c:1034` |
| timer_work does not continue (no transfer after its timer) | pit | 1 | `timer_audio_load_test.c:101` |
| rearm_refused record back on a ring entry (the code before) | sync | 1 | `kernel_sync_test.c:1094` |
| rearm_refused record not handed over | sync | 1 | `kernel_sync_test.c:1094` |
| DRM thread wake back on a ring entry, -ENOMEM on refusal (the code before) | drm | -6 | `linuxdrm_irq_kernel_test.c:223` |
| DRM thread wake not raised | drm | -6 | `linuxdrm_irq_kernel_test.c:223` |
| DRM thread callback runs without a pending hold | drm | -6 | `linuxdrm_irq_kernel_test.c:248` |
| EMU10K1 submit back on a ring entry, -EIO on refusal (the code before) | emu | 1 | `audio/emu10k1_test.c:346` |
| EMU10K1 submit back on a ring entry, -EIO on refusal (the code before) | emu-target | 1 | the import audit (`emu10k1_symbols.py`) |
| latch waits behind the whole ring (core/work.c) | sync | 1 | `kernel_sync_test.c:804` |
| latch waits behind the whole ring (core/work.c) | pit | 1 | `timer_audio_load_test.c:98` |
| probe: the production raise is not core/work.c's | sync | 1 | `kernel_sync_test.c:177` |

The one equivalent mutant: `chain_disable` without its `chain_mask`. The
pass that trips is deferred for its report, and that deferral masks the line
(`chain_pass`); a trip judged by the continuation finds the line masked
already. The mask in `chain_disable` is Linux's `irq_disable(desc)` at the
same place and is kept; the two mutants after it in the table remove the
other mask as well, or the deferral, and are killed.

Two mutants found tests that were missing and are now there: "the trip's
marker is not cleared with its report" survived the first complete run
(case added: a quarantine after a reported trip), and "a withdrawn turn is
not settled" made `kmod_shared_test` wait for ever and print without bound
(the test is bounded now, above; the runner writes a command's output to a
file capped at 64 MiB instead of holding it in memory).

## Host runs, round 2

On the final sources, one at a time under `nice -n 19` (commands and exit
codes: the report's table R2). Pass: the kernel-flag compiles of the eight
touched kernel units and of the generated export table; `kernel_sync_test`,
`kmod_shared_test`, `test_kmod_exports.py`, `test_lock_levels.py`; the
serial/audio, devices, i8042, ATA, lease input, COM, serial, record scope,
splash, boot statics, NDIS loader, bootmap2, radeon KMS, Linux DRM,
accellost, hardware check, nv2d, render3d atomic and thread priority
sections; the ABI script; the audio script (26 groups); `test_runner.py`
(98 tests); the native layout contract; and `scripts/test/host_kmod_tests.sh`
complete (72 groups, none failed).

Fail, with the same message as in round 1 and in files this lane does not
touch (the section above, "Failures on this head that are not this
lane's"): `registry_bar_size_test`, `v86_test` and `irq_work_replay.py`
(link, `pmm_alloc_normal_run`), `signal_test`, `test_kernel_latency.py`
(`test_pic_mask_write_sites`: the same five sites outside the allowed list;
`test_scheduler_and_sampler`: `channel_donation_test`, `publish_fifo_test`),
`test_native_layout_inventory.py` (`src/kernel/fs/mount.c:3287`, the only
unclassified entry: no string of this lane needs a class),
`tests/host/usb/run.sh`.

Fail by design until the lead regenerates `apps/hwreport/log_schema.inc`:
`scripts/gen_log_schema.py --check` and, with it,
`tests/host/test_testerlogs.py` `test_schema_current` (its other eleven
tests pass). Regenerated in round 3 (below): both pass.

## Not covered on the host, round 2

- The real PIC and a real stuck level line: the 100,000 passes of a line
  that fires again at every EOI, and their duration on the trial machine.
- The real scheduler's dispatch of the device worker for the poll's two
  latch turns, and a real device served by the 100 ms poll.
- A `.CKM` module that owns a latch: none exists; the unload path is tested
  on `core/work.c` with a storage range standing for the module, and on
  models of the latch for EMU10K1 and the DRM thread wake.
- The registry probe on the real kernel: the lead's QEMU check (design 9.6,
  report R4).

## Round 3 (2026-11-28): readers of `[irq] quarantined`

No tracked tool parses the record. The one consumer it had was the tester
bundle's privacy filter (`apps/hwreport/scrub.c`, an allow-list generated into
`apps/hwreport/log_schema.inc`): with the schema of before this lane it removed
`window=` and `mode=`, so `mode=poll` could not be told from `mode=masked`.
Done: the schema regenerated; `scripts/test/irq_records.py` (`mode=poll` is a
line disabled as Linux v6.12 `note_interrupt` does and its devices polled, not
lost; `mode=masked` and a record without `mode=` are lost devices) with
`tests/host/test_irq_records.py` (six tests, a mutant that counts poll as lost
fails three, drift guard against `registry.c` and `registry.h`), in
`scripts/test/host_kernel_tests.sh`; filter tests for the new records in
`tests/host/test_testerlogs.py` (they fail on the old schema; the whole file
passes, 14 tests); reading notes in `fx-irqstall.md`,
`f1-71-shared-pci-interrupts.md` and `f0-40-reliability-audit.md`. Not
reachable from here: the lead's untracked netlog/acceptance analysers.
