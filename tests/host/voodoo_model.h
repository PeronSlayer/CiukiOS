/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 host chip model of a Voodoo Graphics (SST-1) / Voodoo2 (CVG)
 * board, for tests/host/voodoo_test.c. It models what the kernel owner's
 * upstream sequences and the verifier depend on, from the same sources:
 *   - PCI configuration: initEnable gating (fbiInit and video registers need
 *     INITWR, FIFO registers need PCI_FIFOWR; violations are counted),
 *     FBIINIT23_REMAP (fbiInit2 reads the DAC), VCLK enable/disable writes;
 *   - three DACs (sstfb.c / Glide dac.c): ICS5342 PLL registers with the
 *     power-on f1/f7/fB values, AT&T 20C409 and TI TVP3409 backdoor (WMA 0,
 *     four RMR reads, CR0, MIR, DIR) and indexed mode; programmed PLLs are
 *     recorded;
 *   - frame buffer memory of 1/2/4 MiB behind the memory mapper (buffer
 *     offset in 4 KiB pages, stride tilesInX * 64 bytes), addresses beyond
 *     the fitted memory are not backed (writes lost, reads 0xffff);
 *     texture memory of 1/2/4 MiB per TMU, addresses wrap at the fitted size
 *     (the property info.c sense() measures);
 *   - status: PCI FIFO free, busy for a few reads after each command, a
 *     vertical retrace counter; a hang flag keeps it busy forever;
 *   - a flat-colour rasterizer for triangleCMD (12.4 vertices), FtriangleCMD
 *     (float), the Voodoo2 setup unit and packet 3, with rectangle clipping,
 *     front/back/aux buffers, colour from c1, the iterated start colour or
 *     the TMU (texel, or the TMU configuration word with SEND_CONFIG), and a
 *     4x4 ordered dither whose 16-pixel sums are unique per 8-bit colour
 *     (what info.c initSumTables requires of the real dither);
 *   - fastfill, swapbuffer, the SGRAM page fill blit, LFB reads/writes;
 *   - the Voodoo2 memory command FIFO: CPU window at BAR0 + 2 MiB, read
 *     pointer, holes (a word executes once written), packets 0/1/3/4/5 and
 *     the local jump.
 * Round 2 (Glide's own DAC, clock-delay and monitor sequences): indexed
 * MIR/DIR reads, the A/B clock D registers with the loop-filter fields and
 * the clock-select register (the PLL is recorded when CC selects it), the
 * Voodoo2 silicon-process counter (PCI 54h: the PCI counter runs down per
 * read, then the NAND/NOR oscillator count), fbiInit6 GPIO_3 monitor sense
 * and hvRetrace beam positions, 8-bit palette texels (P8 ARGB6666 through
 * nccTable0 palette writes) with the chroma range test and its fbiChromaFail
 * statistic, and a per-TMU limit of the TF clock delay above which texels
 * read back corrupted (the silicon speed sst1InitCalcTClkDelay measures).
 * Safety counters: pixels written outside the visible buffers of the open
 * mode and writes into the command FIFO pages; the tests require zero for
 * every verified stream. Not a cycle model; no claim about real timing. */
#ifndef VOODOO_MODEL_H
#define VOODOO_MODEL_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/voodoo/voodoo_regs.h"

enum { DAC_ICS = 1, DAC_ATT, DAC_TI };
struct vm_pll { uint32_t m, n, p, l, ib, set; };
struct vm {
    int cvg, dac, tmus, fb_mb, tmu_mb[2], revision, hang;
    uint32_t cfg[64];
    uint32_t vclk_enable_writes, vclk_disable_writes, init_enable_writes;
    uint32_t enable_log[64]; unsigned enable_log_n;
    uint32_t fbi[256], tmu[3][256];
    uint32_t fbi_init6;
    /* DAC */
    uint8_t dac_regs[256], dac_cr0, dac_idx; int dac_rmr; uint32_t dac_latch;
    uint8_t ics_pll[16][2], ics_cmd; int ics_rd, ics_rdb, ics_wr, ics_wrb;
    struct vm_pll vid, grx;
    /* memories */
    uint8_t *fb; uint8_t *tex[2];
    /* status */
    int busy; uint32_t vretrace, displayed;
    uint64_t clock;
    /* setup unit */
    float sv[3][2]; uint32_t scolor[3]; int scount;
    /* command FIFO */
    uint8_t *valid; uint32_t fifo_words;
    /* counters */
    uint64_t reads, writes, init_violations, fifo_violations, draws, pixels, outside, fifo_hits, beyond, packets,
        jumps, swaps, fills, blits, lfb_writes, tex_writes, unknown_packets, reset_drops, lock_violations,
        lfb_pipeline;     /* round 3: LFB stores through the pixel pipeline */
    int check;          /* count outside/fifo hits (set after a session opens) */
    uint32_t tmu_config_word, tmu_rev_word;
    /* round 2 */
    uint32_t si_counter, si_nor, nand_osc, nor_osc, monitor, beam, chroma_fail, tf_limit[2];
    uint32_t palette[2][256], clut[33];
    uint64_t siprocess_writes;
};

static uint32_t vm_cfg_read(void *c, uint32_t at)
{
    struct vm *m = c;
    if (at == VD_PCI_SIPROCESS && m->cvg) {                 /* the PCI counter runs down while read */
        m->si_counter = m->si_counter > 0x100u ? m->si_counter - 0x100u : 0u;
        return (m->si_counter << VD_SIPROCESS_PCI_CNTR_SHIFT) | (m->si_counter ? 0u : (m->si_nor ? m->nor_osc : m->nand_osc));
    }
    return m->cfg[(at >> 2) & 63];
}
static void vm_cfg_write(void *c, uint32_t at, uint32_t v)
{
    struct vm *m = c;
    if (at == VD_PCI_SIPROCESS) {
        m->siprocess_writes++;
        m->si_nor = (v & VD_SIPROCESS_OSC_NOR_SEL) != 0;
        m->si_counter = (v & VD_SIPROCESS_OSC_CNTR_RUN) ? (v >> VD_SIPROCESS_PCI_CNTR_SHIFT) & 0xfffu : 0xfffu;
        return;
    }
    if (at == VD_PCI_VCLK_ENABLE) { m->vclk_enable_writes++; return; }
    if (at == VD_PCI_VCLK_DISABLE) { m->vclk_disable_writes++; return; }
    if (at == VD_PCI_INIT_ENABLE) { m->init_enable_writes++; if (m->enable_log_n < 64) m->enable_log[m->enable_log_n++] = v; }
    m->cfg[(at >> 2) & 63] = v;
}
static uint32_t vm_enable(const struct vm *m) { return m->cfg[VD_PCI_INIT_ENABLE >> 2]; }

/* ---- DAC ---- */
static uint32_t vm_dac_access(struct vm *m, uint32_t reg, uint32_t value, int write)
{
    if (m->dac == DAC_ICS) {
        switch (reg) {
        case VD_DACREG_ICS_PLLRMA: if (write) { m->ics_rd = value & 15; m->ics_rdb = 0; } return 0;
        case VD_DACREG_ICS_PLLWMA: if (write) { m->ics_wr = value & 15; m->ics_wrb = 0; } return 0;
        case VD_DACREG_ICS_PLLDATA:
            if (write) {
                m->ics_pll[m->ics_wr][m->ics_wrb] = (uint8_t)value;
                if (m->ics_wr == 0xe) return 0;
                if (m->ics_wrb == 1) {
                    struct vm_pll *p = m->ics_wr == 0 ? &m->vid : m->ics_wr == 0xa ? &m->grx : 0;
                    if (p) { p->m = m->ics_pll[m->ics_wr][0]; p->n = value & 31u; p->p = (value >> 5) & 3u; p->set++; }
                }
                m->ics_wrb ^= 1;
                return 0;
            } else {
                uint32_t v = m->ics_pll[m->ics_rd][m->ics_rd == 0xe ? 0 : m->ics_rdb];
                if (m->ics_rd != 0xe) m->ics_rdb ^= 1;
                return v;
            }
        case VD_DACREG_ICS_CMD: if (write) m->ics_cmd = (uint8_t)value; return m->ics_cmd;
        case VD_DACREG_RMR: return 0xff;
        default: return 0;
        }
    }
    uint8_t mir = m->dac == DAC_ATT ? VD_MIR_ATT : VD_MIR_TI, dir = m->dac == DAC_ATT ? VD_DIR_ATT : VD_DIR_TI;
    bool indexed = m->dac_cr0 & VD_CR0_EN_INDEXED;
    if (reg == VD_DACREG_WMA) {
        if (write) { m->dac_rmr = 0; m->dac_idx = (uint8_t)value; }
        return 0;
    }
    if (reg == VD_DACREG_RMR) {
        if (indexed && m->dac_rmr == 0) {
            if (write) {
                m->dac_regs[m->dac_idx] = (uint8_t)value;
                if (m->dac_idx == VD_DACREG_CR0_I) m->dac_cr0 = (uint8_t)value;
                /* Clock select (CC): A from the D registers when bits 7 and
                 * 5:4 = 3 select it, B likewise with bits 3 and 1:0. */
                if (m->dac_idx == VD_DACREG_CC_I && (value & VD_DACREG_CC_ACLK_SELECT_AD) && ((value >> 4) & 3u) == 3u) {
                    const uint8_t *r = &m->dac_regs[VD_DACREG_INDEX_AD0];
                    m->vid = (struct vm_pll){r[0], r[1] & 63u, (r[1] >> 6) & 3u, (r[2] >> 4) & 15u, r[2] & 15u, m->vid.set + 1u};
                }
                if (m->dac_idx == VD_DACREG_CC_I && (value & VD_DACREG_CC_BCLK_SELECT_BD) && (value & 3u) == 3u) {
                    const uint8_t *r = &m->dac_regs[VD_DACREG_BD0_I];
                    m->grx = (struct vm_pll){r[0], r[1] & 63u, (r[1] >> 6) & 3u, (r[2] >> 4) & 15u, r[2] & 15u, m->grx.set + 1u};
                }
                return 0;
            }
            if (m->dac_idx == VD_DACREG_INDEX_MIR) return mir;   /* manufacturer/device ids in indexed space */
            if (m->dac_idx == VD_DACREG_INDEX_DIR) return dir;
            return m->dac_idx == VD_DACREG_CR0_I ? m->dac_cr0 : m->dac_regs[m->dac_idx];
        }
        if (write) {
            if (m->dac_rmr == 4) m->dac_cr0 = (uint8_t)value;
            m->dac_rmr = 0;
            return 0;
        }
        int n = ++m->dac_rmr;
        if (n <= 4) return 0xff;
        if (n == 5) return m->dac_cr0;
        if (n == 6) return mir;
        if (n == 7) { m->dac_rmr = 0; return dir; }
        return 0xff;
    }
    return 0;
}

/* ---- memory mapper ---- */
static uint32_t vm_tiles(const struct vm *m)
{
    uint32_t i1 = m->fbi[VR_FBIINIT1];
    if (!m->cvg) return ((i1 >> 4) & 0xfu) * 2u;
    return (((i1 >> 4) & 0xfu) << 1) | (((i1 >> 24) & 1u) << 5) | ((m->fbi_init6 >> 30) & 1u);
}
static uint32_t vm_pages(const struct vm *m) { return (m->fbi[VR_FBIINIT2] >> 11) & 0x1ffu; }
static uint32_t vm_ncol(const struct vm *m)
{
    if (!m->cvg) return 2;
    uint32_t a = (m->fbi[VR_FBIINIT5] >> 9) & 3u;
    return a == 1u || a == 2u ? 3u : 2u;
}
static uint32_t vm_width(const struct vm *m) { return (m->fbi[VR_VIDEODIMENSIONS] & 0x3ffu) + 1u; }
static uint32_t vm_height(const struct vm *m) { return (m->fbi[VR_VIDEODIMENSIONS] >> 16) & 0x3ffu; }
static int vm_phys(const struct vm *m, int buffer /* 0 front 1 back 2 aux */, uint32_t x, uint32_t y, uint32_t *out)
{
    uint32_t idx = buffer == 2 ? vm_ncol(m) : buffer == 0 ? m->displayed : m->displayed ^ 1u;
    *out = idx * vm_pages(m) * 4096u + y * vm_tiles(m) * 64u + x * 2u;
    return *out + 1u < (uint32_t)m->fb_mb << 20;
}
static uint32_t vm_fifo_start(const struct vm *m) { return (m->fbi[VR_CMDFIFOBASE] & 0x3ffu) << 12; }
static uint32_t vm_fifo_end(const struct vm *m) { return (((m->fbi[VR_CMDFIFOBASE] >> 16) & 0x3ffu) + 1u) << 12; }
static void vm_fb_store16(struct vm *m, uint32_t at, uint32_t v)
{
    if (at + 1u >= (uint32_t)m->fb_mb << 20) { m->beyond++; return; }
    if (m->check && (m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO) && at >= vm_fifo_start(m) && at < vm_fifo_end(m)) m->fifo_hits++;
    m->fb[at] = (uint8_t)v; m->fb[at + 1] = (uint8_t)(v >> 8);
}
static uint32_t vm_fb_load16(struct vm *m, uint32_t at)
{
    if (at + 1u >= (uint32_t)m->fb_mb << 20) return 0xffffu;
    return m->fb[at] | ((uint32_t)m->fb[at + 1] << 8);
}
static void vm_pixel(struct vm *m, int buffer, uint32_t x, uint32_t y, uint32_t v)
{
    uint32_t at;
    if (m->check && (x >= vm_width(m) || y >= vm_height(m))) m->outside++;
    if (!vm_phys(m, buffer, x, y, &at)) { m->beyond++; return; }
    vm_fb_store16(m, at, v);
    m->pixels++;
}
static uint32_t vm_tex_load16(struct vm *m, int t, uint32_t at)
{
    uint32_t size = (uint32_t)m->tmu_mb[t] << 20;
    at %= size;
    return m->tex[t][at] | ((uint32_t)m->tex[t][(at + 1u) % size] << 8);
}
static void vm_tex_store16(struct vm *m, int t, uint32_t at, uint32_t v)
{
    uint32_t size = (uint32_t)m->tmu_mb[t] << 20;
    at %= size;
    m->tex[t][at] = (uint8_t)v; m->tex[t][(at + 1u) % size] = (uint8_t)(v >> 8);
}

/* ---- rasterizer ---- */
static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static uint32_t vm_quant(uint32_t c, uint32_t bits, int dither, uint32_t k)
{
    uint32_t top = (1u << bits) - 1u;
    if (!dither) return c >> (8u - bits);
    uint32_t t = c * top * 16u / 255u;          /* sum over the 16 thresholds is t, unique per c */
    return (t + k) / 16u;
}
static uint32_t vm_565(uint32_t rgb, int dither, uint32_t x, uint32_t y)
{
    uint32_t k = bayer[y & 3u][x & 3u];
    return (vm_quant((rgb >> 16) & 0xffu, 5, dither, k) << 11) | (vm_quant((rgb >> 8) & 0xffu, 6, dither, k) << 5) |
        vm_quant(rgb & 0xffu, 5, dither, k);
}
static uint32_t vm_color(struct vm *m, uint32_t start_rgb, uint32_t x, uint32_t y, int *raw565)
{
    uint32_t path = m->fbi[VR_FBZCOLORPATH], sel = path & 3u;
    *raw565 = 0;
    if (sel == VD_RGBSEL_C1) return m->fbi[VR_C1] & 0xffffffu;
    if (sel == VD_RGBSEL_TMUOUT && (path & VD_ENTEXTUREMAP)) {
        if (m->tmu[0][VR_TREXINIT1] & VD_TEX_SEND_CONFIG)
            return ((m->tmu[0][VR_TREXINIT1] >> VD_TEX_SEND_CONFIG_SEL_SHIFT) & 7u) == 5u ? m->tmu_rev_word : m->tmu_config_word;
        int t = (m->tmu[0][VR_TEXTUREMODE] & VD_TC_REPLACE) ? 0 : (m->tmus > 1 && (m->tmu[1][VR_TEXTUREMODE] & VD_TC_REPLACE)) ? 1 : -1;
        if (t < 0) return 0;
        uint32_t s = (m->tmu[t][VR_S] + m->tmu[t][VR_DSDX] * x + m->tmu[t][VR_DSDY] * y) >> 18;
        uint32_t tt = (m->tmu[t][VR_T] + m->tmu[t][VR_DTDX] * x + m->tmu[t][VR_DTDY] * y) >> 18;
        if (((m->tmu[t][VR_TEXTUREMODE] >> 8) & 15u) == 6u) {          /* P8 ARGB6666 through the palette */
            uint32_t base = (m->tmu[t][VR_TEXBASEADDR] & 0x7ffffu) << 3, size = (uint32_t)m->tmu_mb[t] << 20;
            uint32_t x6 = m->palette[t][m->tex[t][(base + (tt & 255u) * 256u + (s & 255u)) % size]];
            uint32_t r6 = (x6 >> 12) & 63u, g6 = (x6 >> 6) & 63u, b6 = x6 & 63u;
            uint32_t c = ((r6 << 2 | r6 >> 4) << 16) | ((g6 << 2 | g6 >> 4) << 8) | (b6 << 2 | b6 >> 4);
            /* Silicon speed: a TF clock delay above what this TMU sustains
             * returns corrupted texels (sst1InitCalcTClkDelay's question). */
            if (((m->tmu[t][VR_TREXINIT1] >> 12) & 15u) > m->tf_limit[t]) c ^= 0x040404u;
            return c;
        }
        *raw565 = 1;
        return vm_tex_load16(m, t, ((m->tmu[t][VR_TEXBASEADDR] & 0x7ffffu) << 3) + ((tt & 255u) * 256u + (s & 255u)) * 2u);
    }
    return start_rgb;
}
static float vm_edge(float ax, float ay, float bx, float by, float px, float py) { return (bx - ax) * (py - ay) - (by - ay) * (px - ax); }
static void vm_triangle(struct vm *m, const float v[3][2], uint32_t start_rgb)
{
    if (m->fbi[VR_FBIINIT0] & VD_GRX_RESET) { m->reset_drops++; return; }
    uint32_t fbz = m->fbi[VR_FBZMODE];
    m->draws++; m->busy = 3;
    float area = vm_edge(v[0][0], v[0][1], v[1][0], v[1][1], v[2][0], v[2][1]);
    if (area == 0.0f) return;
    float minx = fminf(v[0][0], fminf(v[1][0], v[2][0])), maxx = fmaxf(v[0][0], fmaxf(v[1][0], v[2][0]));
    float miny = fminf(v[0][1], fminf(v[1][1], v[2][1])), maxy = fmaxf(v[0][1], fmaxf(v[1][1], v[2][1]));
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx), y0 = (int)floorf(miny), y1 = (int)ceilf(maxy);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 1023) x1 = 1023;
    if (y1 > 1023) y1 = 1023;
    uint32_t lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = vm_edge(v[1][0], v[1][1], v[2][0], v[2][1], px, py), w1 = vm_edge(v[2][0], v[2][1], v[0][0], v[0][1], px, py),
                w2 = vm_edge(v[0][0], v[0][1], v[1][0], v[1][1], px, py);
            if (area < 0) { w0 = -w0; w1 = -w1; w2 = -w2; }
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            if ((fbz & VD_ENRECTCLIP) && ((uint32_t)x < ((lr >> 16) & 0xfffu) || (uint32_t)x >= (lr & 0xfffu) ||
                                          (uint32_t)y < ((bt >> 16) & 0xfffu) || (uint32_t)y >= (bt & 0xfffu))) continue;
            int raw;
            uint32_t c = vm_color(m, start_rgb, (uint32_t)x, (uint32_t)y, &raw);
            if ((fbz & VD_ENCHROMAKEY) && !raw) {
                uint32_t key = m->fbi[VR_CHROMAKEY] & 0xffffffu, range = m->fbi[VR_CHROMARANGE];
                /* the configuration sst1InitCheckTmuMemConst sets: range ==
                 * key, every channel exclusive, block OR: any other colour
                 * fails; plain chroma keying: the key colour fails */
                bool fail = (range & VD_ENCHROMARANGE) ? (c & 0xffffffu) != key : (c & 0xffffffu) == key;
                if (fail) { m->chroma_fail++; continue; }
            }
            if (fbz & VD_RGBWRMASK)
                vm_pixel(m, (int)((fbz >> VD_DRAWBUFFER_SHIFT) & 3u), (uint32_t)x, (uint32_t)y,
                         raw ? c : vm_565(c, (fbz & VD_ENDITHER) != 0, (uint32_t)x, (uint32_t)y));
            if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, (uint32_t)x, (uint32_t)y, m->fbi[VR_ZACOLOR] & 0xffffu);
        }
}
static float vm_f(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
/* fx-voodoo12 round 2 (Glide client tests, additive): a floating-point
 * vertex coordinate enters the rasterizer as 12.4 fixed point, of which the
 * hardware keeps 16 bits. Glide sst1 relies on it: it adds SNAP_BIAS
 * (3 << 18, sst1 fxglide.h:415) to every coordinate it writes (gxdraw.c
 * 176-232), which rounds the float to 1/16 and leaves the bias above bit 15
 * of the fixed value. */
static float vm_f124(uint32_t bits)
{
    double f = (double)vm_f(bits) * 16.0;
    if (!(f > -2147483648.0 && f < 2147483648.0)) return 0.0f;
    return (float)(int16_t)(uint16_t)(uint32_t)(int32_t)f / 16.0f;
}
static uint32_t vm_fixed_rgb(const uint32_t *r) /* 12.12 start colour */
{
    uint32_t c[3];
    for (int i = 0; i < 3; i++) { int32_t v = (int32_t)r[i] >> 12; c[i] = v < 0 ? 0u : v > 255 ? 255u : (uint32_t)v; }
    return (c[0] << 16) | (c[1] << 8) | c[2];
}
static void vm_fastfill(struct vm *m)
{
    if (m->fbi[VR_FBIINIT0] & VD_GRX_RESET) { m->reset_drops++; return; }
    uint32_t fbz = m->fbi[VR_FBZMODE], lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
    m->fills++; m->busy = 3;
    for (uint32_t y = (bt >> 16) & 0xfffu; y < (bt & 0xfffu); y++)
        for (uint32_t x = (lr >> 16) & 0xfffu; x < (lr & 0xfffu); x++) {
            if (fbz & VD_RGBWRMASK) vm_pixel(m, (int)((fbz >> VD_DRAWBUFFER_SHIFT) & 3u), x, y, vm_565(m->fbi[VR_C1], 0, x, y));
            if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, x, y, m->fbi[VR_ZACOLOR] & 0xffffu);
        }
}
static void vm_blit(struct vm *m, uint32_t command)
{
    if (!(command & SSTG_GO)) return;                      /* no launch (sst1InitRenderingRegisters writes 0) */
    if ((command & 7u) != SSTG_FRECTFILL) { m->unknown_packets++; return; }
    uint32_t row = (m->fbi[VR_BLTDSTXY] >> 16) & 0xfffu, rows = ((m->fbi[VR_BLTSIZE] >> 16) & 0xfffu) + 1u;
    m->blits++; m->busy = 3;
    for (uint32_t r = row; r < row + rows; r++)
        for (uint32_t b = 0; b < 4096u; b += 2) vm_fb_store16(m, r * 4096u + b, m->fbi[VR_BLTCOLOR]);
}
static void vm_setup_vertex(struct vm *m, float x, float y, uint32_t argb, int begin)
{
    if (begin) m->scount = 0;
    int i = m->scount < 3 ? m->scount : 2;
    if (m->scount >= 3) { memmove(m->sv[0], m->sv[1], sizeof(m->sv[0]) * 2); memmove(&m->scolor[0], &m->scolor[1], 8); }
    m->sv[i][0] = x; m->sv[i][1] = y; m->scolor[i] = argb & 0xffffffu;
    m->scount++;
    if (m->scount >= 3) vm_triangle(m, (const float (*)[2])m->sv, m->scolor[2]);
}
/* Register write after the chip field has been resolved. */
static int vm_direct_reg(uint32_t i)
{
    return (i >= VR_CMDFIFOBASE && i <= VR_FBIINIT4) || (i >= VR_BACKPORCH && i <= VR_FBIINIT7) || i == VR_INTRCTRL;
}
static void vm_reg(struct vm *m, uint32_t chip, uint32_t i, uint32_t v, int from_fifo)
{
    i &= 0xffu;
    m->writes++;
    if (!from_fifo) {
        if (vm_direct_reg(i) && !(vm_enable(m) & VD_INITWR_EN)) { m->init_violations++; return; }
        if (!vm_direct_reg(i) && !(vm_enable(m) & VD_PCI_FIFOWR_EN) && i != VR_DACDATA) { m->fifo_violations++; return; }
    }
    uint32_t units = (chip == 0u || chip == 0xfu) ? 7u : chip & 7u;
    for (int t = 0; t < 2; t++) if ((units & (2u << t)) && t < m->tmus) {
        m->tmu[t][i] = v;
        if (i >= VR_NCCTABLE0 + 4u && i <= VR_NCCTABLE0 + 11u && (v & (1u << 31)))     /* palette load */
            m->palette[t][(((v >> 24) & 0x7fu) << 1) | ((i - (VR_NCCTABLE0 + 4u)) & 1u)] = v & 0xffffffu;
    }
    if (!(units & 1u)) return;
    if (i == VR_STATUS || i == VR_VRETRACE) return;
    if (i == VR_FBIINIT6) { m->fbi_init6 = v; return; }
    if (i == VR_FBIINIT7) v = (v & ~0xfcu) | (m->fbi[VR_FBIINIT7] & 0xfcu);   /* bits 2-7: reset straps, read only */
    m->fbi[i] = v;
    switch (i) {
    case VR_DACDATA:
        if (v & VD_DAC_READ_CMD) m->dac_latch = vm_dac_access(m, (v >> 8) & 7u, 0, 0) & 0xffu;
        else vm_dac_access(m, (v >> 8) & 7u, v & 0xffu, 1);
        break;
    case VR_TRIANGLECMD: {
        float vv[3][2];
        for (int k = 0; k < 3; k++) { vv[k][0] = (float)(int32_t)(m->fbi[VR_VAX + 2 * k] << 16 >> 16) / 16.0f; vv[k][1] = (float)(int32_t)(m->fbi[VR_VAY + 2 * k] << 16 >> 16) / 16.0f; }
        vm_triangle(m, (const float (*)[2])vv, vm_fixed_rgb(&m->fbi[VR_R]));
        break;
    }
    case VR_FTRIANGLECMD: {
        float vv[3][2];
        for (int k = 0; k < 3; k++) { vv[k][0] = vm_f124(m->fbi[VR_FVAX + 2 * k]); vv[k][1] = vm_f124(m->fbi[VR_FVAX + 2 * k + 1]); }
        uint32_t c[3];
        for (int k = 0; k < 3; k++) { float f = vm_f(m->fbi[0x28 + k]); c[k] = f < 0 ? 0u : f > 255 ? 255u : (uint32_t)f; }
        vm_triangle(m, (const float (*)[2])vv, (c[0] << 16) | (c[1] << 8) | c[2]);
        break;
    }
    case VR_FASTFILLCMD: vm_fastfill(m); break;
    case VR_SWAPBUFFERCMD: m->displayed ^= 1u; m->swaps++; break;
    case VR_NOPCMD: m->busy = 2; if (v & 1u) m->chroma_fail = 0; break;
    case VR_CLUTDATA: if ((v >> 24) <= 32u) m->clut[v >> 24] = v & 0xffffffu; break;
    case VR_BLTCOMMAND: vm_blit(m, v); break;
    case VR_SBEGINTRICMD: vm_setup_vertex(m, vm_f(m->fbi[0x99]), vm_f(m->fbi[0x9a]), m->fbi[0x9b], 1); break;
    case VR_SDRAWTRICMD: vm_setup_vertex(m, vm_f(m->fbi[0x99]), vm_f(m->fbi[0x9a]), m->fbi[0x9b], 0); break;
    default: break;
    }
}

