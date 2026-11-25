/* fx-r300 round 6 (directive item 1): radeon2d's VRAM plan and hold for the
 * R300/R4xx KMS module (src/kernel/drivers/video/radeon2d/kms_vram.c),
 * against the sizes the ati 6.14.6 DDX and the Linux v6.1.100 radeon module
 * give the same board (kms_vram.h cites the lines). The DDX's texture
 * sizing is restated here literally (radeon_exa.c 819-835 with RADEONLog2's
 * portable loop, radeon_exa.c 78-91) as the reference.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/radeon2d/kms_vram.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MIB (1024u * 1024u)
#define KIB 1024u

/* radeon_exa.c 78-91 (the non-x86 branch) and 819-835 */
static int ddx_log2(int val)
{
    int bits;
    for (bits = 0; val != 0; val >>= 1, ++bits)
        ;
    return bits - 1;
}
static unsigned ddx_textures(unsigned memory_left, int percent)
{
    int texture_size = percent;
    texture_size *= (int)memory_left / 100;
    int l = ddx_log2(texture_size / 64);
    if (l < 16) l = 16;
    texture_size = (texture_size >> l) << l;
    return texture_size >= 512 * 1024 ? (unsigned)texture_size : 0;
}
static unsigned page(unsigned v) { return (v + 4095u) & ~4095u; }

static void board(const char *name, unsigned vram, unsigned w, unsigned h, unsigned cpp, unsigned scanout)
{
    struct radeon_kms_vram_in in = {.vram = vram, .scanout = page(scanout), .cursor = vram - 4096u, .width = w,
                                    .height = h, .pitch = w * cpp, .cpp = cpp};
    struct radeon_kms_vram_plan p;
    int e = radeon_kms_vram_plan(&in, &p);
    unsigned screen = w * cpp * h;
    unsigned reserved = page(scanout > 2 * screen ? scanout : 2 * screen);
    unsigned statics = 256 * KIB + 64 * KIB;                       /* stolen VGA + 64 MiB GART table */
    unsigned back = page(screen);
    unsigned depth = page(((h + 15) / 16 * 16) * ((w + 31) / 32 * 32) * cpp);
    unsigned minimum = statics + back + depth;
    unsigned run = vram - 4096u - reserved;
    unsigned tex = ddx_textures(run - minimum, 50);
    unsigned want = minimum + tex > RADEON_KMS_HEAP_MAX ? RADEON_KMS_HEAP_MAX : minimum + tex;
    printf("  %s: %u MiB, %ux%ux%u, 2D part %u KiB (scanout of every listed mode %u KiB, current page x2 %u KiB); "
           "statics %u KiB, back %u KiB, depth %u KiB, DDX textures %u KiB -> heap %u..%u KiB (%u KiB%s)\n",
           name, vram / MIB, w, h, cpp * 8, p.reserved / KIB, page(scanout) / KIB, 2 * screen / KIB, p.statics / KIB,
           p.back / KIB, p.depth / KIB, tex / KIB, p.first / KIB, p.end / KIB, (p.end - p.first) / KIB,
           want == RADEON_KMS_HEAP_MAX ? ", D21 cap" : "");
    CHECK(e == 0 && !p.refusal);
    CHECK(p.reserved == reserved && p.statics == statics && p.back == back && p.depth == depth && p.minimum == minimum);
    CHECK(p.first == reserved && p.end - p.first == want && p.end <= vram - 4096u);
    CHECK(!(p.first & 4095u) && !(p.end & 4095u));
    CHECK(p.textures == want - minimum);
    if (minimum + tex <= RADEON_KMS_HEAP_MAX) CHECK(p.textures == tex);
}

