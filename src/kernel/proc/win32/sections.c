/* Section-owned backing, demand population, coherent aliases and COW credits.
 * File pages use the VFS cache path. No disk I/O bypasses its barriers/budgets.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/files.h>
#include <ciuki/sha256.h>
#include <ciuki/task.h>
#include <ciuki/commit.h>
#include <ciuki/lease_input.h>
/* Internal uaddr bind flag, never a user protection value. */
#define SECTION_COW_BIND 0x80000000u
#define COW_PROMISE (UINT32_MAX-1u)
extern int file_section_io_locked(struct file_description *,void *,size_t,bool,bool,uint64_t,size_t *);
/* sec-k03: weak only so the personality RAM fixture can model its file;
 * the kernel always links fdtable.c (H04 checks the definition). */
extern int file_description_authorize_locked(struct file_description *, unsigned) __attribute__((weak));
/* fx-bc-nw4: one remote file behind two redirector nodes (network_native.inc). */
extern bool px_network_same_file(const struct px_node *, const struct px_node *) __attribute__((weak));
/* A file-backed section or a new view needs the caller's current rights on
 * the source object: read, plus write for a shared writable mapping. Paging
 * and writeback then run under that admission (fdtable.c). */
static int section_authorize(struct file_description *d, bool write)
{
    if (!file_description_authorize_locked || !d || !d->node) return 0;
    vfs_lock(d->node->space->vfs, 0);
    int err = file_description_authorize_locked(d, POLICY_READ | (write ? POLICY_WRITE : 0));
    vfs_unlock(d->node->space->vfs);
    return err;
}

#include "image_section.h"
/* fx-commitwait: every section commitment goes through the shared rule
 * (ciuki/commit.h): beyond RAM it waits for the swap file to grow, as the
 * Windows 98 VMM does, and fails only when the store cannot grow. A final
 * refusal is counted with its task, so the image cache names it "commit". */
uint32_t w32_commit_refusals;
const struct task *w32_commit_refused_by;
static bool section_admit(enum mm_owner owner, uint32_t pages)
{
    if (ledger_admit(owner, pages, true))
        return true;
    w32_commit_refusals++;
    w32_commit_refused_by = g_current;
    return false;
}
bool w32_commit_refused_since(uint32_t before)
{
    return w32_commit_refusals != before && w32_commit_refused_by == g_current;
}
static void paged_unregister(struct section_data *s);
/* fx-peimage (fdtable.c, uaddr.c): weak for the personality harnesses that
 * link neither; there no section is ever paged. */
#pragma weak file_image_backing_of
#pragma weak file_image_backing_read
#pragma weak file_image_backing_get
#pragma weak file_image_backing_put
#pragma weak file_image_backing_hold
#pragma weak file_image_backing_unhold
#pragma weak file_image_backing_attached
#pragma weak file_image_backing_bytes
#pragma weak ua_w32_shared_frame
#pragma weak file_image_backing_medium
#pragma weak proc_current_stopping /* fx-commitwait round 2 (process.c) */
#pragma weak w32_hard_error
static struct w32_view *view_at(struct uaddr *u, uint32_t va)
{
    struct process *p = w32_process_for_memory(u);
    if (!u->win32 || !p || !p->w32)
        return 0;
    for (struct w32_view *v = p->w32->views; v; v = v->next)
        if (va >= v->base && va - v->base < v->bytes)
            return v;
    return 0;
}
bool w32_view_contains(struct uaddr *u, uint32_t va) { return view_at(u, va) != 0; }
/* fx-bc-nw4: Windows keeps no coherence for a remote file between machines
 * (CreateFileMapping remarks): a section on a network file holds no page
 * the server has not just given or taken. Flush writes only the pages that
 * changed since (never stale bytes over another client's writes), and when
 * its last view is unmapped the section drops its pages, so the next
 * MapViewOfFile reads the server again. No oplock is ever requested. */
static bool section_remote(const struct section_data *s)
{ return s->file && s->kind != W32_SEC_IMAGE && s->file->u.file.description->node->network; }
static bool same_file(const struct px_node *a, const struct px_node *b)
{ return a == b || (px_network_same_file && px_network_same_file(a, b)); }
static void section_mark_clean(struct section_data *s, unsigned index, uint32_t n)
{
    if (!section_remote(s) || !s->pages[index]) return;
    if (!s->clean) s->clean = w32_alloc(s->count * 32);
    if (s->clean) sha256(P2V(s->pages[index]), n, s->clean + index * 32);
}
static bool section_page_dirty(const struct section_data *s, unsigned index, uint32_t n)
{
    if (!section_remote(s) || !s->clean) return true;
    uint8_t digest[32]; sha256(P2V(s->pages[index]), n, digest);
    return memcmp(digest, s->clean + index * 32, 32) != 0;
}
/* fx-commitwait round 2: how a paged page-in waits for the pagefile when its
 * commitment is short. PAGED_WAIT: paged_commit releases s->lock across the
 * wait (section reads and the relocation of a paged copy, which hold no
 * view). PAGED_DEFER: it returns PAGED_GROW and the caller, a view fault,
 * releases the lock and the view's active count, waits and faults again
 * (review F3). PAGED_LAST: refuse without a wait (a wait grew nothing). */
enum paged_wait { PAGED_WAIT, PAGED_DEFER, PAGED_LAST };
#define PAGED_GROW 2
static int paged_page_in(struct section_data *s, unsigned index, uint32_t *out, enum paged_wait mode);
static uint32_t section_page_fill(struct section_data *s, unsigned index);
/* The page at index, populated if absent: -ENOMEM, or for a paged image
 * section the page-in's error (ENXIO medium gone, EIO read error), or
 * PAGED_GROW under PAGED_DEFER (nothing done, s->lock still held). */
static int section_page_get_mode(struct section_data *s, unsigned index, uint32_t *out, enum paged_wait mode)
{
    *out = s->pages[index];
    if (*out)
        return 0;
    if (s->paged)
        return paged_page_in(s, index, out, mode);
    *out = section_page_fill(s, index);
    return *out ? 0 : -ENOMEM;
}
static int section_page_get(struct section_data *s, unsigned index, uint32_t *out)
{
    return section_page_get_mode(s, index, out, PAGED_WAIT);
}
static uint32_t section_page(struct section_data *s, unsigned index)
{
    uint32_t page;
    return section_page_get(s, index, &page) ? 0 : page;
}
static uint32_t section_page_fill(struct section_data *s, unsigned index)
{
    uint32_t page = pmm_alloc();
    if (!page)
        return 0;
    mm_claim(page, 1, MM_USER_SHARED);
    struct mm_page_descriptor *descriptor=pmm_descriptor?pmm_descriptor(page):0;
    if (descriptor) {
        descriptor->backing_kind=s->file?MM_BACKING_FILE:MM_BACKING_SHARED;
        descriptor->backing_slot=index; descriptor->io_in_flight=1;
    }
    memset(P2V(page), 0, PAGE_SIZE);
    if (s->file) {
        struct file_description *d = s->file->u.file.description;
        size_t done = 0;
        uint32_t off = index * PAGE_SIZE, n = s->bytes - off;
        if (n > PAGE_SIZE)
            n = PAGE_SIZE;
        s->syncing = true;
        vfs_lock(d->node->space->vfs, 0);
        int err = file_section_io_locked(d, P2V(page), n, false, true, off, &done);
        vfs_unlock(d->node->space->vfs);
        s->syncing = false;
        if (err || done != n) {
            mm_free(page, MM_USER_SHARED);
            return 0;
        }
    }
    if (descriptor) descriptor->io_in_flight=0;
    s->pages[index] = page;
    s->resident++;
    w32_accounts.pages++;
    if (s->file) {
        uint32_t n = s->bytes - index * PAGE_SIZE;
        section_mark_clean(s, index, n > PAGE_SIZE ? PAGE_SIZE : n);
    }
    return page;
}
/* Called with s->lock held, no view mapped: the server's bytes are reread. */
static void section_drop_pages(struct section_data *s)
{
    for (unsigned i = 0; i < s->count; i++)
        if (s->pages[i]) {
            mm_free(s->pages[i], MM_USER_SHARED);
            s->pages[i] = 0;
            s->resident--;
            w32_accounts.pages--;
        }
    if (s->clean) memset(s->clean, 0, s->count * 32);
}
uint32_t w32_shared_frame;
/* fx-commitwait round 2 (review F2): the one KUSER_SHARED_DATA section
 * (kind 4) every Win32 process maps; no reference of its own, cleared when
 * the last mapping releases it. */
static struct w32_object *w32_shared_section;
void w32_section_destroy(struct w32_object *o)
{
    struct section_data *s = o->u.section;
    if (!s || --s->refs)
        return;
    if (o == w32_shared_section)
        w32_shared_section = 0;
    /* The tick publisher (counter.c) reads the frame with interrupts off. */
    if (s->kind == 4 && s->pages[0] && s->pages[0] == w32_shared_frame) {
        uint32_t f = irq_save(); w32_shared_frame = 0; irq_restore(f);
    }
    for (unsigned i = 0; i < s->count; i++)
        if (s->pages[i]) {
            mm_free(s->pages[i], MM_USER_SHARED);
            w32_accounts.pages--;
        }
    if (s->committed && ledger_promise) ledger_promise(MM_USER_SHARED,0,-(int32_t)s->committed);
    if (s->paged) {
        paged_unregister(s);
        file_image_backing_put(s->backing);
        w32_free(s->layout, sizeof(*s->layout));
        w32_free(s->paged_flags, s->count);
    }
    w32_release(s->file);
    w32_free(s->clean, s->count * 32);
    w32_free(s->pages, s->count * 4);
    w32_free(s->protection, s->count * 4);
    w32_free(s, sizeof(*s));
    w32_accounts.sections--;
}
/* fx-peimage: paged: no commitment up front (each resident page commits
 * itself, paged_page_in) and one flag byte per page. */
