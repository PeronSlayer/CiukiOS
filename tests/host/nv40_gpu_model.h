/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: a host model of the NV40 (GeForce 6800, chipset 0x40)
 * and NV34 (GeForce FX 5200, chipset 0x34) registers and PFIFO DMA pusher
 * that the unmodified Linux v6.1.100 nvkm units of
 * src/kernel/drivers/video/nv2d/nouveau61 drive in
 * tests/host/nv30_port_test.c. The chipset selects the family layouts:
 * NV40 FIFO (128-byte RAMFC, RAMIN behind BAR2, USER at 0xc00000) or the
 * NV17-class FIFO of NV30-NV36 (64-byte RAMFC, RAMIN in the BAR0 PRAMIN
 * window at 0x700000, USER at 0x800000, PGRAPH context table).
 *
 * The model answers what the nvkm units read (sources cited per register,
 * paths under third_party/linux-nouveau-6.1.100/drivers/gpu/drm/nouveau/
 * nvkm) and executes what they program, independently of nvkm's own data
 * structures: RAMHT/RAMFC/ctxdma words are decoded from RAMIN as the
 * hardware fetches them. It is a test model of the documented interface,
 * not a hardware qualification (docs/design/f7-family-nvidia-nv30.md,
 * "Evidence"). Simplifications: RAMIN is its own array behind BAR2 (the
 * real aperture maps the VRAM tail that ram_user excludes, instmem/nv40.c);
 * PGRAPH executes no method (it logs them); interrupts are only those the
 * tests raise. */
#ifndef NV40_GPU_MODEL_H
#define NV40_GPU_MODEL_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "nv30_gr3d_model.h"   /* round 3: the 3D engine behind PGRAPH */

#define NV40GM_BAR0_BYTES (16u << 20)
#define NV40GM_BAR2_BYTES (16u << 20)
#define NV40GM_CHANNELS 32
#define NV40GM_LOG 65536

struct nv40gm_method { uint32_t chid, subc, grclass, mthd, data; };

struct nv40gm {
    uint32_t boot0, vram_bytes;
    uint32_t *regs;            /* BAR0 register file, written values */
    uint8_t *vram;             /* BAR1 */
    uint8_t *ramin;            /* BAR2 */
    uint64_t now_ns;
    uint32_t ucode_words;      /* PGRAPH ctxprog upload (gr/ctxnv40.c) */
    uint32_t subc_class[NV40GM_CHANNELS][8], subc_inst[NV40GM_CHANNELS][8];
    uint32_t call_return[NV40GM_CHANNELS];
    int call_active[NV40GM_CHANNELS];
    struct nv40gm_method log[NV40GM_LOG];
    uint32_t nlog, jumps, calls, binds, fifo_methods, errors;
    uint32_t reads, writes;
    int lost;                  /* device gone: every read returns ~0 */
    int nv3x;                  /* chipset 0x30-0x3f: NV17-class FIFO, NV04 instance memory */
    int current;               /* channel loaded in CACHE1, -1 none */
    char error[160];
    /* Round 2: the VGA register files nvkm reaches through engine/disp/vga.c
     * (CR at 0x6013d4/5 + head * 0x2000; SR and GR at 0x0c03c4/5 and
     * 0x0c03ce/f + head * 0x2000), byte-addressed like the hardware's
     * index/data pairs, and the PROM window (0x300000, bios/shadowrom.c)
     * that shows the board's VBIOS image (NULL: no ROM answers). */
    uint8_t vga[2][3][256], vga_index[2][3];
    const uint8_t *prom;
    uint32_t prom_bytes, prom_reads;
    /* Round 3: when set, the 3D-class methods PGRAPH receives on channel
     * gr3d_chid also drive this 3D engine model, which reaches memory through
     * the context DMA objects nvkm wrote (nv40gm_gr3d_dma). */
    struct gr3d *gr3d;
    int gr3d_chid;
};

static inline uint32_t nv40gm_ri32(struct nv40gm *g, uint32_t at)
{
    uint32_t v;
    if (at > NV40GM_BAR2_BYTES - 4) { g->errors++; return 0; }
    memcpy(&v, g->ramin + at, 4);
    return v;
}

