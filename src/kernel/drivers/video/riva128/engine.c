/* CiukiOS rectangle/cursor adaptation for the complete NV03 X.Org DDX.
 * Register programming belongs exclusively to xf86-video-nv 2.1.17.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include "nv3.h"

static int map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct nv3_engine *s=ctx;
    const struct xddx_pci *p=s->io.pci;
    *out=0;
    if (kind==XDDX_MAP_VGA) {
        if (physical!=0xa0000 || bytes!=0x10000 || !s->io.vga) return -EIO;
        *out=s->io.vga;
        return 0;
    }
    bool registers=physical>=p->bar0 && bytes<=0x1000000 && physical-p->bar0<=0x1000000-bytes;
    bool instance=physical==p->bar[1]+NV3_INSTANCE && bytes==NV3_INSTANCE_BYTES;
    bool frame=kind==XDDX_MAP_FRAMEBUFFER && physical==p->bar[1] && bytes==s->ram_bytes;
    if (!registers && !instance && !frame) return -EINVAL;
    /* The generated views never dereference a register or framebuffer
     * mapping directly. These opaque physical-address tokens preserve the
     * DDX's pointer arithmetic; checked physical_read/write use the actual
     * small UC windows the registry owner mapped. VGA font memory above is
     * the only directly accessed aperture. ShadowFB/Rotate are refused. */
    *out=(void *)(uintptr_t)physical;
    return 0;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *p,uint32_t bytes)
{ (void)ctx; (void)kind; (void)p; (void)bytes; /* owner releases its leases after idle proof */ }
static bool logical(struct nv3_engine *s,uint64_t physical,unsigned width,uint32_t *offset)
{
    const struct xddx_pci *p=s->io.pci;
    if ((width!=8 && width!=16 && width!=32) || (physical&(width/8-1))) return false;
    if (physical>=p->bar[1]+NV3_INSTANCE && physical+width/8<=p->bar[1]+NV3_INSTANCE+NV3_INSTANCE_BYTES)
        *offset=(uint32_t)(physical-p->bar[1]);
    else if (physical>=p->bar0 && physical+width/8<=p->bar0+0x1000000) *offset=(uint32_t)(physical-p->bar0);
    else return false;
    return true;
}
static int physical_read(void *ctx,uint64_t physical,unsigned width,uint32_t *value)
{
    struct nv3_engine *s=ctx; uint32_t offset;
    if (!logical(s,physical,width,&offset)) return -EINVAL;
    if (s->pause && (++s->poll_reads&63u)==0) {
        uint64_t now=s->io.now_us(s->io.ctx);
        if (now-s->poll_slice>=1000u) {
            int e=s->pause(s->pause_ctx); s->poll_slice=now;
            if(e)return e;
        }
    }
    *value=width==8 ? s->io.read8(s->io.ctx,offset) : width==16 ? s->io.read16(s->io.ctx,offset) :
        s->io.read32(s->io.ctx,offset);
    return 0;
}
static int physical_write(void *ctx,uint64_t physical,unsigned width,uint32_t value)
{
    struct nv3_engine *s=ctx; uint32_t offset;
    if (!logical(s,physical,width,&offset) || width==16) return -EINVAL;
    if ((offset>=NV3_PFIFO && offset<NV3_PFIFO+0x2000) ||
        (offset>=NV3_PGRAPH && offset<NV3_PGRAPH+0x2000) ||
        (offset>=NV3_FIFO && offset<NV3_FIFO+0x10000)) { s->touched=true; s->cpu_safe=false; }
    if (width==8) s->io.write8(s->io.ctx,offset,(uint8_t)value);
    else s->io.write32(s->io.ctx,offset,value);
    return 0;
}
static uint32_t reg_read(void *ctx,uint32_t offset,unsigned width)
{
    struct nv3_engine *s=ctx; uint32_t value=UINT32_MAX;
    (void)physical_read(ctx,s->io.pci->bar0+offset,width,&value); return value;
}
static void reg_write(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{ struct nv3_engine *s=ctx; (void)physical_write(ctx,s->io.pci->bar0+offset,width,value); }
static uint8_t port_in(void *ctx,uint16_t port)
{ struct nv3_engine *s=ctx; return s->io.port_in ? s->io.port_in(s->io.ctx,port) : 0xff; }
static void port_out(void *ctx,uint16_t port,uint8_t value)
{ struct nv3_engine *s=ctx; if(s->io.port_out)s->io.port_out(s->io.ctx,port,value); }
static uint64_t clock_us(void *ctx)
{ struct nv3_engine *s=ctx; return s->io.now_us(s->io.ctx); }
static void delay(void *ctx,unsigned us)
{ struct nv3_engine *s=ctx; if(s->io.delay_us(s->io.ctx,us))s->reason="delay_failed"; }
static void *allocate(void *ctx,size_t bytes)
{
    struct nv3_engine *s=ctx;
    size_t charge=(bytes+4095u)&~(size_t)4095u;
    if (!bytes || bytes>1024u*1024u || charge>1024u*1024u-s->allocated) return 0;
    void *p=kpages_alloc(bytes);
    if(p)s->allocated+=charge;
    return p;
}
static void deallocate(void *ctx,void *p,size_t bytes)
{
    struct nv3_engine *s=ctx;
    if(!p)return;
    kpages_free(p,bytes); s->allocated-=(bytes+4095u)&~(size_t)4095u;
}
bool nv3_mode_supported(const struct fb_device *f)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch || f->bpp%8 || !f->bpp) return false;
    unsigned depth=f->bpp==8 ? 8 : f->bpp==16 ? 15 : 24;
    if (f->bpp!=8 && !(f->blue_pos==0 &&
        ((depth==15 && f->red_pos==10 && f->green_pos==5 && f->red_size==5 && f->green_size==5 && f->blue_size==5) ||
         (f->bpp==32 && f->red_pos==16 && f->green_pos==8 && f->red_size==8 && f->green_size==8 && f->blue_size==8)))) return false;
    unsigned bytes=f->bpp/8;
    if (f->pitch%bytes || (uint64_t)f->pitch*f->height>f->size) return false;
    struct xddx_layout l={f->bpp,depth,f->pitch/bytes};
    struct xddx_mode m={f->width,f->height,0};
    return !riva_port_mode_valid(0x18,&l,&m,0);
}
void nv3_engine_quarantine(struct nv3_engine *s,const char *why)
{
    s->active=false;s->quarantined=true;s->cpu_safe=false;s->reason=why;s->fallbacks++;
    if(s->port && !riva_port_cursor_off(s->port))s->cursor_hidden=true;
}
static int completed(struct nv3_engine *s,int error)
{
    if(error && error!=-EOPNOTSUPP && error!=-EINVAL)nv3_engine_quarantine(s,error==-ETIMEDOUT ? "engine_timeout" : "engine_fault");
    else if(!error)s->cpu_safe=true;
    return error;
}
static int sync_engine(void *ctx)
{
    struct nv3_engine *s=ctx; s->waits++;
    if(!s->port)return s->cpu_safe ? 0 : -EIO;
    /* A fresh idle proof may make CPU fallback safe, but never unquarantines
     * the engine. The display owner retains all mappings until this proof. */
    riva_port_fault_clear(s->port);
    return completed(s,riva_port_idle(s->port));
}
static int usable(struct nv3_engine *s)
{ return s->active && !s->quarantined && s->port ? 0 : -EIO; }
static bool resident_rect(struct nv3_engine *s,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>=0 && r->height>=0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->fb.height ||
         (s->resident_end && (uint32_t)r->y>=s->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->resident_end));
}
static int fill(void *ctx,const struct fb_rect *r,uint32_t c)
{
    struct nv3_engine *s=ctx; if(!resident_rect(s,r))return -EOPNOTSUPP;if(usable(s))return -EIO;
    s->operations++; return completed(s,riva_port_fill(s->port,r->x,r->y,r->width,r->height,c));
}
static int copy(void *ctx,const struct fb_rect *r,int x,int y)
{
    struct nv3_engine *s=ctx; if(!resident_rect(s,r))return -EOPNOTSUPP;if(usable(s))return -EIO;
    struct fb_rect dst={x,y,r->width,r->height};if(!resident_rect(s,&dst))return -EOPNOTSUPP;
    s->operations++; return completed(s,riva_port_copy(s->port,r->x,r->y,x,y,r->width,r->height));
}
static int pattern(void *ctx,const struct fb_rect *r,const uint8_t *b,uint32_t fg,uint32_t bg)
{
    struct nv3_engine *s=ctx; if(!resident_rect(s,r) || !b)return -EOPNOTSUPP;if(usable(s))return -EIO;
    s->operations++; return completed(s,riva_port_pattern(s->port,r->x,r->y,r->width,r->height,b,fg,bg));
}
static uint32_t rgb(const struct fb_device *f,uint32_t c)
{
    if(f->bpp==32)return c&0xffffff;
    unsigned r=(c>>f->red_pos)&31,g=(c>>f->green_pos)&31,b=c&31;
    return ((r<<3)|(r>>2))<<16|((g<<3)|(g>>2))<<8|(b<<3)|(b>>2);
}
static int cursor_set(void *ctx,const struct accel_cursor *shape)
{
    struct nv3_engine *s=ctx;
    if(usable(s) || !shape || (s->fb.bpp==8 && !shape->exact_rgb))return -EOPNOTSUPP;
    uint8_t source[512]={0},mask[512]={0};
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++) {
        /* Ciuki cursor rows use MSB-first 32-bit words. X uses LSB-first bytes. */
        unsigned bit=31-x;
        if(shape->mask[y]&(1u<<bit))mask[y*8+x/8]|=(uint8_t)(1u<<(x&7));
        if(shape->image[y]&(1u<<bit))source[y*8+x/8]|=(uint8_t)(1u<<(x&7));
    }
    int e=riva_port_cursor_show(s->port,false);
    if(!e)e=riva_port_cursor_colors(s->port,shape->exact_rgb?shape->background_rgb:rgb(&s->fb,shape->background),
        shape->exact_rgb?shape->foreground_rgb:rgb(&s->fb,shape->foreground));
    if(!e)e=riva_port_cursor_image(s->port,source,mask);
    if(!e)s->cursor_loaded=true;
    return completed(s,e);
}
static int cursor_move(void *ctx,int x,int y)
{
    struct nv3_engine *s=ctx;
    if(usable(s))return -EIO;
    if(x < -32768 || x>32767 || y < -32768 || y>32767)return -EOPNOTSUPP;
    return completed(s,riva_port_cursor_move(s->port,x,y));
}
static int cursor_show(void *ctx,bool on)
{
    struct nv3_engine *s=ctx;
    if(!s->port)return on ? -EIO : 0;
    if(on && (usable(s) || !s->cursor_loaded))return -EIO;
    int e=riva_port_cursor_show(s->port,on);
    if(!e)s->cursor_hidden=!on;
    return completed(s,e);
}
static int cursor_off(void *ctx)
{ struct nv3_engine *s=ctx;return s->port?riva_port_cursor_off(s->port):0; }
static bool ready(void *ctx) { return ((struct nv3_engine *)ctx)->cpu_safe; }
static unsigned capabilities(void *ctx)
{
    struct nv3_engine *s=ctx;
    if(usable(s))return 0;
    struct riva_port_info i; riva_port_info(s->port,&i);
    return (i.accel ? 1u : 0) | (i.cursor ? 2u : 0);
}
static int dpms(void *ctx,int mode)
{ struct nv3_engine *s=ctx; return usable(s)?-EIO:completed(s,riva_port_dpms(s->port,mode)); }
static void pause_hook(void *ctx,int (*pause)(void *),void *opaque)
{ struct nv3_engine *s=ctx; s->pause=pause; s->pause_ctx=opaque; }
static int stop(void *ctx)
{
    struct nv3_engine *s=ctx;
    int e=sync_engine(s);
    if(e || !s->cpu_safe)return e ? e : -EIO;
    e=riva_port_restore_failed(s->port);
    if(e)return completed(s,e);
    if(s->mode_lease) {
        e=cursor_show(s,false);
        if(!e)s->active=false;
        return e;
    }
    struct riva_port_info info;riva_port_info(s->port,&info);
    if(info.state==XDDX_ACTIVE)e=riva_port_leave(s->port);
    if(e)return completed(s,e);
    e=sync_engine(s);
    if(e)return e;
    e=riva_port_destroy(s->port);
    if(e)return completed(s,e);
    s->port=0;
    s->active=s->touched=s->configured=false;s->cpu_safe=true;
    return 0;
}
int nv3_resident_rows(struct nv3_engine *s,uint32_t first,uint32_t end)
{
    if(usable(s))return -EOPNOTSUPP;
    int e=riva_port_resident_rows(s->port,end);
    if(!e){s->resident_first=first;s->resident_end=end;}return e;
}
static int wait_vblank(void *ctx)
{ struct nv3_engine *s=ctx;return usable(s)?-EOPNOTSUPP:riva_port_wait_vblank(s->port); }
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct nv3_engine *s=ctx;if(usable(s))return -EOPNOTSUPP;
    if(row && (!s->resident_end || row<s->resident_first ||
        (uint64_t)row+s->fb.height>s->resident_end))return -EINVAL;
    if(row)s->resident_scanout=true;
    int e=riva_port_adjust_frame(s->port,row);if(!e)s->scanout_row=row;
    if(!e && wait)e=wait_vblank(s);return e;
}
static void panic_home(void *ctx)
{
    struct nv3_engine *s=ctx;if(!s || !s->touched || !s->io.write8 || !s->io.read8)return;
    /* riva_hw.c SetStartAddress: clear the dword address, preserve the
     * unrelated extended CRTC fields. Page-aligned flips have no pixel pan. */
    s->io.write8(s->io.ctx,NV3_CRTC_INDEX,0x1f);s->io.write8(s->io.ctx,NV3_CRTC_DATA,0x57);
    s->io.write8(s->io.ctx,NV3_CRTC_INDEX,0x0d);s->io.write8(s->io.ctx,NV3_CRTC_DATA,0);
    s->io.write8(s->io.ctx,NV3_CRTC_INDEX,0x0c);s->io.write8(s->io.ctx,NV3_CRTC_DATA,0);
    s->io.write8(s->io.ctx,NV3_CRTC_INDEX,0x19);
    uint8_t ext=s->io.read8(s->io.ctx,NV3_CRTC_DATA);
    s->io.write8(s->io.ctx,NV3_CRTC_DATA,ext&~0x1fu);
    s->io.write8(s->io.ctx,NV3_CRTC_INDEX,0x2d);ext=s->io.read8(s->io.ctx,NV3_CRTC_DATA);
    s->io.write8(s->io.ctx,NV3_CRTC_DATA,ext&~0x60u);s->scanout_row=0;
}
static int initialize(struct nv3_engine *s,const struct nv3_io *io,const struct fb_device *fb,uint32_t ram,bool program)
{
    if(!s || !io || !io->pci || !nv3_mode_supported(fb) || ram<=0x8000 || fb->size>ram-0x8000)return -EOPNOTSUPP;
    if(s->port)return -EBUSY;
    memset(s,0,sizeof(*s));s->io=*io;s->fb=*fb;s->ram_bytes=ram;s->cpu_safe=true;
    s->services=(struct xddx_services){.ctx=s,.map=map,.unmap=unmap,.reg_read=reg_read,.reg_write=reg_write,
        .port_in=port_in,.port_out=port_out,.delay_us=delay,.now_us=clock_us,.alloc=allocate,.free=deallocate,
        .physical_read=physical_read,.physical_write=physical_write};
    s->ops=(struct accel_ops){.ctx=s,.sync=sync_engine,.fill_rect=fill,.copy_rect=copy,.pattern_rect=pattern,
        .cursor_set=cursor_set,.cursor_move=cursor_move,.cursor_show=cursor_show,.stop=stop,
        .capabilities=capabilities,.cpu_ready=ready,.set_pause=pause_hook,.dpms=dpms,.cursor_off=cursor_off,.flip=flip,.wait_vblank=wait_vblank,.panic_home=panic_home};
    int e=riva_port_open(io->pci,&s->services,0,0,&s->port);
    if(!e)riva_port_expect_vram(s->port,ram);
    unsigned depth=fb->bpp==8?8:fb->bpp==16?15:24;
    struct xddx_layout l={fb->bpp,depth,fb->pitch/(fb->bpp/8)};
    struct xddx_mode m={fb->width,fb->height,0};
    if(!e)e=program?riva_port_enter(s->port,&l,&m):riva_port_attach(s->port,&l,&m);
    if(!e) {
        struct riva_port_info i;riva_port_info(s->port,&i);
        if(i.width!=fb->width || i.height!=fb->height || i.pitch!=fb->pitch || i.bpp!=fb->bpp || i.vram_bytes!=ram)e=-EIO;
    }
    if(!e){s->active=s->configured=true;e=sync_engine(s);}
    if(e && s->port && !s->touched && !riva_port_destroy(s->port))s->port=0;
    if(e && s->touched)nv3_engine_quarantine(s,e==-ETIMEDOUT ? "engine_timeout" : "ddx_refused");
    return e;
}
int nv3_engine_init(struct nv3_engine *s,const struct nv3_io *io,const struct fb_device *fb,uint32_t ram)
{ return initialize(s,io,fb,ram,false); }
int nv3_engine_mode_init(struct nv3_engine *s,const struct nv3_io *io,const struct fb_device *fb,uint32_t ram)
{
    int e=initialize(s,io,fb,ram,true);
    if(!e)s->mode_lease=true;
    return e;
}
int nv3_engine_resume(struct nv3_engine *s,const struct fb_device *fb)
{
    struct riva_port_info i;
    if(!s || !s->mode_lease || !s->port || s->quarantined || !nv3_mode_supported(fb))return -EIO;
    riva_port_info(s->port,&i);
    if(i.state!=XDDX_ACTIVE || i.width!=fb->width || i.height!=fb->height || i.bpp!=fb->bpp || i.pitch!=fb->pitch)return -EIO;
    s->fb=*fb;s->active=s->touched=s->configured=true;
    return sync_engine(s);
}
int nv3_engine_cursor_test(struct nv3_engine *s,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    if(!s || usable(s))return -EOPNOTSUPP;
    if(s->io.now_us(s->io.ctx)>=deadline)return -ETIMEDOUT;
    if(cancel && cancel(ctx))return -EINTR;
    struct accel_cursor c={.foreground=0xffffff,.foreground_rgb=0xffffff,.exact_rgb=true};
    c.mask[0]=c.image[0]=0x80000000u;
    int e=0;
    for(unsigned step=0;step<4 && !e;step++) {
        if(s->io.now_us(s->io.ctx)>=deadline)return -ETIMEDOUT;
        if(cancel && cancel(ctx))return -EINTR;
        e=step==0?cursor_show(s,false):step==1?cursor_set(s,&c):step==2?cursor_move(s,0,0):cursor_show(s,true);
    }
    int hidden=cursor_show(s,false);
    return e?e:hidden;
}
