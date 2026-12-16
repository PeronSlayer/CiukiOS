# Heap metadata observation for fx-gtaheap

**Current policy: Round 5 below supersedes all earlier permissions to read
heap bookkeeping or PEB fields. Ordinary heap observations contain scalars
from call arguments and results only.**

The decision before implementation was to retain the production allocator. Entry-only
captures do not identify the instruction or operand that produced the large
allocation request. Add bounded observations of heap API outcomes and resident
metadata. No application, protection, heap policy or memory limit is changed.

## Research

- The [XP SP2 x86 type listing](https://msdn.mirt.net/winxpsp2_x86.html)
  and XP SP3 symbol layouts for
  [HEAP](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_HEAP),
  [HEAP_SEGMENT](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_HEAP_SEGMENT),
  [HEAP_ENTRY](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_HEAP_ENTRY)
  and [PEB](https://www.vergiliusproject.com/kernels/x86/windows-xp/sp3/_PEB)
  agree on the relevant 32-bit offsets. HEAP (0x588 bytes) holds Flags and
  ForceFlags at 0x0c and 0x10, 64 segment pointers at 0x58, 128 list heads
  at 0x178 and the front end pointer/type at 0x580/0x586. A segment (0x3c)
  has a heap backpointer and bounds for its entries. A normal entry starts
  with Size and PreviousSize in eight-byte units, then SmallTagIndex, Flags,
  UnusedBytes and SegmentIndex. SP2 introduced a header cookie. PEB has
  ProcessHeap at 0x18, NtGlobalFlag at 0x68 and heap count/capacity/array at
  0x88/0x8c/0x90. See also [Chappell's PEB history](https://geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/pebteb/peb/index.htm)
  and [RtlGetNtGlobalFlags](https://geoffchappell.com/studies/windows/win32/ntdll/api/rtl/regutil/getntglobalflags.htm).
- Microsoft describes the [default process heap](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-getprocessheap)
  and the distinction between [process and private heaps](https://learn.microsoft.com/en-us/previous-versions/ms810603%28v%3Dmsdn.10%29).
  [HeapAlloc](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapalloc)
  returns the pointer or NULL on ordinary failure. Its contract supplies
  no extended error via GetLastError. Error 8 is an observation of our
  implementation. [HeapDestroy](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapdestroy)
  excludes the default process heap. Both trials reach RtlDestroyHeap via
  HeapDestroy, past the explicit ProcessHeap rejection in kernel32/core.c.
  Treat this as a private heap and verify its identity against the PEB.
- [Microsoft HeapSetInformation](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsetinformation), [LFH policy](https://learn.microsoft.com/en-us/windows/win32/memory/low-fragmentation-heap)
  and [HEAP_INFORMATION_CLASS](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ne-winnt-heap_information_class)
  describe XP/Server 2003 fixed-size lookaside lists enabled by default on
  eligible heaps. The [2003 MSDN account](https://learn.microsoft.com/en-us/archive/msdn-magazine/2003/june/improved-system-info-and-kernel-debugging-security-and-ui-apis)
  also documents explicit LFH activation via HeapSetInformation on each heap.
  This is a real policy difference from our automatically enabled Wine LFH.
- [HeapSize](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsize),
  [HeapReAlloc](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heaprealloc),
  [HeapWalk](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapwalk),
  and [HeapValidate](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapvalidate)
  define the public behavior. HeapSize reports the block size or SIZE_T(-1). Reallocation preserves
  the common prefix and leaves the original intact on failure. In-place-only
  forbids moving. Walk starts with NULL lpData, advances an unchanged entry,
  and ends with FALSE and ERROR_NO_MORE_ITEMS. Serialize against changes.
  Validate checks one allocated block or the whole heap for NULL. These contracts do not promise
  adjacency, a particular heap address, or a public block-header layout.
- In [Wine 10.0 heap.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c),
  eight-byte block headers contain size, tail size, base offset, type and flags.
  Regions start on a 64 KiB boundary and vary in size. Growth begins at
  1 MiB. Frequent small bins activate LFH. Ordinary i386 requests of 0xf70
  bytes occupy 0xf78 bytes with the header. CiukiOS's glue reserves top-down
  and already mirrors XP Flags/ForceFlags at heap+0x0c/+0x10.
- [ReactOS heap.h](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/rtl/heap.h)
  and [heap.c](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/rtl/heap.c)
  show an independent RTL implementation, including segments, free lists and
  conditional debug fills. Its source explicitly leaves a lookaside FIXME. Its current HEAP/HEAP_SEGMENT and
  HEAP_ENTRY definitions include Vista-era fields, so they cannot serve as an XP
  SP2/SP3 binary-layout oracle. No ReactOS code is imported.
- [Microsoft PEB](https://learn.microsoft.com/en-us/windows/win32/api/winternl/ns-winternl-peb),
  [heap debugger](https://learn.microsoft.com/en-us/windows-hardware/drivers/debuggercmds/-heap),
  [tail checking](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/enable-heap-tail-checking)
  and [free checking](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/enable-heap-free-checking)
  document internal process fields and optional validation state. The tail,
  free and [parameter checks](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/enable-heap-parameter-checking)
  use global bits 0x10, 0x20 and 0x40. Together they explain the synthetic
  0x70 in the kernel test. Neither trial records that value in the PEB.
  Wine/ReactOS use 0xab tail bytes (0xabababab as a DWORD) and
  0xfeeefeee free-fill words when their relevant debug flags are enabled.
  Our glue's RtlGetNtGlobalFlags is zero. An application can read the
  PEB directly, so observe the actual mapped word.
- [Microsoft heap hardening history](https://www.microsoft.com/en-us/msrc/blog/2009/08/preventing-the-exploitation-of-user-mode-heap-corruption-vulnerabilities)
  places randomized heap bases in Vista and later. This does not establish a
  required low address for every XP process or imply all segments must lie
  above the first heap region.
- [Macrovision SafeDisc datasheet](https://exatech.lu/wp-content/uploads/2017/services/safedisc.pdf)
  describes authentication and anti-hacking mechanisms without publishing
  HEAP_ENTRY/PEB operands. The [SafeDiscShim author's issue 1](https://github.com/RibShark/SafeDiscShim/issues/1)
  reports compatibility failures even with the official driver. The discussion of
  heap corruption contains no instruction trace of this executable. Searches
  did not find a primary source establishing which heap field this version
  reads. Generic anti-debug techniques cannot supply that missing evidence.
- [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
  explain why observation during DLL initialization must avoid waiting on
  other threads. The observer also avoids IAT calls that allocate trace storage.
- The local Windows 98 Resource Kit, `wrkc25_1.htm:22–24`, describes the
  application resource benefits of 32-bit heaps. It provides no XP layout.

## Evidence limits and observation design

The supplied private captures remain under ignored `build/evidence/`. No
commercial bytes or paths are copied into tracked files. The handoff report
records their exact line references. Missing allocation returns, overwritten
history and absent instruction operands prevent an exact full-run replay.
The host test replays the visible request/free pattern and separately tests
the inferred fixed-stride case, explicitly distinguishing the two.

Use the lead's fx-gtasd round 4 resident-only trace transport (27c24c849).
Keep the existing scalar HeapAlloc completion and actual caller PC. Extend
the same closed set to HeapFree, HeapReAlloc and HeapSize. Snapshot before
mutation, preserve return values and LastError, and check accessibility
through ua_user_read_resident. The PEB offset 0x68 is outside the SDK's
short named PEB prefix. Read it only as a checked guest address. Keep the
heap history bounded across checkpoints, so a failed size can be compared
with earlier addresses, block extents and actual metadata values after
intervening import records have rolled out. No arbitrary instruction or
application payload capture, heap walks, guest code modification or title
checks. A match is evidence of equality. Establishing which instruction
consumed that word may still require an independent instruction trace.

## Host evidence and the next trial

The kernel VM rejects the observed request when just the caller's page
occupies the ordinary Win32 range. The production RTL test constrains
relative offsets in two possible histories. Both reproduce the visible
calls, including three reuse cycles, growth, failure and teardown. At the
same offset, one history has an allocation start and the other an interior
address. Native alignment is 16 bytes. The i686 fixture builds with 8-byte
alignment and awaits execution outside the sandbox.

The `secdrv` window keeps 64 heap records and an index of the last 128
successful allocation results across checkpoints. A failed request of at
least 64 KiB focuses free records on its heap. Count other omitted frees in
`heap_dropped`. Check the readable mask before interpreting any sampled
word. Compare the actual process heap with the argument, then compare the
failed size with the returned base, extent, release sequence, header and
matched word address. Matching a previous free-list link is meaningful
only for a tracked ordinary free whose header survived coalescing.

The kernel reads resident memory only. Kernel32 preserves LastError and
does not pass application buffers to the tracer. Its private shim check
keeps the original binding in the builtin DLL. A production COFF test
checks the heap wrappers for compiler-generated memory imports. The log
filter accepts both the complete pre-free and failed allocation records.

## Round 2: integration with fx-gtasd round 4

Rechecked [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
and the [HeapAlloc contract](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapalloc)
before resolving the merge. DllMain holds the loader lock and may allocate
memory. Observation must preserve the allocation result without introducing
waits. [Wine 10.0's block layout](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
remains the metadata interpretation; this integration changes no allocator
policy or protection behavior.

Keep the heap observer's exact closed admission set for HeapAlloc/HeapSize
completions and HeapFree/HeapReAlloc pre-mutation/completion records. All use
the private resident-only one-way transport and bypass syscall latency
bookkeeping, including rejected records. Preserve the 64 preallocated heap
slots, 128-result history across checkpoints and drop accounting. Retain the
round 4 module capture and optical deferred-loss timer. The older scalar-only
HeapAlloc helper is superseded by the existing heap boundary helper, which
also records caller/PEB scalars and avoids compiler-generated memory imports.

The production kernel trap regression now makes latency suppression overdue
at every heap boundary and verifies unchanged pending counters, no output,
no allocation attempt, no pins and unchanged backing. It covers both accepted
and rejected records, including cold/guarded metadata, history rollover and
the closed observation window. Regenerate the log schema from the combined
producers rather than merging generated table entries. Exact host results
and unrestricted sanitizer/i386 reruns are in `build/codex/gtaheap-report.md`.

## Round 3 review and capture design

[Wine 10.0](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
and the vendored allocator both assert an eight-byte `struct block`.
For two adjacent 0xf70 requests at a stride of 0xf78, the previous
allocation owns every byte up to the second header. Restrict the sample
to that header, validate the Wine type, flags and size fields, and omit
untyped failed-size probes. A numeric size alone establishes no ownership.

The [x86 CONTEXT](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-context-r2)
and [x86 calling conventions](https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions?view=msvc-170)
describe the registers and stack at entry. The existing import assembly
in `ntdll/context.S` saves EFLAGS and all eight integer registers before C.
The address of the original return slot is entry ESP. Use this snapshot
before the observer can replace the return PC or allocate shadow storage.
Route candidate HeapAlloc entries through the private resident transport.
Retain extended context only for requests above half the ordinary Win32
address span or equal to a retained, unreleased same-heap result. This
threshold selects diagnostics and changes no allocation or memory limit.

Follow at most four aligned, increasing frame links within the current
thread stack, retaining executable return PCs only. [Frame pointer
omission](https://learn.microsoft.com/en-us/cpp/build/reference/oy-frame-pointer-omission?view=msvc-170)
can shorten this chain. Never scan the stack for substitutes. Use the
[PE section characteristics](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format)
and the kernel image mapping to restrict the 64 bytes immediately before
the caller PC to resident executable code. A missing, cold or invalid
source leaves a short or absent sample. Keep the existing
[loader-lock constraints](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
and flush only frozen records. No changes to the allocator, title,
protection or the public interface.

### Reading the revised records

The earlier four-word prefix format is retired. On an API boundary,
`readable & 1` identifies a recognized eight-byte Wine header. Its fields
are `units`, `tail`, `base_offset`, `block_type` and `block_flags`. Round 4
below supersedes failed-request sampling: even an exact retained result
cannot authorize a fresh header read. Bits 0x01, 0x40 and 0x80 remain clear
and the decoded header fields remain zero on these failures.

For named HeapAlloc imports in the active window, requests of at least
64 KiB use the resident entry route. The kernel strips the extra register
fields on a nonmatch. Extended entries carry `target` (entry EIP), the
original `caller`, and `regs` in EAX, EBX, ECX, EDX, ESI, EDI, EBP, ESP,
EFLAGS order. The first `depth` entries of `returns` are older callers.
Read `code_hex` left to right, dropping separators and retaining exactly
`code_bytes` bytes starting at `code_start`. Padding contains no evidence.
Correlate the entry with the id-zero completion on the same thread.
An address match or a missing instruction does not establish a producer.

The host regression exercises adjacent allocations, a header bordering
a guard page, a false header inside an allocation, original register and
return-slot preservation, a real mapped synthetic PE, executable data
exclusion, cyclic and overlong frame chains, source mutation before dump,
and exact losses under overwrite and budget pressure. The i386 executions
and original-disc trial remain with the lead.

## Round 4: retained addresses cannot certify current metadata

Rechecked [Wine 10.0's allocator](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
against `third_party/wine/ntdll/heap.c:907`: freeing adjacent blocks merges
their storage, and a later allocation can put application payload over an
old block header. [Microsoft HeapFree](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapfree)
explicitly disallows relying on freed memory, including size queries.
The [HeapSize contract](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsize)
also requires a block belonging to the specified heap. A plausible tag and
an exact retained address establish neither ownership nor liveness.

For failed allocations and reallocations, keep the address/history match
and already captured comparisons, but omit all fresh block-header reads,
including matches marked unreleased: direct RTL operations bypass this
history. This supersedes Round 3's permission to sample an exact retained
result. The observer has no current block lookup under the heap's own lock,
so it omits the optional sample entirely. Bits 0x01/0x40/0x80 stay clear
and decoded header fields stay zero on these failures. Do not acquire the
user heap lock or introduce a heap walk in the resident capture path;
[Microsoft's loader-lock guidance](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices)
and the bounded resident transport remain applicable. Register snapshots,
return chains and verified code windows retain Round 3's behavior.

`heap_observation_reuse.c` allocates adjacent A/B blocks with the production
RTL heap, frees both, then reuses the coalesced space through an unobserved
RTL allocation. Its locked production heap walk confirms that the old B
address is no longer a live base. It writes convincing free/used header
patterns inside the replacement payload and checks failed HeapAlloc and
HeapReAlloc with both released and stale-unreleased history entries. Both
variants fail on `aba97e2a1` at the forbidden resident read and pass after
the change: no candidate bytes are read, no header validity or contents
escape, the payload stays unchanged, and the original history entry and
address survive. The lock and walk are test setup only.

## Round 5: scalar heap observations only

Rechecked [Microsoft HeapFree](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapfree),
[Wine 10.0 heap.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/ntdll/heap.c)
and [Microsoft DLL best practices](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices).
Freed storage can be coalesced and reused before the observation syscall;
resident accessibility and a plausible header do not establish ownership.
The lead's Round 5 decision therefore removes every heap header, link,
heap-flag and PEB-field read from the diagnostic. No heap lock or walk is
introduced. History retains only observed heap handles, returned addresses,
requested sizes and allocation/release sequence numbers. Direct RTL calls
and missed observations still prevent this history from certifying liveness.

Ordinary records retain arguments, results, LastError, caller and PEB
addresses as scalars, plus extent matches and history rollover. They no
longer print sampled bytes, decoded headers, heap/PEB contents or matched
words. The Round 3 oversized HeapAlloc entry record retains its registers,
bounded return-address chain and verified resident executable-code window.
This is the sole heap-diagnostic path permitted to inspect program memory.
The resident transport, bounded preallocated tails, loss accounting and
deferred output remain in place. The next T23 trial must correlate that
entry with its completion and scalar history to identify the size producer;
an absent code window or address equality alone cannot establish it.

The no-read regression instruments every resident-memory read and checks
HeapFree entry, failure and success, including stale history after reuse.
It also checks allocation, reallocation and size observations and sanitized
unused fields. Removed fixtures whose sole purpose was header/link capture;
the production allocator replay and oversized-entry regressions remain.
