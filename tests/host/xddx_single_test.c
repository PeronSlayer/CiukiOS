/* New binary32 bridge used by the original EDID/CVT/GTF code, compared
 * against hardware rounding. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_from_single(uint32_t);
uint64_t ciuki_sf_add(uint64_t,uint64_t);
uint64_t ciuki_sf_sub(uint64_t,uint64_t);
uint64_t ciuki_sf_mul(uint64_t,uint64_t);
uint64_t ciuki_sf_div(uint64_t,uint64_t);
static uint64_t state=0x132bcf78392abfull;
static uint64_t random_bits(void){state^=state<<13;state^=state>>7;state^=state<<17;return state;}
static uint32_t bits(float f){uint32_t u;memcpy(&u,&f,4);return u;}
static void equal(uint32_t a,uint32_t b)
{
    if((a&0x7fffffff)>0x7f800000 && (b&0x7fffffff)>0x7f800000)return;
    assert(a==b);
}
int main(void)
{
    const uint64_t edges[]={0,0x8000000000000000ull,1,0x7ff0000000000000ull,0x7ff8000000000000ull,
        0x36a0000000000000ull,0x3690000000000000ull,0x380fffffc0000000ull,0x47efffffe0000000ull,
        0x3ff0000010000000ull,0x3ff0000030000000ull};
    for(unsigned i=0;i<sizeof(edges)/sizeof(edges[0]);i++){
        double d;memcpy(&d,&edges[i],8);volatile float f=(float)d;equal(ciuki_sf_to_single(edges[i]),bits(f));
    }
    for(unsigned i=0;i<300000;i++){
        uint64_t u=random_bits();double d;memcpy(&d,&u,8);volatile float f=(float)d;equal(ciuki_sf_to_single(u),bits(f));
        uint32_t a=(uint32_t)random_bits(),b=(uint32_t)random_bits();float aa,bb;memcpy(&aa,&a,4);memcpy(&bb,&b,4);
        volatile float x=aa,y=bb;
        uint64_t da=ciuki_sf_from_single(a),db=ciuki_sf_from_single(b);
        equal(ciuki_sf_to_single(ciuki_sf_add(da,db)),bits(x+y));
        equal(ciuki_sf_to_single(ciuki_sf_sub(da,db)),bits(x-y));
        equal(ciuki_sf_to_single(ciuki_sf_mul(da,db)),bits(x*y));
        equal(ciuki_sf_to_single(ciuki_sf_div(da,db)),bits(x/y));
    }
    puts("xddx binary32 bridge: 1,500,011 differential comparisons PASS");return 0;
}
