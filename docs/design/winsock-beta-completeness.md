# Winsock beta completeness

Scope: directive `fx-beta-winsock`, audit items 6, 7, 26, 27 and 28.

## Sources and implementation decisions

- [Microsoft WSACleanup](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsacleanup): only the final reference cancels process-wide pending calls, without messages or event signals. The current facade duplicates native descriptions without retaining cancellation ownership. Track these leases by startup generation and issuing thread; keep native sockets nonblocking and implement interruptible waits in the facade. Final cleanup prevents new startup during its drain and releases leases before returning. An intermediate cleanup only decrements the reference count.
- [Microsoft setsockopt](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-setsockopt) and pinned [lwIP 2.2.1 socket options](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/sockets.c), [netconn teardown](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/api_msg.c), [TCP timers](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/core/tcp.c): translate Winsock's two unsigned-short linger fields to the existing native linger record. Options belong to the native description. Preserve the heap, PCB, window and mailbox ceilings; report the effective buffer sizes, including clamping where the transport has a fixed budget. Enable native linger and keepalive behavior rather than caching successful option values only in the DLL.
- [Microsoft asynchronous reverse lookup](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsaasyncgethostbyaddr): the completion carries the request token, required buffer bytes and Winsock error. Serialize hostent/protoent/servent and every pointee into the caller's buffer, including unaligned buffers. Cancellation and completion publication share the facade guard. Resolve outside that guard and revalidate request ownership before publication.
- [Microsoft blocking hooks](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsasetblockinghook) and [cancellation](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsacancelblockingcall): support the legacy Winsock 1.1 interfaces, with hooks and cancellation owned by the issuing thread. Reject nested blocking calls. Keep the pinned Wine legacy ordinals in both DLLs; ws2_32 continues forwarding to the single wsock32 state. The pinned [Wine 10.0 wsock32 spec](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/wsock32/wsock32.spec), [ws2_32 spec](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/ws2_32/ws2_32.spec) and [SDK definitions](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/include/winsock2.h) are the export and layout references. The online tag copies were accessible; the exact commit URLs were unavailable through the research browser. Check the pinned local sources as well.
- [Microsoft WSAEnumProtocols](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsaenumprotocolsa), [WSAPROTOCOL_INFO](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/ns-winsock2-wsaprotocol_infoa), and [WSASocket](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsasocketa): expose a small deterministic base-provider catalogue for existing TCP, UDP, IPX and SPX transports. Use period A/W record layouts, truthful flags and size negotiation. Accept only catalogue records with matching provider identity and transport metadata; no QoS, multicast, layered provider or SPX II claims.
- [Microsoft gethostbyname](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-gethostbyname): resolver results are per thread and reclaimed at exit. Pair the TEB with its native thread identity and a facade generation. Release records through the kernel32 exit boundary, after DLL thread-detach callbacks and outside the loader lock. This also reclaims storage allocated by a detach callback. Final cleanup drains active users before freeing records.

