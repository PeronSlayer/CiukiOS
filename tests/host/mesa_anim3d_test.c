/* SPDX-License-Identifier: MIT
 * fx-anim3d: the desktop's window-animation draw stream through the real
 * stack: sdk/mesa/compositor.c -> the complete Mesa 7.11.2 savage driver
 * (texture tiling, state, vertices) -> sdk/mesa/device.c -> the kernel's
 * DRM framework (src/kernel/drivers/video/drm/drm.c, desktop client and
 * yield) -> the kernel glue and pinned Linux v6.1 savage verifier
 * (s3savage/mesa_drm.c) -> a packet-decoding mock (mesa_mock.h). The
 * assertions decode the packets independently of Mesa: the texture address
 * and descriptor, the blend fields, every vertex of every strip quad, the
 * tiled texels the kernel received, the present boxes; and the refusals a
 * desktop must survive (Mesa exits on a refused DRM request upstream).
 * Raster precision and silicon timing are not claimed here (the T23 frame
 * model is tests/host/desktop/deskaccel_test.c anim3d). */
#include "compositor.h"
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/present_abi.h>
#include "mesa_mock.h"
#include "savage_bci.h"
#include "savage_3d_reg.h"
#include <math.h>
#undef NDEBUG
#include <assert.h>
#define W 1024u
#define H 768u
#define G 9u
#define DESKTOP_PID 2u
#define GAME_PID 40u
static struct {
    struct mock gpu;
    struct mesa_drm_config cfg;
    unsigned char *texture;
    unsigned opens, closes, uploads, presents, controls, fail_control, exchanges;
    uint64_t uploaded;
    struct render3d_window window; uint32_t plane;
    int desktop_live;
    /* fx-anim3d round 3: the verifier's plane footprints (host.plane) of the
     * current frame (their union), calls naming another plane than the front,
     * and the copies queued (ASYNC) and finished (FINISH) */
    int32_t foot_x1, foot_y1, foot_x2, foot_y2;
    unsigned plane_calls, other_planes, queued, finishes, released;
    /* fx-anim3d round 4: full-mask clears (covered footprints) and the last one's box */
    unsigned covered_calls; int32_t cover_x1, cover_y1, cover_x2, cover_y2;
    /* the draws of the current frame */
    unsigned draws;
    struct { uint32_t addr, descr, local, dest, ctrl; float x0, y0, x1, y1, s0, t0, s1, t1; unsigned alpha, n; } draw[64];
    uint8_t written[32u*1024u*1024u/4096u/8u];   /* fx-anim3d round 2: uploaded texture-heap pages */
} model;
static struct render3d_service *service;
/* fx-anim3d round 2: the verifier's host.use (mesa_drm.h), the footprint of
 * every enabled texture unit of a verified buffer. The desktop's client has
 * a lazily zeroed texture heap (savage3d_owner.c lazy_use): what it samples
 * must be what it uploaded, page by page, so the kernel zeroes nothing on
 * the animation's path. */
static unsigned texture_uses;
static uint8_t page_written(uint32_t page) { return model.written[page/8u]&(1u<<(page%8u)); }
static int texture_use(void *ctx,uint32_t at,uint32_t bytes)
{
    (void)ctx;
    assert(bytes && at>=model.cfg.texture && at-model.cfg.texture<=model.cfg.texture_bytes-bytes);
    for (uint32_t page=(at-model.cfg.texture)/4096u;(uint64_t)model.cfg.texture+page*4096ull<(uint64_t)at+bytes;page++)
        assert(page_written(page));
    texture_uses++; return 0;
}
/* fx-anim3d round 3: the verifier's host.plane (mesa_drm.h): the desktop's
 * stream draws into the front plane only, no depth (zBufEn clear), and each
 * draw's footprint is its quad's bounds (plus a pixel either side) inside the
 * clip rectangle (savage3d_owner.c mesa_plane_use zeroes those pages at their
 * first use). */
static int plane_use(void *ctx,unsigned plane,int32_t x1,int32_t y1,int32_t x2,int32_t y2,int covered)
{
    (void)ctx;
    assert(x1>=0 && y1>=0 && x2<=(int32_t)W && y2<=(int32_t)H && x1<x2 && y1<y2);
    model.plane_calls++;
    if (plane!=CIUKI_DRM_FRONT) { model.other_planes++; return 0; }
    /* round 4: the engine's fill of a box (cm_comp_clear) writes every byte of it */
    if (covered) { model.covered_calls++; model.cover_x1=x1; model.cover_y1=y1; model.cover_x2=x2; model.cover_y2=y2; return 0; }
    if (x1<model.foot_x1) model.foot_x1=x1;
    if (y1<model.foot_y1) model.foot_y1=y1;
    if (x2>model.foot_x2) model.foot_x2=x2;
    if (y2>model.foot_y2) model.foot_y2=y2;
    return 0;
}
/* fx-q3cpu2: the verifier's plane_pending hook (mesa_drm.h): 1 while a
 * plane page still waits for its first use (the model's default: every draw
 * names its footprint, as before), 0 once every page has been used. */
static int plane_pending_answer=1;
static unsigned plane_pending_calls;
static int plane_pending(void *ctx,unsigned plane)
{
    (void)ctx; plane_pending_calls++;
    /* (the desktop's stream draws into the front plane without depth) */
    assert(plane==CIUKI_DRM_FRONT);
    return plane_pending_answer;
}
static void foot_reset(void) { model.foot_x1=model.foot_y1=INT32_MAX; model.foot_x2=model.foot_y2=INT32_MIN; }
/* The frame's footprint covers its box and stays within two pixels of it. */
static void check_foot(int32_t x,int32_t y,int32_t w,int32_t h)
{
    if (!(model.foot_x1<=x+1 && model.foot_y1<=y+1 && model.foot_x2>=x+w-1 && model.foot_y2>=y+h-1 &&
          model.foot_x1>=x-2 && model.foot_y1>=y-2 && model.foot_x2<=x+w+2 && model.foot_y2<=y+h+2)) {
        printf("footprint %d,%d-%d,%d for the box %d,%d %dx%d\n",model.foot_x1,model.foot_y1,model.foot_x2,model.foot_y2,x,y,w,h); abort();
    }
}
static bool qualified(void *x,uint32_t g) { (void)x; return g==G; }
static int reserve(void *x) { (void)x; return 0; }
static void unreserve(void *x) { (void)x; }
/* savage3d_owner.c mesa_open's plan for 1024x768x32 with Z16 in the T23's
 * qualified heap ([3d] probe phase=armed heap_first=3145728 heap_bytes=12382208).
 * fx-anim3d round 5: the desktop's client keeps `keep` off-screen rows (of
 * 4096 bytes) for the 2D cache before its heap and has one colour plane (its
 * back offset names the front plane, the depth plane follows the front);
 * texture_cap > 0 cuts the texture heap to that many bytes (the minimum-heap
 * check below). */
