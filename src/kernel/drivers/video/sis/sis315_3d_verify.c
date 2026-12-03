/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 rounds 2-7). Every rule cites the section of
 * docs/design/sis315-3d-commands.md that defines it. The register list is closed: a register the
 * renderer does not write is refused, whatever its value. */
#include "sis315_3d_verify.h"
#include <ciuki/abi.h>

enum {
    SEEN_ENABLE = 1u << 0, SEEN_STATE = 1u << 1, SEEN_ZCTL = 1u << 2, SEEN_ZADDR = 1u << 3,
    SEEN_CCTL = 1u << 4, SEEN_CADDR = 1u << 5, SEEN_CLIPY = 1u << 6, SEEN_CLIPX = 1u << 7,
    SEEN_PRIM = 1u << 8, SEEN_VSIZE = 1u << 9, SEEN_VMASK = 1u << 10, SEEN_VFMT = 1u << 11,
    SEEN_CMASK = 1u << 12, SEEN_PRE = 1u << 13, SEEN_VFMT_HI = 1u << 14,
    SEEN_9400 = 1u << 15, SEEN_9A00 = 1u << 16, SEEN_9A04 = 1u << 17,
    SEEN_VIEW0 = 1u << 20, /* six bits: 0x9408..0x941C */
};
#define SEEN_DRAW (SEEN_ENABLE | SEEN_STATE | SEEN_CCTL | SEEN_CADDR | SEEN_CLIPY | SEEN_CLIPX | \
                   SEEN_PRIM | SEEN_VSIZE | SEEN_VMASK | SEEN_VFMT | SEEN_CMASK | SEEN_PRE | (0x3fu << 20))
#define TEX_FORMAT (1u << 16)
#define TEX_SIZE (1u << 17)
#define TEX_FILTER (1u << 18)

#define ENABLE_BLEND 0x2u
#define ENABLE_FOG 0x8u
#define ENABLE_CULL 0x800u
#define ENABLE_TEX1 0x1600u
#define ENABLE_TEX2 0x2600u
#define ENABLE_TEXMASK 0x3600u
#define ENABLE_BITMAP1 0x1400u /* spec 7.3: the bitmap quad's unit 0 (no bit 9) */
#define ENABLE_BITMAP2 0x3400u /* the same with unit 1 enabled */
#define STATE_BITMAP 0x10000000u
#define ENABLE_ALPHA 0x20000u
#define ENABLE_ZTEST 0x80000u
#define ENABLE_ZWRITE 0x100000u
#define ENABLE_STENCIL 0x400000u
#define ENABLE_SPECULAR330 0x10u /* round 9: class 0x800's separate specular colour (spec 5.1) */
#define STATE_SPECULAR 0x40000u  /* round 9: the separate specular colour, 0x8B04 bit 18 */

struct walk {
    const struct sis315_3d_binding *b;
    struct sis315_3d_vstate s;
    uint16_t matrix_seen;
};

static int finite32(uint32_t bits) { return ((bits >> 23) & 0xffu) != 0xffu; }
static int pow2(unsigned v) { return v && !(v & (v - 1u)); }
static int class325(const struct walk *w) { return w->b->chip_class == SIS315_3D_CLASS_325; }

static int surface_ok(const struct sis315_3d_binding *b, const struct sis315_3d_surface *s)
{
    return (s->bpp == 16 || s->bpp == 32) && s->pitch && !(s->pitch & 63u) && s->pitch / 4u <= 0xfffu &&
           s->pitch >= b->width * (s->bpp / 8u) && !(s->offset & 15u) && s->offset < b->vram_bytes &&
           (uint64_t)s->pitch * b->height <= b->vram_bytes - s->offset;
}

static int disjoint(uint64_t a, uint64_t an, uint64_t c, uint64_t cn) { return a + an <= c || c + cn <= a; }

