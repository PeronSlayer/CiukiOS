/* Differential 64-bit integer conversions of the shared soft-float runtime
 * (xddx/softfloat.c, fx-r300 continuation 17, design 21.27) against the
 * host's own IEEE 754 conversions. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
int64_t ciuki_sf_to_int64(uint64_t);
uint32_t ciuki_sf_single_from_int64(int64_t);
uint64_t ciuki_sf_from_int64(int64_t);
static uint64_t state = 0x6c8e9cf570932bd5ull;
static uint64_t next(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static double f64(uint64_t u) { double f; memcpy(&f, &u, 8); return f; }
static uint32_t u32(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint64_t u64(double f) { uint64_t u; memcpy(&u, &f, 8); return u; }
static unsigned long checks;
static void to_int64(uint64_t bits)
{
    volatile double d = f64(bits);
    /* The host's x87 FISTTP/FISTP gives the integer indefinite value for a
     * NaN or an out-of-range value (undefined in C); the runtime matches. */
    int64_t want = (d != d || d >= 9223372036854775808.0 || d < -9223372036854775808.0) ? INT64_MIN : (int64_t)d;
    int64_t got = ciuki_sf_to_int64(bits);
    if (got != want) { fprintf(stderr, "to_int64(%016llx): %lld != %lld\n", (unsigned long long)bits,
                               (long long)got, (long long)want); assert(0); }
    checks++;
}
static void from_int64(int64_t v)
{
    volatile int64_t x = v;
    uint32_t s = ciuki_sf_single_from_int64(v), ws = u32((float)x);
    uint64_t d = ciuki_sf_from_int64(v), wd = u64((double)x);
    if (s != ws || d != wd) { fprintf(stderr, "from_int64(%lld): %08x/%08x %016llx/%016llx\n", (long long)v,
                                      s, ws, (unsigned long long)d, (unsigned long long)wd); assert(0); }
    checks++;
}
int main(void)
{
    /* Boundaries: zero, units, halves, powers of two around 2^52..2^64, NaN, infinities. */
    static const double edge[] = {0.0, -0.0, 0.5, -0.5, 0.999999, 1.0, -1.0, 1.5, -1.5, 2.5, 4503599627370495.5,
        4503599627370496.0, 9007199254740993.0, 9223372036854774784.0, -9223372036854775808.0,
        9223372036854775808.0, -9223372036854777856.0, 1e300, -1e300, 4.9e-324, 1.0 / 0.0, -1.0 / 0.0};
    for (unsigned i = 0; i < sizeof(edge) / sizeof(edge[0]); i++) to_int64(u64(edge[i]));
    to_int64(0x7ff8000000000000ull); to_int64(0xfff8000000000001ull); to_int64(0x7ff0000000000001ull);
    for (int e = 0; e < 2048; e++)                       /* every exponent, three significands each */
        for (int k = 0; k < 3; k++) {
            uint64_t frac = k == 0 ? 0 : k == 1 ? 0x000fffffffffffffull : next() & 0x000fffffffffffffull;
            to_int64(((uint64_t)e << 52) | frac); to_int64((1ull << 63) | ((uint64_t)e << 52) | frac);
        }
    for (int i = 0; i < 2000000; i++) to_int64(next());
    for (int s = 0; s < 64; s++)                          /* every magnitude, the ties around each rounding */
        for (int64_t d = -3; d <= 3; d++) {
            uint64_t m = (1ull << s) + (uint64_t)d;
            from_int64((int64_t)m); from_int64((int64_t)(0u - m));
            from_int64((int64_t)((1ull << s) | (1ull << (s > 24 ? s - 24 : 0))));
            from_int64((int64_t)((1ull << s) | (1ull << (s > 53 ? s - 53 : 0))));
        }
    from_int64(INT64_MIN); from_int64(INT64_MAX); from_int64(0);
    for (int i = 0; i < 2000000; i++) { uint64_t r = next(); from_int64((int64_t)(r >> (r & 63))); }
    printf("xddx int64 conversions: %lu checks against the host PASS\n", checks);
    return 0;
}
