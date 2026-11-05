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