int sis315_3d_binding_valid(const struct sis315_3d_binding *b)
{
    uint64_t c0, c1, d;
    if (!b || (b->chip_class != SIS315_3D_CLASS_325 && b->chip_class != SIS315_3D_CLASS_330) ||
        !b->width || !b->height || b->width > 2048 || b->height > 2048 || !b->vram_bytes ||
        !surface_ok(b, &b->colour[0]) || !surface_ok(b, &b->colour[1]) || !surface_ok(b, &b->depth) ||
        b->colour[0].bpp != b->colour[1].bpp || b->colour[0].pitch != b->colour[1].pitch ||
        (b->texture_offset & 63u) || b->texture_bytes < 4096 || b->texture_offset >= b->vram_bytes ||
        b->texture_bytes > b->vram_bytes - b->texture_offset)
        return 0;
    c0 = (uint64_t)b->colour[0].pitch * b->height;
    c1 = (uint64_t)b->colour[1].pitch * b->height;
    d = (uint64_t)b->depth.pitch * b->height;
    if ((b->colour[0].offset != b->colour[1].offset && !disjoint(b->colour[0].offset, c0, b->colour[1].offset, c1)) ||
        !disjoint(b->colour[0].offset, c0, b->depth.offset, d) ||
        !disjoint(b->colour[1].offset, c1, b->depth.offset, d) ||
        !disjoint(b->colour[0].offset, c0, b->texture_offset, b->texture_bytes) ||
        !disjoint(b->colour[1].offset, c1, b->texture_offset, b->texture_bytes) ||
        !disjoint(b->depth.offset, d, b->texture_offset, b->texture_bytes))
        return 0;
    /* fx-sis315win: a window's session renders only into its own planes. Every address a stream can name
     * is one of the binding's (0x8B28 a colour surface, 0x8B14 the depth surface, the fill packet's
     * destination one of the three, texture levels inside the heap), so the scanout stays out of reach
     * when no surface, the depth tail a one-past clip can write (pitch + 4 bytes, spec 7.2) and the heap
     * overlap it. */
    if (b->windowed) {
        uint64_t s = b->screen_offset, sn = b->screen_bytes;
        if (b->colour[0].offset != b->colour[1].offset || !sn || s + sn > b->vram_bytes ||
            !disjoint(b->colour[1].offset, c1, s, sn) || !disjoint(b->depth.offset, d + b->depth.pitch + 4u, s, sn) ||
            !disjoint(b->texture_offset, b->texture_bytes, s, sn))
            return 0;
    }
    return 1;
}

/* Section 6 constants and Section 5 lighting words: registers with one permitted value per class
 * (0 = no such register in that class). */
static int fixed(const struct walk *w, unsigned reg, uint32_t v)
{
    int c325 = class325(w);
    switch (reg) {
    case 0x8a88: case 0x9940: case 0x994c: return v == 0x3f800000u && (reg == 0x8a88 || !c325);
    case 0x8b38: return v == 0x00008000u;
    case 0x8b60: case 0x8ae4: case 0x8b40: case 0x8b44: case 0x8b48:
    case 0x8c64: case 0x8c68: case 0x8cc4: case 0x8cc8:
        return v == 0;
    case 0x8c60: case 0x8cc0: return v == 0x00030000u;
    case 0x8d3c: case 0x8d40: return v == 0x14515400u;
    case 0x8d4c: case 0x8d50: return v == 0x18c6a000u;
    case 0x8b94: return v == 0x0000f0f0u;
    case 0x8b98: return v == 0xf1111f1fu;
    case 0x8a84: return v == (c325 ? 0x04000000u : 0x84060000u);
    case 0x8b90: return v == (c325 ? 0x00f0f0f0u : 0xfe000000u);
    case 0x9404: { uint32_t base = c325 ? 0x0002a808u : 0x00135008u; return v == base || v == (base & ~8u); }
    case 0x8d60: return v == (c325 ? 2u : 3u);
    /* class 0x800 only */
    case 0x8b9c: return !c325 && v == 0xfe000031u;
    case 0x8a8c: return !c325 && v == 0x40000000u;
    case 0x8e90: return !c325 && v == 0xf8000018u;
    case 0x8aa4: return !c325 && v == 0x0000ffffu;
    case 0x8d78: case 0x8d80: return !c325 && v == 0x3f800000u;
    case 0x8d7c: return !c325 && v == 0x42800000u;
    case 0x9900: case 0x8aa8: case 0x8ad4: case 0x8ad8: case 0x9944: case 0x9948:
        return !c325 && v == 0;
    case 0x8d90: case 0x8d94: return !c325; /* spec 6.5: the units' environment colours */
    case 0x8bb4: case 0x8c14: /* spec 6.4: the unit's texture-invalidate word (exact-chip item E13) */
        return v == 0 || v == 0xffffffffu;
    default:
        if (reg >= 0x8d98 && reg <= 0x8dac) return !c325 && v == 0;
        return -1; /* not a fixed register */
    }
}

/* Spec 6.5: the combiner words of units 0 and 1 (the CiukiOS encoder's tables), the context
 * initialisation values, and class 0x800's disabled unit 1. */
static const uint32_t c325_colour[] = {0x50510500, 0x50560500, 0x60510500, 0x61469401, 0x21461401, 0x51810500,
                                       0x50570500, 0x70510500, 0x71479401, 0x21471401, 0x51c10500};
static const uint32_t c325_alpha[] = {0x50c43000, 0x50d83000, 0x60c43000, 0x2298a001, 0x50c4c000,
                                      0x50dc3000, 0x70c43000, 0x229ca001, 0x50c4d000};
static const uint32_t c330_first[] = {0x00002101, 0x01002101, 0x01006101, 0x01016101, 0};
static const uint32_t c330_second[] = {0x0a008080, 0x0a068080, 0x0c008080, 0x0ae686a6, 0x0ac68692, 0x0ac08680,
                                       0x0a078080, 0x0e008080, 0x0ae787a7, 0x0ac78793, 0x0ac08780, 0x00008080};
static int listed(const uint32_t *list, unsigned n, uint32_t v)
{
    for (unsigned i = 0; i < n; ++i)
        if (list[i] == v) return 1;
    return 0;
}
#define LISTED(l, v) listed(l, sizeof(l) / sizeof((l)[0]), v)

