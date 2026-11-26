/* Soft binary32 runtime against hardware rounding (one test since
 * fx-xddxinteg): the fx-ddxcirrus binary32 bridge used by the original
 * EDID/CVT/GTF code and the fx-ddxintel EDID-parser operations (edges,
 * every exponent, compare and float-to-int). SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int ciuki_sf_compare(uint64_t,uint64_t);
int32_t ciuki_sf_to_int(uint64_t);
uint32_t ciuki_sf_single_add(uint32_t,uint32_t);
uint32_t ciuki_sf_single_div(uint32_t,uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t,uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t,uint32_t);
uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_add(uint64_t,uint64_t);
uint64_t ciuki_sf_div(uint64_t,uint64_t);
uint64_t ciuki_sf_from_single(uint32_t);
uint64_t ciuki_sf_mul(uint64_t,uint64_t);
uint64_t ciuki_sf_sub(uint64_t,uint64_t);
static uint64_t state=0x132bcf78392abfull;
static uint64_t random_bits(void){state^=state<<13;state^=state>>7;state^=state<<17;return state;}
static uint32_t bits(float f){uint32_t u;memcpy(&u,&f,4);return u;}
static void equal(uint32_t a,uint32_t b)
{
    if((a&0x7fffffff)>0x7f800000 && (b&0x7fffffff)>0x7f800000)return;
    assert(a==b);
}
static void bridge(void)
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
    puts("xddx binary32 bridge: 1,500,011 differential comparisons PASS");
}

static uint64_t op_state = 0x123456789abcdefull;
static uint64_t next(void) { op_state ^= op_state << 13; op_state ^= op_state >> 7; op_state ^= op_state << 17; return op_state; }
static float from(uint32_t bits) { float v; memcpy(&v,&bits,4); return v; }
static uint32_t op_bits(float v) { uint32_t u; memcpy(&u,&v,4); return u; }
static void same(uint32_t a,uint32_t b)
{
    if ((a&0x7f800000u)==0x7f800000u && (a&0x7fffffu) &&
        (b&0x7f800000u)==0x7f800000u && (b&0x7fffffu)) return;
    assert(a==b);
}
static void pair(uint32_t a,uint32_t b)
{
    volatile float x=from(a), y=from(b);
    same(ciuki_sf_single_add(a,b),op_bits(x+y)); same(ciuki_sf_single_sub(a,b),op_bits(x-y));
    same(ciuki_sf_single_mul(a,b),op_bits(x*y)); same(ciuki_sf_single_div(a,b),op_bits(x/y));
    uint64_t dx = ciuki_sf_from_single(a), dy = ciuki_sf_from_single(b);
    int expected = x != x || y != y ? 2 : x < y ? -1 : x > y ? 1 : 0;
    assert(ciuki_sf_compare(dx, dy) == expected);
    /* Covers the exact widening/comparison and float-to-int operations
     * used by the new i386 compiler-runtime entry points. */
    if (x >= -2147483648.0 && x < 2147483648.0) assert(ciuki_sf_to_int(dx) == (int32_t)x);
}
static void convert(uint64_t u)
{ double d; memcpy(&d,&u,8); volatile float f=(float)d; same(ciuki_sf_to_single(u),op_bits(f)); }
static void operations(void)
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
    puts("xddx soft binary32 differential PASS");
}

int main(void)
{
    bridge();
    operations();
    return 0;
}
