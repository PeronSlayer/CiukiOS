# fx-w32wake: channel sends wake only the waiters that read them

Directive `docs/directives/fx-w32wake.md`, 2026-11-27. Design:
`docs/design/win32-personality-contract.md`, "Amendment fx-w32wake". Host
evidence only: no QEMU run, no image, nothing on the trial machine. Exact
commands and exit codes are in the implementer report
(`build/codex/w32wake-report.md`).

## What the trial log shows

`build/codex/evidence/boot-086-upd12v.log` (trial machine, upd12v): 41
`[win32] syscall-slow pid=7 ... name=Service op=512 action=7` records of
w32srv's `W32_SVC_WAIT` (5 s idle wait) between 5.9 s and 394.5 s. They cover
128,177 ms inside the wait; 33,948 ms of it (26.5 %) were not blocked. 19 of
them (81,020 ms, 20,087 ms not blocked) end before the first Win32 program
starts at 257.8 s (`[win32] start pid=30`): the traffic that woke w32srv
then was native programs talking to the desktop.

## Cause

Every channel send, close and kernel notification called
`w32_changed_wake()`, which evaluated every enrolled Win32 wait, rewrote every
queue status page and made every sleeper of `w32_changed` runnable with
`kwait_wake_all`, whatever its predicate said. w32srv's service wait, the
SendMessage reply wait, the reconnect wait, the ExitProcess drain and the
hard-error waits slept there.

## What changed

- `proc/channel.c`: a channel side can carry a watch (`channel_w32_watch`).
  A change of that side's readiness calls `w32_endpoint_changed` for a
  watched side and nothing for any other. The same call is now made where an
  end is revoked (`channel_end_closed`, `channel_security_revoke`): a hang-up
  that nobody published before.
- `proc/win32/service.c`: a service link watches its server end (kind
  server) and, for a desktop link, its client end (kind client), from
  `connect_service` to `w32_services_cleanup`. `W32_SVC_WAIT` sleeps on its
  own queue `service_waits`, woken through `service_work_ready`.
- `proc/win32/wait.c`: `w32_wait_endpoint(process)` evaluates that process's
  `W32_WAIT_SERVICES` waits, rewrites its status page and wakes a waiter only
  if one ended. `w32_changed_wake()` wakes `object_waits`, `w32_changed` and
  `service_waits` through their predicates (`kwait_wake_ready`).
- No ABI, record, syscall or user-mode change.

## The sleeper model (`tests/host/win32/kernel_wake_test.inc`)

The harness (`tests/host/win32/kernel_core_test.c`) runs the production
`channel.c`, `service.c`, `wait.c`, `message.c`, `objects.c`, `system.c` and
`diagnostics.c` with a synchronous scheduler. The test models the wait queues
of `core/sync.c`:

- A production call that blocks is parked with the queue, predicate and
  argument it passed to `kwait_wait_until`; the next sleeper's call is issued
  inside it, so nine production waits are asleep at once.
- Every `kwait_wake_all` / `kwait_wake_ready` the kernel makes is applied to
  the parked sleepers as `wait_wake` does: `wake_all` makes each sleeper of
  that queue runnable (with a false predicate: a spurious wake), `wake_ready`
  evaluates the predicate in the waker's context and makes it runnable only
  when true.
- A woken thread's next steps (read the message, take the latch) are done on
  its behalf and its wait is re-armed (an enrolled wait block gets PENDING
  back, the ExitProcess wait its new generation); the test then checks that
  nobody is still ready.

Sleepers, each parked through its real call: w32srv `W32_SVC_WAIT`; program
A's UI thread in a `W32_WAIT_SERVICES` wait with `QS_ALLINPUT` (GetMessage,
MsgWaitForMultipleObjects, WaitMessage); program B's UI thread idle in the
same wait; a WaitForMultipleObjects on an event and a process handle; a
`W32_WAIT_SESSION` wait; a SendMessage reply wait; a native
`W32_SVC_RECONNECT`; the ExitProcess thread drain; a hard-error wait.

### `--w32wake`: one event at a time

After each event exactly the listed sleepers must be runnable, each with a
true predicate; "silence" also requires that no Win32 queue was woken and no
predicate evaluated.

