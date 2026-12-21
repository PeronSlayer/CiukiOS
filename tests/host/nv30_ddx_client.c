/* The actual DDX/server/libdrm, on nv30_port_test's bound nouveau model.
 * Compiled into a private relocatable object so the Gallium client's
 * libdrm globals cannot collide. SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_accel.h"
#include "xddx_drm.h"
#include "xddx_dri.h"
#include "xddx_events.h"
#include "xddx_xv.h"
#include "dri2.h"
#include "picturestr.h"
#include "nouveau_port.h"
#include "drm_linux.h"
#include "nv30_ddx_client.h"
#include "nv61.h"
#include "linuxdrm.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"nouveau DDX model: line %u: %s (fault %s)\n",__LINE__,#c,port?nouveau_ddx_fault(port):"closed");return -1;} } while(0)
#include "nouveau_ddx_rotation.h"
static int map_absent(void *ctx,enum xddx_map_kind k,uint64_t phys,uint32_t bytes,void **out)
{ (void)ctx;(void)k;(void)phys;(void)bytes;*out=NULL;return -95; }
static void unmap_absent(void *ctx,enum xddx_map_kind k,void *p,uint32_t bytes)
{ (void)ctx;(void)k;(void)p;(void)bytes; }
static uint32_t read_absent(void *ctx,uint32_t o,unsigned w) { (void)ctx;(void)o;(void)w;abort(); }
static void write_absent(void *ctx,uint32_t o,unsigned w,uint32_t v) { (void)ctx;(void)o;(void)w;(void)v;abort(); }
static uint8_t in_absent(void *ctx,uint16_t port) { (void)ctx;(void)port;abort(); }
static void out_absent(void *ctx,uint16_t port,uint8_t value) { (void)ctx;(void)port;(void)value;abort(); }
static void delay(void *ctx,unsigned us) { (void)ctx;(void)us; }
static uint64_t clock_us(void *ctx) { (void)ctx;static uint64_t ticks;return ++ticks; }
static void *allocate(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void release(void *ctx,void *p,size_t bytes) { (void)ctx;(void)bytes;free(p); }
static void message(void *ctx,const char *format,va_list args) { (void)ctx;vfprintf(stderr,format,args); }
static int stopped(void *ctx) { return nv61_smoke(ctx); }
static int verify_pixel(PixmapPtr pix,int x,int y,uint32_t value)
{
    void *saved;
    if(xddx_exa_prepare_cpu(pix,EXA_PREPARE_SRC,&saved))return -1;
    unsigned cpp=pix->drawable.bitsPerPixel/8;
    uint32_t got=0;memcpy(&got,(char*)pix->devPrivate.ptr+y*pix->devKind+x*cpp,cpp);
    xddx_exa_finish_cpu(pix,EXA_PREPARE_SRC,saved);
    uint32_t mask=pix->drawable.depth==32?~0u:(1u<<pix->drawable.depth)-1;
    return (got&mask)==(value&mask)?0:-1;
}
static int verify_gray(PixmapPtr pix,int x,int y)
{
    void *saved;
    if(xddx_exa_prepare_cpu(pix,EXA_PREPARE_SRC,&saved))return -1;
    uint32_t v;memcpy(&v,(char*)pix->devPrivate.ptr+y*pix->devKind+x*4,4);
    xddx_exa_finish_cpu(pix,EXA_PREPARE_SRC,saved);
    for(unsigned k=0;k<3;k++){int c=(v>>(8*k))&255;if(c<127||c>133){fprintf(stderr,"Xv gray pixel %08x\n",v);return -1;}}
    return 0;
}
static void *retained_fixture;
int nouveau_ddx_model_run(struct nv61 *device,uint16_t pci_device,void (*stall)(void *),void *stall_arg,
                          uint32_t (*read_register)(void *,uint32_t))
{
    struct xddx *port=NULL;
    struct fixture { struct nouveau_ddx_drm drm;struct xddx_services services; } *fixture=calloc(1,sizeof(*fixture));
    CHECK(fixture);
    struct nouveau_ddx_drm *drm=&fixture->drm;
    *drm=(struct nouveau_ddx_drm){.device=device,.pci={.vendor=0x10de,.device=pci_device,.bus=1,.primary=true}};
    fixture->services=(struct xddx_services){.ctx=device,.map=map_absent,.unmap=unmap_absent,.reg_read=read_absent,
        .reg_write=write_absent,.port_in=in_absent,.port_out=out_absent,.delay_us=delay,.now_us=clock_us,
        .alloc=allocate,.free=release,.log=message,.gpu_quiesce=stopped,.drm=&nouveau_ddx_drm_ops,.drm_ctx=drm};
    const struct xddx_layout layout={.bpp=32,.depth=24,.pitch_pixels=640};
    const struct xddx_mode mode={.width=640,.height=480,.refresh=60};
    struct xddx_layout unsupported={.bpp=16,.depth=15,.pitch_pixels=640};
    struct nouveau_ddx_surface refused;
    CHECK(nouveau_ddx_start(&drm->pci,&fixture->services,&unsupported,&mode,&port,&refused)<0);
    CHECK(port && !nouveau_ddx_destroy(port)); port=NULL;
    CHECK(!drm->files && !drm->mappings && !drm->master);
    struct nouveau_ddx_surface published;
    CHECK(!nouveau_ddx_start(&drm->pci,&fixture->services,&layout,&mode,&port,&published));
    CHECK(published.pixels && published.width==640 && published.height==480 &&
          published.bpp==32 && published.depth==24 && published.pitch>=640*4 && published.bytes>=published.pitch*480);
    CHECK(port->current && port->current->exa && port->current->dri2);
    CHECK(nouveau_ddx_cursor_capable(port));
    uint8_t cursor_source[512]={1},cursor_mask[512]={3};
    CHECK(!nouveau_ddx_cursor_image(port,cursor_source,cursor_mask,0x123456,0xabcdef));
    CHECK(!nouveau_ddx_cursor_move(port,23,29) && !nouveau_ddx_cursor_show(port,true) && !nouveau_ddx_fault(port));
    CHECK(read_register(stall_arg,0x680300)==0x001d0017 || read_register(stall_arg,0x682300)==0x001d0017);
    uint32_t cursor0=read_register(stall_arg,0x680300),cursor1=read_register(stall_arg,0x682300);
    port->engine_timeouts++;
    CHECK(!nouveau_ddx_cursor_capable(port) && nouveau_ddx_cursor_move(port,99,77)==-5);
    CHECK(nouveau_ddx_cursor_image(port,cursor_source,cursor_mask,0,0)==-5 && nouveau_ddx_cursor_show(port,true)==-5);
    CHECK(read_register(stall_arg,0x680300)==cursor0 && read_register(stall_arg,0x682300)==cursor1);
    port->engine_timeouts--; /* synthetic entry guard, not a hardware recovery */
    CHECK(!nouveau_ddx_cursor_show(port,false));
    CHECK(!nouveau_rotation_test(port));
    PixmapPtr screen=&port->current->screen.pixmap;
    CHECK(!nouveau_ddx_fill(port,3,5,32,16,0x00123456));
    uint32_t front_pixel=0;
    memcpy(&front_pixel,(char *)published.pixels+6*published.pitch+4*4,4);
    CHECK((front_pixel&0xffffff)==0x123456);
    CHECK(!verify_pixel(screen,4,6,0x00123456));
    if(stall) {
        void *files=drm->files,*maps=drm->mappings;
        CHECK(files && maps);
        stall(stall_arg);
        CHECK(nouveau_ddx_fill(port,70,70,32,16,0x123456)<0);
        CHECK(nouveau_ddx_fault(port));
        CHECK(nouveau_ddx_fill(port,3,5,8,8,0)<0);
        CHECK(nouveau_ddx_leave(port)<0);
        CHECK(nouveau_ddx_destroy(port)<0);
        CHECK(drm->files==files && drm->mappings==maps);
        retained_fixture=fixture; /* Owner and provider lifetime is intentional. */
        puts("nouveau whole DDX hang: stalled PFIFO, bounded fence failure, no resubmit/VT/destroy, files/maps/device retained PASS");
        return 0;
    }
    CHECK(!nouveau_ddx_copy(port,3,5,41,25,32,16));
    CHECK(!verify_pixel(screen,42,26,0x00123456));
    PixmapPtr src=screen->drawable.pScreen->CreatePixmap(screen->drawable.pScreen,32,16,24,0);
    CHECK(src);
    ClientRec client={.index=1};
    CHECK(!xddx_dri2_create(&src->drawable,&client));
    unsigned attachments[]={DRI2BufferFrontLeft,DRI2BufferBackLeft},formats[]={24,24};
    DRI2BufferPtr buffers[2];
    CHECK(!xddx_dri2_buffers(&src->drawable,&client,attachments,formats,2,buffers));
    CHECK(buffers[0]->name && buffers[1]->name && buffers[0]->name!=buffers[1]->name);
    CHECK(!xddx_exa_copy_pixmaps(screen,src,3,5,0,0,32,16,GXcopy,~0u));
    struct _PictureStub source={.pDrawable=&src->drawable,.format=PICT_x8r8g8b8,.filter=PictFilterNearest};
    struct _PictureStub dest={.pDrawable=&screen->drawable,.format=PICT_x8r8g8b8,.filter=PictFilterNearest};
    int composite=xddx_exa_composite(PictOpSrc,&source,NULL,&dest,0,0,0,0,90,25,32,16);
    if(composite)fprintf(stderr,"DDX composite result %d source type %u valid %d dest type %u valid %d CheckComposite %d\n",
        composite,src->drawable.type,xddx_exa_pixmap_valid(src),screen->drawable.type,xddx_exa_pixmap_valid(screen),
        port->current->exa->CheckComposite(PictOpSrc,&source,NULL,&dest));
    CHECK(!composite);
    CHECK(!verify_pixel(screen,91,26,0x00123456));
    /* Upstream refuses 32-bpp ROPs: verify the mapped FB fallback. */
    CHECK(!xddx_exa_copy_pixmaps(src,screen,0,0,90,25,32,16,GXxor,~0u));
    CHECK(!verify_pixel(screen,91,26,0));
    CHECK(!xddx_exa_copy_pixmaps(src,screen,0,0,90,25,32,16,GXcopy,0x0000ff00));
    CHECK(!verify_pixel(screen,91,26,0x00003400));
    PixmapPtr a16=screen->drawable.pScreen->CreatePixmap(screen->drawable.pScreen,16,8,16,0);
    PixmapPtr b16=screen->drawable.pScreen->CreatePixmap(screen->drawable.pScreen,16,8,16,0);
    CHECK(a16 && b16);
    PixmapPtr pair[]={a16,b16};
    for(unsigned i=0;i<2;i++) {
        /* Upstream keeps ordinary pixmaps in FB on <=32 MiB devices.
         * DRI2's own buffer creation forces the resident allocation. */
        unsigned fmt16[]={16,16};DRI2BufferPtr resident[2];
        CHECK(!xddx_dri2_create(&pair[i]->drawable,&client));
        CHECK(!xddx_dri2_buffers(&pair[i]->drawable,&client,attachments,fmt16,2,resident));
        CHECK(xddx_exa_pixmap_valid(pair[i]));
        void *saved;CHECK(!xddx_exa_prepare_cpu(pair[i],EXA_PREPARE_DEST,&saved));
        uint16_t colour=i?0xabcd:0x1357;
        for(unsigned y=0;y<8;y++)for(unsigned x=0;x<16;x++)
            memcpy((char*)pair[i]->devPrivate.ptr+y*pair[i]->devKind+x*2,&colour,2);
        xddx_exa_finish_cpu(pair[i],EXA_PREPARE_DEST,saved);
    }
    /* The actual 16-bpp channel uses ROP and pattern planemasks. */
    CHECK(!xddx_exa_copy_pixmaps(a16,b16,0,0,0,0,16,8,GXxor,~0u));
    CHECK(!verify_pixel(b16,1,1,0xb89a));
    CHECK(!xddx_exa_copy_pixmaps(a16,b16,0,0,0,0,16,8,GXcopy,0xff));
    CHECK(!verify_pixel(b16,1,1,0xb857));
    CHECK(!xddx_dri2_destroy(&a16->drawable,&client));
    CHECK(!xddx_dri2_destroy(&b16->drawable,&client));
    CHECK(screen->drawable.pScreen->DestroyPixmap(a16));
    CHECK(screen->drawable.pScreen->DestroyPixmap(b16));
    unsigned xv;
    for(xv=0;xv<(unsigned)port->current->adaptor_count;xv++)
        if(strstr(port->current->adaptors[xv]->name,"texture adapter"))break;
    CHECK(xv<(unsigned)port->current->adaptor_count);
    Atom sync=MakeAtom("XV_SYNC_TO_VBLANK",sizeof("XV_SYNC_TO_VBLANK")-1,TRUE);
    CHECK(!xddx_xv_set_attribute(screen->drawable.pScreen,xv,0,sync,1));
    unsigned char yuv[384];memset(yuv,128,sizeof(yuv));
    struct xddx_xv_image image={.adaptor=xv,.format=0x32315659,.data=yuv,.bytes=sizeof(yuv),
        .width=16,.height=16,.src_w=16,.src_h=16,.dst_x=150,.dst_y=50,.dst_w=16,.dst_h=16};
    BoxRec box={150,50,166,66};RegionPtr clip=REGION_CREATE(screen->drawable.pScreen,&box,1);
    CHECK(clip);
    CHECK(!xddx_xv_put_image(screen,&image,clip));
    CHECK(!verify_gray(screen,154,54));
    CHECK(!xddx_xv_stop(screen->drawable.pScreen,xv,0));
    REGION_DESTROY(screen->drawable.pScreen,clip);
    /* Authenticated client import on the same actual DRM device. */
    struct linuxdrm_file *client_file=NULL;
    CHECK(!linuxdrm_open(nv61_device(device),1,0,&client_file));
    /* The DDX's native master FD is a server descriptor. Its auth request
     * still traverses the real provider and upstream drm_auth. */
    struct drm_auth auth={0};
    const struct linuxdrm_user user={0};
    /* GET_MAGIC has no nested pointers; its argument is the trusted window. */
    CHECK(!linuxdrm_ioctl(client_file,DRM_IOCTL_GET_MAGIC,&auth,sizeof(auth),(uintptr_t)&auth,&user));
    CHECK(!drmAuthMagic(xddx_kms_master_fd(port->current->scrn),auth.magic));
    struct drm_gem_open imported={.name=buffers[1]->name};
    CHECK(!linuxdrm_ioctl(client_file,DRM_IOCTL_GEM_OPEN,&imported,sizeof(imported),(uintptr_t)&imported,&user));
    CHECK(imported.handle && imported.size>=32u*16u*4u);
    CHECK(!linuxdrm_close(client_file));
    CARD64 target=0;
    CHECK(!xddx_dri2_swap(&src->drawable,&client,0,1,&target,0,0,NULL,NULL));
    CHECK(!xddx_dri2_busy(src->drawable.pScreen));
    CHECK(!xddx_dri2_destroy(&src->drawable,&client));
    CHECK(screen->drawable.pScreen->DestroyPixmap(src));
    CHECK(!nouveau_ddx_leave(port));
    CHECK(!nouveau_ddx_enter(port,&layout,&mode));
    CHECK(!nouveau_ddx_fill(port,1,1,8,8,0x00778899));
    CHECK(!verify_pixel(screen,2,2,0x00778899));
    CHECK(!nouveau_ddx_destroy(port));port=NULL;
    CHECK(!drm->files && !drm->mappings && !drm->master);
    free(fixture);
    puts("nouveau whole DDX model: Probe/PreInit/ScreenInit, KMS, EXA solid/copy/composite with BO fences, textured Xv pixels, DRI2 names/client import/swap, VT leave/enter, teardown PASS");
    return 0;
}