static inline void nv40gm_wi32(struct nv40gm *g, uint32_t at, uint32_t v)
{
    if (at > NV40GM_BAR2_BYTES - 4) { g->errors++; return; }
    memcpy(g->ramin + at, &v, 4);
}

static void nv40gm_fail(struct nv40gm *g, const char *what, uint32_t a, uint32_t b)
{
    g->errors++;
    if (!g->error[0]) {
        char *p = g->error;
        size_t n = strlen(what);
        if (n > 100) n = 100;
        memcpy(p, what, n);
        p[n] = 0;
        (void)a; (void)b;
    }
}

/* The VGA index/data register at BAR0 offset off: file 0 CR, 1 SR, 2 GR;
 * *data is 1 for the data port. -1 when off is not one of them. */
static int nv40gm_vga_port(uint32_t off, int *head, int *data)
{
    static const uint32_t base[3] = {0x6013d4, 0x0c03c4, 0x0c03ce};
    for (int f = 0; f < 3; f++)
        for (int h = 0; h < 2; h++) {
            uint32_t at = base[f] + (uint32_t)h * 0x2000;
            if (off == at || off == at + 1) {
                *head = h;
                *data = off == at + 1;
                return f;
            }
        }
    return -1;
}

/* Byte accesses: 1 when the model handled them (VGA index/data ports). */
static int nv40gm_read8(struct nv40gm *g, uint32_t off, uint8_t *v)
{
    int head, data, f = nv40gm_vga_port(off, &head, &data);
    if (f < 0 || g->lost)
        return 0;
    g->reads++;
    *v = data ? g->vga[head][f][g->vga_index[head][f]] : g->vga_index[head][f];
    return 1;
}

static int nv40gm_write8(struct nv40gm *g, uint32_t off, uint8_t v)
{
    int head, data, f = nv40gm_vga_port(off, &head, &data);
    if (f < 0 || g->lost)
        return 0;
    g->writes++;
    if (data)
        g->vga[head][f][g->vga_index[head][f]] = v;
    else
        g->vga_index[head][f] = v;
    return 1;
}

static int nv40gm_init(struct nv40gm *g, uint32_t boot0, uint32_t vram_bytes)
{
    memset(g, 0, sizeof(*g));
    g->boot0 = boot0;
    g->vram_bytes = vram_bytes;
    g->regs = calloc(NV40GM_BAR0_BYTES / 4, 4);
    g->vram = calloc(vram_bytes, 1);
    g->ramin = calloc(NV40GM_BAR2_BYTES, 1);
    g->current = -1;
    g->nv3x = ((boot0 >> 20) & 0x1ff) < 0x40;
    if (!g->regs || !g->vram || !g->ramin)
        return -1;
    /* engine/fifo/regsnv04.h: CACHE1_PUSH1 holds the null channel at reset */
    g->regs[0x3204 / 4] = NV40GM_CHANNELS - 1;
    return 0;
}

static void nv40gm_free(struct nv40gm *g)
{
    free(g->regs); free(g->vram); free(g->ramin);
    g->regs = NULL; g->vram = NULL; g->ramin = NULL;
}

/* ---- RAMFC: the hardware context layouts nvkm encodes in
 * engine/fifo/nv40.c:28-50 and engine/fifo/nv17.c:31-46, in the field
 * order of struct nv04_fifo_ramfc (engine/fifo/nv04.h:7-13): {bits, RAMFC
 * shift, RAMFC offset, register shift, register}. The model restores them
 * on a channel switch and saves them when it leaves a channel, as PFIFO
 * does. */
