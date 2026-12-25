/*
	Copyright 2007-2011 Haiku, Inc.  All rights reserved.
	Distributed under the terms of the MIT license.

	Authors:
	Gerald Zajac
*/
/* Origin: Haiku r1beta5 src/add-ons/kernel/drivers/graphics/ati/driver.cpp,
 * Rage 128 entries of the PCI table only. CiukiOS resource/lifecycle glue is
 * new. Full notices: docs/licenses/haiku-rage128-NOTICES.txt. */
#include "../resident_heap.h"
#include "../aperture_trap.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/cpu.h>
#include <ciuki/timing.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "rage128.h"
#include "ddx.h"
#include <ciuki/hw_delay.h>
#include <ciuki/vga_ports.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/display.h>
#include "regs.h"

#include "rage3d.h"
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=1024,
    /* The private Mesa owner supplies the approved PCI CCE transport. */
    .backend=r1283d_backend
};

static const struct display_match matches[]={
    {0x1002,0x4c45,3,255}, {0x1002,0x4c46,3,255},
    {0x1002,0x4d46,3,255}, {0x1002,0x4d4c,3,255},
    {0x1002,0x5041,3,255}, {0x1002,0x5042,3,255}, {0x1002,0x5043,3,255},
    {0x1002,0x5044,3,255}, {0x1002,0x5045,3,255}, {0x1002,0x5046,3,255},
    {0x1002,0x5047,3,255}, {0x1002,0x5048,3,255}, {0x1002,0x5049,3,255},
    {0x1002,0x504a,3,255}, {0x1002,0x504b,3,255}, {0x1002,0x504c,3,255},
    {0x1002,0x504d,3,255}, {0x1002,0x504e,3,255}, {0x1002,0x504f,3,255},
    {0x1002,0x5050,3,255}, {0x1002,0x5051,3,255}, {0x1002,0x5052,3,255},
    {0x1002,0x5053,3,255}, {0x1002,0x5054,3,255}, {0x1002,0x5055,3,255},
    {0x1002,0x5056,3,255}, {0x1002,0x5057,3,255}, {0x1002,0x5058,3,255},
    {0x1002,0x5245,3,255}, {0x1002,0x5246,3,255}, {0x1002,0x5247,3,255},
    {0x1002,0x524b,3,255}, {0x1002,0x524c,3,255},
    {0x1002,0x5345,3,255}, {0x1002,0x5346,3,255}, {0x1002,0x5347,3,255},
    {0x1002,0x5348,3,255}, {0x1002,0x534b,3,255}, {0x1002,0x534c,3,255},
    {0x1002,0x534d,3,255}, {0x1002,0x534e,3,255},
    {0x1002,0x5446,3,255}, {0x1002,0x544c,3,255}, {0x1002,0x5452,3,255},
    {0x1002,0x5453,3,255}, {0x1002,0x5454,3,255}, {0x1002,0x5455,3,255}
};
static struct r128_engine engine={.cpu_safe=true,.cursor_hidden=true,.reason="pending"};
static volatile uint32_t *registers;
static volatile uint8_t *cursor_mapping;
static void *register_window, *cursor_window;
static int register_claim=-1, cursor_claim=-1;
static int vga_claim=-1, colour_claim=-1, mono_claim=-1;
static gen_t vga_gen, colour_gen, mono_gen;
static void *vga_window;
static uint8_t *vga_mapping;
static struct r128_arena arena;
static struct xddx_pci xpci;
static uint32_t ddx_vram;
static gen_t register_gen, cursor_gen;
static struct fb_device active_fb;
static int (*engine_stop)(void *);
static struct vfs *marker_vfs, *diagnostic_vfs;
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static bool persisted, blocked, fault_recorded;
#define ATTEMPT_LEAF "r128.cfg" /* in the SETTINGS folder (system_settings_path) */

