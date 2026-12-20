/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 6 (claim audit of the DOS hand-off, design
 * docs/design/f7-family-nvidia-nv30.md 18.3): the nv2d platform glue of the
 * Linux 6.1.100 port (nv2d/nouveau61_platform.c) against the real resource
 * registry (src/kernel/core/registry.c). The module (nv61_*), the 2D owner's
 * hand-off (adapter.c) and the heap claim are modelled; the PCI function is a
 * configuration-space model answering BAR sizing as PCI 3.0 6.2.5.1 (round 7:
 * sized by the registry's enumeration, pci_size_bars, as at boot).
 *
 * Before round 6 claim_release called registry_release on the ACTIVE claims
 * claim_map had activated; core/registry.c accepts only a CLAIMED claim or a
 * QUIESCING one whose idle proof passed, so every probe's teardown lost the
 * port and the 2D owner was never taken back. Checks: a passing probe ends
 * with its claims released (quiesced first, mappings revoked), the heap claim
 * released after the unbind, the 2D owner taken back, nothing lost; a second
 * probe reuses the VA windows; the owner stop while lent unbinds and gives
 * the engines back; a busy unbind keeps the refusal with nothing changed; a
 * failed unbind loses the port with its claims quarantined, never released,
 * and no take-back. No guest, no image.
 *
 * Round 8 (directive "Round 8", design 20.2-20.4): the layer's view of BAR1
 * is the whole aperture with no CPU mapping of it, the module's ioremaps are
 * the owner's io_map (the 3D heap only, write-combined where the kernel can,
 * an uncached request uncached, the 2D owner's scanout and any other BAR
 * refused, a full window refused, a mapping the module leaked revoked at the
 * unbind), clients map only BAR1 (client_bars); the cookie range is sized
 * from the board and reserved once; the kernel's virtual budget of the port
 * is bounded; the render3d backend: unqualified attach refused, QUERY
 * layouts (CG_FAMILY_NV30), the first OPEN binds in one presenter section
 * with the 2D owner lent, PRESENT waits for nouveau's writers (GEM_CPU_PREP)
 * and copies the rows, the last CLOSE unbinds and takes the 2D engine back,
 * the owner stop with a client closes it without a section or take-back of
 * its own.
 *
 * Round 10 (directive "Round 10", design 22.1): the module is bound once per
 * mode generation, as Linux binds nouveau at boot. The 2D start's device
 * binding queues the bind (nv2d_nv61_detected), the desktop's first frame
 * releases the worker (render3d_probe_worker.h), the bind runs under the
 * Automatic Skip Driver session marker (BEGIN before, END after the bind and
 * its fence round trip) and the module stays bound: GL clients' OPEN and
 * CLOSE are files on it (no section, no bind, no unbind, the 2D engine stays
 * lent), the self-test's probe smokes the bound module, the first OPEN binds
 * when it comes before the worker, a busy presenter is waited for, a
 * marker left by an earlier boot or a failed store keeps 3D off for the boot
 * with nothing touched, a failed bind takes the 2D engine back and is not
 * retried in its mode, a lost one keeps its marker, the owner stop unbinds
 * and the next mode's start binds again. PRESENT pins the object through
 * nv61_cpu_reach (VRAM above BAR1: design 22.2) and releases it. */
#undef NDEBUG
#define drm_close_excluded test_drm_close_excluded   /* fx-gpuhist round 26: drm.c is linked beside the test */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CIUKI_CPU_H
#include <stdint.h>
#include <stdbool.h>
/* <ciuki/cpu.h> is replaced by the port models below; round 10: fs_port.h
 * (render3d_probe_worker.h) names its page macros in inline helpers. */
#define KERNEL_VBASE 0xC0000000u
#define P2V(p) ((void *)((uintptr_t)(p) + KERNEL_VBASE))
#define V2P(v) ((uint32_t)((uintptr_t)(v) - KERNEL_VBASE))
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint32_t read_eflags(void) { return 0x200; }
/* One PCI function's configuration space (bus 1, device 0, function 0). */
static uint32_t cfg[64], cfg_bar_size[6], cf8;
static bool command_drop, command_readback_lost, command_inaccessible;
static unsigned command_writes;
static uint32_t cfg_index(void)
{
    assert(cf8 & 0x80000000u);
    assert(((cf8 >> 16) & 0xff) == 1 && !((cf8 >> 11) & 0x1f) && !((cf8 >> 8) & 7));
    return (cf8 & 0xfcu) / 4;
}
static void outl(uint16_t port, uint32_t v)
{
    if (port == 0xcf8) { cf8 = v; return; }
    assert(port == 0xcfc);
    uint32_t i = cfg_index();
    if (i >= 4 && i < 10) {                       /* BARs: the size mask answers all ones */
        uint32_t size = cfg_bar_size[i - 4];
        cfg[i] = size ? (v & ~(size - 1u)) | (cfg[i] & 15u) : 0;
        return;
    }
    if (i == 1) {                                 /* Status: read-only/write-one-to-clear, nothing set here */
        cfg[1] = (cfg[1] & 0xffff0000u) | (v & 0xffffu);
        return;
    }
    cfg[i] = v;
}
static uint32_t inl(uint16_t port)
{
    if (port == 0xcf8) return cf8;
    assert(port == 0xcfc);
    unsigned i = cfg_index();
    return i == 1 && (command_inaccessible || (command_readback_lost && command_writes)) ? UINT32_MAX : cfg[i];
}
static uint16_t cpu_inw(uint16_t port) { assert(port == 0xcfc); return (uint16_t)cfg[cfg_index()]; }
static void cpu_outw(uint16_t port, uint16_t v)
{
    assert(port == 0xcfc && cfg_index() == 1);
    command_writes++;
    if (!command_drop) cfg[1] = (cfg[1] & 0xffff0000u) | v;
}
static void outb(uint16_t port, uint8_t v) { (void)port; (void)v; }
static uint8_t inb(uint16_t port) { (void)port; return 0xff; }
#include <ciuki/kernel.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
static char log_text[16384];
void klog(const char *fmt, ...)
{
    size_t n = strlen(log_text);
    va_list ap;
    va_start(ap, fmt);
    if (n + 2 < sizeof(log_text)) vsnprintf(log_text + n, sizeof(log_text) - n - 1, fmt, ap);
    va_end(ap);
    n = strlen(log_text);
    if (n + 1 < sizeof(log_text)) { log_text[n] = '\n'; log_text[n + 1] = 0; }
}
static gen_t generations;
gen_t gen_alloc(void) { return ++generations; }
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
bool kwork_queue(kwork_fn fn, void *arg) { (void)fn; (void)arg; abort(); }
void kwork_latch_raise(struct kwork_latch *latch) { (void)latch; abort(); }   /* fx-irqchain: registry.c's chain latches, unused here */
#include "src/kernel/core/registry.c"
/* test_nv2d.py's mutants compile a changed scratch copy */
#ifndef NV2D_NV61_PLATFORM_SOURCE
#define NV2D_NV61_PLATFORM_SOURCE "src/kernel/drivers/video/nv2d/nouveau61_platform.c"
#endif
#include NV2D_NV61_PLATFORM_SOURCE
static uint32_t cached_lid=1;
static unsigned panel_queries;
int display_monitor_acpi_panel_edid(uint8_t *out,unsigned bytes)
{ assert(bytes==128);panel_queries++;memset(out,0x5a,bytes);return (int)bytes; }
uint32_t power_source_lid(void) { return cached_lid; }
static struct power_source_snapshot cached_power={.active=true,.provider=POWER_SOURCE_ACPI,.status={.ac=1}};
void power_source_snapshot(struct power_source_snapshot *out) { *out=cached_power; }

#define BAR0 0xfd000000u
#define BAR1 0xd0000000u
#define BAR2 0xfe000000u
#define VRAM (64u << 20)
static struct pci_func function = {.bus = 1, .vendor = 0x10de, .device = 0x0040, .class_code = 3,
                                   .irq_line = 11, .bar = {BAR0, BAR1 | 8u, BAR2}};
const struct pci_func *display_driver_owner(void) { return &function; }

/* ---- the 2D owner (adapter.c) as the glue calls it ---- */
static struct nv2d engine;
static unsigned restarts, lends, presenter_depth, sections;
static uint32_t board_boot0 = 0x040000a1u;
/* Round 9: PFB's RAM size and the PGRAPH unit mask nvkm's ram_user is
 * computed from (nv61.h nv61_ram_user): the module test's NV40 (6 units,
 * ram_user 58880 KiB of 64 MiB). */
static uint32_t board_vram = VRAM, board_units = 0x00003f00u, view_window = VRAM;
static uint16_t view_device = 0x0040;
static uint32_t display_start[2];static uint64_t engine_us;
static unsigned engine_vblank_reads;static bool engine_vblank_stuck,engine_clock_frozen;
static void engine_write(void *ctx,uint32_t reg,uint32_t value)
{(void)ctx;assert(reg==0x600800 || reg==0x602800);display_start[reg==0x602800]=value;}
static uint8_t engine_read8(void *ctx,uint32_t reg)
{(void)ctx;assert(reg==NV2D_PCIO+0x3da || reg==NV2D_PCIO+0x2000+0x3da);return engine_vblank_stuck?0:(engine_vblank_reads++&1u)?8:0;}
static uint64_t engine_clock(void *ctx){(void)ctx;return engine_us;}
static void engine_delay(void *ctx,unsigned us){(void)ctx;if(!engine_clock_frozen)engine_us+=us;}
static uint32_t engine_read(void *ctx, uint32_t reg)
{
    (void)ctx;
    if(reg==0x600800 || reg==0x602800)return display_start[reg==0x602800];
    return reg == 0 ? board_boot0 : reg == 0x10020c ? board_vram : reg == 0x1540 ? board_units : 0;
}
static bool engine_valid(void *ctx) { (void)ctx; return true; }
int nv2d_mesa_view(struct nv2d_mesa_view *v)
{
    if (!engine.active && !engine.lent) return -ENODEV;
    *v = (struct nv2d_mesa_view){.engine = &engine, .fb = engine.fb, .bar0 = BAR0, .bar1 = BAR1, .bar1_bytes = view_window,
                                 .vram_bytes = view_window, .device = view_device};
    return 0;
}
int nv2d_nv61_lend(int (*port_stop)(void *), void *ctx)
{
    assert(presenter_depth == 1 && engine.active && port_stop);
    engine.active = false; engine.lent = true; engine.port_stop = port_stop; engine.port_ctx = ctx;
    lends++;
    return 0;
}
int nv2d_mesa_restart(void)
{
    assert(!presenter_depth);   /* the take-back probes under the presenter itself */
    engine.lent = false; engine.port_stop = NULL; engine.port_ctx = NULL; engine.active = true;
    restarts++;
    return 0;
}
void nv2d_mesa_unlend(void) { engine.lent = false; engine.port_stop = NULL; engine.port_ctx = NULL; }
/* engine.c's families (round 9: NV3x PCI IDs 0x0300-0x034f are 0x30) */
unsigned nv2d_architecture(uint16_t device)
{ return (device & 0xff00) == 0x0300 && (device & 0xfff0) <= 0x0340 ? 0x30 : device >= 0x0040 ? 0x40 : 0x30; }
uint32_t nv2d_tail_bytes(unsigned architecture) { return architecture >= 0x40 ? 1u << 20 : 0x20000u; }
int nv2d_3d_port(uint32_t boot0) { return ((boot0 >> 20) & 0x1ff) >= 0x30 ? NV2D_3D_NV61 : NV2D_3D_NONE; }
/* adapter.c's heap claim (tested with the adapter in nv2d_adapter_test.c);
 * round 8: claimed without a CPU mapping. */
static bool heap_live;
static unsigned heap_releases;
static bool port_bound;
static uint32_t heap_claim_first, heap_claim_bytes;
int nv2d_nv61_heap(uint32_t first, uint32_t bytes)
{
    assert(engine.lent && !engine.active); /* retire resident 2D before the heap claim */
    assert(!heap_live && first >= engine.fb.size && bytes);
    heap_live = true;
    heap_claim_first = first; heap_claim_bytes = bytes;
    return 0;
}
int nv2d_mesa_heap_release(void)
{
    assert(heap_live && !port_bound);   /* only after nouveau_drm_remove */
    heap_live = false; heap_releases++;
    return 0;
}
static uint32_t current_generation = 7;   /* round 10: the mode generation fbdev serves */
static unsigned enter_busy;                /* round 10: refusals before the next section */
int fbdev_render3d_enter(uint32_t generation)
{
    assert(generation == current_generation && !presenter_depth);
    if (enter_busy) { enter_busy--; return -EBUSY; }
    presenter_depth++; sections++;
    return 0;
}
void fbdev_render3d_leave(void) { assert(presenter_depth == 1); presenter_depth--; }

