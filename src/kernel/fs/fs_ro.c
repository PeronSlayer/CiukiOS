/* Host VFS read-only name views; no filesystem-private cache.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-usbstick round 2: directories of any size. A view is the complete
 * name/alias map of one directory, built once per directory generation from
 * the driver's readdir in on-media order (the provider reads entries from an
 * offset, as Linux iterate_shared with f_pos and FastFAT's FatQueryDirectory
 * do), then sorted by UTF-8 byte order and given its 8.3 aliases. A NAME~n
 * tail reserves every other name of the directory, so a view stays complete;
 * what changed is its storage and its algorithms:
 * - no entry table: records (fields, alias, name; 8-byte aligned, never
 *   straddling a page) are packed in 4 KiB pages taken as the directory is
 *   read, up to the view's page budget (fs_ro.h); the sorted order and the
 *   hash tables (folded name, folded alias, id) are uint32 arrays, on the
 *   small heap while they fit, otherwise in pages;
 * - O(n log n) instead of O(n^2)/O(n^3): heap sort, hash lookups for
 *   duplicates, alias collisions, lookups and change patches, and the last
 *   tail given to each NAME~n stem (the next tail of a stem never starts
 *   below it: aliases are only added while a view is built, so every lower
 *   tail is still taken). Results are the ones of the scans they replace;
 * - no view-count limit: the least recently used views are released.
 * Sources: Microsoft Windows-driver-samples filesys/fastfat/dirctrl.c
 * FatQueryDirectory (CurrentVbo, Ccb->OffsetToStartSearchFrom,
 * FatLocateDirent from an offset; no entry limit); Linux v6.12
 * fs/exfat/dir.c exfat_iterate (ctx->pos: byte offset of the next dentry),
 * fs/ntfs3/dir.c ntfs_readdir (ctx->pos inside $INDEX_ROOT, then the index
 * blocks), fs/readdir.c iterate_dir; exFAT specification section 9.5 (a
 * directory holds at most 256 MB, 2,796,202 files). */
#include <ciuki/fs_ro.h>

