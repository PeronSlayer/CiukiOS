/* fx-endsession round 2: AutoEndTasks, HungAppTimeout and WaitToKillAppTimeout
 * of the user's hive (endtask_settings.h), read on a worker, never on the
 * frame thread.
 *
 * Windows reads them when the end of session begins (ReactOS win32ss/user/
 * winsrv/init.c GetTimeouts runs for every logoff/shutdown), so a value set
 * with a .reg file or REGEDIT counts at the next Shut Down, Restart or Log
 * Off without a new logon. Three reads:
 *  - at logon (endtask_registry_logon), so a session a program begins on the
 *    frame thread (ExitWindowsEx, the restart an installer asks for) has the
 *    user's values;
 *  - the gate (endtask_registry_gate) before a session the shell begins: the
 *    session starts when this read finished, or ENDTASK_READ_NS later with
 *    the values last read if the registry does not answer;
 *  - one more when a session began without the gate (endtask_registry_service
 *    sees it): the timeouts are compared with the clock on every turn, so the
 *    values apply from the moment they arrive.
 * A registry that cannot be reached, or a missing key or value, leaves the
 * Windows defaults (AutoEndTasks 0, 5000 ms, 20000 ms).
 * SPDX-License-Identifier: MIT */
#include "endtask_settings.h"
#define ENDTASK_READ_NS 2000000000ull
static struct {
    struct cp_job job;
    int read_error;
    int wanted;         /* a read is due (logon, a session begun without the gate) */
    int gate;           /* the shell's end of session waits for read number gate_read */
    int covered;        /* the running session has had its read */
    int discard;        /* the read that runs belongs to the user who logged off */
    unsigned completed, gate_read;
    uint64_t gate_deadline_ns;
    struct desk_endtask_registry found;
} endtask_registry;
static void endtask_registry_work(void *unused)
{
    (void)unused; desk_worker_role("endtask-registry");
    endtask_registry.read_error=desk_endtask_registry_read(desk_w32_exchange,&endtask_registry.found);
}
static void endtask_registry_reap(struct desktop *d)
{
    if (!cp_job_ready(&endtask_registry.job)) return;
    cp_job_finish(&endtask_registry.job);
    endtask_registry.completed++;
    if (endtask_registry.discard) { endtask_registry.discard=0; return; }
    if (endtask_registry.read_error) {
        /* The values last read stand (the defaults when none was). */
        fprintf(stderr,"[desktop] end-session settings registry read error=%d: AutoEndTasks=%u HungAppTimeout=%u WaitToKillAppTimeout=%u kept\n",
                endtask_registry.read_error,(unsigned)desk_auto_end(d),(unsigned)(desk_hung_ns(d)/1000000ull),(unsigned)(desk_wait_to_kill_ns(d)/1000000ull));
        return;
    }
    const struct desk_endtask_registry *v=&endtask_registry.found;
    d->endtask=(struct desk_endtask){.set=1,.auto_end=v->auto_end!=0,
        .hung_ns=(uint64_t)v->hung_ms*1000000ull,.wait_to_kill_ns=(uint64_t)v->wait_to_kill_ms*1000000ull};
    fprintf(stderr,"[desktop] end-session settings AutoEndTasks=%u HungAppTimeout=%u WaitToKillAppTimeout=%u registry=%u\n",
            (unsigned)(v->auto_end!=0),(unsigned)v->hung_ms,(unsigned)v->wait_to_kill_ms,v->present);
}
static int endtask_registry_start(struct desktop *d)
{
    if (endtask_registry.job.started) return endtask_registry.discard ? -EBUSY : 0;   /* the read that runs is the one */
    return cp_job_start(&endtask_registry.job,endtask_registry_work,NULL,d->wake,d->wake_ctx);
}
/* 1: the end of session may begin (the values are the hive's, or the
 * registry cannot be asked now); 0: the read is running, ask again. */
static int endtask_registry_gate(struct desktop *d)
{
    endtask_registry_reap(d);
    if (!desk_w32_exchange) return 1;   /* no Win32 service in this program: the defaults */
    if (!endtask_registry.gate) {
        if (endtask_registry_start(d)) return 1;
        endtask_registry.gate=1; endtask_registry.wanted=0;
        endtask_registry.gate_read=endtask_registry.completed+1;
        endtask_registry.gate_deadline_ns=d->now_ns+ENDTASK_READ_NS;
        return 0;
    }
    if (endtask_registry.completed<endtask_registry.gate_read) {
        if (d->now_ns<endtask_registry.gate_deadline_ns) return 0;
        fprintf(stderr,"[desktop] end-session settings registry not answering after %u ms: AutoEndTasks=%u HungAppTimeout=%u WaitToKillAppTimeout=%u kept\n",
                (unsigned)(ENDTASK_READ_NS/1000000ull),(unsigned)desk_auto_end(d),(unsigned)(desk_hung_ns(d)/1000000ull),(unsigned)(desk_wait_to_kill_ns(d)/1000000ull));
    }
    endtask_registry.gate=0; endtask_registry.covered=1;
    return 1;
}
static void endtask_registry_service(struct desktop *d)
{
    endtask_registry_reap(d);
    if (!d->session.state) { if (!endtask_registry.gate) endtask_registry.covered=0; }
    else if (!endtask_registry.covered) { endtask_registry.covered=1; endtask_registry.wanted=1; }
    if (!endtask_registry.wanted || endtask_registry.job.started || !desk_w32_exchange || !d->shell || d->sh.gate) return;
    /* No worker to be had: not tried again on every turn; the next end of
     * session reads through the gate. */
    (void)endtask_registry_start(d);
    endtask_registry.wanted=0;
}
static void endtask_registry_logon(struct desktop *d)
{
    d->endtask=(struct desk_endtask){0};   /* the new user's values, the defaults until they are read */
    endtask_registry.wanted=1; endtask_registry.gate=0; endtask_registry.covered=0;
    endtask_registry.discard=endtask_registry.job.started;
}
static uint64_t endtask_registry_deadline(const struct desktop *d)
{
    (void)d;
    return endtask_registry.gate && endtask_registry.completed<endtask_registry.gate_read ? endtask_registry.gate_deadline_ns : UINT64_MAX;
}
