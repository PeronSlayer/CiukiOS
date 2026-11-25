/* Platform bound for upstream's indexed PLL polls. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "radeon.h"

/* Selector writes in RADEONINPLL interrupt the shared MMIO read supervisor.
 * Keep the upstream access itself; bound the complete indexed transaction.
 * Callers propagate FALSE before writing an atomic update to a busy PLL. */
int ciuki_radeon_wait_pll(ScrnInfoPtr scrn, unsigned reg, uint32_t busy)
{
    struct xddx *p = xddx_current;
    if (!p || p->fault || !p->sv->now_us) return FALSE;
    uint64_t start = p->sv->now_us(p->sv->ctx);
    for (unsigned n = 0; n < 1000000; n++) {
        if (!(RADEONINPLL(scrn, (int)reg) & busy)) return TRUE;
        if ((n & 63u) == 63u && p->sv->now_us(p->sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) break;
    }
    p->fault = "pll_timeout";
    p->engine_timeouts++;
    return FALSE;
}

/* ATOM's process-fatal error is a latched display-owner fault here. Further
 * firmware commands must not run while the caller unwinds that failure. */
int ciuki_radeon_faulted(void) { return !xddx_current || xddx_current->fault != NULL; }
