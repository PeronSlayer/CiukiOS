/* fx-hlplay round 3: VirtualAlloc(MEM_COMMIT)/VirtualFree(MEM_DECOMMIT)
 * pairs on the production Win32 memory code (proc/win32/memory.c over
 * proc/uaddr.c) with fake physical memory. Checks the per-process spares of
 * decommitted pages and prints what one pair costs, in kernel operations and
 * host time. Built twice by host_kernel_tests.sh: sanitized for the checks,
 * -O2 for the costs. SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <time.h>
#undef CLOCKS_PER_SEC
#define main proc_fixture_main
#include "proc_test.c"
#undef main
#include <ciuki/win32.h>
#include <ciuki/w32_objects.h>

/* Boundary stubs of memory.c that this fixture does not exercise. */
uint32_t w32_status(int error) { return error ? 0xc0000000u | (uint32_t)-error : 0; }
bool w32_view_contains(struct uaddr *u, uint32_t va) { (void)u; (void)va; return false; }
uint32_t w32_view_protect(struct uaddr *u, struct ciuki_w32_vm *a) { (void)u; (void)a; return 0xc0000002u; }
#include "../../../src/kernel/proc/win32/memory.c"

/* The commit ledger: every admission is counted; the net charge must come
 * back to zero once the space is gone. */
static unsigned admissions, admitted_pages;
static int64_t charged;
static bool refuse_admission;
bool ledger_commit(enum mm_owner owner, uint32_t pages)
{
    CHECK(owner == MM_USER_PRIVATE);
    admissions++;
    if (refuse_admission) return false;
    admitted_pages += pages; charged += pages;
    return true;
}
void ledger_promise(enum mm_owner owner, int32_t reserved, int32_t committed)
{
    (void)owner; (void)reserved; charged += committed;
}

static unsigned faults;
/* A user write to every page of [base, base+bytes): the #PF the CPU raises
 * for a page that is not present and writable becomes ua_fault. */
static void touch(struct uaddr *u, uint32_t base, uint32_t bytes, uint8_t value)
{
    for (uint32_t va = base; va < base + bytes; va += PAGE_SIZE) {
        uint32_t *p = pte(u, va, false);
        if (!p || (*p & (PTE_P | PTE_W | PTE_U)) != (PTE_P | PTE_W | PTE_U)) {
            CHECK(!ua_fault(u, va, 6)); faults++;
        }
        p = pte(u, va, false);
        CHECK(p && (*p & PTE_P) && (*p & PTE_W));
        memset(P2V(*p & ~(PAGE_SIZE - 1)), value, PAGE_SIZE);
    }
}
static bool zeroed(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    for (uint32_t va = base; va < base + bytes; va += PAGE_SIZE) {
        uint32_t *p = pte(u, va, false);
        if (!p || !(*p & PTE_P)) continue; /* demand-zero on first touch */
        const uint8_t *b = P2V(*p & ~(PAGE_SIZE - 1));
        for (unsigned i = 0; i < PAGE_SIZE; i++) if (b[i]) return false;
    }
    return true;
}
static uint32_t vm(struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t flags)
{
    struct ciuki_w32_vm a = { .address = address, .bytes = bytes, .flags = flags,
                              .protect = W32_PAGE_READWRITE };
    CHECK(!w32_vm_alloc(u, &a));
    return a.address;
}
static void decommit(struct uaddr *u, uint32_t address, uint32_t bytes)
{
    struct ciuki_w32_vm a = { .address = address, .bytes = bytes, .flags = W32_MEM_DECOMMIT };
    CHECK(!w32_vm_free(u, &a));
}
static bool no_access(struct uaddr *u, uint32_t address)
{
    struct ciuki_w32_memory_info info;
    CHECK(!w32_vm_query(u, address, &info));
    uint32_t *p = pte(u, address, false);
    return info.state == W32_MEM_RESERVE && (!p || !(*p & PTE_P)) && ua_fault(u, address, 6) == -EFAULT;
}

