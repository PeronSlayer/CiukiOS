# fx-pollherd: native poll/select wakes only the waiters whose descriptors changed

Directive `docs/directives/fx-pollherd.md`, 2026-11-27. Design:
`docs/design/win32-personality-contract.md`, "Amendment fx-pollherd". Host
evidence only: no QEMU run, no image, nothing on the trial machine. Exact
commands and exit codes are in the implementer report
(`build/codex/pollherd-report.md`).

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
  `kwait_wake_irq` before.
- Trial-machine expectation: no new record; fewer context switches during
  message storms (design, "Expected trial-machine records").
