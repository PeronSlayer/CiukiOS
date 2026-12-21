/* SPDX-License-Identifier: MIT
 * fx-intelops round 3 item 3 host tests: the whole Linux v6.1.100 i810 DRM
 * module (src/kernel/drivers/video/i810/i810_drm) against an i810 model:
 * the 512 KiB MMIO register file, the graphics aperture holding the LP ring
 * and the DMA buffers, a hardware status page, and an LP ring executor that
 * decodes every dword the module emits (unknown opcodes fail the test),
 * performs MI_STORE_DWORD_INDEX into the status page, and checks each batch
 * buffer it is asked to run (one kernel-written GFX_OP_PRIMITIVE covering
 * the batch, plus the zero pad). The master sequence restates the kernel
 * half of xf86-video-intel 2.21.15 legacy/i810 I810DRIScreenInit and
 * I810InitDma. White box: this unit includes module.c (and with it the
 * upstream i810_dma.c and i810_drv.c). */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/i810/i810_drm/module.c"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810_3d_reg.h"
#pragma clang diagnostic pop

#define MMIO_BUS 0xfeb80000u
#define MMIO_BYTES 0x80000u
#define AP_BASE 0xd8000000u
#define AP_BYTES (32u << 20)
#define STATUS_BUS 0x00100000u
#define LP_START (2u << 20)            /* LpRing->mem.Start */
#define LP_SIZE (64u << 10)
#define BUF_START (1u << 20)             /* BufferMem.Start */
#define BUF_NR 256                       /* I810_DMA_BUF_NR */
#define BUF_SZ 4096                      /* I810_DMA_BUF_SZ */
#define BACK_OFFSET 0x00300000u
#define DEPTH_OFFSET 0x00380000u
#define SAREA_MAX 0x2000u
#define DRI_SAREA_BYTES 0x1000u          /* sizeof(XF86DRISAREARec) stand-in: lock first */
#define W 640
#define H 480
#define PITCH 2048
#define PITCH_BITS 2                     /* i810_pitch_flags[2] for 2048 */

static struct model {
    _Alignas(4096) uint8_t mmio[MMIO_BYTES];
    _Alignas(4096) uint8_t ap[AP_BYTES];
    _Alignas(4096) uint8_t status_page[4096];
    bool status_taken;
    uint64_t now;
    unsigned delay_scale;
    bool hung;
    long fail_alloc_at, allocs;          /* allocation fault injection */
    long fail_ioremap_at, ioremaps;
    bool fail_page;
    unsigned iounmaps, set_master, agp_frees, logs, live;
    int mapped;                          /* live ioremap mappings (never negative) */
    char last_log[200];
    /* executor */
    unsigned batches, stores, flips, blits, scissors, unknown, state_words;
    uint32_t last_flip_base, last_batch_start, last_batch_end, last_blit_dst[8];
    uint32_t ring_start, ring_size;
    bool ring_known;
} m;

static uint32_t rd(uint32_t reg) { uint32_t v; memcpy(&v, m.mmio + reg, 4); return v; }
static void wr(uint32_t reg, uint32_t v) { memcpy(m.mmio + reg, &v, 4); }
static uint32_t *status(void) { return (uint32_t *)m.status_page; }
static uint32_t ap32(uint32_t off) { uint32_t v; memcpy(&v, m.ap + off, 4); return v; }

/* The batch the executor is asked to run: [start, end] inclusive dword
 * range in the aperture. Its first dword must be GFX_OP_PRIMITIVE whose
 * length covers the batch (optionally followed by one zero pad dword). */
static void check_batch(uint32_t start, uint32_t end)
{
    assert(start >= BUF_START && end < BUF_START + BUF_NR * BUF_SZ && end >= start + 4);
    uint32_t words = (end + 4 - start) / 4, h = ap32(start);
    assert((h & 0xff000000u) == GFX_OP_PRIMITIVE);
    uint32_t len = (h & 0xffffu) + 2;
    assert(len == words || (len + 1 == words && ap32(end) == 0));
    m.batches++;
    m.last_batch_start = start; m.last_batch_end = end;
}
static unsigned length_of(uint32_t w)
{
    switch (w >> 29) {
    case 0: {
        uint32_t op = (w >> 23) & 0x3f;
        switch (op) {
        case 0x00: case 0x03: case 0x04: case 0x07: return 1;   /* NOOP, WAIT_FOR_EVENT, FLUSH, REPORT_HEAD */
        case 0x14: case 0x15: case 0x16: return 2;              /* FRONT/DEST/Z buffer info */
        case 0x21: case 0x30: return (w & 0x3f) + 2;            /* STORE_DWORD_IDX, BATCH_BUFFER */
        default: return 0;
        }
    }
    case 2: return (w & 0x1f) + 2;                               /* 2D blit client */
    case 3: {
        uint32_t op = (w >> 24) & 0x1f;
        if (op < 0x1d) return 1;
        if (op == 0x1d) return (w & 0xff) + 2;
        return 0;                                                /* no PRIMITIVE in the ring */
    }
    default: return 0;
    }
}
/* Run the ring from HEAD to TAIL. */
static void execute(void)
{
    if (m.hung || !m.ring_known) return;
    uint32_t head = rd(LP_RING + RING_HEAD) & HEAD_ADDR, tail = rd(LP_RING + RING_TAIL) & TAIL_ADDR;
    uint32_t mask = m.ring_size - 1;
    while (head != tail) {
        uint32_t w = ap32(m.ring_start + head);
        unsigned n = length_of(w);
        if (!n) { fprintf(stderr, "unknown ring dword %08x at %x\n", w, head); m.unknown++; abort(); }
        uint32_t a[8] = { w };
        for (unsigned i = 1; i < n && i < 8; i++) a[i] = ap32(m.ring_start + ((head + 4 * i) & mask));
        if (w == CMD_STORE_DWORD_IDX) {
            assert(a[1] < 4096 && !(a[1] & 3));
            status()[a[1] / 4] = a[2];
            m.stores++;
        } else if (w == CMD_OP_BATCH_BUFFER) {
            assert(a[1] & BB1_PROTECTED);
            check_batch(a[1] & ~7u, a[2]);
        } else if ((w & 0xff800000u) == CMD_OP_FRONTBUFFER_INFO) {
            m.flips++; m.last_flip_base = a[1];
        } else if ((w >> 29) == 2) {
            m.last_blit_dst[m.blits++ & 7] = a[3];
            unsigned width = a[2] & 65535, height = a[2] >> 16, pitch = a[1] & 65535;
            unsigned rop = (a[1] >> 16) & 255;
            assert(rop == 0xf0 || rop == 0xcc);
            for (unsigned y = 0; y < height; y++) {
                assert((uint64_t)a[3] + y * pitch + width <= AP_BYTES);
                if (rop == 0xf0) for (unsigned x = 0; x < width; x += 2) {
                    uint16_t color = a[4]; memcpy(m.ap + a[3] + y * pitch + x, &color, 2);
                } else {
                    assert((uint64_t)a[5] + y * a[4] + width <= AP_BYTES);
                    memmove(m.ap + a[3] + y * pitch, m.ap + a[5] + y * a[4], width);
                }
            }
        } else if (w == GFX_OP_SCISSOR_INFO) {
            m.scissors++;
        } else if ((w >> 29) == 3) {
            m.state_words++;
        }
        head = (head + 4 * n) & mask;
    }
    wr(LP_RING + RING_HEAD, head);
}

/* ---- platform ------------------------------------------------------------- */
static void *p_alloc(void *c, size_t n)
{
    (void)c;
    if (m.fail_alloc_at >= 0 && m.allocs++ == m.fail_alloc_at) return NULL;
    void *p = calloc(1, n);
    if (p) m.live++;
    return p;
}
static void p_free(void *c, void *p) { (void)c; if (p) { m.live--; free(p); } }
static void *p_page_alloc(void *c, uint32_t *bus)
{
    (void)c;
    if (m.fail_page || m.status_taken) return NULL;
    m.status_taken = true;
    memset(m.status_page, 0x5a, sizeof(m.status_page));      /* dma_alloc_coherent zeroes it */
    *bus = STATUS_BUS;
    return m.status_page;
}
static void p_page_free(void *c, void *p, uint32_t bus)
{
    (void)c;
    assert(p == m.status_page && bus == STATUS_BUS && m.status_taken);
    m.status_taken = false;
}
static void *p_ioremap(void *c, uint32_t bus, uint32_t bytes)
{
    (void)c;
    assert(bus >= AP_BASE && bus + bytes <= AP_BASE + AP_BYTES);
    if (m.fail_ioremap_at >= 0 && (long)m.ioremaps == m.fail_ioremap_at) { m.ioremaps++; return NULL; }
    m.ioremaps++;
    m.mapped++;
    return m.ap + (bus - AP_BASE);
}
static void p_iounmap(void *c, void *p, uint32_t bytes)
{
    (void)c; (void)bytes;
    assert((uint8_t *)p >= m.ap && (uint8_t *)p < m.ap + AP_BYTES);
    assert(m.mapped > 0);
    m.mapped--;
    m.iounmaps++;
}
static void p_agp_free(void *c, uint32_t off, uint32_t bytes) { (void)c; (void)off; (void)bytes; m.agp_frees++; }
static uint64_t p_now(void *c) { (void)c; return m.now; }
static void (*delay_callback)(void);
static void p_delay(void *c, uint32_t us) {
    (void)c; m.now += (uint64_t)us * m.delay_scale;
    if (delay_callback) { void (*fn)(void) = delay_callback; delay_callback = NULL; fn(); }
    execute();
}
static void (*sleep_hook)(void);
static void p_sleep(void *c, uint32_t us) { (void)c; m.now += us; if (sleep_hook) sleep_hook(); }
static int p_master(void *c) { (void)c; m.set_master++; return 0; }
static int p_vformat(char *b, size_t n, const char *f, va_list ap) { return vsnprintf(b, n, f, ap); }
static void p_log(void *c, const char *line) { (void)c; m.logs++; snprintf(m.last_log, sizeof(m.last_log), "%s", line); }

/* fx-intelops round 4: the owner's AGP bridge (agpgart's drm_agpsupport
 * calls) as a model: keys, page counts, binds; a bind is page-granular. */
static struct agp_model {
    bool acquired, enabled; uint32_t mode;
    struct { bool used, bound; uint32_t pages, page, type; } key[32];
    unsigned allocs, frees, binds, unbinds, releases;
} agp;
static int a_acquire(void *c) { (void)c; if (agp.acquired) return -EBUSY; agp.acquired = true; return 0; }
static int a_release(void *c) { (void)c; if (!agp.acquired) return -EINVAL; agp.acquired = false; agp.releases++; return 0; }
static int a_enable(void *c, uint32_t mode) { (void)c; if (!agp.acquired) return -EINVAL; agp.enabled = true; agp.mode = mode; return 0; }
static int a_info(void *c, int *maj, int *min, uint32_t *mode, uint32_t *max, uint32_t *used)
{
    (void)c;
    unsigned u = 0;
    for (int i = 0; i < 32; i++) if (agp.key[i].used) u += agp.key[i].pages;
    *maj = 1; *min = 0; *mode = agp.mode; *max = AP_BYTES / 4096; *used = u;
    return 0;
}
static void (*agp_allocation_hook)(void);
static int agp_allocation_error;    /* the hook may refuse this allocation */
static int a_alloc(void *c, uint32_t pages, uint32_t type, uint32_t *key, uint32_t *physical)
{
    (void)c;
    if (agp_allocation_hook) agp_allocation_hook();
    if (agp_allocation_error) { int e = agp_allocation_error; agp_allocation_error = 0; return e; }
    for (uint32_t i = 0; i < 32; i++)
        if (!agp.key[i].used) {
            agp.key[i].used = true; agp.key[i].bound = false; agp.key[i].pages = pages; agp.key[i].type = type;
            *key = i; *physical = type == 2 ? 0x00700000u + i * 0x4000u : 0;
            agp.allocs++;
            return 0;
        }
    return -ENOMEM;
}
static int a_bind(void *c, uint32_t key, uint32_t page)
{
    (void)c;
    if (key >= 32 || !agp.key[key].used || agp.key[key].bound) return -EINVAL;
    if ((uint64_t)page + agp.key[key].pages > AP_BYTES / 4096) return -EINVAL;
    agp.key[key].bound = true; agp.key[key].page = page; agp.binds++;
    return 0;
}
static int a_unbind(void *c, uint32_t key)
{
    (void)c;
    if (key >= 32 || !agp.key[key].bound) return -EINVAL;
    agp.key[key].bound = false; agp.unbinds++;
    return 0;
}
static int a_free(void *c, uint32_t key)
{
    (void)c;
    if (key >= 32 || !agp.key[key].used || agp.key[key].bound) return -EINVAL;   /* agpgart frees unbound memory */
    agp.key[key].used = false; agp.frees++;
    return 0;
}
static const struct ci810_agp_ops agp_ops = { a_acquire, a_release, a_enable, a_info, a_alloc, a_bind, a_unbind, a_free };

static const struct ci810_platform platform = {
    .ctx = &m, .mmio = m.mmio, .mmio_bus = MMIO_BUS, .mmio_bytes = MMIO_BYTES,
    .aperture_bus = AP_BASE, .aperture_bytes = AP_BYTES,
    .alloc = p_alloc, .free = p_free, .page_alloc = p_page_alloc, .page_free = p_page_free,
    .ioremap = p_ioremap, .iounmap = p_iounmap, .agp_free = p_agp_free, .now_us = p_now, .delay_us = p_delay,
    .sleep_us = p_sleep, .set_master = p_master, .vformat = p_vformat, .log = p_log,
};

