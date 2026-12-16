#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
/* fx-dllcache: the Win32 image cache. A loaded DLL is read, hashed and
 * seeded once per content version; later loads (the same or another process,
 * a later launch) map the cached image section without reading or hashing.
 *
 * Windows 98 runs executables from the cache (Resource Kit ch. 28 "cache
 * mapping", wrkc28_5.htm; ch. 26 "WinAlign and MapCache", wrkc26_10.htm:
 * restarting a program shortly after closing it runs much of it from the
 * cache) and shares system DLLs among processes (ch. 28 "Memory Paging",
 * wrkc28_4.htm). Its cache shrinks when the system needs memory (ch. 26
 * "Optimizing Paging", wrkc26_4.htm). The XP loader keeps the preferred
 * ImageBase in the headers. Report a relocated variant to ntdll separately
 * so it validates absolute addresses without applying the delta twice.
 *
 * Key: the file's content version (files.h struct file_image_key: volume
 * attachment and media generation, f3-51c write generation of its location,
 * first cluster, size, write stamp; read-only volumes: object id under the
 * drive's attachment generation). Every lookup resolves and authorizes the
 * path as the loading process (file_image_key_as, READ|EXEC, share and
 * mandatory-lock checks): the cache is never a grant. A write, truncation,
 * rename or unlink of the file, or a dismount or media change of its volume,
 * changes the key; the stale entry is never served and is dropped at the
 * next sweep. Each entry holds a VFS counter watch (VFS_VERSION_PINS), so
 * unrelated changes elsewhere cannot age its write generation into the
 * change floor.
 *
 * Content: the SHA-256 computed once over the bytes read at the miss (the
 * f5-04 section digest, unchanged), the unrelocated ("pristine") image
 * section seeded from those same bytes, and up to four sections relocated
 * once each for a non-preferred base. Views are copy-on-write as before.
 * Memory: the section pages stay MM_USER_SHARED (the image owner, counted
 * once whatever the number of views); entries whose sections no process maps
 * are idle cache, bounded by min(32 MiB, usable/8) like the C4 data cache
 * and released first under memory pressure (f0-42 M3: unused cache before
 * clean file pages and private pages), by the reclaim worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
#include <ciuki/sha256.h>
#include "image_section.h"
/* fdtable.c; weak for the personality RAM fixtures (as loader.c's
 * file_image_open_as): without them nothing is cached. */
extern int file_image_key_as(struct px_node *, const struct security_subject *, const char *,
                             struct file_image_key *) __attribute__((weak));
extern int file_image_open_keyed_as(struct px_node *, const struct security_subject *, const char *,
                                    struct ciuki_file *, struct file_image_key *) __attribute__((weak));
extern bool file_image_key_current(const struct file_image_key *) __attribute__((weak));
extern int file_image_key_watch(const struct file_image_key *, uint64_t *) __attribute__((weak));
extern void file_image_key_unwatch(const struct file_image_key *, uint64_t) __attribute__((weak));
/* fx-peimage (fdtable.c), weak as above: without them no image is paged. */
#pragma weak file_image_backing_of
#pragma weak file_image_backing_hold
#pragma weak file_image_backing_unhold
#pragma weak file_image_backing_get
#pragma weak file_image_backing_put
#pragma weak file_image_backing_attached
#pragma weak file_image_backing_adopt
#pragma weak ledger_snapshot
#pragma weak ledger_pressure
extern uint64_t ktime_cycles(void) __attribute__((weak));

#define W32_IMAGE_CACHE_ENTRIES 64u
#define W32_IMAGE_CACHE_VARIANTS 4u
#define W32_IMAGE_CACHE_DEFAULT_PAGES 8192u /* 32 MiB without a ledger */
#define W32_IMAGE_CACHE_TRIM_ENTRIES 8u     /* per pressure round (R1 bound) */
#define W32_IMAGE_PAGED_TRIM_PAGES 64u      /* fx-peimage: per pressure round */
struct image_variant {
    struct w32_object *section;
    uint32_t base;
    uint64_t used;
};
struct image_entry {
    struct file_image_key key;
    uint64_t watch, used;
    uint8_t digest[32];
    uint32_t file_bytes, headers, base, bytes, refs;
    struct w32_object *pristine;
    struct image_variant variant[W32_IMAGE_CACHE_VARIANTS];
    bool valid, stale;
    /* fx-peimage: a demand-paged image (loader view past the snapshot
     * bound): every reference holds the file's backing, attached and in
     * use; idle, the backing is detached and only resident pages remain. */
    bool paged;
    struct file_image_backing *backing;
};
static struct image_entry *image_cache;
int image_cache_reserve(void)
{
    if (image_cache) return 0;
    image_cache=kpages_alloc(W32_IMAGE_CACHE_ENTRIES*sizeof(*image_cache));
    return image_cache ? 0 : -ENOMEM;
}
static uint64_t image_cache_clock;
static uint32_t image_cache_budget_override; /* host tests */
struct w32_image_cache_stats {
    uint32_t hits, misses, evictions, invalidations, trimmed_pages, variants, relocations;
};
static struct w32_image_cache_stats image_cache_stats;

/* Usable RAM does not change after boot: the ledger is read once. */
static uint32_t image_cache_budget;
static uint32_t cache_budget_pages(void)
{
    if (image_cache_budget_override)
        return image_cache_budget_override;
    if (image_cache_budget)
        return image_cache_budget;
    if (!ledger_snapshot)
        return W32_IMAGE_CACHE_DEFAULT_PAGES;
    struct mm_ledger *l = w32_alloc(sizeof(*l));
    if (!l)
        return W32_IMAGE_CACHE_DEFAULT_PAGES;
    ledger_snapshot(l);
    uint32_t usable = 0;
    for (unsigned z = 0; z < 3; z++)
        usable += l->zone[z].usable;
    w32_free(l, sizeof(*l));
    uint32_t budget = usable / 8;
    if (!usable)
        return W32_IMAGE_CACHE_DEFAULT_PAGES;
    image_cache_budget = budget && budget < W32_IMAGE_CACHE_DEFAULT_PAGES ? budget : W32_IMAGE_CACHE_DEFAULT_PAGES;
    return image_cache_budget;
}
static bool entry_idle(const struct image_entry *e)
{
    if (e->refs || (e->pristine && !w32_image_section_idle(e->pristine)))
        return false;
    for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS; i++)
        if (e->variant[i].section && !w32_image_section_idle(e->variant[i].section))
            return false;
    return true;
}
static uint32_t entry_idle_pages(const struct image_entry *e)
{
    uint32_t pages = 0;
    if (e->pristine && w32_image_section_idle(e->pristine))
        pages += w32_image_section_resident(e->pristine);
    for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS; i++)
        if (e->variant[i].section && w32_image_section_idle(e->variant[i].section))
            pages += w32_image_section_resident(e->variant[i].section);
    return pages;
}
/* Pages actually freed: only sections no view maps lose their frames. */
static uint32_t entry_drop(struct image_entry *e)
{
    uint32_t freed = entry_idle_pages(e);
    if (file_image_key_unwatch)
        file_image_key_unwatch(&e->key, e->watch);
    w32_release(e->pristine);
    for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS; i++)
        w32_release(e->variant[i].section);
    if (e->paged)
        file_image_backing_put(e->backing);
    memset(e, 0, sizeof(*e));
    return freed;
}
/* Callable outside the build serialization (process exit): a stale entry
 * released here is dropped by the next sweep, never freed in passing. */
