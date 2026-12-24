# fx-winerec: Wine upper set re-recorded with the DirectPlay patches 0050-0053

Directive `docs/directives/fx-winerec.md`. Base `wt/winerec` at `bef68e2c2` (integration
`90bac621b` + `wt/dplaylan` rounds 1-3), host work only, 2026-11-24. Procedure as
`docs/validation/fx-winerecord.md`: two upper builds compared byte for byte, `audit`, `record`,
`cached-build --keep-intermediates`, H0 binding, H1 DllMain, `conformance-build` and the upstream
conformance units, `record-evidence`, `render`, `check`, then the Wine, DirectPlay and LAN suites.
The SDK and the Win32 core are the integration tree's (`~/Desktop/CiukiOS-wt-beta-img53L`,
`build/tools/ciuki-sdk` and `build/apps/win32`, built for `90bac621b`), copied into this worktree's
`build/`; no `sdk/` or core source differs between `90bac621b` and this branch.

## 1. What changed in the recipe

`wine_upper.PATCHES` gains the four fx-dplaylan patches (`third_party/wine/PATCHES.md`,
`docs/validation/fx-dplaylan.md`), applied after 0049:

| Patch | SHA-256 |
| --- | --- |
| `0050-directplay-host-join.patch` (name server answers a join) | `c093dcdb8f32a2080c84aad67d47f74460490e24ea46be6fd3101687e8a0d951` |
| `0051-directplay-delete-player.patch` (DPSP_MSG_DELETEPLAYER, per-member group sends) | `1bdff1651173aaa9287cf4b17378bd50e969507f9f4c9f15ef53bf1bc766b982` |
| `0052-directplay-group-messages.patch` (group traffic after the join) | `d758c90d41de8f66672466e4270a38936b7e7daa5f1b2a681e448567eb6a5659` |
| `0053-directplay-session-control.patch` (KEEPALIVE Ping Timer, host migration, SESSIONLOST) | `531c03e2cf95fbece66594caeac45a2c806f8ee65b5bb5d56baf43b77ce8897b` |

Modules, flags, bases region, strip, map option and the other 31 patches are unchanged.

## 2. Builds and hashes

`wine_upper.py build build/win32/upper` and `build build/codex/upper-run2` (1 min 57 s and
1 min 56 s) give byte-identical outputs: 32 DLLs, 2 programs, 2 type libraries and 34 link maps
(70 files, equal `sha256sum`), and equal `build.json` `dlls`/`programs`/`typelibs`. Against the
previous record only the two PEs the directive expects change:

| PE | Previous SHA-256 | New SHA-256 | File bytes / SizeOfImage | Base |
| --- | --- | --- | --- | --- |
| dplayx.dll | `74f7823ad8812309a8fc2f5698d2fd3d62ed1680f8756a7b02ba532d573644bd` | `e2497e08034e33baa5fddfacf9f4ad7fa180d7c508768aa6dad80213af896976` | 204,800 → 225,280 (`0x32000` → `0x37000`) | `0x749d0000` |
| dpwsockx.dll | `fbced0de59bf76fe931361984aa3c894f1c345d56d9e8926be0710e08442e05b` | `1acc4a10479642a05f1a6bd5a66d9f36f711e475f16558b70288a65ecf82ecf2` | 57,344 / `0xe000` (unchanged) | `0x74a20000` |

Slot rounding: `wine_upper.build` places each module at the previous base plus its SizeOfImage
rounded up to 64 KiB (`base = (base + pe.size + 0xffff) & ~0xffff`). dplayx now ends at
`0x74a07000`, which rounds to `0x74a10000`, dplay.dll's recorded base; dpwsockx ends at
`0x74a2e000` → `0x74a30000`, oledlg.dll's base. No later DLL moves; dplayx has `0x9000`
(36,864 bytes) left in its slot before dplay would move. SizeOfImage is "the size (in bytes)
of the image, including all headers, as the image is loaded in memory. It must be a multiple
of SectionAlignment" (Microsoft Learn, PE Format, optional header Windows-specific fields,
<https://learn.microsoft.com/en-us/windows/win32/debug/pe-format>); the 64 KiB step is the
Windows allocation granularity at which a mapping can start (Microsoft Learn, SYSTEM_INFO
`dwAllocationGranularity`, <https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/ns-sysinfoapi-system_info>).

