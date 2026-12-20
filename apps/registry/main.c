/* Sealed /System/Services/registry. The desktop and w32srv remain users.
 * SPDX-License-Identifier: MIT */
#include "server.h"
#include "driver_pack.h"
#include <ciuki/abi.h>
#include "restart_store.h"
#include "restart_work.h"
#include <string.h>
#include <errno.h>
#include "../accounts/kernel_sys.h"
#include <sys/stat.h>
/* ---- sec-sysvc2: Registry Checker (checker.c) with this start's status and
 * the system clock; its boot work runs before any hive or root is loaded. */
#include "checker.h"
#include <ciuki/recovery.h>
#include <ciuki/timezone.h>
#include <signal.h>
#include <time.h>
static int checker_started(void *p)
{ (void)p; struct ciuki_recovery_status s; return !ciuki_recovery_status(&s) && (s.flags & CIUKI_RECOVERY_COMPLETE) ? 1 : 0; }
static int64_t checker_now(void *p,int *offset)
{
    (void)p; struct ciuki_time_zone z; memset(&z,0,sizeof(z));
    if(!ciuki_time_zone(&z,CIUKI_TIME_GET)){*offset=z.offset_minutes;return z.utc_seconds;}
    *offset=0;return (int64_t)time(NULL);
}
static void checker_log(void *p,const char *line){(void)p;acct_sys_log(line);}
static struct rb_checker checker={.root="",.started=checker_started,.now=checker_now,.log=checker_log};
/* ---- end sec-sysvc2 ---- */
/* ---- fx-bc-st2: System Recovery capture (recovery.c) over the kernel-routed
 * REGISTRY link to the account service's ACCOUNTS endpoint (libciuki's
 * bounded CSC1 exchange; the service authorizes the REGISTRY role). */
#include "recovery.h"
#include <unistd.h>
int __ciuki_account_rpc(uint32_t, const void *, uint32_t, void *, uint32_t, uint32_t *);
static int recovery_rpc(void *p,uint32_t op,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ (void)p; return __ciuki_account_rpc(op,in,n,out,cap,used); }
static int recovery_entropy(void *p,void *out,size_t n){(void)p;return getentropy(out,n)?-errno:0;}
static struct rb_recovery recovery={.root="",.rpc=recovery_rpc,.entropy=recovery_entropy,.log=checker_log};
static int recovery_ready;
/* Host broker fixtures can bind this same private seam without native
 * syscalls. Production never publishes registry data without fencing caches. */
int rb_cache_barrier(int begin)
{
    struct ciuki_security_args a={.version=1,.size=64,
        .operation=CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH,.flags=!!begin};
    return acct_sys_security(&a,NULL,0,NULL,0);
}
/* ---- end fx-bc-st2 ---- */
static struct rb_server server;
static struct wr_server registry;
/* fx-instacc round 2: the owned restart journals (restart_work.c). Its boot
 * step (machine file maintenance) runs before the legacy quarantine and is
 * retried until the installation identity and ACCOUNTS answer. */
static struct rw_engine restart_engine;
static struct rw_posix restart_root;
static int restart_available;
/* fx-xf5 round 3 (lead decision 2): this boot's identity, the kernel's boot
 * counter (as fx-schtasks's st_boot_identity): RegLoadKey hives recorded in
 * LOADED.CRG come back after a restart of this service in the same boot and
 * are dropped at a new boot. 0 when the kernel cannot say. */
static uint32_t boot_identity(void)
{ struct ciuki_recovery_status st; return !ciuki_recovery_status(&st) && (st.flags & CIUKI_RECOVERY_VALID) ? st.boots : 0; }
/* fx-acc4: an orderly stop (SIGTERM/SIGINT) commits the lazily held hives. */
static volatile sig_atomic_t stopping;
static void stop(int signo){(void)signo;stopping=1;}
static int checker_booted;
/* Open the outer SYSTEM journal before loading any hive. The store handle
 * stays exclusive through baseline seed, normal CRG load and owned-object
 * replay/flush. No client is accepted until namespace recovery retires BEGIN.
 * Failed recovery closes only its handle, preserving all durable inputs. */