static int section_initialize_mode(struct w32_object *o, uint32_t kind, uint32_t bytes, uint32_t protect, bool paged)
{
    if (!bytes || bytes > CIUKI_W32_APP_LIMIT - CIUKI_W32_LOW)
        return -EINVAL;
    struct section_data *s = w32_alloc(sizeof(*s));
    if (!s)
        return -ENOMEM;
    s->refs = 1;
    s->object = o;
    s->kind = kind;
    s->bytes = bytes;
    s->count = PAGE_ALIGN_UP(bytes) / PAGE_SIZE;
    s->protect = protect;
    kmutex_init(&s->lock);
    s->pages = w32_alloc(s->count * 4);
    s->protection = w32_alloc(s->count * 4);
    s->paged = paged;
    s->paged_flags = paged ? w32_alloc(s->count) : 0;
    if (!s->pages || !s->protection || (paged && !s->paged_flags)) {
        w32_free(s->pages, s->count * 4);
        w32_free(s->protection, s->count * 4);
        w32_free(s->paged_flags, paged ? s->count : 0);
        w32_free(s, sizeof(*s));
        return -ENOMEM;
    }
    /* Before the object publishes the section: no lock is held here, the
     * admission may wait for the pagefile (fx-commitwait). */
    if (!paged && !section_admit(MM_USER_SHARED,s->count)) {
        w32_free(s->pages,s->count*4); w32_free(s->protection,s->count*4);
        w32_free(s,sizeof(*s)); return -ENOMEM;
    }
    s->committed=paged ? 0 : s->count;
    for (unsigned i = 0; i < s->count; i++) {
        s->protection[i] = protect;
        if (!((i+1)&15u)) kpreempt_point();
    }
    o->u.section = s;
    o->section_limit = bytes;
    o->section_protect = protect;
    w32_accounts.sections++;
    return 0;
}
static int section_initialize(struct w32_object *o, uint32_t kind, uint32_t bytes, uint32_t protect)
{
    return section_initialize_mode(o, kind, bytes, protect, false);
}
static int section_flush(struct section_data *s, bool locked)
{
    if (!s->file || s->syncing)
        return 0;
    struct file_description *d = s->file->u.file.description;
    if (!(s->protect & (W32_PAGE_READWRITE | W32_PAGE_EXECUTE_READWRITE)))
        return 0;
    d->object.retain(&d->object);
    s->syncing = true;
    int err = 0;
    if (!locked)
        vfs_lock(d->node->space->vfs, 0);
    /* Write through the cache, retaining all resident bytes on error. The VFS
     * owns dirty-age, barriers and persistent error state, including f1-82. */
    for (unsigned i = 0; !err && i < s->count; i++)
        if (s->pages[i]) {
            uint32_t off = i * PAGE_SIZE, n = s->bytes - off;
            if (n > PAGE_SIZE)
                n = PAGE_SIZE;
            if (!section_page_dirty(s, i, n))
                continue; /* fx-bc-nw4: never rewrite a remote page we only read */
            size_t done = 0;
            err = file_section_io_locked(d, P2V(s->pages[i]), n, true, true, off, &done);
            if (!err && done != n)
                err = -EIO;
            if (!err)
                section_mark_clean(s, i, n);
        }
    if (!locked)
        vfs_unlock(d->node->space->vfs);
    s->syncing = false;
    d->object.release(&d->object);
    return err;
}
bool w32_file_needs_sync(struct px_node *node)
{
    for (struct w32_object *o=w32_objects;o;o=o->next) {
        if (o->type!=W32_OBJ_SECTION || !o->u.section) continue;
        struct section_data *s=o->u.section;
        if (s->file && !s->syncing && same_file(s->file->u.file.description->node,node) &&
            (s->protect&(W32_PAGE_READWRITE|W32_PAGE_EXECUTE_READWRITE))) return true;
    }
    return false;
}
/* fx-q3load: any section of this file, whatever its protection: the complete
 * read path flushes every one (w32_file_sync below); the cached read leaves
 * such a file to it. Namespace held, as w32_file_needs_sync. */
bool w32_file_mapped(struct px_node *node)
{
    for (struct w32_object *o=w32_objects;o;o=o->next) {
        if (o->type!=W32_OBJ_SECTION || !o->u.section) continue;
        struct section_data *s=o->u.section;
        if (s->file && same_file(s->file->u.file.description->node,node)) return true;
    }
    return false;
}
int w32_file_sync(struct px_node *node)
{
    struct w32_object *o = w32_objects;
    w32_retain(o);
    while (o) {
        struct w32_object *next = o->next;
        w32_retain(next);
        int err = 0;
        if (o->type == W32_OBJ_SECTION && o->u.section) {
            struct section_data *s = o->u.section;
            if (s->file && same_file(s->file->u.file.description->node, node))
                err = section_flush(s, true);
        }
        w32_release(o);
        if (err) {
            w32_release(next);
            return err;
        }
        o = next;
    }
    return 0;
}
void w32_file_changed(struct px_node *node, uint64_t off, const void *buffer, uint32_t bytes)
{
    for (struct w32_object *o = w32_objects; o; o = o->next)
        if (o->type == W32_OBJ_SECTION && o->u.section) {
            struct section_data *s = o->u.section;
            if (!s->file || !same_file(s->file->u.file.description->node, node) || s->syncing)
                continue;
            const uint8_t *b = buffer;
            uint64_t pos = off;
            uint32_t left = bytes;
            while (left && pos < s->bytes) {
                unsigned index = (uint32_t)pos / PAGE_SIZE, within = (uint32_t)pos % PAGE_SIZE,
                         n = PAGE_SIZE - within;
                if (n > left)
                    n = left;
                if (n > s->bytes - pos)
                    n = s->bytes - (uint32_t)pos;
                if (s->pages[index]) {
                    memcpy((uint8_t *)P2V(s->pages[index]) + within, b, n);
                    /* The server holds these bytes now (sync ran first). */
                    uint32_t page_bytes = s->bytes - index * PAGE_SIZE;
                    section_mark_clean(s, index, page_bytes > PAGE_SIZE ? PAGE_SIZE : page_bytes);
                }
                pos += n;
                b += n;
                left -= n;
            }
        }
}
/* fx-commitwait round 2 (review F3): a paged page-in short of commitment
 * waits for the pagefile with neither the section lock nor the view's active
 * count held: VirtualProtect (DEVICE_BUSY), unmap (-EBUSY) and the process's
 * view teardown treat an active view as busy, and the wait lasts up to
 * PAGER_COMMIT_WAIT_MS. The view may be unmapped or changed meanwhile, so the
 * fault starts again from the view lookup, as paged_commit rechecks the page
 * and the medium after its own wait. A wait that grew nothing leaves one more
 * pass that refuses instead of waiting.
 * own (fx-safedisc round 8, w32_view_private): the kernel's copy-on-write
 * break of a page the extent does not let the caller write; the private
 * copy keeps the extent's protection. (upd13u merge: both rules kept.) */
static int view_access_once(struct uaddr *u, uint32_t va, bool write, bool own, enum paged_wait mode);
static int view_access(struct uaddr *u, uint32_t va, bool write, bool own)
{
    enum paged_wait mode = PAGED_DEFER;
    for (unsigned round = 0;; round++) {
        int err = view_access_once(u, va, write, own, mode);
        if (err != PAGED_GROW)
            return err;
        if (proc_current_stopping && proc_current_stopping())
            return -EINTR;
        if (!ledger_admit_wait(1) || round + 1 >= LEDGER_ADMIT_ROUNDS)
            mode = PAGED_LAST;
    }
}
static int view_access_once(struct uaddr *u, uint32_t va, bool write, bool own, enum paged_wait mode)
{
    struct w32_view *v = view_at(u, va);
    if (!v)
        return own ? -EFAULT : 0;
    if (v->busy)
        return -EBUSY;
    v->active++;
    struct ua_extent *e = ua_find(u, va);
    if (!e || (!own && (!(e->prot & PROT_READ) || (write && !(e->prot & PROT_WRITE))))) {
        v->active--;
        return -EFAULT;
    }
    uint32_t protection = e->prot;
    struct section_data *s = v->section->u.section;
    unsigned local = (va - v->base) / PAGE_SIZE, index = (v->offset / PAGE_SIZE) + local;
    kmutex_lock(&s->lock);
    uint32_t page = 0;
    int err = section_page_get_mode(s, index, &page, mode);
    if (err == PAGED_GROW) {
        kmutex_unlock(&s->lock);
        v->active--;
        return PAGED_GROW;   /* v and s may go from here on */
    }
    if (!err && v->cow && write && v->credits && v->credits[local] && v->credits[local] != UINT32_MAX) {
        uint32_t credit = pmm_alloc();
        if (!credit) { kmutex_unlock(&s->lock); v->active--; return -ENOMEM; }
        mm_claim(credit,1,MM_USER_PRIVATE);
        memcpy(P2V(credit), P2V(page), PAGE_SIZE);
        err = ua_w32_bind(u, va & ~4095u, credit, protection, false);
        if (!err) {
            v->credits[local] = UINT32_MAX;
            w32_accounts.cow_credits--;
        } else mm_free(credit,MM_USER_PRIVATE);
    } else if (!err) {
        /* Existing private COW PTEs are never rebound to shared bytes. */
        err = ua_w32_bind(u, va & ~4095u, page, protection | (v->cow ? SECTION_COW_BIND : 0), true);
    }
    kmutex_unlock(&s->lock);
    v->active--;
    return err;
}
int w32_view_access(struct uaddr *u, uint32_t va, bool write) { return view_access(u, va, write, false); }
/* fx-safedisc round 8 (M1, uaddr.h ua_pin_private): an NT process's
 * WriteProcessMemory to its own execute page of a copy-on-write view (an
 * image page, a FILE_MAP_COPY page). Windows NT gives such a write a private
 * copy of the page (KERNEL32 makes it PAGE_EXECUTE_WRITECOPY for the write,
 * MiSetProtectionOnSection); here the page takes its copy-on-write credit,
 * committed now when the view never had one (an image page without write
 * permission), and keeps the extent's protection. A shared, non-COW view is
 * refused (-EACCES): Windows would turn the page into PAGE_WRITECOPY.
 * fx-safedisc round 9 (review H1): this runs under ua_pin_private's mutation
 * pin and never sleeps. v->busy means only that the view is being unmapped
 * (unmap_view; paging and protection changes raise v->active, which
 * view_access does not wait on), and that unmap waits in ua_w32_release ->
 * pinned -> wait_metadata for this very pin, so a wait here would never
 * end, not even for a process stop. A busy view answers -EBUSY (299): NT
 * gives a write that races the release of its region a partial copy or an
 * access violation, never a wait (WRK readwrt.c MiDoMappedCopy). The
 * copy-on-write check comes first, so a shared view answers 299 for its own
 * reason whether or not it is busy. */
