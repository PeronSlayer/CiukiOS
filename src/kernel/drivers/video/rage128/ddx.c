/* Presenter events on the upstream DDX. SPDX-License-Identifier: GPL-2.0-only */
#include "ddx.h"
#include <ciuki/kpages.h>
#if __STDC_HOSTED__
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
/* ---- arena ---- */
struct chunk { uint32_t bytes; uint32_t used; }; /* payload follows; 8-byte header, 16-byte grain */
static struct chunk *next_chunk(struct r128_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + R128_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}
/* lowmem2: the backing is a NORMAL page run held only while the port has
 * live blocks (xddx_open's record lives until xddx_destroy), so only the
 * present card's driver pays, and never inside the 16 MiB boot map. */
int r128_arena_reserve(struct r128_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(R128_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void r128_arena_trim(struct r128_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, R128_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *r128_arena_alloc(struct r128_arena *a, size_t bytes)
{
    if (!bytes || bytes > R128_ARENA_BYTES) { a->refused++; return 0; }
    if (r128_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = R128_ARENA_BYTES - sizeof(*first); first->used = 0;
        a->ready = true; a->in_use = 0;
    }
    uint32_t need = (uint32_t)((bytes + 15) & ~(size_t)15) + 8;
    for (struct chunk *c = (struct chunk *)(void *)a->bytes; c; c = next_chunk(a, c)) {
        if (c->used) continue;
        for (struct chunk *n = next_chunk(a, c); n && !n->used; n = next_chunk(a, c)) c->bytes += sizeof(*n) + n->bytes;
        if (c->bytes < need) continue;
        if (c->bytes >= need + sizeof(*c) + 24) {
            struct chunk *rest = (struct chunk *)(void *)((uint8_t *)c + sizeof(*c) + need);
            rest->bytes = c->bytes - need - sizeof(*rest); rest->used = 0;
            c->bytes = need;
        }
        c->used = 1;
        a->in_use += c->bytes;
        if (a->in_use > a->peak) a->peak = a->in_use;
        return c + 1;
    }
    a->refused++;
    r128_arena_trim(a);
    return 0;
}
void r128_arena_free(struct r128_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + R128_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    r128_arena_trim(a);
}


static struct xddx *port;
static bool mode_lease;
/* fx-e500cursor round 2: upstream's own switch (r128_driver.c 1239-1244:
 * info->swCursor, no R128CursorInit), so the port never stores a cursor
 * image through the aperture. Options must outlive the port. */
static bool software_cursor;
static const struct xddx_option software_cursor_option[]={{"SWcursor","on"}};
static int port_open(const struct xddx_pci *pci,const struct xddx_services *sv)
{ return r128_port_open(pci,sv,software_cursor?software_cursor_option:NULL,software_cursor?1:0,&port); }
void r128_ddx_software_cursor(bool on){software_cursor=on;}
void r128_ddx_info(struct r128_port_info *out){r128_port_info(port,out);}
static uint8_t source_bits[512],mask_bits[512];
static int finish(struct r128_engine *s,int e)
{
    if(e){s->cpu_safe=false;s->active=false;s->quarantined=true;s->reason=r128_port_fault(port);if(!s->reason)s->reason="ddx_failed";return e;}
    s->cpu_safe=true;return 0;
}
static bool access(struct r128_engine *s)
{ return s && s->io.valid && s->io.valid(s->io.ctx); }
/* Cursor/DPMS success does not prove engine idle. Preserve the existing
 * CPU access proof; only a transport fault may withdraw it here. */
static int control_result(struct r128_engine *s,int e)
{ return e && e!=-EINVAL && e!=-EOPNOTSUPP ? finish(s,e) : e; }
static int sync_ddx(void *ctx)
{
    struct r128_engine *s=ctx;
    if(!access(s))return finish(s,-EIO);
    if(s->dma_idle){int e=s->dma_idle(s->dma_context);if(e)return finish(s,e);}
    return finish(s,r128_port_sync(port));
}
static bool resident_rect(struct r128_engine *s,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>=0 && r->height>=0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->fb.height ||
         (s->resident_end && (uint32_t)r->y>=s->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->resident_end));
}
static int fill_ddx(void *ctx,const struct fb_rect *r,uint32_t color)
{
    struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!resident_rect(s,r))return -EOPNOTSUPP;
    if(!access(s))return finish(s,-EIO);
    s->cpu_safe=false;int e=r128_port_fill(port,r->x,r->y,r->width,r->height,color);
    if(e==-EOPNOTSUPP || e==-EINVAL){s->cpu_safe=true;return e;}
    if(!e)e=r128_port_sync(port);if(!e)s->operations++;return finish(s,e);
}
static int copy_ddx(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!resident_rect(s,r))return -EOPNOTSUPP;
    if(!access(s))return finish(s,-EIO);
    struct fb_rect dst={x,y,r->width,r->height};if(!resident_rect(s,&dst))return -EOPNOTSUPP;
    s->cpu_safe=false;int e=r128_port_copy(port,r->x,r->y,x,y,r->width,r->height);
    if(e==-EOPNOTSUPP || e==-EINVAL){s->cpu_safe=true;return e;}
    if(!e)e=r128_port_sync(port);if(!e)s->operations++;return finish(s,e);
}
static int pattern_ddx(void *ctx,const struct fb_rect *r,const uint8_t p[8],uint32_t fg,uint32_t bg)
{
    struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!resident_rect(s,r))return -EOPNOTSUPP;
    if(!access(s))return finish(s,-EIO);
    s->cpu_safe=false;int e=r128_port_pattern(port,r->x,r->y,r->width,r->height,p,fg,bg);
    if(e==-EOPNOTSUPP || e==-EINVAL){s->cpu_safe=true;return e;}
    if(!e)e=r128_port_sync(port);if(!e)s->operations++;return finish(s,e);
}
static uint8_t reverse(uint8_t v)
{ v=(uint8_t)((v&0x55)<<1|(v>>1&0x55));v=(uint8_t)((v&0x33)<<2|(v>>2&0x33));return (uint8_t)(v<<4|v>>4); }
static uint32_t rgb(struct r128_engine *s,uint32_t p)
{
    if(s->fb.bpp>16)return p&0xffffff;
    unsigned r=(p>>s->fb.red_pos)&31,g=(p>>s->fb.green_pos)&((1u<<s->fb.green_size)-1),b=p&31;
    unsigned green=s->fb.green_size==5?(g<<3|g>>2):(g<<2|g>>4);
    return (r<<3|r>>2)<<16|green<<8|(b<<3|b>>2);
}
static int cursor_set_ddx(void *ctx,const struct accel_cursor *c)
{
    struct r128_engine *s=ctx;if(!s->active||s->quarantined||!c)return -EINVAL;
    if(!access(s))return finish(s,-EIO);
    memset(source_bits,0,sizeof(source_bits));memset(mask_bits,0,sizeof(mask_bits));
    for(unsigned y=0;y<32;y++)for(unsigned b=0;b<4;b++) {
        source_bits[y*8+b]=reverse((uint8_t)(c->image[y]>>(24-8*b)));
        mask_bits[y*8+b]=reverse((uint8_t)(c->mask[y]>>(24-8*b)));
    }
    int e=r128_port_cursor_image(port,source_bits,mask_bits);
    if(!e)e=r128_port_cursor_colors(port,rgb(s,c->background),rgb(s,c->foreground));
    s->cursor_loaded=!e;return control_result(s,e);
}
static int cursor_move_ddx(void *ctx,int32_t x,int32_t y)
{ struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!access(s))return finish(s,-EIO);return control_result(s,r128_port_cursor_move(port,x,y)); }
static int cursor_show_ddx(void *ctx,bool show)
{ struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!access(s))return finish(s,-EIO);int e=r128_port_cursor_show(port,show);if(!e)s->cursor_hidden=!show;return control_result(s,e); }
static int dpms_ddx(void *ctx,int mode)
{ struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;
    if(!access(s))return finish(s,-EIO);return control_result(s,r128_port_dpms(port,mode)); }
