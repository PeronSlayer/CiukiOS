/* CiukiOS events and pixel/cursor conversion on the complete SiS DDX.
 * No register programming. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "sis.h"
#include "../../../../../third_party/xf86-video-sis-0.12.0/ciuki/sis_port.h"
static int service_result(struct sis_engine *s,int e) { return s->access_failed ? -EIO : e; }
static int sync_ddx(void *ctx)
{
    struct sis_engine *s=ctx;
    return s->ddx ? service_result(s,sis_port_sync(s->ddx)) : s->cpu_safe ? 0 : -EIO;
}
static int stop_ddx(void *ctx)
{
    struct sis_engine *s=ctx;
    if (!s->ddx) return 0;
    int e=service_result(s,sis_port_sync(s->ddx));
    if (!e) e=service_result(s,sis_port_leave(s->ddx));
    if (!e) e=service_result(s,sis_port_close(s->ddx));
    if (e) return e;
    sis_port_destroy(s->ddx); s->ddx=0;
    return 0;
}
static int fill_ddx(void *ctx,const struct fb_rect *r,uint32_t color)
{ struct sis_engine *s=ctx; return service_result(s,sis_port_fill(s->ddx,r->x,r->y,r->width,r->height,color)); }
static int copy_ddx(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ struct sis_engine *s=ctx; return service_result(s,sis_port_copy(s->ddx,r->x,r->y,x,y,r->width,r->height)); }
static int pattern_ddx(void *ctx,const struct fb_rect *r,const uint8_t p[8],uint32_t fg,uint32_t bg)
{ struct sis_engine *s=ctx; return service_result(s,sis_port_pattern(s->ddx,r->x,r->y,r->width,r->height,p,fg,bg)); }
static uint32_t rgb(const struct sis_engine *s,uint32_t pixel)
{
    if (s->fb.bpp==32) return pixel&0xffffff;
    unsigned r=pixel>>11&31,g=pixel>>5&63,b=pixel&31;
    return ((r*255+15)/31<<16)|((g*255+31)/63<<8)|(b*255+15)/31;
}
static int cursor_ddx(void *ctx,const struct accel_cursor *c)
{
    struct sis_engine *s=ctx;
    uint8_t source[512]={0}, mask[512]={0};
    /* CiukiOS: bit 31 is leftmost; X bitmap input: bit 0 of each byte. */
    for (unsigned y=0;y<32;y++) for(unsigned x=0;x<32;x++) {
        uint32_t bit=1u<<(31-x);
        if(c->mask[y]&bit) mask[y*8+x/8]|=(uint8_t)(1u<<(x&7));
        if(c->image[y]&bit) source[y*8+x/8]|=(uint8_t)(1u<<(x&7));
    }
    int e=sis_port_cursor_show(s->ddx,false);
    if (!e) e=sis_port_cursor_colors(s->ddx,c->exact_rgb ? c->background_rgb : rgb(s,c->background),
                                                       c->exact_rgb ? c->foreground_rgb : rgb(s,c->foreground));
    if (!e) e=sis_port_cursor_image(s->ddx,source,mask);
    return service_result(s,e);
}
static int move_ddx(void *ctx,int32_t x,int32_t y)
{ struct sis_engine *s=ctx; return service_result(s,sis_port_cursor_move(s->ddx,x,y)); }
static int show_ddx(void *ctx,bool show)
{ struct sis_engine *s=ctx; return service_result(s,sis_port_cursor_show(s->ddx,show)); }
static int power_ddx(void *ctx,int mode) { struct sis_engine *s=ctx; return service_result(s,sis_port_dpms(s->ddx,mode)); }
static int vblank_ddx(void *ctx) { struct sis_engine *s=ctx; return service_result(s,sis_port_wait_vblank(s->ddx)); }
static int lend_ddx(struct sis_engine *s,bool take) { return s->ddx ? service_result(s,sis_port_lend(s->ddx,take)) : -ENODEV; }
static int queue3d_ddx(struct sis_engine *s,const uint32_t *words,unsigned count)
{ return s->ddx ? service_result(s,sis_port_queue3d(s->ddx,words,count)) : -ENODEV; }
static int copy3d_ddx(struct sis_engine *s,uint32_t src,uint32_t src_pitch,uint32_t dst,uint32_t dst_pitch,unsigned bpp,
                      const uint32_t (*rect)[6],unsigned count)
{ return s->ddx ? service_result(s,sis_port_copy3d(s->ddx,src,src_pitch,dst,dst_pitch,bpp,rect,count)) : -ENODEV; }
static int start_ddx(struct sis_engine *s)
{
    if (!s->ddx_pci || !s->ddx_services || s->ddx) return -EINVAL;
    const struct pci_func *p=s->ddx_pci;
    struct xddx_pci pci={.vendor=p->vendor,.device=p->device,.revision=p->revision,
        .bar0=p->bar[0]&~15u,.primary=true};
    pci.bar[0]=pci.bar0; pci.bar[1]=p->bar[1]&~15u; pci.bar[2]=p->bar[2]&~3u;
    pci.bar_bytes[0]=bootinfo_get()->display.vram_bytes; pci.bar_bytes[1]=SIS_MMIO_BYTES; pci.bar_bytes[2]=128;
    struct xddx_layout layout={s->fb.bpp,s->fb.bpp==32 ? 24u : s->fb.bpp,s->fb.pitch/(s->fb.bpp/8)};
    struct xddx_mode mode={s->fb.width,s->fb.height,0};
    s->access_failed=false;
    int e=sis_port_open(&pci,s->ddx_services,NULL,0,&s->ddx);
    if (e) return e;
    sis_port_subsystem(s->ddx,p->sub_vendor,p->sub_device);
    s->configured=s->touched=true; s->cpu_safe=false;
    e=service_result(s,sis_port_enter(s->ddx,&layout,&mode));
    struct sis_info info;
    sis_port_info(s->ddx,&info);
    if (!e && (!info.accel || info.vram_bytes!=bootinfo_get()->display.vram_bytes ||
        info.scratch_first<s->cursor_offset || info.pitch_bytes!=s->fb.pitch)) e=-EOPNOTSUPP;
    if (!e) e=service_result(s,sis_port_sync(s->ddx));
    if (e) {
        /* A failed PreInit made no persistent screen; close/destroy releases
         * allocations. A latched hardware fault retains all access. */
        if (!s->access_failed && !sis_port_fault(s->ddx)) {
            int closed=sis_port_close(s->ddx);
            if (!closed) { sis_port_destroy(s->ddx); s->ddx=0; s->configured=s->touched=false; s->cpu_safe=true; }
        }
        sis_quarantine(s,"ddx_start_failed"); return e;
    }
    s->active=s->cpu_safe=true; s->cursor_ok=info.cursor; s->reason="none";
    return 0;
}
void sis_ddx_bind(struct sis_engine *s,const struct pci_func *pci,const struct xddx_services *services)
{
    s->ddx_pci=pci; s->ddx_services=services; s->ddx_start=start_ddx; s->ddx_lend=lend_ddx; s->ddx_queue3d=queue3d_ddx; s->ddx_copy3d=copy3d_ddx;
    s->ddx_ops=(struct accel_ops){.ctx=s,.sync=sync_ddx,.fill_rect=fill_ddx,.copy_rect=copy_ddx,
        .pattern_rect=pattern_ddx,.cursor_set=cursor_ddx,.cursor_move=move_ddx,.cursor_show=show_ddx,
        .stop=stop_ddx,.wait_vblank=vblank_ddx,.dpms=power_ddx};
}
