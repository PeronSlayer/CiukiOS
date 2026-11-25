/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: host test of the PE profile's pure C library unit
 * (sdk/gallium/platform/pe_libc.c), compiled for i386 (-m32, the module's
 * ABI) and for the host with ASan/UBSan, its names renamed (cg_*) so the
 * host C library stays the reference:
 *  - __udivmoddi4/__udivdi3/__umoddi3/__divdi3/__moddi3 against the
 *    compiler's own 64-bit / and %, on edge values and 200000 pseudo-random
 *    pairs (divisors below and above 2^32);
 *  - strtok_r against glibc's on the same strings and delimiters;
 *  - strndup (shorter, equal, longer bounds);
 *  - qsort_r: sorted order equal to qsort's, the comparator's argument
 *    passed through, n = 0..64 and duplicates. */
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *cg_strtok_r(char *, const char *, char **);
char *cg_strndup(const char *, size_t);
void cg_qsort_r(void *, size_t, size_t, int (*)(const void *, const void *, void *), void *);
uint64_t cg_udivmoddi4(uint64_t, uint64_t, uint64_t *);
uint64_t cg_udivdi3(uint64_t, uint64_t);
uint64_t cg_umoddi3(uint64_t, uint64_t);
int64_t cg_divdi3(int64_t, int64_t);
int64_t cg_moddi3(int64_t, int64_t);

static uint64_t state = 0x9E3779B97F4A7C15ull;
static uint64_t next(void) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}
static void division(uint64_t n, uint64_t d) {
    if (!d) return;
    uint64_t r = 0;
    assert(cg_udivmoddi4(n, d, &r) == n / d && r == n % d);
    assert(cg_udivdi3(n, d) == n / d && cg_umoddi3(n, d) == n % d);
    int64_t sn = (int64_t)n, sd = (int64_t)d;
    if (!(sn == INT64_MIN && sd == -1))
        assert(cg_divdi3(sn, sd) == sn / sd && cg_moddi3(sn, sd) == sn % sd);
}
static int compare(const void *a, const void *b, void *arg) {
    ++*(unsigned *)arg;
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}
static int plain(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

int main(void) {
    static const uint64_t edge[] = {0, 1, 2, 3, 7, 0xFFFFFFFFull, 0x100000000ull, 0x100000001ull, 0x7FFFFFFFFFFFFFFFull,
                                    0x8000000000000000ull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFF00000000ull, 12345678901234567ull};
    for (unsigned i = 0; i < sizeof(edge) / sizeof(edge[0]); i++)
        for (unsigned j = 0; j < sizeof(edge) / sizeof(edge[0]); j++)
            division(edge[i], edge[j]);
    for (unsigned i = 0; i < 200000; i++) {
        uint64_t n = next(), d = next();
        if (i & 1) d >>= 32 + (i % 31);   /* divisor below 2^32 */
        else if (i % 3 == 0) d >>= i % 63;
        division(n, d);
    }
    puts("PASS 64-bit division helpers match the compiler's / and %");

    const char *texts[] = {"a,b,,c", ",,lead", "trail,,", "", ",,,", "one", "x y\tz", "  spaced  out  "};
    const char *delims[] = {",", ", \t", " "};
    for (unsigned t = 0; t < sizeof(texts) / sizeof(texts[0]); t++)
        for (unsigned d = 0; d < sizeof(delims) / sizeof(delims[0]); d++) {
            char a[64], b[64], *sa = 0, *sb = 0;
            strcpy(a, texts[t]);
            strcpy(b, texts[t]);
            char *ta = cg_strtok_r(a, delims[d], &sa), *tb = strtok_r(b, delims[d], &sb);
            for (;;) {
                assert((ta == 0) == (tb == 0));
                if (!ta) break;
                assert(!strcmp(ta, tb) && ta - a == tb - b);
                ta = cg_strtok_r(0, delims[d], &sa);
                tb = strtok_r(0, delims[d], &sb);
            }
        }
    puts("PASS strtok_r matches the host C library");

    char *s = cg_strndup("abcdef", 3);
    assert(s && !strcmp(s, "abc"));
    free(s);
    s = cg_strndup("abc", 3);
    assert(s && !strcmp(s, "abc"));
    free(s);
    s = cg_strndup("ab", 10);
    assert(s && !strcmp(s, "ab"));
    free(s);
    puts("PASS strndup bounds");

    for (unsigned n = 0; n <= 64; n++) {
        int a[64], b[64];
        for (unsigned i = 0; i < n; i++) a[i] = b[i] = (int)(next() % 17) - 8;
        unsigned calls = 0;
        cg_qsort_r(a, n, sizeof(int), compare, &calls);
        qsort(b, n, sizeof(int), plain);
        assert(!memcmp(a, b, n * sizeof(int)));
        assert(n < 2 ? calls == 0 : calls > 0);
    }
    puts("PASS qsort_r sorts as qsort, passing its argument");
    return 0;
}
