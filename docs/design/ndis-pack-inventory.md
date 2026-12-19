# Local NIC package inventory (fx-ndis)

Read-only inventory of the owner's Ultimate Windows Driver Pack. No driver
payload is copied into the repository or executed. Reproduce with
`scripts/pe_import_census.py <local-pack> --output build/codex/ndis-census.json`.
The scan found 909 INFs, 844 SYS paths and 14 VxD paths, with no parsing errors;
124 compressed files were catalogued without extraction. The broad Net NT5
candidate cohort has 77 content-distinct images, 76 importing miniport
registration. That cohort includes excluded wireless and bus helpers.

The table below groups the uncompressed wired PCI model/install associations
whose vendor/device is outside the current native ledger. It contains 144
identities, including later parts; an INF association is an opportunity, not a
claim of initialization, supported NDIS version, pre-2005 silicon, or working
hardware. Native source matching remains the final priority check, including
revision and subsystem constraints. Duplicate basenames are separate files.
Only local paths and identifiers are recorded, never payloads.

| Family | Binary basenames | INF paths (examples) | IDs outside native rows |
| --- | --- | --- | --- |
| Intel PRO/100 beyond native IDs | `e100b325.sys`, `e100bnt5.sys` | `Driver/D/e100b325.inf`, `UIU/e100b325.inf` | `8086:103c`, `8086:103d`, `8086:103e`, `8086:1050`, `8086:1051`, `8086:1052`, `8086:1053`, `8086:1054`, `8086:1055`, `8086:1056`, `8086:1057`, `8086:1059`, `8086:1064`, `8086:1065`, `8086:1066`, `8086:1067`, `8086:1068`, `8086:1069`, `8086:106a`, `8086:106b`, `8086:1091`, `8086:1092`, `8086:1093`, `8086:1094`, `8086:1095`, `8086:2449`, `8086:2459`, `8086:245d`, `8086:27dc` |
| Intel PRO/1000 beyond native IDs | `e1000325.sys`, `e1000nt5.sys` | `Driver/D/e1000325.inf`, `UIU/A1/e1000325.inf` | `8086:1000`, `8086:1001`, `8086:1004`, `8086:1008`, `8086:1009`, `8086:100c`, `8086:100d`, `8086:1010`, `8086:1011`, `8086:1012`, `8086:1013`, `8086:1018`, `8086:1019`, `8086:101d`, `8086:101e`, `8086:1027`, `8086:1028`, `8086:1075`, `8086:1076`, `8086:1077`, `8086:1079`, `8086:107a`, `8086:107b`, `8086:107c`, `8086:108a`, `8086:1099`, `8086:10b5` |
| 3Com 3CR990 / Typhoon | `el99xn51.sys`, `el99xn5a.sys`, `el99xn5i.sys`, `el99xnd5.sys` | `Driver/D/EL99x_NT.inf`, `UIU/A1/EL99x_NT.inf` | `10b7:9902`, `10b7:9903`, `10b7:9904`, `10b7:9905`, `10b7:9908`, `10b7:9909` |
| Broadcom NetXtreme | `b57xp32.sys`, `b57w2k.sys` | `Driver/D/b57win32.inf`, `UIU/A1/b57win32.inf` | `14e4:1600`, `14e4:1601`, `14e4:1644`, `14e4:1645`, `14e4:1646`, `14e4:1647`, `14e4:1648`, `14e4:1653`, `14e4:1654`, `14e4:1658`, `14e4:1659`, `14e4:165d`, `14e4:165e`, `14e4:1668`, `14e4:1669`, `14e4:166a`, `14e4:166b`, `14e4:166e`, `14e4:1672`, `14e4:1673`, `14e4:1676`, `14e4:1677`, `14e4:1678`, `14e4:1679`, `14e4:167a`, `14e4:167b`, `14e4:167c`, `14e4:167d`, `14e4:167e`, `14e4:167f`, `14e4:1693`, `14e4:1696`, `14e4:169a`, `14e4:169b`, `14e4:169c`, `14e4:169d`, `14e4:16a6`, `14e4:16a7`, `14e4:16a8`, `14e4:16c6`, `14e4:16c7`, `14e4:16dd`, `14e4:16f7`, `14e4:16fd`, `14e4:16ff`, `14e4:170d`, `14e4:170e` |
| SysKonnect / other Marvell Yukon | `yk51x86.sys` | `Driver/D/yk51x86.inf`, `UIU/yk51x86.inf` | `1148:4300`, `1148:9000`, `1148:9e00`, `11ab:4340`, `11ab:4341`, `11ab:4342`, `11ab:4343`, `11ab:4344`, `11ab:4345`, `11ab:4346`, `11ab:4347`, `11ab:4350`, `11ab:4351`, `11ab:4352`, `11ab:4356`, `11ab:4360`, `11ab:4363` |
| 3M VOL-N100VF+TX / Accton | `n100vtn5.sys` | `UIU/NET100VT.INF` | `1113:1216` |
| Intel PRO/10GbE | `ixgb325.sys`, `ixgb3251.sys` | `Driver/D/ixgb325.inf`, `UIU/ixgb325.inf` | `8086:1048`, `8086:1a48`, `8086:1b48` |
| Intel later PCIe (era needs review) | `e1e5032.sys`, `e1e5132.sys` | `Driver/D/e1e5132.inf`, `UIU/e1e5132.inf` | `8086:105e`, `8086:105f`, `8086:1060`, `8086:107d`, `8086:107e`, `8086:107f`, `8086:108b`, `8086:108c`, `8086:1096`, `8086:1098`, `8086:109a`, `8086:10b9` |
| SiS190/191 (era needs review) | `sisgbe2k.sys`, `sisgbexp.sys` | `Driver/D/A1600/SISGBE.INF`, `UIU/SISGBE.INF` | `1039:0190`, `1039:0191` |