int w32_view_private(struct uaddr *u, uint32_t va)
{
    /* upd13u merge (fx-commitwait commit.h, with fx-safedisc round 9's H1
     * rule): copy-on-write first, a view being unmapped answers -EBUSY at
     * once, never a busy wait. The credit's commitment is admitted without
     * sleeping, so v stays valid; after a refusal the pagefile wait runs with
     * no section lock and no active count (bounded, ends on a process stop;
     * it can delay an overlapping unmap by one growth, never deadlock it:
     * the pager needs nothing an unmapper holds), and the view is looked up
     * again. */
    for (unsigned attempt = 0;; attempt++) {
        struct w32_view *v = view_at(u, va);
        if (!v)
            return -EFAULT;
        if (!v->cow || !v->credits)
            return -EACCES;
        if (v->busy)
            return -EBUSY;
        unsigned local = (va - v->base) / PAGE_SIZE;
        if (v->credits[local] == UINT32_MAX)
            return view_access(u, va, false, true);
        if (!v->credits[local]) {
            if (!ledger_admit(MM_USER_PRIVATE, 1, false)) {
                if (attempt + 1 >= LEDGER_ADMIT_ROUNDS || !g_current || g_current->preempt_holds ||
                    u->closing || !ledger_admit_wait(1))
                    return -ENOMEM;
                continue;
            }
            v->credits[local] = COW_PROMISE;
            w32_accounts.cow_credits++;
        }
        return view_access(u, va, true, true);
    }
}
static int view_flush(struct w32_view *v)
{
    if (v->cow)
        return 0;
    struct section_data *s = v->section->u.section;
    kmutex_lock(&s->lock);
    int err = section_flush(s, false);
    kmutex_unlock(&s->lock);
    return err;
}
static void view_free(struct w32_view *v)
{
    struct section_data *s = v->section->u.section;
    if (v->credits) {
        for (unsigned i = 0; i < v->bytes / PAGE_SIZE; i++)
            if (v->credits[i] && v->credits[i] != UINT32_MAX) {
                if (v->credits[i]!=COW_PROMISE) mm_free(v->credits[i], MM_USER_PRIVATE);
                if (ledger_promise)
                    ledger_promise(MM_USER_PRIVATE, 0, -1);
                w32_accounts.cow_credits--;
            }
        w32_free(v->credits, v->bytes / PAGE_SIZE * 4);
    }
    if (s->file && v->registered && v->writable && !v->cow && s->writable_views && !--s->writable_views)
        s->writer = 0;
    if (v->counted && s->views)
        s->views--;
    if (v->file.volume && w32_image_file_views)
        w32_image_file_views--; /* fx-hlacc3: the file is no longer mapped by this view */
    if (v->paged)
        file_image_backing_unhold(s->backing); /* fx-peimage */
    w32_release(v->section);
    w32_release(v->object);
    w32_accounts.views--;
    w32_free(v, sizeof(*v));
}
static int map_view(struct process *p, struct w32_object *o, uint32_t *address, uint32_t bytes,
    uint32_t offset, uint32_t access, bool image)
{
    struct section_data *s = o->u.section;
    if (!s)
        return -EINVAL;
    if ((offset & 65535) || offset >= o->section_limit || !bytes || bytes > o->section_limit - offset
        || (*address & 65535))
        return -EINVAL;
    if (!image && access != W32_FILE_MAP_READ && access != W32_FILE_MAP_WRITE && access != W32_FILE_MAP_COPY)
        return -EINVAL;
    bool cow = image || access == W32_FILE_MAP_COPY, write = image || access == W32_FILE_MAP_WRITE;
    uint32_t native;
    if (w32_protection(o->section_protect, &native))
        return -EINVAL;
    if (!image && write
        && (!(native & PROT_WRITE)
            || (o->section_protect & (W32_PAGE_WRITECOPY | W32_PAGE_EXECUTE_WRITECOPY))))
        return -EACCES;
    if (s->file && write && !cow && s->writer && s->writer != p->pid)
        return -EACCES;
    if (s->file) {
        int allowed = section_authorize(s->file->u.file.description, write && !cow);
        if (allowed) return allowed;
    }
    struct w32_view *v = w32_alloc(sizeof(*v));
    if (!v)
        return -ENOMEM;
    v->object = w32_object_new(W32_OBJ_VIEW);
    if (!v->object) {
        w32_free(v, sizeof(*v));
        return -ENOMEM;
    }
    v->process = p;
    v->section = o;
    w32_retain(o);
    v->bytes = PAGE_ALIGN_UP(bytes);
    v->offset = offset;
    v->access = access;
    v->image = image;
    v->cow = cow;
    v->writable = write;
    w32_accounts.views++;
    if (s->file && write && !cow) {
        s->writer = p->pid;
        s->writable_views++;
        v->registered = true;
    }
    /* fx-peimage: a view of a paged image keeps its file attached and in use. */
    if (s->paged) {
        if (file_image_backing_hold(s->backing)) {
            view_free(v);
            return -ENXIO;
        }
        v->paged = true;
    }
    int err = 0;
    if (cow) {
        v->credits = w32_alloc(v->bytes / PAGE_SIZE * 4);
        if (!v->credits) {
            view_free(v);
            return -ENOMEM;
        }
    }
    uint32_t base = *address;
    if (image && base >= CIUKI_W32_APP_LIMIT) {
        if (base >= CIUKI_W32_BUILTIN_LIMIT || v->bytes > CIUKI_W32_BUILTIN_LIMIT - base)
            err = -EINVAL;
        else
            err = ua_map_at(p->memory, base, v->bytes, 0, 7, UA_W32, 0);
        if (!err) {
            struct ua_extent *e = ua_find(p->memory, base);
            e->w32_allocation = base;
            e->w32_allocation_protect = W32_PAGE_READONLY;
            e->w32_state = W32_MEM_COMMIT;
            e->w32_type = W32_MEM_IMAGE;
        }
    } else {
        struct ciuki_w32_vm a = { .address = base,
            .bytes = v->bytes,
            .flags = W32_MEM_RESERVE,
            .protect = write || cow ? W32_PAGE_READWRITE : W32_PAGE_READONLY };
        uint32_t status = w32_vm_alloc(p->memory, &a);
        err = status ? status == W32_STATUS_NO_MEMORY ? -ENOMEM : -EEXIST : 0;
        base = a.address;
        if (!err) {
            struct ua_extent *e = ua_find(p->memory, base);
            e->w32_state = W32_MEM_COMMIT;
            e->w32_type = image ? W32_MEM_IMAGE : W32_MEM_MAPPED;
        }
    }
    if (err) {
        view_free(v);
        return err;
    }
    if (cow) {
        /* fx-commitwait: one admission for every writable page's credit (as
         * uaddr.c's range admission), before any credit is published, so a
         * refusal leaves only the reservation to undo. The view is not
         * registered yet and no lock is held: the admission may wait for the
         * pagefile. Round 2 (review F5): after the address is reserved, so a
         * taken base (-EEXIST, a collision) never waits for, nor grows the
         * pagefile for, credits it would release at once, and a
         * non-relocatable image at a taken base is named a collision. */
        uint32_t wanted = 0;
        for (unsigned i = 0; i < v->bytes / PAGE_SIZE; i++) {
            uint32_t prot;
            w32_protection(s->protection[offset / PAGE_SIZE + i], &prot);
            if (!image || prot & PROT_WRITE)
                wanted++;
            if (!((i + 1) & 63u))
                kpreempt_point();
        }
        if (!section_admit(MM_USER_PRIVATE, wanted)) {
            ua_w32_release(p->memory, base, true);
            view_free(v);
            return -ENOMEM;
        }
        for (unsigned i = 0; i < v->bytes / PAGE_SIZE; i++) {
            uint32_t prot;
            w32_protection(s->protection[offset / PAGE_SIZE + i], &prot);
            if (!image || prot & PROT_WRITE) {
                v->credits[i] = COW_PROMISE;
                w32_accounts.cow_credits++;
            }
            if (!(i & 15))
                kpreempt_point();
        }
    }
    v->base = base;
    for (unsigned i = 0; !err && i < v->bytes / PAGE_SIZE;) {
        unsigned first = i;
        uint32_t protect = image ? s->protection[offset / PAGE_SIZE + i]
            : cow                ? W32_PAGE_WRITECOPY
            : write              ? W32_PAGE_READWRITE
                                 : W32_PAGE_READONLY,
                 prot;
        w32_protection(protect, &prot);
        do {
            i++;
            if (!(i & 15u)) kpreempt_point();
        } while (i < v->bytes / PAGE_SIZE &&
                 (!image || s->protection[offset / PAGE_SIZE + i] == protect));
        /* A view is one reservation. ua_w32_change retains its mutation pin
         * and yielding PTE walk; avoid split/coalesce work per identical page. */
        err = ua_w32_change(p->memory, base + first * PAGE_SIZE, (i - first) * PAGE_SIZE,
                            W32_VM_PROTECT, protect, prot, true);
    }
    if (err) {
        ua_w32_release(p->memory, base, true);
        view_free(v);
        return err;
    }
    struct vfs_file_identity *identity=s->file?s->file->u.file.description->identity:0;
    ua_backing_identity(p->memory,base,v->bytes,identity,identity?identity->generation:0,offset/PAGE_SIZE);
    v->registered = true;
    v->counted = true;
    s->views++;
    v->next = p->w32->views;
    p->w32->views = v;
    *address = base;
    return 0;
}
static int unmap_view(struct process *p, uint32_t base, bool exiting)
{
    struct w32_view **at = &p->w32->views;
    while (*at && (*at)->base != base)
        at = &(*at)->next;
    if (!*at)
        return -EINVAL;
    struct w32_view *v = *at;
    if (v->busy || v->active)
        return -EBUSY;
    v->busy = true;
    int err = view_flush(v);
    if (err && !exiting) {
        v->busy = false;
        return err;
    }
    if (err)
        klog("[win32] mapping flush pid=%u base=%08x error=%d", p->pid, base, err);
    int release = ua_w32_release(p->memory, base, true);
    if (release) {
        v->busy = false;
        return release;
    }
    at = &p->w32->views;
    while (*at && *at != v)
        at = &(*at)->next;
    if (*at)
        *at = v->next;
    struct w32_object *section = v->section;
    w32_retain(section);
    view_free(v);
    /* fx-bc-nw4: the last view of a network file is gone; once every changed
     * page is on the server, the next view rereads it. */
    struct section_data *s = section->u.section;
    if (!err && s && !s->views && section_remote(s)) {
        kmutex_lock(&s->lock);
        if (!s->views && !section_flush(s, false))
            section_drop_pages(s);
        kmutex_unlock(&s->lock);
    }
    w32_release(section);
    return err;
}
void w32_views_cleanup(struct process *p)
{
    while (p->w32 && p->w32->views) {
        struct w32_view *v = p->w32->views;
        int err = unmap_view(p, v->base, true);
        if (err && p->w32->views == v) { /* Pins are cancelled by lifecycle hooks first. */
            klog("[win32] pinned view teardown pid=%u base=%08x error=%d", p->pid, v->base, err);
            break;
        }
    }
}
static uint32_t view_protect_inner(struct uaddr *u, struct ciuki_w32_vm *a)
{
    struct w32_view *v = view_at(u, a->address);
    if (!v)
        return W32_STATUS_CONFLICTING_ADDRESSES;
    uint32_t native, status = w32_protection(a->protect, &native);
    if (status)
        return status;
    if (a->flags || !a->bytes || a->bytes > v->bytes - (a->address - v->base))
        return W32_STATUS_INVALID_PARAMETER;
    struct section_data *s = v->section->u.section;
    uint32_t maximum;
    w32_protection(v->section->section_protect, &maximum);
    if (v->cow)
        maximum |= PROT_WRITE;
    if (!v->image && ((native & ~maximum) || ((native & PROT_WRITE) && v->access == W32_FILE_MAP_READ)))
        return W32_STATUS_ACCESS_DENIED;
    struct ua_extent *e = ua_find(u, a->address);
    uint32_t old = e->w32_protect;
    uint32_t start = a->address & ~4095u, end = PAGE_ALIGN_UP(a->address + a->bytes);
    uint32_t count = (end - start) / PAGE_SIZE, *fresh = 0;
    bool need = false;
    if (v->cow && (native & PROT_WRITE))
        for (unsigned i = 0; i < count; i++) {
            if (!v->credits[(start - v->base) / PAGE_SIZE + i])
                need = true;
            if (!((i + 1) & 15u)) kpreempt_point();
        }
    if (need) {
        fresh = w32_alloc(count * 4);
        if (!fresh)
            return W32_STATUS_NO_MEMORY;
        /* fx-commitwait: one admission for the missing credits (the caller's
         * active count keeps the view mapped; no lock is held), so it may
         * wait for the pagefile; a refusal publishes no credit. */
        uint32_t wanted = 0;
        for (unsigned i = 0; i < count; i++) {
            if (!v->credits[(start - v->base) / PAGE_SIZE + i])
                wanted++;
            if (!((i + 1) & 63u)) kpreempt_point();
        }
        if (!section_admit(MM_USER_PRIVATE, wanted)) {
            w32_free(fresh, count * 4);
            return W32_STATUS_NO_MEMORY;
        }
        for (unsigned i = 0; i < count; i++) {
            if (!v->credits[(start - v->base) / PAGE_SIZE + i])
                fresh[i]=COW_PROMISE;
            if (!((i + 1) & 15u)) kpreempt_point();
        }
    }
    int err = ua_w32_change(u, start, end - start, W32_VM_PROTECT, a->protect, native, true);
    if (err) {
        if (fresh) {
            for (unsigned i = 0; i < count; i++) {
                if (fresh[i] && ledger_promise)
                    ledger_promise(MM_USER_PRIVATE,0,-1);
                if (!((i + 1) & 15u)) kpreempt_point();
            }
            w32_free(fresh, count * 4);
        }
        return w32_status(err);
    }
    if (fresh) {
        for (unsigned i = 0; i < count; i++) {
            if (fresh[i]) {
                v->credits[(start - v->base) / PAGE_SIZE + i] = fresh[i];
                w32_accounts.cow_credits++;
            }
            if (!((i + 1) & 15u)) kpreempt_point();
        }
        w32_free(fresh, count * 4);
    }
    for (uint32_t va = start; va < end; va += PAGE_SIZE) {
        /* The active view retains its vectors across safe points. Bind is
         * atomic (also used under section locks); slice this caller's walk,
         * including holes and private COW pages that bind leaves untouched.
         * Start a new slice after ua_w32_change's final partial PTE batch. */
        if (!(((va - start) / PAGE_SIZE) & 15u)) kpreempt_point();
        /* Reapply shared COW protection without committing untouched pages. */
        unsigned i = (va - v->base) / PAGE_SIZE, index = v->offset / PAGE_SIZE + i;
        if (s->pages[index])
            ua_w32_bind(u, va, s->pages[index], native | (v->cow ? SECTION_COW_BIND : 0), true);
    }
    a->old_protect = old;
    a->address = start;
    a->bytes = end - start;
    return 0;
}
uint32_t w32_view_protect(struct uaddr *u, struct ciuki_w32_vm *a)
{
    struct w32_view *v = view_at(u, a->address);
    if (!v)
        return W32_STATUS_CONFLICTING_ADDRESSES;
    if (v->busy || v->active)
        return W32_STATUS_DEVICE_BUSY;
    v->active++;
    uint32_t status = view_protect_inner(u, a);
    v->active--;
    return status;
}
uint32_t w32_view_call(struct proc_thread *t, struct ciuki_w32_view_args *a)
{
    int err = 0;
    if (a->action == W32_VIEW_MAP) {
        struct w32_object *o = w32_lookup(t, a->section, W32_OBJ_SECTION);
        if (!o) {
            a->error = 6;
            return 0;
        }
        if (!o->u.section || !o->section_limit) {
            a->error = 170;
            return 0;
        }
        struct section_data *s = o->u.section;
        if (a->offset_hi || a->offset_lo >= o->section_limit) {
            a->error = 87;
            return 0;
        }
        uint32_t bytes = a->bytes ? a->bytes : o->section_limit - a->offset_lo;
        err = map_view(t->process, o, &a->address, bytes, a->offset_lo, a->access, s->kind == W32_SEC_IMAGE);
        a->result = a->address;
    } else if (a->action == W32_VIEW_UNMAP)
        err = unmap_view(t->process, a->address, false);
    else if (a->action == W32_VIEW_FLUSH) {
        struct w32_view *v = view_at(t->process->memory, a->address);
        if (!v || a->bytes > v->bytes - (a->address - v->base))
            err = -EINVAL;
        else if (v->busy)
            err = -EBUSY;
        else {
            v->active++;
            err = view_flush(v);
            v->active--;
        }
    } else
        err = -EINVAL;
    a->error = err ? w32_last_error(w32_status(err)) : 0;
    return 0;
}
uint32_t w32_section_call(struct proc_thread *t, struct ciuki_w32_section_args *a)
{
    uint32_t native;
    uint32_t declared = a->protect & ~W32_PAGE_NOCACHE;
    bool shared_write = declared == W32_PAGE_READWRITE || declared == W32_PAGE_EXECUTE_READWRITE;
    if ((declared != W32_PAGE_READONLY && declared != W32_PAGE_READWRITE && declared != W32_PAGE_WRITECOPY
            && declared != W32_PAGE_EXECUTE_READ && declared != W32_PAGE_EXECUTE_READWRITE
            && declared != W32_PAGE_EXECUTE_WRITECOPY)
        || w32_protection(a->protect, &native) || a->flags & ~1u || a->kind < W32_SEC_PAGEFILE
        || a->kind > W32_SEC_FILE) {
        a->error = 87;
        return 0;
    }
    struct w32_object *file = 0;
    if (a->kind == W32_SEC_FILE) {
        file = w32_lookup(t, a->file, W32_OBJ_FILE);
        if (!file) {
            a->error = 6;
            return 0;
        }
        if (!file->u.file.description->node || file->u.file.description->node->kind != PX_FILE) {
            a->error = 6;
            return 0;
        }
        uint32_t mode = file->u.file.description->flags & O_ACCMODE;
        if (mode == O_WRONLY || (shared_write && mode != O_RDWR) ||
            section_authorize(file->u.file.description, shared_write)) {
            a->error = 5;
            return 0;
        }
        if (!a->bytes) {
            struct px_node *n = file->u.file.description->node;
            a->bytes = n->ro ? (uint32_t)n->ro_size : n->entry.size;
        }
    }
    if (!a->bytes || a->bytes > CIUKI_W32_APP_LIMIT - CIUKI_W32_LOW) {
        a->error = 87;
        return 0;
    }
    uint16_t name[261] = { 0 };
    if (a->name) {
        for (unsigned i = 0; i <= 260; i++) {
            if (a->name > UINT32_MAX - i * 2 || copy_from_user(&name[i], a->name + i * 2, 2)) {
                a->error = 998;
                return 0;
            }
            if (!name[i])
                break;
            if (i == 260) {
                a->error = 206;
                return 0;
            }
        }
    }
    struct w32_object *o;
    bool exists;
    a->error = w32_named_create(
        t->process, W32_OBJ_SECTION, a->name ? name : 0, UINT32_MAX, !!a->flags, &o, &a->result, &exists);
    if (a->error)
        return 0;
    if (exists) {
        a->error = 183;
        return 0;
    }
    int err = 0;
    if (file) {
        struct file_description *d = file->u.file.description;
        uint64_t size = d->node->ro ? d->node->ro_size : d->node->entry.size;
        if (a->bytes > size) {
            if (!shared_write)
                err = -EACCES;
            else {
                vfs_lock(d->node->space->vfs, 0);
                err = file_truncate_locked(d, a->bytes);
                vfs_unlock(d->node->space->vfs);
            }
        }
    }
    if (!err)
        err = section_initialize(o, a->kind, a->bytes, a->protect);
    if (!err)
        o->section_limit = 0;
    if (!err && file) {
        struct section_data *fresh = o->u.section, *shared = 0;
        for (struct w32_object *it = w32_objects; it; it = it->next)
            if (it != o && it->type == W32_OBJ_SECTION && it->u.section) {
                struct section_data *candidate = it->u.section;
                if (candidate->file
                    && same_file(candidate->file->u.file.description->node, file->u.file.description->node)) {
                    shared = candidate;
                    break;
                }
            }
        if (shared) {
            shared->refs++;
            kmutex_lock(&shared->lock);
            /* Existing section aliases retain their own size/protection. Grow
             * the common backing transactionally before publishing an alias. */
            if (fresh->count > shared->count) {
                uint32_t extra=fresh->count-shared->count;
                shared->committed+=extra; fresh->committed-=extra;
                memcpy(fresh->pages, shared->pages, shared->count * 4);
                if (shared->clean) {
                    /* fx-bc-nw4: digests follow the grown page array. */
                    uint8_t *clean = w32_alloc(fresh->count * 32);
                    if (clean) memcpy(clean, shared->clean, shared->count * 32);
                    w32_free(shared->clean, shared->count * 32);
                    shared->clean = clean;
                }
                w32_free(shared->pages, shared->count * 4);
                w32_free(shared->protection, shared->count * 4);
                shared->pages = fresh->pages;
                shared->protection = fresh->protection;
                shared->count = fresh->count;
                shared->bytes = fresh->bytes;
                fresh->pages = 0;
                fresh->protection = 0;
                fresh->count = 0;
            }
            if (shared_write && !(shared->protect & (W32_PAGE_READWRITE | W32_PAGE_EXECUTE_READWRITE))) {
                shared->protect = a->protect;
                w32_release(shared->file);
                shared->file = file;
                w32_retain(file);
            }
            kmutex_unlock(&shared->lock);
            w32_section_destroy(o);
            o->u.section = shared;
        } else {
            fresh->file = file;
            w32_retain(file);
        }
    }
    if (!err)
        o->section_limit = a->bytes;
    if (err) {
        w32_handle_close(t->process, a->result);
        a->result = 0;
        a->error = w32_last_error(w32_status(err));
    }
    return 0;
}
static int image_seed(
    struct section_data *s, const struct ciuki_file *f, uint32_t va, uint32_t off, uint32_t bytes)
{
    while (bytes) {
        unsigned i = va / PAGE_SIZE, within = va % PAGE_SIZE, n = PAGE_SIZE - within;
        if (n > bytes)
            n = bytes;
        uint32_t page = section_page(s, i);
        if (!page)
            return -ENOMEM;
        uint32_t present=off<f->bytes?f->bytes-off:0;
        if(present>n)present=n;
        int err = present ? f->read(f->cookie, off, (uint8_t *)P2V(page) + within, present) : 0;
        if (err) return err;
        if(present<n)memset((uint8_t *)P2V(page)+within+present,0,n-present);
        va += n;
        off += n;
        bytes -= n;
        kpreempt_point();
    }
    return 0;
}
struct w32_object *w32_image_section_find(const struct w32_image *im, const uint8_t digest[32])
{
    for (struct w32_object *it = w32_objects; it; it = it->next)
        if (it->type == W32_OBJ_SECTION && it->u.section) {
            struct section_data *s = it->u.section;
            if (it->section_limit && s->kind == W32_SEC_IMAGE && !s->relocated && !s->paged && s->image_base == im->base
                && s->bytes == im->bytes && !memcmp(s->digest, digest, 32)) {
                w32_retain(it);
                return it;
            }
        }
    return 0;
}
static void image_protections(struct section_data *s, const struct w32_image *im);
/* A new unrelocated image section seeded from f: headers, each section's
 * raw data, per-page protections. Published (section_limit) only when
 * complete; the caller holds the one reference. */
