/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2). Every rule cites the section of
 * docs/design/sis315-3d-commands.md that defines it. The register list is closed: a register the
 * renderer does not write is refused, whatever its value. */
#include "sis315_3d_verify.h"
#include <ciuki/abi.h>

enum {
    SEEN_ENABLE = 1u << 0, SEEN_STATE = 1u << 1, SEEN_ZCTL = 1u << 2, SEEN_ZADDR = 1u << 3,
    SEEN_CCTL = 1u << 4, SEEN_CADDR = 1u << 5, SEEN_CLIPY = 1u << 6, SEEN_CLIPX = 1u << 7,
    SEEN_PRIM = 1u << 8, SEEN_VSIZE = 1u << 9, SEEN_VMASK = 1u << 10, SEEN_VFMT = 1u << 11,
    SEEN_TEXFMT = 1u << 12, SEEN_TEXSIZE = 1u << 13, SEEN_TEXADDR = 1u << 14, SEEN_TEXFILT = 1u << 15,
    SEEN_COMB0 = 1u << 16, /* four bits: the class's combiner words */
    SEEN_VIEW0 = 1u << 20, /* six bits: 0x9408..0x941C */
};
#define SEEN_DRAW (SEEN_ENABLE | SEEN_STATE | SEEN_CCTL | SEEN_CADDR | SEEN_CLIPY | SEEN_CLIPX | \
                   SEEN_PRIM | SEEN_VSIZE | SEEN_VMASK | SEEN_VFMT | (0x3fu << 20))

#define ENABLE_BLEND 0x2u
#define ENABLE_TEX 0x1600u
#define ENABLE_ALPHA 0x20000u
#define ENABLE_ZTEST 0x80000u
#define ENABLE_ZWRITE 0x100000u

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
    return 1;
}

/* Section 6 constants and Section 5 lighting/identity words: registers with one permitted value
 * per class (0 = no such register in that class). */
static int fixed(const struct walk *w, unsigned reg, uint32_t v)
{
    int c325 = class325(w);
    if (reg >= 0x95e0 && reg <= 0x9630) return v == ((reg - 0x95e0) % 16u == 0 ? 0x3f800000u : 0u);
    switch (reg) {
    case 0x8a88: case 0x9940: case 0x994c: return v == 0x3f800000u && (reg == 0x8a88 || !c325);
    case 0x8b0c: return v == 0xffffffffu;
    case 0x8b38: return v == 0x00008000u;
    case 0x8b3c: return v == 0x04000000u;
    case 0x8b60: case 0x8d30: case 0x8ae4: case 0x8adc: case 0x8ab4: case 0x8bb4:
    case 0x8c04: case 0x8c08: case 0x8c64: case 0x8c68: case 0x8cc4: case 0x8cc8:
    case 0x9a54: case 0x9a58: case 0x9a5c: case 0x9a30: case 0x9a34: case 0x9a38:
    case 0x9a40: case 0x9a44: case 0x9a48: case 0x9a50:
        return v == 0;
    case 0x8c00: case 0x8c60: case 0x8cc0: return v == 0x00030000u;
    case 0x8d38: case 0x8d3c: case 0x8d40: return v == 0x14515400u;
    case 0x8d48: case 0x8d4c: case 0x8d50: return v == 0x18c6a000u;
    case 0x9a00: return v == 0x00004000u;
    case 0x9a04: return v == 0xfffff000u;
    case 0x8b94: return v == 0x0000f0f0u;
    case 0x8b98: return v == 0xf1111f1fu;
    case 0x8be8: return v == 0x0c010000u;
    case 0x9aa4: case 0x9aa8: case 0x9aac: return v == 0x3e4cccceu;
    case 0x9a10: case 0x9a14: case 0x9a18: return v == 0x434c0000u;
    case 0x9a20: case 0x9a24: case 0x9a28: return v == 0x424c0000u;
    case 0x9a1c: case 0x9a2c: case 0x9a3c: case 0x9a4c: return v == 0x000000ffu;
    case 0x8a84: return v == (c325 ? 0x04000000u : 0x84060000u);
    case 0x8b90: return v == (c325 ? 0x00f0f0f0u : 0xfe000000u);
    case 0x9400: return c325 ? v == 0 || v == 0x20u : v == 0;
    case 0x9404: return v == (c325 ? 0x0002a808u : 0x00135008u);
    case 0x8d60: return v == (c325 ? 2u : 3u);
    /* class 0x800 only */
    case 0x8b9c: return !c325 && v == 0xfe000031u;
    case 0x8a8c: return !c325 && v == 0x40000000u;
    case 0x8e90: return !c325 && v == 0xf8000018u;
    case 0x8aa4: return !c325 && v == 0x0000ffffu;
    case 0x8d78: case 0x8d80: return !c325 && v == 0x3f800000u;
    case 0x8d7c: return !c325 && v == 0x42800000u;
    case 0x9900: case 0x8aa8: case 0x8ad4: case 0x8ad8: case 0x9944: case 0x9948:
    case 0x8db8: case 0x8df8:
        return !c325 && v == 0;
    case 0x8dbc: case 0x8dfc: return !c325 && v == 0x00008080u;
    default:
        if (reg >= 0x8d90 && reg <= 0x8dac) return !c325 && v == 0;
        return -1; /* not a fixed register */
    }
}

