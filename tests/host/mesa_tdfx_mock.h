/* SPDX-License-Identifier: MIT
 * Host model of a Banshee/Voodoo3/VSA-100 for the tdfx Mesa port tests: the
 * MMIO registers the transport touches, a VRAM array, and command FIFO 0
 * executing the ring with a packet decoder written here from
 * glide3x/h5/incsrc/h3gdefs.h (SSTCP_*), independent of mesa_wire.h. The
 * 2D screen-to-screen blit is executed (tiled source: 128 x 32 byte tiles,
 * h3defs.h SST_BUFFER_MEMORY_TILED); 3D commands are counted. No raster,
 * timing or precision claim. */
#ifndef MESA_TDFX_MOCK_H
#define MESA_TDFX_MOCK_H
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/tdfx/mesa_drm.h"
#include "src/kernel/drivers/video/tdfx/mesa_owner.h"
#include "src/kernel/drivers/video/tdfx/mesa_transport.h"
#define VRAM_BYTES (32u * 1024u * 1024u)
struct chip {
    uint32_t mmio[0x201000 / 4];
    unsigned char *vram;
    uint32_t fifo_base, consumed, top; /* words */
    int enabled, stall, busy_fifo;
    uint32_t fbi[256], tmu[2][256], wax[64];
    uint64_t triangles, vertices, draw_commands, fills, nops, blits, texture_words, packets, chunks;
    uint64_t dropped_seen;  /* swapbufferCMD/overlay writes that reached the chip */
    uint64_t register_writes[3][256], wax_writes[64];
    uint64_t tmu1_addressed; /* fx-tdfxold: register writes naming TMU1 (chip mask bit 2) */
    uint64_t tmu1_index[256]; /* ... per register index, with the masks seen */
    uint32_t tmu1_masks;
    uint32_t second_color, second_depth, second_color_stride, second_depth_stride;
    bool select_color, select_depth;
    uint64_t now;
    /* fx-d3d89 round 2: blits with a tiled source (Glide3x h5 grDRIBufferSwap:
     * the back buffer into the linear front buffer; the kernel's BACK-plane
     * window present), and the last one's source base and destination. */
    uint64_t swaps;
    uint32_t swap_source, swap_destination;
    uint64_t filled_pixels;
};
static struct chip *chip_model;
static void chip_write_vram(uint32_t at, uint32_t v)
{
    assert(at + 4u <= VRAM_BYTES);
    memcpy(chip_model->vram + at, &v, 4);
}
static uint32_t chip_tile(uint32_t base, uint32_t stride, uint32_t xb, uint32_t y)
{
    return base + ((y / 32u) * stride + xb / 128u) * 4096u + (y % 32u) * 128u + xb % 128u;
}
static void chip_blit(void)
{
    struct chip *c = chip_model;
    uint32_t src = c->wax[0x0d], srcfmt = c->wax[0x15], dst = c->wax[0x04], dstfmt = c->wax[0x05];
    uint32_t bpp = ((srcfmt >> 16) & 15u) == 5u ? 4u : 2u;
    assert(((dstfmt >> 16) & 15u) == ((srcfmt >> 16) & 15u));
    uint32_t w = c->wax[0x1a] & 0x1fffu, h = (c->wax[0x1a] >> 16) & 0x1fffu;
    uint32_t sx = c->wax[0x17] & 0x1fffu, sy = (c->wax[0x17] >> 16) & 0x1fffu;
    uint32_t dx = c->wax[0x1b] & 0x1fffu, dy = (c->wax[0x1b] >> 16) & 0x1fffu;
    uint32_t cmax = c->wax[0x03];
    assert(dx + w <= (cmax & 0xfffu) && dy + h <= ((cmax >> 16) & 0xfffu)); /* inside clip0 */
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w * bpp; x++) {
        uint32_t from = (src >> 31) ? chip_tile(src & 0x3ffffffu /* h3gdefs.h SSTG_BASEADDR */, srcfmt & 0x7fu, (sx * bpp) + x, sy + y)
                                    : src + (sy + y) * (srcfmt & 0x3fffu) + sx * bpp + x;
        uint32_t to = dst + (dy + y) * (dstfmt & 0x3fffu) + dx * bpp + x;
        assert(from < VRAM_BYTES && to < VRAM_BYTES);
        c->vram[to] = c->vram[from];
    }
    c->blits++;
    if (src >> 31) { c->swaps++; c->swap_source = src & 0x3ffffffu; c->swap_destination = dst; }
}
#ifdef TDFX_MODEL_SLI_RASTER
/* Independent scanline/fastfill fixture from the documented register
 * fields. It deliberately does not call the production row translator,
 * Glide mask routines, tile helper or scalar renderer. */
