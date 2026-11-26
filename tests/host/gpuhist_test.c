/* SPDX-License-Identifier: MIT
 * The original Mesa emitter feeds an independent ViRGE setup-register model.
 * Model grammar: S3 databook 15.4.5.2 and 19.4, not a software Mesa fallback.
 * This exercises colour-only primitive recovery, not GL/WGL or real hardware. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../sdk/mesa-historical/probe.h"
#include "../../src/kernel/drivers/video/historical/s3v_verify.h"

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

int main(void)
{
    triangle();
    struct gpuhist_pair pairs[64];
    memset(pairs, 0xa5, sizeof(pairs));
    assert(gpuhist_trident_triangle(pairs, 64) == 0);
    const unsigned char *bytes = (const unsigned char *)pairs;
    for (unsigned i = 0; i < sizeof(pairs); ++i)
        assert(bytes[i] == 0xa5);
    puts("Trident normal upstream triangle emits zero writes: rendering gate OPEN (not qualified)");
    trident_debug();
    assert(gpuhist_trident_byte_transport(pairs, 64) == 2);
    assert(pairs[0].reg == 0x2127 && pairs[0].value == 0xcc && pairs[0].width == 8);
    assert(pairs[1].reg == 0x2124 && pairs[1].value == 1 && pairs[1].width == 8);
    assert(gpuhist_trident_byte_transport(pairs, 1) == -ENOSPC);
    assert(gpuhist_trident_byte_transport(NULL, 1) == -EINVAL);
    puts("Trident original byte MMIO helpers: copied width/value records and capacity refusal PASS");
    return 0;
}
