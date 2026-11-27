# fx-beta-dplay qualification handoff

Directive: [fx-beta-dplay](../directives/fx-beta-dplay.md). Implementation and
primary-source decisions: [DirectPlay design](../design/directplay.md).
The implementer's command/results table is in
`build/codex/fx-beta-dplay-report.md`.

The lobby message channel is implemented in patch 0018. The implementer's
sandbox killed the confined H1 adapter at startup, before any PE ran; the
lead's host then qualified those exact hashes (see "Lead H1 qualification"
below). **fx-dplay2 supersedes that deployment status:** the lifecycle fix
changes dplayx.dll and parks the trio in `PENDING_QUALIFICATION` pending the
lead's repeat H1. The sixteen other qualifications retain their original
evidence. The fixture/suite currently count sixteen; the trio's census
exercises remain ready and promotion must restore the nineteen-DLL counts.
The follow-up report is `build/codex/fx-dplay2-report.md`.
**fx-dplay3 further supersedes the lobby hash:** patch 0018 now hands a
contended child FreeLibrary to the parent worker, retries timed-out worker
notifications, and repairs receive events during third-process rollback.
The follow-up report and exact verification commands are in
`build/codex/fx-dplay3-report.md`. **The lead's exact-hash H1 run of
2026-11-04 (see "Lead H1 requalification" below) promoted the rebuilt trio
again; nineteen DLLs are qualified and the fixture/suite counts are restored.**
The sixteen other qualifications and all unrelated historical evidence are
unchanged.
No canonical image was built and no guest was run by the implementer. An H0 bind, a native callback harness, and a
CiukiOS-to-CiukiOS LAN pair each have distinct evidence boundaries.

## fx-dplay3 regression evidence

Two final builds have identical complete records for all 22 PEs. The rebuilt
`dplayx.dll` SHA-256 is
`6e9d8ef1d139fff4fe84b993fa10529c686f6778bf9e3d0b0e729ff2d6f51746`;
the other 21 PE hashes, sizes, bases, import decisions and fit figures are
unchanged. H0 binds the current trio, the static import/forwarder closure
passes, and T1 refuses each actual pending PE.

The host channel harness executes the actual patched worker and A/W channel
methods. It verifies eventual termination and complete ownership retirement
after a live child's contended normal unload, terminal delivery after two real
guard timeouts without another parent channel call, and both receive events
rearmed by a third process after interruption immediately after final-message
event reset. PID and numeric event-handle reuse are a negative control.
Every functional/ownership CHECK is reached; child and parent sanitizer exit
checks remain enabled and failures propagate.

The DirectPlay suite is **not green** here: 6 of 9 tests pass and all three
sanitized C harnesses fail at LeakSanitizer exit because this sandbox forbids
its process inspection. Wine upper has 18 passes, two analogous sanitizer
failures, and four skips (three i386 startup SIGSYS gates and absent upstream
conformance programs). The pipeline suite has 24 passes and one i386 SIGSYS
skip; LAN and kernel/probe host suites each pass all 14 tests. No ASan access
error or UBSan diagnostic precedes the sandbox failures. These results do not
replace the lead's sanitizer and exact-hash H1 reruns.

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

## Lead H1 requalification (2026-11-04, fx-dplay3)

Run on the lead's host, worktree `wt/fx-dplay3` at `1d3d4800c`, with the
default LeakSanitizer of the ASAN harnesses and `nice -n 10`; i386 PE
execution available (no SIGSYS). `tests.host.test_lan_live` ran too.

| Gate | Before promotion | After promotion |
| --- | --- | --- |
| directplay `test_directplay`, `test_deployment`, `test_lobby_fixture`, `test_wire` | 9 tests OK, every CHECK/PASS line reached | 9 tests OK |
| wine `test_wine_upper` | 24 tests OK, 1 skip (conformance programs not built) | 24 tests OK, 1 skip (same) |
| wine `test_upper_dlls`, `test_cached_upper`, `tests.host.test_lan_live`, `test_kernel_core`, `test_probe_registry` | 53 tests OK | 53 tests OK |
| `scripts/win32/wine_upper.py check` | PASS | PASS |

