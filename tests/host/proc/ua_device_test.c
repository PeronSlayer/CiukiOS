/* fx-gpuplat round 4: device areas of the production proc/uaddr.c
 * (ua_shared.fault: a DRM buffer object's client mapping, docs/design/
 * gpu-platform-complete.md 13.1) with fake physical memory: memory-type
 * bits in the PTEs (also across mprotect), absent pages faulted in through
 * the owner, ua_revoke_shared, a revoke racing a fault, refused faults, no
 * pins (get_user_pages' VM_IO|VM_PFNMAP rule), splits, munmap and destroy
 * releasing every reference, and the ordinary shared areas unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main

struct dev {
    uint32_t frames[8], cache;
    int refs, faults, fail;
    struct uaddr *u;
    uint32_t base, revoke_in_fault;
};
static uint32_t d_page(void *o, uint32_t i) { struct dev *d = o; return d->frames[i] ? d->frames[i] | d->cache : 0; }
static void d_retain(void *o) { ((struct dev *)o)->refs++; }
static void d_release(void *o) { ((struct dev *)o)->refs--; }
static int d_fault(void *o, uint32_t i, uint32_t *frame)
{
    struct dev *d = o;
    d->faults++;
    if (d->fail) return d->fail;
    if (d->revoke_in_fault) {          /* the owner revokes while this fault sleeps */
        d->revoke_in_fault--;
        CHECK(ua_revoke_shared(d->u, d->base, 4 * PAGE_SIZE, d) >= 0);
    }
    *frame = d->frames[i] | d->cache;
    return 0;
}
static struct ua_shared device_of(struct dev *d)
{
    return (struct ua_shared){ .object = d, .retain = d_retain, .release = d_release, .page = d_page, .fault = d_fault };
}
static uint32_t entry(struct uaddr *u, uint32_t va) { uint32_t *p = pte(u, va, false); return p ? *p : 0; }
#define USER_WRITE 6u
#define USER_READ 4u

