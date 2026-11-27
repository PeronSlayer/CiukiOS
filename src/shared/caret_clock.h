/* SPDX-License-Identifier: MIT
 * Private caret clock shared by native, shell and compatibility renderers.
 * next == 0 means a visible phase must be armed; UINT64_MAX means steady.
 */
#ifndef CIUKI_CARET_CLOCK_H
#define CIUKI_CARET_CLOCK_H
#include <stdint.h>
static inline uint64_t du_caret_after(uint64_t now, unsigned ms)
{
    uint64_t delta=(uint64_t)ms*1000000;
    return !ms || UINT64_MAX-now<delta ? UINT64_MAX : now+delta;
}
static inline int du_caret_step(uint64_t now, unsigned ms, int active,
                               int *on, uint64_t *next)
{
    int before=*on;
    if (!active) { *on=1; *next=0; }
    else if (!ms) { *on=1; *next=UINT64_MAX; }
    else if (!*next || *next==UINT64_MAX) { *on=1; *next=du_caret_after(now,ms); }
    else if (now>=*next) { *on=!*on; *next=du_caret_after(now,ms); }
    return before!=*on;
}
#endif
