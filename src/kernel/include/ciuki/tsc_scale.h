/* fx-q3dm17: TSC cycles to microseconds by multiply and shift, no division.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The Savage owner's clock (owner.c hw_now) converted every reading with
 * three 64-bit divisions by the calibration (cycles / per_ms * 1000 +
 * cycles % per_ms * 1000 / per_ms, three __udivdi3/__umoddi3 helper calls
 * of two word DIVs each) and three ktime_tsc_per_ms() calls. The submission
 * path reads that clock per job, per FIFO chunk and per credit wait: on the
 * T23 q3dm17 segment of boot 147 the kernel's udivmod64 page took about
 * 0.57 ms of CPU a frame (docs/validation/fx-q3dm17.md).
 *
 * Linux converts TSC cycles the same way it is done here: arch/x86/kernel/
 * tsc.c cycles_2_ns() is `ns += mul_u64_u32_shr(cyc, cyc2ns_mul,
 * cyc2ns_shift)`, with the pair chosen once per calibration by
 * kernel/time/clocksource.c clocks_calc_mult_shift() (the largest shift
 * whose rounded `(to << shift + from / 2) / from` still fits 32 bits). The
 * one difference: that search stops at shift 32 because Linux's `to`
 * (NSEC_PER_MSEC) is close to the TSC's kHz; microseconds per millisecond
 * (1000) are about a thousandth of it, so a 32-bit shift would leave only
 * about 22 significant bits in the multiplier (an error near 1 ms an hour).
 * Here the shift may reach 53 and the product is formed to 96 bits as
 * mul_u64_u32_shr does (high word times mult plus the carry of the low
 * word), so the multiplier keeps 32 significant bits.
 *
 * Accuracy against the exact floor(cycles * 1000 / per_ms):
 *   - mult is rounded to nearest, so |mult - 1000 * 2^shift / per_ms| <= 1/2
 *     and mult >= 2^31 (the search takes the largest shift that fits), a
 *     relative error below 2^-32;
 *   - plus at most one microsecond for the two truncations.
 *   So |tsc_scale_us - exact| <= 1 + exact * 2^-32: about 1 us after an hour
 *   of uptime, 21 us after a day; a duration (the difference of two
 *   readings) is off by at most 2 us plus 2^-32 of itself. The result is a nondecreasing function of
 *   cycles (mult and shift are constant), so differences of readings stay
 *   nonnegative as the callers' deadlines and durations require.
 * Range: high word times mult is below 2^64 and the low word's carry below
 *   2^32, so no TSC value overflows the 96-bit product.
 * The calibration (core/timing.c timing_calibrate) is written once at boot,
 * before the first dispatch, and never again; a scale is computed once from
 * it. */
#ifndef CIUKI_TSC_SCALE_H
#define CIUKI_TSC_SCALE_H
#include <stdbool.h>
#include <stdint.h>

#define TSC_SCALE_US_PER_MS 1000u

struct tsc_scale {
    uint64_t per_ms;   /* the calibration the pair was computed for; 0: none */
    uint32_t mult;
    uint32_t shift;    /* 32..53 */
};

/* clocks_calc_mult_shift(to = 1000, from = per_ms) with the shift search
 * starting at 53 instead of 32 (see above). False when per_ms is below
 * 1000 (a TSC under 1 MHz: no 32-bit multiplier then has a shift >= 32)
 * or from 2^31 (above 2 THz: the multiplier would keep fewer than 32
 * significant bits at shift 53); the caller keeps the exact division then. The divisions here run
 * once per calibration. */
static inline bool tsc_scale_init(struct tsc_scale *s, uint64_t per_ms)
{
    s->per_ms = 0; s->mult = 0; s->shift = 0;
    if (per_ms < TSC_SCALE_US_PER_MS || (per_ms >> 31)) return false;
    /* With per_ms below 2^31 the quotient fits 32 bits only below shift 53
     * (1000 << 22 > 2^32), and 1000 << 53 still fits 64 bits; at the largest
     * shift that fits, the next one does not, so mult >= 2^31. */
    for (uint32_t shift = 53; shift >= 32; shift--) {
        const uint64_t q = (((uint64_t)TSC_SCALE_US_PER_MS << shift) + per_ms / 2u) / per_ms;
        if (q >> 32) continue;
        s->mult = (uint32_t)q; s->shift = shift; s->per_ms = per_ms;
        return true;
    }
    return false;
}

/* mul_u64_u32_shr(cycles, mult, shift) for shift >= 32. */
static inline uint64_t tsc_scale_us(const struct tsc_scale *s, uint64_t cycles)
{
    const uint64_t low = (uint64_t)(uint32_t)cycles * s->mult;
    const uint64_t high = (uint64_t)(uint32_t)(cycles >> 32) * s->mult + (low >> 32);
    return high >> (s->shift - 32u);
}
#endif
