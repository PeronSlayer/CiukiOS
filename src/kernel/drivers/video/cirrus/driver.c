/* Whole X.Org Cirrus DDX owner (fx-ddxcirrus). Platform glue only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../pixel_diagnostic.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/mtrr.h>
#include <ciuki/vga_ports.h>
#include <ciuki/dos_video_modes.h>
#include "ddx.h"
#include "../xddx/include/xddx_pool.h"
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"

static struct cirrus_ddx ddx;
/* Six cached layouts: default mode pools, DGA, VGA/fonts, monitor records.
 * Reserve before hardware access so upstream's XNF allocations never need
 * new physical pages during mode setting. Returned on the final free. */
#define CIRRUS_POOL_BYTES (2u*1024u*1024u)
static struct xddx_pool pool;
static struct {
    struct accel_ops ops;
    struct fb_device fb;
    bool active, quarantined, cpu_safe;
    const char *reason;
    uint64_t operations, waits;
    uint32_t resident_first,resident_end;
} engine={.cpu_safe=true,.reason="pending"};
static bool persisted, blocked, acquired, mode_transaction;
static struct fb_device mode_frame;
static const struct pci_func *mode_pci;
static uint16_t active_mode;
static struct vfs_table *marker_table;
static const char *reason="pending";
static struct xddx_pci xpci;
static uint32_t vram, reg_bytes, framebuffer_phys, register_phys;
enum {C_COLOR,C_MONO,C_REGS,C_TAIL,C_VGA,NCLAIMS};
static int claims[NCLAIMS]={-1,-1,-1,-1,-1};
static gen_t generations[NCLAIMS];
/* Reserved once per load (kernel windows are reusable), given back by the
 * module's exit with the capacities they were reserved with. */
