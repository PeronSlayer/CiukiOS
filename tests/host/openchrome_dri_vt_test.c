/* Actual HAVE_DRI entry points against the real absent-screen provider.
 * This is refusal/retention evidence, not successful DRI registration.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "via_driver.h"
#include "via_cursor.h"
#include "via_screen.h"
#include "drm_fourcc.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
static struct xddx port;
static ScrnInfoRec scrn;
static VIARec via;
static DevUnion privates[8];
static uint8_t fb[4u<<20],registers[0x10000];
static unsigned live,reads,writes;
static void *allocate(void *ctx,size_t n)
{ (void)ctx;void *p=calloc(1,n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static uint64_t now(void *ctx) { (void)ctx;return reads+writes; }
static int read_phys(void *ctx,uint64_t address,unsigned width,uint32_t *value)
{ (void)ctx;(void)address;(void)width;reads++;*value=VIA_VR_QUEUE_EMPTY;return 0; }
static int write_phys(void *ctx,uint64_t address,unsigned width,uint32_t value)
{ (void)ctx;(void)address;(void)width;(void)value;writes++;return 0; }
static const struct xddx_services services={.alloc=allocate,.free=release,.now_us=now,
    .physical_read=read_phys,.physical_write=write_phys};
static const struct xddx_driver driver={0};
static const xf86CrtcConfigFuncsRec config_funcs={0};
static void setup(unsigned bpp)
{
    assert(!live);memset(&port,0,sizeof(port));memset(&scrn,0,sizeof(scrn));
    memset(&via,0,sizeof(via));memset(privates,0,sizeof(privates));reads=writes=0;
    xddx_reset_server();xddx_current=&port;
    port.sv=&services;port.driver=&driver;port.alloc_owner=1;port.current=&port.screens[0];port.state=XDDX_ACTIVE;
    port.screens[0].used=true;port.screens[0].scrn=&scrn;
    scrn.pScreen=&port.screens[0].screen;scrn.privates=privates;scrn.driverPrivate=&via;
    scrn.bitsPerPixel=bpp;scrn.depth=24;scrn.vtSema=TRUE;
    scrn.displayWidth=scrn.virtualX=640;scrn.virtualY=200;xf86Screens[0]=&scrn;
    port.fb_map=fb;port.fb_bytes=sizeof(fb);via.FBBase=fb;via.videoRambytes=sizeof(fb);
    via.FBFreeEnd=sizeof(fb);via.Bpp=bpp/8;via.Bpl=640*via.Bpp;
    via.MapBase=registers;via.Chipset=VIA_CX700;via.useEXA=TRUE;
    port.maps[0].address=registers;port.maps[0].physical=0xd0000000;port.maps[0].bytes=sizeof(registers);
    xf86CrtcConfigInit(&scrn,&config_funcs);
    assert(drm_bo_manager_init(&scrn) && !port.fault);
}
static void cleanup(void)
{
    assert(!port.screens[0].linears);xddx_fbman_fini(&port.screens[0]);
    xddx_free_all();assert(!live);xddx_reset_server();xddx_current=NULL;
}
#define free xddx_free
#include CHROME_DRIVER_SOURCE
#undef free

/* No KMS provider in this fixture. A call would be a test failure: the
 * actual DRI refusal must precede all framebuffer retirement. */
int __wrap_drmModeRmFB(int fd,uint32_t handle)
{ (void)fd;(void)handle;assert(0);return -95; }
static int refusals(void)
{
    for(unsigned entry=0;entry<3;entry++)for(unsigned stage=0;stage<3;stage++) {
        setup(32);
        via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
        assert(via.drmmode.front_bo && drm_bo_map(&scrn,via.drmmode.front_bo));
        assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
        DRIInfoRec info={0};VIADRIRec client={0};
        if(stage)via.pDRIInfo=&info;
        if(stage==2)info.devPrivate=&client;
        via.directRenderingType=DRI_1;
        unsigned retained=live,accesses=reads+writes;
        if(entry==0)assert(!VIAEnterVT_internal(&scrn,0));
        else if(entry==1)VIALeaveVT(0,0);
        else assert(!VIACloseScreen(0,scrn.pScreen));
        assert(port.fault && via.native_vt_failed && !via.native_vt_entering && scrn.vtSema);
        assert(reads+writes==accesses && live==retained && via.cb.buf && via.vq_bo &&
            via.exa_sync_bo && via.drmmode.front_bo && via.MapBase);
        xddx_fault_clear(&port);
        assert(!VIACloseScreen(0,scrn.pScreen) && live==retained && reads+writes==accesses);
        /* Fixture-only disposal: no DMA or active scanout was submitted. */
        via.directRenderingType=DRI_NONE;via.pDRIInfo=NULL;
        via.native_vt_failed=FALSE;port.fault=NULL;
        viaExitAccel(scrn.pScreen);drm_bo_free(&scrn,via.drmmode.front_bo);
        via.drmmode.front_bo=NULL;cleanup();
    }
    puts("OpenChrome actual HAVE_DRI EnterVT/LeaveVT/CloseScreen: absent screen, info and SAREA refuse before I/O, preserve engine/front/map/VT and quarantine across fault clear PASS");
    return 0;
}

