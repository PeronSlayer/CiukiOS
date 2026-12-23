#include "../pixel_diagnostic.h"
/* VMware SVGA II (15ad:0405): CiukiOS display driver on the X.Org
 * xf86-video-vmware 13.4.0 DDX, legacy path (fx-svga round 3; lead decision
 * S11.3 "the DDX everywhere", docs/design/f7-family-vmware-svga3d.md S3/S9).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Platform glue only: PCI identity, resource leases and mappings, the
 * activation marker, quarantine, the 3D owner record and the FIFO's lending.
 * Mode, FIFO set-up, cursor and VGA state are programmed by the upstream
 * driver (ddx.h gives the event mapping). The DDX has no 2D acceleration
 * (13.4.0 dropped XAA): the presenter's software renderer draws by CPU, and
 * between the DDX's own FIFO operations the FIFO is lent to the presenter
 * (disabled), so the device presents those writes by framebuffer traces
 * (svga_reg.h:1059-1063). The presenter reports no damage rectangles, so
 * the DDX's ShadowFB damage path (SVGA_CMD_UPDATE) runs only inside the
 * DDX's own FIFO windows.
 *
 * Two synchronous FIFO users share the device: the DDX (cursor definitions,
 * damage updates) and the f7-31 SVGA3D transport of engine.c
 * (vmwaresvga3d*.c, the production 3D path until the complete vmwgfx stack is
 * admitted, design S10). Each one enables the FIFO only for its own drained
 * batch; after a DDX window the engine re-bases its ring
 * (vmsvga_engine_rebase) or is quarantined. The engine's RECT_FILL/RECT_COPY
 * are no longer the 2D path: they serve only the engine's own transport
 * self-test that the 3D owner runs after its batches.
 *
 * The Linux 6.1.100 vmwgfx port (vmwgfx/) is linked; at the first start its
 * read-only preflight records what the module would do on this device
 * (stock QEMU: no_pitchlock, two register reads, no register write).
 * fx-svga round 4: where the preflight passes (the module would load and the
 * device has SVGA3D), the family's render3d backend is the 3D owner of
 * vmwgfx_owner.c (the shared layer's adapter, linuxdrm_ciuki_driver) and
 * the f7-31 direct backend is not offered (one 3D owner per device): the
 * first DRM client's OPEN binds the module around the DDX's FIFO lend
 * (gallium_begin/gallium_end below), the last close gives the device back.
 * Elsewhere (stock QEMU) nothing changes. */
#include "../accel_recovery.h"
#include "engine.h"
#include "ddx.h"
#include "vmwgfx/vmw_port.h"
#include <ciuki/mm.h>
#include <ciuki/system_settings.h>
#include <ciuki/mtrr.h>
#include <ciuki/swdib.h>
#include <ciuki/vga_ports.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"

#include "vmwaresvga3d.h"
#include "vmwgfx_owner.h"
#include "../render3d_scanout.h"
/* fx-svga round 4: the 3D owner of this start. The complete upstream stack
 * (vmwgfx_owner.c) where the vmwgfx preflight passed; otherwise the SVGA3D
 * legacy fixed-function backend (f7-31), whose host devcaps, not this
 * research metadata, decide units and sizes and whose admission needs this
 * boot's Q1-Q4 on the actual host (docs/design/f7-family-vmware-svga3d.md). */
static const struct render3d_backend *family_backend(void)
{ return vmsvga_gallium_selected() ? vmsvga_gallium_backend() : vmsvga3d_backend(); }
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=1024,
    .backend=family_backend
};
/* The f7-31 transport (engine.c): initialised only where it qualifies. */
static struct vmsvga_engine engine={.cpu_safe=true,.reason="pending"};
static struct vmsvga_ports ports;
static struct vmsvga_io io;
enum { C_IO, C_FIFO, C_VGA, C_MONO, CLAIMS };
static int claims[CLAIMS]={-1,-1,-1,-1};
static gen_t generations[CLAIMS];
static void *fifo_window;
static uint32_t fifo_capacity, fifo_bytes, fifo_phys;
static bool authorized, marker_owned, blocked, logged, logged_quarantine;
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
/* The 2D owner: the DDX. */
static struct vmsvga_ddx ddx;
static struct vmsvga_ddx_arena arena;
static struct xddx_pci pci_id;
static struct accel_ops owner_ops;
static struct {
    struct fb_device fb;
    bool started, active, quarantined;
    const char *reason, *engine_reason;
    unsigned dropped_ports, logs;
} own={.reason="pending"};
/* vmwgfx preflight record (first start of the boot), and the services of
 * each user of the module's register access (io.c, counted apart). */
