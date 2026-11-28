/* fx-gpuhist round 18: the ViRGE and Trident layout planners, swept over every mode and memory size,
 * checked against a page-ownership oracle and against the original DDX arithmetic. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_layout.h"
#include "trident_layout.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)

/* The original s3v_driver.c arithmetic (CARD32 wrap included). */
struct upstream { uint32_t back, depth, tex, cursor; };
static struct upstream original_s3v(unsigned vram, unsigned tex_size, unsigned buffer_size)
{
    struct upstream u;
    u.cursor = vram - 1024;
    u.tex = ((u.cursor - tex_size) + 0xfff) & ~(uint32_t)0xfff;
    u.depth = ((u.tex - buffer_size) + 0xfff) & ~(uint32_t)0xfff;
    u.back = ((u.depth - buffer_size) + 0xfff) & ~(uint32_t)0xfff;
    return u;
}

/* Page oracle: every page belongs to at most one of front, back, depth, texture, cursor. */
static unsigned char owner[1024];
static int claim(unsigned char id, uint64_t start, uint64_t bytes, unsigned vram)
{
    if (!bytes) return 0;
    if (start + bytes > vram) return -1;
    for (uint64_t p = start / 4096; p <= (start + bytes - 1) / 4096; ++p) {
        if (owner[p]) return -1;
        owner[p] = id;
    }
    return 0;
}

static void s3v_sweep(void)
{
    unsigned planned = 0, refused = 0, overlapping_original = 0;
    static const unsigned vrams[] = {0x200000u, 0x400000u};
    static const unsigned textures[] = {0, 65536, 253952, 655360, 1048576, 65537, 4095, 0x400000};
    for (unsigned v = 0; v < 2; ++v)
        for (unsigned w = 320; w <= 1024; w += 8)
            for (unsigned h = 200; h <= 1024; h += 24)
                for (unsigned t = 0; t < sizeof(textures) / sizeof(*textures); ++t) {
                    struct gpuhist_s3v_plan_request r = {vrams[v], w, h, w * 2, 2, textures[t]};
                    struct gpuhist_s3v_layout l = {0};
                    int e = gpuhist_s3v_layout_plan(&r, &l);
                    if (e) { CHECK(e == -28 || e == -22); ++refused; continue; }
                    ++planned;
                    unsigned buffer = gpuhist_s3v_layout_buffer_bytes(w * 2, h);
                    memset(owner, 0, sizeof owner);
                    CHECK(!((l.back | l.depth | l.texture | l.texture_bytes) & 4095u));
                    CHECK(!claim(1, 0, (uint64_t)w * 2 * h, vrams[v]));
                    CHECK(!claim(2, l.back, buffer, vrams[v]));
                    CHECK(!claim(3, l.depth, buffer, vrams[v]));
                    CHECK(!claim(4, l.texture, l.texture_bytes, vrams[v]));
                    CHECK(!claim(5, vrams[v] - 1024, 1024, vrams[v]));
                    /* the cursor's page is free of everything else: the heap ends before it */
                    CHECK(l.texture + l.texture_bytes <= ((vrams[v] - 1024) & ~4095u));
                    CHECK(l.texture_bytes >= GPUHIST_S3V_TEXTURE_MIN);
                    if (textures[t] >= GPUHIST_S3V_TEXTURE_MIN && textures[t] != 0x400000u)
                        CHECK(l.texture_bytes == (textures[t] & ~4095u));
                    /* the owner's validity rule (s3v_ddx.c layout_valid), restated */
                    unsigned vis = w * 2 * h, end = vrams[v] - 1024;
                    CHECK(l.back >= vis && l.depth >= l.back && l.depth - l.back >= buffer &&
                          l.texture >= l.depth && l.texture - l.depth >= buffer && l.texture <= end &&
                          l.texture_bytes <= end - l.texture);
                    /* every mode that fits is one the original arithmetic got wrong or right by luck: count
                     * the ones where the original overlaps */
                    if (!textures[t]) {
                        unsigned size = vrams[v] == 0x200000u ? 248 * 1024 : 640 * 1024;
                        struct upstream u = original_s3v(vrams[v], size, w * 2 * h);
                        if (u.tex + size > u.cursor || u.depth + w * 2 * h > u.tex || u.back + w * 2 * h > u.depth)
                            ++overlapping_original;
                    }
                }
    CHECK(planned > 1000);
    CHECK(refused > 1000);
    CHECK(overlapping_original > 100);            /* the original arithmetic is wrong for most modes */
    printf("s3v sweep: %u planned, %u refused, original overlaps in %u default-texture modes\n",
           planned, refused, overlapping_original);
}

