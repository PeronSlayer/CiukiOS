/* ATI Mach64 / Rage Pro / Rage LT Pro / Rage Mobility: CiukiOS display
 * driver on the X.Org xf86-video-mach64 6.9.7 DDX (fx-gap61 mach64ddx).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Platform glue only: PCI identity, resource leases and mappings, the
 * activation marker, quarantine, the 3D owner record and the hand-over to
 * the 3D transports. Mode, LCD panel, 2D engine, hardware cursor and DPMS are
 * programmed by the upstream driver (ddx.h gives the event mapping,
 * docs/design/mach64-ddx-port.md the port). The PCI table is the contract's
 * whitelist (docs/design/video-driver-families.md), all of which are entries
 * of upstream atimach64probe.c mach64_device_match.
 *
 * 3D: the complete Mesa 7.11.2 mach64 driver over the drm.git mach64 module
 * (mesa_platform.c) runs on this owner; after each submission the DDX
 * restores its 2D context (m64_port_dri_sync). */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display_driver.h>
#include <ciuki/fbdev.h>
#include <ciuki/hw_delay.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/registry.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
#include "engine.h"
#include "registers.h"
#include "ddx.h"
#include "../pixel_diagnostic.h"
#include "../../../fs/vfs.h"
#include "../render3d.h"
#include "mach64_3d.h"
/* f7-27: the setup-engine backend is linked into the kernel; host 2D
 * fixtures without it see null weak symbols and stay software-only. */
extern const struct render3d_backend *mach64_3d_backend(void) __attribute__((weak));
extern void mach64_3d_boot_diagnostic(struct m64_engine *, const struct fb_device *) __attribute__((weak));
extern void mach64_3d_bind_vfs(struct vfs *) __attribute__((weak));
extern int mach64_3d_owner_stop(struct m64_engine *) __attribute__((weak));
/* fx-gap61 (G5): the hardware GL of this family is the complete Mesa 7.11.2
 * mach64 driver over the drm.git mach64 module (mesa_platform.c,
 * docs/validation/fx-mesamach64.md). The f7-27 setup-engine backend stays
 * the opt-in 3d=probe boot diagnostic only. */
extern const struct render3d_backend *mach64_mesa_backend(void) __attribute__((weak));
extern int mach64_mesa_owner_stop(struct m64_engine *) __attribute__((weak));
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=1024,
    .backend=mach64_mesa_backend
};

static const struct display_match matches[]={
    {0x1002,0x4742,3,255},{0x1002,0x4744,3,255},{0x1002,0x4749,3,255},
    {0x1002,0x4750,3,255},{0x1002,0x4751,3,255},
    {0x1002,0x4c4d,3,255},{0x1002,0x4c4e,3,255},
    {0x1002,0x4c52,3,255},{0x1002,0x4c53,3,255}
};
extern const struct display_driver mach64_driver;

/* ---- leases: what ATIMapApertures and the CPIO register macros touch ---- */
enum { C_REGISTERS, C_IO, C_COLOUR, C_MONO, C_WAKE_A, C_WAKE_B, C_VGA, C_CURSOR, NCLAIMS };
#define VGA_BYTES 0x10000u
static struct m64_engine engine;     /* owner record of the 3D transports */
static struct m64ddx ddx;
static struct m64ddx_arena arena;
static struct xddx_pci pci_id;
static int claims[NCLAIMS]={-1,-1,-1,-1,-1,-1,-1,-1};
static gen_t generations[NCLAIMS];
static void *windows[NCLAIMS];
static volatile uint8_t *mapped[NCLAIMS];
static uint32_t register_phys,io_base,vram,cursor_page_offset;
static bool acquired,cursor_ok,blocked,marker_owned,wake_ports;
static const char *reason="pending";
static bool recorded,last_active,last_quarantined,last_safe;
static const char *last_reason;
static unsigned logs,dropped_ports;