/* ---- the module ---- */
static int unbind_result, smoke_result, bind_result;
static unsigned binds, unbinds, smokes;
static struct nv61 *const port_cookie = (struct nv61 *)&port_cookie;
static unsigned display_binds, ddx_opens, ddx_enters, ddx_destroys;
static int ddx_error;
static uint8_t ddx_pixels[4096*3072];
static unsigned ddx_storage_rows=768;
static struct xddx *const ddx_cookie=(struct xddx *)&ddx_cookie;
const struct xddx_drm_ops nouveau_ddx_drm_ops={0};
void *(kmalloc)(size_t bytes) { return calloc(1,bytes); }
void kfree(void *p) { free(p); }
int nouveau_ddx_open(const struct xddx_pci *p,const struct xddx_services *s,
                     const struct xddx_option *o,unsigned n,struct xddx **out)
{
    assert(p->device==function.device && s->drm==&nouveau_ddx_drm_ops && s->drm_ctx==&nv.drm && !o && !n);
    assert(port_bound && engine.lent && presenter_depth==1);
    ddx_opens++; *out=ddx_cookie; return 0;
}
int nouveau_ddx_enter(struct xddx *p,const struct xddx_layout *l,const struct xddx_mode *m)
{
    assert(p==ddx_cookie && l->bpp==engine.fb.bpp && m->width==1024 && m->height==768);
    assert(l->depth==(unsigned)(engine.fb.red_size+engine.fb.green_size+engine.fb.blue_size));
    ddx_enters++; return l->depth==15 ? -EOPNOTSUPP : 0; /* upstream NVPreInit refuses depth 15 */
}
static uint32_t surface_shift;   /* round A6: a front EnterVT would show elsewhere */
int nouveau_ddx_surface(struct xddx *p,struct nouveau_ddx_surface *out)
{
    assert(p==ddx_cookie);
    *out=(struct nouveau_ddx_surface){.pixels=ddx_pixels,.offset=nv.heap_first+surface_shift,.bytes=sizeof(ddx_pixels),
        .pitch=4096,.width=1024,.height=ddx_storage_rows,.bpp=engine.fb.bpp,
        .depth=engine.fb.red_size+engine.fb.green_size+engine.fb.blue_size}; return 0;
}
int nouveau_ddx_start(const struct xddx_pci *pci,const struct xddx_services *sv,
                      const struct xddx_layout *l,const struct xddx_mode *m,
                      struct xddx **out,struct nouveau_ddx_surface *front)
{
    int e=nouveau_ddx_open(pci,sv,NULL,0,out);   /* nouveau_port.c: no option overrides */
    if (!e) e=nouveau_ddx_enter(*out,l,m);
    if (!e) e=nouveau_ddx_surface(*out,front);
    return e;
}
int nouveau_ddx_reserve_rows(struct xddx *p,unsigned rows,struct nouveau_ddx_surface *surface)
{assert(p==ddx_cookie && rows<=3072 && rows>=768);ddx_storage_rows=rows;display_start[0]=nv.heap_first;return nouveau_ddx_surface(p,surface);}
static unsigned resident_sets;
int nouveau_ddx_resident_rows(struct xddx *p,unsigned rows)
{assert(p==ddx_cookie && (rows==0 || rows==ddx_storage_rows));if(rows)resident_sets++;return ddx_error;}
int nouveau_ddx_sync(struct xddx *p) { assert(p==ddx_cookie && !nv.ddx_idle); return ddx_error; }
static bool scanout_borrowed;
int nouveau_ddx_destroy(struct xddx *p)
{ assert(p==ddx_cookie && !nv.published && !scanout_borrowed); if (ddx_error) return ddx_error; ddx_destroys++; return 0; }
int nouveau_ddx_fill(struct xddx *p,int x,int y,int w,int h,uint32_t pixel)
{
    assert(p==ddx_cookie && nv.published && !ddx_cpu(NULL));
    if (ddx_error) return ddx_error;
    for(int j=0;j<h;j++)for(int i=0;i<w;i++)memcpy(ddx_pixels+(y+j)*4096+(x+i)*4,&pixel,4);
    return 0;
}
int nouveau_ddx_copy(struct xddx *p,int sx,int sy,int dx,int dy,int w,int h)
{
    assert(p==ddx_cookie && nv.published && !ddx_cpu(NULL));
    if (ddx_error) return ddx_error;
    for(int j=0;j<h;j++)memmove(ddx_pixels+(dy+j)*4096+dx*4,ddx_pixels+(sy+j)*4096+sx*4,w*4);
    return 0;
}
bool nouveau_ddx_cursor_capable(const struct xddx *p) { return p==ddx_cookie; }
int nouveau_ddx_cursor_image(struct xddx *p,const uint8_t s[512],const uint8_t m[512],uint32_t bg,uint32_t fg)
{ assert(p==ddx_cookie && !ddx_cpu(NULL) && s[0]==1 && m[0]==3 && bg==0x123456 && fg==0xabcdef);return ddx_error; }
int nouveau_ddx_cursor_move(struct xddx *p,int x,int y)
{ assert(p==ddx_cookie && ddx_cpu(NULL) && x==-1 && y==7);return ddx_error; }
int nouveau_ddx_cursor_show(struct xddx *p,bool show)
{ assert(p==ddx_cookie && ddx_cpu(NULL));(void)show;return ddx_error; }
static unsigned scanout_publishes, scanout_withdrawals;
static int scanout_error;
int fbdev_accel_scanout(uint32_t generation,const struct fb_device *view)
{
    assert(generation==current_generation && presenter_depth==1 && port_bound);
    if(scanout_error)return scanout_error;
    if(view) {
        assert(view->mapped==ddx_pixels && view->phys==BAR1+nv.heap_first && !scanout_borrowed);
        assert(view->bpp==engine.fb.bpp && view->width==engine.fb.width && view->height==engine.fb.height);
        scanout_borrowed=true; scanout_publishes++;
    } else {
        assert(nv.published && nv.ddx && scanout_borrowed);   /* withdrawn before the DDX's destroy */
        scanout_borrowed=false; scanout_withdrawals++;
    }
    return 0;
}
static struct linuxdrm_owner bound_owner;     /* the layer's view of the last bind */
static struct nv61_config bound_config;
static const struct nv61_io *bound_io;        /* round A6: the owner's power_ready, as pci.c asks it */
int nv61_bind(const struct nv61_io *io, const struct nv61_config *c, const struct linuxdrm_owner *o, struct nv61 **out)
{
    bound_io = io;
    assert(io->power_ready);   /* round A6: the production retained-PM proof is installed */
    bool curie = nv2d_architecture(view_device) >= 0x40;
    assert(c->bar_bus[0] == BAR0 && c->bar_bytes[0] == (16u << 20) && c->bar_bus[1] == BAR1);
    assert(curie ? c->bar_bytes[2] != 0 : c->bar_bytes[2] == 0 && c->bar_bytes[3] == 0);
    /* round 8: BAR1 whole, never mapped whole; the heap the claimed range;
     * the module's ioremaps through io_map; clients map BAR1 only */
    assert(o->bar[1] == BAR1 && o->bar_bytes[1] == (256u << 20) && !o->bar_map[1] && o->io_map && o->io_unmap);
    assert(o->vram_first == heap_claim_first && o->vram_bytes == heap_claim_bytes && o->client_bars == 1u << 1);
    assert(o->bar[0] == BAR0 && !o->bar_map[0] && o->size == sizeof(*o));
    /* round 8: the cookie range from the board (BAR0 + RAMIN BAR + slack) */
    assert(c->cookie_base && c->cookie_bytes == 2 * (16u << 20) + (curie ? (16u << 20) : 0) + NV61_COOKIE_SLACK);
    bound_owner = *o;
    bound_config = *c;
    binds++;
    if (bind_result) return bind_result;
    port_bound = true;
    *out = port_cookie;
    return 0;
}
int nv61_unbind(struct nv61 *n)
{
    assert(n == port_cookie && port_bound);
    if (!unbind_result) { port_bound = false; unbinds++; }
    return unbind_result;
}
int nv61_bind_display(const struct nv61_io *io,const struct nv61_config *cfg,
                      const struct linuxdrm_owner *o,struct nv61 **out)
{ display_binds++; return nv61_bind(io,cfg,o,out); }
int nv61_smoke(struct nv61 *n) { assert(n == port_cookie && presenter_depth == 1); smokes++; return smoke_result; }
void nv61_get_stats(const struct nv61 *n, struct nv61_stats *s) { (void)n; memset(s, 0, sizeof(*s)); s->chipset = 0x40; }
/* fx-nvops final round: the original hwmon attributes the bind logs
 * (nouveau61_platform.c attribute_diagnostics), read in the bind's section:
 * temperature/fan/voltage inputs and pwm1 only, a failed read logged with
 * its error, then one summary line. */
static const struct nv61_attribute fake_attributes[] = {
    {1, 0444, "hwmon0", "name"},
    {2, 0444, "hwmon0", "update_interval"},
    {3, 0444, "hwmon0", "temp1_input"},
    {4, 0644, "hwmon0", "temp1_crit"},
    {5, 0444, "hwmon0", "fan1_input"},
    {6, 0644, "hwmon0", "pwm1"},
};
static unsigned attribute_reads;
int nv61_attribute_next(struct nv61 *n, uint32_t after, struct nv61_attribute *out)
{
    assert(n == port_cookie && port_bound && presenter_depth == 1 && out);
    for (unsigned i = 0; i < sizeof(fake_attributes) / sizeof(fake_attributes[0]); i++)
        if (fake_attributes[i].id > after) { *out = fake_attributes[i]; return 0; }
    return -ENOENT;
}
int nv61_attribute_read(struct nv61 *n, uint32_t id, char *buf, uint32_t bytes)
{
    assert(n == port_cookie && port_bound && presenter_depth == 1 && buf && bytes >= 16);
    assert(id == 3 || id == 5 || id == 6);   /* never the name, interval or thresholds */
    attribute_reads++;
    if (id == 5) return -EIO;
    snprintf(buf, bytes, "%s\n", id == 3 ? "42000" : "128");
    return (int)strlen(buf);
}
void nv61_hwmon_get_stats(struct nv61 *n, struct nv61_hwmon_stats *s)
{
    assert(n == port_cookie);
    memset(s, 0, sizeof(*s));
    s->devices = s->registered = 1;
    s->files = sizeof(fake_attributes) / sizeof(fake_attributes[0]);
}
struct linuxdrm_device *nv61_device(struct nv61 *n) { (void)n; return (struct linuxdrm_device *)&engine; }
/* ---- fx-nvops round A6: Stand by -- the layer's hold and interrupt
 * suspension, nouveau61/device.c's system sleep and LeaveVT ---- */
static bool device_held, irq_suspended, module_d3, module_quarantined, resume_in_d3, irq_thread_queued;
static unsigned holds, hold_busy, hold_views, releases, irq_suspends, quarantines, ddx_leaves;
static unsigned module_suspends, module_resumes, render3d_locks;
static int suspend_result, resume_result, leave_error;
static bool suspend_fault_after_proof;   /* fx-gpunv review r1 finding 3: nouveau faults after power_ready's proof */
int linuxdrm_quarantined(const struct linuxdrm_device *d) { (void)d; return module_quarantined; }
int w32_render3d_locked(int (*fn)(void *), void *arg) { assert(!presenter_depth); render3d_locks++; return fn(arg); }
int linuxdrm_device_hold_views(struct linuxdrm_device *d, unsigned views)
{
    assert(d == (struct linuxdrm_device *)&engine && !presenter_depth && !device_held);
    holds++; hold_views = views;
    if (hold_busy) { hold_busy--; return -EBUSY; }   /* a layer operation at work */
    device_held = true; return 0;
}
int linuxdrm_device_release(struct linuxdrm_device *d)
{ assert(d == (struct linuxdrm_device *)&engine); if (!device_held) return -EINVAL; device_held = false; releases++; return 0; }
int linuxdrm_device_held(const struct linuxdrm_device *d) { (void)d; return device_held; }
int linuxdrm_irq_suspend(struct linuxdrm_device *d)
{ assert(d == (struct linuxdrm_device *)&engine); irq_suspends++; if (irq_thread_queued) return -EBUSY; irq_suspended = true; return 0; }
int linuxdrm_quarantine_by_owner(struct linuxdrm_device *d, const char *why)
{ assert(d == (struct linuxdrm_device *)&engine && why && *why); quarantines++; device_held = false; module_quarantined = true; return 0; }
int nouveau_ddx_leave(struct xddx *p)
{ assert(p == ddx_cookie && presenter_depth == 1 && nv.published && scanout_borrowed); ddx_leaves++; return leave_error; }
/* device.c nv61_suspend: nouveau_pmops_suspend reaches pci_set_power_state(D3hot), whose proof is the
 * owner's power_ready (pci.c); a refusal is undone by the module (pm->resume) and answered -EBUSY. */