static void reset_model(void)
{
    memset(m.mmio, 0, sizeof(m.mmio));
    /* I810_INIT borrows the ring the X DDX already enabled. The model's
     * executor always consumed it; model its control register as well. */
    *(uint32_t *)(m.mmio + LP_RING + RING_LEN) = (LP_SIZE - 4096u) | 1u;
    *(uint16_t *)(m.mmio + 0x2090) = 0x7b;
    memset(m.ap, 0, sizeof(m.ap));
    m.now = 1000000; m.delay_scale = 1; m.hung = false;
    m.fail_alloc_at = -1; m.allocs = 0; m.fail_ioremap_at = -1; m.ioremaps = 0; m.fail_page = false;
    m.iounmaps = m.agp_frees = m.logs = 0;
    m.mapped = 0;
    m.batches = m.stores = m.flips = m.blits = m.scissors = m.unknown = m.state_words = 0;
    m.ring_start = LP_START; m.ring_size = LP_SIZE; m.ring_known = true;
}

/* ---- the master sequence: kernel half of I810DRIScreenInit + I810InitDma ---- */
struct tokens { uint32_t regs, sarea, buffers, ring, back, depth, textures; };
static uint32_t master_bound_bytes = AP_BYTES;
static int master_sequence(struct ci810_file *mf, struct tokens *t, drm_i810_init_t *init_out)
{
    int e;
    /* drmAddMap(MMIOAddr, I810_REG_SIZE, DRM_REGISTERS) */
    if ((e = ci810_add_map(mf, CI810_MAP_REGISTERS, MMIO_BUS, MMIO_BYTES, &t->regs))) return e;
    /* DRIScreenInit: SAREA_MAX with the lock */
    if ((e = ci810_add_sarea(mf, SAREA_MAX, &t->sarea))) return e;
    /* drmAgpAcquire/Enable, drmAgpAlloc/Bind of the system memory pool at 0 */
    if ((e = ci810_agp_bind(mf, 0, master_bound_bytes))) return e;
    if ((e = ci810_add_map(mf, CI810_MAP_AGP, BACK_OFFSET, 0x80000, &t->back))) return e;
    if ((e = ci810_add_map(mf, CI810_MAP_AGP, DEPTH_OFFSET, 0x80000, &t->depth))) return e;
    if ((e = ci810_add_map(mf, CI810_MAP_AGP, BUF_START, BUF_NR * BUF_SZ, &t->buffers))) return e;
    if ((e = ci810_add_map(mf, CI810_MAP_AGP, LP_START, LP_SIZE, &t->ring))) return e;
    if ((e = ci810_add_map(mf, CI810_MAP_AGP, 0x00240000u, 0x40000, &t->textures))) return e;
    int count = BUF_NR, size = BUF_SZ;
    if ((e = ci810_add_bufs(mf, &count, &size, BUF_START))) return e;
    assert(count == BUF_NR && size == BUF_SZ);
    drm_i810_init_t init = {
        .func = I810_INIT_DMA_1_4, .ring_start = LP_START, .ring_end = LP_START + LP_SIZE,
        .ring_size = LP_SIZE, .mmio_offset = t->regs, .buffers_offset = t->buffers,
        .sarea_priv_offset = DRI_SAREA_BYTES, .front_offset = 0, .back_offset = BACK_OFFSET,
        .depth_offset = DEPTH_OFFSET, .overlay_offset = 0x3f0000, .overlay_physical = 0x1f3f0000,
        .w = W, .h = H, .pitch = PITCH, .pitch_bits = PITCH_BITS,
    };
    if (init_out) *init_out = init;
    if ((e = ci810_lock(mf, 0, 1000))) return e;
    e = ci810_ioctl(mf, DRM_I810_INIT, &init);
    (void)ci810_unlock(mf);
    return e;
}
static drm_i810_sarea_t *sarea_priv(struct ci810_device *d)
{
    return (drm_i810_sarea_t *)((uint8_t *)ci810_sarea(d) + DRI_SAREA_BYTES);
}
static struct drm_hw_lock *hw_lock(struct ci810_device *d) { return ci810_sarea(d); }
static int d_views_used(const struct ci810_device *d)
{
    int n = 0;
    for (int i = 0; i < CI810_VIEWS; i++) n += d->view[i].used;
    return n;
}

/* ---- tests ---------------------------------------------------------------------- */
static void test_probe(void)
{
    reset_model();
    assert(!ci810_create(&platform, 0x2562));              /* 845G: not in i810_PCI_IDS */
    struct ci810_platform bad = platform; bad.mmio = NULL;
    assert(!ci810_create(&bad, 0x7125));
    bad = platform; bad.aperture_bus = 0;                   /* no AGP: i810_driver_load -EINVAL */
    assert(!ci810_create(&bad, 0x7125));
    const uint16_t ids[] = { 0x7121, 0x7123, 0x7125, 0x1132 };   /* i810, i810-DC100, i810E, i815 */
    for (unsigned i = 0; i < 4; i++) {
        unsigned before = m.set_master;
        struct ci810_device *d = ci810_create(&platform, ids[i]);
        assert(d && m.set_master == before + 1);
        assert(d->dev.agp && d->dev.agp->base == AP_BASE && d->dev.agp->agp_info.aper_size == AP_BYTES / (1u << 20));
        assert(driver.num_ioctls == 15 && driver.driver_features == (DRIVER_USE_AGP | DRIVER_HAVE_DMA | DRIVER_LEGACY));
        assert(ci810_destroy(d) == 0);
    }
    assert(m.live == 0);
    printf("probe: i810_PCI_IDS (7121/7123/7125/1132), AGP head, pci_set_master PASS\n");
}

static void test_lifecycle(void)
{
    reset_model();
    struct ci810_device *d = ci810_create(&platform, 0x7125);
    assert(d);
    struct ci810_file *early = ci810_open(d);
    drm_i810_vertex_t v0 = { 0, 0, 1 };
    assert(ci810_ioctl(early, DRM_I810_VERTEX, &v0) == -EINVAL);   /* no DMA, no SAREA */
    assert(ci810_lock(early, 0, 1000) == -EINTR);                  /* no SAREA lock */
    struct ci810_file *mf = ci810_open_master(d);
    assert(mf && !ci810_open_master(d));                           /* one master */
    uint32_t tok;
    assert(ci810_add_map(early, CI810_MAP_REGISTERS, MMIO_BUS, MMIO_BYTES, &tok) == -EACCES);
    assert(ci810_add_map(mf, CI810_MAP_REGISTERS, 0x1000, 0x1000, &tok) == -EINVAL);   /* not the BAR */
    struct tokens t;
    drm_i810_init_t init;
    /* I810_INIT from a client: DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY */
    assert(ci810_ioctl(early, DRM_I810_INIT, &(drm_i810_init_t){ .func = I810_INIT_DMA_1_4 }) == -EACCES);
    assert(master_sequence(mf, &t, &init) == 0);
    assert(t.regs == MMIO_BUS && t.buffers == AP_BASE + BUF_START && t.ring == AP_BASE + LP_START);
    assert(t.sarea >= 0x10000000u && t.sarea != t.regs);
    /* i810_dma_initialize: status page programmed, freelist at byte 24 */
    assert(rd(0x2080) == STATUS_BUS);
    for (int i = 0; i < BUF_NR; i++) assert(status()[6 + i] == I810_BUF_FREE);
    assert(m.ioremaps == 1 + BUF_NR);
    drm_i810_private_t *dp = priv(d);
    assert(dp && dp->ring.virtual_start == m.ap + LP_START && dp->ring.tail_mask == LP_SIZE - 1);
    assert(dp->front_di1 == (0u | PITCH_BITS) && dp->back_di1 == (BACK_OFFSET | PITCH_BITS));
    assert(dp->sarea_priv == sarea_priv(d));
    assert(ci810_dma_ready(d));
    /* a second INIT would leak the first; CLEANUP then INIT is the way */
    assert(ci810_lock(mf, 0, 1000) == 0);
    assert(ci810_ioctl(mf, DRM_I810_INIT, &init) == -EBUSY);
    drm_i810_init_t bad = init; bad.func = I810_INIT_DMA;          /* pre-1.4: upstream -EINVAL */
    assert(ci810_ioctl(mf, DRM_I810_INIT, &bad) == -EINVAL);
    assert(ci810_ioctl(mf, DRM_I810_INIT, &(drm_i810_init_t){ .func = I810_CLEANUP_DMA }) == 0);
    assert(!priv(d) && m.iounmaps == 1 + BUF_NR && !m.status_taken);
    bad = init; bad.sarea_priv_offset = SAREA_MAX;                 /* SAREA overflow */
    assert(ci810_ioctl(mf, DRM_I810_INIT, &bad) == -EINVAL);
    bad = init; bad.ring_size = 48 << 10;                          /* tail_mask needs a power of two */
    assert(ci810_ioctl(mf, DRM_I810_INIT, &bad) == -EINVAL);
    bad = init; bad.mmio_offset = 0x1234000;                       /* no such map: upstream -EINVAL */
    unsigned unmapped = m.iounmaps;
    assert(ci810_ioctl(mf, DRM_I810_INIT, &bad) == -EINVAL);
    assert(m.iounmaps == unmapped && m.mapped == 0);                /* no second unmap of stale buffers */
    assert(!priv(d) && !m.status_taken);
    assert(ci810_ioctl(mf, DRM_I810_INIT, &init) == 0);
    assert(ci810_unlock(mf) == 0);
    assert(ci810_close(early) == 0);
    assert(ci810_destroy(d) == -EBUSY);
    unsigned unmaps = m.iounmaps;
    assert(ci810_close(mf) == 0);                                  /* lastclose */
    assert(m.iounmaps == unmaps + 1 + BUF_NR && !m.status_taken && m.agp_frees == 1);
    assert(!d->dev.dma && !d->sarea && list_empty(&d->dev.maplist) && !d->master.lock.hw_lock);
    /* the device serves a second X server generation */
    mf = ci810_open_master(d);
    assert(mf && master_sequence(mf, &t, NULL) == 0);
    assert(ci810_close(mf) == 0 && ci810_destroy(d) == 0);
    assert(m.live == 0 && m.mapped == 0);
    printf("lifecycle: master sequence (maps, SAREA lock, AGP zone, ADD_BUFS 256x4096, INIT_DMA_1_4), "
           "status page, freelist, CLEANUP, lastclose, second generation PASS\n");
}

struct rig { struct ci810_device *d; struct ci810_file *mf, *a, *b; struct tokens t; };
static void rig_up(struct rig *r)
{
    reset_model();
    r->d = ci810_create(&platform, 0x1132);
    r->mf = ci810_open_master(r->d);
    assert(master_sequence(r->mf, &r->t, NULL) == 0);
    r->a = ci810_open(r->d);
    r->b = ci810_open(r->d);
    assert(r->a && r->b && ci810_context(r->a) != ci810_context(r->b) && ci810_context(r->a));
}
static void rig_down(struct rig *r)
{
    if (r->a) assert(ci810_close(r->a) == 0);
    if (r->b) assert(ci810_close(r->b) == 0);
    assert(ci810_close(r->mf) == 0);
    assert(ci810_destroy(r->d) == 0);
    assert(m.live == 0 && !m.status_taken && m.mapped == 0);
}
static void *getbuf(struct ci810_file *f, int *idx)
{
    drm_i810_dma_t g = { 0 };
    int e = ci810_ioctl(f, DRM_I810_GETBUF, &g);
    if (e) return NULL;
    assert(g.granted == 1 && g.request_size == BUF_SZ && g.virtual);
    *idx = g.request_idx;
    return g.virtual;
}

