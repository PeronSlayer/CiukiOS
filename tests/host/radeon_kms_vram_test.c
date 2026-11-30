/* fx-r300 rounds 6-7: radeon2d's VRAM plan, hold and io window for the
 * R300/R4xx KMS module (src/kernel/drivers/video/radeon2d/kms_vram.c).
 * Round 7 (owner decision, D21/D22 replaced): the heap is everything but
 * radeon2d's part, no cap and no DDX texture share; the module's aperture
 * is the whole VRAM, mapped on demand in a boot-long io window.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/radeon2d/kms_vram.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MIB (1024u * 1024u)
#define KIB 1024u

static unsigned page(unsigned v) { return (v + 4095u) & ~4095u; }

/* Round 7 (D21/D22 replaced): the heap is all of VRAM after radeon2d's part
 * (and before its cursor page), no cap, no DDX texture share. */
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
    printf("  %s: %u MiB, %ux%ux%u, 2D part %u KiB (scanout of every listed mode %u KiB, current page x2 %u KiB) + "
           "cursor page; heap %u..%u KiB = %u KiB (minimum %u KiB: statics %u, back %u, depth %u)\n",
           name, vram / MIB, w, h, cpp * 8, p.reserved / KIB, page(scanout) / KIB, 2 * screen / KIB, p.first / KIB,
           p.end / KIB, (p.end - p.first) / KIB, p.minimum / KIB, p.statics / KIB, p.back / KIB, p.depth / KIB);
    CHECK(e == 0 && !p.refusal);
    CHECK(p.reserved == reserved && p.statics == statics && p.back == back && p.depth == depth && p.minimum == minimum);
    CHECK(p.first == reserved && p.end == vram - 4096u && p.rest == p.end - p.first - minimum);
    CHECK(!(p.first & 4095u) && !(p.end & 4095u));
}

static void sizing(void)
{
    printf("sizing (round 7: everything but radeon2d's part; Linux radeon_ttm_init/rv370_pcie_gart_init minimum):\n");
    /* boards of the baseline: 9550/9600 64 MiB, 9700/9800 128 MiB, X800 256 MiB */
    board("RV350 9600 64 MiB", 64 * MIB, 1024, 768, 4, 1280 * 1024 * 4);
    board("RV350 9550 64 MiB 16 bpp", 64 * MIB, 800, 600, 2, 1280 * 1024 * 2);
    board("R300 9700 128 MiB", 128 * MIB, 1024, 768, 4, 1600 * 1200 * 4);
    board("R420 X800 256 MiB", 256 * MIB, 1280, 1024, 4, 1600 * 1200 * 4);
    board("RV380 X300 64 MiB 640x480", 64 * MIB, 640, 480, 4, 1024 * 768 * 4);
    /* 13 MiB at 1024x768x32: the heap is what is left, just above the minimum */
    struct radeon_kms_vram_in in = {.vram = 13 * MIB, .scanout = page(1024 * 768 * 4), .cursor = 13 * MIB - 4096,
                                    .width = 1024, .height = 768, .pitch = 4096, .cpp = 4};
    struct radeon_kms_vram_plan p;
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.end == 13 * MIB - 4096 && p.rest < MIB);
    printf("  13 MiB at 1024x768x32: heap %u KiB, %u KiB beyond the minimum PASS\n", (p.end - p.first) / KIB,
           p.rest / KIB);
}

