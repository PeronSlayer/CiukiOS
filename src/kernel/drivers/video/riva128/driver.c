#include "../pixel_diagnostic.h"
/*
 * Copyright 1996-1997  David J. McKay
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * DAVID J. MCKAY BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 * WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
 * OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

/* Rewritten with reference from mga driver and 3.3.4 NVIDIA driver by
   Jarno Paananen <jpaana@s2.org> */

/* CiukiOS NV3 adapter and resource/marker ownership. SPDX-License-Identifier: GPL-2.0-only
 * Register-map origin: X.Org xf86-video-nv riva_setup.c, riva_driver.c,
 * 0b6619fec39fada995646fb95bb25e72d3c9a491. See README.md and the complete
 * upstream notices in third_party/xf86-video-nv-2.1.17/NOTICE.txt. */
#include "../resident_heap.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include <ciuki/cpu.h>
#include <ciuki/vga_ports.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/display.h>
#include <ciuki/swdib.h>
#include "nv3.h"
#include <ciuki/kpages.h>
#include "gl3d.h"
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"

#include "../render3d.h"
#include "../drm/drm.h"   /* fx-gpuhist round 26: drm_convert_copy */
#include "nv3_3d_drm.h"
/* fx-gpuhist round 16: the Utah-GLX NV03 client reaches the 3D session through the
 * CiukiOS DRM transport (nv3_3d_drm.c: backend, drm_driver, client authentication by the
 * display lease, copied streams and transfers), as the Savage and R300 ports do. */
static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=1, .potential_texture_size=1024,
    .backend=riva128_3d_backend
};

static struct nv3_engine engine;
static struct accel_ops ops;
static const char *reason="pending";
static bool authorized, attempted, marker_pending, blocked, reported;
static bool report_ready,report_quarantined;
static const char *report_reason;
/* Logical INSTANCE offsets select BAR1+12 MiB; all other offsets select BAR0.
 * Claim BAR0 once, but map only small UC windows for registers we actually use. */
static struct window {
    uint32_t offset, bytes;
    void *reservation;
    uint8_t *mapping;
} windows[]={
    {0,0x10000,0,0}, {0xc0000,0x1000,0,0},
    {NV3_PFB,0x2000,0,0}, {NV3_PGRAPH,0x2000,0,0},
    {0x601000,0x3000,0,0}, {0x680000,0x4000,0,0},
    {NV3_FIFO,0x10000,0,0}, {NV3_INSTANCE,NV3_INSTANCE_BYTES,0,0},
    {0xa0000,0x10000,0,0}
};
static int claims[7]={-1,-1,-1,-1,-1,-1,-1};
static gen_t generations[7];
static struct xddx_pci xpci;
static bool release_safe=true;
static const struct display_match matches[]={{0x12d2,0x0018,3,255}};
static bool probe(const struct pci_func *p)
{
    return p && p->vendor==0x12d2 && p->device==0x0018 && p->class_code==3 &&
        !p->subclass && !(p->header_type&0x7f) && (p->command&2u) &&
        !(p->command&4u) && !(p->bar[0]&7u) && !(p->bar[1]&7u) &&
        (p->bar[0]&~15u) && (p->bar[1]&~15u);
}
static bool extent(uint32_t base,uint32_t bytes)
{
    uint64_t end=(uint64_t)base+bytes;
    if (base<0x100000 || end>UINT32_MAX) return false;
    if (base<bootinfo_get()->kernel_end && end>bootinfo_get()->kernel_start) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *e=&bootinfo_get()->e820[i];
        if (e->type==CBI_E820_RAM && base<e->base+e->length && end>e->base) return false;
    }
    return true;
}
static const struct pci_func *eligible_owner(const struct fb_device *fb)
{
    const char *disabled;
    if (display_accel_disabled(&disabled)) { reason=disabled; return 0; }
    if (engine.quarantined || blocked) { reason=engine.reason ? engine.reason : "attempt_blocked"; return 0; }
    const struct pci_func *p=0;
    const struct display_driver *const table[]={&riva128_driver};
    if (display_driver_select(fb,table,1,&p)!=&riva128_driver) { reason="framebuffer_owner"; return 0; }
    if (!nv3_mode_supported(fb)) { reason="unsupported_mode"; return 0; }
    uint32_t a=p->bar[0]&~15u,b=p->bar[1]&~15u;
    if ((a&0xfffu) || (b&0x7fffffu) || !extent(a,0x1000000) || !extent(b,0x1000000) ||
        ((uint64_t)a<b+0x1000000ull && (uint64_t)b<a+0x1000000ull)) {
        reason="invalid_aperture"; return 0;
    }
    return p;
}
static bool eligible(const struct fb_device *fb) { return eligible_owner(fb)!=0; }
static volatile uint8_t *address(uint32_t offset,unsigned bytes)
{
    for (unsigned i=0;i<ARRAY_SIZE(windows);i++) {
        const struct window *w=&windows[i];
        if (w->mapping && offset>=w->offset && offset-w->offset<=w->bytes-bytes)
            return w->mapping+(offset-w->offset);
    }
    return 0;
}
static uint32_t read32(void *ctx,uint32_t reg)
{ (void)ctx; volatile uint8_t *p=address(reg,4); return p ? *(volatile uint32_t *)p : UINT32_MAX; }
static void write32(void *ctx,uint32_t reg,uint32_t value)
{ (void)ctx; volatile uint8_t *p=address(reg,4); if (p) *(volatile uint32_t *)p=value; }
static uint16_t read16(void *ctx,uint32_t reg)
{ (void)ctx; volatile uint8_t *p=address(reg,2); return p ? *(volatile uint16_t *)p : UINT16_MAX; }
static uint8_t read8(void *ctx,uint32_t reg)
{ (void)ctx; volatile uint8_t *p=address(reg,1); return p ? *p : UINT8_MAX; }
static void write8(void *ctx,uint32_t reg,uint8_t value)
{ (void)ctx; volatile uint8_t *p=address(reg,1); if (p) *p=value; }
static uint64_t now_us(void *ctx)
{
    (void)ctx;
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks()*1000u;
    uint64_t t=ktime_cycles();
    return t/ktime_tsc_per_ms()*1000u + t%ktime_tsc_per_ms()*1000u/ktime_tsc_per_ms();
}
static int delay_us(void *ctx,uint32_t us) { (void)ctx; return udelay(us); }
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static uint8_t port_in(void *ctx,uint16_t p) { (void)ctx; return ciuki_vga_port(p) ? inb(p) : 0xff; }
static void port_out(void *ctx,uint16_t p,uint8_t v) { (void)ctx; if(ciuki_vga_port(p))outb(p,v); }
static struct nv3_io io={.read32=read32,.write32=write32,.read16=read16,.read8=read8,.write8=write8,
    .now_us=now_us,.delay_us=delay_us,.drain=drain,.pci=&xpci,.port_in=port_in,.port_out=port_out};