The earlier six-family census is no longer the coverage delta: RTL8169, PCnet,
Broadcom 4401 and many other families now have native source drivers. Their
packages cannot take over even when a native device is disabled or quarantined.
The ledger adds partial NDIS opportunity rows for baseline-era Intel IDs,
3Com Typhoon, early NetXtreme, SysKonnect Genesis and Accton. It records no
hardware success. Later Intel PCIe and SiS190/191 are inventory only.

NDIS 3/4/5 distinctions: `Driver/D/W9X90XBC.INF` references compressed
`EL90XBC3.SY_`, `EL90XBC4.SY_`, `EL90XBC5.SY_`; the initial census did not extract these and the
basenames alone could not establish their ABI. Round 8 inspects their decoded
bytes in memory using the installed libmspack SZDD reader: all three are i386
PE32, native subsystem 1, with 54, 59 and 55 named imports respectively. No
driver is invoked or decoded payload retained. The INFs still choose Win9x
install/service semantics; a PE format alone is not proof that a package can
be installed by this NT installer. `UIU/NET100VT.INF` has Win9x
`MajorNdisVersion=04`, `MinorNdisVersion=00` and an `ndis3` upper edge, alongside
an explicit NT/XP service with an `ndis5` upper edge, all referencing
`N100VTN5.sys` (native i386 PE32). Its final registered version still needs to
be checked by the running host. Net-class LE VxDs in this scan are the three
Cisco `vxdX500.vxd` copies, associated with excluded wireless hardware.
The executable host now accepts version-sized NT NDIS 3.0/4.0 and 5.0/5.1
characteristics. Legacy Send/TransferData and attribute services are model-tested;
original registration and lifecycle remain unexecuted. Win9x VxD loading and
NDIS6 are not implemented.

The Round 9 locale continuation changes new NT imports to select a single
Strings section from the machine locale, with that LANGID retained in NDP v4.
Existing v1/v2/v3 inventories remain readable and retain their historical
trusted-reparse policy. Authored host fixtures exercise locale-bound staging
and recovery; this does not qualify an original image, Win9x package or NIC.

Importer dry-runs on representative original packages exposed real limitations.
After accepting the standard physical/UI characteristic 0x84, optional event-log
metadata and CopyFiles NOSKIP/WARN_IF_SKIP flags, `UIU/NET100VT.INF` previews
successfully for `1113:1216`, subsystem `1113:9216`. The continuation also accepts
`Driver/D/b57win32.inf` for `14e4:16a6`, subsystem `10b7:1100`: its documented
numeric `dword` and optional empty NetworkAddress defaults are now handled.
These are parsing and hashing results, not execution. The 3Com, Intel, Marvell
and SiS representatives still hit global registry writes, DelService
operations or the fixed private parameter count. They are refused with their actual
reason; no package is silently rewritten and no helper is run. Exact dry-run
results are in the lane report. Complete support for these original packages
remains work, independent of the removed evidence-profile gate.

Representative dry-runs recorded before global-effect planning (unmodified owner inputs):

| INF | Result |
| --- | --- |
| `Driver/D/EL99x_NT.inf` | Refused: global registry values outside HKR |
| `Driver/D/b57win32.inf` | Preview passes; 84 private values, associated b57w2k service selects b57xp32.sys |
| `Driver/D/e1000325.inf` | Private DelReg accepted; refused at global AddReg after 73 private values; helper dependencies also remain |
| `Driver/D/yk51x86.inf` | Private DelReg accepted; refused at DelService after 88 private values (superseded below: the DelService continuation previews it with 102 private values) |
| `UIU/NET100VT.INF` | Preview passes; 59 private values |
| `Driver/D/A1600/SISGBE.INF` | Refused: more than 96 private values |

Static import comparison of the two previewing images now finds no missing
named imports: 55 for `Driver/D/b57xp32.sys` and 46 for `UIU/N100VTN5.sys`,
with no delay-import table in either. Broadcom's four additional services use
the existing IRQL runtime, the UP CPU topology and bounded counted-string
conversion. Round 8 connects a shared kernel/kernel32 CP1252 table and bounded counted
UTF-16 conversion; malformed or unrepresentable characters refuse explicitly.
Resolved imports do not establish the registered NDIS version, successful
flag patching, resource allocation or traffic; those are checked during start.

Round 4/5 structural diagnostics exposed terminal zero padding, writable INIT
and shared writable/code pages. Round 6 implements the lead's mediated-write
policy, keeps those pages user read-only, and retires discardable INIT only
after MiniportInitialize returns. The next diagnostic found import descriptors,
lookup thunks and hint/name tables inside executable INIT. The shared PE loader
now enumerates their validated data spans before binding; flag preparation
skips only those spans and relocation operands, preserving all other bytes.

Both unmodified originals now pass structural loading: b57xp32 resolves 55
imports, N100VTN5 resolves 46; both prepare a sealed, empty flag-site table.
The diagnostics use model mapping/import-address callbacks and immediately
unload without calling any driver. They establish no real PTE, registered
version, DriverEntry/Initialize, DMA, IRQ, packet or hardware result. Unsupported
store encodings (including x87/SIMD and non-flat segment stores) still stop the
host rather than grant writable code. The same read-only input hashes and
exact commands are recorded in the lane report. Remaining installer/service
and ABI-family limits above continue to apply.