static int image_section_create(const struct ciuki_file *f, const struct w32_image *im, const uint8_t *digest,
                                struct w32_object **out)
{
    struct w32_object *o = w32_object_new(W32_OBJ_SECTION);
    if (!o)
        return -ENOMEM;
    int err = section_initialize(o, W32_SEC_IMAGE, im->bytes, W32_PAGE_EXECUTE_READWRITE);
    if (err) {
        w32_release(o);
        return err;
    }
    o->section_limit = 0;
    struct section_data *s = o->u.section;
    s->image_base = im->base;
    memcpy(s->digest, digest, 32);
    err = image_seed(s, f, 0, 0, im->headers);
    /* fx-inst-engines round 3: PointerToRawData 0 is a section without file data (zero-filled), as in
     * Wine 10.0 ntdll/unix/virtual.c map_image_into_view and sdk/pe/pe.c pe_copy_image; seeding its
     * SizeOfRawData from offset 0 copied the MZ header into a DLL's .bss. */
    for (unsigned i = 0; !err && i < im->count; i++)
        err = image_seed(s, f, im->section[i].rva, im->section[i].offset,
                         im->section[i].offset ? im->section[i].raw : 0);
    if (!err)
        image_protections(s, im);
    if (!err)
        o->section_limit = im->bytes;
    else
        w32_release(o);
    *out = err ? 0 : o;
    return err;
}
/* Per-page protection from the section characteristics. */
static void image_protections(struct section_data *s, const struct w32_image *im)
{
    for (uint32_t page = 0; page < PAGE_ALIGN_UP(im->bytes); page += PAGE_SIZE) {
        uint32_t prot = page < im->headers ? PROT_READ : 0;
        for (unsigned i = 0; i < im->count; i++) {
            const struct w32_section *sec = &im->section[i];
            if (!sec->bytes || page >= sec->rva + sec->bytes || page + PAGE_SIZE <= sec->rva)
                continue;
            if (sec->flags & 0x40000000)
                prot |= PROT_READ;
            if (sec->flags & 0x80000000)
                prot |= PROT_READ | PROT_WRITE;
            if (sec->flags & 0x20000000)
                prot |= PROT_READ | PROT_EXEC;
        }
        s->protection[page / PAGE_SIZE] = !prot ? W32_PAGE_NOACCESS
            : prot & PROT_EXEC ? (prot & PROT_WRITE ? W32_PAGE_EXECUTE_WRITECOPY : W32_PAGE_EXECUTE_READ)
                               : (prot & PROT_WRITE ? W32_PAGE_WRITECOPY : W32_PAGE_READONLY);
        if (!((page / PAGE_SIZE + 1) & 255u))
            kpreempt_point();
    }
}
/* ---- fx-peimage: demand-paged image sections ----------------------------
 * A PE image whose loader view exceeds the snapshot bound is never copied
 * whole: its section holds the PE layout and the file's backing, and each
 * page is read from the file when a view first touches it (or the kernel
 * reads it), exactly the bytes image_section_create would have seeded.
 * Windows maps image sections this way and discards their clean pages under
 * memory pressure, reading them again from the file (Windows 98 Resource Kit
 * ch. 26 "Optimizing Paging", ch. 28 "Memory Paging"; Wine 10.0
 * ntdll/unix/virtual.c map_image_into_view maps the file).
 *
 * Accounting: a resident page commits one MM_USER_SHARED page and gives it
 * back when it is discarded or freed; nothing is committed for pages never
 * touched. A page the relocation of a variant wrote (PAGED_DIRTY) is no
 * longer the file's byte and is never discarded. Copy-on-write credits of
 * writable pages stay per view, as for every image view. A page-in that
 * finds no commitment or frame first discards clean pages of its own
 * section (second chance); the reclaim worker trims every paged section
 * under pressure (w32_image_paged_trim, from w32_image_cache_trim). */
