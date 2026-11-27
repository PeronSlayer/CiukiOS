# Channel priority inheritance — fx-fluid2 review validation

Updated 2026-11-05; local `date` checked before writing. Worktree:
`/home/peronslayer/Desktop/CiukiOS-wt-fx-fl-ipcdonate`, branch
`wt/fx-fl-ipcdonate`, base `c119977f39424852336f8895f78530462130557d`.

## Implemented

Addressed the three functional findings in
`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/fx-fl-ipcdonate-review-1735.md`
and added explicit cost evidence for its validation finding.

1. **Concurrent polling and owned waits:** cycle reachability follows both
   `waiting_on` and `depends_on`. Iterative propagation updates both owners
   on raises, input/I/O/starvation decay and share changes. Incoming donor
   records belong to their waiters and are indexed by owner; an update no
   longer scans every unrelated waiter at every hop. Walks allocate nothing,
   use no recursion or population-sized stack, and preserve the existing
   mutex-only lock-order checks and warning limiter. No new panic path.
2. **Direct poll:** `send -> poll(POLLIN) -> receive` installs donation without
   requiring a prior unsuccessful receive. Poll uses the retained endpoint
   and fd generation. Readiness queries and timeout zero install nothing
   and preserve an existing receive dependency.
   Poll dependencies expire before the waiter becomes runnable, including
   timeout, signal, another descriptor's event or a spurious wake. The next
   actual wait refreshes them. This prevents a woken client competing against
   its own loan. Nonblocking receive/sleep transports keep their persistent
   dependency across sleeps. One client's timeout preserves another client's
   pending ordinary-channel donation.
3. **Ordinary channels:** removed the inference that a peer send is a reply.
   Every send supplies read-wait eligibility, counted across queued messages;
   successful reads consume eligibility. Donation belongs to an actual empty
   read wait and ends when data becomes readable or the wait is abandoned.
   Notifications, requests, replies and callbacks are never classified by
   their direction. Duplex callback waits can donate in the reverse direction
   and a subsequent outer wait can donate again. Unframed messages contain no
   RPC identity: this is data-wait inheritance, not a claim to identify a
   protocol's final reply. Framed services retain exact exchange completion,
   including donation throughout a partial reply.
4. **Cost:** native handler identities cache thread slot plus task ID and
   generation. An unbound handler searches the thread table once, rather than
   searching that table for every task. Batch retargeting shares one
   reachability walk, rather than repeating it for every waiter. The existing
   cost probe now counts graph nodes and cleanup scans as well as donors.

Lifecycle handling retains exact-object revocation on reply, cancellation,
transport timeout, close, subject revocation and either task's exit. An idle
poller cannot replace an admitted service handler. Different actual receivers
retarget the outstanding clients, recomputing both owners. Framed receive and
ordinary receive waits use dedicated owned queues; send-space waits stay
ownerless. Audio-producer donation keeps the existing cap of 15.

No public ABI or SDK header changed. `kdonor`, the task work-list fields and
cost counters are kernel private. No ABI-oracle additions or API-reference
regeneration are required. No code was vendored, so the vendor `.c` inclusion
and duplicate-symbol check is inapplicable. Target `struct channel` is 728
bytes versus 488 at base, and 704 in the reviewed implementation. No memory
limit changed.

## Primary-source research and decision

Rechecked the sources before implementing the follow-up:

- Microsoft's preserved Win32 SDK [Priority Inversion](https://techshelps.github.io/Win32Api%20Documentation/html/o9bn.3.htm)
  describes dependency-based inheritance for Windows 95, unlike NT's periodic
  ready-thread boosts. It supports the Windows 9x resource-holder model;
  it is not documentation of NT LPC internals.
- Microsoft's [NT LPC design specification, NtReplyWaitReplyPort](https://computernewb.com/~lily/files/Documents/NTDesignWorkbook/lpc.pdf)
  specifies optional privilege-checked reply-wake boosts. The indexed section
  was readable; direct PDF retrieval returned HTTP 403. This is draft evidence,
  not a claim about every released NT implementation.
