/* The kernel display owner lends its leases to the complete OpenChrome DDX.
 * Device programming stays in upstream callbacks. SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/hw_delay.h>
#include <ciuki/vga_ports.h>
#include "ddx.h"
#include "unichrome3d.h"
#include "via_platform.h"
#include "via_drm/uc_via_drm.h"
#include "../xddx/include/resources.h"
#include "../../../../../third_party/xf86-video-openchrome-0.6.0/ciuki/chrome_port.h"

static struct chrome_port *port;
extern bool fbdev_stop_task(void) __attribute__((weak));
static struct uc_engine *owner;
static const struct pci_func *gpu;
static volatile uint8_t *regs;
static uint32_t vram;
static struct chrome_platform platform;
enum {BLT,VGA,MONO,COLOUR,RESOURCES};
static struct xddx_resource access[RESOURCES]={
    {.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1}};
static void *fb_window;
static uint8_t *fb_alias;
static uint32_t fb_capacity;
struct bo_lease { int handle; gen_t generation; uint32_t offset,bytes; bool used,borrowed; };
static struct bo_lease bos[64]; /* same bound as the resource registry */
static bool stopped,transport_failed,drm_bound;
static bool session_reopening;
/* Failed client retirement owns CPU metadata and checked teardown I/O
 * without taking the ordinary drawing admission. Serialize it with every
 * owner lifetime transition; a try gate preserves presenter/DRM order. */
