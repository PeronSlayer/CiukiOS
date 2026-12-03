/* SPDX-License-Identifier: MIT
 * fx-nv30 round 3: CiukiOS pushbuffer verifier for NV30/NV40 channels. The
 * rules and their upstream sources are in verify.h and in
 * docs/design/f7-family-nvidia-nv30.md section 15. Freestanding: it uses
 * only memcpy/memset (as builtins) and no allocation; the caller owns
 * struct nv61_vfy. Errors are the Linux values the nouveau DRM ABI returns. */
#include "verify.h"
#include "methods.h"

#define VFY_EINVAL 22
#define VFY_EACCES 13
#define VFY_ENOSPC 28
#define VFY_EAGAIN 11   /* round 10: the reader moved an object (verify.h read), restart */

enum { G_NONE, G_NULL, G_RANKINE, G_CURIE, G_M2MF, G_SURF2D, G_SWZ, G_SIFM,
       G_BETA1, G_BETA4, G_ROP, G_PATTERN, G_CLIP, G_RECT, G_BLIT, G_IFC };

struct ctx {
    struct nv61_vfy *v;
    struct nv61_vfy_state *s;
    const struct nv61_vfy_buffer *buf;
    uint32_t nbuf;
    const struct nv61_vfy_reader *rd;
    struct nv61_vfy_fault *f;
    uint32_t range, word, subc, mthd, data;
    uint32_t burst;     /* round 4: the header word of the burst being checked */
    /* Round 4 review: where FP_ACTIVE_PROGRAM was last written (range and
     * burst header + 1; 0: not in this submission). */
    uint32_t fp_range, fp_burst1;
    /* Round 5: the burst whose index batches fill the kernel's index area
     * (range and burst header + 1) and the next free byte of the area. */
    uint32_t idx_range, idx_burst1, idx_pos;
    int restart;        /* round 10: a read answered -EAGAIN (verify.h nv61_vfy_reader.read) */
};

static int refuse(struct ctx *c, int error, const char *rule)
{
    if (c->f && !c->f->error) {
        c->f->error = -error;
        c->f->range = c->range;
        c->f->word = c->word;
        c->f->subc = c->subc;
        c->f->oclass = c->s->subc_class[c->subc & 7];
        c->f->mthd = c->mthd;
        c->f->data = c->data;
        c->f->rule = rule;
    }
    return -error;
}

/* nv_object.xml.h class values; the 3D group must match the chip family
 * (nvkm gr/nv30.c..nv35.c offer RANKINE, gr/nv40.c and nv44.c CURIE). */
static int group_of(const struct nv61_vfy *v, uint32_t oclass)
{
    switch (oclass) {
    case 0x0030: return G_NULL;
    case 0x0397: case 0x0497: case 0x0697: return v->chipset < 0x40 ? G_RANKINE : G_NONE;
    case 0x4097: case 0x4497: return v->chipset >= 0x40 ? G_CURIE : G_NONE;
    case 0x0039: return G_M2MF;
    case 0x0042: case 0x0062: return G_SURF2D;
    case 0x0052: case 0x009e: case 0x039e: case 0x309e: return G_SWZ;
    case 0x0077: case 0x0063: case 0x0089: case 0x0389: case 0x3089: return G_SIFM;
    case 0x0012: return G_BETA1;
    case 0x0072: return G_BETA4;
    case 0x0043: return G_ROP;
    case 0x0044: return G_PATTERN;
    case 0x0019: return G_CLIP;
    case 0x004a: return G_RECT;
    case 0x005f: case 0x009f: return G_BLIT;
    case 0x0061: case 0x008a: return G_IFC;
    default: return G_NONE;
    }
}

static const uint32_t *table_of(int g)
{
    switch (g) {
    case G_RANKINE: return nv61_vfy_rankine_methods;
    case G_CURIE: return nv61_vfy_curie_methods;
    case G_M2MF: return nv61_vfy_m2mf_methods;
    case G_SURF2D: return nv61_vfy_surf2d_methods;
    case G_SWZ: return nv61_vfy_swzsurf_methods;
    case G_SIFM: return nv61_vfy_sifm_methods;
    case G_BETA1: return nv61_vfy_beta1_methods;
    case G_BETA4: return nv61_vfy_beta4_methods;
    case G_ROP: return nv61_vfy_rop_methods;
    case G_PATTERN: return nv61_vfy_pattern_methods;
    case G_CLIP: return nv61_vfy_clip_methods;
    case G_RECT: return nv61_vfy_rect_methods;
    case G_BLIT: return nv61_vfy_blit_methods;
    case G_IFC: return nv61_vfy_ifc_methods;
    default: return 0;
    }
}

static struct nv61_vfy_object *object_of(struct nv61_vfy_state *s, uint32_t handle)
{
    for (uint32_t i = 0; i < s->nobjects; i++)
        if (s->objects[i].handle == handle)
            return &s->objects[i];
    return 0;
}

static const struct nv61_vfy_dma *dma_of(const struct nv61_vfy *v, uint32_t handle)
{
    for (uint32_t i = 0; i < v->ndmas; i++)
        if (v->dmas[i].handle == handle)
            return &v->dmas[i];
    return 0;
}

static int is_null(struct ctx *c, uint32_t handle)
{
    struct nv61_vfy_object *o = object_of(c->s, handle);
    return o && o->oclass == 0x0030;
}

/* A DMA-object method: kind 0 any of the channel's DMA objects or the NULL
 * object, 1 a notifier-type object (not the whole VRAM/GART one) or NULL,
 * 2 only the NULL object (methods of unknown use, bound to NULL upstream). */
static int dma_method(struct ctx *c, uint32_t handle, int kind)
{
    if (is_null(c, handle))
        return 0;
    const struct nv61_vfy_dma *d = dma_of(c->v, handle);
    if (kind == 2)
        return refuse(c, VFY_EACCES, "DMA method of unknown use takes only the NULL object (nv30_screen.c:698-711)");
    if (!d)
        return refuse(c, VFY_EACCES, "DMA method names no DMA object of this channel");
    if (kind == 1 && d->whole)
        return refuse(c, VFY_EACCES, "notify/fence/query DMA must be a notifier object, not the whole VRAM/GART");
    return 0;
}

/* Memory [offset, offset + bytes) reached through DMA object `handle`: a
 * notifier object bounds it by its own range; the channel's VRAM/GART object
 * only inside one buffer of this submission in the same domain. */
static int inside(struct ctx *c, uint32_t handle, uint64_t offset, uint64_t bytes, const char *rule,
                  uint32_t *domain, uint64_t *address)
{
    const struct nv61_vfy_dma *d = dma_of(c->v, handle);
    if (!d)
        return refuse(c, VFY_EACCES, rule);
    if (!bytes)
        bytes = 1;
    if (offset > (1ull << 40) || bytes > (1ull << 40))
        return refuse(c, VFY_EACCES, rule);
    if (domain)
        *domain = d->domain;
    if (address)
        *address = d->start + offset;
    /* Round 7: the DMA object's limit bounds every access through it, a
     * whole object's too (word 1 of the ctxdma is its limit, nvkm
     * engine/dma/usernv04.c:48 and :66 nv04_dmaobj_bind; an access past it
     * faults instead of fetching), so a
     * buffer of the submission beyond it is not reached through it. */
    if (offset + bytes - 1 > d->limit - d->start)
        return refuse(c, VFY_EACCES, rule);
    if (!d->whole)
        return 0;
    uint64_t a = d->start + offset;
    for (uint32_t i = 0; i < c->nbuf; i++) {
        const struct nv61_vfy_buffer *b = &c->buf[i];
        if (b->domain == d->domain && a >= b->offset && a + bytes <= b->offset + b->size)
            return 0;
    }
    return refuse(c, VFY_EACCES, rule);
}

static int read_gpu(struct ctx *c, uint32_t domain, uint64_t address, void *out, uint32_t bytes)
{
    if (!c->rd || !c->rd->read)
        return -VFY_EACCES;
    int e = c->rd->read(c->rd->ctx, domain, address, out, bytes);
    if (e == -VFY_EAGAIN)
        c->restart = 1;
    return e;
}

/* ------------------------------------------------------------------ 3D --- */
#define R(m) (c->s->r3d[(m) / 4])

/* NV30_3D_RT_FORMAT_COLOR_* and _ZETA_* (nv30-40_3d.xml.h:132-147). */
static uint32_t color_cpp(uint32_t fmt)
{
    switch (fmt & 0x1f) {
    case 0x03: return 2;            /* R5G6B5 */
    case 0x05: case 0x08: case 0x0d: case 0x0f: case 0x10: return 4;
    case 0x09: return 1;            /* B8 */
    case 0x0b: return 8;            /* A16B16G16R16_FLOAT */
    case 0x0c: return 16;           /* A32B32G32R32_FLOAT */
    default: return 0;
    }
}

