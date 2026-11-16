/* Shared f7-13 lifecycle, instantiated privately by each production owner.
 * Static inline helpers avoid extra exported symbols or another PCI owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RENDER3D_PROBE_WORKER_H
#define CIUKI_RENDER3D_PROBE_WORKER_H
#include <ciuki/task.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/display_driver.h>
#include "../../fs/fs_port.h"
#include "render3d.h"
#include "render3d_qualify.h"
static struct {
    struct task *task;
    struct kwait wait;
    struct render3d_qualification control;
    void (*run)(void *);
    void *arg;
    uint32_t generation,desktop_generation,resident;
    bool ready,finished,pinned,marker_retained;
} bg;
static inline int bg_prepare(uint32_t generation);
static inline void bg_prepared(void)
{
    if (bg.pinned) { fbdev_render3d_prepared(); bg.pinned=false; }
}
static inline void bg_yield(void *ctx) { (void)ctx; task_yield(); }
static inline void bg_record(void *ctx,const char *gate,bool begin,uint64_t elapsed,uint64_t total)
{
    (void)ctx;
    klog("[3d] probe driver=%s phase=%s state=%s elapsed_us=%llu total_us=%llu error=0",
        bg.control.family,gate,begin ? "begin" : "end",elapsed,total);
}
static inline bool bg_ready(void *ctx) { (void)ctx; return bg.ready; }
static inline void bg_reap(void)
{
    if (!__atomic_load_n(&bg.finished,__ATOMIC_ACQUIRE)) return;
    struct task *t=__atomic_exchange_n(&bg.task,(struct task *)0,__ATOMIC_ACQ_REL);
    if (!t) return;
    if (t!=g_current && t->state==T_ZOMBIE) task_reap(t);
    else __atomic_store_n(&bg.task,t,__ATOMIC_RELEASE);
}
static inline void bg_presented(uint32_t generation)
{
    bg.desktop_generation=generation; bg_reap();
    if (bg.task && !bg.ready) { bg.ready=true; kwait_wake_all(&bg.wait); }
}
static inline void bg_main(void *arg)
{
    (void)arg;
    (void)kwait_wait_until(&bg.wait,bg_ready,0,UINT64_MAX);
    /* A mode can change while the queued task is asleep. Never touch the
     * captured owner/layout until its first frame is still current. */
    if (bg.desktop_generation!=bg.generation) {
        klog("[3d] probe driver=%s result=blocked reason=mode_changed error=%d marker=unarmed",
            bg.control.family,-ENODEV);
    } else {
        bg.control.active=true;
        bg.control.started=bg.control.gate_started=bg.control.now(bg.control.ctx);
        bg.control.gate="prepare"; bg.control.reason=0; bg.control.checkpoints=0;
        bg.control.result=0;
        bg_record(0,"prepare",true,0,0);
        /* Pin before even reading the captured owner's registers/mappings:
         * a mode change can race a queued worker after its notification. */
        int e=bg_prepare(bg.generation);
        if (!e) bg.run(bg.arg);
        else {
            bg.control.result=e;
            klog("[3d] probe driver=%s result=blocked reason=%s error=%d marker=unarmed",
                bg.control.family,bg.control.reason ? bg.control.reason : "presenter_pin",e);
        }
        bg_prepared(); /* also covers a preflight return before owner cleanup */
        klog("[3d] probe driver=%s phase=%s state=end elapsed_us=%llu total_us=%llu error=%d reason=%s",
            bg.control.family,bg.control.gate,bg.control.now(bg.control.ctx)-bg.control.gate_started,
            bg.control.now(bg.control.ctx)-bg.control.started,bg.control.result,
            bg.control.reason ? bg.control.reason : bg.control.result ? "refused" : "complete");
        bg.control.active=false;
    }
    __atomic_store_n(&bg.finished,true,__ATOMIC_RELEASE);
}
static inline bool bg_queue(const char *family,uint32_t generation,void (*run)(void *),void *arg,
                            uint64_t (*now)(void *),void *clock_ctx)
{
    bg_reap();
    if (bg.task || !now) return false;
    /* Snapshot the clock, too: reading an engine's mutable I/O table before
     * the generation pin would race a queued mode change. */
    bg.control=(struct render3d_qualification){.family=family,.now=now,.ctx=clock_ctx,
        .yield=bg_yield,.record=bg_record};
    bg.generation=generation; bg.run=run; bg.arg=arg;
    bg.ready=bg.desktop_generation==generation; bg.finished=false;
    bg.marker_retained=false;
    kwait_init(&bg.wait);
    bg.task=task_create_kernel("3d-probe",bg_main,0,P_IDLE);
    if (!bg.task) {
        klog("[3d] probe driver=%s result=blocked reason=worker_memory error=%d",family,-ENOMEM);
        return false;
    }
    klog("[3d] probe driver=%s phase=queued elapsed_us=0 budget_us=%u gate_us=%u after=desktop_frame priority=idle",
        family,R3D_PROBE_TOTAL_US,R3D_PROBE_GATE_US);
    task_start(bg.task); return true;
}
static inline int bg_prepare(uint32_t generation)
{
    if (bg.pinned) return 0;
    int e;
    do {
        e=r3d_probe_checkpoint(&bg.control); if (e) return e;
        e=fbdev_render3d_prepare(generation);
        if (e==-EBUSY) task_sleep_ms(1);
    } while (e==-EBUSY);
    bg.pinned=!e;
    return e;
}
static inline uint64_t bg_now(void *ctx) { (void)ctx; return bg.control.now(bg.control.ctx); }
static inline void bg_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
/* A foreground 2D transaction may be between its bounded windows while the
 * idle probe finishes CPU work. Let that owner retire before sampling the
 * CPU-safe release proof. Restoration has its own bounded cleanup window;
 * an expired qualification deadline must not prevent healthy cleanup. */