| Event | Runnable |
| --- | --- |
| native program -> desktop message, desktop -> native message and notification, their reads | silence |
| native program closes its end; the channel's last end released | silence |
| anonymous pipe written, read, closed | silence |
| w32srv's reply to its client; the client's read | silence |
| request on an accepted w32srv link | service wait (no general pass) |
| a program starts (pending links) | service wait, ExitProcess wait (generation) |
| client closes its w32srv endpoint | service wait (no general pass) |
| a stopping program's ends revoked | service wait (no general pass) |
| program exit (links removed) | service wait, ExitProcess wait |
| desktop message for program A | A's USER wait only; A's status page DESKTOP set, B's not; no general pass |
| program A's message to the desktop | nobody (w32srv's predicate evaluated once, false) |
| posted message; SendNotifyMessage; session latch | A's USER wait, ExitProcess wait |
| session latch for the session-only wait | that wait, ExitProcess wait |
| font change | both USER waits, session wait, ExitProcess wait |
| event set; process exit | object wait, ExitProcess wait (process exit: also the service wait) |
| lease input waiting (round 2); a native message and a w32srv request meanwhile | nobody for the lease (the request: service wait); A's status page without LEASE |
| lease input published by the route's general wake (round 2) | A's USER wait (result SERVICE), ExitProcess wait; A's status page LEASE set, B's not; cleared at A's read |
| SendMessage reply | reply wait, ExitProcess wait |
| hard-error answer | hard-error wait, ExitProcess wait |
| desktop registers | reconnect wait, both USER waits, session wait, ExitProcess wait |
| ExitProcess: the other thread left | ExitProcess wait |
| desktop closes program A's link | A's USER wait only (no general pass) |

The ExitProcess wait follows the change generation, so every general wake
ends it by design; the targeted wakes do not advance the generation.

### Mutation checks

Each line was applied to the kernel source alone, the harness rebuilt and the
test run; every mutant fails (sources restored and verified by SHA-256).

| Mutant | Fails at |
| --- | --- |
| `channel_send` hook removed | "request on an accepted w32srv link" |
| old `w32_changed_wake()` back in `channel_send` | "native program -> desktop message"; storm: general passes per send |
| hook removed from `channel_end_closed` | "client closes its w32srv endpoint" |
| hook removed from `channel_security_revoke` | "program's ends revoked at its stop" |
| service wait back on `w32_changed` | queue identity check |
| server end not watched | "request on an accepted w32srv link" |
| desktop client end not watched | "desktop message for program A" |
| general wake skips the service queue | "pending link" |
| `kwait_wake_all(&w32_changed)` back | SendMessage reply wait spurious |
| endpoint wake without the status page | status page check |
| endpoint wake without waking the waiter | "desktop message for program A" |

## Measurement: wakes per channel send (`--w32wake-storm`)

1,000 rounds; one round is one step of a window resize as the trial log
shows it, beside a native program that repaints: desktop -> program
(CONFIGURE), program -> w32srv (request), w32srv -> program (reply), two
posted messages to the UI thread, program -> desktop (RESIZE), desktop ->
program (acknowledgement), native program -> desktop (frame), desktop ->
native program (acknowledgement). Seven channel sends and two posted
messages a round. Asleep: w32srv, program A's UI thread, program B's idle UI
thread, a WaitForMultipleObjects, a session-only wait, a SendMessage reply
wait (six sleepers; four enrolled waits; five Win32 processes).

"Before" is the same test file built against the kernel sources of commit
`b80aeb8ef` (`-DW32WAKE_BASELINE`), "after" against this tree.

| Per 7,000 channel sends | Before | After |
| --- | --- | --- |
| general passes (every enrolled wait evaluated, every status page rewritten) | 7,000 | 0 |
| threads made runnable | 16,000 | 3,000 |
| of which with a false predicate | 13,000 | 0 |
| predicates evaluated in the sender's context | 28,000 | 10,000 |
| w32srv made runnable | 7,000 (6,000 for nothing) | 1,000 |
| SendMessage reply wait made runnable | 7,000 (all for nothing) | 0 |
| program A's UI thread made runnable | 2,000 | 2,000 |

| Per channel send | Before | After |
| --- | --- | --- |
| general passes | 1.000 | 0.000 |
| threads made runnable | 2.286 | 0.429 |
| spurious | 1.857 | 0.000 |
| sender-context predicates | 4.000 | 1.429 |