static const struct nv3_io *transport=&io;
static void unmap(void)
{
    for (unsigned i=0;i<ARRAY_SIZE(windows);i++) if (windows[i].mapping) {
        vmm_revoke_mmio(windows[i].mapping,windows[i].bytes);
        windows[i].mapping=0;
    }
}
static bool idle_proof(int handle,gen_t generation)
{ (void)handle; (void)generation; return release_safe; }
static int release(void)
{
    if (!release_safe) return -EIO;
    unmap();
    int error=0;
    for (unsigned i=0;i<ARRAY_SIZE(claims);i++) if (claims[i]>=0) {
        const struct resource *r=registry_get(claims[i]);
        int e=r && r->generation==generations[i] && r->state==RS_CLAIMED ? 0 :
            registry_quiesce(claims[i],generations[i],idle_proof);
        if (!e) e=registry_release(claims[i],generations[i]);
        if (e) error=e; else claims[i]=-1;
    }
    return error;
}
static int claim_kind(unsigned index,enum res_type kind,uint32_t base,uint32_t bytes,const char *owner)
{
    claims[index]=registry_claim(kind,base,base+bytes,owner,false);
    if (claims[index]<0) return -EBUSY;
    const struct resource *r=registry_get((unsigned)claims[index]);
    if (!r) return -EIO;
    generations[index]=r->generation;
    return registry_activate(claims[index],generations[index]);
}
static int claim(unsigned index,uint32_t base,uint32_t bytes,const char *owner)
{ return claim_kind(index,RES_MMIO,base,bytes,owner); }
static bool map_window(struct window *w,uint32_t phys)
{
    if (!w->reservation) w->reservation=vmm_reserve_mmio(w->bytes);
    w->mapping=w->reservation ? vmm_replace_mmio(w->reservation,w->bytes,phys,w->bytes) : 0;
    return w->mapping!=0;
}

/* ---- Utah-GLX 3D session (fx-gpuhist round 15) --------------------------
 * One trusted client (the X server), the verifier/executor of
 * nv3_3d_owner.c, under the display reservation the caller holds. The 2D
 * owner stays the mode/cursor owner; every 2D engine entry first ends the 3D
 * session (revoke the CPU view, idle proof, 2D objects back), so the two
 * writers never overlap. */
#define GL3D_CLAIM 6
/* The 33 KiB immovable record is a NORMAL page run taken at attempt_begin and given back at
 * attempt_end (fx-bootmap: no 16 KiB image storage in a driver unit); the generation floor
 * survives it so a stale client token can never match a later session. */
static struct nv3_3d_owner *gl3d_rec;
static unsigned gl3d_floor;
#define gl3d_state() (gl3d_rec ? gl3d_rec->state : NV3_3D_CLOSED)
static struct riva128_3d_client gl3d_client;
static bool gl3d_view_revoked,gl3d_marker;
static const struct riva128_3d_client *gl3d_copy_scope;
/* The kernel's own CPU view of the leased VRAM (texture and plane transfers of the DRM
 * client: the client has no mapping at all). One reserved window, taken at the first
 * open and kept (riva128_module_exit returns it); the alias exists only while a session
 * is open and is revoked before the claim ends. */
#define GL3D_WINDOW_BYTES (8u<<20)
static void *gl3d_window;
static volatile uint8_t *gl3d_view;
static struct vfs *gl3d_vfs;
static struct task *gl3d_entering;
static void quarantine(const char *why);
static int marker(struct vfs *vfs,bool clear,bool *previous);
int riva128_3d_active(void) { return gl3d_state()!=NV3_3D_CLOSED; }
/* The same retained I/O services the 2D engine uses (transport). */
static uint16_t gl3d_read16(void *ctx,uint32_t off){(void)ctx;return transport->read16(transport->ctx,off);}
static void gl3d_write32(void *ctx,uint32_t off,uint32_t v){(void)ctx;transport->write32(transport->ctx,off,v);}
static uint64_t gl3d_now(void *ctx){(void)ctx;return transport->now_us(transport->ctx);}
static int gl3d_idle(void *ctx)
{
    (void)ctx;
    int e=engine.ops.sync ? engine.ops.sync(&engine) : -EIO;
    /* A quarantined engine stays quarantined, but a fresh idle proof is what lets the
     * session end (the same rule as the 2D owner's stop). */
    return e ? e : engine.cpu_safe ? 0 : -EIO;
}
static int gl3d_copy(void *ctx,void *kernel,const void *client,unsigned bytes)
{
    (void)ctx;
    return gl3d_copy_scope && gl3d_copy_scope->copy_from ? gl3d_copy_scope->copy_from(gl3d_copy_scope->ctx,kernel,client,bytes) : -EFAULT;
}
static int gl3d_reset_graphics(void *ctx)
{
    (void)ctx;
    int e=engine.port ? riva_port_reset_graphics(engine.port) : -EIO;
    /* The DDX wrote FIFO registers (the engine marked the CPU unsafe): the engine's own
     * idle proof makes it safe again. */
    return e ? e : gl3d_idle(0);
}
static void gl3d_quarantine(void *ctx,const char *why){(void)ctx;quarantine(why);}
/* The claim covers VRAM the 3D executor wrote: it may be released once the engine drained. */
static bool gl3d_idle_proof(int handle,gen_t generation)
{ (void)handle; (void)generation; return engine.cpu_safe; }
static int gl3d_map_view(uint32_t frame,uint32_t bytes)
{
    /* The window is reserved address space; the alias is made per session. The same
     * write-combined type as the scanout alias when the framebuffer range covers the
     * whole leased VRAM, else one uniform uncached alias when no mixed-type alias of
     * those pages exists; otherwise the session is refused (hardware item, ledger). */
    uint32_t span=(bytes+4095u)&~4095u;
    if (!bytes || span>GL3D_WINDOW_BYTES) return -EOPNOTSUPP;
    if (!gl3d_window) gl3d_window=vmm_reserve_mmio(GL3D_WINDOW_BYTES);
    if (!gl3d_window) return -ENOMEM;
    void *p=vmm_alias_write_combined(gl3d_window,GL3D_WINDOW_BYTES,frame,span);
    if (!p && vmm_cache_alias_ok(frame,span,PTE_PCD|PTE_PWT))
        p=vmm_replace_mmio(gl3d_window,GL3D_WINDOW_BYTES,frame,span);
    if (!p) return -EOPNOTSUPP;
    gl3d_view=p;
    return 0;
}
static void gl3d_unmap_view(void)
{
    if (!gl3d_view) return;
    vmm_revoke_mmio((void *)gl3d_view,GL3D_WINDOW_BYTES);
    gl3d_view=0;
}
static int gl3d_end(void)
{
    if (gl3d_state()==NV3_3D_CLOSED) return 0;
    if (!gl3d_view_revoked) {
        int e=gl3d_client.revoke_view ? gl3d_client.revoke_view(gl3d_client.ctx) : -EIO;
        if (e) return e<0 ? e : -EIO;
        gl3d_view_revoked=true;
    }
    int e=nv3_3d_owner_revoke(gl3d_rec);
    if (!e) e=nv3_3d_owner_restore2d(gl3d_rec);
    if (!e) e=nv3_3d_owner_close(gl3d_rec);
    if (e) return e;
    gl3d_unmap_view(); /* the idle proof is done: no CPU alias of the claimed range survives */
    if (claims[GL3D_CLAIM]>=0) {
        const struct resource *r=registry_get(claims[GL3D_CLAIM]);
        int c=r && r->generation==generations[GL3D_CLAIM] && r->state==RS_CLAIMED ? 0 :
            registry_quiesce(claims[GL3D_CLAIM],generations[GL3D_CLAIM],gl3d_idle_proof);
        if (!c) c=registry_release(claims[GL3D_CLAIM],generations[GL3D_CLAIM]);
        if (c) return c;
        claims[GL3D_CLAIM]=-1;
    }
    gl3d_view_revoked=false;
    gl3d_client=(struct riva128_3d_client){0};
    return 0;
}
/* The session carries the same durable attempt marker as the 2D owner (a hang of
 * the chip in a stream must not be retried by the next boot). File I/O never
 * runs under the display reservation, so the marker has its own steps, as
 * attempt_begin/attempt_end have: begin before open, end after the session was
 * handed back. A marker that cannot be cleared stays (the next boot does not
 * retry). */
