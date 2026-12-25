/* Canonical kernel adapter, real DDX/master/module and actual Mesa client.
 * Platform services model only leases, backing, clock and physical transport.
 * SPDX-License-Identifier: MIT */
#include "openchrome_kernel_test.c"
#include "via_drm_replay.h"
#include "../../src/kernel/drivers/video/unichrome/via_drm/master.h"
#include "xddx_drm.h"
#include "via_drm.h"
#include "xddx_xvmc.h"
#include "xddx_dri.h"
#include "xddx_protocol.h"
#include "xddx_xv.h"
#include "resource.h"
#include "via_xvmc.h"
#include "via_xvpriv.h"
#include "via_screen.h"
#include "src/kernel/drivers/video/unichrome/unichrome3d.h"
#include "src/kernel/drivers/video/render3d.h"
#include <X11/extensions/XvMC.h>
#include <X11/extensions/XvMCproto.h>

static struct uc_via_master_transport *binding;
static struct uc_engine *bound_engine;
static bool refuse_allocator_free;
static bool refuse_client_close;
static unsigned refused_client_closes;
static int checked_close(void *ctx,void *file)
{
    if(refuse_client_close){refuse_client_close=false;refused_client_closes++;return -ESTALE;}
    return uc_via_master_drm_ops.close(ctx,file);
}
static unsigned allocator_frees;
static int decoder_error;
static bool palette_after_submit_error;
static bool probe_recovery_lock;
static unsigned recovery_lock_checks;
static bool probe_sdk_lock;
static bool corrupt_unlock_count;
static bool refuse_unlock_authority,refuse_after_commit,authority_refused;
static unsigned recovery_commits;
int chrome_adapter_stop(struct uc_engine *);
#ifndef CHROME_WGL_CLIENT
void chrome_mesa_draw(void);
void chrome_mesa_lock_start(void);
void chrome_mesa_lock_pending(void);
void chrome_mesa_lock_finish(void);
void chrome_mesa_holder_start(void);
void chrome_mesa_holder_yield(void);
void chrome_mesa_holder_finish(void);
void chrome_mesa_lost_end(void);
void chrome_mesa_prepare_loss(void);
#endif
static unsigned park_obstruction;
/* fx-chromerec Part 11 (review r8 finding 1): one DRI1 ENTER_VERIFY after a
 * completed EnterVT meets a pinned page (via_drm/ddx.c: -5), as a hang that
 * outlived the DOS session leaves it. The pin stays until the row clears it
 * (uc_replay_park_obstruction(0)); it also defeats uc_via_cpu_idle. */