static void entry_put(struct image_entry *e)
{
    if (e && e->refs) {
        e->refs--;
        if (e->paged)
            file_image_backing_unhold(e->backing); /* fx-peimage: the last one detaches */
    }
}
/* A reference; a paged entry's file is held from here (attached). */
static int entry_get(struct image_entry *e)
{
    if (e->paged) {
        int err = file_image_backing_hold(e->backing);
        if (err)
            return err;
    }
    e->refs++;
    return 0;
}
/* A hit's reference. fx-peimage: a paged entry nobody held has released its
 * file; it is attached again from a keyed open of the same version (resolved
 * and authorized as the loader, the file in use again before its key is
 * compared), else -ESTALE: the caller fills a new entry. */
static int entry_ref(struct image_entry *e, struct px_node *cwd, const struct security_subject *subject,
                     const char *native)
{
    if (!e->paged || file_image_backing_attached(e->backing))
        return entry_get(e);
    struct ciuki_file f = {0};
    struct file_image_key key;
    int err = file_image_open_keyed_as(cwd, subject, native, &f, &key);
    if (!err && (!file_image_backing_of(&f) || !key.kind || !file_image_key_equal(&key, &e->key) ||
                 f.bytes != e->file_bytes))
        err = -ESTALE;
    if (!err)
        err = file_image_backing_adopt(e->backing, &f);
    if (!err)
        e->refs++;
    if (f.close)
        f.close(f.cookie);
    return err;
}
/* Entries whose file changed, was removed or whose volume went away. */
static void cache_sweep(void)
{
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++) {
        struct image_entry *e = &image_cache[i];
        if (!e->valid || (!e->stale && file_image_key_current && file_image_key_current(&e->key)))
            continue;
        e->stale = true;
        image_cache_stats.invalidations++;
        if (!e->refs)
            entry_drop(e);
    }
}
static struct image_entry *cache_lru_idle(void)
{
    struct image_entry *victim = 0;
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++) {
        struct image_entry *e = &image_cache[i];
        if (e->valid && entry_idle(e) && (!victim || e->used < victim->used))
            victim = e;
    }
    return victim;
}
/* Idle bytes above the budget go, least recently used first. */
static void cache_fit(void)
{
    uint32_t budget = cache_budget_pages(), idle = 0;
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++)
        if (image_cache[i].valid)
            idle += entry_idle_pages(&image_cache[i]);
    while (idle > budget) {
        struct image_entry *victim = cache_lru_idle();
        if (!victim)
            break;
        uint32_t freed = entry_drop(victim);
        image_cache_stats.evictions++;
        idle = idle > freed ? idle - freed : 0;
    }
}
static struct image_entry *cache_slot(void)
{
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++)
        if (!image_cache[i].valid)
            return &image_cache[i];
    struct image_entry *victim = cache_lru_idle();
    /* Otherwise the least recently used entry nobody holds: its mapped
     * sections live on with their views, only the cache forgets them. */
    for (unsigned i = 0; !victim && image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++) {
        struct image_entry *e = &image_cache[i];
        if (!e->refs && (!victim || e->used < victim->used))
            victim = e;
    }
    if (victim) {
        entry_drop(victim);
        image_cache_stats.evictions++;
    }
    return victim;
}
static struct image_entry *cache_find(const struct file_image_key *key)
{
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++) {
        struct image_entry *e = &image_cache[i];
        if (e->valid && !e->stale && file_image_key_equal(&e->key, key))
            return e;
    }
    return 0;
}
/* The validated header view of an entry: reads stop at SizeOfHeaders, which
 * holds every structure w32_pe_validate reads in a valid image. */
struct entry_reader {
    struct w32_object *section;
    uint32_t headers;
};
static int entry_read(void *cookie, uint32_t offset, void *dst, uint32_t bytes)
{
    const struct entry_reader *r = cookie;
    if (offset > r->headers || bytes > r->headers - offset)
        return -EIO;
    return w32_image_section_read(r->section, offset, dst, bytes);
}
static int entry_image(struct image_entry *e, struct w32_image *im)
{
    struct entry_reader reader = { e->pristine, e->headers };
    struct ciuki_file file = { &reader, e->file_bytes, entry_read, 0 };
    int err = w32_pe_validate(&file, im);
    return err ? err : im->base != e->base || im->bytes != e->bytes ? -EIO : 0;
}
/* A new entry for the snapshot `file` of version `key`, validated as im:
 * hash it once, seed the unrelocated section (or adopt an existing one with
 * these exact bytes). Serialized; the caller keeps and closes the file. p
 * (the loading process, or 0 at an exec open) gets the miss counted. */
/* The SHA-256 of a file's bytes (the f5-04 section digest). */
static int image_digest(const struct ciuki_file *file, uint8_t digest[32])
{
    int err = 0;
    uint32_t scratch = pmm_alloc();
    if (!scratch)
        err = -ENOMEM;
    if (!err) {
        struct sha256_ctx hash;
        sha256_init(&hash);
        for (uint32_t off = 0; !err && off < file->bytes;) {
            uint32_t n = file->bytes - off > PAGE_SIZE ? PAGE_SIZE : file->bytes - off;
            err = file->read(file->cookie, off, P2V(scratch), n);
            if (!err)
                sha256_update(&hash, P2V(scratch), n);
            off += n;
            kpreempt_point();
        }
        sha256_final(&hash, digest);
    }
    if (scratch)
        pmm_free(scratch);
    return err;
}
/* fx-peimage round 2: a demand-paged image is never read whole, so its
 * section has no content digest: it gets a unique identity instead (the
 * version key and a serial), which only its own views and their
 * w32_image_view_present checks ever compare; paged sections are never
 * found by digest (w32_image_section_find). The compatibility identity of
 * a paged EXE comes from its headers and version resource
 * (w32_compat_attributes), as Windows' application compatibility matching
 * reads them, not from a hash of the file. */