static void *frame_window,*reg_window,*vga_window;
static uint32_t frame_window_bytes,reg_window_bytes;
static volatile uint8_t *frame_map,*reg_map,*vga_map;
extern const struct display_driver cirrus_driver;
static const struct display_match matches[]={
    {0x1013,0x0038,3,255},{0x1013,0x0040,3,255},{0x1013,0x004c,3,255},
    {0x1013,0x00a0,3,255},{0x1013,0x00a4,3,255},{0x1013,0x00a8,3,255},
    {0x1013,0x00ac,3,255},{0x1013,0x00b8,3,255},{0x1013,0x00bc,3,255},
    {0x1013,0x00d0,3,255},{0x1013,0x00d4,3,255},{0x1013,0x00d5,3,255},{0x1013,0x00d6,3,255}
};
static bool laguna(uint16_t d){return d==0xd0 || d==0xd4 || d==0xd5 || d==0xd6;}
static unsigned frame_bar(const struct pci_func *p){return laguna(p->device) && p->device!=0xd6?1:0;}
static bool probe(const struct pci_func *p)
{
    return p && cirrus_port_device(p->vendor,p->device) && p->class_code==3 && !p->subclass &&
        !(p->header_type&0x7f) && (p->command&3)==3 && !(p->bar[frame_bar(p)]&7) &&
        (p->bar[frame_bar(p)]&~15u);
}
static const struct pci_func *owner(const struct fb_device *f)
{
    const struct display_driver *const table[]={&cirrus_driver};const struct pci_func *p=0;
    return display_driver_select(f,table,1,&p)?p:0;
}
static bool eligible(const struct fb_device *f)
{
    const char *why;struct xddx_layout l;struct xddx_mode m;
    if(display_accel_disabled(&why)){reason=why;return false;}
    if(blocked || engine.quarantined){reason="quarantined";return false;}
    const struct pci_func *p=owner(f);
    if(!p || !cirrus_ddx_describe(p->device,f,&l,&m)){reason="unsupported_framebuffer";return false;}
    return true;
}
#ifdef CIRRUS_HOST
extern uint8_t cirrus_host_in(uint16_t);
extern void cirrus_host_out(uint16_t,uint8_t);
extern uint32_t cirrus_host_read(uint32_t,unsigned);
extern void cirrus_host_write(uint32_t,unsigned,uint32_t);
extern uint64_t cirrus_host_now(void);
extern void cirrus_host_delay(unsigned);
static uint8_t port_in(uint16_t p){return cirrus_host_in(p);}
static void port_out(uint16_t p,uint8_t v){cirrus_host_out(p,v);}
static uint64_t clock_us(void){return cirrus_host_now();}
static void delay_us(unsigned us){cirrus_host_delay(us);}
#else
static uint8_t port_in(uint16_t p){return inb(p);}
static void port_out(uint16_t p,uint8_t v){outb(p,v);}
static uint64_t clock_us(void)
{
    if(!cpu_tsc_available() || !ktime_tsc_per_ms())return ktime_ticks()*1000;
    uint64_t c=ktime_cycles();return c/ktime_tsc_per_ms()*1000+c%ktime_tsc_per_ms()*1000/ktime_tsc_per_ms();
}
static void delay_us(unsigned us){(void)hw_delay_us(us,HW_DELAY_STEP_US,0);}
#endif
static bool live_claim(unsigned i)
{
    if(claims[i]<0 || !registry_valid(claims[i],generations[i]))return false;
    const struct resource *r=registry_get((unsigned)claims[i]);return r && r->state==RS_ACTIVE;
}
static bool frame_valid(void)
{
    const struct fb_device *f=&engine.fb;
    const struct resource *r=f->handle>=0?registry_get((unsigned)f->handle):0;
    return r && r->generation==f->generation &&
        (mode_transaction?r->state==RS_QUIESCING:registry_valid(f->handle,f->generation) && r->state==RS_ACTIVE) && r->type==RES_MMIO &&
        r->start==f->phys && r->end==f->phys+f->size;
}
static bool idle(int h,gen_t g)
{(void)h;(void)g;return engine.cpu_safe && !engine.active && !frame_map && !reg_map && !vga_map;}
static int release(void)
{
    if(!engine.cpu_safe)return -EIO;
    if(frame_map)vmm_revoke_mmio((void *)frame_map,vram);
    if(reg_map)vmm_revoke_mmio((void *)reg_map,reg_bytes);
    if(vga_map)vmm_revoke_mmio((void *)vga_map,0x10000);
    frame_map=reg_map=vga_map=0;
    int e=0;
    for(unsigned i=0;i<NCLAIMS;i++)if(claims[i]>=0){
        const struct resource *r=registry_get((unsigned)claims[i]);
        int x=r && r->generation==generations[i] && r->state==RS_CLAIMED?0:
            registry_quiesce(claims[i],generations[i],idle);
        if(!x)x=registry_release(claims[i],generations[i]);
        if(x){(void)registry_quarantine(claims[i],generations[i]);e=-EIO;blocked=true;}
        claims[i]=-1;
    }
    acquired=false;
    if(!ddx.port)xddx_pool_trim(&pool);
    return e;
}
static int claim(unsigned i,enum res_type t,uint32_t base,uint32_t bytes)
{
    claims[i]=registry_claim(t,base,base+bytes,"cirrus",false);
    if(claims[i]<0)return claims[i];
    generations[i]=registry_get((unsigned)claims[i])->generation;
    return registry_activate(claims[i],generations[i]);
}
static bool extent(uint32_t base,uint32_t bytes)
{
    uint64_t end=(uint64_t)base+bytes;
    const struct ciuki_boot_info *boot=bootinfo_get(); /* read-only accessor (kernel.h; a module import) */
    if(!bytes || base<0x100000 || end>UINT32_MAX ||
        (base<boot->kernel_end && end>boot->kernel_start))return false;
    for(unsigned i=0;i<boot->e820_count;i++){
        const struct ciuki_e820 *r=&boot->e820[i];
        if(r->type==CBI_E820_RAM && base<r->base+r->length && end>r->base)return false;
    }
    return true;
}
static int acquire(const struct pci_func *p,const struct fb_device *f)
{
    if(acquired)return -EBUSY;
    unsigned fbbar=frame_bar(p),regbar=fbbar^1;
    vram=bootinfo_get()->display.vram_bytes;framebuffer_phys=p->bar[fbbar]&~15u;register_phys=p->bar[regbar]&~15u;
    reg_bytes=laguna(p->device)?0x4000:0x1000;
    if(!vram || vram>8u*1024*1024 || (vram&(PAGE_SIZE-1)) || f->phys!=framebuffer_phys ||
        f->size>=vram || !extent(framebuffer_phys,vram) ||
        (register_phys && ((p->bar[regbar]&7) || !extent(register_phys,reg_bytes))))return -ENODEV;
    engine.fb=*f;engine.cpu_safe=true;
    xpci=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=p->bar[0]&~15u,.primary=true};
    xpci.bar[fbbar]=framebuffer_phys;xpci.bar_bytes[fbbar]=vram;
    xpci.bar[regbar]=register_phys;xpci.bar_bytes[regbar]=register_phys?reg_bytes:0;
    int e=claim(C_COLOR,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if(!e)e=claim(C_MONO,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    if(!e)e=claim(C_TAIL,RES_MMIO,f->phys+f->size,vram-f->size);
    if(!e && register_phys)e=claim(C_REGS,RES_MMIO,register_phys,reg_bytes);
    if(!e)e=claim(C_VGA,RES_MMIO,0xa0000,0x10000);
    if(!e){
        if(!frame_window && (frame_window=vmm_reserve_mmio(vram)))frame_window_bytes=vram;
        if(register_phys && !reg_window && (reg_window=vmm_reserve_mmio(reg_bytes)))reg_window_bytes=reg_bytes;
        if(!vga_window)vga_window=vmm_reserve_mmio(0x10000);
        frame_map=frame_window && vram<=frame_window_bytes?
            vmm_replace_framebuffer(frame_window,frame_window_bytes,framebuffer_phys,vram):0;
        reg_map=register_phys && reg_window && reg_bytes<=reg_window_bytes?
            vmm_replace_mmio(reg_window,reg_window_bytes,register_phys,reg_bytes):0;
        vga_map=vga_window?vmm_replace_mmio(vga_window,0x10000,0xa0000,0x10000):0;
        if(!frame_map || (register_phys && !reg_map) || !vga_map)e=-ENOMEM;
    }
    if(e){(void)release();return e;}
    acquired=true;return 0;
}
static int sv_map(void *ctx,enum xddx_map_kind k,uint64_t phys,uint32_t bytes,void **out)
{
    (void)ctx;*out=0;
    if(!acquired || !frame_valid())return -EIO;
    if(k==XDDX_MAP_FRAMEBUFFER && phys==framebuffer_phys && bytes<=vram && live_claim(C_TAIL))*out=(void *)frame_map;
    else if(k==XDDX_MAP_REGISTERS && phys==register_phys && bytes<=reg_bytes && live_claim(C_REGS))*out=(void *)reg_map;
    else if(k==XDDX_MAP_VGA && phys==0xa0000 && bytes==0x10000 && live_claim(C_VGA))*out=(void *)vga_map;
    return *out?0:-EINVAL;
}
static void sv_unmap(void *ctx,enum xddx_map_kind k,void *p,uint32_t bytes)
{(void)ctx;(void)k;(void)p;(void)bytes;/* Physical aliases end only after idle and LeaveVT. */}
static uint32_t sv_read(void *ctx,uint32_t at,unsigned width)
{
    (void)ctx;
    if(!live_claim(C_REGS) || !reg_map || (width!=8 && width!=16 && width!=32) || at>reg_bytes-width/8)return UINT32_MAX;
#ifdef CIRRUS_HOST
    return cirrus_host_read(at,width);
#else
    volatile uint8_t *p=reg_map+at;
    return width==8?*p:width==16?*(volatile uint16_t *)(void *)p:*(volatile uint32_t *)(void *)p;
#endif
}
static void sv_write(void *ctx,uint32_t at,unsigned width,uint32_t v)
{
    (void)ctx;
    if(!live_claim(C_REGS) || !reg_map || (width!=8 && width!=16 && width!=32) || at>reg_bytes-width/8)return;
#ifdef CIRRUS_HOST
    cirrus_host_write(at,width,v);
#else
    volatile uint8_t *p=reg_map+at;
    if(width==8)*p=(uint8_t)v;else if(width==16)*(volatile uint16_t *)(void *)p=(uint16_t)v;else *(volatile uint32_t *)(void *)p=v;
#endif
}
static bool owns_port(uint16_t p)
{return ciuki_vga_color_port(p)?live_claim(C_COLOR):ciuki_vga_mono_port(p)?live_claim(C_MONO):false;}
static uint8_t sv_in(void *ctx,uint16_t p){(void)ctx;return owns_port(p)?port_in(p):255;}
static void sv_out(void *ctx,uint16_t p,uint8_t v){(void)ctx;if(owns_port(p))port_out(p,v);}
static uint64_t sv_now(void *ctx){(void)ctx;return clock_us();}
static void sv_delay(void *ctx,unsigned us){(void)ctx;delay_us(us);}
static void *sv_alloc(void *ctx,size_t bytes){(void)ctx;return xddx_pool_alloc(&pool,bytes);}
static void sv_free(void *ctx,void *p,size_t bytes){(void)ctx;(void)bytes;xddx_pool_free(&pool,p);}
static const struct xddx_services services={.map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.now_us=sv_now,.delay_us=sv_delay,.alloc=sv_alloc,.free=sv_free};
static bool live(void){return engine.active && !engine.quarantined && frame_valid();}
static void quarantine(const char *why)
{engine.quarantined=true;engine.active=false;engine.reason=why?why:"quarantined";blocked=true;}
static int outcome(int e)
{
    if(!e){engine.operations++;return 0;}
    if(e==-EINVAL || e==-EOPNOTSUPP)return -EOPNOTSUPP;
    if(e==-ETIMEDOUT)engine.cpu_safe=false;
    quarantine("engine_fault");return e;
}
static int op_sync(void *ctx)
{
    (void)ctx;
    if(!ddx.port)return engine.cpu_safe?0:-EIO;
    if(!frame_valid() || !live_claim(C_COLOR) || !live_claim(C_MONO) || !live_claim(C_TAIL) ||
        !live_claim(C_VGA) || (register_phys && !live_claim(C_REGS))){
        engine.cpu_safe=false;quarantine("lease_lost");return -EIO;
    }
    engine.waits++;
    int e=cirrus_port_sync(ddx.port);
    if(e){engine.cpu_safe=false;quarantine("engine_timeout");}
    return e;
}
/* The DDX already owns C_TAIL for its framebuffer mapping and cursor. Admit
 * only complete linear rows below the exact upstream cursor allocation. */
static uint32_t offscreen(void *ctx,uint32_t *first)
{
    (void)ctx;if(first)*first=0;
    if(!live() || !live_claim(C_TAIL) || !frame_map)return 0;
    struct cirrus_info info;cirrus_port_info(ddx.port,&info);
    uint32_t limit=vram;
    if(info.cursor_offset && info.cursor_offset<limit)limit=info.cursor_offset;
    if(limit>0x400000u)limit=0x400000u; /* AdjustFrame's 20-bit dword address */
    uint32_t begin=(engine.fb.size+engine.fb.pitch-1)/engine.fb.pitch,end=limit/engine.fb.pitch;
    if(end>2048)end=2048;
    if(begin>=end || cirrus_port_resident_rows(ddx.port,end))return 0;
    engine.resident_first=begin;engine.resident_end=end;
    if(first)*first=begin;return end;
}
static bool resident_rect(const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=engine.fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=engine.fb.height ||
         (engine.resident_end && (uint32_t)r->y>=engine.resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=engine.resident_end));
}
static int wait_vblank(void *ctx)
{(void)ctx;return live()?cirrus_port_wait_vblank(ddx.port):-EOPNOTSUPP;}
static void panic_home(void *ctx)
{(void)ctx;cirrus_port_home(ddx.port);}
static int flip(void *ctx,uint32_t row,bool wait)
{
    (void)ctx;
    if(!live())return -EIO;
    if(row && (!engine.resident_end || row<engine.resident_first ||
        (uint64_t)row+engine.fb.height>engine.resident_end || ((uint64_t)row*engine.fb.pitch&7u)))return -EINVAL;
    /* Laguna 5462/5464 uses groups of three scanlines at packed 24 bpp. */
    if(row && laguna(xpci.device) && xpci.device!=0xd6 && engine.fb.bpp==24 && row%3)return -EINVAL;
    int e=cirrus_port_adjust_frame(ddx.port,row);
    return !e && wait?wait_vblank(ctx):e;
}
static int resident_release(void *ctx)
{
    (void)ctx;
    if(!engine.resident_end)return 0;
    int e=op_sync(0);
    if(!e)e=cirrus_port_adjust_frame(ddx.port,0);
    if(!e)e=wait_vblank(ctx);
    if(!e)e=cirrus_port_resident_rows(ddx.port,0);
    if(!e)engine.resident_first=engine.resident_end=0;
    return e;
}
static int write_rect(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    (void)ctx;
    if(!live())return -EIO;
    if(!rows || !resident_rect(dst) || !resident_rect(clip) || clip->x<dst->x || clip->y<dst->y ||
        (uint64_t)(uint32_t)clip->x+(uint32_t)clip->width>(uint32_t)dst->x+(uint32_t)dst->width ||
        (uint64_t)(uint32_t)clip->y+(uint32_t)clip->height>(uint32_t)dst->y+(uint32_t)dst->height ||
        stride<(uint64_t)(uint32_t)dst->width*(engine.fb.bpp/8))return -EOPNOTSUPP;
    int e=op_sync(0);if(e)return e;
    for(int32_t y=0;y<clip->height;y++)
        memcpy((void *)(frame_map+(size_t)(clip->y+y)*engine.fb.pitch+(size_t)clip->x*(engine.fb.bpp/8)),
            (const uint8_t *)rows+(size_t)(clip->y-dst->y+y)*stride+(size_t)(clip->x-dst->x)*(engine.fb.bpp/8),
            (size_t)clip->width*(engine.fb.bpp/8));
    framebuffer_write_drain();return 0;
}
static int op_fill(void *ctx,const struct fb_rect *r,uint32_t v)
{(void)ctx;return live()?resident_rect(r)?outcome(cirrus_port_fill(ddx.port,r->x,r->y,r->width,r->height,v)):-EOPNOTSUPP:-EIO;}
static int op_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    (void)ctx;struct fb_rect dst={x,y,r?r->width:0,r?r->height:0};
    return live()?resident_rect(r) && resident_rect(&dst)?
        outcome(cirrus_port_copy(ddx.port,r->x,r->y,x,y,r->width,r->height)):-EOPNOTSUPP:-EIO;
}
static int op_pattern(void *ctx,const struct fb_rect *r,const uint8_t b[8],uint32_t fg,uint32_t bg)
{(void)ctx;return live()?outcome(cirrus_ddx_pattern(&ddx,r,b,fg,bg)):-EIO;}
static int op_cursor_set(void *ctx,const struct accel_cursor *c)
{(void)ctx;return live()?outcome(cirrus_ddx_cursor_set(&ddx,c)):-EIO;}
static int op_cursor_move(void *ctx,int32_t x,int32_t y)
{(void)ctx;return live() && ddx.shape?cirrus_port_cursor_move(ddx.port,x,y):-EOPNOTSUPP;}
static int op_cursor_show(void *ctx,bool show)
{(void)ctx;return ddx.port && (!show || (live() && ddx.shape))?cirrus_port_cursor_show(ddx.port,show):-EOPNOTSUPP;}
static int op_cursor_off(void *ctx){return op_cursor_show(ctx,false);}
static unsigned op_caps(void *ctx){(void)ctx;return live()?cirrus_ddx_capabilities(&ddx):0;}
static bool op_cpu_ready(void *ctx){(void)ctx;return engine.cpu_safe;}
static int op_dpms(void *ctx,int mode){(void)ctx;return live()?outcome(cirrus_port_dpms(ddx.port,mode)):-EOPNOTSUPP;}
static int stop(void *ctx)
{
    (void)ctx;
    if(ddx.port){
        if(resident_release(0))return -EIO;
        if(op_sync(0))return -EIO;
        (void)cirrus_port_cursor_show(ddx.port,false);
        int e=cirrus_port_leave(ddx.port);if(e){engine.cpu_safe=false;return e;}
        cirrus_port_destroy(ddx.port);ddx.port=0;
    }
    engine.active=false;ddx.shape=false;
    return release();
}
static uint32_t pixel_read(const struct fb_device *d,unsigned x,unsigned y)
{uint32_t v=0;volatile uint8_t *p=d->mapped+y*d->pitch+x*(d->bpp/8);for(unsigned b=0;b<d->bpp/8;b++)v|=(uint32_t)p[b]<<(8*b);return v;}
static void pixel_write(const struct fb_device *d,unsigned x,unsigned y,uint32_t v)
{volatile uint8_t *p=d->mapped+y*d->pitch+x*(d->bpp/8);for(unsigned b=0;b<d->bpp/8;b++)p[b]=(uint8_t)(v>>(8*b));}
static int activation_probe(void *ctx)
{
    const struct fb_device *d=ctx;uint32_t saved[16];unsigned x=d->width-8,y=d->height-2;
    for(unsigned i=0;i<16;i++)saved[i]=pixel_read(d,x+i%8,y+i/8);
    struct fb_rect r={(int32_t)x,(int32_t)y,4,2};
    uint32_t color=(saved[0]^0x005aa536)&(d->bpp==32?UINT32_MAX:(1u<<d->bpp)-1);
    int e=op_fill(0,&r,color);if(!e)e=op_copy(0,&r,(int32_t)x+4,(int32_t)y);
    if(!e)for(unsigned i=0;i<16;i++)if(pixel_read(d,x+i%8,y+i/8)!=color){video_pixel_mismatch();break;}
    if(!op_sync(0) && engine.cpu_safe){for(unsigned i=0;i<16;i++)pixel_write(d,x+i%8,y+i/8,saved[i]);framebuffer_write_drain();}
    else e=-EIO;
    return e;
}
static const struct accel_ops *start(const struct fb_device *f,struct vfs *vfs)
{
    (void)vfs;
    if(!persisted || !eligible(f) || acquired)return 0;
    const struct pci_func *p=owner(f);if(!p)return 0;
    if(xddx_pool_reserve(&pool,CIRRUS_POOL_BYTES)){reason="pool_unavailable";return 0;}
    int e=acquire(p,f);if(e){xddx_pool_trim(&pool);reason="resource_unavailable";return 0;}
    /* The owner's boot frame is kept. Alpine uses its upstream PIO path
     * until an explicit mode enables MMIO; Laguna always uses MMIO. */
    static const struct xddx_option options[]={{"HWcursor","true"},{"MMIO","false"}};
    ddx.fb=*f;ddx.shape=false;
    (void)cirrus_ddx_describe(p->device,f,&ddx.layout,&ddx.mode);
    e=cirrus_port_open(&xpci,&services,options,ARRAY_SIZE(options),&ddx.port);
    if(!e)e=cirrus_port_attach(ddx.port,&ddx.layout,&ddx.mode);
    engine.ops=(struct accel_ops){.ctx=&engine,.sync=op_sync,.fill_rect=op_fill,.copy_rect=op_copy,
        .pattern_rect=op_pattern,.cursor_set=op_cursor_set,.cursor_move=op_cursor_move,.cursor_show=op_cursor_show,
        .cursor_off=op_cursor_off,.stop=stop,.capabilities=op_caps,.cpu_ready=op_cpu_ready,.dpms=op_dpms,
        .offscreen=offscreen,.write_rect=write_rect,.flip=flip,.wait_vblank=wait_vblank,
        .panic_home=panic_home,.resident_release=resident_release};
    if(!e){
        struct cirrus_info info;cirrus_port_info(ddx.port,&info);
        if(info.video_ram_kb*1024u!=vram || info.pitch_bytes!=f->pitch || !info.accel)e=-EOPNOTSUPP;
    }
    if(e){
        reason="ddx_refused";
        if(e==-ETIMEDOUT){engine.cpu_safe=false;quarantine("engine_timeout");return 0;}
        if(ddx.port){cirrus_port_destroy(ddx.port);ddx.port=0;}
        (void)release();return 0;
    }
    engine.active=true;engine.reason="active";
    if(fbdev_accel_probe(f,activation_probe,(void *)f)){quarantine("activation_failed");(void)stop(0);return 0;}
    reason="none";return &engine.ops;
}
static const struct accel_ops *fallback(void)
{
    if(!ddx.port){(void)release();return 0;}
    if(stop(0))return &engine.ops;
    return 0;
}
#define ATTEMPT_LEAF "accel.cfg" /* in the SETTINGS folder (system_settings_path) */
static int marker(struct vfs *vfs, bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",ATTEMPT_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2); if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(marker_table,path,&entry);
        if (!e && entry.size) { e=-EIO; blocked=true; goto done; }
        if (e && e!=-FS_ENOENT) goto done;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto done; }
    int fd=vfs_open(marker_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        const char text[]="accel=attempt\ndriver=cirrus\n";
        size_t written=0;
        e=vfs_write(marker_table,fd,text,sizeof(text)-1,&written);
        if (!e && written!=sizeof(text)-1) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd); if (!e) e=closed;
done:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get()) || persisted || engine.active) return -EIO;
    int e=marker(vfs,false);
    if (e) { blocked=true; reason="marker_unavailable"; }
    else persisted=true;
    return e;
}
static int attempt_end(struct vfs *vfs)
{
    if (!persisted || !engine.active || engine.quarantined) return -EIO;
    int e=marker(vfs,true);
    if (!e) persisted=false;
    else { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; blocked=true; return 0; }

static bool summary(bool *ready,bool *used,const char **why)
{*ready=engine.active && !engine.quarantined;*used=false;*why=engine.quarantined?engine.reason:reason;return true;}
static void snapshot(struct ciuki_accel_info *out)
{*out=(struct ciuki_accel_info){.driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE,.capabilities=op_caps(0),
    .quarantined=engine.quarantined,.generation=engine.fb.generation,.operations=engine.operations,.idle_waits=engine.waits};}
static void record(void)
{klog("[accel] driver=cirrus ddx=1.5.3 ready=%u quarantined=%u cpu_ready=%u ops=%llu waits=%llu pool_peak=%u reason=%s",
    engine.active,engine.quarantined,engine.cpu_safe,engine.operations,engine.waits,pool.peak,engine.quarantined?engine.reason:reason);}
/* The display service owns the whole transaction and lends its quiescing
 * framebuffer resource. The same DDX Save/ModeInit/LeaveVT sequence is used
 * for application modes and DOS, without BIOS calls or another owner. */
static const struct pci_func *single_adapter(void)
{
    const struct pci_func *p=0;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++){const struct pci_func *q=pci_get(i);if(q && q->class_code==3){p=q;count++;}}
    return count==1 && probe(p)?p:0;
}
static bool mode_supported(const struct fb_device *f,uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);const struct pci_func *p=single_adapter();
    if(!m || !p || !f || !f->present || f->windowed || blocked || engine.quarantined ||
        !bootinfo_get()->display.vram_bytes || (p->bar[frame_bar(p)]&~15u)!=f->phys ||
        (m->bpp!=8 && m->bpp!=16 && m->bpp!=24 && m->bpp!=32) || m->pitch%(m->bpp/8) ||
        (uint64_t)m->pitch*m->height>f->size)return false;
    struct xddx_layout l={m->bpp,m->bpp>=24?24:m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    return !cirrus_port_mode_valid(p->device,&l,&want,bootinfo_get()->display.vram_bytes/1024);
}
static int mode_prepare(const struct fb_device *f,uint16_t id)
{
    if(!mode_supported(f,id))return -EOPNOTSUPP;
    if(mode_transaction)return -EBUSY;
    mode_frame=*f;mode_pci=single_adapter();return 0;
}
static int mode_set(uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);
    if(!mode_transaction || !mode_pci || !m || !frame_valid())return -EIO;
    if(!mode_supported(&mode_frame,id))return -EOPNOTSUPP;
    struct xddx_layout l={m->bpp,m->bpp>=24?24:m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    int e=cirrus_port_enter(ddx.port,&l,&want);
    if(!e){struct cirrus_info info;cirrus_port_info(ddx.port,&info);
        if(info.pitch_bytes!=m->pitch || info.width!=m->width || info.height!=m->height)e=-EIO;}
    if(!e)active_mode=id;
    if(e==-ETIMEDOUT){engine.cpu_safe=false;quarantine("engine_timeout");}
    return e;
}
static int mode_begin(uint16_t id)
{
    if(!mode_pci || mode_transaction || acquired || ddx.port)return -EBUSY;
    if(xddx_pool_reserve(&pool,CIRRUS_POOL_BYTES))return -ENOMEM;
    mode_transaction=true;active_mode=0;
    int e=acquire(mode_pci,&mode_frame);
    static const struct xddx_option options[]={{"HWcursor","true"}};
    if(!e)e=cirrus_port_open(&xpci,&services,options,ARRAY_SIZE(options),&ddx.port);
    if(!e)e=mode_set(id);
    return e; /* Display rollback calls end even after a partial begin. */
}
static int mode_write(uint32_t offset,const void *data,uint32_t bytes)
{
    const struct dos_video_mode *m=dos_video_mode(active_mode);
    if(!mode_transaction || !m || !frame_map || !frame_valid() || !data ||
        offset>mode_frame.size || bytes>mode_frame.size-offset)return -EIO;
    const uint8_t *p=data;for(unsigned i=0;i<bytes;i++)frame_map[offset+i]=p[i];
    framebuffer_write_drain();return 0;
}
static int mode_end(void)
{
    if(!mode_transaction)return 0;
    if(!engine.cpu_safe)return -EIO;
    if(ddx.port){
        struct cirrus_info info;cirrus_port_info(ddx.port,&info);
        if(info.state==XDDX_ACTIVE && cirrus_port_sync(ddx.port)){engine.cpu_safe=false;quarantine("engine_timeout");return -EIO;}
        int e=info.state==XDDX_ACTIVE?cirrus_port_leave(ddx.port):0;
        if(e){engine.cpu_safe=false;quarantine("restore_failed");return e;}
        cirrus_port_destroy(ddx.port);ddx.port=0;
    }
    engine.active=false;int e=release();
    if(!e){active_mode=0;mode_transaction=false;mode_pci=0;xddx_pool_trim(&pool);}
    return e;
}
static int mode_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(active_mode);
    if(!out || !m || !mode_transaction || !frame_map || !frame_valid())return -EOPNOTSUPP;
    uint32_t cache=0;
    if(!vmm_cache_alias_ok(framebuffer_phys,mode_frame.size,cache)){
        cache=PTE_PCD|PTE_PWT;
        if(!vmm_cache_alias_ok(framebuffer_phys,mode_frame.size,cache))return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=framebuffer_phys,.bytes=mode_frame.size,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=frame_map};return 0;
}
static const struct display_mode_provider modes={.supported=mode_supported,.prepare=mode_prepare,.begin=mode_begin,
    .write=mode_write,.end=mode_end,.lfb=mode_lfb,.set_mode=mode_set,.indexed_dac_bits=6};
/* Every binding has ended (its stop revoked the three aliases and released
 * the claims): the windows go back to the kernel. A live alias here would be
 * a stop that did not settle, which keeps the binding quarantined and never
 * reaches exit; the windows then stay reserved. */
void cirrus_module_exit(void)
{
    if(frame_map || reg_map || vga_map || acquired)return;
    if(frame_window)vmm_release_mmio(frame_window,frame_window_bytes);
    if(reg_window)vmm_release_mmio(reg_window,reg_window_bytes);
    if(vga_window)vmm_release_mmio(vga_window,0x10000);
    frame_window=reg_window=vga_window=0;frame_window_bytes=reg_window_bytes=0;
}
const struct display_driver cirrus_driver={.id="cirrus",.name="Cirrus Logic GD54xx (X.Org DDX)",
    .matches=matches,.match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,.framebuffer_bar_for=frame_bar,
    .probe=probe,.eligible=eligible,.start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.quarantine=quarantine,.summary=summary,.snapshot=snapshot,.record=record,
    .attempt_files={ATTEMPT_LEAF},.modes=&modes,.mode_adapter=probe};