/* ---- page tables (fs_ro.h) -------------------------------------------- */
static void *spine_alloc(size_t bytes)
{
    void *p = bytes <= KHEAP_MAX_REQUEST ? fs_alloc(bytes) : fs_contig_alloc(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}
static void spine_free(void *p, size_t bytes)
{
    if (!p) return;
    if (bytes <= KHEAP_MAX_REQUEST) fs_free(p); else fs_contig_free(p, bytes);
}
int fs_ro_pages_add(struct fs_ro_pages *t, uint32_t limit)
{
    if (t->count >= limit) return -FS_ENOMEM;
    if (t->count == t->capacity) {
        uint32_t capacity = t->capacity ? t->capacity * 2u : 8u;
        if (capacity > limit) capacity = limit;
        void **page = spine_alloc((size_t)capacity * sizeof(void *));
        if (!page) return -FS_ENOMEM;
        if (t->count) memcpy(page, t->page, (size_t)t->count * sizeof(void *));
        spine_free(t->page, (size_t)t->capacity * sizeof(void *));
        t->page = page; t->capacity = capacity;
    }
    void *p = fs_normal_page_alloc();
    if (!p) return -FS_ENOMEM;
    t->page[t->count++] = p;
    return 0;
}
void fs_ro_pages_free(struct fs_ro_pages *t)
{
    for (uint32_t i = 0; i < t->count; i++) { if (!(i & 63u)) fs_service(); fs_page_free(t->page[i]); }
    spine_free(t->page, (size_t)t->capacity * sizeof(void *));
    t->page = 0; t->count = t->capacity = 0;
}

/* ---- views -------------------------------------------------------------- */
/* One entry: the provider's fields, its canonical 8.3 alias and its name. */
struct ro_rec {
    uint64_t id, parent, size, create_time, access_time, write_time;
    int32_t status;
    uint32_t name_hash, alias_hash;  /* folded as path_equal compares */
    uint32_t next[3];                /* chains by name, alias, id: record reference + 1, 0 ends */
    uint16_t length;                 /* name bytes without the NUL */
    uint8_t attr, bad_alias;         /* bad_alias: the provider's alias is not valid 8.3 */
    uint8_t ext;                     /* fx-ntfswrite round 4: FS_RO_EXT_FILE_ATTRIBUTES bits */
    char alias[35];                  /* 11 three-byte characters, a dot and the NUL */
    char name[];
};
#define REC_NAME ((uint32_t)__builtin_offsetof(struct ro_rec, name))
_Static_assert(REC_NAME % 8u == 0 && REC_NAME + FS_NAME_BYTES + 7u <= 4096u, "view record page");
enum { BY_NAME, BY_ALIAS, BY_ID };
/* A uint32 array: on the small heap while it fits, otherwise in pages. */
struct ro_table { uint32_t *small, capacity, mask; struct fs_ro_pages pages; };
/* While aliases are generated: the last tail given to a NAME~n stem. */
struct ro_stem { uint16_t unit[11]; uint8_t base, ext; uint32_t serial, next; };
_Static_assert(sizeof(struct ro_stem) == 32, "stem record");
struct fs_ro_view {
    struct fs_ro_view *next;          /* most recently used first */
    uint64_t directory;
    unsigned count;
    uint32_t pages, limit;            /* pages held and the budget (fs_ro_page_budget at build) */
    uint32_t used;                    /* bytes used in the last record page */
    struct fs_ro_pages records;
    struct ro_table order, hash[3];   /* sorted record references; chain heads */
    struct fs_ro_pages stems; uint32_t stem_count; struct ro_table stem_hash;
};
static int view_page(struct fs_ro_view *v, struct fs_ro_pages *t)
{
    if (v->pages >= v->limit) return -FS_ENOMEM;
    int e = fs_ro_pages_add(t, UINT32_MAX);
    if (!e) v->pages++;
    return e;
}
static void view_pages_free(struct fs_ro_view *v, struct fs_ro_pages *t)
{
    v->pages -= t->count; fs_ro_pages_free(t);
}
static uint32_t *slot(struct ro_table *t, uint32_t i)
{
    return t->small ? &t->small[i] : &((uint32_t *)t->pages.page[i >> 10])[i & 1023u];
}
static void table_free(struct fs_ro_view *v, struct ro_table *t)
{
    if (t->small) fs_free(t->small);
    view_pages_free(v, &t->pages);
    t->small = 0; t->capacity = t->mask = 0;
}
/* At least n elements; existing ones are kept, new ones are zero. */
static int table_reserve(struct fs_ro_view *v, struct ro_table *t, uint32_t n)
{
    if (n <= t->capacity) return 0;
    if (!t->pages.count) {
        uint32_t want = t->capacity ? t->capacity : 16u;
        while (want < n && want < 0x40000000u) want *= 2u;
        if ((size_t)want * 4u <= KHEAP_MAX_REQUEST) {
            uint32_t *p = fs_alloc((size_t)want * 4u);
            if (!p) return -FS_ENOMEM;
            memset(p, 0, (size_t)want * 4u);
            if (t->capacity) memcpy(p, t->small, (size_t)t->capacity * 4u);
            if (t->small) fs_free(t->small);
            t->small = p; t->capacity = want;
            return 0;
        }
    }
    while ((uint64_t)t->pages.count * 1024u < n) { int e = view_page(v, &t->pages); if (e) return e; }
    if (t->small) { memcpy(t->pages.page[0], t->small, (size_t)t->capacity * 4u); fs_free(t->small); t->small = 0; }
    t->capacity = t->pages.count * 1024u;
    return 0;
}
static uint32_t mix(uint32_t h)
{
    h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; h ^= h >> 16;
    return h;
}
/* FNV-1a over the UTF-16 units path_equal compares (path_upper folded):
 * names path_equal calls equal have equal hashes. */
static uint32_t fold_hash(const char *s)
{
    uint32_t h = 2166136261u; uint16_t ch;
    while (*s && !path_decode(&s, &ch)) {
        ch = path_upper(ch);
        h = (h ^ (ch & 255u)) * 16777619u; h = (h ^ (uint32_t)(ch >> 8)) * 16777619u;
    }
    return mix(h);
}
static uint32_t id_hash(uint64_t id) { return mix((uint32_t)id ^ (uint32_t)(id >> 32) * 0x9e3779b1u); }
static struct ro_rec *rec_at(struct fs_ro_view *v, uint32_t ref)
{
    return (struct ro_rec *)((uint8_t *)v->records.page[ref >> 12] + (ref & 4095u));
}
static struct ro_rec *at(struct fs_ro_view *v, unsigned i) { return rec_at(v, *slot(&v->order, i)); }
static void rec_node(const struct ro_rec *r, struct fs_ro_node *out)
{
    memset(out, 0, sizeof(*out));
    out->id = r->id; out->parent = r->parent; out->size = r->size;
    out->create_time = r->create_time; out->access_time = r->access_time; out->write_time = r->write_time;
    out->attr = r->attr; out->ext = r->ext; out->status = r->status;
    memcpy(out->name, r->name, (size_t)r->length + 1u);
    memcpy(out->alias, r->alias, strlen(r->alias) + 1u);
}
static uint32_t chain_first(struct fs_ro_view *v, unsigned kind, uint32_t h)
{
    struct ro_table *t = &v->hash[kind];
    return t->capacity ? *slot(t, h & t->mask) : 0;
}
static void chain_push(struct fs_ro_view *v, unsigned kind, uint32_t ref, uint32_t h)
{
    uint32_t *head = slot(&v->hash[kind], h & v->hash[kind].mask);
    rec_at(v, ref)->next[kind] = *head; *head = ref + 1u;
}
static void chain_drop(struct fs_ro_view *v, unsigned kind, uint32_t ref, uint32_t h)
{
    for (uint32_t *link = slot(&v->hash[kind], h & v->hash[kind].mask); *link; link = &rec_at(v, *link - 1u)->next[kind])
        if (*link - 1u == ref) { *link = rec_at(v, ref)->next[kind]; return; }
}
static bool rec_named(const struct ro_rec *r, unsigned kind, const char *text, uint32_t h)
{
    if (kind == BY_NAME) return r->name_hash == h && path_equal(text, r->name);
    return r->alias[0] && r->alias_hash == h && path_equal(text, r->alias);
}
/* The record whose long name or alias is name, or 0 (names and aliases of a
 * view are unique, so at most one matches). */
static struct ro_rec *view_name(struct fs_ro_view *v, const char *name)
{
    uint32_t h = fold_hash(name); unsigned steps = 0;
    for (unsigned kind = BY_NAME; kind <= BY_ALIAS; kind++)
        for (uint32_t link = chain_first(v, kind, h); link; link = rec_at(v, link - 1u)->next[kind]) {
            if (!(++steps & 3u)) fs_service();
            struct ro_rec *r = rec_at(v, link - 1u);
            if (rec_named(r, kind, name, h)) return r;
        }
    return 0;
}
/* The records listing id, in sorted order (after: 0 starts). */
static struct ro_rec *view_id(struct fs_ro_view *v, uint64_t id, struct ro_rec *after)
{
    uint32_t link = after ? after->next[BY_ID] : chain_first(v, BY_ID, id_hash(id));
    for (; link; link = rec_at(v, link - 1u)->next[BY_ID]) {
        struct ro_rec *r = rec_at(v, link - 1u);
        if (r->id == id) return r;
    }
    return 0;
}
static void view_free(struct fs_ro_view *v)
{
    for (unsigned k = 0; k < 3; k++) table_free(v, &v->hash[k]);
    table_free(v, &v->order); table_free(v, &v->stem_hash);
    view_pages_free(v, &v->stems); view_pages_free(v, &v->records);
    fs_free(v);
}
int fs_ro_mount(struct fs_ro_volume *v, const struct fs_ro_ops *ops, struct block_cache *c,
                struct blkdev *d, uint64_t start, uint64_t sectors)
{
    if (!v || !ops || !ops->probe || !ops->mount || !ops->unmount || !ops->root || !ops->lookup ||
        !ops->readdir || !ops->read || !ops->metadata || !ops->generation || !c || !d || !sectors || start >= d->capacity || sectors > d->capacity - start) return -FS_EINVAL;
    memset(v, 0, sizeof(*v)); v->ops = ops; v->cache = c; v->dev = d; v->start = start; v->sectors = sectors;
    uint32_t gen = ops->generation(v);
    int e = gen==UINT32_MAX ? -FS_EIO : ops->probe(c, d, start);
    if (!e) e = ops->mount(v);
    if (!e && gen != ops->generation(v)) e = -FS_EIO;
    if (e) { ops->unmount(v); return e; }
    v->mount_generation = gen; v->mounted = true; return 0;
}
void fs_ro_unmount(struct fs_ro_volume *v)
{
    while (v->views) { struct fs_ro_view *p = v->views; v->views = p->next; view_free(p); }
    v->view_count = 0;
    if (v->ops) v->ops->unmount(v);
    cache_invalidate(v->cache, v->dev, true); v->mounted = false;
}
int fs_ro_check(struct fs_ro_volume *v)
{
    return v && v->mounted && !v->dev->quarantined &&
        v->ops->generation(v) == v->mount_generation ? 0 : -FS_EIO;
}
/* Build a collision-checked complete directory before publishing any alias.
 * Names accepted by path_validate_name are UCS-2/UTF-8, case preserving.
 * Valid supplied DOS aliases are preserved. Generated tails reserve every
 * long name and supplied alias, including entries enumerated later.
 * conflict: another entry's name or alias equals text; true on a cancelled
 * request too (the caller then reads fs_request_check). */
static bool conflict(struct fs_ro_view *v, const char *text, uint32_t h, uint32_t self)
{
    unsigned steps = 0;
    for (unsigned kind = BY_NAME; kind <= BY_ALIAS; kind++)
        for (uint32_t link = chain_first(v, kind, h); link; link = rec_at(v, link - 1u)->next[kind]) {
            /* Four UTF-8 comparisons/page walks: <= 1 ms at 250 us each. */
            if (!(++steps & 3u)) { fs_service(); if (fs_request_check()) return true; }
            if (link - 1u != self && rec_named(rec_at(v, link - 1u), kind, text, h)) return true;
        }
    return false;
}
static uint16_t upper437(uint16_t ch) {
    uint16_t upper=path_upper(ch);
    return path_cp437(upper)>=0 ? upper : path_cp437(ch)>=0 ? ch : '_';
}
static bool short_character(uint16_t ch) {
    if (ch<33 || ch==127 || path_cp437(ch)<0) return false;
    const char *bad="\"*+,/:;<=>?[\\]|";
    for (;*bad;bad++) if (ch==(uint8_t)*bad) return false;
    return true;
}
bool fs_ro_short_name(const char *s,char out[40]) {
    uint16_t units[12]; unsigned a=0,b=0,n=0; bool dot=false;
    while (*s) {
        uint16_t ch; if (path_decode(&s,&ch) || path_cp437(ch)<0) return false;
        ch=upper437(ch);
        if (ch=='.') { if (dot || !a) return false; dot=true; }
        else {
            if (!short_character(ch)) return false;
            if (dot) { if (++b>3) return false; } else if (++a>8) return false;
        }
        if (n==12) return false; units[n++]=ch;
    }
    return a && (!dot || b) && !path_from_ucs2(units,n,out,40);
}
static int byte_order(const struct ro_rec *a,const struct ro_rec *b) {
    const uint8_t *x=(const uint8_t *)a->name,*y=(const uint8_t *)b->name;
    while (*x && *x==*y) { x++; y++; }
    if (*x!=*y) return *x<*y ? -1 : 1;
    return a->id<b->id ? -1 : a->id>b->id;
}
static bool sorts_before(struct fs_ro_view *v, uint32_t i, uint32_t j) { return byte_order(at(v, i), at(v, j)) < 0; }
static void exchange(struct fs_ro_view *v, uint32_t i, uint32_t j)
{
    uint32_t *a = slot(&v->order, i), *b = slot(&v->order, j), t = *a; *a = *b; *b = t;
}
static int sift(struct fs_ro_view *v, uint32_t root, uint32_t end)
{
    for (;;) {
        fs_service(); int e = fs_request_check(); if (e) return e;
        uint32_t child = 2u * root + 1u;
        if (child >= end) return 0;
        if (child + 1u < end && sorts_before(v, child, child + 1u)) child++;
        if (!sorts_before(v, root, child)) return 0;
        exchange(v, root, child); root = child;
    }
}
static int sort_view(struct fs_ro_view *v) {
    /* Once per directory generation, before aliases are assigned: a heap
     * sort of the record references (names are unique, so the order is
     * total and the same as the insertion sort it replaces). */
    int e = 0;
    for (uint32_t i = v->count / 2u; !e && i-- > 0;) e = sift(v, i, v->count);
    for (uint32_t end = v->count; !e && end > 1u; end--) { exchange(v, 0, end - 1u); e = sift(v, 0, end - 1u); }
    return e;
}
/* The folded-name table grows with the directory (load factor <= 1). */
static int names_grow(struct fs_ro_view *v)
{
    struct ro_table *t = &v->hash[BY_NAME];
    uint32_t buckets = t->capacity ? (t->mask + 1u) * 2u : 16u;
    table_free(v, t);
    int e = table_reserve(v, t, buckets); if (e) return e;
    t->mask = buckets - 1u;
    for (uint32_t i = 0; i < v->count; i++) {
        if (!(i & 255u)) fs_service();
        uint32_t ref = *slot(&v->order, i);
        chain_push(v, BY_NAME, ref, rec_at(v, ref)->name_hash);
    }
    return 0;
}
static int add_record(struct fs_ro_view *v, const struct fs_ro_node *n, uint32_t h)
{
    size_t length = strlen(n->name);
    uint32_t bytes = (uint32_t)((REC_NAME + length + 8u) & ~(size_t)7u);
    int e;
    if (!v->hash[BY_NAME].capacity || v->count + 1u > v->hash[BY_NAME].mask + 1u) { if ((e = names_grow(v))) return e; }
    if ((e = table_reserve(v, &v->order, v->count + 1u))) return e;
    if (!v->records.count || v->used + bytes > 4096u) {
        if ((e = view_page(v, &v->records))) return e;
        v->used = 0;
    }
    uint32_t ref = (v->records.count - 1u) << 12 | v->used;
    struct ro_rec *r = rec_at(v, ref);
    r->id = n->id; r->parent = n->parent; r->size = n->size;
    r->create_time = n->create_time; r->access_time = n->access_time; r->write_time = n->write_time;
    r->status = n->status; r->attr = n->attr; r->name_hash = h; r->length = (uint16_t)length;
    r->ext = (uint8_t)(n->ext & FS_RO_EXT_FILE_ATTRIBUTES);
    memcpy(r->name, n->name, length + 1u);
    if (n->alias[0]) {
        char alias[40];
        if (fs_ro_short_name(n->alias, alias) && strlen(alias) < sizeof(r->alias)) {
            memcpy(r->alias, alias, strlen(alias) + 1u); r->alias_hash = fold_hash(r->alias);
        } else r->bad_alias = 1;
    }
    v->used += bytes;
    *slot(&v->order, v->count) = ref; v->count++;
    chain_push(v, BY_NAME, ref, h);
    return 0;
}
/* The provider's entries in its order: no entry limit, the page budget. */
static int view_read(struct fs_ro_volume *vol, struct fs_ro_view *v)
{
    struct fs_ro_cursor cursor = { {0} };
    for (;;) {
        fs_service(); int e = fs_request_check(); if (e) return e;
        struct fs_ro_node n;
        struct fs_ro_cursor before = cursor;
        e = vol->ops->readdir(vol, v->directory, &cursor, &n);
        if (e == -FS_ENOENT) return 0;
        if (e) return e;
        if (!memcmp(&cursor, &before, sizeof(cursor))) return -FS_EIO;
        uint16_t units[256]; unsigned length;
        if ((e = path_validate_name(n.name, units, &length))) return e;
        uint32_t h = fold_hash(n.name); unsigned steps = 0;
        for (uint32_t link = chain_first(v, BY_NAME, h); link; link = rec_at(v, link - 1u)->next[BY_NAME]) {
            if (!(++steps & 3u)) fs_service();
            if (rec_named(rec_at(v, link - 1u), BY_NAME, n.name, h)) return -FS_EIO;
        }
        if ((e = add_record(v, &n, h))) return e;
    }
}
/* Alias and id tables, chained in sorted order. */
static int view_index(struct fs_ro_view *v)
{
    uint32_t buckets = 16u;
    while (buckets < v->count && buckets < 0x40000000u) buckets *= 2u;
    for (unsigned kind = BY_ALIAS; kind <= BY_ID; kind++) {
        int e = table_reserve(v, &v->hash[kind], buckets); if (e) return e;
        v->hash[kind].mask = buckets - 1u;
    }
    for (uint32_t i = v->count; i-- > 0;) {
        if (!(i & 63u)) { fs_service(); int e = fs_request_check(); if (e) return e; }
        uint32_t ref = *slot(&v->order, i); struct ro_rec *r = rec_at(v, ref);
        chain_push(v, BY_ID, ref, id_hash(r->id));
        if (r->alias[0]) chain_push(v, BY_ALIAS, ref, r->alias_hash);
    }
    return 0;
}
static bool v_ops_advisory(const struct fs_ro_volume *vol) { return vol->ops->flags & FS_RO_ALIAS_ADVISORY; }
/* Supplied aliases in sorted order: one the view refuses (not 8.3, or
 * equal to another entry's name or alias) fails the directory with EIO, or
 * is dropped when the driver's aliases are advisory. */
static int supplied_aliases(struct fs_ro_volume *vol, struct fs_ro_view *v)
{
    for (uint32_t i = 0; i < v->count; i++) {
        fs_service(); int e = fs_request_check(); if (e) return e;
        uint32_t ref = *slot(&v->order, i); struct ro_rec *r = rec_at(v, ref);
        if (!r->bad_alias && (!r->alias[0] || !conflict(v, r->alias, r->alias_hash, ref))) continue;
        if (!v_ops_advisory(vol) || (e = fs_request_check())) return e ? e : -FS_EIO;
        if (r->alias[0]) chain_drop(v, BY_ALIAS, ref, r->alias_hash);
        r->alias[0] = 0; r->bad_alias = 0;
    }
    return 0;
}
static int set_alias(struct fs_ro_view *v, uint32_t ref, const char *alias, uint32_t h)
{
    struct ro_rec *r = rec_at(v, ref); size_t n = strlen(alias) + 1u;
    if (n > sizeof(r->alias)) return -FS_EILSEQ;
    memcpy(r->alias, alias, n); r->alias_hash = h;
    chain_push(v, BY_ALIAS, ref, h);
    return 0;
}
static struct ro_stem *stem_at(struct fs_ro_view *v, uint32_t i) { return (struct ro_stem *)v->stems.page[i >> 7] + (i & 127u); }
static int stem_find(struct fs_ro_view *v, const uint16_t *base, unsigned nb, const uint16_t *ext, unsigned ne, struct ro_stem **out)
{
    uint16_t key[11]; unsigned n = 0;
    for (unsigned k = 0; k < nb; k++) key[n++] = base[k];
    for (unsigned k = 0; k < ne; k++) key[n++] = ext[k];
    uint32_t h = 2166136261u ^ (nb << 8 | ne);
    for (unsigned k = 0; k < n; k++) h = (h ^ key[k]) * 16777619u;
    h = mix(h);
    int e;
    if (!v->stem_hash.capacity) {
        uint32_t buckets = 16u;
        while (buckets < v->count && buckets < 0x40000000u) buckets *= 2u;
        if ((e = table_reserve(v, &v->stem_hash, buckets))) return e;
        v->stem_hash.mask = buckets - 1u;
    }
    uint32_t *head = slot(&v->stem_hash, h & v->stem_hash.mask);
    for (uint32_t link = *head; link; link = stem_at(v, link - 1u)->next) {
        struct ro_stem *s = stem_at(v, link - 1u);
        if (s->base == nb && s->ext == ne && !memcmp(s->unit, key, n * sizeof(key[0]))) { *out = s; return 0; }
    }
    if (!(v->stem_count & 127u) && (e = view_page(v, &v->stems))) return e;
    struct ro_stem *s = stem_at(v, v->stem_count);
    memcpy(s->unit, key, n * sizeof(key[0])); s->base = (uint8_t)nb; s->ext = (uint8_t)ne; s->serial = 0;
    s->next = *head; *head = ++v->stem_count;
    *out = s; return 0;
}
/* NAME~n from the name's base and extension; the lowest free tail (from
 * the stem's last one). Every 8.3 alias stays CP437. */
static int generate(struct fs_ro_view *v, uint32_t ref)
{
    struct ro_rec *n = rec_at(v, ref);
    const char *text=n->name,*dot=0;
    /* Match FAT's Win98 basis: leading dots do not make an empty stem,
     * trailing dots do not hide the preceding extension. */
    while (*text==' ' || *text=='.') text++;
    const char *end=text+strlen(text);
    while (end>text && (end[-1]==' ' || end[-1]=='.')) end--;
    for (const char *p=text;p<end;p++) if (*p=='.') dot=p;
    uint16_t base[8],ext[3]; unsigned nb=0,ne=0;
    while (text<end && text!=dot) {
        uint16_t ch; path_decode(&text,&ch); ch=upper437(ch);
        if (ch==' ' || ch=='.') continue;
        if (nb<8) base[nb++]=short_character(ch) ? ch : '_';
    }
    if (!nb) base[nb++]='_';
    text=dot ? dot+1 : end;
    while (text<end && ne<3) {
        uint16_t ch; path_decode(&text,&ch); ch=upper437(ch);
        if (ch==' ' || ch=='.') continue;
        ext[ne++]=short_character(ch) ? ch : '_';
    }
    struct ro_stem *stem; int e = stem_find(v, base, nb, ext, ne, &stem); if (e) return e;
    for (unsigned serial=stem->serial+1u;serial<=999999;serial++) {
        fs_service(); if ((e=fs_request_check())) return e;
        uint16_t result[12]; char digits[6], alias[40]; unsigned nd=0,x=serial;
        do { digits[nd++]=(char)('0'+x%10); x/=10; } while (x);
        unsigned keep=nb<7-nd ? nb : 7-nd,used=0;
        for (unsigned k=0;k<keep;k++) result[used++]=base[k];
        result[used++]='~'; while (nd) result[used++]=(uint8_t)digits[--nd];
        if (ne) { result[used++]='.'; for (unsigned k=0;k<ne;k++) result[used++]=ext[k]; }
        if (path_from_ucs2(result,used,alias,sizeof(alias))) return -FS_EILSEQ;
        uint32_t h = fold_hash(alias);
        if (conflict(v, alias, h, ref)) continue;
        stem->serial = serial;
        return set_alias(v, ref, alias, h);
    }
    return -FS_ENOSPC;
}
/* Entries without an alias, in sorted order: their own name when it is a
 * free 8.3 name, otherwise a generated NAME~n. */
static int generated_aliases(struct fs_ro_view *v)
{
    int e = 0;
    for (uint32_t i = 0; !e && i < v->count; i++) {
        fs_service(); if ((e = fs_request_check())) break;
        uint32_t ref = *slot(&v->order, i); struct ro_rec *r = rec_at(v, ref);
        if (r->alias[0]) continue;
        char alias[40];
        if (fs_ro_short_name(r->name, alias)) {
            uint32_t h = fold_hash(alias);
            if (!conflict(v, alias, h, ref)) { e = set_alias(v, ref, alias, h); continue; }
        }
        e = generate(v, ref);
    }
    table_free(v, &v->stem_hash); view_pages_free(v, &v->stems); v->stem_count = 0;
    return e;
}
/* Least recently used views beyond max, or beyond the volume's share of
 * the free pages, are released; the two most recently used never are. */
static void views_trim(struct fs_ro_volume *vol, unsigned max)
{
    uint32_t share = fs_free_pages() / 8u;
    if (share < FS_RO_VIEW_MIN_PAGES) share = FS_RO_VIEW_MIN_PAGES;
    for (;;) {
        uint32_t held = 0; unsigned n = 0; struct fs_ro_view **last = 0;
        for (struct fs_ro_view **link = &vol->views; *link; link = &(*link)->next, n++)
            if (n >= 2u) { held += (*link)->pages; last = link; }
        if (!last || (vol->view_count <= max && held <= share)) return;
        struct fs_ro_view *old = *last; *last = old->next; vol->view_count--; view_free(old);
    }
}
static int view(struct fs_ro_volume *vol, uint64_t dir, struct fs_ro_view **out)
{
    int e = fs_ro_check(vol); if (e) return e;
    for (struct fs_ro_view **link = &vol->views; *link; link = &(*link)->next)
        if ((*link)->directory == dir) {
            struct fs_ro_view *v = *link;
            *link = v->next; v->next = vol->views; vol->views = v;
            *out = v; return 0;
        }
    views_trim(vol, FS_RO_VIEW_CACHE - 1u);
    struct fs_ro_view *v = fs_alloc(sizeof(*v)); if (!v) return -FS_ENOMEM;
    memset(v, 0, sizeof(*v)); v->directory = dir; v->limit = fs_ro_page_budget();
    e = view_read(vol, v);
    if (!e) e = sort_view(v);
    if (!e) e = view_index(v);
    if (!e) e = supplied_aliases(vol, v);
    if (!e) e = generated_aliases(v);
    if (!e) e = fs_ro_check(vol);
    if (e) { view_free(v); return e; }
    v->next = vol->views; vol->views = v; vol->view_count++; vol->view_builds++;
    views_trim(vol, FS_RO_VIEW_CACHE);
    *out = v; return 0;
}
static void parent_note(struct fs_ro_volume *, uint64_t, uint64_t);
static int lookup_view(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out, bool entry)
{
    if (!name || !out) return -FS_EINVAL;
    if (v && v->ops && (v->ops->flags & FS_RO_STREAM_SYNTAX)) {
        for (const char *p = name; *p; p++) if (*p == ':') return -FS_EOPNOTSUPP;
    }
    struct fs_ro_view *names; int e = view(v, dir, &names); if (e) return e;
    if (names->count) { fs_service(); if ((e = fs_request_check())) return e; }
    struct ro_rec *hit = view_name(names, name);
    if (!hit && (v->ops->flags & FS_RO_DRIVER_COLLATION)) {
        /* The volume's own folding (NTFS $UpCase) may equate names the VFS
         * does not. The driver answers with an id; the view entry carries
         * the names, alias and status. Valid only while the media is live.
         * fx-ntfsbeta: a driver answers EOPNOTSUPP with the id set for a
         * name whose node it does not open; an entry lookup maps it too. */
        struct fs_ro_node found; memset(&found, 0, sizeof(found));
        e = v->ops->lookup(v, dir, name, &found);
        if (e && !(entry && e == -FS_EOPNOTSUPP && found.id)) return e;
        hit = view_id(names, found.id, 0);
        if (!hit) return -FS_ENOENT;
    }
    if (!hit) return -FS_ENOENT;
    if (hit->status && !(entry && hit->status == -FS_EOPNOTSUPP)) return hit->status;
    if (v->changed) parent_note(v, hit->id, dir); /* fx-gap61 w32r4 */
    rec_node(hit, out); return 0;
}
static int timed_lookup(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out, bool entry)
{
    uint32_t start=fs_now_ms();
    int e=lookup_view(v, dir, name, out, entry);
    if (v) { v->lookups++; v->lookup_ticks+=fs_now_ms()-start; }
    return e;
}
int fs_ro_lookup(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out)
{ return timed_lookup(v, dir, name, out, false); }
int fs_ro_lookup_entry(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out)
{ return timed_lookup(v, dir, name, out, true); }
int fs_ro_next(struct fs_ro_volume *v, uint64_t dir, uint32_t *cursor, struct fs_ro_node *out)
{
    struct fs_ro_view *names; int e = view(v, dir, &names); if (e) return e;
    if (*cursor >= names->count) return -FS_ENOENT;
    rec_node(at(names, (*cursor)++), out); return 0;
}
int fs_ro_read(struct fs_ro_volume *v, uint64_t id, uint64_t pos, void *buf, size_t n, size_t *done)
{
    if (!done || (n && !buf)) return -FS_EINVAL;
    *done = 0; int e = fs_ro_check(v);
    if (!e) e = v->ops->read(v, id, pos, buf, n, done);
    if (!e) e = fs_ro_check(v);
    if (e) *done = 0;
    return e;
}

/* ---- fx-bc-ntfsw: mutations ------------------------------------------
 * Name changes drop every view of the volume (rebuilt on the next lookup,
 * so generated aliases are recomputed); data changes patch the size and
 * times of the entries naming the id in place. */
static void views_drop(struct fs_ro_volume *v)
{
    while (v->views) { struct fs_ro_view *p = v->views; v->views = p->next; view_free(p); }
    v->view_count = 0;
}
static void views_patch(struct fs_ro_volume *v, uint64_t id)
{
    struct fs_ro_node fresh;
    if (v->ops->metadata(v, id, &fresh)) { views_drop(v); return; }
    for (struct fs_ro_view *w = v->views; w; w = w->next)
        for (struct ro_rec *n = view_id(w, id, 0); n; n = view_id(w, id, n)) { /* fx-usbstick r2: id table */
            n->size = fresh.size; n->write_time = fresh.write_time; n->access_time = fresh.access_time;
            n->create_time = fresh.create_time;
            n->attr = (uint8_t)((n->attr & FS_RO_DIRECTORY) | (fresh.attr & ~FS_RO_DIRECTORY));
            n->ext = (uint8_t)(fresh.ext & FS_RO_EXT_FILE_ATTRIBUTES); /* fx-ntfswrite round 4 */
        }
}
/* fx-gap61 w32r4: change events (fs_ro.h). Only cached views are read: no I/O. */
static void report(struct fs_ro_volume *v, const struct fs_ro_change *c)
{
    if (v->changed && c->classes) v->changed(v->changed_ctx, v, c);
}
/* The cached view entry `name` of directory dir (before a remove/rename). */
static bool view_entry(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out)
{
    for (struct fs_ro_view *w = v->views; w; w = w->next) {
        if (w->directory != dir) continue;
        struct ro_rec *n = view_name(w, name); /* fx-usbstick r2: name and alias tables */
        if (n) { rec_node(n, out); return true; }
    }
    return false;
}
static void parent_note(struct fs_ro_volume *v, uint64_t id, uint64_t dir)
{
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++)
        if (v->parent_cache[i].id == id && v->parent_cache[i].dir == dir) return;
    unsigned i = v->parent_next++ % FS_RO_PARENT_CACHE;
    v->parent_cache[i].id = id; v->parent_cache[i].dir = dir;
}
/* A known entry left dir (remove: to_dir 0; rename: to_dir); an unknown one clears every pair. */
static void parent_moved(struct fs_ro_volume *v, bool known, uint64_t id, uint64_t dir, uint64_t to_dir)
{
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++) {
        if (!known) { v->parent_cache[i].id = v->parent_cache[i].dir = 0; continue; }
        if (v->parent_cache[i].id != id || v->parent_cache[i].dir != dir) continue;
        if (to_dir) v->parent_cache[i].dir = to_dir; else v->parent_cache[i].id = v->parent_cache[i].dir = 0;
    }
}
struct ro_parents { uint64_t dir[FS_RO_CHANGE_PARENTS]; unsigned count; bool anywhere; };
static void parent_add(struct ro_parents *p, uint64_t dir)
{
    for (unsigned k = 0; k < p->count; k++) if (p->dir[k] == dir) return;
    if (p->count == FS_RO_CHANGE_PARENTS) p->anywhere = true; else p->dir[p->count++] = dir;
}
/* Directories whose cached views list id (taken before views_patch can drop them). */
static void parents(struct fs_ro_volume *v, uint64_t id, struct ro_parents *p)
{
    p->count = 0; p->anywhere = false;
    if (!v->changed) return;
    for (struct fs_ro_view *w = v->views; w && !p->anywhere; w = w->next)
        if (view_id(w, id, 0)) parent_add(p, w->directory); /* fx-usbstick r2: id table */
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++)
        if (id && v->parent_cache[i].id == id) parent_add(p, v->parent_cache[i].dir);
    if (!p->count) p->anywhere = true;
}
static void report_data(struct fs_ro_volume *v, const struct ro_parents *p, uint64_t id, uint32_t classes)
{
    struct fs_ro_change c = {.id = id, .classes = classes, .kind = FS_RO_CHANGE_DATA, .anywhere = p->anywhere};
    if (p->anywhere) { report(v, &c); return; }
    for (unsigned k = 0; k < p->count; k++) { c.dir = c.to_dir = p->dir[k]; report(v, &c); }
}
int fs_ro_writable(struct fs_ro_volume *v)
{
    int e = fs_ro_check(v); if (e) return e;
    return v->writable && v->ops->write ? 0 : -FS_EROFS;
}
int fs_ro_create(struct fs_ro_volume *v, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out)
{
    uint16_t units[256]; unsigned length;
    int e = fs_ro_writable(v); if (e) return e;
    if (!name || !out) return -FS_EINVAL;
    if ((e = path_validate_name(name, units, &length))) return e;
    if (v->ops->flags & FS_RO_STREAM_SYNTAX) for (const char *p = name; *p; p++) if (*p == ':') return -FS_EOPNOTSUPP;
    views_drop(v);
    e = v->ops->write->create(v, dir, name, attr, directory, out);
    v->mutations++; /* fx-usbstick round 2: quick removal (fs_ro.h) */
    if (!e) parent_note(v, out->id, dir);
    if (!e) report(v, &(struct fs_ro_change){.dir = dir, .to_dir = dir, .id = out->id, .kind = FS_RO_CHANGE_CREATE,
        .classes = directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME, .directory = directory, .known = true});
    if (!e) e = fs_ro_check(v);
    return e;
}
int fs_ro_write(struct fs_ro_volume *v, uint64_t id, uint64_t pos, const void *buf, size_t n, size_t *done)
{
    if (!done || (n && !buf)) return -FS_EINVAL;
    *done = 0; int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->write(v, id, pos, buf, n, done);
    v->mutations++;
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e || *done) report_data(v, &p, id, FS_RO_CHANGE_SIZE | FS_RO_CHANGE_LAST_WRITE);
    if (!e) e = fs_ro_check(v);
    return e;
}
int fs_ro_resize(struct fs_ro_volume *v, uint64_t id, uint64_t size)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->resize(v, id, size);
    v->mutations++;
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, FS_RO_CHANGE_SIZE | FS_RO_CHANGE_LAST_WRITE);
    return e ? e : fs_ro_check(v);
}
int fs_ro_remove(struct fs_ro_volume *v, uint64_t dir, const char *name)
{
    int e = fs_ro_writable(v); if (e) return e;
    if (!name) return -FS_EINVAL;
    struct fs_ro_node old; bool known = v->changed && view_entry(v, dir, name, &old);
    views_drop(v);
    e = v->ops->write->remove(v, dir, name);
    v->mutations++;
    if (!e) parent_moved(v, known, known ? old.id : 0, dir, 0);
    if (!e) {
        bool directory = known && (old.attr & FS_RO_DIRECTORY);
        report(v, &(struct fs_ro_change){.dir = dir, .to_dir = dir, .id = known ? old.id : 0, .kind = FS_RO_CHANGE_REMOVE,
            .classes = !known ? FS_RO_CHANGE_FILE_NAME | FS_RO_CHANGE_DIR_NAME : directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME,
            .directory = directory, .known = known});
    }
    return e ? e : fs_ro_check(v);
}
int fs_ro_rename(struct fs_ro_volume *v, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to)
{
    uint16_t units[256]; unsigned length;
    int e = fs_ro_writable(v); if (e) return e;
    if (!from || !to) return -FS_EINVAL;
    if ((e = path_validate_name(to, units, &length))) return e;
    struct fs_ro_node old; bool known = v->changed && view_entry(v, from_dir, from, &old);
    views_drop(v);
    e = v->ops->write->rename(v, from_dir, from, to_dir, to);
    v->mutations++;
    if (!e) parent_moved(v, known, known ? old.id : 0, from_dir, to_dir);
    if (!e) {
        bool directory = known && (old.attr & FS_RO_DIRECTORY);
        report(v, &(struct fs_ro_change){.dir = from_dir, .to_dir = to_dir, .id = known ? old.id : 0, .kind = FS_RO_CHANGE_RENAME,
            .classes = !known ? FS_RO_CHANGE_FILE_NAME | FS_RO_CHANGE_DIR_NAME : directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME,
            .directory = directory, .known = known});
    }
    return e ? e : fs_ro_check(v);
}
int fs_ro_set_attr(struct fs_ro_volume *v, uint64_t id, uint8_t attr)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->set_attr(v, id, attr);
    v->mutations++;
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, FS_RO_CHANGE_ATTRIBUTES);
    return e ? e : fs_ro_check(v);
}
int fs_ro_set_times(struct fs_ro_volume *v, uint64_t id, uint64_t create, uint64_t access, uint64_t write)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->set_times(v, id, create, access, write);
    v->mutations++;
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, (create ? FS_RO_CHANGE_CREATION : 0) | (access ? FS_RO_CHANGE_LAST_ACCESS : 0) |
                                   (write ? FS_RO_CHANGE_LAST_WRITE : 0));
    return e ? e : fs_ro_check(v);
}
/* fx-ntfswrite round 3: compressing or uncompressing in place changes the
 * attributes and, for a file, the data's layout (not its bytes). Round 4:
 * a step (non-null) converts a bounded part of a file; watchers hear of the
 * first step (a compression's flag commit) and the last (the final flags),
 * not of every step between (MS-FSA 2.1.5.10.30: one notification per
 * FSCTL_SET_COMPRESSION). */