static void test_vertex(void)
{
    struct rig r;
    rig_up(&r);
    int idx = -1;
    drm_i810_dma_t g = { 0 };
    assert(ci810_ioctl(r.a, DRM_I810_GETBUF, &g) == -EINVAL);      /* LOCK_TEST_WITH_RETURN */
    assert(ci810_lock(r.a, 0, 1000) == 0);
    assert(hw_lock(r.d)->lock == (_DRM_LOCK_HELD | ci810_context(r.a)));
    uint32_t *view = getbuf(r.a, &idx);
    assert(view && idx == 0 && status()[6] == I810_BUF_CLIENT);
    /* the view is staging memory, never the aperture (D5) */
    assert((uint8_t *)view < m.ap || (uint8_t *)view >= m.ap + AP_BYTES);
    view[0] = 0xdeadbeefu;                                         /* replaced by the kernel header */
    for (int i = 1; i < 19; i++) view[i] = 0x3f800000u + (uint32_t)i;
    drm_i810_sarea_t *s = sarea_priv(r.d);
    for (int i = 0; i < I810_CTX_SETUP_SIZE; i++) s->ContextState[i] = 0x6a000000u | (uint32_t)i;
    s->ContextState[10] = 0x02000000u;                             /* MI_FLUSH smuggled into state: dropped */
    s->ContextState[11] = 0x7d000000u;                             /* 3D op >= 0x1d: dropped */
    s->BufferState[I810_DESTREG_DI1] = priv(r.d)->back_di1;
    s->BufferState[I810_DESTREG_DV1] = 0x00000a00u;
    for (int i = 0; i < I810_TEX_SETUP_SIZE; i++) s->TexState[0][i] = 0x6c000000u | (uint32_t)i;
    s->dirty = I810_UPLOAD_CTX | I810_UPLOAD_BUFFERS | I810_UPLOAD_TEX0;
    s->nbox = 2;
    s->boxes[0] = (struct drm_clip_rect){ 0, 0, 100, 100 };
    s->boxes[1] = (struct drm_clip_rect){ 200, 200, 300, 260 };
    s->vertex_prim = PR_TRIFAN;
    unsigned logs = m.logs;
    drm_i810_vertex_t v = { idx, 76, 1 };                          /* 19 dwords: odd -> zero pad */
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &v) == 0);
    uint32_t base = BUF_START + (uint32_t)idx * BUF_SZ;
    assert(ap32(base) == (GFX_OP_PRIMITIVE | PR_TRIFAN | (76 / 4 - 2)));
    for (int i = 1; i < 19; i++) assert(ap32(base + 4u * (uint32_t)i) == 0x3f800000u + (uint32_t)i);
    assert(ap32(base + 76) == 0);
    assert(status()[6] == I810_BUF_HARDWARE && s->dirty == 0 && s->last_enqueue == 0);
    assert(m.logs == logs + 2 && strstr(m.last_log, "state dropped"));
    assert(d_views_used(r.d) == 0);
    execute();
    assert(m.batches == 2 && m.scissors == 2 && m.last_batch_start == base && m.last_batch_end == base + 76);
    assert(status()[6] == I810_BUF_FREE && status()[5] == 1);
    assert(ci810_ioctl(r.a, DRM_I810_GETAGE, NULL) == 0 && s->last_dispatch == 1);
    /* the ring holds only opcodes the executor knows (it aborts otherwise) */
    assert(m.unknown == 0);
    struct ci810_stats st;
    ci810_stats_get(r.d, &st);
    assert(st.batches == 1 && st.vertex_bytes == 76 && st.mapped_buffers == 0 && st.buffers == BUF_NR);

    /* ---- D5 admission ---- */
    view = getbuf(r.a, &idx);
    assert(view);
    drm_i810_vertex_t bad = { idx, 4, 1 };
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &bad) == -EINVAL);   /* header-only: malformed length */
    bad.used = 6;
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &bad) == -EINVAL);   /* not whole dwords */
    bad.idx = 77; bad.used = 64;
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &bad) == -EINVAL);   /* not the caller's buffer */
    bad.idx = BUF_NR;
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &bad) == -EINVAL);   /* upstream range check */
    /* non-discard dispatch unmaps; content may not be re-dispatched */
    view[0] = 0; view[1] = 0x3f800000u; view[2] = 0x40000000u; view[3] = 0x40400000u;
    drm_i810_vertex_t keep = { idx, 16, 0 };
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &keep) == 0);
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &keep) == -EINVAL);
    drm_i810_vertex_t release = { idx, 0, 1 };                      /* used 0: discard only */
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &release) == 0);
    drm_i810_vertex_t huge = { idx, 8192, 1 };                      /* upstream: used := 0 */
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &huge) == 0);
    execute();
    /* client B's buffer is not A's to dispatch */
    assert(ci810_unlock(r.a) == 0);
    assert(ci810_lock(r.b, 0, 1000) == 0);
    int bidx;
    uint32_t *bview = getbuf(r.b, &bidx);
    assert(bview);
    assert(ci810_unlock(r.b) == 0);
    assert(ci810_lock(r.a, 0, 1000) == 0);
    drm_i810_vertex_t steal = { bidx, 0, 1 };
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &steal) == -EINVAL);
    /* XvMC batches are the master's (DRM_MASTER|DRM_ROOT_ONLY) */
    drm_i810_mc_t mc = { idx, 64, 0, NULL, 7 };
    assert(ci810_ioctl(r.a, DRM_I810_MC, &mc) == -EACCES);
    assert(ci810_unlock(r.a) == 0);
    assert(ci810_ioctl(r.a, DRM_I810_SWAP, NULL) == -EINVAL);    /* lock not held */
    rig_down(&r);
    printf("vertex: GETBUF staging view, D5 copy, kernel GFX_OP_PRIMITIVE header + pad, state verified as "
           "emitted, 2 cliprect batches, STORE_DWORD_IDX age/freelist, admission refusals PASS\n");
}

static void test_mc_and_master_buffers(void)
{
    struct rig r;
    rig_up(&r);
    assert(ci810_lock(r.mf, 0, 1000) == 0);
    int idx;
    uint32_t *view = getbuf(r.mf, &idx);
    assert(view);
    view[0] = GFX_OP_PRIMITIVE | PR_TRIANGLES | (60 / 4 - 2);     /* the master's own XvMC-style batch */
    for (int i = 1; i < 15; i++) view[i] = 0x3f000000u;
    view[15] = 0x12345678u;                                        /* beyond used: overwritten by the pad */
    drm_i810_mc_t mc = { idx, 60, 0, NULL, 0x55 };
    assert(ci810_ioctl(r.mf, DRM_I810_MC, &mc) == 0);
    uint32_t base = BUF_START + (uint32_t)idx * BUF_SZ;
    assert(ap32(base + 60) == 0 && status()[4] == 0);
    execute();
    assert(m.batches == 1 && status()[4] == 0x55 && status()[6 + idx] == I810_BUF_FREE);
    assert(ci810_ioctl(r.mf, DRM_I810_RSTATUS, NULL) == 0x55);
    assert(ci810_unlock(r.mf) == 0);
    rig_down(&r);
    printf("mc: master XvMC batch through the staging view, pad, last_render, RSTATUS PASS\n");
}

static void test_clear_swap_flip(void)
{
    struct rig r;
    rig_up(&r);
    drm_i810_sarea_t *s = sarea_priv(r.d);
    assert(ci810_lock(r.a, 0, 1000) == 0);
    s->nbox = 2;
    s->boxes[0] = (struct drm_clip_rect){ 8, 4, 72, 36 };
    s->boxes[1] = (struct drm_clip_rect){ 0, 0, W + 1, 10 };       /* beyond w: skipped */
    drm_i810_clear_t c = { 0x1234, 0xffff, I810_FRONT | I810_BACK | I810_DEPTH };
    assert(ci810_ioctl(r.a, DRM_I810_CLEAR, &c) == 0);
    execute();
    uint32_t start = 4 * PITCH + 8 * 2;
    assert(m.blits == 3 && m.last_blit_dst[0] == start && m.last_blit_dst[1] == BACK_OFFSET + start &&
           m.last_blit_dst[2] == DEPTH_OFFSET + start);
    assert(ci810_ioctl(r.a, DRM_I810_SWAP, NULL) == 0);
    execute();
    assert(m.blits == 4 && m.last_blit_dst[3] == start);            /* back -> front */
    assert(ci810_ioctl(r.a, DRM_I810_FLIP, NULL) == 0);
    execute();
    assert(m.flips == 1 && m.last_flip_base == BACK_OFFSET && s->pf_current_page == 1 && priv(r.d)->page_flipping);
    /* with page 1 shown, FRONT means the back buffer */
    c.flags = I810_FRONT;
    assert(ci810_ioctl(r.a, DRM_I810_CLEAR, &c) == 0);
    execute();
    assert(m.last_blit_dst[4] == BACK_OFFSET + start);
    assert(!(rd(LP_RING + RING_TAIL) & 7));                         /* QWord tail after a flip */
    assert(ci810_ioctl(r.a, DRM_I810_FLUSH, NULL) == 0);
    /* overlay registers */
    drm_i810_overlay_t ov = { 0 };
    assert(ci810_ioctl(r.a, DRM_I810_OV0INFO, &ov) == 0 && ov.offset == 0x3f0000 && ov.physical == 0x1f3f0000);
    assert(ci810_reply_bytes(DRM_I810_OV0INFO) == sizeof(ov) && ci810_reply_bytes(DRM_I810_GETBUF) == sizeof(drm_i810_dma_t));
    assert(ci810_reply_bytes(DRM_I810_VERTEX) == 0 && ci810_record_bytes(DRM_I810_VERTEX) == sizeof(drm_i810_vertex_t));
    assert(ci810_record_bytes(DRM_I810_FLUSH) == 0 && ci810_record_bytes(DRM_I810_FLIP) == 0 && ci810_record_bytes(0x0f) == 0);
    assert(ci810_ioctl(r.a, DRM_I810_OV0FLIP, NULL) == 0 && rd(0x30000) == (0x1f3f0000u | 0x80000000u));
    wr(0x30008, 0x0abc);
    assert(ci810_ioctl(r.a, DRM_I810_FSTATUS, NULL) == 0x0abc);
    assert(ci810_ioctl(r.a, DRM_I810_COPY, &(drm_i810_copy_t){ 0 }) == 0);   /* "Never copy" */
    assert(ci810_unlock(r.a) == 0);
    /* closing a file while flipped restores page 0 (i810_driver_preclose) */
    unsigned flips = m.flips;
    assert(ci810_close(r.a) == 0);
    r.a = NULL;
    execute();
    assert(m.flips == flips + 1 && m.last_flip_base == 0 && !priv(r.d)->page_flipping);
    rig_down(&r);
    printf("clear/swap/flip: blits at the DDX front/back/depth, cliprect bounds, page flip and preclose "
           "restore, overlay, FSTATUS PASS\n");
}

static void test_lock_and_reclaim(void)
{
    struct rig r;
    rig_up(&r);
    assert(ci810_lock(r.a, 0, 1000) == 0);
    int idx;
    assert(getbuf(r.a, &idx) && status()[6 + idx] == I810_BUF_CLIENT);
    /* contention: B waits within its budget, then -EBUSY; CONT is set */
    uint64_t t0 = m.now;
    assert(ci810_lock(r.b, 0, 5000) == -EBUSY && m.now >= t0 + 5000);
    assert(hw_lock(r.d)->lock == (_DRM_LOCK_HELD | _DRM_LOCK_CONT | ci810_context(r.a)));
    assert(ci810_unlock(r.b) == -EINVAL);                           /* only the holder frees it */
    /* QUIESCENT drains the ring through dma_quiescent */
    assert(ci810_unlock(r.a) == 0 && !_DRM_LOCK_IS_HELD(hw_lock(r.d)->lock));
    assert(ci810_lock(r.b, _DRM_LOCK_QUIESCENT, 1000) == 0);
    assert(ci810_unlock(r.b) == 0);
    /* A closes holding the lock and a buffer: lock released, buffer reclaimed */
    assert(ci810_lock(r.a, 0, 1000) == 0);
    assert(ci810_close(r.a) == 0);
    r.a = NULL;
    execute();
    assert(status()[6 + idx] == I810_BUF_FREE && !_DRM_LOCK_IS_HELD(hw_lock(r.d)->lock));
    assert(d_views_used(r.d) == 0);
    assert(ci810_quiescent(r.d) == 0);
    rig_down(&r);
    printf("lock: drm_lock_take/free contention budget, holder-only unlock, QUIESCENT, close releases "
           "lock and reclaims buffers PASS\n");
}

static void test_nested_entry(void)
{
    reset_model();
    struct ci810_device *a = ci810_create(&platform, 0x1132);
    struct ci810_device *b = ci810_create(&platform, 0x7121);
    assert(a && b);
    /* A delay may yield to another device's entry. Services of A must
     * still see A after that opener returns (not NULL, nor B). */
    struct ci810_device *previous = ciuki_i810_enter(a);
    struct ci810_file *f = ci810_open(b);
    assert(f && ciuki_i810_current == a);
    assert(ci810_close(f) == 0 && ciuki_i810_current == a);
    ciuki_i810_leave(previous);
    assert(ci810_destroy(b) == 0 && ci810_destroy(a) == 0 && !m.live);
    puts("R7 nested i810 entries restore the outer current device PASS");
}
static struct rig *yield_rig;
static struct ci810_device *yield_other;
static unsigned yield_calls;
static void interleaved_entry(void)
{
    struct ci810_device *d = yield_rig->d;
    assert(ciuki_i810_current == d && d->busy);
    assert(ci810_lock(yield_rig->b, 0, 1000) == -EBUSY);
    assert(ci810_close(yield_rig->b) == -EBUSY);
    assert(ci810_quiescent(d) == -EBUSY);
    assert(!ci810_open(yield_other)); /* a yielding second device must not replace current */
    assert(ciuki_i810_current == d && ciuki_i810_jiffies());
    yield_calls++;
}
static void test_yield_and_light_lock(void)
{
    struct rig r; rig_up(&r);
    yield_rig = &r;
    yield_other = ci810_create(&platform, 0x7121); assert(yield_other);
    delay_callback = interleaved_entry;
    assert(!ci810_lock(r.a, _DRM_LOCK_QUIESCENT, 1000) && yield_calls == 1 && !delay_callback);
    assert(!ci810_unlock(r.a) && !r.d->master.lock.file_priv);
    hw_lock(r.d)->lock = _DRM_LOCK_HELD | ci810_context(r.mf); /* server's direct light lock */
    assert(!ci810_close(r.a)); r.a = NULL;
    assert(_DRM_LOCK_IS_HELD(hw_lock(r.d)->lock) &&
        _DRM_LOCKING_CONTEXT(hw_lock(r.d)->lock) == ci810_context(r.mf));
    assert(!ci810_close(r.mf)); r.mf = NULL;
    assert(!_DRM_LOCK_IS_HELD(hw_lock(r.d)->lock)); /* master light lock cleanup */
    assert(!ci810_destroy(yield_other)); yield_other = NULL; yield_rig = NULL;
    rig_down(&r);
    puts("R7 yielding quiescence excludes entries on both devices; client close preserves the server light lock; master close releases it PASS");
}
static void close_waiter_on_sleep(void)
{
    sleep_hook = NULL;
    assert(!ci810_unlock(yield_rig->b));
    /* A real ioctl retains its file throughout the sleeping lock call.
     * The native adapter must keep that lifetime too. */
    assert(ci810_close(yield_rig->a) == -EBUSY);
}
static void test_waiting_file_lifetime(void)
{
    struct rig r; rig_up(&r); yield_rig = &r;
    for (unsigned core_path = 0; core_path < 2; core_path++) {
        assert(!ci810_lock(r.b, 0, 1000));
        sleep_hook = close_waiter_on_sleep;
        struct drm_lock lock = {.context = (int)ci810_context(r.a)};
        int e = core_path ? ci810_core_ioctl(r.a, 0x2a, &lock, sizeof(lock)) : ci810_lock(r.a, 0, 3000);
        assert(!e && !sleep_hook && !ci810_unlock(r.a));
    }
    yield_rig = NULL; rig_down(&r);
    puts("R7 sleeping direct/core lock calls retain their waiting file across a yielding close PASS");
}

