/* SPDX-License-Identifier: MIT
 * Independent decoder of the Mach64 MMIO register stream the drm.git mach64
 * module writes in pseudo-DMA mode. Register numbers are written out here
 * (DRM offsets: block 1 at 0x000, block 0 at 0x400, as the Rage Pro register
 * reference and xf86-video-mach64 atiregs.h number them), not taken from the
 * module's headers. It models a private VRAM image, the FIFO/idle status the
 * module polls, the BM_GUI_TABLE read-back, the 2D fill/blit/HOSTDATA
 * operations the module programs and the setup-engine triangle trigger; it
 * does not model raster precision, FIFO timing or silicon behaviour. */
#ifndef TEST_MESA_MACH64_MOCK_H
#define TEST_MESA_MACH64_MOCK_H
#include "src/kernel/drivers/video/mach64/mesa/mach64_mesa.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
enum {
    R_GUI_CNTL = 0x178, R_BM_GUI_TABLE = 0x1b8, R_ONE_OVER_AREA = 0x29c, R_ONE_OVER_AREA_UC = 0x300, R_CRTC_INT_CNTL = 0x418,
    R_BUS_CNTL = 0x4a0, R_GEN_TEST_CNTL = 0x4d0, R_DST_OFF_PITCH = 0x500, R_DST_Y_X = 0x50c,
    R_Z_OFF_PITCH = 0x548, R_Z_CNTL = 0x54c, R_SRC_OFF_PITCH = 0x580, R_SRC_Y_X = 0x58c, R_SRC_WIDTH1 = 0x590,
    R_SRC_CNTL = 0x5b4, R_TEX_0_OFF = 0x5c0, R_SCALE_3D_CNTL = 0x5fc, R_HOST_DATA0 = 0x600,
    R_BM_GUI_TABLE_CMD = 0x64c, R_SC_LEFT_RIGHT = 0x6a8, R_SC_TOP_BOTTOM = 0x6b4, R_DP_FRGD_CLR = 0x6c4,
    R_DP_WRITE_MASK = 0x6c8, R_DP_PIX_WIDTH = 0x6d0, R_DP_MIX = 0x6d4, R_DP_SRC = 0x6d8, R_DST_X_Y = 0x6e8,
    R_DST_WIDTH_HEIGHT = 0x6ec, R_FIFO_STAT = 0x710, R_GUI_STAT = 0x738, R_TEX_SIZE_PITCH = 0x770,
    R_TEX_CNTL = 0x774, R_SECONDARY_TEX_OFF = 0x778,
};
#define MOCK_VRAM (8u*1024u*1024u)
struct mock {
    struct mach64_mesa *drm;
    struct mach64_mesa_config config;
    unsigned char *vram;
    uint32_t reg[0x800/4];
    unsigned allocations, writes, reads, delays, restores, logs;
    unsigned draws, textured, multitextured, clears, depth_clears, swaps, blits, depth_tests;
    uint64_t uploaded, triangles_outside;
    /* HOSTDATA blit in progress. */
    uint32_t host_left, host_at, host_x, host_y, host_w, host_pitch, host_bpp, host_target;
    uint32_t dst_x, dst_y, src_x, src_y;
    int busy, refuse_restore, fail_write;
    /* Context of the last triangle (the 2D restore clobbers the registers). */
    uint32_t last_z, last_scale, last_tex_cntl, last_dst;
    char log[16][160];
    /* Last accepted wire record of a vertex control, for hostile replays. */
    void *saved; unsigned saved_bytes;
};
static uint32_t mock_offset_pitch(uint32_t offset, uint32_t pitch) { return ((pitch / 8u) << 22) | (offset >> 3); }
static unsigned mock_bpp(unsigned format)
{
    switch (format) { case 6: return 4; case 3: case 4: case 15: return 2; case 2: case 7: return 1; default: return 0; }
}
static void *mock_alloc(void *ctx, size_t n) { struct mock *m = ctx; void *p = calloc(1, n); if (p) m->allocations++; return p; }
static void mock_free(void *ctx, void *p) { struct mock *m = ctx; if (p) { assert(m->allocations); m->allocations--; free(p); } }
static uint32_t mock_read(void *ctx, unsigned reg)
{
    struct mock *m = ctx; m->reads++;
    assert(reg < 0x800 && !(reg & 3u));
    if (reg == R_FIFO_STAT) return 0;                    /* every FIFO slot free */
    if (reg == R_GUI_STAT) return m->busy ? 1u : 0u;      /* GUI_ACTIVE */
    if (reg == R_BM_GUI_TABLE) return m->reg[R_BM_GUI_TABLE_CMD / 4];
    return m->reg[reg / 4];
}
static void mock_pixel(struct mock *m, uint32_t offset_pitch, uint32_t x, uint32_t y, uint32_t bpp, uint32_t value)
{
    uint32_t base = (offset_pitch & 0xfffffu) * 8u, pitch = (offset_pitch >> 22) * 8u;
    uint64_t at = (uint64_t)base + ((uint64_t)y * pitch + x) * bpp;
    assert(at + bpp <= MOCK_VRAM);
    memcpy(m->vram + at, &value, bpp);
}
static uint32_t mock_get(struct mock *m, uint32_t offset_pitch, uint32_t x, uint32_t y, uint32_t bpp)
{
    uint32_t base = (offset_pitch & 0xfffffu) * 8u, pitch = (offset_pitch >> 22) * 8u, v = 0;
    uint64_t at = (uint64_t)base + ((uint64_t)y * pitch + x) * bpp;
    assert(at + bpp <= MOCK_VRAM);
    memcpy(&v, m->vram + at, bpp);
    return v;
}
static int mock_target(const struct mock *m, uint32_t op, int depth)
{
    const struct mach64_mesa_config *c = &m->config;
    if (op == mock_offset_pitch(c->front, c->pitch) || op == mock_offset_pitch(c->back, c->pitch)) return 1;
    return depth && op == mock_offset_pitch(c->depth, c->pitch);
}
static void mock_scissor(const struct mock *m)
{
    uint32_t lr = m->reg[R_SC_LEFT_RIGHT / 4], tb = m->reg[R_SC_TOP_BOTTOM / 4];
    assert((lr & 0xffffu) <= (lr >> 16) && (lr >> 16) <= m->config.width);
    assert((tb & 0xffffu) <= (tb >> 16) && (tb >> 16) <= m->config.height);
}
static void mock_texture(struct mock *m, uint32_t offset, unsigned shift, unsigned format)
{
    uint32_t sp = m->reg[R_TEX_SIZE_PITCH / 4];
    unsigned pitch = (sp >> shift) & 15u, height = (sp >> (shift + 8)) & 15u, bpp = mock_bpp(format);
    assert(bpp && pitch <= 10 && height <= 10);
    uint64_t bytes = ((uint64_t)1 << pitch << height) * bpp;
    assert(offset >= m->config.texture && offset + bytes <= (uint64_t)m->config.texture + m->config.texture_bytes);
}
static void mock_triangle(struct mock *m)
{
    assert(mock_target(m, m->reg[R_DST_OFF_PITCH / 4], 0));
    assert(m->reg[R_Z_OFF_PITCH / 4] == mock_offset_pitch(m->config.depth, m->config.pitch));
    mock_scissor(m);
    uint32_t scale = m->reg[R_SCALE_3D_CNTL / 4], fcn = (scale >> 6) & 3u;
    assert(fcn == 2 || fcn == 3);
    if (fcn == 2) {
        uint32_t level = (m->reg[R_TEX_SIZE_PITCH / 4] >> 4) & 15u;
        mock_texture(m, m->reg[(R_TEX_0_OFF + 4u * level) / 4], 0, m->reg[R_DP_PIX_WIDTH / 4] >> 28);
        m->textured++;
        if (m->reg[R_TEX_CNTL / 4] & 0x100u) {
            mock_texture(m, m->reg[R_SECONDARY_TEX_OFF / 4], 16, (m->reg[R_DP_PIX_WIDTH / 4] >> 4) & 15u);
            m->multitextured++;
        }
    }
    if (m->reg[R_Z_CNTL / 4] & 1u) m->depth_tests++;
    m->last_z = m->reg[R_Z_CNTL / 4]; m->last_scale = scale; m->last_tex_cntl = m->reg[R_TEX_CNTL / 4];
    m->last_dst = m->reg[R_DST_OFF_PITCH / 4];
    m->draws++;
}
static void mock_2d(struct mock *m)
{
    uint32_t src = (m->reg[R_DP_SRC / 4] >> 8) & 7u, wh = m->reg[R_DST_WIDTH_HEIGHT / 4];
    uint32_t w = wh & 0xffffu, h = wh >> 16, dst = m->reg[R_DST_OFF_PITCH / 4];
    unsigned bpp = mock_bpp(m->reg[R_DP_PIX_WIDTH / 4] & 15u);
    assert(bpp && w && h);
    if (src == 1) {          /* FRGD_SRC_FRGD_CLR: clear */
        assert(mock_target(m, dst, 1));
        assert(m->dst_x + w <= m->config.width && m->dst_y + h <= m->config.height);
        uint32_t mask = m->reg[R_DP_WRITE_MASK / 4], colour = m->reg[R_DP_FRGD_CLR / 4];
        for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
            uint32_t old = mock_get(m, dst, m->dst_x + x, m->dst_y + y, bpp);
            mock_pixel(m, dst, m->dst_x + x, m->dst_y + y, bpp, (old & ~mask) | (colour & mask));
        }
        m->clears++;
        if (dst == mock_offset_pitch(m->config.depth, m->config.pitch)) m->depth_clears++;
    } else if (src == 3) {   /* FRGD_SRC_BLIT: swap back -> front */
        uint32_t s = m->reg[R_SRC_OFF_PITCH / 4];
        assert(s == mock_offset_pitch(m->config.back, m->config.pitch) && dst == mock_offset_pitch(m->config.front, m->config.pitch));
        assert(m->reg[R_SRC_WIDTH1 / 4] == w && m->src_x == m->dst_x && m->src_y == m->dst_y);
        assert(m->dst_x + w <= m->config.width && m->dst_y + h <= m->config.height);
        for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++)
            mock_pixel(m, dst, m->dst_x + x, m->dst_y + y, bpp, mock_get(m, s, m->src_x + x, m->src_y + y, bpp));
        m->swaps++;
    } else {                 /* FRGD_SRC_HOST: texture upload through HOSTDATA */
        assert(src == 2 && !m->host_left);
        uint32_t base = (dst & 0xfffffu) * 8u, pitch = (dst >> 22) * 8u;
        assert(base >= m->config.texture && m->dst_x + w <= pitch);
        assert((uint64_t)base + ((uint64_t)(m->dst_y + h - 1u) * pitch + m->dst_x + w) * bpp <=
               (uint64_t)m->config.texture + m->config.texture_bytes);
        m->host_left = w * h * bpp; m->host_at = 0; m->host_x = m->dst_x; m->host_y = m->dst_y;
        m->host_w = w; m->host_pitch = pitch; m->host_bpp = bpp; m->host_target = base;
        assert(!(m->host_left & 3u));
        m->blits++;
    }
}
static int mock_write(void *ctx, unsigned reg, uint32_t value)
{
    struct mock *m = ctx;
    assert(reg < 0x800 && !(reg & 3u) && mach64_mesa_writable(reg));
    /* Never the CRTC, PLL, LCD, clock, memory-controller or interrupt block. */
    assert(reg != R_CRTC_INT_CNTL && !(reg >= 0x400 && reg < 0x4a0) && reg != 0x4b0 /* MEM_CNTL */);
    if (m->fail_write) return -5;
    m->writes++;
    if (reg >= R_HOST_DATA0 && reg < R_HOST_DATA0 + 64u) {
        assert(m->host_left >= 4);
        for (unsigned i = 0; i < 4; i++) {
            uint32_t texel = m->host_at / m->host_bpp, x = m->host_x + texel % m->host_w, y = m->host_y + texel / m->host_w;
            uint64_t at = m->host_target + ((uint64_t)y * m->host_pitch + x) * m->host_bpp + m->host_at % m->host_bpp;
            assert(at < MOCK_VRAM);
            m->vram[at] = (unsigned char)(value >> (8 * i));
            m->host_at++;
        }
        m->host_left -= 4; m->uploaded += 4;
        return 0;
    }
    m->reg[reg / 4] = value;
    switch (reg) {
    case R_DST_X_Y: m->dst_x = value & 0xffffu; m->dst_y = value >> 16; break;
    case R_DST_Y_X: m->dst_x = value >> 16; m->dst_y = value & 0xffffu; break;
    case R_SRC_Y_X: m->src_x = value >> 16; m->src_y = value & 0xffffu; break;
    case R_DST_WIDTH_HEIGHT: mock_2d(m); break;
    /* The setup engine starts a triangle when 1/area is written, by the
     * vertex-3 run (ONE_OVER_AREA, after VERTEX_3_X_Y) or explicitly
     * (ONE_OVER_AREA_UC): Mesa 7.11.2 mach64_tris.c uses both. */
    case R_ONE_OVER_AREA: case R_ONE_OVER_AREA_UC: mock_triangle(m); break;
    default: break;
    }
    return 0;
}
static void mock_delay(void *ctx, unsigned us) { struct mock *m = ctx; (void)us; m->delays++; }
static int mock_memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    struct mock *m = ctx;
    assert(at >= m->config.heap_first && (uint64_t)at + bytes <= (uint64_t)m->config.heap_first + m->config.heap_bytes);
    if (write) memcpy(m->vram + at, data, bytes); else memcpy(data, m->vram + at, bytes);
    return 0;
}
/* The 2D owner's restore clobbers the 3D context (as ATIMach64Sync does):
 * the next submission must re-emit everything it uses. */
