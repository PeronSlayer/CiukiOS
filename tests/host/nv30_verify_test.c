/* SPDX-License-Identifier: MIT
 * fx-nv30 round 3: unit test of the NV30/NV40 pushbuffer verifier
 * (src/kernel/drivers/video/nv2d/nouveau61/verify.c). Each case builds a
 * channel the way the nouveau DRM ABI does (the whole VRAM and GART DMA
 * objects of nouveau_chan.c, notifier objects, the objects Gallium nv30
 * creates in nv30_screen.c) and submits streams in the NV04 DMA format:
 * the streams upstream emits are admitted, and every hostile variation is
 * refused with the rule that applies, leaving the shadow state unchanged. */
#include "verify.h"
#include "methods.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        if (!(cond)) {                                                                                         \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                               \
            fprintf(stderr, __VA_ARGS__);                                                                      \
            fputc('\n', stderr);                                                                               \
            exit(1);                                                                                           \
        }                                                                                                      \
        checks++;                                                                                              \
    } while (0)

#define VRAM_BYTES (16u << 20)
#define GART_BYTES (8u << 20)
enum { H_NULL = 0x00000000, H_VRAM = 0xbeef0201, H_GART = 0xbeef0202, H_FENCE = 0xbeef1e00, H_NTFY = 0xbeef0301,
       H_QUERY = 0xbeef0351, H_3D = 0xbeef3097, H_M2MF = 0xbeef3901, H_SF2D = 0xbeef6201, H_SWZ = 0xbeef5201,
       H_SIFM = 0xbeef7701, H_UNKNOWN = 0xbeef4a01, H_BIG = 0xbeef0203 };

static uint8_t vram[VRAM_BYTES], gart[GART_BYTES];
static int rd(void *ctx, uint32_t domain, uint64_t a, void *out, uint32_t n) {
    (void)ctx;
    uint64_t lim = domain == NV61_VFY_VRAM ? VRAM_BYTES : GART_BYTES;
    if (a > lim || n > lim - a)
        return -14;
    memcpy(out, (domain == NV61_VFY_VRAM ? vram : gart) + a, n);
    return 0;
}
static const struct nv61_vfy_reader reader = {.ctx = NULL, .read = rd, .sync = NULL}; /* static memory: nothing to execute first */

/* stream builder */
struct stream {
    uint32_t w[512];
    uint32_t n;
};
static void m(struct stream *s, uint32_t subc, uint32_t mthd, int count, ...) {
    va_list ap;
    va_start(ap, count);
    s->w[s->n++] = (uint32_t)count << 18 | subc << 13 | mthd;
    for (int i = 0; i < count; i++)
        s->w[s->n++] = va_arg(ap, uint32_t);
    va_end(ap);
}
static void end(struct stream *s) {
    s->w[s->n++] = 0x00020000u;
    s->w[s->n++] = 0;
}

/* Buffers: 0 the push buffer (GART), 1 colour 64x64 A8R8G8B8 swizzled
 * (VRAM 0x100000, 16 KiB), 2 zeta (VRAM 0x104000, 16 KiB), 3 fragment
 * program (VRAM 0x108000, 256 bytes), 4 vertex buffer (GART 0x200000, 72
 * bytes: 3 vertices of 6 floats), 5 a texture (VRAM 0x110000, 8 KiB). The
 * owner's scanout is VRAM 0 and is never a client buffer. */
static const struct nv61_vfy_buffer bufs[] = {
    {NV61_VFY_GART, 0x000000, 4096}, {NV61_VFY_VRAM, 0x100000, 16384}, {NV61_VFY_VRAM, 0x104000, 16384},
    {NV61_VFY_VRAM, 0x108000, 256},  {NV61_VFY_GART, 0x200000, 72},    {NV61_VFY_VRAM, 0x110000, 8192},
    /* round 7: 6 a vertex buffer at 258 MiB of a 512 MiB GART DMA object (H_BIG) */
    {NV61_VFY_GART, 0x10200000, 72},
};

static struct nv61_vfy *channel(uint32_t chipset) {
    struct nv61_vfy *v = calloc(1, sizeof(*v));
    nv61_vfy_init(v, chipset);
    /* the class Mesa's nv30 screen picks (nv30_screen.c:43-48, 548-571):
     * CURIE 0x4097 for NV40-43/45/47/49/4B, 0x4497 for NV44/46/4A/4C/4E and
     * NV63/67; RANKINE 0x0697 for NV34 */
    uint32_t c3d = chipset < 0x40 ? 0x0697 : chipset < 0x50 && (0x0bafu >> (chipset & 15)) & 1 ? 0x4097 : 0x4497;
    CHECK(!nv61_vfy_add_dma(v, H_VRAM, NV61_VFY_VRAM, 1, 0, VRAM_BYTES - (512u << 10) - 1), "vram dma");
    CHECK(!nv61_vfy_add_dma(v, H_GART, NV61_VFY_GART, 1, 0, GART_BYTES - 1), "gart dma");
    CHECK(!nv61_vfy_add_dma(v, H_FENCE, NV61_VFY_GART, 0, 0x300000, 0x30001f), "fence");
    CHECK(!nv61_vfy_add_dma(v, H_NTFY, NV61_VFY_GART, 0, 0x300020, 0x30003f), "notify");
    CHECK(!nv61_vfy_add_dma(v, H_QUERY, NV61_VFY_GART, 0, 0x300040, 0x300fbf), "query");
    /* round 7: the NV41/NV44 GART's 512 MiB (nvkm mmu nv41/nv44 limits) */
    CHECK(!nv61_vfy_add_dma(v, H_BIG, NV61_VFY_GART, 1, 0, (512u << 20) - 1), "512 MiB GART dma");
    CHECK(!nv61_vfy_add_object(v, H_NULL, 0x0030) && !nv61_vfy_add_object(v, H_3D, c3d) &&
              !nv61_vfy_add_object(v, H_M2MF, 0x0039) && !nv61_vfy_add_object(v, H_SF2D, 0x0062) &&
              !nv61_vfy_add_object(v, H_SWZ, chipset >= 0x40 ? 0x309e : 0x039e) &&
              !nv61_vfy_add_object(v, H_SIFM, chipset >= 0x40 ? 0x3089 : 0x0389) &&
              !nv61_vfy_add_object(v, H_UNKNOWN, 0xdead),
          "objects");
    CHECK(nv61_vfy_add_object(v, H_3D, c3d) == -22 && nv61_vfy_add_dma(v, H_VRAM, 1, 1, 0, 1) == -22,
          "duplicate handles refused");
    return v;
}

