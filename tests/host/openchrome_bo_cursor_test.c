/* Actual release BO, engine and IGA cursor callbacks on the unified server.
 * No fake driver/server callbacks. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "via_driver.h"
#include "via_cursor.h"
#include "drm_fourcc.h"
#include "xf86fbman.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Include only in this fixture so the private release callbacks themselves
 * are exercised. The production recipe compiles via_driver.c exactly once. */
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include CHROME_DRIVER_SOURCE
#include CHROME_OVERLAY_SOURCE
#include CHROME_XV_SOURCE
#undef malloc
#undef calloc
#undef realloc
#undef free
static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static VIARec via;
static drmmode_crtc_private_rec iga[2];
static unsigned char fb[4 * 1024 * 1024], registers[0x10000];
static unsigned allocations, fail_at, live, writes;
static Bool engine_busy;
static unsigned status_reads, busy_on_read;
static unsigned fail_write_at;
static uint64_t time_us;
static uint64_t clock_step;
static unsigned marker_ticks, marker_complete_at;
static CARD32 marker_complete_value;
static unsigned reads, fail_read_at;
static unsigned video_offset, video_busy_reads, video_reads;
static CARD32 video_busy, video_done;
static Bool video_commands_complete;
static struct { unsigned offset; CARD32 value; } video_writes[256];
static unsigned video_write_count;
static void *allocate(void *ctx,size_t n)
{
    (void)ctx;
    if (++allocations == fail_at) return NULL;
    void *p = malloc(n); if (p) live++; return p;
}
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static uint64_t now(void *ctx)
{
    (void)ctx;time_us+=clock_step;
    if (++marker_ticks == marker_complete_at) {
        assert(via.markerBuf);memcpy(via.markerBuf,&marker_complete_value,sizeof(CARD32));
    }
    return time_us;
}
static void sleep_us(void *ctx,unsigned n) { (void)ctx;time_us+=n; }
static unsigned char seq_regs[256],crtc_regs[256],seq_index,crtc_index;
static uint8_t in(void *ctx,uint16_t p)
{
    (void)ctx;
    if(p==0x3c5)return seq_regs[seq_index];
    if(p==0x3d5)return crtc_regs[crtc_index];
    if(p==0x3cc)return 1;
    return 0;
}
static void out(void *ctx,uint16_t p,uint8_t v)
{
    (void)ctx;
    if(p==0x3c4)seq_index=v;
    else if(p==0x3c5)seq_regs[seq_index]=v;
    else if(p==0x3d4)crtc_index=v;
    else if(p==0x3d5)crtc_regs[crtc_index]=v;
}
static int read_phys(void *ctx,uint64_t address,unsigned width,uint32_t *v)
{
    (void)ctx;assert(width == 32 && address >= 0xd0000000 && address < 0xd0010000);
    if (++reads == fail_read_at) { *v=0;return -5; }
    if (address == 0xd0000000+video_offset) {
        *v=video_reads++<video_busy_reads?video_busy:video_done;return 0;
    }
    if (video_commands_complete && address==0xd0000000+V_COMPOSE_MODE) { *v=0;return 0; }
    if (address == 0xd0000000 + VIA_REG_STATUS) {
        status_reads++;
        *v = (engine_busy || (busy_on_read && status_reads>=busy_on_read)) ?
             (VIA_CMD_RGTR_BUSY|VIA_2D_ENG_BUSY|VIA_3D_ENG_BUSY_H5) : VIA_VR_QUEUE_EMPTY;
    }
    else memcpy(v,registers + (address - 0xd0000000),4);
    return 0;
}
static int write_phys(void *ctx,uint64_t address,unsigned width,uint32_t v)
{
    (void)ctx;assert(width == 32 && address >= 0xd0000000 && address < 0xd0010000);
    if (++writes == fail_write_at) return -5;
    if (video_write_count<256) {
        video_writes[video_write_count].offset=address-0xd0000000;
        video_writes[video_write_count].value=v;
    }
    video_write_count++;
    memcpy(registers + (address - 0xd0000000),&v,4);return 0;
}
static const struct xddx_services services = {.alloc=allocate,.free=release,.now_us=now,.delay_us=sleep_us,
    .port_in=in,.port_out=out,.physical_read=read_phys,.physical_write=write_phys};
