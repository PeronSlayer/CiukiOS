/* SPDX-License-Identifier: GPL-2.0-only
 * Independent known geometry/colour and bad-packet tests for the host
 * classic pipeline. The fixture never invokes Mesa's packet producer. */
#include "radeon_kms_classic_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t framebuffer[8192], texture[8192];
static void *gpu(void *opaque, uint64_t address, size_t bytes)
{
    (void)opaque;
    if (address >= 0x100000 && address - 0x100000 + bytes <= sizeof(framebuffer))
        return (unsigned char *)framebuffer + (size_t)(address - 0x100000);
    if (address >= 0x200000 && address - 0x200000 + bytes <= sizeof(texture))
        return (unsigned char *)texture + (size_t)(address - 0x200000);
    return NULL;
}
static void configure(struct r1d *m, int r200)
{
    r1d_reset(m, r200); memset(framebuffer, 0x7a, sizeof(framebuffer));
    r1d_write(m, 0x1c3c, 6 << 10); r1d_write(m, 0x1c40, 0x100000);
    r1d_write(m, 0x1c48, 8); r1d_write(m, 0x1c44, 0x00070007);
    r1d_write(m, 0x1d84, 0xffffffff); r1d_write(m, 0x1c4c, 0x8000021e);
}
static void surface_addresses(void)
{
    /* Manually expanded XOR address bits, including macro row/bank flips.
     * Expected addresses are not obtained from the imported helper. */
    static const unsigned samples[][5] = {
        /* x, y, linear, macro, macro+micro (pitch 512, cpp 4) */
        {0, 0, 0, 0, 0}, {1, 0, 4, 4, 4}, {16, 0, 64, 128, 768},
        {32, 0, 128, 768, 3072}, {64, 0, 256, 3072, 4096},
        {0, 1, 512, 64, 16}, {0, 2, 1024, 256, 64},
        {0, 4, 2048, 1152, 256}, {0, 8, 4096, 4608, 1152},
        {0, 16, 8192, 8192, 8704}
    };
    for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        const unsigned *s = samples[i];
        assert(r1d_surface_offset(4, 512, 0, 0, 0, s[0], s[1]) == s[2]);
        assert(r1d_surface_offset(4, 512, 1, 0, 0, s[0], s[1]) == s[3]);
        assert(r1d_surface_offset(4, 512, 3, 0, 1, s[0], s[1]) == s[4]);
    }
    for (unsigned flags = 0; flags < 4; flags++) {
        unsigned char seen[8192] = {0};
        for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < 128; x++) {
            int64_t at = r1d_surface_offset(4, 512, flags, 0, 0, x, y);
            assert(at >= 0 && at < 32768 && !(at & 3) && !seen[at / 4]++);
        }
    }
    /* Two-byte pixels: each low X bit must select a distinct halfword.
     * Independent golden addresses include both previously colliding pairs,
     * both bank XORs and row/tile boundaries (pitch 256). */
    static const unsigned halfwords[][4] = {
        /* x, y, macro, macro+micro */
        {0, 0, 0, 0}, {1, 0, 2, 2}, {4, 0, 8, 8}, {8, 0, 16, 32},
        {15, 0, 30, 46}, {16, 0, 32, 128}, {31, 0, 62, 174},
        {32, 0, 128, 768}, {64, 0, 768, 3072},
        {0, 1, 64, 16}, {0, 2, 256, 64}, {0, 4, 1152, 256},
        {0, 8, 2560, 1152}, {0, 16, 4096, 4608}
    };
    for (unsigned i = 0; i < sizeof(halfwords) / sizeof(halfwords[0]); i++) {
        const unsigned *s = halfwords[i];
        assert(r1d_surface_offset(2, 256, 1, 0, 0, s[0], s[1]) == s[2]);
        assert(r1d_surface_offset(2, 256, 3, 0, 0, s[0], s[1]) == s[3]);
    }
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned pitch = 256; pitch <= 2048; pitch *= 2)
            for (unsigned flags = 0; flags < 4; flags++)
                for (unsigned depth = 0; depth < 2; depth++)
                    for (unsigned r200 = 0; r200 < 2; r200++) {
                        unsigned char seen[131072] = {0};
                        for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < pitch / cpp; x++) {
                            int64_t at = r1d_surface_offset(cpp, pitch, flags, depth, r200, x, y);
                            assert(at >= 0 && at + cpp <= pitch * 64 && !(at % cpp));
                            for (unsigned byte = 0; byte < cpp; byte++) {
                                if (seen[at + byte]) fprintf(stderr, "alias cpp=%u pitch=%u flags=%u depth=%u r200=%u x=%u y=%u at=%lld\n",
                                    cpp, pitch, flags, depth, r200, x, y, (long long)at);
                                assert(!seen[at + byte]++);
                            }
                        }
                    }
    assert(r1d_surface_offset(4, 512, 3, 1, 1, 1, 1) == 12);
    assert(r1d_surface_offset(2, 512, 3, 1, 1, 1, 1) == 6);
    assert(r1d_surface_offset(2, 256, 3, 1, 1, 64, 0) == 2048);
    assert(r1d_surface_offset(2, 256, 3, 1, 1, 0, 16) == 6144);
    assert(r1d_surface_offset(2, 512, 3, 1, 1, 0, 16) == 10240);
    /* Odd numbers of 128-byte depth tiles take the other bank-parity
     * branch. Check those independently of the DDX's 256-byte alignment. */
    assert(r1d_surface_offset(2, 128, 3, 1, 1, 0, 16) == 2048);
    assert(r1d_surface_offset(2, 128, 3, 1, 1, 0, 32) == 4096);
    assert(r1d_surface_offset(2, 384, 3, 1, 1, 0, 16) == 6144);
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned pitch = 128; pitch < 1024; pitch += 256) {
            unsigned char seen[65536] = {0};
            for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < pitch / cpp; x++) {
                int64_t at = r1d_surface_offset(cpp, pitch, 3, 1, 1, x, y);
                assert(at >= 0 && at + cpp <= pitch * 64 && !(at % cpp));
                for (unsigned byte = 0; byte < cpp; byte++) assert(!seen[at + byte]++);
            }
        }
    assert(r1d_surface_offset(4, 511, 1, 0, 0, 0, 0) < 0);
    assert(r1d_surface_offset(4, 512, 1, 0, 0, 128, 0) < 0);
}
int main(void)
{
    surface_addresses();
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
        configure(m, r200); r1d_write(m, 0x1c48, 64 | (1u << 16));
        if (r200) { r1d_write(m, 0x2088, 1 << 11); assert(!r1d_packet(m, 0x35, p + 1, 10, &mem)); }
        else assert(!r1d_packet(m, 0x29, p, 11, &mem));
        assert(framebuffer[17] == 0xff9f3030 && framebuffer[9] == 0x7a7a7a7a);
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
        r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x200000);
        uint32_t rectangle[] = {0x80, 0x00030038,
            0, 0x41000000, 0, 0x3f800000,
            0x41000000, 0x41000000, 0x3f800000, 0x3f800000,
            0x41000000, 0, 0x3f800000, 0};
        if (r200) {
            r1d_write(m, 0x2088, 0); r1d_write(m, 0x208c, 2);
            assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem));
        } else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
        assert(!memcmp(framebuffer, texture, 64 * 4));
        r1d_stats(m, &pixels, &errors); assert(pixels == 64 && !errors); /* shared edge once */
        /* Raw macro-tiled source, known row offsets; linear destination. */
        static const unsigned rows[] = {0, 64, 256, 320, 1152, 1216, 1408, 1472};
        uint32_t expected[64];
        for (unsigned i = 0; i < 64; i++) expected[i] = 0xff000000u | (i * 197);
        memset(texture, 0x6b, sizeof(texture));
        for (unsigned y = 0; y < 8; y++) memcpy((unsigned char *)texture + rows[y], expected + y * 8, 32);
        r1d_write(m, r200 ? 0x2c10 : 0x1d08, 224);
        r1d_write(m, r200 ? 0x2d00 : 0x1c5c, 0x200004);
        if (r200) assert(!r1d_packet(m, 0x35, rectangle + 1, 13, &mem));
        else assert(!r1d_packet(m, 0x29, rectangle, 14, &mem));
        assert(!memcmp(framebuffer, expected, sizeof(expected)));
        assert(r1d_packet(m, 0x99, p, 1, &mem) < 0);
        r1d_stats(m, &pixels, &errors); assert(errors == 1);
        configure(m, r200);
        uint32_t short_array = 2;
        assert(r1d_packet(m, 0x2f, &short_array, 1, &mem) < 0);
    }
    r1d_destroy(m);
    puts("classic model: 16/32-bit raw tiling and depth byte bijection, golden bank flips, tiled render/texture copy, shared edge once, bad packet refusal PASS");
    return 0;
}
