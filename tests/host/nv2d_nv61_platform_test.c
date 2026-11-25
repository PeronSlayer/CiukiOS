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
 * and no take-back. No guest, no image. */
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
static uint32_t engine_read(void *ctx, uint32_t reg) { (void)ctx; return reg ? 0 : board_boot0; }
static bool engine_valid(void *ctx) { (void)ctx; return true; }
int nv2d_mesa_view(struct nv2d_mesa_view *v)
{
    if (!engine.active && !engine.lent) return -ENODEV;
    *v = (struct nv2d_mesa_view){.engine = &engine, .fb = engine.fb, .bar0 = BAR0, .bar1 = BAR1, .bar1_bytes = VRAM,
                                 .vram_bytes = VRAM, .device = 0x0040};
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
unsigned nv2d_architecture(uint16_t device) { return device >= 0x0040 ? 0x40 : 0x30; }
uint32_t nv2d_tail_bytes(unsigned architecture) { return architecture >= 0x40 ? 1u << 20 : 0x20000u; }
int nv2d_3d_port(uint32_t boot0) { return ((boot0 >> 20) & 0x1ff) >= 0x30 ? NV2D_3D_NV61 : NV2D_3D_NONE; }
/* adapter.c's heap claim (tested with the adapter in nv2d_adapter_test.c) */
static uint8_t heap_memory[4096];
static bool heap_live;
static unsigned heap_releases;
static bool port_bound;
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes)
{
    (void)first; (void)bytes;
    assert(!heap_live);
    heap_live = true;
    return heap_memory;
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
static int unbind_result, smoke_result;
static struct nv61 *const port_cookie = (struct nv61 *)&port_cookie;
int nv61_bind(const struct nv61_io *io, const struct nv61_config *c, const struct linuxdrm_owner *o, struct nv61 **out)
{
    (void)io;
    assert(c->bar_bus[0] == BAR0 && c->bar_bytes[0] == (16u << 20) && c->bar_bus[1] == BAR1 && c->bar_bytes[2]);
    assert(o->vram_first && o->vram_bytes && o->bar_map[1] == heap_memory);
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
int render3d_close(struct render3d_service *s) { (void)s; abort(); }   /* no consumer before the kernel link */
bool render3d_close_retained(const struct render3d_service *s, int e) { (void)s; (void)e; abort(); }

/* ---- the VA windows ---- */
static unsigned reserves, revokes, mapped;
void *vmm_reserve_mmio(uint32_t capacity) { reserves++; return calloc(1, capacity < 4096 ? capacity : 4096); }
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    assert(window && bytes <= capacity && phys);
    mapped++;
    return window;
}
void vmm_revoke_mmio(void *p, uint32_t bytes) { assert(p && bytes && mapped); revokes++; mapped--; }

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
    pci_size_bars(&pci[0], pci_bar_size[0]);
    assert(pci_bar_bytes(&function, 0) == (16u << 20) && pci_bar_bytes(&function, 1) == (256u << 20) &&
           pci_bar_bytes(&function, 2) == (16u << 20) && pci_bar_bytes(&function, 3) == 0);
    assert(cfg[4] == BAR0 && cfg[5] == (BAR1 | 8u) && cfg[6] == BAR2 && (cfg[1] & 0xffffu) == 7u);
    engine = (struct nv2d){.active = true, .cpu_safe = true, .device = 0x0040, .architecture = 0x40};
    engine.io = (struct nv2d_io){.read = engine_read, .valid = engine_valid};
    engine.fb = (struct fb_device){.generation = 7, .width = 1024, .height = 768, .bpp = 32, .pitch = 4096,
                                   .size = 4096 * 768, .phys = BAR1};
}

static void passing_probes(void)
{
    board();
    unsigned before = reserves;
    int e = nv2d_nv61_probe(7);
    assert(e == -EOPNOTSUPP);             /* bound and smoked; no backend before the kernel link */
    assert(!nv.lost && nv.probed && !nv.probing && !port_bound && engine.active && !engine.lent);
    assert(restarts == 1 && lends == 1 && !presenter_depth && sections == 1);
    /* every claim of the probe released, after its idle proof */
    assert(!live_claims("nouveau61-mmio") && !live_claims("nouveau61-ramin") && !heap_live && heap_releases == 1);
    assert(!mapped && revokes == 2 && reserves == before + 3);   /* two windows and the cookie */
    assert(strstr(log_text, "lost=0 drm=bound") && kernel_inits == 1);
    /* the second probe reuses the windows (and the cookie) */
    log_text[0] = 0;
    e = nv2d_nv61_probe(7);
    assert(e == -EOPNOTSUPP && !nv.lost && restarts == 2 && reserves == before + 3 && !mapped && heap_releases == 2);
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
    nv.pci = display_driver_owner(); nv.generation = 7;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    assert(!nv2d_mesa_view(&nv.view) && !layout() && !nv2d_nv61_lend(owner_stop, NULL));
    struct nv61_config c;
    bar_sizes();
    assert(!config_of(&c) && !map_windows(&c, true));
    struct linuxdrm_owner o;
    owner_of(&c, &o);
    assert(!nv61_bind(&io, &c, &o, &nv.port));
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

int main(void)
{
    passing_probes();
    test_owner_stop();
    lost_unbind();
    printf("nv2d nouveau61 platform: all checks PASS\n");
    return 0;
}