int nv61_suspend(struct nv61 *n)
{
    assert(n == port_cookie && device_held && !presenter_depth && !module_d3 && nv.pm.suspending && !nv.published);
    module_suspends++;
    if (suspend_result) return suspend_result;
    if (bound_io->power_ready(bound_io->ctx, 3)) return -EBUSY;
    if (suspend_fault_after_proof) return -EIO;   /* the function half way to D3hot: a PCI fault */
    module_d3 = true;
    return 0;
}
/* nv61_resume: D0 first (power_ready(D0) only while the function is still in D3hot: Stand by S1),
 * the interrupts back, then nouveau_pmops_resume. */
int nv61_resume(struct nv61 *n)
{
    assert(n == port_cookie && device_held && module_d3 && !presenter_depth && nv.pm.resuming);
    assert(!nv.pm.io_revoked);   /* the module's io mappings are back before nouveau runs */
    module_resumes++;
    if (resume_in_d3) assert(!bound_io->power_ready(bound_io->ctx, 0));
    module_d3 = false; irq_suspended = false;
    return resume_result;
}
static unsigned kernel_inits;
int linuxdrm_kernel_init(void) { kernel_inits++; return 0; }   /* round 7: before every bind */
/* ---- round 8: render3d, the DRM framework and the layer's adapter ---- */
static struct render3d_service service;
static bool client_open;
static unsigned closes, lost_services, registers, unregisters, hooks, cpu_preps, presents_seen;
static int view_end_error, pin_end_error;
void render3d_init(struct render3d_service *s, const struct render3d_host *h, uint32_t generation,
                   const struct render3d_backend *b, void *owner, struct render3d_extent heap)
{
    (void)h; (void)owner;
    assert(heap.first == 0 && heap.bytes == 0);   /* GEM objects: no native heap */
    s->backend = b; s->generation = generation; s->admission = true;
}
int render3d_close(struct render3d_service *s)
{
    assert(!client_open);
    closes++;
    s->admission = false;
    if (s->backend && s->backend->detach) s->backend->detach(s, NULL);
    return 0;
}
bool render3d_close_retained(const struct render3d_service *s, int e) { return s->quarantined && e == -EIO; }
void render3d_device_lost(struct render3d_service *s) { s->quarantined = true; lost_services++; }
/* drm.c: the client's CLOSE under the lifetime exclusion, then unreserve */
int drm_close_excluded(struct render3d_service *s)
{
    assert(s->drm_exclusive);
    if (!client_open) return 0;
    client_open = false;
    s->backend->unreserve(NULL);
    return 0;
}
const struct drm_driver linuxdrm_ciuki_driver;
static struct linuxdrm_ciuki_owner registered;
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o)
{
    assert(o->service && o->layout && o->present_bo && o->device && o->map_client);   /* round 10: bound */
    registered = *o; registers++;
    return 0;
}
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o) { (void)o; unregisters++; }
static int no_map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                         void **cookie)
{ (void)ctx; (void)m; (void)pages; (void)prot; (void)address; (void)cookie; return -EOPNOTSUPP; }
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { o->map_client = no_map_client; hooks++; }
static uint32_t client_pixels[640 * 480];   /* fx-gpuhist round 24: a 640x480 window plane too */
static struct linuxdrm_file *const client_file = (struct linuxdrm_file *)&client_file;
int linuxdrm_ioctl(struct linuxdrm_file *f, uint32_t cmd, void *argument, uint32_t bytes, linuxdrm_u64 address,
                   const struct linuxdrm_user *user)
{
    const uint32_t *a = argument;
    /* DRM_IOW('d', 0x40 + DRM_NOUVEAU_GEM_CPU_PREP 0x42, 8 bytes): the writers' wait, flags 0 */
    assert(f == client_file && cmd == 0x40086482u && bytes == 8 && address == (uintptr_t)argument && !user);
    assert(a[0] == 5 && a[1] == 0 && !presenter_depth);
    cpu_preps++;
    return 0;
}
int linuxdrm_ciuki_present_view(struct linuxdrm_file *f, const struct ciuki_drm_present *r, struct linuxdrm_bo_view *v)
{
    assert(f == client_file && r->handle == 5 && cpu_preps == presents_seen + 1);
    *v = (struct linuxdrm_bo_view){.pixels = client_pixels, .bytes = sizeof(client_pixels), .iomem = 1};
    return 0;
}
int linuxdrm_ciuki_present_view_end(struct linuxdrm_file *f, struct linuxdrm_bo_view *v)
{
    assert(f == client_file && v->pixels == client_pixels);
    if (view_end_error) return view_end_error;
    presents_seen++;
    memset(v, 0, sizeof(*v));
    return 0;
}

/* ---- round 10: PRESENT's pin (nv61_cpu_reach), the worker, the mode pin,
 * the session marker store ---- */
static int reach_result;
static unsigned reaches, pin_releases;
static int pin_token;
int nv61_cpu_reach(struct nv61 *n, struct linuxdrm_file *f, uint32_t handle, void **pin)
{
    assert(n == port_cookie && f == client_file && handle == 5 && !presenter_depth && cpu_preps == presents_seen + 1);
    *pin = NULL;
    if (reach_result) return reach_result;
    reaches++;
    *pin = &pin_token;
    return 0;
}
void nv61_cpu_release(struct nv61 *n, void *pin)
{
    assert(n == port_cookie && pin == &pin_token && !presenter_depth);
    pin_releases++;
}
int nv61_cpu_release_checked(struct nv61 *n, void *pin)
{
    if (pin_end_error) return pin_end_error;
    nv61_cpu_release(n, pin);
    return 0;
}

/* fx-gpuhist round 25 (lead decision 2): the window's frame is the object
 * the adapter holds: GEM_CPU_PREP's wait and the pin on the object
 * (nv61_cpu_reach_object), its view (linuxdrm_bo_vmap_object), released
 * with linuxdrm_bo_vunmap; never the record's handle. */
static struct { int dummy; } frame_object;
#define FRAME ((struct drm_gem_object *)&frame_object)
int nv61_cpu_reach_object(struct nv61 *n, struct drm_gem_object *o, void **pin)
{
    assert(n == port_cookie && o == FRAME && !presenter_depth && cpu_preps == presents_seen);
    *pin = NULL;
    cpu_preps++;                                    /* the writers' wait, on the object */
    if (reach_result) return reach_result;
    reaches++;
    *pin = &pin_token;
    return 0;
}
int linuxdrm_bo_vmap_object(struct linuxdrm_file *f, struct drm_gem_object *o, struct linuxdrm_bo_view *v)
{
    assert(f == client_file && o == FRAME && cpu_preps == presents_seen + 1);
    *v = (struct linuxdrm_bo_view){.pixels = client_pixels, .bytes = sizeof(client_pixels), .iomem = 1};
    return 0;
}
int linuxdrm_bo_vunmap(struct linuxdrm_file *f, struct linuxdrm_bo_view *v)
{
    assert(f == client_file && v->pixels == client_pixels);
    presents_seen++;
    memset(v, 0, sizeof(*v));
    return 0;
}
struct task *g_current;
static struct task worker_task;
static void (*worker_fn)(void *);
static unsigned tasks_created, sleeps, mode_pins, mode_unpins;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)arg; (void)prio;
    assert(!strcmp(name, "3d-probe") && !worker_fn && fn);
    worker_fn = fn;
    memset(&worker_task, 0, sizeof(worker_task));
    worker_task.state = T_READY;
    tasks_created++;
    return &worker_task;
}
void task_start(struct task *t) { assert(t == &worker_task); }
void task_reap(struct task *t) { assert(t == &worker_task && t->state == T_ZOMBIE); worker_fn = NULL; }
void task_sleep_ms(uint32_t ms) { (void)ms; sleeps++; }
void task_yield(void) {}
void kwait_init(struct kwait *q) { (void)q; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{
    (void)q; (void)deadline;
    assert(cond(arg));            /* run_worker runs after the desktop's frame */
    return true;
}
void kwait_wake_all(struct kwait *q) { (void)q; }
int fbdev_render3d_prepare(uint32_t generation) { assert(generation == current_generation); mode_pins++; return 0; }
void fbdev_render3d_prepared(void) { mode_unpins++; }
static struct fb_device fbdev_now = {.generation = 7};
const struct fb_device *fbdev_get(void) { return &fbdev_now; }
void fs_request_enter(struct fs_request_scope *scope, const struct vfs_request *r)
{
    (void)scope;
    assert(r->background && r->deadline && r->now && !strcmp(r->operation, "3d-nouveau61-marker"));
}
void fs_request_leave(struct fs_request_scope *scope) { (void)scope; }
/* attempt.c display_attempt_session as the store answers it: BEGIN writes
 * the marker unless one is there (previous: an earlier boot's bind never
 * ended), END truncates it. */
static int store_token;
static struct vfs *const store = (struct vfs *)&store_token;
static bool marker_file;
static int marker_error;
static unsigned marker_begins, marker_ends;
int display_attempt_session(struct vfs *vfs, const char *id, const struct pci_func *p, bool clear, bool *previous)
{
    assert(vfs == store && !strcmp(id, "3d-nouveau61") && p == &function && !presenter_depth);
    if (marker_error) return marker_error;
    if (clear) { marker_file = false; marker_ends++; return 0; }
    assert(previous);
    *previous = marker_file;
    if (!marker_file) { marker_file = true; marker_begins++; }
    return 0;
}
static uint64_t clock_us;
static uint64_t now_us(void *ctx) { (void)ctx; return clock_us += 10; }
/* The worker's task as the scheduler would run it after the desktop frame. */
static void run_worker(void)
{
    assert(worker_fn && worker_task.state == T_READY);
    worker_fn(NULL);
    worker_task.state = T_ZOMBIE;
}

/* ---- the VA windows (round 8: every reservation counted, the WC alias) ---- */
static unsigned reserves, revokes, mapped, aliases;
static unsigned framebuffer_drains;
void framebuffer_write_drain(void) { framebuffer_drains++; }
static uint64_t reserved_bytes;
static bool wc_extend = true;
void *vmm_reserve_mmio(uint32_t capacity)
{
    reserves++;
    reserved_bytes += capacity;
    void *w = aligned_alloc(4096, 4096);   /* a page-aligned window start, as the kernel's */
    assert(w);
    memset(w, 0, 4096);
    return w;
}
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    assert(window && bytes <= capacity && phys);
    mapped++;
    return (char *)window + (phys & 4095u);
}
void vmm_revoke_mmio(void *p, uint32_t bytes) { assert(p && bytes && mapped); revokes++; mapped--; }
/* fx-kmod K2 (KM10.5): NVIDIA.CKM's exit gives the port's windows back (nv2d_nv61_module_release). */
static unsigned window_releases;
void vmm_release_mmio(void *p, uint32_t bytes) { assert(p && bytes); window_releases++; }
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags)
{
    (void)flags;
    /* only the heap of BAR1 is ever aliased */
    assert(physical >= BAR1 + heap_claim_first && physical + bytes <= BAR1 + heap_claim_first + heap_claim_bytes);
    return true;
}
bool mtrr_framebuffer_extend(uint32_t phys, uint32_t bytes)
{
    assert(phys == BAR1 && bytes <= (256u << 20));
    return wc_extend;
}
static uint32_t remap_shift;   /* round A6: a mapping that would not come back on its own VA */
void *vmm_alias_write_combined(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    assert(window && bytes <= capacity);
    mapped++; aliases++;
    return (char *)window + (phys & 4095u) + remap_shift;
}