static bool cpu_ready_ddx(void *ctx){return ((struct r128_engine *)ctx)->cpu_safe;}
static unsigned caps_ddx(void *ctx)
{ struct r128_engine *s=ctx;struct r128_port_info i;r128_port_info(port,&i);return s->active&&!s->quarantined&&access(s)?(i.accel?1u:0u)|(i.hw_cursor?2u:0u):0; }
static int stop_ddx(void *ctx)
{
    struct r128_engine *s=ctx;int e=sync_ddx(ctx);if(e)return e;
    e=r128_port_cursor_show(port,false);if(e && e!=-EOPNOTSUPP)return finish(s,e);
    s->cursor_hidden=true;if(mode_lease){s->active=false;s->touched=false;return 0;}
    e=r128_port_leave(port);if(e)return finish(s,e);
    s->active=false;s->touched=false;return 0;
}
void r128_ddx_close(void){if(port)r128_port_destroy(port);port=NULL;mode_lease=false;}
bool r128_ddx_leased(void){return mode_lease;}
int r128_ddx_mode(const struct xddx_pci *pci,const struct xddx_services *sv,unsigned w,unsigned h,unsigned bpp,unsigned pitch)
{
    if(!pci || (bpp!=8 && bpp!=16 && bpp!=24 && bpp!=32) || pitch%(bpp/8))return -EINVAL;
    struct xddx_layout l={bpp,bpp==32?24:bpp,pitch/(bpp/8)};
    struct xddx_mode m={w,h,0};
    if(r128_port_mode_valid(pci->device,&l,&m,0))return -EINVAL;
    if(port) {
        struct r128_port_info info;r128_port_info(port,&info);
        if(r128_port_fault(port))return -EIO;
        if(info.state==XDDX_ACTIVE && (info.bpp!=bpp || info.pitch_bytes!=pitch)) {
            /* A fresh server configuration keeps the NORMAL arena bounded.
             * LeaveVT restores the same firmware snapshot before re-probing. */
            int e=r128_port_leave(port);if(e)return e;r128_ddx_close();
        }
    }
    if(!port){int e=port_open(pci,sv);if(e)return e;}
    mode_lease=true;return r128_port_enter(port,&l,&m);
}
int r128_ddx_mode_end(void)
{
    if(!mode_lease || !port)return 0;
    struct r128_port_info i;r128_port_info(port,&i);
    int e=i.state==XDDX_ACTIVE?r128_port_leave(port):r128_port_fault(port)?-EIO:0;
    if(!e)r128_ddx_close();return e;
}
static int reclaim_ddx(void *ctx) { (void)ctx;return r128_port_reclaim(port); }
/* fx-xddxinteg round 2: the accel_ops the native owner (engine.c) has and
 * the DDX owner must keep. set_pause (base 536f21b54): the 1 ms slices of
 * r128_engine_idle_2d, which the Mesa owner's engine_idle runs on this
 * engine record. wait_vblank (fx-deskaccel): the driver's own
 * R128WaitForVerticalSync (r128_port_wait_vblank). panic_home (fx-legacydrm
 * round 5): r128_engine_panic_home, register writes only. */
