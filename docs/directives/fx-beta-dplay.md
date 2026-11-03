# fx-beta-dplay: DirectPlay deployed, qualified and with its lobby channel

- **Written:** 2026-11-03 21:20 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-beta-dplay`, branch `wt/fx-beta-dplay` from `wt/beta-img16` (`dbc67398e`).
- **Source:** the lead-commissioned beta gap audit `build/codex/beta-gap-audit.md` (main tree), items 1, 8, 33, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it.

## Owner decisions that bound this scope (2026-11-03)

- Win32 LAN multiplayer is accepted on the purpose-built LAN fixtures (`lan-t23`, `tests/win32/lan/`); no original game CDs or commercial clients are available, so no case may depend on them.
- The twenty DOS titles are the twenty shareware/demo titles of `tests/dos-titles/games20.json`.

## Audit item 1: Deploy the real DirectPlay DLLs

**Blocks:** B2, all DirectPlay clients. **Type:** qualification/deployment.

**Evidence:** `config/wine-upper.json:26727`, `:26742`, `:26757` record dplay/dplayx/dpwsockx with `qualified=false`; `:29716` contains pending qualification. `scripts/win32/upper_dlls.py:455` selects only qualified records. Current `build/apps/win32/builtin-store.json` instead lists the placeholder dplayx hash `5ba9965d…`. `docs/design/directplay.md:76` distinguishes successful H0 binding from unperformed H1 and session qualification.

**Implement:** complete exact-hash H1 DLL initialization/import closure and qualification records; stage the real trio and verify canonical-image readback. Preserve rejection of unqualified PEs. This is separate from proving multiplayer sessions in item 15.

**Primary sources:** [Wine 10.0 DirectPlay implementation](https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/dlls/dplayx), [Microsoft DirectPlay transport](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/e61a374b-be48-42a1-9fd4-c7a6efbd8b4b).

**Host proof:** real PE loader/DllMain H1, import/forwarder closure, reproducible builds, no placeholder hash in staged store, negative T1 rejection of altered/unqualified DLLs. **Size:** S–M. **Runtime:** QEMU deployment check required; physical LAN qualification follows item 15.

## Audit item 8: Qualify the DirectPlay IPX provider against Windows

**Blocks:** B2 mixed Windows/CiukiOS DirectPlay IPX LAN. **Type:** implementation/interoperability qualification.

**Evidence:** `third_party/wine/patches/0014-directplay-ipx.patch:20` explicitly introduces a CiukiOS wire profile; `:24` chooses SPX for guaranteed transport. `docs/design/directplay.md:119` records assumed enumeration socket BA08, paired endpoint layout and provider header; `:123` says they require Windows capture qualification. A CiukiOS-to-CiukiOS pair cannot establish compatibility with Microsoft's provider.

**Implement:** capture the licensed Windows reference provider's enumeration/addressing/reliable exchange; add independent packet fixtures and correct differences. Do not substitute the DirectPlay 8 diagnostic protocol or assume SPX is Microsoft's DirectPlay reliability format.

**Primary sources:** [Microsoft DirectPlay 4 protocol](https://learn.microsoft.com/en-us/openspecs/windows_protocols/mc-dpl4cs/bf75488a-d4a6-4aa1-9292-e1b8a994b597), original DirectX SDK provider ABI, Windows reference captures.

**Host proof:** captured-wire differential discovery/join/chat, malformed/fragmented messages and teardown. **Size:** L. **Runtime:** licensed Windows reference plus live CiukiOS peer, then physical Ethernet.

## Audit item 33: Implement the lobby message channel

**Blocks:** B2 DirectPlay clients relying on lobby-to-application messages. **Type:** implementation.

**Evidence:** pinned `build/external/wine-10.0/dlls/dplayx/dplobby.c:695` and `:995` return DPERR_OUTOFMEMORY for ReceiveLobbyMessage/SendLobbyMessage A/W. Current DirectPlay patches add registration/launch/lifetime but do not replace these methods; `docs/design/directplay.md:150` explicitly leaves the channel unqualified. A successful launched child is not a working message queue.

**Implement:** bounded copied queues, sender/application routing, message flags, size query/receive and event notification; disconnect/process death must drain ownership without stale handles. Keep process/session isolation and the existing connection-setting handoff.

**Primary sources:** period Microsoft DirectPlay Lobby SDK interfaces; [pinned Wine lobby source](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/dplayx/dplobby.c).

**Host proof:** actual patched methods across a parent/child harness, A/W parity, short buffers, event reset/rearm, peer death and quota/refusal cases. **Size:** M. **Runtime:** QEMU real child processes and original lobby client; physical multiplayer confirmation.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`); where the audit asks for QEMU or hardware evidence, deliver the runner case or probe and its host tests, and list the exact QEMU command the lead must run. Do not depend on commercial software. The report goes to `build/codex/fx-beta-dplay-report.md`.
