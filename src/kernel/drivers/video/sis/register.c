#include "../pixel_diagnostic.h"
/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2001-2005 Thomas Winischhofer, Vienna, Austria.
 * Native SiS registry and resource glue.
 * PCI generation mapping: Linux v6.12 drivers/video/fbdev/sis/sis_main.h,
 * Thomas Winischhofer. Retired donor provenance remains in import.json.
 * Mode/output/2D programming is exclusively the whole upstream DDX. */
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/display.h>
#include <ciuki/dos_video_modes.h>
#include "../../../../../third_party/xf86-video-sis-0.12.0/ciuki/sis_port.h"
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include <ciuki/swdib.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "sis.h"
#include "../resident_heap.h"
#include "../../../../../third_party/xf86-video-sis-0.12.0/ciuki/sis_port.h"
static struct resident_heap resident;
#include "sis3d.h"
#include "sis315_3d_gl.h"

#include "../render3d.h"
#include "../accel_recovery.h"
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=1024,
    .backend=sis3d_backend
};
/* fx-sis315 round 3 (lead decision 2026-11-28): the 315/330 3D path is admitted with the same
 * first-use functional test and fault containment as the other admitted families
 * (sis315_3d_gl.c); hardware evidence E1-E13 stays the ledger's qualification. Class 0x200
 * (PCI 0310/0315, E1) has no ICD grammar: its session plan refuses it (sis315_3d_class). */
static const struct render3d_family sis315_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=2048,
    .backend=sis315_3d_backend
};

