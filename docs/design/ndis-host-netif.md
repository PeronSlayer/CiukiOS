# NDIS 5 host and network adapter

**Current admission policy:** fx-ndis supersedes this document's historical
per-image qualification/evidence gates. See [installed admission](ndis-admission.md)
and the [local NIC inventory](ndis-pack-inventory.md). Installed INF selection
and functional bring-up now admit the isolated NT5 host; all CPU/DMA ownership,
deadlines and quarantine rules remain. The older gate descriptions below record
the implementation's previous boundary, not an active evidence requirement.

This records f6-06 on the ND14 user boundary. `profiles.c` now describes
enumerated hardware resources; `installed.c` and `activation.c` connect the
installed INF to a functional start. No runtime success is inferred from imports.

Primary sources and repository decisions

- Microsoft's [NDIS 5 registration](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553602(v=vs.85))
  and [initialization](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550472(v=vs.85))
  separate DriverEntry registration from each adapter start. Copy the versioned
  characteristics, validate executable callbacks, then offer Ethernet at index 0.
- [Attributes](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismsetattributesex)
  precede DMA/IRQ admission. Zero hang interval selects two seconds; intervals
  are rounded to the documented two-second granularity.
- [SendPackets](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550524(v=vs.85))
  and [receive indication](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553533(v=vs.85))
  require distinct serialized/deserialized packet ownership. Keep pending
  descriptors until completion; copy RX before returning a descriptor.
- [Interrupt registration](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553596(v=vs.85))
  uses the already claimed raw IRQ and existing native deferred dispatcher.
  Shared PCI requires an ISR and qualified per-function masking.
- [NdisWaitEvent](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndiswaitevent)
  uses milliseconds, with zero meaning indefinite. The existing synchronous
  `nt_wait` cannot service that same host thread's user DPC. Save the syscall
  return frame in kernel storage, leave its outer deadline active, allow ISR
  and DPC callbacks on separate stacks, then restore the saved frame with the
  actual result. No native stack remains blocked on its own user callback.
- [KeWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kewaitformultipleobjects)
  distinguishes WaitAll, WaitAny indices, NT relative/absolute times and a zero
  polling timeout. Consume synchronization events/semaphores atomically only
  when the complete wait condition is satisfied. Alertable/UserMode waits and
  unimplemented object kinds refuse rather than manufacture an APC or success.
