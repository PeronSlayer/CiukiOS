# DPMI free-memory and allocation agreement

Research checked 2026-10-30 (`date -Is` run before writing).

Primary sources read before implementation:

- [DPMI Committee, DPMI 0.9, sections 13.1–13.3](https://www.phatcode.net/res/262/files/dpmi09.html):
  0500h offset 00h describes the largest contiguous allocation left unlocked;
  offset 04h is that value divided by page size; offset 08h describes an
  allocation that can subsequently be locked. 0501h allocates and commits
  pages, without locking them; allocations can be page granular. Information
  is advisory in a multitasking environment. Unsupported fields are -1.
- Microsoft Windows 98 Resource Kit (1998), read-only local
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm`, **Memory
  Paging**, and `wrkc26_9.htm`, **Memory Manager** counters: demand paging
  and locked memory are distinct. This investigation concerns Windows 98
  DOS VM services, not Windows NT NTVDM.

Repository inspection: the pool commits its entire quota at VM creation
(`dosvm_pool_init`); 0501h consumes existing committed slots. Its refusal
conditions are zero size, no DPMI block handle, the PIF byte limit, and no
contiguous pool extent. There is no pin-count test on this path. The 6144
value in the refusal record is the pool size, not an additional 0501h lock
budget. The 16-bit lock counters are separate VM metadata.

The commits recording the two image prefixes are `c27648c65` (3a7c03d8)
and `84acc7afc` (bfb587cd). Their relevant-file diff is exactly
`55cd68dae`: failure diagnostics and wider lock counts, with no change to
0500h, 0501h, pool allocation or commitment. These commit messages identify
the comparison trees; they are not a verified source manifest for either
image. The supplied Terminal Velocity excerpt contains a failed 0501h but
no preceding 0500h values or handle inventory, so it cannot establish that
the failed size was the reported largest block.

Implementation decision: first test the real trap path's query/allocate/free
sequence, including a 512 MiB host fixture. Account for available handles
in the largest-allocation report, and identify each 0501h refusal condition
without changing the 0600h path, lock width, pool quota or commit policy.
Record measured results and the remaining original-title frontier below.

## Findings and change

The initial unmodified allocator passed repeated 0500h → 0501h → 0502h
cycles for both 16-bit and 32-bit clients on the 512 MiB host PMM fixture:
the initial largest block was `017fc000h`, and an occupied prefix left
exactly `01621000h`, which also allocated successfully. The final probe
additionally pins 109 prefix pages, reproducing the captured total of 113
pins; the requested block still allocates. Its allocation leaves commitment,
reservation and pin count unchanged. These are synthetic clients through
the production trap path, not execution of Terminal Velocity or QEMU.

The reproducible defect is handle exhaustion: before this fix, all 128
occupied DPMI block slots still allowed 0500h to report `0177c000h`
(6012 free pages), although another 0501h necessarily failed. In the final
source, `dpmi.c:514` shares the handle search between query and allocation;
`dpmi.c:535` makes the largest available allocation zero when no slot is
free. The allocation-page fields at offsets 04h/08h follow that zero;
free-space totals remain separate. Freeing one handle immediately restores
the query/allocate/free sequence. This defect predates the suspected change;
it is not established as the cause of the original-title symptom.

0501h refusals now name the exact check: `memory_size`, `memory_handles`,
`memory_limit` or `memory_pool` (`dpmi.c:554`). The existing failure row and
its four-record, one-second budget remain. A companion `[dpmi] memory` row
under that same budget includes the decoded request, query count, last
reported largest block, current largest/free extent, PIF room, handle usage,
and committed/reserved pool pages. Successful allocations add no log row.
No 0600h logic, lock width, pool limit or commit policy was changed.

Historical source comparison finds the same shared allocator blob
`c83344246e348b2887a25990064c7e83df03e5d2` in both comparison trees.
Their entire `memory_service` functions hash identically after normalizing
the 0503h relocation temporary from uint16_t back to uint8_t:
`22f71852aea499e55d089ab28fa9183098ac22b1082cd52771bdcaa7ac1292b9`.
There is no 0500h/0501h decision change to bisect to `55cd68dae`.
Both historical production `dpmi.c` files also pass the final probe's
maximum/captured-size allocations with common current host transports and
headers, including the 113-pin scenario. With all handles exhausted, both
fail the immediate 0501h of the largest reported block at probe line 13.
This isolates the historical service code; it
does not qualify either complete historical image or its other subsystems.

i686 compilation of the historical VM/DPMI/memory headers, using common
current peripheral headers, measures the lock array as 6416 → 12832 bytes,
and the page-aligned VM object as 794624 → 802816 bytes (two extra pages).
The object size enters `info.resident` at `dosvm.c:2017`, while the pool
quota is derived independently at `dosvm_xms.c:143` and commits 6144 pages
at creation (`dosvm_pool.c:539`). The host fixture confirms the quota and
commitment stay unchanged. No physical-machine available/reserved-memory
measurement or memory-limit adjustment is claimed.

## Verification boundary

The final 512 MiB probe completes 65125 functional checks: repeated maximum
allocations, the captured byte count with 113 pinned pages, 16/32-bit
clients, exhausted handles and their reuse, fragmentation, shared-pool
occupancy, partial-page PIF room, all four refusal causes and the bounded
log budget. The pre-fix probe fails at the nonzero largest-block report
with every handle occupied. Both processes exit 1; the final one fails
only during LeakSanitizer's final thread scan under the sandbox. Leak
detection remains enabled, so this is not a green sanitizer result.

The complete `--dosvm` command finishes 18 groups, 11 passing and seven
with that same LSan fatal scan. Its default sequence completes 74671903
checks, including the existing lock suite and new memory checks. The
113-pin case was added afterward and verified by the final focused probe;
production code did not change between these runs. No ASan/UBSan error or
functional assertion failure appears in the DOS VM command's log.

The latency command exits 0: 16 tests in 107.266 seconds, one existing
ASan/LSan-unavailable skip. H57 `--deice` performs no guest checks: its
DOS fork build fails (`make all`, status 2), and the separate primary-clone
cache is rejected for differing pinned sources. This is a build/evidence
frontier, not a sanitizer result. Both changed/affected production units
compile for i686 with the canonical kernel flags, `-Werror` and the 4096-byte
stack-frame bound.

Exact commands, statuses and local logs are in
`build/codex/fx-dpmimem-report.md`. The lead still needs the original-title
replay and a complete 0500h/0501h trace before this Beta regression or
`acc-dos-terminal` can be declared fixed.
