/* SPDX-License-Identifier: MIT
 * Command-FIFO verifier of the tdfx Mesa port (docs/validation/fx-mesatdfx.md).
 *
 * The Linux tdfx DRM module (third_party/linux-dri1-drm/tdfx) has no command
 * verifier: under DRI1 the client mapped the registers and wrote the command
 * FIFO itself (Glide3x h5 minihwc/linhwc.c). This file is therefore CiukiOS
 * platform code, the MMIO/DMA boundary, not a Linux algorithm. It decodes
 * every packet Glide3x h5 emits (h3gdefs.h SSTCP_*), keeps the client's
 * register state, and admits a stream only when every drawing command,
 * blit and linear write stays inside the client's private extents. Invalid
 * streams submit nothing and leave the state as it was (transactional).
 * Register offsets: glide3x/h5/incsrc/h3regs.h SstRegs and SstGRegs.
 * Bit fields: glide3x/h5/incsrc/h3defs.h; 2D command encoding:
 * xf86-video-tdfx 1.5.0 src/tdfxdefs.h and Glide gglide.c grDRIBufferSwap. */
#include "mesa_drm.h"
#include "mesa_texture.h"

enum { R_DATA, R_DRAW, R_DROP, R_REFUSE };
/* SstRegs word indices */
#define I_TRIANGLE 0x20u
#define I_FTRIANGLE 0x40u
#define I_FBZMODE 0x44u
#define I_CLIPLR 0x46u
#define I_CLIPBT 0x47u
#define I_FASTFILL 0x49u
#define I_RENDERMODE 0x78u
#define I_COLADDR 0x7bu
#define I_COLSTRIDE 0x7cu
#define I_AUXADDR 0x7du
#define I_AUXSTRIDE 0x7eu
#define I_CLIPLR1 0x80u
#define I_CLIPBT1 0x81u
#define I_SLICTRL 0x83u
#define I_AACTRL 0x84u
#define I_SDRAWTRI 0xa8u
#define I_SBEGINTRI 0xa9u
#define I_TEXMODE 0xc0u
#define I_TLOD 0xc1u
#define I_TEXBASE 0xc3u
/* SstGRegs word indices */
#define G_SRCBASE 0x0du
#define G_SRCFORMAT 0x15u
#define G_SRCXY 0x17u
#define G_DSTSIZE 0x1au
#define G_DSTXY 0x1bu
#define G_COMMAND 0x1cu
#define G_CLIP0MIN 0x02u
#define G_CLIP0MAX 0x03u
#define G_DSTBASE 0x04u
#define G_DSTFORMAT 0x05u
#define TILED (1u << 15)                 /* SST_BUFFER_MEMORY_TILED */
#define BLIT_COMMAND ((0xccu << 24) | (1u << 8) | 1u) /* ROP SRCCOPY, GO, screen-to-screen */
#define SSTG_NOP_GO (1u << 8)            /* h3gdefs.h SSTG_NOP + SSTG_GO */