static void paged_identity(const struct file_image_key *key, uint8_t digest[32])
{
    static uint64_t serial;
    struct sha256_ctx hash;
    serial++;
    sha256_init(&hash);
    sha256_update(&hash, "ciuki-paged-image", 17);
    sha256_update(&hash, key, sizeof(*key));
    sha256_update(&hash, &serial, sizeof(serial));
    sha256_final(&hash, digest);
}
/* `known` is the digest a caller computed before entering the
 * serialization; NULL hashes the snapshot here. A paged file gets its
 * paged identity (above), never a hash of its view. */
static int cache_insert(struct process *p, const struct ciuki_file *file, const struct file_image_key *key,
                        const struct w32_image *im, const uint8_t *known, struct image_entry **out)
{
    uint8_t digest[32];
    int err = 0;
    struct w32_object *pristine = 0;
    struct file_image_backing *backing = file_image_backing_of ? file_image_backing_of(file) : 0;
    if (backing)
        paged_identity(key, digest);
    else if (known)
        memcpy(digest, known, sizeof(digest));
    else
        err = image_digest(file, digest);
    /* fx-peimage: a paged file gets a paged section of its own (never one
     * found by digest: it holds this file). */
    if (!err && backing)
        err = w32_image_section_new_paged(file, im, digest, &pristine);
    else if (!err && !(pristine = w32_image_section_find(im, digest)))
        err = w32_image_section_new(file, im, digest, &pristine);
    struct image_entry *e = 0;
    if (!err) {
        cache_sweep();
        e = cache_slot();
        if (!e) {
            w32_release(pristine);
            err = -ENOSYS;
        }
    }
    if (!err) {
        *e = (struct image_entry){ .key = *key, .used = ++image_cache_clock, .file_bytes = file->bytes,
            .headers = im->headers, .base = im->base, .bytes = im->bytes, .pristine = pristine, .valid = true,
            .paged = backing != 0, .backing = backing };
        memcpy(e->digest, digest, 32);
        if (backing) {
            file_image_backing_get(backing);
            klog("[win32] image paged view=%u image=%u headers=%u", file->bytes, im->bytes, im->headers);
        }
        /* A change since the read leaves the entry stale: served to this
         * load only (its bytes are a consistent snapshot), never found. */
        int watched = file_image_key_watch ? file_image_key_watch(key, &e->watch) : 0;
        if (watched == -EAGAIN || (file_image_key_current && !file_image_key_current(key)))
            e->stale = true;
        image_cache_stats.misses++;
        if (p && p->w32) {
            p->w32->ldr_misses++;
            p->w32->ldr_miss_kib += (file->bytes + 1023u) / 1024u;
        }
        *out = e;
    }
    return err;
}
/* Miss: read the file once, validate, then cache_insert. Serialized. */
static int cache_fill(struct process *p, const char *native, struct image_entry **out)
{
    struct ciuki_file file = {0};
    struct file_image_key key;
    int err = file_image_open_keyed_as(p->cwd, p->subject, native, &file, &key);
    if (err)
        return err;
    struct w32_image *im = w32_alloc(sizeof(*im));
    bool paged = file_image_backing_of && file_image_backing_of(&file);
    if (!im)
        err = -ENOMEM;
    else if (!key.kind)
        err = paged ? -EAGAIN : -ENOSYS; /* the file changed while it was read */
    else
        err = w32_pe_validate(&file, im) ? -ENOSYS : 0; /* W32_LDR_OPEN reports the reason */
    if (!err)
        err = cache_insert(p, &file, &key, im, 0, out);
    /* The reference before the file closes: a paged file stays held. */
    if (!err)
        err = entry_get(*out);
    if (file.close)
        file.close(file.cookie);
    if (im)
        w32_free(im, sizeof(*im));
    return err;
}
/* Resolve, authorize and find or fill the entry for native; retained. */
static int cache_entry(struct process *p, const char *native, struct image_entry **out)
{
    *out = 0;
    if (!file_image_key_as || !file_image_open_keyed_as)
        return -ENOSYS;
    struct file_image_key key;
    int err = file_image_key_as(p->cwd, p->subject, native, &key);
    if (err)
        return err == -EOPNOTSUPP ? -ENOSYS : err;
    w32_image_build_enter();
    struct image_entry *e = cache_find(&key);
    if (e) {
        err = entry_ref(e, p->cwd, p->subject, native);
        if (err == -ESTALE) { /* fx-peimage: changed while nobody held it */
            e->stale = true;
            image_cache_stats.invalidations++;
            e = 0;
            err = 0;
        } else if (!err) {
            e->used = ++image_cache_clock;
            image_cache_stats.hits++;
            if (p->w32)
                p->w32->ldr_hits++;
        }
    }
    if (!e && !err)
        err = cache_fill(p, native, &e); /* referenced */
    if (!err)
        cache_fit();
    w32_image_build_exit();
    *out = err ? 0 : e;
    return err;
}
static void pending_drop(struct process *p, unsigned i)
{
    struct w32_image_pending *slot = &p->w32->ldr_pending[i];
    entry_put(slot->entry);
    *slot = (struct w32_image_pending){0};
}
/* The headers of a retained entry as a private read-only snapshot, as
 * W32_LDR_OPEN's, held for the W32_LDR_IMAGE|W32_LDR_CACHED that follows;
 * consumes the caller's reference. */
