/* xddx: IEEE 754 binary64 arithmetic in integer code, for DDX drivers that
 * compute in `double`. SPDX-License-Identifier: MIT
 *
 * X.Org drivers compute PLL dividers and clock factors in floating point
 * (for example xf86-video-s3virge s3v_dac.c S3VCommonCalcClock). The CiukiOS
 * kernel is built without any FPU or SSE code (-mno-80387), so the compiler
 * turns those operations into the run-time calls below. They implement
 * round-to-nearest-even exactly (no exception flags, no rounding mode), so a
 * driver computes the values it computes on an SSE2 host, unmodified. The
 * algorithms are the classic integer ones (separate sign, exponent and
 * significand, guard bits with a sticky bit, one final rounding step); the
 * host test compares every operation with the processor's own arithmetic,
 * and each driver's register-sequence digests are compared between a native
 * and a soft-float build.
 *
 * The ciuki_sf_* functions work on bit patterns and are what the host test
 * calls. The __*df* wrappers exist only in the freestanding build, where the
 * driver's combined object keeps them local (build.py): no other kernel code
 * can start using floating point through them. */
#include <stdint.h>

#define SIGN 0x8000000000000000ull
#define FRAC 0x000fffffffffffffull
#define HIDDEN 0x0010000000000000ull
#define QNAN 0x7ff8000000000000ull