Round 7 adds bounded 16/32-bit SHLD/SHRD mediated stores and signed Ndi
numeric defaults with typed range/step validation. Neither extension changes
the package inventory, registered-version support, 96-value manifest bound or
the original global-registry/DelService/helper refusals above. No new working
family follows from these synthetic host checks.

Use Device Manager > Install driver from pack (or Update Driver), choose the
listed INF on the local media, review its matching ID, provider, version and
files, and install. Eligible installed packages are attempted after import and
at boot. Unsupported packages show the parser's reason. Disable an active NDIS
adapter before replacing its package; the new package is staged and verified
before replacement and takes effect after restart. Driver files lists the
committed inventory. No vendor setup program runs.

Round 8 adds the legacy NdisAllocateMemory/NdisQueryBuffer/NdisMSetAttributes
exports, NdisEqualString/RtlEqualUnicodeString and exported Ethernet lookahead
aliases needed by the decoded 3Com images. Ordinary pool allocation is supported;
contiguous/noncached flags and constrained physical addresses honestly return
failure. Comparison follows the existing CiukiOS kernel simple-uppercase table
within the 4096-byte NT string bound. Direct signed AddReg DWORD fields are
also parsed. These changes do not implement Win9x install semantics, SZDD
installation, LE object/fixup/DDB loading, VMM services or their runtime lifecycle,
and do not qualify a new adapter. Model checks retain containment and the same
network memory ceiling.

The decoded 3Com images now resolve all 54/59/55 named imports in the model
export table, but structural flag preparation still refuses with
`instruction-outside-i686-policy` in `.text` at RVA 3A74/533E/3D8C respectively.
No DriverEntry runs. Zero model allocations remain after rollback. These sweep
positions contain data-looking byte sequences; that observation alone does not
establish a safe data span or a required SSE instruction. The loader does not
skip them based on a filename, version or import success. Win9x package selection,
compressed installation and LE/VMM execution remain separate work.

Round 9 adds durable SYSTEM package-directory publication/removal and recovery
before admission, with reader/writer exclusion. Its host checks include fresh
installation, replacement under the same/different name, removal, corrupt
decision records, file revalidation before rollback cleanup and preservation
of an unlisted occupant. It retains the NDP v1 private schema and the original
INF effect refusals above. No new original-package preview or execution result,
Win9x support, 3Com structural success or working board is claimed.

Round 9 continuation introduces v2 global registry declarations and a bounded
ownership/replay mechanism, retaining v1 readers and SYSTEM publication recovery.
The prepared live broker participant now uses actual hive/ownership commits;
its outer store-journal connection is unfinished, so effect-bearing previews
still refuse at installation/admission. The table above records earlier original-input dry-runs;
no new original-package preview, Win9x/LE start or hardware result is inferred.

The following continuation verifies declarations by reparsing trusted staged INF
snapshots before private broker preparation and preserves representable system
ACP/UTF-16 data. The original-package dry-run table remains historical: no new
owner-payload inventory or preview was run. Outer global transactions, named
destinations/services/helpers, Win9x selection/LE and 3Com decoding still remain.

The live transaction continuation connects the currently parsed global registry
subset through Device Manager and the retained SYSTEM broker/store coordinator,
including bound ownership, exact participant flushes, durable COMMIT and startup
recovery. The earlier dry-run table is unchanged historical evidence; no new
original input was inventoried or executed. Unicode/INF limits, destination
files/services/helpers, Win9x/LE, 3Com decoding and runtime qualification remain.

The registry-identity continuation extends the parsed global subset with ACP
names compared through the live registry's Unicode fold, NONE/EXPAND_SZ/MULTI_SZ
types and bounded MULTI_SZ append. It retains the existing private parameter
and effect bounds. No original package has been re-previewed or executed by
this continuation; the historical refusal table above is unchanged evidence.
Remaining INF flags/capacities, named files/services/helpers, Win9x/LE and the
three original 3Com structural positions still need implementation.

The following continuation implements optional AddReg fields, explicit native
32-bit view flags, four-byte DWORD fields, global KEYONLY's ignored fields,
private clobber/delete/append operations, Unicode simple-uppercase identities,
MULTI_SZ/empty binary configuration and owned MULTI_SZ_DELSTRING. Synthetic
checks cover the unchanged 96-value and 256-byte bounds; they do not make the
measured larger original packages fit. The earlier original-input dry-runs
remain unchanged evidence. Named destinations/services/helpers, private
key-only representation, other INF limits, Win9x/LE, 3Com structural refusals
and original-driver runtime validation still remain.

The next continuation implements standalone private keys and retained-manifest
NT subkey opens/enumeration, preserving empty keys separately from unnamed
values and retaining a key after deleting its last value. The NT reader can
access all 96 private records on demand, including nested metadata, with the
same 16 handles, 32 retained results and 256-byte conversion buffer. The former
32-direct-parameter cache limit is removed; the manifest's measured larger
original-input refusals remain. No original-package preview or execution result
was newly established. Named destinations/services/helpers, other types/flags,
compressed-source installation, Win9x/LE, the three 3Com structural refusals
and original-driver runtime validation remain implementation/validation work.

