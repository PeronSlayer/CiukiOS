/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2 host model of an NV04-NV2x adapter for the Linux v3.3
 * nouveau DRM port (src/kernel/drivers/video/nv2d/mesa). It is a test
 * fixture, not a driver: BAR0 registers, PTIMER, PFB sizing, instance memory
 * (RAMIN), the PFIFO DMA pusher and puller, PGRAPH interrupts and the
 * memory-to-memory and 2D copy engines, as far as the port's paths need.
 *
 * Sources of the modelled behaviour:
 *  - DMA pusher commands (method headers, NV04 old jump, NV1A+ call and
 *    return, USER DMA_PUT/GET/REF_CNT): envytools hw/fifo/dma-pusher.rst
 *    (https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html).
 *  - Software engine objects raise CACHE_ERROR: envytools hw/fifo/puller.rst.
 *  - RAMHT entry, RAMFC layout, ctxdma words, interrupt status bits, the
 *    registers the interrupt handlers read and the methods the NV04/NV1x
 *    PGRAPH leaves to software: the Linux v3.3 sources the port runs
 *    (nouveau_ramht.c, nv04_fifo.c, nv10_fifo.c, nouveau_object.c,
 *    nouveau_sgdma.c, nv04_graph.c, nv10_graph.c, nouveau_reg.h). The
 *    trapped (class, method) pairs are generated from their NVOBJ_MTHD
 *    lines (nouveau_traps.h, written by test_nouveau_port.py).
 * Instance memory is a separate 1 MiB array: Linux never reaches it through
 * BAR1 (it keeps the top ramin_rsvd_vram of VRAM out of TTM), and envytools
 * does not document its VRAM placement on NV04-NV2x. */
#ifndef NOUVEAU_GPU_MODEL_H
#define NOUVEAU_GPU_MODEL_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
extern int memfd_create(const char *, unsigned);
extern int ftruncate(int, off_t);
extern int close(int);
#include "nouveau_reg.h"
#include "nouveau_traps.h" /* struct nvgm_trap nvgm_traps[] */
/* NV_SW channel methods (nouveau_drv.h): the NV17+ puller semaphores. */
#define NVGM_SEMAPHORE_DMA 0x60u
#define NVGM_SEMAPHORE_OFFSET 0x64u
#define NVGM_SEMAPHORE_ACQUIRE 0x68u
#define NVGM_SEMAPHORE_RELEASE 0x6cu

#define NVGM_BAR1 0xe0000000u
#define NVGM_BUS_BASE 0x10000000u
#define NVGM_PAGES 16384u   /* 64 MiB: the owner's reservation covers ram_budget */
#define NVGM_CHANNELS 32
#define NVGM_OBJECTS 256
#define NVGM_RAMIN_BYTES (1u << 20)

#include "nouveau_raster_types.h"
struct nvgm_chan {
    uint32_t put, get, inst, ref_cnt, subr;
    uint32_t run_addr, run_count, run_ni;   /* current method header */
    int subr_active, loaded, stalled;
    uint32_t subc_inst[8], subc_engine[8];
    uint32_t sema_inst, sema_offset;
    uint32_t pending_method, pending_data; /* a method waiting for an engine */
    int has_pending;
};
struct nvgm {
    uint32_t chipset, device, vram_bytes;
    uint8_t *vram;
    uint32_t *regs;            /* 0x000000-0x6fffff, word indexed */
    uint8_t ramin[NVGM_RAMIN_BYTES];
    uint8_t crtc_index[2], crtc[2][256];
    uint8_t *pages[NVGM_PAGES];
    /* Optional borrowed arena/GATT for coherent AGP CPU aliases. */
    uint8_t *page_arena;
    int vram_fd, pages_fd;
    unsigned cpu_views, cpu_binds;
    uint32_t *agp_gatt;
    unsigned agp_fetches;
    uint64_t now_ns;
    struct nvgm_chan chan[NVGM_CHANNELS];
    int cur;
    int hung, bus_fault;
    uint32_t pfifo_intr, pgraph_intr, nsource, trapped_addr, trapped_data;
    uint32_t cache_method, cache_data;
    int pgraph_stalled, in_pump;
    uint32_t last_surf2d;      /* PGRAPH 2D surface state: the last surf2d programmed */
    struct nvgm_object objects[NVGM_OBJECTS];
    /* statistics */
    unsigned methods, binds, draws, sw_traps, ctx_switches, cache_errors, ref_updates, semaphores;
    unsigned m2mf_copies, blits, solids, notifies, pusher_errors, dma_faults, kicks, pages_live, pages_peak;
    unsigned class_methods[0x600];
    uint64_t m2mf_bytes;
    /* Explicit functional-triangle subset; complex command tests leave it off. */
    int raster_enabled, drop_triangles, smear_triangles;
    unsigned triangles, fragments, raster_errors;
    /* fx-gpunv A9: the two PCRTC vblank interrupts (v3.3 nvreg.h 150-152
     * NV_PCRTC_INTR_0 bit 0 latched at each vertical blank and cleared by
     * writing 1, NV_PCRTC_INTR_EN_0; the second head at +0x2000;
     * nouveau_reg.h 128-129 PMC_INTR_0 bits 24/25 = INTR & INTR_EN). A
     * period of 0 (the default) never latches a vblank. */
    uint64_t vblank_ns, vblank_due[2];
    uint32_t crtc_intr[2];
    unsigned vblanks[2];
};

static void nvgm_pump(struct nvgm *g);