static unsigned live_claims(const char *owner)
{
    unsigned n = 0;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r && r->owner && !strcmp(r->owner, owner) && r->state != RS_RELEASED) n++;
    }
    return n;
}
static enum res_state state_of(const char *owner)
{
    enum res_state s = RS_RELEASED;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r && r->owner && !strcmp(r->owner, owner) && r->state != RS_RELEASED) s = r->state;
    }
    return s;
}
static void board(void)
{
    command_drop = command_readback_lost = command_inaccessible = false; command_writes = 0;
    memset(cfg, 0, sizeof(cfg));
    cfg[0] = 0x004010deu;
    cfg[1] = 0x00100007u;                 /* memory and I/O decode, bus master; capabilities list */
    cfg[4] = BAR0; cfg[5] = BAR1 | 8u; cfg[6] = BAR2;
    cfg_bar_size[0] = 16u << 20; cfg_bar_size[1] = 256u << 20; cfg_bar_size[2] = 16u << 20;
    cfg[0x34 / 4] = 0;                    /* no capability (the list is empty) */
    /* Round 7: the registry's enumeration sizes the BARs (core/registry.c
     * pci_size_bars, fx-gpuplat round 5) and the glue reads pci_bar_bytes. */
    /* bootmap2 moved the production inventory from BSS to boot storage;
     * this fixture supplies that storage before simulating enumeration. */
    static struct pci_func inventory[MAX_PCI];
    static struct resource resources[MAX_RES];
    static struct irq_chain irq_chains[16];
    pci = inventory;
    res = resources;
    chains = irq_chains;
    npci = 0;
    pci[npci++] = function;
    pci_size_bars(&pci[0], pci_bar_size[0], pci_bar_flag[0]);   /* round 8: the merged registry's flags */
    assert(pci_bar_bytes(&function, 0) == (16u << 20) && pci_bar_bytes(&function, 1) == (256u << 20) &&
           pci_bar_bytes(&function, 2) == (16u << 20) && pci_bar_bytes(&function, 3) == 0);
    assert(cfg[4] == BAR0 && cfg[5] == (BAR1 | 8u) && cfg[6] == BAR2 && (cfg[1] & 0xffffu) == 7u);
    engine = (struct nv2d){.active = true, .cpu_safe = true, .device = 0x0040, .architecture = 0x40};
    engine.io = (struct nv2d_io){.read = engine_read,.write=engine_write,.read8=engine_read8,
        .now=engine_clock,.delay=engine_delay,.valid = engine_valid};
    memset(display_start,0,sizeof(display_start));engine_us=engine_vblank_reads=0;
    engine_vblank_stuck=engine_clock_frozen=false;ddx_storage_rows=768;
    static uint8_t scanout[4096 * 768];
    engine.fb = (struct fb_device){.generation = 7, .width = 1024, .height = 768, .bpp = 32, .pitch = 4096,
                                   .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,
                                   .size = 4096 * 768, .phys = BAR1, .mapped = scanout};
}

/* A PCX bridge changes PCI identity and bus protocol, not the underlying
 * GPU's instance-memory architecture. Linux nv35/nv36 use nv04 imem and
 * nv04 MMU even behind PCI Express; nv40 uses its separate RAMIN BAR. */
static void pcx_bridge(void)
{
    board();
    bool curie = getenv("NV61_PCX_CURIE") != NULL;
    bool bad_cap = getenv("NV61_BAD_CAP") && *getenv("NV61_BAD_CAP");
    function.device = curie ? 0x00f9 : 0x00fc;
    view_device = curie ? 0x0040 : 0x0322;
    board_boot0 = curie ? 0x040000a1u : 0x034000a1u;
    engine.device = view_device;
    cfg[0] = (uint32_t)function.device << 16 | 0x10de;
    /* Reserved pointer bits are masked like Linux, for both the first
     * pointer and a following link. Skip an unrelated capability. */
    cfg[0x34 / 4] = 0x43; cfg[0x40 / 4] = 0x4709; cfg[0x44 / 4] = 0x10; /* PCIe, no AGP */
    if (bad_cap) cfg[0x40 / 4] = 0x47ff; /* a header at FF terminates traversal */
    if (!curie) {
        function.bar[2] = cfg[6] = cfg_bar_size[2] = 0;
        pci_bar_size[0][2] = 0; pci_bar_flag[0][2] = 0;
    }
    pci[0] = function;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    assert(!fbdev_render3d_enter(7));
    struct nv61_config c; bool lent = false; int created = -1;
    assert(!port_up(&c, &lent, &created) && !created && lent && nv.port && port_bound);
    assert(bound_config.device == function.device && bound_config.pcie == !bad_cap && !bound_config.agp);
    assert((nv.ramin.handle >= 0) == curie);
    assert(!module_down() && !nv.lost && !heap_live && !mapped);
    assert(!live_claims("nouveau61-ramin") && !live_claims("nouveau61-mmio"));
    fbdev_render3d_leave();
    nv2d_nv61_module_release();
    printf("PCX %s: actual PCI identity/capability, GPU-selected instance memory, balanced bind/handback PASS\n",
           curie ? "NV40" : "NV34");
}

static void dma_ownership(const char *which)
{
    board(); nv.pci = &function;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    command_writes = 0;
    cfg[1] |= 0xf9000000u; /* Status W1C bits must survive word writes. */
    bool enable = !strcmp(which, "enable");
    if (enable) cfg[1] &= ~4u;
    if (!strcmp(which, "decode")) cfg[1] &= ~2u;
    command_inaccessible = !strcmp(which, "inaccessible");
    command_drop = strcmp(which, "readback") != 0;
    command_readback_lost = !command_drop;
    assert(bus_master(NULL, enable) == -EIO && nv.master);
    assert((cfg[1] & 0xffff0000u) == 0xf9100000u && command_writes == (command_inaccessible ? 0u : 1u));
    command_drop = command_readback_lost = command_inaccessible = false;
    assert(!bus_master(NULL, 0) && !nv.master && !(cfg[1] & 4u));
    assert((cfg[1] & 0xffff0000u) == 0xf9100000u);
    cfg[1] |= 2u;

    assert(!fbdev_render3d_enter(7));
    struct nv61_config c; bool lent = false; int created = -1;
    assert(!port_up(&c, &lent, &created) && lent);
    assert(!bus_master(NULL, 1) && nv.master);
    command_drop = true;
    unsigned before = heap_releases;
    assert(module_down() == -EIO && nv.lost && nv.master && !port_bound);
    assert(heap_live && heap_releases == before);
    assert(state_of("nouveau61-mmio") == RS_QUARANTINED && state_of("nouveau61-ramin") == RS_QUARANTINED);
    assert(module_down() == -EIO && nv.master && heap_live);
    assert(nv2d_nv61_owner_stop() == -EIO && nv.master && engine.lent && heap_live);
    fbdev_render3d_leave();
    printf("DMA %s: failed command/readback retains possible writer; verified disable clears it; teardown fault retains claims/heap PASS\n", which);
}

/* Round 10: the mode generation the tests run in (fbdev's, the scanout's). */
static void mode(uint32_t generation)
{
    current_generation = generation;
    fbdev_now.generation = generation;
    engine.fb.generation = generation;
}

/* Round 10: the bind at the device binding, once per mode. */
static void bind_at_detection(void)
{
    board();
    mode(7);
    log_text[0] = 0;
    unsigned before = reserves;
    const struct render3d_backend *b = nv2d_nv61_backend();
    nv2d_nv61_bind_vfs(store);
    /* nothing detected: declined, nothing pending */
    assert(b->attach(&service, NULL, 7) == -ENODEV && strstr(log_text, "reason=not_detected"));
    assert(!b->admission_pending(7) && b->prepare(7) == -ENODEV && !binds);
    /* the 2D start detects the board: the worker is queued, nothing touched */
    nv2d_nv61_detected(7, now_us, NULL);
    assert(tasks_created == 1 && worker_fn && b->admission_pending(7) && !b->admission_pending(8));
    assert(!binds && !sections && !lends && !marker_begins && strstr(log_text, "phase=queued"));
    assert(b->attach(&service, NULL, 7) == -ENODEV && strstr(log_text, "reason=bind_pending"));
    /* the desktop's first frame: the worker binds, under the session marker */
    nv2d_nv61_desktop_presented(7);
    run_worker();
    assert(binds == 1 && smokes == 1 && sections == 1 && lends == 1 && !restarts && !presenter_depth);
    assert(nv.loaded && nv.qualified && nv.qualified_generation == 7 && port_bound && !nv.lost && !nv.binding);
    uint8_t panel[128];
    assert(io.panel_edid && io.lid_open && io.panel_edid(NULL,panel,sizeof(panel))==128 && panel[0]==0x5a);
    cached_lid=0;assert(!io.lid_open(NULL));cached_lid=1;assert(io.lid_open(NULL)==1);
    cached_lid=UINT32_MAX;assert(io.lid_open(NULL)==-ENODEV);cached_lid=1;
    assert(io.system_supplied && io.system_supplied(NULL)==1);
    cached_power.status.ac=0;assert(!io.system_supplied(NULL));
    cached_power.status.ac=2;assert(io.system_supplied(NULL)==1);
    cached_power.status.ac=POWER_SOURCE_UNKNOWN;assert(io.system_supplied(NULL)==-ENODEV);
    cached_power.status.ac=1;cached_power.error=-EIO;assert(io.system_supplied(NULL)==-EIO);
    cached_power.active=false;assert(io.system_supplied(NULL)==-EIO);cached_power.active=true;
    cached_power.error=0;cached_power.active=false;assert(io.system_supplied(NULL)==1);cached_power.active=true;
    unsigned queried=panel_queries;
    nv.lost=true;
    assert(io.system_supplied(NULL)==-ENODEV);
    assert(io.panel_edid(NULL,panel,sizeof(panel))==-ENODEV && io.lid_open(NULL)==-ENODEV && panel_queries==queried);
    nv.lost=false;engine.quarantined=true;
    assert(io.panel_edid(NULL,panel,sizeof(panel))==-ENODEV && io.lid_open(NULL)==-ENODEV && panel_queries==queried);
    engine.quarantined=false;
    assert(engine.lent && !engine.active && engine.port_stop);       /* the engines stay lent */
    assert(marker_begins == 1 && marker_ends == 1 && !marker_file);  /* BEGIN, then END after the fence */
    assert(mode_pins == 1 && mode_unpins == 1 && !b->admission_pending(7));
    /* the claims live with the bind: BAR0's rest, the RAMIN BAR, the heap */
    assert(live_claims("nouveau61-mmio") == 1 && state_of("nouveau61-ramin") == RS_ACTIVE && heap_live);
    assert(!unbinds && !heap_releases && reserves == before + 3 && kernel_inits == 1);
    assert(strstr(log_text, "bind why=detection") && strstr(log_text, "result=0") && strstr(log_text, "2d=lent"));
    /* the bind logged the original hwmon inputs (no trailing newline), a
     * failed read with its error, and the summary */
    assert(attribute_reads == 3 && strstr(log_text, "nouveau61 attribute device=hwmon0 name=temp1_input value=42000\n") &&
           strstr(log_text, "nouveau61 attribute device=hwmon0 name=fan1_input error=-5") &&
           strstr(log_text, "nouveau61 attribute device=hwmon0 name=pwm1 value=128\n") &&
           !strstr(log_text, "name=temp1_crit") && !strstr(log_text, "name=update_interval") &&
           strstr(log_text, "nouveau61 hwmon devices=1 files=6 registered=1 refused=0 logged=3"));
    /* the heap: from the first MiB after the scanout to nouveau's ram_user
     * (round 9: nvkm's instance memory, 6.5 MiB here, lies above the owner's
     * 1 MiB tail) */
    assert(heap_claim_first == (3u << 20) && heap_claim_bytes == (58880u << 10) - (3u << 20));
    /* an OPEN's prepare and the self-test's probe find it bound: no second
     * bind; the probe smokes the bound module in a section of its own */
    assert(!b->prepare(7) && binds == 1 && sections == 1);
    assert(!nv2d_nv61_probe(7) && binds == 1 && smokes == 2 && sections == 2 && port_bound && nv.loaded);
    assert(strstr(log_text, "drm=qualified"));
    /* a detection of the running mode again keeps the record (no second worker) */
    nv2d_nv61_detected(7, now_us, NULL);
    assert(tasks_created == 1 && nv.loaded);
    printf("PASS nouveau61 bind at detection: queued at the 2D start, run after the desktop's first frame under "
           "the session marker (BEGIN/END), bound once with the claims and the 2D engine kept lent, the OPEN's "
           "prepare and the self-test's probe reuse it\n");
}

/* The owner stop while lent (the DOS hand-off, design 17.3): the module is
 * bound beyond the probe only after the kernel link; here a probe is
 * stopped at its smoke to leave the engines lent with the port bound. */
static void test_owner_stop(void)
{
    board();
    /* bind by hand as the probe does, without its teardown */
    assert(!fbdev_render3d_enter(7));
    nv.generation = 7;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    struct nv61_config c;
    bool lent = false;
    int created = -1;
    assert(!port_up(&c, &lent, &created) && lent && !created && nv.port == port_cookie);
    assert(live_claims("nouveau61-mmio") == 1 && state_of("nouveau61-ramin") == RS_ACTIVE && heap_live);
    /* a DRM file still open: the refusal, nothing changed */
    unbind_result = -EBUSY;
    assert(engine.port_stop(engine.port_ctx) == -EBUSY && engine.lent && port_bound && nv.port);
    assert(live_claims("nouveau61-ramin") == 1 && heap_live && !nv.lost);
    unbind_result = 0;
    assert(!engine.port_stop(engine.port_ctx) && !engine.lent && !port_bound && !nv.port && !nv.lost);
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin") && !heap_live && !mapped);
    fbdev_render3d_leave();
    printf("PASS nouveau61 owner stop: refused while a file is open (nothing changed), then unbound with every "
           "claim released and the engines given back\n");
}

