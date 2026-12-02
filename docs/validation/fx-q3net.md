# Quake III Winsock address conversion

Research and implementation record, 2026-12-02.

The upstream [Windows network backend](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_net.c)
sets only family, port and address in `NET_IPSocket`'s local `sockaddr_in`
when binding the default interface. Its eight `sin_zero` bytes are unspecified.
It enables FIONBIO and SO_BROADCAST before binding, retries ten ports, then
opens a separate IPX socket. `NET_OpenSocks` also leaves IPv4 padding unspecified.

The [Microsoft bind contract](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-bind)
accepts INADDR_ANY, describes too-short addresses as WSAEFAULT, and reserves
WSAEINVAL for an already bound socket. [sendto](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-sendto)
also uses WSAEFAULT for a short address and requires SO_BROADCAST for broadcast.
[Wine's address conversion](https://github.com/wine-mirror/wine/blob/master/dlls/ntdll/unix/socket.c)
(`sockaddr_to_unix`) accepts at least the IPv4 structure size and copies only
family, port and IPv4 address into a zeroed native address.
These are user Winsock semantics; the newer WSK SOCKADDR_IN documentation is
not evidence for Windows 98 application padding requirements.

Windows 98 Resource Kit chapter 29, `build/rskt/wrkc29_7.htm` (read from the
lead's read-only extraction), describes TCP/IP Winsock 2 and IPX/SPX Winsock
1.1 support, with compatibility through Wsock32.dll and Ws2_32.dll. Keep
the two socket families independent and retain their shared DLL state.

Repository comparison: `wsock.c:address_in` copies all 16 application bytes;
`net/lwip/sockets.c:address_check` rejects nonzero native reserved bytes.
The resulting EINVAL maps to WSAEINVAL at `addressed`, matching the ten
refusals in the private trial evidence. No address bytes were logged, so this
is a reproducible cause consistent with that evidence, not proof of the exact
stack contents on the trial machine.

Decision: normalize IPv4 input at the Winsock boundary for bind, connect
and addressed sends; preserve the native ABI reserved-byte validation. Copy
the 14 meaningful bytes for IPX. Accept larger application address buffers,
reject short ones with WSAEFAULT, and leave the caller's memory unchanged.
No public ABI or resource limit changes are needed.

## UDP close and immediate restart

The lead's LeakSanitizer-enabled rerun exposed an immediate rebind failure
after the ten UDP sockets close. Native `release` only marks the object
closing; the control worker later calls `netconn_delete`. Consequently the
descriptor can disappear while lwIP still owns its UDP port.

[id Software's NET_Config/NET_Restart](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_net.c)
closes the old sockets and opens their replacements in the same call.
[Microsoft closesocket](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-closesocket)
distinguishes descriptor release from asynchronous I/O completion and stream
linger; it prohibits concurrent application calls on the closing socket.
The Windows 98 Resource Kit chapter 29 (`wrkc29_7.htm`, lines 19–35) identifies
Winsock as its datagram/session API. It does not specify UDP port-release
timing; the Windows 98 immediate-release requirement is supplied by the lead.
[Pinned lwIP 2.2.1 lwip_netconn_do_delconn](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/api_msg.c)
removes the UDP PCB before acknowledging deletion. There is no UDP TIME_WAIT
to preserve.

Compatible interface correction (fx-u13q3net): syscall 35 reads only EBX;
ECX/EDX/ESI/EDI remain ignored, as existing binaries require. Use operation
`CIUKI_SOCKOPT_CLOSE_WAIT_UDP` (2) of the existing SOCKOPT record instead;
level, name, value, length and reserved fields must be zero. Get/set operations
0/1 keep their meanings. No new syscall number is allocated. This supersedes
the earlier CLOSE ECX mode, which broke the original ABI.

The [Microsoft socket reuse documentation](https://learn.microsoft.com/en-us/windows/win32/winsock/using-so-reuseaddr-and-so-exclusiveaddruse)
distinguishes rebinding an occupied port from releasing the original socket;
Windows 98 supports SO_REUSEADDR, but it is unnecessary for ordinary UDP
close/rebind. [Wine's closesocket](https://github.com/wine-mirror/wine/blob/master/dlls/ws2_32/socket.c)
removes its socket handle before closing the native handle. The Microsoft
concurrency restriction applies to the closing socket. Accordingly, commit
Winsock handle removal/cancellation under its guard, wait for native close
outside it, and protect final lease bookkeeping against descriptor reuse
with a per-lease serial as well as the startup generation. Count in-progress
closes separately so final WSACleanup still waits if that fd's lease is reused.

Winsock `closesocket` requests the new operation for IPv4 datagrams. After detaching the last
descriptor, wait for the existing control worker to delete that endpoint;
retain its active/hold/watcher exclusion. A socket generation guards slot
reuse, and deletion errors return EIO with the descriptor already released.
Malformed close-operation fields return EINVAL before detaching anything;
non-socket descriptors return ENOTSOCK without being consumed. Native close
and TCP linger retain their deferred behavior. The operation does not close other
descriptors of the same socket. It replaces the incompatible ABI constant, with an oracle
entry; no public structures, limits or panic paths change.

Discovery and join coverage follows upstream
[client code](https://github.com/id-Software/Quake-III-Arena/blob/master/code/client/cl_main.c)
(`CL_RequestMotd`, `CL_GlobalServers_f`, `CL_ServersResponsePacket`,
`CL_ConnectionlessPacket`) and
[net channel code](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/net_chan.c).
Master replies contain binary IPv4/port entries; the parser permits 256 per
packet. Game fragments use a 1400-byte packet limit and 1300-byte fragment
payloads. Deterministic host peers establish transport coverage; real Internet
availability and the complete unmodified game join remain lead trial checks.

## Original fx-q3net host verification

This section records the earlier lane's checks. Its CLOSE ECX interface and
ABI constant are superseded by the compatible SOCKOPT operation above;
current verification is recorded below.

The focused regression fails against the original facade at the first poisoned
IPv4 bind with `error=10022 family=2 port=27960`. With the conversion it passes
all ten bind ports, real conflicts and retry, IPX coexistence/slot reuse,
short/large addresses, local hostname resolution, MOTD and master DNS,
protocol 43/66/68 queries, binary replies of 1465 and 376 bytes (256 entries
total), challenge/connect byte transport, 1400-byte game packets and LAN
broadcast permissions. It checks descriptor, lease and allocation baselines.
The connect body is an opaque fixture payload, not a complete game handshake.

Passed, serially with `nice -n 19` and the explicitly requested sandbox setting
`ASAN_OPTIONS=detect_leaks=0`:

- `python3 tests/host/lwip/run.py --case fx-q3net`
- `python3 tests/host/lwip/run.py --case fx-beta-winsock` (also includes fx-q3net)
- `python3 -B tests/host/win32/test_winsock.py`
- `python3 -B tests/host/test_winsock_probe.py`
- `bash scripts/test/host_kernel_tests.sh --abi` (5224 checks; target JSON and
  native fixed-width fallback because the sandbox rejects the i386 probe).

Continuation verification: both focused cases pass again with the original
Q3 immediate-rebind assertion unchanged. Both also run a deterministic check
that pauses control before UDP PCB deletion, observes close still waiting and
the port still occupied, resumes deletion and immediately rebinds the port.
Retained duplicates and invalid close modes are covered. The existing native
deferred-close/TCP linger and Winsock cancellation suites pass. The ABI section
now passes 5225 checks, including `CIUKI_CLOSE_WAIT_UDP`; the API reference was
regenerated and checked. `nice -n 19 python3 tests/host/lwip/run.py --kernel`
passes 129 production-flag i686 translation units, relocatable link and the
FPU/SIMD audit; its budget ceiling is 3772416 < 4194304 bytes. The PE and probe
checks above pass again. This target compile check builds no image.

LeakSanitizer and the H1 adapter require the lead's external reruns. No image,
QEMU, hardware or live Internet success is claimed. Native IPv4 fragment
reassembly remains disabled by the existing network contract; the host master
fixture deliberately uses separate datagrams that fit Ethernet MTU.

## fx-u13q3net verification

The production descriptor fixture now calls `file_syscall` for syscall 35
with ECX containing a user pointer or 32, EDX/ESI/EDI/EBP poisoned, and verifies
that both descriptors close with the ordinary deferred-release path. Its
separate socket-close helper checks ENOTSOCK without removal, EBADF, exact
reference transfer and EIO after removal. The real-stack fixture exercises
the production SOCKOPT dispatcher for valid close, every malformed record
field, invalid pointers/registers, retained duplicates and non-socket fds.

The paused-deletion regression now requires a third thread to finish a real
nonblocking Winsock receive on another socket before deletion is resumed.
It then keeps a new lease at the old native fd across close completion and
verifies that lease survives. A second paused close checks final WSACleanup
after that fd's replacement lease is released: cleanup still waits, cancels
the original close and permits a clean restart. Closing-slot accounting is
separate from the fd lease, protected by its serial and cleared on completion,
linger restoration, thread cleanup or process-exit takeover.

Passed serially with `nice -n 19` and the owner's sandbox-only
`ASAN_OPTIONS=detect_leaks=0` exception:

- `python3 tests/host/lwip/run.py --case fx-q3net`
- `python3 tests/host/lwip/run.py --case fx-beta-winsock`
- `python3 tests/host/lwip/run.py` (full native stack, including 10000 lifecycle
  cycles, preparation/pin/close races, TCP/UDP/raw/IPX/SPX, poll and DHCP/DNS)
- `python3 tests/host/lwip/fd_run.py`
- `python3 -B tests/host/win32/test_winsock.py` (74 exports, correct shared DLL
  forwarding/ordinals, reproducible PE sizes 73728/12288)
- `python3 -B tests/host/test_winsock_probe.py` (3 tests; the first attempt
  lacked the local Wine headers, then passed with the existing read-only
  shared source checkout linked under build/external)
- `bash scripts/test/host_kernel_tests.sh --abi` (5238 target/native checks,
  128 unique devctl commands, 131 opcodes; sandbox i386 probe -31, fallback
  passed). The new constant has a literal oracle row; public record layouts
  and every syscall assignment are unchanged.
- `CIUKI_TEST_SDK=/home/peronslayer/Desktop/CiukiOS/build/tools/ciuki-sdk python3 -B tests/host/test_isomount.py`
  (all 4 affected integrated-lane checks, including target/native entry points)
- `python3 -B tests/host/lwip/resolvqual_build.py` (updated resolver endpoint
  and real stack/facade compile and link).

Also passed: `nice -n 19 python3 tests/host/lwip/run.py --kernel` (129 i686
units, relocatable link/FPU audit, budget ceiling 3772416 < 4194304 bytes),
canonical-flag target compilations of fdtable.c and syscalls_file.c,
`nice -n 19 python3 scripts/gen_api_reference.py`, and `git diff --check`.
No OS image was built. The independent resolver peer test was invoked with
`ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B tests/host/net/test_resolvqual.py -v`
and skipped because Samba nmbd is absent; TAP is also unavailable here.
This skip is not peer-qualification evidence.

LeakSanitizer and the deliberately skipped i386 H1 adapter still require the
lead's external runs. The exact commands, exit codes and prerequisites are
in `build/codex/u13q3net-report.md` in the implementation worktree. The lead
owns the package diary/index. Exact retail 1.30/1.32 executable comparison,
IP-fragmented master responses and an actual Internet join remain unproven;
the existing fixture's MTU-sized replies and opaque connection body do not
close those gaps.
