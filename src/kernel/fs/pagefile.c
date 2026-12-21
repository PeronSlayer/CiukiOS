/* f0-49 pagefile adapter (M4). The pager's backing file lives on the
 * writable fixed FAT system volume. open/grow/shrink/map run on the pager
 * manager through the VFS, one bounded volume reservation per step: growth
 * uses the append metadata publication order (detached chain, tail link,
 * length), shrink publishes the shorter length before releasing the tail,
 * and live clusters never move. fx-pagergrow: growth reserves 1 MiB steps
 * accepted by the cache (FAT write-behind keeps that order) and issues one
 * durability barrier (FAT_TX_COMMIT) per growth before mapping it
 * (fx-hlperf3: pf_reserve takes several extents behind one barrier); the map
 * continues from the previous extent's last cluster (vfs_pagefile_reserve). Page I/O bypasses FAT and the block cache:
 * prevalidated slot runs, reserved f1-83 request records, the physical
 * controller queue. No namespace, FAT or cache lock on that path.
 * Swap data is never durable state: no flush, no trust across reboot.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pagefile.h"
#include "fat.h"
#include "cache.h"
#include <ciuki/system_settings.h>
#ifndef FS_HOST
#include <ciuki/ledger.h>
#endif

#define MAP_TEMP 16u
_Static_assert(MAP_TEMP * sizeof(struct vfs_pagefile_run) <= PAGER_PAGE, "map scratch fits one reserved page");
/* Metadata extents stay bounded; their final data extent may be partial. */
static uint32_t pagefile_limit(void)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    return p && p->vm == 1 ? (p->max_kib / 4) * PAGER_PAGE : PAGER_MAX_EXTENTS * PAGER_EXTENT_BYTES;
}
static uint32_t pagefile_target(unsigned extents)
{
    uint32_t bytes = extents * PAGER_EXTENT_BYTES, maximum = pagefile_limit();
    return bytes < maximum ? bytes : maximum;
}