static struct task controller;
int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller;
    struct uaddr u;
    CHECK(!ua_init(&u, 0));
    struct dev d = { .cache = 0x008u /* PTE_PWT: WC through PAT index 1 */, .u = &u };
    for (unsigned i = 0; i < 8; i++) d.frames[i] = pmm_alloc();
    uint32_t absent = d.frames[2];
    d.frames[2] = 0;                                   /* revoked before the map: absent */
    struct ua_shared s = device_of(&d);
    int32_t base = ua_map_shared(&u, 4 * PAGE_SIZE, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, &s);
    CHECK(base > 0);
    d.base = (uint32_t)base;
    CHECK(d.refs == 1 && u.backing == 3);
    for (unsigned i = 0; i < 4; i++) {
        uint32_t e = entry(&u, d.base + i * PAGE_SIZE);
        if (i == 2) CHECK(!(e & PTE_P) && !(e & 0x200u));
        else CHECK((e & ~0xFFFu) == d.frames[i] && (e & (PTE_P | PTE_U | PTE_W | PTE_PWT | PTE_PCD)) == (PTE_P | PTE_U | PTE_W | PTE_PWT));
    }
    printf("device area: pages carry their memory type (PWT), an absent page is not mapped PASS\n");

    /* The absent page faults in through the owner. */
    d.frames[2] = absent;
    CHECK(!ua_fault(&u, d.base + 2 * PAGE_SIZE + 12, USER_WRITE) && d.faults == 1 && u.backing == 4);
    CHECK((entry(&u, d.base + 2 * PAGE_SIZE) & ~0xFFFu) == absent && (entry(&u, d.base + 2 * PAGE_SIZE) & PTE_PWT));
    CHECK(d.refs == 1);                                 /* the fault's own reference went back */
    /* mprotect keeps the memory type; never executable (maximum RW). */
    CHECK(!ua_mprotect(&u, d.base, 4 * PAGE_SIZE, PROT_READ));
    for (unsigned i = 0; i < 4; i++) CHECK((entry(&u, d.base + i * PAGE_SIZE) & (PTE_W | PTE_PWT | PTE_P)) == (PTE_PWT | PTE_P));
    CHECK(ua_mprotect(&u, d.base, PAGE_SIZE, PROT_READ | PROT_EXEC) != 0);
    CHECK(!ua_mprotect(&u, d.base, 4 * PAGE_SIZE, PROT_READ | PROT_WRITE));
    CHECK((entry(&u, d.base) & (PTE_W | PTE_PWT)) == (PTE_W | PTE_PWT));
    printf("device area: a fault installs the owner's frame with its type; mprotect keeps the type, PROT_EXEC refused PASS\n");

    /* Revoke: every page absent, the next accesses fault the new frames. */
    CHECK(ua_revoke_shared(&u, d.base, 4 * PAGE_SIZE, (void *)&u) == 0);   /* another object: untouched */
    CHECK(ua_revoke_shared(&u, d.base, 4 * PAGE_SIZE, &d) == 4 && u.backing == 0);
    for (unsigned i = 0; i < 4; i++) CHECK(!entry(&u, d.base + i * PAGE_SIZE));
    CHECK(ua_revoke_shared(&u, d.base, 4 * PAGE_SIZE, &d) == 0);
    for (unsigned i = 0; i < 4; i++) d.frames[i] = d.frames[i + 4];         /* the object moved */
    CHECK(!ua_fault(&u, d.base + PAGE_SIZE, USER_READ) && (entry(&u, d.base + PAGE_SIZE) & ~0xFFFu) == d.frames[1]);
    /* A revoke while the fault sleeps: the stale frame is never installed;
     * the fault runs again and installs the current one. */
    int before = d.faults;
    d.revoke_in_fault = 1;
    CHECK(!ua_fault(&u, d.base, USER_WRITE) && d.faults == before + 2);
    CHECK((entry(&u, d.base) & ~0xFFFu) == d.frames[0] && !(entry(&u, d.base + PAGE_SIZE) & PTE_P));
    /* A refused fault (the object is in VRAM, or the client closed). */
    d.fail = -EFAULT;
    CHECK(ua_fault(&u, d.base + 3 * PAGE_SIZE, USER_READ) == -EFAULT && !(entry(&u, d.base + 3 * PAGE_SIZE) & PTE_P));
    d.fail = 0;
    CHECK(d.refs == 1);
    printf("revoke: pages absent, refault of the moved object's frames, a revoke during the fault re-runs it, a "
           "refused fault leaves the page absent PASS\n");

    /* Never pinned (copy_from_user and I/O pins refuse device areas). */
    struct ua_pin pin;
    CHECK(ua_pin(&u, &pin, d.base, 16, false) == -EFAULT && !u.pins);
    printf("pins: a device area is never pinned (-EFAULT, the get_user_pages VM_IO|VM_PFNMAP rule) PASS\n");

    /* Split by a partial munmap: two extents, two references; a revoke of
     * the whole range reaches both; munmap of the rest releases all. */
    CHECK(!ua_fault(&u, d.base + 3 * PAGE_SIZE, USER_READ));
    CHECK(!ua_munmap(&u, d.base + PAGE_SIZE, 2 * PAGE_SIZE));
    CHECK(d.refs == 2);
    CHECK(ua_revoke_shared(&u, d.base, 4 * PAGE_SIZE, &d) == 2);
    CHECK(!ua_fault(&u, d.base + 3 * PAGE_SIZE, USER_READ) && (entry(&u, d.base + 3 * PAGE_SIZE) & ~0xFFFu) == d.frames[3]);
    CHECK(ua_fault(&u, d.base + PAGE_SIZE, USER_READ) == -EFAULT);    /* unmapped: no area */
    CHECK(!ua_munmap(&u, d.base, 4 * PAGE_SIZE) && d.refs == 0 && u.backing == 0);
    printf("splits: each extent holds a reference, revoke reaches every extent of the object, munmap releases them PASS\n");

    /* Bounds: a device area is at most 64 MiB (a revoke walks it with
     * interrupts off). The destroy of the space releases a live area. */
    CHECK(ua_map_shared(&u, (64u << 20) + PAGE_SIZE, PROT_READ, PROT_READ, &s) == -EINVAL);
    base = ua_map_shared(&u, 2 * PAGE_SIZE, PROT_READ, PROT_READ, &s);
    CHECK(base > 0 && d.refs == 1);
    ua_destroy(&u);
    CHECK(d.refs == 0);
    /* Ordinary shared areas (no fault): no memory-type bits pass through. */
    struct uaddr v;
    CHECK(!ua_init(&v, 0));
    struct ua_shared plain = s;
    plain.fault = NULL;
    d.cache = 0x018u;
    base = ua_map_shared(&v, PAGE_SIZE, PROT_READ, PROT_READ, &plain);
    CHECK(base > 0 && (entry(&v, (uint32_t)base) & (PTE_PCD | PTE_PWT)) == 0 && (entry(&v, (uint32_t)base) & ~0xFFFu) == d.frames[0]);
    ua_destroy(&v);
    CHECK(d.refs == 0);
    printf("bounds and destroy: 64 MiB limit, ua_destroy releases a live area, plain shared areas take no type bits PASS\n");
    free(ram);
    printf("ua_device_test checks=%u PASS\n", checks);
    return 0;
}