static void nvgm_init(struct nvgm *g, uint32_t chipset, uint32_t device, uint32_t vram_bytes)
{
    memset(g, 0, sizeof(*g));
    g->chipset = chipset;
    g->device = device;
    g->vram_bytes = vram_bytes;
    g->vram_fd = memfd_create("nouveau-vram", 0);
    g->pages_fd = memfd_create("nouveau-pages", 0);
    if (g->vram_fd < 0 || g->pages_fd < 0 || ftruncate(g->vram_fd, vram_bytes) ||
        ftruncate(g->pages_fd, NVGM_PAGES * 4096u)) abort();
    g->vram = mmap(NULL, vram_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, g->vram_fd, 0);
    g->page_arena = mmap(NULL, NVGM_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_SHARED, g->pages_fd, 0);
    g->regs = calloc(0x700000 / 4, 4);
    if (g->vram == MAP_FAILED || g->page_arena == MAP_FAILED || !g->regs) abort();
    g->now_ns = 1000000;
    g->cur = NVGM_CHANNELS - 1;
    /* PMC_BOOT_0 as nouveau_load decodes it. */
    g->regs[NV03_PMC_BOOT_0 / 4] = chipset < 0x10 ? (chipset == 5 ? 0x20104000u : 0x20004000u) : (chipset << 20) | 0xa1u;
    /* Synthetic, freely distributable BMP 1.01 ROM. The upstream parser
     * reads this through PROM, validates the PCI signature/checksum and
     * discovers legacy I2C/output defaults. No vendor firmware is used. */
    uint8_t *rom = (uint8_t *)g->regs + 0x300000u;
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = 1;
    rom[0x18] = 0x20; memcpy(rom + 0x20, "PCIR", 4);
    memcpy(rom + 0x80, "\xff\x7fNV", 5);
    rom[0x85] = 1; rom[0x86] = 1;
    rom[0x8d] = 3; /* BIOS major version: execute the old-style scripts */
    rom[0x8f] = 1; /* init table at 0x100 */
    const uint8_t script[] = {0x7a, 0x00, 0x11, 0x00, 0x00, 0x02, 0xb0, 0xad, 0x1b, 0x71};
    memcpy(rom + 0x100, script, sizeof(script));
    /* First eight BMP bytes have their own checksum. */
    unsigned sum = 0;
    for (unsigned i = 0x80; i < 0x87; i++) sum += rom[i];
    rom[0x87] = (uint8_t)-sum;
    sum = 0; for (unsigned i = 0; i < 511; i++) sum += rom[i];
    rom[511] = (uint8_t)-sum;
    g->crtc[0][6] = 0x80; /* firmware has POSTed the adapter */
    g->regs[0x680500 / 4] = 0x0000640a; /* NVPLL: nonzero core clock */
    g->regs[0x680504 / 4] = 0x0000640a; /* MPLL */
    /* PFB: NV04 BOOT_0 amount code (nouveau_mem_detect_nv04), NV10+ MiB field. */
    g->regs[NV04_PFB_BOOT_0 / 4] = vram_bytes >= (32u << 20) ? 0 : vram_bytes >= (16u << 20) ? 3 : vram_bytes >= (8u << 20) ? 2 : 1;
    g->regs[NV04_PFB_FIFO_DATA / 4] = vram_bytes & NV10_PFB_FIFO_DATA_RAM_AMOUNT_MB_MASK;
    g->regs[0x101000 / 4] = 0x40; /* PEXTDEV strap: 14.318 MHz crystal */
}

static void nvgm_free(struct nvgm *g)
{
    if (g->cpu_views) abort();
    munmap(g->page_arena, NVGM_PAGES * 4096u);
    munmap(g->vram, g->vram_bytes);
    close(g->vram_fd); close(g->pages_fd);
    free(g->regs);
}

/* Host DMA pages: the bus address names the page. */
static void *nvgm_page_alloc(struct nvgm *g, uint32_t *bus)
{
    /* Deliberately nonconsecutive pinned pages: vmap must build aliases,
     * rather than accidentally pass on an arena's contiguous allocation. */
    for (unsigned slot = 1; slot < NVGM_PAGES; slot++) {
        unsigned i = (slot * 8191u) % NVGM_PAGES;
        if (g->pages[i]) continue;
        g->pages[i] = g->page_arena ? g->page_arena + i * 4096u : calloc(1, 4096);
        if (g->page_arena) memset(g->pages[i], 0, 4096);
        if (!g->pages[i]) return NULL;
        *bus = NVGM_BUS_BASE + i * 4096u;
        if (++g->pages_live > g->pages_peak) g->pages_peak = g->pages_live;
        return g->pages[i];
    }
    return NULL;
}

static void nvgm_page_free(struct nvgm *g, void *ptr, uint32_t bus)
{
    unsigned i = (bus - NVGM_BUS_BASE) / 4096u;
    if (bus < NVGM_BUS_BASE || i >= NVGM_PAGES || g->pages[i] != ptr) { fprintf(stderr, "model: bad page free %08x\n", bus); abort(); }
    if (!g->page_arena) free(ptr);
    g->pages[i] = NULL;
    g->pages_live--;
}

static void *nvgm_cpu_reserve(struct nvgm *g, uint32_t bytes)
{
    void *p = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    g->cpu_views++;
    return p;
}
static int nvgm_cpu_bind(struct nvgm *g, void *address, const uint32_t *frames, uint32_t count, int iomem)
{
    if (!frames) return mprotect(address, (size_t)count * 4096u, PROT_NONE) ? -1 : 0;
    for (unsigned i = 0; i < count; i++) {
        uint32_t base = iomem ? NVGM_BAR1 : NVGM_BUS_BASE;
        uint32_t bytes = iomem ? g->vram_bytes : NVGM_PAGES * 4096u;
        if (frames[i] < base || frames[i] - base >= bytes || (frames[i] & 4095u) ||
            (!iomem && !g->pages[(frames[i] - base) / 4096u])) return -1;
    }
    for (unsigned i = 0; i < count; i++) {
        void *wanted = (char *)address + i * 4096u;
        if (mmap(wanted, 4096u, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
                 iomem ? g->vram_fd : g->pages_fd, frames[i] - (iomem ? NVGM_BAR1 : NVGM_BUS_BASE)) != wanted) return -1;
    }
    g->cpu_binds++;
    return 0;
}
static void nvgm_cpu_release(struct nvgm *g, void *address, uint32_t bytes)
{
    if (!g->cpu_views || munmap(address, bytes)) abort();
    g->cpu_views--;
}