static const xf86CrtcConfigFuncsRec config_funcs = {0};
static const struct xddx_wait status_wait={VIA_REG_STATUS,32,true,VIA_VR_QUEUE_EMPTY,0,0};
static const struct xddx_wait *physical_wait(uint64_t address,unsigned width)
{ return address==0xd0000000+VIA_REG_STATUS && width==32 ? &status_wait : NULL; }
static const struct xddx_hooks hooks={.physical_wait=physical_wait};
static const struct xddx_driver driver = {.hooks=&hooks};
static void setup(unsigned bpp)
{
    assert(!live);memset(&port,0,sizeof(port));memset(&scrn,0,sizeof(scrn));
    memset(&via,0,sizeof(via));memset(privates,0,sizeof(privates));memset(iga,0,sizeof(iga));
    memset(fb,0xa5,sizeof(fb));memset(registers,0,sizeof(registers));
    memset(seq_regs,0,sizeof(seq_regs));memset(crtc_regs,0,sizeof(crtc_regs));seq_index=crtc_index=0;
    engine_busy=FALSE;fail_write_at=0;status_reads=busy_on_read=0;
    clock_step=1;reads=fail_read_at=0;video_offset=UINT_MAX;video_busy_reads=video_reads=0;
    marker_ticks=marker_complete_at=0;marker_complete_value=0;
    video_busy=video_done=0;video_commands_complete=FALSE;video_write_count=0;
    xddx_reset_server();xddx_current=&port;
    port.sv=&services;port.driver=&driver;port.alloc_owner=1;port.current=&port.screens[0];port.state=XDDX_ACTIVE;
    port.screens[0].used=true;port.screens[0].scrn=&scrn;
    scrn.pScreen=&port.screens[0].screen;scrn.privates=privates;scrn.driverPrivate=&via;
    scrn.confScreen=&port.screens[0].conf;scrn.confScreen->device=&port.screens[0].device;
    scrn.numEntities=1;scrn.entityList=&port.screens[0].entity;
    scrn.bitsPerPixel=bpp;scrn.depth=bpp==32?24:bpp;scrn.vtSema=TRUE;
    scrn.displayWidth=scrn.virtualX=640;scrn.virtualY=200;xf86Screens[0]=&scrn;
    port.fb_map=fb;port.fb_bytes=sizeof(fb);via.FBBase=fb;via.videoRambytes=sizeof(fb);
    via.FBFreeStart=0;via.FBFreeEnd=sizeof(fb);via.Bpp=bpp/8;via.Bpl=640*via.Bpp;
    via.MapBase=registers;via.Chipset=VIA_CX700;via.useEXA=TRUE;
    port.maps[0].address=registers;port.maps[0].physical=0xd0000000;port.maps[0].bytes=sizeof(registers);
    xf86CrtcConfigInit(&scrn,&config_funcs);
    xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);assert(c);
    for (unsigned i=0;i<2;i++) {
        xf86CrtcPtr crtc=xf86CrtcCreate(&scrn,i?&iga2_crtc_funcs:&iga1_crtc_funcs);assert(crtc);
        crtc->driver_private=&iga[i];crtc->enabled=TRUE;iga[i].index=i;iga[i].drmmode=&via.drmmode;
    }
    assert(drm_bo_manager_init(&scrn));assert(!port.fault);
}
static void cleanup(void)
{
    viaCursorExit(&scrn);
    xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
    /* The release destroy callback frees private records; these two are
     * deliberately fixture-owned, so detach them before server disposal. */
    while (c->num_crtc) { c->crtc[0]->driver_private=NULL;xf86CrtcDestroy(c->crtc[0]); }
    assert(!port.screens[0].linears);
    xddx_fbman_fini(&port.screens[0]);xddx_cursor_record_free(&port.screens[0]);
    xddx_free_all();assert(!live && !port.blocks);xddx_reset_server();xddx_current=NULL;
}
static void bo_formats(void)
{
    const int formats[]={DRM_FORMAT_C8,DRM_FORMAT_XRGB1555,DRM_FORMAT_RGB565,
        DRM_FORMAT_RGB888,DRM_FORMAT_XRGB2101010,DRM_FORMAT_XRGB8888};
    const unsigned cpp[]={1,2,2,3,4,4};
    for (unsigned bpp=8;bpp<=32;bpp+=8) {
        setup(bpp);unsigned baseline=live;
        for (unsigned i=0;i<6;i++) {
            struct buffer_object *bo=drm_bo_alloc_surface(&scrn,17,9,formats[i],16,TTM_PL_FLAG_VRAM);
            assert(bo && bo->pitch==(cpp[i]==3 ? 32*3 : ((17*cpp[i]+15)&~15u)) && bo->size==bo->pitch*9);
            assert(!(bo->offset&15));assert(drm_bo_map(&scrn,bo)==fb+bo->offset);
            assert(drm_bo_map(&scrn,bo)==bo->ptr);
            memset(bo->ptr,0x77,bo->size);drm_bo_unmap(&scrn,bo);drm_bo_unmap(&scrn,bo);
            assert(!bo->ptr);drm_bo_free(&scrn,bo);assert(live==baseline);
        }
        for (unsigned cut=1;cut<=2;cut++) {
            fail_at=allocations+cut;assert(!drm_bo_alloc_surface(&scrn,64,64,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM));
            fail_at=0;assert(live==baseline && !port.screens[0].linears);
        }
        assert(!drm_bo_alloc_surface(&scrn,10,10,0,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc_surface(&scrn,0,10,DRM_FORMAT_C8,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc_surface(&scrn,10,0,DRM_FORMAT_C8,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc_surface(&scrn,UINT_MAX,2,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc_surface(&scrn,1024,UINT_MAX,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc_surface(&scrn,1,1,DRM_FORMAT_RGB888,1u<<30,TTM_PL_FLAG_VRAM));
        for (unsigned a=0;a<=3;a+=3)assert(!drm_bo_alloc(&scrn,64,a,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc(&scrn,0,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_alloc(&scrn,64,16,TTM_PL_FLAG_SYSTEM));
        assert(!drm_bo_alloc(&scrn,64,16,0x8000));
        via.directRenderingType=DRI_1;
        assert(!drm_bo_manager_init(&scrn) && !drm_bo_alloc(&scrn,64,16,TTM_PL_FLAG_VRAM));
        struct buffer_object unavailable={.domain=TTM_PL_FLAG_VRAM,.size=64};
        assert(!drm_bo_map(&scrn,&unavailable));
        via.directRenderingType=DRI_2;
        assert(!drm_bo_manager_init(&scrn) && !drm_bo_alloc(&scrn,64,16,TTM_PL_FLAG_VRAM));
        assert(!drm_bo_map(&scrn,&unavailable));via.directRenderingType=DRI_NONE;
        struct buffer_object *a=drm_bo_alloc(&scrn,129,256,TTM_PL_FLAG_VRAM);
        struct buffer_object *b=drm_bo_alloc(&scrn,129,256,TTM_PL_FLAG_VRAM);
        assert(a && b && !(a->offset%256) && !(b->offset%256) && b->offset>=a->offset+a->size);
        drm_bo_free(&scrn,a);drm_bo_free(&scrn,b);
        struct buffer_object bad={.size=2,.offset=sizeof(fb)-1,.domain=TTM_PL_FLAG_VRAM};
        assert(!drm_bo_map(&scrn,NULL) && !drm_bo_map(&scrn,&bad));
        bad.offset=ULONG_MAX;assert(!drm_bo_map(&scrn,&bad));
        via.FBBase=NULL;bad.offset=0;assert(!drm_bo_map(&scrn,&bad));via.FBBase=fb;
        via.Bpp=0;assert(!umsCreate(&scrn));via.Bpp=bpp/8;
        via.Bpl=0;assert(!umsCreate(&scrn));via.Bpl=640*via.Bpp;
        via.FBFreeStart=-1;assert(!umsCreate(&scrn));via.FBFreeStart=0;
        via.FBFreeEnd=sizeof(fb)+1;assert(!umsCreate(&scrn));via.FBFreeEnd=sizeof(fb);
        via.FBFreeStart=via.FBFreeEnd;assert(!umsCreate(&scrn));via.FBFreeStart=0;
        assert(live==baseline);cleanup();
    }
}
static void acceleration_lifetime(void)
{
    setup(32);
    struct buffer_object *front=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
    assert(front && !front->offset && drm_bo_map(&scrn,front));
    unsigned baseline=live;
    /* Both record and linear allocation failures for VQ and sync BO. */
    for (unsigned cut=1;cut<=4;cut++) {
        fail_at=allocations+cut;assert(!umsAccelInit(scrn.pScreen));fail_at=0;
        assert(!via.vq_bo && !via.exa_sync_bo && !via.markerBuf);
        assert(live==baseline);
    }
    for (unsigned generation=0;generation<3;generation++) {
        assert(umsAccelInit(scrn.pScreen));assert(live==baseline+4);
        assert(via.vq_bo && via.exa_sync_bo && via.markerBuf && !port.fault);
        assert(via.vq_bo->offset>=front->offset+front->size);
        assert(via.exa_sync_bo->offset>=via.vq_bo->offset+via.vq_bo->size);
        unsigned engine_live=live;
        for (unsigned cut=1;cut<=2;cut++) {
            fail_at=allocations+cut;assert(!viaInitExa(scrn.pScreen));fail_at=0;
            assert(!via.cb.buf && !via.exaDriverPtr && !port.screens[0].exa && live==engine_live);
            via.NoAccel=FALSE;
        }
        port.fb_bytes=0;assert(!viaInitExa(scrn.pScreen));port.fb_bytes=sizeof(fb);
        assert(!via.cb.buf && !via.exaDriverPtr && !port.screens[0].exa && live==engine_live);
        assert(viaInitExa(scrn.pScreen));assert(via.cb.buf && via.exaDriverPtr && port.screens[0].exa);
        assert(live==engine_live+2);
        viaExitAccel(scrn.pScreen);viaExitAccel(scrn.pScreen);
        assert(!via.vq_bo && !via.exa_sync_bo && !via.markerBuf && !via.markerOffset);
        assert(live==baseline);
    }
    drm_bo_free(&scrn,front);cleanup();
}
static void cursor_lifetime(void)
{
    setup(32);
    struct buffer_object *front=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
    assert(front && !front->offset && umsAccelInit(scrn.pScreen));
    unsigned baseline=live;
    /* BO record/linear for each IGA, cursor record and ARGB backing. */
    for (unsigned cut=1;cut<=6;cut++) {
        fail_at=allocations+cut;assert(!viaCursorInit(&scrn));fail_at=0;
        assert(!iga[0].cursor_bo && !iga[1].cursor_bo && !port.screens[0].cursor);
        assert(live==baseline);
    }
    via.Chipset=VIA_CX700;
    via.videoRambytes=1;assert(!viaCursorInit(&scrn));via.videoRambytes=sizeof(fb);
    assert(!iga[0].cursor_bo && !iga[1].cursor_bo && live==baseline);
    for (unsigned gen=0;gen<3;gen++) {
        assert(viaCursorInit(&scrn));assert(!viaCursorInit(&scrn));
        unsigned char source[512],mask[512];memset(source,0x55,sizeof(source));memset(mask,0xff,sizeof(mask));
        assert(!xddx_cursor_colors(&port,0x123456,0xabcdef));
        assert(!xddx_cursor_image(&port,source,mask));
        for (unsigned n=0;n<2;n++) {
            assert(iga[n].cursor_bo && !iga[n].cursor_bo->ptr);
            assert(iga[n].cursor_bo->offset>=via.exa_sync_bo->offset+via.exa_sync_bo->size);
            CARD32 *image=(CARD32 *)(fb+iga[n].cursor_bo->offset);
            for (unsigned p=0;p<4096;p++)assert(image[p]==(p%2?0xff123456:0xffabcdef));
        }
        CARD32 actual;
        memcpy(&actual,registers+PRIM_HI_FBOFFSET,4);assert(actual==iga[0].cursor_bo->offset);
        memcpy(&actual,registers+HI_FBOFFSET,4);assert(actual==iga[1].cursor_bo->offset);
        memcpy(&actual,registers+PRIM_HI_CTRL,4);assert((actual&~1u)==0x36000004);
        memcpy(&actual,registers+HI_CONTROL,4);assert((actual&~1u)==0xb6000004);
        /* Exact source allocation catches a BO-padding overread under ASan.
         * The destination's padding must be zeroed, never read from source. */
        CARD32 *argb=malloc(64*64*4);assert(argb);
        for (unsigned p=0;p<4096;p++)argb[p]=0x80000000u+p;
        xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
        for (unsigned n=0;n<2;n++) {
            struct buffer_object *saved=iga[n].cursor_bo;
            iga[n].cursor_bo=drm_bo_alloc(&scrn,64*64*4+16,16,TTM_PL_FLAG_VRAM);assert(iga[n].cursor_bo);
            c->crtc[n]->funcs->load_cursor_argb(c->crtc[n],argb);
            unsigned char *dst=fb+iga[n].cursor_bo->offset;
            assert(!memcmp(dst,argb,64*64*4));
            for (unsigned p=64*64*4;p<64*64*4+16;p++)assert(!dst[p]);
            unsigned before=writes;via.FBBase=NULL;
            c->crtc[n]->funcs->load_cursor_argb(c->crtc[n],argb);assert(writes==before);via.FBBase=fb;
            iga[n].cursor_bo->size=256;
            c->crtc[n]->funcs->load_cursor_argb(c->crtc[n],argb);assert(writes==before);
            drm_bo_free(&scrn,iga[n].cursor_bo);iga[n].cursor_bo=saved;
            c->crtc[n]->funcs->load_cursor_argb(c->crtc[n],NULL);assert(writes==before);
        }
        free(argb);
        assert(!xddx_cursor_show(&port,true) && !xddx_cursor_move(&port,23,45));
        unsigned before=writes;scrn.vtSema=FALSE;xf86_reload_cursors(scrn.pScreen);assert(writes==before);scrn.vtSema=TRUE;
        xf86_reload_cursors(scrn.pScreen);assert(writes>before);
        assert(!port.fault);viaCursorExit(&scrn);viaCursorExit(&scrn);
        /* server.c generation cleanup owns the realized bitmap. */
        xddx_free(port.screens[0].cursor_bits);port.screens[0].cursor_bits=NULL;
        assert(!iga[0].cursor_bo && !iga[1].cursor_bo && live==baseline);
    }
    viaExitAccel(scrn.pScreen);drm_bo_free(&scrn,front);cleanup();
}
static CARD32 cursor_register(unsigned offset)
{ CARD32 v;memcpy(&v,registers+offset,4);return v; }
static void mono_cursor_lifetime(void)
{
    for (int chip=VIA_CLE266;chip<=VIA_KM400;chip++) {
        setup(32);via.Chipset=chip;via.NoAccel=TRUE;
        unsigned baseline=live;
        for(unsigned cut=1;cut<=4;cut++) {
            fail_at=allocations+cut;assert(!viaCursorInit(&scrn));fail_at=0;
            assert(!port.fault && !via.native_mono && live==baseline && !port.screens[0].cursor);
        }
        for(unsigned gen=0;gen<3;gen++) {
            assert(viaCursorInit(&scrn));assert(!viaCursorInit(&scrn));
            struct via_mono_cursor *mono=via.native_mono;
            assert(mono && mono->bo && mono->bo->size>=4096 && mono->CursorStart==mono->bo->offset);
            xf86CursorInfoPtr info=port.screens[0].cursor;
            assert(info==mono->CursorInfoRec && info->MaxWidth==32 && info->MaxHeight==32);
            unsigned char *image=malloc(256);assert(image);memset(image,0x6a,256);
            memset(fb+mono->CursorStart+256,0xa7,4096-256);
            info->LoadCursorImage(&scrn,image);free(image);
            for(unsigned n=0;n<4096;n++)assert(fb[mono->CursorStart+n]==(n<256?0x6a:0xa7));
            unsigned char source[512],mask[512];memset(source,0x55,512);memset(mask,0xff,512);
            assert(!xddx_cursor_image(&port,source,mask));
            for(unsigned n=0;n<256;n++)assert(fb[mono->CursorStart+n]==(n%8<4?0xaa:0));
            for(unsigned n=256;n<4096;n++)assert(fb[mono->CursorStart+n]==0xa7);
            info->SetCursorColors(&scrn,0x123456,0xabcdef);
            assert(cursor_register(VIA_REG_CURSOR_FG)==0xabcdef && cursor_register(VIA_REG_CURSOR_BG)==0x123456);
            info->ShowCursor(&scrn);assert(cursor_register(VIA_REG_CURSOR_MODE)==(mono->CursorStart|3u));
            info->SetCursorPosition(&scrn,-7,-5);
            assert(cursor_register(VIA_REG_CURSOR_ORG)==0x00060004 && !cursor_register(VIA_REG_CURSOR_POS));
            info->SetCursorPosition(&scrn,23,45);
            assert(!cursor_register(VIA_REG_CURSOR_ORG) && cursor_register(VIA_REG_CURSOR_POS)==0x0017002d);
            info->HideCursor(&scrn);assert(cursor_register(VIA_REG_CURSOR_MODE)==(mono->CursorStart|2u));
            unsigned before=reads+writes;
            port.state=XDDX_BORROWED_3D;info->ShowCursor(&scrn);info->SetCursorPosition(&scrn,1,1);
            assert(reads+writes==before);port.state=XDDX_AWAY;info->HideCursor(&scrn);assert(reads+writes==before);
            port.state=XDDX_ACTIVE;
            viaCursorExit(&scrn);viaCursorExit(&scrn);
            xddx_free(port.screens[0].cursor_bits);port.screens[0].cursor_bits=NULL;
            assert(!via.native_mono && !port.screens[0].cursor && live==baseline);
        }
        cleanup();
    }
    puts("OpenChrome 0.2.903 whole mono cursor: CLE266/KM400 registration, OOM, BO guards, literal positions/colours, foreign owner refusal, repeated cleanup PASS");
}
static void mono_failed_upload(void)
{
    for(unsigned cut=1;cut<=3;cut++) {
        setup(32);via.Chipset=VIA_CLE266;via.NoAccel=TRUE;
        if(cut==1)fail_write_at=writes+1;
        if(cut==1) {
            assert(!viaCursorInit(&scrn) && port.fault && via.native_mono && via.native_vt_failed);
        } else {
            assert(viaCursorInit(&scrn));
            unsigned char image[256];memset(image,0x6c,256);
            fail_write_at=writes+cut-1;
            port.screens[0].cursor->LoadCursorImage(&scrn,image);
            assert(port.fault && via.native_vt_failed && via.native_mono);
        }
        unsigned retained=live,before=reads+writes;
        struct via_mono_cursor *mono=via.native_mono;
        xddx_fault_clear(&port);viaCursorExit(&scrn);
        assert(live==retained && reads+writes==before && via.native_mono==mono);
        port.fault=NULL;via.native_vt_failed=FALSE;fail_write_at=0;
        cleanup();
    }
    puts("OpenChrome mono initialization and both upload-write failures retain all backing across fault clearing PASS");
}
static void mono_failed_storage(void)
{
    for(unsigned duplicate=0;duplicate<2;duplicate++) {
        setup(32);via.Chipset=VIA_CLE266;via.NoAccel=TRUE;
        if(!duplicate) {
            unsigned before=reads+writes;
            via.videoRambytes=1;
            assert(!viaCursorInit(&scrn) && reads+writes==before);
        } else {
            assert(viaCursorInit(&scrn));viaMonoCursorStore(&scrn);
            assert(!port.fault && via.native_mono->CursorImage && via.native_mono->image_valid);
            void *image=via.native_mono->CursorImage;unsigned held=live;
            viaMonoCursorStore(&scrn);
            assert(via.native_mono->CursorImage==image && live==held);
        }
        assert(port.fault && via.native_vt_failed && via.native_mono && via.native_mono->bo);
        unsigned retained=live,before=reads+writes;
        xddx_fault_clear(&port);viaCursorExit(&scrn);
        assert(live==retained && reads+writes==before && via.native_mono);
        port.fault=NULL;via.native_vt_failed=FALSE;via.videoRambytes=sizeof(fb);cleanup();
    }
    puts("OpenChrome mono invalid mapped extent and duplicate VT snapshot retain original storage without register traffic PASS");
}
static CARD8 panel_strap;
static CARD8 panel_crtc(vgaHWPtr hwp,CARD8 index)
{ (void)hwp;return index==0x3b?panel_strap:0; }
static void record_and_panel_lifetime(void)
{
    setup(32);unsigned baseline=live;
    for (unsigned cut=1;cut<=3;cut++) {
        ScrnInfoRec candidate={0};fail_at=allocations+cut;
        assert(!VIAGetRec(&candidate));fail_at=0;
        assert(!candidate.driverPrivate && live==baseline);
    }
    ScrnInfoRec candidate={0};assert(VIAGetRec(&candidate));
    unsigned before=allocations;assert(VIAGetRec(&candidate) && allocations==before);
    VIAPtr record=VIAPTR(&candidate);
    xddx_free(record->VideoRegs);xddx_free(record->pBIOSInfo);xddx_free(record);
    assert(live==baseline);

    assert(vgaHWGetHWRec(&scrn));VGAHWPTR(&scrn)->readCrtc=panel_crtc;
    baseline=live;xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
    panel_strap=0;via_lvds_init(&scrn);assert(!c->num_output && live==baseline);
    panel_strap=2;
    /* Panel, option table, output and name are all fallible. */
    for (unsigned cut=1;cut<=4;cut++) {
        fail_at=allocations+cut;via_lvds_init(&scrn);fail_at=0;
        assert(!c->num_output && live==baseline);
    }
    via_lvds_init(&scrn);assert(c->num_output==1 && via.numberFP==1);
    unsigned panel_live=live;
    via.Chipset=VIA_CLE266;via.NoAccel=TRUE;
    assert(viaCursorInit(&scrn));
    c->output[0]->crtc=c->crtc[1];c->crtc[1]->mode.VDisplay=480;
    ViaPanelInfoPtr panel=c->output[0]->driver_private;panel->Scale=TRUE;panel->NativeHeight=1024;
    port.screens[0].cursor->SetCursorPosition(&scrn,23,123);
    assert(cursor_register(VIA_REG_CURSOR_POS)==((23u<<16)|262u));
    panel->Scale=FALSE;
    port.screens[0].cursor->SetCursorPosition(&scrn,23,123);
    assert(cursor_register(VIA_REG_CURSOR_POS)==((23u<<16)|123u));
    panel->Scale=TRUE;c->crtc[1]->mode.VDisplay=0;
    unsigned reads_before=reads+writes,held=live;
    port.screens[0].cursor->SetCursorPosition(&scrn,23,123);
    assert(port.fault && via.native_vt_failed && reads+writes==reads_before);
    xddx_fault_clear(&port);viaCursorExit(&scrn);
    assert(via.native_mono && live==held && reads+writes==reads_before);
    port.fault=NULL;via.native_vt_failed=FALSE;
    c->output[0]->crtc=NULL;
    viaCursorExit(&scrn);assert(live==panel_live);
    xf86OutputDestroy(c->output[0]);assert(live==baseline+1);
    /* The shared configuration retains its compact output list until dispose. */
    xddx_free(c->output);c->output=NULL;assert(live==baseline);
    vgaHWFreeHWRec(&scrn);cleanup();
}
static unsigned resource_calls, modify_calls, mode_calls;
static Bool resources_fail, modify_fail, modes_fail_restore, mode_transport_fault;
static unsigned mode_fail_at;
static uint64_t scanout[2];
static Bool resources(ScreenPtr screen)
{ assert(screen==scrn.pScreen);resource_calls++;return !resources_fail; }
static Bool modify_header(PixmapPtr p,int w,int h,int depth,int bpp,int pitch,pointer pixels)
{
    modify_calls++;
    Bool ok=miModifyPixmapHeader(p,w,h,depth,bpp,pitch,pixels);
    return ok && !modify_fail; /* deliberately mutate even on failure */
}
static Bool mode_major(xf86CrtcPtr crtc,DisplayModePtr mode,Rotation r,int x,int y)
{
    (void)mode;(void)r;(void)x;(void)y;
    unsigned index=((drmmode_crtc_private_ptr)crtc->driver_private)->index;
    scanout[index]=via.drmmode.front_bo->offset;
    mode_calls++;
    if (mode_transport_fault)port.fault="fixture_transport_failure";
    return mode_calls!=mode_fail_at && !(modes_fail_restore && mode_calls>mode_fail_at);
}
static const xf86CrtcFuncsRec resize_crtc={.set_mode_major=mode_major};
static const xf86OutputFuncsRec resize_output={0};
static void shadow_block(int index,pointer data,pointer timeout,pointer mask)
{ (void)index;(void)data;(void)timeout;(void)mask; }
static Bool shadow_close(int index,ScreenPtr screen)
{ (void)index;(void)screen;return TRUE; }
static void shadow_frontend(unsigned bpp)
{
    setup(bpp);via.NoAccel=TRUE;via.shadowFB=TRUE;
    ScreenPtr screen=scrn.pScreen;
    scrn.virtualX=17;scrn.virtualY=9;
    via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,17,9,map_legacy_formats(bpp,scrn.depth),16,TTM_PL_FLAG_VRAM);
    struct buffer_object *front=via.drmmode.front_bo;assert(front);
    scrn.displayWidth=front->pitch/(bpp/8);
    assert(drm_bo_map(&scrn,front));
    assert(fbScreenInit(screen,NULL,17,9,96,96,scrn.displayWidth,bpp));
    screen->BlockHandler=shadow_block;screen->CloseScreen=shadow_close;
    screenInfo.screens[0]=screen;screenInfo.numScreens=1;
    assert(shadowSetup(screen));
    via.ShadowPtr=xddx_calloc(9,front->pitch);assert(via.ShadowPtr);
    via.CreateScreenResources=resources;screen->CreateScreenResources=VIACreateScreenResources;
    resources_fail=FALSE;assert(screen->CreateScreenResources(screen));
    assert(screen->pixmap.devPrivate.ptr==via.ShadowPtr && screen->pixmap.devKind==(int)front->pitch);
    for (unsigned y=0;y<9;y++) for (unsigned x=0;x<17*(bpp/8);x++)
        ((unsigned char *)via.ShadowPtr)[y*front->pitch+x]=(unsigned char)(y*31+x*13);
    BoxRec boxes[]={{0,0,17,1},{1,1,16,8},{0,8,17,9}};
    RegionRec region;REGION_NULL(screen,&region);
    for (unsigned i=0;i<3;i++) {
        RegionRec one;REGION_INIT(screen,&one,&boxes[i],1);REGION_UNION(screen,&region,&region,&one);REGION_UNINIT(screen,&one);
    }
    DamageDamageRegion(&screen->pixmap.drawable,&region);
    assert(xddx_shadow_flush(screen) && !port.fault);
    for (unsigned y=0;y<9;y++) for (unsigned x=0;x<17*(bpp/8);x++) {
        /* Packed shadow rounds each damaged interval out to FbBits. */
        unsigned begin=(bpp/8)&~3u,end=((16*(bpp/8)+3)&~3u);
        Bool copied=y==0 || y==8 || (x>=begin && x<end);
        assert(((unsigned char *)front->ptr)[y*front->pitch+x]==
            (copied?((unsigned char *)via.ShadowPtr)[y*front->pitch+x]:0xa5));
    }
    for (unsigned i=front->size;i<front->size+32;i++) assert(fb[front->offset+i]==0xa5);
    CARD32 size=99;
    assert(!viaShadowWindow(screen,9,0,0,&size,NULL) && !size);
    assert(!viaShadowWindow(screen,0,front->pitch,0,&size,NULL) && !size);
    assert(viaShadowWindow(screen,8,4,0,&size,NULL)==(unsigned char *)front->ptr+8*front->pitch+4);
    assert(size==front->pitch-4);
    /* A foreign 3D borrow retains damage and never copies into scanout. */
    DamageDamageRegion(&screen->pixmap.drawable,&region);
    unsigned char previous=((unsigned char *)front->ptr)[0];((unsigned char *)via.ShadowPtr)[0]^=0xff;
    port.state=XDDX_BORROWED_3D;
    assert(!xddx_shadow_flush(screen) && port.fault && ((unsigned char *)front->ptr)[0]==previous);
    port.state=XDDX_ACTIVE;port.fault=NULL;
    assert(xddx_shadow_flush(screen) && ((unsigned char *)front->ptr)[0]==((unsigned char *)via.ShadowPtr)[0]);
    REGION_UNINIT(screen,&region);
    shadowRemove(screen,&screen->pixmap);xddx_shadow_detach(screen);
    xddx_free(via.ShadowPtr);via.ShadowPtr=NULL;
    drm_bo_free(&scrn,front);via.drmmode.front_bo=NULL;
    xddx_objects_screen_fini(screen);cleanup();
}
static void screen_resources_and_resize(unsigned bpp)
{
    setup(bpp);via.NoAccel=TRUE;
    ScreenPtr screen=scrn.pScreen;
    unsigned baseline=live, initial_writes=writes;
    int saved_bpp=scrn.bitsPerPixel;scrn.bitsPerPixel=0;
    assert(!VIAScreenInit(0,screen,0,NULL));scrn.bitsPerPixel=saved_bpp;
    scrn.virtualY=32768;assert(!VIAScreenInit(0,screen,0,NULL));scrn.virtualY=200;
    assert(live==baseline && writes==initial_writes);

    via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,640,200,map_legacy_formats(bpp,scrn.depth),16,TTM_PL_FLAG_VRAM);
    assert(via.drmmode.front_bo && drm_bo_map(&scrn,via.drmmode.front_bo));
    assert(fbScreenInit(screen,NULL,640,200,96,96,640,bpp));
    via.CreateScreenResources=resources;screen->CreateScreenResources=VIACreateScreenResources;
    resource_calls=0;resources_fail=TRUE;
    assert(!screen->CreateScreenResources(screen));
    assert(screen->CreateScreenResources==VIACreateScreenResources && resource_calls==1);
    resources_fail=FALSE;assert(screen->CreateScreenResources(screen));
    assert(screen->pixmap.devPrivate.ptr==via.drmmode.front_bo->ptr);
    assert(screen->CreateScreenResources==VIACreateScreenResources && resource_calls==2);
    PixmapRec saved_root=screen->pixmap;
    screen->ModifyPixmapHeader=modify_header;modify_fail=TRUE;
    assert(!screen->CreateScreenResources(screen));modify_fail=FALSE;
    assert(!memcmp(&screen->pixmap,&saved_root,sizeof(saved_root)));
    struct buffer_object *front=via.drmmode.front_bo;
    via.drmmode.front_bo=NULL;assert(!screen->CreateScreenResources(screen));via.drmmode.front_bo=front;
    via.shadowFB=TRUE;assert(!screen->CreateScreenResources(screen));via.shadowFB=FALSE;
    via.CreateScreenResources=NULL;assert(!screen->CreateScreenResources(screen));
    assert(screen->CreateScreenResources==VIACreateScreenResources);via.CreateScreenResources=resources;

    xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
    DisplayModeRec desired={.Clock=12588,.HDisplay=640,.HSyncStart=656,.HSyncEnd=752,.HTotal=800,
        .VDisplay=200,.VSyncStart=210,.VSyncEnd=212,.VTotal=250};
    for (unsigned i=0;i<2;i++) {
        c->crtc[i]->funcs=&resize_crtc;c->crtc[i]->desiredMode=desired;c->crtc[i]->desiredRotation=RR_Rotate_0;
        xf86OutputPtr output=xf86OutputCreate(&scrn,&resize_output,i?"second":"first");assert(output);
        output->crtc=c->crtc[i];scanout[i]=front->offset;
    }
    screen->ModifyPixmapHeader=modify_header;
    baseline=live;PixmapRec saved_pixmap=screen->pixmap;DevUnion saved_private=scrn.pixmapPrivate;
    mode_calls=modify_calls=0;mode_fail_at=0;modes_fail_restore=mode_transport_fault=FALSE;
    assert(!via_xf86crtc_resize(&scrn,-1,200) && !via_xf86crtc_resize(&scrn,648,0));
    assert(!via_xf86crtc_resize(&scrn,32768,200) && !via_xf86crtc_resize(&scrn,600,200));
    assert(!mode_calls && !modify_calls && live==baseline);
    port.state=XDDX_BORROWED_3D;
    assert(!via_xf86crtc_resize(&scrn,648,200) && live==baseline && !mode_calls && !modify_calls);
    port.state=XDDX_ACTIVE;
    via.NoAccel=FALSE;engine_busy=TRUE;
    assert(!via_xf86crtc_resize(&scrn,648,200) && port.fault);
    assert(via.drmmode.front_bo==front && live==baseline && !mode_calls && !modify_calls);
    engine_busy=FALSE;via.NoAccel=TRUE;xddx_fault_clear(&port);
    assert(via.accel_quarantined);
    unsigned stopped_reads=reads;
    assert(!via_xf86crtc_resize(&scrn,648,200) && port.fault && reads==stopped_reads);
    /* Test-only stopped fake engine; production needs owner recovery. */
    via.accel_quarantined=FALSE;xddx_fault_clear(&port);
    /* A void sync return is insufficient: hardware can still report busy
     * on the postcondition read (also covers the MAXLOOP exit predicate). */
    via.NoAccel=FALSE;status_reads=0;busy_on_read=3;
    unsigned timeouts=port.engine_timeouts;
    assert(!via_xf86crtc_resize(&scrn,648,200) && port.fault);
    assert(status_reads==3 && port.engine_timeouts==timeouts+1);
    assert(via.drmmode.front_bo==front && live==baseline && !mode_calls && !modify_calls);
    busy_on_read=0;via.NoAccel=TRUE;xddx_fault_clear(&port);
    assert(via.accel_quarantined);via.accel_quarantined=FALSE;
    for (unsigned cut=1;cut<=2;cut++) {
        fail_at=allocations+cut;assert(!via_xf86crtc_resize(&scrn,648,200));fail_at=0;
        assert(via.drmmode.front_bo==front && live==baseline && !mode_calls && !modify_calls);
    }
    via.videoRambytes=1;assert(!via_xf86crtc_resize(&scrn,648,200));via.videoRambytes=sizeof(fb);
    assert(via.drmmode.front_bo==front && live==baseline && !mode_calls && !modify_calls);
    modify_fail=TRUE;assert(!via_xf86crtc_resize(&scrn,648,200));modify_fail=FALSE;
    assert(!memcmp(&screen->pixmap,&saved_pixmap,sizeof(saved_pixmap)) && !mode_calls);
    assert(via.drmmode.front_bo==front && live==baseline);
    mode_calls=0;mode_fail_at=2;assert(!via_xf86crtc_resize(&scrn,648,200));
    assert(mode_calls==4 && scanout[0]==front->offset && scanout[1]==front->offset);
    assert(via.drmmode.front_bo==front && live==baseline && !via.resize_retained_bo);
    assert(scrn.virtualX==640 && scrn.virtualY==200 && scrn.displayWidth==640);
    assert(screen->width==640 && screen->height==200 && via.Bpl==640*bpp/8);
    assert(!memcmp(&screen->pixmap,&saved_pixmap,sizeof(saved_pixmap)) && scrn.pixmapPrivate.ptr==saved_private.ptr);

    mode_calls=0;mode_fail_at=0;assert(via_xf86crtc_resize(&scrn,648,200));
    front=via.drmmode.front_bo;assert(front && live==baseline && mode_calls==2);
    assert(scanout[0]==front->offset && scanout[1]==front->offset);
    assert(scrn.virtualX==648 && scrn.displayWidth==(bpp==24?656:648));
    assert(via.Bpl==front->pitch && front->pitch%scrn.displayWidth==0);
    assert(screen->pixmap.devPrivate.ptr==front->ptr && screen->pixmap.devKind==front->pitch);
    assert(screen->width==648 && screen->height==200);
    unsigned before=allocations;assert(via_xf86crtc_resize(&scrn,648,200));assert(allocations==before);

    /* A failed hardware restore must retain the replacement and prevent
     * close/resize even after a caller clears the original access fault. */
    mode_calls=0;mode_fail_at=2;modes_fail_restore=TRUE;
    assert(!via_xf86crtc_resize(&scrn,656,200));modes_fail_restore=FALSE;
    assert(mode_calls==3 && via.resize_retained_bo && live==baseline+2 && port.fault);
    assert(via.drmmode.front_bo==front && screen->pixmap.devPrivate.ptr==front->ptr);
    xddx_fault_clear(&port);before=allocations;
    assert(!screen->CreateScreenResources(screen) && port.fault && allocations==before);
    xddx_fault_clear(&port);
    assert(!VIACloseScreen(0,screen) && port.fault && allocations==before && live==baseline+2);
    xddx_fault_clear(&port);assert(!via_xf86crtc_resize(&scrn,664,200) && port.fault && allocations==before);
    /* Test-only stopped device: the fake mode callback has no DMA/scanout.
     * Production may not do this without the owner's recovery proof. */
    drm_bo_free(&scrn,via.resize_retained_bo);via.resize_retained_bo=NULL;port.fault=NULL;
    mode_calls=0;mode_fail_at=0;mode_transport_fault=TRUE;
    assert(!via_xf86crtc_resize(&scrn,656,200));mode_transport_fault=FALSE;
    assert(mode_calls==1 && via.resize_retained_bo && live==baseline+2 && port.fault);
    assert(via.drmmode.front_bo==front && screen->pixmap.devPrivate.ptr==front->ptr);
    drm_bo_free(&scrn,via.resize_retained_bo);via.resize_retained_bo=NULL;port.fault=NULL;
    drm_bo_free(&scrn,front);via.drmmode.front_bo=NULL;
    while(c->num_output)xf86OutputDestroy(c->output[0]);
    cleanup();
}
static void check_black(struct buffer_object *bo)
{
    assert(bo && bo->offset+bo->size<sizeof(fb));
    const CARD16 *data=(const CARD16 *)(fb+bo->offset);
    for (unsigned i=0;i<bo->size/2;i++)assert(data[i]==0x0080);
    assert(fb[bo->offset+bo->size]==0xa5);
}
static void xv_surface_lifetime(void)
{
    const CARD32 formats[]={FOURCC_YUY2,FOURCC_RV15,FOURCC_RV16,FOURCC_RV32,FOURCC_YV12,FOURCC_I420};
    for (unsigned count=2;count<=3;count++)for(unsigned f=0;f<6;f++) {
        setup(32);via.ChipId=PCI_CHIP_VT3324;via.HWDiff.dwThreeHQVBuffer=count==3;
        viaPortPrivRec priv={0};unsigned baseline=live;
        swovRec before=via.swov;
        for (unsigned cut=1;cut<=4;cut++) {
            fail_at=allocations+cut;
            assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],32,16)==BadAlloc);fail_at=0;
            assert(live==baseline && !memcmp(&via.swov,&before,sizeof(before)) && !priv.FourCC);
            assert(!(via.VideoStatus&VIDEO_SWOV_SURFACE_CREATED));
        }
        /* SW map refusal, then HQV map refusal after successful SW setup. */
        via.videoRambytes=1;
        assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],32,16)==BadAlloc);
        assert(live==baseline && !memcmp(&via.swov,&before,sizeof(before)));
        unsigned sw_bytes=(f<3?2048:f==3?4096:1536);
        via.videoRambytes=sw_bytes;
        assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],32,16)==BadAlloc);
        via.videoRambytes=sizeof(fb);assert(live==baseline && !memcmp(&via.swov,&before,sizeof(before)));
        memset(fb,0xa5,sizeof(fb));
        assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],32,16)==Success);
        assert(via.swov.SWfbMem && via.swov.HQVMem && live==baseline+4);
        assert(via.swov.SWfbMem->size==sw_bytes);
        unsigned hqv_frame=(f==3?2048:1024);
        assert(via.swov.HQVMem->size==hqv_frame*count);
        /* The two BOs can be adjacent; check each filled byte separately. */
        const CARD16 *sw=(const CARD16 *)(fb+via.swov.SWfbMem->offset);
        for (unsigned i=0;i<sw_bytes/2;i++)assert(sw[i]==0x0080);
        check_black(via.swov.HQVMem);
        for (unsigned n=0;n<count;n++) {
            assert(via.swov.overlayRecordV1.dwHQVAddr[n]==via.swov.HQVMem->offset+n*hqv_frame);
            CARD32 reg;memcpy(&reg,registers+(n<2?HQV_DST_STARTADDR0+n*4:HQV_DST_STARTADDR2),4);
            assert(reg==via.swov.HQVMem->offset+n*hqv_frame);
        }
        if (f>=4) {
            assert(via.swov.SWDevice.dwSWCrPhysicalAddr[0]==via.swov.SWfbMem->offset+512);
            assert(via.swov.SWDevice.dwSWCbPhysicalAddr[0]==via.swov.SWfbMem->offset+640);
        }
        unsigned before_alloc=allocations;
        assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],32,16)==Success && allocations==before_alloc);
        assert(ViaSwovSurfaceCreate(&scrn,&priv,formats[f],64,16)==BadMatch && allocations==before_alloc);
        ViaSwovSurfaceDestroy(&scrn,&priv);ViaSwovSurfaceDestroy(&scrn,&priv);
        assert(live==baseline && !via.swov.SWfbMem && !via.swov.HQVMem && !priv.FourCC);
        assert(!(via.VideoStatus&(VIDEO_SWOV_SURFACE_CREATED|VIDEO_SWOV_ON)));
        cleanup();
    }
    setup(32);via.ChipId=PCI_CHIP_VT3324;viaPortPrivRec priv={0};unsigned baseline=live;
    swovRec before=via.swov;
    assert(ViaSwovSurfaceCreate(&scrn,&priv,0xdeadbeef,32,16)==BadMatch);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_XVMC,32,16)==BadMatch);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_YV12,31,16)==BadValue);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_I420,32,15)==BadValue);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_RV32,0,16)==BadValue);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_RV32,65535,65535)==BadValue);
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_YV12,65534,65534)==BadValue);
    assert(live==baseline && !memcmp(&via.swov,&before,sizeof(before)) && !priv.FourCC);
    assert(AddHQVSurface(&scrn,0,FOURCC_YUY2)==BadValue && AddHQVSurface(&scrn,4,FOURCC_YUY2)==BadValue);
    via.swov.SWDevice.gdwSWSrcWidth=32;via.swov.SWDevice.gdwSWSrcHeight=16;via.swov.SWDevice.dwPitch=64;
    assert(AddHQVSurface(&scrn,1,FOURCC_YUY2)==Success);check_black(via.swov.HQVMem);
    drm_bo_free(&scrn,via.swov.HQVMem);via.swov=before;
    /* Failure while publishing addresses keeps both BOs quarantined. */
    fail_write_at=writes+1;
    assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_YUY2,32,16)==BadAlloc);fail_write_at=0;
    assert(port.fault && via.xv_surface_quarantined && via.swov.SWfbMem && via.swov.HQVMem && live==baseline+4);
    xddx_fault_clear(&port);ViaSwovSurfaceDestroy(&scrn,&priv);assert(port.fault && live==baseline+4);
    xddx_fault_clear(&port);assert(!VIACloseScreen(0,scrn.pScreen) && port.fault && live==baseline+4);
    /* Only this fake, stopped device permits unconditional test cleanup. */
    drm_bo_free(&scrn,via.swov.SWfbMem);drm_bo_free(&scrn,via.swov.HQVMem);
    via.swov=before;via.xv_surface_quarantined=FALSE;port.fault=NULL;cleanup();
}
static void video_poll(unsigned offset, CARD32 busy, CARD32 done, unsigned count)
{
    video_offset=offset;video_busy=busy;video_done=done;video_busy_reads=count;video_reads=0;
}
static void video_clear_fault(void)
{
    /* Only this fixture's stopped device may discard quarantine. Clearing
     * the production server's fault alone is tested separately below. */
    port.fault=NULL;via.xv_surface_quarantined=FALSE;clock_step=1;
    fail_read_at=fail_write_at=0;video_offset=UINT_MAX;
}
extern void viaFlushPCI(ViaCommandBuffer *);
static void batch(const CARD32 *words,unsigned count)
{
    assert(count<=via.cb.bufSize);
    memcpy(via.cb.buf,words,count*sizeof(*words));
    via.cb.pos=count;via.cb.mode=2;via.cb.has3dState=TRUE;
    viaFlushPCI(&via.cb);
    assert(!via.cb.pos && !via.cb.mode && !via.cb.has3dState);
}
static void pci_batch_transport(void)
{
    setup(32);assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
    unsigned baseline=live;
    const CARD32 h1[]={0xf0000001,0x12,0xf0000000,0x34,0xf0000002,0x56};
    unsigned before=reads;video_write_count=0;batch(h1,6);
    assert(!port.fault && reads==before+4 && video_write_count==3);
    for (unsigned i=0;i<3;i++) {
        assert(video_writes[i].offset==(i==0?4:i==1?0:8));
        assert(video_writes[i].value==h1[2*i+1]);
    }
    /* Vertex data deliberately contains apparent packet headers. */
    const CARD32 h2[]={0xf210f110,0x10000,0x1234,0xf210f110,0,0xf210f110,0xf0000000,0xabcdef};
    before=reads;video_write_count=0;batch(h2,8);
    assert(!port.fault && reads==before && video_write_count==6);
    const unsigned offsets[]={0x43c,0x440,0x43c,0x440,0x440,0x440};
    const CARD32 values[]={0x10000,0x1234,0,0xf210f110,0xf0000000,0xabcdef};
    for (unsigned i=0;i<6;i++) {
        assert(video_writes[i].offset==offsets[i] && video_writes[i].value==values[i]);
    }
    const CARD32 invalid[][5]={{0xf210f110},{0xf0000000},{0x1234},
        {0xf0000001,0x12,0xf0000002},{0xf0000001,0x12,0x1234},
        {0xf210f110,0x10000,0x1234,0xf0000001}};
    const unsigned sizes[]={1,1,1,3,3,4};
    for (unsigned c=0;c<6;c++) {
        before=writes;batch(invalid[c],sizes[c]);
        assert(port.fault && via.accel_quarantined && writes==before && live==baseline);
        xddx_fault_clear(&port);batch(h1,6);
        assert(port.fault && writes==before);
        /* Stopped fake engine, no command was published. */
        port.fault=NULL;via.accel_quarantined=FALSE;
    }
    before=writes;via.cb.pos=via.cb.bufSize+1;viaFlushPCI(&via.cb);
    assert(port.fault && !via.cb.pos && writes==before);
    port.fault=NULL;via.accel_quarantined=FALSE;
    for (unsigned cut=1;cut<=3;cut++) {
        before=writes;video_write_count=0;fail_write_at=writes+cut;batch(h1,6);
        assert(port.fault && via.accel_quarantined && writes==before+cut && video_write_count==cut-1);
        assert(live==baseline && via.cb.buf && via.vq_bo && via.exa_sync_bo);
        fail_write_at=0;port.fault=NULL;via.accel_quarantined=FALSE;
    }
    for (unsigned cut=1;cut<=6;cut++) {
        before=writes;video_write_count=0;fail_write_at=writes+cut;batch(h2,8);
        assert(port.fault && via.accel_quarantined && writes==before+cut && video_write_count==cut-1);
        fail_write_at=0;port.fault=NULL;via.accel_quarantined=FALSE;
    }
    before=writes;fail_read_at=reads+1;batch(h1,6);
    assert(port.fault && via.accel_quarantined && writes==before);
    fail_read_at=0;port.fault=NULL;via.accel_quarantined=FALSE;
    clock_step=100001;video_poll(VIA_REG_STATUS,0,0,UINT_MAX);before=writes;
    batch(h1,6);assert(port.fault && via.accel_quarantined && writes==before);
    clock_step=1;port.fault=NULL;via.accel_quarantined=FALSE;video_offset=UINT_MAX;
    for (int state=XDDX_AWAY;state<=XDDX_BORROWED_3D;state++) {
        before=writes;port.state=state;batch(h1,6);assert(!port.fault && writes==before);
    }
    port.state=XDDX_ACTIVE;
    struct xddx_services missing=services;missing.physical_write=NULL;port.sv=&missing;before=writes;
    batch(h1,6);assert(port.fault && via.accel_quarantined && writes==before);
    port.sv=&services;port.fault=NULL;via.accel_quarantined=FALSE;
    viaExitAccel(scrn.pScreen);cleanup();
    puts("OpenChrome PCI batch transport: literal H1/H2/vertex traces, truncated/unknown/oversized packets, every write cut, failed waits and foreign-owner refusal PASS");
}
/* Observe the actual pending AGP WaitMarker while every resource is live.
 * No real AGP submission is admitted by this stopped-memory fixture. */