static bool safe_extent(uint32_t base,uint32_t size)
{
    if (base<0x100000 || !size || base>UINT32_MAX-size) return false;
    uint64_t end=(uint64_t)base+size;
    if (base<g_boot.kernel_end && end>g_boot.kernel_start) return false;
    for (unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *e=&g_boot.e820[i];
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor!=0x1002 || p->class_code!=3 || p->subclass ||
        (p->header_type&0x7f) || !(p->command&2u)) return false;
    bool known=false;
    for (unsigned i=0;i<ARRAY_SIZE(matches);i++) if (matches[i].device==p->device) known=true;
    /* BAR0 linear aperture, BAR1 block I/O, BAR2 register page as the
     * firmware assigned them. Never size a BAR or enable PCI decode here. */
    uint32_t base=p->bar[2]&~15u;
    return known && !(p->bar[0]&7u) && !(p->bar[2]&7u) && (p->bar[1]&1u) && (p->command&1u) &&
        (p->bar[1]&~3u) && (p->bar[1]&~3u)<=0xff00u &&
        !(base&(PAGE_SIZE-1)) && safe_extent(base,PAGE_SIZE);
}
static const struct pci_func *candidate(const struct fb_device *d)
{
    const struct display_driver *const table[]={&mach64_driver};
    const struct pci_func *p=0;
    return display_driver_select(d,table,1,&p)==&mach64_driver ? p : 0;
}
static bool eligible(const struct fb_device *d)
{
    const char *why=0;
    struct xddx_layout l;
    struct xddx_mode m;
    if (display_accel_disabled(&why)) { reason=why; return false; }
    if (engine.quarantined) { reason=engine.reason; return false; }
    if (blocked) return false;
    if (!m64_format(d)) { reason="format_unsupported"; return false; }
    const struct pci_func *p=candidate(d);
    if (!p) { reason="ownership_unproved"; return false; }
    if (!m64ddx_describe(p->device,d,g_boot.display.vram_bytes,&l,&m)) { reason="mode_unsupported"; return false; }
    return true;
}
static bool lease_idle(int handle,gen_t generation)
{
    (void)handle; (void)generation;
    /* Synchronous CPU access only: no DMA, interrupt or worker to drain once
     * the mappings below are revoked. */
    for (unsigned i=0;i<NCLAIMS;i++) if (mapped[i]) return false;
    return true;
}
static int release(void)
{
    static const uint32_t sizes[NCLAIMS]={PAGE_SIZE,0,0,0,0,0,VGA_BYTES,PAGE_SIZE};
    int e=0;
    for (unsigned i=0;i<NCLAIMS;i++) {
        if (mapped[i] && sizes[i]) vmm_revoke_mmio((void *)mapped[i],sizes[i]);
        mapped[i]=0;
    }
    for (unsigned i=0;i<NCLAIMS;i++) {
        if (claims[i]<0) continue;
        int r=registry_quiesce(claims[i],generations[i],lease_idle);
        if (!r) r=registry_release(claims[i],generations[i]);
        if (r) { (void)registry_quarantine(claims[i],generations[i]); e=-EIO; }
        claims[i]=-1;
    }
    acquired=false; cursor_ok=false; wake_ports=false;
    return e;
}
static int claim(unsigned which,enum res_type type,uint32_t base,uint32_t bytes)
{
    int h=registry_claim(type,base,base+bytes,"mach64",false);
    if (h<0) return h;
    claims[which]=h;
    generations[which]=registry_get((unsigned)h)->generation;
    return registry_activate(h,generations[which]);
}
static int window(unsigned which,uint32_t base,uint32_t bytes)
{
    if (!windows[which]) windows[which]=vmm_reserve_mmio(bytes);
    void *at=windows[which] ? vmm_replace_mmio(windows[which],bytes,base,bytes) : 0;
    if (!at) return -ENOMEM;
    /* The port keeps its mapping addresses across LeaveVT/EnterVT. */
    if (at!=windows[which] && ddx.port) m64ddx_close(&ddx);
    mapped[which]=at;
    return 0;
}
/* Upstream ATIPreInit's VideoRAM decode of MEM_CNTL (264VT-B and later). */
static uint32_t vram_of(uint32_t mem_cntl)
{
    unsigned v=mem_cntl&15u;
    return v<8 ? (v+1)*512*1024u : v<12 ? (v-3)*1024*1024u : (v-7)*2048*1024u;
}
static int acquire(const struct pci_func *p,const struct fb_device *f)
{
    if (acquired) return 0;
    register_phys=p->bar[2]&~15u; io_base=p->bar[1]&~3u;
    if (register_phys<(uint64_t)f->phys+f->size && (uint64_t)register_phys+PAGE_SIZE>f->phys) return -EINVAL;
    int e=claim(C_REGISTERS,RES_MMIO,register_phys,PAGE_SIZE);
    if (!e) e=window(C_REGISTERS,register_phys,PAGE_SIZE);
    if (!e) e=claim(C_IO,RES_PORT,io_base,256);
    if (!e) e=claim(C_COLOUR,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST);
    if (!e) e=claim(C_MONO,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST);
    /* ATIFindVGA's wake sequence (GENENA 46E8h, GENVS 102h): optional. Not
     * owned, the writes are dropped (the VGA is awake in the firmware mode). */
    wake_ports=false;
    if (!e && !claim(C_WAKE_A,RES_PORT,0x46e8,1) && !claim(C_WAKE_B,RES_PORT,0x102,1)) wake_ports=true;
    /* The A0000h window: ATIMapApertures maps it for every VGA-capable
     * Mach64 (pci_device_map_legacy); PreInit fails without it. */
    if (!e) e=claim(C_VGA,RES_MMIO,0xA0000,VGA_BYTES);
    if (!e) e=window(C_VGA,0xA0000,VGA_BYTES);
    if (e) { (void)release(); return e; }
    /* Identity and memory size through the leased page, at the block-0
     * offsets of registers.h (BAR2 + C00h, Linux atyfb's choice). The DDX
     * addresses block 0 at BAR2 + 400h (ATIMach64Probe): the 4 KiB auxiliary
     * aperture decodes the 2 KiB register file twice, which both upstreams
     * rely on. */
    if ((*(volatile uint32_t *)(mapped[C_REGISTERS]+CONFIG_CHIP_ID)&0xffffu)!=p->device) { (void)release(); return -ENODEV; }
    vram=vram_of(*(volatile uint32_t *)(mapped[C_REGISTERS]+MEM_CNTL));
    if (vram>g_boot.display.vram_bytes && g_boot.display.vram_bytes) vram=g_boot.display.vram_bytes;
    if (f->size>vram || vram<2*PAGE_SIZE) { (void)release(); return -EINVAL; }
    /* The 1 KiB cursor image ATIPreInit places at VideoRAM - 1 KiB. */
    cursor_page_offset=(vram-1024u)&~(PAGE_SIZE-1u);
    uint32_t phys=f->phys+cursor_page_offset;
    cursor_ok=false;
    if (cursor_page_offset>=f->size && (uint64_t)f->phys+cursor_page_offset+PAGE_SIZE<=UINT32_MAX && safe_extent(phys,PAGE_SIZE) &&
        !claim(C_CURSOR,RES_MMIO,phys,PAGE_SIZE) && !window(C_CURSOR,phys,PAGE_SIZE)) cursor_ok=true;
    else if (claims[C_CURSOR]>=0) { (void)release(); return -EBUSY; }
    acquired=true;
    return 0;
}

