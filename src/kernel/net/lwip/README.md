# lwIP 2.2.1 kernel port (f6-10)

`import.json` pins the offline archive, compiled source list and patch hashes.
`build.py` verifies these before extraction and verifies every cached file before
reuse. There is no downloader or alternate version. The upstream archive and
its unauthenticated signature remain in `build/downloads/lwip/`; extraction is
under `build/external/lwip-2.2.1`. Upstream files are changed only by the recorded
patches, never by editing the cached source. The compiler includes all listed
core/API files; upstream `api/sockets.c` is excluded. This directory's
`sockets.c` implements CiukiOS descriptions and is separate kernel code.

Upstream BSD-3 notices are retained in the extracted sources and `COPYING`.
The combined compiled-source/header notices, archive identity and file list are
also under `docs/licenses/`; the image recipe installs them under
`/system/licenses`. CiukiOS port code is GPL-2.0-only; SDK headers/wrappers and
the shared native ABI remain MIT as required by F2.

The upstream patches have narrow purposes:

1. Return allocation failure when the TCP PCB pool is exhausted, preserving
   live/TIME_WAIT PCBs instead of using upstream's eviction fallback.
2. Invalidate cached DNS answers and synchronously drain pending callbacks and
   their UDP source PCBs when a DNS server changes. The adapter increments its
   resolver generation before draining; late results cannot populate a new
   generation's cache or release a reused request.
3. Use a correctly typed loopback callback rather than an incompatible function
   pointer cast (checked by the real-stack UBSan harness).
4. Replace the entire DHCP lease DNS list on ACK, clearing omitted server slots
   through the existing generation/cache invalidation hook. This covers
   same-address renewals from two servers to one or no servers.
5. Deliver DHCP DNS options to the interface owner. Each port retains its
   acquired list; only the primary updates the global resolver, and explicit
   DNS settings take precedence over DHCP. The bounded list now has three slots.
6. With linger enabled, skip full TCP queue fields on listening PCBs; their
   smaller allocation has no unsent/unacked queues. Also remove redundant
   parentheses in that newly compiled branch. See
   `docs/design/winsock-beta-completeness.md` for the real-stack regression.
7. Enabled zero linger always aborts non-listening TCP PCBs, including idle
   and fully acknowledged established connections, so their peers receive
   reset instead of EOF. Keep patch 6's listener allocation guard.

8. Make the MS-CHAP helper signatures and hex formatting compile under the
   existing freestanding warnings, without adding printf or disabling checks,
   and replace `strlcpy`'s `strcpy`/`strncpy` pair with one bounded copy.
9. Request DHCP NetBIOS name servers/scope and commit them only on a valid ACK.
   Broadcast replies use the receiving interface rather than the destination
   interface, which can be loopback for a global broadcast.
10. Seed upstream PPP's challenge pool with 32 bytes of kernel entropy for
    every dial. Entropy failure fails before acquiring a COM lease. Network
    sequence-number pseudo-randomness is not the authentication seed.
11. (0011) An empty configured PPP server user name accepts any peer name,
    as the Windows Direct Cable Connection host checks only its password.