static bool preflighted;
static int preflight_result=-ENODEV;
static struct vmw_port_caps preflight_caps;
static struct vmsvga_vmwgfx_port preflight_port, module_port;
/* leaves of the SETTINGS folder (system_settings_path; attempt_files grammar) */
#define MARKER_LEAF "vmsvga.cfg"
#define MARKER_3D_LEAF "accel-3d-vmwaresvga-15ad-%04x.cfg"
static const struct display_match matches[]={{0x15ad,0x0405,3,255}};
static bool probe(const struct pci_func *p)
{
    return p && p->vendor==0x15ad && p->device==0x0405 && p->class_code==3 &&
        !(p->header_type&0x7fu) && (p->command&3u)==3u &&
        (p->bar[0]&3u)==1u && (p->bar[0]&~3u)>=0x100u &&
        (p->bar[0]&~3u)<=0xfff0u && !(p->bar[1]&7u) && !(p->bar[2]&7u) &&
        (p->bar[1]&~15u) && (p->bar[2]&~15u);
}
static const struct pci_func *owner(const struct fb_device *fb)
{
    const struct pci_func *p=0;
    const struct display_driver *const table[]={&vmwaresvga_driver};
    return display_driver_select(fb,table,1,&p) ? p : 0;
}
static bool owner_quarantined(void) { return own.quarantined || (engine.initialized && engine.quarantined); }
static bool admitted(void) { return own.active && !owner_quarantined(); }
static bool eligible(const struct fb_device *fb)
{
    const char *why=0;
    struct xddx_layout l;
    struct xddx_mode m;
    if (blocked || owner_quarantined() || display_accel_disabled(&why)) return false;
    if (!owner(fb) || !fb->mapped || !vmsvga_ddx_describe(fb,bootinfo_get()->display.vram_bytes,&l,&m)) {
        own.reason="unsupported_framebuffer"; return false;
    }
    return true;
}
static bool safe_extent(uint32_t base,uint32_t bytes,const struct fb_device *fb)
{
    if (base<0x100000 || !bytes || bytes>UINT32_MAX-base || (base&4095u)) return false;
    uint64_t end=(uint64_t)base+bytes;
    if (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    if (base<(uint64_t)fb->phys+bootinfo_get()->display.vram_bytes && end>fb->phys) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
static bool resources_valid(void *ctx)
{
    (void)ctx;
    if (!ports.fifo) return false;
    for (unsigned i=0;i<CLAIMS;i++)
        if (claims[i]<0 || !registry_valid(claims[i],generations[i])) return false;
    return registry_valid(own.fb.handle,own.fb.generation);
}
/* No writer: the 3D transport idle (or never started) and the DDX not
 * holding the FIFO. */
static bool owner_idle(void)
{
    return (!engine.initialized || (engine.cpu_safe && !engine.pending)) && vmsvga_ddx_cpu_ready(&ddx);
}
static bool stopped_proof(int handle,gen_t generation)
{
    for (unsigned i=0;i<CLAIMS;i++) if (claims[i]==handle && generations[i]==generation)
        return owner_idle() && !ports.fifo;
    return false;
}
static int release_resources(void)
{
    if (!owner_idle()) return -EIO;
    if (ports.fifo) { vmm_revoke_mmio(fifo_window,fifo_bytes); ports.fifo=0; }
    int e=0;
    for (unsigned i=0;i<CLAIMS;i++) if (claims[i]>=0) {
        const struct resource *r=registry_get((unsigned)claims[i]);
        int result=0;
        if (r && r->state==RS_ACTIVE) result=registry_quiesce(claims[i],generations[i],stopped_proof);
        if (!result) result=registry_release(claims[i],generations[i]);
        if (result) { registry_quarantine(claims[i],generations[i]); e=-EIO; }
        else claims[i]=-1;
    }
    return e;
}
static bool claimed(void)
{
    for (unsigned i=0;i<CLAIMS;i++) if (claims[i]>=0) return true;
    return !!ports.fifo;
}
static void owner_quarantine(const char *why)
{
    if (!own.quarantined) own.reason=why;
    own.quarantined=true; own.active=false;
    (void)vmsvga_ddx_cursor_show(&ddx,false); /* cursor registers only; refused while lent to 3D */
    if (engine.initialized && !engine.quarantined) vmsvga_engine_quarantine(&engine,why);
}

/* ---- platform services of the DDX port ---- */
static int sv_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    (void)ctx;
    /* VMWAREInitFIFO maps SVGA_REG_MEM_START for SVGA_REG_MEM_SIZE & ~3
     * bytes and dereferences it (vmwareWriteWordToFIFO): the owner's
     * mapping of the claimed BAR2 range. */
    if (kind==XDDX_MAP_REGISTERS && ports.fifo && physical==fifo_phys && bytes && bytes<=fifo_bytes) {
        *out=(void *)ports.fifo; return 0;
    }
    /* VMWAREMapMem maps SVGA_REG_FB_START for SVGA_REG_VRAM_SIZE bytes. An
     * attached screen never writes it (PATCHES.md item 6 skips ScreenInit's
     * clear; the port never calls GetImage/CopyWindow or the Xv overlay),
     * so the presenter's mapping of the frame at the same address serves. */
    if (kind==XDDX_MAP_FRAMEBUFFER && own.fb.mapped && physical==own.fb.phys && bytes>=own.fb.size) {
        *out=own.fb.mapped; return 0;
    }
    /* The A0000h window: vgaHWSaveFonts maps it before it sees a graphics
     * mode and saves nothing (vgaHW.c:922-934); refused, it logs and
     * returns. The firmware mode the DDX attaches to is a graphics mode. */
    return -EINVAL;
}
static void sv_unmap(void *ctx,enum xddx_map_kind kind,void *address,uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; /* leases end in release_resources */ }
static uint32_t sv_read(void *ctx,uint32_t offset,unsigned width) { (void)ctx; (void)offset; (void)width; return UINT32_MAX; }
static void sv_write(void *ctx,uint32_t offset,unsigned width,uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; own.dropped_ports++; }
static bool vga_owned(uint16_t port)
{
    return (claims[C_VGA]>=0 && ciuki_vga_color_port(port)) || (claims[C_MONO]>=0 && ciuki_vga_mono_port(port));
}
static uint8_t sv_in(void *ctx,uint16_t port)
{ (void)ctx; if (vga_owned(port)) return vmsvga_io_in8(port); own.dropped_ports++; return 0xff; }
static void sv_out(void *ctx,uint16_t port,uint8_t value)
{ (void)ctx; if (vga_owned(port)) vmsvga_io_out8(port,value); else own.dropped_ports++; }
/* vmwareReadReg/vmwareWriteReg: 32-bit accesses to the index and value
 * ports, BAR0 + 0 and + 1 (vmware.c:186-198). */
static bool svga_owned(uint16_t port) { return claims[C_IO]>=0 && port>=ports.base && port<ports.base+2u; }
static uint32_t sv_in32(void *ctx,uint16_t port)
{ (void)ctx; if (svga_owned(port)) return vmsvga_io_in32(port); own.dropped_ports++; return UINT32_MAX; }
static void sv_out32(void *ctx,uint16_t port,uint32_t value)
{ (void)ctx; if (svga_owned(port)) vmsvga_io_out32(port,value); else own.dropped_ports++; }
static void sv_delay(void *ctx,unsigned us) { (void)ctx; if (io.delay) (void)io.delay(io.ctx,us); }
static uint64_t sv_now(void *ctx) { (void)ctx; return io.now ? io.now(io.ctx) : ktime_ticks()*1000; }
static void *sv_alloc(void *ctx,size_t bytes) { (void)ctx; return vmsvga_ddx_arena_alloc(&arena,bytes); }
static void sv_free(void *ctx,void *p,size_t bytes) { (void)ctx; (void)bytes; vmsvga_ddx_arena_free(&arena,p); }
static int sv_rom(void *ctx,uint8_t *out,unsigned bytes) { (void)ctx; (void)out; (void)bytes; return -ENODEV; }
static void sv_log(void *ctx,const char *format,va_list args)
{
    (void)ctx;
    if (++own.logs>24) return;
    char text[160];
    kvsnprintf(text,sizeof(text),format,args);
    klog("[vmwaresvga] ddx %s",text);
}
static const struct xddx_services services={
    .map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.port_in32=sv_in32,.port_out32=sv_out32,
    .delay_us=sv_delay,.now_us=sv_now,.alloc=sv_alloc,.free=sv_free,.rom=sv_rom,.log=sv_log
};
/* After a DDX FIFO window: the f7-31 transport takes its ring back. */
static int fifo_returned(void *ctx)
{
    struct vmsvga_engine *s=ctx;
    if (!s->initialized || s->quarantined) return 0;
    return vmsvga_engine_rebase(s);
}

/* ---- the vmwgfx port's preflight (read-only) ---- */
/* The module's view of the claimed function (vmw_port.h): BAR0 I/O, BAR1
 * VRAM, BAR2 FIFO (the owner's mapping), the line, the scanout it pins. */
static struct vmw_port_config vmwgfx_config(const struct pci_func *p,const struct fb_device *fb)
{
    return (struct vmw_port_config){.pci_device=p->device,.subsystem_vendor=p->sub_vendor,.subsystem_device=p->sub_device,
        .io_base=ports.base,.vram_base=p->bar[1]&~15u,.vram_bytes=bootinfo_get()->display.vram_bytes,.fifo_base=fifo_phys,
        .fifo_bytes=fifo_bytes,.fifo=ports.fifo,.irq=p->irq_line,.ram_budget=0,.scanout_in_vram=true,
        .scanout_bytes=fb ? render3d_scanout_bytes(fb) : 0,.bus=p->bus,.slot=p->dev,.function=p->fn,.revision=p->revision};
}
static void vmwgfx_preflight(const struct pci_func *p)
{
    if (preflighted) return;
    preflighted=true;
    preflight_port=(struct vmsvga_vmwgfx_port){.ports=&ports,.bus=p->bus,.slot=p->dev,.function=p->fn};
    struct vmw_port_io vio=vmsvga_vmwgfx_io(&preflight_port);
    struct vmw_port_config cfg=vmwgfx_config(p,0);
    struct vmw_port_caps caps;
    int e=vmw_port_preflight(&vio,&cfg,&caps);
    preflight_result=e; preflight_caps=caps;
    const struct vmsvga_vmwgfx_counts *counts=&preflight_port.counts;
    klog("[vmwaresvga] vmwgfx preflight result=%d refusal=%s id=%08x caps=%08x caps2=%08x fifo_caps=%08x pitchlock=%u "
         "svga3d=%u gb=%u cmdbuf=%u hwversion=%x reads=%u selects=%u writes=%u refused=%u",
         e,caps.refusal ? caps.refusal : "none",caps.svga_id,caps.capabilities,caps.capabilities2,caps.fifo_caps,
         (unsigned)caps.pitchlock,(unsigned)caps.svga3d,(unsigned)caps.gbobjects,(unsigned)caps.command_buffers,
         caps.hwversion,counts->value_reads,counts->index_selects,counts->value_writes,counts->refused);
}

/* ---- the vmwgfx module's hold on the device (vmwgfx_owner.h) ----
 * begin: the VRAM the module's TTM manager places objects in, beyond the
 * scanout it pins at offset 0, is claimed for it (one owner per range);
 * all of VRAM is mapped write-combined, the presenter's memory type for the
 * frame (one type per page, vmm_cache_alias_ok), as Savage's texture heap
 * is (savage3d_owner.c); then the DDX lends the FIFO (cursor hidden). end
 * undoes it in reverse order once the module is gone. Weak like Savage's:
 * fixtures without them refuse the module. */
extern bool mtrr_framebuffer_extend(uint32_t, uint32_t) __attribute__((weak));
extern void *vmm_alias_write_combined(void *, uint32_t, uint32_t, uint32_t) __attribute__((weak));
static void *vram_window;
static uint32_t vram_capacity, vram_bytes_mapped;
static volatile void *vram_alias;
static int vram_claim=-1;
static gen_t vram_claim_generation;
static bool vram_proof(int handle,gen_t generation)
{ return handle==vram_claim && generation==vram_claim_generation && !vram_alias; }
static int vram_release(void)
{
    if (vram_alias) { vmm_revoke_mmio((void *)vram_alias,vram_bytes_mapped); vram_alias=0; }
    if (vram_claim<0) return 0;
    const struct resource *r=registry_get((unsigned)vram_claim);
    int e=r && r->state==RS_CLAIMED ? 0 : registry_quiesce(vram_claim,vram_claim_generation,vram_proof);
    if (!e) e=registry_release(vram_claim,vram_claim_generation);
    if (e) registry_quarantine(vram_claim,vram_claim_generation);
    else vram_claim=-1;
    return e;
}
static int gallium_begin(void *ctx,struct vmw_port_config *cfg)
{
    (void)ctx;
    if (!admitted() || !owner_idle() || (engine.initialized && (engine.pending || !engine.cpu_safe))) return -EBUSY;
    uint32_t bytes=(uint32_t)cfg->vram_bytes,scanout=PAGE_ALIGN_UP(cfg->scanout_bytes);
    if (!bytes || (bytes&4095u) || cfg->vram_base>UINT32_MAX-bytes || scanout>bytes) return -EINVAL;
    uint32_t base=(uint32_t)cfg->vram_base;
    if (scanout<bytes) {
        vram_claim=registry_claim(RES_MMIO,base+scanout,base+bytes,"vmwaresvga-vmwgfx",false);
        if (vram_claim<0) { int e=vram_claim; vram_claim=-1; return e; }
        const struct resource *r=registry_get((unsigned)vram_claim);
        vram_claim_generation=r ? r->generation : 0;
        if (!r || registry_activate(vram_claim,vram_claim_generation)) { (void)vram_release(); return -EIO; }
    }
    if (mtrr_framebuffer_extend && vmm_alias_write_combined && mtrr_framebuffer_extend(base,bytes)) {
        /* fx-kmod K2 (KM10.5): a larger VRAM range gives the smaller window back first (its alias
         * was revoked by the last session's end, vram_release), so VMSVGA.CKM's exit returns the
         * only one; before, each growth kept the previous window for the boot. */
        if (vram_capacity<bytes) {
            if (vram_window && !vram_alias) vmm_release_mmio(vram_window,vram_capacity);
            vram_window=vmm_reserve_mmio(bytes); vram_capacity=vram_window ? bytes : 0;
        }
        if (vram_window) vram_alias=vmm_alias_write_combined(vram_window,vram_capacity,base,bytes);
    }
    if (!vram_alias) { (void)vram_release(); return -EOPNOTSUPP; }
    vram_bytes_mapped=bytes;
    int e=vmsvga_ddx_lend(&ddx);
    if (e) { (void)vram_release(); return e; }
    cfg->vram=vram_alias;
    return 0;
}
static int gallium_end(void *ctx)
{
    (void)ctx;
    int e=vram_release();
    /* VMWAREInitFIFO, the cursor defined again, a full update; the f7-31
     * transport re-bases after that window (fifo_returned). */
    int r=vmsvga_ddx_reclaim(&ddx);
    return r ? r : e;
}
static void gallium_lost(void *ctx,const char *why) { (void)ctx; owner_quarantine(why); }
/* fx-gpuhist round 26 (lead decision 2): the screen this owner serves (fbdev's record taken at start, with its linear
 * scanout mapping), so a lease's PRESENT of the other 16-bit layout is converted by the CPU into it
 * (vmwgfx_owner.c present_bo); none while the owner is not serving a mapped screen. */
static const struct fb_device *gallium_screen(void *ctx)
{
    (void)ctx;
    return own.started && !own.quarantined && own.fb.mapped && !own.fb.windowed ? &own.fb : NULL;
}
static void gallium_configure(const struct pci_func *p,const struct fb_device *fb)
{
    module_port=(struct vmsvga_vmwgfx_port){.ports=&ports,.bus=p->bus,.slot=p->dev,.function=p->fn};
    const struct vmsvga_gallium_host host={.ctx=0,.begin=gallium_begin,.end=gallium_end,.lost=gallium_lost,.screen=gallium_screen,
        .io=vmsvga_vmwgfx_io(&module_port),.cfg=vmwgfx_config(p,fb),.generation=fb->generation,
        .width=fb->width,.height=fb->height,.bpp=fb->bpp};
    vmsvga_gallium_configure(&host,preflight_result,&preflight_caps);
    struct vmsvga_gallium_stats s;
    vmsvga_gallium_get_stats(&s);
    klog("[vmwaresvga] 3d owner=%s reason=%s preflight=%d",s.selected ? "vmwgfx" : "f7-31",
         s.reason ? s.reason : "none",s.preflight);
}

/* ---- accel_ops of the owner ---- */
static int op_sync(void *ctx)
{
    (void)ctx;
    int e=0;
    if (engine.initialized && !engine.cpu_safe) e=engine.ops.sync(&engine);
    if (!e && !vmsvga_ddx_cpu_ready(&ddx)) e=-EIO; /* a window that did not give the FIFO back */
    if (e) { if (!own.quarantined) owner_quarantine("sync_failed"); return e; }
    return 0;
}
static bool op_cpu_ready(void *ctx) { (void)ctx; return owner_idle(); }
/* 13.4.0's legacy path has no 2D acceleration: never advertised (bit 0). */
static int op_fill(void *ctx,const struct fb_rect *r,uint32_t c) { (void)ctx; (void)r; (void)c; return -EOPNOTSUPP; }
static int op_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx; (void)r; (void)x; (void)y; return -EOPNOTSUPP; }
/* fx-vmsvga: the DDX operation behind an owner fault, with the port's fault
 * and the FIFO registers of the last release (PATCHES.md item 12), so the
 * failure is diagnosable from the serial alone. Called from record and
 * start only, never from a request or the activation probe. */
