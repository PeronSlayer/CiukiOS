# fx-patwc: the P6 PAT write-combining erratum, every WC user (class audit)

Directive `docs/directives/fx-patwc.md` (2026-12-07). Follows fx-bciwc round 2 (F2), which kept PAT
write-combining away from the Savage BCI alias only. Host evidence only (no QEMU, no hardware).

## Sources (Linux v6.1, read 2026-12-07 from the `v6.1` tag of the gregkh/linux GitHub mirror)

- `arch/x86/kernel/cpu/intel.c` 309-319, `early_init_intel`: "There is a known erratum on Pentium III and Core
  Solo and Core Duo CPUs. " Page with PAT set to WC while associated MTRR is UC may consolidate to UC " Because
  of this erratum, it is better to stick with setting WC in MTRR rather than using PAT on these CPUs. Enable PAT
  WC only on P4, Core 2 or later CPUs." then `if (c->x86 == 6 && c->x86_model < 15) clear_cpu_cap(c,
  X86_FEATURE_PAT);`.
- `arch/x86/mm/pat/memtype.c` 247-249 `pat_bp_init`: without `X86_FEATURE_PAT`, `pat_disable("PAT not
  supported by the CPU.")`; 297-317 `init_cache_modes`: "No PAT. Emulate the PAT table ... When WC or WP is
  used, it is redirected to UC-"; 606-610 `memtype_reserve`: without PAT the request is taken as is.
- `arch/x86/kernel/cpu/mtrr/mtrr.c` 565-598 `arch_phys_wc_add`/`arch_phys_wc_del`: `if (pat_enabled() ||
  !mtrr_enabled()) return 0;` else `mtrr_add(base, size, MTRR_TYPE_WRCOMB, true)`, the register plus
  `MTRR_TO_PHYS_WC_OFFSET` (1000) as the handle, "Failed to add WC MTRR ... performance may suffer" on
  refusal; 341-379 `mtrr_add_page`: an overlap is refused ("overlaps existing", "type mismatch") unless the new
  range encloses or equals one of the same type; 514-519 `mtrr_del_page`: the pair is cleared when its use
  count reaches zero.
- `arch/x86/kernel/cpu/mtrr/generic.c` 862-898 `generic_validate_add_page`: base aligned on the size.
- `drivers/gpu/drm/radeon/radeon_object.c` 390-414 (`radeon_bo_init`/`radeon_bo_fini`: VRAM aperture),
  `drivers/gpu/drm/nouveau/nouveau_ttm.c` 319-364 (BAR1), `drivers/gpu/drm/i915/gt/intel_ggtt.c` 77 and 784
  (GMADR): the drivers' `arch_phys_wc_add`/`arch_phys_wc_del` pairs.
- `arch/x86/mm/pat/set_memory.c` `_set_pages_array`: "If WC, set to UC- first and then WC".
- Intel SDM Vol. 3A Tables 12-6/12-7 (PCD alone under MTRR WC is WC, under MTRR UC is UC) and 12.11.4.1 (UC
  wins over WC in overlapping variable ranges), as already cited by `core/mtrr.c`.

The Intel specification updates themselves were not fetched; the erratum text above is Linux's quotation.

## Decision

On the erratum CPUs (`mtrr_pat_wc_erratum`: GenuineIntel, family 6, model < 15 with the extended-model bits;
Pentium Pro, II, III, III-M, Pentium M, Core Solo/Duo) CiukiOS behaves as Linux with PAT disabled:

1. `mtrr_pat_write_combining` refuses, nothing written: `[mm] pat write-combining result=pat-erratum
   cpu=<CPUID.1:EAX>`. Every user takes its existing no-PAT path (`vmm_cache_pte(VMM_CACHE_WC)` = PCD, UC-).
2. Device memory is WC only under a variable MTRR this kernel holds: the framebuffer's pairs, or a device
   pair (`mtrr_device_write_combining`, now one entry per range, eight entries, each released by its holder).
   `vmm_ioremap` reports WC only there (`mtrr_wc_covers`).
3. The Linux DRM ports' `arch_phys_wc_add`/`arch_phys_wc_del` (previously a no-op macro) reach
   `mtrr_phys_wc_add`/`mtrr_phys_wc_del`: nothing with PAT WC; at the framebuffer's base the framebuffer's
   pairs grow (`mtrr_framebuffer_extend`); a range that holds the frame elsewhere is refused (`[mm] mtrr phys wc
   ... result=framebuffer-range`); any other range gets a device pair, given back at del.
4. RAM pages (linuxdrm TT/AGP `set_caching` WC) follow lead decision N7 for CPUs without PAT WC: kept
   write-back with the AGP coherence flushes, where Linux would make them UC- (see the report's decision 1).

MTRR budget: device requests take only variable pairs that are not valid, refuse any overlap with a valid
pair (BIOS, framebuffer, another device) unless an exactly equal pair of the same type exists that no
CiukiOS holder owns, refuse E820 ranges other than reserved, and the framebuffer's (re)plan never touches
device pairs (they are valid). The Voodoo binding now gives its WC/UC pairs back at stop and at a refused
binding; the Savage BCI release (fx-bciwc) is unchanged.

Inventory, fixes, tests and the trial records to check: `build/codex/patwc-report.md` in the lane worktree.

## Round 2 (2026-12-07, review of 071f2737e; lead decisions on the report's questions)

Sources added (same `v6.1` tag, re-read 2026-12-07; SHA-256 of the copies: `mtrr/mtrr.c` `9665e88f...`,
`mtrr/generic.c` `bd648ba8...`, `pat/memtype.c` `4dd267bc...`, `pat/set_memory.c` `c64a3ff7...`):

- `arch/x86/kernel/cpu/mtrr/mtrr.c` 341-394 `mtrr_add_page`: a new range that encloses one existing range of
  the same type replaces it (`replace = i`, 355-358; `get_free_region` hands back that register, which takes
  the new range and the old use count, 381-392); a range enclosed by an existing one of the same type counts
  a use of it (366-378, `++mtrr_usage_table[i]`); 518-519 `mtrr_del_page` clears the register when its count
  reaches zero.
- `arch/x86/kernel/cpu/mtrr/generic.c` 862-898 `generic_validate_add_page`: one naturally aligned power of two
  per register (`lbase != last` refused).
- `arch/x86/mm/pat/set_memory.c` 2152-2196 `_set_pages_array` (2171-2182: "If WC, set to UC- first and then
  WC"), with `arch/x86/mm/pat/memtype.c` 297-317 (without PAT, WC is redirected to UC-) and 606-610
  (`memtype_reserve` without PAT takes the request as is): on a CPU without PAT, `set_pages_array_wc` leaves
  the pages UC-.

Decisions and changes:

1. **RAM pages on the erratum CPUs follow Linux (decision 1, review F1).** `ldk_set_caching`
   (`linuxdrm/kernel.c`) turns a write-combining request into UC- (PCD) in the direct map when
   `mtrr_pat_wc_erratum()` holds, answers 0 and records once `[linuxdrm] write-combining of RAM pages
   unavailable (PAT erratum CPU): pages uncached (UC-), as Linux without PAT` (stat `caching_uc_minus`). The
   layer records the run as WC, whose every alias (`vmm_cache_pte(WC)` = PCD, the vmaps of the pages' own
   type, the client frames) is UC- as well; nothing is kept write-back, so the per-request `wbinvd` of N7
   (`linuxdrm/device.c`, `agp.c` `ldrm_agp_coherence`) no longer runs for them. N7 (write-back plus the AGP
   coherence flushes) stays for every other CPU whose PAT gives no WC.
2. **PAT not programmed on the erratum CPUs (decision 2):** accepted, unchanged.
3. **Use counts (decision 3, review F5).** `arch_phys_wc_add` counts one use per add of an identical range
   or of a range inside an existing device pair; `arch_phys_wc_del` gives one back and the pair goes with
   the last. The direct holders (Savage BCI, which re-asks at every remap and releases once; Voodoo) hold one
   flag, not a count; the pair goes when neither a direct holder nor a use is left (`result=shared` while one
   remains). `mtrr_phys_wc_del` now answers whether the handle named a live use (the kernel's
   `phys_wc_pairs` statistic counts only those). A stale handle whose entry another `arch_phys_wc_add`
   holder reused can still take one of its uses, as a reused register can on Linux.
4. **A BAR larger than the VBE memory (decision 4, review F2).** `mtrr_phys_wc_add` over the frame tries, in
   order: one naturally aligned power-of-two pair over the whole request that encloses the frame and every
   framebuffer pair and lies inside one PCI memory BAR (`framebuffer_enclose`: the framebuffer's pairs are
   retired and the new one written in one SDM 12.11.8 sequence, so the frame stays WC; `range_safe` refuses
   other valid pairs and non-reserved E820 ranges; the BAR rule keeps the pair off chipset, APIC and firmware
   ranges that E820 may list as reserved); at the frame's base, the extension to the request when the video
   memory holds it; else the partial extension to the video memory really there (bootinfo/VBE extent). The
   boot frame is never left uncached: a refused plan changes nothing. Records: `[display] mtrr wc enclose
   ...`, then `[mm] mtrr phys wc base=... size=... result=enclosed|extended|partial|kept|framebuffer
   covered=<bytes WC from the base>`.
5. **No device pair over a display BAR (review F3).** A request that overlaps a memory BAR of a display
   controller (PCI class 03h) and is not the framebuffer's is refused, `result=display-bar`, so a text-mode
   boot's first mode set (or a display owner moving the frame there) still gets its framebuffer pairs.
   Other BARs (the AGP aperture of the host bridge) keep their device pair.
6. **Transient refusals are retried (review F4).** `no-free-range`, `range-in-use` and `caches-disabled` are
   not kept: the next request for the range is decided afresh. Kept refusals (CPU, MTRR capability, shape,
   E820, readback) answer from the table, and their entries are the first a new range takes, so `no-entry`
   means eight held ranges.

Not changed (recorded): a runtime framebuffer replan (`mtrr_framebuffer_reconfigure`, a mode set) plans the
new frame afresh and may shrink an enclosed or extended range, as it already did for the off-screen
extensions; mappings made under the larger range then run UC (never a wrong type).
