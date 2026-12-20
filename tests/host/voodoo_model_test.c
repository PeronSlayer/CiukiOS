/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 5 (directive item 6): exact checks of the chip model's
 * fog, trilinear filtering (with the chip's texture layout and LOD dither)
 * and LFB pixel pipeline (tests/host/voodoo_model.h, section "pixel
 * pipeline"), on both chips. Test infrastructure: the model is a host
 * reference, never shipped; its comparisons stay diagnostic (driver rule 1).
 *
 * The model is driven register by register (vm_reg from the FIFO side, BAR0
 * stores for texture and LFB space) with the values Glide writes, and every
 * expected value is computed here from the documented arithmetic, not read
 * back from the model:
 *   - texture layout: each LOD of a 256-texel-wide base set after the
 *     present larger ones (TSPLIT: the even or the odd set), rows of
 *     256 >> lod texels, 2 bytes per RGB565 texel, LODs from address bits
 *     17-20 (the sizes Glide's _grTexTextureMemRequired adds, cvg
 *     ditex.c; MAME 0.270 voodoo_render.cpp:799-878);
 *   - trilinear: the TMU holding a set fetches the LOD's own level or the
 *     next one (TSPLIT/LOD_ODD, cvgdefs.h:423-424); the downstream TMU
 *     blends local + ((other - local) * (f + 1)) >> 8 with f the LOD
 *     fraction, inverted when REVERSE_BLEND is clear (cvgdefs.h:343-360),
 *     the polarity reversed on an odd LOD with SST_TRILINEAR (86Box v4.2.1
 *     vid_voodoo_render.c:442-449, 541-548); LOD = log2 of the texels per
 *     pixel in 8.8 plus the 4.2 bias (tLOD bits 12-17); LOD dither adds the
 *     4x4 matrix value << 4 (MAME voodoo_render.cpp:941-945);
 *   - fog: Afog*Cfog + (1 - Afog)*Color, FOGADD (1 - Afog)*Color, FOGMULT
 *     Afog*Cfog, constant Cfog + Color (sst.h:386-392, cvgdefs.h:579-587),
 *     Afog = (blend + 1) / 256; the table as Glide's grFogTable writes it
 *     (cvg gglide.c:1945-1953, deltas in .2), its entries at the W of
 *     guFogTableIndexToW (gu.c:96-101) and linear in 1/W between them, the
 *     delta step ((delta * frac) >> 6 [+ 4x4 dither on Voodoo2]) >> 4;
 *   - LFB pixel pipeline: the store's colour and depth through depth test,
 *     chroma range, alpha test, fog, blending (factors as alphaMode lists
 *     them: SRC_ALPHA = a + 1, ONE_MINUS_SRC_ALPHA = 256 - a) and the
 *     hardware dither equations (MAME voodoo_render.h:41-115). */
#include <stdio.h>
#include "voodoo_model.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static const char *chip_name;
static const uint8_t d4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};   /* 4x4 dither matrix */

static void reg(uint32_t chip, uint32_t i, uint32_t v) { vm_reg(&m, chip, i, v, 1); }
static void fbi(uint32_t i, uint32_t v) { reg(VD_CHIP_FBI, i, v); }
static void tmu(int t, uint32_t i, uint32_t v) { reg(t ? VD_CHIP_TMU1 : VD_CHIP_TMU0, i, v); }
static void freg(uint32_t i, float f) { reg(0, i + 0x20u, vm_fbits(f)); }     /* float parameter register, every unit */

static void board(int cvg, int tmus)
{
    vm_init(&m, cvg, DAC_ICS, 4, tmus, 2, tmus > 1 ? 2 : 0);
    chip_name = cvg ? "cvg" : "sst1";
    m.cfg[VD_PCI_INIT_ENABLE >> 2] = VD_INITWR_EN | VD_PCI_FIFOWR_EN;
    fbi(VR_FBIINIT1, 10u << VD_TILES_IN_X_SHIFT);         /* 20 tiles of 32 pixels: 640 */
    fbi(VR_FBIINIT2, 150u << 11);                         /* 150 pages of 4 KiB per buffer */
    fbi(VR_FBIINIT3, 479u << VD_YORIGIN_SHIFT);
    fbi(VR_VIDEODIMENSIONS, 639u | (480u << 16));
}
static uint32_t px(int buffer, uint32_t x, uint32_t y)
{
    uint32_t at;
    return vm_phys(&m, buffer, x, y, &at) ? vm_fb_load16(&m, at) : 0xdeadu;
}
static void put(int buffer, uint32_t x, uint32_t y, uint32_t v)
{
    uint32_t at;
    if (vm_phys(&m, buffer, x, y, &at)) vm_fb_store16(&m, at, v);
}
static uint32_t w5(uint32_t v) { return (v << 3) | (v >> 2); }
static uint32_t w6(uint32_t v) { return (v << 2) | (v >> 4); }
static uint32_t to565(int32_t r, int32_t g, int32_t b) { return ((uint32_t)r >> 3) << 11 | ((uint32_t)g >> 2) << 5 | (uint32_t)b >> 3; }
static int32_t clamp8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* A right triangle (x0,y0),(x0+n,y0),(x0,y0+n) in 12.4 through triangleCMD,
 * no subpixel adjust: every parameter at its start value at vertex A. */
static void triangle(int32_t x0, int32_t y0, int32_t n)
{
    fbi(VR_VAX, (uint32_t)(x0 << 4) & 0xffffu); fbi(VR_VAY, (uint32_t)(y0 << 4) & 0xffffu);
    fbi(VR_VBX, (uint32_t)((x0 + n) << 4) & 0xffffu); fbi(VR_VBY, (uint32_t)(y0 << 4) & 0xffffu);
    fbi(VR_VCX, (uint32_t)(x0 << 4) & 0xffffu); fbi(VR_VCY, (uint32_t)((y0 + n) << 4) & 0xffffu);
    reg(0, VR_TRIANGLECMD, 0);
}
static void zero_parameters(void)
{
    for (uint32_t i = VR_R; i <= VR_DWDY; i++) reg(0, i, 0);
}

/* ---- texture layout and trilinear ---- */
#define TEX_RGB565 (10u << 8)
#define TC_ZERO_OTHER (1u << 12)
#define TC_SUB_CLOCAL (1u << 13)
#define TC_MLODFRAC (5u << 14)
#define TC_ADD_CLOCAL (1u << 18)
#define TCA_ZERO_OTHER (1u << 21)
#define TCA_SUB_CLOCAL (1u << 22)
#define TCA_MLODFRAC (5u << 23)
#define TCA_ADD_CLOCAL (1u << 27)
#define TRILINEAR (1u << 30)
#define LOD_ODD (1u << 18)
#define LOD_TSPLIT (1u << 19)
/* Level n of the 32x32 test texture: one colour per level */
static const uint16_t level565[9] = {0, 0, 0, 0xf800u, 0x07e0u, 0x001fu, 0xffffu, 0x0000u, 0x8410u};
static uint32_t level_bytes(uint32_t n) { return (256u >> n) * (256u >> n) * 2u; }
/* Byte offset of LOD n in a set (0x1ff all, 0x155 even, 0x0aa odd) at base 0 */
static uint32_t lod_offset(uint32_t set, uint32_t n)
{
    uint32_t at = 0;
    for (uint32_t k = 0; k < n; k++)
        if (set & (1u << k)) at += level_bytes(k) < 8u ? 8u : level_bytes(k);
    return at;
}
/* Texture-space stores of LODs 3..8 of `set` (address: TMU bits 21-22, LOD
 * 17-20, t 9-16, s/2 2-8), as Glide's grTexDownloadMipMapLevel does. */
static void download(int t, uint32_t set)
{
    for (uint32_t n = 3; n <= 8u; n++) {
        if (!(set & (1u << n))) continue;
        uint32_t side = 256u >> n, v = level565[n] | (uint32_t)level565[n] << 16;
        for (uint32_t row = 0; row < side; row++)
            for (uint32_t s = 0; s < (side < 2u ? 2u : side); s += 2u)
                vm_write(&m, VD_TEX_ADDR + ((uint32_t)t << 21) + (n << 17) + (row << 9) + ((s >> 1) << 2), v);
    }
}
static int32_t channel(uint16_t c, int k) { return (int32_t)(k == 0 ? w5(c >> 11) : k == 1 ? w6((c >> 5) & 63u) : w5(c & 31u)); }
/* The downstream TMU's blend of its level (local) and the upstream TMU's
 * (other), factor f, as 565 */
static uint32_t blend565(uint16_t local, uint16_t other, uint32_t f)
{
    int32_t c[3];
    for (int k = 0; k < 3; k++) {
        int32_t l = channel(local, k), o = channel(other, k);
        c[k] = clamp8(l + (((o - l) * (int32_t)(f + 1u)) >> 8));
    }
    return to565(c[0], c[1], c[2]);
}

/* Two TMUs as fxMesa's one-pass trilinear sets them (fxsetup.c:377-401,
 * 462-470): TMU0 the odd levels, BLEND with ONE_MINUS_LOD_FRACTION (no
 * REVERSE_BLEND), TMU1 the even levels as LOCAL; both SST_TRILINEAR. */
static void trilinear_setup(uint32_t bias_quarters, int trilinear)
{
    uint32_t tri = trilinear ? TRILINEAR : 0u, lod = (12u << 0) | (32u << 6) | ((bias_quarters & 63u) << 12);
    tmu(0, VR_TEXTUREMODE, TEX_RGB565 | TC_SUB_CLOCAL | TC_ADD_CLOCAL | TC_MLODFRAC | TCA_SUB_CLOCAL | TCA_ADD_CLOCAL |
                           TCA_MLODFRAC | tri);
    tmu(0, VR_TLOD, lod | LOD_TSPLIT | LOD_ODD);
    tmu(0, VR_TEXBASEADDR, 0);
    tmu(1, VR_TEXTUREMODE, TEX_RGB565 | TC_ZERO_OTHER | TC_ADD_CLOCAL | TCA_ZERO_OTHER | TCA_ADD_CLOCAL | tri);
    tmu(1, VR_TLOD, lod | LOD_TSPLIT);
    tmu(1, VR_TEXBASEADDR, 0);
}
/* The texel straight through the colour combine unit: rgbselect/aselect
 * texture, factor ONE (zero, inverted), texture mapping on. */
#define CP_TEXTURE (1u | (1u << 2) | (1u << 27))
static unsigned check_box(const char *what, int buffer, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                          uint32_t (*want)(uint32_t x, uint32_t y))
{
    unsigned bad = 0;
    for (uint32_t y = y0; y < y0 + h; y++)
        for (uint32_t x = x0; x < x0 + w; x++)
            if (px(buffer, x, y) != want(x, y) && bad++ < 4)
                fprintf(stderr, "  %s %s: (%u,%u) = 0x%04x, expected 0x%04x\n", chip_name, what, x, y, px(buffer, x, y),
                        want(x, y));
    CHECK(bad == 0);
    return bad;
}
static uint32_t want_value;
static uint32_t want_flat(uint32_t x, uint32_t y) { (void)x; (void)y; return want_value; }
static uint32_t dither_level_lo, dither_level_hi, dither_base_frac;
static uint32_t want_lod_dither(uint32_t x, uint32_t y)
{
    /* LOD 4 + frac, plus the matrix value << 4: the next level once >= 1.0 */
    return dither_base_frac + (d4[(y & 3u) * 4u + (x & 3u)] << 4) >= 0x100u ? dither_level_hi : dither_level_lo;
}

static void scenario_texture(int cvg)
{
    board(cvg, 2);
    fbi(VR_FBZCOLORPATH, CP_TEXTURE);
    fbi(VR_FBZMODE, VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
    trilinear_setup(0, 1);
    download(0, 0x0aau);
    download(1, 0x155u);
    /* layout: TMU1 (even) LOD 4 after LODs 0 and 2; TMU0 (odd) LOD 5 after 1 and 3 */
    CHECK(lod_offset(0x155u, 4) == 2u * (65536u + 4096u) && lod_offset(0x0aau, 5) == 2u * (16384u + 1024u));
    uint32_t a4 = lod_offset(0x155u, 4) + 2u * (3u * 16u + 5u), a5 = lod_offset(0x0aau, 5) + 2u * (7u * 8u + 2u);
    CHECK((m.tex[1][a4] | m.tex[1][a4 + 1] << 8) == level565[4]);
    CHECK((m.tex[0][a5] | m.tex[0][a5 + 1] << 8) == level565[5]);
    CHECK(m.tex[1][lod_offset(0x155u, 4) - 1u] == 0u);               /* LOD 2 untouched (not downloaded) */
    CHECK((m.tex[1][lod_offset(0x155u, 6)] | m.tex[1][lod_offset(0x155u, 6) + 1] << 8) == level565[6]);

    /* trilinear, one pass over the two TMUs; LOD = log2(k) + bias, point sampled */
    static const struct { float k; uint32_t bias; } cases[] = {{16, 0}, {16, 2}, {32, 0}, {32, 1}, {32, 3}, {64, 2}};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int tri = 1; tri >= 0; tri--) {
            trilinear_setup(cases[i].bias, tri);
            zero_parameters();
            freg(VR_W, 1.0f);
            freg(VR_DSDX, cases[i].k);
            freg(VR_DTDY, cases[i].k);
            triangle(100, 100, 200);
            uint32_t lod = (uint32_t)(log2f(cases[i].k) * 256.0f) + cases[i].bias * 64u, ilod = lod >> 8, frac = lod & 0xffu;
            uint32_t odd_level = ilod | 1u, even_level = (ilod + 1u) & ~1u;   /* TMU0 holds odd, TMU1 even */
            uint32_t f = 255u - frac;                                    /* REVERSE_BLEND clear: inverted */
            if (tri && (ilod & 1u)) f = frac;                            /* trilinear on an odd LOD */
            want_value = blend565(level565[odd_level], level565[even_level], f);
            char what[64];
            snprintf(what, sizeof(what), "trilinear%s k=%g bias=%u/4", tri ? "" : "-off", (double)cases[i].k, cases[i].bias);
            check_box(what, 1, 110, 110, 40, 40, want_flat);
        }
    }
    /* the trilinear polarity matters: LOD 5.75 blends towards LOD 6 */
    trilinear_setup(3, 1);
    zero_parameters(); freg(VR_W, 1.0f); freg(VR_DSDX, 32); freg(VR_DTDY, 32);
    triangle(100, 100, 200);
    CHECK(px(1, 120, 120) == blend565(level565[5], level565[6], 0xc0u));
    CHECK(px(1, 120, 120) != blend565(level565[5], level565[6], 0x3fu));

    /* LOD dither (textureMode bit 4) on one TMU with every level, nearest */
    tmu(0, VR_TEXTUREMODE, TEX_RGB565 | TC_ZERO_OTHER | TC_ADD_CLOCAL | TCA_ZERO_OTHER | TCA_ADD_CLOCAL | (1u << 4));
    tmu(0, VR_TLOD, (12u << 0) | (32u << 6) | (2u << 12));        /* bias +0.5 */
    tmu(1, VR_TEXTUREMODE, TEX_RGB565 | TC_ZERO_OTHER | TCA_ZERO_OTHER);   /* TMU1: zero */
    download(0, 0x1f8u);
    zero_parameters(); freg(VR_W, 1.0f); freg(VR_DSDX, 16); freg(VR_DTDY, 16);
    triangle(100, 100, 200);
    dither_base_frac = 0x80u; dither_level_lo = level565[4]; dither_level_hi = level565[5];
    check_box("lod dither", 1, 110, 110, 40, 40, want_lod_dither);
    CHECK(m.unmodelled == 0);
    vm_free(&m);
}