static unsigned register_class(uint32_t i)
{
    if (i <= 0x01u) return R_REFUSE;                   /* status, intrCtrl */
    if (i <= 0x1fu) return R_DATA;                     /* vA..dwdy */
    if (i == I_TRIANGLE || i == I_FTRIANGLE || i == I_FASTFILL || i == I_SDRAWTRI || i == I_SBEGINTRI)
        return R_DRAW;
    if (i == 0x21u) return R_REFUSE;                   /* reservedA */
    if (i <= 0x3fu) return R_DATA;                     /* FvA..Fdwdy */
    if (i <= 0x48u) return R_DATA;                     /* fbzColorPath..clipBottomTop, nopCMD */
    if (i == 0x4au) return R_DROP;                     /* swapbufferCMD: scanout is the kernel's */
    if (i <= 0x4eu) return R_DATA;                     /* fogColor, zaColor, chromaKey, chromaRange */
    if (i == 0x4fu) return R_REFUSE;                   /* userIntrCMD */
    if (i <= 0x52u) return R_DATA;                     /* stipple, c0, c1 */
    if (i <= 0x57u) return R_REFUSE;                   /* statistics (read only) */
    if (i <= 0x7eu) return R_DATA;                     /* fogTable, renderMode..auxBufferStride */
    /* fbiStencilFail, a read-only statistics counter: Glide's Napalm state
     * restore (gglide.c grGlideSetState) writes it in its renderMode group;
     * the write is dropped, the rest of the group admitted. */
    if (i == 0x7fu) return R_DROP;
    if (i <= 0x85u) return R_DATA;                     /* clip1, combineMode, sliCtrl, aaCtrl, chipMask */
    if (i == 0x86u) return R_DROP;                     /* leftDesktopBuf */
    if (i <= 0x92u) return R_REFUSE;                   /* reservedD/E/F */
    if (i <= 0x95u) return R_DROP;                     /* swapBufferPend, left/rightOverlayBuf */
    if (i <= 0x97u) return R_REFUSE;                   /* fbiSwapHistory, fbiTrianglesOut */
    if (i <= 0xa7u) return R_DATA;                     /* sSetupMode..sTow1 */
    if (i <= 0xbfu) return R_REFUSE;                   /* reservedG/H/I */
    if (i <= 0xc6u) return R_DATA;                     /* textureMode..texBaseAddr38 */
    if (i <= 0xc8u) return R_REFUSE;                   /* trexInit0/1 */
    if (i <= 0xe0u) return R_DATA;                     /* nccTable0/1 */
    return R_REFUSE;
}
static unsigned wax_class(uint32_t i)
{
    switch (i) {
    case G_SRCBASE: case G_SRCFORMAT: case G_SRCXY: case G_DSTSIZE: case G_DSTXY: return R_DATA;
    case G_COMMAND: return R_DRAW;
    default: return R_REFUSE;
    }
}

struct shadow {
    uint32_t chip[3][256];   /* FBI, TMU0, TMU1 */
    uint32_t wax[64];
};
struct tdfx_mesa {
    struct tdfx_mesa_host host;
    struct tdfx_mesa_config config;
    struct shadow cur, next;
    struct tdfx_mesa_stats stats, pending;
    uint32_t out_words;
    uint32_t out[CM_TDFX_MAX_WORDS + 1024u];
};

static void copy_words(uint32_t *d, const uint32_t *s, uint32_t n) { while (n--) *d++ = *s++; }
bool tdfx_mesa_napalm(uint32_t device) { return device == 0x0007u || device == 0x0009u || device == 0x000bu; }
static unsigned tmus(const struct tdfx_mesa *m) { return m->config.device == 0x0003u ? 1u : 2u; } /* Banshee: one TMU */

/* Texture footprint, h3defs.h tLOD/textureMode fields and Glide ditex.c
 * _grTexCalcBaseAddress/_grMipMapOffset: texBaseAddr addresses level 0 of
 * the chip's largest mip chain (256, or 2048 with SST_TBIG on Napalm) even
 * when the larger levels do not exist; level L starts after the exact texel
 * count of all larger levels (of the same parity with SST_LOD_TSPLIT).
 * Glide aligns the base down to 16 bytes (SST_TEXTURE_ALIGN_MASK), so the
 * first fetch can lie up to 15 bytes below the level's exact offset. */