int pagefile_init(struct pagefile *pf, struct vfs *vfs, unsigned drive, const char *path, struct blkdev *target)
{
    if (!pf || !vfs || drive >= 26 || !path || !target || !vfs->volumes[drive]) return -FS_EINVAL;
    memset(pf, 0, sizeof(*pf));
    pf->vfs = vfs; pf->drive = drive; pf->path = path; pf->target = target;
    pf->volume = vfs->volumes[drive]; pf->handle = -1;
    return 0;
}
static void release(struct pagefile *pf, bool reservations)
{
    if (pf->open) { (void)vfs_close(&pf->table, pf->handle); pf->open = false; pf->handle = -1; }
    if (pf->table_live) { vfs_table_destroy(&pf->table); pf->table_live = false; }
    if (reservations) {
        if (pf->in.live) (void)blk_request_unreserve(&pf->in);
        if (pf->out.live) (void)blk_request_unreserve(&pf->out);
        while (pf->reserve.count) {
            void *p = pf->reserve.page[--pf->reserve.count];
            pf->reserve.page[pf->reserve.count] = 0;
#ifndef FS_HOST
            mm_release(V2P(p), 1, MM_PAGER);
#endif
            fs_page_free(p);
        }
    }
}
static int reopen(struct pagefile *pf, bool create)
{
    int e = vfs_table_init(pf->vfs, &pf->table, pf->drive);
    if (e) return e;
    pf->table_live = true;
    pf->table.pagefile_reserve = &pf->reserve;
    /* Exclusive: no other description can read swap bytes or move the file. */
    /* CREATE means open-or-create, never TRUNCATE. Capture its action under
     * the same reservation so a fresh image is distinguishable from reuse. */
    unsigned action = 0;
    int h = vfs_open_claim(&pf->table, pf->path, VFS_READ | VFS_WRITE | (create ? VFS_CREATE : 0),
                           VFS_DENY_ALL, FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, 255, &action);
    if (h == -VFS_ESHARE || h == -VFS_ECRITICAL_SHARE) h = -FS_EACCES;
    pf->created = h >= 0 && action == 2;
    if (h < 0) { release(pf, false); return h; }
    pf->handle = h; pf->open = true;
    memset(&pf->cursor, 0, sizeof(pf->cursor));
    return 0;
}
static int file_size(struct pagefile *pf, uint32_t *size)
{
    struct fat_entry entry;
    int e = vfs_handle_stat(&pf->table, pf->handle, &entry, 0);
    if (!e) *size = entry.size;
    return e;
}
static int pf_open(void *ctx, uint32_t *existing)
{
    struct pagefile *pf = ctx;
    *existing = 0;
    if (pf->open) return -FS_EBUSY;
    /* Reserve before the first possible trim. The manager serializes
     * transactions, even when a FAT step drops the volume writer turn. */
    while (pf->reserve.count < FAT_TX_RESERVE_PAGES) {
        void *p = fs_page_alloc();
        if (!p) { release(pf, true); return -FS_ENOMEM; }
#ifndef FS_HOST
        mm_claim(V2P(p), 1, MM_PAGER);
#endif
        pf->reserve.page[pf->reserve.count++] = p;
    }
    int e = reopen(pf, true);
    uint64_t free = 0; uint32_t size = 0;
    if (!e) e = vfs_free_space(&pf->table, pf->drive, &free, &pf->cluster_bytes);
    if (!e && (!pf->cluster_bytes || pf->cluster_bytes > PAGER_EXTENT_BYTES ||
               PAGER_EXTENT_BYTES % pf->cluster_bytes)) e = -FS_EINVAL;
    if (!e) e = file_size(pf, &size);
    /* A short extent is valid at the configured page-aligned maximum. Other
     * incomplete tails may come from interrupted growth: trim them back to a
     * complete extent. Never map or commit the last cluster's allocation slack. */
    uint32_t whole = size >= pagefile_limit() ? pagefile_limit() : size - size % PAGER_EXTENT_BYTES;
    if (!e && whole != size) {
        e = vfs_pagefile_trim(&pf->table, pf->handle, whole);
        if (!e) size = whole;
    }
    if (!e) e = blk_request_reserve(&pf->in, PAGER_IN_REQUESTS);
    if (!e) e = blk_request_reserve(&pf->out, PAGER_OUT_REQUESTS);
    if (e) { release(pf, true); return e; }
    *existing = (size + PAGER_EXTENT_BYTES - 1) / PAGER_EXTENT_BYTES;
#ifndef FS_HOST
    klog("[pager] open created=%u bytes=%u existing=%u cluster_bytes=%u fat_reserve_pages=%u",
         pf->created, size, *existing, pf->cluster_bytes, pf->reserve.count);
#endif
    return 0;
}
/* Sector runs of one extent -> page slots fully inside a contiguous run.
 * Slots straddling discontiguous clusters (<4 KiB clusters) stay unmapped
 * and therefore failed capacity; runs beyond PAGER_RUNS likewise. */
static void map_add(struct pager_map *map, uint64_t offset, const struct vfs_pagefile_run *run)
{
    uint64_t bytes = (uint64_t)run->sectors * 512, first = (offset + PAGER_PAGE - 1) / PAGER_PAGE;
    uint64_t end = (offset + bytes) / PAGER_PAGE;
    if (end <= first) return;
    uint64_t lba = run->lba + (first * PAGER_PAGE - offset) / 512;
    struct pager_run *last = map->runs ? &map->run[map->runs - 1] : 0;
    if (last && last->first + last->count == first && last->lba + (uint64_t)last->count * (PAGER_PAGE / 512) == lba) {
        last->count += (uint32_t)(end - first); return;
    }
    if (map->runs == PAGER_RUNS) return;
    map->run[map->runs++] = (struct pager_run){ .first = (uint32_t)first, .count = (uint32_t)(end - first), .lba = lba };
}
/* Allocate the file up to target bytes and make it durable before any
 * slot is published. fx-pagergrow: each step is one cache-accepted
 * reservation (ordered chain, link, length) under one volume reservation;
 * what the steps accepted then becomes durable with a single barrier,
 * before the pager can write a slot of it with page I/O that bypasses the
 * cache. Clusters a cached delete released are on the medium as the
 * pagefile's own before the first swap write reaches them. */
static int extend_to(struct pagefile *pf, uint32_t target)
{
    uint32_t size;
    int e = file_size(pf, &size);
    while (!e && size < target) {
        uint32_t step = target - size > PAGER_GROW_STEP ? size + PAGER_GROW_STEP : target;
        e = vfs_pagefile_reserve(&pf->table, pf->handle, step, &pf->cursor);
        if (!e) { size = step; pf->uncommitted = true; }
        fs_service();
    }
    if (pf->uncommitted) {
        /* Also after a failed step (what the earlier steps accepted is the
         * file's; fx-hlperf3 review r1: an active pager trims it at once,
         * pf_shrink to its published extents, else the next open releases a
         * tail), and again at the next growth when this barrier failed: an
         * extent is never mapped before its reservation is durable. */
        int barrier = vfs_pagefile_commit(&pf->table, pf->handle);
        pf->commits++;
        if (!barrier) pf->uncommitted = false;
        if (!e) e = barrier;
    }
    return e;
}
/* fx-hlperf3: several extents behind one barrier; pf_grow then only maps
 * them (the file holds them and nothing is uncommitted). */