/* Round 8: the module's ioremaps of BAR1 (linuxdrm/mem.c ldrm_ioremap ->
 * owner io_map) while the port is bound. */
static void test_io_map(void)
{
    board();
    assert(!fbdev_render3d_enter(7));
    nv.generation = 7;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    struct nv61_config c;
    bool lent = false;
    int created = -1;
    assert(!port_up(&c, &lent, &created) && lent);
    const struct linuxdrm_owner *o = &bound_owner;
    uint32_t heap = o->vram_first, top = o->vram_first + o->vram_bytes;
    unsigned refusals = nv.io.refusals, wc = nv.io.wc, uc = nv.io.uc, maps_before = mapped;
    uint64_t reserved_before = reserved_bytes;
    /* the 2D owner's scanout, its tail and the other BARs are refused */
    assert(!o->io_map(o->io_ctx, 1, 0, 4096, LINUXDRM_CACHING_WC));
    assert(!o->io_map(o->io_ctx, 1, heap - 4096, 8192, LINUXDRM_CACHING_WC));
    assert(!o->io_map(o->io_ctx, 1, top - 4096, 8192, LINUXDRM_CACHING_WC));
    assert(!o->io_map(o->io_ctx, 1, top, 4096, LINUXDRM_CACHING_WC));
    assert(!o->io_map(o->io_ctx, 1, top + 0x10000, 4096, LINUXDRM_CACHING_WC));   /* the owner's tail */
    assert(!o->io_map(o->io_ctx, 0, heap, 4096, LINUXDRM_CACHING_UC));
    assert(!o->io_map(o->io_ctx, 2, 0, 4096, LINUXDRM_CACHING_UC));
    assert(!o->io_map(o->io_ctx, 1, heap, 0, LINUXDRM_CACHING_WC));
    assert(nv.io.refusals == refusals + 8 && mapped == maps_before && strstr(log_text, "outside the 3D heap"));
    /* a fence page (TTM kmap, write-combined as nouveau's arch_phys_wc_add) */
    void *a = o->io_map(o->io_ctx, 1, heap + 0x3000, 4096, LINUXDRM_CACHING_WC);
    assert(a && nv.io.wc == wc + 1 && aliases == 1 && reserved_bytes == reserved_before + NV61_IO_WINDOW);
    /* an uncached request stays uncached; a page offset is kept */
    void *b = o->io_map(o->io_ctx, 1, heap + 0x10010, 100, LINUXDRM_CACHING_UC);
    assert(b && ((uintptr_t)b & 4095u) == 0x10 && nv.io.uc == uc + 1 && aliases == 1);
    /* no write-combining range: uncached */
    wc_extend = false;
    void *d = o->io_map(o->io_ctx, 1, heap + 0x20000, 3u << 20, LINUXDRM_CACHING_WC);
    assert(d && nv.io.uc == uc + 2);
    wc_extend = true;
    /* the window is bounded: a view larger than what is left is refused */
    assert(!o->io_map(o->io_ctx, 1, heap, NV61_IO_WINDOW, LINUXDRM_CACHING_WC));
    assert(nv.io.live == 3 && nv.io.pages_live == 2 + 2 + 769);
    o->io_unmap(o->io_ctx, b, 100);
    o->io_unmap(o->io_ctx, d, 3u << 20);
    assert(nv.io.live == 1 && nv.io.pages_live == 2);
    /* a 12 MiB present view fits beside the fence page; the window is reused
     * (reserved once per boot) */
    void *v = o->io_map(o->io_ctx, 1, heap + (1u << 20), 12u << 20, LINUXDRM_CACHING_WC);
    assert(v && reserved_bytes == reserved_before + NV61_IO_WINDOW);
    o->io_unmap(o->io_ctx, v, 12u << 20);
    /* the module "leaks" the fence page: revoked at the clean unbind, before
     * the heap claim goes */
    assert(engine.port_stop(engine.port_ctx) == 0 && !port_bound && !heap_live);
    assert(nv.io.live == 0 && nv.io.leaked == 1 && !mapped && maps_before == 2);
    fbdev_render3d_leave();
    (void)a;
    printf("PASS nouveau61 io_map: BAR1 lent whole with no whole mapping; the module's ioremaps mapped on demand "
           "inside the 3D heap only (scanout, tail, other BARs refused), WC where the kernel can, UC when asked or "
           "without a WC range, the window bounded and reserved once, a leaked mapping revoked at the unbind\n");
}

/* Round 8: the render3d backend's lifecycle; round 10: on the module bound
 * at detection (bind_at_detection ran before). */