static void sizing(void)
{
    printf("sizing (ati 6.14.6 RADEONSetupMemEXA with DRI, Linux radeon_ttm_init/rv370_pcie_gart_init):\n");
    /* boards of the baseline: 9550/9600 64 MiB, 9700/9800 128 MiB, X800 256 MiB */
    board("RV350 9600 64 MiB", 64 * MIB, 1024, 768, 4, 1280 * 1024 * 4);
    board("RV350 9550 64 MiB 16 bpp", 64 * MIB, 800, 600, 2, 1280 * 1024 * 2);
    board("R300 9700 128 MiB", 128 * MIB, 1024, 768, 4, 1600 * 1200 * 4);
    board("R420 X800 256 MiB", 256 * MIB, 1280, 1024, 4, 1600 * 1200 * 4);
    board("RV380 X300 64 MiB 640x480", 64 * MIB, 640, 480, 4, 1024 * 768 * 4);
    /* VRAM so tight that the DDX gives the textures less than its 512 KiB
     * minimum (a synthetic 13 MiB at 1024x768x32): no VRAM textures (GTT),
     * the heap is the minimum */
    {
        struct radeon_kms_vram_in in = {.vram = 13 * MIB, .scanout = page(1024 * 768 * 4), .cursor = 13 * MIB - 4096,
                                        .width = 1024, .height = 768, .pitch = 4096, .cpp = 4};
        struct radeon_kms_vram_plan p;
        CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.textures == 0 && p.end - p.first == p.minimum);
        CHECK(ddx_textures(13 * MIB - 4096 - 6 * MIB - p.minimum, 50) == 0);
        printf("  13 MiB at 1024x768x32: heap %u KiB = the minimum (the DDX's textures under 512 KiB: none) PASS\n",
               (p.end - p.first) / KIB);
    }
    /* texture rounding: the DDX's literal formula for many remainders */
    unsigned mismatches = 0;
    for (unsigned rest = 0; rest < 200 * MIB; rest += 4093 * 37) {
        struct radeon_kms_vram_in in = {.vram = 256 * MIB, .scanout = 0, .cursor = 0, .width = 64, .height = 16,
                                        .pitch = 256, .cpp = 4};
        /* run = minimum + rest: vram chosen so the only run is that size */
        struct radeon_kms_vram_plan probe;
        radeon_kms_vram_plan(&in, &probe);
        in.vram = page(probe.reserved + probe.minimum + rest + 4095);
        in.vram = in.vram & ~4095u;
        struct radeon_kms_vram_plan p;
        if (radeon_kms_vram_plan(&in, &p)) { mismatches++; continue; }
        unsigned run = in.vram - p.reserved;
        unsigned want = ddx_textures(run - p.minimum, 50);
        if (p.minimum + want <= RADEON_KMS_HEAP_MAX && p.textures != want) mismatches++;
    }
    CHECK(mismatches == 0);
    printf("  texture heap = radeon_exa.c 819-835 (FBTexPercent 50, 64 regions, >= 2^16, >= 512 KiB) for every "
           "sampled remainder: %u mismatches PASS\n", mismatches);
}