/* ---- LFB / texture space ---- */
/* fx-voodoo12 round 3 (every LFB lock type): a CPU store to the LFB as the
 * Voodoo Graphics/Voodoo2 LFB write path takes it (cvgdefs.h/sst.h lfbMode
 * fields; the field extraction, Y origin, aux-buffer rules and the order
 * of the pixel-pipeline tests follow MAME's BSD-licensed voodoo.c lfb_w,
 * consulted as a reference emulator, not copied): byte swizzle then word
 * swap of the stored word and its byte lanes; the format with its RGBA
 * lanes (5/6-bit fields widened by replication, 32-bit formats one pixel
 * per word, depth in the upper half of the depth formats); x and y from
 * the address (2048-byte rows for 16-bit formats, 4096 for 32-bit); a
 * half-word store of a 32-bit format writes only the fields of its half.
 * Raw stores: Y flipped by lfbMode YORIGIN about fbiInit3 yOrigin, colour
 * to lfbMode's write buffer (16-bit formats as their fields, 888/8888
 * truncated or with the model's dither under fbzMode ENDITHER), alpha (alpha planes on) or depth (off) to the aux buffer;
 * write masks do not apply. Pixel-pipeline stores (lfbMode ENPIXPIPE), the
 * model's subset of the pipeline: Y flipped by fbzMode YORIGIN, rectangle
 * clip, chroma key (no range), depth test against the aux buffer (the
 * store's depth or zaColor's), alpha blending with ZERO/SRC_ALPHA/ONE/
 * ONE_MINUS_SRC_ALPHA factors (others as ONE), RGBWRMASK/ZAWRMASK; no
 * colour combine, fog or alpha test. */
