/* Native mode utilities from the pinned server; no X protocol or config parser.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Modes.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

/* Bound CVT's integer products and reject nonfinite/negative refresh rates
 * without trusting comparisons on a signaling NaN. */
static Bool xddx_cvt_valid(int w, int h, float rate)
{
    union { float f; uint32_t u; } r = { rate };
    return w >= 8 && w <= 8192 && h >= 2 && h <= 8192 &&
           !(r.u & 0x80000000u) && r.u < 0x7f800000u &&
           (rate == 0 || (rate >= 1 && rate <= 240));
}
static char *xnfstrdup(const char *text)
{
    size_t n = strlen(text) + 1;
    char *copy = xalloc(n);
    if (copy) memcpy(copy, text, n);
    return copy;
}
void xf86DeleteMode(DisplayModePtr *list, DisplayModePtr mode)
{
    if (!list || !*list || !mode) return;
    if (mode->next && mode->next != mode) mode->next->prev = mode->prev;
    if (mode->prev && mode->prev != mode) mode->prev->next = mode->next;
    if (*list == mode) *list = mode->next == mode ? NULL : mode->next;
    xfree(mode->name); xfree(mode);
}
void xf86SetModeDefaultName(DisplayModePtr mode)
{
    char name[32];
    int n = snprintf(name, sizeof(name), "%dx%d", mode->HDisplay, mode->VDisplay);
    xfree(mode->name);
    mode->name = NULL;
    if (n < 0 || (unsigned)n >= sizeof(name)) return;
    mode->name = xalloc((unsigned)n + 1);
    if (mode->name) memcpy(mode->name, name, (unsigned)n + 1);
}
/* Native messages intentionally use integer clock/timing fields. */
void xf86PrintModeline(int index, DisplayModePtr m)
{
    if (m) xf86DrvMsg(index, X_INFO, "Modeline %s: %d kHz %d %d %d %d %d %d %d %d flags=%x\n",
        m->name ? m->name : "", m->Clock, m->HDisplay, m->HSyncStart, m->HSyncEnd,
        m->HTotal, m->VDisplay, m->VSyncStart, m->VSyncEnd, m->VTotal, m->Flags);
}
#include "gen/xf86Modes.c.inc"
#include "gen/xf86Mode.c.inc"
#include "gen/xf86cvt.c.inc"

/* Same bit-level fixed-rounding service in native and soft-float builds. */
extern uint64_t ciuki_sf_rint(uint64_t);
static double xddx_round_nearest(double number)
{
    union { double f; uint64_t bits; } value = { number };
    value.bits = ciuki_sf_rint(value.bits);
    return value.f;
}
#define rint xddx_round_nearest
#include "gen/xf86gtf.c.inc"
#undef rint