#define TEXTURE_SLACK 32u   /* fetch granularity; the extent's guard page follows */
static int texture_range(const struct tdfx_mesa *m, const uint32_t *t, uint64_t *first, uint64_t *end)
{
    uint32_t mode = t[I_TEXMODE], lod = t[I_TLOD], base = t[I_TEXBASE];
    bool napalm = tdfx_mesa_napalm(m->config.device);
    unsigned format = (mode >> 8) & 15u;
    /* grTexSource's hardware format translation (gtex.c:2933-2968).
     * DXT2/3 and DXT4/5 share storage and the same register code. */
    if (mode & (1u << 31)) {
        static const unsigned compressed[] = {17, 22, 24, 26};
        if (!napalm || format >= 4) return -1;
        format = compressed[format];
    } else if (format == 15u && napalm) format = 18u;
    else if (!(format <= 6u || (format >= 8u && format <= 14u))) return -1;
    bool big = (lod & (1u << 30)) && tdfx_mesa_napalm(m->config.device);
    unsigned top = big ? 11u : 8u;
    unsigned low = (lod & 63u) >> 2, high = (((lod >> 6) & 63u) + 3u) >> 2;
    if (low > top || high > top || low > high) return -1;
    int aspect = (int)((lod >> 21) & 3u);
    if (!(lod & (1u << 20))) aspect = -aspect;
    bool split = (lod >> 19) & 1u, odd = (lod >> 18) & 1u;
    unsigned parity = split ? (odd ? 2u : 1u) : 3u;
    uint64_t lo = UINT64_MAX, hi = 0;
    for (unsigned level = low; level <= high; level++) {
        unsigned logical = top - level;
        if (split && (logical & 1u) != (odd ? 1u : 0u)) continue;
        unsigned bank = (lod & (1u << 24)) ? (level < 3 ? level : 3u) : 0;
        base = t[I_TEXBASE + bank];
        uint64_t address = (base & 0x01fffff0u) | ((uint64_t)(base & 2u) << 24);
        if (base & 1u) {
            uint64_t at, limit;
            if (tdfx_texture_tiled_level((uint32_t)address, base >> 25, format, logical, aspect, parity,
                                          &at, &limit)) return -1;
            if (at < lo) lo = at;
            if (limit > hi) hi = limit;
            continue;
        }
        int32_t offset; uint32_t bytes;
        if (tdfx_texture_level(format, logical, aspect, parity, &offset, &bytes)) return -1;
        int64_t at = (int64_t)address + offset;
        if (at < 0 || (uint64_t)at + bytes > 0x04000000u) return -1;
        if ((uint64_t)at < lo) lo = (uint64_t)at;
        if ((uint64_t)at + bytes > hi) hi = (uint64_t)at + bytes;
    }
    if (lo == UINT64_MAX) return -1;
    *first = lo;
    *end = hi;
    return 0;
}
static bool clip_ok(uint32_t lr, uint32_t bt, const struct tdfx_mesa_config *c)
{
    uint32_t left = (lr >> 16) & 0xfffu, right = lr & 0xfffu, low = (bt >> 16) & 0xfffu, high = bt & 0xfffu;
    return !(lr & 0xf000f000u) && !(bt & 0xf000f000u) && left <= right && right <= c->width &&
        low <= high && high <= c->height;
}
static int check_render(const struct tdfx_mesa *m, const struct shadow *s)
{
    const struct tdfx_mesa_config *c = &m->config;
    const uint32_t *f = s->chip[0];
    uint32_t col = f[I_COLADDR], colstride = f[I_COLSTRIDE];
    bool front = col == c->front && colstride == c->color_pitch;
    bool back = col == c->back && colstride == (TILED | c->tile_stride);
    if (!front && !back) return -1;
    if (f[I_AUXADDR] != c->depth || f[I_AUXSTRIDE] != (TILED | c->tile_stride)) return -1;
    /* SST_ENRECTCLIP: without it the rasterizer ignores clipLeftRight/
     * clipLowYHighY and writes wherever the vertices fall. Glide keeps it
     * set in every fbzMode it emits (gsst.c, gsfc.c, gglide.c clears). */
    if (!(f[I_FBZMODE] & 1u)) return -1;
    if (!clip_ok(f[I_CLIPLR], f[I_CLIPBT], c) || !clip_ok(f[I_CLIPLR1], f[I_CLIPBT1], c)) return -1;
    uint32_t render = f[I_RENDERMODE];
    if ((render & 3u) != (c->color_bits == 32 ? 2u : 0u)) return -1;
    /* SST_RM_YORIGIN_SELECT: the renderMode Y origin replaces miscInit0's,
     * which the transport sets to height - 1 (linhwc.c hwcInitVideo). */
    if ((render & 4u) && ((render >> 3) & 0xfffu) != c->height - 1u) return -1;
    /* One virtual DRI screen. Physical SLI controls and row translation
     * belong to mesa_sli.h, after complete logical-stream verification. */
    if (f[I_SLICTRL] || f[I_AACTRL]) return -1;
    for (unsigned t = 0; t < tmus(m); t++) {
        uint64_t first, end;
        if (texture_range(m, s->chip[1 + t], &first, &end) || first < c->texture ||
            end > (uint64_t)c->texture + c->texture_bytes + TEXTURE_SLACK) return -1;
    }
    return 0;
}
static int check_blit(const struct tdfx_mesa *m, const struct shadow *s)
{
    const struct tdfx_mesa_config *c = &m->config;
    const uint32_t *g = s->wax;
    uint32_t bpp = c->color_bits == 32 ? 5u : 3u;      /* 2D format codes, tdfxdefs.h */
    if (g[G_COMMAND] != BLIT_COMMAND) return -1;
    bool tiled = g[G_SRCBASE] == (c->back | (1u << 31)) && g[G_SRCFORMAT] == (c->tile_stride | (bpp << 16));
    bool linear = g[G_SRCBASE] == c->front && g[G_SRCFORMAT] == (c->color_pitch | (bpp << 16));
    if (!tiled && !linear) return -1;
    uint32_t w = g[G_DSTSIZE] & 0x1fffu, h = (g[G_DSTSIZE] >> 16) & 0x1fffu;
    uint32_t sx = g[G_SRCXY] & 0x1fffu, sy = (g[G_SRCXY] >> 16) & 0x1fffu;
    uint32_t dx = g[G_DSTXY] & 0x1fffu, dy = (g[G_DSTXY] >> 16) & 0x1fffu;
    if ((g[G_DSTSIZE] | g[G_SRCXY] | g[G_DSTXY]) & 0xe000e000u) return -1;
    if (sx + w > c->width || sy + h > c->height || dx + w > c->width || dy + h > c->height) return -1;
    return 0;
}
static int check_linear(const struct tdfx_mesa *m, uint32_t space, uint32_t address, uint32_t words)
{
    const struct tdfx_mesa_config *c = &m->config;
    uint64_t end = (uint64_t)address + (uint64_t)words * 4u;
    if (space != 0 || (address & 3u) || (address >> 27)) return -1; /* LFB space only */
    if (address >= c->texture && end <= (uint64_t)c->texture + c->texture_bytes) return 0;
    if (address >= c->front && end <= (uint64_t)c->front + (uint64_t)c->color_pitch * c->height) return 0;
    return -1;
}