static void test_backend(void)
{
    log_text[0] = 0;
    const struct render3d_backend *b = nv2d_nv61_backend();
    assert(b && b->drm == &linuxdrm_ciuki_driver && b->reserve && b->unreserve && b->prepare &&
           b->admission_pending && !b->features);
    assert(nv.loaded && port_bound && engine.lent);
    unsigned sections_before = sections, lends_before = lends, restarts_before = restarts;
    memset(&service, 0, sizeof(service));
    assert(b->qualified(NULL, 7) && !b->qualified(NULL, 8));
    assert(b->attach(&service, NULL, 8) == -ENODEV);
    assert(!b->attach(&service, NULL, 7) && service.backend == b && registers == 1 && hooks == 1);
    assert(registered.device == nv61_device(port_cookie));
    assert(b->attach(&service, NULL, 7) == -EBUSY);
    /* QUERY: the client's lease, CG_FAMILY_NV30 */
    struct ciuki_w32_render3d_args a = {.width = 640, .height = 480, .format = 32, .levels = 24};
    struct ciuki_drm_info info;
    assert(!registered.layout(NULL, &service, &a, &info));
    assert(info.driver == 12 && info.chipset == 0x0040 && info.width == 640 && info.color_bits == 32 &&
           info.depth_bits == 24 && info.generation == 7);
    a.format = 16;
    assert(registered.layout(NULL, &service, &a, &info) == -EOPNOTSUPP);   /* not the mode's pixel size */
    a.format = 32; a.width = 2048;
    assert(registered.layout(NULL, &service, &a, &info) == -EINVAL);       /* larger than the mode */
    a.width = 640;
    /* three GL programs: OPEN and CLOSE are files on the bound device - no
     * presenter section, no bind, no unbind, the 2D engine stays lent */
    for (unsigned i = 0; i < 3; i++) {
        assert(!b->prepare(7) && !b->reserve(NULL));
        client_open = true;
        client_open = false;
        b->unreserve(NULL);
    }
    assert(binds == 1 && !unbinds && sections == sections_before && lends == lends_before &&
           restarts == restarts_before && port_bound && engine.lent && nv.r3.opens == 3 && nv.r3.closes == 3);
    /* PRESENT: the writers' wait, the pin (nv61_cpu_reach), the rows on the
     * leased scanout, the pin released */
    assert(!b->reserve(NULL));
    client_open = true;
    for (unsigned i = 0; i < 64 * 48; i++) client_pixels[i] = 0xff000000u | i;
    struct ciuki_drm_present pr = {.handle = 5, .offset = 0, .pitch = 64 * 4, .width = 64, .height = 48, .cpp = 4};
    struct ciuki_drm_info lease = info;
    assert(!registered.present_bo(NULL, client_file, &pr, &lease) && cpu_preps == 1 && presents_seen == 1);
    assert(reaches == 1 && pin_releases == 1 && sections == sections_before + 1);
    assert(!memcmp(engine.fb.mapped + 47 * engine.fb.pitch, client_pixels + 47 * 64, 64 * 4));
    pr.cpp = 2;
    assert(registered.present_bo(NULL, client_file, &pr, &lease) == -EINVAL && cpu_preps == 1);
    pr.cpp = 4;
    /* no room below BAR1 for the object: refused before the view, nothing
     * pinned, nothing copied, the port kept */
    reach_result = -ENOMEM;
    assert(registered.present_bo(NULL, client_file, &pr, &lease) == -ENOMEM && cpu_preps == 2);
    assert(presents_seen == 1 && pin_releases == 1 && !nv.lost && nv.r3.present_failures == 1);
    reach_result = 0;
    presents_seen = cpu_preps;   /* keep the stubs' pairing (the refused PRESENT had no view) */
    if (getenv("NV61_PRESENT_RELEASE")) {
        bool view_failure = !strcmp(getenv("NV61_PRESENT_RELEASE"), "view");
        view_end_error = view_failure ? -EBUSY : 0;
        pin_end_error = view_failure ? 0 : -EIO;
        unsigned completed = nv.r3.presents;
        int error = view_failure ? -EBUSY : -EIO;
        assert(registered.present_bo(NULL, client_file, &pr, &lease) == error);
        assert(nv.lost && nv.r3.last_error == error && nv.r3.presents == completed);
        assert(nv.present_pin == &pin_token && pin_releases == 1);
        assert(!!nv.present_view.pixels == view_failure);
        assert(registered.present_bo(NULL, client_file, &pr, &lease) == -ENODEV);
        puts("PRESENT release: error propagated, no success, view/pin retained, later calls refused PASS");
        return;
    }
    /* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
     * drawable's client (adapter.h present_window_bo): its recorded 640x480
     * plane into the boxes of a window at 100,50 on the 1024x768 scanout,
     * lower right part covered: box 1 (100,50)-(420,530), box 2
     * (420,50)-(740,290); the same writers' wait, pin and view as present_bo,
     * one presenter section; every scanout pixel compared. */
    {
        assert(registered.present_window_bo);
        for (unsigned i = 0; i < 640 * 480; i++) client_pixels[i] = 0xff000000u | (i * 2654435761u >> 8);
        memset(engine.fb.mapped, 0, engine.fb.size);
        /* Round 25: handle 6 is not the client's object (the handle stubs
         * accept 5 only): the window present uses the held frame alone. */
        struct ciuki_drm_present wr = {.handle = 6, .offset = 0, .pitch = 640 * 4, .width = 640, .height = 480, .cpp = 4};
        struct ciuki_drm_info wl = info;
        const uint32_t rects[2][6] = {{0, 0, 100, 50, 320, 480}, {320, 0, 420, 50, 320, 240}};
        struct fb_device screen = engine.fb;
        unsigned preps0 = cpu_preps, sections0 = sections, reaches0 = reaches;
        assert(!registered.present_window_bo(NULL, client_file, FRAME, &wr, &wl, &screen, rects, 2));
        assert(cpu_preps == preps0 + 1 && presents_seen == cpu_preps && reaches == reaches0 + 1 &&
               pin_releases == reaches && sections == sections0 + 1);
        unsigned bad = 0;
        for (unsigned y = 0; y < 768; y++)
            for (unsigned x = 0; x < 1024; x++) {
                bool in = (x >= 100 && x < 420 && y >= 50 && y < 530) || (x >= 420 && x < 740 && y >= 50 && y < 290);
                uint32_t want = in ? client_pixels[(y - 50) * 640 + (x - 100)] : 0, got;
                memcpy(&got, engine.fb.mapped + (size_t)y * engine.fb.pitch + x * 4u, 4);
                bad += got != want;
            }
        assert(!bad);
        /* Refused before the writers' wait: another screen, another depth,
         * a rectangle beyond the plane or the scanout. */
        struct fb_device other = screen;
        other.width = 800;
        assert(registered.present_window_bo(NULL, client_file, FRAME, &wr, &wl, &other, rects, 2) == -EACCES);
        struct ciuki_drm_present w16 = wr;
        w16.cpp = 2;
        assert(registered.present_window_bo(NULL, client_file, FRAME, &w16, &wl, &screen, rects, 2) == -EACCES);
        const uint32_t beyond[1][6] = {{321, 0, 420, 50, 320, 240}};
        assert(registered.present_window_bo(NULL, client_file, FRAME, &wr, &wl, &screen, beyond, 1) == -EINVAL);
        const uint32_t off_screen[1][6] = {{0, 0, 800, 50, 320, 240}};
        assert(registered.present_window_bo(NULL, client_file, FRAME, &wr, &wl, &screen, off_screen, 1) == -EINVAL);
        /* No box: the idle proof alone (every copy completed in its request). */
        assert(!registered.present_window_bo(NULL, client_file, FRAME, &wr, &wl, &screen, rects, 0));
        assert(cpu_preps == preps0 + 1 && sections == sections0 + 1 && !nv.lost);
        /* Round 25: no held object is refused before the wait; a record whose
         * rows end beyond the held object's view is refused after it (the
         * view and the pin released, nothing copied). */
        assert(registered.present_window_bo(NULL, client_file, NULL, &wr, &wl, &screen, rects, 2) == -EINVAL);
        assert(cpu_preps == preps0 + 1);
        struct ciuki_drm_present past = wr;
        past.offset = 4;
        unsigned releases0 = pin_releases;
        assert(registered.present_window_bo(NULL, client_file, FRAME, &past, &wl, &screen, rects, 2) == -EINVAL);
        assert(cpu_preps == preps0 + 2 && presents_seen == cpu_preps && pin_releases == releases0 + 1 &&
               sections == sections0 + 1 && !nv.lost);
        printf("PASS nouveau61 window present (fx-gpuhist round 24): the recorded 640x480 plane into two boxes of a window "
               "at 100,50 on 1024x768 after the writers' wait and pin, one section, every pixel compared; another "
               "screen or depth, a rectangle beyond the plane or the scanout refused before the wait; no box is the "
               "idle proof alone\n");
    }
    /* fx-gpuhist round 26 (lead decision 2): the 5:6:5 frame on a 5:5:5 desktop (the reverse for a 5:6:5 screen) is
     * converted INSIDE the copy: the same writers' wait, pin and view as the plain copy, then drm_convert_copy from the
     * frame's view into the scanout; the screen holds drm_pixel_0565_to_1555(frame) in the boxes and the old pixels
     * outside; the equal layout keeps the plain row copy. The owner's own view of the screen is made a 16 bpp one for
     * the block. */
    {
        struct fb_device saved = nv.view.fb;
        nv.view.fb.bpp = 16; nv.view.fb.pitch = 1024u * 2u; nv.view.fb.green_size = 5; nv.view.fb.red_size = 5;
        nv.view.fb.blue_size = 5; nv.view.fb.red_pos = 10; nv.view.fb.green_pos = 5; nv.view.fb.blue_pos = 0;
        uint16_t *frame16 = (uint16_t *)(void *)client_pixels;
        for (unsigned i = 0; i < 640 * 480; i++) frame16[i] = (uint16_t)(i * 40503u + (i >> 5));
        struct ciuki_drm_present wr = {.handle = 6, .offset = 0, .pitch = 640 * 2, .width = 640, .height = 480, .cpp = 2};
        struct ciuki_drm_info wl = info;
        const uint32_t rects[2][6] = {{0, 0, 100, 50, 320, 480}, {320, 0, 420, 50, 320, 240}};
        struct fb_device screen = nv.view.fb;
        memset(engine.fb.mapped, 0x5a, 1024u * 768u * 2u);
        uint8_t *keep = malloc(1024u * 768u * 2u);
        assert(keep);
        memcpy(keep, engine.fb.mapped, 1024u * 768u * 2u);
        unsigned preps0 = cpu_preps, sections0 = sections, reaches0 = reaches;
        const unsigned m0555 = DRM_CONVERT_0565_TO_1555;
        assert(registered.present_window_convert);
        assert(drm_frame_conversion(&screen, false) == m0555);
        assert(!registered.present_window_convert(NULL, client_file, FRAME, &wr, &wl, &screen, rects, 2, m0555));
        assert(cpu_preps == preps0 + 1 && presents_seen == cpu_preps && reaches == reaches0 + 1 &&
               pin_releases == reaches && sections == sections0 + 1);
        unsigned bad = 0;
        for (unsigned y = 0; y < 768; y++)
            for (unsigned x = 0; x < 1024; x++) {
                bool in = (x >= 100 && x < 420 && y >= 50 && y < 530) || (x >= 420 && x < 740 && y >= 50 && y < 290);
                uint16_t got, old;
                memcpy(&got, engine.fb.mapped + (size_t)y * 2048u + x * 2u, 2);
                memcpy(&old, keep + (size_t)y * 2048u + x * 2u, 2);
                bad += got != (in ? drm_pixel_0565_to_1555(frame16[(y - 50) * 640 + (x - 100)]) : old);
            }
        assert(!bad);
        /* the reverse desktop (5:6:5 screen, frames read as 5:5:5) and its mode must agree with the screen */
        assert(registered.present_window_convert(NULL, client_file, FRAME, &wr, &wl, &screen, rects, 2,
                                                 DRM_CONVERT_1555_TO_0565) == -EINVAL);
        screen.green_size = 6;
        assert(drm_frame_conversion(&screen, false) == DRM_CONVERT_NONE &&
               registered.present_window_convert(NULL, client_file, FRAME, &wr, &wl, &screen, rects, 2, m0555) == -EINVAL);
        screen.green_size = 5;
        /* the refusals of the plain window copy hold, before the wait */
        struct fb_device other = screen;
        other.width = 800;
        assert(registered.present_window_convert(NULL, client_file, FRAME, &wr, &wl, &other, rects, 2, m0555) == -EACCES);
        const uint32_t beyond[1][6] = {{321, 0, 420, 50, 320, 240}};
        assert(registered.present_window_convert(NULL, client_file, FRAME, &wr, &wl, &screen, beyond, 1, m0555) == -EINVAL &&
               cpu_preps == preps0 + 1);
        assert(registered.present_window_convert(NULL, client_file, NULL, &wr, &wl, &screen, rects, 2, m0555) == -EINVAL);
        /* a 5:6:5 desktop leaves the frame to the plain copy: a lease's PRESENT (present_bo) converts, equal layouts copy */
        presents_seen = cpu_preps;
        nv.view.fb.green_size = 6; nv.view.fb.red_pos = 11;
        {
            struct ciuki_drm_present pr = {.handle = 5, .offset = 0, .pitch = 64 * 2, .width = 64, .height = 48, .cpp = 2};
            struct ciuki_drm_info lease = info;
            for (unsigned i = 0; i < 64 * 48; i++) frame16[i] = (uint16_t)(i * 2654u);
            memcpy(engine.fb.mapped, keep, 1024u * 768u * 2u);
            assert(!registered.present_bo(NULL, client_file, &pr, &lease));
            for (unsigned y = 0; y < 48; y++)
                for (unsigned x = 0; x < 64; x++) {
                    uint16_t got;
                    memcpy(&got, engine.fb.mapped + (size_t)y * 2048u + x * 2u, 2);
                    assert(got == (uint16_t)frame16[y * 64 + x]);   /* equal layout: the plain copy, bytes unchanged */
                }
            nv.view.fb.green_size = 5; nv.view.fb.red_pos = 10;
            presents_seen = cpu_preps;
            assert(!registered.present_bo(NULL, client_file, &pr, &lease));
            for (unsigned y = 0; y < 48; y++)
                for (unsigned x = 0; x < 64; x++) {
                    uint16_t got;
                    memcpy(&got, engine.fb.mapped + (size_t)y * 2048u + x * 2u, 2);
                    assert(got == drm_pixel_0565_to_1555(frame16[y * 64 + x]));
                }
        }
        free(keep);
        nv.view.fb = saved;
        presents_seen = cpu_preps;
        printf("PASS nouveau61 converted window present (fx-gpuhist round 26): the 5:6:5 plane converted into the boxes of a "
               "5:5:5 scanout after the writers' wait and pin, one section, every pixel compared, the old pixels outside "
               "kept; the mode must be the screen's; a lease's PRESENT converts too, an equal layout copies unchanged\n");
    }
    /* the owner stop (DOS hand-off, a mode change) with the client open:
     * the client closed, the module unbound, the claims and the heap
     * released, the engines back to the 2D owner's stop */
    assert(!fbdev_render3d_enter(7));   /* nv2d's stop holds the presenter */
    unsigned restarts_stop = restarts, revokes_stop = revokes;
    assert(!engine.port_stop(engine.port_ctx));
    fbdev_render3d_leave();
    assert(!client_open && !nv.loaded && !port_bound && !nv.qualified && closes == 1 && unregisters == 1 &&
           !lost_services && unbinds == 1 && revokes == revokes_stop + 2 && !mapped);
    assert(restarts == restarts_stop && !engine.lent && !heap_live && !nv.consumer && !nv.detected);
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin"));
    /* the same generation is not bound again; the next mode's 2D start is */
    memset(&service, 0, sizeof(service));
    assert(b->attach(&service, NULL, 7) == -ENODEV && b->prepare(7) == -ENODEV);
    engine.active = true;               /* the mode set's 2D start (adapter.c start) */
    mode(8);
    log_text[0] = 0;
    nv2d_nv61_detected(8, now_us, NULL);   /* the worker of generation 7 finished: reaped, a new one */
    assert(tasks_created == 2 && b->admission_pending(8));
    nv2d_nv61_desktop_presented(8);
    run_worker();
    assert(binds == 2 && nv.loaded && nv.qualified_generation == 8 && port_bound && engine.lent && heap_live);
    assert(marker_begins == 2 && marker_ends == 2 && !marker_file);
    assert(!b->attach(&service, NULL, 8) && registers == 2);
    /* the stop of generation 8, without a client */
    assert(!fbdev_render3d_enter(8));
    assert(!engine.port_stop(engine.port_ctx));
    fbdev_render3d_leave();
    assert(!nv.loaded && !port_bound && unbinds == 2 && !heap_live && closes == 2);
    printf("PASS nouveau61 render3d backend: CG_FAMILY_NV30 layouts on the bound module, three GL programs' OPEN "
           "and CLOSE without a section, bind or unbind, PRESENT pinned through nv61_cpu_reach (a refused reach "
           "copies nothing), the owner stop closes the client and unbinds, the next mode binds again\n");
}

/* Round 10: a GL program's OPEN before the worker ran binds at once (the
 * prepare hook); the worker then finds it bound. A busy presenter is waited
 * for in 1 ms steps. */
static void prepare_first(void)
{
    const struct render3d_backend *b = nv2d_nv61_backend();
    engine.active = true;
    mode(9);
    log_text[0] = 0;
    nv2d_nv61_detected(9, now_us, NULL);
    assert(tasks_created == 3 && b->admission_pending(9));
    unsigned sleeps_before = sleeps;
    enter_busy = 3;                     /* the desktop is drawing */
    assert(!b->prepare(9) && binds == 3 && nv.loaded && nv.qualified_generation == 9 && !enter_busy);
    assert(sleeps == sleeps_before + 3 && strstr(log_text, "bind why=open") && marker_begins == 3 &&
           marker_ends == 3);
    nv2d_nv61_desktop_presented(9);
    run_worker();                       /* finds the module bound: no second bind */
    assert(binds == 3 && nv.loaded && marker_begins == 3);
    assert(!fbdev_render3d_enter(9));
    assert(!engine.port_stop(engine.port_ctx));
    fbdev_render3d_leave();
    assert(!nv.loaded && !port_bound && unbinds == 3);
    /* a presenter that stays busy: bounded, nothing bound, the attempt ended */
    engine.active = true;
    mode(10);
    nv2d_nv61_detected(10, now_us, NULL);
    enter_busy = NV61_SECTION_TRIES + 5;
    assert(b->prepare(10) == -EBUSY && !nv.loaded && binds == 3 && !engine.lent && engine.active);
    assert(marker_begins == 4 && marker_ends == 4 && !marker_file && nv.failed != 10);
    enter_busy = 0;
    nv2d_nv61_desktop_presented(10);
    run_worker();                       /* the retry binds */
    assert(nv.loaded && binds == 4 && marker_ends == 5);
    assert(!fbdev_render3d_enter(10));
    assert(!engine.port_stop(engine.port_ctx));
    fbdev_render3d_leave();
    engine.active = true;
    mode(7);
    printf("PASS nouveau61 bind at the first OPEN: before the worker the OPEN's prepare binds (a busy presenter "
           "waited for in 1 ms steps), the worker then finds it bound; a presenter busy past the bound refuses "
           "with nothing bound and the attempt ended, the worker's retry binds\n");
}

/* Round 10: Windows 98 Automatic Skip Driver: a marker an earlier boot left
 * (its bind never ended) or a failed store keeps 3D off for this boot with
 * nothing touched; a failed bind gives the engines back and is not retried
 * in its mode. */