static void runs(void)
{
    /* live claims: a foreign claim in the middle splits the region; the
     * largest run wins, a claim at the 2D part's end moves the start */
    struct radeon_kms_vram_busy busy[] = {{0, 3 * MIB}, {20 * MIB, 21 * MIB}, {64 * MIB - 4096, 64 * MIB}};
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 4, .busy = busy, .busy_count = 3};
    struct radeon_kms_vram_plan p;
    /* runs [6, 20) and [21, 64 - 4K) MiB: the upper one is larger */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 21 * MIB && p.end == 64 * MIB - 4096);
    busy[1] = (struct radeon_kms_vram_busy){6 * MIB, 6 * MIB + 100};   /* unaligned: the whole page is lost */
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB + 4096 && p.end == 64 * MIB - 4096);
    /* the lease flip page claimed by fbdev ([page, 2 * page)): inside the 2D part already */
    busy[1] = (struct radeon_kms_vram_busy){3 * MIB, 6 * MIB};
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.reserved == 6 * MIB);
    /* two equal runs: the lower one */
    struct radeon_kms_vram_busy two[] = {{0, 6 * MIB}, {35 * MIB, 36 * MIB}, {65 * MIB, 128 * MIB}};
    in.vram = 128 * MIB;
    in.cursor = 0;
    in.busy = two;
    in.busy_count = 3;
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.end == 35 * MIB);
    in.vram = 64 * MIB;
    in.cursor = 64 * MIB - 4096;
    /* claims leaving only small runs: the largest that holds the minimum */
    struct radeon_kms_vram_busy many[] = {{0, 6 * MIB}, {14 * MIB, 15 * MIB}, {22 * MIB, 64 * MIB}};
    in.busy = many;
    in.busy_count = 3;
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 6 * MIB && p.end == 14 * MIB);
    many[1] = (struct radeon_kms_vram_busy){9 * MIB, 10 * MIB};
    many[2] = (struct radeon_kms_vram_busy){12 * MIB, 64 * MIB};
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room"));   /* no run holds 6.3 MiB */
    struct radeon_kms_vram_busy full[] = {{0, 64 * MIB}};
    in.busy = full;
    in.busy_count = 1;
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room") && !p.first && !p.end);
    printf("runs: a foreign claim splits the region (the largest run wins, the lower on a tie), an unaligned claim "
           "costs its page, fbdev's flip page stays 2D's, small runs hold the minimum, full VRAM refused PASS\n");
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
    in.vram = 8 * MIB;
    in.cursor = 8 * MIB - 4096;
    CHECK(radeon_kms_vram_plan(&in, &p) == -12 && !strcmp(p.refusal, "no_room"));         /* 8 MiB at 1024x768 */
    /* round 7: no D21 cap any more: 2048x2048x32 on 256 MiB plans */
    in.vram = 256 * MIB;
    in.cursor = 0;
    in.width = 2048;
    in.height = 2048;
    in.pitch = 8192;
    in.scanout = 16 * MIB;
    CHECK(radeon_kms_vram_plan(&in, &p) == 0 && p.first == 32 * MIB && p.end == 256 * MIB && p.minimum > 32 * MIB);
    unsigned big = (p.end - p.first) / MIB;
    CHECK(radeon_kms_vram_plan(NULL, &p) == -22);
    printf("refusals: 24 bpp, pitch, unaligned cursor, no room; no 32 MiB cap (2048x2048x32 on 256 MiB: heap %u MiB) "
           "PASS\n", big);
}

/* ---- take/give and the module's ioremaps over fake kernel ops ------------------------- */
static struct {
    unsigned claims, releases, maps, unmaps, live, busy_calls;
    int fail_claim, fail_map, release_error, truncated, no_wc, ignore_uncached;
    uint32_t claim_start, claim_end, map_phys, map_bytes;
    bool last_uncached;
    uintptr_t next;                                  /* the fake kernel's next free address */
    struct { void *at; uint32_t bytes; } maps_live[32];
} f;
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
    CHECK(h == 7 && g == 42 && f.live == 1 && f.maps == f.unmaps);   /* never released while mapped */
    f.releases++; f.live--;
    return f.release_error;
}
/* Round 8 (D24): the kernel's freeable ioremap, faked: a token address per
 * mapping (never dereferenced here), page runs plus a guard page, the
 * sub-page offset kept, every live mapping remembered for its iounmap. */
