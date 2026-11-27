/* No chip programming: the whole DDX uses these checked kernel services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "platform.h"
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/hw_delay.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
#if __STDC_HOSTED__
#include <errno.h>
#else
#include <ciuki/abi.h>
#endif
#ifdef I740_PLATFORM_HOST_TEST
extern uint32_t i740_host_read(volatile uint8_t *, unsigned);
extern void i740_host_write(volatile uint8_t *, unsigned, uint32_t);
extern uint8_t i740_host_in(uint16_t);
extern void i740_host_out(uint16_t, uint8_t);
#else
static uint32_t i740_host_read(volatile uint8_t *p, unsigned width)
{
    return width==8 ? *p : width==16 ? *(volatile uint16_t *)p : *(volatile uint32_t *)p;
}
static void i740_host_write(volatile uint8_t *p, unsigned width, uint32_t value)
{
    if(width==8)*p=(uint8_t)value;
    else if(width==16)*(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
#define i740_host_in inb
#define i740_host_out outb
#endif
static bool span(uint32_t base, uint32_t bytes)
{
    uint64_t end=(uint64_t)base+bytes;
    if(!bytes || end>UINT32_MAX || (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start))return false;
    for(unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if(e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base)return false;
    }
    return true;
}
static bool disjoint(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{return (uint64_t)a+an<=b || (uint64_t)b+bn<=a;}
static bool borrowed(const struct i740_platform *p)
{
    const struct resource *r=p->frame_handle>=0?registry_get((unsigned)p->frame_handle):NULL;
    return r && r->generation==p->frame_generation && r->type==RES_MMIO &&
        (r->state==RS_ACTIVE || r->state==RS_QUIESCING) && r->start==p->pci.bar0 &&
        r->end-r->start==p->frame_bytes;
}
static bool owned(const struct i740_platform *p, unsigned index)
{
    const struct resource *r=p->handle[index]>=0?registry_get((unsigned)p->handle[index]):NULL;
    uint32_t base=index==I740_COLOR?CIUKI_VGA_COLOR_FIRST:index==I740_MONO?CIUKI_VGA_MONO_FIRST:
        index==I740_REGISTERS?(uint32_t)p->pci.bar[1]:index==I740_OFFSCREEN?(uint32_t)p->pci.bar0+p->frame_bytes:0xa0000u;
    uint32_t bytes=index==I740_COLOR?CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST:
        index==I740_MONO?CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST:index==I740_REGISTERS?I740_REGISTER_BYTES:
        index==I740_OFFSCREEN?p->vram-p->frame_bytes:I740_FONT_BYTES;
    if(index==I740_OFFSCREEN && !bytes)return true;
    return r && r->generation==p->generation[index] && r->state==RS_ACTIVE &&
        r->type==(index<=I740_MONO?RES_PORT:RES_MMIO) && r->start==base && r->end-r->start==bytes;
}
bool i740_platform_live(const struct i740_platform *p)
{
    if(!p || !p->acquired || !borrowed(p) || !p->registers || !p->frame || !p->font)return false;
    for(unsigned i=0;i<I740_LEASES;i++)if(!owned(p,i))return false;
    return true;
}
static bool idle_lease(int handle, gen_t generation)
{(void)handle;(void)generation;return true;} /* release revokes every alias first */
static int withdraw(struct i740_platform *p)
{
    if(!p || !p->initialized)return -EINVAL;
    if(p->registers)vmm_revoke_mmio((void *)p->registers,I740_REGISTER_BYTES);
    if(p->frame)vmm_revoke_mmio((void *)p->frame,p->vram);
    if(p->font)vmm_revoke_mmio((void *)p->font,I740_FONT_BYTES);
    p->registers=p->frame=p->font=NULL;p->acquired=false;
    int error=0;
    for(unsigned i=0;i<I740_LEASES;i++) {
        if(p->handle[i]<0)continue;
        const struct resource *r=registry_get((unsigned)p->handle[i]);
        if(!r || r->generation!=p->generation[i]) {error=-EIO;continue;}
        int e=0;
        if(r->state==RS_ACTIVE)e=registry_quiesce(p->handle[i],p->generation[i],idle_lease);
        if(!e)e=registry_release(p->handle[i],p->generation[i]);
        if(e)error=e;else p->handle[i]=-1;
    }
    xddx_pool_trim(&p->pool);
    return error;
}
int i740_platform_release(struct i740_platform *p, bool restored)
{return restored?withdraw(p):-EBUSY;}
int i740_platform_handoff(struct i740_platform *p, const struct xddx *port)
{return i740_port_suspended(port)?withdraw(p):-EBUSY;}
static int claim(struct i740_platform *p, unsigned index, enum res_type type, uint32_t base, uint32_t bytes)
{
    int h=registry_claim(type,base,base+bytes,"i740-ddx",false);
    if(h<0)return h;
    p->handle[index]=h;
    const struct resource *r=registry_get((unsigned)h);
    if(!r)return -EIO;
    p->generation[index]=r->generation;
    return registry_activate(h,r->generation);
}
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    struct i740_platform *p=ctx;
    if(!out)return -EINVAL;
    *out=NULL;
    if(!i740_platform_live(p))return -EIO;
    if(kind==XDDX_MAP_REGISTERS && physical==p->pci.bar[1] && bytes==I740_REGISTER_BYTES)*out=(void *)p->registers;
    else if(kind==XDDX_MAP_FRAMEBUFFER && physical==p->pci.bar0 && bytes==p->vram)*out=(void *)p->frame;
    else if(kind==XDDX_MAP_VGA && physical==0xa0000 && bytes==I740_FONT_BYTES)*out=(void *)p->font;
    return *out?0:-EINVAL;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{(void)ctx;(void)kind;(void)address;(void)bytes;} /* only release withdraws leases */