struct nv40gm_field { uint32_t bits, ctxs, ctxp, regs, regp; };
static const struct nv40gm_field nv40gm_ramfc_nv40[] = {
    {32, 0, 0x00, 0, 0x3240}, {32, 0, 0x04, 0, 0x3244}, {32, 0, 0x08, 0, 0x3248}, {32, 0, 0x0c, 0, 0x322c},
    {32, 0, 0x10, 0, 0x32a0}, {32, 0, 0x14, 0, 0x3228}, {28, 0, 0x18, 0, 0x3224}, {2, 28, 0x18, 28, 0x2058},
    {32, 0, 0x1c, 0, 0x3280}, {32, 0, 0x20, 0, 0x3254}, {32, 0, 0x24, 0, 0x3268}, {32, 0, 0x28, 0, 0x3264},
    {32, 0, 0x2c, 0, 0x3260}, {32, 0, 0x30, 0, 0x326c}, {32, 0, 0x34, 0, 0x324c}, {32, 0, 0x38, 0, 0x32e0},
    {17, 0, 0x3c, 0, 0x2044}, {32, 0, 0x40, 0, 0x32e4}, {32, 0, 0x44, 0, 0x32e8}, {32, 0, 0x4c, 0, 0x2088},
    {32, 0, 0x50, 0, 0x3300}, {32, 0, 0x54, 0, 0x330c}, {0, 0, 0, 0, 0},
};
static const struct nv40gm_field nv40gm_ramfc_nv17[] = {
    {32, 0, 0x00, 0, 0x3240}, {32, 0, 0x04, 0, 0x3244}, {32, 0, 0x08, 0, 0x3248}, {16, 0, 0x0c, 0, 0x322c},
    {16, 16, 0x0c, 0, 0x32a0}, {32, 0, 0x10, 0, 0x3228}, {32, 0, 0x14, 0, 0x3224}, {32, 0, 0x18, 0, 0x3280},
    {32, 0, 0x1c, 0, 0x3254}, {32, 0, 0x20, 0, 0x3268}, {32, 0, 0x24, 0, 0x3264}, {32, 0, 0x28, 0, 0x3260},
    {32, 0, 0x2c, 0, 0x326c}, {32, 0, 0x30, 0, 0x324c}, {0, 0, 0, 0, 0},
};

static uint32_t nv40gm_mask(uint32_t bits, uint32_t shift)
{
    return (uint32_t)(((1ULL << bits) - 1) << shift);
}

/* NV40 (chipset 0x40): NV03_PFIFO_RAMFC is fixed, 0x002220 = 0x00030002
 * (engine/fifo/nv40.c:107-108): RAMFC at RAMIN 0x20000, 128 bytes per
 * channel. NV17-class: NV03_PFIFO_RAMFC = address >> 8, bit 16 selects
 * 64-byte entries (engine/fifo/nv17.c:67-68). */
static uint32_t nv40gm_ramfc_base(struct nv40gm *g, int chid)
{
    if (g->nv3x) {
        uint32_t reg = g->regs[0x2214 / 4];
        return ((reg & 0xffff) << 8) + (uint32_t)chid * ((reg & 0x10000) ? 64 : 32);
    }
    return ((g->regs[0x2220 / 4] & 0xffff) << 16) + (uint32_t)chid * 128;
}

static void nv40gm_switch(struct nv40gm *g, int chid)
{
    const struct nv40gm_field *f, *table = g->nv3x ? nv40gm_ramfc_nv17 : nv40gm_ramfc_nv40;
    if (g->current == chid)
        return;
    if (g->current >= 0 && g->current < NV40GM_CHANNELS - 1) {
        uint32_t base = nv40gm_ramfc_base(g, g->current);
        for (f = table; f->bits; f++) {
            uint32_t rv = (g->regs[f->regp / 4] & nv40gm_mask(f->bits, f->regs)) >> f->regs;
            uint32_t cv = nv40gm_ri32(g, base + f->ctxp) & ~nv40gm_mask(f->bits, f->ctxs);
            nv40gm_wi32(g, base + f->ctxp, cv | rv << f->ctxs);
        }
    }
    {
        uint32_t base = nv40gm_ramfc_base(g, chid);
        for (f = table; f->bits; f++) {
            uint32_t cv = (nv40gm_ri32(g, base + f->ctxp) & nv40gm_mask(f->bits, f->ctxs)) >> f->ctxs;
            uint32_t rv = g->regs[f->regp / 4] & ~nv40gm_mask(f->bits, f->regs);
            g->regs[f->regp / 4] = rv | cv << f->regs;
        }
    }
    g->regs[0x3204 / 4] = (uint32_t)chid | 0x100;   /* CACHE1_PUSH1: chid, DMA mode */
    g->current = chid;
}

/* The graphics context PGRAPH would load for chid: NV40 keeps it in RAMFC
 * +0x38 (engine/fifo/dmanv40.c:96-119); NV20-NV3x in the channel context
 * table NV20_PGRAPH_CHANNEL_CTX_TABLE points at (engine/gr/nv20.c:15-26,
 * 236-237). Returns the context's RAMIN address, 0 when absent. */
