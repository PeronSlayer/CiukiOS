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
