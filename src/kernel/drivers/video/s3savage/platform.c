/* Resource-backed X.Org Savage display provider. All chip register programs
 * live in the pristine DDX compilation view. SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mtrr.h>
#include <ciuki/indexed_palette.h>
#include <ciuki/display.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include "platform.h"
#include "savage2d.h"
#include "../xddx/include/bios.h"
#include "../xddx/include/resources.h"
#include "../xddx/include/vgahw.h"
#include "permanent.h"
#include "panel_fit.h"
#include <ciuki/vga_ports.h>
#include <ciuki/system_settings.h>
#include <ciuki/panel.h>
enum {MONO,COLOR,APERTURE,REGISTERS,CURSOR,COB,EXTRA,RESOURCE_COUNT};
static struct xddx_resource resources[RESOURCE_COUNT]={
    {.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1},{.handle=-1}};
static const struct pci_func *gpu;
static struct fb_device desktop,lease_fb;
static struct savage_ddx *ddx;
/* The DDX context (the X server's driverPrivate, SavageGetRec) and the
 * retained VGA snapshot (vgaHWGetHWRec/vgaHWSaveFonts) live in permanent
 * storage taken once at driver start, not in the kernel image. */
struct platform_store {
    _Alignas(8) uint8_t ddx[32768];
    struct xddx_vgahw vga;
};
static struct platform_store *store;
/* fx-biosfast: the broker meters every borrowed call into bios_cost
 * (biosvm_xddx_call), read by the step=bios-call/bios-exits records. */
static struct xddx_bios_cost bios_cost;
static struct xddx_bios_lease bios_lease={.cost=&bios_cost};
static struct fb_device scanout;
static void *linear_window;
static unsigned linear_capacity;
static unsigned linear_bytes; /* mapped extent, independent of reservation capacity */
static volatile uint8_t *linear_mapping;
static unsigned bpp;
static bool published,away,power_saved,abandoned;
static bool transaction_lease;
static bool begin_blank_pending;
/* fx-modeset round 2 (F1): display.c opened a native return whose next
 * provider call is savage_display_end (savage_display_return_open). */
static bool return_window;
/* owner.c (the same module), weak for the fixtures that link this file
 * without the owner: the end's LeaveVT result for a handover's engine. */
extern void savage2d_lease_end(int) __attribute__((weak));
static unsigned strikes;
static int transaction_error;
/* fx-ddraw8b: an 8-bpp Win32 present lease (Worms Armageddon, every
 * palettised DirectDraw primary) is qualified on its own. Any failure of
 * such a transaction (begin, DAC verification, a DAC load during the lease,
 * a failed return) disables only this path for the session: the display
 * service then sets 8-bpp leases with the video BIOS (VBE 4F02h/4F09h, the
 * fx-ddraw8 path). The session strikes above, which also disable the
 * 16/32-bpp leases of Quake III and Half-Life, are never charged by it. */
#define LEASE8_STRIKES 1u
static unsigned strikes8;
static bool lease8;
static uint8_t lease8_bits; /* DAC precision verified at begin (6 or 8) */
/* fx-wormsflick round 2: failed lease retrace waits recorded in this 8-bpp
 * lease (the first few only; the display service counts them all). */
static unsigned lease8_vblank_failures;
static uint16_t ids[257];
static uint16_t transaction_mode;
/* fx-q3lease: one durable record per failing step of a mode transaction, so a
 * hardware log names the step (the display service folds every failure into
 * one -EIO mode_path record). */
static int step(const char *name,int e)
{
    if(e)klog("[savage-ddx] step=%s mode=%u error=%d state=%d",name,transaction_mode,e,
        ddx?(int)savage_ddx_state(ddx):-1);
    return e;
}
/* A real device fault (upstream state FAULT) counts towards the session
 * strikes; a clean refusal (mode outside the catalogue, missing resource,
 * BIOS answer) never disables the provider (fx-q3lease item 4). */
/* fx-q3lease item 6: the VT transitions of a lease (a DOS full screen or an
 * app mode on a DDX-owned desktop) are always recorded, success included. */
static uint32_t transaction_waited_us,transaction_points;
/* fx-biosfast: the wall time of those waits (delay_us: their safe points
 * included) and of the safe points of the register polls (poll_us: the
 * hw_poll_point calls of platform_checkpoint, the other tasks' time when
 * one yields). T23 boot 162: leave_vt ms=126-158 with waited_us=40100;
 * these two say how much of the rest was given to other tasks. */
static uint64_t transaction_delay_cycles,transaction_poll_cycles;
static uint32_t cycles_us(uint64_t cycles)
{
    uint64_t per_ms=ktime_tsc_per_ms(),us=per_ms?cycles/per_ms*1000u+cycles%per_ms*1000u/per_ms:0;
    return us>UINT32_MAX?UINT32_MAX:(uint32_t)us;
}
/* fx-q3audio: waited_us is the upstream usleep() time of this VT step (busy
 * udelay steps), points the kernel safe points offered during it. */
/* fx-modeset: ms, the step's own wall time (T23 boot 143's 117 ms end had
 * only waited_us=40100 inside it). */
static int vt_step_measured(const char *name,int (*run)(struct savage_ddx *),struct savage_ddx *d)
{
    transaction_waited_us=transaction_points=0;transaction_delay_cycles=transaction_poll_cycles=0;
    uint64_t start=ktime_ticks();
    int e=run(d);
    klog("[savage-ddx] step=%s mode=%u error=%d state=%d waited_us=%u points=%u ms=%llu delay_us=%u poll_us=%u",name,
        transaction_mode,e,ddx?(int)savage_ddx_state(ddx):-1,transaction_waited_us,transaction_points,
        (unsigned long long)(ktime_ticks()-start),cycles_us(transaction_delay_cycles),cycles_us(transaction_poll_cycles));
    return e;
}
static void lease8_strike(const char *where,int e)
{
    if(strikes8>=LEASE8_STRIKES)return;
    if(++strikes8==LEASE8_STRIKES)
        klog("[savage-ddx] step=lease8-disabled where=%s mode=%u error=%d path=firmware-vbe",where,transaction_mode,e);
}
static void strike(void)
{
    if(lease8){lease8_strike("begin",transaction_error);return;}
    if(ddx && savage_ddx_state(ddx)==SAVAGE_DDX_FAULT)strikes++;
}
static bool platform_idle(int handle,gen_t generation)
{ (void)handle;(void)generation;return true; /* synchronous CPU owner, command producer stopped */ }
static bool platform_borrowed(void)
{
    const struct resource *r=lease_fb.handle>=0?registry_get(lease_fb.handle):NULL;
    return r && r->generation==lease_fb.generation && r->state==RS_QUIESCING &&
        r->type==RES_MMIO && r->start==desktop.phys && r->end-r->start>=lease_fb.size;
}
static int platform_release(void)
{
    if (linear_mapping) {vmm_revoke_mmio((void *)linear_mapping,linear_capacity);linear_mapping=NULL;linear_bytes=0;}
    int e=0;
    for(unsigned i=0;i<RESOURCE_COUNT;i++) {int r=xddx_release(&resources[i],platform_idle);if (r && !e) e=r;}
    return e;
}
static struct hw_poll_budget platform_poll_budget;
static int platform_checkpoint(void)
{
    uint64_t at=ktime_cycles();
    hw_poll_point(&platform_poll_budget);
    transaction_poll_cycles+=ktime_cycles()-at;
    if (deadline_passed(bios_lease.deadline_ms)) return -ETIMEDOUT;
    for (unsigned i=0;i<4;i++) if (!xddx_resource_valid(&resources[i])) return -EIO;
    return 0;
}
static uint8_t platform_vin(void *arg,uint16_t port)
{ (void)arg;return platform_checkpoint()?255:inb(port); }
static void platform_vout(void *arg,uint16_t port,uint8_t value)
{ (void)arg;if (!platform_checkpoint()) outb(port,value); }
static uint8_t platform_vread(void *arg,unsigned at)
{ (void)arg;return !platform_checkpoint() && at<0x20000?resources[APERTURE].mapped[at]:255; }
static void platform_vwrite(void *arg,unsigned at,uint8_t value)
{ (void)arg;if (!platform_checkpoint() && at<0x20000) resources[APERTURE].mapped[at]=value; }
static int platform_map(void *arg,uint64_t physical,uint32_t bytes,bool fb,void **out)
{
    (void)arg;int e=platform_checkpoint();if(e)return e;
    if (!fb) {
        if (physical!=resources[REGISTERS].physical || bytes!=SAVAGE_MMIO_BYTES) return -EINVAL;
        *out=(void *)resources[REGISTERS].mapped;
    } else {
        /* Upstream's full framebuffer/tile mappings are opaque identities.
         * Every actual CPU access uses the checked platform_fb_write/lfb service. */
        if (!bytes || physical>UINT32_MAX || physical+bytes>UINT32_MAX) return -EINVAL;
        *out=(void *)(uintptr_t)physical;
    }
    return 0;
}
static int platform_unmap(void *arg,void *address,uint32_t bytes)
{ (void)arg;(void)address;(void)bytes;return 0; /* owning transaction revokes aliases after restore */ }
static int platform_read(void *arg,uint32_t at,unsigned width,uint32_t *value)
{
    (void)arg;int e=platform_checkpoint();if(e)return e;
    if ((width!=1 && width!=2 && width!=4) || at>SAVAGE_MMIO_BYTES-width || at%width) return -EINVAL;
    if (at>=0x83b0 && at+width<=0x83e0) {
        uint16_t port=(uint16_t)(at-0x8000);
        if (!ciuki_vga_port_span(port,width)) return -EINVAL;
        *value=width==1?inb(port):width==2?cpu_inw(port):inl(port);
    } else {
        volatile uint8_t *p=resources[REGISTERS].mapped+at;
        *value=width==1?*p:width==2?*(volatile uint16_t *)p:*(volatile uint32_t *)p;
    }
    return 0;
}
static int platform_write(void *arg,uint32_t at,unsigned width,uint32_t value)
{
    (void)arg;int e=platform_checkpoint();if(e)return e;
    if ((width!=1 && width!=2 && width!=4) || at>SAVAGE_MMIO_BYTES-width || at%width) return -EINVAL;
    if (at>=0x83b0 && at+width<=0x83e0) {
        uint16_t port=(uint16_t)(at-0x8000);
        if (!ciuki_vga_port_span(port,width)) return -EINVAL;
        if(width==1)outb(port,(uint8_t)value);else if(width==2)cpu_outw(port,(uint16_t)value);else outl(port,value);
    } else {
        volatile uint8_t *p=resources[REGISTERS].mapped+at;
        if(width==1)*p=(uint8_t)value;else if(width==2)*(volatile uint16_t *)p=(uint16_t)value;else *(volatile uint32_t *)p=value;
    }
    return 0;
}
/* fx-q3front: upstream usleep() has no upper bound (SavageGEReset and
 * ResetBCI2K wait 10 ms per step, xorg-server usleep sleeps that long). The
 * kernel's udelay() busy-waits at most 1000 us (50 us with interrupts
 * disabled) and answers -EINVAL above that, which the first-error latch
 * turned into a failed LeaveVT (trial log: step=leave_vt mode=274
 * error=-22 after the 3D engine ran, CR66 bit 0 set -> SavageGEReset).
 * Wait the whole interval in udelay-sized steps, with the transaction
 * deadline checked between steps, as owner.c hw_delay does.
 * fx-q3audio: upstream usleep() also gives the CPU away; a kernel safe point
 * follows every step (ciuki/hw_delay.h, f0-42 R1). Without it a LeaveVT after
 * Quake III held the desktop task in the kernel for 161-174 ms and the audio
 * refill missed its 160 ms lead (one transport underrun per lease return).
 * waited_us/points of the transaction go into the leave_vt/enter_vt record. */
