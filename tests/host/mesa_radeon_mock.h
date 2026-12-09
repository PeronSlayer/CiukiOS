/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): independent decoder for the R100/R200 CP stream the
 * ported Linux v4.4 radeon verifier stages. It models the private VRAM
 * heap and the client GART heap, checks packet boundaries, render targets,
 * vertex/index addresses and blit footprints. It does not model raster
 * precision or CP timing. */
#ifndef TEST_MESA_RADEON_MOCK_H
#define TEST_MESA_RADEON_MOCK_H
#include "ciuki_mesa.h"
#include "src/kernel/drivers/video/radeon2d/mesa/radeon_mesa.h"
#include "sdk/mesa/drivers/radeon/wire.h"
#include "sdk/mesa/drivers/radeon/radeon_wire.h"
#include "src/kernel/include/ciuki/abi.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Linux radeon_family.h values used by the fixtures. */
enum { FAMILY_RV100 = 1, FAMILY_RV200 = 3, FAMILY_R200 = 5, FAMILY_RV280 = 8 };
#define FB_BASE 0xe0000000u
#define TEST_MC_FB_LOCATION 0xe3ffe000u /* 64 MiB at 0xe0000000 */
#define GART_BASE 0xe4000000u      /* radeon_do_init_cp, new memory map */

struct mock {
    struct radeon_mesa *drm;
    struct radeon_mesa_config config;
    unsigned char *vram, *gart;
    unsigned allocations, submits, draws, vertex_draws, index_draws, blits, uploads, swaps, clears, presents;
    unsigned gart_writes, gart_user_writes; /* fx-q3cpu round 6: of which read from the caller once */
    unsigned commands[0x300];
    uint64_t uploaded, gart_bytes;
    uint32_t registers[0x4000 / 4];
    uint32_t r200;
    int stuck, fail_submit;
    unsigned char *saved;
    unsigned saved_command, saved_bytes;
    /* fx-legacydrm round 5 (L.10): a flip client. Its ring may program
     * CRTC_OFFSET(_CNTL) and CRTC2's (radeon_do_init_pageflip,
     * radeon_cp_dispatch_flip); no colour target is ever the shown plane. */
    int flip_allowed;
    unsigned flips_seen, homes, hidden_draws;
    /* fx-gpuhist round 24: radeon_mesa_present_rects, the windowed swap: the
     * original swap's blit per visible box from the private front or back
     * plane to the scanout at FB_BASE, each box inside the plane and inside
     * the scanout's pitch (DST_PITCH_OFFSET), its own source corner. */
    int windowing;
    unsigned window_blits;
    uint32_t swap_source, swap_destination; /* fx-d3d89 round 2: the last back-to-front swap blit (VRAM offsets) */
    int origin_vertices; /* fx-d3d89 round 2: a Direct3D scene (WineD3D blit quads, pre-transformed
                          * vertices) may start a draw at the origin; finiteness is still checked */
    /* fx-legacydrm round 5 (L.9): the asynchronous transport's engine,
     * running the queued submissions late (see mock_queue). */
    struct {
        int on;
        unsigned lag, tick_every, ticks;
        struct { uint32_t *words; unsigned n; } q[64];
        unsigned head, count, max_pending;
        unsigned queued, buffer_waits, frame_waits, irq_waits, other_waits, refreshes, dma_checked, gart_checked;
    } async;
};

static struct radeon_mesa_config layout(uint32_t pci, uint32_t family, int r200, unsigned bits)
{
    unsigned bpp = bits / 8, pitch = (640u * bpp + 63u) & ~63u, depth_pitch = (640u * 4u + 63u) & ~63u;
    unsigned color = (pitch * 480u + 4095u) & ~4095u, depth = (depth_pitch * 480u + 4095u) & ~4095u;
    struct radeon_mesa_config c = {.chip = {.pci_id = pci, .family = family, .r200 = (uint32_t)r200,
        .mc_fb_location = TEST_MC_FB_LOCATION, .config_aper_size = 0x04000000u},
        .width = 640, .height = 480, .color_bits = bits, .depth_bits = bits == 16 ? 16 : 24,
        .heap_first = 0x200000, .heap_bytes = 0xe00000, .color_pitch = pitch, .depth_pitch = depth_pitch};
    if (bits == 16) { c.depth_pitch = (640u * 2u + 63u) & ~63u; depth = (c.depth_pitch * 480u + 4095u) & ~4095u; }
    c.front = c.heap_first + 4096;
    c.back = c.front + color + 8192;
    c.depth = c.back + color + 8192;
    c.texture = c.depth + depth + 8192;
    c.texture_bytes = (c.heap_first + c.heap_bytes - 4096 - c.texture) & ~4095u;
    return c;
}