static const struct display_match matches300[] = {
    {0x1039,0x0300,3,255}, {0x1039,0x5300,3,255}, {0x1039,0x6300,3,255}
};
static const struct display_match matches315[] = {
    {0x1039,0x0310,3,255}, {0x1039,0x0315,3,255}, {0x1039,0x0325,3,255},
    {0x1039,0x5315,3,255}, {0x1039,0x6325,3,255}, {0x1039,0x0330,3,255},
    {0x1039,0x6330,3,255}
};
bool sis_pci_supported(const struct pci_func *p,enum sis_generation generation)
{
    if (!p || p->class_code!=3 || p->subclass || (p->header_type&0x7f) ||
        p->vendor!=0x1039 || (p->command&3)!=3 ||
        (p->bar[0]&7) || !(p->bar[0]&~15u) ||
        (p->bar[1]&15) || !(p->bar[1]&~15u) ||
        ((p->bar[1]&~15u)&(SIS_MMIO_BYTES-1)) ||
        (p->bar[2]&3)!=1 || !(p->bar[2]&~3u) || (p->bar[2]&~3u)>0xff80) return false;
    const struct display_match *m=generation==SIS_300 ? matches300 : matches315;
    unsigned n=generation==SIS_300 ? ARRAY_SIZE(matches300) : ARRAY_SIZE(matches315);
    for (unsigned i=0;i<n;i++) if (p->device==m[i].device) return true;
    return false;
}
static bool probe300(const struct pci_func *p) { return sis_pci_supported(p,SIS_300); }
static bool probe315(const struct pci_func *p) { return sis_pci_supported(p,SIS_315); }
static struct sis_engine engine={.cpu_safe=true,.reason="pending"};
static const struct pci_func *gpu;
static bool authorized, marker_owned, blocked;
static int reg_claim=-1, port_claim=-1, scratch_claim=-1;
static gen_t reg_gen, port_gen, scratch_gen;
static int color_claim=-1, mono_claim=-1, vga_claim=-1;
static gen_t color_gen, mono_gen, vga_gen;
static void *vga_window;
static uint8_t *vga_mapping;
static uint32_t frame_capacity;
static uint16_t mio_port;
static int mio_claim=-1;
static gen_t mio_gen;
static void *reg_window, *cursor_window;
static volatile uint8_t *registers;
static uint8_t *cursor_mapping;
static uint16_t io_base;
static uint32_t claim_cursor_phys, claim_scratch_end;
static uint64_t record_tick, record_operations;
static bool record_seen, record_active, record_quarantined;
static const char *record_reason;
static int runtime_stop(void *);
static int cursor_off(void *ctx)
{
    if (!registers) return engine.cpu_safe ? 0 : -EIO;
    if (sis_cursor_hide(ctx)) return 0;
    engine.cpu_safe=false;
    return -EIO;
}
static int resident_release(void *ctx);   /* fx-gpuedges E2: a published heap goes back through it */
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct sis_engine *s=ctx;
    if(!s->active || s->quarantined || !s->ddx)return 0;
    const bool published=resident_heap_live(&resident);
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && sis_port_resident_rows(s->ddx,end)) {
        /* fx-gpuedges E2: a heap the DDX accepted at an earlier query may hold the scanout (flip): it goes
         * back only through resident_release (sync, display homed to row 0, retrace, then the release), as
         * upstream homes the frame before off-screen memory returns (xorg-server 1.7.7 xf86DGA.c
         * xf86SetDGAMode: SetMode(NULL) -> AdjustFrame before EnableDisableFBAccess(TRUE)); a give-back
         * that cannot be proved quarantines the claim (never offered or reused). A heap claimed by this
         * query and refused at once was never published: released as before. */
        if(!published)(void)resident_heap_release(&resident,s->cpu_safe);
        else if(resident_release(ctx))(void)resident_heap_release(&resident,false);
        end=begin=0;
    }
    s->resident_first=begin;s->resident_end=end;
    if(first)*first=begin;
    return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    if(!resident_rows(ctx,first))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static void scanout_home(void *ctx)
{
    struct sis_engine *s=ctx;
    if(registers && s->ddx)sis_port_scanout_home(s->ddx);
}
static int flip(void *ctx,uint32_t row,bool wait)
{
    struct sis_engine *s=ctx;
    if(!s->active || s->quarantined || !s->ddx)return -EIO;
    if(row && (!resident_heap_live(&resident) || row<s->resident_first ||
       (uint64_t)row+s->fb.height>s->resident_end))return -EINVAL;
    int e=sis_port_adjust_frame(s->ddx,row);
    return e?e:wait?sis_wait_vblank(s):0;
}
static int resident_release(void *ctx)
{
    if(!resident.initialized || resident.claim<0)return 0;
    struct sis_engine *s=ctx;
    int e=sis_sync(ctx);
    if(!e)scanout_home(ctx);
    if(!e)e=sis_wait_vblank(ctx);
    if(!e && s->ddx)e=sis_port_resident_rows(s->ddx,0);
    if(e)return e;
    s->resident_first=s->resident_end=0;
    return resident_heap_release(&resident,s->cpu_safe);
}
static const struct accel_ops ops={
    .ctx=&engine,.sync=sis_sync,.copy_rect=sis_copy,.fill_rect=sis_fill,
    .pattern_rect=sis_pattern,.cursor_set=sis_cursor_set,.cursor_move=sis_cursor_move,
    .cursor_show=sis_cursor_show,.stop=runtime_stop,.capabilities=sis_capabilities,
    .cpu_ready=sis_cpu_ready,.set_pause=sis_pause,.cursor_off=cursor_off,
    .wait_vblank=sis_wait_vblank,.dpms=sis_dpms,.flip=flip,.panic_home=scanout_home,
    .offscreen=resident_rows,.offscreen_cpu=resident_cpu,.resident_release=resident_release
};
static bool safe_extent(uint32_t base,uint32_t size)
{
    if (base<0x100000 || !size || size>UINT32_MAX-base) return false;
    uint64_t end=(uint64_t)base+size;
    if (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->length>UINT64_MAX-e->base) return false;
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
static bool eligible(const struct fb_device *d)
{
    const char *why=0;
    if (display_accel_disabled(&why)) { engine.reason=why; return false; }
    if (blocked || engine.quarantined) return false;
    const struct display_driver *const table[]={&sis300_driver,&sis315_driver};
    const struct pci_func *p=0;
    const struct display_driver *driver=display_driver_select(d,table,ARRAY_SIZE(table),&p);
    if (!driver || !sis_mode_supported(d) || d->width<16 || d->height<16) {
        engine.reason="unsupported_mode_or_owner"; return false;
    }
    uint32_t mmio=p->bar[1]&~15u, vram=bootinfo_get()->display.vram_bytes;
    if (!safe_extent(mmio,SIS_MMIO_BYTES) ||
        ((uint64_t)mmio< (uint64_t)d->phys+vram && (uint64_t)mmio+SIS_MMIO_BYTES>d->phys) ||
        !safe_extent(d->phys,vram)) {
        engine.reason="invalid_aperture"; return false;
    }
    /* Upstream reserves queue, cursor and XAA scanline buffers at the top.
     * The 3D heap ends before this reservation, never inside the DDX layout. */
    if ((vram&4095u) || vram<SIS_DDX_SCRATCH_BYTES || vram-SIS_DDX_SCRATCH_BYTES<d->size || d->phys>UINT32_MAX-vram) {
        engine.reason="insufficient_vram"; return false;
    }
    gpu=p; engine.generation=driver==&sis300_driver ? SIS_300 : SIS_315;
    engine.cursor_offset=vram-SIS_DDX_SCRATCH_BYTES;
    engine.queue_offset=vram-SIS_QUEUE_BYTES;
    claim_cursor_phys=d->phys+engine.cursor_offset;
    claim_scratch_end=d->phys+vram;
    return true;
}
#ifdef CIUKI_SIS_HOST
extern uint32_t sis_host_read(unsigned,unsigned);
extern void sis_host_write(unsigned,unsigned,uint32_t);
extern uint8_t sis_host_index_read(bool,uint8_t);
extern void sis_host_index_write(bool,uint8_t,uint8_t);
extern uint64_t sis_host_now(void);
#endif
static uint32_t hw_read(void *ctx,unsigned reg,unsigned width)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    return sis_host_read(reg,width);
#else
    if (width==8) return registers[reg];
    if (width==16) return *(volatile uint16_t *)(registers+reg);
    return *(volatile uint32_t *)(registers+reg);
#endif
}
static void hw_write(void *ctx,unsigned reg,unsigned width,uint32_t value)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    sis_host_write(reg,width,value);
#else
    if (width==8) registers[reg]=(uint8_t)value;
    else if (width==16) *(volatile uint16_t *)(registers+reg)=(uint16_t)value;
    else *(volatile uint32_t *)(registers+reg)=value;
