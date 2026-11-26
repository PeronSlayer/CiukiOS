# Kernel boot-map headroom

The fx-lowmem directive reports img25 ending at physical `0x00f40000`
and failing while allocating kernel page table 1020. A target compile of
the unchanged `vm/dosvm.c` measures `slots` at `0x328000` bytes
(3,309,568 bytes, 808 pages). Moving that object alone meets the required
3 MiB reduction; the lwIP heap and logging tables retain their existing
configuration and behaviour.

Research and implementation decision:

- [Linux v6.12, non-PAE paging definitions](https://github.com/torvalds/linux/blob/v6.12/arch/x86/include/asm/pgtable-2level_types.h)
  defines 1024 entries per directory/table and a 22-bit directory shift.
  Ciuki's `arch/entry.asm` maps four such regions, or 16 MiB. Its final
  `core/vmm.c` allocates a directory and up to 255 tables for PDEs 768–1022.
  Budget all 256 pages regardless of CPU PSE support or E820 layout.
- [lwIP 2.2.1 upstream allocator](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/core/mem.c)
  supports `LWIP_RAM_HEAP_POINTER` but requires the original heap size,
  allocator metadata and alignment. This is an available alternative,
  unnecessary for the measured reduction; do not change the network budget.
- The owner's Windows 98 Resource Kit, chapter 28, “Memory Paging”
  (`build/rskt/wrkc28_4.htm`, lines 57–73 in the lead checkout), describes
  virtual-to-physical mapping. It does not impose Ciuki's 16 MiB boot-map
  constraint. Keep DOS monitor state resident for IRQ/scheduler access;
  change its physical placement, without changing guest memory limits.

Allocate the four DOS slots as one page-aligned NORMAL-only run immediately
after the final map and heap initialization, before scheduling or interrupts.
Keep the backing for the kernel lifetime and charge it to `MM_KERNEL`.
Zero it before publishing the pointer. An unavailable run leaves the DOS
subsystem empty and creation returns `-ENOMEM`; IRQ hooks never allocate.

The build guard budgets the page-aligned physical `__kernel_end`, 256
page-table pages, nine additional ISA DMA pages (the early-driver reserve
already represented in `tests/host/ledger_test.c`), and at least 2 MiB spare.
The entry directory/tables, bootstrap descriptor tables, boot stack and
double-fault stack are static image objects and already included in
`__kernel_end`. `pmm_init` reserves PFN descriptors above 16 MiB;
GDT/IDT/PIC setup allocates no DMA pages. There are no additional dynamic
DMA allocations before the final CR3 switch. The nine-page reserve is
conservative for later early-driver use, not an extra pre-map allocation.
This is an image-growth guard, not a guarantee against firmware E820 holes;
existing VMM allocation panics must also identify DMA exhaustion at runtime.

Host verification and final measurements are recorded in
`build/codex/fx-lowmem-report.md`. Boot and image acceptance belong to the lead.

## Kernel-only measurement

`nice -n 19 python3 -B scripts/build_kernel.py` completed with the pinned
toolchain, the new boot-map guard and the existing FPU/SIMD audit.

| Measurement | Value |
| --- | --- |
| img25 virtual end (directive evidence) | `0xc0f40000` |
| New virtual / physical end (`llvm-nm`) | `0xc0c18000` / `0x00c18000` |
| Low-memory reduction | 3,309,568 bytes = 808 pages = 3.15625 MiB |
| Headroom after 256 table pages and nine DMA pages | 3,010,560 bytes = 735 pages |
| Minimum required headroom | 2,097,152 bytes = 512 pages |
| Additional image growth before reaching the guard | 913,408 bytes = 223 pages |

The DOS object now has 1,192 bytes of BSS instead of 3,310,752 bytes; its
`slots` symbol is a four-byte pointer. The permanent allocation remains
808 target pages in NORMAL memory, so this moves residency between zones
without removing VM capacity or changing guest quotas.

The kernel ELF SHA-256 is
`db3be4e102e462e4df3b0496314c99c9921c5277cced5256afc8e219cb58bd2a`.
This is kernel-build evidence only; no disk image, QEMU or hardware run
was produced. The required lwIP target suite also passes (64 translation
units, relocatable link, FPU/SIMD audit, 3,350,528-byte ceiling proof).
Sanitized runtime host checks require a lead rerun: LeakSanitizer cannot
inspect threads inside this sandbox and exits unsuccessfully at shutdown.
Leak detection remains enabled.


## fx-bootmap2 — resident backing after the driver ports

Recorded 2026-11-25T15:34:04+01:00, against directive baseline `e1bb10b45`.
This section supersedes the earlier static boot/ram capture decision for the
current integration tree; the earlier kernel-link evidence above is historical.

`kmain` now reserves 31 permanent backing families after `vmm_init` and
`kheap_init`, before scheduling and interrupts. The existing HID and DOS slot
reservations retain their earlier position. Every new family uses
`kpages_alloc`: page-aligned NORMAL-only runs, charged to `MM_KERNEL`, fully
zeroed before publication, retained for the kernel lifetime. Allocation failure
returns `-ENOMEM`; callers retain a local unavailable state and IRQ hooks never
allocate. Optional caches miss safely; early logging retains bounded fallback
storage. Capacity and memory quotas of the operating subsystems are unchanged.

The moved families cover ISA PnP, input lease records, console history, mounted
storage/ScanDisk, OWNER, VM audio, UART/boot/black-box/network logs, ATA, CD audio,
pagefile state, MIDI, presenter bands, joystick settings, Win32 image/activity
records, registry/IRQ chains and their isolated fixture, device queries, and
resident diagnostic workspaces. In this baseline `audioroute/native.c` already
allocates its native context at bind and releases it after drain; the large
static `lease` is in `proc/lease_input.c`, whose records move here.

Early backing remains 32 console lines, 8 KiB protected boot capture plus eight
256-byte RAM records and their metadata, a 4 KiB black-box tail, a 16 KiB UART
queue, and a 4 KiB netlog ring. Successful promotion preserves wrapped order,
record metadata, partial lines/UART records, tickets and counters. A failed
promotion keeps that bounded early backing. UART needs more than its 8 KiB
evidence reserve, so the static queue is 16 KiB.

The paging and lwIP primary sources cited above still apply: the bootstrap map
stays 16 MiB and the lwIP PBUF pool and network budget remain intact. The
[Linux v6.12 IRQ documentation](https://www.kernel.org/doc/html/v6.12/core-api/genericirq.html)
distinguishes handler/descriptor setup from interrupt flow. The implementation
decision is to keep every IRQ-visible record resident and reserve its backing
before IRQ registration; callbacks only access already published backing.
The Windows 98 Resource Kit chapter 28, “Memory Paging” (`wrkc28_4.htm`,
lines 57–73 in the owner's read-only `build/rskt` text), describes the virtual
mapping model; it supplies no reason to change Ciuki's bootstrap window or
application quotas.

### Object measurements; final link pending

Exact command run here (individual target compilations only):

```bash
nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B tests/host/test_bootmap2.py --measure
```

The helper compiles 33 affected translation units before/after with the kernel
CFLAGS, includes baseline private probe fragments, and sums section sizes with
`llvm-size -A`. `llvm-nm` also confirms that the included registry fixture and
the real registry define no duplicate external symbols, and no object retains
a reference to the removed `play_runtime` data symbol.

| Measurement | Bytes |
| --- | ---: |
| Measured input-object BSS reduction | 1,812,692 |
| Text growth | 10,009 |
| Read-only data reduction | 856 |
| Initialized data growth | 28 |
| Net loadable input-section reduction | 1,803,511 |
| Directive baseline physical end | `0x00da6000` |
| Projected page-aligned physical end | `0x00bee000` |
| Projected spare after 256 table + nine DMA pages | 3,182,592 (777 pages; 3.03515625 MiB) |
| Requested spare | 3,145,728 (768 pages) |
| Projected margin above the request | 36,864 (nine pages) |

The last three computed values are projections from input-object deltas, not
linked-ELF measurements. Linker layout/alignment must be confirmed by the lead.
The target build guard still enforces its existing 2 MiB floor; the lead must
also check the directive's stronger 3 MiB target using the actual physical end.

Lead command, outside this sandbox, after checking host memory:

```bash
free -m
systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G -- nice -n 19 python3 -B scripts/build_kernel.py
llvm-nm -n build/f0/VMM.ELF | rg '__kernel_end$'
```

Subtract `0xc0000000` from the reported virtual end, then require
`0x01000000 - physical_end - (256 + 9) * 4096 >= 3 * 1024 * 1024`.
No kernel link, OS image build, QEMU, hardware run or image SHA evidence was
produced here.

Host verification covers failed/successful/idempotent reservations for every
family, early capture and wrapped promotion, unavailable public/IRQ paths,
NORMAL exhaustion/fragmentation without DMA fallback, both ledger modes,
ATA families, CD audio, storage shutdown, OWNER, input, MIDI, VM audio and Win32
cache/runtime fixtures. All host commands ran serially at nice 19 with the
owner-authorized `ASAN_OPTIONS=detect_leaks=0`. H1 execution was excluded.
The allocator-only cold-unit checks retain heap/stack ASan and UBSan but use
`-mllvm -asan-globals=0` so unrelated hardware callback tables can be discarded;
complete runtime fixtures retain global instrumentation. LeakSanitizer/H1 and
the full integration suites require the lead's outside-sandbox rerun.

Detailed sizes, commands, outcomes and two pre-existing broader-suite issues
are recorded in `build/codex/bootmap2-report.md`; machine-readable measurements
are in `build/codex/bootmap2-bss.json`.


## fx-bootmap3 — additional permanent backing

Research before implementation: the Linux v6.12 two-level paging definitions,
lwIP 2.2.1 `mem.c` and
[`memp.c`](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/core/memp.c),
and Linux v6.12 generic IRQ documentation
linked above were checked again. The owner's read-only Resource Kit chapter 28
(`wrkc28_4.htm`, Memory Paging, lines 57–73) was also read. Keep the four-PDE
bootstrap mapping, all pool counts, allocator alignment and lifetime. Reserve
zeroed NORMAL/MM_KERNEL storage after the final map and heap, before workers
or interrupts. Failure leaves the affected service unavailable; IRQ callbacks
never allocate. Network backing transferred to MM_NET at stack admission must
still count against its existing 4 MiB ceiling.

The port may replace lwIP pool declarations through a shadow `lwip/memp.h`:
the upstream allocator and pool geometry remain unchanged; mutable descriptors
receive their backing once, before `memp_init`. No upstream source edit is
needed for this seam. Measurement and verification: `build/codex/bootmap3-report.md`.