static int surface(struct ctx *c, uint32_t dma, uint32_t offset, uint32_t pitch, uint32_t cpp, const char *rule)
{
    uint32_t fmt = R(0x0208), x = R(0x0200) & 0xffff, w = R(0x0200) >> 16, y = R(0x0204) & 0xffff,
             h = R(0x0204) >> 16;
    uint64_t bytes;
    if (!cpp)
        return refuse(c, VFY_EACCES, "render target format without a known size");
    if ((fmt & 0xf00) == 0x200) {   /* NV30_3D_RT_FORMAT_TYPE_SWIZZLED, log2 sizes in 16-23/24-31 */
        uint32_t lw = (fmt >> 16) & 0xff, lh = (fmt >> 24) & 0xff;
        if (lw > 12 || lh > 12 || x + w > (1u << lw) || y + h > (1u << lh))
            return refuse(c, VFY_EACCES, "swizzled render target clip outside its size");
        bytes = ((uint64_t)1 << lw) * ((uint64_t)1 << lh) * cpp;
    } else if ((fmt & 0xf00) == 0x100) { /* LINEAR */
        /* The DDX keeps the RT viewport at 4096 and sets SCISSOR for each
         * smaller pixmap draw (nv30_exa.c/nv40_exa.c). PGRAPH writes only
         * their intersection; bounding the viewport alone rejects it. */
        if (c->mthd != 0x1d94) {
            uint32_t sx = R(0x08c0) & 0xffff, ex = sx + (R(0x08c0) >> 16);
            uint32_t sy = R(0x08c4) & 0xffff, ey = sy + (R(0x08c4) >> 16);
            uint32_t rx = x + w, ry = y + h;
            if (x < sx) x = sx;
            if (y < sy) y = sy;
            if (rx > ex) rx = ex;
            if (ry > ey) ry = ey;
            w = rx > x ? rx - x : 0;
            h = ry > y ? ry - y : 0;
        }
        if (!w || !h)
            bytes = 1;
        else if ((uint64_t)(x + w) * cpp > pitch)
            return refuse(c, VFY_EACCES, "linear render target wider than its pitch");
        else
            bytes = (uint64_t)(y + h) * pitch;
    } else {
        return refuse(c, VFY_EACCES, "render target type not linear or swizzled");
    }
    return inside(c, dma, offset, bytes, rule, 0, 0);
}

static int render_targets(struct ctx *c, int color, int zeta)
{
    int curie = c->s->subc_class[c->subc] >= 0x4097;
    uint32_t enable = R(0x0220), cpp = color_cpp(R(0x0208)), e;
    if (color) {
        if ((enable & 1) &&
            (e = surface(c, R(0x0194), R(0x0210), curie ? R(0x020c) : R(0x020c) & 0xffff, cpp, "COLOR0 outside its buffer")))
            return e;
        if ((enable & 2) && (e = surface(c, R(0x018c), R(0x0218), R(0x021c), cpp, "COLOR1 outside its buffer")))
            return e;
        if (curie && (enable & 4) && (e = surface(c, R(0x01b4), R(0x0288), R(0x0280), cpp, "COLOR2 outside its buffer")))
            return e;
        if (curie && (enable & 8) && (e = surface(c, R(0x01b8), R(0x028c), R(0x0284), cpp, "COLOR3 outside its buffer")))
            return e;
    }
    if (zeta) {
        uint32_t z = R(0x0208) & 0xe0;
        uint32_t zcpp = z == 0x20 ? 2 : z == 0x40 ? 4 : 0;
        if ((e = surface(c, R(0x0198), R(0x0214), curie ? R(0x022c) : R(0x020c) >> 16, zcpp, "ZETA outside its buffer")))
            return e;
    }
    return 0;
}

/* The fragment program (FP_ACTIVE_PROGRAM, DMA0 = DMA_TEXTURE0, DMA1 =
 * DMA_TEXTURE1; nv30_fragprog.c:110-117): 16-byte instructions until the
 * END bit (nvfx_shader.h:177), each followed by a 16-byte constant when a
 * source is of type CONST (nvfx_fragprog.c emit_src, nvfx_shader.h:351-355);
 * NV40 branch instructions (bit 31 of word 2) have no register sources. All
 * of it must lie in one buffer: the GPU reads it until END. */
static int fragment_program(struct ctx *c)
{
    uint32_t fp = R(0x08e4), dma = (fp & 3) == 1 ? R(0x0184) : (fp & 3) == 2 ? R(0x0188) : 0;
    uint64_t off = fp & ~3u, address;
    uint32_t domain, w[4], k[4];
    /* Round 4 (lead decision 3): with the kernel's copy service the scan
     * hands every 16 bytes it read to the copy, and the GPU fetches the
     * copy (verify.h own_*). */
    const struct nv61_vfy_reader *rd = c->rd;
    int own = rd && rd->own_begin && rd->own_append && rd->own_end;
    if (!dma)
        return refuse(c, VFY_EACCES, "FP_ACTIVE_PROGRAM without a DMA selector");
    /* Round 4 review: the kernel names its copy with a method before the
     * drawing burst; an FP_ACTIVE_PROGRAM inside that burst (an incrementing
     * burst from 0x08e4 through VERTEX_BEGIN_END) would follow it and name
     * the client's memory again. Upstream writes FP_ACTIVE_PROGRAM in a
     * burst of its own (nv30_fragprog.c:110-117). */
    if (own && c->fp_burst1 == c->burst + 1 && c->fp_range == c->range)
        return refuse(c, VFY_EACCES, "FP_ACTIVE_PROGRAM in the drawing burst (the kernel names its copy before it)");
    if (own && rd->own_begin(rd->ctx))
        return refuse(c, VFY_EACCES, "no kernel memory for the fragment program copy");
    for (uint32_t n = 0; n < 4096; n++) {
        int e = inside(c, dma, off, 16, "fragment program outside its buffer", &domain, &address);
        if (e)
            return e;
        if (read_gpu(c, domain, address, w, 16))
            return refuse(c, VFY_EACCES, "fragment program unreadable for the scan");
        if (own && rd->own_append(rd->ctx, w))
            return refuse(c, VFY_EACCES, "no kernel memory for the fragment program copy");
        int konst = !(w[2] & 0x80000000u) && ((w[1] & 3) == 2 || (w[2] & 3) == 2 || (w[3] & 3) == 2);
        off += konst ? 32 : 16;
        if (konst && (e = inside(c, dma, off - 16, 16, "fragment program constant outside its buffer", &domain,
                                 &address)))
            return e;
        if (konst && own) {
            if (read_gpu(c, domain, address, k, 16))
                return refuse(c, VFY_EACCES, "fragment program constant unreadable for the copy");
            if (rd->own_append(rd->ctx, k))
                return refuse(c, VFY_EACCES, "no kernel memory for the fragment program copy");
        }
        if (w[0] & 1) {
            if (own && rd->own_end(rd->ctx, c->range, c->burst, c->subc, R(0x0184), R(0x0188)))
                return refuse(c, VFY_EACCES, "the fragment program copy is out of the GPU's reach (DMA_TEXTURE0/1)");
            if (own)
                c->v->stats.owned_programs++;
            return 0;
        }
    }
    return refuse(c, VFY_EACCES, "fragment program without END within 4096 instructions");
}

/* Texture formats and their size (nv30-40_3d.xml.h:1651-1710 and the
 * nv30_format.c:32-47 additions): bytes per texel, or per 4x4 block for DXT
 * (bit 8 set). 0: not admitted. */
static uint32_t tex_cpp(int curie, uint32_t f)
{
    if (curie) {
        switch ((f >> 8) & 0x1f) {
        case 0x01: return 1;
        case 0x02: case 0x03: case 0x04: case 0x0b: case 0x12: case 0x14: case 0x18: return 2;
        case 0x05: case 0x10: case 0x15: case 0x1c: case 0x1f: return 4;
        case 0x06: return 0x100 | 8;
        case 0x07: case 0x08: return 0x100 | 16;
        case 0x1a: return 8;
        case 0x1b: return 16;
        default: return 0;
        }
    }
    switch ((f >> 8) & 0xff) {
    case 0x00: case 0x01: case 0x0b: case 0x13: case 0x1b: return 1;
    case 0x02: case 0x04: case 0x05: case 0x10: case 0x11: case 0x17: case 0x1a: case 0x1d: case 0x20: case 0x2c:
    case 0x2d: case 0x28: case 0x44: case 0x45: case 0x46: case 0x47: case 0x32: case 0x35: return 2;
    case 0x06: case 0x07: case 0x12: case 0x1e: case 0x2a: case 0x2b: case 0x33: case 0x36: case 0x4c: return 4;
    case 0x0c: return 0x100 | 8;
    case 0x0e: case 0x0f: return 0x100 | 16;
    case 0x4a: return 8;
    case 0x4b: return 16;
    default: return 0;
    }
}

static uint32_t pot(uint32_t x)
{
    uint32_t p = 1;
    while (p < x && p < 0x80000000u)
        p <<= 1;
    return x ? p : 0;
}

static int nv30_rect(uint32_t f)
{
    switch ((f >> 8) & 0xff) {
    case 0x10: case 0x11: case 0x12: case 0x13: case 0x17: case 0x1b: case 0x1d: case 0x1e: case 0x20: case 0x2b:
    case 0x2d: case 0x36: case 0x46: case 0x47: case 0x35: return 1;
    default: return 0;
    }
}

/* Size of an enabled texture as the upstream layout puts it in memory
 * (nv30_miptree.c nv30_miptree_create: per level pitch x rows x depth,
 * uniform pitch for linear textures, cube faces of 128-byte aligned layers)
 * from the registers the hardware reads (nv30_texture.c:236-300). */
