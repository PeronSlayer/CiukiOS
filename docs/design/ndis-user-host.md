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

## Round 11: driver pool, physical-memory views, the global \Callback namespace, power policy

Lead decisions of 2026-11-27 (directive fx-ndis, Round 11). Host-tested;
no original miniport has run (the runtime evidence is the lead's).

### Driver memory: measurement first (AGENTS.md)

Measured on this source state, with the canonical kernel flags
(`scripts/build_kernel.py` CFLAGS, i686) and the owner's driver:

| Item | Bytes | Pages | Source |
| --- | ---: | ---: | --- |
| `struct installed` (per adapter, `kpages` MM_NET) | 141,964 | 35 | i686 `sizeof`, round 14 (NDP v8): the manifest is no longer embedded (304,020 / 75 pages with the v7 manifest inside, round 13; 303,440 / 75 with v6; 301,388 / 74 with v5; 292,736 / 72 before the v5 file effects) |
| installed manifest record (per adapter, MM_NET, `ndis_package_find`) | 13,952 or more | 4 or more | round 15 (NDP v9): its own length, the 13,952-byte header plus the tail; Intel `e1e5132.inf` 8086:108B (180 values, 8 effects): 58,524 bytes, 15 pages (`build/codex/ndis-preview`). Round 14 (v8, v7 header): 162,092 or more; the 8086:105E model 217,068 bytes, 53 pages |
| of which `struct ndis_native` / flag table / flag workspace | 43,988 / 24,624 / 65,552 | | i686 `sizeof` |
| `struct ndis_channel_shared` | 50,320 | 13 | i686 `sizeof` |
| host runtime (dispatch, veneers, 8 stacks, channel, initial 64 KiB pool) | 163,840 | 40 | `ndis_native_prepare` |
| `yk51x86.sys` image (SizeOfImage 0x38380) | 233,472 | 57 | PE header |
| Yukon adapter context (one NdisAllocateMemoryWithTag, RVA 0x84b7) | 147,652 | 37 | disassembly |
| Yukon-2 per-port control blocks (MaxReceives x 0xd8, x 24; MaxTransmits x 0xd8; INF defaults 256/256) | 116,748 | 29 | disassembly + `yk51x86.inf` `[yk51x86.TxRxLE.params]` |
| Yukon-2 common buffers (RX 256 x buffer size, TX 256 x 1536 rounded to 128, list/status rings) | about 850,000 | about 208 | disassembly (RVA 0x12397, 0x126e3, 0x12820, 0x12053, 0x1157a); buffer sizes are runtime values |

Committed per Yukon-2 port at default parameters: about 1.8 MiB
(fixed host about 0.7 MiB, driver about 1.1 MiB), within one F6 promise.
Available memory on the baseline (`docs/design/hardware-baseline.md`): the
reference gate is 128 MiB; the repository's 128 MiB model leaves 56,983,552
free bytes with a full 16 MiB cache (`docs/validation/2026-10-19-f3-47-disk-cache.md`),
the T23 (512 MiB) boot records 126,816 free NORMAL pages
(`docs/validation/f1-70-fat-mount-budget.md`). No 64 MiB measurement exists
(the 64 MiB gate is not established, hardware-baseline contract issue 1). The
network promise is 1024 MM_NET pages (4 MiB, `docs/validation/fx-bootmap.md`);
the image's net region and the moved lwIP objects were 522 pages (2,138,112
bytes) in the last built `VMM.ELF` (main, 2026-10-29), leaving about 1.9 MiB
for NDIS hosts. A Yukon-2 at default parameters therefore fits; a dual-port
card or larger MaxReceives may not, and then fails as Windows does (NULL from
the pool, NDIS_STATUS_RESOURCES from MiniportInitialize), never by a fixed
64 KiB bound. Lead run to confirm: `ndis-yk51x86-memory` (below).

### Driver memory: the pool grows per allocation

Microsoft [ExAllocatePoolWithTag](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exallocatepoolwithtag):
"returns NULL if there is insufficient memory in the free pool"; a request
of PAGE_SIZE or more is page aligned, smaller ones are 8-byte aligned and
"do not cross page boundaries". No size bound is documented. The NT runtime
(`nt_runtime.c`) now keeps the 64 KiB arena as Windows' initial nonpaged pool
and, when it cannot satisfy a request, grows like the expansion nonpaged
pool: a new page for small requests, or a physically contiguous run of its
own for a request of a page or more, at the host's expansion window
(`runtime_base + 0x04000000`, at most 4 MiB, the F6 promise). `native.c`
`nt_grow` takes zeroed contiguous pages, charges them to MM_NET only while
the live ledger stays within the 1024-page promise, pins them and borrows them
writable into the host; `nt_shrink` returns a run when its last allocation is
freed (an uncertain unpin keeps the run retained, never reused). Records are
kernel-private, sorted by address (binary search) and grow through `nt_store`
(`kpages`, MM_NET, same promise): there is no allocation-count bound either.
MDL PFNs, DMA segments and NdisMAllocateSharedMemory physical addresses come
from the buffer's own run. The quota, the PMM and the promise are the only
limits; exhaustion is an ordinary NULL/NDIS_STATUS_RESOURCES.

### Physical-memory views

`\Device\PhysicalMemory` now serves what a driver legitimately maps, with the
isolation kept: firmware pages (read-only, the ACPI table-window policy), the
host's own pool runs (its allocations and common buffers; write-back,
read-write with SECTION_MAP_WRITE and PAGE_READWRITE) and its own device's
admitted memory BARs (the BAR grant's cache attributes). A pool view holds
its run until unmapped. Any other range is refused with STATUS_ACCESS_DENIED
and the log line `[ndis] physical view refused driver=<file> range=0x...-0x...
access=read|read-write`, so a driver that needs more shows up. Firmware stays
read-only (a writable view of ACPI/NVS would let a driver corrupt tables the
kernel uses). Microsoft [ZwMapViewOfSection](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwmapviewofsection)
warns against mapping `\Device\PhysicalMemory` ranges a driver did not
allocate, and [MmMapIoSpace](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmmapiospace)
is the documented path to device registers; both classes are served. View
space: 64 MiB at 0xB0000000, eight views, first fit.

### The global \Callback namespace

Microsoft [Callback Objects](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/callback-objects):
"A driver can create a callback object, and other drivers can request
notification"; [ExCreateCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-excreatecallback)
opens an existing object on behalf of the caller and ignores
AllowMultipleCallbacks when opening. Driver-created objects are now kernel
records (16) shared by every driver host that joined the namespace; each host
holds a proxy identity in its own pool. Ownership is that of other named
objects: the record lives while a host's proxy references it, or while it is
permanent (OBJ_PERMANENT); names compare case-insensitively only with
OBJ_CASE_INSENSITIVE. One registration clock orders all hosts' routines. An
ExNotifyCallback chain runs the caller's own routines INLINE (as before) and
another host's routines in that host (its isolated address space) as a
PASSIVE step, or a DISPATCH step for a DISPATCH_LEVEL caller, while the caller
stays parked; a single-callback object takes one registration across hosts. A
host that stops leaves the namespace: its references drop and a caller parked
on its step continues without it; a step that never returns is the caller's
callback watchdog's.

### ZwPowerInformation levels 0, 1 and 8

SYSTEM_POWER_POLICY (232 bytes; Microsoft [SYSTEM_POWER_POLICY](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-system_power_policy),
[POWER_ACTION_POLICY](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-power_action_policy),
[SYSTEM_POWER_LEVEL](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-system_power_level);
NUM_DISCHARGE_POLICIES 4 and the enumerations from Wine's `winnt.h`; Revision
1 as ReactOS powrprof validates). Level 0 is the AC policy, 1 the battery
policy, 8 the policy of the source in use (battery only when the provider
reports the AC line off). The settings are the console desktop's: call 73
POLICY version 2 (`struct ciuki_power_policy2`, abi.h) carries the active
scheme's timers for both sources, the alarms, the machine's power button, lid
and hibernation and the standby password; before a desktop reported them the
kernel uses the CiukiOS defaults (`ndis_nt_power_defaults`, checked against
`apps/desktop/power_policy.c` by a host test). Mapping: Shut down
PowerActionShutdownOff, Stand by PowerActionSleep (S1) when available,
Hibernate PowerActionHibernate when available and enabled, otherwise Shut down
(CiukiOS's own fallback); Flags QUERY_ALLOWED|UI_ALLOWED, LOCK_CONSOLE and
WinLogonFlags LOCK_ON_SLEEP with the standby password; Idle is the "System
standby" timer while Stand by is available; VideoTimeout and SpindownTimeout
are the monitor and disk timers; the critical and low alarms are
DischargePolicy[0] and [1] (EventCode TEXT/SOUND, OVERRIDE_APPS for "Force");
BroadcastCapacityResolution 3 (G11's 3 % steps); throttles 100 (never
throttled). Setting the policy through levels 0/1 with an input buffer returns
STATUS_NOT_IMPLEMENTED (a driver changing the user's settings needs a lead
decision).

### \Callback\SetSystemTime

Microsoft [system-defined callback objects](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/using-a-system-defined-callback-object):
SetSystemTime routines run whenever the system time changes; neither
argument is used. The kernel clock (`proc/clock.c`) now counts steps of the
system time (`file_clock_generation`: a set, a non-slew adjustment such as
an SNTP step or Date/Time Properties, the reseed after resume; slews do not
count) and each driver host's tick (`native.c` `time_changed`, beside the
A/C poll) notifies `\Callback\SetSystemTime` with (0, 0) once per change it
observes: one PASSIVE call per registration, in registration order. Host
tests: the counter in `tests/host/proc/localtime_test.c`, the delivery in
`tests/host/ndis/nt_runtime_test.c`.

### Lead runtime evidence (Round 11)

Host tests cover the mechanisms above; these runs are the lead's QEMU or
hardware step (none ran in this lane):

* `ndis-yk51x86-memory`: install the Marvell/SysKonnect package disabled on a
  Yukon-2 (1148:4320), enable it, and record the driver host's committed
  pages (pool runs, image, runtime) and the MM_NET ledger after
  MiniportInitialize; expected within the 1024-page promise at the INF
  defaults, NDIS_STATUS_RESOURCES (never a host fault) when larger
  MaxReceives exceed it.
* `ndis-physmem-views`: the same driver's `\Device\PhysicalMemory` use on the
  T23/E500 firmware (RSDP scan 0xE0000-0xFFFFF, RSDT and `ASF!` views
  read-only) and one refused RAM range with its `physical view refused` log
  line.
* `ndis-callback-shared`: two installed miniports, one creating a named
  callback object and the other registering on it; a notification reaches
  the second host's routine in global registration order, and stopping one
  host leaves the other's registration working.
* `ndis-powerpolicy-levels`: a miniport querying ZwPowerInformation levels
  0, 1 and 8 before and after the user changes the power scheme in Power
  Management Properties; the returned timers and actions follow the scheme.

### Round 18: compiler data between functions in a code section

The owner's Marvell/SysKonnect `yk51x86.sys` (both pack copies) stopped the
production loader's flag sweep with `instruction-invalid-group`: at RVA
0xa830 (0xbc70 in the `UIU` copy) the compiler placed a constant, `ff ff ff
ff ff ff 00` (the Ethernet broadcast address), between two `int3` padding
runs inside `.text`. `FF /7` has no encoding (Intel SDM vol. 2, opcode map
table A-6, group 5), so the linear sweep could not continue.

Rule (`flags.c` `data_island`): bytes that do not decode, starting right
after a decoded `int3` and ending at the next `int3` byte, at most 4,096
bytes, are data when none of them is a flag or input opcode (9C PUSHF, 9D
POPF, CF IRET, 6C/6D INS) and no relocation operand crosses them. This keeps
the mediation sound: an instruction starting inside such bytes has only
those bytes before its opcode, or reaches the closing `int3` (CC is no
prefix), so its opcode is one of those bytes or the `int3`, never a site to
patch; every offset of the `int3` run is an instruction boundary, so the
sweep is aligned again after it. Anything else still refuses with the
decoder's reason. Windows itself loads such a driver (in ring 0 nothing is
decoded); the rule only lets the user host load what Windows loads.

Host evidence: `loader_test.c` `data_islands` (accepted island; POPF,
PUSHF, IRET and INS bytes inside it, no preceding `int3`, a relocation
operand inside it: refused at the island's RVA). The owner's pack through
the production user-host loader (`originals_load_test.c`, run by
`test_loader.py` when the pack is present; read-only): both `yk51x86.sys`
copies now load (PE policy, relocation to a user VA, every import bound to
an implemented export, flag-site patch, code seal). Census of the pack's
118 NDIS images (`.sys` importing NDIS.SYS): 16 load, 102 refuse; the
refusals are missing exports (the commonest: `_allrem`, `_allshl`,
`_aulldiv`, `NdisGetSystemUpTime`, `IofCallDriver`, `sprintf`,
`KeQuerySystemTime`, CRT `memset`), 8 relocation tables beyond the operand
table (`flag-relocation-operands-invalid`, Intel PRO/Wireless w29n51 and
w70n5 family), 4 non-i386 images (EL99XN5A/I, Itanium/AMD64) and 2 more
undecodable instructions. DriverEntry, MiniportInitialize, IRQ/DMA and
packets remain the lead's QEMU/hardware runs.

### Round 19: the exports the pack's miniports import

Lead decision 5 (2026-11-29): implement the NDIS and kernel exports the
owner's pack imports, Realtek `Rtnic.sys`'s seven first, then by how many
drivers each unlocks, ported from ReactOS where it implements them.
Census tool: `build/codex/r19/census.py` (every unimplemented import of
each pack `.sys` importing NDIS.SYS, greedy unlock order); before 16 of 118
images had no missing import, after 47.

NT/HAL (`nt_services.c` operations 53-99, `exports.c`):

| Export | Model | Source |
| --- | --- | --- |
| `_allrem`, `_aulldiv`, `_aullrem` | trap, stdcall 16, EDX:EAX result; remainder takes the dividend's sign; zero divisor: contained fault (#DE on Windows) | ReactOS 0.4.15 `sdk/lib/crt/math/i386/allrem_asm.s`, `aulldiv_asm.s`, `aullrem_asm.s` |
| `_allshl`, `_allshr`, `_aullshr` | native veneer, MSVC register convention (EDX:EAX, CL) | ReactOS `allshl_asm.s`, `allshr_asm.s`, `aullshr_asm.s` |
| `ExAllocatePoolWithTag`, `ExFreePool` | trap; `POOL_TYPE` masks (1 paged, 4 cache-aligned: 64 bytes, 16 raise: contained fault); zero bytes gives a minimal block | wdm.h `POOL_TYPE`; ReactOS `ntoskrnl/mm/ARM3/expool.c` masks |
| `ExInitializeNPagedLookasideList` | trap; x86 `GENERAL_LOOKASIDE` (no cache alignment for drivers), Depth 4, MaximumDepth 256, Type NonPagedPool\|Flags, default Allocate/Free = the two pool veneers; ListEntry an empty head (the balancer list is kernel-private) | ReactOS `ntoskrnl/ex/lookas.c`, `sdk/include/xdk/extypes.h` |
| `ExDeleteNPagedLookasideList` | native loop: the kernel step pops one entry (EAX) and returns the list's Free (EDX); the veneer calls Free in the driver's context | ReactOS `lookas.c` |
| `ExInterlockedPopEntrySList`, `ExInterlockedPushEntrySList` | trap, fastcall (push: lock on the stack, `ret 4`); any alignment, lock unused | ReactOS `ntoskrnl/ex` (lock ignored) |
| `KeQuerySystemTime`, `KeQueryTickCount`, `KeQueryPerformanceCounter` | time of day; the KeTickCount KSYSTEM_TIME page (High1/High2 retry), else the monotonic clock / 1 ms; the monotonic 100 ns clock at 10 MHz | ReactOS `ntoskrnl/ke/clock.c` |
| `KeRaiseIrqlToDpcLevel`, `KeLowerIrql` | the host's IRQL stack | HAL |
| `memcpy` (overlap-safe as the MSVC i386 CRT), `memset`, `strlen` | native veneers (string instructions; DF restored) | MSVC CRT semantics |
| `strrchr`, `strstr`, `wcscpy`, `wcsstr`, `atoi`, `strncat`, `_wcsupr` | trap, bounded (65,536 units; searches at most 32 Mi comparisons); `_wcsupr` the shared Unicode simple uppercase | MSVC CRT semantics |
| `sprintf`, `_snprintf`, `_vsnprintf`, `DbgPrint` | trap; MSVC printf: flags, `*` width/precision, `h l L ll I I32 I64 w`, `d i u o x X c C s S Z p n`; `_snprintf` NUL only when shorter, -1 when cut; floating point is a contained fault naming it; DbgPrint logs one sanitised line (160 bytes, 64 per host) | MSVC CRT documentation |
| `InterlockedExchange`, `ExInterlockedAddLargeStatistic` | native veneers (XCHG; LOCK ADD/ADC) | Windows x86 kernel |
| `RtlInitAnsiString`, `RtlAnsiStringToUnicodeString`, `RtlUnicodeStringToAnsiString`, `RtlFreeUnicodeString`, `RtlUnicodeStringToInteger` | shared counted-string helpers (`nt_runtime.c`); Windows-1252; an unmappable unit becomes `?` as the single-byte RtlUnicodeToMultiByteN does; partial copy with STATUS_BUFFER_OVERFLOW | ReactOS `sdk/lib/rtl/unicode.c` |
| `READ/WRITE_PORT_BUFFER_UCHAR/USHORT/ULONG` | trap; each transfer through the port grant check; buffer moved in 256-byte chunks | HAL |
| `MmMapIoSpace`, `MmUnmapIoSpace` | the `\Device\PhysicalMemory` view classes (own BARs read-write, firmware read-only, own pool), IRQL <= DISPATCH; NULL for refused (recorded) or above-4 GiB ranges | Microsoft wdm |

NDIS (`ndis_exports.def`, appended): `NdisInitUnicodeString`,
`NdisInitAnsiString`, `NdisInitializeString`,
`NdisAnsiStringToUnicodeString` (ReactOS `drivers/network/ndis/ndis/string.c`);
`NdisAllocatePacketPoolEx` (count + overflow, clamped to 0xffff),
`NdisPacketPoolUsage`, `NdisGetPoolFromPacket`,
`NdisGetFirstBufferFromPacket(Safe)`, `NdisBufferVirtualAddress`,
`NdisGetBufferPhysicalArraySize`, `NdisUnchainBufferAtBack`,
`NdisCopyFromPacketToPacket(Safe)` (ReactOS `buffer.c`; chains bounded by
the host's buffer table, a longer chain is a cycle and a contained fault);
`NdisGetSystemUpTime` (ReactOS `misc.c`: milliseconds); `NdisMRemoveMiniport`
(Microsoft NDIS 5.1; not in ReactOS): the request is recorded and the
installed-adapter worker halts the adapter through the service-stop path,
then Device Manager shows `removed_by_driver`; not a fault, the next boot
starts it again. Packet and buffer pools now accept up to 0xffff
descriptors (formerly 64) and an empty pool (ReactOS); descriptors are
still allocated on demand and the live-object table (64 objects, 32 MDLs
per host) bounds how many exist at once.

Native veneers: the veneer table gains filler slots for bodies longer than
32 bytes (`memcpy`, 39 bytes, spans two); a native body that traps carries
its own operation number (`push imm8`, patched at emission). The NT table is
100 slots plus KeTickCount (`NDIS_NT_EXPORTS` 101); with the 122 NDIS slots
the veneers end at byte 7,360 of the two veneer pages (8,192). NASM 2.16
listing of the native bodies (bytes in `nt_services.c`):

```
_allshl:  cmp cl,64 / jae z / cmp cl,32 / jae m / shld edx,eax,cl / shl eax,cl / ret
          m: mov edx,eax / xor eax,eax / and cl,31 / shl edx,cl / ret ; z: xor eax,eax / xor edx,edx / ret
_allshr:  cmp cl,64 / jae s / cmp cl,32 / jae m / shrd eax,edx,cl / sar edx,cl / ret
          s: mov cl,63 ; m: mov eax,edx / sar edx,31 / and cl,31 / sar eax,cl / ret
_aullshr: as _allshl with shrd/shr and the halves exchanged
memcpy:   push esi/edi; edi,esi,ecx from the stack; eax=edi; edi>esi: std, copy from the ends, cld; else rep movsb
ExDeleteNPagedLookasideList: push ebx; l: lea ecx,[esp+8]; push op; pop ebx; mov eax,NDIS_USER_NT; int 80h;
          test eax,eax; jz d; push eax; call edx; jmp l; d: pop ebx; ret 4
```

Host evidence: `nt_runtime_test.c` round 19 services and nine contained
faults (divide by zero, unreadable SList, `%f`, unowned port, port buffer
outside the user range, unterminated string, lookaside at IRQL 3 or without
the veneer table, ExFreePool of a foreign address); `nt_native_test.c`
(`-m32`, `test_userhost.py`) executes the production veneer page as i386
code: 486 shift cases against C, overlapping `memcpy` both ways (DF clear
afterwards), `memset`/`strlen`, fastcall XCHG/ADD-ADC, stdcall 64-bit
results, a driver-style lookaside allocate/free/delete with the
ExFreePool veneer and with a driver Free routine, variadic `sprintf`
reading the caller's real stack; traps are UD2 instructions emulated by a
SIGILL handler that calls `ndis_nt_service` as `userhost_kernel.c` does.
`miniport_test.c` round 19 NDIS services and five contained faults.

Structural census after the round (`originals_load_test.c`, the owner's
pack read-only): 33 of 118 NDIS images load (16 before), every Realtek
`Rtnic.sys`/`Rtlnic.sys`/`Rtlnicxp.sys` copy among them (asserted), with
the SiS `SiSGbe2K/XP`, Intel `E1000325/E1000NT5/E1e5x32`, Cisco
`PCX504.sys` and `Express.sys` images. The import resolutions exposed two
flag-sweep refusals not seen before: `instruction-invalid-group` (8: the
Atheros/Cisco `ar5211.sys`/`csco21.sys` family, RVA 0x438, data in the
code section) and `instruction-outside-i686-policy` (6: Broadcom
`bcm4sbe5.sys`, Intel `ixgb325.sys`, MSVC switch byte-index tables after
a jump table, e.g. `0f 0f 0f ...` at RVA 0x42fe). The next exports by
unlock count: `NdisMAllocateSharedMemoryAsync` (4 3Com images),
`NdisWriteConfiguration` (9 images; 39 import it), `NdisOpenProtocolConfiguration`,
`IoReleaseCancelSpinLock`, the PC Card attribute-memory pair (fx-cardbus),
`ZwOpenKey`/`ZwQueryValueKey` (4 Intel), the contiguous-memory trio, and the
WDM IRP path (`NdisMGetDeviceProperty`, `IoBuildSynchronousFsdRequest`,
`IofCallDriver`: 10 Broadcom `bcmwl5.sys`).

### Round 20: floating-point formats, configuration writes, the WDM IRP path, the service key, compiler switch forms

Lead decisions of 2026-11-29 10:51 (dev diary round 20 directive): floating
point in `sprintf`/`DbgPrint` as NT formats it; `NdisMRemoveMiniport`
confirmed (no change); then `NdisWriteConfiguration`, the Broadcom set with
a small IRP model, the PC Card calls, the Intel e1000 registry calls; the
Microsoft compiler's jump-table forms in the flag sweep; and the relocation
operand limit lifted (memory-bounded).

**Floating point** (`nt_services.c` `crt_float`). ReactOS 0.4.15
`sdk/lib/crt/printf/streamout.c` `format_float` is the NT CRT port the lead
named, but it keeps 17 digits after the point, pads the rest and leaves
`%a` as a FIXME. The conversion therefore follows the legacy msvcrt mode of
Wine 10.0 `dlls/msvcrt/printf.h` (`pf_output_fp`, `pf_output_hex_fp`,
`pf_output_special_fp` with `legacy_msvcrt_compat` and `three_digit_exp`),
whose conformance tests (`dlls/msvcrt/tests/printf.c`) record native
msvcrt's results, plus the native behaviour Wine marks TODO: the MSVC CRT
converts through 17 significant digits (`$I10_OUTPUT` via `_fltout2`) and
rounds the requested precision from that string (`"%.30f"` of 1/3 is
`0.333333333333333310000000000000`). Rounding is half up, the exponent has
at least three digits, `%g` trims trailing zeros unless `#`, `%a` prints 13
hexadecimal digits (a digit of 8 or more rounds up), and infinity/NaN print
Microsoft's pre-2015 forms (`1.#INF00`, `-1.#IND00`, `1.#QNAN0`, rounded as
text: `"%.2f"` of infinity is `1.#J`, documented in Microsoft's "Format
specification syntax: printf and wprintf functions"). Wine keeps left
alignment on the suffix of a special value (`-1.#INF  `); native msvcrt
builds the whole text first, so a left-aligned field pads after it here.
The conversion is integer-only: exact decimal digits from a base-10^4
big number (2^-1074 has 751 significant digits; 200 limbs), no `double`,
no soft-float helper, no x87 or SSE instruction in the kernel object (the
kernel is built with `-mno-80387`; `test_kernel_printf_integer_only` checks
the object). The driver's FPU state, which `KeSaveFloatingPointState`
exists to preserve around kernel floating point, is therefore never
touched. The double is read as its 64-bit pattern from the argument list;
MSVC `long double` is the same 8-byte double. A bounded output that is full
(`_snprintf`/`_vsnprintf` past count, DbgPrint past its 160-byte line) stops
formatting, because the result no longer depends on the rest (-1, or the
bounded line): a field of up to 2^31-1 characters no longer runs in the
kernel character by character.

**NdisWriteConfiguration** (`ndis_services.c`, `native_ndis.c`). ReactOS
0.4.15 `drivers/network/ndis/ndis/config.c`: NdisParameterInteger and
HexInteger are written as REG_SZ text in base 10 and 16
(RtlIntegerToUnicodeString: unsigned, uppercase, no prefix), String as
REG_SZ, MultiString as REG_MULTI_SZ (missing terminators added), Binary as
REG_BINARY; another type is NDIS_STATUS_NOT_SUPPORTED. The value replaces
one of the same name under the handle's key or is added (Microsoft
NdisWriteConfiguration). Strings are stored in the system code page; a
character it cannot represent fails the write, as Windows 98's ANSI
registry refuses it (round 16 decision 1). The store is kernel-owned
(`struct ndis_config_write` list in the adapter's `ndis_native`), outlives
configuration handles and host restarts within the boot, and is read before
the package's values by NdisReadConfiguration. Its total is bounded at 1 MiB
so a driver writing names in a loop cannot exhaust kernel memory (beyond it:
NDIS_STATUS_RESOURCES). Persistence across reboots needs a SYSTEM-store
record and is a decision for the lead (report).

NdisReadConfiguration now converts as ReactOS does: a REG_SZ value read as
NdisParameterInteger (base 10) or NdisParameterHexInteger (base 16) whose
characters are all digits of that base is returned as NdisParameterInteger
(IsValidNumericString, RtlUnicodeStringToInteger). INF Ndi parameters are
REG_SZ and drivers read them as integers; before this round they were
returned as strings, so a driver reading `IntegerData` would have read the
string's length words. Microsoft's page says ParameterType "is ignored in
Windows NT and later" for the reported type; the conversion follows the
NT implementations that run INF-installed drivers (ReactOS, ndiswrapper).

**The WDM IRP path** (`nt_services.c` operations 100-101,
`ndis_services.c`). The pack's IRP users: Broadcom `bcmwl5.sys` sends
IRP_MJ_PNP/IRP_MN_QUERY_INTERFACE for `GUID_PCMCIA_INTERFACE_STANDARD` (to
program a 16-bit PC Card memory window; only when its bus type is
PCMCIABus, 8) and NVIDIA `nvefd*.sys` queries a private interface (those
also import `NVNRM.SYS`, absent). Implemented after ReactOS 0.4.15:

| Export | Model | Source |
| --- | --- | --- |
| `NdisMGetDeviceProperty` | each non-NULL output: the PDO (DEVICE_OBJECT record, FILE_DEVICE_CONTROLLER, DO_BUS_ENUMERATED_DEVICE, StackSize 1, AttachedDevice = FDO), NDIS's FDO (FILE_DEVICE_PHYSICAL_NETCARD, StackSize 2), the next device object (the PDO: no filter), raw and translated CM_RESOURCE_LISTs (one PCIBus full descriptor with NdisMQueryAdapterResources' partial list; translated interrupt: vector 0x30+line at IRQL 27-line) | `drivers/network/ndis/ndis/miniport.c`, `drivers/bus/pci/fdo.c`, `hal/halx86` PRIMARY_VECTOR_BASE/VECTOR2IRQL |
| `IoBuildSynchronousFsdRequest` | IoAllocateIrp layout in pool (IRP 0x70 + StackSize x 0x24, CurrentLocation StackSize+1), the next location's major; READ/WRITE to a device without buffered/direct I/O: UserBuffer, Length, ByteOffset; UserIosb/UserEvent recorded | `ntoskrnl/io/iomgr/irp.c` |
| `IofCallDriver` | fastcall; only an IRP this host built, only to the PDO; CurrentLocation/CurrentStackLocation stepped, DeviceObject set; the PCI PDO's IRP_MJ_PNP dispatch: READ_CONFIG/WRITE_CONFIG of PCI_WHICHSPACE_CONFIG (a partial transfer is STATUS_UNSUCCESSFUL, Information 0; other spaces fail on PCI), QUERY_INTERFACE STATUS_NOT_SUPPORTED (no interface table is provided yet; the answer for PCMCIA_INTERFACE_STANDARD on a PCI device), other minors keep the sender's status; other majors STATUS_INVALID_DEVICE_REQUEST. Completion as IofCompleteRequest for a synchronous FSD IRP: IoStatus to UserIosb, UserEvent set, IRP freed. A completion routine on the location is a contained fault (`nt-irp-completion-routine`; it would be a call back into the driver) | `irp.c` IopfCallDriver/IofCompleteRequest, `drivers/bus/pci/pdo.c` PdoPnpControl/PdoQueryInterface/PdoReadConfig/PdoWriteConfig |

**PC Card attribute memory** (`NdisReadPcmciaAttributeMemory`,
`NdisWritePcmciaAttributeMemory`): ReactOS `hardware.c` calls
HalGet/SetBusDataByOffset on PCMCIAConfiguration, which transfers nothing
for an adapter that is not on a PC Card socket. The services take an
optional socket-layer hook (`ndis_service_ops.attribute`, the fx-cardbus
interface: bytes transferred at an attribute-memory offset); without it they
return 0 as Windows' PCI bus driver answers.

**The service key** (`nt_services.c` operations 102-103). The host
contract (ND11) scopes ZwOpenKey/ZwQueryValueKey to the installed
adapter/service view. Intel `e1e5032.sys` opens the RegistryPath DriverEntry
receives and reads `MaxDevices` (KeyValueFullInformation). DriverEntry now
receives the NT RegistryPath,
`\Registry\Machine\System\CurrentControlSet\Services\<service>` (it was
`\Registry\Machine`). ZwOpenKey opens that key and the keys below it that
the package's `service/` values name (absolute or relative to an open key,
case-insensitive; `.`/`..`/empty components and every other key:
STATUS_OBJECT_NAME_NOT_FOUND; a bad RootDirectory: STATUS_INVALID_HANDLE);
ZwQueryValueKey returns KeyValueBasic/Full/Partial/FullAlign64/
PartialAlign64Information with ReactOS 0.4.15 `ntoskrnl/config/cmvalche.c`
CmpQueryKeyValueData's rules (STATUS_BUFFER_TOO_SMALL below the fixed part,
STATUS_BUFFER_OVERFLOW with what fits and the full ResultLength, DataOffset
aligned to 4 or 8 bytes, -1 without data), strings in UTF-16 with their
terminators; ZwClose closes key handles. PASSIVE_LEVEL only.