static bool owner_transition;
static bool transition_begin(void)
{
    bool expected=false;
    return __atomic_compare_exchange_n(&owner_transition,&expected,true,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
static void transition_end(void) { __atomic_store_n(&owner_transition,false,__ATOMIC_RELEASE); }
static bool lease(void *ctx,uint64_t epoch)
{
    (void)ctx;
    if (owner && owner->retiring && owner->quarantined && owner->cpu_safe)
        /* Permit CPU retirement bookkeeping before parked aliases return.
         * Every original I/O callback still validates its concrete lease. */
        return !transport_failed && epoch==platform.generation;
    return !transport_failed && owner && owner->fb && (!owner->session_away || session_reopening) && epoch==owner->generation &&
        epoch==owner->fb->generation && owner->io.valid(owner->io.ctx);
}
static int quiesce(void *ctx)
{
    (void)ctx;
    if (!lease(NULL,platform.generation)) return -ESTALE;
    if (owner->quarantined && owner->cpu_safe) return 0;
    return uc_engine_quiesce(owner);
}
static bool idle_proof(int h,gen_t g)
{
    (void)h;(void)g;
    return owner && owner->cpu_safe;
}
/* fx-chromerec Part 9 (review r6 finding 3): the legacy VGA leases (the
 * A0000h window, MONO 3B0h-3BBh, COLOUR 3C0h-3DFh) are CPU-only resources:
 * the engine decodes no legacy I/O and the window is a CPU aperture. The
 * owner transition excludes every native callback (the CPU is their only
 * user) and the window's alias must already be revoked, so their release
 * never depends on the engine certificate, as Linux vga_arb_release and
 * vga_put (drivers/pci/vgaarb.c, v6.1) have no device-idle condition. */
static bool legacy_idle(int h,gen_t g)
{
    (void)h;(void)g;
    return owner && __atomic_load_n(&owner_transition,__ATOMIC_ACQUIRE) && !access[VGA].mapped;
}
static int acquire(unsigned slot,enum res_type type,uint32_t base,uint32_t bytes)
{ return xddx_claim(&access[slot],type,base,bytes,"unichrome-ddx"); }
static int bo_claim(void *ctx,uint32_t offset,uint32_t bytes)
{
    (void)ctx;
    if(!lease(NULL,platform.generation) || !bytes || offset>vram || bytes>vram-offset)return -EINVAL;
    struct bo_lease *b=NULL;
    for(unsigned i=0;i<ARRAY_SIZE(bos);i++) {
        if(bos[i].used && offset<bos[i].offset+bos[i].bytes && bos[i].offset<offset+bytes)return -EBUSY;
        if(!bos[i].used && !b)b=&bos[i];
    }
    if(!b)return -ENOMEM;
    const struct fb_device *fb=owner->fb;
    *b=(struct bo_lease){.handle=-1,.offset=offset,.bytes=bytes};
    if(offset<fb->size) {
        /* Only the front BO can borrow visible pixels. Validate the exact
         * active fbdev lease, not merely an address within a BAR. */
        const struct resource *r=registry_get(fb->handle);
        if(offset || bytes!=fb->size || !r || r->type!=RES_MMIO ||
           r->start!=fb->phys || r->end-r->start!=fb->size ||
           r->generation!=fb->generation || r->state!=RS_ACTIVE ||
           !r->owner || strncmp(r->owner,"fbdev",sizeof("fbdev")))return -EACCES;
        b->borrowed=true;
    } else {
        b->handle=registry_claim(RES_MMIO,fb->phys+offset,fb->phys+offset+bytes,"unichrome-ddx-bo",false);
        if(b->handle<0)return b->handle;
        const struct resource *r=registry_get(b->handle);
        if(!r){b->used=true;return -EIO;}
        b->generation=r->generation;
        int e=registry_activate(b->handle,b->generation);
        if(e) {
            /* Activation has not published the BO to the device. */
            if(registry_release(b->handle,b->generation)) {
                registry_quarantine(b->handle,b->generation);b->used=true;
            }
            return e;
        }
    }
    b->used=true;return 0;
}
static int bo_release(void *ctx,uint32_t offset,uint32_t bytes)
{
    (void)ctx;
    if(!lease(NULL,platform.generation))return -ESTALE;
    for(unsigned i=0;i<ARRAY_SIZE(bos);i++) {
        struct bo_lease *b=&bos[i];
        if(!b->used || b->offset!=offset || b->bytes!=bytes)continue;
        int e=b->borrowed?0:quiesce(NULL);
        if(!e && !b->borrowed)e=registry_quiesce(b->handle,b->generation,idle_proof);
        if(!e && !b->borrowed)e=registry_release(b->handle,b->generation);
        if(e)return e;
        b->used=false;return 0;
    }
    return -EINVAL;
}
static int map(void *ctx,enum xddx_map_kind kind,uint64_t at,uint32_t bytes,void **out)
{
    (void)ctx;*out=NULL;
    if(!lease(NULL,platform.generation))return -ESTALE;
    uint32_t mmio=gpu->bar[1]&~15u;
    if(kind==XDDX_MAP_REGISTERS && at==mmio && bytes==0xd000)*out=(void *)regs;
    else if(kind==XDDX_MAP_REGISTERS && at==(uint64_t)mmio+0x200000 && bytes==0x200000) {
        if(pci_bar_bytes(gpu,1)<0x400000 || !xddx_extent((uint32_t)at,bytes))return -EINVAL;
        int e=acquire(BLT,RES_MMIO,(uint32_t)at,bytes);
        if(!e)e=xddx_map(&access[BLT],false);
        if(e)return e;
        *out=(void *)access[BLT].mapped;
    } else if(kind==XDDX_MAP_FRAMEBUFFER && at==owner->fb->phys && bytes==vram) {
        if(fb_window && fb_capacity!=bytes)return -EBUSY;
        if(!fb_window){fb_window=vmm_reserve_mmio(bytes);if(fb_window)fb_capacity=bytes;}
        if(fb_window)fb_alias=vmm_replace_framebuffer(fb_window,fb_capacity,(uint32_t)at,bytes);
        *out=fb_alias;
    } else if(kind==XDDX_MAP_VGA && at==0xa0000 && bytes==0x10000) {
        /* vgaHW maps/unmaps the font window more than once per generation.
         * The kernel retains this alias until stop, so lend it again only
         * with the same live lease; never claim it a second time. */
        int e=access[VGA].handle<0?acquire(VGA,RES_MMIO,0xa0000,bytes):
            xddx_resource_valid(&access[VGA]) && access[VGA].physical==at &&
            access[VGA].bytes==bytes?0:-EIO;
        if(!e && !access[VGA].mapped)e=xddx_map(&access[VGA],false);
        if(e)return e;
        *out=(void *)access[VGA].mapped;
    }
    return *out?0:-ENOMEM;
}
static void unmap(void *ctx,enum xddx_map_kind kind,void *ptr,uint32_t bytes)
{
    (void)ctx;(void)kind;
    if(ptr==fb_alias){vmm_revoke_mmio(ptr,bytes);fb_alias=NULL;}
    /* Register/VGA aliases outlive the driver's maps until proven stop. */
}
static int physical_read(void *ctx,uint64_t at,unsigned width,uint32_t *value)
{
    (void)ctx;*value=0;
    if(!lease(NULL,platform.generation) || (owner->retiring && !owner->io.valid(owner->io.ctx)))return -ESTALE;
    if((width!=8 && width!=16 && width!=32) || (at&(width/8-1)))return -EINVAL;
    uint64_t base=gpu->bar[1]&~15u;
    volatile uint8_t *ptr=NULL;
    if(at>=base && at-base<=0xd000-width/8)ptr=regs+(uint32_t)(at-base);
    else if(xddx_resource_valid(&access[BLT]) && access[BLT].mapped &&
            at>=access[BLT].physical && at-access[BLT].physical<=access[BLT].bytes-width/8)
        ptr=access[BLT].mapped+(uint32_t)(at-access[BLT].physical);
    if(!ptr)return -EACCES;
#ifdef UC_HOST_TEST
    extern int uc_test_physical_read(uint64_t,unsigned,uint32_t *);
    return uc_test_physical_read(at,width,value);
#else
    *value=width==8?*ptr:width==16?*(volatile uint16_t *)ptr:*(volatile uint32_t *)ptr;
    return 0;
#endif
}
static int physical_write(void *ctx,uint64_t at,unsigned width,uint32_t value)
{
    /* Check without reading a register (reads can have device side effects). */
    (void)ctx;
    if(!lease(NULL,platform.generation) || (owner->retiring && !owner->io.valid(owner->io.ctx)))return -ESTALE;
    if((width!=8 && width!=16 && width!=32) || (at&(width/8-1)))return -EINVAL;
    uint64_t base=gpu->bar[1]&~15u;
    volatile uint8_t *ptr=NULL;
    if(at>=base && at-base<=0xd000-width/8)ptr=regs+(uint32_t)(at-base);
    else if(xddx_resource_valid(&access[BLT]) && access[BLT].mapped &&
            at>=access[BLT].physical && at-access[BLT].physical<=access[BLT].bytes-width/8)
        ptr=access[BLT].mapped+(uint32_t)(at-access[BLT].physical);
    if(!ptr)return -EACCES;
#ifdef UC_HOST_TEST
    extern int uc_test_physical_write(uint64_t,unsigned,uint32_t);
    return uc_test_physical_write(at,width,value);
#else
    if(width==8)*ptr=(uint8_t)value;
    else if(width==16)*(volatile uint16_t *)ptr=(uint16_t)value;
    else *(volatile uint32_t *)ptr=value;
    return 0;
#endif
}
static bool port_valid(uint16_t p)
{ return (ciuki_vga_mono_port(p) && xddx_resource_valid(&access[MONO])) ||
         (ciuki_vga_color_port(p) && xddx_resource_valid(&access[COLOUR])); }
static int port_read(void *ctx,uint16_t p,uint8_t *value)
{
    (void)ctx;*value=0;
    if(!lease(NULL,platform.generation) || !port_valid(p))return -EACCES;
#ifdef UC_HOST_TEST
    extern uint8_t uc_test_port_in(uint16_t);
    *value=uc_test_port_in(p);
#else
    *value=inb(p);
#endif
    return 0;
}
static int port_write(void *ctx,uint16_t p,uint8_t value)
{
    (void)ctx;
    if(!lease(NULL,platform.generation) || !port_valid(p))return -EACCES;
#ifdef UC_HOST_TEST
    extern void uc_test_port_out(uint16_t,uint8_t);
    uc_test_port_out(p,value);
#else
    outb(p,value);
#endif
    return 0;
}
static uint32_t read_reg(void *ctx,uint32_t offset,unsigned width)
{ uint32_t value=UINT32_MAX;(void)physical_read(ctx,(gpu->bar[1]&~15u)+(uint64_t)offset,width,&value);return value; }
static void write_reg(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{ (void)physical_write(ctx,(gpu->bar[1]&~15u)+(uint64_t)offset,width,value); }
static uint8_t in_port(void *ctx,uint16_t p)
{ uint8_t value=255;(void)port_read(ctx,p,&value);return value; }
static void out_port(void *ctx,uint16_t p,uint8_t value){(void)port_write(ctx,p,value);}
static void *allocate(void *ctx,size_t n){(void)ctx;return kpages_alloc(n);}
static void deallocate(void *ctx,void *p,size_t n){(void)ctx;kpages_free(p,n);}
/* Standalone 2D hosts need no DMA provider. The canonical family links the
 * real VIA platform; an absent provider must refuse a requested transfer. */
extern void *uc_via_kernel_dma_alloc(struct uc_engine *,gen_t,size_t) __attribute__((weak));
extern int uc_via_kernel_dma_free(struct uc_engine *,gen_t,void *,size_t) __attribute__((weak));
extern void uc_via_kernel_bind(struct uc_engine *,const struct pci_func *,volatile uint8_t *,uint32_t) __attribute__((weak));
extern int uc_via_kernel_ddx_bind(struct uc_engine *,struct xddx_services *) __attribute__((weak));
extern int uc_via_kernel_ddx_unbind(struct uc_engine *) __attribute__((weak));
static void *dma_allocate(void *ctx,size_t n)
{
    (void)ctx;
    return lease(NULL,platform.generation) && uc_via_kernel_dma_alloc ?
        uc_via_kernel_dma_alloc(owner,platform.generation,n):NULL;
}
static int dma_deallocate(void *ctx,void *p,size_t n)
{
    (void)ctx;
    if(!lease(NULL,platform.generation))return -ESTALE;
    return uc_via_kernel_dma_free ? uc_via_kernel_dma_free(owner,platform.generation,p,n):-ENODEV;
}
static uint64_t now(void *ctx){(void)ctx;return owner->io.now(owner->io.ctx);}
static int delay(void *ctx,unsigned us)
{ (void)ctx;return lease(NULL,platform.generation)?hw_delay_us(us,HW_DELAY_STEP_US,0):-ESTALE; }
static void delay_us(void *ctx,unsigned us)
{ if(delay(ctx,us))transport_failed=true; /* subsequent checked access refuses */ }
static int pci_at(void *ctx,unsigned i,struct xddx_pci_function *out)
{
    (void)ctx;const struct pci_func *p=pci_get(i);
    if(!p)return -ENOENT;
    if(!lease(NULL,platform.generation))return -ESTALE;
    *out=(struct xddx_pci_function){.bus=p->bus,.device=p->dev,.function=p->fn,
        .vendor_id=p->vendor,.device_id=p->device,.revision=p->revision,
        .subvendor_id=p->sub_vendor,.subdevice_id=p->sub_device,
        .device_class=(uint32_t)p->class_code<<16|(uint32_t)p->subclass<<8|p->prog_if};
    return 0;
}
static int pci_read(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned off,uint32_t *out)
{
    (void)ctx;*out=0;
    if(!lease(NULL,platform.generation) || off>252 || (off&3))return -EINVAL;
    const struct pci_func *p=NULL;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *f=pci_get(i);
        if(f && f->bus==bus && f->dev==dev && f->fn==fn){p=f;break;}
    }
    if(!p)return -ENODEV;
#ifdef UC_HOST_TEST
    extern uint32_t uc_test_cfg(const struct pci_func *,unsigned);
    uint32_t value=uc_test_cfg(p,off);
#else
    uint32_t flags=irq_save(),old=inl(0xcf8);
    outl(0xcf8,0x80000000u|(uint32_t)bus<<16|(uint32_t)dev<<11|(uint32_t)fn<<8|off);
    uint32_t value=inl(0xcfc);outl(0xcf8,old);irq_restore(flags);
#endif
    if(value==UINT32_MAX)return -EIO;
    *out=value;return 0;
}
static int result(struct uc_engine *s,int error)
{
    if(error==-EAGAIN || error==-EINTR)return error;
    if(error==-EOPNOTSUPP || error==-EINVAL)return error;
    if(error){s->cpu_safe=false;uc_engine_quarantine(s,"openchrome_fault");}
    else s->cpu_safe=true;
    return error;
}
static int sync(void *ctx)
{
    struct uc_engine *s=ctx;
    /* fx-chromerec: a quarantined engine answers its recorded idle proof
     * without hardware access, and an away (parked) one has no register
     * authority. fx-chromefin part 14 (review r6 finding 1): the presenter's
     * stop task obtains a quarantined, present engine's cpu_safe proof
     * through our existing lease-checked GPU quiesce before entering DRI,
     * then runs the original DDX sync too. No foreign task gains authority. */
    /* fx-recland: a failed lifetime (fx-chromerec: the server's fault
     * stays latched after a failed recovery certificate) has no DDX sync:
     * chrome_port_sync refuses a faulted server, and result() would clear
     * the chrome_port_cpu_idle proof (recover_owned, stopped_lifetime) the
     * contained CPU presenter draws under. It answers that recorded proof,
     * as every other quarantined task does. */
    bool stop=s==owner && s->quarantined && !s->session_away && fbdev_stop_task && fbdev_stop_task() &&
        !chrome_port_fault(port);
    if (s->quarantined && !stop) return s->cpu_safe ? 0 : -EIO;
    if(s->session_away)return -EAGAIN;
    /* Checked again inside fbdev's presenter, after any wait to acquire it.
     * A parked VT is retryable; it is not a failed GPU idle observation. */
    if(port && s->active && !s->quarantined && !chrome_port_fault(port)) {
        struct chrome_info info;
        if(!chrome_port_info(port,&info) && info.state==XDDX_AWAY)return -EAGAIN;
    }
    int e=stop ? quiesce(NULL) : s->drm_quiesce?s->drm_quiesce(s):0;
    if(!e)e=chrome_port_sync(port);
    return result(s,e);
}
/* fx-chromefin part 14 (review r6 finding 1): the home-only part of the
 * resident release on a quarantined engine, for the presenter's stop task
 * after its own sync proved the engine idle (the predicate of
 * uc_ddx_xvmc_close and via_platform.c stop_idle). It returns scanout to row
 * 0, waits for retrace and drops the resident rows; a flip into the band,
 * new resident rows and every other task stay refused. */
static bool stop_home(const struct uc_engine *s)
{ return s==owner && s->quarantined && fbdev_stop_task && fbdev_stop_task() && s->cpu_safe; }
/* fx-recland: the same stop on a failed lifetime (the server's fault
 * latched, fx-chromerec). Its faulted server refuses AdjustFrame, the
 * retrace wait and the resident rows, so the home-only release takes the
 * register-only path of panic_home (home_registers below) and the CPU
 * retrace wait of the native engine (engine.c uc_engine_retrace); the server's
 * own resident record goes with chrome_port_destroy. Without it the stop
 * failed and the refused DDX sync or AdjustFrame (result()) cleared
 * cpu_safe, so the contained presenter could no longer draw on the CPU. */
static bool stop_failed_home(const struct uc_engine *s)
{ return stop_home(s) && !s->session_away && chrome_port_fault(port); }
static void home_registers(struct uc_engine *s);
static int failed_home(struct uc_engine *s,bool wait)
{
    if(!s->io.indexed || !s->io.indexed_write || !s->io.input_status || !s->io.valid(s->io.ctx))return -EOPNOTSUPP;
    home_registers(s);
    return wait ? uc_engine_retrace(&s->io) : 0;
}
static bool band(const struct uc_engine *s,int32_t x,int32_t y,int32_t width,int32_t height)
{
    if(x<0 || y<0 || width<=0 || height<=0 ||
       (uint64_t)(uint32_t)x+(uint32_t)width>s->fb->width)return false;
    uint64_t end=(uint64_t)(uint32_t)y+(uint32_t)height;
    return end<=s->fb->height || (s->resident_end && (uint32_t)y>=s->resident_first && end<=s->resident_end);
}
int uc_ddx_resident_rows(struct uc_engine *s,uint32_t first,uint32_t end)
{
    if(s!=owner || !port || ((!s->active || s->quarantined) && !(stop_home(s) && !first && !end)))return -EOPNOTSUPP;
    if((!end && first) || (end && (first<s->fb->height || first>=end)))return -EINVAL;
    int e=stop_failed_home(s) ? 0 : chrome_port_resident_rows(port,end);
    if(!e){s->resident_first=first;s->resident_end=end;}
    return e;
}
static int wait_vblank(void *ctx)
{
    struct uc_engine *s=ctx;
    if(s!=owner || !port || ((!s->active || s->quarantined) && !stop_home(s)))return -EOPNOTSUPP;
    if(stop_failed_home(s))return failed_home(s,true);
    int e=chrome_port_wait_vblank(port);
    return e && e!=-EOPNOTSUPP ? result(s,e) : e;
}
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct uc_engine *s=ctx;
    if(s!=owner || !port || ((!s->active || s->quarantined) && !(stop_home(s) && !row)))return -EOPNOTSUPP;
    uint64_t base=(uint64_t)row*s->fb->pitch;
    if((base&1u) || base>=(s->early_cle266 ? 0x2000000ull : 0x40000000ull) ||
       (row && (!s->resident_end || row<s->resident_first ||
                (uint64_t)row+s->fb->height>s->resident_end)))return -EINVAL;
    int e=sync(s);
    if(!e && stop_failed_home(s))return failed_home(s,wait);
    if(!e)e=chrome_port_adjust_frame(port,row);
    if(!e && wait)e=wait_vblank(s);
    return e && e!=-EOPNOTSUPP ? result(s,e) : e;
}
/* fx-chromerec Part 7 (review r4 finding 2): accel_ops.panic_home runs in
 * the panic path (fbdev.c fbdev_panic_scanout_home: interrupts off, no lock,
 * no engine wait, never schedules), so it cannot take flip()'s sync, the
 * port's DRI lock or drm_quiesce: a client holding the lock is ignored.
 * OpenChrome 0.6.0 VIAAdjustFrame (via_driver.c:287-300) sets the origin of
 * every CRTC (via_ums.c:997/1014 create IGA1 and IGA2):
 * viaIGA1SetFBStartingAddress (via_display.c:1339, 2-byte units, CR48 bits
 * 4:0 not on CLE266 AX, CR34 fire bits last) and viaIGA2SetFBStartingAddress
 * (via_display.c:2731, 8-byte units, CR62 bit 0 kept). Row 0 with front_bo
 * at offset 0 (uc_ddx_start refuses another) is Base 0: register writes only. */
static void home(void *ctx)
{
    struct uc_engine *s=ctx;
    if(!s || !s->active || !s->io.indexed_write || !s->io.indexed)return;
    home_registers(s);
}
static void home_registers(struct uc_engine *s)
{
    s->io.indexed_write(s->io.ctx,false,0x0d,0);
    s->io.indexed_write(s->io.ctx,false,0x0c,0);
    if(!s->early_cle266)
        s->io.indexed_write(s->io.ctx,false,0x48,(uint8_t)(s->io.indexed(s->io.ctx,false,0x48)&0xe0u));
    s->io.indexed_write(s->io.ctx,false,0x34,0);
    s->io.indexed_write(s->io.ctx,false,0x62,(uint8_t)(s->io.indexed(s->io.ctx,false,0x62)&0x01u));
    s->io.indexed_write(s->io.ctx,false,0x63,0);
    s->io.indexed_write(s->io.ctx,false,0x64,0);
    s->io.indexed_write(s->io.ctx,false,0xa3,0);
}
static int fill(void *ctx,const struct fb_rect *r,uint32_t colour)
{
    struct uc_engine *s=ctx;
    if(!s->active || s->quarantined)return -ENODEV;
    if(!r || !band(s,r->x,r->y,r->width,r->height))return -EINVAL;
    int e=sync(ctx);if(e)return e;
    s->cpu_safe=false;e=chrome_port_fill(port,r->x,r->y,r->width,r->height,colour);
    if(!e){e=chrome_port_sync(port);if(!e)s->operations++;}
    if(e==-EOPNOTSUPP || e==-EINVAL)s->cpu_safe=true;
    return result(s,e);
}
static int copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct uc_engine *s=ctx;
    if(!s->active || s->quarantined)return -ENODEV;
    if(!r || !band(s,r->x,r->y,r->width,r->height) || !band(s,x,y,r->width,r->height))return -EINVAL;
    int e=sync(ctx);if(e)return e;
    s->cpu_safe=false;e=chrome_port_copy(port,r->x,r->y,x,y,r->width,r->height);
    if(!e){e=chrome_port_sync(port);if(!e)s->operations++;}
    if(e==-EOPNOTSUPP || e==-EINVAL)s->cpu_safe=true;
    return result(s,e);
}
static bool cpu_ready(void *ctx){return ((struct uc_engine *)ctx)->cpu_safe;}
static unsigned capabilities(void *ctx)
{
    struct uc_engine *s=ctx;struct chrome_info info;
    return s->active && !s->quarantined && !chrome_port_fault(port) && !chrome_port_info(port,&info)?
        (info.accel?1u:0u)|(info.cursor?2u:0u):0;
}
static int cursor_set(void *ctx,const struct accel_cursor *c)
{
    struct uc_engine *s=ctx;
    if(!s->active || s->quarantined || !c)return -EINVAL;
    uint8_t source[512]={0},mask[512]={0};
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++) {
        if(c->image[y]&(1u<<(31-x)))source[y*8+x/8]|=1u<<(x&7);
        if(c->mask[y]&(1u<<(31-x)))mask[y*8+x/8]|=1u<<(x&7);
    }
    int e=chrome_port_cursor_image(port,source,mask);
    uint32_t colours[2]={c->background,c->foreground};
    for(unsigned i=0;i<2;i++)if(s->fb->bpp==16) {
        const struct fb_device *f=s->fb;uint32_t p=colours[i];
        colours[i]=(((p>>f->red_pos)&31)*255/31)<<16|
            (((p>>f->green_pos)&((1u<<f->green_size)-1))*255/((1u<<f->green_size)-1))<<8|
            (p&31)*255/31;
    }
    if(c->exact_rgb){colours[0]=c->background_rgb;colours[1]=c->foreground_rgb;}
    if(!e)e=chrome_port_cursor_colors(port,colours[0],colours[1]);
    return e && e!=-EOPNOTSUPP?result(s,e):e;
}
static int cursor_move(void *ctx,int32_t x,int32_t y)
{
    struct uc_engine *s=ctx;if(!s->active || s->quarantined)return -ENODEV;
    int e=chrome_port_cursor_move(port,x,y);return e && e!=-EOPNOTSUPP?result(ctx,e):e;
}
static int cursor_show(void *ctx,bool show)
{
    struct uc_engine *s=ctx;if(!s->active || s->quarantined)return -ENODEV;
    int e=chrome_port_cursor_show(port,show);return e && e!=-EOPNOTSUPP?result(ctx,e):e;
}
static int dpms(void *ctx,int mode)
{
    struct uc_engine *s=ctx;if(!s->active || s->quarantined)return -ENODEV;
    int e=chrome_port_dpms(port,mode);return e && e!=-EOPNOTSUPP?result(ctx,e):e;
}
static void set_pause(void *ctx,int (*pause)(void *),void *arg)
{ struct uc_engine *s=ctx;s->pause=pause;s->pause_ctx=arg; }
static int release_access(void)
{
    if(fb_alias){vmm_revoke_mmio(fb_alias,fb_capacity);fb_alias=NULL;}
    for(unsigned i=0;i<RESOURCES;i++) {
        int e=xddx_release(&access[i],idle_proof);if(e)return e;
    }
    return 0;
}
/* Exclusive fbdev activation probe, like the other nominated DDX owners.
 * Solid at depth 24 is refused by the pinned release. Verify native Copy
 * against CPU-seeded pixels without claiming that refused primitive works. */