static bool register_access(struct i740_platform *p, uint64_t physical, unsigned width)
{
    return (width==8 || width==16 || width==32) && !(physical&(width/8-1)) &&
        physical>=p->pci.bar[1] && physical-p->pci.bar[1]<=I740_REGISTER_BYTES-width/8 && i740_platform_live(p);
}
static int sv_physical_read(void *ctx, uint64_t physical, unsigned width, uint32_t *out)
{
    struct i740_platform *p=ctx;
    if(!out || !register_access(p,physical,width))return -EIO;
    *out=i740_host_read(p->registers+(uint32_t)(physical-p->pci.bar[1]),width);return 0;
}
static int sv_physical_write(void *ctx, uint64_t physical, unsigned width, uint32_t value)
{
    struct i740_platform *p=ctx;
    if(!register_access(p,physical,width))return -EIO;
    i740_host_write(p->registers+(uint32_t)(physical-p->pci.bar[1]),width,value);return 0;
}
static uint32_t sv_read(void *ctx, uint32_t at, unsigned width)
{struct i740_platform *p=ctx;uint32_t v=UINT32_MAX;(void)sv_physical_read(p,p->pci.bar[1]+at,width,&v);return v;}
static void sv_write(void *ctx, uint32_t at, unsigned width, uint32_t value)
{struct i740_platform *p=ctx;(void)sv_physical_write(p,p->pci.bar[1]+at,width,value);}
static bool port(struct i740_platform *p, uint16_t at)
{
    return i740_platform_live(p) && ((at>=CIUKI_VGA_COLOR_FIRST && at<CIUKI_VGA_COLOR_END) ||
        (at>=CIUKI_VGA_MONO_FIRST && at<CIUKI_VGA_MONO_END));
}
static uint8_t sv_in(void *ctx, uint16_t at) {return port(ctx,at)?i740_host_in(at):255;}
static void sv_out(void *ctx, uint16_t at, uint8_t value) {if(port(ctx,at))i740_host_out(at,value);}
static uint64_t sv_now(void *ctx)
{
    (void)ctx;
    uint64_t per_ms=ktime_tsc_per_ms();
    if(!cpu_tsc_available() || !per_ms)return ktime_ticks()*1000;
    uint64_t c=ktime_cycles();return c/per_ms*1000+c%per_ms*1000/per_ms;
}
static void sv_delay(void *ctx, unsigned us) {(void)ctx;(void)hw_delay_us(us,HW_DELAY_STEP_US,0);}
static void *sv_alloc(void *ctx, size_t bytes)
{struct i740_platform *p=ctx;return xddx_pool_alloc(&p->pool,bytes);}
static void sv_free(void *ctx, void *address, size_t bytes)
{struct i740_platform *p=ctx;(void)bytes;xddx_pool_free(&p->pool,address);}
static void sv_log(void *ctx, const char *format, va_list args)
{(void)ctx;char text[160];kvsnprintf(text,sizeof(text),format,args);klog("[i740] ddx %s",text);}
void i740_platform_init(struct i740_platform *p)
{
    memset(p,0,sizeof(*p));
    for(unsigned i=0;i<I740_LEASES;i++)p->handle[i]=-1;
    p->frame_handle=-1;p->initialized=true;
    p->services=(struct xddx_services){.ctx=p,.map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
        .physical_read=sv_physical_read,.physical_write=sv_physical_write,.port_in=sv_in,.port_out=sv_out,
        .now_us=sv_now,.delay_us=sv_delay,.alloc=sv_alloc,.free=sv_free,.log=sv_log};
}
int i740_platform_acquire(struct i740_platform *p, const struct pci_func *gpu, const struct fb_device *fb, uint32_t vram)
{
    if(!p || !p->initialized || !gpu || !fb)return -EINVAL;
    if(p->acquired)return -EBUSY;
    for(unsigned i=0;i<I740_LEASES;i++)if(p->handle[i]>=0)return -EBUSY;
    uint32_t base=gpu->bar[0]&~15u,reg=gpu->bar[1]&~15u;
    const struct resource *f=fb->handle>=0?registry_get((unsigned)fb->handle):NULL;
    if(!((gpu->vendor==0x8086 || gpu->vendor==0x003d) && (gpu->device==0x7800 || gpu->device==0x00d1)) ||
        gpu->class_code!=3 || gpu->subclass || (gpu->header_type&0x7f) || (gpu->command&3)!=3 ||
        (gpu->bar[0]&7) || (gpu->bar[1]&7) || base<0x100000 || reg<0x100000 ||
        (base&(PAGE_SIZE-1)) || (reg&(I740_REGISTER_BYTES-1)) ||
        !vram || vram>16u*1024u*1024u || (vram&(PAGE_SIZE-1)) ||
        pci_bar_bytes(gpu,0)<vram || pci_bar_bytes(gpu,1)<I740_REGISTER_BYTES ||
        !f || f->generation!=fb->generation || f->type!=RES_MMIO ||
        (f->state!=RS_ACTIVE && f->state!=RS_QUIESCING) || f->start!=base || fb->phys!=base ||
        f->end<=f->start || f->end-f->start>vram ||
        fb->size>f->end-f->start || !span(base,vram) || !span(reg,I740_REGISTER_BYTES) ||
        !disjoint(base,vram,reg,I740_REGISTER_BYTES) || !disjoint(base,vram,0xa0000,I740_FONT_BYTES) ||
        !disjoint(reg,I740_REGISTER_BYTES,0xa0000,I740_FONT_BYTES))return -ENODEV;
    p->pci=(struct xddx_pci){.vendor=gpu->vendor,.device=gpu->device,.revision=gpu->revision,.primary=true,
        .bar0=base,.bar={base,reg},.bar_bytes={pci_bar_bytes(gpu,0),pci_bar_bytes(gpu,1)}};
    p->frame_handle=fb->handle;p->frame_generation=fb->generation;p->frame_bytes=f->end-f->start;p->vram=vram;
    int e=xddx_pool_reserve(&p->pool,I740_POOL_BYTES);
    if(e)return e;
    e=claim(p,I740_COLOR,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if(!e)e=claim(p,I740_MONO,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    if(!e)e=claim(p,I740_REGISTERS,RES_MMIO,reg,I740_REGISTER_BYTES);
    if(!e && vram>p->frame_bytes)e=claim(p,I740_OFFSCREEN,RES_MMIO,base+p->frame_bytes,vram-p->frame_bytes);
    if(!e)e=claim(p,I740_FONT,RES_MMIO,0xa0000,I740_FONT_BYTES);
    if(!e) {
        if(!p->register_window)p->register_window=vmm_reserve_mmio(I740_REGISTER_BYTES);
        if(!p->frame_window)p->frame_window=vmm_reserve_mmio(16u*1024u*1024u);
        if(!p->font_window)p->font_window=vmm_reserve_mmio(I740_FONT_BYTES);
        if(!p->register_window || !p->frame_window || !p->font_window)e=-ENOMEM;
    }
    if(!e) {
        uint32_t prefix=(p->frame_bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        p->registers=vmm_replace_mmio(p->register_window,I740_REGISTER_BYTES,reg,I740_REGISTER_BYTES);
        /* Boot attachment must not reconfigure the presenter's MTRRs.
         * Match its existing alias attributes for the borrowed prefix;
         * the exclusively claimed offscreen tail can use uncached pages. */
        if(vmm_cache_alias_ok(base,prefix,PTE_PCD|PTE_PWT))
            p->frame=vmm_replace_mmio(p->frame_window,prefix,base,prefix);
        else if(vmm_cache_alias_ok(base,prefix,0))
            p->frame=vmm_alias_write_combined(p->frame_window,prefix,base,prefix);
        if(p->frame && vram>prefix) {
            void *tail=(uint8_t *)p->frame_window+prefix;
            if(!vmm_cache_alias_ok(base+prefix,vram-prefix,PTE_PCD|PTE_PWT) ||
                vmm_replace_mmio(tail,16u*1024u*1024u-prefix,base+prefix,vram-prefix)!=tail)e=-ENOMEM;
        }
        p->font=vmm_replace_mmio(p->font_window,I740_FONT_BYTES,0xa0000,I740_FONT_BYTES);
        if(!p->registers || !p->frame || !p->font)e=-ENOMEM;
    }
    if(e) {int rollback=i740_platform_release(p,true);return rollback?rollback:e;}
    p->acquired=true;
    if(!i740_platform_live(p)) {int rollback=i740_platform_release(p,true);return rollback?rollback:-EIO;}
    return 0;
}
