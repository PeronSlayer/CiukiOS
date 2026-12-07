/* fx-q3dm17: ciuki/tsc_scale.h (TSC cycles to microseconds by multiply and
 * shift, the Savage owner's hw_now) against the exact floor(cycles * 1000 /
 * per_ms), computed here in 128-bit arithmetic, for calibrations from 1 MHz
 * to 4.29 GHz and cycle counts over the whole 64-bit range; monotonicity on
 * consecutive readings; the error bound of the header (1 us plus a 2^-32
 * share). Built for i386 (-m32) as the module is: --bench times the former
 * hw_now arithmetic (three 64-bit divisions) against the scale.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ciuki/tsc_scale.h>

static unsigned long checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* floor(c * 1000 / p) without a 128-bit type (i386 has none): c = h*2^32 + l. */
static uint64_t exact_us(uint64_t c, uint64_t p)
{
    /* c*1000 = H*2^32 + L with H = h*1000 + carry: long division by p (< 2^32). */
    uint64_t h = (c >> 32) * 1000u, l = (uint64_t)(uint32_t)c * 1000u;
    h += l >> 32; l &= 0xffffffffu;
    /* (h * 2^32 + l) / p, h < 2^42 */
    uint64_t qh = h / p, r = h % p;
    uint64_t ql = ((r << 32) | l) / p;   /* r < p < 2^32: fits */
    return (qh << 32) + ql;
}
/* The former owner.c hw_now arithmetic. */
static __attribute__((noinline)) uint64_t old_us(uint64_t c, uint64_t p)
{ return c / p * 1000 + c % p * 1000 / p; }

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static uint64_t now_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }

int main(int argc, char **argv)
{
    const int bench = argc > 1 && !strcmp(argv[1], "--bench");
    struct tsc_scale s;
    CHECK(!tsc_scale_init(&s, 0) && !tsc_scale_init(&s, 999) && !tsc_scale_init(&s, 1000) && !s.per_ms);
    CHECK(!tsc_scale_init(&s, 1ull << 32) && !tsc_scale_init(&s, 1ull << 31));
    /* T23 class (1.13 GHz Pentium III-M), the 1998-2004 desktops, a modern CPU, the limits. */
    static const uint64_t cal[] = {1001, 1500, 99999, 100000, 233000, 450000, 866000, 1000000, 1130000, 1133333,
        1196000, 1600000, 2400000, 3700000, 4000000, 1000000007u, 2147483647u};
    uint64_t max_err = 0;
    for (unsigned i = 0; i < sizeof(cal) / sizeof(cal[0]); i++) {
        const uint64_t p = cal[i];
        CHECK(tsc_scale_init(&s, p) && s.per_ms == p && s.shift >= 32 && s.shift <= 53 && s.mult >= 0x80000000u);
        /* exact equality where no rounding can show: whole milliseconds of early uptime */
        for (uint64_t ms = 0; ms < 1000; ms++) CHECK(tsc_scale_us(&s, ms * p) + 1u >= ms * 1000u && tsc_scale_us(&s, ms * p) <= ms * 1000u + 1u);
        /* random readings over the whole range, and the uptime decades */
        for (unsigned k = 0; k < 200000; k++) {
            uint64_t c = next() >> (next() & 63u);
            uint64_t e = exact_us(c, p), a = tsc_scale_us(&s, c);
            uint64_t err = a > e ? a - e : e - a;
            CHECK(err <= 1u + (e >> 32));
            if (p >= 100000u && e <= 86400000000ull && err > max_err) max_err = err;   /* 100 MHz and up, one day */
            if (c <= UINT64_MAX / 1000u) CHECK(old_us(c, p) == e);   /* the reference is the old formula */
        }
        /* consecutive readings never go back, across 2^32 boundaries too */
        uint64_t c = next() >> 20, prev = tsc_scale_us(&s, c);
        for (unsigned k = 0; k < 200000; k++) {
            c += (next() & 0xffffu) + ((k & 1023u) == 0 ? 0xfffff000u : 0u);
            uint64_t v = tsc_scale_us(&s, c);
            CHECK(v >= prev); prev = v;
        }
    }
    /* T23: one hour of uptime at the boot 147 order of magnitude */
    CHECK(tsc_scale_init(&s, 1130000));
    {
        uint64_t c = 3600ull * 1000u * 1130000u;
        uint64_t e = exact_us(c, 1130000), a = tsc_scale_us(&s, c);
        CHECK((a > e ? a - e : e - a) <= 2u);
        printf("SCALE fx-q3dm17 per_ms=1130000 mult=%u shift=%u one_hour_exact_us=%llu scaled_us=%llu max_err_us_first_day_100mhz_up=%llu\n",
               s.mult, s.shift, (unsigned long long)e, (unsigned long long)a, (unsigned long long)max_err);
    }
    if (bench) {
        /* host i386 user mode, not a Pentium III */
        volatile uint64_t sink = 0;
        const unsigned rounds = 2000000u;
        uint64_t best_old = UINT64_MAX, best_new = UINT64_MAX;
        for (unsigned k = 0; k < 7; k++) {
            uint64_t c = 0x123456789abull, t0 = now_ns();
            for (unsigned r = 0; r < rounds; r++) { sink += old_us(c, 1130000); c += 977; }
            uint64_t t1 = now_ns();
            for (unsigned r = 0; r < rounds; r++) { sink += tsc_scale_us(&s, c); c += 977; }
            uint64_t t2 = now_ns();
            if (t1 - t0 < best_old) best_old = t1 - t0;
            if (t2 - t1 < best_new) best_new = t2 - t1;
        }
        printf("BENCH fx-q3dm17 hw_now_arithmetic old_ns=%.2f scaled_ns=%.2f (host i386 user mode, not a Pentium III)\n",
               (double)best_old / rounds, (double)best_new / rounds);
        (void)sink;
    }
    printf("PASS fx-q3dm17 tsc_scale: 17 calibrations, 64-bit range, error <= 1 us + 2^-32 share, monotonic, old formula as reference (%lu checks)\n", checks);
    return 0;
}