static uint32_t vm_w5(uint32_t v) { return (v << 3) | (v >> 2); }
static uint32_t vm_w6(uint32_t v) { return (v << 2) | (v >> 4); }
static uint32_t vm_bswap(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24); }
/* One pixel of 16 bits of a 16-bit colour format: rgb 24-bit, alpha */
static void vm_lfb16(uint32_t format, uint32_t lanes, uint32_t d, uint32_t *rgb, uint32_t *a)
{
    uint32_t r, g, b;
    *a = 0xffu;
    if (format == 0u) { r = vm_w5((d >> 11) & 31u); g = vm_w6((d >> 5) & 63u); b = vm_w5(d & 31u); }
    else if (lanes < 2u) {
        r = vm_w5((d >> 10) & 31u); g = vm_w5((d >> 5) & 31u); b = vm_w5(d & 31u);
        if (format == 2u) *a = (d & 0x8000u) ? 0xffu : 0u;
    } else {
        r = vm_w5((d >> 11) & 31u); g = vm_w5((d >> 6) & 31u); b = vm_w5((d >> 1) & 31u);
        if (format == 2u) *a = (d & 1u) ? 0xffu : 0u;
    }
    if (lanes & 1u) { uint32_t t = r; r = b; b = t; }
    *rgb = (r << 16) | (g << 8) | b;
}
static int vm_depth_pass(uint32_t func, uint32_t src, uint32_t dst)
{
    switch (func & 7u) {
    case 0: return 0;
    case 1: return src < dst;
    case 2: return src == dst;
    case 3: return src <= dst;
    case 4: return src > dst;
    case 5: return src != dst;
    case 6: return src >= dst;
    default: return 1;
    }
}
static uint32_t vm_blend_factor(uint32_t f, uint32_t a, uint32_t c)
{
    switch (f) {
    case 0: return 0;
    case 1: return c * a / 255u;
    case 5: return c * (255u - a) / 255u;
    default: return c;                          /* 4 ONE; the others as ONE in this model */
    }
}
static void vm_lfb_pixel(struct vm *m, uint32_t x, uint32_t y, uint32_t rgb, uint32_t a, int has_rgb, int has_a,
                         int has_depth, uint32_t depth)
{
    uint32_t mode = m->fbi[VR_LFBMODE], fbz = m->fbi[VR_FBZMODE], yorigin = (m->fbi[VR_FBIINIT3] >> VD_YORIGIN_SHIFT) & 0x3ffu;
    int buffer = (int)((mode >> VD_LFB_WRITEBUF_SHIFT) & 3u);
    int planes = (fbz & (1u << 18)) != 0;
    if (!(mode & VD_LFB_ENPIXPIPE)) {
        uint32_t sy = (mode & VD_LFB_YORIGIN) ? (yorigin - y) & 0x3ffu : y;
        /* 16-bit colours are stored as their fields (the round-2 model;
         * MAME dithers them too, the glue reads dithered rows back either
         * way); 888/8888 are reduced with the model's dither */
        int fmt32 = (mode & 15u) == 4u || (mode & 15u) == 5u;
        if (has_rgb) vm_pixel(m, buffer, x, sy, vm_565(rgb, fmt32 && (fbz & VD_ENDITHER), x, sy));
        if (has_a && planes) vm_pixel(m, 2, x, sy, a);
        else if (has_depth && !planes) vm_pixel(m, 2, x, sy, depth);
        return;
    }
    m->lfb_pipeline++;
    uint32_t sy = (fbz & (1u << 17)) ? (yorigin - y) & 0x3ffu : y, at;
    uint32_t lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
    if ((fbz & VD_ENRECTCLIP) && (x < ((lr >> 16) & 0x3ffu) || x >= (lr & 0x3ffu) || sy < ((bt >> 16) & 0x3ffu) ||
                                  sy >= (bt & 0x3ffu))) return;
    if (!has_depth) depth = m->fbi[VR_ZACOLOR] & 0xffffu;
    if (!has_a) a = m->fbi[VR_ZACOLOR] >> 24;
    if ((fbz & VD_ENCHROMAKEY) && ((rgb ^ m->fbi[VR_CHROMAKEY]) & 0xffffffu) == 0) { m->chroma_fail++; return; }
    if ((fbz & (1u << 4)) && vm_phys(m, 2, x, sy, &at) && !vm_depth_pass(fbz >> 5, depth, vm_fb_load16(m, at))) return;
    uint32_t am = m->fbi[VR_ALPHAMODE];
    if ((am & (1u << 4)) && vm_phys(m, buffer, x, sy, &at)) {
        uint32_t d = vm_fb_load16(m, at), dr = vm_w5(d >> 11), dg = vm_w6((d >> 5) & 63u), db = vm_w5(d & 31u);
        uint32_t sf = (am >> 8) & 15u, df = (am >> 12) & 15u, out = 0;
        for (int s = 16; s >= 0; s -= 8) {
            uint32_t sc = (rgb >> s) & 0xffu, dc = s == 16 ? dr : s == 8 ? dg : db;
            uint32_t c = vm_blend_factor(sf, a, sc) + vm_blend_factor(df, a, dc);
            out |= (c > 255u ? 255u : c) << s;
        }
        rgb = out;
    }
    if (fbz & VD_RGBWRMASK) vm_pixel(m, buffer, x, sy, vm_565(rgb, (fbz & VD_ENDITHER) != 0, x, sy));
    if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, x, sy, planes ? a : depth);
}
static void vm_lfb_store(struct vm *m, uint32_t rel, uint32_t v, int bytes)
{
    uint32_t mode = m->fbi[VR_LFBMODE], format = mode & 15u, lanes = (mode >> 9) & 3u;
    uint32_t data = v, mask = 0xffffffffu;
    m->lfb_writes++;                          /* one per store (the round-2 count) */
    if (bytes == 2) { mask = (rel & 2u) ? 0xffff0000u : 0xffffu; data = (rel & 2u) ? v << 16 : v & 0xffffu; }
    rel &= ~3u;
    if (mode & (1u << 12)) { data = vm_bswap(data); mask = vm_bswap(mask); }          /* WRITE_BYTESWAP */
    if (mode & (1u << 11)) { data = (data << 16) | (data >> 16); mask = (mask << 16) | (mask >> 16); }   /* SWAP16 */
    int lo = (mask & 0xffffu) != 0, hi = (mask >> 16) != 0;
    if (format <= 2u || format == 15u) {
        uint32_t x = (rel >> 1) & 0x3ffu, y = (rel >> 11) & 0x3ffu;
        for (int p = 0; p < 2; p++) {
            if (!(p ? hi : lo)) continue;
            uint32_t d = p ? data >> 16 : data & 0xffffu, rgb, a;
            if (format == 15u) vm_lfb_pixel(m, x + (uint32_t)p, y, 0, 0, 0, 0, 1, d);
            else { vm_lfb16(format, lanes, d, &rgb, &a); vm_lfb_pixel(m, x + (uint32_t)p, y, rgb, a, 1, format == 2u, 0, 0); }
        }
        return;
    }
    uint32_t x = (rel >> 2) & 0x3ffu, y = (rel >> 12) & 0x3ffu;
    if (format == 4u || format == 5u) {
        if (!lo) return;
        uint32_t r, g, b, a = 0xffu;
        if (lanes < 2u) { a = data >> 24; r = (data >> 16) & 0xffu; g = (data >> 8) & 0xffu; b = data & 0xffu; }
        else { r = data >> 24; g = (data >> 16) & 0xffu; b = (data >> 8) & 0xffu; a = data & 0xffu; }
        if (lanes & 1u) { uint32_t t = r; r = b; b = t; }
        vm_lfb_pixel(m, x, y, (r << 16) | (g << 8) | b, a, 1, format == 5u, 0, 0);
        return;
    }
    if (format >= 12u && format <= 14u) {
        uint32_t rgb, a;
        vm_lfb16(format - 12u, lanes, data & 0xffffu, &rgb, &a);
        vm_lfb_pixel(m, x, y, rgb, a, lo, lo && format == 14u, hi, data >> 16);
        return;
    }
    m->unknown_packets++;                     /* reserved formats */
}
static uint32_t vm_lfb_load(struct vm *m, uint32_t rel)
{
    uint32_t mode = m->fbi[VR_LFBMODE], x = (rel >> 1) & 0x3ffu, y = (rel >> 11) & 0x3ffu, a0, a1;
    int buffer = (int)((mode >> VD_LFB_READBUF_SHIFT) & 3u);
    uint32_t lo = vm_phys(m, buffer, x, y, &a0) ? vm_fb_load16(m, a0) : 0xffffu;
    uint32_t hi = vm_phys(m, buffer, x + 1u, y, &a1) ? vm_fb_load16(m, a1) : 0xffffu;
    return lo | (hi << 16);
}
static void vm_tex_store(struct vm *m, uint32_t rel, uint32_t v)
{
    int t = (int)((rel >> 21) & 3u);
    m->tex_writes++;
    if (t >= m->tmus) return;
    uint32_t s = (rel >> 1) & 0xffu, tt = (rel >> 9) & 0xffu, base = (m->tmu[t][VR_TEXBASEADDR] & 0x7ffffu) << 3;
    vm_tex_store16(m, t, base + (tt * 256u + s) * 2u, v & 0xffffu);
    vm_tex_store16(m, t, base + (tt * 256u + s + 1u) * 2u, v >> 16);
}

