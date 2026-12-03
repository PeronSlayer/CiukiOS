/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 3: host model of the R300/R4xx 3D engine for the CP model
 * of tests/host/radeon_kms_cp_test.c (and the standalone fixture test
 * tests/host/radeon_kms_r300_model_test.c).
 *
 * Purpose: show that a command stream Mesa 21.3.9 r300 produced, after the
 * real r300_cs_parse relocated and accepted it and the CP fetched it from
 * an IB, renders the expected pixels. It is a functional model of the
 * documented pipeline, not a timing or precision model.
 *
 * Primary sources (AMD, read in build/downloads/amd-docs/):
 *  [R3XX] "R3xx 3D Register Reference" rev 1.0 (2008), r3xx.txt: every
 *         register field used below (line numbers given per block);
 *  [R5XX] "R5xx Acceleration" v1.5 (2010), r5xx.txt: packets 6.2.3 (lines
 *         2380-2600), VAP 7.1-7.4 (2805-3500), PVS instruction set
 *         7.5.7-7.5.9 (4059-5250), texture/surface layout 4.1-4.4
 *         (566-716), frame buffer granularity 10.8.5 (7779-7800), the SC
 *         1440 offset (7311-7321). R5xx 1.4 states the VAP/PVS chapters
 *         apply to R3xx; the US of chapter 8 is R5xx-only and NOT used here.
 * Cross-checks only (Mesa is the producer under test, so wherever the
 * AMD documents were silent and Mesa is the only source, the comment says
 * "MESA-ONLY"; such blocks prove consistency with Mesa, not with the chip):
 * Mesa 21.3.9 src/gallium/drivers/r300 (r300_reg.h, r300_emit.c,
 * r300_render.c, r300_state_derived.c, r300_texture_desc.c,
 * compiler/r3xx_vertprog.c, compiler/r300_fragprog_emit.c) and Linux
 * v6.1.100 drivers/gpu/drm/radeon (r300.c, r300_reg.h).
 *
 * What returns -1 (unsupported, named in stats.last_unsupported): lines,
 * line loops and type-2 triangles; PVS_BYPASS; relative addressing, A0,
 * alternate temporaries, predication, dual math ops, flow control in the
 * PVS; texture instructions other than single-level 2D point-sampled LD
 * (8:8:8:8 or 8 texels; wrap, last-texel or border clamp since c21),
 * W output; constant-colour blend factors and DISCARD_SRC_PIXELS (blending
 * itself is modelled since fx-r300 c21), ROPs other than copy,
 * dithering, fog, alpha test/alpha-to-mask, multiwrite, AA; stencil, HiZ,
 * Z compression/fast fill, 13E3 Z, CMASK/ZMASK/HIZ clear packets; colour
 * formats other than ARGB8888, square microtiles, colour endian swaps;
 * user clip planes and vertices with w <= 0 that would need homogeneous
 * clipping; point sprites with per-vertex size or non-ST/STR stuffing;
 * polygon offset; the legacy 3D_DRAW_VBUF/IMMD/INDX and 3D_DRAW_128
 * packets. */
#include "radeon_kms_r300_model.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- registers ([R3XX] addresses; names as there) ------------------------ */
enum {
    VAP_CNTL = 0x2080, VAP_VF_CNTL = 0x2084, VAP_OUT_VTX_FMT_0 = 0x2090, VAP_OUT_VTX_FMT_1 = 0x2094,
    VAP_VPORT_XSCALE = 0x2098, VAP_VPORT_XOFFSET = 0x209c, VAP_VPORT_YSCALE = 0x20a0, VAP_VPORT_YOFFSET = 0x20a4,
    VAP_VPORT_ZSCALE = 0x20a8, VAP_VPORT_ZOFFSET = 0x20ac, VAP_VTE_CNTL = 0x20b0, VAP_VTX_SIZE = 0x20b4,
    VAP_VF_MAX_VTX_INDX = 0x2134, VAP_VF_MIN_VTX_INDX = 0x2138, VAP_CNTL_STATUS = 0x2140,
    VAP_PROG_STREAM_CNTL_0 = 0x2150, VAP_PSC_SGN_NORM_CNTL = 0x21dc, VAP_PROG_STREAM_CNTL_EXT_0 = 0x21e0,
    VAP_PVS_VECTOR_INDX_REG = 0x2200, VAP_PVS_VECTOR_DATA_REG = 0x2204, VAP_PVS_VECTOR_DATA_REG_128 = 0x2208,
    VAP_CLIP_CNTL = 0x221c, VAP_PVS_CODE_CNTL_0 = 0x22d0, VAP_PVS_CONST_CNTL = 0x22d4,
    VAP_PVS_FLOW_CNTL_OPC = 0x22dc,
    GB_ENABLE = 0x4008, GB_MSPOS0 = 0x4010, GB_TILE_CONFIG = 0x4018, GB_AA_CONFIG = 0x4020,
    GA_POINT_S0 = 0x4200, GA_POINT_T0 = 0x4204, GA_POINT_S1 = 0x4208, GA_POINT_T1 = 0x420c,
    GA_POINT_SIZE = 0x421c, GA_COLOR_CONTROL = 0x4278, GA_SOLID_RG = 0x427c, GA_SOLID_BA = 0x4280,
    GA_POLY_MODE = 0x4288, GA_ROUND_MODE = 0x428c, GA_OFFSET = 0x4290,
    SU_POLY_OFFSET_ENABLE = 0x42b4, SU_CULL_MODE = 0x42b8, SU_DEPTH_SCALE = 0x42c0, SU_DEPTH_OFFSET = 0x42c4,
    RS_COUNT = 0x4300, RS_INST_COUNT = 0x4304, RS_IP_0 = 0x4310, RS_INST_0 = 0x4330,
    SC_HYPERZ_EN = 0x43a4, SC_CLIP_0_A = 0x43b0, SC_CLIP_RULE = 0x43d0, SC_SCISSOR0 = 0x43e0, SC_SCISSOR1 = 0x43e4,
    SC_EDGERULE = 0x43a8,
    TX_ENABLE = 0x4104, TX_FILTER0 = 0x4400, TX_FORMAT0 = 0x4480, TX_FORMAT1 = 0x44c0,
    TX_FORMAT2 = 0x4500, TX_OFFSET = 0x4540, TX_BORDER_COLOR = 0x45c0,
    US_CONFIG = 0x4600, US_CODE_OFFSET = 0x4608, US_CODE_ADDR_0 = 0x4610, US_TEX_INST = 0x4620, US_OUT_FMT_0 = 0x46a4,
    R400_US_CODE_BANK = 0x46b8, R400_US_CODE_EXT = 0x46bc,
    US_ALU_RGB_ADDR_0 = 0x46c0, US_ALU_ALPHA_ADDR_0 = 0x47c0, US_ALU_RGB_INST_0 = 0x48c0,
    US_ALU_ALPHA_INST_0 = 0x49c0, FG_FOG_BLEND = 0x4bc0, FG_ALPHA_FUNC = 0x4bd4, FG_DEPTH_SRC = 0x4bd8,
    US_ALU_CONST_R_0 = 0x4c00,
    RB3D_CCTL = 0x4e00, RB3D_BLENDCNTL = 0x4e04, RB3D_ABLENDCNTL = 0x4e08, RB3D_COLOR_CHANNEL_MASK = 0x4e0c, RB3D_ROPCNTL = 0x4e18,
    RB3D_COLOROFFSET0 = 0x4e28, RB3D_COLORPITCH0 = 0x4e38, RB3D_DITHER_CTL = 0x4e50, RB3D_AARESOLVE_CTL = 0x4e88,
    ZB_CNTL = 0x4f00, ZB_ZSTENCILCNTL = 0x4f04, ZB_FORMAT = 0x4f10, ZB_BW_CNTL = 0x4f1c, ZB_DEPTHOFFSET = 0x4f20,
    ZB_DEPTHPITCH = 0x4f24, ZB_DEPTHXY_OFFSET = 0x4f60,
};
/* [R5XX] 6.2.1 summary (lines 1601-1640) and Linux r300d.h 50-57. */
enum {
    PKT3_NOP = 0x10, PKT3_3D_DRAW_VBUF = 0x28, PKT3_3D_DRAW_IMMD = 0x29, PKT3_3D_DRAW_INDX = 0x2a,
    PKT3_3D_LOAD_VBPNTR = 0x2f, PKT3_3D_CLEAR_ZMASK = 0x32, PKT3_INDX_BUFFER = 0x33, PKT3_3D_DRAW_VBUF_2 = 0x34,
    PKT3_3D_DRAW_IMMD_2 = 0x35, PKT3_3D_DRAW_INDX_2 = 0x36, PKT3_3D_CLEAR_HIZ = 0x37, PKT3_3D_CLEAR_CMASK = 0x38,
    PKT3_3D_DRAW_128 = 0x39,
};

/* [R5XX] 7.4.10 (lines 3319-3420): vector memory, R300 offsets: code 0..,
 * constants from 512, UCP from 1024, point state 1030/1031. */
#define VEC_MEM 2048u
#define PVS_CONST_START 512u
#define MAX_VERTICES 65536u
#define TEMPS 128u
#define INPUTS 32u
#define OUTPUTS 32u
#define SC_OFFSET 1440 /* [R5XX] line 7311: "Use 1440/1088 offset for SC" (default mode) */

struct r3d {
    uint32_t reg[0x10000 / 4];
    uint32_t vec[VEC_MEM][4];
    unsigned vec_index, vec_dword;
    struct { uint32_t addr, count, stride; } aos[16];
    unsigned aos_count;
    int pending_indexed;
    uint32_t pending_vf;
    struct r3d_stats st;
    int fail;
    char why[160];
    const struct r3d_mem *mem;
};

struct vtx {
    double clip[4];          /* PVS position output */
    double sx, sy, sz;       /* window coordinates after the VTE */
    double inv_w;            /* 1/W0 for perspective interpolation */
    long long xs, ys;        /* snapped subpixel position */
    float col[4][4];
    float tex[32];
    unsigned outcode;
};

static void unsupported(struct r3d *m, const char *fmt, ...)
{
    if (m->fail) return;
    m->fail = 1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->why, sizeof(m->why), fmt, ap);
    va_end(ap);
}

static uint32_t R(const struct r3d *m, uint32_t reg) { return m->reg[(reg & 0xffffu) >> 2]; }
static float F(const struct r3d *m, uint32_t reg) { float f; uint32_t v = R(m, reg); memcpy(&f, &v, 4); return f; }
static float u2f(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }

struct r3d *r3d_create(void) { return calloc(1, sizeof(struct r3d)); }
void r3d_destroy(struct r3d *m) { free(m); }
void r3d_reset(struct r3d *m) { memset(m, 0, sizeof(*m)); }
uint32_t r3d_reg(const struct r3d *m, uint32_t reg) { return R(m, reg); }
void r3d_get_stats(const struct r3d *m, struct r3d_stats *s) { *s = m->st; }

/* ---- register writes ------------------------------------------------------ */
void r3d_write(struct r3d *m, uint32_t reg, uint32_t value)
{
    if (reg >= 0x10000u) return;
    /* [R3XX] VAP_VPORT_* (4359-4405): each viewport register has two
     * addresses, 0x1d98-0x1dac and 0x2098-0x20ac (Mesa writes the first,
     * as R300_SE_VPORT_*). */
    if (reg >= 0x1d98u && reg <= 0x1dacu) reg += 0x300u;
    m->reg[reg >> 2] = value;
    switch (reg) {
    case VAP_PVS_VECTOR_INDX_REG: /* [R3XX] 4258: OCTWORD_OFFSET 10:0; [R5XX] 7.4.10: resets the dword counter */
        m->vec_index = value & 0x7ffu;
        m->vec_dword = 0;
        break;
    case VAP_PVS_VECTOR_DATA_REG:
    case VAP_PVS_VECTOR_DATA_REG_128:
        /* [R5XX] 7.4.10: each DATA_REG write advances a dword counter; at
         * the fourth the octword index increments. DATA_REG_128 (0x2208) is
         * documented as a 128-bit path "not using the dword counter"; the
         * CP writes it one dword at a time (Mesa OUT_CS_ONE_REG), so the
         * model gathers four dwords per vector for it too (MESA-ONLY: the
         * documents do not say how 32-bit writes to the 128-bit port
         * assemble; Mesa relies on this sequential behaviour). */
        m->vec[m->vec_index % VEC_MEM][m->vec_dword] = value;
        if (++m->vec_dword == 4) {
            m->vec_dword = 0;
            m->vec_index = (m->vec_index + 1) % VEC_MEM;
        }
        break;
    case VAP_VF_CNTL:
        /* [R5XX] 7.4.1: a VF_CNTL register write with a non-zero PRIM_TYPE
         * triggers vertex data through the VAP ports; not modelled. */
        if (value & 0xfu) {
            m->st.unsupported++;
            snprintf(m->st.last_unsupported, sizeof(m->st.last_unsupported),
                     "VAP_VF_CNTL register trigger (port vertex data) 0x%08x", value);
        }
        break;
    default:
        break;
    }
}

