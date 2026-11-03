# fx-beta-dplay qualification handoff

Directive: [fx-beta-dplay](../directives/fx-beta-dplay.md). Implementation and
primary-source decisions: [DirectPlay design](../design/directplay.md).
The implementer's command/results table is in
`build/codex/fx-beta-dplay-report.md`.

The lobby message channel is implemented in patch 0018. The exact-hash
DirectPlay PEs remain **unqualified** because this sandbox kills the confined
H1 adapter at startup, before any PE runs. No canonical image was built and no guest was run by the implementer. An H0 bind, a native callback harness, and a
CiukiOS-to-CiukiOS LAN pair each have distinct evidence boundaries.

## Host and deployment gates for the lead

Run the existing host gates on a host where the H1 adapter's confinement and
LeakSanitizer work. Keep leak detection enabled:

```sh
nice -n 19 python3 -B -m unittest tests.host.win32.directplay.test_directplay tests.host.win32.directplay.test_deployment tests.host.win32.directplay.test_lobby_fixture tests.host.win32.directplay.test_wire -v
nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_wine_upper -v
nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_upper_dlls tests.host.win32.wine.test_cached_upper -v
nice -n 19 python3 -B -m unittest tests.host.test_lan_live -v
```

Review the exact PE/core/adapter hashes in the H0/H1 results. Only after H1
passes may the lead promote the trio out of `PENDING_QUALIFICATION`, run
`wine_upper.py record-evidence build/win32/upper`, and regenerate the qualified
upper guest exercise/table and its F5 suite counts for the expanded set.
The other pending DLLs keep their own qualification gates. The old H1 rows
for the five changed hashes were removed, not relabelled as new evidence;
the sixteen byte-identical qualified DLLs retain their historical H1 records.

After the lead's canonical build, perform actual image readback:

```sh
nice -n 19 python3 scripts/win32/upper_dlls.py verify-directplay-image build/f0/ciukios.img
```

This read-only check requires exact-hash qualified records for dplay.dll,
dplayx.dll and dpwsockx.dll, verifies both builtin manifests, rejects census
placeholders and hashes the three files read from the FAT32 image. It does
not copy, rebuild, mount or mutate the image. A rejection while the trio is
pending is expected and must not be bypassed.

## Authored guest checks

`lobby-channel.exe` is built by `scripts/win32/lobby_fixture.py` and included
by the canonical builtin fixture producer. It initializes the legacy dplay
forwarder and dpwsockx provider, then exercises dplayx's real COM Lobby A/W
interfaces, registration/RunApplication, copied connection handoff, 4096-byte
bidirectional messages, size queries, short buffers, event reset/rearm and
termination notification. The child and parent must both report PASS and
exit normally with zero status. No original game or commercial client is
required.

Exact runner commands for the lead, after the host/deployment gates:

```sh
python3 scripts/test/run.py dplay-lobby --case dplay-lobby-channel --image build/f0/ciukios.img
nice -n 19 python3 tests/win32/lan/build.py
python3 scripts/test/run.py lan-t23 --case lan-directplay-tcp --case lan-directplay-ipx --image build/f0/ciukios.img
```

The runner applies the existing resource caps and owns overlays. The LAN
suite uses the previously approved live-LAN concurrency exception described
in [the LAN plan](f6-27-lan-round2.md); run no other suite or build alongside
it. Record image and PE hashes, serial logs and process exits. The lobby
case is a real child-process gate, separate from wire interoperability.

## Missing independent Windows IPX evidence

No licensed Windows reference provider/capture was available to this
implementer. Original SDK provider-ABI checking and Windows IPX discovery,
join, guaranteed chat, malformed/fragmented exchange and teardown remain
open. No guessed packet was added as a Windows fixture and patch 0014's
CiukiOS framing/SPX assumptions were not relabelled as Microsoft behaviour.
The existing MS-DPDX replay remains a DirectPlay 8 diagnostic-format control.

Build the redistributable authored LAN probe with the command above and
use that exact PE on the licensed Windows 98/DirectX reference peer. Record
Windows/DirectX versions and hashes of its dplay.dll, dplayx.dll and provider
DLL. Keep proprietary binaries and raw reference captures outside tracked
files. Use an isolated Ethernet segment and a bounded full-frame capture;
exercise `lan2-directplay.exe host ipx` and `join ipx` in both role directions
with a live CiukiOS peer. TCP/IP and raw AF_IPX are independent controls.

Compare the actual reference enumeration socket, address records, provider
header, reliable-message framing/retransmission/fragmentation and close
sequence. Derive sanitised packet fixtures only from those observed bytes,
with capture/provider provenance and hashes, then drive the actual patched
provider with differential valid, truncated, malformed and fragmented cases.
A discovery failure is evidence of a mismatch to investigate, not permission
to substitute DirectPlay 8 or assume SPX. Correct and retest observed
mismatches before claiming mixed Windows/CiukiOS IPX interoperability.
Physical Ethernet confirmation follows the successful automated gates.