int fs_ro_set_compression(struct fs_ro_volume *v, uint64_t id, bool compressed, bool force, struct fs_ro_cstep *step)
{
    int e = fs_ro_writable(v); if (e) return e;
    if (!v->ops->write->set_compression) return -FS_EOPNOTSUPP;
    bool first = !step || !step->position;
    e = v->ops->write->set_compression(v, id, compressed, force, step);
    v->mutations++;
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e && (first || step->done)) report_data(v, &p, id, FS_RO_CHANGE_ATTRIBUTES);
    return e ? e : fs_ro_check(v);
}
/* fx-ntfsbeta round 2: SetVolumeLabel / LABEL on a writable volume. No
 * name changes, so views and watches are untouched (a label is not a
 * FILE_NOTIFY_CHANGE_* event). */
int fs_ro_set_label(struct fs_ro_volume *v, const char *label)
{
    int e = fs_ro_writable(v); if (e) return e;
    if (!label) return -FS_EINVAL;
    if (!v->ops->write->set_label) return -FS_EROFS;
    e = v->ops->write->set_label(v, label);
    v->mutations++;
    return e ? e : fs_ro_check(v);
}
int fs_ro_sync(struct fs_ro_volume *v)
{
    int e = fs_ro_check(v); if (e) return e;
    if (!v->writable || !v->ops->write) return 0;
    return v->ops->write->sync(v);
}
int fs_ro_free_space(struct fs_ro_volume *v, uint64_t *bytes, uint32_t *cluster_bytes)
{
    if (!bytes || !cluster_bytes) return -FS_EINVAL;
    int e = fs_ro_check(v); if (e) return e;
    *bytes = 0; *cluster_bytes = v->dev->sector_size;
    if (!v->writable || !v->ops->write) return 0;
    return v->ops->write->free_space(v, bytes, cluster_bytes);
}
int fs_ro_refresh(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out)
{
    int e = fs_ro_check(v); if (e) return e;
    return v->ops->metadata(v, id, out);
}
int fs_ro_refresh_entry(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out)
{
    int e = fs_ro_check(v); if (e) return e;
    memset(out, 0, sizeof(*out));
    e = v->ops->metadata(v, id, out);
    return e == -FS_EOPNOTSUPP && out->status == -FS_EOPNOTSUPP && out->id == id ? 0 : e;
}