/* ---- command FIFO ---- */
static uint32_t vm_word(struct vm *m, uint32_t off) { uint32_t a = vm_fifo_start(m) + off; return m->fb[a] | (uint32_t)m->fb[a + 1] << 8 | (uint32_t)m->fb[a + 2] << 16 | (uint32_t)m->fb[a + 3] << 24; }
static uint32_t vm_pkt3_vertex(uint32_t h)
{
    uint32_t mask = (h >> 10) & 0xfffu, n = 2;
    if (h & VD_PKT3_PACKED) n += (mask & 3u) ? 1u : 0u; else n += ((mask & 1u) ? 3u : 0u) + ((mask & 2u) ? 1u : 0u);
    return n + ((mask >> 2) & 1u) + ((mask >> 3) & 1u) + ((mask >> 4) & 1u) + ((mask >> 5) & 1u) * 2u + ((mask >> 6) & 1u) + ((mask >> 7) & 1u) * 2u;
}
static uint32_t vm_packet_len(struct vm *m, uint32_t off)
{
    uint32_t h = vm_word(m, off);
    switch (h & 7u) {
    case 0: return 1;
    case 1: return 1u + (h >> 16);
    case 3: return 1u + ((h >> 6) & 15u) * vm_pkt3_vertex(h);
    case 4: return 1u + (uint32_t)__builtin_popcount((h >> 15) & 0x3fffu);
    case 5: return 2u + ((h >> 3) & 0x7ffffu);
    default: return 1;
    }
}
static void vm_fifo_run(struct vm *m)
{
    uint32_t size = vm_fifo_end(m) - vm_fifo_start(m);
    for (;;) {
        uint32_t rp = m->fbi[VR_CMDFIFORDPTR] - vm_fifo_start(m);
        if (rp >= size || !m->valid[rp / 4u]) return;
        uint32_t len = vm_packet_len(m, rp);
        for (uint32_t i = 0; i < len; i++) if (rp / 4u + i >= m->fifo_words || !m->valid[rp / 4u + i]) return;
        uint32_t h = vm_word(m, rp);
        m->packets++;
        for (uint32_t i = 0; i < len; i++) m->valid[rp / 4u + i] = 0;
        uint32_t next = rp + 4u * len;
        switch (h & 7u) {
        case 0:
            if (((h >> 3) & 7u) == VD_PKT0_JMP_LOCAL) { next = (((h >> 6) & 0x7fffffu) << 2) - vm_fifo_start(m); m->jumps++; }
            else if (h >> 3) m->unknown_packets++;
            break;
        case 1: {
            uint32_t reg = (h >> 3) & 0xffu, chip = (h >> 11) & 0xfu, n = h >> 16;
            for (uint32_t i = 0; i < n; i++) vm_reg(m, chip, reg + ((h & VD_PKT1_INC) ? i : 0u), vm_word(m, rp + 4u + 4u * i), 1);
            break;
        }
        case 3: {
            uint32_t nv = (h >> 6) & 15u, vw = vm_pkt3_vertex(h), cmd = (h >> 3) & 7u;
            for (uint32_t k = 0; k < nv; k++) {
                uint32_t at = rp + 4u + 4u * k * vw, col = (h & VD_PKT3_PACKED) ? vm_word(m, at + 8u) : 0xffffffu;
                vm_setup_vertex(m, vm_f(vm_word(m, at)), vm_f(vm_word(m, at + 4u)), col, k == 0 && cmd != 2u);
            }
            break;
        }
        case 4: {
            uint32_t reg = (h >> 3) & 0xffu, chip = (h >> 11) & 0xfu, mask = (h >> 15) & 0x3fffu, k = 1;
            for (uint32_t b = 0; b < 14u; b++) if (mask & (1u << b)) vm_reg(m, chip, reg + b, vm_word(m, rp + 4u * k++), 1);
            break;
        }
        case 5: {
            uint32_t n = (h >> 3) & 0x7ffffu, base = vm_word(m, rp + 4u) & 0x1ffffffu, space = h >> 30;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t w = vm_word(m, rp + 8u + 4u * i);
                if (space == VD_PKT5_3DLFB) vm_lfb_store(m, base + 4u * i, w, 4);
                else if (space == VD_PKT5_TEXPORT) vm_tex_store(m, base + 4u * i, w);
                else m->unknown_packets++;
            }
            break;
        }
        default: m->unknown_packets++; break;
        }
        m->fbi[VR_CMDFIFORDPTR] = vm_fifo_start(m) + next;
    }
}

