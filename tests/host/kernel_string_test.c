/* fx-q3io round 2: the i686 kernel memcpy/memmove/memset (src/kernel/lib/
 * string.c, string instructions) against the byte loops they replace, built
 * for i386 (-m32) so the kernel's own code runs. Every alignment 0..7 of
 * source and destination, every size 0..300, 64 KiB and 1 MiB, guard bytes
 * on both sides, memmove in both overlap directions, memcpy's overlapping
 * cases (identical to the former ascending byte loop), the return value, and
 * DF clear after every call. --bench adds a host micro-benchmark.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if !defined(__i386__)
#error "build with -m32: this test runs the kernel's i686 string instructions"
#endif
#define memcpy kernel_memcpy
#define memmove kernel_memmove
#define memset kernel_memset
#define memcmp kernel_memcmp
#define strlen kernel_strlen
#define strncmp kernel_strncmp
#define fnv1a32 kernel_fnv1a32
#include "../../src/kernel/lib/string.c"
#undef memcpy
#undef memmove
#undef memset
#undef memcmp
#undef strlen
#undef strncmp
#undef fnv1a32

static unsigned long checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* The byte loops of the kernel before fx-q3io round 2 (the reference). */
static __attribute__((noinline)) void *old_memcpy(void *d, const void *s, size_t n)
{ unsigned char *dp = d; const unsigned char *sp = s; while (n--) *dp++ = *sp++; return d; }
static __attribute__((noinline)) void *old_memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d; const unsigned char *sp = s;
    if (dp == sp || n == 0) return d;
    if (dp < sp) { while (n--) *dp++ = *sp++; }
    else { dp += n; sp += n; while (n--) *--dp = *--sp; }
    return d;
}
static __attribute__((noinline)) void *old_memset(void *d, int c, size_t n)
{ unsigned char *dp = d; while (n--) *dp++ = (unsigned char)c; return d; }

/* fx-q3dm17: the fx-q3io round 2 copy (three string instructions for every
 * copy of 32 bytes or more, whatever their counts), kept as the cost
 * reference, and the string instructions each version executes. */
static __attribute__((noinline)) void *q3io_memcpy(void *dv, const void *sv, size_t n)
{
    unsigned char *d = dv; const unsigned char *s = sv;
    if (n < 32u) return old_memcpy(dv, sv, n);
    size_t head = (0u - (uintptr_t)d) & 3u, words;
    n -= head; words = n >> 2; n &= 3u;
    __asm__ volatile("cld\n\trep movsb" : "+D"(d), "+S"(s), "+c"(head) : : "memory", "cc");
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(words) : : "memory", "cc");
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory", "cc");
    return dv;
}
static unsigned string_ops(int q3io, uintptr_t d, size_t n)
{
    if (n < 32u) return 0;
    size_t head = (0u - d) & 3u, tail = (n - head) & 3u;
    return q3io ? 3u : 1u + (head != 0) + (tail != 0);
}
static int df_set(void)
{
    uint32_t flags;
    __asm__ volatile("pushfl\n\tpopl %0" : "=r"(flags));
    return (flags >> 10) & 1;
}
#define GUARD 64u
static uint8_t *a, *b, *pattern;
static void fill(uint8_t *p, size_t n, uint32_t seed)
{ for (size_t i = 0; i < n; i++) { seed = seed * 1103515245u + 12345u; p[i] = (uint8_t)(seed >> 16); } }