static int exponent(uint64_t a) { return (int)(a >> 52) & 0x7ff; }
static int is_nan(uint64_t a) { return exponent(a) == 0x7ff && (a & FRAC); }
static uint64_t pack(uint64_t sign, int exp, uint64_t sig) { return sign + ((uint64_t)exp << 52) + sig; }
static int clz64(uint64_t v)
{
    int n = 0;
    if (!v) return 64;
    while (!(v & SIGN)) { v <<= 1; n++; }
    return n;
}
/* Shift right, keeping any lost bit in bit 0. */
static uint64_t shift_jam(uint64_t v, int count)
{
    if (count <= 0) return v;
    if (count >= 64) return v != 0;
    return (v >> count) | ((v << (64 - count)) != 0);
}
/* sig: leading one at bit 62, ten rounding bits below the result. */
static uint64_t round_pack(uint64_t sign, int exp, uint64_t sig)
{
    if (exp >= 0x7fd) {
        if (exp > 0x7fd || (exp == 0x7fd && (int64_t)(sig + 0x200) < 0)) return pack(sign, 0x7ff, 0);
    } else if (exp < 0) {
        sig = shift_jam(sig, -exp);
        exp = 0;
    }
    unsigned bits = (unsigned)sig & 0x3ff;
    sig = (sig + 0x200) >> 10;
    if (bits == 0x200) sig &= ~1ull; /* tie: even */
    if (!sig) exp = 0;
    return pack(sign, exp, sig);
}
static uint64_t normalize_round_pack(uint64_t sign, int exp, uint64_t sig)
{
    int shift = clz64(sig) - 1;
    return round_pack(sign, exp - shift, sig << shift);
}
static void normalize_subnormal(uint64_t sig, int *exp, uint64_t *out)
{
    int shift = clz64(sig) - 11;
    *out = sig << shift;
    *exp = 1 - shift;
}
static uint64_t add_magnitudes(uint64_t a, uint64_t b, uint64_t sign)
{
    uint64_t as = (a & FRAC) << 9, bs = (b & FRAC) << 9, sig;
    int ae = exponent(a), be = exponent(b), diff = ae - be, exp;
    if (diff > 0) {
        if (ae == 0x7ff) return a;
        if (!be) diff--; else bs |= 0x2000000000000000ull;
        bs = shift_jam(bs, diff);
        exp = ae;
    } else if (diff < 0) {
        if (be == 0x7ff) return pack(sign, 0x7ff, 0);
        if (!ae) diff++; else as |= 0x2000000000000000ull;
        as = shift_jam(as, -diff);
        exp = be;
    } else {
        if (ae == 0x7ff) return a;
        if (!ae) return pack(sign, 0, (as + bs) >> 9);
        return round_pack(sign, ae, 0x4000000000000000ull + as + bs);
    }
    as |= 0x2000000000000000ull;
    sig = (as + bs) << 1;
    exp--;
    if ((int64_t)sig < 0) { sig = as + bs; exp++; }
    return round_pack(sign, exp, sig);
}
static uint64_t sub_magnitudes(uint64_t a, uint64_t b, uint64_t sign)
{
    uint64_t as = (a & FRAC) << 10, bs = (b & FRAC) << 10;
    int ae = exponent(a), be = exponent(b), diff = ae - be;
    if (diff > 0) {
        if (ae == 0x7ff) return a;
        if (!be) diff--; else bs |= 0x4000000000000000ull;
        bs = shift_jam(bs, diff);
        as |= 0x4000000000000000ull;
        return normalize_round_pack(sign, ae - 1, as - bs);
    }
    if (diff < 0) {
        if (be == 0x7ff) return pack(sign ^ SIGN, 0x7ff, 0);
        if (!ae) diff++; else as |= 0x4000000000000000ull;
        as = shift_jam(as, -diff);
        bs |= 0x4000000000000000ull;
        return normalize_round_pack(sign ^ SIGN, be - 1, bs - as);
    }
    if (ae == 0x7ff) return QNAN; /* infinity - infinity */
    if (!ae) ae = be = 1;
    if (bs < as) return normalize_round_pack(sign, ae - 1, as - bs);
    if (as < bs) return normalize_round_pack(sign ^ SIGN, be - 1, bs - as);
    return 0; /* exact zero is positive in round-to-nearest */
}
uint64_t ciuki_sf_add(uint64_t a, uint64_t b)
{
    if (is_nan(a) || is_nan(b)) return QNAN;
    return (a ^ b) & SIGN ? sub_magnitudes(a, b, a & SIGN) : add_magnitudes(a, b, a & SIGN);
}
uint64_t ciuki_sf_sub(uint64_t a, uint64_t b)
{
    if (is_nan(a) || is_nan(b)) return QNAN;
    return (a ^ b) & SIGN ? add_magnitudes(a, b, a & SIGN) : sub_magnitudes(a, b, a & SIGN);
}
static void multiply(uint64_t a, uint64_t b, uint64_t *high, uint64_t *low)
{
    uint64_t al = (uint32_t)a, ah = a >> 32, bl = (uint32_t)b, bh = b >> 32;
    uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint64_t middle = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;
    *low = (middle << 32) | (uint32_t)ll;
    *high = hh + (lh >> 32) + (hl >> 32) + (middle >> 32);
}
uint64_t ciuki_sf_mul(uint64_t a, uint64_t b)
{
    uint64_t sign = (a ^ b) & SIGN, as = a & FRAC, bs = b & FRAC, high, low;
    int ae = exponent(a), be = exponent(b);
    if (is_nan(a) || is_nan(b)) return QNAN;
    if (ae == 0x7ff) return !be && !bs ? QNAN : pack(sign, 0x7ff, 0);
    if (be == 0x7ff) return !ae && !as ? QNAN : pack(sign, 0x7ff, 0);
    if (!ae) { if (!as) return sign; normalize_subnormal(as, &ae, &as); }
    if (!be) { if (!bs) return sign; normalize_subnormal(bs, &be, &bs); }
    int exp = ae + be - 0x3ff;
    multiply((as | HIDDEN) << 10, (bs | HIDDEN) << 11, &high, &low);
    high |= low != 0;
    if ((int64_t)(high << 1) >= 0) { high <<= 1; exp--; }
    return round_pack(sign, exp, high);
}
uint64_t ciuki_sf_div(uint64_t a, uint64_t b)
{
    uint64_t sign = (a ^ b) & SIGN, as = a & FRAC, bs = b & FRAC;
    int ae = exponent(a), be = exponent(b);
    if (is_nan(a) || is_nan(b)) return QNAN;
    if (ae == 0x7ff) return be == 0x7ff ? QNAN : pack(sign, 0x7ff, 0);
    if (be == 0x7ff) return sign;
    if (!be) {
        if (!bs) return !ae && !as ? QNAN : pack(sign, 0x7ff, 0);
        normalize_subnormal(bs, &be, &bs);
    }
    if (!ae) { if (!as) return sign; normalize_subnormal(as, &ae, &as); }
    int exp = ae - be + 0x3fd;
    as = (as | HIDDEN) << 10;
    bs = (bs | HIDDEN) << 11;
    if (bs <= as + as) { as >>= 1; exp++; }
    /* quotient = floor(as * 2^64 / bs), as < bs: restoring division. */
    uint64_t quotient = 0, rest = as;
    for (int i = 0; i < 64; i++) {
        int carry = (int)(rest >> 63);
        rest <<= 1;
        quotient <<= 1;
        if (carry || rest >= bs) { rest -= bs; quotient |= 1; }
    }
    quotient |= rest != 0;
    return round_pack(sign, exp, quotient);
}
/* -1, 0, 1, or 2 when unordered. */
int ciuki_sf_compare(uint64_t a, uint64_t b)
{
    if (is_nan(a) || is_nan(b)) return 2;
    if (!((a | b) << 1)) return 0; /* +0 and -0 */
    if ((a ^ b) & SIGN) return a & SIGN ? -1 : 1;
    if (a == b) return 0;
    return ((a < b) != !!(a & SIGN)) ? -1 : 1;
}
int32_t ciuki_sf_to_int(uint64_t a)
{
    int exp = exponent(a) - 0x3ff;
    if (exp < 0) return 0;
    if (exp >= 31) { /* out of range, including NaN: saturate (libgcc) */
        if (is_nan(a)) return 0;
        return a & SIGN ? INT32_MIN : INT32_MAX;
    }
    uint32_t magnitude = (uint32_t)(((a & FRAC) | HIDDEN) >> (52 - exp));
    return a & SIGN ? (int32_t)(0u - magnitude) : (int32_t)magnitude;
}
uint64_t ciuki_sf_from_uint(uint32_t v)
{
    if (!v) return 0;
    int shift = clz64(v) - 11; /* leading one to bit 52 */
    return pack(0, 0x3ff + 52 - shift, ((uint64_t)v << shift) & FRAC);
}
uint64_t ciuki_sf_from_int(int32_t v)
{
    return v < 0 ? ciuki_sf_from_uint(0u - (uint32_t)v) | SIGN : ciuki_sf_from_uint((uint32_t)v);
}

