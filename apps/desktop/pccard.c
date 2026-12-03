/* SPDX-License-Identifier: MIT
 * fx-cardbus round 2 (docs/design/pccard-cardbus.md 8): the PC Card sockets
 * for the shell's taskbar control (shell_pccard.inc). Windows 98's control
 * followed Card Services' insertion and removal events; call 107 has no
 * event, so the record is read once a second while the machine has sockets
 * and its generation tells the shell when something moved. A machine without
 * sockets (or a kernel without the call) is asked once. */
#include "pccard.h"
#include "desktop.h"
#include "worker_role.h"
#include "../control/job.h"
#include <errno.h>
#include <string.h>
#ifdef __i386__
#include <ciuki/devices.h>
static int native_call(struct ciuki_pccard_control *c) { return ciuki_pccard(c) ? -(errno ? errno : EIO) : 0; }
int (*desk_pccard_call)(struct ciuki_pccard_control *) = native_call;
#else
static int no_call(struct ciuki_pccard_control *c) { (void)c; return -ENOSYS; }
int (*desk_pccard_call)(struct ciuki_pccard_control *) = no_call;
#endif
#define PCCARD_RETRY_NS 10000000000ull   /* a failed QUERY on a machine that has the call */
/* One request at a time; the worker owns `control` until the job is finished. */
static struct {
    struct cp_job job;
    struct ciuki_pccard_control control;
    int error;
} pccard;
static void pccard_work(void *unused)
{
    (void)unused; desk_worker_role("pccard");
    pccard.error = desk_pccard_call(&pccard.control);
}
static void pccard_prepare(unsigned operation, unsigned socket)
{
    memset(&pccard.control, 0, sizeof(pccard.control));
    pccard.control.version = CIUKI_PCCARD_VERSION; pccard.control.size = sizeof(pccard.control);
    pccard.control.operation = operation; pccard.control.socket = socket;
}
static void pccard_result(struct desktop *d)
{
    const struct ciuki_pccard_control *c = &pccard.control;
    if (c->operation == CIUKI_PCCARD_STOP) {
        desk_shell_pccard_stopped(d, c->socket, pccard.error ? pccard.error : c->result);
        d->pccard_next_ns = 0;   /* the stopped state at once: the icon, the falling beep */
        return;
    }
    if (pccard.error == -ENOSYS || pccard.error == -ENODEV ||
        (!pccard.error && (c->info.version != CIUKI_PCCARD_VERSION || !c->info.socket_count))) {
        d->pccard_next_ns = UINT64_MAX;   /* sockets are not hot-plugged */
        return;
    }
    if (pccard.error) { d->pccard_next_ns = d->now_ns + PCCARD_RETRY_NS; return; }
    d->pccard_next_ns = d->now_ns + SH_PCCARD_PERIOD_NS;
    desk_shell_pccard_update(d, &c->info);
}
static int pccard_run(struct desktop *d)
{
    if (d->wake) return cp_job_start(&pccard.job, pccard_work, NULL, d->wake, d->wake_ctx);
    pccard_work(NULL); pccard_result(d);   /* synchronous adapter for host models without an event loop */
    return 0;
}
/* Shutdown: 1 once no call is in flight. A finished job is joined here and
 * its result dropped (the session is ending). */
int desk_pccard_idle(void)
{
    if (cp_job_ready(&pccard.job)) cp_job_finish(&pccard.job);
    return !pccard.job.started;
}
uint64_t desk_pccard_deadline(const struct desktop *d)
{
    if (!d->shell || pccard.job.started || d->pccard_next_ns == UINT64_MAX || d->v3_lease_state) return UINT64_MAX;
    return d->pccard_next_ns ? d->pccard_next_ns : d->now_ns;
}
void desk_pccard_service(struct desktop *d)
{
    if (!d->shell) return;
    if (cp_job_ready(&pccard.job)) { cp_job_finish(&pccard.job); pccard_result(d); }
    if (pccard.job.started) return;
    if (d->sh.want_pccard_stop) {
        unsigned socket = (unsigned)d->sh.want_pccard_stop - 1;
        d->sh.want_pccard_stop = 0;
        if (!(d->power.state && d->power.prepared)) {   /* as media removal: not while the session ends */
            pccard_prepare(CIUKI_PCCARD_STOP, socket);
            int e = pccard_run(d);
            if (e) desk_shell_pccard_stopped(d, socket, e);
            if (pccard.job.started) return;
        }
    }
    /* fx-scperf: nothing behind a program that holds the screen (the record
     * is read again when the lease ends, as Windows 98's shell does no work
     * behind an exclusive full-screen program). */
    if (d->v3_lease_state) return;
    if (d->pccard_next_ns == UINT64_MAX || (d->pccard_next_ns && d->now_ns < d->pccard_next_ns)) return;
    pccard_prepare(CIUKI_PCCARD_QUERY, 0);
    if (pccard_run(d)) d->pccard_next_ns = d->now_ns + PCCARD_RETRY_NS;
}
