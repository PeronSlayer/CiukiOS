/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tdfxfin Part 12: proc/thread.c arch_user_step, the single-step
 * executor's per-thread record and scratch, cut from the production source
 * by tests/host/test_user_trap.py (USER_TRAP_STEP_SOURCE) and compiled
 * against the fakes below: the scratch is allocated once per thread and
 * reused while it is the same extent of the same address space, owned by
 * the thread; an exec (another space), an munmap or a replacement (another
 * generation) allocates a new one and the stale address is never returned;
 * a Win32 space takes the locked Win32 allocation, never a POSIX mapping; an
 * allocation that fails leaves no scratch, one with an unexpected extent
 * layout is released at once (a fault never leaves one behind). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/user_trap.h>

#define PROT_READ 1u
#define PROT_WRITE 2u
#define MAP_PRIVATE 2u
#define MAP_ANONYMOUS 0x20u
#define CIUKI_SYSCALL_ERROR_MAX 4095u
enum ua_kind { UA_ANON, UA_IMAGE, UA_HEAP, UA_STACK, UA_GUARD, UA_TLS, UA_SHARED, UA_W32 };
struct ua_extent { uint32_t base, end, owner; uint64_t generation; enum ua_kind kind; bool live; };
struct uaddr { bool win32; struct ua_extent e[8]; };
struct process { struct uaddr *memory; };
struct proc_thread { struct process *process; uint32_t tid; };
struct task { struct user_trap_step *trap_step; struct proc_thread *thread; };
struct ciuki_mmap_args { uint32_t size, hint, length, prot, flags; int32_t fd; uint32_t offset; };

static struct task *g_current;
static uint64_t generations;
static unsigned mmaps, w32_maps, munmaps, w32_releases;
static bool fail_alloc, short_extent;
static struct proc_thread *proc_thread_for(struct task *k) { return k->thread; }
static void *kzalloc(size_t n) { return calloc(1, n); }
static struct ua_extent *ua_find(struct uaddr *u, uint32_t va)
{
    for (unsigned i = 0; i < 8; i++)
        if (u->e[i].live && va >= u->e[i].base && va < u->e[i].end) return &u->e[i];
    return NULL;
}
static uint32_t place(struct uaddr *u, uint32_t bytes, enum ua_kind kind)
{
    static uint32_t next = 0x40000000u;
    for (unsigned i = 0; i < 8; i++)
        if (!u->e[i].live) {
            uint32_t base = next;
            next += 0x10000u;
            u->e[i] = (struct ua_extent){base, base + (short_extent ? 4096u : bytes), 0, ++generations, kind, true};
            return base;
        }
    return 0;
}
static int32_t ua_mmap(struct uaddr *u, const struct ciuki_mmap_args *a)
{
    mmaps++;
    if (u->win32) return -1;                       /* -EPERM, as proc/uaddr.c */
    if (fail_alloc || a->size != sizeof(*a) || a->prot != (PROT_READ | PROT_WRITE) ||
        a->flags != (MAP_PRIVATE | MAP_ANONYMOUS) || a->fd != -1) return -12;
    return (int32_t)place(u, a->length, UA_ANON);
}
static int w32_map_system(struct uaddr *u, uint32_t bytes, uint32_t owner, uint32_t *base)
{
    w32_maps++;
    if (fail_alloc || !u->win32) return -12;
    *base = place(u, (bytes + 0xffffu) & ~0xffffu, UA_W32);     /* 64 KiB granularity */
    ua_find(u, *base)->owner = owner;
    return 0;
}
static int ua_munmap(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    (void)bytes;
    munmaps++;
    struct ua_extent *e = ua_find(u, base);
    if (e) e->live = false;
    return 0;
}
static int ua_w32_release(struct uaddr *u, uint32_t base, bool internal)
{
    (void)internal;
    w32_releases++;
    struct ua_extent *e = ua_find(u, base);
    if (e) e->live = false;
    return 0;
}