/* ---- surfaces ------------------------------------------------------------- */
/* Tiled layout. Documented: macro tiles are 2 KiB, aligned to 2 KiB, stored
 * in row-column order, a macro tile holds 8x8 micro tiles ([R5XX] 4.3, 4.4
 * lines 615-716), micro tiles are 32 bytes ([R3XX] ZB_DEPTHPITCH
 * DEPTHMICROTILE, line 5004), and the X/Y granularity per depth and mode
 * ([R5XX] 10.8.5 table, lines 7779-7800), which the dimensions below match
 * for every macro-tiled row of that table. NOT documented: the shape of a
 * micro tile and the order of micro tiles inside a macro tile ("Micro-Tiles
 * are re-ordered within a Macro-Tile to improve dram locality", [R5XX] 4.3).
 * MESA-ONLY: micro tile shapes from r300_texture_desc.c
 * r300_get_pixel_alignment (32 bpp 4x2, 16 bpp 8x2, 8 bpp 8x4, 64 bpp 2x2,
 * 128 bpp 1x2). MODEL ASSUMPTION: row-column order of micro tiles inside a
 * macro tile and of pixels inside a micro tile. The assumption changes only
 * where in the buffer a pixel lands, never which pixels are written: the
 * mapping is a bijection on a surface whose size is a multiple of the macro
 * tile, and every read-back in the tests goes through the same function. */
static long long surface_offset(unsigned bpp, unsigned pitch_px, int macro, int micro, unsigned x, unsigned y)
{
    if (!pitch_px || !bpp) return -1;
    if (!macro && !micro) return (long long)y * pitch_px * bpp + (long long)x * bpp;
    unsigned mw, mh;
    if (micro) {
        switch (bpp) {
        case 1: mw = 8; mh = 4; break;
        case 2: mw = 8; mh = 2; break;
        case 4: mw = 4; mh = 2; break;
        case 8: mw = 2; mh = 2; break;
        case 16: mw = 1; mh = 2; break;
        default: return -1;
        }
    } else {
        mw = 32u / bpp; /* a 32-byte micro tile of one row */
        mh = 1;
    }
    if (!macro) {
        if (pitch_px % mw) return -1;
        unsigned per_row = pitch_px / mw;
        return ((long long)(y / mh) * per_row + x / mw) * 32 + ((y % mh) * mw + x % mw) * bpp;
    }
    unsigned MW = 8 * mw, MH = 8 * mh;
    if (pitch_px % MW) return -1;
    unsigned per_row = pitch_px / MW;
    unsigned ix = x % MW, iy = y % MH;
    long long tile = (long long)(y / MH) * per_row + x / MW;
    unsigned micro_index = (iy / mh) * 8 + ix / mw;
    return tile * 2048 + micro_index * 32 + ((iy % mh) * mw + ix % mw) * bpp;
}

/* [R3XX] RB3D_COLORPITCH (584-641): COLORPITCH 13:1 (pixels, multiples of
 * 2), COLORTILE 16, COLORMICROTILE 18:17, COLORENDIAN 20:19, COLORFORMAT
 * 24:21 (6 = ARGB8888). */
long long r3d_color_offset(uint32_t pitch, unsigned x, unsigned y)
{
    unsigned format = (pitch >> 21) & 0xf, micro = (pitch >> 17) & 3;
    if (format != 6 || micro > 1) return -1;
    return surface_offset(4, pitch & 0x3ffeu, (pitch >> 16) & 1, (int)micro, x, y);
}

/* [R3XX] ZB_DEPTHPITCH (4994-5020): DEPTHPITCH 13:2 (multiples of 4
 * pixels), DEPTHMACROTILE 16, DEPTHMICROTILE 18:17; ZB_FORMAT (5038):
 * 0 = 16-bit Z, 2 = 24-bit Z with 8-bit stencil. */
long long r3d_depth_offset(uint32_t zb_format, uint32_t pitch, unsigned x, unsigned y)
{
    unsigned format = zb_format & 0xf, micro = (pitch >> 17) & 3;
    if ((format != 0 && format != 2) || micro > 1) return -1;
    return surface_offset(format == 2 ? 4 : 2, pitch & 0x3ffcu, (pitch >> 16) & 1, (int)micro, x, y);
}

static void *mem_at(struct r3d *m, const struct r3d_mem *mem, uint64_t addr, size_t bytes)
{
    void *p = mem && mem->gpu_ptr ? mem->gpu_ptr(mem->ctx, addr, bytes) : NULL;
    if (!p) m->st.unmapped++;
    return p;
}

int r3d_read_color(const struct r3d *m, const struct r3d_mem *mem, unsigned x, unsigned y, uint32_t *value)
{
    long long off = r3d_color_offset(R(m, RB3D_COLORPITCH0), x, y);
    if (off < 0 || !mem || !mem->gpu_ptr) return -1;
    void *p = mem->gpu_ptr(mem->ctx, (uint64_t)(R(m, RB3D_COLOROFFSET0) & ~31u) + (uint64_t)off, 4);
    if (!p) return -1;
    memcpy(value, p, 4);
    return 0;
}

int r3d_read_depth(const struct r3d *m, const struct r3d_mem *mem, unsigned x, unsigned y, uint32_t *value)
{
    uint32_t format = R(m, ZB_FORMAT) & 0xf;
    long long off = r3d_depth_offset(format, R(m, ZB_DEPTHPITCH), x, y);
    if (off < 0 || !mem || !mem->gpu_ptr) return -1;
    void *p = mem->gpu_ptr(mem->ctx, (uint64_t)(R(m, ZB_DEPTHOFFSET) & ~31u) + (uint64_t)off, format == 2 ? 4 : 2);
    if (!p) return -1;
    if (format == 2) memcpy(value, p, 4);
    else { uint16_t h; memcpy(&h, p, 2); *value = h; }
    return 0;
}

/* ---- blending (fx-r300 c21) -------------------------------------------------- */
/* [R3XX] RB3D_BLENDCNTL SRCBLEND/DESTBLEND (21:16, 29:24): the D3D codes
 * 1-13 and the GL codes 32-42 name the same factors; the constant-colour
 * codes 43-46 and the reserved codes are refused (-1). */
enum { BF_ZERO, BF_ONE, BF_SRC_COLOR, BF_INV_SRC_COLOR, BF_SRC_ALPHA, BF_INV_SRC_ALPHA, BF_DST_ALPHA,
       BF_INV_DST_ALPHA, BF_DST_COLOR, BF_INV_DST_COLOR, BF_SRC_ALPHA_SAT, BF_BOTH_SRC_ALPHA, BF_BOTH_INV_SRC_ALPHA };
static int blend_factor_id(unsigned code)
{
    static const signed char d3d[14] = {-1, BF_ZERO, BF_ONE, BF_SRC_COLOR, BF_INV_SRC_COLOR, BF_SRC_ALPHA,
        BF_INV_SRC_ALPHA, BF_DST_ALPHA, BF_INV_DST_ALPHA, BF_DST_COLOR, BF_INV_DST_COLOR, BF_SRC_ALPHA_SAT,
        BF_BOTH_SRC_ALPHA, BF_BOTH_INV_SRC_ALPHA};
    static const signed char gl[11] = {BF_ZERO, BF_ONE, BF_SRC_COLOR, BF_INV_SRC_COLOR, BF_DST_COLOR,
        BF_INV_DST_COLOR, BF_SRC_ALPHA, BF_INV_SRC_ALPHA, BF_DST_ALPHA, BF_INV_DST_ALPHA, BF_SRC_ALPHA_SAT};
    if (code < 14) return d3d[code];
    if (code >= 32 && code <= 42) return gl[code - 32];
    return -1;
}
/* The factor for channel c (0..2 colour, 3 alpha) of the source (src) or
 * destination (dst) term. D3D_BOTHSRCALPHA: source factor As, destination
 * factor 1-As; BOTHINVSRCALPHA the reverse (D3D9 D3DBLEND_BOTHSRCALPHA). */
static float blend_factor(int id, int c, int dest_term, const float *src, const float *dst)
{
    switch (id) {
    case BF_ZERO: return 0;
    case BF_ONE: return 1;
    case BF_SRC_COLOR: return src[c];
    case BF_INV_SRC_COLOR: return 1 - src[c];
    case BF_SRC_ALPHA: return src[3];
    case BF_INV_SRC_ALPHA: return 1 - src[3];
    case BF_DST_ALPHA: return dst[3];
    case BF_INV_DST_ALPHA: return 1 - dst[3];
    case BF_DST_COLOR: return dst[c];
    case BF_INV_DST_COLOR: return 1 - dst[c];
    case BF_SRC_ALPHA_SAT: { float f = src[3] < 1 - dst[3] ? src[3] : 1 - dst[3]; return c == 3 ? 1 : f; }
    case BF_BOTH_SRC_ALPHA: return dest_term ? 1 - src[3] : src[3];
    default: return dest_term ? src[3] : 1 - src[3];               /* BF_BOTH_INV_SRC_ALPHA */
    }
}
/* src/dst: channels in pixel byte order (0 blue, 1 green, 2 red, 3 alpha)
 * as unit floats; COMB_FCN (14:12): 0 add+clamp, 1 add, 2 src-dst+clamp,
 * 3 src-dst, 4 min, 5 max (factors forced to one), 6 dst-src+clamp,
 * 7 dst-src. The unclamped results are clamped to the unorm8 store. */