/* ---- fx-ntfsreparse: junctions and symbolic links (fs_ro.h) --------------
 * Layout (Microsoft Learn "REPARSE_DATA_BUFFER", Linux v6.12 fs/ntfs3/ntfs.h
 * struct REPARSE_DATA_BUFFER): tag (4), ReparseDataLength (2), reserved (2);
 * then SubstituteNameOffset, SubstituteNameLength, PrintNameOffset,
 * PrintNameLength (2 each, bytes into PathBuffer), and for a symbolic link
 * Flags (4, SYMLINK_FLAG_RELATIVE = 1); PathBuffer follows (offset 16 for a
 * mount point, 20 for a symbolic link). A Microsoft tag carries no GUID, so
 * ReparseDataLength + 8 is the whole value (libntfs-3g valid_reparse_data).
 * The substitute name is what the I/O manager reparses: "\??\C:\dir" (a
 * drive), "\??\Volume{GUID}\" (a volume mount point; the mount manager's
 * QueryVolumeName drops the final separator before it looks the name up),
 * "\??\UNC\server\share" (a remote symbolic link) or, with
 * SYMLINK_FLAG_RELATIVE, a path from the link's folder ("..\x") or, when it
 * starts with '\', from the root of the link's volume (Microsoft Learn
 * CreateSymbolicLinkW: relative links "are determined relative to where
 * relative-link specifiers are in a specified path"). */
