/* SavageCalcClock's rational arithmetic port. See PATCHES.md P3.
 * Inputs/outputs and search order are upstream's. BASE_FREQ = 14.31818 MHz.
 * SPDX-License-Identifier: MIT */
static void SavageCalcClock(long freq, int min_m, int min_n1, int max_n1,
                           int min_n2, int max_n2, long freq_min,
                           long freq_max, unsigned int *mdiv,
                           unsigned int *ndiv, unsigned int *r)
{
    uint64_t f = (uint64_t)freq * 100, den = 1;
    const uint64_t base = 1431818;
    uint64_t lo = (uint64_t)freq_min * 100;
    uint64_t hi = (uint64_t)freq_max * 100;
    unsigned best_m = 127, best_n = 18, best_r = 2;
    if (f * (1u << max_n2) < lo) { f = lo; den = 1u << max_n2; }
    if (f * (1u << min_n2) > hi * den) { f = hi; den = 1u << min_n2; }
    uint64_t best_diff = f, best_div = 1;
    for (int n2 = min_n2; n2 <= max_n2; n2++) {
        for (int n1 = min_n1 + 2; n1 <= max_n1 + 2; n1++) {
            uint64_t scaled = f * (unsigned)n1 * (1u << n2);
            unsigned m = (unsigned)((scaled + base * den / 2) / (base * den));
            if (m < (unsigned)min_m + 2 || m > 129) continue;
            if (m * base < lo * (unsigned)n1 || m * base > hi * (unsigned)n1) continue;
            uint64_t actual = m * base * den;
            uint64_t diff = scaled > actual ? scaled - actual : actual - scaled;
            uint64_t divisor = (unsigned)n1 * (1u << n2);
            if (diff * best_div < best_diff * divisor) {
                best_diff = diff; best_div = divisor;
                best_m = m; best_n = (unsigned)n1; best_r = (unsigned)n2;
            }
        }
    }
    *mdiv = best_m - 2;
    *ndiv = best_n - 2;
    *r = best_r;
}