The other 30 DLLs, `rpcss.exe`, `msiexec.exe`, `stdole2.tlb` and `stdole32.tlb` keep their
recorded hashes, sizes and bases (dplay.dll `ac6e6ce0d49511de…` included).

### Import audit

`wine_upper.py audit build/win32/upper build/apps/win32`: dplayx.dll and dpwsockx.dll have the
same import tables as the recorded PEs (87 and 63 imported names; compared name by name with the
integration tree's recorded PEs), every import and forwarder resolved (`missing` empty, no
forwarder error). The 1,692 decision rows, the per-DLL import counts, the W21 bindings,
`core_pe_sha256` and the baseline are equal to the previous record, so no decision row is added.

### Other record fields

- `fit`: 12,079,104 → 12,099,584 file bytes, SizeOfImage 12,222,464 → 12,242,944, shared seed
  pages 2,949 → 2,954, startup committed pages (model) 3,055 → 3,060: dplayx's five pages.
  Within the 14 MiB installer budget (14,680,064 bytes).
- `msvcrt`: only `newlib.sdk_libc_sha256` moves, `40bf2882…` → `7193728138c9aab98d98f75465aab039319b3f83c357efba744bd5013242f4a3`,
  the `libc.a` of the integration tree's SDK as rebuilt for `90bac621b` (2026-11-24 02:47);
  coverage (83/100), the missing list and the linked sizes are unchanged. The previous value was
  the SDK of the fx-winerecord worktree; `make upper`'s `cached-build` refreshes core hashes only,
  not this field.
- `record-evidence` qualifies the same 30 PEs as before; `imm32.dll` and `wininet.dll` stay in
  `PENDING_QUALIFICATION`. The record's `status` text and `pending_qualification` are unchanged.
- `wine_upper.py check`: `PASS reused Wine upper DLL record (audited against the built core; 0
  core-DLL hashes refreshed)`. Record SHA-256 `044fe972ee834b41a855e26b3ab5f11e53b66fd0676dcc496799f9daefa95236`.

## 3. Evidence

H0 (`test_production_loader_h0_binding_of_each_reused_dll`): all 31 reused PEs bound; every row
equals the previous record's row, the changed PEs included (dplayx 10/10 and dpwsockx 4/4
DllMains observed at attach and detach).

H1 (`test_h1_dllmain_attach_detach_of_each_reused_dll`, seccomp on): all 31 `loaded`, every attach
TRUE, attach and detach sets equal, `mappings=0 shared_objects=0`. The changed PEs attach the same
DLLs as before: dplayx winmm, user32, gdi32, msvcrt, rpcrt4, combase, coml2, ole32, dplayx (its own
detach answers 0, as in the previous record); dpwsockx user32, msvcrt, dpwsockx. Their outcome,
exit and attach/detach lists are equal to the previous rows; only the `resources` counters move,
as for every other row (below). Adapter ntdll `ae5da55d…` → `4c493f05fc7568807feb5c45ae5caf1583ea03a767c8897961548d667e6e5b28`.

The record keeps the complete current run (the fx-winerecord rule). Its rows differ from the
previous evidence in ways that are the same for byte-identical and changed PEs, so they come from
the 19 core PEs whose hashes moved since the last evidence (advapi32, gdi32, kernel32, ntdll,
user32, winmm and 13 others) and the adapter ntdll, not from 0050-0053:

- 29 rows: three fewer ENOSYS answers to operation `0x109` (`kernel_records` and `kernel_enosys`
  −3); the dplay.dll and msimsg.dll rows are unchanged entirely;
