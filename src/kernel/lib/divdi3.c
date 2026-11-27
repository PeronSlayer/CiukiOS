/* 64-bit division helpers required by clang on i386
 * (docs/design/execution-abi.md, "Runtime helpers"). Shift-subtract,
 * using only 32-bit operations so no helper calls itself.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>

/* Native double-word / word division. hi < d makes DIV's quotient fit.
 * Splitting an arbitrary numerator into two such divisions avoids recursive
 * compiler helpers on i386. The x86-64 host tests execute the same DIV. */
static uint32_t div_word(uint32_t hi, uint32_t lo, uint32_t d, uint32_t *rem)
{
#if defined(__i386__) || defined(__x86_64__)
    uint32_t q, r;
    __asm__("divl %4" : "=a"(q), "=d"(r) : "a"(lo), "d"(hi), "rm"(d) : "cc");
    *rem=r;
    return q;
#else
    uint64_t n=((uint64_t)hi<<32)|lo;
    *rem=(uint32_t)(n%d);
    return (uint32_t)(n/d);
#endif
}
static unsigned high_bit(uint64_t n)
{
    uint32_t hi=(uint32_t)(n>>32);
    return hi ? 63u-(unsigned)__builtin_clz(hi) : 31u-(unsigned)__builtin_clz((uint32_t)n);
}
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem)
{
    if (d == 0) {
        /* Division by zero is a kernel bug: trap like the hardware does. */
        __asm__ volatile("ud2");
    }
    if (n<d) { if (rem) *rem=n; return 0; }
    if (!(d&(d-1))) {
        unsigned shift=(uint32_t)d ? (unsigned)__builtin_ctz((uint32_t)d) :
            32u+(unsigned)__builtin_ctz((uint32_t)(d>>32));
        if (rem) *rem=n&(d-1);
        return n>>shift;
    }
    /* Removing factors of two from the divisor preserves the quotient:
     * floor(n / (d' * 2^s)) == floor((n >> s) / d'). Save the discarded
     * numerator bits for the exact remainder. Fixed-point denominators in
     * the 3D oracle then usually fit a native word. */
    unsigned shift=(uint32_t)d ? (unsigned)__builtin_ctz((uint32_t)d) :
        32u+(unsigned)__builtin_ctz((uint32_t)(d>>32));
    uint64_t tail=n&(((uint64_t)1<<shift)-1);
    n>>=shift; d>>=shift;
    uint64_t q=0;
    if (!(d>>32)) {
        uint32_t dd=(uint32_t)d, hi=(uint32_t)(n>>32), r;
        uint32_t qhi=0;
        if (hi>=dd) { qhi=hi/dd; hi%=dd; }
        uint32_t qlo=div_word(hi,(uint32_t)n,dd,&r);
        q=((uint64_t)qhi<<32)|qlo;
        n=r;
    } else {
        /* n >= d > 0. Align without overflow; at most 32 iterations when
         * the divisor still has a high word. No 64-bit division is emitted. */
        unsigned bits=high_bit(n)-high_bit(d);
        uint64_t aligned=d<<bits;
        for (;;) {
            if (n>=aligned) { n-=aligned; q|=(uint64_t)1<<bits; }
            if (!bits) break;
            bits--; aligned>>=1;
        }
    }
    if (rem) *rem=(n<<shift)|tail;
    return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d) { return udivmod64(n, d, 0); }

uint64_t __umoddi3(uint64_t n, uint64_t d)
{
    uint64_t r;
    udivmod64(n, d, &r);
    return r;
}

/* Magnitudes and sign application use unsigned arithmetic, which is
 * defined for INT64_MIN. INT64_MIN / -1 cannot be represented: this helper
 * wraps to INT64_MIN, whereas the hardware IDIV would raise #DE. */
int64_t __divdi3(int64_t n, int64_t d)
{
    int neg = 0;
    uint64_t un = (uint64_t)n, ud = (uint64_t)d;
    if (n < 0) { un = (uint64_t)0 - un; neg ^= 1; }
    if (d < 0) { ud = (uint64_t)0 - ud; neg ^= 1; }
    uint64_t q = udivmod64(un, ud, 0);
    return (int64_t)(neg ? (uint64_t)0 - q : q);
}

int64_t __moddi3(int64_t n, int64_t d)
{
    int neg = n < 0;
    uint64_t un = (uint64_t)n, ud = (uint64_t)d, r;
    if (n < 0) un = (uint64_t)0 - un;
    if (d < 0) ud = (uint64_t)0 - ud;
    udivmod64(un, ud, &r);
    return (int64_t)(neg ? (uint64_t)0 - r : r);
}
