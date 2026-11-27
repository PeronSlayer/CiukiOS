/* f5-19b (fx-bc-w16rt): the runtime's mock LDT backend (sdk/win16/rt/ldt16.c)
 * against the production kernel operation W32_LDT (proc/win32/win16.c) on
 * the same random operation sequences and the same address-space model:
 * every result, every allocated selector and every descriptor read back
 * must agree, so selector-manager tests on the mock speak for the kernel.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include <ciuki/uaddr.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef irq_save
#define irq_save() 0u
#define irq_restore(f) (void)(f)
#define sti() (void)0
#define cli() (void)0

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "win16 ldt diff line %u: %s\n", __LINE__, #x); exit(1); } } while (0)

#include "win16_kernel_mocks.inc"
#include "../../../src/kernel/proc/win32/win16.c"
#include "../../../sdk/win16/rt/rt16.h"

_Static_assert(W16_ABI_VERSION==2u,"kernel/mock D/B=1 table is ABI v2");
static uint32_t seed = 0x5eed;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 7) % n; }
static void *host_alloc(uint32_t n) { return calloc(1, n); }

static uint32_t kernel(struct proc_thread *t, uint32_t action, uint32_t selector, uint32_t count, uint32_t low,
                       uint32_t high, struct ciuki_w32_ldt_args *out)
{
    struct ciuki_w32_ldt_args a = { .header = { 1, sizeof a, W32_LDT, 0 }, .action = action,
                                    .selector = selector, .count = count, .low = low, .high = high };
    CHECK(w32_ldt_call(t, &a) == 0);
    *out = a;
    return a.error;
}
static uint32_t mock(struct w16_mock *m, uint32_t action, uint32_t selector, uint32_t count, uint32_t low,
                     uint32_t high, uint32_t *sel, uint32_t *lo, uint32_t *hi)
{
    uint16_t s = 0;
    uint32_t e;
    if (selector > 0xffffu && action >= W32_LDT_FREE) return W32_LDT_ERROR_INVALID_PARAMETER; /* 16-bit API */
    switch (action) {
    case W32_LDT_CREATE: return w16_ldt_mock_ops.create(m, count);
    case W32_LDT_ALLOC: e = w16_ldt_mock_ops.alloc(m, count, &s); *sel = s; return e;
    case W32_LDT_FREE: return w16_ldt_mock_ops.release(m, (uint16_t)selector, count);
    case W32_LDT_SET: return w16_ldt_mock_ops.set(m, (uint16_t)selector, low, high);
    case W32_LDT_GET: return w16_ldt_mock_ops.get(m, (uint16_t)selector, lo, hi);
    default: return W32_LDT_ERROR_INVALID_PARAMETER;
    }
}