#endif
}
static uint8_t hw_index_read(void *ctx,bool cr,uint8_t index)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    return sis_host_index_read(cr,index);
#else
    uint16_t port=io_base+(cr ? 0x54 : 0x44);
    uint8_t saved=inb(port); outb(port,index); uint8_t value=inb(port+1); outb(port,saved);
    return value;
#endif
}
static void hw_index_write(void *ctx,bool cr,uint8_t index,uint8_t value)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    sis_host_index_write(cr,index,value);
#else
    uint16_t port=io_base+(cr ? 0x54 : 0x44);
    uint8_t saved=inb(port); outb(port,index); outb(port+1,value); outb(port,saved);
#endif
}
static uint64_t hw_now(void *ctx)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    return sis_host_now();
#else
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000;
    uint64_t c=ktime_cycles();
    return c/ktime_tsc_per_ms()*1000+c%ktime_tsc_per_ms()*1000/ktime_tsc_per_ms();
#endif
}
static void hw_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
/* fx-deskaccel: SISINPSTAT = RelIO + INPUTSTATOFFSET (0x5A), sis_regs.h. */
static uint8_t hw_input_status(void *ctx)
{
    (void)ctx;
#ifdef CIUKI_SIS_HOST
    extern uint8_t sis_host_in(uint16_t);
    return sis_host_in((uint16_t)(io_base+0x5a));
#else
    return inb(io_base+0x5a);
#endif
}
static bool release_proof(int handle,gen_t gen)
{
    (void)gen;
    if (!engine.cpu_safe || engine.active || engine.configured) return false;
    if (handle==reg_claim && registers) { vmm_revoke_mmio((void *)registers,SIS_MMIO_BYTES); registers=0; }
    if (handle==scratch_claim && cursor_mapping) { vmm_revoke_mmio(cursor_mapping,frame_capacity); cursor_mapping=0; engine.cursor=0; }
    if (handle==vga_claim && vga_mapping) { vmm_revoke_mmio(vga_mapping,65536); vga_mapping=0; }
    return true;
}
static void release_claim(int *handle,gen_t gen)
{
    if (*handle<0) return;
    const struct resource *r=registry_get((unsigned)*handle);
    int e=r && r->generation==gen && r->state==RS_CLAIMED ?
        (release_proof(*handle,gen) ? 0 : -EIO) : registry_quiesce(*handle,gen,release_proof);
    if (!e) e=registry_release(*handle,gen);
    if (!e) *handle=-1;
    else registry_quarantine(*handle,gen);
}
static void cleanup(void)
{
    if (engine.active || !engine.cpu_safe || engine.configured) return;
    release_claim(&scratch_claim,scratch_gen); release_claim(&reg_claim,reg_gen); release_claim(&port_claim,port_gen);
    release_claim(&mio_claim,mio_gen); release_claim(&vga_claim,vga_gen); release_claim(&mono_claim,mono_gen); release_claim(&color_claim,color_gen);
}
static int runtime_stop(void *ctx)
{
    /* fx-sis315: a 3D session ends first:
     * its DRM client, the idle proof, the hand-back and the release of its claim. */
    int g=sis315_3d_stop();
    if (g) { sis_quarantine(&engine,"sis315_3d_stop_failed"); return g; }
    int e=registers ? sis_sync(ctx) : engine.cpu_safe ? 0 : -EIO;
    if(!e)e=resident_release(ctx);
    bool hidden=!registers || sis_cursor_hide(ctx);
    if (e || !hidden) {
        engine.cpu_safe=false; sis_quarantine(ctx,"stop_unproved");
        return e ? e : -EIO;
    }
    e=sis3d_owner_stop(ctx);
    if (!e) e=sis_stop(ctx);
    if (e) return e;
    /* The mode service must not enter firmware with native aliases or
     * claims still live. Resource proofs/revocation do no VFS or ATA I/O. */
    cleanup();
    if (scratch_claim>=0 || reg_claim>=0 || port_claim>=0 || vga_claim>=0 || mono_claim>=0 || color_claim>=0 || mio_claim>=0) {
        sis_quarantine(&engine,"resource_release_failed"); return -EIO;
    }
    return 0;
}
static bool acquire(int *handle,gen_t *gen,enum res_type type,uint32_t start,uint32_t end,const char *name)
{
    *handle=registry_claim(type,start,end,name,false);
    if (*handle<0) return false;
    const struct resource *r=registry_get((unsigned)*handle);
    if (!r) return false;
    *gen=r->generation;
    return !registry_activate(*handle,*gen);
}
/* This worker callback always runs under fbdev's exclusive pixel claim. */
static int activation_probe(void *ctx)
{
    struct sis_engine *s=ctx;
    int e=sis_engine_start(s);
    if (e) {
        if (s->touched && s->cpu_safe) (void)sis_stop(s);
        return e;
    }
    uint8_t saved[16*16*4], reference[16*16*4];
    struct fb_device ref=s->fb;
    ref.width=ref.height=16; ref.pitch=16*(ref.bpp/8); ref.size=16*ref.pitch; ref.mapped=reference;
    for (unsigned y=0;y<16;y++) memcpy(saved+y*ref.pitch,s->fb.mapped+y*s->fb.pitch,ref.pitch);
    memcpy(reference,saved,ref.size);
    struct fb_rect r={0,0,16,16}, seed={0,0,4,4}, source={0,0,12,12};
    uint32_t fg=swdib_pack(&ref,0x36a5e7), bg=swdib_pack(&ref,0xcb7123);
    const uint8_t pattern[8]={0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81};
    for (unsigned step=0;step<5 && !e;step++) {
        s->io.drain(s->io.ctx);
        if (!step) { swdib_fill(&ref,&r,fg); e=sis_fill(s,&r,fg); }
        else if (step==1) { swdib_fill(&ref,&seed,bg); e=sis_fill(s,&seed,bg); }
        else if (step==2) { swdib_copy(&ref,&source,4,4); e=sis_copy(s,&source,4,4); }
        else if (step==3) { source.x=source.y=4; swdib_copy(&ref,&source,0,0); e=sis_copy(s,&source,0,0); }
        else { swdib_pattern(&ref,&r,pattern,fg,bg); e=sis_pattern(s,&r,pattern,fg,bg); }
        if (!e) for (unsigned y=0;y<16;y++) if (memcmp(reference+y*ref.pitch,s->fb.mapped+y*s->fb.pitch,ref.pitch)) { video_pixel_mismatch(); break; }
    }
    if (!sis_sync(s) && s->cpu_safe) {
        for (unsigned y=0;y<16;y++) memcpy(s->fb.mapped+y*s->fb.pitch,saved+y*ref.pitch,ref.pitch);
        s->io.drain(s->io.ctx);
    } else e=-EIO;
    if (!e && s->cursor_ok) {
        const struct accel_cursor transparent={0};
        e=sis_cursor_set(s,&transparent);
        if (!e) e=sis_cursor_move(s,0,0);
        if (!e) e=sis_cursor_show(s,true);
        if (!sis_cursor_hide(s) && !e) e=-EIO;
    }
    if (e) {
        sis_quarantine(s,"native_comparison_failed");
        if (s->cpu_safe) (void)sis_stop(s);
    }
    return e;
}
static const struct accel_ops *fallback(void)
{
    if (engine.quarantined && !engine.cpu_safe && engine.io.read) (void)sis_sync(&engine);
    return engine.cpu_safe ? 0 : &ops;
}
static const struct accel_ops *start_with_io(const struct fb_device *d,const struct sis_io *io)
{
    if (!authorized || !eligible(d)) return 0;
    authorized=false; /* Consume one persisted authorization. */
    engine.fb=*d; engine.io=*io; engine.cursor=cursor_mapping;
    engine.cursor_ok=cursor_mapping!=0;
    if (fbdev_accel_probe(d,activation_probe,&engine)) {
        blocked=true;
        if (!engine.reason || !strncmp(engine.reason,"pending",sizeof("pending"))) engine.reason="start_failed";
        return 0;
    }
    resident_heap_init(&resident,d,engine.cursor_offset,32767,"sis-resident");
    return &ops;
}
static bool map_mio(void);
static bool map_resources(void)
{
    if (reg_claim>=0 || port_claim>=0 || scratch_claim>=0 || vga_claim>=0 || color_claim>=0 || mono_claim>=0 || mio_claim>=0) {
        engine.reason="resource_lease_retained"; return false;
    }
    io_base=gpu->bar[2]&~3u;
    if (!acquire(&port_claim,&port_gen,RES_PORT,io_base,io_base+0x80,"sis-ports") ||
        !acquire(&reg_claim,&reg_gen,RES_MMIO,gpu->bar[1]&~15u,(gpu->bar[1]&~15u)+SIS_MMIO_BYTES,"sis-registers") ||
        !acquire(&scratch_claim,&scratch_gen,RES_MMIO,claim_cursor_phys,claim_scratch_end,"sis-scratch") ||
        !acquire(&color_claim,&color_gen,RES_PORT,0x3c0,0x3e0,"sis-vga-color") ||
        !acquire(&mono_claim,&mono_gen,RES_PORT,0x3b0,0x3bc,"sis-vga-mono") ||
        !acquire(&vga_claim,&vga_gen,RES_MMIO,0xa0000,0xb0000,"sis-vga-memory")) {
        engine.reason="resource_conflict"; cleanup(); return false;
    }
    if (!reg_window) reg_window=vmm_reserve_mmio(SIS_MMIO_BYTES);
    if (!cursor_window) { frame_capacity=bootinfo_get()->display.vram_bytes; cursor_window=vmm_reserve_mmio(frame_capacity); }
    if (!vga_window) vga_window=vmm_reserve_mmio(65536);
    registers=reg_window ? vmm_replace_mmio(reg_window,SIS_MMIO_BYTES,gpu->bar[1]&~15u,SIS_MMIO_BYTES) : 0;
    cursor_mapping=cursor_window && frame_capacity==bootinfo_get()->display.vram_bytes ?
        vmm_replace_framebuffer(cursor_window,frame_capacity,gpu->bar[0]&~15u,frame_capacity) : 0;
    vga_mapping=vga_window ? vmm_replace_mmio(vga_window,65536,0xa0000,65536) : 0;
    if (!registers || !cursor_mapping || !vga_mapping || !map_mio()) {
        engine.reason="mapping_failed"; cleanup(); return false;
    }
    return true;
}
/* DDX services borrow only the claims above; no secondary hardware owner. */
static int ddx_map(void *ctx,enum xddx_map_kind kind,uint64_t physical,uint32_t bytes,void **out)
{
    (void)ctx;
    if (!gpu || !out) return -EINVAL;
    if (kind==XDDX_MAP_REGISTERS && registers && physical==(gpu->bar[1]&~15u) && bytes==SIS_MMIO_BYTES) *out=(void *)registers;
    else if (kind==XDDX_MAP_FRAMEBUFFER && cursor_mapping && physical==(gpu->bar[0]&~15u) && bytes==frame_capacity) *out=cursor_mapping;
    else if (kind==XDDX_MAP_VGA && vga_mapping && physical==0xa0000 && bytes==65536) *out=vga_mapping;
    else return -EOPNOTSUPP;
    return 0;
}
static void ddx_unmap(void *ctx,enum xddx_map_kind k,void *address,uint32_t bytes)
{ (void)ctx;(void)k;(void)address;(void)bytes; /* revoked after LeaveVT/CloseScreen */ }
static bool ddx_port_owned(uint16_t port)
{ return (mio_port && port==mio_port) || (port>=io_base && port<io_base+128) || (port>=0x3c0 && port<0x3e0) || (port>=0x3b0 && port<0x3bc); }
#ifdef CIUKI_SIS_HOST
extern uint8_t sis_host_in(uint16_t);
extern void sis_host_out(uint16_t,uint8_t);
extern uint32_t sis_host_config(const struct pci_func *,unsigned);
extern void sis_host_config_write(const struct pci_func *,unsigned,unsigned,uint32_t);
extern const uint8_t *sis_host_bios(void);
#define DDX_IN sis_host_in
#define DDX_OUT sis_host_out
#define DDX_BIOS sis_host_bios()
#define ddx_config sis_host_config
#define ddx_config_write sis_host_config_write
#else
#define DDX_IN inb
#define DDX_OUT outb
#define DDX_BIOS ((const uint8_t *)P2V(0xc0000u))
static uint32_t ddx_config(const struct pci_func *p,unsigned offset)
{
    uint32_t flags=irq_save();
    outl(0xcf8,0x80000000u|((uint32_t)p->bus<<16)|((uint32_t)p->dev<<11)|((uint32_t)p->fn<<8)|offset);
    uint32_t value=inl(0xcfc); irq_restore(flags); return value;
}
static void ddx_config_write(const struct pci_func *p,unsigned offset,unsigned width,uint32_t value)
{
    uint32_t flags=irq_save();
    outl(0xcf8,0x80000000u|((uint32_t)p->bus<<16)|((uint32_t)p->dev<<11)|((uint32_t)p->fn<<8)|(offset&0xfcu));
    if(width==8) outb((uint16_t)(0xcfc+(offset&3)),(uint8_t)value); else outl(0xcfc,value);
    irq_restore(flags);
}
#endif
static uint8_t ddx_in(void *ctx,uint16_t port)
{
    (void)ctx;
    if(engine.access_failed) return 255;
    if(ddx_port_owned(port)) return DDX_IN(port);
    engine.access_failed=true; return 255;
}
static void ddx_out(void *ctx,uint16_t port,uint8_t value)
{
    (void)ctx;
    if(engine.access_failed) return;
    if(ddx_port_owned(port)) DDX_OUT(port,value); else engine.access_failed=true;
}
static uint32_t ddx_read(void *ctx,unsigned offset,unsigned width)
{
    if(engine.access_failed) return UINT32_MAX;
    return hw_read(ctx,offset,width);
}
static void ddx_write(void *ctx,unsigned offset,unsigned width,uint32_t value)
{
    if(!engine.access_failed) hw_write(ctx,offset,width,value);
}
static void ddx_delay(void *ctx,unsigned us)
{ uint64_t until=hw_now(ctx)+us; while(hw_now(ctx)<until) __asm__ volatile("pause"); }
static void *ddx_alloc(void *ctx,size_t bytes) { (void)ctx; return kpages_alloc(bytes); }
static void ddx_free(void *ctx,void *p,size_t bytes) { (void)ctx; kpages_free(p,bytes); }
static int ddx_config_read(void *ctx,unsigned offset,uint32_t *value)
{ (void)ctx; if(!gpu || !value || offset>252 || (offset&3)) return -EINVAL; *value=ddx_config(gpu,offset); return 0; }
static int ddx_pci_at(void *ctx,unsigned index,struct xddx_pci_function *f)
{
    (void)ctx; const struct pci_func *p=pci_get(index);
    if (!p) return -ENOENT;
    *f=(struct xddx_pci_function){.bus=p->bus,.device=p->dev,.function=p->fn,.revision=p->revision,
        .vendor_id=p->vendor,.device_id=p->device,.subvendor_id=p->sub_vendor,.subdevice_id=p->sub_device,
        .device_class=(uint32_t)p->class_code<<16|(uint32_t)p->subclass<<8|p->prog_if};
    return 0;
}
static int ddx_pci_read(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned offset,uint32_t *value)
{
    (void)ctx;
    if (!value || offset>252 || (offset&3)) return -EINVAL;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && p->bus==bus && p->dev==dev && p->fn==fn) { *value=ddx_config(p,offset); return 0; }
    }
    return -ENODEV;
}
static int ddx_pci_write(void *ctx,uint8_t bus,uint8_t dev,uint8_t fn,unsigned offset,unsigned width,uint32_t value)
{
    (void)ctx;
    if(bus || dev || fn || !gpu) return -EPERM;
    const struct pci_func *bridge=0;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && p->bus==bus && p->dev==dev && p->fn==fn) { bridge=p; break; }
    }
    if(!bridge || bridge->vendor!=0x1039 || bridge->class_code!=6 || bridge->subclass) return -EPERM;
    bool old=gpu->device==0x5300 || gpu->device==0x6300;
    if(width==32 && old && (bridge->device==0x0540 || bridge->device==0x0630 || bridge->device==0x0730) &&
       (offset==0x50 || offset==0xa0)) {
        uint32_t mask=offset==0x50 ? (bridge->device==0x0730 ? 0x600u : 0x0f000000u) :
                                                  (bridge->device==0x0730 ? 0xff000000u : 0x0f000000u);
        uint32_t previous=ddx_config(bridge,offset);
        if((value&~mask)!=(previous&~mask)) return -EPERM;
    } else if(!(width==8 && gpu->device==0x6330 && (bridge->device==0x0760 || bridge->device==0x0761) && mio_port &&
        ((offset==0x7e && (value==0x21 || value==0x25)) || (offset==0x8d && (value==3 || value==11))))) return -EPERM;
    ddx_config_write(bridge,offset,width,value);
    uint32_t readback=ddx_config(bridge,offset&0xfcu);
    if(width==8) readback=readback>>(8*(offset&3))&255;
    return readback==value ? 0 : -EIO;
}
static int ddx_rom(void *ctx,uint8_t *out,unsigned bytes)
{
    (void)ctx; const uint8_t *rom=DDX_BIOS;
    if (!gpu || !rom || !out || rom[0]!=0x55 || rom[1]!=0xaa || !rom[2]) return -ENODEV;
    unsigned size=(unsigned)rom[2]*512, pcir=rom[0x18]|(unsigned)rom[0x19]<<8;
    if(size>65536 || pcir<0x1c || pcir>size-0x18 || memcmp(rom+pcir,"PCIR",4) ||
       (rom[pcir+4]|(unsigned)rom[pcir+5]<<8)!=0x1039 ||
       (rom[pcir+6]|(unsigned)rom[pcir+7]<<8)!=gpu->device || rom[pcir+15]!=3) return -ENODEV;
    unsigned n=bytes<size ? bytes : size;
    memcpy(out,rom,n); if(n<bytes) memset(out+n,0,bytes-n);
    return 0;
}
static void ddx_log(void *ctx,const char *format,va_list args)
{
    (void)ctx; static unsigned count;
    if(count++>=24) return;
    char text[160]; kvsnprintf(text,sizeof(text),format,args); klog("[sis] ddx %s",text);
}
static const struct xddx_services ddx_services={
    .map=ddx_map,.unmap=ddx_unmap,.reg_read=ddx_read,.reg_write=ddx_write,
    .port_in=ddx_in,.port_out=ddx_out,.delay_us=ddx_delay,.now_us=hw_now,
    .alloc=ddx_alloc,.free=ddx_free,.rom=ddx_rom,.config_read=ddx_config_read,.log=ddx_log,
    .pci_at=ddx_pci_at,.pci_read=ddx_pci_read,.pci_write=ddx_pci_write
};
static bool map_mio(void)
{
    mio_port=0;
    if(gpu->device==0x6330) for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && !p->bus && p->dev==2 && !p->fn && p->vendor==0x1039) {
            uint32_t base=ddx_config(p,0x74)&65535u;
            if(base && base<=65535u-0x85) {
                mio_port=(uint16_t)(base+0x85);
                if(!acquire(&mio_claim,&mio_gen,RES_PORT,mio_port,mio_port+1,"sis-mio")) {
                    engine.reason="mio_conflict"; return false;
                }
            }
        }
    }
    return true;
}
static const struct accel_ops *start(const struct fb_device *d,struct vfs *vfs)
{
    sis3d_bind_vfs(vfs);
    sis315_3d_bind_vfs(vfs);
    if (!authorized || !eligible(d)) return 0;
    cleanup();
    if (!map_resources()) { authorized=false; blocked=true; return 0; }
    const struct sis_io io={0,hw_read,hw_write,hw_index_read,hw_index_write,hw_now,hw_drain,hw_input_status};
    sis_ddx_bind(&engine,gpu,&ddx_services);
    return start_with_io(d,&io);
}
/* leaves of the SETTINGS folder (system_settings_path; attempt_files grammar) */
static const char *marker_leaf(void)
{ return engine.generation==SIS_300 ? "sis300.cfg" : "sis315.cfg"; }
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static int marker(struct vfs *vfs,bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char marker_file[80], legacy_file[80];
    if (!system_settings_path(marker_file,sizeof(marker_file),"C:",marker_leaf()) ||
        !system_settings_path(legacy_file,sizeof(legacy_file),"C:","accel.cfg")) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2); if (e) return e;
    if (!clear) {
        const char *paths[]={legacy_file,marker_file};
        for (unsigned i=0;i<ARRAY_SIZE(paths);i++) {
            struct fat_entry entry;
            e=vfs_stat(marker_table,paths[i],&entry);
            if (!e && entry.size) { e=-EIO; goto out; }
            if (e && e!=-FS_ENOENT) goto out;
        }
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto out; }
    int fd=vfs_open(marker_table,marker_file,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        char text[80];
        int n=ksnprintf(text,sizeof(text),"driver=sis%u\npci=%04x:%04x\nstate=attempt\n",engine.generation==SIS_300 ? 300u : 315u,gpu->vendor,gpu->device);
        size_t done=0;
        e=n<0 || (unsigned)n>=sizeof(text) ? -FS_EIO : vfs_write(marker_table,fd,text,(size_t)n,&done);
        if (!e && done!=(size_t)n) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd); if (!e) e=closed;
out:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get()) || authorized || marker_owned) return -EIO;
    int e=marker(vfs,false);
    if (e) { blocked=true; engine.reason="marker_unavailable_or_retained"; return e; }
    authorized=marker_owned=true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_owned || !engine.active || !engine.cpu_safe || engine.quarantined) return -EIO;
    int e=marker(vfs,true); if (!e) marker_owned=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; authorized=false; blocked=true; return 0; }
static void quarantine(const char *why) { blocked=true; sis_quarantine(&engine,why); }
/* fx-sis315: the 3D session's view of the 315 provider (sis315_3d_gl.c). */
struct sis_engine *sis315_3d_engine(void) { return engine.generation==SIS_315 ? &engine : 0; }
const struct pci_func *sis315_3d_pci(void) { return engine.generation==SIS_315 ? gpu : 0; }
bool sis315_3d_blocked(void) { return blocked; }
void sis315_3d_quarantine(const char *why) { quarantine(why); }
/* Only a shared-3D-owner charge earns a bounded fresh production activation.
 * fbdev calls recover only after our stop has proved idle and released access. */
static unsigned recoveries;
static bool recoverable(const char *trigger,const char **why)
{
    (void)trigger;
    return accel_recovery_allowed(engine.quarantined,engine.reason,"render3d_fault",
        blocked,recoveries,why);
}
static int recover(const char **why)
{
    if (!recoverable("mode_change",why)) return -EPERM;
    if (!engine.cpu_safe || engine.configured || engine.ddx || reg_claim>=0 || scratch_claim>=0 || port_claim>=0 || vga_claim>=0 || mono_claim>=0 || color_claim>=0 || mio_claim>=0) {
        *why="unproven_stop"; return -EIO;
    }
    recoveries++;
    engine.quarantined=false; engine.active=false; engine.reason=0;
    *why="render3d_fault";
    return 0;
}
static bool summary(bool *ready,bool *used,const char **reason)
{ *ready=engine.active && !engine.quarantined; *used=false; *reason=engine.reason; return true; }
static void snapshot(struct ciuki_accel_info *out)
{
    memset(out,0,sizeof(*out)); out->driver=CIUKI_ACCEL_DRIVER_LEGACY_NATIVE;
    out->capabilities=sis_capabilities(&engine); out->quarantined=engine.quarantined;
    out->generation=engine.fb.generation; out->operations=engine.operations; out->idle_waits=engine.waits;
}
extern void sis3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    if (engine.generation==SIS_300 && engine.active && !engine.quarantined)
        sis3d_boot_diagnostic(&engine,fbdev_get());
    if (!record_seen || record_active!=engine.active || record_quarantined!=engine.quarantined ||
        record_reason!=engine.reason || (record_operations!=engine.operations && ktime_ticks()-record_tick>=1000)) {
        struct sis_info info; sis_port_info(engine.ddx,&info);
        klog("[sis] ddx=0.12.0 vram=%u scratch=%u queue=%u:%u cursor=%u bridge=%08x:%08x timeouts=%u/%u",
            info.vram_bytes,info.scratch_first,info.queue_offset,info.queue_bytes,info.cursor_offset,
            info.bridge_flags,info.bridge_flags2,info.engine_timeouts,info.retrace_timeouts);
        klog("[accel] driver=sis%u ready=%u quarantined=%u cpu_ready=%u operations=%llu reason=%s",
            engine.generation==SIS_300 ? 300u : 315u,engine.active,engine.quarantined,engine.cpu_safe,engine.operations,engine.reason);
        record_seen=true; record_active=engine.active; record_quarantined=engine.quarantined;
        record_reason=engine.reason; record_tick=ktime_ticks(); record_operations=engine.operations;
    }
    cleanup();
    /* A 3D charge retains the 2D access leases for a later idle-proven
     * stop. Quarantined registry resources cannot be released/reacquired. */
    if (engine.quarantined && (!engine.reason || strncmp(engine.reason,"render3d_fault",sizeof("render3d_fault")))) {
        if (reg_claim>=0) registry_quarantine(reg_claim,reg_gen);
        if (scratch_claim>=0) registry_quarantine(scratch_claim,scratch_gen);
        if (port_claim>=0) registry_quarantine(port_claim,port_gen);
        if (color_claim>=0) registry_quarantine(color_claim,color_gen);
        if (mono_claim>=0) registry_quarantine(mono_claim,mono_gen);
        if (vga_claim>=0) registry_quarantine(vga_claim,vga_gen);
        if (mio_claim>=0) registry_quarantine(mio_claim,mio_gen);
    }
}
static int cursor_test(const struct accel_ops *a,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    if (a!=&ops || !engine.cursor_ok) return -EOPNOTSUPP;
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned i=0;i<4 && !e;i++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!i) e=sis_cursor_show(&engine,false);
        else if (i==1) e=sis_cursor_set(&engine,&transparent);
        else if (i==2) e=sis_cursor_move(&engine,0,0);
        else e=sis_cursor_show(&engine,true);
    }
    if (!sis_cursor_hide(&engine)) { sis_quarantine(&engine,"cursor_disable_failed"); if (!e) e=-EIO; }
    return e;
}
#include "modes.inc"
#define SIS_DRIVER(id_,name_,matches_,probe_,marker_,family_,three_,mask_,...) { \
    .modes=&modes,.mode_adapter=mode_adapter,.render3d=family_,.id=id_,.claim_prefix="sis",.attempt_files={"accel.cfg",marker_,three_},.attempt_3d_mask=mask_,.name=name_,.matches=matches_,.match_count=ARRAY_SIZE(matches_),.framebuffer_bar=0, \
    .probe=probe_,.eligible=eligible,.start=start,.fallback=fallback, \
    .attempt_begin=attempt_begin,.attempt_end=attempt_end,.attempt_failed=attempt_failed,__VA_ARGS__ \
    .desktop_presented=sis3d_desktop_presented,.record=record,.quarantine=quarantine,.recoverable=recoverable,.recover=recover,.summary=summary,.snapshot=snapshot,.cursor_test=cursor_test }
