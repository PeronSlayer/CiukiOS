/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tdfxfin Part 13 (review r1 finding 15): host reference for the
 * original PLL searches. The kernel runs Glide's sst1InitComputeClkParams
 * at run time (voodoo_hw.c, voodoo_upstream.h); this fixture looks up the
 * integers that the same routines compute on the build host
 * (voodoo_clocks.inc, regenerated and compared by test_voodoo.py
 * test_glide_clocks), so the tests can check the kernel's results. The TI
 * search applies to a Voodoo2 with a TI DAC, the AT&T search otherwise;
 * NULL for a clock the init library never requests. */
#ifndef VOODOO_CLOCKS_FIXTURE_H
#define VOODOO_CLOCKS_FIXTURE_H
#include <stdbool.h>
#include <stddef.h>
#include "../../src/kernel/drivers/video/voodoo/voodoo_hw.h"
#include "voodoo_clocks.inc"
static inline const struct voodoo_clk *voodoo_clock_params(enum voodoo_chip chip, enum voodoo_dac dac, uint32_t khz)
{
    bool ti = chip == VOODOO_CVG && dac == VOODOO_DAC_TI;
    const struct voodoo_clk *t = ti ? voodoo_clk_ti : voodoo_clk_att;
    size_t n = ti ? sizeof(voodoo_clk_ti) / sizeof(*t) : sizeof(voodoo_clk_att) / sizeof(*t);
    for (size_t i = 0; i < n; i++)
        if (t[i].khz == khz) return &t[i];
    return 0;
}
#endif
