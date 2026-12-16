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