static void log_failure(void)
{
    const struct vmsvga_ddx_failure *f=&ddx.failure;
    if (!f->op) return;
    /* pending first among the FIFO fields: the worst case exceeds klog's line */
    klog("[vmwaresvga] ddx fault op=%s error=%d fault=%s failures=%u pending=%08x drain_syncs=%u drain_us=%u "
         "drain_result=%d fifo_min=%u fifo_max=%u next_cmd=%u stop=%u",
         f->op,f->error,f->fault ? f->fault : "none",f->count,f->drain.pending_word,f->drain.syncs,
         f->drain.elapsed_us,f->drain.result,f->drain.min,f->drain.max,f->drain.next_cmd,f->drain.stop);
}
/* A release whose FIFO the first sync left not empty: the first four, then
 * at every power of two. */
static uint32_t logged_resynced;
static void log_resync(void)
{
    uint32_t n=ddx.cost.resynced;
    if (n==logged_resynced) return;
    logged_resynced=n;
    if (n>4 && (n&(n-1))) return;
    const struct vmware_drain *r=&ddx.resync;
    klog("[vmwaresvga] fifo release resynced=%u syncs=%u drain_us=%u result=%d fifo_min=%u fifo_max=%u next_cmd=%u "
         "stop=%u pending=%08x",n,r->syncs,r->elapsed_us,r->result,r->min,r->max,r->next_cmd,r->stop,r->pending_word);
}
static int outcome(int e)
{
    if (!e || e==-EOPNOTSUPP || e==-EINVAL || e==-EBUSY) return e; /* nothing reached the device */
    owner_quarantine(e==-ETIMEDOUT ? "engine_timeout" : "ddx_fault");
    return e;
}
static int op_cursor_set(void *ctx,const struct accel_cursor *c)
{ (void)ctx; if (!admitted()) return -EIO; return outcome(vmsvga_ddx_cursor_set(&ddx,c)); }
static int op_cursor_move(void *ctx,int32_t x,int32_t y)
{ (void)ctx; if (!admitted()) return -EIO; return outcome(vmsvga_ddx_cursor_move(&ddx,x,y)); }
static int op_cursor_show(void *ctx,bool show)
{ (void)ctx; if (show && !admitted()) return -EIO; return outcome(vmsvga_ddx_cursor_show(&ddx,show)); }
static int op_cursor_off(void *ctx) { (void)ctx; return vmsvga_ddx_cursor_show(&ddx,false); }
static unsigned op_caps(void *ctx) { (void)ctx; return admitted() ? vmsvga_ddx_capabilities(&ddx) : 0; }
static void op_pause(void *ctx,int (*pause)(void *),void *arg) { (void)ctx; engine.pause=pause; engine.pause_ctx=arg; }
static int op_dpms(void *ctx,int mode) { (void)ctx; return admitted() ? vmsvga_ddx_dpms(&ddx,mode) : -EOPNOTSUPP; }
/* The single stop authority: the 3D owner closes its consumer and host
 * context first, the transport drains, then LeaveVT gives the firmware's
 * registers back (VMWARERestore) before any other owner (DOS session,
 * firmware, mode provider) touches the adapter, and the leases end. */
