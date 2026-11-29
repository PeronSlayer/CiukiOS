/* SPDX-License-Identifier: MIT
 * The original Mesa emitter feeds an independent ViRGE setup-register model.
 * Model grammar: S3 databook 15.4.5.2 and 19.4, not a software Mesa fallback.
 * This exercises colour-only primitive recovery, not GL/WGL or real hardware. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include "../../sdk/mesa-historical/trident_render.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../sdk/mesa-historical/probe.h"
#include "../../src/kernel/drivers/video/historical/s3v_verify.h"
#include "gpuhist_trident_model.h"

/* The primitive probe must never ask a host device or the obsolete DMA
 * allocator for anything. This unresolved dependency is a failing test stub. */
int drmDMA(int fd, void *request)
{
    (void)fd;
    (void)request;
    assert(!"unexpected obsolete DRM DMA call");
    return -EIO;
}

#include "gpuhist_s3v_model.h"

static void triangle(void)
{
    struct gpuhist_vertex vertices[3] = {
        {4, 4, 0xffff8040u}, {28, 4, 0xffff8040u}, {4, 28, 0xffff8040u}
    };
    uint32_t words[18], other[18], bad[18];
    assert(gpuhist_s3v_triangle(32, 32, vertices, words, 18) == 18);
    assert(gpuhist_s3v_verify_triangle(words, 18, 32, 32) == 0);
    memset(framebuffer, 0, sizeof(framebuffer));
    unsigned pixels = rasterize(words);
    assert(pixels == 300);
    assert(framebuffer[16][8] == 0xffff8040u);
    assert(framebuffer[31][31] == 0);
    assert(framebuffer[2][2] == 0);
    /* All six vertex permutations must cover the same triangle. */
    uint32_t reference[32][32];
    memcpy(reference, framebuffer, sizeof(reference));
    const unsigned permutations[6][3] = {
        {0,1,2}, {0,2,1}, {1,0,2}, {1,2,0}, {2,0,1}, {2,1,0}
    };
    for (unsigned i = 0; i < 6; ++i) {
        struct gpuhist_vertex v[3];
        for (unsigned j = 0; j < 3; ++j)
            v[j] = vertices[permutations[i][j]];
        assert(gpuhist_s3v_triangle(32, 32, v, other, 18) == 18);
        memset(framebuffer, 0, sizeof(framebuffer));
        assert(rasterize(other) == pixels);
        assert(memcmp(reference, framebuffer, sizeof(reference)) == 0);
    }
    /* Hostile packets must fail validation, with no output side effects. */
    memcpy(bad, words, sizeof(bad)); bad[0] ^= 1;
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    memcpy(bad, words, sizeof(bad)); bad[17] |= 0x08000000;
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    memcpy(bad, words, sizeof(bad)); bad[15] = 0x7fffffff;
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    memcpy(bad, words, sizeof(bad)); bad[14] = 0x7fffffff;
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    memcpy(bad, words, sizeof(bad)); bad[16] = 32;
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    memcpy(bad, words, sizeof(bad)); bad[7] = 1; /* depth not admitted */
    assert(gpuhist_s3v_verify_triangle(bad, 18, 32, 32) == -EINVAL);
    assert(gpuhist_s3v_verify_triangle(words, 17, 32, 32) == -EINVAL);
    assert(gpuhist_s3v_verify_triangle(words, 18, 0, 32) == -EINVAL);
    assert(gpuhist_s3v_verify_triangle(words, 18, 1025, 32) == -EINVAL);
    assert(gpuhist_s3v_verify_triangle(NULL, 18, 32, 32) == -EINVAL);
    /* Mutation coverage reaches signed extreme edge deltas and all packet
     * fields. Accepted packets must remain rasterizable inside the model;
     * validation itself never changes the kernel copy. */
    uint32_t seed = 0x53335631;
    for (unsigned i = 0; i < 10000; ++i) {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        memcpy(bad, words, sizeof(bad));
        bad[i % 18] = seed;
        uint32_t before[18];
        memcpy(before, bad, sizeof(before));
        int result = gpuhist_s3v_verify_triangle(bad, 18, 32, 32);
        assert(result == 0 || result == -EINVAL);
        assert(memcmp(before, bad, sizeof(before)) == 0);
        if (result == 0)
            (void)rasterize(bad);
    }
    vertices[0].x = NAN;
    assert(gpuhist_s3v_triangle(32, 32, vertices, bad, 18) == -EINVAL);
    vertices[0].x = -1;
    assert(gpuhist_s3v_triangle(32, 32, vertices, bad, 18) == -EINVAL);
    vertices[0].x = 4;
    assert(gpuhist_s3v_triangle(32, 32, vertices, bad, 17) == -EINVAL);
    /* Different colour vertices exercise negative fixed-point deltas. */
    vertices[0].argb = 0xffff0000; vertices[1].argb = 0xff00ff00;
    vertices[2].argb = 0xff0000ff;
    assert(gpuhist_s3v_triangle(32, 32, vertices, other, 18) == 18);
    memset(framebuffer, 0, sizeof(framebuffer));
    assert(rasterize(other) == pixels);
    assert(framebuffer[16][8] != reference[16][8]);
    printf("ViRGE upstream colour triangle: %u model pixels; permutations, colour deltas, 10000 packet mutations PASS\n", pixels);
}

