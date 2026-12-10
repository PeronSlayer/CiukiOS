/* Platform leases and native drawing events on the whole X.Org MGA DDX.
 * The driver owns register programming. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/kpages.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/vga_ports.h>
#include <ciuki/display.h>
#include <ciuki/dos_video_modes.h>
#include "ddx.h"
static struct xddx *port;
static struct matrox_engine *owner;
static const struct pci_func *pci;
static volatile uint8_t *regs,*cursor;
static uint32_t ram,cursor_page;
static void *vga_window;
static volatile uint8_t *vga;
static int vga_claim=-1,mono_claim=-1,colour_claim=-1;
static gen_t vga_gen,mono_gen,colour_gen;
static bool published,detached;
static bool mode_claims_pending(void);
static bool owned_idle(int h,gen_t g)
{ (void)h;(void)g;return owner && owner->cpu_safe && owner->cursor_hidden && (!port || detached); }
static int drop(int *h,gen_t g)
{
    if(*h<0)return 0;
    const struct resource *r=registry_get((unsigned)*h);
    if(!r || r->generation!=g)return -EINVAL;
    int e;
    if(r->state==RS_CLAIMED || r->state==RS_QUIESCING)e=owned_idle(*h,g)?0:-EIO;
    else if(r->state==RS_ACTIVE)e=registry_quiesce(*h,g,owned_idle);
    else return -EIO;
    if(!e)e=registry_release(*h,g);
    if(!e)*h=-1;
    return e;
}
static int claim(int *h,gen_t *g,enum res_type type,uint32_t base,uint32_t size)
{
    *h=registry_claim(type,base,base+size,"matrox-ddx",false);
    if(*h<0)return *h;
    *g=registry_get((unsigned)*h)->generation;
    return registry_activate(*h,*g);
}
static int sv_map(void *ctx,enum xddx_map_kind kind,uint64_t phys,uint32_t size,void **out)
{
    (void)ctx;*out=0;
    if(kind==XDDX_MAP_REGISTERS && phys==(pci->bar[1]&~15u) && size==MATROX_MMIO_BYTES)*out=(void *)regs;
    else if(kind==XDDX_MAP_FRAMEBUFFER && phys==(pci->bar[0]&~15u) && size==ram)
        *out=(void *)((uintptr_t)cursor-cursor_page);
    else if(kind==XDDX_MAP_VGA && phys==0xa0000 && size==0x10000)*out=(void *)vga;
    return *out?0:-EINVAL;
}
static void sv_unmap(void *ctx,enum xddx_map_kind k,void *p,uint32_t n)
{ (void)ctx;(void)k;(void)p;(void)n; /* resource claims outlive upstream maps */ }
static uint32_t sv_read(void *ctx,uint32_t offset,unsigned width)
{
    (void)ctx;if(offset+width/8>MATROX_MMIO_BYTES)return UINT32_MAX;
    if(width==8)return owner->io.read8(owner->io.ctx,offset);
    if(width==16)return owner->io.read8(owner->io.ctx,offset)|(uint32_t)owner->io.read8(owner->io.ctx,offset+1)<<8;
    return owner->io.read32(owner->io.ctx,offset);
}
static void sv_write(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{
    (void)ctx;if(offset+width/8>MATROX_MMIO_BYTES)return;
    if(width==32)owner->io.write32(owner->io.ctx,offset,value);
    else {owner->io.write8(owner->io.ctx,offset,(uint8_t)value);if(width==16)owner->io.write8(owner->io.ctx,offset+1,(uint8_t)(value>>8));}
}
static bool vga_port(uint16_t p)
{ return (p>=CIUKI_VGA_MONO_FIRST && p<CIUKI_VGA_MONO_END) || (p>=CIUKI_VGA_COLOR_FIRST && p<CIUKI_VGA_COLOR_END); }
static uint8_t sv_in(void *ctx,uint16_t p){(void)ctx;return vga_port(p)?inb(p):255;}
static void sv_out(void *ctx,uint16_t p,uint8_t v){(void)ctx;if(vga_port(p))outb(p,v);}
static void sv_delay(void *ctx,unsigned us){(void)ctx;(void)hw_delay_us(us,HW_DELAY_STEP_US,0);}
static uint64_t sv_now(void *ctx){(void)ctx;return owner->io.now_us(owner->io.ctx);}
static void *sv_alloc(void *ctx,size_t n){(void)ctx;return kpages_alloc(n);}
static void sv_free(void *ctx,void *p,size_t n){(void)ctx;kpages_free(p,n);}
static uint32_t config_address(unsigned o)
{ return 0x80000000u|((uint32_t)pci->bus<<16)|((uint32_t)pci->dev<<11)|((uint32_t)pci->fn<<8)|o; }
static int sv_config_read(void *ctx,unsigned o,uint32_t *v)
{ (void)ctx;if(o>252 || (o&3))return -EINVAL;uint32_t f=irq_save();outl(0xcf8,config_address(o));*v=inl(0xcfc);irq_restore(f);return *v==UINT32_MAX?-EIO:0; }
static int sv_config_write(void *ctx,unsigned o,uint32_t mask,uint32_t value)
{
    (void)ctx;
    /* MGA DAC restore updates OPTION/OPTION2/OPTION3 only; never BARs,
     * ROM decode or the command/status dword containing W1C bits. */
    if(o!=0x40 && o!=0x50 && o!=0x54)return -EPERM;
    uint32_t f=irq_save();outl(0xcf8,config_address(o));uint32_t old=inl(0xcfc);
    uint32_t next=(old&~mask)|(value&mask);outl(0xcfc,next);uint32_t got=inl(0xcfc);irq_restore(f);
    return old==UINT32_MAX || ((got^next)&mask)?-EIO:0;
}
static int sv_rom(void *ctx,uint8_t *out,unsigned size)
{
    (void)ctx;const volatile uint8_t *rom=P2V(0xc0000);
    if(size>0x20000 || rom[0]!=0x55 || rom[1]!=0xaa || !rom[2])return -ENODEV;
    unsigned n=(unsigned)rom[2]*512;if(n>0x20000)return -ENODEV;
    unsigned p=rom[0x18]|(unsigned)rom[0x19]<<8;
    if(p>n || n-p<0x10 || rom[p]!='P' || rom[p+1]!='C' || rom[p+2]!='I' || rom[p+3]!='R' ||
       (rom[p+4]|(unsigned)rom[p+5]<<8)!=0x102b || (rom[p+6]|(unsigned)rom[p+7]<<8)!=pci->device || rom[p+0xf]!=3)return -ENODEV;
    for(unsigned i=0;i<size;i++)out[i]=i<n?rom[i]:0;
    return 0;
}
static unsigned log_count;
static void sv_log(void *ctx,const char *format,va_list args)
{
    (void)ctx;if(++log_count>24)return;
    char text[160];kvsnprintf(text,sizeof(text),format,args);klog("[matrox] ddx %s",text);
}
static const struct xddx_services services={.map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.delay_us=sv_delay,.now_us=sv_now,.alloc=sv_alloc,.free=sv_free,
    .config_read=sv_config_read,.config_write=sv_config_write,.rom=sv_rom,.log=sv_log};
static int result(struct matrox_engine *s,int e)
{
    if(e==-EOPNOTSUPP)return e;
    if(e){s->failures++;matrox_engine_quarantine(s,e==-ETIMEDOUT?"engine_timeout":"ddx_fault");return e;}
    e=matrox_engine_sync(s);
    if(!e)s->operations++;
    return e;
}
/* fx-xddxinteg round 3: the hardware cursor. Upstream's callbacks
 * (mga_dacG.c MGAGLoadCursorImage 1945-1957, MGAGSetCursorPosition 1984-1998,
 * Show/Hide/SetCursorColors) touch only STATUS's retrace bit, the DAC and the
 * cursor's own VRAM, and the X server calls them without CHECK_DMA_QUIESCENT
 * or the XAA Sync, also while a DRI client's DMA runs. fbdev passes exactly
 * these requests through a Mesa client's parked claim (mesa-drm-port.md
 * L.8.1, fx-hlcursor, fx-gldemo2), so no drawing-engine sync follows them:
 * it would wait for the client's queued primary DMA, clear its dma_pending
 * or quarantine the owner on the DMA's bound. A port fault stays the owner's
 * quarantine, as for every other operation. */
static int cursor_result(struct matrox_engine *s,int e)
{
    if(e==-EOPNOTSUPP)return e;
    if(e){s->failures++;matrox_engine_quarantine(s,e==-ETIMEDOUT?"engine_timeout":"ddx_fault");return e;}
    s->operations++;return 0;
}
static int sync_op(void *ctx)
{ struct matrox_engine *s=ctx;if(!s->active || s->quarantined)return matrox_engine_prove(s);return result(s,mga_port_sync(port)); }
static bool inside(const struct matrox_engine *s,const struct fb_rect *r)
{ return r && r->x>=0 && r->y>=0 && r->width>=0 && r->height>=0 && (uint64_t)r->x+r->width<=s->fb.width && ((uint64_t)r->y+r->height<=s->fb.height || (s->resident_end && (uint32_t)r->y>=s->resident_first && (uint64_t)r->y+r->height<=s->resident_end)); }
static int fill(void *ctx,const struct fb_rect *r,uint32_t colour)
{ struct matrox_engine *s=ctx;if(!s->active || s->quarantined)return -ENODEV;if(!inside(s,r))return -EOPNOTSUPP;if(!r->width || !r->height)return 0;s->cpu_safe=false;return result(s,mga_port_fill(port,r->x,r->y,r->width,r->height,colour)); }
static int copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ struct matrox_engine *s=ctx;struct fb_rect d=r?*r:(struct fb_rect){0};d.x=x;d.y=y;if(!s->active || s->quarantined)return -ENODEV;if(!inside(s,r)||!inside(s,&d))return -EOPNOTSUPP;if(!r->width||!r->height)return 0;s->cpu_safe=false;return result(s,mga_port_copy(port,r->x,r->y,x,y,r->width,r->height)); }
static uint32_t rgb(const struct fb_device *f,uint32_t c)
{ unsigned r=(1u<<f->red_size)-1,g=(1u<<f->green_size)-1,b=(1u<<f->blue_size)-1;return (((c>>f->red_pos)&r)*255/r)<<16|(((c>>f->green_pos)&g)*255/g)<<8|(((c>>f->blue_pos)&b)*255/b); }
static int cursor_set(void *ctx,const struct accel_cursor *c)
{
    struct matrox_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;if(!c)return -EINVAL;
    if(s->fb.bpp==8 && !c->exact_rgb)return -EOPNOTSUPP;
    uint8_t src[512]={0},mask[512]={0};
    /* Native cursors are 32x32, MSB-left; X uses 64x64 LSB-left. */
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++)if(c->mask[y]&(1u<<(31-x))){mask[y*8+x/8]|=1u<<(x&7);if(c->image[y]&(1u<<(31-x)))src[y*8+x/8]|=1u<<(x&7);}
    int e=mga_port_cursor_show(port,false);s->cursor_hidden=!e;
    if(!e)e=mga_port_cursor_image(port,src,mask);
    if(!e)e=mga_port_cursor_colors(port,c->exact_rgb?c->background_rgb:rgb(&s->fb,c->background),c->exact_rgb?c->foreground_rgb:rgb(&s->fb,c->foreground));
    s->shape=!e;return cursor_result(s,e);
}
static int cursor_move(void *ctx,int32_t x,int32_t y)
{struct matrox_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;if(x < -64 || x>4031 || y < -64 || y>4031)return -EOPNOTSUPP;return cursor_result(s,mga_port_cursor_move(port,x,y));}
static int cursor_show(void *ctx,bool v)
{struct matrox_engine *s=ctx;if(!s->active||s->quarantined)return -ENODEV;if(v&&!s->shape)return -EOPNOTSUPP;int e=mga_port_cursor_show(port,v);if(!e)s->cursor_hidden=!v;return cursor_result(s,e);}
static int cursor_off(void *ctx){return cursor_show(ctx,false);}
static int dpms(void *ctx,int mode){struct matrox_engine *s=ctx;return s->active&&!s->quarantined?result(s,mga_port_dpms(port,mode)):-ENODEV;}
static unsigned capabilities(void *ctx){struct matrox_engine *s=ctx;return s->active&&!s->quarantined?3u:0;}
static bool cpu_ready(void *ctx){return ((struct matrox_engine *)ctx)->cpu_safe;}
static void set_pause(void *ctx,int (*fn)(void *),void *arg){struct matrox_engine *s=ctx;s->pause=fn;s->pause_arg=arg;}
int matrox_ddx_resident_rows(struct matrox_engine *s,uint32_t first,uint32_t end)
{
    if(s!=owner || !s->active || s->quarantined || !port)return -EOPNOTSUPP;
    int e=mga_port_resident_rows(port,end);
    if(!e){s->resident_first=first;s->resident_end=end;}return e;
}
static int wait_vblank(void *ctx)
{
    struct matrox_engine *s=ctx;
    return s==owner && s->active && !s->quarantined?mga_port_wait_vblank(port):-EOPNOTSUPP;
}
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct matrox_engine *s=ctx;
    if(s!=owner || !s->active || s->quarantined)return -EOPNOTSUPP;
    if(row && (!s->resident_end || row<s->resident_first ||
        (uint64_t)row+s->fb.height>s->resident_end))return -EINVAL;
    if(row)s->resident_scanout=true;
    int e=mga_port_adjust_frame(port,row);if(!e)s->scanout_row=row;
    if(!e && wait)e=wait_vblank(s);return e;
}
static void panic_home(void *ctx)
{
    struct matrox_engine *s=ctx;
    if(!s || !s->touched || !s->io.write8 || !s->io.read8)return;
    /* MGAAdjustFrame, linear frame at YDstOrg 0: clear start low/high
     * and CRTCEXT0 address bits, preserving the pitch bits. No retrace wait. */
    s->io.write8(s->io.ctx,0x1fd4,0x0c);s->io.write8(s->io.ctx,0x1fd5,0);
    s->io.write8(s->io.ctx,0x1fd4,0x0d);s->io.write8(s->io.ctx,0x1fd5,0);
    s->io.write8(s->io.ctx,0x1fde,0);
    uint8_t ext=s->io.read8(s->io.ctx,0x1fdf);
    s->io.write8(s->io.ctx,0x1fdf,ext&0xf0u);s->scanout_row=0;
}