static uint32_t plan_keep, plan_texture_cap;
static uint32_t plan_chipset=7;
static struct mesa_drm_config plan_for(uint32_t token)
{
    const uint32_t first=3145728u, end_all=3145728u+12382208u, kept=(plan_keep*4096u+4095u)&~4095u;
    struct mesa_drm_config c={.chipset=plan_chipset,.width=W,.height=H,.color_bits=32,.depth_bits=plan_chipset==7 ? 16 : 24,.heap_first=first+kept,.heap_bytes=end_all-first-kept};
    c.color_pitch=(c.width*4u+127u)&~127u; c.depth_pitch=(c.width*(c.depth_bits==16 ? 2u : 4u)+127u)&~127u;
    uint32_t color=(c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u, depth=(c.depth_pitch*((c.height+15)&~15u)+4095u)&~4095u;
    c.front=c.heap_first+4096; c.back=c.front+color+8192; c.depth=c.back+color+8192;
    if (token==CIUKI_DRM_DESKTOP_TOKEN) { c.back=c.front; c.depth=c.front+color+8192; }
    c.texture=c.depth+depth+8192;
    uint64_t end=(uint64_t)c.heap_first+c.heap_bytes;
    c.texture_bytes=(uint32_t)((end-c.texture-4096u)&~4095ull);
    if (plan_texture_cap && plan_texture_cap<c.texture_bytes) c.texture_bytes=plan_texture_cap;
    return c;
}
static struct mesa_drm_config plan(void) { return plan_for(CIUKI_DRM_DESKTOP_TOKEN); }
static struct ciuki_drm_info info_of(const struct mesa_drm_config *c)
{
    return (struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.chipset=c->chipset,.generation=G,.width=c->width,.height=c->height,
        .color_bits=c->color_bits,.depth_bits=c->depth_bits,.heap_first=c->heap_first,.heap_bytes=c->heap_bytes,.front=c->front,
        .back=c->back,.depth=c->depth,.color_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,.texture=c->texture,
        .texture_bytes=c->texture_bytes,.aperture_pitch=8192};
}
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p)
{
    (void)s;
    assert(a->format==32 && (a->levels==16 || a->levels==24) && a->width==W && a->height==H);
    if (a->levels!=(plan_chipset==7 ? 16u : 24u)) return -EOPNOTSUPP;
    /* round 5: the desktop's QUERY/OPEN names the kept rows (abi.h resource) */
    assert(a->token==CIUKI_DRM_DESKTOP_TOKEN ? a->resource==plan_keep : 1);
    model.cfg=plan_for(a->token); *i=info_of(&model.cfg);
    if (a->kind==CIUKI_DRM_QUERY) { *p=NULL; return 0; }
    /* The desktop client has no AGP heap (savage3d_owner.c mesa_open). */
    assert(!i->agp_texture_bytes && (a->token==CIUKI_DRM_DESKTOP_TOKEN || a->token==77));
    struct mesa_drm_host h={&model.gpu,allocate,deallocate,submit,async_tail,async_wait,NULL,texture_use,plane_use};
    memset(model.written,0,sizeof(model.written));
    model.gpu.drm=mesa_drm_create(&h,&model.cfg); assert(model.gpu.drm && !mesa_drm_start(model.gpu.drm));
    mesa_drm_set_plane_pending(model.gpu.drm,plane_pending);   /* fx-q3cpu2 */
    free(model.texture); model.texture=calloc(1,model.cfg.texture_bytes); assert(model.texture);
    model.opens++; *p=&model.gpu; return 0;
}
static int close_device(void *p) { struct mock *m=p; mesa_drm_destroy(m->drm); m->drm=NULL; model.closes++; return 0; }
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    model.controls++;
    if (model.fail_control && model.controls==model.fail_control) return -EIO;   /* an engine fault */
    struct mock *m=p; return mesa_drm_wire_control(m->drm,a->resource,a->format,data,bytes,&a->sequence_lo);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write)
{
    /* No software span: only texture uploads reach the device. */
    assert(region==CIUKI_DRM_TEXTURE && write && at<=model.cfg.texture_bytes && bytes<=model.cfg.texture_bytes-at);
    assert(!async_wait(p,async_tail(p)));
    memcpy(model.texture+at,data,bytes); model.uploads++; model.uploaded+=bytes;
    assert(!(at&4095u) && !(bytes&4095u));   /* Mesa uploads whole 64 KiB-granular textures (cm_texture_update) */
    for (uint32_t page=at/4096u;page<(at+bytes)/4096u;page++) model.written[page/8u]|=(uint8_t)(1u<<(page%8u));
    return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p; (void)fb; assert(!"a lease presentation from the desktop"); return -1; }
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w)
{
    assert(fb->generation==G && w && !w->x && !w->y && w->count<=R3D_WINDOW_BOXES);
    /* fx-anim3d round 3 (savage3d.c mesa_present_from): the finish completes
     * what was queued; an asynchronous copy stays queued behind the frame's
     * draw (one frame in flight: the previous one completed first); a
     * synchronous one completes and gives the engine back. */
    if (!w->count) { assert(w->flags==R3D_WINDOW_FINISH); assert(!async_wait(p,async_tail(p))); model.finishes++; model.queued=0; return 0; }
    assert(w->flags==R3D_WINDOW_ASYNC || w->flags==R3D_WINDOW_RELEASE);
    model.presents++; model.window=*w; model.plane=plane;
    if (w->flags==R3D_WINDOW_ASYNC) { assert(!model.queued); model.queued=1; return 1; }
    assert(!async_wait(p,async_tail(p)));   /* the copy runs after the frame's drawing */
    model.released++; model.queued=0; return 0;
}
static const struct drm_driver driver={.id=1,.open=open_device,.close=close_device,.control=command,.transfer=transfer,
    .present=present,.present_window=present_window};
