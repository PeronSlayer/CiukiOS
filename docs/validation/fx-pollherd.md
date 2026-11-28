# fx-pollherd: native poll/select wakes only the waiters whose descriptors changed

Directive `docs/directives/fx-pollherd.md`, 2026-11-27. Design:
`docs/design/win32-personality-contract.md`, "Amendment fx-pollherd". Host
evidence only: no QEMU run, no image, nothing on the trial machine. Exact
commands and exit codes are in the implementer report
(`build/codex/pollherd-report.md`).

## Regression found by the B7 acceptance (2026-11-28)

Round 1 was reverted from the integration (`140ab9776`) after every
NetSurf case of the B7 acceptance (image `3041094d`) failed with
`[fault] native pid=6 tid=8 name=netsurf vector=14 eip=0058a617
address=736f6870`. Host analysis (details and commands in
`build/codex/pollherd-report.md`, "Regression"):

- The image's NetSurf `.text` is identical to the stage ELF; eip
  `0x58a617` is newlib 4.5.0 `_malloc_r` (`_mallocr.c:2500`) reading the
  size of a free-list chunk whose `bk` link is ASCII (`"lhos"`, consistent
  with `"localhost"`): a use after free or double free inside NetSurf,
  detected by `malloc`. The kernel has no such string.
- It happens during NetSurf start-up: no NetSurf window appeared, the HTTPS
  fixture received no request, and `acc-netsurf-site-1`/`-2` (no HTTPS
  fixture) fault the same way on image `31d612f1` (`ce6fa1fee`), the first
  image after B6 (`2bcc4822`, `d1c419921`) that ran NetSurf.
- That image also carries the toolchain requalification (clang 23.1.5) with
  the SDK, newlib and NetSurf rebuilt, and fx-vcachefix, fx-quiesce,
  fx-w32wake 1-3, fx-deskfocus 1-2 and fx-irqchain. The attribution to
  round 1 is not established.
- Round 1's poll path was audited for memory safety (pollfd copy-out,
  revents, entry and waiter lifetimes, the blocked list, socket, channel,
  pipe and mailslot head lifetimes): no defect found.
- New test `tests/host/lwip/netsurf_poll.inc` (in `--case fx-pollherd` and
  last in the full lwIP run): NetSurf-shaped TCP fetches through the poll
  system call with canaries around the user pollfd array, TLS-style partial
  reads verified byte by byte, peer close during poll, cancellation while
  the browser sleeps in poll (close, close and number reuse, close of one
  of two descriptors), a second poller on the same socket; afterwards no
  blocked poll and no poll entry on any socket head
  (`cu_socket_poll_entries`, host only). The stack test now runs with
  `detect_stack_use_after_return=1`. It passes on this tree, on round 1
  (`cf3c7e36d`) and on the base (`a83b8efa5`); four mutants (entries left
  on their heads, no descriptor-change wake, copy-out one entry too long,
  revents unmasked) fail.
- The `[supervisor] desktop stopped ... status=0 deaths=1` line that follows
  is the browser probe's cleanup (`f2_probes_desktop.c`, `cleanup:` stops
  the desktop after `browser_exit`), not a second defect.
- Open: the decisive check is QEMU's, the lead's: `acc-netsurf-site-1` on
  the canonical build of `140ab9776`.

## What changed

- `ciuki/pollwait.h` (new, kernel internal): `struct poll_head` (a wait
  queue head), `struct poll_entry` (one polled descriptor of one call),
  `struct poll_table` (one call: `triggered`, its wake), `poll_wake(head,
  events)` with Linux's key filter.
- `lwip/sockets.c`: `poll_run` registers one entry per descriptor on its
  object's head on the first blocking pass, before the readiness test, and
  sleeps on the call's own wait; `pollers` (blocked polls) for descriptor
  and signal wakes; per-socket heads woken by `notify` (POLLIN, POLLOUT,
  error) and the adapter's state changes; `net_fd_changed` targeted;
  `net_poll_interrupt`; the device class (`poll_devices`, a sequence moved
  at once and a latch for the walk); `net_ipx_changed`; `net_poll_stats`.
- `lwip/sys_arch.c`, `arch/sys_arch.h`: `cu_waiter` (the call's own
  `kwait`; a condition in the pthread host build).
