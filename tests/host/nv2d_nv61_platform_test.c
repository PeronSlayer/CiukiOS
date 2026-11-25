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
 * its own. */
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CIUKI_CPU_H
#include <stdint.h>
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint32_t read_eflags(void) { return 0x200; }
/* One PCI function's configuration space (bus 1, device 0, function 0). */
static uint32_t cfg[64], cfg_bar_size[6], cf8;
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
static uint32_t inl(uint16_t port) { assert(port == 0xcfc); return cfg[cfg_index()]; }
static uint16_t cpu_inw(uint16_t port) { assert(port == 0xcfc); return (uint16_t)cfg[cfg_index()]; }
static void cpu_outw(uint16_t port, uint16_t v)
{
    assert(port == 0xcfc && cfg_index() == 1);
    cfg[1] = (cfg[1] & 0xffff0000u) | v;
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
#include "src/kernel/core/registry.c"
/* test_nv2d.py's mutants compile a changed scratch copy */
#ifndef NV2D_NV61_PLATFORM_SOURCE
#define NV2D_NV61_PLATFORM_SOURCE "src/kernel/drivers/video/nv2d/nouveau61_platform.c"
#endif
#include NV2D_NV61_PLATFORM_SOURCE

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
static uint32_t engine_read(void *ctx, uint32_t reg)
{
    (void)ctx;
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
int fbdev_render3d_enter(uint32_t generation)
{
    assert(generation == 7 && !presenter_depth);
    presenter_depth++; sections++;
    return 0;
}
void fbdev_render3d_leave(void) { assert(presenter_depth == 1); presenter_depth--; }

/* ---- the module ---- */
static int unbind_result, smoke_result, bind_result;
static struct nv61 *const port_cookie = (struct nv61 *)&port_cookie;
static struct linuxdrm_owner bound_owner;     /* the layer's view of the last bind */
int nv61_bind(const struct nv61_io *io, const struct nv61_config *c, const struct linuxdrm_owner *o, struct nv61 **out)
{
    (void)io;
    assert(c->bar_bus[0] == BAR0 && c->bar_bytes[0] == (16u << 20) && c->bar_bus[1] == BAR1 && c->bar_bytes[2]);
    /* round 8: BAR1 whole, never mapped whole; the heap the claimed range;
     * the module's ioremaps through io_map; clients map BAR1 only */
    assert(o->bar[1] == BAR1 && o->bar_bytes[1] == (256u << 20) && !o->bar_map[1] && o->io_map && o->io_unmap);
    assert(o->vram_first == heap_claim_first && o->vram_bytes == heap_claim_bytes && o->client_bars == 1u << 1);
    assert(o->bar[0] == BAR0 && !o->bar_map[0] && o->size == sizeof(*o));
    /* round 8: the cookie range from the board (BAR0 + RAMIN BAR + slack) */
    assert(c->cookie_base && c->cookie_bytes == 2 * (16u << 20) + (16u << 20) + NV61_COOKIE_SLACK);
    bound_owner = *o;
    if (bind_result) return bind_result;
    port_bound = true;
    *out = port_cookie;
    return 0;
}
int nv61_unbind(struct nv61 *n)
{
    assert(n == port_cookie && port_bound);
    if (!unbind_result) port_bound = false;
    return unbind_result;
}
int nv61_smoke(struct nv61 *n) { assert(n == port_cookie); return smoke_result; }
void nv61_get_stats(const struct nv61 *n, struct nv61_stats *s) { (void)n; memset(s, 0, sizeof(*s)); s->chipset = 0x40; }
struct linuxdrm_device *nv61_device(struct nv61 *n) { (void)n; return (struct linuxdrm_device *)&engine; }
int linuxdrm_quarantined(const struct linuxdrm_device *d) { (void)d; return 0; }
static unsigned kernel_inits;
int linuxdrm_kernel_init(void) { kernel_inits++; return 0; }   /* round 7: before every bind */
/* ---- round 8: render3d, the DRM framework and the layer's adapter ---- */
static struct render3d_service service;
static bool client_open;
static unsigned closes, lost_services, registers, unregisters, hooks, cpu_preps, presents_seen;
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
    assert(o->service && o->layout && o->present_bo && !o->device && o->map_client);
    registered = *o; registers++;
    return 0;
}
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o) { (void)o; unregisters++; }
static int no_map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                         void **cookie)
{ (void)ctx; (void)m; (void)pages; (void)prot; (void)address; (void)cookie; return -EOPNOTSUPP; }
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { o->map_client = no_map_client; hooks++; }
static uint32_t client_pixels[64 * 48];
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
void linuxdrm_ciuki_present_view_end(struct linuxdrm_file *f, struct linuxdrm_bo_view *v)
{
    assert(f == client_file && v->pixels == client_pixels);
    presents_seen++;
}