static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor!=0x1002 || p->class_code!=3 || p->subclass ||
        (p->header_type&0x7f) || !(p->command&2u)) return false;
    for (unsigned i=0;i<ARRAY_SIZE(matches);i++) if (p->device==matches[i].device) return true;
    return false;
}
static bool safe_extent(uint32_t base, uint32_t bytes)
{
    if (base<0x100000 || !bytes || bytes>UINT32_MAX-base) return false;
    uint64_t end=(uint64_t)base+bytes;
    if (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
static bool eligible(const struct fb_device *d)
{
    const char *reason;
    if (display_accel_disabled(&reason)) { engine.reason=reason; return false; }
    if (engine.quarantined || blocked) return false;
    const struct display_driver *const table[]={&rage128_driver};
    const struct pci_func *p=0;
    if (!display_driver_select(d,table,1,&p) || !probe(p)) {
        engine.reason="framebuffer_not_owned"; return false;
    }
    uint32_t base=p->bar[2]&~15u;
    if ((p->bar[2]&15u) || (base&(R128_MMIO_BYTES-1)) ||
        !safe_extent(base,R128_MMIO_BYTES) ||
        (base<(uint64_t)d->phys+d->size && (uint64_t)base+R128_MMIO_BYTES>d->phys)) {
        engine.reason="invalid_register_bar"; return false;
    }
    if (!r128_format(d)) { engine.reason="unsupported_mode"; return false; }
    return true;
}
static uint32_t read_reg(void *ctx, unsigned reg)
{ (void)ctx; return registers[reg/4]; }
static void write_reg(void *ctx, unsigned reg, uint32_t value)
{ (void)ctx; registers[reg/4]=value; }
static uint64_t now_us(void *ctx)
{
    (void)ctx;
    if (cpu_tsc_available() && ktime_tsc_per_ms()) {
        uint64_t cycles=read_tsc_serialized();
        return (cycles/ktime_tsc_per_ms())*1000+(cycles%ktime_tsc_per_ms())*1000/ktime_tsc_per_ms();
    }
    return ktime_ticks()*1000;
}
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static bool access_valid(void *ctx)
{
    (void)ctx;
    const struct fb_device *d=fbdev_get();
    return registers && registry_valid(register_claim,register_gen) && d && d->present &&
        d->generation==active_fb.generation && d->handle==active_fb.handle &&
        registry_valid(d->handle,d->generation) && d->phys==active_fb.phys &&
        d->pitch==active_fb.pitch && d->size==active_fb.size &&
        d->mapped==active_fb.mapped && d->width==active_fb.width &&
        d->height==active_fb.height && d->bpp==active_fb.bpp &&
        (!cursor_mapping || registry_valid(cursor_claim,cursor_gen));
}
static bool release_proof(int handle, gen_t generation)
{
    (void)generation;
    if (!engine.cpu_safe || !engine.cursor_hidden) return false;
    if (handle==cursor_claim && cursor_mapping) {
        vmm_revoke_mmio((void *)cursor_mapping,R128_PORT_TAIL_BYTES); cursor_mapping=0;
    }
    if (handle==vga_claim && vga_mapping) { vmm_revoke_mmio(vga_mapping,65536); vga_mapping=0; }
    if (handle==register_claim && registers) {
        vmm_revoke_mmio((void *)registers,R128_MMIO_BYTES); registers=0;
    }
    return true;
}
static void release_claim(int *handle, gen_t generation)
{
    if (*handle<0) return;
    const struct resource *r=registry_get((unsigned)*handle);
    if (r && r->generation==generation) {
        int e=0;
        if (r->state==RS_ACTIVE) e=registry_quiesce(*handle,generation,release_proof);
        if (!e) e=registry_release(*handle,generation);
        if (e) { (void)registry_quarantine(*handle,generation); return; }
    }
    *handle=-1;
}
static void release_access(void)
{
    release_claim(&cursor_claim,cursor_gen);
    release_claim(&vga_claim,vga_gen);
    release_claim(&colour_claim,colour_gen);
    release_claim(&mono_claim,mono_gen);
    release_claim(&register_claim,register_gen);
    engine.cursor=0;
}
static struct resident_heap resident;
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct r128_engine *s=ctx;if(first)*first=0;
    if(!s->active || s->quarantined)return 0;
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && r128_ddx_resident_rows(s,begin,end))return 0;
    if(first)*first=begin;return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_write(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct r128_engine *s=ctx;uint32_t first=0;
    if(!resident_rows(s,&first) || !clip || !resident_heap_band(&resident,clip->y,clip->height,0))return -EOPNOTSUPP;
    int e=s->ops.sync(s);if(e)return e;if(!s->cpu_safe)return -EIO;
    return resident_heap_write(&resident,dst,clip,rows,stride,s->fb.bpp/8u);
}
static int resident_release(void *ctx)
{
    struct r128_engine *s=ctx;
    if(!resident_heap_live(&resident)) {
        /* fx-gpuedges E3: a claim that is no longer valid (quarantined) is not live: its
         * rows leave the DDX's record on this branch too, as upstream empties the
         * off-screen manager whatever becomes of the memory (xorg-server 1.7.7
         * exa_offscreen.c ExaOffscreenSwapOut/ExaOffscreenFini on disable): no flip or
         * DDX-side check accepts a row of it again. The claim itself stays retained. */
        if(resident.initialized && resident.claim>=0) {
            (void)r128_ddx_resident_rows(s,0,0);
            s->resident_first=s->resident_end=0;
        }
        return resident_heap_release(&resident,s->cpu_safe);
    }
    int e=s->ops.sync(s);
    if(!e && s->resident_scanout)e=s->ops.flip(s,0,true);
    if(!e)e=r128_ddx_resident_rows(s,0,0);
    if(e)return e;
    s->resident_scanout=false;
    return resident_heap_release(&resident,true);
}

static int stop_driver(void *ctx)
{
    struct r128_engine *s=ctx;
    int e=r128_mesa_owner_stop?r128_mesa_owner_stop():0;
    if(e)return e;
    e=resident_release(s);if(e)return e;
    e=engine_stop ? engine_stop(s) : -EIO;
    if (e) return e;
    if(!r128_ddx_leased())r128_ddx_close();
    release_access();
    s->touched=false; s->cursor_loaded=false;
    if (!s->quarantined) s->reason="stopped";
    return register_claim<0 && cursor_claim<0 ? 0 : -EIO;
}
/* fx-e500cursor round 2 (class rule of the Mach64 fix): the port's own
 * cursor images (R128CursorInit: cursor_offset + c * 1 KiB per CRTC, stored
 * at info->FB + cursor_offset + fbOffset by r128_crtc_load_cursor_image)
 * must lie in the 16 KiB tail this driver mapped. A mismatch is refused
 * with a record and the port restarts with Option "SWcursor"; from then
 * its aperture base is the reserved, never-mapped trap (aperture_trap.h). */
static bool cursor_refused;
static unsigned cursor_refusals;
static struct aperture_trap trap;
/* The refusal's record waits for the end of the presenter's exclusion (no
 * log line under it, as everywhere in this driver): start() after the
 * probe, record() and the mode path emit it. */
static const char *cursor_pending;
static struct r128_port_info cursor_pending_info;
static int cursor_restart=1;   /* 1: no restart; else the SWcursor restart's result */
static bool cursor_restart_hw;
static void cursor_record(void)
{
    if(!cursor_pending)return;
    const struct r128_port_info *i=&cursor_pending_info;
    klog("[rage128] cursor refused reason=%s ddx_offset=%x ddx_bytes=%u ddx_image=%x mapped_offset=%x tail=%x video_ram=%uK "
         "memsize=%u restart=%d hw_cursor=%u trap_refused=%u",
         cursor_pending,i->cursor_offset,i->cursor_bytes,(unsigned)(uintptr_t)i->cursor_image,engine.cursor_offset,
         (unsigned)(uintptr_t)cursor_mapping,i->video_ram_kb,ddx_vram,cursor_restart,(unsigned)cursor_restart_hw,
         aperture_trap_refused(&trap));
    cursor_pending=0;
}
static const char *cursor_mismatch(const struct r128_port_info *i)
{
    if(!i->hw_cursor)return 0;
    if(!cursor_mapping)return "unmapped";
    if(i->cursor_offset<engine.cursor_offset || i->cursor_bytes<1024u ||
       (uint64_t)i->cursor_offset+i->cursor_bytes>(uint64_t)engine.cursor_offset+R128_PORT_TAIL_BYTES)return "offset";
    if((const volatile uint8_t *)i->cursor_image!=cursor_mapping+(i->cursor_offset-engine.cursor_offset))return "outside_page";
    return 0;
}
static void cursor_refuse(const char *why,const struct r128_port_info *i)
{
    cursor_refused=true;
    /* fx-followups7 (e500cursor N1): every refusal, also one found at upload
     * time, opens the next port of this load with Option "SWcursor", so a
     * later r128_ddx_mode reopen cannot come up with a hardware cursor while
     * sv_map hands the trap. */
    r128_ddx_software_cursor(true);
    if(!cursor_pending && cursor_refusals++<4){cursor_pending=why;cursor_pending_info=*i;cursor_restart=1;cursor_restart_hw=false;}
}
static bool cursor_guard(void)
{
    if(cursor_refused)return false;
    struct r128_port_info i;r128_ddx_info(&i);
    const char *why=cursor_mismatch(&i);
    if(why)cursor_refuse(why,&i);
    return !why;
}
/* The DDX's own cursor entries, wrapped by the checks above. */
static int (*ddx_cursor_set)(void *,const struct accel_cursor *);
static int (*ddx_cursor_move)(void *,int32_t,int32_t);
static int (*ddx_cursor_show)(void *,bool);
static unsigned (*ddx_capabilities)(void *);
static int guarded_cursor_set(void *ctx,const struct accel_cursor *c)
{ return cursor_guard()?ddx_cursor_set(ctx,c):-EOPNOTSUPP; }
static int guarded_cursor_move(void *ctx,int32_t x,int32_t y)
{ return cursor_refused?-EOPNOTSUPP:ddx_cursor_move(ctx,x,y); }
static int guarded_cursor_show(void *ctx,bool show)
{ return cursor_refused && show?-EOPNOTSUPP:ddx_cursor_show(ctx,show); }
static unsigned guarded_capabilities(void *ctx)
{ return ddx_capabilities(ctx)&(cursor_refused?~2u:~0u); }
static int sv_map(void *ctx,enum xddx_map_kind k,uint64_t phys,uint32_t bytes,void **out)
{
    (void)ctx;
    if(k==XDDX_MAP_REGISTERS && phys==xpci.bar[2] && bytes==R128_MMIO_BYTES && registers){*out=(void *)registers;return 0;}
    if(k==XDDX_MAP_FRAMEBUFFER && phys==xpci.bar0 && bytes==ddx_vram && cursor_refused){
        *out=aperture_trap_base(&trap,bytes);return *out?0:-ENOMEM;   /* Option "SWcursor": never dereferenced */
    }
    if(k==XDDX_MAP_FRAMEBUFFER && phys==xpci.bar0 && bytes==ddx_vram && cursor_mapping){
        /* Only the cursor tail is dereferenced by the native DDX profile;
         * fbScreenInit registers a frame, X pixmaps/Xv requests aren't exposed. */
        *out=(void *)((uintptr_t)cursor_mapping-engine.cursor_offset);return 0;
    }
    if(k==XDDX_MAP_VGA && phys==0xa0000 && bytes==65536 && vga_mapping){*out=vga_mapping;return 0;}
    return -ENODEV;
}
static void sv_unmap(void *ctx,enum xddx_map_kind k,void *p,uint32_t bytes)
{ (void)ctx;(void)k;(void)p;(void)bytes; }
static uint32_t sv_read(void *ctx,uint32_t off,unsigned width)
{
    (void)ctx;if(!registers || (width!=8&&width!=16&&width!=32) || off>R128_MMIO_BYTES-width/8)return UINT32_MAX;
    volatile uint8_t *p=(volatile uint8_t *)registers+off;
    return width==8?*p:width==16?*(volatile uint16_t *)p:*(volatile uint32_t *)p;
}
static void sv_write(void *ctx,uint32_t off,unsigned width,uint32_t value)
{
    (void)ctx;if(!registers || (width!=8&&width!=16&&width!=32) || off>R128_MMIO_BYTES-width/8)return;
    volatile uint8_t *p=(volatile uint8_t *)registers+off;
    if(width==8)*p=(uint8_t)value;else if(width==16)*(volatile uint16_t *)p=(uint16_t)value;else *(volatile uint32_t *)p=value;
}
static uint8_t sv_in(void *ctx,uint16_t port)
{ (void)ctx;return (ciuki_vga_color_port(port) || ciuki_vga_mono_port(port))?inb(port):255; }
static void sv_out(void *ctx,uint16_t port,uint8_t value)
{ (void)ctx;if(ciuki_vga_color_port(port) || ciuki_vga_mono_port(port))outb(port,value); }
static void sv_delay(void *ctx,unsigned us){(void)ctx;(void)hw_delay_us(us,HW_DELAY_STEP_US,0);}
static void *sv_alloc(void *ctx,size_t n){(void)ctx;return r128_arena_alloc(&arena,n);}
static void sv_free(void *ctx,void *p,size_t bytes){(void)ctx;(void)bytes;r128_arena_free(&arena,p);}
static int sv_rom(void *ctx,uint8_t *out,unsigned bytes)
{
    (void)ctx;const volatile uint8_t *rom=(const volatile uint8_t *)P2V(0xc0000);
    if(!xpci.primary || !out || bytes>65536 || rom[0]!=0x55 || rom[1]!=0xaa || !rom[2])return -ENODEV;
    unsigned size=(unsigned)rom[2]*512;
    if(size>65536)size=65536;
    unsigned pcir=rom[0x18]|(unsigned)rom[0x19]<<8;
    if(pcir<0x1c || pcir>size-0x18 || rom[pcir]!='P'||rom[pcir+1]!='C'||rom[pcir+2]!='I'||rom[pcir+3]!='R'||
       (rom[pcir+4]|(unsigned)rom[pcir+5]<<8)!=0x1002 || rom[pcir+0x0f]!=3)return -ENODEV;
    for(unsigned i=0;i<bytes;i++)out[i]=i<size?rom[i]:0;
    return 0;
}
static const struct xddx_services services={.map=sv_map,.unmap=sv_unmap,.reg_read=sv_read,.reg_write=sv_write,
    .port_in=sv_in,.port_out=sv_out,.delay_us=sv_delay,.now_us=now_us,.alloc=sv_alloc,.free=sv_free,.rom=sv_rom};
static int setup(void *ctx)
{
    (void)ctx;
    struct r128_io io={0,read_reg,write_reg,now_us,drain,access_valid};
    cursor_refused=false;r128_ddx_software_cursor(false);aperture_trap_clear_refusal(&trap);
    int e=r128_ddx_start(&engine,&xpci,&services,&active_fb,io);
    /* fx-e500cursor round 2: the port's own cursor offset after start
     * decides; an image outside the mapped tail is refused before any
     * upload and the port restarts with Option "SWcursor". */
    struct r128_port_info info;r128_ddx_info(&info);
    const char *why_cursor=e?0:cursor_mismatch(&info);
    if(why_cursor){
        cursor_refuse(why_cursor,&info);   /* also selects Option "SWcursor" */
        e=engine.ops.stop(&engine);
        if(!e)e=r128_ddx_start(&engine,&xpci,&services,&active_fb,io);
        r128_ddx_info(&info);
        cursor_restart=e;cursor_restart_hw=info.hw_cursor;
        /* fx-followups7 (e500cursor L2): a restart lost to the trap's
         * reservation names it (the record above carries the size). */
        if(e)engine.reason=aperture_trap_reason(&trap,engine.reason);
    }
    if(!e && engine.ops.cursor_set!=guarded_cursor_set){
        ddx_cursor_set=engine.ops.cursor_set;ddx_cursor_move=engine.ops.cursor_move;
        ddx_cursor_show=engine.ops.cursor_show;ddx_capabilities=engine.ops.capabilities;
        engine.ops.cursor_set=guarded_cursor_set;engine.ops.cursor_move=guarded_cursor_move;
        engine.ops.cursor_show=guarded_cursor_show;engine.ops.capabilities=guarded_capabilities;
    }
    if(engine.touched){
        resident_heap_init(&resident,&active_fb,ddx_vram>R128_PORT_TAIL_BYTES?ddx_vram-R128_PORT_TAIL_BYTES:0,8192,"rage128-resident");
        engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;engine.ops.resident_release=resident_release;engine.ops.write_rect=resident_write;
        engine_stop=engine.ops.stop;engine.ops.stop=stop_driver;}
    return e;
}
static int vga_lease(int *claim,gen_t *generation,enum res_type type,uint32_t base,uint32_t bytes)
{
    *claim=registry_claim(type,base,base+bytes,"rage128-vga",false);if(*claim<0)return *claim;
    *generation=registry_get((unsigned)*claim)->generation;return registry_activate(*claim,*generation);
}
static int acquire(const struct pci_func *p,const struct fb_device *d)
{
    active_fb=*d;
    xpci=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.primary=true,.bar0=p->bar[0]&~15u};
    xpci.bar[0]=xpci.bar0;xpci.bar[2]=p->bar[2]&~15u;xpci.bar_bytes[2]=R128_MMIO_BYTES;
    uint32_t base=p->bar[2]&~15u;
    if (register_claim>=0 || cursor_claim>=0) { engine.reason="retained_resources"; return -EIO; }
    register_claim=registry_claim(RES_MMIO,base,base+R128_MMIO_BYTES,"rage128-registers",false);
    if (register_claim<0) { engine.reason="register_claim_failed"; return -EIO; }
    register_gen=registry_get((unsigned)register_claim)->generation;
    if (registry_activate(register_claim,register_gen)) { engine.reason="register_activate_failed"; goto clean; }
    if (!register_window) register_window=vmm_reserve_mmio(R128_MMIO_BYTES);
    registers=register_window ? vmm_replace_mmio(register_window,R128_MMIO_BYTES,base,R128_MMIO_BYTES) : 0;
    if (!registers) { engine.reason="register_map_failed"; goto clean; }
    uint32_t memory=read_reg(0,R128_CONFIG_MEMSIZE);
    if (!memory || memory==UINT32_MAX || memory>0x08000000u ||
        d->size>memory || d->size>bootinfo_get()->display.vram_bytes) {
        engine.reason="invalid_vram_extent"; goto clean;
    }
    ddx_vram=memory;xpci.bar_bytes[0]=memory;
    /* A failed optional reservation disables only the cursor. Never overlap
     * the active framebuffer lease or infer memory through destructive probes. */
    uint32_t extent=memory<bootinfo_get()->display.vram_bytes ? memory : bootinfo_get()->display.vram_bytes;
    if (extent>=R128_PORT_TAIL_BYTES && safe_extent(d->phys,extent)) {
        uint32_t offset=(extent-R128_PORT_TAIL_BYTES)&~(PAGE_SIZE-1u);
        if (offset>=PAGE_ALIGN_UP(d->size)) {
            uint32_t phys=d->phys+offset;
            cursor_claim=registry_claim(RES_MMIO,phys,phys+R128_PORT_TAIL_BYTES,"rage128-cursor",false);
            if (cursor_claim>=0) {
                cursor_gen=registry_get((unsigned)cursor_claim)->generation;
                if (!registry_activate(cursor_claim,cursor_gen)) {
                    if (!cursor_window) cursor_window=vmm_reserve_mmio(R128_PORT_TAIL_BYTES);
                    cursor_mapping=cursor_window ? vmm_replace_mmio(cursor_window,R128_PORT_TAIL_BYTES,phys,R128_PORT_TAIL_BYTES) : 0;
                }
                if (!cursor_mapping) release_claim(&cursor_claim,cursor_gen);
                else engine.cursor_offset=offset;
            }
        }
    }
    if(!cursor_mapping || extent!=memory){engine.reason="ddx_tail_unavailable";goto clean;}
    if(vga_lease(&colour_claim,&colour_gen,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST) ||
       vga_lease(&mono_claim,&mono_gen,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST) ||
       vga_lease(&vga_claim,&vga_gen,RES_MMIO,0xa0000,65536)){engine.reason="vga_lease_failed";goto clean;}
    if(!vga_window)vga_window=vmm_reserve_mmio(65536);
    vga_mapping=vga_window?vmm_replace_mmio(vga_window,65536,0xa0000,65536):0;
    if(!vga_mapping){engine.reason="vga_map_failed";goto clean;}
    /* Upstream reset and engine setup run under presenter exclusion. */
    return 0;
clean:
    release_access();return -EIO;
}
static const struct accel_ops *start(const struct fb_device *d, struct vfs *unused)
{
    (void)unused;
    if (!persisted || !eligible(d)) return 0;
    const struct pci_func *p=display_driver_owner();
    if (!p || !probe(p)) return 0;
    if(acquire(p,d))return 0;
    int probed=fbdev_accel_probe(d,setup,0);
    cursor_record();   /* fx-e500cursor round 2: outside the exclusion */
    if (!probed) return &engine.ops;
    if (!engine.touched) release_access();
    return 0;
}
static const struct accel_ops *fallback(void)
{
    if (!engine.touched) { release_access(); return 0; }
    /* Explicit bounded proof, before the generic software engine can run.
     * An unsafe guard remains installed if it fails. Never replay a COPY. */
    (void)engine.ops.sync(&engine);
    return &engine.ops;
}
static void quarantine(const char *reason) { r128_quarantine(&engine,reason); }
static bool summary(bool *ready, bool *used, const char **reason)
{
    *ready=engine.active && !engine.quarantined; *used=false;
    *reason=engine.reason ? engine.reason : "pending";
    return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    out->driver=engine.touched ? CIUKI_ACCEL_DRIVER_LEGACY_NATIVE : CIUKI_ACCEL_DRIVER_NONE;
    out->quarantined=engine.quarantined;
    out->operations=engine.operations; out->idle_waits=engine.idle_waits; out->fallbacks=engine.fallbacks;
}

