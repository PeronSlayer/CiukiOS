/* Differential checks for the single-precision operations used by RMX and
 * EDID, and unsigned conversion. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
uint32_t ciuki_sf_to_single(uint64_t);
uint32_t ciuki_sf_single_mul(uint32_t,uint32_t);
uint32_t ciuki_sf_single_div(uint32_t,uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t,uint32_t);
uint32_t ciuki_sf_to_uint(uint64_t);
double xddx_rint(double);
static uint64_t state=0x1020304050607080ull;
static uint64_t next(void){state^=state<<13;state^=state>>7;state^=state<<17;return state;}
static uint32_t bits(float f){uint32_t v;memcpy(&v,&f,4);return v;}
static float value(uint32_t v){float f;memcpy(&f,&v,4);return f;}
static void equal(uint32_t actual,uint32_t want)
{
    if((want&0x7fffffff)>0x7f800000u){if((actual&0x7fffffff)>0x7f800000u)return;}
    if(actual!=want){fprintf(stderr,"binary32 got %08x want %08x\n",actual,want);exit(1);}
}
int main(void)
{
    for(unsigned i=0;i<500000;i++) {
        uint32_t a=next(),b=next();volatile float x=value(a),y=value(b);
        equal(ciuki_sf_single_mul(a,b),bits(x*y));equal(ciuki_sf_single_div(a,b),bits(x/y));equal(ciuki_sf_single_sub(a,b),bits(x-y));
        double round_input=(double)(int32_t)next()/1024.0;
        int64_t integral=(int64_t)round_input;double expected=(double)integral,frac=round_input-expected;
        if(frac>0.5 || (frac==0.5 && (integral&1)))expected+=1.0;
        if(frac< -0.5 || (frac== -0.5 && (integral&1)))expected-=1.0;
        if(expected==0 && round_input<0)expected=-0.0;
        double actual=xddx_rint(round_input);
        if(memcmp(&actual,&expected,8)){fprintf(stderr,"rint mismatch\n");return 1;}
        uint64_t raw=next();double d;memcpy(&d,&raw,8);volatile double v=d;
        equal(ciuki_sf_to_single(raw),bits((float)v));
        if(v>=0 && v<4294967296.0 && ciuki_sf_to_uint(raw)!=(uint32_t)v)return 1;
    }
    puts("binary32, unsigned conversions and nearest/even rint: 500000 differential samples PASS");return 0;
}