static int platform_delay(void *arg,unsigned us)
{
    (void)arg;
    transaction_waited_us+=us;transaction_points+=(us+HW_DELAY_STEP_US-1u)/HW_DELAY_STEP_US;
    /* fx-biosfast: the whole wait goes to delay_us, its checkpoints too. */
    uint64_t at=ktime_cycles(),polls=transaction_poll_cycles;
    int e=hw_delay_us(us,HW_DELAY_STEP_US,platform_checkpoint);
    transaction_poll_cycles=polls;transaction_delay_cycles+=ktime_cycles()-at;
    return e;
}
static int platform_blank(const char *,const struct fb_device *);
static int platform_vinit(void *arg,const struct xddx_crtc_mode *m,struct xddx_vga *r)
{
    (void)arg;int e=platform_checkpoint();
    /* SavageSave has captured the desktop (including VGA planes) before
     * SavageModeInit calls vgaHWInit. Clear here, before SavageWriteMode,
     * so the ScreenInit snapshot itself never captures our cleared VRAM. */
    if(!e && begin_blank_pending){begin_blank_pending=false;e=step("blank",platform_blank("begin",NULL));}
    if(!e)xddx_vga_mode(m,bpp,(unsigned)m->HDisplay*(bpp/8),r);
    return e;
}
static int platform_vsave(void *arg,struct xddx_vga *r,unsigned flags)
{ (void)arg;int e=platform_checkpoint();if(!e)e=xddx_vga_save(&store->vga,r,flags);return e?e:platform_checkpoint(); }
static int platform_vrestore(void *arg,const struct xddx_vga *r,unsigned flags)
{ (void)arg;int e=platform_checkpoint();if(!e)e=xddx_vga_restore(&store->vga,r,flags);return e?e:platform_checkpoint(); }
static int platform_protect(void *arg,bool on)
{ (void)arg;int e=platform_checkpoint();if(!e)e=xddx_vga_protect(&store->vga,on);return e?e:platform_checkpoint(); }
/* fx-hlshell: the video BIOS calls of the open transaction and their time,
 * for the [savage-ddx] step=cost record (the trial's per-step timings). */
static unsigned transaction_bios_calls;
static uint64_t transaction_bios_ms;
/* fx-biosfast: the mode-class calls (4F02h, the S3 4F14h extensions
 * SavageSetVESAMode issues, AH=00h) are recorded one by one: their split
 * (the T23's three calls per lease mode set were 854-913 ms together, boot
 * 162), the broker's meter (bios_cost) and the screen state around each,
 * the screen-off bit (SR01 bit 5, vgaHWBlankScreen) and the flat-panel
 * enable (SR31 bit 4, ciuki/panel.h), read only, to name the call that
 * leaves the panel dark or the screen off. 4F00h/4F01h/4F09h stay counted
 * in step=cost only. */
struct bios_screen { uint8_t sr01,sr31; uint32_t sr54,sr58; };
static void bios_screen_read(struct bios_screen *b)
{
    const struct ciuki_panel_io io={NULL,platform_vin,platform_vout};
    struct ciuki_panel_power p={0};(void)ciuki_panel_savage_power(&io,CIUKI_PANEL_POWER_READ,&p);
    uint8_t index=platform_vin(NULL,0x3c4);
    platform_vout(NULL,0x3c4,0x01);b->sr01=platform_vin(NULL,0x3c5);
    platform_vout(NULL,0x3c4,0x08);uint8_t lock=platform_vin(NULL,0x3c5);
    if(lock!=6)platform_vout(NULL,0x3c5,6);
    b->sr54=b->sr58=0;
    for(unsigned i=0;i<8;i++){
        platform_vout(NULL,0x3c4,(uint8_t)(0x54+i));
        uint32_t *word=i<4?&b->sr54:&b->sr58;*word=(*word<<8)|platform_vin(NULL,0x3c5);
    }
    if(lock!=6){platform_vout(NULL,0x3c4,0x08);platform_vout(NULL,0x3c5,lock);}
    platform_vout(NULL,0x3c4,index);
    b->sr31=p.sr31;
}
static bool bios_mode_call(const struct xddx_int10 *r)
{ uint16_t ax=(uint16_t)r->ax;return r->num==0x10 && (ax==0x4f02 || ax==0x4f14 || ax<0x100); }
static void bios_call_record(const struct xddx_int10 *in,const struct xddx_int10 *out,int e,uint64_t ms,
    const struct bios_screen *before,const struct bios_screen *after)
{
    const struct xddx_bios_cost *c=&bios_cost;
    klog("[savage-ddx] step=bios-call mode=%u fn=%04x bx=%04x cx=%04x dx=%04x si=%04x di=%04x es=%04x ax=%04x error=%d ms=%llu",
        transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,(unsigned)(uint16_t)in->cx,
        (unsigned)(uint16_t)in->dx,(unsigned)(uint16_t)in->si,(unsigned)(uint16_t)in->di,(unsigned)(uint16_t)in->es,
        (unsigned)(uint16_t)out->ax,e,(unsigned long long)ms);
    /* Each line fits the kernel's ordinary 256-byte log buffer. */
    klog("[savage-ddx] step=bios-time mode=%u fn=%04x bx=%04x wall_us=%u queue_us=%u run_us=%u guest_us=%u monitor_us=%u off_us=%u native=%u",
        transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,
        c->wall_us,c->queue_us,c->run_us,c->guest_us,c->monitor_us,c->off_us,(unsigned)c->native);
    klog("[savage-ddx] step=bios-screen mode=%u fn=%04x bx=%04x sr01=%02x->%02x sr31=%02x->%02x sr54=%08x->%08x sr58=%08x->%08x",
        transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,
        before->sr01,after->sr01,before->sr31,after->sr31,before->sr54,after->sr54,before->sr58,after->sr58);
    klog("[savage-ddx] step=bios-exits mode=%u fn=%04x bx=%04x exits=%u irqs=%u io_traps=%u vga_traps=%u timer_io=%u",
        transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,c->exits,c->irqs,c->io_traps,c->vga_traps,
        c->timer_io);
    klog("[savage-ddx] step=bios-waits mode=%u fn=%04x bx=%04x ints=%u hlt=%u resched=%u",
        transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,c->ints,c->hlts,c->resched);
    for(unsigned i=0;i<c->int_count && i<XDDX_BIOS_COST_INTS;i++)
        klog("[savage-ddx] step=bios-int mode=%u fn=%04x bx=%04x vector=%02x ax=%04x cx=%04x dx=%04x",
            transaction_mode,(unsigned)(uint16_t)in->ax,(unsigned)(uint16_t)in->bx,
            (unsigned)c->int_vector[i],(unsigned)c->int_ax[i],(unsigned)c->int_cx[i],(unsigned)c->int_dx[i]);
}
static int platform_firmware(void *arg,struct xddx_int10 *r,void *data,unsigned bytes)
{
    (void)arg;int e=platform_checkpoint();if(e)return e;
    struct xddx_services service;biosvm_xddx_services(&bios_lease,&service);
    bool recorded=bios_mode_call(r);
    struct xddx_int10 in=*r;struct bios_screen before={0},after={0};
    if(recorded)bios_screen_read(&before);
    bios_cost=(struct xddx_bios_cost){0};
    uint64_t start=ktime_ticks();
    e=service.int10_data(service.ctx,r,data,bytes);
    uint64_t took=ktime_ticks()-start;
    transaction_bios_calls++;transaction_bios_ms+=took;
    if(recorded){bios_screen_read(&after);bios_call_record(&in,r,e,took,&before,&after);}
    return e;
}
static int platform_int10(void *arg,struct xddx_int10 *r)
{ return platform_firmware(arg,r,NULL,0); }
static int platform_fb_write(void *arg,uint32_t at,const void *data,uint32_t bytes)
{
    (void)arg;const struct xddx_resource *c=&resources[CURSOR];
    int e=platform_checkpoint();if(e)return e;
    unsigned offset=c->physical-desktop.phys;
    if (!xddx_resource_valid(c) || !c->mapped || at<offset || at-offset>c->bytes || bytes>c->bytes-(at-offset)) return -EINVAL;
    const uint8_t *p=data;for(unsigned i=0;i<bytes;i++)c->mapped[at-offset+i]=p[i];
    framebuffer_write_drain();return 0;
}
/* fx-gpuhist round 27: the DDX's depth of a scanout (15 for the X1R5G5B5 layout of a 16-bpp mode, platform_tuple). */
static unsigned savage_ddx_depth(const struct fb_device *f)
{ return f->bpp==16 && f->green_size==5 && f->red_pos==10 ? 15u : f->bpp; }
static int platform_tuple(uint16_t id,struct fb_device *f,struct xddx_crtc_mode *m)
{
    const struct dos_video_mode *d=dos_video_mode(id);
    if (d) *f=(struct fb_device){.mode_id=id,.width=d->width,.height=d->height,.bpp=d->bpp};
    else {
        bool found=false;
        for(unsigned i=0;i<bootinfo_get()->display.mode_count && i<CBI_DISPLAY_MAX;i++) {
            const struct ciuki_boot_display_mode *b=&bootinfo_get()->display.modes[i];
            if(b->id==id && b->linear){*f=(struct fb_device){.mode_id=id,.width=b->width,.height=b->height,.bpp=(uint8_t)b->bpp};found=true;break;}
        }
        if(!found)return -EOPNOTSUPP;
    }
    /* fx-gpuhist round 27 (lead decision 5): the 32K-colour modes (RGB 5-5-5, mode tables' bpp 15) as xf86-video-savage
     * 2.3.9 offers depth 15 (savage_driver.c SavagePreInit; SiS 0.12.0 and tdfx 1.5.0 do not): 16 bits per pixel in
     * memory with the X1R5G5B5 layout, as core/display_present.c describes such a mode to fbdev, and the DDX runs at
     * depth 15 (savage_ddx_depth). */
    bool x555=f->bpp==15;
    if(x555)f->bpp=16;
    if(f->bpp!=8 && f->bpp!=16 && f->bpp!=32)return -EOPNOTSUPP;
    int e=xddx_resolve_mode(f->width,f->height,bootinfo_get()->edid,m);if(e)return e;
    f->pitch=f->width*(f->bpp/8);f->size=f->pitch*f->height;f->phys=desktop.phys;
    /* fx-ddraw8b: an 8-bpp scanout carries fbdev's index encoding (the
     * RGB332 field layout of drivers/fbdev.c indexed_layout), which fbdev
     * requires before it commits a published lease of that layout. */
    if(f->bpp==8){f->red_size=3;f->red_pos=5;f->green_size=3;f->green_pos=2;f->blue_size=2;f->blue_pos=0;}
    else if(f->bpp==16 && x555){f->red_size=5;f->red_pos=10;f->green_size=5;f->green_pos=5;f->blue_size=5;}
    else if(f->bpp==16){f->red_size=5;f->red_pos=11;f->green_size=6;f->green_pos=5;f->blue_size=5;}
    else if(f->bpp==32){f->red_size=f->green_size=f->blue_size=8;f->red_pos=16;f->green_pos=8;f->rsvd_size=8;f->rsvd_pos=24;}
    return f->size>bootinfo_get()->display.vram_bytes-PAGE_SIZE ? -ENOSPC : 0;
}
/* The mode qualification of supported() without its session test: the
 * packed tuple of id against desktop frame f; *bpp is the tuple's depth. */