#define PAGED_DIRTY 1u
#define PAGED_YOUNG 2u
#define PAGED_SYNC_DISCARD 16u
#define PAGED_ALIASES 16u
#define W32_PAGED_SECTIONS 64u
static struct w32_object *paged_sections[W32_PAGED_SECTIONS];
static struct { uint32_t page_ins, discards, errors, refused; } w32_paged_stats;
static int paged_register(struct section_data *s)
{
    for (unsigned i = 0; i < W32_PAGED_SECTIONS; i++)
        if (!paged_sections[i]) {
            paged_sections[i] = s->object;
            s->slot = i + 1;
            return 0;
        }
    return -ENOMEM;
}
static void paged_unregister(struct section_data *s)
{
    if (s->slot && s->slot <= W32_PAGED_SECTIONS && paged_sections[s->slot - 1] == s->object)
        paged_sections[s->slot - 1] = 0;
    s->slot = 0;
}
/* Fill dst with the bytes of image page index (see struct w32_paged_layout). */
static int paged_fill(struct section_data *s, unsigned index, uint8_t *dst)
{
    const struct w32_paged_layout *l = s->layout;
    uint32_t start = index * PAGE_SIZE, end = start + PAGE_SIZE;
    memset(dst, 0, PAGE_SIZE);
    for (unsigned i = 0; i <= l->count; i++) {
        uint32_t va = i ? l->run[i - 1].rva : 0, off = i ? l->run[i - 1].offset : 0,
                 len = i ? l->run[i - 1].raw : l->headers;
        if ((i && !off) || !len || va >= end || va + len <= start)
            continue;
        uint32_t lo = va > start ? va : start, hi = va + len < end ? va + len : end;
        uint32_t file = off + (lo - va), n = hi - lo;
        if (file >= l->view)
            continue;
        if (n > l->view - file)
            n = l->view - file;
        int err = file_image_backing_read(s->backing, file, dst + (lo - start), n);
        if (err)
            return err;
    }
    return 0;
}
struct paged_alias {
    struct uaddr *u;
    uint32_t base, offset, bytes;
};
/* Every view of s (no yield: the view lists are stable on this
 * uniprocessor kernel); -EBUSY with a view being unmapped or too many. An
 * active view (a fault or protection change in progress, possibly the very
 * page-in asking for a frame) stays mapped: the pins of its accesses and
 * transactions keep their pages (ua_w32_shared_frame). */
static int paged_aliases(struct section_data *s, struct paged_alias *out)
{
    unsigned n = 0;
    if (s->views > PAGED_ALIASES)
        return -EBUSY;
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
        struct process *p = proc_reserved_at_slot(i);
        for (struct w32_view *v = p && p->w32 ? p->w32->views : 0; v; v = v->next) {
            if (!v->section || v->section->u.section != s)
                continue;
            if (v->busy || n == PAGED_ALIASES)
                return -EBUSY;
            out[n++] = (struct paged_alias){ p->memory, v->base, v->offset, v->bytes };
        }
    }
    return (int)n;
}
/* Discard up to `want` clean resident pages of s, s->lock held. A page
 * recently read in or referenced through any view since the last pass gets
 * a second chance; a pinned alias keeps it. Never yields. */