/* ---- fog ---- */
static uint8_t table[64];
static void fog_table(void)
{
    for (unsigned i = 0; i < 64; i++) table[i] = (uint8_t)(6u * i + 7u > 255u ? 255u : 6u * i + 7u);
    for (unsigned j = 0; j < 32; j++) {                   /* grFogTable, cvg gglide.c:1945-1953 */
        uint32_t e0 = table[2 * j], e1 = table[2 * j + 1];
        uint32_t d0 = ((e1 - e0) << 2) & 0xffu, d1 = (((j == 31 ? e1 : table[2 * j + 2]) - e1) << 2) & 0xffu;
        fbi(VR_FOGTABLE + j, (e1 << 24) | (d1 << 16) | (e0 << 8) | d0);
    }
}
/* guFogTableIndexToW (gu.c:96-101): the W of table entry i; the hardware
 * iterates 1/W */
static double index_w(int i) { return pow(2.0, 3.0 + (double)(i >> 2)) / (8 - (i & 3)); }
#define FOG_ON 1u
#define FOG_ADD (1u << 1)
#define FOG_MULT (1u << 2)
#define FOG_ALPHA (1u << 3)
#define FOG_Z (1u << 4)
#define FOG_CONSTANT (1u << 5)
#define FOG_DITHER (1u << 6)
#define FOG_ZONES (1u << 7)
static int32_t C[3] = {40, 80, 120}, F[3] = {200, 160, 120};
static uint32_t fogged(const int32_t col[3], const int32_t fog[3], uint32_t mode, int32_t blend)
{
    int32_t o[3];
    for (int k = 0; k < 3; k++) {
        if (mode & FOG_CONSTANT) o[k] = (mode & FOG_MULT) ? fog[k] : fog[k] + col[k];
        else {
            int32_t d = ((mode & FOG_ADD) ? 0 : fog[k]) - ((mode & FOG_MULT) ? 0 : col[k]);
            o[k] = ((d * (blend + 1)) >> 8) + ((mode & FOG_MULT) ? 0 : col[k]);
        }
        o[k] = clamp8(o[k]);
    }
    return to565(o[0], o[1], o[2]);
}
static uint32_t fog_mode_now;
static int32_t fog_entry, fog_frac;
static int fog_cvg;
static const int32_t black[3] = {0, 0, 0}, white[3] = {255, 255, 255};
static uint32_t want_fog_dither(uint32_t x, uint32_t y)
{
    int32_t delta = (int32_t)((uint32_t)(table[fog_entry + 1] - table[fog_entry]) << 2);
    int32_t step = (delta * fog_frac) >> 6;
    if (fog_cvg) step += d4[(y & 3u) * 4u + (x & 3u)];
    return fogged(black, white, fog_mode_now, table[fog_entry] + (step >> 4));   /* one step shows in 565 */
}
static void colour1(const int32_t c[3]) { fbi(VR_C1, 0xff000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | (uint32_t)c[2]); }
static void fog_colour(const int32_t f[3]) { fbi(VR_FOGCOLOR, (uint32_t)f[0] << 16 | (uint32_t)f[1] << 8 | (uint32_t)f[2]); }
static void fog_triangle(uint32_t mode, float w)
{
    fbi(VR_FOGMODE, mode);
    zero_parameters();
    freg(VR_W, w);
    triangle(100, 100, 200);
}

