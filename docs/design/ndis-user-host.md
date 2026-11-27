# ND14 user host implementation boundary

**Current admission policy:** fx-ndis supersedes this document's historical
per-image qualification/evidence gates. See [installed admission](ndis-admission.md)
and the [local NIC inventory](ndis-pack-inventory.md). Installed INF selection
and functional bring-up now admit the isolated NT5 host; all CPU/DMA ownership,
deadlines and quarantine rules remain. The older gate descriptions below record
the implementation's previous boundary, not an active evidence requirement.

Amendment 2 implementation decisions

Round 6 implements the lead's mediated-write decision. The shared
[PE mechanism](../../sdk/pe/pe.c) retains section write/discard permissions at
the original RVAs ([Microsoft section flags](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#section-table-section-headers)).
All executable pages, including writable INIT and code/data boundary pages,
remain user read-only. A user protection-write fault is decoded and committed
through the supervisor staging alias only after checking the whole destination
and immutable flag opcode/prefix sites. Revalidate sites before user return;
unsupported store instructions and tampering stop the adapter through the
existing fence/attempt path. Never grant temporary user write access.
[Intel's SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
defines the faulting instruction restart, ModR/M addressing, string progress
and arithmetic flags; REP stores are bounded to one element per trap, retaining
EIP until completion so the watchdog and STI shadow remain effective.
After MiniportInitialize returns, discardable spans are scrubbed and retired;
exclusive pages are revoked and released, while bytes sharing a live page are
scrubbed without freeing its backing. INIT stays resident through initialization,
following the [initialization section contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/writing-a-driverentry-routine).

The original images place import descriptors, lookup thunks and hint/name
records inside executable INIT. These are structured PE data, rather than x86
instructions. Collect their checked extents with the shared PE import mechanism
before IAT binding, merge them with relocation operand extents in the existing
bounded preparation workspace, and sweep the remaining bytes. This also handles
OFT fallback before binding destroys the name RVAs. Arbitrary unrecognized
bytes still refuse; never skip an entire INIT section or trust a filename.

The mediated scalar set is MOV (register/immediate/moffs), XCHG, ADD/OR/ADC/
SBB/AND/SUB/XOR, INC/DEC/NOT/NEG, XADD, CMPXCHG/CMPXCHG8B, SETcc,
BTS/BTR/BTC, shifts/rotates, POP r/m, and MOVS/STOS with optional REP. Stores
are at most eight bytes (PUSHA/PUSHAD frames are 16/32 bytes and ENTER displays
below are at most 128 bytes), REP commits
one element per trap, and shift loops
are at most 31 iterations. Integer condition codes, high byte registers,
signed bit-string indexing and effective addresses follow the Intel manuals;
undefined arithmetic flags are not treated as evidence. The shift/rotate
fixture compares defined results against actual native x86 instructions.
Round 7 adds the 16/32-bit memory forms of SHLD/SHRD, both immediate and CL
counts, from Intel [Volume 2B, SHLD/SHRD](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf).
Mask counts to five bits and execute at most 31 bit steps. Zero counts preserve
flags; other defined counts publish CF/SF/ZF/PF and one-bit OF. Preserve AF and
multi-bit OF, whose results are undefined. For 16-bit counts greater than 16,
Intel leaves the destination and arithmetic flags undefined; the mediator uses
the same bounded bit steps without claiming a particular CPU's undefined result.
LOCK forms refuse. Tests compare defined results against native x86 and check
refusal leaves memory, registers, virtual IF and STI state unchanged.
Non-flat segment stores, x87/MMX/SIMD and
stack writes outside the continuations below remain unsupported and
fault the host. This
does not claim arbitrary self-modifying code/control-flow correctness.

The existing relocation workspace holds at most 8192 merged data/operand
spans; the flag table retains its 2048-site ceiling. Image ownership can split
into at most 16 pin ranges within the existing ledger, before foreign entry.
Pin acquisition failure rolls back pre-entry allocation. Retirement has no
foreign callback active and holds delivery atomically; watchdogs stay enabled.
The private metadata remains charged by the existing sizeof-based reservation,
with no increase to the F6 ceiling. Shared pages stay protected even if their
last INIT executable bytes have been retired and only writable data remains.

The [Intel instruction reference](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
defines INT3's saved EIP as the address after the breakpoint. The loader therefore
records the opcode RVA, operand width and original opcode in kernel storage and
replaces only that byte. A single operand-size prefix is preserved. PUSHF saves
virtual IF; POPF and same-privilege IRET restore it while physical IF stays set
and IOPL stays zero. Stack accesses use checked, resident user copies. Unknown
breakpoints, changed site bytes, unsupported prefixes and privilege-changing
IRET frames stop the adapter. The table binds to the source image SHA-256.

The [PE relocation specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-reloc-section-image-only)
marks relocation operands, not a complete code/data map. A bounded sorted operand
table excludes those bytes from the linear sweep; immediates and displacements
are consumed by the instruction decoder. Unknown encodings fail patch preparation
closed. This sweep does not prove arbitrary control flow; exact binary runtime
qualification was still mandatory under the historical policy. Executable pages
remain read-only after patching; the former shared-page refusal is superseded
by the round 6 mediated-write mechanism above.

Round 5 comparison with the [PE section definition](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#section-table-section-headers)
and [Intel's instruction encodings](https://www.intel.es/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf): file alignment can leave an odd zero-filled
suffix in an executable section. At an established sweep boundary, a final
single `00` byte contains no PUSHF/POPF/IRET opcode or prefix. Preserve that
byte without asking the decoder for a nonexistent ModR/M byte. This exception
applies only to the last byte, equal to zero; truncated nonzero instructions,
prefixes and operands still refuse. Continue scanning all other mapped bytes,
including padding, so no flag site is excluded by trusting VirtualSize.
Preparation reports its actual failure RVA and reason and clears unpublished
site counts on failure. Code is still changed only after the whole sweep passes.
At round 5, writable executable sections and writable/code page sharing still
refused; round 6 supersedes those refusals as described above.

The exact part-2 inventory uses `UIU/e1000325.sys`, `UIU/e100b325.sys` and
`UIU/atnicm51.sys` as named by ND13. Same-name `Driver/D/` and `UIU/A1/`
files are different binaries and are not interchangeable qualification inputs.
Microsoft's [spin-lock initialization](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keinitializespinlock),
[IRQL restore](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kelowerirql),
[locked-page mapping](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmmaplockedpagesspecifycache),
[counted Unicode append](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlappendunicodestringtostring)
and [file-open](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwopenfile)
contracts require owned resident objects, exact restore state and NT statuses.
Process-local NT/HAL veneers must cross the scalar host service; metadata alone
does not implement an export. No kernel address may enter the user IAT.

This implements the f6-05 Amendment 2 mechanisms and native integration. It
qualifies no miniport. `profiles.c` is the sole production qualification
authority and contains no accepted record. Task creation, host initialization
and attachment therefore remain closed by default. A record must bind the
exact image SHA-256, revision/subsystem, measured BAR extents, independent source
mask/cause/stop operations and runtime evidence. Native IRQ registration
currently requires per-function masking; a line-only/exclusive fallback refuses
until registry admission can preserve that exclusivity. There is no user enable switch.
`ntimage_enter` and the older ring-0 execution route remain disabled permanently;
native entry uses a resident ring-3 dispatcher and kernel-owned continuations.
Host-model evidence does not replace the pending permitted runtime evidence.

Research and repository comparison

- [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
  Volumes 2 (CLI, STI, HLT, PUSHF, POPF, IRET) and 3A (I/O bitmap, paging,
  cache aliases): CPL3/IOPL0 traps CLI/STI/HLT; POPF does not virtualize IF.
  The old VGA switch changed only six bitmap bytes. The scheduler now resets
  the complete bitmap before installing the incoming VGA/NDIS grant, including
  on first activation. The FF sentinel remains denied. Host grants are private
  kernel records, conditioned on an active ownership generation; ordinary
  processes cannot inherit them. Large port allowlists still need timing
  qualification before admission.
- The explicit `NDIS_USER_FLAGS`/`RESTORE_FLAGS` scalar syscall protocol reads
  and restores virtual IF only. It is a shim protocol, not binary rewriting
  or transparent emulation of arbitrary flag instructions. Exact unprefixed
  CLI/STI/HLT #GP instructions are supported; other encodings fault the host.
  Physical IF stays set and IOPL stays zero on user return. Amendment 2's
  INT3 site table now supplements that explicit protocol. The executable
  fixture includes patched nesting, callee saves and an IRETD frame, and tests
  physical versus virtual IF separately. Execution is unproved in this sandbox.
- [Microsoft PE specification](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format):
  relocation uses execution VAs, not allocator pointers. The shared mechanism
  already supports distinct staging pointer/base; the old NDIS policy required
  kernel VAs. `ntimage` now has an explicit user policy and a pinned user
  staging allocator. Imports require process-local, pinned mappings and never
  accept a kernel export address. The exact 31 NT/HAL function veneers and
  `KeTickCount` data view are process-local; all NDIS exports remain f6-06 work.
  The instruction scan is diagnostic only, including for the old resident
  loader. Neither scan success nor CLI refusal establishes containment.
- [Upstream VFIO INTx source](https://raw.githubusercontent.com/torvalds/linux/master/drivers/vfio/pci/vfio_pci_intrs.c)
  checks/masks the function before notification and requires an exclusive
  interrupt without per-function DisINTx. Host admission requires a qualified
  masker for shared lines. Native mask/recheck operations must be supplied by
  a reviewed exact revision profile; none is qualified here. The existing
  synchronous registry Boolean cannot represent pending, so a separate
  generation/token-tagged pending publication and resolution API was added.
  Pending passes do not count as not-mine or advance the stuck-line counter.
  The dispatcher retains sole EOI ownership. Asynchronous not-mine results
  have a separate counter; rearm rechecks native cause before and after unmask.
- [VFIO documentation](https://docs.kernel.org/driver-api/vfio.html) explains
  why DMA needs an IOMMU. These i686 CPU mappings do not restrict device DMA.
  The existing PCI command fence is retained, with no D3 reset inferred from
  a PM capability. An unproved idle result retains backing for the boot.
  A driver properties UI must say this when f6-07 exposes admission.
- [Microsoft DPC rules](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/introduction-to-dpc-objects)
  and [spin locks](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keacquirespinlock)
  preserve deferred work and actual exclusion. The user-host queue serializes
  ordinary callbacks and allows only a higher ISR to nest. Virtual IF and an
  interrupt synchronization hold block ISR delivery, never the physical PIT.
  ND14 kill thresholds are ISR 5 ms, DPC 50 ms, passive 500 ms, lifecycle 10 s.
  Deadlines start at queue publication, include blocked/yielded time, and nested
  callbacks cannot extend an outer deadline. The existing 2 ms worker bound
  remains a dispatch/batch target; 50 ms is a kill threshold, not permission
  for a native worker to monopolize the CPU. The kernel top half still has
  its independent 50 us target and requires measured qualification.

The kernel user-return boundary delivers callbacks to a pinned process-local
dispatcher on separate resident callback stacks. It saves the interrupted
user context in kernel metadata, so an ISR can preempt an ordinary callback
without discarding the outer deadline. Completion accepts only the top
generation/token and restores that saved context, never a user-supplied frame.
An idle host parks in the kernel until trusted work notification; reporting
completion cannot grant an unbudgeted return to the abandoned driver stack.
TAKE is reserved and refused: the host cannot admit its own callbacks.
`native` supplies the position-independent dispatcher, blocked raw task
creation, resident stacks, private callback/result tokens and deferred IRQ
registration. DriverEntry can run before MiniportISR is registered. Its shared
argument vectors contain at most six stdcall arguments. f6-06 supplies NDIS
characteristics, adapter lifecycle and the netif upper edge; none is fabricated
by these lower-edge services.

Memory and teardown decisions

`as_map_borrowed` is restricted to raw device address spaces with no native
uaddr owner. It preserves PCD/PWT and marks aliases as borrowed. Ordinary
mapping/replacement cannot overwrite or convert these PTEs. Revoke and address
space destruction discard aliases and table ownership without freeing BAR or
DMA backing. These APIs are not exposed to ordinary mmap/fork/exec.

BAR grants require whole-page active claims without page rounding. Passive
grant admission checks all supervisor aliases and refuses conflicting cache
attributes. DMA grants use exact live F6 ledger tokens, not a PFN-only test;
WB RAM retains the direct map's cache type. A UC alias of WB RAM is refused.
Allocations come from the existing reserved F6 budget; no cap is increased.
Exact BDF/BAR extents, source masks and emergency stops still require a pinned
qualification profile before any grant can be used by foreign code.

Stop publishes FENCING and invalidates the generation before any teardown;
it masks, invokes the independent fence, detaches deliveries, transfers backing
to boot quarantine, revokes aliases, records the fault, then cancels the task.
Ordinary task exit/kill invokes the host stop hook first. The return boundary
prevents resumption and bypasses application signals. Scalar doorbells are
bounded and nonblocking. NT services copy fixed argument arrays and check each
user buffer; resident wait predicates and calibrated stalls enable physical
interrupts. Waits include cancellation in their predicate. A blocking wait inside
an active foreign callback currently stops with `user-wait-continuation-required`:
it cannot wait for that thread's own user ISR/DPC through a kernel continuation.
The NDIS layer must supply its asynchronous user wait bridge before qualifying
that path; no selected NT export is a wait entry point. Native process,
file and memory syscalls are not forwarded. Cancellation reaches the next
safe service return. A stuck native continuation is diagnosed after one tick and
retained, never forcibly reaped with live kernel ownership.

The watchdog runs after timer EOI over at most the existing two adapter slots,
including noncurrent tasks. Its nominal check interval is 1 ms. The nominal
maximum detection delay is one interval plus measured native IRQ-off/firmware
latency; no finite wall-clock bound against arbitrary SMM or kernel stalls is
claimed. Runtime timing evidence remains required.

Shared packet publications

`packet_ring` uses fixed pinned slots, bounded offsets and a kernel-private
cursor/token/ownership table. Acquire loads observe the process release
publication; producers must write descriptor and payload before publishing
the incremented cursor with a release store. The consumer snapshots each word
once, checks producer distance (including wrap), generation, slot, fixed
offset, length and live token, then copies into kernel-owned storage before
completion. Malformed snapshots are errors to quarantine at the adapter seam.
Driver writes during a copy can change packet content, never kernel bounds.

Slot reservation returns backpressure when all sixteen copied slots are owned.
Completion detaches ownership before a possibly reentrant callback, and token
wrap is refused. Notifications are hints: both sides drain their bounded
cursor state after every doorbell and before sleeping. `channel` implements
the two directions, RX credits, ordered TX descriptor reuse, minimum frame
padding, generation-checked completions and a kernel-owned notification epoch.
The host WAIT checks the epoch and parks under the same UP exclusion as
publication. Saturation refuses sleeping instead of wrapping into a lost wake.
Teardown invalidates the generation and errors every outstanding token once.
The future netif adapter must connect quarantine/interface-down to these APIs;
this directive does not implement f6-06's NDIS registration/data path.

Evidence and unclosed prerequisites

Host fixtures are authored synthetic code, never owner-pack inputs. They test
state machines, real production mapping loops and PE policies. The separate
i386 fixture attempts actual ring-3 CLI/STI/HLT and forbidden I/O plus faults
and patched virtual flag handling. Host signal handling cannot prove Ciuki
TSS loads, PIC sharing or real device stop. Required lead runtime evidence
remains a prerequisite for every qualification record. See `build/codex/f6-05-report.md`
for exact commands, failures, skips and remaining implementation work.

NT/HAL service boundary

The imported union is 22 NT kernel symbols and 10 HAL symbols. The process-local
veneer page preserves stdcall, register fastcall, cdecl and compiler-helper
stack cleanup; the kernel export addresses remain zero. The tick data page is
read-only and updated with the KSYSTEM_TIME high/low/high publication protocol.
Only the exported union has implemented veneers; unknown ordinals still refuse.

`nt_runtime` supplies nested priority restore records, callback-owned executive
locks, bounded tagged resident pools, owned MDLs/PFNs, deferred DPC insertion and
cancellation, synchronization/notification waits, semaphores and absolute/relative
100 ns timer conversion. Small allocations stay within a page; large ones are
page-aligned. A held lock or unmatched raise cannot escape callback completion.
DMA map-register reservations count worst-case unaligned physical pages against
the 64-register limit, not merely base buffer indices; start validates the original
MDL allocation, splits physical segments by qualified limits and obtains an
actual directional ledger pin. Completion unpins once with an acquire barrier.
Quarantine retains those pins. This is not device-DMA address containment.

[IoCompleteRequest](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-iocompleterequest)
requires exactly-once completion without held spin locks. Only upper-edge,
producer-registered IRPs with no lower device/completion chain are supported.
The producer supplies a private resident IoStatus view and byte bound. Completion
snapshots that view, detaches ownership and calls the native requester. Other
IRPs stop the adapter. f6-06 must keep generated requests within this restriction;
no general WDM stack is advertised. Stop cancels registered native requests once.

Counted UTF-16 copy/append, SLIST operations and integer helpers have explicit
bounds and x86 layouts. File opens are restricted to installer-declared immutable
support-file names and read access, with NT error results for missing files.
No system registry or filesystem namespace is exposed. The selected binaries
have no direct NT registry imports; NdisReadConfiguration and the installed
parameter materializer belong to the NDIS/installer layers. PCI reads bind to
the exact owned function; writes cannot touch the common header/command/BAR/W1C
status and require a qualification bitmap for device-specific bytes. The Linux
[configuration-mechanism implementation](https://kernel.googlesource.com/pub/scm/linux/kernel/git/jic23/iio/+/1da177e4c3f41524e886b7f1b8a0c1fc7321cac2/arch/i386/pci/direct.c)
and the existing native fence use serialized CF8/CFC transactions. Port and MMIO
services validate live claims, widths and owned extents, and perform native-width
accesses. Stalls longer than the existing calibrated 1 ms service refuse; no
requested delay is shortened. These bounds require exact-profile qualification.

Concrete source operations are available for qualification: PCI INTx Disable
and nondestructive Interrupt Status, following the [QEMU PCI implementation](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/pci/pci.c),
and byte-sized 8255x SCB M/cause access, following Intel's
[8255x manual](https://media.digikey.com/pdf/Data%20Sheets/Intel%20PDFs/8255x%2C82562%20Ethernet%20Controller%20Developer%20Manual.pdf)
sections 6.3.2 and 8.4. The latter preserves event masks and never acknowledges
causes before the miniport ISR. Both require exact-revision validation. Native
engine-stop hooks run before PCI decode removal; the independent command fence
always follows. `no_idle_proof` reports false explicitly, so uncertain backing
remains pinned instead of inferring idle from PCI readback or PM capability.
The flag emulator currently models virtual IF, without an architectural STI
one-instruction interrupt shadow. A profile requiring that precise pattern must
stay disabled pending the lead's supported-pattern review.

Round 9 continuation compares the three 3Com refusal offsets with the loaded
images and Intel's [CMP/Jcc/JMP definitions](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf)
and [MOVZX definition](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf).
The bytes belong to bounded switch index tables, referenced by a contiguous
32-bit CMP/unsigned-JA/MOVZX-byte/indexed-JMP sequence. At an established sweep
boundary, validate that complete sequence, its unsigned bound, register flow,
absolute operands and every reachable target-table entry against the existing
[PE relocation metadata](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#base-relocation-types).
Only then retain the exact byte lookup extent as structured data in the existing
bounded operand workspace. Require both tables to follow the sequence inside
its executable section, disjoint extents, executable non-table/default targets,
and existing checked pointer spans for the absolute operands/target entries.
No filename, padding pattern, guessed data suffix, optional ISA permission or
unknown-byte exemption identifies a table. Unsupported sequences retain the
ordinary sweep/refusal policy. This remains a linear preparation mechanism,
not a proof of arbitrary control flow; the isolated host, protected executable
pages, flag-site validation, mediated writes and fault containment remain.
The workspace and F6 ceiling do not grow. Authored tests must cover all accepted
register/bound/branch forms, target/extent/metadata corruption, unpublished
rollback and unknown bytes immediately after the exact table.

The same continuation adds mediated PUSHA/PUSHAD from Intel Volume 2B,
PUSHA/PUSHAD (pages 4-514–4-515). The current decoder already measures opcode
60 but the store mediator rejects it. Capture the original eight general
registers, including the pre-push SP/ESP, in a fixed 16/32-byte frame. The host
uses a flat 32-bit stack; operand size selects the stored words/doublewords,
while address-size override does not change that stack's address size. Validate
the fault against the complete destination and use the existing PE write and
immutable-site checks before publishing any memory/register/virtual-IF change.
Retire the instruction once after the complete store, retaining physical IF
and watchdog behavior. Reject LOCK/REP and unsupported segments. This adds no
allocation, PTE permission change or foreign callback; ENTER and other remaining
store encodings still need their own implementations and bounded tests.

Round 9 stack-store continuation compares Intel Volume 2B
[PUSH](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf)
and Volume 2A
[CALL](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf)
with the scalar protection-write mediator. Support near register/memory/immediate
PUSH and near direct/indirect CALL at word/dword width through the existing
supervisor alias. Snapshot source operands and ESP-relative effective addresses
before the decrement; sign-extend PUSH imm8, retain original PUSH ESP/SP and
truncate word CALL targets. Validate the complete write and immutable sites
before publishing memory, stack pointer, destination EIP or STI retirement.
Keep the flat 32-bit stack address size under 67. LOCK/REP, far transfers,
segment pushes and unsupported segment overrides still refuse. This adds no
allocation, PTE permission change, new target mapping or callback authority;
physical IF/watchdog/generation fencing remain in force. ENTER's final-stack
permission probe and overlapping frame-chain reads still need a separate
bounded implementation, as do the other previously listed store classes.

Round 9 ENTER continuation compares Intel Volume 2A
[ENTER](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf)
with the existing protection-write mediator. ENTER masks nesting to five bits,
copies up to thirty preceding frame pointers, appends its initial frame pointer,
and checks write permission at the final allocated stack address. The old access
seam cannot make that last nonmutating check. Add a private resident-write probe
for ordinary host memory and original PE section permissions; no PTE permission
or public SDK record changes. The host retains its flat 32-bit stack under 67;
66 selects word transfers and a partial BP update. The independent upstream
[i386 translation](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/target/i386/tcg/translate.c)
also distinguishes operand width from stack width. No QEMU execution is implied.

Stage the complete at-most-128-byte display before publication. Reads overlapping
earlier simulated pushes must see those staged bytes in architectural order,
including partial overlaps; an unreadable source or unwritable final stack
address refuses without modifying state. Validate all actual frame writes and
immutable flag sites before one store and instruction retirement. Keep virtual
IF, physical IF, STI retirement, watchdog and ownership behavior. This introduces
no allocation, new mapping or callback authority. Non-flat segments, other
unsupported store classes and original-driver runtime evidence remain work.

Round 9 INS continuation compares Intel Volume 2A
[INS/INSB/INSW/INSD, pages 3-451–3-453](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf)
with the remaining string-port-input refusal. Intel permits a port read before
a destination page fault. Emulating INS after that fault could consume a second
device value. Instead, retain each validated INS instruction's exact prefixes
in the existing private site table and replace its first byte with INT3 before
foreign entry. Preserve all RVAs and bytes after that first byte. This also
avoids executing REP/segment prefixes on the replacement breakpoint. Unrecorded
INS protection faults still refuse without a port read.

At the recorded breakpoint, validate the entire table and resident instruction,
the full destination and its original PE permissions, immutable-site exclusion
and live port ownership before reading one byte, word or dword through the
existing native port service. Ordinary resident writable destinations use the
same probe/write interface; a span partly inside the PE still refuses before
I/O. INS always uses flat ES, even with a segment override. Operand/address
prefixes select transfer width and DI/CX versus EDI/ECX independently. REP
commits one element and returns to the original instruction until its count is
zero; a zero count retires without a destination probe or port read. DF controls
the bounded index update. Preserve physical IF, virtual IF, STI retirement,
watchdogs, ownership and fault containment. Unsupported or duplicate prefix
groups refuse before patch publication. The existing 2048-site and 4 MiB F6
ceilings stay fixed; the additional original-prefix bytes are charged by the
existing sizeof-based resident reservation. No port access can be rolled back;
failed preflight performs none, and a failed native service/write stops the
adapter rather than replaying the consumed element. Original-driver and actual
Ciuki/i386 breakpoint/restart evidence remain lead work.

## Round 10: callback objects, PowerState and the Marvell/SysKonnect imports

Lead decision 3 (2026-11-27): implement the NT callback-object services and
`\Callback\PowerState` as Windows does, notified on the power transitions
CiukiOS performs. Sources: Microsoft
[ExCreateCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-excreatecallback),
[ExRegisterCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exregistercallback),
[ExUnregisterCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exunregistercallback),
[ExNotifyCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exnotifycallback)
and [Using a System-Defined Callback Object](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/using-a-system-defined-callback-object);
ReactOS [ex/callback.c](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ex/callback.c)
for the open/create split and
[potypes.h](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/xdk/potypes.h)
for the PO_CB numbers. The Marvell binary itself confirms PO_CB_AC_STATUS = 1:
its registered routine (RVA 0x68a0) acts only when Argument1 is 1 and reads
Argument2 as the A/C state.

* Callback objects and registrations are host pool identities, never kernel
  pointers. The three Windows system objects (`\Callback\PowerState`,
  `\Callback\SetSystemTime`, `\Callback\ProcessorAdd`) are permanent and accept
  multiple registrations; opening one creates the host's proxy. Driver-created
  objects are named, single or multiple as requested, temporary unless
  OBJ_PERMANENT, and local to the isolated host (cross-driver notification
  would need a cross-host path; none of the measured originals uses one).
  Statuses: unnamed STATUS_UNSUCCESSFUL, missing name with Create FALSE
  STATUS_OBJECT_NAME_NOT_FOUND, relative name STATUS_OBJECT_PATH_SYNTAX_BAD,
  empty components STATUS_OBJECT_NAME_INVALID, `\Callback` itself
  STATUS_OBJECT_TYPE_MISMATCH, a root directory handle STATUS_INVALID_HANDLE,
  invalid OBJECT_ATTRIBUTES STATUS_INVALID_PARAMETER; OBJ_CASE_INSENSITIVE
  selects folding. ExRegisterCallback returns NULL for a second registration on
  a single-callback object. References: each open and registration holds one;
  ObfReferenceObject/ObfDereferenceObject (fastcall) count them and the last
  release of a temporary object deletes it. Foreign objects, underflow, pool
  frees of identities and non-executable routines fault the adapter.
* ExNotifyCallback calls every registration in registration order, at the
  caller's IRQL, one kernel-owned INLINE call at a time, with the caller's
  frame parked in the existing NT wait slot and its deadline unchanged; it
  returns after the last routine returned. A routine unregistered meanwhile is
  skipped; unregistering the routine that is running would be a self-wait on
  Windows and faults.
* Kernel producer (`ndis_power_state_change`, `net.c`): PO_CB_SYSTEM_STATE_LOCK
  with Argument2 FALSE before CiukiOS leaves S0 (Stand by in
  `net_power_suspend`, shutdown/restart/forced Off in `net_power_quiesce`) and
  TRUE after `net_power_resume` re-enters S0; PO_CB_AC_STATUS on a change of the
  power provider's cached A/C state (polled at the host tick). Routines run at
  PASSIVE_LEVEL in registration order; the producer waits at most 2 s for them,
  the per-callback watchdog still owns a routine that does not return. The
  power manager's ordering (routines before device power IRPs) is preserved:
  the producer runs before any network device changes state.
* NdisScheduleWorkItem uses the same bounded deferred list: Routine(WorkItem,
  Context) at PASSIVE_LEVEL, FIFO, pending while the 16-entry host queue is
  full (never dropped), re-queueing a still-queued item faults, re-queueing from
  its own routine is allowed. A parked PASSIVE_LEVEL wait now admits PASSIVE
  work, as a Windows system worker thread runs while a driver thread waits;
  APC/DISPATCH waits do not.
* `ZwPowerInformation`: SystemPowerCapabilities (4, 0x4C bytes) and
  SystemBatteryState (5, 0x20 bytes) from the power provider's cache
  (power-button presence with ACPI, lid, Stand by as S1, S4/hibernate, S5
  soft-off, APM presence, batteries; mWh, mAh x mV and APM percent capacities;
  BATTERY_UNKNOWN_* encodings). Microsoft
  [CallNtPowerInformation](https://learn.microsoft.com/en-us/windows/win32/api/powerbase/nf-powerbase-callntpowerinformation)
  levels; ReactOS NtPowerInformation for STATUS_INVALID_PARAMETER (input buffer)
  and STATUS_BUFFER_TOO_SMALL. The policy levels (0, 1, 8) return
  STATUS_NOT_IMPLEMENTED until the G11 machine/desktop policy is mapped to
  SYSTEM_POWER_POLICY (the Marvell routine ignores that status).
* `\Device\PhysicalMemory` (ZwOpenSection/ZwMapViewOfSection/
  ZwUnmapViewOfSection, Microsoft wdm pages): exact or OBJ_CASE_INSENSITIVE
  name, read-only access only (a write access mask is STATUS_ACCESS_DENIED),
  PAGE_READONLY views in the current process, page-granular offset/size written
  back, at most four 128 KiB views. A view is installed only over firmware pages
  under the ACPI table-window policy (`acpi_firmware_extent` with the reserved
  tail, every page `pmm_is_reserved`, cache-alias check), mapped read-only and
  write-back at 0xB0000000 upward; kernel RAM and device windows stay outside
  the isolated host (STATUS_ACCESS_DENIED). The Marvell driver uses this to scan
  0xE0000-0xFFFFF for the RSDP and read the RSDT and its `ASF!` table.
* NDIS files (Microsoft NdisOpenFile/NdisMapFile/NdisUnmapFile/NdisCloseFile;
  ReactOS misc.c prefixes `\SystemRoot\System32\Drivers\` and reads the file
  at open): the installed package's own files first, then
  `<Windows>\SYSTEM32\DRIVERS`; the whole file is read once into host-owned pool
  (at most 32 KiB, four handles), NDIS_STATUS_FILE_NOT_FOUND,
  ERROR_READING_FILE (empty, unreadable or changing), RESOURCES and
  ALREADY_MAPPED as documented. Traversal components never leave the drivers
  directory. The Marvell driver opens `AcpiAsf.bin` and falls back to the
  physical-memory scan when it is absent.
* NdisInterlockedInsertHeadList/RemoveHeadList (ExInterlocked semantics, both
  neighbours validated), NdisGetCurrentSystemTime (KeQuerySystemTime: the time
  of day Win32 reports), NdisIMGetCurrentPacketStack (one zeroed 24-byte
  NDIS_PACKET_STACK after each host descriptor, StacksRemaining TRUE), and the
  bounded cdecl `strncmp` (unsigned bytes) and `wcslen`.

Static evidence: every one of the 76 named imports of `Driver/D/yk51x86.sys`
(SHA-256 `26dd216a…c373`) now resolves to an implemented export. Runtime gap
for the lead: the Marvell driver allocates its adapter context with one
NdisAllocateMemoryWithTag of 0x240C0 bytes plus its 4-byte header (RVA 0x84b7,
147,652 bytes), above the 64 KiB NT pool (`NT_POOL_BYTES`), so its
MiniportInitialize would receive NDIS_STATUS_RESOURCES; the pool size is a
measured memory-budget decision, not changed here.
