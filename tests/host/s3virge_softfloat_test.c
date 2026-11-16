/* Differential test of the S3 ViRGE DDX port's integer binary64 arithmetic
 * (third_party/xf86-video-s3virge-1.10.4/ciuki/softfloat.c) against the host
 * processor's IEEE 754 arithmetic in round-to-nearest-even.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

uint64_t ciuki_sf_add(uint64_t, uint64_t);
uint64_t ciuki_sf_sub(uint64_t, uint64_t);
uint64_t ciuki_sf_mul(uint64_t, uint64_t);
uint64_t ciuki_sf_div(uint64_t, uint64_t);
int ciuki_sf_compare(uint64_t, uint64_t);
int32_t ciuki_sf_to_int(uint64_t);
uint64_t ciuki_sf_from_int(int32_t);
uint64_t ciuki_sf_from_uint(uint32_t);

static unsigned failures;
static uint64_t state = 0x9e3779b97f4a7c15ull;
static uint64_t next(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static double from_bits(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }
static uint64_t to_bits(double d) { uint64_t u; memcpy(&u, &d, 8); return u; }
static int nan_bits(uint64_t u) { return (u & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (u & 0x000fffffffffffffull); }
static void same(const char *op, uint64_t a, uint64_t b, uint64_t got, uint64_t want)
{
    if (got == want || (nan_bits(got) && nan_bits(want))) return;
    if (failures++ < 20) fprintf(stderr, "FAIL %s %016llx %016llx: %016llx, host %016llx\n", op,
        (unsigned long long)a, (unsigned long long)b, (unsigned long long)got, (unsigned long long)want);
}
static void pair(uint64_t a, uint64_t b)
{
    volatile double x = from_bits(a), y = from_bits(b);
    same("add", a, b, ciuki_sf_add(a, b), to_bits(x + y));
    same("sub", a, b, ciuki_sf_sub(a, b), to_bits(x - y));
    same("mul", a, b, ciuki_sf_mul(a, b), to_bits(x * y));
    same("div", a, b, ciuki_sf_div(a, b), to_bits(x / y));
    int want = x != x || y != y ? 2 : x < y ? -1 : x > y ? 1 : 0;
    if (ciuki_sf_compare(a, b) != want && failures++ < 20)
        fprintf(stderr, "FAIL compare %016llx %016llx\n", (unsigned long long)a, (unsigned long long)b);
}
int main(void)
{
    static const uint64_t edges[] = {
        0, 0x8000000000000000ull, 1, 0x000fffffffffffffull, 0x0010000000000000ull, 0x001fffffffffffffull,
        0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull, 0x3fefffffffffffffull,
        0x3ff0000000000001ull, 0x4000000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull,
        0xfff0000000000000ull, 0x7ff8000000000000ull, 0x7ff0000000000001ull, 0x433fffffffffffffull,
        0x4340000000000000ull, 0x3ca0000000000000ull, 0x4059000000000000ull, 0x402ca2e8a71de69bull /* 14.31818 */,
        0x408f400000000000ull /* 1000 */, 0x3fe0000000000000ull,
    };
    unsigned n = sizeof(edges) / sizeof(*edges);
    for (unsigned i = 0; i < n; i++) for (unsigned j = 0; j < n; j++) pair(edges[i], edges[j]);
    for (unsigned i = 0; i < 2000000; i++) {
        uint64_t a = next(), b = next();
        pair(a, b);
        /* operands of close magnitude: cancellation, ties, subnormal results */
        uint64_t near = (a & 0xfff0000000000000ull) + ((uint64_t)(next() % 5) << 52) - (2ull << 52);
        pair(a, near | (b & 0x000fffffffffffffull));
        pair(a & 0x800fffffffffffffull, b & 0x801fffffffffffffull);
        pair((a & 0x800fffffffffffffull) | 0x3ff0000000000000ull, (b & 0x000fffff00000000ull) | 0x4000000000000000ull);
    }
    /* The driver's own operand shapes: clock in kHz / 1000 / 14.31818, and
     * (int)(ratio * n1 * 2^n2 + 0.5). */
    for (int khz = 10000; khz <= 440000; khz += 37) {
        volatile double f = khz;
        volatile double ratio = f / 1000.0 / 14.31818;
        uint64_t r = ciuki_sf_div(ciuki_sf_div(ciuki_sf_from_int(khz), to_bits(1000.0)), to_bits(14.31818));
        same("ratio", (uint64_t)khz, 0, r, to_bits(ratio));
        for (int n1 = 3; n1 <= 33; n1 += 5) for (int n2 = 0; n2 <= 4; n2++) {
            volatile double product = ratio * n1 * (1 << n2) + 0.5;
            uint64_t p = ciuki_sf_add(ciuki_sf_mul(ciuki_sf_mul(r, ciuki_sf_from_int(n1)), ciuki_sf_from_int(1 << n2)), to_bits(0.5));
            same("m", (uint64_t)khz, (uint64_t)n1, p, to_bits(product));
            if (ciuki_sf_to_int(p) != (int)product) failures++;
        }
    }
    for (unsigned i = 0; i < 2000000; i++) {
        uint64_t a = next();
        int32_t v = (int32_t)a;
        volatile double d = v;
        volatile double u = (uint32_t)a;
        same("from_int", a, 0, ciuki_sf_from_int(v), to_bits(d));
        same("from_uint", a, 0, ciuki_sf_from_uint((uint32_t)a), to_bits(u));
        /* conversion to int: in-range values only (out of range is undefined in C) */
        uint64_t b = (a & 0x800fffffffffffffull) | ((uint64_t)(0x3ff - 3 + next() % 33) << 52);
        volatile double x = from_bits(b);
        if (x > -2147483648.0 && x < 2147483648.0 && ciuki_sf_to_int(b) != (int32_t)x && failures++ < 20)
            fprintf(stderr, "FAIL to_int %016llx\n", (unsigned long long)b);
    }
    fprintf(stderr, failures ? "soft binary64: %u FAILURES\n" : "soft binary64: PASS\n", failures);
    return failures != 0;
}