/* ---- platform services of the port ---- */
static int sv_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    (void)ctx;
    if (!acquired) return -EIO;
    if (kind==XDDX_MAP_REGISTERS && physical==register_phys && bytes==PAGE_SIZE) { *out=(void *)mapped[C_REGISTERS]; return 0; }
    if (kind==XDDX_MAP_VGA && physical==0xA0000 && bytes==VGA_BYTES) { *out=(void *)mapped[C_VGA]; return 0; }
    if (kind==XDDX_MAP_FRAMEBUFFER && physical==pci_id.bar0 && bytes>=vram && bytes<=0x1000000u) {
        /* The driver dereferences the linear aperture only for the cursor
         * image at CursorOffset; that page alone is mapped. Without it the
         * port runs with Option "SWCursor" and never dereferences this. */
        *out=cursor_ok ? (void *)((uintptr_t)mapped[C_CURSOR]-cursor_page_offset) : (void *)&engine;
        return 0;
    }
    return -EINVAL;
}
static void sv_unmap(void *ctx,enum xddx_map_kind kind,void *address,uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; /* leases end in release() */ }
static uint32_t sv_read(void *ctx,uint32_t offset,unsigned width)
{
    (void)ctx;
    volatile uint8_t *p=mapped[C_REGISTERS];
    if (!p || width!=32 || (offset&3u) || offset>PAGE_SIZE-4) return UINT32_MAX;
    return *(volatile uint32_t *)(p+offset);
}
static void sv_write(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{
    (void)ctx;
    volatile uint8_t *p=mapped[C_REGISTERS];
    if (!p || width!=32 || (offset&3u) || offset>PAGE_SIZE-4) return;
    *(volatile uint32_t *)(p+offset)=value;
}
static bool port_owned(uint16_t port,unsigned bytes)
{
    if (!acquired) return false;
    if (port>=io_base && port+bytes<=io_base+256u) return true;
    if (bytes!=1) return false;
    return (port>=CIUKI_VGA_COLOR_FIRST && port<CIUKI_VGA_COLOR_END) ||
        (port>=CIUKI_VGA_MONO_FIRST && port<CIUKI_VGA_MONO_END) || (wake_ports && (port==0x46e8 || port==0x102));
}
static uint8_t sv_in(void *ctx,uint16_t port) { (void)ctx; return port_owned(port,1) ? inb(port) : 0xff; }
static void sv_out(void *ctx,uint16_t port,uint8_t value)
{ (void)ctx; if (port_owned(port,1)) outb(port,value); else dropped_ports++; }
static uint32_t sv_in32(void *ctx,uint16_t port) { (void)ctx; return port_owned(port,4) ? inl(port) : UINT32_MAX; }
static void sv_out32(void *ctx,uint16_t port,uint32_t value)
{ (void)ctx; if (port_owned(port,4)) outl(port,value); else dropped_ports++; }
/* Upstream usleep() intervals (PLL settling, DAC programming) can exceed
 * udelay's 1000 us busy-wait bound: wait the whole interval in steps, with
 * a kernel safe point after each (ciuki/hw_delay.h, f0-42 R1). */
static void sv_delay(void *ctx,unsigned us) { (void)ctx; (void)hw_delay_us(us,HW_DELAY_STEP_US,0); }
static uint64_t sv_now(void *ctx)
{
    (void)ctx;
    if (!g_cpu_tsc || !g_tsc_per_ms) return g_ticks*1000;
    uint64_t c=ktime_cycles();
    return c/g_tsc_per_ms*1000+c%g_tsc_per_ms*1000/g_tsc_per_ms;
}
static void *sv_alloc(void *ctx,size_t bytes) { (void)ctx; return m64ddx_arena_alloc(&arena,bytes); }
static void sv_free(void *ctx,void *p,size_t bytes) { (void)ctx; (void)bytes; m64ddx_arena_free(&arena,p); }
static void sv_log(void *ctx,const char *format,va_list args)
{
    (void)ctx;
    if (++logs>24) return; /* the default mode list's panning warnings repeat per mode */
    char text[160];
    kvsnprintf(text,sizeof(text),format,args);
    klog("[mach64] ddx %s",text);
}
/* No video BIOS image service: the driver then takes its reference clock
 * from the option default and the panel from the LCD registers. */
static const struct xddx_services services={
    .map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.port_in32=sv_in32,.port_out32=sv_out32,
    .delay_us=sv_delay,.now_us=sv_now,.alloc=sv_alloc,.free=sv_free,.log=sv_log
};

/* ---- the 3D owner record's view (BAR2 page offsets of registers.h) ---- */
static uint32_t hw_read(void *ctx,unsigned reg)
{ (void)ctx; return mapped[C_REGISTERS] && reg<PAGE_SIZE ? *(volatile uint32_t *)(mapped[C_REGISTERS]+reg) : UINT32_MAX; }
static void hw_write(void *ctx,unsigned reg,uint32_t value)
{ (void)ctx; if (mapped[C_REGISTERS] && reg<PAGE_SIZE) *(volatile uint32_t *)(mapped[C_REGISTERS]+reg)=value; }
static void hw_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static struct m64_io io={0,hw_read,hw_write,sv_now,hw_drain};
static int owner_idle(struct m64_engine *s) { (void)s; return m64ddx_sync(&ddx) ? -EIO : 0; }
static int owner_hide(struct m64_engine *s) { (void)s; return m64ddx_cursor_show(&ddx,false); }
static int owner_dri_sync(struct m64_engine *s) { (void)s; return m64ddx_dri_sync(&ddx); }

/* ---- accel_ops on the DDX ---- */
static int outcome(int e)
{
    if (!e) { engine.commands++; return 0; }
    if (e==-EOPNOTSUPP || e==-EINVAL) return -EOPNOTSUPP; /* nothing was submitted */
    m64_quarantine(&engine,e==-ETIMEDOUT ? "engine_timeout" : "engine_fault");
    return e;
}
static bool admitted(void) { return engine.active && !engine.quarantined; }
static int op_sync(void *ctx)
{
    (void)ctx;
    if (!engine.touched) return engine.cpu_safe ? 0 : -EIO;
    if (engine.quarantined) return engine.cpu_safe ? 0 : -EIO;
    int e=m64ddx_sync(&ddx);
    if (e) return outcome(e);
    engine.cpu_safe=true;
    framebuffer_write_drain();
    return 0;
}
static int op_fill(void *ctx,const struct fb_rect *r,uint32_t c)
{ (void)ctx; if (!admitted()) return -EIO; engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_fill(&ddx,r,c)); }
static int op_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx; if (!admitted()) return -EIO; engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_copy(&ddx,r,x,y)); }
static int op_pattern(void *ctx,const struct fb_rect *r,const uint8_t bits[8],uint32_t fg,uint32_t bg)
{ (void)ctx; if (!admitted()) return -EIO; engine.cpu_safe=false; engine.touched=true; return outcome(m64ddx_pattern(&ddx,r,bits,fg,bg)); }
static int op_cursor_set(void *ctx,const struct accel_cursor *c)
{ (void)ctx; if (!admitted()) return -EIO; return m64ddx_cursor_set(&ddx,c); }
static int op_cursor_move(void *ctx,int32_t x,int32_t y)
{ (void)ctx; if (!admitted()) return -EIO; return m64ddx_cursor_move(&ddx,x,y); }
static int op_cursor_show(void *ctx,bool show)
{ (void)ctx; if (show && !admitted()) return -EIO; return m64ddx_cursor_show(&ddx,show); }
static int op_dpms(void *ctx,int mode) { (void)ctx; return admitted() ? m64ddx_dpms(&ddx,mode) : -EOPNOTSUPP; }
static unsigned op_caps(void *ctx) { (void)ctx; return admitted() ? m64ddx_capabilities(&ddx) : 0; }
static bool op_cpu_ready(void *ctx) { (void)ctx; return engine.cpu_safe; }
static void op_pause(void *ctx,int (*pause)(void *),void *arg) { (void)ctx; engine.pause=pause; engine.pause_arg=arg; }
/* Both 3D owners close before the 2D stop; either refusing keeps the 2D
 * owner alive. Then LeaveVT gives the firmware's mode, panel and DAC back
 * before any other owner (DOS session, firmware, mode provider) touches the
 * adapter, and the leases end. */
