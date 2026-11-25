/* fx-peimage: PE images whose loader view exceeds the 32 MiB snapshot bound
 * run from demand-paged image sections (sections.c, imagecache.c). The
 * images are generated (no installer bytes): a 64 MiB + 8 KiB readable,
 * discardable section as WinZip Self-Extractor's _winzip_, unsigned and
 * signed (a certificate after a 1 MiB overlay), and a relocatable DLL of the
 * same size. fdtable.c's paged file and backing are modelled here (refs,
 * holds, detach at zero holds, adopt); files_test exercises the production
 * backing over FAT and ISO 9660.
 * SPDX-License-Identifier: GPL-2.0-only */
struct big_image {
    const char *path;
    uint8_t head[4096]; /* file bytes below head_bytes: headers, code, relocations */
    uint32_t head_bytes, view, file_bytes, payload_rva, payload_off, payload;
};
struct file_image_backing {
    struct big_image *image;
    uint32_t refs, active;
    bool attached;
    int fail;
    unsigned reads;
};
static struct big_image big_images[3];
static unsigned big_backings_live;
static uint8_t big_byte(const struct big_image *b, uint32_t o)
{ return o < b->head_bytes ? b->head[o] : (uint8_t)(o * 7u + (o >> 12) * 13u + 1u); }
static struct big_image *big_for(const char *path)
{
    for (unsigned i = 0; i < ARRAY_SIZE(big_images); i++)
        if (big_images[i].path && !strcmp(big_images[i].path, path)) return &big_images[i];
    return 0;
}
static uint32_t big_file_bytes(const struct big_image *b) { return b->file_bytes; }
struct big_file { struct file_image_backing *backing; };
int file_image_backing_read(struct file_image_backing *k, uint32_t off, void *dst, uint32_t n)
{
    if (!k || !k->attached) return -ENXIO;
    if (k->fail) return k->fail;
    if (off > k->image->view || n > k->image->view - off) return -EIO;
    uint8_t *d = dst;
    for (uint32_t i = 0; i < n; i++) d[i] = big_byte(k->image, off + i);
    k->reads++;
    return 0;
}
static int big_read(void *cookie, uint32_t off, void *dst, uint32_t n)
{ return file_image_backing_read(((struct big_file *)cookie)->backing, off, dst, n); }
void file_image_backing_get(struct file_image_backing *k) { k->refs++; }
void file_image_backing_put(struct file_image_backing *k)
{
    CHECK(k && k->refs);
    if (--k->refs) return;
    CHECK(!k->active);
    big_backings_live--;
    free(k);
}
int file_image_backing_hold(struct file_image_backing *k)
{
    if (!k->attached) return -ENXIO;
    k->active++;
    return 0;
}
void file_image_backing_unhold(struct file_image_backing *k)
{
    CHECK(k->active);
    if (!--k->active) k->attached = false; /* detached: nothing retained */
}
bool file_image_backing_attached(const struct file_image_backing *k) { return k && k->attached; }
uint32_t file_image_backing_bytes(const struct file_image_backing *k) { return k->image->view; }
static void big_close(void *cookie)
{
    struct big_file *f = cookie;
    file_image_backing_unhold(f->backing);
    file_image_backing_put(f->backing);
    free(f);
}
struct file_image_backing *file_image_backing_of(const struct ciuki_file *f)
{ return f && f->read == big_read ? ((struct big_file *)f->cookie)->backing : 0; }
int file_image_backing_adopt(struct file_image_backing *k, const struct ciuki_file *fresh)
{
    struct file_image_backing *f = file_image_backing_of(fresh);
    if (!f || f == k || k->attached || !f->attached || f->image != k->image) return -EINVAL;
    f->attached = false;
    k->attached = true;
    k->active++;
    return 0;
}
static void big_open(struct big_image *b, struct ciuki_file *out)
{
    struct big_file *f = calloc(1, sizeof(*f));
    struct file_image_backing *k = calloc(1, sizeof(*k));
    CHECK(f && k);
    *k = (struct file_image_backing){ .image = b, .refs = 1, .active = 1, .attached = true };
    f->backing = k;
    big_backings_live++;
    *out = (struct ciuki_file){ f, b->view, big_read, big_close };
}
/* make_pe's EXE (console, entry .text at 0x1000) or make_reloc_dll's DLL
 * (base 0x10000000, a HIGHLOW at 0x1010), plus the mapped payload section. */