/* binary32 -> binary64 is exact: the X server's float fields (DisplayModeRec
 * HSync, VRefresh) widened for comparison (xf86-video-mach64 atipreinit.c,
 * atiprint.c). NaN stays a quiet NaN with its payload's top bits. */
uint64_t ciuki_sf_from_single(uint32_t f)
{
    uint64_t sign = (uint64_t)(f >> 31) << 63;
    int exp = (int)(f >> 23) & 0xff;
    uint32_t frac = f & 0x7fffffu;
    if (exp == 0xff) return sign | 0x7ff0000000000000ull | (frac ? QNAN | (uint64_t)frac << 29 : 0);
    if (!exp) {
        if (!frac) return sign;
        int shift = 0; /* subnormal: normalise into the wider exponent range */
        while (!(frac & 0x800000u)) { frac <<= 1; shift++; }
        return pack(sign, 0x3ff - 126 - shift, (uint64_t)(frac & 0x7fffffu) << 29);
    }
    return pack(sign, exp - 127 + 0x3ff, (uint64_t)frac << 29);
}

/* int32 -> binary32, rounded to nearest, ties to even (the C conversion in
 * xf86-video-tdfx allocateMemory's "(float)pTDFX->texSize" message). */
uint32_t ciuki_sf_single_from_int(int32_t v)
{
    if (!v) return 0;
    uint32_t sign = v < 0 ? 0x80000000u : 0, m = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    int top = 31;
    while (!(m >> top)) top--;
    int exp = top + 127;
    if (top <= 23) return sign | (uint32_t)exp << 23 | ((m << (23 - top)) & 0x7fffffu);
    unsigned drop = (unsigned)(top - 23);
    uint32_t kept = m >> drop, rest = m & ((1u << drop) - 1u), half = 1u << (drop - 1);
    if (rest > half || (rest == half && (kept & 1u))) {
        kept++;
        if (kept >> 24) { kept >>= 1; exp++; }
    }
    return sign | (uint32_t)exp << 23 | (kept & 0x7fffffu);
}