static const struct render3d_backend backend={.drm=&driver,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
/* The kernel's routing of the desktop client (render3d_transport.c and
 * core/display_drawable.c display_desktop_drm_control, minus the locking). */
static int kernel(uint32_t pid,struct ciuki_w32_render3d_args *a,void *data)
{
    model.exchanges++;
    struct fb_device fb={.width=W,.height=H,.bpp=32,.generation=G,.present=true};
    bool desktop=a->token==CIUKI_DRM_DESKTOP_TOKEN && pid==DESKTOP_PID && model.desktop_live;
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN && a->kind!=CIUKI_DRM_QUERY && !desktop) return -EACCES;
    if (desktop && a->kind==CIUKI_DRM_OPEN && (a->width!=W || a->height!=H)) return -EOPNOTSUPP;
    if (a->kind==CIUKI_DRM_PRESENT_BOXES) {
        const struct ciuki_present_drawable *b=data;
        if (!desktop || a->bytes!=sizeof(*b)) return -EACCES;
        if (a->format&~CIUKI_DRM_PRESENT_ASYNC) return -EINVAL;
        int e=ciuki_present_drawable_valid(b,W,H); if (e) return e;
        assert(!b->x && !b->y && b->width==W && b->height==H);
        /* fx-anim3d round 3 (display_drawable.c): no box is the finish */
        struct render3d_window w={.count=b->count,
            .flags=!b->count ? R3D_WINDOW_FINISH : (a->format&CIUKI_DRM_PRESENT_ASYNC) ? R3D_WINDOW_ASYNC : R3D_WINDOW_RELEASE};
        for (unsigned i=0;i<b->count;i++) { w.box[i].x1=b->boxes[i].x1; w.box[i].y1=b->boxes[i].y1; w.box[i].x2=b->boxes[i].x2; w.box[i].y2=b->boxes[i].y2; }
        struct ciuki_w32_render3d_args x=*a; x.bytes=0;
        e=drm_present_window(service,pid,&x,&fb,&w);
        int queued=e>0; if (queued) e=0;
        if (!e) { a->levels=b->count; a->format=queued ? CIUKI_DRM_PRESENT_ASYNC : 0; }
        return e;
    }
    bool lease=a->kind==CIUKI_DRM_QUERY ? false : desktop || (pid==GAME_PID && a->token==77);
    return drm_dispatch(service,pid,a,data,a->bytes,&fb,lease);
}
static int desktop_exchange(void *opaque,struct ciuki_w32_render3d_args *a,void *data) { (void)opaque; return kernel(DESKTOP_PID,a,data); }
static float as_float(uint32_t v) { float f; memcpy(&f,&v,4); return f; }
/* Savage4 vertex: x, y, then z, w, diffuse, specular, s0, t0, s1, t1 unless skipped (savage_drm.h SAVAGE_SKIP_*). */
static void on_draw(struct mock *m,uint32_t header,const uint32_t *v,unsigned count,unsigned stride)
{
    assert(model.draws<64);
    __typeof__(model.draw[0]) *d=&model.draw[model.draws++];
    d->addr=m->state[SAVAGE_TEXADDR0_S4]; d->descr=m->state[SAVAGE_TEXDESCR_S4]; d->local=m->state[SAVAGE_DRAWLOCALCTRL_S4];
    d->dest=m->state[0x34]; d->ctrl=m->state[SAVAGE_TEXCTRL0_S4]; d->n=count;
    d->x0=d->y0=d->s0=d->t0=1e9f; d->x1=d->y1=d->s1=d->t1=-1e9f;
    unsigned skip=header&255u;
    for (unsigned i=0;i<count;i++) {
        const uint32_t *p=v+i*stride; unsigned at=2; float f[8]={0}; uint32_t raw[8]={0};
        for (unsigned k=0;k<8;k++) if (!(skip&(1u<<k))) { raw[k]=p[at]; f[k]=as_float(p[at]); at++; }
        float x=as_float(p[0]), y=as_float(p[1]);
        d->x0=fminf(d->x0,x); d->x1=fmaxf(d->x1,x); d->y0=fminf(d->y0,y); d->y1=fmaxf(d->y1,y);
        if (skip&0x30u) { printf("draw %u skip=%02x count=%u descr=%08x addr=%08x uploads=%u\n",model.draws,skip,count,d->descr,d->addr,model.uploads); fflush(stdout); }
        assert(!(skip&0x30u));   /* texture unit 0 coordinates present */
        d->s0=fminf(d->s0,f[4]); d->s1=fmaxf(d->s1,f[4]); d->t0=fminf(d->t0,f[5]); d->t1=fmaxf(d->t1,f[5]);
        d->alpha=(skip&0x04u) ? 255u : raw[2]>>24;   /* diffuse BGRA: alpha in the top byte */
    }
}
/* Mesa savagetex.c tileInfo_pro[TILE_INDEX_32] (SuperSavage, chipset > S3_SAVAGE4):
 * 2 KiB tiles of 32x16 texels in rows, 4x2 subtiles of 8x8 texels, rows of a subtile contiguous. */