static void blend(const struct r3d *m, const float *src, const float *dst, float *out)
{
    for (int c = 0; c < 4; c++) {
        uint32_t b = R(m, c == 3 && (R(m, RB3D_BLENDCNTL) & 2u) ? RB3D_ABLENDCNTL : RB3D_BLENDCNTL);
        unsigned fcn = (b >> 12) & 7;
        float s = src[c] * blend_factor(blend_factor_id((b >> 16) & 0x3f), c, 0, src, dst);
        float d = dst[c] * blend_factor(blend_factor_id((b >> 24) & 0x3f), c, 1, src, dst);
        float v;
        switch (fcn) {
        case 0: case 1: v = s + d; break;
        case 2: case 3: v = s - d; break;
        case 4: v = src[c] < dst[c] ? src[c] : dst[c]; break;
        case 5: v = src[c] > dst[c] ? src[c] : dst[c]; break;
        default: v = d - s; break;
        }
        out[c] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

/* ---- state checks ---------------------------------------------------------- */
/* Everything the model does not implement, checked before a draw so that a
 * refused draw writes nothing. */
static int check_state(struct r3d *m)
{
    if (R(m, VAP_CNTL_STATUS) & (1u << 8)) unsupported(m, "VAP_CNTL_STATUS.PVS_BYPASS");          /* [R3XX] 3780 */
    if (R(m, VAP_CNTL_STATUS) & 3u) unsupported(m, "VAP_CNTL_STATUS.VC_SWAP");
    if (R(m, VAP_CLIP_CNTL) & 0x3fu) unsupported(m, "user clip planes (VAP_CLIP_CNTL.UCP_ENA)");     /* [R3XX] 3718 */
    if (R(m, VAP_PVS_FLOW_CNTL_OPC)) unsupported(m, "PVS flow control (VAP_PVS_FLOW_CNTL_OPC)");
    if (R(m, GB_AA_CONFIG) & 1u) unsupported(m, "antialiasing (GB_AA_CONFIG.AA_ENABLE)");          /* [R3XX] 1224 */
    if (R(m, GB_ENABLE) & 6u) unsupported(m, "line/triangle texture stuffing (GB_ENABLE)");       /* [R3XX] 1243 */
    if (R(m, GA_POLY_MODE) & 3u) unsupported(m, "GA_POLY_MODE");
    if (R(m, SU_POLY_OFFSET_ENABLE) & 7u) unsupported(m, "polygon offset");
    if (R(m, SC_HYPERZ_EN) & 1u) unsupported(m, "SC_HYPERZ_EN.HZ_EN");
    if (R(m, RS_INST_COUNT) & (1u << 4)) unsupported(m, "RS_INST_COUNT.W_EN");                    /* [R3XX] 1649 */
    if (R(m, FG_ALPHA_FUNC) & ((1u << 11) | (1u << 16) | (1u << 20)))
        unsupported(m, "alpha test / alpha-to-mask / dither (FG_ALPHA_FUNC)");                    /* [R3XX] 778 */
    if (R(m, FG_FOG_BLEND) & 1u) unsupported(m, "fog (FG_FOG_BLEND.ENABLE)");
    if (R(m, FG_DEPTH_SRC) & 1u) unsupported(m, "depth from the shader (FG_DEPTH_SRC)");
    if (R(m, RB3D_CCTL) & (3u << 5)) unsupported(m, "RB3D_CCTL.NUM_MULTIWRITES");                  /* [R3XX] 519 */
    /* fx-r300 c21 (design 21.33): blending, [R3XX] RB3D_BLENDCNTL (301-420)
     * and RB3D_ABLENDCNTL (122-160). The constant-colour factors
     * (RB3D_CONSTANT_COLOR) and DISCARD_SRC_PIXELS are not modelled. */
    if (R(m, RB3D_BLENDCNTL) & 1u) {
        if ((R(m, RB3D_BLENDCNTL) >> 3) & 7u)
            unsupported(m, "RB3D_BLENDCNTL.DISCARD_SRC_PIXELS %u", (R(m, RB3D_BLENDCNTL) >> 3) & 7u);
        for (int k = 0; k < 2; k++) {
            uint32_t b = R(m, k && (R(m, RB3D_BLENDCNTL) & 2u) ? RB3D_ABLENDCNTL : RB3D_BLENDCNTL);
            for (int f = 0; f < 2; f++)
                if (blend_factor_id((b >> (16 + 8 * f)) & 0x3f) < 0)
                    unsupported(m, "blend factor %u", (b >> (16 + 8 * f)) & 0x3f);
        }
    }
    if ((R(m, RB3D_ROPCNTL) & (1u << 2)) && ((R(m, RB3D_ROPCNTL) >> 8) & 0xf) != 0xc)
        unsupported(m, "RB3D_ROPCNTL ROP 0x%x", (R(m, RB3D_ROPCNTL) >> 8) & 0xf);                  /* [R3XX] 757 */
    if (R(m, RB3D_DITHER_CTL)) unsupported(m, "RB3D_DITHER_CTL");
    if (R(m, RB3D_AARESOLVE_CTL)) unsupported(m, "RB3D_AARESOLVE_CTL");
    uint32_t pitch = R(m, RB3D_COLORPITCH0);
    if (((pitch >> 21) & 0xf) != 6) unsupported(m, "colour format %u (only ARGB8888)", (pitch >> 21) & 0xf);
    if (((pitch >> 17) & 3) > 1) unsupported(m, "square/reserved colour microtiling");
    if ((pitch >> 19) & 3) unsupported(m, "colour endian swap");
    if (r3d_color_offset(pitch, 0, 0) < 0) unsupported(m, "colour pitch %u not a multiple of the tile", pitch & 0x3ffe);
    uint32_t zb = R(m, ZB_CNTL);                                                                    /* [R3XX] 4928 */
    if (zb & 1u) unsupported(m, "stencil (ZB_CNTL.STENCIL_ENABLE)");
    if (zb & 2u) {
        uint32_t format = R(m, ZB_FORMAT) & 0xf;
        if (format != 0 && format != 2) unsupported(m, "ZB_FORMAT %u", format);
        if (R(m, ZB_BW_CNTL) & 0x3fu) unsupported(m, "HiZ/Z compression/fast fill (ZB_BW_CNTL 0x%x)", R(m, ZB_BW_CNTL));
        if (R(m, ZB_DEPTHXY_OFFSET)) unsupported(m, "ZB_DEPTHXY_OFFSET");
        if (r3d_depth_offset(format, R(m, ZB_DEPTHPITCH), 0, 0) < 0) unsupported(m, "depth pitch/tiling");
    }
    /* US: [R3XX] US_CONFIG (3516): NLEVEL 2:0, FIRST_TEX 3. */
    if (R(m, US_CONFIG) & 7u) unsupported(m, "US indirection levels (US_CONFIG.NLEVEL %u)", R(m, US_CONFIG) & 7u);
    /* fx-r300 round 6, R4xx: the extended fragment shader registers Mesa
     * 21.3.9 writes on is_r400 chips (r300_fs.c 331-336, 347-349, 388-391;
     * Mesa r300_reg.h 2153-2172: US_CODE_BANK bank 3:0, R390_MODE_ENABLE 4;
     * US_CODE_EXT the MSBs of the ALU offsets/sizes). Bank 0 without R390
     * mode and a zero extension address the R300 instruction store the
     * model runs; R390 mode (more than 64 ALU instructions) is not modelled. */
    if (R(m, R400_US_CODE_BANK) & 0x1fu) unsupported(m, "R400 US code bank/R390 mode (US_CODE_BANK 0x%x)",
                                                     R(m, R400_US_CODE_BANK));
    if (R(m, R400_US_CODE_EXT)) unsupported(m, "R400 US_CODE_EXT 0x%x", R(m, R400_US_CODE_EXT));
    uint32_t out = R(m, US_OUT_FMT_0);                                                              /* [R3XX] 3547 */
    if ((out & 0x1f) != 0 && (out & 0x1f) != 15) unsupported(m, "US_OUT_FMT_0 format %u", out & 0x1f);
    if ((out >> 16) & 0xf) unsupported(m, "US_OUT_FMT_0.OUT_SIGN");
    return m->fail ? -1 : 0;
}

/* ---- vertex fetch (PSC) ---------------------------------------------------- */
/* [R3XX] VAP_PROG_STREAM_CNTL (3962-4031), _EXT (4032-4066),
 * VAP_PSC_SGN_NORM_CNTL (4067-4098); [R5XX] 7.4.7 (3274-3303). */
static float fixed_to_float(struct r3d *m, unsigned e, uint32_t raw, unsigned bits, int sgn, int norm)
{
    double v;
    if (sgn) {
        int32_t s = (int32_t)(raw << (32 - bits)) >> (32 - bits);
        if (!norm) return (float)s;
        unsigned method = (R(m, VAP_PSC_SGN_NORM_CNTL) >> (2 * e)) & 3;
        double max = (double)((1u << (bits - 1)) - 1);
        if (method == 2) v = (2.0 * s + 1.0) / (double)((1u << bits) - 1);
        else {
            v = s / max;
            if (method == 1 && v < -1.0) v = -1.0;
        }
        return (float)v;
    }
    raw &= bits == 32 ? 0xffffffffu : (1u << bits) - 1;
    if (!norm) return (float)raw;
    return (float)(raw / (double)((1u << bits) - 1));
}

static int psc(struct r3d *m, const uint32_t *dw, unsigned ndw, float in[INPUTS][4])
{
    unsigned pos = 0;
    for (unsigned e = 0; e < 16; e++) {
        uint32_t c = (R(m, VAP_PROG_STREAM_CNTL_0 + 4 * (e / 2)) >> (16 * (e & 1))) & 0xffffu;
        uint32_t x = (R(m, VAP_PROG_STREAM_CNTL_EXT_0 + 4 * (e / 2)) >> (16 * (e & 1))) & 0xffffu;
        unsigned type = c & 0xf, skip = (c >> 4) & 0xf, dst = (c >> 8) & 0x1f, last = (c >> 13) & 1;
        int sgn = (c >> 14) & 1, norm = (c >> 15) & 1;
        float v[4] = {0.0f, 0.0f, 0.0f, 1.0f}; /* missing float components: (0,0,0,1) — not documented;
                                                  Mesa programs the EXT swizzle explicitly (r300_state.c
                                                  r300_vertex_psc), so the default does not matter there */
        unsigned size;
        switch (type) {
        case 0: case 1: case 2: case 3:
            size = type + 1;
            if (pos + size > ndw) { unsupported(m, "vertex shorter than its PSC elements"); return -1; }
            for (unsigned i = 0; i < size; i++) v[i] = u2f(dw[pos + i]);
            break;
        case 4: case 5: {
            size = 1;
            if (pos + 1 > ndw) { unsupported(m, "vertex shorter than its PSC elements"); return -1; }
            uint32_t d = dw[pos];
            for (unsigned i = 0; i < 4; i++) v[i] = fixed_to_float(m, e, (d >> (8 * i)) & 0xff, 8, sgn, norm);
            if (type == 5) { float t = v[0]; v[0] = v[2]; v[2] = t; } /* D3DCOLOR: X<->Z */
            break;
        }
        case 6: case 7:
            size = type == 6 ? 1 : 2;
            if (pos + size > ndw) { unsupported(m, "vertex shorter than its PSC elements"); return -1; }
            v[0] = fixed_to_float(m, e, dw[pos] & 0xffff, 16, sgn, norm);
            v[1] = fixed_to_float(m, e, dw[pos] >> 16, 16, sgn, norm);
            if (type == 7) {
                v[2] = fixed_to_float(m, e, dw[pos + 1] & 0xffff, 16, sgn, norm);
                v[3] = fixed_to_float(m, e, dw[pos + 1] >> 16, 16, sgn, norm);
            }
            break;
        default:
            unsupported(m, "PSC data type %u", type);
            return -1;
        }
        for (unsigned i = 0; i < 4; i++) {
            unsigned sel = (x >> (3 * i)) & 7;
            if (!((x >> (12 + i)) & 1)) continue;
            float value;
            if (sel < 4) value = v[sel];
            else if (sel == 4) value = 0.0f;
            else if (sel == 5) value = 1.0f;
            else { unsupported(m, "PSC swizzle select %u", sel); return -1; }
            in[dst][i] = value;
        }
        pos += size + skip;
        if (last) return 0;
    }
    return 0;
}

/* ---- PVS ------------------------------------------------------------------ */
/* [R5XX] 7.5.9 (4935-5248): instruction = opcode/destination dword + three
 * source dwords; 7.5.7 vector and 7.5.8 scalar semantics (4059-4934). */
struct pvs { float in[INPUTS][4], tmp[TEMPS][4], out[OUTPUTS][4]; };

static int pvs_src(struct r3d *m, struct pvs *p, uint32_t s, float v[4])
{
    unsigned type = s & 3, offset = (s >> 5) & 0xff;
    unsigned mode = (((s >> 31) & 1) << 1) | ((s >> 4) & 1);
    if (mode) { unsupported(m, "PVS relative addressing"); return -1; }
    const float *src;
    float c[4];
    switch (type) {
    case 0: src = offset < TEMPS ? p->tmp[offset] : NULL; break;
    case 1: src = offset < INPUTS ? p->in[offset] : NULL; break;
    case 2: {
        unsigned base = R(m, VAP_PVS_CONST_CNTL) & 0xff; /* [R3XX] 4130: PVS_CONST_BASE_OFFSET */
        unsigned index = (PVS_CONST_START + base + offset) % VEC_MEM;
        memcpy(c, m->vec[index], sizeof(c));
        src = c;
        break;
    }
    default: unsupported(m, "PVS alternate temporary source"); return -1;
    }
    if (!src) { unsupported(m, "PVS source offset %u out of range", offset); return -1; }
    for (unsigned i = 0; i < 4; i++) {
        unsigned sel = (s >> (13 + 3 * i)) & 7;
        float x;
        if (sel < 4) x = src[sel];
        else if (sel == 4) x = 0.0f;
        else if (sel == 5) x = 1.0f;
        else { unsupported(m, "PVS swizzle select %u", sel); return -1; }
        if ((s >> 3) & 1) x = fabsf(x);
        if ((s >> (25 + i)) & 1) x = -x;
        v[i] = x;
    }
    return 0;
}

static int pvs_run(struct r3d *m, struct pvs *p)
{
    uint32_t cntl = R(m, VAP_PVS_CODE_CNTL_0);           /* [R3XX] 4099: FIRST 9:0, LAST 29:20 */
    unsigned first = cntl & 0x3ff, last = (cntl >> 20) & 0x3ff;
    if (last < first || last >= PVS_CONST_START) { unsupported(m, "PVS code range %u..%u", first, last); return -1; }
    for (unsigned pc = first; pc <= last; pc++) {
        const uint32_t *ins = m->vec[pc];
        uint32_t d = ins[0];
        unsigned op = d & 0x3f, math = (d >> 6) & 1, macro = (d >> 7) & 1, type = (d >> 8) & 0xf;
        unsigned mode = (((d >> 12) & 1) << 1) | ((d >> 31) & 1);
        unsigned offset = (d >> 13) & 0x7f, we = (d >> 20) & 0xf;
        if (mode) { unsupported(m, "PVS relative destination"); return -1; }
        if (d & (1u << 26)) { unsupported(m, "PVS predication"); return -1; }
        if (d & (1u << 28)) { unsupported(m, "PVS dual math op"); return -1; }
        float a[4], b[4], c[4], r[4];
        if (pvs_src(m, p, ins[1], a) || pvs_src(m, p, ins[2], b) || pvs_src(m, p, ins[3], c)) return -1;
        if (macro) {
            /* [R5XX] 4990-5000: MACRO set -> opcode 0 = 2-clock MAD, 1 = 2-clock MULX2_ADD. */
            if (math || op > 1) { unsupported(m, "PVS macro op %u", op); return -1; }
            op = op ? 11 : 4;
        }
        if (!math) {
            switch (op) {
            case 0: continue;                                                        /* VECTOR_NO_OP */
            case 1: r[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];       /* VE_DOT_PRODUCT */
                    r[1] = r[2] = r[3] = r[0]; break;
            case 2: for (int i = 0; i < 4; i++) r[i] = a[i] * b[i]; break;           /* VE_MULTIPLY */
            case 3: for (int i = 0; i < 4; i++) r[i] = a[i] + b[i]; break;           /* VE_ADD */
            case 4: for (int i = 0; i < 4; i++) r[i] = a[i] * b[i] + c[i]; break;    /* VE_MULTIPLY_ADD */
            case 5: r[0] = 1.0f; r[1] = a[1] * b[1]; r[2] = a[2]; r[3] = b[3]; break; /* VE_DISTANCE_VECTOR */
            case 6: for (int i = 0; i < 4; i++) r[i] = a[i] - floorf(a[i]); break;   /* VE_FRACTION */
            case 7: for (int i = 0; i < 4; i++) r[i] = a[i] > b[i] ? a[i] : b[i]; break; /* VE_MAXIMUM */
            case 8: for (int i = 0; i < 4; i++) r[i] = a[i] < b[i] ? a[i] : b[i]; break; /* VE_MINIMUM */
            case 9: for (int i = 0; i < 4; i++) r[i] = a[i] >= b[i] ? 1.0f : 0.0f; break; /* VE_SET_GREATER_THAN_EQUAL */
            case 10: for (int i = 0; i < 4; i++) r[i] = a[i] < b[i] ? 1.0f : 0.0f; break; /* VE_SET_LESS_THAN */
            case 11: for (int i = 0; i < 4; i++) r[i] = 2.0f * (a[i] * b[i]) + c[i]; break; /* VE_MULTIPLYX2_ADD */
            case 12: {                                                                /* VE_MULTIPLY_CLAMP */
                float t = c[3] < a[3] * b[3] ? c[3] : c[0] >= a[0] * b[0] ? c[0] : a[0] * b[0];
                r[0] = r[1] = r[2] = r[3] = t;
                break;
            }
            default: unsupported(m, "PVS vector opcode %u", op); return -1;
            }
        } else {
            /* Scalar ops read IN_A.W (IN_C.W for powers, IN_B.W for clamps). */
            float x = a[3], t;
            switch (op) {
            case 0: continue;                                                        /* MATH_NO_OP */
            case 1: r[0] = exp2f(floorf(x)); r[1] = x > 128.0f ? 0.0f : x - floorf(x); /* ME_EXP_BASE2_DX */
                    r[2] = exp2f(x); r[3] = 1.0f; goto write;
            case 2:                                                                  /* ME_LOG_BASE2_DX */
                if (x == 0.0f) { r[0] = r[2] = -3.402823466e38f; r[1] = r[3] = 1.0f; }
                else {
                    int e;
                    float mant = frexpf(fabsf(x), &e);
                    r[0] = (float)(e - 1); r[1] = mant * 2.0f; r[2] = log2f(fabsf(x)); r[3] = 1.0f;
                }
                goto write;
            case 3: t = expf(x); break;                                              /* ME_EXP_BASEE_FF */
            case 5: t = x < 0.0f ? -powf(fabsf(x), b[3]) : powf(x, b[3]); break;     /* ME_POWER_FUNC_FF */
            case 6: t = x == 0.0f ? 3.402823466e38f : 1.0f / x; break;               /* ME_RECIP_DX */
            case 7: t = x == 0.0f ? 0.0f : 1.0f / x; break;                          /* ME_RECIP_FF */
            case 8: t = x == 0.0f ? 3.402823466e38f : 1.0f / sqrtf(fabsf(x)); break; /* ME_RECIP_SQRT_DX */
            case 9: t = x == 0.0f ? 0.0f : 1.0f / sqrtf(fabsf(x)); break;            /* ME_RECIP_SQRT_FF */
            case 10: t = a[3] * b[3]; break;                                         /* ME_MULTIPLY */
            case 11: t = exp2f(x); break;                                            /* ME_EXP_BASE2_FULL_DX */
            case 12: t = x == 0.0f ? -3.402823466e38f : log2f(fabsf(x)); break;      /* ME_LOG_BASE2_FULL_DX */
            case 16: t = sinf(x); break;                                             /* ME_SIN */
            case 17: t = cosf(x); break;                                             /* ME_COS */
            default: unsupported(m, "PVS math opcode %u", op); return -1;
            }
            r[0] = r[1] = r[2] = r[3] = t;
        }
    write:
        if ((math && ((d >> 25) & 1)) || (!math && ((d >> 24) & 1)))
            for (int i = 0; i < 4; i++) r[i] = r[i] < 0.0f ? 0.0f : r[i] > 1.0f ? 1.0f : r[i];
        float *dst;
        switch (type) {
        case 0: dst = offset < TEMPS ? p->tmp[offset] : NULL; break;
        case 2: dst = offset < OUTPUTS ? p->out[offset] : NULL; break;
        case 3: dst = offset < OUTPUTS ? p->out[offset] : NULL; r[1] = r[2] = r[3] = r[0]; break; /* OUT_REPL_X */
        default: unsupported(m, "PVS destination type %u", type); return -1;
        }
        if (!dst) { unsupported(m, "PVS destination offset %u", offset); return -1; }
        for (int i = 0; i < 4; i++) if ((we >> i) & 1) dst[i] = r[i];
    }
    return 0;
}

/* ---- vertex processing ----------------------------------------------------- */
static int subpixels(const struct r3d *m) { return (R(m, GB_TILE_CONFIG) >> 16) & 1 ? 16 : 12; } /* [R3XX] 1573 */

static long long snap(const struct r3d *m, double v, int axis)
{
    /* [R3XX] GA_ROUND_MODE (1147): GEOMETRY_ROUND trunc/nearest; GA_OFFSET
     * (1056): S15 subpixel offsets. */
    double s = v * subpixels(m);
    long long q = (R(m, GA_ROUND_MODE) & 3) == 1 ? (long long)floor(s + 0.5) : (long long)floor(s);
    int16_t off = (int16_t)(axis ? R(m, GA_OFFSET) >> 16 : R(m, GA_OFFSET) & 0xffff);
    return q + off;
}

static float clamp_color(const struct r3d *m, float v, int alpha)
{
    /* [R3XX] GA_ROUND_MODE RGB_CLAMP / ALPHA_CLAMP: [0,1] or [-7.9999,7.9999]. */
    int wide = (R(m, GA_ROUND_MODE) >> (alpha ? 5 : 4)) & 1;
    float lo = wide ? -7.9999f : 0.0f, hi = wide ? 7.9999f : 1.0f;
    return v < lo ? lo : v > hi ? hi : v;
}

static int process_vertex(struct r3d *m, const uint32_t *dw, unsigned ndw, struct vtx *v)
{
    struct pvs p;
    memset(&p, 0, sizeof(p));
    if (psc(m, dw, ndw, p.in) || pvs_run(m, &p)) return -1;
    memset(v, 0, sizeof(*v));
    /* [R5XX] 7.4.5 (3227-3263): output memory packing — position at 0,
     * point size next, colours 0-3, textures 0-7, as present in
     * VAP_OUT_VTX_FMT_0/1 ([R3XX] 3851-3925). */
    uint32_t f0 = R(m, VAP_OUT_VTX_FMT_0), f1 = R(m, VAP_OUT_VTX_FMT_1);
    unsigned loc = 0;
    if (!(f0 & 1)) { unsupported(m, "VAP_OUT_VTX_FMT_0 without position"); return -1; }
    for (int i = 0; i < 4; i++) v->clip[i] = p.out[loc][i];
    loc++;
    if (f0 & (1u << 16)) { unsupported(m, "per-vertex point size"); return -1; }
    unsigned ncol = 0, ntex = 0;
    for (unsigned c = 0; c < 4; c++)
        if (f0 & (2u << c)) {
            if (loc >= OUTPUTS) { unsupported(m, "too many outputs"); return -1; }
            for (int i = 0; i < 4; i++) v->col[ncol][i] = clamp_color(m, p.out[loc][i], i == 3);
            ncol++;
            loc++;
        }
    for (unsigned t = 0; t < 8; t++) {
        unsigned comps = (f1 >> (3 * t)) & 7;
        if (!comps) continue;
        if (comps > 4 || loc >= OUTPUTS) { unsupported(m, "texture output %u", t); return -1; }
        for (unsigned i = 0; i < comps && ntex < 32; i++) v->tex[ntex++] = p.out[loc][i];
        loc++;
    }
    /* Clip codes ([R3XX] VAP_CNTL DX_CLIP_SPACE_DEF 22, VAP_CLIP_CNTL
     * CLIP_DISABLE 16). */
    double x = v->clip[0], y = v->clip[1], z = v->clip[2], w = v->clip[3];
    if (!(R(m, VAP_CLIP_CNTL) & (1u << 16))) {
        double zmin = (R(m, VAP_CNTL) >> 22) & 1 ? 0.0 : -w;
        v->outcode = (x < -w) | (x > w) << 1 | (y < -w) << 2 | (y > w) << 3 | (z < zmin) << 4 | (z > w) << 5 |
                     (w <= 0.0) << 6;
    }
    /* VTE ([R3XX] VAP_VTE_CNTL 4406-4431): divide by W0 where the *_FMT bits
     * say the data is not divided yet, then scale/offset where enabled
     * ([R5XX] 7.1: "the VTE performs the perspective divide and viewport
     * transformation"; the order divide-then-viewport is the only one under
     * which a per-viewport offset is meaningful). VTX_W0_FMT set: the W0
     * field is W, else it is 1/W. */
    uint32_t vte = R(m, VAP_VTE_CNTL);
    double inv_w = (vte >> 10) & 1 ? (w != 0.0 ? 1.0 / w : 0.0) : w;
    if (!((vte >> 8) & 1)) { x *= inv_w; y *= inv_w; }
    if (!((vte >> 9) & 1)) z *= inv_w;
    if (vte & 1) x *= F(m, VAP_VPORT_XSCALE);
    if (vte & 2) x += F(m, VAP_VPORT_XOFFSET);
    if (vte & 4) y *= F(m, VAP_VPORT_YSCALE);
    if (vte & 8) y += F(m, VAP_VPORT_YOFFSET);
    if (vte & 16) z *= F(m, VAP_VPORT_ZSCALE);
    if (vte & 32) z += F(m, VAP_VPORT_ZOFFSET);
    v->sx = x; v->sy = y; v->sz = z; v->inv_w = inv_w;
    v->xs = snap(m, x, 0);
    v->ys = snap(m, y, 1);
    return 0;
}

/* ---- fragment pipeline ----------------------------------------------------- */
struct prim {
    const struct vtx *v[3];
    unsigned prov;
    long long area;      /* doubled signed area in subpixels² (triangles), 0 for points */
    int zclip;           /* interpolate clip-space z and discard outside the view volume */
};

/* [R3XX] US_ALU_CONST_* (3673-3717): S16E7. MESA-ONLY: the exponent bias of
 * 63 (r300_emit.c pack_float24); the document gives the field widths only. */
static float s16e7(uint32_t v)
{
    v &= 0xffffffu;
    if (!v) return 0.0f;
    float f = ldexpf(1.0f + (float)(v & 0xffff) / 65536.0f, (int)((v >> 16) & 0x7f) - 63);
    return (v >> 23) & 1 ? -f : f;
}

static void us_operand(const struct r3d *m, float t[32][4], unsigned addr, float out[4])
{
    if (addr < 32) { memcpy(out, t[addr], 4 * sizeof(float)); return; }
    uint32_t base = US_ALU_CONST_R_0 + 16 * (addr - 32);
    for (int i = 0; i < 4; i++) out[i] = s16e7(R(m, base + 4 * i));
}

static float us_mod(float x, unsigned mod)
{
    switch (mod) { case 1: return -x; case 2: return fabsf(x); case 3: return -fabsf(x); default: return x; }
}

static float omod_clamp(float x, unsigned omod, int clamp)
{
    static const float k[8] = {1.0f, 2.0f, 4.0f, 8.0f, 0.5f, 0.25f, 0.125f, 1.0f};
    x *= k[omod & 7];
    if (clamp) x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    return x;
}

/* One R300 US program on one pixel ([R3XX] US_ALU_RGB_INST 3268-3479,
 * US_ALU_ALPHA_INST 3057-3206, US_ALU_RGB_ADDR 3207-3267, US_ALU_ALPHA_ADDR
 * 3002-3056, US_CODE_ADDR 3480-3498, US_CODE_OFFSET 3499-3515). The RGB
 * and alpha instructions of one address run as a pair: all sources are
 * read before either result is written. 0 or -1. */
static int us_run(struct r3d *m, float t[32][4], float color[4], int *written)
{
    uint32_t addr = R(m, US_CODE_ADDR_0 + 4 * 3), offset = R(m, US_CODE_OFFSET);
    unsigned start = (addr & 0x3f) + (offset & 0x3f), size = ((addr >> 6) & 0x3f) + 1;
    if ((addr >> 23) & 1) { unsupported(m, "US W output (US_CODE_ADDR.W_OUT)"); return -1; }
    if (R(m, US_CONFIG) & 8u) {
        /* [R3XX] 3480-3515,3625-3650: this node's texture instructions
         * execute before its ALU pairs; all LD coordinates are read before
         * writing that instruction's destination temporary. */
        unsigned first = ((addr >> 12) & 31) + ((offset >> 13) & 31);
        unsigned count = ((addr >> 17) & 31) + 1;
        for (unsigned n = 0; n < count; n++) {
            uint32_t ins = R(m, US_TEX_INST + 4 * ((first + n) & 31));
            unsigned src = ins & 31, dst = (ins >> 6) & 31, unit = (ins >> 11) & 15;
            unsigned op = (ins >> 15) & 7;
            if (!op) continue;
            uint32_t fmt0 = R(m, TX_FORMAT0 + 4 * unit), fmt1 = R(m, TX_FORMAT1 + 4 * unit);
            uint32_t filter = R(m, TX_FILTER0 + 4 * unit), texoff = R(m, TX_OFFSET + 4 * unit);
            /* fx-r300 c21 (design 21.33): [R3XX] TX_FILTER0 CLAMP_S/T
             * (2:0, 5:3) 0 wrap, 2 clamp to last texel, 6 clamp to border
             * colour (TX_BORDER_COLOR, "same format as the texture");
             * TX_FORMAT1 TXFORMAT 12 (8:8:8:8) and 0 (8). */
            unsigned cs = filter & 7, ct = (filter >> 3) & 7, tf = fmt1 & 31;
            if (op != 1 || !(R(m, TX_ENABLE) & (1u << unit)) ||
                (tf != 12 && tf != 0) || (fmt1 & 0x07e001e0u) || (fmt0 & 0x7fc00000u) ||
                (texoff & 3) || ((texoff >> 3) & 3) > 1 ||
                (cs != 0 && cs != 2 && cs != 6) || (ct != 0 && ct != 2 && ct != 6) ||
                ((filter >> 9) & 3) != 1 || ((filter >> 11) & 3) != 1 ||
                ((filter >> 13) & 3) > 1 || (filter & 0x001f8000u)) {
                unsupported(m, "2D nearest/clamp LD state: op=%u fmt=%08x/%08x filter=%08x offset=%08x",
                            op, fmt0, fmt1, filter, texoff); return -1;
            }
            unsigned width = (fmt0 & 2047) + 1, height = ((fmt0 >> 11) & 2047) + 1;
            unsigned pitch = fmt0 >> 31 ? (R(m, TX_FORMAT2 + 4 * unit) & 0x3fff) + 1 : width;
            double s = t[src][0], v = t[src][1];
            if (!isfinite(s) || !isfinite(v) || pitch < width) {
                unsupported(m, "invalid texture coordinate/pitch"); return -1;
            }
            /* Point sampling: texel floor(s * width), then the clamp mode. */
            const unsigned bytes = tf == 12 ? 4 : 1;
            double fx = floor(s * width), fy = floor(v * height);
            int border = 0;
            long long ix = 0, iy = 0;
            for (int axis = 0; axis < 2; axis++) {
                double f = axis ? fy : fx;
                long long n = axis ? height : width, i;
                unsigned mode = axis ? ct : cs;
                if (f < -1e9 || f > 1e9) { unsupported(m, "texture coordinate out of range"); return -1; }
                i = (long long)f;
                if (mode == 0) i = ((i % n) + n) % n;                      /* wrap */
                else if (mode == 2) i = i < 0 ? 0 : i >= n ? n - 1 : i;     /* last texel */
                else if (i < 0 || i >= n) border = 1;                       /* border colour */
                if (axis) iy = i; else ix = i;
            }
            uint32_t border_color = R(m, TX_BORDER_COLOR + 4 * unit);
            const unsigned char *p = (const unsigned char *)&border_color;
            if (!border) {
                long long at = surface_offset(bytes, pitch, (texoff >> 2) & 1, (texoff >> 3) & 3, (unsigned)ix,
                                              (unsigned)iy);
                if (at < 0) { unsupported(m, "unsupported texture pitch/tiling"); return -1; }
                p = mem_at(m, m->mem, (uint64_t)(texoff & ~31u) + (uint64_t)at, bytes);
                if (!p) { unsupported(m, "texture storage unmapped"); return -1; }
            }
            /* [R3XX] TX_FORMAT1 SEL_ALPHA/RED/GREEN/BLUE select raw
             * components 0..3 or constants 0/1 before the shader. */
            const unsigned shift[] = {12, 15, 18, 9};
            float result[4];
            for (unsigned c = 0; c < 4; c++) {
                unsigned sel = (fmt1 >> shift[c]) & 7;
                if (sel > 5 || (sel < 4 && sel >= bytes)) { unsupported(m, "texture swizzle %u", sel); return -1; }
                result[c] = sel < 4 ? p[sel] / 255.0f : sel == 5 ? 1.0f : 0.0f;
            }
            memcpy(t[dst], result, sizeof(result));
        }
    }
    *written = 0;
    for (unsigned n = 0; n < size; n++) {
        unsigned i = (start + n) & 63;
        uint32_t ra = R(m, US_ALU_RGB_ADDR_0 + 4 * i), aa = R(m, US_ALU_ALPHA_ADDR_0 + 4 * i);
        uint32_t ri = R(m, US_ALU_RGB_INST_0 + 4 * i), ai = R(m, US_ALU_ALPHA_INST_0 + 4 * i);
        float rs[4][4], as[4]; /* src0..2 and srcp */
        float tmp[4];
        for (int k = 0; k < 3; k++) {
            us_operand(m, t, (ra >> (6 * k)) & 0x3f, rs[k]);
            us_operand(m, t, (aa >> (6 * k)) & 0x3f, tmp);
            as[k] = tmp[3];
            rs[k][3] = tmp[3]; /* the alpha of srcN, for the .aaa / .abg selects */
        }
        switch ((ri >> 21) & 3) {
        case 0: for (int c = 0; c < 3; c++) rs[3][c] = 1.0f - 2.0f * rs[0][c]; break;
        case 1: for (int c = 0; c < 3; c++) rs[3][c] = rs[1][c] - rs[0][c]; break;
        case 2: for (int c = 0; c < 3; c++) rs[3][c] = rs[1][c] + rs[0][c]; break;
        default: for (int c = 0; c < 3; c++) rs[3][c] = 1.0f - rs[0][c]; break;
        }
        switch ((ai >> 21) & 3) {
        case 0: as[3] = 1.0f - 2.0f * as[0]; break;
        case 1: as[3] = as[1] - as[0]; break;
        case 2: as[3] = as[1] + as[0]; break;
        default: as[3] = 1.0f - as[0]; break;
        }
        rs[3][3] = as[3];
        /* RGB arguments A, B, C: SEL 0-31 ([R3XX] 3270-3305). */
        float arg[3][3];
        for (int k = 0; k < 3; k++) {
            unsigned sel = (ri >> (k == 0 ? 0 : k == 1 ? 7 : 14)) & 0x1f;
            unsigned mod = (ri >> (k == 0 ? 5 : k == 1 ? 12 : 19)) & 3;
            float v[3];
            if (sel < 12) {
                const float *s = rs[sel / 4];
                switch (sel % 4) {
                case 0: v[0] = s[0]; v[1] = s[1]; v[2] = s[2]; break;
                default: v[0] = v[1] = v[2] = s[sel % 4 - 1]; break;
                }
            } else if (sel < 15) {
                v[0] = v[1] = v[2] = rs[sel - 12][3];
            } else if (sel < 20) {
                const float *s = rs[3];
                if (sel == 15) { v[0] = s[0]; v[1] = s[1]; v[2] = s[2]; }
                else v[0] = v[1] = v[2] = s[sel == 19 ? 3 : sel - 16];
            } else if (sel < 23) {
                v[0] = v[1] = v[2] = sel == 20 ? 0.0f : sel == 21 ? 1.0f : 0.5f;
            } else if (sel < 26) {
                const float *s = rs[sel - 23]; v[0] = s[1]; v[1] = s[2]; v[2] = s[0];          /* .gbr */
            } else if (sel < 29) {
                const float *s = rs[sel - 26]; v[0] = s[2]; v[1] = s[0]; v[2] = s[1];          /* .brg */
            } else {
                const float *s = rs[sel - 29]; v[0] = s[3]; v[1] = s[2]; v[2] = s[1];          /* .abg */
            }
            for (int c = 0; c < 3; c++) arg[k][c] = us_mod(v[c], mod);
        }
        /* Alpha arguments: SEL 0-18 ([R3XX] 3060-3150). */
        float aarg[3];
        for (int k = 0; k < 3; k++) {
            unsigned sel = (ai >> (k == 0 ? 0 : k == 1 ? 7 : 14)) & 0x1f;
            unsigned mod = (ai >> (k == 0 ? 5 : k == 1 ? 12 : 19)) & 3;
            float v;
            if (sel < 9) v = rs[sel / 3][sel % 3];
            else if (sel < 12) v = as[sel - 9];
            else if (sel < 16) v = sel == 15 ? as[3] : rs[3][sel - 12];
            else if (sel < 19) v = sel == 16 ? 0.0f : sel == 17 ? 1.0f : 0.5f;
            else { unsupported(m, "US alpha select %u", sel); return -1; }
            aarg[k] = us_mod(v, mod);
        }
        /* Alpha operation ([R3XX] US_ALU_ALPHA_INST.OP 26:23). */
        float ares;
        unsigned aop = (ai >> 23) & 0xf, rop = (ri >> 23) & 0xf;
        float dot = arg[0][0] * arg[1][0] + arg[0][1] * arg[1][1] + arg[0][2] * arg[1][2];
        if (rop == 2) dot += aarg[0] * aarg[1];
        else if (rop == 3) dot = arg[0][0] * arg[1][0] + arg[0][1] * arg[1][1] + arg[2][2];
        switch (aop) {
        case 0: ares = aarg[0] * aarg[1] + aarg[2]; break;
        case 1: ares = dot; break;
        case 2: ares = aarg[0] < aarg[1] ? aarg[0] : aarg[1]; break;
        case 3: ares = aarg[0] > aarg[1] ? aarg[0] : aarg[1]; break;
        case 5: ares = aarg[2] > 0.5f ? aarg[0] : aarg[1]; break;
        case 6: ares = aarg[2] >= 0.0f ? aarg[0] : aarg[1]; break;
        case 7: ares = aarg[0] - floorf(aarg[0]); break;
        case 8: ares = exp2f(aarg[0]); break;
        case 9: ares = aarg[0] == 0.0f ? -3.402823466e38f : log2f(aarg[0]); break;
        case 10: ares = aarg[0] == 0.0f ? 3.402823466e38f : 1.0f / aarg[0]; break;
        case 11: ares = aarg[0] == 0.0f ? 3.402823466e38f : 1.0f / sqrtf(fabsf(aarg[0])); break;
        default: unsupported(m, "US alpha opcode %u", aop); return -1;
        }
        float sop = ares; /* OP_SOP takes the alpha ALU's scalar result before its modifiers (MESA-ONLY detail) */
        ares = omod_clamp(ares, (ai >> 27) & 7, (ai >> 30) & 1);
        /* RGB operation ([R3XX] US_ALU_RGB_INST.OP 26:23). */
        float rres[3];
        for (int c = 0; c < 3; c++) {
            float a = arg[0][c], b = arg[1][c], cc = arg[2][c];
            switch (rop) {
            case 0: rres[c] = a * b + cc; break;
            case 1: case 2: case 3: rres[c] = dot; break;
            case 4: rres[c] = a < b ? a : b; break;
            case 5: rres[c] = a > b ? a : b; break;
            case 7: rres[c] = cc > 0.5f ? a : b; break;
            case 8: rres[c] = cc >= 0.0f ? a : b; break;
            case 9: rres[c] = a - floorf(a); break;
            case 10: rres[c] = sop; break;
            default: unsupported(m, "US RGB opcode %u", rop); return -1;
            }
            rres[c] = omod_clamp(rres[c], (ri >> 27) & 7, (ri >> 30) & 1);
        }
        /* Writes ([R3XX] US_ALU_RGB_ADDR ADDRD 22:18, WMASK 25:23, OMASK
         * 28:26, TARGET 30:29; US_ALU_ALPHA_ADDR ADDRD 22:18, WMASK 23,
         * OMASK 24, TARGET 26:25, OMASK_W 27). Only target A is modelled. */
        unsigned rd = (ra >> 18) & 0x1f, rw = (ra >> 23) & 7, ro = (ra >> 26) & 7, rt = (ra >> 29) & 3;
        unsigned ad = (aa >> 18) & 0x1f, aw = (aa >> 23) & 1, ao = (aa >> 24) & 1, at = (aa >> 25) & 3;
        if ((aa >> 27) & 1) { unsupported(m, "US alpha W output"); return -1; }
        if ((ro && rt) || (ao && at)) { unsupported(m, "US output to render target %u", ro ? rt : at); return -1; }
        for (int c = 0; c < 3; c++) {
            if ((rw >> c) & 1) t[rd][c] = rres[c];
            if ((ro >> c) & 1) { color[c] = rres[c]; *written = 1; }
        }
        if (aw) t[ad][3] = ares;
        if (ao) { color[3] = ares; *written = 1; }
    }
    return 0;
}

static float lerp_attr(const struct prim *p, const double b[3], float a0, float a1, float a2)
{
    if (!p->v[1]) return a0; /* point */
    double w0 = b[0] * p->v[0]->inv_w, w1 = b[1] * p->v[1]->inv_w, w2 = b[2] * p->v[2]->inv_w, s = w0 + w1 + w2;
    if (s == 0.0) return (float)(b[0] * a0 + b[1] * a1 + b[2] * a2);
    return (float)((w0 * a0 + w1 * a1 + w2 * a2) / s);
}

static uint8_t unorm8(float v)
{
    /* Conversion rounding not documented; round to nearest. */
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

static int zfunc(unsigned f, uint32_t z, uint32_t old)
{
    switch (f & 7) {
    case 0: return 0; case 1: return z < old; case 2: return z <= old; case 3: return z == old;
    case 4: return z >= old; case 5: return z > old; case 6: return z != old; default: return 1;
    }
}

static void sample_pos(const struct r3d *, int, int, long long *, long long *);
static void fragment(struct r3d *m, const struct prim *p, int px, int py, const double b[3])
{
    const struct r3d_mem *mem = m->mem;
    /* Depth: window z is linear in screen space; SU_DEPTH_SCALE/OFFSET then
     * conversion to fixed point ([R3XX] SU_DEPTH_SCALE 2247, SU_DEPTH_OFFSET
     * 2239). */
    double z = p->v[1] ? b[0] * p->v[0]->sz + b[1] * p->v[1]->sz + b[2] * p->v[2]->sz : p->v[0]->sz;
    if (p->zclip) {
        double zn = b[0] * p->v[0]->clip[2] / p->v[0]->clip[3] + b[1] * p->v[1]->clip[2] / p->v[1]->clip[3] +
                    b[2] * p->v[2]->clip[2] / p->v[2]->clip[3];
        double lo = (R(m, VAP_CNTL) >> 22) & 1 ? 0.0 : -1.0;
        if (zn < lo || zn > 1.0) return;
    }
    uint32_t zb = R(m, ZB_CNTL);
    if (zb & 2u) {
        uint32_t format = R(m, ZB_FORMAT) & 0xf, max = format == 2 ? 0xffffffu : 0xffffu;
        double d = z * F(m, SU_DEPTH_SCALE) + F(m, SU_DEPTH_OFFSET);
        uint32_t zi = d <= 0.0 ? 0 : d >= max ? max : (uint32_t)floor(d + 0.5);
        long long off = r3d_depth_offset(format, R(m, ZB_DEPTHPITCH), (unsigned)px, (unsigned)py);
        void *ptr = mem_at(m, mem, (uint64_t)(R(m, ZB_DEPTHOFFSET) & ~31u) + (uint64_t)off, format == 2 ? 4 : 2);
        if (!ptr) return;
        uint32_t word = 0, old;
        if (format == 2) { memcpy(&word, ptr, 4); old = word >> 8; }
        else { uint16_t h; memcpy(&h, ptr, 2); old = h; }
        if (!zfunc(R(m, ZB_ZSTENCILCNTL), zi, old)) { m->st.depth_fails++; return; }
        if (zb & 4u) {
            if (format == 2) { word = (zi << 8) | (word & 0xff); memcpy(ptr, &word, 4); }
            else { uint16_t h = (uint16_t)zi; memcpy(ptr, &h, 2); }
            m->st.depth_writes++;
        }
    }
    /* RS ([R3XX] RS_COUNT 1592, RS_INST 1608, RS_INST_COUNT 1649, RS_IP
     * 1671): the rasterizer input packet holds the colours present in
     * VAP_OUT_VTX_FMT_0 (COL_PTR counts colours) and the texture components
     * of VAP_OUT_VTX_FMT_1 in order (TEX_PTR counts components). The
     * packing order is MESA-ONLY (r300_state_derived.c r300_update_rs_block
     * assigns COL_PTR per colour and TEX_PTR per component the same way). */
    float t[32][4];
    memset(t, 0, sizeof(t));
    uint32_t cc = R(m, GA_COLOR_CONTROL), count = R(m, RS_COUNT);
    unsigned it_count = count & 0x7f, ic_count = (count >> 7) & 0xf;
    unsigned ninst = (R(m, RS_INST_COUNT) & 0xf) + 1;
    for (unsigned i = 0; i < ninst; i++) {
        uint32_t inst = R(m, RS_INST_0 + 4 * i);
        if ((inst >> 3) & 7) {                                         /* TEX_CN */
            unsigned tex = inst & 7;
            uint32_t ip = R(m, RS_IP_0 + 4 * tex);
            unsigned ptr = ip & 0x3f, addr = (inst >> 6) & 0x1f;
            unsigned stuff = !p->v[1] && (R(m, GB_ENABLE) & 1) ? (R(m, GB_ENABLE) >> (16 + 2 * tex)) & 3 : 0;
            if (stuff == 3) { unsupported(m, "reserved point stuffing source"); return; }
            for (int c = 0; c < 4; c++) {
                unsigned sel = (ip >> (13 + 3 * c)) & 7;
                float v;
                if (stuff && sel < 2) {
                    long long sx, sy;
                    sample_pos(m, px, py, &sx, &sy);
                    uint32_t size = R(m, GA_POINT_SIZE);
                    double half = sel ? size & 0xffff : size >> 16;
                    if (!half) { unsupported(m, "zero point texture dimension"); return; }
                    double pos = sel ? p->v[0]->ys - sy : sx - p->v[0]->xs;
                    double f = (pos + half) / (2 * half);
                    float a = F(m, sel ? GA_POINT_T0 : GA_POINT_S0);
                    float b = F(m, sel ? GA_POINT_T1 : GA_POINT_S1);
                    v = (float)(a + f * (b - a));
                } else if (stuff && sel < 4) {
                    /* STR stuffing propagates the point's R; Q remains 1.
                     * ST stuffing's absent components are 0/1. */
                    v = sel == 2 && stuff == 2 && ptr + 2 < 32 ? p->v[0]->tex[ptr + 2] : sel == 3 ? 1.0f : 0.0f;
                } else if (sel < 4) {
                    unsigned k = ptr + sel;
                    v = k < it_count && k < 32
                            ? lerp_attr(p, b, p->v[0]->tex[k], p->v[1] ? p->v[1]->tex[k] : 0, p->v[2] ? p->v[2]->tex[k] : 0)
                            : 0.0f;
                } else v = sel == 4 ? 0.0f : 1.0f;
                t[addr][c] = v;
            }
        }
        if ((inst >> 14) & 7) {                                        /* COL_CN */
            uint32_t ip = R(m, RS_IP_0 + 4 * ((inst >> 11) & 7));
            unsigned ptr = (ip >> 6) & 7, fmt = (ip >> 9) & 0xf, addr = (inst >> 17) & 0x1f;
            float c4[4] = {0, 0, 0, 0};
            if (ptr < ic_count && ptr < 4) {
                for (int c = 0; c < 4; c++) {
                    unsigned mode = (cc >> (4 * ptr + (c == 3 ? 2 : 0))) & 3; /* GA_COLOR_CONTROL RGBn/ALPHAn_SHADING */
                    if (mode == 0) {                                   /* solid: GA_SOLID_RG/BA, S3.12 */
                        uint32_t rg = R(m, GA_SOLID_RG), ba = R(m, GA_SOLID_BA);
                        uint16_t h = c == 0 ? rg >> 16 : c == 1 ? rg & 0xffff : c == 2 ? ba >> 16 : ba & 0xffff;
                        c4[c] = (float)(int16_t)h / 4096.0f;
                    } else if (mode == 1 || !p->v[1]) {
                        c4[c] = p->v[p->v[1] ? p->prov : 0]->col[ptr][c];
                    } else {
                        c4[c] = lerp_attr(p, b, p->v[0]->col[ptr][c], p->v[1]->col[ptr][c], p->v[2]->col[ptr][c]);
                    }
                }
            }
            float v[4];
            switch (fmt) {
            case 0: memcpy(v, c4, sizeof(v)); break;
            case 1: v[0] = c4[0]; v[1] = c4[1]; v[2] = c4[2]; v[3] = 0; break;
            case 2: v[0] = c4[0]; v[1] = c4[1]; v[2] = c4[2]; v[3] = 1; break;
            case 4: v[0] = v[1] = v[2] = 0; v[3] = c4[3]; break;
            case 5: v[0] = v[1] = v[2] = v[3] = 0; break;
            case 6: v[0] = v[1] = v[2] = 0; v[3] = 1; break;
            case 8: v[0] = v[1] = v[2] = 1; v[3] = c4[3]; break;
            case 9: v[0] = v[1] = v[2] = 1; v[3] = 0; break;
            case 10: v[0] = v[1] = v[2] = v[3] = 1; break;
            default: unsupported(m, "RS_IP.COL_FMT %u", fmt); return;
            }
            memcpy(t[addr], v, sizeof(v));
        }
    }
    float color[4] = {0, 0, 0, 0};
    int written = 0;
    if (us_run(m, t, color, &written)) return;
    uint32_t out = R(m, US_OUT_FMT_0);
    if ((out & 0x1f) == 15 || !written) return;                        /* render target unused */
    /* C4_8: C0..C3 from Cn_SEL (0 alpha, 1 red, 2 green, 3 blue), C0 in the
     * low byte. That C0 is stored in bits 7:0 of an ARGB8888 pixel (blue,
     * the low byte, [R3XX] RB3D_COLOR_CHANNEL_MASK BLUE_MASK bit 0) is the
     * layout Mesa's C0_SEL = blue implies (MESA-ONLY: the US->CB component
     * order is not spelled out). */
    static const int chan[4] = {3, 0, 1, 2};
    uint32_t pixel = 0;
    for (int c = 0; c < 4; c++) pixel |= (uint32_t)unorm8(color[chan[(out >> (8 + 2 * c)) & 3]]) << (8 * c);
    uint32_t mask = 0, cm = R(m, RB3D_COLOR_CHANNEL_MASK);
    for (int c = 0; c < 4; c++) if ((cm >> c) & 1) mask |= 0xffu << (8 * c);
    if (!mask) return;
    long long off = r3d_color_offset(R(m, RB3D_COLORPITCH0), (unsigned)px, (unsigned)py);
    void *ptr = mem_at(m, mem, (uint64_t)(R(m, RB3D_COLOROFFSET0) & ~31u) + (uint64_t)off, 4);
    if (!ptr) return;
    uint32_t old;
    memcpy(&old, ptr, 4);
    if (R(m, RB3D_BLENDCNTL) & 1u) {                                   /* fx-r300 c21: [R3XX] 301 */
        float src[4], dst[4], out[4];
        for (int c = 0; c < 4; c++) {
            src[c] = (float)((pixel >> (8 * c)) & 0xffu) / 255.0f;
            dst[c] = (float)((old >> (8 * c)) & 0xffu) / 255.0f;
        }
        blend(m, src, dst, out);
        pixel = 0;
        for (int c = 0; c < 4; c++) pixel |= (uint32_t)unorm8(out[c]) << (8 * c);
        m->st.blended++;
    }
    pixel = (pixel & mask) | (old & ~mask);
    memcpy(ptr, &pixel, 4);
    m->st.pixels++;
    if ((R(m, RB3D_COLORPITCH0) >> 16) & 7) m->st.tiled_writes++;
}

/* ---- scan conversion ------------------------------------------------------- */
/* Pixel visibility: scissor and the four clip rectangles with
 * SC_CLIP_RULE ([R3XX] SC_SCISSOR0/1 2184-2199, SC_CLIP_n 1746-1811,
 * SC_CLIP_RULE 1812-1821), all with the SC offset of 1440 ([R5XX] 7311).
 * Inclusive bounds: MESA-ONLY (r300_reg.h "coordinates are inclusive"). */
static int visible(const struct r3d *m, int px, int py)
{
    int x = px + SC_OFFSET, y = py + SC_OFFSET;
    uint32_t a = R(m, SC_SCISSOR0), b = R(m, SC_SCISSOR1);
    if (x < (int)(a & 0x1fff) || y < (int)((a >> 13) & 0x1fff) || x > (int)(b & 0x1fff) ||
        y > (int)((b >> 13) & 0x1fff))
        return 0;
    unsigned inside = 0;
    for (unsigned i = 0; i < 4; i++) {
        uint32_t ta = R(m, SC_CLIP_0_A + 8 * i), tb = R(m, SC_CLIP_0_A + 8 * i + 4);
        if (x >= (int)(ta & 0x1fff) && y >= (int)((ta >> 13) & 0x1fff) && x <= (int)(tb & 0x1fff) &&
            y <= (int)((tb >> 13) & 0x1fff))
            inside |= 1u << i;
    }
    return (R(m, SC_CLIP_RULE) >> inside) & 1;
}

/* SC_EDGERULE ([R3XX] 1822-1930): for values 0-15 a set bit 0/1/2/3 means
 * a sample exactly on a horizontal-bottom / horizontal-top / right / left
 * edge is OUT (the value table, e.g. 1 = "HB-out", 5 = "L-in,R-out,HT-in,
 * HB-out"); for 16-31 bit 0/1 = vertical-right/vertical-left and, per the
 * value table (20 = "T-out", 24 = "B-out"), bit 2 = top, bit 3 = bottom —
 * the field text says the opposite for bits 2/3; the table is followed.
 * (dx, dy) is the edge direction with the interior on its left-hand side
 * of a y-down frame (positive edge function inside). */
static int edge_in(unsigned rule, long long dx, long long dy)
{
    unsigned bit;
    if (rule < 16) {
        if (dy == 0) bit = dx > 0 ? 1 : 0;   /* interior below: top edge */
        else bit = dy < 0 ? 3 : 2;           /* interior to the right: left edge */
    } else {
        rule -= 16;
        if (dx == 0) bit = dy < 0 ? 1 : 0;   /* vertical-left : vertical-right */
        else bit = dx > 0 ? 2 : 3;           /* top : bottom */
    }
    return !((rule >> bit) & 1);
}

static void sample_pos(const struct r3d *m, int px, int py, long long *sx, long long *sy)
{
    /* Sample 0 of GB_MSPOS0 ([R3XX] 1434: MS_X0 3:0, MS_Y0 7:4, subpixels). */
    int s = subpixels(m);
    *sx = (long long)px * s + (R(m, GB_MSPOS0) & 0xf);
    *sy = (long long)py * s + ((R(m, GB_MSPOS0) >> 4) & 0xf);
}

static void bounds(const struct r3d *m, long long lo_x, long long lo_y, long long hi_x, long long hi_y, int box[4])
{
    int s = subpixels(m);
    long long x0 = lo_x / s - 1, y0 = lo_y / s - 1, x1 = hi_x / s + 1, y1 = hi_y / s + 1;
    uint32_t a = R(m, SC_SCISSOR0), b = R(m, SC_SCISSOR1);
    long long sx0 = (long long)(a & 0x1fff) - SC_OFFSET, sy0 = (long long)((a >> 13) & 0x1fff) - SC_OFFSET;
    long long sx1 = (long long)(b & 0x1fff) - SC_OFFSET, sy1 = (long long)((b >> 13) & 0x1fff) - SC_OFFSET;
    if (x0 < sx0) x0 = sx0;
    if (y0 < sy0) y0 = sy0;
    if (x1 > sx1) x1 = sx1;
    if (y1 > sy1) y1 = sy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 4095) x1 = 4095;
    if (y1 > 4095) y1 = 4095;
    box[0] = (int)x0; box[1] = (int)y0; box[2] = (int)x1; box[3] = (int)y1;
}

static void raster_point(struct r3d *m, const struct vtx *v)
{
    /* GA_POINT_SIZE ([R3XX] 1090): HEIGHT 15:0, WIDTH 31:16, each 1/2 of
     * the size in subpixels. Points are axis-aligned rectangles. */
    uint32_t ps = R(m, GA_POINT_SIZE);
    long long hw = ps >> 16, hh = ps & 0xffff;
    long long l = v->xs - hw, r = v->xs + hw, t = v->ys - hh, btm = v->ys + hh;
    unsigned rule = (R(m, SC_EDGERULE) >> 5) & 0x1f;                       /* ER_POINT */
    int box[4];
    bounds(m, l, t, r, btm, box);
    struct prim p = {{v, NULL, NULL}, 0, 0, 0};
    double b[3] = {1, 0, 0};
    m->st.points++;
    for (int py = box[1]; py <= box[3] && !m->fail; py++)
        for (int px = box[0]; px <= box[2] && !m->fail; px++) {
            long long sx, sy;
            sample_pos(m, px, py, &sx, &sy);
            if (sx < l || sx > r || sy < t || sy > btm) continue;
            if (sx == l && !edge_in(rule, 0, -1)) continue;   /* left edge (interior right) */
            if (sx == r && !edge_in(rule, 0, 1)) continue;    /* right edge */
            if (sy == t && !edge_in(rule, 1, 0)) continue;    /* top edge (interior below) */
            if (sy == btm && !edge_in(rule, -1, 0)) continue; /* bottom edge */
            if (visible(m, px, py)) fragment(m, &p, px, py, b);
        }
}

static void raster_triangle(struct r3d *m, const struct vtx *a, const struct vtx *b, const struct vtx *c,
                            unsigned prov, int odd)
{
    unsigned oc = a->outcode & b->outcode & c->outcode;
    if (oc & 0x3f) { m->st.culled++; return; }                             /* trivially outside */
    if ((a->outcode | b->outcode | c->outcode) & 0x40) {
        unsupported(m, "triangle with w <= 0 (needs homogeneous clipping)");
        return;
    }
    long long area = (b->xs - a->xs) * (c->ys - a->ys) - (c->xs - a->xs) * (b->ys - a->ys);
    if (area == 0) { m->st.culled++; return; }
    /* SU_CULL_MODE ([R3XX] 2217): FACE 0 = positive cross product is front.
     * The cross product here is the one of the y-down window frame; strip
     * triangles of odd index have their order already reversed. */
    uint32_t cull = R(m, SU_CULL_MODE);
    int front = (area > 0) ^ (int)((cull >> 2) & 1) ^ odd;
    if ((front && (cull & 1)) || (!front && (cull & 2))) { m->st.culled++; return; }
    const struct vtx *v[3] = {a, b, c};
    if (area < 0) { v[1] = c; v[2] = b; area = -area; prov = prov == 1 ? 2 : prov == 2 ? 1 : prov; }
    struct prim p = {{v[0], v[1], v[2]}, prov, area, ((a->outcode | b->outcode | c->outcode) & 0x30) != 0};
    m->st.triangles++;
    unsigned rule = R(m, SC_EDGERULE) & 0x1f;                              /* ER_TRI */
    long long lx = v[0]->xs, hx = lx, ly = v[0]->ys, hy = ly;
    for (int i = 1; i < 3; i++) {
        if (v[i]->xs < lx) lx = v[i]->xs;
        if (v[i]->xs > hx) hx = v[i]->xs;
        if (v[i]->ys < ly) ly = v[i]->ys;
        if (v[i]->ys > hy) hy = v[i]->ys;
    }
    int box[4];
    bounds(m, lx, ly, hx, hy, box);
    for (int py = box[1]; py <= box[3] && !m->fail; py++)
        for (int px = box[0]; px <= box[2] && !m->fail; px++) {
            long long sx, sy, e[3];
            sample_pos(m, px, py, &sx, &sy);
            int in = 1;
            for (int i = 0; i < 3 && in; i++) {
                const struct vtx *s = v[(i + 1) % 3], *t = v[(i + 2) % 3]; /* edge opposite vertex i */
                long long dx = t->xs - s->xs, dy = t->ys - s->ys;
                e[i] = dx * (sy - s->ys) - dy * (sx - s->xs);
                if (e[i] < 0 || (e[i] == 0 && !edge_in(rule, dx, dy))) in = 0;
            }
            if (!in || !visible(m, px, py)) continue;
            double bc[3] = {(double)e[0] / (double)area, (double)e[1] / (double)area, (double)e[2] / (double)area};
            fragment(m, &p, px, py, bc);
        }
}

/* ---- draw packets ----------------------------------------------------------- */
enum { WALK_INDICES = 1, WALK_LIST = 2, WALK_DATA = 3 };

static int fetch_aos(struct r3d *m, uint32_t index, uint32_t *dw, unsigned *ndw)
{
    /* [R5XX] 7.2 (2823-2895) and [R3XX] VAP_VTX_AOS_ATTR/ADDR (4432-4454):
     * per array, COUNT dwords at ADDR + index * STRIDE dwords; the vertex is
     * the arrays' dwords in order. Indices clamped to VAP_VF_MIN/MAX_VTX_INDX
     * ([R3XX] 4343-4358). */
    uint32_t lo = R(m, VAP_VF_MIN_VTX_INDX) & 0xffffff, hi = R(m, VAP_VF_MAX_VTX_INDX) & 0xffffff;
    if (index < lo) index = lo;
    if (index > hi) index = hi;
    unsigned n = 0;
    for (unsigned i = 0; i < m->aos_count; i++) {
        uint64_t addr = (uint64_t)(m->aos[i].addr & ~3u) + 4ull * index * m->aos[i].stride;
        if (n + m->aos[i].count > 128) { unsupported(m, "vertex larger than 128 dwords"); return -1; }
        const uint32_t *p = mem_at(m, m->mem, addr, 4u * m->aos[i].count);
        if (!p) { unsupported(m, "vertex array %u unmapped at 0x%llx", i, (unsigned long long)addr); return -1; }
        memcpy(dw + n, p, 4u * m->aos[i].count);
        n += m->aos[i].count;
    }
    *ndw = n;
    return 0;
}

static int draw(struct r3d *m, uint32_t vf, const uint32_t *data, uint32_t ndata, const uint32_t *idx, int idx_from_mem)
{
    /* [R3XX] VAP_VF_CNTL (4279-4342): PRIM_TYPE 3:0, PRIM_WALK 5:4,
     * INDEX_SIZE 11, NUM_VERTICES 31:16. */
    unsigned prim = vf & 0xf, walk = (vf >> 4) & 3, n = vf >> 16, index32 = (vf >> 11) & 1;
    (void)idx_from_mem; /* inline indices and INDX_BUFFER indices are walked the same way */
    if (check_state(m)) return -1;
    if (prim == 0 || !n) return 1;
    if (prim != 1 && prim != 4 && prim != 5 && prim != 6 && prim != 13 && prim != 14 && prim != 15) {
        unsupported(m, "primitive type %u", prim);
        return -1;
    }
    if (walk == 0) { unsupported(m, "PRIM_WALK 0 (state-based vertex data)"); return -1; }
    struct vtx *v = calloc(n, sizeof(*v));
    if (!v) { unsupported(m, "out of memory for %u vertices", n); return -1; }
    m->st.draws++;
    unsigned size = R(m, VAP_VTX_SIZE) & 0x7f;
    for (unsigned i = 0; i < n && !m->fail; i++) {
        uint32_t dw[128];
        unsigned ndw = 0;
        if (walk == WALK_DATA) {
            if (!size || (uint64_t)(i + 1) * size > ndata) { unsupported(m, "immediate vertex data shorter than VAP_VTX_SIZE * NUM_VERTICES"); break; }
            memcpy(dw, data + (size_t)i * size, 4u * (size > 128 ? 128 : size));
            ndw = size > 128 ? 128 : size;
        } else {
            uint32_t index = i;
            if (walk == WALK_INDICES)
                index = index32 ? idx[i] : (idx[i / 2] >> (16 * (i & 1))) & 0xffff;
            if (fetch_aos(m, index, dw, &ndw)) break;
        }
        if (process_vertex(m, dw, ndw, &v[i])) break;
    }
    if (!m->fail) {
        uint32_t pv = (R(m, GA_COLOR_CONTROL) >> 16) & 3; /* PROVOKING_VERTEX: first/second/third/last */
        switch (prim) {
        case 1: for (unsigned i = 0; i < n && !m->fail; i++) raster_point(m, &v[i]); break;
        case 4: for (unsigned i = 0; i + 2 < n && !m->fail; i += 3) raster_triangle(m, &v[i], &v[i + 1], &v[i + 2], pv == 3 ? 2 : pv, 0); break;
        case 5: case 15: for (unsigned i = 1; i + 1 < n && !m->fail; i++) raster_triangle(m, &v[0], &v[i], &v[i + 1], pv == 3 ? 2 : pv, 0); break;
        case 6:
            for (unsigned i = 0; i + 2 < n && !m->fail; i++) {
                if (i & 1) raster_triangle(m, &v[i + 1], &v[i], &v[i + 2], pv == 3 ? 2 : pv, 0);
                else raster_triangle(m, &v[i], &v[i + 1], &v[i + 2], pv == 3 ? 2 : pv, 0);
            }
            break;
        case 13:
            for (unsigned i = 0; i + 3 < n && !m->fail; i += 4) {
                /* the quad's last vertex provokes for "always last" */
                raster_triangle(m, &v[i], &v[i + 1], &v[i + 3], pv == 3 ? 2 : pv, 0);
                raster_triangle(m, &v[i + 1], &v[i + 2], &v[i + 3], pv == 3 ? 2 : pv, 0);
            }
            break;
        case 14:
            for (unsigned i = 0; i + 3 < n && !m->fail; i += 2) {
                raster_triangle(m, &v[i], &v[i + 1], &v[i + 3], pv == 3 ? 2 : pv, 0);
                raster_triangle(m, &v[i], &v[i + 3], &v[i + 2], pv == 3 ? 1 : pv, 0);
            }
            break;
        default: break;
        }
    }
    free(v);
    return m->fail ? -1 : 1;
}

static int finish(struct r3d *m, int r)
{
    if (r < 0 || m->fail) {
        m->st.unsupported++;
        snprintf(m->st.last_unsupported, sizeof(m->st.last_unsupported), "%s", m->fail ? m->why : "unsupported");
        m->fail = 0;
        return -1;
    }
    return r;
}

int r3d_packet3(struct r3d *m, uint32_t opcode, const uint32_t *body, uint32_t count, const struct r3d_mem *mem)
{
    m->mem = mem;
    m->fail = 0;
    m->why[0] = 0;
    switch (opcode & 0xff) {
    case PKT3_3D_DRAW_IMMD_2:                       /* [R5XX] 6.2.3.5: VF_CNTL, vertex data */
        m->st.packets++;
        if (!count) { unsupported(m, "3D_DRAW_IMMD_2 without VAP_VF_CNTL"); return finish(m, -1); }
        if (((body[0] >> 4) & 3) != WALK_DATA) { unsupported(m, "3D_DRAW_IMMD_2 with PRIM_WALK %u", (body[0] >> 4) & 3); return finish(m, -1); }
        return finish(m, draw(m, body[0], body + 1, count - 1, NULL, 0));
    case PKT3_3D_DRAW_VBUF_2:                       /* [R5XX] 6.2.3.4: VF_CNTL only */
        m->st.packets++;
        if (!count || ((body[0] >> 4) & 3) != WALK_LIST) { unsupported(m, "3D_DRAW_VBUF_2 without a vertex-list VF_CNTL"); return finish(m, -1); }
        return finish(m, draw(m, body[0], NULL, 0, NULL, 0));
    case PKT3_3D_DRAW_INDX_2: {                     /* [R5XX] 6.2.3.6: VF_CNTL, indices (or INDX_BUFFER next) */
        m->st.packets++;
        if (!count || ((body[0] >> 4) & 3) != WALK_INDICES) { unsupported(m, "3D_DRAW_INDX_2 without an index VF_CNTL"); return finish(m, -1); }
        unsigned n = body[0] >> 16, need = (body[0] >> 11) & 1 ? n : (n + 1) / 2;
        if (count == 1) {                           /* [R5XX] 6.2.3.11: indices follow in INDX_BUFFER */
            m->pending_indexed = 1;
            m->pending_vf = body[0];
            return 1;
        }
        if (count - 1 < need) { unsupported(m, "3D_DRAW_INDX_2 with %u index dwords for %u vertices", count - 1, n); return finish(m, -1); }
        return finish(m, draw(m, body[0], NULL, 0, body + 1, 0));
    }
    case PKT3_INDX_BUFFER: {                        /* [R5XX] 6.2.3.11: dest|skip|one_reg, base, size */
        m->st.packets++;
        if (count < 3 || !m->pending_indexed) { unsupported(m, "INDX_BUFFER without a pending 3D_DRAW_INDX_2"); return finish(m, -1); }
        m->pending_indexed = 0;
        unsigned skip = (body[0] >> 16) & 7, size = body[2] & 0x7fffff;
        uint32_t vf = m->pending_vf, n = vf >> 16, need = (vf >> 11) & 1 ? n : (n + 1) / 2;
        if (size < skip + need) { unsupported(m, "INDX_BUFFER of %u dwords for %u indices", size, n); return finish(m, -1); }
        const uint32_t *p = mem_at(m, mem, (uint64_t)(body[1] & ~3u) + 4ull * skip, 4ull * need);
        if (!p) { unsupported(m, "INDX_BUFFER unmapped at 0x%x", body[1]); return finish(m, -1); }
        uint32_t *copy = malloc(4ull * need + 4);
        if (!copy) { unsupported(m, "out of memory"); return finish(m, -1); }
        memcpy(copy, p, 4ull * need);
        int r = draw(m, vf, NULL, 0, copy, 1);
        free(copy);
        return finish(m, r);
    }
    case PKT3_3D_LOAD_VBPNTR: {                     /* [R5XX] 6.2.3.9 */
        m->st.packets++;
        if (!count) { unsupported(m, "empty 3D_LOAD_VBPNTR"); return finish(m, -1); }
        unsigned n = body[0] & 0x1f, k = 1;
        if (n > 16 || count < 1 + (n * 3 + 1) / 2) { unsupported(m, "3D_LOAD_VBPNTR with %u arrays in %u dwords", n, count); return finish(m, -1); }
        for (unsigned i = 0; i < n; i += 2) {
            uint32_t attr = body[k++];
            m->aos[i].count = attr & 0x7f;
            m->aos[i].stride = (attr >> 8) & 0x7f;
            m->aos[i].addr = body[k++];
            if (i + 1 < n) {
                m->aos[i + 1].count = (attr >> 16) & 0x7f;
                m->aos[i + 1].stride = (attr >> 24) & 0x7f;
                m->aos[i + 1].addr = body[k++];
            }
        }
        m->aos_count = n;
        return 1;
    }
    case PKT3_3D_DRAW_VBUF: case PKT3_3D_DRAW_IMMD: case PKT3_3D_DRAW_INDX: case PKT3_3D_DRAW_128:
        m->st.packets++;
        unsupported(m, "legacy 3D draw packet 0x%02x", opcode & 0xff);
        return finish(m, -1);
    case PKT3_3D_CLEAR_ZMASK: case PKT3_3D_CLEAR_HIZ: case PKT3_3D_CLEAR_CMASK:
        m->st.packets++;
        unsupported(m, "HyperZ/CMASK clear packet 0x%02x", opcode & 0xff);
        return finish(m, -1);
    default:
        return 0;
    }
}