static int restore(struct matrox_engine *s)
{if(s!=owner || !s->active || detached || s->dma_pending || s->quarantined || !s->cpu_safe)return -EIO;return result(s,mga_port_restore(port));}
static int video_acquire(void)
{
    int e=0;
    if(mono_claim<0)e=claim(&mono_claim,&mono_gen,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    if(!e && colour_claim<0)e=claim(&colour_claim,&colour_gen,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if(!e && vga_claim<0)e=claim(&vga_claim,&vga_gen,RES_MMIO,0xa0000,0x10000);
    if(!e && !vga){if(!vga_window)vga_window=vmm_reserve_mmio(0x10000);vga=vga_window?vmm_replace_mmio(vga_window,0x10000,0xa0000,0x10000):0;if(!vga)e=-ENOMEM;}
    return e;
}
static int video_release(void)
{
    if(vga){vmm_revoke_mmio((void *)vga,0x10000);vga=0;}
    int e=drop(&vga_claim,vga_gen);if(!e)e=drop(&mono_claim,mono_gen);if(!e)e=drop(&colour_claim,colour_gen);
    return e;
}
static int detach(struct matrox_engine *s)
{
    if(s!=owner)return -EINVAL;
    int e=matrox_engine_prove(s);if(e)return e;
    if(port && !detached){e=mga_port_cursor_show(port,false);if(e)return e;}
    s->cursor_hidden=true;
    e=matrox_engine_prove(s);if(e)return e;
    detached=true;
    /* Release may fail after aliases have already gone. No caller may draw
     * through the dormant port while its claims await stop/end retry. */
    s->active=false;s->shape=false;
    e=video_release();
    if(!e)s->ddx_restore=0;
    return e;
}
int matrox_ddx_stop(struct matrox_engine *s)
{
    if(s!=owner)return -EINVAL;
    if(published)return detach(s); /* provider end owns the desktop snapshot */
    int e=matrox_engine_prove(s);if(e)return e;
    if(port){
        struct mga_info info;mga_port_info(port,&info);
        if(info.state==XDDX_ACTIVE){e=mga_port_leave(port);if(e)return e;}
        s->active=false;s->shape=false;
        e=mga_port_destroy(port);if(e)return e;port=0;
    }
    e=matrox_engine_prove(s);if(e)return e;
    e=video_release();
    if(!e){s->ddx_restore=0;s->active=false;s->shape=false;detached=false;}
    return e;
}
/* Match the shared server's packed pixel formats before any lease or I/O.
 * The driver's DAC/engine layout cannot represent arbitrary firmware masks. */
static bool framebuffer_layout(const struct fb_device *f,const struct pci_func *p,uint32_t bytes,
                               struct xddx_layout *l,struct xddx_mode *m)
{
    unsigned depth;
    if(!f->present || f->windowed || p->vendor!=0x102b || f->phys!=(p->bar[0]&~15u) ||
       !p->bar[1] || (p->bar[1]&15u) || (bytes&4095) || bytes>16u*1024*1024)return false;
    if(f->bpp==8)depth=8;
    else if(f->blue_pos)return false;
    else if(f->bpp==16 && f->blue_size==5 && f->green_pos==5 && f->red_size==5 &&
            ((f->green_size==6 && f->red_pos==11) || (f->green_size==5 && f->red_pos==10)))
        depth=f->green_size==5?15:16;
    else if((f->bpp==24 || f->bpp==32) && f->blue_size==8 && f->green_size==8 &&
            f->green_pos==8 && f->red_size==8 && f->red_pos==16)depth=24;
    else return false;
    unsigned cpp=f->bpp/8;
    uint64_t visible=(uint64_t)f->pitch*f->height;
    if(f->pitch%cpp || visible>f->size || visible>bytes-4096)return false;
    *l=(struct xddx_layout){f->bpp,depth,f->pitch/cpp};
    *m=(struct xddx_mode){f->width,f->height,0};
    return !mga_port_mode_valid(p->device,l,m,bytes/1024);
}
int matrox_ddx_start(struct matrox_engine *s,const struct fb_device *f,const struct matrox_io *io,
                    volatile uint8_t *registers,volatile uint8_t *image,uint32_t page,
                    const struct pci_func *p,uint32_t bytes)
{
    if((port && (!published || !detached)) || !s || !f || !io || !p || !registers || !image || bytes<4096 || page!=bytes-4096)return -EINVAL;
    if(!io->read32 || !io->write32 || !io->read8 || !io->write8 || !io->now_us || !io->drain)return -EINVAL;
    bool retained=port!=0;
    if(retained){
        struct mga_info i;mga_port_info(port,&i);
        if(pci->bus!=p->bus || pci->dev!=p->dev || pci->fn!=p->fn || pci->device!=p->device ||
           pci->bar[0]!=p->bar[0] || pci->bar[1]!=p->bar[1] || ram!=bytes ||
           f->phys!=(p->bar[0]&~15u) || i.width!=f->width || i.height!=f->height ||
           i.bpp!=f->bpp || i.pitch_bytes!=f->pitch ||
           (f->bpp==16 && i.depth!=(f->green_size==5?15u:16u)))return -EBUSY;
    }
    struct xddx_layout l;struct xddx_mode m;
    if(!framebuffer_layout(f,p,bytes,&l,&m))return -EOPNOTSUPP;
    /* A refused stop/publication owns these until its checked retry. Do
     * not adopt a CLAIMED/QUIESCING guard or replace the release authority. */
    if(vga || vga_claim>=0 || mono_claim>=0 || colour_claim>=0 || (retained && mode_claims_pending()))return -EBUSY;
    log_count=0;owner=s;pci=p;regs=registers;cursor=image;cursor_page=page;ram=bytes;
    s->io=*io;s->fb=*f;s->touched=true;s->cpu_safe=false;s->cursor_hidden=true;s->ddx_restore=restore;
    int e=matrox_engine_prove(s);if(e)return e;
    e=video_acquire();
    struct xddx_pci xp={.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=f->phys,.primary=true,
        .bar={f->phys,p->bar[1]&~15u},.bar_bytes={bytes,MATROX_MMIO_BYTES}};
    if(!e && retained)e=mga_port_rebind(port,(void *)regs,(void *)((uintptr_t)cursor-cursor_page),(void *)vga);
    if(!e && !retained)e=mga_port_open(&xp,&services,0,0,&port);
    if(!e && !retained)e=mga_port_enter(port,&l,&m);
    if(!e)detached=false;
    struct mga_info info;mga_port_info(port,&info);
    if(!e && (info.pitch_bytes!=f->pitch || info.fb_offset || !info.accel || !info.hw_cursor || info.cursor_offset<page || info.cursor_offset+1024>page+4096))e=-EIO;
    if(e){s->active=false;(void)matrox_ddx_stop(s);return e;}
    s->cursor_offset=info.cursor_offset;s->pitch=l.pitch_pixels;s->maccess=info.maccess;
    s->ops=(struct accel_ops){.ctx=s,.sync=sync_op,.fill_rect=fill,.copy_rect=copy,.cursor_set=cursor_set,.cursor_move=cursor_move,
        .cursor_show=cursor_show,.cursor_off=cursor_off,.dpms=dpms,.capabilities=capabilities,.cpu_ready=cpu_ready,.set_pause=set_pause,.flip=flip,.wait_vblank=wait_vblank,.panic_home=panic_home};
    s->active=true;s->cpu_safe=true;s->ddx_restore=restore;s->reason="xddx_ready";return 0;
}

/* DOS's four native DMT tuples. The display service lends its quiescing
 * framebuffer lease; no temporary mapping survives end. */
static struct matrox_engine mode_engine;
static const struct pci_func *mode_pci;
static int mode_regs_claim=-1,mode_cursor_claim=-1,frame_claim=-1;
static gen_t mode_regs_gen,mode_cursor_gen,frame_gen;
static void *mode_regs_window,*mode_cursor_window,*linear_window;
static volatile uint8_t *mode_regs,*mode_cursor,*linear;
static uint32_t frame_phys,mode_ram;
static uint16_t current_mode;
static unsigned mode_strikes;
static bool indexed_lease;
static bool mode_claims_pending(void)
{ return mode_regs || mode_cursor || mode_regs_claim>=0 || mode_cursor_claim>=0; }
static uint32_t mode_read(void *ctx,unsigned o){(void)ctx;return *(volatile uint32_t *)(mode_regs+o);}
static void mode_write(void *ctx,unsigned o,uint32_t v){(void)ctx;*(volatile uint32_t *)(mode_regs+o)=v;}
static uint8_t mode_read8(void *ctx,unsigned o){(void)ctx;return mode_regs[o];}
static void mode_write8(void *ctx,unsigned o,uint8_t v){(void)ctx;mode_regs[o]=v;}
static uint64_t mode_now(void *ctx)
{(void)ctx;return cpu_tsc_available() && ktime_tsc_per_ms() ? read_tsc_serialized()/(ktime_tsc_per_ms()/1000?ktime_tsc_per_ms()/1000:1) : ktime_ticks()*1000;}
static void mode_drain(void *ctx){(void)ctx;framebuffer_write_drain();}
static struct matrox_io mode_io={0,mode_read,mode_write,mode_read8,mode_write8,mode_now,mode_drain};
static bool mode_extent(uint32_t base,uint32_t size)
{
    uint64_t end=(uint64_t)base+size;
    if(base<0x100000 || !size || end>UINT32_MAX || (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start))return false;
    for(unsigned i=0;i<bootinfo_get()->e820_count;i++){
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if(e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base)return false;
    }
    return true;
}
static const struct pci_func *mode_adapter(void)
{
    const struct pci_func *p=0;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++){const struct pci_func *f=pci_get(i);if(f && f->class_code==3){p=f;count++;}}
    return count==1 && matrox_probe(p)?p:0;
}
static bool mode_supported(const struct fb_device *f,uint16_t number)
{
    const struct pci_func *p=mode_adapter();const struct dos_video_mode *m=dos_video_mode(number);
    uint32_t bytes=bootinfo_get()->display.vram_bytes;
    if(bytes>16u*1024*1024)bytes=16u*1024*1024;
    if(!p || !f || !f->present || !m || !dos_video_native_legacy(number) || mode_strikes>=3 || !matrox_ddx_allowed() ||
       f->phys!=(p->bar[0]&~15u) || f->size<DOS_VBE_LEGACY_BYTES || bytes<2u*1024*1024 || (bytes&4095) ||
       !p->bar[1] || (p->bar[1]&15u))return false;
    struct xddx_layout l={m->bpp,m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode mode={m->width,m->height,60};
    return !mga_port_mode_valid(p->device,&l,&mode,bytes/1024);
}
static bool frame_borrowed(void)
{
    const struct resource *r=frame_claim>=0?registry_get((unsigned)frame_claim):0;
    return r && r->generation==frame_gen && r->type==RES_MMIO && r->state==RS_QUIESCING &&
        r->start==frame_phys && r->end-r->start>=DOS_VBE_LEGACY_BYTES;
}
static int mode_prepare(const struct fb_device *f,uint16_t number)
{
    if(!mode_supported(f,number))return -EOPNOTSUPP;
    /* Prepare precedes desktop stop, so an ordinary desktop port is valid.
     * A provider's retained screen or partial cleanup is still its authority. */
    if(current_mode || linear || published || detached || mode_claims_pending() ||
       (port && owner==&mode_engine))return -EBUSY;
    indexed_lease=false;
    mode_pci=mode_adapter();frame_claim=f->handle;frame_gen=f->generation;frame_phys=f->phys;
    mode_ram=bootinfo_get()->display.vram_bytes;if(mode_ram>16u*1024*1024)mode_ram=16u*1024*1024;
    if(!linear_window)linear_window=vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return linear_window?0:-ENOMEM;
}
static int mode_release(void)
{
    if(mode_regs){vmm_revoke_mmio((void *)mode_regs,MATROX_MMIO_BYTES);mode_regs=0;}
    if(mode_cursor){vmm_revoke_mmio((void *)mode_cursor,4096);mode_cursor=0;}
    int e=drop(&mode_cursor_claim,mode_cursor_gen);if(!e)e=drop(&mode_regs_claim,mode_regs_gen);return e;
}
static int mode_acquire(void)
{
    uint32_t mmio=mode_pci->bar[1]&~15u,top=frame_phys+mode_ram-4096;
    if(!mode_extent(mmio,MATROX_MMIO_BYTES) || !mode_extent(frame_phys,mode_ram) ||
       ((uint64_t)mmio+MATROX_MMIO_BYTES>frame_phys && mmio<(uint64_t)frame_phys+mode_ram))return -EOPNOTSUPP;
    int e=0;
    if(mode_regs_claim<0)e=claim(&mode_regs_claim,&mode_regs_gen,RES_MMIO,mmio,MATROX_MMIO_BYTES);
    if(!e && mode_cursor_claim<0)e=claim(&mode_cursor_claim,&mode_cursor_gen,RES_MMIO,top,4096);
    if(!e){
        if(!mode_regs_window)mode_regs_window=vmm_reserve_mmio(MATROX_MMIO_BYTES);
        if(!mode_cursor_window)mode_cursor_window=vmm_reserve_mmio(4096);
        mode_regs=mode_regs_window?vmm_replace_mmio(mode_regs_window,MATROX_MMIO_BYTES,mmio,MATROX_MMIO_BYTES):0;
        mode_cursor=mode_cursor_window?vmm_replace_mmio(mode_cursor_window,4096,top,4096):0;
        if(!mode_regs || !mode_cursor)e=-ENOMEM;
    }
    return e;
}
static int mode_end(void)
{
    /* Refusing the attached application's return must preserve its lease. */
    if(published && port && !detached)return -EBUSY;
    current_mode=0;
    if(linear){vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);linear=0;}
    int e=0;
    if(published && port){
        /* The application's engine stop detached without LeaveVT. Restore
         * under fresh mode claims, with the original snapshot still intact. */
        owner=&mode_engine;mode_engine.io=mode_io;mode_engine.cpu_safe=true;mode_engine.cursor_hidden=true;
        /* Finish any partial release from publication or a failed restore
         * before creating fresh ACTIVE claims for hardware access. */
        e=mode_release();
        if(!e)e=video_release();
        if(!e)e=mode_acquire();
        if(!e){pci=mode_pci;regs=mode_regs;cursor=mode_cursor;cursor_page=mode_ram-4096;ram=mode_ram;e=video_acquire();}
        if(!e)e=mga_port_rebind(port,(void *)regs,(void *)((uintptr_t)cursor-cursor_page),(void *)vga);
        if(e){mode_strikes++;return e;}
        detached=false;mode_engine.ddx_restore=restore;
        published=false;
    }
    if(owner==&mode_engine && (port || mode_engine.ddx_restore))e=matrox_ddx_stop(&mode_engine);
    if(e){mode_strikes++;return e;}
    return mode_release();
}
static int mode_set(uint16_t number)
{
    if(published && detached && port){
        /* Rebind the retained DDX under fresh claims, without LeaveVT. */
        const struct fb_device *f=fbdev_get();
        const struct resource *r=f && f->handle>=0 ? registry_get((unsigned)f->handle) : 0;
        if(!f || f->present || f->phys!=frame_phys || !r || r->generation!=f->generation ||
           r->type!=RES_MMIO || r->state!=RS_QUIESCING || r->start!=frame_phys ||
           r->end-r->start<DOS_VBE_LEGACY_BYTES)return -EOPNOTSUPP;
        frame_claim=f->handle;frame_gen=f->generation;
        owner=&mode_engine;mode_engine.io=mode_io;mode_engine.cpu_safe=true;mode_engine.cursor_hidden=true;
        int e=mode_release();
        if(!e)e=video_release();
        if(!e)e=mode_acquire();
        if(!e){pci=mode_pci;regs=mode_regs;cursor=mode_cursor;cursor_page=mode_ram-4096;ram=mode_ram;e=video_acquire();}
        if(!e)e=mga_port_rebind(port,(void *)regs,(void *)((uintptr_t)cursor-cursor_page),(void *)vga);
        if(e)return e;
        linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,frame_phys,DOS_VBE_LEGACY_BYTES);
        if(!linear)return -ENOMEM;
        detached=published=false;mode_engine.ddx_restore=restore;mode_engine.active=true;
    }
    const struct dos_video_mode *m=dos_video_mode(number);
    if(published || !current_mode || !linear || detached || !mode_engine.active || mode_engine.quarantined ||
       !port || owner!=&mode_engine || !frame_borrowed() || !m || !dos_video_native_legacy(number))return -EOPNOTSUPP;
    struct xddx_layout l={m->bpp,m->bpp,m->pitch/(m->bpp/8)};struct xddx_mode mode={m->width,m->height,60};
    /* A frame the DDX's pitch rules refuse stays with the firmware path,
     * without tearing down the active mode (fx-xddxinteg). */
    if(mga_port_mode_valid(mode_pci ? mode_pci->device : 0,&l,&mode,(unsigned)(mode_ram/1024)))return -EOPNOTSUPP;
    indexed_lease=m->bpp==8;
    current_mode=0;
    int e=mga_port_enter(port,&l,&mode);if(e){mode_strikes++;return e;}
    struct mga_info info;mga_port_info(port,&info);
    if(info.width!=m->width || info.height!=m->height || info.pitch_bytes!=m->pitch || info.fb_offset)return -EIO;
    mode_engine.pitch=l.pitch_pixels;mode_engine.maccess=info.maccess;mode_engine.cursor_offset=info.cursor_offset;
    current_mode=number;return 0;
}
static int mode_begin(uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    if(!mode_pci || !linear_window || port || current_mode || !m || !dos_video_native_legacy(number))return -EOPNOTSUPP;
    if(published || detached || mode_claims_pending() ||
       vga || vga_claim>=0 || mono_claim>=0 || colour_claim>=0)return -EBUSY;
    int e=display_fullscreen_checkpoint("native-mga-claim",0);if(e)return e;
    if(!frame_borrowed())return -EIO;
    owner=&mode_engine;mode_engine.cpu_safe=true;mode_engine.cursor_hidden=true;
    e=mode_acquire();
    struct fb_device f={.present=true,.phys=frame_phys,.size=m->pitch*m->height,.width=m->width,.height=m->height,
        .pitch=m->pitch,.bpp=m->bpp,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    if(!e)e=matrox_ddx_start(&mode_engine,&f,&mode_io,mode_regs,mode_cursor,mode_ram-4096,mode_pci,mode_ram);
    if(e){if(e!=-EOPNOTSUPP)mode_strikes++;return e; /* display service runs end on failed begin */}
    linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,frame_phys,DOS_VBE_LEGACY_BYTES);
    if(!linear)return -ENOMEM;
    current_mode=number;return 0;
}
static int mode_write_frame(uint32_t offset,const void *data,uint32_t bytes)
{
    if(!linear || !current_mode || !frame_borrowed() || !data || offset>DOS_VBE_LEGACY_BYTES || bytes>DOS_VBE_LEGACY_BYTES-offset ||
       !mode_engine.cpu_safe || mga_port_fault(port))return -EIO;
    const uint8_t *p=data;for(unsigned i=0;i<bytes;i++)linear[offset+i]=p[i];return 0;
}
static int mode_lfb(struct display_lfb *f)
{
    const struct dos_video_mode *m=dos_video_mode(current_mode);
    if(!f || !m || !linear || !frame_borrowed())return -EOPNOTSUPP;
    uint32_t cache=0;
    if(!vmm_cache_alias_ok(frame_phys,DOS_VBE_LEGACY_BYTES,cache)){
        cache=PTE_PCD|PTE_PWT;if(!vmm_cache_alias_ok(frame_phys,DOS_VBE_LEGACY_BYTES,cache))return -EOPNOTSUPP;
    }
    *f=(struct display_lfb){.physical=frame_phys,.bytes=DOS_VBE_LEGACY_BYTES,.pitch=m->pitch,.width=m->width,
        .height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=linear};return 0;
}
static int mode_publish(struct fb_device *f)
{
    const struct dos_video_mode *m=dos_video_mode(current_mode);
    struct display_lfb lfb;
    if(!f || published || !m || (m->bpp!=16 && !(m->bpp==8 && indexed_lease)) || mode_lfb(&lfb))return -EOPNOTSUPP;
    int e=detach(&mode_engine);
    /* Once aliases start withdrawing, end must reacquire them before
     * LeaveVT, including a partial resource-release failure. */
    if(detached)published=true;
    if(e)return e;
    vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);linear=0;
    e=mode_release();if(e)return e;
    *f=(struct fb_device){.phys=lfb.physical,.size=m->pitch*m->height,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.red_size=m->bpp==16?5:0,.red_pos=m->bpp==16?11:0,
        .green_size=m->bpp==16?6:0,.green_pos=m->bpp==16?5:0,.blue_size=m->bpp==16?5:0,.mode_id=m->number};
    return 0;
}
static int lease_prepare(const struct fb_device *f,uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    if(!m || m->bpp!=8)return -EOPNOTSUPP;
    int e=mode_prepare(f,number);if(!e)indexed_lease=true;return e;
}
static unsigned lease_dac_bits(void)
{ return indexed_lease && published && current_mode ? 8 : 0; }
static int lease_release(void);
static int lease_registers(void)
{
    const struct dos_video_mode *m=dos_video_mode(current_mode);
    if(!indexed_lease || !published || !detached || !port || owner!=&mode_engine ||
       !m || m->bpp!=8 || mode_regs_claim>=0 || mode_regs || mga_port_fault(port))return -EBUSY;
    int e=claim(&mode_regs_claim,&mode_regs_gen,RES_MMIO,mode_pci->bar[1]&~15u,MATROX_MMIO_BYTES);
    if(!e){
        mode_regs=vmm_replace_mmio(mode_regs_window,MATROX_MMIO_BYTES,mode_pci->bar[1]&~15u,MATROX_MMIO_BYTES);
        if(!mode_regs)e=-ENOMEM;
    }
    if(e && mode_regs_claim>=0){int released=lease_release();if(released)return released;}
    return e;
}
static int lease_release(void)
{
    if(mode_regs){vmm_revoke_mmio((void *)mode_regs,MATROX_MMIO_BYTES);mode_regs=0;}
    return drop(&mode_regs_claim,mode_regs_gen);
}
static int lease_palette(unsigned first,unsigned count,const uint8_t *bgr0)
{
    if(!bgr0 || !count || first>255 || count>256-first)return -EINVAL;
    int e=lease_registers();
    if(e)return e;
    if(!e){
        uint8_t rgb[768];
        for(unsigned i=0;i<count;i++){rgb[i*3]=bgr0[i*4+2];rgb[i*3+1]=bgr0[i*4+1];rgb[i*3+2]=bgr0[i*4];}
        e=mga_port_palette_mapped(port,(void *)mode_regs,first,count,rgb);
    }
    int released=lease_release();return e ? e : released;
}
static int lease_vblank(void)
{
    int e=lease_registers();
    if(e)return e;
    if(!e){
        /* MGAAdjustFrame: leave retrace, then observe its next rising edge.
         * No engine/DMA register, framebuffer access or safe point. */
        uint64_t start=mode_io.now_us(mode_io.ctx);bool outside=false;
        e=-ETIMEDOUT;
        for(unsigned polls=0;polls<1000000;polls++){
            bool retrace=(mode_io.read8(mode_io.ctx,0x1fda)&8)!=0;
            if(!retrace)outside=true;
            else if(outside){e=0;break;}
            if(mode_io.now_us(mode_io.ctx)-start>=40000)break;
        }
    }
    int released=lease_release();return released ? released : e;
}
static void mode_complete(bool recovered){if(recovered){current_mode=0;indexed_lease=false;}}
const struct display_mode_provider matrox_ddx_modes={.supported=mode_supported,.prepare=mode_prepare,
    .begin=mode_begin,.write=mode_write_frame,.end=mode_end,.complete=mode_complete,.lfb=mode_lfb,.set_mode=mode_set,
    .publish=mode_publish,.indexed_dac_bits=8,.lease_prepare=lease_prepare,.lease_palette=lease_palette,
    .lease_dac_bits=lease_dac_bits,.lease_vblank=lease_vblank};