- `lwip/poll.h`: the capture is also the call's entries, table and wait
  (3,252 bytes on i686). `lwip/syscalls.c`: the capture has its own frame
  (`poll_captured`) and is released there.
- `proc/channel.c`, `channel_npipe.inc`, `channel_mailslot.inc`: every
  `net_fd_changed(0, 0)` replaced by a keyed wake of the changed object's
  head (`channel_poll`, `npipe_changed(np, events)`,
  `mailslot_changed(m, events)`, the listening class in
  `channel_service_offered`); revocations now wake both heads; an
  attachment installed over a descriptor calls `net_fd_changed(p, fd)`.
- `proc/process.c`: `proc_interrupt` and `proc_stop` call
  `net_poll_interrupt` (that task's or process's polls) instead of the
  global wake. `net/ipx_runtime.c`: `net_ipx_changed`.
- No ABI, record, syscall, constant or user-mode change; the SDK's
  `poll()`/`select()` (`sdk/libciuki/socket.c`) are unchanged.

## Per object class (`tests/host/win32/kernel_pollherd_test.inc`, `--pollherd`)

The kernel-core harness (`tests/host/win32/kernel_core_test.c`) runs the
production `channel.c` (with `channel_npipe.inc`, `channel_mailslot.inc`),
`service.c`, `message.c` and the Win32 objects on the native process RAM
fixture. A native poller is registered as `net_poll` registers it: the
production `channel_poll_head()` of each descriptor and a
`ciuki/pollwait.h` entry keyed with the requested events | POLLERR |
POLLHUP. The CPU is one: a woken poller runs after the waker's call
returns, is counted once however often it was woken meanwhile, then scans
with the production readiness (`channel_poll_events`,
`channel_listen_poll_events`); with nothing ready it sleeps again and the
wake counts as spurious. Twelve pollers are asleep at once; after each
event exactly the listed pollers must have been made runnable, once, with
a ready descriptor; every other one untouched.

| Event | Runnable |
| --- | --- |
| desktop -> N on N's polled end | N's channel poll |
| N reads it (inbox not full); N -> desktop on an end nobody polls; the desktop reads it | nobody |
| desktop <-> Win32 program on its desktop link; w32srv request and reply; a posted Win32 message | nobody |
| N reads from a full inbox | the desktop's POLLOUT poll of that end only; the POLLIN poll of the same end skipped by its key (`filtered` 1, no wake) |
| the desktop refills it | nobody |
| pipe written while empty | the read end's poll |
| pipe written while not empty, read while not full | nobody |
| full pipe read | the write end's POLLOUT poll |
| pipe filled again | nobody |
| named pipe written by its client | the server end's poll |
| named pipe read by its server (POLLOUT nobody asked) | nobody |
| mailslot written | the server end's poll |
| mailslot read | nobody |
| a Win32 program starts (a pending link to each server) | the desktop's and w32srv's listening polls, both ready |
| both servers accept; the program closes its desktop link | nobody |
| the program connects to the desktop again | the desktop's listening poll (ready) and w32srv's (once, nothing ready: the listening class, design "Kept as class wakes") |
| a channel, a pipe and a mailslot of one poll change before it runs | that poll, woken once (`table.wakes` 1, three descriptors ready) |
| the desktop closes its end of N's second channel | N's hang-up poll |
| the pipe's write end is closed | the read end's poll |

An idle poller (a channel and a pipe nobody uses) is never woken.

## Measurement: poller wakes per channel send (`--pollherd-storm`)

fx-w32wake's storm, 1,000 rounds of a window resize beside a native
program that repaints: desktop -> program (CONFIGURE), program -> w32srv
(request), w32srv -> program (reply), two posted messages, program ->
desktop (RESIZE), desktop -> program (acknowledgement), native program ->
desktop (frame), desktop -> native program (acknowledgement); each message
read by its receiver. Seven channel sends, seven receives and two posted
messages a round. Asleep in `poll()`: the desktop over its end of the
native program's channel and its two Win32 desktop links, the native
program over its end, and an idle native program over a channel and a pipe
of its own. The thread that makes a call is not asleep in poll during it.