static int combiner(struct walk *w, unsigned reg, uint32_t v)
{
    unsigned unit, word;
    if (reg == 0x8d30) return class325(w) || v == 0; /* class 0x400 environment colour; 0x800: init 0 */
    if (reg == 0x8d34 || reg == 0x8d38 || reg == 0x8d44 || reg == 0x8d48) {
        int colour = reg == 0x8d34 || reg == 0x8d38;
        uint32_t init = colour ? (reg == 0x8d34 ? 0x60510500u : 0x14515400u) : 0x18c6a000u;
        if (v != init && !(colour ? LISTED(c325_colour, v) : LISTED(c325_alpha, v))) return 0;
        if (!class325(w)) return v == init; /* class 0x800 initialisation only */
        unit = reg == 0x8d38 || reg == 0x8d48;
        word = colour ? 0 : 1;
        w->s.comb[unit][word] = v;
        w->s.comb_seen |= 1u << (4 * unit + word);
        return 1;
    }
    if (class325(w) || reg < 0x8db0 || reg > 0x8dfc || (reg & 0xf) > 0xc) return -1;
    switch (reg) {
    case 0x8db0: case 0x8db8: case 0x8df0: case 0x8df8:
        if (!LISTED(c330_first, v)) return 0;
        break;
    case 0x8db4: case 0x8dbc: case 0x8df4: case 0x8dfc:
        if (!LISTED(c330_second, v)) return 0;
        break;
    default:
        return -1;
    }
    unit = (reg & 0xf) >= 8;
    word = ((reg & 0xf) & 4u ? 1u : 0u) + (reg >= 0x8df0 ? 2u : 0u);
    w->s.comb[unit][word] = v;
    w->s.comb_seen |= 1u << (4 * unit + word);
    return 1;
}

/* Section 5: both bounds inclusive. A maximum equal to the drawable's size (one past its last
 * pixel) is admitted here and refused at the draw unless the draw is the 7.2 clear quad, whose
 * clip the ICD writes that way (round 7). */
static int clip(uint32_t v, unsigned limit, int y)
{
    unsigned lo = (v >> 13) & 0x1fffu, hi = v & 0x1fffu;
    if (y && v == 0x60000000u) return 1; /* Section 5: the initialisation value, clip unknown */
    return !(v >> 26) && lo <= hi && hi <= limit;
}

/* Round 7 (spec 7.2): a clip one past the drawable lets a write reach row `height` and column
 * `width` of the depth surface: at most the bytes up to pitch * (height + 1) + 4 after its start.
 * They must belong to the session: inside its texture heap, which the planner places right after
 * the depth surface (sis315_3d_plan). */
static int depth_tail_owned(const struct sis315_3d_binding *b)
{
    uint64_t end = (uint64_t)b->depth.offset + (uint64_t)b->depth.pitch * b->height;
    uint64_t tail_end = end + b->depth.pitch + 4u;
    return b->depth.bpp == 32 && end >= b->texture_offset &&
           tail_end <= (uint64_t)b->texture_offset + b->texture_bytes;
}