static bool supported_tuple(const struct fb_device *f,uint16_t id,unsigned *bpp)
{
    /* Standard VGA text/planar modes belong to the canonical VESA/VGA
     * exclusive-client path, not a packed Savage ModeInit. */
    if(id<0x100 || !f || !f->present || strikes>=3 || bootinfo_get()->display.vram_bytes<1024*1024 ||
        bootinfo_get()->display.vram_bytes>32u*1024*1024u || f->size>bootinfo_get()->display.vram_bytes)return false;
    const struct pci_func *candidate=NULL;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++){const struct pci_func *p=pci_get(i);if(p && p->class_code==3){candidate=p;count++;}}
    if(count!=1 || !savage2d_supported(candidate) || (candidate->command&3)!=3 ||
        (candidate->bar[savage2d_framebuffer_bar(candidate)]&~15u)!=f->phys ||
        !xddx_extent(f->phys,bootinfo_get()->display.vram_bytes))return false;
    struct fb_device mode;struct xddx_crtc_mode m;struct fb_device was=desktop;desktop=*f;
    int e=platform_tuple(id,&mode,&m);desktop=was;
    if(bpp)*bpp=mode.bpp;
    return !e;
}
bool savage_display_supported(const struct fb_device *f,uint16_t id)
{ return !ddx && supported_tuple(f,id,NULL); }
/* fx-modeseam round 2 (review H3): the begun, published Win32 lease's next
 * mode (display.c switch_admitted). supported()'s qualification against the
 * desktop the session began from, plus lease_prepare's 8-bpp strike gate;
 * savage_display_set_timing then takes its existing SwitchMode path. */
bool savage_display_switch_supported(const struct fb_device *f,uint16_t id)
{
    unsigned bpp=0;
    return ddx && published && !away && supported_tuple(f,id,&bpp) && (bpp!=8 || strikes8<LEASE8_STRIKES);
}
int savage_display_reserve(void)
{
    if(!store && !(store=savage_permanent(sizeof(*store)))) {
        klog("[savage-ddx] step=storage bytes=%u error=%d",(unsigned)sizeof(*store),-ENOMEM);
        return -ENOMEM;
    }
    return 0;
}
int savage_display_prepare(const struct fb_device *f,uint16_t id)
{
    lease8=false;
    if(!savage_display_supported(f,id))return -EOPNOTSUPP;
    /* Normally reserved at driver start; without it the video BIOS serves
     * the request (a clean refusal before any transaction). */
    if(savage_display_reserve())return -EOPNOTSUPP;
    desktop=lease_fb=*f;gpu=NULL;
    for(unsigned i=0;i<pci_count();i++){const struct pci_func *p=pci_get(i);if(p && p->class_code==3)gpu=p;}
    return biosvm_video_prepare();
}
/* borrowed: a mode transaction, which owns the stopped framebuffer lease.
 * fx-ddraw8b: a DAC load during a published lease claims the VGA ports, the
 * legacy window and the MMIO registers only; it never touches the
 * framebuffer that fbdev and the presenter hold. */
static int claim_registers(bool borrowed)
{
    if(!gpu)return -EIO;
    unsigned delta=(savage2d_chip(gpu->device)==SAVAGE_3D || savage2d_chip(gpu->device)==SAVAGE_MX)?SAVAGE_EARLY_MMIO:0;
    uint32_t mmio=(gpu->bar[0]&~15u)+delta;
    if(!xddx_extent(mmio,SAVAGE_MMIO_BYTES) || (borrowed && !platform_borrowed()))return -EIO;
    const enum res_type types[]={RES_PORT,RES_PORT,RES_MMIO,RES_MMIO};
    const uint32_t starts[]={CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_FIRST,0xa0000,mmio};
    const uint32_t sizes[]={CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST,0x20000,SAVAGE_MMIO_BYTES};
    for(unsigned i=0;i<4;i++){
        int e=xddx_claim(&resources[i],types[i],starts[i],sizes[i],"savage-ddx");if(e)return e;
        if(i>=2 && (e=xddx_map(&resources[i],false)))return e;
        bios_lease.handles[i]=resources[i].handle;bios_lease.generations[i]=resources[i].generation;
    }
    bios_lease.deadline_ms=deadline_after_ms(4500);
    store->vga.bus=(struct vga_hardware_bus){.in=platform_vin,.out=platform_vout,.read=platform_vread,.write=platform_vwrite,.readable_enable=true};
    return 0;
}
static int platform_claim(void)
{ return claim_registers(true); }
/* The CPU alias of the first size bytes of video memory (the borrowed
 * framebuffer lease, and the EXTRA claim above it). */
static int platform_window(unsigned size)
{
    if(!platform_borrowed())return -EIO;
    if (size>lease_fb.size) {
        struct xddx_resource *extra=&resources[EXTRA];
        if(extra->handle>=0){
            if(!xddx_resource_valid(extra))return -EIO;
            const struct resource *r=registry_get(extra->handle);
            if(r->start!=desktop.phys+lease_fb.size)return -EIO;
            if(r->end-desktop.phys<size){
                if(linear_mapping){vmm_revoke_mmio((void *)linear_mapping,linear_capacity);linear_mapping=NULL;linear_bytes=0;}
                int e=xddx_release(extra,platform_idle);if(e)return e;
            }
        }
        if(extra->handle<0){
            int e=xddx_claim(extra,RES_MMIO,desktop.phys+lease_fb.size,size-lease_fb.size,"savage-ddx-framebuffer");if(e)return e;
        }
    }
    if(linear_mapping && linear_bytes>=size)return 0;
    if(linear_mapping){vmm_revoke_mmio((void *)linear_mapping,linear_capacity);linear_mapping=NULL;linear_bytes=0;}
    /* fx-kmod K2 (KM10.5): a larger lease gives the smaller window back before it reserves the
     * new one (the alias was revoked above), so the module's exit returns every window this load
     * reserved, not only the last; before, each growth kept the previous window for the boot. */
    if(linear_capacity<size){
        if(linear_window)vmm_release_mmio(linear_window,linear_capacity);
        linear_window=vmm_reserve_mmio(size);linear_capacity=linear_window?size:0;
    }
    linear_mapping=linear_window?vmm_replace_framebuffer(linear_window,linear_capacity,desktop.phys,size):NULL;
    linear_bytes=linear_mapping?size:0;
    return linear_mapping?0:-ENOMEM;
}
static int platform_alias(void)
{ return platform_window(PAGE_ALIGN_UP(scanout.size)); }
/* fx-biosfast (the owner's video: horizontal stripes after the white panel
 * at every lease mode change). Every mode set of a lease keeps video memory
 * (xf86-video-savage 2.3.9 SavageWriteMode: SavageSetVESAMode(mode|0x8000),
 * "Don't clear video RAM"; the panel return's and the recovery's 4F02h with
 * D15 too, VBE 3.0 Function 02h), so from the moment the BIOS or LeaveVT
 * programs the new pitch and depth until the display service's neutral
 * frame (display.c fbdev_change_clear, after the provider) the panel scans
 * the previous mode's picture at the new geometry. This blanks the memory
 * both geometries scan (the desktop's and the lease's, the larger of the
 * two) before each such mode set of a lease: what the BIOS itself does for
 * a 4F02h without D15, through this provider's own alias. The panel then
 * has neutral pixels from that moment to the new mode's first frame. A memory
 * fill, no register write; page-sized parts with a safe point and the
 * transaction's checkpoint between them (f0-42 R1), including with UC VRAM.
 * The DPMS and power transactions (not a lease)
 * set the desktop's own mode and keep its picture. */
#define BLANK_PART PAGE_SIZE
/* fx-biosfast round 2 (review P2): a frame's extent at the pitch upstream
 * programs (SavageSetGBD's lDelta, 32-byte rounded when untiled), not the
 * tightly packed width * Bpp of platform_tuple: before SetGBD has run (the
 * begin's tuple, SwitchMode's next mode, a begin that failed before its
 * alias) the packed size misses the padded rows' tail, e.g. 1400x1050x16 is
 * 2816 * 1050 = 2956800 bytes, not 2940000. */