"Before" is the same test file built against the kernel sources of commit
`a83b8efa5` (`-DPOLLHERD_BASELINE`), whose channel code called
`net_fd_changed(0, 0)`; the test reproduces that function's lwIP
definition (sequence, `kwait_wake_all` on the shared queue: every sleeping
poller runnable). "After" is this tree.

| Per 7,000 channel sends | Before | After |
| --- | --- | --- |
| global wakes (`net_fd_changed(0, 0)`, each also every adapter wait) | 14,000 (7,000 at sends, 7,000 at receives) | 0 |
| pollers made runnable | 35,000 | 3,000 |
| of which with nothing ready | 32,000 | 0 |
| desktop poll made runnable | 9,000 (7,000 for nothing) | 2,000 |
| native program's poll made runnable | 12,000 (11,000 for nothing) | 1,000 |
| idle native program's poll made runnable | 14,000 (all for nothing) | 0 |

| Per channel send | Before | After |
| --- | --- | --- |
| pollers made runnable | 5.000 | 0.429 |
| with nothing ready | 4.571 | 0.000 |

Per round the needed wakes are the desktop twice (the program's RESIZE,
the native frame) and the native program once (the acknowledgement):
3,000 in 1,000 rounds, all that remain after.

Posted Win32 messages never woke a native poller, before or after.

A context switch on the trial machine is not measured here; the model
counts how many polling threads the kernel makes runnable and how many of
them had nothing to read.

## The production native poll (`tests/host/control_display_wait_test.c`)

Production `sockets.c` `net_poll`, `sys_arch.c` (the kernel variant, as
`native_poll_port.inc`), `core/sync.c`, the scheduler of `core/task.c`,
`channel.c`, `i8042.c`, `signal.c` and `process.c`'s `proc_interrupt`,
`stop_threads` and `proc_stop` on one emulated CPU
(`tests/host/test_kernel_latency.py`). The harness wrapped
`cu_wait_change` to count the poll's waits and to inject a publication
between the readiness test and the wait (race phase 1), before the kwait
enrolment (phase 2) and after it (phase 3). The poll now sleeps in
`cu_waiter_wait`; the wrapper moved there unchanged, and a second wrapper
counts the adapter's `cu_wait_change`, which no poll may enter
(`!adapter_waits` after every case).

Kept unchanged and green: completion, raw PS/2 input (deferred, one tick
later), forwarded input, close/reuse (POLLNVAL), peer hang-up, caught
signal (-EINTR), stop, timeout with the original deadline, ignored and
masked signals, the listening descriptor (own service: one wait; another
service: two waits and the original deadline), the three race phases for
every producer, the 65,000 ms idle waits without timers, the display tabs
and the 1 ms negative control; the IPC donation suite
(`channel_donation_test.c`, which includes this file).

Changed: the "spurious notification" of `SPURIOUS`/`SPURIOUS_TIMEOUT` was
`cu_changed()`, the adapter's change, which no longer reaches a poll. It
is now `net_input_changed()`, a device-class notification with nothing
queued (the poll has an input descriptor): still two waits and the
original deadline. A new case, `UNRELATED`, publishes at 25 ms an adapter
change (`cu_changed`), a new channel pair with a message on it, and
descriptor changes of slots the poll does not name: one wait, woken only
by its own completion at 250 ms.

`channel_donation_test.c` did not run on this head before (its `main`
never reserved the i8042 fixture's backing, which fx-bootmap3 moved out of
BSS, and `setup()` cleared it through a null pointer); one line,
`CHECK(!i8042_buffers_reserve())`, makes it run on this head and on
`a83b8efa5` alike.

## Sockets on the real stack (`tests/host/lwip/pollherd.inc`, `--case fx-pollherd`)

The pthread host build of lwIP 2.2.1 with the production adapter
(`tests/host/lwip/run.py`). Counters: `net_poll_stats`.