int riva128_3d_attempt_begin(struct vfs *vfs)
{
    if (!vfs || gl3d_marker || marker_pending || gl3d_state()!=NV3_3D_CLOSED) return -EBUSY;
    if (!engine.port || !engine.active || engine.quarantined || blocked || attempted==false) return -EOPNOTSUPP;
    bool previous=false;
    int e=marker(vfs,false,&previous);
    if (e || previous) { blocked=true; reason=previous ? "previous_attempt" : "marker_unavailable"; return e ? e : -EIO; }
    gl3d_rec=kpages_alloc(sizeof(*gl3d_rec));
    if (!gl3d_rec) { bool cleared=false; (void)marker(vfs,true,&cleared); return -ENOMEM; }
    gl3d_rec->last_generation=gl3d_floor;
    marker_pending=gl3d_marker=true;
    return 0;
}
int riva128_3d_attempt_end(struct vfs *vfs)
{
    if (!gl3d_marker) return 0;
    if (gl3d_state()!=NV3_3D_CLOSED) return -EBUSY;
    bool previous=false;
    int e=marker(vfs,true,&previous);
    if (e) return e;
    gl3d_marker=marker_pending=false;
    if (gl3d_rec) { gl3d_floor=gl3d_rec->last_generation; kpages_free(gl3d_rec,sizeof(*gl3d_rec)); gl3d_rec=0; }
    return 0;
}
int riva128_3d_open(unsigned process,const struct riva128_3d_client *client,struct riva128_3d_lease *out)
{
    struct nv3_3d_layout layout;
    const struct fb_device *fb=&engine.fb;
    if (!process || !client || !client->copy_from || !client->revoke_view || !out) return -EINVAL;
    if (gl3d_state()!=NV3_3D_CLOSED || claims[GL3D_CLAIM]>=0) return -EBUSY;
    if (!gl3d_marker) return -EPERM; /* riva128_3d_attempt_begin first */
    if (!engine.port || !engine.active || engine.quarantined || !engine.cpu_safe || engine.mode_lease ||
        blocked || xpci.vendor!=0x12d2) return -EOPNOTSUPP;
    if (fb->bpp!=16 || !nv3_mode_supported(fb)) return -EOPNOTSUPP;
    uint32_t frame=xpci.bar[1], ram=engine.ram_bytes;
    if (fb->phys<frame) return -EOPNOTSUPP;
    int e=nv3_3d_plan(fb->width,fb->height,15,fb->pitch,fb->phys-frame,ram,&layout);
    if (e) return e;
    /* The engine must be idle and the 2D objects known before the client's
     * first stream; the 3D owner takes the engine from here. */
    e=gl3d_idle(0);
    if (e) return e;
    /* fx-gpuedges E1: the claim covers every plane of the session, back and depth
     * included, from the first page past the visible frame (below it nothing is
     * claimed twice), as the ViRGE and Trident views claim theirs. Before, it began
     * after the depth surface: a 2D heap planned while a windowed session was open
     * (the desktop keeps drawing) found [frame, texture) unclaimed and took the
     * back and depth planes. */
    uint32_t end=(fb->size+4095u)&~4095u;
    if (end<(layout.back&~4095u)) end=layout.back&~4095u;
    if (end>=layout.usable_bytes) return -ENOSPC;
    if (claim(GL3D_CLAIM,frame+end,layout.usable_bytes-end,"riva128-3d-vram")) return -EBUSY;
    struct nv3_3d_owner_ops ops={.ctx=0,.io={.ctx=0,.read16=gl3d_read16,.write32=gl3d_write32,.now_us=gl3d_now,.idle=gl3d_idle},
        .copy_from=gl3d_copy,.reset_graphics=gl3d_reset_graphics,.quarantine=gl3d_quarantine};
    unsigned generation=0;
    e=gl3d_map_view(frame,layout.usable_bytes);
    if (!e) e=nv3_3d_owner_open(gl3d_rec,&layout,&ops,process,&generation);
    if (e) {
        gl3d_unmap_view();
        const struct resource *r=registry_get(claims[GL3D_CLAIM]);
        if (r && !registry_quiesce(claims[GL3D_CLAIM],generations[GL3D_CLAIM],gl3d_idle_proof) &&
            !registry_release(claims[GL3D_CLAIM],generations[GL3D_CLAIM])) claims[GL3D_CLAIM]=-1;
        return e;
    }
    gl3d_client=*client; gl3d_view_revoked=false;
    out->physical=frame; out->bytes=layout.usable_bytes; out->generation=generation;
    nv3_3d_client_view(&layout,&out->view);
    return 0;
}
int riva128_3d_submit(unsigned process,unsigned generation,const void *pairs,unsigned count)
{
    if (gl3d_state()!=NV3_3D_OPEN || engine.quarantined || !engine.active) return gl3d_state()==NV3_3D_OPEN ? -EIO : -ESTALE;
    gl3d_copy_scope=&gl3d_client;
    int e=nv3_3d_owner_submit(gl3d_rec,process,generation,pairs,count);
    gl3d_copy_scope=0;
    return e;
}
int riva128_3d_close(unsigned process,unsigned generation)
{
    if (gl3d_state()==NV3_3D_CLOSED) return 0;
    if (process!=gl3d_rec->client || (gl3d_rec->generation && generation!=gl3d_rec->generation)) return -EPERM;
    return gl3d_end();
}
/* ---- the DRM client's entries (nv3_3d_drm.c) -------------------------- */
int riva128_3d_query(struct nv3_3d_layout *out)
{
    const struct fb_device *fb=&engine.fb;
    if (!out) return -EINVAL;
    if (!engine.port || !engine.active || engine.quarantined || engine.mode_lease || blocked ||
        xpci.vendor!=0x12d2) return -EOPNOTSUPP;
    if (fb->bpp!=16 || !nv3_mode_supported(fb)) return -EOPNOTSUPP;
    uint32_t frame=xpci.bar[1];
    if (fb->phys<frame) return -EOPNOTSUPP;
    return nv3_3d_plan(fb->width,fb->height,15,fb->pitch,fb->phys-frame,engine.ram_bytes,out);
}
bool riva128_3d_available(uint32_t generation)
{
    return generation && generation==engine.fb.generation && engine.active && !engine.quarantined &&
        !engine.mode_lease && !blocked && engine.fb.bpp==16;
}
void riva128_3d_bound_vfs(struct vfs **out) { *out=gl3d_vfs; }
/* The presenter section of a request that runs in the caller's thread (a DRM
 * CONTROL or transfer): the same exclusive drawing claim a render3d job takes.
 * Entering proves the engine idle through the 2D owner's sync, which is the
 * one 2D entry that must not end the session of the task entering. */
