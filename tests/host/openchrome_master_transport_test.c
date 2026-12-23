/* Shared libdrm -> borrowed existing master -> complete VIA module.
 * No successful DRI screen, context provider or decoder is substituted.
 * SPDX-License-Identifier: MIT */
#include "xddx_dri.h"
#include "xddx_drm.h"
#include "via_drm_replay.h"
#include "src/kernel/drivers/video/unichrome/via_drm/master.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "via_drm.h"
#include "xf86Crtc.h"

static struct xddx server;
static unsigned live,fail_at;
static bool stale;
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; if(fail_at && !--fail_at)return NULL; void *p=calloc(1,bytes); if(p)live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(live); live--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return uc_replay_native_now(); }
static bool valid(void *ctx, uint64_t generation)
{ assert(ctx==&server && generation==43); return !stale; }
static int authorize(void *ctx) { assert(ctx==&server); return stale ? -116 : 0; }
static Bool destroy_window(WindowPtr window) { (void)window; return TRUE; }
static const xf86CrtcConfigFuncsRec config_funcs={0};

static void screen_transaction(struct xddx_services *services)
{
    ScrnInfoRec scrn={0}; DevUnion privates[8]={0}; int entity=0;
    struct xddx_screen *s=&server.screens[0];
    s->used=true; s->scrn=&scrn; server.current=s; server.alloc_owner=1;
    scrn.pScreen=&s->screen; scrn.entityList=&entity; scrn.numEntities=1;
    scrn.privates=privates; xf86Screens[0]=&scrn;
    s->screen.DestroyWindow=destroy_window;
    xf86CrtcConfigInit(&scrn,&config_funcs);
    DRIInfoPtr info=DRICreateInfoRec(); assert(info);
    info->drmDriverName="via"; info->busIdString=xstrdup("pci:0000:01:00.0");
    info->driverSwapMethod=DRI_KERNEL_SWAP; info->SAREASize=8192;
    info->maxDrawableTableEntry=256; info->contextSize=16;
    info->frameBufferPhysicalAddress=(void *)0xd0000000;
    info->frameBufferSize=16u<<20; info->frameBufferStride=2560;
    int fd=-1;
    assert(!DRIScreenInit(&s->screen,info,&fd) && fd==-1);
    services->dri1_authorize=authorize;
    for(unsigned cut=1;cut<=16;cut++) {
        fail_at=cut;
        Bool initialized=DRIScreenInit(&s->screen,info,&fd);
        fail_at=0;
        if(initialized) DRICloseScreen(&s->screen);
        assert(!server.fault && !server.drm_files && !server.drm_maps &&
            !DRIGetContext(&s->screen) && !DRIGetSAREAPrivate(&s->screen));
    }
    assert(DRIScreenInit(&s->screen,info,&fd) && fd>=32 && !server.fault);
    unsigned retained_init=live;
    xddx_free_all();assert(live==retained_init && server.fault);
    server.fault=NULL;
    assert(DRIGetContext(&s->screen) && DRIGetSAREAPrivate(&s->screen));
    assert(((uint8_t *)DRIGetSAREAPrivate(&s->screen))[4096-sizeof(XF86DRISAREARec)]==0x6a);
    assert(!DRIScreenInit(&s->screen,info,&fd));
    DRILock(&s->screen,0); DRIUnlock(&s->screen); DRIUnlock(&s->screen);
    assert(!server.fault); DRILock(&s->screen,0); assert(!server.fault);
    assert(DRIFinishScreenInit(&s->screen) && s->screen.DestroyWindow!=destroy_window);
    stale=true; unsigned retained=live;
    DRICloseScreen(&s->screen); assert(live==retained && server.drm_files && server.drm_maps);
    stale=false; server.fault=NULL;
    DRICloseScreen(&s->screen);
    assert(!server.fault && !server.drm_files && !server.drm_maps &&
        !DRIGetContext(&s->screen) && !DRIGetSAREAPrivate(&s->screen) &&
        s->screen.DestroyWindow==destroy_window);
    DRIDestroyInfoRec(info); services->dri1_authorize=NULL;
}

