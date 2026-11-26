/* Binary32 arithmetic required by the upstream clocks, versus the host IEEE unit. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
uint32_t ciuki_sf_single_add(uint32_t,uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t,uint32_t);
uint32_t ciuki_sf_single_div(uint32_t,uint32_t);
uint32_t ciuki_sf_to_single(uint64_t);
static uint64_t rng=0x123456789abcdefull;
static uint64_t next(void) { rng^=rng<<13; rng^=rng>>7; rng^=rng<<17; return rng; }
static uint32_t bits(float f) { uint32_t v; memcpy(&v,&f,4); return v; }
static int nanbits(uint32_t v) { return (v&0x7fffffff)>0x7f800000u; }
static void same(uint32_t a,uint32_t b) { assert(a==b || (nanbits(a)&&nanbits(b))); }
int main(void)
{
    for(unsigned i=0;i<1000000;i++) {
        uint32_t a=(uint32_t)next(),b=(uint32_t)next();
        float af,bf; memcpy(&af,&a,4); memcpy(&bf,&b,4);
        volatile float x=af,y=bf;
        same(ciuki_sf_single_add(a,b),bits(x+y));
        same(ciuki_sf_single_mul(a,b),bits(x*y));
        same(ciuki_sf_single_div(a,b),bits(x/y));
        uint64_t d=next(); double df; memcpy(&df,&d,8); volatile double dv=df;
        same(ciuki_sf_to_single(d),bits((float)dv));
    }
    puts("Trident binary32: 4,000,000 differential checks PASS");
}