| Case | Checked |
| --- | --- |
| a poll on A; B (nobody polls it) receives a datagram | no wake, no new sleep, the poll still waits; queries of B with timeout 0 register nothing |
| A receives | the poll returns POLLIN after exactly one wake |
| a poll on A asking only POLLPRI; A receives | no wake (the stack's wake carries POLLIN); the poll times out |
| one poll on A and B; both receive | one wake |

The 24 simultaneous poll syscalls, close/reuse, interruption and abandoned
waits of q3logoff, and the whole real-stack suite (UDP, TCP, IPX/SPX,
DHCP/DNS, Winsock, PPP, netlog, SNTP), pass unchanged.

## Mutation checks

`build/codex/pollherd-mutants.py`: each mutant applied to one kernel
source, the named harness rebuilt and run; all 18 fail (sources restored
and verified by SHA-256). Log: `build/codex/pollherd-mutants.log`.

| Mutant | Harness | Fails at |
| --- | --- | --- |
| channel send: no POLLIN wake of the peer | classes | "desktop -> N on N's polled end" |
| channel receive: no POLLOUT wake when the inbox was full | classes | "N reads from a full inbox" |
| no key filter | classes | the POLLIN poll of the same end woken |
| no `triggered` test (a call woken per change) | classes | three changed objects: `table.wakes` 3 |
| pipe written while empty: no wake | classes | "pipe written while empty" |
| full pipe read: no wake | classes | "full pipe read" |
| named pipe: no poll wake | classes | "named pipe written by its client" |
| mailslot: no poll wake | classes | "mailslot written" |
| pending link: no listener wake | classes | "a Win32 program starts" |
| hang-up: neither the close nor the release wakes the peer | classes | "the desktop closes its end" |
| the old global wake back in `channel_send` | native | `UNRELATED`: two waits |
| a descriptor change wakes every poll of the process | native | `UNRELATED`: two waits |
| caught signal: the thread's polls not woken | native | caught signal never returns |
| device class: the sequence does not move at once | native | race phase 2, raw input |
| device class: no deferred walk | native | raw input never returns |
| the poll registers nothing | native | completion never returns |
| socket receive event: no POLLIN wake | sockets | the polled datagram: no wake (the poll ends by its deadline) |
| socket receive event without a key | sockets | the POLLPRI-only poll woken |

## Native SDK poll/select conformance

The SDK's `poll()`/`select()` wrappers (`sdk/libciuki/socket.c`) are
unchanged. Their conformance test (`tests/host/lwip/sdk_compile.py --run`
with the prepared SDK's headers: wrapper compilation, i686 layouts,
"socket records/errno, IPv4 conversion, select translation and
getaddrinfo") passes on this tree and on `a83b8efa5`. It did not link on
either before: `netdb.c` calls `ciuki_netbios_resolve`
(`sdk/libciuki/names.c`), which `sdk_test.c` now stubs as "not found".

## Not covered on the host

- The real scheduler and preemption: the kernel-core harness counts which
  pollers become runnable; `control_display_wait_test.c` runs the
  production `kwait` and scheduler on one emulated CPU.
- A device worker turn under load: the device class's walk runs at the
  worker's next turn (the latch of fx-w32wake round 2); the latency
  harness runs it at the next tick, as its `kwork_queue` fake did for
  `kwait_wake_irq` before. Round 2: measured under load
  (`tests/host/pollherd_latency_test.c`, production `core/work.c` and
  `core/sync.c`) and removed: the input head is walked in the decoder's
  turn (Round 2, "Input wake latency").
- Trial-machine expectation: no new record; fewer context switches during
  message storms (design, "Expected trial-machine records").

## Round 2 (2026-11-28): per-object heads, published roles, blocking calls on their socket, input latency

Directive round 2 (lead decisions 1-3). Design: `docs/design/win32-personality-contract.md`,
"Amendment fx-pollherd round 2". Host evidence only.

### What changed

- `ciuki/pollwait.h`: the table wake carries `any_context`; `poll_wake_any`
  (interrupt-safe walk); the device objects' head getters
  (`input_poll_head`, `audio_mixer_poll_head`, `media_poll_head`,
  `session_poll_head`, `net_state_poll_head`) and `net_poll_publish`;
  counters `published`, `published_any`, `request_sleeps`, `request_wakes`,
  `request_event_wakes`.
- `core/sync.c`, `ciuki/sync.h`: `kwait_wake_direct` (a private queue's
  waiter runnable in O(1) from any context). `lwip/sys_arch.c`:
  `cu_waiter_wake_any`.
- `lwip/sockets.c`: the device class head, its sequence and latch removed;
  `net_poll_publish`; `readiness_head` per object (IPX sockets on their own
  head); `net_ipx_changed(token)`; per-request waits (`struct request`
  `table`, `entry`, `sequence`, `waiter`; `request_snapshot`,
  `request_sleep`, `request_interest`, `requests_trigger`); the control
  worker's own wait (`control_kick`); the resolver's own wait
  (`dns_request.wake`); no `cu_changed()` left on a socket path.
- Publishers: `drivers/i8042.c` (`input_poll`, `queue_event`),
  `proc/grants.c` (`console_changed`), `audio/audio_dev.c` (`mixer_poll`),
  `drivers/media_dev.c` (`media_poll`), `core/session_events.c`
  (`session_poll`), `drivers/net.c` (`state_poll`), `proc/dirwatch.c`
  (`struct file_description` `dir_poll`, `ciuki/files.h`),
  `net/ipx_runtime.c` (`published[]`, `publish_events`).
- `proc/channel.c`: listener heads per namespace and service,
  `channel_service_offered(w32, service)`, `channel_service_roles_changed`
  (`ciuki/security.h`), called by `proc/process.c` `proc_publish` (a role
  holder) and `proc/win32/service.c` `W32_SVC_REGISTER`.
- No ABI record, syscall, message number, constant or public SDK header
  changed (`ciuki/pollwait.h`, `ciuki/files.h`, `ciuki/desktop.h`,
  `ciuki/security.h`, `ciuki/net_stack.h`, `ciuki/sync.h` are kernel
  headers outside the SDK's exported list).

### Per object class (`--pollherd`, kernel-core harness)

Changed rows against round 1:

| Event | Runnable |
| --- | --- |
| the program connects to the desktop again | the desktop's listening poll only (round 1: also w32srv's, which scanned for nothing) |
| a service role registered (`channel_service_roles_changed`), nothing pending | both listening polls, once, nothing ready (every listener head re-tests its role) |

Every other row is unchanged and green; the storm figures are unchanged
(0.429 pollers runnable per channel send, 0.000 with nothing ready).

### The production native poll (`control_display_wait_test.c`)

- `RAW_INPUT`: the poll returns at the publication's tick (`g_ticks ==
  event_ms`); round 1 returned one tick later (the class walk ran at the
  next worker turn). In the three race phases every producer, raw input
  included, returns at tick 0 with one wait.
- `SPURIOUS`, `SPURIOUS_TIMEOUT`: the notification with nothing to read is
  now a publication on the input queue's own head (`net_poll_publish(
  input_poll_head(), POLLIN)`, as `console_changed` does): two waits, the
  original deadline.
- `LISTEN_OTHER`: another service's pending link no longer wakes the
  ACCOUNTS listener at all (one wait, original deadline; round 1: two).
- `LISTEN_ROLE` (new): a pending ACCOUNTS link is offered while the
  fixture withholds the role, so the listener is not ready and the poll
  sleeps; at 250 ms the role is granted and `channel_service_roles_changed`
  runs: the poll returns POLLIN on the listener at 250 ms after one wait.
  Without the publication (mutant below) it never returns.
- The IPC donation suite (`channel_donation_test.c`) is green: a poll
  woken by `kwait_wake_direct` withdraws its channel donation itself.

### `/dev/session` and directory watches (`tests/host/proc/files_test.c`)

The harness's publication hook is now `net_poll_publish`; it checks that
`session_event_signal` publishes on `session_poll_head()` and that a watched
change publishes on that description's `dir_poll`. `files_test` stops
before those sections at a pre-existing check (`rename_path("/tracked.bin",
"/Full/long tracked name.bin")`, `files_test.c:621` on `cf3c7e36d`, the same
on this tree); a temporary copy that skips only `test_lifetime_and_legacy`
runs them: "PASS /dev/session" and "PASS native directory watch", and stops
later at `test_optical_native` (no `build/host/optical/fixture-0.iso` in
this worktree).

### Sockets on the real stack (`--case fx-pollherd`)

New case: two blocking receives (blocking sockets D and E). A datagram for B
(no blocked call) gives no event wake to any request
(`request_event_wakes` unchanged) and both keep waiting; a datagram for D
gives exactly one event wake, D returns 1 byte, E keeps waiting; one for E
returns E. The whole real-stack suite (`tests/host/lwip/run.py`: UDP, TCP,
IPX/SPX f6-27, DHCP/DNS, Winsock, PPP, netlog, SNTP, 24-poller q3logoff)
passes unchanged.

### Input wake latency (`tests/host/pollherd_latency_test.c`)

Production `core/work.c` and `core/sync.c`; figures in the design
amendment's table. The harness asserts, for every load: round 2 is
runnable in the decoder's own turn; round 1 needs a later turn; round 2 is
never later than round 1 (turns and time) or than before (turns); the
decoder's own turn is the same in the three variants. Before, the desktop,
enrolled first on the shared queue, is the last waiter `kwait_wake_irq`'s
deferred walk visits: one ring continuation per waiter (73 to 3,077 turns
under load). With the ring full the walk falls back to a 3-tick timer; on
this branch the timer service is itself a refusable ring entry and the
desktop was never woken within 2 s; built against the integration's
`core/sync.c` (fx-irqchain: the timer service a latch), 154 turns /
12.9 ms. Round 1 was never later than before; round 2 drops round 1's
latch turn (1.07 ms -> 0.52 ms in the busiest loads).

### Latency harness bound (2026-11-28)

The harness loop was bounded in device worker turns only; an idle worker
advances only the modelled clock (PIT ticks), so a poll that is never
woken (the `kwait_wake_direct` mutant on an idle load) looped forever. The
loop is now also bounded at 2 s of modelled time. Every woken case ends
within 305 ms; the figures above are unchanged (re-run on this tree and
with the integration's `core/sync.c`).

### Mutation checks (round 2)

`build/codex/pollherd-mutants.py`, 25 mutants (the round-1 device-class
mutants replaced by per-object, listener-per-service, role, any-context
and blocking-call mutants); all 25 fail, sources restored and verified.
Log: `build/codex/pollherd-mutants-round2.log`. Rows new in round 2:

| Mutant | Harness | Fails at |
| --- | --- | --- |
| a pending link wakes another service's listener head | classes | "a Win32 program starts": the desktop's listener not woken |
| a pending link wakes every listener head (round 1's one class) | classes | "connects to the desktop again": w32srv's listener woken for nothing |
| the input queue does not publish (`queue_event`) | native | raw input never returns |
| `kwait_wake_direct` makes nobody runnable | native | raw input never returns |
| the same, latency harness | latency | round 2 NOT WOKEN (idle worker, one poller) |
| a role registered while a poll waits is not published | native | `LISTEN_ROLE` never returns |
| a blocking call not on its socket's head | sockets | D's datagram: no event wake of D's request |
| a blocking receive keyed out of POLLIN | sockets | D's datagram: no event wake of D's request |
| a socket event wakes every socket's waiters (the shared queue) | sockets | the unpolled socket's datagram wakes a waiter |

The round-1 rows for channels, pipes, named pipes, mailslots, listeners,
hang-ups, the global wake, descriptor changes, signals, registration and
socket keys are unchanged and fail as before.

### Host harnesses with pre-existing failures (not fixed here)

Each fails on files this directive does not touch; the coverage they
would add was obtained another way:

- `tests/host/irq_work_replay.py`: every IRQ model handler passes, then
  the `firmware-input` replay does not link (`biosvm.c:1453`
  `pmm_alloc_normal_run`, called since `d5fa8a608`, 2026-11-20).
- `signal_test` (`host_kernel_tests.sh`): does not compile
  (`task_frame_boost` defined by `task.c` since `88318b7bc`, 2026-11-23,
  and by `proc_test.c`); `proc_test` and `desktop_test` pass.
- `tests.host.security.test_devices` `test_mixer_enforcement`: its
  `audio_test` build lacks the audio driver model objects (`crystal_*`,
  `emu10k1_*`, `at_midi_input_close` since `3a8ae64b6`...); the complete
  `audio_test` of `tests/host/audio/run.sh` run with
  `CIUKI_AUDIO_SECURITY=1` passes H05 mixer.
- `files_test`: `rename_path("/tracked.bin", ...)` (line 621 on
  `cf3c7e36d`, 622 here) and, after it, `test_optical_native` without the
  ISO fixture an earlier section generates (above).