static void test_lockup(void)
{
    struct rig r;
    rig_up(&r);
    assert(ci810_lock(r.a, 0, 1000) == 0);
    m.hung = true;
    m.delay_scale = 1000;                                          /* 1 ms of model time per udelay(1) */
    assert(ci810_ioctl(r.a, DRM_I810_FLUSH, NULL) == -EIO);         /* i810_wait_ring lockup after 3 s */
    struct ci810_stats st;
    ci810_stats_get(r.d, &st);
    assert(st.lost && st.lockups == 1 && !ci810_dma_ready(r.d));
    drm_i810_vertex_t v = { 0, 0, 1 };
    assert(ci810_ioctl(r.a, DRM_I810_VERTEX, &v) == -EIO);
    assert(ci810_ioctl(r.a, DRM_I810_GETAGE, NULL) == 0);          /* no ring */
    assert(ci810_quiescent(r.d) == -EIO);
    assert(ci810_unlock(r.a) == 0);
    /* A lost device cannot emit reclaim/flush commands or free the HWS. */
    uint32_t tail = rd(LP_RING + RING_TAIL);
    assert(ci810_close(r.a) == -EIO && m.status_taken && rd(LP_RING + RING_TAIL) == tail);
    /* Fixture cleanup only: independently retire the model's commands.
     * The production lost device is retained for the rest of that boot. */
    m.hung = false;
    execute();
    r.d->lost = false;
    rig_down(&r);
    printf("lockup: bounded ring wait, device lost, ring ioctls -EIO, bounded close PASS\n");
}

/* ---- fx-intelops round 4: the legacy core ioctls, as dri.c 1.7.7
 * DRIOpenDRMMaster/DRIScreenInit and i810_dri.c I810DRIScreenInit issue them ---- */
static struct ci810_platform core_platform;
static int core(struct ci810_file *f, unsigned nr, void *data, uint32_t bytes) { return ci810_core_ioctl(f, nr, data, bytes); }
#define CORE(f, nr, rec) core((f), (nr), (rec), (uint32_t)sizeof(*(rec)))
static struct ci810_file *release_holder;
static void release_on_sleep(void)
{
    if (release_holder) { assert(ci810_unlock(release_holder) == 0); release_holder = NULL; }
}
static void test_core(void)
{
    reset_model();
    memset(&agp, 0, sizeof(agp));
    core_platform = platform;
    core_platform.agp = &agp_ops;
    core_platform.pci_bus = 1; core_platform.pci_slot = 0x12; core_platform.pci_function = 3;
    struct ci810_device *d = ci810_create(&core_platform, 0x7125);
    struct ci810_file *mf = ci810_open_master(d), *cl = ci810_open(d);
    assert(d && mf && cl);
    /* drmGetVersion: lengths first, then the strings (drm_copy_field) */
    struct drm_version v = { 0 };
    assert(CORE(cl, 0x00, &v) == 0 && v.version_major == 1 && v.version_minor == 4 && v.version_patchlevel == 0);
    assert(v.name_len == 4 && v.date_len == 8 && v.desc_len == 10);
    char name[8] = { 0 }, date[4] = { 0 }, desc[16] = { 0 };
    v.name = name; v.date = date; v.date_len = 3; v.desc = desc;
    assert(CORE(cl, 0x00, &v) == 0 && !strcmp(name, "i810") && !memcmp(date, "200", 3) && v.date_len == 8 &&
           !strcmp(desc, "Intel i810"));
    /* DRIOpenDRMMaster: SET_VERSION 1.1 ties the bus id (drm_pci_set_busid) */
    struct drm_set_version sv = { 1, 1, -1, -1 };
    assert(CORE(cl, 0x07, &sv) == -EACCES);                         /* DRM_MASTER */
    assert(CORE(mf, 0x07, &sv) == 0 && sv.drm_di_major == 1 && sv.drm_di_minor == 4 && sv.drm_dd_major == 1 &&
           sv.drm_dd_minor == 4);
    struct drm_set_version bad = { 1, 5, -1, -1 };
    assert(CORE(mf, 0x07, &bad) == -EINVAL && bad.drm_di_minor == 4);
    bad = (struct drm_set_version){ -1, 0, 1, 5 };
    assert(CORE(mf, 0x07, &bad) == -EINVAL);
    struct drm_unique u = { 0 };
    assert(CORE(cl, 0x01, &u) == 0 && u.unique_len == 16);
    char busid[17] = { 0 };
    u.unique = busid;
    assert(CORE(cl, 0x01, &u) == 0 && !strcmp(busid, "pci:0000:01:12.3"));
    struct drm_unique su = { 4, busid };
    assert(CORE(mf, 0x10, &su) == -EINVAL);                         /* SET_UNIQUE: drm_invalid_op */
    /* the lock SAREA, then the per-screen request returns the same one */
    struct drm_map sarea = { 0, 0x2000, _DRM_SHM, _DRM_CONTAINS_LOCK, NULL, 0 };
    assert(CORE(cl, 0x15, &sarea) == -EACCES);                      /* DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY */
    assert(CORE(mf, 0x15, &sarea) == 0 && sarea.mtrr == -1);
    uint64_t sarea_token = (uintptr_t)sarea.handle;
    void *sa = ci810_map_address(mf, sarea_token, 0x2000);
    assert(sa && sa == ci810_sarea(d) && hw_lock(d) == sa);
    assert(!ci810_map_address(mf, sarea_token, 0x3000));             /* larger than the map */
    struct drm_map again = { 0, 0x2000, _DRM_SHM, _DRM_CONTAINS_LOCK, NULL, 0 };
    assert(CORE(mf, 0x15, &again) == 0 && again.handle == sarea.handle);
    struct drm_map fb = { AP_BASE, 0x200000, _DRM_FRAME_BUFFER, 0, NULL, 0 };
    assert(CORE(mf, 0x15, &fb) == 0 && !ci810_map_address(mf, (uintptr_t)fb.handle, 4096));   /* D5: no FB map */
    struct drm_map outside = { 0x1000000, 0x1000, _DRM_FRAME_BUFFER, 0, NULL, 0 };
    assert(CORE(mf, 0x15, &outside) == -EINVAL);
    struct drm_map regs = { MMIO_BUS, MMIO_BYTES, _DRM_REGISTERS, 0, NULL, 0 };
    assert(CORE(mf, 0x15, &regs) == 0 && !ci810_map_address(mf, (uintptr_t)regs.handle, 4096));
    /* GET_MAP enumerates in maplist order (newest first, list_add) */
    struct drm_map gm = { 0 };
    gm.offset = 0;
    assert(CORE(cl, 0x04, &gm) == 0 && gm.type == _DRM_REGISTERS && gm.offset == MMIO_BUS);
    gm.offset = 2;
    assert(CORE(cl, 0x04, &gm) == 0 && gm.type == _DRM_SHM && (uintptr_t)gm.handle == sarea_token);
    gm.offset = 3;
    assert(CORE(cl, 0x04, &gm) == -EINVAL);
    /* RM_MAP removes only _DRM_REMOVABLE maps; registers/FB are permanent */
    assert(CORE(mf, 0x1b, &regs) == -EINVAL);
    struct drm_map extra = { 0, 0x1000, _DRM_SHM, _DRM_REMOVABLE, NULL, 0 };
    assert(CORE(mf, 0x15, &extra) == 0 && ci810_map_address(cl, (uintptr_t)extra.handle, 0x1000));
    long live = (long)m.live;
    assert(CORE(cl, 0x1b, &extra) == 0 && (long)m.live == live - 1 && !ci810_map_address(cl, (uintptr_t)extra.handle, 1));
    /* contexts: the reserved list, then the server's own context */
    struct drm_ctx reserved[2] = { { 7, 7 }, { 7, 7 } };
    struct drm_ctx_res res = { 0, NULL };
    assert(CORE(cl, 0x26, &res) == 0 && res.count == 1);
    res.contexts = reserved;
    assert(CORE(cl, 0x26, &res) == 0 && reserved[0].handle == 0 && reserved[1].handle == 7);
    struct drm_ctx xctx = { 0, 0 };
    assert(CORE(cl, 0x20, &xctx) == -EACCES);                       /* DRM_ROOT_ONLY */
    assert(CORE(mf, 0x20, &xctx) == 0 && xctx.handle && xctx.handle != ci810_context(mf) &&
           xctx.handle != ci810_context(cl));
    struct drm_ctx flags = { xctx.handle, _DRM_CONTEXT_PRESERVED };
    assert(CORE(mf, 0x22, &flags) == 0 && CORE(cl, 0x23, &flags) == 0 && flags.flags == 0);
    struct drm_ctx_priv_map pm = { xctx.handle, sarea.handle };
    assert(CORE(mf, 0x1c, &pm) == 0);
    pm.handle = NULL;
    assert(CORE(cl, 0x1d, &pm) == 0 && pm.handle == sarea.handle);
    pm.ctx_id = 999;
    assert(CORE(cl, 0x1d, &pm) == -EINVAL);
    assert(CORE(mf, 0x24, &xctx) == 0 && CORE(mf, 0x24, &xctx) == -EBUSY);   /* context_flag reentry */
    /* DRM lock by the server's context, the contended unlock by its owner */
    struct drm_lock lk = { (int)xctx.handle, 0 };
    assert(CORE(mf, 0x2a, &lk) == 0 && hw_lock(d)->lock == (_DRM_LOCK_HELD | xctx.handle));
    assert(CORE(mf, 0x25, &xctx) == 0);                             /* switch complete with the lock held */
    struct drm_lock steal = { (int)xctx.handle, 0 };
    assert(CORE(cl, 0x2b, &steal) == -EINVAL);                      /* not the client's context */
    struct drm_lock kernel = { 0, 0 };
    assert(CORE(mf, 0x2a, &kernel) == -EINVAL && CORE(mf, 0x2b, &kernel) == -EINVAL);
    assert(CORE(mf, 0x2b, &lk) == 0 && !_DRM_LOCK_IS_HELD(hw_lock(d)->lock));
    /* the light lock (DRM_LIGHT_LOCK: no ioctl) then a contended unlock */
    hw_lock(d)->lock = _DRM_LOCK_HELD | _DRM_LOCK_CONT | xctx.handle;
    assert(CORE(mf, 0x2b, &lk) == 0 && !_DRM_LOCK_IS_HELD(hw_lock(d)->lock));
    /* magic: a client asks, the master authenticates it */
    cl->f.authenticated = false;
    struct drm_auth magic = { 0 };
    assert(CORE(cl, 0x02, &magic) == 0 && magic.magic);
    struct drm_auth again_magic = { 0 };
    assert(CORE(cl, 0x02, &again_magic) == 0 && again_magic.magic == magic.magic);
    assert(CORE(cl, 0x20, &xctx) == -EACCES);
    struct drm_auth zero = { 0 };
    assert(CORE(mf, 0x11, &zero) == -EINVAL && CORE(cl, 0x11, &magic) == -EACCES);
    assert(CORE(mf, 0x11, &magic) == 0 && cl->f.authenticated && CORE(mf, 0x11, &magic) == -EINVAL);
    struct drm_client who = { 0 };
    assert(CORE(cl, 0x05, &who) == 0 && who.auth == 1);
    who.idx = 1;
    assert(CORE(cl, 0x05, &who) == -EINVAL);
    struct drm_stats stats;
    memset(&stats, 0x5a, sizeof(stats));
    assert(CORE(cl, 0x06, &stats) == 0 && stats.count == 0);
    struct drm_get_cap cap = { DRM_CAP_TIMESTAMP_MONOTONIC, 0 };
    assert(CORE(cl, 0x0c, &cap) == 0 && cap.value == 1);
    cap.capability = 0x1; /* DUMB_BUFFER */
    assert(CORE(cl, 0x0c, &cap) == -EOPNOTSUPP);
    /* master drop/set: the dropped master is refused DRM_MASTER entries */
    assert(core(cl, 0x1e, NULL, 0) == -EACCES && core(mf, 0x1f, NULL, 0) == 0);
    assert(CORE(mf, 0x07, &sv) == -EACCES && core(mf, 0x1f, NULL, 0) == -EINVAL);
    assert(core(mf, 0x1e, NULL, 0) == 0 && CORE(mf, 0x07, &sv) == 0);
    /* I810DRIScreenInit: AGP through the owner's bridge */
    struct drm_agp_info ai;
    assert(CORE(mf, 0x33, &ai) == -EINVAL);                         /* not acquired */
    assert(core(mf, 0x30, NULL, 0) == 0 && agp.acquired && core(mf, 0x30, NULL, 0) == -EBUSY);
    struct drm_agp_mode mode = { 0 };
    assert(CORE(mf, 0x32, &mode) == 0 && agp.enabled);
    assert(CORE(cl, 0x33, &ai) == 0 && ai.aperture_base == AP_BASE && ai.aperture_size == AP_BYTES &&
           ai.id_vendor == 0x8086 && ai.id_device == 0x7125 && ai.memory_used == 0);
    struct drm_agp_buffer dcache = { 4096 * 1024, 0, 1, 0 };
    assert(CORE(mf, 0x34, &dcache) == 0 && dcache.handle);
    struct drm_agp_buffer sysmem = { AP_BYTES - 0x10000, 0, 0, 0 }, cursor = { 4096, 0, 2, 0 };
    assert(CORE(mf, 0x34, &sysmem) == 0 && CORE(mf, 0x34, &cursor) == 0 && cursor.physical);
    struct drm_agp_buffer freed = dcache;
    assert(CORE(mf, 0x35, &freed) == 0 && agp.frees == 1 && CORE(mf, 0x35, &freed) == -EINVAL);
    struct drm_agp_binding bs = { sysmem.handle, 0 }, bc = { cursor.handle, AP_BYTES - 0x8000 + 1 };
    assert(CORE(mf, 0x36, &bs) == 0 && CORE(mf, 0x36, &bs) == -EINVAL);   /* already bound */
    assert(CORE(mf, 0x36, &bc) == 0 && agp.key[cursor.handle - 1].page == (AP_BYTES - 0x8000) / 4096 + 1);
    assert(CORE(cl, 0x33, &ai) == 0 && ai.memory_used == (unsigned long)(AP_BYTES - 0x10000 + 4096));
    /* the DDX's maps inside the bound pool, its buffers, the DMA init */
    struct drm_map ring = { LP_START, LP_SIZE, _DRM_AGP, 0, NULL, 0 }, bufmap = { BUF_START, BUF_NR * BUF_SZ, _DRM_AGP, 0, NULL, 0 };
    struct drm_map back = { BACK_OFFSET, 0x80000, _DRM_AGP, 0, NULL, 0 }, depth = { DEPTH_OFFSET, 0x60000, _DRM_AGP, 0, NULL, 0 };
    assert(CORE(mf, 0x15, &back) == 0 && CORE(mf, 0x15, &depth) == 0 && CORE(mf, 0x15, &bufmap) == 0 &&
           CORE(mf, 0x15, &ring) == 0);
    struct drm_map beyond = { AP_BYTES - 0x8000, 0x1000, _DRM_AGP, 0, NULL, 0 };   /* unbound part of the aperture */
    assert(CORE(mf, 0x15, &beyond) == -EPERM);
    struct drm_buf_desc bd = { BUF_NR, BUF_SZ, 0, 0, _DRM_AGP_BUFFER, BUF_START };
    assert(CORE(cl, 0x16, &bd) == -EACCES);
    struct drm_buf_desc sg = bd, pci = bd, fbb = bd;
    sg.flags = _DRM_SG_BUFFER; pci.flags = 0; fbb.flags = _DRM_FB_BUFFER;
    assert(CORE(mf, 0x16, &sg) == -EOPNOTSUPP && CORE(mf, 0x16, &pci) == -EOPNOTSUPP && CORE(mf, 0x16, &fbb) == -EINVAL);
    assert(CORE(mf, 0x16, &bd) == 0 && bd.count == BUF_NR && bd.size == BUF_SZ);
    drm_i810_init_t init = {
        .func = I810_INIT_DMA_1_4, .ring_start = LP_START, .ring_end = LP_START + LP_SIZE, .ring_size = LP_SIZE,
        .mmio_offset = (unsigned)(uintptr_t)regs.handle, .buffers_offset = (unsigned)(uintptr_t)bufmap.handle,
        .sarea_priv_offset = DRI_SAREA_BYTES, .back_offset = BACK_OFFSET, .depth_offset = DEPTH_OFFSET,
        .overlay_offset = 0x3f0000, .overlay_physical = 0x1f3f0000, .w = W, .h = H, .pitch = PITCH,
        .pitch_bits = PITCH_BITS };
    assert(ci810_ioctl(mf, DRM_I810_INIT, &init) == 0 && ci810_dma_ready(d));
    struct drm_irq_busid irq = { 0, 1, 0x12, 3 };
    assert(CORE(mf, 0x03, &irq) == -EOPNOTSUPP);                     /* no DRIVER_HAVE_IRQ */
    struct drm_control ctl = { DRM_INST_HANDLER, -95 };
    assert(CORE(mf, 0x14, &ctl) == 0);                              /* drm_irq.c:170-175 */
    /* buffers: INFO_BUFS ends allocation (buf_use), MARK_BUFS, FREE_BUFS ownership */
    struct drm_buf_desc list[2];
    struct drm_buf_info info = { 0, NULL };
    assert(CORE(cl, 0x18, &info) == 0 && info.count == 1);
    info.list = list;
    assert(CORE(cl, 0x18, &info) == 0 && list[0].count == BUF_NR && list[0].size == BUF_SZ);
    struct drm_buf_desc mark = { 0, BUF_SZ, 8, 16, 0, 0 };
    assert(CORE(mf, 0x17, &mark) == 0 && CORE(cl, 0x18, &info) == 0 && list[0].low_mark == 8 && list[0].high_mark == 16);
    mark.high_mark = BUF_NR + 1;
    assert(CORE(mf, 0x17, &mark) == -EINVAL);
    struct drm_buf_desc more = bd;
    assert(CORE(mf, 0x16, &more) == -EBUSY);                         /* "Can't allocate more after this call" */
    struct drm_buf_map bm = { 0 };
    assert(CORE(cl, 0x19, &bm) == -EPERM);                           /* D5: no client mapping of the DMA region */
    assert(ci810_lock(cl, 0, 1000) == 0);
    int idx;
    uint32_t *view = getbuf(cl, &idx);
    assert(view);
    int own[1] = { idx }, other[1] = { idx + 1 };
    struct drm_buf_free fr = { 1, other };
    assert(CORE(cl, 0x1a, &fr) == -EINVAL);
    fr.list = own;
    assert(CORE(cl, 0x1a, &fr) == 0 && d->dev.dma->buflist[idx]->file_priv == NULL);
    assert(ci810_unlock(cl) == 0);
    /* table discipline: record size, out-of-table, GEM/KMS */
    assert(core(cl, 0x00, &v, sizeof(v) - 4) == -EINVAL);
    assert(core(cl, 0x0f, &v, sizeof(v)) == -EINVAL && core(cl, 0x09, &v, 8) == -EOPNOTSUPP);
    assert(core(cl, 0xa0, &v, 64) == -EOPNOTSUPP && core(cl, 0x3a, &v, 24) == -EOPNOTSUPP);
    struct drm_dma dmareq = { 0 };
    assert(CORE(cl, 0x29, &dmareq) == -EINVAL);                      /* no driver dma_ioctl */
    struct drm_scatter_gather sgr = { 4096, 0 };
    assert(CORE(mf, 0x38, &sgr) == -EOPNOTSUPP);
    /* the i8103d borrow: the kernel context waits for a holder, then quiesces */
    assert(ci810_lock(cl, 0, 1000) == 0);
    assert(ci810_idle_lock(d, 3000) == -EBUSY);                     /* held past the budget */
    assert(hw_lock(d)->lock & _DRM_LOCK_HELD);
    release_holder = cl; sleep_hook = release_on_sleep;
    assert(ci810_idle_lock(d, 3000) == 0 && hw_lock(d)->lock == (_DRM_LOCK_HELD | DRM_KERNEL_CONTEXT));
    sleep_hook = NULL;
    assert(ci810_idle_lock(d, 3000) == -EBUSY);                     /* one borrow at a time */
    assert(ci810_lock(cl, 0, 2000) == -EBUSY);                       /* clients wait for the borrow */
    assert(ci810_ioctl(mf, DRM_I810_GETAGE, NULL) == -EBUSY && ci810_close(cl) == -EBUSY);
    struct drm_agp_binding held_binding = { cursor.handle, 0 };
    assert(CORE(mf, 0x37, &held_binding) == -EBUSY && agp.key[cursor.handle - 1].bound);
    drm_i810_sarea_t *spriv = (drm_i810_sarea_t *)((uint8_t *)sa + DRI_SAREA_BYTES);
    spriv->ctxOwner = (int)ci810_context(cl);
    ci810_idle_unlock(d);
    assert(spriv->ctxOwner == DRM_KERNEL_CONTEXT);                  /* clients re-upload their state */
    assert(!_DRM_LOCK_IS_HELD(hw_lock(d)->lock) && ci810_lock(cl, 0, 1000) == 0 && ci810_unlock(cl) == 0);
    /* AGP release/unbind, then lastclose clears the rest through the bridge */
    struct drm_agp_binding ub = { cursor.handle, 0 };
    assert(CORE(mf, 0x37, &ub) == 0 && agp.unbinds == 1 && CORE(mf, 0x37, &ub) == -EINVAL);
    assert(CORE(mf, 0x34, &dcache) == 0);                            /* left allocated for lastclose */
    unsigned frees = agp.frees;
    assert(ci810_close(cl) == 0 && ci810_close(mf) == 0);
    assert(agp.frees == frees + 3 && agp.unbinds == 2 && !agp.acquired && agp.releases == 1);
    for (int i = 0; i < 32; i++) assert(!agp.key[i].used);
    assert(ci810_destroy(d) == 0 && m.live == 0 && m.mapped == 0 && !m.status_taken);
    printf("core: VERSION/SET_VERSION/GET_UNIQUE (pci busid), SAREA/FB/register/AGP maps, GET/RM_MAP, contexts and "
           "SAREA ctx, lock by context and light-lock unlock, magic/auth, master drop/set, AGP over the bridge, "
           "ADD/INFO/MARK/FREE_BUFS, IRQ refusal and CONTROL, i8103d idle lock, lastclose AGP clear PASS\n");
}

