/* Native oracle for the EDID parser's soft binary32 operations.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
uint32_t ciuki_sf_to_single(uint64_t);
uint32_t ciuki_sf_single_add(uint32_t,uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t,uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t,uint32_t);
uint32_t ciuki_sf_single_div(uint32_t,uint32_t);
uint64_t ciuki_sf_from_single(uint32_t);
int32_t ciuki_sf_to_int(uint64_t);
int ciuki_sf_compare(uint64_t,uint64_t);
static uint64_t state = 0x123456789abcdefull;
static uint64_t next(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static float from(uint32_t bits) { float v; memcpy(&v,&bits,4); return v; }
static uint32_t bits(float v) { uint32_t u; memcpy(&u,&v,4); return u; }
static void same(uint32_t a,uint32_t b)
{
    if ((a&0x7f800000u)==0x7f800000u && (a&0x7fffffu) &&
        (b&0x7f800000u)==0x7f800000u && (b&0x7fffffu)) return;
    assert(a==b);
}
static void pair(uint32_t a,uint32_t b)
{
    volatile float x=from(a), y=from(b);
    same(ciuki_sf_single_add(a,b),bits(x+y)); same(ciuki_sf_single_sub(a,b),bits(x-y));
    same(ciuki_sf_single_mul(a,b),bits(x*y)); same(ciuki_sf_single_div(a,b),bits(x/y));
    uint64_t dx = ciuki_sf_from_single(a), dy = ciuki_sf_from_single(b);
    int expected = x != x || y != y ? 2 : x < y ? -1 : x > y ? 1 : 0;
    assert(ciuki_sf_compare(dx, dy) == expected);
    /* Covers the exact widening/comparison and float-to-int operations
     * used by the new i386 compiler-runtime entry points. */
    if (x >= -2147483648.0 && x < 2147483648.0) assert(ciuki_sf_to_int(dx) == (int32_t)x);
}
static void convert(uint64_t u)
{ double d; memcpy(&d,&u,8); volatile float f=(float)d; same(ciuki_sf_to_single(u),bits(f)); }
int main(void)
{
    const uint32_t edge[]={0,0x80000000,1,0x007fffff,0x00800000,0x3f800000,0x3f000000,
        0x7f7fffff,0x7f800000,0xff800000,0x7fc00000,0x7f800001,0x00800001,0x3f800001};
    for (unsigned i=0;i<sizeof(edge)/sizeof(*edge);i++) for(unsigned j=0;j<sizeof(edge)/sizeof(*edge);j++) pair(edge[i],edge[j]);
    /* Every binary32 exponent, halfway cases and immediate neighbours at
     * zero/min-subnormal, subnormal/normal and max-finite/infinity. */
    for (unsigned e=0;e<2048;e++) for(unsigned sign=0;sign<2;sign++) {
        uint64_t u=(uint64_t)sign<<63 | (uint64_t)e<<52;
        convert(u); convert(u|0xfffffffull); convert(u|0x10000000ull); convert(u|0x10000001ull);
        convert(u|0xfffffefffffffull);
    }
    for (unsigned i=0;i<200000;i++) { pair((uint32_t)next(),(uint32_t)next()); convert(next()); }
    puts("xddx soft binary32 differential PASS"); return 0;
}