static int entry_headers(struct process *p, struct image_entry *e, uint32_t *address, uint32_t *bytes,
                         uint32_t *file_bytes)
{
    struct ciuki_w32_vm vm = { .bytes = e->headers, .flags = W32_MEM_RESERVE | W32_MEM_COMMIT,
                               .protect = W32_PAGE_READWRITE };
    uint32_t status = w32_vm_alloc(p->memory, &vm), scratch = status ? 0 : pmm_alloc();
    if (!status && !scratch)
        status = W32_STATUS_NO_MEMORY;
    for (uint32_t off = 0; !status && off < e->headers;) {
        uint32_t n = e->headers - off > PAGE_SIZE ? PAGE_SIZE : e->headers - off;
        if (w32_image_section_read(e->pristine, off, P2V(scratch), n) ||
            ua_write(p->memory, vm.address + off, P2V(scratch), n))
            status = W32_STATUS_ACCESS_VIOLATION;
        off += n;
    }
    if (scratch)
        pmm_free(scratch);
    if (!status) {
        struct ciuki_w32_vm ro = { .address = vm.address, .bytes = vm.bytes, .protect = W32_PAGE_READONLY };
        status = w32_vm_protect(p->memory, &ro);
    }
    if (status) {
        if (vm.address)
            ua_w32_release(p->memory, vm.address, true);
        entry_put(e);
        return status == W32_STATUS_NO_MEMORY ? -ENOMEM : -EIO;
    }
    /* A free slot, else the oldest held headers (their IMAGE then fails as
     * a collision, never maps other bytes). */
    unsigned i = ARRAY_SIZE(p->w32->ldr_pending);
    for (unsigned k = 0; k < ARRAY_SIZE(p->w32->ldr_pending) && i == ARRAY_SIZE(p->w32->ldr_pending); k++)
        if (!p->w32->ldr_pending[k].entry)
            i = k;
    if (i == ARRAY_SIZE(p->w32->ldr_pending))
        i = p->w32->ldr_pending_next++ % ARRAY_SIZE(p->w32->ldr_pending);
    pending_drop(p, i);
    p->w32->ldr_pending[i] = (struct w32_image_pending){ e, vm.address, e->headers };
    *address = vm.address;
    *bytes = e->headers;
    *file_bytes = e->file_bytes;
    return 0;
}
int w32_image_cache_headers(struct process *p, const char *native, uint32_t *address, uint32_t *bytes,
                            uint32_t *file_bytes)
{
    if (w32_process_init(p))
        return -ENOMEM;
    uint64_t start = ktime_cycles ? ktime_cycles() : 0;
    struct image_entry *e;
    int err = cache_entry(p, native, &e);
    if (!err)
        err = entry_headers(p, e, address, bytes, file_bytes);
    if (!err && start)
        p->w32->ldr_headers_cycles += ktime_cycles() - start;
    return err;
}
/* ---- fx-dllcache2: the program's EXE from the same cache ----------------
 * A spawn's image open (w32_image_cache_exec_open: native spawn through
 * ciuki_file_ops.open_exec, Win32 CreateProcess and the DOS agent through
 * w32_loader_exec_open) resolves and authorizes the path as before, then
 * finds the file's content version here: a hit reads and hashes nothing; a
 * miss reads the file once (the spawn's own snapshot) and hashes it once.
 * The returned file serves the PE headers (every byte the spawn's checks
 * read: MZ/PE/NE recognition, w32_pe_validate); w32_spawn maps the seed
 * view from the cached section (w32_image_cache_exec_map) and retains the
 * entry as the process's source (w32_image_cache_exec_retain) instead of a
 * user-mode copy of the file.
 *
 * Retained snapshot semantics, unchanged: the bytes that selected the shims
 * are the bytes bound as the EXE. The shim fingerprint (W32_COMPAT action 1)
 * is the SHA-256 of the loader view the spawn read (the same image_open
 * byte set, whole=false) and is the entry's digest, computed once over
 * exactly those bytes; its timestamp, SizeOfImage and file size come from
 * the same entry. ntdll's W32_LDR_HEADERS of the image path consumes the
 * retained entry once (re-authorized as W32_LDR_OPEN re-authorizes the
 * retained snapshot) and its W32_LDR_IMAGE|W32_LDR_CACHED finds the seed
 * view by that digest. A W32_LDR_OPEN of the image path while the entry is
 * retained reads the file and binds it only if its version is the entry's.
 * Files the cache cannot hold (network, devices, no PE, a change during
 * the read) keep the snapshot path exactly as before.
 *
 * fx-peimage round 2: a demand-paged EXE (loader view past the snapshot
 * bound) is never hashed: action 1 returns an empty SHA-256 for it, and
 * W32_COMPAT action 3 gives the Windows compatibility attributes (file size,
 * TimeDateStamp, SizeOfImage, CheckSum, the version resource) read from its
 * header and resource pages only (w32_compat_attributes below). */
struct cached_file {
    struct image_entry *entry;
    uint32_t miss_kib;
    bool hit;
};
static int cached_file_read(void *cookie, uint32_t offset, void *dst, uint32_t bytes)
{
    const struct cached_file *c = cookie;
    if (offset > c->entry->headers || bytes > c->entry->headers - offset)
        return -ENOEXEC; /* outside the headers: no spawn check reads there */
    return w32_image_section_read(c->entry->pristine, offset, dst, bytes);
}
static void cached_file_close(void *cookie)
{
    struct cached_file *c = cookie;
    entry_put(c->entry);
    kfree(c);
}
bool w32_image_cache_file(const struct ciuki_file *f)
{
    return f && f->read == cached_file_read;
}
int w32_image_cache_exec_open(struct px_node *cwd, const struct security_subject *subject, const char *native,
                              struct ciuki_file *out)
{
    *out = (struct ciuki_file){0};
    if (!file_image_key_as || !file_image_open_keyed_as)
        return -ENOSYS;
    struct file_image_key key;
    int err = file_image_key_as(cwd, subject, native, &key);
    if (err)
        return err == -EOPNOTSUPP ? -ENOSYS : err;
    struct cached_file *c = kzalloc(sizeof(*c));
    if (!c)
        return -ENOMEM;
    w32_image_build_enter();
    struct image_entry *e = cache_find(&key);
    if (e) {
        err = entry_ref(e, cwd, subject, native);
        if (err == -ESTALE) { /* fx-peimage: changed while nobody held it */
            e->stale = true;
            image_cache_stats.invalidations++;
            e = 0;
        } else if (err) {
            w32_image_build_exit();
            kfree(c);
            return err;
        } else {
            e->used = ++image_cache_clock;
            image_cache_stats.hits++;
            c->hit = true;
        }
    }
    w32_image_build_exit();
    if (!e) {
        struct ciuki_file file = {0};
        struct file_image_key read;
        err = file_image_open_keyed_as(cwd, subject, native, &file, &read);
        if (err) {
            kfree(c);
            return err;
        }
        bool paged = file_image_backing_of && file_image_backing_of(&file);
        struct w32_image *im = read.kind ? w32_alloc(sizeof(*im)) : 0;
        int invalid = im ? w32_pe_validate(&file, im) : 0;
        if (invalid && paged) /* w32_spawn names the check of a snapshot; a paged image is refused here */
            klog("[win32] load check=%s error=193", im->failure ? im->failure : "read");
        /* fx-peimage round 2: a paged view is not hashed (no whole-file read
         * at the first start); cache_insert gives it its paged identity. */
        if (im && !invalid) {
            w32_image_build_enter();
            struct image_entry *found = cache_find(&read); /* filled meanwhile by another load */
            if (found && !entry_ref(found, cwd, subject, native))
                e = found;
            else {
                if (found)
                    found->stale = true;
                if (cache_insert(0, &file, &read, im, 0, &e) || entry_get(e))
                    e = 0;
            }
            if (e) {
                e->used = ++image_cache_clock;
                cache_fit();
            }
            w32_image_build_exit();
        }
        if (im)
            w32_free(im, sizeof(*im));
        if (!e && paged) {
            /* fx-peimage: never the whole-copy fallback for a paged image:
             * refused (changed while read, invalid, or the cache full of
             * held entries), as the 32 MiB snapshot bound refused it. */
            file.close(file.cookie);
            kfree(c);
            klog("[proc] image refused reason=pe-paged-uncached file=%u", file.bytes);
            return read.kind ? -ENOEXEC : -EAGAIN;
        }
        if (!e) { /* not cacheable: the snapshot, as before */
            kfree(c);
            *out = file;
            return 0;
        }
        if (file.close)
            file.close(file.cookie);
        c->miss_kib = (e->file_bytes + 1023u) / 1024u;
    }
    c->entry = e;
    *out = (struct ciuki_file){ c, e->file_bytes, cached_file_read, cached_file_close };
    return 0;
}
/* w32_spawn's seed view of a cached EXE: image_section_map_inner's rules
 * (an exact, nonzero base) over the cached section, no read or hash. */
