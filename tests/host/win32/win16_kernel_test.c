/* f5-19b (fx-bc-w16rt): the production Win16 kernel unit (proc/win32/win16.c)
 * on the host. Only memory, scheduling and process-table endpoints are
 * mocked; the descriptor validator, LDT state machine, RUN frame rules,
 * trap/resume/stale-frame rules, classification and the group ledger are
 * the kernel's own code. Expectations were written from Intel SDM Vol. 3A
 * 3.4.5 and the contract's P1/P6 tables, not from the implementation.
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
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "win16 kernel test line %u: %s\n", __LINE__, #x); exit(1); } } while (0)

#include "win16_kernel_mocks.inc"

#include "../../../src/kernel/proc/win32/win16.c"

/* ---- fixtures ---- */
static struct process *make_process(unsigned slot, uint32_t pid, uint32_t ppid, bool with_w32)
{
    struct process *p = &processes[slot];
    memset(p, 0, sizeof *p); memset(&records[slot], 0, sizeof records[slot]);
    memset(&threads[slot], 0, sizeof threads[slot]); memset(&tasks[slot], 0, sizeof tasks[slot]);
    p->pid = pid; p->ppid = ppid; p->state = PROC_LIVE; p->memory = space; p->threads = 1;
    threads[slot].process = p; threads[slot].task = &tasks[slot]; threads[slot].tid = pid * 10;
    if (with_w32) { p->w32 = &records[slot]; records[slot].owner = p; }
    return p;
}
static uint32_t ldt(struct proc_thread *t, uint32_t action, uint32_t selector, uint32_t count, uint32_t low, uint32_t high,
                    struct ciuki_w32_ldt_args *out)
{
    struct ciuki_w32_ldt_args a = { .header = { 1, sizeof a, W32_LDT, 0 }, .action = action,
                                    .selector = selector, .count = count, .low = low, .high = high };
    uint32_t status = w32_ldt_call(t, &a);
    if (out) *out = a;
    return status ? status : a.error;
}
/* Raw descriptor words from fields (SDM 3.4.5 figure 3-8). */
static void desc(uint32_t base, uint32_t limit, unsigned type, unsigned s, unsigned dpl, unsigned p,
                 unsigned db, unsigned g, unsigned l, uint32_t *low, uint32_t *high)
{
    *low = (base << 16) | (limit & 0xffffu);
    *high = (base & 0xff000000u) | ((base >> 16) & 0xffu) | (limit & 0xf0000u) | ((type & 0xfu) << 8) |
            (s << 12) | ((dpl & 3u) << 13) | (p << 15) | (l << 21) | (db << 22) | (g << 23);
}

#include "../../../sdk/win16/rt/abi16.h"
_Static_assert(W16_ABI_VERSION==2u,"kernel descriptor acceptance uses Win16 ABI v2");

