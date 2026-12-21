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
 *   - triangleCMD (12.4 vertices), FtriangleCMD (float registers), the
 *     Voodoo2 setup unit and packet 3 (round 4: the pixel pipeline below,
 *     "pixel pipeline (fx-voodoo12 round 4)": iterated RGBA/Z/W, the texture
 *     and colour combine units, Y origin, depth, alpha, the chip's dither;
 *     the TMU configuration word with SEND_CONFIG; the dither's 16-pixel
 *     sums are unique per 8-bit colour, as info.c initSumTables requires);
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
/* Voodoo2 setup unit vertex (MAME voodoo_2.h setup_vertex) */
struct vm_svert { float x, y, r, g, b, a, z, wb, w0, s0, t0, w1, s1, t1; };
struct vm {
    int cvg, dac, tmus, fb_mb, tmu_mb[2], revision, hang;
    int sli_cable;
    uint32_t cfg[64];
    uint32_t vclk_enable_writes, vclk_disable_writes, init_enable_writes;
    uint32_t enable_log[256]; unsigned enable_log_n;
    uint32_t fbi[256], tmu[3][256];
    uint32_t fbi_init6;
    /* DAC */
    uint8_t dac_regs[256], dac_cr0, dac_idx; int dac_rmr; uint32_t dac_latch;
    uint8_t ics_pll[16][2], ics_cmd, dac_mir_override; int ics_rd, ics_rdb, ics_wr, ics_wrb;
    struct vm_pll vid, grx;
    /* memories */
    uint8_t *fb; uint8_t *tex[2];
    /* status */
    int busy; uint32_t vretrace, displayed;
    uint32_t swap_delay, swap_reads, swap_front;
    bool swap_stuck, freeze_clock;
    uint64_t clock;
    /* fx-tdfxfin Part 11: CPU operands through voodoo_io.lfb (one per
     * operand) and the bus cycles they became (one per covering dword). */
    uint64_t lfb_operands, lfb_cycles;
    uint32_t last_lfb_at, last_lfb_bytes;
    /* setup unit (round 4: every parameter, voodoo_2.cpp setup_vertex) */
    struct vm_svert svert[3]; int sverts;
    /* round 4: S/T/W widened to 32.32 per TMU (S, T, W x start, d/dx,
     * d/dy) and the FBI's W (voodoo_regs.h m_starts.. m_dwdy) */
    int64_t tst[2][3][3], fbiw[3];
    /* command FIFO */
    uint8_t *valid; uint32_t fifo_words;
    /* counters */
    uint64_t reads, writes, init_violations, fifo_violations, draws, pixels, outside, fifo_hits, beyond, packets,
        jumps, swaps, fills, blits, lfb_writes, tex_writes, unknown_packets, reset_drops, lock_violations,
        lfb_pipeline,     /* round 3: LFB stores through the pixel pipeline */
        /* round 4: pixels the pipeline dropped (depth, alpha test or mask,
         * stipple), culled setup triangles, and pixels that needed a feature
         * the model does not evaluate (round 5: the reserved colour select,
         * LOD_ZEROFRAC, Voodoo Graphics W fog, a negative fog blend) */
        zfail, afail, stipple_fail, culled, unmodelled;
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
    if (at == VD_PCI_INIT_ENABLE) {
        m->init_enable_writes++;
        if (m->enable_log_n < sizeof(m->enable_log)/sizeof(m->enable_log[0])) m->enable_log[m->enable_log_n++] = v;
    }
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
    if (m->dac != DAC_ATT && m->dac != DAC_TI) return 0xff; /* absent/unknown DAC */
    uint8_t mir = m->dac == DAC_ATT ? VD_MIR_ATT : VD_MIR_TI, dir = m->dac == DAC_ATT ? VD_DIR_ATT : VD_DIR_TI;
    if (m->dac_mir_override) mir = m->dac_mir_override;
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
    if (!m->cvg) return m->fbi[VR_FBIINIT2] & VD_EN_TRIPLE_BUFFERING ? 3u : 2u;
    uint32_t a = (m->fbi[VR_FBIINIT5] >> 9) & 3u;
    return a == 1u || a == 2u ? 3u : 2u;
}
static uint32_t vm_width(const struct vm *m) { return (m->fbi[VR_VIDEODIMENSIONS] & 0x3ffu) + 1u; }
static uint32_t vm_height(const struct vm *m) { return (m->fbi[VR_VIDEODIMENSIONS] >> 16) & 0x3ffu; }
static int vm_phys(const struct vm *m, int buffer /* 0 front 1 back 2 aux */, uint32_t x, uint32_t y, uint32_t *out)
{
    uint32_t idx = buffer == 2 ? (m->cvg ? vm_ncol(m) : 2u) :
        buffer == 0 ? m->displayed : (m->displayed + 1u) % vm_ncol(m);
    if (buffer == 2 && !m->cvg && vm_ncol(m) == 3u) return 0;
    if (m->fbi[VR_FBIINIT1] & (1u << 23)) y >>= 1;
    *out = idx * vm_pages(m) * 4096u + y * vm_tiles(m) * 64u + x * 2u;
    return *out + 1u < (uint32_t)m->fb_mb << 20;
}
static int vm_owns_row(const struct vm *m, uint32_t y)
{
    return !(m->fbi[VR_FBIINIT1] & (1u << 23)) ||
        (y & 1u) == ((vm_enable(m) >> 11) & 1u);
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
    if (buffer == 2 && !m->cvg && vm_ncol(m) == 3u) return; /* no auxiliary in triple mode */
    if (!vm_owns_row(m, y)) return;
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

/* ---- pixel pipeline (fx-voodoo12 round 4) ----
 * The triangle path computes colours and orientation from the register
 * state as the chip does. Reference: MAME 0.270 (BSD-3-Clause, Aaron Giles;
 * src/devices/video/voodoo_render.cpp, voodoo.cpp, voodoo_2.cpp,
 * voodoo_regs.h; src/emu/video/poly.h, Ville Linde and Aaron Giles),
 * consulted as a reference emulator and re-expressed here, not copied:
 *   - register formats: colour iterators 12.12 sign-extended from 24 bits,
 *     Z 20.12, S/T/W widened to 32.32 (fixed S/T 14.18 << 14, W 2.30 << 2;
 *     float registers through float_to_int32/64 with 4, 12 or 32 fraction
 *     bits) (voodoo.cpp:134-196, 2083-2270; voodoo_regs.h:1023-1052);
 *   - triangle setup: fbzColorPath bit 26 (Glide's SST_PARMADJUST) moves
 *     every start value to the first pixel centre, written back to the
 *     registers (voodoo.cpp:2884-2990);
 *   - rasterization: vertices in 12.4, scanlines from round(top) to
 *     round(bottom), each span [round(left), round(right)) at the scanline
 *     centre, round half down (poly.h:367-373, 811-930);
 *   - per pixel (voodoo_render.cpp:2230-2420): Y origin about fbiInit3
 *     yOrigin (fbzMode bit 17), rectangle clip on the screen row, stipple,
 *     depth (Z, W float, bias, source compare) and its test, TMU1 then TMU0
 *     texel fetch (perspective, LOD from the S/T gradients, point or
 *     bilinear, clamp/wrap; every texture format; NCC and palettes) with the
 *     texture combine unit, the colour/alpha combine unit with chroma key
 *     and alpha mask (:1504-1724), alpha test, alpha blending with dither
 *     subtraction (:1986-2120), the hardware-verified 4x4/2x2 dither or
 *     truncation to RGB565 (:33-47, 359-392, voodoo_render.h:41-115) and
 *     the aux write (depth or alpha planes);
 *   - Voodoo2 setup unit: sVertex registers, sARGB, sBeginTriCMD and
 *     sDrawTriCMD, packet 3 (packed and float colours, Z, Wb, W0, S0/T0,
 *     W1, S1/T1, strips, fans, culling) and its gradients in single
 *     precision (voodoo_2.cpp:410-512, 970-982, 1205-1442).
 * Deliberate differences: rgbzwClamp clamps a negative iterated colour to 0
 * (the specification's clamp; MAME's logical shift makes it 255); the setup
 * unit takes sVz (MAME's beginTri/drawTri leave Z out).
 * fx-voodoo12 round 5 (item 6; test infrastructure, never shipped; the
 * comparisons stay diagnostic under driver rule 1):
 *   - texture memory as the chip lays it out: every LOD at its offset from
 *     texBaseAddr (TSPLIT even/odd sets, aspect, 8/16-bit texels, the
 *     tmultibaseaddr bases), rows of (wmask >> lod) + 1 texels, for stores
 *     (lod from address bits 17-20) and fetches (MAME rasterizer_texture::
 *     recompute, voodoo_render.cpp:799-878; write_ptr, voodoo_render.h:
 *     359-363; internal_texture_w, voodoo.cpp:1882-1940);
 *   - trilinear (textureMode bit 30, Glide's SST_TRILINEAR, cvgdefs.h:370,
 *     sst.h:189): on an odd integer LOD the texture combine unit's blend
 *     polarity (SST_TC/TCA_REVERSE_BLEND) is reversed, so the LOD fraction
 *     weighs the coarser of the even/odd levels the two TMUs (TSPLIT,
 *     LOD_ODD) or the two passes hold (86Box v4.2.1 vid_voodoo_render.c
 *     :442-449, :541-548; MAME 0.270 leaves the bit "not implemented",
 *     voodoo_regs.h:275);
 *   - fog (fogMode, sst.h:386-392, cvgdefs.h:579-587: "Afog*Cfog +
 *     (1-Afog)*Color", FOGADD "(1-Afog)*Color", FOGMULT "Afog*Cfog",
 *     constant "add Cfog to color and clamp"): the 64-entry table indexed by
 *     the W float (with the depth bias) and interpolated by its delta
 *     (Voodoo2: delta & 0xfc, signed zones, 4x4 dither), iterated alpha, Z
 *     and (Voodoo2) W (MAME apply_fogging, voodoo_render.cpp:1887-1977;
 *     write_fog, voodoo_render.h:534-545; Glide grFogTable's ".2" deltas,
 *     cvg gglide.c:1945-1953). The difference (Cfog - Color) stays signed as
 *     the header's equation states (MAME clamps the scaled difference to
 *     [0, 255] before the add, scale_imm_and_clamp, rgbgen.cpp:48-62, which
 *     would make FOGADD return the colour unchanged); iterated-alpha fog
 *     takes the 8-bit clamped iterated alpha (MAME 0.270 passes the raw
 *     12.12 iterator, iterargb.get_a());
 *   - LFB writes through the pixel pipeline (lfbMode bit 8): clip, stipple,
 *     depth test with the store's depth (no bias) or zaColor's, chroma key
 *     with its range, alpha mask, alpha test, fog, alpha blending and
 *     dither as for triangles, the aux write of depth or alpha (MAME
 *     pixel_pipeline, voodoo_render.cpp:2148-2215; internal_lfb_w,
 *     voodoo.cpp:1565-1704; 86Box vid_voodoo_fb.c:250-300): no colour
 *     combine. Clip, stipple and dither take the screen row (MAME passes
 *     the raster row there); a depth-only format writes no colour (MAME's
 *     colour is unset); fog uses the store's depth, or zaColor's with
 *     lfbMode WSELECT (cvgdefs.h:300), as the table's W, and Z = depth;
 *     alpha fog uses the format-selected pipeline alpha. Voodoo2 integer-W
 *     fog is zero: lfbMode populates only fractional W bits (3dfx Voodoo2
 *     specification r1.16 sections 5.18/5.21; SST-1 r1.61 5.17/5.20).
 *     SST-1 has no integer-W fog source. */
static const uint8_t vm_dither4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
static const uint8_t vm_dither2[16] = {8, 10, 8, 10, 11, 9, 11, 9, 8, 10, 8, 10, 11, 9, 11, 9};
/* fbzMode -> 0 truncation, 1 4x4 dither, 2 2x2 dither */
static int vm_dmode(uint32_t fbz) { return !(fbz & VD_ENDITHER) ? 0 : (fbz & (1u << 11)) ? 2 : 1; }
static uint32_t vm_dither_rb(uint32_t v, uint32_t d) { return ((v << 1) - (v >> 4) + (v >> 7) + d) >> 4; }
static uint32_t vm_dither_g(uint32_t v, uint32_t d) { return ((v << 2) - (v >> 4) + (v >> 6) + d) >> 4; }
static uint32_t vm_565(uint32_t rgb, int dmode, uint32_t x, uint32_t y)
{
    uint32_t r = (rgb >> 16) & 0xffu, g = (rgb >> 8) & 0xffu, b = rgb & 0xffu;
    if (!dmode) return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    uint32_t d = (dmode == 1 ? vm_dither4 : vm_dither2)[(y & 3u) * 4u + (x & 3u)];
    return (vm_dither_rb(r, d) << 11) | (vm_dither_g(g, d) << 5) | vm_dither_rb(b, d);
}
static uint32_t vm_w5(uint32_t v) { return (v << 3) | (v >> 2); }
static uint32_t vm_w6(uint32_t v) { return (v << 2) | (v >> 4); }
static float vm_f(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static uint32_t vm_fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static int32_t vm_f2i32(uint32_t data, int bits)                  /* voodoo.cpp:134-157 */
{
    int e = (int)((data >> 23) & 0xffu) - 127 - 23 + bits;
    int64_t r = (data & 0x7fffffu) | 0x800000u;
    if (e < 0) r = e > -32 ? r >> -e : 0;
    else r = e < 32 ? (int64_t)(int32_t)(uint32_t)((uint64_t)r << e) : 0x7fffffff;
    return (data & 0x80000000u) ? (int32_t)-(uint32_t)r : (int32_t)r;
}
static int64_t vm_f2i64(uint32_t data, int bits)                  /* voodoo.cpp:169-192 */
{
    int e = (int)((data >> 23) & 0xffu) - 127 - 23 + bits;
    uint64_t r = (data & 0x7fffffu) | 0x800000u;
    if (e < 0) r = e > -64 ? r >> -e : 0;
    else r = e < 64 ? r << e : 0x7fffffffffffffffull;
    return (data & 0x80000000u) ? (int64_t)(0 - r) : (int64_t)r;
}
static int32_t vm_s24(uint32_t v) { return (int32_t)(v << 8) >> 8; }
static int32_t vm_mad(int32_t s, int32_t a, int32_t da, int32_t b, int32_t db)
{
    return (int32_t)((uint32_t)s + (uint32_t)a * (uint32_t)da + (uint32_t)b * (uint32_t)db);
}

typedef struct { int32_t a, r, g, b; } vm_argb;
static vm_argb vm_argb_of(uint32_t c) { return (vm_argb){(int32_t)(c >> 24), (int32_t)((c >> 16) & 0xffu), (int32_t)((c >> 8) & 0xffu), (int32_t)(c & 0xffu)}; }
static int32_t vm_clamp8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* ---- texels ---- */
static uint32_t vm_p2(uint32_t v) { return v * 0x55u; }
static uint32_t vm_p3(uint32_t v) { return (v << 5) | (v << 2) | (v >> 1); }
static uint32_t vm_p4(uint32_t v) { return v * 0x11u; }
static uint32_t vm_ncc(const struct vm *m, int t, uint32_t table, uint32_t index)   /* voodoo_render.cpp:1204-1225 */
{
    const uint32_t *r = &m->tmu[t][table ? VR_NCCTABLE1 : VR_NCCTABLE0];
    int32_t y = (int32_t)((r[(index >> 4) >> 2] >> (8u * ((index >> 4) & 3u))) & 0xffu);
    uint32_t i = r[4 + ((index >> 2) & 3u)], q = r[8 + (index & 3u)];
#define VM_S9(v) ((int32_t)((uint32_t)(v) << 23) >> 23)
    int32_t rr = vm_clamp8(y + VM_S9(i >> 18) + VM_S9(q >> 18)), gg = vm_clamp8(y + VM_S9(i >> 9) + VM_S9(q >> 9)),
            bb = vm_clamp8(y + VM_S9(i) + VM_S9(q));
#undef VM_S9
    return 0xff000000u | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
}
/* An 8-bit index through the format's table (shared_tables, tmu_state::
 * prepare_texture: voodoo.cpp:255-300, 367-449). */
static uint32_t vm_lookup8(const struct vm *m, int t, uint32_t format, uint32_t mode, uint32_t v)
{
    switch (format) {
    case 0: case 8: return 0xff000000u | (vm_p3(v >> 5) << 16) | (vm_p3((v >> 2) & 7u) << 8) | vm_p2(v & 3u);
    case 1: case 9: return vm_ncc(m, t, (mode >> 5) & 1u, v);
    case 2: return v * 0x01010101u;
    case 3: case 13: return 0xff000000u | v * 0x010101u;
    case 4: return (vm_p4(v >> 4) << 24) | vm_p4(v & 15u) * 0x010101u;
    case 6: {
        uint32_t x = m->palette[t][v];
        return (vm_w6((x >> 18) & 63u) << 24) | (vm_w6((x >> 12) & 63u) << 16) | (vm_w6((x >> 6) & 63u) << 8) | vm_w6(x & 63u);
    }
    default: return 0xff000000u | (m->palette[t][v] & 0xffffffu);     /* 5 P8, 7, 14 AP88, 15 */
    }
}
/* Round 5: the TMU's texture layout (rasterizer_texture::recompute,
 * voodoo_render.cpp:799-878): the present LODs (TSPLIT: even, or odd with
 * LOD_ODD), the LOD 0 width/height masks from the aspect, each LOD's byte
 * offset from texBaseAddr (or the tmultibaseaddr bases), sizes in texels
 * shifted by the bytes per texel, LODs 4-8 at least 4 texels. */
struct vm_texlay { uint32_t lodoffset[9], wmask, hmask, lodmask; };
static void vm_texlay(const struct vm *m, int t, struct vm_texlay *l)
{
    uint32_t lodr = m->tmu[t][VR_TLOD], mask = ((uint32_t)m->tmu_mb[t] << 20) - 1u;
    uint32_t bpp = ((m->tmu[t][VR_TEXTUREMODE] >> 8) & 15u) >> 3;    /* 0: 8-bit texels, 1: 16-bit */
    l->lodmask = (lodr & (1u << 19)) ? ((lodr & (1u << 18)) ? 0x0aau : 0x155u) : 0x1ffu;
    l->wmask = l->hmask = 0xffu;
    if (lodr & (1u << 20)) l->hmask >>= (lodr >> 21) & 3u; else l->wmask >>= (lodr >> 21) & 3u;
    uint32_t base = (m->tmu[t][VR_TEXBASEADDR] & 0x7ffffu) << 3;
    l->lodoffset[0] = base & mask;
    if ((lodr & (1u << 24)) && !(lodr >> 28)) {                       /* tmultibaseaddr, magic 0 */
        for (uint32_t k = 1; k < 4u; k++) {
            base = (m->tmu[t][VR_TEXBASEADDR + k] & 0x7ffffu) << 3;
            l->lodoffset[k] = base & mask;
        }
    } else
        for (uint32_t k = 1; k < 4u; k++) {
            if (l->lodmask & (1u << (k - 1u))) base += (((l->wmask >> (k - 1u)) + 1u) * ((l->hmask >> (k - 1u)) + 1u)) << bpp;
            l->lodoffset[k] = base & mask;
        }
    for (uint32_t k = 4; k <= 8u; k++) {
        if (l->lodmask & (1u << (k - 1u))) {
            uint32_t size = ((l->wmask >> (k - 1u)) + 1u) * ((l->hmask >> (k - 1u)) + 1u);
            base += (size < 4u ? 4u : size) << bpp;
        }
        l->lodoffset[k] = base & mask;
    }
}
/* One texel: texbase is the LOD's byte offset, trow = t * row width
 * (lookup_single_texel, voodoo_render.cpp:887-899). */
static uint32_t vm_texel(struct vm *m, int t, uint32_t mode, uint32_t texbase, uint32_t s, uint32_t trow)
{
    uint32_t format = (mode >> 8) & 15u, size = (uint32_t)m->tmu_mb[t] << 20, c;
    if (format < 8) c = vm_lookup8(m, t, format, mode, m->tex[t][(texbase + trow + s) & (size - 1u)]);
    else {
        uint32_t v = vm_tex_load16(m, t, (texbase + 2u * (trow + s)) & (size - 1u));
        if (format == 10) c = 0xff000000u | (vm_w5(v >> 11) << 16) | (vm_w6((v >> 5) & 63u) << 8) | vm_w5(v & 31u);
        else if (format == 11)
            c = ((v & 0x8000u) ? 0xff000000u : 0u) | (vm_w5((v >> 10) & 31u) << 16) | (vm_w5((v >> 5) & 31u) << 8) | vm_w5(v & 31u);
        else if (format == 12)
            c = (vm_p4(v >> 12) << 24) | (vm_p4((v >> 8) & 15u) << 16) | (vm_p4((v >> 4) & 15u) << 8) | vm_p4(v & 15u);
        else c = (vm_lookup8(m, t, format, mode, v & 0xffu) & 0xffffffu) | ((v & 0xff00u) << 16);
    }
    /* Silicon speed (round 2): a TF clock delay above what this TMU sustains
     * returns corrupted palette texels (sst1InitCalcTClkDelay's question). */
    if ((format == 5 || format == 6) && ((m->tmu[t][VR_TREXINIT1] >> 12) & 15u) > m->tf_limit[t]) c ^= 0x040404u;
    return c;
}
static int32_t vm_log2(double value, int fracbits)                 /* voodoo_render.cpp:161-194 fast_log2 */
{
    static const uint8_t tbl[128] = {
        0, 2, 5, 8, 11, 14, 16, 19, 22, 25, 27, 30, 33, 35, 38, 40, 43, 46, 48, 51, 53, 56, 58, 61, 63, 65, 68, 70, 73,
        75, 77, 80, 82, 84, 87, 89, 91, 93, 96, 98, 100, 102, 104, 106, 109, 111, 113, 115, 117, 119, 121, 123, 125, 127,
        129, 132, 134, 136, 138, 140, 141, 143, 145, 147, 149, 151, 153, 155, 157, 159, 161, 162, 164, 166, 168, 170, 172,
        173, 175, 177, 179, 181, 182, 184, 186, 188, 189, 191, 193, 194, 196, 198, 200, 201, 203, 205, 206, 208, 209, 211,
        213, 214, 216, 218, 219, 221, 222, 224, 225, 227, 229, 230, 232, 233, 235, 236, 238, 239, 241, 242, 244, 245, 247,
        248, 250, 251, 253, 254};
    if (value < 0) return 0;
    uint64_t i;
    memcpy(&i, &value, 8);
    uint32_t iv = (uint32_t)(i >> 45);
    int32_t e = (int32_t)(iv >> 7) - 1023 - fracbits;
    return (int32_t)((uint32_t)e << 8) | tbl[iv & 127u];
}
/* One TMU's texel at the pixel (rasterizer_texture::fetch_texel,
 * voodoo_render.cpp:912-1014), round 5: at the LOD's offset in the chip's
 * texture layout (vm_texlay). */
static vm_argb vm_fetch(struct vm *m, int t, uint32_t x, uint32_t y, double s64, double t64, double w64, int32_t *lodp)
{
    uint32_t mode = m->tmu[t][VR_TEXTUREMODE], lodr = m->tmu[t][VR_TLOD];
    struct vm_texlay lay;
    vm_texlay(m, t, &lay);
    int32_t s, tt, lod = *lodp;
    if (mode & 1u) {
        double recip = 256.0 / w64;
        s = (int32_t)(s64 * recip); tt = (int32_t)(t64 * recip);
        lod -= vm_log2(w64, 32);
    } else { s = (int32_t)(s64 * (1.0 / (1 << 24))); tt = (int32_t)(t64 * (1.0 / (1 << 24))); }
    if ((mode & (1u << 3)) && w64 < 0) s = tt = 0;
    int32_t lodmin = (int32_t)(lodr & 63u) << 6, lodmax = (int32_t)((lodr >> 6) & 63u) << 6;
    lod += (int32_t)(int8_t)(uint8_t)(((lodr >> 12) & 63u) << 2) << 4;
    if (mode & (1u << 4)) lod += vm_dither4[(y & 3u) * 4u + (x & 3u)] << 4;
    lod = lod < lodmin ? lodmin : lod > lodmax ? lodmax : lod;
    *lodp = lod;
    int32_t ilod = lod >> 8;
    ilod += (int32_t)((~lay.lodmask >> ilod) & 1u);
    if (ilod > 8) ilod = 8;               /* an odd set clamped at LOD 8 (MAME would index lodoffset[9]) */
    if (lodr & (1u << 23)) m->unmodelled++;                           /* LOD_ZEROFRAC: no reference models it */
    int32_t smax = (int32_t)(lay.wmask >> ilod), tmax = (int32_t)(lay.hmask >> ilod);
    uint32_t base = lay.lodoffset[ilod], row = (uint32_t)smax + 1u;
    if ((lod == lodmin && !(mode & 4u)) || (lod != lodmin && !(mode & 2u))) {
        s >>= ilod + 8; tt >>= ilod + 8;
        if (mode & (1u << 6)) s = s < 0 ? 0 : s > smax ? smax : s;
        if (mode & (1u << 7)) tt = tt < 0 ? 0 : tt > tmax ? tmax : tt;
        return vm_argb_of(vm_texel(m, t, mode, base, (uint32_t)(s & smax), (uint32_t)(tt & tmax) * row));
    }
    s >>= ilod; tt >>= ilod;
    s -= 0x80; tt -= 0x80;
    uint32_t sf = (uint32_t)s & 0xf0u, tf = (uint32_t)tt & 0xf0u;      /* Voodoo 1/2 bilinear mask (:1239) */
    s >>= 8; tt >>= 8;
    int32_t s1 = s + 1, t1 = tt + 1;
    if (mode & (1u << 6)) { if (s < 0) s = s1 = 0; else if (s >= smax) s = s1 = smax; }
    if (mode & (1u << 7)) { if (tt < 0) tt = t1 = 0; else if (tt >= tmax) tt = t1 = tmax; }
    s &= smax; s1 &= smax; tt &= tmax; t1 &= tmax;
    uint32_t r0 = (uint32_t)tt * row, r1 = (uint32_t)t1 * row;
    uint32_t c[4] = {vm_texel(m, t, mode, base, (uint32_t)s, r0), vm_texel(m, t, mode, base, (uint32_t)s1, r0),
                     vm_texel(m, t, mode, base, (uint32_t)s, r1), vm_texel(m, t, mode, base, (uint32_t)s1, r1)};
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8) {                     /* rgbgen bilinear_filter_rgbaint, per channel */
        int32_t c0 = (int32_t)((c[0] >> sh) & 0xffu), c1 = (int32_t)((c[1] >> sh) & 0xffu);
        int32_t c2 = (int32_t)((c[2] >> sh) & 0xffu), c3 = (int32_t)((c[3] >> sh) & 0xffu);
        int32_t top = c0 + (((c1 - c0) * (int32_t)sf) >> 8), bot = c2 + (((c3 - c2) * (int32_t)sf) >> 8);
        out |= (uint32_t)((top + (((bot - top) * (int32_t)tf) >> 8)) & 0xff) << sh;
    }
    return vm_argb_of(out);
}
/* The texture combine unit (rasterizer_texture::combine_texture,
 * voodoo_render.cpp:1022-1192). */
static vm_argb vm_tcombine(const struct vm *m, int t, vm_argb local, vm_argb other, int32_t lod)
{
    uint32_t mode = m->tmu[t][VR_TEXTUREMODE], det = m->tmu[t][VR_TDETAIL];
    vm_argb b = (mode & (1u << 12)) ? (vm_argb){other.a, 0, 0, 0} : other, f, add = {0, 0, 0, 0};
    if (mode & (1u << 21)) b.a = 0;
    if (mode & (1u << 13)) { b.r -= local.r; b.g -= local.g; b.b -= local.b; }
    if (mode & (1u << 22)) b.a -= local.a;
    int32_t dbias = (int32_t)(int8_t)(uint8_t)(((det >> 8) & 63u) << 2) << 6, detail = 0;
    if (dbias > lod) { detail = ((dbias - lod) << ((det >> 14) & 7u)) >> 8; if (detail > (int32_t)(det & 0xffu)) detail = (int32_t)(det & 0xffu); }
    switch ((mode >> 14) & 7u) {
    case 1: f = local; break;
    case 2: f = (vm_argb){0, other.a, other.a, other.a}; break;
    case 3: f = (vm_argb){0, local.a, local.a, local.a}; break;
    case 4: f = (vm_argb){0, detail, detail, detail}; break;
    case 5: f = (vm_argb){0, lod & 0xff, lod & 0xff, lod & 0xff}; break;
    default: f = (vm_argb){0, 0, 0, 0}; break;
    }
    switch ((mode >> 23) & 7u) {
    case 1: case 3: f.a = local.a; break;
    case 2: f.a = other.a; break;
    case 4: f.a = detail; break;
    case 5: f.a = lod & 0xff; break;
    default: f.a = 0; break;
    }
    /* round 5: trilinear reverses the blend polarity on an odd LOD (86Box
     * vid_voodoo_render.c:442-449, 541-548) */
    uint32_t odd = (mode & (1u << 30)) && ((lod >> 8) & 1);
    if (!((mode >> 17) & 1u) != !!odd) { f.r ^= 0xff; f.g ^= 0xff; f.b ^= 0xff; }
    if (!((mode >> 26) & 1u) != !!odd) f.a ^= 0xff;
    uint32_t addc = (mode >> 18) & 3u;
    if (addc == 1) { add.r = local.r; add.g = local.g; add.b = local.b; }
    else if (addc == 2) add.r = add.g = add.b = local.a;
    if ((mode >> 27) & 3u) add.a = local.a;
    vm_argb o = {vm_clamp8(((b.a * (f.a + 1)) >> 8) + add.a), vm_clamp8(((b.r * (f.r + 1)) >> 8) + add.r),
                 vm_clamp8(((b.g * (f.g + 1)) >> 8) + add.g), vm_clamp8(((b.b * (f.b + 1)) >> 8) + add.b)};
    if (mode & (1u << 20)) { o.r ^= 0xff; o.g ^= 0xff; o.b ^= 0xff; }
    if (mode & (1u << 29)) o.a ^= 0xff;
    return o;
}

/* ---- iterated values ---- */
struct vm_tri {
    int32_t ax, ay;                       /* 12.4 */
    int32_t p[5][3];                      /* R G B Z A: start, d/dx, d/dy (12.12, Z 20.12) */
    int64_t w[3];                         /* FBI W 32.32 */
    int64_t st[2][3][3];                  /* TMU: S T W x start, d/dx, d/dy (32.32) */
    int32_t lodbase[2];
    int tex[2];                           /* TMU active (MAME rasterizer_params::compute) */
};
static int32_t vm_clamped_c(int32_t iter, uint32_t cp)               /* clamped_argb, voodoo_render.cpp:80-105 */
{
    if (cp & (1u << 28)) { int32_t v = iter >> 12; return v < 0 ? 0 : v > 255 ? 255 : v; }
    uint32_t v = ((uint32_t)iter >> 12) & 0xfffu;
    if (v == 0xfffu) return 0;
    if (v == 0x100u) return 0xff;
    return (int32_t)(v & 0xffu);
}
static int32_t vm_clamped_z(int32_t iterz, uint32_t cp)              /* :115-129 */
{
    if (cp & (1u << 28)) { int32_t v = iterz >> 12; return v < 0 ? 0 : v > 0xffff ? 0xffff : v; }
    uint32_t v = (uint32_t)iterz >> 12;
    if (v == 0xfffffu) return 0;
    if (v == 0x10000u) return 0xffff;
    return (int32_t)(v & 0xffffu);
}
static int32_t vm_clamped_w(int64_t iterw, uint32_t cp)              /* :136-149 */
{
    if (cp & (1u << 28)) { int32_t v = (int32_t)(iterw >> 48); return v < 0 ? 0 : v > 0xff ? 0xff : v; }
    uint32_t v = (uint32_t)((uint64_t)iterw >> 48);
    if (v == 0xffffu) return 0;
    if (v == 0x100u) return 0xff;
    return (int32_t)(v & 0xffu);
}
static int32_t vm_wfloat(int64_t iterw)                               /* compute_wfloat, :62-70 */
{
    int e = (iterw ? __builtin_clzll((uint64_t)iterw) : 64) - 16;
    if (e < 0) return 0;
    if (e >= 16) return 0xffff;
    return ((e << 12) | (int32_t)(((uint64_t)iterw >> (35 - e)) ^ 0x1fffu)) + 1;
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
static int vm_chroma_pass(struct vm *m, vm_argb c)                    /* chroma_key_test, :1820-1885 */
{
    uint32_t key = m->fbi[VR_CHROMAKEY], range = m->fbi[VR_CHROMARANGE];
    /* round 5: chromaRange is a Voodoo2 register (cvgregs.h; absent from
     * the SST-1's sst.h) */
    if (!m->cvg || !(range & VD_ENCHROMARANGE))
        return !(((uint32_t)c.r == ((key >> 16) & 0xffu)) && ((uint32_t)c.g == ((key >> 8) & 0xffu)) && ((uint32_t)c.b == (key & 0xffu)));
    uint32_t res = 0;
    const int32_t v[3] = {c.b, c.g, c.r};
    for (int k = 0; k < 3; k++) {                  /* blue, green, red */
        int32_t lo = (int32_t)((key >> (8 * k)) & 0xffu), hi = (int32_t)((range >> (8 * k)) & 0xffu);
        res |= ((uint32_t)(v[k] >= lo && v[k] <= hi) ^ ((range >> (24 + k)) & 1u)) << k;
    }
    return (range & (1u << 27)) ? res == 0 : res != 7;
}
static vm_argb vm_argb_reg(uint32_t c) { return vm_argb_of(c); }
/* The colour combine unit (combine_color, voodoo_render.cpp:1507-1724). 0:
 * the pixel is dropped (chroma key, alpha mask). */
static int vm_ccombine(struct vm *m, vm_argb *color, vm_argb texel, int32_t iterz, int64_t iterw)
{
    uint32_t cp = m->fbi[VR_FBZCOLORPATH], fbz = m->fbi[VR_FBZMODE];
    vm_argb it = *color, c1 = vm_argb_reg(m->fbi[VR_C1]), c0 = vm_argb_reg(m->fbi[VR_C0]), other, local;
    switch (cp & 3u) {
    case 0: other = it; break;
    case 1: other = texel; break;
    case 2: other = c1; break;
    default: other = (vm_argb){0, 0, 0, 0}; m->unmodelled++; break;
    }
    if ((fbz & VD_ENCHROMAKEY) && !vm_chroma_pass(m, other)) { m->chroma_fail++; return 0; }
    switch ((cp >> 2) & 3u) {
    case 0: other.a = it.a; break;
    case 1: other.a = texel.a; break;
    case 2: other.a = c1.a; break;
    default: other.a = 0; break;
    }
    if ((fbz & (1u << 13)) && !(other.a & 1)) { m->afail++; return 0; }
    int sel = (cp & (1u << 7)) ? (texel.a & 0x80) != 0 : (cp & (1u << 4)) != 0;
    local = sel ? c0 : it;
    switch ((cp >> 5) & 3u) {
    case 0: local.a = it.a; break;
    case 1: local.a = c0.a; break;
    case 2: local.a = (uint8_t)(vm_clamped_z(iterz, cp) >> 8); break;
    default: local.a = (uint8_t)vm_clamped_w(iterw, cp); break;
    }
    vm_argb b = (cp & (1u << 8)) ? (vm_argb){other.a, 0, 0, 0} : other, f, add = {0, 0, 0, 0};
    if (cp & (1u << 17)) b.a = 0;
    if (cp & (1u << 9)) { b.r -= local.r; b.g -= local.g; b.b -= local.b; }
    if (cp & (1u << 18)) b.a -= local.a;
    switch ((cp >> 10) & 7u) {
    case 1: f = local; break;
    case 2: f = (vm_argb){0, other.a, other.a, other.a}; break;
    case 3: f = (vm_argb){0, local.a, local.a, local.a}; break;
    case 4: f = (vm_argb){0, texel.a, texel.a, texel.a}; break;
    case 5: f = texel; break;
    default: f = (vm_argb){0, 0, 0, 0}; break;
    }
    switch ((cp >> 19) & 7u) {
    case 1: case 3: f.a = local.a; break;
    case 2: f.a = other.a; break;
    case 4: f.a = texel.a; break;
    default: f.a = 0; break;
    }
    if (!(cp & (1u << 13))) { f.r ^= 0xff; f.g ^= 0xff; f.b ^= 0xff; }
    if (!(cp & (1u << 22))) f.a ^= 0xff;
    uint32_t addc = (cp >> 14) & 3u;
    if (addc == 1) { add.r = local.r; add.g = local.g; add.b = local.b; }
    else if (addc == 2) add.r = add.g = add.b = local.a;
    if ((cp >> 23) & 3u) add.a = local.a;
    vm_argb o = {vm_clamp8(((b.a * (f.a + 1)) >> 8) + add.a), vm_clamp8(((b.r * (f.r + 1)) >> 8) + add.r),
                 vm_clamp8(((b.g * (f.g + 1)) >> 8) + add.g), vm_clamp8(((b.b * (f.b + 1)) >> 8) + add.b)};
    if (cp & (1u << 25)) o.a ^= 0xff;
    if (cp & (1u << 16)) { o.r ^= 0xff; o.g ^= 0xff; o.b ^= 0xff; }
    *color = o;
    return 1;
}
static int vm_alpha_pass(uint32_t am, int32_t a)                     /* alpha_test, :1747-1810 */
{
    int32_t ref = (int32_t)(am >> 24);
    switch ((am >> 1) & 7u) {
    case 0: return 0;
    case 1: return a < ref;
    case 2: return a == ref;
    case 3: return a <= ref;
    case 4: return a > ref;
    case 5: return a != ref;
    case 6: return a >= ref;
    default: return 1;
    }
}
static void vm_blend(struct vm *m, vm_argb *c, uint32_t fbz, uint32_t am, uint32_t x, uint32_t scry, int buffer, vm_argb prefog)
{                                                                     /* alpha_blend, :1986-2117 */
    uint32_t at, d = vm_phys(m, buffer, x, scry, &at) ? vm_fb_load16(m, at) : 0xffffu, za = 0xffu;
    vm_argb dst = {0, (int32_t)vm_w5(d >> 11), (int32_t)vm_w6((d >> 5) & 63u), (int32_t)vm_w5(d & 31u)};
    if (fbz & (1u << 18)) { za = vm_phys(m, 2, x, scry, &at) ? vm_fb_load16(m, at) : 0xffffu; dst.a = (int32_t)za; }
    int32_t da = (int32_t)za, sa = c->a;
    if ((fbz & (1u << 19)) && vm_dmode(fbz)) {
        int32_t dith = (15 - (vm_dmode(fbz) == 1 ? vm_dither4 : vm_dither2)[(scry & 3u) * 4u + (x & 3u)]) >> 1;
        dst.r += dith; dst.g += dith >> 1; dst.b += dith;
    }
    vm_argb s, t;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t f = (am >> (pass ? 12 : 8)) & 15u;
        vm_argb src = pass ? *c : dst, *o = pass ? &t : &s;
        switch (f) {
        case 1: *o = (vm_argb){0, sa + 1, sa + 1, sa + 1}; break;
        case 2: *o = (vm_argb){0, src.r + 1, src.g + 1, src.b + 1}; break;
        case 3: *o = (vm_argb){0, da + 1, da + 1, da + 1}; break;
        case 4: *o = (vm_argb){0, 256, 256, 256}; break;
        case 5: *o = (vm_argb){0, 256 - sa, 256 - sa, 256 - sa}; break;
        case 6: *o = (vm_argb){0, 256 - src.r, 256 - src.g, 256 - src.b}; break;
        case 7: *o = (vm_argb){0, 256 - da, 256 - da, 256 - da}; break;
        case 15:
            if (!pass) { int32_t ta = 256 - da; if (sa < ta) ta = sa; ta++; *o = (vm_argb){0, ta, ta, ta}; }
            else *o = (vm_argb){0, prefog.r + 1, prefog.g + 1, prefog.b + 1};
            break;
        default: *o = (vm_argb){0, 0, 0, 0}; break;
        }
    }
    s.a = ((am >> 16) & 15u) == 4u ? 256 : 0;
    t.a = ((am >> 20) & 15u) == 4u ? 256 : 0;
    *c = (vm_argb){vm_clamp8((c->a * s.a + dst.a * t.a) >> 8), vm_clamp8((c->r * s.r + dst.r * t.r) >> 8),
                   vm_clamp8((c->g * s.g + dst.g * t.g) >> 8), vm_clamp8((c->b * s.b + dst.b * t.b) >> 8)};
}
/* Round 5: the fog unit (apply_fogging, voodoo_render.cpp:1887-1977, with
 * the documented signed difference; see the section comment). wfloat: the
 * W float (the table's index); z8, w8, a8: the iterated Z >> 8, clamped W
 * and clamped alpha the fogMode sources select (-1: not available, the
 * pixel is counted in m->unmodelled and uses 0). The alpha is unchanged. */
static void vm_fog(struct vm *m, vm_argb *c, uint32_t x, uint32_t scry, int32_t wfloat, int32_t z8, int32_t w8, int32_t a8)
{
    uint32_t fm = m->fbi[VR_FOGMODE], fbz = m->fbi[VR_FBZMODE];
    vm_argb fog = vm_argb_of(m->fbi[VR_FOGCOLOR]), o;
    if (fm & (1u << 5)) {                                             /* SST_FOG_CONSTANT */
        o = fog;
        if (!(fm & (1u << 2))) { o.r += c->r; o.g += c->g; o.b += c->b; }
    } else {
        int32_t blend = 0;
        vm_argb d = (fm & (1u << 1)) ? (vm_argb){0, 0, 0, 0} : fog;    /* SST_FOGADD: zero */
        if (!(fm & (1u << 2))) { d.r -= c->r; d.g -= c->g; d.b -= c->b; }   /* SST_FOGMULT clear */
        switch ((fm >> 3) & 3u) {
        case 0: {                                                     /* the table, on W */
            int32_t depth = wfloat;
            if (fbz & (1u << 16)) {
                depth += (int16_t)(m->fbi[VR_ZACOLOR] & 0xffffu);
                depth = depth < 0 ? 0 : depth > 0xffff ? 0xffff : depth;
            }
            uint32_t i = (uint32_t)depth >> 10, e = (m->fbi[VR_FOGTABLE + (i >> 1)] >> (16u * (i & 1u))) & 0xffffu;
            int32_t delta = (int32_t)(e & 0xffu), dv = (delta & (m->cvg ? 0xfc : 0xff)) * ((depth >> 2) & 0xff);
            if (m->cvg && (fm & (1u << 7)) && (delta & 2)) dv = -dv;   /* SST_FOG_ZONES */
            dv >>= 6;
            if (m->cvg && (fm & (1u << 6))) dv += vm_dither4[(scry & 3u) * 4u + (x & 3u)];   /* SST_FOG_DITHER */
            dv >>= 4;
            blend = (int32_t)(e >> 8) + dv;
            break;
        }
        case 1: blend = a8; break;                                    /* SST_FOG_ALPHA */
        case 2: blend = z8; break;                                    /* SST_FOG_Z */
        default:                                                      /* iterated W: Voodoo2 only */
            if (!m->cvg) m->unmodelled++;
            blend = w8;
            break;
        }
        if (blend < 0) { m->unmodelled++; blend = 0; }
        blend++;
        o = (vm_argb){0, (d.r * blend) >> 8, (d.g * blend) >> 8, (d.b * blend) >> 8};
        if (!(fm & (1u << 2))) { o.r += c->r; o.g += c->g; o.b += c->b; }
    }
    *c = (vm_argb){c->a, vm_clamp8(o.r), vm_clamp8(o.g), vm_clamp8(o.b)};
}
/* One pixel at raster (x, y). */
static void vm_shade(struct vm *m, const struct vm_tri *q, int32_t x, int32_t y, uint32_t *stipple)
{
    uint32_t fbz = m->fbi[VR_FBZMODE], cp = m->fbi[VR_FBZCOLORPATH], am = m->fbi[VR_ALPHAMODE];
    uint32_t yorigin = (m->fbi[VR_FBIINIT3] >> VD_YORIGIN_SHIFT) & 0x3ffu;
    int32_t scry = (fbz & (1u << 17)) ? (int32_t)yorigin - y : y;
    if (!vm_owns_row(m, (uint32_t)scry)) return;
    if (fbz & VD_ENRECTCLIP) {
        uint32_t lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
        if (scry < (int32_t)((bt >> 16) & 0x3ffu) || scry >= (int32_t)(bt & 0x3ffu) ||
            x < (int32_t)((lr >> 16) & 0x3ffu) || x >= (int32_t)(lr & 0x3ffu)) return;
    }
    if (fbz & (1u << 2)) {                                             /* stipple_test, :1374-1398 */
        if (!(fbz & (1u << 12))) { *stipple = (*stipple >> 1) | (*stipple << 31); if (!(*stipple & 0x80000000u)) { m->stipple_fail++; return; } }
        else if (!((m->fbi[VR_STIPPLE] >> (((uint32_t)(scry & 3) << 3) | (~(uint32_t)x & 7u))) & 1u)) { m->stipple_fail++; return; }
    }
    int32_t dx = x - (q->ax >> 4), dy = y - (q->ay >> 4);
    int32_t it[5];
    for (int k = 0; k < 5; k++) it[k] = vm_mad(q->p[k][0], dy, q->p[k][2], dx, q->p[k][1]);
    int64_t iterw = (int64_t)((uint64_t)(q->w[0] + dy * q->w[2] + dx * q->w[1]) << 16);
    int32_t wf = vm_wfloat(iterw), depth;
    int biased = 1;
    if (fbz & (1u << 3)) {                                             /* compute_depthval, :1406-1430 */
        if (!(fbz & (1u << 21))) depth = wf;
        else if ((uint32_t)it[3] & 0xf0000000u) depth = 0;
        else if (!((uint32_t)it[3] & 0x0ffff000u)) depth = 0xffff;
        else {
            int e = __builtin_clz((uint32_t)it[3]) - 4;
            depth = ((e << 12) | (int32_t)(((uint32_t)it[3] >> (15 - e)) ^ 0x1fffu)) + 1;
            biased = 0;                                                /* returned before the bias */
        }
    } else depth = vm_clamped_z(it[3], cp);
    if (biased && (fbz & (1u << 16))) {
        depth += (int16_t)(m->fbi[VR_ZACOLOR] & 0xffffu);
        depth = depth < 0 ? 0 : depth > 0xffff ? 0xffff : depth;
    }
    uint32_t at;
    if ((fbz & (1u << 4)) && vm_phys(m, 2, (uint32_t)x, (uint32_t)scry, &at)) {
        uint32_t src = (fbz & (1u << 20)) ? (m->fbi[VR_ZACOLOR] & 0xffffu) : (uint32_t)depth;
        if (!vm_depth_pass(fbz >> 5, src, vm_fb_load16(m, at))) { m->zfail++; return; }
    }
    vm_argb texel = {0, 0, 0, 0};
    for (int t = 1; t >= 0; t--) {
        if (!q->tex[t]) continue;
        if (!t && (m->tmu[0][VR_TREXINIT1] & VD_TEX_SEND_CONFIG)) {   /* TMU configuration word as the texel */
            texel = vm_argb_of(((m->tmu[0][VR_TREXINIT1] >> VD_TEX_SEND_CONFIG_SEL_SHIFT) & 7u) == 5u ? m->tmu_rev_word : m->tmu_config_word);
            break;
        }
        int32_t lod = q->lodbase[t];
        const int64_t (*st)[3] = q->st[t];
        vm_argb local = vm_fetch(m, t, (uint32_t)x, (uint32_t)scry, (double)(st[0][0] + dy * st[0][2] + dx * st[0][1]),
                                 (double)(st[1][0] + dy * st[1][2] + dx * st[1][1]), (double)(st[2][0] + dy * st[2][2] + dx * st[2][1]), &lod);
        texel = vm_tcombine(m, t, local, texel, lod);              /* round 5: trilinear in vm_tcombine */
    }
    vm_argb c = {vm_clamped_c(it[4], cp), vm_clamped_c(it[0], cp), vm_clamped_c(it[1], cp), vm_clamped_c(it[2], cp)};
    int32_t ita = c.a;                                                 /* the iterated alpha (round 5: fog) */
    if (!vm_ccombine(m, &c, texel, it[3], iterw)) return;
    if ((am & 1u) && !vm_alpha_pass(am, c.a)) { m->afail++; return; }
    vm_argb prefog = c;
    if (m->fbi[VR_FOGMODE] & 1u)                                       /* round 5: fog */
        vm_fog(m, &c, (uint32_t)x, (uint32_t)scry, wf, vm_clamped_z(it[3], cp) >> 8, vm_clamped_w(iterw, cp), ita);
    int buffer = (int)((fbz >> VD_DRAWBUFFER_SHIFT) & 3u);
    if (am & (1u << 4)) vm_blend(m, &c, fbz, am, (uint32_t)x, (uint32_t)scry, buffer, prefog);
    if (fbz & VD_RGBWRMASK)
        vm_pixel(m, buffer, (uint32_t)x, (uint32_t)scry,
                 vm_565(((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b, vm_dmode(fbz), (uint32_t)x, (uint32_t)scry));
    if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, (uint32_t)x, (uint32_t)scry, (fbz & (1u << 18)) ? (uint32_t)c.a : (uint32_t)depth & 0xffffu);
}
static int32_t vm_round(float v)                                       /* poly.h:367-373 round_coordinate */
{
    int32_t r = (int32_t)floorf(v);
    return r + (v - (float)r > 0.5f);
}
static int32_t vm_lodbase(int64_t dsdx, int64_t dsdy, int64_t dtdx, int64_t dtdy)   /* compute_lodbase, :201-218 */
{
    double a = (double)dsdx, b = (double)dsdy, c = (double)dtdx, d = (double)dtdy;
    double tx = a * a + c * c, ty = b * b + d * d;
    return vm_log2(tx > ty ? tx : ty, 64) / 2;
}
/* triangleCMD / ftriangleCMD / the setup unit: the vertex and parameter
 * registers as they are (voodoo_1_device::triangle, voodoo.cpp:2884-3020). */
static void vm_triangle(struct vm *m)
{
    if (m->fbi[VR_FBIINIT0] & VD_GRX_RESET) { m->reset_drops++; return; }
    m->draws++; m->busy = 3;
    uint32_t fbz = m->fbi[VR_FBZMODE], cp = m->fbi[VR_FBZCOLORPATH];
    if (((fbz >> VD_DRAWBUFFER_SHIFT) & 3u) > 1u) return;              /* draw_buffer_indirect: no buffer */
    struct vm_tri q;
    q.ax = (int16_t)m->fbi[VR_VAX]; q.ay = (int16_t)m->fbi[VR_VAY];
    if (cp & (1u << 26)) {                                             /* subpixel adjust, written back */
        int32_t dx = 8 - (q.ax & 15), dy = 8 - (q.ay & 15);
        for (int k = 0; k < 5; k++) {
            int32_t s = k == 3 ? (int32_t)m->fbi[VR_R + k] : vm_s24(m->fbi[VR_R + k]);
            int32_t ddx = k == 3 ? (int32_t)m->fbi[VR_DRDX + k] : vm_s24(m->fbi[VR_DRDX + k]);
            int32_t ddy = k == 3 ? (int32_t)m->fbi[VR_DRDY + k] : vm_s24(m->fbi[VR_DRDY + k]);
            m->fbi[VR_R + k] = (uint32_t)(s + ((int32_t)((uint32_t)dy * (uint32_t)ddy + (uint32_t)dx * (uint32_t)ddx) >> 4));
        }
        m->fbiw[0] += (dy * m->fbiw[2] + dx * m->fbiw[1]) >> 4;
        for (int t = 0; t < m->tmus && t < 2; t++)
            for (int k = 0; k < 3; k++) m->tst[t][k][0] += (dy * m->tst[t][k][2] + dx * m->tst[t][k][1]) >> 4;
    }
    for (int k = 0; k < 5; k++) {
        int full = k == 3;
        q.p[k][0] = full ? (int32_t)m->fbi[VR_R + k] : vm_s24(m->fbi[VR_R + k]);
        q.p[k][1] = full ? (int32_t)m->fbi[VR_DRDX + k] : vm_s24(m->fbi[VR_DRDX + k]);
        q.p[k][2] = full ? (int32_t)m->fbi[VR_DRDY + k] : vm_s24(m->fbi[VR_DRDY + k]);
    }
    memcpy(q.w, m->fbiw, sizeof(q.w));
    memcpy(q.st, m->tst, sizeof(q.st));
    for (int t = 0; t < 2; t++) {
        q.tex[t] = t < m->tmus && !(m->fbi[VR_FBIINIT3] & (1u << 6)) && (m->tmu[t][VR_TLOD] & 63u) < 32u;
        q.lodbase[t] = q.tex[t] ? vm_lodbase(m->tst[t][0][1], m->tst[t][0][2], m->tst[t][1][1], m->tst[t][1][2]) : 0;
    }
    float v[3][2];
    for (int k = 0; k < 3; k++) {
        v[k][0] = (float)(int16_t)m->fbi[VR_VAX + 2 * k] * (1.0f / 16.0f);
        v[k][1] = (float)(int16_t)m->fbi[VR_VAY + 2 * k] * (1.0f / 16.0f);
    }
    /* poly_manager::render_triangle (poly.h:811-930): sort by Y, spans at
     * scanline centres */
    const float *v1 = v[0], *v2 = v[1], *v3 = v[2], *tmp;
    if (v2[1] < v1[1]) { tmp = v1; v1 = v2; v2 = tmp; }
    if (v3[1] < v2[1]) { tmp = v2; v2 = v3; v3 = tmp; if (v2[1] < v1[1]) { tmp = v1; v1 = v2; v2 = tmp; } }
    int32_t y1 = vm_round(v1[1]), y3 = vm_round(v3[1]);
    if (y1 < -4096) y1 = -4096;
    if (y3 > 4096) y3 = 4096;
    float d12 = v2[1] == v1[1] ? 0.0f : (v2[0] - v1[0]) / (v2[1] - v1[1]);
    float d13 = v3[1] == v1[1] ? 0.0f : (v3[0] - v1[0]) / (v3[1] - v1[1]);
    float d23 = v3[1] == v2[1] ? 0.0f : (v3[0] - v2[0]) / (v3[1] - v2[1]);
    for (int32_t y = y1; y < y3; y++) {
        float fy = (float)y + 0.5f, sx = v1[0] + (fy - v1[1]) * d13, ex;
        ex = fy < v2[1] ? v1[0] + (fy - v1[1]) * d12 : v2[0] + (fy - v2[1]) * d23;
        int32_t xs = vm_round(sx), xe = vm_round(ex);
        if (xs > xe) { int32_t t = xs; xs = xe; xe = t; }
        if (xs < -4096) xs = -4096;
        if (xe > 4096) xe = 4096;
        uint32_t stipple = m->fbi[VR_STIPPLE];
        for (int32_t x = xs; x < xe; x++) vm_shade(m, &q, x, y, &stipple);
    }
}
static void vm_fastfill(struct vm *m)                                  /* enqueue_fastfill, :1300-1324, 2425-2465 */
{
    if (m->fbi[VR_FBIINIT0] & VD_GRX_RESET) { m->reset_drops++; return; }
    uint32_t fbz = m->fbi[VR_FBZMODE], lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
    uint32_t yorigin = (m->fbi[VR_FBIINIT3] >> VD_YORIGIN_SHIFT) & 0x3ffu;
    m->fills++; m->busy = 3;
    for (uint32_t y = (bt >> 16) & 0x3ffu; y < (bt & 0x3ffu); y++) {
        uint32_t scry = (fbz & (1u << 17)) ? yorigin - y : y;
        for (uint32_t x = (lr >> 16) & 0x3ffu; x < (lr & 0x3ffu); x++) {
            if ((fbz & VD_RGBWRMASK) && ((fbz >> VD_DRAWBUFFER_SHIFT) & 3u) <= 1u)
                vm_pixel(m, (int)((fbz >> VD_DRAWBUFFER_SHIFT) & 3u), x, scry, vm_565(m->fbi[VR_C1], vm_dmode(fbz), x, y));
            if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, x, scry, m->fbi[VR_ZACOLOR] & 0xffffu);
        }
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
/* ---- Voodoo2 setup unit (voodoo_2.cpp:1277-1442) ---- */
/* s16(x * 16.0f): the 32-bit truncation keeps its low 16 bits, which is
 * what Glide's SNAP_BIAS coordinates rely on (the bias lands above bit 15) */
static uint32_t vm_s16f(float x)
{
    double d = (double)(x * 16.0f);
    int32_t i = d > -2147483648.0 && d < 2147483648.0 ? (int32_t)d : INT32_MIN;
    return (uint32_t)(int32_t)(int16_t)(uint16_t)(uint32_t)i;
}
static void vm_setup_draw(struct vm *m)
{
    const struct vm_svert *a = &m->svert[0], *b = &m->svert[1], *c = &m->svert[2];
    uint32_t mode = m->fbi[VR_SSETUPMODE];
    float divisor = (a->x - b->x) * (a->y - c->y) - (a->x - c->x) * (a->y - b->y);
    if (mode & (1u << 17)) {
        uint32_t sign = (mode >> 18) & 1u;
        if (!(mode & (1u << 16)) && !(mode & (1u << 19))) sign ^= (uint32_t)(m->sverts - 3) & 1u;
        if ((uint32_t)(divisor < 0) == sign) { m->culled++; return; }
    }
    divisor = 1.0f / divisor;
    m->fbi[VR_VAX] = vm_s16f(a->x); m->fbi[VR_VAY] = vm_s16f(a->y);
    m->fbi[VR_VBX] = vm_s16f(b->x); m->fbi[VR_VBY] = vm_s16f(b->y);
    m->fbi[VR_VCX] = vm_s16f(c->x); m->fbi[VR_VCY] = vm_s16f(c->y);
    float dx1 = a->y - c->y, dx2 = a->y - b->y, dy1 = a->x - b->x, dy2 = a->x - c->x;
    const float sc = 4096.0f, div = sc * divisor;
#define VM_GRAD(f, reg, dreg_x, dreg_y) do { \
        m->fbi[reg] = (uint32_t)(int32_t)(a->f * sc); \
        m->fbi[dreg_x] = (uint32_t)(int32_t)(((a->f - b->f) * dx1 - (a->f - c->f) * dx2) * div); \
        m->fbi[dreg_y] = (uint32_t)(int32_t)(((a->f - c->f) * dy1 - (a->f - b->f) * dy2) * div); } while (0)
    if (mode & 1u) { VM_GRAD(r, VR_R, VR_DRDX, VR_DRDY); VM_GRAD(g, VR_G, VR_DRDX + 1, VR_DRDY + 1); VM_GRAD(b, VR_B, VR_DRDX + 2, VR_DRDY + 2); }
    if (mode & 2u) VM_GRAD(a, VR_A, VR_DRDX + 4, VR_DRDY + 4);
    if (mode & 4u) VM_GRAD(z, VR_Z, VR_DRDX + 3, VR_DRDY + 3);
#undef VM_GRAD
    const float ws = 65536.0f * 65536.0f, wd = ws * divisor;
#define VM_GRAD64(f, out) do { (out)[0] = (int64_t)(a->f * ws); (out)[1] = (int64_t)(((a->f - b->f) * dx1 - (a->f - c->f) * dx2) * wd); \
        (out)[2] = (int64_t)(((a->f - c->f) * dy1 - (a->f - b->f) * dy2) * wd); } while (0)
    int64_t g[3];
    if (mode & 8u) { VM_GRAD64(wb, g); memcpy(m->fbiw, g, sizeof(g)); memcpy(m->tst[0][2], g, sizeof(g)); memcpy(m->tst[1][2], g, sizeof(g)); }
    if (mode & 16u) { VM_GRAD64(w0, g); memcpy(m->tst[0][2], g, sizeof(g)); memcpy(m->tst[1][2], g, sizeof(g)); }
    if (mode & 32u) {
        VM_GRAD64(s0, g); memcpy(m->tst[0][0], g, sizeof(g)); memcpy(m->tst[1][0], g, sizeof(g));
        VM_GRAD64(t0, g); memcpy(m->tst[0][1], g, sizeof(g)); memcpy(m->tst[1][1], g, sizeof(g));
    }
    if (mode & 64u) { VM_GRAD64(w1, g); memcpy(m->tst[1][2], g, sizeof(g)); }
    if (mode & 128u) { VM_GRAD64(s1, g); memcpy(m->tst[1][0], g, sizeof(g)); VM_GRAD64(t1, g); memcpy(m->tst[1][1], g, sizeof(g)); }
#undef VM_GRAD64
    vm_triangle(m);
}
static void vm_setup_regs(struct vm *m, struct vm_svert *v)        /* begin_triangle / draw_triangle */
{
    *v = (struct vm_svert){vm_f(m->fbi[0x99]), vm_f(m->fbi[0x9a]), vm_f(m->fbi[0x9c]), vm_f(m->fbi[0x9d]), vm_f(m->fbi[0x9e]),
                           vm_f(m->fbi[0x9f]), vm_f(m->fbi[0xa0]), vm_f(m->fbi[0xa1]), vm_f(m->fbi[0xa2]), vm_f(m->fbi[0xa3]),
                           vm_f(m->fbi[0xa4]), vm_f(m->fbi[0xa5]), vm_f(m->fbi[0xa6]), vm_f(m->fbi[0xa7])};
}
static void vm_setup_add(struct vm *m, const struct vm_svert *v, int begin, int fan)
{
    if (begin) { m->sverts = 1; m->svert[0] = m->svert[1] = m->svert[2] = *v; return; }
    if (!fan) m->svert[0] = m->svert[1];
    m->svert[1] = m->svert[2];
    m->svert[2] = *v;
    if (++m->sverts >= 3) vm_setup_draw(m);
}

/* Register write after the chip field has been resolved. */
static int vm_direct_reg(uint32_t i)
{
    return (i >= VR_CMDFIFOBASE && i <= VR_FBIINIT4) || (i >= VR_BACKPORCH && i <= VR_FBIINIT7) || i == VR_INTRCTRL;
}
/* Round 4: the parameter registers' internal forms (voodoo.cpp:2083-2270):
 * fixed S/T 14.18 and W 2.30 widened to 32.32 per TMU (W also for the FBI),
 * the float registers (fixed index + 0x20) converted with 4 (vertices), 12
 * (colours, Z) or 32 (S, T, W) fraction bits. */
static void vm_param(struct vm *m, uint32_t units, uint32_t i, uint32_t v)
{
    uint32_t f = i >= 0x22u && i <= 0x3fu ? i - 0x20u : i, k = f & 7u, d = (f >> 3) - 1u;
    int flt = f != i;
    if (f < 0x02u || f > 0x1fu) return;
    if (f < 0x08u) { if (flt) { int32_t x = vm_f2i32(v, 4); m->fbi[f] = (uint32_t)x; for (int t = 0; t < 2; t++) m->tmu[t][f] = (uint32_t)x; } return; }
    if (k <= 4u) { if (flt && (units & 1u)) m->fbi[f] = (uint32_t)vm_f2i32(v, 12); return; }
    int64_t x = flt ? vm_f2i64(v, 32) : k == 7u ? (int64_t)(int32_t)v * 4 : (int64_t)(int32_t)v * 16384;
    if (k == 7u && (units & 1u)) m->fbiw[d] = x;
    for (int t = 0; t < 2 && t < m->tmus; t++) if (units & (2u << t)) m->tst[t][k - 5u][d] = x;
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
    vm_param(m, units, i, v);
    for (int t = 0; t < 2; t++) if ((units & (2u << t)) && t < m->tmus) {
        if (i >= VR_NCCTABLE0 + 4u && i <= VR_NCCTABLE0 + 11u && (v & (1u << 31))) {   /* palette load (ncc_w) */
            m->palette[t][(((v >> 24) & 0x7fu) << 1) | ((i - (VR_NCCTABLE0 + 4u)) & 1u)] = v & 0xffffffu;
            continue;
        }
        m->tmu[t][i] = v;
    }
    if (!(units & 1u)) return;
    if (i == VR_STATUS || i == VR_VRETRACE) return;
    if (i == VR_FBIINIT6) { m->fbi_init6 = v; return; }
    if (i == VR_FBIINIT7) v = (v & ~0xfcu) | (m->fbi[VR_FBIINIT7] & 0xfcu);   /* bits 2-7: reset straps, read only */
    m->fbi[i] = v;
    switch (i) {
    case VR_FBIINIT2:
    case VR_FBIINIT5:
        /* Disabling color 2 returns an out-of-range scanout selector to
         * color 0 (MAME recompute_video_memory_common). */
        if (m->displayed >= vm_ncol(m)) m->displayed=0;
        break;
    case VR_DACDATA:
        if (v & VD_DAC_READ_CMD) m->dac_latch = vm_dac_access(m, (v >> 8) & 7u, 0, 0) & 0xffu;
        else vm_dac_access(m, (v >> 8) & 7u, v & 0xffu, 1);
        break;
    case VR_TRIANGLECMD:
    case VR_FTRIANGLECMD: vm_triangle(m); break;
    case VR_FASTFILLCMD: vm_fastfill(m); break;
    case VR_SWAPBUFFERCMD:
        if (m->swap_delay) { m->swap_front=(m->displayed+1u)%vm_ncol(m); m->swap_reads=m->swap_delay; }
        else m->displayed=(m->displayed+1u)%vm_ncol(m);
        m->swaps++; break;
    case VR_NOPCMD: m->busy = 2; if (v & 1u) m->chroma_fail = 0; break;
    case VR_CLUTDATA: if ((v >> 24) <= 32u) m->clut[v >> 24] = v & 0xffffffu; break;
    case VR_BLTCOMMAND: vm_blit(m, v); break;
    case 0x9bu:                                         /* sARGB: the four float registers (voodoo_2.cpp:973-982) */
        m->fbi[0x9f] = vm_fbits((float)(v >> 24)); m->fbi[0x9c] = vm_fbits((float)((v >> 16) & 0xffu));
        m->fbi[0x9d] = vm_fbits((float)((v >> 8) & 0xffu)); m->fbi[0x9e] = vm_fbits((float)(v & 0xffu));
        break;
    case VR_SBEGINTRICMD: case VR_SDRAWTRICMD: {
        struct vm_svert sv;
        vm_setup_regs(m, &sv);
        vm_setup_add(m, &sv, i == VR_SBEGINTRICMD, (m->fbi[VR_SSETUPMODE] >> 16) & 1u);
        break;
    }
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
 * write masks do not apply. Pixel-pipeline stores (lfbMode ENPIXPIPE):
 * Y flipped by fbzMode YORIGIN, then (round 5) the whole pipeline after the
 * colour combine unit, as the section "pixel pipeline" states: clip,
 * stipple, depth test (the store's depth or zaColor's), chroma key with
 * its range, alpha mask and test, fog, alpha blending with every factor and
 * dither subtraction, the dithered colour under RGBWRMASK and the depth or
 * alpha under ZAWRMASK (round 3 had a subset without combine-free fog,
 * alpha test or the full blend factors). */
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
        if (has_rgb) vm_pixel(m, buffer, x, sy, vm_565(rgb, fmt32 ? vm_dmode(fbz) : 0, x, sy));
        if (has_a && planes) vm_pixel(m, 2, x, sy, a);
        else if (has_depth && !planes) vm_pixel(m, 2, x, sy, depth);
        return;
    }
    /* Round 5: the pixel pipeline (pixel_pipeline, voodoo_render.cpp:
     * 2148-2215): the store's colour enters after the colour combine unit. */
    m->lfb_pipeline++;
    uint32_t sy = (fbz & (1u << 17)) ? (yorigin - y) & 0x3ffu : y, at;
    if (!vm_owns_row(m, sy)) return;
    uint32_t lr = m->fbi[VR_CLIPLEFTRIGHT], bt = m->fbi[VR_CLIPBOTTOMTOP];
    if ((fbz & VD_ENRECTCLIP) && (x < ((lr >> 16) & 0x3ffu) || x >= (lr & 0x3ffu) || sy < ((bt >> 16) & 0x3ffu) ||
                                  sy >= (bt & 0x3ffu))) return;
    if (fbz & (1u << 2)) {                                            /* stipple_test on the register's value */
        uint32_t st = m->fbi[VR_STIPPLE];
        if (!(fbz & (1u << 12))) { st = (st >> 1) | (st << 31); if (!(st & 0x80000000u)) { m->stipple_fail++; return; } }
        else if (!((st >> (((sy & 3u) << 3) | (~x & 7u))) & 1u)) { m->stipple_fail++; return; }
    }
    if (!has_depth) depth = m->fbi[VR_ZACOLOR] & 0xffffu;            /* expand_lfb_data's defaults */
    if (!has_a) a = m->fbi[VR_ZACOLOR] >> 24;
    /* the store's depth, no bias; or zaColor's (depth source compare) */
    if ((fbz & (1u << 4)) && vm_phys(m, 2, x, sy, &at)) {
        uint32_t src = (fbz & (1u << 20)) ? (m->fbi[VR_ZACOLOR] & 0xffffu) : depth;
        if (!vm_depth_pass(fbz >> 5, src, vm_fb_load16(m, at))) { m->zfail++; return; }
    }
    vm_argb c = {(int32_t)(a & 0xffu), (int32_t)((rgb >> 16) & 0xffu), (int32_t)((rgb >> 8) & 0xffu), (int32_t)(rgb & 0xffu)};
    if ((fbz & VD_ENCHROMAKEY) && !vm_chroma_pass(m, c)) { m->chroma_fail++; return; }
    if ((fbz & (1u << 13)) && !(c.a & 1)) { m->afail++; return; }    /* alpha mask */
    uint32_t am = m->fbi[VR_ALPHAMODE], fm = m->fbi[VR_FOGMODE];
    if ((am & 1u) && !vm_alpha_pass(am, c.a)) { m->afail++; return; }
    vm_argb prefog = c;
    if (fm & 1u) {
        /* Table W: the store's depth or zaColor's with WSELECT. The
         * specification zeros all integer W bits for LFB writes, so the
         * Voodoo2 integer-W fog input is zero, independent of WSELECT.
         * Alpha is the format-selected pipeline input, not startA. */
        uint32_t w = (mode & (1u << 14)) ? (m->fbi[VR_ZACOLOR] & 0xffffu) : depth;
        vm_fog(m, &c, x, sy, (int32_t)w, (int32_t)(depth >> 8), 0, c.a);
    }
    if (am & (1u << 4)) vm_blend(m, &c, fbz, am, x, sy, buffer, prefog);
    if ((fbz & VD_RGBWRMASK) && has_rgb)
        vm_pixel(m, buffer, x, sy, vm_565(((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | (uint32_t)c.b, vm_dmode(fbz), x, sy));
    if (fbz & VD_ZAWRMASK) vm_pixel(m, 2, x, sy, planes ? (uint32_t)c.a : depth);
}
/* One LFB store bus cycle: the dword at rel with byte-lane mask. A pixel
 * half is written when any byte of its halfword is enabled (MAME voodoo
 * lfb_w ACCESSING_BITS_0_15/16_31); the disabled lanes carry zero. */
static void vm_lfb_store_lanes(struct vm *m, uint32_t rel, uint32_t data, uint32_t mask)
{
    uint32_t mode = m->fbi[VR_LFBMODE], format = mode & 15u, lanes = (mode >> 9) & 3u;
    m->lfb_writes++;                          /* one per store (the round-2 count) */
    data &= mask;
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
static void vm_lfb_store(struct vm *m, uint32_t rel, uint32_t v, int bytes)
{
    if (bytes == 2) vm_lfb_store_lanes(m, rel, (rel & 2u) ? v << 16 : v & 0xffffu, (rel & 2u) ? 0xffff0000u : 0xffffu);
    else vm_lfb_store_lanes(m, rel, v, 0xffffffffu);
}
static uint32_t vm_lfb_load(struct vm *m, uint32_t rel)
{
    uint32_t mode = m->fbi[VR_LFBMODE], x = (rel >> 1) & 0x3ffu, y = (rel >> 11) & 0x3ffu, a0, a1;
    int buffer = (int)((mode >> VD_LFB_READBUF_SHIFT) & 3u);
    /* SST-1 specification 5.20: the read origin is independent of the
     * write pixel pipeline. Word swap precedes read byte swizzling. */
    if (mode & VD_LFB_YORIGIN) y = (((m->fbi[VR_FBIINIT3] >> VD_YORIGIN_SHIFT) & 1023u)-y) & 1023u;
    /* Physical third-color read erratum, original Glide cvg glfb.c. It
     * changes CPU reads only, never drawing, LFB stores or scanout. */
    if (vm_ncol(m)==3u && buffer<2 &&
        (buffer==0 ? m->displayed : (m->displayed+1u)%3u)==2u) x^=32u;
    uint32_t lo = vm_phys(m, buffer, x, y, &a0) ? vm_fb_load16(m, a0) : 0xffffu;
    uint32_t hi = vm_phys(m, buffer, x + 1u, y, &a1) ? vm_fb_load16(m, a1) : 0xffffu;
    uint32_t value = lo | (hi << 16);
    if (mode & (1u << 15)) value = (value << 16) | (value >> 16);
    if (mode & (1u << 16)) value = vm_bswap(value);
    return value;
}
/* Texture space (internal_texture_w, voodoo.cpp:1882-1940): tdata swizzle/
 * swap, the LOD from address bits 17-20 (none above 8), t from bits 9-16, s
 * from bits 2-8 (16-bit texels, two per word) or, for 8-bit texels, four per
 * word at s & ~3 (s from bits 2-8, or 1-8 shifted by two with TMU0's
 * seq_8_downld); round 5: at the LOD's offset in the chip's layout, rows of
 * (wmask >> lod) + 1 texels (write_ptr, voodoo_render.h:359-363), the same
 * layout vm_fetch reads. */
static void vm_tex_store(struct vm *m, uint32_t rel, uint32_t v)
{
    int t = (int)((rel >> 21) & 3u);
    m->tex_writes++;
    if (t >= m->tmus) return;
    uint32_t lodr = m->tmu[t][VR_TLOD], word = rel >> 2, tt = (word >> 7) & 0xffu, lod = (word >> 15) & 15u;
    uint32_t size = (uint32_t)m->tmu_mb[t] << 20;
    if (lod > 8u) return;
    if (lodr & (1u << 25)) v = vm_bswap(v);
    if (lodr & (1u << 26)) v = (v >> 16) | (v << 16);
    struct vm_texlay lay;
    vm_texlay(m, t, &lay);
    int bytes = ((m->tmu[t][VR_TEXTUREMODE] >> 8) & 15u) < 8u ? 1 : 2;
    uint32_t ts = (word << ((bytes == 1 && (m->tmu[0][VR_TEXTUREMODE] >> 31)) ? 2 : 1)) & 0xffu;
    uint32_t at = (lay.lodoffset[lod] + (((uint32_t)bytes * (tt * ((lay.wmask >> lod) + 1u) + ts)) & ~3u)) & (size - 1u);
    for (uint32_t k = 0; k < 4u; k++) m->tex[t][at + k] = (uint8_t)(v >> (8u * k));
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
        case 3: {                                     /* packet_type_3, voodoo_2.cpp:410-512 */
            uint32_t nv = (h >> 6) & 15u, vw = vm_pkt3_vertex(h), code = (h >> 3) & 7u, mask = (h >> 10) & 0xffu;
            m->fbi[VR_SSETUPMODE] = mask | (((h >> 22) & 15u) << 16);
            struct vm_svert sv;
            memset(&sv, 0, sizeof(sv));
            for (uint32_t k = 0; k < nv; k++) {
                uint32_t at = rp + 4u + 4u * k * vw, n = 0;
#define VM_NEXT() vm_word(m, at + 4u * n++)
                sv.x = vm_f(VM_NEXT()); sv.y = vm_f(VM_NEXT());
                if (h & VD_PKT3_PACKED) {
                    if (mask & 3u) {
                        uint32_t c = VM_NEXT();
                        if (mask & 1u) { sv.r = (float)((c >> 16) & 0xffu); sv.g = (float)((c >> 8) & 0xffu); sv.b = (float)(c & 0xffu); }
                        if (mask & 2u) sv.a = (float)(c >> 24);
                    }
                } else {
                    if (mask & 1u) { sv.r = vm_f(VM_NEXT()); sv.g = vm_f(VM_NEXT()); sv.b = vm_f(VM_NEXT()); }
                    if (mask & 2u) sv.a = vm_f(VM_NEXT());
                }
                if (mask & 4u) sv.z = vm_f(VM_NEXT());
                if (mask & 8u) sv.wb = sv.w0 = sv.w1 = vm_f(VM_NEXT());
                if (mask & 16u) sv.w0 = sv.w1 = vm_f(VM_NEXT());
                if (mask & 32u) { sv.s0 = sv.s1 = vm_f(VM_NEXT()); sv.t0 = sv.t1 = vm_f(VM_NEXT()); }
                if (mask & 64u) sv.w1 = vm_f(VM_NEXT());
                if (mask & 128u) { sv.s1 = vm_f(VM_NEXT()); sv.t1 = vm_f(VM_NEXT()); }
#undef VM_NEXT
                vm_setup_add(m, &sv, (code == 1u && k == 0) || (code == 0u && k % 3u == 0), (h >> 22) & 1u);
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
        if (!m->freeze_clock) m->clock += 1;
        if (m->swap_reads && !m->swap_stuck && !--m->swap_reads) m->displayed=m->swap_front;
        m->vretrace = (m->vretrace + 7u) % 700u;
        uint32_t s = VD_FIFOLEVEL | (m->vretrace < 200u ? VD_VRETRACE : 0u) | (m->displayed << 10);
        if (m->swap_reads) s|=1u<<28;
        if (m->hang || m->busy > 0) s |= VD_FBI_BUSY | VD_TMU_BUSY | VD_BUSY;
        if (!m->hang && m->busy > 0) m->busy--;
        return s;
    }
    if (i == VR_VRETRACE) return m->vretrace;
    /* Read-only ribbon/memory straps consumed by the original MapBoard/
     * information code. Programming defaults cannot erase board straps. */
    if (m->sli_cable && m->cvg && i == VR_FBIINIT5) return m->fbi[i] | (1u << 14);
    if (m->sli_cable && !m->cvg && i == VR_FBIINIT1) return m->fbi[i] | (1u << 2);
    if (m->sli_cable && !m->cvg && i == VR_FBIINIT3 && !(vm_enable(m) & VD_FBIINIT23_REMAP))
        return m->fbi[i] | (6u << 8);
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
/* fx-tdfxfin Part 11, struct voodoo_io.lfb: one CPU operand of 1, 2 or 4
 * bytes at any BAR offset in the LFB aperture. The processor issues one
 * bus cycle per dword the operand touches, with the operand's byte enables
 * (Intel SDM Vol. 3A 9.1.1; PCI 2.1 3.2.2): a store reaches the pixel
 * pipeline once per cycle with its lanes, a load returns the lanes of each
 * dword the hardware answers (read swizzle, origin and third-color erratum
 * included, vm_lfb_load). */
static inline uint32_t vm_lfb(void *c, uint32_t at, uint32_t bytes, uint32_t store, uint32_t value)
{
    struct vm *m = c;
    uint32_t result = 0;
    m->lfb_operands++; m->last_lfb_at = at; m->last_lfb_bytes = bytes;
    if (store) vm_cpu_store_check(m);
    for (uint32_t d = at & ~3u; d < at + bytes; d += 4u) {
        uint32_t lanes = 0, data = 0;
        for (uint32_t b = 0; b < 4u; b++) if (d + b >= at && d + b < at + bytes) {
            lanes |= 0xffu << (8u * b);
            data |= ((value >> (8u * (d + b - at))) & 0xffu) << (8u * b);
        }
        bool inside = d >= VD_LFB_ADDR && d < VD_TEX_ADDR;
        m->lfb_cycles++;
        if (store) { if (inside) vm_lfb_store_lanes(m, d - VD_LFB_ADDR, data, lanes); continue; }
        m->reads++;
        uint32_t v = inside ? vm_lfb_load(m, d - VD_LFB_ADDR) : 0xffffffffu;   /* master abort */
        for (uint32_t b = 0; b < 4u; b++) if (lanes & (0xffu << (8u * b)))
            result |= ((v >> (8u * b)) & 0xffu) << (8u * (d + b - at));
    }
    return store ? 0 : result;
}
static uint64_t vm_now(void *c) { struct vm *m = c; return m->freeze_clock ? m->clock : (m->clock += 2); }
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
/* Independent PCI endpoints for fixtures using the real paired owner.
 * Address routing follows original CVG snoop/SST-1 shared-BAR controls. */
struct vm_pair_endpoint { struct vm *master, *slave; unsigned index; };
static inline uint32_t vm_pair_cfg_read(void *ctx,uint32_t at)
{
    struct vm_pair_endpoint *p=ctx;
    return vm_cfg_read(p->index ? p->slave : p->master,at);
}
static inline void vm_pair_cfg_write(void *ctx,uint32_t at,uint32_t value)
{
    struct vm_pair_endpoint *p=ctx;
    vm_cfg_write(p->index ? p->slave : p->master,at,value);
}
static inline uint32_t vm_pair_read(void *ctx,uint32_t at)
{
    struct vm_pair_endpoint *p=ctx;
    unsigned index=p->index;
    if (!p->master->cvg && p->slave->cfg[4]==p->master->cfg[4]) index=(vm_enable(p->master)>>10)&1u;
    return vm_read(index ? p->slave : p->master,at);
}
/* The dies a store at `at` reaches (bit 0 master, bit 1 slave). */
static inline unsigned vm_pair_targets(const struct vm_pair_endpoint *p,uint32_t at)
{
    unsigned mask=1u<<p->index, out=0;
    bool shared=!p->master->cvg && p->slave->cfg[4]==p->master->cfg[4];
    if (shared) mask=3u;
    struct vm *source=p->index ? p->slave : p->master;
    struct vm *other=p->index ? p->master : p->slave;
    bool snooped=p->master->cvg &&
        (vm_enable(other)&0xff800000u)==(source->cfg[4] | (1u<<23));
    if (snooped && (at>=VD_CMDFIFO_ADDR || !vm_direct_reg((at>>2)&255u))) mask=3u;
    for (unsigned i=0;i<2;i++) if (mask & (1u<<i)) {
        struct vm *m=i ? p->slave : p->master;
        if (shared && at<VD_CMDFIFO_ADDR) {
            uint32_t bit=vm_direct_reg((at>>2)&255u) ? VD_INITWR_EN : VD_PCI_FIFOWR_EN;
            if (!(vm_enable(m)&bit)) continue;
        }
        out|=1u<<i;
    }
    return out;
}
static inline void vm_pair_store(void *ctx,uint32_t at,uint32_t value,int half)
{
    struct vm_pair_endpoint *p=ctx;
    unsigned targets=vm_pair_targets(p,at);
    for (unsigned i=0;i<2;i++) if (targets & (1u<<i)) {
        struct vm *m=i ? p->slave : p->master;
        if (half) vm_write16(m,at,value); else vm_write(m,at,value);
    }
}
/* voodoo_io.lfb of one endpoint: loads from the die vm_pair_read selects,
 * stores to every die vm_pair_store reaches. */
static inline uint32_t vm_pair_lfb(void *ctx,uint32_t at,uint32_t bytes,uint32_t store,uint32_t value)
{
    struct vm_pair_endpoint *p=ctx;
    if (!store) {
        unsigned index=p->index;
        if (!p->master->cvg && p->slave->cfg[4]==p->master->cfg[4]) index=(vm_enable(p->master)>>10)&1u;
        return vm_lfb(index ? p->slave : p->master,at,bytes,0u,0u);
    }
    unsigned targets=vm_pair_targets(p,at);
    for (unsigned i=0;i<2;i++) if (targets & (1u<<i)) vm_lfb(i ? p->slave : p->master,at,bytes,1u,value);
    return 0;
}
static inline void vm_pair_write(void *ctx,uint32_t at,uint32_t value) { vm_pair_store(ctx,at,value,0); }
static inline void vm_pair_write16(void *ctx,uint32_t at,uint32_t value) { vm_pair_store(ctx,at,value,1); }
static inline uint64_t vm_pair_now(void *ctx) { return vm_now(((struct vm_pair_endpoint *)ctx)->master); }
static inline void vm_pair_delay(void *ctx,uint32_t us) { vm_delay(((struct vm_pair_endpoint *)ctx)->master,us); }
#endif