int w32_image_cache_exec_map(struct process *p, const struct ciuki_file *f, const struct w32_image *im)
{
    if (!w32_image_cache_file(f))
        return -EINVAL;
    const struct cached_file *c = f->cookie;
    struct image_entry *e = c->entry;
    if (!im->base)
        return -ENOEXEC;
    if (im->base != e->base || im->bytes != e->bytes)
        return -EIO;
    if (w32_process_init(p))
        return -ENOMEM;
    w32_image_build_enter();
    uint32_t base = im->base;
    int err = w32_image_view_present(p, base, im->bytes, e->digest) ? 0
            : w32_image_view_map(p, e->pristine, im, false, &base);
    w32_image_build_exit();
    if (!err && base != im->base) {
        w32_image_view_unmap(p, base);
        err = -ENOEXEC;
    }
    if (!err)
        w32_image_view_file(p, base, &e->key); /* fx-hlacc3: the running EXE's file is in use */
    if (!err) {
        if (c->hit)
            p->w32->ldr_hits++;
        else {
            p->w32->ldr_misses++;
            p->w32->ldr_miss_kib += c->miss_kib;
        }
    }
    return err;
}
/* The cached EXE as the process's one-shot source (instead of a copy). */
int w32_image_cache_exec_retain(struct process *p, const struct ciuki_file *f)
{
    if (!w32_image_cache_file(f) || !p->w32)
        return -EINVAL;
    const struct cached_file *c = f->cookie;
    w32_image_build_enter();
    int err = entry_get(c->entry);
    w32_image_build_exit();
    if (err)
        return err;
    entry_put(p->w32->ldr_source);
    p->w32->ldr_source = c->entry;
    return 0;
}
bool w32_image_cache_source_held(const struct process *p)
{
    return p->w32 && p->w32->ldr_source;
}
/* W32_LDR_HEADERS of the image path: the retained entry, once. */
int w32_image_cache_source_headers(struct process *p, uint32_t *address, uint32_t *bytes, uint32_t *file_bytes)
{
    if (!p->w32 || !p->w32->ldr_source)
        return -ENOENT;
    struct image_entry *e = p->w32->ldr_source;
    p->w32->ldr_source = 0; /* our reference now */
    uint64_t start = ktime_cycles ? ktime_cycles() : 0;
    int err = entry_headers(p, e, address, bytes, file_bytes);
    if (!err && start)
        p->w32->ldr_headers_cycles += ktime_cycles() - start;
    return err;
}
/* W32_LDR_OPEN of the image path while the entry is retained (a loader
 * without W32_LDR_HEADERS): the file's bytes, only if they are still the
 * entry's version (the bytes that selected the shims); -EIO otherwise. */
int w32_image_cache_source_open(struct process *p, const char *native, struct ciuki_file *out)
{
    if (!p->w32 || !p->w32->ldr_source || !file_image_open_keyed_as)
        return -ENOENT;
    struct image_entry *e = p->w32->ldr_source;
    p->w32->ldr_source = 0;
    struct file_image_key key;
    int err = file_image_open_keyed_as(p->cwd, p->subject, native, out, &key);
    if (!err && (!key.kind || !file_image_key_equal(&key, &e->key) || out->bytes != e->file_bytes)) {
        if (out->close)
            out->close(out->cookie);
        *out = (struct ciuki_file){0};
        err = -EIO; /* changed since the spawn: not the bytes that selected the shims */
    }
    if (!err && file_image_backing_of && file_image_backing_of(out)) {
        /* fx-peimage: OPEN copies the file into the process; a paged image
         * is bound through HEADERS only. */
        out->close(out->cookie);
        *out = (struct ciuki_file){0};
        err = -ENOEXEC;
    }
    entry_put(e);
    return err;
}
/* W32_COMPAT action 1 for the retained entry: the shim identity of the
 * bytes the spawn read (see above), without hashing them again. */
int w32_image_cache_source_identity(struct process *p, char hex[65], uint32_t *timestamp, uint32_t *image_size,
                                    uint32_t *file_size)
{
    struct image_entry *e = p->w32 ? p->w32->ldr_source : 0;
    if (!e)
        return -ENOENT;
    uint32_t off = 0;
    if (e->file_bytes < 84 || w32_image_section_read(e->pristine, 60, &off, 4) || off > e->file_bytes - 84 ||
        off > e->headers - 84 || w32_image_section_read(e->pristine, off + 8, timestamp, 4) ||
        w32_image_section_read(e->pristine, off + 80, image_size, 4))
        return -ENOEXEC;
    if (e->paged)
        memset(hex, 0, 65); /* fx-peimage round 2: never read whole, no digest */
    else
        sha256_hex(e->digest, hex);
    *file_size = e->file_bytes;
    return 0;
}
/* ---- fx-peimage round 2: application compatibility attributes ----------
 * Windows identifies a program for its compatibility database by attributes
 * of the file (apphelp SdbGetFileAttributes: SIZE, LINK_DATE =
 * IMAGE_FILE_HEADER.TimeDateStamp, PE_CHECKSUM = IMAGE_OPTIONAL_HEADER.CheckSum
 * and the version resource fields read through GetFileVersionInfo), not by a
 * hash of the whole file; Wine's GetFileVersionInfo (kernelbase version.c
 * find_pe_resource) reads the headers, the section table, the resource
 * directory and the version resource data only. This reader does the same
 * over an image (offsets are RVAs: the cached section, whose paged pages
 * come in from the file one by one) or a file snapshot (RVAs mapped through
 * the section table). Malformed resource data leaves the version absent; a
 * read error fails the call. */