int uc_ddx_probe(void *ctx)
{
    struct uc_engine *s=ctx;
    if(!s || !s->fb || s->fb->width<8 || s->fb->height<8)return -EINVAL;
    const struct fb_device *fb=s->fb;
    unsigned cpp=fb->bpp/8;
    uint8_t saved[8*8*4],expected[sizeof(saved)];
    int e=sync(s);if(e)return e;
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8*cpp;x++) {
        saved[y*8*cpp+x]=fb->mapped[y*fb->pitch+x];
        expected[y*8*cpp+x]=(uint8_t)(y*37+x*13+19);
        fb->mapped[y*fb->pitch+x]=expected[y*8*cpp+x];
    }
    s->io.drain(s->io.ctx);
    for(unsigned y=0;y<4;y++)memcpy(expected+(y+4)*8*cpp+4*cpp,expected+y*8*cpp,4*cpp);
    e=copy(s,&(struct fb_rect){0,0,4,4},4,4);
    if(!e)for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8*cpp;x++)
        if(fb->mapped[y*fb->pitch+x]!=expected[y*8*cpp+x])e=-EIO;
    int completion=sync(s);
    if(!completion && s->cpu_safe) {
        for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8*cpp;x++)
            fb->mapped[y*fb->pitch+x]=saved[y*8*cpp+x];
        s->io.drain(s->io.ctx);
    } else e=completion?completion:-EIO;
    if(e)uc_engine_quarantine(s,"openchrome_pixel_probe_failed");
    return e;
}
static int stopped_lifetime(struct uc_engine *s);
static int stop_owned(struct uc_engine *s)
{
    if(s!=owner)return -EINVAL;
    if(stopped)return 0;
    if(s->session_away || s->quarantined) return stopped_lifetime(s);
    if(chrome_port_application_busy(port))return -EBUSY;
    if(port && platform.services.dri1_retire) {
        int e=platform.services.dri1_retire(platform.services.drm_ctx);
        if(e)return e==-EBUSY?e:result(s,e);
    }
    /* A live DRM client refuses above before any resident scanout or lease
     * changes. The display owner's callback returns home through this DDX
     * and proves retrace before it releases the independent resident claim.
     * fx-recland Part 2 (review r1 nit): a quarantined or away lifetime
     * never gets here (stopped_lifetime above); its release is the
     * idle-proven stop task's (stop_home) in stopped_lifetime, so the
     * "unichrome-resident" claim never outlives the stop (review r6
     * finding 1). Here the engine is active or already inactive. */
    if(port && s->active && s->ops.resident_release) {
        int e=s->ops.resident_release(s);if(e)return e;
    }
    if(port) {
        int e=quiesce(NULL);if(e)return result(s,e);
        e=chrome_port_destroy(port);if(e)return result(s,e);
        port=NULL;
    }
    if(drm_bound && uc_via_kernel_ddx_unbind) {
        int e=uc_via_kernel_ddx_unbind(s);if(e)return result(s,e);
        drm_bound=false;
    }
    for(unsigned i=0;i<ARRAY_SIZE(bos);i++)if(bos[i].used)return result(s,-EBUSY);
    s->active=false;s->cpu_safe=true;
    int e=release_access();
    if(!e){s->touched=false;stopped=true;}
    return e?result(s,e):0;
}
static int stop(void *ctx) { return uc_ddx_stop(ctx); }
static int recover_owned(struct uc_engine *,bool);
#include "ddx_session.inc"
int uc_ddx_stop(struct uc_engine *s)
{
    if (!transition_begin()) return -EBUSY;
    /* A transient native postcondition keeps clients and BOs paused for the
     * next return. Only definitive abandon takes the lost-client protocol. */
    bool entered=s==owner && s->session_away && retained.entered && !s->quarantined;
    if (entered) {
        int refusal=retained.return_error;
        if (refusal==-EBUSY || refusal==-EAGAIN || refusal==-EINTR) {
            transition_end();return refusal;
        }
        /* The provider ABORT runs once per deferred return. A later stop
         * retry (the display could not commit a frame, so no return ran in
         * between; idle not yet proven; lost-session refusal) resumes the
         * ordinary lifetime stop instead of aborting a transaction that no
         * longer exists (-EINVAL would count as a definitive refusal). */
        if (!retained.return_aborted) {
            session_reopening=true;
            int failed=chrome_port_return_abort(port);
            session_reopening=false;
            if (failed) {transition_end();return failed;}
            retained.return_aborted=true;
            s->cpu_safe=false; /* EnterVT ran: observe current engines after STOP. */
        }
    }
    int e=stop_owned(s);
    transition_end();return e;
}