static int combiner(struct walk *w, unsigned reg, uint32_t v)
{
    /* Section 6: the combiner words of unit 0, only those the specification lists. */
    /* Class 0x800 writes 0x8D34/0x8D44 only in its initialisation; its unit 0 uses 0x8DB0-0x8DF4. */
    if (reg == 0x8d34) {
        if (v != 0x60510500u && v != 0x50560500u && v != 0x61469401u) return 0;
        if (class325(w)) { w->s.comb[0] = v; w->s.seen |= SEEN_COMB0; }
        return 1;
    }
    if (reg == 0x8d44) {
        if (v != 0x18c6a000u && v != 0x50d83000u && v != 0x60c43000u && v != 0x50c43000u) return 0;
        if (class325(w)) { w->s.comb[1] = v; w->s.seen |= SEEN_COMB0 << 1; }
        return 1;
    }
    if (class325(w)) return -1;
    switch (reg) {
    case 0x8db0:
        if (v != 0x00002101u && v != 0x01002101u && v != 0x01006101u) return 0;
        w->s.comb[0] = v; w->s.seen |= SEEN_COMB0; return 1;
    case 0x8db4:
        if (v != 0x0a068080u && v != 0x0c008080u && v != 0x0ae686a6u) return 0;
        w->s.comb[1] = v; w->s.seen |= SEEN_COMB0 << 1; return 1;
    case 0x8df0:
        if (v != 0x00002101u && v != 0x01002101u) return 0;
        w->s.comb[2] = v; w->s.seen |= SEEN_COMB0 << 2; return 1;
    case 0x8df4:
        if (v != 0x0a068080u && v != 0x0c008080u && v != 0x0a008080u) return 0;
        w->s.comb[3] = v; w->s.seen |= SEEN_COMB0 << 3; return 1;
    default:
        return -1;
    }
}

static int clip(uint32_t v, unsigned limit, int y)
{
    unsigned lo = (v >> 13) & 0x1fffu, hi = v & 0x1fffu;
    if (y && v == 0x60000000u) return 1; /* Section 5: the initialisation value, clip unknown */
    return !(v >> 26) && lo <= hi && hi < limit;
}

