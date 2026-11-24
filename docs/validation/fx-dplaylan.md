# fx-dplaylan: DirectPlay TCP/IPX LAN cases of the first live lan-t23

Directive: [fx-dplaylan](../directives/fx-dplaylan.md). Design and primary
sources: [DirectPlay design](../design/directplay.md), section "fx-dplaylan".
No QEMU, no image build and no guest run by the implementer; the guest cases
below are for the lead.

## Guest evidence (lead, image `6c026c17`)

Runs `801fc957` (lan-directplay-ipx) and `a84e35f2` (lan-directplay-tcp) of
`tests/suites/lan-t23.json`. On the host guest, `lan2-directplay.exe`
(`ce8ee340…`, built from the HEAD `directplay.c` `d416521f…`) reached `stage=ready`, printed
`[user 71] FAIL DirectPlayCreate` (`[user 72]` for TCP) and exited with code 1
(`require()` → `ExitProcess(1)`). That line matches the case's forbidden
pattern `^\[user \d+\] FAIL `, so guest 0 failed and the runner stopped guest 1
("LAN peer failed; stopping guest"); `lan_live.py` then reports both children
as "failed, unclean or fixture identity mismatch". The w32srv `slow-rpc
op=client ms=2926` line is unrelated to the failure.

## Causes

1. The fixture passed a NULL provider GUID to `DirectPlayCreate`; Wine 10.0
   (and Windows, per Wine's `test_DirectPlayCreate`) returns
   `DPERR_INVALIDPARAMS`. Fixed: `GUID_NULL` (all-zero GUID).
2. With that fixed, a join still cannot succeed: Wine 10.0 dplayx has no
   name-server handling of DPSP_MSG_ADDFORWARDREQUEST. Fixed by Wine patch
   0050 (`third_party/wine/patches/0050-directplay-host-join.patch`).
3. The fixture's completion raced peer departure: a peer left as soon as it
   had heard one chat, and a slower peer's guaranteed send or reply to it then
   failed (Wine sends no DELETEPLAYER, so the departed player stays in the
   system group). Fixed in the fixture: a peer completes only when it has each
   peer's chat and that peer's acknowledgement of its own chat, then lingers
   8 s answering late chats before `DestroyPlayer`/`Close` (both now checked).
   The PASS line is unchanged and still printed after `Close`.

## Host reproduction

Host Wine 11.20 runs the authored PE as Win32 runtime only, with the
CiukiOS-built `dplayx.dll`/`dpwsockx.dll` as native overrides (their
"Wine builtin DLL" DOS-stub marker zeroed in the copy, otherwise host Wine
substitutes its own builtin). Host Wine's own dpwsockx cannot host a session
(`FAIL session create`), so it is no reference. Every peer is a separate
process, as on the guests, inside one `unshare -rn` user/network namespace
(loopback plus a dummy link; the enumeration broadcast loops back locally and
never leaves the machine). Linux has no AF_IPX (`socket(AF_IPX)`: errno 97), so
only TCP/IP runs on the host; above the provider the IPX session uses the same
dplayx code.

| dplayx.dll | Fixture | Result |
| --- | --- | --- |
| image `74f7823a` | GUID_NULL fix only | host: `host ready`, `FAIL DirectPlay chat timeout`; joiner: `FAIL session join` (host log `DP_MSG_ExpectReply Send failed: DPERR_INVALIDPLAYER`, joiner `Wait failed 0x102`) |
| first candidate (0050 without the SetSessionDesc check) | GUID_NULL fix only | host PASS; joiner `FAIL guaranteed reply` (departure race, cause 3) |
| first candidate | final `5fac22bd` | 2 peers: both PASS, exit 0; 3 peers: all PASS, exit 0 |
| first candidate | final, 2nd joiner 4 s later, `+dplay` trace | host received AddForwardRequest (19) ×2 and AddForwardAck (47) ×1; joiner 1 received AddForward (46) and SuperEnumPlayersReply (41); joiner 2 SuperEnumPlayersReply; all PASS |
| final canonical `695ce5de` | final `5fac22bd` | `test_com_session`: 2 tests OK (2 and 3 peers) |

The canonical-base build (`wine_upper.build(..., modules=('dplayx', 'dplay',
'dpwsockx'), base=0x749d0000)`) twice gives byte-identical `dplayx.dll`
`695ce5de3ce84c4063c0d37ab4597117c81ae437b68940a6c72ee03d2f73a11e`
(base 0x749d0000, SizeOfImage 0x33000, same import table as `74f7823a`) and
reproduces the recorded `dplay.dll` `ac6e6ce0…` and `dpwsockx.dll`
`fbced0de…`. The larger SizeOfImage still ends in the same 64 KiB slot, so no
later upper DLL moves: only `dplayx.dll` changes bytes.

Wine 10.0's own conformance program `dplayx_test.exe` (built from the
patched source with tests enabled) ran under the same host Wine setup against
the image's dplayx and the final one, the DLL under test also placed in the
prefix's `syswow64` for CoCreateInstance. Non-interactive, three runs each:
546/549/548 failures (image) versus 463/484/494 (final); every line failing
only with one DLL is a raw-`recv()` check of the test's emulated Windows peer
(the provider writes the SP header and the body separately, the test reads
each message with one `recv()`), and those vary run to run for both DLLs.
Interactive (`WINETEST_INTERACTIVE=1`, two IDirectPlay objects in one process,
one hosting): with the image's DLL `dplayx.c:2350`, `Open(DPOPEN_JOIN)` of the
in-process host's session, fails with `DPERR_TIMEOUT`; with the final DLL it
passes. Both crashed in Wine 10.0's `SetSessionDesc(NULL)`; patch 0050 returns
`DPERR_INVALIDPARAMS` there (the Windows result in that test), and the run
then stops at another pre-existing NULL crash, `SetPlayerData(id, NULL, size)`
in test_PlayerData (not fixed). The checks reached in between record
pre-existing host gaps: session-description propagation, host-local
CreatePlayer rules (one server player, NEWPLAYERSDISABLED, client/server) and
GetPlayerCaps flags.

