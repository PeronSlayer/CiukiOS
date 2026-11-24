# DirectPlay 2–4 and Lobby 2–3

Directive: [f6-26](../directives/f6-26-directplay.md). Research checked on
2026-10-28. The implementation uses the pinned Wine 10.0 sources and the
existing CiukiOS upper-DLL pipeline; it does not import Microsoft's DLLs.

## Primary sources and implementation decisions

| Source | Finding and decision |
| --- | --- |
| [Microsoft DirectX 7 SDK, basic connection sequence](https://library.thedatadungeon.com/directx7/devdoc/live/directx/dpover_6ddl.content.htm) (archived SDK documentation) | Preserve the COM interfaces, EnumConnections/InitializeConnection, session enumeration, Open, CreatePlayer and Send/Receive sequence. The service provider is below the session/player/group implementation. |
| [Wine 10.0 dplayx](https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/dlls/dplayx), [dpwsockx](https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/dlls/dpwsockx), [provider ABI](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/include/wine/dplaysp.h) | Compile the actual pinned sources, with reviewable patches. The base provider rejects host creation and IPX; Reply and legacy Send are stubs. Lobby RegisterApplication falsely succeeds. Those base behaviours cannot support the requested LAN gate. |
| [MC-DPL4CS transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b), [host initialization](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/7cf81854-85ac-4d4e-9959-6c6ba7a1466c) | A host listens for UDP enumeration on 47624 and has TCP/UDP endpoints within 2300–2400. Broadcast destination is 255.255.255.255. Retain Wine's split TCP/UDP allocation within that range. TCP carries guaranteed messages; it is responsible for retransmission after underlying packet loss. |
| [MC-DPL4CS overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/bf75488a-d4a6-4aa1-9292-e1b8a994b597), [MC-DPL4R](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4r/23064f42-7a50-45ae-a4e2-fdde34019f27) | Distinguish the DirectPlay 4 core protocol from the optional reliable protocol. Do not advertise unsupported reliability/session options as implemented. Wine 10.0 has no host-migration implementation in dplayx; transport teardown alone is not migration. |
| [MS-DPDX](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpdx/fa7b2fcb-3b46-42db-9e47-2d8069741263), [transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpdx/2246db93-82c5-4fc0-bc85-981449b4f173), [userdata header](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpdx/d56986a3-60ab-4f06-a6f6-8f10a8a21542) | DXDiag uses the later DirectPlay protocol. A replay of its packets is independent format evidence, not proof that DirectPlay 4 peers interoperate. |
| [MS-DPSP](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpsp/3e44be62-2067-472a-9ef0-e937298b68fb) | This is Digest Protocol Extensions, not the DirectPlay service-provider protocol. The directive's reference is a naming error; use MC-DPL4CS/MC-DPL4R for DirectPlay 4. |
| [Wine 10.0 provider registration](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/loader/wine.inf.in) | Seed TCP/IP and IPX provider names, GUIDs, descriptions, DLL paths and reserved DWORDs under HKLM\\Software\\Microsoft\\DirectPlay\\Service Providers. Use the existing new-hive-only policy and preserve persisted user changes. The presence of an IPX registry entry does not qualify its wire protocol. |

The readable Windows 98 Resource Kit `wrkc12_1.htm` describes DirectPlay as
game connectivity over modem or network; it does not specify the IPX provider
wire format. It is not redistributed. Windows 98 AF_IPX is a Winsock provider,
not a V86 or NT NTVDM interface. The f6-26 provider work did not require a DOS
bridge or kernel ABI change; f6-27 adds the machine framing setting described
in [win32-ipx.md](win32-ipx.md).

## Validation boundaries

Host tests must exercise the patched provider callbacks and their Winsock
calls, rather than a separate implementation of sessions. Enumeration replies
and guaranteed sends need complete TCP writes, including short writes. Invalid
datagrams must not stop the receive loop. Each failed setup must release its
sockets, events and Winsock startup reference. Tests distinguish provider-level
peer simulation from end-to-end IDirectPlay COM execution.

No Windows 98 IPX provider packet capture or primary specification of its
DirectPlay 2–4 framing is currently available in this checkout. Guessing a
private framing or equating SPX with DirectPlay's reliable protocol would not
establish Windows 98 compatibility. This remains an explicit qualification
item; neither a registry entry nor a host fake can supply that evidence.

## Baseline f6-26 guest and title plan (superseded)

The f6-27 live two-guest plan supersedes this earlier concurrency restriction;
see [the current LAN plan](../validation/f6-27-lan-round2.md).
The original f6-26 proposal used the canonical image and two separate runner-owned overlays on the
qemu-t23 profile. Run the guests sequentially under the project's QEMU caps,
with a host Winsock/frame peer preserving the other guest's recorded protocol
exchange, or obtain explicit authorization for a simultaneous two-guest
exception. Never present a sequential replay as a live two-guest session.
Use an isolated Ethernet backend for IPX, not user-mode IPv4 NAT.

Start with redistributable SDK-style fixtures: one host, one joining peer,
then three through five peers; application-GUID filtering; session full and
join-disabled flags; player/group creation and deletion; reliable and lossy
chat; host close; lobby register/enumerate/launch/connection retrieval.
Record the exact image and PE hashes, serial evidence, packets and teardown.
Repeat TCP/IP with an independently licensed Windows 98/DirectX 7 peer.
IPX interoperability requires a captured Windows 98 reference exchange first.

Select period title fixtures from verified imports/documentation: a game
importing DirectPlayCreate/DirectPlayLobbyCreate or creating the DirectPlay
COM class exercises this work. Raw Winsock games (for example the upstream
[Quake network driver](https://github.com/id-Software/Quake/blob/master/WinQuake/net_wins.c))
are controls for the underlying stack and do not qualify DirectPlay. Keep
title binaries and private owner title lists out of tracked files. The report
records which title and end-to-end gates remain unrun.

For a period DirectPlay title, select **Age of Empires II: The Age of Kings**:
Microsoft's original [KB Q242556](https://jeffpar.github.io/kbarchive/kb/242/Q242556/)
(archived text) explicitly identifies its DPLAYX/DirectPlay 6.1a dependency.
[KB Q242904](https://jeffpar.github.io/kbarchive/kb/242/Q242904/) describes its
multiplayer connection choices. This is a research-selected title, not a claim
that a licensed fixture is present or has passed. Quake/WinQuake remains the
raw Winsock control, based on id Software's source linked above.

## Baseline f6-26 host evidence and outstanding work

The final patched PEs build twice identically, with zero unresolved eager
imports or forwarders. H0 production-loader binding passes for all nineteen
reused candidates. The sandbox kills the i386 H1 preflight with SIGSYS before
PE execution; the three new DLLs are explicitly pending qualification and are
not staged. The previously qualified sixteen DLLs retain their exact PE hashes
and their staged H1 evidence. This does not qualify DirectPlay sessions.

The native tests run the patched provider callbacks with two through five
simulated endpoints: host listener, enumeration, join endpoints, player/group
send and deletion, complete stream writes, datagram loss, host close and
setup rollback. The fake models TCP's recovery below the socket API; it does
not test CiukiOS TCP retransmission. The lobby test executes the exact patched
registration/enumeration helpers against a registry fake. Neither test is an
end-to-end COM session or a real child-process lobby handoff. ASan found and
verified the fix for Wine's group-removal use-after-free (unlink from the group
tree, not the player's tree). Both harnesses then reach their functional PASS
markers; LeakSanitizer's exit check fails under this sandbox's ptrace policy.
Leak detection remains enabled, and these runs are not reported as clean
sanitizer passes.

The independent replay covers the MS-DPDX EnumQuery layout and malformed
variants and distinguishes it from DirectPlay 4 framing. It does not add a
DirectPlay 8 stack. Windows 98 IPX transport interoperability, full IDirectPlay2/3/4 multi-peer conformance,
DirectPlay reliable-protocol/session flags, complete lobby lifecycle and
Windows 98 interoperability remain open. In particular, the inherited Wine
lobby message worker/lifetime and shared-memory handoff need end-to-end
validation before the launch path is qualified.

## f6-27 provider choices before implementation

The Microsoft [MS-DPDX transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpdx/2246db93-82c5-4fc0-bc85-981449b4f173)
uses datagrams and shares its IPX/UDP format, but describes DXDiag/DirectPlay 8.
[MS-DPSP](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-dpsp/3e44be62-2067-472a-9ef0-e937298b68fb)
is Digest authentication. Neither specifies Windows 98 DirectPlay 2–4's IPX
provider. [MC-DPL4CS transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b)
specifies TCP/IP addresses and ports, not an IPX socket assignment. The pinned
[Wine provider](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dpwsockx/dpwsockx_main.c)
rejects IPX; its session core has no migration implementation. The archived
[DirectX 7 SDK sequence](https://library.thedatadungeon.com/directx7/devdoc/live/directx/dpover_6ddl.content.htm)
defines the service-provider boundary; it supplies no missing IPX wire format.

Implement an explicitly CiukiOS IPX profile through AF_IPX: retain Wine's
20-byte provider header with a zero-padded 14-byte SOCKADDR_IPX in its address
slot, 32-byte paired stream/datagram player addresses, broadcast enumeration
to IPX socket 47624 (0xBA08), and endpoint sockets 2300–2399. These socket
assignments and provider framing are assumptions for host tests and require
Windows 98 capture qualification. Guaranteed messages use classic SPX streams;
this is a CiukiOS transport choice, not MC-DPL4R or a claim about Microsoft's
provider. Do not advertise optional DirectPlay reliable-protocol or migration
session flags as implemented. Preserve TCP/IP's wire format and reliability.

For lobby launches, the SDK's suspended-child/connection-settings sequence and
[Wine lobby source](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dplayx/dplobby.c)
are the references. Propagate reservation, settings, notification-worker and
resume failures; terminate a failed suspended child and release local and
remote duplicated handles. Exercise the actual launch helper with OS seams.

The f6-27 callback model runs both providers with two through five endpoints,
including peer node/socket addressing, discovery/reply, bounded datagrams,
short/interrupted stream writes, failed-stream replacement and cleanup. Actual
kernel fixtures independently inject TCP and SPX packet loss/reordering.
The provider fake supplies stream semantics; it does not itself prove the
kernel transport. The lobby model executes the patched launch and notification
helpers, all nine failure stages, A/W conversion and copied connection fields.
Its shared-memory and child-process APIs are seams, not live Windows processes.
The authored Win32 fixtures and current live plan in
[f6-27-lan-round2.md](../validation/f6-27-lan-round2.md) are the next COM gate.

The IPX path uses NSPROTO_IPX datagrams (packet type zero) and does not request
SO_REUSEADDR, which the exclusive per-node endpoint hub does not implement.
The host fake rejects that option on AF_IPX. One host enumeration listener per
machine is supported by this profile; additional concurrent hosts on the same
machine are not advertised. The inherited lobby SendLobbyMessage and
ReceiveLobbyMessage channel remains unqualified; event lifetime checks alone
are not evidence for that channel.

## fx-beta-dplay implementation contract

[Microsoft's period Lobby interface description](https://patents.google.com/patent/US6463078B1/en#description)
specifies queued messages, application ID zero in the child, the ID returned
by RunApplication in the parent, a non-consuming size query, and notification
events. The [pinned Lobby header](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/dplobby.h)
also defines `DPLMSG_STANDARD`; application messages carry zero flags and
system messages carry `DPLMSG_SYSTEM`. Receive and event-registration flags
are reserved and must be zero. A/W methods transport the same opaque bytes.

Implement two bounded copied FIFOs per reserved parent/child pair, serialized
by a named cross-process mutex with bounded waits. Message links use shared-area
offsets, never process-private pointers. Limit application messages to 4096
bytes and 16 queued messages per direction; reserve two further queue entries
for lifecycle messages. Exhaustion must refuse the whole send without changing
the queue. Preserve the connection-settings handoff. Each endpoint owns a
handle to the actual peer process object, plus duplicated notification events;
remote cleanup uses that process handle rather than reopening its PID.
Only the reserved parent or child may address a channel. Death/disconnect
drains copied payloads and closes local/remote owned handles; a parent may
receive the queued termination notification before its reservation is retired.

The [MC-DPL4CS transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b)
and [overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/bf75488a-d4a6-4aa1-9292-e1b8a994b597)
do not specify the missing Windows IPX framing. Keep the CiukiOS IPX profile
explicitly unqualified until independent reference captures exist. Do not
invent packet fixtures or infer Microsoft's reliable framing from SPX.
DLL deployment remains conditional on exact-hash H0/H1 evidence; neither a
host callback fake nor a sandbox-preflight skip qualifies a PE.

The notification worker acquires an existing CiukiOS
[GetModuleHandleExW](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getmodulehandleexw)
reference by its code address and releases it through
[FreeLibraryAndExitThread](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-freelibraryandexitthread).
This prevents DLL unload underneath a running worker; these are existing
internal dependencies of the CiukiOS core, not a claim about Windows 98's
export surface. [DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle)
uses the process context that owns each handle. Only SYNCHRONIZE and
PROCESS_DUP_HANDLE are requested for the channel's peer process references.
Validate a local event duplicate before duplicating that copy into the peer;
never reuse a caller's handle after acquiring the owned copy.

## fx-beta-dplay H1 qualification (2026-11-03)

The lead's host ran the confined i386 H1 adapter (it starts there; the
implementer's sandbox killed it with SIGSYS). The exact-hash PEs
`dplay.dll` `c68e4860…`, `dplayx.dll` `a0770312…` and `dpwsockx.dll`
`0883cf48…` loaded through the production loader with every DllMain attach
returning TRUE and every attached module detached; `wine_upper.py
record-evidence` then qualified them and they join the staged builtin store
(the qualified `dplayx.dll` replaces the census placeholder). OLEDLG and
WININET stay pending. Upstream Wine's
[`DPLAYX_DestructData`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/dplayx/dplayx_global.c)
returns FALSE from `DLL_PROCESS_DETACH`; the
[DllMain contract](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain)
ignores that value, so the qualification rule checks attach results only.
The w32-upper-dlls fixture gains one pure census entry per DLL (no registry,
process or network service): the DPLAY `DirectPlayCreate` forwarder resolves
to DPLAYX's export and refuses aggregation; DPLAYX creates and releases a
`DirectPlayLobby` object and refuses non-zero reserved data; DPWSOCKX
`SPInit` refuses a provider GUID other than TCP/IP or IPX before it fills the
callback table or starts Winsock (pinned
[dpwsockx_main.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dpwsockx/dpwsockx_main.c)).
This qualifies DLL loading and initialization only, not DirectPlay sessions,
the guest lobby channel or Windows IPX interoperability.

## fx-dplay2 lifecycle review follow-up

The reviewed semaphore could remain at zero after ExitProcess killed its
owner thread. [Microsoft semaphore semantics](https://learn.microsoft.com/en-us/windows/win32/sync/semaphore-objects)
do not restore the count on handle close or thread death.
[Mutex abandonment](https://learn.microsoft.com/en-us/windows/win32/sync/mutex-objects)
provides ownership transfer with `WAIT_ABANDONED`, but requires recovering the
protected data. CiukiOS implements that return in `src/kernel/proc/win32/wait.c`
and abandons owned mutexes in `objects.c`. All lobby waits now have a 100 ms
bound; failure refuses the call without accessing shared data. Normal unload
tries the guard with zero timeout. Process-exit DllMain skips both shared
cleanup and DP_FreeConnections: the OS closes its handles and mappings, and a
surviving endpoint detects death. This follows
[ExitProcess ordering](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess)
and [DllMain process-termination guidance](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain),
and preserves the fx-exitproc/fx-exitq3 prohibition on trusting terminated
workers' partial state or calling application code during process detach.

A rollback journal fits in the previously unused upper static half of the
existing 640 KiB mapping; a compile-time assertion checks the fit. It saves
reservation memory state, allocator occupancy and old queue links before any
mutation, with atomic activation/commit. Blocks referenced by the snapshot
cannot be reused until commit. An abandoned acquisition rolls back interrupted
allocation, append, dequeue and drain without trusting partially updated queue
links or counts; event levels are repaired for the recovering endpoint.
Handle slots are excluded from rollback, cleared before closing, and never
resurrected. Persistent retirement markers finish disconnects whose external
handle cleanup had already begun. The private mapping/guard names advance to
version 3 so older DLLs cannot interpret the new layout.

Every guarded entry sweeps reservations with positive evidence that both
endpoint lifetimes have ended. Each reservation receives a monotonic cookie
and a pair of named event tokens, each held only in its endpoint's handle
table. Closing that table removes the token's name. A surviving mapping user
briefly opens/closes those names to observe lifetime, then frees dead pairs'
copied queues/settings without interpreting their handle numbers in its own
handle table. A live process reusing an endpoint's PID cannot pin the old
reservation. Access-denied observations retain it for a later sweep; only
`ERROR_FILE_NOT_FOUND` proves token absence. Cookie wrap and existing token
names refuse a reservation rather than aliasing an old lifetime. The sweep
runs before allocation, so repeated dead pairs cannot exhaust reservations.
The [CreateEvent lifetime contract](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createeventa)
and [OpenEvent contract](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-openeventa)
were checked against CiukiOS `kernel32/core.c` and `proc/win32/objects.c`:
objects disappear on their last reference and missing names return error 2.
A retained terminated entry's
A/W connection getters now return `DPERR_APPNOTSTARTED`, including size
queries, before its terminal notification is drained. Queries compute their
required size under the guard. Application occupancy is independent of total
queue occupancy: 16 application messages plus both lifecycle notifications
can coexist in FIFO order.

The period [Microsoft Lobby interface description](https://patents.google.com/patent/US6463078B1/en#description)
and [Wine 10.0 Lobby header](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/dplobby.h)
remain the message/API references. The
[pinned Wine lobby implementation](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/dplayx/dplobby.c)
and shared-data implementation were checked against the pinned local source;
the online GitLab source fetch was unavailable. The
[Microsoft transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b)
and [protocol overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/bf75488a-d4a6-4aa1-9292-e1b8a994b597)
still do not supply Windows IPX framing/reference captures. IPX interoperability
remains open. This follow-up parks the rebuilt trio in
`PENDING_QUALIFICATION`; the earlier H1 section is historical evidence for
its listed hashes. The lead must repeat H1 and record-evidence before staging
the new implementation. The lead's exact-hash H1 run of 2026-11-04 (after
fx-dplay3, `docs/validation/fx-beta-dplay.md`) promoted the trio again:
nineteen qualified DLLs, the generated table and the guest acceptance counts
are restored; the three census exercises cover it.

## fx-dplay3 contention and notification follow-up

The [DllMain contract](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain)
distinguishes normal FreeLibrary from process termination. Normal child unload
must wake the existing parent worker even if the shared guard is busy. While
constructing the child under the guard, retain a private duplicate of its death
event; detach signals and closes that duplicate without reading shared state.
The worker owns a module reference and completes channel retirement after the
guard becomes available. Process-termination detach still leaves OS cleanup
and peer detection in charge.

The period [Microsoft Lobby description](https://patents.google.com/patent/US6463078B1/en#description)
requires queued lifecycle messages and receive-event notification. A timed-out
guard acquisition cannot acknowledge delivery. The system-message helper will
return completion status; the worker retries bounded acquisitions until the
message is queued or the launch is cancelled/channel is gone. It retains its
module and owned handles during retries.

[Mutex abandonment](https://learn.microsoft.com/en-us/windows/win32/sync/mutex-objects)
requires repairing protected state; [ResetEvent](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-resetevent)
leaves receivers blocked until explicitly signalled. Rollback must therefore
repair event levels even when a third mapping user recovers first. Such a user
opens the receiver process before probing its unique lifetime token under the
guard, checks that the process remains live, and temporarily duplicates its
registered event using [DuplicateHandle](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle).
The process handle binds the duplicate to that process object; the subsequent
token probe rejects PID reuse. Observers never retain lifetime-token references
outside the guard. No foreign numeric handle is used in the observer's table.

The [pinned Wine Lobby header](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/dplobby.h)
and local Wine 10.0 implementations remain the API baseline (the online GitLab
implementation could not be fetched). The [transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b)
and [overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/bf75488a-d4a6-4aa1-9292-e1b8a994b597)
provide no missing Windows IPX reference capture. The lead's exact-hash H1
requalification of 2026-11-04 qualified the trio at its fx-dplay3 hashes.

## fx-dplaylan: the name server answers a join (2026-11-24)

The first live `lan-t23` run (image `6c026c17`, two `qemu-t23` guests) failed
`lan-directplay-tcp` and `lan-directplay-ipx` on both guests. Two causes, both
reproduced on the host (`docs/validation/fx-dplaylan.md`):

1. **Fixture.** `lan2-directplay.exe` called `DirectPlayCreate(NULL, ...)`.
   The pinned [Wine 10.0 DirectPlayCreate](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dplayx/dplay.c)
   returns `DPERR_INVALIDPARAMS` for a NULL provider GUID, and Wine's
   conformance test `test_DirectPlayCreate`
   ([dplayx tests](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dplayx/tests/dplayx.c),
   run against Windows by the Wine test bot) expects exactly that, with
   `GUID_NULL` creating an unbound object (`DP_OK`) for `InitializeConnection`.
   The fixture now passes `GUID_NULL`. (The archived DirectX 7 reference pages
   for DirectPlayCreate could not be retrieved; the Windows-run test is the
   primary evidence used.)
2. **Name server.** Wine 10.0 dplayx implements only the joining side. A
   DPSP_MSG_ADDFORWARDREQUEST reaching the host fell into a "message to self"
   hack (send to player 1, `DPERR_INVALIDPLAYER`) and was never answered, so the
   joining `Open` timed out after 60 s: no machine could join a session that a
   CiukiOS DirectPlay interface created. Patch 0050 implements the host rules
   of [MC-DPL4CS]:

| Source | Decision |
| --- | --- |
| [3.2.5.4 REQUESTPLAYERID](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/a323182a-e8a8-4b70-921e-11327061fe16) | Only the open host allocates ids. A system-player (join) request needs JoinDisabled clear, a player request NewPlayersDisabled clear, both a free slot (CurrentPlayers < MaxPlayers); otherwise the reply carries `DPERR_NONEWPLAYERS` and id 0. |
| [2.2.11 ADDFORWARDREQUEST](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/3ad794ac-e734-48ea-b3f1-639103d9c3c3), [3.2.5.5](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/4f74e9fa-80da-4c00-8079-7daeec12a10c) | The host validates the packed system player (SP flag, id = PlayerID) and the session password, creates the remote system player with the request's provider header (its address comes from the accepted connection), then sends DPSP_MSG_ADDFORWARD ([2.2.8](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/9b221f00-8d76-4ac3-8084-aaa5ac90343b)) to every other joined machine's system player. A refused request is answered with DPSP_MSG_ADDFORWARDREPLY ([2.2.10](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/a965b1e6-d32f-4dff-aae7-69cfa0c1fc0d), "when there is an error"); the specification names no HRESULT for a wrong password, `DPERR_INVALIDPASSWORD` is used. |
| [3.2.5.6](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/d88ae182-66fd-44d4-bd5f-356e02ecdc77), [3.2.2.1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/ac2d861a-b9de-47f7-b04f-6a7dbb2da17b), [3.2.6.1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/cb8e74c5-417b-47a6-b30c-7572fb8beff6), [4.3](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/9d69d316-3d1e-41f6-89e9-4e7ab3158a06) | SUPERENUMPLAYERSREPLY goes to the joining machine after every DPSP_MSG_ADDFORWARDACK, or when the 15 s Name Table Population timer expires. The ACKs arrive on the provider's receive thread, so the wait runs on a per-join worker thread; Close and object teardown abort and join every worker before the provider closes. With no other joined machine the reply is sent at once from the receive path. |
| [2.2.53 SUPERENUMPLAYERSREPLY](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/2f253701-52af-4f7f-8e7e-3d48c191cf89), [2.2.3 SUPERPACKEDPLAYER](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/59101f7c-5cee-4490-891c-ec799089eb55), [DPSESSIONDESC2](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/8743fe84-59ab-4e98-b0a0-362aa8ce9b1d) | Offsets from the signature; session description with zero pointer fields, Unicode name, password only when set, then every player (the joining system player included) and every group (parents first). Layout and flags follow the Windows host emulated by Wine's `sendSuperEnumPlayersReply`: system players SP+PG (the host's also NS and PL), local players PL, VersionOrSystemPlayerID = dialect for system players, else the owning system player; narrowest length widths. Shortcuts are not tracked (count 0). Group flags are sent as stored; their translation to Windows' wire values is unverified. |
| [3.1.5.10 ADDFORWARD](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/79e029a7-6a33-4fb3-bc99-c824720c0643) | Already implemented by Wine on the receiving peer (create the player, ACK to the name server); the host now counts the ACKs. |

Further decisions: the host's own system player is created SYSPLAYER|NAMESRVR
(the specification requires NS with SP) instead of Wine's APPSERVER, so it is
neither counted in `dwCurrentPlayers` nor announced or enumerated as an
application player; the stored session description records whether its
strings are ANSI or Unicode, and the enumeration reply no longer reads a
Unicode name as ANSI; an unsolicited or late reply is ignored ([3.1.5.1](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/99fa390f-00f6-468e-9663-79a82abe9f8a))
instead of raising `DebugBreak` from the receive thread; `SetSessionDesc`
with a NULL description on the host returns `DPERR_INVALIDPARAMS`, the result
Wine's Windows-run `test_SessionDesc` expects, instead of dereferencing NULL
(the crash stopped Wine's in-process host/join tests on the old DLL as well).

Not changed, and recorded as gaps: Wine 10.0 `DestroyPlayer`/`Close` send no
DPSP_MSG_DELETEPLAYER and dplayx does not handle one
([3.1.5.14](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/6e3600f7-70a4-4570-b457-6f61cd0a5ef1)),
so a departed machine stays in the others' system group; the provider's
guaranteed group send then fails as a whole once that machine's stream cannot
be reopened. The LAN fixture therefore completes only when every peer has
both received and acknowledged a chat and lingers 8 s before closing (see the
validation record); games with more than two machines need DELETEPLAYER and
per-member group sends. Host migration, client/server ENUMPLAYERSREPLY and
secure sessions remain unimplemented. The Windows 98 Resource Kit
(`wrkc12_1.htm`) only describes DirectPlay as game connectivity over a modem
link or network.

## fx-dplaylan round 2: peer departure (2026-11-24)

Lead decision on round 1: DPSP_MSG_DELETEPLAYER for `DestroyPlayer`, `Close`
and a peer whose connection drops, the system messages applications get,
and group sends that a departed member cannot fail, as Wine patch 0051.
Upstream Wine has nothing to port: the dplayx and dpwsockx commits and merge
requests on gitlab.winehq.org since 2025-01-01 (checked 2026-11-24) are a
missing `break` in `DP_HandleMessage`, `GetSessionDesc` ANSI flag, lobby
`Connect` interface and build-system changes.

| Source | Decision |
| --- | --- |
| [MC-DPL4CS] v20240423 ([PDF](https://winprotocoldoc.z19.web.core.windows.net/MC-DPL4CS/%5BMC-DPL4CS%5D.pdf)) 2.2.25 DPSP_MSG_DELETEPLAYER, 3.1.4.5 Delete Player | Command 11, PlayerID of the deleted player, the other fields zero. Sent guaranteed to every joined machine (the system group), no reply. |
| [3.1.5.14](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/6e3600f7-70a4-4570-b457-6f61cd0a5ef1) | A client deletes only players it created; a received DELETEPLAYER removes the named player (an unknown id, a repeat, is ignored; one naming a local player is ignored). "The disconnect process results in the deletion of the client's system player": a remote system player's deletion is its machine leaving, and the players that machine created (same provider address, `DP_OwnerSystemPlayer`) are removed before it. |
| DirectX SDK (DirectPlay 5 reference, [DestroyPlayer](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0032.htm), [Close](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0025.htm), [DPMSG_DESTROYPLAYERORGROUP](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0099.htm), [DPMSG_DELETEPLAYERFROMGROUP](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0098.htm)) | `DestroyPlayer` on a player of another application returns `DPERR_ACCESSDENIED` (an unknown or system player `DPERR_INVALIDPLAYER`). Every removal gives each local player (not the removed one) a DPSYS_DELETEPLAYERFROMGROUP for each group the player was in, then DPSYS_DESTROYPLAYERORGROUP with its local and remote data, name, parent 0 and flags (LOCAL, SPECTATOR, SERVERPLAYER only); system players are never announced. `Close` destroys every locally created player, each with its DELETEPLAYER, then sends the system player's DELETEPLAYER before the provider closes. |
| Wine 10.0 [dplayx tests](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dplayx/tests/dplayx.c), run on Windows: `test_interactive_Receive`, `test_host_migration` | DESTROYPLAYERORGROUP is 52 bytes with NULL data and names for an unnamed player, flags DPPLAYER_LOCAL for a local player and 0 for a remote one. Messages already queued for a destroyed player stay receivable (the test receives create/destroy messages addressed to destroyed players), so the SDK's "removes any pending messages destined for that player" is not applied. After `Close` the closed object's queue is empty (`Receive` returns `DPERR_NOMESSAGES`): `Close` drops every queued message. |
| [DPSESSIONDESC2](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0091.htm) KEEPALIVE, [MC-DPL4CS] 2.2.5 KA, 3.1.2.5/3.2.2.2/3.2.6.2 Ping Timer | Windows removes abnormally terminated players only with DPSESSION_KEEPALIVE, by pings (35 s period, eight unanswered); without it "DirectPlay will not automatically keep the session alive if players are abnormally terminated". The lead's round 2 decision is that the host removes a peer whose connection drops in every session (decision recorded for the lead in the report). The ping timer itself is not implemented. |
| [MC-DPL4CS] 3.1.7.1 (only the host informs players that they left the session) | Only the session host decides that a machine is gone. The provider owns the transport: on the host, when a remote machine's stream ends and its stream address then refuses a new connection (a one-shot reply stream or a stream reopened after an error ends while the machine still accepts), dpwsockx reports the deletion of that machine's system player to DirectPlay in the protocol's own message. dplayx removes the machine's players and, as name server, repeats every deletion it made for a departed machine to the remaining machines; a machine that already had the departing machine's own messages ignores the repeats. Other machines never decide on their own. |
| Group sends ([IDirectPlay3::Send](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0058.htm) names no per-recipient result) | A guaranteed or datagram group send (`SendToGroupEx`, used for DPID_ALLPLAYERS and for DirectPlay's own announcements) tries every member machine; an unreachable member is skipped and the send returns DP_OK if any member was reached (a failure only when none was). A send to one player still returns the provider error (`DPERR_UNAVAILABLE` for a refused connection, `DPERR_CONNECTIONLOST` for a failed write). A deleted remote system player's cached stream is closed, so a machine that later gets the same address (a restarted peer on port 2300) is reached on a new stream instead of a stale one. |

Remaining gaps: no host migration and no DPSYS_SESSIONLOST when the host
leaves or dies (the others keep each other, joins and new players then fail);
locally created groups do not migrate to the host on `Close`; group creation
and membership changes are still not sent or received after a join (Wine
10.0), so other machines know groups from the join's SUPERENUMPLAYERSREPLY
only; a join waiting for a departed machine's ADDFORWARDACK waits for the 15 s
Name Table Population timer; the reachability probe and the provider's sends
use blocking `connect`, which waits for the TCP timeout if a machine vanished
without closing its sockets; on the guests the loss path relies on the
CiukiOS socket layer closing an ended process's streams (FIN or RST) for TCP
and SPX.

## fx-dplaylan round 3: group traffic, KEEPALIVE, host migration (2026-11-24)

Lead decisions on round 2: abnormally terminated players are removed only in
DPSESSION_KEEPALIVE sessions; the session host's departure migrates the host
role with DPSESSION_MIGRATEHOST and otherwise ends the session; group
creation, removal, membership and shortcut changes travel after the join;
a three-guest lan-t23 departure case. Upstream Wine master was checked
again (gitlab.winehq.org `dlls/dplayx` and `dlls/dpwsockx` commits and merge
requests, 2026-11-24): nothing to port. Wine patches 0052 (groups) and 0053
(session control), both authored in Wine's style.

| Source | Decision |
| --- | --- |
| [MC-DPL4CS] v20240423 ([PDF](https://winprotocoldoc.z19.web.core.windows.net/MC-DPL4CS/%5BMC-DPL4CS%5D.pdf)) 2.2.12, 2.2.13, 2.2.20, 2.2.23, 2.2.24, 2.2.26, 2.2.48; 3.1.4.6-3.1.4.15; 3.1.5.11, 3.1.5.15, 3.1.5.20, 3.1.5.21, 3.1.5.23, 3.1.5.24 | CreateGroup/CreateGroupInGroup: a joined machine asks the host for the id (REQUESTGROUPID, answered like REQUESTPLAYERID but not limited by NewPlayersDisabled or MaxPlayers, which concern players: 1.3), then DPSP_MSG_CREATEGROUP (command 9, the group as a DPLAYI_PACKEDPLAYER at offset 28 with its parent) goes to every joined machine. DestroyGroup sends DELETEGROUP (12); AddPlayerToGroup ADDPLAYERTOGROUP (13, as Wine 10.0 already did); DeletePlayerFromGroup DELETEPLAYERFROMGROUP (14); AddGroupToGroup ADDSHORTCUTTOGROUP (39, child in the PlayerID slot, parent in the GroupID slot); DeleteGroupFromGroup DELETEGROUPFROMGROUP (40); all guaranteed, IDTo 0, no reply. The receiver applies each as the local call would, with the same system messages; unknown ids and repeats are ignored. MulticastServer routing (ASK4MULTICAST) is not implemented: Wine's group sends stay direct. |
| [MC-DPL4CS] 2.2.3, 2.2.53 | The join's SUPERENUMPLAYERSREPLY lists groups parents first, then a shortcut section (ShortcutCount groups, each with its ShortcutIDs); the joiner applies the shortcuts after creating the groups. |
| DirectX SDK (DirectPlay 5 reference, [CreateGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0026.htm), [CreateGroupInGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0027.htm), [DestroyGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0031.htm), [AddPlayerToGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0024.htm), [DeletePlayerFromGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0030.htm), [AddGroupToGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0023.htm), [DeleteGroupFromGroup](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0029.htm), [DPMSG_CREATEPLAYERORGROUP](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0096.htm), [DPMSG_ADDGROUPTOGROUP](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0093.htm)) | Any application may change any group. DestroyGroup gives DPSYS_DELETEPLAYERFROMGROUP for each member, then DPSYS_DESTROYPLAYERORGROUP (type group, data, name, parent, flags); destroying a group destroys its subgroups first, each with its own messages. Shortcuts inside or to a destroyed group are dropped without a message. DeleteGroupFromGroup removes only a shortcut. Every local player gets the system message of a change, the player concerned too (Wine's Windows-run `test_AddPlayerToGroup` receives its own DPSYS_ADDPLAYERTOGROUP). |
| Wine 10.0 [dplayx tests](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dplayx/tests/dplayx.c), run on Windows: `test_CreateGroup`, `test_groups_p2p`, `test_EnumGroupsInGroup`, `test_AddPlayerToGroup` | A local group's DPSYS_CREATEPLAYERORGROUP is 48 bytes plus data and name, flags DPGROUP_LOCAL (plus HIDDEN/STAGINGAREA), `dpIdParent` the parent of a subgroup; a group created on another machine reaches each local player; AddGroupToGroup of a group already in the parent changes nothing and sends no message; EnumGroupsInGroup flags a shortcut DPENUMGROUPS_SHORTCUT, on the host and on a joined machine. The group model now follows this: a group's list holds its subgroups (whose parent is the group) and its shortcuts; walks over the session's groups follow subgroups only, so a group is found and visited once whatever the shortcuts (Wine 10.0 found only top-level groups and put a shortcut into the child itself). |
| [DPSESSIONDESC2](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0091.htm) KEEPALIVE; [MC-DPL4CS] 2.2.5 KA, 3.1.2.5, 3.2.2.2, 3.1.6.2, 3.2.6.2, 2.2.42, 2.2.43, 3.1.5.30, 3.1.5.31 | A player that ends abnormally is removed only in a KEEPALIVE session; otherwise it stays (lead decision, Windows behaviour). The SDK gives no timing; the timing is the specification's Ping Timer: every 35 s a machine from which nothing came since the last expiry gets a DPSP_MSG_PING (by datagram, as Windows in Wine's `test_PING`): the host probes every machine, a client the host; eight unanswered pings and the machine is gone (found at the latest about 9 x 35 s after it went silent). PING/PINGREPLY (IDFrom is the sender's system player, as Windows answers in `test_PING`) and game messages count as chatter. Windows' TCP/IP provider does not set DPCAPS_KEEPALIVEOPTIMIZED (Wine's Windows-run `test_GetCaps`), so detection is DirectPlay's. CiukiOS keeps round 2's faster evidence: a machine whose stream ended and whose address refuses a new connection has terminated its connection, the condition the Ping Timer establishes ("the connection ... SHOULD be terminated"); dpwsockx reports it, without a message header, on every machine of a KEEPALIVE or MIGRATEHOST session, and DirectPlay applies the same rules as for the timer. In a plain session nothing is probed or reported. |
| [MC-DPL4CS] 3.1.7.1, 2.2.33, 2.2.55, 3.1.5.32, 3.2.5.10, 3.2.5.11; [DPMSG_HOST](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0101.htm), [DPMSG_SESSIONLOST](https://techshelps.github.io/MSDN/DXMEDIA/directx/dxm/help/dplay/dpbu0103.htm); Wine's Windows-run `test_host_migration` | The host left when its system player is deleted (its Close) or, in a KEEPALIVE session, when it is lost. With MIGRATEHOST every machine removes the old host's machine (its players get DPSYS_DESTROYPLAYERORGROUP) and the remaining system player with the lowest id becomes the host: it marks itself name server, raises its id counter above every id seen, opens the provider again as the session's creator (enumeration socket; dpwsockx no longer refuses MIGRATEHOST), sends DPSP_MSG_IAMNAMESERVER (command 53: its system player, SP NS PG, its provider data) to each machine, repeats the old host's deletions as name server, and its players get DPSYS_HOST after the old host's player's destroy message (the order `test_host_migration` expects). The others wait for IAMNAMESERVER with the Ping Timer probing every machine; they then send host requests to the new host's system player instead of the provider's original name server. Without MIGRATEHOST the others get DPSYS_SESSIONLOST: players and groups stay readable, sends to the session return DPERR_CONNECTIONLOST, nothing is received, and Close tells nobody. The DirectPlay 5 SDK page says that without MIGRATEHOST new machines cannot join and new players cannot be created after the host leaves; the DirectX 6+ protocol specification (and the lead's decision) end the session. A host answers a ping from an unknown machine, or a second host claim, with DPSP_MSG_YOUAREDEAD; its receiver loses the session. |

Join window (found while preparing the three-guest case, where both joiners
start together): from its DPSP_MSG_ADDFORWARDREQUEST on, a joining machine is
in the host's system group and receives group sends, but its name table only
arrives with SUPERENUMPLAYERSREPLY, and Wine dropped every message while
`Open` was still running. A player or group the host created in that window,
a membership change, or a concurrent joiner's DPSP_MSG_ADDFORWARD (whose
acknowledgement the host then waited 15 s for) was lost. 0053 keeps such
messages in order and applies them once `Open` has the table; replies are not
kept; a kept player already in the table is not created twice (an ADDFORWARD
is still acknowledged).

Remaining gaps: MulticastServer and client/server sessions keep Wine 10.0's
direct sends; group ownership does not migrate to the host on Close (no
owner is tracked); the new host's id counter cannot rule out reusing an id
deleted before it joined; a vanished machine that never closes its streams
(cable pulled) is found only by the Ping Timer, and a guaranteed send to it
can block in `connect` or a full TCP send buffer until the transport gives up,
which also delays the timer; DirectPlay 4 Reliable Protocol sessions stay
unsupported. On the guests, the transport evidence needs the CiukiOS socket
layer to close a killed process's streams (FIN or RST) and to refuse a
connection to a closed port promptly; otherwise the Ping Timer finds the
machine.

## fx-dplaylan round 4: the provider's receive thread on CiukiOS Winsock (2026-11-24)

On the first live guest sessions (lan-t23 on the upd12s image, two and three
qemu-t23 guests) every DirectPlay case failed inside the session: the joiner
never found the session, the host never answered. The joiner's enumeration
broadcasts reached the host's lwIP (`[net] stack` rx/in grew by the joiner's
tx), but the host sent nothing afterwards, not even the ARP request its reply
connection needs; TCP/IP and IPX behaved the same. Cause, in CiukiOS Winsock,
not in the patches: dpwsockx's receive thread (Wine 10.0 `DPWS_ThreadProc`)
starts with an overlapped `WSARecv` of its 65,536-byte buffer on its UDP
socket and returns when that call fails; the facade refused vectors above one
native transfer (32,768 bytes) with WSAEMSGSIZE. Without that thread nothing
accepts a stream, reads the enumeration socket or runs a completion routine,
on the host and on the joiner. Host Wine's own ws2_32 accepts the buffer,
which is why the host-Wine sessions passed. Windows takes receive buffers of
any size (Microsoft Learn WSARecv, recvfrom); the facade now clamps a receive
to one transfer, and records every failing call
(`docs/design/winsock-beta-completeness.md`, "Buffers above one native
transfer"). dplayx, dplay and dpwsockx are unchanged; no upper DLL hash
changes.

The guest path gains records for the next live run: `[win32] winsock` lines
(a refused Winsock call, its facade function and error) and per-socket
`[net] socket` / `[net] udp` traffic lines (`src/kernel/net/lwip/README.md`);
the existing `[net] tcp connect` summaries cover the reply and reachability
connections. `lan2-directplay.exe` prints `LAN2 DirectPlay timing
enumerate_ms= open_ms= chat_ms=` before its result, its linger is 20 s (two
guest runs show 8.7-8.8 s volume waits) and its chat window 150 s (the host's
window starts before the runner types the joiner's command); the runner waits
270 s for its PASS line (`lan_live.DIRECTPLAY_SECONDS`).

Remaining: the facade has eight pending vector operations per process; a
host with a pending stream receive per remote machine plus its UDP receive
reaches that with seven remote machines (the next connection is refused with
WSAENOBUFS, now recorded).

## fx-dplaylan round 5: a killed peer on the guests (2026-11-24)

On the upd12t image (build `1059aff48`) `lan-departure-kill` failed while
`lan-departure-close` and every other DirectPlay case passed. The leaver's
guest ended its case at its own `[win32] exit … reason=killed` record and the
runner stopped that QEMU at once; the kernel closes a dead process's sockets
in `close_resources` after `w32_process_cleanup` printed that record, so no
FIN or RST left the machine, and the host's and the stayer's streams from it
never ended (no `DPWS_ReportLoss`, no reachability probe). Their guaranteed
chat kept the streams to it busy; after about 104 s (11,680 bytes at about
112 bytes/s) lwIP's send buffer was full and the next `IDirectPlayX_Send`
blocked inside dpwsockx's `DPWS_WriteAll`. `IDirectPlay4Impl_SendEx` holds the
session lock (`This->lock`) across the provider's `SendEx`, and
`DPWS_SendImpl` holds `sendCs` across its blocking `send` and `connect`, as in
upstream Wine 10.0 and current Wine master (GitHub mirror, read 2026-11-24:
the four dpwsockx commits since 2025-01-01, `892259ab87`, `80223a4ae1`,
`19294e0a26`, `886f2eaaac`, change only build and version resources). The
stayer's provider thread then waited for the session lock with its next
message, the Ping Timer of both machines waited for it at its next expiry, and
nothing could remove the leaver until lwIP's release default of 12
retransmissions gave up, about 19 minutes later. The waiting main threads ran
in user mode because CiukiOS Winsock polls a blocked call with a 1 ms sleep.

Changes: the transport aborts a stream that nothing acknowledges after
Windows 98's `MaxDataRetries` (`TCP_MAXRTX` 6, `docs/design/network-contract.md`),
and a leaving guest holds its machine until the other guests' runs end
(`scripts/test/lan_live.py`, step `lan-hold`), so that a killed process is
seen as Windows' peers see it: its machine resets the streams and refuses the
reachability connection. dplayx, dplay and dpwsockx are unchanged; no upper
DLL hash changes.

Remaining: a machine that vanishes for good (cable pulled, power lost) in a
KEEPALIVE session. After the transport gives up (63 × RTO), every guaranteed
send to it first runs the provider's blocking `connect` (lwIP: 18.5 s) under
both locks, and only the Ping Timer removes it (eight unanswered pings,
at least 280 s), late by those lock waits. A provider-side report of a stream
that the transport aborted, handled on the provider thread like an inbound
stream that ends (`DPWS_ReportLoss`), with sends to a machine under that check
not reconnecting, would remove it within one reachability probe; it changes
dpwsockx (patch 0054) and needs a re-record, so it is left to the lead.