/* One register write into the next state. Returns the class, R_REFUSE on a
 * refused register or a failed command check. */
static unsigned write_register(struct tdfx_mesa *m, bool wax, uint32_t chip, uint32_t index, uint32_t value)
{
    if (wax) {
        if (index >= 64u) return R_REFUSE;
        unsigned k = wax_class(index);
        if (k == R_REFUSE) return k;
        m->next.wax[index] = value;
        /* The 2D NOP (SSTG_NOP + SSTG_GO) Glide brackets every texture
         * download with (gsst.c tmuMemInfo pre/postPacket) and the DDX's
         * TDFXSendNOPFifo2D: it waits for the 2D engine and draws nothing. */
        if (k == R_DRAW && value == SSTG_NOP_GO) return R_DATA;
        if (k == R_DRAW) {
            if (check_blit(m, &m->next)) return R_REFUSE;
            m->pending.blits++;
        }
        return k;
    }
    if (index >= 256u) return R_REFUSE;
    unsigned k = register_class(index);
    if (k == R_REFUSE || k == R_DROP) return k;
    if (chip & ~7u) return R_REFUSE;
    /* fx-tdfxold: no refusal of the TMU1 chip field on Banshee. Glide h5
     * itself names TMU1 on one-TMU boards: the state packets initGC builds
     * for all GLIDE_NUM_TMU units (gsst.c:1246-1250, textureMode/tLOD; seen
     * in the host Banshee session), _grTexCheckTriLinear (gtex.c:969) and
     * the eChipTMU0 | eChipTMU1 NOPs (gtex.c:1050, distate.c:1591). Linux
     * DRI1 sent them to the chip; only TMU0 is checked for drawing (tmus()),
     * the TMU1 shadow is never used there. */
    /* eChipBroadcast reaches every unit (fxcmd.h), eChipFBI/TMU0/TMU1 one. */
    if (!chip || (chip & 1u)) m->next.chip[0][index] = value;
    if (!chip || (chip & 2u)) m->next.chip[1][index] = value;
    if (!chip || (chip & 4u)) m->next.chip[2][index] = value;
    if (k == R_DRAW) {
        if (check_render(m, &m->next)) return R_REFUSE;
        if (index == I_FASTFILL) m->pending.fills++;
        else m->pending.draws++;
    }
    return k;
}
static int emit(struct tdfx_mesa *m, const uint32_t *w, uint32_t n)
{
    if (n > (uint32_t)(sizeof(m->out) / 4u) - m->out_words) return -1;
    copy_words(m->out + m->out_words, w, n);
    m->out_words += n;
    return 0;
}
/* Packet 1: count words to one register or a run (SSTCP_INC). A dropped
 * register splits the packet; the admitted runs keep their order. */