/* binary64 -> binary32, rounded to nearest, ties to even; overflow gives
 * infinity, results below the binary32 normal range are subnormal or zero, a
 * NaN stays a quiet NaN with the top bits of its payload. The binary32
 * operations below compute exactly in binary64 or round once there and then
 * round here: with 53 >= 2 * 24 + 2 significand bits that double rounding
 * equals a single correct rounding for +, -, * and / (S. A. Figueroa, "When
 * is double rounding innocuous?", ACM SIGNUM Newsletter 30(3), 1995). Used
 * by xf86-video-vmware vmwaremodes.c vmwareAddDefaultMode ("dynamic.Clock =
 * dynamic.VRefresh * dynamic.VTotal * dynamic.HTotal / 1000", a float field;
 * fx-svga round 2). */
uint32_t ciuki_sf_to_single(uint64_t a)
{
    uint32_t sign = (uint32_t)(a >> 32) & 0x80000000u;
    int exp = exponent(a);
    uint64_t frac = a & FRAC;
    if (exp == 0x7ff) return sign | 0x7f800000u | (frac ? 0x400000u | (uint32_t)(frac >> 29) : 0u);
    if (!exp) return sign; /* binary64 subnormals: below half the least binary32 subnormal */
    int e = exp - 0x3ff + 127, shift = 29, field = e - 1;
    if (e >= 0xff) return sign | 0x7f800000u;
    if (e < 1) { shift += 1 - e; field = 0; }
    if (shift >= 54) return sign; /* less than half the least subnormal */
    uint64_t sig = frac | HIDDEN, kept = sig >> shift, rest = sig & ((1ull << shift) - 1u), half = 1ull << (shift - 1);
    if (rest > half || (rest == half && (kept & 1u))) kept++;
    /* the hidden bit (or a subnormal's carry into it) adds one to the field */
    uint64_t bits = ((uint64_t)field << 23) + kept;
    return bits >= 0x7f800000u ? sign | 0x7f800000u : sign | (uint32_t)bits;
}
uint32_t ciuki_sf_single_add(uint32_t a, uint32_t b)
{ return ciuki_sf_to_single(ciuki_sf_add(ciuki_sf_from_single(a), ciuki_sf_from_single(b))); }
uint32_t ciuki_sf_single_sub(uint32_t a, uint32_t b)
{ return ciuki_sf_to_single(ciuki_sf_sub(ciuki_sf_from_single(a), ciuki_sf_from_single(b))); }
uint32_t ciuki_sf_single_mul(uint32_t a, uint32_t b)
{ return ciuki_sf_to_single(ciuki_sf_mul(ciuki_sf_from_single(a), ciuki_sf_from_single(b))); }
uint32_t ciuki_sf_single_div(uint32_t a, uint32_t b)
{ return ciuki_sf_to_single(ciuki_sf_div(ciuki_sf_from_single(a), ciuki_sf_from_single(b))); }
/* binary64 -> uint32, truncated; negative, NaN and below-one inputs give 0,
 * above-range inputs saturate (fx-ddxsis). */
uint32_t ciuki_sf_to_uint(uint64_t a)
{
    int e = exponent(a) - 1023;
    if ((a & SIGN) || e < 0 || is_nan(a)) return 0;
    if (e > 31) return UINT32_MAX;
    return (uint32_t)(((a & FRAC) | HIDDEN) >> (52 - e));
}
/* binary32 arithmetic (fx-ddxr128 and fx-svga round 2 added the same four
 * operations; one definition each, after ciuki_sf_to_single above). */