static uint32_t texel(uint32_t base,uint32_t tex_w,uint32_t x,uint32_t y)
{
    uint32_t tile=(y/16u)*(tex_w/32u)+x/32u, sub=((y%16u)/8u)*4u+(x%32u)/8u;
    uint32_t at=base+tile*2048u+sub*256u+(y%8u)*32u+(x%8u)*4u, v;
    memcpy(&v,model.texture+at,4); return v;
}
static uint32_t image_pixel(uint32_t x,uint32_t y) { return (x*2654435761u)^(y*40503u)^(x<<16)^0x5a000000u; }
static void frame_reset(void) { model.draws=0; }
struct grid { uint32_t img_w, img_h, tex_w, cols, rows, strips; };
static struct grid grid_of(uint32_t w,uint32_t h)
{
    struct grid g={w,h,8,0,0,0};
    while (g.tex_w<w) g.tex_w<<=1;
    if (g.tex_w>CM_COMP_TILE_W) g.tex_w=CM_COMP_TILE_W;
    g.cols=(w+g.tex_w-1)/g.tex_w; g.rows=(h+CM_COMP_STRIP_INNER-1)/CM_COMP_STRIP_INNER; g.strips=g.cols*g.rows;
    return g;
}
static void check_frame(int32_t x,int32_t y,int32_t w,int32_t h,unsigned alpha,struct grid gr)
{
    /* One draw a strip; every strip's quad is the scaled part of its image
     * rows and columns, in screen pixels biased by Mesa's SUBPIXEL_X/Y
     * (-0.5, -0.375). */
    assert(model.draws==gr.strips);
    uint32_t seen[CM_COMP_STRIPS]={0};
    for (unsigned k=0;k<gr.strips;k++) {
        const __typeof__(model.draw[0]) *d=&model.draw[k];
        uint32_t first=(k/gr.cols)*CM_COMP_STRIP_INNER, rows=gr.img_h-first<CM_COMP_STRIP_INNER ? gr.img_h-first : CM_COMP_STRIP_INNER;
        uint32_t left=(k%gr.cols)*gr.tex_w, cw=gr.img_w-left<gr.tex_w ? gr.img_w-left : gr.tex_w;
        double y0=y+(double)h*first/gr.img_h, y1=k/gr.cols==gr.rows-1 ? (double)(y+h) : y+(double)h*(first+rows)/gr.img_h;
        double x0=x+(double)w*left/gr.img_w, x1=k%gr.cols==gr.cols-1 ? (double)(x+w) : x+(double)w*(left+cw)/gr.img_w;
        if (fabs(d->x0-(x0-0.5))>2e-3 || fabs(d->x1-(x1-0.5))>2e-3 || fabs(d->y0-(y0-0.375))>2e-3 || fabs(d->y1-(y1-0.375))>2e-3) {
            printf("strip %u: %f,%f-%f,%f want %f,%f-%f,%f\n",k,d->x0,d->y0,d->x1,d->y1,x0-0.5,y0-0.375,x1-0.5,y1-0.375); abort();
        }
        assert(fabsf(d->s0)<1e-6f && fabs(d->s1-(double)cw/gr.tex_w)<1e-6);
        assert(fabs(d->t0-1.0/64)<1e-6 && fabs(d->t1-(1.0+rows)/64)<1e-6);
        /* the card texture heap (location bits 2: card, not AGP), its own texture, ARGB8888 */
        assert((d->addr&7u)==2u && (d->addr&~7u)>=model.cfg.texture && (d->addr&~7u)<model.cfg.texture+model.cfg.texture_bytes);
        for (unsigned j=0;j<k;j++) assert(seen[j]!=d->addr);
        seen[k]=d->addr;
        assert((d->descr&(1u<<25)) && (d->descr&15u)==(unsigned)__builtin_ctz(gr.tex_w) && ((d->descr>>4)&15u)==6u);
        assert(((d->descr>>8)&15u)==TFT_ARGB8888);
        /* the front plane (Mesa sets destination bit 7) */
        uint32_t front=((model.cfg.front>>11)<<8)|((W+31)/32)|0x80000000u;
        assert((d->dest&~0x80u)==front);
        unsigned src=(d->local>>4)&7u, dst=d->local&7u;
        if (alpha>=256) assert(src==SAM_One && dst==DAM_Zero && d->alpha==255u);
        else assert(src==SAM_SrcAlpha && dst==DAM_1SrcAlpha && d->alpha==alpha);
        assert(d->n>=3);
    }
}
static void check_texels(struct grid gr,uint32_t base,unsigned k)
{
    uint32_t first=(k/gr.cols)*CM_COMP_STRIP_INNER, rows=gr.img_h-first<CM_COMP_STRIP_INNER ? gr.img_h-first : CM_COMP_STRIP_INNER;
    uint32_t left=(k%gr.cols)*gr.tex_w, cw=gr.img_w-left<gr.tex_w ? gr.img_w-left : gr.tex_w;
    for (uint32_t t=0;t<rows+2;t++) {
        int32_t r=(int32_t)first-1+(int32_t)t; if (r<0) r=0; if ((uint32_t)r>=gr.img_h) r=(int32_t)gr.img_h-1;
        for (uint32_t x=0;x<cw+(cw<gr.tex_w);x+=x<8 || x+9>cw ? 1u : 37u) {
            uint32_t sx=left+(x<cw ? x : cw-1u);
            uint32_t want=(image_pixel(sx,(uint32_t)r)&0x00ffffffu)|0xff000000u, got=texel(base,gr.tex_w,x,t);
            if (want!=got) { printf("strip %u texel %u,%u: %08x want %08x\n",k,x,t,got,want); abort(); }
        }
    }
}
static void run_path(struct cm_comp *c,struct grid gr,int32_t ix,int32_t iy,unsigned frames,unsigned fade_from,
                     uint64_t *fill_px,uint64_t *copy_px,int async)
{
    for (unsigned f=1;f<=frames;f++) {
        /* the close path: smoothstep towards a box of 1/8 at the centre */
        double t=(double)f/frames, e=t*t*(3-2*t), s=1-e*7/8;
        int32_t w=(int32_t)(gr.img_w*s), h=(int32_t)(gr.img_h*s), x=ix+((int32_t)gr.img_w-w)/2, y=iy+((int32_t)gr.img_h-h)/2;
        if (w<1) w=1;
        if (h<1) h=1;
        unsigned alpha=f<fade_from ? 256u : (unsigned)(256*(1-(double)(f-fade_from+1)/(frames-fade_from+2)));
        frame_reset(); foot_reset();
        unsigned presents=model.presents, rejected=model.gpu.rejected, finishes=model.finishes;
        /* fx-anim3d round 3: an asynchronous frame's copy is finished before the
         * next frame (anim3d.c desk_anim3d_fence at the frame's start). */
        if (model.queued) { assert(!cm_comp_finish(c) && model.finishes==finishes+1 && !model.queued); }
        assert(!cm_comp_draw(c,x,y,w,h,alpha));
        check_frame(x,y,w,h,alpha,gr);
        check_foot(x,y,w,h);
        int32_t box[1][4]={{x,y,x+w,y+h}};
        if (async && f<frames) assert(cm_comp_present_async(c,(const int32_t (*)[4])box,1)==1 && model.queued &&
                                      model.window.flags==R3D_WINDOW_ASYNC);
        else assert(!cm_comp_present(c,(const int32_t (*)[4])box,1) && !model.queued && model.window.flags==R3D_WINDOW_RELEASE);
        assert(model.presents==presents+1 && model.plane==CIUKI_DRM_FRONT && model.window.count==1 &&
            model.window.box[0].x1==x && model.window.box[0].y2==y+h && model.gpu.rejected==rejected);
        *fill_px+=(uint64_t)w*(uint64_t)h; *copy_px+=(uint64_t)w*(uint64_t)h;
    }
}
int main(void)
{
    setbuf(stdout,NULL);
    service=calloc(1,sizeof(*service)); assert(service);
    service->backend=&backend; service->device=&model; service->generation=G; service->admission=true;
    service->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    model.gpu.on_draw=on_draw;
    model.desktop_live=1;
    const struct cm_comp_config cfg={.width=W,.height=H,.generation=G,.token=CIUKI_DRM_DESKTOP_TOKEN};
    /* QUERY: the layout without a client. */
    uint32_t texture_bytes=0;
    assert(!cm_comp_query(desktop_exchange,NULL,&cfg,&texture_bytes) && texture_bytes==plan().texture_bytes && !model.opens);
    /* A maximised window's frame (1024x736 under a 32-row taskbar): 12 strips,
     * 3 MiB of 1024x64 textures in the 4.28 MiB card heap the Z16 layout leaves. */
    const uint32_t img_w=1024, img_h=736;
    assert(cm_comp_texture_need(img_w,img_h)==24u*131072u && cm_comp_texture_need(img_w,img_h)<=texture_bytes);
    assert(!cm_comp_texture_need(4096,64) && cm_comp_texture_need(800,600)==20u*131072u && cm_comp_texture_need(200,40)==65536u);
    const struct grid big=grid_of(img_w,img_h), mid=grid_of(800,600);
    assert(big.strips==24 && big.cols==2 && big.tex_w==512 && mid.strips==20);
    uint32_t *img=malloc((size_t)img_w*img_h*4u); assert(img);
    for (uint32_t y=0;y<img_h;y++) for (uint32_t x=0;x<img_w;x++) img[y*img_w+x]=image_pixel(x,y);
    struct cm_comp *c=NULL;
    assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg) && c && model.opens==1);
    assert(drm_client_desktop(service) && drm_client_pid(service)==DESKTOP_PID);
    int strips=cm_comp_image(c,img,img_w,img_w,img_h); assert(strips==24);
    assert(cm_comp_draw(c,0,0,img_w,img_h,256)==-EAGAIN);   /* not loaded yet */
    /* Strip by strip: Mesa tiles it and the kernel receives exactly one
     * 128 KiB texture (one transfer record) for it. */
    for (int k=0;k<strips;k++) {
        uint64_t before=model.uploaded; frame_reset();
        assert(!cm_comp_load(c,(unsigned)k) && cm_comp_loaded(c)==(unsigned)k+1);
        assert(model.uploaded-before==131072u && model.draws==1);
        check_texels(big,(model.draw[0].addr&~7u)-model.cfg.texture,(unsigned)k);
    }
    struct cm_comp_stats st; cm_comp_get_stats(c,&st);
    assert(st.upload_bytes==24u*131072u && st.texture_need==24u*131072u && st.card_texture_bytes==texture_bytes && !st.error);
    /* The opaque part of a maximised close (12 refreshes of 200 ms, the
     * image above the CPU path's budget), then a fade: blending on. */
    uint64_t fill=0,copy=0;
    unsigned submissions=(unsigned)st.submissions;
    run_path(c,big,0,0,12,7,&fill,&copy,0);
    cm_comp_get_stats(c,&st);
    assert(!st.fallback_mask && !st.software_spans && !st.error && st.frames==12 && st.presents==12 && st.boxes==12);
    assert(st.submissions-submissions==12u);   /* one command buffer a frame */
    assert(!model.gpu.rejected);
    /* fx-anim3d round 2: the verifier named every sampled strip to the
     * kernel's lazy texture heap (texture_use), all of them uploaded. */
    assert(texture_uses>=12u);
    printf("Mesa anim3d lazy texture heap: %u texture footprints checked by the verifier, every page uploaded first\n",texture_uses);
    /* fx-anim3d round 2 (lead decision 7): an opening motion's last frame, the
     * whole image at scale one at the maximised frame (0,24), every strip
     * sampled nearest (Mesa savagetex.c GL_NEAREST: TFM_Point), so each pixel
     * is exactly its texel; the frames before it sampled bilinear. */
    {
        assert((model.draw[0].ctrl&3u)==TFM_Bilin);   /* the last frame of run_path */
        frame_reset();
        unsigned presents=model.presents;
        assert(!cm_comp_draw_exact(c,0,24));
        check_frame(0,24,(int32_t)img_w,(int32_t)img_h,256,big);
        for (unsigned k=0;k<model.draws;k++) assert((model.draw[k].ctrl&3u)==TFM_Point);
        int32_t box[1][4]={{0,24,(int32_t)img_w,24+(int32_t)img_h}};
        assert(!cm_comp_present(c,(const int32_t (*)[4])box,1) && model.presents==presents+1 && !model.gpu.rejected);
        puts("PASS fx-anim3d round 2 exact last frame: 24 strips at scale one, nearest sampling, one box copy");
    }
    /* fx-anim3d round 3 (lead decisions 2026-11-22 11:32 items 1 and 2): the
     * same close with asynchronous copies (one frame in flight, each finished
     * at the next frame's start, the last one synchronous before the CPU's
     * fade), the strips kept for the image at another address (the resident
     * strips taken over by the motion: no upload), and every draw's plane
     * footprint the front plane's quad bounds, no depth plane. */
    {
        uint32_t *copy=malloc((size_t)img_w*img_h*4u); assert(copy);
        memcpy(copy,img,(size_t)img_w*img_h*4u);
        unsigned uploads=model.uploads;
        assert(cm_comp_retain(c,copy,img_w,img_w,img_h)==24 && cm_comp_retain(c,copy,img_w,img_w,img_h-1)==-22);
        unsigned finishes=model.finishes, plane_calls=model.plane_calls;
        uint64_t f2=0,c2=0;
        run_path(c,big,0,24,12,13,&f2,&c2,1);
        assert(model.uploads==uploads && model.finishes==finishes+11 && !model.queued && !model.other_planes &&
               model.plane_calls>plane_calls && !model.gpu.rejected);
        /* a finish with nothing queued completes at once */
        assert(!cm_comp_finish(c) && model.finishes==finishes+12);
        printf("PASS fx-anim3d round 3 async frames: 11 copies queued and finished, the last synchronous, strips retained (no upload), "
               "%u front-plane footprints, no depth or back plane\n",model.plane_calls-plane_calls);
        free(copy);
    }
    /* fx-q3cpu2: a host whose planes have all been used (plane_pending 0)
     * is not asked for a draw's footprint, and the verifier does not walk
     * the draw's indices for its pixel bounds; the engine receives the same
     * draws (check_frame decodes them from the words). With pages still
     * waiting the footprints come as before. */
    {
        struct mesa_drm_stats s0,s1,s2;
        int32_t box[1][4]={{0,24,(int32_t)img_w,24+(int32_t)img_h}};
        mesa_drm_get_stats(model.gpu.drm,&s0);
        assert(s0.bounds && !s0.bounds_skipped && s0.bounds==s0.draws);
        unsigned calls=model.plane_calls, asked=plane_pending_calls, rejected=model.gpu.rejected;
        plane_pending_answer=0;
        frame_reset();
        assert(!cm_comp_draw_exact(c,0,24));
        check_frame(0,24,(int32_t)img_w,(int32_t)img_h,256,big);
        unsigned draws=model.draws;
        assert(!cm_comp_present(c,(const int32_t (*)[4])box,1));
        mesa_drm_get_stats(model.gpu.drm,&s1);
        assert(draws==24 && s1.draws-s0.draws==draws && s1.bounds==s0.bounds && s1.bounds_skipped==draws);
        assert(model.plane_calls==calls && plane_pending_calls==asked+draws && model.gpu.rejected==rejected);
        plane_pending_answer=1;
        frame_reset(); foot_reset();
        assert(!cm_comp_draw_exact(c,0,24));
        check_frame(0,24,(int32_t)img_w,(int32_t)img_h,256,big);
        check_foot(0,24,(int32_t)img_w,(int32_t)img_h);
        assert(!cm_comp_present(c,(const int32_t (*)[4])box,1));
        mesa_drm_get_stats(model.gpu.drm,&s2);
        assert(s2.bounds-s1.bounds==draws && s2.bounds_skipped==draws && model.plane_calls==calls+draws &&
               s2.vertex_checks-s1.vertex_checks==s1.vertex_checks-s0.vertex_checks && model.gpu.rejected==rejected);
        printf("PASS fx-q3cpu2 draw bounds: %u draws without a footprint walk while no plane page waits, "
               "the same %u draws and vertex checks; footprints again while pages wait\n",draws,draws);
    }
    /* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 4): the front
     * plane's box filled by the engine (cm_comp_clear: glClear under a scissor
     * of the box, which Mesa 7.11.2 emits as SAVAGE_CMD_CLEAR over the
     * drawable's cliprect cut by the scissor, savageFlushCmdBufLocked): the
     * pinned verifier accepts it, names the front plane alone with a full
     * mask (covered: the kernel marks its tiles clean instead of zeroing
     * them), its box exactly the requested one; nothing is presented; the
     * draws after it are not clipped by the scissor any more. */
    {
        unsigned covered=model.covered_calls, presents=model.presents, rejected=model.gpu.rejected, others=model.other_planes;
        frame_reset();
        assert(!cm_comp_clear(c,0,16,1024,720));
        assert(model.covered_calls==covered+1 && model.cover_x1==0 && model.cover_y1==16 && model.cover_x2==1024 && model.cover_y2==736);
        assert(model.presents==presents && model.gpu.rejected==rejected && model.other_planes==others && !model.draws);
        assert(!cm_comp_clear(c,64,32,128,48) && model.covered_calls==covered+2 &&
               model.cover_x1==64 && model.cover_y1==32 && model.cover_x2==192 && model.cover_y2==80);
        foot_reset(); frame_reset();
        assert(!cm_comp_draw(c,100,100,200,150,256));
        check_foot(100,100,200,150);
        assert(model.covered_calls==covered+2 && model.gpu.rejected==rejected);
        assert(cm_comp_clear(c,-1,0,10,10)==-22 && cm_comp_clear(c,0,0,(int32_t)W+1,10)==-22 && cm_comp_clear(c,0,0,0,10)==-22);
        cm_comp_get_stats(c,&st);
        assert(!st.fallback_mask && !st.software_spans && !st.error);
        puts("PASS fx-anim3d round 4 engine fill: SAVAGE_CMD_CLEAR of the scissored front-plane box, full mask (tiles clean, no CPU zeroing), nothing presented, later draws unclipped");
    }
    printf("Mesa anim3d stream: 12 frames, %llu command bytes, %llu vertex bytes, %llu draws; engine fill %llu px, copy %llu px\n",
        (unsigned long long)st.command_bytes,(unsigned long long)st.vertex_bytes,(unsigned long long)st.draws,
        (unsigned long long)fill,(unsigned long long)copy);
    /* Out of the box: refused by the kernel's record rule, no copy. */
    unsigned presents=model.presents;
    int32_t bad[1][4]={{0,0,W+1,10}};
    assert(cm_comp_present(c,(const int32_t (*)[4])bad,1)==-EINVAL && model.presents==presents);
    cm_comp_close(c);
    assert(model.closes==1 && !service->drm);
    /* The calibration's probe (apps/desktop/anim3d.c desk_anim3d_idle): one
     * strip of a maximised frame, drawn at scale one over the frame's box
     * (0,24 1024x712) into the private front plane, the engine finished
     * (Mesa's event emitted and waited for); nothing reaches the screen. */
    assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg));
    assert(cm_comp_image(c,img+24u*img_w,img_w,512,62)==1);
    assert(cm_comp_probe(c,0,24,1024,712)==-EAGAIN);   /* not loaded yet */
    frame_reset(); assert(!cm_comp_load(c,0) && model.draws==1);
    uint32_t probe_tex=model.draw[0].addr;
    cm_comp_get_stats(c,&st);
    unsigned probe_submissions=(unsigned)st.submissions, waits=model.gpu.completion_waits, probe_rejected=model.gpu.rejected;
    presents=model.presents;
    assert(cm_comp_probe(c,0,24,1024,(int32_t)H-23)==-22);   /* beyond the screen */
    frame_reset();
    assert(!cm_comp_probe(c,0,24,1024,712));
    cm_comp_get_stats(c,&st);
    assert(model.presents==presents && model.gpu.completion_waits>waits && model.gpu.rejected==probe_rejected);
    assert(st.submissions>probe_submissions && !st.fallback_mask && !st.software_spans && !st.error);
    float px0=1e9f,px1=-1e9f,py0=1e9f,py1=-1e9f; unsigned probe_vertices=0;
    uint32_t front=((model.cfg.front>>11)<<8)|((W+31)/32)|0x80000000u;
    for (unsigned k=0;k<model.draws;k++) {
        const __typeof__(model.draw[0]) *d=&model.draw[k];
        assert(d->addr==probe_tex && (d->dest&~0x80u)==front && ((d->local>>4)&7u)==SAM_One && (d->local&7u)==DAM_Zero);
        assert(fabsf(d->s0)<1e-6f && d->s1<=1.0f+1e-6f && fabs(d->t0-1.0/64)<1e-6 && d->t1<=63.0f/64.0f+1e-6f);
        /* scale one: the quad's size in pixels is its texel span */
        assert(fabs((d->x1-d->x0)-(d->s1-d->s0)*512.0)<2e-3 && fabs((d->y1-d->y0)-(d->t1-d->t0)*64.0)<2e-3);
        px0=fminf(px0,d->x0); px1=fmaxf(px1,d->x1); py0=fminf(py0,d->y0); py1=fmaxf(py1,d->y1); probe_vertices+=d->n;
    }
    assert(fabsf(px0+0.5f)<2e-3f && fabsf(px1-1023.5f)<2e-3f && fabsf(py0-23.625f)<2e-3f && fabsf(py1-735.625f)<2e-3f);
    assert(model.draws==24u && probe_vertices>=24u*3u);   /* 2 x 12 quads of at most 512x62 */
    printf("Mesa anim3d probe: %u draws, %u vertices, box 1024x712 at scale one, %u submissions, engine waited\n",
        model.draws,probe_vertices,(unsigned)(st.submissions-probe_submissions));
    cm_comp_close(c);
    assert(model.closes==2 && !service->drm);
    puts("PASS fx-anim3d real Mesa savage stream: card-heap 512x64 strip textures in a grid (tiled texels checked), one quad a strip with exact scaled edges, opaque then SRC_ALPHA blend, one command buffer and one front-plane box copy a frame, no fallback, span or rejection; the calibration probe draws one strip at scale one over the box and waits for the engine without presenting");

    /* An 800x600 window (strip width 1024, the column right of the image repeats its last column). */
    assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg));
    uint32_t *small=malloc(800u*600u*4u); assert(small);
    for (uint32_t y=0;y<600;y++) for (uint32_t x=0;x<800;x++) small[y*800+x]=image_pixel(x,y);
    assert(cm_comp_image(c,small,800,800,600)==20);
    for (unsigned k=0;k<20;k++) {
        frame_reset(); assert(!cm_comp_load(c,k));
        check_texels(mid,(model.draw[0].addr&~7u)-model.cfg.texture,k);
    }
    fill=copy=0; run_path(c,mid,112,84,12,7,&fill,&copy,0);
    /* A refused command buffer (an engine fault): Mesa is not ended, the
     * helper stops talking to the kernel and reports it. */
    model.fail_control=model.controls+1;
    assert(cm_comp_draw(c,0,0,400,300,256)==-EIO);
    unsigned exchanges=model.exchanges;
    assert(cm_comp_draw(c,0,0,400,300,256)==-EIO && cm_comp_load(c,0)==-EIO && model.exchanges==exchanges);
    int32_t ok[1][4]={{0,0,10,10}};
    assert(cm_comp_present(c,(const int32_t (*)[4])ok,1)==-EIO && model.exchanges==exchanges);
    model.fail_control=0;
    cm_comp_close(c);   /* CLOSE still reaches the kernel: the heap is released */
    assert(model.exchanges==exchanges+1 && !service->drm);
    puts("PASS fx-anim3d 800x600 grid with the right-edge column, and a refused command buffer ends the client without ending the desktop");

    /* A game's OPEN while the desktop draws: the desktop's client is closed
     * first (drm.c yield); its next request is refused (no client), the
     * helper reports EACCES and the game keeps the device. */
    assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg) && cm_comp_image(c,small,800,800,600)==20);
    for (unsigned k=0;k<20;k++) assert(!cm_comp_load(c,k));
    struct ciuki_drm_info gi;
    struct ciuki_w32_render3d_args game={.header={1,sizeof(game),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .token=77,.generation=G,.width=W,.height=H,.format=32,.levels=16,.bytes=sizeof(gi)};
    unsigned closes=model.closes;
    assert(!kernel(GAME_PID,&game,&gi) && drm_client_pid(service)==GAME_PID && model.closes==closes+1);
    assert(cm_comp_draw(c,0,0,400,300,256)==-EACCES);
    cm_comp_close(c);
    assert(drm_client_pid(service)==GAME_PID);   /* the desktop's CLOSE never touches the game's client */
    game.kind=CIUKI_DRM_CLOSE; game.bytes=0;
    assert(!kernel(GAME_PID,&game,NULL) && !service->drm);
    /* While the game holds the device the desktop's OPEN is refused (EBUSY):
     * the round-4 path carries the animation. */
    game.kind=CIUKI_DRM_OPEN; game.bytes=sizeof(gi); game.context=0;
    assert(!kernel(GAME_PID,&game,&gi));
    assert(cm_comp_open(&c,desktop_exchange,NULL,&cfg)==-EBUSY && !c);
    game.kind=CIUKI_DRM_CLOSE; game.bytes=0; assert(!kernel(GAME_PID,&game,NULL));
    /* A lease (the desktop's grant suspended): not live, refused at once. */
    model.desktop_live=0;
    assert(cm_comp_open(&c,desktop_exchange,NULL,&cfg)==-EACCES && !c);
    model.desktop_live=1;
    /* An image larger than the card heap is refused before any texture. */
    assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg));
    assert(cm_comp_image(c,small,800,2048,600)==-ENOSPC || cm_comp_image(c,small,800,2048,600)==-22);
    cm_comp_close(c);
    puts("PASS fx-anim3d yield to a game's OPEN, EBUSY beside a game, EACCES under a lease, oversized image refused");
    /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): the client
     * keeping 429 rows for the 2D cache (the T23 model's need beside a 400x300
     * window): its heap after them, one colour plane, a single-buffered
     * context drawing into the front plane; a maximised window's 24 strips
     * load and draw, the verifier accepts every buffer, the planes it names
     * are the front plane only. And the minimum card heap: Mesa's own
     * driCalculateMaxTextureLevels offers the strips' 512 texels with exactly
     * CM_COMP_HEAP_MIN bytes and not with a page less (cm_comp_open: -95). */
    {
        struct cm_comp_config kc=cfg; kc.keep_rows=429; plan_keep=429;
        uint32_t texture=0;
        assert(!cm_comp_query(desktop_exchange,NULL,&kc,&texture));
        struct mesa_drm_config k=plan();
        assert(texture==k.texture_bytes && k.back==k.front && k.heap_first==3145728u+429u*4096u);
        assert(texture>=cm_comp_texture_need(1024,712) && texture>=CM_COMP_HEAP_MIN);
        assert(!cm_comp_open(&c,desktop_exchange,NULL,&kc));
        assert(cm_comp_image(c,img,W,1024,712)==24);
        for (unsigned k2=0;k2<24;k2++) assert(!cm_comp_load(c,k2));
        unsigned others=model.other_planes, rejected=(unsigned)model.gpu.rejected;
        frame_reset();
        assert(!cm_comp_draw(c,0,24,1024,712,256) && model.draws>=24);
        for (unsigned k2=0;k2<model.draws;k2++) assert((model.draw[k2].dest>>8&0x3fffu)==(k.front>>11));   /* the front plane */
        int32_t box[1][4]={{0,24,1024,736}};
        assert(!cm_comp_present(c,box,1));
        struct cm_comp_stats st; cm_comp_get_stats(c,&st);
        assert(!st.error && !st.fallback_mask && !st.software_spans && st.card_texture_bytes==texture);
        assert(model.other_planes==others && model.gpu.rejected==rejected);
        cm_comp_close(c);
        plan_keep=0;
        plan_texture_cap=CM_COMP_HEAP_MIN;
        assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg));
        cm_comp_close(c);
        plan_texture_cap=CM_COMP_HEAP_MIN-4096u;
        assert(cm_comp_open(&c,desktop_exchange,NULL,&cfg)==-95 && !c);
        plan_texture_cap=0;
        puts("PASS fx-anim3d round 5: 429 rows kept for the 2D cache, one colour plane, single-buffered context, 24 strips drawn and presented from the heap after them; Mesa offers 512 texels with CM_COMP_HEAP_MIN bytes, not a page less");
    }
    /* Round 3: the actual compositor negotiates the upstream D24 layout
     * on every non-SuperSavage chipset, QUERY and OPEN, through Mesa. */
    model.gpu.on_draw=NULL; /* the S4-specific detailed decoder above */
    for (plan_chipset=1;plan_chipset<=7;plan_chipset++) {
        model.gpu.s3d=plan_chipset<=2;
        uint32_t bytes=0;
        assert(!cm_comp_query(desktop_exchange,NULL,&cfg,&bytes) && bytes);
        assert(!cm_comp_open(&c,desktop_exchange,NULL,&cfg) && c);
        assert(model.cfg.chipset==plan_chipset && model.cfg.depth_bits==(plan_chipset==7 ? 16u : 24u));
        uint64_t draws=model.gpu.draws, rejected=model.gpu.rejected;
        assert(cm_comp_image(c,img,img_w,200,40)==1 && !cm_comp_load(c,0));
        assert(!cm_comp_draw(c,10,10,100,20,128));
        const int32_t box[1][4]={{10,10,110,30}};
        assert(!cm_comp_present(c,box,1) && !cm_comp_finish(c));
        cm_comp_get_stats(c,&st);
        assert(model.gpu.draws>draws && model.gpu.rejected==rejected);
        assert(!st.error && !st.fallback_mask && !st.software_spans);
        cm_comp_close(c);
    }
    puts("PASS fx-savagefam round 3: desktop compositor QUERY/OPEN/textured alpha draw/present all seven chipsets, no software fallback, D24 negotiation, SuperSavage D16 unchanged");
    free(small); free(img); free(model.texture); free(service);
    return 0;
}