/* Ordinary stop also owns a parked or permanently failed lifetime. It may
 * destroy CPU records only after idle and every client close; no successful
 * acceleration certificate or generic fault clearing is implied. */
static int stopped_lifetime(struct uc_engine *s)
{
    extern bool uc_via_cpu_idle(struct uc_via_device *) __attribute__((weak));
    extern int uc_via_session_lost(struct uc_via_device *) __attribute__((weak));
    if (!s->cpu_safe && port) {
        bool reopening=session_reopening;
        if (s->session_away && retained.entered) session_reopening=true;
        s->recovering=true;
        s->cpu_safe=(!s->drm || (uc_via_cpu_idle && uc_via_cpu_idle(s->drm))) && chrome_port_cpu_idle(port);
        s->recovering=false;
        session_reopening=reopening;
    }
    if (!s->cpu_safe) return -EIO;
    bool away=s->session_away;
    if (away && s->drm && !s->quarantined) {
        if (!uc_via_session_lost || uc_via_session_lost(s->drm)) return -EBUSY;
        /* Original LeaveVT already stopped/hid this lifetime. There is no
         * register authority to run the ordinary cursor-hide callback. */
        s->quarantined=true;s->active=false;s->verified_write=false;
        s->reason="openchrome_session_abandoned";
    }
    s->recovering=s->retiring=true;session_reopening=true;
    int e=away ? session_teardown_storage(s) : 0;
    if (e) {
        /* Do not let the outer owner destroy a heap whose current
         * authority has not yet been adopted. Retry this CPU-only step. */
        s->recovering=s->retiring=false;session_reopening=false;
        if (e==-EBUSY || e==-EAGAIN || e==-EINTR) return -EAGAIN;
        /* fx-chromerec Part 7 (review r4 finding 4): a permanent storage
         * error (-ESTALE, -EACCES, a registry conflict) is not relabelled
         * transient and adopts no heap. fx-chromerec Part 8 (review r5
         * finding 1, superseding Part 7's cpu_safe=false): the error is
         * CPU-only metadata (session_teardown_storage touches no engine), so
         * the idle certificate proven above stays, as in the dri1_retire
         * branch below. fbdev_session_abandon then contains this lifetime
         * and the desktop draws on the CPU, unaccelerated; nothing is
         * destroyed, and a later stop of the contained ops (retiring again,
         * so lease/io_valid admit it) finishes the teardown once the
         * registry error clears. */
        return -EIO;
    }
    if (!e && drm_bound && platform.services.dri1_retire) e=platform.services.dri1_retire(platform.services.drm_ctx);
    if (e) {
        s->recovering=s->retiring=false;session_reopening=false;
        /* Idle containment can be detached from CPU presentation while
         * dying clients finish CPU-only close. Keep the actual lifetime. */
        return s->quarantined || away ? -EIO : e;
    }
    /* fx-recland: fx-chromefin part 14 (review r6 finding 1) on this one
     * stop of a quarantined lifetime. A live DRM client refused above; the
     * idle-proven stop task returns scanout home, proves retrace and
     * releases the independent resident claim (stop_home), so the
     * "unichrome-resident" claim never outlives the stop. An away lifetime
     * has no register authority: its parked scanout is the firmware's. */
    if (!away && port && stop_home(s) && s->ops.resident_release) {
        e=s->ops.resident_release(s);
        if (e) { s->recovering=s->retiring=false;session_reopening=false;return e; }
    }
    if (away) e=session_teardown_access(s);
    if (!e && port) e=chrome_port_destroy(port);
    if (!e) port=NULL;
    if (!e && drm_bound && uc_via_kernel_ddx_unbind) {
        e=uc_via_kernel_ddx_unbind(s);
        if (!e) drm_bound=false;
    }
    if (!e) {
        for(unsigned i=0;i<ARRAY_SIZE(bos);i++) if(bos[i].used) {e=-EBUSY;break;}
    }
    if (!e) e=release_access();
    if (!e) {
        s->session_away=false;s->active=false;s->touched=false;stopped=true;
        session_discard();
    }
    /* fx-chromerec Part 10 (review r7 finding 4): a failed teardown of an
     * away lifetime keeps no legacy lease (session_teardown_release). */
    if (e && away) (void)session_teardown_release();
    s->recovering=s->retiring=false;session_reopening=false;
    return e;
}