static void runs(void)
{
    /* live claims: a foreign claim in the middle splits the region; the
     * largest DDX heap wins, a claim at the 2D part's end moves the start */
    struct radeon_kms_vram_busy busy[] = {{0, 3 * MIB}, {20 * MIB, 21 * MIB}, {64 * MIB - 4096, 64 * MIB}};
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 4, .busy = busy, .busy_count = 3};
    struct radeon_kms_vram_plan p;
    /* runs [6, 20) and [21, 64 - 4K) MiB: the upper one's DDX heap is larger */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 21 * MIB &&
          p.end - p.first == p.minimum + ddx_textures(64 * MIB - 4096 - 21 * MIB - p.minimum, 50));
    busy[1] = (struct radeon_kms_vram_busy){6 * MIB, 6 * MIB + 100};   /* unaligned: the whole page is lost */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB + 4096);
    /* the lease flip page claimed by fbdev ([page, 2 * page)): inside the 2D part already */
    busy[1] = (struct radeon_kms_vram_busy){3 * MIB, 6 * MIB};
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.reserved == 6 * MIB);
    /* claims leaving only small runs: the largest that holds the minimum */
    struct radeon_kms_vram_busy many[] = {{0, 6 * MIB}, {14 * MIB, 15 * MIB}, {22 * MIB, 64 * MIB}};
    in.busy = many;
    in.busy_count = 3;
    /* [6, 14) MiB: minimum + 832 KiB of textures; [15, 22): minimum only */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.end <= 14 * MIB &&
          p.end - p.first == p.minimum + ddx_textures(8 * MIB - p.minimum, 50) && p.textures);
    many[1] = (struct radeon_kms_vram_busy){9 * MIB, 10 * MIB};
    many[2] = (struct radeon_kms_vram_busy){12 * MIB, 64 * MIB};
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room"));   /* no run holds 6.3 MiB */
    struct radeon_kms_vram_busy full[] = {{0, 64 * MIB}};
    in.busy = full;
    in.busy_count = 1;
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room") && !p.first && !p.end);
    printf("runs: a foreign claim splits the region (largest DDX heap wins), an unaligned claim costs its page, "
           "fbdev's flip page stays 2D's, small runs hold the minimum, full VRAM refused PASS\n");
}

static void refusals(void)
{
    struct radeon_kms_vram_plan p;
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 3};
    CHECK(radeon_kms_vram_plan(&in, &p) == -22 && !strcmp(p.refusal, "layout"));          /* 24 bpp */
    in.cpp = 4;
    in.pitch = 1024;
    CHECK(radeon_kms_vram_plan(&in, &p) == -22 && !strcmp(p.refusal, "layout"));          /* pitch < width */
    in.pitch = 4096;
    in.cursor = 64 * MIB - 100;
    CHECK(radeon_kms_vram_plan(&in, &p) == -22 && !strcmp(p.refusal, "layout"));          /* unaligned cursor */
    in.cursor = 64 * MIB - 4096;
    in.vram = 8 * MIB;
    in.cursor = 8 * MIB - 4096;
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room"));         /* 8 MiB at 1024x768 */
    in.vram = 256 * MIB;
    in.cursor = 0;
    in.width = 2048;
    in.height = 2048;
    in.pitch = 8192;
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "heap_cap"));        /* back + depth > D21 */
    in.width = 1024;
    in.height = 768;
    in.pitch = 4096;
    in.window_max = 14 * MIB;   /* a window reserved for a smaller heap earlier */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.end == 14 * MIB && p.first == 6 * MIB && p.end - p.first >= p.minimum);
    in.window_max = 12 * MIB;   /* 6 MiB after the 2D part: below the minimum */
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "window"));
    CHECK(radeon_kms_vram_plan(NULL, &p) == -22);
    printf("refusals: 24 bpp, pitch, unaligned cursor, no room, the D21 cap, a window too short; a reused window "
           "bounds the heap PASS\n");
}

