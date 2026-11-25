/* Differential binary32 round/conversion/arithmetic checks. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
uint64_t ciuki_sf_from_single(uint32_t);
uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_add(uint64_t,uint64_t);
uint64_t ciuki_sf_sub(uint64_t,uint64_t);
uint64_t ciuki_sf_mul(uint64_t,uint64_t);
uint64_t ciuki_sf_div(uint64_t,uint64_t);
static uint64_t rng=0x9e3779b97f4a7c15ull;
static uint64_t next(void) { rng^=rng<<13; rng^=rng>>7; rng^=rng<<17; return rng; }
static uint32_t bits(float x) { uint32_t u; memcpy(&u,&x,4); return u; }
static float single(uint32_t u) { float x; memcpy(&x,&u,4); return x; }
static int bool_nan(uint32_t u) { return (u&0x7f800000u)==0x7f800000u && (u&0x7fffffu); }
static void same(uint32_t a,uint32_t b) { assert(a==b || (bool_nan(a) && bool_nan(b))); }
int main(void)
{
    static const uint32_t edge[]={0,0x80000000,1,0x7fffff,0x800000,0x3f800000,0x7f7fffff,0x7f800000,0xff800000,0x7fc00000};
    for(unsigned n=0;n<2000000;n++) {
        uint64_t u=next(); double d; memcpy(&d,&u,8); volatile float narrowed=(float)d;
        same(ciuki_sf_to_single(u),bits(narrowed));
        uint32_t a=n<sizeof(edge)/sizeof(*edge) ? edge[n] : (uint32_t)next(), b=(uint32_t)next();
        volatile float x=single(a), y=single(b);
        uint64_t aa=ciuki_sf_from_single(a), bb=ciuki_sf_from_single(b);
        same(ciuki_sf_to_single(aa),a);
        same(ciuki_sf_to_single(ciuki_sf_add(aa,bb)),bits(x+y));
        same(ciuki_sf_to_single(ciuki_sf_sub(aa,bb)),bits(x-y));
        same(ciuki_sf_to_single(ciuki_sf_mul(aa,bb)),bits(x*y));
        same(ciuki_sf_to_single(ciuki_sf_div(aa,bb)),bits(x/y));
    }
    fputs("binary32: 2,000,000 narrowing and four arithmetic pairs PASS\n",stderr);
    return 0;
}