/* Spec 6.4: one unit's texture registers (unit 0 at 0x8BA0, unit 1 at 0x8C00). */
static int texture(struct walk *w, unsigned unit, unsigned off, uint32_t v)
{
    const struct sis315_3d_binding *b = w->b;
    struct sis315_3d_vtex *t = &w->s.tex[unit];
    /* Spec 7.3: after a bitmap the ICD writes 0xFFFFFFFF to unit 0's format, filter and size when
     * no texture is bound; the unit then counts as unprogrammed until they are written again. */
    if (!unit && v == 0xffffffffu && (off == 0x00 || off == 0x04 || off == 0x08)) {
        t->seen &= ~(off == 0x00 ? TEX_FORMAT : off == 0x04 ? TEX_FILTER : TEX_SIZE);
        if (off == 0x00) t->format = 0;
        if (off == 0x08) t->size = 0;
        return 1;
    }
    if (off == 0x0c) return !unit && v == 0x80808080u; /* spec 7.3, the bitmap block (E15) */
    if (off == 0x10) return !unit && v == 0;
    if (off == 0x00) {
        static const uint8_t s_modes[4] = {0x01, 0x10, 0x04, 0x44}, t_modes[4] = {0x02, 0x20, 0x08, 0x88};
        uint32_t fmt = v >> 24, wrap = (v >> 16) & 0xffu, stage = v & 0xffu, ok = 0;
        if (v == (unit ? 0x00030000u : 0x00030004u)) { t->format = 0; t->seen |= TEX_FORMAT; return 1; }
        /* Spec 7.3: the bitmap texture, unit 0 only, repeat, one level. */
        if (fmt == 0x62) {
            if (unit || v != (class325(w) ? 0x62030004u : 0x62030001u)) return 0;
            t->format = v; t->seen |= TEX_FORMAT; return 1;
        }
        for (unsigned i = 0; i < 4; ++i)
            for (unsigned j = 0; j < 4; ++j) ok |= wrap == (uint32_t)(s_modes[i] | t_modes[j]);
        if ((fmt != 0x73 && fmt != 0x74 && fmt != 0x63 && fmt != 0x60) || !ok || (v & 0xf000u) ||
            ((v >> 8) & 0xfu) >= SIS315_3D_LEVELS ||
            (unit ? stage != 0 : stage != 1 && !(class325(w) && stage == 4)))
            return 0;
        t->format = v; t->seen |= TEX_FORMAT; return 1;
    }
    if (off == 0x04) {
        if ((v & ~0x00078000u) || ((v >> 16) & 3u) == 3u) return 0;
        t->filter = v; t->seen |= TEX_FILTER; return 1;
    }
    if (off == 0x08) {
        unsigned tw = (v >> 12) & 0xfffu, th = v & 0xfffu;
        uint32_t hi = class325(w) ? 0u : 0x01000000u;
        if (v == 0) { t->size = 0; t->seen |= TEX_SIZE; return 1; }
        if ((v & 0xff000000u) != hi || !pow2(tw) || !pow2(th) || tw > 2048 || th > 2048) return 0;
        t->size = v; t->seen |= TEX_SIZE; return 1;
    }
    if (off >= 0x18 && off < 0x18 + 4 * SIS315_3D_LEVELS) {
        unsigned l = (off - 0x18) / 4u;
        if ((v & 15u) || v < b->texture_offset || v - b->texture_offset >= b->texture_bytes) return 0;
        t->address[l] = v; t->seen |= 1u << l; return 1;
    }
    if (off >= 0x48 && off < 0x48 + 2 * SIS315_3D_LEVELS) {
        unsigned l = (off - 0x48) / 2u;
        for (unsigned half = 0; half < 2; ++half) {
            uint16_t p = (uint16_t)(half ? v : v >> 16);
            if (p && ((p & ~0x1e01u) || p != (((p >> 9) & 0xfu) << 9 | 1u) || ((p >> 9) & 0xfu) > 13)) return 0;
            t->pitch[l + half] = p;
        }
        return 1;
    }
    return -1;
}

/* Round 9, spec 5.1: the transform-and-lighting words as sisgl.dll programs them. None of them
 * addresses memory; the rules keep each word to the forms the ICD sends. */
static int lighting(struct walk *w, unsigned reg, uint32_t v)
{
    int c325 = class325(w);
    if (reg == 0x9400) { /* 0 (initialisation), 0x20 (class 0x400) or 0 unlit; lit: + 0x84, 0x02
                          * for the single-colour model, two-sided 0x09 or 0x19 */
        uint32_t base = c325 ? 0x20u : 0u, model = v & ~(base | 0x84u);
        if (v != 0 && v != base &&
            ((v & (base | 0x84u)) != (base | 0x84u) || (model & ~0x1bu) || ((model & 0x19u) != 0 &&
                                                                           (model & 0x19u) != 0x9u &&
                                                                           (model & 0x19u) != 0x19u)))
            return 0;
        w->s.light9400 = v; w->s.seen |= SEEN_9400; return 1;
    }
    if (reg == 0x9a00) { /* material sources 31:20 (a subset of 0xAAA), fog 19:17, model bits
                          * 14:12, lighting 10, slot enables 7:0 */
        uint32_t fog = (v >> 17) & 7u;
        if ((v & ~(0xaaa00000u | 0x000e0000u | 0x00007400u | 0xffu)) || (fog != 0 && fog != 7 && fog != 3 && fog != 5))
            return 0;
        w->s.light9a00 = v; w->s.seen |= SEEN_9A00; return 1;
    }
    if (reg == 0x9a04) { /* the initial value, or two bits per slot (2, 1, 0) and, class 0x800,
                          * the colour-material sources in 9:0 */
        static const uint32_t c330[] = {0x2aa, 0x2a2, 0xa8, 0x22a, 0x28a, 0xa0};
        if (v != 0xfffff000u) {
            for (unsigned i = 0; i < 8; ++i)
                if (((v >> (30 - 2 * i)) & 3u) == 3u) return 0;
            if (c325 ? (v & 0xffffu) != 0 : (v & 0xfc00u) || !LISTED(c330, v & 0x3ffu)) return 0;
        }
        w->s.light9a04 = v; w->s.seen |= SEEN_9A04; return 1;
    }
    /* 0x9A10-0x9A50 and the second block 0x9A60-0x9AA0: per colour three floats and an alpha
     * byte, then the shininess; 0x9AA4-0x9AAC the light-model ambient. */
    if ((reg >= 0x9a10 && reg <= 0x9a50) || (reg >= 0x9a60 && reg <= 0x9aa0)) {
        unsigned off = (reg - (reg >= 0x9a60 ? 0x9a60u : 0x9a10u));
        if (off == 0x40) return finite32(v);
        return (off & 0xfu) == 0xcu ? v <= 0xffu : finite32(v);
    }
    if (reg >= 0x9aa4 && reg <= 0x9aac) return finite32(v);
    /* The eight light slots: class 0x400 0x80 bytes from 0x9B00 (the words the ICD writes:
     * position x/y/z at +0/+8/+0x10, direction at +0x18/+0x20/+0x28, colours 0x30-0x50,
     * range and attenuation 0x54-0x60, spot 0x64-0x70); class 0x800 0x60 bytes, every word. */
    if (c325 && reg >= 0x9b00 && reg < 0x9b00 + 8u * 0x80u) {
        unsigned off = (reg - 0x9b00u) & 0x7fu;
        if (off > 0x70 || (off < 0x30 && (off & 4u))) return 0;
        return finite32(v);
    }
    if (!c325 && reg >= 0x9b00 && reg < 0x9b00 + 8u * 0x60u) return finite32(v);
    return -1;
}

