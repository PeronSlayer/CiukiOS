/* Differential binary32 compiler-runtime checks. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

uint64_t ciuki_sf_from_single(uint32_t);
uint32_t ciuki_sf_to_single(uint64_t);
uint32_t ciuki_sf_single_add(uint32_t, uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t, uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t, uint32_t);
uint32_t ciuki_sf_single_div(uint32_t, uint32_t);
uint32_t ciuki_sf_to_uint(uint64_t);
int32_t ciuki_sf_to_int(uint64_t);
uint64_t ciuki_sf_from_uint(uint32_t);

static unsigned checks;
static uint32_t state = 0x1776146;
static uint32_t random32(void) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
static uint32_t bits(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
static uint64_t widebits(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
static float value(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static void same(uint32_t got, uint32_t want)
{
    checks++;
    if (isnan(value(want))) assert(isnan(value(got)));
    else if (got != want) { fprintf(stderr, "binary32 mismatch: %08x != %08x\n", got, want); assert(0); }
}
static void pair(uint32_t a, uint32_t b)
{
    volatile float x = value(a), y = value(b);
    same(ciuki_sf_single_add(a, b), bits(x + y));
    same(ciuki_sf_single_sub(a, b), bits(x - y));
    same(ciuki_sf_single_mul(a, b), bits(x * y));
    same(ciuki_sf_single_div(a, b), bits(x / y));
    same(ciuki_sf_to_single(ciuki_sf_from_single(a)), a);
}
int main(void)
{
    const uint32_t edge[] = {0, 0x80000000, 1, 0x80000001, 0x7fffff, 0x800000,
        0x800001, 0x3f800000, 0x3f800001, 0x3f7fffff, 0x7f7fffff, 0xff7fffff,
        0x7f800000, 0xff800000, 0x7fc00001, 0x7f800001, 0xbf800000, 0x4f000000};
    for (unsigned i = 0; i < sizeof(edge)/sizeof(*edge); i++)
        for (unsigned j = 0; j < sizeof(edge)/sizeof(*edge); j++) pair(edge[i], edge[j]);
    /* Midpoints of every exponent, both signs, with either low bit parity.
     * Test immediately adjacent doubles too, catching double rounding. */
    for (uint32_t e = 0; e < 255; e++) for (unsigned parity = 0; parity < 2; parity++)
        for (unsigned sign = 0; sign < 2; sign++) {
            float a = value(e << 23 | 0x12344u | parity | sign << 31);
            float b = nextafterf(a, INFINITY);
            double mid = ((double)a + (double)b) / 2;
            same(ciuki_sf_to_single(widebits(mid)), bits((float)mid));
            double low = nextafter(mid, -INFINITY), high = nextafter(mid, INFINITY);
            same(ciuki_sf_to_single(widebits(low)), bits((float)low));
            same(ciuki_sf_to_single(widebits(high)), bits((float)high));
        }
    for (unsigned i = 0; i < 300000; i++) {
        uint32_t a = random32(), b = random32();
        pair(a, b);
        uint64_t raw = (uint64_t)random32() << 32 | random32();
        double d; memcpy(&d, &raw, 8);
        same(ciuki_sf_to_single(raw), bits((float)d));
        if (d >= 0 && d < 4294967296.0) assert(ciuki_sf_to_uint(raw) == (uint32_t)d);
        if (d >= -2147483648.0 && d < 2147483648.0) assert(ciuki_sf_to_int(raw) == (int32_t)d);
        same(ciuki_sf_to_single(ciuki_sf_from_uint(a)), bits((float)a));
    }
    assert(ciuki_sf_to_uint(widebits(-1)) == 0);
    assert(ciuki_sf_to_uint(widebits(4294967296.0)) == UINT32_MAX);
    printf("xddx binary32: PASS (%u differential checks)\n", checks);
    return 0;
}