int riva128_3d_enter(uint32_t generation)
{
    gl3d_entering=task_current();
    int e=fbdev_render3d_enter(generation);
    gl3d_entering=0;
    return e;
}
void riva128_3d_leave(void) { fbdev_render3d_leave(); }
/* Bounded CPU copy between the caller's kernel buffer and the leased VRAM, inside a
 * section. region is a CIUKI_DRM_* plane; offsets are plane relative. */
int riva128_3d_transfer(unsigned process,unsigned generation,unsigned region,unsigned offset,
                        void *buffer,unsigned bytes,bool write)
{
    const struct nv3_3d_layout *l;
    unsigned base,extent;
    if (gl3d_state()!=NV3_3D_OPEN || !gl3d_view) return -ESTALE;
    if (process!=gl3d_rec->client || generation!=gl3d_rec->generation) return -EPERM;
    if (engine.quarantined || !engine.active || gl3d_rec->quarantined) return -EIO;
    l=&gl3d_rec->layout;
    /* a windowed session never reads or writes the screen plane through the CPU view: those pixels are the
     * desktop's and other windows' (Round 19) */
    if (region==2 && gl3d_rec->binding.clip.active) return -EPERM;
    switch (region) {
    case 1: base=l->texture; extent=l->texture_bytes; break;            /* CIUKI_DRM_TEXTURE */
    case 2: base=l->front; extent=l->pitch*l->height; break;            /* CIUKI_DRM_FRONT */
    case 3: base=l->back; extent=l->pitch*l->height; break;             /* CIUKI_DRM_BACK */
    case 4: base=l->depth; extent=l->pitch*l->height; break;            /* CIUKI_DRM_DEPTH */
    default: return -EINVAL;
    }
    if (!buffer || !bytes || offset>extent || bytes>extent-offset) return -EINVAL;
    if (base>l->usable_bytes || extent>l->usable_bytes-base) return -EIO;
    volatile uint8_t *view=gl3d_view+base+offset;
    uint8_t *data=buffer;
    if (write) { for (unsigned i=0;i<bytes;i++) view[i]=data[i]; framebuffer_write_drain(); }
    else for (unsigned i=0;i<bytes;i++) data[i]=view[i];
    return 0;
}
/* Round 19: windowed client entries (gl3d.h). */
int riva128_3d_window_clip(unsigned process,unsigned generation,const int32_t (*boxes)[4],unsigned count)
{
    if (gl3d_state()!=NV3_3D_OPEN) return -ESTALE;
    if (process!=gl3d_rec->client || generation!=gl3d_rec->generation) return -EPERM;
    return nv3_3d_owner_set_window(gl3d_rec,boxes,count);
}
int riva128_3d_present_window(unsigned process,unsigned generation,const int32_t (*boxes)[4],unsigned count,
                              int32_t origin_x,int32_t origin_y)
{
    if (gl3d_state()!=NV3_3D_OPEN || engine.quarantined || !engine.active) return gl3d_state()==NV3_3D_OPEN ? -EIO : -ESTALE;
    return nv3_3d_owner_present_window(gl3d_rec,process,generation,boxes,count,origin_x,origin_y);
}
/* fx-gpuhist round 26 (lead decision 2): the window's x1r5g5b5 back plane on a r5g6b5 desktop (mode:
 * DRM_CONVERT_1555_TO_0565; the reverse when the frame is read as 5:6:5): in place of the engine's blit per box
 * (riva128_3d_present_window) the engine is proved idle (gl3d_idle: engine.ops.sync, the same barrier as the
 * client's glFinish and every stream's end) and the CPU reads the back plane once through the kernel's own view of
 * the leased VRAM (gl3d_view, as riva128_3d_transfer) while drm_convert_copy writes the screen once, never
 * reading it. rect = {box - origin, box} as the engine's blit source and destination. Inside a section; errors as
 * riva128_3d_present_window's (the idle proof failing is the engine's quarantine, -EIO). */
int riva128_3d_present_convert(unsigned process,unsigned generation,const int32_t (*boxes)[4],unsigned count,
                               int32_t origin_x,int32_t origin_y,const struct fb_device *fb,unsigned mode)
{
    const struct nv3_3d_layout *l;
    uint32_t rect[GPUHIST_CLIP_BOXES][6];
    int e;
    if (gl3d_state()!=NV3_3D_OPEN || !gl3d_view) return gl3d_state()==NV3_3D_OPEN ? -EIO : -ESTALE;
    if (engine.quarantined || !engine.active || gl3d_rec->quarantined) return -EIO;
    if (process!=gl3d_rec->client || generation!=gl3d_rec->generation) return -EPERM;
    if ((count && !boxes) || count>GPUHIST_CLIP_BOXES) return -EINVAL;
    if (!count) return 0;   /* nothing visible: nothing to copy */
    l=&gl3d_rec->layout;
    if ((l->bpp!=15 && l->bpp!=16) || l->back>l->usable_bytes || l->pitch*l->height>l->usable_bytes-l->back) return -EIO;
    for (unsigned i=0;i<count;i++) {
        int64_t sx=(int64_t)boxes[i][0]-origin_x, sy=(int64_t)boxes[i][1]-origin_y;
        if (boxes[i][0]<0 || boxes[i][1]<0 || boxes[i][2]<=boxes[i][0] || boxes[i][3]<=boxes[i][1] ||
            (uint32_t)boxes[i][2]>l->width || (uint32_t)boxes[i][3]>l->height || sx<0 || sy<0 ||
            sx+(boxes[i][2]-boxes[i][0])>(int64_t)l->width || sy+(boxes[i][3]-boxes[i][1])>(int64_t)l->height) return -EINVAL;
        rect[i][0]=(uint32_t)sx; rect[i][1]=(uint32_t)sy; rect[i][2]=(uint32_t)boxes[i][0]; rect[i][3]=(uint32_t)boxes[i][1];
        rect[i][4]=(uint32_t)(boxes[i][2]-boxes[i][0]); rect[i][5]=(uint32_t)(boxes[i][3]-boxes[i][1]);
    }
    e=gl3d_idle(0);
    if (e) { quarantine("convert_idle_failed"); return -EIO; }
    return drm_convert_copy(fb,gl3d_view+l->back,l->pitch,(uint64_t)l->pitch*l->height,(const uint32_t (*)[6])rect,count,mode);
}
int riva128_3d_handback2d(unsigned process,unsigned generation)
{
    if (gl3d_state()!=NV3_3D_OPEN || engine.quarantined || !engine.active) return gl3d_state()==NV3_3D_OPEN ? -EIO : -ESTALE;
    return nv3_3d_owner_handback2d(gl3d_rec,process,generation);
}
/* A proof that everything the client submitted completed (its own streams already end in
 * an idle proof; this is the explicit barrier of the client's glFinish). */
