# ntdll export compatibility investigation

Research checked on 2026-12-16 before implementation. Directive:
`docs/directives/fx-gtantdll.md`.

The private boot capture establishes a successful ntdll module-handle lookup
followed by an oversized allocation. No procedure lookup is recorded between
them. API entry records cannot observe direct loads from an image, and the
oversized allocation's code window is absent. Neither temporal proximity nor
the different image base proves which ntdll property produced the size.

The register tuple is ordered EAX, EBX, ECX, EDX, ESI, EDI, EBP, ESP,
EFLAGS (the producer and `fx-gtaheap.md` agree). It therefore places the
heap handle in EDX and the requested size in EBX/ECX/ESI. The directive's
prose swaps EBX and EDX. Also, `0x6f8756d0` is 1,871,140,560 bytes. Neither
correction identifies the instruction that produced it.

## Sources and decision

- [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-edata-section-image-only):
  export names are sorted lexically; name ordinals are unbiased EAT indices;
  addresses are RVAs, with forwarders identified by the export directory's
  range. The tables need not be contiguous. These contracts do not prescribe
  XP ntdll's particular export RVA, image size, address or function bodies.
- [LLVM 23.1.5 COFF export writer](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.5/lld/COFF/DLL.cpp):
  the linker emits the directory and parallel export tables and sorts names.
  CiukiOS uses lld-link rather than a handwritten export-table builder.
  The local tool reports LLD 23.1.5, matching the configured major 23;
  its export-directory chunk does not request four-byte alignment.
- [Microsoft GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress):
  name lookup is case sensitive, ordinals occupy the low word, and success
  returns the exported address. Missing symbols return NULL with last error.