| Per 2,000 posted messages | Before | After |
| --- | --- | --- |
| general passes | 2,000 | 2,000 |
| threads made runnable | 6,000 | 2,000 |
| of which with a false predicate | 4,000 | 0 |

w32srv made runnable per round: 9.000 before, 1.000 after; needed 1.000 (its
one request).

The three wakes a round that remain after are the needed ones: the UI thread
for its two desktop messages and w32srv for its request. The 10,000
sender-context predicates after are 2,000 of `service_work_ready` (the
request, and the program's message to the desktop: the desktop link's server
end is watched because a desktop may use `W32_SVC_WAIT`) and 8,000 of the
four enrolled waits' `wait_ready` (a field comparison each) at the two
desktop messages.

A context switch on the trial machine is not measured here; the model counts
how many threads the kernel makes runnable and how many of them had nothing
to do.

## Not covered on the host

- The real `core/sync.c` queues and scheduler: the model applies
  `wait_wake`'s rule to parked sleepers; preemption between the publication
  and the wake is argued in the design note, not executed.
- Lease input (`proc/lease_input.c`) publishes through `w32_changed_wake()`;
  round 2 below covers its delivery. The lease code and the Win32 wait code
  run in two harnesses: `tests/host/lease_input_test.c` counts the general
  wakes the route makes, the waiter class test shows what such a wake does
  to the holder's wait and status page. No single host binary runs both.
- Trial-machine expectation: the `syscall-slow ... op=512 action=7` records
  of w32srv lose their non-blocked time; with no Win32 program running they
  disappear.

## Round 2 (2026-11-27): the lease input wake cannot be dropped

Design: `docs/design/win32-personality-contract.md`, "Round 2" of the
amendment. The route's Win32 publication was a ring entry
(`kwork_queue(wake_work, 0)`) that a full device work ring refused and that
nothing asked for again; round 1 had removed the channel traffic that used
to cover it. It is now a latch (`ciuki/work.h` `kwork_latch_raise`): the
caller's storage with a raised bit, taken by the worker at its next turn.

Trial boot 086 shows one `[work] lost=4 pending=1` record at tick 103
(entries queued before the worker existed) and no `[work]` record with
more than 3 of the 64 slots pending: the ring was not seen full on the
trial machine. The tests below force it full.

### What changed

- `core/work.c`, `ciuki/work.h`: `struct kwork_latch`, `KWORK_LATCH`,
  `kwork_latch_raise`; `kwork_run_one` takes a raised latch before the
  ring's head, except that a ring entry that waited through a latch's turn
  goes first; `has_work` and `kwork_references` see raised latches; four
  counters in `struct kwork_stats`.
- `proc/lease_input.c`: `wake_locked()` raises `wake_latch`;
  `lease.wake_queued` removed.
