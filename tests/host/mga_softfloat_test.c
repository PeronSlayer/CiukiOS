/* Differential checks for the binary32 conversion MGA adds to xddx; MIT. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
uint32_t ciuki_sf_to_single(uint64_t);
uint64_t ciuki_sf_from_single(uint32_t);
static uint64_t random_state=0x536f6674466c6f61ull;
static uint64_t next(void){random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;return random_state;}
static void check(uint64_t bits)
{
    volatile double d;memcpy((void *)&d,&bits,8);volatile float f=(float)d;
    uint32_t want;memcpy(&want,(const void *)&f,4);uint32_t got=ciuki_sf_to_single(bits);
    if((want&0x7f800000)==0x7f800000 && (want&0x7fffff))assert((got&0x7f800000)==0x7f800000 && (got&0x7fffff));
    else assert(got==want);
}
int main(void)
{
    const uint32_t edges[]={0,0x80000000,1,0x7fffff,0x800000,0x7f7fffff,0x7f800000,0xff800000,0x7fc00001};
    for(unsigned i=0;i<sizeof(edges)/sizeof(*edges);i++)check(ciuki_sf_from_single(edges[i]));
    for(unsigned i=0;i<300000;i++){
        check(next());uint32_t f=(uint32_t)next();uint64_t d=ciuki_sf_from_single(f);check(d);check(d+1);if(d)check(d-1);
    }
    puts("MGA binary64-to-binary32: edges, gradual underflow and 1.2 million CPU comparisons PASS");return 0;
}
