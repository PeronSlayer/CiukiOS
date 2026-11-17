/* SPDX-License-Identifier: MIT
 * Serving loop of the sealed ACCOUNT process; see server.h. Every request
 * reaches the service through acct_frame; a request the service cannot admit
 * gets a status-only CSC1 reply so its client never waits for the kernel's
 * exchange timeout. Received frames are wiped: request bodies carry secrets.
 */
#include "server.h"
#include "production.h" /* sec-own: acct_tree_io, acct_dos_saves_migrate */
#include "kernel_sys.h"
#include "wire.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void note(const char *what, int code)
{
    char line[128];
    if (code) snprintf(line,sizeof(line),"[accounts] %s: %d",what,code);
    else snprintf(line,sizeof(line),"[accounts] %s",what);
    acct_sys_log(line);
}
static void firstboot_refused(struct acct_server *s, int error)
{
    static const char *const names[]={ "recover", "promote", "identity", "entropy-sid",
        "entropy-salt", "generation", "binding", "stage", "tree-digest", "validate-stage",
        "orphans", "reserve", "status", "prepare", "commit", "abort", "checkpoint", "compact", "intent" };
    _Static_assert(sizeof(names)/sizeof(*names)==ACCT_BOOT_STEP_COUNT,"first-boot step names");
    unsigned step=s->service.store.firstboot_step;
    if (step>=ACCT_BOOT_STEP_COUNT) step=ACCT_BOOT_RECOVER;
    unsigned code=error<0?(unsigned)-(int64_t)error:0;
    if (code<128) {
        uint64_t bit=UINT64_C(1)<<(code%64);
        if (s->firstboot_refusals[step][code/64]&bit) return;
        s->firstboot_refusals[step][code/64]|=bit;
    }
    char line[128];
    snprintf(line,sizeof(line),"[accounts] first-boot step=%s error=%d",names[step],error);
    acct_sys_log(line);
}
static void firstboot_promoted(struct acct_server *s)
{
    s->firstboot_pending=0;
    char line[128];
    snprintf(line,sizeof(line),"[accounts] first boot: provisioning seed promoted retries=%llu",
             (unsigned long long)s->firstboot_retries);
    acct_sys_log(line);
}
/* Status-only reply to a complete request: same header (service, operation,
 * id and the pair's endpoint generation), reply flag, no body. */
static void refuse(int fd, const uint8_t *request, int status)
{
    struct ciuki_message m; memset(&m,0,sizeof(m));
    memcpy(m.data,request,64);
    w32(m.data+20,2); w32(m.data+36,0); w32(m.data+48,(uint32_t)status); w32(m.data+52,0); w32(m.data+56,0);
    m.length=64;
    (void)acct_sys_channel_send(fd,&m);
}
static int request_complete(const struct ciuki_message *m)
{
    const uint8_t *h=m->data;
    return m->length>=64 && a32(h+20)==1 && a32(h+56)+a32(h+36)==a32(h+52);
}
static void drop_exchanges(struct acct_server *s)
{
    for (unsigned i=0;i<8;i++)
        if (s->transport.exchanges[i].occupied)
            acct_transport_drop(&s->transport,&s->service,s->transport.exchanges[i].endpoint);
    memset(&s->transport,0,sizeof(s->transport));
}
/* Faulted storage or teardown: no exchange may outlive the service state. */
static void server_reset(struct acct_server *s)
{
    if (!s->opened) return;
    drop_exchanges(s);
    acct_service_close(&s->service);
    s->opened=0;
}
static void link_closed(struct acct_server *s, int fd)
{
    if (s->opened) acct_transport_drop(&s->transport,&s->service,fd);
    (void)acct_kernel_adapter_retire(&s->kernel,fd); /* deferred while referenced */
}

/* sec-own: old machine DOS title data (sec-k05 legacy store) moves into the
 * first administrator's profile once accounts are published; restartable at
 * every open. A failure is reported and never closes the service. */
