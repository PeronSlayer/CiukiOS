/* fx-commitwait: every task-context commit admission of the Win32 personality
 * waits for the pagefile to grow before it refuses (ciuki/commit.h), as the
 * Windows 98 VMM grows its dynamic swap file on demand (Windows 98 Resource
 * Kit, chapter 26 "Optimizing the Swap File"; Microsoft KB Q128327). The
 * harness models the ledger and the pager (kernel_core_test.c: commit_limit,
 * commit_swap, commit_growable, pager_commit_wait): the store grows by 16 MiB
 * extents and the modelled wait is refused under any held kmutex, so a site
 * that waited with its section lock held would fail here.
 *
 * The DLL is generated (no game bytes): the shape of the trial's failing
 * load, a relocatable DLL whose 840-page SizeOfImage (3.4 MB) rests on
 * 0x600 bytes of raw data, loaded through the cached relocated path.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CW_IMAGE_PAGES 840u
static char cw_failure[64];
static unsigned cw_records, cw_error;
static void cw_klog(const char *line)
{
    const char *at = strstr(line, " check="), *error = strstr(line, " error=");
    if (strncmp(line, "[win32] load pid=", 17) || !at)
        return;
    cw_records++;
    cw_error = error ? (unsigned)strtoul(error + 7, 0, 10) : 0;
    snprintf(cw_failure, sizeof(cw_failure), "%s", at + 7);
    char *space = strchr(cw_failure, ' ');
    if (space)
        *space = 0;
}
/* Round 2: run fn as another task would while the waiter sleeps (the model's
 * on_commit_wait), with the commit limit lifted for its own admissions; the
 * limit the waiter sees afterwards counts what fn committed. */
static void (*cw_during)(void);
static void cw_other_task(void)
{
    int64_t limit = commit_limit;
    commit_limit = -1;
    cw_during();
    commit_limit = limit;
}
static void cw_while_waiting(void (*fn)(void)) { cw_during = fn; on_commit_wait = cw_other_task; }
/* headroom pages above what is committed now, an empty published pagefile
 * and growable pages the store can still grow by. */
static void cw_limit(int64_t headroom, int64_t growable)
{
    commit_limit = commit_total() + headroom;
    commit_swap = 0;
    commit_growable = growable;
    commit_waits = commit_growths = commit_wait_locked = 0;
    cw_records = 0;
    cw_failure[0] = 0;
}
static void cw_unlimited(void) { commit_limit = -1; commit_swap = commit_growable = 0; on_commit_wait = 0; }
/* make_reloc_dll's DLL (base 0x10000000, a HIGHLOW at 0x1010) stretched to
 * 840 pages: .text keeps 512 raw bytes in 838 pages, .reloc is the last. */
static void make_vgui2_dll(uint8_t *b)
{
    make_reloc_dll(b);
    uint8_t *o = b + 0x98, *text = o + 224, *reloc = text + 40;
    put32(o + 56, CW_IMAGE_PAGES * PAGE_SIZE);
    put32(text + 8, (CW_IMAGE_PAGES - 2) * PAGE_SIZE);
    put32(reloc + 12, (CW_IMAGE_PAGES - 1) * PAGE_SIZE);
    put32(o + 96 + 5 * 8, (CW_IMAGE_PAGES - 1) * PAGE_SIZE);
}
static uint32_t cw_reserve(struct process *p, uint32_t at, uint32_t bytes)
{
    struct ciuki_w32_vm hold = request(at, bytes, W32_MEM_RESERVE, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory, &hold) && hold.address == at);
    return hold.address;
}
/* Fact 2 of the directive: the relocated clone of an 840-page image is
 * admitted while the commit headroom is below its page count. */