/* ---- BAR0 ---- */
static uint32_t vm_read(void *c, uint32_t at)
{
    struct vm *m = c;
    m->reads++;
    if (at >= VD_LFB_ADDR && at < VD_TEX_ADDR) return vm_lfb_load(m, at - VD_LFB_ADDR);
    if (at >= 0x200000u) return 0;
    uint32_t i = (at >> 2) & 0xffu, chip = (at >> 10) & 0xfu;
    if (i == VR_STATUS) {
        m->clock += 1;
        m->vretrace = (m->vretrace + 7u) % 700u;
        uint32_t s = VD_FIFOLEVEL | (m->vretrace < 200u ? VD_VRETRACE : 0u) | (m->displayed << 10);
        if (m->hang || m->busy > 0) s |= VD_FBI_BUSY | VD_TMU_BUSY | VD_BUSY;
        if (!m->hang && m->busy > 0) m->busy--;
        return s;
    }
    if (i == VR_VRETRACE) return m->vretrace;
    if (i == VD_STAT_CHROMA_FAIL && chip == 0) return m->chroma_fail;
    if (i == VR_FBIINIT6 && m->cvg) return (m->fbi_init6 & ~VD_GPIO_3) | (m->monitor ? VD_GPIO_3 : 0u);
    if (i == VR_HVRETRACE) {                             /* a beam somewhere in the frame */
        uint32_t ht = (m->fbi[VR_HSYNC] & 0xfffu) + ((m->fbi[VR_HSYNC] >> 16) & 0xfffu);
        uint32_t vt = (m->fbi[VR_VSYNC] & 0xfffu) + ((m->fbi[VR_VSYNC] >> 16) & 0xfffu);
        if (!ht || !vt) return 0;
        m->beam = (m->beam + 7919u) % (ht * vt);
        return ((m->beam % ht) << 16) | (m->beam / ht);
    }
    if (i == VR_FBIINIT2 && (vm_enable(m) & VD_FBIINIT23_REMAP)) return m->dac_latch;
    if (i == VR_FBIINIT3 && (vm_enable(m) & VD_FBIINIT23_REMAP)) return 0;
    if (chip == VD_CHIP_TMU0 || chip == VD_CHIP_TMU1) return m->tmu[chip == VD_CHIP_TMU1][i];
    return m->fbi[i];
}
/* CPU LFB/texture stores with the command FIFO executing offscreen hit the
 * hardware bug sst1InitLfbLock works around (cvg util.c:806-819). */