#pragma weak acct_dos_saves_migrate /* harnesses without owner_kernel.c */
static void migrate_dos_saves(struct acct_server *s)
{
    if (!s->tree || !acct_dos_saves_migrate) return;
    const struct acct_db *d=&s->service.db; uint32_t uid=0;
    for (unsigned i=0;i<d->count;i++)
        if (d->records[i].uid>=1000 && d->records[i].groups==ACCT_ADMIN && (!uid || d->records[i].uid<uid)) uid=d->records[i].uid;
    if (!uid) return;
    char root[64]={0}; struct acct_owner_binding b; memset(&b,0,sizeof(b));
    const struct acct_store *st=&s->service.store;
    int e=st->owner.binding(st->owner.ctx,st->volume,uid,root,&b);
    unsigned moved=0, kept=0;
    if (!e) e=acct_dos_saves_migrate(s->tree,root,&moved,&kept);
    if (e || moved || kept) {
        char line[128];
        snprintf(line,sizeof(line),"[accounts] dos saves migration uid=%u moved=%u kept=%u result=%d",(unsigned)uid,moved,kept,e);
        acct_sys_log(line);
    }
}
/* end sec-own */
int acct_server_init(struct acct_server *s, const struct acct_store *tables, int host_test)
{
    if (!s || !tables) return -EINVAL;
    memset(s,0,sizeof(*s));
    s->tables=*tables;
    s->host_test=host_test;
    return acct_kernel_adapter_init(&s->kernel,&s->tables.kernel);
}
/* fx-bc-st2: System Recovery's first-start import (recovery_boot.c, linked
 * into the image; weak so harnesses without it keep their link lists). The
 * logon gate stays closed while it is pending, so a failure is only logged. */
