/* Private self-test routing: only a claimed fixture in a live test scope.
 * The same crash writer is used; the owner's eight log slots are untouched.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREA_FAULT_H
#define CIUKI_AREA_FAULT_H
#include "../areatest/model.h"
static inline int desk_area_fault(const struct desktop *d,const struct ciuki_w32_fault *f)
{
    int owner=d->areatest_scope.owner_slot;
    if(f->kind!=W32_REPORT_CRASH || strcmp(f->exe,"rtfm-fault.exe") ||
       !d->areatest_scope.owner_pid || owner<0 || owner>=DESK_CLIENTS ||
       !d->clients[owner].selftest || d->clients[owner].pid!=d->areatest_scope.owner_pid)return 0;
    for(unsigned n=0;n<d->areatest_scope.count && n<8;n++)
        for(int slot=0;slot<DESK_CLIENTS;slot++)
            if(d->clients[slot].window && d->clients[slot].window_id==d->areatest_scope.windows[n] && d->clients[slot].pid==f->pid)return 1;
    return 0;
}
unsigned desk_area_fault_pending(void);
#pragma weak desk_area_fault_pending
#endif
