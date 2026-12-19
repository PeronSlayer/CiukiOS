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

#define MMIO_BUS 0xfeb80000u
#define MMIO_BYTES 0x80000u
#define AP_BASE 0xd8000000u
#define AP_BYTES (4u << 20)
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
static void p_delay(void *c, uint32_t us) { (void)c; m.now += (uint64_t)us * m.delay_scale; execute(); }
static void p_sleep(void *c, uint32_t us) { (void)c; m.now += us; }
static int p_master(void *c) { (void)c; m.set_master++; return 0; }
static int p_vformat(char *b, size_t n, const char *f, va_list ap) { return vsnprintf(b, n, f, ap); }
static void p_log(void *c, const char *line) { (void)c; m.logs++; snprintf(m.last_log, sizeof(m.last_log), "%s", line); }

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
static int master_sequence(struct ci810_file *mf, struct tokens *t, drm_i810_init_t *init_out)
{
    int e;
    /* drmAddMap(MMIOAddr, I810_REG_SIZE, DRM_REGISTERS) */
    if ((e = ci810_add_map(mf, CI810_MAP_REGISTERS, MMIO_BUS, MMIO_BYTES, &t->regs))) return e;
    /* DRIScreenInit: SAREA_MAX with the lock */
    if ((e = ci810_add_sarea(mf, SAREA_MAX, &t->sarea))) return e;
    /* drmAgpAcquire/Enable, drmAgpAlloc/Bind of the system memory pool at 0 */
    if ((e = ci810_agp_bind(mf, 0, AP_BYTES))) return e;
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
        assert(d->dev.agp && d->dev.agp->base == AP_BASE && d->dev.agp->agp_info.aper_size == 4);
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
    assert(ci810_reply_bytes(DRM_I810_VERTEX) == 0);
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
    rig_down(&r);                                                  /* close paths stay bounded */
    printf("lockup: bounded ring wait, device lost, ring ioctls -EIO, bounded close PASS\n");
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

int main(void)
{
    test_probe();
    test_lifecycle();
    test_vertex();
    test_mc_and_master_buffers();
    test_clear_swap_flip();
    test_lock_and_reclaim();
    test_lockup();
    test_faults();
    printf("i810 DRM module (Linux v6.1.100 i810_dma.c/i810_drv.c whole): PASS\n");
    return 0;
}