static void cw_image_cache(void)
{
    memset(model_key_files, 0, sizeof(model_key_files));
    snprintf(model_key_files[0].path, sizeof(model_key_files[0].path), "/vgui2.dll");
    model_key_files[0].generation = 1;
    model_keys = true;
    make_vgui2_dll(dll_data);
    struct w32_image *im = calloc(1, sizeof(*im));
    struct ciuki_file file = { dll_data, 0xa00, pe_read, 0 };
    CHECK(im && !w32_pe_validate(&file, im) && im->bytes == CW_IMAGE_PAGES * PAGE_SIZE && im->directories[11]);
    free(im);
    struct process *p, *q;
    struct proc_thread *tp = cache_process(&p);
    cw_reserve(p, 0x10000000, 0x10000); /* the preferred base is taken: relocate */
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(tp, "/vgui2.dll", &h)); /* the miss builds the pristine section */
    struct image_entry *e = image_cache_entry_for("/vgui2.dll");
    CHECK(e && e->pristine && ((struct section_data *)e->pristine->u.section)->count == CW_IMAGE_PAGES);
    cw_limit(64, 2 * 4096);
    uint32_t base = 0, relocations = image_cache_stats.relocations;
    uint32_t status = cache_image(tp, &h, 0, &base);
    if (status || cw_records)
        fprintf(stderr, "vgui2 load: status=%#x check=%s waits=%u growths=%u locked=%u\n", status, cw_failure,
                commit_waits, commit_growths, commit_wait_locked);
    CHECK(!status && base && base != 0x10000000 && !cw_records);
    CHECK(image_cache_stats.relocations == relocations + 1 && p->w32->ldr_relocated == 1);
    CHECK(mapped32(p, base + 0x1010) == base + 0x1000 && mapped32(p, base + 0x98 + 28) == 0x10000000);
    CHECK(commit_growths >= 1 && !commit_wait_locked && commit_swap >= CW_IMAGE_PAGES - 64);
    headers_release(p, h.address);
    printf("PASS fx-commitwait image cache: 840-page relocated clone with 64 pages of headroom loads at %#x "
           "after %u pagefile growth(s) (%lld pages), no wait under a lock\n",
           base, commit_growths, (long long)commit_swap);
    /* VirtualProtect: the header page of the image view becomes writable,
     * its missing copy-on-write credit is admitted beyond RAM. */
    cw_limit(0, 4096);
    struct ciuki_w32_vm protect = request(base, PAGE_SIZE, 0, W32_PAGE_READWRITE);
    uint32_t protected_status = w32_vm_protect(p->memory, &protect);
    CHECK(!protected_status && commit_growths == 1 && !commit_wait_locked);
    const uint32_t word = 0x5a5aa5a5;
    CHECK(!ua_user_write(p->memory, base + 0x40, &word, 4) && mapped32(p, base + 0x40) == word);
    puts("PASS fx-commitwait VirtualProtect: a copy-on-write credit beyond RAM grows the pagefile");
    /* A store that cannot grow: the refusal is named "commit" (it was
     * reported as relocation-base-collision), and nothing stays committed. */
    struct proc_thread *tq = cache_process(&q);
    cw_reserve(q, 0x10000000, 0x10000);
    cw_reserve(q, base, 0x10000); /* the existing variant's base too: a new clone */
    CHECK(!cache_headers(tq, "/vgui2.dll", &h));
    cw_limit(64, 0);
    int64_t committed = commit_total();
    uint32_t other = 0;
    status = cache_image(tq, &h, 0, &other);
    if (!status || strcmp(cw_failure, "commit"))
        fprintf(stderr, "vgui2 refused: status=%#x check=%s records=%u\n", status, cw_failure, cw_records);
    CHECK(status && !other && cw_records == 1 && !strcmp(cw_failure, "commit"));
    CHECK(commit_waits >= 1 && !commit_growths && commit_total() == committed);
    CHECK(cw_error == 8);
    headers_release(q, h.address);
    puts("PASS fx-commitwait image cache: a store that cannot grow refuses the clone, logged check=commit, "
         "nothing left committed");
    /* Round 2 (review F5): a load that cannot be relocated (W32_LDR_EXACT)
     * at a taken base is a collision, refused before any credit admission:
     * no pagefile wait, error 193 (it was check=commit after a wait). */
    CHECK(!cache_headers(tq, "/vgui2.dll", &h));
    cw_limit(0, 0);
    committed = commit_total();
    status = cache_image(tq, &h, W32_LDR_EXACT, &other);
    if (!status || strcmp(cw_failure, "relocation-base-collision") || commit_waits)
        fprintf(stderr, "vgui2 exact: status=%#x check=%s error=%u waits=%u\n", status, cw_failure, cw_error,
                commit_waits);
    CHECK(status && !strcmp(cw_failure, "relocation-base-collision") && cw_error == 193);
    CHECK(!commit_waits && commit_total() == committed);
    headers_release(q, h.address);
    puts("PASS fx-commitwait image cache: an exact load at a taken base is a collision (error 193) before any "
         "commit wait");
    cw_unlimited();
    stop_collect(q);
    stop_collect(p);
    model_keys = false;
    w32_image_cache_flush();
    CHECK(!image_cache_valid());
}
/* CreateFileMapping (pagefile-backed: the whole size commits at creation),
 * MapViewOfFile(FILE_MAP_COPY) (a credit per page) and VirtualAlloc of
 * 32 MB (8192 pages, more than one 16 MiB extent). */