static int submit(struct nv61_vfy *v, const struct stream *s, uint32_t nbuf, struct nv61_vfy_fault *f) {
    struct nv61_vfy_range r = {s->w, s->n};
    return nv61_vfy_submit(v, bufs, nbuf, &r, 1, &reader, f);
}

/* The screen set-up of nv30_screen.c:695-723: bind, then the DMA objects. */
static void setup(struct stream *s, int curie) {
    m(s, 7, 0x0000, 1, H_3D);
    m(s, 7, 0x0180, 13, H_NTFY, H_VRAM, H_GART, H_VRAM, H_NULL, H_VRAM, H_VRAM, H_VRAM, H_GART, H_FENCE, H_QUERY,
      H_NULL, H_NULL);
    if (curie)
        m(s, 7, 0x01b4, 2, H_VRAM, H_VRAM);
}
/* A frame of nv30_state_validate.c: RT 64x64 swizzled at buffer 1/2, FP,
 * vertex arrays, then clear and a draw of 3 vertices. */
static void frame(struct stream *s, int curie, uint32_t color, uint32_t zeta, uint32_t fp, uint32_t vb, uint32_t count) {
    m(s, 7, 0x0200, 3, 64u << 16, 64u << 16, 0x06060248u);   /* RT_HORIZ, RT_VERT, FORMAT swizzled A8R8G8B8 Z24S8 */
    if (curie) {
        m(s, 7, 0x022c, 1, 256u);
        m(s, 7, 0x020c, 3, 256u, color, zeta);
    } else {
        m(s, 7, 0x020c, 3, 256u << 16 | 256u, color, zeta);
    }
    m(s, 7, 0x0220, 1, 1u);
    m(s, 7, 0x08e4, 1, fp | 1u);                             /* FP_ACTIVE_PROGRAM DMA0 */
    m(s, 7, 0x1740, 2, 0x1832u, 0x1832u);                     /* VTXFMT: stride 24, 3 x float */
    m(s, 7, 0x1680, 2, 0x80000000u | (vb + 12), 0x80000000u | vb);
    m(s, 7, 0x1d90, 2, 0xff0080ffu, 0xf3u);                   /* CLEAR_COLOR_VALUE, CLEAR_BUFFERS (0x1d94) */
    m(s, 7, 0x1808, 1, 5u);
    m(s, 7, 0x1814, 1, (count - 1) << 24);
    m(s, 7, 0x1808, 1, 0u);
}

static void fragment_program(void) {
    /* MOV R0, f[COL0]; END (the shape nvfx_fragprog.c emits; a CONST source
     * pulls 16 more bytes) at buffer 3. */
    uint32_t fp[8] = {0x01001e81, 0x1c9dc801, 0x0001c800, 0x0001c800};
    memcpy(vram + 0x108000, fp, sizeof(fp));
}

#define EXPECT_REFUSED(v, s, nbuf, err, words)                                                                 \
    do {                                                                                                       \
        struct nv61_vfy_fault f_;                                                                              \
        int e_ = submit(v, s, nbuf, &f_);                                                                      \
        CHECK(e_ == (err) && f_.error == (err) && strstr(f_.rule, words), "%s: %d (%s)", #s, e_,               \
              f_.rule ? f_.rule : "admitted");                                                                 \
    } while (0)

/* round 6: every modelled chip by name (NV34, NV40, NV46, NV47, NV49, NV4A, NV4B) */
static const char *chip_label(uint32_t chipset) {
    static char labels[0x50][5];
    if (chipset >= 0x50) return "NV??";
    snprintf(labels[chipset], sizeof(labels[chipset]), "NV%02X", chipset);
    return labels[chipset];
}

