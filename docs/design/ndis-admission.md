# Installed NDIS adapter admission (fx-ndis)

fx-ndis supersedes the exact-hash/runtime-evidence admission requirements in
ND1, ND11, ND13 and ND14.1 and the older implementation notes. Hashes and the
manifest seal detect changed installed files; they are integrity checks, not
an execution allowlist. Native drivers keep priority. An installed INF selects
the device; actual initialization, OIDs and packet completion determine whether
the adapter works. Ring-0 foreign execution remains prohibited.

Research and comparison:

* The owner's read-only Windows 98 Resource Kit, Appendix C,
  `wrkappc_5.htm`, defines the model's hardware ID and following compatible IDs,
  and stores the model description with the selected driver. Microsoft's
  [PCI identifiers](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pci-devices)
  specify subsystem-device before subsystem-vendor and most-specific-first
  IDs. [Models](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-models-section)
  and [Manufacturer](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-manufacturer-section)
  define the install chain and NT architecture/version decorations. Use the
  fx-ndis order: subsystem/revision, subsystem, vendor/device, compatible IDs;
  a compatible ID in a model cannot outrank another model's hardware ID.
* [MiniportInitialize](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550472(v=vs.85))
  succeeds synchronously before OID requests, selects the offered medium, and
  establishes attributes before claiming DMA/interrupt resources.
  [NdisMRegisterMiniport](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553602(v=vs.85))
  registers versioned callbacks separately from initialization. A successful
  registration or initialization alone does not establish packet delivery.
* Linux [PCI services](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pci/pci.c)
  use the PCI command's INTx-disable bit for per-function masking. CiukiOS
  already measures BAR extents at enumeration (`pci_bar_bytes`); admission
  must consume those extents instead of hard-coded per-image BAR sizes.
  Clearing bus master/decode is a fence, never proof of idle DMA. Uncertain
  backing stays pinned. No peer's shared interrupt line is masked.
* Resource Kit `wrkc16_1.htm` describes Win9x NDIS 3.1. Those VxD/LE and
  subsystem-8 binaries do not implement this host's NT DriverEntry ABI.
  Inventory must distinguish them from NT5 PE32 miniports and from compressed,
  unresolved or helper-dependent packages; possession implies no redistribution
  rights and no runtime success.

Before fx-ndis, the kernel had no caller of `ndis_native_prepare`. The installer
and network lifecycle below now connect installed packages to that path.
CPU isolation, deadlines, generation checks, owned mappings,
bounded allocation and independent fencing remain functional requirements.
There is no increase to the 4 MiB F6 budget.

Implementation and limits:

* `profiles.c` now describes enumerated hardware resources; it contains no
  image hashes, package seals, runtime-evidence flags or accepted-binary list.
  The legacy private package-query name reports eligibility to attempt a start.
* `installed.c` connects boot and imported-package notification to raw user-host
  preparation, bounded F6 accounting, resource claims, typed INF parameters and
  DriverEntry. Source-file staging is charged to MM_NET too. The existing
  4 MiB network ceiling and 128 KiB per-card DMA limit are not increased.