static int packet1(struct tdfx_mesa *m, const uint32_t *p, uint32_t n)
{
    uint32_t h = p[0], index = (h >> 3) & 0xffu, chip = (h >> 11) & 7u, count = h >> 16;
    bool wax = (h >> 14) & 1u, inc = (h >> 15) & 1u;
    if (n != count + 1u) return -1;
    uint32_t run = 0, start = 0;
    for (uint32_t i = 0; i <= count; i++) {
        unsigned k = R_DROP;
        if (i < count) {
            k = write_register(m, wax, chip, index + (inc ? i : 0u), p[1 + i]);
            if (k == R_REFUSE) return -1;
        }
        if (k == R_DROP) {
            if (run) {
                uint32_t r = index + (inc ? start : 0u);
                uint32_t header = (h & ~((0xffu << 3) | 0xffff0000u)) | ((r & 0xffu) << 3) | (run << 16);
                if (emit(m, &header, 1) || emit(m, p + 1 + start, run)) return -1;
            }
            if (i < count) m->pending.dropped++;
            run = 0;
            start = i + 1u;
        } else run++;
    }
    return 0;
}
/* Packet 4: up to 14 registers selected by a mask from a base register. */
static int packet4(struct tdfx_mesa *m, const uint32_t *p, uint32_t n)
{
    uint32_t h = p[0], index = (h >> 3) & 0xffu, chip = (h >> 11) & 7u, mask = (h >> 15) & 0x3fffu, kept = mask;
    bool wax = (h >> 14) & 1u;
    if (h >> 29) return -1;
    uint32_t at = 1, values[14], count = 0;
    for (uint32_t b = 0; b < 14u; b++) {
        if (!(mask & (1u << b))) continue;
        if (at >= n) return -1;
        unsigned k = write_register(m, wax, chip, index + b, p[at]);
        if (k == R_REFUSE) return -1;
        if (k == R_DROP) { kept &= ~(1u << b); m->pending.dropped++; }
        else values[count++] = p[at];
        at++;
    }
    if (at != n) return -1;
    if (!kept) return 0;
    uint32_t header = (h & ~(0x3fffu << 15)) | (kept << 15);
    return emit(m, &header, 1) || emit(m, values, count) ? -1 : 0;
}
static int verify(struct tdfx_mesa *m, const uint32_t *w, uint32_t count)
{
    m->next = m->cur;
    m->pending = (struct tdfx_mesa_stats){0};
    m->out_words = 0;
    for (uint32_t at = 0; at < count;) {
        uint32_t n = cm_tdfx_packet_words(w + at, count - at), h = w[at];
        if (!n) return -1;
        switch (CM_TDFX_PKT(h)) {
        case 0:
            /* NOP, or the local jump Glide writes when its ring wraps; the
             * jump ends a segment and targets the ring's first word. */
            if (CM_TDFX_PKT0_FUNC(h) == CM_TDFX_PKT0_NOP && !(h >> 6)) break;
            if (CM_TDFX_PKT0_FUNC(h) == CM_TDFX_PKT0_JMP_LOCAL && at + 1u == count &&
                CM_TDFX_PKT0_ADDR(h) == m->config.fifo >> 2) break;
            return -1;
        case 1:
            if (packet1(m, w + at, n)) return -1;
            break;
        case 3: {
            uint32_t command = (h >> 3) & 7u;
            if (command > 2u || ((h >> 10) & 0xf00u) || (h >> 29)) return -1;
            if (check_render(m, &m->next) || emit(m, w + at, n)) return -1;
            m->pending.draws++;
            break;
        }
        case 4:
            if (packet4(m, w + at, n)) return -1;
            break;
        case 5: {
            uint32_t words = (h >> 3) & 0x7ffffu;
            if (check_linear(m, h >> 30, w[at + 1] & 0x07ffffffu, words) || (w[at + 1] >> 27) ||
                emit(m, w + at, n)) return -1;
            m->pending.texture_words += words;
            break;
        }
        default:
            return -1;  /* packet 2 (unused by Glide), 6 (AGP), 7 */
        }
        at += n;
    }
    return 0;
}