static void big_make(struct big_image *b, const char *path, bool dll, bool signed_)
{
    memset(b, 0, sizeof(*b));
    b->path = path;
    uint8_t *h = b->head;
    put16(h, 0x5a4d); put32(h + 60, 0x80); put32(h + 0x80, 0x4550); put16(h + 0x84, 0x14c);
    put16(h + 0x86, dll ? 3 : 2); put16(h + 0x94, 224); put16(h + 0x96, dll ? 0x2102 : 0x102);
    uint8_t *o = h + 0x98, *s = o + 224;
    b->payload = 64u * 1024 * 1024 + 0x2000;
    b->payload_rva = dll ? 0x3000 : 0x2000;
    b->payload_off = dll ? 1536 : 1024;
    put16(o, 0x10b); put32(o + 16, 0x1000); put32(o + 28, dll ? 0x10000000 : 0x400000);
    put32(o + 32, 4096); put32(o + 36, 512); put32(o + 56, b->payload_rva + b->payload); put32(o + 60, 512);
    put16(o + 68, 3); put32(o + 72, 0x100000); put32(o + 76, 4096); put32(o + 92, 16);
    memcpy(s, ".text", 5); put32(s + 8, 0x1000); put32(s + 12, 0x1000); put32(s + 16, 512); put32(s + 20, 512);
    put32(s + 36, 0x60000020); s += 40;
    h[512] = 0xc3;
    if (dll) {
        memcpy(s, ".reloc", 6); put32(s + 8, 0x1000); put32(s + 12, 0x2000); put32(s + 16, 512); put32(s + 20, 1024);
        put32(s + 36, 0x42000040); s += 40;
        put32(o + 96 + 5 * 8, 0x2000); put32(o + 100 + 5 * 8, 12);
        put32(h + 1024, 0x1000); put32(h + 1028, 12); put16(h + 1032, 0x3010); put16(h + 1034, 0);
        put32(h + 512 + 0x10, 0x10001000);
    }
    memcpy(s, "_winzip_", 8); put32(s + 8, b->payload); put32(s + 12, b->payload_rva); put32(s + 16, b->payload);
    put32(s + 20, b->payload_off); put32(s + 36, 0x42000040); /* initialized, discardable, readable */
    b->head_bytes = b->payload_off;
    b->view = b->payload_off + b->payload;
    b->file_bytes = b->view + (signed_ ? 1024u * 1024 + 8 : 0);
    if (signed_) { put32(o + 96 + 4 * 8, b->view + 1024 * 1024); put32(o + 100 + 4 * 8, 8); }
}
static void big_digest(const struct big_image *b, char hex[65])
{
    static uint8_t chunk[PAGE_SIZE];
    struct sha256_ctx hash;
    uint8_t digest[32];
    sha256_init(&hash);
    for (uint32_t at = 0; at < b->view; at += PAGE_SIZE) {
        uint32_t n = b->view - at < PAGE_SIZE ? b->view - at : PAGE_SIZE;
        for (uint32_t i = 0; i < n; i++) chunk[i] = big_byte(b, at + i);
        sha256_update(&hash, chunk, n);
    }
    sha256_final(&hash, digest);
    sha256_hex(digest, hex);
}
static struct proc_thread *big_spawn(const struct ciuki_file *f, const char *path, struct process **out)
{
    struct proc_strings *s = proc_strings_new();
    CHECK(s && !proc_strings_add(s, path, (uint32_t)strlen(path) + 1, false));
    CHECK(proc_spawn_file(proc_supervisor(), f, s, 0, 0, 0, 0, out) > 0);
    proc_strings_free(s);
    struct proc_thread *t = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
        if (proc_thread_slot(i) && proc_thread_slot(i)->process == *out) t = proc_thread_slot(i);
    CHECK(t);
    g_current = t->task; t->task->state = T_RUNNING;
    return t;
}
static uint8_t big_mapped(struct process *p, uint32_t va)
{ uint8_t v = 0; int r = ua_read(p->memory, &v, va, 1); if (r) fprintf(stderr, "big_mapped va=%08x err=%d free=%u stats=%u/%u/%u/%u\n", va, r, pmm_free_count(), w32_paged_stats.page_ins, w32_paged_stats.discards, w32_paged_stats.errors, w32_paged_stats.refused); CHECK(!r); return v; }
static uint32_t big_resident(struct w32_object *o) { return w32_image_section_resident(o); }
static uint32_t big_hog[HOST_PAGES];
static void test_paged_image(void)
{
    memset(model_key_files, 0, sizeof(model_key_files));
    static const char *const names[] = { "/big.exe", "/bigsigned.exe", "/big.dll" };
    for (unsigned i = 0; i < 3; i++) {
        snprintf(model_key_files[i].path, sizeof(model_key_files[i].path), "%s", names[i]);
        model_key_files[i].generation = 1;
    }
    big_make(&big_images[0], "/big.exe", false, false);
    big_make(&big_images[1], "/bigsigned.exe", false, true);
    big_make(&big_images[2], "/big.dll", true, false);
    struct big_image *bx = &big_images[0], *bs = &big_images[1], *bd = &big_images[2];
    CHECK(bx->view > CIUKI_ELF_BYTES_MAX && bx->view >= 64u * 1024 * 1024 && bs->file_bytes > bs->view);
    char expected[65], hex[65];
    big_digest(bx, expected);
    model_keys = true;
    make_pe(loader_data, true);
    loader_missing = false;
    static const struct ciuki_file_ops ops = { .open = loader_open };
    proc_set_file_ops(&ops);
    struct process *parent = proc_supervisor(), *b, *c;
    int32_t promised = promises[MM_USER_SHARED][1];
    unsigned base_pages = pages_used;
    /* Miss: the view is hashed once while streamed; nothing is copied. */
    unsigned reads = model_key_reads;
    uint64_t hashed = sha256_bytes_hashed;
    struct ciuki_file f;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/big.exe", &f));
    struct image_entry *e = image_cache_entry_for("/big.exe");
    CHECK(w32_image_cache_file(&f) && f.bytes == bx->view && e && e->paged && e->refs == 1 && e->file_bytes == bx->view);
    CHECK(model_key_reads == reads + 1 && sha256_bytes_hashed - hashed == bx->view);
    sha256_hex(e->digest, hex);
    CHECK(!strcmp(hex, expected));
    /* Only metadata: two 4-byte arrays and a flag byte per page (16 388 pages). */
    CHECK(w32_image_section_paged(e->pristine) && big_resident(e->pristine) <= 1 && pages_used - base_pages < 64);
    CHECK(!w32_image_section_find(&(struct w32_image){ .base = 0x400000, .bytes = bx->payload_rva + bx->payload },
                                  e->digest)); /* never shared by digest: it holds its file */
    struct file_image_backing *k = e->backing;
    CHECK(k->attached && k->active == 1); /* the reference (the miss's file is closed) */
    /* Spawn: the seed view maps the paged section; pages come in on touch. */
    struct proc_thread *tb = big_spawn(&f, "/big.exe", &b);
    f.close(f.cookie);
    CHECK(b->w32->ldr_source == e && e->refs == 1 && k->attached && k->active == 2); /* source + seed view */
    CHECK(big_mapped(b, 0x401000) == 0xc3 && big_mapped(b, 0x400000) == 'M');
    const uint32_t payload = 0x400000 + bx->payload_rva;
    const uint32_t probes[] = { 0, 1, 40u * 1024 * 1024 + 123, bx->payload - 1 };
    for (unsigned i = 0; i < ARRAY_SIZE(probes); i++)
        CHECK(big_mapped(b, payload + probes[i]) == big_byte(bx, bx->payload_off + probes[i]));
    CHECK(big_resident(e->pristine) <= 8 && pages_used - base_pages < 256);
    struct ciuki_w32_compat_args id;
    hashed = sha256_bytes_hashed;
    exe_identity(tb, hex, &id);
    CHECK(sha256_bytes_hashed == hashed && !strcmp(hex, expected) && id.file_size == bx->view &&
          id.image_size == bx->payload_rva + bx->payload);
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(tb, "/big.exe", &h) && h.bytes == 512 && h.source == bx->view && !b->w32->ldr_source);
    uint32_t base = 0;
    CHECK(!cache_image(tb, &h, 0, &base) && base == 0x400000 && !e->refs && k->active == 1); /* the view alone */
    headers_release(b, h.address);
    {   /* fx-hlacc3: the running EXE's file is in use while its view maps it. */
        struct file_image_key key; model_key_fill("/big.exe", bx->file_bytes, &key);
        CHECK(w32_image_entry_mapped(key.vfs, key.volume, key.parent, key.index, key.first));
    }
    puts("PASS fx-peimage paged EXE: 64 MiB+ view hashed once while streamed, no copy, seed view pages in on touch, "
         "fingerprint = SHA-256 of the view, HEADERS binds the retained entry");
    /* Memory ceiling: with 48 free frames, every payload page is read in turn;
     * clean pages are discarded (second chance) and the reads stay exact. */
    for (uint32_t at = 0; at < bx->payload; at += 4u * 1024 * 1024) (void)big_mapped(b, payload + at); /* page tables */
    unsigned hogs = 0;
    for (uint32_t page; (page = pmm_alloc());) big_hog[hogs++] = page;
    for (unsigned i = 0; i < 48 && hogs; i++) pmm_free(big_hog[--hogs]);
    uint32_t discards = w32_paged_stats.discards, pages = bx->payload / PAGE_SIZE;
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t at = i * PAGE_SIZE + (i * 37u) % PAGE_SIZE;
        if (big_mapped(b, payload + at) != big_byte(bx, bx->payload_off + at)) CHECK(!"paged byte");
    }
    CHECK(big_resident(e->pristine) <= 48 + 8 && w32_paged_stats.discards - discards >= pages - 64);
    while (hogs) pmm_free(big_hog[--hogs]);
    CHECK(promises[MM_USER_SHARED][1] - promised >= (int32_t)big_resident(e->pristine));
    printf("PASS fx-peimage memory ceiling: %u payload pages read with 48 free frames, resident=%u discards=%u\n",
           pages, big_resident(e->pristine), w32_paged_stats.discards - discards);
    /* Pressure: the reclaim worker's trim gives clean mapped pages back. */
    struct section_data *sd = e->pristine->u.section;
    uint32_t resident = big_resident(e->pristine);
    int32_t before = promises[MM_USER_SHARED][1];
    model_pressure = true;
    uint32_t trimmed = w32_image_cache_trim();
    trimmed += w32_image_cache_trim();
    model_pressure = false;
    CHECK(trimmed && big_resident(e->pristine) == resident - trimmed && sd->committed == big_resident(e->pristine));
    CHECK(before - promises[MM_USER_SHARED][1] == (int32_t)trimmed);
    CHECK(big_mapped(b, payload + 7) == big_byte(bx, bx->payload_off + 7)); /* read again from the file */
    puts("PASS fx-peimage pressure: trim discards clean pages of a mapped paged image, commitment follows residence");
    /* Medium loss: a page not resident raises STATUS_IN_PAGE_ERROR. */
    uint32_t gone = 0;
    for (uint32_t i = 2; i < sd->count && !gone; i++)
        if (!sd->pages[i]) gone = 0x400000 + i * PAGE_SIZE;
    CHECK(gone);
    k->fail = -ENXIO;
    k->fail = 0;
    (void)big_mapped(b, 0x401000);
    k->fail = -ENXIO;
    uint8_t byte;
    CHECK(ua_read(b->memory, &byte, gone, 1) && big_mapped(b, 0x401000) == 0xc3); /* resident pages stay */
    static uint8_t area[512] __attribute__((aligned(16)));
    uint8_t *saved_area = tb->task->fpu_area; bool saved_win32 = tb->task->win32;
    tb->task->fpu_area = area; tb->task->win32 = true; b->w32_dispatcher = 0x70011000; g_current = tb->task;
    const uint32_t statuses[] = { 0xC000000Eu, 0xC0000185u };
    for (unsigned i = 0; i < 2; i++) {
        k->fail = i ? -EIO : -ENXIO;
        struct trap_frame tf = { .vector = 14, .err = 4, .gs = 0x23, .fs = 0x4b, .es = 0x23, .ds = 0x23, .cs = 0x1b,
            .user_ss = 0x23, .eip = 0x401000, .user_esp = tb->stack_base + tb->stack_bytes - 32, .eflags = 0x202 };
        CHECK(w32_fault(&tf, gone) && tf.eip == b->w32_dispatcher);
        struct w32_frame frame;
        CHECK(!ua_read(b->memory, &frame, tf.user_esp, sizeof(frame)));
        CHECK(frame.exception.code == 0xC0000006u && frame.exception.count == 3 && !frame.exception.information[0] &&
              frame.exception.information[1] == gone && frame.exception.information[2] == statuses[i]);
        struct ciuki_w32_context context = frame.context;
        CHECK(w32_continue(tb, &tf, &context) && !tb->w32_delivery);
    }
    fpu_task_release(tb->task); tb->task->fpu_area = saved_area; tb->task->win32 = saved_win32;
    k->fail = 0;
    CHECK(big_mapped(b, gone) == big_byte(bx, gone - 0x400000 - bx->payload_rva + bx->payload_off));
    puts("PASS fx-peimage medium loss: in-page error 0xC0000006 (status 0xC000000E removed medium, 0xC0000185 read error), "
         "resident pages unaffected, readable again with the medium");
    /* A relocated paged DLL: pages the fixups wrote are its own and stay. */
    struct ciuki_w32_vm hold = request(0x10000000, 0x10000, W32_MEM_RESERVE, W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(b->memory, &hold));
    uint32_t moved = cache_load(tb, "/big.dll", 0);
    struct image_entry *ed = image_cache_entry_for("/big.dll");
    CHECK(moved && moved != 0x10000000 && ed && ed->paged && ed->variant[0].section);
    struct section_data *vd = ed->variant[0].section->u.section;
    CHECK(vd->paged && vd->relocated && vd->backing == ed->backing);
    CHECK(mapped32(b, moved + 0x1010) == 0x10001000 + (moved - 0x10000000) && mapped32(b, moved + 0x98 + 28) == moved);
    CHECK((vd->paged_flags[0] & PAGED_DIRTY) && (vd->paged_flags[1] & PAGED_DIRTY) && !(vd->paged_flags[2] & PAGED_DIRTY));
    CHECK(big_mapped(b, moved + bd->payload_rva + 5) == big_byte(bd, bd->payload_off + 5));
    model_pressure = true;
    for (unsigned i = 0; i < 4; i++) w32_image_cache_trim();
    model_pressure = false;
    CHECK(vd->pages[0] && vd->pages[1] && !vd->pages[2]); /* .reloc (clean) went, fixups stayed */
    CHECK(mapped32(b, moved + 0x1010) == 0x10001000 + (moved - 0x10000000) && mapped32(b, moved + 0x98 + 28) == moved);
    CHECK(big_mapped(b, moved + bd->payload_rva + 5) == big_byte(bd, bd->payload_off + 5));
    struct ciuki_w32_loader_args unmap = { .action = W32_LDR_UNMAP, .address = moved };
    CHECK(!w32_loader_call(tb, &unmap));
    puts("PASS fx-peimage relocated paged DLL: fixup and ImageBase pages dirty and kept under pressure, clean pages re-read");
    /* OPEN of a retained paged image path is refused: OPEN copies the file. */
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/bigsigned.exe", &f));
    struct image_entry *es = image_cache_entry_for("/bigsigned.exe");
    CHECK(es && es->paged && es->file_bytes == bs->view && f.bytes == bs->view);
    struct proc_thread *tc = big_spawn(&f, "/bigsigned.exe", &c);
    f.close(f.cookie);
    CHECK(!ua_write(c->memory, tc->teb + 1536, "/bigsigned.exe", 15));
    struct ciuki_w32_loader_args open = { .action = W32_LDR_OPEN, .path = tc->teb + 1536 };
    CHECK(w32_loader_call(tc, &open) == W32_STATUS_INVALID_IMAGE_FORMAT && !c->w32->ldr_source);
    stop_collect(c);
    puts("PASS fx-peimage signed SFX: certificate after the overlay outside the view, OPEN of a paged image refused");
    /* Idle: the backing detaches (no file held), resident pages stay cached;
     * a hit attaches it again without reading or hashing the view. */
    g_current = tb->task;
    stop_collect(b);
    CHECK(e->valid && !e->refs && entry_idle(e) && !k->attached && !k->active);
    {
        struct file_image_key key; model_key_fill("/big.exe", bx->file_bytes, &key);
        CHECK(!w32_image_entry_mapped(key.vfs, key.volume, key.parent, key.index, key.first));
    }
    CHECK(entry_idle_pages(e) == big_resident(e->pristine));
    reads = model_key_reads; hashed = sha256_bytes_hashed;
    unsigned hits = image_cache_stats.hits;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/big.exe", &f));
    CHECK(image_cache_entry_for("/big.exe") == e && k->attached && k->active == 1 && e->refs == 1);
    CHECK(image_cache_stats.hits == hits + 1 && model_key_reads == reads + 1 && sha256_bytes_hashed == hashed);
    f.close(f.cookie);
    CHECK(!k->attached && !e->refs);
    /* Changed while idle (the reopen finds another version): the entry goes
     * stale and a new one is filled (the view read and hashed again). */
    unsigned invalidations = image_cache_stats.invalidations;
    big_reopen_changed = true;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/big.exe", &f));
    struct image_entry *fresh = ((struct cached_file *)f.cookie)->entry;
    CHECK(fresh->paged && fresh->refs == 1 && image_cache_stats.invalidations > invalidations);
    CHECK(sha256_bytes_hashed - hashed == bx->view && !big_reopen_changed);
    e = 0; k = 0; /* the stale entry and its backing were released */
    uint8_t first[64];
    CHECK(!w32_image_section_read(fresh->pristine, 0, first, 64) && first[0] == 'M');
    CHECK(!w32_image_section_read(fresh->pristine, 0x1000, first, 1) && first[0] == 0xc3);
    f.close(f.cookie);
    puts("PASS fx-peimage idle: detached backing (file not in use), resident pages retained, hit reattaches without "
         "read or hash, a changed file makes a new entry");
    /* Retention unchanged: an idle paged entry costs its resident pages in
     * the same min(32 MiB, usable/8) budget and is evicted by it; idle
     * entries go first under pressure. */
    CHECK(entry_idle(fresh) && entry_idle_pages(fresh) == 2 && !fresh->backing->attached);
    uint32_t evictions = image_cache_stats.evictions;
    image_cache_budget_override = 1;
    cache_fit();
    image_cache_budget_override = 0;
    CHECK(!image_cache_entry_for("/big.exe") && image_cache_stats.evictions > evictions);
    model_pressure = true; w32_image_cache_trim(); model_pressure = false;
    model_keys = false;
    w32_image_cache_flush();
    CHECK(!big_backings_live && !image_cache_valid());
    for (unsigned i = 0; i < W32_PAGED_SECTIONS; i++) CHECK(!paged_sections[i]);
    CHECK(promises[MM_USER_SHARED][1] == promised);
    puts("PASS fx-peimage retention: idle paged entries trimmed under pressure, every backing released, commitment "
         "back to its baseline");
    memset(big_images, 0, sizeof(big_images));
}