static int registry_start(const struct rb_storage *storage,const struct wr_io *io)
{
    struct rb_kernel kernel;struct rb_authority authority;struct rb_ndp_store store;
    int e=rb_kernel_init(&kernel,&authority);if(e) return e;
    kernel.account=rb_account_current;rb_kernel_ndp_init(&kernel,&store);
    struct nds_request opened;struct rb_ndp_checkpoint *checkpoint=NULL;
    e=rb_ndp_recovery_open(&store,&opened,&checkpoint);
    if(!e && checkpoint) e=rb_ndp_checkpoint_seed(&authority,storage,io,checkpoint);
    /* A pending checker restore may replace entire hives. Complete owned
     * transaction recovery first; run that maintenance with all hives closed.
     * The common clean-start path still loads its hive tree only once. */
    if(!e && !checkpoint && !checker_booted) { rb_checker_boot(&checker);checker_booted=1; }
    int initialized=0;
    if(!e && !wr_init_secure_at(&registry,io,acct_sys_monotonic_ms(),boot_identity())) e=-EIO;
    if(!e) { e=rb_server_init(&server,storage,&registry,rb_account_current,NULL);initialized=!e; }
    if(!e && checkpoint) {
        struct rb_ndp_participant participant={0};
        e=rb_ndp_resume(&server.broker,checkpoint,&participant);
        /* fx-ndis round 33: and the companion's plan (NDJ2), in order. */
        if(!e) e=rb_ndp_apply_checkpoint(&participant,checkpoint,!!(opened.flags&NDS_RECOVER_COMMITTED));
        if(!e) e=rb_ndp_recovery_end(&store,&opened,1);
        rb_ndp_close(&participant);
    }
    if(e && checkpoint) (void)rb_ndp_recovery_end(&store,&opened,0);
    rb_ndp_checkpoint_drop(checkpoint);
    if(!e && !checker_booted) {
        rb_server_destroy(&server);wr_destroy(&registry);initialized=0;
        rb_checker_boot(&checker);checker_booted=1;
        if(!wr_init_secure_at(&registry,io,acct_sys_monotonic_ms(),boot_identity())) e=-EIO;
        if(!e) { e=rb_server_init(&server,storage,&registry,rb_account_current,NULL);initialized=!e; }
    }
    if(e) { if(initialized) rb_server_destroy(&server);wr_destroy(&registry); }
    return e;
}
int main(void)
{
    /* fx-upd12xfails round 2: the kernel posts SIGPIPE before EPIPE to a sender
     * whose peer has gone (src/kernel/proc/channel.c, sockets.c), and its default
     * action ends the process. A service treats a vanished client as an error
     * of that exchange, as wineserver and Dropbear do (signal(SIGPIPE,SIG_IGN)
     * first in main / commonsetup): ignored before anything else runs.
     * If the ignore itself fails (never observed), the service logs it and
     * continues: owner policy, round 3 of fx-upd12xfails, one for every service. */
    if(signal(SIGPIPE,SIG_IGN)==SIG_ERR)acct_sys_log("[registry] start-failed stage=sigpipe");
    const char *dirs[]={"/System/Security/Registry","/System/Security/Registry/Machine","/System/Security/Restart"};
    for(unsigned i=0;i<3;i++)(void)mkdir(dirs[i],0700);
    struct rb_storage storage;rb_storage_posix(&storage);storage.users=rb_account_users;struct wr_io io;wr_posix_io(&io,"/System/Security/Registry/Machine");
    for(;;){
        if(!registry_start(&storage,&io))break;
        acct_sys_log("[registry] service unavailable; startup refused");acct_sys_wait_readable(NULL,0,30000);
    }
    server.broker.checker=&checker; /* sec-sysvc2 */
    if (rb_cache_barrier(1) || rb_cache_barrier(0)) {
        acct_sys_log("[registry] cache publication unavailable; service refused");
        return 1;
    }
    recovery_ready=!rb_recovery_init(&recovery);
    server.broker.recovery=recovery_ready?&recovery:NULL; /* fx-bc-st2 */
    {   struct rw_fs fs;
        /* fx-instacc round 4: the kernel's path check as the initiating
         * account (finding 1) and this boot's identity (finding 8) */
        restart_available=!rw_posix_fs(&restart_root,"",&fs);
        fs.check=rw_kernel_check;fs.pins=rw_kernel_pins;   /* fx-instacc round 5 (D2): the restart pins */
        restart_available=restart_available&&
            !rw_init(&restart_engine,&server.broker,&fs,"/System/Security/Restart","",rb_account_current,NULL,checker_log,NULL,
                     boot_identity());
        server.broker.restart=restart_available?&restart_engine:NULL;
        if(!restart_available)acct_sys_log("[registry] restart engine unavailable");
    }
    uint64_t restart_retry=0;
    struct rj_posix evidence_directory;struct rj_io evidence_io;int quarantined=0;uint64_t retry=0;
    signal(SIGTERM,stop);signal(SIGINT,stop);
    struct rb_stop stop_state={0};int stop_reported=0;
    uint64_t commit_retry=0; /* fx-acceptwake: after a failed lazy commit, the next try */
    for(;;){
        if(stopping){
            int done=rb_stop_step(&server.broker,&stop_state,acct_sys_monotonic_ms());
            if(done==1)break;
            if(done<0&&!stop_reported){acct_sys_log("[registry] stop-commit-failed; teardown pending");stop_reported=1;}
            acct_sys_wait_readable(NULL,0,1000);
            continue; /* Never destroy dirty state or report a successful stop. */
        }
        if(restart_available&&!restart_engine.ready&&acct_sys_monotonic_ms()>=restart_retry){
            struct rb_identity install;restart_retry=acct_sys_monotonic_ms()+1000;
            if(!rb_installation_identity(&install))(void)rw_boot(&restart_engine,install.machine_sid,install.volume);
        }
        /* the legacy evidence pass after the boot step retired admitted WININIT.INI */
        if(!quarantined&&(!restart_available||restart_engine.ready)&&acct_sys_monotonic_ms()>=retry){
            struct rb_identity install;retry=acct_sys_monotonic_ms()+1000;
            if(!rb_installation_identity(&install)&&
               !rj_posix_io(&evidence_directory,"/System/Security/Restart/Legacy",&evidence_io)){
                struct rj_quarantine q={.evidence=evidence_io,.source=rj_posix_legacy,.volume=install.volume};
                memcpy(q.sid,install.machine_sid,sizeof(q.sid));quarantined=!rj_quarantine_run(&q);
            }
        }
        /* fx-acceptwake: no 20 ms accept poll. New links end the wait through
         * the listening descriptor (server.c); the wait lasts until the
         * earliest own timer: a stream deadline, the lazy commit (2000 ms
         * dirty; fx-w32fix round 3: later while requests flow, at most 10 s),
         * the quarantine retry, a running backup or export job and a System
         * Recovery capture waiting for its registry copy (RB_JOB_POLL_MS,
         * fx-w32fix rounds 3-4); with none, only readiness ends it. */
        uint64_t now=acct_sys_monotonic_ms();
        server.commit_not_before=commit_retry;
        unsigned wait=rb_server_wait_ms(&server,now,commit_retry);
        if(!quarantined){uint64_t left=retry>now?retry-now:0;if(left<wait)wait=(unsigned)left;}
        if(restart_available&&!restart_engine.ready){uint64_t left=restart_retry>now?restart_retry-now:0;if(left<wait)wait=(unsigned)left;}
        rb_server_step(&server,wait);
        /* fx-acc4: the lazy hive commit (dirty for 2000 ms). A failure is
         * logged once and retried at the interval, never a zero-time loop;
         * the hives stay dirty and a later tick, exit or flush commits them. */
        now=acct_sys_monotonic_ms();
        if(rb_tick(&server.broker,now)){
            acct_sys_log("[registry] periodic-commit-failed");
            wr_hive_retry(&registry,now);   /* fx-sshchk round 3: mounted user hives too */
            commit_retry=now+2000;
        }
        if(server.broker.faulted){
            rb_server_destroy(&server);wr_destroy(&registry);
            for(;;){acct_sys_wait_readable(NULL,0,1000);
                if(!registry_start(&storage,&io))break;
            }
            server.broker.checker=&checker; /* sec-sysvc2 */
            server.broker.recovery=recovery_ready?&recovery:NULL; /* fx-bc-st2 */
            server.broker.restart=restart_available?&restart_engine:NULL; /* fx-instacc round 2 */
        }
    }
    rb_checker_join(&checker); /* fx-w32fix round 3: a backup being written is finished, not cut */
    if(recovery_ready)rb_recovery_destroy(&recovery); /* fx-bc-st2: joins a running capture (fx-w32fix round 4: ending a copy wait) */
    if(restart_available)rw_destroy(&restart_engine);
    rb_server_destroy(&server);wr_destroy(&registry);rb_account_close();return 0;
}