static void semantics(void)
{
    unsigned pages0 = pages_used;
    struct uaddr u; CHECK(!ua_init(&u, 0)); u.win32 = true;
#define FRAMES (pages_used - u.as.tables)
    uint32_t region = vm(&u, 0, 1024 * 1024, W32_MEM_RESERVE), group = 8 * PAGE_SIZE;
    uint32_t a = vm(&u, region, group, W32_MEM_COMMIT);
    CHECK(a == region);
    touch(&u, a, group, 0x5a);
    unsigned resident = FRAMES;
    decommit(&u, a, group);
    /* Decommitted: no access, the frames and their charge kept as spares. */
    CHECK(u.spares == 8 && u.spares_kept == 8 && FRAMES == resident);
    for (uint32_t va = a; va < a + group; va += PAGE_SIZE) CHECK(no_access(&u, va));
    /* The same group again: no admission, mapped at commit, zero-filled. */
    unsigned before = admissions; faults = 0;
    CHECK(vm(&u, a, group, W32_MEM_COMMIT) == a);
    CHECK(admissions == before && u.spares == 0 && u.spares_reused == 8 && FRAMES == resident);
    CHECK(zeroed(&u, a, group));
    touch(&u, a, group, 0x33);
    CHECK(!faults);
    /* Another address of the reservation reuses them as well. */
    decommit(&u, a, group);
    uint32_t b = vm(&u, region + 64 * PAGE_SIZE, group, W32_MEM_COMMIT);
    CHECK(admissions == before && !u.spares && FRAMES == resident && zeroed(&u, b, group));
    touch(&u, b, group, 0x44);
    CHECK(!faults);
    /* More spares than needed: the rest stay listed; fewer: the rest is admitted. */
    decommit(&u, b, group);
    CHECK(vm(&u, a, 2 * PAGE_SIZE, W32_MEM_COMMIT) == a && u.spares == 6 && admissions == before);
    CHECK(vm(&u, a + 2 * PAGE_SIZE, 10 * PAGE_SIZE, W32_MEM_COMMIT) == a + 2 * PAGE_SIZE);
    CHECK(!u.spares && admissions == before + 1 && admitted_pages >= 4);
    touch(&u, a, 12 * PAGE_SIZE, 0x11);
    /* The list is bounded: 100 decommitted pages keep UA_SPARE_PAGES. */
    uint32_t big = vm(&u, region + 128 * PAGE_SIZE, 100 * PAGE_SIZE, W32_MEM_COMMIT);
    touch(&u, big, 100 * PAGE_SIZE, 0x22);
    unsigned full = FRAMES;
    decommit(&u, big, 100 * PAGE_SIZE);
    CHECK(u.spares == UA_SPARE_PAGES && FRAMES == full - (100 - UA_SPARE_PAGES));
    /* Release returns every frame of the reservation; the spares stay. */
    struct ciuki_w32_vm release = { .address = region, .flags = W32_MEM_RELEASE };
    CHECK(!w32_vm_free(&u, &release));
    CHECK(u.spares == UA_SPARE_PAGES);
    /* Rollback after spares were taken: the commit crosses into a 4 MiB
     * area with no page table; its allocation fails there, the fallback
     * admission is refused, and the spares already mapped are unmapped and
     * freed with their charge. */
    uint32_t wide = vm(&u, 0, 8 * 1024 * 1024, W32_MEM_RESERVE);
    uint32_t boundary = (wide + 0x400000u) & ~0x3fffffu;
    CHECK(boundary - wide >= 8 * PAGE_SIZE && wide + 8 * 1024 * 1024 - boundary >= 8 * PAGE_SIZE);
    vm(&u, boundary - 8 * PAGE_SIZE, PAGE_SIZE, W32_MEM_COMMIT); /* keeps the lower table */
    touch(&u, boundary - 8 * PAGE_SIZE, PAGE_SIZE, 7);
    unsigned spares = u.spares, held = FRAMES;
    int64_t charge = charged;
    refuse_admission = true;
    alloc_fail = 2; /* the two split extents succeed, the page table fails */
    struct ciuki_w32_vm refused = { .address = boundary - 4 * PAGE_SIZE, .bytes = 8 * PAGE_SIZE,
                                    .flags = W32_MEM_COMMIT, .protect = W32_PAGE_READWRITE };
    CHECK(w32_vm_alloc(&u, &refused));
    alloc_fail = -1; refuse_admission = false;
    CHECK(u.spares_reused > 24); /* some were taken by the failed commit */
    for (uint32_t va = boundary - 4 * PAGE_SIZE; va < boundary + 4 * PAGE_SIZE; va += PAGE_SIZE) {
        uint32_t *p = pte(&u, va, false);
        CHECK(!p || !(*p & PTE_OWN));
        CHECK(no_access(&u, va));
    }
    CHECK(u.spares + 4 == spares && FRAMES == held - 4 && charged == charge - 4);
    release.address = wide;
    CHECK(!w32_vm_free(&u, &release));
    ua_destroy(&u);
    CHECK(pages_used == pages0 && !heap_blocks && charged == 0);
#undef FRAMES
    puts("w32 spares: decommit keeps frames and charge (cap 64), commit reuses them zero-filled and mapped at any address, rollback and teardown balanced PASS");
}

/* A space being torn down keeps nothing; spares held at destroy are freed. */
static void teardown(void)
{
    struct uaddr u; CHECK(!ua_init(&u, 0)); u.win32 = true;
    uint32_t region = vm(&u, 0, 256 * 1024, W32_MEM_RESERVE | W32_MEM_COMMIT);
    touch(&u, region, 16 * PAGE_SIZE, 1);
    decommit(&u, region, 16 * PAGE_SIZE);
    CHECK(u.spares == 16);
    ua_destroy(&u);
    CHECK(!pages_used && !heap_blocks && charged == 0);
    puts("w32 spares: destroy with 16 spares frees them and their charge PASS");
}

/* fx-hlplay round 4: MEM_RELEASE feeds the list; under memory pressure
 * nothing is kept and ua_spare_trim gives every list back. */