static void test_validator(struct proc_thread *t)
{
    struct ciuki_w32_ldt_args a;
    CHECK(ldt(t, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0);
    uint32_t sel = a.selector;
    struct { uint32_t base, limit; unsigned type, s, dpl, p, db, g, l; uint32_t map_lo, map_hi, rw_lo, rw_hi; uint32_t expect; const char *why; } rows[] = {
        { 0x10000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "RW data, 64 KiB at the window start" },
        { 0x10000, 0xffff, 2, 0, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "S=0 system descriptor" },
        { 0x10000, 0xffff, 2, 1, 0, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "DPL 0" },
        { 0x10000, 0xffff, 2, 1, 1, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "DPL 1" },
        { 0x10000, 0xffff, 2, 1, 2, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "DPL 2" },
        { 0, 0, 0, 1, 3, 0, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "P=0 placeholder, no extent check" },
        { 0, 0, 0, 1, 2, 0, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "P=0 placeholder with DPL 2" },
        { 0, 0, 0, 0, 3, 0, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "P=0 placeholder with S=0" },
        { 0x10000, 0xffff, 2, 1, 3, 1, 1, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "f5-19e D/B=1 owned 32-bit data" },
        { 0x10000, 0xffff, 2, 1, 3, 1, 0, 0, 1, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "L=1" },
        { 0x10000, 0xffff, 0xc, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "conforming code" },
        { 0x10000, 0xffff, 0xf, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "conforming readable accessed code" },
        { 0x10000, 0xffff, 0x8, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "execute-only code" },
        { 0x10000, 0xffff, 0x9, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "execute-only accessed" },
        { 0x10000, 0xffff, 0xa, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "readable code" },
        { 0x10000, 0xffff, 0xb, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "readable accessed code" },
        { 0x10000, 0xffff, 0x0, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "read-only data" },
        { 0x10000, 0xffff, 0x1, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "read-only accessed data" },
        { 0x10000, 0xffff, 0x3, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "RW accessed data" },
        { 0x20000, 0x0fff, 0x6, 1, 3, 1, 0, 0, 0, 0x21000, 0x30000, 0x21000, 0x30000, 0, "expand-down RW: offsets 1000h..FFFFh mapped" },
        { 0x20000, 0x0fff, 0x6, 1, 3, 1, 0, 0, 0, 0x21001, 0x30000, 0x21001, 0x30000, 87, "expand-down RW: first valid byte unmapped" },
        { 0x20000, 0xffff, 0x6, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "expand-down with limit FFFFh is empty" },
        { 0x20000, 0x0fff, 0x4, 1, 3, 1, 0, 0, 0, 0x21000, 0x30000, 0x30000, 0x30000, 0, "expand-down read-only on a read-only mapping" },
        { 0x20000, 0x0fff, 0x6, 1, 3, 1, 0, 0, 0, 0x21000, 0x30000, 0x30000, 0x30000, 87, "expand-down RW on a read-only mapping" },
        { 0x100000, 0x0ff, 2, 1, 3, 1, 0, 1, 0, 0x100000, 0x200000, 0x100000, 0x200000, 0, "G=1: 1 MiB limit, all mapped" },
        { 0x100000, 0x0ff, 2, 1, 3, 1, 0, 1, 0, 0x100000, 0x1ffff0, 0x100000, 0x1ffff0, 0, "fx-bc-w16c: G=1, last page unmapped (only the base page must be mapped)" },
        { 0x100000, 0x0ff, 2, 1, 3, 1, 0, 1, 0, 0x100000, 0x200000, 0x100000, 0x1fffff, 0, "fx-bc-w16c: G=1 writable, last byte read-only (paging protects it)" },
        { 0x100000, 0x0ff, 0, 1, 3, 1, 0, 1, 0, 0x100000, 0x200000, 0x100000, 0x1fffff, 0, "G=1 read-only: last byte read-only is fine" },
        { 0x8000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0, 0x70000000, 0, 0x70000000, 87, "base below CIUKI_W32_LOW" },
        { 0xffff, 0x0, 2, 1, 3, 1, 0, 0, 0, 0, 0x70000000, 0, 0x70000000, 87, "one byte below the window" },
        { 0x10000, 0x0, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "one byte at the window start" },
        { 0x6fff0000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 0, "last 64 KiB below CIUKI_W32_APP_LIMIT" },
        { 0x6fff0001, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "one byte past CIUKI_W32_APP_LIMIT" },
        { 0x70000000, 0x0, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x80000000, 0x10000, 0x80000000, 87, "base at CIUKI_W32_APP_LIMIT" },
        { 0xfffff000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x70000000, 87, "32-bit wrap" },
        { 0x40000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x48000, 0x10000, 0x48000, 0, "fx-bc-w16c: second half unmapped (Win386 alias tails)" },
        { 0x40000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x41000, 0x70000000, 0x41000, 0x70000000, 87, "fx-bc-w16c: base page unmapped" },
        { 0x40800, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x40000, 87, "fx-bc-w16c: writable data, base page read-only" },
        { 0x40000, 0xffff, 2, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x48000, 0, "fx-bc-w16c: writable data, base page writable, upper half read-only" },
        { 0x40000, 0xffff, 0xa, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x48000, 0, "code on a read-only mapping" },
        { 0x40000, 0xffff, 0x0, 1, 3, 1, 0, 0, 0, 0x10000, 0x70000000, 0x10000, 0x48000, 0, "read-only data on a read-only mapping" },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        uint32_t low, high;
        desc(rows[i].base, rows[i].limit, rows[i].type, rows[i].s, rows[i].dpl, rows[i].p, rows[i].db, rows[i].g, rows[i].l, &low, &high);
        map_lo = rows[i].map_lo; map_hi = rows[i].map_hi; rw_lo = rows[i].rw_lo; rw_hi = rows[i].rw_hi;
        uint32_t generation = t->process->w32->w16_host->generation;
        uint32_t got = ldt(t, W32_LDT_SET, sel, 0, low, high, 0);
        if (got != rows[i].expect) { fprintf(stderr, "validator row %u (%s): expected %u got %u\n", i, rows[i].why, rows[i].expect, got); exit(1); }
        checks++;
        if (!got) {
            CHECK(ldt(t, W32_LDT_GET, sel, 0, 0, 0, &a) == 0 && a.low == low && a.high == high);
            CHECK(t->process->w32->w16_host->generation == generation + 1);
        } else CHECK(t->process->w32->w16_host->generation == generation);
    }
    map_lo = rw_lo = 0x10000; map_hi = rw_hi = 0x70000000;
    CHECK(ldt(t, W32_LDT_FREE, sel, 1, 0, 0, 0) == 0);
}

/* fx-wormsw16: the Win16 host creates its LDT with W16_LDT_CAPACITY =
 * W32_LDT_CAPACITY_DEFAULT (1,024 entries, an 8 KiB table). The tables
 * used kzalloc, which refuses payloads above KHEAP_MAX_REQUEST (2040
 * bytes): on the real kernel every host's CREATE failed with 8 and the
 * process exited with 8 before its program ran (trial machine,
 * "[win32] exit pid=29 code=00000008", no "win16 ldt create" record). The
 * production capacity and the maximum now succeed and are released. */
static void test_production_capacity(struct proc_thread *host)
{
    static const uint32_t capacities[] = { W32_LDT_CAPACITY_DEFAULT, W32_LDT_CAPACITY_MAX };
    for (unsigned i = 0; i < 2; i++) {
        static struct w16_host record;
        memset(&record, 0, sizeof record);
        host->process->w32->w16_host = &record; host->task->w16_host = &record;
        size_t refused = kheap_refused;
        CHECK(ldt(host, W32_LDT_CREATE, 0, capacities[i], 0, 0, 0) == 0);
        CHECK(kheap_refused == refused && record.capacity == capacities[i]);
        char expected[64]; snprintf(expected, sizeof expected, "win16 ldt create pid=1 capacity=%u", capacities[i]);
        CHECK(strstr(last_log, expected));
        CHECK(w32_live_bytes == capacities[i] * 9u);
        struct ciuki_w32_ldt_args a;
        CHECK(ldt(host, W32_LDT_ALLOC, 0, 256, 0, 0, &a) == 0 && a.selector == 0x07);
        CHECK(ldt(host, W32_LDT_FREE, a.selector, 256, 0, 0, 0) == 0);
        w32_free(record.ldt, record.capacity * 8u); w32_free(record.allocated, record.capacity);
        CHECK(!w32_live_bytes);
        memset(&record, 0, sizeof record);
        host->process->w32->w16_host = 0; host->task->w16_host = 0;
    }
}

static void test_ldt_state_machine(struct proc_thread *host, struct proc_thread *other)
{
    struct ciuki_w32_ldt_args a;
    /* authority: only the host */
    CHECK(ldt(other, W32_LDT_CREATE, 0, 64, 0, 0, &a) == W32_STATUS_ACCESS_DENIED && a.error == 5);
    CHECK(ldt(other, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == W32_STATUS_ACCESS_DENIED && a.error == 5);
    /* before CREATE: no entries */
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, 0) == 6);
    CHECK(ldt(host, W32_LDT_GET, 7, 0, 0, 0, 0) == 6);
    CHECK(ldt(host, W32_LDT_CREATE, 0, 15, 0, 0, 0) == 87);
    CHECK(ldt(host, W32_LDT_CREATE, 0, 8193, 0, 0, 0) == 87);
    CHECK(ldt(host, 9, 0, 0, 0, 0, 0) == 87);
    unsigned loads = ldt_loads;
    g_current = host->task;
    CHECK(ldt(host, W32_LDT_CREATE, 0, 64, 0, 0, 0) == 0);
    CHECK(ldt_loads == loads && ldt_plain_loads == 1 && ldt_loaded == host->process->w32->w16_host->ldt && ldt_loaded_entries == 64);
    CHECK(strstr(last_log, "win16 ldt create pid=1 capacity=64"));
    CHECK(ldt(host, W32_LDT_CREATE, 0, 64, 0, 0, 0) == 183);
    unsigned entries = 0;
    CHECK(w32_win16_ldt(host->task, &entries) == host->process->w32->w16_host->ldt && entries == 64);
    CHECK(w32_win16_ldt(other->task, &entries) == 0 && entries == 0);
    /* lowest free run, not present, selector encoding */
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0 && a.selector == 0x07);
    CHECK(ldt(host, W32_LDT_GET, 0x07, 0, 0, 0, &a) == 0 && a.low == 0 && a.high == 0);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 3, 0, 0, &a) == 0 && a.selector == 0x0f);
    CHECK(ldt(host, W32_LDT_FREE, 0x07, 1, 0, 0, 0) == 0);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0 && a.selector == 0x07);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 2, 0, 0, &a) == 0 && a.selector == (4u << 3 | 7u));
    CHECK(ldt(host, W32_LDT_FREE, 0x07, 1, 0, 0, 0) == 0);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 2, 0, 0, &a) == 0 && a.selector == (6u << 3 | 7u)); /* index 0 alone is too short */
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0 && a.selector == 0x07);
    /* run bounds and malformed selectors */
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 0, 0, 0, 0) == 87);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 257, 0, 0, 0) == 87);
    CHECK(ldt(host, W32_LDT_FREE, 0x07, 0, 0, 0, 0) == 87);
    CHECK(ldt(host, W32_LDT_FREE, 0x04, 1, 0, 0, 0) == 87);   /* RPL 0 */
    CHECK(ldt(host, W32_LDT_FREE, 0x03, 1, 0, 0, 0) == 87);   /* GDT selector */
    CHECK(ldt(host, W32_LDT_GET, 64u << 3 | 7u, 0, 0, 0, 0) == 87); /* beyond capacity */
    CHECK(ldt(host, W32_LDT_GET, 63u << 3 | 7u, 0, 0, 0, 0) == 6);  /* unallocated */
    CHECK(ldt(host, W32_LDT_FREE, 63u << 3 | 7u, 1, 0, 0, 0) == 6);
    /* a run with one unallocated entry (7..8) is refused whole: nothing is freed */
    CHECK(host->process->w32->w16_host->allocated_count == 8);
    CHECK(ldt(host, W32_LDT_FREE, 7u << 3 | 7u, 2, 0, 0, 0) == 6);
    CHECK(host->process->w32->w16_host->allocated_count == 8 && host->process->w32->w16_host->allocated[7]);
    /* exhaustion: 8 entries allocated (0..7); 56 remain; a 57 run fails and marks nothing */
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 57, 0, 0, 0) == 8);
    CHECK(host->process->w32->w16_host->allocated_count == 8);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 56, 0, 0, &a) == 0 && a.selector == (8u << 3 | 7u));
    CHECK(host->process->w32->w16_host->allocated_count == 64);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, 0) == 8);
    CHECK(ldt(host, W32_LDT_FREE, 8u << 3 | 7u, 56, 0, 0, 0) == 0);
    CHECK(ldt(host, W32_LDT_FREE, 8u << 3 | 7u, 57, 0, 0, 0) == 87); /* past the capacity */
    /* SET/GET round trip and FREE clearing */
    uint32_t low, high;
    desc(0x30000, 0xffff, 2, 1, 3, 1, 0, 0, 0, &low, &high);
    CHECK(ldt(host, W32_LDT_SET, 0x0f, 0, low, high, 0) == 0);
    CHECK(ldt(host, W32_LDT_GET, 0x0f, 0, 0, 0, &a) == 0 && a.low == low && a.high == high);
    CHECK(ldt(host, W32_LDT_SET, 63u << 3 | 7u, 0, low, high, 0) == 6);
    CHECK(ldt(host, W32_LDT_FREE, 0x0f, 1, 0, 0, 0) == 0);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0 && a.selector == 0x0f);
    CHECK(ldt(host, W32_LDT_GET, 0x0f, 0, 0, 0, &a) == 0 && a.low == 0 && a.high == 0);
    /* leave: entries 0..7 allocated, 8.. free */
}