static uint32_t nv40gm_grctx(struct nv40gm *g, int chid)
{
    if (g->nv3x) {
        uint32_t table = g->regs[0x400780 / 4] << 4;
        return table ? nv40gm_ri32(g, table + (uint32_t)chid * 4) << 4 : 0;
    }
    return nv40gm_ri32(g, nv40gm_ramfc_base(g, chid) + 0x38) << 4;
}

/* ---- ctxdma words (engine/dma/usernv04.c nv04_dmaobj_bind) --------------- */
static uint8_t *nv40gm_dma(struct nv40gm *g, uint32_t inst, uint32_t offset, uint32_t bytes)
{
    uint32_t w0 = nv40gm_ri32(g, inst), limit = nv40gm_ri32(g, inst + 4), w2 = nv40gm_ri32(g, inst + 8);
    uint32_t adjust = w0 >> 20, target = (w0 >> 16) & 3;
    uint64_t at = (uint64_t)(w2 & 0xfffff000u) + adjust + offset;
    if ((uint64_t)offset + bytes - 1 > limit) {
        nv40gm_fail(g, "DMA_PUSHER: fetch past the ctxdma limit", offset, limit);
        return NULL;
    }
    if (target != 0) {            /* only VRAM targets in round 1 (0x3000 = VRAM, usernv04.c:106-108) */
        nv40gm_fail(g, "DMA_PUSHER: non-VRAM push buffer target", target, 0);
        return NULL;
    }
    if (at + bytes > g->vram_bytes) {
        nv40gm_fail(g, "DMA_PUSHER: fetch past VRAM", (uint32_t)at, 0);
        return NULL;
    }
    return g->vram + at;
}

/* RAMHT (core/ramht.c nvkm_ramht_hash; NV03_PFIFO_RAMHT as engine/fifo/
 * nv40.c:96-98 programs it). Entry: handle, context (chid << 23 | engine
 * << 20 | instance >> 4, engine/fifo/dmanv40.c:157-173). */
static int nv40gm_ramht(struct nv40gm *g, int chid, uint32_t handle, uint32_t *inst, uint32_t *engine)
{
    uint32_t reg = g->regs[0x2210 / 4];
    uint32_t base = (reg & 0xffff) << 8, bits = ((reg >> 16) & 0xff) + 9, entries = 1u << bits;
    uint32_t hash = 0, h = handle, co, i;
    while (h) {
        hash ^= h & (entries - 1);
        h >>= bits;
    }
    hash ^= (uint32_t)chid << (bits - 4);
    co = hash;
    /* NV03_PFIFO_RAMHT bits 24-25: search length 16 << n entries from the
     * hash ("search 128" for 3, engine/fifo/nv40.c:74); an object placed
     * elsewhere is not found, as on the hardware. */
    for (i = 0; i < (16u << ((reg >> 24) & 3)) && i < entries; i++, co = (co + 1) & (entries - 1)) {
        uint32_t eh = nv40gm_ri32(g, base + co * 8), ctx = nv40gm_ri32(g, base + co * 8 + 4);
        if (eh != handle || !ctx)
            continue;
        if (g->nv3x) {
            /* engine/fifo/dmanv04.c:52-60: valid bit, chid << 24, engine << 16 */
            if ((ctx & 0x80000000u) && (int)((ctx >> 24) & 0x1f) == chid) {
                *inst = (ctx & 0xffff) << 4;
                *engine = (ctx >> 16) & 0x3;
                return 0;
            }
        } else if ((int)((ctx >> 23) & 0x1f) == chid) {
            *inst = (ctx & 0xfffff) << 4;
            *engine = (ctx >> 20) & 0x7;
            return 0;
        }
    }
    return -1;
}

/* Round 3: the memory behind a context DMA object as the GPU resolves it:
 * the handle through the channel's RAMHT, then the object nvkm wrote
 * (engine/dma/usernv04.c:59-127: word 0 class | 0x3000 | target << 16 |
 * adjust << 20, word 1 limit, word 2 frame | RW). Only VRAM targets are
 * modelled (the GART page table of the NV04 MMU is not). */
