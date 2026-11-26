/* Only display events and pixel layout validation; upstream programs the chip.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ddx.h"
#include <ciuki/kernel.h>
#if __STDC_HOSTED__
#include <errno.h>
#else
#include <ciuki/abi.h>
#endif
void i740_ddx_init(struct i740_ddx *d)
{memset(d,0,sizeof(*d));i740_platform_init(&d->platform);d->reason="pending";}
bool i740_ddx_describe(uint16_t device, const struct fb_device *f, uint32_t vram,
                       struct xddx_layout *l, struct xddx_mode *m)
{
    if(!f || !l || !m || !f->present || !f->pitch || !vram || f->size>vram)return false;
    unsigned bytes=f->bpp/8;
    if(f->bpp==8)*l=(struct xddx_layout){8,8,f->pitch};
    else if(f->bpp==16 && f->blue_pos==0 && f->blue_size==5 && f->green_pos==5 &&
        ((f->green_size==5 && f->red_pos==10) || (f->green_size==6 && f->red_pos==11)) && f->red_size==5)
        *l=(struct xddx_layout){16,f->green_size==5?15:16,f->pitch/2};
    else if((f->bpp==24 || f->bpp==32) && f->blue_pos==0 && f->blue_size==8 &&
        f->green_pos==8 && f->green_size==8 && f->red_pos==16 && f->red_size==8)
        *l=(struct xddx_layout){f->bpp,24,f->pitch/bytes};
    else return false;
    *m=(struct xddx_mode){f->width,f->height,0};
    return !(f->pitch%bytes) && (uint64_t)f->pitch*f->height<=f->size &&
        !i740_port_mode_valid(device,l,m,vram/1024);
}
static int failed(struct i740_ddx *d,int error)
{
    if(d->port && i740_port_fault(d->port)) {
        d->active=false;d->quarantined=true;d->reason=i740_port_fault(d->port);
    }
    return error;
}
int i740_ddx_stop(struct i740_ddx *d)
{
    if(!d)return -EINVAL;
    d->active=false;
    d->shape=false;
    if(d->port) {
        /* Only stop retries clear the fault, never an operation or a start.
         * destroy repeats the owner's independent idle proof before restoring
         * state. No submitted copy is ever replayed. */
        i740_port_fault_clear(d->port);
        int e=i740_port_destroy(d->port);
        if(e) {d->quarantined=true;d->reason=i740_port_fault(d->port);return e;}
        d->port=NULL;
    }
    int e=i740_platform_release(&d->platform,true);
    if(e) {d->quarantined=true;d->reason="release_unproved";return e;}
    d->application=false;
    if(!d->quarantined)d->reason="stopped";
    return 0;
}
int i740_ddx_suspend(struct i740_ddx *d)
{
    if(!d || !d->port || !d->application)return -EINVAL;
    d->active=false;d->shape=false;
    /* An explicit stop retry may prove idle; drawing never clears faults. */
    i740_port_fault_clear(d->port);
    int e=0;
    if(!i740_port_suspended(d->port)) {
        if(!i740_platform_live(&d->platform))e=-EIO;
        else e=i740_port_suspend(d->port);
    }
    if(!e)e=i740_platform_handoff(&d->platform,d->port);
    if(e) {d->quarantined=true;d->reason="handoff_unproved";return e;}
    d->reason="published";
    return 0;
}
int i740_ddx_reacquire(struct i740_ddx *d,const struct pci_func *pci,const struct fb_device *f,bool restore)
{
    if(!d || !pci || !f || !d->port || !d->application || !i740_port_suspended(d->port))return -EINVAL;
    if(d->quarantined && !restore)return -EIO;
    const struct xddx_pci *old=&d->platform.pci;
    if(pci->vendor!=old->vendor || pci->device!=old->device || pci->revision!=old->revision ||
        (pci->bar[0]&~15u)!=old->bar0 || (pci->bar[1]&~15u)!=old->bar[1])return -ENODEV;
    if(!restore) {
        struct xddx_layout l;struct xddx_mode m;
        if(!i740_ddx_describe(pci->device,f,d->platform.vram,&l,&m) ||
            l.bpp!=d->layout.bpp || l.depth!=d->layout.depth || l.pitch_pixels!=d->layout.pitch_pixels ||
            m.width!=d->mode.width || m.height!=d->mode.height)return -EOPNOTSUPP;
    }
    /* Finish a partial withdrawal before claiming the current generation.
     * The saved X allocations keep the pool alive throughout. */
    int e=i740_platform_handoff(&d->platform,d->port);
    if(!e)e=i740_platform_acquire(&d->platform,pci,f,d->platform.vram);
    if(e) {d->reason="reacquire_refused";return e;}
    if(restore)i740_port_fault_clear(d->port);
    e=i740_port_resume(d->port);
    if(e)return failed(d,e);
    d->active=!restore;d->shape=false;d->reason=restore?"restoring":"active";
    return 0;
}
int i740_ddx_start(struct i740_ddx *d,const struct pci_func *pci,const struct fb_device *f,uint32_t vram,bool app)
{
    if(!d || !pci || !d->platform.initialized)return -EINVAL;
    if(d->port || d->platform.acquired)return -EBUSY;
    if(d->quarantined)return -EIO;
    struct xddx_layout l;struct xddx_mode m;
    if(!i740_ddx_describe(pci->device,f,vram,&l,&m))return -EOPNOTSUPP;
    int e=i740_platform_acquire(&d->platform,pci,f,vram);
    if(e) {d->reason="transport_refused";return e;}
    e=i740_port_open(&d->platform.pci,&d->platform.services,NULL,0,&d->port);
    if(!e)e=app?i740_port_enter(d->port,&l,&m):i740_port_attach(d->port,&l,&m);
    if(e) {
        failed(d,e);
        int cleanup=i740_ddx_stop(d);
        if(!d->quarantined)d->reason="mode_refused";
        return cleanup?cleanup:e;
    }
    d->layout=l;d->mode=m;d->application=app;d->active=true;d->reason="active";
    return 0;
}
int i740_ddx_set_mode(struct i740_ddx *d,const struct fb_device *f)
{
    if(!d || !d->port || !d->active || !d->application || d->quarantined)return -EIO;
    if(!i740_platform_live(&d->platform)) {
        d->active=false;d->quarantined=true;d->reason="lease_stale";return -EIO;
    }
    struct xddx_layout l;struct xddx_mode m;
    if(!i740_ddx_describe(d->platform.pci.device,f,d->platform.vram,&l,&m))return -EOPNOTSUPP;
    int e=i740_port_enter(d->port,&l,&m);
    if(e)return failed(d,e);
    d->layout=l;d->mode=m;return 0;
}
static bool ready(struct i740_ddx *d)
{
    if(!d || !d->active || d->quarantined || !d->port)return false;
    if(!i740_platform_live(&d->platform)) {
        d->quarantined=true;d->active=false;d->reason="lease_stale";return false;
    }
    return true;
}
int i740_ddx_sync(struct i740_ddx *d)
{return ready(d)?failed(d,i740_port_idle(d->port)):-EIO;}
static bool rectangle(const struct i740_ddx *d,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(unsigned)r->x+(unsigned)r->width<=d->mode.width &&
        (uint64_t)(unsigned)r->y+(unsigned)r->height<=d->mode.height;
}
int i740_ddx_fill(struct i740_ddx *d,const struct fb_rect *r,uint32_t color)
{
    if(!ready(d))return -EIO;
    if(!rectangle(d,r))return -EOPNOTSUPP;
    return failed(d,i740_port_fill(d->port,r->x,r->y,r->width,r->height,color));
}
int i740_ddx_copy(struct i740_ddx *d,const struct fb_rect *r,int32_t x,int32_t y)
{
    if(!ready(d))return -EIO;
    if(!rectangle(d,r))return -EOPNOTSUPP;
    struct fb_rect dst={x,y,r->width,r->height};
    if(!rectangle(d,&dst))return -EOPNOTSUPP;
    return failed(d,i740_port_copy(d->port,r->x,r->y,x,y,r->width,r->height));
}
int i740_ddx_pattern(struct i740_ddx *d,const struct fb_rect *r,const uint8_t bits[8],uint32_t fg,uint32_t bg)
{
    if(!ready(d))return -EIO;
    if(!bits || !rectangle(d,r))return -EOPNOTSUPP;
    return failed(d,i740_port_pattern(d->port,r->x,r->y,r->width,r->height,bits,fg,bg));
}
static uint8_t reverse(uint8_t v)
{
    v=(uint8_t)((v&0x55)<<1 | (v>>1&0x55));
    v=(uint8_t)((v&0x33)<<2 | (v>>2&0x33));return (uint8_t)(v<<4 | v>>4);
}
static uint32_t rgb(const struct i740_ddx *d,uint32_t pixel)
{
    if(d->layout.depth==24)return pixel&0xffffff;
    unsigned green=d->layout.depth==15?5:6;
    unsigned r=pixel>>(5+green)&31,g=pixel>>5&((1u<<green)-1),b=pixel&31;
    return (r<<3|r>>2)<<16 | (g*255/((1u<<green)-1))<<8 | (b<<3|b>>2);
}
int i740_ddx_cursor_set(struct i740_ddx *d,const struct accel_cursor *c)
{
    if(!ready(d))return -EIO;
    if(!c)return -EINVAL;
    if(!(i740_port_capabilities(d->port)&2))return -EOPNOTSUPP;
    if(d->layout.depth==8 && !c->exact_rgb)return -EOPNOTSUPP; /* arbitrary application palette */
    memset(d->source,0,sizeof(d->source));memset(d->mask,0,sizeof(d->mask));
    for(unsigned y=0;y<32;y++)for(unsigned b=0;b<4;b++) {
        d->source[y*8+b]=reverse((uint8_t)(c->image[y]>>(24-8*b)));
        d->mask[y*8+b]=reverse((uint8_t)(c->mask[y]>>(24-8*b)));
    }
    int e=i740_port_cursor_show(d->port,false);
    if(!e)e=i740_port_cursor_image(d->port,d->source,d->mask);
    if(!e)e=i740_port_cursor_colors(d->port,c->exact_rgb?c->background_rgb:rgb(d,c->background),
        c->exact_rgb?c->foreground_rgb:rgb(d,c->foreground));
    d->shape=!e;return failed(d,e);
}
int i740_ddx_cursor_move(struct i740_ddx *d,int32_t x,int32_t y)
{
    if(!ready(d))return -EIO;
    if(!d->shape)return -EINVAL;
    if(x < -2047 || x > 2047 || y < -2047 || y > 2047)return -EOPNOTSUPP;
    return failed(d,i740_port_cursor_move(d->port,x,y));
}
int i740_ddx_cursor_show(struct i740_ddx *d,bool show)
{
    if(!ready(d))return -EIO;
    if(show && !d->shape)return -EINVAL;
    return failed(d,i740_port_cursor_show(d->port,show));
}
int i740_ddx_dpms(struct i740_ddx *d,int mode)
{return ready(d)?failed(d,i740_port_dpms(d->port,mode)):-EIO;}
int i740_ddx_palette(struct i740_ddx *d,unsigned first,unsigned count,const uint8_t *rgb)
{return ready(d)?failed(d,i740_port_palette(d->port,first,count,rgb)):-EIO;}