static uint32_t run(struct proc_thread *t, struct ciuki_w32_win16_args *in, struct trap_frame *tf, bool *replaced)
{
    *replaced = false;
    uint32_t status = w32_win16_call(t, in, tf, replaced);
    return status ? status : in->error;
}
static uint16_t cs16, ss16, ds16;
static void test_run(struct proc_thread *host, struct proc_thread *other)
{
    struct ciuki_w32_ldt_args a;
    uint32_t low, high;
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 3, 0, 0, &a) == 0);
    cs16 = (uint16_t)a.selector; ds16 = cs16 + 8; ss16 = cs16 + 16;
    desc(0x40000, 0x0fff, 0xa, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, cs16, 0, low, high, 0) == 0);
    desc(0x50000, 0xffff, 0x2, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, ds16, 0, low, high, 0) == 0);
    desc(0x60000, 0x1fff, 0x2, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, ss16, 0, low, high, 0) == 0);
    struct trap_frame flat = { .gs = 0x23, .fs = 0x4b, .es = 0x23, .ds = 0x23, .ebx = user_record_va, .ecx = 92,
                               .eax = 0x55, .eip = 0x401000, .cs = 0x1b, .eflags = 0x202, .user_esp = 0x7fff00, .user_ss = 0x23 };
    struct ciuki_w32_win16_args good = { .header = { 1, 92, W32_WIN16, 0 }, .action = W32_W16_RUN,
        .eax = 1, .ebx = 2, .ecx = 3, .edx = 4, .esi = 5, .edi = 6, .ebp = 7, .esp = 0x1ffe, .eip = 0x100, .eflags = 0xffffffffu,
        .cs = cs16, .ss = ss16, .ds = ds16, .es = ds16, .fs = 0, .gs = 3 };
    struct trap_frame tf; bool replaced;
    /* authority and preconditions */
    tf = flat; struct ciuki_w32_win16_args in = good;
    CHECK(run(other, &in, &tf, &replaced) == W32_STATUS_ACCESS_DENIED && in.error == 5 && !replaced);
    tf = flat; in = good; in.action = 2; CHECK(run(host, &in, &tf, &replaced) == 87 && !replaced);
    /* selector rules, one at a time */
    struct { const char *why; void (*mutate)(struct ciuki_w32_win16_args *); } bad[] = {
        { "CS is a data selector", 0 }, { "EIP beyond the CS limit", 0 }, { "SS is a code selector", 0 },
        { "SP beyond the SS limit", 0 }, { "DS unallocated", 0 }, { "ES unallocated, RPL 2", 0 }, { "FS GDT selector", 0 }, { "GS not present", 0 },
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        tf = flat; in = good;
        switch (i) {
        case 0: in.cs = ds16; break;
        case 1: in.eip = 0x1000; break;
        case 2: in.ss = cs16; break;
        case 3: in.esp = 0x2000; break;
        case 4: in.ds = 63u << 3 | 7u; break;
        case 5: in.es = (uint16_t)((62u << 3) | 6u); break;
        case 6: in.fs = 0x23; break;
        case 7: { CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0); in.gs = (uint16_t)a.selector; break; }
        }
        uint32_t got = run(host, &in, &tf, &replaced);
        if (got != 87 || replaced || host->task->w16_run) { fprintf(stderr, "RUN rule %u (%s): got %u\n", i, bad[i].why, got); exit(1); }
        checks++;
        if (i == 7) CHECK(ldt(host, W32_LDT_FREE, a.selector, 1, 0, 0, 0) == 0);
    }
    CHECK(tf.cs == 0x1b && tf.eax == 0x55);
    /* fx-inst-win16: a data register of any RPL names its LDT entry (a
     * moveable handle is the selector minus one, RPL 2; a DPL 3 data load
     * passes max(CPL, RPL) <= DPL for every RPL, Intel SDM Vol. 3A 5.7). */
    tf = flat; in = good; in.es = (uint16_t)(ds16 & ~1u); in.ds = (uint16_t)(ds16 & ~3u);
    CHECK(run(host, &in, &tf, &replaced) == 0 && replaced && tf.es == (uint16_t)(ds16 & ~1u));
    host->task->w16_run = false; tf = flat;
        /* a good frame: installed, flags masked, flat frame saved with the record address */
    tf = flat; in = good;
    CHECK(run(host, &in, &tf, &replaced) == 0 && replaced && host->task->w16_run);
    CHECK(tf.cs == cs16 && tf.eip == 0x100 && tf.user_ss == ss16 && tf.user_esp == 0x1ffe && tf.ds == ds16 && tf.es == ds16 && tf.fs == 0 && tf.gs == 3);
    CHECK(tf.eax == 1 && tf.ebx == 2 && tf.ecx == 3 && tf.edx == 4 && tf.esi == 5 && tf.edi == 6 && tf.ebp == 7);
    CHECK(tf.eflags == (0x40dd5u | 0x202u));
    CHECK(host->task->w16_saved.ebx == user_record_va && host->task->w16_saved.ecx == 92 && host->task->w16_saved.cs == 0x1b);
    /* a second RUN while in RUN is refused */
    struct trap_frame nested = tf; in = good;
    CHECK(run(host, &in, &nested, &replaced) == 87 && !replaced);
    /* resume check with an unchanged LDT: nothing happens */
    g_current = host->task; writes = 0;
    w32_win16_resume(&tf);
    CHECK(host->task->w16_run && writes == 0 && tf.cs == cs16);
    /* INT F0h from the stub segment: #GP with error code F0h*8+2 ends RUN */
    tf.vector = 13; tf.err = (0xf0u << 3) | 2u; tf.eax = 0x1234; tf.eip = 0x102; tf.user_esp = 0x1ff0;
    CHECK(w32_win16_trap(&tf, 0));
    CHECK(!host->task->w16_run && writes == 1);
    CHECK(tf.cs == 0x1b && tf.eip == 0x401000 && tf.eax == 0 && tf.ebx == user_record_va && tf.user_ss == 0x23 && tf.fs == 0x4b);
    struct ciuki_w32_win16_args out; memcpy(&out, user_record, sizeof out);
    CHECK(out.header.version == 1 && out.header.size == 92 && out.header.operation == W32_WIN16 && out.action == W32_W16_RUN);
    CHECK(out.event == W32_W16_EXCEPTION && out.vector == 13 && out.error_code == 0x782 && out.address == 0 && out.error == 0);
    CHECK(out.eax == 0x1234 && out.eip == 0x102 && out.esp == 0x1ff0 && out.cs == cs16 && out.ss == ss16 && out.ds == ds16 && out.gs == 3);
    /* INT 80h: a syscall-gate event, never a syscall */
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    tf.vector = 0x80; tf.err = 0; tf.eax = 96;
    CHECK(w32_win16_trap(&tf, 0) && !host->task->w16_run && tf.eax == 0 && tf.cs == 0x1b);
    memcpy(&out, user_record, sizeof out); CHECK(out.event == W32_W16_SYSCALL_GATE && out.vector == 0x80 && out.eax == 96);
    /* a resolved page fault resumes, an unresolved one is an event with CR2 */
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    tf.vector = 14; tf.err = 6; fault_result = 0;
    CHECK(w32_win16_trap(&tf, 0x50010) && host->task->w16_run && tf.cs == cs16);
    fault_result = -EFAULT;
    CHECK(w32_win16_trap(&tf, 0x50010) && !host->task->w16_run && tf.cs == 0x1b);
    memcpy(&out, user_record, sizeof out); CHECK(out.event == W32_W16_EXCEPTION && out.vector == 14 && out.error_code == 6 && out.address == 0x50010);
    CHECK(host->task->fault_cr2 == 0x50010);
    /* stale frame: FREE of the live DS ends RUN with event 3 at the next return */
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    CHECK(ldt(host, W32_LDT_FREE, ds16, 1, 0, 0, 0) == 0);
    w32_win16_resume(&tf);
    CHECK(!host->task->w16_run && tf.cs == 0x1b && tf.eax == 0);
    memcpy(&out, user_record, sizeof out); CHECK(out.event == W32_W16_STALE_FRAME && out.vector == 0 && out.ds == ds16);
    CHECK(ldt(host, W32_LDT_ALLOC, 0, 1, 0, 0, &a) == 0 && a.selector == ds16);
    desc(0x50000, 0xffff, 0x2, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, ds16, 0, low, high, 0) == 0);
    /* stale frame: SET turning CS into data */
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    desc(0x40000, 0x0fff, 0x2, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, cs16, 0, low, high, 0) == 0);
    w32_win16_resume(&tf);
    CHECK(!host->task->w16_run && tf.cs == 0x1b);
    memcpy(&out, user_record, sizeof out); CHECK(out.event == W32_W16_STALE_FRAME);
    desc(0x40000, 0x0fff, 0xa, 1, 3, 1, 0, 0, 0, &low, &high); CHECK(ldt(host, W32_LDT_SET, cs16, 0, low, high, 0) == 0);
    /* forbidden states and the copy-out failure terminate the host by name */
    tf = flat; tf.cs = cs16; tf.vector = 13; tf.err = 0; host->task->w16_run = false; crashes = 0;
    if (!setjmp(exit_jump)) { w32_win16_trap(&tf, 0); CHECK(0); }
    CHECK(last_exit_code() == (int)W32_STATUS_ACCESS_VIOLATION);
    CHECK(crashes == 1 && strstr(all_logs, "win16 fault pid=1 tid=10 name=win16-outside-run"));
    /* review 1025 #10: the 64-byte Win16 record, not only the Win32 one */
    CHECK(win16_record.version == 1 && win16_record.cs == cs16 && win16_record.vector == 13 &&
          win16_record.group == (host->process->w32->w16_group ? host->process->w32->w16_group->id : 0) &&
          win16_record.generation == (host->process->w32->w16_group ? host->process->w32->w16_group->generation : 0) &&
          win16_code == 13 && strstr(all_logs, "win16 crash record pid=1 name=win16-outside-run"));
    host->process->state = PROC_LIVE; stops = 0;
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    struct trap_frame transfer = tf; transfer.cs = 0x1b; transfer.vector = 13; transfer.err = 0;
    if (!setjmp(exit_jump)) { w32_win16_trap(&transfer, 0); CHECK(0); }
    CHECK(crashes == 2 && strstr(all_logs, "name=win16-flat-transfer") && win16_record.cs == 0x1b && !host->task->w16_run);
    host->process->state = PROC_LIVE; stops = 0;
    tf = flat; in = good; CHECK(run(host, &in, &tf, &replaced) == 0);
    tf.vector = 13; tf.err = 0x782; write_fails = true;
    if (!setjmp(exit_jump)) { w32_win16_trap(&tf, 0); CHECK(0); }
    write_fails = false;
    CHECK(crashes == 3 && strstr(all_logs, "name=win16-run-copy-out") && win16_record.cs == cs16 &&
          win16_record.error_code == 0x782 && win16_regs[7] == tf.user_esp && !host->task->w16_run);
    host->process->state = PROC_LIVE; stops = 0;
    /* a trap of a non-Win32 thread is not ours */
    g_current = other->task; other->process->w32 = 0;
    struct trap_frame native = flat; native.vector = 13;
    CHECK(!w32_win16_trap(&native, 0));
    other->process->w32 = &records[1]; g_current = host->task;
}

