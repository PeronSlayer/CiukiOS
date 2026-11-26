/* Differential evidence for the imported fdlibm operation used by the PLL.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
extern double xddx_log(double);
extern double xddx_rint(double);
static uint64_t bits(double d) { union { double d; uint64_t u; } b = {.d = d}; return b.u; }
int main(void)
{
    /* Every default-mode PLL argument plus dense positive clock ratios. */
    for (unsigned i = 1; i < 200000; i++) {
        double x = (double)i / 997.0;
        uint64_t a = bits(log(x)), b = bits(xddx_log(x));
        assert((a > b ? a - b : b - a) <= 1);
    }
    assert(xddx_log(1.0) == 0);
    assert(isinf(xddx_log(0.0)) && signbit(xddx_log(0.0)));
    assert(isnan(xddx_log(-1.0)) && isinf(xddx_log(INFINITY)));
    uint64_t state = 0xabc123456789defull;
    for (unsigned i = 0; i < 200000; i++) {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        union { uint64_t u; double d; } x = {.u = state};
        double a = nearbyint(x.d), b = xddx_rint(x.d);
        assert((isnan(a) && isnan(b)) || bits(a) == bits(b));
    }
    for (int i = -10000; i < 10000; i++) {
        double x = (double)i / 2;
        assert(bits(nearbyint(x)) == bits(xddx_rint(x)));
    }
    puts("xddx fdlibm log: 199999 differential values, <= 1 ULP PASS");
    puts("xddx rint (newlib s_rint.c, the one implementation): 220000 random/tie/integral values, exact bits PASS");
    return 0;
}