static void run(uint32_t chipset) {
    int curie = chipset >= 0x40;
    const char *label = chip_label(chipset);
    (void)curie;
    fragment_program();
    struct nv61_vfy *v = channel(chipset);
    struct nv61_vfy_fault f;
    struct stream s = {0};
    setup(&s, curie);
    frame(&s, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3);
    end(&s);
    CHECK(!submit(v, &s, 6, &f), "[%s] upstream-shaped frame refused: %s (method %04x word %u)", label, f.rule,
          f.mthd, f.word);
    uint64_t launches = v->stats.launches;
    CHECK(launches == 2, "[%s] %llu launches", label, (unsigned long long)launches);

    if (!curie) {
        struct stream aux = {0};
        m(&aux, 7, 0x01ac, 2, H_VRAM, H_VRAM); end(&aux);
        CHECK(!submit(v, &aux, 6, &f), "inactive DDX auxiliary DMA binding");
        aux.n = 0; m(&aux, 7, 0x1da4, 1, 1u); m(&aux, 7, 0x1808, 1, 5u); end(&aux);
        EXPECT_REFUSED(v, &aux, 6, -13, "auxiliary");
        aux.n = 0; m(&aux, 7, 0x0a74, 1, 1u); m(&aux, 7, 0x1808, 1, 5u); end(&aux);
        EXPECT_REFUSED(v, &aux, 6, -13, "auxiliary");
        aux.n = 0; m(&aux, 7, 0x1d94, 1, 3u); end(&aux);
        EXPECT_REFUSED(v, &aux, 6, -13, "ZCULL");
        aux.n = 0; m(&aux, 7, 0x1da0, 1, 0u); end(&aux);
        EXPECT_REFUSED(v, &aux, 6, -13, "method");
        aux.n = 0; m(&aux, 7, 0x01ac, 2, H_NULL, H_NULL); end(&aux);
        CHECK(!submit(v, &aux, 6, &f), "restore auxiliary DMA NULL policy");
    }

    /* DDX RT viewport 4096 with a small linear BO: only scissored draws
     * fit. A scissor change inside Xv BEGIN/END is checked again; clears
     * cannot use the scissor to hide an oversized target. */
    struct stream clipped = {0};
    m(&clipped, 7, 0x200, 3, 4096u << 16, 4096u << 16, 0x148u);
    m(&clipped, 7, 0x8c0, 2, 16u << 16, 16u << 16);
    m(&clipped, 7, 0x1808, 1, 5u);
    m(&clipped, 7, 0x8c0, 1, 32u << 16);
    m(&clipped, 7, 0x1808, 1, 0u); end(&clipped);
    CHECK(!submit(v, &clipped, 6, &f), "DDX clipped viewport and Xv scissor: %s", f.rule);
    clipped.n = 0; m(&clipped, 7, 0x1808, 1, 5u); m(&clipped, 7, 0x8c0, 1, 65u << 16); end(&clipped);
    EXPECT_REFUSED(v, &clipped, 6, -13, "pitch");
    clipped.n = 0; m(&clipped, 7, 0x1d94, 1, 0xf0u); end(&clipped);
    EXPECT_REFUSED(v, &clipped, 6, -13, "pitch");
    clipped.n = 0;
    frame(&clipped, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3); end(&clipped);
    CHECK(!submit(v, &clipped, 6, &f), "restore baseline RT");

    /* 1. Render target over memory no buffer of the submission covers. */
    struct stream t = {0};
    frame(&t, curie, 0x000000, 0x104000, 0x108000, 0x200000, 3);   /* the owner's scanout at VRAM 0 */
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "COLOR0");
    t.n = 0;
    frame(&t, curie, 0x100000 + 64, 0x104000, 0x108000, 0x200000, 3); /* last 64 bytes past buffer 1 */
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "COLOR0");
    t.n = 0;
    frame(&t, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3);
    end(&t);
    EXPECT_REFUSED(v, &t, 3, -13, "fragment program");             /* FP buffer (3) not named this time */
    /* 2. Vertex fetch past the vertex buffer (4 vertices from 3). */
    t.n = 0;
    frame(&t, curie, 0x100000, 0x104000, 0x108000, 0x200000, 4);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "vertex array");
    /* 3. State left by an earlier submission names a buffer this one does
     * not list: the draw is checked against this submission's buffers. */
    t.n = 0;
    m(&t, 7, 0x1d94, 1, 0xf0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] clear with the inherited state: %s", label, f.rule);
    EXPECT_REFUSED(v, &t, 1, -13, "COLOR0");
    /* 4. A refused submission leaves the shadow unchanged. */
    t.n = 0;
    m(&t, 7, 0x0210, 1, 0x000000u);
    m(&t, 7, 0x1d94, 1, 0xf0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "COLOR0");
    CHECK(v->live.r3d[0x0210 / 4] == 0x100000, "[%s] refused state leaked into the shadow", label);
    /* 5. Stream structure. */
    t.n = 0;
    m(&t, 7, 0x1d94, 1, 0xf0u);
    CHECK(submit(v, &t, 6, &f) == -22 && strstr(f.rule, "suffix"), "[%s] range without the kernel suffix", label);
    const uint32_t bad_headers[] = {0x20001000u /* old jump */, 0x00001001u /* jump */, 0x00001002u /* call */,
                                    0x00020000u /* return */, 0x00010000u /* reserved bit 16 */};
    for (unsigned i = 0; i < 5; i++) {
        t.n = 0;
        t.w[t.n++] = bad_headers[i];
        end(&t);
        EXPECT_REFUSED(v, &t, 6, -13, "jump");
    }
    t.n = 0;
    t.w[t.n++] = 5u << 18 | 7u << 13 | 0x1d90;
    t.w[t.n++] = 0;
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -22, "count");
    /* 6. Subchannel/FIFO methods: the NV10 reference counter the kernel's
     * fences read, the NV11 semaphores. */
    const uint32_t fifo[] = {0x0050, 0x0060, 0x0064, 0x0068, 0x006c, 0x0004};
    for (unsigned i = 0; i < 6; i++) {
        t.n = 0;
        m(&t, 7, fifo[i], 1, 0x7fffffffu);
        end(&t);
        EXPECT_REFUSED(v, &t, 6, -13, "FIFO");
    }
    /* 7. Binding: a handle the channel does not own, an object of a class
     * without rules (unknown 0xdead), the NULL object, a second 3D object. */
    const uint32_t binds[] = {0xdeadbeef, H_UNKNOWN, H_NULL, H_VRAM};
    for (unsigned i = 0; i < 4; i++) {
        t.n = 0;
        m(&t, 3, 0x0000, 1, binds[i]);
        end(&t);
        EXPECT_REFUSED(v, &t, 6, -13, "bind");
    }
    CHECK(!nv61_vfy_add_object(v, 0xbeef3098, curie ? 0x4097 : 0x0697), "second 3D object created");
    t.n = 0;
    m(&t, 1, 0x0000, 1, 0xbeef3098u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "second 3D");
    t.n = 0;
    m(&t, 6, 0x0300, 1, 0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "unbound");
    /* 8. Methods outside the class definition. */
    const uint32_t *table = curie ? nv61_vfy_curie_methods : nv61_vfy_rankine_methods;
    uint32_t undefined = 0;
    for (uint32_t mt = 0x100; mt < 0x2000 && !undefined; mt += 4)
        if (!((table[mt / 128] >> ((mt / 4) % 32)) & 1))
            undefined = mt;
    t.n = 0;
    m(&t, 7, undefined, 1, 0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "not defined");
    /* 9. DMA objects: the fence on the whole VRAM; an unknown-use DMA slot on
     * VRAM; a DMA handle the channel does not own. */
    t.n = 0;
    m(&t, 7, 0x01a4, 1, H_VRAM);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "notifier object");
    t.n = 0;
    m(&t, 7, 0x0190, 1, H_VRAM);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "unknown use");
    t.n = 0;
    m(&t, 7, 0x0194, 1, 0xbeef0bad);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "no DMA object");
    /* 10. Fence and query reports outside their notifier objects. */
    t.n = 0;
    m(&t, 7, 0x1d6c, 2, 0x20u, 1u);   /* FENCE_OFFSET 32 of a 32-byte notifier, FENCE_VALUE */
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "fence");
    t.n = 0;
    m(&t, 7, 0x1d6c, 2, 0x1cu, 1u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] fence inside its notifier: %s", label, f.rule);
    t.n = 0;
    m(&t, 7, 0x1800, 1, 0xf80u);       /* QUERY_GET: 16 bytes at 0xf80 of a 0xf80-byte notifier */
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "query");
    /* 11. The fragment program must end inside its buffer. */
    uint32_t noend[4] = {0x01001e80, 0x1c9dc801, 0x0001c800, 0x0001c800};
    for (uint32_t o = 0; o < 256; o += 16)
        memcpy(vram + 0x108000 + o, noend, 16);
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "fragment program");
    fragment_program();
    /* 12. Textures: an enabled 64x64 A8R8G8B8 swizzled texture (16 KiB) in
     * the 8 KiB buffer 5 is refused; 32x32 (4 KiB) fits. */
    for (int size = 64; size >= 32; size /= 2) {
        t.n = 0;
        if (curie)
            m(&t, 7, 0x1a00, 7, 0x110000u, 0x00018529u, 0u, 0x80000000u, 0xaae4u, 0x01012000u,
              (uint32_t)size << 16 | (uint32_t)size);
        else
            m(&t, 7, 0x1a00, 7, 0x110000u, 0x00000629u | (size == 64 ? 0x06600000u : 0x05500000u), 0u, 0x40000000u,
              0xaae4u, 0x01012000u, 0u);
        m(&t, 7, 0x1808, 1, 5u);   /* BEGIN, then the STOP (round 4 review: was an incrementing burst) */
        m(&t, 7, 0x1808, 1, 0u);
        end(&t);
        if (size == 64)
            EXPECT_REFUSED(v, &t, 6, -13, "texture");
        else
            CHECK(!submit(v, &t, 6, &f), "[%s] 32x32 texture: %s", label, f.rule);
    }
    /* 12b. The size the hardware can fetch, not the bits upstream happens to
     * set. RANKINE: NV30_3D_TEX_FORMAT_MIPMAP is bit 19 (bit 3 is NO_BORDER,
     * always set upstream): a 32x32 texture in the last 4 KiB of buffer 5 is
     * admitted as one level and refused as a mip chain (5460 bytes), also
     * with NO_BORDER cleared. CURIE: a swizzled (non-LINEAR) NPOT 33x33
     * texture is sized at 64x64 and refused where only 33x33 x 4 bytes fit;
     * the same size LINEAR with upstream's 64-aligned pitch (192) fits. */
    for (int k = 0; k < 2; k++) {
        t.n = 0;
        if (curie) {
            uint32_t linear = k ? 0x2000u : 0u, off = k ? 0x110000u : 0x110000u + 8192u - 33u * 33u * 4u;
            m(&t, 7, 0x1840, 1, 1u << 20 | (k ? 192u : 0u));
            m(&t, 7, 0x1a00, 7, off, 0x00018529u | linear, 0u, 0x80000000u, 0xaae4u, 0x01012000u, 33u << 16 | 33u);
        } else {
            uint32_t fmt = 0x05500000u | 0x0621u | (k ? 0x8u : 0x00080000u);
            m(&t, 7, 0x1a00, 7, 0x111000u, fmt, 0u, 0x40000000u, 0xaae4u, 0x01012000u, 0u);
        }
        m(&t, 7, 0x1808, 1, 5u);   /* BEGIN, then the STOP (round 4 review: was an incrementing burst) */
        m(&t, 7, 0x1808, 1, 0u);
        end(&t);
        if (!k && curie)
            EXPECT_REFUSED(v, &t, 6, -13, "texture outside");
        else   /* round 7: RANKINE MAX_LOD 0 (TEX_ENABLE 0x40000000): the sampler reads level 0 only */
            CHECK(!submit(v, &t, 6, &f), "[%s] texture sized as the hardware fetches it (%d): %s", label, k, f.rule);
    }
    /* 12e. Round 7 (owner correction: trust the hardware; was lead decision
     * 8's refusal of a partial RANKINE chain): the levels the sampler reads
     * are bounded by TEX_ENABLE's MIPMAP_MAX_LOD (rnndb bits 14-17), one
     * more for a fractional maximum (bits 6-13, nv30_fragtex.c:123). The
     * 32x32 mip chain in the last 4 KiB of buffer 5: MAX_LOD 0 reads 4096
     * bytes (admitted above); MAX_LOD 5 the full 5460-byte chain and MAX_LOD
     * 0.5 two levels (5120 bytes): both outside. */
    if (!curie)
        for (int k = 0; k < 2; k++) {
            t.n = 0;
            m(&t, 7, 0x1a00, 7, 0x111000u, 0x05500000u | 0x0621u | 0x00080000u, 0u,
              0x40000000u | (k ? 0x2000u : 5u << 14), 0xaae4u, 0x01012000u, 0u);
            m(&t, 7, 0x1808, 1, 5u);
            m(&t, 7, 0x1808, 1, 0u);
            end(&t);
            EXPECT_REFUSED(v, &t, 6, -13, "texture outside");
        }
    t.n = 0;
    m(&t, 7, 0x1a0c, 1, 0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] texture off: %s", label, f.rule);
    /* 12d. TEX_FILTER_OPTIMIZATION of units 4-7, which nv30_fragtex.c writes
     * for every enabled unit, is admitted. Round 7 (owner correction: the
     * family reports upstream's 16 samplers): units 8-15 at the rnndb
     * strides are admitted (a disabled unit 8, its filter optimisation), and
     * an enabled unit 12 is bounded like unit 0: 32x32 in buffer 5 fits,
     * 64x64 does not. */
    t.n = 0;
    m(&t, 7, 0x0b14, 1, 0x00002dc4u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] TEX_FILTER_OPTIMIZATION(5): %s", label, f.rule);
    t.n = 0;
    m(&t, 7, 0x1b0c, 1, 0u);
    m(&t, 7, 0x0b20, 1, 0x00002dc4u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] TEX_ENABLE(8), TEX_FILTER_OPTIMIZATION(8): %s", label, f.rule);
    for (int size = 64; size >= 32; size /= 2) {
        t.n = 0;
        if (curie) {
            m(&t, 7, 0x1870, 1, 1u << 20);   /* TEX_SIZE1(12) */
            m(&t, 7, 0x1b80, 7, 0x110000u, 0x00018529u, 0u, 0x80000000u, 0xaae4u, 0x01012000u,
              (uint32_t)size << 16 | (uint32_t)size);
        } else {
            m(&t, 7, 0x1b80, 7, 0x110000u, 0x00000629u | (size == 64 ? 0x06600000u : 0x05500000u), 0u, 0x40000000u,
              0xaae4u, 0x01012000u, 0u);
        }
        m(&t, 7, 0x1808, 1, 5u);
        m(&t, 7, 0x1808, 1, 0u);
        end(&t);
        if (size == 64)
            EXPECT_REFUSED(v, &t, 6, -13, "texture outside");
        else
            CHECK(!submit(v, &t, 6, &f), "[%s] unit 12 32x32 texture: %s", label, f.rule);
    }
    t.n = 0;
    m(&t, 7, 0x1b8c, 1, 0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] unit 12 off: %s", label, f.rule);
    /* 12c. Round 7 (owner correction: trust the hardware; was the round-4
     * refusal of VTXBUF bits 28-30): the offset upstream relocates (bits
     * 0-30, nv30_vbo.c:158-161) is the address. A vertex array at 258 MiB
     * with no buffer there is outside; through the 512 MiB GART object with
     * buffer 6 there it is admitted; a fetch past buffer 6's end is not. */
    t.n = 0;
    m(&t, 7, 0x1680, 1, 0x90000000u | 0x200000u);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1814, 1, 0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 7, -13, "vertex array outside");
    for (int k = 0; k < 2; k++) {
        t.n = 0;
        m(&t, 7, 0x01a0, 1, H_BIG);
        m(&t, 7, 0x1680, 1, 0x90000000u | (0x200000u + (k ? 64u : 12u)));
        m(&t, 7, 0x1808, 1, 5u);
        m(&t, 7, 0x1814, 1, 0u);
        m(&t, 7, 0x1808, 1, 0u);
        end(&t);
        if (!k)
            CHECK(!submit(v, &t, 7, &f), "[%s] vertex array at 258 MiB: %s", label, f.rule);
        else
            EXPECT_REFUSED(v, &t, 7, -13, "vertex array outside");
    }
    t.n = 0;                             /* the frame's vertex buffers again */
    m(&t, 7, 0x01a0, 1, H_GART);
    m(&t, 7, 0x1680, 2, 0x80000000u | (0x200000u + 12u), 0x80000000u | 0x200000u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] VTXBUF restored: %s", label, f.rule);
    /* 13. M2MF (NV03_M2MF, nv_m2mf.xml.h:125-153): 3 lines of 24 bytes from
     * the 72-byte vertex buffer 4 into buffer 1 are admitted, also with a
     * negative destination pitch; a fourth source line, or a destination
     * that a negative pitch walks below buffer 1, are refused. */
    for (int k = 0; k < 4; k++) {
        t.n = 0;
        m(&t, 2, 0x0000, 1, H_M2MF);
        m(&t, 2, 0x0180, 3, H_NTFY, H_GART, H_VRAM);
        uint32_t lines = k == 1 ? 4 : 3, out = k >= 2 ? 0x100000u + (k == 2 ? 2 : 1) * 256 : 0x100000u;
        int32_t pitch = k >= 2 ? -256 : 256;
        m(&t, 2, 0x030c, 8, 0x200000u, out, 24u, (uint32_t)pitch, 24u, lines, 0x101u, 0u);
        end(&t);
        if (k == 0 || k == 2)
            CHECK(!submit(v, &t, 6, &f), "[%s] M2MF inside (%d): %s", label, k, f.rule);
        else if (k == 1)
            EXPECT_REFUSED(v, &t, 6, -13, "M2MF source");
        else
            EXPECT_REFUSED(v, &t, 6, -13, "M2MF destination");
    }
    /* 14. SIFM into a swizzled surface (nv30_transfer_rect_sifm): 64x64
     * A8R8G8B8 into buffer 1 is admitted; the surface over buffer 2's end,
     * a pattern object, or a SURFACE that is not a surface object are not. */
    for (int k = 0; k < 4; k++) {
        t.n = 0;
        m(&t, 4, 0x0000, 1, H_SWZ);
        m(&t, 4, 0x0184, 1, H_VRAM);
        m(&t, 4, 0x0300, 2, 0x0606000au, k == 1 ? 0x104000u + 64 : 0x100000u);
        m(&t, 5, 0x0000, 1, H_SIFM);
        m(&t, 5, 0x0184, 1, H_VRAM);
        m(&t, 5, 0x0198, 1, k == 3 ? H_M2MF : H_SWZ);
        if (k == 2)
            m(&t, 5, 0x0188, 1, H_UNKNOWN);
        m(&t, 5, 0x0300, 8, 3u, 3u, 0u, 64u << 16 | 64u, 0u, 64u << 16 | 64u, 1u << 20, 1u << 20);
        m(&t, 5, 0x0400, 4, 64u << 16 | 64u, 256u | 0x01010000u, 0x110000u - 0x10000u, 0u);
        end(&t);
        if (!k) {
            CHECK(!submit(v, &t, 6, &f), "[%s] SIFM inside: %s", label, f.rule);
        } else {
            struct nv61_vfy_fault g;
            int e = submit(v, &t, 6, &g);
            CHECK(e == -13, "[%s] SIFM variant %d admitted", label, k);
        }
    }
    /* 15. Inline elements and index buffers. */
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x180c, 1, 0x00010000u);
    m(&t, 7, 0x1810, 1, 2u);
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] elements 0-2: %s", label, f.rule);
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1810, 1, 3u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "vertex array");
    uint16_t idx[4] = {0, 1, 2, 3};
    memcpy(gart + 0x200000 + 64, idx, sizeof(idx));
    for (int k = 0; k < 2; k++) {
        t.n = 0;
        m(&t, 7, 0x181c, 2, 0x200040u, 0x11u);   /* IDXBUF_OFFSET, FORMAT U16 DMA1 */
        m(&t, 7, 0x1808, 1, 5u);
        m(&t, 7, 0x1824, 1, (k ? 3u : 2u) << 24);
        m(&t, 7, 0x1808, 1, 0u);
        end(&t);
        if (!k)
            CHECK(!submit(v, &t, 6, &f), "[%s] index batch 0-2: %s", label, f.rule);
        else
            EXPECT_REFUSED(v, &t, 6, -13, "vertex array");
    }
    t.n = 0;
    m(&t, 7, 0x1814, 1, 0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -22, "outside VERTEX_BEGIN_END");
    /* 15b. Round 4 review: between VERTEX_BEGIN_END and its STOP only vertex
     * data: a render target moved to the scanout after the BEGIN's check, a
     * bind and an M2MF method on other subchannels are refused; the same
     * draw without them is admitted. */
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x0210, 1, 0x000000u);
    m(&t, 7, 0x1814, 1, 2u << 24);
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "inside VERTEX_BEGIN_END");
    CHECK(v->live.r3d[0x0210 / 4] == 0x100000 && !v->live.prim, "[%s] refused primitive leaked", label);
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 2, 0x0000, 1, H_M2MF);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "inside VERTEX_BEGIN_END");
    /* the immediate vertex attributes upstream's 3D blit sends inside its
     * quad (nv30_transfer.c:344-366) are vertex data */
    t.n = 0;
    m(&t, 7, 0x1808, 1, 8u);
    for (int k = 0; k < 4; k++) {
        m(&t, 7, 0x1580, 3, 0u, 0u, 0u);
        m(&t, 7, 0x1900, 1, (uint32_t)k);
    }
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] immediate attributes inside a primitive: %s", label, f.rule);
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1814, 1, 2u << 24);
    end(&t);
    CHECK(!submit(v, &t, 6, &f) && v->live.prim == 5, "[%s] primitive left open: %s", label, f.rule);
    t.n = 0;
    m(&t, 2, 0x0300, 1, 0u);   /* the next submission continues the primitive: still only vertex data */
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "inside VERTEX_BEGIN_END");
    t.n = 0;
    m(&t, 7, 0x1814, 1, 2u << 24);
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f) && !v->live.prim, "[%s] primitive closed in the next submission: %s", label, f.rule);
    /* 16. Round 4 review: GPUOBJ_FREE of a DMA object. PFIFO resolved its
     * handle when DMA_FENCE ran, so the channel's context keeps the freed
     * instance: a new notifier under the same handle does not make the old
     * slot valid; sending DMA_FENCE again (a fresh lookup) does. */
    const uint32_t H_N2 = 0xbeef0302u;
    CHECK(!nv61_vfy_add_dma(v, H_N2, NV61_VFY_GART, 0, 0x300fc0, 0x300fff), "[%s] notifier 2", label);
    t.n = 0;
    m(&t, 7, 0x01a4, 1, H_N2);
    m(&t, 7, 0x1d6c, 2, 0u, 1u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] fence into notifier 2: %s", label, f.rule);
    nv61_vfy_remove(v, H_N2);
    CHECK(v->live.r3d[0x01a4 / 4] == NV61_VFY_POISON, "[%s] DMA_FENCE not poisoned", label);
    CHECK(!nv61_vfy_add_dma(v, H_N2, NV61_VFY_GART, 0, 0x300fc0, 0x300fff), "[%s] notifier 2 again", label);
    t.n = 0;
    m(&t, 7, 0x1d70, 1, 2u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "fence outside");
    t.n = 0;
    m(&t, 7, 0x01a4, 1, H_N2);
    m(&t, 7, 0x1d70, 1, 3u);
    end(&t);
    CHECK(!submit(v, &t, 6, &f), "[%s] fence after DMA_FENCE again: %s", label, f.rule);
    /* The poison value is never a handle; a second surface object of a
     * group already bound (SURFACE_SWZ in case 14) is refused. */
    CHECK(nv61_vfy_add_object(v, NV61_VFY_POISON, 0x0039) == -22 &&
          nv61_vfy_add_dma(v, NV61_VFY_POISON, NV61_VFY_GART, 0, 0, 15) == -22, "[%s] handle ~0 admitted", label);
    CHECK(!nv61_vfy_add_object(v, 0xbeef5202u, curie ? 0x309e : 0x039e), "[%s] second swizzled surface", label);
    t.n = 0;
    m(&t, 4, 0x0000, 1, 0xbeef5202u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "second surface");
    /* 17. GPUOBJ_FREE unbinds; the freed 3D object retires the group: the
     * channel's context keeps the 3D state (so does the shadow), and the
     * same handle and class created again cannot be bound. */
    nv61_vfy_remove(v, H_3D);
    t.n = 0;
    m(&t, 7, 0x1d94, 1, 0xf0u);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "unbound");
    CHECK(v->live.r3d[0x0210 / 4] == 0x100000 && v->live.obj3d == NV61_VFY_POISON, "[%s] 3D state not kept", label);
    CHECK(!nv61_vfy_add_object(v, H_3D, curie ? 0x4097 : 0x0697), "[%s] 3D object again", label);
    t.n = 0;
    m(&t, 7, 0x0000, 1, H_3D);
    end(&t);
    EXPECT_REFUSED(v, &t, 6, -13, "second 3D");
    printf("PASS [%s] verifier: upstream-shaped frame admitted (%llu launches checked), %llu hostile or malformed "
           "submissions refused with their rule, refused state never committed\n",
           label, (unsigned long long)launches, (unsigned long long)v->stats.refused);
    free(v);
}