static void *allocate(void *ctx, size_t n) { struct mock *m = ctx; void *p = calloc(1, n); if (p) m->allocations++; return p; }
static void deallocate(void *ctx, void *p) { struct mock *m = ctx; if (p) { assert(m->allocations); m->allocations--; free(p); } }

static int in_heap_gpu(const struct mock *m, uint32_t gpu, uint64_t bytes)
{
    uint64_t lo = (uint64_t)FB_BASE + m->config.heap_first;
    return gpu >= lo && gpu + bytes <= lo + m->config.heap_bytes;
}
static int in_gart_heap(uint32_t gpu, uint64_t bytes)
{
    uint64_t lo = (uint64_t)GART_BASE + RADEON_MESA_HEAP_OFFSET;
    return gpu >= lo && gpu + bytes <= lo + RADEON_MESA_HEAP_BYTES;
}
static int is_target(const struct mock *m, uint32_t gpu)
{
    return gpu == FB_BASE + m->config.front || gpu == FB_BASE + m->config.back;
}

/* The first vertex seen through the GART: finite, non-zero position words
 * prove the client's vertex bytes reached the kernel's GART copy. */
static void check_vertices(const struct mock *m, uint32_t gpu)
{
    if (!in_gart_heap(gpu, 8)) fprintf(stderr, "vertex address %#x\n", gpu);
    assert(in_gart_heap(gpu, 8));
    const float *v = (const void *)(m->gart + (gpu - GART_BASE - RADEON_MESA_HEAP_OFFSET));
    assert(v[0] == v[0] && v[1] == v[1] && v[0] > -1e6f && v[0] < 1e6f && v[1] > -1e6f && v[1] < 1e6f);
    assert(m->origin_vertices || v[0] != 0.0f || v[1] != 0.0f);
}