static void set_pause_ddx(void *ctx,int (*pause)(void *),void *arg)
{ struct r128_engine *s=ctx;s->pause=pause;s->pause_arg=arg; }
static int wait_vblank_ddx(void *ctx)
{
    struct r128_engine *s=ctx;if(!s->active||s->quarantined)return -EOPNOTSUPP;
    if(!access(s))return finish(s,-EIO);
    /* Between power(false) and power(true) the VT is the firmware's. */
    struct r128_port_info i;r128_port_info(port,&i);if(i.state!=XDDX_ACTIVE)return -EOPNOTSUPP;
    return control_result(s,r128_port_wait_vblank(port));
}
int r128_ddx_resident_rows(struct r128_engine *s,uint32_t first,uint32_t end)
{
    if(!s || !s->active || s->quarantined || !port)return -EOPNOTSUPP;
    int e=r128_port_resident_rows(port,end);
    if(!e){s->resident_first=first;s->resident_end=end;}return e;
}
static int flip_ddx(void *ctx,uint32_t row,bool wait)
{
    struct r128_engine *s=ctx;
    if(!s->active || s->quarantined || !access(s))return -EOPNOTSUPP;
    if(row && (!s->resident_end || row<s->resident_first ||
        (uint64_t)row+s->fb.height>s->resident_end))return -EINVAL;
    if(row)s->resident_scanout=true;
    int e=r128_port_adjust_frame(port,row);if(!e)s->scanout_row=row;
    if(!e && wait)e=wait_vblank_ddx(s);return e;
}