/* 18. Round 5 (round-4 lead decision 3, second half; design section 17.1):
 * index data from the kernel's index area. A reader with the sync service
 * and idx_area/rewrite/idx_copy: the client's IDXBUF_OFFSET and
 * IDXBUF_FORMAT are rewritten in the stream (the kernel's copy) to the area
 * and the DMA_VTXBUF slot reaching it, every batch's indices are copied as
 * the scan read them and its START rebased to the copy; the shadow keeps the
 * client's values. */
struct own {
    struct stream *s;
    uint32_t domain, bytes;
    uint64_t address;
    int fail_area;
    unsigned syncs, rewrites;
};
static int own_sync(void *ctx, uint32_t range, uint32_t word) {
    (void)range;
    (void)word;
    ((struct own *)ctx)->syncs++;
    return 0;
}
static int own_read(void *ctx, uint32_t domain, uint64_t a, void *out, uint32_t n) { (void)ctx; return rd(NULL, domain, a, out, n); }
static int own_area(void *ctx, uint32_t *domain, uint64_t *address, uint32_t *bytes) {
    struct own *o = ctx;
    if (o->fail_area)
        return -12;
    *domain = o->domain;
    *address = o->address;
    *bytes = o->bytes;
    return 0;
}
static int own_rewrite(void *ctx, uint32_t range, uint32_t word, uint32_t value) {
    struct own *o = ctx;
    if (range || word >= o->s->n)
        return -13;
    o->s->w[word] = value;
    o->rewrites++;
    return 0;
}
static uint8_t *own_mem(struct own *o) { return (o->domain == NV61_VFY_VRAM ? vram : gart) + o->address; }
static int own_copy(void *ctx, uint32_t at, const void *data, uint32_t bytes) {
    struct own *o = ctx;
    if (at > o->bytes || bytes > o->bytes - at)
        return -28;
    memcpy(own_mem(o) + at, data, bytes);
    return 0;
}
static int own_submit(struct nv61_vfy *v, struct own *o, struct nv61_vfy_fault *f) {
    struct nv61_vfy_reader r = {.ctx = o, .read = own_read, .sync = own_sync, .idx_area = own_area,
                                .rewrite = own_rewrite, .idx_copy = own_copy};
    struct nv61_vfy_range range = {o->s->w, o->s->n};
    return nv61_vfy_submit(v, bufs, 6, &range, 1, &r, f);
}
#define OWN_REFUSED(v, o, words)                                                                               \
    do {                                                                                                       \
        struct nv61_vfy_fault f_;                                                                              \
        int e_ = own_submit(v, o, &f_);                                                                        \
        CHECK(e_ == -13 && strstr(f_.rule, words), "[%s] own index: %d (%s), want '%s'", label, e_,           \
              f_.rule ? f_.rule : "admitted", words);                                                          \
    } while (0)