/* fx-nvops round A6 (design section 33): Stand by of the whole DDX as
 * nouveau61_platform.c runs it. Suspend (ddx_power): the DDX's sync, the
 * cursor hidden, LeaveVT (nouveau_ddx_leave: xf86-video-nouveau
 * NVLeaveVT, drmDropMaster); then `cycle` (the test's owner: hold with
 * the DDX's kernel views, nv61_suspend, the board's context lost,
 * nv61_resume, release). Resume (pm_reenter): EnterVT with the same
 * layout and mode (NVEnterVT, drmSetMaster, xf86SetDesiredModes), the same
 * pinned front at the same place, scanned out from it again, drawing and
 * the cursor again. Phase 1 repeats it after a mode change (a new screen
 * at 800x600, 16 bpp). */
int nouveau_ddx_model_power(struct nv61 *device,uint16_t pci_device,
                            int (*cycle)(void *,struct nv61 *,unsigned views,int phase),void *cycle_ctx,
                            uint32_t (*read_register)(void *,uint32_t),void *reg_ctx)
{
    struct xddx *port=NULL;
    struct fixture { struct nouveau_ddx_drm drm;struct xddx_services services; } *fixture=calloc(1,sizeof(*fixture));
    CHECK(fixture);
    struct nouveau_ddx_drm *drm=&fixture->drm;
    *drm=(struct nouveau_ddx_drm){.device=device,.pci={.vendor=0x10de,.device=pci_device,.bus=1,.primary=true}};
    fixture->services=(struct xddx_services){.ctx=device,.map=map_absent,.unmap=unmap_absent,.reg_read=read_absent,
        .reg_write=write_absent,.port_in=in_absent,.port_out=out_absent,.delay_us=delay,.now_us=clock_us,
        .alloc=allocate,.free=release,.log=message,.gpu_quiesce=stopped,.drm=&nouveau_ddx_drm_ops,.drm_ctx=drm};
    const struct xddx_layout layouts[2]={{.bpp=32,.depth=24,.pitch_pixels=640},{.bpp=16,.depth=16,.pitch_pixels=800}};
    const struct xddx_mode modes[2]={{.width=640,.height=480,.refresh=60},{.width=800,.height=600,.refresh=60}};
    static const uint32_t colours[2][2]={{0x00123456,0x00778899},{0x00001234,0x0000a5c3}};
    uint8_t cursor_source[512]={1},cursor_mask[512]={3};
    for(int phase=0;phase<2;phase++) {
        const struct xddx_layout *l=&layouts[phase];const struct xddx_mode *m=&modes[phase];
        struct nouveau_ddx_surface published,again;
        CHECK(!nouveau_ddx_start(&drm->pci,&fixture->services,l,m,&port,&published));
        CHECK(published.width==m->width && published.height==m->height && published.bpp==l->bpp);
        PixmapPtr screen=&port->current->screen.pixmap;
        CHECK(!nouveau_ddx_fill(port,3,5,32,16,colours[phase][0]) && !verify_pixel(screen,4,6,colours[phase][0]));
        CHECK(nouveau_ddx_cursor_capable(port));
        CHECK(!nouveau_ddx_cursor_image(port,cursor_source,cursor_mask,0x123456,0xabcdef));
        CHECK(!nouveau_ddx_cursor_move(port,23,29) && !nouveau_ddx_cursor_show(port,true));
        /* ddx_power(false) */
        CHECK(!nouveau_ddx_sync(port) && !nouveau_ddx_cursor_show(port,false));
        CHECK(!nouveau_ddx_leave(port));
        CHECK(drm->views);
        CHECK(!cycle(cycle_ctx,device,drm->views,phase));
        /* ddx_power(true): pm_reenter */
        CHECK(!nouveau_ddx_enter(port,l,m));
        CHECK(!nouveau_ddx_surface(port,&again));
        CHECK(again.pixels==published.pixels && again.offset==published.offset && again.pitch==published.pitch &&
              again.height==published.height && again.bpp==l->bpp);
        /* nv04_display_init(resume) re-pinned the front and forced its mode:
         * a head scans out from it again (PCRTC_START, dispnv04/crtc.c
         * nv04_crtc_do_mode_set_base). */
        CHECK(read_register(reg_ctx,0x600800)==again.offset || read_register(reg_ctx,0x602800)==again.offset);
        /* the desktop's repaint after Stand by (fbdev's epoch) */
        CHECK(!nouveau_ddx_fill(port,0,0,(int)m->width,(int)m->height,colours[phase][1]));
        screen=&port->current->screen.pixmap;
        CHECK(!verify_pixel(screen,2,2,colours[phase][1]) && !verify_pixel(screen,(int)m->width-1,(int)m->height-1,
              colours[phase][1]));
        uint32_t front=0;
        memcpy(&front,(char *)again.pixels+(m->height-1)*again.pitch+(m->width-1)*(again.bpp/8),again.bpp/8);
        CHECK((front&((1u<<(l->bpp==32?24:16))-1))==(colours[phase][1]&((1u<<(l->bpp==32?24:16))-1)));
        CHECK(!nouveau_ddx_cursor_image(port,cursor_source,cursor_mask,0x123456,0xabcdef));
        CHECK(!nouveau_ddx_cursor_move(port,31,37) && !nouveau_ddx_cursor_show(port,true));
        CHECK(read_register(reg_ctx,0x680300)==0x0025001f || read_register(reg_ctx,0x682300)==0x0025001f);
        CHECK(!nouveau_ddx_fault(port));
        /* the mode change of phase 1: a new screen, as the platform's
         * generation change (ddx_withdraw, nouveau_ddx_start) */
        CHECK(!nouveau_ddx_destroy(port));port=NULL;
        CHECK(!drm->files && !drm->mappings && !drm->master && !drm->views);
    }
    free(fixture);
    puts("nouveau whole DDX Stand by: LeaveVT, nouveau suspend to D3hot, context lost, resume, EnterVT on the same pinned front, scanout, repaint and cursor; again after a mode change to 800x600x16 PASS");
    return 0;
}