static void cw_sections(void)
{
    struct process *p;
    struct proc_thread *t = cache_process(&p);
    cw_limit(8, 4096);
    struct ciuki_w32_section_args sec = { .kind = W32_SEC_PAGEFILE, .bytes = 64 * PAGE_SIZE,
                                          .protect = W32_PAGE_READWRITE };
    CHECK(!w32_section_call(t, &sec) && !sec.error && sec.result);
    CHECK(commit_growths == 1 && !commit_wait_locked);
    cw_limit(8, 4096);
    struct ciuki_w32_view_args copy = { .action = W32_VIEW_MAP, .section = sec.result, .bytes = 64 * PAGE_SIZE,
                                        .access = W32_FILE_MAP_COPY };
    CHECK(!w32_view_call(t, &copy) && !copy.error && copy.address);
    CHECK(commit_growths == 1 && !commit_wait_locked);
    const uint32_t word = 0x600dc0de;
    CHECK(!ua_user_write(p->memory, copy.address + 63 * PAGE_SIZE, &word, 4) &&
          mapped32(p, copy.address + 63 * PAGE_SIZE) == word);
    cw_limit(64, 3 * 4096);
    struct ciuki_w32_vm big = request(0, 32u * 1024 * 1024, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory, &big) && big.address && commit_growths == 1 && commit_swap == 2 * 4096);
    CHECK(!ua_user_write(p->memory, big.address + 32u * 1024 * 1024 - 4, &word, 4));
    puts("PASS fx-commitwait CreateFileMapping/MapViewOfFile(COPY)/VirtualAlloc 32 MB: admitted after the "
         "pagefile grows, no wait under a lock");
    /* No growth possible: each refuses, as Windows does at the commit limit. */
    cw_limit(8, 0);
    int64_t committed = commit_total();
    struct ciuki_w32_section_args refused = sec;
    refused.result = refused.error = 0;
    CHECK(!w32_section_call(t, &refused) && refused.error && !refused.result && commit_total() == committed);
    struct ciuki_w32_view_args refused_view = copy;
    refused_view.address = refused_view.error = 0;
    CHECK(!w32_view_call(t, &refused_view) && refused_view.error && commit_total() == committed);
    CHECK(commit_waits >= 2 && !commit_growths);
    puts("PASS fx-commitwait: a pagefile that cannot grow refuses the section and the view, nothing committed");
    /* fx-pagergrow round 2 (review r1 finding 6): VirtualAlloc refused
     * through the drop-the-pin-and-retry path (ua_w32_change: the
     * admission under the pin refuses without waiting, the wait runs with
     * no pin held and is refused). RESERVE|COMMIT returns NO_MEMORY,
     * commits nothing and leaves no reservation (the fresh one is
     * released); COMMIT of an existing reservation leaves it reserved. */
    const uint32_t at = 0x30000000u, span = 8u * 1024 * 1024;
    CHECK(!ua_find(p->memory, at));
    cw_limit(8, 0);
    committed = commit_total();
    struct ciuki_w32_vm none = request(at, span, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
    uint32_t refused_alloc = w32_vm_alloc(p->memory, &none);
    CHECK(refused_alloc == W32_STATUS_NO_MEMORY && commit_total() == committed);
    CHECK(commit_waits >= 1 && !commit_growths && !commit_wait_locked && !ua_find(p->memory, at));
    cw_unlimited();
    uint32_t reserved_at = cw_reserve(p, at, span);
    cw_limit(8, 0);
    committed = commit_total();
    struct ciuki_w32_vm commit_only = request(reserved_at, span, W32_MEM_COMMIT, W32_PAGE_READWRITE);
    CHECK(w32_vm_alloc(p->memory, &commit_only) == W32_STATUS_NO_MEMORY && commit_total() == committed);
    CHECK(commit_waits >= 1 && !commit_growths && !commit_wait_locked);
    const struct ua_extent *kept = ua_find(p->memory, reserved_at);
    CHECK(kept && kept->w32_state == W32_MEM_RESERVE && kept->base == reserved_at && kept->end == reserved_at + span);
    cw_unlimited();
    CHECK(!w32_vm_free(p->memory, &(struct ciuki_w32_vm){ .address = reserved_at, .flags = W32_MEM_RELEASE }));
    puts("PASS fx-pagergrow: VirtualAlloc refused through the retry path is NO_MEMORY, nothing committed, the "
         "fresh reservation released and an existing one left reserved");
    cw_unlimited();
    CHECK(!w32_vm_free(p->memory, &(struct ciuki_w32_vm){ .address = big.address, .flags = W32_MEM_RELEASE }));
    copy.action = W32_VIEW_UNMAP;
    CHECK(!w32_view_call(t, &copy) && !copy.error);
    CHECK(!w32_handle_close(p, sec.result));
    stop_collect(p);
}
/* Demand-paged image sections commit a page at each read-in under the
 * section lock: the lock is released across the growth wait. */