The original [Windows Sockets 1.1 specification and SDK header](https://www.ibiblio.org/pub/micro/pc-stuff/ms-windows/winsock/winsock-1.1/winsock.html), sections 2.6, 4.3.13 and the `winsock.h` appendix, and Microsoft's [blocking-hook contract](https://learn.microsoft.com/en-us/windows/win32/winsock/blocking-hook-2) distinguish preemptive Win32 from the Windows 3.1 message-dispatch default. CiukiOS's default wait does not dispatch window messages. A supplied hook runs on its issuing thread, repeats while it returns TRUE, and may cancel that thread's call. A callable no-op represents the default when saving/restoring hooks. Closing a handle also cancels calls retaining that handle, including select. These rules use the Win32 thread model; they do not introduce an NTVDM architecture.

WSASocket retains the requested overlapped capability. Sockets made with flags zero reject overlapped submission/result calls; ordinary socket() retains its default overlapped capability. Accepted sockets inherit their listener's public mode and capability. The getaddrinfo/getnameinfo wrappers retain a result user through final publication, so releasing an internal DNS/UDP operation cannot let cleanup finish before the result is published or canceled.

The read-only Windows 98 Resource Kit, `wrkc15_4.htm` (IPX/SPX configuration), confirms that Windows 98 exposes IPX/SPX through Windows Sockets to 32-bit applications. This work extends that transport facade; it does not introduce an NTVDM model.

The owner accepted authored LAN fixtures in place of commercial clients. Tests must use those fixtures and public call-sequence replays, with no private census contents copied into tracked files. Runtime qualification remains the lead's responsibility; the implementer runs host checks only.

## Resource and close bounds

The target measurement before implementation was 3,362,816 bytes for the network ceiling proof, a 1 MiB lwIP heap, 160-byte TCP PCBs, 52-byte netconns, TCP_WND/TCP_SND_BUF=11,680, and eight receive-mailbox entries per TCP/UDP endpoint. The host target compile after the change measures 3,366,912 bytes, below the existing 4 MiB ceiling; heap, pool counts, PCB/netconn sizes and mailbox counts are unchanged.

- TCP receive/send buffer requests report the fixed effective 11,680 bytes. Datagram send storage reports the existing 1,472-byte IPv4 datagram limit. Positive requests are clamped to those fixed provider bounds; nonpositive requests fail. UDP/raw receive storage accepts positive limits up to eight times 1,472 bytes, with core-owned byte accounting and the existing shared packet/mailbox ceilings. Admission still depends on global pools; no memory reservation or larger allocation is promised.
- Linger uses Winsock's four-byte record, translates to the native eight-byte record, normalizes the enable value, and accepts at most 30 seconds. IPv4 stream close waits for actual queued/unacknowledged bytes; nonblocking positive linger with pending data returns WSAEWOULDBLOCK without releasing the public handle. Expiry selects an abortive native close. Final WSACleanup forces abortive teardown rather than inheriting an application's linger delay.
- Keepalive uses the pinned TCP timer's defaults: two hours idle, 75 seconds between probes and nine probes. The Boolean option changes the native PCB, not DLL-only state. Local teardown remains distinct from remote SYN/data/keepalive retry exhaustion; transport exhaustion reports ETIMEDOUT/WSAETIMEDOUT.
- There are at most 128 retained fd leases, 64 live resolver records, eight asynchronous lookups and eight pending vector operations. Cleanup drains native attempts, the asynchronous worker and active result users before another startup generation can begin. Already queued APCs contain a monotonic operation token; canceled slots are freed immediately and a later APC becomes a no-op. Process-exit takeover reclaims references belonging to already terminated peers.

Enabling upstream linger exposed an out-of-bounds read: `api_msg.c` tested `unsent/unacked` on a smaller listening PCB. The pinned patch `0006-linger-listener-safety.patch` checks LISTEN before reading those fields and removes a redundant-parentheses warning in the newly compiled branch. Host cases close listening sockets with both abortive and positive linger and exercise final cleanup with a blocked accept. No panic path is added.

## Review corrections (2026-11-04)

Rechecked the primary sources above against the committed implementation and
the lead's four findings. [Microsoft TerminateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread)
does not notify DLLs, so the ordinary ExitThread resolver hook cannot reclaim a
terminated worker. Use kernel32's existing post-termination cleanup boundary to
release that native thread ID's leases and resolver token/storage, without DLL
detach notifications or callbacks into the victim. Preserve normal ExitThread's
release after detach and its TEB/thread identity check.

[Microsoft closesocket](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket)
requires resource release and abortive reset semantics for enabled zero linger.
Close must transfer the already owned native descriptor into a tracked operation,
without allocating a duplicate; a nonblocking positive-linger refusal restores
the handle. Thread-local hook cancellation also restores an uncommitted close
for retry; final cleanup invalidates it and selects abortive release instead.
The pinned netconn code only aborts when data is pending, so extend
its listener-safe linger condition to abort idle and fully acknowledged streams
as well. Final cleanup uses the same policy.

The native teardown contract in `network-contract.md` remains binding: at most
one second of transport close waiting. Keep the caller's option value for
round trips and Winsock's interruptible wait (up to 30 seconds), but cap the
exclusive control worker's netconn linger to one second at final handoff. This
does not increase memory budgets or block native close on a remote peer.

## Self-handle and refused-close corrections

The second review's self-handle and refused-close corrections use
[Microsoft DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle)
and the TerminateThread/closesocket contracts above. A duplicated current-thread
handle refers to the same thread. Return the thread object's stored ID in the
existing object-query `value` field, and identify self before termination by that
ID and the handle's terminate right. This also avoids releasing ownership when
a self handle lacks permission. No new ABI record, constant or layout is needed.
While close owns a live socket's fd, acquisition reports WSAEWOULDBLOCK under
the facade guard. The overlapped worker consequently retries without publishing
a result; a refused linger close restores the fd and preserves pending I/O.
Committed closure still removes the handle. This retains close's ability to run
without a spare native descriptor, and also covers blocking-hook cancellation.

## Verification entry points

Run serially, prefixed with `nice -n 19`:

```sh
python3 -B tests/host/lwip/run.py --case fx-beta-winsock
python3 -B tests/host/lwip/run.py
python3 -B tests/host/lwip/run.py --kernel
python3 -B tests/host/win32/test_winsock.py
python3 -B tests/host/test_winsock_probe.py
python3 -B -m unittest tests.host.win32.test_kernel32.Kernel32Files.test_offline_facade
python3 -B -m unittest tests.host.win32.test_kernel32.Kernel32Files.test_fx_cdclose_thread_exit_outside_loader_lock
python3 -B -m unittest tests.host.win32.test_kernel_core.KernelCoreTests.test_production_mechanisms
```

The real adapter tests do not substitute Linux sockets. They cover traffic through every returned catalogue entry; buffer pressure; linger reset/deadline and keepalive failure on a silent Ethernet peer; legacy async payloads, short buffers, cancellation and window destruction; repeated hook cancellation/retry; peer closes; 96 sequential workers, simultaneous result isolation and 97 TEB generations; and four threads blocked in recv/accept/connect/select across reference-counted and final cleanup. The existing facade oracle covers event/APC suppression and process-exit takeover. Sanitizer leak detection remains enabled. A ptrace-denied LeakSanitizer exit is an unsuccessful command even when all assertions completed.

Review regressions stop recv/accept/connect/select/DNS workers without ordinary
thread detach, check fd and allocation baselines through cleanup/restart, fill
all 128 native fd entries before closing UDP/TCP and before nonblocking linger
refusal, and check WSAECONNRESET on idle and fully acknowledged loopback peers.
They also capture final cleanup's idle RST and queue unrelated native control
work behind a 30-second linger socket, verifying both objects drain within two
seconds. The kernel32 boundary fixture checks successful, failed and self
termination ordering without DLL_THREAD_DETACH. The PE probe adds terminated
I/O workers and idle/acknowledged abortive reset cases.

The second review regressions link production kernel32 into the real-stack
facade test. Workers duplicate their current-thread handle and terminate from
blocked recv and DNS hooks; termination does not return or perform ordinary
thread detach. Check the invalidated DNS token, empty leases/cache, cleanup
within one second, restart and fd/allocation baselines. The kernel object
fixture independently exercises production duplicate/query/terminate identity;
the boundary fixture also refuses cleanup for invalid, wrong-type and
query-only self handles. Another case saturates a loopback stream, submits
WSARecv, runs the async worker from close's SO_TX_BYTES query after fd transfer,
then proves WSAEWOULDBLOCK leaves it pending. Peer data subsequently completes
that receive with the exact payload and one event signal, reclaiming the job.
The PE probe includes duplicated self-handle recv/DNS termination and restart.

The authored PE builds explicitly with `nice -n 19 python3 -B tests/win32/lan/build.py --winsock`. The lead runs `nice -n 19 python3 -B scripts/test/run.py winsock-beta --case winsock-beta` after integration and its canonical build. This is one ordinary `qemu-t23` boot, using the runner's private overlay, restricted network and standard memory/swap scope caps. Source and PE hashes are checked before staging; no test rebuilds the image. The probe checks real name/ordinal forwarding, catalogue traffic, option values, thread churn, a real window-message pump and cleanup/restart under four blocked calls. Ethernet link-loss and physical LAN soak remain qualification work for the lead.

## Out-of-band data and the full catalogue (fx-bc-nw6)

TCP urgent data now runs end to end (BSD urgent pointer, lwIP patch 0012):
MSG_OOB send/receive/peek, SO_OOBINLINE, SIOCATMARK, `exceptfds` and FD_OOB,
as Microsoft's "Protocol-Independent Out-of-Band Data" describes. TCP/IP
advertises XP1_EXPEDITED_DATA; a PFL_HIDDEN raw ICMP entry is listed only by
the new `WSCEnumProtocols`. The NetBIOS fallback after DNS asks the kernel
engine (cache, WINS and broadcast in the node type's order) before LMHOSTS.
Sources and decisions: `docs/validation/fx-bc-nw6.md`. The real-stack case
`fx-beta-winsock` adds the OOB scenario; wsock32.dll stays in its 64 KiB slot.

## Buffers above one native transfer and failure records (fx-dplaylan round 4)

Found on the first live `lan-t23` DirectPlay runs (`docs/validation/fx-dplaylan.md`,
"Round 4"): Wine 10.0 dpwsockx (`dlls/dpwsockx/dpwsockx_dll.h:119`,
`dpwsockx_main.c:443`) keeps one overlapped `WSARecv` of its 65,536-byte
buffer, with a completion routine, pending on its UDP socket; the facade
refused any vector above `CIUKI_SOCKET_IO_MAX` (32,768 bytes) with
WSAEMSGSIZE, and the provider's receive thread ended before the session
existed.

Sources (Microsoft Learn, read 2026-11-24):
[WSARecv](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsarecv)
("If the message is larger than the buffers, the buffers are filled with the
first part of the message"; byte streams return "as much data as possible
subject to the available buffer space"; the completion routine runs in an
alertable wait),
[recvfrom](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-recvfrom)
(WSAEMSGSIZE only for a datagram larger than the buffer; no page states a
maximum buffer size),
[sendto](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-sendto)
and [WSASend](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsasend)
("If the data is too long to pass atomically through the underlying protocol
the error WSAEMSGSIZE is returned, and no data is transmitted"; a nonblocking
stream send may consume only part of the buffers).

Decisions:

- A receive of any size moves at most one native transfer (32,768 bytes):
  `recv`/`recvfrom` (`transfer_ex`), `WSARecv`/`WSARecvFrom` without and with
  OVERLAPPED. No datagram is that large: lwIP is built without IP
  reassembly (`IP_REASSEMBLY 0`) and IPX frames are smaller, so a datagram is
  never truncated by the clamp; a stream returns what is there, as before.
- A datagram send above one transfer is WSAEMSGSIZE in the facade (the kernel
  answered EINVAL for `sendto` with an address); the transport maximum stays
  1,472 bytes (kernel EMSGSIZE).
- A stream `WSASend` above one transfer: overlapped keeps every byte and
  completes when all are sent (partial transfers resume, at most 4 MiB in
  flight per operation, WSAENOBUFS above); non-overlapped originally moved
  one transfer and reported the count, as `send()` did. The blocking case is
  superseded by fx-cxwssend below.
- A NULL buffer with a length is WSAEFAULT (was WSAEMSGSIZE).
- Every failing call except WSAEWOULDBLOCK, WSA_IO_PENDING and
  WSA_IO_INCOMPLETE sends the W32 diagnostic `winsock check=SITE:ERROR
  module=wsock32.dll` (`fail_at`, SITE is the refusing facade function); the
  kernel writes `[win32] winsock pid= tid= site= error=`, 64 per process and
  one `suppressed` line (`src/kernel/proc/win32/diagnostics.c`). Wine's own
  ERR output is discarded on CiukiOS, so before this a provider's refused
  call left no trace.

Previously deferred (implemented by fx-cxwssend below): Windows blocks a blocking stream
`send`/`WSASend` "until all of the application buffer contents have been
consumed" (WSASend remarks); the facade returns after one native transfer
(at most 32,768 bytes and the free send buffer). dpwsockx loops on short
writes, so DirectPlay is not affected.

Host checks: `tests/host/lwip/run.py --case fx-beta-winsock` (`facade_large_buffers`:
dpwsockx's 64 KiB overlapped `WSARecv` with a completion routine, 64 KiB
`recvfrom`, scattered and event-signalled `WSARecvFrom`, a 70,000-byte
overlapped stream send and receive, the oversized datagram; and the failure
records), `tests.host.win32.test_kernel32` (`test_offline_facade`), and
`tests.host.win32.diagnostics.test_diagnostics` (`winsock_records`).

## Blocking stream sends (fx-cxwssend)

Research checked 2026-11-24, before implementation:

- Microsoft [send](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-send)
  and [WSASend](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsasend)
  distinguish blocking consumption of the complete application buffer from
  nonblocking partial progress. Overlapped completion means all buffers have
  been consumed, independently of socket blocking mode.
- Microsoft [socket options](https://learn.microsoft.com/en-us/windows/win32/winsock/sol-socket-socket-options)
  defines SO_SNDTIMEO in milliseconds for blocking sends. Use one monotonic
  deadline for the whole call, including every native chunk and vector entry.
- Wine 10.0 [ws2_32/socket.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ws2_32/socket.c),
  `WS2_sendto`, waits for synchronous completion and publishes the byte output
  only on success. Its [ntdll/unix/socket.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/unix/socket.c),
  `try_send`, `sock_send` and `async_send_proc`, retain the vector cursor and
  accumulated count across partial sends; the asynchronous completion carries
  that count even on error. Synchronous errors remain SOCKET_ERROR with the
  Winsock error; they must not become successful short sends after progress.
  Wine additionally queues nonblocking short writes in the background. The
  directive explicitly preserves CiukiOS's existing nonblocking partial-send
  behavior, consistent with Microsoft's documented contract.

Implementation decision: retain one native descriptor lease and deadline
through a blocking stream send, advancing only by bytes actually queued.
Synchronous WSASend gathers each native-sized chunk into its existing bounded
scratch allocation, including chunks spanning vector boundaries; no allocation
proportional to the total send is needed. Receive and datagram semantics stay
as above. Close and blocking-hook cancellation use the existing lease boundary
and report WSAEINTR even after progress. Overlapped sends keep accumulating
through their existing nonblocking worker and publish a partial completion
count on a terminal error. SO_SNDTIMEO does not limit overlapped sends.

The fx-netfix Round 8 regression found that the native adapter applied its
socket-option deadline even to `O_NONBLOCK` and `MSG_DONTWAIT` attempts. A
one-millisecond timeout could expire in the worker queue and reject an
otherwise ready transfer. Microsoft's [setsockopt documentation](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-setsockopt)
defines both SO_SNDTIMEO and SO_RCVTIMEO as blocking-call limits; its
[send contract](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-send)
allows immediate partial progress when space is available. The native
adapter must therefore omit those option deadlines for nonblocking attempts.
Keep fd-generation, signal and abandonment cancellation checks, the facade's
single blocking-call deadline, and the existing native blocking deadlines.
Deterministic host checks hold ready native sends and receives in the worker
queue beyond their option timeout for both forms of nonblocking operation;
the existing queued blocking-receive deadline check must still refuse to
consume data.

## A peer that goes away (fx-dplaylan round 5)

Research checked 2026-11-24. Microsoft
[send](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-send)
lists WSAECONNABORTED ("The virtual circuit was terminated due to a time-out
or other failure"), WSAECONNRESET ("reset by the remote side executing a hard
or abortive close") and WSAETIMEDOUT ("the system on the other end went down
without notice"). The Windows 98 Resource Kit ("TCP/IP Registry Key Entries")
bounds the time-out: `MaxDataRetries`, default 5 retransmissions of a segment
carrying data or FIN before the connection is aborted.

On two qemu-t23 guests a peer machine stopped after its DirectPlay process
was killed; the survivors' streams to it received no FIN and no RST. Their
blocking sends filled the stream's 11,680-byte buffer in about 104 s and then
waited for TCP to give up, which lwIP's release default `TCP_MAXRTX` 12 puts
about 19 minutes away. The facade polls a blocked call with a 1 ms native
sleep, so the waiting thread showed as running in user mode. CiukiOS now uses
`TCP_MAXRTX` 6 (`docs/design/network-contract.md`, [F6-02] amendment), the
Windows abort time. Real-stack evidence, `tests/host/lwip/winsock_suite.inc`
`facade_departed_peer`:

- vanished peer (no FIN, no RST, nothing acknowledged): a blocking `send`
  waiting on the full buffer returns WSAECONNABORTED at the sixth timer
  expiry (378 slow ticks: 189 s, 63 × the 3 s initial RTO; lwIP sends a
  sixth copy there and removes the stream on the next tick), not before;
  with the release default 12 it is still waiting after 390 ticks;
- a live peer that keeps a zero window is probed indefinitely (its answers
  restart lwIP's probe count); when it then vanishes, six unanswered probes
  end the stream (SO_ERROR WSAETIMEDOUT, the kernel's mapping of a timer
  abort without a pending call);
- a killed process whose machine stays up resets the stream: the blocked
  send and dpwsockx's pending overlapped `WSARecv` with a completion routine
  (Wine 10.0 `DPWS_TcpReceive`) both complete with WSAECONNRESET.