/* fx-xddxinteg round 2: accel_ops.power (fx-legacydrm round 5 gave the
 * native owner one: docs/design/mesa-drm-port.md L.11, L.7.3 P2). Presenter
 * held by fbdev's power transaction. xf86-video-r128 6.12.1 registers no
 * PMEvent, so xorg-server 1.7.7 hw/xfree86/common/xf86PM.c suspend() runs
 * LeaveVT and resume() EnterVT; R128LeaveVT stops the CCE before
 * R128Restore and R128EnterVT starts it after the mode (r128_driver.c). The
 * Mesa owner keeps its DRI1 client across the pair (r128_mesa_owner_power:
 * false is the CCE stop, -EBUSY for a page-flipping client, nothing touched;
 * true the module's R128_INIT steps and the 2D registers back). suspend:
 * the engine idle, the client suspended, the cursor hidden, LeaveVT (the
 * PreInit firmware registers back). resume, after the firmware restored the
 * same mode: the attachment the owner's start runs (r128_port_attach: the
 * read-only proof of the restored scanout, then ScreenInit on it), the
 * client resumed. A failure is the owner's loss, as every DDX failure. */
extern int r128_mesa_owner_power(bool) __attribute__((weak));
static int power_ddx(void *ctx,bool resume)
{
    struct r128_engine *s=ctx;
    if(!s->active||s->quarantined||!port)return -ENODEV;
    if(mode_lease)return -EBUSY;   /* an application mode: its own transaction */
    if(!access(s))return finish(s,-EIO);
    if(!resume) {
        int e=sync_ddx(ctx);if(e)return e;
        e=r128_mesa_owner_power?r128_mesa_owner_power(false):0;
        if(e)return e;
        e=r128_port_cursor_show(port,false);if(e && e!=-EOPNOTSUPP)return finish(s,e);
        s->cursor_hidden=true;s->cursor_loaded=false;
        return finish(s,r128_port_leave(port));
    }
    const struct fb_device *fb=&s->fb;
    struct xddx_layout l={fb->bpp,fb->bpp==32||fb->bpp==24?24:fb->bpp==16&&fb->green_size==5?15:fb->bpp,fb->pitch/(fb->bpp/8)};
    struct xddx_mode m={fb->width,fb->height,0};
    s->cpu_safe=false;
    int e=r128_port_attach(port,&l,&m);
    if(!e) {
        struct r128_port_info i;r128_port_info(port,&i);
        if(!i.accel || i.pitch_bytes!=fb->pitch || i.width!=fb->width || i.height!=fb->height)e=-EIO;
    }
    if(e)return finish(s,e);
    s->cursor_hidden=true;s->cursor_loaded=false;   /* the presenter sets it again */
    e=r128_mesa_owner_power?r128_mesa_owner_power(true):0;
    return e?e:finish(s,0);
}
int r128_ddx_start(struct r128_engine *s,const struct xddx_pci *pci,const struct xddx_services *sv,
                   const struct fb_device *fb,struct r128_io io)
{
    if(!s || !fb || !r128_format(fb))return -EINVAL;
    s->ops=(struct accel_ops){.ctx=s,.sync=sync_ddx,.fill_rect=fill_ddx,.copy_rect=copy_ddx,
        .pattern_rect=pattern_ddx,.cursor_set=cursor_set_ddx,.cursor_move=cursor_move_ddx,.cursor_show=cursor_show_ddx,
        .dpms=dpms_ddx,.stop=stop_ddx,.capabilities=caps_ddx,.cpu_ready=cpu_ready_ddx,
        .set_pause=set_pause_ddx,.wait_vblank=wait_vblank_ddx,.flip=flip_ddx,.panic_home=r128_engine_panic_home,.power=power_ddx};
    if(!mode_lease)r128_ddx_close();
    s->fb=*fb;s->io=io;s->ddx_reclaim=reclaim_ddx;
    struct xddx_layout l={fb->bpp,fb->bpp==32||fb->bpp==24?24:fb->bpp==16&&fb->green_size==5?15:fb->bpp,fb->pitch/(fb->bpp/8)};
    struct xddx_mode m={fb->width,fb->height,0};
    int e=mode_lease?0:port_open(pci,sv);
    if(!e && !mode_lease){s->touched=true;s->cpu_safe=false;e=r128_port_attach(port,&l,&m);}
    if(e){s->reason="ddx_start_refused";if(!port || !r128_port_fault(port)){r128_ddx_close();s->touched=false;s->cpu_safe=true;}return e;}
    struct r128_port_info i;r128_port_info(port,&i);
    if(!i.accel || i.pitch_bytes!=fb->pitch || i.width!=fb->width || i.height!=fb->height)return finish(s,-EIO);
    s->touched=true;s->active=true;s->cpu_safe=true;s->cursor_hidden=true;s->reason="active";return 0;
}