- [Wine 10.0 loader](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ntdll/loader.c)
  and [ReactOS loader](https://github.com/reactos/reactos/blob/master/dll/ntdll/ldr/ldrutils.c):
  named/ordinal lookup uses PE tables under loader serialization. Neither is
  an execution oracle for Microsoft's XP SP2/SP3 binary.
- [ReactOS syscall generator](https://github.com/reactos/reactos/blob/master/sdk/include/asm/syscalls.inc)
  and [ntdll specification](https://github.com/reactos/reactos/blob/master/dll/ntdll/def/ntdll.spec):
  the i386 NT syscall form and Nt/Zw aliasing differ from CiukiOS's C service
  wrappers. This is a candidate dependency only; no such lookup or read is
  established by this capture. Adding guessed XP stubs would not be a fix.
- [Chappell's XP export history](https://www.geoffchappell.com/studies/windows/win32/ntdll/history/names51.htm)
  independently dates the three Ki*SystemCall exports to XP SP2 on x86.
  CiukiOS does not currently export them; their absence alone does not
  establish that this program looks them up or reads their bodies.
- [Macrovision's SafeDisc description](https://exatech.lu/wp-content/uploads/2017/services/safedisc.pdf):
  describes the signature, wrapper and anti-hacking mechanisms without
  specifying an ntdll field, export or allocation-size operand.
- [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices):
  DLL initialization runs with the loader lock. Added observations must use
  the existing resident, preallocated, drop-and-count path throughout.

The Wine bug pages 10273/27349 and the original SafeDisc FAQ were attempted
but inaccessible (bot challenge/unavailable page). They supply no new
verified claim here. Earlier repository research remains in
`docs/validation/fx-safedisc.md`; it is not evidence that this failure has
the same cause as another title's prologue check.
Wine's indexed [0.9.59 announcement](https://www.winehq.org/announce/0.9.59)
and [1.5.0 release record](https://list.winehq.org/hyperkitty/list/wine-releases%40list.winehq.org/message/M27M7ZVEH22GVHLUUG2RZZ5242TXYDDM/)
do identify earlier SafeDisc export/prologue compatibility problems. They
do not document this allocation operand. The read-only Windows 98 Resource
Kit, `wrkc25_1.htm:22–24`, discusses 32-bit heaps, not NT ntdll's layout;
its System VM description at lines 29–30 must not be used as an XP oracle.

Decision: retain the actual image, placement, exports, allocator and API
answers until an observed operand establishes a discrepancy. Add bounded
procedure-lookup completions (module basename, sanitized export name or
ordinal, result, status, last error and caller address). Capture from the
loader's private name copy; never inspect application buffers again or
dump image/function/heap bytes. Keep them in the existing lookup tail,
whose shared `module_dropped` counter includes cold and overwritten records.
Host checks audit the actual linked ntdll export tables and compare direct
PE lookup with the production loader. This establishes format and lookup
consistency, not binary equivalence to XP or a successful game launch.

## Host evidence

All 146 exports of the linked ntdll have sorted names and valid parallel
ordinal/EAT entries; direct PE, named and ordinal lookup agree. The HEAD
reconstruction also passes with an unaligned export directory (RVA 4f525,
versus the capture's 4f519); it is not asserted to be the exact trial DLL.
Both new observation regressions fail against HEAD's production sources.
The final 14 protection/diagnostic/collector checks and strict canonical
i686 compilation pass. Ordinal symbols include their decimal value so the
existing collector preserves them; its policy is unchanged.

H0 loader, shim, heap and optical gates pass. Broad kernel32/kernel-loader
and NT-device runs expose unavailable i386 execution/LeakSanitizer, two
unqualified upper-cache prerequisites and an unchanged GDI lock fixture
compile failure. They are not reported as full-suite passes. Exact commands,
results, exceptions and unrestricted reruns are in the local
`build/codex/gtantdll-report.md`. No causal behavior correction or original-disc
launch has been qualified.

Direct image reads remain invisible to these API completions. A further
lead-directed observation of read addresses, or an XP comparison trace of
the same requests, may still be necessary. Do not infer a root cause from
an absence of procedure-lookup records when drops are nonzero.

## Round 2 — XP x86 loader audit

Research checked on 2026-12-16 before implementation. This comparison targets
the 32-bit NT 5.1 SP2/SP3 layouts visible through FS. The sources are
[Chappell on the PEB](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/pebteb/peb/index.htm),
[PEB_LDR_DATA](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/ntpsapi_x/peb_ldr_data.htm)
and [LDR_DATA_TABLE_ENTRY](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/ntldr/ldr_data_table_entry.htm),
the [SP2 type listing](https://msdn.mirt.net/winxpsp2_x86.html) and SP3 symbol
layouts for the [PEB](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_PEB)
and [TEB](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_TEB).
[Microsoft's public loader definition](https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-peb_ldr_data)
exposes only selected fields. The following tables use hex byte offsets and
hex widths, grouped by consecutive fields. All unmarked scalar widths are 4.
A list node has Flink at +0 and Blink at +4. Each counted Unicode string has
Length at +0 (2), MaximumLength at +2 (2) and Buffer at +4 (4).

| PEB_LDR_DATA, 28 bytes | SP2/SP3 field and width | Earlier CiukiOS |
|---|---|---|
| 00, 04, 05, 08 | Length, Initialized (1), padding (3), SsHandle | Length 24, otherwise aligned |
| 0c, 14, 1c | InLoadOrderModuleList, InMemoryOrderModuleList, InInitializationOrderModuleList (8 each) | Offsets match, embedded in static loader |
| 24 | EntryInProgress | Missing. NULL outside a manifest probe |

| LDR_DATA_TABLE_ENTRY, 50 bytes | SP2/SP3 field and width | Earlier CiukiOS |
|---|---|---|
| 00, 08, 10 | InLoadOrderLinks, InMemoryOrderLinks, InInitializationOrderLinks (8 each) | Correct offsets, different membership |
| 18, 1c, 20 | DllBase (actual mapping), EntryPoint, SizeOfImage (matches NT+50) | Zero entry RVA incorrectly gave base |
| 24, 2c | FullDllName, BaseDllName (8 each) | Both present |
| 34, 38, 3a | Flags, LoadCount (2), TlsIndex (2) | Flags zero, external count only, internal TLS slot exposed |
| 3c, 40 | HashLinks (8), aliases SectionPointer and CheckSum | Path storage |
| 44 | TimeDateStamp, alias LoadedImports | Path storage |
| 48, 4c | EntryPointActivationContext, PatchInformation | Path storage. NULL when unused |

| PEB, 210 bytes | Fields in order |
|---|---|
| 00–03 | InheritedAddressSpace, ReadImageFileExecOptions, BeingDebugged, SpareBool (1 each) |
| 04, 08, 0c, 10, 14, 18, 1c | Mutant, ImageBaseAddress, Ldr, ProcessParameters, SubSystemData, ProcessHeap, FastPebLock |
| 20, 24, 28, 2c, 30, 34, 38 | FastPebLockRoutine, FastPebUnlockRoutine, EnvironmentUpdateCount, KernelCallbackTable, SystemReserved, AtlThunkSListPtr32, FreeList |
| 3c, 40, 44 | TlsExpansionCounter, TlsBitmap, TlsBitmapBits (8) |
| 4c, 50, 54, 58, 5c, 60 | ReadOnlySharedMemoryBase, ReadOnlySharedMemoryHeap, ReadOnlyStaticServerData, AnsiCodePageData, OemCodePageData, UnicodeCaseTableData |
| 64, 68, 6c, 70 | NumberOfProcessors, NtGlobalFlag, padding, CriticalSectionTimeout (8) |
| 78, 7c, 80, 84 | HeapSegmentReserve, HeapSegmentCommit, HeapDeCommitTotalFreeThreshold, HeapDeCommitFreeBlockThreshold |
| 88, 8c, 90 | NumberOfHeaps, MaximumNumberOfHeaps, ProcessHeaps |
| 94, 98, 9c, a0 | GdiSharedHandleTable, ProcessStarterHelper, GdiDCAttributeList, LoaderLock |
| a4, a8, ac, ae, b0 | OSMajorVersion, OSMinorVersion, OSBuildNumber (2), OSCSDVersion (2), OSPlatformId |
| b4, b8, bc, c0, c4 | ImageSubsystem, ImageSubsystemMajorVersion, ImageSubsystemMinorVersion, ImageProcessAffinityMask, GdiHandleBuffer (88) |
| 14c, 150, 154, 1d4 | PostProcessInitRoutine, TlsExpansionBitmap, TlsExpansionBitmapBits (80), SessionId |
| 1d8, 1e0, 1e8, 1ec, 1f0 | AppCompatFlags (8), AppCompatFlagsUser (8), pShimData, AppCompatInfo, CSDVersion (8) |
| 1f8, 1fc, 200, 204, 208, 20c | ActivationContextData, ProcessAssemblyStorageMap, SystemDefaultActivationContextData, SystemAssemblyMap, MinimumStackCommit, end padding |

The old SDK stopped at 20. The kernel already allocates a zeroed page,
sets +08 and +10 and selects +a4..b3 by personality. Keep these version
choices. Unimplemented subsystems retain reserved zero storage. CiukiOS uses
SubSystemData for its bootstrap endpoints and a recursive lock for both
loader and PEB users. Publish the loader lock and actual subsystem fields.

| TEB, fb8 bytes | Fields in order |
|---|---|
| 00, 04, 08, 0c, 10, 14, 18 | NT_TIB ExceptionList, StackBase, StackLimit, SubSystemTib, FiberData/Version, ArbitraryUserPointer, Self |
| 1c, 20, 24, 28, 2c, 30, 34, 38 | EnvironmentPointer, ClientId process and thread, ActiveRpcHandle, ThreadLocalStoragePointer, ProcessEnvironmentBlock, LastErrorValue, CountOfOwnedCriticalSections |
| 3c, 40, 44, ac, c0, c4, c8, cc | CsrClientThread, Win32ThreadInfo, User32Reserved (68), UserReserved (14), WOW32Reserved, CurrentLocale, FpSoftwareStatusRegister, SystemReserved1 (d8) |
| 1a4, 1a8, 1bc, 1d4 | ExceptionCode, ActivationContextStack (14), SpareBytes1 (18), GdiTebBatch (4e0) |
| 6b4, 6bc, 6c0, 6c4, 6c8, 6cc | RealClientId (8), GdiCachedProcessHandle, GdiClientPID, GdiClientTID, GdiThreadLocalInfo, Win32ClientInfo (f8) |
| 7c4, b68, bdc, be0, be4, be8, bec, bf0 | glDispatchTable (3a4), glReserved1 (74), glReserved2, glSectionInfo, glSection, glTable, glCurrentRC, glContext |
| bf4, bf8, c00, e0a, e0c, e10 | LastStatusValue, StaticUnicodeString (8), StaticUnicodeBuffer (20a), padding (2), DeallocationStack, TlsSlots (100) |
| f10, f18, f1c, f20, f28, f2c | TlsLinks (8), Vdm, ReservedForNtRpc, DbgSsReserved (8), HardErrorsAreDisabled, Instrumentation (40) |
| f6c, f70, f74–f77 | WinSockData, GdiBatchCount, InDbgPrint, FreeStackOnTermination, HasFiberData, IdealProcessor (last four 1 each) |
| f78, f7c, f80, f84, f88, f94 | Spare3, ReservedForPerf, ReservedForOle, WaitingOnLoaderLock, Wx86Thread (c), TlsExpansionSlots |
| f98, f9c, fa0, fa4, fa8, fac, fb0, fb4, fb5 | ImpersonationLocale, IsImpersonating, NlsCache, pShimData, HeapVirtualAffinity, CurrentTransactionHandle, ActiveFrame, SafeThunkCall (1), BooleanSpare (3) |

The TEB links already agree. The kernel writes the first 38 bytes at thread
creation, the loader installs the TLS vector at 2c. Other NT fields have
their own storage or reserved ranges. Keep the private extension at 1000
within the 2000-byte allocation and the existing FS selector.

### Ownership, order and mapping decision

[Windows Internals, fourth edition, ch. 6, Process Internals](https://flylib.com/books/en/4.491.1.51/3/)
describes the user PEB and the heap vector immediately following it.
The [debugger example](https://flylib.com/books/en/4.491.1.51/1/) shows the
image, ntdll, kernel32 sequence. [ReactOS process setup](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/mm/ARM3/procsup.c)
derives capacity from page remainder. Use (1000 − 210) / 4 = 892 decimal
initial slots in a target process. Update the vector from the actual
[Wine 10 heap enumeration](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
at RTL create/destroy, including direct callers. Keep the existing allocator
and [heap API](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-getprocessheaps).

[ReactOS initialization](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/ldr/ldrinit.c),
[loader insertion](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/ldr/ldrutils.c),
[hash definition](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/include/ntdllp.h),
[flag masks](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/ndk/ldrtypes.h)
and the [Wine 10 loader](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/loader.c)
support the following model. Chappell dates static PebLdr to 5.2. Use
process-heap storage for 5.1 list heads and records, independent of fixed
addresses. Keep internal TLS slots private and mark static TLS in the entry.

| List | Before | XP model |
|---|---|---|
| Load | ntdll, EXE, imports, kernel32 when demanded | EXE, ntdll, kernel32, remaining mappings in discovery order |
| Memory | Same sequence as load | Same as load, independent of ascending base |
| Initialization | Completed callbacks including EXE | ntdll first, then DLLs in dependency order, no EXE |
| Hash | None | 32 circular buckets by folded first character |
| Datafile | Omitted | Omitted from all four |

[Microsoft PE/COFF](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
defines ImageBase as preferred. Round 3 supersedes the earlier decision to
normalize the live header. Keep the file preference in pe.preferred and in
the mapped header. Compare the complete headers with the input in the host
model. Use the COFF timestamp, mapped base, image size and nullable entry RVA for the
loader entry. Preserve directory order and the actual build's exports.

| Structure and relative offsets | PE32 fields in order |
|---|---|
| DOS 00–1a (2 each) | e_magic, e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc, e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno |
| DOS 1c, 24, 26, 28, 3c | e_res (8), e_oemid (2), e_oeminfo (2), e_res2 (14), e_lfanew |
| NT 00, 04, 06, 08 | Signature, Machine (2), NumberOfSections (2), TimeDateStamp |
| NT 0c, 10, 14, 16 | PointerToSymbolTable, NumberOfSymbols, SizeOfOptionalHeader (2), Characteristics (2) |
| NT 18, 1a, 1b, 1c, 20, 24 | Magic (2), MajorLinkerVersion (1), MinorLinkerVersion (1), SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData |
| NT 28, 2c, 30, 34, 38, 3c | AddressOfEntryPoint, BaseOfCode, BaseOfData, ImageBase (preferred even after relocation), SectionAlignment, FileAlignment |
| NT 40–4a (2 each) | MajorOperatingSystemVersion, MinorOperatingSystemVersion, MajorImageVersion, MinorImageVersion, MajorSubsystemVersion, MinorSubsystemVersion |
| NT 4c, 50, 54, 58, 5c, 5e | Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum, Subsystem (2), DllCharacteristics (2) |
| NT 60, 64, 68, 6c, 70, 74 | SizeOfStackReserve, SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit, LoaderFlags, NumberOfRvaAndSizes |
| NT 78 + 8 × index | VirtualAddress (file offset for certificates), Size at +4. Export, import, resource, exception, certificate, relocation, debug, architecture, global pointer, TLS, load configuration, bound import, IAT, delay import, CLR, reserved |
| Section 00, 08, 0c, 10, 14 | Name (8), VirtualSize, VirtualAddress, SizeOfRawData, PointerToRawData |
| Section 18, 1c, 20, 22, 24 | PointerToRelocations, PointerToLinenumbers, NumberOfRelocations (2), NumberOfLinenumbers (2), Characteristics |

DOS occupies 40 bytes. NT starts at image + e_lfanew, after the variable
stub. Signature and COFF together occupy 18 bytes. The PE32 optional header
is e0 bytes with all 10 hex directories. The section table starts at
NT + 18 + SizeOfOptionalHeader, with 28 bytes per section. The diagnostic
reports header offsets from the **image base**, including for NT fields.

[Platform paging and invalidation, Intel SDM vol. 3A, ch. 4 and #PF](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
provide a way to sample first accesses from CR2 without reading an instruction
or exposing a hardware debug register. Restrict temporary U/S changes to
resident RAM for the returning thread, restore before ordinary kernel work
on this UP kernel and exclude writes, execution and nonmatching offsets.
Use a bounded sample with deferred output. A hit identifies an access.
Absence cannot establish that the caller did no further reads on that page.
The read-only Windows 98 Resource Kit, wrkc25_1.htm lines 22–30, discusses
32-bit heaps and the System VM. Its architecture chapters contain no XP
PEB/TEB layout and supply no NT offsets.

### Round 2 observation and evidence

Only a protected trace with a successful ntdll handle completion opens a
window. The last matching completion selects the thread. At its final
user return, read resident metadata and temporarily clear U/S in eligible
data PTEs. Restore the original permissions at the next user trap before
dispatch or scheduling, preserving hardware A/D updates. The watchdog NMI
has a separate return path. A synthetic protection fault retries with the
touched page accessible. A genuine fault still goes to its regular handler.
Cold, executable and guarded pages are excluded. No single stepping, code
inspection, user debug registers, page-in, pins, allocation or log I/O are
needed for sampling.

The limits per window are 64 modules, 144 pages, eight user execution
intervals, 32 synthetic faults and 32 ticks. One page can yield only its
first access in an interval. An unrelated access, a write or an instruction
fetch can consume it. A hit can also come from the runtime itself. A miss
cannot exclude a direct read. After a failed HeapAlloc on the same thread
the latest completed sample is frozen for the normal checkpoint or exit
budget. Match `event=loader-window` by `lookup_seq` and `failure_seq`.
Each `event=loader-read` records `structure` and hexadecimal byte `offset`
with thread and lookup correlation. For example, `NTDLL_ENTRY` at
`00000044` denotes the timestamp slot. No loaded value or instruction is
reported. The window counter `missed` covers observed exclusions and
limits, and cannot count further accesses to an already touched page.

The host walk checks both initial registration paths, forward and reverse
links, heap ownership, header agreement, TLS, hash collisions, failed
attach, datafile omission and unload. Heap tests compare the PEB vector
with RTL through growth at 893 heaps and back to one. The kernel fixture
checks resident-only capture, retry, unrelated traps, guard preservation,
budget exhaustion, cancellation and deferred output. Collection preserves
the records with the generated schema. These are host observations. No
original-disc result or causal explanation of the allocation follows yet.
The local Round 2 report lists exact commands and unexecuted gates.

## Round 3 — Relocation, heap publication and loader sampling

[Microsoft PE/COFF](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#optional-header-windows-specific-fields-image-only)
defines PE32 ImageBase at optional header +1c as the preferred address.
[ReactOS LdrRelocateImageWithBias](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/rtl/image.c)
and [Wine 10.0 perform_relocations](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/loader.c)
compute a delta from it and apply the relocation blocks. Wine's separate
[dynamic-base mapper](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/virtual.c)
can change ImageBase. The XP collision model follows the ordinary loaders.
The SDK and cached section paths both used to write the live base. DllBase
now names the mapping and the entry takes SizeOfImage from the PE header.
W32_LDR_IMAGE reports completed fixups with the output-only flag
W32_LDR_RELOCATED (0x10) on both new and reused variants. The 40-byte
record keeps its layout. The SDK sets pe.base before TLS validation only
when the flag is present. A rejected relocation block can still produce
an unrelocated view for SDK validation. Merely landing away from the
preferred address cannot establish completion.

[Wine 10.0 heap.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
uses the process heap critical section for insertion, removal and
enumeration. An undersized enumeration leaves the destination untouched.
[Microsoft critical sections](https://learn.microsoft.com/en-us/windows/win32/sync/critical-section-objects)
support recursive acquisition. Hold that same lock across the Wine operation,
PEB publication and any failed-growth rollback. The loader creates the
first heap during single-threaded startup. Compare the committed vector
with [GetProcessHeaps](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-getprocessheaps)
under serialization or after workers quiesce.

[ReactOS process initialization](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/ldr/ldrinit.c)
publishes the loader critical section in the PEB. The
[XP SP2 x86 types](https://msdn.mirt.net/winxpsp2_x86.html) place LoaderLock
at PEB+a0 and OwningThread at critical section +0c. CiukiOS publishes
the lock in the static ntdll loader and uses a thread ID as its owner.
Check the resident owner on every arm, including retries, before walking
or reusing any ranges. Skip foreign owners and unknown lock state without
waiting. The [Microsoft DLL guidance](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
also explains why callbacks can run with the calling thread owning the lock.

### Round 3 host evidence

The new tests reproduced all three findings on the Round 2 implementation.
After the fixes the following checks pass on the native host.

| Case | Result |
|---|---|
| Ordinary and cached collision | Complete fixture headers match the source, including ImageBase 10000000 at DllBase 00150000. The HIGHLOW target and TLS pointers receive one delta. Two collisions reuse one cache variant. Both corpus paths pass 137/137. |
| Cache state and pressure | The kernel rejects the output bit on input and leaves it clear for a rejected block. An 840-page clone survives a commitment wait. A clean header is evicted and reread with the preferred value while the dirty fixup page stays resident. |
| Heap growth failure | A VM reservation ceiling forces vector growth to fail at heap 893. A second thread destroys a live heap at the first full unlock after failure for 64 rounds. Three threads then race for the final slot for 64 rounds. The vector, count and cleared tail match RTL after each round. Normal growth to 893 and teardown to one still pass. |
| Interrupted loader updates | A foreign owner prevents a walk between insertion stores and prevents a retry between removal stores. No sampled PTEs remain. The current owner can sample, a completed removal refreshes the ranges, and a cold lock consumes a miss without page-in. |

These are host results. The local Round 3 report lists the exact commands
and deferred i386 and leak checks. No hardware launch or cause of the
oversized allocation has been established.

## Round 4 — Direct PE reads and the XP x86 native interface

The boot 181 observation at image offset zero establishes one access.
The Round 3 sampler unmasked a touched page for the rest of the interval.
Its single recorded miss says nothing about the number of further reads
of the same page. A failed image lookup remains a hypothesis.

### Sources and decision before implementation

* [NirSoft's 5.1.2600.5512 inventory](https://xpdll.nirsoft.net/ntdll_dll.html)
  supplies the 1,315 named exports and four section descriptions.
  [Chappell's XP history](https://www.geoffchappell.com/studies/windows/win32/ntdll/history/names51.htm)
  dates the three Ki system call exports to SP2.
  [The data export history](https://www.geoffchappell.com/studies/windows/win32/ntdll/history/names350.htm)
  and [Wine locale globals](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/locale.c)
  distinguish the floating-point marker and the three NLS globals.
  Use the SP3 names as the audit baseline. The list alone does not give
  SP2 ordinals or a byte-for-byte XP EAT.
* [J. Jurczyk's x86 service table](https://github.com/j00ru/windows-syscalls/blob/master/x86/json/nt-per-system.json)
  has identical XP SP2 and SP3 rows for IDs 0 through 283.
  [ReactOS ntdll.spec](https://raw.githubusercontent.com/reactos/reactos/master/dll/ntdll/def/ntdll.spec)
  and [Wine's i386 argument sizes](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/ntsyscalls.h)
  describe stack cleanup. Count an int64 as two words. NtCurrentTeb is
  a user helper. Each native service has both Nt and Zw spellings.
* [Wine 10 ntdll.spec](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/ntdll.spec),
  [signal_i386.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/signal_i386.c)
  and [asm.h](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/include/wine/asm.h)
  separate entry veneers from dispatch. The ordinary non-PIC i386 macro
  calls a helper in EDX and the PE NtQueryInformationProcess wrapper uses
  FS+c0. Wine's IDs and bytes are unsuitable as an XP oracle. Use the
  [ReactOS i386 user stub](https://raw.githubusercontent.com/reactos/reactos/master/sdk/include/asm/syscalls.inc)
  and [SP3 shared page](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_KUSER_SHARED_DATA)
  for XP's indirect call through 7ffe0300. Keep CiukiOS privilege crossings
  on the existing copied-record transport.
* [PE/COFF](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-edata-section-image-only)
  defines image-relative tables, sorted names, unbiased EAT indices and
  forwarder ranges. [Intel SDM volumes 3A and 3B](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
  describe page protection, CR2 and single-step exceptions. Re-arm after
  the retried load. Preserve the caller's own TF and debug exceptions.
  Keep metadata access resident-only. Never decode the faulting instruction.
* [NT memory query](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-ntqueryvirtualmemory),
  [Wine memory services](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/virtual.c),
  [wait and counter services](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/unix/sync.c)
  and [PE lookups](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/loader.c)
  inform the additions over existing VM, wait, clock and loader services.
  The Windows 98 Resource Kit wrkc25_1.htm lines 22–30 describes Win9x
  heaps and the System VM and supplies no NT service table.

The integration-head host link has 146 exports, including 101 XP names.
Its 14 native services and three Zw aliases lead straight to C bodies.
NtClose starts with a frame setup. Both shared call slots are zero.
Keep extra runtime imports and existing ordinals. Avoid introducing false
positives for optional APIs by exporting only callable implementations.
The comparison below tracks missing names separately from kind changes.

The object service already holds the old semaphore count and knows the
recursion depth and event state. Return the prior value inside that
same typed operation. Follow ReactOS
[event](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ex/event.c),
[mutant](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ex/mutant.c)
and [semaphore](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/ex/sem.c)
for optional outputs, type checking and signed counts. Keep untyped Win32
requests unchanged. For standalone RTL exports use the existing
division, string and bitmap primitives with the x86 ABI in Wine's spec.
See Wine [strings](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/rtlstr.c),
[CRT](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/string.c),
[time](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/time.c),
[RTL](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/rtl.c)
and ReactOS [bitmaps](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/rtl/bitmap.c)
and [large integers](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/rtl/largeint.c).

### Revision after locating the XP SP2 ordinal table

[WinExports, NT 5.1 x86 column](https://winexports.info/dlls/ntdll_dll/)
identifies build 5.1.2600.2180. Its 1,315 names match the SP3 inventory
exactly. All ordinals from 1 through 1,315 occur once. No forwarded export is
marked. This resolves the earlier SP2 name and ordinal uncertainty. The
SP3 name list does not independently verify ordinals. Adopt the XP SP2
ordinals, including NtClose at 111 and ZwClose at 921. This supersedes
the initial decision to keep the incidental CiukiOS numbering. The old
four-DLL host core imports ntdll 87 times by name and zero times by
ordinal. The kernel selects CiukiProcessStart by name. Reserve slots above
1,315 for non-XP names. Leave gaps empty and check every gap against the
image so that an absent service cannot resolve to a different routine.
Old binaries using CiukiOS-specific ordinal imports require revalidation.

With explicit ordinal gaps, lld starts the EAT at the lowest assigned
slot (41 here). For the XP index convention use the linker's
[__ImageBase](https://raw.githubusercontent.com/llvm/llvm-project/main/lld/COFF/Driver.cpp)
at 1 with [NONAME and PRIVATE](https://learn.microsoft.com/en-us/cpp/build/reference/exports).
Its relative address is zero, the PE encoding of an empty slot. The
minimal host link yielded base 1, an empty slot at 1 and only the
assigned test export at 78. Require a zero RVA at 1 and no extra name in
the production DLL. Remove this reservation when providing XP's real
PropertyLengthAsVariant.

### Export comparison

The [complete per-name comparison](../../tests/host/win32/xp_ntdll.tsv)
is part of this table. It contains every XP name, kind, service ID and
stack byte count where applicable, XP SP2 ordinal and linked CiukiOS
ordinal. The last column is `-` for **each missing name**. For a plain
list use `awk '!/^#/ && $6=="-" {print $1}' tests/host/win32/xp_ntdll.tsv`.
All numbers in this inventory are decimal. The category “Other”
includes NtCurrentTeb, Ki, CRT, data and miscellaneous exports.

| Family | XP names | Before | Round 4 | Missing |
| --- | ---: | ---: | ---: | ---: |
| Nt and Zw service entries | 568 | 17 | 58 | 510 |
| Rtl | 526 | 62 | 127 | 399 |
| Ldr | 35 | 11 | 12 | 23 |
| Csr | 15 | 0 | 0 | 15 |
| Dbg | 18 | 0 | 0 | 18 |
| Other | 153 | 11 | 92 | 61 |
| Total on XP | 1315 | 101 | 289 | 1026 |
| Additional CiukiOS names | 0 | 45 | 45 | — |

The four XP data exports were absent before. NlsAnsiCodePage (83),
NlsMbCodePageTag (84), NlsMbOemCodePageTag (85) and _fltused (1202)
resolve to writable data. The other 285 shared XP names resolve to code.
There are no forwarders and no identified kind mismatches among shared
names. The classification comes from the source audit above, not an
inspection of raw XP bytes. The local PE has 334 names and all 146 old
names survive. All 146 old ordinal assignments change. The 45 extras
occupy 1316–1360.

### Entry comparison

Before this change even NtClose started with `55 89 e5` (C frame setup).
For every supported pair, both names now point to the same entry.
The linked bytes are `b8 <service:u32> ba 00 03 fe 7f ff 12 c2 <pop:u16>`
in little endian. For example NtClose is service 25, EAT ordinal 111
and pops four bytes. Ordinal, zero-based name index and service ID are
different numbers. The 255 other service pairs have empty slots. There
are no placeholder exports for them.

| Suffix | Nt ordinal | Zw ordinal | XP service | Pop bytes |
| --- | ---: | ---: | ---: | ---: |
| AllocateVirtualMemory | 103 | 913 | 17 | 24 |
| ClearEvent | 110 | 920 | 24 | 4 |
| Close | 111 | 921 | 25 | 4 |
| CreateKey | 127 | 937 | 41 | 28 |
| DelayExecution | 147 | 956 | 59 | 8 |
| DeleteKey | 151 | 960 | 63 | 4 |
| FlushInstructionCache | 166 | 975 | 78 | 12 |
| FlushWriteBuffer | 169 | 978 | 81 | 0 |
| FreeVirtualMemory | 171 | 980 | 83 | 16 |
| OpenKey | 207 | 1016 | 119 | 12 |
| ProtectVirtualMemory | 226 | 1035 | 137 | 20 |
| PulseEvent | 227 | 1036 | 138 | 8 |
| QueryDefaultUILanguage | 233 | 1042 | 144 | 4 |
| QueryInformationFile | 240 | 1049 | 151 | 20 |
| QueryInformationProcess | 243 | 1052 | 154 | 20 |
| QueryInstallUILanguage | 246 | 1055 | 157 | 4 |
| QueryPerformanceCounter | 254 | 1063 | 165 | 8 |
| QuerySystemInformation | 263 | 1072 | 173 | 16 |
| QuerySystemTime | 264 | 1073 | 174 | 4 |
| QueryVirtualMemory | 268 | 1077 | 178 | 24 |
| ReleaseMutant | 279 | 1088 | 188 | 8 |
| ReleaseSemaphore | 280 | 1089 | 189 | 12 |
| ResetEvent | 293 | 1102 | 202 | 8 |
| SetEvent | 310 | 1119 | 219 | 8 |
| SetInformationThread | 320 | 1129 | 229 | 16 |
| SignalAndWaitForSingleObject | 341 | 1150 | 250 | 16 |
| WaitForMultipleObjects | 362 | 1171 | 270 | 20 |
| WaitForSingleObject | 363 | 1172 | 271 | 12 |
| YieldExecution | 370 | 1179 | 278 | 0 |

KUSER.SystemCall and SystemCallReturn point into the fixed ntdll at
`70001000` and `70001010`. The user-mode gateway bounds the ID, looks
up the internal stdcall implementation and copies arguments in reverse
push order. The implementation pops its copy. The entry pops the original
arguments. The 284-entry dispatch vector contains zeros for unsupported
IDs. The existing private CiukiOS gate and kernel transport remain in
use. This requires a matching kernel, builtin and host adapters. Caching
an older builtin store or using the new PE with an older kernel is unsafe.

### Mapped PE32 comparison

The two local columns are host links of the production sources. Addresses
and sizes below are hexadecimal. Boot 181 reported 5063b for the prior
directory RVA. The independently linked baseline reports 50649. The small
link difference does not establish a parser failure.

| Property | XP x86 | Integration head | Round 4 |
| --- | --- | --- | --- |
| Machine and optional magic | 14c, 10b | 14c, 10b | 14c, 10b |
| Preferred base | 7c900000 per directive | 70000000 | 70000000, fixed builtin reservation |
| e_lfanew, SizeOfHeaders | unverified | 78, 400 | 78, 400 |
| SizeOfImage | unverified | 78000 | 7f000 |
| Section and file alignment | section RVAs and raw lengths consistent with 1000 and 200 | 1000 and 200 | 1000 and 200 |
| .text | 1000 RX code | 1000, 60000020 | 1000, 60000020 |
| .rdata | absent | 39000, 40000040 | merged into .text |
| .data | 7b000 RW | 52000, c0000040 | 59000, c0000040 |
| .rsrc | 80000 R | 75000, 40000040 | 7c000, 40000040 |
| .reloc | ac000 R discardable | 76000, 42000040 | 7d000, 42000040 |
| Directory RVA and size | raw values unverified | 50649, 108d | 3d000, 3357 |
| EAT base, slots / names (decimal) | 1, 1315 / 1315 | 1, 146 / 146 | 1, 1360 / 334 |
| Names | PE lexical order | sorted | sorted, every named and numbered lookup agrees |

The final EAT, pointer table and name ordinals start at RVAs 3d032,
3e572 and 3eaaa. The linker puts the DLL name ahead of the arrays.
A page boundary separates the directory from instructions for sampling.
The table RVAs inside the directory need not themselves be page aligned.
The build checks table spans and gateway positions. The host PE walk
starts at MZ, follows e_lfanew, the PE signature and optional header
directory, finds both Close names and checks their entry bytes. It also
checks that the first ordinal hole cannot bind.

### Reading the next trace

Match the thread, `lookup_seq` and `failure_seq` in
`event=loader-window`. Small captures use `event=loader-read` with
`structure`, byte `offset` in hexadecimal and decimal `index` where
applicable. For larger captures `event=loader-batch` packs up to eight
hits per line. Read only the first `count` pairs in the colon-separated
hexadecimal field `reads`. Word one holds the kind in the top 16 bits
and the zero-based index in the low 16 bits. Word two is the byte
offset. Unused pairs are zero. No names, values, instruction bytes or
user addresses are emitted by these events.

| Kind | Structure | Offset origin or index |
| ---: | --- | --- |
| 0–3 | PEB, PEB_LDR_DATA, LDR_ENTRY, NTDLL_ENTRY | structure start |
| 4–5 | PE_HEADER, NTDLL_HEADER | image start, including unclassified header padding |
| 6 | NTDLL_DOS | IMAGE_DOS_HEADER |
| 7 | NTDLL_NT | PE signature, including file and optional headers |
| 8 | NTDLL_SECTION | section index and byte within the 40-byte record |
| 9 | NTDLL_EXPORT | export directory start |
| 10 | NTDLL_EAT | EAT index and byte within the DWORD |
| 11 | NTDLL_NAMES | name pointer index and byte within the DWORD |
| 12 | NTDLL_ORDINALS | name pointer index and byte within the WORD |
| 13 | NTDLL_NAME | name pointer index and byte within its string |
| 14 | NTDLL_DLL_NAME | byte within the DLL name |

For example `000d0001:00000002` denotes byte two of string index one.
Resolve indices against the exact built DLL. The name pointer array
is sorted by spelling. The strings can occur in a different order in
memory, so the observer compares their resident RVAs without reading
their contents.

The observer temporarily clears U/S on eligible resident pages. For a
read of ntdll headers or exports it restores access, uses TF on the
retried instruction and re-arms after the resulting debug trap. Guest
single stepping and foreign LoaderLock ownership prevent arming. An IRQ
or a real fault restores permissions and removes a borrowed TF before
normal dispatch. Other loader structures retain first-touch sampling.
The window is limited to 64 modules, 160 pages, 256 ordinary returns,
8,192 synthetic faults, 256 ticks and 2,048 distinct tuples. The
directory limit is 64 KiB with at most 2,048 names. All storage belongs
to the preallocated ring. There is no waiting for a lock, instruction
decoding, paging in, pinning or logging in the sampling path.

`missed` counts sampling failures, unsafe intervals and exhausted
limits. `excluded` counts out-of-range touches, writes or possible
instruction fetches. A lost repeat opportunity also counts as a miss.
`dropped` reports replacement or truncation at output. A zero count is
evidence for the modeled accesses only. A page trap gives a faulting
address, so a second operand on that same page in the same instruction
can escape observation. No hardware trace proving completeness or a
causal connection to the oversized allocation is available.

### Round 4 host evidence and open checks

The linked export and ABI suite passed all three tests. The host
models passed 13 loader tests, 13 kernel loader tests, 15 kernel core
tests, eight protection checks, seven diagnostics tests, 24 log filter
tests, three prologue checks, four heap observation checks, two shim
checks, five NT device checks and 27 optical tests. Both 137-image
corpus passes, the native heap comparison (120,000 operations) and the
publication rollback stress passed. The ABI oracle passed 5,692 checks
using the native fixed-width fallback. API and log schema checks passed.

The diagnostic model recorded 11 distinct tuples for the PE walk,
301 offsets from the same page in a single ordinary interval and
zero misses in both cases. The full 2,048-entry sample fit the
512-line checkpoint. A forced three-line budget emitted eight entries
and reported the other 2,040 as dropped. The output omitted test name
strings. The restricted kernel32 selection had 24 passes, 11 deferred
or split tests and the existing GDI lock fixture compile error assigned
to fx-hostsweep. LeakSanitizer, i386 executions, qualified upper provider
checks and the next physical trial remain with the lead. The complete XP
surface is still outstanding. The worktree report
`build/codex/gtantdll2-report.md` lists commands, results and reruns.

## Round 5 — same-page reads and native parameter order

The Round 4 retry opens a page until the next trap. CR2 alone identifies
only one access. [Intel SDM volume 2, CMPS and REP](https://cdrdv2-public.intel.com/782156/325383-sdm-vol-2abcd.pdf#page=306)
defines two source addresses, DS:ESI and ES:EDI in the flat 32-bit case.
The indices advance or retreat by the operand width. The repeat count
decreases per iteration and comparison can stop early. See also
[Intel SDM volume 3, #PF and #DB](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html).
Decode only resident instruction prefixes and opcodes during the existing
window. Count known single reads once, account for both same-page CMPS
starts and check progress at the borrowed step for repeated comparisons.
Do not extrapolate a string length from the initial count. Uncertain
observations increment `missed`. Keep the existing offset-only output.

[ReactOS virtual.c](https://github.com/reactos/reactos/blob/master/ntoskrnl/mm/ARM3/virtual.c#L2906)
checks base, size and previous protection for writing before changing the
mapping. Round 4 checked only the third for writing. Apply the same rule
to allocation and free, including release with a zero size. Use guarded
copies for the final results because access can change after a probe,
as described in [Microsoft's historical ProbeForWrite contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-probeforwrite).
Check all destinations before publishing the first result or issuing a
mutating request. The related ReactOS paths cover
[counter and frequency](https://github.com/reactos/reactos/blob/master/ntoskrnl/ex/profile.c#L259),
[file status and output](https://github.com/reactos/reactos/blob/master/ntoskrnl/io/iomgr/iofunc.c#L2156),
[key handles and disposition](https://github.com/reactos/reactos/blob/master/ntoskrnl/config/ntapi.c#L255),
[language IDs](https://github.com/reactos/reactos/blob/master/ntoskrnl/ex/locale.c#L567)
and [capturing the wait set](https://github.com/reactos/reactos/blob/master/ntoskrnl/ob/obwait.c#L87).
The shared event, mutant and semaphore helper already probes the optional
previous value before dispatch.

### Reading a Round 5 trace

The Round 4 kind and index table still applies. After the borrowed step
all successfully sampled metadata pages are eligible again, including
the loader entry pages. An unavailable page stays excluded until the
next ordinary interval. The limits on ticks, intervals, faults, pages
and distinct tuples are unchanged. Only the instruction opcode and
prefixes are inspected, at most 15 resident bytes. No instruction,
register value or name text is added to the output.

For a flat CMPS, use the faulting address and the other index register
if it points inside the same page. A different guarded page faults
separately. Check that ECX decreased by one on a repeated step.
An interrupted or grouped repeat, unsupported operand form, ambiguous
same-page tuple, unavailable opcode or excluded write/fetch retry
increments `missed`. This counter flags incomplete observations. It
does not estimate the number of unreported addresses.

The host trap model recorded two starts for CMPSB, six for three REP
CMPSB iterations and four for two REPE CMPSD iterations ending before
count exhaustion. Each run had zero misses and no name text in the
checkpoint. A grouped repeat, address override, POPAD and a cold code
page produced four misses. The 301-offset and 2,048-entry checks still
pass. The native model rejected each read-only VM argument before the
first request, caught a second-page failure and returned the exception
when access changed after dispatch. The i386 test with real read-only
pages linked at O0 and O2. Execution remains a lead gate.

The two host PE links now have SizeOfImage `0x80000` and an export
directory at RVA `0x3e000`, size `0x3357`. The EAT, pointer table and
ordinal table begin at `0x3e032`, `0x3f572` and `0x3faaa`. The directory
moved by one page as the code grew. Both links retain the 334 names,
XP ordinals for 289 names and the 29 paired services. The remaining
1,026 XP names in `tests/host/win32/xp_ntdll.tsv` belong to `fx-ntdllxp`.

## Round 6 — ownership of the trap flag

[Intel SDM volume 3B §17.3.1.4](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-3b-part-2-manual.pdf#page=121)
and [§18.3.1.4 in the later edition](https://cdrdv2-public.intel.com/825743/325462-sdm-vol-1-2abcd-3abcd-4.pdf#page=3630)
describe when single-stepping takes effect. If a program sets TF with
[POPFD](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=397)
or [IRETD](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf#page=1195),
the first single-step trap follows the next instruction. The saved
user flags can therefore contain a TF selected by the program even if
TF was clear at the original page fault.

Round 5 scheduled a step even after its decoder rejected an instruction.
Restrict borrowing to the existing scalar and string operations that
preserve TF. Check again on the final user return because a suspended
thread can resume at the same address with different code. On an
unsupported or unreadable instruction, count a miss and leave the
faulting page accessible until another window event. While the program
steps itself, leave the pages accessible and pass its debug traps through.
Once it clears TF, resume sampling within the original window limits.

The host trap model first reproduced the pending step on POPFD against
the Round 5 code. With the correction, POPFD and IRETD each supplied
the saved flags for two consecutive program steps. Both debug traps
passed through with those flags intact, including a guarded instruction
fetch at the IRETD target. After TF cleared, the next scalar read used
an observer step again. Replacing a pending MOV with POPFD at the same
address also left TF clear on retry. The address override, POPAD and
cold instruction cases each retried without TF, then re-armed on the
next timer return. The grouped REP and the three unstepped cases still
reported four misses in total.