struct fixture_file { const uint8_t *bytes; uint32_t size; };
static int fixture_read(void *cookie, uint32_t offset, void *dst, uint32_t n)
{
    struct fixture_file *f = cookie;
    if (offset > f->size || f->size - offset < n) return -EIO;
    memcpy(dst, f->bytes + offset, n); return 0;
}
static int classify(const uint8_t *bytes, uint32_t size, const char **rule)
{
    struct fixture_file f = { bytes, size };
    struct ciuki_file file = { &f, size, fixture_read, 0 };
    return w32_win16_classify(&file, rule);
}
static void test_classification(void)
{
    uint8_t image[256]; const char *rule;
    memset(image, 0, sizeof image); image[0] = 'M'; image[1] = 'Z'; image[60] = 0x80;
    memcpy(image + 0x80, "PE\0\0", 4);
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_PE && !rule);
    memcpy(image + 0x80, "NE", 2); image[0x80 + 54] = 2;
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_NE_WINDOWS && !rule);
    image[0x80 + 54] = 4;
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_NE_WINDOWS);
    image[0x80 + 54] = 1;
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "target-os2"));
    image[0x80 + 54] = 3;
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "target-not-windows"));
    image[0x80 + 54] = 0;
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "target-not-windows"));
    image[0x80 + 54] = 2;
    CHECK(classify(image, 0x80 + 20, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "ne-header-bounds"));
    memcpy(image + 0x80, "LE", 2);
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "image-is-le-lx"));
    memcpy(image + 0x80, "LX", 2);
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "image-is-le-lx"));
    memcpy(image + 0x80, "XX", 2);              /* a DOS program: the PE validator names it */
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_PE);
    image[60] = 0;                              /* no new header */
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_PE);
    image[60] = 0x80;
    CHECK(classify(image, 0x81, &rule) == W32_W16_CLASS_PE);   /* pe-header-bounds, by the PE validator */
    CHECK(classify(image, 30, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "dos-header-truncated"));
    image[1] = 'X';
    CHECK(classify(image, sizeof image, &rule) == W32_W16_CLASS_REFUSED && !strcmp(rule, "dos-magic"));
}

