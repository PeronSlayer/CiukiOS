# Windows 98 NDIS 3 full-MAC host

Round 34 implements a separate MAC registration, adapter and binding engine
in `src/kernel/ndis/fullmac.c`. MAC callbacks are not miniport callbacks:
the MAC supplies OpenAdapter, CloseAdapter, Send, TransferData, Reset,
Request, QueryGlobalStatistics, AddAdapter, RemoveAdapter and UnloadMac.
Its MacMacContext, MacAdapterContext and MacBindingHandle remain distinct.

Current continuation: [part 10](#part-10-system-vm-boundary-and-memory-space-resources)
adds memory-space resource projection, complete callable-vector validation
and independent VM/socket revocation and drain. The actual native System VM owner, including
its virtual PIC and callable Win9x PM/DOS reflection, remains unimplemented.

## Service-site instruction boundaries

The original-media census exposed byte sequences resembling unsupported
services inside ordinary instruction operands. The previous bytewise
`CD 20` search could rewrite a ModRM byte or displacement and reject an
otherwise usable driver. The existing instruction decoder follows
[Intel SDM Volume 2A, chapter 2](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
for instruction, ModRM, displacement and immediate lengths. `vxd.c` now
uses it for both service-site discovery and direct-branch references.
Loaded LE objects are 32-bit BIG objects; real VxDcall/VxDjmp pairs consume
six bytes, including the service DWORD. Unknown bytes keep the conservative
one-byte fallback. This is a linear boundary sweep, not a proof of reachable
control flow or a general detector of executable-section data. No service
ID or driver name is whitelisted. Authored operand fixtures verify that
conversion preserves these bytes while real links remain converted.

## Sources and ABI decision

Research checked on 2026-12-03:

* The original Microsoft Windows 95 DDK [network-driver introduction](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2D14.HTM)
  explicitly describes both full MAC and miniport models. Its [Windows 95 /
  Windows for Workgroups differences](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2D16.HTM)
  specify stdcall, dynamic load/unload, CM assignment and adapter creation
  before protocol binding. This is original Microsoft DDK text in a mirror,
  not the unavailable Windows 98 DDK download.

* Microsoft's [NDIS version table](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/overview-of-ndis-versions)
  lists Windows 98/SE and the Windows 98 DDK, and records the removal of
  full MAC support in Windows XP. A Windows 98 adapter VxD cannot therefore
  be treated as an NT miniport with a different executable header.
* The original [Windows 98 DDK download](https://download.microsoft.com/download/win98se/install/gold/w98/en-us/98ddk.exe)
  and the Windows 95/NT DDK mirrors were unavailable through the research
  network tools. No claim is made to have read the unavailable DDK text.
  The original owner's Windows 98 SE `NDIS.VXD` was instead checked for the
  actual service ABI, against the independently published interfaces below.
* The historical upstream [w32api `ndis.h`](https://chromium.googlesource.com/external/github.com/zephyrproject-rtos/picolibc/+/7cadc91d9843048a161fea8469ffc2508b226a5b/winsup/w32api/include/ddk/ndis.h)
  defines `NDIS_MAC_CHARACTERISTICS` and its callbacks. The checked revision
  is 7cadc91d9843048a161fea8469ffc2508b226a5b, blob
  2e61beaa1c69e8cff8b60a400e552b6578b235c0, Public Domain. The modern
  [ReactOS `ndis.h`](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/ddk/ndis.h)
  was also checked for common NDIS types; it no longer defines the full-MAC
  table. [ReactOS `40stubs.c`](https://doxygen.reactos.org/dc/d25/40stubs_8c_source.html),
  identified there as 0.4.17-dev-966-gf06eace, declares the six-argument
  NdisRegisterAdapter, NdisDeregisterAdapter/Mac and Open/Close completions.
  These functions are **unimplemented** in ReactOS: no functioning full-MAC
  engine was available to port from that file.
* [Microsoft NdisTransferData](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff554816(v=vs.85))
  documents the opaque receive context, destination packet/buffer ownership,
  sync versus pending completion and offset/length rules.
  [ProtocolTransferDataComplete](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff563259(v=vs.85))
  explicitly permits completion before TransferData returns. The implementation
  keeps the callback result and the completion indication separately.
* Microsoft's [ProtocolReceive reference](https://learn.microsoft.com/en-us/previous-versions/ms865904(v=msdn.10))
  says header/lookahead addresses are valid only in the receive callback,
  packet size excludes the header, and the lookahead may contain the whole
  packet when its length is at least PacketSize. That page describes CE 3.0;
  it is used only for the common documented NDIS receive contract, together
  with the desktop NdisTransferData reference above. It is not evidence for
  Windows 98 loader or Configuration Manager behavior.
* Microsoft's Win95-era CONFIGMG appendix in [US5748980](https://patentimages.storage.googleapis.com/1d/d5/01/7ac9be47ac0546/US5748980.pdf#page=117)
  describes the legacy MEM (16-byte), IO (12-byte), IRQ (8-byte) and DMA (4-byte) resource payloads. Its
  I/O alias discussion permits Alias 0 for no aliases, with Decode ignored;
  it does not supply numeric legacy IO_DescFlags definitions. Microsoft's
  published [cfgmgr32.h compatibility definitions](https://github.com/tpn/winsdk-10/blob/master/Include/10.0.16299.0/um/cfgmgr32.h)
  explicitly distinguish the old 16-bit CONFIGMG IRQ polarity: bit 1 set
  means level-triggered, whereas modern 32-bit CONFIGMG uses it for edge.
* [Linux's x86 ISA DMA implementation](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/include/asm/dma.h)
  documents the two controllers, reserved channel 4, 24-bit subordinate DMA
  limit, and cascade mode 0xC0 passing DREQ/DACK arbitration. These operations
  corroborate the original NDIS.VXD's actual ISA master-channel sequence.
* [Microsoft's desktop shutdown-handler contract](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550533(v=vs.85))
  calls registered handlers on terminal system shutdown at PASSIVE_LEVEL
  for ordinary requests. Shutdown is separate from Halt and standby.
  [NdisReadEisaSlotInformation](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff554540(v=vs.85))
  returns FAILURE on a non-EISA adapter; absent EISA/MCA buses are actual
  failure responses on the current PCI/ISA profiles.

The original media input is ignored, read-only and never redistributed.
`build/codex/r33/f/win98se/ndis.vxd` has SHA-256
`3b44128049834a9335b1c4fcc7a7f3c49741dda077ffe5501d2c9d3604fbced9`.
Its DDB service 0028:0033 takes six 32-bit stack arguments and validates a
minimum characteristic length of **54 bytes**. It reads Name.Buffer at
offset 50. Consequently the Win9x structure uses two-byte packing:
version bytes at 0/1, Reserved at 2, ten function pointers from 6, Name at
46. The NT/ReactOS structure has 56 bytes with Reserved at 4 and must not
be passed unchanged. Service 0035 also takes six arguments. IndicateReceive
003D takes eight, including the output status pointer before the binding.

The media's QueryPacket/QueryBuffer/GetNextBuffer implementations also
establish that a Win9x packet's private prefix has head/tail at 8/12,
total length at 4, buffer count at 20, and valid-count byte at 28. A Win9x
buffer has next at 0, mapped data at 4 and length at 12. It is **not** an
NT MDL. The native bridge constructs these actual packet/buffer layouts.
The original CM2NDIS3 builds its packed callback table on the stack before
RegisterMac at object 1 offset 1B63. Its OpenAdapter at 22A0 returns with
`ret 36`, and RemoveAdapter at 3050 with `ret 4`. These original Win9x
callbacks use stdcall, despite missing DDKAPI annotations on those two
historical w32api typedefs. The isolated dispatcher follows the measured
stdcall behavior.

Every one of the 41 original NICs has dynamic module type 0x38000. Their
DDB control procedures all dispatch Device_Init 1 and Dynamic_Device_Init 1B
to the same real initialization wrapper. CM2NDIS3 at 1:29 targets 1:0 for
both; ELNKII at 1:17F9 targets 1:17D0; EPRO at 1:2139 targets 1:2110. The
dynamic loader therefore sends 1B/1C, rather than inventing the static boot
phases. The converter now passes EBX = 0 as explicitly absent VM context,
removing the old zeroed-memory "System VM" identity and its relocations.
The NIC initialization wrappers call DriverEntry(NULL,NULL) without using
that value. A VM-dependent control routine still needs a genuine provider.
Static VxDs parse for inspection but conversion explicitly refuses with
`vxd-static-boot-provider-required`. Microsoft's original
[Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
describes their three separate critical/device/init-complete boot phases;
the dynamic 1B callback is not substituted for those phases.

## Ownership and execution

Every host has its own engine, generation, wrapper and dynamically allocated
MAC/adapter/binding records. The bookkeeping uses the existing quota-charged
host store, and foreign scratch/opaque handles use the host pool. There is
no additional fixed binding/operation count. Closed handles remain tombstones
until the fenced host is destroyed, so a late completion cannot identify a
new binding through a reused handle within that host lifetime.

Every callback is queued through the isolated host and collected by a
kernel-owned token. Open publishes its owner before the callback can run.
An operation either returns an immediate refusal without ownership, or
returns PENDING and delivers exactly one completion to its upper edge,
including when the MAC returns synchronously. A driver completion is legal
only for the outstanding operation, its binding/adapter and packet/request.
Wrong-owner, duplicate and unowned completions quarantine the host. A pending
completion received before the callback returns is retained until its return
is known. A completion alongside a non-pending return is a double result.

Close first stops new submissions and drains accepted work on that binding,
then invokes the MAC's CloseAdapter. A failed close restores the open state.
Reset belongs to the underlying adapter, so submissions through its other
bindings see RESET_IN_PROGRESS until completion. Adapter/MAC deregistration
cannot discard live bindings or work. Orderly stop closes bindings, invokes
RemoveAdapter and UnloadMac and requires the driver to deregister each;
fenced fault cleanup releases records without calling foreign code.

## Native bridge

`fullmac_native.c` installs the engine before the converted VxD's DriverEntry,
then calls AddAdapter and opens the MAC for the native network binding.
Startup offers the Windows 98 medium enumeration and retains the MAC's
selected index. It obtains real medium, frame/total sizes and link-state
responses, plus the Ethernet, Token Ring or FDDI address OIDs for the
selected LAN medium. Ethernet receives its own native packet filter and
lookahead; the control open on other media keeps a zero filter.
The full-MAC startup OIDs were corrected to packet filter 0001010E and
lookahead 0001010F, matching Microsoft's [packet-filter](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/oid-gen-current-packet-filter)
and [lookahead](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/oid-gen-current-lookahead)
contracts and the existing miniport implementation. An unsupported/failed mandatory operation leaves the adapter
failed; registration itself never counts as functional network evidence.
The existing installed-adapter functional packet/ARP bring-up remains the
netif's acceptance step. The miniport structure's state/address/carrier
fields report this bridge's results to the existing installed worker; its
miniport callback table is not used as a substitute for the MAC callbacks.

Transmit copies a channel frame into a Win9x packet and buffer. The MAC owns
it until its synchronous result or CompleteSend, then the original ring token
completes. Receive copies full lookahead immediately. A partial lookahead
reserves a nested TransferData while the MAC receive context is valid,
parks the indication continuation and dispatches the callback at the nested
host depth. Its kernel-owned result is cached until the engine consumes it.
Synchronous and pending transfers both retain only owned packet/buffer memory;
the header is copied before the indication returns. Oversized lookahead never
enlarges a frame: the bridge copies exactly PacketSize bytes of payload.

The protocol binding engine publishes the running MAC as a real lower
adapter. Every protocol open calls the MAC OpenAdapter separately and retains
its distinct MAC binding handle; it does not share the netif's open. Open and
Close complete asynchronously through ProtocolOpenAdapterComplete and
ProtocolCloseAdapterComplete. Send copies a protocol's NT MDLs into owned
Win9x buffers and retires the original protocol packet only after its MAC
completion. Request and Reset retain their binding owner. Indications target
the receiving MAC binding, copy packet bytes before queuing ProtocolReceive,
and keep the copy for that callback's TransferData. Status callbacks likewise
target one binding. NDIS 3 protocols without a PnP Unbind callback still close
their lower MAC binding during adapter removal. Failed close restores the
open. Pending opens which finish during removal are included in unbinding.

The converted VxD imports distinct `CiukiVxdNdis*` mediation names for
0028:0031–0041. They enter `ndis_fullmac_service`. An unreferenced private
thunk remains a trap until needed. Other implemented VxD-specific wrappers
cover ANSI configuration, 32-bit physical allocation limits, Win9x buffer
allocation/free, buffer chaining/unchaining, QueryPacket/QueryBuffer,
packet copying, GetFirstBufferFromPacket, QueryBufferOffset, timers, stall,
interrupt registration/removal/synchronization, EqualString, error logging
and MapIoSpace. NT packet and MDL operations retain their existing layouts.

Original-media service inspection also established:

* 000C/000D use a 12-byte timer: handle at 0, callback at 4, context at 8.
  The callback takes `(0, context, 0, 0)` at DPC level. SetTimer leaves an
  already active timer alone; CancelTimer cancels queued/armed work and
  clears the object before reporting the cancellation byte.
* 000F takes ten arguments. The ISR returns a Boolean in AL and takes one
  interrupt-context argument; the deferred handler takes that same argument.
  Registration uses the existing owned IRQ provider and CM grant. Removal
  waits for an active callback; SynchronizeWithInterrupt dispatches its
  Boolean-returning callback at the virtual DIRQL and restores the caller's
  IRQL and trap frame after the nested return.
* AdapterInformation has two-byte packing: DMA channel DWORD at 0, master
  indicator at 4, activation callback at 6, AdapterType DWORD at 10, port
  count at 22, and 12-byte port descriptors from 26. Bytes 5 and 14–21 are
  retained opaque in this implementation; width/speed/port labels previously
  inferred for this structure were incorrect.
  All port grants are checked before output publication. Activation is an
  actual nested three-argument call `(adapter, adapterContext, firstDWORD)`;
  its status becomes the RegisterAdapter return value. A registering
  adapter already owns that handle for interrupt and mapping operations.
  Original object 4:B2C0 activates first, then calls A4FE when Master is set
  and AdapterType is Isa (1). The latter claims the real assigned channel,
  programs cascade 0xC0 and unmasks it. The host now uses the owned sysdma
  provider for that grant, without creating a subordinate map buffer.
  Metadata is copied before activation, so the caller's stack pointer does
  not become a lasting resource description. Every cascade is masked and
  released/quarantined even without a buffer. Cascade use permanently
  prevents orderly ISA retirement: masking alone is no independent proof
  that a bus-master card is idle. Such backing remains quarantined.
* 0042 at object 4 offset 0510 compares NUL-terminated ANSI Buffer fields,
  ignoring descriptor counts, with ASCII-only a..z case folding.
* 0045 at object 4 offset BA80 is cdecl with three fixed DWORD arguments and
  following error-value DWORDs. Logging validates the adapter and reads
  bounded chunks of guest varargs.
* 0046 at object 1 offset 3680 is the five-argument full-MAC MapIoSpace
  `(Status, VirtualAddress, Adapter, Physical32, Bytes)`, with `ret 20`.
  Its result comes from the existing owned MMIO mapping provider. The older
  census label C_MapPhysToLinear did not describe this entry's actual ABI.
* 0043 at 4:B490 takes `(Adapter, Context, ShutdownHandler)` and writes the
  two shutdown fields; 0047 at 4:B4B0 removes them. The old census labels
  NetAddressStringToBinary/C_HeapFree were incorrect for this original.
  Callbacks are validated and retained per adapter. The actual terminal
  power barriers call the private native scheduler before the network
  fence; physical team members and IM instances each receive their own
  callback once. A shared bounded wait quarantines a hung host. Standby and
  ordinary adapter Disable do not invoke these callbacks, and successful
  Shutdown neither unloads the driver nor claims DMA idle.
* 0048/0049 at 4:AE10/AEB0 each pop 20 bytes and use five arguments, with a
  single DWORD physical address. Allocations use real pinned owned pool
  runs and enable the actual claimed PCI function only after pinning.
  ISA allocations retain a 24-bit address bound. A failed enable rolls
  back the new pin/allocation; a failed unpin retains its ledger record.
  Full-MAC ownership is validated directly, without miniport attributes.
* 0022 at 1:2F60 returns page-sized `{Physical32, Bytes}` pairs and a count,
  through three arguments. It now translates only owned pinned pool ranges.
  004A at 1:3620 uses a packed 19-byte DMA description (DWORDs 3/7/11/15),
  five arguments and the default copied AdapterInformation channel when
  ChannelSpecified is false. Subordinate DMA uses the existing real 8237
  provider/map buffers, with explicit Win9x buffer conversion for 004B/004C;
  004E masks/releases that channel. The existing IrDA slave path remains
  distinct from full-MAC cascade arbitration.
* 0012 at 4:9F8D copies counted ANSI filename bytes and pops 20. Its wrapper
  converts that actual string ABI and calls the existing package-owned file
  provider. No unrestricted filesystem or DOS System VM is synthesized.

Service 0056 has no verified public name. At object 4 offset 9760 it is a
cdecl seven-argument routine `(Status, WrapperConfigurationContext, Buffer,
CONFIGMGType, Capacity, Written, Needed)`. Its internal enumerator at 9400
copies fixed 16-byte prefixes of Win9x CONFIGMG allocated resource records;
the outer function clears Written and Needed to zero, including after the
internal call. It fails on an invalid configuration context. The original
CONFIGMG.VXD service 0033:0022 copies that stored descriptor payload; modern
NT cfgmgr32.h descriptors have different field offsets and cannot replace it.
The private alias `CiukiVxdNdisService0056` preserves the known stack/count
contract and serializes source-backed assigned MEM/DMA/IRQ descriptors.
Short IO/DMA/IRQ records are zero-padded to the original consumer's 16-byte
copy size; the specification does not define those padding bytes. Assigned
request masks are zero and the IRQ allocated mask selects the actual line.
All matching records are validated before any output is written; capacity
limits copy whole 16-byte entries, while the outer counts stay zero as in
the measured original. No matching resource is actual success. Ordinary I/O records now serialize the original 12-byte IO_DES, padded
only for the consumer's 16-byte copy. The owner's original CONFIGMG.VXD
object 9:0F68–107F initializes the flags word to zero, then supplies
alias/decode 4/3 for ten address bits, or 0/0 for sixteen. PCI.VXD
object 3:138E–142F uses flags zero and alias FF for positive decoding.
Microsoft's [LogConfig reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-logconfig-directive)
corroborates alias multipliers 4/16/0/FF for 10/12/16/positive decode;
the twelve-bit high-address mask 0F follows from that multiplier and
the legacy alias/decode relationship (an inference from the two sources). The serializer
checks every matching record before copying any output. Port base/end must fit
the actual WORD fields. Part 10 projects memory-space IOConfig allocations
to the existing legacy MEM_DES (see the compatibility decision below).

Read-only media hashes used for this ABI comparison:

| Original | SHA-256 |
| --- | --- |
| CONFIGMG.VXD | `3bb1d446e1e3f437708ddb5359dab4e14a5fcdf1354bd828ada2e3ca045b9736` |
| ISAPNP.VXD | `3318ace4f1d81479699b7ac123cbc8bea5ba1e3454eae8d4e037b0a8e2930f37` |
| PCI.VXD | `a9268f51f5a486817f5484686398215b3600c8eb3608773195ea05ecfacb303d` |

## Protocols on other media

NdisOpenAdapter negotiates the caller's media array, as [Microsoft documents](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisopenadapter).
An Ethernet bootstrap no longer blocks Token Ring, FDDI or another MAC
from reaching its protocols. The binding advertises the actual selected
medium. Each receive retains the MAC's exact header length, including
source routing or a zero-length header. Both nested MAC TransferData and
the subsequent protocol TransferData copy from the payload after that
header. Foreign frames use pool allocations bounded by the reported
OID_GEN_MAXIMUM_TOTAL_SIZE and available host memory; they do not pass
through the native Ethernet ring or inherit its 1514-byte bound. The
existing native IP stack still consumes Ethernet; no Token Ring/FDDI
Ethernet translation is claimed.

Other-media protocols load while packet admission is waiting. A copied
actual receive followed by a final outgoing protocol Send completion
passes that same admission; registration, OIDs and a pending send do not.
No peer leaves the host waiting without a durable failed attempt. Disable
first stops new protocol submissions, unbinds and closes their real MAC
opens, and drains accepted operations. Enable republishes the same actual
medium. This administrative pause does not release resources; device
removal still requires Close/Remove/Unload and the independent fence.


## Evidence and remaining work

`tests/host/ndis/fullmac_test.c` exercises the packed registration, adapter
and binding lifetimes, all callback families, synchronous/pending/early
completion, wrong-owner/duplicate faults, close draining, reset across two
bindings, allocation rollback and growth beyond 64 opens. The core passed
ASan+UBSan with the session-only leak-check override required by the sandbox;
the tracked runner retains `detect_leaks=1`.

`fullmac_native_test.c` uses the real core, binding engine and packet rings.
It covers startup OIDs and mandatory-query failure, native TX/RX, nested
synchronous/pending TransferData, oversized lookahead, timer/stall/interrupt
object ABI, synchronized callback return, pending IRQ removal, real adapter
activation success/failure and activation-before-cascade ordering, raw
MEM/DMA/IRQ 0056 serialization, shutdown registration/callback-once, and two
distinct protocol MAC opens with
asynchronous open/close/send/request/reset, targeted receive/status and NDIS 3
removal. `r34_fullmac_services.inc` verifies actual service dispatch for
Win9x packet/buffer allocation, chains and copies, ANSI configuration/string
ABI, real shared-memory/slave-DMA/physical-unit services, no-bus responses
and invalid cyclic chains. The sysdma model covers cascade channels with
no buffer, and the kernel-provider fixture proves a failed unpin preserves
the pin identity and backing. The native integration fixture covers
physical/member/IM shutdown once and bounded hang quarantine. Session host runs use the authorized
`detect_leaks=0` override; tracked runners keep `detect_leaks=1`.

Original VxD execution, hardware IRQ/DMA and functional packet evidence are
separate from these host models. Remaining implementation includes the required PC Card/System VM
providers described below; part 10 adds the memory-space IOConfig
compatibility projection for 0056. VxD protocol entry ABIs and other unimplemented
VMM/VPICD calls remain separately identified by actual imports.

The corpus attempts every import-served NIC through the production NT-image
loader and code seal. All **39 of 39** now prepare their entry/control paths.
The earlier whole-object sweep refused all 39 in executable-object data
(ELNKII at 2E18, CM2NDIS3 at 48B0). Converted LE images now use bounded
recursive control-flow discovery, rooted at the actual entry/exit. Direct
CALL/JMP/conditional branches retain their real instruction boundaries.
Computed near CALL/JMP and RET trap before transferring; their actual target
is prepared through the same walker. Callback dispatch also prepares the
actual entry before delivery. Thus callback tables and arbitrary inline
data need no speculative decoding or suffix exclusion. Flag and INS sites
retain the existing mediation. NT PE drivers retain their existing sweep.

This follows [Intel SDM Volume 2](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
chapter 2 and CALL/JMP/RET/INT3/PUSHF/POPF/IRET: indirect effective addresses
use the pre-CALL register state, CALL pushes its true return, and RET adds
its optional immediate after popping. Original instruction bytes are
retained for each control trap; the whole patched instruction is immutable.
Only bound import targets captured in kernel-owned storage and the exact
trusted dispatcher return are accepted outside owned driver images. A
writable IAT cannot authorize another target. The snapshot is quota-charged
and released on load failure or orderly image retirement.

Discovery allocates temporary image-bounded visitation and pending-root
storage; malformed/overlapping instructions and allocation failures refuse
without patching the failed path. New sites publish only after complete
validation. Site records grow beyond the initial inline allocation using
the same allocator and release at retirement; actual allocation failure
replaces a fixed control-transfer count limit. Entering a protected operand
or changing the prefix interpretation of an existing site refuses without
patching. INS preflight includes the complete control instruction, before
any port input. Every protected-store resume rechecks its actual continuation;
an imported call retains its return per callback depth so an import's code
write cannot expose an unprepared return path. Neither physical IF nor DMA
ownership changes. CPL3 isolation and the watchdog remain the containment;
disassembly is not a proof of arbitrary x86 program behavior.

Authored graph fixtures cover callback/table targets, actual virtual flag
operations, stdcall cleanup, import-target forgery, code writes, unknown
targets, instruction overlap and allocation rollback. The original census
compares every loaded byte with an independently relocated conversion:
only actual trap bytes and bound IAT entries may differ. No original VxD
was executed by these tests. Original DriverEntry/Add/Open, later callback
paths, timing and IRQ/DMA/packets remain lead runtime evidence.

Repeated LE source fixups now become one PE HIGHLOW entry per absolute
operand, as Microsoft's [PE base-relocation specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-reloc-section-image-only)
requires each application to add the image delta. Distinct overlapping
operands fail conversion. An authored duplicate-source fixture loads at
a different image base and verifies the pointer was relocated exactly once.
This removes the relocation-table failures of MHZC92 and XPSNDIS but does
not resolve their code/data scanning failures.

The current import census has 275 LE files, 267 parsed, 41 NIC VxDs (all 41 full
MAC), and 39 with every required import served. No required 0028 NDIS service
remains unbound. The two remaining NIC import sets are:

* OTCETH: 0001:0003, 0001:0044, 0003:000D, 097C:0000, 097C:0001.
* SPENDIS: 097C:0001.

The private VM provider needed for those actual imports is
`system_vm(context, hostGeneration) -> ownedVMHandle`,
`irq_to_vector(context, vmHandle, irq, &vector)`, and
`pm_vector(context, vmHandle, vector, &selector, &offset)`, backed by actual
System VM/PIC/protected-mode state and its lifetime. Get_Sys_VM_Handle
returns EBX; Get_PM_Int_Vector returns CX:EDX. Their register convention
cannot be replaced by an NT stdcall scalar alias. PCCARD 097C:0000/0001
also require the actual PC Card provider and their verified original
register ABI. A token or null vector is not an implemented provider.
These are NIC-required gaps; other non-NIC VxD protocol-host imports are
listed separately by the corpus inspection and are not prerequisites for
the 39 NIC import bindings above. Memory-space I/O conversion, code/data
discovery and the missing providers remain actual implementation gaps even
when an import set is served.

## Register-provider boundary

`vxd_provider.h` now defines the concrete private interface to the actual
VM/socket owners. Before `ndis_native_prepare`, that owner attaches a pinned
`ndis_vxd_provider` through `native.memory.vxd_provider`, using the same host
generation. `ntimage_user_platform` retains it. Its `owned(context,generation)`
must prove the live registry/VM/socket lease before and after each operation;
the record/context remains valid through fencing and retained backing. It
must be reacquired on restart. The default is absent: no actual PC Card
socket/Card Services owner or designated System VM provider is implemented
in this worktree. Consequently the original census remains 39 import-served,
not 41. This adapter does not invent the missing subsystem.

Available register services use the `CIUKIVXD` private resolver namespace,
separate from NT stdcall exports. Conversion retains the six-byte INT20 pair
without an erroneous HIGHLOW relocation on its service DWORD. Graph
preparation traps the first byte; dispatch stages register results and
publishes them only while the same owner remains live. A VxDjmp preflights
its real return before invoking the provider, then performs its tail return.
Missing/stale owners retain the ordinary named import refusal or fault
containment. Neither a synthetic VM handle nor a fixed PIC mapping is supplied.

The original Microsoft [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapters 21, 29 and 37, establishes EBX for Get_Sys_VM_Handle, EAX IRQ/EBX VM
to EAX vector for VPICD_Convert_IRQ_To_Int, and zero-extended ECX selector /
EDX offset with ZF indicating the real reflection handler for Get_PM_Int_Vector.
The provider must supply those actual VM/PIC/protected-mode values. Modern
NT vector/handle APIs are not substitutes.

Read-only inspection of the original PCCARD.VXD service table (object
1:00D8) establishes service 0 at 1:0234: EAX version, CF clear. Service 1
at 1:023B passes AL function, DX client, ESI callback, CX packet size and
EBX packet to Card Services; it restores DX/CX while retaining their upper
halves, ESI/EBX and returns EAX status with CF set on a nonzero status.
Original Compaq's published [US5864710 source appendix](https://patentimages.storage.googleapis.com/01/e2/fb/cb1e3b6a5e9849/US5864710.pdf#page=119)
independently shows RegisterClient and tuple/configuration calls using that
register ABI. The owning socket provider must validate every guest buffer,
implement actual CIS/configuration operations and own async registration /
callback delivery. `NdisReadPcmciaAttributeMemory` alone cannot supply this.

The graph fixtures exercise all five adapters, live/stale/revoked owners,
partial-register preservation, real ZF/CF conventions, inline and tail service
traps. An authored LE model also loads through the real converter/resolver
with an attached provider model, proves the service DWORD was not relocated,
and refuses the same import after that owner is revoked. These are models;
they do not establish original-driver or real VM/socket execution.

Original media identities used for the register comparison (ignored inputs):

| Original | SHA-256 |
| --- | --- |
| PCCARD.VXD | `48efd6bec99b9ec337e0f8fc3977bfa5cc0925fe7440ff43af3fbb11535f8b24` |
| OTCETH.VXD | `cd4b34e2700b6c54efc5e26b5a5b6a8fc4e8e7fd2433c275f7a48fd6acd4ee20` |
| SPENDIS.VXD | `622691c85d6110cda5e26232cf9b58773b6f904356d8aeba45716027694d035a` |

## Part 8: segment and owner integration rules

The [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
Volume 2 CALL/JMP/RET and Volume 3A chapters 3 and 5, requires the effective
address segment, descriptor limit and destination code selector to be checked
before a mediated transfer changes its stack or registers. The production
host installs GDT 1B (flat user code), 23 (flat user data) and, when its TIB
exists, 4B (8 KiB user data at that TIB). These same descriptors can be
loaded into GS: a GS prefix alone is not an unsupported addressing mode.
Far direct/indirect calls, jumps and returns between the installed flat
user code segments must retain their actual two-slot far return frame.
Kernel selectors, null selectors and absent LDT entries cannot authorize a
transfer. An unowned selector still follows ordinary fault containment.
Readable user descriptors accept their architecturally valid RPL aliases.
Far CALL/JMP enforce RPL <= CPL and retain CS.RPL = CPL; far RET requires
the return RPL to be CPL. An EBP-based operand defaults to SS unless an
explicit segment prefix overrides it.

The owner's Resource Kit `wrkc28_10.htm` and `wrkc25_1.htm` put native
Windows applications and system processes in the System VM, with DOS VMs
separate. Selecting an arbitrary existing DOS VM would violate that model.
The original [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
Get_PM_Int_Vector and VPICD_Convert_IRQ_To_Int, additionally requires a live
per-VM interrupt table and PIC state; default PM vectors point to executable
reflection code. A zero vector or an assumed PIC base is insufficient.
The native System VM owner must publish that actual state before it can
be leased by this host. The PC Card socket implementation remains in
`wt/cardbus`; its `pcc_dev`/`pcc_state` interface owns real tuple, window,
configuration, IRQ and removal operations. The NDIS side must bind to those
owners with independent owner generations and a host-generation lease,
including callback cancellation/drain before releasing their contexts.

`vxd_backend.h` is that private owner API. `ndis_vxd_backend_open` copies the
owner interfaces and acquires their leases; its VM functions read the pinned
live `v86_pic[2]` and 256-entry PM table, including the real reflection bit.
Its Card Services functions call the pinned socket owner and recheck its
insertion generation on return. A stale VM does not hide an independently
live card owner, or vice versa. A present callback function alone no longer
makes an import available when its actual owner has been revoked.

The lead's join sequence is:

1. The System VM owner publishes `ndis_vxd_vm_owner`. `acquire` returns its
   actual guest-visible control-block handle, live programmed PIC pair and
   callable PM-vector table. It retains all three until `release`, validates
   its own and the host generation in `owned`, and updates PIC/vector state
   under UP IRQ exclusion. `callable` must prove the live descriptor, owned
   executable target and actual reflection continuation. All 256 vectors
   need such targets, including unhooked vectors. `revoke` stops VM work
   publication; `drained` proves that its client/reflection work has finished.
   This does not select a DOS application VM as the System VM.
2. The PC Card bridge publishes `ndis_vxd_card_owner` for the installed NIC's
   specific `pcc_dev` insertion. Its context retains that device and the
   native host's mediated guest-memory/callback transport. `services`
   implements the original AL/DX/ESI/CX/EBX packets and client/event lifecycle
   using `pcc_get_tuple`, configuration, window and IRQ calls on the port.
   A global `pccard_generation()` counter or `pcc_dev_present()` check alone
   cannot retain a removed device or prove callback drain.
3. Before `ndis_native_prepare`, open kernel-owned `ndis_vxd_backend`
   storage with the host generation and the actual available owners, then
   assign `native.memory.vxd_provider = &backend.provider`. The binding
   refuses overwrite while any lease remains pinned. Both initial module
   preparation and subsequent module loads inherit that same provider.
4. Pre-entry rollback, ordinary/fault host fencing and orderly ISA stop
   revoke the binding. VM and card `revoke` must be idempotent and IRQ-safe:
   prevent new callbacks/reflections and cancel queued work. After the host
   is fenced and no service is in flight, its worker calls
   `ndis_vxd_backend_close`.
   `drained == false` retains **both** owner leases and requires a later
   close; it never frees a context still reachable by a callback. Only a
   proven drain of both owners allows card release followed by VM release.
   Restart opens a new generation and acquires fresh owners.

A failed open can also retain leases: if a successful VM/card acquire is
revoked before publication and its work has not drained, `open` returns zero
with the backend revoked and pinned. The caller must retry `close` on that
same storage before freeing it or opening another generation. A fault with
unproved device/CPU fencing retains the backend with the host's retained
backing. Do not clear/free owner storage merely because the user task died.

No current caller designates/publishes the native System VM view, and this
branch does not contain the port's Win9x Card Services packet/client bridge.
The backend and native lifecycle plumbing therefore do not change the
original-media count from 39/41. The tests use owner models and the actual
PIC register implementation, not a real System VM or socket execution.

### Original IOConfig and protocol ABI observations

The original owner's `SETUPX.DLL` 4.10.2222 (SHA-256
`62a091c4c95e9e59d581d2565118f5c53a2b33a582ff065be9808ee90ea002a9`)
was extracted temporarily from `BASE4.CAB` for read-only inspection. Its NE
segment 4:4BD2 selects IOConfig, and 4:4CCA–4F19 builds a resource of type
2, a 12-byte IO header and 12-byte ranges. Allocated/header base/end are
WORDs; the range flags remain zero. At 4:4EFB–4F01 the second colon is
checked and the remainder is skipped; no M flag or wider address is stored
by that path. The earlier CONFIGMG.VXD ISA/PCI builders likewise do not
establish such an encoding. Microsoft's modern
[LogConfig M syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-logconfig-directive)
and [IO_DES](https://learn.microsoft.com/en-us/windows/win32/api/cfgmgr32/ns-cfgmgr32-io_des)
use a different, wider representation. They cannot establish a numeric flag
or extension for the legacy 0056 consumer. No guessed flag, truncation of
an assigned memory address or conversion to an I/O-port grant was added.
The memory-space 0056 conversion remains unresolved. This observation is
about this original SetupX path, not a claim that all Windows 98 resource
APIs behave identically or that memory-mapped hardware is unsupported.

Original NDIS.VXD 4:E020–E137 implements service 0029 with four stack
arguments (`ret 16`). It checks a version of at least 030A, uses 006A as
its characteristic-size reference, copies the supplied table, and reads
its Name.Buffer at **003E**. These differ from the NT protocol registration
layout in `binding.c`, whose Name.Buffer is at 0034. Service 002B at
4:E180 uses eleven stack arguments (`ret 44`) and accesses a packed ANSI
name's Buffer at offset 4. Consequently a mere two-byte packing adjustment
of the NT protocol structure would also be incorrect. The original
[Windows 95 DDK network introduction](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2D14.HTM)
distinguishes the full-MAC and miniport interfaces. The VxD protocol-host
characteristics, open block, request/packet callbacks and binding to the
full-MAC lower edge still required their own ABI implementation at part 8.
Part 9 below supersedes that implementation gap; original protocol execution
and its other imported VMM services remain separate runtime work.

## Part 9: protocol table translation

The original NDIS.VXD supplies its own primary-source cross-check: object
4:E7D0–E92D translates the NT PELDR protocol registration into the table
consumed by the VxD service at E020. In that translated table, the ten
ordinary callbacks are at 06–2A, Bind/Unbind/Unload at 2E/32/36, the ANSI
name at 3A (Buffer 3E), ReceivePacket at 42, PnP at 46, four reserved words
at 4A–56 and the four CO callbacks at 5A–66. Its size is 6A. This establishes
the fields independently of the NT structure's packing. The VxD open path
at E180–E28E allocates 7D bytes: BindingHandle at 10, Send/Transfer at
3C/40, Receive/ReceiveComplete at 4C/50, Reset/Request at 60/64 and the
other completion/status fields through 74. These offsets must be decoded
explicitly. An NT open block cannot be exposed to a VxD protocol.

The implementation normalizes protocol characteristics into the existing
kernel binding engine and retains the original ABI on each registration.
Names and callback names for that registration use ANSI descriptors; open
blocks use the measured offsets. Full-MAC sends copy Win9x buffer chains
or NT MDLs according to the actual upper registration, retaining the
protocol's own original packet for completion. Requests consume only their
common 40-byte prefix, never reading NT-only trailing reservations from a
legacy request. TransferData writes the destination's actual buffer layout.
All callback dispatch, asynchronous lower ownership and unload ordering
continue through the existing isolated binding engine.

A Win9x protocol over an NT miniport gets a copied NT packet and a real
`ndis_nt_mdl`, including its PFNs and runtime ownership record. Handwriting
only an MDL-shaped header is insufficient: QueryBuffer and DMA services
validate that record. Its lower completion releases the MDL before the
copied backing and reports the protocol's original packet. A failed MDL
release retains backing and contains the host. NT packet indications to a
Win9x protocol similarly use a retained Win9x descriptor/data copy; its
NdisReturnPackets releases the original lower packet only after all views
and callbacks drain. Pure NT bindings keep their existing representations.

Host evidence covers 3.10/4/5 table offsets, truncated tables, version
refusal, reserved words, ANSI hot binding, owner unload order, NT lower
sends and retained receives, Win9x/NT service dispatch in one host, tracked
QueryBuffer and full-MAC open/send/request/reset/receive/transfer/close.
These are authored models, not original protocol or NIC execution.

The System VM owner is still absent here. The read-only fx-cardbus
`drivers/pcmcia/pccard_client.h` exposes probe/remove callbacks and first-
tuple/config/window/IRQ operations, but no retained-insertion lease or tuple
cursor. Its objects cannot safely be borrowed beyond remove. The required
owner contract remains `vxd_backend.h`: acquire/owned/revoke/drained/release
for a specific insertion, plus the Win9x packet/event engine. A present
bit cannot supply that lifetime. These remain cross-lane integration work;
this section does not manufacture either environment.

## Part 10: System VM boundary and memory-space resources

The owner's Resource Kit `wrkc28_10.htm`/`wrkc25_1.htm` places native
applications and system processes in the System VM, with separate DOS
application VMs. The original Microsoft [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
requires a real control-block handle and executable PM interrupt targets;
its default PM vectors reflect to real mode. Microsoft's [MSJ VMINFO.C](https://jacobfilipp.com/MSJ/1993-vol8/callvxd.pdf)
reproduces the DDK's four-DWORD control-block prefix and the PM status bits.
Those sources do not authorize selecting a DOS application's VM or treating
the serialized BIOS worker as the System VM. The binding now includes a
per-host generation in every VM lease operation. VM and socket work have
independent revoke/drain proofs, and neither lease is released until both
proofs succeed. Failed-open rollback follows the same rule, even for a
VM-only backend.

**The System VM owner remains unimplemented.** The native scheduler does not
provide the legacy System VM's real-mode memory, client context and
reflection execution. The native physical PIC's 20h/28h mapping is not
the System VM's virtual PIC. Publishing those physical values alongside a
control-block prefix would not implement VPICD's per-VM semantics. No such
alias or physical-PIC substitution is retained in the implementation.
`vxd_backend.c` now requires all 256 PM entries and an owner `callable`
proof for each target before advertising that import. An empty/partial
table, a non-null kernel selector or a freed descriptor cannot unlock it.
The binding rechecks VM/host ownership between proofs. This is a trusted
owner contract; a non-null selector alone is not an executable-code proof.
Neither an IRET/no-op stub nor a fabricated success is a replacement for
reflection. Joining a genuine callable reflection owner,
including its segment and return context, remains implementation work on
this branch. These boundary fixes do not complete that remaining item.
This item is independent of `wt/cardbus` and is still implementation work
on this branch, not an external dependency. The required implementation
must publish a real control block and client/real-mode address space, own
the System VM virtual PIC, and execute each default vector through a
checked PM-to-V86-and-back continuation with its real stack/segment width.
The current native NDIS task has neither a DOS client nor an LDT; the
DPMI reflection records in `vm/dpmi_switch.c` belong to separate DOS VMs.
A complete join must supply that missing native client/address-space
ownership rather than aliasing those DOS-application records.

Microsoft's [Windows 95 VxD writer article](https://techshelps.github.io/MSDN/TECHART/html/msdn_chicvxd.htm)
also distinguishes scheduling System VM interrupt events into the current
native thread from scheduling a DOS VM. It warns that the legacy System
VM client interface can retain a 16-bit frame even with Win32 threads.
Consequently, a future reflection join must own its actual client width,
segments and return frame; the native scheduler's 32-bit process state does
not establish a legacy 16-bit client context.

For IOConfig, Microsoft's [LogConfig reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-logconfig-directive)
defines M as system memory. The original SETUPX/CONFIGMG inspections above
establish that legacy IO_DES has WORD addresses and no verified M flag;
the existing MEM_DES has DWORD base/end fields. The implementation decision
is an explicit **compatibility projection**: an allocated IOConfig M entry
is exposed as ResType_Mem/MEM_DES for service 0056. This is inferred from
those resource semantics, not an assertion that the original SetupX wrote
an undocumented IO_DES extension. It matches the allocator's conflict
space, registry memory claims, native memory grants and NT translated
resource semantics already implemented in `isa_cm.c`/`isa_kernel.c`.
The I/O decode flags are discarded rather than reinterpreted as memory
cache/write attributes; ordinary I/O records retain their original format.
Memory queries and unfiltered queries include the memory descriptor; port
queries omit it. All matching records are validated before output, including
32-bit overflow and unknown M attributes. Addresses are never truncated.

The PC Card socket implementation still waits for the reviewed `wt/cardbus`
merge. Its join is the existing private `ndis_vxd_card_owner` in
`vxd_backend.h`, with these concrete obligations:

* The socket side supplies a specific retained `pcc_dev` insertion and
  function through `context`/`generation`; `acquire` also binds the host
  generation. Inventory presence is insufficient after `remove`.
* `version`/`services` implement original PCCARD 097C:0000/0001 and the
  AL/DX/ESI/CX/EBX packets. Guest memory access uses the native host's
  checked copy operations. Client handles, tuple cursors (including repeated
  tuples), configuration, windows, IRQ state and their rollback belong to
  that insertion, not a global singleton or the first tuple of each type.
* Foreign events use the isolated host's queued callback/result transport.
  The port must not call foreign addresses on its worker/kernel stack.
  `revoke` stops publication and cancels queued events without waiting;
  `drained` proves all callbacks/clients finished before `release` frees
  their insertion. A false drain retains both backend leases.
* The merge joins that owner with the actual designated VM owner's
  `ndis_vxd_vm_owner` through `ndis_vxd_backend_open` before image loading,
  then assigns its provider to `native.memory.vxd_provider`. Retain the
  combined backend until the host fence and callback drain.

The read-only `pccard_client.h` presently supplies probe/remove, first-tuple,
configuration/window and IRQ calls, but no insertion lease/drain or tuple
cursor. No socket implementation is copied into this lane. The original
NIC census remains 39/41; PM reflection and Card Services still prevent the
other two full import sets. The tests exercise empty/partial/non-callable
tables, complete live owner views, VM removal during callable validation,
independent VM/socket drain,
failed-open retention and descriptor conversion;
they do not execute an original VxD, its PM reflection or a socket callback.

## Part 11: merged socket bridge and insertion references

The accepted socket port is now present on this line. The original
[Linux v6.12 socket shutdown](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c)
removes 16-bit clients before powering the socket down; its
[device layer](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/ds.c)
uses device references and explicitly warns that a presence check does not
retain a bound driver. The latter file and
[cistpl.c](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cistpl.c)
were also checked in the pinned, unchanged donor in this repository. A
`pcc_dev_present` check alone therefore cannot back the owner contract.

The plain-C `pccard_client` bridge now offers `pcc_generation`,
`pcc_retain`, `pcc_owned`, `pcc_release` and `pcc_snapshot`. A reference
pins the actual Linux device and this insertion's bridge record. Removal
invalidates ownership before the client's remove callback; the final
reference releases storage. Retaining an old record neither keeps hardware
authorized nor binds a subsequent insertion. Driver/client pointers are
cleared after removal and failed probe. Generation exhaustion fails cleanly
instead of reusing a stale generation.
On the UP kernel, checking the bound record and both software/physical
presence runs under IRQ exclusion, so removal and replacement cannot run
between those checks. This is a point-in-time check, not a hardware lock.

`pcc_tuple_open/next/read/close` retain the same insertion and delegate to
Linux's original first/next/data walker with its private cursor state. They
preserve repeated tuples and function/link traversal, keep kernel pointers
out of guest packets, bound copies before narrowing lengths, and return the
full tuple length separately. Removal makes reads/iteration fail before
accessing CIS storage. `pcc_snapshot` adds the real logical socket number
and leaves failed output unchanged. Cursors allocate by actual demand.

These are socket primitives, not an implementation of the Win9x Card
Services packet/client/event engine. That engine, its checked native guest
memory and register callback transport, and installed-package insertion/
removal/Stop still need joining to `ndis_vxd_card_owner`. In particular,
CardBus's existing weak `ndis_installed_removed` consumer has no production
implementation yet; retaining a record does not solve retirement and
same-BDF reinsertion of an entered host with quarantined resources.

The native System VM owner/reflection remains independent unfinished code.
The original [Microsoft Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapters 21 and 29, and the owner's Resource Kit `wrkc28_10.htm`/
`wrkc25_1.htm` still require an actual native System VM with its own
executable PM-to-V86 return context. No new VM/PIC alias, no-op handler or
unproved import availability is added by these socket primitives.

## Part 12: orderly installed-host retirement

Research before implementation: the owner's Resource Kit `wrkc15_7.htm`
requires PC Card Stop to unload the affected adapters and protocols.
[NdisMRegisterUnloadHandler](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismregisterunloadhandler)
places global cleanup after all the driver's instances halt. The existing
`ndis_native_unload` implements that ordering, but the PCI branch of
`ndis_native_stop` then called the fault path, quarantining even a completed
orderly stop. `ndis_installed_removed` also had no implementation.

Decision: an orderly PCI stop requires a returned Halt and the completed
unload walk, a blocked host with no active syscall/callback, independent
verified command-register fencing of every function, IRQ detachment and
mapping revocation, then backing release and registry quiesce/release. The
normal returned Halt supplies the driver's hardware stop; the generic
fault path still has no device-specific idle proof and retains backing.
A failure at any teardown stage retains the remaining storage and enters
fault containment. Physical disappearance is not an idle proof. A clean
removed installed record can be reused on insertion; a faulted record
continues to block reuse. This does not claim that a host fixture executes
an original driver's Halt or proves real hardware DMA completion.

Intel's original [Win9x Card Services architecture, US5696970](https://patents.google.com/patent/US5696970A/en),
the section on VxD clients, defines the register callback binding. The
native transport now publishes those registers from kernel-owned metadata,
writes a checked return/token/generation frame on the host's private stack
and enters the prepared callback in ring 3. Its RET reaches the existing
sealed dispatcher completion. Ordinary callbacks still use their stdcall
argument vector. Cancellation and slot reuse clear the register marker.
This is the actual callback transport, independently host-tested; it does
not implement Card Services client registration or its event engine.

The tuple packet implementation uses the owner's original OTCETH.VXD,
SHA-256 `cd4b34e2700b6c54efc5e26b5a5b6a8fc4e8e7fd2433c275f7a48fd6acd4ee20`,
as a primary ABI source: object 5 offsets 3220/3260 pass 18-byte first/next
packets, and 32A0 copies the 16-byte cursor prefix, sets the offset at +5
and the 16-bit data capacity at +16. The retained original PCCARD service
0 returns 0x0400. No original bytes are copied into tracked files.
The PCMCIA [original standard](https://ptacts.uspto.gov/ptacts/public-informations/petitions/1461889/download-documents?artifactId=rMuK27S4nqHZ-Qf_x00JehvvGaLpcZ4-7INqyssJmYvo2liIaJp2pfg)
was researched via its indexed function descriptions; the full PDF remained
unavailable. The unchanged Linux v6.12 `cistpl.c` is the actual walker.

`card_services.c` supplies only GetCardServicesInfo, GetFirstTuple, GetNextTuple and GetTupleData
on a pinned insertion. Other requests return UNSUPPORTED_FUNCTION. It does
not publish a complete Card Services engine. Private packet state contains
nonces and the host generation; allocated cursor snapshots retain their
actual Linux cursors and preserve copies of earlier packets. Snapshots
remain charged to the existing host memory budget until owner release;
exhaustion returns OUT_OF_RESOURCE. Every output is bounded by the packet,
the tuple and the caller's capacity. The native adapter uses checked guest
memory and the existing mediated image-write path. The installed 16-bit
PC Card enumerator/start path still needs to attach this owner before
prepare; no production caller does so yet. Registration, event delivery,
configuration, I/O, IRQ and window requests remain implementation work.

Native guest access additionally checks both `native.host.generation` and
`native.memory.generation` against the acquired host generation. A retained
old card owner cannot access a replacement host's address space, even if
the same native record is reused. Discard now revokes and consults the
provider's drain proof before releasing any host page; the backend combines
both VM and socket proofs. Closing owner leases remains the installing
owner's duty after fencing and discard. No installed 16-bit path is claimed
until that owner lifecycle is wired.

On a different PCI card identity at the same address, the previous
package's written values are persisted before they are forgotten. A failed
store write retains those values for the existing worker retry. A successful
retry reschedules admission; the new package reads its own stored values.
Clean restart of the same identity preserves the existing values.
Team splitting keeps the old member-to-package mapping until those records
are durable. It then moves the stopped leader's matching tagged cache and
volatile-key metadata into that member's own stopped/new context, stripping
the internal tag and replacing older standalone copies. This retains the
volatile keys' boot lifetime (the existing registry contract) and prevents
a later card at that BDF from reading its predecessor's cache through the
old leader. The merged standalone record is scheduled for persistence.
Nodes move without allocation, after exact identity/context and existing
per-instance budget checks. A failed transfer retains the group mapping;
retrying a previously moved member is idempotent.
The handoff preserves the shim's established configuration semantics:
[NdisWriteConfiguration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndiswriteconfiguration)
replaces an existing value in its selected key;
[ZwCreateKey](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwcreatekey)
defines volatile storage by reboot lifetime. The repository already keeps
such metadata through a host restart (`native_ndis.c`); deleting it while
splitting the host would break that existing contract.

Retirement also requires unlinking the stopped external network row. The
package gate previously rejected any matching netif BDF, including a card
that had already left; merely stopping its host could not allow reinsertion.
The network layer must detach the old context under its registration/device
locks, mark that clean row vacant and revoke its published generation to
zero (incrementing could expose the next host's generation). Only a clear,
vacant row may pass the package gate or be reused for a different BDF. Active,
disabled-but-present and quarantined native owners keep their priority.
Installed metadata can then reuse a retired slot without leaving a network
row pointing into the next host's context. This follows the Resource Kit's
dynamic removal model above; no new public record or call number is needed.
Read-only network-state/control queries also handle a cleared driver, and
the global state ignores vacant rows. Publication holds the device lock as
well as the registration lock, preserving the live mutex while resetting
the rest of a reused row; a query cannot have its held lock reinitialized.
The cached hardware profile is released only after every host/member claim
has been released, so clean insertions at different BDFs do not exhaust a
boot-lifetime cache. Faulted owners retain their profiles. BAR size refresh
reads the registry's enumeration-time measurements (`pci_bar_bytes`); it
does not probe or write the running function's configuration registers.

The Card Services register entry must also be a protected kernel
continuation. Linux's [mutex contract](https://docs.kernel.org/locking/mutex-design.html)
permits sleeping in task context; `pcc_tuple_next` reaches the port's
`pcp_wait` on a contended socket mutex. Repository comparison:
`ndis_user_trap` enters the breakpoint emulator with physical IF clear,
and only the INT 80h path marked `syscall_active`. Calling the socket
directly there could reach `sync.c:thread_context` with IF clear or let the
watchdog reap a suspended continuation. The native provider entry therefore
checks the current dedicated host task, marks `syscall_active` before
opening physical IF for PCCARD service 1, and closes IF before clearing
that marker. Other register services keep their IRQ-excluded snapshots.
It commits the copied register result only while the same host generation
remains live. A timeout/revoke during a sleeping call retains the task and
backing until the kernel call has unwound; it cannot return to foreign code.
This supplies the protected dispatch boundary, not the still-missing full
Card Services or installed 16-bit client.

## Part 13: client registration and resource packet ownership

Research before implementation, `date -Is`: `2026-12-03T13:07:58+01:00`.
The [original SBS A429 manual, appendix A](https://www.scribd.com/document/240650059/A429-Users-Manual)
provides packed RegisterClient, I/O, window, page and configuration layouts.
These are decoded by byte offset, never cast to Linux C structures.
[Intel's VxD binding](https://patents.google.com/patent/US5696970A/en)
defines the callback registers; the native adapter must queue those through
the existing isolated register transport. Registration returns before its
completion callback. The [original Linux PCMCIA guide](https://pcmcia-cs.sourceforge.net/ftp/doc/PCMCIA-PROG-3.html)
defines resource release before deregistration and subscription masks. Its
mask bits select notifications (the SBS manual's polarity wording conflicts
with that implementation); no inverse mask is applied. SCO's original
[SetEventMask description](https://uw714doc.sco.com/en/man/html.D3pccard/SetEventMask.D3pccard.html)
distinguishes global and socket masks. Source retrieval of the complete
[PCMCIA standard](https://ptacts.uspto.gov/ptacts/public-informations/petitions/1461889/download-documents?artifactId=rMuK27S4nqHZ-Qf_x00JehvvGaLpcZ4-7INqyssJmYvo2liIaJp2pfg)
failed; only its indexed callback descriptions were accessible. Unverified
packet layouts must remain explicit remaining work.

Repository comparison: part 12 had four tuple/information requests and no
client lifetime. Add kernel-owned client identities, queues, callback
cancellation and a drain proof before releasing either backend lease.
Allocation failures must leave registration/event publication atomic.
Deregistration invalidates its handle at once; an executing callback keeps
its closing record until return. No callback may run on a kernel stack.
The socket lease remains tied to its exact insertion. The Resource Kit
`wrkc15_7.htm` requires the network stack to unload in order before safe
PC Card removal; a packet engine alone does not establish that installed
lifecycle or supply a System VM.

Implemented packet operations now include Register/DeregisterClient,
Get/SetEventMask, Request/ReleaseSocketMask, Request/ReleaseIO,
Request/ReleaseIRQ, Request/ReleaseConfiguration, Request/ReleaseWindow,
MapMemPage and ModifyWindow, alongside the four earlier requests.
[SCO's original mask record](https://uw714doc.sco.com/en/man/html.D4pccard/GetSetEventMask.D4pccard.html)
is Attributes/EventMask/Socket (six bytes); its
[socket-mask record](https://uw714doc.sco.com/en/man/html.D4pccard/RelReqSocketMask.D4pccard.html)
is Socket/EventMask (four bytes). Global and socket subscriptions remain
independent and can each notify a client. The
[IRQ record](https://uw714doc.sco.com/en/man/html.D4pccard/RelReqIRQ.D4pccard.html)
uses the socket's actual assigned line. Shared client reservations retain
one real allocation until the last interest leaves. These operations do not
install a foreign ISR; that is the isolated host's separate IRQ path.

[SCO's MapMemPage](https://uw714doc.sco.com/en/man/html.D4pccard/MapMemPage.D4pccard.html)
places Page after the four-byte offset; the vendor manual's printed offset
of one for Page is inconsistent with that packed field.
[ModifyWindow](https://uw714doc.sco.com/en/man/html.D4pccard/ModifyWindow.D4pccard.html)
uses a three-byte record and bit 3 validates the speed, while the original
RequestWindow data-width bit is retained. Speed codes are converted to
nanoseconds before Linux's API, with upward rounding for fractional ns.
Window-unit offsets use the assigned window size with overflow checks.
Only hardware window capacity and the established network memory budget
limit allocation; client/window handles never contain a kernel pointer.

The Linux v6.12 donors remain byte-identical. Their
[resource implementation](https://github.com/torvalds/linux/blob/v6.12/drivers/pcmcia/pcmcia_resource.c)
keeps release_io static and ignores the controller's error when releasing a
window. The existing include wrapper exposes the former and preflights a
window disable before calling the latter. An unsuccessful request can have
already set `_win` and allocated `win->res`; the wrapper recovers that exact
slot and either releases it after accepted disable or reports its retained
reservation to the owner. An output fault likewise returns or retains the
actual resource. No failed disable is reported as a successful release.
The target `nm` check must cover these new wrapper exports.

The retained client lease survives physical card loss to allow removal
notifications and release calls. Hardware/CIS operations still require the
live insertion. Resource calls increment an insertion-local in-flight count;
`client_remove` closes new calls and waits without holding the socket mutex,
then permits cleanup during the driver's remove callback. It closes cleanup
again and drains before returning to ds.c, so an old reference cannot alter
a replacement's resource state. A failed cleanup retains the owner's
storage and both backend leases.

The caller must attach the native owner and backend before prepare, poll it
through native_poll, dispatch actual socket events, fence/drain callbacks,
call `ndis_card_services_cleanup` while that insertion still permits cleanup,
and only then close both leases. A driver that returns every resource itself
needs no leftover cleanup. This sequence is not yet attached to an installed
16-bit NIC. The port's authored native models exercise it; original NIC
execution, installed identity/import/start/Stop/reinsert, memory-window
mapping grants in the NDIS address space, additional CS status/configuration/
reset services, standby restoration and the actual System VM remain open.
The current RequestConfiguration accepts the socket's existing Vcc (zero
keeps it); changing its actual supply is not implemented. It must not be
reported as a complete voltage/configuration implementation.

Native packet entry waits on its protected syscall continuation if the
worker is still publishing callback metadata. Thus a callback that preempts
poll and calls Card Services does not fail merely because of scheduling.
Revocation cancels the wait; nonblocking model callers can still observe
BUSY. MapMemPage checks arithmetic overflow, then delegates the supported
card-address width to the actual controller (yenta's donor checks 26 bits),
without imposing the older guide's 16 MiB address limit on newer hardware.

The controller-failure regression exposed a second port issue: the donor
can leave its `parent` cookie after window release when the optional view
was never linked into the resource tree. `from_state` previously treated
that stale cookie as a live allocation and ignored a subsequent request's
attributes. It now uses WIN_FLAGS_REQ as the authoritative assignment
state, clears released cookies without dereferencing them, and also protects
a failed-but-retained assignment whose parent is null. The real donor model
now checks failure unwind, retained failure, refused disable, cleanup retry
and reuse. Initial insertion notifications masked at registration remain
pending until a later mask enables them; allocation failure preserves both
the old mask and the pending notification for retry.

## Part 14: removal callbacks, socket cleanup and native retirement

The owner's Resource Kit `wrkc15_7.htm`, paragraphs on Plug and Play and
32-bit Card and Socket Services, requires the affected networking components
to unload in order on Stop. The original
[pcmcia-cs client contract](https://pcmcia-cs.sourceforge.net/ftp/doc/PCMCIA-PROG-3.html)
requires clients to return resources before deregistration. Linux v6.12
[socket_shutdown](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/pcmcia/cs.c)
removes 16-bit clients before powering down the socket; the pinned `ds.c`
calls the client's remove without `ops_mutex`. This leaves a task-context
cleanup interval on the exact insertion. The native register transport
continues to follow [Intel's Win9x VxD binding](https://patents.google.com/patent/US5696970A/en).
[NdisMRegisterUnloadHandler](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismregisterunloadhandler)
places global driver cleanup after the last adapter halts.

Repository comparison found a circular teardown dependency: native Stop
waited for the backend's drain proof before releasing host backing, while
the Card Services proof correctly stayed false for outstanding I/O,
configuration or windows. No native caller performed their cleanup. Merely
retrying `drained` could never complete an otherwise orderly Stop.

The private provider now supplies separate removal, cleanup and release
operations, with this ordering:

1. `installed.c:service_stop_one` asks an attached provider to deliver its
   removal notifications before entering its existing protocol unbind,
   Halt and Unload paths. `ndis_card_services_remove` seals new client and
   resource admission, stages all CARD_REMOVAL recipients atomically, and
   publishes that event once. A full callback queue or running callback
   returns `-EAGAIN`. Allocation failure returns `-ENOMEM`; it does not
   silently drop removal or create an infinite Stop retry. The ordinary
   isolated callback watchdog still contains a nonreturning routine.
   The exact retained insertion can receive its notification after card
   detect goes away. Resource release remains possible during that bound
   insertion's remove callback. New clients and reservations are refused.
2. The existing native orderly stop proves device idle, blocks the user
   host, retires its generation, revokes both owners and detaches IRQs.
   Provider cleanup first proves that the revoked VM's reflection work
   has drained. Card cleanup then proves that no service or callback is
   active and returns the insertion's remaining windows, configuration,
   I/O and IRQ interests while the socket still permits cleanup.
3. Cleanup returns 0 for completion, `-EAGAIN` for outstanding work, or a
   real error. An unsuccessful controller release enters the existing
   host fault containment and retains backing and both leases. Initial
   and retried cleanup errors take the same path. Both callback drain
   proofs must hold before native backing is released. An atomic passive
   cleanup/close guard prevents a sleeping cleanup from releasing its own
   backend leases through a second close.
4. `ndis_native_discard` independently checks the provider generation and
   rejects a live/current/running host or an active callback/syscall. It
   repeats idempotent cleanup and the combined drain proof, releases the
   runtime and images, kills the dedicated task, then releases the backend
   leases (card followed by VM) and clears the native provider pointer.
   Pre-entry rollback follows the same sequence without entered backing.

These are production installed-stop/native-retirement paths and authored
host tests, not evidence that an installed 16-bit card can yet start. The
PCMCIA identity/ranking/import/enumerator, isolated socket hardware grants
and initial installed start are still absent. Without that caller, no
installed record acquires this Card Services backend. The insert/start/
traffic/Stop/surprise-loss/reinsert lifecycle therefore remains incomplete.
No new original-driver or qualified-image execution result is claimed.

The native System VM is also still absent. Resource Kit `wrkc28_10.htm`
explicitly distinguishes the shared System VM from each Win32 process's
address space and from separate DOS VMs. The original Microsoft
[Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapters 22 and 29, requires a real System VM handle and callable default
PM reflection vectors. This change only orders a supplied owner's revoke/
drain/release; it creates no control block, virtual PIC, executable vector
or PM/V86 continuation. The existing DOS-client DPMI paths cannot be
published as that native environment.

## Part 15: installed 16-bit PC Card NICs

The socket fallback now publishes a distinct PCMCIA device, not a PCI
function. `pccard.c` registers after the native network clients, so the
unchanged Linux bus driver keeps an already bound native driver. It accepts
network functions, retains their exact insertion and derives the printable
manufacturer/product strings from the CIS. The implemented hardware ID is
Microsoft's documented MANFID alternative,
`PCMCIA\Manufacturer-Product[-DEVn]-mmmm-pppp`. Spaces become underscores,
nonprintable bytes are removed, and multifunction function zero keeps its
DEV0 suffix. The Windows tuple-CRC ID remains to be implemented; Linux's
product-string CRC32 is a different identifier and is not substituted.
Part 18 (fx-ndis round 2) replaces this identity with Windows 98's CRC
form followed by the MANFID form.

The existing non-PCI package representation now has enumerator 5 for PC
Card functions. The key carries socket/function, manufacturer/product IDs
and a case-insensitive product identity digest. The digest is an internal
package-instance key, never the Windows tuple CRC. Call 109 reports the
complete hardware-ID list, INF name, service, resources, state and missing
insertion. NDIS rows retain the common non-PCI package key in their device
fields, documented on CIUKI_BUS_PCMCIA; native PC Card rows keep their
socket/function fields. The generic socket row is suppressed when its
client is ciuki-ndis, leaving one Device Manager row for the function. Its new `CIUKI_ISA_ORIGIN_PCCARD` constant has an ABI oracle row;
there is no new syscall or record layout. The existing non-PCI importer,
sealed-package reader, install/update transaction and Device Manager path
use that key. Package selection keeps identifier rank, DriverVer date and
version, then enumeration order on a full tie. An unrelated or stale
insertion cannot admit a package.

Before the first prepare, the installed worker opens the Card Services
backend on this insertion and supplies its provider to every loaded image.
The generic enabler selects the donor's CIS I/O configuration and enables
it. The host borrows only the insertion's actual resource subranges from
socket-owned registry claims; it does not acquire ISA or PCI claims. The
native bind independently verifies each loan, its registry generation and
range. The NDIS configuration BusType/InterfaceType and NdisMGetDeviceProperty
resource lists report interface type 8.
The native runtime uses the existing common Configuration Manager list
projection with separate socket methods for access, interrupts and stop.

The IRQ handler joins the socket's existing shared handler chain. Interrupt
entry gates this card's source in the controller, queues the isolated ISR,
and rearms it after the usual generation/token checks. It never masks the
shared physical PIC line. Per-function mask votes compose at socket scope.
An existing loan remains valid across raw detect loss until its bound
remove interval closes; treating that loss as a driver ownership fault
would race the normal socket removal. New grants and binds still require
physical presence. A returning ISR leaves the absent source gated. Cleanup
and final callbacks remain tied to that insertion, never a replacement.
Installed operations pin their row across sleeps; removal closes new
row admission and waits for existing users and the initial start to return.
Returned Halt/Unload, revoked provider drains, unmapped host pages and
returned socket resources precede retiring the installed record. A failed
release retains the owner. Stop followed by Enable prepares a fresh host;
surprise removal retires the old row and reinsertion reuses only a drained
inventory position, with a new insertion generation.

The installed host fixture compiles the production importer, enumerator,
selection, start, ARP probe/rings and Stop/removal policy. The controller and
foreign prepare/bind/DriverEntry transport are modeled. Separate native
models exercise the actual native bind, socket IRQ gate, retained fault and
shared-PIC preservation; the unchanged donor/controller model exercises
resource loans and generation checks. This establishes host-model behavior,
not execution of an original NIC binary or traffic on hardware.

Primary sources checked for this join:

* Microsoft's [PCMCIA identifiers](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifiers-for-pcmcia-devices)
  defines the MANFID alternative and multifunction suffix. Its original
  [Windows 95 PCMCIA description](https://techshelps.github.io/MSDN/BACKGRND/html/msdn_pcmciaca.htm)
  identifies the bus enumerator, central resource allocator and generic
  enabler roles and the string conversion. This implementation uses the
  documented alternative; it does not invent the unspecified CRC algorithm.
* Microsoft's [driver selection overview](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/overview-of-the-driver-selection-process)
  specifies rank, date and version. Retain the already approved tie order;
  the modern signature-ranking policy is not imported into Windows 98.
* The original [pcmcia-cs client contract](https://pcmcia-cs.sourceforge.net/ftp/doc/PCMCIA-PROG-3.html)
  requires returning resources before deregistration. The pinned Linux
  v6.12 `ds.c`/`pcmcia_resource.c` provide the actual bus binding, CIS
  configuration and resource release operations. Online retrieval of ds.c
  failed; the exact local pinned donor was checked instead.
* The owner's read-only Resource Kit `wrkc15_7.htm` describes dynamic
  adapter/protocol removal and the orderly PC Card Stop sequence. Keep the
  part-14 removal-notification-before-Halt ordering and post-backing lease
  release; the new installed row does not bypass either proof.

The next System VM item remains separate. Resource Kit `wrkc28_10.htm` and
Microsoft's original [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapters 22 and 29, require a real native VM, virtual PIC and executable
reflection continuation. The existing `ndis_vxd_provider_native_call`
handles register services; it has no far-call/client-mode transition. The
native NDIS task has no legacy client LDT or V86 address space. The DOS DPMI
continuation belongs to its DOS application VM, and the BIOS worker belongs
to firmware. Neither is published as the System VM. Implementing this
native owner/reflection is still code work, not an external validation gate.
Remaining Card Services configuration/event/power operations and CRC-only
PCMCIA matching also remain; this section does not claim their completion.

The configuration-release audit also found that the unchanged donor ignores
set_socket/set_io_map errors in pcmcia_release_configuration. The client
wrapper now programs those same disable operations under ops_mutex before
allowing the donor to change allocation state. A failed operation leaves the
configuration and claims retained; the already-disabled operations repeat
idempotently on success. Controller models inject both failures and prove
I/O release remains busy until configuration disable succeeds. This uses the
pinned donor's release sequence, not a guessed card-register shutdown.

Candidate construction pins the insertion under UP IRQ exclusion before
matching or allocation can yield, including the interval before an installed
row exists. Removal waits for that hold before inspecting the row; a new
probe cannot recycle a held insertion. Allocation failure and removal during
allocation return the hold without consuming the selected package. The host
fixture covers both failures and removal waiting for an unpublished candidate.

Copied inventory queries hold short UP IRQ exclusion through their snapshot.
Passive row admission verifies table membership before dereferencing a slot
that might already have retired. Call-108 polling, result/dispatch and stop
work pin the removable row across their call; its services views are borrowed
under the control table mutex or a wait predicate's IRQ exclusion. Final
inventory unlink takes that mutex before freeing metadata. It does not hold
the mutex across Halt or a foreign routine, nor a row hold across a pending
IRP wait. Host tests check the passive hold, serialized unlink and stale
lookup refusal as well as removal draining an existing installed user.

PC Card call-109 indices follow the existing sixteen ISA slots, including
empty/retired slots. They do not move when a later ISA root is enumerated;
the fixture grows the ISA inventory while the NIC runs and checks its device
ID and total remain stable. Package presence copies its live key/ID verdict
under IRQ exclusion before the potentially sleeping profile/store checks.
All borrowed card inventory pointers are inspected under that same exclusion
or a starting/installed hold. Kmod rechecks the insertion identity after
acquiring the installed row, before acting on a queued control request.
That CM origin carries all 32 insertion-generation bits in its private
vendor/device words and the socket/function in reserved/fn; it cannot alias
an old control request after 65,536 insertions. The fixture checks that case.
Device Manager decodes the socket/function for the common package key,
reports the actual insertion generation and keeps its resource page read-only;
that PC Card row must not enter the ISA forced-resource editor. The Control
Panel model checks both the physical location and the absence of ISA requests.

## Part 16: native System VM reflection and PC Card attribute memory

Research and comparison (2026-12-03, clock checked with `date`): the owner's
read-only Resource Kit `wrkc28_10.htm` and `wrkc25_1.htm` distinguish the
native System VM from DOS application VMs and from individual Win32 address
spaces. Microsoft's [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapters 16, 19, 21, 22 and 29, specifies a control-block address as the VM
handle, a high alias for legacy memory, client registers, and executable
breakpoints for unhooked PM vectors. [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
volume 3A chapters 3 and 6 and volume 3B chapter 23 define descriptor access,
stack widths and the longer V86 IRET frame. Existing native NDIS tasks had
none of that state. DOS-client DPMI records and the firmware worker remain
separate owners.

The implementation adds kernel-private System VM state, pinned legacy
memory, sealed PM/real-mode entry code, a control block and saved client,
live virtual PICs, per-host generation leases and a client LDT. Actual V86
entry uses the existing CPL3 trampoline with a separate extended frame and
TSS continuation; it never grows a PM trap frame in place. The enclosing
NDIS callback supplies the deadline. The common trap dispatcher accounts
physical IRQs before dispatching this owner. Native IF stays enabled and
the V86 continuation has a deny-all physical I/O bitmap. Revoke prevents
new entries; an outstanding call keeps its lease until unwind completes.
Only a checked sentinel IRET commits results to a validated PM return.
The legacy region is deliberately shared System VM state; native driver
images, runtime pools and kernel metadata are not mapped through it.

This is a minimal native legacy execution environment, not a booted DOS
application VM or a copy of the physical BIOS. Unhooked real-mode software
vectors execute IRET and IRQ defaults issue virtual EOIs. Boot-time VxD
phases, the native legacy DOS/BIOS service environment and additional VMM
client/nested-execution services still need implementation before claiming
Windows 98's complete System VM. Host tests model instruction execution and
the privileged trampoline; original VxD execution remains separate evidence.

For the next carried PC Card item, Microsoft's
[NdisReadPcmciaAttributeMemory](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff554560(v=vs.85))
and [NdisWritePcmciaAttributeMemory](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff554876(v=vs.85))
use compacted byte offsets (physical offset divided by two), return the
transferred count, and permit IRQL through DISPATCH_LEVEL. The native
attribute hook was null. The pinned Linux v6.12
[cistpl.c](https://github.com/torvalds/linux/blob/v6.12/drivers/pcmcia/cistpl.c)
implements the same stride and window boundary logic under `ops_mutex`.
Its CIS reader additionally rejects starting offsets above 512; that tuple
parser limit cannot constrain NDIS attribute memory (Microsoft's MAC
example starts at compacted offset 0x7f8). Keep the donor unchanged; add
small raw attribute-window glue alongside it, reuse `set_cis_map`, and
retain the insertion's in-flight operation across the socket mutex. Native
entry opens physical IF only while its protected kernel continuation is
active, and rechecks the host generation after the transfer. No arbitrary
CIS-size restriction is added to the NDIS API.

Microsoft's [VxD writer article](https://techshelps.github.io/MSDN/TECHART/html/msdn_chicvxd.htm)
also states that the System VM remains a 16-bit PM client when Win32
processes run. Its default vectors therefore select the owned 16-bit
breakpoint segment. A mediated far transfer records its operand width and
callback identity before entering that segment: CS.D, interrupt-frame
operand width and SS.B are independent. The native entry consumes that
record once; a raw or stale selector transfer cannot supply a guessed
frame width. The dynamic VxD init/exit wrappers receive the real mapped VM
handle and client-register address before relocation/sealing. Static VxD
boot phases remain refused until implemented; this part does not convert
static drivers to dynamic initialization.

Target-layout measurement with the canonical i686 compiler flags: the
System VM state is 2,872 bytes of kernel metadata, its saved client is 108
bytes, and one native lease/continuation record is 384 bytes (one allocated
4 KiB MM_NET page). The shared legacy/code/control/client backing is 275
pages, 1,126,400 bytes. A host borrows 547 aliases and normally needs two
additional user page tables (8 KiB, MM_TABLE). The first prepare deducts the
newly charged MM_NET backing from its existing reservation; subsequent
hosts share it. The existing 4 MiB network ceiling and hardware baseline
are unchanged; this is a target-layout/allocation measurement, not a
measurement of free memory on a physical 64/128 MiB machine. The boot owner
keeps the common backing after the last miniport stops. An uncertain alias
withdrawal retains that host's metadata and task, without invalidating the
healthy shared VM or another host's lease.

The remaining native-client work includes real DOS/BIOS services, joining
native application client state, nested/client-mode VMM services, non-flat
PM returns and interrupt-event preemption during nontrivial legacy client
execution. Late LE protocol/export-driver modules also need the owner
attached when their physical miniport started without a legacy backend.
These are implementation items; host-model success does not close them.
The NDIS attribute entry now rejects wrapped/out-of-user-space buffer spans
before accessing the socket, with read/write/short-transfer and fault tests.

## Part 17: Card Services status, configuration, reset, exclusive use and standby

Written 2026-12-19 (clock checked with `date`), fx-ndis final round 2. Lead
decision 3 of that round accepts the earlier method for the packet layouts:
the layouts the original Windows 98 VxDs pass, checked against SCO's
OpenServer 6 / UnixWare HDK pages (June 2005), which were read again for
this part:
[GetStatus](http://uw714doc.sco.com/en/man/html.D3pccard/GetStatus.D3pccard.html) and
[Status](http://uw714doc.sco.com/en/man/html.D4pccard/Status.D4pccard.html),
[ModifyConfiguration (D3)](http://uw714doc.sco.com/en/man/html.D3pccard/ModifyConfiguration.D3pccard.html) and
[(D4)](http://uw714doc.sco.com/en/man/html.D4pccard/ModifyConfiguration.D4pccard.html),
[AccessConfigurationRegister (D3)](http://uw714doc.sco.com/en/man/html.D3pccard/AccessConfigurationRegister.D3pccard.html) and
[(D4)](http://uw714doc.sco.com/en/man/html.D4pccard/AccessConfigurationRegister.D4pccard.html),
[GetConfigurationInfo](http://uw714doc.sco.com/en/man/html.D3pccard/GetConfigurationInfo.D3pccard.html) and
[ConfigurationInfo](http://uw714doc.sco.com/en/man/html.D4pccard/ConfigurationInfo.D4pccard.html),
[ResetFunction (D3)](http://uw714doc.sco.com/en/man/html.D3pccard/ResetFunction.D3pccard.html) and
[(D4)](http://uw714doc.sco.com/en/man/html.D4pccard/ResetFunction.D4pccard.html),
[RequestExclusive](http://uw714doc.sco.com/en/man/html.D3pccard/RequestExclusive.D3pccard.html),
[ReleaseExclusive](http://uw714doc.sco.com/en/man/html.D3pccard/ReleaseExclusive.D3pccard.html),
[RelReqExclusive](http://uw714doc.sco.com/en/man/html.D4pccard/RelReqExclusive.D4pccard.html) and
[RequestConfiguration (D4)](http://uw714doc.sco.com/en/man/html.D4pccard/RequestConfiguration.D4pccard.html).
The return codes are the PC Card Standard values that Linux pcmcia-cs used
(`cs.h`): BAD_OFFSET 07h, BAD_PAGE 08h and BAD_SPEED 17h correct the
earlier table (07h, 0Ch), and MapMemPage's page check answers 08h. The
hardware side is the pinned Linux v6.12 `drivers/pcmcia`
(`pcmcia_resource.c`, `cs.c`, `ds.c`, `cistpl.c`) and, for the two
services v6.12 no longer has, Linux v2.6.35 `pccard_get_status` and
`pcmcia_modify_configuration`.

Services (`src/kernel/ndis/card_services.c`, card side in
`src/kernel/drivers/pcmcia/pccard_client.c`):

* GetStatus (0Ch, 6 bytes, no client handle): card detect from the
  socket; for a configured I/O card READY, write protect and both battery
  bits from the Pin Replacement Register when present (READY otherwise, as
  Linux) and request attention from the Extended Status Register; a memory
  interface takes them from the socket. Bits 12-13 carry the applied Vcc
  (0 for 5 V, 1 for 3.3 V). SocketState is 0: Linux keeps no latched
  socket-change bits, and CiukiOS reports none it did not latch.
* GetConfigurationInfo (04h, the 37-byte PC Card 2.1 layout): the locked
  configuration as RequestConfiguration/ModifyConfiguration set it
  (attributes with bit 8 "valid client", Vcc, Vpp, interface type,
  configuration base, the four register values, present mask), the CIS
  device type (CISTPL_DEVICE) and function ID (CISTPL_FUNCID), MANFID, the
  assigned IRQ and I/O ranges; the configuring client's handle is returned.
* AccessConfigurationRegister (36h): the PC Card 2.1 5-byte packet and the
  longer 32-bit-value forms (a CardBus configuration-space register is
  refused: this engine serves one 16-bit insertion). It needs the locked
  configuration, as Linux `pcmcia_access_config` (-EACCES ->
  CONFIGURATION_LOCKED). Writes use the donor `pcmcia_write_config_byte`;
  reads (and the PRR/ESR reads of GetStatus) use the part-16 raw attribute
  window, because v6.12 `pcmcia_read_cis_mem` refuses compacted addresses
  above `CISTPL_MAX_CIS_SIZE` (0x200), a CIS-parser bound that would read a
  register at configuration base 0xFD0 (KTI PE520) as FFh.
* ModifyConfiguration (27h, 7 bytes): only the configuring client. Bit 1/2
  switch IRQ steering (the socket routes the line only while steering is on
  and no interrupt gate holds it; `CONF_ENABLE_IRQ` follows, so ds.c's next
  `pcmcia_enable_device` keeps the choice). Bits 4/5 change Vpp through the
  socket driver's `set_socket` as `pcmcia_fixup_vpp`; the socket has one
  Vpp supply, so Vpp1 and Vpp2 must end equal (Linux). SCO marks bit 3
  "ignored" and states the service "can not change ... VCC"; bit 9
  (VSOVERRIDE) only matters when Vcc is applied: both are accepted and
  change nothing. Bit 7 with bit 6 (enable DMA) answers BAD_ATTRIBUTE:
  RequestConfiguration assigns no DMA channel; disabling it changes
  nothing. A refused steering change puts a Vpp change of the same call
  back (all or nothing).
* ResetCard/ResetFunction (11h): IN_USE while another client's
  configuration or exclusive use holds the card. The result arrives as
  RESET_COMPLETE (SCO). Sequence, one step per quiet poll (every callback
  of the previous step returned): RESET_REQUEST to the clients whose mask
  selects reset events (bit 9); a nonzero callback result refuses and
  returns its code in RESET_COMPLETE; otherwise RESET_PHYSICAL, the socket
  reset, CARD_RESET and RESET_COMPLETE with the status. The socket reset is
  Linux v6.12 `pcmcia_reset_card` for the exact insertion
  (`up_cs.c` `pcl_reset_card_checked`): every function suspended through
  ds.c (which releases its configuration), `socket_reset` waiting for
  READY, every function resumed (configuration requested again), then the
  explicit register values, the steering choice and the interrupt gate
  restored. Differences from the donor: `skt_mutex` is only tried (-EAGAIN
  retries later: pccardd may hold it while it waits for this host), the
  insertion is checked under it, and the reset's error is returned.
* RequestExclusive/ReleaseExclusive (2Ch/2Dh): EXCLUSIVE_REQUEST to every
  other client; a refusal returns in EXCLUSIVE_COMPLETE; otherwise
  CARD_REMOVAL to the others, CARD_INSERTION and EXCLUSIVE_COMPLETE to the
  requester. While a client holds the card, only clients registered with
  attribute bit 4 receive CARD_INSERTION. ReleaseExclusive sends
  CARD_REMOVAL to the owner and CARD_INSERTION to every subscribed client;
  a client that received its insertion this way does not receive it again
  from SetEventMask. An owner or a waiting requester cannot deregister.

Standby (PM_SUSPEND 0Ch, PM_RESUME 0Bh, event mask bit 8). The power path
already suspends the network layer before the PC Card stage
(`power_quiesce.c`). The ciuki-ndis socket driver's suspend, called by ds.c
`pcmcia_dev_suspend` before it releases the configuration, used to refuse
standby whenever a PC Card NIC was installed. Now `installed.c` decides:

* a stopped host, or a card with no installed host, has nothing to run;
* a live host whose adapter the network layer did not power down
  (`netif->suspended`), a retained card, a host being attached or stopped:
  refused (the stage resumes what it suspended, standby is refused);
* a host with Card Services clients: PM_SUSPEND is queued and every
  callback must return within 2 s (the adapter power change's bound in
  `netif.c`); otherwise the standby is refused and PM_RESUME is queued,
  because ds.c does not resume a function whose suspend failed.

After resume, ds.c `pcmcia_dev_resume` requests the configuration again;
`pccard_client.c` writes the explicit register values again and keeps the
interrupt gate, then the driver's `resumed` hook queues PM_RESUME. ds.c
requests a configuration for every bound function; a function that held
none before the suspend (an installed card not started yet) gets it
released again, in a reset as well. A system standby and a Card Services
reset do not interleave: the stage waits for a running reset before it
suspends a function, and a reset requested during the stage answers
-EAGAIN and runs after resume. The suspend/resume callbacks a reset
triggers are recognized by the resetting thread, not by a socket flag, so
a standby on another thread is still a standby.

Vcc. GetConfigurationInfo and GetStatus report the applied Vcc.
RequestConfiguration accepts 0 or the applied value and answers BAD_VCC
otherwise. The socket chose Vcc from the voltage-sense pins at insertion
(Linux `socket_setup`: 3.3 V for a card whose VS pins allow it, otherwise
5 V); the pins cannot tell a 3.3 V-keyed card from a dual-voltage one, so
raising Vcc can damage the card. Linux `pcmcia_enable_device` allows no
change ("We don't allow changes in Vcc"), and SCO's ModifyConfiguration
cannot change it.

Host tests: `tests/host/ndis/card_services_test.c` (every service above,
the sequences with refusals, retry and failure, PM delivery, removal during
a reset), `tests/host/pcmcia/drivers_test.c` on the simulated Ricoh socket
with the unchanged Linux units (status from the PRR, register access at
base 0xFD0, Vpp, steering on the ISA line, a real reset pulse with the
registers restored, the standby fence, explicit values after standby, no
configuration after standby for a function that had none) and
`tests/host/ndis/r34_pccard_installed.inc` (the standby decisions, drain,
retry, timeout and PM_RESUME). Runtime evidence with an original VxD
Card Services client and a real socket remains the lead's QEMU/hardware
step.

## Part 18: Windows 98 PC Card hardware IDs (tuple CRC)

fx-ndis round 2 (2026-12-19) replaces the MANFID-only identity of part 15
with the IDs Windows 98 SE reports for a PC Card function, including the
CRC form most Windows 98 network INFs list.

Sources:

- Microsoft, "Identifiers for PCMCIA Devices"
  (https://learn.microsoft.com/windows-hardware/drivers/install/identifiers-for-pcmcia-devices):
  `PCMCIA\Manufacturer-Product-Crc(4)`, the `-DEVd` multifunction form, the
  `UNKNOWN_MANUFACTURER` forms and the INF-only MANFID form
  `PCMCIA\MEGAHERTZ-CC10BT/2-0128-0103`.
- "PCMCIA Card Services" Windows 95 paper, Table 2
  (https://techshelps.github.io/MSDN/BACKGRND/html/msdn_pcmciaca.htm): the
  CRC combines CISTPL_VERS_1 (only up through its first two strings),
  CISTPL_MANFID, CISTPL_DEVICE, CISTPL_CONFIG and CISTPL_CFTABLE_ENTRY.
- The Windows 98 DDK Display Tuple utility help, DTPL.HTM: the same five
  tuples; the link value is the length, cut when the configuration
  registers fall inside the tuple.
- No published source has the CRC step itself. ReactOS (drivers/bus/pcmcia
  is a stub), Wine, Linux ds.c (its own crc32 of each product string),
  NetBSD, FreeBSD (if_ndis_pccard.c matches strings only; ndiscvt drops the
  CRC) and ndiswrapper (PCI and USB IDs only) do not implement it, and the
  Resource Kit (chapter 24) only says the CIS builds the ID. The routine and
  its tables were therefore read, without running anything, from the
  freely distributed DDK debug binaries: Windows 95 DDK `PCCARD.VXD`
  (SHA-256 9cdaa16e...) and `CONFIGMG.VXD` (6c40cead...), Windows 98 SE DDK
  `PCCARD.VXD` (1ec5ecfb...), `CONFIGMG.VXD` (8015b575...) with their
  `.SYM` files, and `DTPL.EXE` 6.02.26 (5acf6764...). The leaked Windows XP
  source was not opened.

What Windows 98 SE does, and `pccard_client.c` (`pcc_windows_cis`,
`pcc_windows_tuple_bytes`, `pcc_windows_crc16`) and `ndis/pccard.c`
(`ndis_pccard_identity`) now do:

1. CONFIGMG_Get_CRC_CheckSum (service 0x31): `t = (crc ^ b) & 0xff;
   crc = (crc >> 8) ^ LO[t & 15] ^ HI[t >> 4]`, seed 0 carried from tuple to
   tuple. The two tables are CRC-16/ARC's except HI[15] = 0x4600 (0x4400 in
   CRC-16/ARC), byte for byte in both CONFIGMG.VXD files and DTPL.EXE
   (checked with a table search). "123456789" gives 0x593C, not 0xBB3D.
2. PCCARD `_GetCRC` walks function 0's view for every function of the
   card: the common chain, then function 0's chain. Linux's walker gives
   the same view with `TUPLE_RETURN_COMMON` on function 0. R, the
   configuration register base, comes from the walk's first CISTPL_CONFIG
   (four bytes at least, TPCC_RADR of (TPCC_SZ & 3) + 1 bytes); 0 without
   one. Each DEVICE, VERS_1, CONFIG, CFTABLE_ENTRY and MANFID tuple, in CIS
   order and every occurrence, contributes min(128, link) data bytes; an
   attribute-memory tuple whose data overlaps R stops at R; a VERS_1 ends
   after the NUL of its second string. Four uppercase hex digits.
3. `_CreateDeviceID` takes the name from the first VERS_1 (read with a
   128-byte buffer). No VERS_1, two bytes or fewer, or an empty first
   string give `UNKNOWN_MANUFACTURER` without product. Otherwise a counter
   starting at 7 counts every source byte: manufacturer bytes while it is
   below 116, product bytes (the raw string cut to 63 first) while it is
   below 120; only 0x20-0x7E are kept. The '-' before the product is
   written when the raw product is not empty (a lone string's 0xFF end mark
   counts as a product, as in PCCARD).
4. `_CreateMfcDevID`: `-DEVn` on every function of a card with two or more
   functions, function 0 included; the CRC is the card's.
5. `_SetupRegData` adds the hardware IDs `PCMCIA\Name[-DEVn]-CRC` and, when
   the MANFID manufacturer code is not FFFF, `PCMCIA\Name[-DEVn]-mmmm-cccc`;
   neither for UNKNOWN_MANUFACTURER (the device ID alone remains). There is
   no `PCMCIA\Manufacturer-Product` ID without a suffix: that text is only
   the DeviceDesc. CONFIGMG `_FixUpNameInPlace` uppercases each ID and
   turns blanks and commas into '_'.

The identity list is the CRC form, then the MANFID form; INF ranking gives
them 31 and 30. The package key keeps socket/function, takes the
manufacturer and card codes from the MANFID form (FFFF without one) and
hashes the first ID, so two cards with the same strings but different CIS
contents get different keys.

Deviations:

- A backslash in a card string is dropped; Windows keeps it, which would
  split the enumerator path of the instance.
- Function numbers of 10 or more are written in decimal; PCCARD writes the
  single character '0' + n.
- The MANFID form is left out when the two IDs would pass the 200-byte
  identity list (names longer than about 80 bytes).
- The CIS is read through Linux's cache, so a replacement CIS a Linux
  driver installed would be used; no NDIS client installs one.
- The expected values in the host tests come from a separate model of the
  disassembled routine (the KTI PE520 CIS gives 1EDF, its two-entry variant
  4387). No CIS paired with the ID a real Windows 98 machine reported was
  found; the first such card on hardware confirms or corrects this.

Host tests: `tests/host/pcmcia/drivers_test.c` (`test_windows_id`, the
CRC of both simulated client cards and removal), and
`tests/host/ndis/r34_pccard_installed.inc` (every ID form, the counters,
the 128-byte read, FFFF, ranks, keys and a CIS read that fails).