static void cw_paged_discard_all(struct section_data *sd)
{
    kmutex_lock(&sd->lock);
    paged_discard(sd, sd->count); /* the second chance */
    paged_discard(sd, sd->count);
    kmutex_unlock(&sd->lock);
    CHECK(!sd->resident);
}
/* Round 2 (review F3, F7): what other tasks do while a page-in waits for the
 * pagefile. The model's wait runs them (on_commit_wait) after the waiter
 * released its section lock and, for a view fault, its view's active count:
 * - another fault or read pages in the same page: the waiter commits nothing
 *   and uses that page;
 * - the medium is removed: -ENXIO (the "insert the disk" prompt), nothing
 *   committed;
 * - VirtualProtect and the view's unmap run at once (they treated an active
 *   view as busy: DEVICE_BUSY, -EBUSY, a pinned teardown), and the fault
 *   finds no view afterwards. */
static struct w32_object *cw_object;
static struct section_data *cw_section;
static struct process *cw_process;
static uint32_t cw_offset, cw_view, cw_status;
static int cw_result;
static int64_t cw_total;
static bool cw_active_seen;
static void cw_read_same(void)
{
    uint8_t byte;
    CHECK(!cw_section->lock.owner); /* the waiter released its section lock */
    struct w32_view *v = cw_view ? view_at(cw_process->memory, cw_view) : 0;
    cw_active_seen = v && v->active;
    cw_result = w32_image_section_read(cw_object, cw_offset, &byte, 1);
}
static void cw_detach(void)
{
    CHECK(!cw_section->lock.owner);
    cw_section->backing->attached = false;
}
static void cw_protect_unmap(void)
{
    CHECK(!cw_section->lock.owner);
    struct ciuki_w32_vm protect = request(cw_view, PAGE_SIZE, 0, W32_PAGE_READONLY);
    cw_status = w32_vm_protect(cw_process->memory, &protect);
    cw_result = w32_image_view_unmap(cw_process, cw_view);
    cw_total = commit_total(); /* the view's credits are released with it */
}
static void cw_paged_round2(struct big_image *b, struct w32_object *o, const struct w32_image *im, struct process *p,
                            uint32_t base)
{
    struct section_data *sd = o->u.section;
    cw_object = o; cw_section = sd; cw_process = p;
    uint8_t got = 0;
    /* A section read: another reader pages the page in meanwhile. */
    cw_paged_discard_all(sd);
    uint32_t at = b->payload_rva + 6u * 1024 * 1024 + 3;
    cw_offset = at; cw_view = 0;
    cw_limit(0, 4096);
    int64_t before = commit_total();
    cw_while_waiting(cw_read_same);
    CHECK(!w32_image_section_read(o, at, &got, 1) && got == big_byte(b, b->payload_off + at - b->payload_rva));
    CHECK(!cw_result && commit_total() == before + 1 && sd->resident == 1 && !commit_wait_locked);
    /* A section read: the medium is removed meanwhile. */
    cw_paged_discard_all(sd);
    cw_limit(0, 4096);
    before = commit_total();
    cw_while_waiting(cw_detach);
    CHECK(w32_image_section_read(o, at, &got, 1) == -ENXIO && commit_total() == before && !sd->resident);
    sd->backing->attached = true;
    puts("PASS fx-commitwait paged section read: after the wait the page another reader read is used, a removed "
         "medium is -ENXIO, nothing committed by the waiter");
    /* A view fault: another fault pages the page in meanwhile; the view is
     * not active while the faulting thread waits. */
    cw_paged_discard_all(sd);
    at = b->payload_rva + 7u * 1024 * 1024 + 9;
    cw_offset = at; cw_view = base + at;
    cw_limit(0, 4096);
    before = commit_total();
    cw_while_waiting(cw_read_same);
    CHECK(!w32_view_access(p->memory, base + at, false));
    CHECK(!cw_result && !cw_active_seen && commit_total() == before + 1 && sd->resident == 1);
    CHECK(big_mapped(p, base + at) == big_byte(b, b->payload_off + at - b->payload_rva));
    /* A view fault: the medium is removed meanwhile. */
    cw_paged_discard_all(sd);
    cw_limit(0, 4096);
    before = commit_total();
    cw_while_waiting(cw_detach);
    CHECK(w32_view_access(p->memory, base + at, false) == -ENXIO && commit_total() == before && !sd->resident);
    sd->backing->attached = true;
    puts("PASS fx-commitwait paged view fault: the wait holds neither the section lock nor the view; the page "
         "another fault read is used, a removed medium is -ENXIO");
    /* A view fault: VirtualProtect and the unmap of the view meanwhile. */
    cw_paged_discard_all(sd);
    cw_limit(0, 4096);
    before = commit_total();
    cw_view = base;
    cw_status = cw_result = -1;
    cw_while_waiting(cw_protect_unmap);
    CHECK(!w32_view_access(p->memory, base + at, false)); /* no view any more: not a section fault */
    if (cw_status || cw_result)
        fprintf(stderr, "protect/unmap during the wait: status=%#x unmap=%d\n", cw_status, cw_result);
    CHECK(!cw_status && !cw_result && !view_at(p->memory, base) && !sd->resident);
    CHECK(commit_total() == cw_total && cw_total <= before); /* the waiter committed nothing */
    cw_unlimited();
    uint32_t again = base; /* the caller unmaps it */
    CHECK(!w32_image_view_map(p, o, im, false, &again) && again == base);
    puts("PASS fx-commitwait paged view fault: VirtualProtect and the view's unmap run during the wait (no "
         "DEVICE_BUSY, no -EBUSY)");
}
static void cw_paged(void)
{
    struct big_image *b = &big_images[0];
    big_make(b, "/cwpaged.exe", false, false);
    unsigned live = big_backings_live;
    struct ciuki_file f;
    big_open(b, &f);
    static struct w32_image im;
    CHECK(!w32_pe_validate(&f, &im));
    uint8_t digest[32] = { 0xc0, 0x33, 0x17 };
    struct w32_object *o = 0;
    CHECK(!w32_image_section_new_paged(&f, &im, digest, &o) && o);
    struct section_data *sd = o->u.section;
    cw_paged_discard_all(sd);
    struct process *p;
    struct proc_thread *t = cache_process(&p);
    uint32_t at = b->payload_rva + 5u * 1024 * 1024 + 77;
    uint8_t got = 0;
    cw_limit(0, 4096);
    CHECK(!w32_image_section_read(o, at, &got, 1) && got == big_byte(b, b->payload_off + at - b->payload_rva));
    CHECK(commit_growths == 1 && !commit_wait_locked && sd->resident == 1);
    puts("PASS fx-commitwait paged section read: the page-in commitment waits with the section lock released");
    uint32_t base = 0;
    cw_unlimited();
    CHECK(!w32_image_view_map(p, o, &im, false, &base) && base);
    cw_paged_discard_all(sd);
    at = b->payload_rva + 9u * 1024 * 1024 + 5;
    cw_limit(0, 4096);
    g_current = t->task;
    CHECK(big_mapped(p, base + at) == big_byte(b, b->payload_off + at - b->payload_rva));
    CHECK(commit_growths == 1 && !commit_wait_locked && sd->resident == 1);
    puts("PASS fx-commitwait paged view fault: the page-in commitment waits with the section lock released");
    cw_paged_discard_all(sd);
    cw_limit(0, 0);
    /* w32_fault turns this -ENOMEM into STATUS_IN_PAGE_ERROR with
     * STATUS_INSUFFICIENT_RESOURCES (exception.c, unchanged). */
    unsigned refused = w32_paged_stats.refused;
    CHECK(w32_view_access(p->memory, base + at, false) == -ENOMEM && w32_paged_stats.refused == refused + 1);
    CHECK(!commit_growths && commit_waits >= 1 && !commit_wait_locked && !sd->resident);
    puts("PASS fx-commitwait paged view fault: a store that cannot grow refuses the page-in (-ENOMEM, "
         "STATUS_IN_PAGE_ERROR), nothing committed");
    cw_unlimited();
    cw_paged_round2(b, o, &im, p, base);
    CHECK(!w32_image_view_unmap(p, base));
    stop_collect(p);
    w32_release(o);
    f.close(f.cookie);
    CHECK(big_backings_live == live);
}
/* Round 2 (review F2): two Win32 processes start while the KUSER_SHARED_DATA
 * section's commitment waits for the pagefile. The first section to finish
 * becomes the shared one: both map the frame the tick publisher writes
 * (w32_shared_frame). Before, the second start found no published section,
 * created its own, and one process kept a frame that was never updated. */