static int runtime_stop(void *ctx)
{
    (void)ctx;
    if (!own.started && owner_idle() && !claimed()) return 0;
    /* fx-svga round 4: the module's client and the module first; a module
     * that keeps the device (lost) keeps the stop refused. */
    int g3=vmsvga_gallium_stop();
    if (g3) return g3;
    if (engine.initialized) {
        int stopped=vmsvga3d_owner_stop(&engine);
        if (stopped) return stopped;
        if (!engine.cpu_safe) {
            int e=engine.ops.sync(&engine);
            if (e) return e;
        }
        engine.active=false;
    }
    int e=vmsvga_ddx_stop(&ddx);
    if (e) { owner_quarantine(e==-ETIMEDOUT ? "engine_timeout" : "leave_failed"); return e; }
    vmsvga_gallium_forget();
    own.active=false; own.started=false;
    return release_resources();
}

/* ---- activation marker ---- */
static int marker_io(struct vfs *vfs,bool clear,bool *previous)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",MARKER_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2);
    if (e) return e;
    if (!clear) {
        struct fat_entry entry;
        e=vfs_stat(marker_table,path,&entry);
        if (!e && entry.size) { *previous=true; goto out; }
        if (e && e!=-FS_ENOENT) goto out;
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto out; }
    int fd=vfs_open(marker_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        static const char text[]="driver=vmwaresvga\npci=15ad:0405\nstate=attempt\n";
        size_t done=0;
        e=vfs_write(marker_table,fd,text,sizeof(text)-1,&done);
        if (!e && done!=sizeof(text)-1) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd);
    if (!e) e=closed;