static void decode(struct mock *m, const uint32_t *p, unsigned count)
{
    if (getenv("RADEON_DUMP")) for (unsigned i = 0; i < count; i++) fprintf(stderr, "%4u %08x\n", i, p[i]);
    for (unsigned at = 0; at < count;) {
        uint32_t header = p[at++];
        unsigned kind = header >> 30;
        if (kind == 2) { assert(header == 0x80000000u); continue; }
        assert(kind != 1);
        unsigned n = ((header >> 16) & 0x3fffu) + 1;
        assert(n <= count - at);
        if (kind == 0) {
            unsigned reg = (header & 0x1fffu) * 4;
            int one = !!(header & 0x8000u);
            for (unsigned i = 0; i < n; i++) {
                unsigned r = one ? reg : reg + 4 * i;
                assert(r < sizeof(m->registers));
                /* Never memory-controller programming; scanout/CRTC only
                 * for a flip client (fx-legacydrm round 5). */
                assert(r != 0x148 && r != 0x14c);
                if (r == 0x224 || r == 0x228 || r == 0x324 || r == 0x328) {
                    assert(m->flip_allowed && one == 0 && n == 1);
                    if (r == 0x224 || r == 0x324) assert(p[at] == m->config.front || p[at] == m->config.back);
                    if (r == 0x228 || r == 0x328) assert(p[at] & (1u << 16));   /* RADEON_CRTC_OFFSET_FLIP_CNTL */
                    if (r == 0x224) {
                        assert(at >= 3 && p[at - 3] == (0x1720u >> 2) && (p[at - 2] & (1u << 17))); /* WAIT_UNTIL_3D_IDLE */
                        m->flips_seen++;
                    }
                }
                m->registers[r / 4] = p[at + i];
                if (r == 0x1c40) assert(is_target(m, p[at + i]));          /* RB3D_COLOROFFSET */
                if (r == 0x1c40 && m->flip_allowed && m->registers[0x224 / 4]) {
                    assert(p[at + i] != FB_BASE + m->registers[0x224 / 4]);   /* never the shown plane */
                    m->hidden_draws++;
                }
                if (r == 0x1c24) assert(p[at + i] == FB_BASE + m->config.depth); /* RB3D_DEPTHOFFSET */
                if (r == 0x1598) { /* DST_WIDTH_HEIGHT starts a register-programmed 2D blit */
                    uint32_t src = (m->registers[0x1428 / 4] & 0x3fffffu) << 10;
                    uint32_t dst = (m->registers[0x142c / 4] & 0x3fffffu) << 10;
                    uint32_t x = m->registers[0x1594 / 4] >> 16, y = m->registers[0x1594 / 4] & 0xffffu;
                    uint32_t w = p[at + i] >> 16, h = p[at + i] & 0xffffu;
                    if (m->windowing && dst == FB_BASE) {
                        uint32_t sx = m->registers[0x1590 / 4] >> 16, sy = m->registers[0x1590 / 4] & 0xffffu;
                        uint32_t bpp = m->config.color_bits / 8, dpitch = (m->registers[0x142c / 4] >> 22) * 64u;
                        assert(src == FB_BASE + m->config.front || src == FB_BASE + m->config.back);
                        assert((m->registers[0x1428 / 4] >> 22) * 64u == m->config.color_pitch);
                        assert(w && h && sx + w <= m->config.width && sy + h <= m->config.height && x + w <= dpitch / bpp);
                        m->window_blits++;
                        continue;
                    }
                    assert(x + w <= m->config.width && y + h <= m->config.height);
                    if (src == FB_BASE + m->config.back && dst == FB_BASE + m->config.front) {
                        m->swaps++; m->swap_source = src - FB_BASE; m->swap_destination = dst - FB_BASE;
                    }
                    else { assert(src == FB_BASE + m->config.front && dst == FB_BASE); m->presents++; }
                }
            }
        } else {
            unsigned op = header & 0xff00u;
            switch (op) {
            case 0x1000: case 0x2600: break; /* NOP, WAIT_FOR_IDLE */
            case 0x2300: { /* 3D_RNDR_GEN_INDX_PRIM: R100 vertex buffer, list or inline elements */
                assert(!m->r200 && n >= 4);
                uint32_t vf = p[at + 3], walk = (vf >> 4) & 3u, count = vf >> 16;
                check_vertices(m, p[at]);
                /* RADEON_CP_VC_CNTL_PRIM_WALK_IND 1, _LIST 2 */
                if (walk == 2) assert(n == 4 && count);
                else {
                    assert(walk == 1 && count && n == 4 + (count + 1) / 2);
                    /* Inline elements; Mesa's R100 TCL path leaves the max-index word 0. */
                    m->index_draws++;
                }
                assert(is_target(m, m->registers[0x1c40 / 4]));
                m->draws++; m->vertex_draws++;
                break;
            }
            case 0x2f00: { /* 3D_LOAD_VBPNTR: arrays in the GART heap or VRAM */
                unsigned arrays = p[at] & ~0xc000u, i = 1;
                for (unsigned k = 0; k < arrays; k++) {
                    if (!(k & 1)) i++;
                    assert(in_gart_heap(p[at + i], 4) || in_heap_gpu(m, p[at + i], 4));
                    i++;
                }
                break;
            }
            case 0x2800: case 0x2a00: case 0x3400: case 0x3600: /* draws from loaded arrays */
                assert(is_target(m, m->registers[0x1c40 / 4]));
                m->draws++; if (op == 0x2a00 || op == 0x3600) m->index_draws++;
                break;
            case 0x3300: /* R200 INDX_BUFFER */
                assert(m->r200 && in_gart_heap(p[at + 1], 4));
                break;
            case 0x2900: case 0x3500: /* immediate */
                m->draws++;
                break;
            case 0x9a00: { /* PAINT_MULTI: colour clear into a private target */
                uint32_t po = p[at + 1], target = (po & 0x3fffffu) << 10;
                assert(target == FB_BASE + m->config.front || target == FB_BASE + m->config.back);
                /* fx-legacydrm round 5: radeon_cp_dispatch_clear's page swap */
                if (m->flip_allowed && m->registers[0x224 / 4]) assert(target != FB_BASE + m->registers[0x224 / 4]);
                m->clears++;
                break;
            }
            case 0x9b00: { /* BITBLT_MULTI: texture upload, swap or present */
                uint32_t src = (p[at + 1] & 0x3fffffu) << 10, dst = (p[at + 2] & 0x3fffffu) << 10;
                uint32_t dpitch = (p[at + 2] >> 22) * 64u, w = p[at + 5] >> 16, h = p[at + 5] & 0xffffu;
                uint32_t y = p[at + 4] & 0xffffu;
                if (src >= GART_BASE + RADEON_MESA_BUFFERS_OFFSET &&
                    src < GART_BASE + RADEON_MESA_BUFFERS_OFFSET + RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES) {
                    assert(dst >= FB_BASE + m->config.texture &&
                           (uint64_t)dst + (uint64_t)dpitch * (y + h) <= (uint64_t)FB_BASE + m->config.texture + m->config.texture_bytes);
                    m->blits++;
                } else {
                    assert(!"client-visible BITBLT_MULTI outside texture uploads");
                }
                (void)w;
                break;
            }
            case 0x3200: case 0x3700: m->clears++; break; /* ZMASK/HIZ depth clear */
            default:
                fprintf(stderr, "unexpected PM4 opcode %#x\n", op);
                assert(!"unexpected PM4 opcode");
            }
        }
        at += n;
    }
}