/* Non-overlapping: dst in a, src in pattern, both with guards. */
/* Only the window a case can touch, plus its guards, is filled and compared. */
static void copy_case(size_t da, size_t sa, size_t n, uint32_t seed)
{
    size_t span = n + 2u * GUARD + 16u;
    fill(a, span, seed); memcpy(b, a, span);
    uint8_t *src = pattern + GUARD + sa;
    CHECK(kernel_memcpy(a + GUARD + da, src, n) == a + GUARD + da && !df_set());
    old_memcpy(b + GUARD + da, src, n);
    CHECK(!memcmp(a, b, span));
    fill(a, span, seed ^ 0x5a5a); memcpy(b, a, span);
    CHECK(kernel_memmove(a + GUARD + da, src, n) == a + GUARD + da && !df_set());
    old_memmove(b + GUARD + da, src, n);
    CHECK(!memcmp(a, b, span));
    int c = (int)(seed & 0x1ff) - 0x80; /* includes values outside 0..255 */
    fill(a, span, seed ^ 0xa5a5); memcpy(b, a, span);
    CHECK(kernel_memset(a + GUARD + da, c, n) == a + GUARD + da && !df_set());
    old_memset(b + GUARD + da, c, n);
    CHECK(!memcmp(a, b, span));
}
/* Overlapping in one buffer: dst = src + delta (delta may be negative). */
static void overlap_case(size_t base, ptrdiff_t delta, size_t n, uint32_t seed)
{
    size_t span = base + n + (size_t)(delta < 0 ? -delta : delta) + 2u * GUARD + 32u;
    fill(a, span, seed); memcpy(b, a, span);
    uint8_t *s1 = a + GUARD + 16 + base, *s2 = b + GUARD + 16 + base;
    CHECK(kernel_memmove(s1 + delta, s1, n) == s1 + delta && !df_set());
    old_memmove(s2 + delta, s2, n);
    CHECK(!memcmp(a, b, span));
    /* memcpy keeps the former ascending byte result, overlap or not. */
    fill(a, span, seed ^ 0x77); memcpy(b, a, span);
    CHECK(kernel_memcpy(s1 + delta, s1, n) == s1 + delta && !df_set());
    old_memcpy(s2 + delta, s2, n);
    CHECK(!memcmp(a, b, span));
}
static uint64_t now_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
typedef void *(*copy_fn)(void *, const void *, size_t);
typedef void *(*set_fn)(void *, int, size_t);
static uint64_t bench_copy(copy_fn f, size_t n, unsigned off)
{
    unsigned rounds = n >= 65536 ? 200u : n >= 4096 ? 4000u : 40000u;
    uint64_t best = UINT64_MAX;
    for (unsigned k = 0; k < 5; k++) {
        uint64_t t0 = now_ns();
        for (unsigned r = 0; r < rounds; r++) { f(a + off, pattern + 1, n); __asm__ volatile("" ::: "memory"); }
        uint64_t t = (now_ns() - t0) * 1000u / rounds; /* ps per call */
        if (t < best) best = t;
    }
    return best;
}
static uint64_t bench_set(set_fn f, size_t n)
{
    unsigned rounds = n >= 65536 ? 200u : n >= 4096 ? 4000u : 40000u;
    uint64_t best = UINT64_MAX;
    for (unsigned k = 0; k < 5; k++) {
        uint64_t t0 = now_ns();
        for (unsigned r = 0; r < rounds; r++) { f(a, 0, n); __asm__ volatile("" ::: "memory"); }
        uint64_t t = (now_ns() - t0) * 1000u / rounds;
        if (t < best) best = t;
    }
    return best;
}
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    int bench = argc > 1 && !strcmp(argv[1], "--bench");
    const size_t large[] = {65536u, 1048576u};
    const size_t size = 1048576u + 16384u;
    a = malloc(size); b = malloc(size); pattern = malloc(size);
    CHECK(a && b && pattern);
    fill(pattern, size, 0x1234567u);
    uint32_t seed = 1;
    for (size_t da = 0; da < 8; da++) for (size_t sa = 0; sa < 8; sa++) {
        for (size_t n = 0; n <= 300; n++) copy_case(da, sa, n, seed++);
        for (unsigned i = 0; i < 2; i++) copy_case(da, sa, large[i], seed++);
    }
    printf("PASS kernel string ops: memcpy/memmove/memset, alignments 0..7 x 0..7, sizes 0..300, 64 KiB and 1 MiB, guards, return values, DF clear\n");
    for (size_t base = 0; base < 8; base++) for (ptrdiff_t delta = -9; delta <= 9; delta++) {
        if (!delta) continue;
        for (size_t n = 0; n <= 300; n++) overlap_case(base, delta, n, seed++);
    }
    const ptrdiff_t far[] = {-4099, -64, -3, 1, 2, 4, 5, 63, 4097};
    for (unsigned i = 0; i < sizeof(far) / sizeof(far[0]); i++)
        for (unsigned j = 0; j < 2; j++) overlap_case(far[i] < 0 ? 8192u : 0u, far[i], large[j] - 8192u - 64u, seed++);
    printf("PASS kernel string ops: overlapping memmove (both directions, deltas -9..9, far, 0..300 and large) and memcpy overlap identical to the byte loops\n");
    /* fx-q3dm17: the Savage verifier's DMA_COPY (savage_drv.h) copies one
     * vertex of vb_stride dwords per index into the faked-DMA page: 28-40
     * aligned bytes, about 17,000 a frame on the T23 q3dm17 segment. The
     * string instructions executed per copy (a REP with ECX = 0 still pays
     * its microcode start): */
    {
        unsigned long q3io = 0, now = 0;
        for (size_t n = 32; n <= 64; n += 4) { q3io += string_ops(1, 0x1000u, n); now += string_ops(0, 0x1000u, n); }
        CHECK(q3io == 3u * 9u && now == 9u);
        CHECK(string_ops(0, 0x1001u, 40) == 3u && string_ops(0, 0x1001u, 39) == 2u && string_ops(0, 0x1000u, 41) == 2u);
        for (uintptr_t d = 0; d < 8; d++) for (size_t n = 0; n <= 300; n++) CHECK(string_ops(0, d, n) <= string_ops(1, d, n));
        /* the reference copy itself is still exact */
        for (size_t n = 32; n <= 300; n++) {
            fill(a, n + 8, (uint32_t)n); memset(b, 0, n + 8);
            CHECK(q3io_memcpy(b + 1, a, n) == b + 1 && !memcmp(b + 1, a, n) && !df_set());
        }
        printf("COST fx-q3dm17 string_ops_per_aligned_vertex_copy (32..64 bytes) before=3 after=1 "
               "misaligned_dst_40=3 dword_size_dst_aligned=1\n");
    }
    if (bench) {
        unsigned rounds = 200000u;
        for (size_t n = 36; n <= 40; n += 4) {
            uint64_t best[2] = {UINT64_MAX, UINT64_MAX};
            copy_fn f[2] = {q3io_memcpy, kernel_memcpy};
            for (unsigned k = 0; k < 7; k++) for (unsigned v = 0; v < 2; v++) {
                uint64_t t0 = now_ns();
                for (unsigned r = 0; r < rounds; r++) { f[v](a + (r & 63u) * 64u, pattern + (r & 255u) * 40u, n); __asm__ volatile("" ::: "memory"); }
                uint64_t t = (now_ns() - t0) * 1000u / rounds;
                if (t < best[v]) best[v] = t;
            }
            printf("BENCH fx-q3dm17 vertex_copy bytes=%zu aligned q3io_ns=%llu.%03llu now_ns=%llu.%03llu (host i386 user mode, not a Pentium III)\n", n,
                   (unsigned long long)(best[0] / 1000), (unsigned long long)(best[0] % 1000),
                   (unsigned long long)(best[1] / 1000), (unsigned long long)(best[1] % 1000));
        }
    }
    /* --bench (an unsanitized build): host micro-benchmark, i386 user mode
     * on this host (not TCG and not a Pentium III), ns per call, the old
     * byte loops against the new routines. */
    const size_t sizes[] = {16u, 64u, 512u, 4096u, 65536u, 1048576u};
    for (unsigned i = 0; bench && i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        size_t n = sizes[i];
        uint64_t oc = bench_copy(old_memcpy, n, 0), nc = bench_copy(kernel_memcpy, n, 0);
        uint64_t nu = bench_copy(kernel_memcpy, n, 1);
        uint64_t om = bench_copy(old_memmove, n, 0), nm = bench_copy(kernel_memmove, n, 0);
        uint64_t os = bench_set(old_memset, n), ns = bench_set(kernel_memset, n);
        printf("BENCH bytes=%zu memcpy_ns=%llu.%03llu->%llu.%03llu (dst+1: %llu.%03llu) memmove_ns=%llu.%03llu->%llu.%03llu"
               " memset_ns=%llu.%03llu->%llu.%03llu\n", n,
               (unsigned long long)(oc / 1000), (unsigned long long)(oc % 1000),
               (unsigned long long)(nc / 1000), (unsigned long long)(nc % 1000),
               (unsigned long long)(nu / 1000), (unsigned long long)(nu % 1000),
               (unsigned long long)(om / 1000), (unsigned long long)(om % 1000),
               (unsigned long long)(nm / 1000), (unsigned long long)(nm % 1000),
               (unsigned long long)(os / 1000), (unsigned long long)(os % 1000),
               (unsigned long long)(ns / 1000), (unsigned long long)(ns % 1000));
    }
    free(a); free(b); free(pattern);
    printf("PASS kernel string ops: %lu checks\n", checks);
    return 0;
}
