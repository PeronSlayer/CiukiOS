/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-tridentxp round 2). Independent of the client
 * encoder (sdk/mesa-historical/trident_xp.c) and free of FP. Every field is
 * the one the record grammar of docs/design/trident-blade-3d-commands.md
 * fixes; everything else (texture unit, stipple, 2D engine, partial
 * vertices/strips, DMA engine registers) is refused. Round 3 admits the
 * vendor's one-pixel lines and points and per-vertex fog (C:lines, C:points,
 * C:fog, C:fog2, C:fogexp2). Round 7: textured lines (stippled too) and
 * points, the one-pixel point grid of a wide point, BLEND on A8L8/I8.
 * Round 8: the second texture unit (GL_ARB_multitexture) as the ICD drives
 * it: the two-unit blocks with the shared level slots, 0x2c04 bit 9, the
 * second U/V pair and draw word bit 4. */
#include "trident_xp_verify.h"
#include <ciuki/abi.h>

#define TAG(reg) (0x7f88000fu | (((uint32_t)(reg) - 0x2000u) >> 2) << 4)
#define EN_BASE  0x028400c0u
#define EN_ZTEST (1u << 20)
#define EN_ZMASK (1u << 19)
#define EN_ATEST (1u << 15)
#define EN_BLEND (1u << 1)
#define EN_FOG   (1u << 2)
#define EN_LSTIP (1u << 11)   /* round 4: line stipple (C:linestipple) */
#define EN_PSTIP (1u << 12)   /* round 4: polygon stipple (C:stipple, pstip:) */
#define EN_TEX   0x00000500u  /* round 5: texture unit (bits 8 and 10, tex:) */
#define EN_TEX1  0x00000200u  /* round 8: texture unit 1 (bit 9, mtri:) */
#define STRIP_MAX 256u        /* = GPUHIST_TRIDENT_XP_STRIP_MAX of the builder */
#define GRID_MAX  64u         /* round 7: 8 x 8 one-pixel points of a wide point (= the builder's size limit) */

/* Round 5: surfaces anywhere in the card's 16 MiB (lead decision 2: the 2D fill trusts the hardware); the 3D
 * registers 0x2c50/0x2c24 keep bases below 8 MiB (XP_3D_LIMIT, exact-chip item 6). */
#define XP_3D_LIMIT   0x800000u
#define XP_FILL_LIMIT 0x1000000u
static int owned(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_surface *s)
{
    return s->owner == b->owner && s->generation == b->generation &&
        (s->cpp == 2 || s->cpp == 4) && s->pitch % s->cpp == 0 && !(s->pitch & 15) &&
        s->pitch <= 8192 && s->pitch / s->cpp >= b->width && s->bytes &&
        (uint64_t)s->pitch * b->height <= s->bytes && !(s->offset & 15) && s->offset < XP_FILL_LIMIT &&
        b->framebuffer_bytes > 4096 && s->offset <= b->framebuffer_bytes - 4096 &&
        s->bytes <= b->framebuffer_bytes - 4096 - s->offset;
}

static int disjoint(const struct gpuhist_trident_surface *a, const struct gpuhist_trident_surface *c)
{
    return !a->bytes || !c->bytes || (uint64_t)a->offset + a->bytes <= c->offset ||
        (uint64_t)c->offset + c->bytes <= a->offset;
}

static int binding(const struct gpuhist_trident_binding *b)
{
    if (!b || !b->owner || !b->generation) return -EINVAL;
    if (!gpuhist_trident_xp_engine(b->device)) return -EOPNOTSUPP;
    if (!b->width || !b->height || b->width > 2047 || b->height > 2047 ||
        b->x1 >= b->x2 || b->y1 >= b->y2 || b->x2 > b->width || b->y2 > b->height ||
        !owned(b, &b->colour)) return -EINVAL;
    if (b->back.bytes && (!owned(b, &b->back) || b->back.cpp != b->colour.cpp ||
                          b->back.pitch != b->colour.pitch || !disjoint(&b->back, &b->colour)))
        return -EINVAL;
    if (b->depth.bytes && (!owned(b, &b->depth) || !disjoint(&b->depth, &b->colour) ||
                           !disjoint(&b->depth, &b->back)))
        return -EINVAL;
    return 0;
}