int riva128_3d_idle(unsigned process,unsigned generation)
{
    if (gl3d_state()!=NV3_3D_OPEN) return -ESTALE;
    if (process!=gl3d_rec->client || generation!=gl3d_rec->generation) return -EPERM;
    return gl3d_idle(0);
}
/* attempt_retire (display_driver.h): the stale runtime marker of a session that a mode
 * change or a client's death closed while the presenter was held (no file I/O there).
 * A quarantined engine keeps it: that is a cold retained attempt. */
static int riva128_attempt_retire(struct vfs *vfs)
{
    if (!gl3d_marker || gl3d_state()!=NV3_3D_CLOSED) return 0;
    if (engine.quarantined || blocked) return 0;
    return riva128_3d_attempt_end(vfs);
}
/* 2D entry: a 3D session never overlaps the 2D engine. The owner's stop ends any session (gl3d_yield); a
 * windowed session (round 19: the desktop keeps drawing around its window) is not ended by the desktop's own 2D
 * operations: every one of its requests ended by giving the 2D objects back (nv3_3d_owner_handback2d) and
 * left the engine idle, and the verifier assumes nothing about the hardware between requests. */
static bool gl3d_windowed(void){return gl3d_state()==NV3_3D_OPEN && gl3d_rec->binding.clip.active;}
static int gl3d_yield(void){return gl3d_state()==NV3_3D_CLOSED ? 0 : gl3d_end();}
static int gl3d_yield_2d(void){return gl3d_windowed() ? 0 : gl3d_yield();}
static struct resident_heap resident;
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    struct nv3_engine *s=ctx;if(first)*first=0;
    if(!s->active || s->quarantined)return 0;
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && nv3_resident_rows(s,begin,end))return 0;
    if(first)*first=begin;return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    uint32_t begin=0;if(!resident_rows(ctx,&begin))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
static int resident_write(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct nv3_engine *s=ctx;uint32_t first=0;
    if(!resident_rows(s,&first) || !clip || !resident_heap_band(&resident,clip->y,clip->height,0))return -EOPNOTSUPP;
    int e=s->ops.sync(s);if(e)return e;if(!s->cpu_safe)return -EIO;
    return resident_heap_write(&resident,dst,clip,rows,stride,s->fb.bpp/8u);
}
static int resident_release(void *ctx)
{
    struct nv3_engine *s=ctx;
    if(!resident_heap_live(&resident))return resident_heap_release(&resident,s->cpu_safe);
    int e=s->ops.sync(s);
    if(!e && s->resident_scanout)e=s->ops.flip(s,0,true);
    if(!e)e=nv3_resident_rows(s,0,0);
    if(e)return e;
    s->resident_scanout=false;
    return resident_heap_release(&resident,true);
}

static int adapter_stop(void *ctx)
{
    struct nv3_engine *s=ctx;
    /* The DRM client (if any) ends as its CLOSE ends it, then the service closes; the
     * session and its claim then end with the 2D owner's stop (nv3_3d_drm.c). */
    int d=riva128_3d_drm_stop();
    if (d) { quarantine("gl3d_drm_stop_failed"); return d; }
    int y=gl3d_yield();
    if (y) { quarantine("gl3d_handback_failed"); return y; }
    int e=resident_release(ctx);if(e)return e;
    e=s->touched ? s->ops.stop(ctx) : 0;
    if (e) return e;
    release_safe=s->cpu_safe;
    /* From here the writer is proved stopped. An access-lease bookkeeping
     * failure must not turn a revoked mapping into an unsafe register poll. */
    s->touched=false; s->configured=false;
    e=release();
    if (e) { blocked=true; s->quarantined=true; s->reason=reason="resource_release_failed"; }
    else if (!s->quarantined) attempted=false;
    return e;
}
static int adapter_sync(void *ctx)
{
    int y=gl3d_entering && gl3d_entering==task_current() ? 0 : gl3d_yield_2d();
    if (y) return y;
    return engine.touched ? engine.ops.sync(ctx) : engine.cpu_safe ? 0 : -EIO;
}
static int adapter_fill(void *ctx,const struct fb_rect *r,uint32_t c)
{ int y=gl3d_yield_2d(); return y ? y : engine.ops.fill_rect(ctx,r,c); }
static int adapter_copy(void *ctx,const struct fb_rect *r,int32_t dx,int32_t dy)
{ int y=gl3d_yield_2d(); return y ? y : engine.ops.copy_rect(ctx,r,dx,dy); }
static int adapter_pattern(void *ctx,const struct fb_rect *r,const uint8_t *p,uint32_t fg,uint32_t bg)
{ int y=gl3d_yield_2d(); return y ? y : engine.ops.pattern_rect(ctx,r,p,fg,bg); }
static bool adapter_cpu_ready(void *ctx)
{ return (gl3d_state()==NV3_3D_CLOSED || gl3d_windowed()) && (!engine.ops.cpu_ready || engine.ops.cpu_ready(ctx)); }
static int adapter_cursor_show(void *ctx,bool visible)
{ return engine.touched ? engine.ops.cursor_show(ctx,visible) : visible ? -EIO : 0; }
static const struct accel_ops *fallback(void)
{
    if (!engine.touched) {
        engine.cpu_safe=true;
        release_safe=true;
        if (!release()) return 0;
        blocked=true; reason="resource_release_failed";
        return 0; /* No writer was submitted; CPU remains safe. */
    }
    /* Quarantine is sticky, but idle proof can later make CPU fallback safe.
     * Keep the ops until stop releases the mappings and claims. */
    if (engine.ops.sync) (void)engine.ops.sync(&engine);
    return &ops;
}
static void quarantine(const char *why)
{
    blocked=true; reason=why;
    if (engine.touched) nv3_engine_quarantine(&engine,why);
    else { engine.active=false; engine.quarantined=true; engine.reason=why; }
}
/* Saves/restores under the presenter's exclusive drawing claim. This is a
 * native-only comparison: the fake/real device, never swdib, writes scanout. */