- `tests/host/lease_input_test.c` did not build on this head
  (the i8042 fixture's `native` is `native_storage` since fx-bootmap3); its
  18 references on 13 lines (`&native`, `native.queue.`) were renamed.
  `tests/host/serial_input_test.c` has the same stale name and was not
  touched.

### The work queue (`tests/host/kernel_sync_test.c`)

Production `core/sync.c` and `core/work.c` with the harness's scheduler
boundary. `test_work_latch_before_init` and `test_work_latch`:

| Case | Checked |
| --- | --- |
| raise before `kwork_init`, twice, interrupts off | bit set, one latch pending, one raise folded, no loss counted; the worker's first turn after `kwork_init` runs it, before any of the 64 ring entries queued meanwhile |
| worker blocked in its wait (`available`, `has_work`) | one raise from an interrupt makes it runnable once (`task_start` once); 1,000 more raises start nothing and fold; one callback for 1,001 raises |
| state written before the raise | the callback reads it; the bit is clear inside the callback |
| ring forced full: 64 entries, the 65th `kwork_queue` returns false and counts a loss | the raise still sets the bit, no loss counted, ring still 64; the next worker turn is the latch, with no ring entry run; the 64 entries then run |
| the callback raises its own latch | a new turn, not inline; with the ring full the turns alternate latch, entry, latch, entry |
| a latch that raises itself at every turn, ring holding 60 entries | all 60 complete within 120 turns |
| raise from inside a ring callback (how the input work reaches the lease) | the latch is the next turn, ahead of the 62 entries behind |
| two latches | run in the order raised; a second raise of a waiting latch does not move it |
| `kwork_references` | counts a raised latch, not one that ran |
| a latch without a callback | panic `work: latch without a callback`, nothing queued |

### The lease route through the production work queue (`tests/host/lease_input_test.c`)

The harness now includes production `core/work.c` beside the production
i8042 queue and `proc/lease_input.c` (the i8042 fixture's `kwork_*` fakes
are renamed for the fixture's own include and keep serving `i8042.c` and
`sync.c`). The test acts as the device worker one turn at a time.
`fill_work_ring` queues 64 distinct entries and checks that a 65th,
`kwork_queue(wake_work, 0)`, the old publication, is refused and counted.
`test_wake_ring_full`, every step with the ring full:

| Publication | Checked |
| --- | --- |
| arm | latch raised, no wake yet; the next worker turn calls `w32_changed_wake` once, before any of the 64 entries |
| first routed record (a PS/2 packet through the production queue) | latch raised once; 50 more packets raise nothing and count no loss; the next turn publishes; `lease_input_pending` is still true for the woken reader |
| the game reads, the mouse moves again, ring still full | second wake after one ring entry (the entry that waited through the first latch turn), not after the backlog |
| a record queued while the wake's callback runs (the game read the ring empty inside the wake, then a packet arrived) | the latch is raised again during the callback and runs as a new turn: two wakes |
| SetCursorPos on an empty route ring (fx-wormsmouse) | published at the next turn |
| renewal as a COVER route; the desktop's disarm of it (fx-scperf) | each published; counters balanced at the end (`latched == latch_completed`, nothing pending) |

The existing lease tests run their wakes through the same worker turns: the
first test now requires exactly one wake for the arm and 400 records
(`CHECK(!w32_wakes && wake_latch.raised)`, one turn, `w32_wakes == 1`).

### The waiter (`tests/host/win32/kernel_wake_test.inc`, `--w32wake`)

With routed records waiting for program A (`lease_input_pending` true), a
native program's message to the desktop wakes nobody and runs no Win32
code, and a request on a w32srv link wakes only w32srv: A's wait stays
PENDING and its status page has no LEASE flag. That is the state a dropped
wake left the program in. The route's general wake then makes A's USER wait
runnable with result `W32_WAIT_SERVICE` (and the ExitProcess wait, by
generation), sets `CIUKI_W32_QUEUE_LEASE` on A's page only, and A's
`CIUKI_SYS_INPUT_READ` exit clears it.

### Mutation checks (round 2)

`build/codex/w32wake-r2-mutants.py`: each line applied to the kernel source
alone, the named harness rebuilt and run; every mutant fails at a test
check (sources restored and verified by SHA-256).

| Mutant | Harness | Fails at |
| --- | --- | --- |
| raise does not wake the worker | work queue | "blocked worker" start count |
| the worker's wait ignores raised latches (`has_work`) | work queue | `has_work` after the raise |
| raised bit not cleared before the callback | work queue | bit clear inside the callback; early latch |
| latch waits behind the whole ring | work queue; lease | "next turn" with the ring full; arm with the ring full |
| latch always first (no alternation) | work queue | latch/entry order; the 60 entries within 120 turns |
| raise refused while the ring is full | work queue; lease | bit set with the ring full; arm with the ring full |
| raised latches not counted by `kwork_references` | work queue | reference count |
| route wake back on a ring entry (`kwork_queue(wake_work, 0)`) | lease | first test: latch raised before any wake |
| first record does not publish | lease | first record with the ring full |
| SetCursorPos record does not publish | lease | step 4 |
| route kind change does not publish | lease | COVER renewal |
| desktop disarm of a COVER route does not publish | lease | disarm |
| lease input does not end the USER wait | waiter classes | "lease input published" |
| general wake does not rewrite the status pages | waiter classes | status page check |

### Not covered on the host (round 2)

- The real scheduler: the tests run `kwork_run_one` as the worker and check
  `task_start` of a blocked worker through the production wait queue;
  `worker_main`'s loop itself is not executed.
- A full work ring was produced by the test, not observed on the trial
  machine.
- The PS/2 interrupt's own hand-off (`drivers/i8042.c` `input_irq`,
  `kwork_queue(input_work, 0)`) is a ring entry whose refusal is ignored;
  the byte waits in `raw_input` for the next byte's interrupt or the next
  `input_read`. It is upstream of the route, not a Win32 publisher, was
  never covered by the channel herd and is unchanged.
