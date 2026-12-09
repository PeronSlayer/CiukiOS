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
    uint8_t head[4096]; /* file bytes below head_bytes: headers, code, relocations, resources */
    uint32_t head_bytes, view, file_bytes, payload_rva, payload_off, payload, version_bytes;
};
/* fx-peimage round 2: VS_VERSIONINFO as the resource compiler writes it
 * (Microsoft VS_VERSIONINFO, StringFileInfo, StringTable, String,
 * VarFileInfo, Var): blocks of wLength, wValueLength, wType, a UTF-16 key
 * and DWORD-aligned value and children. A German table precedes the
 * English (US) one the Translation names. */
static uint8_t *vs_out;
static unsigned vs_at;
static void vs_align(void) { while (vs_at & 3) vs_out[vs_at++] = 0; }
static unsigned vs_begin(const char *key, unsigned value, unsigned type)
{
    vs_align();
    unsigned start = vs_at;
    put16(vs_out + vs_at + 2, (uint16_t)value); put16(vs_out + vs_at + 4, (uint16_t)type); vs_at += 6;
    for (const char *k = key;; k++) { put16(vs_out + vs_at, (uint8_t)*k); vs_at += 2; if (!*k) break; }
    vs_align();
    return start;
}
static void vs_end(unsigned start) { put16(vs_out + start, (uint16_t)(vs_at - start)); }
static void vs_string(const char *key, const char *value)
{
    unsigned n = (unsigned)strlen(value) + 1, start = vs_begin(key, n, 1);
    for (unsigned i = 0; i < n; i++) { put16(vs_out + vs_at, (uint8_t)value[i]); vs_at += 2; }
    vs_end(start);
}
static const uint8_t *big_version(const struct big_image *b) { return b->head + 1024 + 0x60; }
/* The .rsrc section (1024 bytes at RVA rva): RT_VERSION / 1 / 0x409 and its
 * data at +0x60; returns the VS_VERSIONINFO's length. */
static uint32_t big_resource(uint8_t *r, uint32_t rva)
{
    put16(r + 14, 1); put32(r + 16, 16); put32(r + 20, 0x80000018u);
    put16(r + 0x18 + 14, 1); put32(r + 0x18 + 16, 1); put32(r + 0x18 + 20, 0x80000030u);
    put16(r + 0x30 + 14, 1); put32(r + 0x30 + 16, 0x409); put32(r + 0x30 + 20, 0x48);
    vs_out = r + 0x60; vs_at = 0;
    unsigned root = vs_begin("VS_VERSION_INFO", 52, 0);
    const uint32_t fixed[13] = { 0xfeef04bdu, 0x10000u, 0x00020002u, 0x0bf70000u, 0x00020002u, 0x0bf70001u, 0x3f, 0,
                                 0x4, 0x1, 0, 0, 0 };
    for (unsigned i = 0; i < 13; i++) { put32(vs_out + vs_at, fixed[i]); vs_at += 4; }
    unsigned sfi = vs_begin("StringFileInfo", 0, 1), de = vs_begin("040704b0", 0, 1);
    vs_string("CompanyName", "Falsche Firma");
    vs_end(de);
    unsigned us = vs_begin("040904b0", 0, 1);
    vs_string("CompanyName", "Nico Mak Computing, Inc.");
    vs_string("FileDescription", "WinZip Self-Extractor");
    vs_string("FileVersion", "2.2.3063");
    vs_string("OriginalFilename", "SETUP.EXE");
    vs_string("ProductName", "WinZip Self-Extractor  ");
    vs_end(us); vs_end(sfi);
    unsigned vfi = vs_begin("VarFileInfo", 0, 1), var = vs_begin("Translation", 4, 0);
    put16(vs_out + vs_at, 0x409); put16(vs_out + vs_at + 2, 0x4b0); vs_at += 4;
    vs_end(var); vs_end(vfi); vs_end(root);
    put32(r + 0x48, rva + 0x60); put32(r + 0x4c, vs_at);
    return vs_at;
}
struct file_image_backing {
    struct big_image *image;
    uint32_t refs, active;
    bool attached;
    int fail;
    unsigned reads;
    /* fx-peimage round 2: bytes read, the first reads' ranges, and the disk
     * the "insert the disk" prompt finds (0: the same disk; -ENXIO: none;
     * -EXDEV: another one; 0 with fail == -ENXIO: still gone). */
    uint64_t bytes_read;
    struct { uint32_t off, n; } log[64];
    unsigned logged, medium_calls;
    int medium;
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
    k->bytes_read += n;
    if (k->logged < ARRAY_SIZE(k->log)) { k->log[k->logged].off = off; k->log[k->logged].n = n; k->logged++; }
    return 0;
}
/* fx-peimage round 2: fdtable.c's Retry check, modelled: drive D:, the
 * disk's serial and label as recorded at the open. */