/* fx-kmod K2 (KM10.5): MATROX.CKM's exit returns the DDX glue's kernel MMIO windows: the VGA
 * window of the engine session and the register, cursor and DOS full-screen windows of the mode
 * provider. Skipped while any of their aliases or claims is live (an unsettled stop is QUARANTINED
 * and never reaches exit). frame_claim is not this module's claim: it names the display class's
 * firmware framebuffer claim that mode_prepare borrows (f->handle) and keeps after the mode ends,
 * so only a borrow still in progress (frame_borrowed: the claim QUIESCING for this mode) blocks. */
void matrox_ddx_module_release(void)
{
    if (vga || mode_regs || mode_cursor || linear || vga_claim>=0 || mono_claim>=0 || colour_claim>=0 ||
        mode_regs_claim>=0 || mode_cursor_claim>=0 || frame_borrowed()) return;
    if (vga_window) vmm_release_mmio(vga_window,0x10000);
    if (mode_regs_window) vmm_release_mmio(mode_regs_window,MATROX_MMIO_BYTES);
    if (mode_cursor_window) vmm_release_mmio(mode_cursor_window,4096);
    if (linear_window) vmm_release_mmio(linear_window,DOS_VBE_LEGACY_BYTES);
    vga_window=mode_regs_window=mode_cursor_window=linear_window=0;
}