- processes now attach `user32.dll` first. Ten PEs whose closure did not hold USER32
  (advcrypt, bcrypt, cabinet, coml2, mspatcha, msvcrt, odbccp32, rpcrt4, rsaenh, shcore) gain one
  attach and one detach (`user32.dll`, TRUE), and in five rows that already held it (comdlg32,
  setupapi, shell32, shlwapi, wininet) USER32 moves to the front of the attach list. No core PE imports USER32 statically (`llvm-objdump -p`:
  kernel32 imports ntdll only, advapi32 ntdll and kernel32), so a core DLL loads it dynamically
  at process start; the exact call site was not traced in this lane (the adapter and
  `upper_h1.c`'s loading path have no change that loads USER32).

Upstream conformance units (`conformance-build build/win32/upper`, 57 s; then
`test_h1_upstream_conformance_units`, 847 s): all 44 units ran with the previous record's
outcomes (21 completed, 4 completed-then-faulted, 11 crashed, 7 timeouts, 1 exited) and the same
executed/failure/todo/skipped counts in every row. Only the `kernel_enosys` diagnostic counters
move: more answers to operation `0x2` (`W32_COUNTER`) in every unit, and one `0x200` answer in the
units whose previous row lacked it. No upstream DirectPlay unit is part of the set: Wine 10.0's
`dplayx_test.exe` stops at the pre-existing `test_PlayerData` crash (fx-dplaylan); DirectPlay
behaviour is covered by `tests/host/win32/directplay` (section 4).

## 4. Results (host, this worktree, each module alone, `nice -n 19`)

Environment: `PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=tests/host CIUKI_PRIVATE_PAYLOADS=<main>/legacy/local/payloads`,
`nice -n 19 python3 -B -m unittest -v <module>`, on the re-recorded cache `build/win32/upper`.

| Module | Result |
| --- | --- |
| `wine.test_wine_upper` | 26 OK, no skip (868 s: record, H0, H1, 44 conformance units, fixture dry run) |
| `wine.test_upper_dlls` 9, `test_cached_upper` 16, `test_fd31_tree` 3, `test_crypt_modules` 9 | all OK, no skip |
| `directplay.test_directplay` | 3 OK |
| `directplay.test_com_session` | 15 run, 14 OK and 1 failure in the suite run (638 s); the failing case `test_host_close_ends_session` passed 3 of 3 isolated reruns (see below) |
| `tests.host.test_lan_live` 14, `tests.host.test_win32_play` 19 | all OK |
| `installers.test_host_services` 32, `installers.test_flow_fixtures` 21 | all OK |

`test_host_close_ends_session` (host without DPSESSION_MIGRATEHOST closes; both other peers
expect DPSYS_DESTROYPLAYERORGROUP for the host's player, then DPSYS_SESSIONLOST): in the suite run
`stayer2` printed `FAIL guaranteed send` before it received either message (`stayer1` passed).
0053 sets `sessionLost` when DPSYS_SESSIONLOST is queued (`DP_LoseSession`) and from then on
`Send` answers DPERR_CONNECTIONLOST; the probe (`tests/win32/lan/departure.c`) accepts a failed
send only once it has dequeued that message (`lostAt`), so a guaranteed send (every 500 ms) that
falls between queueing and `Receive` fails the probe. That is a race in the probe's expectation,
not a difference of the recorded PEs: the trio is the one fx-dplaylan validated, and only this
host case runs `--expect-lost` (no `lan-t23` guest recipe does). Three isolated reruns of the case:
exit 0 each, both stayers `sys destroy … name=host`, `sys sessionlost`, `PASS … session lost,
sends refused`.

Update 2026-12-24: the race came back in the integrated-tree sweep (stayer1 this time, and stayer2
in an isolated run without load, `hr=88770168`, DPERR_CONNECTIONLOST). The probe now accepts a
send refused with DPERR_CONNECTIONLOST under `--expect-lost` once the player count was reached,
and fails only if its queue is empty and DPSYS_SESSIONLOST has not come within 10 s of that send;
any other failed send prints its HRESULT.

`scripts/win32/upper_dlls.py` without an image: `build-builtins` (dsetup.dll `b675b210…`,
dsetup32.dll `6dd8358d…`) and `source-audit build/apps/win32` exit 0. `audit` exits 1 by design
on a folder holding only the core (its imports and forwarders into the reused msvcrt, advcrypt
and shell32 are unresolved there); on a staged folder (core PEs, `.drv` and reused upper PEs as
the image stages them, IMM32 the authored one) the only unresolved entries are shlwapi.dll's two
`userenv.ExpandEnvironmentStringsForUser{A,W}` forwarders, which are recorded decision rows
(`absent-forwarder-dll`, `w21-unresolved-forwarder`) on an unchanged PE; dplayx, dpwsockx and
dplay resolve completely.

## 5. Image-side check (lead, after the canonical build)

`python3 scripts/win32/upper_dlls.py verify-directplay-image build/f0/ciukios.img` reads the three
staged DirectPlay PEs back from the image and compares them with this record (dplayx `e2497e08…`,
dpwsockx `1acc4a10…`, dplay `ac6e6ce0…`).