uint32_t ciuki_sf_single_from_uint(uint32_t a)
{ return ciuki_sf_to_single(ciuki_sf_from_uint(a)); }

/* 64-bit integer conversions for pixman's compositor (fx-r300 continuation
 * 17, f7-family-radeon-r300 21.27). binary64 -> int64 truncates toward zero
 * (C99 6.3.1.4). A NaN or a value outside the int64 range is undefined in C;
 * it gives INT64_MIN, the "integer indefinite" value the host's own
 * conversion stores (Intel SDM vol. 2A, FIST/FISTP and FISTTP: a NaN or
 * out-of-range source with the invalid-operation exception masked), so the
 * kernel profile and the host oracle agree on the undefined inputs pixman's
 * fuzzers reach. pixman's C2 sites call it
 * through __fixdfdi below, because clang cannot lower that conversion on
 * i686 without x87 (the backend aborts: "Do not know how to soften this
 * operator's operand"). */
int64_t ciuki_sf_to_int64(uint64_t a)
{
    int e = exponent(a) - 0x3ff;
    if (e < 0) return 0;              /* |a| < 1, zero and subnormals */
    if (e >= 63) return INT64_MIN;    /* out of range, infinity, NaN; -2^63 itself is INT64_MIN */
    uint64_t sig = (a & FRAC) | HIDDEN;
    uint64_t magnitude = e >= 52 ? sig << (e - 52) : sig >> (52 - e);
    return a & SIGN ? (int64_t)(0u - magnitude) : (int64_t)magnitude;
}
/* int64 -> binary32 and binary64, rounded to nearest, ties to even (one
 * rounding of the exact integer; never through an intermediate format). */
static uint64_t round_integer(uint64_t m, int bits, int *top)
{
    *top = 63 - clz64(m);
    if (*top < bits) return m << (bits - 1 - *top);
    unsigned drop = (unsigned)(*top - (bits - 1));
    uint64_t kept = m >> drop, rest = drop ? m & ((1ull << drop) - 1u) : 0, half = drop ? 1ull << (drop - 1) : 0;
    if (drop && (rest > half || (rest == half && (kept & 1u)))) {
        kept++;
        if (kept >> bits) { kept >>= 1; ++*top; }
    }
    return kept;
}
uint32_t ciuki_sf_single_from_int64(int64_t v)
{
    if (!v) return 0;
    uint32_t sign = v < 0 ? 0x80000000u : 0;
    int top;
    uint64_t kept = round_integer(v < 0 ? 0u - (uint64_t)v : (uint64_t)v, 24, &top);
    return sign | (uint32_t)(top + 127) << 23 | (uint32_t)(kept & 0x7fffffu);
}
uint64_t ciuki_sf_from_int64(int64_t v)
{
    if (!v) return 0;
    int top;
    uint64_t kept = round_integer(v < 0 ? 0u - (uint64_t)v : (uint64_t)v, 53, &top);
    return pack(v < 0 ? SIGN : 0, 0x3ff + top, kept & FRAC);
}

#if !__STDC_HOSTED__ || defined(CIUKI_SOFTFLOAT_RUNTIME)
/* Compiler run-time interface (libgcc soft-float names and conventions) for
 * i386 without x87: a double argument occupies the same eight stack bytes as
 * a 64-bit integer and a double result returns in EDX:EAX like one. The
 * wrappers are therefore declared on integers: no floating-point type occurs
 * in this file, so the optimiser can never turn a bit test back into a
 * floating-point comparison (that is, into a call to one of these). */
#if !defined(__i386__)
#error "the run-time wrappers assume the i386 soft-float calling convention"
#endif
/* rint is newlib's s_rint.c (xddx/math/rint.c, the one libm of every port,
 * fx-xddxinteg round 2); fabs is the exact builtin of libc/math.h. */