static uint32_t paged_discard(struct section_data *s, uint32_t want)
{
    struct paged_alias alias[PAGED_ALIASES];
    int n = ua_w32_shared_frame ? paged_aliases(s, alias) : -ENOSYS;
    if (n < 0 || !s->resident)
        return 0;
    uint32_t freed = 0;
    for (uint32_t scanned = 0; freed < want && scanned < 2 * s->count; scanned++) {
        unsigned i = s->hand;
        s->hand = s->hand + 1 < s->count ? s->hand + 1 : 0;
        uint32_t frame = s->pages[i];
        if (!frame || (s->paged_flags[i] & PAGED_DIRTY))
            continue;
        if (s->paged_flags[i] & PAGED_YOUNG) {
            s->paged_flags[i] &= (uint8_t)~PAGED_YOUNG;
            continue;
        }
        bool keep = false;
        for (int k = 0; k < n; k++) {
            uint32_t at = i * PAGE_SIZE;
            if (at < alias[k].offset || at - alias[k].offset >= alias[k].bytes)
                continue;
            if (ua_w32_shared_frame(alias[k].u, alias[k].base + (at - alias[k].offset), frame, false))
                keep = true; /* referenced (bit cleared now) or pinned */
        }
        if (keep)
            continue;
        for (int k = 0; k < n; k++) {
            uint32_t at = i * PAGE_SIZE;
            if (at >= alias[k].offset && at - alias[k].offset < alias[k].bytes)
                ua_w32_shared_frame(alias[k].u, alias[k].base + (at - alias[k].offset), frame, true);
        }
        mm_free(frame, MM_USER_SHARED);
        s->pages[i] = 0;
        s->resident--;
        w32_accounts.pages--;
        if (s->committed) {
            s->committed--;
            if (ledger_promise)
                ledger_promise(MM_USER_SHARED, 0, -1);
        }
        w32_paged_stats.discards++;
        freed++;
    }
    return freed;
}
/* fx-commitwait: the frame's commitment. The section's own clean pages go
 * first (paged_discard); beyond them the pagefile grows. Every caller holds
 * s->lock (a view fault, a section read, the relocation of a paged copy),
 * and the growth wait sleeps up to PAGER_COMMIT_WAIT_MS: the lock is
 * released across it, as the view-fault paths do for paging, so other faults
 * of this section never queue behind the growth. The caller's view stays
 * mapped (its active count, the relocation's build flag); after the lock is
 * taken again the page and the medium are checked anew. Returns 1 when
 * another fault read the page meanwhile (*out set, nothing committed). */
static int paged_commit(struct section_data *s, unsigned index, uint32_t *out, enum paged_wait mode)
{
    for (;;) {
        for (unsigned attempt = 0;; attempt++) {
            if (ledger_admit(MM_USER_SHARED, 1, false))
                return 0;
            if (attempt == 2 || !paged_discard(s, PAGED_SYNC_DISCARD))
                break;
        }
        /* Round 2: a view fault waits itself, without its view (F3). */
        if (mode == PAGED_DEFER)
            return PAGED_GROW;
        if (mode == PAGED_LAST) {
            w32_commit_refusals++;
            w32_commit_refused_by = g_current;
            return -ENOMEM;
        }
        kmutex_unlock(&s->lock);
        bool grew = ledger_admit_wait(1);
        kmutex_lock(&s->lock);
        if (s->pages[index]) {
            *out = s->pages[index];
            return 1;
        }
        if (!file_image_backing_attached(s->backing))
            return -ENXIO;
        if (!grew)
            mode = PAGED_LAST; /* one more non-sleeping admission, then the refusal */
    }
}
/* Read image page index of a paged section from its file; s->lock held.
 * PAGED_GROW (PAGED_DEFER only): nothing done, the caller waits. */
static int paged_page_in(struct section_data *s, unsigned index, uint32_t *out, enum paged_wait mode)
{
    if (!file_image_backing_attached(s->backing))
        return -ENXIO;
    int admitted = paged_commit(s, index, out, mode);
    if (admitted) {
        if (admitted == -ENOMEM)
            w32_paged_stats.refused++;
        return admitted == 1 ? 0 : admitted;
    }
    uint32_t page = pmm_alloc();
    if (!page && paged_discard(s, PAGED_SYNC_DISCARD))
        page = pmm_alloc();
    int err = page ? 0 : -ENOMEM;
    struct mm_page_descriptor *descriptor = page && pmm_descriptor ? pmm_descriptor(page) : 0;
    if (!err) {
        mm_claim(page, 1, MM_USER_SHARED);
        if (descriptor) {
            descriptor->backing_kind = MM_BACKING_FILE;
            descriptor->backing_slot = index;
            descriptor->io_in_flight = 1;
        }
        err = paged_fill(s, index, P2V(page));
        if (descriptor)
            descriptor->io_in_flight = 0;
        if (err)
            mm_free(page, MM_USER_SHARED);
    }
    if (err) {
        if (ledger_promise)
            ledger_promise(MM_USER_SHARED, 0, -1);
        if (err == -ENOMEM)
            w32_paged_stats.refused++;
        else
            w32_paged_stats.errors++;
        return err;
    }
    s->pages[index] = page;
    s->resident++;
    s->committed++;
    w32_accounts.pages++;
    s->paged_flags[index] = PAGED_YOUNG;
    w32_paged_stats.page_ins++;
    *out = page;
    return 0;
}
/* A paged section of backing b with im's layout; protections by the caller. */
static int paged_section(struct w32_object *o, struct file_image_backing *b, const struct w32_paged_layout *from,
                         const struct w32_image *im)
{
    struct section_data *s = o->u.section;
    s->layout = w32_alloc(sizeof(*s->layout));
    if (!s->layout)
        return -ENOMEM;
    if (from)
        *s->layout = *from;
    else {
        s->layout->headers = im->headers;
        s->layout->view = file_image_backing_bytes(b);
        s->layout->count = im->count;
        for (unsigned i = 0; i < im->count; i++) {
            s->layout->run[i].rva = im->section[i].rva;
            s->layout->run[i].offset = im->section[i].offset;
            s->layout->run[i].raw = im->section[i].raw;
        }
    }
    int err = paged_register(s);
    if (err)
        return err;
    s->backing = b;
    file_image_backing_get(b);
    return 0;
}
int w32_image_section_new_paged(const struct ciuki_file *f, const struct w32_image *im, const uint8_t digest[32],
                                struct w32_object **out)
{
    *out = 0;
    struct file_image_backing *b = file_image_backing_of ? file_image_backing_of(f) : 0;
    if (!b || file_image_backing_bytes(b) != f->bytes)
        return -EINVAL;
    struct w32_object *o = w32_object_new(W32_OBJ_SECTION);
    if (!o)
        return -ENOMEM;
    int err = section_initialize_mode(o, W32_SEC_IMAGE, im->bytes, W32_PAGE_EXECUTE_READWRITE, true);
    if (err) {
        w32_release(o);
        return err;
    }
    o->section_limit = 0;
    struct section_data *s = o->u.section;
    s->image_base = im->base;
    memcpy(s->digest, digest, 32);
    err = paged_section(o, b, 0, im);
    if (!err)
        image_protections(s, im);
    if (err) {
        w32_release(o);
        return err;
    }
    o->section_limit = im->bytes;
    *out = o;
    return 0;
}
bool w32_image_section_paged(const struct w32_object *o)
{
    const struct section_data *s = o ? o->u.section : 0;
    return s && s->paged;
}
bool w32_view_paged(struct uaddr *u, uint32_t va)
{
    struct w32_view *v = view_at(u, va);
    const struct section_data *s = v && v->section ? v->section->u.section : 0;
    return s && s->paged;
}
/* fx-peimage round 2: the medium of the paged image mapped at va is gone
 * (w32_fault). Windows 9x asks for the disk and goes on once it is back
 * (volume tracking: the disk with the same serial number; Microsoft KB
 * Q129973, KB 150582); Windows NT raises {No Disk} or {Wrong Volume} and its
 * file system resubmits the read after Retry. So: while the disk is not
 * back, the "insert the disk" prompt (w32_hard_error); Retry looks for the
 * same file on the same disk (file_image_backing_medium) and, attached
 * again, the access is retried; Cancel (or no prompt possible) leaves -ENXIO
 * for STATUS_IN_PAGE_ERROR. Prompts are serialized system-wide; a thread
 * that faults meanwhile waits for the open prompt and looks again. */
static bool w32_media_prompting;
static struct kwait media_prompt_done;
static bool media_prompt_free(void *arg)
{
    const struct process *p = arg;
    return !w32_media_prompting || p->state != PROC_LIVE;
}
int w32_paged_media_prompt(struct proc_thread *t, uint32_t va)
{
    struct process *p = t->process;
    struct w32_view *v = view_at(p->memory, va);
    const struct section_data *s = v && v->section ? v->section->u.section : 0;
    struct w32_object *o = s && s->paged ? v->section : 0;
    if (!o || !file_image_backing_medium || !w32_hard_error)
        return -ENXIO;
    w32_retain(o);
    struct file_image_backing *b = s->backing;
    int err = -ENXIO;
    while (p->state == PROC_LIVE) {
        if (w32_media_prompting) {
            kwait_wait_until(&media_prompt_done, media_prompt_free, p, w32_now() + 1000);
            continue;
        }
        struct file_image_medium m;
        int state = file_image_backing_medium(b, p->cwd, p->subject, &m);
        if (!state) {
            err = 0;
            break;
        }
        if (state != -ENXIO && state != -EXDEV)
            break;
        w32_media_prompting = true;
        uint32_t answer = w32_hard_error(t, state == -EXDEV ? W32_HARD_ERROR_WRONG_VOLUME : W32_HARD_ERROR_NO_DISK,
                                         m.drive, m.serial, m.serial_valid, m.label);
        w32_media_prompting = false;
        kwait_wake_all(&media_prompt_done);
        if (answer != W32_HARD_ERROR_RETRY)
            break;
    }
    w32_release(o);
    return err;
}
uint32_t w32_image_paged_trim(uint32_t want)
{
    static unsigned next;
    uint32_t freed = 0;
    for (unsigned k = 0; k < W32_PAGED_SECTIONS && freed < want; k++) {
        struct w32_object *o = paged_sections[(next + k) % W32_PAGED_SECTIONS];
        if (!o || !o->u.section)
            continue;
        w32_retain(o);
        struct section_data *s = o->u.section;
        kmutex_lock(&s->lock);
        freed += paged_discard(s, want - freed);
        kmutex_unlock(&s->lock);
        w32_release(o);
    }
    next++;
    return freed;
}
/* `known`: the image digest when the caller already hashed these exact,
 * immutable bytes (w32_loader_image); NULL hashes them here. */
static int image_section_map_inner(
    struct process *p, const struct ciuki_file *f, const struct w32_image *im, bool builtin, uint32_t *mapped,
    const uint8_t *known)
{
    uint32_t limit = builtin ? CIUKI_W32_BUILTIN_LIMIT : CIUKI_W32_APP_LIMIT;
    if ((!im->base && (!mapped || builtin)) || (im->base && im->base < (builtin ? CIUKI_W32_APP_LIMIT : CIUKI_W32_LOW)) || im->base >= limit || (im->base & 65535)
        || im->bytes > limit - im->base)
        return -ENOEXEC;
    if (w32_process_init(p))
        return -ENOMEM;
    uint8_t digest[32];
    int err = 0;
    if (known)
        memcpy(digest, known, sizeof(digest));
    else {
        uint32_t scratch = pmm_alloc();
        if (!scratch)
            return -ENOMEM;
        struct sha256_ctx hash;
        sha256_init(&hash);
        for (uint32_t off = 0; off < f->bytes;) {
            uint32_t n = f->bytes - off;
            if (n > PAGE_SIZE)
                n = PAGE_SIZE;
            err = f->read(f->cookie, off, P2V(scratch), n);
            if (err)
                break;
            sha256_update(&hash, P2V(scratch), n);
            off += n;
            kpreempt_point();
        }
        sha256_final(&hash, digest);
        pmm_free(scratch);
        if (err)
            return err;
    }
    struct w32_object *o = w32_image_section_find(im, digest);
    if (!o) {
        err = image_section_create(f, im, digest, &o);
        if (err)
            return err;
    }
    uint32_t base = im->base;
    err = map_view(p, o, &base, im->bytes, 0, W32_FILE_MAP_COPY, true);
    if(!err && mapped)*mapped=base;
    w32_release(o);
    return err;
}