/* Kernel-owned state at the start of every submission: the 2D destination
 * is the client's front buffer (X's dstBaseAddr under DRI1, which
 * grDRIBufferSwap relies on) and the client's whole 3D state is re-emitted,
 * so another client or the 2D owner cannot leave state behind. */
static uint32_t prologue_run(uint32_t *o, uint32_t at, bool wax, uint32_t chip, uint32_t first, const uint32_t *v,
                             uint32_t n)
{
    o[at++] = 1u | ((first & 0xffu) << 3) | (chip << 11) | (wax ? 1u << 14 : 0u) | (1u << 15) | (n << 16);
    copy_words(o + at, v + first, n);
    return at + n;
}
static uint32_t prologue(const struct tdfx_mesa *m, uint32_t *o)
{
    const struct tdfx_mesa_config *c = &m->config;
    uint32_t at = 0, wax[64];
    copy_words(wax, m->cur.wax, 64);
    wax[G_CLIP0MIN] = 0;
    wax[G_CLIP0MAX] = c->width | (c->height << 16);
    wax[G_DSTBASE] = c->front;
    wax[G_DSTFORMAT] = c->color_pitch | ((c->color_bits == 32 ? 5u : 3u) << 16);
    at = prologue_run(o, at, true, 0, G_CLIP0MIN, wax, 4);
    at = prologue_run(o, at, true, 0, G_SRCBASE, wax, 1);
    at = prologue_run(o, at, true, 0, G_SRCFORMAT, wax, 1);
    at = prologue_run(o, at, true, 0, G_SRCXY, wax, 1);
    at = prologue_run(o, at, true, 0, G_DSTSIZE, wax, 2);
    at = prologue_run(o, at, false, 1, 0x41u, m->cur.chip[0], 7);    /* fbzColorPath..clipBottomTop */
    at = prologue_run(o, at, false, 1, 0x4bu, m->cur.chip[0], 4);    /* fogColor..chromaRange */
    at = prologue_run(o, at, false, 1, 0x50u, m->cur.chip[0], 3);    /* stipple, c0, c1 */
    at = prologue_run(o, at, false, 1, 0x58u, m->cur.chip[0], 39);   /* fogTable..auxBufferStride */
    at = prologue_run(o, at, false, 1, 0x80u, m->cur.chip[0], 6);    /* clip1, combineMode, sli, aa, chipMask */
    at = prologue_run(o, at, false, 1, 0x98u, m->cur.chip[0], 1);    /* sSetupMode */
    for (uint32_t t = 0; t < tmus(m); t++) {
        at = prologue_run(o, at, false, 2u << t, 0x4du, m->cur.chip[1 + t], 2);  /* chromaKey, chromaRange */
        at = prologue_run(o, at, false, 2u << t, I_TEXMODE, m->cur.chip[1 + t], 7);
        at = prologue_run(o, at, false, 2u << t, 0xc9u, m->cur.chip[1 + t], 24); /* nccTable0/1 */
    }
    return at;
}
#define PROLOGUE_WORDS 256u