static void test_ledger(void)
{
    const char *check;
    struct process *launcher = make_process(0, 100, 1, true);     /* a desktop-like Win32 process, no group */
    struct process *host = make_process(1, 101, 100, true);
    struct process *bare = make_process(2, 102, 100, false);
    CHECK(w32_win16_host_prepare(bare, &check) == -EINVAL && !strcmp(check, "win16-host-record"));
    /* review r1 F8: only exhaustion is "not enough memory"; an internal state error is ERROR_GEN_FAILURE */
    CHECK(w32_win16_prepare_error(-EINVAL) == 31 && w32_win16_prepare_error(-EAGAIN) == 8 && w32_win16_prepare_error(-ENOMEM) == 8);
    w32_win16_process_init(host); CHECK(!host->w32->w16_group);  /* the launcher is not a member */
    vm_alloc_status = 0; last_vm = (struct ciuki_w32_vm){0};
    CHECK(w32_win16_host_prepare(host, &check) == 0 && !check);
    CHECK(last_vm.address == 0x10000 && last_vm.bytes == 0x90000 && last_vm.flags == W32_MEM_RESERVE);
    struct w16_group *g = host->w32->w16_group;
    CHECK(g && g->id == 1 && g->generation == 1 && g->host_pid == 101 && g->members == 1 && !g->attached && !g->dying);
    CHECK(host->w32->w16_host && threads[1].task->w16_host == host->w32->w16_host);
    CHECK(w32_win16_host(host) && !w32_win16_host(launcher) && w32_win16_member(host) && !w32_win16_member(launcher));
    CHECK(strstr(last_log, "win16 host pid=101 group=1 gen=1 arena=00010000+90000"));
    CHECK(w32_win16_host_prepare(host, &check) == -EINVAL);
    /* a second host in the same process is impossible; a member cannot become a host */
    struct process *child = make_process(3, 103, 101, true);
    w32_win16_process_init(child);
    CHECK(child->w32->w16_group == g && g->members == 2 && !child->w32->w16_attached);
    struct process *grandchild = make_process(4, 104, 103, true);
    w32_win16_process_init(grandchild);
    CHECK(grandchild->w32->w16_group == g && g->members == 3);
    /* fx-win16beta: a Win16 program launched by a member (here the member's own
     * child, spawned by the PE child of the host) starts its own group, as a
     * launch by a non-member does (Wine CreateProcessInternalW ->
     * create_vdm_process); the membership it inherited at spawn is returned. */
    {
        struct process *nested = make_process(7, 113, 103, true);
        w32_win16_process_init(nested);
        CHECK(nested->w32->w16_group == g && g->members == 4);
        CHECK(w32_win16_host_prepare(nested, &check) == 0 && !check);
        struct w16_group *own = nested->w32->w16_group;
        CHECK(own && own != g && own->host_pid == 113 && own->members == 1 && !own->dying);
        CHECK(g->members == 3 && g->host_pid == 101 && w32_win16_host(nested) && !nested->w32->w16_attached);
        CHECK(strstr(last_log, "win16 host pid=113 group=2 gen=1 arena=00010000+90000"));
        CHECK(!w32_win16_attach(nested, host));                    /* never attached to the old group */
        /* a failed reservation after the hand-back leaves neither group referenced */
        struct process *failing = make_process(2, 114, 103, true);
        w32_win16_process_init(failing); CHECK(g->members == 4);
        vm_alloc_status = W32_STATUS_NO_MEMORY;
        CHECK(w32_win16_host_prepare(failing, &check) == -ENOMEM && !strcmp(check, "win16-arena-reserve"));
        CHECK(!failing->w32->w16_group && g->members == 3);
        vm_alloc_status = 0;
        w32_win16_process_cleanup(failing);
        nested->w32->exit_reason = W32_EXIT_NORMAL;
        w32_win16_process_cleanup(nested);
        CHECK(!own->used && g->members == 3);
        w16k_group_ids -= 2;                                      /* keep the ids the rest of the test expects */
        memset(&processes[7], 0, sizeof processes[7]); memset(&processes[2], 0, sizeof processes[2]);
    }
    struct process *stranger = make_process(5, 105, 100, true);
    w32_win16_process_init(stranger);
    CHECK(!stranger->w32->w16_group);
    /* attachment: only the host attaches, only its members, once */
    CHECK(!w32_win16_attach(child, launcher));
    CHECK(!w32_win16_attach(stranger, host));
    CHECK(w32_win16_attach(child, host) && child->w32->w16_attached && g->attached == 1);
    CHECK(!w32_win16_attach(child, host) && g->attached == 1);
    CHECK(!w32_win16_attach(grandchild, child));   /* a member that is not the host */
    /* thread limit: hosts get 32, others keep the general rule */
    host->threads = 31; CHECK(!w32_win16_thread_limit(host));
    host->threads = 32; CHECK(w32_win16_thread_limit(host));
    child->threads = 32; CHECK(!w32_win16_thread_limit(child));
    /* a detached member leaves; a dying group admits no new member */
    w32_win16_process_cleanup(grandchild); CHECK(g->members == 2 && !grandchild->w32->w16_group);
    /* normal host exit: nothing is killed, the LDT goes away, the slot waits for the member */
    stops = 0; host->w32->exit_reason = W32_EXIT_NORMAL;
    /* fx-wormsw16: the production capacity, released by the cleanup */
    CHECK(ldt(&threads[1], W32_LDT_CREATE, 0, W32_LDT_CAPACITY_DEFAULT, 0, 0, 0) == 0);
    CHECK(w32_live_bytes == W32_LDT_CAPACITY_DEFAULT * 9u);
    w32_win16_process_cleanup(host);
    CHECK(!w32_live_bytes);
    CHECK(stops == 0 && !host->w32->w16_host && !host->w32->w16_group && !threads[1].task->w16_host);
    CHECK(g->dying && g->host_pid == 0 && g->members == 1 && g->used);
    CHECK(strstr(all_logs, "win16 host-exit pid=101 group=1 gen=1 reason=normal attached=1"));
    struct process *late = make_process(6, 106, 103, true);
    w32_win16_process_init(late); CHECK(!late->w32->w16_group);
    w32_win16_process_cleanup(child); CHECK(!g->used && g->members == 0 && g->attached == 0);
    /* generation reuse: the next group takes the slot with generation 2 and a fresh id */
    struct process *host2 = make_process(1, 107, 100, true);
    CHECK(w32_win16_host_prepare(host2, &check) == 0);
    struct w16_group *g2 = host2->w32->w16_group;
    CHECK(g2 == g && g2->id == 2 && g2->generation == 2 && g2->members == 1 && !g2->dying);
    struct process *a = make_process(3, 108, 107, true); w32_win16_process_init(a);
    struct process *b = make_process(4, 109, 107, true); w32_win16_process_init(b);
    CHECK(w32_win16_attach(a, host2) && g2->attached == 1 && g2->members == 3);
    /* abnormal host end: the attached live member is terminated, the detached one survives */
    stops = 0; host2->w32->exit_reason = W32_EXIT_CRASH;
    w32_win16_process_cleanup(host2);
    CHECK(stops == 1 && stopped[0] == 108 && b->state == PROC_LIVE && a->state == PROC_STOPPING);
    CHECK(strstr(all_logs, "win16 attached-kill pid=108 by=107") && strstr(all_logs, "reason=abnormal attached=1"));
    /* forged values confer nothing: a process naming the group id is not a member */
    struct process *forger = make_process(5, 110, 100, true);
    w32_win16_process_init(forger); CHECK(!forger->w32->w16_group && !w32_win16_attach(forger, host2));
    w32_win16_process_cleanup(a); w32_win16_process_cleanup(b);
    CHECK(!g2->used);
    /* arena reservation failure rolls the group back */
    struct process *host3 = make_process(1, 111, 100, true);
    vm_alloc_status = W32_STATUS_NO_MEMORY;
    CHECK(w32_win16_host_prepare(host3, &check) == -ENOMEM && !strcmp(check, "win16-arena-reserve"));
    CHECK(!host3->w32->w16_group && !host3->w32->w16_host && !w16k_groups[0].used);
    /* a reservation granted at another address is released again and refused */
    vm_alloc_status = 0; vm_alloc_address = 0x20000; releases = 0;
    struct process *host4 = make_process(1, 112, 100, true);
    CHECK(w32_win16_host_prepare(host4, &check) == -ENOMEM && !strcmp(check, "win16-arena-reserve") && releases == 1);
    CHECK(!host4->w32->w16_group && !host4->w32->w16_host && !w16k_groups[0].used);
    vm_alloc_address = 0;
}

int main(void)
{
    /* host with a prepared record (host_prepare is exercised in test_ledger) */
    struct process *host = make_process(0, 1, 0, true);
    struct process *other = make_process(1, 2, 0, true);
    static struct w16_host record;
    host->w32->w16_host = &record; threads[0].task->w16_host = &record;
    g_current = threads[0].task;
    test_ldt_state_machine(&threads[0], &threads[1]);
    test_validator(&threads[0]);
    test_run(&threads[0], &threads[1]);
    w32_free(record.ldt, record.capacity * 8u); w32_free(record.allocated, record.capacity); memset(&record, 0, sizeof record);
    CHECK(!w32_live_bytes);
    test_production_capacity(&threads[0]);
    host->w32->w16_host = 0; threads[0].task->w16_host = 0;
    (void)other;
    test_classification();
    test_ledger();
    printf("win16 kernel: checks=%u\n", checks);
    return 0;
}