static uint32_t nvgm_ri32(struct nvgm *g, uint32_t at)
{
    uint32_t v;
    if (at > NVGM_RAMIN_BYTES - 4) return 0;
    memcpy(&v, g->ramin + at, 4);
    return v;
}

/* A bus address: a host DMA page or the adapter's own BAR1 (NV04 fetches
 * its VRAM push buffers over PCI, nouveau_channel.c "NV04 cmdbuf hack"). */
static uint8_t *nvgm_bus(struct nvgm *g, uint32_t bus)
{
    if (bus >= NVGM_BAR1 && bus - NVGM_BAR1 < g->vram_bytes) return g->vram + (bus - NVGM_BAR1);
    if (g->agp_gatt && bus >= 0x80000000u && bus - 0x80000000u < NVGM_PAGES * 4096u) {
        uint32_t phys = g->agp_gatt[(bus - 0x80000000u) / 4096u];
        if (!phys) return NULL;
        bus = phys + (bus & 4095u); g->agp_fetches++;
    }
    unsigned i = (bus - NVGM_BUS_BASE) / 4096u;
    if (bus >= NVGM_BUS_BASE && i < NVGM_PAGES && g->pages[i]) return g->pages[i] + (bus & 4095u);
    return NULL;
}

/* ctxdma words of nouveau_gpuobj_dma_new / nouveau_sgdma_init: word0 class,
 * bit 12 page table present, bit 13 linear, bits 16-17 target (0 VRAM, 2/3
 * PCI), bits 20-31 base adjust; word1 limit; word2 linear frame or the
 * first page-table entry (frame | 3). Returns one byte pointer or NULL. */
static uint8_t *nvgm_dma(struct nvgm *g, uint32_t inst, uint32_t offset, uint32_t bytes)
{
    uint32_t at = inst << 4, w0 = nvgm_ri32(g, at), limit = nvgm_ri32(g, at + 4);
    if (!(w0 & 0x1000) || offset > limit || bytes - 1 > limit - offset) { g->dma_faults++; return NULL; }
    uint32_t a = (w0 >> 20) + offset, phys;
    if (w0 & 0x2000) phys = (nvgm_ri32(g, at + 8) & ~0xfffu) + a;
    else {
        if (((a & 0xfffu) + bytes) > 4096) { g->dma_faults++; return NULL; }
        uint32_t pte = nvgm_ri32(g, at + 8 + (a >> 12) * 4);
        if (!(pte & 1)) { g->dma_faults++; return NULL; }
        phys = (pte & ~0xfffu) + (a & 0xfffu);
    }
    if (((w0 >> 16) & 3) == 0) {
        if (phys > g->vram_bytes || bytes > g->vram_bytes - phys) { g->dma_faults++; return NULL; }
        return g->vram + phys;
    }
    uint8_t *p = nvgm_bus(g, phys);
    if (!p || ((phys & 0xfffu) + bytes > 4096 && phys < NVGM_BAR1)) { g->dma_faults++; return NULL; }
    return p;
}

/* RAMHT (NV03_PFIFO_RAMHT: base, size) searched for (handle, channel). */
static int nvgm_ramht(struct nvgm *g, int chid, uint32_t handle, uint32_t *inst, uint32_t *engine)
{
    uint32_t reg = g->regs[NV03_PFIFO_RAMHT / 4], base = (reg & 0xffff) << 8, entries = 1u << (((reg >> 16) & 0xf) + 9);
    for (uint32_t i = 0; i < entries; i++) {
        uint32_t h = nvgm_ri32(g, base + i * 8), ctx = nvgm_ri32(g, base + i * 8 + 4);
        if ((ctx & 0x80000000u) && h == handle && ((ctx >> NV_RAMHT_CONTEXT_CHANNEL_SHIFT) & 0x1f) == (uint32_t)chid) {
            *inst = ctx & 0xffff;
            *engine = (ctx >> NV_RAMHT_CONTEXT_ENGINE_SHIFT) & 3;
            return 1;
        }
    }
    return 0;
}

static struct nvgm_object *nvgm_object(struct nvgm *g, uint32_t inst)
{
    struct nvgm_object *free_slot = NULL;
    for (unsigned i = 0; i < NVGM_OBJECTS; i++) {
        if (g->objects[i].live && g->objects[i].inst == inst) return &g->objects[i];
        if (!g->objects[i].live && !free_slot) free_slot = &g->objects[i];
    }
    if (!free_slot) abort();
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->live = 1;
    free_slot->inst = inst;
    free_slot->grclass = nvgm_ri32(g, inst << 4) & 0xfff;
    return free_slot;
}

/* RAMFC entry (NV03_PFIFO_RAMFC: base; 64-byte entries when bit 16). */
static uint32_t nvgm_ramfc(struct nvgm *g, int chid)
{
    uint32_t reg = g->regs[NV03_PFIFO_RAMFC / 4];
    return ((reg & 0xffff) << 8) + (uint32_t)chid * ((reg & 0x10000) ? 64u : 32u);
}

static void nvgm_save_ramfc(struct nvgm *g, int chid)
{
    struct nvgm_chan *c = &g->chan[chid];
    if (!c->loaded || !(g->regs[NV04_PFIFO_MODE / 4] & (1u << chid))) return;
    uint32_t fc = nvgm_ramfc(g, chid), engine = 0;
    if (fc + 32 > NVGM_RAMIN_BYTES) abort();
    memcpy(g->ramin + fc, &c->put, 4); memcpy(g->ramin + fc + 4, &c->get, 4);
    uint32_t inst_at = g->chipset < 0x10 ? 8 : 12;
    memcpy(g->ramin + fc + inst_at, &c->inst, 4);
    if (g->chipset >= 0x10) memcpy(g->ramin + fc + 8, &c->ref_cnt, 4);
    for (unsigned i = 0; i < 8; i++) engine |= (c->subc_engine[i] & 15) << (i * 4);
    memcpy(g->ramin + fc + (g->chipset < 0x10 ? 20 : 24), &engine, 4);
}

