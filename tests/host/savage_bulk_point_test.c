/* SPDX-License-Identifier: MIT
 * fx-q3cpu2: the production bulk BCI store loop (owner.c hw_write_bci, cut
 * out of the source by test_mesa_savage.py) with the production safe-point
 * helper (ciuki/hw_delay.h hw_poll_bulk_point) on a counted clock.
 *
 * Trial machine, package upd13h, Quake III at 800x600x32: about 1.08
 * million BCI words a second; the kernel profile had 21 % of the kernel's
 * samples in ktime_cycles/ktime_tsc_per_ms and 3 % in cpu_point, both
 * called from this loop (two clock calls before every store, a scheduler
 * safe point every 64 stores). Linux v6.1.100 savage_fake_dma_flush has
 * nothing between the stores of a page.
 *
 * What fails on the code before fx-q3cpu2: `clock` (a TSC read before
 * every store instead of one per 32 stores) and `points` (a safe point every 64
 * stores instead of one per half millisecond of stores).
 * Model figures are not hardware measurements. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/hw_delay.h>

#define SAVAGE_BCI 0x10000u
#define PAGE 1024u
static uint8_t window[SAVAGE_BCI + PAGE * 4u];
static volatile uint8_t *registers = window;
static struct hw_poll_budget owner_poll_budget;

uint64_t g_tsc_per_ms;   /* hosted timing.h reads the calibration directly */
static uint64_t cycles, store_cycles;
static uint64_t clock_calls, points, last_point, max_gap, stores;
uint64_t ktime_cycles(void) { clock_calls++; return g_tsc_per_ms ? cycles : 0; }
void kpreempt_point(void)
{
    points++;
    if (cycles - last_point > max_gap) max_gap = cycles - last_point;
    last_point = cycles;
}
int udelay(uint32_t us) { cycles += (uint64_t)us * 1000u; return 0; }
static void store(void) { stores++; cycles += store_cycles; }

#include "savage_bulk_point.inc"

static void reset(uint64_t tsc_per_ms, uint64_t cost)
{
    g_tsc_per_ms = tsc_per_ms; store_cycles = cost;
    cycles = 1000; clock_calls = points = max_gap = stores = 0; last_point = cycles;
    owner_poll_budget = (struct hw_poll_budget){.start = cycles};
    memset(window, 0, sizeof(window));
}
int main(void)
{
    static uint32_t words[PAGE];
    for (unsigned i = 0; i < PAGE; i++) words[i] = i * 2654435761u + 7u;

    /* clock: a calibrated TSC (1 cycle = 1 ns), 0.11 us a store (the trial
     * machine's measured PIO), 1055 full pages = one second's words. */
    reset(1000000, 110);
    for (unsigned p = 0; p < 1055; p++) hw_write_bci(NULL, words, PAGE);
    uint64_t total = 1055ull * PAGE;
    assert(stores == total);
    for (unsigned i = 0; i < PAGE; i++) {
        uint32_t got; memcpy(&got, window + SAVAGE_BCI + i * 4u, 4);
        assert(got == words[i]);   /* ascending stores from the window start, as before */
    }
    printf("FX-Q3CPU2 bulk clock words=%llu clock_calls=%llu points=%llu max_gap_us=%llu\n",
        (unsigned long long)total, (unsigned long long)clock_calls, (unsigned long long)points,
        (unsigned long long)(max_gap / 1000));
    /* One TSC read per HW_POLL_BULK_WORDS stores, plus the re-stamp after a
     * point (the old loop: one per store, and the calibration accessor). */
    assert(clock_calls <= total / HW_POLL_BULK_WORDS + points + 2u);
    assert(clock_calls * 16u <= total);
    /* points: one per half millisecond of stores (116 ms of stores: about
     * 232), observed at most HW_POLL_BULK_WORDS stores late; the old loop
     * made one every 64 stores (16,485). */
    assert(points >= 200 && points <= 240);
    assert(max_gap <= 500000u + HW_POLL_BULK_WORDS * store_cycles);

    /* The worst UC bus of the earlier records (0.45 us a store) and the
     * latency suite's model (20 us a store): the R1 bound holds. */
    reset(1000000, 450);
    for (unsigned p = 0; p < 64; p++) hw_write_bci(NULL, words, PAGE);
    assert(points && max_gap <= 500000u + HW_POLL_BULK_WORDS * 450u);
    reset(1000000, 20000);
    for (unsigned p = 0; p < 8; p++) hw_write_bci(NULL, words, PAGE);
    /* (every group of 32 stores but the very first is 640 us after the last point) */
    assert(points == 8u * PAGE / HW_POLL_BULK_WORDS - 1u && max_gap <= 640000u);

    /* Short runs (a fence, a state packet): every call still reads the
     * clock once, so many small calls are bounded like one long one. */
    reset(1000000, 450);
    for (unsigned n = 0; n < 40000; n++) hw_write_bci(NULL, words, 1 + n % 7u);
    assert(points && max_gap <= 500000u + HW_POLL_BULK_WORDS * 450u);

    /* Before TSC calibration no elapsed time can be read: the access cap,
     * a point every 64 stores, as before. */
    reset(0, 450);
    for (unsigned p = 0; p < 4; p++) hw_write_bci(NULL, words, PAGE);
    assert(points == 4u * PAGE / 64u);
    reset(0, 450);
    for (unsigned n = 0; n < 640; n++) hw_write_bci(NULL, words, 1);
    assert(points == 10);

    /* No window, no store and no fault. */
    registers = NULL; reset(1000000, 110);
    hw_write_bci(NULL, words, PAGE);
    assert(!stores);
    puts("FX-Q3CPU2 bulk safe point PASS");
    return 0;
}