static int mock_restore(void *ctx)
{
    struct mock *m = ctx;
    if (m->refuse_restore) return -5;
    assert(!m->host_left);
    m->restores++;
    m->reg[R_DST_OFF_PITCH / 4] = 0; m->reg[R_Z_OFF_PITCH / 4] = 0; m->reg[R_SCALE_3D_CNTL / 4] = 0;
    m->reg[R_TEX_SIZE_PITCH / 4] = 0; m->reg[R_TEX_CNTL / 4] = 0; m->reg[R_DP_PIX_WIDTH / 4] = 0;
    m->reg[R_SC_LEFT_RIGHT / 4] = 0xffffffffu; m->reg[R_SC_TOP_BOTTOM / 4] = 0xffffffffu;
    return 0;
}
static void mock_log(void *ctx, const char *line)
{
    struct mock *m = ctx;
    snprintf(m->log[m->logs % 16], sizeof(m->log[0]), "%s", line);
    m->logs++;
}
static int mock_logged(const struct mock *m, const char *text)
{
    for (unsigned i = 0; i < 16 && i < m->logs; i++) if (strstr(m->log[i], text)) return 1;
    return 0;
}
static struct mach64_mesa_host mock_host(struct mock *m)
{
    return (struct mach64_mesa_host){.ctx = m, .alloc = mock_alloc, .free = mock_free, .read = mock_read,
        .write = mock_write, .delay = mock_delay, .memory = mock_memory, .restore = mock_restore, .log = mock_log};
}
#endif