static int write3d(struct walk *w, unsigned reg, uint32_t v)
{
    const struct sis315_3d_binding *b = w->b;
    int r = fixed(w, reg, v);
    if (r >= 0) return r;
    r = combiner(w, reg, v);
    if (r >= 0) return r;
    r = lighting(w, reg, v);
    if (r >= 0) return r;
    if (reg >= 0x8ba0 && reg < 0x8c00) {
        r = texture(w, 0, reg - 0x8ba0, v);
        if (r >= 0) return r;
    }
    if (reg >= 0x8c00 && reg < 0x8c60) {
        r = texture(w, 1, reg - 0x8c00, v);
        if (r >= 0) return r;
    }
    if (reg >= 0x95a0 && reg <= 0x95dc) { /* Section 5: the transform */
        if (!finite32(v)) return 0;
        w->matrix_seen |= (uint16_t)(1u << ((reg - 0x95a0) / 4u));
        return 1;
    }
    if (reg >= 0x95e0 && reg <= 0x9630) return finite32(v); /* Section 5: model-view and normal matrix */
    if (reg >= 0x9408 && reg <= 0x941c) { /* Section 5: the viewport */
        if (!finite32(v)) return 0;
        w->s.seen |= SEEN_VIEW0 << ((reg - 0x9408) / 4u);
        return 1;
    }
    if (reg >= 0x9a54 && reg <= 0x9a5c) return finite32(v); /* Section 6.6: fog parameters */
    if (reg >= 0x8d68 && reg <= 0x8d74) return !class325(w) && finite32(v);
    switch (reg) {
    case 0x8b00: { /* Section 6.1 enable word: the class base (or 0) plus the documented flags.
                    * Class 0x800: flush bits 0x00200040 (bit 21 is also part of its base
                    * 0x20210084) and the flat-shading bits 0x8020. */
        uint32_t flags = ENABLE_BLEND | ENABLE_FOG | ENABLE_CULL | ENABLE_TEXMASK | ENABLE_ALPHA | ENABLE_ZTEST |
                         ENABLE_ZWRITE | ENABLE_STENCIL |
                         (class325(w) ? 0x40200040u : 0x00200040u | 0x00008020u | ENABLE_SPECULAR330);
        uint32_t base = v & ~flags, tex = v & ENABLE_TEXMASK;
        if (base != 0 && base != (class325(w) ? 0x000000a0u : 0x20010084u)) return 0;
        if (tex && tex != ENABLE_TEX1 && tex != ENABLE_TEX2 && tex != ENABLE_BITMAP1 && tex != ENABLE_BITMAP2) return 0;
        w->s.enable = v; w->s.seen |= SEEN_ENABLE; return 1;
    }
    case 0x8b04: {
        uint32_t base = v & ~(0x20000u | 0x4000u | 0x800u | STATE_BITMAP | STATE_SPECULAR | (class325(w) ? 0x00208000u : 0u));
        if (class325(w) ? base != 0x02592140u && base != 0x00592140u && base != 0
                        : base != 0x06802040u && base != 0x06002040u && base != 0)
            return 0;
        w->s.state = v; w->s.seen |= SEEN_STATE; return 1;
    }
    case 0x8b08: { /* Section 6.2 depth control: unbound initial value, or the binding's depth surface:
                    * mode bits 31:20, function 18:16, pitch in words 11:0. */
        uint32_t mode = v & 0xfff00000u;
        int ok32 = class325(w) ? mode == 0xf0800000u || mode == 0xf0b00000u
                               : mode == 0xf1800000u || mode == 0xf1f00000u;
        if (v != 0xf0030000u &&
            ((v & 0x0008f000u) || (v & 0xfffu) != b->depth.pitch / 4u ||
             (b->depth.bpp == 32 ? !ok32 : mode != 0xf0000000u)))
            return 0;
        w->s.zctl = v; w->s.seen |= SEEN_ZCTL; return 1;
    }
    case 0x8b0c: /* Section 6.2: stencil write mask in 31:24, depth bytes all or none */
        return (v & 0x00ffffffu) == 0 || (v & 0x00ffffffu) == 0x00ffffffu;
    case 0x8b14:
        if (v != b->depth.offset >> 2) return 0;
        w->s.zaddr = v; w->s.seen |= SEEN_ZADDR; return 1;
    case 0x8b18: /* alpha test: function and reference only */
        return !(v & ~0x07ff0000u);
    case 0x8b20: { /* colour control: unbound initial value, or the binding's colour format */
        uint32_t fmt = b->colour[0].bpp == 32 ? 0x00330000u : 0u;
        if (v != 0x0c000000u && v != (0x0c000000u | fmt | (b->colour[0].pitch / 4u))) return 0;
        w->s.cctl = v; w->s.seen |= SEEN_CCTL; return 1;
    }
    case 0x8b24: /* colour write mask, any bytes */
        w->s.cmask = v; w->s.seen |= SEEN_CMASK; return 1;
    case 0x8b28:
        if (v != b->colour[0].offset >> 1 && v != b->colour[1].offset >> 1) return 0;
        w->s.caddr = v; w->s.seen |= SEEN_CADDR; return 1;
    case 0x8b3c: return (v & 0xff000000u) == 0x04000000u; /* Section 6.6 fog colour */
    case 0x8b50: return !(v & ~0x0700ffffu);              /* Section 6.2 stencil test */
    case 0x8b54:                                          /* Section 6.2 stencil operations */
        return !(v & 0x00000fffu) && ((v >> 20) & 0xfu) <= 7u && ((v >> 16) & 0xfu) <= 7u &&
               ((v >> 12) & 0xfu) <= 7u;
    case 0x8b5c: /* blend factors 0..10, or the initialisation value */
        return v == 0x00010001u ||
               ((v & 0xffffff00u) == 0x00100000u && ((v >> 4) & 15u) <= 10u && (v & 15u) <= 10u);
    case 0x8b64:
        if (!clip(v, b->height, 1)) return 0;
        w->s.clip_y = v; w->s.seen |= SEEN_CLIPY; return 1;
    case 0x8b68:
        if (!clip(v, b->width, 0)) return 0;
        w->s.clip_x = v; w->s.seen |= SEEN_CLIPX; return 1;
    case 0x8ae8: { /* Section 4 primitive words (bit 31: culled orientation; the 7.2 clear quad) */
        static const uint32_t c325[] = {0x41b06088u, 0xc1b06088u, 0x31b06088u, 0xb1b06088u, 0x41b060a4u,
                                        0x11b060a0u, 0x300000a8u};
        static const uint32_t c330[] = {0x41b02008u, 0xc1b02008u, 0x31b02008u, 0xb1b02008u, 0x41b02024u,
                                        0x11b02020u, 0x30000428u};
        if (!(class325(w) ? LISTED(c325, v) : LISTED(c330, v))) return 0;
        w->s.prim = v; w->s.seen |= SEEN_PRIM; return 1;
    }
    case 0x8adc: /* 0 object coordinates, 1 lit (spec 5.1), 0x48 the 7.2 clear quad */
        if (v != 0 && v != 1u && v != 0x48u) return 0;
        w->s.pretransformed = v; w->s.seen |= SEEN_PRE; return 1;
    case 0x8ae0: /* vertex words 4..11 (the bitmap quad's seven, spec 7.3; lit 6..11, spec 5.1) */
        if ((v & 0xff0fffffu) || (v >> 20) < 4u || (v >> 20) > 11u || (v >> 20) == 5u) return 0;
        w->s.vsize = v; w->s.seen |= SEEN_VSIZE; return 1;
    case 0x8aac:
        if (v != 0xfu && v != 0x3fu && v != 0x7fu && v != 0xffu && v != 0x1ffu && v != 0x3ffu && v != 0x7ffu) return 0;
        w->s.vmask = v; w->s.seen |= SEEN_VMASK; return 1;
    case 0x8ab0:
        if (v != 0x00006210u && v != 0x00986210u && v != 0x09863210u &&
            v != (class325(w) ? 0xba986210u : 0xdc986210u) && v != 0x00543210u && v != 0x06543210u &&
            v != 0x98543210u && v != 0x86543210u)
            return 0;
        w->s.vformat = v; w->s.seen |= SEEN_VFMT; return 1;
    case 0x8ab4: /* the components after the eighth (spec 5.1) */
        if (v != 0 && v != 9u && v != (class325(w) ? 0xbau : 0xdcu) && v != (class325(w) ? 0xba9u : 0xdc9u)) return 0;
        w->s.vformat_hi = v; w->s.seen |= SEEN_VFMT_HI; return 1;
    default:
        return 0;
    }
}

