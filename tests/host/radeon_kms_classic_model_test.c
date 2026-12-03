/* SPDX-License-Identifier: GPL-2.0-only
 * Independent known geometry/colour and bad-packet tests for the host
 * classic pipeline. The fixture never invokes Mesa's packet producer. */
#include "radeon_kms_classic_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t framebuffer[8 * 8], texture[8 * 8];
static void *gpu(void *opaque, uint64_t address, size_t bytes)
{
    (void)opaque;
    if (address >= 0x1000 && address - 0x1000 + bytes <= sizeof(framebuffer))
        return (unsigned char *)framebuffer + (size_t)(address - 0x1000);
    if (address >= 0x2000 && address - 0x2000 + bytes <= sizeof(texture))
        return (unsigned char *)texture + (size_t)(address - 0x2000);
    return NULL;
}
static void configure(struct r1d *m, int r200)
{
    r1d_reset(m, r200); memset(framebuffer, 0x7a, sizeof(framebuffer));
    r1d_write(m, 0x1c3c, 6 << 10); r1d_write(m, 0x1c40, 0x1000);
    r1d_write(m, 0x1c48, 8); r1d_write(m, 0x1c44, 0x00070007);
    r1d_write(m, 0x1d84, 0xffffffff); r1d_write(m, 0x1c4c, 0x8000021e);
}
int main(void)
{
    struct r1d *m = r1d_create(); assert(m);
    const struct r3d_mem mem = {NULL, gpu};
    for (int r200 = 0; r200 < 2; r200++) {
        configure(m, r200);
        uint32_t p[] = {8, 0x00030034,
            0, 0, 0xffff0000, 0x41000000, 0, 0xff00ff00, 0, 0x41000000, 0xff0000ff};
        if (r200) {
            r1d_write(m, 0x2088, 1 << 11);
            assert(!r1d_packet(m, 0x35, p + 1, 10, &mem));
        } else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[1 * 8 + 1] == 0xff9f3030 && framebuffer[7 * 8 + 7] == 0x7a7a7a7a);
        unsigned pixels, errors; r1d_stats(m, &pixels, &errors); assert(pixels && !errors);
        configure(m, r200); p[1] |= 0x40; /* packed RGBA order swaps R/B */
        if (r200) {
            r1d_write(m, 0x2088, 1 << 11);
            assert(!r1d_packet(m, 0x35, p + 1, 10, &mem));
        } else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[1 * 8 + 1] == 0xff30309f);
        if (!r200) {
            configure(m, 0); p[1] &= ~0x40u;
            p[2] = p[3] = p[6] = p[8] = 0xbf800000; p[5] = p[9] = 0x3f800000;
            r1d_write(m, 0x1c4c, 0x8100021e);
            r1d_write(m, 0x1d98, 0x40800000); r1d_write(m, 0x1d9c, 0x40800000);
            r1d_write(m, 0x1da0, 0x40800000); r1d_write(m, 0x1da4, 0x40800000);
            assert(!r1d_packet(m, 0x29, p, 11, &mem) && framebuffer[1 * 8 + 1] == 0xff9f3030);
        }
        configure(m, r200);
        for (unsigned i = 0; i < 64; i++) texture[i] = 0xff000000u | (i * 197);
        r1d_write(m, 0x1c38, 0x10);
        r1d_write(m, r200 ? 0x2c04 : 0x1c58, 0x86);
        r1d_write(m, r200 ? 0x2c0c : 0x1d04, 0x00070007);
        r1d_write(m, r200 ? 0x2c10 : 0x1d08, 0);
        r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x2000);
        uint32_t rectangle[] = {0x80, 0x00030038,
            0, 0x41000000, 0, 0x3f800000,
            0x41000000, 0x41000000, 0x3f800000, 0x3f800000,
            0x41000000, 0, 0x3f800000, 0};
        if (r200) {
            r1d_write(m, 0x2088, 0); r1d_write(m, 0x208c, 2);
            assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem));
        } else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
        assert(!memcmp(framebuffer, texture, sizeof(texture)));
        assert(r1d_packet(m, 0x99, p, 1, &mem) < 0);
        r1d_stats(m, &pixels, &errors); assert(errors == 1);
        configure(m, r200);
        uint32_t short_array = 2;
        assert(r1d_packet(m, 0x2f, &short_array, 1, &mem) < 0);
    }
    r1d_destroy(m);
    puts("classic model: independent interpolated triangle and full nearest copy pixels, bad opcode/array refusal PASS");
    return 0;
}