static inline int bg_owner_restored(const volatile bool *active,
    const volatile bool *quarantined,const volatile bool *cpu_safe)
{
    if (!bg.control.active) return 0;
    uint64_t started=bg_now(0);
    unsigned polls=0;
    for (;;) {
        if (!*active || *quarantined) return -ENODEV;
        if (*cpu_safe) return 0;
        if (++polls>1000000u || bg_now(0)-started>=R3D_PROBE_GATE_US) return -ETIMEDOUT;
        task_sleep_ms(1);
    }
}
/* fx-3dquar (fx-savage3d2 rule): a failed qualification whose claims cannot
 * be returned keeps them quarantined in the registry, but charges the shared
 * 2D engine only when it has no idle proof. The presenter is not held here:
 * only the owner's flags change, never a cursor or engine register. */
static inline void bg_charge_unproved(volatile bool *active,volatile bool *quarantined,
    const volatile bool *cpu_safe,const char **reason)
{
    if (!*active || *quarantined || *cpu_safe) return;
    *active=false; *quarantined=true;
    if (reason) *reason="render3d_fault";
}
static inline int bg_marker(struct vfs *vfs,const char *key,uint16_t vendor,uint16_t device,
                            const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    /* CLEAR has an independent budget after restoration. Expiring a gate
     * must not turn a healthy engine's marker into a retained attempt. */
    if (!clear && r3d_probe_check(&bg.control)) return -ETIMEDOUT;
    uint64_t started=bg_now(0),until=started+R3D_PROBE_MARKER_US;
    const char *phase=clear ? "marker_clear" : "marker_begin";
    bg_record(0,phase,true,0,started-bg.control.started);
    if (!clear && until>bg.control.started+R3D_PROBE_TOTAL_US) until=bg.control.started+R3D_PROBE_TOTAL_US;
    struct vfs_request request={.deadline=until,.now=bg_now,.pause=bg_pause,
        .operation="3d-probe-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(vfs,key,vendor,device,legacy,clear,previous,diagnostic);
    fs_request_leave(&scope);
    bg.marker_retained=e || (!clear && previous && *previous);
    /* fx-3dgate: durable attempt I/O diagnoses storage/crash history. It
     * cannot establish a GPU fault or spend an engine-test deadline. */
    uint64_t elapsed=bg_now(0)-started;
    bg.control.started+=elapsed; bg.control.gate_started+=elapsed;
    klog("[3d] probe driver=%s phase=%s state=end elapsed_us=%llu total_us=%llu error=%d",
        bg.control.family,phase,bg_now(0)-started,bg_now(0)-bg.control.started,e);
    if (e || (previous && *previous))
        klog("[3d] diagnostic driver=%s reason=%s error=%d retained=%u admission=unchanged",
            bg.control.family,phase,e,bg.marker_retained);
    if (previous) *previous=false;
    return e==-ECANCELED ? e : 0; /* shutdown cancellation still wins */
}
static inline void *bg_alloc(size_t bytes,uint32_t backend)
{
    if (!bytes || bytes>R3D_RAM_LIMIT-8 || r3d_probe_checkpoint(&bg.control)) return 0;
    uint32_t extent=(uint32_t)bytes+8,charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    if (backend>R3D_RAM_LIMIT-bg.resident || charge>R3D_RAM_LIMIT-bg.resident-backend) return 0;
    uint32_t *p=desktop_buffer_alloc(extent,MM_IO_REQUEST);
    if (!p) return 0;
    bg.resident+=charge; p[0]=extent; p[1]=charge; return p+2;
}
static inline void bg_free(void *data)
{
    if (!data) return;
    uint32_t *p=(uint32_t *)data-2,charge=p[1];
    desktop_buffer_free(p,p[0],MM_IO_REQUEST); bg.resident-=charge;
}
#endif
