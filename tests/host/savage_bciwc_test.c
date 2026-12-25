/* SPDX-License-Identifier: MIT
 * fx-bciwc: the production write-combining BCI store (owner.c
 * hw_write_bci_wc, cut out of the source by test_savage_bciwc.py, with
 * s3savage/bci_wc.h) on a bus model that uses every freedom the Intel SDM
 * gives write-combining memory (Vol. 3A "Buffering of Write Combining
 * Memory Locations"):
 *   - several WC buffers; a store to a line without a buffer allocates one,
 *     evicting another when none is free;
 *   - buffers leave in ANY order (here: the model's choice, seeded, with the
 *     newest first as its favourite);
 *   - a full buffer leaves as one burst, its words ascending; a part buffer
 *     leaves as 8-byte chunks in ANY order (here: descending);
 *   - a fence, an uncached access and an interrupt write everything out;
 *   - round 2 (review F4): an NMI, which interrupt masking does not stop,
 *     writes everything out too; the store counts the lines it landed in
 *     (the kernel's NMI count read around each line).
 * The "device" is the Savage BCI: a FIFO port that takes the words in the
 * order they reach the bus, whatever their offset.
 *
 * The production code must deliver every burst in order with nothing left
 * in a buffer when it returns. The same code with its fence, its interrupt
 * masking or its whole-line rule taken away must be caught by the model:
 * those runs are the proof that the model can see what the rules prevent.
 * The model is the SDM's text, not a measurement of any CPU. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WC_BUFFERS 4u
#define WINDOW_WORDS 16384u          /* 64 KiB */
static struct bus {
    struct { bool used; unsigned line; uint32_t valid; uint32_t data[16]; unsigned age; } wc[WC_BUFFERS];
    unsigned line_words;             /* 8: P6 family, 16: Pentium 4 and later */
    unsigned age;
    uint32_t fifo[8192];             /* what the chip received, in bus order */
    unsigned count;
    unsigned bursts, partials, fence_count, interrupts, pending_at_access;
    unsigned sfences, locked;        /* fx-q3fps4: the fences by kind (bci_wc_fence's argument) */
    uint32_t seed;
    /* what the code under test is allowed to rely on */
    bool fences, masking, whole_lines;
    bool irq_off;
    unsigned irq_every, stores;      /* an interrupt before every Nth WC store, when not masked */
    unsigned nmi_every, nmi_stores, nmis;   /* an NMI before every Nth WC store, masked or not */
} bus;
static volatile uint32_t nmi_count;   /* core/hangdiag.c hd.nmis */
static uint32_t wc_window[WINDOW_WORDS], uc_window[WINDOW_WORDS];
static uint32_t rnd(void) { bus.seed = bus.seed * 1664525u + 1013904223u; return bus.seed >> 8; }
static void deliver(uint32_t value) { assert(bus.count < 8192u); bus.fifo[bus.count++] = value; }
static void evict(unsigned b)
{
    const uint32_t full = bus.line_words == 16 ? 0xffffu : 0xffu;
    if (bus.wc[b].valid == full) {
        bus.bursts++;
        for (unsigned k = 0; k < bus.line_words; k++) deliver(bus.wc[b].data[k]);
    } else {
        bus.partials++;
        /* 8-byte chunks, the highest first: "no guaranteed ordering between
         * successive partial writes"; the two dwords of a chunk together. */
        for (unsigned c = bus.line_words / 2; c-- > 0;)
            for (unsigned k = 0; k < 2; k++)
                if (bus.wc[b].valid & (1u << (c * 2 + k))) deliver(bus.wc[b].data[c * 2 + k]);
    }
    bus.wc[b].used = false; bus.wc[b].valid = 0;
}
static unsigned pending(void)
{ unsigned n = 0; for (unsigned b = 0; b < WC_BUFFERS; b++) n += bus.wc[b].used; return n; }
/* Everything out, newest buffer first unless the dice say otherwise. */
static void drain(void)
{
    for (;;) {
        unsigned pick = WC_BUFFERS, newest = 0;
        for (unsigned b = 0; b < WC_BUFFERS; b++) if (bus.wc[b].used && bus.wc[b].age >= newest) { newest = bus.wc[b].age; pick = b; }
        if (pick == WC_BUFFERS) return;
        if (!(rnd() & 3u)) for (unsigned b = 0; b < WC_BUFFERS; b++) if (bus.wc[b].used) { pick = b; break; }
        evict(pick);
    }
}
static void wc_store(volatile uint32_t *line, unsigned index, uint32_t value)
{
    unsigned word = (unsigned)(line - wc_window) + index;
    assert(word < WINDOW_WORDS);
    if (!bus.irq_off && bus.irq_every && !(++bus.stores % bus.irq_every)) { bus.interrupts++; drain(); }
    if (bus.nmi_every && !(++bus.nmi_stores % bus.nmi_every)) { bus.nmis++; nmi_count++; drain(); }
    unsigned l = word / bus.line_words, b;
    for (b = 0; b < WC_BUFFERS; b++) if (bus.wc[b].used && bus.wc[b].line == l) break;
    if (b == WC_BUFFERS) {
        for (b = 0; b < WC_BUFFERS; b++) if (!bus.wc[b].used) break;
        if (b == WC_BUFFERS) { b = rnd() % WC_BUFFERS; evict(b); }
        bus.wc[b].used = true; bus.wc[b].line = l; bus.wc[b].valid = 0; bus.wc[b].age = ++bus.age;
    }
    bus.wc[b].data[word % bus.line_words] = value;
    bus.wc[b].valid |= 1u << (word % bus.line_words);
    wc_window[word] = value;
}
static void uc_store(volatile uint32_t *window, unsigned index, uint32_t value)
{
    assert(window == uc_window && index < WINDOW_WORDS);
    /* an uncached access is a serialising event for the buffers; the driver
     * must not have left it anything to do */
    bus.pending_at_access += pending();
    drain();
    deliver(value);
}
/* Any other access of the driver between bursts: a FIFO credit read, the
 * event register, the shadow status load, a hand-over to another task. */