- The [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
  STI instruction delays interrupt recognition through the next instruction
  only when enabling IF. Use TF for a native instruction, and retire trapped
  HLT or patched PUSHF/POPF/IRET explicitly. Keep physical IF set, hide the
  internal TF in saved flags, and do not extend the shadow for STI;STI.
- The upstream [ReactOS DDK header](https://github.com/reactos/reactos/blob/master/sdk/include/ddk/ndis.h)
  (public-domain definitions) supplies an independent macro/structure check:
  fixed-width i386 characteristics, MDLs, packet-private and OOB records, and
  the miniport block's macro callback slots. No implementation is vendored.
- Local Resource Kit `build/rskt/wrkc16_1.htm` concerns protected-mode Win9x
  networking/NDIS 3.1. It does not define the NT5 ABI used by these profiles.

The kernel owns descriptors, completion accounting and DMA ledger references.
Process-local x86 veneers cross scalar validated services. No kernel address
is callable through an IAT or macro slot. The kernel network adapter consumes
the validated ND14.1 ring into its existing private frame storage. This
boundary contains CPU faults, not arbitrary device DMA.

## Implementation decisions (f6-06 completion)

- **Export union.** The NDIS import union of the three pinned profiles is 75
  symbols (plus the macro-reached `NdisM*` completion/indication slots). All are
  implemented; four are **supported-with-refusal** (Amendment 1, 2026-10-23):
  real NDIS 5.1 stdcall exports that return honest refusal statuses, never
  success, so the pinned images pass import resolution.
  - `NdisMRegisterDevice` (6 arguments, 24 stack bytes) returns
    `NDIS_STATUS_NOT_SUPPORTED`, creates no device or handle, writes no output
    and records `[ndis] control-device refused driver=<file>`. The host serves no
    user-mode I/O to a miniport, so no `IRP_MJ_*` path exists. See
    [NdisMRegisterDevice](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismregisterdevice).
  - `NdisMDeregisterDevice` (1 argument, 4 bytes) returns `NDIS_STATUS_FAILURE`
    for any handle, since none can exist.
  - `NdisMSetMiniportSecondary` (2 arguments, 8 bytes) and `NdisMPromoteMiniport`
    (1 argument, 4 bytes) return `NDIS_STATUS_NOT_SUPPORTED`: a host serves one
    adapter and teaming (LBFO) is unsupported. See
    [NdisMSetMiniportSecondary](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553629(v=vs.85))
    and [NdisMPromoteMiniport](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553566(v=vs.85)).

  Resolving imports remains necessary but not sufficient: the installed INF
  permits an isolated functional attempt, and packet completion gates publication.
- **STI one-instruction shadow.** An emulated STI that transitions virtual
  IF 0->1 arms `sti_shadow` and sets the architectural TF so the next
  instruction single-steps. `ndis_host_take` refuses every callback while the
  shadow is armed, so a pending virtual interrupt is delivered only after that
  one instruction retires. A natively executed instruction retires on its #DB
  (`ndis_host_debug`); a trapped/emulated instruction (CLI/STI/HLT #GP, an
  INT3-patched PUSHF/POPF/IRET, or the host INT 80h syscall) retires through
  `ndis_host_retired`. The internal TF is hidden from the driver's saved flags,
  a guest-owned TF still faults, and `STI;STI` does not re-arm. Covered by
  sti/hlt, sti/ret and sti/INT3-PUSHFD host cases and by actual i386 CPL3
  single-step in the user-process fixture.
- **Asynchronous wait bridge.** `NdisWaitEvent`, `KeWaitForSingleObject`,
  `KeWaitForMultipleObjects` and `NdisMSleep` inside a foreign callback do not
  block the host thread. `ndis_nt_wait_begin` evaluates the predicate once;
  if unsatisfied it returns `STATUS_PENDING`, the syscall frame is parked
  (`ndis_nt_wait_park`), and the kernel return boundary keeps delivering ISR/DPC
  work while the callback is suspended. On signal or timeout `poll_waits` marks
  the wait ready and `ndis_nt_wait_resume` restores the parked frame with the
  real NDIS/NTSTATUS result; no success or timeout is fabricated. The kernel
  watchdog still enforces the outer callback budget, so an indefinite wait
  quarantines rather than stalling. Synchronous `nt_wait` still refuses with
  `user-wait-continuation-required` for any path that is not routed through this
  bridge. WaitAll/WaitAny, relative/absolute 100 ns timeouts, a zero polling
  timeout, notification vs synchronization events and semaphore decrement are
  honoured ([KeWaitForMultipleObjects](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kewaitformultipleobjects)).
- **netif adapter.** `net_ndis` publishes through `netif_publish_external`,
  which marks the common `struct netif` as externally owned: the kernel network
  worker keeps the copied RX/TX queues and the public netctl state record, while
  the host process owns the registry/fence lifecycle. `stop`/`quarantine` defer
  to the host's independent fence (`EAGAIN` until `MiniportHalt` completes, then
  a fenced idle proof) and never free borrowed BAR/DMA backing. Carrier/link
  state feeds f2-100 netctl.
- **Test harness note.** `tests/host/ndis/user_process_test.c` restores the
  emulated user ESP through `REG_ESP` (Linux i386 restores the user stack
  pointer from `sigcontext.esp`, not `esp_at_signal`/`REG_UESP`), so an emulated
  PUSHF/POPF stack adjustment takes effect on `sigreturn`. This is a host
  ucontext portability fix in the fixture only; the production emulation is
  unchanged.

fx-ndis continuation: the original Broadcom package's import set adds HAL
`KfRaiseIrql`/`KfLowerIrql`, `NdisSystemProcessorCount` and
`NdisUnicodeStringToAnsiString`. The HAL fastcall aliases use the existing
callback-owned [raise](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keraiseirql)
and [restore](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kelowerirql)
records, with physical timer interrupts enabled. The [processor-count query](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndissystemprocessorcount)
returns the kernel's supported UP execution topology (one CPU).
The [counted Unicode-to-ANSI conversion](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisunicodestringtoansistring)
uses caller storage at passive level. Round 8 connects the shared system ANSI
provider described below. Invalid extents, overlap and short output
storage fault the adapter rather than continuing with a truncated name.
These exports resolve imports, not package execution or traffic qualification.

Round 8 system ANSI decision (lead amendment): Microsoft
[GetACP](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getacp)
queries the operating system ANSI page, and
[NdisUnicodeStringToAnsiString](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisunicodestringtoansistring)
uses the system locale at PASSIVE_LEVEL. Resource Kit appendix A
`wrkappa_1.htm` describes one Windows code page per installation. Both supported
system locales (0409 English and 0410 Italian) select 1252, independently of UI,
profile, thread and regional-format choices. The shared private mechanism
`sdk/private/system_ansi.h` exposes that closed locale selection and the one
CP1252 table to kernel NDIS and kernel32 GetACP/text conversions. Because this
entire supported set has the same ACP, no machine-settings read is necessary;
adding a locale with another ACP requires a machine query before enabling it.
Unknown locales/pages explicitly refuse. No locale is inferred from UI text.

The table follows Microsoft's
[CP1252 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WINDOWS/CP1252.TXT),
retaining kernel32's established control-code round trips for the five undefined
bytes (81/8D/8F/90/9D). Counted UTF-16 conversion is allocation-free, accepts
embedded NULs, returns produced/required lengths, and distinguishes short
storage, malformed UTF-16 and unrepresentable characters. It makes no writes on
failure and never substitutes a character. Kernel32 retains its public Win32
replacement/short-buffer semantics over the same mapping and byte encoder.
The void NDIS export contains invalid/short/unrepresentable requests as faults
instead of continuing with a truncated or substituted adapter name.

Round 8 NT registration: Microsoft
[NdisMRegisterMiniport](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553602(v=vs.85))
explicitly retains NDIS 3.0/4.0 NICs. The upstream
[DDK definitions](https://github.com/reactos/reactos/blob/master/sdk/include/ddk/ndis.h)
give a 60-byte i386 NDIS30 prefix through TransferData, a 72-byte NDIS40 prefix
through AllocateComplete, then the existing 96/124-byte NDIS50/51 records.
Copy only the registered version's bytes, zero the absent suffix, and validate
every supplied callback against executable image sections. Version 3 uses
its 60-byte prefix even when a caller supplies a larger bounded record; do not
interpret or validate absent-version fields in that suffix. Version 3 uses
serialized Send/TransferData; version 4 adds the packet-array/return path.
The legacy NdisMSetAttributes export translates its boolean bus-master argument
to the existing owned Ex path with the default hang interval. Shutdown uses
the separate registered handler before version 5.1. Existing callback deadlines,
IRQ/DMA ownership, packet completion and hang/reset/Halt rules still apply.
Unknown versions, CO registrations and unsupported service requests refuse.

Microsoft
[NdisAllocateMemory](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550762(v=vs.85))
distinguishes ordinary nonpaged memory from contiguous/noncached DMA memory.
The legacy five-stack-word export serves ordinary pool allocations; unsupported
memory flags or address constraints return failure and a NULL output, never an
ordinary-pool pointer presented as contiguous/noncached backing. NdisQueryBuffer
uses the existing owned MDL query, with no new mapping or DMA authority.
These are versioned NT PE services, not the Win9x VxD ABI described by Resource
Kit `wrkc16_1.htm`. Original binaries still need the lead's runtime validation.

Read-only SZDD inspection of EL90XBC3/4/5 in the owner's pack identifies native
i386 PE32 images, not LE VxDs. Their import gaps add the eight-word
EthFilterDprIndicateReceive and one-word completion exports, matching upstream
[Ethernet filter declarations](https://github.com/reactos/reactos/blob/master/drivers/network/ndis/ndis/efilter.c).
They use the same owned filter handle and copied lookahead/TransferData path
already reached by the process-local macro slots. No second filter or IRQ owner
is created. Three-word NdisEqualString uses counted UTF-16 for this NT host, as
the upstream [export implementation](https://doxygen.reactos.org/d5/d85/drivers_2network_2ndis_2ndis_2string_8c_source.html)
does (the modern header macro alone is ambiguous). It and
[RtlEqualUnicodeString](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlequalunicodestring)
share a bounded reader with optional simple uppercase comparison, using CiukiOS's
existing kernel Unicode table. This is ordinal comparison, with no normalization,
multi-character folding or UI-language dependence. The table's Unicode 16 data
is not claimed byte-identical to an NT4/Windows 2000 NLS table for characters
assigned in later Unicode versions. Strings above the existing 4096-byte NT
string bound, bad extents/odd counts and wrong IRQL fault this adapter.

Round 9 private configuration uses that same NT simple-uppercase table for
ACP importer identities and counted UTF-16 NdisReadConfiguration keywords.
The retained [NDIS reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
specifies that NT ignores the requested ParameterType. Return the actual
stored integer/string/multistring/binary type, preserving counted data and
CloseConfiguration ownership. MULTI_SZ retains every embedded terminator;
conversion refuses data exceeding the existing 256-byte UTF-16 buffer, and
empty binary data is valid. This changes no runtime slot count, memory budget,
Win9x ABI or original-driver execution evidence.

The private-key continuation exposes the retained installed adapter tree through
NT NdisOpenConfigurationKeyByName/ByIndex, including implicit ancestors and
explicit empty keys. Reads no longer depend on a duplicate 32-root-value cache;
all 96 manifest records are available on demand within the same 16-handle,
32-result and 256-byte value bounds. Values, enumerated names and network
addresses retain their own handle's lifetime. NT uppercase lookup compares
counted Unicode directly with ACP identities, preserving non-ACP spellings
which case-match an installed name. Missing/over-limit nested values return
failure; malformed pointers/UTF-16, stale handles and wrong IRQL quarantine
through the existing fault boundary. See
[private key decisions](ndis-driver-pack-install.md#round-9-continuation-private-key-namespace-and-bounded-configuration-views).
This does not add Win9x services or native runtime evidence.

The omitted-subkey continuation preserves private v2 REG_NONE/REG_EXPAND_SZ
metadata, including literal environment references, and removes the descriptive
eventlog type rewrite. Neither registry type has an NDIS parameter equivalent:
the NT configuration reader returns NDIS_STATUS_FAILURE before allocating or
changing the output pointer. Unqueried metadata does not block bring-up. See
[type comparison](ndis-driver-pack-install.md#round-9-continuation-omitted-global-subkeys).
The existing supported-type conversion bounds, passive IRQL requirement,
retained-handle lifetimes and adapter containment remain in force.

The capacity continuation uses logical accessors for all 192 NDP v3 private
records, including relative/indexed keys in the appended half, and expands
the temporary conversion result to 512 bytes. All valid supported 256-byte
ACP values now fit their counted UTF-16 representation. The stored-data,
16-handle and 32-result bounds remain; allocated results and the enlarged
installed manifest consume the existing 4 MiB network reservation. NDP v1/v2
remain readable at their original extents and 96-record limit.

NT NdisReadNetworkAddress follows the
[documented conversion contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadnetworkaddress):
decode bounded hex byte pairs and discard hyphens, retaining the result until
the selected handle closes. It returns all-zero, multicast and non-six-byte
data for the miniport to validate, instead of imposing Ethernet semantics on
the configuration read. Missing/non-string, empty or malformed text returns
ordinary failure without changing outputs or consuming storage; exhaustion
returns resources. This never bypasses the six-byte/nonzero/unicast OID check
at functional startup. These are NT host-model results, not Win9x or original
miniport execution evidence.
Round 9's numeric-type continuation generalizes the retained-metadata rule to
big-endian DWORD, QWORD and resource/provider-defined registry types. Only
SZ, MULTI_SZ, DWORD and BINARY map to the four existing NT NDIS parameter
representations. Unsupported metadata reads leave the output pointer and
allocation count unchanged; initialization still validates every representable
root value. Stored type, byte order and length survive the existing package
transaction. The NT ABI and memory ceiling are unchanged.

Scalar NT QWORD INF fields now retain the same eight raw bytes as byte-list
QWORDs, including through trusted staging and SYSTEM recovery. This adds no
NT NDIS parameter representation: querying such private metadata still fails
without allocation or output changes. KWAJ stored/XOR/LZSS decoding changes
installer media input only; installed host input remains ordinary sealed data.

KWAJ LZH/MSZIP now use the same decoded staging path too. The larger fixed
history/table workspace is installer scratch allocated off the stack and freed
on every exit; it is neither resident miniport state nor a new F6 allowance.
No NT service, callback ABI or runtime qualification changes with that input
format support.

## Round 34: Infrared adapters and IrLAP (2026-12-03)

Sources and resulting decisions:

* Microsoft's [network INF classes](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/version-section-in-a-network-inf-file)
  explicitly assign IrDA devices to `Infrared`, although the network class
  installer installs them. The original, ignored `Driver/D/A0500/IRDASMC.INF`
  names class GUID `{6BDD1FC5-810F-11D0-BEC7-08002BE2092F}`, `*SMCF010`,
  `smcirda`, `ndisirda`, and `RequiredAll=MS_IrDA`. Import and sealed-package
  validation accept that exact class/GUID pair for physical/child miniports;
  a virtual Net adapter or bus package cannot masquerade as Infrared.
  The owner's extracted Windows 98 SE `inf/infrared.inf` independently
  names the same Infrared class/GUID and lists `*SMCF010` among known
  infrared devices. Resource Kit `wrkc19_10.htm`, "Using Infrared", separates
  the Infrared 3.0/IrDA 1.0 and 1.1 driver support from its transfer/DCC
  applications. Both local primary inputs were read in place; none is
  copied into tracked files.
* Microsoft's [DDInstall section reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-ddinstall-section)
  permits an undecorated install section on x86. An NT-only INF such as
  IRDASMC.INF therefore need not invent an `.NT` section. Its associated
  `.Services` section still supplies the associated kernel driver. The
  `SyssetupPnPFlags`, `DeviceID`, and `MaxInstance` entries are setup metadata,
  not executable helpers. [Wine 10.0 SetupInstallFromInfSection](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/setupapi/install.c)
  processes the explicitly named SPINST effects; the CM node supplies the
  device identity and instance here.
* Microsoft's [hardware IDs](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/hardware-ids)
  and [device instance IDs](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/device-instance-ids)
  belong to the bus enumerator. A detached co-installer capture snapshots the
  read-only CM hardware/compatible ID lists once for both views and keeps the
  package's Infrared class. ISA/ACPI/PnP BIOS/ROOT locations name that
  enumerator; the non-PCI package-key sentinel never becomes a PCI bus or
  VEN/DEV ID. For an absent device, the sealed selected ID is the known
  fallback, with an empty compatible list.
* [IrDA hardware drivers](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/irda/irda-hardware-drivers)
  specify an NDIS miniport and a separate IrLAP instance for each FIR
  transceiver. `miniport.c` offers `NdisMediumIrda` (10) for Infrared, queries
  its medium/hardware state and IrDA turnaround/supported speeds/optional
  receive BOFs, sets link speed to 9600 bps and rearms media-busy detection.
  It issues no Ethernet address, lookahead, filter or multicast OID.
  [OID_IRDA_LINK_SPEED](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff560270(v=vs.85))
  requires the initial 9600 bps and a speed previously advertised by the
  driver. Later IrLAP changes use the same serialized, bounded OID machinery.
* The public-domain [ReactOS DDK ndis.h](https://github.com/reactos/reactos/blob/master/sdk/include/ddk/ndis.h)
  fixes `NdisClassIrdaPacketInfo=2`, the `MEDIA_SPECIFIC_INFORMATION` header,
  NDIS packet OOB offsets and its media-info flag (0x40).
  The transmit packet carries the class record, `ExtraBOFs` and
  `MinTurnAroundTime`; it and its buffers live until final completion.
  Discovery uses the conservative 48 BOFs/10000 microseconds. A connected
  link uses the peer's negotiated requirements. The driver owns physical
  BOF/EOF/escaping/FCS and the existing 8237 system-DMA path.
* The GPL Linux IrDA [frame implementation](https://android.googlesource.com/kernel/common/+/a9e94ec3504ead4b87a929bc57f5aa99a6590437/net/irda/irlap_frame.c),
  [frame definitions](https://kernel.googlesource.com/pub/scm/linux/kernel/git/ralf/linux/+/9c1c01ead627bdda9211c9abd5b758d6c687d8ac/include/net/irda/irlap_frame.h),
  and [QoS tables](https://android.googlesource.com/kernel/tegra/+/1da177e4c3f41524e886b7f1b8a0c1fc7321cac2/net/irda/qos.c)
  define the XID discovery slots, little-endian device addresses,
  SNRM/UA negotiation, information sequence numbers, RR/RNR/REJ/SREJ,
  poll/final turns, UI and DISC/RD. `irda.c` implements these upper
  primitives on copied NDIS packets. Baud uses the common advertised set;
  receiver data size, BOFs and turnaround are independent directions.
  Capacity is reduced according to baud and the negotiated maximum turn.
  One advertised receive-window slot and one outstanding outgoing
  information frame provide backpressure;
  sequence numbers still wrap modulo eight. A full copied receive slot
  answers RNR, preserves unread data, and does not acknowledge lost data.
  A local secondary queues RD until the primary's poll; a primary receiving
  RD performs DISC/UA before restoring discovery speed.
  Peer timeout closes the link and returns to discovery speed; it is not
  a NIC fault. A failed or hung miniport operation still uses containment.
  Linux's [discovery state machine](https://kernel.googlesource.com/pub/scm/linux/kernel/git/ralf/linux/+/9c1c01ead627bdda9211c9abd5b758d6c687d8ac/net/irda/irlap_event.c)
  chooses a fresh remaining reply slot per discovery sequence. The host
  does likewise; a fixed device-address modulo would preserve collisions.
  The local protocol address uses the existing entropy provider when
  available, with boot timing/identity diversity otherwise, and changes on
  observing an address collision. It is not a hardware MAC address or a
  cryptographic identity.
* Linux's [ISA PnP disable operation](https://kernel.googlesource.com/pub/scm/linux/kernel/git/jic23/iio/+/1da177e4c3f41524e886b7f1b8a0c1fc7321cac2/drivers/pnp/isapnp/core.c)
  deactivates the logical device independently of its retained resource
  tuple. The private NDIS orderly-stop restore therefore restores the saved
  ISA PnP tuple with activation zero and verifies every used register,
  retaining the snapshot on any failure. Restoring a saved activation of one
  after the IRQ/DMA idle check would invalidate that proof. The existing
  audio rollback operation retains its saved-activation behavior.

The private shared ring now accommodates IrLAP's 2048-byte information field
and two address/control octets. Its layout is rebuilt with the user host;
no public syscall or package manifest version changes. Ethernet retains its
14-byte minimum, 60-byte TX padding and 1514-byte maximum. IrDA keeps exact
lengths from 2 through 2050, never enters the Ethernet netif, and is exposed
to foreign protocols at medium 10 with a zero-length lookahead header.
The two rings add 17,408 bytes of frame storage per host. The IrLAP scratch,
retry and receive buffers, and the miniport's copied RX buffer, reside in
the existing accounted native/member allocations; no frame-sized temporary
is placed on the small kernel stack and no memory quota is increased.

Functional admission requires a real, validated incoming discovery/connect
request and the final completion of its outgoing response. No peer is an
idle observation, with no attempt marker or fault. Ethernet ARP and a
software copy are not IrDA evidence. Host fixtures cover authored IrLAP
frames and the production miniport/ring/OOB/admission path; the original
SMC INF is an ignored-input importer test, not execution of its binary on
hardware. IrLMP/IAS/TinyTP/IrCOMM and file-transfer applications are separate
upper layers and are not claimed by this IrLAP implementation.
