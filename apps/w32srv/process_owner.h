/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Internal broker adapter to the native process snapshot. */
#ifndef W32SRV_PROCESS_OWNER_H
#define W32SRV_PROCESS_OWNER_H
#include <ciuki/proc.h>
#include <stdlib.h>
static uint32_t wr_process_owner(uint32_t pid,uint64_t *start)
{
    /* The full snapshot exceeds the 4 KiB stack frame limit: heap, per call. */
    struct proc_snapshot { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; };
    struct proc_snapshot *snapshot=malloc(sizeof(*snapshot));
    if(!snapshot)return 8;
    uint32_t result=1168;
    int n=ciuki_proc_list(snapshot,sizeof(*snapshot));
    if(n<0)result=1117;
    else if((unsigned)n>CIUKI_PROCESS_MAX || snapshot->system.version!=CIUKI_PROC_VERSION ||
       snapshot->system.size!=sizeof(snapshot->system) || snapshot->system.records!=(unsigned)n ||
       snapshot->system.processes!=(unsigned)n)result=13;
    else for(int i=0;i<n;i++) {
        const struct ciuki_proc_record *r=&snapshot->records[i];
        if(r->version!=CIUKI_PROC_VERSION || r->size!=sizeof(*r)){result=13;break;}
        if(r->pid!=pid)continue;
        if(r->state==CIUKI_PROC_ZOMBIE)result=1168;
        else if(r->state!=CIUKI_PROC_LIVE && r->state!=CIUKI_PROC_STOPPING)result=13;
        else {*start=r->start_tick;result=0;}
        break;
    }
    free(snapshot);
    return result;
}
#endif