static int texture(struct ctx *c, int curie, uint32_t unit)
{
    uint32_t base = 0x1a00 + 0x20 * unit, f = R(base + 4), npot = R(base + 0x18);
    uint32_t cpp = tex_cpp(curie, f), dims = (f >> 4) & 0xf, cube = f & 4;
    uint32_t w, h, d = 1, levels = 1, pitch = 0;
    uint32_t dma = (f & 3) == 1 ? R(0x0184) : (f & 3) == 2 ? R(0x0188) : 0;
    if (!cpp || !dma || dims < 1 || dims > 3)
        return refuse(c, VFY_EACCES, "texture format, dimensions or DMA not admitted");
    if (curie) {
        uint32_t s1 = R(0x1840 + 4 * unit);
        w = npot >> 16;
        h = npot & 0xffff;
        if (dims == 3)
            d = s1 >> 20;
        if (f & 0x2000)                 /* NV40_3D_TEX_FORMAT_LINEAR */
            pitch = s1 & 0xfffff;
        else {
            /* Swizzled layouts are power-of-two (nv30_miptree.c:443-468
             * gives every NPOT texture a uniform pitch, i.e. LINEAR); the
             * hardware's swizzled addressing of an NPOT size is not
             * documented, so the extent is taken at the next power of two. */
            w = pot(w);
            h = pot(h);
            d = pot(d);
        }
        levels = (f >> 16) & 0xf;       /* NV40_3D_TEX_FORMAT_MIPMAP_COUNT */
    } else if (nv30_rect(f)) {
        w = npot >> 16;
        h = npot & 0xffff;
        pitch = R(base + 0x10) >> 16;   /* NV30_3D_TEX_SWIZZLE_RECT_PITCH */
    } else {
        uint32_t lu = (f >> 20) & 0xf, lv = (f >> 24) & 0xf, lw = (f >> 28) & 0xf;
        w = 1u << lu;
        h = 1u << lv;
        if (dims == 3)
            d = 1u << lw;
        /* NV30_3D_TEX_FORMAT_MIPMAP (0x00080000, nv30-40_3d.xml.h:1713; bit 3
         * is NO_BORDER, which upstream always sets, nv30_texture.c:236): a
         * chain of the log2 base sizes, of which the sampler reads the levels
         * up to TEX_ENABLE's MIPMAP_MAX_LOD (round 7, owner correction:
         * trust the hardware). rnndb documents MAX_LOD as the integer field
         * of bits 14-17 on RANKINE (nv30-40_3d.xml.h:1798-1799; envytools
         * rnndb/graph/nv30-40_3d.xml TEX_ENABLE, 058c4f7092a2); upstream
         * writes the clamped LOD in 1/256 steps at bit 6 (nv30_fragtex.c:123,
         * nv30_texture.c:178), so bits 6-13 are its fraction, and a
         * fractional maximum lets a trilinear fetch blend in the next level:
         * one more level then. GL's LOD clamp (minification never selects a
         * level above MAX_LOD) gives the bound; capped by the full chain. */
        if (f & 0x00080000u) {
            uint32_t m = lu > lv ? lu : lv, en = R(base + 0xc);
            uint32_t full = (dims == 3 && lw > m ? lw : m) + 1;
            uint32_t reach = ((en >> 14) & 0xf) + 1 + ((en & 0x3fc0u) ? 1 : 0);
            levels = reach < full ? reach : full;
        }
    }
    if (!w || !h || !d || !levels || levels > 13 || w > 4096 || h > 4096 || d > 512)
        return refuse(c, VFY_EACCES, "texture size not admitted");
    uint64_t size = 0;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1, ld = d >> l ? d >> l : 1;
        uint64_t nbx = cpp & 0x100 ? (lw + 3) / 4 : lw, nby = cpp & 0x100 ? (lh + 3) / 4 : lh;
        uint64_t lp = pitch ? pitch : nbx * (cpp & 0xff);
        if (pitch && nbx * (cpp & 0xff) > pitch)
            return refuse(c, VFY_EACCES, "linear texture wider than its pitch");
        size += lp * nby * ld;
    }
    if (cube)
        size = (pitch ? size : (size + 127) & ~127ull) * 6;
    /* round 7: a partial RANKINE chain is bounded by MAX_LOD above, not refused */
    return inside(c, dma, R(base), size, "texture outside its buffer", 0, 0);
}

static int textures(struct ctx *c)
{
    int curie = c->s->subc_class[c->subc] >= 0x4097;
    /* Round 7 (owner correction: trust the hardware): the units the family
     * reports, upstream's 16 fragment samplers (nv30_screen.c:399-401), at
     * the rnndb stride 0x20 from 0x1a00 (TEX_SIZE1 at 0x1840 + 4*unit on
     * CURIE); gen_methods.py indexed_driver_methods admits their methods. */
    for (uint32_t u = 0; u < NV61_VFY_TEX_UNITS; u++) {
        uint32_t en = R(0x1a0c + 0x20 * u);
        if (en & (curie ? 0x80000000u : 0x40000000u)) {
            int e = texture(c, curie, u);
            if (e)
                return e;
        }
    }
    return 0;
}

/* NV30_3D_VTXFMT_TYPE_* component sizes (nv30-40_3d.xml.h:1467-1475). */
static uint32_t vtx_comp(uint32_t type)
{
    switch (type) {
    case 0: case 4: case 7: return 1;   /* B8G8R8A8_UNORM, U8_UNORM, U8_USCALED */
    case 1: case 3: case 5: return 2;   /* V16_SNORM, V16_FLOAT, V16_SSCALED */
    case 2: return 4;                    /* V32_FLOAT */
    default: return 0;
    }
}

/* Vertex fetch of elements [lo, hi] from every enabled array
 * (VTXFMT(i) size != 0; VTXBUF(i) offset and DMA1 bit, nv30_vbo.c:212-251). */
static int vertices(struct ctx *c, int64_t lo, int64_t hi)
{
    if (lo < 0 || hi < lo || hi > 0xffffffll)
        return refuse(c, VFY_EACCES, "vertex index range not admitted");
    for (uint32_t i = 0; i < 16; i++) {
        uint32_t fmt = R(0x1740 + 4 * i), size = (fmt >> 4) & 0xf, stride = (fmt >> 8) & 0xff;
        if (!size)
            continue;
        uint32_t comp = vtx_comp(fmt & 0xf), vb = R(0x1680 + 4 * i);
        if (!comp)
            return refuse(c, VFY_EACCES, "vertex format not admitted");
        /* VTXBUF (nv30-40_3d.xml.h:1454-1457; envytools rnndb
         * graph/nv30-40_3d.xml 058c4f7092a2): DMA1 is bit 31 (the
         * DMA_VTXBUF1 object, else DMA_VTXBUF0); OFFSET is documented as bits
         * 0-27, bits 28-30 are undocumented. Round 7 (owner correction:
         * trust the hardware; replaces the round-4 refusal): upstream
         * relocates the buffer's whole offset into the word with DMA1 OR'd
         * in (nv30_vbo.c:158-161 PUSH_RESRC ... NOUVEAU_BO_LOW, 0,
         * NV30_3D_VTXBUF_DMA1; nv30_draw.c:130-134), so a buffer at or above
         * 256 MiB of its DMA object (a 512 MiB GeForce 7 board's VRAM, the
         * NV41/NV44 512 MiB GART) sets them; they are read as the address
         * the driver wrote (bits 0-30), and the whole fetch must lie inside
         * one buffer of the submission there. */
        uint64_t elem = (fmt & 0xf) == 0 ? 4 : (uint64_t)size * comp;
        uint64_t first = (uint64_t)lo * stride, bytes = (uint64_t)(hi - lo) * stride + elem;
        uint32_t dma = vb & 0x80000000u ? R(0x01a0) : R(0x019c);
        int e = inside(c, dma, (vb & 0x7fffffffu) + first, bytes, "vertex array outside its buffer", 0, 0);
        if (e)
            return e;
    }
    return 0;
}

/* A draw reads or writes zeta only with a depth, depth-bounds or stencil
 * test on: DEPTH_TEST_ENABLE 0x0a74, DEPTH_WRITE_ENABLE 0x0a70,
 * NV35 DEPTH_BOUNDS_TEST_ENABLE 0x0380, STENCIL_ENABLE(0/1) 0x0328/0x0348.
 * Upstream's 3D blit (nv30_transfer.c nv30_transfer_rect_blit) turns them
 * off and leaves ZETA_OFFSET naming a buffer it does not reference. That
 * the hardware leaves zeta alone then is an assumption a board must confirm
 * (design section 15.4). */
static int uses_zeta(struct ctx *c)
{
    return R(0x0a74) || R(0x0a70) || R(0x0328) || R(0x0348) ||
           (c->s->subc_class[c->subc] != 0x0397 && c->s->subc_class[c->subc] != 0x0697 && R(0x0380));
}