/* fx-kmod K2 (KM3, KM10.5, section 11): SIS.CKM's exit (both providers share this engine state)
 * returns the kernel MMIO windows this load reserved once and kept across stops: registers, the
 * frame-buffer window (named cursor_window: cursor and frame mapping) and the VGA window of
 * start(), and the 3D owner's heap window. The settled stop revoked the aliases and released
 * the claims; an unsettled stop is QUARANTINED and never reaches exit (the guard keeps them). */
extern void sis3d_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int sis3d_probe_join(void);
void sis_module_exit(void)
{
    resident_heap_destroy(&resident);
    (void)sis3d_probe_join();
    if (!registers && !cursor_mapping && !vga_mapping && reg_claim<0 && port_claim<0 && scratch_claim<0 &&
        color_claim<0 && mono_claim<0 && vga_claim<0 && mio_claim<0) {
        if (reg_window) vmm_release_mmio(reg_window,SIS_MMIO_BYTES);
        if (cursor_window) vmm_release_mmio(cursor_window,frame_capacity);
        if (vga_window) vmm_release_mmio(vga_window,65536);
        reg_window=cursor_window=vga_window=0; frame_capacity=0;
    }
    sis3d_module_release();
    sis315_3d_module_release();
}
const struct display_driver sis300_driver=SIS_DRIVER("sis300","SiS 300 / 540 / 630",matches300,probe300,"sis300.cfg",&render_family,"accel-3d-sis300-1039-%04x.cfg",1u<<2,);
/* fx-sis315 round 3: the 3D attempt file guards 3D only (attempt_3d_mask bit 2), and the session's
 * marker of a stop under the presenter is retired outside it (attempt_retire). */
const struct display_driver sis315_driver=SIS_DRIVER("sis315","SiS 315 / 330",matches315,probe315,"sis315.cfg",&sis315_family,"accel-3d-sis315-1039-%04x.cfg",1u<<2,.attempt_retire=sis315_3d_attempt_retire,);