struct compat_source {
    int (*read)(void *, uint32_t, void *, uint32_t);
    void *cookie;
    uint32_t bytes, headers, sections, count;
    bool image;
};
static uint32_t compat32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t compat16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static int compat_read(const struct compat_source *s, uint32_t at, void *dst, uint32_t n)
{
    if (at > s->bytes || n > s->bytes - at)
        return -ENOEXEC;
    return s->read(s->cookie, at, dst, n) ? -EIO : 0;
}
/* The source offset of n bytes at rva (one section, or the headers). */
static int compat_rva(const struct compat_source *s, uint32_t rva, uint32_t n, uint32_t *at)
{
    if (s->image || (rva < s->headers && n <= s->headers - rva)) {
        *at = rva;
        return 0;
    }
    for (uint32_t i = 0; i < s->count; i++) {
        uint8_t h[40];
        int err = compat_read(s, s->sections + i * 40, h, sizeof(h));
        if (err)
            return err;
        uint32_t va = compat32(h + 12), raw = compat32(h + 16), off = compat32(h + 20);
        if (rva >= va && rva - va < raw && n <= raw - (rva - va) && off <= UINT32_MAX - (rva - va)) {
            *at = off + (rva - va);
            return 0;
        }
    }
    return -ENOEXEC;
}
/* Bytes at an offset of the resource section (rva, size). */
static int compat_resource(const struct compat_source *s, uint32_t rva, uint32_t size, uint32_t at, void *dst,
                           uint32_t n)
{
    uint32_t where;
    if (at > size || n > size - at || rva > UINT32_MAX - at)
        return -ENOEXEC;
    int err = compat_rva(s, rva + at, n, &where);
    return err ? err : compat_read(s, where, dst, n);
}
/* The child of resource directory `dir` for the first of ids[] present
 * among its ID entries, else (any) its first entry; a subdirectory when
 * want_dir. -ENOENT when there is none. */
static int compat_child(const struct compat_source *s, uint32_t rva, uint32_t size, uint32_t dir, const uint32_t *ids,
                        unsigned nids, bool any, bool want_dir, uint32_t *child)
{
    uint8_t h[16];
    int err = compat_resource(s, rva, size, dir, h, sizeof(h));
    if (err)
        return err;
    uint32_t named = compat16(h + 12), count = named + compat16(h + 14);
    if (dir > size - 16 || count > (size - dir - 16) / 8 || count > 4096)
        return -ENOEXEC;
    for (unsigned want = 0; want <= nids; want++) {
        if (want == nids && !any)
            break;
        for (uint32_t i = 0; i < count; i++) {
            uint8_t entry[8];
            err = compat_resource(s, rva, size, dir + 16 + i * 8, entry, sizeof(entry));
            if (err)
                return err;
            uint32_t name = compat32(entry), value = compat32(entry + 4);
            if (want < nids && (i < named || (name & 0x80000000u) || name != ids[want]))
                continue;
            if (!!(value & 0x80000000u) != want_dir)
                continue;
            *child = value & 0x7fffffffu;
            return 0;
        }
    }
    return -ENOENT;
}
static int compat_version(const struct compat_source *s, uint32_t rva, uint32_t size,
                          struct ciuki_w32_compat_attributes *out)
{
    /* RT_VERSION (16), VS_VERSION_INFO (1) else the first name, then the
     * language: neutral, English (US), else the first. */
    static const uint32_t type[] = { 16 }, name[] = { 1 }, language[] = { 0, 0x409 };
    uint32_t dir, data;
    int err = compat_child(s, rva, size, 0, type, 1, false, true, &dir);
    if (!err)
        err = compat_child(s, rva, size, dir, name, 1, true, true, &dir);
    if (!err)
        err = compat_child(s, rva, size, dir, language, 2, true, false, &data);
    uint8_t d[16];
    if (!err)
        err = compat_resource(s, rva, size, data, d, sizeof(d));
    if (err)
        return err;
    uint32_t at, n = compat32(d + 4) < W32_COMPAT_VERSION_BYTES ? compat32(d + 4) : W32_COMPAT_VERSION_BYTES;
    if (!n)
        return -ENOEXEC;
    err = compat_rva(s, compat32(d), n, &at);
    if (!err)
        err = compat_read(s, at, out->version, n);
    if (err)
        return err;
    out->version_bytes = n;
    out->flags |= W32_COMPAT_HAS_VERSION | (compat32(d + 4) > n ? W32_COMPAT_VERSION_TRUNCATED : 0);
    return 0;
}
int w32_compat_attributes(int (*read)(void *, uint32_t, void *, uint32_t), void *cookie, uint32_t bytes, bool image,
                          uint32_t file_size, struct ciuki_w32_compat_attributes *out)
{
    memset(out, 0, sizeof(*out));
    struct compat_source s = { read, cookie, bytes, 0, 0, 0, image };
    uint8_t h[24], opt[120] = {0};
    uint32_t off;
    int err = compat_read(&s, 60, h, 4);
    if (!err && (off = compat32(h)) > UINT32_MAX - 24)
        err = -ENOEXEC;
    if (!err)
        err = compat_read(&s, off, h, sizeof(h));
    if (err)
        return err == -EIO ? -EIO : -ENOEXEC;
    uint32_t optional = compat16(h + 20), want = optional < sizeof(opt) ? optional : sizeof(opt);
    if (compat32(h) != 0x4550u || want < 96 || compat_read(&s, off + 24, opt, want) || compat16(opt) != 0x10b)
        return -ENOEXEC;
    out->file_size = file_size;
    out->link_date = compat32(h + 8);
    out->image_size = compat32(opt + 56);
    out->pe_checksum = compat32(opt + 64);
    s.headers = compat32(opt + 60);
    s.sections = off + 24 + optional;
    s.count = compat16(h + 6) < 96 ? compat16(h + 6) : 96;
    if (want >= 120 && compat32(opt + 92) > 2 && compat32(opt + 112) && compat32(opt + 116)) {
        err = compat_version(&s, compat32(opt + 112), compat32(opt + 116), out);
        if (err == -EIO)
            return err; /* the medium or the read failed: no identity */
        if (err) { /* malformed or absent: no version fields */
            memset(out->version, 0, sizeof(out->version));
            out->version_bytes = 0;
            out->flags = 0;
        }
    }
    /* fx-safedisc round 4: the SafeDisc 2 wrapper's two sections (the
     * loader's copy-protection-safedisc2 diagnostic), from the section
     * headers only, for a shim entry keyed on protection=safedisc2. A section
     * table the source does not hold sets nothing. */
    unsigned wrapper = 0;
    for (uint32_t i = 0; i < s.count && wrapper != 3 && s.sections >= off; i++) {
        uint8_t name[8];
        if (compat_read(&s, s.sections + i * 40, name, sizeof(name)))
            break;
        if (!memcmp(name, "stxt774", 8)) wrapper |= 1;
        if (!memcmp(name, "stxt371", 8)) wrapper |= 2;
    }
    if (wrapper == 3)
        out->flags |= W32_COMPAT_SAFEDISC2;
    return 0;
}
static int compat_section_read(void *cookie, uint32_t offset, void *dst, uint32_t bytes)
{
    return w32_image_section_read(cookie, offset, dst, bytes);
}
/* W32_COMPAT action 3 for the retained entry (not consumed). */
int w32_image_cache_source_attributes(struct process *p, struct ciuki_w32_compat_attributes *out)
{
    struct image_entry *e = p->w32 ? p->w32->ldr_source : 0;
    if (!e)
        return -ENOENT;
    return w32_compat_attributes(compat_section_read, e->pristine, e->bytes, true, e->file_bytes, out);
}
/* A relocated view for e: an existing variant whose base is free here, or
 * a new one relocated once for the base this process gets. */