static int draw_state(struct ctx *c)
{
    /* The pinned DDX binds VRAM to RANKINE's formerly unnamed 1AC/1B0,
     * but never enables their auxiliary surfaces. Envytools' hardware
     * method tests identify these as clip-ID and ZCULL. Admit the context
     * binding only with these effects disabled; no unchecked DMA access. */
    if (c->s->subc_class[c->subc] < 0x4097 &&
        ((R(0x01ac) && !is_null(c, R(0x01ac)) && R(0x1da4)) ||
         (R(0x01b0) && !is_null(c, R(0x01b0)) && (uses_zeta(c) || R(0x1d84)))))
        return refuse(c, VFY_EACCES, "DDX auxiliary clip-ID/ZCULL surface enabled without bounds");
    int e = render_targets(c, 1, uses_zeta(c));
    if (!e)
        e = fragment_program(c);
    if (!e)
        e = textures(c);
    return e;
}

static int64_t element_base(struct ctx *c)
{
    return c->s->subc_class[c->subc] >= 0x4097 ? (int64_t)(int32_t)R(0x173c) : 0; /* NV40_3D_VB_ELEMENT_BASE */
}

/* Round 5 (round-4 lead decision 3, second half; design section 17.1): the
 * kernel's index area. Mesa's nv30 driver emits IDXBUF_OFFSET and
 * IDXBUF_FORMAT before VERTEX_BEGIN_END and then the VB_INDEX_BATCH bursts
 * (nv30_vbo.c:480-511), and the primitive rule refuses both IDXBUF methods
 * inside a primitive, so the kernel names its area where the client names
 * its buffer: in the client's own IDXBUF methods (rewritten in the kernel's
 * copy of the stream), never with a method of its own inside a primitive,
 * which upstream never sends. Requires the sync service: each burst with an
 * index batch is preceded by a sync that waited for the GPU to be idle, so
 * the area is free again when the burst's copies are made. */
static int own_index(const struct ctx *c)
{
    const struct nv61_vfy_reader *rd = c->rd;
    return rd && rd->sync && rd->idx_area && rd->rewrite && rd->idx_copy;
}

/* 1 when DMA_VTXBUF0 (slot 0) or DMA_VTXBUF1 (slot 1) names the channel's
 * whole DMA object of `domain`, the object the index area lies in. */
static int area_slot(struct ctx *c, uint32_t domain, uint32_t slot)
{
    const struct nv61_vfy_dma *d = dma_of(c->v, R(slot ? 0x01a0 : 0x019c));
    return d && d->whole && d->domain == domain;
}

static int index_area(struct ctx *c, uint32_t *domain, uint64_t *address, uint32_t *bytes)
{
    if (c->rd->idx_area(c->rd->ctx, domain, address, bytes) || !*bytes || *address > 0xffffffffull - *bytes)
        return refuse(c, VFY_EACCES, "no kernel index area within the GPU's 32-bit IDXBUF_OFFSET");
    return 0;
}

/* IDXBUF_OFFSET (0x181c) and IDXBUF_FORMAT (0x1820) in the kernel's copy:
 * the offset becomes the area's address, the format keeps the client's TYPE
 * and takes the DMA_VTXBUF slot that reaches the area (the client's own
 * slot when it does); without such a slot the client's format stays and its
 * next index batch is refused. */
static int index_method(struct ctx *c, uint32_t mthd, uint32_t data)
{
    const struct nv61_vfy_reader *rd = c->rd;
    uint32_t domain, bytes;
    uint64_t address;
    int e = index_area(c, &domain, &address, &bytes);
    if (e)
        return e;
    if (mthd == 0x181c) {
        if (rd->rewrite(rd->ctx, c->range, c->word, (uint32_t)address))
            return refuse(c, VFY_EACCES, "IDXBUF_OFFSET could not name the kernel's index area");
        c->s->idxown = 1;
        return 0;
    }
    uint32_t want = data & 1u;
    uint32_t sel = area_slot(c, domain, want) ? want : area_slot(c, domain, want ^ 1u) ? want ^ 1u : 2u;
    c->s->idxfmt = sel < 2;
    c->s->idxsel = (uint8_t)(sel & 1u);
    if (sel < 2 && rd->rewrite(rd->ctx, c->range, c->word, (data & 0xf0u) | sel))
        return refuse(c, VFY_EACCES, "IDXBUF_FORMAT could not name the kernel's index area");
    return 0;
}

static int indexed(struct ctx *c, uint32_t data)
{
    /* VB_INDEX_BATCH: indices in memory at IDXBUF_OFFSET through VTXBUF0/1
     * (IDXBUF_FORMAT DMA1, TYPE U32/U16; nv30-40_3d.xml.h:1540-1553). */
    uint32_t fmt = R(0x1820), start = data & 0xffffff, count = (data >> 24) + 1;
    uint32_t isz = (fmt & 0xf0) == 0x10 ? 2 : (fmt & 0xf0) == 0 ? 4 : 0, dma = fmt & 1 ? R(0x01a0) : R(0x019c);
    uint32_t domain, max = 0, idx[64], adomain = 0, abytes = 0;
    uint64_t address, aaddress = 0;
    int own = own_index(c);
    if (!isz)
        return refuse(c, VFY_EACCES, "index format not admitted");
    int e = inside(c, dma, R(0x181c) + (uint64_t)start * isz, (uint64_t)count * isz, "index buffer outside its buffer",
                   &domain, &address);
    if (e)
        return e;
    if (own) {
        /* Round 5: the GPU fetches this batch from the kernel's area. */
        if ((e = index_area(c, &adomain, &aaddress, &abytes)))
            return e;
        if (!c->s->idxown)
            return refuse(c, VFY_EACCES, "index batch without an IDXBUF_OFFSET naming the kernel's index area");
        if (!c->s->idxfmt || !area_slot(c, adomain, c->s->idxsel))
            return refuse(c, VFY_EACCES, "the index copy is out of the GPU's reach (DMA_VTXBUF0/1)");
        if (c->idx_range != c->range || c->idx_burst1 != c->burst + 1) {
            c->idx_range = c->range;   /* a new drawing burst: its sync left the area idle */
            c->idx_burst1 = c->burst + 1;
            c->idx_pos = 0;
        }
        c->idx_pos = (c->idx_pos + isz - 1) & ~(isz - 1);
        if ((uint64_t)c->idx_pos + (uint64_t)count * isz > abytes || c->idx_pos / isz > 0xffffffu)
            return refuse(c, VFY_EACCES, "index data of one burst larger than the kernel's index area");
    }
    for (uint32_t n = 0; n < count;) {
        uint32_t k = count - n > (isz == 2 ? 128u : 64u) ? (isz == 2 ? 128u : 64u) : count - n;
        if (read_gpu(c, domain, address + (uint64_t)n * isz, idx, k * isz))
            return refuse(c, VFY_EACCES, "index buffer unreadable for the scan");
        if (own && c->rd->idx_copy(c->rd->ctx, c->idx_pos + n * isz, idx, k * isz))
            return refuse(c, VFY_EACCES, "no kernel memory for the index copy");
        for (uint32_t i = 0; i < k; i++) {
            uint32_t v = isz == 2 ? ((const uint16_t *)idx)[i] : idx[i];
            if (v > max)
                max = v;
        }
        n += k;
    }
    int64_t base = element_base(c);
    if ((e = vertices(c, base, base + max)))
        return e;
    if (own) {
        /* the batch word names its copy: START in elements from the area */
        if (c->rd->rewrite(c->rd->ctx, c->range, c->word, (data & 0xff000000u) | (c->idx_pos / isz)))
            return refuse(c, VFY_EACCES, "VB_INDEX_BATCH could not name the kernel's index copy");
        c->idx_pos += count * isz;
        c->v->stats.owned_indices++;
    }
    return 0;
}