static int op_stop(void *ctx)
{
    (void)ctx;
    int e=mach64_mesa_owner_stop ? mach64_mesa_owner_stop(&engine) : 0;
    if (!e && mach64_3d_owner_stop) e=mach64_3d_owner_stop(&engine);
    if (e) return e;
    engine.active=false;
    if (engine.touched && !engine.quarantined) {
        e=m64_idle_proof(&engine);
        if (e) { m64_quarantine(&engine,"stop_idle_failed"); return e; }
    }
    e=m64ddx_stop(&ddx);
    klog("[mach64] ddx LeaveVT result=%d",e);
    if (e) { m64_quarantine(&engine,e==-ETIMEDOUT ? "engine_timeout" : "leave_failed"); return e; }
    e=release();
    if (!e) { engine.reason=engine.quarantined ? engine.reason : "stopped"; engine.cpu_safe=true; }
    return e;
}

/* ---- activation marker (file I/O in the marker worker, outside the presenter) ---- */
#define ATTEMPT_PATH "C:/system/settings/accel.cfg"
static struct vfs_table marker_table;
static int marker_io(struct vfs *vfs,bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    int e=vfs_table_init(vfs,&marker_table,2);
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(&marker_table,ATTEMPT_PATH,&entry);
        if (!e && entry.size) { reason="previous_attempt"; e=-EIO; goto done; }
        if (e && e!=-FS_ENOENT) goto done;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto done; }
    int fd=vfs_open(&marker_table,ATTEMPT_PATH,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    if (clear) e=vfs_truncate(&marker_table,fd,0);
    else {
        char text[64];
        const struct pci_func *p=candidate(fbdev_get());
        ksnprintf(text,sizeof(text),"driver=mach64\npci=1002:%04x\n",p ? p->device : 0);
        size_t bytes=strlen(text),written=0;
        e=vfs_write(&marker_table,fd,text,bytes,&written);
        if (!e && written!=bytes) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(&marker_table,fd);
    int closed=vfs_close(&marker_table,fd);
    if (!e) e=closed;
done:
    vfs_table_destroy(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get()) || marker_owned) return -EIO;
    int e=marker_io(vfs,false);
    if (e) { blocked=true; if (strncmp(reason,"previous_attempt",sizeof("previous_attempt"))) reason="marker_unavailable"; }
    else marker_owned=true;
    return e;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_owned) return -EIO;
    int e=marker_io(vfs,true);
    if (e) { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    else marker_owned=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; blocked=true; return 0; } /* retain this boot's marker */