`tests/host/win32/directplay/test_com_session.py` automates the two TCP
sessions. It uses `build/win32/upper` when that build carries the current
DirectPlay patches (else it skips), or a candidate set named by
`CIUKI_DPLAY_UPPER`; it skips without host wine or user namespaces.

## For the lead

1. Re-record the upper set with patch 0050 (the fx-winerecord procedure):
   `make upper` refuses until `config/wine-upper.json` is re-recorded;
   test_wine_upper's two record tests fail until then ("patch order differs
   from the recipe"). Only `dplayx.dll` loses its H0/H1 evidence row; rerun
   H0/H1 for it, `record-evidence`, `render`.
2. `nice -n 19 python3 tests/win32/lan/build.py` (fixture `lan2-directplay.exe`
   `5fac22bd…`; `lan2-ipx.exe` unchanged `1736813c…`), canonical build, then
   `python3 scripts/win32/upper_dlls.py verify-directplay-image build/f0/ciukios.img`.
3. Host: `nice -n 19 python3 -B -m unittest tests.host.win32.directplay.test_com_session -v`
   and `tests.host.test_lan_live` (not run here: a lead acc-t23 QEMU suite held
   the runner during this work).
4. Guests: `python3 scripts/test/run.py lan-t23 --case lan-directplay-tcp --case lan-directplay-ipx --image build/f0/ciukios.img`,
   then `CIUKI_RUNNER_SLOTS=3 python3 scripts/test/run.py lan-t23 --case lan-directplay-tcp-three --image build/f0/ciukios.img`;
   regression: `lan-ipx`, `lan-ipx-swapped`, `lan-ipx-auto-raw`, and
   `python3 scripts/test/run.py dplay-lobby --case dplay-lobby-channel --image build/f0/ciukios.img`
   (same DLL).

## Round 2: peer departure (patch 0051)