static int m3d(struct ctx *c, uint32_t mthd, uint32_t data)
{
    int curie = c->s->subc_class[c->subc] >= 0x4097, e = 0;
    /* NV30_3D_DMA_* (nv30-40_3d.xml.h:89-117), bound as nv30_screen.c:698-723 */
    switch (mthd) {
    case 0x0180: case 0x01a4: case 0x01a8: e = dma_method(c, data, 1); break;
    case 0x0190: e = dma_method(c, data, 2); break;
    case 0x01ac: case 0x01b0: e = dma_method(c, data, curie ? 2 : 0); break;
    case 0x0184: case 0x0188: case 0x018c: case 0x0194: case 0x0198: case 0x019c: case 0x01a0:
        e = dma_method(c, data, 0);
        break;
    case 0x01b4: case 0x01b8: e = curie ? dma_method(c, data, 0) : 0; break;
    default: break;
    }
    if (e)
        return e;
    if (!curie && mthd == 0x1da0)
        return refuse(c, VFY_EACCES, "clip-ID clear is not a DDX operation");
    R(mthd) = data;
    /* NV30/NV40 Xv updates scissors between triangles inside BEGIN/END.
     * This can only change render-target reach, so recheck that reach at
     * each change instead of admitting an unchecked state mutation. */
    if (c->s->prim && (mthd == 0x8c0 || mthd == 0x8c4))
        return render_targets(c, 1, uses_zeta(c));
    if (mthd == 0x08e4) {
        c->fp_range = c->range;
        c->fp_burst1 = c->burst + 1;
    }
    if ((mthd == 0x181c || mthd == 0x1820) && own_index(c))
        return index_method(c, mthd, data);
    switch (mthd) {
    case 0x0104:                    /* NV04_GRAPH_NOTIFY: 16 bytes at the notifier's start */
        return is_null(c, R(0x0180)) ? 0 : inside(c, R(0x0180), 0, 16, "NOTIFY outside its notifier", 0, 0);
    case 0x1d94:                    /* CLEAR_BUFFERS: COLOR_R..A 0x10-0x80, DEPTH 1, STENCIL 2 */
        c->v->stats.launches++;
        if (!curie && (data & 3) && R(0x01b0) && !is_null(c, R(0x01b0)))
            return refuse(c, VFY_EACCES, "ZCULL clear requires an inactive auxiliary DMA");
        return render_targets(c, (data & 0xf0) != 0, (data & 3) != 0);
    case 0x1808:                    /* VERTEX_BEGIN_END */
        if (data > 10)
            return refuse(c, VFY_EINVAL, "VERTEX_BEGIN_END primitive");
        c->s->prim = data;
        if (!data)
            return 0;
        c->v->stats.launches++;
        return draw_state(c);
    case 0x1814:                    /* VB_VERTEX_BATCH: OFFSET 0-23, COUNT-1 24-31 */
        if (!c->s->prim)
            return refuse(c, VFY_EINVAL, "vertex batch outside VERTEX_BEGIN_END");
        return vertices(c, data & 0xffffff, (int64_t)(data & 0xffffff) + (data >> 24));
    case 0x180c:                    /* VB_ELEMENT_U16: two indices */
        if (!c->s->prim)
            return refuse(c, VFY_EINVAL, "elements outside VERTEX_BEGIN_END");
        if ((e = vertices(c, element_base(c) + (data & 0xffff), element_base(c) + (data & 0xffff))))
            return e;
        return vertices(c, element_base(c) + (data >> 16), element_base(c) + (data >> 16));
    case 0x1810:                    /* VB_ELEMENT_U32 */
        if (!c->s->prim)
            return refuse(c, VFY_EINVAL, "elements outside VERTEX_BEGIN_END");
        return vertices(c, element_base(c) + data, element_base(c) + data);
    case 0x1824:                    /* VB_INDEX_BATCH */
        if (!c->s->prim)
            return refuse(c, VFY_EINVAL, "index batch outside VERTEX_BEGIN_END");
        return indexed(c, data);
    case 0x1818:                    /* VERTEX_DATA: inline, no memory */
        return c->s->prim ? 0 : refuse(c, VFY_EINVAL, "vertex data outside VERTEX_BEGIN_END");
    case 0x1d70:                    /* FENCE_VALUE written at DMA_FENCE + FENCE_OFFSET (nv30_screen.c fence_emit) */
        return inside(c, R(0x01a4), R(0x1d6c), 4, "fence outside its notifier", 0, 0);
    case 0x1800:                    /* QUERY_GET: a 16-byte report at OFFSET (0-23) of DMA_QUERY */
        return inside(c, R(0x01a8), data & 0xffffff, 16, "query report outside its notifier", 0, 0);
    default:
        return 0;
    }
}

/* ---------------------------------------------------------------- M2MF --- */
/* NV03_M2MF (nv_m2mf.xml.h:78-153): BUF_NOTIFY starts the copy of
 * LINE_COUNT lines of LINE_LENGTH_IN bytes (FORMAT input/output increments
 * 1, 2 or 4) between OFFSET_IN/OUT with signed PITCH_IN/OUT. */
static int span(struct ctx *c, uint32_t dma, uint32_t offset, int32_t pitch, uint32_t len, uint32_t lines,
                const char *rule)
{
    int64_t first = 0, last = (int64_t)pitch * (lines ? lines - 1 : 0);
    int64_t lo = first < last ? first : last, hi = (first > last ? first : last) + len;
    if ((int64_t)offset + lo < 0)
        return refuse(c, VFY_EACCES, rule);
    return inside(c, dma, (uint64_t)((int64_t)offset + lo), (uint64_t)(hi - lo), rule, 0, 0);
}

static int mm2mf(struct ctx *c, uint32_t mthd, uint32_t data)
{
    uint32_t *r = c->s->m2mf;
    int e = 0;
    if (mthd >= 0x400)
        return refuse(c, VFY_EINVAL, "M2MF method");
    if ((mthd == 0x104 || mthd == 0x328) && data > 1)
        return refuse(c, VFY_EINVAL, "M2MF NOTIFY argument");
    if (mthd == 0x180)
        e = dma_method(c, data, 1);
    else if (mthd == 0x184 || mthd == 0x188)
        e = dma_method(c, data, 0);
    if (e)
        return e;
    r[mthd / 4] = data;
    if (mthd == 0x0104)
        return is_null(c, r[0x180 / 4]) ? 0 : inside(c, r[0x180 / 4], 0, 16, "NOTIFY outside its notifier", 0, 0);
    if (mthd != 0x328)
        return 0;
    c->v->stats.launches++;
    uint32_t fmt = r[0x324 / 4], in = fmt & 7, out = (fmt >> 8) & 7, len = r[0x31c / 4], lines = r[0x320 / 4];
    if ((fmt & ~0x707u) || (in != 1 && in != 2 && in != 4) ||
        (out != 1 && out != 2 && out != 4) || lines > 0x7ff || len > 0x3fffff)
        return refuse(c, VFY_EACCES, "M2MF format or size not admitted");
    if (!lines || !len)
        return 0;
    if ((e = span(c, r[0x184 / 4], r[0x30c / 4], (int32_t)r[0x314 / 4], len * in, lines, "M2MF source outside its buffer")))
        return e;
    return span(c, r[0x188 / 4], r[0x310 / 4], (int32_t)r[0x318 / 4], len * out, lines,
                "M2MF destination outside its buffer");
}

/* ------------------------------------------------------- 2D surfaces --- */
/* Object state (reg[]): SURFACE_2D 0 DMA_IMAGE_SOURCE 1 DMA_IMAGE_DESTIN
 * 2 FORMAT 3 PITCH 4 OFFSET_SOURCE 5 OFFSET_DESTIN; SURFACE_SWZ 0 DMA_IMAGE
 * 2 FORMAT 4 OFFSET (nv01_2d.xml.h:219-301). */
static int msurf(struct ctx *c, int g, uint32_t mthd, uint32_t data)
{
    struct nv61_vfy_object *o = object_of(c->s, c->s->subc_handle[c->subc]);
    int e = 0;
    if (!o)
        return refuse(c, VFY_EACCES, "surface object vanished");
    if (mthd == 0x180) {
        e = dma_method(c, data, 1);
        if (!e) o->reg[6] = data;
        return e;
    }
    if (mthd == 0x104) {
        if (data > 1)
            return refuse(c, VFY_EINVAL, "surface NOTIFY argument");
        return is_null(c, o->reg[6]) ? 0 : inside(c, o->reg[6], 0, 16, "surface NOTIFY outside its notifier", 0, 0);
    }
    if (mthd == 0x184 || (g == G_SURF2D && mthd == 0x188)) {
        if ((e = dma_method(c, data, 0)))
            return e;
        o->reg[(mthd - 0x184) / 4] = data;
        return 0;
    }
    if (g == G_SURF2D) {
        if (mthd == 0x300 && (data < 1 || data > 0xb))
            return refuse(c, VFY_EINVAL, "2D surface format encoding");
        if (mthd >= 0x300 && mthd <= 0x30c)
            o->reg[2 + (mthd - 0x300) / 4] = data;
    } else {
        if (mthd == 0x300 && ((data & 0xff00) || (data & 0xff) < 1 ||
            (data & 0xff) > 0xb || ((data >> 16) & 0xff) > 12 || (data >> 24) > 12))
            return refuse(c, VFY_EINVAL, "swizzled surface format encoding");
        if (mthd == 0x300)
            o->reg[2] = data;
        else if (mthd == 0x304)
            o->reg[4] = data;
    }
    return 0;
}

/* SURFACE_2D/SWZ FORMAT colours (nv01_2d.xml.h:255-295). */
static uint32_t surf_cpp(uint32_t fmt)
{
    switch (fmt & 0xff) {
    case 0x01: return 1;
    case 0x02: case 0x03: case 0x04: case 0x05: return 2;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0a: case 0x0b: return 4;
    default: return 0;
    }
}

/* DDX context references are PFIFO RAMHT lookups in this channel. Checking
 * again at a launch also detects GPUOBJ_FREE after the method was written. */
static int object_ref(struct ctx *c, uint32_t h, int group, int nullable)
{
    struct nv61_vfy_object *o = object_of(c->s, h);
    if (o && ((nullable && is_null(c, h)) || group_of(c->v, o->oclass) == group))
        return 0;
    return refuse(c, VFY_EACCES, "DDX context reference has the wrong class or channel owner");
}