12. (0012, fx-bc-nw6) TCP urgent data, BSD interpretation (the urgent pointer
    names the byte after the urgent byte, Winsock's default): the PCB keeps
    the peer's initial sequence number, the highest announced receive mark
    (reported to `sockets.c` through the weak `ciuki_tcp_urgent` hook before
    the payload is delivered) and a send mark; every segment sent before the
    send mark carries URG and the urgent offset. See
    `docs/validation/fx-bc-nw6.md`.
13. (0013, fx-bc-nw6) Request DHCP option 46 (NetBIOS node type) beside 44
    and 47; `stack.c` keeps it with the lease.

14. (0014, fx-gap61 NW-11) MPPC software compression (RFC 2118), alone or with MPPE (RFC 3078 sec. 4: compress, then
    encrypt; header bits A flushed, B restart, C compressed, D encrypted, 12-bit coherency count). `ccp.c` offers and
    accepts the C bit of CCP option 18 (`ppp_set_mppc()`, new `ccp_options.mppc`), `mppe.c` calls the compressor and
    decompressor of `mppc.c` (the FreeBSD release/14.1.0 `mppcc.c`/`mppcd.c` ported whole, notice and list of the few
    changes at the top of the file and in `docs/licenses/mppc-freebsd-14.1.0-NOTICES.txt`) and follows FreeBSD
    `ng_mppc.c` for the sequence: an expanded frame goes out uncompressed and flushes the history, CCP Reset-Request
    flushes it, stateless MPPE flushes on every frame, a lost frame makes the receiver discard until a FLUSHED frame.
    The two 8192-byte histories live in the lwIP heap only while CCP is up (`mppe_free()`: CCP down, PPP restart,
    PCB free). Checked against the independent RFC 2118 codec of `tests/host/lwip/mppc_ref.h`
    (`tests/host/lwip/mppc_test.c`, `dialup_test.c`, `pptp_test.c`).
15. (0015, fx-resolvqual) Request DHCP option 15 (domain name, RFC 2132 3.17), which Windows 95/98 DHCP clients use
    (KB 121005); `stack.c` keeps it with the lease as the DNS suffix of short names when no domain is configured.
16. (0016, fx-resolvqual) `LWIP_HOOK_DNS_FOUND_STATUS(status)` names the outcome of a failed lookup for the
    callbacks that follow (1 the name does not exist, has no A record or no DNS server is configured, 2 no server
    answered, 3 a server failure;
    `sockets.c` turns it into the resolver status), and a Name Error (RFC 1035 4.1.1 RCODE 3) ends the lookup instead
    of asking the next server: Windows 98 asks the next DNS server only when one does not respond (Resource Kit,
    "Using DNS for Name Resolution"). Other server errors still move to the next server. See
    `docs/validation/fx-resolvqual.md`.

`dialup.c` owns one session's exclusive COM lease, a copied transmit ring and
an event-driven serial worker. Upstream PPP supplies HDLC, LCP, PAP, CHAP,
MS-CHAP and MPPE/IPCP. PPPAPI calls synchronize with tcpip_thread; that thread
never blocks on a UART. DNS/default route publication and restoration run on
it. Closing during negotiation retains the PCB through the upstream two
6-second termination timers before releasing the lease. Session revocation
cancels and wipes credentials; another session cannot read the retained last
connection details. The phonebook never saves passwords. See
`docs/validation/fx-bc-cp.md` for the ABI and protocol fixtures.

F2-100 adds privileged syscall 90 and the settings/apply boundary described in
`docs/design/network-settings.md`. Core-thread callbacks own lwIP changes;
the applet's worker owns slow requests. Kernel file persistence runs outside
the core and uses the existing native atomic rename path.

Amendment 1 (2026-10-21) retains fd identity before user-memory preparation,
checks cancellation/deadlines at queued commitment, and keeps connect results
separate from SO_ERROR. Address loss uses retained endpoint/route state even
after upstream aborts a PCB. Successful full shutdown preserves EOF/HUP without
inventing an error. DHCP startup failures expose an internal error and retry
after one monotonic second. `../lwip_handoff.c` owns copied ingress/output;
`../bridge.c` remains reserved for f6-11's additive DOS tap.

The default close setting remains 500 ms. With native linger enabled,
api_msg uses its elapsed-time close branch; before linger was enabled,
api_lib initialized ceil(ms/500)+1 polls (two 500 ms polls). Positive linger
accepts option values up to 30 seconds, and the Winsock facade owns that public
blocking close wait. At native teardown's exclusive handoff, the control worker
caps netconn linger to one second, preserving the native close contract and
bounding delay to unrelated control work. A separate raw TCP path converts FIN-allocation
failure to success with TF_CLOSEPEND, bypassing those polls. The persistent
exhaustion fixture records this distinction; the raw-PCB deadline still needs
the lead's decision (see the validation note).

`lwipopts.h` is shared verbatim by target and host. The native 64-bit host
requires pointer-aligned allocator storage in `arch/cc.h`; this changes no pool
counts or protocol options. i686 measurements use the production alignment and
flags. The core owns raw/netif/configuration calls; normal and control workers
have exclusive sequential ownership. Socket and output request storage is
fixed. User waits and cleanup retain request storage through late completion.
Link callbacks use preallocated core messages. The existing driver ARP probes
remain available as driver evidence; normal ingress belongs solely to lwIP.

f6-22 records (`docs/validation/2026-10-22-f6-22-network-state.md`): DHCP
start and every DHCP state change (`[net] dhcp state=… ip=… gw=… dns=…`,
token-limited against lwIP's immediate re-DISCOVER after a NAK), a timeout
record with driver and stack frame counters after 30 s without a lease, the
resolver's first answer and first failure per DNS-server generation, and the
periodic `[net] stack` line. The NIC worker posts one preallocated watch
message (`net_stack_watch`); no lwIP timeout is allocated for them.

fx-dplaylan round 4 traffic records, written by the same watch pass at most
once per ten-second window (`sockets.c` `traffic_records`): one
`[net] socket pid= proto= local= peer= last= in= rx= rx_bytes= tx= tx_bytes=
closed= window_ms=10000` line per socket that moved data in the window
(`in`: datagrams/segments lwIP queued for it, 0 for IPX; `rx`/`tx`: receives and
sends its owner completed; `last`: the remote address it last sent to or
received a datagram from; IPX addresses as `network.node:socket` in hex),
then the sockets closed with unreported traffic (`closed=1`), at most 24
lines per window plus one `[net] socket suppressed=N` line; and one
`[net] udp recv= xmit= no_port= drop=` line of lwIP's UDP counters when they
changed (`no_port`: datagrams for a port no socket is bound to). Counters
are protected socket fields and a fixed 16-entry table of closed sockets;
nothing is allocated.

Focused checks (run serially with `nice -n 19`):

```sh
python3 tests/host/lwip/run.py
python3 tests/host/lwip/run.py --kernel
python3 tests/host/lwip/fd_run.py
python3 tests/host/lwip/fd_run.py --frame
python3 tests/host/lwip/sdk_compile.py --headers build/tools/ciuki-sdk/sysroot/include --run
```

The host tests use real pinned lwIP, pthread synchronization and scripted
Ethernet peers. They do not use Linux sockets as the stack. Sanitizer leak
detection remains enabled; a sandbox denying ptrace can prevent its final
leak scan and must be reported as an unsuccessful sanitized command.
