/* i810 test double, never silicon evidence. Register fields/packets from
 * xf86-video-intel 2.21.15 i810_reg.h, i810_accel.c and i810_xaa.c.
 * VGA behavior follows the shared DDX tests. SPDX-License-Identifier: MIT */
#ifndef INTEL_DDX_MODEL_H
#define INTEL_DDX_MODEL_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "intel_port.h"
#ifndef FB_PHYS
#define FB_PHYS 0xe0000000u
#endif
#ifndef REG_PHYS
#define REG_PHYS 0xf0000000u
#endif
#ifndef APERTURE
#define APERTURE (16u << 20)
#endif
#define REGS 0x80000u
struct model {
    uint8_t *fb, *regs, vga[65536];
    uint8_t misc, sr[256], cr[256], gr[256], ar[32], si, ci, gi, ai;
    bool attr_data, hang, acquired, fail_acquire, fail_info, fail_bind, fail_unbind, fail_free, fail_release;
    int fail_map, fail_alloc;
    uint8_t pal[768];
    unsigned pal_read, pal_write, rp, wp;
    uint64_t now, digest;
    unsigned live, allocations, maps[3], unmaps[3], packets, writes, reads, agp_allocs, agp_frees;
    unsigned binds, unbinds, acquires, releases;
    bool key_live[16], bound[16], no_cursor, fail_cursor_bind, dcache, fail_dcache_bind;
    unsigned key_type[16];
    uint32_t key_bytes[16];
    unsigned cpp;
};
static uint32_t rd(const uint8_t *p, unsigned n) { uint32_t v = 0; memcpy(&v, p, n); return v; }
static void wr(uint8_t *p, unsigned n, uint32_t v) { memcpy(p, &v, n); }
static void event(struct model *c, unsigned offset, unsigned width, uint32_t value)
{
    uint32_t words[] = {offset, width, value};
    for (unsigned i = 0; i < 3; i++) for (unsigned j = 0; j < 4; j++) {
        c->digest ^= (words[i] >> (8 * j)) & 255;
        c->digest *= 1099511628211ull;
    }
}
static uint8_t vga_in(void *ctx, uint16_t p)
{
    struct model *c = ctx;
    switch (p) {
    case 0x3cc: return c->misc;
    case 0x3c4: return c->si;
    case 0x3c5: return c->sr[c->si];
    case 0x3d4: case 0x3b4: return c->ci;
    case 0x3d5: case 0x3b5: return c->cr[c->ci];
    case 0x3ce: return c->gi;
    case 0x3cf: return c->gr[c->gi];
    case 0x3c0: return c->ai;
    case 0x3c1: return c->ar[c->ai & 31];
    case 0x3ba: case 0x3da: c->attr_data = false; return (uint8_t)((++c->reads & 1) ? 9 : 0);
    case 0x3c6: return 255;
    case 0x3c9: { uint8_t v = c->pal[(c->pal_read & 255) * 3 + c->rp]; if (++c->rp == 3) { c->rp = 0; c->pal_read++; } return v; }
    default: return 0;
    }
}
static void vga_out(void *ctx, uint16_t p, uint8_t v)
{
    struct model *c = ctx;
    event(c, 0x100000 + p, 8, v);
    switch (p) {
    case 0x3c2: c->misc = v; break;
    case 0x3c4: c->si = v; break;
    case 0x3c5: c->sr[c->si] = v; break;
    case 0x3d4: case 0x3b4: c->ci = v; break;
    case 0x3d5: case 0x3b5: c->cr[c->ci] = v; break;
    case 0x3ce: c->gi = v; break;
    case 0x3cf: c->gr[c->gi] = v; break;
    case 0x3c0: if (c->attr_data) c->ar[c->ai & 31] = v; else c->ai = v; c->attr_data = !c->attr_data; break;
    case 0x3c7: c->pal_read = v; c->rp = 0; break;
    case 0x3c8: c->pal_write = v; c->wp = 0; break;
    case 0x3c9: c->pal[(c->pal_write & 255) * 3 + c->wp] = v; if (++c->wp == 3) { c->wp = 0; c->pal_write++; } break;
    default: break;
    }
}
static uint32_t word(struct model *c, uint32_t base, uint32_t pos, unsigned mask)
{ assert(base + ((pos & mask) + 4) <= APERTURE); return rd(c->fb + base + (pos & mask), 4); }
static void run_ring(struct model *c)
{
    if (c->hang) return;
    uint32_t base = rd(c->regs + 0x2038, 4) & 0xfffff000;
    uint32_t len = rd(c->regs + 0x203c, 4);
    if (!(len & 1)) return;
    unsigned mask = (len & 0x1ff000) + 4095;
    uint32_t pos = rd(c->regs + 0x2034, 4) & mask, tail = rd(c->regs + 0x2030, 4) & mask;
    for (unsigned guard = 0; pos != tail; guard++) {
        assert(guard < 16384);
        uint32_t q[12] = {0}; q[0] = word(c, base, pos, mask);
        unsigned n = (q[0] & 0xe0000000) == 0x40000000 ? (q[0] & 15) + 2 : 1;
        assert(n <= 12);
        for (unsigned i = 1; i < n; i++) q[i] = word(c, base, pos + 4 * i, mask);
        unsigned op = q[0] & 0xffc00000;
        if (op == 0x50000000 || op == 0x50c00000 || op == 0x51c00000 || op == 0x51000000) {
            int pitch = (int16_t)q[1], width = (int)(q[2] & 65535), height = (int)(q[2] >> 16);
            for (int y = 0; y < height; y++) for (int x = 0; x < width; x++) {
                int at = (int)q[3] + y * pitch + ((q[1] & 0x40000000) ? -x : x);
                assert(at >= 0 && (unsigned)at < APERTURE);
                uint8_t v;
                if (op == 0x50000000) v = (uint8_t)(q[4] >> (8 * ((unsigned)x % c->cpp)));
                else if (op == 0x50c00000) {
                    int src = (int)q[5] + y * (int16_t)q[4] + ((q[1] & 0x40000000) ? -x : x);
                    assert(src >= 0 && (unsigned)src < APERTURE); v = c->fb[src];
                } else {
                    bool bit;
                    if (op == 0x51c00000) {
                        unsigned row = ((q[0] >> 5 & 7) + (unsigned)y) & 7;
                        unsigned col = ((q[3] % (unsigned)pitch) / c->cpp + (unsigned)x / c->cpp) & 7;
                        bit = (q[9 + row / 4] >> (8 * (row % 4) + 7 - col)) & 1;
                    } else {
                        unsigned src = q[5] + (unsigned)x / c->cpp / 8;
                        assert(src < APERTURE);
                        bit = (c->fb[src] >> (7 - ((unsigned)x / c->cpp & 7))) & 1;
                    }
                    if (!bit && (q[1] & (op == 0x51c00000 ? 0x10000000 : 0x20000000))) continue;
                    uint32_t color = q[(op == 0x51c00000 ? 7 : 6) + (bit ? 1 : 0)];
                    v = (uint8_t)(color >> (8 * ((unsigned)x % c->cpp)));
                }
                c->fb[at] = v;
            }
            c->packets++;
        } else assert((q[0] & 0xe0000000) == 0); /* MI flush/noop */
        pos = (pos + 4 * n) & mask;
    }
    wr(c->regs + 0x2034, 4, tail);
}
static uint32_t reg_read(void *ctx, uint32_t off, unsigned width)
{
    struct model *c = ctx;
    assert(off + width / 8 <= REGS);
    if (off >= 0x3b0 && off <= 0x3df && width == 8) return vga_in(ctx, (uint16_t)off);
    return rd(c->regs + off, width / 8);
}
static void reg_write(void *ctx, uint32_t off, unsigned width, uint32_t value)
{
    struct model *c = ctx;
    assert(off + width / 8 <= REGS);
    c->writes++; event(c, off, width, value);
    if (off >= 0x3b0 && off <= 0x3df && width == 8) { vga_out(ctx, (uint16_t)off, (uint8_t)value); return; }
    wr(c->regs + off, width / 8, value);
    if (off == 0x2030 && width == 32) run_ring(c);
}
static int map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t bytes, void **out)
{
    struct model *c = ctx;
    if (c->fail_map == (int)kind + 1) return -12;
    if (kind == XDDX_MAP_REGISTERS && phys == REG_PHYS && bytes == REGS) *out = c->regs;
    else if (kind == XDDX_MAP_FRAMEBUFFER && phys == FB_PHYS && bytes <= APERTURE) *out = c->fb;
    else if (kind == XDDX_MAP_VGA && phys == 0xa0000 && bytes == 65536) *out = c->vga;
    else return -22;
    c->maps[kind]++; return 0;
}
static void unmap(void *ctx, enum xddx_map_kind kind, void *ptr, uint32_t bytes)
{ struct model *c = ctx; (void)ptr; (void)bytes; c->unmaps[kind]++; }
static void *allocate(void *ctx, size_t bytes)
{
    struct model *c = ctx;
    if (++c->allocations == (unsigned)c->fail_alloc) return NULL;
    size_t *p = malloc(bytes + sizeof(*p)); assert(p); *p = bytes; c->live++; return p + 1;
}
static void deallocate(void *ctx, void *ptr, size_t bytes)
{ struct model *c = ctx; size_t *p = (size_t *)ptr - 1; assert(*p == bytes); c->live--; free(p); }
static void delay(void *ctx, unsigned us) { ((struct model *)ctx)->now += us; }
static uint64_t now(void *ctx) { struct model *c = ctx; c->now += 1000; return c->now; }
static int cfg(void *ctx, unsigned off, uint32_t *value)
{ (void)ctx; (void)off; *value = 0; return 0; }
static int host_cfg(void *ctx, unsigned off, uint32_t *value)
{
    (void)ctx;
    *value = off == 0 ? 0x71208086 : off == 8 ? 0x06000000 : off == 0x70 ? 0x10000 : 0;
    return 0;
}
static int agp_info(void *ctx, struct xddx_agp_info *info)
{
    struct model *c = ctx;
    if (c->fail_info) return -5;
    *info = (struct xddx_agp_info){ .bridge_id = 0x71208086, .base = FB_PHYS, .size = APERTURE,
        .total_pages = 4096, .system_pages = 65536, .used_pages = 0 };
    return 0;
}
static int acquire(void *ctx)
{ struct model *c = ctx; if (c->fail_acquire) return -5; assert(!c->acquired); c->acquired = true; c->acquires++; return 0; }
static int release(void *ctx)
{
    struct model *c = ctx;
    if (c->fail_release) return -5;
    assert(c->acquired); for (unsigned i = 0; i < 16; i++) assert(!c->bound[i]);
    c->acquired = false; c->releases++; return 0;
}
static int agp_alloc(void *ctx, uint32_t bytes, unsigned type, uint32_t *physical)
{
    struct model *c = ctx; assert(c->acquired);
    if (c->no_cursor && type == 2) return -12;
    if (type == 1 && !c->dcache) return -12; /* no optional local dcache */
    for (int key = 0; key < 16; key++) if (!c->key_live[key]) {
        c->key_type[key] = type; c->key_live[key] = true; c->key_bytes[key] = bytes; c->agp_allocs++;
        *physical = 0x1000000 + (uint32_t)key * 0x10000; return key;
    }
    return -12;
}
static int agp_free(void *ctx, int key)
{
    struct model *c = ctx;
    if (c->fail_free) return -5;
    assert(c->acquired && c->key_live[key] && !c->bound[key]); c->key_live[key] = false; c->agp_frees++; return 0;
}
static int bind(void *ctx, int key, uint32_t offset)
{
    struct model *c = ctx;
    if (c->fail_bind || (c->fail_dcache_bind && c->key_type[key] == 1) || (c->fail_cursor_bind && c->key_bytes[key] <= 16384)) return -5;
    assert(c->acquired && c->key_live[key] && !c->bound[key]);
    assert(offset <= APERTURE && c->key_bytes[key] <= APERTURE - offset);
    c->bound[key] = true; c->binds++; return 0;
}
static int unbind(void *ctx, int key)
{
    struct model *c = ctx;
    if (c->fail_unbind) return -5;
    assert(c->acquired && c->key_live[key] && c->bound[key]); c->bound[key] = false; c->unbinds++; return 0;
}
static void init(struct model *c)
{
    memset(c, 0, sizeof(*c)); c->fb = calloc(1, APERTURE); c->regs = calloc(1, REGS);
    assert(c->fb && c->regs); c->misc = 1; c->ar[0x10] = 1;
    c->cpp = 2; c->digest = 1469598103934665603ull;
}
static void fini(struct model *c)
{
    assert(c->live == 0 && !c->acquired && c->agp_allocs == c->agp_frees);
    for (unsigned i = 0; i < 3; i++) assert(c->maps[i] == c->unmaps[i]);
    free(c->fb); free(c->regs);
}
static struct xddx_services services(struct model *c)
{
    return (struct xddx_services){ .ctx = c, .map = map, .unmap = unmap,
        .reg_read = reg_read, .reg_write = reg_write, .port_in = vga_in, .port_out = vga_out,
        .alloc = allocate, .free = deallocate, .delay_us = delay, .now_us = now,
        .config_read = cfg, .host_config_read = host_cfg, .agp_info = agp_info,
        .agp_acquire = acquire, .agp_release = release, .agp_alloc = agp_alloc,
        .agp_free = agp_free, .agp_bind = bind, .agp_unbind = unbind };
}
#endif