static bool pressure;
bool ledger_pressure(void) { return pressure; }
static void release_and_pressure(void)
{
    struct uaddr u; CHECK(!ua_init(&u, 0)); u.win32 = true;
    struct uaddr w; CHECK(!ua_init(&w, 0)); w.win32 = true;
#define FRAMES (pages_used - u.as.tables - w.as.tables)
    uint32_t block = vm(&u, 0, 8 * PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT);
    touch(&u, block, 8 * PAGE_SIZE, 0x77);
    unsigned resident = FRAMES, before = admissions;
    int64_t charge = charged;
    struct ciuki_w32_vm release = { .address = block, .flags = W32_MEM_RELEASE };
    CHECK(!w32_vm_free(&u, &release));
    CHECK(u.spares == 8 && FRAMES == resident && charged == charge);
    /* The reservation is gone; a new block anywhere reuses the frames. */
    struct ciuki_w32_memory_info info;
    CHECK(!w32_vm_query(&u, block, &info) && info.state == W32_MEM_FREE);
    faults = 0;
    uint32_t again = vm(&u, 0, 8 * PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT);
    CHECK(admissions == before && !u.spares && FRAMES == resident && zeroed(&u, again, 8 * PAGE_SIZE));
    touch(&u, again, 8 * PAGE_SIZE, 0x78);
    CHECK(!faults);
    /* Two spaces with spares; the low-water trim frees both lists. */
    release.address = again;
    CHECK(!w32_vm_free(&u, &release) && u.spares == 8);
    uint32_t other = vm(&w, 0, 4 * PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT);
    touch(&w, other, 4 * PAGE_SIZE, 1);
    decommit(&w, other, 4 * PAGE_SIZE);
    CHECK(w.spares == 4);
    unsigned held = FRAMES;
    charge = charged;
    pressure = true;
    CHECK(ua_spare_trim() == 12);
    CHECK(!u.spares && !w.spares && u.spares_trimmed == 8 && w.spares_trimmed == 4);
    CHECK(FRAMES == held - 12 && charged == charge - 12 && !ua_spare_trim());
    /* Under pressure decommit and release free at once. */
    vm(&w, other, 4 * PAGE_SIZE, W32_MEM_COMMIT);
    touch(&w, other, 4 * PAGE_SIZE, 2);
    held = FRAMES;
    decommit(&w, other, 4 * PAGE_SIZE);
    CHECK(!w.spares && FRAMES == held - 4);
    uint32_t third = vm(&u, 0, 2 * PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT);
    touch(&u, third, 2 * PAGE_SIZE, 3);
    release.address = third;
    CHECK(!w32_vm_free(&u, &release) && !u.spares);
    pressure = false;
    release.address = other;
    CHECK(!w32_vm_free(&w, &release));
    ua_destroy(&w); ua_destroy(&u);
    CHECK(!pages_used && !heap_blocks && charged == 0);
#undef FRAMES
    puts("w32 spares: MEM_RELEASE keeps frames and charge for the next block, ua_spare_trim frees every list (12 pages, 2 spaces), nothing kept under pressure PASS");
}

static double now_ms(void)
{
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &t));
    return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}
/* One C-runtime-heap pair: commit a group of PAGES pages inside the
 * reservation, write each page once, decommit it. SPARES=false empties the
 * list after every pair, which is the code before this change. */
static void cost(unsigned pages, bool spares)
{
    struct uaddr u; CHECK(!ua_init(&u, 0)); u.win32 = true;
    uint32_t region = vm(&u, 0, 1024 * 1024, W32_MEM_RESERVE), bytes = pages * PAGE_SIZE;
    /* A resident page of the heap beside the groups keeps their page table,
     * as the rest of a C runtime heap does. */
    vm(&u, region + 64 * PAGE_SIZE, PAGE_SIZE, W32_MEM_COMMIT);
    touch(&u, region + 64 * PAGE_SIZE, PAGE_SIZE, 1);
    const unsigned pairs = 4000;
    unsigned admissions0 = admissions, blocks0 = heap_blocks; faults = 0;
    unsigned frames = 0;
    double start = now_ms();
    for (unsigned i = 0; i < pairs; i++) {
        uint32_t at = region + (i % 4) * bytes;
        unsigned used = pages_used;
        vm(&u, at, bytes, W32_MEM_COMMIT);
        touch(&u, at, bytes, (uint8_t)i);
        frames += pages_used - used;
        decommit(&u, at, bytes);
        if (!spares) spare_drain(&u);
    }
    double ms = now_ms() - start;
    printf("w32 pair pages=%u spares=%s pairs=%u faults_per_pair=%.2f frame_allocs_per_pair=%.2f "
           "admissions_per_pair=%.2f host_us_per_pair=%.2f\n",
           pages, spares ? "on" : "off", pairs, (double)faults / pairs, (double)frames / pairs,
           (double)(admissions - admissions0) / pairs, ms * 1000.0 / pairs);
    (void)blocks0;
    ua_destroy(&u);
    CHECK(!pages_used && !heap_blocks && charged == 0);
}

int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller;
    semantics();
    teardown();
    release_and_pressure();
    for (unsigned pages = 1; pages <= 16; pages *= 4) { cost(pages, false); cost(pages, true); }
    free(ram);
    printf("w32_spare_test checks=%u PASS\n", checks);
    return 0;
}
