# fx-tlb: global and 4 MiB kernel pages on the Pentium III

Directive: fx-tlb (`docs/directives/fx-tlb.md`, in git history). Worktree `wt/fx-tlb` from
`wt/beta-img10` (`676a7b47d`). Host evidence only; no QEMU, no image.

## Sources

- Intel, *64 and IA-32 Architectures Software Developer's Manual*
  (<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>).
  Section numbers follow the revision the kernel already cites; later
  revisions renumber the chapters, so the titles are given too.
  - Vol. 3A 2.5 "Control Registers", CR4.PGE: "When enabling the global
    page feature, paging must be enabled (by setting the PG flag in control
    register CR0) before the PGE flag is set. Reversing this sequence may
    affect program correctness." CR4.PSE enables 4 MiB pages with 32-bit
    paging.
  - Vol. 3A 4.3 "32-bit paging": a PDE with PS = 1 maps a 4 MiB page and is
    the leaf (its bits 6 D, 8 G, 12 PAT); bit 8 of a PDE that references a
    page table is ignored; bit 7 of a 4 KiB PTE is PAT.
  - Vol. 3A 4.10.2.4 "Global Pages": with CR4.PGE = 1 a translation whose
    leaf has G = 1 is global; MOV to CR3 does not invalidate it.
  - Vol. 3A 4.10.4.1 "Operations that Invalidate TLBs and Paging-Structure
    Caches": INVLPG invalidates the page's entries, global ones included
    (also [the INVLPG reference](https://www.felixcloutier.com/x86/invlpg):
    "also invalidates any global TLB entries for the specified page", and
    for a page larger than 4 KiB all entries of that page); MOV to CR3
    invalidates every non-global entry; MOV to CR4 that changes PGE
    invalidates all entries, global ones included.
  - Vol. 3A 4.10.4.3 "Optional Invalidation": a change of P from 0 to 1
    needs no invalidation (no entry is cached for a not-present
    translation).
  - Vol. 3A 4.10.2.3 "Details of TLB Use": software should not change the
    page size of a linear address together with its frame or attributes
    without invalidating; CiukiOS never changes a page size after
    `vmm_init`.
  - Vol. 3A 12.11.9 "Large Page Size Considerations": the memory type of a
    large page is cached in the TLB; a large page over MTRR ranges of
    different types behaves in an undefined manner; keep one MTRR type per
    large page.
  - Vol. 2A CPUID leaf 2 descriptors: 01h instruction TLB 4 KiB pages,
    4-way, 32 entries; 02h instruction TLB 4 MiB pages, fully associative,
    2 entries; 03h data TLB 4 KiB pages, 4-way, 64 entries; 04h data TLB
    4 MiB pages, 4-way, 8 entries (the P6 family, Pentium III included).
    The 4 MiB data TLB is a separate array: entries there take nothing from
    the 64 entries the game's 4 KiB pages use.
- Intel, *Pentium III Processor Specification Update*, 244453-058, August
  2007 ([chipdb copy](https://datasheets.chipdb.org/Intel/x86/Pentium%20III/SpecUpdate/24445358.pdf)):
  - E27 "Upper Four PAT Entries Not Usable With Mode B or Mode C Paging":
    with CR4.PSE = 1 bit 7 of a 4 KiB PTE is forced to zero for the memory
    type. CiukiOS never sets the PTE PAT bit and never rewrites the PAT MSR
    (`mtrr.c`), so PAT[0-3] = PAT[4-7] and nothing changes.
  - E48 "Task Switch Caused by Page Fault May Cause Wrong PTE and PDE
    Access Bit to Be Set": concerns hardware task switches (the double
    fault TSS); unchanged by this work, and the preset A/D bits of the new
    4 MiB PDEs leave nothing for the processor to set.
  - E68 / E101 "INIT Does Not Clear Global Entries in the TLB": the
    keyboard-controller pulse and the triple fault of `kernel_reboot` are a
    CPU INIT; `reboot.c` now clears CR4.PGE before them (a PGE change
    flushes every entry; no later fill is global).
  - E99 "Using 2M/4M Pages When A20M# Is Asserted May Result in Incorrect
    Address Translations": A20M# is never asserted after the loader enables
    A20 (the DOS VMs' A20 is virtual, through their own page tables), and
    4 MiB pages map kernel addresses only.
  - E106 "INVLPG Operation for Large (2M/4M) Pages May be Incomplete under
    Certain Conditions": when the large page spans MTRR ranges of different
    types. Workaround: "ensure that the memory type specified in the MTRRs
    is the same for the entire address range of the large page". CiukiOS
    checks exactly that (`mtrr_range_uniform`) and never invalidates a
    4 MiB page anyway (they never change).
  - The [Pentium 4 specification update 249199-071](https://intel.com/content/dam/support/us/en/documents/processors/24919969.pdf)
    (the 2002 desktop baseline) has the same A20M# erratum (102), the PAT
    index erratum (46) and erratum 12 (large pages forced UC in no-fill
    mode, CR0.CD = 1, which CiukiOS uses only inside the MTRR sequence).
- AMD Athlon Model 6 and Duron Model 7 revision guides
  ([Athlon model 6](https://en.wikichip.org/w/images/6/61/AMD_Athlon_Processor_Model_6_Revision_Guide.pdf),
  [Duron model 7](https://en.wikichip.org/w/images/8/8b/AMD_Duron_Processor_Model_7_Revision_Guid_%28October%2C_2003%29.pdf),
  as summarised by the search result; the PDF did not download here):
  INVLPG may leave a 4 MiB translation when linear address bit 21 is set.
  Not reachable: no 4 MiB page is ever invalidated.
- Linux, [arch/x86/mm/init.c](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/mm/init.c):
  `split_mem_range` on 32-bit: "Don't use a large page for the first 2/4MB
  of memory because there are often fixed size MTRRs in there and
  overlapping MTRRs into large pages can cause slowdowns";
  `probe_page_size_mask`: "Enable PGE if available", `__supported_pte_mask
  |= _PAGE_GLOBAL` (kernel mappings only). Linux's `__PAGE_KERNEL` presets
  `_PAGE_ACCESSED | _PAGE_DIRTY`.
- Windows NT: *Windows XP: Kernel Improvements Create a More Robust,
  Powerful, and Scalable OS*, MSDN Magazine, December 2001
  ([archive](https://docs.microsoft.com/en-us/archive/msdn-magazine/2001/december/windows-xp-kernel-improvements-create-a-more-robust-powerful-and-scalable-os)):
  on machines with more than 127 MB (Windows 2000) or 255 MB (XP),
  NTOSKRNL, the HAL, the initial nonpaged pool and the PFN database "are
  mapped with 4MB 'large pages'", and then "Windows 2000 does not attempt
  to map any parts of the kernel and hardware abstraction layer (HAL) as
  read-only pages". NT trades kernel write protection for large pages;
  CiukiOS keeps W^X and uses 4 MiB pages only where both agree. That NT
  marks system space global on P6 was not found in a primary source (the
  ReactOS reimplementation keeps it behind a disabled switch:
  [ntoskrnl/mm/ARM3/i386/init.c](https://github.com/reactos/reactos/blob/master/ntoskrnl/mm/ARM3/i386/init.c)).
- Windows 9x: the Windows 98 Resource Kit (`build/rskt/`) says nothing about
  PSE, PGE or the TLB; no primary source was found for the Win9x VMM's use
  of either. The decision rests on the SDM, the errata and Linux/NT.

## What the kernel did before

`entry.asm` cleared CR4.PSE and CR4.PGE and nothing set them. The direct map
(RAM 1-768 MiB at `C0000000h + phys`), which holds the kernel image, every
DOS VM slot (`struct dosvm`, 772 KiB, in `.bss`), the kernel heap and all
PMM pages, used 4 KiB entries in 255 page tables taken from ZONE_DMA. Every
CR3 load (each task switch, each DOS VM worker entry) flushed every kernel
translation, and a DOS VM exit's kernel data competed with the game for the
64-entry 4 KiB data TLB.

## Change

1. `vmm_init` (`core/vmm.c`):
   - **4 MiB pages** (`direct_large`) for a direct-map block when CPUID
     reports PSE and the block is at or above 4 MiB (fixed MTRRs, the
     uncached A0000-FFFFF window, Linux's rule); every byte of it is E820
     RAM and no other descriptor touches it (the 4 KiB map covers RAM
     only, so the set of mapped frames is unchanged); no framebuffer
     overlaps it; `mtrr_range_uniform` gives it one memory type; and it is
     wholly outside the read-only image range (then writable) or wholly
     inside it (then read-only). The PDE presets A and D, so it stays
     bit-identical in every directory (f6-21b) and the processor never
     writes it. Such a block gets no page table: one ZONE_DMA page saved per
     4 MiB page.
   - **Global kernel leaves**: when CPUID reports PGE, `kmap` adds G to
     every kernel 4 KiB leaf (direct map, first MiB, read-only image,
     stacks, MMIO windows) and the 4 MiB PDEs carry it.
   - **Order**: CR4.PSE (only if a 4 MiB page exists) before the CR3 load
     of the new directory, CR4.PGE after it (SDM 2.5). Without the CPUID
     bit neither CR4 write happens: an i586 part without PGE, or without
     PSE, keeps today's 4 KiB entries (host test: all four combinations).
2. `vmm_kernel_pte` returns a 4 MiB page as the 4 KiB entry that would map
   the same byte (frame of that byte, the PDE's P/W/U/PWT/PCD/A/D/G), so
   ATA DMA, the SMBIOS reader and NDIS residency checks see one rule.
   `kpte_ptr` refuses a 4 MiB PDE: `kmap` and `kunmap` panic there instead
   of writing into the page's data.
3. `vmm_cache_alias_ok` checks a 4 MiB page's PCD/PWT over its whole frame
   range; the protection probe counts a 4 MiB page as 1024 supervisor
   pages without walking it as a table.
4. `mtrr_range_uniform` (`core/mtrr.c`): exact per pair: inside a
   size-aligned block only the mask bits below the size vary; with none set
   every granule shares the block's membership, with some set the block
   holds members and non-members unless its upper bits already miss the
   pair (also for discontinuous masks). The first MiB with fixed ranges is
   never uniform; no MTRRs, or MTRRs disabled, is uniform; MTRRs without
   RDMSR is not. Read-only.
5. `vmm_sample_step` panics on a global user PTE or a user 4 MiB PDE: the
   sampler visits every user entry of every address space, so a violation
   of the "never global" rule stops the kernel instead of leaking a
   translation across address spaces.
6. `reboot.c`: CR4.PGE cleared before the INIT that resets the machine
   (E68/E101).
7. Boot record after `[mm] usable RAM`:
   `[mm] tlb pse=P pge=G large_pages=N large_ro=R kernel_tables=T cpuid_pse=. cpuid_pge=.`

On the current image layout (`VMM.ELF`: text `C0100000h-C0477000h`, rodata
to `C0549094h`, data and `.bss` to `C0E25000h`) block 0 (0-4 MiB) keeps
4 KiB entries (fixed MTRRs, VGA window, text), block 1 (4-8 MiB) mixes
text, rodata and `.data` and keeps 4 KiB entries (W^X), and blocks 2-3
(8-16 MiB: most of `.bss`, the four DOS VM slots at `C0A9B000h-C0D9F000h`,
`g_current`, the critical-section and PIT/OPL state) become two writable
4 MiB pages, as does every whole RAM block above. All kernel text stays on
4 KiB pages: putting it on 4 MiB pages would need the image linked at a
4 MiB boundary or `.data` aligned to 8 MiB (up to 2.7 MiB of RAM); not done
here (it changes the loader contract), recorded as an option.

## Invalidation audit

Every site that writes a paging entry, after the change (UP kernel: no
application processor is started, so there is no shootdown site).

| Site | Entries | Invalidation | Correct with G |
| --- | --- | --- | --- |
| `entry.asm` boot map | boot PD/PTs | CR4.PGE cleared before paging | yes: no global entry exists before `vmm_init` |
| `vmm_bootstrap_ram` | boot PD (descriptor tables) | `write_cr3`, before PGE | yes: PGE still clear, the reload flushes everything |
| `vmm_init` | new kernel PD, tables, 4 MiB PDEs | CR4.PSE write, CR3 load, CR4.PGE write | yes: the directory is not live until the CR3 load; a CR4 write that changes PSE or PGE flushes all |
| `kmap` from `map_physical` (`vmm_map_mmio`, `vmm_map_physical_ro`, `vmm_map_framebuffer`) | MMIO PTEs | none needed | yes: the MMIO arena is a bump allocator, each VA goes from not-present to present once (SDM 4.10.4.3) |
| `replace_mmio` | MMIO PTEs | `kunmap` (INVLPG) then `kmap` + INVLPG per page | yes: INVLPG drops the global entry |
| `vmm_revoke_mmio` | MMIO PTEs | `kunmap`: INVLPG per page | yes |
| `kstack_alloc` | guard + stack PTEs | `kunmap(guard)`: INVLPG; `kmap` + INVLPG per page | yes; the guard stays not-present |
| `kstack_free` | stack PTEs | `kunmap`: INVLPG per page | yes |
| `mtrr.c` `program_wc` | none (memory types) | CR4.PGE cleared (flush all), CR3 reload, PGE restored (SDM 12.11.8) | yes: already written for PGE |
| `reboot.c` `disable` | none | CR4.PGE cleared before INIT | yes (E68/E101) |
| Kernel PDEs 768-1022 | copied by `as_create` | never change after `vmm_init` | yes: 4 MiB pages are never remapped, split or invalidated (E106 and the Athlon erratum unreachable) |
| `as_map`, `as_map_borrowed`, `as_seal_borrowed`, `as_revoke_borrowed`, `as_replace_pages`, `as_sample_page`, `as_destroy` | user PTEs/PDEs | INVLPG when the space is current, else the next CR3 load | yes: flags are masked to P/W/U (+ PCD/PWT, BORROWED for borrowed); no G, no PS |
| `uaddr.c` `pte`/`set_pte`/`flush` | user PTEs/PDEs | INVLPG when current, else CR3 load | yes: values are frame \| P/U/W \| OWN 200h \| NEW 400h \| SHARED 800h; PDEs P/W/U |
| `dosvm_pool.c` `pte_set`, `pte_sample`, pool tables | VM PTEs/PDEs | INVLPG when current, else CR3 load | yes: frame \| P/U/W; PDEs P/W/U |
| `dosvm_vga_vbe.c`, `dosvm_fullscreen.c`, `biosvm.c` | VM window PTEs, `pd[0]` | INVLPG when current, else CR3 load | yes: frame \| P/U/W/PCD/PWT/BORROWED (`cache_flags` is PCD/PWT only); `pd[0]` P/W/U |
| Recursive slot PDE 1023 | own directory | never changes | yes: user PDEs have no G; through the window a kernel 4 MiB PDE reads as a global 4 KiB entry, identical in every directory (kernel PDEs are), and nothing uses the window |

Rules the audit establishes: no user PTE value can contain bit 8 (G) and no
user PDE bit 7 (PS); a CR3 load still flushes every user and guest
translation; every kernel leaf change is followed by INVLPG or is a
not-present-to-present change of a never-used VA; the only full flushes of
global entries are the CR4.PGE toggles (MTRR sequence, reboot). The fx-27
and fx-doswin3 invalidation rules (`as_replace_pages`) rested on "a CR3 load
flushes the others: no CR4.PGE"; they need only "user entries are never
global", which now holds by construction and is checked at run time by the
sampler.

## Host evidence

- `tests/host/kernel_pde_test.c` (production `vmm_init`/`as_create`, CR4
  model): a 512 MiB map with two RAM entries meeting inside a block, a
  reserved page at 100 MiB, an ACPI tail at 510 MiB, a 1 MiB framebuffer at
  24 MiB and two MTRR types inside 32-36 MiB. With PSE and PGE and a
  read-only range of exactly 4-8 MiB: 123 4 MiB pages (one read-only),
  132 tables, exactly blocks 0, 6, 8, 25 and 127 on 4 KiB entries; every
  4 MiB PDE is `frame | P | (W) | A | D | PS | G`; CR4 at the CR3 load is
  PSE only, PGE set after; `vmm_kernel_pte`'s 4 KiB view; holes and the
  framebuffer unmapped, the 4 KiB pages around them mapped and global; the
  alias check refuses UC over a 4 MiB WB page; MMIO and stack PTEs global,
  the guard not present; user spaces copy the 4 MiB PDEs bit for bit and
  keep them identical across kernel touches under three directories;
  `as_map`/`as_replace_pages` given G and PS produce neither; a full
  sampler pass. The real image layout (read-only 1 MiB-5.3 MiB) keeps
  block 1 on 4 KiB entries (122 large pages) with read-only text. PGE
  without PSE: no PSE write, 255 tables, global leaves. PSE without PGE:
  4 MiB pages, nothing global. Neither: the pre-fx-tlb directory, CR4 never
  written. The f6-21b replay still reproduces its QEMU record.
- `tests/host/mtrr_test.c` `uniform_tests`: BIOS WB 0-128 MiB, a 1 MiB UC
  hole inside one block, a whole-block override, a pair above 4 GiB, a
  discontinuous mask (uniform per 4 MiB block, then split by a low mask
  bit), MTRRs disabled, absent, unreadable, no CPUID leaf 1, the fixed
  range below 1 MiB, bad sizes and alignment; no MSR write.

## Effect (estimate)

The host bench cannot see a TLB. Its page-touch counts (fx-exitcost,
`dosvm_touch.c`; unchanged by this work, which adds no instruction to an
exit) say how many distinct 4 KiB pages of `struct dosvm` one exit
touches; rerun on these sources (`dosvm_exit_bench` `exit_cost` rows, host
instructions identical to fx-exitcost's "after" column, 1,650-4,603 per
exit): 9-10 for a fast OPL/PIC/PIT exit, 12-14 for an ordinary one (PUSHF,
POPF, timer, reflected INT), 17 for an INT 31h. Besides those, an exit
touches about 3-6 further 4 KiB kernel data pages (stack, GDT/IDT/TSS in
block 1, `.data` statics) and roughly 12-20 kernel text pages (the exit
path `isr_common` ... `dosvm_trap_fast` ... `dpmi_lean_retire` spans
`C0147000h-C0435000h` in block 0).

| Per exit | Before | After |
| --- | --- | --- |
| `struct dosvm` data TLB entries (4 KiB array, 64 entries shared with the game) | 9-17 | 0 (1-2 entries of the separate 8-entry 4 MiB array: slot 1 straddles 12 MiB) |
| Other `.bss` state in 8-16 MiB (`g_current`, critical-section, PIT/OPL, cpustat) | 2-5 | 0 (same two 4 MiB entries) |
| Remaining 4 KiB kernel data entries | 3-6 | 3-6 (block 1, stacks) |
| Kernel text (instruction TLB, 32 entries) | 12-20, flushed by every CR3 load | 12-20, kept across CR3 loads (global) |
| Page walk of a 4 MiB page | - | one PDE read instead of PDE + PTE |

With the game evicting the monitor between exits (the fx-exitcost
observation), each removed 4 KiB data TLB miss saves a two-level walk:
about 20-40 clocks when the PDE/PTE lines are in the Pentium III-M's L2,
about 150 when they come from memory (PC133 SDRAM, about 130 ns at
1.13 GHz). Twelve to twenty fewer walks per exit are 0.2-2.7 us of the
T23's 8.1 us lean OPL exit and 23 us PUSHF exit: the high end applies when
the game's working set has also pushed the page tables out of the caches,
which the 77-91x host ratio suggests. Task-switch exits (`switch` 3,740 and
`timer` 3,356 per 5 s in Duke Nukem 3D) also keep the kernel text and data
translations they used to refill after each CR3 load. Side effect: on a
512 MiB machine about 125 page tables (500 KiB) stay free in ZONE_DMA
(<16 MiB), where the T23 trial had 574 free pages. The next trial's
`[mm] tlb` record and `vm_perf_phase` rows measure the real split.

## Risks and limits

- Kernel text is not on 4 MiB pages (layout, see above); the ITLB pressure
  stays, only the flush on CR3 loads goes.
- A BIOS whose MTRRs split RAM blocks keeps those blocks on 4 KiB entries
  (by design); the boot record's `large_pages` shows it.
- An E820 map with RAM shared with a UMA framebuffer keeps the
  framebuffer's blocks on 4 KiB entries (the alias rule).
- Any future code that writes a kernel leaf outside `kmap`/`kunmap`, sets
  G or PS on a user entry, or remaps a 4 MiB page must follow the audit
  above; the sampler catches the user case at run time.

## Tests (all `nice -n 19`, worktree, final sources)

- `scripts/test/host_kernel_tests.sh` (full: memory, pager, `v86`, `dosvm`
  groups, DOS memory and extenders): rc=0. SUMMARY dos-file-api 7/0,
  joystick 3/0, dosvm 19/0, audio 12/0, H57 17/0, dos-unified-file 1/0;
  `kernel_pde_test` 1,117 checks PASS; `mtrr_test` 10,758 checks PASS;
  `ledger_test` normal/strict PASS (27,450/27,440 checks); PASS M3; PASS M4
  pager (240,110,412 checks); v86/firmware 7,251,298 checks PASS;
  `dosvm_exit_bench` PASS; DOSMEM PASS; DOSX PASS.
- `tests/host/dos/run_unified_file.sh --deice` (nice 10): H57 17 groups,
  0 failed.
- `scripts/test/host_fs_tests.sh`: filesystem 71 groups, 0 failed.
- The changed kernel units (`core/vmm.c`, `core/mtrr.c`, `core/main.c`,
  `core/reboot.c`, `probes/probes.c`) compile with `build_kernel.py`'s
  flags; `tests/host/ndis/test_loader.py` (i686 objects incl. `vmm.c`) OK;
  `tests/host/ndis/test_userhost.py` (extracts `vmm_cache_alias_ok` and the
  user-space part of `vmm.c`) OK.
- Not run here (rules): QEMU, the image build. The first boot of an image
  with this change should show `[mm] tlb pse=1 pge=1 large_pages=N` on the
  serial log; on QEMU TCG and on the T23 both CPUID bits are present.