int file_image_backing_medium(struct file_image_backing *k, struct px_node *cwd, const struct security_subject *subject,
                              struct file_image_medium *out)
{
    (void)cwd; (void)subject;
    *out = (struct file_image_medium){ .drive = 3, .serial = 0x1a2b3c4du, .serial_valid = true };
    snprintf(out->label, sizeof(out->label), "%s", "WINZIPSE");
    k->medium_calls++;
    if (k->medium) return k->medium;
    if (k->fail == -ENXIO) return -ENXIO;
    k->attached = true;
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
    put16(h + 0x86, 3); put16(h + 0x94, 224); put16(h + 0x96, dll ? 0x2102 : 0x102);
    uint8_t *o = h + 0x98, *s = o + 224;
    b->payload = 64u * 1024 * 1024 + 0x2000;
    b->payload_rva = 0x3000; /* fx-peimage round 2: the EXE's .rsrc at 0x2000 */
    b->payload_off = dll ? 1536 : 2048;
    put16(o, 0x10b); put32(o + 16, 0x1000); put32(o + 28, dll ? 0x10000000 : 0x400000);
    put32(o + 32, 4096); put32(o + 36, 512); put32(o + 56, b->payload_rva + b->payload); put32(o + 60, 512);
    put16(o + 68, 3); put32(o + 72, 0x100000); put32(o + 76, 4096); put32(o + 92, 16);
    memcpy(s, ".text", 5); put32(s + 8, 0x1000); put32(s + 12, 0x1000); put32(s + 16, 512); put32(s + 20, 512);
    put32(s + 36, 0x60000020); s += 40;
    h[512] = 0xc3;
    if (!dll) { /* fx-peimage round 2: link date, CheckSum and a version resource */
        put32(h + 0x88, 0x3a1b2c3du); put32(o + 64, 0x0012abcdu);
        memcpy(s, ".rsrc", 5); put32(s + 8, 0x400); put32(s + 12, 0x2000); put32(s + 16, 1024); put32(s + 20, 1024);
        put32(s + 36, 0x40000040); s += 40;
        put32(o + 96 + 2 * 8, 0x2000); put32(o + 100 + 2 * 8, 0x400);
        b->version_bytes = big_resource(h + 1024, 0x2000);
    }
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
static int big_file_read(void *cookie, uint32_t off, void *dst, uint32_t n)
{
    const struct big_image *b = cookie;
    for (uint32_t i = 0; i < n; i++) ((uint8_t *)dst)[i] = big_byte(b, off + i);
    return 0;
}
static int big_file_failing(void *cookie, uint32_t off, void *dst, uint32_t n)
{ return off >= 1024 ? -EIO : big_file_read(cookie, off, dst, n); }
/* fx-peimage round 2: the desktop's side of the "insert the disk" prompt,
 * run from the faulting thread's wait (on_kwait_block): it takes the
 * W32_REPORT_HARD_ERROR record as its W32_REPORT_NEXT would, puts in the
 * disk the script names (0: the same disk, -EXDEV: another one, -ENXIO:
 * none) and answers with W32_REPORT_ANSWER. */
static struct proc_thread *prompt_desktop;
static struct file_image_backing *prompt_backing;
static struct ciuki_w32_fault prompt_seen[4];
static unsigned prompt_count;
static const int *prompt_media;
static const uint32_t *prompt_answers;
static void prompt_answer(struct kwait *q, bool (*p)(void *), void *arg, uint64_t deadline)
{
    (void)q; (void)deadline; (void)arg;
    if (p != hard_error_done) return;
    struct ciuki_w32_fault f = {0};
    for (unsigned i = 0; i < w32_fault_count && !f.kind; i++) /* earlier tests' records stay queued */
        if (w32_fault_queue[(w32_fault_head + i) % 16].kind == W32_REPORT_HARD_ERROR) f = w32_fault_queue[(w32_fault_head + i) % 16];
    CHECK(f.kind == W32_REPORT_HARD_ERROR && prompt_count < ARRAY_SIZE(prompt_seen));
    hard_error_unqueue(f.eip); /* read by the desktop */
    unsigned i = prompt_count++;
    prompt_seen[i] = f;
    prompt_backing->medium = prompt_media[i] == -EXDEV ? -EXDEV : 0;
    if (!prompt_media[i]) prompt_backing->fail = 0;
    struct ciuki_w32_report_args a = { .action = W32_REPORT_ANSWER, .code = f.eip, .base = prompt_answers[i] };
    CHECK(!w32_report_call(prompt_desktop, &a) && a.result == 1);
    a.result = 0; /* a second answer finds nothing waiting */
    CHECK(!w32_report_call(prompt_desktop, &a) && !a.result);
}
/* A read fault at va: the exception code delivered (status = its
 * information[2]), or 0 when the access was retried and succeeded. */
static uint32_t paged_touch(struct proc_thread *t, uint32_t va, uint32_t *status)
{
    struct process *p = t->process;
    struct trap_frame tf = { .vector = 14, .err = 4, .gs = 0x23, .fs = 0x4b, .es = 0x23, .ds = 0x23, .cs = 0x1b,
        .user_ss = 0x23, .eip = 0x401000, .user_esp = t->stack_base + t->stack_bytes - 32, .eflags = 0x202 };
    CHECK(w32_fault(&tf, va));
    if (tf.eip == 0x401000) return 0;
    CHECK(tf.eip == p->w32_dispatcher);
    struct w32_frame frame;
    CHECK(!ua_read(p->memory, &frame, tf.user_esp, sizeof(frame)));
    *status = frame.exception.information[2];
    uint32_t code = frame.exception.code;
    struct ciuki_w32_context context = frame.context;
    CHECK(w32_continue(t, &tf, &context) && !t->w32_delivery);
    return code;
}
static uint32_t paged_absent(const struct section_data *sd, uint32_t base)
{
    for (uint32_t i = sd->count; i-- > 3;)
        if (!sd->pages[i]) return base + i * PAGE_SIZE;
    CHECK(!"absent page");
    return 0;
}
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
    CHECK(bx->version_bytes > 200 && bx->version_bytes <= 0x400 - 0x60);
    char hex[65];
    model_keys = true;
    make_pe(loader_data, true);
    loader_missing = false;
    static const struct ciuki_file_ops ops = { .open = loader_open };
    proc_set_file_ops(&ops);
    struct process *parent = proc_supervisor(), *b, *c;
    int32_t promised = promises[MM_USER_SHARED][1];
    unsigned base_pages = pages_used;
    /* Miss: round 2, the view is neither copied nor read whole nor hashed
     * (the section's identity hashes the key and a serial: a few bytes). */
    unsigned reads = model_key_reads;
    uint64_t hashed = sha256_bytes_hashed;
    struct ciuki_file f;
    CHECK(!w32_image_cache_exec_open(parent->cwd, parent->subject, "/big.exe", &f));
    struct image_entry *e = image_cache_entry_for("/big.exe");
    CHECK(w32_image_cache_file(&f) && f.bytes == bx->view && e && e->paged && e->refs == 1 && e->file_bytes == bx->view);
    CHECK(model_key_reads == reads + 1 && sha256_bytes_hashed - hashed < 256);
    /* Only metadata: two 4-byte arrays and a flag byte per page (16 388 pages). */
    CHECK(w32_image_section_paged(e->pristine) && big_resident(e->pristine) <= 1 && pages_used - base_pages < 64);
    CHECK(!w32_image_section_find(&(struct w32_image){ .base = 0x400000, .bytes = bx->payload_rva + bx->payload },
                                  e->digest)); /* never shared by digest: it holds its file */
    struct file_image_backing *k = e->backing;
    CHECK(k->attached && k->active == 1); /* the reference (the miss's file is closed) */
    CHECK(k->bytes_read <= 2 * PAGE_SIZE); /* the validated headers only */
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
    CHECK(sha256_bytes_hashed == hashed && !hex[0] && id.file_size == bx->view && id.timestamp == 0x3a1b2c3du &&
          id.image_size == bx->payload_rva + bx->payload); /* no SHA-256 for a paged image */
    {   /* fx-peimage round 2: W32_COMPAT action 3, the Windows compatibility
         * attributes, from the header and resource pages only. */
        uint64_t before = k->bytes_read;
        k->logged = 0;
        struct ciuki_w32_vm buffer = request(0, PAGE_SIZE, W32_MEM_RESERVE | W32_MEM_COMMIT, W32_PAGE_READWRITE);
        CHECK(!w32_vm_alloc(b->memory, &buffer));
        struct ciuki_w32_compat_args a = { .action = W32_COMPAT_ATTRIBUTES, .settings = buffer.address,
                                           .bytes = sizeof(struct ciuki_w32_compat_attributes) };
        CHECK(!w32_record_validate(&(struct ciuki_w32_compat_args){ .header = { 1, sizeof(a), W32_COMPAT, 0 },
              .action = W32_COMPAT_ATTRIBUTES, .settings = buffer.address, .bytes = a.bytes }, sizeof(a), true));
        CHECK(w32_record_validate(&(struct ciuki_w32_compat_args){ .header = { 1, sizeof(a), W32_COMPAT, 0 },
              .action = W32_COMPAT_ATTRIBUTES, .settings = buffer.address, .bytes = 65 }, sizeof(a), true) == -EINVAL);
        CHECK(!w32_compat_call(tb, &a));
        static struct ciuki_w32_compat_attributes got;
        CHECK(!ua_read(b->memory, &got, buffer.address, sizeof(got)));
        CHECK(got.file_size == bx->view && got.link_date == 0x3a1b2c3du && got.pe_checksum == 0x0012abcdu &&
              got.image_size == bx->payload_rva + bx->payload && got.flags == W32_COMPAT_HAS_VERSION &&
              got.version_bytes == bx->version_bytes && !memcmp(got.version, big_version(bx), bx->version_bytes));
        CHECK(a.timestamp == 0x3a1b2c3du && a.image_size == got.image_size && a.file_size == bx->view);
        for (unsigned i = 0; i < k->logged; i++) /* headers [0, 512) or .rsrc raw [1024, 2048) */
            CHECK(k->log[i].off + k->log[i].n <= 512 || (k->log[i].off >= 1024 && k->log[i].off + k->log[i].n <= 2048));
        CHECK(k->bytes_read - before <= 1024 + 512 && k->bytes_read <= 4 * PAGE_SIZE);
        /* The same attributes from the file layout (a snapshot's RVAs through
         * the section table); malformed resources leave the version out, a
         * read error fails. */
        static struct ciuki_w32_compat_attributes raw;
        CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) && !memcmp(&raw, &got, sizeof(raw)));
        put16(bx->head + 1024 + 14, 0xffff);
        CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) && !raw.flags &&
              !raw.version_bytes && raw.pe_checksum == 0x0012abcdu);
        put16(bx->head + 1024 + 14, 1);
        put32(bx->head + 1024 + 0x4c, 0x400); /* the data entry's size past the section */
        CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) && !raw.flags);
        put32(bx->head + 1024 + 0x4c, bx->version_bytes);
        CHECK(w32_compat_attributes(big_file_failing, bx, bx->view, false, bx->view, &raw) == -EIO);
        CHECK(w32_compat_attributes(big_file_read, bs, 64, false, 64, &raw) == -ENOEXEC); /* no PE header in 64 bytes */
        {   /* fx-safedisc round 4: both SafeDisc 2 wrapper section names
             * (stxt774, stxt371) set W32_COMPAT_SAFEDISC2, read from the
             * section headers; one of them, or a near name, does not. */
            uint8_t *table = bx->head + 0x98 + 224, text[8], tail[8];
            memcpy(text, table, 8); memcpy(tail, table + 80, 8);
            memcpy(table, "stxt774\0", 8);
            CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) &&
                  raw.flags == W32_COMPAT_HAS_VERSION);
            memcpy(table + 80, "stxt3710", 8);
            CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) &&
                  raw.flags == W32_COMPAT_HAS_VERSION);
            memcpy(table + 80, "stxt371\0", 8);
            CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) &&
                  raw.flags == (W32_COMPAT_HAS_VERSION | W32_COMPAT_SAFEDISC2) &&
                  raw.version_bytes == bx->version_bytes && raw.pe_checksum == 0x0012abcdu);
            memcpy(table, text, 8);
            CHECK(!w32_compat_attributes(big_file_read, bx, bx->view, false, bx->view, &raw) &&
                  raw.flags == W32_COMPAT_HAS_VERSION);
            memcpy(table + 80, tail, 8);
            puts("PASS fx-safedisc round 4 attributes: W32_COMPAT_SAFEDISC2 only with both wrapper sections");
        }
        CHECK(!w32_vm_free(b->memory, &(struct ciuki_w32_vm){ .address = buffer.address, .flags = W32_MEM_RELEASE }));
        printf("PASS fx-peimage round 2 attributes: no whole-view read or hash at the first start (%llu bytes read "
               "from the 64 MiB+ view), SHA-256 empty, CheckSum/TimeDateStamp/SizeOfImage/version resource from the "
               "header and .rsrc pages only\n", (unsigned long long)k->bytes_read);
    }
    struct ciuki_w32_loader_args h;
    CHECK(!cache_headers(tb, "/big.exe", &h) && h.bytes == 512 && h.source == bx->view && !b->w32->ldr_source);
    uint32_t base = 0;
    CHECK(!cache_image(tb, &h, 0, &base) && base == 0x400000 && !e->refs && k->active == 1); /* the view alone */
    headers_release(b, h.address);
    {   /* fx-hlacc3: the running EXE's file is in use while its view maps it. */
        struct file_image_key key; model_key_fill("/big.exe", bx->file_bytes, &key);
        CHECK(w32_image_entry_mapped(key.vfs, key.volume, key.parent, key.index, key.first));
    }
    puts("PASS fx-peimage paged EXE: 64 MiB+ view neither copied nor hashed, seed view pages in on touch, "
         "HEADERS binds the retained entry");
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
    for (uint32_t i = bx->payload_rva / PAGE_SIZE; i < sd->count && !gone; i++) /* a payload page */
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
    {   /* fx-peimage round 2: "insert the disk" (Retry/Cancel), as Windows 9x
         * volume tracking and NT's {No Disk}/{Wrong Volume} hard errors. */
        struct process *desktop;
        struct proc_thread *dt = make_process(proc_supervisor(), &desktop);
        w32_service_delegate(proc_supervisor(), desktop, "/Programs/desktop");
        CHECK(desktop->w32 && desktop->w32->service == W32_SERVICE_DESKTOP);
        uint32_t saved_desktop = fake_desktop_pid;
        fake_desktop_pid = desktop->pid;
        prompt_desktop = dt; prompt_backing = k; on_kwait_block = prompt_answer; prompt_count = 0;
        g_current = tb->task;
        uint32_t status = 0, va;
        /* Cancel: STATUS_IN_PAGE_ERROR with STATUS_NO_SUCH_DEVICE, as before. */
        static const int gone_media[] = { -ENXIO };
        static const uint32_t cancel[] = { W32_HARD_ERROR_CANCEL };
        prompt_media = gone_media; prompt_answers = cancel; k->fail = -ENXIO; k->medium = 0;
        va = paged_absent(sd, 0x400000);
        CHECK(paged_touch(tb, va, &status) == 0xC0000006u && status == 0xC000000Eu && prompt_count == 1);
        const struct ciuki_w32_fault *seen = &prompt_seen[0];
        CHECK(seen->pid == b->pid && seen->tid == tb->tid && seen->code == W32_HARD_ERROR_NO_DISK && seen->offset == 3 &&
              seen->valid == 0x1a2b3c4du && seen->registers[0] == 1 && !strcmp(seen->module, "WINZIPSE") && seen->eip);
        /* Retry with the disk back: the access is retried and reads the page. */
        static const int back[] = { 0 };
        static const uint32_t retry[] = { W32_HARD_ERROR_RETRY, W32_HARD_ERROR_RETRY };
        prompt_media = back; prompt_answers = retry; prompt_count = 0; k->fail = -ENXIO;
        va = paged_absent(sd, 0x400000);
        CHECK(paged_touch(tb, va, &status) == 0 && prompt_count == 1 && k->attached && !k->fail);
        CHECK(big_mapped(b, va + 5) == big_byte(bx, va + 5 - 0x400000 - bx->payload_rva + bx->payload_off));
        /* Another disk first ({Wrong Volume}, the prompt again), then the right one. */
        static const int wrong_then_back[] = { -EXDEV, 0 };
        prompt_media = wrong_then_back; prompt_count = 0; k->fail = -ENXIO;
        va = paged_absent(sd, 0x400000);
        CHECK(paged_touch(tb, va, &status) == 0 && prompt_count == 2);
        CHECK(prompt_seen[0].code == W32_HARD_ERROR_NO_DISK && prompt_seen[1].code == W32_HARD_ERROR_WRONG_VOLUME &&
              prompt_seen[0].eip != prompt_seen[1].eip);
        CHECK(big_mapped(b, va) == big_byte(bx, va - 0x400000 - bx->payload_rva + bx->payload_off));
        /* SEM_FAILCRITICALERRORS (SetErrorMode, kept by the kernel): no prompt. */
        struct ciuki_w32_system_args mode = { .header = { 1, sizeof(mode), W32_SYSTEM, 0 }, .action = W32_S_ERROR_MODE,
                                              .low = 1, .value = 1 };
        CHECK(!w32_record_validate(&mode, sizeof(mode), true));
        CHECK(!w32_system_call(tb, &mode) && !mode.error && mode.result == 0);
        prompt_count = 0; k->fail = -ENXIO;
        va = paged_absent(sd, 0x400000);
        CHECK(paged_touch(tb, va, &status) == 0xC0000006u && status == 0xC000000Eu && !prompt_count);
        mode = (struct ciuki_w32_system_args){ .header = { 1, sizeof(mode), W32_SYSTEM, 0 }, .action = W32_S_ERROR_MODE };
        CHECK(!w32_system_call(tb, &mode) && !mode.error && mode.result == 1);
        mode.low = 1; mode.value = 0x10; mode.result = 0;
        CHECK(!w32_system_call(tb, &mode) && mode.error == 87 && b->w32->error_mode == 1);
        mode.value = 0x8001; mode.error = 0;
        CHECK(!w32_system_call(tb, &mode) && !mode.error && b->w32->error_mode == 0x8001);
        mode.value = 0; CHECK(!w32_system_call(tb, &mode) && !b->w32->error_mode);
        mode.low = 2; CHECK(w32_record_validate(&mode, sizeof(mode), true) == -EINVAL);
        mode.low = 0; mode.value = 1; CHECK(w32_record_validate(&mode, sizeof(mode), true) == -EINVAL);
        /* No desktop: nobody can answer: Cancel. */
        fake_desktop_pid = 0;
        CHECK(paged_touch(tb, va, &status) == 0xC0000006u && status == 0xC000000Eu && !prompt_count);
        fake_desktop_pid = desktop->pid;
        /* A read error is not a medium condition: no prompt (0xC0000185). */
        k->fail = -EIO;
        CHECK(paged_touch(tb, va, &status) == 0xC0000006u && status == 0xC0000185u && !prompt_count);
        /* The answer's record: desktop only, Retry or Cancel, never a HARD_ERROR action. */
        struct ciuki_w32_report_args r = { .header = { 1, sizeof(r), W32_REPORT, 0 }, .action = W32_REPORT_ANSWER,
                                           .code = 7, .base = W32_HARD_ERROR_RETRY };
        CHECK(!w32_record_validate(&r, sizeof(r), false));
        r.base = 3; CHECK(w32_record_validate(&r, sizeof(r), false) == -EINVAL);
        r.base = W32_HARD_ERROR_CANCEL; r.code = 0; CHECK(w32_record_validate(&r, sizeof(r), false) == -EINVAL);
        r.code = 7; r.action = W32_REPORT_HARD_ERROR; CHECK(w32_record_validate(&r, sizeof(r), false) == -EINVAL);
        r.action = W32_REPORT_ANSWER;
        CHECK(w32_report_call(tb, &r) == W32_STATUS_ACCESS_DENIED);
        on_kwait_block = 0; fake_desktop_pid = saved_desktop; prompt_backing = 0;
        stop_collect(desktop);
        g_current = tb->task;
        puts("PASS fx-peimage round 2 insert the disk: {No Disk} prompt to the desktop (drive, serial, label), Cancel = "
             "STATUS_IN_PAGE_ERROR, Retry with the disk back reads the page, another disk = {Wrong Volume} and the "
             "prompt again, no prompt under SEM_FAILCRITICALERRORS (kernel error mode), without a desktop or on a "
             "read error");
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
    /* fx-vcachefix: its waiter finds the paged EXE's file released (the
     * view's hold dropped) when the process object is signalled. */
    model_key_fill("/big.exe", bx->file_bytes, &exit_watch.files[0]);
    exit_watch.file_count = 1; exit_watch.backing_active = &k->active;
    CHECK(k->active == 1);
    exit_watch_collect(b, 0);
    exit_watch.file_count = 0; exit_watch.backing_active = 0;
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
    CHECK(sha256_bytes_hashed - hashed < 256 && !big_reopen_changed); /* round 2: not hashed */
    e = 0; k = 0; /* the stale entry and its backing were released */
    uint8_t first[64];
    CHECK(!w32_image_section_read(fresh->pristine, 0, first, 64) && first[0] == 'M');
    CHECK(!w32_image_section_read(fresh->pristine, 0x1000, first, 1) && first[0] == 0xc3);
    f.close(f.cookie);
    puts("PASS fx-peimage idle: detached backing (file not in use), resident pages retained, hit reattaches without "
         "read or hash, a changed file makes a new entry (not hashed either)");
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