#define FAKE_IO_BASE 0x40000000u
static void *o_ioremap(void *c, uint32_t phys, uint32_t bytes, bool uncached, bool *wc)
{
    (void)c;
    if (f.fail_map) return NULL;
    uintptr_t at = FAKE_IO_BASE + f.next;
    f.next += ((phys & 4095u) + (uintptr_t)bytes + 4095u) / 4096u * 4096u + 4096u;
    f.maps++; f.map_phys = phys; f.map_bytes = bytes; f.last_uncached = uncached;
    *wc = (!uncached || f.ignore_uncached) && !f.no_wc;
    void *v = (void *)(at + (phys & 4095u));
    for (unsigned i = 0; i < 32; i++)
        if (!f.maps_live[i].at) { f.maps_live[i].at = v; f.maps_live[i].bytes = bytes; break; }
    return v;
}
static void o_iounmap(void *c, void *mapped, uint32_t bytes)
{
    (void)c;
    unsigned found = 0;
    for (unsigned i = 0; i < 32; i++)
        if (f.maps_live[i].at == mapped && f.maps_live[i].bytes == bytes) { f.maps_live[i].at = NULL; found++; break; }
    CHECK(found == 1);
    f.unmaps++;
}
static const struct radeon_kms_vram_ops ops = {NULL, o_busy, o_claim, o_release, o_ioremap, o_iounmap};

static void hold(void)
{
    const uint32_t phys = 0xd0000000u;
    struct radeon_kms_vram_hold h = {.handle = -1};
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 4};
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0 && h.held && h.vram == 64 * MIB);
    CHECK(f.maps == 0);   /* round 7: nothing mapped at take; round 8: nothing reserved either */
    CHECK(f.claim_start == phys + h.plan.first && f.claim_end == phys + h.plan.end && h.plan.first == 6 * MIB &&
          h.plan.end == 64 * MIB - 4096);
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -16);                  /* one hold at a time */
    CHECK(radeon_kms_vram_give(&h, &ops) == 0 && !h.held && f.releases == 1 && f.live == 0);
    CHECK(radeon_kms_vram_give(&h, &ops) == 0 && f.releases == 1);            /* idempotent */
    in.scanout = 10 * MIB;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0 && h.plan.first == 10 * MIB);
    CHECK(radeon_kms_vram_give(&h, &ops) == 0);
    in.scanout = 3 * MIB;
    /* refusals leave nothing held */
    f.fail_claim = 1;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -22 && !h.held && !strcmp(h.reason, "claim") && f.live == 0);
    f.fail_claim = 0;
    f.truncated = 1;
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == -16 && !strcmp(h.reason, "inventory") && f.live == 0);
    f.truncated = 0;
    /* a failed release still drops the hold (the claim is quarantined by the kernel op) */
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0);
    f.release_error = -5;
    CHECK(radeon_kms_vram_give(&h, &ops) == -5 && !h.held && !strcmp(h.reason, "release"));
    f.release_error = 0;
    /* ops without the kernel's ioremap: refused before anything is claimed */
    const struct radeon_kms_vram_ops no_io = {NULL, o_busy, o_claim, o_release, NULL, NULL};
    unsigned claims = f.claims;
    CHECK(radeon_kms_vram_take(&h, &no_io, &in, phys) == -22 && !h.held && f.claims == claims);
    printf("hold: claim only (nothing mapped or reserved at take: round 8, no io window), give releases, one hold at "
           "a time; claim/inventory refusals and ops without ioremap leave nothing held PASS\n");
}

/* The module's ioremaps (round 7; round 8, lead decision D24: each one the
 * kernel's freeable ioremap, no fixed window): the address of the requested
 * byte, WC unless uncached was asked, an object of any size the kernel
 * maps, refusals outside the aperture / for a weaker type / by the kernel,
 * 16 live mappings at most, give refused while mapped. */