#ifdef CHROME_DRI_MASTER
#include "via_drm_replay.h"
#include "src/kernel/drivers/video/unichrome/via_drm/master.h"
#include "xddx_drm.h"
static bool refuse_irq_stop;
static int checked_ioctl(void *ctx,void *file,uint32_t command,void *argument,uint32_t bytes)
{
    if (refuse_irq_stop && command==DRM_IOCTL_CONTROL &&
        ((drm_control_t *)argument)->func==DRM_UNINST_HANDLER) return -16;
    return uc_via_master_drm_ops.ioctl(ctx,file,command,argument,bytes);
}
static bool valid_master(void *ctx,uint64_t epoch) { return ctx==&port && epoch==19; }
static int authorize_master(void *ctx) { return ctx==&port ? 0 : -13; }
static void *dma_allocate(void *ctx,size_t n) { (void)ctx;return uc_replay_native_alloc(n); }
static int dma_release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;uc_replay_native_drain();uc_replay_native_free(p);return 0; }
static uint8_t font_window[0x10000];
static int map_vga(void *ctx,enum xddx_map_kind kind,uint64_t at,uint32_t bytes,void **out)
{ (void)ctx;*out=NULL;if(kind==XDDX_MAP_VGA && at==0xa0000 && bytes==sizeof(font_window)) {*out=font_window;return 0;}return -22; }
static void unmap_vga(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ (void)ctx;assert(kind==XDDX_MAP_VGA && p==font_window && bytes==sizeof(font_window)); }
static uint8_t seq_regs[256],crtc_regs[256],seq_index,crtc_index;
static uint8_t port_read(void *ctx,uint16_t p)
{ (void)ctx;reads++;if(p==0x3cc)return 1;if(p==0x3c5)return seq_regs[seq_index];
  if(p==0x3d5 || p==0x3b5)return crtc_regs[crtc_index];return 0; }
static void port_write(void *ctx,uint16_t p,uint8_t v)
{ (void)ctx;writes++;if(p==0x3c4)seq_index=v;else if(p==0x3c5)seq_regs[seq_index]=v;
  else if(p==0x3d4 || p==0x3b4)crtc_index=v;else if(p==0x3d5 || p==0x3b5)crtc_regs[crtc_index]=v; }