/* Nonnegative finite binary32 bound in eighths (bit order = numeric order). */
static uint32_t bound(unsigned eighths)
{
    unsigned bit = 0;
    for (unsigned n = eighths; n >>= 1;) ++bit;
    return ((bit + 124u) << 23) | ((eighths << (23u - bit)) & 0x7fffffu);
}

static int value_in(uint32_t bits, uint32_t limit)
{
    if (bits == 0x80000000u) bits = 0;   /* IEEE -0 */
    return bits <= limit;                /* refuses sign, NaN and Inf too */
}
/* round 6 (lead decision 4): a triangle vertex coordinate in [-0.5 - 2^-11, limit] (the vendor's half-pixel offset and
 * its 2^-11 y bias; negative binary32 values order by magnitude, -0.5 - 2^-11 = 0xbf002000) */
static int tri_value_in(uint32_t bits, uint32_t limit)
{
    return value_in(bits, limit) || (bits >= 0x80000000u && bits <= 0xbf002000u);
}

/* round 5: a textured vertex X Y [Z] W ARGB [fog] U V: W positive, finite and normal; U and V finite with |c| < 32768
 * (the texture repeats, so any coordinate addresses only the texture's own texels). */
static int xp_uv(uint32_t bits) { return (bits & 0x7fffffffu) < 0x47000000u; }
/* round 8: U1, V1 after U, V when texture unit 1 is on (the same bound) */
static int xp_texcoords(const uint32_t *q, unsigned z, unsigned fog, unsigned tex1)
{
    const uint32_t wv = q[2 + z];
    return wv >= 0x00800000u && wv < 0x7f800000u && xp_uv(q[4 + z + fog]) && xp_uv(q[5 + z + fog]) &&
           (!tex1 || (xp_uv(q[6 + z + fog]) && xp_uv(q[7 + z + fog])));
}
static int factor(uint32_t code, int source)
{
    switch (code) {
    case 0x0000: case 0x4100: case 0x0820: case 0x4920: case 0x0c40: case 0x4d40: return 1;
    case 0x0420: case 0x4520: return !source;            /* SRC_COLOR family */
    case 0x1040: case 0x5140: case 0x1500: return source; /* DST_COLOR family, SATURATE */
    default: return 0;
    }
}

static int reg(const uint32_t *w, uint32_t r) { return w[0] == TAG(r); }

/* fx-tridentxp round 8 (mtri: with texdef:1 x environment x format captures): unit 1's (format byte, 0x2d10 alpha bit,
 * 0x2d14 combiner) triples. Not admitted, as the builder: DECAL on A/L/LA/I (the ICD disables the unit), REPLACE and
 * BLEND on A8 (the vendor's words depart from GL; the glue sends MODULATE for A8 BLEND). */
#define A19 0x00080000u
#define B26 0x04000000u
static const uint32_t xp_tex1_triples[][3] = {
    /* MODULATE: 4444, 565, 1555, A8, L8, A8L8, I8 */
    {0x8c, A19, 0x00108214u}, {0x84, B26, 0x00108212u}, {0x88, A19, 0x00108214u}, {0x40, A19, 0x04008414u},
    {0x20, B26, 0x00108212u}, {0x28, A19, 0x00108214u}, {0x30, A19, 0x00108214u},
    /* DECAL: 4444, 565, 1555 */
    {0x8c, B26, 0x0ca84412u}, {0x84, B26, 0x04004212u}, {0x88, B26, 0x0ca84412u},
    /* REPLACE: 4444, 565, 1555, L8, A8L8, I8 */
    {0x8c, B26, 0x04004224u}, {0x84, B26, 0x04004212u}, {0x88, B26, 0x04004224u}, {0x20, B26, 0x04004212u},
    {0x28, B26, 0x04004224u}, {0x30, B26, 0x04004224u},
    /* BLEND: 4444, 1555, 565, L8, A8L8, I8 */
    {0x8c, A19, 0x04d08214u}, {0x88, A19, 0x04d08214u}, {0x84, B26, 0x04d08212u}, {0x20, B26, 0x04d08212u},
    {0x28, B26, 0x04d08212u}, {0x30, B26, 0x04d08212u}};