out:
    vfs_table_close(&marker_table); return e;
}
static int attempt_begin(struct vfs *vfs)
{
    authorized=false;
    if (!eligible(fbdev_get())) return -EOPNOTSUPP;
    bool previous=false;
    int e=marker_io(vfs,false,&previous);
    if (e || previous) {
        blocked=true; own.reason=previous ? "previous_attempt" : "marker_unavailable";
        return e ? e : -EIO;
    }
    authorized=marker_owned=true; return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_owned || owner_quarantined() || !owner_idle()) return -EIO;
    bool previous=false;
    int e=marker_io(vfs,true,&previous);
    if (e) { klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged"); }
    else marker_owned=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; authorized=false; blocked=true; return 0; /* retain durable marker */ }
static const struct accel_ops *fallback(void)
{
    if (!own.started) return owner_idle() ? 0 : &owner_ops;
    if (owner_idle() && !claimed() && !own.active) return 0;
    owner_quarantine(own.reason && strncmp(own.reason,"active",7) ? own.reason : "activation_failed");
    /* The same stop authority as a mode change; an idle proof also revokes
     * the private register mapping before software takes over. */
    (void)runtime_stop(0);
    return owner_idle() ? 0 : &owner_ops;
}
/* The f7-31 transport's own reference (the 3D owner's D-F2 2D check after
 * its batches): RECT_FILL/RECT_COPY on a saved 16x16 block against swdib,
 * restored afterwards. Scratch is RAM. */