static int activation_check(void *ctx)
{
    const struct fb_device *fb=ctx;
    uint32_t ram=bootinfo_get()->display.vram_bytes;
    if (ram<0x8000u || fb->size>ram-0x8000u) {
        reason="vram_mismatch"; return -EOPNOTSUPP;
    }
    uint32_t base=fb->phys+ram-0x8000u;
    if (claims[2]<0 && claim(2,base,0x8000,"riva128-reserved")) { reason="vram_claim_failed"; return -EOPNOTSUPP; }
    int e=engine.mode_lease ? nv3_engine_resume(&engine,fb) : nv3_engine_init(&engine,transport,fb,ram);
    if (engine.ops.sync) {
        resident_heap_init(&resident,fb,ram-0x8000u,2048,"riva128-resident");
        engine.ops.offscreen=resident_rows;engine.ops.offscreen_cpu=resident_cpu;engine.ops.resident_release=resident_release;engine.ops.write_rect=resident_write;
        ops=engine.ops; ops.stop=adapter_stop; ops.sync=adapter_sync;
        ops.cursor_show=adapter_cursor_show;
        ops.fill_rect=adapter_fill; ops.copy_rect=adapter_copy; ops.pattern_rect=adapter_pattern;
        ops.cpu_ready=adapter_cpu_ready;
    }
    if (e) { reason=engine.quarantined ? engine.reason : "scanout_refused"; return e; }
    release_safe=false;
    uint8_t saved[16*16*4],reference[16*16*4];
    struct fb_device ref=*fb;
    unsigned row_bytes=16*(fb->bpp/8);
    ref.width=ref.height=16; ref.pitch=row_bytes; ref.size=16*row_bytes; ref.mapped=reference;
    for (unsigned y=0;y<16;y++) memcpy(saved+y*row_bytes,fb->mapped+y*fb->pitch,row_bytes);
    memcpy(reference,saved,ref.size);
    struct fb_rect block={0,0,16,16},seed={0,0,4,4},source={0,0,12,12};
    const uint8_t p[8]={0x81,0x62,0x24,0x18,0xc3,0xa5,0x42,0x99};
    uint32_t a=swdib_pack(fb,0x36a5e7),b=swdib_pack(fb,0xcb7123);
    for (unsigned step=0;step<4 && !e;step++) {
        framebuffer_write_drain();
        if (!step) {
            swdib_fill(&ref,&block,a); swdib_fill(&ref,&seed,b);
            e=engine.ops.fill_rect(&engine,&block,a);
            if (!e) e=engine.ops.fill_rect(&engine,&seed,b);
        } else if (step==1 || step==2) {
            int dst=step==1 ? 4 : 0;
            source.x=source.y=step==2 ? 4 : 0;
            swdib_copy(&ref,&source,dst,dst);
            e=engine.ops.copy_rect(&engine,&source,dst,dst);
        } else {
            swdib_pattern(&ref,&block,p,a,b);
            e=engine.ops.pattern_rect(&engine,&block,p,a,b);
        }
        if (!e) e=engine.ops.sync(&engine);
        if (!e && !engine.cpu_safe) e=-EIO;
        for (unsigned y=0;y<16 && !e;y++)
            if (memcmp(reference+y*row_bytes,fb->mapped+y*fb->pitch,row_bytes)) video_pixel_mismatch();
    }
    if (!e && (engine.ops.capabilities(&engine)&2u))
        e=nv3_engine_cursor_test(&engine,transport->now_us(transport->ctx)+NV3_WAIT_US,0,0);
    if (!engine.ops.sync(&engine) && engine.cpu_safe) {
        for (unsigned y=0;y<16;y++) memcpy(fb->mapped+y*fb->pitch,saved+y*row_bytes,row_bytes);
        framebuffer_write_drain();
    } else e=-EIO;
    if (e) quarantine("native_comparison_failed");
    return e;
}
static int acquire(const struct pci_func *p)
{
    if (claims[0]>=0) return registry_valid(claims[0],generations[0]) ? 0 : -EIO;
    uint32_t reg=p->bar[0]&~15u,frame=p->bar[1]&~15u;
    release_safe=true;
    if (claim(0,reg,0x1000000,"riva128-registers") ||
        claim(1,frame+0xc00000,NV3_INSTANCE_BYTES,"riva128-instance") ||
        claim(3,0xa0000,0x10000,"riva128-vga") ||
        claim_kind(4,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST,"riva128-color") ||
        claim_kind(5,RES_PORT,CIUKI_VGA_MONO_FIRST,CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST,"riva128-mono")) {
        reason="register_claim_failed"; (void)release(); return -EBUSY;
    }
    for (unsigned i=0;i<ARRAY_SIZE(windows);i++) {
        struct window *w=&windows[i];
        uint32_t physical=w->offset==0xa0000 ? 0xa0000 : (w->offset==NV3_INSTANCE ? frame : reg)+w->offset;
        if (!map_window(w,physical)) { reason="register_map_failed"; (void)release(); return -ENOMEM; }
    }
    xpci=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,.bar0=reg,.primary=true,
        .bar={reg,frame},.bar_bytes={0x1000000,0x1000000}};
    io.vga=windows[ARRAY_SIZE(windows)-1].mapping;
    return 0;
}
static const struct accel_ops *start(const struct fb_device *fb,struct vfs *vfs)
{
    gl3d_vfs=vfs; /* the volume the 3D session's marker steps use (outside the presenter) */
    const struct pci_func *p=eligible_owner(fb);
    if (!p || !authorized || attempted) { if (p) reason="attempt_not_persisted"; return 0; }
    authorized=false; attempted=true;
    if(acquire(p))return 0;
    int e=fbdev_accel_probe(fb,activation_check,(void *)fb);
    if (e) { (void)fallback(); return 0; }
    reason="none";
    return &ops;
}
/* leaves of the SETTINGS folder (system_settings_path) */
#define MARKER_LEAF "riva128.cfg"
#define LEGACY_MARKER_LEAF "accel.cfg"
static int marker(struct vfs *vfs,bool clear,bool *previous)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -FS_ENOENT;
    char marker_file[80], legacy_file[80];
    if (!system_settings_path(marker_file,sizeof(marker_file),"C:",MARKER_LEAF) ||
        !system_settings_path(legacy_file,sizeof(legacy_file),"C:",LEGACY_MARKER_LEAF)) return -EINVAL;
    static struct vfs_table *table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */ /* worker-only, too large for kernel stack */
    int e=vfs_table_open(vfs,&table,2);
    if (e) return e;
    struct fat_entry entry;
    if (!clear) {
        const char *paths[]={legacy_file,marker_file};
        for (unsigned i=0;i<ARRAY_SIZE(paths);i++) {
            e=vfs_stat(table,paths[i],&entry);
            if (!e && entry.size) { *previous=true; goto done; }
            if (e && e!=-FS_ENOENT) goto done;
        }
    }
    if (vfs->volumes[2]->readonly) { e=-FS_EROFS; goto done; }
    int fd=vfs_open(table,marker_file,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    if (fd<0) { e=fd; goto done; }
    if (clear) e=vfs_truncate(table,fd,0);
    else {
        const char data[]="driver=riva128\npci=12d2:0018\nstate=attempt\n";
        size_t written=0;
        e=vfs_write(table,fd,data,sizeof(data)-1,&written);
        if (!e && written!=sizeof(data)-1) e=-FS_EIO;
    }
    if (!e) e=vfs_commit(table,fd);
    int closed=vfs_close(table,fd);
    if (!e) e=closed;
done:
    vfs_table_close(&table);
    return e;
}
static int attempt_begin(struct vfs *vfs)
{
    if (!eligible(fbdev_get()) || attempted || marker_pending) return -EIO;
    bool previous=false;
    int e=marker(vfs,false,&previous);
    if (e || previous) {
        blocked=true; reason=previous ? "previous_attempt" : "marker_unavailable";
        return e ? e : -EIO;
    }
    authorized=marker_pending=true;
    return 0;
}
static int attempt_end(struct vfs *vfs)
{
    if (!marker_pending || !engine.active || engine.quarantined) return -EIO;
    bool previous=false;
    int e=marker(vfs,true,&previous);
    if (!e) marker_pending=false;
    return e;
}
static int attempt_failed(struct vfs *vfs)
{ (void)vfs; authorized=false; blocked=true; return 0; /* retain committed marker */ }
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
    out->capabilities=engine.active && !engine.quarantined ? 3 : 0;
    out->quarantined=engine.quarantined;
    out->generation=engine.fb.generation;
    out->operations=engine.operations; out->idle_waits=engine.waits; out->fallbacks=engine.fallbacks;
}
static void record(void)
{
    const char *why=engine.quarantined ? engine.reason : reason;
    if (reported && report_ready==engine.active && report_quarantined==engine.quarantined && report_reason==why) return;
    klog("[accel] riva128 pci=12d2:0018 ready=%u quarantined=%u cpu_ready=%u reason=%s",
         engine.active,engine.quarantined,engine.cpu_safe,why);
    reported=true; report_ready=engine.active; report_quarantined=engine.quarantined; report_reason=why;
}
static int cursor_test(const struct accel_ops *selected,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    if (selected!=&ops) return -EOPNOTSUPP;
    if (ktime_ticks()>=deadline) return -ETIMEDOUT;
    uint64_t left=deadline-ktime_ticks();
    if (left>NV3_WAIT_US/1000) left=NV3_WAIT_US/1000;
    return nv3_engine_cursor_test(&engine,now_us(0)+left*1000u,cancel,ctx);
}
/* Native application/DOS mode transaction. The framebuffer lease is
 * borrowed only while the display service has stopped its presenter. */