- Microsoft's [ALPC events](https://learn.microsoft.com/en-us/windows/win32/etw/alpc)
  distinguish waiting for a reply from waiting for a new message, and document
  Vista as the client baseline. ALPC is not Windows 98's IPC architecture.
- [KeSetEvent](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kesetevent)
  documents wait-satisfaction increments; [Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
  documents temporary boosts and decay. Neither establishes permanent priority
  elevation of an IPC server.
- Local Microsoft Windows 98 Resource Kit text, read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_1.htm` and
  `wrkc25_1.htm`, describes preemptive Win32 execution and the System VM,
  distinct from separate DOS VMs. It does not define an LPC/ALPC contract.

Decision: extend CiukiOS's existing VFS/kwait dependency mechanism; preserve
its boost caps, share lending and dynamic decay. Framed service exchanges
supply precise request lifetime. Ordinary channels supply data availability,
so inheritance follows the actual read wait without inventing RPC correlation.
The real libreg and account transports use nonblocking receives and nanosleep;
those dependencies must survive sleeps, unlike a single blocking poll turn.

The complete directive is 43 lines in both checkouts, with no additional
amendment block. The lead launcher was found and read at
`/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/launch-codex.sh`; its rules
match the explicit user restrictions.

## Regressions and cost evidence

`tests/host/channel_donation_test.c` uses production channel syscalls, framing,
sync, timers and scheduler, plus the production native-poll path. It covers:

- Files -> registry -> accounts -> VFS, maximum waiter selection, share lending,
  input expiry, audio-producer cap 15, I/O decay and starvation decay;
- a persistent polling dependency coexisting with a real owned wait, reverse
  nested calls, focus loss, cancellation, close and client/server crash;
- framed and ordinary direct poll, timeout zero, deadline, interruption, closure;
- notification -> RPC, queued requests and callbacks on ordinary channels;
- blocking fragmented replies, admitted cancellation, partial-reply timeout,
  generation reuse, ambiguous/actual handler transfer, and production
  `proc_stop` revocation during nested calls followed by descriptor cleanup.

The review driver minimally restores each reviewed defect separately. Each
reversion fails its specific regression; fixed code passes. A fourth negative
control restores the cost of global dependent scanning and exceeds the budget.
The base channel also fails the donation regression, while its workload replay
still runs, demonstrating the original load-induced delay.

| Four modeled accounts calls per Files/registry request | Idle | CPU/disk background |
| --- | ---: | ---: |
| Base channel | 4 ms | 33 ms |
| Implemented channel | 4 ms | 8 ms |
| Donation withdrawn explicitly | — | 33 ms |

One server request is assumed to cost 1 ms of CPU; disk completion timing is
modeled. These are scheduling regressions, not hardware measurements.

Cost stress fills all 256 native slots and adds 1360 unrelated sleeping tasks.
The longest native dependency chain is 255 hops. Counts are charged as follows:
10 us fixed bookkeeping (including a worst-case `proc_thread_for` scan),
100 ns per graph node, donor or cleanup-list visit, and 125 ns per thread-slot
lookup. These are explicit software assumptions for the reference 1 GHz class,
not measured Pentium III cycles or a bound for cold caches/firmware/all CPUs.

| Operation | Charged cost |
| --- | ---: |
| 255-hop installation | 86.50 us |
| 255-hop input raise / input and focus withdrawal / revoke | 61.00 us |
| 255-waiter handler retarget, including self-cycle refusal | 87.25 us |
| 254-waiter revoke | 35.50 us |
| Endpoint cleanup with 254 active waiters | 35.70 us |
| 128 waiters retargeted into a 126-hop chain | 60.90 us |
| Nested owner teardown | 60.60 us |

Every stress case checks the 100 us model limit. Reinstating the global scan
cost fails at over 6 ms. The native handler path avoids the original
O(tasks * thread-slots) lookup. The evidence qualifies the listed stress
models, not an unconditional physical bound for every possible kernel graph.
The physical 100 us requirement remains a lead integration/hardware gate.

## Verification

All host jobs ran sequentially at nice 19. Repository sanitizer settings were
preserved; leak detection was never overridden where a script leaves it enabled.
Logs and small standalone drivers are under ignored `build/codex/`.

| Exact command | Result |
| --- | --- |
| `nice -n 19 python3 -B -m unittest discover -s tests/host -p test_kernel_latency.py` | PASS: 16 tests, one pre-existing sanitizer-environment skip; production channel replay uses the suite's existing ASan+UBSan settings. |
| `nice -n 19 python3 -B build/codex/ipcdonate-review-check.py` | PASS: production regression, three minimal P2 reversions fail separately, global-scan cost negative control fails. |
| `nice -n 19 python3 -B build/codex/ipcdonate-review-check.py --control` | PASS: native poll events/races, 65-second idle waits, Display input latency <=1 ms, negative control. |
| `nice -n 19 python3 -B build/codex/ipcdonate-before-check.py` | PASS: fixed regression; base channel fails on the first missing donation; base/fixed workload replay produces 33/8 ms under modeled load. |
| `nice -n 19 python3 -B build/codex/ipcdonate-target-check.py` | PASS: 12 affected units (channel, sync, cpustat, task, thread, process, lwIP sockets, PMM, fdtable, Win32 files, cache and FAT), including cost-probe users, compile with canonical i686 flags, `-Werror` and 4096-byte frame limit. |
| `nice -n 19 python3 -B -m unittest discover -s tests/host/win32 -p test_kernel_core.py` | PASS: six tests; production core reports 589298 checks. |
| `nice -n 19 python3 -B -m unittest discover -s tests/host/security -p test_credentials.py` | ENVIRONMENT BLOCKED: three LeakSanitizer ptrace failures. Functional output includes fd revocation, H01 49087 checks with zero pages/heap/fds/subjects/channels, and SDK PASS. |
| `nice -n 19 python3 -B tests/host/lwip/run.py` | ENVIRONMENT BLOCKED: full real-stack harness reports ASan+UBSan PASS, including ordinary-channel poll/close and 10000 create/close cycles; exit 1 from LeakSanitizer's ptrace restriction. |
| `nice -n 19 python3 -B build/codex/ipcdonate-sync-check.py` | UBSan PASS: kernel services, zero failures. ASan+UBSan process exit is ENVIRONMENT BLOCKED by LeakSanitizer's ptrace restriction; driver records this explicitly without disabling leak detection. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --abi` | ENVIRONMENT BLOCKED: 3676 target/native layout checks PASS; native 32-bit execution unavailable (status -31), then LeakSanitizer's ptrace restriction. Public ABI headers are unchanged. |
| `git diff --check` | PASS. |

## Decisions needed and remaining items

No new product/API decision is required. Lead review and the canonical build
are still required before integration; an image build was prohibited here.
The lead must qualify the software cost assumptions on hardware and rerun
sanitizer-blocked commands where LeakSanitizer can complete.

On the next integrated hardware trial compare idle Files launches with launches
racing a CPU- and disk-heavy installer:

- `[sched] inherit ... reason=channel` confirms the relevant registry/accounts
  dependency path (bounded verbose diagnostics).
- `[registry] slow-request ... account_calls=... account_ms=...` must lose the
  img24 load-induced 118–152 ms delays. Absence of this >=100 ms record is only
  a threshold bound, not proof of equality with boot-time IPC latency; collect
  comparable account-call timings for that claim.
- `[desktop] first-frame name=files ... total_ms=...` provides the end-to-end
  result, with the existing IRQ-off software-work records for the 100 us gate.
  The separate startup queue owns the under-150-ms first-frame target.

No QEMU, systemd scope, image build, git add/commit/merge/push or diary edit was
performed. No hardware performance improvement is claimed from these host models.