static void vm_cpu_store_check(struct vm *m)
{
    if (m->cvg && (m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO) && (m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO_OFFSCREEN)) m->lock_violations++;
}
static void vm_write(void *c, uint32_t at, uint32_t v)
{
    struct vm *m = c;
    if (at >= VD_LFB_ADDR && at != 0xf00000u) vm_cpu_store_check(m);
    if (at >= VD_TEX_ADDR) { vm_tex_store(m, at - VD_TEX_ADDR, v); return; }
    if (at >= VD_LFB_ADDR) { vm_lfb_store(m, at - VD_LFB_ADDR, v, 4); return; }
    if (at >= VD_CMDFIFO_ADDR) {
        if (!m->cvg || !(m->fbi[VR_FBIINIT7] & VD_EN_CMDFIFO)) { m->unknown_packets++; return; }
        uint32_t off = at - VD_CMDFIFO_ADDR, a = vm_fifo_start(m) + off;
        if (a + 3u >= vm_fifo_end(m) || off / 4u >= m->fifo_words) { m->unknown_packets++; return; }
        m->fb[a] = (uint8_t)v; m->fb[a + 1] = (uint8_t)(v >> 8); m->fb[a + 2] = (uint8_t)(v >> 16); m->fb[a + 3] = (uint8_t)(v >> 24);
        m->valid[off / 4u] = 1;
        vm_fifo_run(m);
        return;
    }
    vm_reg(m, (at >> 10) & 0xfu, (at >> 2) & 0xffu, v, 0);
}
static void vm_write16(void *c, uint32_t at, uint32_t v)
{
    struct vm *m = c;
    vm_cpu_store_check(m);
    if (at >= VD_LFB_ADDR && at < VD_TEX_ADDR) vm_lfb_store(m, at - VD_LFB_ADDR, v, 2);
}
static uint64_t vm_now(void *c) { struct vm *m = c; return m->clock += 2; }
static void vm_delay(void *c, uint32_t us) { struct vm *m = c; m->clock += us; }