static int engine_probe(void *arg)
{
    struct vmsvga_engine *s=arg;
    uint8_t saved[16*16*4],gold[16*16*4];
    unsigned bytes=s->fb.bpp/8, row=16*bytes;
    struct fb_device ref=s->fb; ref.width=ref.height=16; ref.pitch=row;
    ref.size=16*row; ref.mapped=gold;
    if (s->ops.sync(s) || !s->cpu_safe) return -EIO;
    for (unsigned y=0;y<16;y++) memcpy(saved+y*row,s->fb.mapped+y*s->fb.pitch,row);
    memcpy(gold,saved,ref.size);
    int e=0;
    for (unsigned i=0;i<4 && !e;i++) {
        struct fb_rect r={0,0,i<2 ? 16 : 12,i<2 ? 16 : 12};
        framebuffer_write_drain();
        if (i<2) {
            if (i) r=(struct fb_rect){0,0,4,4};
            uint32_t c=swdib_pack(&ref,i ? 0xcb7123 : 0x36a5e7);
            swdib_fill(&ref,&r,c); e=s->ops.fill_rect(s,&r,c);
        } else {
            int dst=i==2 ? 4 : 0;
            if (i==3) r.x=r.y=4;
            swdib_copy(&ref,&r,dst,dst); e=s->ops.copy_rect(s,&r,dst,dst);
        }
        if (!e) e=s->ops.sync(s);
        if (!e && !s->cpu_safe) e=-EIO;
        if (!e) for (unsigned y=0;y<16;y++)
            if (memcmp(gold+y*row,s->fb.mapped+y*s->fb.pitch,row)) { video_pixel_mismatch(); break; }
    }
    if (!s->ops.sync(s) && s->cpu_safe) {
        for (unsigned y=0;y<16;y++) memcpy(s->fb.mapped+y*s->fb.pitch,saved+y*row,row);
        framebuffer_write_drain();
    } else e=-EIO;
    if (e) vmsvga_engine_quarantine(s,"activation_comparison_failed");
    return e;
}
/* Activation reference of the owner, presenter held: the device shows the
 * presenter's frame with the FIFO lent to it (the DDX's ModeInit and the
 * hand-over read back), one FIFO window of the DDX (an empty cursor
 * defined, hidden), and then the transport's own comparison on the ring it
 * took back. */