#define MODE_WINDOW_BYTES DOS_VBE_BYTES
static const struct pci_func *mode_pci;
static void *linear_window;
static volatile uint8_t *linear;
static uint32_t linear_phys,linear_bytes;
static int frame_handle;
static gen_t frame_generation;
static uint16_t linear_mode;
static bool published,restore_failed;
static unsigned strikes;
static const struct pci_func *single_adapter(void)
{
    const struct pci_func *found=0;unsigned count=0;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p && p->class_code==3){found=p;count++;}
    }
    return count==1 && probe(found)?found:0;
}
static bool mode_tuple(const struct dos_video_mode *m,uint32_t capacity)
{
    if(!m || (m->bpp!=8 && m->bpp!=32) || !m->pitch || m->pitch%(m->bpp/8))return false;
    struct xddx_layout l={m->bpp,m->bpp==8?8:24,m->pitch/(m->bpp/8)};
    struct xddx_mode want={m->width,m->height,0};
    return (uint64_t)m->pitch*m->height<=capacity &&
        !riva_port_mode_valid(0x18,&l,&want,bootinfo_get()->display.vram_bytes/1024);
}
static bool mode_supported(const struct fb_device *fb,uint16_t number)
{
    const struct pci_func *p=single_adapter();
    uint32_t ram=bootinfo_get()->display.vram_bytes;
    return strikes<3 && !blocked && !engine.quarantined && p && fb && fb->present &&
        fb->phys==(p->bar[1]&~15u) && ram>=0x8000 && ram<=0x800000 && fb->size<=ram-0x8000 &&
        mode_tuple(dos_video_mode(number),fb->size);
}
static int mode_prepare(const struct fb_device *fb,uint16_t number)
{
    if(!mode_supported(fb,number))return -EOPNOTSUPP;
    if(engine.mode_lease || linear || gl3d_state()!=NV3_3D_CLOSED)return -EBUSY;
    mode_pci=single_adapter();linear_phys=fb->phys;linear_bytes=fb->size;
    frame_handle=fb->handle;frame_generation=fb->generation;
    if(!linear_window)linear_window=vmm_reserve_mmio(MODE_WINDOW_BYTES);
    return linear_window?0:-ENOMEM;
}
static bool frame_leased(void)
{
    const struct resource *r=registry_get(frame_handle);
    return r && r->generation==frame_generation && r->state==RS_QUIESCING && r->type==RES_MMIO &&
        r->start==linear_phys && r->end-r->start>=linear_bytes;
}
static int mode_enter(uint16_t number)
{
    const struct dos_video_mode *m=dos_video_mode(number);
    if(!mode_pci || !probe(mode_pci) || !frame_leased() || !mode_tuple(m,linear_bytes))return -EOPNOTSUPP;
    int e=acquire(mode_pci);
    if(e)return e;
    uint32_t ram=bootinfo_get()->display.vram_bytes;
    if(claims[2]<0 && claim(2,linear_phys+ram-0x8000,0x8000,"riva128-reserved"))return -EBUSY;
    release_safe=false;
    if(!engine.mode_lease) {
        struct fb_device fb={.present=true,.phys=linear_phys,.size=m->pitch*m->height,.pitch=m->pitch,
            .width=m->width,.height=m->height,.bpp=m->bpp,.handle=frame_handle,.generation=frame_generation};
        if(m->bpp==32){fb.red_pos=16;fb.green_pos=8;fb.red_size=fb.green_size=fb.blue_size=8;}
        e=nv3_engine_mode_init(&engine,transport,&fb,ram);
    } else {
        struct xddx_layout l={m->bpp,m->bpp==8?8:24,m->pitch/(m->bpp/8)};
        struct xddx_mode want={m->width,m->height,0};
        e=riva_port_enter(engine.port,&l,&want);
        if(!e)e=engine.ops.sync(&engine);
    }
    if(!e)linear_mode=number;
    return e;
}
static int mode_begin(uint16_t number)
{
    if(!mode_pci || !linear_window || engine.port)return -EBUSY;
    linear_mode=0;published=restore_failed=false;
    int e=display_fullscreen_checkpoint("native-claim",0);
    if(!e)e=mode_enter(number);
    if(!e)linear=vmm_replace_framebuffer(linear_window,MODE_WINDOW_BYTES,linear_phys,linear_bytes);
    if(!e && !linear)e=-ENOMEM;
    if(e && e!=-EOPNOTSUPP)strikes++;
    return e;
}
static int mode_set(uint16_t number)
{
    if(published){
        /* fx-modeseam round 2: adopt only the presenter's next change lease of the frame fbdev
         * committed after this publication (fbdev_change_begin: not presented, quiescing, a new
         * claim); any other call is refused with no side effect. */
        const struct fb_device *f=fbdev_get();
        if(!f || f->present || f->phys!=linear_phys || (f->handle==frame_handle && f->generation==frame_generation))return -EIO;
        int kept_handle=frame_handle;gen_t kept_generation=frame_generation;
        frame_handle=f->handle;frame_generation=f->generation;
        if(!frame_leased()){frame_handle=kept_handle;frame_generation=kept_generation;return -EIO;}
        published=false;
    }
    if(!engine.mode_lease || published)return -EIO;
    if(!frame_leased())return -EIO;
    linear_mode=0;
    int e=mode_enter(number);
    if(!e && !linear)linear=vmm_replace_framebuffer(linear_window,MODE_WINDOW_BYTES,linear_phys,linear_bytes);
    if(!e && !linear)e=-ENOMEM;
    if(e && e!=-EOPNOTSUPP)strikes++;
    return e;
}
static int mode_end(void)
{
    linear_mode=0;
    if(linear)vmm_revoke_mmio((void *)linear,linear_bytes);
    linear=0;
    if(!engine.port && claims[0]<0)return 0;
    int e=mode_pci?acquire(mode_pci):-EIO;
    if(!e && engine.port && engine.touched)e=engine.ops.sync(&engine);
    if(!e && engine.port)e=riva_port_restore_failed(engine.port);
    if(!e && engine.port) {
        struct riva_port_info info;riva_port_info(engine.port,&info);
        if(info.state==XDDX_ACTIVE)e=riva_port_leave(engine.port);
        if(!e && engine.touched)e=engine.ops.sync(&engine);
        if(!e){e=riva_port_destroy(engine.port);if(!e)engine.port=0;}
    }
    if(!e) {
        engine.active=engine.touched=engine.mode_lease=engine.configured=false;
        engine.cpu_safe=release_safe=true;
        e=release();
    }
    restore_failed=e!=0;
    return e;
}
static void mode_complete(bool recovered)
{ if(restore_failed && !recovered)strikes++;if(recovered){restore_failed=false;published=false;} }
static int mode_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if(!linear || !frame_leased() || (!data && bytes) || offset>linear_bytes || bytes>linear_bytes-offset)return -EIO;
    const uint8_t *p=data;
    for(unsigned i=0;i<bytes;i++)linear[offset+i]=p[i];
    return 0;
}
static int mode_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    if(!out || !m || !linear || !frame_leased())return -EOPNOTSUPP;
    uint32_t cache=0;
    if(!vmm_cache_alias_ok(linear_phys,linear_bytes,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if(!vmm_cache_alias_ok(linear_phys,linear_bytes,cache))return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=linear_phys,.bytes=linear_bytes,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=linear};
    return 0;
}
static int mode_publish(struct fb_device *out)
{
    struct display_lfb lfb;
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    if(!out || !m || mode_lfb(&lfb))return -EOPNOTSUPP;
    *out=(struct fb_device){.phys=linear_phys,.size=m->pitch*m->height,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.mode_id=m->number};
    if(m->bpp==32){out->red_pos=16;out->green_pos=8;out->red_size=out->green_size=out->blue_size=8;}
    vmm_revoke_mmio((void *)linear,linear_bytes);linear=0;
    /* The framebuffer service takes the published frame next. Its engine
     * start resumes the same DDX screen without replacing SavedReg. */
    int e=engine.ops.sync(&engine);
    if(!e){release_safe=true;e=release();}
    if(!e){published=true;engine.active=false;engine.touched=false;attempted=false;}
    return e;
}
static int lease_palette(unsigned first,unsigned count,const uint8_t *bgr0)
{
    if(!bgr0 || first>255 || count>256-first)return -EINVAL;
    if(!engine.port || !engine.active || !engine.mode_lease || engine.fb.bpp!=8)return -EOPNOTSUPP;
    uint8_t rgb[768];
    for(unsigned i=0;i<count;i++){rgb[i*3]=bgr0[i*4+2];rgb[i*3+1]=bgr0[i*4+1];rgb[i*3+2]=bgr0[i*4];}
    return riva_port_palette(engine.port,first,count,rgb);
}
static const struct display_mode_provider modes={.supported=mode_supported,.prepare=mode_prepare,.begin=mode_begin,
    .write=mode_write,.end=mode_end,.complete=mode_complete,.lfb=mode_lfb,.publish=mode_publish,
    .indexed_dac_bits=8,.set_mode=mode_set,.lease_prepare=mode_prepare,.lease_palette=lease_palette};

