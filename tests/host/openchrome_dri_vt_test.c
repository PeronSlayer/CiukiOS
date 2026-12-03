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
int main(void)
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