static unsigned frame_extent(const struct fb_device *f)
{
    unsigned padded=ddx?savage_ddx_frame_bytes(ddx,f->width,f->height,f->bpp):0;
    return padded>f->size?padded:f->size;
}
static int platform_blank(const char *where,const struct fb_device *next)
{
    if(!transaction_lease)return 0;
    unsigned lease=frame_extent(&scanout);
    unsigned want=desktop.size>lease?desktop.size:lease;
    if(next){unsigned n=frame_extent(next);if(n>want)want=n;}
    unsigned size=PAGE_ALIGN_UP(want),done=0;
    uint64_t start=ktime_ticks();
    int e=platform_window(size);
    if(!e){
        while(done<size){
            e=platform_checkpoint();if(e)break;
            unsigned part=size-done<BLANK_PART?size-done:BLANK_PART;
            memset((void *)(linear_mapping+done),0,part);done+=part;
            hw_delay_point();
        }
        if(!e)e=platform_checkpoint();
        framebuffer_write_drain();
    }
    klog("[savage-ddx] step=blank mode=%u where=%s bytes=%u wanted=%u error=%d ms=%llu",transaction_mode,where,done,
        PAGE_ALIGN_UP(want),e,(unsigned long long)(ktime_ticks()-start));
    return e;
}
/* fx-q3front: the colormap the X server loads after every ScreenInit,
 * SwitchMode and EnterVT (xf86HandleColormaps with CMAP_RELOAD_ON_MODE_SWITCH
 * | CMAP_PALETTED_TRUECOLOR, savage_driver.c SavageScreenInit). In a 32 bpp
 * BIOS mode upstream SavageWriteMode enables the CLUT in the pixel path
 * (SR1B = 18h, "Enable gamma correction") and restores the DAC from
 * vgaHWInit's ModeReg, which vgaHWGetHWRec sets to all black; X then loads
 * the TrueColor ramp (xf86cmap.c CMapRefreshColors, unit gamma: entry i =
 * i). Without the ramp every 32 bpp native mode scans out black whatever
 * the framebuffer holds (trial log: frame pixels non-zero, panel black).
 * 16 bpp keeps SR1B = 10h (CLUT bypassed); 8 bpp loads the system palette. */
/* fx-ddraw8b: a colormap entry scaled to the DAC's significant bits, as
 * xf86cmap.c does for the X server's LoadPalette (the VESA driver's
 * vesa_ddx_palette uses the same rounding). */
static uint8_t dac_scale(unsigned v,unsigned from,unsigned to)
{ unsigned in=(1u<<from)-1u,out=(1u<<to)-1u;return (uint8_t)((v*out+in/2u)/in); }
/* fx-ddraw8b: read the loaded entries back through the VGA DAC read port
 * (3C7h index, three 3C9h reads per entry; IBM VGA Technical Reference,
 * "DAC State/Read Index") and compare them at the DAC's precision. On the
 * Savage the same CLUT the upstream LoadPalette selected answers. A
 * mismatch is a qualification failure of the 8-bpp lease path, never a
 * device fault. */
static int palette_verify(unsigned first,unsigned count,const uint8_t *loaded,unsigned bits)
{
    unsigned mask=(1u<<bits)-1u,bad=count;
    platform_vout(NULL,0x3c7,(uint8_t)first);
    for(unsigned i=0;i<count && bad==count;i++){
        uint8_t r=platform_vin(NULL,0x3c9),g=platform_vin(NULL,0x3c9),b=platform_vin(NULL,0x3c9);
        if((r&mask)!=loaded[i*4+2] || (g&mask)!=loaded[i*4+1] || (b&mask)!=loaded[i*4])bad=i;
    }
    int e=platform_checkpoint();
    if(!e && bad!=count){
        klog("[savage-ddx] step=palette-verify mode=%u entry=%u bits=%u error=%d",transaction_mode,first+bad,bits,-EIO);
        e=-EIO;
    }
    return e;
}
/* fx-ddraw8b: B,G,R,0 entries (8-bit components) through the upstream
 * LoadPalette at the DAC precision SR1B reports. */
static int load_indexed(unsigned first,unsigned count,const uint8_t *bgr0,unsigned bits,bool verify)
{
    uint8_t colors[1024];
    for(unsigned i=0;i<count;i++){
        for(unsigned c=0;c<3;c++)colors[i*4+c]=bits==8?bgr0[i*4+c]:dac_scale(bgr0[i*4+c],8,bits);
        colors[i*4+3]=0;
    }
    int e=savage_ddx_palette(ddx,first,count,colors);
    if(!e && verify)e=palette_verify(first,count,colors,bits);
    return e;
}
/* fx-q3front: the colormap the X server loads after every ScreenInit,
 * SwitchMode and EnterVT (xf86HandleColormaps with CMAP_RELOAD_ON_MODE_SWITCH
 * | CMAP_PALETTED_TRUECOLOR, savage_driver.c SavageScreenInit). In a 32 bpp
 * BIOS mode upstream SavageWriteMode enables the CLUT in the pixel path
 * (SR1B = 18h, "Enable gamma correction") and restores the DAC from
 * vgaHWInit's ModeReg, which vgaHWGetHWRec sets to all black; X then loads
 * the TrueColor ramp (xf86cmap.c CMapRefreshColors, unit gamma: entry i =
 * i). Without the ramp every 32 bpp native mode scans out black whatever
 * the framebuffer holds (trial log: frame pixels non-zero, panel black).
 * 16 bpp keeps SR1B = 10h (CLUT bypassed); 8 bpp loads the system palette.
 * fx-ddraw8b: the system palette (six-bit RGB332 components) is scaled to
 * the DAC precision (it was loaded unscaled, a quarter of its brightness,
 * into an 8-bit DAC). An 8-bpp present lease also accepts the six-bit DAC
 * an S3 video BIOS mode may leave (upstream with UseBIOS does not touch
 * SR1B), loads at that precision and reads the table back. */
static int platform_palette(void)
{
    if(scanout.bpp!=8 && scanout.bpp!=32)return 0;
    int bits=savage_ddx_dac_bits(ddx);
    bool indexed_lease=lease8 && scanout.bpp==8;
    if(bits!=8 && !(indexed_lease && bits==6))return bits<0?bits:-EIO;
    uint8_t colors[1024];
    int e;
    if(scanout.bpp==8){
        ciuki_indexed_palette(colors);
        for(unsigned i=0;i<1024;i++)if((i&3)!=3)colors[i]=dac_scale(colors[i],6,8);
        e=load_indexed(0,256,colors,(unsigned)bits,indexed_lease);
        if(!e && indexed_lease)lease8_bits=(uint8_t)bits;
    } else {
        for(unsigned i=0;i<256;i++){colors[i*4]=colors[i*4+1]=colors[i*4+2]=(uint8_t)i;colors[i*4+3]=0;}
        e=savage_ddx_palette(ddx,0,256,colors);
    }
    klog("[savage-ddx] step=colormap mode=%u bpp=%u kind=%s error=%d dac_bits=%d",transaction_mode,scanout.bpp,
        scanout.bpp==8?"system-palette":"truecolor-ramp",e,bits);
    return e;
}
/* fx-savagecob: xf86-video-savage 2.3.9 SavagePreInit (savage_driver.c
 * 1815-1821): "Unlock system registers" (CR38 = 48h), CR36 CONFG_REG1 and,
 * on Savage4, CR68. The lock and CRTC index are given back. */
static int platform_memory_config(enum savage_chip chip,uint8_t *cr36,uint8_t *cr68)
{
    int e=platform_checkpoint();if(e)return e;
    uint8_t index=inb(0x3d4);
    outb(0x3d4,0x38);uint8_t lock=inb(0x3d5);outb(0x3d5,0x48);
    outb(0x3d4,0x36);*cr36=inb(0x3d5);
    if(chip==SAVAGE_4){outb(0x3d4,0x68);*cr68=inb(0x3d5);}
    outb(0x3d4,0x38);outb(0x3d5,lock);outb(0x3d4,index);
    return platform_checkpoint();
}
/* fx-hlshell: the video BIOS's mode list (4F00h) and the per-depth
 * catalogue SavageGetBIOSModes built from it (one 4F01h per listed mode and
 * one or more 4F14h/0201h per match: about seventy firmware calls on the T23,
 * where every lease paid them again, inside the 0.6-0.9 s of each game-to-menu
 * mode set). Upstream X asks once, at PreInit (savage_driver.c SavagePreInit:
 * VBEGetVBEInfo, then SavageGetBIOSModes for the server's depth), and every
 * later SwitchMode/EnterVT reuses that table. Kept for the boot like X's;
 * dropped after a failed transaction and at a resume (the firmware's device
 * state may differ after the power transition). */
static struct {
    bool valid;unsigned count;uint16_t ids[257];
    /* fx-hlshell round 2 (H5): the state the list was read in. output: the
     * video BIOS's active-display bits (CR6B, the ACTIVE_DISPLAYS enum of
     * upstream SavageGetPanelInfo: CRT 01h, LCD 02h, TV 04h, CRT2 20h, DUO
     * 80h), which Fn+F7 or docking change and with them the modes and
     * refresh lists the BIOS reports (the S3 4F14h/0201h list is the active
     * device's); resumes: display_power_resumes() (every resume of the
     * display, whichever path ran it). Either differing forgets the list. */
    uint8_t output;uint32_t resumes;
    struct {unsigned depth,count;struct savage_ddx_bios_mode modes[SAVAGE_DDX_MAX_BIOS_MODES];} depth[4];
} *catalogue_cache;
static const char *catalogue_source;
static unsigned catalogue_slot(unsigned depth)
{ return depth==8?0u:depth==15?1u:depth==16?2u:depth==32?3u:4u; }
static void catalogue_forget(void)
{ if(catalogue_cache)memset(catalogue_cache,0,sizeof(*catalogue_cache)); }
static void catalogue_keep(void)
{
    unsigned depth=0,slot;
    if(!catalogue_cache || !catalogue_cache->valid || !ddx)return;
    struct savage_ddx_bios_mode modes[SAVAGE_DDX_MAX_BIOS_MODES];
    unsigned n=savage_ddx_catalogue(ddx,&depth,modes,SAVAGE_DDX_MAX_BIOS_MODES);
    if(!n || (slot=catalogue_slot(depth))>3)return;
    catalogue_cache->depth[slot].depth=depth;catalogue_cache->depth[slot].count=n;
    memcpy(catalogue_cache->depth[slot].modes,modes,n*sizeof(modes[0]));
}
/* fx-hlshell: flat-panel expansion (panel_fit.h) after each mode set of a
 * lease. Through the claimed VGA ports with the extended sequencer unlocked
 * (SR08=06h, which upstream SavageWriteMode leaves set after the BIOS mode
 * set).
 * Round 2 (H1): nothing is written back at the end. Upstream LeaveVT
 * (SavageWriteMode on psav->SavedReg, whose mode is 0, so its register
 * branch) already restores the SR54-SR5B SavageSave captured at ScreenInit,
 * before the lease's first write: the desktop's own values. Round 1 also
 * wrote back values it read after the lease's BIOS mode set (the BIOS's
 * values for the lease mode, which a BIOS that programs SR54-SR57 on every
 * 4F02h, as the T23's does, had already changed) over them. Only the
 * firmware recovery, whose BIOS 4F02h of the desktop replaces LeaveVT, gives
 * the ScreenInit snapshot back (panel_firmware_restore).
 * fx-panelfix: SR54-SR5B are not the whole panel state the BIOS programs per
 * mode; after a lease smaller than the desktop the end sets the desktop's
 * mode through the BIOS before LeaveVT (panel_native_return).
 * Round 2 (H3): expansion is for the lease transactions only; the power and
 * DPMS transactions this file opens itself on the desktop mode never write
 * it, and every transaction starts with panel_written false. */