static int rect_span(struct ctx *c, struct nv61_vfy_object *surf, int source,
                     uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t cpp = surf_cpp(surf->reg[2]);
    uint32_t pitch = source ? surf->reg[3] & 0xffff : surf->reg[3] >> 16;
    if (!cpp || x > 0x7fff || y > 0x7fff || w > 0x7fff || h > 0x7fff ||
        x + w > 0x8000 || y + h > 0x8000 || !pitch || (uint64_t)(x + w) * cpp > pitch)
        return refuse(c, VFY_EACCES, "DDX rectangle format, coordinates or pitch");
    if (!w || !h)
        return 0;
    return inside(c, surf->reg[source ? 0 : 1],
                  (uint64_t)surf->reg[source ? 4 : 5] + (uint64_t)y * pitch + (uint64_t)x * cpp,
                  (uint64_t)(h - 1) * pitch + (uint64_t)w * cpp,
                  source ? "DDX source outside its submission BO" : "DDX destination outside its submission BO", 0, 0);
}

static int ddx_launch(struct ctx *c, int g, struct nv61_vfy_object *o, uint32_t mthd)
{
    uint32_t *r = o->reg, sh = r[(g == G_RECT ? 0x198 : 0x19c) / 4];
    int e = object_ref(c, sh, G_SURF2D, 0);
    if (e)
        return e;
    struct nv61_vfy_object *surf = object_of(c->s, sh);
    uint32_t op = r[0x2fc / 4];
    if (op != 1 && op != 3)
        return refuse(c, VFY_EACCES, "DDX operation is neither ROP_AND nor SRCCOPY");
    if (op == 1) {
        if ((e = object_ref(c, r[(g == G_RECT ? 0x18c : 0x190) / 4], G_ROP, 0)) ||
            (e = object_ref(c, r[(g == G_RECT ? 0x188 : 0x18c) / 4], G_PATTERN, 0)))
            return e;
    }
    c->v->stats.launches++;
    if (g == G_RECT) {
        uint32_t point = r[(mthd - 4) / 4], size = r[mthd / 4];
        if (r[0x300 / 4] < 1 || r[0x300 / 4] > 3)
            return refuse(c, VFY_EACCES, "DDX rectangle colour format");
        return rect_span(c, surf, 0, point >> 16, point & 0xffff, size >> 16, size & 0xffff);
    }
    if ((e = object_ref(c, r[0x188 / 4], G_CLIP, 1)))
        return e;
    uint32_t point = r[0x304 / 4], size = r[0x308 / 4];
    if (g == G_BLIT) {
        uint32_t src = r[0x300 / 4];
        if ((e = rect_span(c, surf, 1, src & 0xffff, src >> 16, size & 0xffff, size >> 16)))
            return e;
    } else {
        uint32_t iw = r[0x30c / 4] & 0xffff, ih = r[0x30c / 4] >> 16;
        uint32_t fmt = r[0x300 / 4], cpp = fmt <= 3 ? 2 : 4;
        uint64_t words = ((uint64_t)iw * cpp + 3) / 4 * ih;
        if (!iw || !ih || fmt < 1 || fmt > 5 || op != 3 ||
            (size & 0xffff) > iw || (size >> 16) > ih || r[0x4fc / 4] >= words)
            return refuse(c, VFY_EACCES, "DDX IFC input extent or excess inline data");
        r[0x4fc / 4]++;
    }
    return rect_span(c, surf, 0, point & 0xffff, point >> 16, size & 0xffff, size >> 16);
}

static int mddx(struct ctx *c, int g, uint32_t m, uint32_t data)
{
    struct nv61_vfy_object *o = object_of(c->s, c->s->subc_handle[c->subc]);
    uint32_t *r = o->reg;
    int e = 0;
    if (m == 0x100) /* NOP: data is ignored by the hardware. */
        return 0;
    if (m == 0x104) {
        if (data > 1)
            return refuse(c, VFY_EINVAL, "DDX NOTIFY argument");
        return is_null(c, r[0x180 / 4]) ? 0 : inside(c, r[0x180 / 4], 0, 16, "DDX NOTIFY outside its notifier", 0, 0);
    }
    if (m == 0x180)
        e = dma_method(c, data, 1);
    else if (m >= 0x184 && m < 0x200) {
        if (g == G_RECT) {
            switch (m) {
            case 0x184: e = object_ref(c, data, G_NULL, 1); break;
            case 0x188: e = object_ref(c, data, G_PATTERN, 1); break;
            case 0x18c: e = object_ref(c, data, G_ROP, 1); break;
            case 0x198: e = object_ref(c, data, G_SURF2D, 0); break;
            default: return refuse(c, VFY_EACCES, "DDX rectangle reference");
            }
        } else if (g == G_BLIT || g == G_IFC) {
            switch (m) {
            case 0x184: e = object_ref(c, data, G_NULL, 1); break;
            case 0x188: e = object_ref(c, data, G_CLIP, 1); break;
            case 0x18c: e = object_ref(c, data, G_PATTERN, 1); break;
            case 0x190: e = object_ref(c, data, G_ROP, 1); break;
            case 0x194: e = object_ref(c, data, G_BETA1, 1); break;
            case 0x198: e = object_ref(c, data, G_BETA4, 1); break;
            case 0x19c: e = object_ref(c, data, G_SURF2D, 0); break;
            default: return refuse(c, VFY_EACCES, "DDX blit/IFC reference");
            }
        }
    } else if (g == G_BETA1 && m == 0x300 && (data & 0x80000000u))
        e = refuse(c, VFY_EINVAL, "negative beta factor");
    else if (g == G_ROP && m == 0x300 && data > 255)
        e = refuse(c, VFY_EINVAL, "ROP is an eight-bit truth table");
    else if (g == G_CLIP && (m == 0x300 || m == 0x304) && (data & 0x80008000u))
        e = refuse(c, VFY_EINVAL, "DDX clip signed coordinates or extents");
    else if (g == G_PATTERN && ((m == 0x300 && (data < 1 || data > 3)) ||
             (m == 0x304 && (data < 1 || data > 2)) || (m == 0x308 && data > 2) ||
             (m == 0x30c && data != 1)))
        e = refuse(c, VFY_EINVAL, "DDX monochrome pattern encoding");
    else if ((g == G_RECT || g == G_BLIT || g == G_IFC) && m == 0x2fc && data != 1 && data != 3)
        e = refuse(c, VFY_EINVAL, "DDX operation encoding");
    else if (g == G_RECT && ((m == 0x300 && (data < 1 || data > 3)) ||
             (m == 0x304 && (data < 1 || data > 2))))
        e = refuse(c, VFY_EINVAL, "DDX rectangle format encoding");
    else if (g == G_IFC && m == 0x300 && (data < 1 || data > 5))
        e = refuse(c, VFY_EINVAL, "DDX IFC colour format encoding");
    else if (g == G_BLIT && m >= 0x120 && m <= 0x134 &&
             (o->oclass != 0x9f || data > (m == 0x134 ? 1u : m >= 0x12c ? 0u : 2u)))
        e = refuse(c, VFY_EINVAL, "NV15 flip counter or CRTC encoding");
    if (e)
        return e;
    if (g == G_IFC && m >= 0x400)
        return ddx_launch(c, g, o, m);
    if (m >= 0x500)
        return refuse(c, VFY_EINVAL, "DDX state method outside shadow");
    r[m / 4] = data;
    if (g == G_IFC && m == 0x30c)
        r[0x4fc / 4] = 0;
    if ((g == G_RECT && m >= 0x404 && (m & 7) == 4) || (g == G_BLIT && m == 0x308))
        return ddx_launch(c, g, o, m);
    return 0;
}

/* ---------------------------------------------------------------- SIFM --- */
/* NV03_SIFM/NV05_SIFM (nv01_2d.xml.h:890-984): source SIZE (h << 16 | w),
 * FORMAT (pitch in 0-15), OFFSET through DMA_IMAGE; destination the bound
 * surface object, clipped to CLIP_POINT/CLIP_SIZE. POINT starts the
 * operation (it is the last method upstream writes, nv30_transfer.c
 * nv30_transfer_rect_sifm). */
static uint32_t sifm_cpp(uint32_t fmt)
{
    switch (fmt) {
    case 1: case 2: case 7: return 2;
    case 3: case 4: return 4;
    case 5: case 6: return 2; /* packed YUV: four bytes per two pixels */
    case 8: case 9: return 1;
    default: return 0;
    }
}