static void test_faults(void)
{
    /* every allocation of the master sequence fails once in turn */
    long total = 0;
    reset_model();
    {
        struct ci810_device *d = ci810_create(&platform, 0x7121);
        struct ci810_file *mf = ci810_open_master(d);
        struct tokens t;
        m.allocs = 0; m.fail_alloc_at = -1;
        long before = m.allocs;
        m.fail_alloc_at = 1L << 40;                                /* count only */
        assert(master_sequence(mf, &t, NULL) == 0);
        total = m.allocs - before;
        assert(ci810_close(mf) == 0 && ci810_destroy(d) == 0);
    }
    assert(total > BUF_NR);
    for (long k = 0; k < total; k++) {
        reset_model();
        struct ci810_device *d = ci810_create(&platform, 0x7121);
        struct ci810_file *mf = ci810_open_master(d);
        assert(d && mf);
        struct tokens t;
        m.allocs = 0; m.fail_alloc_at = k;
        int e = master_sequence(mf, &t, NULL);
        assert(e == -ENOMEM || e == -EINVAL);
        m.fail_alloc_at = -1;
        assert(!priv(d) && !m.status_taken);
        assert(ci810_close(mf) == 0 && ci810_destroy(d) == 0 && m.live == 0);
    }
    /* status page unavailable */
    reset_model();
    struct ci810_device *d = ci810_create(&platform, 0x7121);
    struct ci810_file *mf = ci810_open_master(d);
    struct tokens t;
    m.fail_page = true;
    assert(master_sequence(mf, &t, NULL) == -ENOMEM && !priv(d));
    m.fail_page = false;
    assert(ci810_close(mf) == 0 && ci810_destroy(d) == 0 && m.live == 0);
    /* the ring mapping fails; then one buffer's mapping fails (upstream keeps
     * going with kernel_virtual NULL: that buffer is never dispatched) */
    reset_model();
    d = ci810_create(&platform, 0x7121);
    mf = ci810_open_master(d);
    m.fail_ioremap_at = 0;
    assert(master_sequence(mf, &t, NULL) == -ENOMEM && !priv(d));
    assert(ci810_close(mf) == 0 && ci810_destroy(d) == 0 && m.live == 0);
    reset_model();
    d = ci810_create(&platform, 0x7121);
    mf = ci810_open_master(d);
    m.fail_ioremap_at = 1;                                         /* buffer 0 */
    assert(master_sequence(mf, &t, NULL) == 0);
    struct ci810_file *a = ci810_open(d);
    assert(ci810_lock(a, 0, 1000) == 0);
    int idx;
    uint32_t *view = getbuf(a, &idx);
    assert(view && idx == 0);
    drm_i810_vertex_t v = { 0, 16, 1 };
    assert(ci810_ioctl(a, DRM_I810_VERTEX, &v) == -EINVAL);
    v.used = 0;
    assert(ci810_ioctl(a, DRM_I810_VERTEX, &v) == -EINVAL);        /* upstream would write via NULL */
    assert(ci810_unlock(a) == 0);
    assert(ci810_close(a) == 0 && ci810_close(mf) == 0 && ci810_destroy(d) == 0 && m.live == 0);
    printf("faults: %ld allocation failures, status page, ring and buffer ioremap failures, no leaks PASS\n", total);
}

/* ---- fx-intelops round 4: the owner glue (i810/drm_owner.c) and the X
 * server's libdrm provider (i810/drm_provider.c), linked as their own units
 * with -DI810_DRM_OWNER_HOST over this model ---- */
#include "../../src/kernel/drivers/video/i810/drm_owner.h"
#include "../../src/kernel/drivers/video/i810/drm_provider.h"
static bool rollback_lost;
static size_t largest_native_allocation;
/* fx-intelops round 9 item 5: the client's DRM file is open and its plane
 * storage is being allocated when the device becomes busy (an i8103d idle
 * borrow) or is lost; the allocation then fails. */