The omitted-subkey continuation adds global root-value declarations and their
exact ownership/before-images through the existing transaction. HKLM/HKCU root
keys remain unowned and permanent; HKCR's empty subkey uses the Classes alias.
Private v2 NONE/EXPAND_SZ metadata is retained with its real type; an NT NDIS
read returns ordinary failure for these types, without inventing an environment
or rejecting unqueried metadata at bring-up. This removes those particular INF
refusals. No new owner-package preview or runtime run occurred. The historical
dry-run table and all other remaining capacities/effects/loader work above
remain unchanged evidence.

The capacity continuation introduces NDP v3's 192 private records with exact
v1/v2 readers/seals and a 512-byte NT UTF-16 conversion result. A fresh read-only
preview of the same six unmodified representatives now gives:

| INF | Current preview result |
| --- | --- |
| `Driver/D/EL99x_NT.inf` | Refused: unsupported dependency or compressed source, after 86 private records. |
| `Driver/D/b57win32.inf` | Passes, 84 records; b57w2k service selects b57xp32.sys. |
| `Driver/D/e1000325.inf` | Refused: unresolved/malformed AddReg string, after 88 records. |
| `Driver/D/yk51x86.inf` | Refused: text is not lossless in the system ACP, before selection. |
| `UIU/NET100VT.INF` | Passes, 59 records. |
| `Driver/D/A1600/SISGBE.INF` | Passes, 135 records; SiSGbeXP service. |

The SiS default NetworkAddress is all-zero text: preserve its exact metadata
and let the miniport validate the NT service's bounded decoded bytes. The
actual OID MAC check and functional-admission rules are unchanged. The preview
checks only input selection, parsing and file hashes; no payload is installed,
copied into the repository or executed. Static named-import comparison still
finds zero missing imports for Broadcom's 55 and Accton's 46. No new SiS runtime
or family support is claimed, and its era still needs review. Historical
tables above remain historical. Named destinations/services/helpers, remaining
INF limits/flags/encoding, compressed installation, Win9x/LE and the three
3Com structural positions remain implementation work.

The next source-text continuation resolves the two last measured early
refusals. Intel's unescaped `%SystemRoot%` remains literal registry data;
Marvell's unused non-ACP localized Strings sections do not supply selected
effects and no longer prevent parsing. Intel now reaches an unsupported
helper dependency after 89 private records; Marvell reaches its unsupported
service directive after 88. Broadcom, Accton and SiS retain their prior preview
results. Neither later refusal is waived. SZDD mode-A media sources can now
be decoded into ordinary, hash-verified staging through the existing journal;
this does not supply Win9x INF selection or resolve the three 3Com instruction
sweep positions. No original miniport is invoked by source decoding or preview.
Selected non-ACP values, other INF effects/limits, CAB/KWAJ, LE/VxD and native
runtime validation remain work.
The Round 9 numeric-type continuation adds bounded raw NT registry types to
v4 staging, live ownership, hive persistence and recovery, plus typed KEYONLY/
DELVAL combinations. Private metadata without an NT NDIS parameter equivalent
is retained without blocking initialization. Authored models cover exact bytes,
typed before-images, removal and hive crash cuts. This does not change a family
runtime result; helpers/services, Win9x loading and original-driver execution
remain work. See the final installation decisions and lane report.

The next continuation adds scalar NT QWORD fields and KWAJ stored/XOR/LZSS
source decoding, including bounded measurement when length is absent. These
are installer mechanisms exercised with authored input; no original package
or hardware family acquires a new runtime result. CAB, KWAJ LZH/MSZIP and the
remaining named destination/service/helper, Win9x and instruction work are
still outstanding. See the final installation decisions and lane report.

The Huffman-media continuation adds authored KWAJ LZH and MSZIP decoding,
covering all five KWAJ methods through local and SYSTEM staging. The comparison
uses authored streams and the installed upstream libmspack; no owner miniport
is invoked, installed or newly qualified. CAB, remaining registry/INF forms,
named destination/service/helper effects, Win9x and instruction work remain.

The cabinet-source continuation adds authored stored/MSZIP CAB decoding and
declared source-media selection, with exact selected members and ordinary
installed files through the local/SYSTEM transaction. Authored and independent
host fixtures establish source and recovery behavior only. No original package
or hardware-family status changes. LZX/Quantum, cabinet sets, other INF effects,
Win9x loading, instruction refusals and original runtime tests remain work.

The guarded-switch continuation supersedes the earlier three structural
refusals. Read-only memory decoding and the production NT loader now accept
`Driver/D/EL90XBC3.SY_`, `EL90XBC4.SY_` and `EL90XBC5.SY_` through flag
preparation: 54/59/55 imports resolve, with zero retained model allocations.
The original refusal bytes are bounded switch index tables; exact guarded
loads and original HIGHLOW records identify their extents, with no filename
exception or unknown-data suffix skipped. No DriverEntry or Initialize runs,
and their Win9x INF/service path remains unimplemented. CAB source selection
also accepts a unique directory-bearing basename and refuses ambiguity before
staging. PUSHA/PUSHAD adds a bounded model-tested store path. These facts do
not change any family's hardware qualification or the ledger's partial rows.

The following continuation adds NT INF BitReg declarations and private binary
operations through the existing SYSTEM transaction, plus mediated scalar PUSH
and near CALL. Its authored selection, ownership/recovery and protected-store
fixtures do not install or invoke an owner-package binary. The earlier original
preview results and partial hardware-ledger rows are unchanged. Named file/
service/helper effects, Win9x selection/loading, remaining registry/media/store
forms and original-device execution remain open.