static void scenario_fog(int cvg)
{
    board(cvg, 1);
    fog_cvg = cvg;
    fbi(VR_FBZCOLORPATH, 2u | (2u << 2));                 /* colour1, its alpha: passed through */
    fbi(VR_FBZMODE, VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
    fog_table();
    colour1(C);
    fog_colour(F);
    uint32_t dz = cvg ? FOG_DITHER | FOG_ZONES : 0u;      /* Glide cvg always sets both (gglide.c:1872) */
    /* the table at entry 20 (W = 32, frac 0): Afog = 128/256 */
    CHECK(table[20] == 127);
    fog_triangle(FOG_ON | dz, (float)(1.0 / index_w(20)));
    want_value = fogged(C, F, FOG_ON, 127);
    check_box("fog table", 1, 110, 110, 40, 40, want_flat);
    CHECK(want_value == to565(120, 120, 120));
    /* between entries 20 and 21: 1/W = 15/512, midway in 1/W: frac 0x80,
     * ((24 * 0x80) >> 6 + dither) >> 4 = 3 for every dither value */
    CHECK(1.0 / index_w(20) == 16.0 / 512.0 && 1.0 / index_w(21) == 14.0 / 512.0);
    colour1(black); fog_colour(white);                   /* one blend step shows in 565 */
    fog_triangle(FOG_ON | dz, 15.0f / 512.0f);
    want_value = fogged(black, white, FOG_ON, 127 + 3);
    check_box("fog delta", 1, 110, 110, 40, 40, want_flat);
    CHECK(want_value != fogged(black, white, FOG_ON, 127));
    /* frac 22 (1/W = (16 - 22/128) / 512): (24 * 22) >> 6 = 8, so the 4x4
     * fog dither decides the step on Voodoo2 (not on Voodoo Graphics) */
    fog_mode_now = FOG_ON; fog_entry = 20; fog_frac = 22;
    fog_triangle(FOG_ON | dz, (float)((16.0 - 22.0 / 128.0) / 512.0));
    check_box("fog dither", 1, 110, 110, 40, 40, want_fog_dither);
    /* row 110: matrix 1 at x 110 (blend 127), 9 at x 111 (blend 128 on Voodoo2) */
    CHECK(fog_cvg ? px(1, 111, 110) != px(1, 110, 110) : px(1, 111, 110) == px(1, 110, 110));
    colour1(C); fog_colour(F);
    /* the depth bias selects the entry: zaColor +0x400 is one entry */
    fbi(VR_ZACOLOR, 0x400u);
    fbi(VR_FBZMODE, VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT) | (1u << 16));
    fog_triangle(FOG_ON | dz, (float)(1.0 / index_w(20)));
    want_value = fogged(C, F, FOG_ON, table[21]);
    check_box("fog depth bias", 1, 110, 110, 40, 40, want_flat);
    fbi(VR_FBZMODE, VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
    fbi(VR_ZACOLOR, 0);
    /* FOGADD, FOGMULT, both, constant, constant + FOGMULT */
    static const uint32_t modes[] = {FOG_ADD, FOG_MULT, FOG_ADD | FOG_MULT, FOG_CONSTANT, FOG_CONSTANT | FOG_MULT};
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        fog_triangle(FOG_ON | modes[i] | dz, (float)(1.0 / index_w(20)));
        want_value = fogged(C, F, modes[i], 127);
        char what[32];
        snprintf(what, sizeof(what), "fog mode 0x%02x", modes[i]);
        check_box(what, 1, 110, 110, 40, 40, want_flat);
    }
    CHECK(fogged(C, F, FOG_ADD, 127) == to565(20, 40, 60));        /* (1 - 1/2) * Color */
    /* a fog darker than the colour darkens it (signed difference) */
    static const int32_t bright[3] = {200, 100, 50};
    colour1(bright); fog_colour(black);
    fog_triangle(FOG_ON | dz, (float)(1.0 / index_w(20)));
    want_value = to565(100, 50, 25);
    check_box("fog darker", 1, 110, 110, 40, 40, want_flat);
    colour1(C); fog_colour(F);
    /* iterated alpha, iterated Z (>> 8), Voodoo2 iterated W: 127 each */
    fog_triangle(FOG_ON | FOG_ALPHA | dz, 1.0f);
    want_value = fogged(C, F, FOG_ON, 0);                 /* iterated alpha 0 (A start 0) */
    check_box("fog alpha 0", 1, 110, 110, 40, 40, want_flat);
    fbi(VR_FOGMODE, FOG_ON | FOG_ALPHA | dz);
    zero_parameters(); reg(0, VR_A, 127u << 12); freg(VR_W, 1.0f);
    triangle(100, 100, 200);
    want_value = fogged(C, F, FOG_ON, 127);
    check_box("fog alpha", 1, 110, 110, 40, 40, want_flat);
    fbi(VR_FOGMODE, FOG_ON | FOG_Z | dz);
    zero_parameters(); reg(0, VR_Z, 0x7f40u << 12); freg(VR_W, 1.0f);
    triangle(100, 100, 200);
    check_box("fog z", 1, 110, 110, 40, 40, want_flat);
    uint64_t unmodelled = m.unmodelled;
    fog_triangle(FOG_ON | FOG_ALPHA | FOG_Z | dz, 127.0f);
    if (cvg) {
        check_box("fog w", 1, 110, 110, 40, 40, want_flat);
        CHECK(m.unmodelled == unmodelled);
    } else CHECK(m.unmodelled > unmodelled);                 /* Voodoo Graphics: no W source */
    if (!cvg) m.unmodelled = unmodelled;
    CHECK(m.unmodelled == 0);
    vm_free(&m);
}