static int pf_reserve(void *ctx, uint32_t extents)
{
    struct pagefile *pf = ctx;
    if (!pf->open || !extents || extents > PAGER_MAX_EXTENTS) return -FS_EINVAL;
    uint32_t target = pagefile_target(extents);
    if (target <= (extents - 1) * PAGER_EXTENT_BYTES) return -FS_ENOSPC;
    return extend_to(pf, target);
}
static int pf_grow(void *ctx, uint32_t extent, struct pager_map *map)
{
    struct pagefile *pf = ctx;
    if (!pf->open || extent >= PAGER_MAX_EXTENTS) return -FS_EINVAL;
    uint32_t target = pagefile_target(extent + 1);
    uint32_t first_byte = extent * PAGER_EXTENT_BYTES;
    if (target <= first_byte) return -FS_ENOSPC;
    int e = extend_to(pf, target);
    if (e) return e;
    memset(map, 0, sizeof(*map));
    uint32_t bytes = target - first_byte;
    uint32_t per = (bytes + pf->cluster_bytes - 1) / pf->cluster_bytes;
    uint32_t index = first_byte / pf->cluster_bytes, done = 0;
    /* No transaction overlaps the walk. Reuse its first page for the run
     * array and copy the result into the pager's permanent map below. */
    struct vfs_pagefile_run *runs = pf->reserve.page[0];
    while (!e && done < per) {
        unsigned used = 0; uint32_t mapped = 0;
        uint64_t offset = (uint64_t)done * pf->cluster_bytes;
        e = vfs_pagefile_map(&pf->table, pf->handle, &pf->cursor, index + done, per - done,
                             runs, MAP_TEMP, &used, &mapped, 0);
        for (unsigned r = 0; !e && r < used; r++) {
            map_add(map, offset, &runs[r]);
            offset += (uint64_t)runs[r].sectors * 512;
        }
        done += mapped;
        fs_service();
    }
    /* vfs maps whole clusters; no slot may reach the allocation slack. */
    uint32_t slots = bytes / PAGER_PAGE;
    for (uint32_t r = 0; r < map->runs; r++) {
        struct pager_run *run = &map->run[r];
        if (run->first >= slots) { map->runs = r; break; }
        if (run->count > slots - run->first) run->count = slots - run->first;
    }
    return e;
}
static int pf_shrink(void *ctx, uint32_t extents)
{
    struct pagefile *pf = ctx;
    if (!pf->open) return -FS_EBADF;
    uint32_t target = pagefile_target(extents), size;
    int e = file_size(pf, &size);
    if (!e && size > target) pf->cursor = (struct vfs_pagefile_cursor){0};
    /* Each step publishes a shorter length, then releases that tail: one
     * bounded volume reservation; a cut leaves a sub-extent tail, released
     * on the next open, never a live slot. */
    while (!e && size > target) {
        uint32_t step = size - target > PAGER_SHRINK_STEP ? size - PAGER_SHRINK_STEP : target;
        e = vfs_pagefile_trim(&pf->table, pf->handle, step);
        if (!e) size = step;
        fs_service();
    }
    return e;
}
static int pf_space(void *ctx, uint64_t *free, uint64_t *capacity)
{
    struct pagefile *pf = ctx;
    if (!pf->open) return -FS_EBADF;
    uint32_t cb;
    int e = vfs_free_space(&pf->table, pf->drive, free, &cb);
    if (!e) *capacity = (uint64_t)pf->volume->clusters * cb;
    return e;
}
static uint32_t pf_allocation_unit(void *ctx)
{ return ((struct pagefile *)ctx)->cluster_bytes; }
/* fx-commitwait round 2: FAT's free-cluster count is an upper bound until its
 * background count ends (vfs_free_space_known); the pager counts no growable
 * commit before that. */