static bool panel_written;
static uint8_t panel_seq(uint8_t index)
{ platform_vout(NULL,0x3c4,index);return platform_vin(NULL,0x3c5); }
static void panel_seq_set(uint8_t index,uint8_t value)
{ platform_vout(NULL,0x3c4,index);platform_vout(NULL,0x3c5,value); }
static void panel_regs_read(struct savage_panel_regs *r)
{ *r=(struct savage_panel_regs){panel_seq(0x54),panel_seq(0x55),panel_seq(0x56),panel_seq(0x57)}; }
static void panel_regs_write(const struct savage_panel_regs *r)
{ panel_seq_set(0x54,r->sr54);panel_seq_set(0x55,r->sr55);panel_seq_set(0x56,r->sr56);panel_seq_set(0x57,r->sr57); }
static int panel_fit_apply(void)
{
    unsigned pw=0,ph=0;
    if(!ddx || !transaction_lease || savage_ddx_panel_active(ddx,&pw,&ph))return 0;
    int e=platform_checkpoint();if(e)return e;
    uint8_t index=platform_vin(NULL,0x3c4),sr08=panel_seq(0x08);
    if(sr08!=0x06)panel_seq_set(0x08,0x06);
    struct savage_panel_regs in,out;panel_regs_read(&in);
    bool center=system_panel_center_switch();
    bool change=savage_panel_fit(pw,ph,scanout.width,scanout.height,center,&in,&out);
    if(change){panel_written=true;panel_regs_write(&out);}
    struct savage_panel_regs now;panel_regs_read(&now);
    uint8_t sr59=panel_seq(0x59),sr5b=panel_seq(0x5b);
    if(sr08!=0x06)panel_seq_set(0x08,sr08);
    platform_vout(NULL,0x3c4,index);
    /* A register that does not keep the value is recorded, never a failed
     * lease: the picture is then the firmware's centring, as before. */
    bool kept=!change || (now.sr54==out.sr54 && now.sr55==out.sr55 && now.sr56==out.sr56 && now.sr57==out.sr57);
    klog("[savage-ddx] step=panel-fit mode=%u size=%ux%u panel=%ux%u policy=%s written=%u kept=%u sr54=%02x->%02x sr55=%02x->%02x sr56=%02x->%02x sr57=%02x->%02x sr59=%02x sr5b=%02x",
        transaction_mode,scanout.width,scanout.height,pw,ph,center?"center":"expand",(unsigned)change,(unsigned)kept,
        in.sr54,now.sr54,in.sr55,now.sr55,in.sr56,now.sr56,in.sr57,now.sr57,sr59,sr5b);
    return platform_checkpoint();
}
/* After the firmware recovery's BIOS 4F02h of the desktop mode (LeaveVT did
 * not complete): the SR54-SR57 SavageSave captured at ScreenInit, as the
 * LeaveVT it replaces would have written them, when this lease wrote
 * expansion. Without a complete snapshot the BIOS's fresh values stay. */
static void panel_firmware_restore(void)
{
    uint8_t saved[4];
    bool wrote=panel_written;panel_written=false;
    if(!wrote || !ddx || savage_ddx_saved_panel(ddx,saved) || platform_checkpoint())return;
    struct savage_panel_regs r={saved[0],saved[1],saved[2],saved[3]};
    uint8_t index=platform_vin(NULL,0x3c4),sr08=panel_seq(0x08);
    if(sr08!=0x06)panel_seq_set(0x08,0x06);
    panel_regs_write(&r);
    if(sr08!=0x06)panel_seq_set(0x08,sr08);
    platform_vout(NULL,0x3c4,index);
    klog("[savage-ddx] step=panel-restore mode=%u source=screen-init sr54=%02x sr55=%02x sr56=%02x sr57=%02x",
        transaction_mode,r.sr54,r.sr55,r.sr56,r.sr57);
}
/* fx-hlshell round 2 (H5): the active-display bits, read only (the panel.h
 * reader restores the CR38/CR39/SR08 locks and both indexes). */
