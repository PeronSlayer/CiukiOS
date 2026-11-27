/* fx-i915 round 9: long-lived pins of user memory and the change notifier
 * of the production proc/uaddr.c (ua_user_pin/ua_user_unpin/ua_user_plain,
 * ua_set_user_notifier; Linux mm/gup.c pin_user_pages_fast as
 * gem/i915_gem_userptr.c takes it, and the mmu notifiers), with fake
 * physical memory: every pinned page is the space's own private frame (a
 * zero frame is copied first), the frames outlive munmap and the destroy of
 * the space until the unpin, which then frees them; the notifier runs
 * before munmap, mprotect, brk, a private-copy alias and the destroy
 * (exiting); refusals (read-only for write, device area, hole, unaligned,
 * closing space) take nothing; user_plain answers the same rule.
 * docs/design/f7-family-intel-gen2-gen3.md section 20.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main

static struct { unsigned calls, exiting; uint32_t base, end; void *identity; } note;
static void record(void *identity, uint32_t base, uint32_t end, bool exiting)
{
    note.calls++; note.exiting += exiting; note.base = base; note.end = end; note.identity = identity;
}
static uint32_t entry(struct uaddr *u, uint32_t va) { uint32_t *p = pte(u, va, false); return p ? *p : 0; }
static uint32_t dev_frame;
static uint32_t d_page(void *o, uint32_t i) { (void)o; (void)i; return dev_frame; }
static void d_ref(void *o) { (void)o; }
static int d_fault(void *o, uint32_t i, uint32_t *frame) { (void)o; (void)i; *frame = dev_frame; return 0; }

static struct task controller;
int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    controller.state = T_RUNNING; g_current = &controller;
    static int identity;
    struct uaddr u;
    CHECK(!ua_init(&u, &identity));
    ua_set_user_notifier(record);
    struct ciuki_mmap_args a = { .size = sizeof(a), .length = 8 * PAGE_SIZE, .prot = PROT_READ | PROT_WRITE,
                                 .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1 };
    int32_t base = ua_mmap(&u, &a);
    CHECK(base > 0);
    uint32_t b = (uint32_t)base;
    /* Touch two pages; the others stay untouched (zero frame or absent). */
    CHECK(!ua_write(&u, b, "userptr", 8));
    CHECK(!ua_write(&u, b + 3 * PAGE_SIZE, "page3", 6));
    unsigned used0 = pages_used;
    uint32_t phys[8] = { 0 };
    struct ua_user_pin *pin = NULL;
    CHECK(ua_user_pin(&u, b, 4, true, phys, &pin) == 0 && pin);
    for (unsigned i = 0; i < 4; i++) {
        uint32_t e = entry(&u, b + i * PAGE_SIZE);
        CHECK((e & PTE_P) && (e & ~0xFFFu) == phys[i]);
        struct ua_extent *x = ua_find(&u, b + i * PAGE_SIZE);
        struct ua_frame *f = area_slot(x, b + i * PAGE_SIZE)->frame;
        CHECK(f && f->phys == phys[i] && f->refs == 1 && f->holds == 1 && !f->zero);
    }
    CHECK(!memcmp(P2V(phys[0]), "userptr", 8) && !memcmp(P2V(phys[3]), "page3", 6));
    CHECK(pages_used >= used0 + 2);                       /* the two untouched pages got private frames */
    struct ua_user_stats st;
    ua_user_get_stats(&st);
    CHECK(st.pins == 1 && st.pages_pinned == 4 && st.pages_live == 4);
    printf("pin: every page the space's own private frame (untouched pages copied from the zero frame), one hold "
           "each, PHYS = the PTE frames PASS\n");

    /* The GPU writes the pinned frame; the process sees it (the same frame). */
    memcpy(P2V(phys[1]), "gpu", 4);
    char got[8] = { 0 };
    CHECK(!ua_read(&u, got, b + PAGE_SIZE, 4) && !strcmp(got, "gpu"));
    /* munmap notifies first, succeeds (a long-lived pin is no VA lease),
     * and the frames survive until the unpin, which frees them. */
    unsigned used1 = pages_used;
    note.calls = 0;
    CHECK(ua_munmap(&u, b, 2 * PAGE_SIZE) == 0);
    CHECK(note.calls == 1 && note.base == b && note.end == b + 2 * PAGE_SIZE && note.identity == &identity && !note.exiting);
    CHECK(!(entry(&u, b) & PTE_P) && pages_used == used1);  /* range gone, frames kept */
    CHECK(!memcmp(P2V(phys[0]), "userptr", 8) && !memcmp(P2V(phys[1]), "gpu", 4));
    /* mprotect notifies; the remaining pinned pages stay mapped. */
    note.calls = 0;
    CHECK(!ua_mprotect(&u, b + 2 * PAGE_SIZE, 2 * PAGE_SIZE, PROT_READ));
    CHECK(note.calls == 1 && note.base == b + 2 * PAGE_SIZE && note.end == b + 4 * PAGE_SIZE);
    CHECK((entry(&u, b + 3 * PAGE_SIZE) & ~0xFFFu) == phys[3]);
    ua_user_unpin(pin);
    CHECK(pages_used == used1 - 2);                         /* the two orphaned frames freed at the unpin */
    ua_user_get_stats(&st);
    CHECK(st.unpins == 1 && st.pages_live == 0 && st.pages_orphaned == 2);
    printf("munmap and mprotect: the notifier runs first; munmap succeeds and the pinned frames outlive the range "
           "(bytes intact) until the unpin frees them; mapped pinned pages stay the process's PASS\n");

    /* Refusals take nothing: a read-only range for write, a hole, an
     * unaligned base, a device area. */
    unsigned used2 = pages_used;
    CHECK(ua_user_pin(&u, b + 2 * PAGE_SIZE, 2, true, phys, &pin) == -EFAULT && !pin);
    CHECK(ua_user_pin(&u, b, 1, false, phys, &pin) == -EFAULT && !pin);          /* unmapped */
    CHECK(ua_user_pin(&u, b + 2 * PAGE_SIZE + 4, 1, false, phys, &pin) == -EFAULT && !pin);
    dev_frame = pmm_alloc();
    struct ua_shared dev = { .object = &dev_frame, .retain = d_ref, .release = d_ref, .page = d_page, .fault = d_fault };
    int32_t dbase = ua_map_shared(&u, PAGE_SIZE, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, &dev);
    CHECK(dbase > 0);
    CHECK(ua_user_pin(&u, (uint32_t)dbase, 1, false, phys, &pin) == -EFAULT && !pin);
    CHECK(!ua_user_plain(&u, (uint32_t)dbase, PAGE_SIZE) && !ua_user_plain(&u, b, PAGE_SIZE));
    CHECK(ua_user_plain(&u, b + 2 * PAGE_SIZE, 2 * PAGE_SIZE) == 1);
    /* A read pin of a read-only range works (no FOLL_WRITE). */
    CHECK(ua_user_pin(&u, b + 2 * PAGE_SIZE, 2, false, phys, &pin) == 0 && pin);
    ua_user_unpin(pin);
    CHECK(pages_used == used2 + 1);                         /* only the device page the test allocated */
    ua_user_get_stats(&st);
    CHECK(st.refused == 4 && st.pins == 2 && st.unpins == 2 && st.pages_live == 0);
    printf("refusals: write pin of a read-only range, a hole, an unaligned base and a device area answer -EFAULT and "
           "keep nothing; user_plain follows the same rule; a read pin of a read-only range works PASS\n");

    /* A private-copy alias of a pinned range notifies the source first
     * (COW write-protect: MMU_NOTIFY_PROTECTION_PAGE). */
    CHECK(!ua_mprotect(&u, b + 2 * PAGE_SIZE, 2 * PAGE_SIZE, PROT_READ | PROT_WRITE));
    struct uaddr v;
    CHECK(!ua_init(&v, 0));
    note.calls = 0;
    int32_t alias = ua_alias(&v, &u, b + 2 * PAGE_SIZE, 2 * PAGE_SIZE, PROT_READ, true);
    CHECK(alias > 0 && note.calls == 1 && note.base == b + 2 * PAGE_SIZE);
    /* A write pin after the alias gets the process's own copy again (the
     * frame is shared copy-on-write: FOLL_PIN breaks it). */
    CHECK(ua_user_pin(&u, b + 3 * PAGE_SIZE, 1, true, phys, &pin) == 0);
    char shadow[8] = { 0 };
    CHECK(!ua_read(&v, shadow, (uint32_t)alias + PAGE_SIZE, 6) && !strcmp(shadow, "page3"));
    memcpy(P2V(phys[0]), "pinned", 7);
    CHECK(!ua_read(&v, shadow, (uint32_t)alias + PAGE_SIZE, 6) && !strcmp(shadow, "page3"));   /* the copy kept */
    CHECK(!ua_read(&u, shadow, b + 3 * PAGE_SIZE, 7) && !strcmp(shadow, "pinned"));
    ua_destroy(&v);
    printf("alias: a private-copy alias notifies the source; a later write pin breaks copy-on-write, the alias keeps "
           "its copy PASS\n");

    /* The destroy notifies (exiting) over the whole space, before anything
     * goes; the pinned frame survives the space and the unpin frees it. */
    note.calls = note.exiting = 0;
    unsigned used3 = pages_used;
    uint32_t keep = phys[0];
    ua_destroy(&u);
    CHECK(note.calls == 1 && note.exiting == 1 && note.identity == &identity);
    CHECK(!memcmp(P2V(keep), "pinned", 7) && pages_used < used3);
    unsigned used4 = pages_used;
    ua_user_unpin(pin);
    CHECK(pages_used == used4 - 1);
    ua_user_get_stats(&st);
    CHECK(st.pages_live == 0 && st.pins == st.unpins);
    /* A closing space refuses new pins. */
    struct uaddr w;
    CHECK(!ua_init(&w, &identity));
    w.closing = true;
    CHECK(ua_user_pin(&w, 0x40000000u, 1, false, phys, &pin) == -EFAULT && !pin);
    w.closing = false;
    ua_destroy(&w);
    pmm_free(dev_frame);
    ua_set_user_notifier(NULL);
    printf("destroy: the notifier runs once with exiting set, the pinned frame outlives the space and the unpin frees "
           "it; a closing space refuses pins PASS\n");
    free(ram);
    printf("ua_user_pin_test checks=%u PASS\n", checks);
    return 0;
}
