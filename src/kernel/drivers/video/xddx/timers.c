/* Pinned X server timers, owned by the running server instance.
 * See PATCHES.md O1-O8. SPDX-License-Identifier: MIT */
#include "xddx.h"
struct _OsTimerRec {
    OsTimerPtr next;
    CARD32 expires, delta;
    OsTimerCallback callback;
    pointer arg;
    unsigned long owner;
};
#define timers (xddx_current->timers)
#define GetTimeInMillis xddx_time
#include "gen/WaitFor.c.inc"
#undef GetTimeInMillis
#undef timers
void xddx_timer_release(unsigned long owner)
{
    if (!xddx_current) return;
    OsTimerPtr *link = &xddx_current->timers;
    while (*link) {
        OsTimerPtr t = *link;
        if (owner == ~0ul || t->owner == owner) { *link = t->next; t->next = NULL; }
        else link = &t->next;
    }
}