/* Serialize cold image publication without holding a kernel mutex over the
 * hash/seed/map loops: their existing voluntary preemption points stay live. */
static bool image_section_building;
static struct kwait image_section_changed;
static bool image_section_available(void *unused)
{
    (void)unused;
    return !image_section_building;
}
void w32_image_build_enter(void)
{
    while (image_section_building)
        kwait_wait_until(&image_section_changed, image_section_available, 0, w32_now() + 1);
    image_section_building = true;
}
void w32_image_build_exit(void)
{
    image_section_building = false;
    kwait_wake_all(&image_section_changed);
}
bool w32_image_build_busy(void) { return image_section_building; }
static int image_map_serialized(
    struct process *p, const struct ciuki_file *f, const struct w32_image *im, bool builtin, uint32_t *mapped,
    const uint8_t *known)
{
    w32_image_build_enter();
    int err = image_section_map_inner(p, f, im, builtin, mapped, known);
    w32_image_build_exit();
    return err;
}
int w32_image_section_map(struct process *p,const struct ciuki_file *f,const struct w32_image *im,bool builtin)
{
    return image_map_serialized(p,f,im,builtin,0,0);
}
static void shared_section_retain(void *o) { w32_retain(o); }
static void shared_section_release(void *o) { w32_release(o); }
#pragma weak w32_shared_init
int w32_shared_map(struct process *p)
{
    /* fx-commitwait round 2 (review F2): the section's commitment may wait
     * for the pagefile to grow (section_initialize), and another process may
     * start meanwhile. Before, it scanned for a published kind-4 section,
     * found none (this one was not published yet) and created a second one:
     * the last writer of w32_shared_frame won and the other process kept a
     * page the tick publisher (counter.c) no longer wrote, a frozen
     * TickCount/InterruptTime. Now the first section to finish its admission
     * becomes the shared one; a start that finishes later releases its own
     * and maps that one. Reading and adopting the pointer does not sleep
     * (the kernel is not preemptible), and its destruction clears it. */
    struct w32_object *o = w32_shared_section;
    if (o)
        w32_retain(o);
    else {
        o = w32_object_new(W32_OBJ_SECTION);
        if (!o)
            return -ENOMEM;
        int err = section_initialize(o, 4, PAGE_SIZE, W32_PAGE_READONLY);
        if (err) {
            w32_release(o);
            return err;
        }
        if (w32_shared_section) {
            w32_release(o);
            o = w32_shared_section;
            w32_retain(o);
        } else
            w32_shared_section = o;
    }
    struct section_data *s = o->u.section;
    uint32_t page = section_page(s, 0);
    if (!page) {
        w32_release(o);
        return -ENOMEM;
    }
    const uint8_t gate[] = { 0xcd, 0x80, 0xc3 };
    memcpy((uint8_t *)P2V(page) + 0x100, gate, sizeof(gate));
    if (w32_shared_init) w32_shared_init(P2V(page)); /* fx-safedisc round 6: XP's fixed KUSER_SHARED_DATA fields */
    w32_shared_frame = page;
    int err = ua_map_at(p->memory, CIUKI_W32_SHARED, PAGE_SIZE, 0, PROT_READ, UA_W32, 0);
    if (!err) {
        struct ua_extent *e = ua_find(p->memory, CIUKI_W32_SHARED);
        e->w32_allocation = CIUKI_W32_SHARED;
        e->w32_allocation_protect = W32_PAGE_READONLY;
        e->w32_protect = W32_PAGE_READONLY;
        e->prot = PROT_READ;
        e->w32_state = W32_MEM_COMMIT;
        e->w32_type = W32_MEM_MAPPED;
        e->w32_locked = true;
        e->shared = (struct ua_shared) {
            .object = o, .retain = shared_section_retain, .release = shared_section_release
        };
        w32_retain(o);
        err = ua_w32_bind(p->memory, CIUKI_W32_SHARED, page, PROT_READ, true);
    }
    w32_release(o);
    return err;
}
/* fx-q3msg: one read-only queue status page per Win32 process at
 * CIUKI_W32_QUEUE_STATUS (Wine 10.0 maps a queue_shm_t per message queue
 * read-only into its client). A private section of kind 5 owns the frame: the
 * extent keeps it while the address space lives, and p->w32->status keeps it
 * until w32_status_unmap, so the kernel never writes a freed frame. */
#pragma weak w32_status_process
int w32_status_map(struct process *p)
{
    if (!p->w32) return -EINVAL;
    struct w32_object *o = w32_object_new(W32_OBJ_SECTION);
    if (!o)
        return -ENOMEM;
    int err = section_initialize(o, 5, PAGE_SIZE, W32_PAGE_READONLY);
    uint32_t page = err ? 0 : section_page(o->u.section, 0);
    if (!err && !page) err = -ENOMEM;
    if (!err) err = ua_map_at(p->memory, CIUKI_W32_QUEUE_STATUS, PAGE_SIZE, 0, PROT_READ, UA_W32, 0);
    if (!err) {
        struct ua_extent *e = ua_find(p->memory, CIUKI_W32_QUEUE_STATUS);
        e->w32_allocation = CIUKI_W32_QUEUE_STATUS;
        e->w32_allocation_protect = W32_PAGE_READONLY;
        e->w32_protect = W32_PAGE_READONLY;
        e->prot = PROT_READ;
        e->w32_state = W32_MEM_COMMIT;
        e->w32_type = W32_MEM_MAPPED;
        e->w32_locked = true;
        e->shared = (struct ua_shared) {
            .object = o, .retain = shared_section_retain, .release = shared_section_release
        };
        w32_retain(o);
        err = ua_w32_bind(p->memory, CIUKI_W32_QUEUE_STATUS, page, PROT_READ, true);
    }
    if (err) {
        w32_release(o);
        return err;
    }
    lease_cursor_publish(P2V(page), false, 0, 0, 0);
    ((volatile struct ciuki_w32_queue_status *)P2V(page))->version = CIUKI_W32_QUEUE_VERSION;
    uint32_t f = irq_save();
    p->w32->status = o;
    p->w32->status_frame = page;
    irq_restore(f);
    if (w32_status_process) w32_status_process(p);
    return 0;
}
void w32_status_unmap(struct process *p)
{
    if (!p->w32 || !p->w32->status) return;
    uint32_t f = irq_save();
    struct w32_object *o = p->w32->status;
    p->w32->status = 0;
    p->w32->status_frame = 0;
    irq_restore(f);
    w32_release(o);
}

/* Reuse the seed views at startup; all subsequent DLLs use the same immutable
 * section cache. A relocated view retains unrelocated shared backing. */
int w32_loader_image(struct process *p,const struct ciuki_file *f,struct w32_image *im,
                     uint32_t *address,uint32_t flags)
{
    uint32_t preferred=im->base;
    bool datafile=!!(flags&W32_LDR_DATAFILE);
    if(*address!=preferred && *address)return -EINVAL;
    if(datafile)preferred=im->base=0;
    uint32_t scratch=pmm_alloc();if(!scratch)return -ENOMEM;
    struct sha256_ctx hash;sha256_init(&hash);int err=0;
    for(uint32_t off=0;off<f->bytes;){uint32_t n=f->bytes-off;if(n>PAGE_SIZE)n=PAGE_SIZE;
        err=f->read(f->cookie,off,P2V(scratch),n);if(err)break;
        sha256_update(&hash,P2V(scratch),n);off+=n;kpreempt_point();}
    uint8_t digest[32];sha256_final(&hash,digest);pmm_free(scratch);if(err)return err;
    bool reused=false;
    for(struct w32_view *v=p->w32?p->w32->views:0;v;v=v->next){
        struct section_data *data=v->section->u.section;
        if(v->image && v->base==preferred && !data->relocated && data->bytes==im->bytes && !memcmp(data->digest,digest,32)){
            reused=true;break;
        }
    }
    if(!reused){
        bool builtin=!!(flags&W32_LDR_BUILTIN)&&!datafile;
        uint32_t mapped=im->base;
        /* W32_LDR_IMAGE pins and checks private read-only backing, so the
         * digest remains valid across the serialization wait. Hashing twice in
         * the section lookup doubled the SHA-256 work of each Win32 start. */
        err=image_map_serialized(p,f,im,builtin,&mapped,digest);
        if(err && !(flags&W32_LDR_EXACT) && !builtin && (im->directories[11]) && !(im->flags&1)){
            im->base=0;
            err=image_map_serialized(p,f,im,false,&mapped,digest);
        }
        if(err)return err;
        im->base=mapped;
    }
    *address=im->base;
    /* Structural walkers may read a section lacking IMAGE_SCN_MEM_READ.
     * Restore the original characteristics after binding. No private copy is
     * allocated until an actual relocation/IAT/TLS write. */
    for(uint32_t off=0;off<PAGE_ALIGN_UP(im->bytes);off+=PAGE_SIZE){
        struct ua_extent *e=ua_find(p->memory,*address+off);
        if(e && !(e->prot&PROT_READ)){
            struct ciuki_w32_vm a={.address=*address+off,.bytes=PAGE_SIZE,.protect=W32_PAGE_READONLY};
            uint32_t status=w32_vm_protect(p->memory,&a);
            if(status){if(!reused)unmap_view(p,*address,true);return -ENOMEM;}
        }
    }
    return 0;
}