static int fill(const struct walk *w, const uint32_t *d)
{
    /* Section 7. The destination must be one of the binding's surfaces, whole rectangle inside. */
    const struct sis315_3d_binding *b = w->b;
    const struct sis315_3d_surface *s = 0;
    unsigned x = d[0] & 0xffffu, y = d[0] >> 16, rw = d[3] & 0xffffu, rh = d[3] >> 16;
    for (unsigned i = 0; i < 2; ++i)
        if (d[1] == b->colour[i].offset) s = &b->colour[i];
    if (d[1] == b->depth.offset) s = &b->depth;
    if (!s || (d[2] & 0xffffu) != s->pitch || (d[2] >> 16) != b->height ||
        d[5] != (0x0000f000u | (s->bpp == 32 ? 0x00020000u : 0x00010000u)) ||
        !rw || !rh || x >= b->width || y >= b->height || rw > b->width - x || rh > b->height - y ||
        (s->bpp == 16 && d[4] > 0xffffu))
        return 0;
    return 1;
}

static unsigned texel_bytes(uint32_t format) { return (format >> 24) == 0x73 || (format >> 24) == 0x74 ? 4u : 2u; }

/* Spec 6.4: every level the unit samples lies inside the texture heap at its own pitch. */
static int unit_ok(const struct walk *w, unsigned unit, int bitmap)
{
    const struct sis315_3d_binding *b = w->b;
    const struct sis315_3d_vtex *t = &w->s.tex[unit];
    unsigned tw = (t->size >> 12) & 0xfffu, th = t->size & 0xfffu, levels;
    if ((t->seen & (TEX_FORMAT | TEX_SIZE | TEX_FILTER)) != (TEX_FORMAT | TEX_SIZE | TEX_FILTER) ||
        !t->format || !t->size)
        return 0;
    /* Spec 7.3: format 0x62 is the bitmap texture of unit 0, sampled by the bitmap quad only; the
     * quad's unit 0 samples nothing else. */
    if (((t->format >> 24) == 0x62) != (bitmap && !unit)) return 0;
    levels = ((t->filter >> 16) & 3u) ? ((t->format >> 8) & 0xfu) + 1u : 1u;
    for (unsigned l = 0; l < levels; ++l) {
        unsigned pitch_log = (t->pitch[l] >> 9) & 0xfu, lw = tw >> l ? tw >> l : 1u, lh = th >> l ? th >> l : 1u;
        uint64_t pitch = (uint64_t)1 << pitch_log;
        if (!(t->seen & (1u << l)) || !t->pitch[l] || pitch < (uint64_t)lw * texel_bytes(t->format) ||
            pitch * lh > (uint64_t)b->texture_bytes - (t->address[l] - b->texture_offset))
            return 0;
        if (l + 1 < levels && !(lw > 1 || lh > 1)) return 0; /* more levels than the size allows */
    }
    return 1;
}

