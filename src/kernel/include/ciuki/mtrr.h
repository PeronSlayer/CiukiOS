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
 * pages: callers fall back to UC-, PCD alone, as Linux without PAT). Thread
 * context, UP; interrupts are off while it programs. */
CKM_EXPORT bool mtrr_pat_write_combining(void);
/* fx-voodoo12 round 3: the variable pairs Glide programs for a 3dfx
 * Voodoo add-in board on a CPU whose PAT gives no WC (mtrr.c): WC over
 * [phys, phys + wc_bytes) and, when uc_bytes is nonzero, UC over
 * [phys, phys + uc_bytes); both or nothing. Powers of two, phys aligned.
 * True when the range is write-combined (pairs programmed or already
 * present); a UC- PTE (PCD) under it is then WC (SDM Table 12-7). Once per
 * boot; later calls answer the first result. Thread context, UP. */
CKM_EXPORT bool mtrr_device_write_combining(uint32_t phys, uint32_t wc_bytes, uint32_t uc_bytes);
/* fx-bciwc round 2: the holder of exactly [phys, phys + wc_bytes) (no UC
 * part) gives it back: the pair it programmed is disabled (a pair already
 * present is kept) and the next request is decided afresh. Its WC aliases
 * are revoked first. True when released cleanly. Thread context, UP. */
CKM_EXPORT bool mtrr_device_release(uint32_t phys, uint32_t wc_bytes);
/* fx-bciwc round 2: true on the Intel CPUs on which Linux v6.1 turns PAT
 * off for its WC erratum (family 6, model < 15; mtrr.c). Read-only. */
bool mtrr_pat_wc_erratum(void);
CKM_EXPORT void framebuffer_write_drain(void);
uint64_t framebuffer_cycles(void); /* caller checks TSC support/calibration */
#endif
