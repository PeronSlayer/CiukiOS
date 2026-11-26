/* Differential binary32 arithmetic and conversions against native IEEE 754.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
uint64_t xddx_rint_bits(uint64_t); /* newlib s_rint.c, tests/host/xddx_rint_bits.c */
uint32_t ciuki_sf_single_add(uint32_t, uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t, uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t, uint32_t);
uint32_t ciuki_sf_single_div(uint32_t, uint32_t);
uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_from_single(uint32_t);
uint32_t ciuki_sf_single_from_uint(uint32_t);
uint32_t ciuki_sf_to_uint(uint64_t);
int32_t ciuki_sf_to_int(uint64_t);
static uint64_t state = 0x91e10da5c79e7b1dull;
static uint64_t next(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static double f64(uint64_t u) { double f; memcpy(&f, &u, 8); return f; }
static uint32_t u32(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint64_t u64(double f) { uint64_t u; memcpy(&u, &f, 8); return u; }
static int nan32(uint32_t u) { return (u & 0x7fffffffu) > 0x7f800000u; }
static void same(const char *op, uint32_t a, uint32_t b, uint32_t got, uint32_t want)
{
    if (got == want || (nan32(got) && nan32(want))) return;
    fprintf(stderr, "%s(%08x,%08x): %08x != %08x\n", op, a, b, got, want);
    assert(0);
}
static void pair(uint32_t a, uint32_t b)
{
    volatile float x = f32(a), y = f32(b);
    same("add", a, b, ciuki_sf_single_add(a,b), u32(x+y));
    same("sub", a, b, ciuki_sf_single_sub(a,b), u32(x-y));
    same("mul", a, b, ciuki_sf_single_mul(a,b), u32(x*y));
    same("div", a, b, ciuki_sf_single_div(a,b), u32(x/y));
    volatile double wide = x;
    if (x == x) assert(ciuki_sf_from_single(a) == u64(wide));
}
int main(void)
{
    static const double halves[]={0.,-0.,0.5,-0.5,1.5,-1.5,2.5,-2.5,3.5,-3.5,4503599627370495.5};
    for(unsigned i=0;i<sizeof(halves)/sizeof(*halves);i++)assert(xddx_rint_bits(u64(halves[i]))==u64(rint(halves[i])));
    static const uint32_t edges[] = {0, 0x80000000,1,2,0x007fffff,0x00800000,0x00800001,
        0x3f000000,0x3f7fffff,0x3f800000,0x3f800001,0xbf800000,0x40000000,0x7f7fffff,
        0x7f800000,0xff800000,0x7fc00000,0x7f800001,0x4effffff,0x4f000000,0x4f7fffff};
    for (unsigned i=0;i<sizeof(edges)/sizeof(*edges);i++)
        for (unsigned j=0;j<sizeof(edges)/sizeof(*edges);j++) pair(edges[i],edges[j]);
    for (unsigned i=0;i<1000000;i++) {
        uint32_t a=(uint32_t)next(), b=(uint32_t)next();
        pair(a,b);
        pair(a & 0x807fffffu, b & 0x80ffffffu);
        pair((a & 0x807fffffu) | 0x3f800000u, (b & 0x7fffffu) | 0x40000000u);
        volatile double d=f64(next());
        uint64_t rounded = xddx_rint_bits(u64(d)), expected = u64(rint(d));
        assert(rounded == expected || ((rounded & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL &&
                                      (expected & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL));
        same("narrow",a,b,ciuki_sf_to_single(u64(d)),u32((float)d));
        volatile float f=(uint32_t)a;
        same("uint32->float",a,0,ciuki_sf_single_from_uint(a),u32(f));
        if (d >= 0 && d < 4294967296.0) assert(ciuki_sf_to_uint(u64(d)) == (uint32_t)d);
        volatile float v=f32(a);
        if (v >= 0 && v < 4294967296.0) assert(ciuki_sf_to_uint(ciuki_sf_from_single(a)) == (uint32_t)v);
        if (v >= -2147483648.0 && v < 2147483648.0) assert(ciuki_sf_to_int(ciuki_sf_from_single(a)) == (int32_t)v);
    }
    /* Immediately around every binary32 rounding midpoint in sample bins,
     * including zero/subnormal, min normal and maximum finite. */
    for (unsigned i=0;i<200000;i++) {
        uint32_t a=(uint32_t)next() & 0x7fffffffu;
        if (a >= 0x7f7fffffu) continue;
        volatile double mid=((double)f32(a)+(double)f32(a+1)) / 2;
        uint64_t m=u64(mid);
        for (int delta=-1;delta<=1;delta++) {
            volatile double d=f64(m+(uint64_t)(int64_t)delta);
            same("midpoint",a,0,ciuki_sf_to_single(u64(d)),u32((float)d));
        }
    }
    assert(ciuki_sf_to_uint(0x7ff0000000000000ull) == UINT32_MAX);
    assert(ciuki_sf_to_uint(0xfff0000000000000ull) == 0);
    assert(ciuki_sf_to_uint(0x7ff8000000000000ull) == 0);
    puts("xddx binary32: 3 million pairs, narrowing midpoints, conversions PASS");
    return 0;
}