static unsigned xp_bpt(uint32_t fbyte) { return fbyte == 0x40u || fbyte == 0x20u || fbyte == 0x30u ? 1u : 2u; }
static unsigned xp_size(unsigned log2) { return log2 << 12 | 1u << log2; }
/* One placed level: size fields, pitch (width x bytes per texel) and extent inside the owner's texture surface. */
static int xp_level_ok(const struct gpuhist_trident_surface *t, uint32_t base, uint32_t pitch, uint32_t wf, uint32_t hf,
                       unsigned lw, unsigned lh, unsigned level, unsigned bpt)
{
    const unsigned ll = lw > level ? lw - level : 0, lhh = lh > level ? lh - level : 0;
    return wf == xp_size(ll) && hf == xp_size(lhh) && pitch == (1u << ll) * bpt && !(base & 1u) && base >= t->offset &&
           (uint64_t)base + (uint64_t)pitch * (1u << lhh) <= (uint64_t)t->offset + t->bytes;
}
/* The vendor's slot sharing of two units (round 8; the builder's gpuhist_trident_xp_unit_slots, written again here
 * from the design record): `full` when either unit is mipmapped or has different minify and magnify filters. */
static void xp_slots(unsigned full, unsigned lmax0, unsigned lmax1, unsigned *offset, unsigned *last0, unsigned *last1,
                     unsigned *span0, unsigned *span1)
{
    unsigned a = 0, c = 0;
    if (full) {
        a = lmax0; c = lmax1;
        if (a + c > 10) {
            const unsigned e = a + c - 9, d = e / 2;
            a -= d; c -= d;
            if (e & 1) { if (a > c) --a; else if (c > a) --c; }
        }
    }
    *offset = a + 1; *last0 = full ? a : 0; *last1 = a + 1 + c; *span0 = a + 1; *span1 = c + 1;
}
/* fx-tridentxp round 5: the two texture blocks of a textured triangle, in the ICD's register order (tex: captures,
 * docs/design/trident-blade-3d-commands.md "XP texture unit"). Admitted (0x2d00 bits 31-8, 0x2d04) pairs: MODULATE,
 * DECAL (565, 4444, 1555) and REPLACE (all but A8) for the seven texel formats; each level's base, row pitch
 * (width x bytes per texel) and size fields consistent with 0x2dc8, every level inside the owner's texture surface.
 * Round 6: BLEND (4444, 1555, 565, L8) with its environment colour in 0x2d08 and 0x2d2c (0x2d08 carries it in every
 * environment, a plain colour), and the GL_CLAMP bits 1 (s) and 4 (t) of the 0x2d00 low byte. Round 8: the second unit
 * (0x2d0c format byte nonzero): its triple, filter (0x2d34), wrap (block 2's 0x2d00), slot offset and edge bits
 * (0x2d38), sizes (0x2dc8 bits 27-24, 19-16) and reciprocals (0x2dd8), and the exact shared-slot layout of the vendor
 * (both units' levels, nothing else). Returns the word count; *units = 1 or 2. */
#define XP_TEX_WORDS 104u
static const uint32_t xp_tex_pairs[][2] = {
    /* BLEND (round 6, texenvcolor: captures): 4444, 1555, 565, L8; round 7: the vendor's A8L8 and I8 words */
    {0x00208c00u, 0x04d01214u}, {0x00208800u, 0x04d01214u}, {0x10008400u, 0x04d01212u}, {0x10002000u, 0x04d01212u},
    {0x10002800u, 0x04d01212u}, {0x10003000u, 0x04d01212u},
    /* MODULATE: 4444, 565, 1555, A8, L8, A8L8, I8 */
    {0x00208c00u, 0x00101204u}, {0x10008400u, 0x00101212u}, {0x00208800u, 0x00101204u}, {0x00204000u, 0x04001114u},
    {0x10002000u, 0x00101212u}, {0x00202800u, 0x00101204u}, {0x00203000u, 0x00101204u},
    /* DECAL: 4444, 565, 1555 */
    {0x10008c00u, 0x0ca82112u}, {0x10008400u, 0x04002212u}, {0x10008800u, 0x0ca82112u},
    /* REPLACE: 4444, 565, 1555, L8, A8L8, I8 */
    {0x10008c00u, 0x04002224u}, {0x10008400u, 0x04002212u}, {0x10008800u, 0x04002224u}, {0x10002000u, 0x04002212u},
    {0x10002800u, 0x04002224u}, {0x10003000u, 0x04002224u}};
