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
 * tests raise.
 *
 * Round 4 (the nouveau DRM units on the shared linuxdrm layer): context DMA
 * objects are resolved as the hardware does for every target nvkm writes
 * (VRAM and PCI, linear or through the NV04 MMU's page table, below), so
 * the kernel's push buffer, notifiers and buffer objects may live in
 * system pages (the PCI GART); the host test supplies the bus-to-host
 * translation of its page arena. M2MF (class 0x0039) executes the linear
 * copies of TTM moves (nouveau_bo0039.c) and of clients. */
#ifndef NV40_GPU_MODEL_H
#define NV40_GPU_MODEL_H
#include <stdint.h>
#include <stdio.h>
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
    int stalled;               /* fault injection: PFIFO makes no progress */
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
    /* Round 9 (the display units): a monitor's load on the DAC. The DAC's
     * comparators report it in PRAMDAC_TEST_CONTROL bit 28 (SENSEB) while a
     * test point is inserted on a head (bit 12, TP_INS_EN), the sequence of
     * dispnv04/dac.c nv17_dac_sample_load. The DDC bus of the DCB's I2C
     * entry (CR3F drive, CR3E sense, busnv04.c) is open-drain with its
     * pull-ups and no slave: SCL and SDA sense what is driven, so every
     * address byte is NACKed (no EDID). */
    int dac_load;
    uint32_t dac_samples;
    /* Round 9: the VGA attribute controller per head (PRMCIO 0x6013c0 index
     * and write, 0x6013c1 read, + head * 0x2000; the index/data flip-flop
     * reset by reading input status 1 at 0x6013da, as dispnv04/hw.h
     * NVReadVgaAttr/NVWriteVgaAttr drive it). AR10 bit 0 is the graphics
     * mode nouveau_hw_save_vga_fonts tests (hw.c:322-327). */
    uint8_t ar[2][32], ar_index[2], ar_data[2];
    /* Round 3: when set, the 3D-class methods PGRAPH receives on channel
     * gr3d_chid also drive this 3D engine model, which reaches memory through
     * the context DMA objects nvkm wrote (nv40gm_gr3d_dma). */
    struct gr3d *gr3d;
    int gr3d_chid;
    int ddx_auto3d; /* select the DDX's channel at its first 3D bind */
    /* Round 4: system memory behind PCI bus addresses (linear PCI ctxdmas
     * and the PCI GART page table): a host pointer to `bytes` contiguous
     * bytes at bus address `bus`, NULL outside the test's pages. */
    uint8_t *(*bus)(void *ctx, uint64_t bus, uint32_t bytes);
    void *bus_ctx;
    /* Round 4: M2MF (NV03_MEMORY_TO_MEMORY_FORMAT, nv_m2mf.xml.h) state of
     * the object bound per channel; ctxdma fields hold instance addresses
     * (the handle is resolved through RAMHT when the method arrives). */
    struct nv40gm_m2mf {
        uint32_t notify, in, out, offset_in, offset_out, line_length, line_count, format;
        int32_t pitch_in, pitch_out;
    } m2mf[NV40GM_CHANNELS];
    uint32_t m2mf_copies;
    uint64_t m2mf_bytes;
    uint32_t gart_fetches;     /* pusher words fetched through the PCI GART */
    int gart;                  /* round 5: 41 or 44 for the NV41/NV44 PCI(E) GART, 0 for NV04's (nv40gm_gart) */
    int vram_ramfc;            /* round 5: PFIFO 0x2220 holds RAMFC's VRAM address (NV44-class) */
    uint32_t last_call;        /* the target of the last CALL (DMA-object offset) */
    /* Round 6: how system memory was reached, per MMU (NV47/NV49/NV4A):
     * translations through the NV41/NV44 PCI(E) GART page table, and
     * ctxdma page-table (scatter-gather) resolutions of the NV04 MMU that
     * AGP boards without a PCIE GART use (NV34, NV40, NV45, NV4A). */
    uint32_t gart_walks, sg_fetches;
    /* Round 7: the 3D engine's fence write (nv30-40_3d.xml.h DMA_FENCE
     * 0x01a4, FENCE_OFFSET 0x1d6c, FENCE_VALUE 0x1d70; Mesa's
     * nv30_screen_fence_emit/update, nv30_screen.c:481-501): FENCE_VALUE is
     * written at DMA_FENCE + FENCE_OFFSET when PGRAPH reaches it, on every
     * channel (instance addresses resolved through RAMHT). */
    uint32_t fence_dma[NV40GM_CHANNELS], fence_offset[NV40GM_CHANNELS];
    uint32_t fences, last_fence;
    /* fx-ddxnouveau: independent per-channel graphics context registers. */
    struct nv40gm_ddx_state {
        uint32_t inst, r[0x500 / 4];
        uint32_t flip_read, flip_write, flip_max, flip_head;
        int flip_pending;
    } ddx[NV40GM_CHANNELS][11];
    uint32_t ddx_solids, ddx_copies, ddx_uploads, ddx_scaled, ddx_notifies;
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

/* Round 9: the attribute controller's ports, -1 when off is not one. */
static int nv40gm_ar_port(uint32_t off, int *head)
{
    for (int h = 0; h < 2; h++) {
        uint32_t at = 0x6013c0 + (uint32_t)h * 0x2000;
        if (off == at || off == at + 1 || off == at + 0x1a) {
            *head = h;
            return (int)(off - at);
        }
    }
    return -1;
}

/* Byte accesses: 1 when the model handled them (VGA index/data ports). */
static int nv40gm_read8(struct nv40gm *g, uint32_t off, uint8_t *v)
{
    int head, data, f = nv40gm_vga_port(off, &head, &data), a = nv40gm_ar_port(off, &head);
    if (a >= 0 && !g->lost) {
        g->reads++;
        if (a == 0x1a) { g->ar_data[head] = 0; *v = 0; }               /* input status 1: flip-flop to index */
        else if (a == 0) *v = g->ar_index[head];
        else *v = g->ar[head][g->ar_index[head] & 0x1f];
        return 1;
    }
    if (f < 0 || g->lost)
        return 0;
    g->reads++;
    *v = data ? g->vga[head][f][g->vga_index[head][f]] : g->vga_index[head][f];
    if (data && f == 0 && head == 0 && g->vga_index[0][0] == 0x3e) {
        uint8_t drive = g->vga[0][0][0x3f];
        *v = (uint8_t)(((drive & 0x20) ? 0x04 : 0) | ((drive & 0x10) ? 0x08 : 0));
    }
    return 1;
}

static int nv40gm_write8(struct nv40gm *g, uint32_t off, uint8_t v)
{
    int head, data, f = nv40gm_vga_port(off, &head, &data), a = nv40gm_ar_port(off, &head);
    if (a == 0 && !g->lost) {
        g->writes++;
        if (!g->ar_data[head]) g->ar_index[head] = v;
        else g->ar[head][g->ar_index[head] & 0x1f] = v;
        g->ar_data[head] ^= 1;
        return 1;
    }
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
    /* round 5: the MMU of the chipset's nvkm device entry (engine/device/
     * base.c: nv41_mmu_new for NV41-43/47/49/4B, nv44_mmu_new for NV44/46/
     * 4C/4E/63/67/68; nv04_mmu_new for NV40/45/4A and NV3x) */
    switch ((boot0 >> 20) & 0x1ff) {
    case 0x41: case 0x42: case 0x43: case 0x47: case 0x49: case 0x4b: g->gart = 41; break;
    case 0x44: case 0x46: case 0x4c: case 0x4e: case 0x63: case 0x67: case 0x68: g->gart = 44; break;
    default: g->gart = 0; break;
    }
    switch ((boot0 >> 20) & 0x1ff) {
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x45: case 0x47: case 0x48: case 0x49: case 0x4b: break;
    default: g->vram_ramfc = !g->nv3x; break;
    }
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
static uint32_t nv40gm_pramin(const struct nv40gm *g, uint32_t a);
static uint32_t nv40gm_ramfc_base(struct nv40gm *g, int chid)
{
    if (g->nv3x) {
        uint32_t reg = g->regs[0x2214 / 4];
        return ((reg & 0xffff) << 8) + (uint32_t)chid * ((reg & 0x10000) ? 64 : 32);
    }
    /* round 5: NV44-class chips name RAMFC by its VRAM address
     * (fifo/nv40.c nv40_fifo_init, default case: (ram size - 512 KiB +
     * ramfc) >> 16); NV40/41/42/43/45/47/48/49/4B by its RAMIN offset. */
    if (g->vram_ramfc)
        return nv40gm_pramin(g, (g->regs[0x2220 / 4] & 0xffff) << 16) + (uint32_t)chid * 128;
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

/* ---- context DMA objects (engine/dma/usernv04.c nv04_dmaobj_bind) --------
 * Word 0: class | flags0 | adjust << 20, word 1: limit, word 2: frame |
 * RW. flags0 bit 13 (0x2000) selects a linear object whose frame is word 2;
 * without it, bit 12 (0x1000) marks a page-table object: the PTEs follow
 * from word 2 (byte 8), one per 4 KiB page, bus address | PRESENT | RW
 * (mmu/vmmnv04.c nv04_vmm_pgt_pte, header 0x0002103d "PCI, RW, PT, !LN"
 * written by nv04_vmm_new). Target bits 16-17: 0 VRAM, 2 PCI, 3 PCI
 * without snooping (AGP addresses are bus addresses too). The result is
 * a host pointer to `bytes` contiguous bytes, NULL when the range is not
 * inside the object, not present, or (page-table form) spans pages that
 * are not consecutive bus pages. */
/* Round 5 (GeForce 7 models): the PCI(E) GART of NV41-class and NV44-class
 * MMUs. nvkm turns a VM-target DMA object into a linear PCI-target one over
 * the GART's own addresses on these MMUs (engine/dma/usernv04.c:97-100), and
 * the board translates them through the GART page table:
 *  - NV41 (mmu/nv41.c:35-37, vmmnv41.c:27-35): 0x10008c bit 8 enables it,
 *    0x100800 = PT instance address | 2, one 32-bit PTE per 4 KiB page,
 *    (bus >> 7) | VALID;
 *  - NV44 (mmu/nv44.c:39-52, vmmnv44.c:30-75): 0x10008c bit 9, 0x100800 = the
 *    PT's VRAM address | 0x10 (PRAMIN maps the end of VRAM in 512 KiB blocks
 *    from the top down, nv44.c:39-41), four 27-bit page numbers packed in 16
 *    bytes. A GART address the walk cannot resolve is NULL. */
/* Round 5: PRAMIN maps the end of VRAM in 512 KiB blocks from the top down
 * (mmu/nv44.c:37-41: the VRAM address of PRAMIN offset X is
 * size - ((X >> 19) + 1) * 512 KiB + X % 512 KiB). The RAMIN offset of VRAM
 * address `a`, or ~0 below the RAMIN array. */
static uint32_t nv40gm_pramin(const struct nv40gm *g, uint32_t a)
{
    uint32_t vram = g->vram_bytes & 0xff000000u;   /* PFB 0x10020c */
    if (a >= vram)
        return ~0u;
    uint32_t k = (vram - 1 - a) >> 19, x = (k << 19) + (a - (vram - ((k + 1) << 19)));
    return x < NV40GM_BAR2_BYTES ? x : ~0u;
}

static int nv40gm_gart(struct nv40gm *g, uint64_t at, uint64_t *bus)
{
    uint32_t i = (uint32_t)(at >> 12);
    if (at >> 32)
        return -1;
    if (g->gart == 41) {
        uint32_t pte = nv40gm_ri32(g, (g->regs[0x100800 / 4] & ~0xfu) + i * 4);
        if (!(pte & 1u))
            return -1;
        *bus = ((uint64_t)(pte & ~0x1fu) << 7) + (at & 0xfff);
        g->gart_walks++;
        return 0;
    }
    if (g->gart == 44) {
        uint32_t base = nv40gm_pramin(g, g->regs[0x100800 / 4] & ~0x1fu), t[4];
        if (base == ~0u)
            return -1;
        for (int k = 0; k < 4; k++)
            t[k] = nv40gm_ri32(g, base + (i >> 2) * 16 + 4 * (uint32_t)k);
        uint32_t pn;
        switch (i & 3) {
        case 0: pn = t[0] & 0x07ffffff; break;
        case 1: pn = t[0] >> 27 | (t[1] & 0x003fffff) << 5; break;
        case 2: pn = t[1] >> 22 | (t[2] & 0x0001ffff) << 10; break;
        default: pn = t[2] >> 17 | (t[3] & 0x00000fff) << 15; break;
        }
        *bus = ((uint64_t)pn << 12) + (at & 0xfff);
        g->gart_walks++;
        return 0;
    }
    return -1;
}

static uint8_t *nv40gm_ctxdma(struct nv40gm *g, uint32_t inst, uint64_t offset, uint32_t bytes)
{
    uint32_t w0 = nv40gm_ri32(g, inst), limit = nv40gm_ri32(g, inst + 4), w2 = nv40gm_ri32(g, inst + 8);
    uint32_t adjust = w0 >> 20, target = (w0 >> 16) & 3;
    if (!bytes || offset + bytes - 1 > limit)
        return NULL;
    if (w0 & 0x2000u) {
        uint64_t at = (uint64_t)(w2 & 0xfffff000u) + adjust + offset;
        if (target == 0)
            return at + bytes <= g->vram_bytes ? g->vram + at : NULL;
        if (target == 1)
            return NULL;
        if (g->gart && (g->regs[0x10008c / 4] & (g->gart == 41 ? 0x100u : 0x200u))) {
            uint64_t b0, b;
            if (nv40gm_gart(g, at, &b0))
                return NULL;
            for (uint64_t p = (at >> 12) + 1; p <= (at + bytes - 1) >> 12; p++)
                if (nv40gm_gart(g, p << 12, &b) || b != (b0 & ~0xfffull) + ((p - (at >> 12)) << 12))
                    return NULL;     /* not consecutive bus pages */
            return g->bus ? g->bus(g->bus_ctx, b0, bytes) : NULL;
        }
        return g->bus ? g->bus(g->bus_ctx, at, bytes) : NULL;
    }
    if (!(w0 & 0x1000u) || target < 2 || !g->bus)
        return NULL;
    offset += adjust;
    uint64_t first = offset >> 12, last = (offset + bytes - 1) >> 12;
    if (inst + 8 + last * 4 + 4 > NV40GM_BAR2_BYTES)
        return NULL;
    uint32_t pte0 = nv40gm_ri32(g, inst + 8 + (uint32_t)first * 4);
    if (!(pte0 & 1u))
        return NULL;
    for (uint64_t p = first + 1; p <= last; p++) {
        uint32_t pte = nv40gm_ri32(g, inst + 8 + (uint32_t)p * 4);
        if (!(pte & 1u) || (pte & 0xfffff000u) != (pte0 & 0xfffff000u) + (uint32_t)(p - first) * 4096u)
            return NULL;
    }
    g->sg_fetches++;
    return g->bus(g->bus_ctx, (uint64_t)(pte0 & 0xfffff000u) + (offset & 0xfff), bytes);
}

static uint8_t *nv40gm_dma(struct nv40gm *g, uint32_t inst, uint32_t offset, uint32_t bytes)
{
    uint8_t *p = nv40gm_ctxdma(g, inst, offset, bytes);
    if (!p)
        nv40gm_fail(g, "DMA_PUSHER: fetch outside the push ctxdma", offset, bytes);
    else if (((nv40gm_ri32(g, inst) >> 16) & 3) >= 2)
        g->gart_fetches++;
    return p;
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
 * (nv40gm_ctxdma; round 4: every target, not only VRAM). */
struct nv40gm_gr3d_ctx { struct nv40gm *g; int chid; };
static int nv40gm_ramht(struct nv40gm *g, int chid, uint32_t handle, uint32_t *inst, uint32_t *engine);
static uint8_t *nv40gm_gr3d_dma(void *ctx, uint32_t handle, uint64_t offset, uint64_t bytes)
{
    struct nv40gm_gr3d_ctx *x = ctx;
    struct nv40gm *g = x->g;
    uint32_t inst, engine;
    if (!bytes || bytes > 0xffffffffu || nv40gm_ramht(g, x->chid, handle, &inst, &engine) || engine != 0)
        return NULL;
    return nv40gm_ctxdma(g, inst, offset, (uint32_t)bytes);
}

/* M2MF (nv_m2mf.xml.h:78-153): BUF_NOTIFY starts the copy of line_count
 * lines of line_length bytes, the pitches signed; the FORMAT increments
 * nouveau uses are 1 and 1 (nouveau_bo0039.c, nv30_transfer.c). A notify
 * request (BUF_NOTIFY 1, WRITE_THEN_AWAKEN) writes the 16-byte notifier
 * at the DMA_NOTIFY object's start: time, return value 0, status 0. */
static uint32_t nv40gm_handle_inst(struct nv40gm *g, int chid, uint32_t handle)
{
    uint32_t inst, engine;
    if (!handle)
        return 0;
    if (nv40gm_ramht(g, chid, handle, &inst, &engine) || engine != 0) {
        nv40gm_fail(g, "M2MF: DMA object handle not in RAMHT", handle, (uint32_t)chid);
        return 0;
    }
    return inst;
}

static void nv40gm_m2mf(struct nv40gm *g, int chid, uint32_t mthd, uint32_t data)
{
    struct nv40gm_m2mf *m = &g->m2mf[chid];
    switch (mthd) {
    case 0x0100: return;
    case 0x0104: {
        if (!m->notify) return;
        uint8_t *n = nv40gm_ctxdma(g, m->notify, 0, 16);
        if (!n) { nv40gm_fail(g, "M2MF NOTIFY outside its notifier", m->notify, 0); return; }
        uint32_t w[4] = {(uint32_t)g->now_ns, (uint32_t)(g->now_ns >> 32), 0, 0};
        memcpy(n, w, 16); return;
    }
    case 0x0180: m->notify = nv40gm_handle_inst(g, chid, data); return;
    case 0x0184: m->in = nv40gm_handle_inst(g, chid, data); return;
    case 0x0188: m->out = nv40gm_handle_inst(g, chid, data); return;
    case 0x030c: m->offset_in = data; return;
    case 0x0310: m->offset_out = data; return;
    case 0x0314: m->pitch_in = (int32_t)data; return;
    case 0x0318: m->pitch_out = (int32_t)data; return;
    case 0x031c: m->line_length = data; return;
    case 0x0320: m->line_count = data; return;
    case 0x0324: m->format = data; return;
    case 0x0328: break;
    default: nv40gm_fail(g, "M2MF undefined method", mthd, data); return;
    }
    uint32_t in = m->format & 7, out = (m->format >> 8) & 7;
    if ((m->format & ~0x707u) || (in != 1 && in != 2 && in != 4) ||
        (out != 1 && out != 2 && out != 4) || !m->in || !m->out) {
        nv40gm_fail(g, "M2MF: unmodelled format or unbound buffers", m->format, 0);
        return;
    }
    for (uint32_t l = 0; l < m->line_count; l++) {
        int64_t si = (int64_t)m->offset_in + (int64_t)l * m->pitch_in, so = (int64_t)m->offset_out + (int64_t)l * m->pitch_out;
        uint8_t *src = si < 0 ? NULL : nv40gm_ctxdma(g, m->in, (uint64_t)si, (uint64_t)m->line_length * in);
        uint8_t *dst = so < 0 ? NULL : nv40gm_ctxdma(g, m->out, (uint64_t)so, (uint64_t)m->line_length * out);
        if (m->line_length && (!src || !dst || in != 1 || out != 1)) {
            /* a copy spanning non-consecutive GART pages: byte by byte */
            for (uint32_t b = 0; b < m->line_length; b++) {
                uint8_t *s1 = si < 0 ? NULL : nv40gm_ctxdma(g, m->in, (uint64_t)si + (uint64_t)b * in, 1);
                uint8_t *d1 = so < 0 ? NULL : nv40gm_ctxdma(g, m->out, (uint64_t)so + (uint64_t)b * out, 1);
                if (!s1 || !d1) {
                    nv40gm_fail(g, "M2MF: copy outside its DMA objects", (uint32_t)si, (uint32_t)so);
                    return;
                }
                *d1 = *s1;
            }
            continue;
        }
        if (m->line_length) memmove(dst, src, m->line_length);
    }
    g->m2mf_copies++;
    g->m2mf_bytes += (uint64_t)m->line_length * m->line_count;
    if (data == 1 && m->notify) {
        uint8_t *n = nv40gm_ctxdma(g, m->notify, 0, 16);
        if (n) {
            uint32_t w[4] = {(uint32_t)g->now_ns, (uint32_t)(g->now_ns >> 32), 0, 0};
            memcpy(n, w, 16);
        }
    }
}

#include "nv30_ddx_model.h"

static void nv40gm_method(struct nv40gm *g, int chid, uint32_t subc, uint32_t mthd, uint32_t data)
{
    if (mthd == 0x0000) {
        uint32_t inst, engine;
        if (nv40gm_ramht(g, chid, data, &inst, &engine)) {
            if (!g->error[0])          /* round 5: name the handle and channel */
                snprintf(g->error, sizeof(g->error), "CACHE_ERROR: object handle %08x not in RAMHT (channel %d "
                         "subchannel %u)", data, chid, subc);
            nv40gm_fail(g, "CACHE_ERROR: object handle not in RAMHT", data, (uint32_t)chid);
            g->regs[0x2100 / 4] |= 1;       /* NV_PFIFO_INTR_CACHE_ERROR */
            return;
        }
        if (engine == 1) {
            /* gr/nv40.c nv40_gr_object_bind: word 0 is the class */
            g->subc_class[chid][subc] = nv40gm_ri32(g, inst) & 0xffff;
            g->subc_inst[chid][subc] = inst;
            int dg = nv40gm_ddx_group(g->subc_class[chid][subc]);
            if (dg >= 0)
                g->ddx[chid][dg].inst = inst;
            uint32_t cl = g->subc_class[chid][subc];
            if (g->ddx_auto3d && g->gr3d && g->gr3d_chid < 0 &&
                (cl == 0x397 || cl == 0x497 || cl == 0x697 || cl == 0x4097 || cl == 0x4497)) {
                g->gr3d_chid = chid;
                ((struct nv40gm_gr3d_ctx *)g->gr3d->ctx)->chid = chid;
            }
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
    if (nv40gm_ddx_group(c) >= 0) {
        nv40gm_ddx_method(g, chid, c, mthd, data);
        return;
    }
    if (c == 0x0039) {
        nv40gm_m2mf(g, chid, mthd, data);
        return;
    }
    int is3d = c == 0x0397 || c == 0x0497 || c == 0x0697 || c == 0x4097 || c == 0x4497;
    if (g->gr3d && chid == g->gr3d_chid && is3d) {
        gr3d_method(g->gr3d, mthd, data);
        if (g->gr3d->error[0])
            nv40gm_fail(g, g->gr3d->error, mthd, data);
    }
    if (is3d && mthd == 0x01a4) {
        g->fence_dma[chid] = nv40gm_handle_inst(g, chid, data);
    } else if (is3d && mthd == 0x1d6c) {
        g->fence_offset[chid] = data;
    } else if (is3d && mthd == 0x1d70) {
        uint8_t *n = g->fence_dma[chid] ? nv40gm_ctxdma(g, g->fence_dma[chid], g->fence_offset[chid], 4) : NULL;
        if (!n) {
            nv40gm_fail(g, "3D: FENCE_VALUE outside its DMA_FENCE object", g->fence_offset[chid], data);
            return;
        }
        memcpy(n, &data, 4);
        g->fences++;
        g->last_fence = data;
    }
}

/* The DMA pusher (NV04 method headers, NI, the old JMP, NV25+ CALL/RET) of
 * the current channel until GET == PUT or an error. */
static void nv40gm_run(struct nv40gm *g)
{
    if (g->stalled) return;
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
            g->last_call = word & ~3u;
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
        /* word by word: a GART push buffer need not be contiguous */
        for (i = 0; i < count; i++) {
            uint32_t data;
            p = nv40gm_dma(g, inst, get + 4 + 4 * i, 4);
            if (!p)
                break;
            memcpy(&data, p, 4);
            nv40gm_method(g, chid, subc, mthd, data);
            if (!ni)
                mthd += 4;
        }
        if (i < count)
            break;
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
    if (off == 0x680608) {   /* PRAMDAC_TEST_CONTROL of DAC A, the DCB's CRT (output resource A) */
        uint32_t v = g->regs[off / 4];
        if (g->dac_load && ((g->regs[0x680608 / 4] | g->regs[0x682608 / 4]) & (1u << 12))) {
            v |= 1u << 28;
            g->dac_samples++;
        }
        return v;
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
        /* round 4: a free-running timer (1 us per read), so a polling
         * loop of nvkm that the model never satisfies times out instead
         * of spinning forever */
        g->now_ns += 1000;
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
    if (off == 0x680608 || off == 0x680670 || off == 0x682608 || off == 0x682670)
        v &= ~(1u << 28);                            /* round 9: SENSEB is the comparators' read-only output */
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
    /* Round 7: the NV44 GART TLB flush (vmmnv44.c nv44_vmm_flush: 0x100814 =
     * limit - 4096, 0x100808 = 0x20, poll bit 0, then 0): the model has no
     * TLB, so the flush is complete at once (bit 0 set), as nvkm waits for
     * the hardware to report it. Before, every NV44-MMU flush ran into
     * nvkm_msec's 2-second timeout (the WARN at vmmnv44.c:193). */
    case 0x100808: g->regs[off / 4] = (v & 0x20u) ? v | 1u : v; return;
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