static void chip_sli_fill(struct chip *c)
{
    uint32_t fbz = c->fbi[0x44], sli = c->fbi[0x83], render = c->fbi[0x78];
    assert(!sli || (sli & (1u << 26)));
    unsigned mask = sli&255u, compare = (sli >> 8)&255u, shift = (sli >> 24)&3u;
    unsigned cpp = (render&3u) == 2 ? 4 : 2;
    uint32_t colour = c->fbi[0x52];
    if (cpp == 2) colour = ((colour >> 8)&0xf800u) | ((colour >> 5)&0x7e0u) | ((colour >> 3)&31u);
    for (unsigned y = c->fbi[0x47] >> 16; y < (c->fbi[0x47]&4095u); y++) {
        if ((y&mask) != compare) continue;
        unsigned py = y >> shift;
        if (fbz&(1u << 17)) py = ((render >> 3)&4095u)-py;
        for (unsigned x = c->fbi[0x46] >> 16; x < (c->fbi[0x46]&4095u); x++)
        for (unsigned sample = 0; sample < ((c->fbi[0x84]&(1u << 28)) ? 2u : 1u); sample++) {
            if (fbz&(1u << 9)) {
                uint32_t stride = sample ? c->second_color_stride : c->fbi[0x7c];
                uint32_t base = sample ? c->second_color : c->fbi[0x7b];
                uint32_t at = stride&0x8000u ? base+((py/32)*(stride&127u)+x*cpp/128)*4096+
                    (py%32)*128+x*cpp%128 : base+py*stride+x*cpp;
                assert(at+cpp <= VRAM_BYTES); memcpy(c->vram+at, &colour, cpp); c->filled_pixels++;
            }
            if (fbz&(1u << 10)) {
                uint32_t stride = sample ? c->second_depth_stride : c->fbi[0x7e];
                uint32_t base = sample ? c->second_depth : c->fbi[0x7d], depth = c->fbi[0x4c];
                uint32_t at = base+((py/32)*(stride&127u)+x*cpp/128)*4096+(py%32)*128+x*cpp%128;
                assert(at+cpp <= VRAM_BYTES); memcpy(c->vram+at, &depth, cpp);
            }
        }
    }
}
#endif
static void chip_register(int wax, uint32_t chipmask, uint32_t index, uint32_t value)
{
    struct chip *c = chip_model;
    if (wax) {
        assert(index < 64u);
        c->wax[index] = value;
        c->wax_writes[index]++;
        if (index == 0x1c && (value & (1u << 8))) {
            if ((value & 0x7fu) == 1u) chip_blit();
            else assert((value & 0x7fu) == 0u);   /* only the NOP of TDFXSendNOPFifo2D */
        }
        return;
    }
    assert(index < 256u);
    if (!chipmask || (chipmask&1u)) {
        if (index == 0x7b) c->select_color = !!(value&(1u << 31));
        if (index == 0x7d) c->select_depth = !!(value&(1u << 31));
        if ((index == 0x7c && c->select_color) || (index == 0x7e && c->select_depth)) {
            if (index == 0x7c) c->second_color_stride = value;
            else c->second_depth_stride = value;
            c->register_writes[0][index]++;
            return;
        }
    }
    if ((!chipmask || (chipmask&1u)) && (value&(1u << 31)) && (index == 0x7b || index == 0x7d)) {
        if (index == 0x7b) c->second_color = value&0x3ffffffu;
        else c->second_depth = value&0x3ffffffu;
        c->register_writes[0][index]++;
        return;
    }
    if (index == 0x4a || index == 0x86 || (index >= 0x93 && index <= 0x95)) c->dropped_seen++;
    if (!chipmask || (chipmask & 1u)) { c->fbi[index] = value; c->register_writes[0][index]++; }
    if (!chipmask || (chipmask & 2u)) { c->tmu[0][index] = value; c->register_writes[1][index]++; }
    if (!chipmask || (chipmask & 4u)) { c->tmu[1][index] = value; c->register_writes[2][index]++; }
    if (chipmask & 4u) { c->tmu1_addressed++; c->tmu1_index[index]++; c->tmu1_masks |= 1u << chipmask; }
    if (index == 0x20 || index == 0x40 || index == 0xa8) c->draw_commands++;
    if (index == 0x49) c->fills++;
#ifdef TDFX_MODEL_SLI_RASTER
    if (index == 0x49) chip_sli_fill(c);
#endif
    if (index == 0x48) c->nops++;
}
static unsigned bits(uint32_t v) { unsigned n = 0; for (; v; v >>= 1) n += v & 1u; return n; }
/* Words of the packet at w (decoded here from h3gdefs.h), 0 if incomplete. */
static uint32_t chip_packet(const uint32_t *w, uint32_t avail)
{
    uint32_t h = w[0];
    switch (h & 7u) {
    case 0: return 1;
    case 1: return 1u + (h >> 16) <= avail ? 1u + (h >> 16) : 0;
    case 2: return 1u + bits(h >> 3) <= avail ? 1u + bits(h >> 3) : 0;
    case 3: {
        uint32_t p = (h >> 10) & 0xffu, packed = (h >> 28) & 1u, n = 2;
        if (packed) n += (p & 3u) ? 1u : 0u;
        else n += (p & 1u ? 3u : 0u) + (p & 2u ? 1u : 0u);
        n += (p & 4u ? 1u : 0u) + (p & 8u ? 1u : 0u) + (p & 16u ? 1u : 0u) + (p & 32u ? 2u : 0u) +
             (p & 64u ? 1u : 0u) + (p & 128u ? 2u : 0u);
        uint32_t total = 1u + ((h >> 6) & 15u) * n;
        return total <= avail ? total : 0;
    }
    case 4: return 1u + bits((h >> 15) & 0x3fffu) <= avail ? 1u + bits((h >> 15) & 0x3fffu) : 0;
    case 5: return avail >= 2u && 2u + ((h >> 3) & 0x7ffffu) <= avail ? 2u + ((h >> 3) & 0x7ffffu) : 0;
    default: assert(!"packet type the verifier must refuse reached the chip"); return 0;
    }
}
static void chip_execute(void)
{
    struct chip *c = chip_model;
    if (!c->enabled || c->stall) return;
    while (c->consumed < c->top) {
        const uint32_t *w = (const uint32_t *)(void *)(c->vram + c->fifo_base * 4u) + c->consumed;
        uint32_t n = chip_packet(w, c->top - c->consumed), h = w[0];
        if (!n) break;
        c->packets++;
        switch (h & 7u) {
        case 0:
            assert(((h >> 3) & 7u) == 0u);         /* the kernel strips Glide's wrap jump */
            break;
        case 1: {
            uint32_t index = (h >> 3) & 0xffu, mask = (h >> 11) & 7u, count = h >> 16;
            int wax = (h >> 14) & 1u, inc = (h >> 15) & 1u;
            for (uint32_t i = 0; i < count; i++) chip_register(wax, mask, index + (inc ? i : 0u), w[1 + i]);
            break;
        }
        case 2: {
            uint32_t at = 1;
            for (uint32_t b = 0; b < 29u; b++) if ((h >> 3) & (1u << b)) chip_register(1, 0, b + 2u, w[at++]);
            break;
        }
        case 3: {
            uint32_t v = (h >> 6) & 15u, cmd = (h >> 3) & 7u;
            c->vertices += v;
            c->triangles += cmd == 0 ? v / 3u : cmd == 1 ? (v >= 3u ? v - 2u : 0u) : v;
            break;
        }
        case 4: {
            uint32_t index = (h >> 3) & 0xffu, mask = (h >> 11) & 7u, at = 1;
            int wax = (h >> 14) & 1u;
            for (uint32_t b = 0; b < 14u; b++) if ((h >> 15) & (1u << b)) chip_register(wax, mask, index + b, w[at++]);
            break;
        }
        case 5: {
            uint32_t words = (h >> 3) & 0x7ffffu, address = w[1] & 0x07ffffffu;
            assert(!(h >> 30));                            /* LFB space */
            /* Byte-disable masks (h3gdefs.h SSTCP_PKT5_BYTEN_W2/WN; fxcmd.h
             * LINEAR_WRITE_EDGE: a set bit keeps that byte): W2 for the first
             * data word, WN for the last. */
            uint32_t first = (h >> 26) & 15u, last = (h >> 22) & 15u;
            for (uint32_t i = 0; i < words; i++) {
                uint32_t keep = i == 0 ? first : i + 1u == words ? last : 0u;
                for (unsigned b = 0; b < 4; b++)
                    if (!(keep & (1u << b))) chip_model->vram[address + 4u * i + b] = (unsigned char)(w[2 + i] >> (8u * b));
            }
            c->texture_words += words;
            break;
        }
        }
        c->consumed += n;
    }
}
static uint32_t chip_read(void *ctx, uint32_t r)
{
    (void)ctx;
    struct chip *c = chip_model;
    c->now += 5;
    if (r == 0x80044u || r == 0x8002cu || r == 0u) chip_execute();
    if (r == 0x8002cu) return (c->fifo_base + c->consumed) * 4u;
    if (r == 0x80044u) return c->enabled && c->consumed < c->top ? c->top - c->consumed : (c->busy_fifo ? 1u : 0u);
    if (r == 0u) return c->stall ? (1u << 9) : 0x1fu;
    if (r == 0x80024u) return c->mmio[r / 4] | (c->busy_fifo ? (1u << 8) : 0u);
    return c->mmio[r / 4];
}
static void chip_write(void *ctx, uint32_t r, uint32_t v)
{
    (void)ctx;
    struct chip *c = chip_model;
    assert(r < sizeof(c->mmio));
    c->mmio[r / 4] = v;
    if (r == 0x80024u) {
        c->enabled = (v >> 8) & 1u;
        if (c->enabled) {
            c->fifo_base = c->mmio[0x80020u / 4] << 10;   /* baseAddrL is in 4 KiB pages */
            c->consumed = c->top = 0;
            assert(c->mmio[0x8002cu / 4] == c->fifo_base * 4u); /* InstallFifo order */
            c->chunks++;
        }
    }
}
static void chip_vram_write(void *ctx, uint32_t at, uint32_t v)
{
    (void)ctx;
    struct chip *c = chip_model;
    chip_write_vram(at, v);
    if (c->enabled && at >= c->fifo_base * 4u && at < c->fifo_base * 4u + CM_TDFX_FIFO_BYTES) {
        uint32_t i = at / 4u - c->fifo_base;
        assert(i == c->top);                 /* sequential: hole counting sees no hole */
        c->top = i + 1u;
    }
}
static uint32_t chip_vram_read(void *ctx, uint32_t at) { (void)ctx; uint32_t v; memcpy(&v, chip_model->vram + at, 4); return v; }
static uint64_t chip_now(void *ctx) { (void)ctx; return chip_model->now += 7; }
static void chip_barrier(void *ctx) { (void)ctx; }
static const struct tdfx_fifo_io chip_io = {0, chip_read, chip_write, chip_vram_write, chip_vram_read, chip_now, chip_barrier};
static struct chip *chip_new(void)
{
    struct chip *c = calloc(1, sizeof(*c));
    assert(c);
    c->vram = calloc(1, VRAM_BYTES);
    assert(c->vram);
    chip_model = c;
    /* The 2D owner's registers and miscInit0 the transport must restore. */
    for (unsigned r = 0x100008u; r <= 0x10006cu; r += 4) c->mmio[r / 4] = 0x5a000000u | r;
    c->mmio[0x10u / 4] = 0x00000123u;
    return c;
}
static void chip_free(struct chip *c) { free(c->vram); free(c); chip_model = NULL; }
static void chip_assert_restored(const struct chip *c)
{
    for (unsigned r = 0x100008u; r <= 0x10006cu; r += 4)
        if (r != 0x100018u && r != 0x10001cu && r != 0x100020u && r != 0x100024u && r != 0x100028u &&
            r != 0x10002cu && r != 0x10003cu && r != 0x100040u && r != 0x100044u && r != 0x100048u)
            assert(c->mmio[r / 4] == (0x5a000000u | r));
    assert(c->mmio[0x10u / 4] == 0x00000123u && !c->enabled && !(c->mmio[0x80024u / 4] & (1u << 8)));
}
static void *allocate(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void deallocate(void *ctx, void *p) { (void)ctx; free(p); }
#endif