static struct process *cw_second;
static int cw_second_result;
static void cw_second_start(void) { cw_second_result = w32_shared_map(cw_second); }
static void cw_shared(void)
{
    struct process *a, *b;
    struct proc_thread *ta = cache_process(&a);
    cache_process(&b);
    /* Neither maps the shared section any more: the next mapping is the first. */
    g_current = &controller;
    CHECK(!ua_w32_release(a->memory, CIUKI_W32_SHARED, true) && !ua_w32_release(b->memory, CIUKI_W32_SHARED, true));
    CHECK(!w32_shared_frame);
    g_current = ta->task;
    unsigned sections = w32_accounts.sections;
    cw_limit(0, 4096);
    cw_second = b;
    cw_second_result = -1;
    cw_while_waiting(cw_second_start);
    CHECK(!w32_shared_map(a) && !cw_second_result);
    CHECK(commit_waits >= 1 && !commit_wait_locked && w32_accounts.sections == sections + 1);
    uint32_t fa = mapped_frame(a, CIUKI_W32_SHARED), fb = mapped_frame(b, CIUKI_W32_SHARED);
    if (fa != fb || fa != w32_shared_frame)
        fprintf(stderr, "shared frames: a=%#x b=%#x published=%#x\n", fa, fb, w32_shared_frame);
    CHECK(fa == fb && fa == w32_shared_frame);
    cw_unlimited();
    stop_collect(b);
    stop_collect(a);
    puts("PASS fx-commitwait KUSER_SHARED_DATA: two first mappings during the pagefile wait share one section "
         "and the published frame");
}
static void test_commitwait(void)
{
    void (*saved)(const char *) = on_klog_line;
    on_klog_line = cw_klog;
    cw_shared();
    cw_image_cache();
    cw_sections();
    cw_paged();
    on_klog_line = saved;
    cw_unlimited();
}