static void open_rollback_injection(void)
{
    agp_allocation_hook = NULL;
    struct ci810_device *d = ciuki_i810_current;
    assert(d && d->open_count == 2);
    if (rollback_lost) { d->lost = true; *(uint16_t *)(m.mmio + 0x2090) = 0; }
    else d->idle_locked = true;
    agp_allocation_error = -ENOMEM;
}
void *i810_drm_host_alloc(size_t n)
{
    if (n > largest_native_allocation) largest_native_allocation = n;
    return p_alloc(NULL, n);
}
void i810_drm_host_free(void *p, size_t n) { (void)n; p_free(NULL, p); }
void *i810_drm_host_page(uint32_t *bus) { return p_page_alloc(NULL, bus); }
void i810_drm_host_page_free(void *p, uint32_t bus) { p_page_free(NULL, p, bus); }
uint64_t i810_drm_host_now(void) { return m.now; }
void i810_drm_host_delay(uint32_t us) { p_delay(NULL, us); if (sleep_hook) sleep_hook(); }
void i810_drm_host_log(const char *line) { p_log(NULL, line); }
static int owner_access_error, owner_ctx, owner_masters;
static int o_access(void *c) { assert(c == &owner_ctx); return owner_access_error; }
static int o_master(void *c) { assert(c == &owner_ctx); owner_masters++; return 0; }
/* drm.h _IOC: dir 30-31, size 16-29, type 8-15, nr 0-7 */
#define IOC(dir, nr, bytes) (((uint32_t)(dir) << 30) | ((uint32_t)(bytes) << 16) | ('d' << 8) | (nr))
static int pio(void *file, unsigned nr, void *rec, uint32_t bytes)
{ return i810_drm_provider_ops.ioctl(i810_drm_owner_live(), file, IOC(3, nr, bytes), rec, bytes); }
static void end_exclusive(void) { i810_drm_exclusive_end(); sleep_hook = NULL; }
static void test_owner_provider(void)
{
    reset_model();
    memset(&agp, 0, sizeof(agp));
    struct i810_drm_owner_desc desc = {
        .ctx = &owner_ctx, .pci_device = 0x7125, .pci_bus = 1, .pci_slot = 0x12, .pci_function = 3,
        .mmio = m.mmio, .mmio_bus = MMIO_BUS, .mmio_bytes = MMIO_BYTES,
        .aperture = m.ap, .aperture_bus = AP_BASE, .aperture_bytes = AP_BYTES,
        .access = o_access, .set_master = o_master, .agp = &agp_ops };
    struct i810_drm_owner *o = NULL, *other = NULL;
    struct i810_drm_owner_desc bad = desc;
    bad.pci_device = 0x2562;                                        /* not in i810_PCI_IDS */
    assert(i810_drm_owner_create(&bad, &o) == -ENODEV && !o && m.live == 0 && !i810_drm_owner_live());
    bad = desc; bad.aperture_bus = AP_BASE + 0x100000;
    assert(i810_drm_owner_create(&bad, &o) == -EINVAL);
    owner_access_error = -EIO;
    assert(i810_drm_owner_create(&desc, &o) == -EIO && !o);
    owner_access_error = 0;
    assert(i810_drm_owner_create(&desc, &o) == 0 && o && i810_drm_owner_live() == o && owner_masters == 1);
    assert(i810_drm_owner_create(&desc, &other) == -EBUSY && !other);
    assert(i810_drm_exclusive_begin(1000) == 0 && !i810_drm_exclusive_ring());   /* no SAREA: nothing to drain */
    i810_drm_exclusive_end();
    const struct xddx_drm_ops *ops = &i810_drm_provider_ops;
    assert(ops->open && ops->close && ops->ioctl && ops->map && ops->unmap && ops->read);
    void *mf = NULL, *cl = NULL, *nf = NULL;
    assert(ops->open(o, "radeon", NULL, &nf) == -ENODEV && !nf);
    assert(ops->open(o, "i810", "pci:0000:01:12.2", &nf) == -ENODEV && !nf);
    assert(ops->open(o, "i810", "pci:0001:01:12.3", &nf) == -ENODEV && !nf);   /* domain 0 only */
    assert(ops->open(o, "i810", "pci:0000:01:1g.3", &nf) == -ENODEV && !nf);
    assert(ops->open(o, "i810", "PCI:1:18:3", &mf) == 0 && mf);                 /* first opener: master */
    assert(ops->open(o, NULL, "pci:0000:01:12.3", &cl) == 0 && cl && cl != mf);
    struct ci810_device *d = i810_drm_owner_device(o);
    assert(d && d->master_file == mf);
    /* the core range by ioctl number, with libdrm's _IOC words */
    struct drm_version v = { 0 };
    assert(pio(cl, 0x00, &v, sizeof(v)) == 0 && v.version_major == 1 && v.version_minor == 4 && v.name_len == 4);
    assert(ops->ioctl(o, cl, ('e' << 8) | 0x00 | (uint32_t)sizeof(v) << 16, &v, sizeof(v)) == -EINVAL);   /* not 'd' */
    assert(pio(cl, 0x00, &v, sizeof(v) - 4) == -EINVAL && ops->ioctl(o, cl, IOC(3, 0, sizeof(v)), &v, 8) == -EINVAL);
    assert(pio(cl, 0x00, NULL, sizeof(v)) == -EINVAL && pio(NULL, 0x00, &v, sizeof(v)) == -EBADF);
    struct drm_set_version sv = { 1, 1, -1, -1 };
    assert(pio(cl, 0x07, &sv, sizeof(sv)) == -EACCES && pio(mf, 0x07, &sv, sizeof(sv)) == 0);
    /* I810DRIScreenInit's kernel half (owner zones and maps), I810_INIT by drmCommandWrite */
    struct tokens tk;
    drm_i810_init_t init;
    assert(master_sequence(mf, &tk, &init) == 0 && ci810_dma_ready(d));
    /* DRIOpenDRMMaster's lock SAREA (the existing one), mapped through drmMap's mmap */
    struct drm_map sarea = { 0, 0x2000, _DRM_SHM, _DRM_CONTAINS_LOCK, NULL, 0 };
    assert(pio(mf, 0x15, &sarea, sizeof(sarea)) == 0 && (uintptr_t)sarea.handle == tk.sarea);
    void *address = NULL, *lease = NULL;
    assert(ops->map(o, mf, (uintptr_t)sarea.handle, 0x2000, &address, &lease) == 0 && address == ci810_sarea(d) && lease);
    assert(ops->unmap(o, lease) == 0 && ops->unmap(o, NULL) == -EINVAL);
    void *a2 = (void *)1, *l2 = (void *)1;
    assert(ops->map(o, mf, 0x7000, 4096, &a2, &l2) == -EINVAL && !a2 && !l2);           /* no such token */
    assert(pio(mf, 0x40 + DRM_I810_INIT, &init, sizeof(init) - 4) == -EINVAL);           /* record of the module's size */
    drm_i810_vertex_t vx = { 0, 0, 0 };
    assert(pio(cl, 0x40 + DRM_I810_VERTEX, &vx, sizeof(vx)) == -EINVAL);                 /* LOCK_TEST_WITH_RETURN */
    assert(pio(cl, 0x40 + 0x0f, NULL, 0) == -EINVAL && pio(cl, 0xa0, &v, 16) == -EOPNOTSUPP);
    struct drm_lock lk = { (int)ci810_context(cl), 0 };
    assert(pio(cl, 0x2a, &lk, sizeof(lk)) == 0);
    assert(pio(cl, 0x40 + DRM_I810_FLUSH, NULL, 0) == 0 && pio(cl, 0x40 + DRM_I810_GETAGE, NULL, 0) == 0);
    assert(pio(cl, 0x2b, &lk, sizeof(lk)) == 0);
    assert(ops->read(o, cl, &v, sizeof(v)) == -EAGAIN && ops->ready(o, cl) == 0);
    /* the screen record for the Mesa transport */
    struct i810_drm_screen screen = { .device_id = 0x7125, .width = W, .height = H, .cpp = 2, .pitch = PITCH,
        .pitch_bits = PITCH_BITS, .front_offset = 0, .back_offset = BACK_OFFSET, .depth_offset = DEPTH_OFFSET,
        .texture_offset = 0x00240000u, .texture_bytes = 0x40000, .log_texture_granularity = 16,
        .sarea_priv_offset = DRI_SAREA_BYTES, .sarea_token = (uintptr_t)sarea.handle }, got;
    struct i810_drm_screen wrong = screen;
    wrong.sarea_priv_offset = SAREA_MAX;
    assert(i810_drm_owner_publish(o, &wrong) == -EINVAL);
    wrong = screen; wrong.sarea_priv_offset = 1;
    assert(i810_drm_owner_publish(o, &wrong) == -EINVAL);
    wrong = screen;
    wrong.texture_offset = AP_BYTES;
    assert(!i810_drm_owner_screen(o, &got) && i810_drm_owner_publish(o, &wrong) == -EINVAL);
    assert(i810_drm_owner_publish(o, &screen) == 0 && i810_drm_owner_screen(o, &got) && got.sarea_token == screen.sarea_token);
    assert(i810_drm_owner_aperture(o, 0x1000, 16) == m.ap + 0x1000 && !i810_drm_owner_aperture(o, AP_BYTES - 8, 16));
    /* the i8103d borrow through the registry: the module's ring is lent drained */
    assert(i810_drm_exclusive_begin(3000) == 0 && i810_drm_exclusive_ring() && i810_drm_exclusive_begin(3000) == -EBUSY);
    assert(pio(cl, 0x40 + DRM_I810_GETAGE, NULL, 0) == -EBUSY && i810_drm_owner_destroy(o) == -EBUSY);
    sleep_hook = end_exclusive;                                     /* the borrow ends while close retries */
    assert(ops->close(o, cl) == 0 && !sleep_hook && !i810_drm_exclusive_ring());
    /* a lost transaction refuses every call */
    owner_access_error = -EIO;
    assert(pio(mf, 0x00, &v, sizeof(v)) == -EIO && ops->open(o, NULL, NULL, &nf) == -EIO && !nf);
    assert(ops->map(o, mf, (uintptr_t)sarea.handle, 4096, &a2, &l2) == -EIO && !l2);
    assert(!i810_drm_owner_aperture(o, 0, 16) && i810_drm_owner_access(o) == -EIO);
    uint32_t tail_before_close = rd(LP_RING + RING_TAIL);
    assert(ops->close(o, mf) == -EIO && d->master_file == mf && m.status_taken &&
           rd(LP_RING + RING_TAIL) == tail_before_close);
    owner_access_error = 0;
    /* A direct module lifecycle change must invalidate metadata too;
     * bypassing the libdrm provider cannot resurrect a cached screen. */
    assert(!ci810_lock(mf, 0, 1000));
    drm_i810_init_t cleanup = {.func = I810_CLEANUP_DMA};
    assert(!ci810_ioctl(mf, DRM_I810_INIT, &cleanup) && !i810_drm_owner_screen(o, NULL));
    assert(!ci810_ioctl(mf, DRM_I810_INIT, &init) && !i810_drm_owner_screen(o, NULL));
    assert(!i810_drm_owner_publish(o, &screen) && !ci810_unlock(mf));
    assert(i810_drm_owner_destroy(o) == -EBUSY);                    /* the master file is open */
    assert(ops->close(o, mf) == 0 && ops->close(o, NULL) == -EBADF);
    assert(!i810_drm_owner_screen(o, NULL));                         /* lastclose took DMA down */
    assert(i810_drm_owner_destroy(o) == 0 && !i810_drm_owner_live() && i810_drm_owner_destroy(o) == -EINVAL);
    assert(i810_drm_exclusive_begin(1000) == 0 && !i810_drm_exclusive_ring());     /* no live module */
    i810_drm_exclusive_end();
    assert(m.live == 0 && !m.status_taken);
    printf("owner/provider: create/refusals, one live owner, busid match (pci:/PCI:), master-first open, _IOC dispatch "
           "core/driver ranges with record sizes, SAREA drmMap, I810_INIT, screen record, i8103d exclusion and close "
           "retry, lost-authority refusals, destroy ordering PASS\n");
}

/* ---- fx-intelops round 4: the Mesa i810 transport over the module
 * (i810/mesa_module.c, own unit): the SDK's copied wire per call ---- */