/* ---- fx-dllcache: image sections held by the Win32 image cache ---------- */
int w32_image_section_new(const struct ciuki_file *f, const struct w32_image *im, const uint8_t digest[32],
                          struct w32_object **out)
{
    return image_section_create(f, im, digest, out);
}
int w32_image_view_map(struct process *p, struct w32_object *o, const struct w32_image *im, bool builtin,
                       uint32_t *base)
{
    /* The range rules of image_section_map_inner for the requested base. */
    uint32_t limit = builtin ? CIUKI_W32_BUILTIN_LIMIT : CIUKI_W32_APP_LIMIT, at = *base;
    if ((!at && builtin) || (at && at < (builtin ? CIUKI_W32_APP_LIMIT : CIUKI_W32_LOW)) || at >= limit
        || (at & 65535) || im->bytes > limit - at || im->bytes != ((struct section_data *)o->u.section)->bytes)
        return -ENOEXEC;
    if (w32_process_init(p))
        return -ENOMEM;
    return map_view(p, o, base, im->bytes, 0, W32_FILE_MAP_COPY, true);
}
bool w32_image_view_present(struct process *p, uint32_t base, uint32_t bytes, const uint8_t digest[32])
{
    for (struct w32_view *v = p->w32 ? p->w32->views : 0; v; v = v->next) {
        struct section_data *data = v->section->u.section;
        if (v->image && v->base == base && !data->relocated && data->bytes == bytes && !memcmp(data->digest, digest, 32))
            return true;
    }
    return false;
}
int w32_image_view_finish(struct process *p, const struct w32_image *im, uint32_t address, bool fresh)
{
    for (uint32_t off = 0; off < PAGE_ALIGN_UP(im->bytes); off += PAGE_SIZE) {
        struct ua_extent *e = ua_find(p->memory, address + off);
        if (e && !(e->prot & PROT_READ)) {
            struct ciuki_w32_vm a = {.address = address + off, .bytes = PAGE_SIZE, .protect = W32_PAGE_READONLY};
            if (w32_vm_protect(p->memory, &a)) {
                if (fresh)
                    unmap_view(p, address, true);
                return -ENOMEM;
            }
        }
    }
    return 0;
}
int w32_image_view_unmap(struct process *p, uint32_t base) { return unmap_view(p, base, true); }
uint32_t w32_image_file_views;
void w32_image_view_file(struct process *p, uint32_t base, const struct file_image_key *file)
{
    if (!p->w32 || !file || file->kind != FILE_IMAGE_KEY_FAT || !file->volume)
        return;
    for (struct w32_view *v = p->w32->views; v; v = v->next)
        if (v->image && v->base == base) {
            if (!v->file.volume)
                w32_image_file_views++;
            v->file = (struct w32_view_file){ file->vfs, file->volume, file->parent, file->index, file->first };
            return;
        }
}
bool w32_image_section_idle(const struct w32_object *o)
{
    const struct section_data *s = o ? o->u.section : 0;
    return s && !s->views;
}
uint32_t w32_image_section_resident(const struct w32_object *o)
{
    const struct section_data *s = o ? o->u.section : 0;
    return s ? s->resident : 0;
}
int w32_image_section_read(struct w32_object *o, uint32_t offset, void *dst, uint32_t bytes)
{
    struct section_data *s = o->u.section;
    if (offset > s->bytes || bytes > s->bytes - offset)
        return -EINVAL;
    uint8_t *out = dst;
    while (bytes) {
        uint32_t index = offset / PAGE_SIZE, within = offset % PAGE_SIZE, n = PAGE_SIZE - within;
        if (n > bytes)
            n = bytes;
        if (!s->pages[index] && s->paged) {
            /* fx-peimage: the bytes are the file's, read in on demand. */
            uint32_t page = 0;
            kmutex_lock(&s->lock);
            int err = section_page_get(s, index, &page);
            if (!err)
                memcpy(out, (uint8_t *)P2V(page) + within, n);
            kmutex_unlock(&s->lock);
            if (err)
                return err;
        } else if (s->pages[index])
            memcpy(out, (uint8_t *)P2V(s->pages[index]) + within, n);
        else
            memset(out, 0, n);
        out += n;
        offset += n;
        bytes -= n;
    }
    return 0;
}
int w32_image_section_clone(struct w32_object *source, struct w32_object **out)
{
    struct section_data *from = source->u.section;
    struct w32_object *o = w32_object_new(W32_OBJ_SECTION);
    if (!o)
        return -ENOMEM;
    int err = section_initialize_mode(o, W32_SEC_IMAGE, from->bytes, W32_PAGE_EXECUTE_READWRITE, from->paged);
    if (err) {
        w32_release(o);
        return err;
    }
    o->section_limit = 0;
    struct section_data *s = o->u.section;
    s->image_base = from->image_base;
    memcpy(s->digest, from->digest, 32);
    /* fx-peimage: a paged copy pages from the same file; only the pages its
     * relocation writes become its own (PAGED_DIRTY). */
    if (from->paged)
        err = paged_section(o, from->backing, from->layout, 0);
    for (unsigned i = 0; !err && i < s->count; i++) {
        s->protection[i] = from->protection[i];
        if (from->pages[i] && !from->paged) {
            uint32_t page = section_page(s, i);
            if (!page)
                err = -ENOMEM;
            else
                memcpy(P2V(page), P2V(from->pages[i]), PAGE_SIZE);
        }
        if (!((i + 1) & 15u))
            kpreempt_point();
    }
    if (err) {
        w32_release(o);
        return err;
    }
    o->section_limit = from->bytes;
    *out = o;
    return 0;
}
/* sdk/pe/pe.c pe_span: [rva, rva+n) inside the image and covered by the
 * headers and section spans without a gap. */
static bool reloc_span(const struct w32_image *im, uint32_t rva, uint32_t n)
{
    if (rva > im->bytes || n > im->bytes - rva)
        return false;
    for (uint32_t at = rva, left = n; left;) {
        uint32_t take = 0;
        if (at < im->headers)
            take = im->headers - at;
        else
            for (unsigned i = 0; i < im->count; i++) {
                const struct w32_section *sec = &im->section[i];
                if (at >= sec->rva && at - sec->rva < sec->bytes) {
                    take = sec->bytes - (at - sec->rva);
                    break;
                }
            }
        if (!take)
            return false;
        if (take > left)
            take = left;
        at += take;
        left -= take;
    }
    return true;
}
/* fx-peimage: a paged section's absent pages are read in, not zero; the
 * pages relocation writes are its own from then on (PAGED_DIRTY). */
static int reloc_get(struct section_data *s, uint32_t rva, unsigned width, uint32_t *value)
{
    *value = 0;
    for (unsigned i = 0; i < width; i++) {
        uint32_t at = rva + i, page = s->pages[at / PAGE_SIZE];
        if (!page && s->paged) {
            int err = section_page_get(s, at / PAGE_SIZE, &page);
            if (err)
                return err;
        }
        *value |= (uint32_t)(page ? ((uint8_t *)P2V(page))[at % PAGE_SIZE] : 0) << (8 * i);
    }
    return 0;
}
static int reloc_put(struct section_data *s, uint32_t rva, unsigned width, uint32_t value)
{
    for (unsigned i = 0; i < width; i++) {
        uint32_t at = rva + i, page = 0;
        int err = section_page_get(s, at / PAGE_SIZE, &page);
        if (err)
            return err;
        ((uint8_t *)P2V(page))[at % PAGE_SIZE] = (uint8_t)(value >> (8 * i));
        if (s->paged)
            s->paged_flags[at / PAGE_SIZE] |= PAGED_DIRTY;
    }
    return 0;
}
/* One pass of sdk/pe/pe.c relocations(): the same block, type, bounds and
 * HIGHADJ rules (Microsoft PE format, "The .reloc Section (Image Only)"). */
static int reloc_walk(struct section_data *s, const struct w32_image *im, uint32_t delta, bool apply)
{
    uint32_t rva = im->directories[10], size = im->directories[11];
    for (uint32_t off = 0; off < size;) {
        if (size - off < 8 || !reloc_span(im, rva + off, 8))
            return -ENOEXEC;
        uint32_t page, n, e;
        int err = reloc_get(s, rva + off, 4, &page);
        if (!err)
            err = reloc_get(s, rva + off + 4, 4, &n);
        if (err)
            return err;
        if (n < 8 || (n & 1) || n > size - off || !reloc_span(im, rva + off + 8, n - 8))
            return -ENOEXEC;
        for (uint32_t i = 0; i < (n - 8) / 2; i++) {
            if ((err = reloc_get(s, rva + off + 8 + i * 2, 2, &e)))
                return err;
            uint32_t kind = e >> 12, at = e & 4095;
            if (kind > 4)
                return -ENOEXEC;
            if (!kind)
                continue;
            unsigned width = kind == 3 ? 4u : 2u;
            if (page > im->bytes || at > im->bytes - page || width > im->bytes - page - at
                || !reloc_span(im, page + at, width))
                return -ENOEXEC;
            int16_t add = 0;
            if (kind == 4) {
                if (i + 1 >= (n - 8) / 2)
                    return -ENOEXEC;
                uint32_t raw;
                if ((err = reloc_get(s, rva + off + 8 + (++i) * 2, 2, &raw)))
                    return err;
                add = (int16_t)raw;
            }
            if (!apply)
                continue;
            uint32_t target = page + at, old, value = 0;
            if ((err = reloc_get(s, target, width, &old)))
                return err;
            switch (kind) {
            case 1: value = (old + (delta >> 16)) & 65535; break;
            case 2: value = (old + (delta & 65535)) & 65535; break;
            case 3: value = old + delta; break;
            case 4: value = ((((uint32_t)old << 16) + (uint32_t)(int32_t)add + delta + 0x8000) >> 16) & 65535; break;
            }
            if ((err = reloc_put(s, target, width, value)))
                return err;
        }
        off += n;
        kpreempt_point();
    }
    return 0;
}
int w32_image_section_relocate(struct w32_object *o, const struct w32_image *im, uint32_t base)
{
    struct section_data *s = o->u.section;
    if (!im->directories[11] || (im->flags & 1) || s->bytes != im->bytes || im->headers < 64)
        return -ENOEXEC;
    /* fx-peimage: page-ins (and their discards) of a paged copy take the
     * section lock, as a view fault does. */
    if (s->paged)
        kmutex_lock(&s->lock);
    uint32_t lfanew = 0;
    int err = reloc_get(s, 60, 4, &lfanew);
    /* OptionalHeader.ImageBase: PE signature 4 + file header 20 + 28. */
    if (!err && (lfanew > im->headers || im->headers - lfanew < 56))
        err = -ENOEXEC;
    if (!err)
        err = reloc_walk(s, im, 0, false);
    if (!err)
        err = reloc_walk(s, im, base - s->image_base, true);
    if (!err) {
        s->image_base = base;
        s->relocated = true;
    }
    if (s->paged)
        kmutex_unlock(&s->lock);
    return err;
}