static int msifm(struct ctx *c, uint32_t mthd, uint32_t data)
{
    uint32_t *r = c->s->sifm;
    int e = 0;
    if (mthd >= 0x420)
        return refuse(c, VFY_EINVAL, "SIFM method");
    switch (mthd) {
    case 0x180: e = dma_method(c, data, 1); break;
    case 0x184: e = dma_method(c, data, 0); break;
    case 0x188: e = object_ref(c, data, G_PATTERN, 1); break;
    case 0x18c: e = object_ref(c, data, G_ROP, 1); break;
    case 0x190: e = object_ref(c, data, G_BETA1, 1); break;
    case 0x194: e = object_ref(c, data, G_BETA4, 1); break;
    case 0x198: {
        struct nv61_vfy_object *o = object_of(c->s, data);
        int g = o ? group_of(c->v, o->oclass) : G_NONE;
        if (!is_null(c, data) && g != G_SURF2D && g != G_SWZ)
            e = refuse(c, VFY_EACCES, "SIFM surface must be a surface object of this channel");
        break;
    }
    default: break;
    }
    if (e)
        return e;
    if ((mthd == 0x104 && data > 1) ||
        (mthd == 0x300 && !sifm_cpp(data)) ||
        (mthd == 0x304 && data != 3) || (mthd == 0x2fc && data > 2) ||
        (mthd == 0x404 && ((data & 0xfefc0000u) || !((data >> 16) & 3) || ((data >> 16) & 3) > 2)))
        return refuse(c, VFY_EINVAL, "SIFM operation/conversion/filter encoding");
    r[mthd / 4] = data;
    if (mthd == 0x0104)
        return is_null(c, r[0x180 / 4]) ? 0 : inside(c, r[0x180 / 4], 0, 16, "NOTIFY outside its notifier", 0, 0);
    if (mthd != 0x40c)
        return 0;
    c->v->stats.launches++;
    /* source */
    uint32_t sw = r[0x400 / 4] & 0xffff, sh = r[0x400 / 4] >> 16, spitch = r[0x404 / 4] & 0xffff;
    uint32_t scpp = sifm_cpp(r[0x300 / 4]);
    /* Packed YUV fetches a complete pair, including at the right edge. */
    if (!scpp || ((r[0x300 / 4] == 5 || r[0x300 / 4] == 6) && (sw & 1)) ||
        (uint64_t)sw * scpp > spitch)
        return refuse(c, VFY_EACCES, "SIFM source format or pitch not admitted");
    if (sw && sh && (e = inside(c, r[0x184 / 4], r[0x408 / 4], (uint64_t)sh * spitch, "SIFM source outside its buffer", 0, 0)))
        return e;
    /* destination: the surface bound with SURFACE (NV05) or SURFACE_DST */
    uint32_t sh_ = r[0x198 / 4];
    struct nv61_vfy_object *o = object_of(c->s, sh_);
    if (!o || is_null(c, sh_))
        return refuse(c, VFY_EACCES, "SIFM without a destination surface");
    uint32_t cx = r[0x308 / 4] & 0xffff, cy = r[0x308 / 4] >> 16, cw = r[0x30c / 4] & 0xffff, ch = r[0x30c / 4] >> 16;
    uint32_t ox = r[0x310 / 4] & 0xffff, oy = r[0x310 / 4] >> 16, ow = r[0x314 / 4] & 0xffff, oh = r[0x314 / 4] >> 16;
    if (((cx | cy | cw | ch | ox | oy | ow | oh) & 0x8000) ||
        cx + cw > 0x8000 || cy + ch > 0x8000 || ox + ow > 0x8000 || oy + oh > 0x8000)
        return refuse(c, VFY_EACCES, "SIFM signed coordinates or extents wrap");
    uint32_t dcpp = surf_cpp(o->reg[2]);
    if (!dcpp)
        return refuse(c, VFY_EACCES, "SIFM destination format not admitted");
    if (!cw || !ch)
        return 0;
    if (group_of(c->v, o->oclass) == G_SWZ) {
        uint32_t lu = (o->reg[2] >> 16) & 0xff, lv = (o->reg[2] >> 24) & 0xff;
        if (lu > 12 || lv > 12 || cx + cw > (1u << lu) || cy + ch > (1u << lv))
            return refuse(c, VFY_EACCES, "SIFM clip outside the swizzled surface");
        return inside(c, o->reg[0], o->reg[4], ((uint64_t)1 << lu) * ((uint64_t)1 << lv) * dcpp,
                      "swizzled surface outside its buffer", 0, 0);
    }
    uint32_t dpitch = o->reg[3] >> 16;
    if ((uint64_t)(cx + cw) * dcpp > dpitch)
        return refuse(c, VFY_EACCES, "SIFM clip wider than the surface pitch");
    return inside(c, o->reg[1], o->reg[5], (uint64_t)(cy + ch) * dpitch, "2D surface outside its buffer", 0, 0);
}

/* ---------------------------------------------------------- the stream --- */
static int bind(struct ctx *c, uint32_t handle)
{
    struct nv61_vfy_state *s = c->s;
    struct nv61_vfy_object *o = object_of(s, handle);
    int g = o ? group_of(c->v, o->oclass) : G_NONE;
    if (!o || g == G_NONE || g == G_NULL)
        return refuse(c, VFY_EACCES, "bind of an object this channel does not own or whose class has no rules");
    if (g >= G_BETA1) {
        uint32_t *h = &s->ddx_object[g - G_BETA1];
        if (*h && *h != handle)
            return refuse(c, VFY_EACCES, "a second DDX object of its group on the channel");
        *h = handle;
    }
    if (g == G_RANKINE || g == G_CURIE) {
        if (s->has3d && s->obj3d != handle)
            return refuse(c, VFY_EACCES, "a second 3D object on the channel");
        s->has3d = 1;
        s->obj3d = handle;
    } else if (g == G_M2MF) {
        if (s->hasm2mf && s->objm2mf != handle)
            return refuse(c, VFY_EACCES, "a second M2MF object on the channel");
        s->hasm2mf = 1;
        s->objm2mf = handle;
    } else if (g == G_SIFM) {
        if (s->hassifm && s->objsifm != handle)
            return refuse(c, VFY_EACCES, "a second SIFM object on the channel");
        s->hassifm = 1;
        s->objsifm = handle;
    } else if (g == G_SURF2D || g == G_SWZ) {
        /* Round 4 review: one surface object of each group per channel, as
         * nv30_screen.c:773-800 creates them; the surface state is shadowed
         * per object (msurf), which matches the channel's context only while
         * each group has one object. */
        uint32_t *obj = g == G_SURF2D ? &s->objsurf2d : &s->objswz;
        uint8_t *has = g == G_SURF2D ? &s->hassurf2d : &s->hasswz;
        if (*has && *obj != handle)
            return refuse(c, VFY_EACCES, "a second surface object of its group on the channel");
        *has = 1;
        *obj = handle;
    }
    s->subc_handle[c->subc] = handle;
    s->subc_class[c->subc] = o->oclass;
    c->v->stats.binds++;
    return 0;
}

/* Round 4 review: what may come between VERTEX_BEGIN_END and its STOP:
 * the STOP or a new BEGIN, the vertex batches and elements (nv30_vbo.c:
 * 345-542, nv30_push.c:259-280, nv30_draw.c:140-197), and the immediate
 * vertex attributes of nv30-40_3d.xml.h, which upstream's 3D blit sends
 * there (nv30_transfer.c:344-366: VTX_ATTR_3F(8), VTX_ATTR_2I(0)):
 * VTX_ATTR_3I_XY/Z 0x0a80-0x0aff, EDGEFLAG 0x145c, 3F 0x1500-0x15ff,
 * 2F 0x1880-0x18ff, 2I 0x1900-0x193f, 4UB 0x1940-0x197f, 4I 0x1980-0x19ff,
 * 4F 0x1c00-0x1cff, 1F 0x1e40-0x1e7f. None of them reaches memory. */
static int vertex_data(uint32_t mthd)
{
    switch (mthd) {
    case 0x1808: case 0x180c: case 0x1810: case 0x1814: case 0x1818: case 0x1824: case 0x145c:
        return 1;
    default:
        return (mthd >= 0x0a80 && mthd < 0x0b00) || (mthd >= 0x1500 && mthd < 0x1600) ||
               (mthd >= 0x1880 && mthd < 0x1a00) || (mthd >= 0x1c00 && mthd < 0x1d00) ||
               (mthd >= 0x1e40 && mthd < 0x1e80);
    }
}

static int method(struct ctx *c, uint32_t subc, uint32_t mthd, uint32_t data)
{
    c->subc = subc;
    c->mthd = mthd;
    c->data = data;
    c->v->stats.methods++;
    /* Round 4 review: between VERTEX_BEGIN_END and its STOP upstream emits
     * only vertex data (vertex_data above), on the 3D subchannel. The draw
     * state (render targets, fragment program, textures) is checked at the
     * BEGIN; a change before the vertices would draw with state no check
     * saw, so every other method there is refused, on any subchannel. */
    if (c->s->prim) {
        int g3 = group_of(c->v, c->s->subc_class[subc]);
        if ((g3 != G_RANKINE && g3 != G_CURIE) ||
            (!vertex_data(mthd) && mthd != 0x8c0 && mthd != 0x8c4))
            return refuse(c, VFY_EACCES, "method inside VERTEX_BEGIN_END other than vertex data");
    }
    if (!mthd)
        return bind(c, data);
    if (mthd < 0x100)
        return refuse(c, VFY_EACCES, "subchannel/FIFO method (reference counter, semaphores) from a client");
    uint32_t cls = c->s->subc_class[subc];
    if (!cls)
        return refuse(c, VFY_EACCES, "method on an unbound subchannel");
    int g = group_of(c->v, cls);
    const uint32_t *t = table_of(g);
    if (!t || mthd >= 0x2000 || !((t[mthd / 128] >> ((mthd / 4) % 32)) & 1)) {
        /* Round 7: units 8-15 are admitted at the rnndb stride
         * (gen_methods.py indexed_driver_methods; round-4 decision 4, which
         * refused them, is replaced by the owner's correction). */
        return refuse(c, VFY_EACCES, "method not defined for the bound class (methods.h)");
    }
    switch (g) {
    case G_RANKINE: case G_CURIE: return m3d(c, mthd, data);
    case G_M2MF: return mm2mf(c, mthd, data);
    case G_SURF2D: case G_SWZ: return msurf(c, g, mthd, data);
    case G_SIFM: return msifm(c, mthd, data);
    case G_BETA1: case G_BETA4: case G_ROP: case G_PATTERN: case G_CLIP: case G_RECT: case G_BLIT: case G_IFC:
        return mddx(c, g, mthd, data);
    default: return refuse(c, VFY_EACCES, "class has no rules");
    }
}