static uint8_t platform_vin_io(void *arg,uint16_t port){return platform_vin(arg,port);}
static uint8_t platform_output(void)
{
    const struct ciuki_panel_io io={NULL,platform_vin_io,platform_vout};
    struct ciuki_panel_power p;(void)ciuki_panel_savage_power(&io,CIUKI_PANEL_POWER_READ,&p);
    return (uint8_t)(p.cr6b&0xa7u);
}
static uint32_t platform_resumes(void){return display_power_resumes ? display_power_resumes() : 0;}
static void cost_record(const char *op,uint64_t start,int e)
{
    klog("[savage-ddx] step=cost op=%s mode=%u error=%d ms=%llu bios_calls=%u bios_ms=%llu catalogue=%s waited_us=%u",
        op,transaction_mode,e,(unsigned long long)(ktime_ticks()-start),transaction_bios_calls,
        (unsigned long long)transaction_bios_ms,catalogue_source?catalogue_source:"-",transaction_waited_us);
}
static int display_begin(uint16_t id,bool lease)
{
    transaction_mode=id;
    if(!gpu || ddx || !store)return step("begin-busy",-EBUSY);
    transaction_lease=lease;panel_written=false; /* fx-hlshell round 2 (H3) */
    uint64_t started=ktime_ticks();
    transaction_bios_calls=0;transaction_bios_ms=0;transaction_waited_us=0;catalogue_source="none";
    transaction_error=0;published=away=abandoned=return_window=false;store->vga.fonts=false;
    if(!catalogue_cache)catalogue_cache=savage_permanent(sizeof(*catalogue_cache)); /* NULL: no cache, upstream per call */
    int e=step("claim",platform_claim());if(e){(void)platform_release();return e;}
    struct xddx_crtc_mode m;e=step("tuple",platform_tuple(id,&scanout,&m));if(e)goto failed;
    unsigned count=0;
    if(catalogue_cache && catalogue_cache->valid){
        /* fx-hlshell round 2 (H5): another output or a resume since the
         * list was read: ask the firmware again. */
        uint8_t output=platform_output();uint32_t resumes=platform_resumes();
        if(output!=catalogue_cache->output || resumes!=catalogue_cache->resumes){
            klog("[savage-ddx] step=catalogue-forget mode=%u reason=%s output=%02x->%02x resumes=%u->%u",transaction_mode,
                output!=catalogue_cache->output?"output":"resume",catalogue_cache->output,output,
                (unsigned)catalogue_cache->resumes,(unsigned)resumes);
            catalogue_forget();
        }
    }
    if(catalogue_cache && catalogue_cache->valid){
        count=catalogue_cache->count;memcpy(ids,catalogue_cache->ids,sizeof(ids));
    } else {
        uint8_t info[XDDX_VBE_INFO_BYTES];
        struct xddx_regs query={.num=0x10,.ax=0x4f00};
        e=step("vbe-info",platform_firmware(NULL,&query,info,sizeof(info)));
        if(e)goto failed;
        if((uint16_t)query.ax==0x004f) for(;count<256;count++){memcpy(&ids[count],info+512+count*2,2);if(ids[count]==0xffff)break;}
        if(count==256)ids[256]=0xffff;
        /* fx-hlshell round 2 (H5): only a list the BIOS gave (004Fh and at
         * least one mode) is kept; a refusal or an empty answer is asked
         * again by the next transaction, as before the cache. */
        if(catalogue_cache){
            catalogue_forget();
            if((uint16_t)query.ax==0x004f && count){
                catalogue_cache->valid=true;catalogue_cache->count=count;memcpy(catalogue_cache->ids,ids,sizeof(ids));
                catalogue_cache->output=platform_output();catalogue_cache->resumes=platform_resumes();
            }
        }
    }
    uint32_t vram=bootinfo_get()->display.vram_bytes,cob=0;
    /* fx-savagecob: the upstream default, DisableCOB off ("3D requires the
     * COB", xf86-video-savage 2.3.9 savage.man), laid out over the memory
     * upstream PreInit probes (CR36). The owner's PIO transport credits the
     * COB as Linux savage_bci_wait_fifo_s4 does. Savage4-class parts run
     * without it only when none fits; early chips and Savage2000 require it. */
    uint8_t cr36=0,cr68=0;e=step("memory-config",platform_memory_config(savage2d_chip(gpu->device),&cr36,&cr68));if(e)goto failed;
    uint32_t installed=savage_ddx_installed_vram(gpu->device,cr36,cr68);
    struct savage_ddx_layout layout;e=step("layout",savage_ddx_cob_plan(gpu->device,vram,installed,&layout));if(e)goto failed;
    cob=layout.cob_bytes?layout.cob:0;
    klog("[savage-ddx] step=cob mode=%u offset=%08x entries=%u index=%u installed=%u firmware=%u cr36=%02x",
        transaction_mode,cob,cob && savage2d_chip(gpu->device)!=SAVAGE_2000 ? SAVAGE_COB_BYTES/4u : 0,
        cob ? layout.cob_index : 0,installed,vram,cr36);
    unsigned cursor=layout.cursor;
    if(cursor<desktop.size || scanout.size>cursor){e=step("cursor-space",-ENOSPC);goto failed;}
    e=step("cursor-claim",xddx_claim(&resources[CURSOR],RES_MMIO,desktop.phys+cursor,PAGE_SIZE,"savage-ddx-cursor"));if(e)goto failed;
    e=step("cursor-map",xddx_map(&resources[CURSOR],true));if(e)goto failed;
    if(cob && !xddx_extent(desktop.phys+cob,SAVAGE_COB_BYTES)){e=step("cob-space",-ENOSPC);goto failed;}
    if(cob){e=step("cob-claim",xddx_claim(&resources[COB],RES_MMIO,desktop.phys+cob,SAVAGE_COB_BYTES,"savage-ddx-cob"));if(e)goto failed;}
    struct savage_ddx_config c={.vendor=gpu->vendor,.device=gpu->device,.vram_bytes=layout.vram,
        .usable_fb_bytes=layout.usable,.cursor_offset=cursor,.cob_offset=cob,.cob_index=layout.cob_index,.disable_cob=!cob,
        .bci_threshold_lo=layout.threshold_lo,.bci_threshold_hi=layout.threshold_hi,.use_bios=true,.disable_tile=true,
        .bios_mode_ids=ids,.bios_mode_id_count=count,.edid=bootinfo_get()->edid};
    unsigned depth=savage_ddx_depth(&scanout),slot=catalogue_slot(depth);
    if(catalogue_cache && slot<4 && catalogue_cache->depth[slot].count && catalogue_cache->depth[slot].depth==depth){
        c.bios_modes=catalogue_cache->depth[slot].modes;c.bios_mode_count=catalogue_cache->depth[slot].count;
        c.bios_modes_depth=depth;catalogue_source="reused";
    } else if(count)catalogue_source="enumerated";
    for(unsigned i=0;i<3;i++){c.bar[i]=gpu->bar[i]&~15u;c.bar_bytes[i]=i==0?32u<<20:128u<<20;}
    struct savage_ddx_services svc={.checked_map=platform_map,.checked_unmap=platform_unmap,.read=platform_read,.write=platform_write,.checked_delay_us=platform_delay,
        .vga_init=platform_vinit,.vga_save=platform_vsave,.vga_restore=platform_vrestore,.vga_protect=platform_protect,
        .int10=platform_int10,.int10_data=platform_firmware,.fb_write=platform_fb_write};
    e=step("open",savage_ddx_open(store->ddx,sizeof(store->ddx),&c,&svc,&ddx));if(e)goto failed;
    begin_blank_pending=transaction_lease;
    bpp=scanout.bpp;e=step("screen-init",savage_ddx_screen_init(ddx,&m,savage_ddx_depth(&scanout)));
    begin_blank_pending=false;
    if(!e)catalogue_keep();
    if(!e)e=step("panel-fit",panel_fit_apply());
    if(!e)e=step("palette",platform_palette());
    if(!e)e=step("sync",savage_ddx_sync(ddx)); /* upstream completion before CPU/publication */
    if(!e){scanout.pitch=savage_ddx_pitch(ddx);scanout.size=scanout.pitch*scanout.height;e=step("alias",platform_alias());}
failed:
    transaction_error=e;if(e){strike();catalogue_forget();}
    cost_record("begin",started,e);
    return e; /* display.c invokes end even for a partial transaction */
}
int savage_display_begin(uint16_t id)
{ return display_begin(id,true); }
int savage_display_set_timing(uint16_t id,const uint8_t crtc[59])
{
    transaction_mode=id;
    bool delegated=published;
    /* A Win32 handover borrows the current stopped framebuffer. Keep the
     * original desktop/SavedReg and the existing BIOS SwitchMode path. */
    if(ddx && published && !away){
        const struct fb_device *current=fbdev_get();
        if(!current || current->phys!=desktop.phys)return -EIO;
        lease_fb=*current;
        int e=platform_claim();if(e)return e;
        for(unsigned i=CURSOR;i<=COB;i++)if(resources[i].bytes){
            e=xddx_claim(&resources[i],RES_MMIO,resources[i].physical,resources[i].bytes,"savage-ddx-switch");
            if(!e && i==CURSOR)e=xddx_map(&resources[i],true);
            if(e)return e;
        }
        published=false;
    }
    if(!ddx || published || away || !platform_borrowed())return step("set-borrowed",-EIO);
    struct xddx_crtc_mode m;struct fb_device next;int e=step("set-tuple",platform_tuple(id,&next,&m));if(e)return e;
    if(delegated){
        if(next.bpp==8 && strikes8>=LEASE8_STRIKES)return -EOPNOTSUPP;
        lease8=next.bpp==8;
    }
    if(crtc){
        unsigned ht=crtc[0]|(unsigned)crtc[1]<<8,hs=crtc[2]|(unsigned)crtc[3]<<8,he=crtc[4]|(unsigned)crtc[5]<<8;
        unsigned vt=crtc[6]|(unsigned)crtc[7]<<8,vs=crtc[8]|(unsigned)crtc[9]<<8,ve=crtc[10]|(unsigned)crtc[11]<<8;
        uint32_t clock;memcpy(&clock,crtc+13,4);
        if(clock%1000 || !ht || !vt || ht>4096 || vt>4096 || hs<next.width || he<hs || he>ht ||
            vs<next.height || ve<vs || ve>vt || (crtc[12]&~15u))return step("set-timing",-EINVAL);
        m.Clock=(int)(clock/1000);m.CrtcHTotal=m.HTotal=(int)ht;m.CrtcHSyncStart=m.HSyncStart=(int)hs;
        m.CrtcHSyncEnd=m.HSyncEnd=(int)he;m.CrtcHBlankEnd=(int)ht;
        m.CrtcVTotal=m.VTotal=(int)vt;m.CrtcVSyncStart=m.VSyncStart=(int)vs;m.CrtcVSyncEnd=m.VSyncEnd=(int)ve;m.CrtcVBlankEnd=(int)vt;
        m.Flags=((crtc[12]&1)?0x20:0)|((crtc[12]&2)?0x10:0)|((crtc[12]&4)?2:1)|((crtc[12]&8)?8:4);
    }
    bios_lease.deadline_ms=deadline_after_ms(4500);bpp=next.bpp;
    uint64_t started=ktime_ticks();transaction_bios_calls=0;transaction_bios_ms=0;transaction_waited_us=0;
    catalogue_source="kept";
    e=step("set-blank",platform_blank("set",&next));
    if(!e)e=step("switch-mode",savage_ddx_switch_mode(ddx,&m,savage_ddx_depth(&next)));
    if(!e){scanout=next;catalogue_keep();e=step("set-panel-fit",panel_fit_apply());}
    if(!e)e=step("set-palette",platform_palette());
    if(!e)e=step("set-sync",savage_ddx_sync(ddx));
    if(!e){scanout.pitch=savage_ddx_pitch(ddx);scanout.size=scanout.pitch*scanout.height;e=step("set-alias",platform_alias());}
    if(e){transaction_error=e;strike();catalogue_forget();}
    cost_record("set",started,e);return e;
}
int savage_display_set_mode(uint16_t id)
{ return savage_display_set_timing(id,NULL); }
int savage_display_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{
    if(!ddx || published || away || !r || (bytes && !data) || !xddx_guest_vbe_request(r,bytes))return -EOPNOTSUPP;
    bios_lease.deadline_ms=deadline_after_ms(2000);
    struct xddx_regs x={.num=0x10,.ax=r->eax,.bx=r->ebx,.cx=r->ecx,.dx=r->edx,.si=r->esi,.di=r->edi};
    int e=platform_firmware(NULL,&x,data,bytes);
    if(!e){r->eax=x.ax;r->ebx=x.bx;r->ecx=x.cx;r->edx=x.dx;r->esi=x.si;r->edi=x.di;}return e;
}
/* fx-q3front: a failed native return (LeaveVT) must still give the desktop
 * back. Restore the saved desktop mode with the video BIOS (VBE 4F02h, LFB,
 * memory kept: the desktop repaints) through the transaction's own pinned
 * broker lease and bound, as the display service's firmware path would.
 * Upstream SavageWriteMode leaves the CLUT in the 32 bpp pixel path
 * (SR1B bit 3, "Enable gamma correction"); if the BIOS left it there, load
 * the unit ramp so the desktop is not drawn through a black colormap. */
static int firmware_desktop(void)
{
    if(!desktop.mode_id || desktop.mode_id<0x100){klog("[savage-ddx] step=firmware-restore mode=%u error=%d",desktop.mode_id,-EINVAL);return -EINVAL;}
    for(unsigned i=0;i<4;i++)if(!xddx_resource_valid(&resources[i])){
        klog("[savage-ddx] step=firmware-restore mode=%u error=%d reason=lease",desktop.mode_id,-EIO);return -EIO;}
    bios_lease.deadline_ms=deadline_after_ms(4500);
    struct xddx_regs r={.num=0x10,.ax=0x4f02,.bx=(uint16_t)(desktop.mode_id|0xc000u)};
    int e=platform_int10(NULL,&r);
    if(!e && (uint16_t)r.ax!=0x004f)e=-EIO;
    unsigned sr1b=0;
    if(!e){
        platform_vout(NULL,0x3c4,0x1b);sr1b=platform_vin(NULL,0x3c5);
        if((sr1b&0x18)==0x18){
            platform_vout(NULL,0x3c6,0xff);platform_vout(NULL,0x3c8,0);
            for(unsigned i=0;i<256;i++)for(unsigned c=0;c<3;c++)platform_vout(NULL,0x3c9,(uint8_t)i);
        }
        e=platform_checkpoint();
    }
    klog("[savage-ddx] step=firmware-restore mode=%u ax=%04x sr1b=%02x error=%d",desktop.mode_id,(unsigned)(uint16_t)r.ax,sr1b,e);
    return e;
}
/* fx-panelfix (T23 boot 143, upd13o): the flat panel after a lease whose
 * mode was smaller than the desktop. The mobile Savage's video BIOS programs
 * the flat-panel logic at every 4F02h: the expansion/centring of a smaller
 * mode and the panel-side state of the S3 RE046-B "Flat Panel Registers"
 * block (SR54-SR6F: compensation, borders and factors, display-enable and
 * sync position, the BIOS scratch SR5E/SR5F, the FP timing SR60-SR6F).
 * Upstream SavageSave/SavageWriteMode save and restore only SR54-SR5B of
 * that block, and LeaveVT's register branch issues no BIOS call for a
 * graphics desktop. Upstream never returns from a game mode to a graphics
 * desktop through LeaveVT: X's way back is SwitchMode, i.e. SavageModeInit,
 * whose SavageWriteMode takes the BIOS branch (SavageSetVESAMode, the 4F02h
 * of the desktop mode) on the mobile series; LeaveVT goes to the console,
 * whose text mode the register branch sets through the BIOS as well
 * (SavageSetTextMode). Here the native return is LeaveVT to the graphics
 * desktop, so after a reduced lease nothing reprogrammed the panel for the
 * desktop's mode: the panel kept the lease mode's flat-panel state under
 * the desktop's 1024x768 CRTC (the owner's photo: a dark rectangle in the
 * upper left and an undriven, moire area elsewhere; the framebuffer was
 * intact). The return therefore sets the desktop mode through the BIOS
 * first, the call the boot loader and this file's firmware recovery make
 * (4F02h, linear, memory kept), and LeaveVT then writes the ScreenInit
 * snapshot of the desktop's registers over it (SR54-SR5B, CRTC, CR67, SR1B,
 * the colormap) exactly as before. Only for an LCD panel and a lease whose
 * current mode differs in size from the desktop's: a same-size lease (the
 * 1024x768x16 game mode) leaves the panel at the desktop's geometry, as the
 * boot logs show. The S3 BIOS writes nothing of this block publicly
 * documented per mode, so the block is recorded around the return (lease,
 * after the BIOS, after LeaveVT) for the trial's evidence. */