uint64_t __adddf3(uint64_t a, uint64_t b) { return ciuki_sf_add(a, b); }
uint64_t __subdf3(uint64_t a, uint64_t b) { return ciuki_sf_sub(a, b); }
uint64_t __muldf3(uint64_t a, uint64_t b) { return ciuki_sf_mul(a, b); }
uint64_t __divdf3(uint64_t a, uint64_t b) { return ciuki_sf_div(a, b); }
int __fixdfsi(uint64_t a) { return ciuki_sf_to_int(a); }
uint64_t __floatsidf(int v) { return ciuki_sf_from_int(v); }
uint64_t __floatunsidf(unsigned v) { return ciuki_sf_from_uint(v); }
/* Ordered comparisons return a value with the sign of (a - b); unordered
 * operands make "less" comparisons false (1) and "greater" ones false (-1). */
static int order(uint64_t a, uint64_t b, int unordered)
{ int c = ciuki_sf_compare(a, b); return c == 2 ? unordered : c; }
int __ltdf2(uint64_t a, uint64_t b) { return order(a, b, 1); }
int __ledf2(uint64_t a, uint64_t b) { return order(a, b, 1); }
int __eqdf2(uint64_t a, uint64_t b) { return order(a, b, 1); }
int __nedf2(uint64_t a, uint64_t b) { return order(a, b, 1); }
int __gtdf2(uint64_t a, uint64_t b) { return order(a, b, -1); }
int __gedf2(uint64_t a, uint64_t b) { return order(a, b, -1); }
int __unorddf2(uint64_t a, uint64_t b) { return ciuki_sf_compare(a, b) == 2; }
uint64_t __extendsfdf2(uint32_t a) { return ciuki_sf_from_single(a); }
uint32_t __floatsisf(int v) { return ciuki_sf_single_from_int(v); }
/* binary32 arithmetic (fx-svga round 2, see ciuki_sf_to_single). */
uint32_t __addsf3(uint32_t a, uint32_t b) { return ciuki_sf_single_add(a, b); }
uint32_t __subsf3(uint32_t a, uint32_t b) { return ciuki_sf_single_sub(a, b); }
uint32_t __mulsf3(uint32_t a, uint32_t b) { return ciuki_sf_single_mul(a, b); }
uint32_t __divsf3(uint32_t a, uint32_t b) { return ciuki_sf_single_div(a, b); }
int __fixsfsi(uint32_t a) { return ciuki_sf_to_int(ciuki_sf_from_single(a)); }
uint32_t __truncdfsf2(uint64_t a) { return ciuki_sf_to_single(a); }
/* fx-ddxsis: unsigned conversions and binary32 equality. */
unsigned __fixunsdfsi(uint64_t a) { return ciuki_sf_to_uint(a); }
unsigned __fixunssfsi(uint32_t a) { return ciuki_sf_to_uint(ciuki_sf_from_single(a)); }
uint32_t __floatunsisf(unsigned a) { return ciuki_sf_to_single(ciuki_sf_from_uint(a)); }
int __eqsf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), 1); }
int __unordsf2(uint32_t a, uint32_t b) { return ciuki_sf_compare(ciuki_sf_from_single(a), ciuki_sf_from_single(b)) == 2; }
/* binary32 comparisons through the exact widening above. */
int __gtsf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), -1); }
int __gesf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), -1); }
int __ltsf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), 1); }
int __lesf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), 1); }
int __nesf2(uint32_t a, uint32_t b) { return order(ciuki_sf_from_single(a), ciuki_sf_from_single(b), 1); }
/* fx-r300 continuation 17: 64-bit integer conversions (pixman). */
int64_t __fixdfdi(uint64_t a) { return ciuki_sf_to_int64(a); }
uint32_t __floatdisf(int64_t v) { return ciuki_sf_single_from_int64(v); }
uint64_t __floatdidf(int64_t v) { return ciuki_sf_from_int64(v); }
#endif