- Trial-machine expectation: no new record. `[input] lease latency` /
  `lease split` keep reporting `ours_max_us` (from the program's first
  message call to its read); a wake delayed by the work queue would show
  there.

## Round 3 (2026-11-27): the PS/2 and serial hand-offs cannot be dropped

Design: `docs/design/win32-personality-contract.md`, "Round 3" of the
amendment (the defect, sources, decisions R3-1 to R3-6, the table of every
input source). The PS/2 interrupt handed its byte to the thread with
`kwork_queue(input_work, 0)` and ignored a refusal; the COM driver handed
over the continuation of a serviced interrupt the same way and quarantined
the port on a refusal. Both are latches now (`ciuki/work.h`
`kwork_latch_raise`).

The ring was not seen full on the trial machine (round 2). The tests below
force it full.

### What changed

- `drivers/i8042.c`: `input_latch`; `input_irq`, `input_work` (for the
  bytes behind the one it took) and `input_retry` raise it.
- `drivers/com.c`: `continuation[CIUKI_COM_MAX]`, one latch per port;
  `service()` and `service_deferred` raise it; the two quarantine branches
  ("IRQ continuation unavailable", "RX continuation unavailable") are gone.
- Fixtures that include `drivers/i8042.c` with their own work-queue fakes
  gained the latch beside the ring entry: `tests/host/i8042_test.c` (one
  deferred callback, run when interrupts return, as its ring fake),
  `tests/host/kernel_latency_test.c` (the same), `tests/host/usb/input_queue.c`
  and `tests/host/security/secure_input_queue.c` (unexpected there, as the
  ring entry was).
- `tests/host/serial_input_test.c` (the serial/USB/PS/2 pointer merge) did
  not build on this head: 15 references to the fixture's former `native`
  renamed to `native_storage`, and `boot_buffers_fixture.h` included for
  the controller's backing. It passes again.

### The PS/2 interrupt path through the production work queue (`tests/host/lease_input_test.c`)

The harness compiles the i8042 fixture with `I8042_TEST_PRODUCTION_LATCH`:
`drivers/i8042.c`'s raise is `core/work.c`'s, so a captured byte is decoded
only at a worker turn of the test. Bytes enter as on hardware: the fixture's
port model holds the byte and the test calls the registered IRQ 1 / IRQ 12
handler (`input_irq`) with interrupts off. `fill_ps2_ring` queues 64
distinct entries and checks that a 65th, `kwork_queue(input_work, 0)`, the
old hand-off, is refused and counted. `ps2_level_latched` is checked after
every interrupt and worker turn: while `raw_input` holds a byte or a loss
the latch is raised. `test_ps2_ring_full`, the ring full throughout, no
further interrupt and no `input_read` before the checks:

| Input | Checked |
| --- | --- |
| key press, one byte (1C) | latch raised, byte raw, nothing decoded in the interrupt, no ring entry asked for (`lost` unchanged); the next worker turn decodes it ahead of the 64 entries: KEY A down and TEXT 'a' in the merged queue |
| key release, two bytes (F0 1C) | two interrupts, one raise and one fold; `input_work` takes F0 and raises the latch itself for 1C; the release is in the queue after four turns, two of them ring entries |
| mouse packet, three bytes on IRQ 12 (left down, 3 right) | one raise; the third byte completes the packet after three latch turns with one ring entry between them: REL X 3, BTN left down |
| button release packet, the last input | BTN left up in the queue after six turns (three latch turns, one waiting entry before each) |
| a byte captured while `input_work` decodes (injected from `task_input_raw`, inside `enqueue`) | the interrupt's raise is a new turn (two raises counted, one pending); the second key follows after one ring entry |
| raw FIFO overflow, 70 bytes with no worker turn | 64 kept, 6 counted lost, one raise and 69 folds; the next turn reports RESYNC with `lost_count` 70 |
| `input_read` while a byte is latched (`input_retry`) | folds into the raised bit (one raise, one fold); one callback |
| end | ring and latches empty, `latched == latch_completed`, controller stopped cleanly |