static void io(void)
{
    const uint32_t phys = 0xd0000000u;
    struct radeon_kms_vram_hold h = {.handle = -1};
    struct radeon_kms_vram_in in = {.vram = 64 * MIB, .scanout = 3 * MIB, .cursor = 64 * MIB - 4096, .width = 1024,
                                    .height = 768, .pitch = 4096, .cpp = 4};
    memset(&f, 0, sizeof(f));
    bool wc = false;
    CHECK(radeon_kms_io_map(&h, &ops, 0, 4096, RADEON_KMS_IO_WC, &wc) == NULL);   /* no hold yet */
    CHECK(radeon_kms_vram_take(&h, &ops, &in, phys) == 0);
    /* the PCIE GART table (64 KiB at the heap's start), write-combined */
    char *a = radeon_kms_io_map(&h, &ops, h.plan.first, 64 * KIB, RADEON_KMS_IO_WC, &wc);
    CHECK(a == (char *)(uintptr_t)FAKE_IO_BASE && wc && f.map_phys == phys + h.plan.first && f.map_bytes == 64 * KIB &&
          !f.last_uncached && h.io.live == 1 && h.io.pages_live == 17);
    /* an unaligned range: the address of its first byte, uncached as asked */
    char *b = radeon_kms_io_map(&h, &ops, 40 * MIB + 100, 8192, RADEON_KMS_IO_UC, &wc);
    CHECK(b == (char *)(uintptr_t)(FAKE_IO_BASE + 17 * 4096 + 100) && !wc && f.last_uncached &&
          h.io.pages_live == 17 + 4);
    unsigned long long bus = 99;
    int applied = 99;
    CHECK(!radeon_kms_io_query(&h, a + 123, 4096, &bus, &applied) &&
          bus == (unsigned long long)phys + h.plan.first + 123 && applied == RADEON_KMS_IO_WC);
    CHECK(!radeon_kms_io_query(&h, b, 8192, &bus, &applied) &&
          bus == (unsigned long long)phys + 40 * MIB + 100 && applied == RADEON_KMS_IO_UC);
    bus = 99; applied = 99;
    CHECK(radeon_kms_io_query(&h, b + 8191, 2, &bus, &applied) == -22 && bus == 99 && applied == 99);
    CHECK(radeon_kms_io_query(&h, b + 8192, 1, &bus, &applied) == -22 && bus == 99 && applied == 99);
    CHECK(radeon_kms_io_query(&h, (void *)(UINTPTR_MAX - 1), 4, &bus, &applied) == -22 && bus == 99 && applied == 99);
    CHECK(radeon_kms_io_query(&h, b, 0, &bus, &applied) == -22 && bus == 99 && applied == 99);
    CHECK(radeon_kms_io_query(&h, b, 1, NULL, &applied) == -22 && applied == 99);
    CHECK(radeon_kms_io_query(&h, b, 1, &bus, NULL) == -22 && bus == 99);
    /* round 8: a 40 MiB object maps (no 32 MiB window any more), and goes */
    char *big = radeon_kms_io_map(&h, &ops, 8 * MIB, 40 * MIB, RADEON_KMS_IO_WC, &wc);
    CHECK(big && wc && h.io.live == 3 && h.io.pages_live == 21 + 10241 && h.io.peak_pages == 21 + 10241);
    radeon_kms_io_unmap(&h, &ops, big, 40 * MIB);
    CHECK(h.io.live == 2 && h.io.pages_live == 21 && f.unmaps == 1);
    /* outside the aperture: refused, the kernel never asked */
    unsigned maps = f.maps;
    CHECK(radeon_kms_io_map(&h, &ops, 64 * MIB - 4096, 8192, RADEON_KMS_IO_WC, &wc) == NULL && h.io.refusals == 2 &&
          f.maps == maps);   /* the first refusal was the map before the hold */
    /* an op that maps write-combined although uncached was asked: refused, unmapped */
    f.ignore_uncached = 1;
    CHECK(radeon_kms_io_map(&h, &ops, 12 * MIB, 4096, RADEON_KMS_IO_UC, &wc) == NULL && f.unmaps == 2 &&
          h.io.refusals == 3);
    f.ignore_uncached = 0;
    /* the kernel refuses (vmap region full, a conflicting alias): refused */
    f.fail_map = 1;
    CHECK(radeon_kms_io_map(&h, &ops, 12 * MIB, 4096, RADEON_KMS_IO_WC, &wc) == NULL && h.io.refusals == 4);
    f.fail_map = 0;
    /* give refused while mapped */
    CHECK(radeon_kms_vram_give(&h, &ops) == -16 && h.held && !strcmp(h.reason, "io_live"));
    radeon_kms_io_unmap(&h, &ops, a, 64 * KIB);
    radeon_kms_io_unmap(&h, &ops, b, 8192);
    radeon_kms_io_unmap(&h, &ops, b, 8192);   /* a second unmap of the same mapping: nothing */
    CHECK(h.io.live == 0 && h.io.pages_live == 0 && f.unmaps == 4);
    CHECK(radeon_kms_io_query(&h, a, 1, &bus, &applied) == -22 && bus == 99 && applied == 99);
    /* A WC request strengthened by the actual mapping service to UC must
     * be reported as UC. Query does not echo the request. */
    f.no_wc = 1;
    void *stronger = radeon_kms_io_map(&h, &ops, 8 * MIB + 17, 31, RADEON_KMS_IO_WC, &wc);
    CHECK(stronger && !wc && !f.last_uncached);
    CHECK(!radeon_kms_io_query(&h, stronger, 31, &bus, &applied) &&
          bus == (unsigned long long)phys + 8 * MIB + 17 && applied == RADEON_KMS_IO_UC);
    radeon_kms_io_unmap(&h, &ops, stronger, 31);
    f.no_wc = 0;
    /* the slot table: 16 live mappings at most (the layer's LDRM_MAX_IOMAPS) */
    void *many[17];
    unsigned mapped = 0;
    for (unsigned i = 0; i < 17; i++) {
        many[i] = radeon_kms_io_map(&h, &ops, 8 * MIB + i * 4096u, 4096, RADEON_KMS_IO_WC, &wc);
        mapped += many[i] != NULL;
    }
    CHECK(mapped == RADEON_KMS_IO_MAPS && !many[16]);
    for (unsigned i = 0; i < 16; i++) radeon_kms_io_unmap(&h, &ops, many[i], 4096);
    CHECK(h.io.live == 0 && f.maps == f.unmaps && radeon_kms_vram_give(&h, &ops) == 0 && f.live == 0);
    bus = 99; applied = 99;
    CHECK(radeon_kms_io_query(&h, stronger, 1, &bus, &applied) == -22 && bus == 99 && applied == 99);
    puts("retained VRAM map query: contained physical interval, actual WC/UC, WC-to-UC strengthening, overflow/crossing/stale refusal and unchanged failure outputs PASS");
    CHECK(radeon_kms_io_map(&h, &ops, 8 * MIB, 4096, RADEON_KMS_IO_WC, &wc) == NULL);   /* no hold any more */
    printf("io maps (round 8: the kernel's freeable ioremap, no window): the PCIE GART table WC, an unaligned UC "
           "range, a 40 MiB object mapped and given back, refusals outside the aperture / for a type weaker than "
           "asked / by the kernel, give refused while mapped, 16 live mappings at most, everything back after unmap "
           "(peak %u pages) PASS\n", h.io.peak_pages);
}

int main(void)
{
    sizing();
    runs();
    refusals();
    hold();
    io();
    if (failures) { fprintf(stderr, "radeon_kms_vram_test: %d failure(s)\n", failures); return 1; }
    printf("radeon_kms_vram_test: PASS\n");
    return 0;
}