/* ---- LFB pixel pipeline ---- */
#define LFB_PIPE (1u << 8)
#define LFB_BACK (1u << 4)
static void lfb16(uint32_t x, uint32_t y, uint32_t v) { vm_write16(&m, VD_LFB_ADDR + y * 2048u + x * 2u, v); }
static void lfb32(uint32_t x, uint32_t y, uint32_t v) { vm_write(&m, VD_LFB_ADDR + y * 4096u + x * 4u, v); }
static uint32_t dither_rb(uint32_t v, uint32_t d) { return ((v << 1) - (v >> 4) + (v >> 7) + d) >> 4; }
static uint32_t dither_g(uint32_t v, uint32_t d) { return ((v << 2) - (v >> 4) + (v >> 6) + d) >> 4; }

static void scenario_lfb(int cvg)
{
    board(cvg, 1);
    uint32_t base565 = to565(64, 128, 192);
    for (uint32_t y = 0; y < 64; y++)
        for (uint32_t x = 0; x < 64; x++) { put(1, x, y, base565); put(2, x, y, 0x8000u); }
    uint32_t fbz = VD_RGBWRMASK | VD_ZAWRMASK | (1u << VD_DRAWBUFFER_SHIFT);
    /* 1. fog: Z565 (colour low, depth high), W = the depth = entry 20 */
    fog_table();
    fog_colour(F);
    fbi(VR_FBZMODE, fbz);
    fbi(VR_FOGMODE, FOG_ON | (cvg ? FOG_DITHER | FOG_ZONES : 0u));
    fbi(VR_LFBMODE, 12u | LFB_BACK | LFB_PIPE);
    uint32_t c565 = to565(40, 80, 120);
    for (uint32_t x = 0; x < 8; x++) lfb32(x, 1, 0x5000u << 16 | c565);
    int32_t widened[3] = {(int32_t)w5(c565 >> 11), (int32_t)w6((c565 >> 5) & 63u), (int32_t)w5(c565 & 31u)};
    for (uint32_t x = 0; x < 8; x++) {
        CHECK(px(1, x, 1) == fogged(widened, F, FOG_ON, table[20]));
        CHECK(px(2, x, 1) == 0x5000u);
    }
    CHECK(px(1, 8, 1) == base565);
    /* the same store with lfbMode WSELECT: W = zaColor's depth (entry 21) */
    fbi(VR_ZACOLOR, 0x5400u);
    fbi(VR_LFBMODE, 12u | LFB_BACK | LFB_PIPE | (1u << 14));
    lfb32(0, 2, 0x5000u << 16 | c565);
    CHECK(px(1, 0, 2) == fogged(widened, F, FOG_ON, table[21]));
    fbi(VR_ZACOLOR, 0);
    fbi(VR_FOGMODE, 0);
    /* 2. depth test LESS against 0x8000: 0x4000 passes, 0xc000 fails */
    fbi(VR_FBZMODE, fbz | (1u << 4) | (1u << 5));
    fbi(VR_LFBMODE, 12u | LFB_BACK | LFB_PIPE);
    lfb32(0, 3, 0x4000u << 16 | 0xf800u);
    lfb32(1, 3, 0xc000u << 16 | 0xf800u);
    CHECK(px(1, 0, 3) == 0xf800u && px(2, 0, 3) == 0x4000u);
    CHECK(px(1, 1, 3) == base565 && px(2, 1, 3) == 0x8000u);
    /* 3. alpha test GREATER 0x80 on ARGB1555 stores: alpha 1 passes */
    fbi(VR_FBZMODE, fbz);
    fbi(VR_ALPHAMODE, 1u | (4u << 1) | (0x80u << 24));
    fbi(VR_LFBMODE, 2u | LFB_BACK | LFB_PIPE);
    lfb16(0, 4, 0x8000u | 0x7c00u);
    lfb16(1, 4, 0x7c00u);
    CHECK(px(1, 0, 4) == 0xf800u && px(1, 1, 4) == base565);
    fbi(VR_ALPHAMODE, 0);
    /* 4. blending SRC_ALPHA / ONE_MINUS_SRC_ALPHA, ARGB8888 alpha 0x7f */
    fbi(VR_ALPHAMODE, (1u << 4) | (1u << 8) | (5u << 12));
    fbi(VR_LFBMODE, 5u | LFB_BACK | LFB_PIPE);
    lfb32(0, 5, 0x7f000000u | 200u << 16 | 100u << 8 | 50u);
    {
        int32_t src[3] = {200, 100, 50}, dst[3] = {(int32_t)w5(base565 >> 11), (int32_t)w6((base565 >> 5) & 63u),
                                                   (int32_t)w5(base565 & 31u)}, o[3];
        for (int k = 0; k < 3; k++) o[k] = clamp8((src[k] * (0x7f + 1) + dst[k] * (256 - 0x7f)) >> 8);
        CHECK(px(1, 0, 5) == to565(o[0], o[1], o[2]));
    }
    fbi(VR_ALPHAMODE, 0);
    /* 5. the 4x4 dither on an 8888 store */
    fbi(VR_FBZMODE, fbz | VD_ENDITHER);
    for (uint32_t x = 0; x < 4; x++) lfb32(x, 6, 0xff000000u | 17u << 16 | 33u << 8 | 65u);
    for (uint32_t x = 0; x < 4; x++) {
        uint32_t d = d4[(6u & 3u) * 4u + x];
        CHECK(px(1, x, 6) == (dither_rb(17, d) << 11 | dither_g(33, d) << 5 | dither_rb(65, d)));
    }
    /* 6. RGB write mask off, aux mask on: only the depth changes */
    fbi(VR_FBZMODE, VD_ZAWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
    fbi(VR_LFBMODE, 12u | LFB_BACK | LFB_PIPE);
    lfb32(0, 7, 0x1234u << 16 | 0xffffu);
    CHECK(px(1, 0, 7) == base565 && px(2, 0, 7) == 0x1234u);
    /* 7. stipple pattern: bit ((y & 3) << 3) | (~x & 7) */
    fbi(VR_FBZMODE, fbz | (1u << 2) | (1u << 12));
    fbi(VR_STIPPLE, 0x5a5a5a5au);
    fbi(VR_LFBMODE, 0u | LFB_BACK | LFB_PIPE);
    for (uint32_t x = 0; x < 16; x++) lfb16(x, 8, 0x07e0u);
    for (uint32_t x = 0; x < 16; x++) {
        int on = (0x5a5a5a5au >> (((8u & 3u) << 3) | (~x & 7u))) & 1u;
        CHECK(px(1, x, 8) == (on ? 0x07e0u : base565));
    }
    /* 8. chroma range (intersection; a Voodoo2 register, cvgregs.h): a
     * colour inside every channel's range fails; Voodoo Graphics compares
     * with the key alone (sst.h has no chromaRange) */
    fbi(VR_FBZMODE, fbz | VD_ENCHROMAKEY);
    fbi(VR_CHROMAKEY, 0x000000u);
    fbi(VR_CHROMARANGE, VD_ENCHROMARANGE | 0x7f7f7fu);
    fbi(VR_LFBMODE, 5u | LFB_BACK | LFB_PIPE);
    lfb32(0, 9, 0xff646464u);                             /* (100,100,100): inside, keyed out */
    lfb32(1, 9, 0xffc86464u);                             /* (200,100,100): red outside */
    CHECK(px(1, 0, 9) == (cvg ? base565 : to565(100, 100, 100)) && px(1, 1, 9) == to565(200, 100, 100));
    /* 9. fbzMode Y origin flips the store about yOrigin */
    fbi(VR_FBZMODE, fbz | (1u << 17));
    fbi(VR_LFBMODE, 0u | LFB_BACK | LFB_PIPE);
    lfb16(3, 470, 0x001fu);
    CHECK(px(1, 3, 9) == 0x001fu);
    /* 10. Manufacturer LFB alpha routing: explicit alpha beats zaColor
     * and stale triangle startA. RGB565 instead takes zaColor alpha. */
    fbi(VR_FBZMODE, fbz);
    fbi(VR_CHROMARANGE, 0);
    fbi(VR_FOGMODE, FOG_ON | FOG_ALPHA);
    fbi(VR_ZACOLOR, 0xc400ffffu);
    freg(VR_A, 250.0f);
    fbi(VR_LFBMODE, 5u | LFB_BACK | LFB_PIPE);
    const unsigned alphas[] = {0, 64, 127, 255};
    for (unsigned i=0; i<4; i++) {
        lfb32(i,10,(alphas[i] << 24) | 40u << 16 | 80u << 8 | 120u);
        CHECK(px(1,i,10) == fogged(C,F,FOG_ON,alphas[i]));
    }
    fbi(VR_LFBMODE, LFB_BACK | LFB_PIPE);
    for (unsigned i=0; i<4; i++) {
        fbi(VR_ZACOLOR, alphas[i] << 24 | 0xffffu);
        lfb16(i,11,c565);
        CHECK(px(1,i,11) == fogged(widened,F,FOG_ON,alphas[i]));
    }
    /* ARGB1555 bit replication, with and without explicit per-pixel Z. */
    uint32_t c555 = 5u << 10 | 10u << 5 | 15u;
    int32_t widened555[3] = {w5(5),w5(10),w5(15)};
    for (unsigned z=0; z<2; z++) {
        fbi(VR_LFBMODE, (z ? 14u : 2u) | LFB_BACK | LFB_PIPE);
        for (unsigned a=0; a<2; a++) {
            uint32_t value = c555 | (a << 15);
            if (z) lfb32(a,12+z,0x24680000u | value);
            else lfb16(a,12+z,value);
            CHECK(px(1,a,12+z) == fogged(widened555,F,FOG_ON,a ? 255 : 0));
        }
    }
    /* 11. Integer W is zero even when fractional W, stored depth and
     * WSELECT differ. Table fog above still observes those fractions. */
    if (cvg) for (unsigned select=0; select<2; select++) {
        fbi(VR_FOGMODE, FOG_ON | FOG_ALPHA | FOG_Z);
        fbi(VR_ZACOLOR, 0xff00f123u);
        fbi(VR_LFBMODE, 12u | LFB_BACK | LFB_PIPE | (select << 14));
        for (unsigned z=0; z<2; z++) {
            lfb32(z,14+select,(z ? 0xffff0000u : 0u) | c565);
            CHECK(px(1,z,14+select) == fogged(widened,F,FOG_ON,0));
        }
    }
    CHECK(m.unmodelled == 0 && m.lfb_pipeline > 0);
    vm_free(&m);
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "all";
    for (int cvg = 0; cvg < 2; cvg++) {
        int before = failures;
        if (!strcmp(which, "all") || !strcmp(which, "texture")) scenario_texture(cvg);
        if (!strcmp(which, "all") || !strcmp(which, "fog")) scenario_fog(cvg);
        if (!strcmp(which, "all") || !strcmp(which, "lfb")) scenario_lfb(cvg);
        fprintf(stderr, "voodoo-model %s %s: %s\n", cvg ? "cvg" : "sst1", which, failures != before ? "FAIL" : "PASS");
    }
    return failures ? 1 : 0;
}