/* fx-kmod K2 (KM3, KM10.5, section 11): RIVA128.CKM's exit returns the kernel MMIO windows this
 * load reserved once and kept across starts (the nine register windows and the DOS full-screen window). The settled stop already
 * revoked every alias and released the claims; an unsettled stop keeps the
 * binding QUARANTINED and never reaches exit, and the guard keeps the windows then. */
void riva128_module_exit(void)
{
    if (linear || gl3d_rec || gl3d_view) return;
    resident_heap_destroy(&resident);
    for (unsigned i=0;i<ARRAY_SIZE(windows);i++) if (windows[i].mapping) return;
    for (unsigned i=0;i<ARRAY_SIZE(claims);i++) if (claims[i]>=0) return;
    for (unsigned i=0;i<ARRAY_SIZE(windows);i++) {
        if (windows[i].reservation) vmm_release_mmio(windows[i].reservation,windows[i].bytes);
        windows[i].reservation=0;
    }
    if (linear_window) vmm_release_mmio(linear_window,MODE_WINDOW_BYTES);
    linear_window=0;
    if (gl3d_window && !gl3d_view) vmm_release_mmio(gl3d_window,GL3D_WINDOW_BYTES);
    gl3d_window=0;
}
const struct display_driver riva128_driver={
    .render3d=&render_family,.modes=&modes,.mode_adapter=probe,
    .id="riva128",.attempt_files={LEGACY_MARKER_LEAF,MARKER_LEAF},.name="NVIDIA Riva 128",.matches=matches,.match_count=ARRAY_SIZE(matches),
    .framebuffer_bar=1,.probe=probe,.eligible=eligible,.start=start,.fallback=fallback,
    .attempt_begin=attempt_begin,.attempt_end=attempt_end,.attempt_failed=attempt_failed,
    .attempt_retire=riva128_attempt_retire,
    .quarantine=quarantine,.summary=summary,.snapshot=snapshot,.record=record,.cursor_test=cursor_test
};