static void wait_point(void) { bus.pending_at_access += pending(); drain(); }
static void fence(void) { bus.fence_count++; drain(); }

#define BCI_WC_STORE(line, index, value) wc_store(line, index, value)
#define BCI_UC_STORE(window, index, value) uc_store(window, index, value)
#define BCI_WC_FENCE(sfence) do { if (sfence) bus.sfences++; else bus.locked++; if (bus.fences) fence(); } while (0)
#define BCI_WC_IRQ_OFF(flags) do { (flags) = 0; if (bus.masking) bus.irq_off = true; } while (0)
#define BCI_WC_IRQ_ON(flags) do { (void)(flags); bus.irq_off = false; } while (0)
#include "../../src/kernel/drivers/video/s3savage/bci_wc.h"

/* The names hw_write_bci_wc uses in owner.c. */
#define SAVAGE_BCI 0u
#define HW_POLL_BULK_WORDS 32u
#define HW_POLL_BULK_WC_WORDS 256u   /* fx-q3dm17 (hw_delay.h): the lined store's interval */
struct hw_poll_budget { unsigned points, stores; };
static struct hw_poll_budget owner_poll_budget;
static void hw_poll_bulk_point(struct hw_poll_budget *b, unsigned stores)
{
    /* a safe point: the task may be preempted here for milliseconds */
    b->points++; b->stores += stores;
    wait_point();
}
static volatile uint8_t *registers = (volatile uint8_t *)uc_window;
static volatile uint32_t *bciwc_alias = wc_window;
static unsigned bciwc_line;
static bool bciwc_sfence = true;
static unsigned uc_calls;
/* Round 2: the names of the NMI count (weak in owner.c). */
static struct { struct { uint32_t nmi_in_line; } bciwc; } engine;
static const volatile uint32_t *nmi_counter(void) { return &nmi_count; }
static const volatile uint32_t *(*hangdiag_nmi_counter)(void) = nmi_counter;
static void hw_write_bci(void *ctx, const uint32_t *words, unsigned count)
{
    (void)ctx; uc_calls++;
    for (unsigned i = 0; i < count; i++) uc_store(uc_window, i, words[i]);
}
#include "savage_bciwc_store.inc"

/* The store with its whole-line rule taken away: every word through the
 * alias, one fence at the end (what a plain WC memcpy with a final SFENCE
 * would be). */
static void naive_store(const uint32_t *words, unsigned count)
{
    for (unsigned i = 0; i < count; i++) wc_store(wc_window, i, words[i]);
    if (bus.fences) fence();
}