extern int acct_recovery_boot(struct acct_service *, const char *, struct acct_recovery_report *) __attribute__((weak));
static void recovery_boot(struct acct_server *s)
{
    if (!acct_recovery_boot) return;
    struct acct_recovery_report r;
    int e = acct_recovery_boot(&s->service, "", &r);
    if (!e) return;
    char line[224];
    snprintf(line, sizeof(line), "[accounts] system recovery import transaction=%016llx accounts=%u moved=%u files=%d generation=%llu result=%d%s%s%s%s",
             (unsigned long long)r.transaction, r.imported, r.moved, r.files, (unsigned long long)r.generation, e,
             r.abandoned ? " abandoned" : "", r.damaged ? " damaged" : "", r.foreign ? " foreign" : "",
             r.profiles_failed ? " profiles_failed" : "");
    acct_sys_log(line);
}
int acct_server_open(struct acct_server *s, uint64_t now)
{
    if (s->opened) return 1;
    if (now<s->next_open) return 0;
    /* sec-user-02 first-boot adapter (firstboot.h): protect G32 evidence
     * before open; promote a staged seed or register the enrollment source
     * after an open that found no published database. */
    int resuming=s->service.leased;
    if (!resuming) {
        int prepared=acct_firstboot_prepare(&s->tables,s->legacy);
        if (prepared<0) note("first-boot migration refused",prepared);
    }
    int e=resuming?acct_service_resume(&s->service):acct_service_open(&s->service,&s->tables,s->host_test);
    if (!e && s->service.available && s->firstboot_pending) {
        (void)acct_firstboot_promote(&s->service); /* remove a residual consumed seed */
        s->firstboot_result=ACCT_FIRSTBOOT_PROMOTED;
        firstboot_promoted(s);
    }
    else if (!e && s->service.available && acct_firstboot_transient(s->firstboot_result)) s->firstboot_result=ACCT_FIRSTBOOT_NOTHING;
    if (!e && !s->service.available) {
        s->service.store.firstboot_step=ACCT_BOOT_PROMOTE;
        s->firstboot_result=acct_firstboot_promote(&s->service);
        if (s->firstboot_result<0) firstboot_refused(s,s->firstboot_result);
        else if (s->firstboot_result==ACCT_FIRSTBOOT_PROMOTED) firstboot_promoted(s);
        else if (s->firstboot_result==ACCT_FIRSTBOOT_ENROLLMENT) note("first boot: G32 enrollment required",0);
        /* Before SID persistence, retry entropy in place under this lease.
         * After durable progress, resume through the same recovery as open:
         * exact sealed intent, or abort an orphan and retire its G. OWNER
         * remains attached, including its active receipt/candidate. */
        /* fx-ownertimeout: every transient result retries, not only EAGAIN.
         * An OWNER RESERVE that timed out (ETIMEDOUT) used to fall through
         * to "open; no published database" and nothing ever retried: the
         * logon stayed unavailable for the whole boot. The next attempt
         * resumes through recovery, which aborts the abandoned reservation
         * (OWNER ORPHANS) and bootstraps at the next generation. */
        if (acct_firstboot_transient(s->firstboot_result)) {
            s->firstboot_pending=1; s->last_open_error=0; /* fx-safefirst: starting again */
            if (s->firstboot_retries!=UINT64_MAX) s->firstboot_retries++;
            s->next_open=now+acct_firstboot_backoff_ms(s->firstboot_result,s->firstboot_backoff);
            if (s->firstboot_result!=-EAGAIN && s->firstboot_backoff<64) s->firstboot_backoff++;
            return 0;
        }
    }
    if (!e) s->firstboot_backoff=0;
    /* end sec-user-02 */
    if (!e) {
        s->opened=1; s->last_open_error=0;
        note(s->service.available ? "open; account database available" : "open; no published database",0);
        if (s->service.available) migrate_dos_saves(s); /* sec-own */
        if (s->service.available) recovery_boot(s);     /* fx-bc-st2 */
        return 1;
    }
    firstboot_refused(s,e);
    if (acct_firstboot_transient(e)) {
        s->firstboot_result=e; s->last_open_error=0; /* fx-safefirst: starting again */
        if (s->firstboot_retries!=UINT64_MAX) s->firstboot_retries++;
        s->next_open=now+acct_firstboot_backoff_ms(e,s->firstboot_backoff);
        if (e!=-EAGAIN && s->firstboot_backoff<64) s->firstboot_backoff++;
        return 0;
    }
    if (resuming) acct_service_close(&s->service);
    if (e!=s->last_open_error) note("open refused; every request is answered with EIO",e);
    s->last_open_error=e;
    s->next_open=now+ACCT_SERVER_OPEN_RETRY_MS;
    return 0;
}
void acct_server_accept(struct acct_server *s)
{
    static const uint32_t services[]={ ACCT_ENDPOINT_AUTH, ACCT_ENDPOINT_ACCOUNTS };
    for (unsigned i=0;i<2;i++)
        for (unsigned n=0;n<ACCT_KERNEL_LINKS;n++) {
            int fd=-1, e=acct_kernel_adapter_accept(&s->kernel,services[i],&fd);
            if (!e) continue;
            /* ENOSPC: every slot is in use; the pending links time out in
             * the kernel and their clients retry. */
            if (e!=-EAGAIN && e!=-ENOSPC) note("accept failed",e);
            break;
        }
}
/* fx-safefirst: while closed, EAGAIN says "starting": no open attempt was
 * refused for good yet (first-boot provisioning or a transient refusal is
 * being retried), so LOGON keeps its starting screen and clients retry;
 * EIO only after a definitive refusal (last_open_error). */