struct debug_vertex {
    float x;
    float y;
    float z;
    uint32_t colour;
};

static float floating(uint32_t word)
{
    float value;
    memcpy(&value, &word, sizeof(value));
    assert(isfinite(value));
    return value;
}

static float edge(const struct debug_vertex *a, const struct debug_vertex *b,
                  float x, float y)
{
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

static unsigned debug_pixels(const struct debug_vertex vertices[3])
{
    unsigned pixels = 0;
    /* Decode the recorded FIFO, then sample interior pixels independently
     * with barycentric edges. No original Mesa software rasterizer is linked.
     * This deliberately models only the hardcoded upstream experiment. */
    for (unsigned y = 0; y < 600; ++y)
        for (unsigned x = 0; x < 800; ++x) {
            float a = edge(&vertices[0], &vertices[1], x + 0.5f, y + 0.5f);
            float b = edge(&vertices[1], &vertices[2], x + 0.5f, y + 0.5f);
            float c = edge(&vertices[2], &vertices[0], x + 0.5f, y + 0.5f);
            if ((a > 0 && b > 0 && c > 0) || (a < 0 && b < 0 && c < 0))
                ++pixels;
        }
    return pixels;
}

static void trident_debug(void)
{
    struct gpuhist_pair pairs[1024];
    int count = gpuhist_trident_debug_triangle(pairs, 1024);
    assert(count > 200 && count < 1024);
    struct debug_vertex vertices[4] = {{0}};
    unsigned n = 0, phase = 0;
    for (int i = 0; i < count; ++i) {
        assert(pairs[i].width == 32);
        unsigned reg = pairs[i].reg;
        if (reg < 0x2820 || reg > 0x282c)
            continue;
        assert(n < 4 && reg == 0x2820 + 4 * phase);
        if (phase == 0) vertices[n].x = floating(pairs[i].value);
        if (phase == 1) vertices[n].y = floating(pairs[i].value);
        if (phase == 2) vertices[n].z = floating(pairs[i].value);
        if (phase == 3) vertices[n++].colour = pairs[i].value;
        phase = (phase + 1) % 4;
    }
    assert(n == 4 && phase == 0);
    assert(vertices[0].x == 5 && vertices[0].y == 595);
    assert(vertices[1].x == 5 && vertices[1].y == 5);
    assert(vertices[2].x == 395 && vertices[2].y == 5);
    assert(vertices[3].x == 395 && vertices[3].y == 595);
    unsigned pixels = debug_pixels(vertices);
    assert(pixels > 110000 && pixels < 116000);
    assert(gpuhist_trident_debug_triangle(pairs, 1) == -ENOSPC);
    printf("Trident hardcoded upstream experiment: %u interior model pixels; copied FIFO, capacity failure PASS\n", pixels);
}

static void trident_application_packets(void)
{
    struct gpuhist_trident_target target = {
        .device = 0x9910, .width = 32, .height = 32, .pitch_pixels = 32,
        .cpp = 4, .depth_offset = 4096, .depth_pitch_pixels = 32,
        .framebuffer_bytes = 12288, .x2 = 32, .y2 = 32
    };
    struct gpuhist_trident_vertex v[3] = {
        {4, 4, .25f, 0xffff0000}, {28, 4, .5f, 0xff00ff00},
        {4, 28, .75f, 0xff0000ff}
    };
    struct gpuhist_pair packet[23], canary[23];
    assert(gpuhist_trident_xp_packet(&target, v, packet, 23) == 23);
    assert(packet[4].reg == 0x2c50 && packet[4].value == 0);
    assert(packet[5].reg == 0x2c54 && (packet[5].value & 65535) == 128);
    struct debug_vertex decoded[3];
    for (unsigned i = 0; i < 3; ++i) {
        unsigned start = 11 + i * 4;
        for (unsigned j = 0; j < 4; ++j) {
            assert(packet[start+j].reg == 0x2820 + j * 4);
            assert(packet[start+j].width == 32);
        }
        decoded[i] = (struct debug_vertex){floating(packet[start].value),
            floating(packet[start+1].value), floating(packet[start+2].value),
            packet[start+3].value};
        assert(decoded[i].colour == v[i].argb);
    }
    assert(debug_pixels(decoded) == 276);
    struct gpuhist_trident_model_vertex raster[3];
    for (unsigned i = 0; i < 3; ++i)
        raster[i] = (struct gpuhist_trident_model_vertex){decoded[i].x,
            decoded[i].y, decoded[i].colour};
    uint32_t pixels[32][32] = {{0}};
    assert(gpuhist_trident_raster(raster, pixels) == 276);
    assert(pixels[8][8] == 0xff9f3030 && !pixels[31][31]);
    memset(packet, 0xa5, sizeof(packet));
    memcpy(canary, packet, sizeof(packet));
    assert(gpuhist_trident_xp_packet(&target, v, packet, 22) == -ENOSPC);
    assert(!memcmp(packet, canary, sizeof(packet)));
    for (unsigned fault = 0; fault < 13; ++fault) {
        struct gpuhist_trident_target bad = target;
        struct gpuhist_trident_vertex input[3];
        memcpy(input, v, sizeof(input));
        switch (fault) {
        case 0: bad.device = 0x9880; break; /* Blade3D is not XP. */
        case 1: bad.cpp = 2; break;
        case 2: bad.width = 0; break;
        case 3: bad.pitch_pixels = 31; break;
        case 4: bad.depth_offset = 0; break; /* Overlapping surfaces. */
        case 5: bad.framebuffer_bytes = 12287; break;
        case 6: bad.offset = UINT32_MAX; break;
        case 7: bad.x1 = 1; break;
        case 8: input[2].x = NAN; break;
        case 9: input[1].y = INFINITY; break;
        case 10: input[0].z = -1; break;
        case 11: input[0].x = 33; break;
        case 12: bad.depth_pitch_pixels = UINT32_MAX; break;
        }
        assert(gpuhist_trident_xp_packet(&bad, input, packet, 23) < 0);
        assert(!memcmp(packet, canary, sizeof(packet)));
    }
    v[2] = v[1];
    assert(gpuhist_trident_xp_packet(&target, v, packet, 23) == 0);
    assert(!memcmp(packet, canary, sizeof(packet)));
    puts("CiukiOS XP application packet: 276 independent interior pixels, colours, extents, chip/format/clip/NaN/capacity refusal and degeneracy PASS");
}

static void trident_i1_packets(void)
{
    struct gpuhist_trident_target t = {
        .device = 0x8500, .width = 32, .height = 32, .pitch_pixels = 32,
        .cpp = 4, .framebuffer_bytes = 8192, .x2 = 32, .y2 = 32
    };
    struct gpuhist_trident_vertex v[3] = {
        {4, 4, .25f, 0xff7f0000}, {28, 4, .5f, 0xff007f00},
        {4, 28, .75f, 0xff00007f}
    };
    struct gpuhist_pair packet[15], canary[15];
    assert(gpuhist_trident_i1_packet(&t, v, packet, 15) == 15);
    /* VIA p.133 framebuffer decoder, then p.117 sequential colour/XY
     * decoder. The independent edge sampler must see the application tri. */
    assert(packet[0].reg == 0x21b8);
    assert((packet[0].value >> 29) == 2);
    assert(((packet[0].value >> 20) & 511) * 8 == 32);
    assert((packet[0].value & 0xfffff) * 8 == 0);
    assert(packet[3].reg == 0x2144 && !(packet[3].value & 0x07e00000));
    assert(packet[4].reg == 0x2130 && packet[4].value == ((1u << 28) | 8u)); /* colour, sub-pixel (round 2) */
    assert(packet[5].reg == 0x213c && (packet[5].value >> 30) == 1);
    assert(packet[5].value & (1u << 28)); /* A last primitive ends the draw. */
    struct debug_vertex decoded[3];
    for (unsigned i = 0; i < 3; ++i) {
        unsigned start = 6 + i * 3;
        for (unsigned j = 0; j < 3; ++j) {
            assert(packet[start+j].width == 32);
            assert(packet[start+j].reg == 0x2140 + (i * 3 + j) * 4);
        }
        decoded[i] = (struct debug_vertex){floating(packet[start+1].value),
            floating(packet[start+2].value), 0, packet[start].value};
        assert(decoded[i].colour == v[i].argb);
    }
    assert(debug_pixels(decoded) == 276);
    struct gpuhist_trident_model_vertex raster[3];
    for (unsigned i = 0; i < 3; ++i)
        raster[i] = (struct gpuhist_trident_model_vertex){decoded[i].x,
            decoded[i].y, decoded[i].colour};
    uint32_t pixels[32][32] = {{0}};
    assert(gpuhist_trident_raster(raster, pixels) == 276);
    assert(pixels[8][8] == 0xff4f1818 && !pixels[31][31]);
    /* The same vertex colours are ARGB input even with a 565 destination. */
    t.cpp = 2; t.framebuffer_bytes = 6144;
    assert(gpuhist_trident_i1_packet(&t, v, packet, 15) == 15);
    assert(packet[0].value >> 29 == 1);
    memset(packet, 0xa5, sizeof(packet)); memcpy(canary, packet, sizeof(packet));
    for (unsigned fault = 0; fault < 9; ++fault) {
        struct gpuhist_trident_target bad = t;
        struct gpuhist_trident_vertex input[3]; memcpy(input, v, sizeof(input));
        unsigned capacity = 15;
        switch (fault) {
        case 0: bad.device = 0x9910; break;
        case 1: bad.offset = 7; break;
        case 2: bad.pitch_pixels = 33; break;
        case 3: bad.framebuffer_bytes = 6143; break;
        case 4: bad.x2 = 33; break;
        case 5: bad.y1 = bad.y2; break;
        case 6: input[2].x = NAN; break;
        case 7: input[0].y = -1; break;
        case 8: capacity = 14; break;
        }
        assert(gpuhist_trident_i1_packet(&bad, input, packet, capacity) < 0);
        assert(!memcmp(packet, canary, sizeof(packet)));
    }
    /* fx-tridentxp round 3, lead decision 1: the VT8601A p.110 setup extent and
     * colour-delta limits are not a gate (Trident's Blade 3D ICD sends larger
     * triangles): a full colour swing and a 255-pixel extent are records. */
    struct gpuhist_trident_vertex steep[3]; memcpy(steep, v, sizeof(steep));
    steep[0].argb = 0xff800000; /* red delta 128 */
    assert(gpuhist_trident_i1_packet(&t, steep, packet, 15) == 15);
    struct gpuhist_trident_target large = t;
    large.width = large.height = large.pitch_pixels = large.x2 = large.y2 = 256;
    large.framebuffer_bytes = 256 * 256 * 2 + 4096;
    for (unsigned i = 0; i < 3; ++i) steep[i].argb = 0xff7f3f1f;
    steep[0].x = steep[0].y = 0;
    steep[1].x = 255; steep[1].y = 0;
    steep[2].x = 0; steep[2].y = 255;
    assert(gpuhist_trident_i1_packet(&large, steep, packet, 15) == 15);
    steep[1].x = 256.5f;                 /* outside the surface: still refused, the stream untouched */
    memcpy(packet, canary, sizeof(packet));
    assert(gpuhist_trident_i1_packet(&large, steep, packet, 15) == -EINVAL);
    assert(!memcmp(packet, canary, sizeof(packet)));
    puts("CiukiOS documented i1 sequential packet: 276 independent interior pixels, 565/8888 target, stream order and atomic malformed-input refusal PASS");
}

static void trident_cursor_boundaries(void)
{
    const unsigned chips[] = {0x8500, 0x8500, 0x9910};
    const unsigned formats[] = {2, 4, 4};
    const struct gpuhist_trident_vertex v[3] = {
        {4, 4, .25f, 0xff404040}, {28, 4, .5f, 0xff404040},
        {4, 28, .75f, 0xff404040}};
    for (unsigned i = 0; i < 3; ++i) {
        int (*encode)(const struct gpuhist_trident_target *,
                      const struct gpuhist_trident_vertex *,
                      struct gpuhist_pair *, unsigned) =
            i == 2 ? gpuhist_trident_xp_packet : gpuhist_trident_i1_packet;
        for (unsigned depth = 0; depth < (i == 2 ? 2u : 1u); ++depth) {
            struct gpuhist_trident_target t = {.device=chips[i], .cpp=formats[i],
                .width=32, .height=32, .pitch_pixels=32, .depth_pitch_pixels=32,
                .framebuffer_bytes=16384, .x2=32, .y2=32};
            /* End the selected surface exactly before the last page.
             * The other XP surface remains disjoint and safely below it. */
            if (depth) t.depth_offset = 8192;
            else { t.offset = 12288 - 1024 * formats[i]; t.depth_offset = 4096; }
            struct gpuhist_pair p[23], canary[23];
            assert(encode(&t, v, p, 23) == (i == 2 ? 23 : 15));
            memset(p, 0xa5, sizeof(p)); memcpy(canary, p, sizeof(p));
            for (unsigned fault = 0; fault < 9; ++fault) {
                struct gpuhist_trident_target bad = t;
                switch (fault) {
                case 0: --bad.framebuffer_bytes; break; /* one byte in tail */
                case 1: bad.framebuffer_bytes = 0; break;
                case 2: bad.framebuffer_bytes = 4095; break;
                case 3: bad.framebuffer_bytes = 4096; break;
                case 4: if (depth) bad.depth_offset += 16; else bad.offset += 16; break;
                case 5: if (depth) bad.depth_offset = 12288; else bad.offset = 12288; break;
                case 6: if (depth) bad.depth_offset = UINT32_MAX; else bad.offset = UINT32_MAX; break;
                case 7: if (depth) bad.depth_pitch_pixels = UINT32_MAX; else bad.pitch_pixels = UINT32_MAX; break;
                case 8: bad.height = UINT32_MAX; break;
                }
                assert(encode(&bad, v, p, 23) == -EINVAL);
                assert(!memcmp(p, canary, sizeof(p)));
            }
        }
    }
    puts("Trident client cursor reservation: i1 565/8888, XP colour/depth exact ends, crossings, small VRAM, overflow and unchanged output PASS");
}

int main(void)
{
    triangle();
    struct gpuhist_pair pairs[64];
    memset(pairs, 0xa5, sizeof(pairs));
    assert(gpuhist_trident_triangle(pairs, 64) == -EOPNOTSUPP);
    const unsigned char *bytes = (const unsigned char *)pairs;
    for (unsigned i = 0; i < sizeof(pairs); ++i)
        assert(bytes[i] == 0xa5);
    puts("Trident application callback refuses missing context without output PASS");
    trident_application_packets();
    trident_i1_packets();
    trident_cursor_boundaries();
    trident_debug();
    assert(gpuhist_trident_byte_transport(pairs, 64) == 2);
    assert(pairs[0].reg == 0x2127 && pairs[0].value == 0xcc && pairs[0].width == 8);
    assert(pairs[1].reg == 0x2124 && pairs[1].value == 1 && pairs[1].width == 8);
    assert(gpuhist_trident_byte_transport(pairs, 1) == -ENOSPC);
    assert(gpuhist_trident_byte_transport(NULL, 1) == -EINVAL);
    puts("Trident original byte MMIO helpers: copied width/value records and capacity refusal PASS");
    return 0;
}