static int activation_probe(void *arg)
{
    (void)arg;
    const struct fb_device *f=&own.fb;
    int e=op_sync(0);
    if (!e && (io.read(io.ctx,SVGA_REG_CONFIG_DONE) || io.read(io.ctx,SVGA_REG_ENABLE)!=SVGA_REG_ENABLE_ENABLE ||
               io.read(io.ctx,SVGA_REG_WIDTH)!=f->width || io.read(io.ctx,SVGA_REG_HEIGHT)!=f->height ||
               io.read(io.ctx,SVGA_REG_BITS_PER_PIXEL)!=f->bpp || io.read(io.ctx,SVGA_REG_BYTES_PER_LINE)!=f->pitch ||
               io.read(io.ctx,SVGA_REG_FB_OFFSET))) e=-EIO;
    if (!e && (vmsvga_ddx_capabilities(&ddx)&2u)) {
        struct accel_cursor transparent={0};
        e=vmsvga_ddx_cursor_show(&ddx,false);
        if (!e) e=vmsvga_ddx_cursor_set(&ddx,&transparent);
        if (!e && io.read(io.ctx,SVGA_REG_CONFIG_DONE)) e=-EIO;
    }
    if (!e && engine.initialized && engine.active && !engine.quarantined) e=engine_probe(&engine);
    if (!e) e=op_sync(0);
    if (e && !own.quarantined) owner_quarantine("activation_comparison_failed");
    return e;
}
static const struct accel_ops *start(const struct fb_device *fb,struct vfs *vfs)
{
    vmsvga3d_bind_vfs(vfs);
    if (!authorized || !eligible(fb) || fb->width<16 || fb->height<16) return 0;
    authorized=false;
    const struct pci_func *p=owner(fb);
    if (!p) return 0;
    own.fb=*fb; own.started=true; own.active=false; own.logs=0; own.engine_reason="none";
    engine.fb=*fb;
    ports.base=(uint16_t)(p->bar[0]&~3u);
    claims[C_IO]=registry_claim(RES_PORT,ports.base,ports.base+16u,"vmwaresvga-io",false);
    if (claims[C_IO]<0) { own.reason="port_claim_failed"; own.started=false; return 0; }
    generations[C_IO]=registry_get((unsigned)claims[C_IO])->generation;
    if (registry_activate(claims[C_IO],generations[C_IO])) goto failure;
    io=vmsvga_port_io(&ports);
    /* Read-only protocol/resource qualification before mapping FIFO memory. */
    fifo_bytes=io.read(io.ctx,SVGA_REG_MEM_SIZE);
    fifo_phys=p->bar[2]&~15u;
    if (io.read(io.ctx,SVGA_REG_ID)!=SVGA_ID_2 ||
        io.read(io.ctx,SVGA_REG_MEM_START)!=fifo_phys || fifo_bytes<16384 ||
        fifo_bytes>VMSVGA_FIFO_LIMIT || (fifo_bytes&4095u) || !safe_extent(fifo_phys,fifo_bytes,fb)) goto failure;
    claims[C_FIFO]=registry_claim(RES_MMIO,fifo_phys,fifo_phys+fifo_bytes,"vmwaresvga-fifo",false);
    if (claims[C_FIFO]<0) goto failure;
    generations[C_FIFO]=registry_get((unsigned)claims[C_FIFO])->generation;
    if (registry_activate(claims[C_FIFO],generations[C_FIFO])) goto failure;
    /* vgaHW (VMWARESave/VMWARERestore, VGA_SR_ALL): the colour register
     * file and the monochrome aliases, never 3BCh (LPT1). */
    claims[C_VGA]=registry_claim(RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END,"vmwaresvga-vga",false);
    if (claims[C_VGA]<0) goto failure;
    generations[C_VGA]=registry_get((unsigned)claims[C_VGA])->generation;
    if (registry_activate(claims[C_VGA],generations[C_VGA])) goto failure;
    claims[C_MONO]=registry_claim(RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END,"vmwaresvga-vga-mono",false);
    if (claims[C_MONO]<0) goto failure;
    generations[C_MONO]=registry_get((unsigned)claims[C_MONO])->generation;
    if (registry_activate(claims[C_MONO],generations[C_MONO])) goto failure;
    if (!fifo_window) { fifo_capacity=fifo_bytes; fifo_window=vmm_reserve_mmio(fifo_capacity); }
    if (fifo_bytes>fifo_capacity || !fifo_window) goto failure;
    ports.fifo=vmm_replace_mmio(fifo_window,fifo_capacity,fifo_phys,fifo_bytes);
    if (!ports.fifo) goto failure;
    io.valid=resources_valid;
    vmwgfx_preflight(p);
    /* The 2D owner: the DDX attaches to the firmware's frame and lends the
     * FIFO to the presenter. */
    if (vmsvga_ddx_arena_reserve(&arena)) { own.reason="arena_no_memory"; goto failure; }
    pci_id=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=ports.base,.primary=true};
    pci_id.bar[0]=ports.base; pci_id.bar_bytes[0]=16;
    pci_id.bar[1]=p->bar[1]&~15u; pci_id.bar_bytes[1]=bootinfo_get()->display.vram_bytes;
    pci_id.bar[2]=fifo_phys; pci_id.bar_bytes[2]=fifo_bytes;
    ddx.services=&services; ddx.fifo_returned=fifo_returned; ddx.fifo_ctx=&engine;
    engine.initialized=engine.active=false;
    int e=vmsvga_ddx_start(&ddx,&pci_id,fb,bootinfo_get()->display.vram_bytes);
    struct vmware_info info;
    vmware_port_info(ddx.port,&info);
    klog("[vmwaresvga] ddx start result=%d reason=%s mode=%ux%ux%u pitch=%u kept=%u caps=%08x hw_cursor=%u alpha=%u "
         "fifo=%u/%u releases=%llu arena_peak=%u dropped_ports=%u",
         e,ddx.reason ? ddx.reason : "none",info.width,info.height,info.bpp,info.pitch_bytes,(unsigned)info.scanout_kept,
         info.capabilities,(unsigned)info.hw_cursor,(unsigned)info.alpha_cursor,(unsigned)ddx.fifo,(unsigned)info.fifo_owned,
         (unsigned long long)info.fifo_releases,arena.peak,own.dropped_ports);
    if (e) log_failure();
    log_resync();
    if (e) {
        own.reason=ddx.reason ? ddx.reason : "ddx_refused";
        if (e==-ETIMEDOUT || !vmsvga_ddx_cpu_ready(&ddx)) {
            /* The device stopped answering inside the DDX: no idle proof,
             * the claims stay quarantined behind the guard. */
            owner_quarantine("engine_timeout");
            blocked=true;
            return 0;
        }
        vmsvga_ddx_close(&ddx);
        vmsvga_ddx_arena_trim(&arena);
        goto failure;
    }
    /* The f7-31 transport, where it qualifies (RECT_FILL/RECT_COPY, a FIFO
     * the DDX left disabled and drained); without it 3D stays refused and the
     * DDX keeps the screen. The DDX owns the cursor. */
    e=vmsvga_engine_init(&engine,&io,fb,fifo_phys,fifo_bytes);
    if (e) {
        own.engine_reason=engine.reason; engine.initialized=engine.active=false; engine.cpu_safe=true;
        engine.quarantined=false; engine.pending=false;
    } else own.engine_reason="ready";
    engine.cursor=false;
    engine.self_test=engine_probe;
    owner_ops=(struct accel_ops){.ctx=&engine,.sync=op_sync,.fill_rect=op_fill,.copy_rect=op_copy,
        .cursor_set=op_cursor_set,.cursor_move=op_cursor_move,.cursor_show=op_cursor_show,
        .stop=runtime_stop,.capabilities=op_caps,.cpu_ready=op_cpu_ready,.set_pause=op_pause,
        .cursor_off=op_cursor_off,.dpms=op_dpms};
    own.active=true; own.reason="active";
    if (fbdev_accel_probe(fb,activation_probe,&engine)) {
        (void)fallback(); blocked=true; return 0;
    }
    gallium_configure(p,fb);
    return &owner_ops;
