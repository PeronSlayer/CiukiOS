/* fx-e500cursor round 2: the framebuffer base an X DDX port receives when its
 * glue maps none of the aperture (Option "SWCursor", or a cursor image that
 * lives in the register page). The port may compute with the pointer (fb
 * registration, its own FbBase + offset arithmetic) but must never store
 * through it. Before round 2 Mach64, Trident and S3 ViRGE handed the address
 * of their own driver state, so a stray store would have corrupted a live
 * kernel object silently. This is a kernel MMIO window reserved with
 * vmm_reserve_mmio and never mapped (no vmm_replace_mmio): every byte of the
 * aperture the port asked for, plus the guard page vmm_reserve_mmio leaves
 * after it, is not present, so a stray store is a kernel page fault whose
 * record names the module's frame (core/vmm.c: reservations come from the
 * MMIO region F8000000h-FF800000h, 4 KiB leaves only, and a reserved range is
 * handed to no other owner until vmm_release_mmio).
 *
 * One window per driver load: reserved at the first framebuffer map, kept
 * across stops (the port may keep the pointer until it is destroyed) and
 * released by the module's exit with its other windows. A later request
 * larger than the reservation is refused (the port's map fails, the DDX is
 * not started) rather than handing a pointer whose tail could be mapped.
 *
 * fx-followups7 (e500cursor L2): the window is as large as the aperture the
 * port asked for (Rage 128 up to 32 MiB, Mach64 8-16 MiB of the MMIO region),
 * so on a crowded region (DOS VBE windows, the Mesa aperture, AGP) the
 * reservation can fail, and a refused map then reads as a bare -ENOMEM that
 * loses the DDX. `refused_bytes` keeps the size of the last refused request
 * (0 after a request that was served) so the driver can name the cause in
 * its start record and reason (aperture_trap_refused, aperture_trap_reason).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_APERTURE_TRAP_H
#define CIUKI_VIDEO_APERTURE_TRAP_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/mm.h>

struct aperture_trap { void *window; uint32_t bytes; uint32_t refused_bytes; };
#define APERTURE_TRAP_REASON "aperture_trap_enomem"

/* The never-mapped base for an aperture of `bytes`, or 0 (refuse the map). */
static inline void *aperture_trap_base(struct aperture_trap *t, uint32_t bytes)
{
    if (!t || !bytes) return 0;
    if (!t->window) {
        t->window = vmm_reserve_mmio(bytes);
        t->bytes = t->window ? bytes : 0;
    }
    if (t->window && bytes <= t->bytes) { t->refused_bytes = 0; return t->window; }
    t->refused_bytes = bytes;   /* reservation failed, or larger than the one held */
    return 0;
}
/* The size of the last request refused, 0 when none (cleared by a request
 * served and by aperture_trap_clear_refusal at the start of an attempt). */
static inline uint32_t aperture_trap_refused(const struct aperture_trap *t)
{ return t ? t->refused_bytes : 0; }
static inline void aperture_trap_clear_refusal(struct aperture_trap *t)
{ if (t) t->refused_bytes = 0; }
/* The start-failure reason when the trap's refusal caused it, else `other`. */
static inline const char *aperture_trap_reason(const struct aperture_trap *t, const char *other)
{ return aperture_trap_refused(t) ? APERTURE_TRAP_REASON : other; }
/* True when p is inside the trap window: the port was given no mapping. */
static inline bool aperture_trap_holds(const struct aperture_trap *t, const void *p)
{
    return t && t->window && (uintptr_t)p >= (uintptr_t)t->window &&
        (uintptr_t)p - (uintptr_t)t->window < t->bytes;
}
/* Module exit: give the reservation back (nothing was ever mapped in it). */
static inline void aperture_trap_release(struct aperture_trap *t)
{
    if (t && t->window) vmm_release_mmio(t->window, t->bytes);
    if (t) { t->window = 0; t->bytes = 0; }
}
#endif