static int map_relocated(struct process *p, struct image_entry *e, const struct w32_image *im, uint32_t *address,
                         bool *relocated, const char **failure)
{
    uint32_t refusals = w32_commit_refusals;
    for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS; i++) {
        struct image_variant *v = &e->variant[i];
        uint32_t base = v->base;
        if (v->section && !w32_image_view_map(p, v->section, im, false, &base)) {
            v->used = ++image_cache_clock;
            *address = base;
            *relocated = true;
            return 0;
        }
        /* fx-commitwait: the view's credits were refused after the pagefile
         * wait; a new copy would need even more commitment. */
        if (v->section && w32_commit_refused_since(refusals)) {
            *failure = "commit";
            return -ENOMEM;
        }
    }
    struct w32_object *copy = 0;
    int err = w32_image_section_clone(e->pristine, &copy);
    uint32_t base = 0;
    *failure = "copy";
    if (!err) {
        err = w32_image_view_map(p, copy, im, false, &base);
        *failure = "map";
    }
    if (err) {
        if (w32_commit_refused_since(refusals))
            *failure = "commit";
        w32_release(copy);
        return err;
    }
    /* Only this fresh view maps the copy: relocate it in place. Relocation
     * data the user loader refuses leaves the unrelocated copy mapped, and
     * the loader reports it exactly as before (no variant is kept). */
    err = w32_image_section_relocate(copy, im, base);
    if (err == -ENOEXEC)
        err = 0;
    else if (err) {
        *failure = w32_commit_refused_since(refusals) ? "commit" : "relocate";
        w32_image_view_unmap(p, base);
    }
    else {
        *relocated = true;
        /* A free variant slot, else the least recently used idle one;
         * with every variant mapped somewhere this one is not kept. */
        struct image_variant *slot = 0;
        for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS && !slot; i++)
            if (!e->variant[i].section)
                slot = &e->variant[i];
        if (!slot)
            for (unsigned i = 0; i < W32_IMAGE_CACHE_VARIANTS; i++) {
                struct image_variant *v = &e->variant[i];
                if (w32_image_section_idle(v->section) && (!slot || v->used < slot->used))
                    slot = v;
            }
        if (slot) {
            w32_release(slot->section);
            w32_retain(copy);
            *slot = (struct image_variant){ copy, base, ++image_cache_clock };
            image_cache_stats.variants++;
        }
        image_cache_stats.relocations++;
        if (p->w32)
            p->w32->ldr_relocated++;
    }
    w32_release(copy);
    if (!err)
        *address = base;
    return err;
}
/* W32_LDR_IMAGE|W32_LDR_CACHED: w32_loader_image's placement rules over
 * the cached sections (sections.c). */
int w32_image_cache_image(struct process *p, uint32_t source, uint32_t bytes, uint32_t *address, uint32_t flags,
                          bool *relocated, const char **failure)
{
    *relocated = false;
    const char *step = "image";
    uint32_t refusals = w32_commit_refusals;
    /* fx-commitwait round 2 (review F4): the early refusals are named too, so
     * the loader's log never falls back to relocation-base-collision. */
    if (!p->w32) {
        if (failure)
            *failure = "process";
        return -EINVAL;
    }
    unsigned slot = ARRAY_SIZE(p->w32->ldr_pending);
    for (unsigned i = 0; i < ARRAY_SIZE(p->w32->ldr_pending); i++)
        if (p->w32->ldr_pending[i].entry && p->w32->ldr_pending[i].address == source &&
            p->w32->ldr_pending[i].bytes == bytes)
            slot = i;
    if (slot == ARRAY_SIZE(p->w32->ldr_pending)) {
        if (failure)
            *failure = "source"; /* no pending W32_LDR_HEADERS snapshot for these bytes */
        return -EINVAL;
    }
    struct image_entry *e = p->w32->ldr_pending[slot].entry;
    p->w32->ldr_pending[slot] = (struct w32_image_pending){0}; /* our reference now */
    struct w32_image *im = w32_alloc(sizeof(*im));
    int err = im ? 0 : -ENOMEM;
    w32_image_build_enter();
    if (!err)
        err = entry_image(e, im);
    bool datafile = !!(flags & W32_LDR_DATAFILE), builtin = !!(flags & W32_LDR_BUILTIN) && !datafile;
    uint32_t preferred = datafile ? 0 : im ? im->base : 0;
    if (!err && *address != preferred && *address) {
        err = -EINVAL;
        step = "address";
    }
    bool fresh = false;
    if (!err && !(preferred && w32_image_view_present(p, preferred, im->bytes, e->digest))) {
        uint32_t base = preferred;
        err = w32_image_view_map(p, e->pristine, im, builtin, &base);
        step = err == -EEXIST ? "relocation-base-collision" : "map";
        /* fx-commitwait: a refused commitment is no collision; a relocated
         * copy would need more of it. */
        bool refused = err && w32_commit_refused_since(refusals);
        if (err && !refused && !datafile && !(flags & W32_LDR_EXACT) && !builtin && im->directories[11] &&
            !(im->flags & 1))
            err = map_relocated(p, e, im, &base, relocated, &step);
        fresh = !err;
        if (!err)
            preferred = base;
    }
    if (!err) {
        err = w32_image_view_finish(p, im, preferred, fresh);
        step = "map";
    }
    if (err && w32_commit_refused_since(refusals))
        step = "commit";
    if (err && failure)
        *failure = step;
    if (!err && fresh && !builtin)
        w32_image_view_file(p, preferred, &e->key); /* fx-hlacc3: a loaded DLL's file is in use */
    if (!err) {
        *address = preferred;
        p->w32->ldr_cached_images++;
    }
    entry_put(e);
    w32_image_build_exit();
    w32_free(im, sizeof(*im));
    return err;
}
/* The personality's ntdll seed view (personality.c): no read or hash when
 * this ntdll version is cached. */