static void nvgm_load_ramfc(struct nvgm *g, int chid)
{
    struct nvgm_chan *c = &g->chan[chid];
    uint32_t fc = nvgm_ramfc(g, chid);
    c->put = nvgm_ri32(g, fc);
    c->get = nvgm_ri32(g, fc + 4);
    c->inst = nvgm_ri32(g, fc + (g->chipset < 0x10 ? 8 : 12)) & 0xffff;
    if (g->chipset >= 0x10) c->ref_cnt = nvgm_ri32(g, fc + 8);
    uint32_t engine = nvgm_ri32(g, fc + (g->chipset < 0x10 ? 20 : 24));
    for (unsigned i = 0; i < 8; i++) c->subc_engine[i] = (engine >> (i * 4)) & 15;
    c->loaded = 1;
}

static int nvgm_old_ctx_switch(const struct nvgm *g) { return g->chipset < 0x20; }

static uint32_t nvgm_pgraph_chid(struct nvgm *g)
{
    uint32_t control = g->regs[(g->chipset < 0x10 ? NV04_PGRAPH_CTX_CONTROL : NV10_PGRAPH_CTX_CONTROL) / 4];
    uint32_t user = g->regs[(g->chipset < 0x10 ? NV04_PGRAPH_CTX_USER : NV10_PGRAPH_CTX_USER) / 4];
    return (control & 0x00010000) ? user >> 24 : 0xff;
}

static void nvgm_trap(struct nvgm *g, int chid, int subc, uint32_t mthd, uint32_t data, uint32_t intr, uint32_t grclass)
{
    if (g->chipset < 0x10) {
        g->trapped_addr = ((uint32_t)chid << 24) | ((uint32_t)subc << 13) | mthd;
        g->regs[(0x400180 + subc * 4) / 4] = grclass;
    } else {
        g->trapped_addr = ((uint32_t)chid << 20) | ((uint32_t)subc << 16) | mthd;
        g->regs[(0x400160 + subc * 4) / 4] = grclass;
    }
    g->trapped_data = data;
    if (intr != NV_PGRAPH_INTR_CONTEXT_SWITCH) g->nsource = NV03_PGRAPH_NSOURCE_ILLEGAL_MTHD;
    g->pgraph_intr |= intr;
    g->pgraph_stalled = 1;
}

static int nvgm_trapped(const struct nvgm *g, uint32_t grclass, uint32_t mthd)
{
    for (unsigned i = 0; nvgm_traps[i].grclass; i++)
        if (nvgm_traps[i].grclass == grclass && nvgm_traps[i].mthd == mthd &&
            g->chipset >= nvgm_traps[i].first && g->chipset <= nvgm_traps[i].last) return 1;
    return 0;
}

static void nvgm_notify(struct nvgm *g, struct nvgm_object *o)
{
    uint8_t *n = o->dma[0] ? nvgm_dma(g, o->dma[0], 0, 16) : NULL;
    if (!n) return;
    uint32_t words[4] = {(uint32_t)g->now_ns, (uint32_t)(g->now_ns >> 32), 0, 0};
    memcpy(n, words, 16);
    g->notifies++;
}

/* Memory-to-memory format (class 0x39): methods 0x30c-0x328, the copy runs
 * at BUFFER_NOTIFY (0x328), as nouveau_bo.c nv04_bo_move_m2mf drives it. */
static void nvgm_m2mf(struct nvgm *g, struct nvgm_object *o)
{
    uint32_t in = o->m[(0x30c - 0x300) / 4], out = o->m[(0x310 - 0x300) / 4];
    int32_t pin = (int32_t)o->m[(0x314 - 0x300) / 4], pout = (int32_t)o->m[(0x318 - 0x300) / 4];
    uint32_t len = o->m[(0x31c - 0x300) / 4], lines = o->m[(0x320 - 0x300) / 4];
    for (uint32_t l = 0; l < lines; l++) {
        for (uint32_t done = 0; done < len;) {
            uint32_t n = len - done, ia = in + (uint32_t)(pin * (int32_t)l) + done, oa = out + (uint32_t)(pout * (int32_t)l) + done;
            if (n > 4096 - (ia & 4095)) n = 4096 - (ia & 4095);
            if (n > 4096 - (oa & 4095)) n = 4096 - (oa & 4095);
            uint8_t *s = nvgm_dma(g, o->dma[1], ia, n), *d = nvgm_dma(g, o->dma[2], oa, n);
            if (!s || !d) return;
            memmove(d, s, n);
            done += n;
            g->m2mf_bytes += n;
        }
    }
    g->m2mf_copies++;
}

/* IMAGE_BLIT (0x5f/0x9f) through CONTEXT_SURFACES_2D (0x42/0x62): FORMAT
 * 0x300, PITCH 0x304 (dst << 16 | src), OFFSET_SOURCE/DESTIN 0x308/0x30c,
 * DMA_IMAGE_SOURCE/DESTIN 0x184/0x188; POINT_IN/OUT 0x300/0x304, SIZE 0x308
 * starts the copy. Formats: A8R8G8B8/X8R8G8B8/Y32 (4 bytes), R5G6B5/X1R5G5B5 (2). */
