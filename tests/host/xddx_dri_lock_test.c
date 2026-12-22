/* The generated DRI1 drawable lock wait (xddx/gen/dri_native.c.inc
 * DRIGetSecs..DRISpinLockTimeout, cut by test_xddx.py) on a controlled
 * clock: the server's 500 ms budget ends a contended wait, the attempt count
 * ends it only on a frozen clock, and the lock is never stolen.
 * fx-vialand: the view is xddx/gen/dri.c.inc (generate.py L23); "never stolen"
 * is a lent master's rule, the X server's own master takes the lock after the
 * same budget, as upstream does after its 10 s (steal_case).
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include "xf86drm.h"

#define XDDX_ENGINE_BUDGET_US 500000u
static const char *fault;
static void dri_native_fault(const char *what) { fault = what; }
static bool lent = true;
static bool dri_lent(void) { return lent; }
static uint64_t clock_us, step_us;
static unsigned reads, release_at, stall_at;
static drmLock lock;
static int fake_gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    unsigned n = ++reads;
    if (n > 1 && (!stall_at || n <= stall_at)) clock_us += step_us;
    if (release_at && reads == release_at) lock.lock = 0;
    tv->tv_sec = (long)(clock_us / 1000000u);
    tv->tv_usec = (long)(clock_us % 1000000u);
    return 0;
}
#define gettimeofday fake_gettimeofday
#include "dri_lock_slice.inc"
#undef gettimeofday

static void wait_case(const char *name, uint64_t step, unsigned stall, unsigned release,
                      unsigned expected_reads, bool faults)
{
    fault = NULL; clock_us = 7000000u; step_us = step; reads = 0; release_at = release; stall_at = stall;
    lock.lock = release == 1 ? 0 : DRM_LOCK_HELD | 2u;
    DRISpinLockTimeout(&lock, 1, 10000);
    printf("%s: reads=%u elapsed_us=%llu fault=%s\n", name, reads,
           (unsigned long long)(clock_us - 7000000u), fault ? fault : "none");
    assert(reads == expected_reads);
    if (faults) {
        /* Faulted, the other holder keeps the lock (upstream would steal it). */
        assert(fault && !strcmp(fault, "dri1_drawable_lock_timeout") && lock.lock == (DRM_LOCK_HELD | 2u));
    } else {
        assert(!fault && lock.lock == 1);
    }
}

/* The X server's own master: the same budget, then upstream's take. */
static void steal_case(const char *name, uint64_t step, unsigned expected_reads)
{
    lent = false;
    fault = NULL; clock_us = 7000000u; step_us = step; reads = 0; release_at = 0; stall_at = 0;
    lock.lock = DRM_LOCK_HELD | 2u;
    DRISpinLockTimeout(&lock, 1, 10000);
    printf("%s: reads=%u elapsed_us=%llu lock=%#x\n", name, reads,
           (unsigned long long)(clock_us - 7000000u), (unsigned)lock.lock);
    assert(reads == expected_reads && !fault && lock.lock == 1);
    lent = true;
}

int main(void)
{
    wait_case("free lock", 1000, 0, 1, 1, false);
    /* Released by the holder after nine contended attempts. */
    wait_case("released", 1000, 0, 10, 10, false);
    /* A running clock (1 ms per attempt): the 500 ms budget ends the wait
     * after 500 attempts, beyond the 256 a plain cap would have allowed. */
    wait_case("running clock", 1000, 0, 0, 501, true);
    /* A frozen clock: 256 attempts without progress end the wait. */
    wait_case("frozen clock", 0, 0, 0, 257, true);
    /* The clock stops at 3 ms: the count restarts there, then 256 frozen
     * attempts end the wait (3 running + 255 more). */
    wait_case("clock stops", 1000, 4, 0, 259, true);
    steal_case("own master, running clock", 1000, 501);
    steal_case("own master, frozen clock", 0, 257);
    puts("xddx DRI1 drawable lock budget PASS");
    return 0;
}