int acct_server_closed_status(const struct acct_server *s)
{ return s->opened ? 0 : s->last_open_error ? -EIO : -EAGAIN; }
void acct_server_serve(struct acct_server *s, int fd)
{
    struct ciuki_message m;
    for (unsigned burst=0;burst<64;burst++) {
        int r=acct_sys_channel_recv(fd,&m,0);
        if (r==-EAGAIN) return;
        if (r<=0) { link_closed(s,fd); return; }
        if (!s->opened) { if (request_complete(&m)) refuse(fd,m.data,acct_server_closed_status(s)); }
        else {
            int e=acct_frame(&s->transport,&s->service,fd,m.data,m.length,&s->response);
            if (e<0 && request_complete(&m)) refuse(fd,m.data,e);
            acct_wipe(&s->response,sizeof(s->response));
        }
        /* fx-acc12: one whole request per link per wakeup, as the registry
         * service (apps/registry/server.c): a client the reply wakes first
         * must not hold the service for a burst of requests while other
         * links' deadlines run. Its next request keeps the fd readable. */
        int whole=request_complete(&m);
        acct_wipe(&m,sizeof(m));
        if (whole) return;
    }
}
void acct_server_sweep(struct acct_server *s)
{
    int fds[ACCT_KERNEL_LINKS];
    unsigned n=acct_kernel_adapter_fds(&s->kernel,fds,ACCT_KERNEL_LINKS);
    for (unsigned i=0;i<n;i++)
        if (acct_kernel_adapter_link_live(&s->kernel,fds[i])==0) link_closed(s,fds[i]);
}
unsigned acct_server_work(struct acct_server *s, unsigned idle_ms)
{
    if (!s->opened) return idle_ms;
    unsigned wait=idle_ms; int w;
    while ((w=acct_work(&s->service,&s->response))==1) acct_wipe(&s->response,sizeof(s->response));
    if (w==-EAGAIN && s->response.retry_after_ms && s->response.retry_after_ms<wait) wait=s->response.retry_after_ms;
    /* fx-acceptwake: queued work refused without a retry time (lock contention)
     * is the service's own timer; nothing else wakes the loop for it. */
    else if ((w==-EAGAIN || w==-EBUSY) && wait>ACCT_SERVER_RETRY_MS) wait=ACCT_SERVER_RETRY_MS;
    acct_wipe(&s->response,sizeof(s->response));
    /* A storage fault closes authentication until close/open recovery. */
    if (s->service.faulted && !s->service.active.occupied) {
        note("storage fault; closing for recovery",-EIO);
        server_reset(s);
        s->next_open=0;
    }
    return wait;
}
void acct_server_step(struct acct_server *s, unsigned idle_ms)
{
    acct_server_open(s,acct_sys_monotonic_ms());
    acct_server_accept(s);
    unsigned wait=acct_server_work(s,idle_ms);
    /* fx-acceptwake: while closed, the next open attempt is an own timer. */
    if (!s->opened) {
        uint64_t now=acct_sys_monotonic_ms(), left=s->next_open>now ? s->next_open-now : 0;
        if (left<wait) wait=(unsigned)left;
    }
    int fds[ACCT_KERNEL_LINKS+2];
    unsigned n=acct_kernel_adapter_fds(&s->kernel,fds,ACCT_KERNEL_LINKS);
    unsigned listening=acct_kernel_adapter_listeners(&s->kernel,fds+n,2);
    /* No listening descriptor although a slot is free (LISTEN refused, for
     * example ENFILE): accept by polling until one can be created. */
    if (listening<2 && acct_kernel_adapter_slot_free(&s->kernel) && wait>ACCT_SERVER_RETRY_MS) wait=ACCT_SERVER_RETRY_MS;
    if (acct_sys_wait_readable(fds,n+listening,wait)>0) {
        if (listening) acct_server_accept(s); /* the connection poll reported, this pass */
        n=acct_kernel_adapter_fds(&s->kernel,fds,ACCT_KERNEL_LINKS);
        for (unsigned i=0;i<n;i++) acct_server_serve(s,fds[i]);
    }
    if (++s->sweep>=8) { s->sweep=0; acct_server_sweep(s); }
}
void acct_server_close(struct acct_server *s)
{
    server_reset(s);
    /* A transient first-boot refusal holds the lease before opened=1. */
    if (s->service.leased) acct_service_close(&s->service);
    int fds[ACCT_KERNEL_LINKS];
    unsigned n=acct_kernel_adapter_fds(&s->kernel,fds,ACCT_KERNEL_LINKS);
    for (unsigned i=0;i<n;i++) (void)acct_kernel_adapter_retire(&s->kernel,fds[i]);
    acct_kernel_adapter_shutdown(&s->kernel);
}