H1 (`build/win32/upper/h1-load.json`, adapter ntdll `e1fe7229…` and core
hashes unchanged from 2026-11-03): all 21 reused candidates `loaded`, every
attach TRUE, attach and detach sets equal, no mapping or shared object left.
The trio at its fx-dplay3 hashes:

| PE | SHA-256 | H1 attach (TRUE) | Detach |
| --- | --- | --- | --- |
| dplay.dll | `c68e48608b85b6b842814e02ea0d52a222e8c5eed142c92799366e2e78a62bad` | dplay | 1 |
| dplayx.dll | `6e9d8ef1d139fff4fe84b993fa10529c686f6778bf9e3d0b0e729ff2d6f51746` | winmm, user32, gdi32, msvcrt, rpcrt4, combase, coml2, ole32, dplayx | 9 |
| dpwsockx.dll | `0883cf48a85464f0da41fdec3c9e9639619c4910a5893f60feb07f8e34ebe7d9` | user32, msvcrt, dpwsockx | 3 |

Promotion: the trio left `PENDING_QUALIFICATION` (OLEDLG and WININET keep
it), `record-evidence build/win32/upper` rewrote the record (only the three
trio rows changed; the sixteen other H0/H1 rows are byte-identical) and the
dependency-audit table, and the five `f5-core` upper-DLL counts went back
from 16 to 19. The guest fixture/table is generated from the record at
image-build time (`scripts/win32/builtins.py`, `upper_fixture.staged_table`).
Image readback and the guest/LAN runner cases listed below remain to run on
the next canonical image.

## Lead H1 qualification (2026-11-03)

Run on the lead's host, worktree `wt/fx-beta-dplay` at `f1dac1e52`, with
`ASAN_OPTIONS=detect_leaks=1` and `nice -n 19`. `tests.host.test_lan_live`
was not run (it takes the runner lock while a calibration QEMU was active).

| Gate | Before promotion | After promotion |
| --- | --- | --- |
| directplay `test_directplay`, `test_deployment`, `test_lobby_fixture`, `test_wire` | 9 tests OK | 9 tests OK |
| wine `test_wine_upper` | 24 tests OK, 1 skip (conformance programs not built) | 24 tests OK, 1 skip (same) |
| wine `test_upper_dlls`, `test_cached_upper` | 25 tests OK | 25 tests OK |
| `tests.host.win32.test_kernel_core`, `test_probe_registry` | - | 14 tests OK |
| `scripts/test/acceptance.py validate f5-core` / `dplay-lobby` | - | 21 / 1 cases valid |

H1 (`build/win32/upper/h1-load.json`, adapter ntdll
`e1fe72296a1a0dce0a2f74a227dee634835a2450e2f16749aaae39a9d7ddfa0c`, core
KERNEL32 `77b25f4f…`, NTDLL `5dbde4c2…`): all 21 reused candidates
`loaded`, every attach TRUE, attach and detach sets equal, no mapping or
shared object left. The trio:

| PE | SHA-256 | H1 attach (TRUE) | Detach |
| --- | --- | --- | --- |
| dplay.dll | `c68e48608b85b6b842814e02ea0d52a222e8c5eed142c92799366e2e78a62bad` | dplay | 1 |
| dplayx.dll | `a0770312e04b3bee66f319c19fb36168e9f035c88570ace84d7fe5d71b305138` | winmm, user32, gdi32, msvcrt, rpcrt4, combase, coml2, ole32, dplayx | 9 (DPLAYX returns FALSE, as upstream) |
| dpwsockx.dll | `0883cf48a85464f0da41fdec3c9e9639619c4910a5893f60feb07f8e34ebe7d9` | user32, msvcrt, dpwsockx | 3 |

H0 binds all three at the same hashes. Promotion: the trio left
`PENDING_QUALIFICATION` (OLEDLG and WININET keep it), `record-evidence`
now also writes the reviewed pending list into the record (before, a policy
change failed `validate`), the qualified set is 19, the w32-upper-dlls
fixture has census entries for the trio and `tests/suites/f5-core.json`
expects 19 DLLs. The H1 fixture dry-run passes the case predicates with
`dlls=19 loaded=19 entries=19 freed=19 exit=0 clean=1`. Staging the record
into a scratch copy of the current core store gives 63 builtins, 19 reused,
`dplayx.dll` replacing the census placeholder `5ba9965d…`, and passes T1.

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
