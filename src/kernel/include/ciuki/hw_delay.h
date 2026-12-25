/* fx-q3audio: driver waits of the upstream sleeping kind (usleep(), msleep()).
 *
 * Upstream X.Org DDX drivers wait with usleep(): the X server process sleeps
 * and every other process, the sound server included, keeps the CPU
 * (POSIX usleep "suspends execution of the calling thread"). The CiukiOS
 * kernel is non-preemptible (docs/design/execution-abi.md), so the port's
 * busy wait in udelay-sized steps (fx-q3front) held the CPU for the whole
 * interval: SavageGEReset in LeaveVT (xf86-video-savage 2.3.9
 * savage_driver.c, usleep(10000) up to 4 per round) kept the desktop task in
 * the kernel for 161-174 ms at every Quake III lease return on the trial
 * machine, past the 30-period (160 ms) audio lead: one transport underrun per
 * return (fx-q3audio validation record).
 *
 * The f0-42 contract (win98-class-resource-management.md, R1) allows at most
 * 1 ms between safe points. hw_delay_us waits the whole interval in steps of
 * at most step_us (<= 1000, 50 us with IF=0 as udelay requires) and offers a
 * kernel safe point after every step: kpreempt_point() lets the audio refill
 * and any other ready task of higher priority run. fx-kstall's display wait
 * boundary keeps the presenter mutex but lifts its hold; IF=0 and any other
 * preemption hold still exclude scheduling. checkpoint (optional) is the caller's
 * transaction check before each step and after the last one. */
#ifndef CIUKI_HW_DELAY_H
#define CIUKI_HW_DELAY_H
#include <stdint.h>
#include "kernel.h"
#include "sync.h"
#include "task.h"
#include "timing.h"
#define HW_DELAY_STEP_US 1000u
/* Preserve presenter ownership across a register program while allowing the
 * scheduler to service other tasks. Other callers use the ordinary point. */
#pragma weak fbdev_hw_wait_point
extern void fbdev_hw_wait_point(void);
static inline void hw_delay_point(void)
{
    if (fbdev_hw_wait_point) fbdev_hw_wait_point();
    else kpreempt_point();
}
/* Checked accessors cover upstream polls without a delay. Bound elapsed CPU
 * time and reads, including before TSC calibration. */
struct hw_poll_budget { uint64_t start; unsigned reads; };
static inline void hw_poll_point(struct hw_poll_budget *b)
{
    uint64_t now = ktime_cycles();
    uint64_t per_ms = ktime_tsc_per_ms();
    if (++b->reads < 64u && (!per_ms || now - b->start < per_ms / 2u)) return;
    hw_delay_point();
    b->start = ktime_cycles(); b->reads = 0;
}
/* fx-q3cpu2: a bulk store loop (the Savage's faked-DMA page into the BCI,
 * Linux v6.1.100 savage_fake_dma_flush, savage_bci.c 523-558: one BEGIN_BCI
 * per page, then one store per word with nothing between the stores). The
 * loop offers this point once per HW_POLL_BULK_WORDS stores instead of
 * hw_poll_point before every store: on the trial machine the two clock
 * calls a word and the safe point every 64 words cost more than the stores
 * (docs/validation/fx-q3cpu2.md). The R1 bound is the elapsed one,
 * unchanged: a safe point once half a millisecond has passed since the
 * last, observed at most HW_POLL_BULK_WORDS stores late (under 0.5 us a
 * store on the UC bus: 16 us). The access cap of hw_poll_point remains the
 * rule only while the TSC is not calibrated, when no elapsed time can be
 * read; with a calibrated TSC the stores are not counted as accesses.
 * Uncalibrated, the cap is counted in the stores each call passes
 * (`reads += stores`, a yield from 64): the uncached loop passes at most
 * HW_POLL_BULK_WORDS per call, so it yields every 64 stores (every second
 * point); the write-combining store below passes HW_POLL_BULK_WC_WORDS
 * per full part (256 >= 64) and so yields at every such point, every 256
 * stores, not every 64 (a shorter last part only adds to the count).
 * fx-followups7 (q3dm17 review F2): that is the code's real behaviour; it
 * is kept and documented, the bound for that caller being 256 stores. */
#define HW_POLL_BULK_WORDS 32u
/* fx-q3dm17: the same point in the write-combining store (owner.c
 * hw_write_bci_wc, bci_wc.h), once per HW_POLL_BULK_WC_WORDS stores. Each
 * point is two kernel calls (ktime_tsc_per_ms, ktime_cycles: RDTSC). The
 * T23 writes whole lines through the alias at 44-52 ns a word (boot 147
 * [3d] store, both maps), so 32 words were 1.5 us of stores per point and
 * 170k words a frame on q3dm17 took about 5,300 points. The lateness bound
 * of the uncached loop above (32 stores of under 0.5 us: 16 us) is kept:
 * 256 lined stores are 11-13 us at the measured rate, and 102 us at the
 * owner's own "stalled" rate (STORE_STALLED_NS, 400 ns a word), well inside
 * R1's half millisecond. Upstream's loop (savage_fake_dma_flush) has no
 * point at all between the stores of a page. A multiple of both lines (8
 * and 16 words). With no TSC calibration (before timing_calibrate, which
 * runs before the first dispatch, so not on a booted i686 machine) the
 * access cap decides instead: the point yields every 256 stores, at most
 * 256 x 0.4 us = 102 us apart at the stalled rate, still inside R1. */
#define HW_POLL_BULK_WC_WORDS 256u
static inline void hw_poll_bulk_point(struct hw_poll_budget *b, unsigned stores)
{
    uint64_t per_ms = ktime_tsc_per_ms();
    if (per_ms) {
        if (ktime_cycles() - b->start < per_ms / 2u) return;
    } else if ((b->reads += stores) < 64u) return;
    hw_delay_point();
    b->start = ktime_cycles(); b->reads = 0;
}
static inline int hw_delay_us(uint32_t us, uint32_t step_us, int (*checkpoint)(void))
{
    if (!step_us || step_us > HW_DELAY_STEP_US) step_us = HW_DELAY_STEP_US;
    while (us) {
        if (checkpoint) { int c = checkpoint(); if (c) return c; }
        uint32_t part = us > step_us ? step_us : us;
        int e = udelay(part);
        if (e == -EINVAL && part > 50u) { part = 50u; e = udelay(part); } /* IF=0: 50 us steps */
        if (e) return e;
        us -= part;
        hw_delay_point(); /* R1: includes waits serialized by the presenter */
    }
    return checkpoint ? checkpoint() : 0;
}
#endif