/* ---- the VA windows (round 8: every reservation counted, the WC alias) ---- */
static unsigned reserves, revokes, mapped, aliases;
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
void *vmm_alias_write_combined(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    assert(window && bytes <= capacity);
    mapped++; aliases++;
    return (char *)window + (phys & 4095u);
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
    memset(cfg, 0, sizeof(cfg));
    cfg[0] = 0x004010deu;
    cfg[1] = 0x00100007u;                 /* memory and I/O decode, bus master; capabilities list */
    cfg[4] = BAR0; cfg[5] = BAR1 | 8u; cfg[6] = BAR2;
    cfg_bar_size[0] = 16u << 20; cfg_bar_size[1] = 256u << 20; cfg_bar_size[2] = 16u << 20;
    cfg[0x34 / 4] = 0;                    /* no capability (the list is empty) */
    /* Round 7: the registry's enumeration sizes the BARs (core/registry.c
     * pci_size_bars, fx-gpuplat round 5) and the glue reads pci_bar_bytes. */
    npci = 0;
    pci[npci++] = function;
    pci_size_bars(&pci[0], pci_bar_size[0], pci_bar_flag[0]);   /* round 8: the merged registry's flags */
    assert(pci_bar_bytes(&function, 0) == (16u << 20) && pci_bar_bytes(&function, 1) == (256u << 20) &&
           pci_bar_bytes(&function, 2) == (16u << 20) && pci_bar_bytes(&function, 3) == 0);
    assert(cfg[4] == BAR0 && cfg[5] == (BAR1 | 8u) && cfg[6] == BAR2 && (cfg[1] & 0xffffu) == 7u);
    engine = (struct nv2d){.active = true, .cpu_safe = true, .device = 0x0040, .architecture = 0x40};
    engine.io = (struct nv2d_io){.read = engine_read, .valid = engine_valid};
    static uint8_t scanout[4096 * 768];
    engine.fb = (struct fb_device){.generation = 7, .width = 1024, .height = 768, .bpp = 32, .pitch = 4096,
                                   .size = 4096 * 768, .phys = BAR1, .mapped = scanout};
}