#include "../../src/kernel/drivers/video/i810/mesa_module.h"
struct mesa_wire { drm_i810_sarea_t state; drm_i810_vertex_t vertex; drm_i810_clear_t clear; unsigned vertex_bytes; };
static void allocation_exclusion(void)
{
    agp_allocation_hook = NULL;
    struct ci810_device *d = ciuki_i810_current;
    assert(d && d->busy);
    for (struct ci810_file *f = d->files; f; f = f->next) {
        assert(ci810_close(f) == -EBUSY && ci810_lock(f, 0, 1000) == -EBUSY);
        assert(ciuki_i810_current == d);
    }
}
static void test_mesa_module(void)
{
    reset_model();
    memset(&agp, 0, sizeof(agp));
    struct i810_drm_owner_desc desc = {
        .ctx = &owner_ctx, .pci_device = 0x7125, .mmio = m.mmio, .mmio_bus = MMIO_BUS, .mmio_bytes = MMIO_BYTES,
        .aperture = m.ap, .aperture_bus = AP_BASE, .aperture_bytes = AP_BYTES,
        .access = o_access, .set_master = o_master, .agp = &agp_ops };
    struct i810_drm_owner *o = NULL;
    struct i810_mesa_module *c = NULL, *c2 = NULL;
    struct i810_mesa_module_screen info;
    assert(i810_mesa_module_open(&c, &info) == -ENODEV && !c);      /* no X DRI1 master */
    assert(i810_drm_owner_create(&desc, &o) == 0);
    const struct xddx_drm_ops *ops = &i810_drm_provider_ops;
    void *mf = NULL;
    assert(ops->open(o, "i810", NULL, &mf) == 0);
    struct tokens tk;
    drm_i810_init_t init;
    master_bound_bytes = 4u << 20;
    assert(!a_acquire(NULL));
    assert(master_sequence(mf, &tk, &init) == 0);
    master_bound_bytes = AP_BYTES;
    assert(i810_mesa_module_open(&c, &info) == -ENODEV);               /* screen not published yet */
    struct i810_drm_screen screen = { .device_id = 0x7125, .width = W, .height = H, .cpp = 2, .pitch = PITCH,
        .pitch_bits = PITCH_BITS, .back_offset = BACK_OFFSET, .depth_offset = DEPTH_OFFSET,
        .texture_offset = 0x00240000u, .texture_bytes = 0x40000, .sarea_priv_offset = DRI_SAREA_BYTES,
        .sarea_token = tk.sarea };
    assert(i810_drm_owner_publish(o, &screen) == 0);
    unsigned live_before = m.live;
    long allocs_before = m.allocs;
    uint32_t tail_before = rd(LP_RING + RING_TAIL);
    assert(!i810_mesa_module_query(&info) && info.texture == screen.texture_offset && info.front == 0);
    assert(m.live == live_before && m.allocs == allocs_before && rd(LP_RING + RING_TAIL) == tail_before);
    /* Every allocation of an open fails cleanly (the client record and its
     * DRM file; round 9: no texel image or texture table is allocated). */
    long failure = 0;
    for (;; failure++) {
        m.allocs = 0; m.fail_alloc_at = failure;
        int opened = i810_mesa_module_open(&c, &info);
        m.fail_alloc_at = -1;
        if (!opened) break;
        assert(opened == -ENOMEM && !c && m.live == live_before);
    }
    assert(failure == 2 && c && !i810_mesa_module_close(c) && m.live == live_before);
    c = NULL;
    largest_native_allocation = 0;
    agp_allocation_hook = allocation_exclusion;
    assert(i810_mesa_module_open(&c, &info) == 0 && c && info.back != BACK_OFFSET && info.pitch == PITCH);
    assert(!(info.front & 65535u) && !(info.back % (16u * PITCH)) && !(info.depth % (16u * PITCH)));
    assert(!agp_allocation_hook && !ciuki_i810_current);
    struct i810_mesa_module_screen other;
    assert(i810_mesa_module_open(&c2, &other) == 0 && c2);
    /* Opening clients must not commit an entire private texture image. */
    assert(largest_native_allocation < screen.texture_bytes);
    assert(other.front != info.front && other.back != info.back && other.depth != info.depth);
    struct ci810_device *d = i810_drm_owner_device(o);
    drm_i810_sarea_t *s = sarea_priv(d);
    struct ci810_file *private_file=d->files;
    assert(!ci810_lock(private_file,0x02,1000000u));
    struct ci810_target target={info.front,info.back,info.depth,W,H,PITCH,PITCH_BITS,0};
    assert(ci810_target_exchange(private_file,&target)==-EACCES);
    target=(struct ci810_target){other.front,other.back,other.depth,W,H,PITCH,PITCH_BITS,0};
    assert(!ci810_target_exchange(private_file,&target));
    owner_access_error=-EACCES;
    ci810_target_restore(private_file,&target);
    assert(priv(d)->front_offset==0 && priv(d)->back_offset==BACK_OFFSET && priv(d)->depth_offset==DEPTH_OFFSET);
    owner_access_error=0;
    assert(!ci810_unlock(private_file));
    assert(ci810_close(mf) == -EBUSY); /* native allocations retain their X master */
    assert(ci810_lock(mf, 0, 1000) == 0);
    drm_i810_init_t cleanup = {.func = I810_CLEANUP_DMA};
    assert(ci810_ioctl(mf, DRM_I810_INIT, &cleanup) == -EBUSY && ci810_dma_ready(d));
    assert(ci810_unlock(mf) == 0);
    assert(ci810_core_ioctl(mf, 0x31, NULL, 0) == -EBUSY); /* AGP_RELEASE */
    for (int i = 0; i < CI810_AGP_ZONES; i++) if (d->zone[i].native_file) {
        struct drm_agp_buffer erase = {.handle = d->zone[i].handle};
        struct drm_agp_binding unbind = {.handle = d->zone[i].handle};
        assert(ci810_core_ioctl(mf, 0x35, &erase, sizeof(erase)) == -EBUSY);
        assert(ci810_core_ioctl(mf, 0x37, &unbind, sizeof(unbind)) == -EBUSY);
    }
    /* a VERTEX call: SAREA image in, GETBUF + copy + VERTEX(discard), SAREA back */
    struct { struct mesa_wire w; uint32_t v[19]; } call;
    memset(&call, 0, sizeof(call));
    const uint32_t context_ops[16] = {GFX_OP_VERTEX_FMT,GFX_OP_MAP_TEXELS,GFX_OP_MAP_COLOR_STAGES,
        GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_COLOR_STAGES,GFX_OP_MAP_ALPHA_STAGES,GFX_OP_MAP_ALPHA_STAGES,
        GFX_OP_MAP_ALPHA_STAGES,GFX_OP_SRC_DEST_MONO,GFX_OP_FOG_COLOR,GFX_OP_BOOL_1,GFX_OP_BOOL_2,
        GFX_OP_LINEWIDTH_CULL_SHADE_MODE,GFX_OP_PV_RULE,GFX_OP_ZBIAS_ALPHAFUNC,GFX_OP_ANTIALIAS};
    for (int i = 0; i < 16; i++) call.w.state.ContextState[i+4] = context_ops[i];
    call.w.state.BufferState[I810_DESTREG_DI1] = info.back | PITCH_BITS;
    call.w.state.BufferState[I810_DESTREG_DV1] = DV_PF_565;
    call.w.state.BufferState[I810_DESTREG_DR3] = (screen.height << 16) | screen.width;
    call.w.state.dirty = 0;                                           /* a stale client cache */
    call.w.state.nbox = 1; call.w.state.boxes[0] = (struct drm_clip_rect){ 0, 0, 64, 64 };
    call.w.state.vertex_prim = PR_TRIFAN;
    call.w.state.last_dispatch = 999; call.w.state.pf_enabled = 1; call.w.state.ctxOwner = 77;
    call.w.vertex = (drm_i810_vertex_t){ 0, 76, 1 }; call.w.vertex_bytes = 76;
    for (int i = 0; i < 19; i++) call.v[i] = 0x3f800000u + (uint32_t)i;
    s->ctxOwner = 0; s->pf_enabled = 0;
    unsigned batches = m.batches;
    assert(ci810_engine_idle(d) == 0);
    drm_i810_sarea_t valid_state = call.w.state;
    const unsigned before_bad = m.batches;
    for (unsigned bad = 0; bad < 7; bad++) {
        call.w.state = valid_state;
        switch (bad) {
        case 0: call.w.state.BufferState[I810_DESTREG_DI1] = other.back | PITCH_BITS; break;
        case 1: call.w.state.BufferState[I810_DESTREG_DI1] = PITCH_BITS; break; /* desktop */
        case 2: call.w.state.BufferState[I810_DESTREG_DR3] = ((H+1) << 16) | W; break;
        case 3: call.w.state.boxes[0].x2 = W+1; break;
        case 4: call.w.state.BufferState[I810_DESTREG_DR2] = call.w.state.BufferState[I810_DESTREG_DR3]+1; break;
        case 5: call.w.state.BufferState[I810_DESTREG_DR4] = W; break;
        case 6:
            call.w.state.ContextState[I810_CTXREG_MT] |= MT_TEXEL0_ENABLE;
            call.w.state.TexState[0][0] = GFX_OP_MAP_INFO;
            call.w.state.TexState[0][1] = 0;
            call.w.state.TexState[0][2] = 0;
            call.w.state.TexState[0][3] = other.front;
            break;
        }
        assert(i810_mesa_module_control(c, DRM_I810_VERTEX, &call, sizeof(call.w)+76) == -EINVAL);
        assert(m.batches == before_bad && priv(d)->front_offset == 0 && priv(d)->back_offset == BACK_OFFSET);
    }
    call.w.state = valid_state;
    assert(i810_mesa_module_control(c, DRM_I810_VERTEX, &call, sizeof(call.w) + 76) == 0);
    assert(ci810_engine_idle(d) == -EBUSY);                         /* dispatched, not retired: no stop proof */
    execute();
    assert(ci810_engine_idle(d) == 0);
    struct ci810_file *holder = ci810_open(d);
    assert(holder && ci810_lock(holder, 0, 1000) == 0 && ci810_engine_idle(d) == -EBUSY);   /* a client holds the lock */
    assert(ci810_unlock(holder) == 0 && ci810_lock(mf, 0, 1000) == 0 && ci810_engine_idle(d) == 0);   /* the X server's own */
    assert(ci810_unlock(mf) == 0 && ci810_close(holder) == 0);
    assert(m.batches == batches + 1 && m.unknown == 0);
    assert(s->ctxOwner == -1 && call.w.state.ctxOwner > 0);                                          /* the client context uploaded */
    assert(s->pf_enabled == 0 && call.w.state.dirty == 0 && call.w.state.last_dispatch != 999);   /* shared fields kept */
    assert(!_DRM_LOCK_IS_HELD(hw_lock(d)->lock));                     /* unlocked after the call */
    /* the other client takes over: its whole state is uploaded again */
    unsigned logs = m.logs;
    call.w.state.BufferState[I810_DESTREG_DI1] = other.back | PITCH_BITS;
    assert(i810_mesa_module_control(c2, DRM_I810_VERTEX, &call, sizeof(call.w) + 76) == 0);
    execute();
    assert(m.batches == batches + 2 && m.logs == logs);
    /* fx-intelops round 10 (review r3 finding 2): Mesa's own emission, one
     * cliprect (no scissor: nbox 0, i810ioctl.c:401-402) and DR3 one past
     * the last pixel (i810state.c:660-667), is accepted; the hardware
     * maximum is inclusive, so the depth plane's row DR3.y (the last plane's
     * row `height`) must lie in this client's storage: the guard scanline. */
    {
        struct { struct mesa_wire w; uint32_t v[19]; } mesa;
        memcpy(&mesa, &call, sizeof(mesa));
        mesa.w.state = valid_state;
        mesa.w.state.BufferState[I810_DESTREG_DI1] = info.back | PITCH_BITS;
        mesa.w.state.nbox = 0;
        const uint32_t dr3 = mesa.w.state.BufferState[I810_DESTREG_DR3];
        assert(dr3 == ((uint32_t)H << 16 | W));
        unsigned mesa_batches = m.batches;
        assert(!i810_mesa_module_control(c, DRM_I810_VERTEX, &mesa, sizeof(mesa.w) + 76));
        execute();
        assert(m.batches == mesa_batches + 1 && !m.unknown);
        /* The depth plane's row DR3.y (its corner included: (W+1)*2 bytes
         * fit one pitch) lies in c's own AGP zone and in no other bound
         * zone. The zones come from the module's own ledger, not from the
         * open's size formula: without the guard scanline the row starts
         * exactly where the next 64-KiB aligned allocation begins (review
         * r3's probe). */
        const uint64_t row = info.depth + (uint64_t)(dr3 >> 16) * PITCH, row_end = row + PITCH;
        assert(((dr3 & 0xffffu) + 1) * 2u <= PITCH);
        unsigned own = 0, zones = 0;
        struct drm_agp_mem *z;
        list_for_each_entry(z, &d->dev.agp->memory, head) {
            if (!z->bound) continue;
            const uint64_t lo = z->bound - d->dev.agp->base, hi = lo + (uint64_t)z->pages * 4096u;
            zones++;
            if (lo == info.front) { own++; assert(row_end <= hi); }
            else assert(row_end <= lo || row >= hi);
        }
        assert(own == 1 && zones > 2);
    }
    /* CLEAR, SWAP, GETAGE, FLUSH through the module; the age comes back */
    struct mesa_wire plain = call.w;
    plain.state.BufferState[I810_DESTREG_DI1] = info.back | PITCH_BITS;
    plain.vertex_bytes = 0; plain.vertex = (drm_i810_vertex_t){ 0, 0, 0 };
    plain.clear = (drm_i810_clear_t){ 0x1234, 0xffff, I810_FRONT | I810_BACK };
    assert(i810_mesa_module_control(c, DRM_I810_CLEAR, &plain, sizeof(plain)) == 0);
    assert(i810_mesa_module_control(c, DRM_I810_SWAP, &plain, sizeof(plain)) == 0);
    execute();
    assert(i810_mesa_module_control(c, DRM_I810_GETAGE, &plain, sizeof(plain)) == 0 && plain.state.last_dispatch == s->last_dispatch);
    assert(i810_mesa_module_control(c, DRM_I810_FLUSH, &plain, sizeof(plain)) == 0);
    /* FLIP needs the X server's pf_enabled (i810_flip_bufs: page flipping not enabled -> refused) */
    int flip = i810_mesa_module_control(c, DRM_I810_FLIP, &plain, sizeof(plain));
    assert(flip == 0 || flip == -EINVAL);
    /* refusals: record shape, vertex bytes on a non-vertex call, unknown call */
    assert(i810_mesa_module_control(c, DRM_I810_VERTEX, &call, sizeof(call.w) + 72) == -EINVAL);
    plain.vertex_bytes = 4;
    assert(i810_mesa_module_control(c, DRM_I810_SWAP, &plain, sizeof(plain)) == -EINVAL);
    plain.vertex_bytes = 0;
    assert(i810_mesa_module_control(c, DRM_I810_MC, &plain, sizeof(plain)) == -EINVAL);
    assert(i810_mesa_module_control(c, DRM_I810_SWAP, &plain, 8) == -EINVAL);
    /* fx-intelops round 9 item 14: texture upload into the master's shared
     * AGP heap, no kernel texel copy and no allocation. The first access of
     * a client that does not own the heap claims it emptied (-ESTALE, nothing
     * written: the process replays its RAM image, sdk/mesa/device.c); the
     * owner then writes and reads it in place. */
    uint8_t tex[64], back[64];
    for (int i = 0; i < 64; i++) tex[i] = (uint8_t)i;
    unsigned untouched_live = m.live;
    memset(m.ap + info.texture, 0xa5, 64);             /* an earlier client's texels */
    m.allocs = 0; m.fail_alloc_at = 0;                 /* every allocation would fail */
    assert(i810_mesa_module_access(c, info.texture, tex, 64, true) == -ESTALE);
    for (unsigned i = 0; i < 64; i++) assert(!m.ap[info.texture + i]);
    assert(!m.ap[info.texture + info.texture_bytes - 1]);
    assert(!_DRM_LOCK_IS_HELD(hw_lock(d)->lock));
    assert(i810_mesa_module_access(c, info.texture, tex, 64, true) == 0 && !memcmp(m.ap + info.texture, tex, 64));
    memset(back, 0xff, sizeof(back));
    assert(i810_mesa_module_access(c, info.texture, back, 64, false) == 0 && !memcmp(back, tex, 64));
    m.fail_alloc_at = -1;
    assert(m.live == untouched_live && !_DRM_LOCK_IS_HELD(hw_lock(d)->lock));
    /* Another process never reads c's texels: its access claims and empties
     * the heap first; untextured calls claim nothing. */
    assert(!i810_mesa_module_control(c2, DRM_I810_GETAGE, &plain, sizeof(plain)) && !memcmp(m.ap + info.texture, tex, 64));
    memset(back, 0xff, sizeof(back));
    assert(i810_mesa_module_access(c2, other.texture, back, 64, false) == -ESTALE && back[0] == 0xff);
    assert(!m.ap[info.texture + 1]);
    assert(i810_mesa_module_access(c2, other.texture, back, 64, false) == 0 && !back[1]);
    uint8_t c2_texels[32]; memset(c2_texels, 0x5c, sizeof(c2_texels));
    assert(!i810_mesa_module_access(c2, other.texture, c2_texels, 32, true));   /* c2's texels */
    assert(m.ap[info.texture] == 0x5c);
    /* c's textured VERTEX while c2 owns the heap: claimed under the
     * QUIESCENT lock, no batch, targets restored; after c's replay it runs. */
    struct { struct mesa_wire w; uint32_t v[19]; } textured;
    memcpy(&textured, &call, sizeof(textured));
    textured.w.state.BufferState[I810_DESTREG_DI1] = info.back | PITCH_BITS;
    textured.w.state.ContextState[I810_CTXREG_MT] |= MT_TEXEL0_ENABLE;
    const uint32_t texel_state[8] = {GFX_OP_MAP_INFO, MI1_FMT_16BPP, 3u | (3u << 16), info.texture,
        GFX_OP_MAP_FILTER, GFX_OP_MAP_LOD_CTL, GFX_OP_MAP_LOD_LIMITS, GFX_OP_MAP_COORD_SETS};
    memcpy(textured.w.state.TexState[0], texel_state, sizeof(texel_state));
    unsigned textured_batches = m.batches;
    assert(i810_mesa_module_control(c, DRM_I810_VERTEX, &textured, sizeof(textured.w) + 76) == -ESTALE);
    assert(m.batches == textured_batches && !m.ap[info.texture] && !_DRM_LOCK_IS_HELD(hw_lock(d)->lock));
    assert(priv(d)->front_offset == 0 && priv(d)->back_offset == BACK_OFFSET && priv(d)->depth_offset == DEPTH_OFFSET);
    assert(!i810_mesa_module_access(c, info.texture, tex, 64, true));          /* the replay */
    assert(!i810_mesa_module_control(c, DRM_I810_VERTEX, &textured, sizeof(textured.w) + 76));
    execute();
    assert(m.batches == textured_batches + 1 && !m.unknown && !memcmp(m.ap + info.texture, tex, 64));
    assert(!i810_mesa_module_control(c2, DRM_I810_VERTEX, &call, sizeof(call.w) + 76));   /* untextured */
    execute();
    assert(m.batches == textured_batches + 2 && !memcmp(m.ap + info.texture, tex, 64));
    /* fx-intelops round 10 (review r3 finding 5): a claim clears the 64-KiB
     * granules written since the previous claim, not the whole heap. c
     * writes granules 0 and 2; c2's claim empties exactly those. The
     * sentinel in granule 3, written past the module (a heap granule is
     * otherwise zero unless written through it), shows that an unwritten
     * granule is not scrubbed again. */
    {
        const uint32_t granule = 65536u;
        assert(info.texture_bytes == 4 * granule);
        assert(!i810_mesa_module_access(c, info.texture + 2 * granule + 100, tex, 64, true));
        m.ap[info.texture + 3 * granule + 7] = 0x77;
        memset(back, 0xff, sizeof(back));
        assert(i810_mesa_module_access(c2, other.texture, back, 64, false) == -ESTALE);
        for (uint32_t i = 0; i < 3 * granule; i++) assert(!m.ap[info.texture + i]);
        assert(m.ap[info.texture + 3 * granule + 7] == 0x77);
        m.ap[info.texture + 3 * granule + 7] = 0;
        /* c2 wrote nothing: c's claim clears nothing and the heap is zero. */
        assert(i810_mesa_module_access(c, info.texture, back, 64, false) == -ESTALE);
        for (uint32_t i = 0; i < info.texture_bytes; i++) assert(!m.ap[info.texture + i]);
        assert(!i810_mesa_module_access(c, info.texture, tex, 64, true));
    }
    assert(i810_mesa_module_access(c, info.back, back, 64, false) == 0);
    assert(i810_mesa_module_access(c, 0x00100000u, back, 64, false) == -EINVAL);   /* DMA buffers: not a plane */
    assert(i810_mesa_module_access(c, info.texture + info.texture_bytes - 32, tex, 64, true) == -EINVAL);
    /* DMA SWAP/clear never touched the desktop or the other client. */
    assert(m.ap[0] == 0 && m.ap[other.front] == 0 && m.ap[other.back] == 0);
    assert(ap32(info.front) == 0x12341234u && ap32(info.back) == 0x12341234u);
    assert(priv(d)->front_offset == 0 && priv(d)->back_offset == BACK_OFFSET && priv(d)->depth_offset == DEPTH_OFFSET);
    assert(i810_mesa_module_access(c2, info.back, back, 64, false) == -EINVAL);
    struct i810_mesa_surface desktop = {m.ap, W, H, PITCH, PITCH * H, 16};
    const uint32_t clipped[2][6] = {{0,0,10,20,4,3},{8,9,30,40,2,2}};
    assert(!i810_mesa_module_present(c, false, &desktop, clipped, 2));
    uint16_t pixel; memcpy(&pixel, m.ap + 20 * PITCH + 10 * 2, 2); assert(pixel == 0x1234);
    memcpy(&pixel, m.ap + 20 * PITCH + 9 * 2, 2); assert(pixel == 0);
    const uint32_t invalid[2][6] = {{0,0,0,0,1,1},{0,0,W,0,2,1}};
    assert(i810_mesa_module_present(c, false, &desktop, invalid, 2) == -EINVAL && m.ap[0] == 0);
    const uint32_t full[1][6] = {{0,0,0,0,W,H}};
    assert(!i810_mesa_module_present(c, false, &desktop, full, 1));
    uint16_t green = 0x07e0;
    assert(!i810_mesa_module_access(c2, other.back, &green, 2, true));
    const uint32_t one[1][6] = {{0,0,0,0,1,1}};
    assert(!i810_mesa_module_present(c2, true, &desktop, one, 1));
    memcpy(&pixel, m.ap, 2); assert(pixel == green);
    assert(!i810_mesa_module_present(c, false, &desktop, one, 1));
    memcpy(&pixel, m.ap, 2); assert(pixel == 0x1234);
    uint32_t xrgb = 0;
    struct i810_mesa_surface converted = {&xrgb, 1, 1, 4, 4, 32};
    assert(!i810_mesa_module_present(c2, true, &converted, one, 1) && xrgb == 0x0000ff00);
    assert(!i810_mesa_module_present(c, false, &desktop, NULL, 0));
    /* A flipped master's page is unrelated to the native offscreen pair. */
    priv(d)->current_page = 1; s->pf_enabled = s->pf_active = s->pf_current_page = 1;
    plain.clear = (drm_i810_clear_t){0x4567,0,I810_BACK};
    assert(!i810_mesa_module_control(c, DRM_I810_CLEAR, &plain, sizeof(plain)));execute();
    assert((ap32(info.back) & 65535) == 0x4567 && (ap32(info.front) & 65535) == 0x1234);
    assert(!i810_mesa_module_control(c, DRM_I810_SWAP, &plain, sizeof(plain)));execute();
    assert((ap32(info.front) & 65535) == 0x4567 && priv(d)->current_page == 1 && s->pf_current_page == 1);
    memcpy(&pixel,m.ap,2);assert(pixel == 0x1234);
    priv(d)->current_page = 0; s->pf_enabled = s->pf_active = s->pf_current_page = 0;
    /* a lost transaction refuses; an i8103d borrow defers close */
    owner_access_error = -EIO;
    assert(i810_mesa_module_control(c, DRM_I810_SWAP, &plain, sizeof(plain)) == -EIO);
    owner_access_error = 0;
    assert(i810_drm_exclusive_begin(3000) == 0);
    assert(i810_mesa_module_close(c2) == -EBUSY);
    i810_drm_exclusive_end();
    assert(i810_mesa_module_close(c2) == 0 && i810_mesa_module_close(c) == 0);
    /* A mode ending partway through a tile still owns the whole tile row. */
    screen.height = H - 1;
    assert(i810_drm_owner_publish(o, &screen) == 0);
    /* Round 10 (finding 5): with no module client left, the next claim
     * clears the whole heap (a new owner's first claim does the same). */
    m.ap[screen.texture_offset + screen.texture_bytes - 1] = 0x66;
    assert(i810_mesa_module_open(&c, &info) == 0);
    assert(info.back - info.front == H * PITCH && info.depth - info.back == H * PITCH);
    assert(i810_mesa_module_access(c, info.texture, tex, 64, true) == -ESTALE);
    assert(!m.ap[info.texture + info.texture_bytes - 1] && !m.ap[info.texture]);
    assert(i810_mesa_module_close(c) == 0);
    /* Round 11 (review r4 finding 6): a client discarded while its close is
     * refused (an i8103d borrow) is parked on the owner's orphan list, keeps
     * the owner alive, and the next reap after the borrow frees it. */
    unsigned discard_live = m.live;
    assert(i810_mesa_module_open(&c, &info) == 0 && m.live > discard_live);
    assert(i810_drm_exclusive_begin(3000) == 0);
    i810_mesa_module_discard(c); c = NULL;
    assert(m.live > discard_live && i810_drm_owner_reap(o) == -EBUSY);   /* still borrowed: parked again */
    assert(i810_drm_owner_destroy(o) < 0);                            /* the orphan retains its owner */
    i810_drm_exclusive_end();
    assert(!i810_drm_owner_reap(o) && m.live == discard_live && !i810_drm_owner_reap(o));
    i810_mesa_module_discard(NULL);
    assert(i810_mesa_module_open(&c, &info) == 0);
    i810_mesa_module_discard(c); c = NULL;                            /* close succeeds: nothing parked */
    assert(m.live == discard_live && !i810_drm_owner_reap(o));
    assert(ops->close(o, mf) == 0 && i810_drm_owner_destroy(o) == 0);
    assert(m.live == 0 && !m.status_taken);
    printf("mesa module: open only with a live published module, VERTEX via GETBUF/copy/VERTEX, SAREA image in/out "
           "with kernel fields kept, context takeover re-upload, CLEAR/SWAP/GETAGE/FLUSH/FLIP, engine-idle stop proof (dispatched buffer, client-held lock), wire refusals, "
           "aperture access bounds, shared texture heap claim (emptied, -ESTALE, no kernel texel copy, textured VERTEX after replay), "
           "round 10: Mesa's DR3 with nbox 0 inside the client's guard scanline, written-granule-only claims, whole-heap clear with no client, "
           "lost authority, borrow-deferred close, round 11: discarded client parked on a refused close and reaped after the borrow PASS\n");
}