static void retained_and_failed(void)
{
    const struct render3d_backend *b = nv2d_nv61_backend();
    board();
    engine.active = true;
    mode(11);
    log_text[0] = 0;
    marker_file = true;                 /* the previous boot hung inside the bind */
    unsigned begins = marker_begins, binds_start = binds;
    nv2d_nv61_detected(11, now_us, NULL);
    nv2d_nv61_desktop_presented(11);
    run_worker();
    assert(nv.loaded && !nv.lost && binds == binds_start + 1 && engine.lent);
    assert(!marker_file && marker_begins == begins);
    assert(strstr(log_text, "admission=unchanged") && !b->admission_pending(11) && !b->prepare(11));
    assert(!nv2d_nv61_owner_stop());
    /* A failed store is diagnostic too; the real fence must still complete. */
    marker_file = false; marker_error = -EIO;
    board();
    mode(12);
    nv2d_nv61_detected(12, now_us, NULL);
    assert(!b->prepare(12) && nv.loaded && !nv.lost && binds == binds_start + 2);
    assert(nv.retained && !strcmp(nv.r3.reason, "bound"));
    assert(!nv2d_nv61_owner_stop());
    marker_error = 0;
    board();
    /* a failed bind (nouveau's probe refused): the engines back, the claims
     * released, the attempt ended, no retry in this mode */
    mode(13);
    log_text[0] = 0;
    nv2d_nv61_detected(13, now_us, NULL);
    unsigned restarts_before = restarts;
    bind_result = -ENODEV;
    assert(b->prepare(13) == -ENODEV && !nv.loaded && !nv.lost && nv.failed == 13);
    assert(restarts == restarts_before + 1 && engine.active && !engine.lent && !heap_live && !marker_file);
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin"));
    unsigned binds_before = binds;
    assert(b->prepare(13) == -ENODEV && binds == binds_before && !b->admission_pending(13));
    nv2d_nv61_desktop_presented(13);    /* no worker for a failed mode */
    assert(binds == binds_before);
    bind_result = 0;
    mode(7);
    printf("PASS nouveau61 session marker: earlier attempts and store failures are diagnostic; functional bring-up admits; "
           "a failed bind takes the 2D engine back, releases "
           "the claims, ends the attempt and is not retried in its mode\n");
}

/* Round 8: the kernel's virtual budget of the port (core/vmm.c MMIO region
 * 0xF8000000-0xFF800000, 120 MiB, never freed): BAR0's rest, the RAMIN BAR,
 * the cookie range and the io window; the heap is never mapped whole. */
static void va_budget(void)
{
    uint64_t port = (16u << 20) - 0x810000u + (16u << 20) + nv.cookie_capacity + NV61_IO_WINDOW;
    assert(reserved_bytes == port && port <= (92u << 20));
    printf("PASS nouveau61 virtual budget: %llu KiB of the kernel's 120 MiB MMIO region (BAR0 rest, RAMIN BAR, "
           "cookie %u KiB, io window %u KiB; no whole-heap window)\n", (unsigned long long)(port >> 10),
           nv.cookie_capacity >> 10, NV61_IO_WINDOW >> 10);
}

static void lost_unbind(void)
{
    const struct render3d_backend *b = nv2d_nv61_backend();
    board();
    engine.active = true;
    mode(14);
    log_text[0] = 0;
    unsigned restarts_before = restarts, heap_before = heap_releases, ends = marker_ends, binds_start = binds;
    smoke_result = -ETIMEDOUT; unbind_result = -EIO;
    nv2d_nv61_detected(14, now_us, NULL);
    /* generation 12's worker (queued by its detection, never released by a
     * frame of its own) still holds the shared worker: the start could not
     * queue (the first OPEN would bind); the next desktop frame releases the
     * old worker, which ends on the mode change, and a later frame queues
     * this generation's */
    assert(!nv.queued && worker_fn && strstr(log_text, "deferred to the first OPEN"));
    nv2d_nv61_desktop_presented(14);
    run_worker();
    assert(strstr(log_text, "reason=mode_changed") && !nv.loaded && binds == binds_start);
    nv2d_nv61_desktop_presented(14);
    assert(nv.queued && worker_fn);
    run_worker();
    assert(nv.lost && port_bound && !nv.loaded && engine.lent == false && restarts == restarts_before);
    /* claims of a lost port: quarantined, never released; the heap retained */
    assert(state_of("nouveau61-mmio") == RS_QUARANTINED && state_of("nouveau61-ramin") == RS_QUARANTINED);
    assert(heap_live && heap_releases == heap_before && !mapped);
    /* the marker stays: the next boot counts the attempt */
    assert(marker_file && marker_ends == ends);
    assert(strstr(log_text, "lost=1"));
    /* a lost port is never bound or probed again */
    assert(nv2d_nv61_probe(14) == -ENODEV && b->prepare(14) == -ENODEV);
    printf("PASS nouveau61 lost bind: claims quarantined (not released), heap retained, no take-back, the session "
           "marker kept for the next boot, never bound or probed again\n");
}

/* Round 9 (design 21.1-21.2): layout's heap ends at the smaller of the 2D
 * window's tail and nouveau's ram_user, which nv61_ram_user computes as
 * nvkm does (the module test checks it against the bound module's own). */
static void heap_layout(void)
{
    static const struct {
        const char *name;
        uint32_t boot0, vram, units, window;
        uint16_t device;
        uint32_t end;
    } cases[] = {
        /* NV40, 6 units: (0x6aa0 * 6 + 16 KiB) * 32 + 1 MiB = 6.5 MiB */
        {"NV40 64 MiB", 0x040000a1u, 64u << 20, 0x3f00u, 64u << 20, 0x0040, 64u * 1024 * 1024 - 6656u * 1024},
        /* NV34: nv04 instmem, 512 KiB, above the 128 KiB tail */
        {"NV34 64 MiB", 0x034000a1u, 64u << 20, 0, 64u << 20, 0x0322, 64u * 1024 * 1024 - 512u * 1024},
        /* G71 (NV49) 512 MiB behind a 256 MiB BAR1: the window's tail */
        {"G71 512 MiB, 256 MiB BAR1", 0x049000a1u, 512u << 20, 0xff00u, 256u << 20, 0x0291, 255u << 20},
        /* G70 (NV47) 256 MiB, 8 units: (0x4a40 * 8 + 16 KiB) * 32 + 1 MiB */
        {"G70 256 MiB", 0x047000a1u, 256u << 20, 0xff00u, 256u << 20, 0x0091,
         256u * 1024 * 1024 - (((0x4a40u * 8 + 16384u) * 32u + (1u << 20) + 4095u) & ~4095u)},
    };
    board();
    /* This isolated layout fixture starts at port_up's post-stop boundary.
     * Real detection/OPEN/DDX callers below must reach this state through
     * nv2d_nv61_lend before their first heap claim. */
    engine.active=false;engine.lent=true;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        board_boot0 = cases[i].boot0; board_vram = cases[i].vram; board_units = cases[i].units;
        view_window = cases[i].window; view_device = cases[i].device;
        assert(!nv2d_mesa_view(&nv.view) && !nv.heap && !heap_live);
        int e = layout();
        if (e || heap_claim_first != (3u << 20) || heap_claim_first + heap_claim_bytes != cases[i].end) {
            fprintf(stderr, "FAIL heap layout %s: e=%d heap %x+%x, want end %x\n", cases[i].name, e,
                    heap_claim_first, heap_claim_bytes, cases[i].end);
            abort();
        }
        nv.heap = false; heap_live = false;
    }
    /* a chipset nvkm's ram_user is not known for: no heap (bounded) */
    board_boot0 = 0x025000a1u;
    assert(!nv2d_mesa_view(&nv.view) && layout() == -ENOSPC && !nv.heap && !heap_live);
    board_boot0 = 0x040000a1u; board_vram = VRAM; board_units = 0x3f00u; view_window = VRAM; view_device = 0x0040;
    memset(&nv.view, 0, sizeof(nv.view));
    engine.lent=false;engine.active=true;
    printf("PASS nouveau61 heap layout: ends at nouveau's ram_user (NV40 6.5 MiB, NV34 512 KiB, G70 instance "
           "memory) or at the 2D window's tail of a 512 MiB board behind a 256 MiB BAR1\n");
}

static void production_ddx(void)
{
    board(); mode(7);
    bool color555=getenv("NV61_DDX_555") && *getenv("NV61_DDX_555");
    if(color555) {
        engine.fb.bpp=16; engine.fb.red_size=engine.fb.green_size=engine.fb.blue_size=5;
        engine.fb.red_pos=10; engine.fb.green_pos=5;
    }
    assert(!fbdev_render3d_enter(7));
    const struct accel_ops *ops=nv2d_nv61_port->start(&engine.fb);
    if(color555) {
        assert(!ops && display_binds==1 && ddx_opens==1 && ddx_enters==1 && ddx_destroys==1);
        assert(!nv.published && !nv.ddx && !port_bound && !nv.port && !engine.lent && engine.cpu_safe);
        assert(!r3_qualified(7) && !nv2d_nv61_port->fallback());
        puts("nv2d production DDX: RGB555 requests depth 15, upstream refusal unwinds without publication or 3D admission PASS");
        fbdev_render3d_leave(); return;
    }
    assert(ops && display_binds==1 && ddx_opens==1 && ddx_enters==1 && nv.published && nv.qualified);
    assert(ops->capabilities(NULL)==3 && ops->cpu_ready(NULL));
    struct fb_rect rect={2,3,8,8};
    engine.quarantined=true;
    assert(!ops->cpu_ready(NULL) && !ops->capabilities(NULL) && ops->fill_rect(NULL,&rect,0)<0);
    engine.quarantined=false;
    assert(!ops->fill_rect(NULL,&rect,0x12345678) && !ops->copy_rect(NULL,&rect,20,20));
    uint32_t pixel;memcpy(&pixel,ddx_pixels+20*4096+20*4,4);assert(pixel==0x12345678);
    struct accel_cursor cursor={.mask={0xc0000000u},.image={0x80000000u},.exact_rgb=true,
        .background_rgb=0x123456,.foreground_rgb=0xabcdef};
    assert(!ops->cursor_set(NULL,&cursor) && !ops->cursor_move(NULL,-1,7));
    assert(!ops->cursor_show(NULL,true) && !ops->cursor_off(NULL));
    uint32_t first=0,last=ops->offscreen(NULL,&first);assert(first==768 && last==3072);
    struct fb_rect back={3,769,8,7},over={0,3071,2,2};
    assert(!ops->fill_rect(NULL,&back,0x765432));memcpy(&pixel,ddx_pixels+769*4096+3*4,4);assert(pixel==0x765432);
    assert(!ops->copy_rect(NULL,&back,3,30));memcpy(&pixel,ddx_pixels+30*4096+3*4,4);assert(pixel==0x765432);
    assert(ops->fill_rect(NULL,&over,0)==-EOPNOTSUPP && !nv.lost);
    uint32_t upload[8*7];for(unsigned i=0;i<8*7;i++)upload[i]=0x123456;
    unsigned upload_drains=framebuffer_drains;
    assert(!ops->write_rect(NULL,&back,&back,upload,8*4) && framebuffer_drains==upload_drains+1);
    memcpy(&pixel,ddx_pixels+769*4096+3*4,4);assert(pixel==0x123456);
    assert(ops->write_rect(NULL,&over,&over,upload,8*4)==-EOPNOTSUPP && framebuffer_drains==upload_drains+1);
    assert(ops->flip(NULL,767,false)==-EINVAL && ops->flip(NULL,2305,false)==-EINVAL);
    unsigned mode_sets=ddx_enters;assert(!ops->flip(NULL,768,true));
    assert(display_start[0]==nv.heap_first+768*4096 && ddx_enters==mode_sets);
    ops->panic_home(NULL);assert(display_start[0]==nv.heap_first && !nv.scanout_row);
    engine_vblank_stuck=engine_clock_frozen=true;assert(ops->wait_vblank(NULL)==-ETIMEDOUT);
    engine_vblank_stuck=engine_clock_frozen=false;
    assert(!ops->resident_release(NULL) && !nv.resident_enabled);
    assert(ops->fill_rect(NULL,&back,0)==-EOPNOTSUPP && !nv.lost);
    if(getenv("NV61_DDX_FAULT") && *getenv("NV61_DDX_FAULT")) {
        ddx_error=-ETIMEDOUT;
        assert(ops->fill_rect(NULL,&rect,0)<0 && nv.lost && !ops->cpu_ready(NULL));
        assert(ops->stop(NULL)<0 && port_bound && nv.ddx && nv.published && !ddx_destroys);
        assert(nv2d_nv61_port->fallback()==ops && ops->copy_rect(NULL,&rect,20,20)<0);
        puts("nv2d production DDX: fault retains scanout/device/files, CPU and submissions refused PASS");
    } else {
        assert(!ops->stop(NULL) && !port_bound && !nv.ddx && !nv.published && !engine.lent && ddx_destroys==1);
        memcpy(&pixel,engine.fb.mapped+20*4096+20*4,4);assert(pixel==0x12345678);
        assert(!nv2d_nv61_port->fallback());
        puts("nv2d production DDX: KMS bind, borrowed front, 2D ops, stop withdraws before destroy/unbind PASS");
    }
    fbdev_render3d_leave();
}

/* ---- fx-nvops round A6 (design section 33): Stand by, retained ------------
 * display.c's kept path: the accelerator's power(false) under the
 * presenter, then the driver's (nv2d_driver.power -> the port's power)
 * outside it; the resume in the reverse order. */