/* Same durable commit/close discipline as part A's existing adapter, in a
 * separate file. A nonempty or unreadable marker is never cleared on begin;
 * the legacy adapter's accel.cfg is never touched or migrated. */
static int marker_read(struct vfs *vfs, bool *retained)
{
    *retained=false;
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",ATTEMPT_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2); if (e) return e;
    struct fat_entry entry;
    e=vfs_stat(marker_table,path,&entry);
    if (!e) *retained=entry.size!=0;
    else if (e==-FS_ENOENT) e=0;
    vfs_table_close(&marker_table);
    return e;
}
static int marker_write(struct vfs *vfs, bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    if (vfs->volumes[2]->readonly) return -FS_EROFS;
    char path[80]; if (!system_settings_path(path,sizeof(path),"C:",ATTEMPT_LEAF)) return -EINVAL;
    int e=vfs_table_open(vfs,&marker_table,2); if (e) return e;
    int fd=vfs_open(marker_table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto out; }
    if (clear) e=vfs_truncate(marker_table,fd,0);
    else {
        const struct pci_func *p=display_driver_owner();
        char text[128];
        int length=ksnprintf(text,sizeof(text),"driver=rage128\npci=%04x:%04x\nattempt=1\n",
            p ? p->vendor : 0,p ? p->device : 0);
        size_t done=0;
        e=vfs_write(marker_table,fd,text,(size_t)length,&done);
        if (!e && done!=(size_t)length) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(marker_table,fd);
    int closed=vfs_close(marker_table,fd); if (!e) e=closed;
out:
    vfs_table_close(&marker_table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    const char *reason;
    if (display_accel_disabled(&reason)) { engine.reason=reason; return -EOPNOTSUPP; }
    if (blocked || engine.quarantined || engine.active) return -EIO;
    bool retained;
    int e=marker_read(vfs,&retained);
    if (!e && retained) { e=-EIO; engine.reason="previous_attempt"; }
    if (!e) e=marker_write(vfs,false);
    if (e) { blocked=true; if (!retained) engine.reason="marker_unavailable"; return e; }
    marker_vfs=vfs; persisted=true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (engine.quarantined || blocked || !engine.cpu_safe) return -EIO;
    if (!persisted) return 0; /* Already cleared by the native-only diagnostic. */
    int e=marker_write(vfs,true);
    if (!e) persisted=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{
    (void)vfs; blocked=true; /* Keep the original durable attempt intact. */
    return 0;
}
static void record(void)
{
    cursor_record();
    if (!engine.quarantined || fault_recorded) return;
    fault_recorded=true;
    int e=marker_write(marker_vfs,false);
    klog("[accel] driver=rage128 quarantined reason=%s cpu_ready=%u marker_error=%d",
        engine.reason,engine.cpu_safe,e);
}
static int cursor_test(const struct accel_ops *ops, uint64_t deadline, bool (*cancel)(void *), void *ctx)
{
    if (!ops || !(ops->capabilities(ops->ctx)&2u)) return -EOPNOTSUPP;
    struct accel_cursor transparent={0};
    int e=0;
    for (unsigned step=0;step<4 && !e;step++) {
        if (ktime_ticks()>=deadline || (cancel && cancel(ctx))) { e=ktime_ticks()>=deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) e=ops->cursor_show(ops->ctx,false);
        else if (step==1) e=ops->cursor_set(ops->ctx,&transparent);
        else if (step==2) e=ops->cursor_move(ops->ctx,-2,-4);
        else e=ops->cursor_show(ops->ctx,true);
    }
    int hidden=ops->cursor_show(ops->ctx,false);
    return e ? e : hidden;
}
static int check_begin(struct vfs *vfs, bool *retained)
{
    if (!(bootinfo_get()->flags&CBI_F_HW_CHECK) || !retained) return -EPERM;
    const char *reason;
    if (display_accel_disabled(&reason) || blocked || engine.quarantined) return -EIO;
    int e=marker_read(vfs,retained);
    if (!e && *retained) { engine.reason="previous_attempt"; return -EIO; }
    if (!e) diagnostic_vfs=vfs;
    return e;
}
static int selftest(uint64_t deadline, void (*line)(void *, const char *), void *ctx,
                    struct display_selftest_result *out)
{
    *out=(struct display_selftest_result){.first=-1};
    if (!diagnostic_vfs) return out->error=-EPERM;
    uint32_t tested=0;
    out->tried=1;
    int e=fbdev_accel_diagnostic(diagnostic_vfs,deadline,0,0,&tested);
    out->completed=1;
    out->restored=engine.cpu_safe;
    if (!e && (tested&3u)!=3u) e=-EIO;
    if (!e) { out->passed=1; out->first=0; }
    if (e==-ETIMEDOUT) out->timeouts=1;
    out->error=e;
    if (line) {
        char text[128];
        ksnprintf(text,sizeof(text),"Native-only reference: commands=%x cursor=%u cpu_ready=%u error=%d",
            tested&15u,!!(tested&DISPLAY_CHECK_CURSOR),engine.cpu_safe,e);
        line(ctx,text);
    }
    return e;
}
/* Application/DOS mode transaction: the presenter stopped the desktop
 * before begin, and owns recovery after end. Only the established legacy
 * tuples are advertised; unsupported requests stay on the VESA provider. */
static const struct pci_func *mode_gpu;
static struct fb_device mode_desktop;
static void *linear_window;
static volatile uint8_t *linear;
static uint16_t linear_mode;
static unsigned mode_strikes;
static bool mode_published;
static const struct pci_func *single_adapter(void)
{
    const struct pci_func *found=0;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++){const struct pci_func *p=pci_get(i);if(p && p->class_code==3){found=p;count++;}}
    return count==1 && probe(found)?found:0;
}
static bool mode_supported(const struct fb_device *f,uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);const struct pci_func *p=single_adapter();
    if(!m || !p || !f || !f->present || !dos_video_native_legacy(id) || mode_strikes>=3 || engine.quarantined || blocked ||
       (p->bar[0]&~15u)!=f->phys || f->size<DOS_VBE_LEGACY_BYTES)return false;
    struct xddx_layout l={m->bpp,m->bpp,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    return !r128_port_mode_valid(p->device,&l,&want,bootinfo_get()->display.vram_bytes/1024);
}
static int mode_prepare(const struct fb_device *f,uint16_t id)
{
    if(!mode_supported(f,id))return -EOPNOTSUPP;
    if(r128_ddx_leased() || linear)return -EBUSY;
    mode_gpu=single_adapter();mode_desktop=*f;
    if(!linear_window)linear_window=vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return linear_window?0:-ENOMEM;
}
static bool mode_frame_leased(void)
{
    const struct resource *r=registry_get((unsigned)mode_desktop.handle);
    return r && r->generation==mode_desktop.generation && r->state==RS_QUIESCING && r->type==RES_MMIO &&
        r->start==mode_desktop.phys && r->end-r->start>=DOS_VBE_LEGACY_BYTES;
}
static int mode_enter(uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);
    if(!m || !mode_gpu || !dos_video_native_legacy(id) || !mode_frame_leased())return -EOPNOTSUPP;
    int e=register_claim>=0?0:acquire(mode_gpu,&mode_desktop);
    if(!e){
        aperture_trap_clear_refusal(&trap);
        e=r128_ddx_mode(&xpci,&services,m->width,m->height,m->bpp,m->pitch);
        if(e && aperture_trap_refused(&trap)){
            engine.reason=APERTURE_TRAP_REASON;
            klog("[rage128] mode=%x result=%d reason=%s trap_refused=%u",id,e,engine.reason,aperture_trap_refused(&trap));
        }
    }
    if(!e){
        /* fx-e500cursor round 2: as at start; the application's mode stays,
         * without a hardware cursor. */
        struct r128_port_info info;r128_ddx_info(&info);
        const char *why_cursor=cursor_mismatch(&info);
        if(why_cursor){cursor_refuse(why_cursor,&info);cursor_record();}
    }
    if(e && e!=-EOPNOTSUPP)mode_strikes++;
    return e;
}
static int mode_begin(uint16_t id)
{
    linear_mode=0;mode_published=false;
    if(!mode_gpu || !linear_window || r128_ddx_leased())return -EBUSY;
    int e=display_fullscreen_checkpoint("native-claim",0);if(e)return e;
    e=mode_enter(id);if(e)return e;
    linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,mode_desktop.phys,DOS_VBE_LEGACY_BYTES);
    if(!linear)return -ENOMEM;
    linear_mode=id;return 0;
}
static int mode_set(uint16_t id)
{
    if(mode_published){
        /* fx-modeseam round 2: adopt only the presenter's next change lease of the frame fbdev
         * committed after this publication (fbdev_change_begin: not presented, quiescing, a new
         * claim); any other call is refused with no side effect. */
        const struct fb_device *f=fbdev_get();
        if(!f || f->present || f->phys!=mode_desktop.phys ||
           (f->handle==mode_desktop.handle && f->generation==mode_desktop.generation))return -EIO;
        struct fb_device kept=mode_desktop;
        mode_desktop.handle=f->handle;mode_desktop.generation=f->generation;
        if(!mode_frame_leased()){mode_desktop=kept;return -EIO;}
        mode_published=false;
    }
    if(!r128_ddx_leased() || mode_published)return -EIO;
    linear_mode=0;int e=mode_enter(id);
    if(!e && !linear)linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,mode_desktop.phys,DOS_VBE_LEGACY_BYTES);
    if(!e && !linear)e=-ENOMEM;
    if(!e)linear_mode=id;return e;
}
static int mode_end(void)
{
    linear_mode=0;
    if(linear)vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);linear=0;
    if(!r128_ddx_leased() && register_claim<0)return 0;
    int e=0;if(r128_ddx_leased()) {
        if(register_claim<0)e=acquire(mode_gpu,&mode_desktop);
        if(!e)e=r128_ddx_mode_end();
    }
    if(e){engine.cpu_safe=false;engine.quarantined=true;engine.reason="ddx_restore_failed";return e;}
    engine.cpu_safe=true;engine.cursor_hidden=true;release_access();
    return register_claim<0 && cursor_claim<0?0:-EIO;
}
static void mode_complete(bool recovered){if(recovered)mode_published=false;}
static int mode_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if(!linear || !data || offset>DOS_VBE_LEGACY_BYTES || bytes>DOS_VBE_LEGACY_BYTES-offset)return -EIO;
    const uint8_t *src=data;for(unsigned i=0;i<bytes;i++)linear[offset+i]=src[i];return 0;
}
static int mode_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    if(!out || !m || !linear || !mode_frame_leased())return -EOPNOTSUPP;
    uint32_t cache=0;if(!vmm_cache_alias_ok(mode_desktop.phys,DOS_VBE_LEGACY_BYTES,cache)) {
        cache=PTE_PCD|PTE_PWT;if(!vmm_cache_alias_ok(mode_desktop.phys,DOS_VBE_LEGACY_BYTES,cache))return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=mode_desktop.phys,.bytes=DOS_VBE_LEGACY_BYTES,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=linear};return 0;
}
static int mode_publish(struct fb_device *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);struct display_lfb lfb;
    if(!out || !m || m->bpp!=16 || mode_lfb(&lfb))return -EOPNOTSUPP;
    *out=(struct fb_device){.phys=lfb.physical,.size=m->pitch*m->height,.pitch=m->pitch,.width=m->width,.height=m->height,
        .bpp=m->bpp,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,.mode_id=m->number};
    vmm_revoke_mmio((void *)linear,DOS_VBE_LEGACY_BYTES);linear=0;mode_published=true;
    release_access();return register_claim<0 && cursor_claim<0?0:-EIO;
}
static const struct display_mode_provider modes={.supported=mode_supported,.prepare=mode_prepare,.begin=mode_begin,
    .write=mode_write,.end=mode_end,.complete=mode_complete,.lfb=mode_lfb,.publish=mode_publish,.indexed_dac_bits=8,.set_mode=mode_set};