static void index_copies(uint32_t chipset) {
    int curie = chipset >= 0x40;
    const char *label = chip_label(chipset);
    (void)curie;
    struct nv61_vfy_fault f;
    struct stream t = {0};
    struct own o = {&t, NV61_VFY_GART, 4096, 0x600000, 0, 0, 0};
    struct nv61_vfy *v = channel(chipset);
    uint16_t idx[4] = {0, 1, 2, 3};
    memcpy(gart + 0x200000 + 64, idx, sizeof(idx));
    setup(&t, curie);
    frame(&t, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3);
    end(&t);
    CHECK(!own_submit(v, &o, &f), "[%s] own index: frame %s", label, f.rule);
    /* (a) the upstream shape (nv30_vbo.c:483-511) */
    t.n = 0;
    m(&t, 7, 0x181c, 2, 0x200040u, 0x11u);
    uint32_t woff = 1, wfmt = 2;
    m(&t, 7, 0x1808, 1, 5u);
    t.w[t.n++] = 0x40000000u | 1u << 18 | 7u << 13 | 0x1824;
    uint32_t wb = t.n;
    t.w[t.n++] = 2u << 24;
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    memset(own_mem(&o), 0xee, 64);
    CHECK(!own_submit(v, &o, &f), "[%s] own index (a): %s", label, f.rule);
    uint16_t got[4];
    memcpy(got, own_mem(&o), sizeof(got));
    CHECK(t.w[woff] == 0x600000u && t.w[wfmt] == 0x11u && t.w[wb] == 2u << 24, "[%s] own index (a): words %08x %08x "
          "%08x", label, t.w[woff], t.w[wfmt], t.w[wb]);
    CHECK(got[0] == 0 && got[1] == 1 && got[2] == 2 && got[3] == 0xeeee, "[%s] own index (a): area %04x %04x %04x %04x",
          label, got[0], got[1], got[2], got[3]);
    CHECK(v->live.r3d[0x181c / 4] == 0x200040u && v->live.r3d[0x1820 / 4] == 0x11u && v->live.idxown &&
          v->live.idxfmt && v->live.idxsel == 1 && v->stats.owned_indices == 1, "[%s] own index (a): shadow", label);
    /* (b) two batches of one burst are copied one after the other and
     * rebased; the next burst fills the area from its start again */
    t.n = 0;
    m(&t, 7, 0x1808, 1, 5u);
    t.w[t.n++] = 0x40000000u | 2u << 18 | 7u << 13 | 0x1824;
    wb = t.n;
    t.w[t.n++] = 1u << 24 | 1u;          /* indices 1, 2 */
    t.w[t.n++] = 0u << 24 | 0u;          /* index 0 */
    t.w[t.n++] = 0x40000000u | 1u << 18 | 7u << 13 | 0x1824;
    t.w[t.n++] = 0u << 24 | 2u;          /* index 2, a burst of its own */
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    unsigned syncs = o.syncs;
    CHECK(!own_submit(v, &o, &f), "[%s] own index (b): %s", label, f.rule);
    memcpy(got, own_mem(&o), sizeof(got));
    CHECK(t.w[wb] == (1u << 24 | 0u) && t.w[wb + 1] == (0u << 24 | 2u) && t.w[wb + 3] == 0u && o.syncs == syncs + 3,
          "[%s] own index (b): batch words %08x %08x %08x, %u syncs", label, t.w[wb], t.w[wb + 1], t.w[wb + 3],
          o.syncs - syncs);
    CHECK(got[0] == 2 && got[1] == 2 && got[2] == 0, "[%s] own index (b): area %u %u %u", label, got[0], got[1], got[2]);
    /* (c) an area in VRAM: the format takes DMA_VTXBUF0, the client keeps
     * reading its GART buffer through DMA_VTXBUF1 */
    struct own ov = {&t, NV61_VFY_VRAM, 4096, 0xc00000, 0, 0, 0};
    t.n = 0;
    m(&t, 7, 0x181c, 2, 0x200040u, 0x11u);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1824, 1, 2u << 24);
    m(&t, 7, 0x1808, 1, 0u);
    end(&t);
    CHECK(!own_submit(v, &ov, &f), "[%s] own index (c): %s", label, f.rule);
    memcpy(got, own_mem(&ov), sizeof(got));
    CHECK(t.w[1] == 0xc00000u && t.w[2] == 0x10u && v->live.idxsel == 0 && got[0] == 0 && got[2] == 2,
          "[%s] own index (c): words %08x %08x sel %u", label, t.w[1], t.w[2], v->live.idxsel);
    /* (d) refusals */
    t.n = 0;                             /* DMA_VTXBUF0 rebound to a notifier after the format named it */
    m(&t, 7, 0x019c, 1, H_NTFY);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1824, 1, 2u << 24);
    end(&t);
    OWN_REFUSED(v, &ov, "out of the GPU's reach");
    /* the refused submission's sync executed its BEGIN (the shadow is what
     * the GPU ran): the next streams close the primitive first */
    CHECK(v->live.prim == 5, "[%s] own index (d): primitive %u", label, v->live.prim);
    t.n = 0;                             /* no slot names the area's object: the format stays the client's */
    m(&t, 7, 0x1808, 1, 0u);
    m(&t, 7, 0x019c, 2, H_NTFY, H_NTFY);
    m(&t, 7, 0x1820, 1, 0x11u);
    m(&t, 7, 0x01a0, 1, H_GART);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1824, 1, 2u << 24);
    end(&t);
    OWN_REFUSED(v, &ov, "out of the GPU's reach");
    CHECK(t.w[6] == 0x11u, "[%s] own index (d): format rewritten without a slot (%08x)", label, t.w[6]);
    struct own small = {&t, NV61_VFY_GART, 4, 0x600000, 0, 0, 0};
    t.n = 0;                             /* 3 indices of 2 bytes in a 4-byte area */
    m(&t, 7, 0x1808, 1, 0u);
    m(&t, 7, 0x019c, 1, H_VRAM);
    m(&t, 7, 0x181c, 2, 0x200040u, 0x11u);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1824, 1, 2u << 24);
    end(&t);
    OWN_REFUSED(v, &small, "larger than the kernel's index area");
    o.fail_area = 1;
    t.n = 0;
    m(&t, 7, 0x1808, 1, 0u);
    m(&t, 7, 0x181c, 1, 0x200040u);
    end(&t);
    OWN_REFUSED(v, &o, "no kernel index area");
    o.fail_area = 0;
    struct own high = {&t, NV61_VFY_GART, 0x2000, 0xfffff000u, 0, 0, 0};
    OWN_REFUSED(v, &high, "no kernel index area");
    free(v);
    /* a fresh channel: an index batch before any IDXBUF_OFFSET of this
     * channel names the kernel's area (the GPU holds no address of it) */
    v = channel(chipset);
    t.n = 0;
    setup(&t, curie);
    frame(&t, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3);
    m(&t, 7, 0x1820, 1, 0x11u);
    m(&t, 7, 0x1808, 1, 5u);
    m(&t, 7, 0x1824, 1, 2u << 24);
    end(&t);
    OWN_REFUSED(v, &o, "without an IDXBUF_OFFSET");
    CHECK(!v->live.idxown, "[%s] own index: refused state committed", label);
    printf("PASS [%s] verifier index copies: IDXBUF_OFFSET/FORMAT rewritten to the kernel's area, batches copied "
           "and rebased per burst, reach and size refusals\n", label);
    free(v);
}