/* fx-fslife Round 4: retain the same whole-DDX client for the common
 * lifecycle harness, instead of running unrelated driver/policy tests. */
#include "fullscreen_model.h"
#include <assert.h>
static struct xddx *fl_port;
static struct nouveau_ddx_drm fl_drm;
static struct xddx_services fl_services;
static struct fslife_model fl_model;
static int fl_mode(int game)
{
    (void)game;
    int e=fl_port?nouveau_ddx_destroy(fl_port):0;fl_port=NULL;
    if(e)return e;
    const struct xddx_layout l={32,24,640};const struct xddx_mode m={640,480,60};
    struct nouveau_ddx_surface s;
    e=nouveau_ddx_start(&fl_drm.pci,&fl_services,&l,&m,&fl_port,&s);
    if(!e){fl_model.pixels=s.pixels;fl_model.pitch=s.pitch;}
    return e;
}
static int fl_fill(unsigned x,unsigned y,unsigned w,unsigned h,uint32_t colour)
{ int e=nouveau_ddx_fill(fl_port,x,y,w,h,colour);return e?e:nouveau_ddx_sync(fl_port); }
static void fl_close(void) { assert(!nouveau_ddx_destroy(fl_port));fl_port=NULL; }
struct fslife_model *nouveau_ddx_lifecycle_open(struct nv61 *device,uint16_t pci_device)
{
    fl_drm=(struct nouveau_ddx_drm){.device=device,.pci={.vendor=0x10de,.device=pci_device,.bus=1,.primary=true}};
    fl_services=(struct xddx_services){.ctx=device,.map=map_absent,.unmap=unmap_absent,.reg_read=read_absent,
        .reg_write=write_absent,.port_in=in_absent,.port_out=out_absent,.delay_us=delay,.now_us=clock_us,
        .alloc=allocate,.free=release,.log=message,.gpu_quiesce=stopped,.drm=&nouveau_ddx_drm_ops,.drm_ctx=&fl_drm};
    fl_model=(struct fslife_model){"nv2d",640,480,2560,32,NULL,fl_mode,fl_fill,fl_close};
    assert(!fl_mode(0));return &fl_model;
}
