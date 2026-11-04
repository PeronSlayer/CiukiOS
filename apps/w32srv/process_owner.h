/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Internal broker adapter to the native process snapshot. */
#ifndef W32SRV_PROCESS_OWNER_H
#define W32SRV_PROCESS_OWNER_H
#include <ciuki/proc.h>
static uint32_t wr_process_owner(uint32_t pid,uint64_t *start)
{
    struct { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; } snapshot;
    int n=ciuki_proc_list(&snapshot,sizeof(snapshot));
    if(n<0)return 1117;
    if((unsigned)n>CIUKI_PROCESS_MAX || snapshot.system.version!=CIUKI_PROC_VERSION ||
       snapshot.system.size!=sizeof(snapshot.system) || snapshot.system.records!=(unsigned)n ||
       snapshot.system.processes!=(unsigned)n)return 13;
    for(int i=0;i<n;i++) {
        const struct ciuki_proc_record *r=&snapshot.records[i];
        if(r->version!=CIUKI_PROC_VERSION || r->size!=sizeof(*r))return 13;
        if(r->pid!=pid)continue;
        if(r->state==CIUKI_PROC_ZOMBIE)return 1168;
        if(r->state!=CIUKI_PROC_LIVE && r->state!=CIUKI_PROC_STOPPING)return 13;
        *start=r->start_tick;return 0;
    }
    return 1168;
}
#endif