struct nv40gm_gr3d_ctx { struct nv40gm *g; int chid; };
static int nv40gm_ramht(struct nv40gm *g, int chid, uint32_t handle, uint32_t *inst, uint32_t *engine);
static uint8_t *nv40gm_gr3d_dma(void *ctx, uint32_t handle, uint64_t offset, uint64_t bytes)
{
    struct nv40gm_gr3d_ctx *x = ctx;
    struct nv40gm *g = x->g;
    uint32_t inst, engine;
    if (nv40gm_ramht(g, x->chid, handle, &inst, &engine))
        return NULL;
    uint32_t w0 = nv40gm_ri32(g, inst), limit = nv40gm_ri32(g, inst + 4), w2 = nv40gm_ri32(g, inst + 8);
    if ((w0 & 0x3000u) != 0x3000u || ((w0 >> 16) & 3u) != 0)
        return NULL;
    uint64_t base = (uint64_t)(w2 & 0xfffff000u) + (w0 >> 20);
    if (!bytes || offset + bytes - 1 > limit || base + offset + bytes > g->vram_bytes)
        return NULL;
    return g->vram + base + offset;
}

static void nv40gm_method(struct nv40gm *g, int chid, uint32_t subc, uint32_t mthd, uint32_t data)
{
    if (mthd == 0x0000) {
        uint32_t inst, engine;
        if (nv40gm_ramht(g, chid, data, &inst, &engine)) {
            nv40gm_fail(g, "CACHE_ERROR: object handle not in RAMHT", data, (uint32_t)chid);
            g->regs[0x2100 / 4] |= 1;       /* NV_PFIFO_INTR_CACHE_ERROR */
            return;
        }
        if (engine == 1) {
            /* gr/nv40.c nv40_gr_object_bind: word 0 is the class */
            g->subc_class[chid][subc] = nv40gm_ri32(g, inst) & 0xffff;
            g->subc_inst[chid][subc] = inst;
            if (!nv40gm_grctx(g, chid))
                nv40gm_fail(g, "PGRAPH: object bound on a channel without a graphics context", (uint32_t)chid, 0);
        } else {
            g->subc_class[chid][subc] = 0x10000 | engine;   /* software/MPEG: not PGRAPH */
            g->subc_inst[chid][subc] = inst;
        }
        g->binds++;
        return;
    }
    if (mthd < 0x0100) {               /* PFIFO methods */
        g->fifo_methods++;
        if (mthd == 0x0050)            /* NV10+ reference counter (nv10_fence.c) */
            g->regs[0x3248 / 4] = data;
        return;
    }
    if (g->subc_class[chid][subc] == 0) {
        nv40gm_fail(g, "PGRAPH: method on an unbound subchannel", subc, mthd);
        return;
    }
    if (g->nlog < NV40GM_LOG) {
        struct nv40gm_method *m = &g->log[g->nlog++];
        m->chid = (uint32_t)chid; m->subc = subc; m->grclass = g->subc_class[chid][subc]; m->mthd = mthd; m->data = data;
    }
    uint32_t c = g->subc_class[chid][subc];
    if (g->gr3d && chid == g->gr3d_chid && (c == 0x0397 || c == 0x0497 || c == 0x0697 || c == 0x4097 || c == 0x4497)) {
        gr3d_method(g->gr3d, mthd, data);
        if (g->gr3d->error[0])
            nv40gm_fail(g, g->gr3d->error, mthd, data);
    }
}

/* The DMA pusher (NV04 method headers, NI, the old JMP, NV25+ CALL/RET) of
 * the current channel until GET == PUT or an error. */
