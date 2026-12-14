/* Upstream DDX over the existing accelerator owner's validated transport.
 * The map callbacks borrow its aliases and never create a second lease.
 * SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include <ciuki/abi.h>
#include "savage2d.h"
#include "engine_ddx.h"
#include "../xddx/include/vgahw.h"
#include "permanent.h"
/* The retained VGA snapshot (font planes included), allocated once at the
 * first engine start like the X server's vgaHWGetHWRec/vgaHWSaveFonts,
 * never in the kernel image (fx-q3lease boot-map headroom). */
static struct xddx_vgahw *engine_vga;
static uint8_t vin(void *arg,uint16_t port)
{ struct savage2d *s=arg;return s->io.read_port(s->io.ctx,port); }
static void vout(void *arg,uint16_t port,uint8_t value)
{ struct savage2d *s=arg;s->io.write_port(s->io.ctx,port,value); }
static int map(void *arg,uint64_t physical,uint32_t bytes,bool fb,void **out)
{
    struct savage2d *s=arg;
    if (!bytes || physical>UINT32_MAX || physical+bytes>UINT32_MAX) return -EINVAL;
    /* All dereferences go through read/write/fb_write. These map tokens
     * are address-space identities for upstream pointer arithmetic only. */
    *out=(void *)(uintptr_t)(fb ? physical : 0x10000000u);
    (void)s;return 0;
}
static int unmap(void *arg,void *address,uint32_t bytes)
{ (void)arg;(void)address;(void)bytes;return 0; }
static int read(void *arg,uint32_t at,unsigned width,uint32_t *out)
{
    struct savage2d *s=arg;
    if (at>SAVAGE_MMIO_BYTES || width>SAVAGE_MMIO_BYTES-at) return -EINVAL;
    if (at>=0x8300 && at+width<=0x83e0) {
        *out=0;for(unsigned i=0;i<width;i++) *out|=(uint32_t)vin(s,(uint16_t)(at-0x8000+i))<<(i*8);
    } else if (width==4) {
        *out=s->io.read32(s->io.ctx,at);
        if (at==s->status_reg) s->ddx_status_reads++;   /* fx-q3cpu round 7: the DDX's register waits */
    }
    else if (width==2) *out=s->io.read16(s->io.ctx,at);
    else if (width==1 && s->io.read8) *out=s->io.read8(s->io.ctx,at);
    else return -EINVAL;
    if(at==s->status_reg && width==4 && *out==UINT32_MAX)return -EIO;
    return 0;
}
static int write(void *arg,uint32_t at,unsigned width,uint32_t value)
{
    struct savage2d *s=arg;
    if (at>SAVAGE_MMIO_BYTES || width>SAVAGE_MMIO_BYTES-at) return -EINVAL;
    if (at>=0x8300 && at+width<=0x83e0) {
        for(unsigned i=0;i<width;i++) vout(s,(uint16_t)(at-0x8000+i),(uint8_t)(value>>(i*8)));
    } else if (width==4) {
        if(at>=SAVAGE_BCI && at<SAVAGE_BCI+120*1024){s->submitted=true;s->cpu_safe=false;}
        s->io.write32(s->io.ctx,at,value);
    }
    else if (width==2) s->io.write16(s->io.ctx,at,(uint16_t)value);
    else if (width==1 && s->io.write8) s->io.write8(s->io.ctx,at,(uint8_t)value);
    else return -EINVAL;
    return 0;
}
static int delay(void *arg,unsigned us)
{ struct savage2d *s=arg;return s->io.delay_us(s->io.ctx,us); }
static int init(void *arg,const struct xddx_crtc_mode *m,struct xddx_vga *r)
{ struct savage2d *s=arg;xddx_vga_mode(m,s->fb->bpp,s->fb->pitch,r);return 0; }
static int save(void *arg,struct xddx_vga *r,unsigned flags)
{
    engine_vga->bus=(struct vga_hardware_bus){.arg=arg,.in=vin,.out=vout,.readable_enable=true};
    return xddx_vga_save(engine_vga,r,flags);
}
static int restore(void *arg,const struct xddx_vga *r,unsigned flags)
{ (void)arg;return xddx_vga_restore(engine_vga,r,flags); }
static int protect(void *arg,bool on)
{ (void)arg;return xddx_vga_protect(engine_vga,on); }
/* fx-q3cpu round 7: a word of the status shadow for the DDX's
 * ShadowWait/ShadowWaitQueue, only while the owner has turned its waits
 * over (owner.c ddx_wake), bounded by the entry's deadline: an area that
 * stops updating ends the wait as a failed register read does. */