static int submit(void *ctx, const uint32_t *p, unsigned n, const struct radeon_mesa_dma *dma, unsigned ndma)
{
    struct mock *m = ctx;
    if (m->fail_submit) return -5;
    for (unsigned i = 0; i < ndma; i++) {
        assert(dma[i].offset >= RADEON_MESA_BUFFERS_OFFSET && dma[i].bytes <= RADEON_MESA_BUFFER_BYTES);
        m->uploads++;
        m->uploaded += dma[i].bytes;
    }
    decode(m, p, n);
    m->submits++;
    return 0;
}
/* fx-legacydrm round 5 (L.9): the engine of the asynchronous transport. It
 * keeps up to `lag` queued submissions undecoded; every `tick_every`-th
 * read of its ages (time passing) completes one, and a wait completes them
 * in order until the awaited scratch register reaches its target. The
 * scratch registers are the ones the decoded PACKET0 writes set
 * (LAST_FRAME/DISPATCH/CLEAR/SWI at 0x15e0-0x15ec). Hazards: a DMA buffer
 * copy or a GART heap write must not change bytes a pending submission
 * still reads (its BITBLT source buffer; the first words of its vertex
 * and index arrays). */
static void engine_one(struct mock *m)
{
    unsigned i = m->async.head;
    decode(m, m->async.q[i].words, m->async.q[i].n);
    free(m->async.q[i].words);
    m->async.q[i].words = NULL;
    m->async.head = (i + 1) % 64u;
    m->async.count--;
    m->submits++;
}
static void engine_drain(struct mock *m) { while (m->async.count) engine_one(m); }
/* The GPU addresses a submission reads: BITBLT_MULTI sources, R100 vertex
 * buffers, LOAD_VBPNTR arrays, R200 index buffers. */