static int combiners_ok(const struct walk *w, unsigned units)
{
    for (unsigned u = 0; u < units; ++u) {
        uint32_t need = class325(w) ? 3u : 15u;
        if (((w->s.comb_seen >> (4 * u)) & need) != need) return 0;
        if (!class325(w) && (w->s.comb[u][0] == 0 || w->s.comb[u][2] == 0)) return 0; /* a disabled unit */
    }
    return 1;
}

static int draw(const struct walk *w, const uint32_t *d, unsigned n)
{
    const struct sis315_3d_vstate *s = &w->s;
    const struct sis315_3d_binding *b = w->b;
    uint32_t tex = s->enable & ENABLE_TEXMASK;
    int quad = s->prim == 0x300000a8u || s->prim == 0x30000428u;
    /* Spec 7.3: the bitmap quad is the quad primitive in window coordinates without 0x8ADC, its
     * enable word (unit 0 without bit 9) and 0x8B04 bit 28; each of them only with the others. */
    int bitmap = quad && !s->pretransformed;
    /* (the clear quad: 0x8ADC = 0x48; a lit quad does not exist) */
    unsigned per, size, colour_word, units = tex == ENABLE_TEX2 || tex == ENABLE_BITMAP2 ? 2u : tex ? 1u : 0u;
    int lit;
    if ((s->seen & SEEN_DRAW) != SEEN_DRAW || w->matrix_seen != 0xffffu) return 0;
    if (bitmap != (tex == ENABLE_BITMAP1 || tex == ENABLE_BITMAP2) || bitmap != !!(s->state & STATE_BITMAP) ||
        (bitmap && (s->enable & ENABLE_CULL)))
        return 0;
    /* Round 7 (spec 7.2): a clip maximum one past the drawable only on the clear quad, and only
     * when the bytes it can reach past the depth surface are the session's own. */
    if (((s->clip_y & 0x1fffu) >= b->height || (s->clip_x & 0x1fffu) >= b->width) &&
        !(quad && s->pretransformed && depth_tail_owned(b)))
        return 0;
    if (s->cctl == 0x0c000000u || s->clip_y == 0x60000000u) return 0;
    if ((s->enable & (ENABLE_ZTEST | ENABLE_ZWRITE | ENABLE_STENCIL)) &&
        ((s->seen & (SEEN_ZCTL | SEEN_ZADDR)) != (SEEN_ZCTL | SEEN_ZADDR) || s->zctl == 0xf0030000u))
        return 0;
    /* Stencil needs the 32-bit depth surface, in either of its layouts: the 24/8 stencil layout, or
     * the 32-bit layout in which sisgl.dll sends it when the first stencil use happened in GL_SELECT
     * (Section 6.2, round 6; the chip's handling of that case is E14). The binding's surface and
     * the depth control word were checked above, so no write leaves the depth surface. */
    if ((s->enable & ENABLE_STENCIL) && b->depth.bpp != 32) return 0;
    size = s->vsize >> 20;
    /* Round 9 (spec 5.1): 0x8ADC = 1 is a lit draw: the lighting word 0x9A00 bit 10 and 0x9400's
     * 0x84 on; any other draw has them off. The lit vertex is position, normal, the colour with
     * colour material, then the units' coordinates. */
    lit = s->pretransformed == 1u;
    if ((s->seen & (SEEN_9400 | SEEN_9A00 | SEEN_9A04)) != (SEEN_9400 | SEEN_9A00 | SEEN_9A04) ||
        !!(s->light9a00 & 0x400u) != lit || ((s->light9400 & 0x84u) == 0x84u) != lit)
        return 0;
    if (lit) {
        int cm = !!(s->light9a00 & 0x4000u);
        uint64_t want = 0x543210u;
        unsigned n = 6;
        if (cm) want |= (uint64_t)6 << (4 * n++);
        if (units) { want |= (uint64_t)0x98 << (4 * n); n += 2; }
        if (units == 2) { want |= (uint64_t)(class325(w) ? 0xba : 0xdc) << (4 * n); n += 2; }
        if (quad || size != n || s->vmask != (1u << size) - 1u || !(s->seen & SEEN_VFMT_HI) ||
            s->vformat != (uint32_t)want || s->vformat_hi != (uint32_t)(want >> 32) ||
            (s->enable & ENABLE_TEXMASK && tex != ENABLE_TEX1 && tex != ENABLE_TEX2))
            return 0;
        colour_word = cm ? 6u : size; /* no colour word without colour material */
    } else {
        if (s->seen & SEEN_VFMT_HI && s->vformat_hi) return 0;
        if (bitmap ? size != 7u || s->vmask != 0x7fu || s->vformat != 0x09863210u
                   : size != 4u + 2u * units || s->vmask != (1u << size) - 1u ||
                         s->vformat != (units == 0 ? 0x00006210u : units == 1 ? 0x00986210u :
                                        class325(w) ? 0xba986210u : 0xdc986210u))
            return 0;
        colour_word = bitmap ? 4u : 3u;
    }
    if (s->state & STATE_SPECULAR && !lit) return 0;
    /* The quad with 0x8ADC = 0x48 is the 7.2 depth/stencil clear only: no colour writes. */
    if (s->pretransformed == 0x48u && (!quad || s->cmask || units)) return 0;
    if (quad && s->pretransformed == 1u) return 0;
    for (unsigned u = 0; u < units; ++u)
        if (!unit_ok(w, u, bitmap)) return 0;
    /* The bitmap quad leaves the combiners as they are (the ICD writes none for it). */
    if (units && !bitmap && !combiners_ok(w, units)) return 0;
    switch (s->prim & 0xffu) {
    case 0x88: case 0x08: case 0xa8: case 0x28: per = 3; break;
    case 0xa4: case 0x24: per = 2; break;
    default: per = 1; break;
    }
    if (!n || n > SIS315_3D_MAX_PACKET || n % (size * per)) return 0;
    for (unsigned i = 0; i < n; i += size)
        for (unsigned k = 0; k < size; ++k)
            if (k != colour_word && !finite32(d[i + k])) return 0;
    return 1;
}