#define PANEL_BLOCK_FIRST 0x54u
#define PANEL_BLOCK_COUNT 28u /* SR54-SR6F */
struct panel_block { uint8_t sr30,sr31,sr[PANEL_BLOCK_COUNT]; };
static void panel_block_read(struct panel_block *b)
{
    memset(b,0,sizeof(*b));
    if(platform_checkpoint())return;
    uint8_t index=platform_vin(NULL,0x3c4),sr08=panel_seq(0x08);
    if(sr08!=0x06)panel_seq_set(0x08,0x06);
    b->sr30=panel_seq(0x30);b->sr31=panel_seq(0x31);
    for(unsigned i=0;i<PANEL_BLOCK_COUNT;i++)b->sr[i]=panel_seq((uint8_t)(PANEL_BLOCK_FIRST+i));
    if(sr08!=0x06)panel_seq_set(0x08,sr08);
    platform_vout(NULL,0x3c4,index);
}
static uint32_t panel_word(const struct panel_block *b,unsigned reg)
{
    unsigned i=reg-PANEL_BLOCK_FIRST;
    return (uint32_t)b->sr[i]<<24|(uint32_t)b->sr[i+1]<<16|(uint32_t)b->sr[i+2]<<8|b->sr[i+3];
}
static void panel_block_record(const char *phase,const struct panel_block *b)
{
    klog("[savage-ddx] step=panel-regs mode=%u phase=%s sr30=%02x sr31=%02x sr54=%08x sr58=%08x sr5c=%08x sr60=%08x sr64=%08x sr68=%08x sr6c=%08x",
        transaction_mode,phase,b->sr30,b->sr31,panel_word(b,0x54),panel_word(b,0x58),panel_word(b,0x5c),
        panel_word(b,0x60),panel_word(b,0x64),panel_word(b,0x68),panel_word(b,0x6c));
}
/* True when this end must give the panel the desktop's mode through the
 * BIOS before LeaveVT (see above). */
static bool panel_return_wanted(unsigned *pw,unsigned *ph)
{
    return ddx && transaction_lease && savage_ddx_state(ddx)==SAVAGE_DDX_ACTIVE && desktop.mode_id>=0x100 &&
        !savage_ddx_panel_active(ddx,pw,ph) && (scanout.width!=desktop.width || scanout.height!=desktop.height);
}
/* The BIOS 4F02h of the desktop mode on the open lease. A refusal or a
 * transport failure is recorded and LeaveVT still runs (the register
 * restore of before fx-panelfix); a broker failure that quarantined the
 * lease makes LeaveVT fail and the existing recovery take over. */
static void panel_native_return(bool *recorded)
{
    unsigned pw=0,ph=0;
    *recorded=false;
    if(!panel_return_wanted(&pw,&ph))return;
    struct panel_block lease,bios;
    panel_block_read(&lease);
    struct xddx_regs r={.num=0x10,.ax=0x4f02,.bx=(uint16_t)(desktop.mode_id|0xc000u)};
    uint64_t start=ktime_ticks(); /* fx-modeset: the BIOS set's time (state A relight included) */
    int e=platform_checkpoint();
    if(!e)e=platform_int10(NULL,&r);
    if(!e && (uint16_t)r.ax!=0x004f)e=-EIO;
    uint64_t took=ktime_ticks()-start;
    panel_block_read(&bios);
    klog("[savage-ddx] step=panel-return mode=%u desktop=%u size=%ux%u desktop_size=%ux%u panel=%ux%u ax=%04x error=%d ms=%llu",
        transaction_mode,desktop.mode_id,scanout.width,scanout.height,desktop.width,desktop.height,pw,ph,
        (unsigned)(uint16_t)r.ax,e,(unsigned long long)took);
    panel_block_record("lease",&lease);
    panel_block_record("bios",&bios);
    *recorded=true;
}
int savage_display_end(void)
{
    return_window=false; /* fx-modeset round 2: the owner's stop is over */
    /* fx-q3front: after an abandoned head the provider owns nothing; -ENODEV
     * tells the display service to continue its own recovery (qualified
     * reset, firmware desktop) instead of waiting for this provider. */
    if(!ddx)return abandoned?-ENODEV:platform_release();
    if(published && !resources[REGISTERS].mapped){
        /* fbdev committed a fresh lease generation after publish. Borrow
         * only that current stopped lease; the desktop snapshot is layout,
         * never authority to access an old registry handle. */
        const struct fb_device *current=fbdev_get();
        if(!current || current->phys!=desktop.phys)return step("end-layout",-EIO);
        lease_fb=*current;
        int e=step("end-claim",platform_claim());if(e)return e;
    }
    bios_lease.deadline_ms=deadline_after_ms(4500);
    uint64_t started=ktime_ticks();transaction_bios_calls=0;transaction_bios_ms=0;catalogue_source="-";
    /* fx-panelfix: after a reduced lease on the LCD the BIOS sets the
     * desktop's mode first (the panel's state for it), then LeaveVT. */
    /* fx-biosfast: before the panel return's 4F02h and LeaveVT. */
    /* A failed clear is recorded; restoration must still give the head back. */
    (void)platform_blank("end",NULL);
    bool panel_recorded=false;panel_native_return(&panel_recorded);
    /* savage_ddx_close is the upstream LeaveVT (SavageLeaveVT restores the
     * desktop registers saved at ScreenInit) followed by the unmap. */
    int e=vt_step_measured("leave_vt",savage_ddx_close,ddx);
    if(savage2d_lease_end)savage2d_lease_end(e); /* fx-modeset round 2 (F4) */
    if(!e && panel_recorded){struct panel_block now;panel_block_read(&now);panel_block_record("desktop",&now);}
    if(e && !firmware_desktop()){
        /* fx-q3front: the video BIOS restored the desktop mode on the same
         * pinned transaction. The DDX snapshot is abandoned (its LeaveVT did
         * not complete); the next lease opens a fresh context. */
        e=0;
        panel_firmware_restore();
    }
    if(!e){ddx=NULL;away=false;panel_written=false;}
    else {
        /* A failed partial snapshot/restore that the firmware could not
         * repair either cannot authorize the generic firmware fallback
         * beside this owner: quarantine the resources. The provider itself
         * lets go of the head (fx-q3front): the quarantined handles stay
         * with the registry and the display service's recovery (qualified
         * reset) takes over instead of retrying this end for ever. */
        (void)biosvm_xddx_quarantine(&bios_lease);
        for(unsigned i=CURSOR;i<RESOURCE_COUNT;i++)if(xddx_resource_valid(&resources[i]))
            registry_quarantine(resources[i].handle,resources[i].generation);
        if(linear_mapping){vmm_revoke_mmio((void *)linear_mapping,linear_capacity);linear_mapping=NULL;}
        for(unsigned i=0;i<RESOURCE_COUNT;i++){
            if(resources[i].mapped){vmm_revoke_mmio((void *)resources[i].mapped,resources[i].bytes);resources[i].mapped=NULL;}
            resources[i].handle=-1;
        }
        ddx=NULL;away=false;published=false;abandoned=true;panel_written=false;catalogue_forget();
        klog("[savage-ddx] step=abandon mode=%u error=%d",transaction_mode,e);
        cost_record("end",started,e);
        return e;
    }
    int released=step("end-release",platform_release());
    cost_record("end",started,e?e:released);
    return e?e:released;
}
/* fx-modeset (T23 boot 143: the 255 ms desktop restore spent 118 ms in the
 * framebuffer stop before this provider's end). During a published lease
 * the desktop's 2D owner attaches its own engine DDX to the lease scanout
 * (owner.c start_engine, engine_ddx.c savage_ddx_attach: SavageSave of the
 * lease mode's registers). At the return its stop ran upstream LeaveVT on
 * that snapshot (SavageGEReset, 4 x usleep(10000), and two
 * VerticalRetraceWait in SavageWriteMode's register branch,
 * xf86-video-savage 2.3.9 savage_driver.c 2239-2264, 2726-2860, 4370-4440)
 * and this provider's end then ran LeaveVT again on the ScreenInit snapshot
 * of the desktop, over the same registers. Upstream X runs one LeaveVT per
 * VT switch: the screen's own. While this returns true, the owner's stop
 * only unmaps its DDX (SavageUnmapMem, as savage_ddx_commit) after its idle
 * proof and cursor hide; the end below stays the one LeaveVT (or the
 * firmware recovery when it fails). */
/* fx-modeset round 2 (review of e91ea99fc):
 * F1: only inside an open return (return_window), so the stop that precedes
 *     this end; never a fault recovery (owner.c recover_pending ->
 *     fbdev_accel_recover), fbdev_power_stop, a diagnostic or the display
 *     service's recovery ladder: those keep the owner's own LeaveVT.
 * F2: never when the end sets the desktop through the BIOS first
 *     (panel_return_wanted, a reduced lease on the LCD): that 4F02h keeps
 *     its qualified order, after the owner's LeaveVT (engine reset,
 *     registers restored: docs/validation/fx-q3vbe.md, Decisions 2) and
 *     before this end's LeaveVT. Same-size leases keep the saving. */
bool savage_display_lease_restores(const struct fb_device *f)
{
    unsigned pw=0,ph=0;
    return f && ddx && return_window && transaction_lease && published && !away && !abandoned && !transaction_error &&
        savage_ddx_state(ddx)==SAVAGE_DDX_ACTIVE && f->phys==scanout.phys && f->width==scanout.width &&
        f->height==scanout.height && f->bpp==scanout.bpp && f->pitch==scanout.pitch &&
        !panel_return_wanted(&pw,&ph);
}
void savage_display_return_open(bool open)
{
    return_window=open && ddx && published && transaction_lease;
    if(open)klog("[savage-ddx] step=return-window mode=%u open=%u",transaction_mode,(unsigned)return_window);
}
void savage_display_complete(bool recovered)
{
    if(recovered && !ddx){transaction_error=0;published=false;}
    else if(!recovered && !transaction_error){
        transaction_error=-EIO;
        if(lease8)lease8_strike("complete",-EIO); /* fx-ddraw8b: never the 16/32-bpp strikes */
        else strikes++;
    }
}
/* fx-ddraw8b: the 8-bpp present lease. Same admission as prepare, plus
 * this path's own qualification; -EOPNOTSUPP is the display service's clean
 * refusal (the video BIOS sets the mode, fx-ddraw8). */