failure:
    if (!own.reason || !strncmp(own.reason,"none",5) || !strncmp(own.reason,"pending",8) ||
        !strncmp(own.reason,"active",7))
        own.reason="resource_or_protocol_refused";
    own.started=false;
    (void)release_resources(); return 0;
}
static void quarantine(const char *why) { blocked=true; owner_quarantine(why); }
/* Only a shared-3D-owner charge earns a bounded fresh production activation.
 * fbdev calls recover only after our stop has proved idle and released access. */
static unsigned recoveries;
static bool recoverable(const char *trigger,const char **why)
{
    (void)trigger;
    return accel_recovery_allowed(owner_quarantined(),engine.initialized && engine.quarantined ? engine.reason : own.reason,
        "render3d_fault",blocked,recoveries,why);
}
static int recover(const char **why)
{
    if (!recoverable("mode_change",why)) return -EPERM;
    if (!owner_idle() || claimed() || own.started) { *why="unproven_stop"; return -EIO; }
    recoveries++;
    own.quarantined=false; own.active=false; own.reason=0;
    engine.quarantined=false; engine.active=false; engine.reason=0;
    *why="render3d_fault";
    return 0;
}
static const char *summary_reason(void)
{ return engine.initialized && engine.quarantined ? engine.reason : own.reason; }
static bool summary(bool *ready,bool *used,const char **why)
{
    *ready=admitted(); *used=!!(ddx.cost.cursor_images+ddx.cost.shows);
    *why=summary_reason();
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out)); out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->capabilities=op_caps(0);
    out->quarantined=owner_quarantined(); out->generation=own.fb.generation;
    out->operations=(uint64_t)ddx.cost.cursor_images+ddx.cost.moves+ddx.cost.shows+ddx.cost.updates;
    out->idle_waits=ddx.cost.windows+engine.packets;
}
extern void vmsvga3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    /* The f7-31 qualification only where it is the 3D owner (one per device). */
    if (engine.initialized && engine.active && !engine.quarantined && !vmsvga_gallium_selected())
        vmsvga3d_boot_diagnostic(&engine,fbdev_get());
    log_resync();
    bool quarantined=owner_quarantined();
    if (logged && logged_quarantine==quarantined) return;
    if (!own.active && !blocked && !quarantined && !own.started) return;
    logged=true; logged_quarantine=quarantined;
    klog("[accel] driver=vmwaresvga owner=ddx ready=%u quarantined=%u cpu_ready=%u reason=%s windows=%u "
         "window_failures=%u cursor_images=%u transport=%s packets=%u dropped_ports=%u",
        own.active,quarantined,owner_idle(),summary_reason(),ddx.cost.windows,ddx.cost.window_failures,
        ddx.cost.cursor_images,own.engine_reason ? own.engine_reason : "none",engine.packets,own.dropped_ports);
    if (quarantined) log_failure();
}
static int cursor_test(const struct accel_ops *ops,uint64_t until,bool (*cancel)(void *),void *ctx)
{
    if (ops!=&owner_ops) return -EOPNOTSUPP;
    struct accel_cursor empty={0};
    int e=0;
    for (unsigned i=0;i<4 && !e;i++) {
        if (ktime_ticks()>=until || (cancel && cancel(ctx))) { e=ktime_ticks()>=until ? -ETIMEDOUT : -EINTR; break; }
        if (!i) e=op_cursor_show(0,false);
        else if (i==1) e=op_cursor_set(0,&empty);
        else if (i==2) e=op_cursor_move(0,-1,1);
        else e=op_cursor_show(0,true);
    }
    int hidden=op_cursor_show(0,false);
    return e ? e : hidden;
}
/* fx-kmod K2 (KM3, KM10.5, section 11): VMSVGA.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across stops: the FIFO window, the write-combined VRAM alias window
 * and the 3D owner's heap window. The settled stop revoked the aliases and released the claims;
 * an unsettled stop is QUARANTINED and never reaches exit (the guard keeps them). */
extern void vmsvga3d_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int vmsvga3d_probe_join(void);
void vmwaresvga_module_exit(void)
{
    (void)vmsvga3d_probe_join();
    if (!ports.fifo && !vram_alias && vram_claim<0 && !claimed()) {
        if (fifo_window) vmm_release_mmio(fifo_window,fifo_capacity);
        if (vram_window) vmm_release_mmio(vram_window,vram_capacity);
        fifo_window=vram_window=0; fifo_capacity=vram_capacity=0;
    }
    vmsvga3d_module_release();
}
const struct display_driver vmwaresvga_driver={
    .render3d=&render_family,
    .id="vmwaresvga",.attempt_files={MARKER_LEAF,MARKER_3D_LEAF},.attempt_3d_mask=1u<<1,.name="VMware SVGA II",.matches=matches,.match_count=1,.framebuffer_bar=1,
    .probe=probe,.eligible=eligible,.start=start,.fallback=fallback,
    .attempt_begin=attempt_begin,.attempt_end=attempt_end,.attempt_failed=attempt_failed,
    .desktop_presented=vmsvga3d_desktop_presented,.record=record,.quarantine=quarantine,.recoverable=recoverable,.recover=recover,.summary=summary,.snapshot=snapshot,.cursor_test=cursor_test
};