static void reset(unsigned line_words, uint32_t seed)
{
    memset(&bus, 0, sizeof(bus));
    bus.line_words = line_words; bus.seed = seed;
    bus.fences = bus.masking = bus.whole_lines = true;
    bciwc_line = line_words; owner_poll_budget = (struct hw_poll_budget){0};
}
static uint32_t pattern[2048];
/* true when the chip got exactly words[0..n) */
static bool ordered(unsigned n)
{
    if (bus.count != n) return false;
    for (unsigned i = 0; i < n; i++) if (bus.fifo[i] != pattern[i]) return false;
    return true;
}
static unsigned run(unsigned line_words, uint32_t seed, unsigned n, bool fences, bool masking, bool whole, unsigned irq_every,
                    unsigned *wc_words)
{
    reset(line_words, seed);
    bus.fences = fences; bus.masking = masking; bus.whole_lines = whole; bus.irq_every = irq_every;
    unsigned wc = 0;
    if (whole) wc = hw_write_bci_wc(NULL, pattern, n); else naive_store(pattern, n);
    if (wc_words) *wc_words = wc;
    wait_point();                    /* the FIFO credit read / event wait that follows every burst */
    return ordered(n) ? 0u : 1u;
}
int main(void)
{
    for (unsigned i = 0; i < 2048; i++) pattern[i] = 0x51000000u + i * 2654435761u;
    static const unsigned sizes[] = {1, 2, 6, 7, 8, 9, 15, 16, 17, 22, 24, 28, 31, 32, 33, 48, 63, 64, 65, 120, 127, 128, 129,
        255, 256, 264, 504, 511, 512, 1020, 1023, 1024};
    unsigned checks = 0;
    for (unsigned line = 8; line <= 16; line += 8) {
        /* Production: every burst in order, nothing in a buffer at any
         * access, only whole lines combined, each as one burst. */
        for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) for (uint32_t seed = 1; seed <= 16; seed++) {
            unsigned n = sizes[s], wc = 0;
            unsigned bad = run(line, seed, n, true, true, true, 3, &wc);
            assert(!bad && !bus.pending_at_access && !bus.partials && !bus.interrupts);
            assert(wc == n - n % line && bus.bursts == n / line && bus.fence_count == n / line);
            /* fx-q3dm17: one safe point per HW_POLL_BULK_WC_WORDS lined
             * stores, one more before an uncached tail; never more than
             * HW_POLL_BULK_WC_WORDS stores between two points. */
            {
                const unsigned lined = n - n % line;
                assert(owner_poll_budget.points == (lined + HW_POLL_BULK_WC_WORDS - 1u) / HW_POLL_BULK_WC_WORDS + (n % line ? 1u : 0u));
                /* (the last lined part is passed whole, its tail again: as before) */
                assert(owner_poll_budget.stores >= n && owner_poll_budget.stores < n + line);
            }
            checks++;
        }
        /* the alias gone (a revoked mapping, an unknown line): the uncached loop */
        reset(line, 1); bciwc_alias = 0; uc_calls = 0;
        assert(!hw_write_bci_wc(NULL, pattern, 64) && uc_calls == 1 && ordered(64) && !bus.bursts);
        bciwc_alias = wc_window; reset(line, 1); bciwc_line = 0;
        assert(!hw_write_bci_wc(NULL, pattern, 64) && uc_calls == 2 && ordered(64) && !bus.bursts);
        /* Without the fences: the model reorders the lines of every burst of
         * more than one line for some seed, and words are still in buffers
         * at the access that follows. */
        unsigned caught = 0, late = 0, tried = 0;
        for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            if (sizes[s] < 2 * line) continue;
            unsigned bad = 0, left = 0;
            for (uint32_t seed = 1; seed <= 16; seed++) { bad += run(line, seed, sizes[s], false, true, true, 0, NULL); left += bus.pending_at_access; }
            tried++; caught += bad != 0; late += left != 0;
        }
        assert(tried && caught == tried && late == tried);
        /* Without the interrupt masking: an interrupt inside a line writes
         * a part line out as unordered chunks. */
        caught = 0;
        for (uint32_t seed = 1; seed <= 16; seed++) { caught += run(line, seed, 256, true, false, true, 5, NULL); assert(bus.interrupts && bus.partials); }
        assert(caught == 16);
        /* With it, the same interrupts fall between lines only. */
        for (uint32_t seed = 1; seed <= 16; seed++) assert(!run(line, seed, 256, true, true, true, 5, NULL) && !bus.partials);
        /* Without the whole-line rule (every word combined, one fence at the
         * end): lines out of order, and a tail that leaves as chunks. */
        caught = 0;
        for (uint32_t seed = 1; seed <= 16; seed++) caught += run(line, seed, 6 * line + 6, true, true, false, 0, NULL);
        assert(caught == 16);
        reset(line, 7); bus.whole_lines = false; naive_store(pattern, 6); wait_point();
        assert(!ordered(6) && bus.partials == 1);   /* six words alone: three chunks, reversed */
    }
    /* fx-q3fps4: every line ends with the fence map(on) chose for the CPU
     * (bciwc_sfence = bci_wc_use_sfence(CPUID.1:EDX)), never the other. */
    for (unsigned line = 8; line <= 16; line += 8) for (unsigned kind = 0; kind < 2; kind++) {
        reset(line, 5); bciwc_sfence = kind != 0;
        assert(hw_write_bci_wc(NULL, pattern, 1000) == 1000 - 1000 % line);
        wait_point();
        assert(ordered(1000) && bus.fence_count == 1000 / line);
        assert(kind ? bus.sfences == 1000 / line && !bus.locked : bus.locked == 1000 / line && !bus.sfences);
    }
    bciwc_sfence = true;
    /* the line of a CPU (bci_wc_line_words) */
    assert(bci_wc_line_words(true, false, 6, false, 0) == 8);      /* Pentium Pro, II, III */
    assert(bci_wc_line_words(true, false, 6, true, 64) == 16);     /* Pentium M */
    assert(bci_wc_line_words(true, false, 15, true, 64) == 16);    /* Pentium 4 */
    assert(bci_wc_line_words(false, true, 6, false, 0) == 16);     /* Athlon, Duron */
    assert(bci_wc_line_words(false, true, 15, true, 64) == 16);    /* Athlon 64 */
    assert(bci_wc_line_words(false, true, 5, false, 0) == 0);      /* K6: not known, no WC path */
    assert(bci_wc_line_words(false, false, 6, false, 0) == 0);     /* another vendor's family 6 */
    assert(bci_wc_line_words(true, false, 5, false, 0) == 0);      /* Pentium MMX */
    assert(bci_wc_line_words(true, false, 6, true, 128) == 0);
    /* Round 2 (review F4): NMIs land inside lines whatever the masking;
     * each one is counted (it may break the order: that is the residual
     * risk the count measures and the owner contains). */
    for (unsigned line = 8; line <= 16; line += 8) {
        reset(line, 3); bus.nmi_every = 7; engine.bciwc.nmi_in_line = 0;
        unsigned wc = hw_write_bci_wc(NULL, pattern, 512);
        wait_point();
        /* every line an NMI landed in (before its first store or between two
         * of its stores) counts once; such a line leaves as part writes */
        unsigned lines = 0, last = ~0u;
        for (unsigned k = 7; k <= 512; k += 7) if ((k - 1) / line != last) { last = (k - 1) / line; lines++; }
        assert(wc == 512 && bus.nmis == 512 / 7 && engine.bciwc.nmi_in_line == lines && bus.partials);
        wait_point(); assert(!ordered(512));   /* the residual risk the count measures */
        /* none: nothing counted, the order holds */
        reset(line, 3); engine.bciwc.nmi_in_line = 0;
        assert(hw_write_bci_wc(NULL, pattern, 512) == 512 && !engine.bciwc.nmi_in_line);
        wait_point(); assert(ordered(512));
        /* a kernel without the counter: the store still works, nothing counted */
        hangdiag_nmi_counter = 0;
        reset(line, 3); bus.nmi_every = 7;
        assert(hw_write_bci_wc(NULL, pattern, 512) == 512 && !engine.bciwc.nmi_in_line && bus.nmis);
        hangdiag_nmi_counter = nmi_counter;
    }
    /* fx-q3dm17: the safe points (two kernel clock calls each) of one
     * 1024-word burst, the size of the transport's page, before and after. */
    reset(8, 1); bciwc_alias = wc_window; (void)hw_write_bci_wc(NULL, pattern, 1024);
    wait_point(); assert(ordered(1024));
    assert(owner_poll_budget.points == 1024u / HW_POLL_BULK_WC_WORDS);
    printf("COST fx-q3dm17 wc_safe_points_per_1024_words before=%u after=%u clock_calls_before=%u after=%u\n",
           1024u / HW_POLL_BULK_WORDS, owner_poll_budget.points, 2u * 1024u / HW_POLL_BULK_WORDS, 2u * owner_poll_budget.points);
    printf("Savage BCI write-combining store: %u ordered runs on a reordering bus (4 buffers, 32- and 64-byte lines); "
           "no fence, no interrupt masking and no whole-line rule are each caught; NMIs inside a line counted; "
           "each line ends with the CPU's fence (SFENCE or locked add) PASS\n", checks);
    return 0;
}