static bool pf_space_exact(void *ctx)
{
    struct pagefile *pf = ctx;
    return pf->open && vfs_free_space_known(&pf->table, pf->drive);
}
static struct blkdev *physical(struct pagefile *pf, uint64_t *lba)
{
    struct blkdev *d = pf->target;
    for (unsigned depth = 0; d && d->request_parent; depth++) {
        struct blkdev *parent = d->request_parent;
        if (depth >= 4 || d->media_generation != parent->media_generation || parent->quarantined ||
            *lba > UINT64_MAX - d->request_offset) return 0;
        *lba += d->request_offset; d = parent;
    }
    return d && !d->quarantined ? d : 0;
}
static int pf_submit(void *ctx, struct pager_io *io)
{
    struct pagefile *pf = ctx;
    io->token = 0;
    if (pf->lost || (io->write && (pf->detached || !pf->open))) return -PAGER_EIO;
    uint64_t lba = io->lba;
    struct blkdev *d = physical(pf, &lba);
    if (!d || !io->bytes || io->bytes % 512 || blkdev_range(d, lba, io->bytes / 512)) return -PAGER_EIO;
    enum blk_priority priority = io->cls == PAGER_DEMAND ? BLK_DEMAND : BLK_BACKGROUND;
    uint32_t deadline = priority == BLK_DEMAND ? fs_now_ms() + BLKREQ_READER_MS : 0;
    struct blk_request *r = blk_request_prepare_reserved(io->write ? &pf->out : &pf->in, d,
        io->write ? BLK_WRITE : BLK_READ, lba, io->bytes, io->buffer, priority, 0, deadline, 30000);
    if (!r) return -PAGER_EAGAIN;
    if (blk_request_submit(r)) {
        (void)blk_request_cancel(r); (void)blk_request_release(r);
        return -PAGER_EIO;
    }
    io->token = r;
    if (io->write) pf->writes++; else pf->reads++;
    return 0;
}
static int pf_wait(void *ctx, struct pager_io *io)
{
    struct pagefile *pf = ctx;
    struct blk_request *r = io->token;
    if (!r) return -PAGER_EIO;
    int e = blk_request_wait(r);
    bool cancelled = r->state == BLK_CANCELLED || (e == -FS_EAGAIN && r->cancel);
    (void)blk_request_release(r);
    io->token = 0;
    if (cancelled) pf->cancels++;
    return !e ? 0 : cancelled ? -PAGER_ECANCELED : -PAGER_EIO;
}
static bool pf_cancel(void *ctx, struct pager_io *io)
{
    (void)ctx;
    return io->token && blk_request_cancel(io->token);
}
static bool pf_idle(void *ctx)
{
    struct pagefile *pf = ctx;
    struct cache_stats stats;
    cache_stats(pf->volume->cache, &stats);
    if (stats.dirty_bytes) return false; /* prewrite only after pending VFAT writes */
    uint64_t lba = 0;
    struct blkdev *d = physical(pf, &lba);
    if (!d) return false;
    if (d->queue) {
        struct blk_queue_stats q;
        blk_queue_snapshot(d->queue, &q);
        for (unsigned p = 0; p < BLK_PRIORITIES; p++) if (q.depth[p]) return false;
    }
    return true;
}
static bool pf_writable(void *ctx)
{
    struct pagefile *pf = ctx;
    return pf->open && !pf->detached && !pf->lost && pf->volume->mounted && !pf->volume->readonly;
}
void pagefile_close(void *ctx) { release(ctx, true); }
int pagefile_detach(void *ctx)
{
    struct pagefile *pf = ctx;
    /* The volume dependency ends; reserved records and runs stay, so data
     * clusters still owned by the file remain readable for live pages. */
    if (pf->open) release(pf, false);
    pf->detached = true;
    return 0;
}
int pagefile_reattach(void *ctx)
{
    struct pagefile *pf = ctx;
    if (!pf->detached) return 0;
    int e = reopen(pf, false);
    if (!e) pf->detached = false;
    return e;
}
const struct pager_backend pagefile_backend = {
    .open = pf_open, .grow = pf_grow, .reserve = pf_reserve, .shrink = pf_shrink, .space = pf_space, .allocation_unit = pf_allocation_unit,
    .space_exact = pf_space_exact,
    .submit = pf_submit, .wait = pf_wait, .cancel = pf_cancel, .idle = pf_idle,
    .writable = pf_writable, .close = pagefile_close, .detach = pagefile_detach,
    .reattach = pagefile_reattach,
};