**Switch tables** (`flags.c` `switch_data`, lead decision 4). Two more
encodings of the guarded byte-remapped switch the sweep already accepted:
Visual C++ 6's `XOR dest,dest; MOV dest8,byte [index+lookup]` (Broadcom
`bcm4sbe5.sys` RVA 0x3524; dest EAX/ECX/EDX/EBX, not the index) and the
unoptimized `CMP dword [EBP+disp],bound; JA; MOV index,[EBP+disp]` of the
same frame local before the MOVZX (Intel `ixgb325.sys` RVA 0x4767). The
table checks are unchanged (HIGHLOW metadata for both operands and every
target, targets in executable sections outside the tables, tables after the
code, exact lookup extent).

**Relocation operands** (`flags.h`, `flags.c`, `installed.c`). The
workspace keeps its 8,192-entry initial array; a larger table (Intel
PRO/Wireless `w29n5x`/`w70n5x`) is counted first and grown once through the
binding's allocator (network-owned pages), bounded only by the memory it
returns (refusal `flag-relocation-memory`), and released when the patch ends
or the image unloads; without an allocator the initial array stays the
limit.

**Further census exports** (Remaining item 1, by unlock count):

| Export | Model | Source |
| --- | --- | --- |
| `NdisMAllocateSharedMemoryAsync` | the common buffer allocated as `NdisMAllocateSharedMemory` allocates it; MiniportAllocateComplete(context, VA or NULL, &PA, Length, Context) queued at DISPATCH_LEVEL (Microsoft's IRQL; ReactOS uses a PASSIVE work item); the PHYSICAL_ADDRESS record freed when the call returned; NDIS_STATUS_PENDING; without the handler NDIS_STATUS_FAILURE | ReactOS `drivers/network/ndis/ndis/memory.c` |
| `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache`, `MmGetPhysicalAddress` | page-aligned pool blocks (each pool run is physically contiguous) inside [Lowest, Highest] crossing no boundary multiple, pinned for device access; MmCached/MmHardwareCoherentCached served, non-cached and write-combined return NULL as uncached common buffers do (decision in the report); MmGetPhysicalAddress translates host pool addresses, 0 otherwise | Microsoft wdm; ReactOS `ntoskrnl/mm/ARM3/contmem.c` |
| `IoWMIRegistrationControl` | STATUS_SUCCESS for actions 1-5 (with or without WMIREG_FLAG_CALLBACK), STATUS_INVALID_PARAMETER otherwise; CiukiOS has no WMI service, so nothing queries or enables the provider | ReactOS `ntoskrnl/wmi/wmi.c` |
| `WmiQueryTraceInformation`, `WmiTraceMessage` | no trace logger exists: STATUS_INVALID_HANDLE (RequiredLength 0) | Microsoft WmiTraceMessage |
| `IoReleaseCancelSpinLock` | releases the I/O manager's cancel lock and restores the IRQL; the lock is held only while a cancel routine runs (CiukiOS cancels no driver IRP yet), so a release without it is a contained fault | ReactOS `ntoskrnl/io/iomgr/irp.c` |
| `NdisIMCopySendPerPacketInfo`, `NdisIMCopySendCompletePerPacketInfo` | copy the 12 NDIS 5.1 per-packet info slots (NDIS_PACKET_EXTENSION after the 32-byte OOB data at each packet's OOB offset) | ReactOS `drivers/network/ndis/ndis/buffer.c` |
| `NdisOpenProtocolConfiguration` | the package's service key (absolute or below HKLM) opens a configuration handle on the `service/` view (values, subkeys, NdisWriteConfiguration under it); any other key fails, as NT answers the Windows 98 adapter key `System\CurrentControlSet\Services\Class\Net\000n` NetWlan5.sys names | Microsoft; ReactOS `config.c` |

The switch rule also accepts one MOV store to memory (88/89, a memory
operand) the optimizer scheduled between the CMP and the JA (Broadcom
`BCMWL5.SYS` UIU/A3 RVA 0x2bab6): it changes no register and no flag.

Census after the round (`originals_load_test.c`, the owner's pack
read-only, now asserting that every copy of this round's families loads:
29 of 29): **68 of 118 NDIS images load structurally (33 before)**; by
import census (`build/codex/r20/census.py`) 91 resolve every import (47
before). The 50 refusals: 15 `instruction-invalid-group` and 8
`input-instruction-prefix`/`flag-site-capacity` are data inside code
sections (Atheros/Cisco `ar5211.sys`/`csco21.sys` and `AEIWLNDS.SYS`:
tables at the start of `.text`; Intel PRO/Wireless `w29n5x`/`w39n5x`/
`w70n5x`: trace strings in `.text`, whose `l`/`m` bytes decode as INS and
whose `d`/`e`/`f` bytes as prefixes), 10 `IoGetDeviceProperty` (NVIDIA
`nvefd*`, which also need the absent `NVNRM.SYS`), 6 the NDIS intermediate
(IM) and protocol family (Intel ANS `iansw2k`/`ianswxp`), 4 not i386
(3Com EL99XN5A/I), 3 the IRP/PnP-notification family (`nw01ndis`,
`NWU530`, `NWVNdis`), 2 USB (`USBD.SYS`), 2 system DMA (`smcirda.sys`). These
are loader facts; no original DriverEntry ran. The NT export table has 111
slots (110 functions and memcpy's second) and KeTickCount; with the 130
NDIS slots the veneers end at byte 7,968 of the 8,192-byte veneer area (224
bytes, 7 slots, remain; the IM family needs the runtime area to grow by a
page).

### Round 21: data inside code sections, persistent configuration writes, write-back DMA memory, the IRP/PnP group

Lead decisions of 2026-11-29 12:03 (directive fx-ndis, "Round 21").

**Data inside code sections (decision 3)** (`flags.c`, prepared before the
linear sweep, each a rule naming exact bytes as data):

* *Debug directory.* The PE/COFF debug directory entries (28 bytes each,
  Microsoft PE format "The .debug Section") and every record they map
  (`AddressOfRawData`, `SizeOfData`) inside an executable section are data,
  as the import tables already are.
* *Rule (a), strings.* A run a HIGHLOW relocation points at inside an
  executable section is data when it is UTF-16LE (two or more printable
  characters, each followed by 00, then 00 00) or ASCII (one or more of
  20-7e, tab, CR, LF, then 00), at most 4,096 characters, with no
  relocation operand inside; the zero bytes after it up to the next dword
  boundary go with it only when every one of them is zero (code may start
  right after the NUL: `w29n50.sys` RVA 0x4aa). The flag opcodes 9c/9d/cf
  are not printable; the INS opcodes 6c/6d (`l`, `m`) and several prefixes
  (`d`, `e`, `f`, `g`, `&`, `.`, `6`, `>`) are, which is why the Intel
  PRO/Wireless trace text decoded as INS sites with prefixes and why the
  sweep patched the `l`/`m` bytes of such strings in drivers that loaded
  before this round (Broadcom, Intel, 3Com and Cisco images hold 2 to
  12,720 referenced strings in `.text`): those strings are no longer
  altered.
* *Rule (b), the linker's merged read-only block.* With `.rdata` merged
  into `.text` the Microsoft linker lays out the section as: the import
  address table (the IAT directory starts the section), the debug
  directory, the constant data (Atheros: the Blowfish P-array and S-boxes,
  pi digits 243F6A88...), the CodeView record mapped last, then the first
  function (`ar5211.sys`: record 0xcf70-0xcfbe, code 0xcfc0; Intersil
  `AEIWLNDS.SYS`: RSDS record to 0x166f, code 0x1670). The block from the
  section start to the record's end plus its zero padding to 16 is data
  when the IAT starts the section, the debug directory and the record lie
  in it in that order and the entry point is outside. When the record is
  not mapped (`wl50nd4/5.sys`: `AddressOfRawData` 0) the block ends at the
  lowest instruction of the section reached from the entry point by direct
  CALL/JMP/Jcc/LOOP edges and fall-through, plus the code pointers reached
  code hands on (the relocated imm32 of `PUSH imm32`, of `MOV r/m32,imm32`
  to memory, and of `MOV r32,imm32` followed by a store or call/jump
  through that register); relocated operands used as data (a loaded table
  base, memory displacements, `.data` tables) are no roots (`wl50nd5.sys`:
  block to 0x14bd0, its first function). A root that strays into data only
  lowers the bound (a smaller block, a refusal). After the sweep, a direct
  CALL/JMP/Jcc of the swept code that lands inside the block refuses the
  image (`flag-data-block-branch`).
* *Switch form.* One more scheduled instruction between CMP and JA:
  `PUSH r32` (not ESP), which changes no flag and no register but ESP
  (`UIU/ar5211.sys` RVA 0x51b03).
* *Soundness.* The host runs at CPL3: POPF cannot change IF, CLI/STI and
  unpermitted port I/O fault. A wrong classification can therefore only
  leave real flag/INS instructions unpatched (virtual-IF/INS emulation
  correctness, contained by the host's hang detection), never grant
  privilege. The residual cases: code reachable only through a pointer in
  a `.data` table or a register loaded far from its use, inside a merged
  block without a mapped record; printable bytes ending in 00 that are a
  relocation target and real code (a run ending at a NUL that is the last
  byte of an instruction, such as `push 0`, keeps the sweep aligned).
* Census (`originals_load_test.c`, every copy asserted): Atheros
  `ar5211`/`ar52119x`, Cisco `csco21`, Intersil `AEIWLNDS`, `wl50nd4/5`,
  Intel PRO/Wireless `w29n5x`/`w39n5x`/`w70n5x`: 25 of 25 load.

**Persistent NdisWriteConfiguration values (decision 1)**
(`config_store.c`, `native_ndis.c`, `installed.c`, `fs/sysvc_drivers.c`).
Each successful write advances the adapter's sequence. The installed
worker (PASSIVE, at most once a second per adapter) encodes the written
values into one sealed record, `config.ndp` in the package's SYSTEM-store
directory: magic, version, sequence, count, the manifest's seal, entries
(type, data, key, name), SHA-256. The SYSTEM side writes it under the store
lock, never during a package transaction (`-EBUSY`, retried), only into the
installed package the seal names (`-ESTALE` otherwise): the new record goes
to `config.tmp`, is made durable, then replaces `config.ndp`. Load takes
the valid record with the higher sequence, so a cut after the durable
write, after the replacement or between the delete and the rename leaves
the newest durable values; a torn record is ignored as a whole. The host
reads it before DriverEntry/MiniportInitialize (a value already written
this boot is kept); an unreadable store (not a missing or invalid record)
keeps this boot's writes in memory only, so they never replace values that
could not be read. Removal deletes `config.ndp` and `config.tmp` with the
package. Windows keeps the values under the adapter's instance key, which
a driver update keeps; a package update here is a new package directory,
so the record does not carry over (reported).

**Write-back memory for uncached requests (decision 2)**
(`ndis_services.c` `shared_allocate` and `NdisAllocateMemory`,
`nt_services.c` `contiguous_allocate`). `NdisMAllocateSharedMemory(Async)`
with Cached FALSE, `MmAllocateContiguousMemorySpecifyCache` with every
MEMORY_CACHING_TYPE below MmMaximumCacheType, and `NdisAllocateMemory` with
NDIS_MEMORY_CONTIGUOUS/NDIS_MEMORY_NONCACHED (ReactOS 0.4.15
`drivers/network/ndis/ndis/memory.c`) are served from the write-back pool.
x86 PCI bus-master DMA is cache-coherent; Linux's `dma_alloc_coherent`
returns write-back memory on x86; an uncached alias of the write-back
direct map is what the Intel SDM (Vol. 3A 11.12.4) warns against. Every
pool allocation lies in one physically contiguous run, so
`HighestAcceptableAddress` is checked on its physical range.
`NdisMFreeSharedMemory`'s Cached must repeat the allocation's.

**NdisReadConfiguration types (decision 5): not changed; decision needed.**
Microsoft's current NdisReadConfiguration page says of ParameterType: "This
parameter is ignored in Windows NT and later versions." The NDIS 5.1 page
(the version these drivers target, archived) says of the returned
structure's ParameterType: "Matches the value at ParameterType if the call
is successful", and the NDIS_CONFIGURATION_PARAMETER page: "For successful
calls to the NdisReadConfiguration function, the ParameterType value
matches the value at the ParameterType parameter. However, when the
ParameterType parameter is NdisParameterHexInteger, the resulting
ParameterType member value is NdisParameterInteger." Neither says what
decides a REG_SZ's type if the request is ignored. The round 20 behaviour
(a numeric REG_SZ read as Integer/HexInteger is converted with base 10/16
and returned as NdisParameterInteger, ReactOS `config.c`) is what the two
NDIS 5.1-era pages describe, and INF `Ndi\params` values are REG_SZ: with
the type ignored, every driver reading them as integers would get a
string's length words. Kept pending the lead's ruling.

**One more veneer page (decision 4)** (`native.h`): the runtime area's
veneers now span 256 to 12,288 (three pages, from two), the KeTickCount
page follows at 12,288 and the stacks at 16,384. The NT table has 123
slots (122 functions and memcpy's second), KeTickCount and the
`IoFileObjectType` data export (tick page +16, pointing at the zeroed
OBJECT_TYPE at +32); the 130 NDIS slots end at byte 8,416, leaving 3,872
bytes (121 slots) for the IM/protocol entry points.

**The IRP/PnP-notification group, IoGetDeviceProperty, the error log**
(`nt_services.c` operations 111-122; ReactOS 0.4.15 `ntoskrnl/io/iomgr/
irp.c`, `file.c`, `device.c`, `error.c`, `ntoskrnl/io/pnpmgr/pnpnotify.c`,
`pnpmgr.c`, `ntoskrnl/ob/obref.c`, `ntoskrnl/ke/eventobj.c`, layouts from
`sdk/include/xdk/iotypes.h`):

* `KeClearEvent`; `IoAllocateIrp` (IoInitializeIrp's record; StackSize 1-8,
  as the devices here); an allocated IRP sent with `IofCallDriver`
  completes with its IoStatus written and stays the driver's for
  `IoFreeIrp`, its stack unwound; `IoCancelIrp` sets Cancel and returns
  FALSE (every IRP completes inside IofCallDriver, none is pending; a cancel
  routine the driver set is a contained fault, as completion routines
  remain).
* `IoBuildDeviceIoControlRequest`: METHOD_BUFFERED (one system buffer of
  the larger length holding the input, IRP_BUFFERED_IO|
  IRP_DEALLOCATE_BUFFER, IRP_INPUT_OPERATION with an output, Information
  bytes copied back unless the status is an error), METHOD_IN/OUT_DIRECT
  (input in a system buffer, an MDL of the output: the host's pool only,
  other memory NULL as an MmProbeAndLockPages failure), METHOD_NEITHER
  (Type3InputBuffer and UserBuffer), internal device control.
* `ObReferenceObjectByHandle` on the host's `ZwOpenFile` handles: one
  FILE_OBJECT per handle (Type 5, Size 0x70), referenced per call and freed
  by `ObfDereferenceObject`; its `DeviceObject` and
  `IoGetRelatedDeviceObject` are the file system's device
  (FILE_DEVICE_DISK_FILE_SYSTEM, one stack location), which completes every
  IRP with STATUS_INVALID_DEVICE_REQUEST. Another type is
  STATUS_OBJECT_TYPE_MISMATCH; an unknown handle (registry keys included:
  no key object is modelled) STATUS_INVALID_HANDLE.
* `IoRegister/UnregisterPlugPlayNotification`: hardware-profile and
  device-interface registrations are kept (no interface exists or arrives
  in the isolated host, so INCLUDE_EXISTING_INTERFACES calls nothing); a
  target-device registration on a file object gets the file system's
  answer (STATUS_INVALID_DEVICE_REQUEST); other categories
  STATUS_NOT_SUPPORTED, as ReactOS.
* `IoGetDeviceProperty` of the PCI PDO: hardware and compatible IDs from
  configuration space in Microsoft's order ("Identifiers for PCI Devices":
  `PCI\VEN_v&DEV_d&SUBSYS_ssssvvvv&REV_r`, ..., `PCI\CC_ccss`), the INF's
  device description, Net and its class GUID, the driver key, the PCI
  location text, the PDO name, GUID_BUS_TYPE_PCI, PCIBus, bus number,
  address (device<<16|function), "PCI", install state and removal policy;
  manufacturer, friendly name and UI number are not recorded
  (STATUS_OBJECT_NAME_NOT_FOUND); resource lists and post-XP properties
  STATUS_INVALID_PARAMETER_2; NDIS's FDO STATUS_INVALID_DEVICE_REQUEST.
* `IoAllocateErrorLogEntry` (0x30 to ERROR_LOG_MAXIMUM_SIZE 240 bytes, for
  a device or driver object) and `IoWriteErrorLogEntry` (one kernel-log
  line with the Event Viewer's fields, then freed).

What these unlock and what they do not: the three Novatel Wireless 3G
virtual NICs (`nw01ndis`, `NWU530`, `NWVNdis`) now load structurally; at
run time they would find no Novatel USB bus driver (their `NWADI\...`
hardware IDs come from it), so they never match a PCI device. NVIDIA
`nvefd2k`/`nvefdxp.sys` now stop only on `NVNRM.SYS`, which the pack does
hold (`Driver/D/nvnrm.sys`, `UIU/nvnrm.sys`, `A1`, `A2`, `A1100`; round 20
called it absent, wrongly): it is a kernel export driver (`DllInitialize`,
`_NRM_MCPInit@8`, `_NRM_OSApiInit@4`) that imports `NVSNPU.SYS` in turn,
installed by `nvnetbus.inf` with the `nvnetbus.sys` PCI bus driver, and
the nvefd miniport sits on that bus's child device. Unlocking it needs
export-driver loading (DllInitialize, import resolution between modules in
one host) and a WDM bus-driver host, not an export.

Census after the round: **94 of the pack's 118 NDIS images load
structurally (68 before)**. The 24 refusals: 10 NVIDIA (`NVNRM.SYS`, above),
6 Intel ANS (the IM/protocol family), 4 not i386 (3Com EL99XN5A/I, IA-64),
2 USB (`USBD.SYS`), 2 system DMA (`smcirda.sys`). Loader facts only; no
original DriverEntry ran.

### Round 22: NdisReadConfiguration types, export drivers, nForce exports, completion routines

Lead decisions of 2026-11-29 12:50 (directive fx-ndis, "Round 22").

**NdisReadConfiguration types (decision 1; supersedes round 21 decision
5).** The round 20 behaviour stays: the returned ParameterType matches the
requested one, NdisParameterHexInteger is returned as NdisParameterInteger,
and a REG_SZ whose characters are all digits of the requested base (10 or
16) is converted (ReactOS 0.4.15 `drivers/network/ndis/ndis/config.c`).
Citations: Microsoft
[NdisReadConfiguration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisreadconfiguration)
says of ParameterType "This parameter is ignored in Windows NT and later
versions"; its NDIS 5.1 version (the generation of every pack driver,
linked from that page) says the returned structure's ParameterType
"Matches the value at ParameterType if the call is successful";
[NDIS_CONFIGURATION_PARAMETER](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/configurationparameter/ns-configurationparameter-ndis_configuration_parameter):
"For successful calls to the NdisReadConfiguration function, the
ParameterType value matches the value at the ParameterType parameter.
However, when the ParameterType parameter is NdisParameterHexInteger, the
resulting ParameterType member value is NdisParameterInteger." The lead
ruled for the NDIS 5.1 text. No code changed.

**Kernel export drivers (decision 2, first part)** (`ntimage.c`,
`ntimage.h`). NVIDIA's nForce miniports `nvefd2k`/`nvefdxp.sys` and the
bus driver `nvnetbus.sys` import `NVNRM.SYS`, which imports `NVSNPU.SYS`;
both export drivers carry `DllInitialize`/`DllUnload`/`DriverEntry` and are
copied to DIRID 12 by `nvnetbus.inf`. Windows' loader (ReactOS 0.4.15
`ntoskrnl/mm/ARM3/sysldr.c` `MiResolveImageReferences`,
`MmCallDllInitialize`) loads a missing import once from System32 or
System32\Drivers, resolves the importer's thunks against its export
directory, and calls `DllInitialize(RegistryPath)` with
`\Registry\Machine\System\CurrentControlSet\Services\<base name without
extension>`; a failing DllInitialize unloads it and fails the importer; an
export driver's DriverEntry is not called. In the loader:

* `struct ndis_module_set` (at most `NDIS_HOST_MODULES` = 8 images per
  host) lists the export drivers already loaded in the host
  (`ntimage_platform.modules`); an import of a module named there binds to
  its export, by name (case-sensitive, as the NT loader compares) or by
  ordinal (biased by Base), before the host's own NDIS/NT/HAL table. A
  forwarder, a missing export or an RVA outside the image refuses the
  import with its reason (`module-export-forwarder`,
  `module-export-missing`, `module-export-bounds`); in a user host the
  address must be a user address. No pack export driver uses forwarders.
* `ntimage_dependencies` walks a raw file's import directory without
  loading it; `ndis_module_plan` computes the export drivers a root needs,
  dependencies first (the order of loading and of DllInitialize), skipping
  NDIS.SYS/NTOSKRNL.EXE/HAL.DLL; refusals: `module-not-found`,
  `module-import-cycle`, `module-limit`, `module-name` (a folder in an
  import name), `module-malformed`.
* `ntimage_dll_initialize`/`ntimage_dll_unload` give the entry addresses.
* `ntimage_executable` is now host-wide: the image or an export driver of
  its set (a DPC, timer, callback or ISR in NVNRM code is the host's code);
  entry-point, INIT-discard and DllInitialize checks stay per image.

Not yet done (kernel integration, Remaining in the lane report): the
installed host lays out one image today (`installed.c`/`native.c`); loading
the plan's modules into the same user host needs one flag table per image
with the flag/INS trap handler and mediated stores looking the faulting
address up per image (`flags.c`, `userhost_kernel.c` `flag_write`), the
module files fetched from the installed packages' DIRID 12 copies, the
DllInitialize upcalls before DriverEntry, and the WDM bus-driver host for
`nvnetbus.sys` (AddDevice, PnP/power IRPs to driver dispatch routines,
child PDO enumeration, `nvenetfd.inf` matched on the child's
`{1a3e09be-...}\NVNET_DEV008C` ID).

**NT exports for the nForce set** (`nt_services.c` operations 123-150,
`exports.c`). Ported from ReactOS 0.4.15 (`ntoskrnl/ke/dpc.c`,
`ke/timerobj.c`, `io/iomgr/remlock.c`, `io/iomgr/irp.c`,
`sdk/lib/rtl/mem.c`):

| Export | Model |
| --- | --- |
| `KeInitializeDpc`, `KeInsertQueueDpc`, `KeRemoveQueueDpc` | KDPC record (Type 0x13, MediumImportance, routine, context); the runtime DPC engine NDIS timers use; insert/remove return whether it was queued |
| `KeInitializeTimer`, `KeInitializeTimerEx`, `KeSetTimer`, `KeSetTimerEx`, `KeCancelTimer` | KTIMER dispatcher header (Type 8 + notification/synchronization, Size 10, empty wait list), DueTime/Dpc/Period recorded; relative or absolute due times, periods in ms; the previous state returned; the DPC queued at expiry. Waiting on a timer object is not modelled (no pack driver does) |
| `IoAcquireCancelSpinLock` | DISPATCH_LEVEL, the old IRQL stored; a second acquisition (a uniprocessor deadlock) is a contained fault; `IoReleaseCancelSpinLock` releases it |
| `IoInitializeRemoveLockEx`, `IoAcquireRemoveLockEx`, `IoReleaseRemoveLockEx`, `IoReleaseRemoveLockAndWaitEx` | IO_REMOVE_LOCK common block (Removed, IoCount 1, synchronization RemoveEvent); STATUS_DELETE_PENDING after removal (the count goes back down, zero signals the event); ReleaseAndWait at PASSIVE_LEVEL removes the caller's and the initial hold and waits while other holders remain. The checked-build size (88) records its debug fields (signature `COLR`, watermark, ticks, tag) without tracking blocks; other sizes initialise nothing, as ReactOS's switch |
| `KeQueryInterruptTime` | the monotonic 100 ns clock (as KeQueryPerformanceCounter) |
| `isdigit`, `memmove`, `RtlCompareMemory`, `InterlockedIncrement`, `InterlockedDecrement`, `InterlockedCompareExchange` | native user veneers (listing below) |

Native listing (NASM 2.16):

```
isdigit:   8B442404 mov eax,[esp+4] / 83E830 sub eax,48 / 83F80A cmp eax,10 / 19C0 sbb eax,eax / 83E004 and eax,4 / C3 ret
RtlCompareMemory: 56 57 8B74240C 8B7C2410 8B4C2414 89CA 31C0 E309 F3A6 89D0 7403 29C8 48 5F 5E C20C00
           (push esi/edi; esi,edi,ecx = args; edx = length; eax 0; jecxz o; repe cmpsb; eax = length;
            je o; eax -= ecx; dec eax; o: pop edi/esi; ret 12)
InterlockedIncrement: B801000000 F00FC101 40 C3      InterlockedDecrement: 83C8FF F00FC101 48 C3
InterlockedCompareExchange: 8B442404 F00FB111 C20400 (mov eax,[esp+4]; lock cmpxchg [ecx],edx; ret 4)
memmove: the memcpy body (overlap-safe both ways, DF restored)
```

`isdigit` returns the C locale's `_DIGIT` bit (4) for '0'-'9' and 0 for any
other value of -1..255, as the ntoskrnl CRT table.

**Completion routines called back into the driver (the "Then" item).**
`IofCallDriver` and `IofCompleteRequest` are native loops (operations 143
and 146; slots 3 and 101 are left empty so later operation numbers stay):

```
53 83EC1C C70424 <phase> 00000000 894C2404 89542408     push ebx; sub esp,28; [esp]=phase; [esp+4]=ecx; [esp+8]=edx
l: 89E1 BB <op> B80900444E CD80 85D2 741D               mov ecx,esp; mov ebx,op; mov eax,NDIS_USER_NT; int 80h; test edx,edx; jz d
   FF742418 x3 FF542418                                 push Context, Irp, DeviceObject; call routine
   89442404 C7042401000000 EBD1                         [esp+4]=status; [esp]=1; jmp l
d: 83C41C 5B C3                                         add esp,28; pop ebx; ret
```

Phase 0 is IofCallDriver(DeviceObject, Irp), 2 IofCompleteRequest(Irp,
boost), 1 a routine's return (status, Irp). The kernel step
(`irp_loop`/`irp_walk`) follows ReactOS `IofCompleteRequest`: from the
completing driver's location, CurrentLocation/CurrentStackLocation advance
past each location, PendingReturned takes its SL_PENDING_RETURNED, a new
error status is recorded (SL_ERROR_RETURNED in the location and the first
one, Argument4), and when the location's control asks for the outcome
(SL_INVOKE_ON_SUCCESS/ERROR, SL_INVOKE_ON_CANCEL with Irp->Cancel) it is
cleared (`IopClearStackLocation`: minor, flags, control except
SL_ERROR_RETURNED, Arguments 1-3, FileObject) and its routine is returned
to the veneer with the device object of the location above (NULL at the
top), which calls it in the driver's context. STATUS_MORE_PROCESSING_REQUIRED
ends the walk and leaves the IRP to the driver; otherwise IoMarkIrpPending
propagates and the walk continues. A completed walk leaves CurrentLocation
at StackCount+2 (so a second completion is MULTIPLE_IRP_COMPLETE_REQUESTS,
a contained fault) and finishes the host-built IRP as before (METHOD_BUFFERED
copy-back, system buffer and MDL, UserIosb, UserEvent, free; IoAllocateIrp
IRPs stay the driver's). IofCallDriver now writes the current location's
DeviceObject and the decremented CurrentLocation into the IRP, as NT does.
Up to `NDIS_NT_COMPLETING` (4) walks may be in progress (a routine may send
other IRPs); re-sending an IRP whose walk is running, resuming without a
call, a NULL routine, a routine that moves CurrentLocation, or one that
frees the IRP without returning STATUS_MORE_PROCESSING_REQUIRED is a
contained fault. Correction: round 21 left an IoAllocateIrp IRP at
StackCount+1 after completion; ReactOS's loop leaves StackCount+2.
Driver-created device objects (IoCreateDevice) and dispatch routines are
not modelled yet; IofCallDriver still targets the PCI PDO and the file
system device.

Veneer area after the round: the NT table has 151 slots (142 functions;
the second slots of memcpy, memmove and RtlCompareMemory; the two empty
slots; the two loops' extra slots), KeTickCount and IoFileObjectType; NT
veneers end at byte 5,152 and the 130 NDIS slots at 9,312 of the 12,288-byte
area (93 slots remain). The emitter accepts operation numbers above 127
only for a 32-bit immediate (a `push imm8` would sign-extend).

Census (`originals_load_test.c`, each module from the importing driver's
folder, each with its own flag table): `NVSNPU.SYS` loads structurally in
all ten NVIDIA hosts; `NVNRM.SYS` still needs `IoConnectInterrupt`,
`IoDisconnectInterrupt`, `IoGetDmaAdapter`, `ZwCreateKey`, `ZwSetValueKey`
and `RtlQueryRegistryValues`, and `nvnetbus.sys` the device-object, PnP
power and device-interface group, `MmProbeAndLockPages`/`MmUnlockPages`,
`swprintf` and `_except_handler3` (lane report, Remaining). Loader facts
only; no original DllInitialize, DriverEntry or completion routine ran on
hardware.

### Round 23: the callback loop, NVNRM.SYS and nvnetbus.sys exports, IRP cancel routines

Lead decisions of 2026-11-29 13:33 (directive fx-ndis, "Round 23"): one
isolated host per nForce PCI function holding nvnetbus.sys, NVNRM.SYS,
NVSNPU.SYS and the nvefd miniport with a small PnP manager model, contained
as a whole (accepted); checked-build remove locks keep only the counts
(accepted). Sources: ReactOS 0.4.15 (`0.4.15-release`) read-only copies in
the lane's `build/codex/r23/reactos/` (`ntoskrnl/io/iomgr/irq.c`,
`ntoskrnl/ke/i386/irqobj.c`, `hal/halx86/generic/dma.c`,
`sdk/lib/rtl/registry.c`, `ntoskrnl/config/ntapi.c`,
`ntoskrnl/io/iomgr/device.c`, `irp.c`, `deviface.c`,
`ntoskrnl/io/pnpmgr/pnpmgr.c`, `ntoskrnl/po/power.c`,
`ntoskrnl/mm/ARM3/mdlsup.c`, `sdk/include/ndk/ketypes.h`,
`sdk/include/ndk/i386/ketypes.h`, `sdk/include/xdk/iotypes.h`,
`sdk/include/xdk/haltypes.h`); Microsoft Learn
[PoSetPowerState](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-posetpowerstate),
[IoConnectInterrupt](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioconnectinterrupt),
[RtlQueryRegistryValues](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlqueryregistryvalues),
[swprintf (wide format specifiers)](https://learn.microsoft.com/en-us/cpp/c-runtime-library/format-specification-syntax-printf-and-wprintf-functions);
the pack's NVIDIA images, disassembled read-only in the session scratchpad
(never copied). What NVNRM.SYS asks for, from its code: IoGetDmaAdapter
with a DEVICE_DESCRIPTION of Version 0, Master, ScatterGather,
Dma32BitAddresses, PCIBus, Width32Bits, MaximumLength 0x10000; the common
buffers through `AllocateCommonBuffer`/`FreeCommonBuffer` and
`PutDmaAdapter`; IoConnectInterrupt with LevelSensitive, ShareVector TRUE,
no spin lock, no floating-point save; `ZwCreateKey` (OBJ_OPENIF,
KEY_READ|KEY_WRITE, CreateOptions 0) of
`\Registry\Machine\System\CurrentControlSet\Services\nvnetbus` and keys
below it, `ZwSetValueKey`, `ZwQueryValueKey` (KeyValuePartialInformation);
`RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE|RTL_REGISTRY_OPTIONAL, ...)`
with RTL_QUERY_REGISTRY_DIRECT entries and REG_SZ/REG_EXPAND_SZ/
REG_MULTI_SZ UNICODE_STRING contexts. nvnetbus.sys uses MSVC SEH frames
(`_SEH_prolog` reads and writes `fs:[0]`); no NDIS miniport of the pack
does (byte scan of the 118 images).

**The callback loop** (`nt_services.c` `NATIVE_LOOP_BODY`). Round 22's
IRP completion loop is generalised: the kernel step returns EDX n (1-6)
with a stdcall call in the 44-byte frame (word 2 the identity of the
pending call, word 3 the routine, words 4.. its arguments); the veneer
pushes them, calls the routine in the driver's context, restores ESP from
EBP (a routine of another arity cannot unbalance the frame) and reports
EAX as phase 1. A stdcall loop entry's own arguments lie at frame+56. The
kernel calls only routines inside the host's executable images. Correction
of round 22: an IofCompleteRequest walk that called a completion routine
resumed with word 2 holding the priority boost (the second fastcall
register), not the IRP, so the resumption was refused; word 2 now always
names the IRP (an i386 host test completes an IRP through
IofCompleteRequest with a completion routine). NASM 3.02 listing
(byte-identical to the table; `op` patched at byte 23, `phase` at byte 8;
the stdcall entries end in `ret n`):

```
00000000 53                      entry:  push ebx
00000001 55                              push ebp
00000002 83EC2C                          sub esp,44
00000005 C7042400000000                  mov dword [esp],phase
0000000C 894C2404                        mov [esp+4],ecx
00000010 89542408                        mov [esp+8],edx
00000014 89E1                    l:      mov ecx,esp
00000016 BB00000000                      mov ebx,strict dword op
0000001B B80900444E                      mov eax,0x4e440009
00000020 CD80                            int 0x80
00000022 85D2                            test edx,edx
00000024 741C                            jz d
00000026 89E5                            mov ebp,esp
00000028 89D1                            mov ecx,edx
0000002A FF748D0C                p:      push dword [ebp+ecx*4+12]
0000002E E2FA                            loop p
00000030 FF550C                          call [ebp+12]
00000033 89EC                            mov esp,ebp
00000035 89442404                        mov [esp+4],eax
00000039 C7042401000000                  mov dword [esp],1
00000040 EBD2                            jmp l
00000042 83C42C                  d:      add esp,44
00000045 5D                              pop ebp
00000046 5B                              pop ebx
00000047 C3                              ret
00000048 B801000000              except3: mov eax,1      ; _except_handler3
0000004D C3                              ret
```

**NVNRM.SYS's exports** (operations 151-174).

* `IoConnectInterrupt`/`IoDisconnectInterrupt` (ReactOS `irq.c`,
  `irqobj.c`): `*InterruptObject` NULL until success; one processor
  (ProcessorEnableMask & KeActiveProcessors) or STATUS_INVALID_PARAMETER;
  Irql above HIGH_LEVEL, SynchronizeIrql below Irql and FloatingSave
  refuse (STATUS_INVALID_PARAMETER, as KeConnectInterrupt's FALSE). The
  KINTERRUPT (Type 22, Size 0x1E4 with DISPATCH_LENGTH 106, ServiceRoutine,
  ServiceContext, ActualLock its own SpinLock unless one is given, Vector,
  Irql, SynchronizeIrql, Mode, ShareVector, TickCount/DispatchCount
  MAXULONG, Connected) is host pool. Driver isolation: the host connects
  only its own line, the vector and IRQL the x86 HAL translates it to
  (0x30+L, 27-L; the CM_RESOURCE_LIST it reported); another vector or a
  second connection fails like an unconnectable vector. The native owner
  (`native.c` `nt_connect`) binds the line to the routine: each interrupt
  runs `ServiceRoutine(Interrupt, ServiceContext)` at DIRQL through the
  host's ISR delivery, its BOOLEAN (AL) the recognition, then the line is
  re-armed; the routine queues its own KDPC. One binding per host (NDIS or
  NT). Disconnect masks and drains first.
* `IoGetDmaAdapter` and the DMA_OPERATIONS table (ReactOS `dma.c`
  HalGetAdapter and the HAL routines; HAL.DLL's own names where it exports
  them, `Ciuki*` entries for the others): the PCI PDO only; Version up to
  2; a bus master (no system 8237 channel for an isolated host: a slave
  gets NULL); MapRegistersPerChannel BYTES_TO_PAGES(MaximumLength)+1
  (NVNRM: 17). No map register is ever needed: every page a host can give
  its device is its pinned pool below 4 GiB, so transfers map directly and
  MapRegisterBase is NULL. AllocateCommonBuffer is
  MmAllocateContiguousMemorySpecifyCache below 4 GiB, crossing no 4 GiB
  multiple, served write-back (round 21 decision 2); IoMapTransfer returns
  the physical address of CurrentVa with Length cut to the physically
  contiguous bytes (memory outside the pool is a contained fault);
  IoFlushAdapterBuffers TRUE; IoFreeMapRegisters nothing; GetDmaAlignment 1;
  ReadDmaCounter 0 (a bus master has no system counter);
  AllocateAdapterChannel runs ExecutionRoutine(DeviceObject, CurrentIrp,
  NULL, Context) now (KeepObject holds the channel until
  IoFreeAdapterChannel; a second request while held is the driver's own
  and fails with STATUS_INSUFFICIENT_RESOURCES); GetScatterGatherList
  builds the SCATTER_GATHER_LIST in host pool and calls
  ExecutionRoutine(DeviceObject, CurrentIrp, List, Context);
  PutScatterGatherList releases it. At most 4 adapters per host.
* `ZwCreateKey`/`ZwSetValueKey` (ReactOS `ntapi.c`): keys and values stay
  in the service-key view. An existing key opens (REG_OPENED_EXISTING_KEY);
  one level is created below an existing parent (REG_CREATED_NEW_KEY;
  missing parent STATUS_OBJECT_NAME_NOT_FOUND); values go to the package's
  written-value store (the one NdisWriteConfiguration uses, key
  `service/<path>`, persisted in `config.ndp` and carried across updates,
  rounds 21/22) and are read back before the package's values by
  ZwQueryValueKey, NdisReadConfiguration's service view and
  RtlQueryRegistryValues. A key created without a value lives for the
  host's lifetime; it persists with its first value. Strings are stored in
  the system code page (a character it cannot represent is
  STATUS_INVALID_PARAMETER, round 16 decision 1); REG_SZ/REG_MULTI_SZ gain
  missing terminators. REG_OPTION_VOLATILE keys are kept like the others,
  and the default (unnamed) value cannot be written (the store names every
  value): no pack driver uses either.
* `RtlQueryRegistryValues` (ReactOS `registry.c`) through the callback
  loop: RTL_REGISTRY_ABSOLUTE, SERVICES and HANDLE; CONTROL, WINDOWS_NT,
  DEVICEMAP and USER name keys outside the host's view
  (STATUS_OBJECT_NAME_NOT_FOUND). DIRECT entries are written by the kernel
  (UNICODE_STRING allocated when its Buffer is NULL, BUFFER_TOO_SMALL when
  too short; values of 4 bytes or less copied; longer ones by the negative
  length or the length/type/data header; REG_MULTI_SZ into successive
  strings); SUBKEY/TOPKEY move the current key; defaults (DefaultType,
  DefaultData, computed DefaultLength) and REQUIRED as ReactOS; QueryRoutine
  entries are called in the driver's context once per value (name and data
  in a pool block released when the routine returns), per REG_MULTI_SZ
  string unless NOEXPAND, once with REG_NONE for NOVALUE, and for every
  value of the key when the entry has no name. REG_EXPAND_SZ with '%' is
  passed as REG_SZ unchanged (the kernel has no environment block, so every
  variable is unknown and stays as written). RTL_QUERY_REGISTRY_DELETE
  leaves the value (no pack driver sets it).

**nvnetbus.sys's exports** (operations 175-194, 195).

* `IoCreateDevice`/`IoDeleteDevice` (ReactOS `device.c`): one host-pool
  block with the DEVICE_OBJECT (0xB8), its zeroed extension (8-byte
  aligned) and the DEVOBJ_EXTENSION (Type 13, 0x2C); Flags
  DO_DEVICE_INITIALIZING, DO_EXCLUSIVE, DO_DEVICE_HAS_NAME as asked;
  StackSize 1; DeviceLock a signalled synchronization event; the device
  heads its driver's DeviceObject list. The DRIVER_OBJECT must be one the
  host made (`ndis_nt_driver_object`). The name enters no object namespace
  (the host has none and no other driver could open it). Deletion is
  deferred while ReferenceCount is not 0 and completes at the last
  ObfDereferenceObject.
* `IoAttachDeviceToDeviceStack`/`IoDetachDevice`/
  `IoGetAttachedDeviceReference`: the source goes on top of the target's
  stack (StackSize one more, AlignmentRequirement and SectorSize inherited,
  AttachedTo recorded); a target being deleted returns NULL. ObfReference/
  ObfDereferenceObject count DEVICE_OBJECT ReferenceCount for the host's
  devices, the PCI PDO and NDIS's FDO.
* IofCallDriver to a driver-created device calls its driver's
  `MajorFunction[major](DeviceObject, Irp)` through the loop; its NTSTATUS
  is IofCallDriver's result. A returning call is the innermost pending one:
  a completion routine of the IRP before its dispatch routine. The PCI PDO
  (ReactOS `drivers/bus/pci/pdo.c`) now also succeeds START, QUERY_REMOVE,
  REMOVE, CANCEL_REMOVE, STOP, QUERY_STOP, CANCEL_STOP, SURPRISE_REMOVAL,
  IRP_MJ_POWER SET_POWER and QUERY_POWER, and answers QUERY_CAPABILITIES
  (Address device<<16|function, UINumber the slot, D1/D2 and WakeFromD0-D3
  from the PCI power-management capability, S0 -> D0 and every other
  system state -> D3).
* `PoCallDriver` (a power IRP only), `PoStartNextPowerIrp` (power IRPs are
  not queued per device in the host: nothing to do, as ReactOS),
  `PoSetPowerState` (the previous state returned, as Microsoft documents;
  ReactOS returns D0/S0 without recording), `PoRequestPowerIrp` (ReactOS
  `power.c`): QUERY_POWER, SET_POWER or WAIT_WAKE (else
  STATUS_INVALID_PARAMETER_2); an IRP of the top device's StackSize+2
  locations with STATUS_NOT_SUPPORTED, the record location (DeviceObject,
  MinorFunction, PowerState, Context, the top device) and the power
  location, sent to the referenced top device; STATUS_PENDING. When the top
  driver's location completes, CompletionFunction(DeviceObject,
  MinorFunction, PowerState, Context, &IoStatus) runs (five arguments
  through the loop), the IRP is freed and the top device dereferenced
  (PopRequestPowerIrpCompletion), whether that happens inside the request
  or later in the driver's IofCompleteRequest.
* `IoRegisterDeviceInterface`/`IoSetDeviceInterfaceState` (ReactOS
  `deviface.c`): a PDO (DO_BUS_ENUMERATED_DEVICE) or
  STATUS_INVALID_DEVICE_REQUEST; the symbolic link name
  `\??\PCI#VEN_v&DEV_d&SUBSYS_s&REV_r#3&ciuki&0&<devfn>#{guid}[\ref]` in
  pool (the caller frees it; the instance part follows the NT PnP manager
  since round 24); the state is kept for the PnP model.
  `IoInvalidateDeviceRelations` records the relation type for it.
* `MmProbeAndLockPages`/`MmUnlockPages` (ReactOS `mdlsup.c`): the PFN
  array filled and MDL_PAGES_LOCKED set for pages of the host's pinned
  pool; any other page raises on Windows (STATUS_ACCESS_VIOLATION into the
  caller's `__try`) and is a contained fault here; locking twice or
  unlocking an unlocked MDL is a contained fault (a bug check on Windows).
* `swprintf`: the CRT formatter writes UTF-16 and reads a UTF-16 format;
  `%s`/`%c` are wide and `%S`/`%C` narrow in the wide function, `%hs`/
  `%ls`/`%ws` explicit (Microsoft's wide format rules).
* `_except_handler3`: ExceptionContinueSearch. The host dispatches no
  exception to a driver's handlers (a fault is contained), so a frame
  handler only ever declines (superseded by round 24: dispatch). The `fs:[0]` exception list nvnetbus.sys's
  SEH prologues need is part of the multi-image kernel host (lane report,
  Remaining).
* `IoCancelIrp` (operation 195; slot 114 left empty) calls the driver's
  cancel routine (ReactOS `irp.c`): under the cancel lock Irp->Cancel is
  set and CancelRoutine exchanged with NULL; with a routine, CancelIrql
  records the IRQL and CancelRoutine(current location's DeviceObject, Irp)
  runs with the lock held, which it must release with
  IoReleaseCancelSpinLock (still held on return, or an IRP already
  completed, is a contained fault); TRUE; without one, FALSE.

Correction of round 21: IoBuildSynchronousFsdRequest reused a `built[]`
slot without clearing it, so a slot released by IoFreeIrp kept "allocated"
and the I/O manager never freed the new IRP; the record is now written
whole.

Veneer area after the round: the NT table has 198 slots (176 functions;
the second slots of memcpy, memmove and RtlCompareMemory; slots 3, 101 and
114, which IofCompleteRequest, IofCallDriver and IoCancelIrp left for their
loops; eight loops of three slots), KeTickCount and IoFileObjectType; NT
veneers end at byte 6,656 and the 130 NDIS slots at 10,816 of the
12,288-byte area (46 slots remain).

Census (`originals_load_test.c`): 104 of the pack's 118 NDIS images load
structurally (94 before): the ten `nvefd2k`/`nvefdxp.sys` copies with
`NVSNPU.SYS` and `NVNRM.SYS` in their hosts (15 hosts with every export
driver loaded), and all five `nvnetbus.sys` copies (no NDIS import, counted
apart) with the same export drivers. Loader facts only; no original
DllInitialize, DriverEntry, interrupt service routine, DMA transfer or
completion routine ran on QEMU or hardware.

### Round 24: volatile keys and the default value, chained interrupts, SEH dispatch, PnP instance ids

Lead decisions of 2026-11-29 14:20 (directive fx-ndis, "Round 24"), all
"as Windows does", ported from ReactOS 0.4.15 (`0.4.15-release`, read-only
copies in the lane's `build/codex/r24/reactos/`) where it has the code.

**Volatile keys and the unnamed default value (decision 1).**
`ZwCreateKey` with `REG_OPTION_VOLATILE` creates a volatile key
(`ntoskrnl/config/cmparse.c` CmpDoCreateChild: Volatile storage); a
non-volatile key below a volatile parent is `STATUS_CHILD_MUST_BE_VOLATILE`
(CmpDoCreate); the option is ignored for an existing key. The written-value
store (`native_ndis.c`) keeps the volatile keys for the boot, across host
restarts as Windows keeps volatile storage until shutdown; every value
whose key is or lies below one is transient: readable this boot, never in
the sealed `config.ndp` record, so the next boot starts without it. The
key exists for `ZwOpenKey`/`ZwCreateKey` while it lasts. `ZwSetValueKey`
with an empty name (trailing NUL units dropped first, as NtSetValueKey in
`ntoskrnl/config/ntapi.c` drops them) writes the key's unnamed default
value; `ZwQueryValueKey` with an empty name reads it. The record format
moves to version 2, which admits the empty name; version 1 records (no
empty name) stay readable, and a version 1 record holding one is refused
whole.

**Chained interrupts (decision 2).** Up to four routines per host chain
on its line (`native.h` `isrs[]`), in connection order, as
`KeConnectInterrupt` (`ntoskrnl/ke/i386/irqobj.c`) inserts a shared object
at the tail of the vector's list: the NDIS MiniportISR (shared,
level-sensitive, as `ndis_mp_irq` admits it) and `IoConnectInterrupt`
KSERVICE_ROUTINEs (up to `NDIS_NT_INTERRUPTS` = 4 objects). A second
routine needs ShareVector on every connected one and on the new one, in
the same Mode (else STATUS_INVALID_PARAMETER). A delivery walks the chain as
`KiChainedDispatch`: level-sensitive stops at the first routine that
recognises the interrupt; latched calls every routine and passes again
while a pass recognised. The kernel's shared-line accounting then learns
whether any routine recognised it, the DPCs of recognising MiniportISRs run
in order, and the line is rearmed. Disconnecting one routine keeps the line
armed while another remains; the last one detaches it.

**SEH dispatch (decision 3)** (`seh.c`, `seh.h`). Sources: ReactOS
`sdk/lib/rtl/i386/except.c` RtlDispatchException, `sdk/lib/rtl/
exception.c` and `i386/except_asm.s` RtlUnwind, `ntoskrnl/ke/i386/
traphdlr.c`, `ntoskrnl/ke/i386/exp.c` KiDispatchException, and
`sdk/lib/crt/wine/except_i386.c` `_except_handler3` (the MSVC frame handler
the pack's drivers import from NTOSKRNL.EXE).

* The per-thread block: 8 KiB of host pool (the FS segment limit
  `arch_w32_fs_encode` gives) whose NT_TIB holds ExceptionList
  (EXCEPTION_CHAIN_END at start), StackBase/StackLimit (the dispatch
  stacks' extent) and Self. `proc_task_switch` loads FS with it for a host
  task (weak `ndis_user_tib`; a host task has no proc_thread, so the only
  change there is the fallback when `t` is NULL), and `ndis_user_return`
  gives the host's trap frame `CIUKI_W32_FS_SELECTOR`. The drivers' SEH
  prologues (`push handler; push fs:[0]; mov fs:[0],esp`) work unchanged.
* Which traps dispatch: those ReactOS dispatches in kernel mode: #DE
  (STATUS_INTEGER_DIVIDE_BY_ZERO), #BP (STATUS_BREAKPOINT, address and
  context Eip on the int3, three zero parameters), #OF
  (STATUS_INTEGER_OVERFLOW), #UD (STATUS_ILLEGAL_INSTRUCTION), #GP on
  RDMSR/WRMSR (STATUS_ACCESS_VIOLATION) and #PF (STATUS_ACCESS_VIOLATION,
  parameters write flag and address), each only after every emulation (flag
  sites, mediated stores, port and debug emulation) declined. The traps
  ReactOS makes fatal (bound check, other #GP, alignment, segment, stack,
  TSS, NMI) still quarantine.
* The dispatch: the CONTEXT (CONTEXT_FULL) and EXCEPTION_RECORD go on the
  faulting stack below its ESP, as KiDispatchException puts them on the
  stack, with the EXCEPTION_POINTERS below. The kernel walks the chain from
  the TIB; every record must lie on the faulting callback's own dispatch
  stack, above the exception data, 4-aligned, above the previous one, and
  below any NT callback-loop veneer frame still in progress on that stack
  (the kernel tracks the loops, `ndis_seh_loop`), so unwinding never
  abandons kernel-side loop state. A frame whose handler is the
  `_except_handler3` veneer is searched natively (scope entries {previous
  level, filter, handler}; enclosing levels must be outer ones); a filter
  runs with the frame's EBP and the EXCEPTION_POINTERS as its argument, the
  pointers also stored at [ebp-0x14]. Other handlers run as
  `handler(ExceptionRecord, EstablisherFrame, ContextRecord,
  DispatcherContext)`. EXCEPTION_CONTINUE_EXECUTION or
  ExceptionContinueExecution resumes from the CONTEXT (as a filter may
  have changed it); EXECUTE_HANDLER unwinds: each newer record is unwound
  (EH3 frames by the local unwind, running `__finally` blocks with the try
  level set to the enclosing one first; other handlers called once with
  EXCEPTION_UNWINDING) and removed from the chain, then the target's own
  inner `__finally` blocks run, its try level becomes the enclosing one and
  the host continues in the `__except` block with the frame's EBP and its
  saved ESP ([ebp-0x18]).
* Driver routines run on the host's stack below the exception data
  (at least 1 KiB of headroom, else the exception is unhandled), returning
  into a stub in `_except_handler3`'s veneer slot that hands EAX to the
  kernel (operation 0x5345, outside the export slots, accepted only from
  the stub's address while a dispatch runs):

  ```
       1                                  BITS 32
       2                                  handler3:
       3 00000000 B801000000                  mov eax, 1
       4 00000005 C3                          ret
       5                                  stub:
       6 00000006 89C1                        mov ecx, eax
       7 00000008 BB45530000                  mov ebx, 0x5345
       8 0000000D B80900444E                  mov eax, 0x4e440009
       9 00000012 CD80                        int 0x80
      10 00000014 0F0B                        ud2
  ```

  (NASM 3.02 listing; the veneer bytes are identical.)
* Containment kept: no frame takes the exception, an invalid chain or
  scope table, a handler outside the host's executable images,
  ExceptionNestedException or a collided unwind, a fault inside a routine
  the dispatch runs (no nested dispatch), more than 256 driver calls or
  4,096 chain steps, or too little stack: the host is quarantined as
  before, with the attempt record. A handled exception continues the
  driver; the watchdog still bounds a filter that keeps returning
  EXCEPTION_CONTINUE_EXECUTION on a faulting instruction.

**PnP instance ids (decision 4).** The device-interface symbolic link's
instance part is the device instance id the NT PnP manager gives a PCI
function whose bus driver reports no UniqueID: `ntoskrnl/io/pnpmgr/
devaction.c` IopCreateDeviceInstancePath prepends the parent devnode's
ParentIdPrefix and `&` to the bus driver's BusQueryInstanceID;
`pnpmgr.c` IopGetParentIdPrefix makes the prefix `"%lx&%lx"` of the
parent's Level and `RtlComputeCrc32(0, its UTF-16 instance path)`
(`sdk/lib/rtl/crc32.c`); the PCI bus driver's instance id is `"%02X"` of
(device << 3 | function), followed by the same for every bridge up to the
root bus (`drivers/bus/pcix/pci/id.c` PciQueryId). The parent of a bus-0
function is the root PCI bus devnode, `ACPI\PNP0A03\0` at Level 3 under the
ACPI HAL (Root\ACPI_HAL\0000, ACPI_HAL\PNP0C08\0) or `PCI_HAL\PNP0A03\0` at
Level 2 under the standard PC HAL, chosen by whether the power provider is
ACPI; a function on another bus hangs below the PCI-to-PCI or CardBus
bridge whose secondary bus it is (read from the bridge's configuration
space), whose own instance path is built the same way (depth at most 8).
Example: an nForce MCP NIC at 00:04.0 on an ACPI machine registers
`\??\PCI#VEN_10DE&DEV_0066&SUBSYS_...&REV_A1#3&609b8881&20#{guid}`.
Note: Windows XP's own prefixes have a third field (`3&267a616a&0&20`)
whose hash Microsoft does not document; ReactOS's two-field form is the one
with published code and is the one used.

**Several driver images in the real kernel host (first part of the
remaining item).** The production host now carries the export drivers its
driver imports (NVIDIA's NVNRM.SYS and NVSNPU.SYS for nvefd), as Windows'
MiResolveImageReferences loads them (ReactOS `ntoskrnl/mm/ARM3/sysldr.c`):

* `installed.c` plans them with `ndis_module_plan` (dependencies first),
  each file from the installed package, else `<Windows>\SYSTEM32\DRIVERS`
  (`ndis_package_driver_file`, where the INF's CopyFiles put it), read once
  and released after the images are loaded. A missing export driver fails
  the start, as it fails the importer's load on Windows.
* `ndis_native_prepare` loads each one before the driver, against the
  modules already loaded, at its own base (16 MiB above the driver's, 8 MiB
  apart, below the runtime), with its own user-memory record (the host's
  address space, its own pages and pins) and its own flag table; the shared
  relocation workspace is reused load after load. The driver's pages are
  what the modules leave of the reservation. Pre-entry discard unloads them
  importers first; quarantine retains them with the driver
  (`ndis_native_retain_memory`); the host's ownership check covers them.
* Flag sites, mediated stores, the INS preflight, the write probe and the
  flag-validity check select the image an address lies in
  (`ndis_host_image_at`, `ndis_host_flags_valid`); `ntimage_executable`
  already admitted the module set's code.
* `DllInitialize(RegistryPath)` of each export driver that exports one runs
  in the host at PASSIVE_LEVEL, dependencies first, before the driver's
  DriverEntry, with RegistryPath
  `\Registry\Machine\System\CurrentControlSet\Services\<base name without
  extension>`, freed after the call, as MmCallDllInitialize does; a failure
  status fails the start and stops the host; no answer within 2 s is a
  hang.
* The export drivers' INIT sections are discarded with the driver's, after
  MiniportInitialize returns.

Not yet: DllUnload at an orderly stop (the host is released as a whole),
and the nvnetbus bus-driver host (the next item). Superseded by Round 25 for DllUnload and the bus-driver PnP model.

### Round 25: 12 KiB dispatch stacks, the prepare fixture, DllUnload, the bus-driver PnP model

Lead decisions of 2026-11-29 15:09 (directive fx-ndis, "Round 25"): page
faults inside `__try` reach the driver's handler as ReactOS dispatches them,
and the ReactOS instance-id form stays (both accepted as implemented in
Round 24; no change). ReactOS 0.4.15 copies are in the lane's
`build/codex/r25/reactos/`; Microsoft pages in `build/codex/r25/msdocs/`.

**Dispatch stacks (decision 3).** Each of the NDIS_HOST_DEPTH callback
stacks is `KERNEL_STACK_SIZE`, 12,288 bytes, the x86 NT kernel stack a
driver routine runs on (ReactOS `sdk/include/xdk/x86/ke.h`; the WDK's
`wdm.h`): `NDIS_DISPATCH_STACK_BYTES` in `native.h`, used by
`ndis_native_prepare`, the binding in `installed.c`, the TIB's
StackBase/StackLimit and the SEH room check. A driver that stays within the
stack Windows gives it leaves room for the CONTEXT, the EXCEPTION_RECORD,
the EXCEPTION_POINTERS and the filter headroom: a fault 10 KiB deep is
dispatched (`seh_test.c`). The runtime grows by 32 KiB per host.

**The prepare fixture.** `tests/host/ndis/native_prepare_test.c` runs
`ndis_native_prepare` with two export drivers against the production
address-space code (core/vmm.c's user address spaces, `user_memory.c`, the
loader and the flag tables) over fake physical RAM: the images at their
bases, imports bound across them (driver -> A, driver -> B, A -> B; NDIS.SYS
to a host veneer), per-image flag tables and `ndis_host_image_at`, read-only
code pages, the 12 KiB stacks resident, pinned and writable, the unload graph
and DllUnload routines recorded, and discard plus four failed starts (a
missing export, a missing export driver, too small a reservation, an
unadmitted image) giving every frame, pin and the task back.

**DllUnload at an orderly stop.** After MiniportHalt (not after the
shutdown handler: Windows powers off without unloading drivers) the host
unloads its images as Windows unloads an NDIS miniport driver once its last
adapter is halted (`io/iomgr/driver.c` IopUnloadDriver: DriverUnload, then
MmUnloadSystemImage; NDIS calls the handler NdisMRegisterUnloadHandler
registered, `drivers/network/ndis/ndis/miniport.c` and Microsoft's
NdisMRegisterUnloadHandler page): first the unload handler with the
DRIVER_OBJECT DriverEntry received, then the export drivers' DllUnload in
MiDereferenceImports order (`mm/ARM3/sysldr.c`): each image's imports lose a
reference in import-directory order; one reaching zero has its DllUnload
called (none exported: it stays loaded, MiCallDllUnloadAndUnloadDll); on
success its own imports are dereferenced depth first; a failure status keeps
it and its references loaded and is not a fault. Each routine runs in the
host at PASSIVE_LEVEL with a 2 s bound (`NDIS_UNLOAD_BOUND_US`); a hang stops
the host as a fault with its attempt record. `ndis_native_unload` is polled
by the network stack's stop (`netif.c`) and by the service stop
(`installed.c`), whose halt deadline no longer cuts an unload in progress
(each routine carries its own bound). The host's address space is released
whole afterwards in every case.

**The bus-driver PnP model** (`bus.c`, `bus.h`; the PnP manager's side in
`nt_services.c`). It runs the Windows NT PnP manager's sequence for a WDM
bus driver in the isolated host (nvnetbus.sys on its PCI function):

* `ndis_nt_driver_create`: the DRIVER_OBJECT and DRIVER_EXTENSION as
  IopInitializeDriverModule leaves them before DriverEntry (Type 4, Size
  0xA8, DriverStart/DriverSize/DriverInit, DriverExtension->DriverObject,
  ServiceKeyName NUL-terminated), registered as a host driver.
  MajorFunction entries are NULL and the host's I/O manager dispatches a
  NULL entry as IopInvalidDeviceRequest (STATUS_INVALID_DEVICE_REQUEST,
  completed), in `irp_send` and in the PnP manager's own sends. This is the
  one difference from Windows, which stores the address of
  IopInvalidDeviceRequest: a driver that called another driver's NULL entry
  directly would fault, and the fault is contained.
* `ndis_nt_pci_pdo`: the PCI PDO made before AddDevice, nothing attached
  (as `drivers/bus/pci/fdo.c` makes it).
* `ndis_nt_pnp_begin`/`ndis_nt_pnp_end`: IopSynchronousCall
  (`io/pnpmgr/pnpirp.c`). IoGetAttachedDeviceReference; an IRP of the top's
  StackSize, IoStatus STATUS_NOT_SUPPORTED/0; the next location copied in
  and made current. The top's dispatch routine runs as a PASSIVE lifecycle
  call. The routine's status is the result unless it is STATUS_PENDING,
  when the IoStatusBlock written at completion is. Completion goes through
  the existing IofCompleteRequest walk, so the completion routines of the
  drivers below run as for any IRP. A routine that returns neither
  STATUS_PENDING nor a completed IRP is a contained fault.
* `ndis_bus_poll` steps:
  1. DriverEntry(DriverObject, RegistryPath);
  2. DriverExtension->AddDevice(DriverObject, PCI PDO);
  3. IRP_MN_START_DEVICE with the raw and translated CM_RESOURCE_LISTs;
  4. IRP_MN_QUERY_DEVICE_RELATIONS(BusRelations). The children get
     DO_BUS_ENUMERATED_DEVICE and keep the bus driver's reference as their
     devnode's; the DEVICE_RELATIONS block is freed; a failed query means
     no children (`PiEnumerateDevice`);
  5. for each child, as PiInitializeDevNode orders them: BusQueryDeviceID,
     IRP_MN_QUERY_CAPABILITIES (Size 0x40, Version 1, Address and UINumber
     -1, as IopQueryDeviceCapabilities prepares it), BusQueryInstanceID,
     BusQueryHardwareIDs, BusQueryCompatibleIDs. Each string is validated as
     IopValidateID validates it: 199 characters per string, 0x20-0x7F
     without ',', ' ' read as '_', one '\' in device IDs, none in instance
     IDs, multi-sz lists. The string is freed afterwards. An invalid ID is
     not recorded; it is not a fault.
* A DriverEntry, AddDevice or START failure ends the bring-up (-ENODEV).
  The host stays live for an orderly stop.
* Removal, as Microsoft's IRP_MN_REMOVE_DEVICE page describes an orderly
  removal:
  1. QUERY_REMOVE to the children, then to the bus device;
  2. a veto sends CANCEL_REMOVE to every device already queried, the
     vetoing one included, and ends the removal;
  3. otherwise REMOVE to the children, dropping the devnode's reference (a
     deletion the bus driver asked for completes), then to the bus device.
* Every routine and every pended IRP has a 2 s bound (`NDIS_BUS_CALL_US`).
  A hang stops the host as a fault.
* `ndis_bus_id_score`: Microsoft's identifier score ("Identifier Score",
  the order Windows 2000/XP Setup also uses). 0x0HHH: a device hardware ID
  equals the INF hardware ID. 0x1HHH: a device hardware ID equals an INF
  compatible ID. 0x2HHH: a device compatible ID equals the INF hardware ID.
  0x3HHH, j + k*0x100: a device compatible ID equals an INF compatible ID.
  Comparison is case-insensitive and the lower score wins. The child
  `{1a3e09be-1e45-494b-9174-d7385b45bbf5}\NVNET_DEV00DF` scores 0 against
  `nvenetfd.inf`'s Models entry.
* `ndis_nt_pnp_child_bind`: the miniport bound to a bus-enumerated child.
  NdisMGetDeviceProperty returns the child as the PDO and as the next device,
  with NDIS's FDO attached above it (StackSize one more). The miniport's
  IRPs to its next device therefore reach the bus driver's dispatch through
  the existing loop. Unbinding detaches NDIS's FDO before the child's
  REMOVE.
* `ndis_native_bus_ops` gives the model the real host's operations:
  lifecycle calls, results by token, liveness, and the fault stop.

Not yet wired: the installed-package side. Today `installed.c` starts one
NDIS package on the PCI function. For an nForce MCP it must instead:

1. start the bus INF's package (nvnetbus.sys, class
   {1a3e09be-1e45-494b-9174-d7385b45bbf5});
2. run the model;
3. pick the child's INF (`nvenetfd.inf`) by identifier score;
4. load nvefd as the driver image in the same host (nvnetbus.sys and its
   NVNRM.SYS/NVSNPU.SYS imports as modules, nvnetbus's DriverEntry instead
   of a DllInitialize).

The child's resource queries (QUERY_RESOURCES and
QUERY_RESOURCE_REQUIREMENTS) are not sent. NdisMGetDeviceProperty returns
the PCI function's lists, and IoGetDeviceProperty on the child PDO is not
answered.

### Round 26: IopInvalidDeviceRequest, the child's resources, the bus package's host

Lead decisions 2026-11-29 17:01.

**Decision 1: unset dispatch entries.** IopInitializeDriverModule stores
IopInvalidDeviceRequest in every MajorFunction entry before DriverEntry
(ReactOS 0.4.15 `ntoskrnl/io/iomgr/driver.c`). The host now does the same
with one more NT veneer slot (operation 198, `NDIS_NT_EXPORTS` 201), exported
as `CiukiInvalidDeviceRequest` (no Windows module exports that name). The
entries are set in the bus driver's DRIVER_OBJECT (`ndis_nt_driver_create`)
and in the miniport's own object (`installed.c`,
`ndis_nt_driver_dispatch_init`). The veneer is native code; it does exactly
what the ReactOS routine does. NASM 2.16 listing (base 0x500000):

```
00000000 8B442408          mov eax,[esp+8]                  ; Irp
00000004 C74018100000C0    mov dword [eax+0x18],0xC0000010  ; IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST
0000000B 83601C00          and dword [eax+0x1c],0           ; IoStatus.Information = 0
0000000F 89C1              mov ecx,eax                      ; IofCompleteRequest(Irp, IO_NO_INCREMENT)
00000011 31D2              xor edx,edx
00000013 E8(68F9FFFF)      call IofCompleteRequest          ; rel32 resolved at emission (operation 146)
00000018 B8100000C0        mov eax,0xC0000010
0000001D C20800            ret 8
```

`irp_send` and `ndis_nt_pnp_begin` accept the veneer's address as a dispatch
routine besides the driver's code. A NULL entry a driver writes itself is
still answered by the kernel as the same routine; Windows would call address
0.

**Decision 2: the child's resources** (`pnp_resources.c`, `bus.c`).

* After the IDs, a child is asked, in PiInitializeDevNode's order:
  - IRP_MN_QUERY_DEVICE_TEXT for the description, then the location, with
    the LCID (default 0x0409);
  - IRP_MN_QUERY_BUS_INFORMATION;
  - IRP_MN_QUERY_RESOURCES, the boot configuration;
  - IRP_MN_QUERY_RESOURCE_REQUIREMENTS.

  Every returned block is copied (bounded) and freed as the PnP manager
  frees it (`ndis_nt_pnp_take`).
* `ndis_bus_child_start` runs IopAssignDeviceResources, then
  PiIrpStartDevice (ReactOS 0.4.15 `pnpres.c`, `pnpirp.c`):
  1. IRP_MN_FILTER_RESOURCE_REQUIREMENTS to the child's stack, with
     IoStatus.Information preset to the list (IopSynchronousCall's special
     case). NDIS, the child's function driver, forwards this IRP unchanged
     (ReactOS `drivers/network/ndis/ndis/miniport.c` NdisIDispatchPnp). A
     new list returned replaces the requirements; the driver freed the old
     one (Microsoft IRP_MN_FILTER_RESOURCE_REQUIREMENTS, "Operation").
  2. The assignment:
     - the boot configuration is kept when it conflicts with nothing,
       otherwise dropped;
     - the requirements complete it as IopFixupResourceListWithRequirements
       does (preferred, then IO_RESOURCE_ALTERNATIVE descriptors, then the
       next alternative list; Start from MinimumAddress by Alignment; the
       lowest free vector);
     - the x86 translation: ports and memory unchanged, line L becomes
       vector 0x30+L at IRQL 27-L.
  3. IRP_MN_START_DEVICE with the raw and translated lists. NDIS forwards
     START down before it initializes the miniport (NdisIForwardIrpAndWait,
     NdisIPnPStartDevice).
* The arbiter is the host's. A child can only be given the PCI function's
  own resources, as a multifunction parent's children share the parent's
  resources (Microsoft "Using the System-Supplied Multifunction Bus Driver":
  mf.sys "arbitrates resources, such as I/O ports and IRQs, between the
  functions"; "Creating Resource Maps for a Multifunction Device"). Anything
  else is a conflict:
  - DMA channels and bus numbers are never free;
  - ConfigData is the list's priority, not a resource;
  - device-private data is passed through. ReactOS reports it unsupported;
    Windows passes it.
* A conflict is CM_PROB_NORMAL_CONFLICT (12) and a failed START is
  CM_PROB_FAILED_START (10). Neither is a fault.
* Following ReactOS, a conflicting boot configuration without requirements
  is dropped and the child starts with no resources.
* NDIS then answers from START's lists (`ndis_services_child_resources`):
  - NdisMQueryAdapterResources returns List[0]'s partial list;
  - NdisMPciAssignResources returns &List[0].PartialResourceList;
  - NdisMGetDeviceProperty returns the pair;
  - with no resources, the queries fail (ReactOS `hardware.c`).
* The child's lists are freed at its removal.
* The function's own pair is built in one place
  (`ndis_pnp_function_lists`), for the bus START and for
  NdisMGetDeviceProperty.

**Decision 3: the bus package's host** (`bus.c` `ndis_bus_host_*`,
`installed.c`, `native_ndis.c`).

* A host with a bus package loads three kinds of image:
  - the bus driver (`nvnetbus.sys`) as a module, after its own export
    drivers;
  - the child package's export drivers not already loaded;
  - the child's miniport as the driver image.
* After DllInitialize, the sequence runs as the Windows PnP manager runs it:
  1. the PCI PDO;
  2. the bus driver's DRIVER_OBJECT, with RegistryPath
     `\Registry\Machine\System\CurrentControlSet\Services\<bus service>`;
  3. the function's lists in START;
  4. enumeration;
  5. the child whose IDs best score against the child package's matching ID
     (Windows binds the installed driver to that devnode);
  6. the child's assignment and START, its lists given to NDIS, the
     miniport bound;
  7. only then the miniport's DriverEntry and MiniportInitialize.
* That order differs from Windows in one place: Windows runs the miniport's
  DriverEntry before the child's START. The bus driver cannot observe the
  difference.
* The sequence is polled from the activation's `initialized()`; each driver
  routine is bounded by `NDIS_BUS_CALL_US`.
* A device problem (no matching child, a conflict, a failed START):
  - closes the attempt record, since it is not a hang;
  - shows `bus_device_problem_<code>:<reason>`;
  - stops the host.

  A fault keeps the attempt record (the next boot skips the adapter).
* Orderly stop (`ndis_native_unload`): after the miniport's unload handler
  and DllUnload walk:
  1. the miniport leaves the child's stack;
  2. the bus is removed, children first;
  3. DriverUnload(DriverObject) is called if the bus driver has one; without
     one the driver stays loaded (IopUnloadDriver).

  A veto ends the removal and the host stops with its devices.

Remaining for this model:

* The bus driver's ZwOpenKey of its own service key reads the child
  package's service view (one view per host).
* The second post-start pass of PiStartDeviceFinal (QUERY_CAPABILITIES,
  QUERY_PNP_DEVICE_STATE, BusRelations of the started child) is not sent.
* Device Manager shows one row per PCI function (the network adapter). The
  bus as a system device and the child as its own row need a device record
  carrying the child's IDs (report, "Remaining").

### Round 27: Windows' bring-up order below a bus, the post-start pass, a bus running alone

Lead decisions of 2026-11-29 17:50. Sources: ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/devaction.c`
(PiStartDeviceFinal, PiUpdateDeviceState, PiDevNodeStateMachine), `ntoskrnl/io/pnpmgr/pnpmgr.c`
(IoGetDeviceProperty), `drivers/network/ndis/ndis/miniport.c` (NdisIDispatchPnp, NdisIAddDevice,
NdisIForwardIrpAndWait); Microsoft IRP_MN_QUERY_PNP_DEVICE_STATE and IRP_MN_QUERY_CAPABILITIES (copies in
`build/codex/r27/`).

**Order (decision 4).** After the bus driver's START the PCI function's devnode gets PiStartDeviceFinal's
pass (QUERY_CAPABILITIES, QUERY_PNP_DEVICE_STATE), then its BusRelations and each child's
PiInitializeDevNode queries. `ndis_bus_host_poll` stops there (NDIS_BUS_HOST_ENUMERATED) with the child the
package's matching ID selects. `installed.c` then runs, as Windows does:

1. the child's miniport DriverEntry, with `hold_initialize` (miniport.c): a successful DriverEntry leaves the
   miniport REGISTERED with `entry_done`;
2. NDIS's AddDevice on the child PDO (`ndis_bus_host_attach`, `ndis_nt_pnp_child_attach`): NDIS's FDO,
   FILE_DEVICE_PHYSICAL_NETCARD, StackSize one more than the child's, attached above it;
3. the child's FILTER, assignment and START (`ndis_bus_host_child_start`). The IRPs now reach NDIS's FDO
   first, which forwards them as NdisIDispatchPnp does: START with NdisIForwardIrpAndWait (the next
   location, NDIS's own above it), every other minor with IoSkipCurrentIrpStackLocation;
   QUERY_PNP_DEVICE_STATE is first set to success with the adapter's PnPFlags (none);
4. the child's own PiStartDeviceFinal pass (capabilities again, device state, its BusRelations: grandchildren
   are counted and released, CiukiOS enumerates no deeper);
5. the child's lists given to NDIS, then MiniportInitialize (`ndis_mp_initialize`).

A device state of DISABLED, REMOVED or FAILED (without RESOURCE_REQUIREMENTS_CHANGED) after START is
CM_PROB_HARDWARE_DISABLED (29), CM_PROB_DEVICE_NOT_THERE (24) or CM_PROB_FAILED_POST_START (43), as
PiUpdateDeviceState sets them. On the bus device such a state fails the bus; DONT_DISPLAY_IN_UI and
NOT_DISABLEABLE are kept and reported. A pool list a driver allocates after freeing the FILTER list it was
given may reuse that address; the block's tag tells the two apart (round-26 defect found by the new order).

**A child's problem keeps the bus (decision 3).** No matching child (or no child package: the bus runs alone,
every child at CM_PROB_FAILED_INSTALL, 28), a conflict, a failed START, a post-start state, a DriverEntry that
returns failure (CM_PROB_FAILED_DRIVER_ENTRY, 37) or a MiniportInitialize that returns failure
(CM_PROB_FAILED_START, 10) is the child's problem: NDIS leaves the child's stack, the host stays live, the
attempt record closes (the bring-up of the bus passed) and the activation state is NDIS_ACT_BUS
(`initialized()` returns 2). Only a hang or a crash is still a fault of the whole host. The bus device's own
problem (DriverEntry, AddDevice, START or post-start state) stops the host with the problem named, as before.
A running bus is polled by the service worker (its DPCs and timers); Disable stops it in order (bus removal,
DriverUnload, then the host); a child package installed while the bus runs alone restarts the function's
host with both packages (`child_installed`). The miniport's own unload runs below a bus once its DriverEntry
succeeded, whether or not its device started (the I/O manager unloads a driver without devices); a failed
DriverEntry is never followed by an unload.

**IoGetDeviceProperty on the child.** Answered from its devnode as ReactOS reads it: DeviceDesc (the installed
child INF's name, else the bus driver's device text), HardwareID/CompatibleIDs, BootConfiguration (and the
translated form: the same list or success with 0 bytes, as ReactOS returns it; a deviation from Windows,
which translates), Class/ClassGUID/Driver of the child package, LocationInformation, the empty object name of
an unnamed PDO, BusTypeGuid/LegacyBusType/BusNumber from PNP_BUS_INFORMATION, the enumerator, the
capabilities' Address, InstallState, RemovalPolicy from SurpriseRemovalOK/Removable. A device object without
a devnode (a driver-created FDO) is STATUS_INVALID_DEVICE_REQUEST ("Only PDOs can call this").

**The bus driver's own service key.** The host serves a second registry view: `bus_parameters`, the bus
package, at `\Registry\Machine\System\CurrentControlSet\Services\<bus service>` and below (its "service/"
values). Its paths carry the byte U+0001 internally, so a key name holding U+0001 names no key (a deviation
no driver meets); what the bus driver writes, creates or makes volatile there lives under "bus/" in the
host's written-value store, persisted with the host's record (the child package's).

**User space.** `ciuki_device_children` (abi.h, a size-dispatched query of call 76, no new call number) reports
each bus host's children: IDs, device texts, problem, started, PnP flags, capabilities, device state and the
bound child package. Device Manager shows the function as a System device named by the bus INF, the children
under Network adapters (a driver bound) or "Other devices" (code 28), with a General/Details dialog; Install
from pack on a child row previews Net INFs against the child's IDs (`dp_preview_child_media`).

### Round 28: queued child removal, re-enumeration, translated boot configuration, the bus driver's record

Lead decisions of 2026-11-29 18:50. Sources: ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/devaction.c`
(PiUpdateDeviceState, PiDevNodeStateMachine, IopRemoveDevice, IopPrepareDeviceForRemoval,
IopSendRemoveDevice, PiEnumerateDevice) and `drivers/network/ndis/ndis/miniport.c` (NdisIDispatchPnp);
Microsoft "IRP_MN_QUERY_REMOVE_DEVICE"; the OSR NTDEV thread "IoGetDeviceProperty in Windows XP"
(2010-12-14: DevicePropertyBootConfigurationTranslated returns STATUS_NOT_SUPPORTED on Windows XP and the
translated list on Vista and 7).

**Queued removal (decision 3).** A child whose post-start device state gives it a problem
(PiUpdateDeviceState: DeviceNodeAwaitingQueuedRemoval) is removed at once (NDIS_BUS_CHILD_REMOVAL): no IRP
when it is NOT_DISABLEABLE ("Removal not allowed"); IRP_MN_QUERY_REMOVE_DEVICE to its stack;
IRP_MN_QUERY_DEVICE_RELATIONS(RemovalRelations) and QUERY_REMOVE to each relation; a veto sends
IRP_MN_CANCEL_REMOVE_DEVICE to every device queried, the child's own stack included (Microsoft's wording;
ReactOS 0.4.15 leaves the child itself uncancelled when a relation vetoes); otherwise
IRP_MN_REMOVE_DEVICE to the relations, then to the child, each reference dropped. NDIS's FDO forwards the
three (CANCEL_REMOVE/CANCEL_STOP with NdisIForwardIrpAndWait, the next location) and leaves the stack on
REMOVE; the devnode keeps its problem for Device Manager and gets no IRP at the bus's removal.

**Re-enumeration.** IoInvalidateDeviceRelations(BusRelations) after START (bit 0 of `services->relations`;
any device's request re-enumerates the bus, the only enumerating devnode CiukiOS models) makes the service
worker query BusRelations again (`ndis_bus_host_service`, PiEnumerateDevice): a known PDO's extra reference
is released; a new PDO becomes a child with PiInitializeDevNode's queries (up to four children; more are
released, as ReactOS skips a PDO without a devnode); a child no longer reported is gone (DNF_DEVICE_GONE):
IRP_MN_SURPRISE_REMOVAL then REMOVE_DEVICE, no QUERY_REMOVE. The child NDIS is bound to is not sent IRPs
while bound: the host is told (`child_gone`), the miniport is halted and the bus removed in order, where the
gone child gets SURPRISE_REMOVAL and REMOVE; Device Manager shows `child_device_gone`. A failed query is no
change; a hang is a fault of the host.

**Translated boot configuration (decision 4).** DevicePropertyBootConfigurationTranslated is the boot list
translated as the assignment is (`ndis_pnp_translate`: ports and memory unchanged, line L to vector 0x30+L at
IRQL 27-L, every full descriptor, device-specific blocks skipped), as Windows Vista and later return it;
none when the list has no translation (an IRQ above 15). Windows XP itself answers STATUS_NOT_SUPPORTED.

**The bus driver's written values (decision 5).** With a child bound, its "bus/" values persist in the bus
package's own sealed record (`config.ndp` of the bus package) as "service/<path>", the keys that record has
when the bus runs alone, with their own sequence (`config_bus_sequence`); the child package's record keeps
the rest. Restore reads the bus record first; a round-27 child record's "bus/" entries fill only what the bus
record lacks and move to it at the next store. Each record is blocked on its own (unreadable, replaced). Both
views share the service view's key bound so the re-keyed form always fits.

### Round 29: the protocol and intermediate-driver binding engine (Intel ANS, first stage)

Lead decisions of 2026-11-29 19:36. Sources (copies in the lane's `build/codex/r29/`): ReactOS 0.4.15
`drivers/network/ndis/ndis/protocol.c` (NdisRegisterProtocol, ndisBindMiniportsToProtocol, NdisOpenAdapter,
ProRequest, ProSend, NdisReEnumerateProtocolBindings), `miniport.c` (MiniIndicateReceivePacket,
NdisReturnPackets) and `50stubs.c` (whose NdisIM* calls are unimplemented); Microsoft's NdisIM* reference
(windows-driver-docs-ddi `ndis/nf-ndis-ndisiminitializedeviceinstanceex.md`, `...deinitializedeviceinstance`,
`...cancelinitializedeviceinstance`, `...associateminiport`, `...getbindingcontext`,
`nf-ndis-ndisreenumerateprotocolbindings.md`); Open Watcom 2.0 `h/nt/ddk/ndis.h` (the NdisSend,
NdisSendPackets and NdisTransferData macros call the NDIS_OPEN_BLOCK's SendHandler, SendPacketsHandler and
TransferDataHandler with its BindingHandle; the pack's `ianswxp.sys` imports none of the three).

**The engine (`src/kernel/ndis/binding.c`).** Like the miniport upper edge, it runs no foreign code: every
protocol or IM handler is a queued call collected by token. It holds the host's adapters, the registered
protocols, their opens (NDIS_OPEN_BLOCK in the driver's pool, its public 108-byte prefix), the bind and
unbind work, an adapter's request queue, the sends in flight, the indicated packets protocols hold, and the
IM driver's virtual-miniport instances.

* **Registration.** NdisRegisterProtocol accepts the NDIS 3.0, 4.0 and 5.0 characteristics (56, 76, 108
  bytes; NDIS_STATUS_BAD_VERSION, NDIS_STATUS_BAD_CHARACTERISTICS as ReactOS), every handler inside a loaded
  image, the name upcased as RtlUpcaseUnicodeString; a second registration of the same name fails.
  NdisDeregisterProtocol fails while the protocol still has an open or bind work.
* **Binding.** The handle is valid before any bind (ReactOS); the binds run after DriverEntry returns, on the
  host's worker, one per protocol at a time, as Windows 2000 and later bind from a worker thread. The adapters
  are the protocol's Linkage\Bind in order, else every adapter (ReactOS), never the virtual miniports of the
  protocol's own IM driver (NetCfg's LowerRange excludes them). ProtocolBindAdapter receives the device name
  and SystemSpecific1 `\Registry\Machine\System\CurrentControlSet\Services\<adapter>\Parameters\<PROTOCOL>`
  (ReactOS). A PENDING bind waits for NdisCompleteBindAdapter, also when the driver completes it inside its
  handler first; a completion inside a handler that then returns a final status is a driver error. After the
  first pass the protocol gets NetEventBindsComplete with a NULL binding context. NdisReEnumerateProtocolBindings
  binds what is configured and unbound.
* **Opens.** NdisOpenAdapter: ADAPTER_NOT_FOUND for an adapter that is not started, the first matching
  medium of the protocol's array (UNSUPPORTED_MEDIA otherwise), synchronous success as ReactOS. The open block
  carries the protocol's completion and indication handlers and the host's SendHandler, SendPacketsHandler,
  TransferDataHandler, ResetHandler and RequestHandler veneers (`CiukiOpen*`, which NdisGetRoutineAddress does
  not return). NdisCloseAdapter pends while sends, requests or queued calls are outstanding and completes with
  ProtocolCloseAdapterComplete.
* **I/O.** Requests to one adapter run one at a time in arrival order; an immediate answer is NdisRequest's
  status, a pended one completes with ProtocolRequestComplete and BytesWritten/BytesNeeded written to the
  NDIS_REQUEST. NdisSend/SendHandler: a final status is returned without SendComplete; NdisSendPackets
  completes every packet through ProtocolSendComplete. Receive indications go to ProtocolReceivePacket
  unless the packet's status is NDIS_STATUS_RESOURCES (its INT result counts the NdisReturnPackets calls
  that will follow; the miniport gets the packet back when the last one comes), else to ProtocolReceive with
  the 14-byte header and the rest as lookahead in one host copy, MacReceiveContext the packet;
  NdisGetReceivedPacket answers inside that ReceiveHandler only, never for a RESOURCES packet (that descriptor
  is the miniport's again when its indication returns); NdisTransferData copies from that packet;
  ProtocolReceiveComplete follows each batch. Status indications reach every open with the buffer copied.
* **IM drivers.** NdisIMRegisterLayeredMiniport validates the NDIS 4.0/5.0/5.1 miniport characteristics as
  NdisMRegisterMiniport does and keeps a copy for the virtual miniports; NdisIMAssociateMiniport links it to
  the driver's protocol. NdisIMInitializeDeviceInstanceEx records the request (NDIS_STATUS_NOT_ACCEPTED when
  that instance is already requested or running); MiniportInitialize runs once PnP has also started the
  instance's device, possibly later, as Microsoft describes. NdisIMCancelInitializeDeviceInstance succeeds
  only before MiniportInitialize. NdisIMDeInitializeDeviceInstance unbinds what is above the virtual
  miniport, then queues MiniportHalt. NdisIMGetDeviceContext/GetBindingContext return the instance's context;
  NdisIMNotifyPnPEvent succeeds for the NET_PNP_EVENT codes, since the binding above a CiukiOS virtual miniport
  is the native netif, which does not veto.
* **Containment.** A handler that does not return in 5 s, a pended bind, unbind or close not completed in
  30 s, an unbind that leaves its binding open, a second send of a packet in flight, a return of a packet
  nobody holds, a completion for an unknown context and a negative ProtocolReceivePacket count are faults:
  the host stops as for any miniport fault (the attempt record applies).

**Host changes.** Every host has an engine (`struct ndis_native.binding`), polled with the miniport. The
callback vector carries seven arguments (ProtocolReceive takes seven; `ndis_dispatch.asm`, `channel.h`).
The services read up to eleven argument words (NdisOpenAdapter). 28 NDIS services are appended (operations
130-157), within the existing veneer pages.

**State after this stage.** The six Intel ANS images (`ianswxp.sys`, `iansw2k.sys`) load: 110 of 118 pack
NDIS images (104 before). No adapter is offered to protocols yet and no virtual miniport is started in a real
host (`instance_start` refuses): an IM driver registers and finds nothing to bind, as on Windows without
bindings. Next stages: the physical miniport's upper edge to the engine (its receive indications, send
completions, request completions) and the virtual miniport as the second adapter model whose upper edge is
netif; the package kinds for NetTrans protocols and root-enumerated virtual-miniport instances; the NetCfg
notify object (`PRONtObj.dll`) as an in-process COM object in an isolated Win32 helper, which creates the
instances (teams, VLANs).

**Translated boot configuration (decision 3).** DevicePropertyBootConfigurationTranslated answers
STATUS_NOT_SUPPORTED, as Windows XP does (OSR NTDEV, 2010-12-14); this supersedes round 28's translated
answer. `ndis_pnp_translate` remains, unused by any property.

### Round 30: the upper edge below protocols, virtual miniports, per-binding configuration, children v2

Lead decisions of 2026-11-29 20:12. Sources: ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c`
(MiniIndicateReceivePacket, NdisReturnPackets, MiniReset and MiniResetComplete: NDIS_STATUS_RESET_START before
MiniportReset, NDIS_STATUS_RESET_END and the requester's ResetComplete after it) and `protocol.c` (ProSend,
ProRequest, ProReset), copies in the lane's `build/codex/r29/reactos/`; Microsoft windows-driver-docs-ddi
`ndis/nf-ndis-ndisopenprotocolconfiguration.md` ("the per-adapter parameters key in the registry protocol
section", named by ProtocolBindAdapter's SystemSpecific1), `nc-ndis-protocol_bind_adapter_ex.md`,
`nf-ndis-ndisimregisterlayeredminiport.md` and `nf-ndis-ndismregisterdevice.md`, copies in
`build/codex/r30/msdocs/`; the DDK passthru IM sample's attribute flags and its use of NdisIMGetDeviceContext
inside MiniportInitialize.

**The physical adapter below protocols (decision 3, stage (a)).** `src/kernel/ndis/upper.c` publishes the
host's miniport as the binding engine's adapter 0 once it runs, under `\Device\{GUID}` (an RFC 9562 version 8
UUID from SHA-256 of the PCI identity, stable across boots like the NetCfgInstanceId Windows writes at install,
until the package record carries one), and withdraws it when the miniport stops or fails. Its upper edge
(`miniport.c`) then serves protocols as NDIS does:

* **Receive.** With a protocol bound, NdisMIndicateReceivePacket's packets go to the engine. A SUCCESS packet
  of a miniport with MiniportReturnPacket is held (up to `NDIS_MP_HELD`, the engine's own packet bound) until
  the protocols' last NdisReturnPackets, then given back through MiniportReturnPacket at DISPATCH_LEVEL; any
  other packet, and a lookahead or TransferData frame the host copied, is indicated as RESOURCES (the engine
  copies it before the indication returns; ProtocolReceive sees the frame). The netif keeps its copy while
  the physical miniport feeds it. A held packet cannot be indicated again or freed.
* **Send.** NdisSend and NdisSendPackets reach MiniportSend/SendPackets with the protocol's own packet (its
  OOB status set to PENDING first); a serialized result, the packet status of a serialized SendPackets, or
  NdisMSendComplete completes it to the engine (ProtocolSendComplete) once the miniport's call returned.
  RESOURCES back-pressure requeues it until NdisMSendResourcesAvailable, as NDIS queues sends. At most
  `NDIS_MP_PROTOCOL_SENDS` (16) are in flight per adapter; beyond them NdisSend answers RESOURCES. A send the
  miniport never completes within 1 s (30 s for a virtual miniport) is a contained hang.
* **Requests.** One protocol request at a time (the engine's FIFO per adapter) uses the control slot with
  the protocol's buffer; BytesWritten/BytesNeeded go back with ProtocolRequestComplete. While the physical
  miniport also feeds the netif, a protocol's OID_GEN_CURRENT_PACKET_FILTER is merged with the netif's
  directed+broadcast filter (NDIS's filter library ORs the bindings' filters).
* **Reset and status.** NdisReset is queued until the adapter is idle; NDIS_STATUS_RESET_START, the reset,
  NDIS_STATUS_RESET_END and the requester's ProtocolResetComplete follow MiniReset/MiniResetComplete. Every
  NdisMIndicateStatus (with its buffer) and StatusComplete reaches the bound protocols.
* **Halt.** MiniportHalt waits until the engine has unbound every protocol (ProtocolUnbindAdapter for each
  open) and every send, request, reset and held packet came back, as NDIS unbinds before halting.

**The virtual miniport (the second adapter model).** When PnP starts an instance the IM driver asked for
(NdisIMInitializeDeviceInstanceEx), `upper.c` creates a second `struct ndis_miniport` (kernel memory,
`MM_NET`, at most `NDIS_BIND_INSTANCES` per host) running the layered characteristics the engine validated:
its block gets the same NDIS macro slots, its MiniportInitialize gets its own WrapperConfigurationContext
(NdisOpenConfiguration on it reads the instance's "virtual/" view), NdisIMGetDeviceContext answers inside
MiniportInitialize, NdisMSetAttributesEx accepts the IM flags (INTERMEDIATE_DRIVER, the timeout bypasses,
NO_HALT_ON_SUSPEND, SURPRISE_REMOVE_OK, DESERIALIZE) and NdisInterfaceInternal, and the startup OIDs run as
for a physical adapter. A failed MiniportInitialize is the instance's failure (the host keeps running). Once
it runs, the engine publishes it (protocols other than its own IM driver may bind it) and the netif moves to
it: the physical miniport stops taking netif frames, drains its transmits, and the ring cursors move with the
channel (Windows' notify object moves TCP/IP's binding from the physical adapter to the virtual one). The
NdisM* calls are routed by their adapter handle (or WrapperConfigurationContext) to the miniport they name.
NdisIMDeInitializeDeviceInstance gives the netif back to the physical miniport before the virtual
MiniportHalt. The netif's link and MAC follow the miniport that feeds it.

**Per-binding protocol configuration (decision 1).** ProtocolBindAdapter's SystemSpecific1 is now
`\Registry\Machine\System\CurrentControlSet\Services\<PROTOCOL>\Parameters\Adapters\<adapter>` (the adapter's
name after `\Device\`), Windows 2000 and later's layout (Tcpip\Parameters\Adapters\{GUID} on XP); round 29
used ReactOS's NT 4 form. NdisOpenProtocolConfiguration on it opens the "binding/<adapter>" values of the
protocol package's record (`ndis_services.protocol_parameters`, the host's own package when it is NULL) for an
adapter of the host, as NetCfg creates the key with the binding; its subkeys open by name or index, and
NdisWriteConfiguration on it persists under that key in the written store (rounds 20-21). Another adapter's
key, or a path outside the protocol's section, fails.

**Children without a fixed number (decision 5).** The bus model's child table and RemovalRelations list are
kernel memory grown as the bus driver reports devices (`ndis_bus_ops.alloc/free`, doubling; reused across
starts of the same record); relation copies are sized by the DEVICE_RELATIONS count. The host's device-object
index grew from 8 to 64 entries (IoCreateDevice answers STATUS_INSUFFICIENT_RESOURCES when it or the pool is
full). User space reads any number of devnodes with `ciuki_device_children_page` (abi.h
`struct ciuki_device_children_page`, version 2, the same size-dispatched call 76, no new call number; the
highest call on main and on wt/beta-img53L is 106): a page of four from `first`, `total`, each devnode's
parent (CIUKI_BUS_CHILD_ROOT for the function's bus) and the children it reported itself. Version 1 still
answers the first four. Device Manager reads every page into a list per bus and shows up to CP_CHILD_ROWS (128)
child rows. CiukiOS enumerates one bus level: a child that reports children (`reported`) is shown, but
recursive enumeration (its own devnodes) is not done yet.

**Intel ANS stage (b): the protocol package in its adapter's host, root-enumerated virtual miniports.** Sources:
Microsoft "Specifying Binding Interfaces" ("a protocol with a LowerRange of ndis5 binds to all components that have
an UpperRange of ndis5, such as physical or virtual adapters"; "noupper"), "Installing an Intermediate Driver",
"Notify Objects for Network Components" (copies in `build/codex/r30/msdocs2/`); ReactOS 0.4.15
`drivers/network/ndis/ndis/miniport.c` (NdisInitializeWrapper: one NDIS_M_DRIVER_BLOCK per DriverObject); the
DDK passthru sample's PtBindAdapter, which reads `UpperBindings` from the per-binding key to name the virtual
miniport it initializes. The installation side is in `ndis-driver-pack-install.md`, "Round 30".

* **Which protocol.** `ndp_binds(adapter, protocol)` is NetCfg's rule: an interface of the adapter package's
  `Ndi\Interfaces` UpperRange (comma-separated, case-insensitive) is in the protocol package's LowerRange;
  "noupper"/"nolower" never bind; a bus or protocol record is no lower component. When a host starts for a
  miniport or child package, `ndis_package_protocol_for` reads the store as `ndis_package_find_kind` does
  (enabled, valid, service not deleted, no pending removal, every file hashed, no transaction pending) and
  returns the first NDP_KIND_PROTOCOL package that binds, with the NDP_KIND_VIRTUAL package whose driver image
  has the same hash (Intel's ianswxp.sys serves iANSProtocol and iANSMiniport). One protocol per host: another
  that also binds is logged and not loaded. A bus running alone binds none.
* **Loading.** The protocol's image is planned after every other module of the host (its own export drivers
  before it), read from its package (`module_files.protocol`); a protocol whose image cannot be planned, or has
  the miniport's own name, is not loaded and the adapter starts without it.
* **DriverEntry.** Once the adapter's miniport runs and its netif is published (NetCfg binds a protocol to a
  started adapter), the protocol's DriverEntry runs in the host at PASSIVE_LEVEL with its own DRIVER_OBJECT
  (IopInvalidDeviceRequest dispatch, as the I/O manager) and RegistryPath `Services\<its service>`. While it
  runs, NdisMInitializeWrapper answers a wrapper of its own (`ndis_services.component_wrapper`; the miniport's
  wrapper is untouched) and NdisMRegisterUnloadHandler on it is recorded (not run: the component's image goes
  with the host). Its NdisOpenProtocolConfiguration on `Services\<its service>` reads its own package's
  "service/" values (view 4); its per-binding key (view 3) and its virtual miniport's driver key (view 2: the
  virtual package's "adapter/" values) read their packages' records; writes on each view are tagged per view
  in the host's written-value store. A failure status leaves the adapter running without the protocol (on
  Windows a driver whose DriverEntry fails is not loaded); no answer within 5 s is a hang, contained by
  stopping the host (the attempt record applies). The engine then binds it (round 29).
* **Root-enumerated virtual miniports.** After DriverEntry, each device name the protocol's per-binding key for
  this adapter lists as `UpperBindings` (REG_SZ or REG_MULTI_SZ under "binding/<adapter>" of the protocol
  package's record; NetCfg or the driver's notify object writes it on Windows) is a devnode of the virtual
  package's driver that PnP starts: `ndis_bind_instance_add` and `ndis_bind_instance_started`, so the engine
  runs its MiniportInitialize as soon as the driver asks for it (NdisIMInitializeDeviceInstanceEx), in either
  order. Without an installed virtual package no devnode has a driver and none starts.

Tests: `bus_inf_test.c` (components by ID, refusals, the binding rule; the pack's ANSP2KXP.INF and ANSM2KXP.INF),
`installed_test.c` round 30 (the protocol found for an adapter and not for a bus alone, DriverEntry at its
module's entry with its own service key, UpperBindings MULTI_SZ/SZ started only with the virtual package, failure
kept to the protocol, the 5 s hang stopping the host, a missing image), `miniport_test.c` round 30 component views
(the protocol package's own service key beside the adapter's, the component wrapper and unload handler, a second
unload handler a fault), the H16 program (protocol and virtual packages beside the adapter's, replaced by kind
and component ID). Not done: teams (one host per adapter cannot hold two physical members), the notify object
that writes UpperBindings and creates the virtual adapters (stage (c)), the component's own unload, Device
Manager rows for virtual adapters and the Network control panel's protocol list.

### Round 31: NdisMRegisterDevice

Lead decision 4 of round 31 (2026-11-29 22:15): the stand-alone control device an NDIS miniport or
intermediate driver creates with `NdisMRegisterDevice`, reached from user space through a kernel-mediated
I/O path, call 110 (108 in round 31; renumbered at the final-round merge of 2026-12-19 because main assigned 108 to CIUKI_SYS_BLOCK_JOB and 109 is CIUKI_SYS_ISA_DEVICE), METHOD_BUFFERED first and the other transfer types as
Windows supports them. All four transfer types are implemented.

Sources:

* ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c`: `NdisMRegisterDevice` (IoCreateDevice with
  `sizeof(NDIS_M_DEVICE_BLOCK)`, `FILE_DEVICE_NETWORK`, characteristics 0, not exclusive; then
  IoCreateSymbolicLink; the block records DeviceObject, SymbolicName and the MajorFunction[] array),
  `NdisMDeregisterDevice` (IoDeleteDevice, IoDeleteSymbolicLink), `NdisGenericIrpHandler` (an IRP on a
  `FILE_DEVICE_NETWORK` device goes to the block's `MajorFunction[major]`; a NULL entry completes it with
  STATUS_INVALID_DEVICE_REQUEST); `drivers/network/ndis/include/miniport.h` (`NDIS_M_DEVICE_BLOCK`). Copies in
  `build/codex/r29/reactos/`.
* Microsoft "NdisMRegisterDevice" (windows-driver-docs-ddi `nf-ndis-ndismregisterdevice.md`, copy in
  `build/codex/r30/msdocs/`): DeviceName a full path such as `\Device\DeviceName`, SymbolicName typically
  `\DosDevices\SymbolicName`; NDIS_STATUS_NOT_SUPPORTED "if the caller is not an NDIS miniport driver"; the
  extension "is reserved for use by NDIS"; no Plug and Play or power IRPs reach the device; a driver whose
  control device has an open handle cannot be unloaded. "NdisMDeregisterDevice" (`nf-ndis-ndismderegisterdevice.md`,
  copy in `build/codex/r31/msdocs/`): NDIS_STATUS_SUCCESS once the device and its link are deleted, called
  from Halt or Unload.
* Microsoft "Buffer Descriptions for I/O Control Codes", "IRP_MJ_DEVICE_CONTROL", "IRP_MJ_CREATE",
  "IRP_MJ_CLEANUP", "IRP_MJ_CLOSE", "Defining I/O Control Codes" (windows-driver-docs `kernel/`, copies in
  `build/codex/r31/msdocs/`): METHOD_BUFFERED one SystemBuffer of the larger length; IN_DIRECT/OUT_DIRECT the
  first buffer in SystemBuffer and the second described by `Irp->MdlAddress` with OutputBufferLength;
  METHOD_NEITHER `Type3InputBuffer` and `Irp->UserBuffer`, not mapped or validated; CLEANUP when the last
  handle of a file object closes, CLOSE when the file object goes.
* The I/O manager's side as ReactOS 0.4.15 implements it: `ntoskrnl/io/iomgr/file.c` IopParseDevice (the
  FILE_OBJECT, the IO_SECURITY_CONTEXT, the reference on the device), IopCloseFile/IopDeleteFile,
  `iofunc.c` IopDeviceFsIoControl and IopCompleteRequest's copy of `Information` bytes back to the caller for
  METHOD_BUFFERED unless the status is an error.

Implementation:

* **Registration** (`nt_services.c` `ndis_nt_control_register`): the wrapper's DRIVER_OBJECT (the
  miniport's `m->driver_object`, or the round-30 component's own, `ndis_services.component_driver`, which
  `installed.c` records with `component_entry`) joins the host's drivers; the device is created by the same
  body as IoCreateDevice (`device_create`, now shared) with a 120-byte extension holding the
  `NDIS_M_DEVICE_BLOCK`; DO_DEVICE_HAS_NAME set and DO_DEVICE_INITIALIZING cleared (NdisMRegisterDevice may be
  called outside DriverEntry, as passthru's MiniportInitialize does). The kernel keeps its own copy of the
  28 dispatch entries and dispatches from it. A symbolic name under `\DosDevices\`, `\??\`, `\GLOBAL??\`
  or `\DosDevices\Global\` (printable ASCII, at most 63 bytes) is reachable as `\\.\X`; any other is
  recorded and not reachable (no Win32 path names it). A device name or `\\.\` name already held in the
  host or, through `link_taken`, by another host answers STATUS_OBJECT_NAME_COLLISION; an empty name
  STATUS_OBJECT_NAME_INVALID; at most `NDIS_NT_CONTROLS` (4) control devices per host
  (STATUS_INSUFFICIENT_RESOURCES beyond).
* **NDIS entry** (`ndis_services.c`): `NdisMRegisterDevice` resolves the wrapper handle to its driver (a
  handle that is neither wrapper, or a terminated component wrapper: NDIS_STATUS_NOT_SUPPORTED), calls the
  new `register_device` service op and writes `*pDeviceObject`/`*NdisDeviceHandle` only on success.
  `NdisMDeregisterDevice` goes through `deregister_device` (unknown handle: NDIS_STATUS_FAILURE). Without
  the ops (host tests of earlier rounds) the round 1-30 refusal stays.
* **Deregistration**: the link goes at once (no new open), the device as IoDeleteDevice deletes it: now, or
  at the close of its last open (ReferenceCount), its record with it.
* **Requests** (`nt_services.c` `ndis_nt_control_begin/_end`, `control_device.c`): OPEN builds
  IRP_MJ_CREATE with a new FILE_OBJECT (Type 5, Size 0x70, the device, Read/Write/DeleteAccess from the
  DesiredAccess including the GENERIC_* bits, SharedRead/Write/Delete, FO_SYNCHRONOUS_IO, the Lock and
  Event KEVENTs), an IO_SECURITY_CONTEXT with the DesiredAccess, Options FILE_OPEN with
  FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT, a reference on the device; IOCTL builds
  IRP_MJ_DEVICE_CONTROL by the code's TransferType; CLOSE sends IRP_MJ_CLEANUP then IRP_MJ_CLOSE and
  releases the FILE_OBJECT and the reference whatever the driver answers. RequestorMode is UserMode,
  `Tail.Overlay.OriginalFileObject` the FILE_OBJECT. The host is another address space, so the caller's
  buffers are staged in host pool (Windows maps the caller's pages): the input is copied in; for
  IN_DIRECT/OUT_DIRECT/NEITHER the output buffer's current contents too; on completion METHOD_BUFFERED copies
  `min(Information, OutputBufferLength)` back unless NT_ERROR, OUT_DIRECT and NEITHER the whole output buffer
  (the driver wrote the caller's pages directly), IN_DIRECT nothing. The status returned is the dispatch
  routine's, or the IoStatusBlock's after STATUS_PENDING (NtDeviceIoControlFile on a synchronous file
  object). A request the host pool cannot stage is answered STATUS_INSUFFICIENT_RESOURCES without reaching
  the driver.
* **Containment**: one request per host at a time; each IRP is bounded by `NDIS_CONTROL_CALL_US`, the 2 s
  bound every host IRP has (`NDIS_BUS_CALL_US`): a dispatch routine that does not return
  (`control-device-dispatch-hang`), or an IRP pended and not completed (`control-device-irp-pending`), stops
  the host as a fault with its attempt record; a routine that returns without STATUS_PENDING and without
  completing its IRP is a contained fault (`nt-control-irp-not-completed`). A host that stops takes its
  devices, opens and request with it (host pool); handles naming it then answer EIO/EBADF.
* **Call 108** (`control_syscall.c`, `abi.h` `struct ciuki_ndis_device`, 120 bytes, version 1): administrators
  and SYSTEM only (`sysvc_admin`, as call 106); OPEN by name, IOCTL, CLOSE; handles are process-local
  (another process's handle is EBADF); buffers at most 64 KiB each (E2BIG), staged in network-owned pages;
  one request at a time system-wide (`ndis.control` mutex). A process's handles are closed when it exits
  (`process.c close_resources` → `ndis_device_process_exit`; CLEANUP/CLOSE are sent from the module worker).
  SDK: `ciuki_ndis_device()` in `<ciuki/devices.h>`.

Not done in this round (recorded as gaps): the Win32 path (`CreateFile("\\\\.\\X")`, `DeviceIoControl`,
`CloseHandle` in kernel32 reaching call 110: the facade refuses `\\.\` names today, see the report's
interface), overlapped (asynchronous) DeviceIoControl, IoCancelIrp of a pending IRP at close, and a pended
IOCTL that legitimately waits longer than 2 s (event-notification IOCTLs) is treated as a hang under the
directive's bound.

### Round 31: protocols, written values, virtual instances, unload

Lead decisions of 2026-11-29 22:15 (round 31, decisions 2 and 5, and the follow-on items "teams, the protocol
unload routine"). Sources: Microsoft "Specifying Binding Interfaces" (every protocol whose LowerRange matches an
adapter's UpperRange binds it), "Intermediate Driver Notify Object" (each virtual miniport's name in the
protocol's UpperBindings; the notify object keeps per-instance values), NdisOpenProtocolConfiguration and
NdisMRegisterUnloadHandler (copies in the lane's `build/codex/r30/msdocs/`, `build/codex/r31/msdocs/`); ReactOS
0.4.15 `drivers/network/ndis/ndis/miniport.c` (NdisInitializeWrapper: one NDIS_M_DRIVER_BLOCK per DriverObject;
NdisMRegisterUnloadHandler stores the routine as `DriverObject->DriverUnload`), `ntoskrnl/io/iomgr/driver.c`
(IopUnloadDriver calls DriverUnload with the DRIVER_OBJECT, only for a loaded driver).

**Several protocols per host (decision 2).** `package_kernel.c ndis_package_protocols_for` returns every
installed, enabled, usable NDP_KIND_PROTOCOL package that binds the adapter (`ndp_binds`), in package-name order
(stable across boots), at most `NDIS_BIND_PROTOCOLS` (4, the binding engine's limit; a fifth is logged and not
loaded), each with the NDP_KIND_VIRTUAL package of the same driver image. `ndis_package_protocol_for` (round 30)
returns the first. `installed.c` keeps one `struct installed_component` per protocol: its image is planned as its
own module after the adapter's export drivers (a protocol whose image cannot be planned is not loaded, the others
are), and the DriverEntries run one at a time in that order once the adapter is published (`protocol_step`), each
with its own DRIVER_OBJECT and `Services\<service>` registry path. `ndis_services.h` holds the components
(`component[i]`: protocol, virtual package, wrapper, unload routine, DRIVER_OBJECT, `entered`), and
`component_entry` (1 + the index whose DriverEntry runs) selects the component NdisMInitializeWrapper answers
with a wrapper of its own. A failed DriverEntry leaves that protocol unloaded (its unload routine dropped: no
unload follows a failed DriverEntry) and the adapter and the other protocols running; a DriverEntry that does not
answer within 5 s stops the host, as in round 30. Each protocol's UpperBindings instances start from its own
record (`root_instances(s, c)`). `ndis_installed_components_busy` covers every component.

**Configuration views per component.** A configuration handle now names its key by a path below its view's root
and, for the component views, the component (`configuration[i].component`) and the adapter or instance
(`binding`); its sources and the key its writes are kept under come from one function (`config_view_of`),
generalizing the round-20/30 fixed 8-byte prefixes. NdisOpenProtocolConfiguration on
`Services\<service>` opens view 4 of the component whose protocol has that service; on
`Services\<protocol>\Parameters\Adapters\<adapter>` view 3 of the protocol the path names (round 29's protocol
in the adapter's own package when there are no components); an unknown protocol or adapter fails.

**Virtual instances (Intel ANS stage (c), kernel side).** NdisOpenConfiguration of a virtual miniport resolves
its instance (`\Device\{G}` of its binding-engine instance) and the component it belongs to (the protocol whose
record holds `instance/{G}` keys, else the one with a virtual package). View 2 then reads that protocol's
`instance/{G}` values (the instance's own driver key, which its notify object filled through the REGISTRY
broker's capture) first, then the virtual package's `adapter/` values (the INF defaults); subkeys are enumerated
across both, without duplicates. Writes from the instance go to `#<c>/instance/{G}` even when the notify object
wrote nothing for it: Windows gives each virtual adapter instance its own driver key. A virtual miniport without
components keeps round 30's views (the virtual package's `adapter/`, or the host package's `virtual/`).

**A protocol's written values in its own record (decision 5).** Values written on a component's views are kept as
`#<c>/<view>/<path>` (`binding/<adapter>`, `service/`, `instance/{G}`) and persisted in that protocol package's
own sealed record (`config.ndp` of its SYSTEM-store directory) without the prefix, under their own sequence
(`NDIS_CONFIG_PART_COMPONENT(c)`, `config_component_sequence[c]`), as Windows keeps them under the protocol's
service key; the adapter's record no longer carries them. At the next host start each protocol's record is
restored (before the adapter's) under its component; entries of other views in a protocol record are ignored.
Migration: restoring an adapter record written by round 30 moves its `protsvc/` values (always a separate
protocol's service key) and, when the host has a separate protocol package, its `binding/` values to component
0's record (round 30 loaded one protocol), bumping both sequences so the next stores rewrite both records. An
unreadable protocol record blocks only that protocol's persistence, as round 28 does for the bus package.

**The protocol's unload routine.** The orderly unload (`ndis_native_unload`, round 25) now runs, after the
miniport halted (the halt unbound the protocols, round 30), each component's NdisMRegisterUnloadHandler routine
with its DRIVER_OBJECT, in component order, only for a component whose DriverEntry succeeded and whose routine is
host code, then the miniport's unload handler, then the export drivers' DllUnload; each call is bounded by
`NDIS_UNLOAD_BOUND_US`, and one that does not return stops the host (`component-unload-hang`).

Tests: `tests/host/ndis/miniport_test.c` `round31_services` (two protocols: each service key and per-binding key
by the path's protocol, writes under their component, an unknown protocol or adapter refused, a virtual instance's
own key before its package's defaults, its subkey, writes to its own key); round 30's component-view and
NdisMRegisterDevice cases moved to `component[0]`; `tests/host/ndis/native_test.c` `config_component_part`
(records per protocol, restore after a reboot, stray views ignored, the round-30 migration with and without a
separate protocol) and the component unload in `unload_sequence`; `tests/host/ndis/installed_test.c`
`round31_protocols` (two components in order, DriverEntries one at a time, a failed one kept apart, busy while
entered, each protocol's record restored and stored on its own sequence, an unreadable one blocked alone) and
round 30's case on the component array.

Not done: teams across adapters (one IM instance over two physical NICs in one host, lead decision 1) and a bus
child's own children; the protocols' NDIS ProtocolUnload handler (NDIS 4/5 characteristics) is not called (the
driver's DriverUnload is); a protocol installed while its adapter runs binds at the adapter's next start.

### Round 31: the Win32 path of call 110

`sdk/win32/kernel32/ndisdev.c` serves an NDIS control device to Win32 programs as Windows' I/O manager does
(Microsoft "NdisMRegisterDevice", "Introduction to I/O Control Codes", "Buffer Descriptions for I/O Control
Codes"; Wine 10.0 kernelbase DeviceIoControl). `CreateFileA/W` on `\\.\X` (one name; not a drive, DOS device,
PhysicalDriveN, PIPE\ or MAILSLOT\) tries call 110 OPEN first; a name no NDIS driver registered (ENOENT) falls
through to the existing path. The handle is a kernel32-private value 3 modulo 4 (0x7FFFE003 + 4n, n < 64, never a
kernel object or native standard handle) mapped to the kernel's process-bound handle. `DeviceIoControl` → IOCTL:
the bytes written, an NT_ERROR status as RtlNtStatusToDosError's error (STATUS_BUFFER_OVERFLOW: FALSE with
ERROR_MORE_DATA and the partial data); with an OVERLAPPED the result is stored in it and its event set (the
request completed synchronously; ERROR_IO_PENDING is never returned). `CloseHandle` → CLOSE (the handle goes
whatever the driver answers). Test: `tests/host/ndis/ndisdev_test.c` (`test_ndisdev.py`, -m32 host model).

### Round 32: pended control IRPs, cancellation, overlapped I/O

**Sources** (copies in `build/codex/r32/a/`): ReactOS 0.4.15 `ntoskrnl/io/iomgr/irp.c` (IoCancelIrp,
IoCancelThreadIo: 3000 waits of 100 ms, then IopDisassociateThreadIrp, which logs IO_DRIVER_CANCEL_TIMEOUT for the
device that owns the IRP), `file.c` (IopCloseFile: a synchronous file object's lock, then IRP_MJ_CLEANUP; IopDeleteFile:
IRP_MJ_CLOSE when the last reference goes; NtCancelIoFile: IoCancelIrp of the calling thread's IRPs on the file object at
APC_LEVEL, then a wait in 10 ms steps until they completed), `iofunc.c` (IopDeviceFsIoControl: a synchronous file object's
requests take its lock; NtDeviceIoControlFile clears the caller's event; IopPerformSynchronousRequest waits without a time
bound), `ps/kill.c`; Microsoft "IRP_MJ_CLEANUP", "DispatchCleanup Routines", "Canceling IRPs" ("If a canceled IRP is not
completed within 5 minutes, the I/O manager considers the IRP timed out. Such IRPs are disassociated from the thread, and an
error is logged for the device that currently owns the IRP"; "The system cancels unprocessed IRPs if the thread that
initiated the I/O request exits"), "Implementing a Cancel Routine" ("A Cancel routine cannot be holding the system cancel
spin lock when it returns control"), CancelIo, CancelIoEx, CancelSynchronousIo, GetOverlappedResult, DeviceIoControl,
"Synchronous and Asynchronous I/O", "Canceling Pending I/O Operations".

**Behaviour.**

* *No bound on a pended IRP.* A dispatch routine (and a cancel routine) must still return within
  `NDIS_CONTROL_CALL_US` = 2 s: one that does not is a hang and stops the host as a fault with its attempt record
  (`control-device-dispatch-hang`, `control-device-cancel-hang`). An IRP the routine pended (STATUS_PENDING) is waited for
  without a time bound; round 31's `control-device-irp-pending` stop is gone.
* *Several requests per host.* `struct ndis_nt_services` holds `NDIS_NT_CONTROL_CALLS` = 16 requests in flight per host
  (pended ones included); beyond that a request is answered STATUS_INSUFFICIENT_RESOURCES without reaching the driver, as a
  failed IRP allocation. The table's mutex is released whenever a caller waits (for a dispatch routine's return, a pended
  IRP, a file object's lock), so another thread's request, close or cancel proceeds; an IRP's completion
  (`nt_services.c irp_finish`) and a host's stop wake the waiters (`ndis_nt_control_completed`, a kwait; a one-second
  re-check covers a lost wake).
* *The file object.* A handle opened without FILE_FLAG_OVERLAPPED is a synchronous file object (FO_SYNCHRONOUS_IO,
  FILE_SYNCHRONOUS_IO_NONALERT): its requests run one at a time (the file object's lock, as IopLockFileObject) and the
  caller waits for each. With FILE_FLAG_OVERLAPPED (call 110 OPEN flag `CIUKI_NDIS_DEVICE_OVERLAPPED`) the FILE_OBJECT has
  no FO_SYNCHRONOUS_IO, a request the driver pended returns STATUS_PENDING with a request number, and its result is
  collected with WAIT (below).
* *Close.* CloseHandle ends the handle at once; on a synchronous file object it first waits for the lock (as IopCloseFile:
  a CloseHandle racing a synchronous request waits for it, the reason CancelSynchronousIo exists), then sends
  IRP_MJ_CLEANUP and waits for it. The I/O manager itself cancels nothing at close: the driver's DispatchCleanup completes
  the file object's queued IRPs (Microsoft "IRP_MJ_CLEANUP": "the driver must cancel and complete only the currently queued
  IRPs that are associated with the file object handle that is being released"). IRP_MJ_CLOSE goes when the file object's
  last IRP has completed (every IRP holds a reference; IopDeleteFile): at once when none is outstanding, otherwise from the
  background pass when the last completes. A completed overlapped request whose result waits for WAIT holds no reference.
* *IoCancelIrp from the I/O manager* (`nt_services.c ndis_nt_control_cancel`): Irp->Cancel set and CancelRoutine exchanged
  with NULL; without a routine the IRP stays with its driver (IoCancelIrp's FALSE); with one, CancelIrql = APC_LEVEL (the
  IRQL NtCancelIoFile and IoCancelThreadIo raise to before acquiring the cancel spin lock) and the routine is queued in the
  host with (DeviceObject of the current location, Irp). The NT runtime's new start hook (`ndis_nt_call_raised`,
  applied in `ndis_nt_dpc_started` when the host takes the call) starts it holding the cancel spin lock at DISPATCH_LEVEL
  with APC_LEVEL on the IRQL stack, so the routine's `IoReleaseCancelSpinLock(Irp->CancelIrql)` restores APC_LEVEL; a
  routine that returns holding the lock leaves the IRQL stack unbalanced and the host stops (contained). One I/O-manager
  cancel per host runs at a time; while the host is inside a cancel section the cancel is retried (100 ms).
* *User cancellation.* CancelIo (CANCEL with `CIUKI_NDIS_DEVICE_CANCEL_THREAD`): the calling thread's requests on the
  handle, and the call returns once they completed (NtCancelIoFile); it always succeeds. CancelIoEx (CANCEL with the
  request, or request 0 for every request of the process on the handle, synchronous ones of other threads included):
  returns at once; STATUS_NOT_FOUND (ERROR_NOT_FOUND) when nothing was cancelable. CANCEL_SYNC (CancelSynchronousIo's
  kernel half): the synchronous request a thread of the caller's process waits for; STATUS_NOT_FOUND when none. A request
  still in its dispatch routine is cancelled as soon as the routine returns.
* *Thread and process exit (IoCancelThreadIo).* A thread waiting in call 110 whose process stops (or which exits) leaves
  at once (EINTR); its request is abandoned (its result discarded) and cancelled. When a thread exits
  (`process.c proc_task_exiting` hook) its other requests are cancelled; their results stay collectable. When a process
  exits its requests are cancelled and abandoned and its handles orphaned. A cancelled IRP not completed 5 minutes
  (`NDIS_CONTROL_CANCEL_US`) after its thread's exit is disassociated: logged for the driver
  (`[ndis] <owner>: control-device-cancel-timeout: ...`, IO_DRIVER_CANCEL_TIMEOUT), the file object's lock released, the
  host kept running. An exited process's file objects get IRP_MJ_CLEANUP once their IRPs completed or were disassociated
  (IoCancelThreadIo precedes the handle table's rundown), and IRP_MJ_CLOSE when no IRP holds them. ReactOS disassociates one
  IRP after the 5 minutes and then waits again for 2^32 more steps; CiukiOS disassociates each IRP at its own deadline,
  as Microsoft's text describes.
* *The background pass* (`ndis_control_service`, kernel task `ndis-ctldev`): cancels owed (exits, retries), the 5-minute
  deadlines, results of abandoned requests discarded, CLEANUP/CLOSE of closed and orphaned file objects (as background
  requests that may themselves pend), records of stopped hosts released. It runs on every kick (an IRP completion, an exit,
  a close) and at the next deadline; idle otherwise.
* *Host stop / Disable.* Every waiter is woken and fails with EIO; the host's requests, opens and file objects go with
  its pool.

**Call 108, version 2** (abi.h; 136 bytes; version 1 records of 120 bytes are still served, synchronously): new fields
`flags`, `request`, `thread`, `reserved`; new operations WAIT (4), CANCEL (5), CANCEL_SYNC (6); flags
`CIUKI_NDIS_DEVICE_OVERLAPPED` (OPEN) and `CIUKI_NDIS_DEVICE_CANCEL_THREAD` (CANCEL). WAIT blocks until the request
completes, then writes the output to the buffer its IOCTL named (address and length recorded at the IOCTL; the caller's
own `output` fields are ignored), returning status, information and output_written; ENOENT for no such request of the
caller, EBUSY when another thread already waits for it. EINTR: the calling thread is being torn down. No new syscall
number (107 stays reserved for fx-cardbus; 108 extended).

**Win32** (`sdk/win32/kernel32/ndisdev.c`): CreateFile passes FILE_FLAG_OVERLAPPED to OPEN. DeviceIoControl sets
OVERLAPPED.Internal to STATUS_PENDING and clears hEvent first (kernelbase, NtDeviceIoControlFile); on an overlapped handle a
pended request returns FALSE/ERROR_IO_PENDING and a worker thread blocked in WAIT stores Internal = the NTSTATUS,
InternalHigh = Information and sets hEvent (the pattern npipe.c and comm.c use for their overlapped I/O); without an
OVERLAPPED, or when no thread can be created, the call waits in place. lpBytesReturned and InternalHigh are
IoStatus.Information (round 31 reported the bytes copied back, which differs for METHOD_*_DIRECT). CancelIo and CancelIoEx
(npipe.c) reach `k32_ndisdev_cancel`; GetOverlappedResult maps an NTSTATUS in Internal with RtlNtStatusToDosError
(`k32_ndisdev_status_error`, e.g. STATUS_CANCELLED -> ERROR_OPERATION_ABORTED), kernel32's own 0xc007xxxx encoding as
before. CancelSynchronousIo is not exported: CiukiOS's kernel32 cannot map another thread's handle to its id (GetThreadId
answers only the current-thread pseudo handle); call 110's CANCEL_SYNC is ready for it.

**Tests.** `tests/host/ndis/r32_control_device.inc` (in the `test_miniport` model; "another thread" is the wait hook running
one scripted request while the caller waits, the table released as the kernel's mutex is): a synchronous request pended
10 s of model time without a stop; another handle's IOCTL and close while one waits; a second request on the same
synchronous handle waiting for the lock (never dispatched); CancelSynchronousIo (cancel routine at DISPATCH_LEVEL, lock
held, CancelIrql APC_LEVEL, released to APC_LEVEL); overlapped STATUS_PENDING and WAIT with the output; CancelIoEx with a
request and with none (NOT_FOUND); CancelIo of the calling thread only, returning after completion; close with a pended
IRP (CLEANUP completes it, CLOSE after); a driver ignoring cancel and CLEANUP (close returns, CLOSE only after the late
completion, no stop); thread exit cancelling with the result still collectable; all 16 call slots in use; host stop with a
pended request; process exit (cancel routines, then CLEANUP and CLOSE); the 5-minute disassociation (logged, CLEANUP then,
CLOSE at the late completion); hung dispatch and cancel routines and a cancel routine keeping the lock (host stopped).
`r31_control_device.inc`: the round-31 "IRP never completed stops the host" case became "pended past 2 s is waited for".
`tests/host/ndis/ndisdev_test.c`: the overlapped Win32 path (ERROR_IO_PENDING, event reset/set, the worker's WAIT,
CancelIoEx by OVERLAPPED, CancelIo/CancelIoEx(h, NULL), a refused WAIT, no OVERLAPPED, no worker thread, the NTSTATUS
mapping).

**Gaps.** CancelSynchronousIo in kernel32 (thread handle to id); a thread killed individually while blocked in call 110 is
noticed through `exiting` at the next one-second re-check (CiukiOS has no per-thread wake for it); the kernel-initiated
cancel relies, as the NT DPC queue does, on the host not taking a call between its enqueue and the next kernel step.

### Round 32: ProtocolUnload and hot binding

#### Sources

* Microsoft, NDIS 5.1, "Registering the ProtocolXxx Functions of a Connectionless Protocol Driver"
  (https://msdn.microsoft.com/en-us/library/windows/hardware/ff563324(v=vs.85)): "UnloadHandler: This is an optional
  function. NDIS calls ProtocolUnload in response to a user request to uninstall a protocol driver. NDIS calls
  ProtocolUnload after calling ProtocolUnbindAdapter once for each bound adapter."
* Microsoft, "Porting Protocol Driver Unload Operations to NDIS 6.0"
  (https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/porting-protocol-driver-unload-operations-to-ndis-6-0)
  and "ProtocolUninstall" (Windows Embedded Compact 2013,
  https://learn.microsoft.com/en-us/previous-versions/windows/embedded/gg159478(v=winembedded.80)): the NDIS 6 successor
  keeps the order (ProtocolUnbindAdapterEx once per binding, then ProtocolUninstall) and adds that it runs "before the
  system actually unloads the driver", i.e. before the DriverUnload the driver stored in its DRIVER_OBJECT (an IM
  driver's MiniportDriverUnload).
* Microsoft, NT 4.0 DDK NdisRegisterProtocol (mirror https://techshelps.github.io/MSDN/NTDDK/native/ddk/nr/src/103ndisx_185.htm)
  and Windows Embedded CE 6.0 NDIS_PROTOCOL_CHARACTERISTICS
  (https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ee482046(v=winembedded.60)): "UnloadHandler: Set
  to NULL by Windows NT protocol drivers" (NT 4.0 did not call it). The pack's protocol drivers are NDIS 4.0/5.x and
  follow the 5.1 page; both are recorded.
* Microsoft, NdisRegisterProtocol (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisregisterprotocol):
  "After a successful call to NdisRegisterProtocol, the DriverEntry function of a PnP-aware ... protocol returns control
  because such a driver's ProtocolBindAdapter function will be called subsequently one or more times to set up bindings
  to underlying NIC(s)." (The page's UnloadHandler row names "ProtocolUnbind", a typo for ProtocolUnload.)
* ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c` NdisMRegisterUnloadHandler stores the routine as
  `DriverObject->DriverUnload` (lines 3151-3165 of the copy in `build/codex/r29/reactos/`); its `protocol.c` never calls
  UnloadHandler (ReactOS does not implement ProtocolUnload). ReactOS `ntoskrnl/io/iomgr/driver.c` IopUnloadDriver
  (DriverUnload, then MmUnloadSystemImage) and `ntoskrnl/mm/ARM3/sysldr.c` MmLoadSystemImage / MiDereferenceImports
  (cited since rounds 24-25) give the image side.
* Copies of the Microsoft pages: `build/codex/r32/b/`.

#### ProtocolUnload (lead decision 4)

The binding engine records which driver registered each protocol (`struct ndis_bind_protocol.owner`: 0 the host's own
image, 1+c component c) and the layered miniport (`im.owner`), from the DriverEntry running at registration
(`ndis_services.c`: `component_entry` when NdisRegisterProtocol / NdisIMRegisterLayeredMiniport returns). When a driver
of the host unloads (`native_ndis.c` UNLOAD_COMPONENTS, the components in order, then the host's own image):

1. its bindings must be gone (`ndis_bind_owner_quiet`; the halt queued their ProtocolUnbindAdapter; a binding still
   going after NDIS_BIND_PENDING_US + NDIS_BIND_CALL_US stops the host as `component-unbind-hang`);
2. the UnloadHandler of each of its protocols still registered (NDIS 4.0+ characteristics, 76 bytes or more; an NDIS
   3.0 protocol has none; a protocol that deregistered itself gets none), no arguments, PASSIVE_LEVEL, bounded by
   NDIS_UNLOAD_BOUND_US (`protocol-unload-hang`);
3. its DriverUnload with its DRIVER_OBJECT: the NdisMRegisterUnloadHandler routine (ReactOS stores it as
   `DriverObject->DriverUnload`), else the DriverUnload the driver stored at DRIVER_OBJECT+0x34 itself (NDIS protocol
   drivers set it in DriverEntry; round 31 called only the NdisM routine); the host's own image last, the miniport's
   handler after its own protocols' ProtocolUnload;
4. the DllUnload walk and the bus removal as in rounds 25-26.

#### Hot binding (round-32 lead decision; remaining item 3 of round 31)

A protocol or intermediate driver package installed, enabled, disabled, updated or removed while its adapter's host
runs takes effect at once (Windows 2000/XP NetCfg behaviour, which NDIS 5 drivers expect; Windows 98 asked for a restart):

* **Trigger.** Every SYSTEM-store transaction ends in the kmod rescan (`ndis_installed_schedule`); it now marks every
  installed host (`components_dirty`). The installed worker compares the components running in a host with the
  protocols its adapter's installed packages bind now (`ndis_package_protocols_for`, enabled packages only), by package
  name and seal (the virtual package too): a component whose package is gone, disabled or replaced is removed first,
  then each new one is loaded, one at a time (each DriverEntry before the next load). A load that fails is kept as a
  failed component and not retried until its package changes.
* **Load into the running host** (`native.c ndis_native_modules_load`, `installed.c component_load`): the protocol's
  image and the export drivers it imports that the host lacks (`ndis_module_plan`), while the host task is blocked
  between calls; each into a free module slot (an emptied one first, else the next, at most NDIS_HOST_MODULES-1) at its
  slot's execution base, imports bound against the host's module set and export table, its own flag table and sealed
  code, the unload graph grown (`ndis_unload_walk_grow`; the driver's root index moves up); pages from the host's
  reservation rest, at most the F6 network budget left now. A failed image rolls back every image of that call. The new
  export drivers' DllInitialize runs as at start; a failure status undoes that load (MmLoadSystemImage unloads an export
  driver whose DllInitialize fails) without stopping the host; no answer in 2 s is a hang. The prepared host's driver
  image now always carries the module set (empty without export drivers), so later images are found by address
  (`ndis_host_image_at`, flag sites) and as executable code. Then the component's record is restored, its DriverEntry
  runs through `protocol_step`, NdisRegisterProtocol binds every running adapter at once (binding.c bind_pass), and an
  IM driver's UpperBindings virtual miniports start (root_instances).
* **Removal from the running host** (`native_ndis.c ndis_native_component_remove`, polled by the installed worker in
  every live state; an adapter stop's unload waits for it): ProtocolUnbindAdapter for each of the component's bindings
  and its virtual miniports halted as NdisIMDeInitializeDeviceInstance does (`ndis_bind_owner_release`; no new bind is
  queued for it meanwhile, not even on an arriving adapter), bounded as above (`component-unbind-hang`); ProtocolUnload
  of each protocol it still has registered; its DriverUnload; registrations it left are dropped with a log line
  (`ndis_bind_owner_drop`); the DllUnload walk from its image (`ndis_unload_walk_from`: MiDereferenceImports of that image
  alone); then its image and the export drivers that walk unloaded leave the address space between two host calls
  (`ndis_native_module_unload`: pages revoked and freed, pins released, reservation returned, slot emptied). Each routine
  is bounded by NDIS_UNLOAD_BOUND_US. A component whose DriverEntry failed only has its imports released and its image
  unloaded. Its written values are persisted (the store refuses them when the package is gone) and cleared from the
  host (`ndis_native_config_part_clear`), its slot freed. The Device Manager control path and service stops answer busy
  while a removal runs (`control_busy`).
* **New adapter arrival.** `ndis_bind_adapter_running` already queued ProtocolBindAdapter for every registered protocol
  configured for the new adapter (round 29); it now skips a protocol whose driver is leaving.
* **SYSTEM store.** `ndis_installed_components_busy` (pack_busy for component packages) now answers busy only during a
  transition (image loading, DriverEntry running, removal running): installing a second protocol while another runs,
  and updating or removing a running one, no longer require disabling the adapter first.

#### Gaps

* A component that leaves control devices (NdisMRegisterDevice) or armed timers/DPCs behind after its DriverUnload:
  Windows keeps the image while device objects remain (IopUnloadDriver) and bugchecks on armed timers
  (DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS); here the image is unmapped and a later call into it faults
  and stops the host (contained). Keeping the image until its control devices close needs a per-driver device count
  from the NT services (agent A's area).
* One layered miniport per host (round 29 limit): a second IM driver hot-loaded into a host that has one fails its
  NdisIMRegisterLayeredMiniport.
* Removal follows the transaction (the files are already replaced when the driver unloads; the image is resident, so
  nothing is read from them); Windows' NetCfg unloads before deleting files.

### Round 32: teams (several physical adapters in one host)

#### Sources

* Microsoft, "NDIS Intermediate Drivers" (MicrosoftDocs/windows-driver-docs, `network/ndis-intermediate-drivers.md`,
  copy in `build/codex/r32/e/msdocs/`): an intermediate driver can "balance packet transmission across more than one
  NIC. A load balancing driver exposes one virtual adapter to overlying transport protocols and distributes send
  packets across more than one NIC" (Intel ANS teaming).
* Microsoft, "Initializing a Miniport Adapter" (`network/initializing-a-miniport-adapter.md`, same folder): for each
  networking device the PnP manager starts, NDIS calls the (already loaded) miniport driver's MiniportInitialize;
  until it returns NDIS submits no request for that adapter.
* ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c` (copy in `build/codex/r29/reactos/`): `NdisIAddDevice`
  (line 2420: one device object and LOGICAL_ADAPTER per PDO the driver receives), `NdisIPnPStartDevice` (line 1885;
  MiniportInitialize through the driver's single `MiniportCharacteristics.InitializeHandler` with that adapter's
  handle, lines 2093-2097; the adapter joins its driver's `DeviceList`, line 2193).
* Intel ANS INFs in the owner's pack (ANSP2KXP.INF / ANSM2KXP.INF, read only): the protocol binds the physical
  adapters, its virtual miniports sit above; the notify object writes each physical adapter's
  `Services\iANSProtocol\Parameters\Adapters\{GUID}\UpperBindings` (round 30/31 per-binding view `binding/{GUID}`).

#### Formation (installed.c)

A team is the set of functions whose installed miniport package is the same record (package name and seal: one
driver image, NdisMRegisterMiniport once) and whose protocol package's `binding/{GUID}` key (the function's
`\Device\{GUID}`, `ndis_native_adapter_name`) names the same virtual miniport first in `UpperBindings`, with the
protocol's virtual-miniport package installed (`team_name`). `ndis_installed_start` now creates the records of every
new function first, forms the teams (`teams_form`), then starts the leaders and the stand-alone functions: the first
eligible function in PCI order leads and runs the host; each member's record points to it. A function whose previous
boot's attempt is open does not join (it is skipped on its own, as Windows skips a device that hung). At most
`NDIS_TEAM_MEMBERS` (4) adapters per host: the bound of what one host describes (six I/O port ranges,
`NDIS_HOST_MAPS` memory views, the engine's adapters beside the virtual miniports). Functions are grouped only when
they are found in one pass: a team configured while its adapters already run forms at their next start.

#### The host (native.c, native_ndis.c)

* The leader's `start()` claims every member's BARs (ports join the host's ranges, memory BARs its grants) and, for a
  member on another interrupt line, that line; `ndis_native_member_join` records each member (PCI function, its
  resource description, its line's claim; INTx masked, decode without bus mastering) before `ndis_native_bind`, which
  validates the members' claims (owner, line, generation) and ranges as it validates the first adapter's.
* The host's hardware duties cover the group as one isolation unit: the delivery mask and cause (a member's INTx is
  unmasked only once its MiniportISR is connected), the stop fence (`ndis_pci_disable` of every member function) and
  the quarantine of every claim.
* Interrupts: one NDIS MiniportISR entry per adapter on the host's chain (told apart by MiniportAdapterContext;
  `NDIS_NATIVE_ISRS` raised to 8). A member's NdisMRegisterInterrupt connects its entry
  (`ndis_native_member_irq`); a member on a line of its own joins that line's kernel chain with the host's handler.
  Its interrupt is part of the host's one delivery (its pending accounting carries its own claim and is resolved
  with it at the end of the walk).
* Each member is its own NDIS_MINIPORT_BLOCK (`upper.c` member k): its MiniportInitialize runs through the driver's
  registered characteristics (`ndis_mp_adapter`) once the first adapter runs, one adapter at a time, as the PnP manager
  starts devices. The driver's INIT sections stay until the last adapter's MiniportInitialize returned (round 6 lead
  decision extended to the group).
* The NdisM calls that name an adapter (by MiniportAdapterHandle or the interrupt object it registered) reach that
  adapter's block; the hardware operations they make (PCI configuration, I/O port and memory ranges, resource lists,
  NdisMGetDeviceProperty's device objects and CM_RESOURCE_LISTs, bus mastering) act on its own function
  (`ndis_services_adapter`, valid for the duration of one call). A member cannot register the first adapter's ranges
  nor the reverse.
* Each running member is published to the binding engine as its own adapter under its own `\Device\{GUID}`; the
  protocols (the teaming IM driver) bind it; the netif stays with the first adapter or follows the first running
  virtual miniport, as before.

#### Lifecycle and containment

* A member's failed MiniportInitialize is that adapter's problem (Device Manager: `team_member_initialize_failed`,
  problem state); the group keeps running; Enable retries it. A hang or a crash of any adapter stops the group's host
  (the isolation unit), and the attempt record of every member function, opened with the group's start, stays open:
  the next boot skips each of them.
* Disable of a member (Device Manager, `ndis_installed_control` on its function): its protocols are unbound
  (ProtocolUnbindAdapter), MiniportHalt runs, the engine adapter goes; the other adapters and the virtual miniport keep
  running. Enable runs MiniportInitialize again on a new block. A member's NdisMRemoveMiniport halts that adapter alone.
* The host's stop (service stop, netif stop, unload): the members halt first; the driver unloads after its last
  adapter. A member's service stop or package update is the group's (one driver, one service).
* Device Manager: a member's row reports its own adapter's state from the group host (`team_member_waiting`,
  `_starting`, `_running`, `_initialize_failed`, `disabled`, or the group host's fault).

#### Gaps

* DMA map registers are one set per host (`nt_runtime.c` `ndis_nt_dma_reserve`): a second adapter's
  NdisMAllocateMapRegisters / NdisMInitializeScatterGatherDma gets NDIS_STATUS_RESOURCES and that member fails its
  start (contained). Shared-memory drivers are unaffected. Per-adapter DMA adapter objects need an `nt_runtime` change.
* A member reads the package's adapter values and writes to the group host's written-value store (one store per
  host); Windows gives each adapter its own driver key (`Class\{4D36E972-...}\NNNN`).
* NT-level services that assume one device stack (the PCI PDO's IRP_MN_READ_CONFIG, IoGetDeviceProperty on the
  host's PDO) answer for the first adapter.
* Members of different miniport drivers (an Intel ANS team mixing e100 and e1000) are not grouped: each keeps its
  own host (two driver images in one host is a separate item).
* A team configured while its adapters run takes effect at their next start (no regrouping of running hosts).

### Round 32: images held by their device objects, key objects, system DMA

#### Sources

* ReactOS 0.4.15 `ntoskrnl/io/iomgr/device.c` (IoCreateDevice references the DRIVER_OBJECT; IopDeleteDevice
  dereferences it; IopUnloadDevice calls DriverUnload once the last device of a driver whose unload was deferred
  goes), `driver.c` (IopUnloadDriver: while one of the driver's devices is referenced or has a device attached it is
  "not safe to unload": DOE_UNLOAD_PENDING, DriverUnload not called; IopDeleteDriver calls MmUnloadSystemImage at the
  driver object's last reference), `mm/ARM3/sysldr.c` (MmUnloadSystemImage -> MiDereferenceImports),
  `ob/obref.c` (ObReferenceObjectByHandle: STATUS_OBJECT_TYPE_MISMATCH for another type),
  `include/internal/cm.h` (CM_KEY_BODY, CM_KEY_BODY_TYPE 'ky02'), `drivers/network/ndis/ndis/io.c`
  (NdisMRegisterDmaChannel, NdisMSetupDmaTransfer, NdisMCompleteDmaTransfer, NdisMReadDmaCounter,
  NdisMDeregisterDmaChannel), `drivers/network/ndis/ndis/40stubs.c` (NdisIMSwitchToMiniport, NdisIMRevertBack,
  NdisIMQueueMiniportCallback: unimplemented there), `hal/halx86/generic/dma.c` (HalpDmaInitializeEisaAdapter,
  IoMapTransfer, HalReadDmaCounter, IoFlushAdapterBuffers) and `hal/halx86/include/haldma.h` (DMA_MODE).
* Microsoft "Bug Check 0xC7 TIMER_OR_DPC_INVALID" and "Bug Check 0xCE
  DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS" (MicrosoftDocs/windows-driver-docs, debugger);
  windows-driver-docs-ddi `ndis` NdisMRegisterDmaChannel, NdisMSetupDmaTransfer, NdisMCompleteDmaTransfer,
  NdisMReadDmaCounter, NdisMDeregisterDmaChannel; the Windows NT 4.0 DDK reference pages (NDIS 4.0)
  NdisIMSwitchToMiniport, NdisIMRevertBack, NdisIMQueueMiniportCallback (techshelps mirror of the NT DDK,
  `103ndisx_71/73/74`).
* Intel 8237A datasheet and the IBM PC AT Technical Reference (controller ports, page registers, the 16-bit
  controller's A16-A1 addressing).
* Copies: `build/codex/r32/g/`.

#### A driver image held by its device objects (agent B's decision 2)

As Windows: every device object references its DRIVER_OBJECT and the image unloads at the driver object's last
reference. A component leaving a running host (round 32 hot binding, `native_ndis.c`
`ndis_native_component_remove`):

* DriverUnload is deferred while one of the driver's device objects is referenced (an open control-device handle,
  an `ObReferenceObject`) or has a device attached (`ndis_nt_driver_devices(..., busy)`), as IopUnloadDriver
  defers it; the host calls it once none is (IopUnloadDevice's automatic unload).
* When device objects of the driver remain after its unload, the component's slot is freed but its image stays
  (`struct ndis_native` `held[]`: the module slot, the driver object, a DriverUnload owed); the log says how many
  device objects hold it.
* When the last device object goes (IoDeleteDevice, or the last reference of a deletion-pending one), the image is
  released as MmUnloadSystemImage releases it: the DllUnload walk from it (MiDereferenceImports), then its pages
  and those of the export drivers the walk unloaded, between two host calls; the DRIVER_OBJECT leaves the host's
  drivers (`ndis_nt_driver_forget`, IopDeleteDriver). Each routine is bounded by `NDIS_UNLOAD_BOUND_US`.
* Before any image leaves (the hot path and the held path), Windows' unload-time check: an armed timer whose object
  or DPC lies in the image, a queued or running DPC whose object or routine lies there (0xC7 TIMER_OR_DPC_INVALID),
  a queued work item, miniport callback, callback registration or PnP notification whose routine lies there (0xCE
  DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS). Windows bug-checks; here the host stops as
  `driver-unloaded-pending-operations` with its attempt record (`nt_runtime.c ndis_nt_pending_in`,
  `nt_services.c ndis_nt_pending_operations`).
* The release is driven from `ndis_native_poll`; a component removal and the driver's own unload wait for a
  release in progress, and a component load (`ndis_native_modules_load`) first drives it to its end (bounded),
  so the unload graph is never walked by two machines at once.

#### Key objects for ObReferenceObjectByHandle (carried item)

A handle from ZwOpenKey/ZwCreateKey names a key object: CM_KEY_BODY (24 bytes, x86 free build: Type
`CM_KEY_BODY_TYPE` 'ky02', KeyControlBlock NULL (not modelled), NotifyBlock NULL, ProcessID 4 (System),
KeyBodyList an empty list), made at the first ObReferenceObjectByHandle, one reference per call, the handle's
granted access in HandleInformation. ObfReferenceObject/ObfDereferenceObject count it; ZwClose drops the handle,
and the body is freed at its last reference (at once if none). CmKeyObjectType is not exported: no NDIS driver of
the owner's pack imports it (round 32 census: only the Novatel `nw01ndis.sys`, `NWU530.sys`, `NWVNdis.sys` import
ObReferenceObjectByHandle, on file handles); any non-NULL ObjectType on a key handle is therefore another type,
STATUS_OBJECT_TYPE_MISMATCH, as ReactOS answers.

#### System DMA (carried item: smcirda.sys)

`src/kernel/ndis/sysdma.c/.h` (freestanding), `sysdma_kernel.c` (kernel), the NDIS services in
`ndis_services.c`, eight exports appended to `ndis_exports.def`:

* NdisMRegisterDmaChannel: the channel from NDIS_DMA_DESCRIPTION (the DmaChannel argument is ignored, as Microsoft
  documents and ReactOS does); HalpDmaInitializeEisaAdapter's rule for a subordinate device (8-bit channels 0-3,
  16-bit channels 5-7, channel 4 cascades, an MCA DmaPort refused): otherwise NDIS_STATUS_RESOURCES (no adapter).
  The channel is claimed in the resource registry for the host (RES_DMA); a channel another owner holds is
  NDIS_STATUS_RESOURCE_CONFLICT with an error-log entry EVENT_NDIS_RESOURCE_CONFLICT (0xC000138C), as Microsoft
  documents. A map buffer is allocated from the ISA DMA zone below 16 MiB, aligned to its size (the NIC's
  MaximumLength rounded up to a power of two, at most the channel's 64 KiB / 128 KiB block, so no transfer crosses
  it), pinned for the device. The handle is a host-owned pool block ('NDma'). Two channels per host.
* NdisSetupDmaTransfer: NDIS_STATUS_RESOURCES when the channel is busy, the length is 0, larger than the map
  buffer, odd on a word channel, or the range is outside the NDIS_BUFFER; outbound data is copied into the map
  buffer, then the controller is programmed: mask, clear byte pointer, mode (single or demand request,
  auto-initialize, memory read for WriteToDevice else memory write, the channel), address (A15-A0, or A16-A1 for
  16-bit channels), page (A23-A16, or A23-A17), count less one (bytes or words), unmask. Unlike ReactOS's
  IoMapTransfer, the 16-bit address is the AT form (ReactOS writes `(phys & 0xffff) >> 1` and the full page,
  which drops A16).
* NdisCompleteDmaTransfer: the channel masked; inbound data copied from the map buffer into the NDIS_BUFFER;
  NDIS_STATUS_RESOURCES ("released, possibly incoherent") when no transfer or another buffer, offset, length or
  direction is named.
* NdisMReadDmaCounter: HalReadDmaCounter (count read until stable, +1, modulo 64 Ki, words doubled).
* NdisMDeregisterDmaChannel: masked, the claim quiesced (masked channel as the idle proof) and released, the map
  buffer freed.
* A host stop masks every channel in the fence (the DMA idle proof) and quarantines the claims, keeping the map
  buffers pinned, as the host's IRQ and BAR claims are quarantined.
* The host never receives the controllers' ports; only its own channel is programmed, by the kernel.

NdisIMSwitchToMiniport / NdisIMRevertBack / NdisIMQueueMiniportCallback (NDIS 4.0, also imported by smcirda.sys):
the switch raises the caller to DISPATCH_LEVEL (the NDIS spin lock that holds off the driver's other MiniportXxx
functions) and returns TRUE with a SwitchHandle; a host runs one routine at a time, so only a switch already in
effect makes it FALSE; NdisIMRevertBack restores the IRQL, and without the preceding switch's handle it is the
documented fatal error (contained). NdisIMQueueMiniportCallback queues MiniportCallback(MiniportAdapterContext,
CallbackContext) at DISPATCH_LEVEL in the host (a new deferred kind of `nt_runtime.c`) and returns
NDIS_STATUS_PENDING ("will be run asynchronously"), or NDIS_STATUS_FAILURE when it cannot be queued now.

#### Gaps

* smcirda.sys is an LPC/ISA device (SMC FIR, PnP IDs such as `*SMCF010`): it has no PCI function, so no NDIS host
  starts it until CiukiOS has a non-PCI (ACPI/ISA PnP) device path for NDIS packages (its resources would then carry
  the DMA channel the RES_DMA claim takes). Loader census on the owner's pack (test_loader, 2026-11-30): 112 of
  118 NDIS images load (110 before; both smcirda.sys copies now load); the 6 refused are the two USB images
  (USBD.SYS) and the four IA-64 images.
* The "fatal error" of the NdisIM context calls from a MiniportXxx code path is not detected.
* A component reinstalled while its previous image is still held is not loaded (IopLoadDriver's
  STATUS_IMAGE_ALREADY_LOADED, logged); installed.c then marks it failed until its package changes or the adapter
  starts again (Windows asks for a restart in that case).

### Round 32: team follow-ups, invalidated buses, NdisIMQueueMiniportCallback

#### Sources

* Microsoft, "Network adapter (driver) key" layout: every adapter instance its own
  `HKLM\System\CurrentControlSet\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\NNNN` key (the value
  `NdisReadConfiguration`/`NdisWriteConfiguration` act on, `NdisOpenConfiguration`'s WrapperConfigurationContext).
* ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c` (copy in `build/codex/r29/reactos/`): `NdisIAddDevice`
  (one LOGICAL_ADAPTER and device object per PDO), `NdisIPnPStartDevice` (MiniportInitialize per adapter),
  `NdisMAllocateMapRegisters` (per adapter: `Adapter->NdisMiniportBlock.SystemAdapterObject`, a DMA adapter per
  adapter from `IoGetDmaAdapter(Adapter->NdisMiniportBlock.PhysicalDeviceObject, ...)`).
* ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/pnpmgr.c` `IoInvalidateDeviceRelations` (queues an enumeration of the devnode
  of the DeviceObject passed, a PDO: `PiQueueDeviceAction(DeviceObject, PiActionEnumDeviceTree)`).
* NT 4.0 DDK, NDIS 4.0 intermediate-driver functions (copies in `build/codex/r32/g/ntddk-103ndisx_71.htm`,
  `_73.htm`, `_74.htm`): `NdisIMQueueMiniportCallback` returns NDIS_STATUS_SUCCESS when "the function at
  CallbackRoutine has been run", NDIS_STATUS_PENDING when it "will be run asynchronously"; "A call to any of these
  NdisIMXxx functions from a MiniportXxx code path is a fatal error" (`NdisIMSwitchToMiniport`).
* Microsoft, "Dynamic Binding in an Intermediate Driver" (`build/codex/r31/msdocs/`): binding changes of an IM
  driver's notify object take effect without a restart.
* Windows Device Manager behaviour for one devnode's driver change: the function's other devnodes keep running
  (each devnode its own stack; ReactOS `devaction.c` acts per devnode).

#### Each team member its own driver key (agent E's decision 3)

`NdisOpenConfiguration` with a team member's WrapperConfigurationContext opens view 5 (`ndis_services.c`): its
reads take the package's `adapter/` values (the INF's defaults) and the member's own writes, kept as
`@<bus>:<dev>.<fn>/adapter/<path>` (`native.h ndis_native_member_tag`, through the new optional service operation
`instance`); subkeys stay in the member's key. The first adapter's keys are unchanged (`adapter/...`), so every
record written before round 32 stays the first adapter's. Member values travel in the package's sealed record
beside the first adapter's (the host writes one record; restore keeps them; values of a function not in this host
are kept as they are). Gaps: two hosts of the same package that are not one team still share one record (the last
host to store it wins, as before); a group whose first adapter changes (its previous boot hung) sees the
unprefixed values as the new first adapter's.

#### Disabling the team's first adapter (agent E's decision 2)

Device Manager's Disable of the group's first adapter (`installed.c team_first_admin`, upper.h
`ndis_upper_first_disable`) unbinds its protocols (ProtocolUnbindAdapter), runs MiniportHalt and removes it from
the binding engine once quiet; the host, its claims and fence, the members and the virtual miniport stay. The
driver's registration (NdisMRegisterMiniport) stays valid for the members (`ndis_mp_adapter` accepts a first
adapter halted alone), so a member can restart meanwhile. Enable rebuilds the first adapter's block in place
(`ndis_mp_readapt`: the driver-level fields, the block and wrapper handles, the channel cursors and protocol-send
arrays kept; every instance field reset; map registers it did not free released) and runs MiniportInitialize; it is
published and bound again. A failed restart is that adapter's own problem (`team_first_initialize_failed`), the
group keeps running. The netif's transmit follows the miniport that feeds it (the virtual miniport above a team), so
the team keeps sending while its first adapter is off. The driver unloads only after its last adapter (the service
stop waits for the members).

#### Per-adapter map registers and PDOs (agent E's remaining item)

Map registers are per adapter (`nt_runtime.h map_range`, at most 64 per adapter, four adapters' sets per host):
`NdisMAllocateMapRegisters` / `NdisMInitializeScatterGatherDma` reserve the calling adapter's own set
(`ndis_nt_dma_reserve_for`, once per adapter), PhysicalMapRegister indices are the adapter's own from 0,
`NdisMFreeMapRegisters` releases only its set. Each member's PDO (made by `NdisMGetDeviceProperty`) is recorded with
the NT services (`ndis_nt_member_pdo`): IRP_MN_READ_CONFIG/WRITE_CONFIG and QUERY_CAPABILITIES sent to it,
`IoGetDeviceProperty` (IDs, location, address, its own driver key `...\000N`), `PoSetPowerState` and
`IoGetDmaAdapter` answer for the member's function.

#### Teams regrouped while running (agent E's remaining item)

After every package transaction (the rescan), `teams_regroup` compares, for the running records, the team each
function's protocol per-binding `UpperBindings` now names (`team_wanted`, from the installed packages) with the
groups the hosts run. A change stops the hosts involved in order (each group's service stop: members halt first,
the driver unloads after its last adapter; bounded, a hang is a fault), refreshes the records, forms the groups
again (`teams_form`) and starts each group in one host; a dissolved team's adapters start in their own hosts.
Records whose host is starting, failed, skipped or disabled are left alone; a host that does not stop is left to the
fault path. Bound: `NDIS_HOST_MAX` (2) records.

#### A devnode's bus package while the function runs (agent F's decision 1)

The SYSTEM service asks about the devnode alone for a bus package installed on a devnode below the function
(`sysvc.h busy_devnode`, `syscalls_sysvc.c pack_busy_devnode`, `installed.c ndis_installed_devnode_busy`): busy
only while the host's control path is busy, a tree walk or re-enumeration runs, or that devnode is driven now
(replacing a running devnode driver needs its stack removed: not done while it runs). A devnode without a driver
takes the package while the function's network child runs, at once: after the transaction the worker
(`installed.c child_buses_hot`) loads the package's image and the export drivers it needs into the running host
(`image_hot_load`, the hot-load path of the protocols, now shared), registers it with the bus
(`ndis_bus_add_driver`) and runs the tree walk again (`bus.h ndis_bus_host_walk`: DriverEntry, AddDevice on the
devnode, START, BusRelations; devnodes already driven are left as they are). A load failure leaves the host running
and the package waits for the next start. Gap: replacing or removing a devnode driver that runs takes effect when
the host starts again (Windows removes and restarts that devnode's stack alone).

#### Invalidated buses queried alone (agent C's item 5)

`IoInvalidateDeviceRelations(DeviceObject, BusRelations)` records the device (`nt_services.h relations_device`,
eight kept, `relations_all` beyond); the next re-enumeration queries only the bus devnodes named (their PDO, or a
device stacked on it: a driver naming its FDO), as the PnP manager enumerates the devnode of the PDO passed.
Requests without a recorded device query every started bus, as before.

#### NdisIMQueueMiniportCallback (agent G's remaining item)

The callback runs at once, nested in the caller's host call at DISPATCH_LEVEL (`ndis_mp_inline_callback`, parked and
resumed like NdisMSynchronizeWithInterrupt on the host's first block), and the caller resumes with
NDIS_STATUS_SUCCESS, when no `NdisIMSwitchToMiniport` is in effect and a nested call is available; otherwise it is
queued (NDIS_STATUS_PENDING). Any of the three NdisIMXxx context calls made while a routine of the named adapter's
characteristics runs in the host's call chain is the documented fatal error (`ndis-im-context-from-miniport`,
contained). The code check accepts a module's code (the binding engine's executable test) for the run-in-place path.

#### Tests

`tests/host/ndis/r32h_team.inc` (miniport model: member driver keys, the first adapter halted alone, member map
registers and PDOs, NdisIMQueueMiniportCallback), `native_test.c config_member_keys`, `r32_bus_tree.inc`
(invalidated bus queried alone; a bus package added to a running bus), `r32_teams_installed.inc` (first adapter's admin path and Device Manager row,
teams regrouped while running), `system_services_test.c` (a devnode bus package installed while the function is
busy, refused while its devnode is busy); required PASS lines in `test_miniport.py`, `test_userhost.py`,
`test_admission.py`; the H16 suite's round-32 line counts the new cases.

### Round 33: mixed-driver teams and per-device settings records (lead decision 4)

#### Sources

* ReactOS 0.4.15 `drivers/network/ndis/ndis/miniport.c` (copy `build/codex/r29/reactos/drivers_network_ndis_ndis_miniport.c`):
  `NdisInitializeWrapper` (line 1591) allocates one `NDIS_M_DRIVER_BLOCK` per call and stores `SystemSpecific1` as
  its `DriverObject`; `NdisMRegisterMiniport` (line 2637) copies the characteristics into that block and attaches it
  to the DRIVER_OBJECT (`IoAllocateDriverObjectExtension(..., 'NMID')`, line 2768); `NdisIAddDevice` (line 2446)
  finds the block of the driver whose device is added (`IoGetDriverObjectExtension(DriverObject, 'NMID')`), so each
  adapter is initialized through its own driver's characteristics.
* ReactOS 0.4.15 `ntoskrnl/io/pnpmgr/devaction.c` `PiDevNodeStateMachine` (line 2312; copy
  `build/codex/r27/reactos/ntoskrnl_io_pnpmgr_devaction.c`): one devnode at a time, Initialized ->
  `PiCallDriverAddDevice` (the function driver is loaded, DriverEntry, AddDevice) -> DriversAdded -> resources ->
  `PiIrpStartDevice` -> started, then the next devnode. A second driver's DriverEntry therefore runs when its first
  device is processed, after the earlier devices started.
* ReactOS 0.4.15 `ntoskrnl/io/iomgr/driver.c` `IopUnloadDriver` (round 25 copy): DriverUnload with the driver's
  DRIVER_OBJECT once its last device is gone.
* Microsoft, "NDIS Intermediate Drivers" (round 32 copy `build/codex/r32/e/msdocs/`): a load-balancing intermediate
  driver exposes one virtual adapter above several NICs (Intel ANS teaming).
* The owner's pack (read only): `UIU/ANSP2KXP.INF` binds the ANS protocol to `LowerRange "ndis5,ndisatm"`; both
  `UIU/e100b325.inf` (line 1855) and `UIU/e1000325.inf` (line 1866) give their adapters `UpperRange "ndis5"`, so one
  ANS protocol binds e100 and e1000 adapters alike and a team may hold both, each with its own driver (E100B,
  E1000). Intel's support article on ANS teaming could not be fetched (the site answered 468 bytes to the request).
* Microsoft Learn, "Opening a device's software key"
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/install/opening-a-device-s-software-key, copy in
  `build/codex/r33/c/`): each device has its own software (driver) key, opened by device (`CM_Open_DevNode_Key` with
  `CM_REGISTRY_SOFTWARE`, `IoOpenDeviceRegistryKey` with `PLUGPLAY_REGKEY_DRIVER`).
* Microsoft Learn, NdisOpenConfigurationEx
  (https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisopenconfigurationex, copy in
  `build/codex/r33/c/`): a handle obtained from a MiniportAdapterHandle opens "the registry location where a miniport
  adapter's configuration parameters are stored" (one per adapter), usable until the adapter is halted.

#### Mixed-driver teams (decision 4a)

**Formation (installed.c `teams_form`, `team_accepts`, `team_drivers_compatible`).** Round 32 grouped only adapters
of one package record; packages are per device (the importer names them `<inf>-<bus>-<dev>-<fn>`), so no real
installation could form a team. Now any functions whose installed miniport packages name the same virtual miniport
first in the protocol's per-binding `UpperBindings` form a team when their drivers can share one host as Windows loads
them: one driver per service (the same service name is the same driver: a Windows service has one ImagePath, so the
members of one service share the host's image and one DriverEntry), and two services never bring two images of one
file name (one module name in the host's address space). An e1000 (E1000, `e1000325.sys`) and an e100 (E100B,
`e100b325.sys`) form one team; one service with two different image names, or two services with one image name, do
not group (each adapter keeps its own host). The regrouping of running hosts (`teams_regroup_with`) uses the same rule.

**Loading (installed.c `start`, `team_drivers_of`, `team_driver_plan`).** The members' other drivers are listed once
per service, named by the package of their first member; each image is read from that package and planned as a module
of the host after the export drivers, the bus and the child buses, its own export drivers before it (the module
fetcher also searches those packages). A driver that cannot be planned is not loaded: its members leave the group
before the host claims their functions (`team_drop`: the attempt record opened with the group's is closed, the row
shows `team_member_driver_not_loaded`, Enable starts the adapter alone). After the bind each loaded driver gets its own
DRIVER_OBJECT (its image's base, size and entry) and RegistryPath (`...\Services\<its service>`), made as for the
host's own driver, and its members are assigned to it (`ndis_native_member_driver`).

**DriverEntry and registration (upper.c `member_driver`, miniport.c `ndis_mp_driver_start`, ndis_services.c).** Each
other driver has a registration record (`upper.h driver[]`: a model that never becomes an adapter). Its DriverEntry runs
once, when its first member's turn comes (after the host's first adapter runs and no other adapter is initializing; no
member starts while a DriverEntry is queued or running), as the PnP manager loads a device's driver before AddDevice
and START, one devnode at a time. NdisMInitializeWrapper finds the record by the DRIVER_OBJECT it receives
(SystemSpecific1) and returns that record's own wrapper; NdisMRegisterMiniport, NdisMRegisterUnloadHandler,
NdisTerminateWrapper and NdisMRegisterDevice find it by that wrapper. A successful DriverEntry leaves the record
REGISTERED; each of its members' MiniportInitialize then runs through its characteristics (`ndis_mp_adapter` with that
record). A DriverEntry that fails, or returns without NdisMRegisterMiniport, is the problem of that driver's members
only (`team_member_driver_entry_failed`, Windows' CM_PROB_FAILED_DRIVER_ENTRY); the host's first adapter, the other
members and the host keep running, and the INIT sections are no longer held for those members. A hang (the host's
callback watchdog) or a fault of the record stops the group's host, every member's attempt record staying open.
Disable/Enable of a member restarts its adapter through its driver's registration (no second DriverEntry).

**Per member.** NdisMQueryAdapterInstanceName answers the member's own package name; NdisOpenFile reads the
member's own package first; view 5 reads the member's own package's `adapter/` values (its INF's defaults). Interrupts,
ranges, map registers and PDOs stay per member (round 32). INIT sections of every image of the host are discarded
once the group's last adapter returned from MiniportInitialize (the round-6 rule extended to the group).

**Unload (native_ndis.c `ndis_native_unload`).** After the members halted and the components' unloads, each other
driver's NdisMRegisterUnloadHandler routine runs with its own DRIVER_OBJECT (only after a successful DriverEntry),
then the host's own driver's, then the DllUnload walk; each is bounded (`member-driver-unload-hang`).

**Store busy rule (native.c `ndis_package_busy`).** A member's function is busy while its group's host runs (its
package is that host's image and record): the SYSTEM store's update and removal of a member's package take the
group's answer (`ndis_installed_replaceable` routes a member to its leader), as round 32 named but the store did not
see.

#### Per-device settings records (decision 4b)

Packages are per device, so two separate hosts never shared a record; the only shared record was round 32's team
host, which kept its members' values (`@<bus>:<dev>.<fn>/adapter/...`) in the leader's package. Now every adapter
instance keeps its values in its own package's record, as Windows keeps one driver key per device:

* A team member's written values ("@<tag>/<view>/<path>" in the host's store) form their own record part,
  `NDIS_CONFIG_PART_MEMBER(k)` (`native.h`), with their own sequences, stored in the member's own package's
  `config.ndp` without the tag ("<view>/<path>", the keys a host of that device alone uses) and read back with it.
  The host's own values stay in the host package's record. Each record is restored before the host's own (a member's
  own record wins over a round-32 copy), and blocked on its own (`installed.c restore_config`, `persist_config`).
* No inheritance: when the team's first adapter changes (its previous boot hung), each device reads its own record.
* Migration of round-32 records: restoring the host's record moves a member's tagged values to that member's part
  (stored at the next pass in the member's record and dropped from the host's) and turns the host's own function's
  tagged values into its unprefixed keys; a tag of a function not in the host stays in the record as it is. Entries
  of a device's own record that are not its driver key (service view, a round-32 foreign tag) are carried verbatim
  while it runs as a member.
* `NDIS_CONFIG_KEY` is 148 (136 before): the longest key a host keeps ("service/" and a 127-byte registry path) plus a
  member's 10-byte tag, so every record reads back whole as a member's part; records of either bound decode alike.
* Driver updates carry each device's record to its new package as before (round 22 decision 4,
  `sysvc_drivers.c config_carry`): one record per device package.

#### Gaps

* At most `NDIS_HOST_MAX` (2) installed NDIS functions exist (userhost.h), so a team holds at most two adapters today.
* A member driver's own service key is not in the NT registry view (`nt_services.c key_resolve` knows the host's
  service and the bus driver's): ZwOpenKey on its RegistryPath answers STATUS_OBJECT_NAME_NOT_FOUND. The Intel e100 and
  e1000 miniports import no Zw registry routine (census: ZwOpenFile and ZwClose only). Interface needed: a list of the
  member drivers' service names and packages passed to the NT services (`ndis_nt_services.member_service[]`), each
  resolved like `parameters->service`.
* A member driver whose image fails to load (as opposed to plan) fails the whole start: `ndis_native_prepare` loads all
  modules at once.
* Fixed in the continuation: a member driver whose DriverEntry failed (NTSTATUS error, its result taken) is unloaded
  as Windows unloads a driver whose DriverEntry fails (ReactOS 0.4.15 `io/iomgr/driver.c` IopInitializeDriverModule:
  MmUnloadSystemImage without DriverUnload). `native_ndis.c ndis_native_member_drivers_poll` hands the image to
  round 32's held-image release (`held_add` with no unload routine): a device object its DriverEntry created keeps
  the image until the device goes, then the DllUnload walk and MmUnloadSystemImage run and the DRIVER_OBJECT is
  forgotten; a DriverEntry that returned success but registered nothing keeps its image, as on Windows. Host test
  `r33c_native.inc round33_member_driver_release` ("PASS round 33 failed member driver unloaded").

### Round 33: Windows 9x network VxDs (LE) in the isolated host

#### What Windows 98 loads as a network VxD

The Windows 98 Resource Kit, "Overview of Network Adapters" (`wrkc15_7.htm` of the owner's Resource Kit), is
explicit: "The Windows 98 miniport drivers are binary-compatible with Windows NT 3.5 and later miniport drivers
[...] (You can recognize a miniport driver by its .sys file name extension; other drivers have .vxd
extensions.)", and "In releases of NDIS before 3.1, adapter drivers implemented not only the media access
functionality that was specific to the network adapter, but also the media access functionality that is common
to all NDIS drivers." The census confirms it on both corpora:

* **Windows 98 SE media** (owner's `Win98SE.iso`, CABs extracted read-only into `build/codex/r33/f/win98se/`,
  ignored input): the adapter INFs' `DeviceVxDs` values with `DevLoader=*ndis` name 41 VxD adapter drivers
  (`decpw.386` is named but absent from the CABs). **All 41 call `NdisRegisterMac`/`NdisRegisterAdapter`:
  they are NDIS 3.0-style full MAC drivers, not miniports.** None references a miniport registration. Their
  DDK versions are 3.0A/3.0B/4.00. Per-driver census: `build/codex/r33/f/census.md`.
* **The owner's driver pack**: 14 loose LE files (6 distinct: Lucent modem `ltmodem.vxd`/`ltcom.vxd`/`ltvcd.vxd`,
  `pusbfd2.vxd`, `SiiSupp.vxd`, Creative `CTGAME.vxd`, Cisco `vxdX500.vxd`). None links NDIS; every Windows 98
  network INF of the pack names a `.sys` miniport in `DeviceVxDs` (`rtlnic.sys`, `bcmwl5.sys`, `pcx500.sys`,
  `el90xnd3.sys`, ...). `vxdX500.vxd` is the Aironet utility's helper; its INF's miniport is `PCX500.sys`.

So "an NDIS 3.x miniport shipped as an LE VxD" does not occur in either corpus. What Windows 98 runs as VxDs
are full MAC drivers, through NDIS.VXD's MAC wrapper (NDIS 3.0 MAC interface). This round therefore delivers
the LE loader, the dynamic-link resolution and the control-message entry into the isolated host for any VxD
whose links the host serves, and the exact refusal (with its reason) for the full MAC drivers; running them
needs an NDIS 3.0 MAC host (decision below).

#### The LE format (`src/kernel/ndis/le.c`, `le.h`)

Sources: IBM "LX - Linear eXecutable Module Format Description" (EDM2 copy,
<http://www.edm2.com/index.php/LX_-_Linear_eXecutable_Module_Format_Description>: header, object table, object
page table, fixup page and record tables, entry table, resident/non-resident names); Open Watcom
`bld/watcom/h/exeflat.h` (<https://github.com/open-watcom/open-watcom-v2/blob/master/bld/watcom/h/exeflat.h>:
the LE page-map entry, 24-bit page number plus flags; the VxD header fields at 0xB8-0xC3; module types
`0x28000` static and `0x38000` dynamic VxD; fixup source/target flags); Windows 98 Resource Kit "Starting
Windows 98" (`wrkc05_3.htm`: static VxDs are initialised in real mode by the VMM32 loader; dynamically loaded
device drivers are loaded later, in protected mode, by their device loader).

* Header: `MZ`, `e_lfanew` to `LE`, byte/word order 0, format level 0, CPU 386-586, OS 4 (Windows 386), module
  type static or dynamic VxD; no module directives, no import modules (VxDs link through INT 20h).
* Page size: any power of two from 16 to 65,536 (Windows 98 SE uses 512 and 4,096; the pack's Lucent VxDs 16 and
  8,192). Page-map types: legal (0) and zero-filled (3); iterated, invalid and range pages refuse.
* Objects: 32-bit (`BIG`, 0x2000) non-resource objects are laid out from RVA 1000h, each on its own 4 KiB-aligned
  span (max of virtual size and its pages). 16-bit objects (the real-mode initialisation `_RCODE` object, flags
  0x1005) are not loaded: a dynamically loaded VxD's real-mode initialisation never runs (Resource Kit, above).
* Fixups: every record is parsed and bounded; in loaded objects 32-bit offset (07h) and 32-bit self-relative
  (08h), single or source-list (27h, 28h), internal targets with 8/16-bit object numbers, 16/32-bit target offsets,
  targets through the entry table, additive values. Any 32-bit target offset is accepted, modulo 2^32, as VMM
  computes it (the linker folds displacements: `lpt.vxd` FFFFFF40h, `dosmgr.vxd` 400000h). Imports, alias
  fixups, LX chaining and fixups into a 16-bit object refuse. A destination must lie inside its object's span;
  records crossing pages are applied after all pages are copied.
* Entry table: bundles of all four types are bounded; the DDB is export ordinal 1 (`<NAME>_DDB` in the
  non-resident names), a 32-bit entry in a loaded object.
* DDB (`le_ddb`, Windows 95/98 DDK `VxD_Desc_Block`, layout cross-checked with JHRobotics/vmdisp9x `vmm.h`):
  name, init order, `DDB_Control_Proc` (must be in a loaded executable object), the service table when present;
  0x50 bytes for SDK 4.0, 0x38 before.
* Census of the whole Windows 98 SE CAB set: 275 LE files, 267 parsed; refused with their reasons: 5 Windows
  3.x/library modules (`le-not-vxd`), `vmm32.vxd` (a W3 container, `le-not-le`), `ifsmgr.vxd` and `shell.vxd`
  (static VxDs whose 32-bit code references their real-mode object, `le-fixup-real-mode-target`). All 14 pack
  files parse.

#### Dynamic links (`src/kernel/ndis/vxd.c`, `vxd.h`)

A VxD calls another VxD's service with INT 20h followed by a doubleword: device ID in the high word, service
number in the low 15 bits, bit 15 set for the VxDJmp form. VMM resolves a link the first time it runs and
replaces the six bytes with an indirect call or jump through the target's service table (Russinovich and
Cogswell, "Examining VxD Service Hooking", Dr. Dobb's Journal, May 1996,
<https://jacobfilipp.com/DrDobbs/articles/DDJ/1996/9605/9605c/9605c.htm>; Microsoft Windows 3.1 DDK, Virtual
Device Adaptation Guide, VMMcall/VxDcall, <https://dos-help.soulsphere.org/vdag31qh.hlp/VMMcall.html>; Ralf
Brown's Interrupt List release 61, INT 20h tables 01265-01294, <http://www.cs.cmu.edu/~ralf/files.html>).

* **Sites**: `CD 20` plus the doubleword in a loaded executable object, none of whose six bytes a fixup writes (a
  relocated value is never a link).
* **Binding at load**: the host seals code before it runs, so every site is rewritten at load into exactly what
  VMM patches in: `FF 15 [slot]` (VxDCall) or `FF 25 [slot]` (VxDJmp), the slot an IAT entry or an in-image
  routine pointer, relocated.
* **Referenced links**: a site in a run of thunks (another site 6 bytes before or after) is referenced only when a
  rel32 call/jump/jcc or a fixup targets it; an inline site is always referenced. Windows resolves a link only
  when it runs, so an unreferenced link the host does not serve is patched to a UD2 routine: if it ever runs, the
  host stops as a contained fault, where VMM stops Windows with "Invalid VxD dynamic link call". A **referenced**
  link the host does not serve refuses the load at once and is recorded with its device and service (the
  directive: as the PE loader names a missing export).
* **The NDIS device (0028h)**: the 162 entries of the Windows 98 SE NDIS.VXD's own DDB service table. NDIS.VXD
  also registers an export table for PE drivers, `_PELDR_AddExportTable("NDIS.SYS", 277 names)` (VXDLDR service
  0027:000C, called from its init code). A service whose table entry reaches the same code as an `NDIS.SYS`
  export is that export (98 services, `VXD_SHARED`): NDIS.VXD serves both through one routine, so the VxD and NT
  calling conventions are identical and the VxD binds to the host's `NDIS.SYS` export of that name. Names of the
  others come from Ralf Brown's table 01292 (services 00h-49h; all 28 services both sources name agree, no
  mismatch). Services whose NDIS.VXD code is a bare return are served in the image by the same bytes
  (`VXD_TRIVIAL`: 01h-04h spin locks and 61h `ret`, 4Fh `ret 4`); 00h `NdisGetVersion` is register-based and
  served by NDIS.VXD's own `or eax,500h / clc / ret` (`VXD_REGISTER`). The rest (`VXD_OWN`) have NDIS.VXD code of
  their own (the Windows 9x VxD ABI: for example `NdisAllocateMemory` takes a 32-bit physical address, 16 bytes,
  where NT's takes 20) and are not served yet. `mac` marks the NDIS 3.0 MAC/protocol interface. The derivation
  scripts and the full table with NDIS.VXD's first return per service are in `build/codex/r33/f/`
  (`tools/ndismap.py`, `ndis_vxd_services.txt`, `ndis_service_conventions.txt`).

#### The converted image and the control messages

`vxd_convert` builds a PE32 native image in memory: the loaded LE objects at their RVAs (sections `.leNN`;
executable objects are read/write/execute because VMM maps every VxD object writable at ring 0 and VxDs keep data
in their code objects: writes reach them through the host's mediated writes; discardable objects, the init code,
are `IMAGE_SCN_MEM_DISCARDABLE` and released after initialisation as the host releases INIT), `.vxdstub` (the
routines below, NOP-filled between them), `.vxddata` (the in-image routine
slots, the `NDIS.SYS` import directory, lookup and address tables), and `.reloc` (every 32-bit absolute LE fixup,
every patched link operand, the routines' absolute operands, the slots). Its entry point is the DriverEntry
routine:

* **DriverEntry** (stdcall, DriverObject, RegistryPath): stores the exit routine in `DriverObject->DriverUnload`
  (offset 34h), calls `DDB_Control_Proc` with EAX = `Sys_Dynamic_Device_Init` (1Bh), EBX = 0 (absent VM context),
  EDX = ESI = EDI = 0, and returns STATUS_SUCCESS when the carry is clear, STATUS_UNSUCCESSFUL when set (VxD
  control procedures report failure with CF; message numbers from the Windows 95/98 DDK `VMM.H`). This is the
  message VXDLDR sends a dynamically loaded VxD. The Windows 98 SE adapter VxDs handle `Device_Init` and
  `Sys_Dynamic_Device_Init` with the same routine: `NdisGetVersion`, then their `DriverEntry(NULL, NULL)` (seen in
  `elnkii.vxd`: guard byte, `VxDCall NDIS_Get_Version`, `jc fail`, `push 0 / push 0 / call DriverEntry`).
* **DriverUnload** (stdcall, DriverObject): `Sys_Dynamic_Device_Exit` (1Ch) through `Control_Proc`, which the
  host's unload path calls as it calls any driver's DriverUnload.

Round34 removes the zeroed block previously described as a System VM: it
was not backed by a VM provider. All41 original NIC VxDs have dynamic module
type0x38000 and dispatch1 and1B to the same initialization wrapper, which
does not consume EBX. Required System VM services remain refused. Static
VxDs still parse for inspection, but conversion refuses with
`vxd-static-boot-provider-required` until the actual boot phases/System VM
provider exist; they are not initialized with a dynamic control message.

`ntimage_load` converts an LE file before `pe_parse` (user host only; the conversion buffer comes from the flag
workspace's allocator and is released before the load returns), then the image takes the .sys path unchanged:
relocation to the host's user VA, import binding to the host's veneers, flag sites, code seal, the scan,
INIT discard, and the same containment (isolated user host, watchdog and hang detection, DMA/bus-error
quarantine, the attempt record, keyed by the hash of the original VxD file). `ntimage_dependencies` reports no
modules for an LE file. A refused link is recorded through the platform's record callback as
`NDIS|NdisRegisterMac|51|vxd-ndis-mac-interface`.

**Known limit for original VxDs**: the flag-site sweep decodes executable sections linearly and accepts data only
through its narrow rules (switch tables, printable strings, leading blocks). VxD objects interleave code and data
(`_LTEXT` with `_LDATA` in one LCODE object), so an original VxD will need code discovery (recursive traversal
from `Control_Proc`, the characteristics tables and fixup targets) before its flag sites can be patched. No VxD
reaches that step today: every original one is refused at link resolution first.

#### Package path (`apps/control/driver_pack.c` `win9x_vxd`)

A Windows 98 install whose `DeviceVxDs` driver is a `.vxd`/`.386` is no longer refused by its extension: the
importer reads the file from the media (its source, else its cabinet member), runs `vxd_check` against the host's
export table (`src/kernel/ndis/exports.c`, linked into the Control Panel with `le.c` and `vxd.c`) and installs it
as the package's driver when every referenced link is served; otherwise the reason names the driver's kind and
its first missing service ("elnkii.vxd is an NDIS 3 full MAC driver (VxD); CiukiOS runs NDIS miniports and lacks
NdisRegisterMac and N more of its services."), and the Windows 98 selection falls back to the INF's NT install
when it has one (rounds 17-19). The staging hash accepts an LE binary (OS 4, a VxD module type).

#### Tests

`tests/host/ndis/test_vxd.py`: the model VxD of `vxd_model.h` (four objects, 512-byte pages, every fixup form
above, a real-mode object, an inline link and a thunk run) through `le_parse`/`le_load`/`le_ddb`/`vxd_check`
(UBSan; ASan+UBSan with leak check), refusals, a bounded mutation run (30,000 model mutants and 3,000 of
`elnkii.vxd`, counts only, allocations capped), the converted model through the production `ntimage_load`
(user-host platform), the converted model executed as i386 code (relocated by its own `.reloc`, the import bound
to a stdcall routine: DriverEntry, the inline `NdisGetVersion`, a VxDJmp thunk into the export with its three
arguments, the cdecl spin-lock return, DriverUnload, the unreferenced `NdisRegisterMac` link trapping in UD2, a
failing init returning STATUS_UNSUCCESSFUL, every call stack-balanced), the importer (model installed, the full
MAC model refused by name, NT fallback, unreadable and malformed files, an original Windows 98 SE VxD refused by
name), and the census of the Windows 98 SE CAB set and of the owner's pack when present.

### Round 33: the store census, the system-register stores it found, call-108 waits of terminated threads

Directive fx-ndis, round 33, carried item "the mediated store", and remaining item 6 (a thread killed alone while
blocked in call 110).

**Static census instead of runtime naming.** `tests/host/ndis/store_census_test.c` (run by `test_loader.py`
`test_original_miniports_store_census`, skipped without the owner's pack) loads every `.sys` importing `NDIS.SYS` (and
`nvnetbus.sys`) as `originals_load_test.c` does, export drivers first, and every Windows 9x network VxD (LE with an
INT 20h link to device 0028h) through agent F's conversion. Each image the loader accepts, export drivers included, is
mapped again (relocated, before import binding, the state the patch sweeps) and walked by `ndis_flags_sweep`, a
refactor of `ndis_flags_patch`'s loop into a visitor shared by the patch and the census, so both see exactly the same
instruction boundaries (relocation operands, import and debug data, switch tables and data islands excluded alike).
Every instruction with a memory destination (Intel SDM Vol. 2A/2B, per opcode) is tallied by form (LOCK, REP/REPNE,
operand/address size, segment prefix, opcode, ModR/M extension). Every ModR/M, moffs and string store instance (stack
writes, INS and FS/GS stores by rule, below) then runs once through the production `ndis_flags_page_fault` in a
synthetic host whose page 0 is executable with writable bytes: the instruction's own bytes (only an absolute
displacement rewritten), registers solved so that the destination lands on the mediated bytes, the fault reported at
the destination. A mediated instance must write only its destination, keep IF and retire once (or keep EIP for a
remaining REP element); a refused one must leave memory, registers, virtual IF and the STI shadow unchanged; a refused
form without a recorded reason fails the test. The log keeps counts per form, four example sites and the refused
sites, bounded by a 512-form table.

Results (`build/codex/r33/g/census-pack.log`, `census-w98all.log`):

| Corpus | Images walked | Instructions | Memory destinations | Forms | Emulator runs | Refused |
| --- | --- | --- | --- | --- | --- | --- |
| Owner's pack: 117 images accepted (112 NDIS + 5 nvnetbus.sys), 147 with export drivers | 147 | 6,460,027 | 2,208,164 | 120 | 748,819 | 114 (2 forms) |
| Windows 98 SE `.sys` (98 NDIS images; 37 accepted, 53 refused ones walked too) | 94 | 754,848 | 296,722 | 131 | 109,236 | 0 |
| Windows 98 SE network VxDs (59 with an NDIS link) | 0: none converts yet (`vxd-links-not-provided`) | | | | | |

Store forms by class:

* Already mediated and present: MOV (88/89/C6/C7/A2/A3, o16), the ALU read-modify-write forms (00-31, 80/81/83),
  INC/DEC (FE/FF /0 /1), NOT (F6/F7 /2), XCHG (87), shifts (C0/C1/D0-D3), SHRD (0F AC), SETcc, string stores with and
  without REP (A4/A5/AA/AB, o16), and `LOCK XADD` (0F C1, 304 sites). 2,291 pack sites have an absolute displacement on a
  page holding executable and writable bytes; all of them are of these forms. LOCK on the read-modify-write forms was
  already mediated (the round-6 set accepts LOCK on ADD, ADC, AND, BTC, BTR, BTS, CMPXCHG, CMPXCHG8B, DEC, INC, NEG,
  NOT, OR, SBB, SUB, XOR, XADD, XCHG, the SDM's lockable list) and refuses it elsewhere, where the processor raises #UD
  (SDM Vol. 2A, "LOCK—Assert LOCK# Signal Prefix"); "LOCK forms refuse" in the round-7 text concerned SHLD/SHRD only.
* Found refused, now mediated: SLDT/STR (0F 00 /0 /1) and SGDT/SIDT/SMSW (0F 01 /0 /1 /4) to memory (2 pack sites in
  `w70n5.sys`/`w70n51.sys`, 2 in Windows 98 SE images). CPL3 executes them when CR4.UMIP is clear (CiukiOS never sets
  it), so a driver gets this CPU's values natively; the emulator stores the same values through a new optional
  `ndis_flag_access.system` service, which the kernel (`userhost_kernel.c` `flag_system`) answers by executing the same
  instruction, with the driver's operand size, in the host task's context, and refuses if CR4.UMIP is ever set (CPL3
  would #GP). SLDT, STR and SMSW store 16 bits to memory whatever the operand size; SGDT/SIDT store six bytes (the
  limit, then the base). With a 16-bit operand size the current SDM stores the full 32-bit base, older editions a
  24-bit base and a zero byte, which is why the service executes the instruction's own operand size and the emulator
  stores what it returns. LOCK (#UD), REP/REPNE (reserved), FS/GS, register destinations, LLDT/LTR/VERR/VERW,
  LGDT/LIDT/LMSW/INVLPG refuse unchanged.
* Deliberately left refused, with reason and census count:
  * REP/REPNE on a non-string instruction (`F2 00`, `F2 01`): 114 pack sites, all in `bcmwl5.sys`, where the sweep
    decodes inline data (`00 0f ac 00 00 50 f2 00` between `ret 8` and the next function's prologue). The SDM reserves
    repeat prefixes on other instructions (Vol. 2A 2.1.1); there is no defined result to emulate.
  * x87 stores (FST/FSTP m32/m64/m80, FIST/FISTP, FISTTP, FNSTSW/FNSTCW/FNSTENV/FNSAVE m, FBSTP): 0 sites in all 241
    walked images. The decoder measures D8-DF, so such code would load; a plan if the lead wants them prophylactically:
    the service executes the instruction on the faulting task's x87 state (`fpu_signal_export`, FRSTOR, the store to a
    staging buffer prefilled with the destination's bytes, FNSAVE, FIP/FCS/FOP/FDP/FDS restored to the driver's
    instruction and operand, `fpu_signal_import`), refusing when FSW.ES is already set (the native store would raise
    #MF first).
  * MMX/SSE stores (MOVD/MOVQ 0F 7E/7F, MOVUPS/MOVAPS, MOVNTI, FXSAVE, STMXCSR): 0 sites; they cannot occur in a loaded
    image, since the i686 instruction policy (`scan.c`) refuses 0F 6x/7x/1x/2x opcodes at load (one Windows 98 SE image,
    `pppatm.sys`, is refused there, `instruction-outside-i686-policy` at RVA 0x2167).
  * PUSH Sreg (06/0E/16/1E, 0F A0/A8): 28 pack sites. With a 32-bit operand size the processor either pushes a
    zero-extended value or writes 16 bits leaving the upper bytes (SDM Vol. 2B PUSH), a model-specific result; the
    host's stacks are never image pages, so these writes never reach the emulator.
  * FS/GS stores: 12 pack sites (`mov fs:[0],esp`, SEH registration); FS names the per-thread block (round 24), never
    an image page.
  * Other stack writes (PUSH r/imm/m, CALL, ENTER, PUSHA: mediated since rounds 6-7) and INS (mediated at its flag
    site, `ndis_flags_breakpoint`) are counted by rule.

**Observations for the data-in-code rules (not changed here).** The census lists where the sweep's boundaries fall
inside real instructions: `bcmwl5.sys` inline data without int3 padding (above), and `w70n5.sys` RVA 0xc858 /
`w70n51.sys` (same layout): round 21's one-character ASCII string rule accepts `68 00 00 1e 00` (`push 1E0000h`, a
switch-case target that a jump-table relocation points at) as the string "h". The sweep resynchronises within one
instruction (0xc866) and no flag or INS opcode (9C/9D/CF/6C/6D) lies in either misaligned window, so no site is
missed; but the rule can hide one in general. A narrower rule (at least two printable characters for ASCII, or no
string at a relocation target that a recognised jump table also names) is the lead's decision.

**Bounded fuzz.** `tests/host/ndis/r33g_stores.inc` (`flags_test.c`, both sanitizer builds of `test_userhost.py`):
100,000 instructions from the store opcodes with random prefixes, ModR/M, SIB and displacements, registers aimed at
the mediated bytes, each reported at up to eight fault addresses (fixed seed, fixed count, counts only printed). Every
refusal leaves the state unchanged; every acceptance keeps the flag sites, writes only writable section bytes (at most
128, ENTER's largest frame) and retires once.

**Call-108 waits of a thread terminated alone.** The only way CiukiOS ends one thread while its process lives is Win32
TerminateThread (`win32/system.c` `W32_S_TERMINATE_THREAD`): it sets `terminate_requested` and `proc_interrupt` makes
the blocked task runnable; native fatal signals stop the whole process. `control_syscall.c` `interrupted()` checked only
`PROC_STOPPING` and `exiting`, so the kwait re-blocked after the wake and the wait never ended until the IRP completed
(the one-second re-check re-evaluated the same predicate). It now includes `terminate_requested`: the wait ends at the
wake and the request takes the existing abandon path (IoCancelThreadIo semantics: cancelled once, disassociated after 5
minutes). Windows behaves so: the termination is a special kernel APC (ReactOS 0.4.15 `ntoskrnl/ps/kill.c`
PspTerminateThreadByPointer) and `KiInsertQueueApc` unwaits the target with STATUS_KERNEL_APC (`ntoskrnl/ke/apc.c`).
A signal still does not end the wait. Host test: `tests/host/ndis/r33g_control_wait_test.c` (production
`control_syscall.c`, a kwait modelled on `core/sync.c` `wait_until`); the pre-change predicate fails it (the wait does
not end after 64 blocks). CancelSynchronousIo stays unexported (round 33 decision 1).

Sources: Intel 64 and IA-32 Architectures Software Developer's Manual
(https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html), Vol. 2A 2.1.1 (instruction
prefixes; repeat prefixes on other instructions reserved), "LOCK—Assert LOCK# Signal Prefix", Vol. 2B SGDT, SIDT,
SLDT, STR, SMSW, PUSH; HTML renderings consulted: https://www.felixcloutier.com/x86/sgdt,
https://www.felixcloutier.com/x86/push, the asm-dude SGDT page citing the May 2018 SDM
(https://github.com/HJLebbink/asm-dude/wiki/SGDT) and an older SDM edition's SGDT/SIDT page with the 24-bit 16-bit form
(https://qcd.phys.cmu.edu/QCDcluster/intel/vtune/reference/vc288.htm); ReactOS `ntoskrnl/ke/apc.c`
(https://doxygen.reactos.org/db/d94/ntoskrnl_2ke_2apc_8c_source.html) and the ros-dev explanation of the exit APC
unwaiting a waiting thread (https://lists.reactos.org/hyperkitty/list/ros-dev@reactos.org/message/JRLQ6QM3H2CCYQEA5CTZA3N7E6OOMTDI).

### Round 33: a component released by a package transaction

A protocol, IM driver, client, service or virtual package that a SYSTEM package transaction removes or replaces
leaves every running host before the transaction deletes any of its files (lead decision 2):
`installed.c ndis_installed_component_release` marks the matching components, the worker removes them with round 32's
hot removal (ProtocolUnbindAdapter per binding, ProtocolUnload, DriverUnload deferred while a device object is
referenced, the DllUnload walk, the image unload), each step bounded on its own, and the leaving component's last
written values go back to the transaction. While a release is active the worker does not compare running components
with installed packages; `ndis_installed_release_end` lifts that hold at the end of the transaction. A component whose
image cannot load because an earlier image of the same name is still held by device objects is phase 6 (failed,
Device Manager code 14) until the restart Windows asks for (lead decision 7). The transaction side, the order's
sources and the restart prompt are in [the install design](ndis-driver-pack-install.md), "Round 33: a network
component leaves before its files are deleted".


### Round 34: ISA host contract and ANS capacity

The approved non-PCI interface uses the same isolated task, functional admission,
watchdog, generation checks and durable attempt record as PCI. The Configuration
Manager assigns and claims the complete tuple before any foreign execution. PCI
configuration services transfer zero bytes on an ISA device. Port, memory, IRQ
and DMA services use the assignment; no fabricated PCI BAR grants are used.
Fault containment masks the exclusive PIC line and every assigned 8237 channel,
then quarantines the claims. It never writes PCI configuration for an ISA node.
Unproved bus-master idle retains the host backing, as on PCI.

Sources checked for this round:

* Windows 98 Resource Kit, ch. 28 Configuration Manager (`wrkc28_6.htm`),
  ch. 24 Configuring Device Settings (`wrkc24_3.htm`), ch. 15 Network
  Adapters (`wrkc15_7.htm`), owner's read-only `build/rskt`: enumerate,
  arbitrate I/O/memory/IRQ/DMA, then notify the driver; legacy settings must
  agree with the card's jumpers or vendor configuration.
* [Microsoft interrupt descriptors](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/using-interrupt-resource-descriptors):
  the resource list determines latched/level and sharing semantics.
* [Microsoft IoGetDeviceProperty](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-iogetdeviceproperty)
  and [bus information](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mn-query-bus-information):
  properties describe the enumerator's PDO, including its IDs, bus type and
  boot configuration. ISA must not read or invent PCI configuration data.
  The existing research copies of ReactOS 0.4.15
  `drivers/bus/isapnp/pdo.c::IsaPdoQueryBusInformation` and
  `drivers/bus/acpi/buspdo.c::Bus_PDO_QueryBusInformation` distinguish the
  ISA bus GUID/legacy type Isa from ACPI's interface GUID/InternalPowerBus;
  ACPI boot lists use InterfaceType Internal. This is separate from the
  miniport's PNPISABus configuration keyword.
* [Intel ANS](https://www.intel.com/content/www/us/en/support/articles/000005667/ethernet-products.html)
  and [Intel I350 product brief](https://www.intel.co.uk/content/dam/doc/product-brief/ethernet-i350-server-adapter-brief.pdf):
  eight adapters per team. Host and member capacities must permit eight
  physical adapters plus the intermediate driver's virtual adapters. Records
  remain allocated on demand and charged to the existing memory budget.
* [Microsoft driver selection](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/overview-of-the-driver-selection-process):
  rank, date, version; a complete tie permits any package. The lead selects
  INF enumeration order for that final tie, with no network-class preference.

NDIS 3.0 full MAC is approved for subsequent rounds after the ISA host. The
Windows 98 Resource Kit distinguishes its VxD full MAC drivers from .sys
miniports; they require OpenAdapter/CloseAdapter/Send/TransferData/Reset/Request
and NdisRegisterMac/NdisRegisterAdapter, not a miniport registration alias.
The existing LE conversion and link census are the loader boundary. A MAC
engine must preserve asynchronous completion, binding ownership, IRQ/DMA and
fault containment before any original MAC driver can run.


Round 34 implementation boundary:

* `NDIS_HOST_MAX` and `NDIS_TEAM_MEMBERS` are eight; seven member service
  views/upper edges, 48 port/MMIO records, 16 binding adapters (eight physical
  plus eight existing virtual-instance slots), 64 protocol opens and 16 image
  records allow an eight-port team. Records stay allocated on demand; the
  existing 4 MiB F6 accounting is unchanged.
* `native.c` accepts a non-PCI identity with its CM assignment and live claims.
  It validates the sealed image, excludes PCI configuration accesses, checks
  port/memory grants against that assignment, masks the PIC line and masks
  every assigned DMA channel before quarantine. The allocator acquires the
  IRQ exclusively even when the card supports sharing: masking that line
  must never suppress another owner's interrupt. Unproved bus-master idle
  retains backing. The ISA service path reports BusType/InterfaceType,
  `resc`, CM lists including DMA, and IRQ translation. NT device properties
  use the enumerator IDs, boot assignment and bus metadata; capability queries
  have no fabricated PCI address/slot. Interface registration uses the
  enumerator's device/instance path without a PCI access.
* The installed worker enumerates non-PCI packages/candidates, allocates and
  claims them, uses their durable identity-based attempt keys and enters the
  same functional bring-up. Network publication uses an enumerator instance
  path instead of a PCI BDF. Already-owned candidates survive a rescan.
* Call **109**, `CIUKI_SYS_ISA_DEVICE`, is the next free number after 108
  (107 remains reserved for fx-cardbus). Its 1,600-byte copied read-only
  record exposes device/instance IDs, full ID lists, problem code, a compact
  Device Manager row and all 24 CM resource slots. Every field and constant
  has an ABI oracle row. Installed non-PCI devices join the ordinary device
  snapshot. This version does not write forced configurations or control a
  device.
* Device selection uses rank, date, version and actual installed-package
  enumeration order on full ties, including recursive bus devnodes. An
  adapter starting during a component release defers its component snapshot
  until the transaction ends, rather than reading a half-applied catalogue.
* Code 14 uses original English/Italian wording. VxD fixtures use
  `build/win98se/vxd` (or `CIUKI_WIN98SE_VXDS`), with an explicit original-media
  test skip when absent; the model tests still run.
* The ASCII-string exclusion needs at least two characters. Intel SDM Vol. 2
  **INS/INSB/INSW/INSD** and **ADD** explain why `6d 00` can be INSD followed
  by an ADD encoding rather than data; a relocated one-character sequence
  must not hide an instruction from patching.

At the Round 34 part-1 boundary, the following remained (the continuation
below records the subsequent changes): the write side of the Resources tab,
forced-configuration SYSTEM persistence and automatic-settings UI, the
non-PCI Device Manager control/update and Add New Hardware application
wiring, general multi-range ISA PnP activation (the existing enumerator's
single I/O/IRQ/DMA tuple is used and other tuples return an explicit activation
error), PnP BIOS calls, IrDA medium/runtime integration for `smcirda.sys`, the
NDIS 3.0 full-MAC engine/Windows 9x services, x87 mediated stores, and companion
transaction destination-file effects. No new hardware success is claimed.

### Round 34 continuation: protocol removal and x87 store transactions

The protocol upper edge now receives `NetEventQueryRemoveDevice` before the
lower device stack receives QUERY_REMOVE, and `NetEventCancelRemoveDevice`
when removal is cancelled. Each open retains its event and callback reference
until the handler returns and, if pended, `NdisCompletePnPEvent` arrives.
Completion inside the handler is supported. A protocol failure vetoes this
orderly removal; the cancellation pass still reaches the queried protocol.
NDIS 3 protocols without a PnP handler are skipped. The existing dispatch
watchdog contains a callback which never returns; a returned pending event has
no invented completion deadline. The bus IRP and its existing order resume
after the protocol pass. Sources: Microsoft's
[NDIS 5.1 NET_PNP_EVENT](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff559141(v=vs.85)),
[Removing a NIC](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/removing-a-nic),
and [ReactOS NdisCompletePnPEvent](https://doxygen.reactos.org/de/d01/network_2ndis_2ndis_2miniport_8c_source.html)
(the completion continues the bound-protocol pass).

The x87 store emulator stages FST/FSTP, FIST/FISTP, FBSTP, FNSTCW/FNSTSW,
FNSTENV/FNSAVE in either protected-mode environment format. FISTTP is served
only when CPUID reports SSE3. The processor evaluates the original task's
108-byte saved state and control word in `arch/x87_store.asm`, preserving the
caller's hardware FPU. No waiting instruction follows the foreign operation:
an exception newly raised by it stays pending in the staged state. Existing
pending exceptions on waiting forms dispatch #MF at the original EIP; FN
control forms remain nonwaiting. FIP/FCS/FOP/FDP/FDS refer to the foreign
instruction and operand, while control/environment stores preserve the
previous pointers. A complete PE write and flag-site check precede the
x87-only state import, which preserves the task's MXCSR/XMM area. A refused
write changes neither destination, registers nor saved x87 state. The build's
FPU audit admits only the exact opcodes of this assembly boundary's labels.

Primary source: [Intel SDM Vol. 2A](https://www.intel.la/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf),
FST/FSTP, FIST/FISTP/FISTTP, FBSTP, FSTCW/FNSTCW, FSTSW/FNSTSW,
FSTENV/FNSTENV, FSAVE/FNSAVE; Vol. 1 chapter 8 describes the saved state,
rounding and deferred exception model. Host CPU tests exercise rounding,
stack pops, pointers, both environment sizes, pending/unmasked exceptions
and atomic refusal; this is not original-driver runtime evidence.

ISA Device Manager records now include the manifest's full non-PCI key,
including devices with no installed driver. INF previews use the enumerator
ID lists and the non-PCI importer. Enable/Disable is routed through the kmod
worker using a CM device key, with the existing administrator check and
HWPROF persistence; the non-PCI package admission also respects that profile.
ISA DelService with STOPSERVICE now resolves the complete enumerator key and
runs the same halt/unload/fence path as PCI. A control transition refuses the
stop, and an absent or already stopped service reports not active. The
Resources write UI, general firmware activation and IrDA/full-MAC
runtime paths remain distinct work, not implied by these controls.

### Round 34 continuation: assigned ISA interrupt lines

The host connects every requested ISA interrupt against that line's CM
claim. Pending accounting, handler selection, disconnection and containment
retain the specific line; an arrival on a secondary line cannot call the
primary line's ISR. Simultaneous arrivals coalesce within the existing
dispatch deadline, with a separate registry resolution for each line.
IoConnectInterrupt uses its KINTERRUPT's SynchronizeIrql, including the
higher synchronization level required by a driver with several vectors.
NDIS miniports use the CM's latched/level mode. An exclusive ISA registration
with RequestIsr FALSE queues HandleInterrupt once, without an invented
MiniportISR call. An ISA fault masks every assigned line before detachment.

Sources: [Microsoft IoConnectInterrupt](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioconnectinterrupt),
the retained [ReactOS NDIS interrupt implementation](https://doxygen.reactos.org/dd/d5f/drivers_2network_2ndis_2ndis_2io_8c.html)
and its KeConnectInterrupt chain described above. Host tests exercise two
lines, independent pending claims, per-line callbacks, synchronization IRQL,
latched/exclusive registration, RequestIsr FALSE and fault detachment. They
are not physical interrupt or original-miniport execution evidence.


### Round 34 continuation: converted VxD control-flow preparation

Converted LE objects use the bounded direct-flow walker and mediated near
computed transfers/returns described in [the full-MAC boundary](ndis-fullmac-host.md).
The production loader prepares all 39 import-served original NIC entry/control
paths. Actual callback destinations are prepared before delivery; every other
converted byte is preserved except bound IAT entries. Authored host models
exercise later paths, flag/INS mediation, owner/generation checks and rollback;
original runtime and timing remain separate evidence. The NT PE sweep is
unchanged. No additional image profile, memory quota or hardware success is
introduced. The private register adapter is implemented, while the actual
System VM/socket owners and memory-space IOConfig conversion remain absent.

Part 8 adds same-privilege far CALL/JMP/RET mediation and descriptor-aware
computed operands, including GS selecting the actual flat data or 8 KiB
TIB descriptor. Kernel/null/uninstalled selectors, overflowing operands and
TIB-limit crossings fail before stack/register publication. The actual host
has flat CS/SS and no LDT; a foreign segmented VM still needs its own real
descriptor and execution owner. NT PE scanning is unchanged.

`vxd_backend.h` supplies the state/lease binding shared with the System VM
and PC Card owners. It reads a pinned owner's live PIC bases and PM vectors;
socket operations use a separately pinned insertion generation. Async client
revocation precedes release, and an undrained callback retains both owner
leases. Prepare and hot-load propagate the provider to all module images;
pre-entry rollback and host fencing revoke it. The caller must close the
binding after the host is fenced. These operations are host-tested with
owner models. They do not designate or create a System VM, implement the
socket's Win9x Card Services packet/client engine, or supply original-driver
execution evidence. See [the complete integration boundary](ndis-fullmac-host.md).

Part 9 joins the original VxD protocol service ABI to that binding engine:
3.10/4/5 reordered characteristics, ANSI names, Win9x open-block offsets,
request prefixes, packet/buffer conversion and original-packet completion.
An NT lower edge receives tracked runtime MDLs with PFNs; Win9x receive
views live through all packet returns. Both representations coexist in one
host. These paths have authored host fixtures; the actual System VM/socket
owners and original protocol execution remain separate integration work.

Part 10 requires a complete callable PM table and independent VM/socket drain.
The actual System VM owner, its virtual PIC and callable Win9x reflection
remain unimplemented; the native physical PIC is not a substitute.
Memory-space IOConfig allocations project to Win9x
ResType_Mem/MEM_DES, matching their existing native conflict/grant space;
no guessed IO_DES flag or truncated address is used. See the
[part-10 decision and CardBus interface](ndis-fullmac-host.md#part-10-system-vm-boundary-and-memory-space-resources).

## Round 34, part 16: native legacy client and PC Card attribute transfers

The native host now maps the designated System VM's control block, saved
client, legacy high/low aliases and sealed reflection entries before loading
an LE miniport. Dynamic init/exit receive the actual handle/client; an
already pinned PC Card backend acquires the VM without reacquiring its
socket. Retirement drains reflection before either owner is released.
The real V86 transition uses its own extended frame/TSS continuation, with
physical IRQ accounting shared with the existing trap dispatcher.

Default System VM vectors use 16-bit PM entry code. A trusted far-transfer
record preserves frame operand width independently of CS.D and SS.B;
16/32-bit frames, descriptor limits, revocation and timeout are covered by
host models. The complete native DOS/BIOS service environment, additional
client/nested-execution services and static VxD boot phases remain work.
No original-driver execution is implied. See
[the part-16 contract and sources](ndis-fullmac-host.md#part-16-native-system-vm-reflection-and-pc-card-attribute-memory).

The native NDIS PC Card attribute hook is now present. It transfers even
physical bytes as compacted offsets through the exact socket insertion and
its operations mutex, including bytes beyond the CIS tuple parser's 512-byte
region and transfers spanning memory windows. Non-PC-Card adapters still
return zero bytes. Physical IF is opened only inside the protected kernel
continuation, with the host generation rechecked on return. No donor byte
or sanitizer policy is changed.
