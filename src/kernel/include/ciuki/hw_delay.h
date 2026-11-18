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
 * and any other ready task of higher priority run, and does nothing with IF=0
 * or under a preemption hold. checkpoint (optional) is the caller's
 * transaction check before each step and after the last one. */
#ifndef CIUKI_HW_DELAY_H
#define CIUKI_HW_DELAY_H
#include <stdint.h>
#include "kernel.h"
#include "sync.h"
#include "task.h"
#define HW_DELAY_STEP_US 1000u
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
        kpreempt_point(); /* R1 safe point; a no-op with IF=0 or a preemption hold */
    }
    return checkpoint ? checkpoint() : 0;
}
#endif