static bool enter_verify_obstruction;
static int checked_vt(void *ctx,unsigned event)
{
    if (event==XDDX_DRI1_ENTER_VERIFY && enter_verify_obstruction) {
        enter_verify_obstruction=false;uc_replay_park_obstruction(1);
    }
    unsigned obstruction=event==XDDX_DRI1_LEAVE_COMMIT ? park_obstruction : 0;
    if (obstruction) {park_obstruction=0;uc_replay_park_obstruction(obstruction);}
    int error=uc_via_master_ddx_vt(ctx,event);
    if(!error && event==XDDX_DRI1_RECOVER_COMMIT) {
        recovery_commits++;
        assert(((drm_via_sarea_t *)((char *)uc_via_sarea(bound_engine->drm)+uc_via_master_sarea_offset()))->ctxOwner==~0u);
        if (refuse_after_commit) authority_refused=true;
    }
    if(!error && event==XDDX_DRI1_RECOVER_VERIFY && corrupt_unlock_count) {
        for(unsigned i=0;i<3;i++) DRILock(xddx_current->current->scrn->pScreen,0);
        corrupt_unlock_count=false;
    }
    if(!error && event==XDDX_DRI1_RECOVER_VERIFY && refuse_unlock_authority) authority_refused=true;
    if (obstruction) {
        if(error!=-EBUSY)fprintf(stderr,"park obstruction=%u result=%d\n",obstruction,error);
        assert(error==-EBUSY);uc_replay_park_obstruction(0);
    }
    if (!error && probe_recovery_lock &&
        (event==XDDX_DRI1_RECOVER_PREPARE || event==XDDX_DRI1_RECOVER_START)) {
        XF86DRISAREAPtr shared=uc_via_sarea(bound_engine->drm);
        volatile unsigned *word=&shared->lock.lock;
        unsigned value=__atomic_load_n(word,__ATOMIC_ACQUIRE);
        assert(value&_DRM_LOCK_HELD);
        unsigned expected=value&~(_DRM_LOCK_HELD|_DRM_LOCK_CONT);
        /* Mesa's LOCK_HARDWARE fast CAS cannot acquire during either gap. */
        assert(!__atomic_compare_exchange_n(word,&expected,expected|_DRM_LOCK_HELD,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
        if (event==XDDX_DRI1_RECOVER_PREPARE) {
#ifndef CHROME_WGL_CLIENT
            if(probe_sdk_lock) chrome_mesa_lock_start();
#endif
            shared->drawableTable[0].stamp=0x5a123456;
            ((unsigned char *)shared)[8191]=0x71;
        } else {
#ifndef CHROME_WGL_CLIENT
            if(probe_sdk_lock) chrome_mesa_lock_pending();
#endif
            assert(shared->drawableTable[0].stamp==0x5a123456 && ((unsigned char *)shared)[8191]==0x71);
        }
        recovery_lock_checks++;
    }
    return error;
}
static unsigned decoder_commands;
static unsigned decoder_pci_commands,decoder_agp_commands;
static int checked_ioctl(void *ctx,void *file,uint32_t command,void *argument,uint32_t bytes)
{
    if(command==DRM_IOCTL_VIA_PCICMD || command==DRM_IOCTL_VIA_CMDBUFFER) {
        decoder_commands++;
        if(command==DRM_IOCTL_VIA_PCICMD)decoder_pci_commands++;
        else decoder_agp_commands++;
        if(decoder_error)return decoder_error;
    }
    if(command==DRM_IOCTL_VIA_FREEMEM) {
        allocator_frees++;
        if(refuse_allocator_free)return -EBUSY;
    }
    int error=uc_via_master_drm_ops.ioctl(ctx,file,command,argument,bytes);
    if(!error && palette_after_submit_error &&
       (command==DRM_IOCTL_VIA_PCICMD || command==DRM_IOCTL_VIA_CMDBUFFER)) {
        /* Physical decoder failure after a successfully copied batch. */
        palette_after_submit_error=false;xvmc_mpeg_status=0x274;
    }
    return error;
}
static bool generation_valid(void *ctx,uint64_t epoch)
{
    /* fx-recland: as production via_platform.c ddx_generation, a quarantined
     * engine admits its own recovery/retirement scope (fx-chromerec) and the
     * presenter's idle-proven stop (fx-chromefin part 14). */
    extern bool fbdev_stop_task(void) __attribute__((weak));
    return ctx==bound_engine && !stale && epoch==bound_engine->generation && epoch==bound_engine->fb->generation &&
        (!bound_engine->quarantined || bound_engine->recovering ||
         (fbdev_stop_task && fbdev_stop_task() && bound_engine->cpu_safe));
}
#ifndef CHROME_REAL_PLATFORM
static int authorize(void *ctx) { return !authority_refused && generation_valid(ctx,bound_engine->generation)?0:-ESTALE; }
#endif
static int module_quiesce(struct uc_engine *e)
{
    /* Match the production DDX's retirement proof after containment. */
    if (e->quarantined && e->cpu_safe) return 0;
    int error=uc_via_engine_claim(e->drm);if(!error)uc_via_engine_release(e->drm);return error;
}
#ifndef CHROME_REAL_PLATFORM
static int module_start(struct uc_engine *e,uint32_t first,uint32_t bytes)
{ (void)first;(void)bytes;return e==bound_engine && e->drm?0:-ENODEV; }
static int module_stop(struct uc_engine *e)
{ return e==bound_engine && binding?0:-EBUSY; }
#endif
/* fx-recland: the fx-chromerec helpers below are compiled in the real
 * platform composition too (its fixture renames this file's main, which
 * calls them); only the fixture's platform functions are excluded there. */
static int native_row_error;
/* fx-chromerec Part 11: the owner's port, for a direct call of the unwind's
 * backstop (chrome_port_vt_unwind on an entered server). */
static struct chrome_port *resident_port;
int __real_chrome_port_resident_rows(struct chrome_port *,unsigned);
int __wrap_chrome_port_resident_rows(struct chrome_port *p,unsigned rows)
{ resident_port=p;return native_row_error ? native_row_error : __real_chrome_port_resident_rows(p,rows); }
static void retained_vt_leave(void)
{
    struct xddx *server=xddx_current;
    uint8_t *sarea=uc_via_sarea(bound_engine->drm);
    sarea[8191]=0x6a;
    assert(!xddx_dri1_lent_resume(server));
    uc_replay_native_fail_allocation(1);
    assert(xddx_leave(server)==-ENOMEM && !server->current->dri1_vt_retained);
    struct uc_via_stats stats;uc_via_stats_get(bound_engine->drm,&stats);
    assert(!stats.clients_paused && !stats.parked && server->state==XDDX_ACTIVE && !server->fault);
    stale=true;assert(xddx_leave(server)==-ESTALE && !server->current->dri1_vt_retained);stale=false;
    assert(!xddx_leave(server));
    uc_via_stats_get(bound_engine->drm,&stats);
    assert(server->state==XDDX_AWAY && stats.clients_paused && stats.parked && !stats.irq_installed);
    assert(uc_via_master_ddx_retire(binding)==-EBUSY);
    assert(xddx_close(server)==-EBUSY);
    /* A userspace SAREA alias can still be written while its syscalls wait.
     * The retained kernel copy, including the original DRI lock, is restored
     * before any original EnterVT callback observes the allocation again. */
    memset(sarea,0xa5,8192);
    assert(bound_engine->ops.sync(bound_engine)==-EAGAIN && bound_engine->active && !bound_engine->quarantined);
    uint64_t before=uc_replay_native_now();
    uc_via_poll(bound_engine->drm);uc_via_irq_handler(bound_engine->drm);
    assert(uc_replay_native_now()==before);
}
static void retained_vt_enter(void)
{
    struct xddx *server=xddx_current;
    struct xddx_layout layout=server->current->layout;
    struct xddx_mode mode=server->mode;
    assert(!xddx_enter(server,&layout,&mode));
    assert(!xddx_dri1_lent_pause(server));
    struct uc_via_stats stats;uc_via_stats_get(bound_engine->drm,&stats);
    assert(!stats.clients_paused && !stats.parked && !stats.lost);
    assert(((uint8_t *)uc_via_sarea(bound_engine->drm))[8191]==0x6a);
}
#ifndef CHROME_WGL_CLIENT
static void server_client_contention(struct uc_engine *e)
{
    assert(!xddx_dri1_lent_pause(xddx_current));
    const char *selected=getenv("CHROME_R3_LOCK_OPERATION");
    if (!selected) {
    chrome_mesa_holder_start();
    uint64_t start=uc_replay_native_now();
    assert(e->ops.sync(e)==-EAGAIN && !e->quarantined && !xddx_current->fault);
    assert(uc_replay_native_now()-start>=500000u); /* production ring budget */
    assert(uc_ddx_recover(e)==-EBUSY && !e->quarantined && !xddx_current->fault);
    chrome_mesa_holder_finish();
    }
    for(unsigned op=0;op<3;op++) {
        if (selected && (unsigned)atoi(selected)!=op) continue;
        chrome_mesa_holder_start();uc_replay_sleep_hook(chrome_mesa_holder_yield);
        uint64_t start=uc_replay_native_now();
        if(!op) assert(!e->ops.copy_rect(e,&(struct fb_rect){0,0,4,4},4,4));
        else if(op==1) assert(!xddx_leave(xddx_current));
        else assert(!xddx_dri1_recover_lock(xddx_current));
        assert(uc_replay_native_now()>start && !xddx_current->fault && !e->quarantined);
        uc_replay_sleep_hook(NULL);chrome_mesa_holder_finish();
        if(op==1) retained_vt_enter();
        else if(op==2) assert(!xddx_dri1_recover_unlock(xddx_current));
        chrome_mesa_draw();
        assert(!xddx_dri1_lent_pause(xddx_current));
    }
    puts("r3 server lock: real Mesa holder survives 2D, LeaveVT and recover_lock provider sleeps; busy budgets never fault/quarantine PASS");
}
/* fx-chromerec Part 7 (review r4 finding 2): fbdev_panic_scanout_home runs
 * with interrupts off and may interrupt a live Mesa client that holds the
 * DRI lock. panic_home writes the OpenChrome VIAAdjustFrame origin of both
 * IGAs only: no sync, no DRI lock, no provider sleep, no time spent. */
static unsigned panic_sleeps;
static void panic_sleep(void) { panic_sleeps++; }
static unsigned crtc_position(uint8_t index)
{
    for(unsigned i=0;i<crtc_writes && i<sizeof(crtc_order);i++) if(crtc_order[i]==index) return i;
    assert(!"CRTC register not written"); return 0;
}
static void panic_home_client_lock(struct uc_engine *e)
{
    assert(!xddx_dri1_lent_pause(xddx_current) && !e->early_cle266);
    chrome_mesa_holder_start();
    volatile unsigned *word=&((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock;
    unsigned held=__atomic_load_n(word,__ATOMIC_ACQUIRE);
    assert(held&_DRM_LOCK_HELD);
    /* A flip interrupted by the panic: another origin on both IGAs. */
    crtc[0x0d]=0x12;crtc[0x0c]=0x34;crtc[0x34]=0x05;crtc[0x48]=0xe3;
    crtc[0x62]=0xff;crtc[0x63]=0x56;crtc[0x64]=0x78;crtc[0xa3]=0x07;
    crtc_writes=0;panic_sleeps=0;uc_replay_sleep_hook(panic_sleep);
    uint64_t now=uc_replay_native_now();
    e->ops.panic_home(e);
    uc_replay_sleep_hook(NULL);
    assert(!panic_sleeps && uc_replay_native_now()==now);
    assert(__atomic_load_n(word,__ATOMIC_ACQUIRE)==held && !xddx_current->fault && !e->quarantined);
    assert(!crtc[0x0d] && !crtc[0x0c] && !crtc[0x34] && crtc[0x48]==0xe0);
    assert(crtc[0x62]==0x01 && !crtc[0x63] && !crtc[0x64] && !crtc[0xa3]);
    unsigned fire=crtc_position(0x34);
    assert(fire>crtc_position(0x0c) && fire>crtc_position(0x0d) && fire>crtc_position(0x48));
    (void)crtc_position(0x62);(void)crtc_position(0x63);(void)crtc_position(0x64);(void)crtc_position(0xa3);
    chrome_mesa_holder_finish();
    chrome_mesa_draw();
    assert(!xddx_dri1_lent_pause(xddx_current));
    puts("chromerec r4 finding 2: panic_home with a Mesa client holding the DRI lock writes both IGA origins (CR34 last), no sleep, no lock, no sync PASS");
}
/* fx-chromerec Part 7 (review r4 finding 1, master): the server's own
 * release is admitted by identity. Linux v6.1.100 registers DRM_IOCTL_UNLOCK
 * as DRM_AUTH only (drm_ioctl.c:611); a display generation that moved while
 * the server held the lock (the transport answers -ESTALE to every other
 * request) must not strand the SAREA word. Original DRIUnlock -> xddx
 * drmUnlock -> production via_drm/ddx.c transport -> uc_via_native_unlock. */
static void master_unlock_stale(struct uc_engine *e)
{
    struct xddx *server=xddx_current;
    assert(!xddx_dri1_lent_pause(server) && !server->fault && xddx_dri1_lock_depth(server)==0);
    volatile unsigned *word=&((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock;
    ScreenPtr screen=server->current->scrn->pScreen;
    DRILock(screen,0);
    unsigned held=__atomic_load_n(word,__ATOMIC_ACQUIRE);
    assert((held&_DRM_LOCK_HELD) && xddx_dri1_lock_depth(server)==1);
    /* A client waiter published CONT: the release cannot take a fast CAS. */
    __atomic_or_fetch(word,_DRM_LOCK_CONT,__ATOMIC_ACQ_REL);
    stale=true;
    DRIUnlock(screen);
    stale=false;
    unsigned after=__atomic_load_n(word,__ATOMIC_ACQUIRE);
    if (after&_DRM_LOCK_HELD || server->fault)
        fprintf(stderr,"master stale unlock word=%#x fault=%s depth=%d\n",after,
            server->fault?server->fault:"none",xddx_dri1_lock_depth(server));
    assert(!(after&_DRM_LOCK_HELD) && after==(held&~(_DRM_LOCK_HELD|_DRM_LOCK_CONT)));
    assert(!server->fault && xddx_dri1_lock_depth(server)==0);
    chrome_mesa_draw();
    assert(!xddx_dri1_lent_pause(server));
    puts("chromerec r4 finding 1: server DRIUnlock with CONT published and a stale display generation releases by identity (word back to the server's context, no fault) PASS");
}
#endif
/* fx-chromerec Part 7 (review r4 finding 5): a refused common recovery
 * admission (render_recover phase 0) rolls back only the DRI reference the
 * recovery lock added. A retained exclusion (an interrupted LeaveVT, the
 * retained return's reference) stays held, as xddx_recover keeps it. */
static unsigned render_recover_refusals;
static int refuse_render_recover(struct uc_engine *e,unsigned phase)
{ (void)e; assert(!phase); render_recover_refusals++; return -EBUSY; }
static void recover_refusal(struct uc_engine *e,int depth)
{
    struct xddx *server=xddx_current;
    volatile unsigned *word=&((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock;
    unsigned before=__atomic_load_n(word,__ATOMIC_ACQUIRE)&~_DRM_LOCK_CONT;
    assert(xddx_dri1_lock_depth(server)==depth);
    int (*saved)(struct uc_engine *,unsigned)=e->render_recover;
    e->render_recover=refuse_render_recover;
    unsigned refusals=render_recover_refusals;
    const char *fault=server->fault;   /* a failed LeaveVT has latched its own */
    assert(uc_ddx_recover(e)==-EBUSY && render_recover_refusals==refusals+1 && !e->recovering);
    e->render_recover=saved;
    assert(xddx_dri1_lock_depth(server)==depth && server->fault==fault);
    unsigned after=__atomic_load_n(word,__ATOMIC_ACQUIRE)&~_DRM_LOCK_CONT;
    /* Depth 0: the recovery's own reference was taken and given back. */
    if (depth) assert(after==before); else assert(!(after&_DRM_LOCK_HELD));
}
static void recover_refusal_keeps_retained(struct uc_engine *e)
{
    struct xddx *server=xddx_current;
    assert(server->current->dri1_vt_retained && xddx_dri1_lock_depth(server)==1);
    assert(((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock&_DRM_LOCK_HELD);
    recover_refusal(e,1);
    assert(server->current->dri1_vt_retained);
    puts("chromerec r4 finding 5: refused recovery admission keeps the retained LeaveVT DRI exclusion (SAREA word still the server's) PASS");
}
static void recover_refusal_depths(struct uc_engine *e)
{
    struct xddx *server=xddx_current;
    assert(!xddx_dri1_lent_pause(server));
    recover_refusal(e,0);
    assert(!(((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock&_DRM_LOCK_HELD));
    assert(!xddx_dri1_lent_resume(server));
    recover_refusal(e,1);
    assert(((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock&_DRM_LOCK_HELD);
    assert(!xddx_dri1_lent_pause(server) && !xddx_dri1_lock_depth(server));
    puts("chromerec r4 finding 5: refused recovery admission releases only the reference the recovery lock added (depth 0 released, depth 1 kept) PASS");
}
static void recovery_live(struct uc_engine *e,bool during_handback)
{
    struct xddx *server=xddx_current;
    ScrnInfoPtr scrn=server->current->scrn;
    VIAPtr via=VIAPTR(scrn);
    struct buffer_object *front=via->drmmode.front_bo;
    unsigned claims_before=active_claims();
    struct uc_via_stats before,after;uc_via_stats_get(e->drm,&before);
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    uc_replay_recovery_hang(true);
    if (during_handback) {
        assert(xddx_leave(server)<0 && scrn->vtSema && server->state==XDDX_ACTIVE);
        assert(server->current->dri1_vt_retained);
        recover_refusal_keeps_retained(e);
    } else assert(e->ops.sync(e)<0 && e->quarantined);
    /* A corrupt read-back and a missing actual command-DMA marker each
     * retain the same files/BOs/snapshots. No generic fault clear repairs it. */
    probe_recovery_lock=true;unsigned checks=recovery_lock_checks;
    for (unsigned failure=0;failure<4;failure++) {
        recovery_skip_copy=!failure;
        uc_replay_recovery_drop_marker(failure==1);
        corrupt_unlock_count=failure==2;
        refuse_unlock_authority=failure==3;
        unsigned commits=recovery_commits;
        assert(uc_ddx_recover(e)<0 && e->quarantined && !e->active);
        assert(!corrupt_unlock_count && recovery_commits==commits);
        if (authority_refused) {
            authority_refused=false;
            xddx_dri1_recover_abort_unlock(server);
        }
        assert(!(((XF86DRISAREAPtr)uc_via_sarea(e->drm))->lock.lock&_DRM_LOCK_HELD));
        assert(xddx_dri1_recover_unlock_ready(server)==-EIO);
        uc_via_stats_get(e->drm,&after);
        assert(after.lost && after.clients_paused && !after.recovering && after.open_files==before.open_files);
        assert(e->cpu_safe && !e->ops.sync(e));
#ifdef CHROME_DOS_BROKER
        chrome_display_cpu_present();
#endif
        assert(server->recovery_failed && active_claims()==claims_before && front==via->drmmode.front_bo);
        xddx_fault_clear(server);assert(server->fault && server->recovery_failed);
    }
    refuse_unlock_authority=false;
    recovery_skip_copy=false;uc_replay_recovery_drop_marker(false);
#ifndef CHROME_WGL_CLIENT
    probe_sdk_lock=true;
#endif
    int error=uc_ddx_recover(e);
#ifndef CHROME_WGL_CLIENT
    if(probe_sdk_lock) chrome_mesa_lock_finish();
#endif
    probe_sdk_lock=false;
    if (error) fprintf(stderr,"recovery error=%d fault=%s\n",error,server->fault?server->fault:"none");
    assert(!error && e->active && !e->quarantined && e->cpu_safe);
    uc_via_stats_get(e->drm,&after);
    assert(!after.lost && !after.clients_paused && after.ring_up && after.open_files==before.open_files);
    assert(DRIGetSAREAPrivate(scrn->pScreen)); /* the resumed client may now own ctxOwner */
    assert(server==xddx_current && front==via->drmmode.front_bo && active_claims()==claims_before);
    assert(recovery_lock_checks==checks+10);probe_recovery_lock=false;
    unsigned commits=recovery_commits;
    refuse_after_commit=true;
    assert(!uc_ddx_recover(e) && recovery_commits==commits+1);
    assert(authority_refused && server->fault && !strcmp(server->fault,"xddx_recover_unlock_failed") && !server->recovery_failed);
    authority_refused=refuse_after_commit=false;
    xddx_dri1_recover_abort_unlock(server);
    xddx_fault_clear(server);assert(!server->fault);
    xvmc_storage_model=false;
    puts("Canonical live Mesa recovery: original STOP/init, PIO blit read-back, actual DMA marker, decoder reset/idle, failed-test quarantine, unchanged mode/client/BO IDs PASS");
}
#ifndef CHROME_REAL_PLATFORM
void uc_via_kernel_bind(struct uc_engine *e,const struct pci_func *p,volatile uint8_t *mmio,uint32_t bytes)
{
    (void)mmio;assert(p==&functions[3] && bytes==(8u<<20) && !binding);
    bound_engine=e;
    e->drm=uc_replay_display_start(p->device,e->fb->phys,p->bar[1],bytes,e->fb->size,bytes-e->fb->size);
    e->drm_start=module_start;e->drm_stop=module_stop;e->drm_quiesce=module_quiesce;
    pixels=uc_replay_native_vram();
}
int uc_via_kernel_ddx_bind(struct uc_engine *e,struct xddx_services *services)
{
    assert(e==bound_engine);
    int error=uc_via_master_transport_bind(uc_replay_native_master(),e,e->generation,
        generation_valid,"pci:0000:01:00.0",&binding);
    if(error)return error;
    static struct xddx_drm_ops checked;
    checked=uc_via_master_drm_ops;checked.ioctl=checked_ioctl;checked.close=checked_close;
    services->drm=&checked;services->drm_ctx=binding;
    services->dri1_authorize=authorize;services->dri1_attach=uc_via_master_ddx_attach;
    services->dri1_retire=uc_via_master_ddx_retire;
    services->dri1_vt=checked_vt;
    services->log=message;
    return 0;
}
int uc_via_kernel_ddx_unbind(struct uc_engine *e)
{
    assert(e==bound_engine);
    if(!binding)return 0;
    int error=uc_via_master_transport_unbind(binding);
    if(error)return error;
    binding=NULL;error=uc_replay_owner_stop();
    if(!error)e->drm=NULL;
    return error;
}
int uc_via_kernel_session_rebind(struct uc_engine *e,gen_t old)
{
    assert(e==bound_engine && e->session_away && binding);
    return uc_via_master_transport_rebind(binding,old,e->generation);
}
void *uc_via_kernel_dma_alloc(struct uc_engine *e,gen_t epoch,size_t bytes)
{ return generation_valid(e,epoch)?uc_replay_native_alloc(bytes):NULL; }
int uc_via_kernel_dma_free(struct uc_engine *e,gen_t epoch,void *p,size_t bytes)
{ (void)bytes;if(!generation_valid(e,epoch))return -ESTALE;uc_replay_native_drain();uc_replay_native_free(p);return 0; }
#endif
void chrome_mesa_begin(struct uc_via_device *,const struct uc_mesa_config *);
void chrome_mesa_draw(void);
void chrome_mesa_end(void);
void chrome_mesa_unlock_retry(void);
/* Resource callbacks use the real screen/master. This deliberately does not
 * model a successful decoder transport or grant any client hardware map. */
static unsigned xvmc_authority_checks, xvmc_authority_refuse_at;
static unsigned xvmc_authority_away_at;
static bool xvmc_authority(void *ctx,uint64_t epoch,bool retiring)
{
    if (!retiring && ++xvmc_authority_checks == xvmc_authority_refuse_at) return false;
    if (!retiring && xvmc_authority_checks == xvmc_authority_away_at)
        xddx_current->screens[0].scrn->vtSema = FALSE;
    return generation_valid(ctx,epoch) && (!retiring || !module_quiesce(ctx));
}
static unsigned attribute_reads;
static int attribute_error;
static const struct xddx_services *xvmc_services;
static unsigned xvmc_allocations,xvmc_cut;
static void *xvmc_allocate(void *ctx,size_t bytes)
{ return ++xvmc_allocations==xvmc_cut?NULL:xvmc_services->alloc(ctx,bytes); }
static int attribute_get(ScrnInfoPtr s,Atom atom,INT32 *value,pointer data)
{ (void)s;(void)atom;*value=((viaPortPrivPtr)data)->xv_portnum;attribute_reads++;return Success; }
static int attribute_set(ScrnInfoPtr s,Atom atom,INT32 value,pointer data)
{ (void)s;(void)atom;(void)value;(void)data;return attribute_error; }
static void xvmc_port_wrappers(ScrnInfoPtr scrn)
{
    VIAPtr via=VIAPTR(scrn);viaPortPrivRec ports[2]={{0},{0}};
    ports[0].xv_portnum=11;ports[1].xv_portnum=12;
    DevUnion data[2]={{.ptr=&ports[0]},{.ptr=&ports[1]}};
    XF86VideoAdaptorRec a={.nPorts=2,.pPortPrivates=data,
        .GetPortAttribute=attribute_get,.SetPortAttribute=attribute_set,
        .PutImage=via->xv_adaptors[0]->PutImage};
    xvmc_services=xddx_current->sv;
    struct xddx_services failing=*xvmc_services;failing.alloc=xvmc_allocate;
    for(unsigned cut=1;cut<=2;cut++) {
        xvmc_allocations=0;xvmc_cut=cut;xddx_current->sv=&failing;
        assert(viaXvMCInitXv(scrn,&a)==BadAlloc);
        xddx_current->sv=xvmc_services;
        assert(!ports[0].xvmc_priv && !ports[1].xvmc_priv && a.GetPortAttribute==attribute_get);
    }
    attribute_reads=0;
    assert(!viaXvMCInitXv(scrn,&a));
    assert(attribute_reads==12);
    /* A real original callback refusal must cross the actual interceptor;
     * it cannot be concealed by its original void-like call sites. */
    int was_enabled=via->XvMCEnabled;via->XvMCEnabled=TRUE;attribute_error=BadValue;
    assert(a.PutImage(scrn,0,0,0,0,1,1,1,1,FOURCC_YV12,NULL,
        2,2,TRUE,NULL,&ports[0],NULL)==BadValue);
    attribute_error=0;via->XvMCEnabled=was_enabled;
    for(unsigned i=0;i<2;i++) {
        INT32 value=0;assert(!a.GetPortAttribute(scrn,0,&value,&ports[i]) && value==(INT32)(11+i));
        xfree(ports[i].xvmc_priv);ports[i].xvmc_priv=NULL;
    }
    assert(attribute_reads==14);attribute_reads=0;
}
static uint64_t storage_frozen_now(void *ctx) { (void)ctx; return 123; }
static uint64_t storage_late_now(void *ctx) { (void)ctx; static uint64_t t; return t+=60000; }
static void xvmc_storage(ScrnInfoPtr scrn,ClientPtr client,ClientPtr foreign,
                         XID surface,XID subpicture,unsigned surface_index)
{
    VIAPtr via=VIAPTR(scrn);
    ViaXvMCSurfacePriv *private=via->xvmc.sPrivs[surface_index];
    struct buffer_object *bo=private->memory_ref;
    unsigned claims_before=active_claims(),allocations_before=live;
    uint8_t bytes[64],saved[64];memset(bytes,0xa5,sizeof(bytes));
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    xvmc_mpeg_reads=xvmc_hqv_reads=0;
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes+1,62,FALSE));
    assert(bytes[0]==0xa5 && bytes[63]==0xa5);
    for(unsigned i=1;i<63;i++)assert(!bytes[i]);
    memset(bytes,0xa5,sizeof(bytes));
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,4096,bytes+1,62,FALSE));
    for(unsigned i=1;i<63;i++)assert(bytes[i]==0x80);
    assert(bytes[0]==0xa5 && bytes[63]==0xa5 && xvmc_mpeg_reads && xvmc_hqv_reads &&
        xvmc_hqv_address==(via->ChipId==0x3118?0xd00013d0:0xd00003d0));
    unsigned reads=xvmc_mpeg_reads;
    assert(viaNativeXvMCCopy(scrn,foreign,surface,FALSE,0,bytes,1,FALSE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,TRUE,0,bytes,1,FALSE)<0);
    assert(viaNativeXvMCCopy(scrn,client,subpicture,FALSE,0,bytes,1,FALSE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,6144,bytes,1,FALSE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,6143,bytes,2,TRUE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,SIZE_MAX,bytes,2,TRUE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,NULL,1,FALSE)<0);
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,0,FALSE)<0);
    assert(xvmc_mpeg_reads==reads);
    memcpy(saved,pixels+bo->offset+6080,64);
    for(unsigned i=0;i<64;i++)bytes[i]=(uint8_t)(i^0x5a);
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,6080,bytes,64,TRUE));
    assert(!memcmp(pixels+bo->offset+6080,bytes,64));
    memset(bytes,0,sizeof(bytes));
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,6080,bytes,64,FALSE));
    for(unsigned i=0;i<64;i++)assert(bytes[i]==(uint8_t)(i^0x5a));
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,6080,saved,64,TRUE));
    assert(!viaNativeXvMCCopy(scrn,client,subpicture,TRUE,4032,bytes,64,TRUE));
    memset(saved,0,sizeof(saved));
    assert(!viaNativeXvMCCopy(scrn,client,subpicture,TRUE,4032,saved,64,FALSE));
    assert(!memcmp(bytes,saved,64));
    assert(viaNativeXvMCCopy(scrn,client,subpicture,TRUE,4095,bytes,2,TRUE)<0);
    uint8_t *fb=via->FBBase;via->FBBase=NULL;
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE)==-12);
    via->FBBase=fb;
    bo->native_allocator_released=TRUE;
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE)<0);
    bo->native_allocator_released=FALSE;
    Bool claimed=bo->native_claimed;bo->native_claimed=FALSE;
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE)<0);
    bo->native_claimed=claimed;
    stale=true;reads=xvmc_mpeg_reads;
    assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE)<0);
    stale=false;assert(xvmc_mpeg_reads==reads);
    /* Whole original normal/Pro waits, with literal status/offset models.
     * The chip selector is varied only to test function dispatch; this is
     * not a PM800 device or H6 qualification claim. */
    unsigned chip=via->ChipId;
    via->ChipId=0x3118;
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE));
    assert(xvmc_hqv_address==0xd00013d0);
    via->ChipId=chip;
    for(unsigned failure=0;failure<8;failure++) {
        const struct xddx_services *original=xddx_current->sv;
        struct xddx_services clocks=*original;
        xvmc_mpeg_status=failure==0?0:failure==1?0x274:0x204;
        xvmc_hqv_status=failure==2?0x10:failure==3?0x8000:0;
        xvmc_read_fault=failure==4;
        if(failure==5) {xvmc_mpeg_status=0;clocks.now_us=storage_frozen_now;}
        if(failure>=6)clocks.now_us=storage_late_now;
        if(failure==7)xvmc_mpeg_status=0;
        xddx_current->sv=&clocks;
        uint8_t old=pixels[bo->offset];bytes[0]=old^0xff;
        reads=xvmc_mpeg_reads;
        if(failure==6) {
            /* Idle engines first observed after the clock passed upstream's
             * budget: success, as upstream (review r1 finding 3). Case 7
             * is the same late clock with a busy decoder: the deadline. */
            assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,TRUE));
            assert(pixels[bo->offset]==bytes[0] && !via->native_vt_failed && !xddx_current->fault &&
                xvmc_mpeg_reads-reads<=4 && active_claims()==claims_before);
            pixels[bo->offset]=old;xddx_current->sv=original;
            continue;
        }
        assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,TRUE)<0);
        assert(pixels[bo->offset]==old && via->native_vt_failed && xddx_current->fault);
        /* Upstream syncMpeg at the fixture's 1 us clock step: timeDiff >
         * VIA_XVMC_DECODERTIMEOUT (50000 us) after 50001 polls, then the
         * timeout recheck and the final status read; a frozen clock faults
         * after NXS_STALLED_POLLS (50000) polls without progress. */
        assert(xvmc_mpeg_reads-reads<=50003 && private->memory_ref==bo &&
            via->xvmc.sPrivs[surface_index]==private && active_claims()==claims_before);
        xddx_current->sv=original;
        xddx_fault_clear(xddx_current);
        assert(viaNativeXvMCCopy(scrn,client,surface,FALSE,0,bytes,1,FALSE)<0 && via->native_vt_failed);
        /* An unresponsive decoder retains real clients and BOs even after
         * engine/ring reinitialization. The original waits must pass before
         * the production recovery transaction can certify resumption. */
        if (!failure) {
            assert(uc_ddx_recover(bound_engine)<0 && bound_engine->quarantined);
            struct uc_via_stats stats;uc_via_stats_get(bound_engine->drm,&stats);
            assert(stats.lost && stats.clients_paused && private->memory_ref==bo && active_claims()==claims_before);
            assert(bound_engine->cpu_safe && !bound_engine->ops.sync(bound_engine));
        }
        xvmc_read_fault=false;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
        assert(!uc_ddx_recover(bound_engine) && !bound_engine->quarantined && !via->native_vt_failed);
        assert(private->memory_ref==bo && via->xvmc.sPrivs[surface_index]==private);
    }
    assert(active_claims()==claims_before && live==allocations_before && !bo->ptr);
    xvmc_storage_model=false;
    puts("XvMC owned surface/subpicture copies: original layouts and decoder/HQV waits, guarded intervals, identity, stale generation, map/idle/error/deadline/frozen-clock refusal, late idle success and retained backing PASS");
}
static void xvmc_composite(ScrnInfoPtr scrn,ClientPtr client,ClientPtr foreign,XID surface,XID subpicture)
{
    VIAPtr via=VIAPTR(scrn);
    ViaXvMCSurfacePriv *private=NULL;
    for(unsigned i=0;i<VIA_XVMC_MAX_SURFACES;i++)if(via->xvmc.surfaces[i]==subpicture)private=via->xvmc.sPrivs[i];
    assert(private && private->memory_ref);
    struct buffer_object *bo=private->memory_ref;
    unsigned held_claims=active_claims(),allocations=live;
    uint8_t bytes[7+19*10+13],saved[4096];
    for(unsigned i=0;i<sizeof(bytes);i++)bytes[i]=(uint8_t)(i*13+1);
    memcpy(saved,pixels+bo->offset,sizeof(saved));
    struct via_native_xvmc_image image={bytes,sizeof(bytes),7,19,13,11,FOURCC_IA44};
    struct {int sx,sy,dx,dy;unsigned w,h;} cases[]={
        {0,0,0,0,13,11},{2,3,7,9,5,4},{0,0,-3,-2,13,11},
        {-2,-3,4,5,13,11},{-2,1,-3,4,13,11},{10,8,62,63,13,11},
        {0,0,64,0,13,11},{13,0,0,0,13,11},{0,11,0,0,13,11},
        {0,0,0,0,0,11},{0,0,0,0,13,0},{-32768,-32768,-32768,-32768,65535,65535},
        {32767,32767,0,0,65535,65535},{0,0,32767,32767,65535,65535}
    };
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    for(unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
        memset(pixels+bo->offset,0x6d,4096);
        uint8_t left=pixels[bo->offset-1],right=pixels[bo->offset+4096];
        assert(!viaNativeXvMCComposite(scrn,client,subpicture,&image,cases[c].sx,cases[c].sy,
                                      cases[c].w,cases[c].h,cases[c].dx,cases[c].dy));
        /* Independent pixel-domain oracle, including both clipping edges.
         * No call into the imported clipping helper computes expectations. */
        for(int y=0;y<64;y++)for(int x=0;x<64;x++) {
            int sx=cases[c].sx+x-cases[c].dx,sy=cases[c].sy+y-cases[c].dy;
            bool inside=x>=cases[c].dx && y>=cases[c].dy &&
                x-cases[c].dx<(int)cases[c].w && y-cases[c].dy<(int)cases[c].h &&
                sx>=0 && sy>=0 && sx<13 && sy<11;
            uint8_t expected=inside?bytes[7+19*sy+sx]:0x6d;
            assert(pixels[bo->offset+64*y+x]==expected);
        }
        assert(pixels[bo->offset-1]==left && pixels[bo->offset+4096]==right);
        memset(pixels+bo->offset,0x6d,4096);
        unsigned pci_before=decoder_pci_commands,agp_before=decoder_agp_commands;
        assert(!viaNativeXvMCClear(scrn,client,subpicture,cases[c].dx,cases[c].dy,
                                  cases[c].w,cases[c].h,0xa5));
        bool any_pixel=false;
        for(int y=0;y<64;y++)for(int x=0;x<64;x++) {
            bool inside=x>=cases[c].dx && y>=cases[c].dy &&
                x-cases[c].dx<(int)cases[c].w && y-cases[c].dy<(int)cases[c].h;
            any_pixel|=inside;
            assert(pixels[bo->offset+64*y+x]==(inside?0xa5:0x6d));
        }
        if(!any_pixel)assert(pci_before==decoder_pci_commands && agp_before==decoder_agp_commands);
        else if(via->ChipId==0x3118)assert(decoder_agp_commands>agp_before);
        else assert(decoder_pci_commands>pci_before && decoder_agp_commands==agp_before);
        assert(pixels[bo->offset-1]==left && pixels[bo->offset+4096]==right);
    }
    unsigned reads=xvmc_mpeg_reads;
    assert(viaNativeXvMCComposite(scrn,foreign,subpicture,&image,0,0,1,1,0,0)<0);
    assert(viaNativeXvMCComposite(scrn,client,surface,&image,0,0,1,1,0,0)<0);
    assert(viaNativeXvMCClear(scrn,foreign,subpicture,0,0,1,1,0xa5)<0);
    assert(viaNativeXvMCClear(scrn,client,surface,0,0,1,1,0xa5)<0);
    struct via_native_xvmc_image bad=image;
    bad.bytes--;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.pitch=12;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.offset=SIZE_MAX;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.pitch=SIZE_MAX;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.width=65536;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.data=NULL;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    bad=image;bad.format=FOURCC_AI44;assert(viaNativeXvMCComposite(scrn,client,subpicture,&bad,0,0,1,1,0,0)==-22);
    stale=true;assert(viaNativeXvMCComposite(scrn,client,subpicture,&image,0,0,1,1,0,0)<0);stale=false;
    assert(xvmc_mpeg_reads==reads);
    uint8_t *fb=via->FBBase;via->FBBase=NULL;
    assert(viaNativeXvMCComposite(scrn,client,subpicture,&image,0,0,1,1,0,0)==-12);
    via->FBBase=fb;
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services failing=*services;failing.alloc=xvmc_allocate;
    xvmc_services=services;xvmc_allocations=0;xvmc_cut=1;xddx_current->sv=&failing;
    unsigned commands=decoder_commands;
    assert(viaNativeXvMCClear(scrn,client,subpicture,0,0,1,1,0xa5)==-12);
    assert(decoder_commands==commands && !xddx_current->fault);
    xddx_current->sv=services;xvmc_cut=0;
    /* A second typed child uses AI44, a smaller logical rectangle and the
     * parent's padded allocation pitch. No row padding may be overwritten. */
    XID small_id=subpicture+30;
    xvmcCreateSubpictureReq create={.reqType=CheckExtension(XvMCName)->base,.length=sizeof(create)/4,
        .xvmcReqType=xvmc_CreateSubpicture,.context_id=surface-1,.subpicture_id=small_id,
        .xvimage_id=FOURCC_AI44,.width=17,.height=19};
    unsigned char reply[64];unsigned used=0;
    assert(!xddx_extension_dispatch(client,&create,sizeof(create),reply,sizeof(reply),&used));
    uint32_t details[2];memcpy(details,reply+32,sizeof(details));
    struct buffer_object *small=via->xvmc.sPrivs[details[0]]->memory_ref;
    memset(pixels+small->offset,0x6d,4096);image.format=FOURCC_AI44;
    assert(!viaNativeXvMCComposite(scrn,client,small_id,&image,0,0,13,11,12,15));
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++)
        assert(pixels[small->offset+64*y+x]==(x>=12 && x<17 && y>=15 && y<19?
            bytes[7+19*(y-15)+x-12]:0x6d));
    assert(!viaNativeXvMCClear(scrn,client,small_id,12,15,13,11,0xa5));
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++)
        assert(pixels[small->offset+64*y+x]==(x>=12 && x<17 && y>=15 && y<19?0xa5:0x6d));
    FreeResource(small_id,RT_NONE);image.format=FOURCC_IA44;
    /* A real decoder wait failure retains the resource and quarantine.
     * Subsequent generic fault clearing never makes this BO reusable. */
    uint8_t before=pixels[bo->offset];xvmc_mpeg_status=0x274;
    assert(viaNativeXvMCComposite(scrn,client,subpicture,&image,0,0,1,1,0,0)<0);
    assert(via->native_vt_failed && xddx_current->fault && pixels[bo->offset]==before);
    xddx_fault_clear(xddx_current);
    assert(viaNativeXvMCComposite(scrn,client,subpicture,&image,0,0,1,1,0,0)<0);
    assert(active_claims()==held_claims && live==allocations && !bo->ptr);
    /* Fixture-only independent stop disposal, never production recovery. */
    xvmc_mpeg_status=0x204;assert(!module_quiesce(bound_engine));
    xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    decoder_error=-5;commands=decoder_commands;before=pixels[bo->offset];
    /* The shared guard reports the failed post-operation authority as
     * EACCES; the injected copied submission itself returned EIO. */
    assert(viaNativeXvMCClear(scrn,client,subpicture,0,0,1,1,0xa5)==-13);
    assert(decoder_commands>commands && via->native_vt_failed && xddx_current->fault && pixels[bo->offset]==before);
    decoder_error=0;xddx_fault_clear(xddx_current);
    assert(viaNativeXvMCClear(scrn,client,subpicture,0,0,1,1,0xa5)<0);
    assert(!module_quiesce(bound_engine));
    xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    memcpy(pixels+bo->offset,saved,sizeof(saved));xvmc_storage_model=false;
    puts("XvMC whole upstream clear/composite: normal PCI/Pro AGP, IA44/AI44, independent clipped pixels/padding, short extremes, allocation/identity/map/format/extent/stale refusals and wait/submit failure retention PASS");
}
static ViaXvMCSurfacePriv *xvmc_record(ScrnInfoPtr scrn,XID id,unsigned *index)
{
    VIAPtr via=VIAPTR(scrn);
    for(unsigned i=0;i<VIA_XVMC_MAX_SURFACES;i++)if(via->xvmc.surfaces[i]==id) {
        *index=i;return via->xvmc.sPrivs[i];
    }
    assert(false);return NULL;
}
static void xvmc_palette_blend(ScrnInfoPtr scrn,ClientPtr client,ClientPtr foreign,
                               XID parent,XID surface,XID subpicture,unsigned port)
{
    VIAPtr via=VIAPTR(scrn);unsigned si,pi;
    ViaXvMCSurfacePriv *target=xvmc_record(scrn,surface,&si),*sub=xvmc_record(scrn,subpicture,&pi);
    unsigned claims_before=active_claims(),memory_before=live;
    struct buffer_object *target_bo=target->memory_ref,*sub_bo=sub->memory_ref;
    uint8_t palette[48];for(unsigned i=0;i<48;i++)palette[i]=(uint8_t)(i*17+0x91);
    drm_via_sarea_t *sarea=DRIGetSAREAPrivate(scrn->pScreen);
    unsigned base=via->ChipId==0x3118?0x1000:0;
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    uc_replay_register_write(base+0x3c8,0xdeadbeef);
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,palette,48));
    assert(uc_replay_register_read(base+0x3c8)==0xdeadbeef); /* not displaying */
    for(unsigned i=0;i<16;i++)assert(sub->native_palette[i]==
        ((uint32_t)palette[i*3]<<8 | (uint32_t)palette[i*3+1]<<16 | (uint32_t)palette[i*3+2]<<24 | i*16 | 7));
    sarea->XvMCSubPicOn[port]=pi|VIA_XVMC_VALID;
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,palette,48));
    assert(uc_replay_register_read(base+0x3c8)==sub->native_palette[15]);
    assert(uc_replay_register_read(base+0x3c4)==sub_bo->offset);
    assert(uc_replay_register_read(base+0x3c0)==(0x30000|64));
    int status=0x1234;
    assert(!viaNativeXvMCStatus(scrn,client,subpicture,TRUE,&status) && status==XVMC_DISPLAYING);
    sarea->XvMCSubPicOn[port]=0;
    /* A completed original palette transaction must not publish CPU state
     * when the outer typed-resource postcheck subsequently refuses. */
    uint32_t retained_palette[16];memcpy(retained_palette,sub->native_palette,sizeof(retained_palette));
    uint8_t rejected_palette[48];memset(rejected_palette,0x37,sizeof(rejected_palette));
    sarea->XvMCSubPicOn[port]=pi|VIA_XVMC_VALID;
    unsigned palette_commands=decoder_commands;
    xvmc_authority_checks=0;xvmc_authority_refuse_at=2;
    assert(viaNativeXvMCPalette(scrn,client,subpicture,rejected_palette,sizeof(rejected_palette))<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==2 && decoder_commands>palette_commands &&
        uc_replay_register_read(base+0x3c8)==0x373737f7u &&
        !memcmp(retained_palette,sub->native_palette,sizeof(retained_palette)) &&
        !via->native_vt_failed && sub->memory_ref==sub_bo);
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,rejected_palette,sizeof(rejected_palette)));
    assert(sub->native_palette[0]==0x37373707u);
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,palette,48));
    sarea->XvMCSubPicOn[port]=0;
    assert(!viaNativeXvMCStatus(scrn,client,subpicture,TRUE,&status) && !status);
    sarea->XvMCDisplaying[port]=si|VIA_XVMC_VALID;
    assert(!viaNativeXvMCStatus(scrn,client,surface,FALSE,&status) && status==XVMC_DISPLAYING);
    sarea->XvMCDisplaying[port]=0;
    assert(!viaNativeXvMCStatus(scrn,client,surface,FALSE,&status) && !status);
    unsigned commands=decoder_commands;
    status=0x1234;
    assert(viaNativeXvMCStatus(scrn,foreign,surface,FALSE,&status)<0 && status==0x1234);
    assert(viaNativeXvMCStatus(scrn,client,surface,TRUE,&status)<0 && status==0x1234);
    assert(viaNativeXvMCStatus(scrn,client,subpicture,FALSE,&status)<0 && status==0x1234);
    assert(viaNativeXvMCStatus(scrn,client,surface,FALSE,NULL)==-22);
    assert(viaNativeXvMCPalette(scrn,foreign,subpicture,palette,48)<0);
    assert(viaNativeXvMCPalette(scrn,client,surface,palette,48)<0);
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,47)==-22);
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,49)==-22);
    assert(viaNativeXvMCPalette(scrn,client,subpicture,NULL,48)==-22);
    stale=true;assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,48)<0);stale=false;
    assert(decoder_commands==commands);
    struct via_native_xvmc_blend region={.sub_width=64,.sub_height=64,.surface_width=64,.surface_height=64};
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,subpicture,&region));
    assert(target->native_subpicture==subpicture);
    xvmc_authority_checks=0;xvmc_authority_refuse_at=2;
    assert(viaNativeXvMCBlend(scrn,client,0,surface,0,&region)<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==2 && target->native_subpicture==subpicture);
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,0,&region));
    xvmc_authority_checks=0;xvmc_authority_refuse_at=3;
    assert(viaNativeXvMCBlend(scrn,client,0,surface,subpicture,&region)<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==3 && !target->native_subpicture);
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,subpicture,&region));
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,0,&region) && !target->native_subpicture);
    assert(viaNativeXvMCBlend(scrn,foreign,0,surface,subpicture,&region)<0);
    assert(viaNativeXvMCBlend(scrn,client,0,subpicture,surface,&region)<0);
    XID source=surface+50;
    xvmcCreateSurfaceReq create={.reqType=CheckExtension(XvMCName)->base,.length=sizeof(create)/4,
        .xvmcReqType=xvmc_CreateSurface,.context_id=parent,.surface_id=source};
    unsigned char reply[256];unsigned used=0;
    assert(!xddx_extension_dispatch(client,&create,sizeof(create),reply,sizeof(reply),&used));
    unsigned source_index;ViaXvMCSurfacePriv *src=xvmc_record(scrn,source,&source_index);
    uint8_t saved[6144];memcpy(saved,pixels+target_bo->offset,sizeof(saved));
    for(unsigned i=0;i<6144;i++)pixels[src->memory_ref->offset+i]=(uint8_t)(i*31+17);
    memset(pixels+target_bo->offset,0x6d,6144);
    uint8_t before=pixels[target_bo->offset-1],after=pixels[target_bo->offset+6144];
    commands=decoder_commands;
    assert(!viaNativeXvMCBlend(scrn,client,source,surface,subpicture,&region));
    assert(decoder_commands>commands && target->native_subpicture==subpicture);
    xvmc_authority_checks=0;xvmc_authority_refuse_at=3;commands=decoder_commands;
    assert(viaNativeXvMCBlend(scrn,client,source,surface,0,&region)<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==3 && decoder_commands>commands && target->native_subpicture==subpicture);
    /* Check every Y/U/V or Y/UV byte after real original eight-bit blits. */
    for(unsigned i=0;i<6144;i++)assert(pixels[target_bo->offset+i]==(uint8_t)(i*31+17));
    assert(pixels[target_bo->offset-1]==before && pixels[target_bo->offset+6144]==after);
    commands=decoder_commands;region.sub_x=1;
    assert(viaNativeXvMCBlend(scrn,client,source,surface,0,&region)==-22);
    assert(decoder_commands==commands && target->native_subpicture==subpicture);region.sub_x=0;
    assert(viaNativeXvMCBlend(scrn,client,source,subpicture,surface,&region)<0);
    assert(viaNativeXvMCBlend(scrn,client,subpicture,surface,0,&region)<0);
    /* Same-sized children of a different parent cannot authorize a copy. */
    XID other=parent+70;
    xvmcCreateContextReq context={.reqType=create.reqType,.length=sizeof(context)/4,
        .xvmcReqType=xvmc_CreateContext,.context_id=other,.port=xddx_xvmc_port(scrn->pScreen,0,0),
        .surface_type_id=FOURCC_YV12,.width=64,.height=64};
    assert(!xddx_extension_dispatch(client,&context,sizeof(context),reply,sizeof(reply),&used));
    create.context_id=other;create.surface_id=other+1;
    assert(!xddx_extension_dispatch(client,&create,sizeof(create),reply,sizeof(reply),&used));
    assert(viaNativeXvMCBlend(scrn,client,other+1,surface,0,&region)<0 && decoder_commands==commands);
    FreeResource(other+1,RT_NONE);FreeResource(other,RT_NONE);
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services failing=*services;failing.alloc=xvmc_allocate;
    xvmc_services=services;xvmc_allocations=0;xvmc_cut=1;xddx_current->sv=&failing;
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,48)==-12 && decoder_commands==commands);
    xvmc_allocations=0;
    assert(viaNativeXvMCBlend(scrn,client,source,surface,0,&region)==-12 && target->native_subpicture==subpicture);
    xddx_current->sv=services;xvmc_cut=0;
    /* Successful child retirement clears the original association before
     * a new DIX resource may reuse its name, including a different BO. */
    refuse_allocator_free=true;FreeResource(subpicture,RT_NONE);
    assert(target->native_subpicture==subpicture && via->native_vt_failed && xddx_current->fault &&
        via->xvmc.sPrivs[pi]==sub && sub->memory_ref==sub_bo);
    xddx_fault_clear(xddx_current);
    assert(viaNativeXvMCBlend(scrn,client,0,surface,0,&region)<0 && target->native_subpicture==subpicture);
    refuse_allocator_free=false;assert(!module_quiesce(bound_engine)); /* fixture-only disposal */
    xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    FreeResource(subpicture,RT_NONE);assert(!target->native_subpicture);
    xvmcCreateSubpictureReq picture={.reqType=create.reqType,.length=sizeof(picture)/4,
        .xvmcReqType=xvmc_CreateSubpicture,.context_id=parent,.subpicture_id=subpicture,
        .xvimage_id=FOURCC_AI44,.width=64,.height=64};
    assert(!xddx_extension_dispatch(client,&picture,sizeof(picture),reply,sizeof(reply),&used));
    sub=xvmc_record(scrn,subpicture,&pi);sub_bo=sub->memory_ref;
    sarea->XvMCSubPicOn[port]=pi|VIA_XVMC_VALID;
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,palette,48));
    assert(uc_replay_register_read(base+0x3c0)==(0x10000|64));
    uint32_t other_address=sub_bo->offset+4096;
    assert(!viaNativeXvMCVideoOff(scrn,&other_address));
    assert(uc_replay_register_read(base+0x3c0)==(0x10000|64)); /* another BO is still selected */
    assert(!viaNativeXvMCVideoOff(scrn,NULL));
    assert(uc_replay_register_read(base+0x3c0)==64);
    assert(!viaNativeXvMCPalette(scrn,client,subpicture,palette,48));
    /* A refused hardware submission retains the child/client and palettes;
     * clearing only the shared fault must not allow reuse. */
    uint32_t previous[16];memcpy(previous,sub->native_palette,sizeof(previous));
    memset(palette,0xff,sizeof(palette));decoder_error=-5;commands=decoder_commands;
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,48)<0 && decoder_commands>commands);
    assert(via->native_vt_failed && xddx_current->fault && sub->memory_ref==sub_bo &&
        !memcmp(previous,sub->native_palette,sizeof(previous)));
    decoder_error=0;xddx_fault_clear(xddx_current);
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,48)<0);
    status=0x1234;assert(viaNativeXvMCStatus(scrn,client,subpicture,TRUE,&status)<0 && status==0x1234);
    assert(!module_quiesce(bound_engine)); /* fixture-only disposal */
    xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    /* A successful submission is still insufficient: the real original
     * sync path must reject a subsequent decoder error before publication. */
    xvmc_mpeg_status=0x204;palette_after_submit_error=true;
    assert(viaNativeXvMCPalette(scrn,client,subpicture,palette,48)<0);
    assert(!palette_after_submit_error && via->native_vt_failed && xddx_current->fault &&
        !memcmp(previous,sub->native_palette,sizeof(previous)) && sub->memory_ref==sub_bo);
    xvmc_mpeg_status=0x204;assert(!module_quiesce(bound_engine));
    xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    sarea->XvMCSubPicOn[port]=0;
    /* A real disable refusal cannot clear SAREA, free the BO, or lose its
     * DIX identity. This also covers the Pro secondary register bank. */
    decoder_error=-5;FreeResource(subpicture,RT_NONE);
    assert(via->native_vt_failed && xddx_current->fault && via->xvmc.sPrivs[pi]==sub &&
        sub->memory_ref==sub_bo && (uc_replay_register_read(base+0x3c0)&0x10000));
    decoder_error=0;xddx_fault_clear(xddx_current);FreeResource(subpicture,RT_NONE);
    assert(via->xvmc.sPrivs[pi]==sub);
    assert(!module_quiesce(bound_engine));xddx_fault_clear(xddx_current);
    via->native_vt_failed=FALSE;xddx_current->engine_timeouts=0;
    /* Recreate the same child for the caller's original resource fixture. */
    FreeResource(subpicture,RT_NONE);assert(!(uc_replay_register_read(base+0x3c0)&0x10000));
    assert(!xddx_extension_dispatch(client,&picture,sizeof(picture),reply,sizeof(reply),&used));
    FreeResource(source,RT_NONE);
    memcpy(pixels+target_bo->offset,saved,sizeof(saved));xvmc_storage_model=false;
    assert(active_claims()==claims_before && live==memory_before);
    puts("XvMC whole upstream palette/blend/status: normal PCI/Pro AGP, IA44/AI44 register words, deferred association, complete YV12/NV12 plane pixels, typed common-parent guard, name reuse, OOM and retained submission failure PASS");
}
static ViaXvMCContextPriv *xvmc_context_record(ScrnInfoPtr scrn, XID context)
{
    VIAPtr via = VIAPTR(scrn);
    for (unsigned i = 0; i < VIA_XVMC_MAX_CONTEXTS; i++)
        if (via->xvmc.contexts[i] == context) return via->xvmc.cPrivs[i];
    return NULL;
}
static void xvmc_matrices(ScrnInfoPtr scrn, ClientPtr client, ClientPtr foreign,
                         XID context, XID surface, XID subpicture,
                         const XvMCMpegControl *control, const struct via_native_xvmc_slice *slice)
{
    ViaXvMCContextPriv *record = xvmc_context_record(scrn, context);
    assert(record);
    struct chrome_xvmc_matrices defaults = record->native_matrices;
    assert(defaults.intra_quantiser_matrix[0] == 8 && defaults.intra_quantiser_matrix[63] == 83);
    for (unsigned i = 0; i < 64; i++) assert(defaults.non_intra_quantiser_matrix[i] == 16);
    unsigned commands = decoder_commands, held_claims = active_claims(), memory = live;
    XvMCQMatrix matrix = {.load_non_intra_quantiser_matrix = 1};
    for (unsigned i = 0; i < 64; i++) matrix.non_intra_quantiser_matrix[i] = (uint8_t)(0x81 + 7*i);
    assert(viaNativeXvMCLoadQMatrix(scrn, foreign, context, &matrix) < 0);
    assert(viaNativeXvMCLoadQMatrix(scrn, client, surface, &matrix) < 0);
    assert(viaNativeXvMCLoadQMatrix(scrn, client, subpicture, &matrix) < 0);
    assert(viaNativeXvMCLoadQMatrix(scrn, client, context + 500, &matrix) < 0);
    assert(viaNativeXvMCLoadQMatrix(NULL, client, context, &matrix) == -22);
    assert(viaNativeXvMCLoadQMatrix(scrn, client, context, NULL) == -22);
    stale = true; assert(viaNativeXvMCLoadQMatrix(scrn, client, context, &matrix) < 0); stale = false;
    assert(!memcmp(&record->native_matrices, &defaults, sizeof(defaults)) && decoder_commands == commands);
    /* Reject after staging, rather than only before the helper was called. */
    xvmc_authority_checks = 0; xvmc_authority_refuse_at = 2;
    assert(viaNativeXvMCLoadQMatrix(scrn, client, context, &matrix) < 0);
    xvmc_authority_refuse_at = 0;
    assert(xvmc_authority_checks == 2 && decoder_commands == commands &&
           !memcmp(&record->native_matrices, &defaults, sizeof(defaults)));
    assert(!viaNativeXvMCLoadQMatrix(scrn, client, context, &matrix));
    assert(!memcmp(record->native_matrices.non_intra_quantiser_matrix, matrix.non_intra_quantiser_matrix, 64));
    assert(!memcmp(record->native_matrices.intra_quantiser_matrix, defaults.intra_quantiser_matrix, 64));
    assert(decoder_commands == commands); /* Matrix loading itself is CPU state only. */
    assert(!viaNativeXvMCDecode(scrn, client, surface, 0, 0, control, NULL, slice, 1));
    assert(!module_quiesce(bound_engine));
    uint32_t last = 0;
    for (unsigned i = 0; i < 4; i++) last |= (uint32_t)matrix.non_intra_quantiser_matrix[60+i] << (8*i);
    assert(uc_replay_register_read(0xc60) == last);
    struct chrome_xvmc_matrices retained = record->native_matrices;
    XvMCQMatrix rejected = {.load_non_intra_quantiser_matrix = 1};
    memset(rejected.non_intra_quantiser_matrix, 0x55, 64);
    xvmc_authority_checks = 0; xvmc_authority_refuse_at = 2;
    assert(viaNativeXvMCDecode(scrn, client, surface, 0, 0, control, &rejected, slice, 1) < 0);
    xvmc_authority_refuse_at = 0;
    assert(xvmc_authority_checks == 2 && !memcmp(&record->native_matrices, &retained, sizeof(retained)));
    assert(!module_quiesce(bound_engine) && uc_replay_register_read(0xc60) == 0x55555555u);
    /* The failed request changed no retained context state. Its next reset
     * must upload the old tables, even though the previous GPU batch ran. */
    assert(!viaNativeXvMCDecode(scrn, client, surface, 0, 0, control, NULL, slice, 1));
    assert(!module_quiesce(bound_engine) && uc_replay_register_read(0xc60) == last);
    /* A later inline selective load must retain the previously loaded table. */
    memset(&matrix, 0, sizeof(matrix)); matrix.load_intra_quantiser_matrix = 1;
    memset(matrix.intra_quantiser_matrix, 0xb7, 64);
    assert(!viaNativeXvMCDecode(scrn, client, surface, 0, 0, control, &matrix, slice, 1));
    assert(!module_quiesce(bound_engine) && uc_replay_register_read(0xc60) == last);
    assert(!memcmp(record->native_matrices.intra_quantiser_matrix, matrix.intra_quantiser_matrix, 64));
    for (unsigned slot = 0; slot < 2; slot++) {
        memset(&matrix, 0, sizeof(matrix));
        matrix.load_chroma_intra_quantiser_matrix = !slot;
        matrix.load_chroma_non_intra_quantiser_matrix = slot;
        memset(slot ? matrix.chroma_non_intra_quantiser_matrix : matrix.chroma_intra_quantiser_matrix,
               slot ? 0x9d : 0xe7, 64);
        assert(!viaNativeXvMCLoadQMatrix(scrn, client, context, &matrix));
    }
    assert(record->native_matrices.chroma_intra_quantiser_matrix[63] == 0xe7 &&
           record->native_matrices.chroma_non_intra_quantiser_matrix[63] == 0x9d);
    /* Another actual context has its own defaults, even after name reuse. */
    XID other = context + 110;
    unsigned char reply[1024]; unsigned used;
    xvmcCreateContextReq create = {.reqType = CheckExtension(XvMCName)->base, .length = sizeof(create)/4,
        .xvmcReqType = xvmc_CreateContext, .context_id = other, .port = xddx_xvmc_port(scrn->pScreen, 0, 0),
        .surface_type_id = FOURCC_YV12, .width = 64, .height = 64};
    xvmcCreateSurfaceReq child = {.reqType = create.reqType, .length = sizeof(child)/4,
        .xvmcReqType = xvmc_CreateSurface, .context_id = other, .surface_id = other + 1};
    for (unsigned cycle = 0; cycle < 2; cycle++) {
        assert(!xddx_extension_dispatch(client, &create, sizeof(create), reply, sizeof(reply), &used));
        ViaXvMCContextPriv *second = xvmc_context_record(scrn, other); assert(second);
        assert(second->native_matrices.non_intra_quantiser_matrix[63] == 16 &&
               second->native_matrices.intra_quantiser_matrix[0] == 8);
        assert(!xddx_extension_dispatch(client, &child, sizeof(child), reply, sizeof(reply), &used));
        if (cycle) {
            memset(&matrix, 0, sizeof(matrix)); matrix.load_non_intra_quantiser_matrix = 1;
            memset(matrix.non_intra_quantiser_matrix, 0xc3, 64);
            assert(!viaNativeXvMCLoadQMatrix(scrn, client, other, &matrix));
            FreeResource(other, RT_NONE);
            /* A child still retains its actual parent, while the deleted
             * parent name cannot authorize another matrix update. */
            assert(viaNativeXvMCLoadQMatrix(scrn, client, other, &matrix) < 0);
        }
        assert(!viaNativeXvMCDecode(scrn, client, other + 1, 0, 0, control, NULL, slice, 1));
        assert(!module_quiesce(bound_engine) && uc_replay_register_read(0xc60) == (cycle ? 0xc3c3c3c3u : 0x10101010u));
        assert(!viaNativeXvMCDecode(scrn, client, surface, 0, 0, control, NULL, slice, 1));
        /* Original chroma load flags emit their tables once. The next
         * decoder-context switch invalidates only the two luma flags. */
        assert(!module_quiesce(bound_engine) &&
               uc_replay_register_read(0xc60) == (cycle ? last : 0x9d9d9d9du));
        FreeResource(other + 1, RT_NONE);
        if (!cycle) FreeResource(other, RT_NONE);
    }
    assert(active_claims() == held_claims && live == memory && !xddx_current->fault);
    puts("XvMC persistent context matrices: whole defaults/load, selective inline/deferred updates, actual normal/Pro module words, context switches, held parent and name reuse PASS");
}
static void xvmc_decode(ScrnInfoPtr scrn,ClientPtr client,ClientPtr foreign,XID context,XID surface,XID subpicture)
{
    VIAPtr via=VIAPTR(scrn); unsigned held=active_claims(),memory=live;
    XID refs[2]={surface+10,surface+11};
    xvmcCreateSurfaceReq create={.reqType=CheckExtension(XvMCName)->base,.length=sizeof(create)/4,
        .xvmcReqType=xvmc_CreateSurface,.context_id=context};
    unsigned char reply[256];unsigned used;
    for(unsigned i=0;i<2;i++) {
        create.surface_id=refs[i];assert(!xddx_extension_dispatch(client,&create,sizeof(create),reply,sizeof(reply),&used));
    }
    unsigned all_claims=active_claims(),all_memory=live;
    XvMCMpegControl control={.picture_structure=XVMC_FRAME_PICTURE,.picture_coding_type=XVMC_B_PICTURE,
        .mpeg_coding=XVMC_MPEG_2,.flags=XVMC_PROGRESSIVE_SEQUENCE};
    unsigned char bytes[8]={0,0x21,0x43,0x65,0x87,0x10,0x32,0x54};
    struct via_native_xvmc_slice slice={bytes+1,7,true,0x17};
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    decoder_commands=0;
    assert(viaNativeXvMCDecode(scrn,foreign,surface,refs[0],refs[1],&control,NULL,&slice,1)<0);
    assert(viaNativeXvMCDecode(scrn,client,surface,subpicture,refs[1],&control,NULL,&slice,1)<0);
    assert(viaNativeXvMCDecode(scrn,client,surface,0,refs[1],&control,NULL,&slice,1)==-22);
    assert(viaNativeXvMCDecode(scrn,client,surface,surface,refs[1],&control,NULL,&slice,1)==-22);
    assert(viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],NULL,NULL,&slice,1)==-22);
    assert(viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&control,NULL,&slice,0)==-22);
    XvMCMpegControl bad=control;bad.picture_structure=0;
    assert(viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&bad,NULL,&slice,1)==-22);
    /* An even but incomplete progressive macroblock row is not backing
     * for the encoder's rounded coded height. Allocator padding cannot
     * prevent Y from overwriting the original V/U plane layout. */
    xvmcCreateContextReq short_context={.reqType=create.reqType,.length=sizeof(short_context)/4,
        .xvmcReqType=xvmc_CreateContext,.context_id=surface+20,.port=xddx_xvmc_port(scrn->pScreen,0,0),
        .surface_type_id=FOURCC_YV12,.width=64,.height=48};
    assert(!xddx_extension_dispatch(client,&short_context,sizeof(short_context),reply,sizeof(reply),&used));
    xvmcCreateSurfaceReq short_surface=create;
    short_surface.context_id=short_context.context_id;short_surface.surface_id=surface+21;
    assert(!xddx_extension_dispatch(client,&short_surface,sizeof(short_surface),reply,sizeof(reply),&used));
    unsigned before_short=decoder_commands;
    XvMCMpegControl short_control=control;short_control.picture_coding_type=XVMC_I_PICTURE;
    assert(viaNativeXvMCDecode(scrn,client,short_surface.surface_id,0,0,&short_control,NULL,&slice,1)==-22);
    assert(decoder_commands==before_short && !xddx_current->fault);
    short_control.flags=0; /* three nonprogressive rows fit the same layout */
    assert(!viaNativeXvMCDecode(scrn,client,short_surface.surface_id,0,0,&short_control,NULL,&slice,1));
    FreeResource(short_surface.surface_id,RT_NONE);FreeResource(short_context.context_id,RT_NONE);
    assert(active_claims()==all_claims && live==all_memory);
    decoder_commands=0;
    stale=true;assert(viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&control,NULL,&slice,1)<0);
    stale=false;assert(!decoder_commands && !xddx_current->fault);
    /* Complete original frontend -> complete packers -> shared libdrm ->
     * existing master -> complete Linux module. No decoded pixels are modeled. */
    struct via_native_xvmc_blend blend={.sub_width=64,.sub_height=64,.surface_width=64,.surface_height=64};
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,subpicture,&blend));
    unsigned target_index;ViaXvMCSurfacePriv *target_record=xvmc_record(scrn,surface,&target_index);
    assert(target_record->native_subpicture==subpicture);
    assert(!viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&control,NULL,&slice,1));
    assert(!target_record->native_subpicture);
    assert(!module_quiesce(bound_engine));
    assert(decoder_commands && uc_replay_register_read(0xc9c)==20 && !uc_replay_register_read(0xca0));
    for(unsigned i=0;i<3;i++) {
        XID id=i?refs[i-1]:surface;struct buffer_object *bo=NULL;
        for(unsigned j=0;j<VIA_XVMC_MAX_SURFACES;j++)if(via->xvmc.surfaces[j]==id)bo=via->xvmc.sPrivs[j]->memory_ref;
        bool pro=via->ChipId==0x3118;
        assert(bo && uc_replay_register_read((pro?0xc28:0xc20)+i*(pro?8:12))==bo->offset/8);
        if(!pro)assert(uc_replay_register_read(0xc24+i*12)==(bo->offset+4096+1024)/8);
        assert(uc_replay_register_read((pro?0xc2c:0xc28)+i*(pro?8:12))==(bo->offset+4096)/8);
    }
    assert(active_claims()==all_claims && live==all_memory && !via->native_vt_failed);
    slice.separate_code=false;
    control.picture_coding_type=XVMC_I_PICTURE;
    assert(!viaNativeXvMCDecode(scrn,client,surface,0,0,&control,NULL,&slice,1));
    assert(!module_quiesce(bound_engine));
    assert(uc_replay_register_read(0xc9c)==16);
    unsigned dormant=via->ChipId==0x3118?0xc30:0xc2c;
    unsigned target_base=via->ChipId==0x3118?0xc28:0xc20;
    assert(uc_replay_register_read(dormant)==uc_replay_register_read(target_base));
    xvmc_matrices(scrn,client,foreign,context,surface,subpicture,&control,&slice);
    ViaXvMCContextPriv *context_record = xvmc_context_record(scrn, context);
    struct chrome_xvmc_matrices retained_matrices = context_record->native_matrices;
    uint8_t before_vt[32],after_vt[32];
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,6080,before_vt,sizeof(before_vt),FALSE));
    retained_vt_leave();
    assert(!scrn->vtSema && !uc_via_ring_ready(bound_engine->drm) && via->driOffScreenSave);
    unsigned away_commands=decoder_commands;
    assert(viaNativeXvMCDecode(scrn,client,surface,0,0,&control,NULL,&slice,1)<0 && decoder_commands==away_commands);
    retained_vt_enter();
    assert(uc_via_ring_ready(bound_engine->drm) && !via->driOffScreenSave);
    assert(!viaNativeXvMCCopy(scrn,client,surface,FALSE,6080,after_vt,sizeof(after_vt),FALSE));
    assert(!memcmp(before_vt,after_vt,sizeof(before_vt)));
    assert(!viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&control,NULL,&slice,1));
    assert(!memcmp(context_record->native_matrices.intra_quantiser_matrix,
                   retained_matrices.intra_quantiser_matrix,64));
    assert(active_claims()==all_claims && live==all_memory);
    /* Allocation refusal happens before decoder reset/submission. */
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services failing=*services;failing.alloc=xvmc_allocate;
    xvmc_services=services;xvmc_allocations=0;xvmc_cut=1;xddx_current->sv=&failing;
    unsigned commands=decoder_commands;
    XvMCQMatrix failed_matrix = {.load_non_intra_quantiser_matrix = 1};
    memset(failed_matrix.non_intra_quantiser_matrix,0x33,64);
    retained_matrices = context_record->native_matrices;
    assert(viaNativeXvMCDecode(scrn,client,surface,0,0,&control,&failed_matrix,&slice,1)==-12);
    assert(!memcmp(&context_record->native_matrices,&retained_matrices,sizeof(retained_matrices)));
    xddx_current->sv=services;
    assert(decoder_commands==commands && !xddx_current->fault && live==all_memory);
    for(unsigned failure=0;failure<3;failure++) {
        /* Module refusal, bounded EAGAIN on a frozen clock, and decoder
         * status failure retain every typed BO and quarantine the generation. */
        decoder_error=failure==0?-5:failure==1?-11:0;
        xvmc_mpeg_status=failure==2?0x274:0x204;
        struct xddx_services frozen=*services;
        if(failure==1) {frozen.now_us=storage_frozen_now;xddx_current->sv=&frozen;}
        assert(viaNativeXvMCDecode(scrn,client,surface,refs[0],refs[1],&control,&failed_matrix,&slice,1)<0);
        assert(!memcmp(&context_record->native_matrices,&retained_matrices,sizeof(retained_matrices)));
        xddx_current->sv=services;
        assert(via->native_vt_failed && xddx_current->fault && active_claims()==all_claims && live==all_memory);
        decoder_error=0;xvmc_mpeg_status=0x204;
        xddx_fault_clear(xddx_current);commands=decoder_commands;
        assert(viaNativeXvMCDecode(scrn,client,surface,0,0,&control,NULL,&slice,1)<0 && decoder_commands==commands);
        /* Fixture disposal only after independent module stop; this does
         * not supply production hang recovery. */
        assert(!module_quiesce(bound_engine));via->native_vt_failed=FALSE;
        via->accel_quarantined=FALSE;xddx_fault_clear(xddx_current);
        xddx_current->engine_timeouts=0;
    }
    for(unsigned i=0;i<2;i++)FreeResource(refs[i],RT_NONE);
    assert(!xddx_current->fault && active_claims()==held && live==memory);
    xvmc_storage_model=false;
    puts("XvMC native MPEG frame: original begin/slice/flush/sync through actual master/module, three owned references, exact addresses, allocation/refusal/frozen-clock retention PASS (packet/status evidence, no decoded pixels)");
}
static void xvmc_presentation(ScrnInfoPtr scrn,ClientPtr client,ClientPtr foreign,
                               XID parent,XID surface,XID subpicture,unsigned port)
{
    VIAPtr via=VIAPTR(scrn);unsigned si,pi;
    ViaXvMCSurfacePriv *record=xvmc_record(scrn,surface,&si),*sub=xvmc_record(scrn,subpicture,&pi);
    struct buffer_object *bo=record->memory_ref;
    ViaXvMCSAreaPriv *sarea=DRIGetSAREAPrivate(scrn->pScreen);
    unsigned claims_before=active_claims(),memory_before=live;
    /* Literal idle + completed-flip status. No MPEG pixels are modeled. */
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=9;
    struct via_native_xvmc_attribute attributes[6],sentinels[6];
    memset(attributes,0xa5,sizeof(attributes));memcpy(sentinels,attributes,sizeof(attributes));unsigned count=0x1234;
    assert(viaNativeXvMCAttributes(scrn,foreign,parent,attributes,6,&count)<0 && count==0x1234 &&
        !memcmp(attributes,sentinels,sizeof(attributes)));
    assert(viaNativeXvMCAttributes(scrn,client,surface,attributes,6,&count)<0 && count==0x1234);
    assert(viaNativeXvMCAttributes(scrn,client,parent,attributes,5,&count)==-22);
    assert(!viaNativeXvMCAttributes(scrn,client,parent,attributes,6,&count) && count==6);
    assert(!strcmp(attributes[0].name,"XV_COLORKEY") && attributes[0].atom &&
        attributes[0].flags==(XvGettable|XvSettable) && attributes[0].minimum==0 && attributes[0].maximum==0xffffff);
    XF86VideoAdaptorPtr adaptor=via->xv_adaptors[0];
    XF86AttributePtr originals=adaptor->pAttributes;int original_count=adaptor->nAttributes;
    XF86AttributeRec duplicates[2]={originals[0],originals[0]};duplicates[1].max_value=7;
    adaptor->pAttributes=duplicates;adaptor->nAttributes=2;
    assert(!viaNativeXvMCAttributes(scrn,client,parent,attributes,6,&count) && attributes[0].maximum==0xffffff);
    assert(!attributes[1].flags && !attributes[1].minimum && !attributes[1].maximum && !attributes[1].name[0]);
    adaptor->pAttributes=originals;adaptor->nAttributes=original_count;
    int original=0,value=0;
    assert(!viaNativeXvMCGetAttribute(scrn,client,parent,attributes[0].atom,&original));
    assert(!viaNativeXvMCSetAttribute(scrn,client,parent,attributes[0].atom,0x123456));
    assert(!viaNativeXvMCGetAttribute(scrn,client,parent,attributes[0].atom,&value) && value==0x123456);
    ViaXvMCContextPriv *persistent=xvmc_context_record(scrn,parent);
    ViaXvMCContextPriv saved_context=*persistent;
    for(unsigned failure=0;failure<2;failure++) {
        xvmc_authority_checks=0;
        xvmc_authority_refuse_at=failure?0:2;xvmc_authority_away_at=failure?2:0;
        assert(viaNativeXvMCSetAttribute(scrn,client,parent,attributes[0].atom,0x234567)<0);
        xvmc_authority_refuse_at=xvmc_authority_away_at=0;scrn->vtSema=TRUE;
        assert(xvmc_authority_checks==2 && !memcmp(persistent,&saved_context,sizeof(saved_context)));
    }
    value=0x1234;xvmc_authority_checks=0;xvmc_authority_refuse_at=2;
    assert(viaNativeXvMCGetAttribute(scrn,client,parent,attributes[0].atom,&value)<0 && value==0x1234);
    xvmc_authority_refuse_at=0;
    assert(viaNativeXvMCSetAttribute(scrn,client,parent,attributes[0].atom,-1)==-22);
    assert(viaNativeXvMCSetAttribute(scrn,client,parent,attributes[0].atom,0x1000000)==-22);
    assert(viaNativeXvMCSetAttribute(scrn,foreign,parent,attributes[0].atom,0)<0);
    value=0x1234;assert(viaNativeXvMCGetAttribute(scrn,client,parent,0x7fffffff,&value)==-22 && value==0x1234);
    assert(viaNativeXvMCSetAttribute(scrn,client,parent,0x7fffffff,0)==-22);
    const struct xddx_services *services=xddx_current->sv;
    struct xddx_services failing=*services;failing.alloc=xvmc_allocate;
    xvmc_services=services;xvmc_allocations=0;xvmc_cut=1;xddx_current->sv=&failing;
    count=0x1234;memcpy(attributes,sentinels,sizeof(attributes));
    assert(viaNativeXvMCAttributes(scrn,client,parent,attributes,6,&count)==-12 && count==0x1234 &&
        !memcmp(attributes,sentinels,sizeof(attributes)));
    xvmc_cut=0;xvmc_allocations=0;
    assert(!viaNativeXvMCAttributes(scrn,client,parent,attributes,6,&count));
    unsigned attribute_allocations=xvmc_allocations;
    unsigned attribute_commands=decoder_commands;
    assert(attribute_allocations==8 && live==memory_before);
    for(unsigned cut=1;cut<=attribute_allocations;cut++) {
        xvmc_allocations=0;xvmc_cut=cut;count=0x1234;memcpy(attributes,sentinels,sizeof(attributes));
        assert(viaNativeXvMCAttributes(scrn,client,parent,attributes,6,&count)==-12 && count==0x1234 &&
            !memcmp(attributes,sentinels,sizeof(attributes)) && live==memory_before &&
            decoder_commands==attribute_commands && !via->native_vt_failed);
    }
    xddx_current->sv=services;xvmc_cut=0;
    assert(!viaNativeXvMCSetAttribute(scrn,client,parent,MakeAtom("XV_COLORKEY",11,FALSE),original));
    PixmapPtr root=scrn->pScreen->GetScreenPixmap(scrn->pScreen);
    BoxRec box={8,12,72,76};RegionRec clip;REGION_INIT(scrn->pScreen,&clip,&box,1);
    struct via_native_xvmc_present r={.src_width=64,.src_height=64,.dst_x=8,.dst_y=12,
        .dst_width=64,.dst_height=64,.flags=XVMC_FRAME_PICTURE};
    unsigned commands=decoder_commands;
    assert(viaNativeXvMCPresent(scrn,foreign,surface,0,root,&clip,&r)<0);
    assert(viaNativeXvMCPresent(scrn,client,subpicture,0,root,&clip,&r)<0);
    assert(viaNativeXvMCPresent(scrn,client,surface,subpicture,root,&clip,&r)==-22);
    struct via_native_xvmc_present bad=r;bad.src_x=1;
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&bad)==-22);
    bad=r;bad.flags=0;assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&bad)==-22);
    BoxRec outside={-1,0,64,64};RegionRec invalid;REGION_INIT(scrn->pScreen,&invalid,&outside,1);
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&invalid,&r)==-22);REGION_UNINIT(scrn->pScreen,&invalid);
    stale=true;assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r)<0);stale=false;
    assert(decoder_commands==commands);
    /* Actual overlay packets may finish before the final authority answer.
     * Keep all last-display/region/attribute CPU state on refusal; retrying
     * the original complete path must then publish the new metadata. */
    saved_context=*persistent;
    xvmc_authority_checks=0;xvmc_authority_refuse_at=2;
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r)<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==2 && decoder_commands>commands &&
        !memcmp(persistent,&saved_context,sizeof(saved_context)) && !via->native_vt_failed);
    for(unsigned flags=1;flags<=3;flags++) {
        r.flags=flags;
        assert(!viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r));
        assert(sarea->XvMCDisplaying[port]==(si|0x80000000u));
        uint32_t bank=via->ChipId==0x3118?0x1000:0;
        assert((uc_replay_register_read(bank+0x3d4)&0x03fffff0)==bo->offset);
        assert((uc_replay_register_read(bank+0x3d8)&0x03fffff0)==bo->offset+(via->ChipId==0x3118?4096:5120));
        if(!bank)assert(uc_replay_register_read(0x3dc)==bo->offset+4096);
    }
    assert(decoder_commands>commands);
    Atom key=MakeAtom("XV_COLORKEY",11,FALSE);
    assert(!viaNativeXvMCSetAttribute(scrn,client,parent,key,0x654321));
    value=0;assert(!viaNativeXvMCGetAttribute(scrn,client,parent,key,&value) && value==0x654321);
    /* The original attribute retry result is normal overlay contention.
     * Keep values deferred until this same context displays again. */
    XID other=surface+30;
    xvmcCreateContextReq create_context={.reqType=CheckExtension(XvMCName)->base,.length=sizeof(create_context)/4,
        .xvmcReqType=xvmc_CreateContext,.context_id=other,.port=xddx_xvmc_port(scrn->pScreen,0,0),
        .surface_type_id=FOURCC_YV12,.width=64,.height=64};
    uint8_t reply[512];unsigned used=0;
    assert(!xddx_extension_dispatch(client,&create_context,sizeof(create_context),reply,sizeof(reply),&used));
    xvmcCreateSurfaceReq create_surface={.reqType=create_context.reqType,.length=sizeof(create_surface)/4,
        .xvmcReqType=xvmc_CreateSurface,.context_id=other,.surface_id=other+1};
    assert(!xddx_extension_dispatch(client,&create_surface,sizeof(create_surface),reply,sizeof(reply),&used));
    assert(!viaNativeXvMCPresent(scrn,client,other+1,0,root,&clip,&r));commands=decoder_commands;
    assert(!viaNativeXvMCSetAttribute(scrn,client,parent,key,0x345678) && decoder_commands==commands && !via->native_vt_failed);
    assert(!viaNativeXvMCGetAttribute(scrn,client,parent,key,&value) && value==0x345678);
    /* Retire the actual displayed child, through its original CAS/hide/BO
     * destructor and the shared pre-unlink guard, before reusing the port. */
    FreeResource(other+1,RT_NONE);
    assert(!sarea->XvMCDisplaying[port] && via->xvmc.nSurfaces==2 && !xddx_current->fault &&
        !(via->VideoStatus&VIDEO_SWOV_ON));
    assert(!viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r) && !via->native_vt_failed);
    FreeResource(other,RT_NONE);
    RegionRec empty;REGION_NULL(scrn->pScreen,&empty);
    assert(!viaNativeXvMCPresent(scrn,client,surface,0,root,&empty,&r) && !sarea->XvMCDisplaying[port] &&
        record->memory_ref==bo && !via->native_vt_failed);
    REGION_UNINIT(scrn->pScreen,&empty);
    assert(!viaNativeXvMCHide(scrn,client,surface,0) && !sarea->XvMCDisplaying[port]);
    struct via_native_xvmc_blend blend={.sub_width=64,.sub_height=64,.surface_width=64,.surface_height=64};
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,subpicture,&blend));
    assert(!viaNativeXvMCPresent(scrn,client,surface,subpicture,root,&clip,&r));
    assert(sarea->XvMCSubPicOn[port]==(pi|0x80000000u));
    saved_context=*persistent;
    struct via_native_xvmc_present moved=r;moved.dst_x++;
    commands=decoder_commands;xvmc_authority_checks=0;xvmc_authority_refuse_at=3;
    assert(viaNativeXvMCPresent(scrn,client,surface,subpicture,root,&clip,&moved)<0);
    xvmc_authority_refuse_at=0;
    assert(xvmc_authority_checks==3 && decoder_commands>commands &&
        !memcmp(persistent,&saved_context,sizeof(saved_context)) && !via->native_vt_failed);
    assert(!viaNativeXvMCPresent(scrn,client,surface,subpicture,root,&clip,&r));
    assert(viaNativeXvMCHide(scrn,foreign,surface,subpicture)<0);
    assert(!viaNativeXvMCHide(scrn,client,surface,subpicture) && !sarea->XvMCDisplaying[port] &&
        !(sarea->XvMCSubPicOn[port]&0x80000000u));
    assert(!viaNativeXvMCSetAttribute(scrn,client,parent,key,original));
    assert(!viaNativeXvMCBlend(scrn,client,0,surface,0,&blend));
    assert(!xddx_xv_stop(scrn->pScreen,0,0));
    commands=decoder_commands;
    xvmc_allocations=0;xvmc_cut=1;xddx_current->sv=&failing;
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r)==-12 && decoder_commands==commands);
    xddx_current->sv=services;xvmc_cut=0;
    decoder_error=-13;
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r)<0 && via->native_vt_failed &&
        record->memory_ref==bo && via->xvmc.sPrivs[pi]==sub && active_claims()==claims_before);
    decoder_error=0;xddx_current->fault=NULL;
    assert(viaNativeXvMCPresent(scrn,client,surface,0,root,&clip,&r)<0);
    assert(viaNativeXvMCHide(scrn,client,surface,0)<0);
    /* Fixture-only independent stop, not production hang recovery. */
    assert(!module_quiesce(bound_engine));via->native_vt_failed=FALSE;via->xv_surface_quarantined=FALSE;
    via->accel_quarantined=FALSE;xddx_current->fault=NULL;
    REGION_UNINIT(scrn->pScreen,&clip);
    assert(active_claims()==claims_before && live==memory_before && record->memory_ref==bo &&
        via->xvmc.sPrivs[pi]==sub && !via->native_vt_failed);
    xvmc_storage_model=false;
    puts("XvMC whole upstream PutSurface/hide/attributes: actual XVideo overlay, normal/Pro field flips, owned surfaces/subpictures, SAREA, persistent attributes, identity/bounds/stale/OOM refusals PASS (register-model evidence; physical MPEG/overlay pixels unqualified)");
}
#include "openchrome_application_test.h"
static void xvmc_resources(ScrnInfoPtr scrn,bool timeout)
{
    VIAPtr via=VIAPTR(scrn);ScreenPtr screen=scrn->pScreen;
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    assert(!xddx_dri1_lent_resume(xddx_current));
    xvmc_port_wrappers(scrn);
    assert(!xddx_xvmc_bind(screen,bound_engine->generation,xvmc_authority,bound_engine));
    ViaInitXVMC(screen);assert(via->XvMCEnabled);
    ClientRec client={.index=1},foreign={.index=2};
    assert(InitClientResources(&client) && InitClientResources(&foreign));
    XID context=((XID)1<<CLIENTOFFSET)|1,surface=context+1,subpicture=context+2;
    unsigned char reply[1024];unsigned used=0;
    xvmcCreateContextReq c={.reqType=CheckExtension(XvMCName)->base,.length=sizeof(c)/4,
        .xvmcReqType=xvmc_CreateContext,.context_id=context,.port=xddx_xvmc_port(screen,0,0),
        .surface_type_id=FOURCC_YV12,.width=64,.height=64};
    assert(c.port && !xddx_extension_dispatch(&client,&c,sizeof(c),reply,sizeof(reply),&used));
    assert(used==32+sizeof(ViaXvMCCreateContextRec) && via->xvmc.nContexts==1);
    ViaXvMCCreateContextRec info;memcpy(&info,reply+32,sizeof(info));
    assert(info.fbSize==(8u<<20) && info.sAreaSize==8192 && info.ctxNo<VIA_XVMC_MAX_CONTEXTS);
    drmAddress address=NULL;
    assert(drmMap(via->drmmode.fd,info.mmioOffset,info.mmioSize,&address)<0 && address==(void *)-1);
    assert(drmMap(via->drmmode.fd,info.fbOffset,info.fbSize,&address)<0 && address==(void *)-1);
    xvmcCreateSurfaceReq s={.reqType=c.reqType,.length=sizeof(s)/4,
        .xvmcReqType=xvmc_CreateSurface,.context_id=context,.surface_id=surface};
    assert(xddx_extension_dispatch(&foreign,&s,sizeof(s),reply,sizeof(reply),&used)==BadAccess);
    unsigned claims_before=active_claims();
    fail_claim=claim_calls+1;
    assert(xddx_extension_dispatch(&client,&s,sizeof(s),reply,sizeof(reply),&used)==BadAlloc);
    fail_claim=0;assert(!via->xvmc.nSurfaces && active_claims()==claims_before);
    unsigned char *backing=via->FBBase;via->FBBase=NULL;
    assert(xddx_extension_dispatch(&client,&s,sizeof(s),reply,sizeof(reply),&used)==BadAlloc);
    via->FBBase=backing;assert(!via->xvmc.nSurfaces && active_claims()==claims_before);
    assert(!xddx_extension_dispatch(&client,&s,sizeof(s),reply,sizeof(reply),&used));
    assert(via->xvmc.nSurfaces==1 && used==44);
    uint32_t data[3];memcpy(data,reply+32,sizeof(data));
    unsigned surface_index=data[0];
    assert(data[1]==1 && data[2]+64*64*3/2<8u<<20);
    for(unsigned i=0;i<64*64;i++)assert(!pixels[data[2]+i]);
    for(unsigned i=0;i<64*64/2;i++)assert(pixels[data[2]+64*64+i]==0x80);
    xvmcCreateSubpictureReq p={.reqType=c.reqType,.length=sizeof(p)/4,
        .xvmcReqType=xvmc_CreateSubpicture,.context_id=context,.subpicture_id=subpicture,
        .xvimage_id=FOURCC_IA44,.width=64,.height=64};
    assert(!xddx_extension_dispatch(&client,&p,sizeof(p),reply,sizeof(reply),&used));
    assert(via->xvmc.nSurfaces==2 && xddx_xvmc_busy(screen));
    xvmc_storage(scrn,&client,&foreign,surface,subpicture,surface_index);
    xvmc_composite(scrn,&client,&foreign,surface,subpicture);
    xvmc_palette_blend(scrn,&client,&foreign,context,surface,subpicture,info.xvmc_port);
    xvmc_decode(scrn,&client,&foreign,context,surface,subpicture);
    xvmc_presentation(scrn,&client,&foreign,context,surface,subpicture,info.xvmc_port);
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    memcpy(data,reply+32,8);
    drm_via_sarea_t *sarea=DRIGetSAREAPrivate(screen);
    sarea->XvMCSubPicOn[info.xvmc_port]=data[0]|VIA_XVMC_VALID;
    assert(!screen->CloseScreen(0,screen)); /* live protocol resources retain the DDX */
    if(timeout) {
        unsigned index=data[0],held=active_claims();
        ViaXvMCSurfacePriv *private=via->xvmc.sPrivs[index];
        struct buffer_object *bo=private->memory_ref;
        xvmc_compose_busy=true;
        xvmcDestroySubpictureReq d={.reqType=c.reqType,.length=sizeof(d)/4,
            .xvmcReqType=xvmc_DestroySubpicture,.subpicture_id=subpicture};
        assert(xddx_extension_dispatch(&client,&d,sizeof(d),reply,sizeof(reply),&used)==BadAccess);
        assert(xddx_current->fault && via->native_vt_failed && via->xvmc.sPrivs[index]==private &&
            private->memory_ref==bo && active_claims()==held);
        xddx_fault_clear(xddx_current);
        assert(!viaNativeScreenReady(scrn) && via->native_vt_failed && active_claims()==held);
        FreeClientResources(&client);
        assert(xddx_client_closing(&client) && !InitClientResources(&client) &&
            xddx_xvmc_busy(screen) && via->xvmc.nContexts==1 && via->xvmc.nSurfaces==2);
        ClientRec replacement={.index=client.index};
        assert(!InitClientResources(&replacement));
        /* Explicit fixture disposal follows an independent actual module
         * stop. There is no production recovery or client retry claim. */
        xvmc_compose_busy=false;assert(!module_quiesce(bound_engine));
        xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;
        xddx_current->engine_timeouts=0;
        /* The retained DIX children now retry the original callbacks. No
         * manual private-record free substitutes for client cleanup. */
        FreeClientResources(&client);
        assert(!xddx_client_closing(&client) && !xddx_client_active(&client) &&
            !xddx_current->fault && !via->xvmc.nContexts && !via->xvmc.nSurfaces);
    }
    FreeClientResources(&client);FreeClientResources(&foreign);
    assert(!via->xvmc.nContexts && !via->xvmc.nSurfaces && !xddx_xvmc_busy(screen));
    application_native(scrn);
    puts("Actual VIA XvMC resource callbacks: context/surface/subpicture, multi-port wrappers, allocator/map refusal, foreign owner, raw hardware maps refused, child retention and client cleanup PASS");
    xvmc_storage_model=false;
    assert(!xddx_dri1_lent_pause(xddx_current));
}
int main(int argc,char **argv)
{
    unsigned bpp=argc>=2 && !strcmp(argv[1],"desktop16")?16:32;
    bool pro=argc>=3 && !strcmp(argv[2],"pm800");
    modeled_gpu_device=functions[3].device=pro?0x3118:0x3108;
    unsigned cpp=bpp/8;
    g_boot.display.vram_bytes=8u<<20;
    struct fb_device fb={.present=true,.phys=0xe0000000,.mapped=uc_replay_native_vram(),
        .size=640*480*cpp,.pitch=640*cpp,.width=640,.height=480,.bpp=bpp,
        .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
    if(bpp==16) {
        fb.red_pos=11;fb.red_size=5;fb.green_pos=5;fb.green_size=6;fb.blue_size=5;
    }
    fb.handle=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);
    fb.generation=claims[fb.handle].generation;assert(!registry_activate(fb.handle,fb.generation));
    struct uc_io io={NULL,io_read,io_write,indexed,now,drain,valid,indexed_write};
    struct uc_engine e={0};
    for(unsigned cycle=0;cycle<3;cycle++) {
        int error=uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20);
        if(error)fprintf(stderr,"canonical start error=%d reason=%s fault=%s\n",error,e.reason,
            xddx_current && xddx_current->fault?xddx_current->fault:"none");
        assert(!error && e.active && e.drm && binding);
        assert(!uc_ddx_probe(&e)); /* real activation saved-pixel probe through the AGP ring */
        ScrnInfoPtr scrn=xddx_current->current->scrn;VIAPtr via=VIAPTR(scrn);
        assert(via->directRenderingType==DRI_1 && via->native_dri_borrowed && via->drmmode.front_bo->native_front);
        assert(!via->drmmode.front_bo->offset && via->drmmode.front_bo->size==fb.size &&
            scrn->pScreen->GetScreenPixmap(scrn->pScreen)->devPrivate.ptr==pixels);
        xvmc_resources(scrn,cycle==2);
        /* These direct internal BO calls are a server request too. The
         * application path returns the DRI lock, rather than leaving a
         * residual nested lock for this fixture to borrow accidentally. */
        assert(!xddx_dri1_lent_resume(xddx_current));
        assert(!drm_bo_alloc(scrn,UINT32_MAX,4096,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc(scrn,UINT32_MAX-4095,4096,TTM_PL_FLAG_VRAM));
        if(!cycle)for(unsigned cut=0;cut<2;cut++) {
            unsigned held=active_claims();
            struct buffer_object *bo=drm_bo_alloc(scrn,8192,4096,TTM_PL_FLAG_VRAM);
            assert(bo && bo->native_claimed && active_claims()==held+1);
            refuse_allocator_free=!cut;refuse_bo_release=cut;
            drm_bo_free(scrn,bo);
            assert(xddx_current->fault && via->native_vt_failed && bo->native_claimed &&
                bo->native_allocator_released==!!cut && active_claims()==held+1);
            unsigned frees=allocator_frees;
            /* Fixture disposal after an independent actual engine stop.
             * Clearing quarantine here is not a production recovery path. */
            assert(!module_quiesce(&e));refuse_allocator_free=refuse_bo_release=false;
            xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;
            drm_bo_free(scrn,bo);
            assert(!xddx_current->fault && active_claims()==held && allocator_frees==frees+!cut);
        }
        assert(!xddx_dri1_lent_pause(xddx_current));
        uint32_t end=fb.size;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            claims[i].start>=fb.phys && claims[i].end<=fb.phys+(8u<<20) && end<claims[i].end-fb.phys)
            end=claims[i].end-fb.phys;
        end=(end+4095u)&~4095u;
        unsigned colour=(fb.pitch*fb.height+4095u)&~4095u;
        struct uc_mesa_config client={.chipset=modeled_gpu_device,.width=fb.width,.height=fb.height,
            .color_bits=bpp,.depth_bits=bpp==16?16:24,
            .heap_first=end,.heap_bytes=(8u<<20)-end,.color_pitch=fb.pitch,.depth_pitch=fb.pitch,
            .front=end+12288,.back=end+12288+colour+8192,.depth=end+12288+2*(colour+8192),
            .texture=end+12288+3*(colour+8192)};
        /* Use the production owner's remaining-heap plan, including its
         * final guard page, rather than a fixed texture allocation. */
        assert(client.texture+4096<(8u<<20));
        client.texture_bytes=((8u<<20)-client.texture-4096)&~4095u;
        assert(client.texture_bytes>=(256u<<10));
        int heap=registry_claim(RES_MMIO,fb.phys+end,fb.phys+(8u<<20),"unichrome-3d",false);
        assert(heap>=0 && !registry_activate(heap,claims[heap].generation));
        chrome_mesa_begin(e.drm,&client);chrome_mesa_draw();
#ifndef CHROME_WGL_CLIENT
        server_client_contention(&e);
        panic_home_client_lock(&e);
        chrome_mesa_unlock_retry();
        master_unlock_stale(&e);
#endif
        recover_refusal_depths(&e);
        recovery_live(&e,cycle==1);
        chrome_mesa_draw();
        unsigned retained=active_claims(),aliases=live_aliases;
        DRIInfoPtr info=via->pDRIInfo;
        assert(uc_via_master_ddx_retire(binding)==-EBUSY);
        assert(uc_ddx_stop(&e)==-EBUSY);
        assert(active_claims()==retained && live_aliases==aliases && via->pDRIInfo==info &&
            scrn->vtSema && uc_via_ring_ready(e.drm) && !xddx_current->fault);
        /* Ordinary VT transitions preserve a live Mesa client and its SAREA.
         * This is not a GPU-hang reset. */
        retained_vt_leave();
        assert(!scrn->vtSema && !uc_via_ring_ready(e.drm) && via->driOffScreenSave);
        retained_vt_enter();
        assert(uc_via_ring_ready(e.drm) && !via->driOffScreenSave);
        chrome_mesa_draw();
#ifndef CHROME_WGL_CLIENT
        /* A transient postcondition retains the live GL file and the server
         * lock. A canonical abandon attempt through production stop_adapter
         * closes common render admission, then the return survives/retries. */
        struct render3d_service service={.admission=true};
        struct uc3d_device consumer={.consumer=&service};e.render=&consumer;
        assert(!e.ops.session(&e,NULL));
        memset(uc_via_sarea(e.drm),0xa5,8192); /* userspace away alias */
        native_row_error=-EBUSY;e.resident_end=fb.height;
        /* fx-chromerec Part 10 (review r7 finding 2): a return that failed
         * after EnterVT completed reports -EALREADY (display_session.h); the
         * stop still classifies the original error (return_error). */
        assert(e.ops.session(&e,&fb)==-EALREADY && e.session_away);
        struct uc_via_stats paused;uc_via_stats_get(e.drm,&paused);
        assert(paused.clients_paused && !paused.parked && !paused.lost);
        assert(((XF86DRISAREAPtr)uc_via_sarea(e.drm))->lock.lock&_DRM_LOCK_HELD);
        assert(chrome_adapter_stop(&e)==-EBUSY && !service.admission && service.drm_paused && !e.quarantined);
        native_row_error=0;e.resident_end=0;
        assert(!e.ops.session(&e,&fb) && !e.session_away && service.admission && !service.drm_paused);
        chrome_mesa_draw();e.render=NULL;
        puts("r3 entered return: live Mesa paused through failed postconditions, stop_adapter closes admission, retry resumes same GL application PASS");
        /* A definitive refusal instead stops original DMA, loses clients,
         * and keeps them explicitly closeable without process exit. */
        chrome_mesa_prepare_loss();
        int park=e.ops.session(&e,NULL);
        if (park) fprintf(stderr,"r3 definitive park=%d reason=%s fault=%s away=%u claims=%u\n",park,e.reason,
            xddx_fault(xddx_current),e.session_away,active_claims());
        assert(!park);e.resident_end=~0u;
        assert(e.ops.session(&e,&fb)==-EALREADY && e.session_away);   /* entered: Part 10 */
        /* The display could not commit its frame, so it retries the abandon
         * without another return. A pinned page defeats the first idle proof
         * after the provider ABORT; the retry must resume the ordinary stop,
         * not abort the finished transaction again (-EINVAL, definitive). */
        uc_replay_park_obstruction(1);
        assert(chrome_adapter_stop(&e)==-EIO && !e.cpu_safe && !e.quarantined && e.session_away);
        uc_replay_park_obstruction(0);
        assert(chrome_adapter_stop(&e)==-EIO && e.cpu_safe && e.quarantined);
        uc_via_stats_get(e.drm,&paused);
        assert(paused.clients_paused && paused.lost && !paused.ring_up);
        chrome_mesa_lost_end();e.resident_end=0;
        assert(!chrome_adapter_stop(&e));
        puts("r3 canonical definitive abandon: original DMA cleanup once, idle-proof retry without a second ABORT, terminal client loss, explicit client close and owner stop PASS");
#else
        chrome_mesa_end();
        assert(!xddx_dri1_recover_lock(xddx_current) && !xddx_dri1_recover_unlock(xddx_current));
        assert(!uc_via_master_ddx_retire(binding) && !e.drm_stop(&e) && e.drm);
        /* EnterVT can commit before a later native postcondition refuses.
         * Its clients are already resumed, so this must use ordinary stop. */
        assert(!e.ops.session(&e,NULL) && e.session_away);
        e.resident_end=~0u;
        assert(e.ops.session(&e,&fb)==-EALREADY && e.session_away && !e.quarantined);   /* entered: Part 10 */
        struct uc_via_stats resumed;uc_via_stats_get(e.drm,&resumed);
        assert(resumed.clients_paused && !resumed.parked);
        e.resident_end=0;
        error=uc_ddx_stop(&e);
        assert(!error);
        puts("r2 finding 4: EnterVT committed before a failed native postcondition; ordinary stop retires the resumed owner PASS");
#endif
        /* Physical authority gets a fresh slot/generation on each return;
         * the direct client fixture has no render owner to adopt its heap. */
        heap=-1;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            !strcmp(claims[i].owner,"unichrome-3d") && claims[i].start==fb.phys+end && claims[i].end==fb.phys+(8u<<20)) {
            assert(heap<0);heap=(int)i;
        }
        assert(heap>=0);
        claims[heap].state=RS_QUIESCING;assert(!registry_release(heap,claims[heap].generation));
        if(error)fprintf(stderr,"canonical close error=%d reason=%s fault=%s\n",error,e.reason,
            xddx_current && xddx_current->fault?xddx_current->fault:"none");
        if(error && e.drm) {
            struct uc_via_stats stats;uc_via_stats_get(e.drm,&stats);
            fprintf(stderr,"retained current=%p binding=%p lost=%d files=%u pins=%u staging=%u ring=%d irq=%d\n",
                (void *)xddx_current,(void *)binding,stats.lost,stats.open_files,stats.pinned_pages,stats.staging_buffers,stats.ring_up,stats.irq_installed);
        }
        assert(!error);uc_ddx_module_release();
        if (active_claims()!=1 || live_aliases || reserved_windows) {
            fprintf(stderr,"r3 teardown claims=%u aliases=%u windows=%u\n",active_claims(),live_aliases,reserved_windows);
            for(unsigned i=0;i<claim_count;i++)if(claims[i].state!=RS_RELEASED)
                fprintf(stderr,"  live claim %u %s state=%u start=%x end=%x\n",i,claims[i].owner,claims[i].state,claims[i].start,claims[i].end);
        }
        assert(active_claims()==1 && !live_aliases && !reserved_windows);
        e.quarantined=false;
    }
    claims[fb.handle].state=RS_QUIESCING;assert(!registry_release(fb.handle,fb.generation));
    printf("Canonical OpenChrome DRI1: device=%04x 640x480x%u visible front lease, disjoint fullsize actual Mesa client/swap, busy-close retention, live-client VT/ring/SAREA, repeated reverse teardown PASS\n",modeled_gpu_device,bpp);
    return 0;
}