/* NV04 DMA command words (nouveau_dma.h; envytools FIFO "DMA pusher"):
 * method header (count << 18 | subc << 13 | mthd, bit 30 non-incrementing),
 * old jump (001 in 31-29), jump (bits 1-0 = 1), call (= 2), return
 * (0x00020000). Bits 16-17 and 29 of a method header must be zero. */
static int range(struct ctx *c, const uint32_t *w, uint32_t n)
{
    struct nv61_vfy *v = c->v;
    if (v->suffix0 || v->suffix1) {
        if (n < 2 || w[n - 2] != v->suffix0 || w[n - 1] != v->suffix1)
            return refuse(c, VFY_EINVAL, "pushed range does not end with the kernel suffix");
        n -= 2;
    }
    for (uint32_t i = 0; i < n;) {
        uint32_t h = w[i];
        c->burst = i;
        c->word = i++;
        if (h & 0xa0030003u)
            return refuse(c, VFY_EACCES, "jump, call, return or reserved header in a client range");
        uint32_t count = (h >> 18) & 0x7ff, subc = (h >> 13) & 7, mthd = h & 0x1ffc, ni = (h >> 30) & 1;
        if (count > n - i)
            return refuse(c, VFY_EINVAL, "method count runs past the pushed range");
        /* A burst that draws on a 3D subchannel reads the fragment program
         * (and index data) from memory: execute the verified prefix first
         * (verify.h, nv61_vfy_reader). Methods of one incrementing burst that
         * precede 0x1808 cannot write a client buffer (only QUERY_GET and
         * NOTIFY, into notifier objects). */
        uint32_t cls = c->s->subc_class[subc];
        if (c->rd && c->rd->sync && (cls == 0x0397 || cls == 0x0497 || cls == 0x0697 || cls == 0x4097 || cls == 0x4497)) {
            int draw = 0;
            for (uint32_t k = 0; k < count && !draw; k++) {
                uint32_t mk = ni ? mthd : mthd + 4 * k;
                draw = (mk == 0x1808 && w[i + k]) || mk == 0x1824;
            }
            if (draw) {
                v->live = *c->s;
                v->stats.syncs++;
                if (c->rd->sync(c->rd->ctx, c->range, c->word))
                    return refuse(c, VFY_EACCES, "the verified prefix could not be executed before the draw");
            }
        }
        for (uint32_t k = 0; k < count; k++) {
            c->word = i;
            int e = method(c, subc, mthd, w[i++]);
            if (e)
                return e;
            if (!ni)
                mthd += 4;
            if (mthd >= 0x2000 && k + 1 < count)
                return refuse(c, VFY_EINVAL, "incrementing method past 0x1ffc");
        }
    }
    v->stats.words += n;
    return 0;
}

void nv61_vfy_init(struct nv61_vfy *v, uint32_t chipset)
{
    __builtin_memset(v, 0, sizeof(*v));
    v->chipset = chipset;
    /* nouveau_gem.c:936-938: chipset >= 0x25 ends every range with RET. */
    v->suffix0 = chipset >= 0x25 ? 0x00020000u : 0;
}

int nv61_vfy_add_object(struct nv61_vfy *v, uint32_t handle, uint32_t oclass)
{
    struct nv61_vfy_state *s = &v->live;
    if (handle == NV61_VFY_POISON || object_of(s, handle) || dma_of(v, handle))
        return -VFY_EINVAL;
    if (s->nobjects >= NV61_VFY_MAX_OBJECTS)
        return -VFY_ENOSPC;
    s->objects[s->nobjects++] = (struct nv61_vfy_object){.handle = handle, .oclass = oclass};
    return 0;
}

int nv61_vfy_add_dma(struct nv61_vfy *v, uint32_t handle, uint32_t domain, int whole, uint64_t start,
                     uint64_t limit)
{
    if (handle == NV61_VFY_POISON || object_of(&v->live, handle) || dma_of(v, handle) || limit < start ||
        (domain != NV61_VFY_VRAM && domain != NV61_VFY_GART))
        return -VFY_EINVAL;
    if (v->ndmas >= NV61_VFY_MAX_DMAS)
        return -VFY_ENOSPC;
    v->dmas[v->ndmas++] = (struct nv61_vfy_dma){.handle = handle, .domain = domain, .whole = whole ? 1 : 0,
                                                .start = start, .limit = limit};
    return 0;
}

/* Round 4 review: PFIFO resolves the handle of every object method
 * (0x0180-0x01fc) through RAMHT and hands PGRAPH the instance address
 * (Linux 6.1.100 nvkm/engine/fifo/nv04.c:153 nv04_fifo_swmthd, "handle ->
 * instance": the engine's data is the instance from PFIFO 0x003258), so after
 * GPUOBJ_FREE the channel's context still names the freed instance, which
 * nvkm may give to another object. Every shadow register that names the
 * handle therefore takes NV61_VFY_POISON, which names no object (GROBJ and
 * channel handles ~0 are refused upstream, nouveau_abi16.c:291, :463; the
 * module refuses a notifier named ~0), so its next use is refused until the
 * client sends the method again (a fresh lookup). */
static void poison(uint32_t *r, uint32_t handle)
{
    for (uint32_t m = 0x180 / 4; m < 0x200 / 4; m++)
        if (r[m] == handle)
            r[m] = NV61_VFY_POISON;
}

void nv61_vfy_remove(struct nv61_vfy *v, uint32_t handle)
{
    struct nv61_vfy_state *s = &v->live;
    if (handle == NV61_VFY_POISON)
        return;
    for (uint32_t i = 0; i < v->ndmas; i++)
        if (v->dmas[i].handle == handle)
            v->dmas[i] = v->dmas[--v->ndmas];
    for (uint32_t i = 0; i < s->nobjects; i++)
        poison(s->objects[i].reg, handle);
    for (uint32_t i = 0; i < 8; i++)
        if (s->ddx_object[i] == handle)
            s->ddx_object[i] = NV61_VFY_POISON;
    for (uint32_t i = 0; i < s->nobjects; i++)
        if (s->objects[i].handle == handle)
            s->objects[i] = s->objects[--s->nobjects];
    for (uint32_t i = 0; i < 8; i++)
        if (s->subc_handle[i] == handle)
            s->subc_handle[i] = s->subc_class[i] = 0;
    poison(s->r3d, handle);
    poison(s->m2mf, handle);
    poison(s->sifm, handle);
    for (uint32_t i = 0; i < s->nobjects; i++) {
        struct nv61_vfy_object *o = &s->objects[i];
        int g = group_of(v, o->oclass);
        if (g == G_SURF2D || g == G_SWZ) {
            /* These three slots use the older compact surface layout. */
            const uint32_t slots[] = { 0, 1, 6 };
            for (uint32_t k = 0; k < 3; k++)
                if (o->reg[slots[k]] == handle)
                    o->reg[slots[k]] = NV61_VFY_POISON;
        }
    }
    /* A freed 3D, M2MF, SIFM or surface object retires its group on the
     * channel: the engine state is the channel's context, not the object's,
     * so the hardware keeps it and the shadow keeps it too; a later object
     * of the same group is refused ("a second ... object"): upstream creates
     * one of each per channel and frees them only with the channel
     * (nv30_screen.c nv30_screen_destroy). */
    if (s->has3d && s->obj3d == handle)
        s->obj3d = NV61_VFY_POISON;
    if (s->hasm2mf && s->objm2mf == handle)
        s->objm2mf = NV61_VFY_POISON;
    if (s->hassifm && s->objsifm == handle)
        s->objsifm = NV61_VFY_POISON;
    if (s->hassurf2d && s->objsurf2d == handle)
        s->objsurf2d = NV61_VFY_POISON;
    if (s->hasswz && s->objswz == handle)
        s->objswz = NV61_VFY_POISON;
}

int nv61_vfy_submit(struct nv61_vfy *v, const struct nv61_vfy_buffer *buf, uint32_t nbuf,
                    const struct nv61_vfy_range *ranges, uint32_t nranges, const struct nv61_vfy_reader *rd,
                    struct nv61_vfy_fault *f)
{
    if (f)
        __builtin_memset(f, 0, sizeof(*f));
    v->work = v->live;
    struct ctx c = {.v = v, .s = &v->work, .buf = buf, .nbuf = nbuf, .rd = rd, .f = f};
    for (uint32_t i = 0; i < nranges; i++) {
        c.range = i;
        c.word = 0;
        v->stats.ranges++;
        int e = range(&c, ranges[i].words, ranges[i].count);
        if (e && c.restart) {
            v->stats.restarts++;     /* round 10: not a refusal; nothing of work is kept */
            return -VFY_EAGAIN;
        }
        if (e) {
            v->stats.refused++;
            return e;
        }
    }
    v->live = v->work;
    return 0;
}