int sis315_3d_verify_at(const struct sis315_3d_binding *b, const uint32_t *p, unsigned words,
                        unsigned *refused_at)
{
    struct walk w = {0};
    unsigned i = 0;
    if (refused_at) *refused_at = 0;
    if (!sis315_3d_binding_valid(b) || !p || !words || words > SIS315_3D_MAX_WORDS) return -EINVAL;
    w.b = b;
    while (i < words) {
        uint32_t h = p[i];
        if (h == 0x168F0000u) { ++i; continue; }
        if ((h & 0xFFFF0000u) == 0x36800000u) {
            unsigned reg = h & 0xffffu;
            if (words - i < 2 || (reg & 3u) || !write3d(&w, reg, p[i + 1])) break;
            i += 2;
            continue;
        }
        if (h == 0x968A0005u || h == 0xB68A0000u) {
            unsigned n;
            if (words - i < 2 || (p[i + 1] & 0xFFF00000u) != 0x62100000u) break;
            n = p[i + 1] & 0xfffffu;
            if (n > words - i - 2) break;
            if (h == 0x968A0005u ? n != 6 || !fill(&w, p + i + 2) : !draw(&w, p + i + 2, n)) break;
            i += 2 + n;
            continue;
        }
        break;
    }
    if (refused_at) *refused_at = i;
    return i == words ? 0 : -EINVAL;
}

int sis315_3d_verify(const struct sis315_3d_binding *b, const uint32_t *p, unsigned words)
{
    return sis315_3d_verify_at(b, p, words, 0);
}