static void passing_probes(void)
{
    board();
    unsigned before = reserves;
    /* round 8: the backend declines before a probe qualified the generation */
    assert(nv2d_nv61_backend()->attach(&service, NULL, 7) == -ENODEV && strstr(log_text, "hardware_probe_required"));
    int e = nv2d_nv61_probe(7);
    assert(e == 0 && nv.qualified && nv.qualified_generation == 7);   /* round 8: bound, smoked, qualified */
    assert(!nv.lost && nv.probed && !nv.probing && !port_bound && engine.active && !engine.lent);
    assert(restarts == 1 && lends == 1 && !presenter_depth && sections == 1);
    /* every claim of the probe released, after its idle proof */
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin") && !heap_live && heap_releases == 1);
    assert(!mapped && revokes == 2 && reserves == before + 3);   /* two windows and the cookie */
    assert(strstr(log_text, "lost=0 drm=qualified") && kernel_inits == 1);
    /* the heap: from the first MiB after the scanout to nouveau's ram_user
     * (round 9: nvkm's instance memory, 6.5 MiB here, lies above the owner's
     * 1 MiB tail; before, the heap ended at the tail and the module's
     * ciuki_nv61_reserve_vram refused it) */
    assert(heap_claim_first == (3u << 20) && heap_claim_bytes == (58880u << 10) - (3u << 20));
    /* the second probe reuses the windows (and the cookie) */
    log_text[0] = 0;
    e = nv2d_nv61_probe(7);
    assert(e == 0 && !nv.lost && restarts == 2 && reserves == before + 3 && !mapped && heap_releases == 2);
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin"));
    printf("PASS nouveau61 probe teardown: claims quiesced and released, heap released after the unbind, 2D owner "
           "taken back, windows reused on the second probe\n");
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

/* Round 8: the render3d backend's lifecycle on a qualified generation. */
static void test_backend(void)
{
    board();
    log_text[0] = 0;
    const struct render3d_backend *b = nv2d_nv61_backend();
    assert(b && b->drm == &linuxdrm_ciuki_driver && b->reserve && b->unreserve && !b->features);
    assert(!nv2d_nv61_probe(7) && nv.qualified);
    unsigned restarts_before = restarts, sections_before = sections;
    memset(&service, 0, sizeof(service));
    assert(b->qualified(NULL, 7) && !b->qualified(NULL, 8));
    assert(b->attach(&service, NULL, 8) == -ENODEV);
    assert(!b->attach(&service, NULL, 7) && service.backend == b && registers == 1 && hooks == 1);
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
    /* the first OPEN binds the module in one presenter section, 2D lent */
    assert(!b->reserve(NULL) && nv.loaded && port_bound && engine.lent && !engine.active && !presenter_depth);
    assert(sections == sections_before + 1 && heap_live && nv2d_nv61_probe(7) == 0 && port_bound);   /* no re-probe */
    client_open = true;
    /* PRESENT: the writers' wait, then the rows on the leased scanout */
    for (unsigned i = 0; i < 64 * 48; i++) client_pixels[i] = 0xff000000u | i;
    struct ciuki_drm_present pr = {.handle = 5, .offset = 0, .pitch = 64 * 4, .width = 64, .height = 48, .cpp = 4};
    struct ciuki_drm_info lease = info;
    assert(!registered.present_bo(NULL, client_file, &pr, &lease) && cpu_preps == 1 && presents_seen == 1);
    assert(!memcmp(engine.fb.mapped + 47 * engine.fb.pitch, client_pixels + 47 * 64, 64 * 4));
    pr.cpp = 2;
    assert(registered.present_bo(NULL, client_file, &pr, &lease) == -EINVAL && cpu_preps == 1);
    /* the last CLOSE: unbound, the 2D engine taken back after the section */
    client_open = false;
    b->unreserve(NULL);
    assert(!nv.loaded && !port_bound && engine.active && !engine.lent && restarts == restarts_before + 1);
    assert(!heap_live && !live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin") && !presenter_depth);
    /* the OPEN again, then the owner stop (DOS hand-off) with the client open */
    assert(!b->reserve(NULL) && port_bound);
    client_open = true;
    assert(!fbdev_render3d_enter(7));   /* nv2d's stop holds the presenter */
    unsigned restarts_stop = restarts;
    assert(!engine.port_stop(engine.port_ctx));
    fbdev_render3d_leave();
    assert(!client_open && !nv.loaded && !port_bound && !nv.qualified && closes == 1 && unregisters == 1 &&
           !lost_services);
    assert(restarts == restarts_stop && !engine.lent && !heap_live && !nv.consumer);   /* the mode set's take-back */
    /* a new generation needs a new probe */
    memset(&service, 0, sizeof(service));
    assert(b->attach(&service, NULL, 7) == -ENODEV);
    printf("PASS nouveau61 render3d backend: unqualified attach refused, CG_FAMILY_NV30 layouts, the first OPEN "
           "binds in one section with the 2D owner lent, PRESENT after GEM_CPU_PREP, the last CLOSE unbinds and "
           "takes the 2D engine back, the owner stop closes the client without a section or take-back\n");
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
    board();
    log_text[0] = 0;
    unsigned restarts_before = restarts, heap_before = heap_releases;
    smoke_result = -ETIMEDOUT; unbind_result = -EIO;
    int e = nv2d_nv61_probe(7);
    assert(e == -ETIMEDOUT && nv.lost && port_bound && engine.lent == false && restarts == restarts_before);
    /* claims of a lost port: quarantined, never released; the heap retained */
    assert(state_of("nouveau61-mmio") == RS_QUARANTINED && state_of("nouveau61-ramin") == RS_QUARANTINED);
    assert(heap_live && heap_releases == heap_before && !mapped);
    assert(strstr(log_text, "lost=1"));
    /* a lost port is never probed again */
    assert(nv2d_nv61_probe(7) == -ENODEV);
    printf("PASS nouveau61 lost unbind: claims quarantined (not released), heap retained, no take-back, never "
           "probed again\n");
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
    printf("PASS nouveau61 heap layout: ends at nouveau's ram_user (NV40 6.5 MiB, NV34 512 KiB, G70 instance "
           "memory) or at the 2D window's tail of a 512 MiB board behind a 256 MiB BAR1\n");
}

int main(void)
{
    heap_layout();
    passing_probes();
    test_owner_stop();
    test_io_map();
    test_backend();
    va_budget();
    lost_unbind();
    printf("nv2d nouveau61 platform: all checks PASS\n");
    return 0;
}