static void reads_of(const uint32_t *p, unsigned count, void (*seen)(void *, uint32_t, int), void *ctx)
{
    for (unsigned at = 0; at < count;) {
        uint32_t header = p[at++];
        unsigned kind = header >> 30;
        if (kind == 2) continue;
        unsigned n = ((header >> 16) & 0x3fffu) + 1;
        if (kind == 3) {
            unsigned op = header & 0xff00u;
            if (op == 0x9b00) seen(ctx, (p[at + 1] & 0x3fffffu) << 10, 1);
            if (op == 0x2300) seen(ctx, p[at], 0);
            if (op == 0x3300) seen(ctx, p[at + 1], 0);
            if (op == 0x2f00) {
                unsigned arrays = p[at] & ~0xc000u, i = 1;
                for (unsigned k = 0; k < arrays; k++) { if (!(k & 1)) i++; seen(ctx, p[at + i], 0); i++; }
            }
        }
        at += n;
    }
}
struct hazard { struct mock *m; uint32_t lo, hi; const unsigned char *data; int dma; };
static void hazard_seen(void *ctx, uint32_t gpu, int blit)
{
    struct hazard *h = ctx;
    if (h->dma) {
        if (blit) assert(!(gpu >= h->lo && gpu < h->hi)); /* the CP still reads this buffer */
        return;
    }
    if (blit || gpu < h->lo || gpu + 8 > h->hi) return;
    uint32_t at = gpu - GART_BASE - RADEON_MESA_HEAP_OFFSET;
    assert(!memcmp(h->data + (gpu - h->lo), h->m->gart + at, 8)); /* pending vertex/index words rewritten */
}
static void hazard_check(struct mock *m, struct hazard *h)
{
    for (unsigned k = 0, i = m->async.head; k < m->async.count; k++, i = (i + 1) % 64u)
        reads_of(m->async.q[i].words, m->async.q[i].n, hazard_seen, h);
}
static int mock_queue(void *ctx, const uint32_t *p, unsigned n, const struct radeon_mesa_dma *dma, unsigned ndma)
{
    struct mock *m = ctx;
    if (m->fail_submit) return -5;
    for (unsigned i = 0; i < ndma; i++) {
        assert(dma[i].offset >= RADEON_MESA_BUFFERS_OFFSET && dma[i].bytes <= RADEON_MESA_BUFFER_BYTES);
        struct hazard h = {m, GART_BASE + dma[i].offset, GART_BASE + dma[i].offset + RADEON_MESA_BUFFER_BYTES, NULL, 1};
        hazard_check(m, &h);
        m->async.dma_checked++;
        m->uploads++;
        m->uploaded += dma[i].bytes;
    }
    if (m->async.count == 64u) engine_one(m);
    unsigned slot = (m->async.head + m->async.count) % 64u;
    m->async.q[slot].words = malloc(n * sizeof(uint32_t) + 4);
    assert(m->async.q[slot].words);
    memcpy(m->async.q[slot].words, p, n * sizeof(uint32_t));
    m->async.q[slot].n = n;
    m->async.count++;
    m->async.queued++;
    if (m->async.count > m->async.max_pending) m->async.max_pending = m->async.count;
    while (m->async.count > m->async.lag) engine_one(m);
    return 0;
}
static int mock_ages(void *ctx, uint32_t *scratch, unsigned reg, uint32_t target)
{
    struct mock *m = ctx;
    if (m->stuck) return -5;
    if (m->async.tick_every && ++m->async.ticks % m->async.tick_every == 0 && m->async.count) engine_one(m);
    int counted = 0;
    for (;;) {
        for (unsigned i = 0; i < 4; i++) scratch[i] = m->registers[0x15e0 / 4 + i];
        if (reg >= 4 || scratch[reg] >= target) return 0;
        if (!m->async.count) return -16; /* nothing left that could reach it: a hung engine */
        if (!counted++) {
            if (reg == 1) m->async.buffer_waits++;
            else if (reg == 0) m->async.frame_waits++;
            else if (reg == 3) m->async.irq_waits++;
            else m->async.other_waits++;
        }
        engine_one(m);
    }
}
static int idle(void *ctx)
{
    struct mock *m = ctx;
    if (m->stuck) return -5;
    if (m->async.on) engine_drain(m);
    return 0;
}
static int gart_write(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    struct mock *m = ctx;
    assert(at <= RADEON_MESA_HEAP_BYTES && bytes <= RADEON_MESA_HEAP_BYTES - at);
    if (m->async.on) {
        uint32_t lo = GART_BASE + RADEON_MESA_HEAP_OFFSET + at;
        struct hazard h = {m, lo, lo + bytes, data, 0};
        hazard_check(m, &h);
        m->async.gart_checked++;
    }
    memcpy(m->gart + at, data, bytes);
    m->gart_writes++;
    m->gart_bytes += bytes;
    return 0;
}
/* fx-q3cpu round 6: CONTROL_REF's GART write, the caller's bytes read
 * straight into the heap (radeon_mesa_cp_gart_write_user's contract). */