static void s3v_known(void)
{
    /* the audit's example: 4 MiB, 800x600x16, default textures: the original gives back 0x18c000,
     * depth 0x276000, texture 0x360000 (back/depth overlap by 0x600, heap on the cursor) */
    struct upstream u = original_s3v(0x400000u, 640 * 1024, 800 * 600 * 2);
    CHECK(u.back == 0x18c000u && u.depth == 0x276000u && u.tex == 0x360000u);
    CHECK(u.depth - u.back < 800u * 600 * 2);                  /* overlap by 0x600... */
    CHECK(u.tex + 640u * 1024 > u.cursor);                       /* ...and the heap covers the cursor */
    struct gpuhist_s3v_plan_request r = {0x400000u, 800, 600, 1600, 2, 0};
    struct gpuhist_s3v_layout l;
    CHECK(!gpuhist_s3v_layout_plan(&r, &l));
    CHECK(gpuhist_s3v_layout_buffer_bytes(1600, 600) == 962560u);   /* 960000 rounded up to a page */
    CHECK(l.texture_bytes == 640u * 1024 && l.texture == 0x3ff000u - 640u * 1024);
    CHECK(l.depth == l.texture - 962560u && l.back == l.depth - 962560u);
    /* 1024x768x16 on 4 MiB: three buffers of 1.5 MiB do not fit */
    struct gpuhist_s3v_plan_request big = {0x400000u, 1024, 768, 2048, 2, 0};
    CHECK(gpuhist_s3v_layout_plan(&big, &l) == -28);
    /* refused facts */
    struct gpuhist_s3v_plan_request bad[] = {
        {0x300000u, 640, 480, 1280, 2, 0}, {0x400000u, 640, 480, 2560, 4, 0}, {0x400000u, 1280, 480, 2560, 2, 0},
        {0x400000u, 640, 480, 1000, 2, 0}, {0x400000u, 0, 480, 1280, 2, 0}, {0x400000u, 640, 480, 1284, 2, 0},
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i) CHECK(gpuhist_s3v_layout_plan(&bad[i], &l) == -22);
    CHECK(gpuhist_s3v_layout_plan(NULL, &l) == -22 && gpuhist_s3v_layout_plan(&r, NULL) == -22);
    /* an explicit heap that does not fit is refused, not shrunk; a default one is shrunk */
    struct gpuhist_s3v_plan_request small = {0x200000u, 640, 480, 1280, 2, 0};
    CHECK(!gpuhist_s3v_layout_plan(&small, &l));
    CHECK(l.texture_bytes < 248u * 1024 && l.texture_bytes >= GPUHIST_S3V_TEXTURE_MIN);
    small.texture_bytes = 248 * 1024;
    CHECK(gpuhist_s3v_layout_plan(&small, &l) == -28);
}

static void trident_sweep(void)
{
    unsigned planned = 0, refused = 0;
    static const unsigned vrams[] = {0x200000u, 0x400000u, 0x800000u};
    for (unsigned v = 0; v < 3; ++v)
        for (unsigned bpp = 16; bpp <= 32; bpp += 16)
            for (unsigned w = 320; w <= 2048; w += 32)
                for (unsigned h = 200; h <= 1536; h += 24) {
                    unsigned visible = w * bpp / 8 * h;
                    struct gpuhist_trident_plan_request r = {vrams[v], w, h, bpp, visible};
                    struct gpuhist_trident_layout l;
                    int e = gpuhist_trident_layout_plan(&r, &l);
                    uint64_t b = (uint64_t)w * bpp / 8 * h;
                    /* the original formulas, evaluated exactly */
                    int64_t back = (int64_t)vrams[v] - 2 * (int64_t)b - 4096, depth = (int64_t)vrams[v] - (int64_t)b - 4096;
                    if (e) { CHECK(e == -28); CHECK(back < (int64_t)visible); ++refused; continue; }
                    ++planned;
                    CHECK(l.back == back && l.depth == depth && l.buffer_bytes == b);
                    CHECK(l.back >= visible && l.depth - l.back == b && (uint64_t)l.depth + b == vrams[v] - 4096u);
                    CHECK(l.pitch == w * bpp / 8 && l.cpp == bpp / 8);
                }
    CHECK(planned > 100 && refused > 100);
    struct gpuhist_trident_layout l;
    struct gpuhist_trident_plan_request bad[] = {
        {4096, 640, 480, 16, 1}, {0x400000u, 640, 480, 24, 1}, {0x400000u, 0, 480, 16, 1}, {0x400000u, 640, 0, 16, 1},
        {0x400000u, 640, 480, 16, 0}, {0x20000000u, 640, 480, 16, 1}, {0x400000u, 640, 480, 16, 614400 + 1},
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i) CHECK(gpuhist_trident_layout_plan(&bad[i], &l) < 0);
    CHECK(gpuhist_trident_layout_plan(NULL, &l) == -22);
    printf("trident sweep: %u planned, %u refused\n", planned, refused);
}

int main(void)
{
    s3v_known();
    s3v_sweep();
    trident_sweep();
    puts(failures ? "FAIL" : "gpuhist_layout_test PASS");
    return failures != 0;
}