int main(void)
{
    for(unsigned cycle=0;cycle<3;cycle++) {
        memset(&server,0,sizeof(server));
        struct uc_via_device *device=uc_replay_owner_start(0x100000,0xf00000);
        struct uc_via_master *master=uc_replay_native_master();
        struct uc_via_master_transport *transport=NULL, *other=NULL;
        char oversized_bus[65]; memset(oversized_bus,'x',sizeof(oversized_bus)); oversized_bus[64]=0;
        assert(uc_via_master_transport_bind(master,&server,43,valid,oversized_bus,&transport)==-22 && !transport);
        assert(uc_via_master_transport_bind(master,&server,0,valid,"pci:0000:01:00.0",&transport)==-22);
        stale=true;
        assert(uc_via_master_transport_bind(master,&server,43,valid,"pci:0000:01:00.0",&transport)==-116);
        stale=false;
        uc_replay_native_fail_allocation(1);
        assert(uc_via_master_transport_bind(master,&server,43,valid,"pci:0000:01:00.0",&transport)==-12 && !transport);
        assert(!uc_via_master_transport_bind(master,&server,43,valid,"pci:0000:01:00.0",&transport));
        assert(uc_via_master_transport_bind(master,&server,43,valid,"pci:0000:01:00.0",&other)==-22 && !other);
        assert(uc_via_master_stop(master)==-16); /* binding pins the master, before any fd */
        struct xddx_services services={.ctx=&server,.alloc=allocate,.free=release,.now_us=now,
            .drm=&uc_via_master_drm_ops,.drm_ctx=transport};
        server.sv=&services; xddx_current=&server;
        assert(drmOpen("other",NULL)<0 && drmOpen("via","pci:0000:00:00.0")<0);
        uc_replay_native_fail_allocation(1);
        assert(drmOpen("via",NULL)<0 && !server.drm_files);
        int fd=drmOpen("via","pci:0000:01:00.0"); assert(fd>=32);
        int second=drmOpen(NULL,"pci:0000:01:00.0"); assert(second>fd);
        void *native_file=xddx_drm_file_of(fd);
        drm_version_t invalid_version={0};
        assert(uc_via_master_drm_ops.close(transport,NULL)==-9);
        assert(uc_via_master_drm_ops.ioctl(transport,native_file,DRM_IOCTL_VERSION,&invalid_version,0)==-22);
        assert(uc_via_master_transport_unbind(transport)==-16);
        struct uc_via_stats stats; uc_via_stats_get(device,&stats);
        assert(stats.open_files==1); /* libdrm fds did not open extra module files */
        drmVersionPtr version=drmGetVersion(fd);
        assert(version && version->version_major==2 && version->version_minor==11 &&
            version->version_patchlevel==1 && !strcmp(version->name,"via"));
        drmFreeVersion(version);
        drmSetVersion negotiated={.drm_di_major=-1,.drm_di_minor=0x7fffffff,
            .drm_dd_major=-1,.drm_dd_minor=0x7fffffff};
        assert(!drmSetInterfaceVersion(fd,&negotiated) && negotiated.drm_di_major==1 && negotiated.drm_dd_major==2);
        negotiated=(drmSetVersion){.drm_di_major=2,.drm_di_minor=0,.drm_dd_major=-1};
        assert(drmSetInterfaceVersion(fd,&negotiated)<0);
        char short_name[3]={0x5a,0x5a,0x5a};
        drm_version_t v={.name=short_name,.name_len=2};
        assert(!drmIoctl(fd,DRM_IOCTL_VERSION,&v) && v.name_len==3 &&
            short_name[0]=='v' && short_name[1]=='i' && short_name[2]==0x5a);
        char bus[64]={0}; drm_unique_t unique={.unique_len=sizeof(bus),.unique=bus};
        assert(!drmIoctl(fd,DRM_IOCTL_GET_UNIQUE,&unique) && !strcmp(bus,"pci:0000:01:00.0"));
        assert(drmGetInterruptFromBusID(fd,1,0,0)==11);
        assert(drmGetInterruptFromBusID(fd,2,0,0)<0);
        assert(drmGetInterruptFromBusID(fd,0x101,0,0)<0);
        assert(drmGetInterruptFromBusID(fd,1,1,0)<0);
        assert(drmGetInterruptFromBusID(fd,1,0,1)<0);
        assert(drmGetInterruptFromBusID(fd,-1,0,0)<0);
        drm_handle_t handle=0;
        assert(!drmAddMap(fd,0,8192,DRM_SHM,DRM_CONTAINS_LOCK,&handle));
        void *first=NULL,*second_view=NULL;
        uint8_t *sarea=uc_via_sarea(device); sarea[4096]=0x6a;
        uc_replay_native_fail_allocation(1);
        assert(drmMap(fd,handle,8192,&first)<0 && !server.drm_maps);
        assert(!drmMap(fd,handle,8192,&first) && first==sarea);
        /* Linux v6.1.100 drm_master_open/drm_mmap_locked/drm_ioctl_permit:
         * the first file is the master; an unauthenticated other file maps
         * nothing and issues no DRM_AUTH or DRM_MASTER ioctl. */
        assert(drmMap(second,handle,8192,&second_view)==-13); second_view=NULL;
        assert(drmIsMaster(fd) && !drmIsMaster(second));
        drm_via_dma_init_t probe={.func=VIA_DMA_INITIALIZED};
        assert(drmCommandWrite(second,DRM_VIA_DMA_INIT,&probe,sizeof(probe))==-13);
        drm_irq_busid_t busid={.busnum=1};
        assert(drmIoctl(second,DRM_IOCTL_IRQ_BUSID,&busid)<0);
        /* drm_getmagic/drm_authmagic: the lowest free magic names a file once
         * and stays reserved; AUTH_MAGIC is the master's and single use. */
        drm_magic_t magic=0,again=0,master_magic=0;
        assert(!drmGetMagic(second,&magic) && magic==1 && !drmGetMagic(second,&again) && again==1);
        assert(drmAuthMagic(second,magic)==-13);
        assert(drmAuthMagic(fd,magic+1)==-22 && drmAuthMagic(fd,0)==-22);
        assert(!drmAuthMagic(fd,magic) && drmAuthMagic(fd,magic)==-22);
        assert(!drmGetMagic(second,&again) && again==magic);
        assert(!drmGetMagic(fd,&master_magic) && master_magic==2);
        assert(!drmCommandWrite(second,DRM_VIA_DMA_INIT,&probe,sizeof(probe)));
        assert(drmIoctl(second,DRM_IOCTL_IRQ_BUSID,&busid)<0 && !drmIsMaster(second)); /* still not master */
        assert(!drmMap(second,handle,8192,&second_view) && second_view==sarea);
        assert(sarea[4096]==0x6a); /* ADD_MAP/map never zero the live SAREA */
        /* fx-vialand: drmClose is libdrm's close(2) (xddx/drm.c); the
         * mapped master's deferred release is proven at the teardown. */
        assert(uc_via_master_stop(master)==-16 && server.drm_maps);
        void *address=(void *)1, *lease=(void *)1;
        assert(uc_via_master_drm_ops.map(transport,native_file,handle,8192,NULL,&lease)==-22 && !lease);
        assert(uc_via_master_drm_ops.unmap(transport,NULL)==-22);
        assert(uc_via_master_drm_ops.map(transport,xddx_drm_file_of(fd),handle,4096,&address,&lease)==-13 &&
            !address && !lease);
        assert(drmMap(fd,handle+65536,8192,&address)<0);
        drm_handle_t forbidden=0;
        assert(drmAddMap(fd,0xf0000000,65536,DRM_REGISTERS,0,&forbidden)==-13);
        assert(drmAddMap(fd,0xd0000000,(16u<<20)-4096,DRM_FRAME_BUFFER,0,&forbidden)==-13);
        assert(!drmAddMap(fd,0xd0000000,16u<<20,DRM_FRAME_BUFFER,0,&forbidden));
        assert(drmMap(fd,forbidden,16u<<20,&address)<0); /* names never authorize raw maps */
        assert(drmAddMap(fd,0,30u<<20,DRM_AGP,0,&forbidden)==-13);
        assert(!drmRmMap(fd,handle));
        drm_context_t missing=0; assert(!drmCreateContext(fd,&missing) && missing);
        drm_context_t duplicate=0; assert(drmCreateContext(second,&duplicate)==-13);
        /* drm_legacy_addctx/rmctx: further contexts of the master's file (an
         * X server DRICreateContext); removal runs context_dtor; the file
         * close flushes the remaining one (drm_legacy_ctxbitmap_flush). */
        drm_context_t extra=0,kept=0;
        assert(!drmCreateContext(fd,&extra) && extra && extra!=missing);
        assert(!drmCreateContext(fd,&kept) && kept && kept!=extra && kept!=missing);
        assert(drmDestroyContext(second,extra)==-13);
        assert(!drmDestroyContext(fd,extra) && drmDestroyContext(fd,extra)==-22);
        uc_replay_native_fail_allocation(1);
        drm_context_t refused=0; assert(drmCreateContext(fd,&refused)==-12 && !refused);
        assert(!drmSetContextFlags(fd,missing,DRM_CONTEXT_PRESERVED));
        drm_context_t flags=0; assert(!drmGetContextFlags(fd,missing,&flags) && flags==DRM_CONTEXT_PRESERVED);
        assert(!drmGetLock(fd,missing,0) && !drmUnlock(fd,missing));
        assert(!drmDestroyContext(fd,missing));
        assert(uc_via_master_drm_ops.read(transport,native_file,&missing,sizeof(missing))==-25);
        drm_control_t invalid_control={.func=99,.irq=11};
        assert(drmIoctl(fd,DRM_IOCTL_CONTROL,&invalid_control)<0);
        /* Genuine existing-master ring query/STOP/restart, via the actual
         * upstream libdrm wrappers and module handlers, including IOW/IOWR. */
        drm_via_dma_init_t ring={.func=VIA_DMA_INITIALIZED};
        assert(!drmCommandWrite(fd,DRM_VIA_DMA_INIT,&ring,sizeof(ring)) && uc_via_ring_ready(device));
        uint32_t query=DRM_IOCTL_VIA_DMA_INIT;
        assert(drmIoctl(fd,query^(1u<<16),&ring)<0); /* short native record */
        assert(drmIoctl(fd,query^(1u<<8),&ring)<0); /* another ioctl family */
        assert(drmIoctl(fd,(query&0x3fffffffu)|0x80000000u,&ring)<0); /* absent input */
        assert(drmIoctl(fd,DRM_IO(DRM_COMMAND_BASE+0x3f),NULL)<0);
        assert(uc_via_ring_ready(device));
        /* Native transaction grammar/rollback on the real transport. The
         * full original VT callbacks are covered by the canonical fixture;
         * this test deliberately has no screen and claims no VGA handback. */
        assert(uc_via_master_ddx_vt(transport,99)==-22);
        assert(uc_via_master_ddx_vt(transport,XDDX_DRI1_ENTER_PREPARE)==-16);
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_PREPARE));
        assert(uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_PREPARE)==-16);
        assert(uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_COMMIT)==-16); /* live ring */
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_ABORT));
        uc_via_stats_get(device,&stats);assert(!stats.clients_paused && !stats.parked);
        ring.func=VIA_CLEANUP_DMA;
        assert(!drmCommandWrite(fd,DRM_VIA_DMA_INIT,&ring,sizeof(ring)) && !uc_via_ring_ready(device));
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_PREPARE));
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_LEAVE_COMMIT));
        assert(uc_via_master_ddx_retire(transport)==-16);
        sarea[4096]=0x9b;
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_ENTER_PREPARE) && sarea[4096]==0x6a);
        /* Original EnterVT is allowed to enable a ring which was absent
         * before preparation. This must not create a false quarantine. */
        ring=(drm_via_dma_init_t){.func=VIA_INIT_DMA,.offset=30u<<20,.size=2u<<20,.reg_pause_addr=0x418};
        assert(!drmCommandWriteRead(fd,DRM_VIA_DMA_INIT,&ring,sizeof(ring)) && uc_via_ring_ready(device));
        assert(!uc_via_master_ddx_vt(transport,XDDX_DRI1_ENTER_COMMIT));
        drmVBlank vblank={.request={.type=DRM_VBLANK_RELATIVE,.sequence=1}};
        assert(!drmWaitVBlank(fd,&vblank) && vblank.reply.sequence);
        vblank=(drmVBlank){.request={.type=DRM_VBLANK_RELATIVE,.sequence=1,.signal=1}};
        assert(drmWaitVBlank(fd,&vblank)<0);
        assert(!drmCtlUninstHandler(fd));
        assert(!drmCtlInstHandler(fd,11));
        /* DMA_BLIT's native in-kernel caller needs its actual sync reply,
         * despite Linux's IOW descriptor. Test guarded real DMA backing. */
        uint8_t *snapshot=uc_replay_native_alloc(8192); memset(snapshot,0xa5,8192);
        uint8_t *pixels=uc_replay_native_vram();
        for(unsigned i=0;i<4096;i++)pixels[0x100000+i]=(uint8_t)(i*11+3);
        drm_via_dmablit_t blit={.mem_addr=snapshot,.fb_addr=0x100000,.num_lines=1,
            .line_length=4096,.mem_stride=4096,.fb_stride=4096,.to_fb=0};
        assert(!drmCommandWriteRead(fd,DRM_VIA_DMA_BLIT,&blit,sizeof(blit)) && blit.sync.sync_handle);
        assert(!drmCommandWriteRead(fd,DRM_VIA_BLIT_SYNC,&blit.sync,sizeof(blit.sync)));
        assert(!memcmp(snapshot,pixels+0x100000,4096));
        for(unsigned i=4096;i<8192;i++)assert(snapshot[i]==0xa5);
        uc_replay_native_drain(); uc_replay_native_free(snapshot);
        stale=true;
        assert(drmOpen("via",NULL)<0 && uc_via_master_drm_ops.close(transport,native_file)==-116);
        assert(drmCommandWrite(fd,DRM_VIA_DMA_INIT,&ring,sizeof(ring))==-116);
        assert(drmUnmap(first,8192)<0 && uc_via_master_transport_unbind(transport)==-116);
        assert(uc_via_master_stop(master)==-16 && server.drm_maps);
        stale=false;
        assert(!drmUnmap(second_view,8192) && !drmClose(second));
        /* libdrm 2.4.110 drmClose (xf86drm.c 1688-1700) ends in close(2):
         * the descriptor is gone at once, while the file its live SAREA
         * mapping holds is released at the last unmap (Linux remove_vma's
         * fput). fx-vialand replaced fx-chromefin's refusing close. */
        *xddx_errno_location()=0;
        assert(!drmClose(fd) && drmClose(fd)==-1 && *xddx_errno_location()==9 && !xddx_drm_file_of(fd));
        assert(drmCommandWrite(fd,DRM_VIA_DMA_INIT,&ring,sizeof(ring))==-9 && drmMap(fd,handle,8192,&address)<0);
        assert(server.drm_files && server.drm_maps && uc_via_master_transport_unbind(transport)==-16);
        assert(!drmUnmap(first,8192) && !server.drm_files && !server.drm_maps);
        screen_transaction(&services);
        assert(!uc_via_master_transport_unbind(transport));
        assert(!uc_replay_owner_stop());
        xddx_free_all(); assert(!live); xddx_reset_server(); xddx_current=NULL;
    }
    puts("VIA borrowed master/shared libdrm: same file/SAREA, native ring STOP/restart, IRQ, vblank, DMA, metadata, malformed/map refusal, stale retention and repeated teardown PASS");
    return 0;
}