static int write3d(struct walk *w, unsigned reg, uint32_t v)
{
    const struct sis315_3d_binding *b = w->b;
    int r = fixed(w, reg, v);
    if (r >= 0) return r;
    r = combiner(w, reg, v);
    if (r >= 0) return r;
    if (reg >= 0x95a0 && reg <= 0x95dc) { /* Section 5: the transform */
        if (!finite32(v)) return 0;
        w->matrix_seen |= (uint16_t)(1u << ((reg - 0x95a0) / 4u));
        return 1;
    }
    if (reg >= 0x9408 && reg <= 0x941c) { /* Section 5: the viewport */
        if (!finite32(v)) return 0;
        w->s.seen |= SEEN_VIEW0 << ((reg - 0x9408) / 4u);
        return 1;
    }
    if (reg >= 0x8d68 && reg <= 0x8d74) return !class325(w) && finite32(v);
    switch (reg) {
    case 0x8b00: { /* Section 6 enable word: the class base (or 0) plus the documented flags.
                    * Class 0x800: flush bits 0x00200040 (bit 21 is also part of its base
                    * 0x20210084) and the flat-shading bits 0x8020. */
        uint32_t flags = ENABLE_BLEND | ENABLE_TEX | ENABLE_ALPHA | ENABLE_ZTEST | ENABLE_ZWRITE |
                         (class325(w) ? 0x40200040u : 0x00200040u | 0x00008020u);
        uint32_t base = v & ~flags;
        if (base != 0 && base != (class325(w) ? 0x000000a0u : 0x20010084u)) return 0;
        if ((v & ENABLE_TEX) && (v & ENABLE_TEX) != ENABLE_TEX) return 0;
        w->s.enable = v; w->s.seen |= SEEN_ENABLE; return 1;
    }
    case 0x8b04: {
        uint32_t base = v & ~(0x20000u | 0x4000u | (class325(w) ? 0x00208000u : 0u));
        if (class325(w) ? base != 0x02592140u && base != 0x00592140u && base != 0
                        : base != 0x06802040u && base != 0)
            return 0;
        w->s.state = v; w->s.seen |= SEEN_STATE; return 1;
    }
    case 0x8b08: /* depth control: unbound initial value, or the binding's depth surface */
        /* 0xF0 in [31:24], 32-bit flag [23], function [18:16], pitch in words [11:0]. */
        if (v != 0xf0030000u &&
            ((v & ~0x00870fffu) != 0xf0000000u || (v & 0xfffu) != b->depth.pitch / 4u ||
             !!(v & 0x00800000u) != (b->depth.bpp == 32)))
            return 0;
        w->s.zctl = v; w->s.seen |= SEEN_ZCTL; return 1;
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
    case 0x8b24: return 1; /* colour write mask, any bytes */
    case 0x8b28:
        if (v != b->colour[0].offset >> 1 && v != b->colour[1].offset >> 1) return 0;
        w->s.caddr = v; w->s.seen |= SEEN_CADDR; return 1;
    case 0x8b5c: /* blend factors 0..10, or the initialisation value */
        return v == 0x00010001u ||
               ((v & 0xffffff00u) == 0x00100000u && ((v >> 4) & 15u) <= 10u && (v & 15u) <= 10u);
    case 0x8b64:
        if (!clip(v, b->height, 1)) return 0;
        w->s.clip_y = v; w->s.seen |= SEEN_CLIPY; return 1;
    case 0x8b68:
        if (!clip(v, b->width, 0)) return 0;
        w->s.clip_x = v; w->s.seen |= SEEN_CLIPX; return 1;
    case 0x8ae8: { /* Section 4 primitive words */
        static const uint32_t c325[] = {0x41b06088u, 0x31b06088u, 0x41b060a4u, 0x11b060a0u};
        static const uint32_t c330[] = {0x41b02008u, 0x31b02008u, 0x41b02024u, 0x11b02020u};
        const uint32_t *list = class325(w) ? c325 : c330;
        int ok = 0;
        for (unsigned i = 0; i < 4; ++i) ok |= v == list[i];
        if (!ok) return 0;
        w->s.prim = v; w->s.seen |= SEEN_PRIM; return 1;
    }
    case 0x8ae0:
        if (v != 0x00400000u && v != 0x00600000u) return 0;
        w->s.vsize = v; w->s.seen |= SEEN_VSIZE; return 1;
    case 0x8aac:
        if (v != 0xfu && v != 0x3fu) return 0;
        w->s.vmask = v; w->s.seen |= SEEN_VMASK; return 1;
    case 0x8ab0:
        if (v != 0x00006210u && v != 0x00986210u) return 0;
        w->s.vformat = v; w->s.seen |= SEEN_VFMT; return 1;
    case 0x8ba0: { /* texture format: the initialisation value or A8R8G8B8 / R5G6B5 */
        uint32_t low = class325(w) ? 0x0004u : 0x0001u, wrap = v & 0x00ff0000u;
        if (v == 0x00030004u) { w->s.tex_format = 0; w->s.seen |= SEEN_TEXFMT; return 1; }
        if (((v >> 24) != 0x73u && (v >> 24) != 0x60u) || (wrap != 0x00030000u && wrap != 0x00300000u) ||
            (v & 0xffffu) != low)
            return 0;
        w->s.tex_format = v; w->s.seen |= SEEN_TEXFMT; return 1;
    }
    case 0x8ba4:
        if (v != 0 && v != 0x00048000u) return 0;
        w->s.tex_filter = v; w->s.seen |= SEEN_TEXFILT; return 1;
    case 0x8ba8: {
        unsigned tw = (v >> 12) & 0xfffu, th = v & 0xfffu;
        uint32_t hi = class325(w) ? 0u : 0x01000000u;
        if (v == 0) { w->s.tex_size = 0; w->s.seen |= SEEN_TEXSIZE; return 1; }
        if ((v & 0xff000000u) != hi || !pow2(tw) || !pow2(th) || tw > 2048 || th > 2048) return 0;
        w->s.tex_size = v; w->s.seen |= SEEN_TEXSIZE; return 1;
    }
    case 0x8bb8:
        if ((v & 63u) || v < b->texture_offset || v - b->texture_offset >= b->texture_bytes) return 0;
        w->s.tex_addr = v; w->s.seen |= SEEN_TEXADDR; return 1;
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

static int draw(const struct walk *w, const uint32_t *d, unsigned n)
{
    const struct sis315_3d_binding *b = w->b;
    const struct sis315_3d_vstate *s = &w->s;
    unsigned per, size, tex = (s->enable & ENABLE_TEX) != 0;
    if ((s->seen & SEEN_DRAW) != SEEN_DRAW || w->matrix_seen != 0xffffu) return 0;
    if (s->cctl == 0x0c000000u || s->clip_y == 0x60000000u) return 0;
    if ((s->enable & (ENABLE_ZTEST | ENABLE_ZWRITE)) &&
        ((s->seen & (SEEN_ZCTL | SEEN_ZADDR)) != (SEEN_ZCTL | SEEN_ZADDR) || s->zctl == 0xf0030000u))
        return 0;
    size = s->vsize >> 20;
    if ((size == 4 && (s->vmask != 0xfu || s->vformat != 0x00006210u || tex)) ||
        (size == 6 && (s->vmask != 0x3fu || s->vformat != 0x00986210u || !tex)))
        return 0;
    if (tex) {
        unsigned tw = (s->tex_size >> 12) & 0xfffu, th = s->tex_size & 0xfffu,
                 bpp = (s->tex_format >> 24) == 0x73u ? 4u : 2u;
        uint32_t need = (SEEN_TEXFMT | SEEN_TEXSIZE | SEEN_TEXADDR | SEEN_TEXFILT |
                         (class325(w) ? 3u : 15u) * SEEN_COMB0);
        if ((s->seen & need) != need || !s->tex_format || !s->tex_size || tw * bpp < 64 ||
            (uint64_t)tw * th * bpp > b->texture_bytes - (s->tex_addr - b->texture_offset))
            return 0;
    }
    switch (s->prim & 0xffu) {
    case 0x88: case 0x08: per = 3; break;
    case 0xa4: case 0x24: per = 2; break;
    default: per = 1; break;
    }
    if (!n || n > SIS315_3D_MAX_PACKET || n % (size * per)) return 0;
    for (unsigned i = 0; i < n; i += size)
        for (unsigned k = 0; k < size; ++k)
            if (k != 3 && !finite32(d[i + k])) return 0;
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