static void vm_init(struct vm *m, int cvg, int dac, int fb_mb, int tmus, int tmu0_mb, int tmu1_mb)
{
    memset(m, 0, sizeof(*m));
    m->cvg = cvg; m->dac = dac; m->fb_mb = fb_mb; m->tmus = tmus; m->tmu_mb[0] = tmu0_mb; m->tmu_mb[1] = tmu1_mb;
    m->fb = calloc((size_t)fb_mb << 20, 1);
    for (int t = 0; t < tmus; t++) m->tex[t] = calloc((size_t)m->tmu_mb[t] << 20, 1);
    m->fifo_words = 65536u;
    m->valid = calloc(m->fifo_words, 1);
    m->ics_pll[1][0] = VD_ICS_PLL_CLK0_1_INI; m->ics_pll[7][0] = VD_ICS_PLL_CLK0_7_INI; m->ics_pll[0xb][0] = VD_ICS_PLL_CLK1_B_INI;
    m->ics_pll[0xe][0] = 0x2fu;
    m->dac_cr0 = 0x00;
    m->fbi[VR_FBIINIT7] = 0x14u << 2;                /* fb_data[63:58] strap: 50 + 20 = 70 MHz */
    m->fbi[VR_FBIINIT3] = 0u;
    m->tmu_config_word = 2u | (tmus > 1 ? (1u << 6) | (2u << 7) : 0u);
    m->tmu_rev_word = 1u | (3u << 4) | (tmus > 1 ? (1u << 8) | (3u << 12) : 0u);
    m->nand_osc = 6000u; m->nor_osc = 6400u; m->monitor = 1u; m->tf_limit[0] = m->tf_limit[1] = 11u;
}
static void vm_free(struct vm *m) { free(m->fb); free(m->tex[0]); free(m->tex[1]); free(m->valid); }
#endif
