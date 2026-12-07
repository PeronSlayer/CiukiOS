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