static void (*pending_wait)(ScreenPtr,int);
static unsigned pending_calls;
static void observe_pending_wait(ScreenPtr screen,int marker)
{
    assert(via.vq_bo && via.exa_sync_bo && via.markerBuf && via.cb.buf && via.exaDriverPtr);
    assert(port.current->exa==via.exaDriverPtr && via.exa_sync_bo->ptr==via.markerBuf);
    assert(via.exaDriverPtr->needsSync && marker==7);pending_calls++;
    pending_wait(screen,marker);
}
static void pending_exa_teardown(void)
{
    for(unsigned fail=0;fail<2;fail++) {
        setup(32);assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
        ExaDriverPtr exa=via.exaDriverPtr;unsigned baseline=live;
        struct buffer_object *vq=via.vq_bo,*sync=via.exa_sync_bo;
        void *command=via.cb.buf;
        pending_wait=exa->WaitMarker;exa->WaitMarker=observe_pending_wait;pending_calls=0;
        via.agpDMA=TRUE;via.lastMarkerRead=0;
        CARD32 value=fail?0:7;memcpy(via.markerBuf,&value,sizeof(value));
        exa->needsSync=TRUE;exa->lastMarker=7;
        if(fail)clock_step=100001;
        viaExitAccel(scrn.pScreen);
        assert(pending_calls==1);
        if(fail) {
            assert(port.fault && port.current->exa_sync_failed && exa->needsSync && via.accel_quarantined);
            assert(live==baseline && via.exaDriverPtr==exa && port.current->exa==exa);
            assert(via.vq_bo==vq && via.exa_sync_bo==sync && via.cb.buf==command);
            unsigned before=reads;xddx_fault_clear(&port);viaExitAccel(scrn.pScreen);
            assert(port.fault && reads==before && live==baseline && pending_calls==1);
            /* Only the fixture's stopped owner may retire retained backing. */
            via.accel_quarantined=FALSE;port.current->exa_sync_failed=false;
            exa->WaitMarker=pending_wait;exa->needsSync=FALSE;clock_step=1;port.fault=NULL;
            viaExitAccel(scrn.pScreen);
        }
        assert(!port.fault && !via.exaDriverPtr && !port.current->exa && !via.cb.buf);
        assert(!via.vq_bo && !via.exa_sync_bo && !via.markerBuf);cleanup();
    }
    setup(32);assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
    assert(viaNativeHandoffIdle(&scrn)==0);
    unsigned before=reads;ScrnInfoRec foreign={0};
    assert(viaNativeHandoffIdle(&foreign)==-22 && reads==before);
    port.state=XDDX_BORROWED_3D;assert(viaNativeHandoffIdle(&scrn)==-22 && reads==before);
    port.state=XDDX_AWAY;assert(viaNativeHandoffIdle(&scrn)==-22 && reads==before);
    port.state=XDDX_ACTIVE;clock_step=100001;engine_busy=TRUE;
    assert(viaNativeHandoffIdle(&scrn)==-110 && port.fault && via.accel_quarantined);
    via.accel_quarantined=FALSE;port.fault=NULL;clock_step=1;engine_busy=FALSE;
    viaExitAccel(scrn.pScreen);cleanup();
    puts("OpenChrome pending EXA teardown: real marker wait before any BO/command release, timeout retention across fault clearing, checked whole-idle adapter and foreign-owner refusal PASS");
}
static void close_stop_failures(void)
{
    for (unsigned stage=0;stage<2;stage++) {
        setup(32);
        via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
        assert(via.drmmode.front_bo && drm_bo_map(&scrn,via.drmmode.front_bo));
        assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
        viaPortPrivRec priv={0};
        if (!stage)assert(ViaSwovSurfaceCreate(&scrn,&priv,FOURCC_YUY2,32,16)==Success);
        unsigned baseline=live;
        for (int state=XDDX_AWAY;state<=XDDX_BORROWED_3D;state++) {
            port.state=state;unsigned before=reads+writes;
            assert(!VIACloseScreen(0,scrn.pScreen));
            assert(!port.fault && reads+writes==before && live==baseline);
        }
        port.state=XDDX_ACTIVE;
        if (!stage)fail_write_at=writes+1;
        else { video_commands_complete=TRUE;engine_busy=TRUE;clock_step=100001; }
        assert(!VIACloseScreen(0,scrn.pScreen) && port.fault && live==baseline);
        assert(via.drmmode.front_bo && via.drmmode.front_bo->ptr && via.MapBase);
        assert(via.cb.buf && via.vq_bo && via.exa_sync_bo && via.exaDriverPtr);
        assert(stage?via.accel_quarantined:via.xv_surface_quarantined);
        xddx_fault_clear(&port);unsigned before=reads+writes;
        assert(!VIACloseScreen(0,scrn.pScreen) && port.fault && live==baseline && reads+writes==before);
        /* The register model has no DMA or live scanout. Only its stopped
         * fixture may free these records without owner recovery. */
        fail_write_at=0;engine_busy=FALSE;clock_step=1;port.fault=NULL;
        via.accel_quarantined=via.xv_surface_quarantined=FALSE;
        viaExitAccel(scrn.pScreen);assert(!port.fault);
        drm_bo_free(&scrn,via.drmmode.front_bo);via.drmmode.front_bo=NULL;
        if (!stage) {
            drm_bo_free(&scrn,via.swov.SWfbMem);drm_bo_free(&scrn,via.swov.HQVMem);
            memset(&via.swov,0,sizeof(via.swov));
        }
        cleanup();
    }
    puts("OpenChrome native CloseScreen: foreign lease refusal and video/EXA stop cuts retain front, engine, video and maps after fault clear PASS");
}
static void accel_completion(void)
{
    const CARD32 old_bits[]={0x80,2,1};
    const CARD32 h5_bits[]={0x10,2,1,0x20,0x40,0x80,0x100,0x200,0x400,0x800,0x1000};
    for (int chip=VIA_CLE266;chip<VIA_LAST;chip++) {
        setup(32);via.Chipset=chip;
        assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
        unsigned baseline=live,initial_allocations=allocations;
        assert(!umsAccelInit(scrn.pScreen) && !viaInitExa(scrn.pScreen));
        assert(live==baseline && allocations==initial_allocations);
        Bool h5=chip==VIA_VX800 || chip==VIA_VX855 || chip==VIA_VX900;
        Bool no_queue=h5 || chip==VIA_P4M890 || chip==VIA_K8M890 || chip==VIA_P4M900;
        video_poll(VIA_REG_STATUS,0,0x20000,0);viaAccelSync(&scrn);
        assert(!port.fault && video_reads==(no_queue?1:2));
        const CARD32 *bits=h5?h5_bits:old_bits;
        unsigned count=h5?sizeof(h5_bits)/sizeof(*h5_bits):sizeof(old_bits)/sizeof(*old_bits);
        for (unsigned b=0;b<count;b++) {
            video_poll(VIA_REG_STATUS,0x20000|bits[b],0x20000,3);
            viaAccelSync(&scrn);assert(!port.fault && video_reads==4);
        }
        /* Queue is required only on the original default chipsets. */
        if (no_queue) {
            video_poll(VIA_REG_STATUS,0,0,0);viaAccelSync(&scrn);
            assert(!port.fault && video_reads==1);
        }
        for (int state=XDDX_AWAY;state<=XDDX_BORROWED_3D;state++) {
            port.state=state;unsigned before=reads;
            viaAccelSync(&scrn);viaExitAccel(scrn.pScreen);
            assert(reads==before && !port.fault && live==baseline && !via.accel_quarantined);
        }
        port.state=XDDX_ACTIVE;
        /* A cached PCI marker still waits for the complete engine. */
        video_poll(VIA_REG_STATUS,0x20000|bits[0],0x20000,3);
        via.exaDriverPtr->WaitMarker(scrn.pScreen,7);
        assert(!port.fault && video_reads==4);
        /* Deadline failure retains every BO, command buffer and EXA record. */
        unsigned timeouts=port.engine_timeouts;
        clock_step=100001;video_poll(VIA_REG_STATUS,0x20000|bits[0],0x20000,UINT_MAX);
        viaExitAccel(scrn.pScreen);
        assert(port.fault && via.accel_quarantined && port.engine_timeouts==timeouts+1);
        assert(video_reads<10 && live==baseline && via.cb.buf && via.exaDriverPtr);
        xddx_fault_clear(&port);unsigned before=reads;
        viaExitAccel(scrn.pScreen);
        assert(port.fault && reads==before && live==baseline);
        xddx_fault_clear(&port);
        assert(!umsAccelInit(scrn.pScreen) && !viaInitExa(scrn.pScreen));
        assert(live==baseline && allocations==initial_allocations);
        /* Only this stopped register model may discard quarantine. */
        via.accel_quarantined=FALSE;port.fault=NULL;clock_step=1;
        video_poll(VIA_REG_STATUS,0,0x20000,0);
        viaExitAccel(scrn.pScreen);assert(!port.fault);cleanup();
    }

    setup(32);assert(umsAccelInit(scrn.pScreen) && viaInitExa(scrn.pScreen));
    unsigned baseline=live, before=reads, timeouts=port.engine_timeouts;
    struct xddx_services missing=services;missing.now_us=NULL;port.sv=&missing;
    viaAccelSync(&scrn);
    assert(port.fault && via.accel_quarantined && reads==before && port.engine_timeouts==timeouts);
    port.sv=&services;via.accel_quarantined=FALSE;port.fault=NULL;
    missing=services;missing.physical_read=NULL;port.sv=&missing;viaAccelSync(&scrn);
    assert(port.fault && reads==before && live==baseline);
    port.sv=&services;via.accel_quarantined=FALSE;port.fault=NULL;
    port.driver=NULL;viaAccelSync(&scrn);
    assert(port.fault && reads==before && live==baseline);
    port.driver=&driver;via.accel_quarantined=FALSE;port.fault=NULL;
    fail_read_at=reads+1;viaAccelSync(&scrn);
    assert(port.fault && via.accel_quarantined && reads==before+1 && port.engine_timeouts==timeouts);
    fail_read_at=0;via.accel_quarantined=FALSE;port.fault=NULL;
    /* A stopped clock is bounded even without a listed supervisor wait. */
    const struct xddx_driver unlisted_driver={0};
    port.driver=&unlisted_driver;clock_step=0;video_poll(VIA_REG_STATUS,0,0,UINT_MAX);
    viaAccelSync(&scrn);
    assert(port.fault && via.accel_quarantined && video_reads==1000000 && port.engine_timeouts==timeouts+1);
    port.driver=&driver;clock_step=1;via.accel_quarantined=FALSE;port.fault=NULL;

    via.agpDMA=TRUE;
    const CARD32 completed[][3]={{0,7,7},{7,7,7},{0x7fffffffu,0,0},
        {0xffffffffu,0,0},{0,0x7fffffffu,0x7fffffffu},{0,0x1000000u,0x1000000u},
        {0x1000000u,0,0},{0x1000001u,0,0}};
    for (unsigned c=0;c<sizeof(completed)/sizeof(*completed);c++) {
        via.lastMarkerRead=completed[c][0];
        memcpy(via.markerBuf,&completed[c][2],sizeof(CARD32));
        before=reads;via.exaDriverPtr->WaitMarker(scrn.pScreen,(int)completed[c][1]);
        assert(!port.fault && reads==before);
        assert((CARD32)(via.lastMarkerRead-completed[c][1])<=(1u<<24));
    }
    /* Marker becomes visible during a clock callback: the polling load must
     * actually reload the BO rather than spin on the previous CPU value. */
    via.lastMarkerRead=0;CARD32 zero=0;memcpy(via.markerBuf,&zero,sizeof(zero));
    marker_ticks=0;marker_complete_at=5;marker_complete_value=9;
    via.exaDriverPtr->WaitMarker(scrn.pScreen,9);
    assert(!port.fault && via.lastMarkerRead==9 && marker_ticks>=5);marker_complete_at=0;
    /* Missing, partial, mismatched and unaligned mappings never load memory. */
    void *marker=via.markerBuf;struct buffer_object *sync=via.exa_sync_bo;
    for (unsigned cut=0;cut<5;cut++) {
        via.lastMarkerRead=0;
        if (cut==0)via.exa_sync_bo=NULL;
        if (cut==1)via.markerBuf=NULL;
        if (cut==2)sync->size=3;
        if (cut==3)sync->ptr=(char*)marker+4;
        if (cut==4)sync->ptr=via.markerBuf=(char*)marker+1;
        before=reads;via.exaDriverPtr->WaitMarker(scrn.pScreen,1);
        assert(port.fault && via.accel_quarantined && reads==before && live==baseline);
        via.exa_sync_bo=sync;sync->ptr=via.markerBuf=marker;sync->size=32;
        via.accel_quarantined=FALSE;port.fault=NULL;
    }
    for (unsigned stalled=0;stalled<2;stalled++) {
        clock_step=stalled?0:100001;via.lastMarkerRead=0;memcpy(marker,&zero,sizeof(zero));
        timeouts=port.engine_timeouts;marker_ticks=0;
        via.exaDriverPtr->WaitMarker(scrn.pScreen,1);
        assert(port.fault && via.accel_quarantined && port.engine_timeouts==timeouts+1);
        assert(marker_ticks==(stalled?1000001:6));
        assert(live==baseline);
        via.accel_quarantined=FALSE;port.fault=NULL;
    }
    /* Stopped fake engine cleanup, never a production recovery hook. */
    clock_step=1;via.agpDMA=FALSE;video_poll(VIA_REG_STATUS,0,0x20000,0);
    viaExitAccel(scrn.pScreen);cleanup();
    puts("OpenChrome EXA completion: 12 chipset predicates, deadlines, stalled clocks, transport cuts, marker wrap/reload/storage and retained teardown PASS");
}
static void xv_waits_and_register_buffer(void)
{
    setup(32);unsigned baseline=live;
    video_poll(V_COMPOSE_MODE,V1_COMMAND_FIRE|V3_COMMAND_FIRE,0,3);
    assert(viaWaitVideoCommandFire(&via) && video_reads==4);
    via.ChipId=PCI_CHIP_VT3259;via.swov.gdwVideoFlagSW=0;
    video_poll(HQV_CONTROL+PRO_HQV1_OFFSET,0,HQV_FLIP_STATUS,2);
    assert(viaWaitHQVFlip(&via) && video_reads==3);
    via.VideoEngine=VIDEO_ENGINE_CME;
    video_poll(HQV_CONTROL+PRO_HQV1_OFFSET,HQV_SUBPIC_FLIP,0,2);
    assert(viaWaitHQVFlip(&via) && video_reads==3);
    via.swov.MPEG_ON=TRUE;
    video_poll(HQV_CONTROL+PRO_HQV1_OFFSET,HQV_SW_FLIP,0,2);
    assert(viaWaitHQVDone(&via) && video_reads==3);
    via.swov.gdwVideoFlagSW=VIDEO_1_INUSE;
    video_poll(HQV_CONTROL,HQV_FLIP_STATUS,0,2);video_write_count=0;
    assert(viaWaitHQVFlipClear(&via,0x1234) && video_reads==3 && video_write_count==3);
    assert(video_writes[0].offset==HQV_CONTROL && video_writes[0].value==0x1234);
    for (unsigned i=1;i<3;i++) assert(video_writes[i].value==HQV_FLIP_STATUS);
    video_poll(V_FLAGS,VBI_STATUS,0,2);assert(viaWaitVBI(&via) && video_reads==3);

    /* All original bounded and previously unbounded predicates fail closed. */
    for (unsigned test=0;test<8;test++) {
        via.VideoEngine=0;video_write_count=0;clock_step=1;
        unsigned timeouts=port.engine_timeouts;
        Bool result=TRUE;
        switch(test) {
        case 0: video_poll(V_COMPOSE_MODE,V1_COMMAND_FIRE,0,UINT_MAX);
            result=viaWaitVideoCommandFire(&via);break;
        case 1: video_poll(HQV_CONTROL,0,HQV_FLIP_STATUS,UINT_MAX);
            result=viaWaitHQVFlip(&via);break;
        case 2: via.VideoEngine=VIDEO_ENGINE_CME;video_poll(HQV_CONTROL,HQV_SUBPIC_FLIP,0,UINT_MAX);
            result=viaWaitHQVFlip(&via);break;
        case 3: video_poll(HQV_CONTROL,HQV_FLIP_STATUS,0,UINT_MAX);
            result=viaWaitHQVFlipClear(&via,HQV_FLIP_STATUS);break;
        case 4: video_poll(V_FLAGS,VBI_STATUS,0,UINT_MAX);result=viaWaitVBI(&via);break;
        case 5: video_poll(HQV_CONTROL,HQV_SW_FLIP,0,UINT_MAX);result=viaWaitHQVDone(&via);break;
        case 6: video_poll(HQV_CONTROL,0,HQV_IDLE,UINT_MAX);
            result=viaNativeVideoWait(&via,HQV_CONTROL,HQV_IDLE,HQV_IDLE,0,50000,TRUE);break;
        case 7: video_commands_complete=TRUE;video_poll(HQV_CONTROL,HQV_SW_FLIP,HQV_IDLE,UINT_MAX);
            result=viaWaitVideoStopped(&via,VIDEO_HQV_INUSE);break;
        }
        assert(!result && port.fault && port.engine_timeouts==timeouts+1 && video_reads==50000);
        video_clear_fault();
    }
    /* The absolute budget survives retry writes; a stalled clock is bounded
     * by the attempts above. The shorter original init handshake is 50. */
    clock_step=100000;video_poll(HQV_CONTROL,HQV_FLIP_STATUS,0,UINT_MAX);
    assert(!viaWaitHQVFlipClear(&via,0) && port.fault && video_reads<10);
    video_clear_fault();video_poll(HQV_CONTROL,0,HQV_FLIP_STATUS,UINT_MAX);
    assert(!viaNativeVideoWait(&via,HQV_CONTROL,HQV_FLIP_STATUS,HQV_FLIP_STATUS,
        HQV_SW_FLIP|HQV_FLIP_STATUS,50,FALSE) && video_reads==50);video_clear_fault();
    fail_read_at=reads+1;video_poll(HQV_CONTROL,0,HQV_IDLE,0);
    assert(!viaNativeVideoWait(&via,HQV_CONTROL,HQV_IDLE,HQV_IDLE,0,10,FALSE) && port.fault);
    video_clear_fault();fail_write_at=writes+1;
    assert(!viaWaitHQVFlipClear(&via,0) && port.fault);video_clear_fault();
    unsigned r=reads,w=writes;
    port.state=XDDX_BORROWED_3D;assert(!viaWaitVBI(&via) && reads==r && writes==w && !port.fault);
    port.state=XDDX_AWAY;assert(!viaWaitVBI(&via) && reads==r && writes==w && !port.fault);
    port.state=XDDX_ACTIVE;
    struct xddx_services missing=services;missing.now_us=NULL;port.sv=&missing;
    assert(!viaWaitVBI(&via) && port.fault && reads==r);port.sv=&services;video_clear_fault();
    missing=services;missing.delay_us=NULL;port.sv=&missing;
    assert(!viaNativeVideoWait(&via,HQV_CONTROL,HQV_IDLE,HQV_IDLE,0,10,TRUE) && port.fault && reads==r);
    port.sv=&services;video_clear_fault();

    fail_at=allocations+1;assert(!ResetVidRegBuffer(&via) && port.fault && !via.VidRegBuffer && live==baseline);
    fail_at=0;video_clear_fault();assert(ResetVidRegBuffer(&via) && live==baseline+1);
    video_commands_complete=TRUE;video_write_count=0;
    for (unsigned i=0;i<51;i++) SaveVideoRegister(&via,0x200+4*i,0x12340000+i);
    assert(!port.fault && video_write_count==50 && via.VidRegCursor==2);
    for (unsigned i=0;i<50;i++) assert(video_writes[i].offset==0x200+4*i && video_writes[i].value==0x12340000+i);
    assert(FlushVidRegBuffer(&via) && video_write_count==51 && video_writes[50].offset==0x2c8);
    assert(ResetVidRegBuffer(&via));SaveVideoRegister(&via,V1_CONTROL,1);SaveVideoRegister(&via,V3_CONTROL,2);
    fail_write_at=writes+1;w=writes;assert(!FlushVidRegBuffer(&via) && writes==w+1 && port.fault);
    video_clear_fault();via.VidRegCursor=1;
    assert(!FlushVidRegBuffer(&via) && port.fault);video_clear_fault();via.VidRegCursor=102;
    SaveVideoRegister(&via,V1_CONTROL,1);assert(port.fault);video_clear_fault();
    xddx_free(via.VidRegBuffer);via.VidRegBuffer=NULL;via.VidRegCursor=0;cleanup();
}
static void xv_adaptor_and_vt_lifetime(void)
{
    for (unsigned cut=1;cut<=6;cut++) {
        setup(32);unsigned baseline=live;
        XF86VideoAdaptorPtr *list=(void *)1;
        fail_at=allocations+cut;assert(!viaSetupAdaptors(scrn.pScreen,&list));fail_at=0;
        assert(!list && !via.xv_adaptors[0] && !via.xv_all_adaptors && !port.fault);
        assert(live==baseline+5); /* five surviving server-owned atoms */
        cleanup();
    }
    setup(32);video_commands_complete=TRUE;
    viaInitVideo(scrn.pScreen);assert(via.xv_adaptors[0] && via.xv_all_adaptors && !port.fault);
    viaExitVideo(&scrn);assert(!via.xv_adaptors[0] && !via.xv_all_adaptors && !via.VidRegBuffer && !port.fault);
    unsigned baseline=live; /* Server-owned atoms survive a screen generation. */
    for (unsigned cut=1;cut<=4;cut++) {
        fail_at=allocations+cut;viaInitVideo(scrn.pScreen);fail_at=0;
        assert(!via.xv_adaptors[0] && !via.xv_all_adaptors && live==baseline && !port.fault);
    }
    for (unsigned gen=0;gen<3;gen++) {
        viaInitVideo(scrn.pScreen);unsigned active=live;
        assert(via.xv_adaptors[0] && via.xv_all_adaptors && !port.fault);
        viaInitVideo(scrn.pScreen);assert(live==active); /* no overwrite/leak */
        viaExitVideo(&scrn);viaExitVideo(&scrn);
        assert(live==baseline && !via.xv_adaptors[0] && !via.xv_all_adaptors && !via.VidRegBuffer);
    }
    video_via_regs saved,expected;via.VideoRegs=&saved;video_commands_complete=FALSE;
    for (unsigned i=0;i<sizeof(expected)/4;i++) ((CARD32 *)&expected)[i]=0x10203040+i;
    memcpy(registers+0x200,&expected,sizeof(expected));viaSaveVideo(&scrn);
    assert(via.video_regs_valid && !port.fault && !memcmp(&saved,&expected,sizeof(saved)));
    assert(via.dwV1==expected.video1_ctl && via.dwV3==expected.video3_ctl);
    video_write_count=0;viaRestoreVideo(&scrn);
    assert(!port.fault && video_write_count>50 && video_writes[0].offset==0x208);
    assert(video_writes[video_write_count-1].offset==0x298 && video_writes[video_write_count-1].value==V3_COMMAND_FIRE);
    assert(video_writes[video_write_count-2].offset==0x298 && video_writes[video_write_count-2].value==V1_COMMAND_FIRE);
    via.ChipId=PCI_CHIP_VT3314;video_write_count=0;viaRestoreVideo(&scrn);assert(!port.fault);
    for (unsigned i=0;i<video_write_count;i++) assert(video_writes[i].offset!=V1_CONTROL);
    via.video_regs_valid=FALSE;unsigned w=writes;viaRestoreVideo(&scrn);assert(port.fault && writes==w);
    video_clear_fault();fail_read_at=reads+2;viaSaveVideo(&scrn);
    assert(port.fault && !via.video_regs_valid);video_clear_fault();
    viaSaveVideo(&scrn);assert(via.video_regs_valid && !port.fault);
    fail_write_at=writes+2;viaRestoreVideo(&scrn);assert(port.fault);video_clear_fault();

    /* Failed disable/drain retains both surfaces AND their adaptor records.
     * Fault clear alone cannot authorize a destroy or a generation restart. */
    video_commands_complete=TRUE;viaInitVideo(scrn.pScreen);
    viaPortPrivPtr priv=via.xv_adaptors[0]->pPortPrivates[0].ptr;
    assert(ViaSwovSurfaceCreate(&scrn,priv,FOURCC_YUY2,32,16)==Success);
    unsigned active=live;fail_write_at=writes+1;viaStopVideo(&scrn,priv,TRUE);
    assert(port.fault && via.xv_surface_quarantined && live==active+1); /* CPU command buffer retained */
    active=live;viaExitVideo(&scrn);assert(live==active && via.xv_adaptors[0] && via.swov.SWfbMem && via.swov.HQVMem);
    xddx_fault_clear(&port);viaExitVideo(&scrn);assert(port.fault && live==active && via.xv_adaptors[0]);
    /* Fixture-only stopped-device disposal. */
    video_clear_fault();drm_bo_free(&scrn,via.swov.SWfbMem);drm_bo_free(&scrn,via.swov.HQVMem);
    via.swov.SWfbMem=via.swov.HQVMem=NULL;priv->FourCC=0;via.VideoStatus=0;
    video_poll(HQV_CONTROL,0,HQV_IDLE,0);
    viaExitVideo(&scrn);assert(!port.fault && live==baseline);via.VideoRegs=NULL;cleanup();
}
static void vt_entry_transaction(void)
{
    setup(32);via.NoAccel=TRUE;
    video_via_regs saved;via.VideoRegs=&saved;
    assert(vgaHWGetHWRec(&scrn));
    vgaHWPtr hw=VGAHWPTR(&scrn);hw->IOBase=0x3d0;
    static unsigned char vga_memory[65536];
    hw->Base=vga_memory;
    /* A disabled CRTC still participates in the actual firmware save and
     * restore. No fabricated output or mode-programming callback is used. */
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn);
    for(int i=0;i<config->num_crtc;i++)config->crtc[i]->enabled=FALSE;
    seq_regs[0x15]=0x74;crtc_regs[0x34]=0xa3;
    assert(VIAEnterVT_internal(&scrn,1) && !via.native_vt_entering && !port.fault);
    assert(via.SavedReg.SR[0x15]==0x74 && via.SavedReg.CR[0x34]==0xa3);
    seq_regs[0x15]=0x17;crtc_regs[0x34]=0x39;
    scrn.vtSema=TRUE;VIALeaveVT(0,0);
    assert(!scrn.vtSema && !port.fault && via.video_regs_valid);
    assert(seq_regs[0x15]==0x74 && crtc_regs[0x34]==0xa3);
    port.state=XDDX_AWAY;
    assert(VIAEnterVT(0,0) && !via.native_vt_entering && !port.fault);
    unsigned before=reads+writes;
    viaRestoreVideo(&scrn);assert(reads+writes==before && !port.fault);
    /* No exported entry may open this scope while 3D owns the device. */
    port.state=XDDX_BORROWED_3D;
    assert(!VIAEnterVT(0,0) && !via.native_vt_entering && reads+writes==before);
    port.state=XDDX_ACTIVE;scrn.vtSema=TRUE;
    fail_read_at=reads+1;VIALeaveVT(0,0);
    assert(port.fault && scrn.vtSema && !via.video_regs_valid && via.native_vt_failed);
    before=reads+writes;
    assert(!VIAEnterVT(0,0) && !via.native_vt_entering && reads+writes==before);
    xddx_fault_clear(&port);
    assert(!VIAEnterVT(0,0) && port.fault && reads+writes==before && via.native_vt_failed);
    /* Only the stopped register model can clear a retained failure. */
    port.fault=NULL;fail_read_at=0;via.VideoRegs=NULL;via.native_vt_failed=FALSE;
    vgaHWFreeHWRec(&scrn);cleanup();
    puts("OpenChrome actual UMS EnterVT/LeaveVT: original IGA firmware registers, owned AWAY video restore, closed scope, foreign lease and failed-save VT retention PASS");
}
static void mono_vt_transaction(void)
{
    for(unsigned failure=0;failure<8;failure++) {
        setup(32);via.NoAccel=TRUE;via.Chipset=VIA_CLE266;
        DisplayModeRec mode={.HDisplay=640,.VDisplay=480};scrn.currentMode=&mode;
        video_via_regs video;via.VideoRegs=&video;
        assert(vgaHWGetHWRec(&scrn));vgaHWPtr hw=VGAHWPTR(&scrn);hw->IOBase=0x3d0;
        static unsigned char vga_memory[65536];hw->Base=vga_memory;
        xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn);
        for(int i=0;i<config->num_crtc;i++)config->crtc[i]->enabled=FALSE;
        assert(VIAEnterVT_internal(&scrn,1));assert(viaCursorInit(&scrn));
        struct via_mono_cursor *mono=via.native_mono;
        memset(fb+mono->CursorStart,0x39,4096);
        mono->CursorInfoRec->SetCursorColors(&scrn,0x123456,0xabcdef);
        mono->CursorInfoRec->ShowCursor(&scrn);
        unsigned baseline=live;
        if(failure==1)fail_at=allocations+1; /* saved-image allocation */
        if(failure>=2 && failure<=4)fail_read_at=reads+sizeof(video_via_regs)/4+failure+1;
        VIALeaveVT(0,0);
        if(failure>=1 && failure<=4) {
            assert(port.fault && via.native_vt_failed && scrn.vtSema && via.native_mono==mono);
            assert(!mono->image_valid && live==baseline+(failure>=2));
        } else {
            assert(!port.fault && !scrn.vtSema && mono->CursorImage && mono->image_valid);
            memset(fb+mono->CursorStart,0x71,4096);
            memset(registers+VIA_REG_CURSOR_MODE,0,20);
            port.state=XDDX_AWAY;
            if(failure>=5)fail_write_at=writes+failure-4;
            Bool ok=VIAEnterVT(0,0);
            if(failure>=5)assert(!ok && via.native_vt_failed && mono->CursorImage && live==baseline+1);
            else {
                assert(ok && !port.fault && !mono->CursorImage && live==baseline);
                for(unsigned n=0;n<4096;n++)assert(fb[mono->CursorStart+n]==0x39);
                assert(cursor_register(VIA_REG_CURSOR_FG)==0xabcdef);
                assert(cursor_register(VIA_REG_CURSOR_BG)==0x123456);
                assert(cursor_register(VIA_REG_CURSOR_MODE)==(mono->CursorStart|3u));
            }
        }
        if(failure) {
            unsigned retained=live,before=reads+writes;
            xddx_fault_clear(&port);viaCursorExit(&scrn);
            assert(live==retained && reads+writes==before && via.native_mono==mono);
        }
        /* Only the stopped register model can dispose retained resources. */
        port.fault=NULL;port.state=XDDX_ACTIVE;via.native_vt_failed=FALSE;
        fail_at=fail_read_at=fail_write_at=0;via.VideoRegs=NULL;
        vgaHWFreeHWRec(&scrn);cleanup();
    }
    puts("OpenChrome actual mono EnterVT/LeaveVT: full 4 KiB image/colour/mode restore; save OOM/read and restore-write failures retain storage and quarantine PASS");
}
static void mono_close_transaction(void)
{
    setup(32);via.NoAccel=TRUE;via.Chipset=VIA_CLE266;video_commands_complete=TRUE;
    DisplayModeRec mode={.HDisplay=640,.VDisplay=480};scrn.currentMode=&mode;
    video_via_regs video;via.VideoRegs=&video;
    assert(vgaHWGetHWRec(&scrn));vgaHWPtr hw=VGAHWPTR(&scrn);hw->IOBase=0x3d0;
    static unsigned char vga_memory[65536];hw->Base=vga_memory;
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn);
    for(int i=0;i<config->num_crtc;i++)config->crtc[i]->enabled=FALSE;
    assert(VIAEnterVT_internal(&scrn,1));
    unsigned baseline=live;
    via.drmmode.front_bo=drm_bo_alloc_surface(&scrn,640,200,DRM_FORMAT_XRGB8888,16,TTM_PL_FLAG_VRAM);
    assert(via.drmmode.front_bo && viaCursorInit(&scrn));
    via.CloseScreen=shadow_close;
    assert(VIACloseScreen(0,scrn.pScreen));
    assert(!port.fault && !via.native_mono && !via.drmmode.front_bo && !scrn.vtSema && live==baseline);
    via.VideoRegs=NULL;vgaHWFreeHWRec(&scrn);cleanup();
    puts("OpenChrome actual UMS CloseScreen retires mono record/image/BO and front BO after original LeaveVT PASS");
}
static int put_image(viaPortPrivPtr priv, int format, unsigned char *data,
                     RegionPtr clip, DrawablePtr draw, short width, short height)
{
    return viaPutImage(&scrn,0,0,0,0,width,height,width,height,
        format,data,width,height,TRUE,clip,priv,draw);
}
static void xv_copy_flip_and_update(void)
{
    const CARD32 formats[]={FOURCC_YUY2,FOURCC_RV15,FOURCC_RV16,FOURCC_RV32,FOURCC_YV12,FOURCC_I420};
    for (unsigned engine=VIDEO_ENGINE_CLE;engine<=VIDEO_ENGINE_CME;engine++) for (unsigned f=0;f<6;f++) {
        setup(32);via.ChipId=PCI_CHIP_VT3324;via.VideoEngine=engine;
        VIAVidHWDiffInit(&scrn);via.disableXvBWCheck=TRUE;video_commands_complete=TRUE;
        DisplayModeRec mode={.HDisplay=640,.VDisplay=200};scrn.currentMode=&mode;
        xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
        c->crtc[0]->mode=c->crtc[0]->desiredMode=mode;c->crtc[1]->enabled=FALSE;
        assert(vgaHWGetHWRec(&scrn));
        viaInitVideo(scrn.pScreen);assert(via.xv_adaptors[0] && !port.fault);
        viaPortPrivPtr priv=via.xv_adaptors[0]->pPortPrivates[0].ptr;priv->autoPaint=FALSE;
        video_poll(HQV_CONTROL,0,HQV_IDLE|HQV_FLIP_STATUS,0);
        RegionRec clip={0};DrawableRec draw={.type=DRAWABLE_PIXMAP};
        unsigned char source[32*16*4];
        for (unsigned i=0;i<sizeof(source);i++) source[i]=(i*37+i/31)&255;
        unsigned active=live;
        assert(put_image(priv,formats[f],source,&clip,&draw,32,16)==Success && !port.fault);
        assert(via.swov.SWfbMem && via.swov.HQVMem && via.VideoStatus&VIDEO_SWOV_ON);
        assert(!memcmp(via.swov.SWDevice.lpSWOverlaySurface[0],source,32*16));
        video_write_count=0;Flip(&via,priv,formats[f],1);
        assert(!port.fault && video_writes[0].offset==0x3d4 &&
            video_writes[0].value==via.swov.SWDevice.dwSWPhysicalAddr[1]);
        assert(video_write_count==(f>=4?(engine==VIDEO_ENGINE_CME?3:4):2));
        if (f>=4) {
            assert(video_writes[1].offset==0x3d8 && video_writes[1].value==
                (engine==VIDEO_ENGINE_CME?via.swov.SWDevice.dwSWCrPhysicalAddr[1]:via.swov.SWDevice.dwSWCbPhysicalAddr[1]));
            if (engine==VIDEO_ENGINE_CLE)
                assert(video_writes[2].offset==0x3dc && video_writes[2].value==via.swov.SWDevice.dwSWCrPhysicalAddr[1]);
        }
        assert(video_writes[video_write_count-1].offset==0x3d0);
        unsigned current=live;
        assert(put_image(priv,formats[f],source,&clip,&draw,32,16)==Success && live==current);
        /* The source rectangle changes the driver's live SWDevice fields,
         * never the immutable allocation geometry used for BO reuse. */
        via.swov.SWDevice.gdwSWSrcWidth=16;
        assert(ViaSwovSurfaceCreate(&scrn,priv,formats[f],32,16)==Success);
        assert(put_image(priv,formats[f],source,&clip,&draw,16,16)==Success && !port.fault);
        assert(via.swov.overlayRecordV1.dwV1OriWidth==16);
        assert(put_image(priv,formats[f],NULL,&clip,&draw,16,16)==BadValue);
        assert(put_image(priv,formats[f],source,&clip,&draw,0,16)==BadValue);
        assert(put_image(priv,0xdeadbeef,source,&clip,&draw,16,16)==BadMatch);
        if (f>=4) assert(put_image(priv,formats[f],source,&clip,&draw,15,16)==BadValue);
        /* A failed actual update must return failure even when the register
         * model offers a loop-ending value after the access fault. */
        priv->old_drw_w=0;fail_read_at=reads+2;
        assert(put_image(priv,formats[f],source,&clip,&draw,16,16)==BadAlloc && port.fault);
        assert(via.xv_surface_quarantined && via.swov.SWfbMem && via.swov.HQVMem);
        current=live;xddx_fault_clear(&port);viaStopVideo(&scrn,priv,TRUE);assert(port.fault && live==current);
        video_clear_fault();video_poll(HQV_CONTROL,0,HQV_IDLE|HQV_FLIP_STATUS,0);
        viaStopVideo(&scrn,priv,TRUE);
        assert(!port.fault && !via.swov.SWfbMem && !via.swov.HQVMem && live==active+1);
        viaExitVideo(&scrn);vgaHWFreeHWRec(&scrn);cleanup();
    }
}
int main(void)
{
    bo_formats();acceleration_lifetime();accel_completion();pci_batch_transport();pending_exa_teardown();close_stop_failures();cursor_lifetime();record_and_panel_lifetime();
    screen_resources_and_resize(24);screen_resources_and_resize(32);
    shadow_frontend(8);shadow_frontend(16);shadow_frontend(24);shadow_frontend(32);
    xv_surface_lifetime();
    xv_waits_and_register_buffer();xv_adaptor_and_vt_lifetime();
    vt_entry_transaction();mono_cursor_lifetime();mono_failed_upload();mono_failed_storage();mono_vt_transaction();mono_close_transaction();
    xv_copy_flip_and_update();
    puts("OpenChrome release BO/engine/cursor: formats/alignment/overflow/OOM, disjoint front/VQ/sync/cursor storage, repeated cleanup and real IGA uploads PASS");
    puts("OpenChrome native screen resources: chained failure/retry, RGB888 whole-pixel pitch, two-CRTC resize rollback and failed-restore retention PASS");
    puts("OpenChrome Xv surfaces: six FOURCCs, 1/2/3 HQV buffers, bounded fills/planes, OOM/map/size/format failures, rollback, idempotent destroy and publish-fault quarantine PASS");
    puts("OpenChrome checked video transport: HQV/VBI/command predicates, retries, attempt/time limits, fault/3D/VT refusal, register-buffer/atom/port/list OOM, adaptor generations, VT registers, CLE/CME six-format copy/flip/update and stop-fault quarantine PASS");
}