static const struct accel_ops *fallback(void)
{
    if (!engine.touched) return 0;
    int (*saved)(void *)=engine.pause; engine.pause=0;
    int e=m64_idle_proof(&engine); engine.pause=saved;
    return e ? &engine.ops : 0;
}
static int cursor_test(const struct accel_ops *,uint64_t,bool (*)(void *),void *);
/* Activation reference: the driver's fill and copy on a saved 8x4 block
 * against the expected pixels, then the cursor register path. */
static int activation(void *ctx)
{
    struct m64_engine *s=ctx;
    uint8_t saved[8*4*4];
    unsigned bytes=s->fb.bpp/8,row=8*bytes;
    int e=op_sync(s);
    if (e) return e;
    for (unsigned y=0;y<4;y++) memcpy(saved+y*row,s->fb.mapped+y*s->fb.pitch,row);
    struct fb_rect left={0,0,4,4};
    uint32_t colour=0x005aa53cu & (s->fb.bpp==16 ? 0xffffu : 0xffffffu);
    e=s->ops.fill_rect(s,&left,colour);
    if (!e) e=s->ops.copy_rect(s,&left,4,0);
    if (!e) e=op_sync(s);
    if (!e) for (unsigned y=0;y<4;y++) for (unsigned x=0;x<8;x++) {
        uint32_t pixel=0;
        memcpy(&pixel,s->fb.mapped+y*s->fb.pitch+x*bytes,bytes);
        if (pixel!=colour) { video_pixel_mismatch(); e=-EIO; }
    }
    if (!e && (op_caps(s)&2u)) e=cursor_test(&s->ops,g_ticks+1000,0,0);
    int idle=op_sync(s);
    if (!idle && s->cpu_safe) {
        for (unsigned y=0;y<4;y++) memcpy(s->fb.mapped+y*s->fb.pitch,saved+y*row,row);
        framebuffer_write_drain();
    } else if (!e) e=-EIO;
    if (e) m64_quarantine(s,"activation_comparison_failed");
    return e;
}
static const struct accel_ops *start(const struct fb_device *d,struct vfs *vfs)
{
    if (mach64_3d_bind_vfs) mach64_3d_bind_vfs(vfs);
    if (!eligible(d) || !marker_owned || engine.active) return 0;
    const struct pci_func *p=candidate(d);
    pci_id=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=d->phys,.primary=true};
    pci_id.bar[0]=d->phys; pci_id.bar_bytes[0]=0x1000000u;   /* 16 MiB: little- and big-endian apertures */
    pci_id.bar[1]=p->bar[1]&~3u; pci_id.bar_bytes[1]=256;
    pci_id.bar[2]=p->bar[2]&~15u; pci_id.bar_bytes[2]=PAGE_SIZE;
    if ((p->bar[0]&~15u)!=d->phys) { reason="framebuffer_not_bar0"; return 0; }
    int e=acquire(p,d);
    if (e) { reason=e==-ENODEV ? "chip_id_mismatch" : "lease_refused"; return 0; }
    m64_attach(&engine,d,&io,cursor_ok ? (uint8_t *)mapped[C_CURSOR] : 0,cursor_page_offset);
    engine.vram_bytes=vram;
    engine.mem_cntl=hw_read(0,MEM_CNTL);
    engine.render3d_stop=0; /* op_stop closes the 3D owners itself */
    engine.idle=owner_idle; engine.hide=owner_hide; engine.dri_sync=owner_dri_sync;
    engine.ops=(struct accel_ops){.ctx=&engine,.sync=op_sync,.fill_rect=op_fill,.copy_rect=op_copy,.pattern_rect=op_pattern,
        .cursor_set=op_cursor_set,.cursor_move=op_cursor_move,.cursor_show=op_cursor_show,.stop=op_stop,
        .capabilities=op_caps,.cpu_ready=op_cpu_ready,.set_pause=op_pause,.dpms=op_dpms};
    ddx.services=&services;
    logs=0;
    engine.touched=true; engine.cpu_safe=false;
    e=m64ddx_start(&ddx,&pci_id,d,vram,cursor_ok);
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    klog("[mach64] ddx start result=%d reason=%s chip=%04x vram=%uK mode=%ux%ux%u pitch=%u panel=%d %ux%u clock=%ukHz "
         "cursor=%u@%x mmio_cache=%u cpio=%x wake=%u arena_peak=%u",
         e,ddx.reason ? ddx.reason : "none",info.chipset,info.video_ram_kb,d->width,d->height,d->bpp,d->pitch,
         info.panel_id,info.panel_width,info.panel_height,info.panel_clock_khz,(unsigned)cursor_ok,info.cursor_offset,
         (unsigned)info.mmio_cache,info.cpio_base,(unsigned)wake_ports,arena.peak);
    if (e) {
        /* The port left the adapter in the firmware's mode (a refused mode
         * never reached it; a failed ScreenInit was undone by LeaveVT). Only
         * an engine that stopped answering leaves an unproved state. */
        if (e==-ETIMEDOUT) { m64_quarantine(&engine,"engine_timeout"); blocked=true; reason="engine_timeout"; return 0; }
        reason=ddx.reason ? ddx.reason : "mode_refused";
        m64ddx_close(&ddx);
        (void)release();
        engine.touched=false; engine.cpu_safe=true;
        blocked=true;
        return 0;
    }
    engine.active=true; engine.cpu_safe=true; engine.reason="active";
    if (!(m64ddx_capabilities(&ddx)&1u) || fbdev_accel_probe(d,activation,&engine)) {
        if (!engine.quarantined) { (void)op_stop(&engine); reason="no_primitive"; }
        else reason=engine.reason;
        blocked=true;
        return 0;
    }
    reason="active";
    return &engine.ops;
}
static void quarantine(const char *why) { blocked=true; reason=why; m64_quarantine(&engine,why); }
static bool summary(bool *ready,bool *used,const char **why)
{
    *ready=engine.active && !engine.quarantined; *used=false;
    *why=engine.quarantined ? engine.reason : reason;
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out));
    out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->capabilities=op_caps(&engine);
    out->quarantined=engine.quarantined;
    out->generation=engine.fb.generation;
    out->operations=engine.commands;
}
extern void mach64_3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    /* Worker context outside presenter: the opt-in (3d=probe) boot
     * qualification of f7-27 runs here until f7-13's background job. */
    if (mach64_3d_boot_diagnostic && engine.active && !engine.quarantined)
        mach64_3d_boot_diagnostic(&engine,fbdev_get());
    const char *why=engine.quarantined ? engine.reason : reason;
    if (recorded && last_active==engine.active && last_quarantined==engine.quarantined &&
        last_safe==engine.cpu_safe && last_reason==why) return;
    recorded=true; last_active=engine.active; last_quarantined=engine.quarantined;
    last_safe=engine.cpu_safe; last_reason=why;
    struct m64_info info;
    m64_port_info(ddx.port,&info);
    klog("[accel] mach64 ready=%u quarantine=%u cpu_ready=%u commands=%llu engine_timeouts=%u dri_syncs=%llu "
         "dropped_ports=%u reason=%s",
        engine.active,engine.quarantined,engine.cpu_safe,engine.commands,info.engine_timeouts,info.dri_syncs,
        dropped_ports,why);
}
static int cursor_test(const struct accel_ops *ops,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned step=0;step<4 && !e;step++) {
        if (g_ticks>=deadline || (cancel && cancel(ctx))) { e=g_ticks>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&transparent);
        else if (step==2) e=ops->cursor_move(ops->ctx,-1,-1);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
const struct display_driver mach64_driver={
    .render3d=&render_family,
    .id="mach64",.attempt_files={ATTEMPT_PATH,"C:/system/settings/accel-3d-mach64-1002-%04x.cfg"},.attempt_3d_mask=1u<<1 /* fx-q3lease3 */,.name="ATI Mach64 / Rage Mobility",.matches=matches,
    .match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,.probe=probe,.eligible=eligible,
    .start=start,.fallback=fallback,.attempt_begin=attempt_begin,.attempt_end=attempt_end,
    .attempt_failed=attempt_failed,.desktop_presented=mach64_3d_desktop_presented,.record=record,.quarantine=quarantine,.summary=summary,
    .snapshot=snapshot,.cursor_test=cursor_test
};

/* fx-gap61 (G5): existing-owner attachment for the Mesa/DRM port only; no
 * second PCI/MMIO discovery or claim. */
struct m64_engine *mach64_mesa_display(uint32_t generation);
struct m64_engine *mach64_mesa_display(uint32_t generation)
{
    const struct fb_device *fb=fbdev_get();
    if (!engine.active || engine.quarantined || !fb || fb->generation!=generation ||
        engine.fb.generation!=generation || !mapped[C_REGISTERS] || claims[C_REGISTERS]<0 ||
        !registry_valid(claims[C_REGISTERS],generations[C_REGISTERS])) return 0;
    return &engine;
}