/* fx-kmod K2 (KM3, KM10.5, section 11): RAGE128.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across stops: register, cursor-tail and VGA windows of the
 * engine session, the DOS full-screen window (prepare) and the Mesa platform's aperture window.
 * The settled stop revoked the aliases and released the claims; an unsettled stop is QUARANTINED
 * and never reaches exit, and the guard keeps the windows then. */
extern void rage128_mesa_module_release(void);
void rage128_module_exit(void)
{
    if (!registers && !cursor_mapping && !vga_mapping && !linear && register_claim<0 && cursor_claim<0 &&
        vga_claim<0 && colour_claim<0 && mono_claim<0) {
        resident_heap_destroy(&resident);
        if (register_window) vmm_release_mmio(register_window,R128_MMIO_BYTES);
        if (cursor_window) vmm_release_mmio(cursor_window,R128_PORT_TAIL_BYTES);
        if (vga_window) vmm_release_mmio(vga_window,65536);
        if (linear_window) vmm_release_mmio(linear_window,DOS_VBE_LEGACY_BYTES);
        register_window=cursor_window=vga_window=linear_window=0;
        aperture_trap_release(&trap);
    }
    rage128_mesa_module_release();
}
const struct display_driver rage128_driver={
    .render3d=&render_family,
    .id="rage128", .attempt_files={ATTEMPT_LEAF}, .name="ATI Rage 128 / Rage 128 Pro",
    .matches=matches,.match_count=ARRAY_SIZE(matches),.framebuffer_bar=0,
    .probe=probe,.eligible=eligible,.start=start,.fallback=fallback,.modes=&modes,
    .attempt_begin=attempt_begin,.attempt_end=attempt_end,.attempt_failed=attempt_failed,
    .record=record,.quarantine=quarantine,.summary=summary,.snapshot=snapshot,
    .check_begin=check_begin,.selftest=selftest,.cursor_test=cursor_test
};

/* Existing-owner attachment only: no second PCI/MMIO discovery or claim. */
struct r128_engine *r128_mesa_display(uint32_t generation,struct vfs **vfs,uint32_t *memory)
{
    if(!engine.active || engine.quarantined || generation!=active_fb.generation || !access_valid(NULL))return NULL;
    uint32_t n=read_reg(NULL,R128_CONFIG_MEMSIZE);
    if(!n || n==UINT32_MAX || n>bootinfo_get()->display.vram_bytes)n=bootinfo_get()->display.vram_bytes;
    if(n>32u*1024u*1024u)n=32u*1024u*1024u;
    if(cursor_mapping && n>engine.cursor_offset)n=engine.cursor_offset;
    if(vfs)*vfs=marker_vfs;if(memory)*memory=n;
    return &engine;
}

int r128_mesa_display_write_byte(unsigned reg,uint8_t value)
{
    if(!access_valid(NULL) || reg>=R128_MMIO_BYTES)return -ENODEV;
    ((volatile uint8_t *)registers)[reg]=value;return 0;
}