Lead decisions of 2026-11-24 01:15 (directive section "Lead decisions on
round 1"): DPSP_MSG_DELETEPLAYER sent and received, a peer whose connection
drops removed by the host, per-member group sends, the fixture's chat+ack and
8 s linger kept as the qualification contract. Design and sources:
[DirectPlay design](../design/directplay.md), "fx-dplaylan round 2". Upstream
Wine after 10.0 has no departure code (gitlab.winehq.org dplayx/dpwsockx
commits and merge requests since 2025-01-01, checked 2026-11-24).

`lan2-departure.exe` (`tests/win32/lan/departure.c`, host tests only, not in
the default fixture build or the image) runs as host, leaver and stayer:
the host puts its player and the first remote player (the leaver) in the
group "team" and checks that `DestroyPlayer` on that remote player returns
`DPERR_ACCESSDENIED`; the stayer joins last and learns the group from the
join's SUPERENUMPLAYERSREPLY; once the stayer's player exists the leaver
leaves by `Close`, `DestroyPlayer` (its machine stays) or
`TerminateProcess` (killed). Host and stayer must then see one
DPSYS_DELETEPLAYERFROMGROUP for the leaver, then one
DPSYS_DESTROYPLAYERORGROUP (remote flags, parent 0, name `leaver`), and keep
receiving each other's guaranteed chat with every `Send` to DPID_ALLPLAYERS
succeeding. In the fixture cases the unchanged `lan2-directplay.exe`
(`5fac22bd…`) runs the 3-player case while a fourth, silent peer joins and
leaves (`Close`, or SIGKILL of its Windows process) during the chat phase.

All runs: host Wine 11.20 with the candidate `dplayx.dll`/`dpwsockx.dll`
as native overrides, one process per peer in one `unshare -rn` namespace,
as in round 1. Under host Wine `wine X.exe` runs X in a separate process
(`start.exe /exec`), so the harness kills the Windows process itself
(`pkill -KILL -f '\\X.exe …'`).

| dplayx / dpwsockx | Case | Result |
| --- | --- | --- |
| round 1 `695ce5de` / `fbced0de` (control) | departure Close / DestroyPlayer / killed | host `FAIL remote player destroy not denied` (Wine 10.0 deletes a remote player locally) |
| round 1 (control) | departure Close without the group and access check | host `FAIL guaranteed send` after the leaver left; no DESTROYPLAYERORGROUP |
| round 1 (control) | fixture 3 players + peer closing | host `FAIL guaranteed reply` |
| round 1 (control) | fixture 3 players + peer killed | host `FAIL guaranteed send` |
| final `b0b242d1` / `b4a78b3c` | departure Close / DestroyPlayer / killed | all PASS: host and stayer get DELETEPLAYERFROMGROUP (team, leaver) then DESTROYPLAYERORGROUP (leaver, flags 0), keep chatting; killed leaver detected by the host and forwarded to the stayer |
| final | fixture 3 players + peer closing / + peer killed | all three fixture peers PASS (`5fac22bd…` unchanged) |
| final | fixture 2 and 3 players (round 1 cases) | PASS |

The final pair, built twice with the canonical bases
(`wine_upper.build(..., modules=('dplayx', 'dplay', 'dpwsockx'),
base=0x749d0000)`), is byte-identical: `dplayx.dll`
`b0b242d14982d1894a78f33677e1e3cd9c0b7b79070a3460dc7a54729e31d624`,
`dpwsockx.dll`
`b4a78b3cafd19bd70207da66abfaef93822c736495986ec1594202f9268262b1`,
`dplay.dll` unchanged `ac6e6ce0…`. SizeOfImage is unchanged for all three
(0x33000, 0x6000, 0xe000), so no later upper DLL moves. The deterministic
provider test (`provider_test.c`, fake Winsock, ASan/UBSan) now also checks
that a group send skips an unreachable member and fails only when no member
is reached, that a single-player send still reports the refusal, that only
the host reports a machine whose stream ended and whose address refuses
connections (as DPSP_MSG_DELETEPLAYER of its system player, once), that a
machine still accepting connections is kept, and that deleting a remote
system player closes its cached stream.

## For the lead (round 2, replaces the round 1 list)

1. Re-record the upper set once with patches 0050 and 0051 (fx-winerecord
   procedure). Expected: `dplayx.dll` `b0b242d1…` and `dpwsockx.dll`
   `b4a78b3c…` (both lose their H0/H1 rows; rerun H0/H1 for both,
   `record-evidence`, `render`), every other upper PE byte-identical.
2. `nice -n 19 python3 tests/win32/lan/build.py` (fixtures unchanged:
   `lan2-directplay.exe` `5fac22bd…`, `lan2-ipx.exe` `1736813c…`), canonical
   build, `python3 scripts/win32/upper_dlls.py verify-directplay-image
   build/f0/ciukios.img`.
3. Host: `nice -n 19 python3 -B -m unittest
   tests.host.win32.directplay.test_com_session -v` (7 tests, must run, not
   skip, on the re-recorded cache) and `tests.host.test_lan_live`.
4. Guests: `lan-directplay-tcp`, `lan-directplay-ipx`,
   `CIUKI_RUNNER_SLOTS=3 ... --case lan-directplay-tcp-three`, regression
   `lan-ipx`, `lan-ipx-swapped`, `lan-ipx-auto-raw` and
   `dplay-lobby --case dplay-lobby-channel` (exact commands in the report).