int main(void)
{
    static struct process proc; static struct w32_process rec; static struct proc_thread thread; static struct task task;
    static struct w16_mock m;
    uint8_t *linear = calloc(1, W16_MOCK_LINEAR_BYTES);
    CHECK(linear);
    unsigned rounds = 0, agreed_errors = 0, allocs = 0, sets_ok = 0;
    for (unsigned round = 0; round < 6; round++) {
        memset(&proc, 0, sizeof proc); memset(&rec, 0, sizeof rec); memset(&thread, 0, sizeof thread); memset(&task, 0, sizeof task);
        proc.pid = 7; proc.state = PROC_LIVE; proc.memory = space; proc.threads = 1; proc.w32 = &rec; rec.owner = &proc;
        rec.w16_host = calloc(1, sizeof *rec.w16_host);
        thread.process = &proc; thread.task = &task; thread.tid = 70;
        /* One address-space model for both: committed 10000h..+32 MiB, read-only below 200000h. */
        w16_mock_init(&m, linear, host_alloc, free);
        CHECK(w16_mock_memory_ops.commit_at(&m, W16_MOCK_LINEAR_BASE, W16_MOCK_LINEAR_BYTES) == 0);
        for (uint32_t p = 0; p < (0x200000u - W16_MOCK_LINEAR_BASE) / W16_PAGE; p++) m.committed[p] = 2;
        map_lo = W16_MOCK_LINEAR_BASE; map_hi = W16_MOCK_LINEAR_BASE + W16_MOCK_LINEAR_BYTES; rw_lo = 0x200000; rw_hi = map_hi;
        static const uint32_t capacities[] = { 16, 64, 1024, 8192, 15, 8193 };
        uint32_t cap = capacities[round];
        for (unsigned step = 0; step < 6000; step++) {
            uint32_t action = step == 0 ? W32_LDT_CREATE : 1u + rnd(6);  /* 6: invalid action */
            if (action == W32_LDT_CREATE && step) action = rnd(8) ? W32_LDT_ALLOC : W32_LDT_CREATE;
            uint32_t span = (cap < 8192 ? cap : 8192) + 8u;
            uint32_t selector = (rnd(span) << 3) | (rnd(8) ? 7u : rnd(8));
            if (!rnd(64)) selector |= 0x10000u;
            uint32_t count = action == W32_LDT_CREATE ? (step ? capacities[rnd(6)] : cap) : rnd(5) ? 1u + rnd(8) : rnd(300);
            uint32_t base = rnd(4) ? W16_MOCK_LINEAR_BASE + rnd(W16_MOCK_LINEAR_BYTES) : rnd(0x3000000), limit = rnd(3) ? rnd(0x20000) : rnd(0x100000);
            uint32_t type = rnd(16), g = rnd(4) == 0, flags = (rnd(8) ? 1u << 12 : 0) | ((rnd(6) ? 3u : rnd(4)) << 13) |
                            (rnd(6) ? 1u << 15 : 0) | (rnd(12) ? 0 : 1u << 22) | (rnd(16) ? 0 : 1u << 21) | (g << 23);
            uint32_t low = (base << 16) | (limit & 0xffffu), high = (base & 0xff000000u) | ((base >> 16) & 0xffu) |
                           (limit & 0xf0000u) | (type << 8) | flags;
            if (action == W32_LDT_ALLOC || action == W32_LDT_CREATE) { low = high = 0; selector = 0; }
            if (action == W32_LDT_FREE || action == W32_LDT_GET) { low = high = 0; }
            if (action == W32_LDT_SET || action == W32_LDT_GET) count = 0;
            struct ciuki_w32_ldt_args k;
            uint32_t ke = kernel(&thread, action, selector, count, low, high, &k);
            uint32_t ms = 0, mlo = 0, mhi = 0, me = mock(&m, action, selector, count, low, high, &ms, &mlo, &mhi);
            if (ke != me) fprintf(stderr, "round %u step %u action %u sel %x count %u: kernel %u mock %u\n", round, step, action, selector, count, ke, me);
            CHECK(ke == me);
            if (ke) agreed_errors++;
            if (!ke && action == W32_LDT_ALLOC) { CHECK(k.selector == ms); allocs++; }
            if (!ke && action == W32_LDT_GET) CHECK(k.low == mlo && k.high == mhi);
            if (!ke && action == W32_LDT_SET) sets_ok++;
        }
        struct w16_host *h = rec.w16_host;
        if (h->ldt) {
            CHECK(h->capacity == m.capacity && h->allocated_count == m.allocated_count);
            for (uint32_t i = 0; i < h->capacity; i++) CHECK((h->allocated[i] != 0) == (m.allocated[i] != 0) && h->ldt[i] == m.ldt[i]);
            free(h->ldt); free(h->allocated);
        }
        free(h);
        rounds++;
    }
    free(linear);
    CHECK(allocs > 1000 && sets_ok > 500 && agreed_errors > 1000);
    printf("win16 ldt diff: rounds=%u allocs=%u sets=%u errors=%u checks=%u\n", rounds, allocs, sets_ok, agreed_errors, checks);
    return 0;
}