static int xp_texture_block(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned left, unsigned *units)
{
    static const uint16_t order[52] = {
        0x2d00, 0x2d94, 0x2d04, 0x2d08, 0x2d0c, 0x2d10, 0x2d28, 0x2d2c, 0x2d30, 0x2d38,
        0x2d50, 0x2d54, 0x2d58, 0x2d5c, 0x2d60, 0x2d64, 0x2d68, 0x2d6c, 0x2d70, 0x2d74, 0x2d78, 0x2d7c,
        0x2d80, 0x2d98, 0x2db0, 0x2d84, 0x2d9c, 0x2db4, 0x2d88, 0x2da0, 0x2db8, 0x2d8c, 0x2da4, 0x2dbc,
        0x2d90, 0x2da8, 0x2dc0, 0x2d94, 0x2dac, 0x2dc4, 0x2dc8, 0x2dd4,
        0x2d00, 0x2d04, 0x2d0c, 0x2d10, 0x2d14, 0x2d28, 0x2d34, 0x2d38, 0x2dc8, 0x2dd8};
    const struct gpuhist_trident_surface *t = &b->texture;
    if (left < XP_TEX_WORDS || !t->bytes || t->owner != b->owner || t->generation != b->generation ||
        t->offset >= XP_FILL_LIMIT || t->bytes > XP_FILL_LIMIT - t->offset ||
        (uint64_t)t->offset + t->bytes > (uint64_t)b->framebuffer_bytes - 4096u)
        return -EINVAL;
    uint32_t v[52];
    for (unsigned i = 0; i < 52; ++i) {
        if (!reg(w + 2 * i, order[i])) return -EINVAL;
        v[i] = w[2 * i + 1];
    }
    const uint32_t fw = v[0] & ~0xffu, ew = v[2];
    unsigned pair = 0, found = 0;
    for (; pair < sizeof(xp_tex_pairs) / sizeof(*xp_tex_pairs); ++pair)
        if (xp_tex_pairs[pair][0] == fw && xp_tex_pairs[pair][1] == ew) { found = 1; break; }
    const unsigned bpt = xp_bpt(fw >> 8 & 0xffu);
    const uint32_t filter = v[8], sizes = v[40], f1byte = v[4] & 0xffu;
    const unsigned two = f1byte != 0;
    const unsigned lw = sizes >> 28, lh = sizes >> 20 & 15u, lw1 = sizes >> 24 & 15u, lh1 = sizes >> 16 & 15u;
    const unsigned mip = filter >> 24 & 3u, minl = filter >> 16 & 9u, magl = filter >> 10 & 9u;
    const unsigned lmax = lw > lh ? lw : lh, chain = lmax + 1;
    if (!found || lw > 8 || lh > 8 || mip == 3 || (minl != 0 && minl != 9) || (magl != 0 && magl != 9) ||
        (filter & ~0xf3092400u) || (sizes & 0x0000ff00u) != 0 || (sizes & 0xffu) != 0xffu ||
        v[41] != ((4096u / ((1u << lw) < 4 ? 4u : (1u << lw))) << 16 | ((1u << lh) >= 8 ? 4096u >> lh : 4u)))
        return -EINVAL;
    /* unit 1's triple and fields */
    uint32_t alpha1 = 0, ew1 = 0, wrap1 = 0, edge1 = 0, filter1 = 0;
    unsigned mip1 = 0, minl1 = 0, magl1 = 0, lmax1 = 0, bpt1 = 0;
    if (two) {
        alpha1 = v[5] & (A19 | B26);
        ew1 = v[46];
        unsigned ok = 0;
        for (unsigned k = 0; k < sizeof(xp_tex1_triples) / sizeof(*xp_tex1_triples) && !ok; ++k)
            ok = xp_tex1_triples[k][0] == f1byte && xp_tex1_triples[k][1] == alpha1 && xp_tex1_triples[k][2] == ew1;
        filter1 = v[48];
        mip1 = filter1 >> 24 & 3u; minl1 = filter1 >> 16 & 9u; magl1 = filter1 >> 10 & 9u;
        lmax1 = lw1 > lh1 ? lw1 : lh1;
        bpt1 = xp_bpt(f1byte);
        wrap1 = v[42] & 0x7fu;
        edge1 = v[9] & 0x00ffffffu;
        if (!ok || (v[4] & ~0xffu) != 0x30000000u || lw1 > 8 || lh1 > 8 || mip1 == 3 || (minl1 != 0 && minl1 != 9) ||
            (magl1 != 0 && magl1 != 9) || (filter1 & ~0xf30925e0u) || (wrap1 & 0x6du) != 0x09u ||
            edge1 != (minl1 ? (wrap1 >> 1 & 1u) << 15 | (wrap1 >> 4 & 1u) << 14 : 0) ||
            v[51] != ((4096u / ((1u << lw1) < 4 ? 4u : (1u << lw1))) << 16 | 4096u / ((1u << lh1) < 4 ? 4u : (1u << lh1))))
            return -EINVAL;
    } else if ((sizes & 0x0f0f0000u) || v[4] != 0x30000000u || v[9] || v[46] || v[48] || v[51]) return -EINVAL;
    /* round 6: GL_CLAMP with a linear minification filter also sets 0x2d10 bit 15 (s) / 14 (t), in both blocks */
    const uint32_t edge = 0xc0000000u | (minl ? (v[0] >> 1 & 1u) << 15 | (v[0] >> 4 & 1u) << 14 : 0) | alpha1;
    const int blend = (ew >> 16) == 0x04d0u || (two && (ew1 >> 16) == 0x04d0u);
    if ((v[0] & 0xedu) != 0x09u || v[1] != 0x20002000u || v[5] != edge || v[6] || v[7] != (blend ? v[3] : 0) ||
        v[42] != (fw | 0x80u | wrap1) || v[43] != ew || v[44] != v[4] || v[45] != edge || v[47] || v[49] != v[9] ||
        v[50] != sizes)
        return -EINVAL;
    if (!two) {
        if ((filter >> 28) != (mip || (minl != 0) != (magl != 0) ? lmax : 0u)) return -EINVAL;
        /* levels: present while the width field is set; level l of a w x h map is max(w >> l, 1) x max(h >> l, 1) */
        unsigned levels = 0;
        for (unsigned l = 0; l < 12; ++l) {
            const unsigned k = l / 2, sh = l & 1 ? 0 : 16;
            const uint32_t pitch = v[22 + 3 * k] >> sh & 0xffffu, wf = v[23 + 3 * k] >> sh & 0xffffu,
                           hf = v[24 + 3 * k] >> sh & 0xffffu, base = v[10 + l];
            if (!wf) {
                if (pitch || hf || base) return -EINVAL;
                continue;
            }
            if (l != levels || l >= chain) return -EINVAL;   /* contiguous from level 0, at most the full chain */
            if (!xp_level_ok(t, base, pitch, wf, hf, lw, lh, l, bpt)) return -EINVAL;
            ++levels;
        }
        if (!levels || (mip && levels != chain)) return -EINVAL;
        *units = 1;
        return (int)XP_TEX_WORDS;
    }
    /* Round 8: the layout. Read literally (no unit-1 pair with GL_NEAREST minification and GL_LINEAR magnification
     * without mipmaps reaches the words: the ICD then sets 0x90000 in both filters), or as that quirk pair (both
     * filters carry 0x90000, unit 1 magnifies linearly without mipmaps), which is always a full layout. */
    for (unsigned reading = 0; reading < 2; ++reading) {
        unsigned full;
        if (!reading) {
            if (!minl1 && magl1 && !mip1) continue;
            full = mip || (minl != 0) != (magl != 0) || mip1 || (minl1 != 0) != (magl1 != 0);
        } else {
            if (!minl1 || !magl1 || mip1 || !minl) continue;
            full = 1;
        }
        unsigned offset, last0, last1, span0, span1;
        xp_slots(full, lmax, lmax1, &offset, &last0, &last1, &span0, &span1);
        const unsigned keep0 = mip ? span0 : 1, keep1 = mip1 ? span1 : 1;
        if ((filter >> 28) != last0 || (filter1 >> 28) != last1 || (filter1 & 0x1e0u) != (mip1 ? 0 : offset << 5) ||
            (v[9] >> 24) != offset || offset + keep1 > 12)
            continue;
        unsigned bad = 0;
        for (unsigned slot = 0; slot < 12 && !bad; ++slot) {
            const unsigned k = slot / 2, sh = slot & 1 ? 0 : 16;
            const uint32_t pitch = v[22 + 3 * k] >> sh & 0xffffu, wf = v[23 + 3 * k] >> sh & 0xffffu,
                           hf = v[24 + 3 * k] >> sh & 0xffffu, base = v[10 + slot];
            if (slot < keep0) bad = !xp_level_ok(t, base, pitch, wf, hf, lw, lh, slot, bpt);
            else if (slot >= offset && slot - offset < keep1)
                bad = !xp_level_ok(t, base, pitch, wf, hf, lw1, lh1, slot - offset, bpt1);
            else bad = pitch || wf || hf || base;
        }
        if (bad) continue;
        *units = 2;
        return (int)XP_TEX_WORDS;
    }
    return -EINVAL;
}