static int status_read(void *arg,unsigned word,uint32_t *out)
{
    struct savage2d *s=arg;
    *out=0;
    /* -EIO, never -EINVAL: the DDX's callers read -22 as a refused argument. */
    if (!s->ddx_status || word>1) return -EIO;
    savage2d_wait_point();
    if (s->io.now_us(s->io.ctx)>=s->ddx_deadline) return -ETIMEDOUT;
    *out=s->io.read_status ? s->io.read_status(s->io.ctx,&s->ddx_status[word]) : s->ddx_status[word];
    s->ddx_shadow_reads++;
    if (s->io.now_us(s->io.ctx)>=s->ddx_deadline) return -ETIMEDOUT;
    return 0;
}
static int fb_write(void *arg,uint32_t at,const void *data,uint32_t bytes)
{
    struct savage2d *s=arg;
    if (!s->cursor || at<s->cursor_offset || at-s->cursor_offset>PAGE_SIZE || bytes>PAGE_SIZE-(at-s->cursor_offset)) return -EINVAL;
    memcpy(s->cursor+at-s->cursor_offset,data,bytes);s->io.drain(s->io.ctx);return 0;
}
int savage_engine_ddx_start(struct savage2d *s)
{
    if (!engine_vga && !(engine_vga=savage_permanent(sizeof(*engine_vga)))) return -ENOMEM;
    engine_vga->fonts=false;
    uint16_t device=0;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->vendor==0x5333 && savage2d_chip(p->device)==s->chip) { device=p->device;break; }
    }
    if (!device) { /* host transport models retain the same family selection */
        static const uint16_t ids[]={0,0x8a20,0x8c12,0x8a22,0x8a25,0x8d01,0x8d03,0x8c2e,0x9102};
        if ((unsigned)s->chip>=sizeof(ids)/sizeof(ids[0])) return -EINVAL;
        device=ids[s->chip];
    }
    /* fx-savagecob: the memory the owner's upstream layout used; above the
     * firmware total only when the COB lies there. */
    uint32_t vram=s->vram_bytes ? s->vram_bytes : bootinfo_get()->display.vram_bytes;
    if (!vram) vram=s->fb->size+PAGE_SIZE;
    struct savage_ddx_layout layout;
    int layout_error=savage_ddx_layout(device,vram,!s->cob_offset,&layout);
    if(layout_error)return layout_error;
    uint32_t usable=s->cursor_offset ? s->cursor_offset : s->cob_offset ? s->cob_offset : vram;
    struct savage_ddx_config c={.vendor=0x5333,.device=device,
        .bar={s->fb->phys,s->fb->phys,0xe0000000},.bar_bytes={32u<<20,32u<<20,32u<<20},
        .vram_bytes=vram,.usable_fb_bytes=usable,.cob_offset=s->cob_offset,
        .cob_index=layout.cob_index,.disable_cob=!s->cob_offset,.cursor_offset=s->cursor_offset,
        .bci_threshold_lo=layout.threshold_lo,.bci_threshold_hi=layout.threshold_hi,
        /* fbdev leases a linear CPU surface. This is the DDX DisableTile
         * option, also the upstream default on SuperSavage. */
        .disable_tile=true,
        /* fx-q3cpu round 5: a restart after the DRI screen enabled the
         * shadow status page programs it again (SavageInitialize2DEngine);
         * the owner re-qualifies it before the DRM waits read it. */
        .shadow_status=s->shadow_requested && s->shadow_phys,.shadow_physical=s->shadow_requested ? s->shadow_phys : 0,
        /* fx-q3cpu round 7: shadow=1, X's ConfigShadowStatus: the attach
         * programs the frame-buffer area unless the page above is set. */
        .shadow_area=s->area_config && !s->area_refused && s->cursor && s->cursor_offset};
    struct savage_ddx_services svc={.ctx=s,.checked_map=map,.checked_unmap=unmap,.read=read,.write=write,
        .checked_delay_us=delay,.vga_init=init,.vga_save=save,.vga_restore=restore,.vga_protect=protect,
        .fb_write=fb_write,.status_read=status_read};
    struct xddx_crtc_mode m;int e=xddx_resolve_mode(s->fb->width,s->fb->height,bootinfo_get()->edid,&m);
    if (e) {
        /* Attach never programs a clock; resolved timing is needed only by
         * ModeInit. Tiny diagnostic surfaces retain their actual geometry. */
        m=(struct xddx_crtc_mode){.HDisplay=(int)s->fb->width,.VDisplay=(int)s->fb->height};
    }
    e=savage_ddx_open(s->ddx_storage,sizeof(s->ddx_storage),&c,&svc,&s->ddx);
    if (!e) e=s->attach_reset ? savage_ddx_attach_reset(s->ddx,&m,s->fb->bpp,s->fb->pitch) :
                                savage_ddx_attach(s->ddx,&m,s->fb->bpp,s->fb->pitch);
    /* fx-deskaccel: register the EXA hooks (SavageEXAInit). Its record only
     * describes memory; a refusal keeps the XAA entry points. */
    if (!e) (void)savage_ddx_exa_init(s->ddx,usable);
    return e;
}
/* fx-kmod K2 (KM10.5): SAVAGE.CKM's exit returns the permanent VGA snapshot run of the engine DDX. */
void savage_engine_ddx_module_release(void)
{
    if (engine_vga) savage_permanent_free(engine_vga, sizeof(*engine_vga));
    engine_vga = NULL;
}