/* Round 10 (design 22.2): a reader that moved an object to read it (VRAM
 * above BAR1, nouveau's CPU access rule; vpush.c cpu_reachable) answers
 * -11 (EAGAIN): the submission returns -11 at once, is not counted as
 * refused, keeps nothing of its work (the channel's state is the one before
 * it), and the restart with a readable object is admitted. */
static int restart_reads;
static int restart_rd(void *ctx, uint32_t domain, uint64_t a, void *out, uint32_t n) {
    (void)ctx;
    if (restart_reads++ == 0)
        return -11;
    return rd(NULL, domain, a, out, n);
}
static void restart_read(uint32_t chipset) {
    int curie = chipset >= 0x40;
    struct nv61_vfy *v = channel(chipset);
    struct stream s = {0};
    struct nv61_vfy_fault f;
    setup(&s, curie);
    frame(&s, curie, 0x100000, 0x104000, 0x108000, 0x200000, 3);
    end(&s);
    fragment_program();
    struct nv61_vfy_reader r = reader;
    r.read = restart_rd;
    struct nv61_vfy_range range = {s.w, s.n};
    uint64_t refused = v->stats.refused;
    struct nv61_vfy_state live = v->live;
    restart_reads = 0;
    int e = nv61_vfy_submit(v, bufs, 5, &range, 1, &r, &f);
    CHECK(e == -11 && v->stats.restarts == 1 && v->stats.refused == refused && restart_reads == 1 &&
              !memcmp(&live, &v->live, sizeof(live)),
          "%s: restart read: %d (restarts %llu refused %llu reads %d)", chip_label(chipset), e,
          (unsigned long long)v->stats.restarts, (unsigned long long)v->stats.refused, restart_reads);
    e = nv61_vfy_submit(v, bufs, 5, &range, 1, &r, &f);
    CHECK(e == 0 && v->stats.restarts == 1 && v->stats.refused == refused, "%s: the restart: %d (%s)",
          chip_label(chipset), e, f.rule ? f.rule : "");
    printf("%s verifier: a reader's -EAGAIN (object moved below BAR1) returns at once, not refused, state kept; "
           "the restart is admitted PASS\n", chip_label(chipset));
    free(v);
}

int main(void) {
    restart_read(0x34);
    restart_read(0x49);
    run(0x34);
    run(0x40);
    run(0x4b);   /* round 5: G73, CURIE 0x4097 */
    run(0x46);   /* round 5: G72, CURIE 0x4497 */
    run(0x47);   /* round 6: G70, CURIE 0x4097 */
    run(0x49);   /* round 6: G71, CURIE 0x4097 */
    run(0x4a);   /* round 6: NV44A (AGP), CURIE 0x4497 */
    index_copies(0x34);
    index_copies(0x40);
    index_copies(0x46);
    index_copies(0x4a);
    printf("nv30 verifier: %d checks PASS\n", checks);
    return 0;
}