static void nv40gm_run(struct nv40gm *g)
{
    int chid = g->current, guard = 1 << 22;
    uint32_t inst = g->regs[0x322c / 4] << 4;
    if (chid < 0 || chid >= NV40GM_CHANNELS - 1)
        return;
    while (g->regs[0x3244 / 4] != g->regs[0x3240 / 4] && guard-- > 0) {
        uint32_t get = g->regs[0x3244 / 4], word, count, subc, mthd, ni, i;
        uint8_t *p = nv40gm_dma(g, inst, get, 4);
        if (!p)
            break;
        memcpy(&word, p, 4);
        if ((word & 0xe0000003u) == 0x20000000u) {           /* JMP */
            g->regs[0x3244 / 4] = word & 0x1ffffffcu;
            g->jumps++;
            continue;
        }
        if ((word & 3u) == 2u) {                             /* CALL */
            if (g->call_active[chid]) { nv40gm_fail(g, "DMA_PUSHER: nested CALL", get, 0); break; }
            g->call_return[chid] = get + 4;
            g->call_active[chid] = 1;
            g->regs[0x3244 / 4] = word & ~3u;
            g->calls++;
            continue;
        }
        if (word == 0x00020000u) {                           /* RET */
            if (!g->call_active[chid]) { nv40gm_fail(g, "DMA_PUSHER: RET without CALL", get, 0); break; }
            g->call_active[chid] = 0;
            g->regs[0x3244 / 4] = g->call_return[chid];
            continue;
        }
        if (word & 0x80000003u) { nv40gm_fail(g, "DMA_PUSHER: invalid command", word, get); break; }
        count = (word >> 18) & 0x7ff;
        subc = (word >> 13) & 7;
        mthd = word & 0x1ffc;
        ni = (word & 0x40000000u) != 0;
        p = nv40gm_dma(g, inst, get + 4, count * 4);
        if (count && !p)
            break;
        for (i = 0; i < count; i++) {
            uint32_t data;
            memcpy(&data, p + 4 * i, 4);
            nv40gm_method(g, chid, subc, mthd, data);
            if (!ni)
                mthd += 4;
        }
        g->regs[0x3244 / 4] = get + 4 + count * 4;
    }
}

static int nv40gm_user(struct nv40gm *g, uint32_t off, int *chid, uint32_t *reg)
{
    /* USER areas: engine/fifo/dmanv40.c:236-240 (0xc00000, 0x1000 each),
     * engine/fifo/dmanv17.c:63-69 (0x800000, 0x10000 each) */
    uint32_t base = g->nv3x ? 0x800000u : 0xc00000u, stride = g->nv3x ? 0x10000u : 0x1000u;
    if (off < base || off >= base + NV40GM_CHANNELS * stride)
        return 0;
    *chid = (int)((off - base) / stride);
    *reg = (off - base) % stride;
    return 1;
}

static uint32_t nv40gm_read(struct nv40gm *g, uint32_t off)
{
    int chid; uint32_t reg;
    g->reads++;
    if (g->lost)
        return ~0u;
    if (off >= NV40GM_BAR0_BYTES || (off & 3)) { nv40gm_fail(g, "BAR0 read out of range", off, 0); return 0; }
    if (off >= 0x700000 && off < 0x800000)           /* PRAMIN window (instmem/nv04.c:24-32) */
        return nv40gm_ri32(g, off - 0x700000);
    if (off >= 0x300000 && off < 0x400000) {         /* PROM (bios/shadowrom.c:31-39) */
        uint32_t at = off - 0x300000, v = 0;
        g->prom_reads++;
        if (!g->prom || at + 4 > g->prom_bytes)
            return 0;
        memcpy(&v, g->prom + at, 4);
        return v;
    }
    if (nv40gm_user(g, off, &chid, &reg)) {
        uint32_t base = nv40gm_ramfc_base(g, chid);
        int cur = chid == g->current;
        switch (reg) {
        case 0x40: return cur ? g->regs[0x3240 / 4] : nv40gm_ri32(g, base + 0x00);
        case 0x44: return cur ? g->regs[0x3244 / 4] : nv40gm_ri32(g, base + 0x04);
        case 0x48: return cur ? g->regs[0x3248 / 4] : nv40gm_ri32(g, base + 0x08);
        default: return 0;
        }
    }
    switch (off) {
    case 0x000000: return g->boot0;                 /* PMC_BOOT_0 */
    case 0x000004: return 0;                        /* PMC_BOOT_1: little-endian (device/base.c endianness) */
    case 0x000100: {                                /* PMC_INTR_0 (mc/nv04.c, the NV04 map) */
        uint32_t v = 0;
        if (g->regs[0x2100 / 4] & g->regs[0x2140 / 4]) v |= 1u << 8;
        if (g->regs[0x400100 / 4] & g->regs[0x40013c / 4]) v |= 1u << 12;
        if (g->regs[0x9100 / 4] & g->regs[0x9140 / 4]) v |= 1u << 20;
        return g->regs[0x140 / 4] ? v : 0;
    }
    case 0x001218: return 0x00000100;               /* PBUS: DDR1 (fb/ramnv40.c:205-215) */
    case 0x001540: return 0x00003f0f;               /* 6 vertex units, 4 quad pipes (instmem/nv40.c, gr/nv40.c) */
    case 0x009400:                                  /* PTIMER_TIME_0/1 (timer/nv04.c:44-52) */
        return (uint32_t)g->now_ns & 0xffffffe0u;
    case 0x009410: return (uint32_t)(g->now_ns >> 32);
    case 0x100200: return 0x00000001;               /* PFB_CFG0: two partitions */
    case 0x10020c: return g->vram_bytes & 0xff000000u;   /* VRAM size (fb/ramnv40.c:206) */
    case 0x101000: return 0x00000040;               /* strap: 14.318 MHz crystal (device/base.c) */
    case 0x400700: return 0;                        /* PGRAPH_STATUS: idle */
    case 0x003250: return g->regs[off / 4] & 1u;    /* CACHE1_PULL0: never HASH_BUSY/HASH_FAILED */
    default:
        if (off >= 0x088000 && off < 0x088100)     /* PCI config mirror (pci/nv40.c) */
            return off == 0x088000 ? (0x0040u << 16 | 0x10deu) : g->regs[off / 4];
        if (off >= 0x001800 && off < 0x001900)     /* PCI config mirror (pci/nv04.c) */
            return off == 0x001800 ? (0x0322u << 16 | 0x10deu) : g->regs[off / 4];
        return g->regs[off / 4];
    }
}

