/* SPDX-License-Identifier: MIT
 * Target binding of LOGON's lgn_sys seam over the static Ciuki SDK; the
 * transport calls are the shared client binding (client_ciuki.c).
 */
#include "../sysrecovery/recovery_set.h"   /* fx-bc-st2: sr_logon_blocked */
#include "logon.h"
#include "sys_ciuki.h"
#include <ciuki/proc.h>
#include <ciuki/power.h>
#include <ciuki/recovery.h>
#include <ciuki/net.h>   /* fx-bc-net7: ciuki_netbios_preload_protected */
#include <ciuki/devices.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <unistd.h>

static int boot_flags(void *ctx, uint32_t *flags)
{
    (void)ctx;
    struct ciuki_recovery_status s;
    if (ciuki_recovery_status(&s)) return -errno;
    *flags=s.boot_flags; return 0;
}
/* The orderly path (storage flush, then soft-off or reset). REBOOT does not
 * return on success; OFF may return ENOTSUP/EIO after storage stopped. */
static int power(void *ctx, unsigned action, uint32_t session)
{
    (void)ctx;
    uint32_t call=action==LGN_EVENT_RESTART ? CIUKI_POWER_REBOOT : CIUKI_POWER_OFF;
    /* The session id travels in 16 bits; a larger id must not fall back to
     * the session-less (logon screen) request, which skips the user's
     * shutdown-right check: fail closed (review of fx-reboot-busy round 3). */
    if (session>CIUKI_POWER_ACTION_MASK) return -EPERM;
    call|=session<<CIUKI_POWER_SESSION_SHIFT;
    return ciuki_power(call) ? -errno : 0;
}
static int power_query(void *ctx)
{
    (void)ctx;
    int r=ciuki_power(CIUKI_POWER_QUERY);
    return r<0 ? -errno : r;
}
static struct { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; } snapshot;
static int pids(void *ctx, uint32_t *out, unsigned capacity)
{
    (void)ctx;
    int n=ciuki_proc_list(&snapshot,sizeof(snapshot));
    if (n<0) return -errno;
    unsigned count=0;
    for (int i=0;i<n && count<capacity;i++)
        if (snapshot.records[i].state==CIUKI_PROC_LIVE) out[count++]=snapshot.records[i].pid;
    return (int)count;
}
static void log_line(void *ctx, const char *line) { (void)ctx; lgn_log_ciuki(line); }
/* sec-k08 (U4-3): firmware resume and critical suspend counts (call 73). */
static int resumes(void *ctx, uint32_t *count)
{
    (void)ctx; struct ciuki_power_events e;
    if (ciuki_power_events(&e)) return -errno;
    *count=e.resumes+e.critical; return 0;
}

/* fx-bc-st2: System Recovery's lease or pending first-start import. */
static int recovery_blocked(void *ctx) { (void)ctx; return sr_logon_blocked(""); }
/* fx-bc-net7 round 3: LMHOSTS #PRE at start, from the protected location only. */
static int netbios_preload(void *ctx, unsigned *loaded) { (void)ctx; return ciuki_netbios_preload_protected(loaded) ? -errno : 0; }
/* devices.c puts live read-only volume rows before hardware inventory rows,
 * including retained mount failures. The copied reason names the current
 * gate rather than an obsolete boot activation record. */
static int volume_readonly(void *ctx, char *cause, unsigned bytes)
{
    (void)ctx;
    static struct ciuki_devices_info info;
    memset(&info,0,sizeof(info)); info.version=CIUKI_DEVICES_VERSION; info.size=sizeof(info);
    if (ciuki_devices(&info)) return -errno;
    for (unsigned i=0;i<info.count && i<CIUKI_DEVICES_MAX;i++) {
        const struct ciuki_device_record *r=&info.devices[i];
        if (r->id!=0x41002u) continue; /* existing C: read-only volume inventory id */
        snprintf(cause,bytes,"%.*s",(int)sizeof(r->reason),r->reason);
        return 1;
    }
    return 0;
}
/* fx-diskresize: C:'s live integrity check (call 99 SCAN_PROGRESS). LOGON
 * is SYSTEM without a session: the kernel's storage-broker check applies. */
static int scan(void *ctx, unsigned action, uint32_t *state, uint32_t *percent, int32_t *result)
{
    (void)ctx;
    struct ciuki_scan_progress r;
    if (ciuki_scan_progress(2,action,&r)) return -errno;
    *state=r.state; *percent=r.percent; *result=r.result;
    return 0;
}
/* The Startup menu's own request bits (bootstat.h REQ_SCANDISK|THOROUGH):
 * the loader then runs the thorough boot ScanDisk before CiukiOS starts. */
static int scan_schedule(void *ctx)
{
    (void)ctx;
    struct ciuki_recovery_status s;
    if (ciuki_recovery_status(&s)) return -errno;
    if (ciuki_recovery_configure(s.disabled,(uint8_t)(s.request|CIUKI_RECOVERY_REQ_SCANDISK|CIUKI_RECOVERY_REQ_THOROUGH)))
        return -errno;
    return 0;
}
static struct {
    atomic_int state;
    uint32_t uid,session;
    uint64_t attempt;
    int result;
} network_job;
static void *network_bind_work(void *unused)
{
    (void)unused;
    struct ciuki_network_logon q={.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_LOGON_BIND,
        .uid=network_job.uid,.session=network_job.session,.attempt_lo=(uint32_t)network_job.attempt,
        .attempt_hi=(uint32_t)(network_job.attempt>>32)};
    int fd=open("/dev/net",O_RDONLY),e=fd<0 ? -errno : 0;
    if(!e && ciuki_devctl(fd,NET_LOGON_CONTROL,&q,sizeof(q)))e=-errno;
    if(fd>=0)close(fd);
    network_job.result=e;atomic_store_explicit(&network_job.state,2,memory_order_release);return NULL;
}
static int network_bind(void *ctx,uint32_t uid,uint32_t session,uint64_t attempt)
{
    (void)ctx;
    int state=atomic_load_explicit(&network_job.state,memory_order_acquire);
    if(state==2) {
        int e=network_job.session==session && network_job.attempt==attempt ? network_job.result : -EAGAIN;
        atomic_store(&network_job.state,0);return e;
    }
    if(state)return -EAGAIN;
    network_job.uid=uid;network_job.session=session;network_job.attempt=attempt;
    atomic_store(&network_job.state,1);
    pthread_t thread;pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);
    int e=pthread_create(&thread,&attr,network_bind_work,NULL);pthread_attr_destroy(&attr);
    if(e){atomic_store(&network_job.state,0);return -e;}return -EAGAIN;
}
const struct lgn_sys lgn_sys_ciuki={NULL,lgn_ciuki_security,lgn_ciuki_send,lgn_ciuki_recv,lgn_ciuki_close,lgn_ciuki_wait,
                                    lgn_ciuki_now,boot_flags,power,pids,log_line,resumes,power_query,recovery_blocked,netbios_preload,volume_readonly,
                                    scan,scan_schedule,network_bind};