The UTF-8/ENTER continuation supports flagged UTF-8 cabinet directory/member
identities, ordinary internal spaces/punctuation and bounded case aliases,
without allowing cabinet names to select an installation destination. Local
and SYSTEM fixtures exercise ordinary installed bytes, removal and both recovery
decisions for these members. ENTER adds bounded ordered frame staging and a
resident final-stack permission probe. Host/model and native x86-64 word
comparisons establish no i386 fault/restart, original miniport or board result.
Existing package-preview facts and partial hardware-ledger rows remain unchanged;
named file/service/helper effects, Win9x loading and other listed work remain.

The INS continuation adds validated pre-I/O breakpoint sites and single-element
REP input through the existing owned native port service. Authored models and
extracted production-adapter checks establish no original miniport or actual
device I/O result; the i386 fixture is compiled without execution here. Existing
original-package previews, ledger rows and all remaining installer/Win9x work
retain their previous status.

The LZX continuation adds authored decoding of standard verbatim, aligned and
raw LZX blocks with 32 KiB–2 MiB history windows. Authored source and transaction
fixtures, and byte comparisons with upstream libmspack, establish installer
behavior only. No owner binary is executed or newly qualified. Package-preview
facts and partial hardware-ledger rows retain their previous status. Quantum,
cabinet sets, named destination/service/helper effects, Win9x loading and
remaining original-driver/runtime observations remain work.

The DelService continuation accepts Services-section DelService declarations
under the Round 9 ownership rule: only the package's own service may be
deleted or stopped, which its disabled-first replacement already does; other
names are never touched and an absent service is success, as in SetupAPI.
The read-only preview of `Driver/D/yk51x86.inf` for 1148:4320 (subsystem
1148:0121) now passes: install `SLYukCopGig.ndi`, associated service
`yukonwxp` selecting `yk51x86.sys`, 102 private values; its `yukon`/`sk98wxp`
DelService lines (flags `204`, decimal) are not applied. Static import
comparison of `Driver/D/yk51x86.sys` (SHA-256
`26dd216a1433d760f42b33e2e7f45b6a0d50a9067f74abbc5af490d98686c373`) finds 76
named imports (62 NDIS.SYS, 14 NTOSKRNL.EXE) and no delay imports; 19 are not
implemented by the host: NDIS `NdisCloseFile`, `NdisGetCurrentSystemTime`,
`NdisIMGetCurrentPacketStack`, `NdisInterlockedInsertHeadList`,
`NdisInterlockedRemoveHeadList`, `NdisMapFile`, `NdisOpenFile`,
`NdisScheduleWorkItem`, `NdisUnmapFile`; NTOSKRNL `ExCreateCallback`,
`ExRegisterCallback`, `ExUnregisterCallback`, `ObfDereferenceObject`,
`ZwMapViewOfSection`, `ZwOpenSection`, `ZwPowerInformation`,
`ZwUnmapViewOfSection`, `strncmp`, `wcslen`. Structural loading refuses an
unresolved import before any original entry, so an installed package stays
contained until those services exist. This is parsing/hash/import-table
evidence only; the hardware-ledger rows keep their partial status. The
3Com Typhoon and Intel PRO/1000 representatives still stop at non-driver
CopyFiles payloads (`EL99XRUN.OUT` to DIRID 12; `Prounstl.exe`/`.din` to
DIRID 11), which need the named-destination file effects.

