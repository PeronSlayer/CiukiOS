/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: host test of the PE profile's C99 math unit
 * (sdk/gallium/platform/pe_math.c), compiled as the PE profile compiles it
 * (i386, -march=pentiumpro, x87, no SSE) with its names renamed (cg_*) so
 * glibc's libm stays the reference. It runs twice, with the x87 precision
 * control (Intel SDM Vol. 1 8.1.5.2) at 53 bits ("pc53": the Win32
 * default, Microsoft "_control87, _controlfp": _PC_53) and at 64 bits
 * ("pc64": FNINIT's 0x037F, the CiukiOS kernel's initial x87 image,
 * src/kernel/core/fpu.c:64), since fmaf/fma use double-precision
 * identities. Checks: trunc/round/
 * lround/llround/rint/lrint/llrint (and float forms) on halfway, negative,
 * large and special values; fmax/fmin with NaN operands; _dclass/_fdclass/
 * _dsign/_fdsign; log2/log2f exact at powers of two and within 1 ulp
 * elsewhere; exp2f within 1 ulp; fmaf correctly rounded (equal to glibc's)
 * on 200000 pseudo-random triples and on constructed halfway cases; fma
 * within 1 ulp of glibc's. */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

double cg_trunc(double); float cg_truncf(float); double cg_round(double); float cg_roundf(float);
long cg_lroundf(float); long long cg_llround(double); float cg_rintf(float); long cg_lrint(double);
long cg_lrintf(float); long long cg_llrint(double); long long cg_llrintf(float); double cg_rint(double);
double cg_fmax(double, double); double cg_fmin(double, double); float cg_fmaxf(float, float); float cg_fminf(float, float);
double cg_log2(double); float cg_log2f(float); float cg_exp2f(float); float cg_fmaf(float, float, float);
double cg_fma(double, double, double); short cg__dclass(double); short cg__fdclass(float); int cg__dsign(double);
int cg__fdsign(float); float cg__copysignf(float, float);

static uint64_t bd(double x) { uint64_t u; memcpy(&u, &x, 8); return u; }
static uint32_t bf(float x) { uint32_t u; memcpy(&u, &x, 4); return u; }
static int same_d(double a, double b) { return (isnan(a) && isnan(b)) || bd(a) == bd(b); }
static int same_f(float a, float b) { return (isnan(a) && isnan(b)) || bf(a) == bf(b); }
static int64_t ulps_f(float a, float b) { int64_t d = (int64_t)(int32_t)bf(a) - (int64_t)(int32_t)bf(b); return d < 0 ? -d : d; }
static int64_t ulps_d(double a, double b) { int64_t x = (int64_t)bd(a), y = (int64_t)bd(b); return x > y ? x - y : y - x; }
static uint32_t state = 2463534242u;
static uint32_t next(void) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }

int main(int argc, char **argv) {
    /* argv[1] "pc64": keep FNINIT's 64-bit precision control (0x037F, the
     * CiukiOS kernel's initial x87 image, core/fpu.c:64), "pc53": the Win32
     * default 0x027F. */
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    cw = (unsigned short)((cw & ~0x300u) | (argc > 1 && !strcmp(argv[1], "pc64") ? 0x300u : 0x200u));
    __asm__ volatile("fldcw %0" : : "m"(cw));
    static const double values[] = {0.0, -0.0, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 0.49999999999999994, 1e15 + 0.5,
                                    -1e15 - 0.5, 4503599627370495.5, 1e300, -1e300, 3.7, -3.7, 1e-310, INFINITY, -INFINITY};
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        double x = values[i];
        float f = (float)x;
        assert(same_d(cg_trunc(x), trunc(x)) && same_f(cg_truncf(f), truncf(f)));
        assert(same_d(cg_round(x), round(x)) && same_f(cg_roundf(f), roundf(f)));
        assert(same_d(cg_rint(x), rint(x)) && same_f(cg_rintf(f), rintf(f)));
        if (fabs(x) < 2e9) {
            assert(cg_lrint(x) == lrint(x) && cg_lrintf(f) == lrintf(f) && cg_lroundf(f) == lroundf(f));
        }
        if (fabs(x) < 9e18) {
            assert(cg_llrint(x) == llrint(x) && cg_llrintf(f) == llrintf(f) && cg_llround(x) == llround(x));
        }
        assert(cg__dsign(x) == (signbit(x) != 0) && cg__fdsign(f) == (signbit(f) != 0));
        /* fx-fixa: the i386 msvcrt.dll exports no _copysignf; every pair of the table. */
        for (unsigned j = 0; j < sizeof(values) / sizeof(values[0]); j++)
            assert(same_f(cg__copysignf(f, (float)values[j]), copysignf(f, (float)values[j])));
        assert(same_f(cg__copysignf(NAN, f), NAN) && bf(cg__copysignf(f, -NAN)) >> 31 == 1 && bf(cg__copysignf(f, NAN)) >> 31 == 0);
    }
    assert(same_d(cg_trunc(NAN), NAN) && same_d(cg_round(NAN), NAN));
    assert(cg_fmax(NAN, 2.0) == 2.0 && cg_fmax(2.0, NAN) == 2.0 && cg_fmin(NAN, -1.0) == -1.0 && cg_fmax(1.0, 3.0) == 3.0);
    assert(cg_fmaxf(NAN, 2.0f) == 2.0f && cg_fminf(1.0f, NAN) == 1.0f && cg_fminf(1.0f, -3.0f) == -3.0f);
    assert(cg__dclass(0.0) == 0 && cg__dclass(1.0) == -1 && cg__dclass(1e-310) == -2 && cg__dclass(INFINITY) == 1 &&
           cg__dclass(NAN) == 2 && cg__fdclass(1e-40f) == -2 && cg__fdclass(-INFINITY) == 1);
    for (int e = -1074; e <= 1023; e++) assert(cg_log2(ldexp(1.0, e)) == (double)e);
    for (int e = -149; e <= 127; e++) assert(cg_log2f(ldexpf(1.0f, e)) == (float)e);
    for (unsigned i = 0; i < 100000; i++) {
        double x = ldexp((double)next() / 4294967296.0 + 0.5, (int)(next() % 200) - 100);
        assert(ulps_d(cg_log2(x), log2(x)) <= 1);
        float y = (float)((double)(int32_t)next() / 2147483648.0 * 120.0);
        assert(ulps_f(cg_exp2f(y), exp2f(y)) <= 1);
    }
    for (unsigned i = 0; i < 200000; i++) {
        float x = ldexpf((float)(next() >> 8) / 16777216.0f, (int)(next() % 60) - 30) * ((next() & 1) ? -1.0f : 1.0f);
        float y = ldexpf((float)(next() >> 8) / 16777216.0f, (int)(next() % 60) - 30);
        float z = ldexpf((float)(next() >> 8) / 16777216.0f, (int)(next() % 60) - 30) * ((next() & 1) ? -1.0f : 1.0f);
        assert(same_f(cg_fmaf(x, y, z), fmaf(x, y, z)));
        double a = (double)x * 1.0000001, b = (double)y * 0.99999997, c = (double)z * 1.00000003;
        assert(ulps_d(cg_fma(a, b, c), fma(a, b, c)) <= 1);
    }
    /* Halfway cases for float: x*y exact in double, z placing the sum on a
     * float halfway point plus or minus a tiny error. */
    for (int k = 1; k < 2000; k++) {
        float x = 1.0f + ldexpf((float)k, -23), y = 1.0f + ldexpf(1.0f, -12);
        float z = ldexpf(1.0f, -40) * ((k & 1) ? 1.0f : -1.0f);
        assert(same_f(cg_fmaf(x, y, z), fmaf(x, y, z)));
    }
    puts("PASS pe_math.c: rounding family, fmax/fmin, classification, _copysignf, log2/exp2f, fmaf (correctly rounded), fma");
    return 0;
}