/* ---- take/give over fake kernel ops ------------------------------------------- */
static struct {
    unsigned reserves, claims, releases, maps, revokes, live, busy_calls;
    int fail_claim, fail_map, map_elsewhere, release_error, truncated;
    uint32_t claim_start, claim_end, map_phys, map_bytes;
    char *map_at;
    unsigned char window[1];
} f;
static unsigned char vram_window[96 * MIB / 4096];   /* the reserved range, as a token address space */
static unsigned o_busy(void *c, uint32_t phys, uint32_t vram, struct radeon_kms_vram_busy *out, unsigned max)
{
    (void)c; (void)phys; (void)vram;
    f.busy_calls++;
    if (f.truncated) return max + 1;
    out[0] = (struct radeon_kms_vram_busy){0, 3 * MIB};   /* fbdev's scanout lease */
    return 1;
}
static int o_claim(void *c, uint32_t start, uint32_t end, int *h, uint32_t *g)
{
    (void)c;
    if (f.fail_claim) return -22;
    f.claims++; f.live++; f.claim_start = start; f.claim_end = end;
    *h = 7; *g = 42;
    return 0;
}
static int o_release(void *c, int h, uint32_t g)
{
    (void)c;
    CHECK(h == 7 && g == 42 && f.live == 1 && f.maps == f.revokes);   /* never released while mapped */
    f.releases++; f.live--;
    return f.release_error;
}
static void *o_reserve(void *c, uint32_t bytes) { (void)c; (void)bytes; f.reserves++; return vram_window; }
static void *o_map(void *c, void *window, uint32_t capacity, uint32_t phys, uint32_t bytes, bool *wc)
{
    (void)c; (void)capacity;
    if (f.fail_map) return NULL;
    f.maps++; f.map_phys = phys; f.map_bytes = bytes; f.map_at = window;
    *wc = true;
    return f.map_elsewhere ? (char *)window + 4096 : window;
}
static void o_revoke(void *c, void *mapped, uint32_t bytes) { (void)c; (void)mapped; (void)bytes; f.revokes++; }
static const struct radeon_kms_vram_ops ops = {NULL, o_busy, o_claim, o_release, o_reserve, o_map, o_revoke};

static void hold(void)
{
    const uint32_t phys = 0xd0000000u;
    struct radeon_kms_vram_hold h = {.handle = -1};
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 4};
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0 && h.held && h.wc);
    CHECK(f.reserves == 1 && h.window == vram_window && h.capacity == h.plan.end);
    CHECK(f.claim_start == phys + h.plan.first && f.claim_end == phys + h.plan.end);
    CHECK(f.map_at == (char *)vram_window + h.plan.first && f.map_phys == phys + h.plan.first &&
          f.map_bytes == h.plan.end - h.plan.first);
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -16);                  /* one hold at a time */
    CHECK(radeon_kms_vram_give(&h, &ops) == 0 && !h.held && f.revokes == 1 && f.releases == 1 && f.live == 0);
    CHECK(radeon_kms_vram_give(&h, &ops) == 0 && f.releases == 1);            /* idempotent */
    /* the window is the boot's: a second hold reuses it; a mode with a
     * bigger 2D part fits the heap into it */
    in.scanout = 5 * MIB;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0 && f.reserves == 1 && h.plan.end <= h.capacity);
    CHECK(radeon_kms_vram_give(&h, &ops) == 0);
    in.scanout = 3 * MIB;
    /* refusals leave nothing held */
    f.fail_claim = 1;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -22 && !h.held && !strcmp(h.reason, "claim") && f.live == 0);
    f.fail_claim = 0;
    f.fail_map = 1;
    unsigned rel = f.releases;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -12 && !h.held && !strcmp(h.reason, "mapping") &&
          f.releases == rel + 1 && f.live == 0);
    f.fail_map = 0;
    f.map_elsewhere = 1;
    unsigned rev = f.revokes;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -12 && f.revokes == rev + 1 && f.live == 0);
    f.map_elsewhere = 0;
    f.maps = f.revokes;   /* the stray mapping above was revoked */
    f.truncated = 1;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -16 && !strcmp(h.reason, "inventory") && f.live == 0);
    f.truncated = 0;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys + 0x1000000u) == -22 && !strcmp(h.reason, "window_moved"));
    /* a failed release still drops the hold (the claim is quarantined by the kernel op) */
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0);
    f.release_error = -5;
    CHECK(radeon_kms_vram_give(&h, &ops) == -5 && !h.held && !strcmp(h.reason, "release"));
    f.release_error = 0;
    printf("hold: reserve once per boot, claim then map, give unmaps before releasing, one hold at a time; "
           "claim/mapping/inventory refusals and a moved BAR leave nothing held PASS\n");
}

int main(void)
{
    sizing();
    runs();
    refusals();
    hold();
    if (failures) { fprintf(stderr, "radeon_kms_vram_test: %d failure(s)\n", failures); return 1; }
    printf("radeon_kms_vram_test: PASS\n");
    return 0;
}