static void nvgm_blit(struct nvgm *g, struct nvgm_object *blit)
{
    /* The blit reads PGRAPH's current 2D surface state; on NV04 the SURFACES
     * bind itself is a software method (nv04_graph_mthd_bind_surf2d). */
    uint32_t bound = blit->dma[(0x19c - 0x180) / 4] ? blit->dma[(0x19c - 0x180) / 4] : g->last_surf2d;
    struct nvgm_object *s = bound ? nvgm_object(g, bound) : NULL;
    if (!s) return;
    uint32_t fmt = s->m[0], cpp = (fmt == 0xa || fmt == 0xb || fmt == 6 || fmt == 7) ? 4 : 2;
    uint32_t spitch = s->m[1] & 0xffff, dpitch = s->m[1] >> 16, src = s->m[2], dst = s->m[3];
    uint32_t pin = blit->m[0], pout = blit->m[1], size = blit->m[2];
    uint32_t w = size & 0xffff, h = size >> 16, sx = pin & 0xffff, sy = pin >> 16, dx = pout & 0xffff, dy = pout >> 16;
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *sp = nvgm_dma(g, s->dma[1], src + (sy + y) * spitch + sx * cpp, w * cpp);
        uint8_t *dp = nvgm_dma(g, s->dma[2], dst + (dy + y) * dpitch + dx * cpp, w * cpp);
        if (!sp || !dp) return;
        memmove(dp, sp, w * cpp);
    }
    g->blits++;
}

#include "nouveau_raster_model.h"
#ifdef NVGM_DDX
#include "nouveau_ddx_celsius_model.h"
#endif

/* nv04_exa.c's GDI rectangle launch on the original CONTEXT_SURFACES_2D.
 * RECT uses X in the high halfword, unlike IMAGE_BLIT's coordinates. */
static void nvgm_rectangle(struct nvgm *g, struct nvgm_object *o, uint32_t method)
{
    uint32_t bound = o->dma[(0x198 - 0x180) / 4];
    struct nvgm_object *s = nvgm_object(g, bound ? bound : g->last_surf2d);
    if (!s) { g->dma_faults++; return; }
    unsigned cpp = s->m[0] == 6 || s->m[0] == 7 || s->m[0] == 10 || s->m[0] == 11 ? 4 : 2;
    uint32_t point = o->graph[(method - 4) / 4], size = o->graph[method / 4];
    unsigned x = point >> 16, y = point & 0xffff, w = size >> 16, h = size & 0xffff;
    uint32_t color = o->graph[0x3fc / 4], pitch = s->m[1] >> 16;
    uint32_t operation = o->graph[0x2fc / 4];
    struct nvgm_object *rop = operation == 1 ? nvgm_object(g, o->dma[3]) : NULL;
    struct nvgm_object *pattern = operation == 1 ? nvgm_object(g, o->dma[2]) : NULL;
    if (!w || !h) return;
    if ((operation != 3 && operation != 1) || (operation == 1 && (!rop || !pattern)) ||
        (uint64_t)(x + w) * cpp > pitch) { g->dma_faults++; return; }
    for (unsigned row = 0; row < h; row++) {
        uint8_t *dst = nvgm_dma(g, s->dma[2], s->m[3] + (y + row) * pitch + x * cpp, w * cpp);
        if (!dst) return;
        for (unsigned col = 0; col < w; col++) {
            uint32_t result = color;
            if (operation == 1) {
                unsigned bit = ((y + row) & 7) * 8 + ((x + col) & 7);
                uint32_t bitmap = pattern->graph[(0x318 + (bit / 32) * 4) / 4];
                uint32_t p = pattern->graph[(0x310 + ((bitmap >> (bit & 31)) & 1) * 4) / 4];
                uint32_t d = 0;
                memcpy(&d, dst + col * cpp, cpp);
                result = 0;
                for (unsigned truth = 0; truth < 8; truth++) if ((rop->m[0] >> truth) & 1)
                    result |= ((truth & 4) ? p : ~p) & ((truth & 2) ? color : ~color) & ((truth & 1) ? d : ~d);
            }
            memcpy(dst + col * cpp, &result, cpp);
        }
    }
    g->solids++;
}

static void nvgm_graph_method(struct nvgm *g, struct nvgm_object *o, uint32_t mthd, uint32_t data)
{
    uint32_t c = o->grclass;
    o->graph[mthd / 4] = data;
    g->class_methods[c < 0x600 ? c : 0x5ff]++;
    if (mthd >= 0x180 && mthd < 0x1a0) o->dma[(mthd - 0x180) / 4] = data;
    if (mthd >= 0x300 && mthd < 0x340) o->m[(mthd - 0x300) / 4] = data;
    if (mthd == 0x104) { nvgm_notify(g, o); return; }
    if ((c == 0x42 || c == 0x62) && mthd >= 0x300 && mthd < 0x310) g->last_surf2d = o->inst;
    if (c == 0x39 && mthd == 0x328) nvgm_m2mf(g, o);
    if ((c == 0x5f || c == 0x9f) && mthd == 0x308) nvgm_blit(g, o);
    if (c == 0x4a && mthd >= 0x404 && mthd <= 0x4fc && (mthd & 7) == 4) nvgm_rectangle(g, o, mthd);
    if (c == 0x54 && mthd >= 0x600 && mthd < 0x640) g->draws++;
    if (c == 0x55 && mthd >= 0x540 && mthd < 0x600) g->draws++;
    if ((c == 0x56 || c == 0x96 || c == 0x99) && (mthd == 0x0dfc || mthd == 0x13fc) && data) g->draws++;
    if ((c == 0x97 || c == 0x597) && mthd == 0x17fc && data) g->draws++;
    if (g->raster_enabled) nvgm_raster_method(g, o, mthd, data);
#ifdef NVGM_DDX
    nvgm_ddx_celsius_method(g,o,mthd,data);
#endif
}

/* One method from the puller. Returns 0 when consumed, 1 when the channel
 * must stall (an interrupt or a semaphore wait), the method kept pending. */
