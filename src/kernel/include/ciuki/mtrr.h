/* LFB cache policy (UP only).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MTRR_H
#define CIUKI_MTRR_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>

/* Once, before the first LFB mapping; further calls reuse the boot decision.
 * False means keep UC. Does not change PAT or any valid BIOS range. */
bool mtrr_framebuffer_enable(uint32_t phys, uint32_t bytes);
/* Runtime only: caller has quiesced/revoked ALL LFB aliases after firmware.
 * Replan for confirmed geometry, reusing only verified OS-owned pairs. */
bool mtrr_framebuffer_reconfigure(uint32_t phys, uint32_t bytes);
/* fx-animfluid round 4: true when [phys, phys + bytes) lies wholly inside the
 * framebuffer's programmed write-combining range (its covered prefix), so a
 * PAT-index-0 alias of it is WC (Intel SDM Vol. 3A Table 12-7: MTRR WC with
 * page WB gives WC). Read-only: no MSR is read or written. */
bool mtrr_framebuffer_covers(uint32_t phys, uint32_t bytes);
/* fx-animfluid round 4: grow the current WC range (same base) to cover
 * [phys, phys + bytes) with the frame's aliases still mapped; refused, with
 * nothing changed, unless the new plan covers all of it. True when the range
 * is write-combined afterwards. Thread context, UP. */
CKM_EXPORT bool mtrr_framebuffer_extend(uint32_t phys, uint32_t bytes);
/* fx-tlb: true when one memory type covers [base, base + size): size is a
 * power of two of at least 4 KiB, base is size-aligned, every enabled
 * variable range holds all or none of its 4 KiB granules and no fixed range
 * applies (Intel SDM Vol. 3A 12.11.9; Pentium III erratum E106). */
bool mtrr_range_uniform(uint32_t base, uint32_t size);
/* fx-gpuplat round 4: PAT index 1 (PWT alone) made write-combining once,
 * lazily (Linux v6.1.100 pat_init's errata-safe layout; mtrr.c). True when
 * a PWT-only entry is WC; false keeps the power-on PAT (no WC for RAM
 * pages: callers fall back to UC-, PCD alone, as Linux without PAT).
 * fx-patwc: false, nothing written, on the PAT-erratum CPUs
 * (mtrr_pat_wc_erratum), where Linux turns PAT off. Thread context, UP;
 * interrupts are off while it programs. */
CKM_EXPORT bool mtrr_pat_write_combining(void);
/* fx-voodoo12 round 3: the variable pairs Glide programs for a 3dfx
 * Voodoo add-in board on a CPU whose PAT gives no WC (mtrr.c): WC over
 * [phys, phys + wc_bytes) and, when uc_bytes is nonzero, UC over
 * [phys, phys + uc_bytes); both or nothing. Powers of two, phys aligned.
 * True when the range is write-combined (pairs programmed or already
 * present); a UC- PTE (PCD) under it is then WC (SDM Table 12-7).
 * fx-patwc: one entry per range (up to eight); a repeated call for the
 * same range answers its first result. Round 2: a refusal another holder's
 * release can lift (no-free-range, range-in-use) is not kept, so a later
 * call retries, and kept refusals never fill the table. Thread context, UP. */
CKM_EXPORT bool mtrr_device_write_combining(uint32_t phys, uint32_t wc_bytes, uint32_t uc_bytes);
/* fx-bciwc round 2, fx-patwc: the holder of [phys, phys + wc_bytes) gives
 * it back with its UC part: the pairs it programmed are disabled (a pair
 * already present is kept) and the next request is decided afresh. Its WC
 * aliases are revoked first. Round 2: the pairs stay while an
 * arch_phys_wc_add use of the same range remains. True when released
 * cleanly (or left to those uses). Thread context. */
CKM_EXPORT bool mtrr_device_release(uint32_t phys, uint32_t wc_bytes);
/* fx-bciwc round 2: true on the Intel CPUs on which Linux v6.1 turns PAT
 * off for its WC erratum (family 6, model < 15; mtrr.c). Read-only; since
 * fx-patwc mtrr_pat_write_combining is false on them. */
bool mtrr_pat_wc_erratum(void);
/* fx-patwc: every page of [phys, phys + bytes) write-combined by a variable
 * MTRR this module holds (the framebuffer's or a device entry's WC range
 * outside its UC part). Read-only, no MSR access. */
bool mtrr_wc_covers(uint32_t phys, uint32_t bytes);
/* fx-patwc: Linux arch_phys_wc_add/arch_phys_wc_del (mtrr.c): 0 when no
 * MTRR is needed (the PAT gives WC, or the framebuffer's pairs hold the
 * range), MTRR_PHYS_WC_OFFSET + n for a device pair, negative errno when
 * refused (the range then stays UC). Round 2: a range over the frame grows
 * or replaces the framebuffer's pairs (one enclosing pair, else up to the
 * real video memory); a range over a display controller's memory BAR gets
 * no device pair; each add of a device pair counts one use. del gives one
 * use back (the pair goes with the last) and answers whether the handle
 * named a live use; it ignores 0 and negative handles. */
#define MTRR_PHYS_WC_OFFSET 1000
CKM_EXPORT int mtrr_phys_wc_add(uint32_t phys, uint32_t bytes);
CKM_EXPORT bool mtrr_phys_wc_del(int handle);
CKM_EXPORT void framebuffer_write_drain(void);
uint64_t framebuffer_cycles(void); /* caller checks TSC support/calibration */
#endif
