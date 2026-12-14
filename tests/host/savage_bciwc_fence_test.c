/* SPDX-License-Identifier: MIT
 * fx-q3fps4: the fence of the write-combining BCI store (s3savage/bci_wc.h
 * rule 4) with the production hooks, not the bus model's:
 *   1. bci_wc_use_sfence picks SFENCE exactly when CPUID.1:EDX has SSE
 *      (bit 25, Linux X86_FEATURE_XMM: 32-bit wmb() in v2.6.24-v3.4 and
 *      after commit d824ed130768), the locked add otherwise; checked on the
 *      CPUID.1:EDX words of the CPUs of docs/design/hardware-baseline.md;
 *   2. bci_wc_lines with the real bci_wc_fence (SFENCE and lock; addl, the
 *      inline asm SAVAGE.CKM runs) stores every word, both ways;
 *   3. it times both fences on this host, per word of 8- and 16-word lines,
 *      into ordinary write-back memory. That is the CPU-side cost of the
 *      instruction only: no WC buffer drains to a device here, and a modern
 *      core is not a Pentium III. Printed, never asserted.
 * Built without sanitizers at -O2 (test_savage_bciwc.py), so the timed loop
 * is the production code shape. */
#define _POSIX_C_SOURCE 199309L
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../../src/kernel/drivers/video/s3savage/bci_wc.h"

#define WORDS 16384u   /* the 64 KiB window */
static uint32_t window[WORDS], source[WORDS];

static double now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}
static double ns_per_word(unsigned line, bool sfence)
{
    const unsigned rounds = 400;
    double best = 1e30;
    for (unsigned pass = 0; pass < 5; pass++) {
        double start = now_ns();
        for (unsigned r = 0; r < rounds; r++)
            assert(bci_wc_lines(window, source, WORDS, line, sfence, NULL, NULL) == WORDS);
        double ns = (now_ns() - start) / ((double)rounds * WORDS);
        if (ns < best) best = ns;
    }
    return best;
}
int main(void)
{
    /* 1. CPUID.1:EDX of the baseline's CPUs (Intel SDM Vol. 2A CPUID; AMD
     * 25481 CPUID Specification): SSE is bit 25, SSE2 bit 26. */
    static const struct { const char *cpu; uint32_t edx; bool sfence; } cpus[] = {
        {"Pentium Pro", 0x0000fbffu, false},
        {"Pentium II", 0x0183fbffu, false},           /* MMX, FXSR, no SSE */
        {"Pentium III (T23 cpu=6b1)", 0x0383fbffu, true},   /* SSE, no SSE2 */
        {"Pentium 4", 0xbfebfbffu, true},
        {"Pentium M", 0xafe9fbffu, true},
        {"Athlon (K7 Thunderbird)", 0x0183f9ffu, false},
        {"Athlon XP", 0x0383fbffu, true},
        {"K6-2", 0x008021bfu, false},
    };
    for (unsigned i = 0; i < sizeof(cpus) / sizeof(cpus[0]); i++) {
        if (bci_wc_use_sfence(cpus[i].edx) != cpus[i].sfence) fprintf(stderr, "%s\n", cpus[i].cpu);
        assert(bci_wc_use_sfence(cpus[i].edx) == cpus[i].sfence);
    }
    assert(bci_wc_use_sfence(1u << 25) && !bci_wc_use_sfence(1u << 26) && !bci_wc_use_sfence(0));
    /* 2. the real fences: every word stored, both ways, both lines */
    for (unsigned i = 0; i < WORDS; i++) source[i] = 0x9e3779b9u * (i + 1);
    for (unsigned line = 8; line <= 16; line += 8) for (unsigned kind = 0; kind < 2; kind++) {
        memset(window, 0, sizeof(window));
        assert(bci_wc_lines(window, source, WORDS - 3, line, kind != 0, NULL, NULL) == (WORDS - 3) / line * line);
        assert(!memcmp(window, source, (WORDS - 3) / line * line * 4u) && !window[(WORDS - 3) / line * line]);
    }
    /* 3. the instruction's cost on this host */
    double s8 = ns_per_word(8, true), l8 = ns_per_word(8, false), s16 = ns_per_word(16, true), l16 = ns_per_word(16, false);
    printf("Savage BCI WC fence: SFENCE exactly with CPUID SSE (Pentium III included), locked add without; both store every word; "
           "host write-back timing ns/word: 8-word lines sfence=%.2f lock=%.2f, 16-word lines sfence=%.2f lock=%.2f PASS\n",
           s8, l8, s16, l16);
    return 0;
}