static int nvgm_method(struct nvgm *g, int chid, uint32_t addr, uint32_t data)
{
    struct nvgm_chan *c = &g->chan[chid];
    int subc = (addr >> 13) & 7;
    uint32_t mthd = addr & 0x1ffc;
    g->methods++;
    if (mthd == 0) {
        uint32_t inst, engine;
        if (!nvgm_ramht(g, chid, data, &inst, &engine)) { g->pusher_errors++; return 0; }
        c->subc_inst[subc] = inst;
        c->subc_engine[subc] = engine;
        g->binds++;
        if (engine == NV_RAMHT_CONTEXT_ENGINE_SOFTWARE) goto software;
        return 0;
    }
    if (mthd < 0x100) {
        if (g->chipset >= 0x10 && mthd == 0x50) { c->ref_cnt = data; g->ref_updates++; return 0; }
        if (g->chipset >= 0x17 && mthd == NVGM_SEMAPHORE_DMA) {
            uint32_t inst, engine;
            if (nvgm_ramht(g, chid, data, &inst, &engine)) c->sema_inst = inst;
            return 0;
        }
        if (g->chipset >= 0x17 && mthd == NVGM_SEMAPHORE_OFFSET) { c->sema_offset = data; return 0; }
        if (g->chipset >= 0x17 && (mthd == NVGM_SEMAPHORE_ACQUIRE || mthd == NVGM_SEMAPHORE_RELEASE)) {
            uint8_t *s = nvgm_dma(g, c->sema_inst, c->sema_offset, 4);
            uint32_t v;
            if (!s) return 0;
            g->semaphores++;
            if (mthd == NVGM_SEMAPHORE_RELEASE) { memcpy(s, &data, 4); return 0; }
            memcpy(&v, s, 4);
            return v == data ? 0 : 1;
        }
        return 0;
    }
    if (c->subc_engine[subc] == NV_RAMHT_CONTEXT_ENGINE_SOFTWARE) {
software:
        /* envytools puller: a software engine raises CACHE_ERROR; the
         * handler reads METHOD/DATA at CACHE1_GET and advances GET. */
        g->cache_method = addr;
        g->cache_data = data;
        g->regs[NV03_PFIFO_CACHE1_GET / 4] &= ~0x7ffu;
        g->pfifo_intr |= NV_PFIFO_INTR_CACHE_ERROR;
        g->regs[NV04_PFIFO_CACHE1_PULL0 / 4] &= ~1u;
        g->cache_errors++;
        return 2;
    }
    /* Object arguments are translated to instances by the puller. */
    if (mthd >= 0x180 && mthd < 0x200) {
        uint32_t inst, engine;
        data = nvgm_ramht(g, chid, data, &inst, &engine) ? inst : 0;
    }
    if (g->pgraph_stalled) return 1;
    if (nvgm_old_ctx_switch(g) && nvgm_pgraph_chid(g) != (uint32_t)chid) {
        g->ctx_switches++;
        nvgm_trap(g, chid, subc, mthd, data, NV_PGRAPH_INTR_CONTEXT_SWITCH, 0);
        return 1;
    }
    struct nvgm_object *o = nvgm_object(g, c->subc_inst[subc]);
    if (nvgm_trapped(g, o->grclass, mthd)) {
        /* NV04 software emulates GDI context/operation methods. Retain
         * their represented surface/effect state while the original
         * handler still validates/programs the trapped method. */
        if (o->grclass == 0x4a && (mthd == 0x2fc || (mthd >= 0x180 && mthd < 0x1a0))) {
            o->graph[mthd / 4] = data;
            if (mthd >= 0x180 && mthd < 0x1a0) o->dma[(mthd - 0x180) / 4] = data;
        }
        /* Original NV04 software scissor methods raise an interrupt before
         * drawing resumes. Retain their decoded arguments for rasterization. */
        if (o->grclass == 0x53 && (mthd == 0x2f8 || mthd == 0x2fc))
            o->graph[mthd / 4] = data; /* original software scissor methods */
        g->sw_traps++;
        nvgm_trap(g, chid, subc, mthd, data, g->chipset < 0x10 ? NV_PGRAPH_INTR_NOTIFY : NV_PGRAPH_INTR_ERROR,
                  g->chipset < 0x10 ? (o->grclass & 0xff) : o->grclass);
        c->has_pending = 0;
        return 3; /* consumed by software */
    }
    nvgm_graph_method(g, o, mthd, data);
    return 0;
}

static uint32_t nvgm_fetch(struct nvgm *g, struct nvgm_chan *c, uint32_t at, int *ok)
{
    uint32_t v = 0;
    uint8_t *p = nvgm_dma(g, c->inst, at, 4);
    *ok = p != NULL;
    if (p) memcpy(&v, p, 4);
    return v;
}

/* Runs one channel until GET == PUT or a stall. Method data words are
 * handed to the puller one at a time (nvgm_method); a stalled method stays
 * pending and is retried when the stall clears. */
static int nvgm_run(struct nvgm *g, int chid)
{
    struct nvgm_chan *c = &g->chan[chid];
    while (1) {
        if (c->has_pending) {
            int r = nvgm_method(g, chid, c->pending_method, c->pending_data);
            if (r == 1) return 1;          /* kept: context switch or semaphore wait */
            c->has_pending = 0;
            if (r >= 2) return 1;          /* consumed by software: wait for the handler */
        }
        if (c->get == c->put) return 0;
        int ok;
        uint32_t w = nvgm_fetch(g, c, c->get, &ok);
        if (!ok) { g->pusher_errors++; c->get = c->put; c->run_count = 0; return 0; }
        if (c->run_count) {
            c->get += 4;
            c->pending_method = c->run_addr;
            c->pending_data = w;
            c->has_pending = 1;
            c->run_count--;
            if (!c->run_ni) c->run_addr = (c->run_addr & 0xe000) | ((c->run_addr + 4) & 0x1ffc);
            continue;
        }
        if ((w & 0xe0000003u) == 0x20000000u) { c->get = w & 0x1fffffffu; continue; }       /* old jump */
        if (g->chipset >= 0x1a && (w & 3u) == 1u) { c->get = w & ~3u; continue; }            /* new jump */
        if (g->chipset >= 0x1a && (w & 3u) == 2u) {                                           /* call */
            if (c->subr_active) { g->pusher_errors++; c->get = c->put; return 0; }
            c->subr = c->get + 4; c->subr_active = 1; c->get = w & ~3u; continue;
        }
        if (g->chipset >= 0x1a && w == 0x00020000u) {                                         /* return */
            if (!c->subr_active) { g->pusher_errors++; c->get = c->put; return 0; }
            c->get = c->subr; c->subr_active = 0; continue;
        }
        /* increasing (NV4+) or non-increasing (NV10+) method header */
        if ((w & 0xa0030003u) != 0 || ((w & 0x40000000u) && g->chipset < 0x10)) {
            g->pusher_errors++; c->get = c->put; return 0;
        }
        c->get += 4;
        c->run_addr = w & 0xfffc;
        c->run_count = (w >> 18) & 0x7ff;
        c->run_ni = (w >> 30) & 1;
    }
}