static void delay(void *ctx,unsigned us) { (void)ctx;(void)us; }
static uint64_t owner_time(void *ctx) { (void)ctx;return reads+writes+uc_replay_native_now(); }
static Bool lower_close(int index,ScreenPtr screen) { (void)index;(void)screen;return TRUE; }
static void positive(void)
{
    for(unsigned cycle=0;cycle<4;cycle++) {
        setup(32);
        struct uc_via_device *device=uc_replay_owner_start(0x100000,15u<<20);
        struct uc_via_master_transport *transport=NULL;
        assert(!uc_via_master_transport_bind(uc_replay_native_master(),&port,19,valid_master,
            "pci:0000:01:00.0",&transport));
        struct xddx_services actual=services;
        struct xddx_drm_ops checked=uc_via_master_drm_ops;checked.ioctl=checked_ioctl;
        actual.drm=&checked;actual.drm_ctx=transport;actual.ctx=&port;
        actual.dri1_authorize=authorize_master;actual.dri1_attach=uc_via_master_ddx_attach;
        actual.dma_alloc=dma_allocate;actual.dma_free=dma_release;
        actual.map=map_vga;actual.unmap=unmap_vga;actual.port_in=port_read;actual.port_out=port_write;actual.delay_us=delay;actual.now_us=owner_time;
        screenInfo.screens[0]=scrn.pScreen;screenInfo.numScreens=1;
        port.sv=&actual;port.alloc_owner=1;
        int entity=0;scrn.entityList=&entity;scrn.numEntities=1;scrn.confScreen=&port.screens[0].conf;
        struct pci_device pci={.domain=0,.bus=1,.dev=0,.func=0};via.PciInfo=&pci;
        via.FrameBufferBase=0xd0000000;via.MmioBase=0xf0000000;via.ChipId=0x3122;
        via.Chipset=VIA_CLE266;via.videoRambytes=16u<<20;via.FBFreeEnd=16u<<20;
        via.FBBase=uc_replay_native_vram();port.fb_map=via.FBBase;port.fb_bytes=via.videoRambytes;
        via.drmmode.fd=drmOpen("via","pci:0000:01:00.0");assert(via.drmmode.fd>=32);
        via.directRenderingType=DRI_1;
        assert(VIADRI1ScreenInit(scrn.pScreen) && !port.fault);
        assert(VIADRIKernelInit(&scrn) && via.native_dri_borrowed && !port.fault);
        assert(DRIGetContext(scrn.pScreen) && DRIGetSAREAPrivate(scrn.pScreen));
        via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
        assert(via.drmmode.front_bo && via.drmmode.front_bo->offset>=0x100000 && drm_bo_map(&scrn,via.drmmode.front_bo));
        assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
        via.driSize=8192;scrn.videoRam=16u<<10;via.DRIIrqEnable=TRUE;
        assert(VIADRIFinishScreenInit(scrn.pScreen) && !port.fault);
        assert(((VIADRIPtr)via.pDRIInfo->devPrivate)->ringBufActive &&
            ((VIADRIPtr)via.pDRIInfo->devPrivate)->irqEnabled && uc_via_ring_ready(device));
        assert(vgaHWGetHWRec(&scrn));vgaHWSetStdFuncs(VGAHWPTR(&scrn));
        via.VideoRegs=xcalloc(1,sizeof(video_via_regs));assert(via.VideoRegs);
        via.CloseScreen=lower_close;
        assert(xf86CrtcCreate(&scrn,&iga2_crtc_funcs));
        port.state=XDDX_AWAY;
        assert(VIAEnterVT_internal(&scrn,1) && !port.fault);
        port.state=XDDX_ACTIVE;scrn.vtSema=TRUE;
        uint8_t expected[8192];for(unsigned i=0;i<sizeof(expected);i++)expected[i]=(i*13u+cycle)&255;
        uint8_t *off=(uint8_t *)via.FBBase+via.driOffScreenMem->offset;
        memcpy(off,expected,sizeof(expected));
        VIALeaveVT(0,0);
        assert(!port.fault && !via.native_vt_failed && !scrn.vtSema &&
            via.driOffScreenSave && !uc_via_ring_ready(device));
        memset(off,0x33,sizeof(expected));uc_replay_native_drain();
        port.state=XDDX_AWAY;
        Bool entered=VIAEnterVT_internal(&scrn,0);
        if (!entered || port.fault) fprintf(stderr,"DRI EnterVT error: %s\n",port.fault?port.fault:"none");
        assert(entered && !port.fault);
        scrn.vtSema=TRUE; /* server publishes the active VT after EnterVT */
        assert(!via.driOffScreenSave && !memcmp(off,expected,sizeof(expected)) && uc_via_ring_ready(device));
        port.state=XDDX_ACTIVE;
        if(cycle==3) {
            refuse_irq_stop=true;
            assert(!VIACloseScreen(0,scrn.pScreen) && via.native_vt_failed && via.pDRIInfo &&
                port.drm_files && port.drm_maps);
            DRIInfoPtr retained=via.pDRIInfo;
            struct uc_via_stats pending;uc_via_stats_get(device,&pending);assert(pending.irq_installed);
            xddx_fault_clear(&port);
            assert(!VIACloseScreen(0,scrn.pScreen) && via.pDRIInfo==retained);
            /* Fixture disposal only, after independently stopping the real
             * module's IRQ and engine. This is not a production recovery API. */
            refuse_irq_stop=false;
            assert(!drmCtlUninstHandler(via.drmmode.fd) && !uc_via_engine_claim(device));
            uc_via_engine_release(device);
            ((VIADRIPtr)via.pDRIInfo->devPrivate)->irqEnabled=0;
            via.native_vt_failed=FALSE;port.fault=NULL;
            VIADRICloseScreen(scrn.pScreen);assert(!port.fault);
        } else assert(VIACloseScreen(0,scrn.pScreen) && !port.fault);
        assert(!via.pDRIInfo && !via.drmmode.front_bo && !port.drm_files && !port.drm_maps);
        struct uc_via_stats stopped;uc_via_stats_get(device,&stopped);assert(!stopped.irq_installed);
        assert(!uc_via_master_transport_unbind(transport));
        assert(!uc_replay_owner_stop());
        cleanup();
    }
    puts("OpenChrome actual DRI1 screen/finish/EnterVT/LeaveVT/CloseScreen on existing VIA master: shared context/SAREA, ring stop/restart, DMA snapshot, IRQ-stop failure retention and reverse teardown PASS");
}
#endif
int main(void)
{
    refusals();
#ifdef CHROME_DRI_MASTER
    positive();
#endif
    return 0;
}