int w32_image_cache_builtin(struct process *p, const char *native, struct w32_image *im, bool *opened)
{
    *opened = false;
    if (w32_process_init(p))
        return -ENOMEM;
    struct image_entry *e;
    int err = cache_entry(p, native, &e);
    if (err)
        return err;
    *opened = true;
    w32_image_build_enter();
    err = entry_image(e, im);
    if (!err && !(im->flags & 0x2000))
        err = -ENOEXEC;
    uint32_t base = im->base;
    if (!err && !w32_image_view_present(p, base, im->bytes, e->digest))
        err = w32_image_view_map(p, e->pristine, im, true, &base);
    entry_put(e);
    w32_image_build_exit();
    return err;
}
/* fx-hlacc3: a FAT file some process maps now as its EXE or as a loaded
 * (non-builtin) DLL. Windows 98 keeps such a file open from the load to the
 * unload: DeleteFile and a write open of a running program or of a loaded
 * DLL fail, a rename of it succeeds (fx-hlacc3 round 3, fastfat; Microsoft
 * KB Q140570: files in use are replaced at the next start; Windows 98
 * Resource Kit ch. 28, the executable's pages are loaded from its file). The InstallShield 5 deleter
 * (_ISDEL.EXE) relies on it: it deletes the engine first and its support
 * DLLs only after that delete succeeds, retrying while the engine runs.
 * Called by the namespace and legacy VFS share checks (posixpath.c) with
 * the namespace lock; no scheduling point on this uniprocessor kernel, so
 * the view lists are stable during the scan. */
bool w32_image_entry_mapped(const void *vfs, const void *volume, uint32_t parent, uint32_t index, uint32_t first)
{
    if (!w32_image_file_views || !volume)
        return false;
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        for (struct w32_view *v = p && p->w32 ? p->w32->views : 0; v; v = v->next)
            /* fx-hlacc3 round 3: a rename (allowed, as fastfat allows it)
             * moves the directory entry but not the data; the first
             * cluster names the file on its FAT volume (no hard links).
             * An empty file has none: its entry location decides. */
            if (v->image && v->file.volume == volume && v->file.vfs == vfs && v->file.first == first &&
                (first || (v->file.parent == parent && v->file.index == index)))
                return true;
    }
    return false;
}
void w32_image_cache_process_exit(struct process *p)
{
    if (!p->w32)
        return;
    for (unsigned i = 0; i < ARRAY_SIZE(p->w32->ldr_pending); i++)
        pending_drop(p, i);
    entry_put(p->w32->ldr_source); /* fx-dllcache2: an EXE never bound */
    p->w32->ldr_source = 0;
}
/* The least recently used variant no process maps, of any entry. */
static struct image_variant *cache_lru_idle_variant(void)
{
    struct image_variant *victim = 0;
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++)
        for (unsigned k = 0; image_cache[i].valid && k < W32_IMAGE_CACHE_VARIANTS; k++) {
            struct image_variant *v = &image_cache[i].variant[k];
            if (v->section && w32_image_section_idle(v->section) && (!victim || v->used < victim->used))
                victim = v;
        }
    return victim;
}
/* Reclaim worker, below the low watermark: stale entries first, then idle
 * entries least recently used first, then idle relocated variants of
 * entries still mapped elsewhere; a bounded number per round (R1). */
uint32_t w32_image_cache_trim(void)
{
    uint32_t freed = 0;
    if (!w32_image_build_busy()) {
        w32_image_build_enter();
        cache_sweep();
        for (unsigned n = 0; n < W32_IMAGE_CACHE_TRIM_ENTRIES; n++) {
            if (ledger_pressure && !ledger_pressure())
                break;
            struct image_entry *victim = cache_lru_idle();
            if (victim) {
                freed += entry_drop(victim);
                image_cache_stats.evictions++;
                continue;
            }
            struct image_variant *variant = cache_lru_idle_variant();
            if (!variant)
                break;
            freed += w32_image_section_resident(variant->section);
            w32_release(variant->section);
            *variant = (struct image_variant){0};
        }
        image_cache_stats.trimmed_pages += freed;
        w32_image_build_exit();
    }
    /* fx-peimage: then clean pages of mapped paged images, read again from
     * their files when touched (a bounded number per round, R1); section
     * locks only, so also while an image load holds the serialization. */
    uint32_t paged = ledger_pressure && ledger_pressure() ? w32_image_paged_trim(W32_IMAGE_PAGED_TRIM_PAGES) : 0;
    freed += paged;
    if (freed)
        klog("[win32] image-cache trim pages=%u paged=%u", freed, paged);
    return freed;
}
/* Every entry nobody holds, mapped or not (host tests, and a caller that
 * must not keep image sections alive): pages actually freed. */
uint32_t w32_image_cache_flush(void)
{
    w32_image_build_enter();
    uint32_t freed = 0;
    for (unsigned i = 0; image_cache && i < W32_IMAGE_CACHE_ENTRIES; i++)
        if (image_cache[i].valid && !image_cache[i].refs)
            freed += entry_drop(&image_cache[i]);
    w32_image_build_exit();
    return freed;
}