* `activation.c` persists the attempt before entry, validates initialization
  and OIDs, then waits for actual traffic. A copied, validated ARP proves RX;
  final completion of the outgoing ARP probe proves TX. The
  [RFC 5227 probe format](https://www.rfc-editor.org/rfc/rfc5227#section-2.1.1)
  uses sender IP zero, so no local IPv4 address is invented. A silent LAN stays
  pending without an open attempt or a timeout fault. It is not falsely reported
  as a working interface. Matching replies are validated, but a peer declining
  to answer is not treated as a NIC fault after RX and TX already succeeded.
* Direct kernel faults/watchdog expiry still fence immediately. Persistent
  runtime-fault recording is deferred to passive context; a system loss before
  that deferred write can lose the new runtime-fault marker. Initialization
  and active probe/control attempts already have their durable marker.
* DMA idle is not inferred. The generic function mask is tested by command
  readback before host entry. Devices without usable per-function masking,
  unsafe BAR layouts, unsupported imports/parameters or other real host-service
  requirements fail their start; no shared-line masking fallback is introduced.
* Network shows the INF name by matching its device generation; Device Manager
  exposes the INF name/service and installed file inventory. No public ABI or
  SDK header is changed.

The host fixtures cover ID ordering, exact installed hashes, native priority,
real model DriverEntry/Initialize/OID/TX/RX, Disable/Enable OIDs, failure and
watchdog/quarantine paths, and durable attempts across a simulated reboot.
The source-compiled i686 checks contain no ring-0 foreign execution route.
Original miniport execution, DMA, interrupts and quiet-LAN behavior still need
lead runtime validation. Original-package parsing limits are recorded separately
in the inventory; they are not hidden by a claimed generic compatibility result.

Continuation lifecycle decisions: a deferred runtime-fault marker is retried
in passive context until storage accepts it. A previous-boot skip is exposed
as a problem in Device Manager, with Enable available for an explicit retry;
a same-boot fault still cannot restart. Retry reloads the installed catalogue,
so an updated package cannot accidentally use the skipped instance's old hash.
The INF's selected description also supplies the process-local friendly name,
following [NdisMQueryAdapterInstanceName](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismqueryadapterinstancename).
These changes retain the same ring-3, ownership, DMA and memory boundaries.

Round 4 adds private DelReg and SetupAPI dependency/delete/add ordering; see
[install decisions](ndis-driver-pack-install.md). Round 6 replaces the previous
writable-INIT/code-data-sharing refusal with mediated writes and post-initialize
INIT retirement in the shared PE mechanism. Every executable user page remains
read-only; protected scalar stores preserve PE RVAs and immutable flag sites,
with revalidation before foreign return. Checked import metadata embedded in
executable INIT is excluded as data before IAT binding. Both representative
original images now pass structural preparation with model mapping/import
callbacks. No original DriverEntry, actual PTE, DMA/IRQ or traffic result follows
from that diagnostic. See [user-host details](ndis-user-host.md) and
[the current inventory](ndis-pack-inventory.md). Unsupported store encodings and
other actual compatibility limits still refuse; no evidence allowlist returns.
No graphics-lane interface is involved.

Round 8 connects kernel NDIS and kernel32 to the same system ANSI mechanism
for the supported English/Italian CP1252 system locales, with explicit malformed/
unrepresentable refusal. The NT host accepts 60/72-byte NDIS 3.0/4.0 records
and the existing 96/124-byte NDIS 5.0/5.1 records. Synthetic lifecycle checks
exercise legacy Send, lookahead/TransferData, exported receive aliases, reset and
shutdown. Legacy pool/query/attribute and counted comparison services share the
existing ownership/IRQL/deadline boundary. See [host decisions](ndis-host-netif.md)
for exact limits. This does not implement the separate Win9x LE/VxD execution
or the larger original packages' global registry/service transactions.

Round 9 journals SYSTEM package publication and removal durably, restores an
uncommitted replacement before loading it, and finishes committed cleanup on
reopen. Boot/rescan runs recovery before a host can start; catalogue readers
hold the store's shared read handle and refuse a pending transaction or busy
writer. Corrupt recovery records retain both inventories and close admission.
See [installer ordering and remaining effect support](ndis-driver-pack-install.md#round-9-system-publication-journal).
The NDP v1 private schema and original-package effect refusals remain; this
change supplies no Win9x execution or additional hardware success.

The current Round 9 continuation retains v1 readers and adds v2 declarations,
ownership planning and a prepared live SYSTEM registry participant. Its atomic
memory publication, same-hive ownership and committed-slot recovery are
host-tested. The outer store/broker transaction is unfinished; effect-bearing
manifests still refuse installation/admission. See the
[current installation boundary](ndis-driver-pack-install.md#round-9-prepared-live-registry-participant).

The next Round 9 continuation adds actual staged-INF reparse/comparison before
private live-participant preparation, reads the previous ownership file from
its immutable snapshot, and revalidates both administrators' retained profile
identities before publication. It also preserves ACP/UTF-16 INF values and uses
the shared ACP table for NDIS strings and UTF-8 display names. This supplies no
outer kernel/broker RPC or durable global-effect transaction; those installation/
admission refusals remain. See [verification boundary](ndis-driver-pack-install.md#round-9-staged-inf-verification-before-registry-preparation).

The next continuation adds a sealed immutable checkpoint and private startup
repair/resume for torn first-profile slots, with exact participant hive flushes
and restart account checks. Its host cut/replay tests do not connect the outer
kernel BEGIN/COMMIT or lift admission refusals. See the
[checkpoint boundary](ndis-driver-pack-install.md#round-9-continuation-immutable-checkpoint-and-first-slot-repair).

The following continuation adds bounded SYSTEM checkpoint upload/persistence,
a BEGIN-bound digest and a service-only recovery token. Version-2 journals
keep admission closed until REGISTRY's startup consumer seeds, loads, replays
and flushes the captured hives and acknowledges namespace recovery. A corrupt
checkpoint or failed acknowledgement preserves durable inputs; closing a
handle does not retire them. Startup orders this before client admission and
Registry Checker whole-hive maintenance. The actual live install coordinator,
ownership publication and forward COMMIT remain unwired, so global-effect
refusals stay in place. Separate real FAT and broker transport/participant host
fixtures establish their respective boundaries, with no joined outer-transaction
or native startup runtime claim. See the
[current journal boundary](ndis-driver-pack-install.md#round-9-continuation-system-checkpoint-journal-and-startup-consumer).

The live-publication continuation connects Device Manager's verified selection
to the retained broker/store coordinator, derives and publishes ownership from
the sealed checkpoint, flushes the exact hives before COMMIT and recovers either
decision before admission. Bound global-registry manifests now pass the existing
integrity/INF/functional boundary; missing or changed ownership files, pending
transactions and native owners still refuse. Earlier unfinished-coordinator
notes above describe historical states. Additional INF effects, Win9x/LE and
original miniport runtime evidence remain required; no new working hardware
family follows from this integration. See
[live publication](ndis-driver-pack-install.md#round-9-continuation-live-publication-ordering).

The registry-identity continuation adds lossless ACP names at the broker's
UTF-8 boundary, shares its Unicode folding with the planner and preserves
ownership through expanding aliases. Global NONE, EXPAND_SZ and MULTI_SZ
values, including bounded append and typed before-images, use the existing
durable transaction. Non-ACP input, private configuration limits, other INF
effects and all previously listed loader/runtime work remain. This changes
neither device selection nor hardware qualification; see
[identity and typed data](ndis-driver-pack-install.md#round-9-continuation-registry-identity-and-typed-data).

The next continuation accepts optional AddReg fields, the native 32-bit view,
raw four-byte DWORD data and KEYONLY's ignored global fields. Private values
gain NT Unicode simple-uppercase identity comparison, clobber/delete/append
operations, MULTI_SZ and empty binary data. NT configuration reads return the
stored type and retain their buffers until CloseConfiguration. DelReg
MULTI_SZ_DELSTRING preserves system/competing-package values and restores the
exact before-image on removal. Existing manifest extents, counts and runtime
memory bounds remain. This supplies no new original-package or device runtime
result; see [private configuration](ndis-driver-pack-install.md#round-9-continuation-optional-fields-and-private-configuration).

The private-key continuation adds a v2 empty-key marker and exact private
key/value deletion semantics. The NT host reads nested configuration directly
from its retained manifest, with separately owned handles, results and indexed
names. It preserves NT Unicode case aliases without increasing any manifest,
result or network-memory bound. This removes the separate 32-root-value cache
limit; packages above 96 records, other INF effects, Win9x and original runtime
work remain. No hardware family status changes; see
[private keys](ndis-driver-pack-install.md#round-9-continuation-private-key-namespace-and-bounded-configuration-views).

The omitted-subkey continuation admits declarations for values directly on
HKLM/HKCU and HKCR's canonical Classes alias through the same durable broker
transaction. Root keys remain permanent and system-owned, including under
resealed-plan and direct staged-exchange attempts. Private NONE/EXPAND_SZ
metadata stays exact in v2 manifests; an NT NDIS read returns failure without
an allocation, partial output or quarantine. Its mere presence no longer
blocks initialization. No environment expansion, new original-package preview
or hardware success is claimed; see
[global roots](ndis-driver-pack-install.md#round-9-continuation-omitted-global-subkeys).

The capacity continuation adds NDP v3's 192 private records, preserving exact
v1/v2 readers and seals through trusted staging, ownership checkpoints and
SYSTEM rollback/recovery. NT conversion now holds every supported 256-byte
ACP value as at most 512 UTF-16 bytes; handle/result counts and the 4 MiB
network ceiling remain unchanged. NT NetworkAddress returns bounded decoded
bytes and leaves address validity to the miniport, as its documented contract
requires. The returned OID MAC still must be six-byte, nonzero and unicast
before functional admission. A fresh read-only SiS preview reaches 135 records
and succeeds; this is no original-driver, DMA/IRQ, traffic or board result.
See [capacity decisions](ndis-driver-pack-install.md#round-9-continuation-private-record-capacity-and-nt-conversion).

The next continuation preserves unknown/incomplete percent tokens and performs
Strings substitution once. It defers lossless ACP conversion of UTF-16 source
to consumed rows/values and the selected model description; unused localized
text does not block the package. Selected unrepresentable data still refuses.
Ordinary/SZDD mode-A sources now share bounded decoded staging, exact hashes
and the existing SYSTEM transaction; installed readers consume ordinary files.
Named destination/service/helper effects, other compression formats, Win9x
loading and all original runtime observations remain work. No hardware-family
status changes follow from these host checks. See
[source decisions](ndis-driver-pack-install.md#round-9-continuation-literal-tokens-and-deferred-text-conversion).

The locale continuation selects one NT Strings section independently for each
INF, using the machine regional locale. NDP v4 records that selection input
for trusted staging and recovery; v1/v2/v3 keep their historical reparse policy.
Missing tokens cannot acquire values from an unrelated language. The host
fixtures cover empty/exact/neutral/family/default sections, unused Unicode,
locale tampering and old-version compatibility. This supplies no Win9x decorated
Strings semantics or new original-driver/hardware success; see
[locale decisions](ndis-driver-pack-install.md#round-9-continuation-locale-bound-nt-strings-selection).
Round 9's numeric-type continuation retains bounded raw registry metadata in
v4 inventories and exact live-hive before-images. Big-endian DWORD, QWORD and
resource/provider-defined types have no NT NDIS parameter representation:
their presence does not block initialization, and reads fail without allocation
or partial output. Typed KEYONLY/DELVAL ignore value data while keeping the
existing ownership restrictions. See the final installation decisions. No
original-driver or hardware result follows from the authored host checks.

The scalar/source continuation accepts decimal/0x QWORD fields into the same
eight-byte representation. Ordinary/SZDD and KWAJ stored/XOR/LZSS media feed
the shared decoded, hash-verified local/SYSTEM staging path; lengthless KWAJ
LZSS is measured under the existing bound before destination allocation.
Embedded header filenames cannot choose a destination. The package format,
ownership/recovery ordering and runtime admission requirements are unchanged.
CAB, KWAJ LZH/MSZIP, named destination/service/helper effects, registry links,
Win9x loading and original runtime observations remain work. See the final
[source decisions](ndis-driver-pack-install.md#round-9-continuation-scalar-qword-and-kwaj-source-streams).

The Huffman-media continuation completes the five KWAJ source methods with
bounded LZH and framed MSZIP decoding in the same local/SYSTEM staging reader.
Counted decoding precedes allocation, and installed files still contain ordinary
hash-verified bytes. CAB, remaining registry/INF forms, named destinations,
services/helpers, Win9x and original runtime observations remain work. No
hardware qualification follows from the source models; see
[Huffman media](ndis-driver-pack-install.md#round-9-continuation-huffman-kwaj-media).

The cabinet continuation admits stored/MSZIP source members through that same
decoded, hash-verified transaction, with bounded preflight and declared
source-media selection. Installed INF matching and functional bring-up remain
the admission criteria. Unsupported CAB codecs/sets, other INF effects,
Win9x loading and original runtime observations remain work. See
[cabinet sources](ndis-driver-pack-install.md#round-9-continuation-cabinet-source-selection).

The BitReg/stack continuation adds bounded existing-binary bit declarations
through staged-INF verification and the live SYSTEM ownership/recovery path.
Private HKR bit operations follow dependency/delete/add processing. Exact
before-images survive updates and removal; competing claims and malformed
operands refuse before mutation. The protected-store mediator also supports
scalar register/immediate/memory PUSH and direct/indirect near CALL at both
operand widths, preserving original ESP and atomic refusal. These host models
add no original-driver execution, Win9x ABI or hardware qualification.

The UTF-8/ENTER continuation admits strictly decoded UTF-8 cabinet members
under the existing source selection, staging and SYSTEM recovery path. Actual
source selectors and destinations keep their existing bounds and authority.
ENTER gains complete resident final-stack permission checks and staged ordered
frame copies, with bounded protection-write mediation at word/dword width.
Neither change introduces an evidence gate, writable executable mapping or
new hardware claim. Named file/service/helper transactions, Win9x loading,
other installer/store forms and original-driver runtime evidence remain work.

The INS continuation records exact string-port-input instructions in the
private immutable site table and traps before their first byte executes. The
native service reuses live generation-bound port ownership; destination and
site checks precede each input. REP publishes one element per breakpoint,
including ordinary resident writable destinations, and retires a zero count
without I/O. See [the INS decision](ndis-user-host.md). No additional admission
oracle, port grant, writable executable mapping or hardware claim follows.
The i386 executable fixture is compile-only in the sandbox; original miniport,
Win9x and remaining installer work keep this lane incomplete.

The LZX continuation extends source decoding through the same complete
preflight, selected-member filter and ordinary hash-verified staging. Its
explicit, bounded off-stack allocation is temporary installer scratch, outside
resident miniport accounting; all failure paths release it. No installed
selection, functional check, callback authority or hardware status changes.
See [LZX source decisions](ndis-driver-pack-install.md#round-9-continuation-bounded-lzx-cabinet-folders).
Quantum, cabinet sets, named destination/service/helper effects, Win9x and
the remaining runtime observations still keep the lane incomplete.