static void nv40gm_write(struct nv40gm *g, uint32_t off, uint32_t v)
{
    int chid; uint32_t reg;
    g->writes++;
    if (g->lost)
        return;
    if (off >= NV40GM_BAR0_BYTES || (off & 3)) { nv40gm_fail(g, "BAR0 write out of range", off, v); return; }
    if (off >= 0x700000 && off < 0x800000) {         /* PRAMIN window */
        nv40gm_wi32(g, off - 0x700000, v);
        return;
    }
    if (nv40gm_user(g, off, &chid, &reg)) {
        if (reg != 0x40)
            return;
        if (!(g->regs[0x2504 / 4] & (1u << chid))) {
            nv40gm_fail(g, "USER PUT on a channel not in DMA mode", (uint32_t)chid, v);
            return;
        }
        if (chid != g->current) {
            nv40gm_wi32(g, nv40gm_ramfc_base(g, chid) + 0x00, v);
            if (!(g->regs[0x2500 / 4] & 1) || !(g->regs[0x3200 / 4] & 1) || !(g->regs[0x3250 / 4] & 1))
                return;                             /* caches/pusher/puller off: switch later */
            nv40gm_switch(g, chid);
        }
        g->regs[0x3240 / 4] = v;
        if ((g->regs[0x2500 / 4] & 1) && (g->regs[0x3250 / 4] & 1))
            nv40gm_run(g);
        return;
    }
    switch (off) {
    case 0x002100: g->regs[off / 4] &= ~v; return;  /* PFIFO_INTR_0: write 1 to clear */
    case 0x400100: g->regs[off / 4] &= ~v; return;  /* PGRAPH_INTR */
    case 0x009100: g->regs[off / 4] &= ~v; return;  /* PTIMER_INTR_0 */
    case 0x001100: g->regs[off / 4] &= ~v; return;  /* PBUS_INTR_0 */
    case 0x400324: g->regs[off / 4] = v; return;    /* CTXCTL_UCODE_INDEX */
    case 0x400328:                                  /* CTXCTL_UCODE_DATA, index auto-increments */
        g->ucode_words++;
        g->regs[0x400324 / 4]++;
        return;
    case 0x003204:                                  /* CACHE1_PUSH1: the driver loads a channel or the null one */
        g->regs[off / 4] = v;
        g->current = (int)(v & (NV40GM_CHANNELS - 1));
        if (g->current == NV40GM_CHANNELS - 1)
            g->current = -1;
        return;
    default:
        g->regs[off / 4] = v;
        return;
    }
}
#endif
