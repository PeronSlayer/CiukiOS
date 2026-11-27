/* The "started by" chain of a process, out of one kernel process list.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef DESK_FG_CHAIN_H
#define DESK_FG_CHAIN_H
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>
#include "desktop.h"
/* fx-xprocwin round 2: the parent chain of PID from one kernel snapshot
 * (SetForegroundWindow, Remarks: "The calling process was started by the
 * foreground process"). A process whose creator has ended belongs to the
 * supervisor (pid 1): its age is reported (struct desk_fg_chain); so is
 * whether INPUT_PID still runs.
 *
 * fx-b2acc: Windows gives a new process this right when it is created, so a
 * creator that ends afterwards takes nothing away. acc-t23 run 4588e9d9
 * (acc-uninstall-win32): Control Panel (pid 13, the foreground) ran the
 * UninstallString through its launch helper (14); uninstall.exe (15), an
 * NSIS uninstaller, copied itself to %TEMP%, started the copy Au_.exe (16)
 * and ended, and the helper with it. When the copy showed its confirmation
 * its ppid named the supervisor, the chain was empty, and the orphan rule
 * (client.c fg_allowed) did not apply because the program of the last press,
 * Control Panel, still ran: "[desktop] foreground refused pid=16 window=6
 * why=activate foreground=13 input=13". The dialog stayed behind Control
 * Panel, nobody answered it and the removal ended with -EAGAIN (-11).
 * The kernel now lists the processes that created each process as they were
 * at its creation (abi.h ciuki_proc_creator_record): an orphan's chain goes
 * on through them, ended or not (a PID is used once in a boot), and through
 * the live chain of the farthest one that still runs.
 *
 * RECORDS: system->records records of STRIDE bytes; the three layouts of
 * call 70 share their first 80 bytes (struct ciuki_proc_record). CREATORS:
 * they are struct ciuki_proc_creator_record. */
static inline const struct ciuki_proc_record *desk_fg_record(const void *records,unsigned n,unsigned stride,uint32_t pid)
{
    for (unsigned k=0;k<n;k++) {
        const struct ciuki_proc_record *r=(const void *)((const uint8_t *)records+(size_t)k*stride);
        if (r->pid==pid && r->state!=CIUKI_PROC_ZOMBIE) return r;
    }
    return NULL;
}
static inline int desk_fg_chain_build(const struct ciuki_proc_system *system,const void *records,unsigned stride,int creators,
                                      uint32_t pid,uint32_t input_pid,struct desk_fg_chain *out)
{
    unsigned n=system->records;
    const struct ciuki_proc_record *at=desk_fg_record(records,n,stride,pid);
    if (!at) return -ESRCH;
    out->count=0; out->orphan_age_ns=UINT64_MAX;
    out->input_alive=input_pid && desk_fg_record(records,n,stride,input_pid)!=NULL;
    while (out->count<DESK_FG_ANCESTORS) {
        if (at->ppid==1 && at->pid!=1) {   /* its creator has ended */
            if (out->orphan_age_ns==UINT64_MAX && system->tick_hz && system->total_ticks>=at->start_tick)
                out->orphan_age_ns=(system->total_ticks-at->start_tick)*(1000000000ull/system->tick_hz);
            const struct ciuki_proc_record *runs=NULL;
            if (creators) {
                const struct ciuki_proc_creator_record *c=(const void *)at;
                for (unsigned k=0;k<CIUKI_PROC_CREATORS && out->count<DESK_FG_ANCESTORS;k++) {
                    if (c->creators[k]<=1) break;   /* none recorded, or the supervisor itself started it */
                    out->up[out->count++]=c->creators[k];
                    runs=desk_fg_record(records,n,stride,c->creators[k]);
                }
            }
            if (!runs) break;
            at=runs; continue;
        }
        if (!at->ppid || at->ppid==at->pid) break;
        out->up[out->count++]=at->ppid;
        at=desk_fg_record(records,n,stride,at->ppid);
        if (!at) break;
    }
    return 0;
}
#endif