static void power_start(uint32_t generation, unsigned bpp)
{
    mode(generation);
    if (bpp == 16) {
        engine.fb.bpp = 16; engine.fb.red_size = 5; engine.fb.green_size = 6; engine.fb.blue_size = 5;
        engine.fb.red_pos = 11; engine.fb.green_pos = 5; engine.fb.blue_pos = 0;
    }
    engine.active = true;   /* the mode set's 2D start */
    assert(!fbdev_render3d_enter(generation));
    const struct accel_ops *ops = nv2d_nv61_port->start(&engine.fb);
    assert(ops == &ddx_accel && nv.published && scanout_borrowed && !nv.pm.away && nv.resident_enabled);
    assert(nv.ddx_layout.bpp == bpp && nv.ddx_mode.width == 1024 && nv.ddx_mode.height == 768);
    fbdev_render3d_leave();
}
static void *power_fence;   /* a pinned object's kernel view nouveau keeps (the NV17 fence page) */
static void power_suspend(void)
{
    const struct accel_ops *ops = &ddx_accel;
    unsigned leaves = ddx_leaves, withdrawals = scanout_withdrawals, before_revokes = revokes;
    assert(!fbdev_render3d_enter(current_generation));
    assert(!ops->power(NULL, false));
    assert(nv.pm.away && !nv.published && !scanout_borrowed && ddx_leaves == leaves + 1 &&
           scanout_withdrawals == withdrawals + 1 && !ops->cpu_ready(NULL) && !ops->capabilities(NULL));
    assert(!ops->power(NULL, false) && ddx_leaves == leaves + 1);   /* again: nothing more */
    struct fb_rect rect = {2, 3, 8, 8};
    assert(ops->fill_rect(NULL, &rect, 0) < 0 && ops->wait_vblank(NULL) == -EOPNOTSUPP && !nv.lost);
    fbdev_render3d_leave();
    /* no client joins the cycle */
    assert(attach(&service, NULL, current_generation) == -EBUSY && reserve(NULL) == -EBUSY && !nv.consumer);
    nv.drm.views = 2;   /* the DDX's pinned views (ddx/drm_linux.c), accounted in the hold */
    unsigned busy = hold_busy, sleeps_before = sleeps;
    assert(nv2d_nv61_port->power(false) == 0);
    assert(device_held && hold_views == 2 && module_d3 && irq_suspended && nv.pm.suspended && !nv.pm.suspending);
    assert(irq_suspends && holds);
    assert(sleeps == sleeps_before + busy && nv.pm.io_revoked && revokes == before_revokes + nv.io.live);
    /* nothing more reaches the function in D3hot */
    assert(bound_io->power_ready(bound_io->ctx, 3) == -EBUSY && bound_io->power_ready(bound_io->ctx, 0) == -EBUSY);
    assert(!bound_owner.io_map(NULL, 1, nv.heap_first + 0x20000, 4096, LINUXDRM_CACHING_WC));
    assert(nv2d_nv61_port->power(false) == -EBUSY);   /* a second suspend */
}
static void power_resume(bool standby)
{
    const struct accel_ops *ops = &ddx_accel;
    unsigned enters = ddx_enters, publishes = scanout_publishes, rows = resident_sets, before_mapped = mapped;
    resume_in_d3 = standby;
    assert(nv2d_nv61_port->power(true) == 0);
    assert(!device_held && !module_d3 && !irq_suspended && !nv.pm.suspended && !nv.pm.io_revoked && nv.pm.away);
    assert(mapped == before_mapped + nv.io.live && !nv.lost);
    assert(nv2d_nv61_port->power(true) == 1);   /* nothing of the port's left: the firmware's turn */
    assert(!fbdev_render3d_enter(current_generation));
    display_start[0] = nv.heap_first;   /* EnterVT's SetCrtc shows the same front */
    assert(!ops->power(NULL, true));
    assert(!nv.pm.away && nv.published && scanout_borrowed && ddx_enters == enters + 1 &&
           scanout_publishes == publishes + 1 && resident_sets == rows + 1 && nv.scanout_heads == 1u);
    assert(ops->cpu_ready(NULL) && ops->capabilities(NULL) == 3 && !ops->power(NULL, true));
    struct fb_rect rect = {2, 3, 8, 8};
    assert(!ops->fill_rect(NULL, &rect, 0x0badcafe));
    fbdev_render3d_leave();
}
static void production_power(const char *which)
{
    board();
    power_start(7, 32);
    const struct accel_ops *ops = &ddx_accel;
    /* the module keeps a pinned object mapped across the cycle */
    power_fence = bound_owner.io_map(NULL, 1, nv.heap_first + 0x10000, 4096, LINUXDRM_CACHING_WC);
    assert(power_fence && nv.io.live == 1);
    if (!strcmp(which, "cycle")) {
        /* Not the port's cycle: the driver's power falls to the firmware (1). */
        assert(nv2d_nv61_port->power(false) == 1 && nv2d_nv61_port->power(true) == 1 && !holds);
        /* Refusals under the presenter change nothing; display.c takes the stop path. */
        assert(!fbdev_render3d_enter(7));
        nv.consumer = &service;
        assert(ops->power(NULL, false) == -EBUSY && nv.published && !ddx_leaves && nv.pm.refusals == 1);
        nv.consumer = NULL;
        assert(!ops->flip(NULL, 768, false) && ops->power(NULL, false) == -EBUSY && nv.published && !ddx_leaves);
        ops->panic_home(NULL); assert(!nv.scanout_row);
        fbdev_render3d_leave();
        /* The module refuses (the proof's interrupt drain): nouveau runs again in D0, the hold goes, the
         * accelerator's undo enters the DDX again. */
        assert(!fbdev_render3d_enter(7) && !ops->power(NULL, false) && nv.pm.away);
        fbdev_render3d_leave();
        irq_thread_queued = true;
        assert(nv2d_nv61_port->power(false) == -EBUSY && module_suspends == 1 && !module_d3 && !device_held);
        assert(releases == 1 && !nv.pm.suspended && !nv.pm.io_revoked && !irq_suspended && !nv.lost);
        irq_thread_queued = false;
        assert(!fbdev_render3d_enter(7) && !ops->power(NULL, true) && nv.published && !nv.pm.away);
        fbdev_render3d_leave();
        /* Suspend to RAM (the function in D0 after the power loss), then Stand by (still in D3hot). */
        hold_busy = 3;
        power_suspend(); power_resume(false);
        power_suspend(); power_resume(true);
        assert(nv.pm.suspends == 2 && nv.pm.resumes == 2 && !nv.pm.failures && render3d_locks >= 6);
        /* A mode change, then a cycle on the new mode: the new DDX screen enters at the resume. */
        assert(!fbdev_render3d_enter(7) && !ops->stop(NULL) && !port_bound && !nv.ddx && !scanout_borrowed);
        fbdev_render3d_leave();
        assert(!nv.io.live);   /* the unbind's teardown gave the io mappings back */
        power_start(8, 16);
        power_suspend(); power_resume(false);
        assert(nv.pm.suspends == 3 && nv.pm.resumes == 3 && nv.ddx_layout.bpp == 16);
        assert(!fbdev_render3d_enter(8) && !ops->stop(NULL) && !port_bound && !nv.lost);
        fbdev_render3d_leave();
        puts("nv2d production DDX power: LeaveVT and withdrawal under the presenter, the layer held with the DDX's "
             "pinned views, nouveau's suspend with power_ready's proof (interrupts drained, io mappings revoked), "
             "resume (mappings back, D0, EnterVT on the same front) after Suspend and Stand by, refusals undone, "
             "a new mode's cycle PASS");
        return;
    }
    if (!strcmp(which, "suspend_fail")) {
        /* fx-gpunv review r1 finding 3: nouveau's suspend faults after the owner's proof (interrupt dispatch
         * suspended, io mappings revoked): out of service, contained before the quarantine, nothing freed. */
        assert(!fbdev_render3d_enter(7) && !ops->power(NULL, false) && nv.pm.away);
        fbdev_render3d_leave();
        nv.drm.views = 2;
        suspend_fault_after_proof = true;
        assert((cfg[1] & 4u) && !(cfg[1] & 0x400u));
        assert(nv2d_nv61_port->power(false) == -EIO);
        assert(module_suspends == 1 && irq_suspended && nv.pm.io_revoked && nv.lost && quarantines == 1 &&
               !device_held && nv.pm.failures == 1 && !nv.pm.suspended && !engine.cpu_safe);
        assert(!(cfg[1] & 4u) && (cfg[1] & 0x400u) && (cfg[1] & 2u) && !nv.master && !nv.pm.contain_error &&
               strstr(log_text, "phase=suspend result=-5 lost=1 contain=0"));
        assert(nv2d_nv61_port->power(true) == 1 && nv2d_nv61_port->power(false) == -EIO);   /* lost: refused */
        assert(!fbdev_render3d_enter(7));
        assert(ops->power(NULL, true) == -EIO && !nv.published);
        assert(ops->stop(NULL) < 0 && port_bound && nv.ddx && nv.port && !ddx_destroys);
        fbdev_render3d_leave();
        puts("nv2d production DDX power: a suspend that faults after the proof contains the function (bus master "
             "off, INTx disabled), quarantines the device, retains port, DDX and claims PASS");
        return;
    }
    power_suspend();
    if (!strcmp(which, "resume_fail") || !strcmp(which, "restore_fail")) {
        bool restore = !strcmp(which, "restore_fail");
        if (restore) remap_shift = 4096; else resume_result = -EIO;
        assert(nv2d_nv61_port->power(true) == -EIO);
        assert(module_resumes == (restore ? 0u : 1u) && nv.lost && quarantines == 1 && !device_held);
        assert(nv.pm.failures == 1 && !nv.pm.suspended && !engine.cpu_safe);
        /* fx-gpunv review r1 finding 3: contained before the quarantine: bus mastering off, INTx disabled */
        assert(!(cfg[1] & 4u) && (cfg[1] & 0x400u) && !nv.master && !nv.pm.contain_error &&
               nv.pm.contain_command == (uint16_t)cfg[1] && strstr(log_text, "phase=resume result=-5 lost=1 contain=0"));
        /* display.c skips the accelerator's resume and recovers the mode: the lost port keeps everything. */
        assert(!fbdev_render3d_enter(7));
        unsigned enters = ddx_enters;
        assert(ops->power(NULL, true) == -EIO && ddx_enters == enters && !nv.published);
        assert(ops->stop(NULL) < 0 && port_bound && nv.ddx && nv.port && !ddx_destroys);
        assert(nv2d_nv61_port->fallback() == ops && !ops->cpu_ready(NULL));
        fbdev_render3d_leave();
        printf("nv2d production DDX power: failed %s contains the function (bus master off, INTx disabled), "
               "quarantines the device, retains port, DDX and claims PASS\n", restore ? "mapping restore" : "resume");
        return;
    }
    if (!strcmp(which, "moved")) {
        assert(nv2d_nv61_port->power(true) == 0);
        surface_shift = 0x100000;   /* EnterVT would show another front */
        assert(!fbdev_render3d_enter(7));
        assert(ops->power(NULL, true) == -EIO && nv.lost && !nv.published && !scanout_borrowed);
        fbdev_render3d_leave();
        puts("nv2d production DDX power: a front that moved at EnterVT loses the port PASS");
        return;
    }
    abort();
}

int main(void)
{
    /* fx-bootmap2 moved the registry's resource, PCI and IRQ tables into one
     * kpages_alloc buffer (core/registry.c registry_buffers_reserve, hosted
     * kpages_alloc = calloc); board() fills pci[] directly. */
    assert(registry_buffers_reserve() == 0);
    if (getenv("NV61_PCX")) { pcx_bridge(); return 0; }
    if (getenv("NV61_DMA_FAULT")) { dma_ownership(getenv("NV61_DMA_FAULT")); return 0; }
    if(getenv("NV61_DDX_OWNER")) { production_ddx(); return 0; }
    if(getenv("NV61_DDX_POWER")) { production_power(getenv("NV61_DDX_POWER")); return 0; }
    heap_layout();
    bind_at_detection();
    test_backend();
    if (getenv("NV61_PRESENT_RELEASE")) return 0;
    prepare_first();
    test_owner_stop();
    test_io_map();
    va_budget();
    retained_and_failed();
    lost_unbind();
    /* fx-kmod K2 (KM10.5): NVIDIA.CKM's exit gives the port's windows back once, only with the port down. */
    nv2d_nv61_module_release();
    unsigned released = window_releases;
    nv2d_nv61_module_release(); assert(window_releases == released);   /* nothing left to give back */
    if (!nv.port && !nv.loaded && !nv.heap && !nv.io.live)
        assert(!nv.cookie && !nv.io.window && !nv.bar0_tail.window && !nv.ramin.window && released);
    printf("nv2d nouveau61 platform: all checks PASS\n");
    return 0;
}