static void test_open_orphans(void)
{
    for (unsigned lost = 0; lost < 2; lost++) {
        reset_model(); memset(&agp,0,sizeof(agp));
        struct i810_drm_owner_desc desc = {.ctx=&owner_ctx,.pci_device=lost ? 0x1132 : 0x7121,
            .mmio=m.mmio,.mmio_bus=MMIO_BUS,.mmio_bytes=MMIO_BYTES,.aperture=m.ap,
            .aperture_bus=AP_BASE,.aperture_bytes=AP_BYTES,.access=o_access,.set_master=o_master,.agp=&agp_ops};
        struct i810_drm_owner *o=NULL;
        assert(!i810_drm_owner_create(&desc,&o));
        struct ci810_device *d=i810_drm_owner_device(o);
        struct ci810_file *master=ci810_open_master(d);
        struct tokens tk; drm_i810_init_t init;
        master_bound_bytes=4u<<20;
        assert(!a_acquire(NULL) && !master_sequence(master,&tk,&init));
        struct i810_drm_screen screen={.device_id=desc.pci_device,.width=W,.height=H,.cpp=2,
            .pitch=PITCH,.pitch_bits=PITCH_BITS,.back_offset=BACK_OFFSET,.depth_offset=DEPTH_OFFSET,
            .texture_offset=0x240000,.texture_bytes=0x40000,.sarea_priv_offset=DRI_SAREA_BYTES,
            .sarea_token=tk.sarea};
        assert(!i810_drm_owner_publish(o,&screen));
        long baseline=m.live;
        agp_allocation_hook=open_rollback_injection; rollback_lost=lost;
        struct i810_mesa_module *c=NULL; struct i810_mesa_module_screen info;
        assert(i810_mesa_module_open(&c,&info)==-ENOMEM && !c && d->open_count==2 && !agp_allocation_hook);
        assert(i810_drm_owner_reap(o)<0 && m.live>baseline);
        assert(i810_drm_owner_destroy(o)<0);                 /* the orphan retains its owner */
        d->idle_locked=false; *(uint16_t *)(m.mmio+0x2090)=0x7b;
        execute();
        assert(!i810_drm_owner_reap(o) && d->open_count==1 && m.live==baseline);
        assert(!i810_drm_provider_ops.close(o,master));
        assert(!i810_drm_owner_destroy(o) && !m.live && !m.status_taken);
    }
    puts("PASS R9 failed-open busy/lost orphans retain their file, reap after independent proof, and permit final owner stop");
}

int main(void)
{
    test_probe();
    test_nested_entry();
    test_yield_and_light_lock();
    test_waiting_file_lifetime();
    test_lifecycle();
    test_vertex();
    test_mc_and_master_buffers();
    test_clear_swap_flip();
    test_lock_and_reclaim();
    test_lockup();
    test_core();
    test_owner_provider();
    test_mesa_module();
    test_faults();
    test_open_orphans();
    printf("i810 DRM module (Linux v6.1.100 i810_dma.c/i810_drv.c whole): PASS\n");
    return 0;
}
