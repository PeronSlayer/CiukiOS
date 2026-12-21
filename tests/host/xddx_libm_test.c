/* Compare the SDK-pinned fdlibm service to the host reference.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
double xddx_math_floor(double), xddx_math_ceil(double), xddx_math_fabs(double);
double xddx_math_rint(double);
double xddx_math_sin(double), xddx_math_cos(double), xddx_math_log(double);
double xddx_math_pow(double, double), xddx_math_fmod(double, double);
float xddx_math_frexpf(float, int *);
long xddx_math_lrint(double);
/* fx-r300 continuation 17 (pixman): math/entries.c over newlib's cores. */
double xddx_math_sqrt(double), xddx_math_exp(double), xddx_math_atan(double);
double xddx_math_atan2(double, double);
float xddx_math_sqrtf(float);
/* fx-intelops round 3 (mi/miwideline.c): math/entries.c over e_hypot.c. */
double xddx_math_hypot(double, double);
static uint64_t seed = 0x61592ab5c87343ull;
static unsigned checks;
static uint64_t max_ulp;
static uint64_t random64(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static double from_bits(uint64_t bits) { union { double d; uint64_t u; } x = {.u = bits}; return x.d; }
static uint64_t bits(double f) { union { double d; uint64_t u; } x = {.d = f}; return x.u; }
static void same(double got, double want, unsigned tolerance)
{
    checks++;
    if (isnan(want)) { assert(isnan(got)); return; }
    if (bits(want) == bits(got)) return;
    uint64_t a = bits(got), b = bits(want);
    assert((a >> 63) == (b >> 63));
    uint64_t distance = a > b ? a - b : b - a;
    if (distance > tolerance) {
        fprintf(stderr, "libm mismatch: got=%a want=%a distance=%llu tolerance=%u\n", got, want,
                (unsigned long long)distance, tolerance); abort();
    }
    if (distance > max_ulp) max_ulp = distance;
}
static void unary(double x)
{
    same(xddx_math_floor(x), floor(x), 0);
    same(xddx_math_ceil(x), ceil(x), 0);
    same(xddx_math_fabs(x), fabs(x), 0);
    same(xddx_math_rint(x), rint(x), 0);
    same(xddx_math_sin(x), sin(x), 4);
    same(xddx_math_cos(x), cos(x), 4);
    same(xddx_math_log(x), log(x), 4);
    same(xddx_math_sqrt(x), sqrt(x), 0);      /* IEEE 754: correctly rounded */
    same(xddx_math_exp(x), exp(x), 4);
    same(xddx_math_atan(x), atan(x), 4);
    float f = (float)x;
    if (f == f) same(xddx_math_sqrtf(f), sqrtf(f), 0);
}
int main(void)
{
    static const uint64_t edges[] = {0, 1, 0x8000000000000000ull, 0x8000000000000001ull,
        0x000fffffffffffffull, 0x0010000000000000ull, 0x3fe0000000000000ull,
        0x3ff0000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
        0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000042ull};
    for (unsigned i = 0; i < sizeof(edges) / sizeof(*edges); i++) {
        unary(from_bits(edges[i]));
        for (unsigned j = 0; j < sizeof(edges) / sizeof(*edges); j++) {
            same(xddx_math_fmod(from_bits(edges[i]), from_bits(edges[j])), fmod(from_bits(edges[i]), from_bits(edges[j])), 0);
            same(xddx_math_pow(from_bits(edges[i]), from_bits(edges[j])), pow(from_bits(edges[i]), from_bits(edges[j])), 8);
            same(xddx_math_atan2(from_bits(edges[i]), from_bits(edges[j])), atan2(from_bits(edges[i]), from_bits(edges[j])), 4);
            same(xddx_math_hypot(from_bits(edges[i]), from_bits(edges[j])), hypot(from_bits(edges[i]), from_bits(edges[j])), 1);
        }
    }
    for (unsigned i = 0; i < 100000; i++) {
        double x = from_bits(random64()), y = from_bits(random64());
        unary(x); same(xddx_math_fmod(x, y), fmod(x, y), 0);
        same(xddx_math_atan2(x, y), atan2(x, y), 4);
        same(xddx_math_hypot(x, y), hypot(x, y), 1);
        /* miwideline.c's range: line deltas of the 16-bit coordinate space. */
        double dx = (double)(int16_t)random64(), dy = (double)(int16_t)random64();
        same(xddx_math_hypot(dx, dy), hypot(dx, dy), 1);
        double small = (double)((int32_t)random64()) / 4194304.0;  /* exp's whole finite range and beyond */
        same(xddx_math_exp(small), exp(small), 4);
        union { float f; uint32_t u; } s = {.u = (uint32_t)random64()};
        if (s.f == s.f) same(xddx_math_sqrtf(s.f), sqrtf(s.f), 0);
        double base = (double)(random64() % 1000000 + 1) / 65536;
        double exponent = (double)((int)(random64() % 100001) - 50000) / 1000;
        same(xddx_math_pow(base, exponent), pow(base, exponent), 8);
        union { float f; uint32_t u; } f = {.u = (uint32_t)random64()};
        int a = 0, b = 0;
        float got = xddx_math_frexpf(f.f, &a), want = frexpf(f.f, &b);
        same(got, want, 0); assert(!isfinite(f.f) || a == b);
        double round = (double)((int32_t)random64()) / 4;
        assert(xddx_math_lrint(round) == lrint(round)); checks++;
    }
    printf("xddx newlib libm: PASS (%u differential checks, maximum transcendental error %llu ULP)\n",
           checks, (unsigned long long)max_ulp);
    return 0;
}