/* PFIFO: runs DMA channels in order while the caches may reassign, pull,
 * and no interrupt stalls them; PGRAPH runs inline. */
static void nvgm_pump(struct nvgm *g)
{
    if (g->hung || g->bus_fault || g->in_pump) return;
    g->in_pump = 1;
    g->kicks++;
    for (int pass = 0; pass < 4 * NVGM_CHANNELS; pass++) {
        int progressed = 0;
        for (int chid = 0; chid < NVGM_CHANNELS; chid++) {
            struct nvgm_chan *c = &g->chan[chid];
            if (!(g->regs[NV04_PFIFO_MODE / 4] & (1u << chid)) || !c->loaded) continue;
            if (c->get == c->put && !c->has_pending) continue;
            if (g->pfifo_intr || !(g->regs[NV04_PFIFO_CACHE1_PULL0 / 4] & 1)) goto out;
            if (chid != g->cur && !(g->regs[NV03_PFIFO_CACHES / 4] & 1)) continue;
            if (chid != g->cur) nvgm_save_ramfc(g, g->cur);
            g->cur = chid;
            g->regs[NV03_PFIFO_CACHE1_PUSH1 / 4] = NV03_PFIFO_CACHE1_PUSH1_DMA | (uint32_t)chid;
            uint32_t get = c->get;
            int had = c->has_pending;
            nvgm_run(g, chid);
            if (c->get != get || (had && !c->has_pending)) progressed = 1;
            if (g->pfifo_intr || g->pgraph_intr) goto out;
        }
        if (!progressed) break;
    }
out:
    g->in_pump = 0;
}

static void nvgm_vblank(struct nvgm *g)
{
    if (!g->vblank_ns) return;
    for (unsigned h = 0; h < 2; h++) {
        if (!g->vblank_due[h]) g->vblank_due[h] = g->now_ns + g->vblank_ns;
        if (g->now_ns < g->vblank_due[h]) continue;
        g->crtc_intr[h] |= 1u;   /* a level latch: missed blanks raise it once */
        g->vblanks[h]++;
        g->vblank_due[h] += ((g->now_ns - g->vblank_due[h]) / g->vblank_ns + 1u) * g->vblank_ns;
    }
}

static uint32_t nvgm_pmc_intr(struct nvgm *g)
{
    uint32_t v = 0;
    nvgm_vblank(g);
    if (g->crtc_intr[0] & g->regs[0x600140 / 4]) v |= 1u << 24;
    if (g->crtc_intr[1] & g->regs[0x602140 / 4]) v |= 1u << 25;
    if (g->pfifo_intr & g->regs[NV03_PFIFO_INTR_EN_0 / 4]) v |= NV_PMC_INTR_0_PFIFO_PENDING;
    if (g->pgraph_intr & g->regs[NV03_PGRAPH_INTR_EN / 4]) v |= NV_PMC_INTR_0_PGRAPH_PENDING;
    return v;
}

static uint32_t nvgm_read(struct nvgm *g, uint32_t off)
{
    if (g->bus_fault) return UINT32_MAX;
    off &= ~3u;
    if (off >= 0x800000 && off < 0x800000 + NVGM_CHANNELS * 0x10000) {
        struct nvgm_chan *c = &g->chan[(off - 0x800000) >> 16];
        switch (off & 0xffff) {
        case 0x40: return c->put;
        case 0x44: return c->get;
        case 0x48: return c->ref_cnt;
        default: return 0;
        }
    }
    if (off >= 0x700000 && off < 0x800000) return nvgm_ri32(g, off - 0x700000);
    if (off >= 0x700000) return 0;
    struct nvgm_chan *c = &g->chan[g->cur];
    switch (off) {
    case NV03_PMC_INTR_0: return nvgm_pmc_intr(g);
    case 0x600100: case 0x602100: nvgm_vblank(g); return g->crtc_intr[off == 0x602100];
    case NV04_PTIMER_TIME_0: g->now_ns += 64; return (uint32_t)g->now_ns & ~0x1fu;
    case NV04_PTIMER_TIME_1: return (uint32_t)(g->now_ns >> 32);
    case NV03_PFIFO_INTR_0: return g->pfifo_intr;
    case NV04_PFIFO_CACHE1_DMA_PUT: return c->put;
    case NV04_PFIFO_CACHE1_DMA_GET: return c->get;
    case NV04_PFIFO_CACHE1_DMA_INSTANCE: return c->inst;
    case NV04_PFIFO_CACHE1_DMA_STATE: return 0;
    case NV04_PFIFO_CACHE1_ENGINE: {
        uint32_t v = 0;
        for (int i = 0; i < 8; i++) v |= (c->subc_engine[i] & 0xf) << (i * 4);
        return v;
    }
    case NV10_PFIFO_CACHE1_REF_CNT: return g->chipset >= 0x10 ? c->ref_cnt : 0;
    case NV03_PGRAPH_INTR: return g->pgraph_intr;
    case NV03_PGRAPH_NSOURCE: return g->nsource;
    case NV04_PGRAPH_TRAPPED_ADDR: return g->trapped_addr;
    case NV04_PGRAPH_TRAPPED_DATA: return g->trapped_data;
    case NV04_PGRAPH_STATUS: return 0;
    default: break;
    }
    if (off >= NV04_PFIFO_CACHE1_METHOD(0) && off < NV04_PFIFO_CACHE1_METHOD(0) + 0x400)
        return (off & 4) ? g->cache_data : g->cache_method;
    return g->regs[off / 4];
}