/* fx-tridentxp round 4: the polygon-stipple table (C:stipple, pstip:): table 3 from entry 0, 32 entries. The
 * entries are a mask with no addressing side effect. */
static int xp_stipple_table(const uint32_t *w, unsigned left)
{
    if (left < 66 || w[1] != 0x00030000u) return -EINVAL;
    for (unsigned k = 0; k < 32; ++k)
        if (!reg(w + 2 + 2 * k, 0x2cc0)) return -EINVAL;
    return 66;
}

/* fx-tridentxp round 4: the 2D solid fill of glClear (C:clear, C:cleardepth, clearsc:; X.Org xp_xaa.c). The 2D
 * engine does not clip here, so the rectangle must lie inside the binding's clip, on an owned 16- or 32-bit
 * colour, back or Z surface (round 5: bases below 16 MiB, lead decision 2). */
static int xp_fill_record(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned left)
{
    if (left < 22) return -EINVAL;
    const struct gpuhist_trident_surface *cand[3] = {&b->colour, &b->back, &b->depth}, *s = 0;
    for (unsigned i = 0; i < 3 && !s; ++i)
        if (cand[i]->bytes && owned(b, cand[i]) && cand[i]->pitch < 16384u && cand[i]->offset < XP_FILL_LIMIT &&
            w[1] == (cand[i]->pitch << 18 | cand[i]->offset >> 4)) s = cand[i];
    if (!s) return -EINVAL;
    const uint32_t cmd = s->cpp == 4 ? 0xf0010202u : 0xf0010102u;
    const unsigned x = w[3] >> 16, y = w[3] & 0xffffu, wd = w[5] >> 16, h = w[5] & 0xffffu;
    if (!reg(w + 2, 0x2138) || !reg(w + 4, 0x2140) || !reg(w + 6, 0x2128) || w[7] != 0x00004000u ||
        !reg(w + 8, 0x215c) || w[9] != 0xffffffffu || !reg(w + 10, 0x2158) ||
        !reg(w + 12, 0x2124) || w[13] != cmd ||
        !reg(w + 14, 0x2140) || w[15] != 0x00010001u || !reg(w + 16, 0x2124) || w[17] != cmd ||
        !reg(w + 18, 0x2140) || w[19] != 0x00010001u || !reg(w + 20, 0x2124) || w[21] != cmd)
        return -EINVAL;
    if (s->cpp == 2 && (w[11] >> 16) && (w[11] >> 16) != (w[11] & 0xffffu)) return -EINVAL;
    if (!wd || !h || x < b->x1 || y < b->y1 || x >= b->x2 || y >= b->y2 || wd > b->x2 - x || h > b->y2 - y)
        return -EINVAL;
    return 22;
}