static int gart_write_user(void *ctx, uint32_t at, const struct radeon_mesa_user *u, uint32_t address, uint32_t bytes)
{
    struct mock *m = ctx;
    assert(at <= RADEON_MESA_HEAP_BYTES && bytes <= RADEON_MESA_HEAP_BYTES - at);
    if (m->async.on) {
        /* fx-legacydrm round 5: a 32-bit client on the asynchronous CP (the
         * production transport pairs gart_write_user with queue/ages): the
         * caller's bytes read once, then gart_write's check against the
         * engine's pending reads before they land. */
        unsigned char *copy = malloc(bytes ? bytes : 1u);
        assert(copy);
        if (bytes && u->read(u->ctx, copy, address, bytes)) { free(copy); return -14; }
        uint32_t lo = GART_BASE + RADEON_MESA_HEAP_OFFSET + at;
        struct hazard h = {m, lo, lo + bytes, copy, 0};
        hazard_check(m, &h);
        m->async.gart_checked++;
        memcpy(m->gart + at, copy, bytes);
        free(copy);
        m->gart_writes++; m->gart_user_writes++;
        m->gart_bytes += bytes;
        return 0;
    }
    if (bytes && u->read(u->ctx, m->gart + at, address, bytes)) return -14;
    m->gart_writes++; m->gart_user_writes++;
    m->gart_bytes += bytes;
    return 0;
}
static int memory_transfer(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    struct mock *m = ctx;
    assert(at >= m->config.heap_first && (uint64_t)at + bytes <= (uint64_t)m->config.heap_first + m->config.heap_bytes);
    if (write) memcpy(m->vram + at, data, bytes); else memcpy(data, m->vram + at, bytes);
    return 0;
}
static struct radeon_mesa_host host_of(struct mock *m)
{
    return (struct radeon_mesa_host){.ctx = m, .alloc = allocate, .free = deallocate, .submit = submit, .idle = idle,
                                     .gart_write = gart_write, .memory = memory_transfer, .gart_write_user = gart_write_user};
}

/* The kernel side of the shared DRM dispatcher for CONTROL/READ/UPLOAD. */
static int exchange(void *ctx, struct ciuki_w32_render3d_args *a, void *data)
{
    struct mock *m = ctx;
    if (a->kind == CIUKI_DRM_CONTROL) {
        if (a->resource == DRM_RADEON_CMDBUF && a->bytes > sizeof(struct cm_radeon_wire)) {
            free(m->saved);
            m->saved = malloc(a->bytes);
            assert(m->saved);
            memcpy(m->saved, data, a->bytes);
            m->saved_command = a->resource;
            m->saved_bytes = a->bytes;
        }
        struct radeon_mesa_result r;
        int e = radeon_mesa_control(m->drm, a->resource, data, a->bytes, &r);
        if (a->resource < 0x300) m->commands[a->resource]++;
        if (e && getenv("RADEON_TRACE")) fprintf(stderr, "command %#x refused %d\n", a->resource, e);
        if (!e) {
            a->sequence_lo = r.scratch[0]; a->sequence_hi = r.scratch[1];
            a->ordinal_lo = r.scratch[2]; a->ordinal_hi = r.scratch[3]; a->pitch = r.value;
            /* fx-legacydrm round 5: mesa_owner.c results() and control_out:
             * the SAREA counters in the record header copied back. */
            struct cm_radeon_wire *w = data;
            w->argument[5] = r.sarea[0]; w->argument[6] = r.sarea[1]; w->argument[7] = r.sarea[2];
            w->argument[9] = CM_RADEON_REPLY_SAREA;
        }
        return e;
    }
    if (a->kind == CIUKI_DRM_READ || a->kind == CIUKI_DRM_UPLOAD)
        return radeon_mesa_transfer(m->drm, a->format, a->resource, data, a->bytes, a->kind == CIUKI_DRM_UPLOAD);
    return -22;
}
static int control(void *ctx, unsigned command, void *data, size_t bytes)
{
    return cm_radeon_wire_control(ctx, exchange, command, data, bytes);
}
/* fx-legacydrm round 5: CIUKI_DRM_AGES of the device (the SDK's usleep
 * refresh of Mesa's register copy): one read of the engine's ages. */
static int display_ages(void *ctx, struct ciuki_drm_ages *g)
{
    struct mock *m = ctx;
    uint32_t s[4];
    int e = mock_ages(m, s, RADEON_MESA_NO_WAIT, 0);
    if (e) return e;
    m->async.refreshes++;
    g->count = 4;
    for (unsigned i = 0; i < 4; i++) g->age[i] = s[i];
    return 0;
}
#endif
