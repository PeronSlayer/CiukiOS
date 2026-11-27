/* Independent native arithmetic checks every instrumented divide/remainder.
 * Loop counts model the old/new algorithms; word DIV counts are upper bounds
 * (the second divide is needed only for a large high word), not timings. */
#include <assert.h>
#include <stdio.h>
#define __udivdi3 fast_udiv
#define __divdi3 fast_sdiv
#define __umoddi3 fast_umod
#define __moddi3 fast_smod
#include "../../src/kernel/lib/divdi3.c"
static uint64_t calls,old_steps,new_steps,word_divides;
void cost_reset(void) { calls=old_steps=new_steps=word_divides=0; }
/* fx-t34: 64-bit division helper calls since the last reset. */
uint64_t cost_calls(void) { return calls; }
void cost_report(unsigned w,unsigned h,unsigned format,unsigned phase)
{
    printf("DIVCOST width=%u height=%u format=%u phase=%u calls=%llu old_steps=%llu new_steps=%llu word_divides=%llu\n",
        w,h,format,phase,(unsigned long long)calls,(unsigned long long)old_steps,
        (unsigned long long)new_steps,(unsigned long long)word_divides);
}
static void count(uint64_t n,uint64_t d)
{
    calls++; assert(d);
    if ((n>>32) || (d>>32)) old_steps+=64;
    if (n<d || !(d&(d-1))) return;
    unsigned shift=(uint32_t)d ? (unsigned)__builtin_ctz((uint32_t)d) :
        32u+(unsigned)__builtin_ctz((uint32_t)(d>>32));
    n>>=shift; d>>=shift;
    if (!(d>>32)) word_divides+=2;
    else new_steps+=high_bit(n)-high_bit(d)+1;
}
uint64_t cost_udiv(uint64_t n,uint64_t d)
{ count(n,d); uint64_t q=fast_udiv(n,d); assert(q==n/d); return q; }
uint64_t cost_umod(uint64_t n,uint64_t d)
{ count(n,d); uint64_t r=fast_umod(n,d); assert(r==n%d); return r; }
int64_t cost_sdiv(int64_t n,int64_t d)
{
    count(n<0 ? 0-(uint64_t)n : (uint64_t)n,d<0 ? 0-(uint64_t)d : (uint64_t)d);
    int64_t q=fast_sdiv(n,d); assert(q==n/d); return q;
}
int64_t cost_smod(int64_t n,int64_t d)
{
    count(n<0 ? 0-(uint64_t)n : (uint64_t)n,d<0 ? 0-(uint64_t)d : (uint64_t)d);
    int64_t r=fast_smod(n,d); assert(r==n%d); return r;
}