/* `tex_loaded`: a verified texture load (the two blocks) precedes in the same stream (round 6, lead decision 3); round 8:
 * the number of units that load set up (1 or 2), which a record without blocks must use exactly. */
static int xp_record_words(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned left,
                           unsigned *tex_loaded)
{
    if (!w || left < 2) return -EINVAL;
    if (reg(w, 0x2cbc)) return xp_stipple_table(w, left);
    if (reg(w, 0x2150)) return xp_fill_record(b, w, left);
    if (left < 14) return -EINVAL;
    const struct gpuhist_trident_surface *s = &b->colour;
    if (b->back.bytes && w[1] == b->back.offset) s = &b->back;
    const uint32_t mask = s->cpp == 4 ? 0xffffffffu : 0x00f8fcf8u;
    if (!reg(w, 0x2c50) || w[1] != s->offset || s->offset >= XP_3D_LIMIT ||
        !reg(w + 2, 0x2c54) || w[3] != (0x0c000000u | (s->cpp == 4 ? 0x330000u : 0x110000u) | s->pitch) ||
        !reg(w + 4, 0x2c80) || w[5] != (0x20008000u | b->y1 << 16 | b->y2) ||
        !reg(w + 6, 0x2c84) || w[7] != (b->x1 << 16 | b->x2) ||
        !reg(w + 8, 0x2c94) || w[9] != mask || !reg(w + 10, 0x2c04))
        return -EINVAL;
    const uint32_t en = w[11];
    if ((en & ~(EN_ZTEST | EN_ZMASK | EN_ATEST | EN_BLEND | EN_FOG | EN_LSTIP | EN_PSTIP | EN_TEX | EN_TEX1)) != EN_BASE ||
        ((en & EN_TEX) && (en & EN_TEX) != EN_TEX) || ((en & EN_TEX1) && (en & EN_TEX) != EN_TEX) ||
        ((en & EN_ZMASK) && !(en & EN_ZTEST)) || ((en & EN_LSTIP) && (en & EN_PSTIP))) return -EINVAL;
    const unsigned z = !!(en & EN_ZTEST);
    unsigned at = 12;
    if (z) {
        const struct gpuhist_trident_surface *d = &b->depth;
        if (!d->bytes || d->offset >= XP_3D_LIMIT || left < at + 4 || !reg(w + at, 0x2c24) ||
            w[at + 1] != d->offset ||
            !reg(w + at + 2, 0x2c28) ||
            (w[at + 3] & 0x1fffffffu) != ((d->cpp == 4 ? 0x20000u : 0) | d->pitch))
            return -EINVAL;
        at += 4;
    }
    if (en & EN_ATEST) {
        if (left < at + 2 || !reg(w + at, 0x2c34) || (w[at + 1] & 0x1f00ffffu)) return -EINVAL;
        at += 2;
    }
    if (en & EN_BLEND) {
        if (left < at + 2 || !reg(w + at, 0x2c3c) ||
            !factor(w[at + 1] >> 16, 1) || !factor(w[at + 1] & 0xffffu, 0)) return -EINVAL;
        at += 2;
    }
    const unsigned fog = !!(en & EN_FOG);
    if (fog) {
        /* colour, start, linear scale: plain values with no addressing side effect; start and scale must be
         * finite (exponent field not all ones) as the vendor's floats are */
        if (left < at + 6 || !reg(w + at, 0x2c0c) || !reg(w + at + 2, 0x2c10) || !reg(w + at + 4, 0x2c14) ||
            (w[at + 3] & 0x7f800000u) == 0x7f800000u || (w[at + 5] & 0x7f800000u) == 0x7f800000u)
            return -EINVAL;
        at += 6;
    }
    const unsigned lstip = !!(en & EN_LSTIP);
    if (lstip) {
        /* round 4: pattern << 16 | factor 1..256 (line:..:3:a5c3 -> 0xa5c30003) */
        if (left < at + 2 || !reg(w + at, 0x2c8c) || !(w[at + 1] & 0xffffu) || (w[at + 1] & 0xffffu) > 256)
            return -EINVAL;
        at += 2;
    }
    const unsigned tex = !!(en & EN_TEX), tex1 = !!(en & EN_TEX1), units = tex + tex1;
    if (tex && left > at && reg(w + at, 0x2d00)) {
        unsigned loaded = 0;
        const int k = xp_texture_block(b, w + at, left - at, &loaded);
        if (k < 0) return k;
        if (loaded != units) return -EINVAL;   /* round 8: the enables name exactly the units the blocks set up */
        at += (unsigned)k;
        *tex_loaded = loaded;
    } else if (tex && *tex_loaded != units) return -EINVAL;   /* the units hold nothing this stream verified */
    const unsigned per = 3 + z + fog + 3 * tex + 2 * tex1, fogi = 3 + z + tex;
    if (left < at + 2) return -EINVAL;
    const uint32_t format = 0xffc32000u | (z ? 0x8000u : 0) | (fog ? 0x1000u : 0) | (tex ? 0x4c00u : 0) |
                            (tex1 ? 0x0300u : 0);
    const uint32_t uv1 = tex1 ? 0x10u : 0;   /* round 8: draw word bit 4 with the second U/V pair (mtri:, mprim:) */
    unsigned vertices;
    if (w[at] == (format | 0x20u) && w[at + 1] == (0xffe08081u | uv1) && !lstip) vertices = 3;   /* triangle */
    /* round 7 (tline:, tpoint:, enable:0x0B24 with tline:): lines (stippled too) and points may be textured */
    else if (w[at] == (format | 0x10u) && !(en & EN_PSTIP) &&
             (w[at + 1] == (0xffe88081u | uv1) || (lstip && w[at + 1] == (0xfff88081u | uv1)))) vertices = 2;   /* line */
    else if (w[at] == format && w[at + 1] == (0xffe08081u | uv1) && !lstip && !(en & EN_PSTIP)) vertices = 1;  /* point */
    else return -EINVAL;
    if (left < at + 2 + vertices * per) return -EINVAL;
    at += 2;
    /* round 5: y up to height + 1/8 (upstream's top row; the builder's bound) */
    const uint32_t xmax = bound(b->width * 8), ymax = bound(b->height * 8 + 1);
    for (unsigned i = 0; i < vertices; ++i, at += per) {
        if (!(vertices == 3 ? tri_value_in(w[at], xmax) && tri_value_in(w[at + 1], ymax) :
                              value_in(w[at], xmax) && value_in(w[at + 1], ymax)) ||
            (z && !value_in(w[at + 2], 0x3f800000u)) ||
            (fog && (w[at + fogi] & 0x00ffffffu)) ||   /* fog factor only, no specular */
            (tex && !xp_texcoords(w + at, z, fog, tex1))) return -EINVAL;
    }
    /* round 7 (ps:N,point:, ps:3,tpoint:): the further one-pixel points of a wide point, each the record's own
     * format word, a full draw word and one vertex, at most GRID_MAX points in the record */
    for (unsigned k = 1; vertices == 1 && k < GRID_MAX && left > at && w[at] == format; ++k) {
        if (left < at + 2 + per || w[at + 1] != (0xffe08081u | uv1)) return -EINVAL;
        const uint32_t *q = w + at + 2;
        if (!value_in(q[0], xmax) || !value_in(q[1], ymax) || (z && !value_in(q[2], 0x3f800000u)) ||
            (fog && (q[fogi] & 0x00ffffffu)) || (tex && !xp_texcoords(q, z, fog, tex1))) return -EINVAL;
        at += 2 + per;
    }
    /* round 4: strip/fan continuations after a triangle (stripn:, fann:), each one draw word and one vertex */
    for (unsigned k = 3; vertices == 3 && k < STRIP_MAX && left > at &&
                         (w[at] == (0xffe07081u | uv1) || w[at] == (0xffe03881u | uv1)); ++k) {
        if (left < at + 1 + per) return -EINVAL;
        const uint32_t *q = w + at + 1;
        if (!tri_value_in(q[0], xmax) || !tri_value_in(q[1], ymax) || (z && !value_in(q[2], 0x3f800000u)) ||
            (fog && (q[fogi] & 0x00ffffffu)) || (tex && !xp_texcoords(q, z, fog, tex1))) return -EINVAL;
        at += 1 + per;
    }
    return (int)at;
}

int gpuhist_trident_xp_record_words(const struct gpuhist_trident_binding *b,
                                    const uint32_t *w, unsigned left)
{
    int e = binding(b);
    if (e) return e;
    unsigned tex_loaded = 0;   /* one record alone: a textured record must carry its texture load */
    return xp_record_words(b, w, left, &tex_loaded);
}

int gpuhist_trident_xp_verify(const struct gpuhist_trident_binding *b,
                              const uint32_t *words, unsigned count)
{
    int e = binding(b);
    if (e) return e;
    if (!words || !count || count > GPUHIST_TRIDENT_XP_MAX_WORDS) return -EINVAL;
    unsigned tex_loaded = 0;   /* round 6: per stream, as the stipple table; another client may run in between */
    for (unsigned at = 0; at < count;) {
        int n = xp_record_words(b, words + at, count - at, &tex_loaded);
        if (n < 0) return n;
        at += (unsigned)n;
    }
    return 0;
}