static void nvgm_write(struct nvgm *g, uint32_t off, uint32_t v)
{
    off &= ~3u;
    if (off >= 0x800000 && off < 0x800000 + NVGM_CHANNELS * 0x10000) {
        int chid = (int)((off - 0x800000) >> 16);
        if ((off & 0xffff) == 0x40) { g->chan[chid].put = v; nvgm_pump(g); }
        return;
    }
    if (off >= 0x700000 && off < 0x800000) {
        if (off - 0x700000 <= NVGM_RAMIN_BYTES - 4) memcpy(g->ramin + (off - 0x700000), &v, 4);
        return;
    }
    if (off >= 0x700000) return;
    struct nvgm_chan *c = &g->chan[g->cur];
    switch (off) {
    case NV03_PMC_ENABLE:
        if ((g->regs[off / 4] & NV_PMC_ENABLE_PFIFO) && !(v & NV_PMC_ENABLE_PFIFO)) {
            /* PMC_ENABLE holds the engine in reset: no channel/mode cache
             * survives. Original nv04/nv10 FIFO init reloads restored RAMFC. */
            for (unsigned i = 0; i < NVGM_CHANNELS; i++) {
                /* The PGRAPH context is the model's per-object/subchannel
                 * state, restored separately by the original graph engine.
                 * Reset the PFIFO pusher/cache state represented here. */
                struct nvgm_chan *ch = &g->chan[i];
                ch->put = ch->get = ch->inst = ch->ref_cnt = ch->subr = 0;
                ch->run_addr = ch->run_count = ch->run_ni = 0;
                ch->subr_active = ch->loaded = ch->stalled = ch->has_pending = 0;
                memset(ch->subc_engine, 0, sizeof(ch->subc_engine));
            }
            g->regs[NV04_PFIFO_MODE / 4] = 0;
            g->pfifo_intr = 0;
        }
        g->regs[off / 4] = v;
        return;
    case NV03_PMC_INTR_0: return;
    case 0x600100: case 0x602100: g->crtc_intr[off == 0x602100] &= ~v; return;
    case NV03_PFIFO_INTR_0: g->pfifo_intr &= ~v; nvgm_pump(g); return;
    case NV03_PGRAPH_INTR:
        g->pgraph_intr &= ~v;
        if (!g->pgraph_intr) g->nsource = 0;
        return;
    case NV04_PGRAPH_FIFO:
        g->regs[off / 4] = v;
        if ((v & 1) && !g->pgraph_intr) { g->pgraph_stalled = 0; nvgm_pump(g); }
        return;
    case NV04_PFIFO_MODE: {
        uint32_t old = g->regs[off / 4];
        g->regs[off / 4] = v;
        for (int i = 0; i < NVGM_CHANNELS; i++)
            if ((v & ~old) & (1u << i)) nvgm_load_ramfc(g, i);
            else if ((old & ~v) & (1u << i)) memset(&g->chan[i], 0, sizeof(g->chan[i]));
        return;
    }
    case NV03_PFIFO_CACHE1_PUSH1: g->cur = (int)(v & 0x1f); g->regs[off / 4] = v; return;
    case NV04_PFIFO_CACHE1_DMA_PUT: c->put = v; return;
    case NV04_PFIFO_CACHE1_DMA_GET: c->get = v; return;
    case NV04_PFIFO_CACHE1_DMA_INSTANCE: c->inst = v & 0xffff; c->loaded = 1; return;
    case NV10_PFIFO_CACHE1_REF_CNT: if (g->chipset >= 0x10) c->ref_cnt = v; return;
    case NV04_PFIFO_CACHE1_ENGINE:
        for (int i = 0; i < 8; i++) c->subc_engine[i] = (v >> (i * 4)) & 0xf;
        return;
    case NV03_PFIFO_CACHE1_GET: g->regs[off / 4] = v; return;
    case NV04_PFIFO_CACHE1_PULL0:
        g->regs[off / 4] = v;
        if (v & 1) nvgm_pump(g);
        return;
    case NV03_PFIFO_CACHES:
        g->regs[off / 4] = v;
        if (v & 1) nvgm_pump(g);
        return;
    default:
        g->regs[off / 4] = v;
        return;
    }
}

static uint8_t nvgm_read8(struct nvgm *g, uint32_t off)
{
    for (unsigned head = 0; head < 2; head++)
        if (off == 0x6013d5u + head * 0x2000u) return g->crtc[head][g->crtc_index[head]];
    return (uint8_t)(nvgm_read(g, off & ~3u) >> ((off & 3) * 8));
}

static void nvgm_write8(struct nvgm *g, uint32_t off, uint8_t v)
{
    for (unsigned head = 0; head < 2; head++) {
        if (off == 0x6013d4u + head * 0x2000u) { g->crtc_index[head] = v; return; }
        if (off == 0x6013d5u + head * 0x2000u) { g->crtc[head][g->crtc_index[head]] = v; return; }
    }
    uint32_t w = nvgm_read(g, off & ~3u);
    w = (w & ~(0xffu << ((off & 3) * 8))) | ((uint32_t)v << ((off & 3) * 8));
    nvgm_write(g, off & ~3u, w);
}
#endif