int savage_display_lease_prepare(const struct fb_device *f,uint16_t id)
{
    struct fb_device mode;struct xddx_crtc_mode m;
    if(strikes8>=LEASE8_STRIKES || !f)return -EOPNOTSUPP;
    struct fb_device was=desktop;desktop=*f;int e=platform_tuple(id,&mode,&m);desktop=was;
    if(e || mode.bpp!=8)return -EOPNOTSUPP;
    e=savage_display_prepare(f,id);
    if(!e){lease8=true;lease8_vblank_failures=0;}
    return e;
}
/* fx-ddraw8b: IDirectDrawPalette::SetEntries on the 8-bpp primary while the
 * native lease holds the screen (DirectX 6 SDK, SetPalette "on a primary
 * surface ... the palette of the display hardware"). The X server loads a
 * PseudoColor colormap through the driver's LoadPalette (xf86cmap.c
 * CMapSetColormap -> SavageLoadPalette: 3C8h index, 3C9h R,G,B). Only the
 * register resources are claimed for the load and released at once; the
 * published framebuffer lease is not touched. Nothing here yields
 * (SavageLoadPalette has no wait), and the kernel is non-preemptible
 * (docs/design/execution-abi.md), so no mode transaction interleaves. A
 * failure disables the 8-bpp native path for later leases only. */
/* fx-gamesquit round 3: the precision load_indexed scales the lease's
 * entries to (SR1B as verified at the lease's begin), for the screen
 * read-back; 0 without an 8-bpp lease. */
unsigned savage_display_lease_dac_bits(void)
{
    return lease8 && (lease8_bits==6 || lease8_bits==8) ? lease8_bits : 0;
}
int savage_display_lease_palette(unsigned first,unsigned count,const uint8_t *bgr0)
{
    if(!bgr0 || !count || first>255 || count>256-first)return -EINVAL;
    if(!lease8 || !ddx || !published || away || bpp!=8 || resources[REGISTERS].handle>=0 ||
        (lease8_bits!=6 && lease8_bits!=8))return -EBUSY;
    int e=claim_registers(false);
    if(!e){bios_lease.deadline_ms=deadline_after_ms(100);e=load_indexed(first,count,bgr0,lease8_bits,false);}
    int released=platform_release();
    if(!e)e=released;
    if(e){
        klog("[savage-ddx] step=lease-palette mode=%u first=%u count=%u error=%d",transaction_mode,first,count,e);
        lease8_strike("lease-palette",e);
    }
    return e;
}
/* fx-wormsflick: the 8-bpp lease's vertical retrace, with the DDX's own wait
 * (upstream savage_regs.h VerticalRetraceWait: CR17 bit 7, then input
 * status 1 bit 3 out of and back into retrace, each loop bounded by
 * upstream's 0x10000 reads). The display service loads the DAC and copies
 * the frame right after it returns, so palette and frame reach the panel in
 * the same refresh. Upstream's SuperSavage LoadPalette (SavageLoadPalette)
 * has no retrace wait; SavageLoadPaletteSavage4 waits before every entry.
 * The register resources only, claimed and released as for
 * savage_display_lease_palette. The bound is generous: 2 x 0x10000 reads of
 * 3DAh at about 1 us take about 130 ms when no retrace comes, and a
 * checkpoint failure would leave the DDX faulted (operation_done).
 * Round 2 (review finding 3): the macro discards how it ended, so a stopped
 * CRTC (CR17 bit 7 clear: no wait at all) or a loop that ran out of reads
 * returned 0 like a retrace. savage_ddx_wait_retrace makes the same reads
 * and answers 0 only for an observed transition into retrace, -ENODEV for
 * a stopped CRTC, -ETIMEDOUT for an exhausted loop (neither a fault). A
 * failed wait is recorded by the caller; it never strikes the 8-bpp path:
 * the load and the frame still go, only not at the retrace. */
int savage_display_lease_vblank(void)
{
    if(!lease8 || !ddx || !published || away || bpp!=8 || resources[REGISTERS].handle>=0 ||
        (lease8_bits!=6 && lease8_bits!=8))return -EBUSY;
    int e=claim_registers(false);
    if(!e){bios_lease.deadline_ms=deadline_after_ms(500);e=savage_ddx_wait_retrace(ddx);}
    int released=platform_release();
    if(!e || e==SAVAGE_DDX_RETRACE_OFF || e==SAVAGE_DDX_RETRACE_TIMEOUT){if(released)e=released;}
    if(e && lease8_vblank_failures++<4)klog("[savage-ddx] step=lease-vblank mode=%u error=%d outcome=%s",transaction_mode,e,
        e==SAVAGE_DDX_RETRACE_OFF ? "crtc-off" : e==SAVAGE_DDX_RETRACE_TIMEOUT ? "timeout" : "error");
    /* The display service's codes: -ENODEV a stopped CRTC, -ETIMEDOUT no
     * transition within upstream's bound; any other error (a checkpoint's
     * -ETIMEDOUT among them) is a fault of the wait, reported as -EIO. */
    if(e==SAVAGE_DDX_RETRACE_OFF)return -ENODEV;
    if(e==SAVAGE_DDX_RETRACE_TIMEOUT)return -ETIMEDOUT;
    return e==-ETIMEDOUT || e==-ENODEV ? -EIO : e;
}
/* fx-d3dsav round 2 (lead decision 4): the device gamma ramp of a 32 bpp
 * present lease, as the X server applies gamma on a Savage screen: upstream
 * SavageWriteMode enables the CLUT in the 32 bpp pixel path (SR1B = 18h,
 * "Enable gamma correction, set CLUT to 8 bit"; savage_driver.c 2533-2538)
 * and xf86HandleColormaps(..., CMAP_PALETTED_TRUECOLOR) hands every gamma
 * ramp (xf86ChangeGamma -> CMapRefreshColors) to the driver's LoadPalette,
 * which on a SuperSavage is SavageLoadPalette (CLUT 1 through SR21/SR47,
 * then 3C8h index and three 3C9h writes per entry; no retrace wait). 16 bpp
 * keeps SR1B = 10h upstream (CLUT bypassed): no ramp there. The S3 Savage4
 * E-step stepping information (item 29) names SR1B bit 3 as gamma
 * correction and its Streams Processor + flat panel erratum; upstream sets
 * the bit regardless and this path adds no Streams Processor use. Only the
 * register resources are claimed for the load and released at once (as
 * savage_display_lease_palette); the published lease is not touched. The
 * colormap returns to the mode's own state with the lease: LeaveVT restores
 * the saved colormap (SavageWriteMode, vgaHWRestore VGA_SR_CMAP) and a new
 * mode transaction loads the unit TrueColor ramp (platform_palette). */
int savage_display_lease_gamma(const uint8_t *bgr0)
{
    if(!bgr0)return -EINVAL;
    if(lease8 || !ddx || !published || away || bpp!=32 || resources[REGISTERS].handle>=0)return -EOPNOTSUPP;
    int e=claim_registers(false),sr1b=0;
    if(!e){bios_lease.deadline_ms=deadline_after_ms(100);sr1b=savage_ddx_sr1b(ddx);if(sr1b<0)e=sr1b;}
    if(!e && (sr1b&0x18)!=0x18)e=-EOPNOTSUPP;
    if(!e)e=savage_ddx_palette(ddx,0,256,bgr0);
    int released=platform_release();
    if(!e)e=released;
    if(e && e!=-EOPNOTSUPP)
        klog("[savage-ddx] step=lease-gamma mode=%u sr1b=%02x error=%d",transaction_mode,(unsigned)(sr1b<0?0:sr1b),e);
    return e;
}
int savage_display_write(uint32_t at,const void *data,uint32_t bytes)
{
    if(!data || !linear_mapping || at>scanout.size || bytes>scanout.size-at)return -EIO;
    const uint8_t *p=data;for(unsigned i=0;i<bytes;i++)linear_mapping[at+i]=p[i];return 0;
}
int savage_display_lfb(struct display_lfb *out)
{
    if(!out || !linear_mapping || !platform_borrowed())return -EIO;
    unsigned size=PAGE_ALIGN_UP(scanout.size),cache=0;
    if(!vmm_cache_alias_ok(scanout.phys,size,cache)){cache=PTE_PCD|PTE_PWT;if(!vmm_cache_alias_ok(scanout.phys,size,cache))return -EOPNOTSUPP;}
    *out=(struct display_lfb){scanout.phys,scanout.size,scanout.pitch,(uint16_t)scanout.width,(uint16_t)scanout.height,scanout.bpp,cache,linear_mapping};return 0;
}
int savage_display_publish(struct fb_device *out)
{
    struct display_lfb lfb;if(!out)return -EINVAL;
    int e=step("publish-lfb",savage_display_lfb(&lfb));if(e)return -EIO;
    *out=scanout;out->mapped=NULL;out->present=false;published=true;return step("publish-release",platform_release());
}
int savage_display_dpms(const struct fb_device *f,unsigned mode)
{
    if(mode>3)return -EINVAL;
    if(!ddx){int e=savage_display_prepare(f,f->mode_id);if(e)return e;e=display_begin(f->mode_id,false);if(e)return e;}
    bios_lease.deadline_ms=deadline_after_ms(4500);
    int e=savage_ddx_dpms(ddx,mode);
    if(!e && !mode)e=savage_display_end();
    return e;
}
int savage_display_power(const struct fb_device *f,bool resume)
{
    if(!resume){
        int e=savage_display_prepare(f,f->mode_id);if(e)return e;e=display_begin(f->mode_id,false);if(e)return e;
        e=vt_step_measured("leave_vt",savage_ddx_leave_vt,ddx);if(!e){away=true;power_saved=true;}return e;
    }
    if(!power_saved || !ddx || !away)return -EIO;
    catalogue_forget(); /* fx-hlshell: the firmware is asked again after a resume */
    bios_lease.deadline_ms=deadline_after_ms(4500);
    int e=vt_step_measured("enter_vt",savage_ddx_enter_vt,ddx);
    /* fx-hlshell round 2 (H4): EnterVT is SavageModeInit and the BIOS 4F02h,
     * which leaves the BIOS's own panel values: a lease transaction gets its
     * expansion again (a no-op for the desktop transactions of this path). */
    if(!e)e=step("enter-panel-fit",panel_fit_apply());
    if(!e)e=step("enter-palette",platform_palette()); /* CMapEnterVT: reload the colormap */
    if(!e){away=false;e=step("commit",savage_ddx_commit(ddx));if(!e){ddx=NULL;panel_written=false;e=step("power-release",platform_release());}}
    if(!e)power_saved=false;return e;
}
/* fx-kmod K2 (KM10.5): SAVAGE.CKM's exit returns the DOS full-screen window and the permanent
 * storage run (DDX context and VGA snapshot) taken once per load, when no transaction is open. */
void savage_platform_module_release(void)
{
    if (linear_mapping || ddx) return;
    if (linear_window) vmm_release_mmio(linear_window, linear_capacity);
    linear_window = NULL; linear_capacity = 0;
    if (store) savage_permanent_free(store, sizeof(*store));
    store = NULL;
    if (catalogue_cache) savage_permanent_free(catalogue_cache, sizeof(*catalogue_cache));
    catalogue_cache = NULL;
}