The existing i8042 fixture (1,392,581 checks, both modes) runs its
interrupt-path cases through the latch fake unchanged.

### The COM continuation (`tests/host/com_test.c`, `tests/host/com_work_test.c`)

`com_test.c` keeps its model of the queue (one FIFO; `fail_work` refuses
every ring entry, nothing refuses a latch, the raised bit is cleared before
the callback). `com_work_test.c` builds the same file with
`COM_PRODUCTION_WORK`: the whole COM suite then runs on `core/work.c`, and
`ring_fill` puts 64 distinct entries in its ring and checks that a 65th is
refused and counted. The case that used to assert the quarantine
(`faults_and_abi`: refused work at one interrupt) now asserts the port
READY, the byte received and the UART re-armed. `continuation_ring_full`,
the ring refusing every entry throughout:

| Case | Checked |
| --- | --- |
| Microsoft serial mouse on COM1, one packet (left down, motion) | decoded in the interrupt (button and two REL events); port READY, not quarantined; `deferred`, latch raised, IER 0 |
| the release packet arrives while the UART is masked | the interrupt path does nothing; the worker's next turn drains it (button up), clears `deferred` and writes IER back |
| the next packet | served by its interrupt as before; on the production queue its continuation runs after exactly one ring entry (the one that waited through the first latch turn) |
| 32-byte burst on an open 16650 port | 8 bytes in the interrupt, 16 in the continuation, which raises its own latch for the last 8 (a new turn, after one ring entry on the production queue); all 32 read back in order; never quarantined |
| close while the continuation is latched | open refused (`-EBUSY`) until the worker has run it; then a new generation and an empty queue |
| end (production queue) | all 64 ring entries ran, nothing pending, `latched == latch_completed` |

### Mutation checks (round 3)

`build/codex/w32wake-r3-mutants.py`: each line applied to the kernel source
alone, the named harness rebuilt and run; every mutant fails at a test
check (sources restored and verified by SHA-256).

| Mutant | Harness | Fails at |
| --- | --- | --- |
| PS/2 interrupt hand-off back on a ring entry (the code before round 3) | lease | key press: latch raised, byte still raw |
| PS/2 interrupt does not raise | lease | the same check |
| `input_work`'s request for the next byte back on a ring entry (the code before round 3) | lease | key release: latch raised again after F0 |
| `input_work` does not ask for the next byte | lease | the same check |
| `input_retry` does not raise | lease | fold counted for the reader's observation |
| COM continuation back on a ring entry with quarantine (the code before round 3) | COM model; COM production | `faults_and_abi`: port READY with the ring refusing entries |
| COM interrupt does not raise the continuation | COM model; COM production | first transfer of the suite (`generations`) |
| the continuation's own request back on a ring entry with quarantine (the code before round 3) | COM model; COM production | 32-byte burst: 24 bytes queued, port READY |
| the continuation does not raise itself for a longer drain | COM production | a transfer longer than one drain (`generations`) |
| latch waits behind the whole ring (`core/work.c`) | lease; COM production | "next turn" with the ring full (lease route and PS/2; `continuation_turn`) |
| raised bit not cleared before the callback (`core/work.c`) | COM production | the continuation's own re-raise (`generations`) |

In the lease harness the fixture's ring fake accepts the mutants' ring
entry and runs it when interrupts return, so the two "back on a ring entry"
PS/2 mutants fail because the latch is not raised, not because the
production ring refused them; that the production ring refuses exactly that
entry when full is `fill_ps2_ring`'s own check.

### Not covered on the host (round 3)

- The real interrupt and the real scheduler: the tests call the registered
  handler with interrupts off and run `kwork_run_one` as the worker.
- A full work ring is produced by the tests, not observed on the trial
  machine.
- USB HID with the ring full: its wake goes through `kwait_wake_irq`'s
  timer fallback (design table); not changed and not exercised here beyond
  the existing timer tests (f0-46: 1000 due timers with a full 64-entry
  ring).
- The shared interrupt chain's continuation (`core/registry.c`
  `chain_resume`), whose refusal quarantines the line and its members: not
  changed (design, R3-6).
- Trial-machine expectation: no new record. A COM port can no longer show
  the reasons "IRQ continuation unavailable" / "RX continuation
  unavailable".

