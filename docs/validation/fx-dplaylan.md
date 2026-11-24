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
