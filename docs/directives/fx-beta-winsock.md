# fx-beta-winsock: Winsock completeness for period games

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-winsock`, branch `wt/fx-beta-winsock` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 6, 7, 26, 27, 28, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 6: Cancel retained synchronous calls on final WSACleanup

**Blocks:** B2/B5 disconnect, retry and network-thread shutdown. **Type:** implementation.

**Evidence:** `sdk/win32/offline/wsock.c:84` duplicates a native fd for each synchronous call; `:114` closes the socket table and cleans asynchronous work on final cleanup but does not cancel those duplicated in-flight calls. Blocking connect/accept/recv/select can retain the native description. Inventory NW-7 (`docs/design/os-feature-inventory.md:409`) explicitly retains this issue.

**Implement:** track synchronous operations with startup generation and cancellation ownership; final cleanup cancels/drains them and prevents stale completion into the next startup generation. Keep intermediate WSACleanup calls reference-counted.

**Primary source:** [Microsoft WSACleanup](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsacleanup), particularly pending-call cancellation.

**Host proof:** real facade/native adapter with blocked recv/accept/connect/select on peer threads; final cleanup returns all fd/operation counts to baseline, no event/window notification, no stale completion after WSAStartup. **Size:** M. **Runtime:** QEMU threaded PE stress; physical link-loss confirmation.

## Audit item 7: Implement common game socket options

**Blocks:** B2 Winsock clients configuring transport buffering/close policy. **Type:** implementation.

**Evidence:** `sdk/win32/offline/wsock.c:230` maps only REUSEADDR, BROADCAST, ERROR, TYPE, timeouts, TCP_NODELAY and IP_TTL for IPv4. SO_RCVBUF, SO_SNDBUF, SO_LINGER and SO_KEEPALIVE are rejected by this switch. Exporting setsockopt/getsockopt does not cover these calls.

**Implement:** add the options actually used by the private period-client census, with correct structures, round-trip values, native ownership and documented resource bounds. Buffer options must reflect real limits rather than false success; measure the existing stack budget before changing it.

**Primary sources:** [Microsoft setsockopt](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-setsockopt), pinned lwIP socket/netconn options.

**Host proof:** original call-sequence replay, option size/error/round-trip tests, bounded send/receive pressure, close with pending data and keepalive/link failure. **Size:** M. **Runtime:** QEMU original clients and Ethernet peer; hardware LAN soak.

## Audit item 26: Supply the missing legacy Winsock asynchronous/blocking APIs

**Blocks:** B2 clients importing these Winsock 1.1 interfaces. **Type:** implementation/export coverage.

**Evidence:** `scripts/win32/stubs.py:30` records the legacy ordinals, but the production `wsock.c`/`wsasync.inc` implement only the name-based asynchronous lookup. Generated `offline-wsock.def`/`winsock2.def` omit WSAAsyncGetHostByAddr, WSAAsyncGetProtoByNumber/Name, WSAAsyncGetServByPort/Name, WSASetBlockingHook, WSAUnhookBlockingHook, WSACancelBlockingCall and WSAIsBlocking. Export generation in `scripts/win32/kernel32.py:114` includes only existing definitions.

**Implement:** the demand-confirmed missing async lookup variants and compatible blocking-call/hook cancellation semantics, retaining correct ordinals, shared state and thread ownership. This is distinct from process-wide final cleanup in item 6.

**Primary sources:** [Microsoft asynchronous reverse lookup](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsaasyncgethostbyaddr), Winsock 1.1 SDK, pinned Wine wsock32 spec.

**Host proof:** PE name/ordinal binding, exact completion payload/error/buffer sizes, cancel/window destruction and hook reentrancy. **Size:** M. **Runtime:** QEMU message-pump clients required; physical network smoke.

## Audit item 27: Add protocol enumeration and protocol-info socket creation

**Blocks:** B2 Winsock 2 clients selecting available transports. **Type:** implementation/export coverage.

**Evidence:** current facade/generated definitions omit WSAEnumProtocolsA/W. `sdk/win32/offline/wsock.c:495` rejects every non-null protocol-info argument to WSASocketA/W, although the kernel supports IPv4 and IPX/SPX. Merely exporting WSASocket is insufficient for a client that enumerates a provider and creates that returned socket type.

**Implement:** bounded, truthful protocol records for the transports actually implemented and the corresponding protocol-info WSASocket path. Do not advertise unsupported QoS, multicast or SPX II capabilities. Tie catalogue expansion to demonstrated beta-client demand.

**Primary source:** [Microsoft WSAEnumProtocolsA](https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsaenumprotocolsa), period WSAPROTOCOL_INFO/WSASocket SDK definitions.

**Host proof:** size-query/short-buffer/filter/A-W/flags tests, create and communicate using each returned record, invalid/fabricated-provider rejection and both DLLs' shared state. **Size:** M. **Runtime:** QEMU enumerating PE and original client; physical LAN confirmation.

## Audit item 28: Reclaim resolver storage at thread exit

**Blocks:** B2/B5 long-running clients creating network workers. **Type:** implementation.

**Evidence:** `sdk/win32/offline/wsock.c:35` declares a process-lifetime cache; `:74` allocates 64 entries indexed by TEB pointer, `:80`/`:81` reuse only matching or empty owners. Owners clear only at final WSACleanup (`:120`). The DLL uses `/noentry` (`scripts/win32/kernel32.py:127`), so there is no DLL_THREAD_DETACH path. Fresh worker identities can exhaust the cache; TEB-address reuse also needs correct lifetime handling.

**Implement:** bind each cache record to a thread generation and release it through the existing thread lifecycle/DLL notification boundary, without invalidating another live thread's result.

**Primary source:** [Microsoft gethostbyname](https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-gethostbyname), which defines per-thread returned storage and exit cleanup.

**Host proof:** more than 64 sequential unique workers, simultaneous result isolation, TEB reuse, final cleanup and alloc/free baselines. **Size:** S–M. **Runtime:** QEMU threaded PE churn; physical soak.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-winsock-report.md`.
