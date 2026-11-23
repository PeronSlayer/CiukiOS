/* fx-animsmooth: apps/desktop/precise_clock.h against a simulated machine:
 * a 1 kHz coarse clock (CiukiOS CLOCK_MONOTONIC) and a time-stamp counter at
 * the T23's 1004 MHz that drops to 733 MHz (SpeedStep on battery) halfway.
 * The desktop reads the clock at irregular moments (frames, turns, sleeps
 * that end on the tick). Checked: the clock never goes back, never reaches
 * the next coarse step, stays within 100 us (a tenth of the coarse step) of the true time while
 * it is read at least every 2 ms once calibrated, measures a 16.4 ms frame within
 * 0.1 ms (the coarse clock reads 16 or 17 ms), follows the rate change
 * within two calibration windows (1.1 s), and restarts after a counter reset.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/precise_clock.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static double mhz=1004.0;
static uint64_t tsc_base_ns, tsc_base;
static uint64_t tsc_at(uint64_t t) { return tsc_base+(uint64_t)((double)(t-tsc_base_ns)*mhz/1000.0); }
static void set_mhz(uint64_t t, double m) { tsc_base=tsc_at(t); tsc_base_ns=t; mhz=m; }
static uint64_t coarse_at(uint64_t t) { return t/1000000ull*1000000ull; }
static uint64_t seed=12345;
static uint64_t rnd(uint64_t n) { seed=seed*6364136223846793005ull+1442695040888963407ull; return (seed>>33)%n; }

int main(void)
{
    struct desk_precise_clock c={0};
    uint64_t t=5000000000ull+123456, last=0, worst=0, worst_late=0;
    tsc_base_ns=t; tsc_base=777777;
    unsigned changed=0;
    /* 4 s of desktop turns: reads 0.05-2 ms apart, a sleep to the next tick now and then */
    while (t<9000000000ull) {
        if (!changed && t>=7000000000ull) { set_mhz(t,733.0); changed=1; }
        if (rnd(10)==0) t=(t/1000000ull+1+rnd(3))*1000000ull+rnd(30000);   /* woke at a tick */
        else t+=50000+rnd(1950000);
        uint64_t v=desk_precise_now(&c,coarse_at(t),tsc_at(t));
        assert(v>=last);                          /* monotonic */
        assert(v<coarse_at(t)+1000000ull);        /* never the next step */
        assert(v>=coarse_at(t));
        last=v;
        uint64_t err=v>t ? v-t : t-v;
        /* after the first window, and outside the two windows after the rate change */
        if (c.windows>=2 && (t<7000000000ull || t>=8100000000ull)) {
            if (err>worst) worst=err;
        }
        if (v<t && t-v>worst_late && c.windows>=2) worst_late=t-v;
    }
    printf("precise clock: %u calibration windows, worst error %llu ns after calibration, scale %.4f ns/cycle (733 MHz: %.4f)\n",
           c.windows,(unsigned long long)worst,(double)c.scale/4294967296.0,1000.0/733.0);
    assert(c.windows>=5);
    assert(worst<100000);
    double rate=(double)c.scale/4294967296.0;
    assert(rate>1000.0/733.0*0.99 && rate<1000.0/733.0*1.01);
    /* a 16.4 ms frame starting just after a tick (the loop woke on it) */
    {
        uint64_t b=9100000000ull+20000; desk_precise_now(&c,coarse_at(b-200000),tsc_at(b-200000));
        uint64_t f0=desk_precise_now(&c,coarse_at(b),tsc_at(b));
        uint64_t mid=b; for (unsigned k=0;k<40;k++) { mid+=400000; (void)desk_precise_now(&c,coarse_at(mid),tsc_at(mid)); }
        uint64_t e=b+16400000ull; uint64_t f1=desk_precise_now(&c,coarse_at(e),tsc_at(e));
        double measured=(double)(f1-f0)/1e6, coarse=(double)(coarse_at(e)-coarse_at(b))/1e6;
        printf("precise clock: a 16.40 ms frame reads %.3f ms (the coarse clock %.0f ms)\n",measured,coarse);
        assert(measured>16.30 && measured<16.50);
        assert(coarse==16.0 || coarse==17.0);
    }
    /* a counter that restarts (a resume): no jump back, interpolation again after a window */
    {
        uint64_t r=9500000000ull; tsc_base=10; tsc_base_ns=r; mhz=733.0;
        uint64_t before=last;
        uint64_t v=desk_precise_now(&c,coarse_at(r),tsc_at(r));
        assert(v>=before && v<coarse_at(r)+1000000ull && !c.scale);
        for (uint64_t u=r;u<r+1000000000ull;u+=700000) v=desk_precise_now(&c,coarse_at(u),tsc_at(u));
        assert(c.scale);
    }
    /* without a counter (another architecture) it is the coarse clock */
    {
        struct desk_precise_clock z={0};
        assert(desk_precise_now(&z,3000000ull,0)==3000000ull && desk_precise_now(&z,2000000ull,0)==3000000ull);
    }
    puts("PASS fx-animsmooth precise clock: monotonic, inside the coarse step, within 100 us once calibrated, follows a SpeedStep rate change, survives a counter reset");
    return 0;
}
