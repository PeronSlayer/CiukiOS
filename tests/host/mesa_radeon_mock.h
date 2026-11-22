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
    assert(v[0] != 0.0f || v[1] != 0.0f);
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
                /* Never scanout, CRTC or memory-controller programming. */
                assert(r != 0x224 && r != 0x228 && r != 0x324 && r != 0x148 && r != 0x14c);
                m->registers[r / 4] = p[at + i];
                if (r == 0x1c40) assert(is_target(m, p[at + i]));          /* RB3D_COLOROFFSET */
                if (r == 0x1c24) assert(p[at + i] == FB_BASE + m->config.depth); /* RB3D_DEPTHOFFSET */
                if (r == 0x1598) { /* DST_WIDTH_HEIGHT starts a register-programmed 2D blit */
                    uint32_t src = (m->registers[0x1428 / 4] & 0x3fffffu) << 10;
                    uint32_t dst = (m->registers[0x142c / 4] & 0x3fffffu) << 10;
                    uint32_t x = m->registers[0x1594 / 4] >> 16, y = m->registers[0x1594 / 4] & 0xffffu;
                    uint32_t w = p[at + i] >> 16, h = p[at + i] & 0xffffu;
                    assert(x + w <= m->config.width && y + h <= m->config.height);
                    if (src == FB_BASE + m->config.back && dst == FB_BASE + m->config.front) m->swaps++;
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
static int idle(void *ctx) { return ((struct mock *)ctx)->stuck ? -5 : 0; }
static int gart_write(void *ctx, uint32_t at, const void *data, uint32_t bytes)
{
    struct mock *m = ctx;
    assert(at <= RADEON_MESA_HEAP_BYTES && bytes <= RADEON_MESA_HEAP_BYTES - at);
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
#endif