Round 10 (lead decision 3 and the Remaining list's Marvell services): the 19
imports listed above are implemented in the isolated host with host tests
([user host](ndis-user-host.md), "Round 10"): NT callback objects with
`\Callback\PowerState` notifications on CiukiOS's real transitions, work
items, NDIS files, list/time/packet-stack services, `ZwPowerInformation`
capabilities/battery records, read-only firmware views of
`\Device\PhysicalMemory`, and bounded `strncmp`/`wcslen`. A static comparison
of `Driver/D/yk51x86.sys` with the export table now resolves all 76 named
imports. This is import-table evidence only: no original entry has run. Its
adapter context is one 0x240C0-byte allocation (RVA 0x84b7), larger than the
host's 64 KiB NT pool, so MiniportInitialize is expected to fail with
NDIS_STATUS_RESOURCES until the pool budget is decided from measurements; the
hardware-ledger rows keep their partial status.

Round 11 (lead decision): the NT pool now grows per allocation like Windows'
expansion nonpaged pool within the F6 promise, so the 147,652-byte context is
one 37-page expansion run. Measured demand at the INF defaults
(`[yk51x86.TxRxLE.params]` MaxReceives/MaxTransmits 256): about 1.8 MiB per
Yukon-2 port including the fixed host, against about 1.9 MiB left by the
network stack in the F6 promise ([user host](ndis-user-host.md), "Round 11").
The Marvell runtime is still unproven; the ledger rows stay partial.

Round 11 continuation (lead decision 5, Round 10 decisions 1 and 2): INF-named
destinations, DelFiles and DelService are recorded in NDP v5 and applied by
the SYSTEM transaction ([install](ndis-driver-pack-install.md), "Round 11").
Read-only previews of the owner's pack (`build/codex/ndis-r11-preview.json`,
`build/codex/ndis-r11-dest-preview.log`): 3Com Typhoon `Driver/D/EL99x_NT.inf`
(10B7:9902) now passes with 99 private values, `EL99XN51.SYS` and
`EL99XRUN.OUT` to DIRID 12; Intel PRO/1000 `Driver/D/e1000325.inf`
(8086:1000, subsystem 1014:0119) passes with 97 values, `e1000325.sys` to
DIRID 12 and `Prounstl.exe`/`e1000325.din` to DIRID 11 (no DestinationDirs
entry other than the INF's own); Marvell `yk51x86.inf` keeps 102 values and
records `yukon`/`sk98wxp` DelService (flags 0xCC, absent unless such packages
are installed); Broadcom/Accton/SiS unchanged at 84/59/135. These are parsing
results; no original miniport entry ran and the ledger rows keep their status.

Round 18 (read-only structural census, `tests/host/ndis/originals_load_test.c`
through `test_loader.py` with `CIUKI_DRIVER_PACK`): every `.sys` of the pack
that imports NDIS.SYS (118 images; one more is over the 4 MiB image limit)
through the production user-host loader. 16 load (PE policy, relocation,
all imports bound, flag patch, seal), among them both Marvell/SysKonnect
`yk51x86.sys` copies after the round 18 data-island rule
([user host](ndis-user-host.md), "Round 18"). The 102 refusals: missing
exports, most often the MSVC 64-bit helpers `_allrem`/`_allshl`/`_aulldiv`
(23 images, Realtek `Rtnic.sys`/`Rtlnic*.sys` and Broadcom `bcmwl5.sys`
among them), `NdisGetSystemUpTime` (8: Atheros `ar5211.sys`, Cisco
`csco21.sys`), `IofCallDriver` (6), `sprintf` (5: Broadcom `bcm4sbxp.sys`),
`KeQuerySystemTime` (4: Intel `E1000325.sys`, `E1000NT5.SYS`), CRT `memset`
(2), `NdisMRemoveMiniport` (4: SiS), `NdisCopyFromPacketToPacketSafe` (2:
3Com `EL99XN51.sys`); 8 Intel PRO/Wireless images exceed the relocation
operand table (`flag-relocation-operands-invalid`); 4 are not i386 (3Com
EL99XN5A/I); 2 more have undecodable bytes. The full reason list (counts,
three files per reason) is in the lane report. These are loader facts, not
runtime results; the Windows 98 miniports round 17 selects (Realtek
`Rtnic.sys`) need the 64-bit helper exports before their first run.

Round 19 (same census, after the exports of lead decision 5): 33 of 118
NDIS images load structurally (16 before). Loaded: Realtek `Rtnic.sys`
(98/ME, the Windows 98 miniport round 17 selects), `Rtlnic.sys` and
`Rtlnicxp.sys` (both copies each), SiS `SiSGbe2K.sys`/`SiSGbeXP.sys`, Intel
`E1000325.sys`, `E1000NT5.SYS`, `E1e5032.SYS`, `E1e5132.sys`,
`e100b325.sys`/`e100bnt5.sys`, `N100VTN5.sys`, Broadcom `b57w2k.sys`/
`b57xp32.sys`, Accton `atnicm50/51.sys`, Cisco `PCX504.sys`, `Express.sys`
and both `yk51x86.sys` (the census log lists every loaded path). By import
census (`build/codex/r19/census.py`) 47 images have no missing import; the
14 others among them stop in the flag sweep on data inside code sections
(Atheros/Cisco `ar5211.sys`/`csco21.sys`: `instruction-invalid-group` at
RVA 0x438; Broadcom `bcm4sbe5.sys` and Intel `ixgb325.sys`: MSVC switch
byte-index tables, `instruction-outside-i686-policy`) or in the relocation
operand table (Intel PRO/Wireless). These are loader facts; no original
DriverEntry ran.

Round 20 (same census, after the round's exports, the two Microsoft
compiler switch encodings and the relocation-operand growth; the census now
asserts every copy of the families below): 68 of 118 NDIS images load
structurally (33 in round 19). Newly loaded: Broadcom `bcmwl5.sys`/
`bcmwl5a.sys`/`BCMWL5.SYS` (all ten copies; the WDM IRP path),
`bcm4sbe5.sys` (switch form) and `bcm4sbxp.sys` (contiguous memory); Intel
`ixgb325.sys`/`ixgb3251.sys` (switch form), `e1e5032.sys`/`e1e5132.sys`
(UIU) and `e1000325.sys`/`e1000nt5.sys` (UIU/A1) (the service key),
`w70n5.sys`/`w70n51.sys` of `Driver/D/A0200` (relocation growth); 3Com `EL99XN51.sys`/`EL99XND5.sys` and NVIDIA `nvenet.sys`
(`NdisWriteConfiguration`, `NdisMAllocateSharedMemoryAsync`); Cisco
`pcx500.sys` and `AEIWLNDS` (PC Card attribute memory; the latter then stops
in the flag sweep); `NetWlan5.sys` (`NdisOpenProtocolConfiguration`). The 50
refusals: data inside code sections (23: Atheros/Cisco tables at the start
of `.text`, Intel PRO/Wireless 2100/2200/2915 trace strings), NVIDIA
`nvefd*` (10: `IoGetDeviceProperty` and the absent `NVNRM.SYS`), Intel ANS
IM drivers (6), 3Com EL99XN5A/I not i386 (4), the IRP/PnP-notification
family (3), USB (2) and system DMA (2). Loader facts only; the full list is
`build/codex/r20/originals-census.log` in the lane report.

Round 21 (same census after the data-in-code rules, the IRP/PnP group,
IoGetDeviceProperty and the error log; the census asserts every copy of the
families below and logs every refused file): 94 of 118 NDIS images load
structurally (68 in round 20). Newly loaded: Atheros `ar5211.sys` (six
copies) and `ar52119x.sys`, Cisco `csco21.sys` (two), Intersil
`AEIWLNDS.SYS` (two) and `wl50nd4.sys`/`wl50nd5.sys` (three: the merged
read-only block), Intel PRO/Wireless `w29n50.sys`/`w29n51.sys`/
`w39n50.sys`/`w39n51.sys`/`w70n5.sys`/`w70n51.sys` (strings in `.text`;
25 data-in-code copies in all), Novatel Wireless `nw01ndis.sys`/
`NWU530.sys`/`NWVNdis.sys` (the IRP/PnP group; their `NWADI\` devices come
from Novatel's USB bus driver, so they never match a PCI device). The 24
refusals: NVIDIA `nvefd2k`/`nvefdxp.sys` (10: their export driver
`NVNRM.SYS`, present in the pack and installed by `nvnetbus.inf` with the
`nvnetbus.sys` bus driver; round 20 called it absent, wrongly), Intel ANS IM
drivers (6: NdisRegisterProtocol, NdisOpenAdapter, NdisIMRegisterLayeredMiniport
and the rest of the family), 3Com EL99XN5A/I not i386 (4), USB (2) and
system DMA (2: `smcirda.sys`). Loader facts only; the full list is
`build/codex/r21/originals-final.log` in the lane report.

Round 22 (export drivers in the same host, loaded dependencies first from
the importing driver's folder; the nForce exports of
[the user host](ndis-user-host.md), "Round 22"): still 94 of 118 NDIS
images load structurally. `NVSNPU.SYS` now loads in all ten NVIDIA hosts;
the ten `nvefd2k`/`nvefdxp.sys` copies stop at `NVNRM.SYS`, which still
needs `IoConnectInterrupt`/`IoDisconnectInterrupt`, `IoGetDmaAdapter`,
`ZwCreateKey`/`ZwSetValueKey` and `RtlQueryRegistryValues` (newer copies
also `KeQueryInterruptTime` and `InterlockedCompareExchange`, now provided).
The bus driver `nvnetbus.sys` (no NDIS import, not in this census) needs
the device-object/PnP/power/device-interface group. The IA-64 3Com images
are reported as `machine-not-i386` again; USB `USBD.SYS` is reported as
`module-not-found` (a host module, not in the pack). Loader facts only;
the full list is `build/codex/r22/originals-census-*.log` in the lane
report.

Round 23 (NVNRM.SYS's interrupt object, DMA adapter, service-key writes
and RtlQueryRegistryValues; nvnetbus.sys's device-object, device-stack,
device-interface, power-IRP, MDL, swprintf and SEH-handler exports;
[the user host](ndis-user-host.md), "Round 23"): 104 of 118 NDIS images
load structurally (94 before). The ten `nvefd2k`/`nvefdxp.sys` copies now
load with `NVSNPU.SYS` and `NVNRM.SYS` loaded first in their hosts, and
all five copies of the bus driver `nvnetbus.sys` (counted apart: it
imports no NDIS.SYS) load with the same export drivers. The 14 refusals
left: Intel ANS `iansw2k`/`ianswxp.sys` (6; NDIS protocol/IM calls
`NdisRequest`, `NdisCloseAdapter`: the IM/protocol family, decision 3 of
round 22), SMC `smcirda.sys` (2; system DMA `NdisCompleteDmaTransfer`),
USB `AEIWLUSB`/`AVWLPUSB.SYS` (2; `USBD.SYS`, no USB host stack in the
driver host) and the IA-64 3Com `EL99XN5A`/`EL99XN5I.sys` (4;
`machine-not-i386`). Loader facts only; the full list is
`build/codex/r23/originals-census-*.log` in the lane report.

Round 29 (the NDIS protocol and NdisIM calls of the binding engine;
[the user host](ndis-user-host.md), "Round 29"): 110 of 118 NDIS images
load structurally. The six Intel ANS copies (`ianswxp.sys`,
`iansw2k.sys`) now load. The 8 refusals left: SMC `smcirda.sys` (2;
`NdisCompleteDmaTransfer`), USB `AEIWLUSB`/`AVWLPUSB.SYS` (2; `USBD.SYS`)
and the IA-64 3Com `EL99XN5A`/`EL99XN5I.sys` (4; `machine-not-i386`).
Loading is not running: no adapter is offered to protocols yet.

Round 32 (system DMA and the NdisIM context calls; [the user host](ndis-user-host.md), "Round 32"): 112 of 118 NDIS images load structurally: both SMC `smcirda.sys` copies now load (the 8237 slave-DMA family NdisMRegisterDmaChannel/NdisMSetupDmaTransfer/NdisMCompleteDmaTransfer and NdisIMSwitchToMiniport/NdisIMRevertBack/NdisIMQueueMiniportCallback). The 6 refusals left: USB `AEIWLUSB`/`AVWLPUSB.SYS` (2; `USBD.SYS`) and the IA-64 3Com `EL99XN5A`/`EL99XN5I.sys` (4; `machine-not-i386`). `smcirda.sys` drives an LPC/ISA device (`*SMCF010`): nothing starts it until NDIS has a non-PCI device path.

Round 33 ([the user host](ndis-user-host.md), "Round 33"; [install](ndis-driver-pack-install.md), "Round 33"):
the loader still loads 112 of the 118 NDIS images (the same 6 refusals: USB `AEIWLUSB`/`AVWLPUSB.SYS`, IA-64
`EL99XN5A`/`EL99XN5I.sys`). New facts: a static store census walks the 117 accepted images with their export
drivers (147 images, 6,460,027 instructions, 2,208,164 memory destinations in 120 forms) through the production
flag emulator; the only refused forms are 114 REP-prefixed non-string encodings in `bcmwl5.sys`'s inline data. The
pack's 14 loose LE files (6 distinct) link no NDIS service and all its Windows 98 network INFs name `.sys`
miniports; the Windows 98 SE CD's 41 adapter VxDs are NDIS 3.0 full MAC drivers, refused by name at install. The
pack's non-PCI network INFs (`UIU/netX500.inf`, Cisco Aironet ISA `ISAPNP\AWL*`; `Driver/D/A0500/IRDASMC.INF`,
`*SMCF010`) parse and their LogConfig sections allocate; they wait for the non-PCI host (the install design's
"Round 33: the non-PCI device path").


Round 34: the native host now accepts CM assignments and non-PCI identities,
with PIC/8237 fencing instead of PCI command writes. This is host-model and
compile evidence only. `smcirda.sys` still needs the Infrared-class install
and IrDA-medium runtime path; the existing Ethernet path is not a substitute.
Windows 98 SE adapter VxDs still need the separate NDIS 3.0 full-MAC engine.
No hardware family ledger row changes from this structural work.


The Round 34 resource continuation adds the editable Resources page,
SYSTEM-owned forced/automatic CKCM settings applied before boot allocation,
and complete multi-range ISA PnP register programming including both memory
banks. These host-tested mechanisms do not add an IrDA medium or a full-MAC
engine; the original-runtime gaps above remain. No hardware-family ledger
row changes from this continuation.


## Round 34 continuation: ISA lifetime, Infrared and full MAC

The private CM/NDIS bridge now connects ISA PnP, ACPI, PnP BIOS and ROOT
instances to install/update/removal, resource edits and orderly restart.
The original ignored IRDASMC.INF imports as Infrared; medium 10, IrDA OIDs,
packet metadata, system DMA and the IrLAP host data path have host fixtures.
These facts supersede the earlier mechanism-absent notes above, while
original smcirda.sys execution on a physical SMC node remains unverified.

A separate full-MAC registration/binding engine and native mediation are
implemented; [the full-MAC contract](ndis-fullmac-host.md) records the source
ABIs, protocol media negotiation and actual remaining gaps. The original
Windows 98 SE corpus still measures 275 LE files / 267 parsed / 41 NIC full
MACs / 39 import-served. The production-loader pass now prepares
**all 39 entry/control paths**, preserving every other byte apart from bound
IAT entries. Callback dispatch and computed transfers prepare their actual
destinations before execution; these later paths are exercised by authored
host fixtures, not original driver execution. The two remaining import sets need the PC Card/System VM
providers. No full-MAC original or IrDA adapter is marked qualified by
these parser, importer or modeled lifecycle results. No hardware-ledger
success row is added.

Part 8 provides the concrete owner lease/state backend and module/fencing
plumbing, plus far/GS computed-transfer models. The System VM designation,
real callable PM reflection state and the PC Card owner's Win9x packet/client
bridge still need integration; the census remains **39/41**, with no new
original-driver or hardware qualification claim. The exact owner API is
`src/kernel/ndis/vxd_backend.h` and its obligations are in
[the full-MAC contract](ndis-fullmac-host.md#part-8-segment-and-owner-integration-rules).

Part 9 implements the original VxD protocol table/open/request/buffer ABI
through the isolated binding engine, with full-MAC and NT packet conversion
fixtures. This supplies no new original NIC import set: the two missing
VM/socket owners still leave the census at 39/41. Original protocol
execution, memory-space IOConfig 0056 and hardware packet evidence remain.

Part 10 projects memory-space IOConfig allocations to the legacy memory
descriptor and requires a complete callable PM table and independent
VM/socket drain.
The actual System VM owner, its virtual PIC/callable reflection and the
socket implementation remain unimplemented; the original NIC census remains
**39/41**. The precise projection decision, CardBus join and remaining
reflection boundary are in
[the full-MAC contract](ndis-fullmac-host.md#part-10-system-vm-boundary-and-memory-space-resources).

Part 11 integrated the actual local PC Card socket port. Part 12 adds the
retained-insertion information/tuple packet owner, checked native guest
memory and register callback transport, plus clean installed PCI retirement
and explicit same-BDF arrival handling. Full client/resource/event Card
Services and the installed 16-bit PC Card NIC path are still unfinished;
the actual native System VM/reflection is also absent. The original NIC
census remains **39/41**; these host-model changes add no original runtime
or hardware qualification claim. See the current part-12 section of
[the full-MAC contract](ndis-fullmac-host.md#part-12-orderly-installed-host-retirement).

Part 16 adds the native System VM control-block/legacy-memory owner, live
virtual PIC, client LDT and checked PM/V86 reflection continuation, together
with native socket attribute-memory transfers. The full-MAC contract's
part-16 section records the remaining legacy-service/client and static-boot
work. The original-media census is still **39/41** import-served, with all
39 structurally loaded and no original execution or hardware qualification
claimed. No hardware-ledger success row is inferred from host-model tests.