#include USER_TRAP_STEP_SOURCE

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main(void)
{
    static struct uaddr space, exec_space, win32_space = {.win32 = true};
    struct process proc = {&space};
    struct proc_thread thread = {&proc, 17};
    struct task task = {NULL, &thread}, kernel = {NULL, NULL};

    g_current = NULL;
    CHECK(!arch_user_step(true) && !arch_user_step(false));
    g_current = &kernel;                                   /* no process thread */
    CHECK(!arch_user_step(true) && !arch_user_step(false));

    g_current = &task;
    CHECK(!arch_user_step(false) && !mmaps);              /* never created by a query */
    struct user_trap_step *s = arch_user_step(true);
    CHECK(s && s == task.trap_step && s->scratch && mmaps == 1 && !w32_maps);
    struct ua_extent *e = ua_find(&space, s->scratch);
    CHECK(e && e->owner == 17 && e->kind == UA_ANON && e->end - e->base == USER_TRAP_SCRATCH);
    CHECK(s->space == &space && s->generation == e->generation);
    uint32_t first = s->scratch;
    CHECK(arch_user_step(true) == s && s->scratch == first && mmaps == 1);   /* reused */
    CHECK(arch_user_step(false) == s);

    /* the program unmapped it: a new one, never the stale address */
    e->live = false;
    CHECK(arch_user_step(true) == s && s->scratch && s->scratch != first && mmaps == 2);
    /* replaced by another mapping at the same address */
    e = ua_find(&space, s->scratch);
    uint32_t second = s->scratch;
    e->generation = ++generations;
    e->owner = 0;
    CHECK(arch_user_step(true) == s && s->scratch != second && mmaps == 3);
    /* re-created for this thread (a split or a re-protection makes a
     * new extent): another generation, the same owner */
    e = ua_find(&space, s->scratch);
    uint32_t again = s->scratch;
    e->generation = ++generations;
    CHECK(arch_user_step(true) == s && s->scratch != again && mmaps == 4);
    /* another thread's extent at that address */
    e = ua_find(&space, s->scratch);
    e->owner = 18;
    uint32_t third = s->scratch;
    CHECK(arch_user_step(true) == s && s->scratch != third && mmaps == 5);
    /* armed: the record as it is, no allocation in between */
    s->armed = 1;
    ua_find(&space, s->scratch)->live = false;
    CHECK(arch_user_step(true) == s && mmaps == 5);
    s->armed = 0;
    CHECK(arch_user_step(true) == s && mmaps == 6);

    /* exec: another address space, even one holding an extent that looks
     * the same (base, owner, generation) */
    e = ua_find(&space, s->scratch);
    exec_space.e[0] = *e;
    proc.memory = &exec_space;
    CHECK(arch_user_step(true) == s && s->space == &exec_space && ua_find(&exec_space, s->scratch) && mmaps == 7);
    exec_space.e[0].live = false;

    /* allocation failure: no scratch, the instruction is refused */
    ua_find(&exec_space, s->scratch)->live = false;
    fail_alloc = true;
    CHECK(arch_user_step(true) == s && !s->scratch && !s->space && mmaps == 8);
    fail_alloc = false;
    /* an unexpected layout is released at once */
    short_extent = true;
    CHECK(arch_user_step(true) == s && !s->scratch && munmaps == 1);
    short_extent = false;
    CHECK(arch_user_step(true) == s && s->scratch && munmaps == 1);

    /* Win32: the locked Win32 allocation, owned by the thread */
    proc.memory = &win32_space;
    unsigned before = mmaps;
    CHECK(arch_user_step(true) == s && s->scratch && w32_maps == 1 && mmaps == before && s->space == &win32_space);
    e = ua_find(&win32_space, s->scratch);
    CHECK(e && e->kind == UA_W32 && e->owner == 17 && e->end - e->base >= USER_TRAP_SCRATCH);
    CHECK(arch_user_step(true) == s && w32_maps == 1);
    short_extent = true;
    e->live = false;
    CHECK(arch_user_step(true) == s && !s->scratch && w32_maps == 2 && w32_releases == 1);
    short_extent = false;

    free(task.trap_step);
    if (failures) { fprintf(stderr, "user-trap-step-alloc: FAIL (%d)\n", failures); return 1; }
    fprintf(stderr, "user-trap-step-alloc: PASS\n");
    return 0;
}