static int link_utf8(const uint8_t *p, uint32_t bytes, char *out, size_t cap, bool slashes)
{
    size_t j = 0;
    if (bytes & 1u) return -FS_EINVAL;
    for (uint32_t i = 0; i < bytes / 2u; i++) {
        uint32_t c = fs_rd16(p + i * 2u);
        if (c >= 0xd800 && c <= 0xdbff) {
            if (i + 1 >= bytes / 2u) return -FS_EINVAL;
            uint32_t lo = fs_rd16(p + (i + 1) * 2u);
            if (lo < 0xdc00 || lo > 0xdfff) return -FS_EINVAL;
            c = 0x10000u + ((c - 0xd800u) << 10) + lo - 0xdc00u; i++;
        } else if (c >= 0xdc00 && c <= 0xdfff) return -FS_EINVAL;
        if (!c) { if (i + 1 == bytes / 2u) break; return -FS_EINVAL; } /* a counted terminator only */
        if (slashes) { if (c == '/') return -FS_EOPNOTSUPP; if (c == '\\') c = '/'; }
        size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (j + need >= cap) return -FS_ENAMETOOLONG;
        if (need == 1) out[j++] = (char)c;
        else if (need == 2) { out[j++] = (char)(0xc0 | (c >> 6)); out[j++] = (char)(0x80 | (c & 63)); }
        else if (need == 3) { out[j++] = (char)(0xe0 | (c >> 12)); out[j++] = (char)(0x80 | ((c >> 6) & 63)); out[j++] = (char)(0x80 | (c & 63)); }
        else { out[j++] = (char)(0xf0 | (c >> 18)); out[j++] = (char)(0x80 | ((c >> 12) & 63));
               out[j++] = (char)(0x80 | ((c >> 6) & 63)); out[j++] = (char)(0x80 | (c & 63)); }
    }
    out[j] = 0; return 0;
}
static bool link_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
/* "Volume{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" at s (case-insensitive). */
static bool link_volume_name(const char *s)
{
    static const char head[] = "volume{";
    for (unsigned i = 0; i < 7; i++) if ((s[i] | 0x20) != head[i]) return false;
    for (unsigned i = 0; i < 36; i++) {
        char c = s[7 + i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
        else if (!link_hex(c)) return false;
    }
    return s[43] == '}';
}
int fs_ro_link_parse(const void *data, size_t length, struct fs_ro_link *out)
{
    const uint8_t *b = data;
    if (!b || !out) return -FS_EINVAL;
    memset(out, 0, sizeof(*out));
    if (length < 8 || length > FS_RO_REPARSE_BYTES) return -FS_EINVAL;
    out->tag = fs_rd32(b);
    if (out->tag != FS_RO_TAG_MOUNT_POINT && out->tag != FS_RO_TAG_SYMLINK) return -FS_EOPNOTSUPP;
    uint32_t head = out->tag == FS_RO_TAG_SYMLINK ? 20u : 16u;
    if ((size_t)fs_rd16(b + 4) + 8u != length || length < head) return -FS_EINVAL;
    uint32_t so = fs_rd16(b + 8), sl = fs_rd16(b + 10), po = fs_rd16(b + 12), pl = fs_rd16(b + 14);
    uint32_t flags = out->tag == FS_RO_TAG_SYMLINK ? fs_rd32(b + 16) : 0;
    if (!sl || head + so + sl > length || head + po + pl > length || (so & 1u) || (po & 1u)) return -FS_EINVAL;
    char *s = out->path; /* the substitute name first, '\' kept */
    int e = link_utf8(b + head + so, sl, s, sizeof(out->path), false); if (e) return e;
    if (pl) { e = link_utf8(b + head + po, pl, out->print, sizeof(out->print), false); if (e) return e; }
    const char *rest;
    if (s[0] == '\\' && s[1] == '?' && s[2] == '?' && s[3] == '\\') {
        const char *t = s + 4;
        if (((t[0] | 0x20) >= 'a' && (t[0] | 0x20) <= 'z') && t[1] == ':' && (!t[2] || t[2] == '\\')) {
            out->kind = FS_RO_LINK_DRIVE; out->drive = (uint8_t)((t[0] | 0x20) - 'a'); rest = t + 2;
        } else if (link_volume_name(t) && (!t[44] || t[44] == '\\')) {
            out->kind = FS_RO_LINK_VOLUME;
            memcpy(out->volume, s, 48); out->volume[48] = 0; rest = t + 44;
        } else if (out->tag == FS_RO_TAG_SYMLINK && (t[0] | 0x20) == 'u' && (t[1] | 0x20) == 'n' &&
                   (t[2] | 0x20) == 'c' && t[3] == '\\' && t[4] && t[4] != '\\') {
            out->kind = FS_RO_LINK_UNC; rest = t + 3;
        } else return -FS_EOPNOTSUPP;  /* \??\GLOBALROOT, devices, ... */
        if (!out->print[0]) { size_t n = strlen(t); if (n >= sizeof(out->print)) n = sizeof(out->print) - 1;
                              memcpy(out->print, t, n); out->print[n] = 0; }
    } else if (out->tag == FS_RO_TAG_SYMLINK && (flags & FS_RO_SYMLINK_RELATIVE)) {
        out->kind = s[0] == '\\' ? FS_RO_LINK_ROOTED : FS_RO_LINK_RELATIVE; rest = s;
        if (!out->print[0]) memcpy(out->print, s, strlen(s) + 1);
    } else return -FS_EOPNOTSUPP;      /* a junction or absolute link must be \??\-qualified */
    /* The path past the prefix, '/' separated, from the parsed copy. */
    char tail[FS_PATH_BYTES]; size_t n = strlen(rest);
    memcpy(tail, rest, n + 1);
    for (size_t i = 0; i < n; i++) { if (tail[i] == '/') return -FS_EOPNOTSUPP; if (tail[i] == '\\') tail[i] = '/'; }
    if (out->kind == FS_RO_LINK_RELATIVE) { if (!n) return -FS_EINVAL; memcpy(out->path, tail, n + 1); }
    else if (!n) memcpy(out->path, "/", 2);
    else memcpy(out->path, tail, n + 1);
    return 0;
}
int fs_ro_link(struct fs_ro_volume *v, uint64_t id, struct fs_ro_link *out)
{
    if (!out) return -FS_EINVAL;
    memset(out, 0, sizeof(*out));
    int e = fs_ro_check(v); if (e) return e;
    if (!v->ops->reparse) return -FS_EOPNOTSUPP;
    uint8_t *buf = spine_alloc(FS_RO_REPARSE_BYTES); if (!buf) return -FS_ENOMEM;
    size_t length = 0;
    e = v->ops->reparse(v, id, buf, FS_RO_REPARSE_BYTES, &length);
    if (!e) e = fs_ro_link_parse(buf, length, out);
    if (e && e != -FS_EOPNOTSUPP) out->tag = 0;
    spine_free(buf, FS_RO_REPARSE_BYTES);
    return e ? e : fs_ro_check(v);
}