static int recover_owned(struct uc_engine *s,bool returning)
{
    if (s!=owner || !port || !lease(s,s->generation)) return -ESTALE;
    if ((s->session_away && !(returning && session_reopening)) || s->recovering) return -EBUSY;
    /* Contention precedes common recovery admission: a busy client lock
     * cannot turn a healthy owner into a failed recovery. */
    int depth=chrome_port_lock_depth(port);
    if (depth<0) return depth;
    /* fx-recland: the recovery scope opens before the server's DRI lock.
     * On the integration a quarantined engine's DRI authority
     * (via_platform.c ddx_generation, fx-chromefin part 14) admits only
     * this scope or the presenter's idle-proven stop, and DRILock is the
     * scope's first authority check (xddx_dri1_recover_lock). */
    s->recovering=true;
    int e=chrome_port_recover_lock(port);
    if (e) { s->recovering=false;return e; }
    e=s->render_recover ? s->render_recover(s,0) : 0;
    /* fx-chromerec Part 7 (review r4 finding 5): only the reference the
     * recovery lock added is rolled back; a retained return keeps LeaveVT's
     * exclusion (xddx_recover's rule for dri1_vt_retained). */
    if (e) { (void)chrome_port_recover_rollback(port,depth);s->recovering=false;return e; }
    e=chrome_port_recover(port,returning);
    if (!e && s->render_recover) e=s->render_recover(s,3);
    if (e) {
        if (s->render_recover) (void)s->render_recover(s,2);
        /* Closed admission and original ring STOP are necessary but not a
         * 2D idle proof. Observe both before permitting CPU presentation. */
        extern bool uc_via_cpu_idle(struct uc_via_device *) __attribute__((weak));
        s->cpu_safe=uc_via_cpu_idle && uc_via_cpu_idle(s->drm) && chrome_port_cpu_idle(port);
        uc_engine_quarantine(s,"openchrome_recovery_failed");
    } else {
        s->quarantined=false;s->active=true;s->cpu_safe=true;s->verified_write=true;
        s->reason="openchrome_recovered";
        s->resident_first=s->recovery_resident_first;s->resident_end=s->recovery_resident_end;
        if (retained.data && !s->session_away) session_discard();
    }
    s->recovering=false;
    klog("[display] driver=unichrome recovery=%s generation=%u error=%d reason=%s",
        e ? "retained" : "certified",s->generation,e,chrome_port_fault(port) ? chrome_port_fault(port) : "verified");
    return e;
}
int uc_ddx_recover(struct uc_engine *s)
{
    if (!transition_begin()) return -EBUSY;
    int e=recover_owned(s,false);transition_end();return e;
}
static int recover_live(void *ctx) { return uc_ddx_recover(ctx); }
static int recover_publish(void *ctx)
{
    struct uc_engine *s=ctx;
    if (!s->recovering) return -EACCES;
    s->cpu_safe=true;
    int e=s->render_recover ? s->render_recover(s,1) : 0;
    if (!e && s->session_away) e=session_adopt_storage();
    if (!e && retained.data && retained.copied && !s->session_away) {
        session_copy(true);s->io.drain(s->io.ctx);
    }
    return e;
}
int uc_ddx_xvmc(struct uc_engine *s, struct chrome_application **session, uint32_t pid,
                struct ciuki_drm_xvmc *r, void *data, unsigned bytes, const struct chrome_application_clip *clip)
{
    if (s!=owner || !port || !s->active || s->quarantined || !lease(s,s->generation)) return -EACCES;
    return chrome_port_application(port,session,pid,r,data,bytes,clip);
}
static int xvmc_close_owned(struct uc_engine *s, struct chrome_application *session, uint32_t pid)
{
    if (!session) return 0;
    /* fx-recland: fx-chromerec Part 4's CPU-only retirement (clients
     * destroyable after a failure) covers a failed lifetime: a server whose
     * fault stays latched after a failed recovery, or an away lifetime that
     * could not return. A present engine quarantined with a healthy server
     * keeps fx-chromefin part 12's rule below: only the presenter's
     * idle-proven stop task retires its clients (an idle proof alone never
     * admits another task, review r6). */
    if (s==owner && port && s->quarantined && s->cpu_safe && !s->recovering &&
        (s->session_away || chrome_port_fault(port))) {
        extern bool uc_via_cpu_idle(struct uc_via_device *) __attribute__((weak));
        if (!uc_via_cpu_idle || !uc_via_cpu_idle(s->drm)) return -EBUSY;
        s->recovering=s->retiring=true;session_reopening=true;
        int e=s->session_away ? session_teardown_access(s) : 0;
        if (!e) e=chrome_port_application_retire(port,session,pid);
        /* fx-chromerec Part 10: the away lifetime keeps no legacy lease
         * after the CPU-only retirement either (session_teardown_release). */
        if (s->session_away) { int r=session_teardown_release(); if (!e) e=r; }
        s->recovering=s->retiring=false;session_reopening=false;
        return e;
    }
    /* fx-chromefin part 12 (review r4): the presenter's stop sync proved
     * this engine idle before retiring clients. Quarantine still refuses
     * every other task and new work. */
    bool stop=fbdev_stop_task && fbdev_stop_task() && s && s->cpu_safe;
    if (s!=owner || !port || (!stop && (!s->active || s->quarantined)) || !lease(s,s->generation)) return -EACCES;
    return chrome_port_application_close(port,session,pid);
}
int uc_ddx_xvmc_close(struct uc_engine *s, struct chrome_application *session, uint32_t pid)
{
    if (!session) return 0;
    if (!transition_begin()) return -EBUSY;
    int e=xvmc_close_owned(s,session,pid);transition_end();return e;
}
int uc_ddx_start(struct uc_engine *s,const struct pci_func *p,const struct fb_device *fb,
                 const struct uc_io *io,volatile uint8_t *mmio,uint32_t bytes)
{
    if(!s || port || s->active || s->quarantined)return -EBUSY;
    for(unsigned i=0;i<RESOURCES;i++)if(access[i].handle>=0 || access[i].mapped)return -EBUSY;
    for(unsigned i=0;i<ARRAY_SIZE(bos);i++)if(bos[i].used)return -EBUSY;
    /* A rejected preflight has not touched hardware. Preserve that proof
     * for the kernel adapter's ordinary pre-I/O rollback. */
    s->cpu_safe=true;s->reason="openchrome_preflight";
    if(!p || !fb || !io || !mmio || !io->read || !io->write || !io->indexed ||
       !io->indexed_write || !io->now || !io->drain || !io->valid ||
       !fb->present || !fb->mapped || (fb->bpp!=16 && fb->bpp!=32) ||
       !fb->width || !fb->height || !fb->pitch || fb->pitch%(fb->bpp/8) ||
       (uint64_t)fb->width*(fb->bpp/8)>fb->pitch ||
       (uint64_t)fb->pitch*fb->height!=fb->size || !bytes ||
       bytes<fb->size || bytes>bootinfo_get()->display.vram_bytes ||
       bytes>pci_bar_bytes(p,0) || !xddx_extent(fb->phys,bytes))return -EINVAL;
    if (session_epoch==UINT32_MAX) return -EOVERFLOW;
    owner=s;gpu=p;regs=mmio;vram=bytes;stopped=false;transport_failed=false;
    *s=(struct uc_engine){.fb=fb,.io=*io,.generation=fb->generation,.cpu_safe=true,.reason="openchrome_start"};
    s->ops=(struct accel_ops){.ctx=s,.sync=sync,.fill_rect=fill,.copy_rect=copy,
        .cursor_set=cursor_set,.cursor_move=cursor_move,.cursor_show=cursor_show,
        .dpms=dpms,.cpu_ready=cpu_ready,.capabilities=capabilities,.set_pause=set_pause,.stop=stop,
        .flip=flip,.wait_vblank=wait_vblank,.panic_home=home,.session=display_session,
        .session_aperture=session_aperture,.recover_live=recover_live};
    s->lease_epoch=++session_epoch;
    s->early_cle266=p->device==0x3122 && p->revision<0x10;
    platform=(struct chrome_platform){.generation=s->generation,.lease_valid=lease,.recover_publish=recover_publish,
        .services={.ctx=s,.map=map,.unmap=unmap,.physical_read=physical_read,.physical_write=physical_write,
            .reg_read=read_reg,.reg_write=write_reg,.port_in=in_port,.port_out=out_port,
            .port_read=port_read,.port_write=port_write,.alloc=allocate,.free=deallocate,
            .now_us=now,.delay_us=delay_us,.checked_delay_us=delay,.pci_at=pci_at,.pci_read=pci_read,
            .gpu_quiesce=quiesce,.vram_claim=bo_claim,.vram_release=bo_release,
            .dma_alloc=dma_allocate,.dma_free=dma_deallocate,.vt_snapshot=session_snapshot}};
    int e=acquire(MONO,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    if(!e)e=acquire(COLOUR,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if(!e && uc_via_kernel_bind && uc_via_kernel_ddx_bind) {
        uc_via_kernel_bind(s,p,mmio,bytes);
        drm_bound=true;s->touched=true;s->cpu_safe=false;
        e=uc_via_kernel_ddx_bind(s,&platform.services);
    }
    struct xddx_pci pci={.vendor=p->vendor,.device=p->device,.revision=p->revision,.primary=true,
        .bus=p->bus,.dev=p->dev,.func=p->fn,.bar0=fb->phys,
        .bar={fb->phys,p->bar[1]&~15u},.bar_bytes={bytes,pci_bar_bytes(p,1)}};
    if(!e)e=chrome_port_open(&pci,&platform,NULL,0,&port);
    struct xddx_layout l={fb->bpp,fb->bpp==32?24:fb->green_size==5?15:16,fb->pitch/(fb->bpp/8)};
    struct xddx_mode m={fb->width,fb->height,0};
    if(!e){s->touched=true;s->cpu_safe=false;e=chrome_port_enter(port,&l,&m);}
    struct chrome_info info;
    if(!e)e=chrome_port_info(port,&info);
    if(!e && (!info.accel || info.width!=fb->width || info.height!=fb->height ||
              info.bpp!=fb->bpp || info.depth!=l.depth || info.pitch!=fb->pitch || info.offset))e=-EIO;
    if(!e)s->resident_max_rows=info.resident_rows;
    if(!e && s->drm_quiesce)e=s->drm_quiesce(s);
    if(!e)e=chrome_port_sync(port);
    if(e) {
        /* Actual source-boundary abort requires the same stop proof and
         * original firmware snapshot. Retain the port if it refuses. */
        int stop=uc_ddx_stop(s);
        if(stop)return result(s,stop);
        s->reason="openchrome_start_refused";return e;
    }
    s->active=true;s->cpu_safe=true;s->reason="openchrome_ready";return 0;
}
void uc_ddx_module_release(void)
{
    if(port || !stopped)return;
    for(unsigned i=0;i<RESOURCES;i++)if(access[i].handle>=0 || access[i].mapped)return;
    for(unsigned i=0;i<RESOURCES;i++)if(access[i].window) {
        vmm_release_mmio(access[i].window,access[i].bytes);access[i].window=NULL;
    }
    if(fb_window)vmm_release_mmio(fb_window,fb_capacity);
    fb_window=NULL;fb_capacity=0;owner=NULL;gpu=NULL;regs=NULL;
}