struct tdfx_mesa *tdfx_mesa_create(const struct tdfx_mesa_host *h, const struct tdfx_mesa_config *c)
{
    if (!h || !h->alloc || !h->free || !h->submit || !c || !c->width || !c->height || c->width > 2048u ||
        c->height > 2048u || (c->color_bits != 16 && c->color_bits != 32) || !c->tile_stride ||
        c->texture_bytes < 65536u || (c->color_bits == 32 && !tdfx_mesa_napalm(c->device))) return NULL;
    struct tdfx_mesa *m = h->alloc(h->ctx, sizeof(*m));
    if (!m) return NULL;
    unsigned char *b = (unsigned char *)m;
    for (size_t i = 0; i < sizeof(*m); i++) b[i] = 0;
    m->host = *h;
    m->config = *c;
    /* A valid client state before the first submission: its back buffer,
     * aux buffer, whole-drawable clips, its colour format, and textures
     * at the start of its texture extent (256x256 8-bit level 0). */
    for (unsigned u = 0; u < 3; u++) {
        uint32_t *r = m->cur.chip[u];
        r[I_COLADDR] = c->back;
        r[I_COLSTRIDE] = TILED | c->tile_stride;
        r[I_AUXADDR] = c->depth;
        r[I_AUXSTRIDE] = TILED | c->tile_stride;
        r[I_CLIPLR] = r[I_CLIPLR1] = c->width;
        r[I_CLIPBT] = r[I_CLIPBT1] = c->height;
        r[I_RENDERMODE] = c->color_bits == 32 ? 2u : 0u;
        r[I_FBZMODE] = 1u;                       /* SST_ENRECTCLIP */
        r[I_TEXBASE] = (c->texture & 0x01fffff0u) | ((c->texture >> 24) & 2u);
    }
    return m;
}
void tdfx_mesa_destroy(struct tdfx_mesa *m) { if (m) m->host.free(m->host.ctx, m); }
void tdfx_mesa_stats(const struct tdfx_mesa *m, struct tdfx_mesa_stats *out) { *out = m->stats; }
int tdfx_mesa_check(struct tdfx_mesa *m, const uint32_t *w, uint32_t count)
{
    return count && count <= CM_TDFX_MAX_WORDS && !verify(m, w, count) ? 0 : -22;
}
int tdfx_mesa_control(struct tdfx_mesa *m, unsigned cmd, void *data, uint32_t bytes)
{
    if (!m || cmd != CM_TDFX_SUBMIT || !data || bytes < 12u) return -22;
    const struct cm_tdfx_submit *s = data;
    if (s->flags || !s->words || s->words > CM_TDFX_MAX_WORDS || bytes != 8u + s->words * 4u) return -22;
    /* The copy is the kernel's: one pass decides, the transport replays the
     * verified words after the kernel prologue. */
    uint32_t staged[PROLOGUE_WORDS];
    if (verify(m, s->data, s->words)) { m->stats.refused++; return -22; }
    uint32_t head = prologue(m, staged);
    if (head > PROLOGUE_WORDS || m->out_words > (uint32_t)(sizeof(m->out) / 4u) - head) return -22;
    for (uint32_t i = m->out_words; i-- > 0;) m->out[i + head] = m->out[i];
    copy_words(m->out, staged, head);
    int e = m->host.submit(m->host.ctx, m->out, m->out_words + head);
    if (e) return e;
    m->cur = m->next;
    m->stats.submissions++;
    m->stats.words += s->words;
    m->stats.draws += m->pending.draws;
    m->stats.fills += m->pending.fills;
    m->stats.blits += m->pending.blits;
    m->stats.texture_words += m->pending.texture_words;
    m->stats.dropped += m->pending.dropped;
    return 0;
}
